// Windows Open/Save dialog swapped for Finder, FROM OUTSIDE, for programs that don't let
// DialogoMac.dll in (Chrome, Discord, WhatsApp and others that block third-party DLLs).
//  1. Windows notifies (WinEvent, out-of-process) when a dialog appears; it's a file dialog if
//     it has the name field (control 1148), OK button and Explorer item area.
//  2. We read mode (open/save/folder), types (combo 1136), name and current folder; original
//     window goes off-screen (stays open) and Finder opens in choose mode.
//  3. Chose: write path to original's name field and send OK to it; program receives file
//     by usual path. Cancelled: Cancel on original.
// Shift held when window appears keeps original. Elevated programs keep original.
#include "shell.h"
#include <shlobj.h>
#include <shlwapi.h>
#include <commctrl.h>
#include <UIAutomation.h>
#include <algorithm>
#include <atomic>
#include <mutex>
#include <set>
#include <map>
#include <thread>

namespace {

HWINEVENTHOOK g_hook, g_objHook;
// No flicker: every new dialog (#32770) born invisible (alpha 0) until we know what it is. If not
// a file dialog, returns immediately (on show event, or at most 700 ms).
struct Veil { DWORD at; bool hadLayered; };
std::map<HWND, Veil> g_veiled;
UINT_PTR g_veilTimer;
DWORD g_selfPid;
std::mutex g_mu;
std::set<HWND> g_busy;  // dialogs being handled
std::map<HWND, RECT> g_origPos;      // where original was before going off-screen
std::map<HWND, DWORD> g_finderTid;
std::map<HWND, HWND> g_finderWnd;    // or the Finder reserve window that handles it
std::atomic<bool> g_stopping{ false };  // Shell is exiting: no more responses to originals   // Finder that handles each (to close if Shell exits)

thread_local DWORD g_textMs = 300;  // Finish waits more: original may be busy (below)
std::wstring Text(HWND h) {
    wchar_t buf[2048] = {};
    SendMessageTimeoutW(h, WM_GETTEXT, 2048, (LPARAM)buf, SMTO_ABORTIFHUNG, g_textMs, nullptr);
    return buf;
}

// Does original respond to messages? After folder change Photoshop/Illustrator window stays busy for
// a few seconds (program works on each folder change); messages with 300 ms wait gave up silently: chosen
// name didn't enter field, OK (posted) went anyway and file came out with original name, or choose
// folder dialog confirmed previous folder (issue #15, 22/11/2026). Wait for it to be free, up to ms.
bool Responde(HWND dlg, DWORD ms) {
    ULONGLONG fim = GetTickCount64() + ms;
    do {
        DWORD_PTR r = 0;
        if (SendMessageTimeoutW(dlg, WM_NULL, 0, 0, SMTO_NORMAL, 250, &r)) return true;
        if (!IsWindow(dlg)) return false;
        Sleep(50);
    } while (GetTickCount64() < fim);
    return false;
}

// Writes to field and verifies (up to 5 times, waiting for window to be free between them).
bool PoeTexto(HWND dlg, HWND edit, const std::wstring& v) {
    for (int k = 0; k < 5 && IsWindow(edit); k++) {
        Responde(dlg, 3000);
        SendMessageTimeoutW(edit, WM_SETTEXT, 0, (LPARAM)v.c_str(), SMTO_NORMAL, 3000, nullptr);
        if (Text(edit) == v) return true;
        Sleep(100);
    }
    return false;
}

// Control by id at any level. In old windows with own template (GetSaveFileName with
// template, e.g. Ableton), name field (1148) and types (1136) are inside Explorer area
// (DUIViewWndClassName), not as direct children: GetDlgItem doesn't find them.
HWND Item(HWND dlg, int id) {
    if (HWND c = GetDlgItem(dlg, id)) return c;
    struct Find { int id; HWND found; } f{ id, nullptr };
    EnumChildWindows(dlg, [](HWND c, LPARAM l) -> BOOL {
        auto* f = (Find*)l;
        if (GetDlgCtrlID(c) == f->id) { f->found = c; return FALSE; }
        return TRUE;