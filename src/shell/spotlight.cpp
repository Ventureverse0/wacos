// Spotlight, like Mac's: glass search field at top of screen (Win+Space or magnifier in menu bar).
// Typing, panel grows in a single column: best result in a card, then Applications,
// System Settings, Documents, Folders, Images (thumbnails), Music and Movies, Others and Web,
// with typed snippet in bold. Sources: apps from Windows Applications folder, Settings pages,
// own file index (indice.cpp, in a thread), a calculator and "Search the Web".
// Keys: ↑/↓ (and ←/→ in thumbnails) select, Enter opens, Ctrl+Enter shows in Files, Esc clears/closes.
#include "shell.h"
#include <condition_variable>
#include <deque>
#include "../comum/simbolos.h"
#include "../comum/composicao.h"  // keyboards with composition (Korean, Japanese, Chinese)
#include <shlobj.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <ctime>
#include <map>
#include <mutex>
#include <thread>
#include <winhttp.h>
#include "../comum/idioma.h"
#include "../menu/context_menu.h"
#include "../comum/vidro.h"
#include <set>
#pragma comment(lib, "winhttp.lib")
#import "C:\\Program Files\\Common Files\\System\\ado\\msado15.dll" no_namespace rename("EOF", "AdoEOF")

namespace {

// New Mac Spotlight measurements (pt): 600 panel, 52 field, 18 radius; single column, with
// best result in a card (56), headers (24), rows (30) and images as thumbnails (68).
// W, FIELD_H, CARD_H and WIN_H change with theme (Metricas(), on each open): Sequoia 720 × 60; Tahoe 640 × 56
float W = 720, FIELD_H = 60, CARD_H = 66;
const float RADIUS = 22, PAD = 12, ROW_H = 36, HEAD_H = 28, TILE = 86, TILE_GAP = 10, MAX_LIST_H = 470;
// app grid (Tahoe Applications mode): before 5 columns of 112 with 64 icons; macOS 26 Apps (guide,
// section 39, measured) is a 764-wide panel with 7 columns of 112 × 92 cells, 77 icons and 18 name
float APP_CELL_H = 92, APP_ICON = 77, APP_COLS = 7, APP_ICON_TOP = 1, APP_NAME_TOP = 76;
const float CHIPS_H = 42;
float WIN_H = FIELD_H + 1 + MAX_LIST_H;  // windows always this size; only glass clip animates
float CIRC_GAP = 12;
// macOS 27 Golden Gate (512 Pixels 2x captures: Spotlight-Search-v2, Spotlight-Actions, Apps): bar is a
// dark smoky capsule 520 × 85 and results come in separate glass panel, 11 below, 30 corners;
// 63.5 rows with 36 icon and selected in light pill (not blue). No capsule with four circles.
float GG_GAP = 0;
const float GG_BAR_W = 520;
// Tahoe, guide macOS26-Theme-Reference (sections 39 and 56, measured with Accessibility): 640 × 56 bar (capsule
// and 4 mode circles, one every 64), 640-wide list, 57 rows with 38 icon, top at 30% of
// screen height; with results, 26 corners
extern int g_mode;
void Metricas() {
    bool t = liquid::On();
    W = t ? (g_mode == 1 ? 764.f : 640.f) : 720.f;  // Tahoe: Apps (Applications mode) is wider
    FIELD_H = t ? 56.f : 60.f;
    CARD_H = t ? 57.f : 66.f;
    CIRC_GAP = t ? 8.f : 12.f;
    GG_GAP = 0;
    if (t && liquid::Golden()) {
        W = g_mode == 1 ? 842.f : GG_BAR_W;  // Apps (Apps.png capture): 842 panel under centered 520 bar
        FIELD_H = 85;
        CARD_H = 63.5f;
        GG_GAP = 11;
    }
    if (liquid::Leopard()) {  // Leopard: 10.5 Spotlight menu, stuck in menu bar on right
        W = 380; FIELD_H = 34; CARD_H = 20;
    }
    WIN_H = FIELD_H + 1 + GG_GAP + MAX_LIST_H;
}
const float LEO_ROW = 20, LEO_COL = 112;  // Leopard: 20 rows and category column
const UINT WM_SP_FILES = WM_APP + 60, WM_SP_ICON = WM_APP + 61, WM_SP_APPS = WM_APP + 62, WM_SP_FRAME = WM_APP + 63, WM_SP_SUGG = WM_APP + 64, WM_SP_FORA = WM_APP + 65;
const UINT_PTR T_SEARCH = 1, T_CARET = 2, T_ICONS = 3, T_REGRAB = 4, T_VOZ = 5;
// issue #321: clicking text field of another app sometimes doesn't deactivate Spotlight (Windows doesn't send
// WM_ACTIVATE): while open, checks front window and closes when it's from another program
const UINT_PTR T_FRENTE = 9;
const UINT WM_SP_VOZ = WM_APP + 66;  // voz.cpp: spoken text (dictated by field microphone)

enum Kind { K_APP, K_SETTING, K_DOC, K_FOLDER, K_IMAGE, K_MEDIA, K_OTHER, K_CALC, K_WEB, K_AI };  // K_AI: Ask Siri (issue #39)

struct Result {