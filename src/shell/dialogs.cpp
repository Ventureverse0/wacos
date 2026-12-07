// Windows Open/Save dialog swapped by the Finder, FROM THE OUTSIDE, for programs that don't let
// the DialogoMac.dll in (Chrome, Discord, WhatsApp and others that block third-party DLLs).
//  1. Windows signals (WinEvent, out of process) when a dialog appears; it's the file one if it
//     has the name field (control 1148), the OK button and the Explorer item area.
//  2. We read the mode (open/save/folder), the types (combo 1136), the name and the current folder; the
//     original window leaves the screen (stays open) and the Finder opens in choose mode.
//  3. Chose: we write the path into the original's name field and send OK to it; the
//     program receives the file through the usual path. Cancelled: Cancel on the original.
// Shift held when the window appears leaves the original. Elevated programs keep the original.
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
// No flicker: every new dialog (#32770) is born invisible (alpha 0) until we know what it is. If it isn't
// a file one, it comes back right away (on the show event, or at most within 700 ms).
struct Veil { DWORD at; bool hadLayered; };
std::map<HWND, Veil> g_veiled;
UINT_PTR g_veilTimer;
DWORD g_selfPid;
std::mutex g_mu;
std::set<HWND> g_busy;  // dialogs being served
std::map<HWND, RECT> g_origPos;      // where the original was before leaving the screen
std::map<HWND, DWORD> g_finderTid;
std::map<HWND, HWND> g_finderWnd;    // or the reserve Finder window that serves it
std::atomic<bool> g_stopping{ false };  // the Shell is exiting: no longer answers the originals   // the Finder serving each one (to close it if the Shell exits)

thread_local DWORD g_textMs = 300;  // Finish waits longer: the original may be busy (below)
std::wstring Text(HWND h) {
    wchar_t buf[2048] = {};
    SendMessageTimeoutW(h, WM_GETTEXT, 2048, (LPARAM)buf, SMTO_ABORTIFHUNG, g_textMs, nullptr);
    return buf;
}

// Does the original answer messages? After changing folder the Photoshop/Illustrator window stays busy for a few
// seconds (the program works on each folder change); messages with a 300 ms wait gave up silently: the chosen
// name didn't get into the field, the OK (posted) went anyway and the file came out with the original name, or the
// folder-choosing window confirmed the previous folder (issue #15, 22/11/2026). Wait for it to be free, up to ms.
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

// Writes to the field and verifies (up to 5 times, waiting for the window to be free in between).
bool PoeTexto(HWND dlg, HWND edit, const std::wstring& v) {
    for (int k = 0; k < 5 && IsWindow(edit); k++) {
        Responde(dlg, 3000);
        SendMessageTimeoutW(edit, WM_SETTEXT, 0, (LPARAM)v.c_str(), SMTO_NORMAL, 3000, nullptr);
        if (Text(edit) == v) return true;
        Sleep(100);
    }
    return false;
}

// Control by id at any level. In old windows with their own template (GetSaveFileName with a
// template, e.g. Ableton), the name field (1148) and the types one (1136) are inside the Explorer
// area (DUIViewWndClassName), not as direct children: GetDlgItem doesn't find them.
HWND Item(HWND dlg, int id) {
    if (HWND c = GetDlgItem(dlg, id)) return c;
    struct Find { int id; HWND found; } f{ id, nullptr };
    EnumChildWindows(dlg, [](HWND c, LPARAM l) -> BOOL {
        auto* f = (Find*)l;
        if (GetDlgCtrlID(c) == f->id) { f->found = c; return FALSE; }
        return TRUE;
    }, (LPARAM)&f);
    return f.found;
}

// The boxes in the bottom strip of the new windows built by the program (e.g. Ableton): they sit inside
// FloatNotifySink and have no number; the name one has a text field (1001) inside, the types one doesn't.
void FloatCombos(HWND dlg, HWND& nameEdit, HWND& typeCombo) {
    struct F { HWND edit, type; } f{ nullptr, nullptr };
    EnumChildWindows(dlg, [](HWND c, LPARAM l) -> BOOL {
        auto* f = (F*)l;
        wchar_t cls[32] = {}, pcls[32] = {};
        GetClassNameW(c, cls, 32);
        if (wcscmp(cls, L"ComboBox")) return TRUE;
        GetClassNameW(GetParent(c), pcls, 32);
        if (wcscmp(pcls, L"FloatNotifySink")) return TRUE;
        if (HWND e = FindWindowExW(c, nullptr, L"Edit", nullptr)) { if (!f->edit) f->edit = e; }
        else if (!f->type) f->type = c;
        return TRUE;
    }, (LPARAM)&f);
    nameEdit = f.edit; typeCombo = f.type;
}

HWND TypeCombo(HWND dlg) {
    if (HWND c = Item(dlg, 1136)) return c;
    HWND e, t; FloatCombos(dlg, e, t);
    return t;
}

// The real text field of the "File name" (ComboBoxEx32 > ComboBox > Edit, or just Edit).
HWND NameEdit(HWND dlg) {
    HWND c = Item(dlg, 1148);
    if (!c) c = Item(dlg, 1152);  // old open/save window
    if (!c) { HWND e, t; FloatCombos(dlg, e, t); return e; }  // new window built by the program
    wchar_t cls[32]; GetClassNameW(c, cls, 32);
    if (!wcscmp(cls, L"Edit")) return c;
    if (HWND cb = FindWindowExW(c, nullptr, L"ComboBox", nullptr))
        if (HWND e = FindWindowExW(cb, nullptr, L"Edit", nullptr)) return e;
    return FindWindowExW(c, nullptr, L"Edit", nullptr);
}

bool HasChildClass(HWND parent, const wchar_t* cls) {
    struct C { const wchar_t* cls; bool found; } c{ cls, false };
    EnumChildWindows(parent, [](HWND w, LPARAM p) -> BOOL {
        auto* c = (C*)p;
        wchar_t n[64]; GetClassNameW(w, n, 64);
        if (!wcscmp(n, c->cls)) { c->found = true; return FALSE; }
        return TRUE;
    }, (LPARAM)&c);
    return c.found;
}

bool IsFileDialog(HWND dlg) {
    wchar_t cls[32] = {}; GetClassNameW(dlg, cls, 32);
    if (wcscmp(cls, L"#32770")) return false;
    if (GetDlgItem(dlg, IDOK) && NameEdit(dlg) && (HasChildClass(dlg, L"DirectUIHWND") || HasChildClass(dlg, L"SHELLDLL_DefView"))) return true;
    // "Browse For Folder" (SHBrowseForFolder) with a text field: can be filled in
    return GetDlgItem(dlg, IDOK) && GetDlgItem(dlg, 0x3744) && HasChildClass(dlg, L"SysTreeView32");
}

HWND FolderEdit(HWND dlg) { return GetDlgItem(dlg, 0x3744); }

// marks for the Mac bar (WacOSWindow.dll, inside the program) to hide what it draws around
// the window; repositioning without changing anything makes it re-evaluate right away
void Mark(HWND h, bool on) {
    if (on) SetPropW(h, L"ShellDialogoPorFora", (HANDLE)1); else RemovePropW(h, L"ShellDialogoPorFora");
    SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
}

void Unveil(HWND h) {
    auto it = g_veiled.find(h);
    if (it == g_veiled.end()) return;
    if (IsWindow(h)) Mark(h, false);
    if (IsWindow(h)) {
        SetLayeredWindowAttributes(h, 0, 255, LWA_ALPHA);
        if (!it->second.hadLayered) SetWindowLongPtrW(h, GWL_EXSTYLE, GetWindowLongPtrW(h, GWL_EXSTYLE) & ~WS_EX_LAYERED);
    }
    g_veiled.erase(it);
}

void Veil(HWND h) {
    LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    bool had = (ex & WS_EX_LAYERED) != 0;
    if (!had && !SetWindowLongPtrW(h, GWL_EXSTYLE, ex | WS_EX_LAYERED)) return;  // elevated program: leave it
    if (!SetLayeredWindowAttributes(h, 0, 0, LWA_ALPHA)) { if (!had) SetWindowLongPtrW(h, GWL_EXSTYLE, ex); return; }
    g_veiled[h] = { GetTickCount(), had };
    Mark(h, true);
}

void CALLBACK VeilTimer(HWND, UINT, UINT_PTR, DWORD) {  // safety: nothing stays invisible by mistake
    DWORD now = GetTickCount();
    std::vector<HWND> late;
    for (auto& [h, v] : g_veiled) {
        if (!IsWindow(h)) { late.push_back(h); continue; }
        bool busy;
        { std::lock_guard<std::mutex> lk(g_mu); busy = g_busy.count(h) > 0; }
        if (!busy && now - v.at > 700) late.push_back(h);
    }
    for (HWND h : late) Unveil(h);
    if (g_veiled.empty()) { KillTimer(nullptr, g_veilTimer); g_veilTimer = 0; }
}

// Special folders by the name the address bar shows. In them the bar doesn't bring the path, but the name
// ("Address: Desktop", "Endereço: Área de Trabalho", "Bibliotecas\Documentos"): the current folder came out empty, the Finder
// opened in Documents instead of where the program was and the original's entry into the chosen folder wasn't confirmed
// (issue #15, 22/11/2026). Name → path of all Windows known folders that have a path, built once.
std::wstring KnownFolderByName(const std::wstring& name) {
    static std::mutex mu;
    static std::map<std::wstring, std::wstring> byName;
    static bool built = false;
    std::lock_guard<std::mutex> lk(mu);
    if (!built) {
        built = true;
        HRESULT ci = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        IKnownFolderManager* km = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_KnownFolderManager, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&km))) && km) {
            KNOWNFOLDERID* ids = nullptr; UINT n = 0;
            if (SUCCEEDED(km->GetFolderIds(&ids, &n))) {
                for (UINT i = 0; i < n; i++) {
                    IKnownFolder* kf = nullptr;
                    if (FAILED(km->GetFolder(ids[i], &kf)) || !kf) continue;
                    PWSTR path = nullptr;
                    if (SUCCEEDED(kf->GetPath(0, &path)) && path) {
                        DWORD a = GetFileAttributesW(path);
                        if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) {
                            // the names the bar may show: the known folder's ("Desktop"), the folder's own
                            // translated ("Área de Trabalho", which the bar uses) and the name on disk
                            std::vector<std::wstring> nomes{ PathFindFileNameW(path) };
                            auto nome = [&](IShellItem* it) {
                                PWSTR dn = nullptr;
                                if (it && SUCCEEDED(it->GetDisplayName(SIGDN_NORMALDISPLAY, &dn)) && dn) { nomes.push_back(dn); CoTaskMemFree(dn); }
                                if (it) it->Release();
                            };
                            IShellItem* it = nullptr;
                            if (SUCCEEDED(kf->GetShellItem(0, IID_PPV_ARGS(&it)))) nome(it);
                            it = nullptr;
                            if (SUCCEEDED(SHCreateItemFromParsingName(path, nullptr, IID_PPV_ARGS(&it)))) nome(it);
                            // the same name in two (the user's Desktop and the public one): the user's wins
                            static const std::wstring perfil = [] { wchar_t p[MAX_PATH] = {}; GetEnvironmentVariableW(L"USERPROFILE", p, MAX_PATH); return std::wstring(p); }();
                            auto doUsuario = [&](const std::wstring& p) { return !perfil.empty() && !_wcsnicmp(p.c_str(), perfil.c_str(), perfil.size()); };
                            for (auto& n : nomes) {
                                std::wstring k = n; for (auto& ch : k) ch = towlower(ch);
                                auto [pos, novo] = byName.emplace(k, path);
                                if (!novo && !doUsuario(pos->second) && doUsuario(path)) pos->second = path;
                            }
                        }
                    }
                    if (path) CoTaskMemFree(path);
                    kf->Release();
                }
                CoTaskMemFree(ids);
            }
            km->Release();
        }
        if (SUCCEEDED(ci)) CoUninitialize();
    }
    std::wstring k = name; for (auto& ch : k) ch = towlower(ch);
    auto it = byName.find(k);
    return it == byName.end() ? L"" : it->second;
}

// Folder where the original window is: the address bar has the text "Endereço: C:\..." / "Address: ...".
// byName: the bar only brought the name (special folder) and the path came from KnownFolderByName, which can be wrong when
// two folders have the same name ("Vídeos" of the user and a "Videos" inside OneDrive Pictures).
std::wstring CurrentFolder(HWND dlg, bool* porNome = nullptr) {
    struct C { std::wstring found, name; } c;
    EnumChildWindows(dlg, [](HWND w, LPARAM p) -> BOOL {
        wchar_t cls[32]; GetClassNameW(w, cls, 32);
        if (wcscmp(cls, L"ToolbarWindow32")) return TRUE;
        std::wstring t = Text(w);
        size_t colon = t.find(L": ");
        if (colon == std::wstring::npos) return TRUE;
        std::wstring path = t.substr(colon + 2);
        DWORD a = GetFileAttributesW(path.c_str());
        if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) { ((C*)p)->found = path; return FALSE; }
        if (((C*)p)->name.empty() && !path.empty()) ((C*)p)->name = path;  // special folder: only the name
        return TRUE;
    }, (LPARAM)&c);
    if (c.found.empty() && !c.name.empty()) {
        std::wstring n = c.name;
        if (size_t s = n.find_last_of(L'\\'); s != std::wstring::npos) n = n.substr(s + 1);  // "Bibliotecas\Documentos"
        c.found = KnownFolderByName(n);
        if (porNome) *porNome = true;
    }
    return c.found;
}

bool SameFolder(const std::wstring& a, const std::wstring& b);
// Enters the folder via the original window's address bar (the text box of "Address Band Root", which exists even
// hidden behind the breadcrumb path): text + Enter, without the OK. Issue #35 (Illustrator and other Adobe ones): with the
// folder in the name field + OK, their dialog closed and saved "Sem título-1" in the previous folder. true = the original
// is in the folder; false = it didn't work (no bar, or it didn't enter within 4 s): follow the old way.
bool EntraPelaBarra(HWND dlg, const std::wstring& dir) {
    struct C { HWND combo = nullptr; } c;
    EnumChildWindows(dlg, [](HWND w, LPARAM p) -> BOOL {
        wchar_t cls[32] = {}; GetClassNameW(w, cls, 32);
        if (wcscmp(cls, L"ComboBoxEx32")) return TRUE;
        for (HWND a = GetParent(w); a; a = GetParent(a)) {
            wchar_t pc[32] = {}; GetClassNameW(a, pc, 32);
            if (!wcscmp(pc, L"Address Band Root")) { ((C*)p)->combo = w; return FALSE; }
        }
        return TRUE;
    }, (LPARAM)&c);
    if (!c.combo) return false;
    DWORD_PTR r = 0;
    HWND edit = SendMessageTimeoutW(c.combo, CBEM_GETEDITCONTROL, 0, 0, SMTO_ABORTIFHUNG, 3000, &r) ? (HWND)r : nullptr;
    if (!edit) return false;
    SendMessageTimeoutW(edit, WM_SETTEXT, 0, (LPARAM)dir.c_str(), SMTO_ABORTIFHUNG, 3000, nullptr);
    SendMessageTimeoutW(edit, WM_KEYDOWN, VK_RETURN, 0x001C0001, SMTO_ABORTIFHUNG, 3000, nullptr);
    SendMessageTimeoutW(edit, WM_CHAR, L'\r', 0x001C0001, SMTO_ABORTIFHUNG, 3000, nullptr);
    SendMessageTimeoutW(edit, WM_KEYUP, VK_RETURN, 0xC01C0001, SMTO_ABORTIFHUNG, 3000, nullptr);
    ULONGLONG ate = GetTickCount64() + 4000;
    while (IsWindow(dlg) && GetTickCount64() < ate) {
        Sleep(40);
        if (SameFolder(CurrentFolder(dlg), dir)) return true;
    }
    return false;
}

bool SameFolder(const std::wstring& a, const std::wstring& b) {
    if (a.empty() || b.empty()) return false;
    std::wstring x = a, y = b;
    while (x.size() > 3 && x.back() == L'\\') x.pop_back();
    while (y.size() > 3 && y.back() == L'\\') y.pop_back();
    return !_wcsicmp(x.c_str(), y.c_str());
}

struct Request {
    HWND dlg, owner;
    int mode = 0;  // 0 open, 1 save, 2 folder
    std::vector<std::pair<std::wstring, std::wstring>> types;
    int type = 0;
    std::wstring name, folder;
};

Request Read(HWND dlg) {
    Request r;
    r.dlg = dlg;
    r.owner = GetWindow(dlg, GW_OWNER);
    std::wstring ok = Text(GetDlgItem(dlg, IDOK));
    for (auto& ch : ok) ch = towlower(ch);
    HWND combo = TypeCombo(dlg);
    // the OK text in the Windows language: before only "salv"/"save" and "pasta"/"folder", and on Korean Windows
    // ("저장(&S)", "폴더 선택") the Save window opened the Finder in Open mode: the typed name didn't count and the OK
    // just beeped (21/11/2026, saving a file through the Claude app)
    auto has = [&](std::initializer_list<const wchar_t*> ws) { for (auto w : ws) if (ok.find(w) != std::wstring::npos) return true; return false; };
    if (has({ L"salv", L"save", L"저장", L"保存", L"guard", L"enregistr", L"speicher", L"сохран", L"zapisz", L"kaydet" })) r.mode = 1;
    else if (has({ L"pasta", L"folder", L"폴더", L"フォルダー", L"文件夹", L"資料夾", L"carpeta", L"dossier", L"ordner", L"cartella", L"папк", L"klasör" }) || !combo) r.mode = 2;
    if (combo) {  // "Imagens (*.png;*.jpg)" → description + patterns
        // with a timeout, like Text(): the combo belongs to the program that requested the window; busy, it held up the Shell
        auto cb = [&](UINT m, WPARAM w, LPARAM l) -> LRESULT {
            DWORD_PTR res = 0;
            return SendMessageTimeoutW(combo, m, w, l, SMTO_ABORTIFHUNG, g_textMs, &res) ? (LRESULT)res : CB_ERR;
        };
        int n = (int)cb(CB_GETCOUNT, 0, 0);
        for (int i = 0; i < n && i < 64; i++) {
            wchar_t buf[512] = {};
            LRESULT len = cb(CB_GETLBTEXTLEN, i, 0);
            if (len < 0 || len >= 511) continue;
            cb(CB_GETLBTEXT, i, (LPARAM)buf);
            std::wstring t = buf, desc = t, spec = L"*.*";
            size_t o = t.rfind(L'('), c = t.rfind(L')');
            if (o != std::wstring::npos && c != std::wstring::npos && c > o) {
                spec = t.substr(o + 1, c - o - 1);
                desc = t.substr(0, o);
                while (!desc.empty() && desc.back() == L' ') desc.pop_back();
            }
            for (auto& ch : spec) if (ch == L',' ) ch = L';';
            r.types.push_back({ desc.empty() ? t : desc, spec });
        }
        r.type = std::max(0, (int)cb(CB_GETCURSEL, 0, 0));
    }
    // Save detected by structure, not just by the button text: the Windows Open window always has the name field 1148
    // (ComboBoxEx32); the Save one doesn't, the name sits in an Edit 1001 inside FloatNotifySink. The button is born with the
    // template text ("Abrir") and the program swaps it later; read early, a browser's "Save as" opened the Finder
    // in Open mode (issue #8, 21/11/2026), and in other languages ("Guardar", "Speichern") the word didn't match.
    if (r.mode == 0 && !Item(dlg, 1148) && !Item(dlg, 1152)) { HWND e, t; FloatCombos(dlg, e, t); if (e) r.mode = 1; }
    if (!NameEdit(dlg) && FolderEdit(dlg)) r.mode = 2;
    r.name = NameEdit(dlg) ? Text(NameEdit(dlg)) : L"";
    r.folder = CurrentFolder(dlg);
    return r;
}

std::mutex g_lastMu;
std::wstring g_lastSaved;
ULONGLONG g_lastSavedAt = 0;

void Finish(const Request& r, const std::vector<std::wstring>& paths, int type) {
    if (!IsWindow(r.dlg)) return;  // the program already closed the window
    if (paths.empty()) { PostMessageW(r.dlg, WM_COMMAND, IDCANCEL, 0); return; }
    g_textMs = 2000;
    Responde(r.dlg, 10000);
    if (r.mode == 1) { std::lock_guard<std::mutex> lk(g_lastMu); g_lastSaved = paths[0]; g_lastSavedAt = GetTickCount64(); }
    if (HWND combo = TypeCombo(r.dlg); combo && type >= 0 && type != r.type) {
        SendMessageTimeoutW(combo, CB_SETCURSEL, type, 0, SMTO_NORMAL, 3000, nullptr);
        SendMessageTimeoutW(r.dlg, WM_COMMAND, MAKEWPARAM(1136, CBN_SELCHANGE), (LPARAM)combo, SMTO_NORMAL, 3000, nullptr);
    }
    HWND edit = NameEdit(r.dlg);
    if (!edit) edit = FolderEdit(r.dlg);
    std::wstring value = paths[0];
    if (paths.size() > 1) {  // several: enters the folder and then lists the names in quotes
        std::wstring dir = paths[0].substr(0, paths[0].find_last_of(L'\\'));
        PoeTexto(r.dlg, edit, dir);
        SendMessageTimeoutW(r.dlg, WM_COMMAND, IDOK, 0, SMTO_NORMAL, 10000, nullptr);
        value.clear();
        for (auto& p : paths) value += L"\"" + std::wstring(PathFindFileNameW(p.c_str())) + L"\" ";
    } else if (r.mode != 2 && edit == NameEdit(r.dlg)) {
        // Just one: the original first enters the chosen folder and receives only the name. With the whole path in the field it
        // saves correctly, but stays "in" the folder where it opened, and programs that build the destination with GetFolder +
        // GetFileName (Photoshop, Figma: issue #15, 21/11/2026) wrote to the initial folder, not the chosen one.
        size_t cut = paths[0].find_last_of(L'\\');
        std::wstring dir = cut == std::wstring::npos ? L"" : paths[0].substr(0, cut);
        if (dir.size() == 2) dir += L'\\';
        // Already "in" the chosen folder only counts with the path read on the bar: by name (special folder) it may be another one of
        // the same name, and then the file went to the wrong folder with the wrong name (ScreenRec: saved one folder up,
        // with the original name; issue #8, 23/11/2026). Entering the same folder again does no harm.
        bool porNome = false;
        std::wstring atual = CurrentFolder(r.dlg, &porNome);
        bool jaNela = !porNome && SameFolder(atual, dir);
        Log(L"  original em '%ls'%ls; escolhida '%ls'", atual.c_str(), porNome ? L" (pelo nome)" : L"", dir.c_str());
        if (jaNela) value = PathFindFileNameW(paths[0].c_str());
        if (!dir.empty() && !jaNela && EntraPelaBarra(r.dlg, dir)) {
            Log(L"  original na pasta escolhida pela barra de endereço");
            value = PathFindFileNameW(paths[0].c_str());
            jaNela = true;
        }
        if (!dir.empty() && !jaNela) {
            PoeTexto(r.dlg, edit, dir);
            SendMessageTimeoutW(r.dlg, WM_COMMAND, IDOK, (LPARAM)GetDlgItem(r.dlg, IDOK), SMTO_NORMAL, 10000, nullptr);
            bool entrou = false;
            ULONGLONG ate = GetTickCount64() + 10000;  // OneDrive/network folder and a busy program may take a while
            while (IsWindow(r.dlg) && !entrou && GetTickCount64() < ate) { Sleep(40); if (Responde(r.dlg, 2000)) entrou = SameFolder(CurrentFolder(r.dlg), dir); }
            if (!IsWindow(r.dlg)) return;
            if (entrou) value = PathFindFileNameW(paths[0].c_str());  // without confirming the folder, it goes on with the whole path
            Log(L"  original na pasta escolhida: %ls (está em '%ls')", entrou ? L"sim" : L"não (vai o caminho inteiro)", CurrentFolder(r.dlg).c_str());
        }
    }
    // the window may recreate the name field when changing folder: the previous one no longer counts
    Responde(r.dlg, 10000);
    if (HWND e2 = NameEdit(r.dlg); e2 && e2 != edit && r.mode != 2) { Log(L"  o campo do nome mudou ao trocar de pasta"); edit = e2; }
    // Only the name: checks again that the original is still in the chosen folder (the program may change the folder when changing the
    // type or recreating the field). If it left, the whole path goes.
    if (r.mode == 1 && paths.size() == 1 && value.find(L'\\') == std::wstring::npos) {
        std::wstring dir = paths[0].substr(0, paths[0].find_last_of(L'\\'));
        if (dir.size() == 2) dir += L'\\';
        std::wstring atual = CurrentFolder(r.dlg);
        if (!SameFolder(atual, dir)) { Log(L"  a original saiu da pasta escolhida ('%ls'): vai o caminho inteiro", atual.c_str()); value = paths[0]; }
    }
    bool nomeOk = PoeTexto(r.dlg, edit, value);
    if (!nomeOk) {  // the field may have been recreated: search again and try once more
        Responde(r.dlg, 5000);
        if (HWND e3 = r.mode != 2 ? NameEdit(r.dlg) : nullptr; e3) edit = e3;
        nomeOk = PoeTexto(r.dlg, edit, value);
    }
    if (!nomeOk) Log(L"  o campo do nome não ficou com o escolhido ('%ls')", Text(edit).c_str());
    // The program may change the name AFTERWARDS, when handling the folder or type change (Illustrator puts back
    // "Sem título-1": issue #35, 23/11/2026). The name must stay equal across 3 consecutive checks (~300 ms) before the OK.
    if (nomeOk && r.mode != 2) {
        int iguais = 0, refeitos = 0;
        for (int i = 0; i < 25 && iguais < 3 && IsWindow(r.dlg); i++) {
            Sleep(100);
            Responde(r.dlg, 2000);
            if (HWND e4 = NameEdit(r.dlg); e4 && e4 != edit) edit = e4;
            if (Text(edit) == value) { iguais++; continue; }
            iguais = 0; refeitos++;
            Log(L"  o programa trocou o nome para '%ls': escrevendo de novo", Text(edit).c_str());
            PoeTexto(r.dlg, edit, value);
        }
        if (refeitos) Log(L"  nome %ls depois de %d troca(s) do programa", iguais >= 3 ? L"firme" : L"ainda instável", refeitos);
    }
    if (!IsWindow(r.dlg)) return;
    PostMessageW(r.dlg, WM_COMMAND, IDOK, (LPARAM)GetDlgItem(r.dlg, IDOK));
    // The original (off-screen) may open a question after the OK: "already exists, replace?" or an invalid-name
    // warning, which was born off-screen along with it: the program stayed stuck until someone pressed Esc (Firefox, issue #8,
    // 21/11/2026). Message boxes (#32770) become the Mac alert in the middle of the screen (alertas.cpp, which no longer uses
    // the original's place when it is off-screen); any other comes to the middle of the screen, in front.
    bool reenviou = false;
    for (int i = 0; i < 60 && IsWindow(r.dlg); i++) {
        Sleep(50);
        HWND pop = GetWindow(r.dlg, GW_ENABLEDPOPUP);
        if (!pop || pop == r.dlg) {
            // choose folder (VS Code "Open Folder", issue #8): with a folder's path in the field, the original's OK
            // enters it instead of returning it and the window stayed open off-screen (the program did nothing).
            // Already inside the folder, the empty field + OK chooses the current folder. Only after it is REALLY in the chosen
            // folder: with fixed 400 ms, in a folder that takes long to open (OneDrive, network, slower PC) the OK went earlier
            // and the program received the folder where the window opened (Illustrator, Figma, Photoshop: issue #15, 22/11/2026).
            if (r.mode == 2 && !reenviou && i >= 4 && Responde(r.dlg, 5000) && (SameFolder(CurrentFolder(r.dlg), paths[0]) || i >= 50)) {
                reenviou = true;
                Log(L"  a original entrou na pasta: confirma a pasta atual (%ls)", SameFolder(CurrentFolder(r.dlg), paths[0]) ? L"a escolhida" : L"não confirmada");
                if (edit) PoeTexto(r.dlg, edit, L"");
                PostMessageW(r.dlg, WM_COMMAND, IDOK, (LPARAM)GetDlgItem(r.dlg, IDOK));
            }
            continue;
        }
        wchar_t pcls[16] = {}; GetClassNameW(pop, pcls, 16);
        if (!wcscmp(pcls, L"#32770") && shell::Setting(L"alertas_mac", L"1") != L"0") { Log(L"  a original perguntou algo: vai para o alerta do Mac"); break; }
        RECT pr; GetWindowRect(pop, &pr);
        HMONITOR mon = MonitorFromWindow(r.owner ? r.owner : GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO mi{ sizeof(mi) }; GetMonitorInfoW(mon, &mi);
        int w = pr.right - pr.left, h = pr.bottom - pr.top;
        SetWindowPos(pop, HWND_TOP, (mi.rcWork.left + mi.rcWork.right - w) / 2, (mi.rcWork.top + mi.rcWork.bottom - h) / 3, 0, 0, SWP_NOSIZE | SWP_SHOWWINDOW);
        SetLayeredWindowAttributes(pop, 0, 255, LWA_ALPHA);
        SetForegroundWindow(pop);
        Log(L"  aviso da original trazido para a tela");
        break;
    }
}

// Does the program accept several files? The item list of the original window tells (SelectionPattern).
// Without this the Finder always received "just one" and sending several kept only the first.
bool AllowsMultiple(HWND dlg) {
    bool multi = false;
    HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IUIAutomation* uia = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&uia))) && uia) {
        IUIAutomationElement* root = nullptr;
        if (SUCCEEDED(uia->ElementFromHandle(dlg, &root)) && root) {
            VARIANT v; v.vt = VT_I4; v.lVal = UIA_ListControlTypeId;
            IUIAutomationCondition* cond = nullptr;
            uia->CreatePropertyCondition(UIA_ControlTypePropertyId, v, &cond);
            IUIAutomationElementArray* arr = nullptr;
            if (cond && SUCCEEDED(root->FindAll(TreeScope_Descendants, cond, &arr)) && arr) {
                int n = 0; arr->get_Length(&n);
                for (int i = 0; i < n && !multi; i++) {
                    IUIAutomationElement* e = nullptr; arr->GetElement(i, &e);
                    if (!e) continue;
                    IUIAutomationSelectionPattern* sp = nullptr;
                    if (SUCCEEDED(e->GetCurrentPatternAs(UIA_SelectionPatternId, IID_PPV_ARGS(&sp))) && sp) {
                        BOOL can = FALSE;
                        if (SUCCEEDED(sp->get_CurrentCanSelectMultiple(&can)) && can) multi = true;
                        sp->Release();
                    }
                    e->Release();
                }
                arr->Release();
            }
            if (cond) cond->Release();
            root->Release();
        }
        uia->Release();
    }
    if (SUCCEEDED(co)) CoUninitialize();
    return multi;
}

// Native (Shell inside explorer): the Finder in choose mode runs on a thread of explorer itself, via
// MacDialogo.dll (the same one that swaps Open/Save inside programs), without WacOSFinder.exe. A single
// thread, always the same (the choose window lives in it); one request at a time. -1 = unavailable.
struct PedidoEmbutido { std::wstring args; int code = -1; HANDLE done = nullptr; };
PedidoEmbutido* g_pedido;
HANDLE g_evPedido;
std::mutex g_embMu;
DWORD g_embTid;
int(WINAPI* g_escolher)(const wchar_t*);

int Embutido(HWND dlg, const std::wstring& args) {
    static std::once_flag once;
    std::call_once(once, [] {
        HMODULE m = LoadLibraryW(L"MacDialogo.dll");
        g_escolher = m ? (int(WINAPI*)(const wchar_t*))GetProcAddress(m, "MacEscolher") : nullptr;
        if (!g_escolher) { Log(L"MacDialogo.dll indisponível: Abrir/Salvar por fora pelo exe"); return; }
        g_evPedido = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        std::thread([] {
            g_embTid = GetCurrentThreadId();
            OleInitialize(nullptr);
            for (;;) {  // waits for requests without ceasing to handle messages (the hidden window receives system notices)
                DWORD w = MsgWaitForMultipleObjects(1, &g_evPedido, FALSE, INFINITE, QS_ALLINPUT);
                if (w == WAIT_OBJECT_0) {
                    if (PedidoEmbutido* p = g_pedido) { p->code = g_escolher(p->args.c_str()); SetEvent(p->done); }
                    continue;
                }
                MSG m;
                while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
            }
        }).detach();
    });
    if (!g_escolher) return -1;
    std::lock_guard<std::mutex> lk(g_embMu);
    PedidoEmbutido p;
    p.args = args;
    p.done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_pedido = &p;
    SetEvent(g_evPedido);
    bool fechou = false;
    while (WaitForSingleObject(p.done, 250) == WAIT_TIMEOUT)
        if (!fechou && (!IsWindow(dlg) || g_stopping)) {  // the program gave up (or the Shell is exiting): cancel
            for (HWND w = FindWindowW(L"ArquivosEscolher", nullptr); w; w = FindWindowExW(nullptr, w, L"ArquivosEscolher", nullptr))
                if (GetWindowThreadProcessId(w, nullptr) == g_embTid) PostMessageW(w, WM_CLOSE, 0, 0);
            fechou = true;
        }
    g_pedido = nullptr;
    CloseHandle(p.done);
    return p.code;
}

void LerResultado(const wchar_t* res, std::vector<std::wstring>& paths, int& type) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, res, L"r, ccs=UTF-8") || !f) return;
    wchar_t line[2048];
    while (fgetws(line, 2048, f)) {
        std::wstring l = line;
        while (!l.empty() && (l.back() == L'\n' || l.back() == L'\r')) l.pop_back();
        if (l.rfind(L"tipo=", 0) == 0) type = _wtoi(l.c_str() + 5);
        else if (!l.empty()) paths.push_back(l);
    }
    fclose(f);
}

void Serve(Request r) {
    std::wstring finder = shell::dir + L"\\" EXE_FINDER;
    wchar_t tmp[MAX_PATH], res[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    GetTempFileNameW(tmp, L"dlg", 0, res);
    // quotes the way the Finder's CommandLineToArgvW understands: backslashes before a quote double and inner quotes are
    // escaped. Just wrapping in quotes broke everything with a "D:\" folder (the backslash escaped the quote) or a name with
    // quotes: the Finder opened as a common window, in the user's folder, without the Save (issue #19, Dia Browser, 21/11/2026)
    auto q = [](const std::wstring& s) {
        std::wstring r = L"\""; size_t bs = 0;
        for (wchar_t c : s) {
            if (c == L'\\') { bs++; continue; }
            if (c == L'"') { r.append(bs * 2 + 1, L'\\'); r += L'"'; bs = 0; continue; }
            r.append(bs, L'\\'); bs = 0; r += c;
        }
        r.append(bs * 2, L'\\'); r += L'"';
        return r;
    };
    std::wstring start = r.folder;
    if (start.empty()) { PWSTR d = nullptr; if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &d))) { start = d; CoTaskMemFree(d); } }
    std::wstring cmd = q(finder) + L" " + q(start) + L" --lista --escolher " + (r.mode == 1 ? L"salvar" : r.mode == 2 ? L"pasta" : L"abrir");
    if (r.mode == 1) cmd += L" --sem-confirmar";  // the one that confirms the replacement is the original window (it becomes the Mac alert, alertas.cpp)
    if (r.mode == 0 && AllowsMultiple(r.dlg)) cmd += L" --multi";  // several files at once (browser upload etc.)
    if (!r.types.empty() && r.mode != 2) {
        std::wstring t;
        for (auto& [d, sp] : r.types) { if (!t.empty()) t += L"||"; t += d + L"|" + sp; }
        cmd += L" --tipos " + q(t) + L" --tipo " + std::to_wstring(r.type);
    }
    if (!r.name.empty()) cmd += L" --nome " + q(r.name);
    cmd += L" --resultado " + q(res);
    if (r.owner) cmd += L" --pai " + std::to_wstring((ULONG_PTR)r.owner);
    Log(L"diálogo por fora: %ls", cmd.c_str());
    STARTUPINFOW si{ sizeof(si) };
    PROCESS_INFORMATION pi{};
    std::vector<std::wstring> paths;
    int type = -1;
    // Straight to the reserve Finder (already open and hidden): without opening a process just to hand the
    // request to it, the window appears immediately. Without a reserve, it opens the Finder as before.
    int embutido = shell::nativo ? Embutido(r.dlg, cmd.substr(q(finder).size() + 1)) : -1;  // native: here in explorer
    if (embutido >= 0) Log(L"  embutido no explorer (%d)", embutido);
    HANDLE proc = nullptr; HWND spare = shell::nativo ? nullptr : FindWindowW(L"ArquivosJanela", L"\u200BArquivosReserva");
    if (spare) {
        DWORD rpid = 0; GetWindowThreadProcessId(spare, &rpid);
        proc = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, rpid);
        AllowSetForegroundWindow(rpid);
        COPYDATASTRUCT cd{ 0x41525156 /*'ARQV'*/, (DWORD)((cmd.size() + 1) * sizeof(wchar_t)), (void*)cmd.c_str() };
        DWORD_PTR ok = 0;
        // Reserve busy (still preparing): the request stays in its queue and is served later. Timing out
        // isn't a refusal; before, another Finder opened and TWO save windows appeared in Ableton (16/11/2026).
        if (proc) {
            SetLastError(0);
            LRESULT sent = SendMessageTimeoutW(spare, WM_COPYDATA, 0, (LPARAM)&cd, SMTO_ABORTIFHUNG, 3000, &ok);
            bool tarde = !sent && GetLastError() == ERROR_TIMEOUT && IsWindow(spare);
            if (tarde) Log(L"  reserva do Finder demorou; o pedido segue com ela");
            else if (!sent || !ok) { CloseHandle(proc); proc = nullptr; }
        }
        if (proc) Log(L"  pela reserva do Finder");
    }
    if (embutido < 0 && !proc && CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        AllowSetForegroundWindow(pi.dwProcessId);
        CloseHandle(pi.hThread);
        proc = pi.hProcess;
        spare = nullptr;
    }
    if (embutido >= 0) {
        if (embutido == 0) LerResultado(res, paths, type);
    } else if (proc) {
        { std::lock_guard<std::mutex> lk(g_mu); g_finderTid[r.dlg] = spare ? 0 : pi.dwThreadId; g_finderWnd[r.dlg] = spare; }
        while (WaitForSingleObject(proc, 250) == WAIT_TIMEOUT)
            if (!IsWindow(r.dlg)) {  // o programa desistiu
                if (spare) PostMessageW(spare, WM_CLOSE, 0, 0); else PostThreadMessageW(pi.dwThreadId, WM_QUIT, 0, 0);
                break;
            }
        DWORD code = 1;
        GetExitCodeProcess(proc, &code);
        CloseHandle(proc);
        if (code == 0) {
            FILE* f = nullptr;
            if (!_wfopen_s(&f, res, L"r, ccs=UTF-8") && f) {
                wchar_t line[2048];
                while (fgetws(line, 2048, f)) {
                    std::wstring l = line;
                    while (!l.empty() && (l.back() == L'\n' || l.back() == L'\r')) l.pop_back();
                    if (l.rfind(L"tipo=", 0) == 0) type = _wtoi(l.c_str() + 5);
                    else if (!l.empty()) paths.push_back(l);
                }
                fclose(f);
            }
        }
    } else {  // no Finder: returns the original window to the screen
        SetWindowPos(r.dlg, nullptr, 100, 100, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
        SetLayeredWindowAttributes(r.dlg, 0, 255, LWA_ALPHA);
    }
    DeleteFileW(res);
    if (g_stopping) return;  // the original was already returned to the screen by Stop: it stays with the user
    Finish(r, paths, type);
    Log(L"  %ls", paths.empty() ? L"cancelado" : paths[0].c_str());
    std::lock_guard<std::mutex> lk(g_mu);
    g_busy.erase(r.dlg);
    g_origPos.erase(r.dlg);
    g_finderTid.erase(r.dlg);
    g_finderWnd.erase(r.dlg);
}

void CALLBACK OnDialog(HWINEVENTHOOK, DWORD ev, HWND hwnd, LONG obj, LONG child, DWORD, DWORD);

// Windows built by the program itself (GetSaveFileName with a template, e.g. Ableton) gain the Explorer
// area and the name field a bit AFTER appearing: at first glance they aren't yet "file"
// ones. They stay invisible and are looked at again every 15 ms for up to 600 ms.
std::map<HWND, DWORD> g_recheck;
UINT_PTR g_recheckTimer;
void CALLBACK RecheckTimer(HWND, UINT, UINT_PTR, DWORD) {
    DWORD now = GetTickCount();
    std::vector<HWND> ready, gone;
    for (auto& [h, at] : g_recheck) {
        if (!IsWindow(h)) { gone.push_back(h); continue; }
        if (IsFileDialog(h)) ready.push_back(h);
        else if (now - at > 600) gone.push_back(h);
    }
    for (HWND h : gone) {
        g_recheck.erase(h);
        if (IsWindow(h)) {
            wchar_t t[80] = {}; GetWindowTextW(h, t, 80);
            Log(L"diálogos por fora: \"%ls\" não é de arquivos (nome %d, ok %d, área %d)", t, Item(h, 1148) != nullptr, GetDlgItem(h, IDOK) != nullptr,
                HasChildClass(h, L"DirectUIHWND") || HasChildClass(h, L"SHELLDLL_DefView"));
            Unveil(h);
        }
    }
    for (HWND h : ready) {
        g_recheck.erase(h);
        Log(L"diálogos por fora: reconhecida na segunda olhada");
        OnDialog(nullptr, EVENT_SYSTEM_DIALOGSTART, h, OBJID_WINDOW, CHILDID_SELF, 0, 0);
    }
    if (g_recheck.empty() && g_recheckTimer) { KillTimer(nullptr, g_recheckTimer); g_recheckTimer = 0; }
}

void CALLBACK OnDialog(HWINEVENTHOOK, DWORD ev, HWND hwnd, LONG obj, LONG child, DWORD, DWORD) {
    if (obj != OBJID_WINDOW || child != CHILDID_SELF || !hwnd) return;
    wchar_t cls[16] = {}; GetClassNameW(hwnd, cls, 16);
    if (wcscmp(cls, L"#32770")) return;
    DWORD pid = 0; GetWindowThreadProcessId(hwnd, &pid);
    if (pid == g_selfPid) return;
    // Store apps picker (PickerHost.exe, e.g. "Add exclusion" of Windows Security): the answer
    // written in the dialog doesn't come back to the app, and the hidden original left the app window disabled (couldn't
    // click, 09/11/2026). The Windows dialog stays.
    {
        static std::map<DWORD, bool> picker;
        auto it = picker.find(pid);
        if (it == picker.end()) {
            bool is = false;
            if (HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
                wchar_t path[MAX_PATH] = {}; DWORD n = MAX_PATH;
                if (QueryFullProcessImageNameW(hp, 0, path, &n)) is = !_wcsicmp(PathFindFileNameW(path), L"PickerHost.exe");
                CloseHandle(hp);
            }
            if (picker.size() > 512) picker.clear();
            it = picker.emplace(pid, is).first;
        }
        if (it->second) return;
    }
    if (ev == EVENT_OBJECT_CREATE) {  // born invisible until we know what it is
        if (GetKeyState(VK_SHIFT) & 0x8000) return;
        Veil(hwnd);
        if (!g_veilTimer) g_veilTimer = SetTimer(nullptr, 0, 120, VeilTimer);
        return;
    }
    if (!IsFileDialog(hwnd)) {
        // it has the controls of the file windows template (list 1120, texts 1091...): still being built, look
        // again; message boxes and other dialogs don't wait
        if (GetDlgItem(hwnd, IDOK) && (GetDlgItem(hwnd, 1120) || GetDlgItem(hwnd, 1091) || HasChildClass(hwnd, L"DUIViewWndClassName")) && !g_recheck.count(hwnd) && !(GetKeyState(VK_SHIFT) & 0x8000)) {
            if (!g_veiled.count(hwnd)) Veil(hwnd);
            if (auto v = g_veiled.find(hwnd); v != g_veiled.end()) v->second.at = GetTickCount();  // the VeilTimer doesn't release it earlier
            g_recheck[hwnd] = GetTickCount();
            if (!g_recheckTimer) g_recheckTimer = SetTimer(nullptr, 0, 15, RecheckTimer);
            return;
        }
        if (!g_recheck.count(hwnd)) Unveil(hwnd);
        return;
    }
    if (GetKeyState(VK_SHIFT) & 0x8000) { Unveil(hwnd); return; }  // escape: the original window
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (g_busy.count(hwnd)) return;
        g_busy.insert(hwnd);
    }
    Request r = Read(hwnd);
    Mark(hwnd, true);  // the program's Mac bar goes away with it
    RECT orig{}; GetWindowRect(hwnd, &orig);
    if (orig.left > -30000) { std::lock_guard<std::mutex> lk(g_mu); g_origPos[hwnd] = orig; }
    // takes the original off the screen; if it can't (elevated program), it stays
    if (!SetWindowPos(hwnd, nullptr, -32000, -32000, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE)) {
        { std::lock_guard<std::mutex> lk(g_mu); g_busy.erase(hwnd); }
        Unveil(hwnd);
        return;
    }
    std::thread(Serve, r).detach();
}

}  // namespace

std::wstring dialogs::LastSaved() {
    std::lock_guard<std::mutex> lk(g_lastMu);
    return GetTickCount64() - g_lastSavedAt < 20000 ? g_lastSaved : L"";
}

void dialogs::Start() {
    if (shell::Setting(L"dialogo_por_fora", L"1") != L"1") return;
    g_selfPid = GetCurrentProcessId();
    g_hook = SetWinEventHook(EVENT_SYSTEM_DIALOGSTART, EVENT_SYSTEM_DIALOGSTART, nullptr, OnDialog, 0, 0,
                             WINEVENT_OUTOFCONTEXT | shell::SemProprio());
    g_objHook = SetWinEventHook(EVENT_OBJECT_CREATE, EVENT_OBJECT_SHOW, nullptr, OnDialog, 0, 0,
                                WINEVENT_OUTOFCONTEXT | shell::SemProprio());
    Log(L"diálogos por fora: %ls", g_hook ? L"ok" : L"falhou");
    // open/save windows that were already open (opened while the Shell was restarting, or left off
    // the screen by a Shell that crashed midway): the Finder serves them now
    std::vector<HWND> open;
    EnumWindows([](HWND h, LPARAM l) -> BOOL {
        DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
        if (pid != g_selfPid && IsWindowVisible(h) && IsFileDialog(h)) ((std::vector<HWND>*)l)->push_back(h);
        return TRUE;
    }, (LPARAM)&open);
    for (HWND h : open) {
        RECT r; GetWindowRect(h, &r);
        Log(L"diálogos por fora: janela de arquivos já aberta%ls", r.left <= -30000 ? L" (estava fora da tela)" : L"");
        OnDialog(nullptr, EVENT_SYSTEM_DIALOGSTART, h, OBJID_WINDOW, CHILDID_SELF, 0, 0);
    }
}

void dialogs::Stop() {
    g_stopping = true;
    if (g_hook) UnhookWinEvent(g_hook);
    if (g_objHook) UnhookWinEvent(g_objHook);
    g_hook = g_objHook = nullptr;
    std::vector<HWND> all;
    for (auto& [h, v] : g_veiled) all.push_back(h);
    for (HWND h : all) Unveil(h);  // nothing stays invisible when the shell exits
    // those being served come back to the screen (otherwise the app has an invisible window and
    // seems stuck) and their Finder closes
    std::lock_guard<std::mutex> lk(g_mu);
    for (HWND h : g_busy) {
        if (!IsWindow(h)) continue;
        auto p = g_origPos.find(h);
        RECT r = p != g_origPos.end() ? p->second : RECT{ 100, 100, 100, 100 };
        SetWindowPos(h, nullptr, r.left, r.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        SetLayeredWindowAttributes(h, 0, 255, LWA_ALPHA);
        auto f = g_finderTid.find(h);
        if (f != g_finderTid.end() && f->second) PostThreadMessageW(f->second, WM_QUIT, 0, 0);
        auto fw = g_finderWnd.find(h);
        if (fw != g_finderWnd.end() && fw->second) PostMessageW(fw->second, WM_CLOSE, 0, 0);
    }
}
