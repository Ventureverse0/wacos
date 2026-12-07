// macOS Sequoia-style Dock. Two windows: the background (rounded acrylic) and, on top, a
// per-pixel alpha window where the icons live (they can grow outside the background during magnification;
// where nothing is drawn, clicks pass through). See docs/dock-e-barra-de-menus.md.
#include "shell.h"
#include <wrl/client.h>
#include "../menu/context_menu.h"
#include "../comum/ajustes_arquivo.h"  // ajarq::GravarTexto (dock-pastas.txt)
#include "../comum/navegador.h"  // folder reading and a disk's folder (shared with Finder)
#include <shellapi.h>
#include <shlobj.h>
#include <dwmapi.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <shellscalingapi.h>
#include <mutex>
#include <thread>
#include "../comum/idioma.h"

namespace {

enum ItemKind { I_APP, I_SEP, I_DOWNLOADS, I_TRASH, I_LAUNCHPAD, I_MINWIN, I_GHOST, I_FOLDER };  // I_FOLDER: user folder (issue #108)
struct Item { ItemKind kind; int app; float cx = 0, size = 0; HWND win = nullptr; bool leaving = false; int ghost = -1; int folder = -1; };  // ghost: app leaving (index in View().ghosts)  // win: minimized window (I_MINWIN); leaving: leaving the Dock  // folder: index in g_folders (I_FOLDER)

// Customization (Settings > Desktop & Dock > Customize the Dock, requested on 20/11/2026, "like MyDockFinder"). A negative
// value = the measured Mac default (the measurements of each theme just below still apply).
float g_espaco = 0;          // dock_espaco: extra space between icons (pt)
float g_folgaPt = 0;         // dock_folga: space between the Dock and maximized windows (pt; the Mac doesn't have it)
float g_margemPt = -1;       // dock_margem: distance from the Dock to the screen edge (pt)
float g_raioPct = -1;        // dock_raio: background rounding, 0 (flat) to 1 (pill)
float g_vidroOpac = -1;      // dock_opacidade: glass tint, 0 (only blur) to 1 (solid)
int g_vidroCor = 0;          // dock_cor: 0 automatic, 1 light, 2 dark, 3 accent color
bool g_mostraSep = true;     // dock_separador: the divider before Downloads and the Trash
bool g_separaAbertos = true; // dock_separar_abertos: the divider between pinned and open apps not in the Dock (issue #49)
bool g_mostraLaunchpad = true;  // dock_launchpad: the Launchpad right after Finder
// issue #65 (for those using another file manager): dock_finder=0 removes Finder from the Dock; it only appears with an
// open window, like an app that is not in the Dock. The Launchpad stays at the beginning.
bool g_mostraFinder = true;
int g_indicador = 0;         // dock_indicador: 0 dot, 1 bar
bool g_minNoIcone = false;   // dock_minimizar_no_icone (issue #8): a minimized window goes to the app icon, with no thumbnail in the Dock
bool g_rotulos = true;       // dock_rotulos: the app name on hover
float g_large = 128;        // maximum magnification size
bool g_magnify = false;
bool g_autohide = false;
bool g_desligado = false;      // hide=off (issue #179): the Dock never appears and reserves no space
bool g_smart = false;        // smart auto-hide: only hides when a window touches the Dock
// Proportions measured in the Sequoia video (80 px icon): the icons touch each other
// (the gap is the margin of the drawing itself), the background is the icon + ~9% at the bottom (where the dot is),
// ~4% on the sides, and sits at ~10% from the screen edge; the divider takes up half an icon.
// Measurements taken from Sequoia Dock screenshots, relative to the visible drawing of the icon (A = 0.8 tile):
// step 1.345 A; from the background edge to the drawing 0.224 A (top and sides) and 0.35 A at the bottom;
// corners 0.3 A; the divider adds 0.5 A to the step; dot at 0.075 A from the bottom edge.
// Glass: the blurred background stays visible (~70%), with a gray tint on top.
const DWORD ACR_DARK = 0x401E1C1C, ACR_LIGHT = 0x40F6F6F6;  // AABBGGRR
// Tahoe (Theme in Settings), measured on the macOS 26 Dock (2x, visible icon A = 0.8 tile): visible margin of
// (1080p video of macOS 26, A = 67 px) 0.32 A at the top, 0.31 A at the bottom and sides, step 1.35 A,
// corner of 0.5 A; the open-app dot is 0.07 A and is centered 0.11 A from the bottom edge
#define TAHOE_DOCK (liquid::On())
// Mac OS X Leopard: the Dock is a glass shelf in perspective resting on the bottom of the screen; the icons stand
// on it, reflected on the surface, and an open app gets a blue light in front of the shelf (artwork drawn in Paint)
#define LEO_DOCK (liquid::Leopard())
#define PAD_TOP (View().tile * (TAHOE_DOCK ? 0.156f : LEO_DOCK ? 0.06f : 0.099f))
#define PAD_BOTTOM (View().tile * (TAHOE_DOCK ? 0.148f : LEO_DOCK ? 0.36f : 0.196f))  // Leopard: the front ~0.32 icon below the foot (reference photos)
// Tahoe, macOS26-Theme-Reference guide (section 36, measured with a 64 icon): each icon takes 68 × 84 (step
// 1.0625), 8 of margin before the first, divider of 31 (0.484); the reserved height gives the measured 90
#define PAD_X (View().tile * (TAHOE_DOCK ? 0.125f : LEO_DOCK ? 0.55f : 0.041f))
#define MARGIN (g_margemPt >= 0 ? g_margemPt : View().tile * (LEO_DOCK ? 0.f : 0.10f))  // Leopard: the shelf rests on the bottom of the screen
#define SEP_W (View().tile * (TAHOE_DOCK ? 0.484f : LEO_DOCK ? 0.80f : 0.40f))  // Leopard: the wide gap of the zebra stripe (~0.85 icon in the screenshot)
// Leopard (compared with the reference photos): step of ~1.17 icon between the drawings
#define SLOT (View().tile * (TAHOE_DOCK ? 1.0625f : LEO_DOCK ? 1.17f : 1.076f) + g_espaco)  // Leopard: step of ~1.17 icon (measured in the user's reference photos)
#define DOCK_RADIUS (g_raioPct >= 0 ? (View().tile + PAD_TOP + PAD_BOTTOM) * 0.5f * g_raioPct : View().tile * (TAHOE_DOCK ? 0.40f : 0.28f))  // Tahoe: 0.5 A (measured); Sequoia: 0.3 A
const float ART_PACK_0 = 1.0f;   // bundle PNGs: they already have the Mac margin (drawing = 80%)
const float ART_WIN_0 = 0.80f;   // Windows icons (cropped): same visual body
// Leopard: the icon drawing takes up the whole space (in 10.5 the icons almost touch, without today's margin)
#define ART_PACK (LEO_DOCK ? 1.25f : ART_PACK_0)
#define ART_WIN (LEO_DOCK ? 1.0f : ART_WIN_0)

HWND g_owner;
// Minimized windows (like on the Mac: a thumbnail of the window between Downloads and the Trash, with the app icon
// in the corner). The thumbnail is from the DWM (the real content); it lives in its own window BETWEEN the background
// and the icon window, because the DWM thumbnail is always drawn on top of the window it is in — so the app
// indicator (drawn in the icon window) stays on top of it.
// the space of a minimized window opens and closes gradually, like on the Mac (before, the Dock jumped in size at the end)
const double SLOT_MS = 300;
// Apps entering and leaving the Dock: the space opens/closes gradually and the icon grows/shrinks along with it (like on
// the Mac; before, the neighbors jumped around). What leaves stays as a "ghost" until the space closes.
struct Ghost { std::wstring id; bool mac = false, finder = false; double t0 = 0; int pos = 0; };
// the Mac "poof" when removing an icon from the Dock: a little cloud that bursts and vanishes
struct Poof { float x = 0, y = 0; double t0 = 0; };
const double POOF_MS = 420;
std::map<std::wstring, DWORD> g_nudge;          // id -> single bounce (new notification)
std::map<std::wstring, int> g_lastBadge;
struct DockView {
    HWND back{}, icons{};
    HMONITOR monitor{};
    IDropTarget* drop{};
    unsigned users{};
    Poof poof{};
    HWND thumbWnd{};
    std::vector<HWND> minOrder{};
    std::map<HWND, HTHUMBNAIL> thumbs{};
    std::vector<RECT> thumbRegion{};
    std::map<HWND, double> appear{};
    std::map<HWND, std::pair<double, int>> leave{};
    std::vector<Ghost> ghosts{};
    std::map<std::wstring, double> appIn{};
    std::vector<std::pair<std::wstring, bool>> prevApps{};
    bool builtOnce{};
    ui::Surface sb{};
    ui::GpuSurface gi{};
    RECT win{};
    D2D1_RECT_F lastBg{};
    std::vector<Item> items{};
    std::map<std::wstring, ID2D1Bitmap*> bmps{};
    ID2D1RenderTarget* bmpRt{};
    float mouseX = -1;
    float lastMouseX = -1;
    float magAmt = 0;
    double lastFrame{};
    int hover = -1;
    int press = -1;
    bool dragging = false;
    bool dragOut = false;
    int dragTo = -1;
    POINT pressPt{};
    float dragX = 0;
    bool glass = false;
    bool fullscreen = false;
    bool hidden = false;
    float reveal = 1;
    D2D1_RECT_F bg{};
    int dropHit = -1;
    float tile = 48;
    bool sepHover{};
    bool resizing{};
    LONG resizeY{};
    float resizeTile{};
    bool covered = false;
    DWORD coverAt = 0;
};
DockView g_primaryDock;
DockView* g_currentDock = &g_primaryDock;
std::map<HMONITOR, std::unique_ptr<DockView>> g_docks;
bool g_allMonitors = false;

DockView& View() { return *g_currentDock; }

struct UseDock {
    DockView* previous;
    explicit UseDock(DockView& d) : previous(g_currentDock) { g_currentDock = &d; ++d.users; }
    ~UseDock() { --g_currentDock->users; g_currentDock = previous; }
};

template<class F> void ForEachDock(F f) {
    { UseDock scope(g_primaryDock); f(); }
    for (auto& [monitor, view] : g_docks) { UseDock scope(*view); f(); }
}

float SlotFactor(const Item& it) {
    double now = anim::Now();
    if (it.leaving) { auto f = View().leave.find(it.win); return f == View().leave.end() ? 0.f : 1 - anim::Ease(std::min(1.f, (float)((now - f->second.first) / SLOT_MS))); }
    auto f = View().appear.find(it.win);
    return f == View().appear.end() ? 1.f : anim::Ease(std::min(1.f, (float)((now - f->second) / SLOT_MS)));
}

float AppFactor(const Item& it) {
    double now = anim::Now();
    if (it.kind == I_GHOST) {
        if (it.ghost < 0 || it.ghost >= (int)View().ghosts.size()) return 0.f;
        return 1 - anim::Ease(std::min(1.f, (float)((now - View().ghosts[it.ghost].t0) / SLOT_MS)));
    }
    if (it.kind != I_APP) return 1.f;
    auto f = View().appIn.find(apps::list[it.app].id);
    return f == View().appIn.end() ? 1.f : anim::Ease(std::min(1.f, (float)((now - f->second) / SLOT_MS)));
}
bool SlotSettled(const Item& it) { return !it.leaving && SlotFactor(it) >= 0.999f && !genio::Busy(it.win); }
const UINT WM_DOCKFRAME = WM_APP + 40;
const UINT_PTR TIMER_DISPLAYS = 7102;
const UINT_PTR TIMER_HIDECHECK = 7101;  // idle hide: watches the mouse and windows without redrawing
IDWriteTextFormat* g_tfLabel;
bool g_trashFull = false;

// Trash full or empty, in a thread: SHQueryRecycleBin goes through the Recycle Bin of every disk (external drive
// asleep, network drive) and held up the Shell UI for 10.2 s on every BuildItems (stack of 22/11/2026
// 19:54, issue #32: "the whole Shell freezes"). One query at a time; a request in the middle of it reruns at the end.
std::atomic<bool> g_lixeiraRodando{ false }, g_lixeiraDeNovo{ false };
void Paint();
void PedirLixeira() {
    if (g_lixeiraRodando.exchange(true)) { g_lixeiraDeNovo = true; return; }
    std::thread([] {
        HRESULT ci = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        bool cheia;
        do {
            g_lixeiraDeNovo = false;
            DWORD t0 = GetTickCount();
            SHQUERYRBINFO q{ sizeof(q) };
            cheia = SUCCEEDED(SHQueryRecycleBinW(nullptr, &q)) && q.i64NumItems > 0;
            if (DWORD ms = GetTickCount() - t0; ms > 500) Log(L"dock: a Lixeira levou %lu ms para responder (fora da interface)", ms);
        } while (g_lixeiraDeNovo);
        if (SUCCEEDED(ci)) CoUninitialize();
        shell::NaInterface([cheia] {
            g_lixeiraRodando = false;
            if (g_lixeiraDeNovo.exchange(false)) PedirLixeira();
            if (cheia != g_trashFull) { g_trashFull = cheia; Paint(); }
        });
    }).detach();
}

void LeftClick(int i);
float Sc() {
    UINT x = 0, y = 0;
    if (View().monitor && SUCCEEDED(GetDpiForMonitor(View().monitor, MDT_EFFECTIVE_DPI, &x, &y)) && x) return x / 96.f;
    return ui::Scale(View().icons);
}
// On-screen position (Settings > Desktop & Dock > Screen position: dock_posicao=bottom|left|right). All the layout is done
// "along the Dock": x runs through the icons and y goes from inside the screen (0) to the edge where the Dock rests (WinH). At the
// bottom that is the window itself; on the sides, the same computation rotated (ToWin/ToLocal). The icons, the numbers, and the labels
// are always drawn upright (Up). Leopard is always at the bottom (the perspective shelf only exists lying down).
int g_pos = 0;               // 0 bottom, 1 left, 2 right
int Pos() { return LEO_DOCK ? 0 : g_pos; }
bool Vert() { return Pos() != 0; }
// space for magnification and for the label (on the sides the label is beside the icon: it needs more width)
float WinH() { return g_large + PAD_TOP + PAD_BOTTOM + MARGIN + (Vert() ? 280 : 52); }

// The Dock's monitor (Settings > Desktop & Dock > Dock monitor: dock_monitor = monitor name, e.g. \\.\DISPLAY2;
// empty = the primary one). It used to be the monitor where the window was, and with two monitors the Dock passed from one
// to the other. Cached for 2 s: monitor on/off is picked up automatically.
HMONITOR DockMon() {
    if (View().monitor) return View().monitor;
    static std::wstring lastKey;
    static HMONITOR cached;
    static DWORD at;
    std::wstring want = shell::Setting(L"dock_monitor", L"");
    DWORD now = GetTickCount();
    if (cached && want == lastKey && now - at < 2000) return cached;
    lastKey = want; at = now;
    struct Find { const std::wstring* name; HMONITOR found; } f{ &want, nullptr };
    if (!want.empty() && want != L"todos" && want != L"principal")
        EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR hm, HDC, LPRECT, LPARAM p) -> BOOL {
            auto* f = (Find*)p;
            MONITORINFOEXW mi{}; mi.cbSize = sizeof(mi);
            if (GetMonitorInfoW(hm, &mi) && !_wcsicmp(mi.szDevice, f->name->c_str())) { f->found = hm; return FALSE; }
            return TRUE;
        }, (LPARAM)&f);
    HMONITOR hm = f.found ? f.found : MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    if (hm != cached && cached) Log(L"Dock: monitor %ls", want.empty() || !f.found ? L"principal" : want.c_str());
    cached = hm;
    return hm;
}

RECT Monitor() {
    MONITORINFO mi{ sizeof(mi) };
    GetMonitorInfoW(DockMon(), &mi);
    return mi.rcMonitor;
}

// The icon window on the screen (px): at the bottom, the bottom strip of the monitor; on the sides, the edge column, from the
// menu bar down (like on the Mac, the side Dock is centered in the space below the bar).
RECT Strip() {
    MONITORINFO mi{ sizeof(mi) };
    HMONITOR hm = DockMon();
    GetMonitorInfoW(hm, &mi);
    RECT m = mi.rcMonitor;
    int H = (int)std::lround(WinH() * Sc());
    int top = m.top + menubar::ReservedOn(hm);  // secondary without a menu bar: the column starts at the top
    if (Pos() == 1) return { m.left, top, m.left + H, m.bottom };
    if (Pos() == 2) return { m.right - H, top, m.right, m.bottom };
    return { m.left, m.bottom - H, m.right, m.bottom };
}
// available length along the Dock (pt)
float AxisLen() { RECT s = Strip(); return (Vert() ? s.bottom - s.top : s.right - s.left) / Sc(); }
// from the Dock's system (x along, y to the edge) to the icon window (pt) and back
D2D1_POINT_2F ToWin(float x, float y) {
    if (Pos() == 1) return { WinH() - y, x };  // left: the edge (y = WinH) is at X = 0
    if (Pos() == 2) return { y, x };           // right: the edge is at X = WinH
    return { x, y };
}
D2D1_POINT_2F ToLocal(float X, float Y) {
    if (Pos() == 1) return { Y, WinH() - X };
    if (Pos() == 2) return { Y, X };
    return { X, Y };
}
D2D1_MATRIX_3X2_F DockMatrix() {  // the same computation as ToWin, for Direct2D
    if (Pos() == 1) return D2D1::Matrix3x2F(0, 1, -1, 0, WinH(), 0);
    if (Pos() == 2) return D2D1::Matrix3x2F(0, 1, 1, 0, 0, 0);
    return D2D1::Matrix3x2F::Identity();
}
D2D1_RECT_F RectToWin(D2D1_RECT_F r) {
    D2D1_POINT_2F a = ToWin(r.left, r.top), b = ToWin(r.right, r.bottom);
    return { std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x), std::max(a.y, b.y) };
}
// a square from the Dock's system upright in the window: the same size, centered on the same point (icons don't rotate)
D2D1_RECT_F Up(D2D1_RECT_F r) {
    D2D1_POINT_2F c = ToWin((r.left + r.right) / 2, (r.top + r.bottom) / 2);
    float w = (r.right - r.left) / 2, h = (r.bottom - r.top) / 2;
    return { c.x - w, c.y - h, c.x + w, c.y + h };
}
POINT ToScreen(float x, float y) {
    RECT s = Strip(); float sc = Sc();
    D2D1_POINT_2F p = ToWin(x, y);
    return { s.left + (LONG)std::lround(p.x * sc), s.top + (LONG)std::lround(p.y * sc) };
}
RECT ToScreenRect(D2D1_RECT_F local) {
    RECT s = Strip(); float sc = Sc();
    D2D1_RECT_F r = RectToWin(local);
    return { s.left + (LONG)std::lround(r.left * sc), s.top + (LONG)std::lround(r.top * sc), s.left + (LONG)std::lround(r.right * sc), s.top + (LONG)std::lround(r.bottom * sc) };
}
D2D1_POINT_2F ScreenToLocal(POINT p) {
    RECT s = Strip(); float sc = Sc();
    return ToLocal((p.x - s.left) / sc, (p.y - s.top) / sc);
}
// screen coordinate that grows inward on the screen, perpendicular to the Dock (dragging the divider changes the size)
LONG Inward(POINT c) { return Pos() == 1 ? c.x : Pos() == 2 ? -c.x : -c.y; }

// Many apps open: the Dock shrinks to fit the screen (like on the Mac), instead of going past the edge (and entering
// the other monitor). g_tileWant is the chosen size; View().tile, the one currently used.
float g_tileWant = 48;
void FitTile() {
    View().tile = g_tileWant;
    float sc = ui::Scale(View().icons);
    if (sc <= 0) sc = 1;
    float W = AxisLen() - 16;  // a breather on each side
    float units = 0;                          // width in multiples of View().tile
    for (auto& it : View().items) units += it.kind == I_SEP ? SEP_W / View().tile : SLOT / View().tile;
    units += 2 * PAD_X / View().tile;
    if (units > 0 && View().tile * units > W) View().tile = std::max(16.f, W / units);
}

// ---- user folders on the right side of the Dock (issue #108): one per line in %APPDATA%\Shell\dock-pastas.txt
// (environment variables work; empty lines or lines starting with # are ignored, as are paths that are not
// folders). Between Downloads and the minimized windows, like on the Mac. Right-click > "Remove from Dock" removes the folder;
// dragging files onto the icon moves them into it.
std::vector<std::wstring> g_folders;

std::wstring FoldersFile() {
    PWSTR p = nullptr; std::wstring d;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &p))) { d = std::wstring(p) + L"\\Shell"; CoTaskMemFree(p); }
    CreateDirectoryW(d.c_str(), nullptr);
    return d + L"\\dock-pastas.txt";
}

void LoadFolders() {
    g_folders.clear();
    FILE* f = nullptr;
    if (_wfopen_s(&f, FoldersFile().c_str(), L"r, ccs=UTF-8") || !f) return;
    wchar_t line[2048];
    while (fgetws(line, 2048, f)) {
        std::wstring s = line;
        while (!s.empty() && (s.back() == L'\n' || s.back() == L'\r' || s.back() == L' ' || s.back() == L'\t')) s.pop_back();
        size_t a = s.find_first_not_of(L" \t");
        if (a == std::wstring::npos || s[a] == L'#') continue;
        s = s.substr(a);
        wchar_t exp[MAX_PATH * 2];
        if (ExpandEnvironmentStringsW(s.c_str(), exp, MAX_PATH * 2)) s = exp;
        DWORD at = GetFileAttributesW(s.c_str());
        if (at != INVALID_FILE_ATTRIBUTES && (at & FILE_ATTRIBUTE_DIRECTORY)) g_folders.push_back(s);
    }
    fclose(f);
}

void SaveFolders() {
    std::wstring s;
    for (auto& p : g_folders) s += p + L"\n";
    ajarq::GravarTexto(FoldersFile(), s);
}

std::wstring FolderName(const std::wstring& p) {
    std::wstring n = p.substr(p.find_last_of(L"\\/") + 1);
    return n.empty() ? p : n;
}

// the bundle drawing for the folder: the known ones have their own glyph (like on the Mac); the others, the common blue folder.
// The choice of glyph is up to the shared navigator (the folders panel uses the same one).
std::wstring FolderIcon(const std::wstring& path) { return nav::IconePasta(path); }

void BuildViewItems() {
    View().items.clear();
    bool sep = false;
    for (int i = 0; i < (int)apps::list.size(); i++) {
        auto& a = apps::list[i];
        // no divider between pinned and open: just one, before Downloads and Trash
        if (!(a.finder && !g_mostraFinder && a.wins.empty())) View().items.push_back({ I_APP, i });
        if (a.finder && !LEO_DOCK && g_mostraLaunchpad) View().items.push_back({ I_LAUNCHPAD, -1 });  // like on the Mac: Launchpad right after Finder
    }
    {   // who entered and who left since last time
        double now0 = anim::Now();
        std::vector<std::pair<std::wstring, bool>> cur;
        for (auto& a : apps::list) cur.push_back({ a.id, a.mac });
        if (View().builtOnce && !View().dragging) {
            for (auto& [id, mac] : cur) {
                bool was = false; for (auto& [pid, pm] : View().prevApps) if (pid == id) was = true;
                if (!was) View().appIn[id] = now0;
            }
            for (int k = 0; k < (int)View().prevApps.size(); k++) {
                bool still = false; for (auto& [id, mac] : cur) if (id == View().prevApps[k].first) still = true;
                bool ghosted = false; for (auto& gh : View().ghosts) if (gh.id == View().prevApps[k].first) ghosted = true;
                if (!still && !ghosted) { Ghost gh; gh.id = View().prevApps[k].first; gh.mac = View().prevApps[k].second; gh.t0 = now0; gh.pos = k; View().ghosts.push_back(gh); }
            }
        }
        View().builtOnce = true;
        View().prevApps = cur;
        for (auto it = View().appIn.begin(); it != View().appIn.end();) it = now0 - it->second > SLOT_MS + 30 ? View().appIn.erase(it) : std::next(it);
        View().ghosts.erase(std::remove_if(View().ghosts.begin(), View().ghosts.end(), [&](const Ghost& gh) { return now0 - gh.t0 > SLOT_MS + 30; }), View().ghosts.end());
        // ghosts in the place where they were (among the apps)
        for (int gi = 0; gi < (int)View().ghosts.size(); gi++) {
            int seen = 0; size_t at = View().items.size();
            for (size_t k = 0; k < View().items.size(); k++) {
                if (View().items[k].kind != I_APP) continue;
                if (seen >= View().ghosts[gi].pos) { at = k; break; }
                seen++;
            }
            Item gitem{ I_GHOST, -1 }; gitem.ghost = gi;
            View().items.insert(View().items.begin() + at, gitem);
        }
    }
    // issue #49: open apps that are not in the Dock (and the recent ones) go after a divider, like on the Mac with
    // "Show suggested and recent apps": the pinned ones on one side, the others on the other. dock_separar_abertos=0 removes it.
    if (g_separaAbertos && !LEO_DOCK) {
        bool temFixo = false;
        for (size_t k = 0; k < View().items.size(); k++) {
            if (View().items[k].kind != I_APP) continue;
            const auto& a = apps::list[View().items[k].app];
            if (a.pinned || a.finder) { temFixo = true; continue; }
            if (temFixo) View().items.insert(View().items.begin() + k, Item{ I_SEP, -1 });
            break;
        }
    }
    if (g_mostraSep || LEO_DOCK) View().items.push_back({ I_SEP, -1 });
    // Leopard: the Applications folder (which opens the Launchpad) is on the right, after the divider, next to Downloads and the
    // Trash, like the 10.5 Stacks
    if (LEO_DOCK) View().items.push_back({ I_LAUNCHPAD, -1 });
    // Settings > Desktop & Dock > "Show the Downloads folder in the Dock" (dock_downloads=0 removes it)
    if (shell::Setting(L"dock_downloads", L"1") != L"0") View().items.push_back({ I_DOWNLOADS, -1 });
    // the user folders (dock-pastas.txt), between Downloads and the minimized ones (issue #108)
    for (int i = 0; i < (int)g_folders.size(); i++) { Item fi{ I_FOLDER, -1 }; fi.folder = i; View().items.push_back(fi); }
    // minimized: the ones that stay minimized keep their order; the new ones are added at the end
    std::vector<std::pair<HWND, int>> mins;
    for (int i = 0; i < (int)apps::list.size(); i++)
        for (auto& w : apps::list[i].wins)
            if (w.minimized && !revelar::Owns(w.hwnd) && genio::Phase(w.hwnd) != 2 && !apps::IsHidden(w.hwnd)) mins.push_back({ w.hwnd, i });  // minimizing: the space opens right away
    double now = anim::Now();
    for (int i = 0; i < (int)apps::list.size(); i++)  // restoring via the Dock: the space closes gradually
        for (auto& w : apps::list[i].wins)
            if (genio::Phase(w.hwnd) == 2 && !View().leave.count(w.hwnd)) View().leave[w.hwnd] = { now, i };
    for (auto it = View().leave.begin(); it != View().leave.end();) it = now - it->second.first > SLOT_MS + 30 ? View().leave.erase(it) : std::next(it);
    for (auto& [mh, ai] : mins) if (!View().appear.count(mh)) View().appear[mh] = now;
    for (auto it = View().appear.begin(); it != View().appear.end();) {
        bool still = false; for (auto& [mh, ai] : mins) if (mh == it->first) still = true;
        it = still ? std::next(it) : View().appear.erase(it);
    }
    auto inMins = [&](HWND h) { for (auto& [mh, ai] : mins) if (mh == h) return ai; return -1; };
    std::vector<HWND> keep;
    for (HWND h : View().minOrder) if (inMins(h) >= 0 || View().leave.count(h)) keep.push_back(h);
    for (auto& [mh, ai] : mins) if (std::find(keep.begin(), keep.end(), mh) == keep.end()) keep.push_back(mh);
    View().minOrder = keep;
    if (g_minNoIcone) View().minOrder.clear();  // on the app icon: no thumbnails (the ones that existed leave and release the DWM thumbnail)
    for (HWND h : View().minOrder) {
        int ai = inMins(h);
        Item it{ I_MINWIN, ai >= 0 ? ai : View().leave[h].second }; it.win = h; it.leaving = ai < 0;
        if (it.app >= 0 && it.app < (int)apps::list.size()) View().items.push_back(it);
    }
    for (auto it = View().thumbs.begin(); it != View().thumbs.end();) {  // thumbnails of windows that came back
        if (std::find(View().minOrder.begin(), View().minOrder.end(), it->first) == View().minOrder.end()) { DwmUnregisterThumbnail(it->second); it = View().thumbs.erase(it); }
        else ++it;
    }
    View().items.push_back({ I_TRASH, -1 });
    PedirLixeira();
    FitTile();
}

void BuildItems() {
    ForEachDock([] {
        if (!View().icons) return;
        BuildViewItems();
        InvalidateRect(View().icons, nullptr, FALSE);
    });
}

// Positions and sizes (with magnification), centered on the screen.
void Layout() {
    float W = AxisLen();  // along the Dock (on the sides, the height below the menu bar)
    float slot = SLOT;
    // base width to find the centers without magnification
    float base = PAD_X;
    std::vector<float> c0;
    for (auto& it : View().items) { float w = it.kind == I_SEP ? SEP_W : slot; c0.push_back(base + w / 2); base += w; }
    base += PAD_X;
    float left0 = (W - base) / 2;
    // Tahoe (guide, section 63): cos² curve with a reach of ~3.5 icons to each side (measured 85/82/74/65 with a base of 64)
    float M = g_large / View().tile, R = TAHOE_DOCK ? 3.5f : 2.6f;
    std::vector<float> wv;
    float total = PAD_X * 2;
    for (size_t i = 0; i < View().items.size(); i++) {
        float s = 1;
        float mx = View().mouseX >= 0 ? View().mouseX : View().lastMouseX;
        if (g_magnify && mx >= 0 && View().magAmt > 0.001f && View().items[i].kind != I_SEP && !View().dragging) {
            float d = std::fabs(mx - (left0 + c0[i])) / slot;
            if (d < R) { float k = std::cos(d / R * 3.14159f / 2); s = 1 + (M - 1) * k * k * View().magAmt; }
        }
        float sepS = 1;  // Tahoe (guide, section 63): the divider also grows near the pointer (31 → 40 with 64)
        if (TAHOE_DOCK && g_magnify && mx >= 0 && View().magAmt > 0.001f && View().items[i].kind == I_SEP && !View().dragging) {
            float d = std::fabs(mx - (left0 + c0[i])) / slot;
            if (d < R) { float k = std::cos(d / R * 3.14159f / 2); sepS = 1 + (40.f / 31.f - 1) * k * k * View().magAmt; }
        }
        View().items[i].size = View().items[i].kind == I_SEP ? 0 : View().tile * s;
        wv.push_back(View().items[i].kind == I_SEP ? SEP_W * sepS : slot * s * (View().items[i].kind == I_MINWIN ? SlotFactor(View().items[i]) : AppFactor(View().items[i])));
        total += wv.back();
    }
    // Dragging a pinned app: the others open up space live where it would land (like on the Mac); dragged
    // outside the Dock, its place closes. View().dragTo stores the destination position (index in apps::list).
    std::vector<int> order;
    for (int i = 0; i < (int)View().items.size(); i++) order.push_back(i);
    // An open or recent app (after the divider) too: carried over the pinned ones, it opens the space and, dropped there, becomes
    // pinned in that place (like on the Mac). Away from the pinned ones it stays where it is.
    int drag = View().dragging && View().press >= 0 && View().press < (int)View().items.size() && View().items[View().press].kind == I_APP && !apps::list[View().items[View().press].app].finder ? View().press : -1;
    bool dragFixo = drag >= 0 && apps::list[View().items[drag].app].pinned;
    View().dragTo = -1;
    if (drag >= 0) {
        order.erase(std::find(order.begin(), order.end(), drag));
        total -= wv[drag];
        bool longe = false;  // not pinned and the pointer outside the pinned area: no open space
        if (!dragFixo && !View().dragOut) {
            float xx = (W - total - wv[drag]) / 2 + PAD_X, fimFixos = -1;
            for (int k = 0; k < (int)order.size(); k++) {
                auto& it = View().items[order[k]];
                xx += wv[order[k]];
                if (it.kind == I_APP && (apps::list[it.app].pinned || apps::list[it.app].finder)) fimFixos = xx;
            }
            longe = fimFixos < 0 || View().mouseX > fimFixos + wv[drag] * 0.5f;
        }
        if (longe || (View().dragOut && !dragFixo)) {
            order.insert(order.begin() + std::min(drag, (int)order.size()), drag);
            total += wv[drag];
        } else if (!View().dragOut) {
            // centers without the dragged one; the new place is among the pinned ones, after Finder and the Launchpad
            float xx = (W - total - wv[drag]) / 2 + PAD_X;
            int pos = -1, firstPinned = -1, lastPinned = -1;
            for (int k = 0; k < (int)order.size(); k++) {
                auto& it = View().items[order[k]];
                bool pinned = it.kind == I_APP && apps::list[it.app].pinned && !apps::list[it.app].finder;
                if (pinned) { if (firstPinned < 0) firstPinned = k; lastPinned = k; }
                float c = xx + wv[order[k]] / 2;
                if (pos < 0 && pinned && View().mouseX < c) pos = k;
                xx += wv[order[k]];
            }
            if (firstPinned < 0) firstPinned = lastPinned = (int)order.size() - 1;
            if (pos < 0) pos = lastPinned + 1;
            pos = std::clamp(pos, firstPinned, lastPinned + 1);
            order.insert(order.begin() + pos, drag);
            total += wv[drag];
            int from = View().items[drag].app;
            if (pos > firstPinned) { int prev = View().items[order[pos - 1]].app; View().dragTo = prev + (prev < from ? 1 : 0); }
            else if (pos + 1 < (int)order.size() && View().items[order[pos + 1]].kind == I_APP) View().dragTo = View().items[order[pos + 1]].app - (View().items[order[pos + 1]].app > from ? 1 : 0);
            else View().dragTo = from;
        }
    }
    float x = (W - total) / 2 + PAD_X;
    for (int i : order) {
        float target = x + wv[i] / 2;
        // slides to the new place instead of jumping (only during the drag; the frame clock is on)
        View().items[i].cx = View().dragging && View().items[i].cx > 0 ? View().items[i].cx + (target - View().items[i].cx) * 0.35f : target;
        x += wv[i];
    }
    if (drag >= 0 && View().dragOut) View().items[drag].cx = -1000;
    float H = WinH();
    float hide = (1 - anim::EaseInOut(View().reveal)) * (View().tile + PAD_TOP + PAD_BOTTOM + MARGIN + 2);  // hide/show with the Mac curve
    float bottom = H - MARGIN + hide;
    View().bg = D2D1::RectF((W - total) / 2, bottom - (View().tile + PAD_TOP + PAD_BOTTOM), (W + total) / 2, bottom);
}

// Sequoia bundle icon by name (Downloads, Trash), cached per render target.
ID2D1Bitmap* PackBitmap(ID2D1RenderTarget* rt, const std::wstring& name) {
    if (View().bmpRt != rt) { for (auto& [k, b] : View().bmps) if (b) b->Release(); View().bmps.clear(); View().bmpRt = rt; }
    // Tahoe: icon style in the key — only for apps (the Launchpad/Apps); the Downloads folder and the Trash stay as they are
    // (as in macOS 26, the Transparent/Tinted style doesn't change the folders or the Dock Trash)
    bool keep = name.rfind(L"folder", 0) == 0 || name.rfind(L"trash", 0) == 0;
    // ...but in dark Transparent the Trash and the folder lose their color (screenshot of the real macOS 26 Dock, 16/11/2026:
    // the Trash papers turn gray): grayscale only, without turning into a glass piece
    bool gray = keep && ui::IconStyle() == L"transparente" && ui::Dark();
    std::wstring st = keep ? L"padrao" : ui::IconStyle(), key = L"pack:" + (keep ? st + (gray ? L"/cinza" : L"") : ui::IconStyleKey()) + L":" + name;
    auto it = View().bmps.find(key);
    if (it != View().bmps.end()) return it->second;
    UINT w = 0, h = 0; std::vector<BYTE> px;
    std::wstring path = ui::PackIcon(name);
    bool ok = !path.empty() && ui::LoadPng(path, w, h, px);
    if (ok) ui::StyleIcon(w, h, px, st);
    if (ok && gray)
        for (size_t i = 0; i + 3 < px.size(); i += 4) {  // premultiplied: the weighted average applies directly
            BYTE l = (BYTE)std::lround(std::min(255.0, (0.2126 * px[i + 2] + 0.7152 * px[i + 1] + 0.0722 * px[i]) * 0.92));
            px[i] = px[i + 1] = px[i + 2] = std::min(l, px[i + 3]);
        }
    ID2D1Bitmap* b = ok ? ui::Bitmap(rt, w, h, px) : nullptr;
    View().bmps[key] = b;
    return b;
}

// ---- Downloads "as a Stack" (the Mac default): in the Dock, the newest files stacked instead of the folder.
// The images (thumbnail or file icon) are read in a thread and arrive via WM_DOCKSTACK.
const UINT WM_DOCKSTACK = WM_APP + 43;
struct StackImg { std::wstring path; UINT w = 0, h = 0; std::vector<BYTE> px; ID2D1Bitmap* bmp = nullptr; };
std::vector<StackImg> g_stack, g_stackNew;
std::vector<std::wstring> g_stackPaths;
std::mutex g_stackMx;
bool g_stackReady, g_stackBusy;
DWORD g_stackAt;
ID2D1RenderTarget* g_stackRt;

bool StackMode() { return shell::Setting(L"pilha_exibir", L"pilha") == L"pilha"; }

void RefreshStack(int px) {
    DWORD now = GetTickCount();
    if (g_stackBusy || (g_stackAt && now - g_stackAt < 4000)) return;
    g_stackAt = now ? now : 1;
    std::vector<std::wstring> paths = pilhas::Recentes(3);
    if (paths == g_stackPaths) return;
    g_stackPaths = paths;
    g_stackBusy = true;
    HWND w = View().icons;
    std::thread([paths, px, w] {
        HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        std::vector<StackImg> v;
        for (auto& p : paths) {
            StackImg s; s.path = p;
            if (ui::FileImage(p, px, s.w, s.h, s.px)) v.push_back(std::move(s));
        }
        if (SUCCEEDED(co)) CoUninitialize();
        { std::lock_guard<std::mutex> l(g_stackMx); g_stackNew = std::move(v); g_stackReady = true; }
        g_stackBusy = false;
        if (w) PostMessageW(w, WM_DOCKSTACK, 0, 0);
    }).detach();
}

// draws the stack in place of the icon (back to front: the newest on top, each one slightly rotated).
// false = nothing to draw (empty folder or still loading): the folder stays
bool DrawStack(ID2D1DeviceContext* rt, D2D1_RECT_F ir) {
    static std::wstring stackStyle;  // Tahoe: the stack files also follow the icon style (Transparent/Tinted = glass)
    std::wstring st = ui::IconStyle();
    if (g_stackRt != rt || st != stackStyle) { for (auto& s : g_stack) if (s.bmp) { s.bmp->Release(); s.bmp = nullptr; } g_stackRt = rt; stackStyle = st; }
    {
        std::lock_guard<std::mutex> l(g_stackMx);
        if (g_stackReady) {
            for (auto& s : g_stack) if (s.bmp) s.bmp->Release();
            g_stack = std::move(g_stackNew); g_stackNew.clear(); g_stackReady = false;
        }
    }
    if (g_stack.empty()) return false;
    float cx = (ir.left + ir.right) / 2, cy = (ir.top + ir.bottom) / 2, side = (ir.right - ir.left) * 0.86f;
    static const float rot[3] = { 0.f, -7.f, 6.f };  // the top one straight, the ones below crooked (like the Mac papers)
    D2D1_MATRIX_3X2_F old; rt->GetTransform(&old);
    for (int i = (int)g_stack.size() - 1; i >= 0; i--) {
        auto& s = g_stack[i];
        if (!s.bmp && !s.px.empty()) {  // the original pixels stay (the style can change and the drawing is redone)
            s.bmp = ui::Bitmap(rt, s.w, s.h, s.px);  // the stack files don't follow the style (they're from the Downloads folder)
        }
        if (!s.bmp) continue;
        D2D1_SIZE_F sz = s.bmp->GetSize();
        float k = std::min(side / sz.width, side / sz.height), w = sz.width * k, h = sz.height * k;
        float dy = i * side * 0.04f;
        rt->SetTransform(D2D1::Matrix3x2F::Rotation(rot[i % 3], { cx, cy }) * old);
        rt->DrawBitmap(s.bmp, D2D1::RectF(cx - w / 2, cy - h / 2 - dy, cx + w / 2, cy + h / 2 - dy), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    }
    rt->SetTransform(old);
    return true;
}

// Is the icon already a full rounded square (the shape of Mac icons)? It looks at the drawing's bounding box: nearly square and
// opaque at the middle of each side and at the center. Loose logos (wave, circle, letter) don't pass.
bool IsTileShaped(UINT w, UINT h, const std::vector<BYTE>& px) {
    if (!w || !h || px.size() < (size_t)w * h * 4) return true;
    int x0 = w, y0 = h, x1 = -1, y1 = -1;
    for (UINT y = 0; y < h; y++) for (UINT x = 0; x < w; x++) if (px[((size_t)y * w + x) * 4 + 3] > 40) { x0 = std::min<int>(x0, x); x1 = std::max<int>(x1, x); y0 = std::min<int>(y0, y); y1 = std::max<int>(y1, y); }
    if (x1 < 0) return true;
    float bw = float(x1 - x0 + 1), bh = float(y1 - y0 + 1);
    if (bw / bh < 0.9f || bw / bh > 1.1f) return false;
    auto a = [&](float fx, float fy) { int x = x0 + (int)(fx * (bw - 1)), y = y0 + (int)(fy * (bh - 1)); return px[((size_t)y * w + x) * 4 + 3]; };
    const float p[5][2] = { { 0.5f, 0.06f }, { 0.06f, 0.5f }, { 0.94f, 0.5f }, { 0.5f, 0.94f }, { 0.5f, 0.5f } };
    for (auto& q : p) if (a(q[0], q[1]) < 200) return false;
    return true;
}

// a full square icon with sharp corners (Buzz, Affinity, game covers): it passed as "already in shape" and
// appeared as a straight square among the rounded icons. The opaque corners of the drawing's bounding box give it away;
// then it crops it by the same rounded square as Jail (radius 22.5%), with a smoothed edge.
void ArredondaCantos(UINT w, UINT h, std::vector<BYTE>& px) {
    int x0 = w, y0 = h, x1 = -1, y1 = -1;
    for (UINT y = 0; y < h; y++) for (UINT x = 0; x < w; x++) if (px[((size_t)y * w + x) * 4 + 3] > 40) { x0 = std::min<int>(x0, x); x1 = std::max<int>(x1, x); y0 = std::min<int>(y0, y); y1 = std::max<int>(y1, y); }
    if (x1 < 0) return;
    float bw = float(x1 - x0 + 1), bh = float(y1 - y0 + 1), r = std::min(bw, bh) * 0.225f;
    auto A = [&](int x, int y) { return px[((size_t)y * w + x) * 4 + 3]; };
    int d = std::max(1, (int)(std::min(bw, bh) * 0.02f));  // a bit inside the corner (jagged edge of the icon)
    int vivos = (A(x0 + d, y0 + d) > 200) + (A(x1 - d, y0 + d) > 200) + (A(x0 + d, y1 - d) > 200) + (A(x1 - d, y1 - d) > 200);
    if (vivos < 3) return;  // already rounded (or of its own shape)
    float cx = x0 + bw / 2, cy = y0 + bh / 2;
    for (UINT y = 0; y < h; y++) for (UINT x = 0; x < w; x++) {
        float qx = std::max(std::fabs(x + 0.5f - cx) - (bw / 2 - r), 0.f), qy = std::max(std::fabs(y + 0.5f - cy) - (bh / 2 - r), 0.f);
        float cov = std::clamp(0.5f - (std::sqrt(qx * qx + qy * qy) - r), 0.f, 1.f);
        if (cov >= 1) continue;
        BYTE* o = &px[((size_t)y * w + x) * 4];
        for (int c = 0; c < 4; c++) o[c] = (BYTE)std::lround(o[c] * cov);  // premultiplied: all together
    }
}

std::vector<BYTE> Jail(UINT w, UINT h, const std::vector<BYTE>& src, bool dark);
}  // namespace
void dock::Cela(UINT w, UINT h, std::vector<BYTE>& px) {
    if (!TAHOE_DOCK || shell::Setting(L"dock_icones_cinza", L"1") != L"1") return;
    if (IsTileShaped(w, h, px)) { ArredondaCantos(w, h, px); return; }
    px = Jail(w, h, px, ui::IconStyle() == L"escuro");
}
namespace {
// Tahoe: an out-of-shape icon goes inside a gray rounded square (as macOS 26 does with apps
// that haven't been updated). The drawing stands at 70% in the middle. Premultiplied BGRA pixels.
std::vector<BYTE> Jail(UINT w, UINT h, const std::vector<BYTE>& src, bool dark) {
    std::vector<BYTE> out((size_t)w * h * 4, 0);
    float W = (float)w, Hh = (float)h, r = W * 0.225f;
    for (UINT y = 0; y < h; y++) for (UINT x = 0; x < w; x++) {
        // coverage of the rounded square (edge smoothed by distance)
        float px = x + 0.5f, py = y + 0.5f;
        float qx = std::max(std::fabs(px - W / 2) - (W / 2 - r), 0.f), qy = std::max(std::fabs(py - Hh / 2) - (Hh / 2 - r), 0.f);
        float d = std::sqrt(qx * qx + qy * qy) - r;
        float cov = std::clamp(0.5f - d, 0.f, 1.f);
        if (cov <= 0) continue;
        float t = py / Hh;  // top-to-bottom gradient
        float c = dark ? (0.30f - 0.08f * t) : (0.96f - 0.10f * t);
        BYTE v = (BYTE)std::lround(c * 255 * cov), al = (BYTE)std::lround(255 * cov);
        BYTE* o = &out[((size_t)y * w + x) * 4];
        o[0] = o[1] = o[2] = v; o[3] = al;
    }
    float s = 0.70f, ox = W * (1 - s) / 2, oy = Hh * (1 - s) / 2;
    for (UINT y = 0; y < h; y++) for (UINT x = 0; x < w; x++) {
        // bilinear sample of the shrunken icon
        float sx = (x + 0.5f - ox) / s - 0.5f, sy = (y + 0.5f - oy) / s - 0.5f;
        if (sx < -1 || sy < -1 || sx > W || sy > Hh) continue;
        int ix = (int)std::floor(sx), iy = (int)std::floor(sy);
        float fx = sx - ix, fy = sy - iy, acc[4] = {};
        for (int k = 0; k < 4; k++) {
            int xx = ix + (k & 1), yy = iy + (k >> 1);
            if (xx < 0 || yy < 0 || xx >= (int)w || yy >= (int)h) continue;
            float wgt = ((k & 1) ? fx : 1 - fx) * ((k >> 1) ? fy : 1 - fy);
            const BYTE* p = &src[((size_t)yy * w + xx) * 4];
            for (int c = 0; c < 4; c++) acc[c] += p[c] * wgt;
        }
        float sa = acc[3] / 255.f;
        if (sa <= 0) continue;
        BYTE* o = &out[((size_t)y * w + x) * 4];
        for (int c = 0; c < 4; c++) o[c] = (BYTE)std::clamp(std::lround(acc[c] + o[c] * (1 - sa)), 0L, 255L);
    }
    return out;
}

// Open menus stay on top of the Dock, like on the Mac. Dock and menus are "always on top" and whoever rose last wins:
// raising the Dock (Raise, strip resizing) passed over an open menu near it (the desktop menu
// open at the bottom, with the Dock dots over its edge; owner's screenshot, 20/11/2026). After
// raising the Dock, the Shell menus that are on screen rise again, in the same order (submenu on top of the menu).
void MenusPorCima() {
    std::vector<HWND> menus;  // top to bottom
    for (HWND w = GetTopWindow(nullptr); w; w = GetWindow(w, GW_HWNDNEXT)) {
        if (!(GetWindowLongW(w, GWL_EXSTYLE) & WS_EX_TOPMOST)) break;  // the band of "always on top" windows has ended
        DWORD pid = 0; GetWindowThreadProcessId(w, &pid);
        if (pid != GetCurrentProcessId() || !IsWindowVisible(w)) continue;
        wchar_t c[32] = {}; GetClassNameW(w, c, 32);
        if (!wcscmp(c, L"MenuTahoePopup") || !wcscmp(c, L"MenuTestePopup") || !wcscmp(c, L"ShellMenuMac")) menus.push_back(w);
    }
    for (auto it = menus.rbegin(); it != menus.rend(); ++it)
        SetWindowPos(*it, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void RaiseLayers() {
    for (HWND window : { View().back, View().thumbWnd, View().icons })
        if (window) SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0,
                                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    MenusPorCima();
}

void KeepMagnifiedOnTop() {
    if (!g_magnify || View().mouseX < 0 || View().fullscreen || IsRectEmpty(&View().win)) return;
    RECT strip{};
    if (!GetWindowRect(View().icons, &strip)) return;
    RECT area = View().win;
    OffsetRect(&area, strip.left, strip.top);
    for (HWND w = GetWindow(View().icons, GW_HWNDPREV); w; w = GetWindow(w, GW_HWNDPREV)) {
        if (shell::Nossa(w) || !IsWindowVisible(w) || !(GetWindowLongPtrW(w, GWL_EXSTYLE) & WS_EX_TOPMOST)) continue;
        DWORD cloak = 0;
        DwmGetWindowAttribute(w, DWMWA_CLOAKED, &cloak, sizeof(cloak));
        RECT frame{}, hit{};
        if (cloak || !GetWindowRect(w, &frame) || !IntersectRect(&hit, &area, &frame)) continue;
        wchar_t cls[32]{};
        GetClassNameW(w, cls, ARRAYSIZE(cls));
        if (wcscmp(cls, L"#32768") && wcscmp(cls, L"tooltips_class32")) {
            RaiseLayers();
            return;
        }
    }
}

// The user's own icon (Settings > Customize the Dock > Custom icons): a PNG in %APPDATA%\Shell\icones-dock with the
// name of the .exe (chrome.png, discord.png) or the app name as it appears in the Dock (Google Chrome.png). It works like the Mac
// bundle ones (the drawing already has the margin). Empty = no custom icon.
// Since build-18 also via right-click on the app > Options > Change Icon… (apps.cpp, works in the Launchpad and in Alt+Tab).
std::wstring IconName(const App& a) { return a.finder ? L"Finder" : a.name; }
std::wstring IconExe(const App& a) { return a.finder ? L"" : a.exe.empty() ? a.id : a.exe; }
std::wstring CustomIconPath(const App& a) { return apps::CustomIcon(IconName(a), IconExe(a)); }
std::map<std::wstring, bool> g_customIcon;  // app -> has a custom icon (drawn like the bundle ones)

// The Launchpad's own icon in the Dock (requested on Discord, 24/11/2026): Launchpad.png in the custom icons folder,
// chosen via right-click > Change Icon…; nullptr = the bundle one
ID2D1Bitmap* LaunchpadProprio(ID2D1RenderTarget* rt) {
    if (View().bmpRt != rt) { for (auto& [k, b] : View().bmps) if (b) b->Release(); View().bmps.clear(); View().bmpRt = rt; }
    auto ck = View().bmps.find(L"proprio:launchpad");
    if (ck != View().bmps.end()) return ck->second;
    auto known = g_customIcon.find(L"launchpad:");
    if (known != g_customIcon.end() && !known->second) return nullptr;
    std::wstring f = apps::CustomIcon(L"Launchpad", L"");
    UINT w = 0, h = 0; std::vector<BYTE> px;
    bool ok = !f.empty() && ui::LoadPng(f, w, h, px);
    g_customIcon[L"launchpad:"] = ok;
    if (!ok) return nullptr;
    std::wstring st = ui::IconStyle();
    if (st != L"padrao") ui::StyleIcon(w, h, px, st);
    ID2D1Bitmap* b = ui::Bitmap(rt, w, h, px);
    View().bmps[L"proprio:launchpad"] = b;
    return b;
}

ID2D1Bitmap* IconBitmap(ID2D1RenderTarget* rt, App& a) {
    if (View().bmpRt != rt) { for (auto& [k, b] : View().bmps) if (b) b->Release(); View().bmps.clear(); View().bmpRt = rt; }
    {
        auto ck = View().bmps.find(L"proprio:" + a.id);
        if (ck != View().bmps.end()) return ck->second;
        auto known = g_customIcon.find(a.id);
        if (known == g_customIcon.end() || known->second) {
            std::wstring f = CustomIconPath(a);
            UINT w = 0, h = 0; std::vector<BYTE> px;
            bool ok = !f.empty() && ui::LoadPng(f, w, h, px);
            g_customIcon[a.id] = ok;
            if (ok) {
                std::wstring st = ui::IconStyle();
                if (st != L"padrao") ui::StyleIcon(w, h, px, st);
                ID2D1Bitmap* b = ui::Bitmap(rt, w, h, px);
                View().bmps[L"proprio:" + a.id] = b;
                if (b) return b;
            }
        }
    }
    // The cache is by id, but the App can be new (the app closed and reopened very quickly: the list of open ones recreates the
    // entry with a.mac = false and without an icon). Without re-reading, the bundle drawing (which has a margin) came out at the size of the Windows
    // icons (ART_WIN) and the icon stayed small until the next reload (issue #8). EnsureIcon sets a.mac correctly beforehand.
    if (a.icon.empty()) apps::EnsureIcon(a, (int)std::lround(std::min(256.f, g_large * Sc())));  // only the 1st time (a small Windows icon would re-read every frame)
    bool jail = TAHOE_DOCK && !a.mac && !a.finder && shell::Setting(L"dock_icones_cinza", L"1") == L"1";
    std::wstring st = ui::IconStyle(), key = ui::IconStyleKey() + (jail ? L"|j:" : L":") + a.id;  // Tahoe: icon style (Dark, Transparent, Tinted)
    auto it = View().bmps.find(key);
    if (it != View().bmps.end()) return it->second;
    ID2D1Bitmap* b = nullptr;
    std::vector<BYTE> base = a.icon;
    if (jail && !IsTileShaped(a.iw, a.ih, base)) base = Jail(a.iw, a.ih, base, st == L"escuro");
    if (st == L"padrao") b = ui::Bitmap(rt, a.iw, a.ih, base);
    else { ui::StyleIcon(a.iw, a.ih, base, st); b = ui::Bitmap(rt, a.iw, a.ih, base); }
    View().bmps[key] = b;
    return b;
}

// the Mac bounce: each hop is a parabola (rises decelerating and falls accelerating, like gravity)
float BounceOffset(const App& a) {
    double now = anim::Tick();
    auto hop = [](double ms, float period) { float u = (float)std::fmod(ms / period, 1.0); return 4 * u * (1 - u); };
    if (a.launchedAt && now - a.launchedAt < 8000 && shell::Setting(L"animar_abertura", L"1") == L"1")
        return -hop(now - a.launchedAt, 620) * View().tile * 0.5f;
    if (a.attentionAt && now - a.attentionAt < 1860)  // asking for attention: three higher hops
        return -hop(now - a.attentionAt, 620) * View().tile * 0.65f;
    auto n = g_nudge.find(a.id);  // new notification: just one hop
    if (n != g_nudge.end() && now - n->second < 620) return -hop(now - n->second, 620) * View().tile * 0.45f;
    return 0;
}

// Smart auto-hide: does the focused window (or a dialog of it) cover the visible Dock area?
// Like the "smart auto-hide" of Windows docks: a maximized window or one dragged to the bottom hides the Dock.
bool WindowOverDock() {
    RECT dk = ToScreenRect({ View().bg.left, WinH() - (View().tile + PAD_TOP + PAD_BOTTOM + MARGIN), View().bg.right, WinH() });
    if (dk.right <= dk.left) return false;
    // only the focused app counts (issue #38: "only the one that has the focus"): the front window and the windows of the same owner (its
    // dialogs). A window behind touching the Dock no longer hides it; the desktop or WacOS in front show it.
    HWND fg = GetForegroundWindow();
    HWND fgRoot = fg ? GetAncestor(fg, GA_ROOTOWNER) : nullptr;
    // The desktop in focus (clicked on the desktop area): the Dock appears, as before, unless an app has just opened.
    bool mesaNaFrente = false;
    if (fgRoot) { wchar_t cls[64] = {}; GetClassNameW(fgRoot, cls, 64); mesaNaFrente = mesa::IsDeskClass(cls); }
    // issue #64: Chrome opened from the Dock appeared on top without receiving focus (Windows doesn't let one app take focus
    // from another, and the focus stayed on the desktop or on the previous app), and the Dock stayed on top of it until you clicked Chrome. The
    // app window furthest forward on screen counts, which is the focused one almost always; one behind still doesn't count (issue #38).
    {
        HWND top = nullptr;
        for (HWND h = GetTopWindow(nullptr); h; h = GetWindow(h, GW_HWNDNEXT)) {
            if (!IsWindowVisible(h) || IsIconic(h) || apps::IsShellWindow(h) || shell::Nossa(h) || !apps::IsAppWindow(h)) continue;
            DWORD cl = 0; DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cl, sizeof(cl)); if (cl) continue;
            if (GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOPMOST) continue;  // "always on top" (players, utilities)
            top = h; break;
        }
        if (top && mesaNaFrente) {  // on the desktop: only an app opened just now (the Chrome that just opened from the Dock)
            App* a = apps::OfWindow(top);
            if (!a || !a->abertoEm || GetTickCount() - a->abertoEm > 15000) top = nullptr;
        }
        if (top) fgRoot = GetAncestor(top, GA_ROOTOWNER);
        else if (mesaNaFrente) return false;
    }
    if (!fgRoot || apps::IsShellWindow(fgRoot) || shell::Nossa(fgRoot)) return false;
    struct C { RECT dk; bool hit; HWND raiz; } c{ dk, false, fgRoot };
    EnumWindows([](HWND h, LPARAM p) -> BOOL {
        auto* c = (C*)p;
        if (!IsWindowVisible(h) || IsIconic(h) || apps::IsShellWindow(h) || shell::Nossa(h)) return TRUE;
        if (GetAncestor(h, GA_ROOTOWNER) != c->raiz) return TRUE;  // of another app (or from behind)
        LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
        bool app = apps::IsAppWindow(h);
        // a dialog of an app (a window with an owner) also counts; menus, tips, and transparent layers don't
        if (!app && (!GetWindow(h, GW_OWNER) || (ex & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT)))) return TRUE;
        if (!app) { DWORD cl = 0; DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cl, sizeof(cl)); if (cl) return TRUE; }
        RECT r; if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r)))) GetWindowRect(h, &r);
        RECT x; if (IntersectRect(&x, &r, &c->dk)) { c->hit = true; return FALSE; }
        return TRUE;
    }, (LPARAM)&c);
    return c.hit;
}

// Hide now? Always (regular auto-hide) or only with a window on top (smart); the mouse at the bottom edge shows it.
bool WantHidden() {
    POINT c; GetCursorPos(&c);
    RECT mon = Monitor();
    float sc = Sc();
    // distance from the pointer to the Dock's edge (at the bottom, the bottom one; on the sides, the left or right one)
    bool along = Vert() ? c.y >= mon.top && c.y < mon.bottom : c.x >= mon.left && c.x < mon.right;
    LONG dist = Pos() == 1 ? c.x - mon.left : Pos() == 2 ? mon.right - 1 - c.x : mon.bottom - 1 - c.y;
    bool nearEdge = along && dist >= 0 && (dist <= 1 || (View().reveal > 0.5f && dist < (LONG)((View().bg.bottom - View().bg.top + 30) * sc)));
    if (g_smart && GetTickCount() - View().coverAt >= 100) { View().coverAt = GetTickCount(); View().covered = WindowOverDock(); }
    return (!g_smart || View().covered) && !nearEdge && View().press < 0;
}

bool Animating() {
    for (auto& a : apps::list) if ((a.launchedAt && GetTickCount() - a.launchedAt < 8000) || (a.attentionAt && GetTickCount() - a.attentionAt < 1800)) return true;
    for (auto& [id, t] : g_nudge) if (GetTickCount() - t < 640) return true;
    { double nw = anim::Now(); for (auto& gh : View().ghosts) if (nw - gh.t0 < SLOT_MS + 20) return true; for (auto& [id, t] : View().appIn) if (nw - t < SLOT_MS + 20) return true; }
    if ((View().poof.t0 > 0 && anim::Now() - View().poof.t0 < POOF_MS)) return true;
    if (g_magnify && ((View().mouseX >= 0 && View().magAmt < 0.999f) || (View().mouseX < 0 && View().magAmt > 0.001f))) return true;  // magnification entering/leaving
    for (auto& it : View().items) if (it.kind == I_MINWIN && (it.leaving || SlotFactor(it) < 0.999f || genio::Busy(it.win))) return true;
    return View().dragging || (g_autohide && ((View().hidden && View().reveal > 0) || (!View().hidden && View().reveal < 1)));
}

std::wstring Label(const Item& it) {
    if (it.kind == I_GHOST) return L"";
    if (it.kind == I_APP) return apps::NomeVisivel(IconName(apps::list[it.app]), IconExe(apps::list[it.app]));
    if (it.kind == I_MINWIN) { wchar_t t[200] = {}; GetWindowTextW(it.win, t, 200); return t[0] ? t : apps::NomeVisivel(IconName(apps::list[it.app]), IconExe(apps::list[it.app])); }
    if (it.kind == I_DOWNLOADS) return L"Downloads";
    if (it.kind == I_FOLDER && it.folder >= 0 && it.folder < (int)g_folders.size()) return FolderName(g_folders[it.folder]);
    if (it.kind == I_LAUNCHPAD) return LEO_DOCK ? Tr(L"Aplicativos") : L"Launchpad";  // Leopard: the Applications folder
    if (it.kind == I_TRASH) return Tr(L"Lixeira");
    return L"";
}


void PaintBack() {
    float sc = Sc();
    RECT bgs = ToScreenRect(View().bg);  // on the sides the background is upright (taller than wide)
    int x = bgs.left, y = bgs.top, w = bgs.right - bgs.left, h = bgs.bottom - bgs.top;
    if (View().reveal <= 0.01f || LEO_DOCK) { ShowWindow(View().back, SW_HIDE); View().lastBg = {}; return; }  // Leopard: no glass behind (the shelf is drawn with the icons)
    if (!memcmp(&View().bg, &View().lastBg, sizeof(View().bg)) && IsWindowVisible(View().back)) return;  // nothing changed
    View().lastBg = View().bg;
    float rad = DOCK_RADIUS;
    bool dark = ui::Dark();
    if (View().glass) {  // Composition glass: clipping with the same curve as the Dock
        SetWindowPos(View().back, View().thumbWnd ? View().thumbWnd : View().icons, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        D2D1_COLOR_F tint = dark ? D2D1::ColorF(0.13f, 0.14f, 0.15f, 0.50f) : D2D1::ColorF(0.98f, 0.98f, 0.99f, 0.38f);
        // Tahoe: glass color measured on screen (macOS26-Theme-Reference guide, sections 52 and 60): output ≈ 0.61 × background + 0.11
        // in the dark (39 % of a gray 0.28 over the blurred background); in the light the average rises ~0.11 (gray 0.56)
        if (TAHOE_DOCK) tint = dark ? D2D1::ColorF(0.28f, 0.28f, 0.29f, 0.39f) : D2D1::ColorF(0.56f, 0.56f, 0.57f, 0.39f);
        // (16-17/11/2026: the Dock's black tint was reverted by request; the Transparent filter is only on the icons)
        // Customize the Dock: color (light, dark, or the accent one) and how much the tint covers the blur
        if (g_vidroCor == 1) tint = D2D1::ColorF(0.97f, 0.97f, 0.98f, tint.a);
        else if (g_vidroCor == 2) tint = D2D1::ColorF(0.10f, 0.10f, 0.11f, tint.a);
        else if (g_vidroCor == 3) { D2D1_COLOR_F ac = ui::Accent(); tint = D2D1::ColorF(ac.r, ac.g, ac.b, tint.a); }
        if (g_vidroOpac >= 0) tint.a = g_vidroOpac;
        backdrop::Set(View().back, (float)w, (float)h, rad * sc, tint);
        return;
    }
    // Without Composition: acrylic with the DWM's 8 corner, shrunk to fit inside the curve.
    int in = rad > 8 ? (int)std::ceil((rad - 8) * sc * 0.293f) + 1 : 0;
    x += in; y += in; w -= 2 * in; h -= 2 * in;
    SetWindowPos(View().back, View().thumbWnd ? View().thumbWnd : View().icons, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    auto* rt = ui::Begin(View().sb, w, h, sc);
    if (!rt) return;
    ID2D1SolidColorBrush* br = nullptr;
    D2D1_COLOR_F fill = dark ? D2D1::ColorF(0.11f, 0.11f, 0.12f, 0.30f) : D2D1::ColorF(1, 1, 1, 0.20f);
    if (g_vidroCor == 1) fill = D2D1::ColorF(1, 1, 1, fill.a);
    else if (g_vidroCor == 2) fill = D2D1::ColorF(0.10f, 0.10f, 0.11f, fill.a);
    else if (g_vidroCor == 3) { D2D1_COLOR_F ac = ui::Accent(); fill = D2D1::ColorF(ac.r, ac.g, ac.b, fill.a); }
    if (g_vidroOpac >= 0) fill.a = g_vidroOpac;
    rt->CreateSolidColorBrush(fill, &br);
    rt->FillRectangle(D2D1::RectF(0, 0, w / sc, h / sc), br);
    br->Release();
    ui::End(View().sb, false);
}

// where a minimized window's thumbnail goes (pt, in the icon window, already upright): it fits in a
// square of 92% of the icon, with the window's aspect ratio, resting on the foot of the icons
D2D1_RECT_F MinThumbRect(const Item& it, float baseline) {
    float box = it.size * 0.92f;
    float ww = 16, wh = 10;
    auto f = View().thumbs.find(it.win);
    SIZE sz{};
    if (f != View().thumbs.end() && SUCCEEDED(DwmQueryThumbnailSourceSize(f->second, &sz)) && sz.cx > 0 && sz.cy > 0) { ww = (float)sz.cx; wh = (float)sz.cy; }
    else { RECT r{}; WINDOWPLACEMENT wp{ sizeof(wp) }; if (GetWindowPlacement(it.win, &wp)) r = wp.rcNormalPosition; if (r.right > r.left) { ww = (float)(r.right - r.left); wh = (float)(r.bottom - r.top); } }
    float k = std::min(box / ww, box / wh);
    float w = ww * k, h = wh * k;
    D2D1_POINT_2F c = ToWin(it.cx, baseline - it.size / 2);
    return { c.x - w / 2, c.y - h / 2, c.x + w / 2, c.y + h / 2 };
}

// DWM thumbnails of the minimized windows, in the own window between the background and the icon one
void UpdateThumbs(float baseline) {
    if (!View().thumbWnd) return;
    float sc = Sc();
    RECT strip = Strip();
    std::vector<std::pair<const Item*, RECT>> rects;
    bool show = !View().fullscreen && View().reveal > 0.5f;
    for (auto& it : View().items) {
        if (it.kind != I_MINWIN) continue;
        if (!SlotSettled(it)) {  // arriving or leaving: no thumbnail here
            auto f = View().thumbs.find(it.win);
            if (f != View().thumbs.end()) { DWM_THUMBNAIL_PROPERTIES tp{}; tp.dwFlags = DWM_TNP_VISIBLE; tp.fVisible = FALSE; DwmUpdateThumbnailProperties(f->second, &tp); }
            continue;
        }
        if (!View().thumbs.count(it.win)) { HTHUMBNAIL th = nullptr; if (SUCCEEDED(DwmRegisterThumbnail(View().thumbWnd, it.win, &th))) View().thumbs[it.win] = th; }
        D2D1_RECT_F r = MinThumbRect(it, baseline);
        RECT px{ strip.left + (LONG)std::lround(r.left * sc), strip.top + (LONG)std::lround(r.top * sc), strip.left + (LONG)std::lround(r.right * sc), strip.top + (LONG)std::lround(r.bottom * sc) };
        rects.push_back({ &it, px });
    }
    if (rects.empty() || !show) { ShowWindow(View().thumbWnd, SW_HIDE); return; }
    // Keeps the strip stable for the DWM and clips only the thumbnail region.
    // HTTRANSPARENT alone doesn't pass clicks to processes behind the Dock.
    RECT current{};
    GetWindowRect(View().thumbWnd, &current);
    if (!IsWindowVisible(View().thumbWnd) || !EqualRect(&current, &strip)) {
        SetWindowPos(View().thumbWnd, View().icons, strip.left, strip.top, strip.right - strip.left,
                     strip.bottom - strip.top, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
    std::vector<RECT> region;
    region.reserve(rects.size());
    for (const auto& entry : rects) {
        RECT bounds = entry.second;
        OffsetRect(&bounds, -strip.left, -strip.top);
        region.push_back(bounds);
    }
    const auto& previous = View().thumbRegion;
    if (region.size() != previous.size() ||
        !std::equal(region.begin(), region.end(), previous.begin(), [](const RECT& a, const RECT& b) { return EqualRect(&a, &b); })) {
        HRGN mask = CreateRectRgn(0, 0, 0, 0);
        HRGN part = CreateRectRgn(0, 0, 0, 0);
        if (mask && part) {
            for (const RECT& bounds : region) {
                SetRectRgn(part, bounds.left, bounds.top, bounds.right, bounds.bottom);
                CombineRgn(mask, mask, part, RGN_OR);
            }
            if (SetWindowRgn(View().thumbWnd, mask, TRUE)) {
                View().thumbRegion = std::move(region);
                mask = nullptr;
            }
        }
        if (mask) DeleteObject(mask);
        if (part) DeleteObject(part);
    }
    for (auto& [it, px] : rects) {
        auto f = View().thumbs.find(it->win);
        if (f == View().thumbs.end()) continue;
        DWM_THUMBNAIL_PROPERTIES tp{};
        tp.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_OPACITY | DWM_TNP_SOURCECLIENTAREAONLY;
        tp.rcDestination = { px.left - strip.left, px.top - strip.top, px.right - strip.left, px.bottom - strip.top };
        tp.fVisible = TRUE; tp.opacity = 255; tp.fSourceClientAreaOnly = FALSE;
        DwmUpdateThumbnailProperties(f->second, &tp);
    }
}

// ---- Red badge (number of alerts), like on the Mac
// Windows doesn't let you read the number that apps put in the taskbar (Discord's extra icon). It comes from:
//  - the app's Windows notifications (Notification Center) that arrived after the last time it
//    was in front: opened the app, the number goes away;
//  - "(3)" at the start of the window title (WhatsApp Web, Gmail and the like).
std::map<std::wstring, long long> g_seen;  // app id -> when it was last in front (FILETIME)
long long g_shellStart;                    // alerts from before the Shell opened don't count
HWINEVENTHOOK g_fgHook;

long long NowFt() { FILETIME f; GetSystemTimeAsFileTime(&f); return ((long long)f.dwHighDateTime << 32) | f.dwLowDateTime; }
std::wstring LowerS(std::wstring s) { for (auto& c : s) c = towlower(c); return s; }

int BadgeCount(const App& a) {
    if (a.finder) return 0;
    int title = 0;
    for (auto& w : a.wins) {
        const std::wstring& t = w.title;
        if (t.size() > 2 && t[0] == L'(') {
            size_t e = t.find(L')');
            if (e != std::wstring::npos && e > 1 && e < 6) {
                int n = 0; bool ok = true;
                for (size_t i = 1; i < e; i++) { if (!iswdigit(t[i])) { ok = false; break; } n = n * 10 + (t[i] - L'0'); }
                if (ok) title = std::max(title, n);
            }
        }
    }
    long long since = g_shellStart;
    auto it = g_seen.find(a.id);
    if (it != g_seen.end()) since = std::max(since, it->second);
    std::wstring name = LowerS(a.name), id = a.id;
    std::wstring stem = a.exe.substr(a.exe.find_last_of(L'\\') + 1);
    if (stem.size() > 4) stem.resize(stem.size() - 4);
    int toasts = 0;
    static std::vector<notificacoes::Brief> cache;
    static DWORD cacheAt;
    if (GetTickCount() - cacheAt > 300) { cache = notificacoes::Recentes(); cacheAt = GetTickCount(); }
    for (auto& n : cache) {
        if (n.time <= since) continue;
        std::wstring app = LowerS(n.app), au = LowerS(n.aumid);
        bool match = (!name.empty() && app == name) || id == L"aumid:" + au ||
                     (!stem.empty() && stem.size() >= 4 && (app == stem || au.find(stem) != std::wstring::npos));
        if (match) toasts++;
    }
    return std::max(title, toasts);
}

// ib: the visible body of the icon (without the margin of the bundle PNGs)
void DrawBadge(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* br, D2D1_RECT_F ib, int n) {
    float body = ib.right - ib.left;
    float cx = (ib.left + ib.right) / 2, cy = (ib.top + ib.bottom) / 2;
    // measurements from the Mac reference (Messages icon): circle of ~44% of the icon, passing ~13% of the edge
    // to the right and ~10% up; thin number, ~55% of the circle
    float d = body * 0.44f;
    std::wstring t = n > 99 ? L"99+" : std::to_wstring(n);
    IDWriteTextFormat* tf = ui::Format(d * 0.60f, DWRITE_FONT_WEIGHT_NORMAL, false, DWRITE_TEXT_ALIGNMENT_CENTER);
    float tw = tf ? ui::TextWidth(tf, t) : d * 0.5f;
    float w = std::max(d, tw + d * 0.55f);
    float bx = cx + body / 2 + body * 0.13f - w / 2, by = cy - body / 2 - body * 0.10f + d / 2;  // right edge and top going past the icon
    D2D1_RECT_F r{ bx - w / 2, by - d / 2, bx + w / 2, by + d / 2 };
    br->SetColor(D2D1::ColorF(0, 0, 0, 0.18f));  // little shadow
    rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(r.left, r.top + d * 0.04f, r.right, r.bottom + d * 0.06f), d / 2, d / 2), br);
    br->SetColor(D2D1::ColorF(1.0f, 0.231f, 0.188f));  // system red (#FF3B30)
    rt->FillRoundedRectangle(D2D1::RoundedRect(r, d / 2, d / 2), br);
    if (tf) {
        tf->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        br->SetColor(D2D1::ColorF(1, 1, 1));
        rt->DrawTextW(t.c_str(), (UINT32)t.size(), tf, D2D1::RectF(r.left, r.top - d * 0.04f, r.right, r.bottom - d * 0.04f), br);
        tf->Release();
    }
}

void Paint();
void CALLBACK FgEvent(HWINEVENTHOOK, DWORD, HWND h, LONG obj, LONG, DWORD, DWORD) {
    if (obj != OBJID_WINDOW || !h) return;
    if (g_magnify && View().mouseX >= 0 && !View().fullscreen) RaiseLayers();
    if (App* a = apps::OfWindow(h)) {
        bool had = BadgeCount(*a) > 0;
        g_seen[a->id] = NowFt();
        if (had) Paint();
    }
}

// Issue #357: the Calendar icon shows today's date, like on the Mac (the bundle PNG has a fixed date). On top of
// the icon body (80% of the bundle drawing): the white background, the weekday in red, and the big number.
bool IsCalendarApp(const App& a) {
    if (g_customIcon[a.id]) return false;  // an icon chosen by the person stays as it is
    const std::wstring& e = a.exe;
    static const std::wstring nome = [] { std::wstring n = EXE_CALENDAR; for (auto& c : n) c = towlower(c); return n; }();
    return e.size() >= nome.size() && e.compare(e.size() - nome.size(), nome.size(), nome) == 0;
}
void DrawCalendarDate(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* br, D2D1_RECT_F iw) {
    static IDWriteTextFormat* tfDia = ui::Format(58, DWRITE_FONT_WEIGHT_LIGHT, false, DWRITE_TEXT_ALIGNMENT_CENTER);
    static IDWriteTextFormat* tfSemana = ui::Format(17, DWRITE_FONT_WEIGHT_SEMI_BOLD, false, DWRITE_TEXT_ALIGNMENT_CENTER);
    if (!tfDia || !tfSemana) return;
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t sem[32] = {}, dia[8];
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &st, L"ddd", sem, 32, nullptr);
    for (wchar_t* p = sem; *p; p++) *p = towupper(*p);
    for (wchar_t* p = sem; *p; p++) if (*p == L'.') { *p = 0; break; }  // "TER." -> "TER"
    swprintf_s(dia, L"%d", st.wDay);
    float W = iw.right - iw.left, m = W * 0.10f, B = W - 2 * m;
    D2D1_RECT_F body{ iw.left + m, iw.top + m, iw.right - m, iw.bottom - m };
    br->SetColor(D2D1::ColorF(1, 1, 1, 1));
    rt->FillRoundedRectangle(D2D1::RoundedRect(body, B * 0.225f, B * 0.225f), br);
    D2D1_MATRIX_3X2_F antes; rt->GetTransform(&antes);
    rt->SetTransform(D2D1::Matrix3x2F::Scale(B / 100.f, B / 100.f) * D2D1::Matrix3x2F::Translation(body.left, body.top) * antes);
    br->SetColor(D2D1::ColorF(0.96f, 0.23f, 0.21f, 1));
    rt->DrawTextW(sem, (UINT32)wcslen(sem), tfSemana, D2D1::RectF(0, 8, 100, 30), br);
    br->SetColor(D2D1::ColorF(0.16f, 0.16f, 0.17f, 1));
    rt->DrawTextW(dia, (UINT32)wcslen(dia), tfDia, D2D1::RectF(0, 22, 100, 96), br);
    rt->SetTransform(antes);
}

// The name label (pt, in the icon window, always upright): at the bottom, above the icon with the little arrow pointing down;
// on the sides, beside the icon with the little arrow pointing at it (like on the Mac with the Dock on the left or right).
struct LabelBox { D2D1_RECT_F r{}; D2D1_POINT_2F tri[3]{}; std::wstring t; };
bool LabelGeom(int lab, LabelBox& L) {
    if (!g_rotulos || lab < 0 || lab >= (int)View().items.size() || View().items[lab].kind == I_SEP || View().reveal <= 0.9f) return false;
    auto& it = View().items[lab];
    L.t = Label(it);
    float tw = ui::TextWidth(g_tfLabel, L.t) + 22, th = 26;
    float baseline = View().bg.top + PAD_TOP + View().tile;
    if (!Vert()) {
        float top = baseline - it.size - 14 - th;
        L.r = { it.cx - tw / 2, top, it.cx + tw / 2, top + th };
        float cx = it.cx, ab = L.r.bottom - 0.5f;
        L.tri[0] = { cx - 7, ab }; L.tri[1] = { cx, ab + 7 }; L.tri[2] = { cx + 7, ab };
        return true;
    }
    const float MAXW = 250;  // the side window has ~280 pt for the label: a long title gets "…"
    if (tw > MAXW) {
        while (L.t.size() > 1 && ui::TextWidth(g_tfLabel, L.t + L"…") + 22 > MAXW) L.t.pop_back();
        L.t += L"…";
        tw = ui::TextWidth(g_tfLabel, L.t) + 22;
    }
    D2D1_POINT_2F tip = ToWin(it.cx, baseline - it.size - 7.5f);
    float s = Pos() == 1 ? 1.f : -1.f;  // toward the inside of the screen
    float ab = tip.x + s * 7;
    L.r = s > 0 ? D2D1::RectF(ab - 0.5f, tip.y - th / 2, ab - 0.5f + tw, tip.y + th / 2) : D2D1::RectF(ab + 0.5f - tw, tip.y - th / 2, ab + 0.5f, tip.y + th / 2);
    L.tri[0] = { ab, tip.y - 7 }; L.tri[1] = tip; L.tri[2] = { ab, tip.y + 7 };
    return true;
}

void JumpIds(const App& a, std::wstring& exe, std::wstring& aumid);
void Paint() {
    if (g_desligado) {
        for (HWND window : { View().icons, View().back, View().thumbWnd })
            if (window) ShowWindow(window, SW_HIDE);
        return;
    }
    FitTile();
    if (!View().icons || View().fullscreen) {
        if (View().thumbWnd) ShowWindow(View().thumbWnd, SW_HIDE);
        return;
    }
    Layout();
    float sc = Sc();
    RECT strip = Strip();
    int W = strip.right - strip.left, H = strip.bottom - strip.top;
    if (W <= 0 || H <= 0) return;
    // Tight window on the Dock; full (space for the label and magnification) only with the mouse over it or
    // animating, so the rest of the bottom strip of the screen stays clickable.
    bool active = View().mouseX >= 0 || View().dragging || View().resizing || View().press >= 0 || View().dropHit >= 0 || Animating();
    LabelBox lbox;
    bool hasLabel = LabelGeom(View().dragging ? -1 : View().hover, lbox);
    D2D1_RECT_F bgw = RectToWin(View().bg);
    RECT want{ (LONG)std::floor(bgw.left * sc) - 2, (LONG)std::floor(bgw.top * sc) - 2, (LONG)std::ceil(bgw.right * sc) + 2, (LONG)std::ceil(bgw.bottom * sc) + 2 };
    {   // the Dock glass (window px, 16 bits each: left, top, right, bottom) so the menus don't pass over
        // it (src\menu\context_menu.cpp OpenLevel)
        auto u16 = [](LONG v) { return (ULONG_PTR)(std::clamp<LONG>(v, 0, 0xFFFF)); };
        ULONG_PTR pk = u16(want.left) | (u16(want.top) << 16);
        if (sizeof(ULONG_PTR) >= 8) pk |= ((ULONG_PTR)u16(want.right) << 16 << 16) | ((ULONG_PTR)u16(want.bottom) << 16 << 16 << 16);
        SetPropW(View().icons, L"WacOSDockVidro", (HANDLE)pk);
    }
    bool poofing = View().poof.t0 > 0 && anim::Now() - View().poof.t0 < POOF_MS;
    if (active && (!Vert() || View().dragging || View().resizing || poofing)) want = RECT{ 0, 0, W, H };
    else if (active) {
        // on the sides the window is wide (the label fits): only the icon column (with magnification and the bounce) and the
        // label receive the mouse; the rest stays clickable for the windows behind
        float head = std::max(g_magnify ? g_large - View().tile : 0.f, View().tile * 0.7f) + 8;
        D2D1_RECT_F a = RectToWin({ 0, View().bg.top - head, AxisLen(), WinH() });
        if (hasLabel) { a.left = std::min(a.left, lbox.r.left - 2); a.right = std::max(a.right, lbox.r.right + 2); }
        want = { (LONG)std::floor(a.left * sc), (LONG)std::floor(a.top * sc), (LONG)std::ceil(a.right * sc), (LONG)std::ceil(a.bottom * sc) };
    }
    want.left = std::max<LONG>(want.left, 0); want.right = std::min<LONG>(want.right, W);
    want.top = std::max<LONG>(want.top, 0); want.bottom = std::min<LONG>(want.bottom, H);
    if (want.bottom <= want.top) want.bottom = want.top + 1;
    if (want.right <= want.left) want.right = want.left + 1;
    // The image always has the size of the whole strip (it is never recreated, so nothing flickers); only the
    // window changes size and the content is offset to match.
    auto* rt = ui::GpuBegin(View().gi, W, H, sc);
    if (!rt) return;
    // Dock drawing in its own system (dockT: on the sides, rotated); icons, numbers, and labels upright (base)
    D2D1_MATRIX_3X2_F base; rt->GetTransform(&base);
    D2D1_MATRIX_3X2_F dockT = DockMatrix() * base;
    rt->SetTransform(dockT);
    bool moved = !EqualRect(&want, &View().win);
    bool dark = ui::Dark();
    ID2D1SolidColorBrush* br = nullptr;
    rt->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 0.004f), &br);
    float rad = DOCK_RADIUS;
    // almost transparent: only so the Dock background receives the click
    rt->FillRoundedRectangle(D2D1::RoundedRect(View().bg, rad, rad), br);
    float px = 1 / sc;
    // glass edges (like in Sequoia): 1 dark px outside, 1 light px just inside
    // (with Liquid Glass, the specular outline is drawn by the glass itself, in backdrop.cpp)
    // Leopard: the glass shelf in perspective. The top goes from the back (narrower, above the foot of the icons) to the
    // front edge; the front is a darker strip. Measurements taken from the 10.5 screenshots (48 icon): back depth of
    // ~0.43 icon, front of ~0.07, the sides recede ~0.9 of the depth.
    const bool leo = LEO_DOCK;
    float leoBack = 0, leoFront = 0, leoIn = 0;
    ID2D1PathGeometry* shelf = nullptr;
    auto lin = [&](D2D1_POINT_2F a, D2D1_POINT_2F b, std::initializer_list<D2D1_GRADIENT_STOP> st, auto draw) {
        ID2D1GradientStopCollection* gs = nullptr; ID2D1LinearGradientBrush* lb = nullptr;
        if (SUCCEEDED(rt->CreateGradientStopCollection(st.begin(), (UINT32)st.size(), &gs)) &&
            SUCCEEDED(rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(a, b), gs, &lb))) draw(lb);
        if (lb) lb->Release();
        if (gs) gs->Release();
    };
    if (leo) {
        float base = View().bg.top + PAD_TOP + View().tile;
        leoBack = base - View().tile * 0.52f; leoFront = View().bg.bottom - std::max(2.f, View().tile * 0.04f); leoIn = (leoFront - leoBack) * 0.95f;
        ID2D1Factory* fac = nullptr; rt->GetFactory(&fac);
        if (fac && SUCCEEDED(fac->CreatePathGeometry(&shelf))) {
            ID2D1GeometrySink* sk = nullptr;
            if (SUCCEEDED(shelf->Open(&sk))) {
                sk->BeginFigure({ View().bg.left + leoIn, leoBack }, D2D1_FIGURE_BEGIN_FILLED);
                sk->AddLine({ View().bg.right - leoIn, leoBack }); sk->AddLine({ View().bg.right, leoFront }); sk->AddLine({ View().bg.left, leoFront });
                sk->EndFigure(D2D1_FIGURE_END_CLOSED);
                sk->Close(); sk->Release();
            }
        }
        if (fac) fac->Release();
        // top (10.5 screenshot over the gray background: ~80 becomes ~125 at the back and ~150 at the front): TRANSLUCENT glass — the
        // wallpaper shows through it —, a faint white veil, a bit stronger near the back edge
        if (shelf) lin({ 0, leoBack }, { 0, leoFront }, { { 0, D2D1::ColorF(1, 1, 1, 0.36f) }, { 0.08f, D2D1::ColorF(0.96f, 0.96f, 0.98f, 0.24f) }, { 0.45f, D2D1::ColorF(0.92f, 0.92f, 0.95f, 0.20f) }, { 1, D2D1::ColorF(0.95f, 0.95f, 0.97f, 0.30f) } },
                       [&](ID2D1Brush* b) { rt->FillGeometry(shelf, b); });
        // front: the thin edge of the glass — a dark line and, below, the light line
        // the front edge of the glass: the bright, light corner (the strong white line) and the thin face below, lighter than the top
        br->SetColor(D2D1::ColorF(1, 1, 1, 0.92f));
        rt->FillRectangle(D2D1::RectF(View().bg.left, leoFront, View().bg.right, leoFront + px), br);
        lin({ 0, leoFront + px }, { 0, View().bg.bottom }, { { 0, D2D1::ColorF(0.86f, 0.86f, 0.88f, 0.80f) }, { 1, D2D1::ColorF(0.62f, 0.62f, 0.65f, 0.80f) } },
            [&](ID2D1Brush* b) { rt->FillRectangle(D2D1::RectF(View().bg.left, leoFront + px, View().bg.right, View().bg.bottom), b); });
        br->SetColor(D2D1::ColorF(1, 1, 1, 0.70f));  // the back edge (the light line behind the icons) and the sides
        rt->DrawLine({ View().bg.left + leoIn, leoBack }, { View().bg.right - leoIn, leoBack }, br, px);
        br->SetColor(D2D1::ColorF(1, 1, 1, 0.35f));
        rt->DrawLine({ View().bg.left + leoIn, leoBack }, { View().bg.left, leoFront }, br, px);
        rt->DrawLine({ View().bg.right - leoIn, leoBack }, { View().bg.right, leoFront }, br, px);
    }
    // reflection on the shelf top (Leopard): the icon drawing mirrored at its foot, clipped by the top and fading
    // toward the front
    auto reflect = [&](float baseY, auto draw) {
        if (!leo || !shelf) return;
        D2D1_GRADIENT_STOP st[2] = { { 0, D2D1::ColorF(1, 1, 1, 0.30f) }, { 1, D2D1::ColorF(1, 1, 1, 0) } };  // subtle, short reflection (10.5 screenshot)
        ID2D1GradientStopCollection* gs = nullptr; ID2D1LinearGradientBrush* lb = nullptr;
        if (SUCCEEDED(rt->CreateGradientStopCollection(st, 2, &gs)) &&
            SUCCEEDED(rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({ 0, baseY }, { 0, baseY + View().tile * 0.42f }), gs, &lb))) {
            rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), shelf, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), 1, lb), nullptr);
            D2D1_MATRIX_3X2_F old; rt->GetTransform(&old);
            rt->SetTransform(D2D1::Matrix3x2F::Scale(1, -1, { 0, baseY }) * old);
            draw();
            rt->SetTransform(old);
            rt->PopLayer();
        }
        if (lb) lb->Release();
        if (gs) gs->Release();
    };
    if (!leo && !(View().glass && backdrop::Liquid())) {
    br->SetColor(dark ? D2D1::ColorF(0, 0, 0, 0.40f) : D2D1::ColorF(0, 0, 0, 0.10f));
    rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(View().bg.left + px / 2, View().bg.top + px / 2, View().bg.right - px / 2, View().bg.bottom - px / 2), rad - px / 2, rad - px / 2), br, px);
    br->SetColor(dark ? D2D1::ColorF(1, 1, 1, 0.16f) : D2D1::ColorF(1, 1, 1, 0.55f));
    rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(View().bg.left + px * 1.5f, View().bg.top + px * 1.5f, View().bg.right - px * 1.5f, View().bg.bottom - px * 1.5f), rad - px * 1.5f, rad - px * 1.5f), br, px);
    }

    float baseline = View().bg.top + PAD_TOP + View().tile;  // foot of the icons
    for (int i = 0; i < (int)View().items.size(); i++) {
        auto& it = View().items[i];
        if (it.kind == I_SEP && leo) {
            // Leopard: the 10.5 "crosswalk" — short white horizontal bars stacked from the back to the front,
            // in perspective (wider and taller at the front), following the vanishing point of the top
            float w = View().bg.right - View().bg.left, t = w > 0 ? (it.cx - View().bg.left) / w : 0.5f;
            float bx = it.cx + (View().bg.left + leoIn + t * (w - 2 * leoIn) - it.cx) * 0.35f;  // the screenshot shows the column almost upright (just a little vanishing)
            const int N = 7;
            for (int d = 0; d < N; d++) {
                float a = (d + 0.15f) / N, b2 = (d + 0.62f) / N;
                float ya = leoBack + (leoFront - leoBack) * a, yb = leoBack + (leoFront - leoBack) * b2;
                float xa = bx + (it.cx - bx) * a, xb = bx + (it.cx - bx) * b2;
                float ha = View().tile * (0.10f + 0.09f * a), hb = View().tile * (0.10f + 0.09f * b2);
                ID2D1Factory* f2 = nullptr; rt->GetFactory(&f2);
                ID2D1PathGeometry* g2 = nullptr;
                if (f2 && SUCCEEDED(f2->CreatePathGeometry(&g2))) {
                    ID2D1GeometrySink* s2 = nullptr;
                    if (SUCCEEDED(g2->Open(&s2))) {
                        s2->BeginFigure({ xa - ha, ya }, D2D1_FIGURE_BEGIN_FILLED);
                        s2->AddLine({ xa + ha, ya }); s2->AddLine({ xb + hb, yb }); s2->AddLine({ xb - hb, yb });
                        s2->EndFigure(D2D1_FIGURE_END_CLOSED); s2->Close(); s2->Release();
                        br->SetColor(D2D1::ColorF(0.86f, 0.86f, 0.88f, 0.28f + 0.22f * a));  // discreet gray (user's reference photos)
                        rt->FillGeometry(g2, br);
                    }
                    g2->Release();
                }
                if (f2) f2->Release();
            }
            continue;
        }
        if (it.kind == I_SEP) {
            br->SetColor(dark ? D2D1::ColorF(1, 1, 1, 0.22f) : D2D1::ColorF(0, 0, 0, 0.18f));
            float h = View().tile * 0.93f, cy = (View().bg.top + View().bg.bottom) / 2;
            rt->DrawLine({ it.cx, cy - h / 2 }, { it.cx, cy + h / 2 }, br, 1);
            continue;
        }
        if (View().dragging && i == View().press && it.kind == I_APP) continue;  // it's in the user's hand
        if (it.kind == I_MINWIN) {
            if (!SlotSettled(it)) continue;  // arriving or leaving: the genie is drawing the window
            float s2 = it.size, box = s2 * 0.92f;
            D2D1_RECT_F tr = MinThumbRect(it, baseline);
            (void)box;
            App& a = apps::list[it.app];
            float bs = s2 * 0.40f;  // app icon, in the bottom-right corner
            D2D1_RECT_F br2{ tr.right - bs * 0.78f, tr.bottom - bs * 0.78f, tr.right + bs * 0.22f, tr.bottom + bs * 0.22f };
            rt->SetTransform(base);  // the thumbnail and the app icon are upright
            if (a.finder) ui::DrawFolder(rt, br2, 0xE8B7);
            else if (ID2D1Bitmap* b = IconBitmap(rt, a)) {
                float art2 = (br2.right - br2.left) * (a.mac ? ART_PACK : ART_WIN);
                float cx2 = (br2.left + br2.right) / 2, cy2 = (br2.top + br2.bottom) / 2;
                rt->DrawBitmap(b, D2D1::RectF(cx2 - art2 / 2, cy2 - art2 / 2, cx2 + art2 / 2, cy2 + art2 / 2), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
            }
            rt->SetTransform(dockT);
            continue;
        }
        float s = it.size * AppFactor(it);
        if (it.kind == I_GHOST) {  // leaving: shrinks along with the space
            if (it.ghost < 0 || it.ghost >= (int)View().ghosts.size() || s < 1) continue;
            auto& gh = View().ghosts[it.ghost];
            auto f = View().bmps.find(gh.id);
            float art = s * (gh.mac ? ART_PACK : ART_WIN);
            D2D1_RECT_F ir{ it.cx - art / 2, baseline - (s + art) / 2, it.cx + art / 2, baseline - (s - art) / 2 };
            rt->SetTransform(base);
            if (f != View().bmps.end() && f->second) rt->DrawBitmap(f->second, Up(ir), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
            rt->SetTransform(dockT);
            continue;
        }
        float dy = it.kind == I_APP ? BounceOffset(apps::list[it.app]) : 0;
        ID2D1Bitmap* b = nullptr;
        bool mac = false;
        if (it.kind == I_APP) { b = IconBitmap(rt, apps::list[it.app]); mac = apps::list[it.app].mac || g_customIcon[apps::list[it.app].id]; }
        else if (it.kind == I_DOWNLOADS && StackMode()) {  // Downloads as a Stack: the newest files stacked
            RefreshStack((int)std::lround(std::min(256.f, g_large * Sc())));
            float art = s * ART_WIN;
            D2D1_RECT_F sr{ it.cx - art / 2, baseline - (s + art) / 2, it.cx + art / 2, baseline - (s - art) / 2 };
            reflect(sr.bottom, [&] { DrawStack(rt, sr); });  // Leopard: the stack also reflects on the shelf
            rt->SetTransform(base);
            bool drew = DrawStack(rt, Up(sr));
            rt->SetTransform(dockT);
            if (drew) continue;
            b = PackBitmap(rt, L"folder downloads"); mac = b != nullptr;
        }
        else if (it.kind == I_LAUNCHPAD && !LEO_DOCK && (b = LaunchpadProprio(rt)) != nullptr) mac = true;
        else { b = PackBitmap(rt, it.kind == I_LAUNCHPAD ? L"Launchpad" : it.kind == I_DOWNLOADS ? L"folder downloads" : it.kind == I_FOLDER && it.folder >= 0 && it.folder < (int)g_folders.size() ? FolderIcon(g_folders[it.folder]) : g_trashFull ? L"trashfull@2x" : L"trashempty@2x"); mac = b != nullptr; }
        // Sequoia bundle icons already have the Mac margin; the Windows ones (cropped) keep the same visual body
        float art = s * (mac ? ART_PACK : ART_WIN);
        D2D1_RECT_F ir{ it.cx - art / 2, baseline - (s + art) / 2 + dy, it.cx + art / 2, baseline - (s - art) / 2 + dy };
        if (b) reflect(baseline + dy, [&] {  // mirrors at the foot of the drawing (the bundle PNG has a margin at the bottom)
            rt->DrawBitmap(b, ir, 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC); });
        {   // the icon, the number, and the click darkening upright (on the sides the Dock rotates, the icons don't)
            D2D1_RECT_F iw = Up(ir);
            rt->SetTransform(base);
            if (b) rt->DrawBitmap(b, iw, 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);  // downsizes 256 px without jagged edges
            else if (it.kind == I_APP) { if (apps::list[it.app].finder) ui::DrawFolder(rt, iw, 0xE8B7); }
            else if (it.kind == I_DOWNLOADS) ui::DrawFolder(rt, iw, 0xE896);
            else if (it.kind == I_FOLDER) ui::DrawFolder(rt, iw, 0xE8B7);
            else if (it.kind == I_TRASH) ui::DrawTrash(rt, iw, g_trashFull);
            // issue #357: today's date on top of the Calendar icon (after choosing the drawing above: in the middle of it,
            // the fallback folder was drawn on top of Finder, Downloads, and the Trash)
            if (b && mac && !leo && it.kind == I_APP && IsCalendarApp(apps::list[it.app])) DrawCalendarDate(rt, br, iw);
            if (it.kind == I_APP) if (int n = BadgeCount(apps::list[it.app])) {
                float m = mac ? (iw.right - iw.left) * 0.10f : 0;  // bundle PNG: body = 80% of the drawing
                DrawBadge(rt, br, D2D1::RectF(iw.left + m, iw.top + m, iw.right - m, iw.bottom - m), n);
            }
            if ((i == View().press && !View().dragging && GetKeyState(VK_LBUTTON) < 0) || i == View().dropHit) {  // pressed: darkens
                br->SetColor(D2D1::ColorF(0, 0, 0, i == View().dropHit ? 0.25f : 0.35f));
                rt->FillRoundedRectangle(D2D1::RoundedRect(iw, art * 0.22f, art * 0.22f), br);
            }
            rt->SetTransform(dockT);
        }
        // open-app dot; Finder, like on the Mac, is always open
        if (it.kind == I_APP && (!apps::list[it.app].wins.empty() || apps::list[it.app].finder) && shell::Setting(L"indicadores", L"1") == L"1") {
            if (leo) {
                // Leopard: the blue light of the open app, lit on the top next to the front edge (white core and the
                // cyan-blue glow spread to the sides)
                // measured: core (247,252,255) of ~2 px, halo (141,173,223) of ~6 px, at ~0.13 icon from the bottom edge
                D2D1_POINT_2F lc{ it.cx, View().bg.bottom - View().tile * 0.13f };
                float rx = std::max(3.f, View().tile * 0.14f), ry = std::max(1.5f, View().tile * 0.06f);
                D2D1_GRADIENT_STOP st[3] = { { 0, D2D1::ColorF(1, 1, 1, 1) }, { 0.32f, D2D1::ColorF(0.72f, 0.87f, 1, 0.95f) }, { 1, D2D1::ColorF(0.40f, 0.58f, 0.92f, 0) } };
                ID2D1GradientStopCollection* gs = nullptr; ID2D1RadialGradientBrush* rb = nullptr;
                if (SUCCEEDED(rt->CreateGradientStopCollection(st, 3, &gs)) &&
                    SUCCEEDED(rt->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(lc, { 0, 0 }, rx, ry), gs, &rb)))
                    rt->FillEllipse(D2D1::Ellipse(lc, rx, ry), rb);
                if (rb) rb->Release();
                if (gs) gs->Release();
            } else {
            bool tahoe = TAHOE_DOCK;  // Tahoe: small dot, a bit above the edge; dark on light, light on dark
            if (tahoe) br->SetColor(dark ? D2D1::ColorF(1, 1, 1, 0.85f) : D2D1::ColorF(0.05f, 0.07f, 0.20f, 0.85f));
            else br->SetColor(dark ? D2D1::ColorF(1, 1, 1, 0.55f) : D2D1::ColorF(0, 0, 0, 0.50f));
            float dr = std::max(1.25f, View().tile * (tahoe ? 0.028f : 0.034f));
            float dy = View().bg.bottom - View().tile * (tahoe ? 0.088f : 0.068f);
            if (g_indicador == 1) {  // bar (Customize the Dock): a rounded little bar of ~1/3 of the icon
                float hw = View().tile * 0.16f;
                rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(it.cx - hw, dy - dr * 0.8f, it.cx + hw, dy + dr * 0.8f), dr * 0.8f, dr * 0.8f), br);
            } else rt->FillEllipse(D2D1::Ellipse({ it.cx, dy }, dr, dr), br);
            }
        }
    }

    if (View().poof.t0 > 0 && anim::Now() - View().poof.t0 < POOF_MS) {  // the "poof": little smoke balls that open and vanish
        float u = (float)((anim::Now() - View().poof.t0) / POOF_MS), e = 1 - (1 - u) * (1 - u);
        float R = View().tile * (0.30f + 0.55f * e), alpha = (1 - u) * (1 - u);
        const int N = 7;
        for (int k = 0; k < N; k++) {
            float ang = k * 6.2832f / N + 0.4f, r = View().tile * (0.10f + 0.42f * e);
            float px2 = View().poof.x + std::cos(ang) * r, py2 = View().poof.y + std::sin(ang) * r * 0.8f;
            float pr = R * (0.42f + 0.10f * ((k * 37) % 5) / 4.f);
            br->SetColor(dark ? D2D1::ColorF(0.86f, 0.86f, 0.88f, 0.85f * alpha) : D2D1::ColorF(0.97f, 0.97f, 0.98f, 0.95f * alpha));
            rt->FillEllipse(D2D1::Ellipse({ px2, py2 }, pr, pr), br);
            br->SetColor(D2D1::ColorF(0, 0, 0, 0.10f * alpha));
            rt->DrawEllipse(D2D1::Ellipse({ px2, py2 }, pr, pr), br, 0.8f);
        }
        br->SetColor(dark ? D2D1::ColorF(0.93f, 0.93f, 0.95f, 0.9f * alpha) : D2D1::ColorF(1, 1, 1, alpha));
        rt->FillEllipse(D2D1::Ellipse({ View().poof.x, View().poof.y }, R * 0.55f, R * 0.5f), br);
    }

    // the name label, above the icon (on the sides, beside it); upright, in the window coordinates
    rt->SetTransform(base);
    if (hasLabel) {
        const std::wstring& t = lbox.t;
        float th = 26;
        D2D1_RECT_F r = lbox.r;
        if (leo) {  // Leopard: the name in a translucent black pill with white text, without the little arrow
            float rr2 = th / 2 - 2;
            D2D1_RECT_F q{ r.left, r.top + 2, r.right, r.bottom - 2 };
            br->SetColor(D2D1::ColorF(0, 0, 0, 0.62f));
            rt->FillRoundedRectangle(D2D1::RoundedRect(q, rr2, rr2), br);
            br->SetColor(D2D1::ColorF(1, 1, 1, 0.20f));
            rt->DrawRoundedRectangle(D2D1::RoundedRect(q, rr2, rr2), br, 0.8f);
            br->SetColor(D2D1::ColorF(1, 1, 1, 0.97f));
            rt->DrawTextW(t.c_str(), (UINT32)t.size(), g_tfLabel, r, br);
        } else {
        // Joins the box and the arrow to draw only the outer outline.
        const D2D1_POINT_2F* tip = lbox.tri;
        const auto box = D2D1::RoundedRect(r, 6, 6);
        Microsoft::WRL::ComPtr<ID2D1Factory> factory;
        rt->GetFactory(&factory);
        Microsoft::WRL::ComPtr<ID2D1RoundedRectangleGeometry> panel;
        Microsoft::WRL::ComPtr<ID2D1PathGeometry> arrow, bubble;
        Microsoft::WRL::ComPtr<ID2D1GeometrySink> arrowSink, bubbleSink;
        bool combined = false;
        if (SUCCEEDED(factory->CreateRoundedRectangleGeometry(box, &panel)) &&
            SUCCEEDED(factory->CreatePathGeometry(&arrow)) && SUCCEEDED(arrow->Open(&arrowSink))) {
            arrowSink->BeginFigure(tip[0], D2D1_FIGURE_BEGIN_FILLED);
            arrowSink->AddLine(tip[1]);
            arrowSink->AddLine(tip[2]);
            arrowSink->EndFigure(D2D1_FIGURE_END_CLOSED);
            if (SUCCEEDED(arrowSink->Close()) && SUCCEEDED(factory->CreatePathGeometry(&bubble)) &&
                SUCCEEDED(bubble->Open(&bubbleSink))) {
                HRESULT joined = panel->CombineWithGeometry(arrow.Get(), D2D1_COMBINE_MODE_UNION, nullptr, bubbleSink.Get());
                combined = SUCCEEDED(bubbleSink->Close()) && SUCCEEDED(joined);
            }
        }
        br->SetColor(dark ? D2D1::ColorF(0.17f, 0.17f, 0.18f, 0.92f) : D2D1::ColorF(0.94f, 0.94f, 0.95f, 0.95f));
        if (combined) rt->FillGeometry(bubble.Get(), br);
        else rt->FillRoundedRectangle(box, br);
        br->SetColor(dark ? D2D1::ColorF(1, 1, 1, 0.14f) : D2D1::ColorF(0, 0, 0, 0.10f));
        if (combined) rt->DrawGeometry(bubble.Get(), br, 0.8f);
        else rt->DrawRoundedRectangle(box, br, 0.8f);
        br->SetColor(dark ? D2D1::ColorF(1, 1, 1, 0.92f) : D2D1::ColorF(0, 0, 0, 0.85f));
        rt->DrawTextW(t.c_str(), (UINT32)t.size(), g_tfLabel, r, br);
        }
    }
    // icon being dragged
    if (View().dragging && View().press >= 0 && View().items[View().press].kind == I_APP) {
        App& a = apps::list[View().items[View().press].app];
        POINT c; GetCursorPos(&c);
        float mx = (c.x - strip.left) / sc, my = (c.y - strip.top) / sc;  // in the window (upright)
        float art = View().tile * (a.mac ? ART_PACK : ART_WIN);
        D2D1_RECT_F ir{ mx - art / 2, my - art / 2, mx + art / 2, my + art / 2 };
        if (a.finder) ui::DrawFolder(rt, ir, L'');
        else if (ID2D1Bitmap* b = IconBitmap(rt, a)) rt->DrawBitmap(b, ir, View().dragOut ? 0.5f : 1.f, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
        if (View().dragOut && !a.finder) {
            std::wstring t = Tr(L"Remover");
            float tw = ui::TextWidth(g_tfLabel, t) + 22;
            D2D1_RECT_F r{ mx - tw / 2, ir.top - 34, mx + tw / 2, ir.top - 10 };
            br->SetColor(D2D1::ColorF(0.17f, 0.17f, 0.18f, 0.92f));
            rt->FillRoundedRectangle(D2D1::RoundedRect(r, 6, 6), br);
            br->SetColor(D2D1::ColorF(1, 1, 1, 0.92f));
            rt->DrawTextW(t.c_str(), (UINT32)t.size(), g_tfLabel, r, br);
        }
    }
    br->Release();
    if (shelf) shelf->Release();
    ui::GpuEnd(View().gi);
    if (moved) {
        // The window always keeps the whole strip and the drawing without offsetting; only the region (where it receives the
        // mouse) changes. Before, the window changed size and the drawing was offset along with it, but the two things
        // reached the screen in different frames: the icons vanished for a frame when moving the mouse (flicker).
        bool first = IsRectEmpty(&View().win);
        View().win = want;
        SetWindowRgn(View().icons, CreateRectRgn(want.left, want.top, want.right, want.bottom), TRUE);
        RECT cur; GetWindowRect(View().icons, &cur);
        if (first || !EqualRect(&cur, &strip) || !IsWindowVisible(View().icons)) {
            ui::GpuOffset(View().gi, 0.f, 0.f);
            SetWindowPos(View().icons, HWND_TOPMOST, strip.left, strip.top, W, H, SWP_NOACTIVATE | SWP_SHOWWINDOW);
            MenusPorCima();
        }
    }
    PaintBack();
    UpdateThumbs(View().bg.top + PAD_TOP + View().tile);  // after the background: it goes between it and the icons
    KeepMagnifiedOnTop();
}

bool HitSep(float x, float y) {
    if (y < View().bg.top || y > View().bg.bottom) return false;
    for (auto& it : View().items) if (it.kind == I_SEP && std::fabs(x - it.cx) < SEP_W / 2) return true;
    return false;
}

int HitTest(float x, float y) {
    if (y < View().bg.top - (g_magnify ? g_large - View().tile : 0) || y > View().bg.bottom + MARGIN) return -1;
    for (int i = 0; i < (int)View().items.size(); i++) {
        float half = (View().items[i].kind == I_SEP ? SEP_W : std::max(View().items[i].size, View().tile)) / 2;
        if (x >= View().items[i].cx - half && x < View().items[i].cx + half && View().items[i].kind != I_SEP && View().items[i].kind != I_GHOST) return i;
    }
    return -1;
}

// ---- right-click menus
void OpenFinder(const std::wstring& args) {
    if (shell::nativo) { shell::AbrirFinder(args); return; }
    for (auto& a : apps::list) if (a.finder) { shell::Abrir(L"open", a.launch.c_str(), args.c_str(), nullptr, SW_SHOWNORMAL); return; }
}

ctxmenu::Item MI(const std::wstring& l, int id, bool checked = false, bool disabled = false) {
    ctxmenu::Item i; i.label = l; i.id = id; i.checked = checked; i.disabled = disabled; return i;
}
ctxmenu::Item MSep() { ctxmenu::Item i; i.separator = true; return i; }

int ShowMenu(int itemIndex, const std::vector<ctxmenu::Item>& items) {
    ctxmenu::PlainNext();  // the Dock menu on the Mac has no icons (not even in Tahoe)
    float sc = Sc();
    POINT pt = ToScreen(View().items[itemIndex].cx, View().bg.top - 8);
    if (!Vert()) {
        // at the bottom: the menu opens upward, centered on the icon, with the bottom edge 8 pt from the Dock (like on the Mac). The real
        // height comes from the menu itself (before: 22 pt per line counting the separators, and the menu got too tall)
        ctxmenu::AboveNext();
    } else  // from the sides: next to the icon, centered on it (on the right the menu flips to the left by itself: it doesn't fit)
        pt.y -= (LONG)std::lround((items.size() * 22 * sc + 12 * sc) / 2);
    ShowWindow(g_owner, SW_SHOWNA);  // hidden outside the menu: when visible, it received focus when minimizing the front window (#199)
    SetForegroundWindow(g_owner);
    int id = ctxmenu::ShowItems(g_owner, pt, items);
    ShowWindow(g_owner, SW_HIDE);
    return id;
}

// The newest in Downloads (Date Added), for the icon menu when the Stack is off. The reading uses the
// shared browser, the same as the panel and Finder.
std::vector<std::wstring> LatestDownloads(int n) {
    std::vector<std::wstring> out;
    std::wstring d;
    PWSTR p = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &p))) { d = p; CoTaskMemFree(p); }
    if (d.empty()) return out;
    nav::Opcoes o;
    o.ordem = nav::Ordem::Criado;
    o.decrescente = true;
    o.pastasPrimeiro = false;
    for (auto& e : nav::LerPasta(d, o).itens) {
        out.push_back(e.caminho);
        if ((int)out.size() >= n) break;
    }
    return out;
}

// the .exe and the identity (AUMID) of a Dock app, to find its shortcut lists
void JumpIds(const App& a, std::wstring& exe, std::wstring& aumid) {
    exe.clear(); aumid.clear();
    for (const std::wstring* c : { &a.exe, &a.launch }) {
        if (c->size() > 4 && !_wcsicmp(c->c_str() + c->size() - 4, L".exe") && c->rfind(L"aumid:", 0) != 0) { exe = *c; break; }
    }
    if (exe.empty() && !a.wins.empty()) {  // via the window's process
        DWORD pid = 0; GetWindowThreadProcessId(a.wins[0].hwnd, &pid);
        if (HANDLE ph = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
            wchar_t p[MAX_PATH]; DWORD n = MAX_PATH;
            if (QueryFullProcessImageNameW(ph, 0, p, &n)) exe = p;
            CloseHandle(ph);
        }
    }
    if (a.id.rfind(L"aumid:", 0) == 0) aumid = a.id.substr(6);
    else if (a.launch.rfind(L"shell:AppsFolder\\", 0) == 0) aumid = a.launch.substr(17);
    else if (!a.wins.empty()) aumid = atalhos::AumidOf(a.wins[0].hwnd);
}

void ContextMenu(int i) {
    auto& it = View().items[i];
    if (it.kind == I_DOWNLOADS) {  // like on the Mac: sort, view as (Fan, Grid, List) and open the folder
        pilhas::Menu(ToScreen(it.cx, View().bg.top - 4));
        g_stackAt = 0; g_stackPaths.clear();  // order or "View as" may have changed
        Paint();
        return;
    }
    if (it.kind == I_LAUNCHPAD) {  // like on the Mac (Open, Options); and the custom icon, requested on Discord
        if (LEO_DOCK) return;
        bool proprio = !apps::CustomIcon(L"Launchpad", L"").empty();
        ctxmenu::Item opts = MI(Tr(L"Opções"), 0);
        opts.sub.push_back(MI(Tr(L"Alterar Ícone…"), 2));
        if (proprio) opts.sub.push_back(MI(Tr(L"Restaurar Ícone Original"), 3));
        opts.sub.push_back(MSep());
        opts.sub.push_back(MI(Tr(L"Remover do Dock"), 4));
        int id = ShowMenu(i, { opts, MSep(), MI(Tr(L"Abrir"), 1) });
        if (id == 1) launchpad::Toggle();
        else if (id == 2) apps::ChooseIcon(L"Launchpad", L"");
        else if (id == 3) apps::RestoreIcon(L"Launchpad", L"");
        else if (id == 4) { shell::SetSetting(L"dock_launchpad", L"0"); dock::ReloadSettings(); }
        return;
    }
    if (it.kind == I_FOLDER) {  // user folder: open in the panel, open in Finder, remove from the Dock (issue #108)
        if (it.folder < 0 || it.folder >= (int)g_folders.size()) return;
        int id = ShowMenu(i, { MI(Tr(L"Abrir"), 1), MI(Tr(L"Abrir no Finder"), 2), MSep(), MI(Tr(L"Remover do Dock"), 3) });
        if (id == 1) pilhas::ShowFolder(ToScreen(it.cx, View().bg.top - 4), g_folders[it.folder]);
        else if (id == 2) OpenFinder(g_folders[it.folder]);
        else if (id == 3) { g_folders.erase(g_folders.begin() + it.folder); SaveFolders(); BuildItems(); Paint(); }
        return;
    }
    if (it.kind == I_TRASH) {
        int id = ShowMenu(i, { MI(Tr(L"Abrir"), 1), MSep(), MI(Tr(L"Esvaziar Lixeira…"), 2, false, !g_trashFull) });
        if (id == 1) OpenFinder(L"shell:RecycleBinFolder");  // the Trash in Finder
        if (id == 2)  // like on the Mac: the alert first, then empties without the Windows prompt, with the sound
            alertas::Confirm(Tr(L"Tem certeza de que deseja apagar permanentemente os itens da Lixeira?"), Tr(L"Você não pode desfazer esta ação."), Tr(L"Esvaziar Lixeira"), [] {
                SHEmptyRecycleBinW(nullptr, nullptr, SHERB_NOCONFIRMATION | SHERB_NOSOUND);
                shell::Sound(L"empty_trash");
                BuildItems(); Paint();
            });
        return;
    }
    App& a = apps::list[it.app];
    std::vector<ctxmenu::Item> m;
    for (int k = 0; k < (int)a.wins.size() && k < 15; k++) m.push_back(MI(a.wins[k].title, 3000 + k));
    if (!m.empty()) m.push_back(MSep());
    // from the app itself, like on the Mac: recent (Ableton projects...) and tasks (Chrome's "New window"...)
    std::vector<atalhos::Item> jl;
    atalhos::Media media;
    std::wstring mExe, mAumid;
    if (!a.finder) {
        std::wstring exe, aumid;
        JumpIds(a, exe, aumid);
        auto rec = atalhos::Recent(aumid, exe, 8);
        auto tasks = atalhos::Tasks(exe);
        media = atalhos::MediaOf(exe, aumid);
        mExe = exe; mAumid = aumid;
        if (media.has) {  // now playing (Spotify and the like), like in the Mac Dock
            std::wstring now = media.title;
            if (!media.artist.empty()) now += L" \u2014 " + media.artist;
            if (!now.empty()) m.push_back(MI(now, 0, false, true));
            m.push_back(MI(media.playing ? Tr(L"Pausar") : Tr(L"Reproduzir"), 7000));
            if (media.canNext) m.push_back(MI(Tr(L"Próxima"), 7001));
            if (media.canPrev) m.push_back(MI(Tr(L"Anterior"), 7002));
            m.push_back(MSep());
        }
        if (!rec.empty()) {
            m.push_back(MI(Tr(L"Recentes"), 0, false, true));
            for (auto& r : rec) { m.push_back(MI(r.title, 6000 + (int)jl.size())); jl.push_back(r); }
            m.push_back(MSep());
        }
        if (!tasks.empty()) {
            for (auto& t : tasks) { m.push_back(MI(t.title, 6000 + (int)jl.size())); jl.push_back(t); }
            m.push_back(MSep());
        }
    }
    if (a.finder) { m.push_back(MI(Tr(L"Nova Janela do Finder"), 20)); m.push_back(MI(Tr(L"Buscar…"), 21)); m.push_back(MSep()); }
    ctxmenu::Item opts = MI(Tr(L"Opções"), 0);
    if (!a.finder) {
        if (a.pinned || (a.recent && a.wins.empty())) opts.sub.push_back(MI(Tr(L"Remover do Dock"), 17));  // pinned and recent, like on the Mac
        if (!a.pinned || !a.wins.empty()) opts.sub.push_back(MI(Tr(L"Manter no Dock"), 10, a.pinned));
    } else opts.sub.push_back(MI(Tr(L"Manter no Dock"), 23, g_mostraFinder));  // issue #65: Finder can leave the Dock
    opts.sub.push_back(MI(Tr(L"Abrir ao Iniciar Sessão"), 11, apps::OpenAtLogin(a)));
    opts.sub.push_back(MI(Tr(L"Mostrar no Finder"), 12));
    // custom icon (Reddit request, 20/11/2026): choose an image or go back to the original
    opts.sub.push_back(MSep());
    opts.sub.push_back(MI(Tr(L"Alterar Ícone…"), 18));
    if (!CustomIconPath(a).empty()) opts.sub.push_back(MI(Tr(L"Restaurar Ícone Original"), 19));
    if (!a.finder) opts.sub.push_back(MI(Tr(L"Renomear…"), 22));  // requested on Discord
    m.push_back(opts);
    m.push_back(MSep());
    if (!a.wins.empty()) {
        m.push_back(MI(Tr(L"Mostrar Todas as Janelas"), 13));
        m.push_back(MI(Tr(L"Ocultar"), 14));
        if (!a.finder) m.push_back(MI(Tr(L"Encerrar"), 15));
    } else m.push_back(MI(Tr(L"Abrir"), 16));
    std::wstring id0 = a.id;
    int id = ShowMenu(i, m);
    App* ap = apps::FindById(id0);
    if (!ap) return;
    switch (id) {
    case 10: apps::SetPinned(*ap, !ap->pinned); dock::Update(); break;
    case 17:
        if (ap->pinned) apps::SetPinned(*ap, false);
        else apps::ForgetRecent(ap->id);  // recent: leaves the recent list
        dock::Update();
        break;
    case 11: apps::SetOpenAtLogin(*ap, !apps::OpenAtLogin(*ap)); break;
    case 12: apps::ShowInFinder(*ap); break;
    case 18: apps::ChooseIcon(IconName(*ap), IconExe(*ap)); break;
    case 22: apps::Renomear(IconName(*ap), IconExe(*ap)); break;
    case 23: shell::SetSetting(L"dock_finder", g_mostraFinder ? L"0" : L"1"); dock::ReloadSettings(); break;
    case 19: apps::RestoreIcon(IconName(*ap), IconExe(*ap)); break;
    case 13: missioncontrol::ToggleApp(apps::ExposeId(ap->id, ap->exe), ap->name); break;  // like on the Mac: the app's Exposé
    case 14: apps::Hide(*ap); break;
    case 15: apps::Quit(*ap); break;
    case 16: apps::Launch(*ap); dock::Update(); break;
    case 20: OpenFinder(L""); break;
    case 21: OpenFinder(L"--spotlight"); break;
    }
    if (id >= 6000 && id - 6000 < (int)jl.size()) { atalhos::Run(jl[id - 6000]); return; }
    if (id >= 7000 && id <= 7002) { atalhos::MediaCommand(mExe, mAumid, id - 7000); return; }
    if (id >= 3000 && id - 3000 < (int)ap->wins.size()) {
        HWND w = ap->wins[id - 3000].hwnd;
        if (IsIconic(w)) shell::Restaurar(w);
        SetForegroundWindow(w);
    }
}

// Add a folder to the Dock via the background context menu (until now you could only edit dock-pastas.txt)
void AddFolderToDock() {
    IFileOpenDialog* d = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&d)))) return;
    DWORD opts = 0;
    d->GetOptions(&opts);
    d->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    d->SetTitle(Tr(L"Adicionar Pasta ao Dock"));
    if (SUCCEEDED(d->Show(g_owner))) {
        IShellItem* it = nullptr;
        if (SUCCEEDED(d->GetResult(&it))) {
            PWSTR p = nullptr;
            if (SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p))) {
                std::wstring s = p;
                CoTaskMemFree(p);
                bool ja = std::any_of(g_folders.begin(), g_folders.end(), [&](const std::wstring& f) { return _wcsicmp(f.c_str(), s.c_str()) == 0; });
                if (!s.empty() && !ja) {
                    g_folders.push_back(s);
                    SaveFolders();
                    BuildItems();
                    Paint();
                    Log(L"dock: pasta adicionada ao Dock: %ls", s.c_str());
                }
            }
            it->Release();
        }
    }
    d->Release();
}

void BackgroundMenu() {
    POINT c; GetCursorPos(&c);
    ShowWindow(g_owner, SW_SHOWNA);  // hidden outside the menu: when visible, it received focus when minimizing the front window (#199)
    SetForegroundWindow(g_owner);
    if (!Vert()) { c.y = ToScreen(0, View().bg.top - 8).y; ctxmenu::AboveNext(); }  // like the icon menu: just above the Dock
    std::wstring tema = shell::Setting(L"tema", L"auto");
    int id = ctxmenu::ShowItems(g_owner, c, { MI(Tr(L"Ativar Ocultação"), 1, g_autohide && !g_smart), MI(Tr(L"Ocultação Inteligente"), 7, g_smart),
                                               MI(Tr(L"Ativar Ampliação"), 2, g_magnify), MSep(),
                                               MI(Tr(L"Aparência Automática"), 4, tema != L"claro" && tema != L"escuro"),
                                               MI(Tr(L"Aparência Clara"), 5, tema == L"claro"), MI(Tr(L"Aparência Escura"), 6, tema == L"escuro"), MSep(),
                                               MI(Tr(L"Adicionar Pasta ao Dock…"), 8), MSep(),
                                               MI(Tr(L"Ajustes do Dock…"), 3) });
    ShowWindow(g_owner, SW_HIDE);
    if (id >= 4 && id <= 6) {
        shell::SetSetting(L"tema", id == 4 ? L"auto" : id == 5 ? L"claro" : L"escuro");
        dock::ApplyTheme();
        menubar::ApplyTheme();
        return;
    }
    if (id == 1 || id == 7) {
        bool smart = id == 7 ? !g_smart : false, on = id == 7 ? smart : !(g_autohide && !g_smart);
        shell::SetSetting(L"ocultar", !on ? L"0" : smart ? L"inteligente" : L"1");
        g_autohide = on; g_smart = smart; View().covered = false; View().coverAt = 0; View().hidden = false;
        shell::ApplyWorkArea(); ui::FrameClock(View().icons, WM_DOCKFRAME, true);
    }
    if (id == 2) g_magnify = !g_magnify;
    if (id == 3) shell::OpenSettings(L"dock");
    if (id == 8) AddFolderToDock();
    Paint();
}

// the square of an item's icon on screen (without magnification: the resting position)
RECT IconSlotRect(const Item& it) {
    float s = View().tile, top = View().bg.top + PAD_TOP;
    return ToScreenRect({ it.cx - s / 2, top, it.cx + s / 2, top + s });
}

void LeftClick(int i) {
    auto& it = View().items[i];
    if (it.kind == I_MINWIN) {  // back to the screen through the funnel (reverse genie) and leaves the Dock
        HWND h = it.win;
        float s = it.size, top = View().bg.top + PAD_TOP + View().tile - s;
        RECT from = ToScreenRect({ it.cx - s / 2, top, it.cx + s / 2, top + s });
        if (genio::Restore(h, from)) { apps::Refresh(); BuildItems(); Paint(); return; }
        shell::Restaurar(h);
        shell::TrazPraFrente(h);
        apps::Refresh(); BuildItems(); Paint();
        return;
    }
    if (it.kind == I_APP) {
        App& a = apps::list[it.app];
        // The icon also groups Explorer, but it does not replace a Finder window on click.
        if (a.finder && std::none_of(a.wins.begin(), a.wins.end(), [](const AppWin& win) {
                wchar_t cls[32]{};
                return GetClassNameW(win.hwnd, cls, _countof(cls)) && !wcscmp(cls, L"ArquivosJanela");
            })) {
            OpenFinder(L"");
            ui::FrameClock(View().icons, WM_DOCKFRAME, true);
            return;
        }
        // the app is already in front: the click hides it (the windows vanish and come back on the next click)
        HWND fg = GetForegroundWindow();
        HWND fgDono = fg ? GetAncestor(fg, GA_ROOTOWNER) : nullptr;  // dialog or app tool window: the owner counts
        bool front = false;
        for (auto& w : a.wins) if ((w.hwnd == fg || w.hwnd == fgDono) && !IsIconic(w.hwnd)) front = true;
        // the front window belongs to the app but is not in the Dock list (untitled window, the "own bar" of some
        // apps, another window of the same process): it counts too (issue #29: "clicking the icon doesn't minimize")
        if (!front && fg && !IsIconic(fg) && !apps::IsShellWindow(fg) && !a.wins.empty() && apps::OfWindow(fgDono ? fgDono : fg) == &a) front = true;
        if (!front && !a.wins.empty() && !(fg && IsIconic(fg))) {  // diagnostic: why the click activates instead of hiding (classes only, no titles)
            wchar_t c1[64] = L"-", c2[64] = L"-";
            if (fg) GetClassNameW(fg, c1, 64);
            if (fgDono && fgDono != fg) GetClassNameW(fgDono, c2, 64);
            Log(L"dock: clique em %ls ativa (frente: %ls, dona %ls; %zu janelas do app)", a.name.c_str(), c1, c2, a.wins.size());
        }
        if (front && shell::Setting(L"dock_clique_oculta", L"1") == L"1") { apps::Hide(a); apps::Refresh(); BuildItems(); Paint(); return; }
        if (g_minNoIcone && !a.wins.empty()) {  // minimized to the icon: all minimized, the most recent leaves the icon through the funnel
            bool anyShown = false;
            for (auto& w : a.wins) if (!w.minimized && !apps::IsHidden(w.hwnd)) anyShown = true;
            HWND m = nullptr;
            for (auto& w : a.wins) if (w.minimized && !apps::IsHidden(w.hwnd)) { m = w.hwnd; break; }
            if (!anyShown && m && genio::Restore(m, IconSlotRect(it))) { apps::Refresh(); BuildItems(); Paint(); return; }
        }
        apps::Activate(a); ui::FrameClock(View().icons, WM_DOCKFRAME, true); return;
    }
    if (it.kind == I_TRASH) { OpenFinder(L"shell:RecycleBinFolder"); return; }  // the Trash in Finder, not in Explorer
    // the folder opens in the navigable panel (grid, with back); Finder stays on the right button and the panel menu
    if (it.kind == I_FOLDER) { if (it.folder >= 0 && it.folder < (int)g_folders.size()) pilhas::ShowFolder(ToScreen(it.cx, View().bg.top - 4), g_folders[it.folder]); return; }
    if (it.kind == I_LAUNCHPAD && LEO_DOCK) { dock::OpenAppsStack(); return; }  // Leopard: the Applications folder as a Grid Stack (10.5)
    if (it.kind == I_LAUNCHPAD) { launchpad::Toggle(); return; }
    if (it.kind == I_DOWNLOADS && shell::Setting(L"pilhas", L"1") == L"1") {  // Grid Stack, like on the Mac
        pilhas::Show(ToScreen(it.cx, View().bg.top - 4));
        return;
    }
    if (it.kind == I_DOWNLOADS) {
        auto files = LatestDownloads(12);
        std::vector<ctxmenu::Item> m;
        for (int k = 0; k < (int)files.size(); k++) m.push_back(MI(files[k].substr(files[k].find_last_of(L'\\') + 1), 5000 + k));
        if (m.empty()) m.push_back(MI(Tr(L"Nenhum item"), 0, false, true));
        m.push_back(MSep());
        m.push_back(MI(Tr(L"Abrir no Finder"), 30));
        int id = ShowMenu(i, m);
        if (id == 30) OpenFinder(L"shell:Downloads");
        else if (id >= 5000 && id - 5000 < (int)files.size()) shell::Abrir(L"open", files[id - 5000].c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
}

// ---- dropping files on the Dock: on the Trash it deletes (with undo), on an app it opens with it
struct DockDrop : IDropTarget {
    DockView& view;
    explicit DockDrop(DockView& target) : view(target) {}
    LONG ref = 1;
    STDMETHODIMP QueryInterface(REFIID iid, void** o) override {
        if (iid == IID_IUnknown || iid == IID_IDropTarget) { *o = this; AddRef(); return S_OK; }
        *o = nullptr; return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++ref; }
    STDMETHODIMP_(ULONG) Release() override { ULONG remaining = --ref; if (!remaining) delete this; return remaining; }
    int At(POINTL p) {
        D2D1_POINT_2F q = ScreenToLocal(POINT{ p.x, p.y });
        return HitTest(q.x, q.y);
    }
    // only dragged shortcuts/programs: dropped on apps (not on the Trash or Downloads), they get pinned to the Dock
    bool programs = false;
    static std::vector<std::wstring> Files(IDataObject* d) {
        std::vector<std::wstring> files;
        FORMATETC fe{ CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
        STGMEDIUM sm{};
        if (d && SUCCEEDED(d->GetData(&fe, &sm))) {
            HDROP hd = (HDROP)GlobalLock(sm.hGlobal);
            UINT n = DragQueryFileW(hd, 0xFFFFFFFF, nullptr, 0);
            for (UINT k = 0; k < n; k++) { wchar_t f[MAX_PATH * 2]; DragQueryFileW(hd, k, f, MAX_PATH * 2); files.push_back(f); }
            GlobalUnlock(sm.hGlobal);
            ReleaseStgMedium(&sm);
        }
        return files;
    }
    bool PinSpot(int i) {  // outside the Trash, Downloads and minimized windows
        if (!programs) return false;
        return i < 0 || View().items[i].kind == I_APP || View().items[i].kind == I_SEP || View().items[i].kind == I_LAUNCHPAD;
    }
    DWORD Effect(int i) {
        if (PinSpot(i)) return DROPEFFECT_LINK;
        if (i < 0) return DROPEFFECT_NONE;
        if (View().items[i].kind == I_TRASH || View().items[i].kind == I_FOLDER) return DROPEFFECT_MOVE;  // folder: move into it (issue #108)
        if (View().items[i].kind == I_APP) return DROPEFFECT_COPY;
        return DROPEFFECT_NONE;
    }
    STDMETHODIMP DragEnter(IDataObject* d, DWORD, POINTL p, DWORD* e) override {
        auto files = Files(d);
        programs = !files.empty();
        for (auto& f : files) if (!apps::IsProgramFile(f)) programs = false;
        return DragOver(0, p, e);
    }
    STDMETHODIMP DragOver(DWORD, POINTL p, DWORD* e) override {
        UseDock scope(view);
        int i = At(p);
        *e = Effect(i);
        int hl = *e && !PinSpot(i) ? i : -1;  // pinning: without the "open with" highlight
        if (hl != View().dropHit) { View().dropHit = hl; Paint(); }
        return S_OK;
    }
    STDMETHODIMP DragLeave() override { UseDock scope(view); View().dropHit = -1; Paint(); return S_OK; }
    STDMETHODIMP Drop(IDataObject* d, DWORD, POINTL p, DWORD* e) override {
        UseDock scope(view);
        int i = At(p);
        *e = Effect(i);
        View().dropHit = -1;
        if (*e && PinSpot(i)) {  // pins each program at the spot where it was dropped (before the app under the mouse)
            int at = i >= 0 && View().items[i].kind == I_APP ? View().items[i].app : -1;
            bool any = false;
            for (auto& f : Files(d)) if (apps::PinPath(f, at)) { any = true; if (at > 0) at++; }
            programs = false;
            if (any) { apps::Refresh(); BuildItems(); }
            Paint();
            return S_OK;
        }
        programs = false;
        FORMATETC fe{ CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
        STGMEDIUM sm{};
        std::vector<std::wstring> files;
        if (*e && SUCCEEDED(d->GetData(&fe, &sm))) {
            HDROP hd = (HDROP)GlobalLock(sm.hGlobal);
            UINT n = DragQueryFileW(hd, 0xFFFFFFFF, nullptr, 0);
            for (UINT k = 0; k < n; k++) { wchar_t f[MAX_PATH * 2]; DragQueryFileW(hd, k, f, MAX_PATH * 2); files.push_back(f); }
            GlobalUnlock(sm.hGlobal);
            ReleaseStgMedium(&sm);
        }
        if (!files.empty() && View().items[i].kind == I_FOLDER) {  // user folder in the Dock (issue #108, PR #110): move into it
            int fi = View().items[i].folder;
            if (fi >= 0 && fi < (int)g_folders.size()) {
                std::wstring from;
                int n = 0;
                for (auto& f : files) {
                    // issue #100: a special folder or disk root is not moved (not even by mistake)
                    if (shell::PastaProtegida(f)) { Log(L"dock: '%ls' é uma pasta do sistema: não é movida", f.c_str()); continue; }
                    from += f; from += L'\0'; n++;
                }
                from += L'\0';
                std::wstring to = g_folders[fi] + L'\0' + L'\0';
                if (n) { SHFILEOPSTRUCTW op{ View().icons, FO_MOVE, from.c_str(), to.c_str(), FOF_ALLOWUNDO }; SHFileOperationW(&op); }  // with undo, like the Trash
            }
        } else if (!files.empty() && View().items[i].kind == I_TRASH) {
            // issue #100: special folders (Downloads, Documents, Desktop...) and disk roots never go to the Trash via
            // here; the rest goes and is logged in shell.log
            std::wstring from;
            int n = 0;
            for (auto& f : files) {
                if (shell::PastaProtegida(f)) { Log(L"dock: '%ls' é uma pasta do sistema: não vai para a Lixeira", f.c_str()); continue; }
                Log(L"dock: para a Lixeira (soltado na Lixeira do Dock): %ls", f.c_str());
                from += f; from += L'\0'; n++;
            }
            from += L'\0';
            if (n) { SHFILEOPSTRUCTW op{ View().icons, FO_DELETE, from.c_str(), nullptr, FOF_ALLOWUNDO }; SHFileOperationW(&op); }
            BuildItems();
        } else if (!files.empty() && View().items[i].kind == I_APP) {
            std::wstring args;
            for (auto& f : files) args += L"\"" + f + L"\" ";
            apps::Launch(apps::list[View().items[i].app], args);
        }
        Paint();
        return S_OK;
    }
};

bool CreateView(HINSTANCE hi);
void SyncDisplays();
LRESULT CALLBACK IconsProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NCCREATE)
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)l)->lpCreateParams);
    auto* dock = (DockView*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (!dock || !dock->icons) return DefWindowProcW(h, m, w, l);
    UseDock scope(*dock);
    float sc = Sc();
    // test (click the icon without moving the PC mouse): wParam = a window; returns the middle of its app icon in
    // this window's coordinates (MAKELONG), or -1. The tester posts WM_LBUTTONDOWN/UP there.
    static UINT testeIcone = RegisterWindowMessageW(L"ShellDockTesteIcone");
    if (m == testeIcone && testeIcone) {
        for (auto& it : View().items) {
            if (it.kind != I_APP || it.app < 0 || it.app >= (int)apps::list.size()) continue;
            for (auto& win : apps::list[it.app].wins)
                if (win.hwnd == (HWND)w) {
                    D2D1_POINT_2F p = ToWin(it.cx, View().bg.top + PAD_TOP + View().tile / 2);
                    return MAKELONG((int)std::lround(p.x * sc), (int)std::lround(p.y * sc));
                }
        }
        return -1;
    }
    switch (m) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_PAINT: { PAINTSTRUCT ps; BeginPaint(h, &ps); EndPaint(h, &ps); Paint(); return 0; }
    case WM_DPICHANGED:
        View().win = {}; View().lastBg = {};
        ui::FrameClock(h, WM_DOCKFRAME, true);
        return 0;
    case WM_SETCURSOR:
        if (View().sepHover || View().resizing) { SetCursor(LoadCursorW(nullptr, Vert() ? IDC_SIZEWE : IDC_SIZENS)); return TRUE; }  // little ↕ arrow on the divider (↔ on the sides)
        break;
    case WM_MOUSEMOVE: {
        D2D1_POINT_2F lp = ToLocal(GET_X_LPARAM(l) / sc, GET_Y_LPARAM(l) / sc);  // in the Dock's system
        float x = lp.x, y = lp.y;
        if (View().resizing) {  // dragging the divider: up enlarges, down shrinks
            POINT c; GetCursorPos(&c);
            View().tile = g_tileWant = std::clamp(View().resizeTile + (Inward(c) - View().resizeY) / sc, 16.f, 128.f);
            g_large = std::max(g_large, View().tile);
            Paint();
            return 0;
        }
        View().sepHover = HitSep(x, y);
        TRACKMOUSEEVENT t{ sizeof(t), TME_LEAVE, h, 0 };
        TrackMouseEvent(&t);
        if (View().press >= 0 && !View().dragging && (w & MK_LBUTTON)) {
            POINT c; GetCursorPos(&c);
            if (std::abs(c.x - View().pressPt.x) + std::abs(c.y - View().pressPt.y) > 6 * sc && View().items[View().press].kind == I_APP && !apps::list[View().items[View().press].app].finder) {
                View().dragging = true;
                ui::FrameClock(View().icons, WM_DOCKFRAME, true);
            }
        }
        if (View().dragging) {
            View().dragOut = y < View().bg.top - View().tile * 1.2f;
            View().mouseX = x;
            Paint();
            return 0;
        }
        // above the icons (outside magnification) is already outside the Dock: release the strip right away, otherwise it held
        // the click of someone going from the Dock to something just above it (the label vanishes, like on the Mac)
        float head = g_magnify ? g_large - View().tile : 0;
        if (y < View().bg.top - head || x < View().bg.left - View().tile || x > View().bg.right + View().tile) {
            if (View().mouseX >= 0 || View().hover >= 0) { View().mouseX = -1; View().hover = -1; if (Animating()) ui::FrameClock(View().icons, WM_DOCKFRAME, true); Paint(); }
            return 0;
        }
        bool entering = View().mouseX < 0;
        View().mouseX = View().lastMouseX = x;
        if (entering && g_magnify) RaiseLayers();
        if (Animating()) ui::FrameClock(View().icons, WM_DOCKFRAME, true);
        int hv = HitTest(x, y);
        if (hv != View().hover || g_magnify) { View().hover = hv; Paint(); }
        return 0;
    }
    case WM_MOUSELEAVE:
        if (!View().dragging) { View().mouseX = -1; View().hover = -1; if (Animating()) ui::FrameClock(View().icons, WM_DOCKFRAME, true); Paint(); }
        return 0;
    case WM_LBUTTONDOWN: {
        D2D1_POINT_2F lp = ToLocal(GET_X_LPARAM(l) / sc, GET_Y_LPARAM(l) / sc);
        if (HitSep(lp.x, lp.y)) {
            POINT c; GetCursorPos(&c);
            View().resizing = true; View().resizeY = Inward(c); View().resizeTile = View().tile;
            SetCapture(h);
            return 0;
        }
        View().press = HitTest(lp.x, lp.y);
        GetCursorPos(&View().pressPt);
        SetCapture(h);
        Paint();
        return 0;
    }
    case WM_LBUTTONUP: {
        if (View().resizing) {
            View().resizing = false;
            ReleaseCapture();
            shell::SetSetting(L"tamanho", std::to_wstring((int)std::lround(View().tile)));
            shell::ApplyWorkArea();
            Paint();
            return 0;
        }
        ReleaseCapture();
        int p = View().press;
        View().press = -1;
        if (View().dragging) {
            View().dragging = false;
            if (p >= 0 && View().items[p].kind == I_APP) {
                App& a = apps::list[View().items[p].app];
                if (View().dragOut) {  // the Mac's "poof"
                    if (a.pinned) {
                        POINT c; GetCursorPos(&c);
                        D2D1_POINT_2F q = ScreenToLocal(c);
                        View().poof = { q.x, q.y, anim::Now() };
                        apps::SetPinned(a, false); shell::Sound(L"poof_item_off_dock");
                        ui::FrameClock(View().icons, WM_DOCKFRAME, true);
                    }
                }
                else if (a.pinned && View().dragTo >= 0 && View().dragTo != View().items[p].app)  // the gap opened live in the Dock
                    apps::Move(View().items[p].app, std::clamp(View().dragTo, 1, (int)apps::list.size() - 1));
                else if (!a.pinned && View().dragTo >= 0) {  // open/recent app dropped among the pinned ones: it gets pinned there
                    std::wstring id = a.id;
                    int to = View().dragTo;
                    apps::SetPinned(a, true);  // goes to the end of the pinned ones
                    int idx = -1;
                    for (int k = 0; k < (int)apps::list.size(); k++) if (apps::list[k].id == id) { idx = k; break; }
                    if (idx > 0 && to != idx) apps::Move(idx, std::clamp(to, 1, idx));
                    Log(L"dock: %ls fixado no Dock pelo arraste (lugar %d)", id.c_str(), to);
                }
            }
            View().dragOut = false;
            BuildItems();
            Paint();
            return 0;
        }
        D2D1_POINT_2F lp = ToLocal(GET_X_LPARAM(l) / sc, GET_Y_LPARAM(l) / sc);
        int i = HitTest(lp.x, lp.y);
        Paint();
        if (i >= 0 && i == p) LeftClick(i);
        return 0;
    }
    case WM_MBUTTONUP: {  // middle button: a new window of the app (like on the Windows taskbar)
        D2D1_POINT_2F lp = ToLocal(GET_X_LPARAM(l) / sc, GET_Y_LPARAM(l) / sc);
        int i = HitTest(lp.x, lp.y);
        if (i < 0) return 0;
        auto& it = View().items[i];
        if (it.kind == I_APP) {
            App& a = apps::list[it.app];
            std::wstring exe = a.exe.substr(a.exe.find_last_of(L'\\') + 1);
            bool chromium = false;
            for (auto n : { L"chrome.exe", L"msedge.exe", L"brave.exe", L"vivaldi.exe", L"opera.exe", L"thorium.exe" }) if (!_wcsicmp(exe.c_str(), n)) chromium = true;
            if (a.finder) OpenFinder(L"");
            else apps::Launch(a, chromium ? L"--new-window" : L"");
            Log(L"dock: nova janela de %ls (botão do meio)", a.name.c_str());
            ui::FrameClock(View().icons, WM_DOCKFRAME, true);  // skips while it opens
        } else if (it.kind == I_TRASH) OpenFinder(L"shell:RecycleBinFolder");
        else if (it.kind == I_DOWNLOADS) OpenFinder(L"shell:Downloads");
        Paint();
        return 0;
    }
    case WM_RBUTTONUP: {
        D2D1_POINT_2F lp = ToLocal(GET_X_LPARAM(l) / sc, GET_Y_LPARAM(l) / sc);
        int i = HitTest(lp.x, lp.y);
        View().hover = -1;
        if (i >= 0) ContextMenu(i);
        else if (lp.y >= View().bg.top) BackgroundMenu();
        Paint();
        return 0;
    }
    case WM_DOCKSTACK: Paint(); return 0;
    case WM_TIMER:
        if (w == TIMER_DISPLAYS) { SyncDisplays(); return 0; }
        if (w == TIMER_HIDECHECK) {
            if (!g_autohide) { KillTimer(h, TIMER_HIDECHECK); return 0; }
            if (WantHidden() != View().hidden) { KillTimer(h, TIMER_HIDECHECK); ui::FrameClock(View().icons, WM_DOCKFRAME, true); }
            return 0;
        }
        break;  // the Downloads stack images have arrived
    case WM_DOCKFRAME: {
            double now = anim::Now();
            float dt = View().lastFrame ? (float)std::clamp((now - View().lastFrame) / 1000.0, 0.0, 0.05) : 0.016f;
            View().lastFrame = now;
            // magnification: reaches the target in ~0.15 s (exponential over time, the same at 60 or 144 Hz)
            float magTarget = View().mouseX >= 0 && !View().dragging ? 1.f : 0.f;
            View().magAmt += (magTarget - View().magAmt) * (1 - std::exp(-dt / 0.05f));
            if (std::fabs(magTarget - View().magAmt) < 0.002f) View().magAmt = magTarget;
            if (g_autohide) {  // appears with the mouse on the bottom edge
                View().hidden = WantHidden();
                View().reveal = std::clamp(View().reveal + (View().hidden ? -dt : dt) / 0.32f, 0.f, 1.f);  // 0.32 s, with the Mac curve
            } else View().reveal = 1;
            for (auto& it : View().items) if (it.kind == I_MINWIN && it.leaving && SlotFactor(it) <= 0.001f) { BuildViewItems(); break; }  // the slot closed: it leaves the list
            bool anim = Animating();
            Paint();
            if (!anim && !g_autohide) ui::FrameClock(View().icons, WM_DOCKFRAME, false);
            // hiding at rest (all hidden or all shown): no frame on every screen refresh, just a
            // glance every 100 ms at the mouse and the windows (before, the Dock redrew nonstop, heavy on weak GPUs)
            else if (!anim && g_autohide && View().reveal == (View().hidden ? 0.f : 1.f)) {
                ui::FrameClock(View().icons, WM_DOCKFRAME, false);
                SetTimer(View().icons, TIMER_HIDECHECK, 100, nullptr);
            }
        }
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

LRESULT CALLBACK BackProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (m == WM_PAINT) { PAINTSTRUCT ps; BeginPaint(h, &ps); EndPaint(h, &ps); return 0; }
    return DefWindowProcW(h, m, w, l);
}

}  // namespace

HWND dock::Hwnd() { return g_primaryDock.icons; }
HWND dock::Fundo() { return g_primaryDock.back; }
// the Dock glass on screen (what the last drawing stored in "WacOSDockVidro"); false = Dock off-screen/hidden
bool dock::Vidro(RECT* out) {
    if (!View().icons || !IsWindowVisible(View().icons) || sizeof(ULONG_PTR) < 8) return false;
    ULONG_PTR pk = (ULONG_PTR)GetPropW(View().icons, L"WacOSDockVidro");
    RECT wr;
    if (!pk || !GetWindowRect(View().icons, &wr)) return false;
    *out = { wr.left + (LONG)(pk & 0xFFFF), wr.top + (LONG)((pk >> 16) & 0xFFFF), wr.left + (LONG)((pk >> 16 >> 16) & 0xFFFF), wr.top + (LONG)((pk >> 16 >> 16 >> 16) & 0xFFFF) };
    MONITORINFO mi{ sizeof(mi) };
    RECT x;
    return GetMonitorInfoW(MonitorFromRect(out, MONITOR_DEFAULTTONEAREST), &mi) && IntersectRect(&x, out, &mi.rcMonitor) && EqualRect(&x, out);
}
HMONITOR dock::MonitorHandle() { UseDock scope(g_primaryDock); return DockMon(); }

int dock::Posicao() { return Pos(); }

int dock::ReservedHeight() {  // the Dock's thickness at its edge (bottom, left or right: dock::Posicao)
    if (!View().icons || g_autohide || g_desligado) return 0;
    // + the gap (dock_folga): on the Mac a maximized window touches the Dock. The fixed 4 pt gap (issue #8) left the
    // Dock "detached" from the window (21/11/2026); now it's optional, 0 by default. In screen scale; with the Dock hidden
    // (automatic or smart) there is neither reservation nor gap
    return (int)std::lround((View().tile + PAD_TOP + PAD_BOTTOM + MARGIN + g_folgaPt) * Sc());
}

static void ReadSettings() {
    View().tile = (float)_wtof(shell::Setting(L"tamanho", L"48").c_str());
    g_large = (float)_wtof(shell::Setting(L"ampliacao_tamanho", L"128").c_str());
    g_magnify = shell::Setting(L"ampliacao", L"0") == L"1";
    std::wstring oc = shell::Setting(L"ocultar", L"0");  // 0, 1 (always) or smart
    g_autohide = oc == L"1" || oc == L"inteligente";
    g_desligado = oc == L"desligado";
    g_smart = oc == L"inteligente";
    View().tile = g_tileWant = std::clamp(View().tile, 16.f, 128.f);
    g_large = std::clamp(g_large, View().tile, 256.f);
    // customization (empty = the Mac default)
    auto num = [](const wchar_t* k, float def) { std::wstring v = shell::Setting(k, L""); return v.empty() ? def : (float)_wtof(v.c_str()); };
    g_espaco = std::clamp(num(L"dock_espaco", 0), 0.f, 48.f);
    g_folgaPt = std::clamp(num(L"dock_folga", 0), 0.f, 24.f);
    g_margemPt = num(L"dock_margem", -1); if (g_margemPt >= 0) g_margemPt = std::min(g_margemPt, 80.f);
    g_raioPct = num(L"dock_raio", -1); if (g_raioPct >= 0) g_raioPct = std::min(g_raioPct / 100.f, 1.f);
    g_vidroOpac = num(L"dock_opacidade", -1); if (g_vidroOpac >= 0) g_vidroOpac = std::min(g_vidroOpac / 100.f, 1.f);
    std::wstring cor = shell::Setting(L"dock_cor", L"auto");
    g_vidroCor = cor == L"clara" ? 1 : cor == L"escura" ? 2 : cor == L"destaque" ? 3 : 0;
    g_mostraSep = shell::Setting(L"dock_separador", L"1") != L"0";
    g_separaAbertos = shell::Setting(L"dock_separar_abertos", L"1") != L"0";
    g_mostraLaunchpad = shell::Setting(L"dock_launchpad", L"1") != L"0";
    g_mostraFinder = shell::Setting(L"dock_finder", L"1") != L"0";
    g_indicador = shell::Setting(L"dock_indicador", L"ponto") == L"traco" ? 1 : 0;
    g_minNoIcone = shell::Setting(L"dock_minimizar_no_icone", L"0") == L"1";
    g_rotulos = shell::Setting(L"dock_rotulos", L"1") != L"0";
    std::wstring pos = shell::Setting(L"dock_posicao", L"baixo");
    g_pos = pos == L"esquerda" ? 1 : pos == L"direita" ? 2 : 0;
    g_customIcon.clear();  // the custom icon folder may have changed
    LoadFolders();  // dock-pastas.txt may have changed (issue #108)
    FitTile();
}

void dock::BadgesChanged() {
    bool any = false;
    for (auto& a : apps::list) {  // the number went up: the icon bounces (that's how the Mac notifies)
        int n = BadgeCount(a);
        auto f = g_lastBadge.find(a.id);
        if (f != g_lastBadge.end() && n > f->second && shell::Setting(L"pulo_notificacao", L"1") == L"1") { g_nudge[a.id] = GetTickCount(); any = true; }
        g_lastBadge[a.id] = n;
    }
    ForEachDock([&] {
        if (!View().icons) return;
        if (any) ui::FrameClock(View().icons, WM_DOCKFRAME, true);
        Paint();
    });
}

void dock::IconsChanged(bool repaint) {
    g_customIcon.clear();
    ForEachDock([&] {
        for (auto& [key, bitmap] : View().bmps) if (bitmap) bitmap->Release();
        View().bmps.clear();
        if (repaint && View().icons) Paint();
    });
}

void dock::ReloadSettings() {
    SyncDisplays();
    bool hide = g_autohide, smart = g_smart, desligado = g_desligado;
    int pos = g_pos, reserva = dock::ReservedHeight();
    ReadSettings();
    if (!View().icons) return;
    if (pos != g_pos) {  // changed sides: the work area reserves the new edge (and maximized windows adjust)
        Log(L"Dock: posição %ls", g_pos == 1 ? L"esquerda" : g_pos == 2 ? L"direita" : L"embaixo");
        ForEachDock([] { View().mouseX = View().lastMouseX = -1; View().hover = -1; View().magAmt = 0; });
        // an ongoing drag (icon or divider) is canceled: the reference was from the old side (20/11/2026, the
        // divider dragged during the switch took the size to 128, then to 16, and saved some random value)
        if (View().resizing || View().dragging || View().press >= 0) { View().resizing = View().dragging = View().dragOut = false; View().press = -1; ReleaseCapture(); }
        for (auto& it : View().items) it.cx = 0;
    }
    if (hide != g_autohide || smart != g_smart || desligado != g_desligado) ForEachDock([] {
        View().hidden = false; View().covered = false; View().coverAt = 0;
        ui::FrameClock(View().icons, WM_DOCKFRAME, true);
    });
    View().win = {}; View().lastBg = {};
    IconsChanged(false);
    BuildItems();  // the Downloads folder, the divider or the Launchpad may have entered or left
    ForEachDock([] { View().win = {}; View().lastBg = {}; Paint(); });
    if (pos != g_pos || reserva != dock::ReservedHeight()) shell::ApplyWorkArea();  // side, size, margin or gap
}

namespace {

void DestroyView(DockView& view) {
    UseDock scope(view);
    if (view.icons) {
        KillTimer(view.icons, TIMER_HIDECHECK);
        ui::FrameClock(view.icons, WM_DOCKFRAME, false);
        RevokeDragDrop(view.icons);
    }
    if (view.drop) { view.drop->Release(); view.drop = nullptr; }
    for (auto& [w, thumbnail] : view.thumbs) if (thumbnail) DwmUnregisterThumbnail(thumbnail);
    for (auto& [key, bitmap] : view.bmps) if (bitmap) bitmap->Release();
    ui::Free(view.sb);
    ui::GpuFree(view.gi);
    if (view.glass) backdrop::Detach(view.back);
    for (HWND w : { view.thumbWnd, view.back, view.icons }) {
        if (!w) continue;
        auto& own = apps::ours;
        own.erase(std::remove(own.begin(), own.end(), w), own.end());
        DestroyWindow(w);
    }
}

bool CreateView(HINSTANCE hi) {
    View().icons = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP, L"ShellDock", L"Dock", WS_POPUP,
                              0, 0, 10, 10, nullptr, nullptr, hi, &View());
    // Background: Composition glass (smooth curve of any radius); if it fails, the old acrylic.
    View().back = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP, L"ShellDockFundo", L"", WS_POPUP,
                             0, 0, 10, 10, nullptr, nullptr, hi, nullptr);
    View().glass = View().back && backdrop::Attach(View().back);
    if (!View().glass) {
        if (View().back) DestroyWindow(View().back);
        View().back = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"ShellDockFundo", L"", WS_POPUP,
                                 0, 0, 10, 10, nullptr, nullptr, hi, nullptr);
    }
    View().thumbWnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP, L"ShellDockMinimizadas", L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, hi, nullptr);
    if (!View().icons || !View().back) return false;
    for (HWND w : { View().icons, View().back, View().thumbWnd }) if (w) apps::ours.push_back(w);
    View().gi.hwnd = View().icons; View().sb.hwnd = View().back;
    DWORD corner = View().glass ? 1 : 2;  // with Composition the clipping does the rounding; without it, the DWM (radius 8)
    DwmSetWindowAttribute(View().back, 33, &corner, sizeof(corner));
    COLORREF noBorder = 0xFFFFFFFE;  // DWMWA_COLOR_NONE: no border that the DWM puts on rounded windows
    DwmSetWindowAttribute(View().back, 34 /*DWMWA_BORDER_COLOR*/, &noBorder, sizeof(noBorder));
    if (!View().glass) ui::Acrylic(View().back, ui::Dark() ? ACR_DARK : ACR_LIGHT);
    View().drop = new DockDrop(View());
    RegisterDragDrop(View().icons, View().drop);
    BuildViewItems();
    RECT strip = Strip();
    SetWindowPos(View().icons, nullptr, strip.left, strip.top, strip.right - strip.left, strip.bottom - strip.top,
                 SWP_NOACTIVATE | SWP_NOZORDER);
    Paint();
    if (g_autohide) ui::FrameClock(View().icons, WM_DOCKFRAME, true);
    return true;
}

void SyncDisplays() {
    if (!g_primaryDock.icons || ctxmenu::IsOpen()) return;
    // PR #355: the Dock on all monitors is the user's choice (Settings > Desktop & Dock > Dock Monitor); the default
    // remains the Dock only on the main screen, as before
    std::wstring selected = shell::Setting(L"dock_monitor", L"");
    g_allMonitors = selected == L"todos";
    std::vector<HMONITOR> monitors;
    if (g_allMonitors)
        EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR hm, HDC, LPRECT, LPARAM p) -> BOOL {
            auto& out = *(std::vector<HMONITOR>*)p;
            MONITORINFO mi{ sizeof(mi) };
            if (GetMonitorInfoW(hm, &mi) && !(mi.dwFlags & MONITORINFOF_PRIMARY)) out.push_back(hm);
            return TRUE;
        }, (LPARAM)&monitors);
    for (auto it = g_docks.begin(); it != g_docks.end();) {
        if (std::find(monitors.begin(), monitors.end(), it->first) != monitors.end() ||
            it->second->users || it->second->icons == GetCapture() || it->second->dropHit >= 0) { ++it; continue; }
        DestroyView(*it->second);
        it = g_docks.erase(it);
    }
    for (auto hm : monitors) {
        if (g_docks.count(hm)) continue;
        auto view = std::make_unique<DockView>();
        view->monitor = hm;
        UseDock scope(*view);
        if (CreateView(shell::inst)) g_docks.emplace(hm, std::move(view));
        else DestroyView(*view);
    }
}

}  // namespace

bool dock::Create(HINSTANCE hi) {
    ReadSettings();
    g_shellStart = NowFt();
    g_fgHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, FgEvent, 0, 0, WINEVENT_OUTOFCONTEXT);

    WNDCLASSW bc{}; bc.lpfnWndProc = BackProc; bc.hInstance = hi; bc.lpszClassName = L"ShellDockFundo";
    RegisterClassW(&bc);
    WNDCLASSW ic{}; ic.lpfnWndProc = IconsProc; ic.hInstance = hi; ic.lpszClassName = L"ShellDock";
    ic.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&ic);
    WNDCLASSW oc{}; oc.lpfnWndProc = DefWindowProcW; oc.hInstance = hi; oc.lpszClassName = L"ShellDockDono";
    RegisterClassW(&oc);

    g_owner = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_LAYERED, oc.lpszClassName, L"", WS_POPUP, -32000, -32000, 1, 1, nullptr, nullptr, hi, nullptr);
    WNDCLASSW tc{}; tc.lpfnWndProc = [](HWND h, UINT m, WPARAM w, LPARAM l) -> LRESULT {
        if (m == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
        if (m == WM_NCHITTEST) return HTTRANSPARENT;  // the click goes to the icons window, on top
        return DefWindowProcW(h, m, w, l);
    };
    tc.hInstance = hi; tc.lpszClassName = L"ShellDockMinimizadas";
    RegisterClassW(&tc);
    SetLayeredWindowAttributes(g_owner, 0, 0, LWA_ALPHA);
    if (g_owner) apps::ours.push_back(g_owner);
    g_tfLabel = ui::Format(13, DWRITE_FONT_WEIGHT_NORMAL, false, DWRITE_TEXT_ALIGNMENT_CENTER);
    if (!CreateView(hi)) return false;
    SyncDisplays();
    SetTimer(g_primaryDock.icons, TIMER_DISPLAYS, 500, nullptr);
    return true;
}

DockView& DockForWindow(HWND h) {
    if (h) {
        auto it = g_docks.find(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST));
        if (it != g_docks.end()) return *it->second;
    }
    return g_primaryDock;
}

RECT dock::MinimizeTarget(HWND h) {
    UseDock scope(DockForWindow(h));
    if (g_minNoIcone && h) {  // "on the application icon": the genie goes to the icon of the app that owns the window
        if (App* a = apps::OfWindow(h))
            for (auto& it : View().items) if (it.kind == I_APP && it.app >= 0 && it.app < (int)apps::list.size() && &apps::list[it.app] == a) return IconSlotRect(it);
    }
    for (auto& it : View().items) if (it.kind == I_TRASH) {
        // the slot just before the Trash (on the sides, the same square rotated with the Dock)
        float cx = it.cx - SLOT / 2, s = View().tile, top = View().bg.top + PAD_TOP;
        return ToScreenRect({ cx - s / 2, top, cx + s / 2, top + s });
    }
    return { 0, 0, 0, 0 };
}

RECT dock::AppIconTarget(HWND h) {
    UseDock scope(DockForWindow(h));
    if (App* a = h ? apps::OfWindow(h) : nullptr)
        for (auto& it : View().items) if (it.kind == I_APP && it.app >= 0 && it.app < (int)apps::list.size() && &apps::list[it.app] == a) return IconSlotRect(it);
    return { 0, 0, 0, 0 };
}

void dock::Update() {
    BuildItems();
    ForEachDock([] {
        View().lastFrame = 0;
        if (View().icons && Animating()) ui::FrameClock(View().icons, WM_DOCKFRAME, true);
        Paint();
    });
}

void dock::SetFullscreen(bool on, HMONITOR monitor) {
    ForEachDock([&] {
        bool hide = on && (!monitor || DockMon() == monitor);
        if (!View().icons || hide == View().fullscreen) return;
        View().fullscreen = hide;
        if (hide) {
            for (HWND w : { View().icons, View().back, View().thumbWnd }) if (w) ShowWindow(w, SW_HIDE);
            return;
        }
        View().win = {};
        View().lastBg = {};
        Paint();
    });
}

bool dock::OnMonitor(HMONITOR monitor) {
    return (g_allMonitors && g_docks.count(monitor)) || monitor == MonitorHandle();
}

int dock::ReservedOn(HMONITOR monitor) {
    if (auto it = g_docks.find(monitor); it != g_docks.end()) {
        UseDock scope(*it->second);
        return ReservedHeight();
    }
    if (monitor != MonitorHandle()) return 0;
    UseDock scope(g_primaryDock);
    return ReservedHeight();
}

void dock::StopSecondary() {
    if (g_primaryDock.icons) KillTimer(g_primaryDock.icons, TIMER_DISPLAYS);
    for (auto& [monitor, view] : g_docks) DestroyView(*view);
    g_docks.clear();
}

void dock::ApplyTheme() {
    ForEachDock([] {
        if (!View().icons) return;
        if (!View().glass) ui::Acrylic(View().back, ui::Dark() ? ACR_DARK : ACR_LIGHT);
        View().lastBg = {};  // repaints the background tint
        Paint();
    });
}

// Leopard: opens the Applications folder (the Launchpad item, on the right) as a Grid Stack, coming out of its icon
void dock::OpenAppsStack() {
    for (auto& it : View().items) {
        if (it.kind != I_LAUNCHPAD) continue;
        POINT a = ToScreen(it.cx, View().bg.top - 4);
        pilhas::ShowApps(a);
        return;
    }
}

void dock::OpenDownloadsStack() {
    for (auto& it : View().items) {
        if (it.kind != I_DOWNLOADS) continue;
        POINT a = ToScreen(it.cx, View().bg.top - 4);
        pilhas::Show(a);
        return;
    }
}

void dock::Raise() {
    ForEachDock([] {      // above our full-screen windows (Launchpad)
        if (!View().icons) return;
        if (g_magnify && View().mouseX >= 0) { RaiseLayers(); return; }
        auto alheias = shell::AlheiasNoTopo();
        RaiseLayers();
        shell::DevolveAlheias(alheias);
    });
}
