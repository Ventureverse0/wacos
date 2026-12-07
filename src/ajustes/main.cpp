// Ajustes do Sistema: janela, barra lateral, barra de ferramentas, grupos e controles no visual do
// macOS Sequoia. Measurements come from Sequoia Adjustments screenshots (715 pt wide window).
#include "ajustes.h"
#include "../comum/fonte_cjk.h" // the reservation for Korean, Japanese and Chinese
#include "../menu/context_menu.h"
#include "../comum/simbolos.h"
#include "../comum/vidro.h"
#include "../comum/interruptor.h"
#include <dwmapi.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wincodec.h>
#include <set>
#include <thread>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <cstdarg>
#include "../comum/ampliacao.h"  // green button with shell zoom animation
#include "../comum/semaforo.h"
#include "../comum/ajustes_arquivo.h"
#include "../comum/leopard.h"  // Mac OS X Leopard theme: edge-to-edge metal bar

// Releases the SetForegroundWindow (the last entry was ours). Alt with a non-function key (vkE8) in the middle: Alt alone,
// ao soltar, ligava a barra de menus do app da frente (Firefox, issue #8).
static void LiberaFrente() {
    keybd_event(VK_MENU, 0, 0, 0); keybd_event(0xE8, 0, 0, 0); keybd_event(0xE8, 0, KEYEVENTF_KEYUP, 0); keybd_event(VK_MENU, 0, KEYEVENTF_KEYUP, 0);
}

// a folha com campo de texto (mais abaixo, fora do namespace)
void AskText(const std::wstring& title, const std::wstring& message, const std::wstring& okLabel, bool password,
             std::function<void(const std::wstring&)> ok, const std::wstring& prefill);

namespace {

// ----Measurements (pt), taken from reference
// SIDE_W, SIDE_ROW and ROW_H change with the theme (ApplyWindowTheme). Tahoe: macOS26-Theme-Reference guide, section 43
// (macOS 26 System Settings measured with Accessibility): 801 × 625 window, 239 sidebar with 8
// indentation, lines of 32, content with margin of 20 (groups of 514) and lines of 42 within groups
float SIDE_W = 215;
float TOOL_H = 52;  // Leopard: 56 (a barra "unified" do 10.5, ApplyWindowTheme)
float SIDE_ROW = 28;
const float SIDE_GAP = 12;
// SEARCH_Y and ACCOUNT_Y change in the Golden Gate (ApplyWindowTheme): search with the center at 75 and the count 6 below (capture)
float SEARCH_Y = 52, ACCOUNT_Y = 90;
const float SEARCH_H = 28, ACCOUNT_H = 50;
const float PAD = 20, GROUP_R = 8, GROUP_GAP = 11;
float ROW_H = 38;
const UINT WM_APP_REBUILD = WM_APP + 1, WM_APP_BITMAP = WM_APP + 2, WM_APP_NA_INTERFACE = WM_APP + 3;
const UINT_PTR T_REFRESH = 1, T_ANIM = 2, T_CARET = 3, T_FRENTE = 4, T_BARRA = 5;  // T_FRONT: comes forward after appearing
// Mac scroll indicator (issue #29: "scroll bar doesn't always appear"; there was none): appears when scrolling
// and add 0.9 s after the last roll
DWORD g_barraAte = 0;
float MaxScroll();
// issue #61 (without the mouse wheel there was no way to scroll): like on Mac, the indicator also appears with the pointer on the edge
// right of the content, it becomes wider and can be dragged; clicking on the rail skips a screen. PgUp/PgDn/Home/End/Space scroll.
bool g_barraHover = false;
float g_barraPega = -1;  // dragging: distance from click to top of indicator (DIP); < 0 no drag
void BarraGeo(float maxS, float& top, float& h, float& by, float& bh);
void LigaRelogio(HWND h);

HWND g_hwnd;
HINSTANCE g_inst;
FILE* g_log;
float g_dpi = 96, g_scale = 1;
bool g_dark, g_winActive = true, g_hoverLights;
bool g_tahoe;  // macOS Tahoe theme (liquid_glass=1): large corner window, floating sidebar, capsules
// macOS 27 Golden Gate (golden_gate=1 junto com o Tahoe), medido nas capturas do 512 Pixels (Ajustes do Sistema, 2x):
// 231 pt sidebar that goes to the edge (full color 236,235,236; no floating panel), 32 pt lines with
// selection in pure highlight color, 10 pt indentation and radius 8; white content with boxes (247) ~20 pt from the edges
bool Golden() { return g_tahoe && tahoe::Golden(); }
bool g_leoAll = true;  // Leopard: "Show All" (the panel grid); an open panel puts false
// Mac OS X Leopard (leopard=1 without Liquid Glass): Aqua controls from 10.5 (blue gel check boxes and pop-ups
// pill buttons), the gray 232 background of the windows, and the blue gradient selection in the sidebar
bool Leo() { return !g_tahoe && tahoe::Leopard(); }
// vertical gradient with corners (rad) — used by Aqua controls
void LeoFill(ID2D1DeviceContext* dc, D2D1_RECT_F r, float rad, std::initializer_list<D2D1_GRADIENT_STOP> st) {
    ID2D1GradientStopCollection* gs = nullptr; ID2D1LinearGradientBrush* lb = nullptr;
    if (SUCCEEDED(dc->CreateGradientStopCollection(st.begin(), (UINT32)st.size(), &gs)) &&
        SUCCEEDED(dc->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({ 0, r.top }, { 0, r.bottom }), gs, &lb)))
        dc->FillRoundedRectangle(D2D1::RoundedRect(r, rad, rad), lb);
    if (lb) lb->Release();
    if (gs) gs->Release();
}
// Aqua gel: clear at the top, the break of shine in the middle and the light at the bottom (blue) or pearly white (common pill)
void LeoGel(ID2D1DeviceContext* dc, D2D1_RECT_F r, float rad, bool blue) {
    if (blue) LeoFill(dc, r, rad, { { 0, D2D1::ColorF(0.66f, 0.80f, 0.98f, 1) }, { 0.5f, D2D1::ColorF(0.38f, 0.60f, 0.93f, 1) },
                                    { 0.5f, D2D1::ColorF(0.24f, 0.47f, 0.87f, 1) }, { 1, D2D1::ColorF(0.58f, 0.82f, 1.0f, 1) } });
    else LeoFill(dc, r, rad, { { 0, D2D1::ColorF(1, 1, 1, 1) }, { 0.5f, D2D1::ColorF(0.95f, 0.95f, 0.95f, 1) },
                               { 0.5f, D2D1::ColorF(0.88f, 0.88f, 0.88f, 1) }, { 1, D2D1::ColorF(0.98f, 0.98f, 0.98f, 1) } });
}
float GroupR() { return g_tahoe ? 11.f : GROUP_R; }  // rounder boxes on Tahoe (guide: group_radius 11)
// Tahoe: "transparent" icon style (Appearance > Icon Style): symbols in the color of the text, without the
// colored square; in the sidebar, just the symbol (as in the macOS 26 Settings screenshots)
bool ClearIcons() { return g_tahoe && aj::Setting(L"estilo_icones", L"padrao") == L"transparente"; }
bool g_tileBare;  // desenhando a barra lateral: no estilo transparente, sem fundo nenhum
float PanelR() { return std::max(10.f, tahoe::Radius(g_hwnd) - 7); }
D2D1_RECT_F PanelRect(float H) { return D2D1::RectF(7, 7, SIDE_W - 1, std::floor(H - 7)); }  // borders on pixel grid
void SetGlassTint() {
    if (!g_tahoe || Golden()) return;
    tahoe::SetTint(g_hwnd, g_dark ? D2D1::ColorF(0.05f, 0.07f, 0.055f, 0.14f)
                                  : D2D1::ColorF(0.97f, 0.99f, 0.96f, 0.18f));
}

IDWriteTextFormat *g_tfSmallBoldCenter, *g_tfBody, *g_tfSmall, *g_tfBold, *g_tfTitle, *g_tfGlyph, *g_tfGlyphSmall, *g_tfSide, *g_tfCenter, *g_tfSmallCenter,
    *g_tfName, *g_tfTileText;
ID2D1StrokeStyle* g_round;

// ----Navigation
struct Entry {
    int side = 0;
    std::vector<std::pair<std::wstring, aj::Builder>> stack;  // open subpages of the sidebar page
};
std::vector<Entry> g_hist;
int g_histAt = -1;
aj::Page g_page;
float g_scroll = 0, g_scrollTarget = 0, g_contentH = 0;
float g_sideScroll = 0, g_sideH = 0;

// ----Search
TextField g_search;
bool g_searchFocus = false;
DWORD g_caretAt = 0;

// ----Leaf (request for Wi-Fi password and similar)
struct Sheet {
    bool open = false;
    std::wstring title, message, okLabel;
    bool password = true;
    TextField field;
    std::function<void(const std::wstring&)> ok;
} g_sheet;

// ----Interaction
enum HitKind { H_NONE, H_LIGHT, H_BACK, H_FWD, H_SEARCH, H_SIDE, H_ACCOUNT, H_ROW, H_TOGGLE, H_POPUP, H_SLIDER, H_LINK, H_BUTTON, H_CUSTOM,
               H_SHEET_OK, H_SHEET_CANCEL, H_SHEET_FIELD };
struct Hit {
    HitKind kind;
    D2D1_RECT_F r;
    int a = -1, b = -1;  // side: index; line: group, line
};
std::vector<Hit> g_hits;
int g_hoverSide = -1;
struct { int g = -1, r = -1; D2D1_RECT_F track{}; } g_drag;  // slider being dragged
std::map<std::wstring, std::pair<DWORD, bool>> g_toggleAnim;  // key -> (start, new state)

std::vector<int> g_sideVisible;  // SidebarItems() indexes shown (with search)

// ---- Imagens (miniaturas de fundo de tela, foto da conta)
std::mutex g_bmpMx;
std::map<std::wstring, ID2D1Bitmap*> g_bmps;
std::set<std::wstring> g_bmpPending;
struct BmpResult { std::wstring key; UINT w, h; std::vector<BYTE> px; };

std::wstring g_settingsPath;
std::map<std::wstring, std::wstring> g_settings;

void Invalidate() { if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE); }
double Qpf() { static LARGE_INTEGER f{}; if (!f.QuadPart) QueryPerformanceFrequency(&f); return (double)f.QuadPart; }
// scroll measurement (log "scroll: ..."): frames, time and how much it costs to draw a frame
struct Rolagem { bool on = false; int n = 0; double soma = 0, pior = 0, parte[6]{}; LARGE_INTEGER ini{}, ult{}; } g_rol;
// frame parts (scroll diagnostics, issue #29): 0 content, 1 blurred scene, 2 sidebar and rest, 3 EndDraw, 4 Present
static LARGE_INTEGER g_marca;
static void Marca(int k) { LARGE_INTEGER t; QueryPerformanceCounter(&t); if (g_rol.on && k >= 0) g_rol.parte[k] += (t.QuadPart - g_marca.QuadPart) * 1000.0 / Qpf(); g_marca = t; }
D2D1_POINT_2F ToDip(int x, int y) { return { x / g_scale, y / g_scale }; }
// The scrolling drawn on the entire pixel of the screen. With the step of each frame of the monitor (build-30), the displacement fell
// in different pixel fractions each frame and the text and Appearance thumbnails flickered (issue #8, 11/22/2026).
float RoloPx() { return std::round(g_scroll * g_scale) / g_scale; }
bool In(const D2D1_RECT_F& r, D2D1_POINT_2F p) { return p.x >= r.left && p.x < r.right && p.y >= r.top && p.y < r.bottom; }
D2D1_SIZE_F ClientDip() { RECT rc; GetClientRect(g_hwnd, &rc); return { rc.right / g_scale, rc.bottom / g_scale }; }
D2D1_COLOR_F Rgb(UINT32 c, float a = 1) { return D2D1::ColorF(((c >> 16) & 255) / 255.f, ((c >> 8) & 255) / 255.f, (c & 255) / 255.f, a); }

bool ReadDark() {
    if (tahoe::Leopard()) return false;  // Leopard: always bright (10.5 didn't have dark mode)
    std::wstring t = aj::Setting(L"tema", L"auto");
    if (t == L"claro") return false;
    if (t == L"escuro") return true;
    DWORD v = 1, cb = sizeof(v);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &v, &cb);
    return v == 0;
}

void LoadSettings() {
    // lines of any size: with fgetws(512) Launchpad's apps_order was cut and the next save saved
    // the cut list. Unable to open (file changed at that moment), what was already read: reset here
    // it made SetSetting rewrite the file only with the new key.
    std::map<std::wstring, std::wstring> novo;
    if (ajarq::Ler(g_settingsPath, novo)) g_settings.swap(novo);
}

}  // Namespace

void Log(const wchar_t* fmt, ...) {
    if (!g_log) return;
    SYSTEMTIME st; GetLocalTime(&st);
    fwprintf(g_log, L"%02d:%02d:%02d ", st.wHour, st.wMinute, st.wSecond);
    va_list a; va_start(a, fmt); vfwprintf(g_log, fmt, a); va_end(a);
    fputwc(L'\n', g_log); fflush(g_log);
}

// ================= API for pages
std::wstring aj::Setting(const wchar_t* key, const wchar_t* def) {
    auto it = g_settings.find(key);
    return it != g_settings.end() ? it->second : def;
}

// Dragging a slider: the value changes with each mouse movement, and each write causes the Shell to redo the entire glass
// (backdrop::Reload) — transparency slider "stuck" (11/20/2026). During trawling, the value is valid instantly here
// (the button and the preview go together), but the file and the Shell receive at most every 120 ms; the last one always arrives
// (timer and when releasing the button).
bool g_sliding = false;
DWORD g_lastSend = 0;
std::wstring g_pendKey;
const UINT_PTR T_SLIDE = 0x534C;
void FlushSlide() {
    if (g_hwnd) KillTimer(g_hwnd, T_SLIDE);
    if (g_pendKey.empty()) return;
    std::wstring k = g_pendKey, v = g_settings[k];
    g_pendKey.clear();
    g_lastSend = 0;
    aj::SetSetting(k.c_str(), v);
}

void aj::SetSetting(const wchar_t* key, const std::wstring& v) {
    if (g_sliding && GetTickCount() - g_lastSend < 120) {
        g_settings[key] = v;
        if (!g_pendKey.empty() && g_pendKey != key) FlushSlide();  // another pending adjustment: go first
        g_pendKey = key;
        if (g_hwnd) SetTimer(g_hwnd, T_SLIDE, 130, nullptr);
        return;
    }
    g_lastSend = GetTickCount();
    if (g_pendKey == key) { g_pendKey.clear(); if (g_hwnd) KillTimer(g_hwnd, T_SLIDE); }
    LoadSettings();  // shell also writes here: part of current file
    g_settings[key] = v;
    ajarq::Gravar(g_settingsPath, g_settings);  // atomic: Shell never reads the half-finished file
    // avisa o Shell (Dock, barra de menus) para reler os ajustes
    static UINT msg = RegisterWindowMessageW(L"ShellAjustesMudaram");
    HWND sh = FindWindowExW(HWND_MESSAGE, nullptr, L"ShellMensagens", nullptr);
    if (!sh) sh = FindWindowW(L"ShellMensagens", nullptr);
    if (!sh) sh = FindWindowW(nullptr, L"ShellMensagens");
    if (sh) {
        // the change goes with it: the Shell writes it to its adjustments.txt (this app can be in a container
        // which diverts the %APPDATA% to another copy) and reloads; no response, just the old warning
        std::wstring kv = std::wstring(key) + L"=" + v;
        COPYDATASTRUCT cd{ 0x534A5354, (DWORD)((kv.size() + 1) * sizeof(wchar_t)), (void*)kv.c_str() };
        DWORD_PTR r = 0;
        if (!SendMessageTimeoutW(sh, WM_COPYDATA, (WPARAM)g_hwnd, (LPARAM)&cd, SMTO_ABORTIFHUNG, 500, &r) || !r)
            PostMessageW(sh, msg, 0, 0);
    }
    if (wcscmp(key, L"tema") == 0 || wcscmp(key, L"destaque") == 0) { g_dark = ReadDark(); }
}

void aj::NaInterface(std::function<void()> f) {
    auto* p = new std::function<void()>(std::move(f));
    if (!g_hwnd || !PostMessageW(g_hwnd, WM_APP_NA_INTERFACE, 0, (LPARAM)p)) delete p;
}
void aj::Rebuild() { if (g_hwnd) PostMessageW(g_hwnd, WM_APP_REBUILD, 0, 0); }
void aj::Redraw() { Invalidate(); }
HWND aj::Window() { return g_hwnd; }
bool aj::Dark() { return g_dark; }

D2D1_COLOR_F aj::Accent() {
    std::wstring d = Setting(L"destaque", L"azul");
    static const std::pair<const wchar_t*, UINT32> cols[] = {
        { L"azul", 0x007AFF }, { L"roxo", 0x953D96 }, { L"rosa", 0xF74F9E }, { L"vermelho", 0xE0383E },
        { L"laranja", 0xF7821B }, { L"amarelo", 0xFCB827 }, { L"verde", 0x62BA46 }, { L"grafite", 0x8C8C8C }, { L"lavanda", 0x98A8D9 } };  // lavender: the 10th color of macOS 27
    for (auto& [n, c] : cols) if (d == n) return Rgb(c);
    return Rgb(g_dark ? 0x0A84FF : 0x007AFF);
}

void aj::OpenUri(const std::wstring& uri) {
    if (uri.rfind(L"ms-settings:", 0) == 0) {
        IApplicationActivationManager* am = nullptr;
        IShellItem* it = nullptr;
        IShellItemArray* arr = nullptr;
        DWORD pid = 0;
        bool ok = SUCCEEDED(CoCreateInstance(CLSID_ApplicationActivationManager, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&am))) &&
                  SUCCEEDED(SHCreateItemFromParsingName(uri.c_str(), nullptr, IID_PPV_ARGS(&it))) &&
                  SUCCEEDED(SHCreateShellItemArrayFromShellItem(it, IID_PPV_ARGS(&arr)));
        if (ok) {
            CoAllowSetForegroundWindow(am, nullptr);
            ok = SUCCEEDED(am->ActivateForProtocol(L"windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel", arr, &pid));
        }
        {   // registro curto (para saber, na VM, por onde o link saiu)
            wchar_t tmp[MAX_PATH]; GetTempPathW(MAX_PATH, tmp);
            FILE* f = nullptr;
            if (!_wfopen_s(&f, (std::wstring(tmp) + L"ajustes-uri.log").c_str(), L"a, ccs=UTF-8") && f) {
                fwprintf(f, L"%ls: gerenciador %d, item %d, lista %d, ativou %d (pid %lu)\n", uri.c_str(), am != nullptr, it != nullptr, arr != nullptr, (int)ok, pid);
                fclose(f);
            }
        }
        if (arr) arr->Release();
        if (it) it->Release();
        if (am) am->Release();
        if (ok) return;
    }
    ShellExecuteW(nullptr, L"open", uri.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void aj::Push(const std::wstring& title, Builder b) {
    if (g_histAt < 0) return;
    Entry e = g_hist[g_histAt];
    e.stack.push_back({ title, b });
    g_hist.resize(g_histAt + 1);
    g_hist.push_back(e);
    g_histAt++;
    g_page = b();
    g_page.title = title;
    g_scroll = g_scrollTarget = 0;
    Invalidate();
}

void aj::Text(Ctx& c, const std::wstring& s, D2D1_RECT_F r, IDWriteTextFormat* tf, D2D1_COLOR_F col) {
    c.br->SetColor(col);
    std::wstring t = Tr(s);  // all text on the pages goes through here: the language (General > Language) applies to the design
    c.dc->DrawTextW(t.c_str(), (UINT32)t.size(), tf, r, c.br, D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

void aj::Tile(Ctx& c, D2D1_RECT_F r, wchar_t glyph, UINT32 color, const std::wstring& symbol) {
    float w = r.right - r.left;
    // Tahoe: Icons follow Appearance > Icon and widget style, as in macOS 26 Settings — Dark (square
    // graphite with the symbol in its color), Transparent (clear glass, clear symbol) and Tinted (glass in the accent color)
    std::wstring est = g_tahoe ? aj::Setting(L"estilo_icones", L"padrao") : L"padrao";
    if (est == L"escuro" && aj::Setting(L"estilo_escuro_auto", L"0") == L"1" && !g_dark) est = L"padrao";  // macOS 27: Dark "Auto"
    if (est == L"escuro" || est == L"transparente" || est == L"tingido") {
        auto rr = D2D1::RoundedRect(r, w * 0.24f, w * 0.24f);
        D2D1_COLOR_F ink = D2D1::ColorF(1, 1, 1, 1);
        if (est == L"escuro") {
            c.br->SetColor(D2D1::ColorF(0.20f, 0.20f, 0.22f, 1));  // Softer background
            c.dc->FillRoundedRectangle(rr, c.br);
            ink = Rgb(color);
            ink.r = std::min(1.f, ink.r * 1.30f + 0.10f); ink.g = std::min(1.f, ink.g * 1.30f + 0.10f); ink.b = std::min(1.f, ink.b * 1.30f + 0.10f);  // Boosted to dark mode
        } else {
            D2D1_COLOR_F acc = aj::Accent();
            if (est == L"tingido") c.br->SetColor(D2D1::ColorF(acc.r, acc.g, acc.b, c.dark ? 0.62f : 0.72f));
            else c.br->SetColor(c.dark ? D2D1::ColorF(1, 1, 1, 0.14f) : D2D1::ColorF(1, 1, 1, 0.55f));
            c.dc->FillRoundedRectangle(rr, c.br);
            vidro::Borda(c.dc, r, w * 0.24f, 1, c.dark, 1, true);  // the glass: clear edge and shine in the corners
            if (est == L"transparente" && !c.dark) ink = D2D1::ColorF(0.30f, 0.30f, 0.33f, 1);
        }
        float m = w * 0.19f;
        c.br->SetColor(ink);
        if (!symbol.empty() && simbolo::Draw(c.dc, symbol, D2D1::RectF(r.left + m, r.top + m, r.right - m, r.bottom - m), c.br)) return;
        if (glyph == 1) {
            D2D1_POINT_2F mm{ (r.left + r.right) / 2, (r.top + r.bottom) / 2 };
            float rad = w * 0.3f;
            c.dc->DrawEllipse(D2D1::Ellipse(mm, rad, rad), c.br, 1.2f);
            c.dc->PushAxisAlignedClip(D2D1::RectF(mm.x, mm.y - rad - 1, mm.x + rad + 1, mm.y + rad + 1), D2D1_ANTIALIAS_MODE_ALIASED);
            c.dc->FillEllipse(D2D1::Ellipse(mm, rad, rad), c.br);
            c.dc->PopAxisAlignedClip();
            return;
        }
        if (glyph) Text(c, std::wstring(1, glyph), r, glyph < 0xE000 ? g_tfTileText : (w > 22 ? c.glyph : c.glyphSmall), ink);
        return;
    }
    if (ClearIcons()) {
        if (!g_tileBare) {  // in the content: translucent gray square with the clear symbol
            c.br->SetColor(c.dark ? D2D1::ColorF(1, 1, 1, 0.10f) : D2D1::ColorF(0, 0, 0, 0.06f));
            c.dc->FillRoundedRectangle(D2D1::RoundedRect(r, w * 0.24f, w * 0.24f), c.br);
        }
        D2D1_COLOR_F ink = c.dark ? D2D1::ColorF(1, 1, 1, 0.85f) : D2D1::ColorF(0, 0, 0, 0.72f);
        float m = w * (g_tileBare ? 0.14f : 0.19f);
        if (!symbol.empty()) {
            c.br->SetColor(ink);
            if (simbolo::Draw(c.dc, symbol, D2D1::RectF(r.left + m, r.top + m, r.right - m, r.bottom - m), c.br)) return;
        }
        if (glyph == 1) {
            D2D1_POINT_2F mm{ (r.left + r.right) / 2, (r.top + r.bottom) / 2 };
            float rad = w * 0.3f;
            c.br->SetColor(ink);
            c.dc->DrawEllipse(D2D1::Ellipse(mm, rad, rad), c.br, 1.2f);
            c.dc->PushAxisAlignedClip(D2D1::RectF(mm.x, mm.y - rad - 1, mm.x + rad + 1, mm.y + rad + 1), D2D1_ANTIALIAS_MODE_ALIASED);
            c.dc->FillEllipse(D2D1::Ellipse(mm, rad, rad), c.br);
            c.dc->PopAxisAlignedClip();
            return;
        }
        if (glyph) Text(c, std::wstring(1, glyph), r, glyph < 0xE000 ? g_tfTileText : (w > 22 ? c.glyph : c.glyphSmall), ink);
        return;
    }
    // square with a light gradient (lighter at the top), like the Mac Settings icons
    ID2D1GradientStopCollection* stops = nullptr;
    D2D1_COLOR_F top = Rgb(color), bot = Rgb(color);
    top.r = std::min(1.f, top.r * 1.08f + 0.05f); top.g = std::min(1.f, top.g * 1.08f + 0.05f); top.b = std::min(1.f, top.b * 1.08f + 0.05f);
    D2D1_GRADIENT_STOP gs[2] = { { 0, top }, { 1, bot } };
    // the Apple Intelligence and Siri icon: its gradient (yellow, orange, pink, purple and blue), diagonally
    D2D1_GRADIENT_STOP ai[5] = { { 0, D2D1::ColorF(1.f, 0.78f, 0.25f) }, { 0.3f, D2D1::ColorF(1.f, 0.50f, 0.20f) }, { 0.55f, D2D1::ColorF(1.f, 0.30f, 0.50f) },
                                 { 0.78f, D2D1::ColorF(0.70f, 0.38f, 1.f) }, { 1, D2D1::ColorF(0.22f, 0.52f, 1.f) } };
    bool appleAI = symbol == L"apple.intelligence";
    c.dc->CreateGradientStopCollection(appleAI ? ai : gs, appleAI ? 5 : 2, &stops);
    ID2D1LinearGradientBrush* lg = nullptr;
    if (stops) c.dc->CreateLinearGradientBrush(appleAI ? D2D1::LinearGradientBrushProperties({ r.left, r.top }, { r.right, r.bottom })
                                                       : D2D1::LinearGradientBrushProperties({ 0, r.top }, { 0, r.bottom }), stops, &lg);
    auto rr = D2D1::RoundedRect(r, w * 0.24f, w * 0.24f);
    if (lg) c.dc->FillRoundedRectangle(rr, lg); else { c.br->SetColor(Rgb(color)); c.dc->FillRoundedRectangle(rr, c.br); }
    if (lg) lg->Release();
    if (stops) stops->Release();
    if (!symbol.empty()) {  // SF Symbol white, ~62% of the square (as in Mac Settings)
        float m = w * 0.19f;
        c.br->SetColor(D2D1::ColorF(1, 1, 1, 1));
        if (simbolo::Draw(c.dc, symbol, D2D1::RectF(r.left + m, r.top + m, r.right - m, r.bottom - m), c.br)) return;
    }
    if (glyph == 1) {  // Appearance: circle half black, half white
        D2D1_POINT_2F m{ (r.left + r.right) / 2, (r.top + r.bottom) / 2 };
        float rad = w * 0.3f;
        c.br->SetColor(D2D1::ColorF(1, 1, 1, 1));
        c.dc->DrawEllipse(D2D1::Ellipse(m, rad, rad), c.br, 1.2f);
        c.dc->PushAxisAlignedClip(D2D1::RectF(m.x, m.y - rad - 1, m.x + rad + 1, m.y + rad + 1), D2D1_ANTIALIAS_MODE_ALIASED);
        c.dc->FillEllipse(D2D1::Ellipse(m, rad, rad), c.br);
        c.dc->PopAxisAlignedClip();
        return;
    }
    if (!glyph) return;
    bool text = glyph < 0xE000;  // common letter (@): text font
    Text(c, std::wstring(1, glyph), r, text ? g_tfTileText : (w > 22 ? c.glyph : c.glyphSmall), D2D1::ColorF(1, 1, 1, 1));
}

ID2D1Bitmap* aj::BitmapFromFile(const std::wstring& path, UINT maxPx) {
    std::wstring key = path + L"|" + std::to_wstring(maxPx);
    {
        std::lock_guard<std::mutex> l(g_bmpMx);
        auto it = g_bmps.find(key);
        if (it != g_bmps.end()) return it->second;
        if (g_bmpPending.count(key)) return nullptr;
        g_bmpPending.insert(key);
    }
    HWND w = g_hwnd;
    std::thread([path, maxPx, key, w] {
        // maximum 3 at a time: Mac wallpapers are up to 8K, and decode dozens at once
        // time ate gigabytes of memory
        static std::mutex semMx;
        static std::condition_variable semCv;
        static int running = 0;
        { std::unique_lock<std::mutex> l(semMx); semCv.wait(l, [] { return running < 3; }); running++; }
        struct Release { ~Release() { { std::lock_guard<std::mutex> l(semMx); running--; } semCv.notify_one(); } } rel;
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        auto* res = new BmpResult{ key, 0, 0, {} };
        // thumbnail: first the one from the Windows cache (fast, without decoding the entire image)
        if (maxPx <= 512) {
            IShellItemImageFactory* sf = nullptr;
            if (SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&sf)))) {
                HBITMAP hb = nullptr;
                if (SUCCEEDED(sf->GetImage(SIZE{ (int)maxPx, (int)maxPx }, SIIGBF_RESIZETOFIT | SIIGBF_THUMBNAILONLY, &hb)) && hb) {
                    BITMAP bm{}; GetObjectW(hb, sizeof(bm), &bm);
                    UINT bw = bm.bmWidth, bh = std::abs(bm.bmHeight);
                    BITMAPINFO bi{}; bi.bmiHeader = { sizeof(BITMAPINFOHEADER), (LONG)bw, -(LONG)bh, 1, 32, BI_RGB };
                    res->px.resize((size_t)bw * bh * 4);
                    HDC sdc = GetDC(nullptr);
                    if (GetDIBits(sdc, hb, 0, bh, res->px.data(), &bi, DIB_RGB_COLORS) == (int)bh) {
                        res->w = bw; res->h = bh;
                        bool anyA = false;
                        for (size_t i = 3; i < res->px.size(); i += 4) if (res->px[i]) { anyA = true; break; }
                        if (!anyA) for (size_t i = 3; i < res->px.size(); i += 4) res->px[i] = 255;  // photo: no alpha
                    } else res->px.clear();
                    ReleaseDC(nullptr, sdc);
                    DeleteObject(hb);
                }
                sf->Release();
            }
        }
        IWICImagingFactory* f = nullptr;
        if (res->px.empty() && SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)))) {
            IWICBitmapDecoder* dec = nullptr;
            IWICBitmapFrameDecode* fr = nullptr;
            if (SUCCEEDED(f->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec)) && SUCCEEDED(dec->GetFrame(0, &fr))) {
                UINT w0, h0; fr->GetSize(&w0, &h0);
                float k = std::min(1.f, (float)maxPx / std::max(w0, h0));
                UINT w1 = std::max(1u, (UINT)(w0 * k)), h1 = std::max(1u, (UINT)(h0 * k));
                IWICBitmapScaler* sc = nullptr;
                IWICFormatConverter* cv = nullptr;
                if (SUCCEEDED(f->CreateBitmapScaler(&sc)) && SUCCEEDED(sc->Initialize(fr, w1, h1, WICBitmapInterpolationModeFant)) &&
                    SUCCEEDED(f->CreateFormatConverter(&cv)) &&
                    SUCCEEDED(cv->Initialize(sc, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) {
                    res->w = w1; res->h = h1; res->px.resize((size_t)w1 * h1 * 4);
                    if (FAILED(cv->CopyPixels(nullptr, w1 * 4, (UINT)res->px.size(), res->px.data()))) res->px.clear();
                }
                if (cv) cv->Release();
                if (sc) sc->Release();
            }
            if (fr) fr->Release();
            if (dec) dec->Release();
            f->Release();
        }
        if (!PostMessageW(w, WM_APP_BITMAP, 0, (LPARAM)res)) delete res;
        CoUninitialize();
    }).detach();
    return nullptr;
}

namespace {

// ================= Sources
IDWriteTextFormat* Format(const wchar_t* family, float size, DWRITE_FONT_WEIGHT weight, DWRITE_TEXT_ALIGNMENT a, bool wrap = false) {
    IDWriteTextFormat* tf = nullptr;
    cjk::Format(gfx::dw, family, nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"pt-br", &tf);
    if (!tf) return nullptr;
    tf->SetTextAlignment(a);
    tf->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    tf->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
    if (!wrap) {
        IDWriteInlineObject* ell = nullptr;
        gfx::dw->CreateEllipsisTrimmingSign(tf, &ell);
        DWRITE_TRIMMING tr{ DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
        tf->SetTrimming(&tr, ell);
        if (ell) ell->Release();
    }
    return tf;
}

std::wstring PickFamily(std::initializer_list<const wchar_t*> names) {
    IDWriteFontCollection* fc = nullptr;
    gfx::dw->GetSystemFontCollection(&fc);
    std::wstring r = L"Segoe UI";
    for (auto n : names) {
        UINT32 idx; BOOL ok = FALSE;
        fc->FindFamilyName(n, &idx, &ok);
        if (ok) { r = n; break; }
    }
    fc->Release();
    return r;
}

void CreateFormats() {
    // SF Pro only if it is installed on this PC (the license does not allow distribution); if not Inter.
    std::wstring ui = PickFamily({ L"SF Pro Text", L"Inter", L"Segoe UI Variable Text", L"Segoe UI" });
    std::wstring disp = PickFamily({ L"SF Pro Display", L"SF Pro Text", L"Inter", L"Segoe UI" });
    DWRITE_FONT_WEIGHT body = ui == L"SF Pro Text" ? DWRITE_FONT_WEIGHT_NORMAL : DWRITE_FONT_WEIGHT_MEDIUM;
    std::wstring icons = PickFamily({ L"Segoe Fluent Icons", L"Segoe MDL2 Assets" });
    const auto L = DWRITE_TEXT_ALIGNMENT_LEADING, C = DWRITE_TEXT_ALIGNMENT_CENTER;
    g_tfBody = Format(ui.c_str(), 13, body, L);
    g_tfSide = Format(ui.c_str(), 13, body, L);
    g_tfSmall = Format(ui.c_str(), 11, body, L, true);
    g_tfBold = Format(ui.c_str(), 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, L);
    g_tfTitle = Format(disp.c_str(), 15, DWRITE_FONT_WEIGHT_BOLD, L);
    g_tfName = Format(disp.c_str(), 22, DWRITE_FONT_WEIGHT_BOLD, C);
    g_tfCenter = Format(ui.c_str(), 13, body, C);
    g_tfSmallCenter = Format(ui.c_str(), 11, body, C);
    g_tfSmallBoldCenter = Format(ui.c_str(), 11, DWRITE_FONT_WEIGHT_SEMI_BOLD, C);  // a single line, with "..." (names of background images)
    g_tfGlyph = Format(icons.c_str(), 14, DWRITE_FONT_WEIGHT_NORMAL, C);
    g_tfGlyphSmall = Format(icons.c_str(), 11.5f, DWRITE_FONT_WEIGHT_NORMAL, C);
    g_tfTileText = Format(ui.c_str(), 13, DWRITE_FONT_WEIGHT_BOLD, C);
}

float TextWidth(const std::wstring& s0, IDWriteTextFormat* tf) {
    IDWriteTextLayout* tl = nullptr;
    float w = 0;
    std::wstring s = Tr(s0);  // measures the text as aj::Text will draw it
    if (SUCCEEDED(gfx::dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), tf, 4000, 100, &tl))) {
        DWRITE_TEXT_METRICS m{}; tl->GetMetrics(&m); w = m.widthIncludingTrailingWhitespace; tl->Release();
    }
    return w;
}

float TextHeight(const std::wstring& s0, IDWriteTextFormat* tf, float width) {
    IDWriteTextLayout* tl = nullptr;
    float h = 0;
    std::wstring s = Tr(s0);
    if (SUCCEEDED(gfx::dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), tf, std::max(width, 10.f), 4000, &tl))) {
        tl->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
        DWRITE_TEXT_METRICS m{}; tl->GetMetrics(&m); h = m.height; tl->Release();
    }
    return h;
}

// ================= Cores
struct Pal {
    D2D1_COLOR_F side, content, text, text2, text3, line, group, groupLine, field, control, sideSel, sideSelText, divider;
};
Pal ColorsBase();
Pal Colors() {  // Tahoe: o fundo da janela leva 10 % da cor do papel de parede (tahoe::Tint)
    Pal p = ColorsBase();
    if (Golden()) {
        // measured: clear = bar (236,235,236), contents white, boxes 247; dark = contents (29,28,29), boxes (49,48,48),
        // sidebar (43,41,40); selection in pure highlight color (0,122,255 in blue)
        p.side = g_dark ? D2D1::ColorF(43 / 255.f, 41 / 255.f, 40 / 255.f, 1) : D2D1::ColorF(236 / 255.f, 235 / 255.f, 236 / 255.f, 1);
        p.content = g_dark ? D2D1::ColorF(29 / 255.f, 28 / 255.f, 29 / 255.f, 1) : D2D1::ColorF(1, 1, 1, 1);
        p.group = g_dark ? D2D1::ColorF(1, 1, 1, 0.088f) : D2D1::ColorF(0, 0, 0, 0.031f);
        p.divider = g_dark ? D2D1::ColorF(0, 0, 0, 0.5f) : D2D1::ColorF(0, 0, 0, 0.06f);
        if (g_winActive) p.sideSel = aj::Accent();
        return p;
    }
    if (g_tahoe) p.content = tahoe::Tint(p.content);
    if (!g_tahoe && tahoe::Leopard()) {  // Leopard: barra lateral azul-acinzentada, janela cinza 232, caixas gravadas
        p.side = leopard::Sidebar(g_winActive, g_dark);
        p.content = D2D1::ColorF(232 / 255.f, 232 / 255.f, 232 / 255.f, 1);
        p.group = D2D1::ColorF(0, 0, 0, 0.04f);
        p.groupLine = D2D1::ColorF(0, 0, 0, 0.14f);
        p.line = D2D1::ColorF(0, 0, 0, 0.10f);
        p.sideSelText = D2D1::ColorF(1, 1, 1, 1);
    }
    return p;
}
Pal ColorsBase() {
    D2D1_COLOR_F acc = aj::Accent();
    D2D1_COLOR_F sel = g_dark ? D2D1::ColorF(acc.r * 0.82f, acc.g * 0.82f, acc.b * 0.82f, 1) : D2D1::ColorF(acc.r * 0.9f, acc.g * 0.9f, acc.b * 0.9f, 1);
    if (!g_winActive) sel = g_dark ? D2D1::ColorF(1, 1, 1, 0.12f) : D2D1::ColorF(0, 0, 0, 0.09f);
    if (g_dark)
        return { D2D1::ColorF(0, 0, 0, 0.22f), D2D1::ColorF(0.122f, 0.125f, 0.137f, 1), D2D1::ColorF(1, 1, 1, 0.88f), D2D1::ColorF(1, 1, 1, 0.55f),
                 D2D1::ColorF(1, 1, 1, 0.28f), D2D1::ColorF(1, 1, 1, 0.08f), D2D1::ColorF(1, 1, 1, 0.035f), D2D1::ColorF(1, 1, 1, 0.07f),
                 D2D1::ColorF(1, 1, 1, 0.07f), D2D1::ColorF(1, 1, 1, 0.16f), sel, D2D1::ColorF(1, 1, 1, 1), D2D1::ColorF(0, 0, 0, 0.55f) };
    return { D2D1::ColorF(0.95f, 0.95f, 0.95f, 0.25f), D2D1::ColorF(0.925f, 0.925f, 0.925f, 1), D2D1::ColorF(0, 0, 0, 0.85f), D2D1::ColorF(0, 0, 0, 0.50f),
             D2D1::ColorF(0, 0, 0, 0.25f), D2D1::ColorF(0, 0, 0, 0.08f), D2D1::ColorF(0, 0, 0, 0.028f), D2D1::ColorF(0, 0, 0, 0.055f),
             D2D1::ColorF(0, 0, 0, 0.06f), D2D1::ColorF(1, 1, 1, 1), g_winActive ? sel : D2D1::ColorF(0, 0, 0, 0.09f), g_winActive ? D2D1::ColorF(1, 1, 1, 1) : D2D1::ColorF(0, 0, 0, 0.85f),
             D2D1::ColorF(0, 0, 0, 0.12f) };
}

void Line(ID2D1DeviceContext* dc, ID2D1Brush* b, float x1, float y1, float x2, float y2, float w = 1.5f) {
    dc->DrawLine({ x1, y1 }, { x2, y2 }, b, w, g_round);
}

// ================= Navigation
void ShowPage() {
    if (g_histAt < 0) return;
    Entry& e = g_hist[g_histAt];
    auto& items = SidebarItems();
    if (e.side < 0 || e.side >= (int)items.size()) e.side = 0;
    if (e.stack.empty()) { g_page = items[e.side].build(); g_page.title = items[e.side].name; }
    else { g_page = e.stack.back().second(); g_page.title = e.stack.back().first; }
}

void SelectSide(int i) {
    auto& items = SidebarItems();
    if (i < 0 || i >= (int)items.size()) return;
    if (g_histAt >= 0 && g_hist[g_histAt].side >= 0 && g_hist[g_histAt].side < (int)items.size() &&
        items[g_hist[g_histAt].side].id == L"bem-vindo" && items[i].id != L"bem-vindo")
        aj::SetSetting(L"workspace_welcome_done", L"1");
    if (g_leoAll) { g_leoAll = false; g_search.SetText(L"", false); g_searchFocus = false; Invalidate(); }  // Leopard: opened a panel
    if (g_histAt >= 0 && g_hist[g_histAt].side == i && g_hist[g_histAt].stack.empty()) return;
    g_hist.resize(g_histAt + 1);
    g_hist.push_back({ i, {} });
    g_histAt++;
    ShowPage();
    g_scroll = g_scrollTarget = 0;
    aj::SetSetting(L"ajustes_pagina", items[i].id);
    Invalidate();
}

void Go(int delta) {
    int to = g_histAt + delta;
    if (to < 0 || to >= (int)g_hist.size()) return;
    g_histAt = to;
    ShowPage();
    g_scroll = g_scrollTarget = 0;
    Invalidate();
}

// Issue #292: the search only looked at the name of the panel and some keywords; "genius" didn't find the effect option. Now
// each panel is assembled once (in the first search) and the group titles, labels,
// descriptions and options for each line, in the Portuguese of the code and in the language of WacOS.
std::vector<std::wstring> g_sideTexto;  // per sidebar item
std::vector<bool> g_sideFeito;
const std::wstring& TextoDoPainel(int i) {
    auto& items = SidebarItems();
    if (g_sideTexto.size() != items.size()) { g_sideTexto.assign(items.size(), std::wstring()); g_sideFeito.assign(items.size(), false); }
    std::wstring& t = g_sideTexto[i];
    if (!g_sideFeito[i]) { g_sideFeito[i] = true;
        t.clear();
        auto add = [&t](const std::wstring& s) { if (s.empty()) return; t += L' '; t += s; const wchar_t* tr = Tr(s.c_str()); if (s != tr) { t += L' '; t += tr; } };
        try {
            aj::Page pg = items[i].build();
            for (auto& g : pg.groups) {
                add(g.title); add(g.subtitle);
                for (auto& r : g.rows) { add(r.label); add(r.detail); add(r.button); for (auto& o : r.options) add(o); }
            }
        } catch (...) {}
        for (auto& ch : t) ch = towlower(ch);
    }
    return t;
}

void UpdateSideVisible() {
    g_sideVisible.clear();
    auto& items = SidebarItems();
    std::wstring q = g_search.text;
    for (auto& ch : q) ch = towlower(ch);
    for (int i = 0; i < (int)items.size(); i++) {
        if (items[i].id == L"conta") continue;  // is the account header, at the top
        if (!q.empty()) {
            std::wstring hay = items[i].name + L" " + Tr(items[i].name) + L" " + items[i].keywords + TextoDoPainel(i);
            for (auto& ch : hay) ch = towlower(ch);
            if (hay.find(q) == std::wstring::npos) continue;
        }
        g_sideVisible.push_back(i);
    }
}

// ================= Content layout
float RowHeight(const aj::Row& r, float w) {
    if (r.kind == aj::Kind::Custom || r.height > 0) return r.height;
    float h = r.icon ? (Golden() ? 49.f : 42.f) : ROW_H;
    if (r.kind == aj::Kind::Slider && r.hasDef) h += 14;  // space for the "Standard" mark under the rail
    if (!r.detail.empty()) {
        float textW = w - 20 - (r.icon ? 34 : 0) - (r.kind == aj::Kind::Toggle ? 50 : r.kind == aj::Kind::Button ? 120 : 0);
        h = std::max(h, 12 + 17 + TextHeight(r.detail, g_tfSmall, textW) + 9);
    }
    return h;
}

struct Placed { int g, r; D2D1_RECT_F rect; };

float HeaderHeight(const aj::Group& g, float w) {
    if (g.title.empty() && g.subtitle.empty()) return 0;
    float h = 0;
    if (!g.title.empty()) h += 18;
    if (!g.subtitle.empty()) h += TextHeight(g.subtitle, g_tfSmall, w - 20) + 2;
    return h + 7;
}

// ================= Controls design
void DrawToggle(aj::Ctx& c, D2D1_RECT_F r, bool on, float t /*0..1 animation*/, bool enabled) {
    if (Leo()) {  // Leopard: the glass selection box (the same gel as before, now with the orange glow)
        (void)t;
        float x = r.right - 10 - 14, y = (r.top + r.bottom) / 2 - 7;
        interruptor::Caixa(c.dc, D2D1::RectF(x, y, x + 14, y + 14), on, g_dark, enabled);
        return;
    }
    if (g_tahoe) {  // Tahoe (macOS26-Theme-Reference guide, section 43): 36×16 small switch
        const float TW = 36, TH = 16;
        float x = r.right - 10 - TW, y = (r.top + r.bottom) / 2 - TH / 2;
        interruptor::Desenha(c.dc, D2D1::RectF(x, y, x + TW, y + TH), on, t, g_dark, enabled);
        return;
    }
    // Sequoia Settings "mini" key: 26 x 15
    float x = r.right - 10 - 26, y = (r.top + r.bottom) / 2 - 7.5f;
    interruptor::Desenha(c.dc, D2D1::RectF(x, y, x + 26, y + 15), on, t, g_dark, enabled);
}

void DrawUpDown(aj::Ctx& c, float cx, float cy, D2D1_COLOR_F col) {
    c.br->SetColor(col);
    Line(c.dc, c.br, cx - 3, cy - 1.8f, cx, cy - 4.6f, 1.25f);
    Line(c.dc, c.br, cx, cy - 4.6f, cx + 3, cy - 1.8f, 1.25f);
    Line(c.dc, c.br, cx - 3, cy + 1.8f, cx, cy + 4.6f, 1.25f);
    Line(c.dc, c.br, cx, cy + 4.6f, cx + 3, cy + 1.8f, 1.25f);
}

void DrawChevronRight(aj::Ctx& c, float cx, float cy, D2D1_COLOR_F col) {
    c.br->SetColor(col);
    Line(c.dc, c.br, cx - 2, cy - 4.5f, cx + 2.5f, cy, 1.5f);
    Line(c.dc, c.br, cx + 2.5f, cy, cx - 2, cy + 4.5f, 1.5f);
}

D2D1_RECT_F ButtonRect(const std::wstring& label, float right, float cy) {
    // Tahoe (guide, section 11): 24 capsule regular button (radius = height /2)
    float w = std::max(TextWidth(label, g_tfCenter) + (g_tahoe ? 28 : 22), 60.f), h = g_tahoe ? 12.f : 11.f;
    return D2D1::RectF(right - w, cy - h, right, cy + h);
}

void DrawButton(aj::Ctx& c, D2D1_RECT_F b, const std::wstring& label, bool enabled, bool primary = false) {
    if (Leo()) {  // Leopard: pearlescent Aqua pill (the standard blue gel button), gray outline and white relief underneath
        float rad = (b.bottom - b.top) / 2;
        c.br->SetColor(D2D1::ColorF(1, 1, 1, 0.6f));
        c.dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(b.left, b.top + 1, b.right, b.bottom + 1), rad, rad), c.br);
        LeoGel(c.dc, b, rad, primary);
        c.br->SetColor(primary ? D2D1::ColorF(0.12f, 0.27f, 0.58f, 0.9f) : D2D1::ColorF(0, 0, 0, 0.40f));
        c.dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(b.left + 0.5f, b.top + 0.5f, b.right - 0.5f, b.bottom - 0.5f), rad - 0.5f, rad - 0.5f), c.br, 1);
        aj::Text(c, label, b, g_tfCenter, D2D1::ColorF(0, 0, 0, enabled ? 0.9f : 0.35f));
        return;
    }
    if (g_tahoe && primary) {  // Tahoe: the standard button is also a capsule, in the accent color
        float rad = (b.bottom - b.top) / 2;
        c.br->SetColor(c.accent);
        c.dc->FillRoundedRectangle(D2D1::RoundedRect(b, rad, rad), c.br);
        aj::Text(c, label, b, g_tfCenter, D2D1::ColorF(1, 1, 1, enabled ? 1 : 0.5f));
        return;
    }
    if (g_tahoe && !primary) {  // Tahoe: translucent gray capsule, without shadow or border
        float rad = (b.bottom - b.top) / 2;
        c.br->SetColor(g_dark ? D2D1::ColorF(1, 1, 1, 0.12f) : D2D1::ColorF(0, 0, 0, 0.07f));
        c.dc->FillRoundedRectangle(D2D1::RoundedRect(b, rad, rad), c.br);
        D2D1_COLOR_F t = c.text; if (!enabled) t.a *= 0.45f;
        aj::Text(c, label, b, g_tfCenter, t);
        return;
    }
    auto rr = D2D1::RoundedRect(b, 5.5f, 5.5f);
    if (primary) {
        c.br->SetColor(c.accent);
        c.dc->FillRoundedRectangle(rr, c.br);
        aj::Text(c, label, b, g_tfCenter, D2D1::ColorF(1, 1, 1, enabled ? 1 : 0.5f));
        return;
    }
    if (!g_dark) {  // white button with thin shadow underneath
        c.br->SetColor(D2D1::ColorF(0, 0, 0, 0.10f));
        c.dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(b.left, b.top + 0.5f, b.right, b.bottom + 0.8f), 5.5f, 5.5f), c.br);
        c.br->SetColor(D2D1::ColorF(1, 1, 1, 1));
        c.dc->FillRoundedRectangle(rr, c.br);
        c.br->SetColor(D2D1::ColorF(0, 0, 0, 0.08f));
        c.dc->DrawRoundedRectangle(rr, c.br, 0.6f);
    } else {
        c.br->SetColor(D2D1::ColorF(1, 1, 1, 0.17f));
        c.dc->FillRoundedRectangle(rr, c.br);
        c.br->SetColor(D2D1::ColorF(1, 1, 1, 0.06f));
        c.dc->DrawLine({ b.left + 4, b.top + 0.5f }, { b.right - 4, b.top + 0.5f }, c.br, 0.8f);
    }
    D2D1_COLOR_F t = c.text; if (!enabled) t.a *= 0.45f;
    aj::Text(c, label, b, g_tfCenter, t);
}

float SliderValue(const aj::Row& r) { return r.getF ? std::clamp((r.getF() - r.min) / std::max(r.max - r.min, 0.0001f), 0.f, 1.f) : 0; }

// slider rail (to the right of the row, with space for tip icons/labels)
D2D1_RECT_F SliderTrack(const aj::Row& r, D2D1_RECT_F row) {
    // macOS 27 (Settings > Appearance, 2x): 5.75 rail from 213 from the edge of the box to 33.5 from the other, center 15.75 below
    // from the top of the line
    if (r.gg) return D2D1::RectF(row.left + 213, row.top + 15.75f - 2.875f, row.right - 33.5f, row.top + 15.75f + 2.875f);
    float maxW = r.maxGlyph.empty() ? 0 : (r.maxGlyph[0] >= 0xE000 ? 22 : TextWidth(r.maxGlyph, g_tfSmall) + 10);
    float minW = r.minGlyph.empty() ? 0 : (r.minGlyph[0] >= 0xE000 ? 22 : TextWidth(r.minGlyph, g_tfSmall) + 10);
    float right = row.right - 12 - maxW;
    float w = std::min(240.f, (row.right - row.left) * 0.5f);
    float left = right - w;
    float labelEnd = row.left + 10 + TextWidth(r.label, g_tfBody) + 16;  // the label is never below the slider
    if (left - minW < labelEnd) left = labelEnd + minW;
    float cy = r.hasDef ? row.top + ROW_H / 2 : (row.top + row.bottom) / 2;  // with "Standard", the rail is at the top of the line
    return D2D1::RectF(left, cy - 2, right, cy + 2);
}

// default value on rail (0..1)
float SliderDefault(const aj::Row& r) { return std::clamp((r.def - r.min) / std::max(r.max - r.min, 0.0001f), 0.f, 1.f); }

// Is this slider being dragged now?
bool SliderArrastando(const aj::Row& r) {
    if (g_drag.g < 0 || g_drag.g >= (int)g_page.groups.size()) return false;
    auto& rows = g_page.groups[g_drag.g].rows;
    return g_drag.r >= 0 && g_drag.r < (int)rows.size() && &rows[g_drag.r] == &r;
}

void DrawSlider(aj::Ctx& c, const aj::Row& r, D2D1_RECT_F row) {
    D2D1_RECT_F t = SliderTrack(r, row);
    float v = SliderValue(r);
    if (Leo()) {
        // Leopard: thin sunken rail (gray with shadow inside) and Aqua's round pearlescent gel button
        float cy = (t.top + t.bottom) / 2;
        D2D1_RECT_F tr = D2D1::RectF(t.left, cy - 2.5f, t.right, cy + 2.5f);
        LeoFill(c.dc, tr, 2.5f, { { 0, D2D1::ColorF(0.55f, 0.55f, 0.55f, 1) }, { 1, D2D1::ColorF(0.80f, 0.80f, 0.80f, 1) } });
        c.br->SetColor(D2D1::ColorF(0, 0, 0, 0.30f));
        c.dc->DrawRoundedRectangle(D2D1::RoundedRect(tr, 2.5f, 2.5f), c.br, 0.8f);
        float kx = t.left + v * (t.right - t.left);
        D2D1_RECT_F kb = D2D1::RectF(kx - 8, cy - 8, kx + 8, cy + 8);
        c.br->SetColor(D2D1::ColorF(0, 0, 0, 0.22f));
        c.dc->FillEllipse(D2D1::Ellipse({ kx, cy + 1.2f }, 8.2f, 8.2f), c.br);
        LeoGel(c.dc, kb, 8, false);
        c.br->SetColor(D2D1::ColorF(0, 0, 0, 0.42f));
        c.dc->DrawEllipse(D2D1::Ellipse({ kx, cy }, 7.5f, 7.5f), c.br, 1);
        return;
    }
    if (r.gg) {
        // macOS 27: Rounded rail (light gray/blue), 20×16 white capsule button with shadow, both
        // dots below the tips and, at the tips, the icons for "transparent" (outline) and "opaque" (full)
        float cy = (t.top + t.bottom) / 2, rad = (t.bottom - t.top) / 2;
        c.br->SetColor(g_dark ? D2D1::ColorF(1, 1, 1, 0.16f) : D2D1::ColorF(0, 0, 0, 0.09f));
        c.dc->FillRoundedRectangle(D2D1::RoundedRect(t, rad, rad), c.br);
        float kx = t.left + 10 + v * (t.right - t.left - 20);
        c.br->SetColor(c.accent);
        c.dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(t.left, t.top, kx, t.bottom), rad, rad), c.br);
        c.br->SetColor(g_dark ? D2D1::ColorF(1, 1, 1, 0.3f) : D2D1::ColorF(0, 0, 0, 0.25f));
        c.dc->FillEllipse(D2D1::Ellipse({ t.left + 9.5f, cy + 8 }, 1.1f, 1.1f), c.br);
        c.dc->FillEllipse(D2D1::Ellipse({ t.right - 9.5f, cy + 8 }, 1.1f, 1.1f), c.br);
        // dragging: the button grows (20 × 16 → 25 × 20) and becomes a glass lens with the rail enlarged inside, like
        // os sliders da Central de Controle (central.cpp, KN_LENS) e do macOS 27
        const bool lente = SliderArrastando(r);
        const float kg = lente ? 1.25f : 1.f, kw2 = 10 * kg, kh2 = 8 * kg;
        D2D1_RECT_F kb = D2D1::RectF(kx - kw2, cy - kh2, kx + kw2, cy + kh2);
        for (int s = 3; s >= 1; s--) {
            c.br->SetColor(D2D1::ColorF(0, 0, 0, (g_dark ? 0.10f : 0.045f) * (lente ? 1.6f : 1.f)));
            c.dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(kb.left - s * 0.5f, kb.top + s * 0.4f, kb.right + s * 0.5f, kb.bottom + s * 0.8f), kh2 + s * 0.5f, kh2 + s * 0.5f), c.br);
        }
        if (!lente) {
            c.br->SetColor(D2D1::ColorF(1, 1, 1, 1));
            c.dc->FillRoundedRectangle(D2D1::RoundedRect(kb, kh2, kh2), c.br);
        } else {
            ID2D1Factory* f = nullptr; c.dc->GetFactory(&f);
            ID2D1RoundedRectangleGeometry* geo = nullptr;
            if (f) { f->CreateRoundedRectangleGeometry(D2D1::RoundedRect(kb, kh2, kh2), &geo); f->Release(); }
            if (geo) {
                c.dc->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), geo), nullptr);
                c.br->SetColor(D2D1::ColorF(1, 1, 1, g_dark ? 0.10f : 0.28f));  // corpo do vidro, quase transparente
                c.dc->FillRoundedRectangle(D2D1::RoundedRect(kb, kh2, kh2), c.br);
                D2D1_MATRIX_3X2_F old; c.dc->GetTransform(&old);
                c.dc->SetTransform(D2D1::Matrix3x2F::Scale(1.18f, 1.9f, { kx, cy }) * old);  // refraction: the enlarged rail
                c.br->SetColor(g_dark ? D2D1::ColorF(1, 1, 1, 0.16f) : D2D1::ColorF(0, 0, 0, 0.09f));
                c.dc->FillRoundedRectangle(D2D1::RoundedRect(t, rad, rad), c.br);
                c.br->SetColor(c.accent);
                c.dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(t.left, t.top, kx, t.bottom), rad, rad), c.br);
                c.dc->SetTransform(old);
                vidro::Borda(c.dc, kb, kh2, 1, g_dark, 1.2f, true);
                c.dc->PopLayer();
                geo->Release();
            }
        }
        auto twoBoxes = [&](float cx, bool filled) {
            D2D1_RECT_F back = D2D1::RectF(cx - 7.5f, cy - 6, cx + 3, cy + 2), front = D2D1::RectF(cx - 4.5f, cy - 3, cx + 7.5f, cy + 6);
            c.br->SetColor(c.text2);
            if (filled) {
                c.dc->FillRoundedRectangle(D2D1::RoundedRect(back, 2.5f, 2.5f), c.br);
                c.br->SetColor(g_dark ? D2D1::ColorF(0.19f, 0.19f, 0.19f, 1) : D2D1::ColorF(0.97f, 0.97f, 0.97f, 1));
                c.dc->DrawRoundedRectangle(D2D1::RoundedRect(front, 4, 4), c.br, 1.4f);
                c.br->SetColor(c.text2);
                c.dc->FillRoundedRectangle(D2D1::RoundedRect(front, 4, 4), c.br);
            } else {
                c.dc->DrawRoundedRectangle(D2D1::RoundedRect(back, 2.5f, 2.5f), c.br, 1.1f);
                c.br->SetColor(g_dark ? D2D1::ColorF(0.19f, 0.19f, 0.19f, 1) : D2D1::ColorF(0.97f, 0.97f, 0.97f, 1));
                c.dc->FillRoundedRectangle(D2D1::RoundedRect(front, 4, 4), c.br);
                c.br->SetColor(c.text2);
                c.dc->DrawRoundedRectangle(D2D1::RoundedRect(front, 4, 4), c.br, 1.1f);
            }
        };
        twoBoxes(row.left + 199, false);
        twoBoxes(row.right - 20, true);
        return;
    }
    float cy = (t.top + t.bottom) / 2;
    c.br->SetColor(g_dark ? D2D1::ColorF(1, 1, 1, 0.14f) : D2D1::ColorF(0, 0, 0, 0.10f));
    c.dc->FillRoundedRectangle(D2D1::RoundedRect(t, 2, 2), c.br);
    float kx = t.left + v * (t.right - t.left);
    c.br->SetColor(c.accent);
    c.dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(t.left, t.top, kx, t.bottom), 2, 2), c.br);
    if (r.hasDef) {  // pattern mark: dash under the rail and "Pattern" centered on it, like on Mac
        float dx = std::round(t.left + SliderDefault(r) * (t.right - t.left)) + 0.5f;
        c.br->SetColor(c.text3);
        c.dc->DrawLine({ dx, t.bottom + 5 }, { dx, t.bottom + 10 }, c.br, 1);
        g_tfSmall->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        aj::Text(c, L"Padrão", D2D1::RectF(dx - 40, t.bottom + 10, dx + 40, t.bottom + 24), g_tfSmall, c.text2);
        g_tfSmall->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    }
    // button: white circle with shadow, like on Mac
    c.br->SetColor(D2D1::ColorF(0, 0, 0, g_dark ? 0.45f : 0.18f));
    c.dc->FillEllipse(D2D1::Ellipse({ kx, cy + 0.6f }, 9.6f, 9.6f), c.br);
    c.br->SetColor(g_dark ? D2D1::ColorF(0.85f, 0.85f, 0.86f, 1) : D2D1::ColorF(1, 1, 1, 1));
    c.dc->FillEllipse(D2D1::Ellipse({ kx, cy }, 9, 9), c.br);
    auto end = [&](const std::wstring& s, bool left) {
        if (s.empty()) return;
        bool glyph = s[0] >= 0xE000;
        float w = glyph ? 22 : TextWidth(s, g_tfSmall) + 10;
        float top = cy - 19, bottom = cy + 19;  // end labels at rail height
        D2D1_RECT_F rr = left ? D2D1::RectF(t.left - w - 2, top, t.left - 6, bottom) : D2D1::RectF(t.right + 8, top, t.right + w + 2, bottom);
        if (glyph) aj::Text(c, s, rr, g_tfGlyphSmall, c.text2);
        else {
            g_tfSmall->SetTextAlignment(left ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING);
            aj::Text(c, s, rr, g_tfSmall, c.text2);
            g_tfSmall->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        }
    };
    end(r.minGlyph, true);
    end(r.maxGlyph, false);
}

std::wstring RowKey(int g, int r) { return g_page.title + L"#" + std::to_wstring(g) + L"#" + std::to_wstring(r); }

void DrawRow(aj::Ctx& c, const aj::Row& r, D2D1_RECT_F rr, int gi, int ri) {
    float x = rr.left + 10;
    D2D1_COLOR_F text = c.text, text2 = c.text2;
    if (!r.enabled) { text.a *= 0.45f; text2.a *= 0.45f; }
    if (r.kind == aj::Kind::Custom) { if (r.draw) r.draw(c, rr); g_hits.push_back({ H_CUSTOM, rr, gi, ri }); return; }
    if (r.icon) {
        float cy = (rr.top + rr.bottom) / 2;
        if (!r.detail.empty()) cy = rr.top + 21;
        aj::Tile(c, D2D1::RectF(x, cy - 11, x + 22, cy + 11), r.icon, r.iconColor, SymbolFor(r.label));
        x += 32;
    }
    // area to the right (control), so the label does not go over
    float right = rr.right - 10;
    float cy = (rr.top + rr.bottom) / 2;
    switch (r.kind) {
    case aj::Kind::Toggle: {
        bool on = r.get ? r.get() : false;
        float t = 1;
        auto it = g_toggleAnim.find(RowKey(gi, ri));
        if (it != g_toggleAnim.end()) {
            float ms = (float)(GetTickCount() - it->second.first);
            if (g_tahoe) {  // Spring measured on macOS 26 Switch (guide, section 30): response 0.44 s, damping 0.74
                float s = ms / 1000.f, w0 = 2 * 3.14159265f / 0.44f, z = 0.74f, wd = w0 * std::sqrt(1 - z * z);
                t = 1 - std::exp(-z * w0 * s) * (std::cos(wd * s) + z * w0 / wd * std::sin(wd * s));
                if (ms >= 450) { t = 1; g_toggleAnim.erase(it); }
            } else {
                t = std::min(1.f, ms / 150.f);
                t = 1 - (1 - t) * (1 - t);
                if (t >= 1) g_toggleAnim.erase(it);
            }
        }
        DrawToggle(c, rr, on, t, r.enabled);
        g_hits.push_back({ H_TOGGLE, rr, gi, ri });
        right -= g_tahoe ? 50 : 40;
        break;
    }
    case aj::Kind::Popup: {
        std::wstring v = r.value ? r.value() : (r.getIdx && r.getIdx() >= 0 && r.getIdx() < (int)r.options.size() ? r.options[r.getIdx()] : L"");
        if (r.gg && !Leo()) {  // (Leopard: o pop-up Aqua, mais abaixo)
            // macOS 27 (Settings > Appearance, 2x): round button from 19.5 to 13.5 from the edge of the box, the value at 13 from it and the
            // bolinha de 16 a 8,5 do texto
            float sx = rr.right - 13.5f - 9.75f;
            c.br->SetColor(g_dark ? D2D1::ColorF(1, 1, 1, 0.10f) : D2D1::ColorF(0, 0, 0, 0.075f));
            c.dc->FillEllipse(D2D1::Ellipse({ sx, cy }, 9.75f, 9.75f), c.br);
            DrawUpDown(c, sx, cy, text);
            float w = TextWidth(v, g_tfBody), tx = sx - 9.75f - 13 - w;
            aj::Text(c, v, D2D1::RectF(tx, rr.top, sx - 9.75f - 13 + 2, rr.bottom), g_tfBody, text);
            float dx = tx - 8.5f - 8;
            if (r.dot) {
                D2D1_COLOR_F col = r.dot(r.getIdx ? r.getIdx() : 0);
                if (col.a < 0) {
                    D2D1_GRADIENT_STOP st[2] = { { 0, D2D1::ColorF(0.62f, 0.55f, 0.85f, 1) }, { 1, D2D1::ColorF(1.0f, 0.60f, 0.60f, 1) } };
                    ID2D1GradientStopCollection* gs = nullptr; ID2D1LinearGradientBrush* lb = nullptr;
                    if (SUCCEEDED(c.dc->CreateGradientStopCollection(st, 2, &gs)) &&
                        SUCCEEDED(c.dc->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({ dx - 8, cy }, { dx + 8, cy }), gs, &lb)))
                        c.dc->FillEllipse(D2D1::Ellipse({ dx, cy }, 8, 8), lb);
                    if (lb) lb->Release();
                    if (gs) gs->Release();
                } else { c.br->SetColor(col); c.dc->FillEllipse(D2D1::Ellipse({ dx, cy }, 8, 8), c.br); }
            }
            g_hits.push_back({ H_POPUP, D2D1::RectF(dx - 10, rr.top, rr.right - 8, rr.bottom), gi, ri });
            right = dx - 16;
            break;
        }
        if (Leo()) {
            float w = std::min(TextWidth(v, g_tfBody), 260.f);
            D2D1_RECT_F b = D2D1::RectF(right - w - 40, cy - 10, right + 6, cy + 10);
            c.br->SetColor(D2D1::ColorF(1, 1, 1, 0.6f));
            c.dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(b.left, b.top + 1, b.right, b.bottom + 1), 4, 4), c.br);
            LeoGel(c.dc, b, 4, false);
            D2D1_RECT_F cap = D2D1::RectF(b.right - 19, b.top, b.right, b.bottom);
            c.dc->PushAxisAlignedClip(cap, D2D1_ANTIALIAS_MODE_ALIASED);
            LeoGel(c.dc, b, 4, true);
            c.dc->PopAxisAlignedClip();
            c.br->SetColor(D2D1::ColorF(0, 0, 0, 0.40f));
            c.dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(b.left + 0.5f, b.top + 0.5f, b.right - 0.5f, b.bottom - 0.5f), 3.5f, 3.5f), c.br, 1);
            c.br->SetColor(D2D1::ColorF(0.12f, 0.27f, 0.58f, 0.7f));
            c.dc->DrawLine({ cap.left + 0.5f, b.top + 1 }, { cap.left + 0.5f, b.bottom - 1 }, c.br, 1);
            DrawUpDown(c, (cap.left + cap.right) / 2, cy, D2D1::ColorF(1, 1, 1, 1));
            aj::Text(c, v, D2D1::RectF(b.left + 9, b.top, cap.left - 4, b.bottom), g_tfBody, D2D1::ColorF(0, 0, 0, 0.9f));
            g_hits.push_back({ H_POPUP, b, gi, ri });
            right = b.left - 4;
            break;
        }
        if (g_tahoe) {  // Tahoe: ⌃⌄ in a gray circle
            c.br->SetColor(g_dark ? D2D1::ColorF(1, 1, 1, 0.10f) : D2D1::ColorF(0, 0, 0, 0.06f));
            c.dc->FillEllipse(D2D1::Ellipse({ right - 4, cy }, 10, 10), c.br);
            DrawUpDown(c, right - 4, cy, text);
        } else DrawUpDown(c, right - 4, cy, text2);
        float w = TextWidth(v, g_tfBody);
        g_tfBody->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
        float gap = g_tahoe ? 6 : 0;  // the circle is wider than the arrows
        aj::Text(c, v, D2D1::RectF(right - 16 - gap - std::min(w, 260.f) - 2, rr.top, right - 14 - gap, rr.bottom), g_tfBody, text);
        g_tfBody->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        g_hits.push_back({ H_POPUP, D2D1::RectF(right - 30 - w, rr.top, right + 6, rr.bottom), gi, ri });
        right -= 30 + w;
        break;
    }
    case aj::Kind::Slider: {
        DrawSlider(c, r, rr);
        D2D1_RECT_F t = SliderTrack(r, rr);
        g_hits.push_back({ H_SLIDER, D2D1::RectF(t.left - 10, rr.top, t.right + 10, rr.bottom), gi, ri });
        right = t.left - 30;
        break;
    }
    case aj::Kind::Link: {
        DrawChevronRight(c, right - 3, cy, c.text3);
        std::wstring v = r.value ? r.value() : L"";
        if (!v.empty()) {
            g_tfBody->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
            aj::Text(c, v, D2D1::RectF(rr.left + 160, rr.top, right - 16, rr.bottom), g_tfBody, text2);
            g_tfBody->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            right -= TextWidth(v, g_tfBody) + 10;
        }
        g_hits.push_back({ H_LINK, rr, gi, ri });
        right -= 20;
        break;
    }
    case aj::Kind::Button: {
        D2D1_RECT_F b = ButtonRect(r.button, right, cy);
        DrawButton(c, b, r.button, r.enabled);
        g_hits.push_back({ H_BUTTON, b, gi, ri });
        right = b.left - 10;
        break;
    }
    case aj::Kind::Value: {
        std::wstring v = r.value ? r.value() : L"";
        if (!v.empty()) {
            g_tfBody->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
            float w = std::min(TextWidth(v, g_tfBody), (rr.right - rr.left) * 0.62f);
            aj::Text(c, v, D2D1::RectF(right - w - 1, rr.top, right, rr.bottom), g_tfBody, text2);
            g_tfBody->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            right -= w + 12;
        }
        if (r.click) g_hits.push_back({ H_ROW, rr, gi, ri });
        break;
    }
    default: break;
    }
    if (r.detail.empty()) aj::Text(c, r.label, D2D1::RectF(x, rr.top, std::max(right, x + 40), r.kind == aj::Kind::Slider && r.hasDef ? rr.top + ROW_H : rr.bottom), g_tfBody, text);
    else {
        aj::Text(c, r.label, D2D1::RectF(x, rr.top + 10, std::max(right, x + 40), rr.top + 28), g_tfBody, text);
        float h = TextHeight(r.detail, g_tfSmall, right - x);
        g_tfSmall->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
        aj::Text(c, r.detail, D2D1::RectF(x, rr.top + 29, right, rr.top + 29 + h + 2), g_tfSmall, text2);
        g_tfSmall->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
}

// ================= Barra lateral
float SideRowsTop() { return ACCOUNT_Y + ACCOUNT_H + 10; }

void DrawLights(aj::Ctx& c) {
    static const D2D1_COLOR_F on_c[3] = { D2D1::ColorF(1.0f, 0.373f, 0.341f), D2D1::ColorF(0.996f, 0.737f, 0.18f), D2D1::ColorF(0.157f, 0.784f, 0.251f) }; const D2D1_COLOR_F* on = semaforo::Pick(on_c, semaforo::FILL);
    for (int k = 0; k < 3; k++) {
        D2D1_POINT_2F p{ 23 + k * 23.f, 25 };  // Design pattern: 14 pt, 23 between centers
        bool lit = g_winActive || g_hoverLights;
        c.br->SetColor(lit ? on[k] : (g_dark ? D2D1::ColorF(1, 1, 1, 0.18f) : D2D1::ColorF(0, 0, 0, 0.16f)));
        c.dc->FillEllipse(D2D1::Ellipse(p, 7, 7), c.br);
        semaforo::Gloss(c.dc, p, 7, c.br);
        c.br->SetColor(D2D1::ColorF(0, 0, 0, 0.14f));
        c.dc->DrawEllipse(D2D1::Ellipse(p, 6.75f, 6.75f), c.br, 0.5f);
        g_hits.push_back({ H_LIGHT, D2D1::RectF(p.x - 9, p.y - 9, p.x + 9, p.y + 9), k });
        if (!lit) continue;  // active window: the × of the close button is visible without the mouse on top (request: the X in the corner)
        c.br->SetColor(D2D1::ColorF(0, 0, 0, 0.55f));
        float a = 2.6f;
        if (k == 0) { Line(c.dc, c.br, p.x - a, p.y - a, p.x + a, p.y + a, 1.2f); Line(c.dc, c.br, p.x - a, p.y + a, p.x + a, p.y - a, 1.2f); }
        else if (k == 1) Line(c.dc, c.br, p.x - 3.2f, p.y, p.x + 3.2f, p.y, 1.3f);
        else { Line(c.dc, c.br, p.x - 3.2f, p.y, p.x + 3.2f, p.y, 1.3f); Line(c.dc, c.br, p.x, p.y - 3.2f, p.x, p.y + 3.2f, 1.3f); }
    }
}

void DrawSearch(aj::Ctx& c, const Pal& pal) {
    D2D1_RECT_F sr = Golden() ? D2D1::RectF(10, SEARCH_Y - 1, SIDE_W - 10, SEARCH_Y + SEARCH_H) :
                     g_tahoe ? D2D1::RectF(15, SEARCH_Y - 2, SIDE_W - 9, SEARCH_Y + SEARCH_H + 2) : D2D1::RectF(10, SEARCH_Y, SIDE_W - 10, SEARCH_Y + SEARCH_H);
    float srR = g_tahoe ? (sr.bottom - sr.top) / 2 : 6;  // Tahoe: capsule search
    if (g_tahoe) {
        // Tahoe: the search floats over the list (which scrolls beneath it, out of focus): translucent capsule with
        // sombra fraca e contorno de luz, como os controles de vidro
        for (int k = 3; k >= 1; k--) {
            c.br->SetColor(D2D1::ColorF(0, 0, 0, g_dark ? 0.05f : 0.025f));
            c.dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(sr.left - k * 0.5f, sr.top + k * 0.5f, sr.right + k * 0.5f, sr.bottom + k), srR + k * 0.5f, srR + k * 0.5f), c.br);
        }
        c.br->SetColor(g_dark ? D2D1::ColorF(0.30f, 0.30f, 0.32f, 0.55f) : D2D1::ColorF(0.90f, 0.90f, 0.92f, 0.62f));
        c.dc->FillRoundedRectangle(D2D1::RoundedRect(sr, srR, srR), c.br);
        c.br->SetColor(g_dark ? D2D1::ColorF(1, 1, 1, 0.12f) : D2D1::ColorF(1, 1, 1, 0.75f));
        c.dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(sr.left + 0.5f, sr.top + 0.5f, sr.right - 0.5f, sr.bottom - 0.5f), srR - 0.5f, srR - 0.5f), c.br, 1);
    } else {
    c.br->SetColor(g_dark ? D2D1::ColorF(1, 1, 1, 0.07f) : D2D1::ColorF(0, 0, 0, 0.055f));
    c.dc->FillRoundedRectangle(D2D1::RoundedRect(sr, srR, srR), c.br);
    }
    if (g_searchFocus) {
        c.br->SetColor(D2D1::ColorF(c.accent.r, c.accent.g, c.accent.b, 0.55f));
        c.dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(sr.left - 1.5f, sr.top - 1.5f, sr.right + 1.5f, sr.bottom + 1.5f), srR + 1.5f, srR + 1.5f), c.br, 3);
    }
    c.br->SetColor(pal.text2);
    if (!simbolo::Draw(c.dc, L"magnifyingglass", D2D1::RectF(sr.left + 8, sr.top + 8, sr.left + 20, sr.bottom - 8), c.br))
        aj::Text(c, std::wstring(1, (wchar_t)0xE721), D2D1::RectF(sr.left + 4, sr.top, sr.left + 24, sr.bottom), g_tfGlyphSmall, pal.text2);
    D2D1_RECT_F tr = D2D1::RectF(sr.left + 26, sr.top, sr.right - 8, sr.bottom);
    if (g_search.text.empty() && !g_searchFocus) aj::Text(c, L"Buscar", tr, g_tfBody, pal.text3);
    else {
        ID2D1SolidColorBrush* sel = nullptr; c.dc->CreateSolidColorBrush(D2D1::ColorF(c.accent.r, c.accent.g, c.accent.b, 0.35f), &sel);
        c.br->SetColor(pal.text);
        bool caret = g_searchFocus && ((GetTickCount() - g_caretAt) / 530) % 2 == 0;
        g_search.Draw(c.dc, g_tfBody, tr, c.br, sel, c.br, caret, false);
        if (sel) sel->Release();
    }
    g_hits.push_back({ H_SEARCH, sr });
}

void DrawSidebar(aj::Ctx& c, const Pal& pal, float H) {
    // Tahoe: List scrolls below window and search buttons (blurred scroll border)
    ID2D1DeviceContext* mainDc = c.dc;
    ID2D1DeviceContext* sdc = g_tahoe ? tahoe::SceneBegin(mainDc, 1, ClientDip(), g_dpi) : nullptr;
    D2D1_RECT_F panel = Golden() ? D2D1::RectF(0, 0, SIDE_W - 0.5f, H) : PanelRect(H);
    { static int n; if (g_tahoe && !sdc && n++ < 3) Log(L"tahoe: cena da barra lateral indisponível (%ls)", tahoe::SceneError()); }
    if (!sdc) { DrawLights(c); DrawSearch(c, pal); }
    else c.dc = sdc;
    c.dc->PushAxisAlignedClip(D2D1::RectF(0, sdc ? panel.top : SEARCH_Y + SEARCH_H + 6, SIDE_W, H - (g_tahoe && !Golden() ? 9 : 0)), D2D1_ANTIALIAS_MODE_ALIASED);
    float y = ACCOUNT_Y - g_sideScroll;
    auto& items = SidebarItems();
    // account (at the top as "Sign in with your Apple Account")
    if (g_search.text.empty()) {
        const sys::Info& inf = sys::About();
        D2D1_RECT_F ar = D2D1::RectF(10, y, SIDE_W - 10, y + ACCOUNT_H);
        bool selAcc = g_histAt >= 0 && g_hist[g_histAt].side == -1;
        (void)selAcc;
        D2D1_POINT_2F m{ 30, y + ACCOUNT_H / 2 };
        if (ID2D1Bitmap* pic = sys::AccountPicture()) {
            ID2D1EllipseGeometry* eg = nullptr;
            ID2D1Factory* f = nullptr; c.dc->GetFactory(&f);
            f->CreateEllipseGeometry(D2D1::Ellipse(m, 17, 17), &eg);
            c.dc->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), eg), nullptr);
            c.dc->DrawBitmap(pic, D2D1::RectF(m.x - 17, m.y - 17, m.x + 17, m.y + 17), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
            c.dc->PopLayer();
            eg->Release(); f->Release();
        } else {
            c.br->SetColor(g_dark ? D2D1::ColorF(0.55f, 0.55f, 0.58f, 1) : D2D1::ColorF(0.62f, 0.62f, 0.65f, 1));
            c.dc->FillEllipse(D2D1::Ellipse(m, 17, 17), c.br);
            aj::Text(c, std::wstring(1, (wchar_t)0xE77B), D2D1::RectF(m.x - 17, m.y - 17, m.x + 17, m.y + 17), g_tfGlyph, D2D1::ColorF(1, 1, 1, 1));
        }
        aj::Text(c, inf.fullName, D2D1::RectF(54, y + 8, SIDE_W - 12, y + 26), g_tfBold, pal.text);
        aj::Text(c, L"Conta do Windows", D2D1::RectF(54, y + 25, SIDE_W - 12, y + 41), g_tfBody, pal.text2);
        g_hits.push_back({ H_ACCOUNT, ar });
        y += ACCOUNT_H + 10;
    } else y = SEARCH_Y + SEARCH_H + 14 - g_sideScroll;

    int cur = g_histAt >= 0 ? g_hist[g_histAt].side : -1;
    int lastGroup = -100;
    for (int i : g_sideVisible) {
        auto& it = items[i];
        if (g_search.text.empty() && lastGroup != -100 && it.group != lastGroup) y += SIDE_GAP;
        lastGroup = it.group;
        D2D1_RECT_F rr = g_tahoe && !Golden() ? D2D1::RectF(13, y, SIDE_W - 8, y + SIDE_ROW) : D2D1::RectF(10, y, SIDE_W - 10, y + SIDE_ROW);
        bool sel = i == cur;
        float selR = Golden() ? 8.f : g_tahoe ? 9.f : 6.f;
        if (sel && Leo()) {
            D2D1_RECT_F full = D2D1::RectF(0, rr.top, SIDE_W, rr.bottom);
            LeoFill(c.dc, full, 0, { { 0, g_winActive ? D2D1::ColorF(0.43f, 0.60f, 0.85f, 1) : D2D1::ColorF(0.68f, 0.68f, 0.70f, 1) },
                                     { 1, g_winActive ? D2D1::ColorF(0.24f, 0.44f, 0.76f, 1) : D2D1::ColorF(0.53f, 0.53f, 0.55f, 1) } });
            c.br->SetColor(g_winActive ? D2D1::ColorF(0.33f, 0.52f, 0.80f, 1) : D2D1::ColorF(0.60f, 0.60f, 0.62f, 1));
            c.dc->FillRectangle(D2D1::RectF(0, full.top, SIDE_W, full.top + 1), c.br);
        } else
        if (sel) { c.br->SetColor(pal.sideSel); c.dc->FillRoundedRectangle(D2D1::RoundedRect(rr, selR, selR), c.br); }

        g_tileBare = true;
        {   // centered on the line (28 on Sequoia, 32 on Tahoe: the icon was 2 px above the name, issue #259)
            float ty = y + (SIDE_ROW - 20) / 2;
            aj::Tile(c, D2D1::RectF(14, ty, 34, ty + 20), it.glyph, it.color, SymbolFor(it.name));
        }
        g_tileBare = false;
        aj::Text(c, it.name, D2D1::RectF(42, y, SIDE_W - 14, y + SIDE_ROW), g_tfSide, sel ? pal.sideSelText : pal.text);
        g_hits.push_back({ H_SIDE, rr, i });
        y += SIDE_ROW;
    }
    g_sideH = y + g_sideScroll + 12 - ACCOUNT_Y;
    c.dc->PopAxisAlignedClip();
    if (sdc) {
        tahoe::SceneEnd(1);
        c.dc = mainDc;
        tahoe::SceneDraw(mainDc, 1, panel, SEARCH_Y + SEARCH_H + 12 - panel.top);
        DrawLights(c);
        DrawSearch(c, pal);
    }
}

// ================= Sheet
D2D1_RECT_F SheetRect() {
    auto s = ClientDip();
    float w = 300, h = g_sheet.message.empty() ? 150 : 180;
    float cx = SIDE_W + (s.width - SIDE_W) / 2;
    return D2D1::RectF(cx - w / 2, TOOL_H, cx + w / 2, TOOL_H + h);
}

void DrawSheet(aj::Ctx& c, const Pal& pal) {
    auto s = ClientDip();
    c.br->SetColor(D2D1::ColorF(0, 0, 0, 0.18f));
    c.dc->FillRectangle(D2D1::RectF(0, 0, s.width, s.height), c.br);
    D2D1_RECT_F r = SheetRect();
    for (int k = 6; k > 0; k--) {
        c.br->SetColor(D2D1::ColorF(0, 0, 0, 0.035f));
        c.dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(r.left - k, r.top - k + 4, r.right + k, r.bottom + k + 4), 12.f + k, 12.f + k), c.br);
    }
    c.br->SetColor(g_dark ? D2D1::ColorF(0.17f, 0.17f, 0.18f, 1) : D2D1::ColorF(0.96f, 0.96f, 0.96f, 1));
    c.dc->FillRoundedRectangle(D2D1::RoundedRect(r, 12, 12), c.br);
    c.br->SetColor(pal.groupLine);
    c.dc->DrawRoundedRectangle(D2D1::RoundedRect(r, 12, 12), c.br, 1);
    float y = r.top + 18;
    aj::Text(c, g_sheet.title, D2D1::RectF(r.left + 20, y, r.right - 20, y + 18), g_tfBold, pal.text);
    y += 22;
    if (!g_sheet.message.empty()) {
        g_tfSmall->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
        aj::Text(c, g_sheet.message, D2D1::RectF(r.left + 20, y, r.right - 20, y + 30), g_tfSmall, pal.text2);
        g_tfSmall->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        y += 30;
    }
    D2D1_RECT_F fr = D2D1::RectF(r.left + 20, y + 4, r.right - 20, y + 28);
    c.br->SetColor(g_dark ? D2D1::ColorF(1, 1, 1, 0.08f) : D2D1::ColorF(1, 1, 1, 1));
    c.dc->FillRoundedRectangle(D2D1::RoundedRect(fr, 5, 5), c.br);
    c.br->SetColor(D2D1::ColorF(c.accent.r, c.accent.g, c.accent.b, 0.6f));
    c.dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(fr.left - 1, fr.top - 1, fr.right + 1, fr.bottom + 1), 6, 6), c.br, 2.5f);
    TextField shown = g_sheet.field;
    if (g_sheet.password) { shown.text = std::wstring(g_sheet.field.text.size(), L'•'); }
    ID2D1SolidColorBrush* sel = nullptr; c.dc->CreateSolidColorBrush(D2D1::ColorF(c.accent.r, c.accent.g, c.accent.b, 0.35f), &sel);
    c.br->SetColor(pal.text);
    bool caret = ((GetTickCount() - g_caretAt) / 530) % 2 == 0;
    shown.Draw(c.dc, g_tfBody, D2D1::RectF(fr.left + 6, fr.top, fr.right - 6, fr.bottom), c.br, sel, c.br, caret, false);
    if (sel) sel->Release();
    g_hits.push_back({ H_SHEET_FIELD, fr });
    float by = r.bottom - 20;
    D2D1_RECT_F ok = ButtonRect(g_sheet.okLabel, r.right - 20, by - 11);
    D2D1_RECT_F cancel = ButtonRect(L"Cancelar", ok.left - 10, by - 11);
    DrawButton(c, cancel, L"Cancelar", true);
    DrawButton(c, ok, g_sheet.okLabel, true, true);
    g_hits.push_back({ H_SHEET_CANCEL, cancel });
    g_hits.push_back({ H_SHEET_OK, ok });
}

// ================= Mac OS X Leopard: 10.5 System Preferences
// Theme's own design (no Sequoia/Tahoe): gray window 232 without sidebar; "unified" metal bar with
// the title on the top line and, below, ◀ ▶ segmented, "Show All" and the pill search. "Show All" is the
// grid of striped panels by category (Personal, Hardware, Internet and Network, System) with 10.5 icons
// (icones\leopard\pref <id>.png); each panel is a form: label aligned to the right with a colon, the control to the right
// right of it (Aqua popup, checkbox to the left of the text, pill button) and engraved lines between the groups.
// The data (pages, lines, what each control does) is the same as always (pages.cpp).
const int H_SHOWALL = 1000;  // setting the "Show All" button (outside the enum so as not to affect other themes)
struct LeoCat { const wchar_t* name; std::vector<std::wstring> ids; };
const std::vector<LeoCat>& LeoCats() {
    static const std::vector<LeoCat> cats = {
        { L"Pessoal", { L"aparencia", L"fundo", L"protetor", L"dock", L"central", L"ilha", L"geral", L"spotlight" } },
        { L"Hardware", { L"telas", L"som", L"energia", L"teclado", L"mouse", L"trackpad", L"impressoras", L"bluetooth" } },
        { L"Internet e Rede", { L"rede", L"wifi", L"contas", L"nuvem", L"jogos" } },
        { L"Sistema", { L"usuarios", L"privacidade", L"senha", L"bloqueio", L"acessibilidade", L"inteligencia", L"notificacoes", L"foco", L"tempo", L"experimental" } },
    };
    return cats;
}
IDWriteTextFormat* LeoFmt(float size, bool bold, DWRITE_TEXT_ALIGNMENT a, bool wrap = false) {
    // Lucida Grande on Mac; on Windows, Lucida Sans Unicode (the same original design)
    IDWriteTextFormat* f = Format(L"Lucida Sans Unicode", size, bold ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL, a);
    if (f && wrap) { f->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP); f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR); }
    return f;
}
IDWriteTextFormat *g_lf, *g_lfR, *g_lfB, *g_lfS, *g_lfSC, *g_lfT;
void LeoFormats() {
    if (g_lf) return;
    g_lf = LeoFmt(13, false, DWRITE_TEXT_ALIGNMENT_LEADING);
    g_lfR = LeoFmt(13, false, DWRITE_TEXT_ALIGNMENT_TRAILING);
    g_lfB = LeoFmt(12, true, DWRITE_TEXT_ALIGNMENT_LEADING);
    g_lfS = LeoFmt(11, false, DWRITE_TEXT_ALIGNMENT_LEADING, true);
    g_lfSC = LeoFmt(11, false, DWRITE_TEXT_ALIGNMENT_CENTER, true);
    g_lfT = LeoFmt(13, false, DWRITE_TEXT_ALIGNMENT_CENTER);
}
std::wstring LeoIconPath(const std::wstring& id) {
    static std::wstring dir;
    if (dir.empty()) {
        wchar_t exe[MAX_PATH] = {}; GetModuleFileNameW(nullptr, exe, MAX_PATH);
        std::wstring p = exe; p = p.substr(0, p.find_last_of(L'\\')); p = p.substr(0, p.find_last_of(L'\\'));  // bin\ -> installation
        dir = p + L"\\icones\\leopard\\pref ";
    }
    std::wstring f = dir + id + L".png";
    return GetFileAttributesW(f.c_str()) != INVALID_FILE_ATTRIBUTES ? f : dir + L"geral.png";
}
// text with white relief 1 px below (texts on metal and gray from 10.5)
void LeoText(aj::Ctx& c, const std::wstring& s, D2D1_RECT_F r, IDWriteTextFormat* f, D2D1_COLOR_F col, bool emboss = true) {
    if (emboss) aj::Text(c, s, D2D1::RectF(r.left, r.top + 1, r.right, r.bottom + 1), f, D2D1::ColorF(1, 1, 1, 0.55f));
    aj::Text(c, s, r, f, col);
}
// Aqua pill (pearly regular button; blue gel standard/tight)
void LeoPill(aj::Ctx& c, D2D1_RECT_F b, const std::wstring& label, bool enabled, bool blue = false) {
    float rad = (b.bottom - b.top) / 2;
    c.br->SetColor(D2D1::ColorF(1, 1, 1, 0.6f));
    c.dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(b.left, b.top + 1, b.right, b.bottom + 1), rad, rad), c.br);
    LeoGel(c.dc, b, rad, blue);
    c.br->SetColor(blue ? D2D1::ColorF(0.12f, 0.27f, 0.58f, 0.9f) : D2D1::ColorF(0, 0, 0, 0.42f));
    c.dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(b.left + 0.5f, b.top + 0.5f, b.right - 0.5f, b.bottom - 0.5f), rad - 0.5f, rad - 0.5f), c.br, 1);
    g_lfT->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    aj::Text(c, label, b, g_lfT, D2D1::ColorF(0, 0, 0, enabled ? 0.9f : 0.35f));
}
float LeoDetailH(const aj::Row& r, float w) { return r.detail.empty() ? 0 : TextHeight(r.detail, g_lfS, w) + 6; }
float LeoRowH(const aj::Row& r, float colW) {
    if (r.kind == aj::Kind::Custom) return r.height > 0 ? r.height : 40;
    float base = r.kind == aj::Kind::Toggle ? 24.f : 30.f;
    return base + LeoDetailH(r, colW - (r.kind == aj::Kind::Toggle ? 20 : 0));
}
void LeoRow(aj::Ctx& c, const aj::Row& r, D2D1_RECT_F rr, float x0, float colX, int gi, int ri) {
    D2D1_COLOR_F ink = D2D1::ColorF(0, 0, 0, r.enabled ? 0.88f : 0.35f), gray = D2D1::ColorF(0, 0, 0, r.enabled ? 0.55f : 0.30f);
    if (r.kind == aj::Kind::Custom) { if (r.draw) r.draw(c, rr); g_hits.push_back({ H_CUSTOM, rr, gi, ri }); return; }
    float cy = rr.top + 13;
    auto rightLabel = [&] {
        if (r.label.empty()) return;
        LeoText(c, Tr(r.label) + L":", D2D1::RectF(x0, cy - 10, colX - 6, cy + 10), g_lfR, ink, false);
    };
    auto detail = [&](float dx) {
        if (r.detail.empty()) return;
        float h = LeoDetailH(r, rr.right - dx);
        aj::Text(c, r.detail, D2D1::RectF(dx, rr.top + 25, rr.right, rr.top + 25 + h), g_lfS, gray);
    };
    switch (r.kind) {
    case aj::Kind::Toggle: {
        bool on = r.get ? r.get() : false;
        D2D1_RECT_F b = D2D1::RectF(colX, cy - 7, colX + 14, cy + 7);
        interruptor::Caixa(c.dc, b, on, g_dark, r.enabled);
        LeoText(c, Tr(r.label), D2D1::RectF(colX + 20, cy - 10, rr.right, cy + 10), g_lf, ink, false);
        detail(colX + 20);
        g_hits.push_back({ H_TOGGLE, D2D1::RectF(colX - 4, rr.top, std::min(rr.right, colX + 30 + TextWidth(Tr(r.label), g_lf)), rr.top + 26), gi, ri });
        return;
    }
    case aj::Kind::Popup: {
        rightLabel();
        std::wstring v = r.value ? r.value() : (r.getIdx && r.getIdx() >= 0 && r.getIdx() < (int)r.options.size() ? r.options[r.getIdx()] : L"");
        if (!v.empty() && v[0] == L'!') v = v.substr(1);
        v = Tr(v);
        float w = std::max(120.f, std::min(TextWidth(v, g_lf), 300.f) + 46);
        D2D1_RECT_F b = D2D1::RectF(colX, cy - 10, colX + w, cy + 10);
        c.br->SetColor(D2D1::ColorF(1, 1, 1, 0.6f));
        c.dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(b.left, b.top + 1, b.right, b.bottom + 1), 4, 4), c.br);
        LeoGel(c.dc, b, 4, false);
        D2D1_RECT_F cap = D2D1::RectF(b.right - 19, b.top, b.right, b.bottom);
        c.dc->PushAxisAlignedClip(cap, D2D1_ANTIALIAS_MODE_ALIASED);
        LeoGel(c.dc, b, 4, true);
        c.dc->PopAxisAlignedClip();
        c.br->SetColor(D2D1::ColorF(0, 0, 0, 0.42f));
        c.dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(b.left + 0.5f, b.top + 0.5f, b.right - 0.5f, b.bottom - 0.5f), 3.5f, 3.5f), c.br, 1);
        c.br->SetColor(D2D1::ColorF(0.12f, 0.27f, 0.58f, 0.7f));
        c.dc->DrawLine({ cap.left + 0.5f, b.top + 1 }, { cap.left + 0.5f, b.bottom - 1 }, c.br, 1);
        float ax = (cap.left + cap.right) / 2;  // the little white arrows ▲▼
        c.br->SetColor(D2D1::ColorF(1, 1, 1, 1));
        ID2D1Factory* fac = nullptr; c.dc->GetFactory(&fac);
        for (int k = 0; k < 2 && fac; k++) {
            ID2D1PathGeometry* g = nullptr;
            if (FAILED(fac->CreatePathGeometry(&g))) break;
            ID2D1GeometrySink* sk = nullptr;
            if (SUCCEEDED(g->Open(&sk))) {
                float sgn = k ? 1.f : -1.f, ty = cy + sgn * 1.5f;
                sk->BeginFigure({ ax - 3.5f, ty }, D2D1_FIGURE_BEGIN_FILLED);
                sk->AddLine({ ax + 3.5f, ty }); sk->AddLine({ ax, ty + sgn * 4 });
                sk->EndFigure(D2D1_FIGURE_END_CLOSED); sk->Close(); sk->Release();
                c.dc->FillGeometry(g, c.br);
            }
            g->Release();
        }
        if (fac) fac->Release();
        aj::Text(c, v, D2D1::RectF(b.left + 9, b.top, cap.left - 4, b.bottom), g_lf, ink);
        detail(colX);
        g_hits.push_back({ H_POPUP, b, gi, ri });
        return;
    }
    case aj::Kind::Button: {
        rightLabel();
        float w = std::max(80.f, TextWidth(Tr(r.button), g_lfT) + 30);
        D2D1_RECT_F b = D2D1::RectF(colX, cy - 10, colX + w, cy + 10);
        LeoPill(c, b, Tr(r.button), r.enabled);
        detail(colX);
        g_hits.push_back({ H_BUTTON, b, gi, ri });
        return;
    }
    case aj::Kind::Link: {  // opens a panel/sheet: "Name…" button
        std::wstring t = Tr(r.label) + L"…";
        float w = std::max(80.f, TextWidth(t, g_lfT) + 30);
        D2D1_RECT_F b = D2D1::RectF(colX, cy - 10, colX + w, cy + 10);
        LeoPill(c, b, t, r.enabled);
        std::wstring v = r.value ? r.value() : L"";
        if (!v.empty()) aj::Text(c, v, D2D1::RectF(b.right + 10, cy - 10, rr.right, cy + 10), g_lf, gray);
        g_hits.push_back({ H_LINK, b, gi, ri });
        return;
    }
    case aj::Kind::Value: {
        rightLabel();
        std::wstring v = r.value ? r.value() : L"";
        aj::Text(c, v, D2D1::RectF(colX, cy - 10, rr.right, cy + 10), g_lf, ink);
        detail(colX);
        if (r.click) g_hits.push_back({ H_ROW, rr, gi, ri });
        return;
    }
    case aj::Kind::Slider: {
        rightLabel();
        float v = SliderValue(r);
        D2D1_RECT_F tr = D2D1::RectF(colX + 8, cy - 2.5f, std::min(rr.right - 20, colX + 268), cy + 2.5f);
        LeoFill(c.dc, tr, 2.5f, { { 0, D2D1::ColorF(0.55f, 0.55f, 0.55f, 1) }, { 1, D2D1::ColorF(0.82f, 0.82f, 0.82f, 1) } });
        c.br->SetColor(D2D1::ColorF(0, 0, 0, 0.30f));
        c.dc->DrawRoundedRectangle(D2D1::RoundedRect(tr, 2.5f, 2.5f), c.br, 0.8f);
        float kx = tr.left + v * (tr.right - tr.left);
        c.br->SetColor(D2D1::ColorF(0, 0, 0, 0.22f));
        c.dc->FillEllipse(D2D1::Ellipse({ kx, cy + 1.2f }, 8.2f, 8.2f), c.br);
        LeoGel(c.dc, D2D1::RectF(kx - 8, cy - 8, kx + 8, cy + 8), 8, false);
        c.br->SetColor(D2D1::ColorF(0, 0, 0, 0.42f));
        c.dc->DrawEllipse(D2D1::Ellipse({ kx, cy }, 7.5f, 7.5f), c.br, 1);
        if (!r.minGlyph.empty() && r.minGlyph[0] < 0xE000) aj::Text(c, r.minGlyph, D2D1::RectF(colX - 60, cy + 6, colX + 60, cy + 20), g_lfSC, gray);
        detail(colX);
        g_hits.push_back({ H_SLIDER, D2D1::RectF(tr.left - 10, cy - 10, tr.right + 10, cy + 10), gi, ri });  // SliderTo takes 10 on each side
        return;
    }
    default:
        rightLabel();
        return;
    }
}

void LeoShowAll(aj::Ctx& c, D2D1_SIZE_F s, float top) {
    auto& items = SidebarItems();
    std::wstring q = g_search.text;
    float y = top - RoloPx();
    int band = 0;
    for (auto& cat : LeoCats()) {
        std::vector<int> idx;
        for (auto& id : cat.ids) {
            int i = SidebarIndexFor(id);
            if (i < 0) continue;
            if (!q.empty() && std::find(g_sideVisible.begin(), g_sideVisible.end(), i) == g_sideVisible.end()) continue;
            idx.push_back(i);
        }
        if (idx.empty()) continue;
        const float PITCH = 84, ROWH = 82;
        int perRow = std::max(1, (int)((s.width - 24) / PITCH));
        int rows = ((int)idx.size() + perRow - 1) / perRow;
        float h = 24 + rows * ROWH + 6;
        // alternating bands (light gray /10.5 gray) with the thin line between them
        c.br->SetColor(band % 2 == 0 ? D2D1::ColorF(0.93f, 0.93f, 0.93f, 1) : D2D1::ColorF(0.87f, 0.87f, 0.87f, 1));
        c.dc->FillRectangle(D2D1::RectF(0, y, s.width, y + h), c.br);
        c.br->SetColor(D2D1::ColorF(0, 0, 0, 0.12f));
        c.dc->FillRectangle(D2D1::RectF(0, y + h - 1, s.width, y + h), c.br);
        LeoText(c, Tr(cat.name), D2D1::RectF(12, y + 4, s.width, y + 22), g_lfB, D2D1::ColorF(0, 0, 0, 0.75f));
        for (int k = 0; k < (int)idx.size(); k++) {
            int i = idx[k];
            float x = 14 + (k % perRow) * PITCH, iy = y + 24 + (k / perRow) * ROWH;
            if (ID2D1Bitmap* b = aj::BitmapFromFile(LeoIconPath(items[i].id), 64))  // PNG has a 10% margin: 40 to 32 design
                c.dc->DrawBitmap(b, D2D1::RectF(x + PITCH / 2 - 20, iy, x + PITCH / 2 + 20, iy + 40), 1, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            aj::Text(c, Tr(items[i].name), D2D1::RectF(x + 2, iy + 42, x + PITCH - 2, iy + ROWH), g_lfSC, D2D1::ColorF(0, 0, 0, 0.85f));
            g_hits.push_back({ H_SIDE, D2D1::RectF(x, iy, x + PITCH, iy + ROWH), i });
        }
        y += h;
        band++;
    }
    g_contentH = y + RoloPx() - top + 8;
}

void LeoPage(aj::Ctx& c, D2D1_SIZE_F s, float top) {
    float x0 = 20, x1 = s.width - 20, w = x1 - x0;
    float colX = x0 + std::max(170.f, w * 0.38f);
    float y = top + 18 - RoloPx();
    for (int gi = 0; gi < (int)g_page.groups.size(); gi++) {
        auto& g = g_page.groups[gi];
        if (g.rows.empty() && g.title.empty()) continue;
        if (gi > 0) {  // the engraved line between the groups (dark and the white thread underneath)
            y += 8;
            c.br->SetColor(D2D1::ColorF(0, 0, 0, 0.14f));
            c.dc->FillRectangle(D2D1::RectF(x0, y, x1, y + 1), c.br);
            c.br->SetColor(D2D1::ColorF(1, 1, 1, 0.7f));
            c.dc->FillRectangle(D2D1::RectF(x0, y + 1, x1, y + 2), c.br);
            y += 12;
        }
        if (!g.title.empty()) { LeoText(c, Tr(g.title), D2D1::RectF(x0, y, x1, y + 18), g_lfB, D2D1::ColorF(0, 0, 0, 0.8f)); y += 22; }
        if (!g.subtitle.empty()) {
            float th = TextHeight(g.subtitle, g_lfS, w);
            aj::Text(c, g.subtitle, D2D1::RectF(x0, y, x1, y + th + 2), g_lfS, D2D1::ColorF(0, 0, 0, 0.55f));
            y += th + 8;
        }
        for (int ri = 0; ri < (int)g.rows.size(); ri++) {
            auto& r = g.rows[ri];
            float rh = LeoRowH(r, x1 - colX);
            D2D1_RECT_F rr = D2D1::RectF(r.kind == aj::Kind::Custom ? x0 : x0, y, x1, y + rh);
            if (rr.bottom > top - 60 && rr.top < s.height + 60) LeoRow(c, r, rr, x0, colX, gi, ri);
            y += rh;
        }
    }
    g_contentH = y + RoloPx() - top + 20;
}

void RenderLeopard() {
    auto* dc = gfx::Begin(g_dpi);
    if (!dc) return;
    if (!g_round) {
        ID2D1Factory* f = nullptr; dc->GetFactory(&f);
        f->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND), nullptr, 0, &g_round);
        f->Release();
    }
    LeoFormats();
    dc->Clear(D2D1::ColorF(232 / 255.f, 232 / 255.f, 232 / 255.f, 1));
    Pal pal = Colors();
    ID2D1SolidColorBrush* br = nullptr;
    dc->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0), &br);
    aj::Ctx c{ dc, br, false, D2D1::ColorF(0, 0, 0, 0.88f), D2D1::ColorF(0, 0, 0, 0.55f), D2D1::ColorF(0, 0, 0, 0.30f), aj::Accent(),
               D2D1::ColorF(0, 0, 0, 0.12f), D2D1::ColorF(0, 0, 0, 0.04f), D2D1::ColorF(1, 1, 1, 1),
               g_lf, g_lfS, g_lfB, g_lfB, g_tfGlyph, g_tfGlyphSmall, g_lfT, g_lfSC, g_lfSC };
    g_hits.clear();
    auto s = ClientDip();
    const bool all = g_leoAll || !g_search.text.empty();
    dc->PushAxisAlignedClip(D2D1::RectF(0, TOOL_H, s.width, s.height), D2D1_ANTIALIAS_MODE_ALIASED);
    if (all) LeoShowAll(c, s, TOOL_H); else LeoPage(c, s, TOOL_H);
    dc->PopAxisAlignedClip();

    // "unified" bar: metal, title, window buttons and the tool row
    leopard::Metal(dc, D2D1::RectF(0, 0, s.width, TOOL_H), g_winActive, false, true);
    std::wstring title = all ? Tr(L"Preferências do Sistema") : Tr(g_page.title);
    LeoText(c, title, D2D1::RectF(80, 0, s.width - 80, 22), g_lfT, D2D1::ColorF(0, 0, 0, g_winActive ? 0.85f : 0.45f));
    for (int k = 0; k < 3; k++) {
        static const D2D1_COLOR_F on_c[3] = { D2D1::ColorF(1.0f, 0.373f, 0.341f), D2D1::ColorF(0.996f, 0.737f, 0.18f), D2D1::ColorF(0.157f, 0.784f, 0.251f) };
        const D2D1_COLOR_F* on = semaforo::Pick(on_c, semaforo::FILL);
        D2D1_POINT_2F p{ 14.5f + k * 21.f, 11 };
        br->SetColor(g_winActive || g_hoverLights ? on[k] : D2D1::ColorF(0.75f, 0.75f, 0.75f, 1));
        dc->FillEllipse(D2D1::Ellipse(p, 7, 7), br);
        semaforo::Gloss(dc, p, 7, br);
        g_hits.push_back({ H_LIGHT, D2D1::RectF(p.x - 9, p.y - 9, p.x + 9, p.y + 9), k });
        if (!(g_winActive || g_hoverLights)) continue;  // active window: the × of the close is shown (order: the X of the corner)
        br->SetColor(D2D1::ColorF(0, 0, 0, 0.6f));
        float a = 2.6f;
        if (k == 0) { Line(dc, br, p.x - a, p.y - a, p.x + a, p.y + a, 1.2f); Line(dc, br, p.x - a, p.y + a, p.x + a, p.y - a, 1.2f); }
        else if (k == 1) Line(dc, br, p.x - 3.2f, p.y, p.x + 3.2f, p.y, 1.3f);
        else { Line(dc, br, p.x - 3.2f, p.y, p.x + 3.2f, p.y, 1.3f); Line(dc, br, p.x, p.y - 3.2f, p.x, p.y + 3.2f, 1.3f); }
    }
    // ◀ ▶ segmented (clear metal frame)
    bool canBack = !all || g_histAt > 0, canFwd = g_histAt + 1 < (int)g_hist.size();
    D2D1_RECT_F seg = D2D1::RectF(10, 30, 62, 52);
    br->SetColor(D2D1::ColorF(1, 1, 1, 0.45f));
    dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(seg.left, seg.top + 1, seg.right, seg.bottom + 1), 4, 4), br);
    LeoFill(dc, seg, 4, { { 0, D2D1::ColorF(0.99f, 0.99f, 0.99f, 1) }, { 1, D2D1::ColorF(0.84f, 0.84f, 0.84f, 1) } });
    br->SetColor(D2D1::ColorF(0, 0, 0, 0.42f));
    dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(seg.left + 0.5f, seg.top + 0.5f, seg.right - 0.5f, seg.bottom - 0.5f), 3.5f, 3.5f), br, 1);
    br->SetColor(D2D1::ColorF(0, 0, 0, 0.30f));
    dc->DrawLine({ 36.5f, seg.top + 1 }, { 36.5f, seg.bottom - 1 }, br, 1);
    ID2D1Factory* fac = nullptr; dc->GetFactory(&fac);
    auto tri = [&](float cx, bool left, bool on) {
        ID2D1PathGeometry* g = nullptr;
        if (!fac || FAILED(fac->CreatePathGeometry(&g))) return;
        ID2D1GeometrySink* sk = nullptr;
        if (SUCCEEDED(g->Open(&sk))) {
            float d = left ? -1.f : 1.f, cy = 41;
            sk->BeginFigure({ cx + d * 3.5f, cy }, D2D1_FIGURE_BEGIN_FILLED);
            sk->AddLine({ cx - d * 3, cy - 4.5f }); sk->AddLine({ cx - d * 3, cy + 4.5f });
            sk->EndFigure(D2D1_FIGURE_END_CLOSED); sk->Close(); sk->Release();
            br->SetColor(D2D1::ColorF(0.18f, 0.18f, 0.19f, on ? 0.9f : 0.3f));
            dc->FillGeometry(g, br);
        }
        g->Release();
    };
    tri(23, true, canBack); tri(49, false, canFwd);
    if (fac) fac->Release();
    g_hits.push_back({ H_BACK, D2D1::RectF(10, 30, 36, 52) });
    g_hits.push_back({ H_FWD, D2D1::RectF(36, 30, 62, 52) });
    std::wstring sa = Tr(L"Mostrar Todos");
    D2D1_RECT_F sb = D2D1::RectF(70, 30, 70 + std::max(84.f, TextWidth(sa, g_lfT) + 26), 52);
    LeoPill(c, sb, sa, true);
    g_hits.push_back({ (HitKind)H_SHOWALL, sb });
    // search: white pill sunk with the magnifying glass; with focus, the blue ring
    D2D1_RECT_F sr = D2D1::RectF(s.width - 180, 31, s.width - 12, 51);
    float srR = (sr.bottom - sr.top) / 2;
    if (g_searchFocus) {
        br->SetColor(D2D1::ColorF(0.36f, 0.60f, 0.95f, 0.75f));
        dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(sr.left - 1.5f, sr.top - 1.5f, sr.right + 1.5f, sr.bottom + 1.5f), srR + 1.5f, srR + 1.5f), br, 3);
    }
    br->SetColor(D2D1::ColorF(1, 1, 1, 1));
    dc->FillRoundedRectangle(D2D1::RoundedRect(sr, srR, srR), br);
    LeoFill(dc, D2D1::RectF(sr.left + 1, sr.top + 1, sr.right - 1, sr.top + 5), 2, { { 0, D2D1::ColorF(0, 0, 0, 0.14f) }, { 1, D2D1::ColorF(0, 0, 0, 0) } });
    br->SetColor(D2D1::ColorF(0, 0, 0, 0.45f));
    dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(sr.left + 0.5f, sr.top + 0.5f, sr.right - 0.5f, sr.bottom - 0.5f), srR - 0.5f, srR - 0.5f), br, 1);
    br->SetColor(D2D1::ColorF(0.25f, 0.25f, 0.27f, 1));
    dc->DrawEllipse(D2D1::Ellipse({ sr.left + 13, (sr.top + sr.bottom) / 2 - 1 }, 4, 4), br, 1.5f);
    Line(dc, br, sr.left + 16, (sr.top + sr.bottom) / 2 + 2, sr.left + 19, (sr.top + sr.bottom) / 2 + 5, 1.8f);
    D2D1_RECT_F tr = D2D1::RectF(sr.left + 24, sr.top, sr.right - 8, sr.bottom);
    if (!g_search.text.empty() || g_searchFocus) {
        ID2D1SolidColorBrush* sel = nullptr; dc->CreateSolidColorBrush(D2D1::ColorF(0.36f, 0.60f, 0.95f, 0.35f), &sel);
        br->SetColor(D2D1::ColorF(0, 0, 0, 0.9f));
        bool caret = g_searchFocus && ((GetTickCount() - g_caretAt) / 530) % 2 == 0;
        g_search.Draw(dc, g_lf, tr, br, sel, br, caret, false);
        if (sel) sel->Release();
    }
    g_hits.push_back({ H_SEARCH, sr });
    if (g_sheet.open) { g_hits.clear(); DrawSheet(c, pal); }
    br->Release();
    gfx::End();
}

// ================= Quadro
void Render() {
    if (Leo()) { RenderLeopard(); return; }  // Mac OS X Leopard: 10.5 System Preferences (own design)
    auto* dc = gfx::Begin(g_dpi);
    if (!dc) return;
    if (!g_round) {
        ID2D1Factory* f = nullptr; dc->GetFactory(&f);
        f->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND), nullptr, 0, &g_round);
        f->Release();
    }
    dc->Clear(D2D1::ColorF(0, 0, 0, 0));
    Pal pal = Colors();
    ID2D1SolidColorBrush* br = nullptr;
    dc->CreateSolidColorBrush(pal.text, &br);
    aj::Ctx c{ dc, br, g_dark, pal.text, pal.text2, pal.text3, aj::Accent(), pal.line, pal.group, pal.control,
               g_tfBody, g_tfSmall, g_tfBold, g_tfTitle, g_tfGlyph, g_tfGlyphSmall, g_tfCenter, g_tfSmallCenter, g_tfSmallBoldCenter };
    g_hits.clear();
    auto s = ClientDip();

    // background: translucent sidebar (system acrylic) and opaque content
    float winR = g_tahoe ? tahoe::Radius(g_hwnd) : 0;
    bool winClip = g_tahoe && tahoe::PushWindowClip(dc, s, winR);
    if (Golden()) {
        // Golden Gate: Sidebar is a column of color filled to the brim (without the Tahoe's float glass)
        tahoe::SetPanel(g_hwnd, D2D1::RectF(0, 0, 0, 0), 0);
        br->SetColor(pal.side);
        dc->FillRectangle(D2D1::RectF(0, 0, SIDE_W, s.height), br);
        br->SetColor(pal.content);
        dc->FillRectangle(D2D1::RectF(SIDE_W, 0, s.width, s.height), br);
        br->SetColor(pal.divider);
        dc->FillRectangle(D2D1::RectF(SIDE_W - 0.5f, 0, SIDE_W, s.height), br);
    } else if (g_tahoe) {
        // Tahoe: composition glass covers the full window; the sidebar floats above it.
        tahoe::SetPanel(g_hwnd, D2D1::RectF(0, 0, s.width, s.height), winR);
        D2D1_COLOR_F film = pal.content;
        film.a = g_dark ? 0.34f : 0.38f;
        br->SetColor(film);
        dc->FillRectangle(D2D1::RectF(0, 0, s.width, s.height), br);
    } else {
    br->SetColor(pal.side);
    dc->FillRectangle(D2D1::RectF(0, 0, SIDE_W, s.height), br);
    br->SetColor(pal.content);
    dc->FillRectangle(D2D1::RectF(SIDE_W, 0, s.width, s.height), br);
    br->SetColor(pal.divider);
    dc->FillRectangle(D2D1::RectF(SIDE_W - 0.5f, 0, SIDE_W + 0.5f, s.height), br);
    }
    // Leopard: The top bar is the "unified" metal of 10.5, from edge to edge (the three buttons and the title above)
    if (!g_tahoe && tahoe::Leopard()) leopard::Metal(dc, D2D1::RectF(0, 0, s.width, TOOL_H), g_winActive, g_dark, true);

    // content
    // Golden Gate (macOS 27 appearance, 2x): boxes at 21 from the sidebar and 20.5 from the right, the first at 64.5 from the top
    float x0 = SIDE_W + (Golden() ? 21.f : PAD), x1 = s.width - (Golden() ? 20.5f : PAD), w = x1 - x0;
    // Tahoe: Content scrolls below Back/Next and Title (blurred scroll border), no opaque banner
    ID2D1DeviceContext* mainDc = dc;
    Marca(-1);
    ID2D1DeviceContext* cdc = g_tahoe ? tahoe::SceneBegin(mainDc, 0, s, g_dpi) : nullptr;
    if (cdc) { dc = cdc; c.dc = cdc; }
    const float clipTop = cdc ? 0.f : TOOL_H;
    dc->PushAxisAlignedClip(D2D1::RectF(SIDE_W + 0.5f, clipTop, s.width, s.height), D2D1_ANTIALIAS_MODE_ALIASED);
    float y = (Golden() ? 64.5f : TOOL_H + 6) - RoloPx();
    for (int gi = 0; gi < (int)g_page.groups.size(); gi++) {
        auto& g = g_page.groups[gi];
        if (Golden() && !g.title.empty() && g.subtitle.empty()) {
            // macOS 27: 57.5 between boxes, with the bold title centered 39.5 from the top box
            if (gi > 0) { aj::Text(c, g.title, D2D1::RectF(x0 + 10, y + 30.5f, x1 - 10, y + 48.5f), g_tfBold, pal.text); y += 57.5f; }
            else { aj::Text(c, g.title, D2D1::RectF(x0 + 10, y, x1 - 10, y + 18), g_tfBold, pal.text); y += 25; }
        } else {
        if (gi > 0) y += Golden() ? 10.5f : GROUP_GAP;
        float hh = HeaderHeight(g, w);
        if (hh > 0) {
            if (gi > 0) y += 10;
            float hy = y;
            if (!g.title.empty()) { aj::Text(c, g.title, D2D1::RectF(x0 + 10, hy, x1 - 10, hy + 18), g_tfBold, pal.text); hy += 18; }
            if (!g.subtitle.empty()) {
                float th = TextHeight(g.subtitle, g_tfSmall, w - 20);
                g_tfSmall->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
                aj::Text(c, g.subtitle, D2D1::RectF(x0 + 10, hy, x1 - 10, hy + th + 2), g_tfSmall, pal.text2);
                g_tfSmall->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            }
            y += hh;
        }
        }
        float gh = 0;
        for (auto& r : g.rows) gh += RowHeight(r, w);
        if (g.rows.empty()) continue;
        D2D1_RECT_F box = D2D1::RectF(x0, y, x1, y + gh);
        if (g.box && box.bottom > clipTop - 10 && box.top < s.height + 10) {
            br->SetColor(pal.group);
            dc->FillRoundedRectangle(D2D1::RoundedRect(box, GroupR(), GroupR()), br);
            if (!g_tahoe) {  // Tahoe: box just for tone, without contour
                br->SetColor(pal.groupLine);
                dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(box.left + 0.5f, box.top + 0.5f, box.right - 0.5f, box.bottom - 0.5f), GroupR(), GroupR()), br, 1);
            }
        }
        float ry = y;
        for (int ri = 0; ri < (int)g.rows.size(); ri++) {
            float rh = RowHeight(g.rows[ri], w);
            D2D1_RECT_F rr = D2D1::RectF(x0, ry, x1, ry + rh);
            if (rr.bottom > clipTop - 50 && rr.top < s.height + 50) {
                if (ri > 0 && g.box && !g.rows[ri].noLine) {
                    br->SetColor(pal.line);
                    dc->FillRectangle(D2D1::RectF(x0 + 10, ry - 0.5f, x1 - 10, ry + 0.5f), br);
                }
                DrawRow(c, g.rows[ri], rr, gi, ri);
            }
            ry += rh;
        }
        y += gh;
    }
    g_contentH = y + RoloPx() + 20 - TOOL_H;
    dc->PopAxisAlignedClip();
    Marca(0);
    if (cdc) {
        tahoe::SceneEnd(0);
        dc = mainDc; c.dc = mainDc;
        tahoe::SceneDraw(dc, 0, D2D1::RectF(SIDE_W + 0.5f, 0, s.width, s.height), TOOL_H + 10, D2D1::ColorF(pal.content.r, pal.content.g, pal.content.b, 0.42f));
        Marca(1);
    } else {
    // toolbar: arrows and title; line below when scrolling
    br->SetColor(pal.content);
    dc->FillRectangle(D2D1::RectF(SIDE_W + 0.5f, 0, s.width, TOOL_H), br);
    }
    // --- Close button (top-right, after toolbar) ---
    {
        float btnW = 12 * g_scale, btnH = 12 * g_scale;
        float btnX = s.width - btnW - 8 * g_scale;
        float btnY = TOOL_H + 4 * g_scale;
        float rad = btnH / 2;
        ID2D1SolidColorBrush* btnBr = nullptr;
        dc->CreateSolidColorBrush(g_dark ? D2D1::ColorF(0, 0, 0, 0.25f) : D2D1::ColorF(1, 1, 1, 0.18f), &btnBr);
        // Background glass
        float bgAlpha = g_dark ? 0.20f : 0.12f;
        br->SetColor(D2D1::ColorF(1, 1, 1, bgAlpha));
        dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(btnX, btnY, btnX + btnW, btnY + btnH), rad, rad), br);
        // fine edge
        btnBr->SetColor(D2D1::ColorF(1, 1, 1, g_dark ? 0.40f : 0.25f));
        dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(btnX + 0.5f, btnY + 0.5f, btnX + btnW - 0.5f, btnY + btnH - 0.5f), rad - 0.5f, rad - 0.5f), btnBr, 0.5f);
        btnBr->Release();
        // Draw X icon (simple lines)
        float lineW = 1.5f * g_scale;
        D2D1_POINT_2F lines[4] = {
            { btnX + 5 * g_scale, btnY + 3 * g_scale }, { btnX + btnW - 5 * g_scale, btnY + btnH - 3 * g_scale },
            { btnX + btnW - 3 * g_scale, btnY + 3 * g_scale }, { btnX + 5 * g_scale, btnY + btnH - 3 * g_scale }
        };
        br->SetColor(g_dark ? D2D1::ColorF(1, 1, 1, 0.90f) : D2D1::ColorF(0, 0, 0, 0.90f));
        dc->DrawLine(lines[0], lines[1], br, lineW);
        dc->DrawLine(lines[2], lines[3], br, lineW);
    }
    // --------------------------------------------
    if (!cdc && g_scroll > 1) { br->SetColor(g_dark ? D2D1::ColorF(0, 0, 0, 0.5f) : D2D1::ColorF(0, 0, 0, 0.1f)); dc->FillRectangle(D2D1::RectF(SIDE_W, TOOL_H - 1, s.width, TOOL_H), br); }
    bool canBack = g_histAt > 0, canFwd = g_histAt + 1 < (int)g_hist.size();
    if (g_tahoe) {
        tahoe::Capsule(dc, br, D2D1::RectF(SIDE_W + 10, 8, SIDE_W + 82, 42), -1, g_dark);  // Back/Forward in a glass capsule
        br->SetColor(g_dark ? D2D1::ColorF(1, 1, 1, 0.16f) : D2D1::ColorF(0, 0, 0, 0.12f));
        dc->FillRectangle(D2D1::RectF(SIDE_W + 46 - 0.5f, 17, SIDE_W + 46 + 0.5f, 33), br);  // divider between arrows
    }
    auto chev = [&](float cx, bool left, bool on) {
        br->SetColor(on ? pal.text2 : pal.text3);
        float d = left ? 1 : -1;
        Line(dc, br, cx + 2.5f * d, 25 - 6, cx - 2.5f * d, 25, 1.7f);
        Line(dc, br, cx - 2.5f * d, 25, cx + 2.5f * d, 25 + 6, 1.7f);
    };
    chev(SIDE_W + 28, true, canBack);
    chev(SIDE_W + 64, false, canFwd);
    g_hits.push_back({ H_BACK, D2D1::RectF(SIDE_W + 14, 10, SIDE_W + 44, 40) });
    g_hits.push_back({ H_FWD, D2D1::RectF(SIDE_W + 50, 10, SIDE_W + 80, 40) });
    if (!(Golden() && g_page.title == L"Geral"))  // macOS 27: General has no title in the bar (it has a large card)
        aj::Text(c, g_page.title, D2D1::RectF(SIDE_W + (g_tahoe ? 94 : 88), 0, s.width - 20, 50), g_tfTitle, pal.text);

    if (g_tahoe && !Golden()) tahoe::Panel(dc, br, PanelRect(s.height), PanelR(), g_dark);  // Golden Gate: no floating panel
    if (float maxS = MaxScroll(); maxS > 0 && (GetTickCount() < g_barraAte || g_barraHover || g_barraPega >= 0) && !g_sheet.open) {
        float top, h, by, bh;
        BarraGeo(maxS, top, h, by, bh);
        bool largo = g_barraHover || g_barraPega >= 0;
        if (largo) {  // the Mac rail when hovering the pointer
            br->SetColor(g_dark ? D2D1::ColorF(1, 1, 1, 0.08f) : D2D1::ColorF(0, 0, 0, 0.05f));
            dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(s.width - 13, top, s.width - 2, top + h), 5.5f, 5.5f), br);
        }
        br->SetColor(g_dark ? D2D1::ColorF(1, 1, 1, largo ? 0.5f : 0.38f) : D2D1::ColorF(0, 0, 0, largo ? 0.45f : 0.35f));
        float x0 = largo ? s.width - 11 : s.width - 9, x1 = largo ? s.width - 4 : s.width - 4, rr = (x1 - x0) / 2;
        dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x0, by, x1, by + bh), rr, rr), br);
    }
    DrawSidebar(c, pal, s.height);
    if (g_sheet.open) { g_hits.clear(); DrawSheet(c, pal); }
    if (winClip) { dc->PopLayer(); tahoe::WindowRim(dc, br, s, winR, g_dark); }
    br->Release();
    Marca(2);
    gfx::End(g_rol.on ? &g_rol.parte[3] : nullptr);
    Marca(-1);
    if (!g_toggleAnim.empty()) SetTimer(g_hwnd, T_ANIM, 15, nullptr);
}

const Hit* HitAt(D2D1_POINT_2F p) {
    for (int i = (int)g_hits.size() - 1; i >= 0; i--) {  // top to bottom (last drawn first)
        auto& h = g_hits[i];
        if (h.kind == H_ROW || h.kind == H_TOGGLE || h.kind == H_POPUP || h.kind == H_SLIDER || h.kind == H_LINK || h.kind == H_BUTTON || h.kind == H_CUSTOM)
            if (p.y < TOOL_H || p.x < SIDE_W) continue;  // rows scrolled down the toolbar
        if (h.kind == H_SIDE && p.y < SEARCH_Y + SEARCH_H + 6) continue;
        if (In(h.r, p)) return &h;
    }
    return nullptr;
}

aj::Row* RowOf(const Hit& h) {
    if (h.a < 0 || h.a >= (int)g_page.groups.size()) return nullptr;
    auto& g = g_page.groups[h.a];
    if (h.b < 0 || h.b >= (int)g.rows.size()) return nullptr;
    return &g.rows[h.b];
}

void SliderTo(const Hit& h, float x) {
    aj::Row* r = RowOf(h);
    if (!r || !r->setF) return;
    D2D1_RECT_F t = SliderTrack(*r, h.r);
    // h.r is the touch area (rail ± 10); recalculates the track from the original line
    float v = std::clamp((x - (h.r.left + 10)) / std::max(1.f, (h.r.right - 10) - (h.r.left + 10)), 0.f, 1.f);
    // macOS 27 (gg): the button moves every 10 pts towards the edges (DrawSlider); the same here, otherwise it stays outside the mouse
    // (h.r is already the trail ± 10; the SliderTrack above expects the LINE, it is not useful here: with it the value would always be 0)
    if (r->gg) v = std::clamp((x - (h.r.left + 20)) / std::max(1.f, (h.r.right - 20) - (h.r.left + 20)), 0.f, 1.f);
    // magnet in pattern: close to the mark (up to 6 pt), the button sticks to it
    if (r->hasDef) {
        float d = SliderDefault(*r), w = std::max(1.f, (h.r.right - 10) - (h.r.left + 10));
        if (std::fabs(v - d) * w <= 6) v = d;
    }
    r->setF(r->min + v * (r->max - r->min));
    Invalidate();
}

void OpenPopup(const Hit& h) {
    aj::Row* r = RowOf(h);
    if (!r || !r->enabled || r->options.empty()) return;
    int cur = r->getIdx ? r->getIdx() : -1;
    std::vector<ctxmenu::Item> items;
    for (int i = 0; i < (int)r->options.size(); i++) {
        ctxmenu::Item it;
        if (r->options[i] == L"-") { it.separator = true; items.push_back(it); continue; }
        it.label = r->options[i];
        it.id = i + 1;
        it.checked = i == cur;
        if (!it.label.empty() && it.label[0] == L'!') { it.label = it.label.substr(1); it.disabled = true; }
        it.label = Tr(it.label);
        items.push_back(it);
    }
    POINT pt{ (LONG)(h.r.left * g_scale), (LONG)(h.r.bottom * g_scale) };
    ClientToScreen(g_hwnd, &pt);
    auto set = r->setIdx;
    int id = ctxmenu::ShowItems(g_hwnd, pt, items);
    if (id > 0 && set) { set(id - 1); ShowPage(); }
    Invalidate();
}

LRESULT HitTestNC(HWND h, LPARAM l) {
    POINT p{ GET_X_LPARAM(l), GET_Y_LPARAM(l) };
    ScreenToClient(h, &p);
    RECT rc; GetClientRect(h, &rc);
    if (!IsZoomed(h)) {
        int b = (int)(6 * g_scale);
        bool L = p.x < b, R = p.x >= rc.right - b, T = p.y < b, B = p.y >= rc.bottom - b;
        if (T && L) return HTTOPLEFT;
        if (T && R) return HTTOPRIGHT;
        if (B && L) return HTBOTTOMLEFT;
        if (B && R) return HTBOTTOMRIGHT;
        if (L) return HTLEFT;
        if (R) return HTRIGHT;
        if (T) return HTTOP;
        if (B) return HTBOTTOM;
    }
    D2D1_POINT_2F d = ToDip(p.x, p.y);
    if (g_sheet.open) return HTCLIENT;
    if (Leo()) {  // Leopard: the entire bar drags, minus the buttons, the search and the three window buttons
        if (d.y >= TOOL_H) return HTCLIENT;
        for (auto& hh : g_hits) if (d.x >= hh.r.left && d.x < hh.r.right && d.y >= hh.r.top && d.y < hh.r.bottom) return HTCLIENT;
        return HTCAPTION;
    }
    bool lights = d.x >= 10 && d.x < 76 && d.y < 40;
    bool arrows = d.x >= SIDE_W + 10 && d.x < SIDE_W + 84 && d.y < TOOL_H;
    if (!lights && !arrows && (d.y < TOOL_H - 4 && (d.x >= SIDE_W || d.y < SEARCH_Y - 4))) return HTCAPTION;
    return HTCLIENT;
}

void ApplyWindowTheme() {
    SIDE_W = g_tahoe ? (Golden() ? 231.f : 247.f) : 215.f;
    TOOL_H = Leo() ? 56.f : 52.f;
    if (Leo()) SIDE_W = 0;  // Leopard: System Preferences has no sidebar (Show All) //Tahoe: 8 indent + 239 in panel; Golden Gate: 231 to the brim
    SIDE_ROW = g_tahoe ? 32.f : 28.f;
    ROW_H = g_tahoe ? (Golden() ? 37.5f : 42.f) : 38.f;  // macOS 27: 37.5 lines (those with icon, 49)
    SEARCH_Y = Golden() ? 62.f : 52.f;
    ACCOUNT_Y = Golden() ? 96.f : 90.f;
    BOOL dark = g_dark;
    DwmSetWindowAttribute(g_hwnd, 20 /*Dwmwa use immersive dark mode*/, &dark, sizeof(dark));
    if (g_tahoe) {  // Tahoe: 26 pt corners with Composite glass (finder/tahoe.cpp)
        tahoe::Frame(g_hwnd, true);
        RECT rc; GetClientRect(g_hwnd, &rc);
        tahoe::Size(g_hwnd, (float)rc.right, (float)rc.bottom, g_dark);
        SetGlassTint();
        shadow::SetRadius(tahoe::WindowR());
        return;
    }
    tahoe::Frame(g_hwnd, false);
    shadow::SetRadius(0);
    COLORREF border = g_dark ? RGB(88, 88, 92) : RGB(196, 196, 200);
    DwmSetWindowAttribute(g_hwnd, 34 /*Dwmwa border color*/, &border, sizeof(border));
    // issue #235: missing Windows accent color at the top of the sidebar (see the same snippet in Finder)
    COLORREF semBarra = 0xFFFFFFFE;  // Dwmwa color none
    if (FAILED(DwmSetWindowAttribute(g_hwnd, 35 /*Dwmwa caption color*/, &semBarra, sizeof(semBarra)))) {
        COLORREF lateral = g_dark ? RGB(0x2D, 0x2D, 0x2F) : RGB(0xE9, 0xE9, 0xEA);
        DwmSetWindowAttribute(g_hwnd, 35, &lateral, sizeof(lateral));
    }
    int backdrop = 3;  // DWMSBT_TRANSIENTWINDOW: system acrylic in sidebar
    DwmSetWindowAttribute(g_hwnd, 38 /*Dwmwa systembackdrop type*/, &backdrop, sizeof(backdrop));
}

void CloseSheet() { g_sheet.open = false; g_sheet.field.SetText(L"", false); Invalidate(); }

void Click(D2D1_POINT_2F p, bool right) {
    const Hit* hp = HitAt(p);
    if (!hp) { if (g_searchFocus) { g_searchFocus = false; Invalidate(); } return; }
    Hit h = *hp;
    if (h.kind != H_SEARCH && g_searchFocus) { g_searchFocus = false; }
    if ((int)h.kind == H_SHOWALL) {  // Leopard: "Show All" (the panel grid)
        g_leoAll = true; g_search.SetText(L"", false); UpdateSideVisible(); g_scroll = g_scrollTarget = 0; Invalidate(); return;
    }
    if (h.kind == H_BACK && Leo() && !g_leoAll && g_histAt <= 0) { g_leoAll = true; g_scroll = g_scrollTarget = 0; Invalidate(); return; }
    switch (h.kind) {
    case H_LIGHT:
        if (h.a == 0) PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
        else if (h.a == 1) ShowWindow(g_hwnd, SW_MINIMIZE);
        else ampliacao::Alternar(g_hwnd);
        break;
    case H_BACK: Go(-1); break;
    case H_FWD: Go(1); break;
    case H_SEARCH:
        g_searchFocus = true; g_caretAt = GetTickCount();
        g_search.Click(g_tfBody, p, false);
        SetTimer(g_hwnd, T_CARET, 530, nullptr);
        break;
    case H_SIDE: SelectSide(h.a); break;
    case H_ACCOUNT: {
        int i = SidebarIndexFor(L"conta");
        if (i >= 0) SelectSide(i);
        break;
    }
    case H_TOGGLE: {
        aj::Row* r = RowOf(h);
        if (!r || !r->enabled || !r->set) break;
        bool nv = !(r->get ? r->get() : false);
        g_toggleAnim[RowKey(h.a, h.b)] = { GetTickCount(), nv };
        r->set(nv);
        ShowPage();
        break;
    }
    case H_POPUP: OpenPopup(h); break;
    case H_SLIDER: {
        aj::Row* r = RowOf(h);
        if (!r || !r->enabled) break;
        g_drag.g = h.a; g_drag.r = h.b; g_drag.track = h.r;
        g_sliding = true;
        SetCapture(g_hwnd);
        SliderTo(h, p.x);
        break;
    }
    case H_LINK: case H_ROW: case H_BUTTON: {
        aj::Row* r = RowOf(h);
        if (r && r->enabled && r->click) { auto f = r->click; f(); }
        break;
    }
    case H_CUSTOM: {
        aj::Row* r = RowOf(h);
        if (r && r->clickAt) { auto f = r->clickAt; f(p, h.r); }
        break;
    }
    case H_SHEET_CANCEL: CloseSheet(); break;
    case H_SHEET_OK: {
        auto f = g_sheet.ok; std::wstring t = g_sheet.field.text;
        CloseSheet();
        if (f) f(t);
        break;
    }
    case H_SHEET_FIELD: g_sheet.field.Click(g_tfBody, p, false); g_caretAt = GetTickCount(); break;
    default: break;
    }
    (void)right;
    Invalidate();
}

float MaxScroll() { return std::max(0.f, g_contentH - (ClientDip().height - TOOL_H)); }
// the scroll indicator: rail (top, h) and chunk (by, bh), in DIP
void BarraGeo(float maxS, float& top, float& h, float& by, float& bh) {
    top = TOOL_H + 4; h = ClientDip().height - 6 - top;
    bh = std::max(28.f, h * h / (h + maxS)); by = top + (h - bh) * std::clamp(g_scroll / maxS, 0.f, 1.f);
}
bool NaBarra(D2D1_POINT_2F p) { return !g_sheet.open && MaxScroll() > 0 && p.x >= ClientDip().width - 14 && p.y > TOOL_H; }
void RolaPara(float y, bool suave) {
    g_scrollTarget = std::clamp(y, 0.f, MaxScroll());
    if (!suave) g_scroll = g_scrollTarget;
    g_barraAte = GetTickCount() + 900; SetTimer(g_hwnd, T_BARRA, 950, nullptr);
    if (suave) LigaRelogio(g_hwnd);
    Invalidate();
}
float SideMaxScroll() { return std::max(0.f, g_sideH - (ClientDip().height - ACCOUNT_Y)); }

// Scrolling at the rhythm of the screen (issue #29: "scrolling stutters, especially in Settings"). The step came from SetTimer, which
// Windows only delivers every ~15.6 ms: 64 steps per second off-screen (60, 120, 144 Hz), and scrolling
// dava trancos (medido: 67-74 quadros/s com o desenho em ~5 ms). Agora uma thread espera cada quadro do compositor
// (DwmFlush) e pede um passo; o passo desenha na hora. Ela para quando a rolagem chega ao destino.
const UINT WM_QUADRO = WM_APP + 77;
std::atomic<bool> g_relogio{ false }, g_quadroPendente{ false };
void LigaRelogio(HWND h) {
    if (g_relogio.exchange(true)) return;
    std::thread([h] {
        while (g_relogio) {
            DwmFlush();
            if (!g_relogio || !IsWindow(h)) break;
            if (!g_quadroPendente.exchange(true)) PostMessageW(h, WM_QUADRO, 0, 0);
        }
        g_relogio = false;
    }).detach();
}

bool PedidoRenomear(const std::wstring& id);  // Rename… from Dock and Launchpad (more below)
// Position and size of the window between one opening and another (issue #236): %APPDATA%\Shell\ajustes-janela.txt com
// "x y width height" in px. Out of the adjustments.txt on purpose: the Shell rereads everything every time it is written.
static std::wstring JanelaArq() {
    wchar_t ad[MAX_PATH] = {};
    if (!GetEnvironmentVariableW(L"APPDATA", ad, MAX_PATH)) return L"";
    return std::wstring(ad) + L"\\Shell\\ajustes-janela.txt";
}
static void GuardaJanela(HWND h) {
    if (!h || IsZoomed(h) || IsIconic(h) || !IsWindowVisible(h)) return;
    RECT r; if (!GetWindowRect(h, &r)) return;
    std::wstring f = JanelaArq(); if (f.empty()) return;
    FILE* fp = nullptr;
    if (_wfopen_s(&fp, f.c_str(), L"w") || !fp) return;
    fwprintf(fp, L"%ld %ld %ld %ld\n", r.left, r.top, r.right - r.left, r.bottom - r.top);
    fclose(fp);
}
// stored, if it still fits on a monitor (the monitor may have come off) and is not smaller than the minimum
static bool LeJanela(int& x, int& y, int& w, int& hh, float scale) {
    std::wstring f = JanelaArq(); if (f.empty()) return false;
    FILE* fp = nullptr;
    if (_wfopen_s(&fp, f.c_str(), L"r") || !fp) return false;
    int a = 0, b = 0, c = 0, d = 0;
    int n = fwscanf_s(fp, L"%d %d %d %d", &a, &b, &c, &d);
    fclose(fp);
    if (n != 4 || c < (int)(680 * scale) || d < (int)(420 * scale)) return false;
    RECT r{ a, b, a + c, b + d }, inter;
    HMONITOR mon = MonitorFromRect(&r, MONITOR_DEFAULTTONULL);
    MONITORINFO mi{ sizeof(mi) };
    if (!mon || !GetMonitorInfoW(mon, &mi) || !IntersectRect(&inter, &r, &mi.rcWork)) return false;
    if (inter.right - inter.left < 200 || inter.bottom - inter.top < 100) return false;  // almost all off screen
    x = a; y = std::max<int>(b, mi.rcWork.top); w = std::min<int>(c, mi.rcWork.right - mi.rcWork.left); hh = std::min<int>(d, mi.rcWork.bottom - mi.rcWork.top);
    return true;
}

LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_QUADRO) {
        g_quadroPendente = false;
        if (!g_relogio) return 0;
        WndProc(h, WM_TIMER, T_ANIM, 0);  // the same step as the timer
        if (GetUpdateRect(h, nullptr, FALSE)) {  // draw now, on this board
            LARGE_INTEGER a, b; QueryPerformanceCounter(&a);
            Render(); ValidateRect(h, nullptr);
            QueryPerformanceCounter(&b);
            if (g_rol.on) { double ms = (b.QuadPart - a.QuadPart) * 1000.0 / Qpf(); g_rol.n++; g_rol.soma += ms; g_rol.pior = std::max(g_rol.pior, ms); }
        }
        return 0;
    }
    switch (m) {
    case WM_INITMENUPOPUP: case WM_DRAWITEM: case WM_MEASUREITEM: case WM_MENUCHAR: {
        LRESULT r = 0;
        if (ctxmenu::ForwardOwnerMsg(m, w, l, &r)) return r;
        break;
    }
    case WM_NCCALCSIZE:
        if (w) {
            if (IsZoomed(h)) {
                auto* p = (NCCALCSIZE_PARAMS*)l;
                UINT dpi = GetDpiForWindow(h);
                int fx = GetSystemMetricsForDpi(SM_CXFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
                int fy = GetSystemMetricsForDpi(SM_CYFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
                p->rgrc[0].left += fx; p->rgrc[0].right -= fx; p->rgrc[0].top += fy; p->rgrc[0].bottom -= fy;
            }
            return 0;
        }
        break;
    case WM_NCHITTEST: {
        LRESULT r = HitTestNC(h, l);
        if (r != HTCLIENT) return r;
        // Test close button in top-right corner (after toolbar)
        POINT p{ GET_X_LPARAM(l), GET_Y_LPARAM(l) };
        ScreenToClient(h, &p);
        auto s = ClientDip();
        float btnW = 12 * g_scale, btnH = 12 * g_scale;
        float btnX = s.width - btnW - 8 * g_scale;
        float btnY = TOOL_H + 4 * g_scale;
        if (p.x >= btnX && p.x < btnX + btnW && p.y >= btnY && p.y < btnY + btnH)
            return HTCLIENT;  // will be handled via WM_LBUTTONDOWN
        return HTCLIENT;
    }
    case WM_NCLBUTTONDBLCLK:  // double click on the bar: the same animation as the green button
        if (w == HTCAPTION) { ampliacao::Alternar(h); return 0; }
        break;
    case WM_GETMINMAXINFO: {
        auto* mm = (MINMAXINFO*)l;
        mm->ptMinTrackSize = { (LONG)(680 * g_scale), (LONG)(420 * g_scale) };
        return 0;
    }
    case WM_SIZE:
        if (w != SIZE_MINIMIZED) { gfx::Resize(LOWORD(l), HIWORD(l)); if (g_tahoe) { tahoe::Size(h, LOWORD(l), HIWORD(l), g_dark); SetGlassTint(); } g_scroll = g_scrollTarget = std::min(g_scroll, MaxScroll()); Render(); }
        return 0;
    case WM_DPICHANGED: {
        g_dpi = HIWORD(w); g_scale = g_dpi / 96.f;
        RECT* r = (RECT*)l;
        SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_ACTIVATE:
        g_winActive = LOWORD(w) != WA_INACTIVE;
        shadow::SetActive(g_winActive);
        shadow::Update();
        Invalidate();
        break;
    case WM_WINDOWPOSCHANGED: shadow::Update(); break;
    case WM_SETTINGCHANGE:
        if (l && !lstrcmpiW((LPCWSTR)l, L"ImmersiveColorSet")) { g_dark = ReadDark(); ApplyWindowTheme(); Invalidate(); }
        break;
    case WM_PAINT: {
        PAINTSTRUCT ps; BeginPaint(h, &ps); EndPaint(h, &ps);
        LARGE_INTEGER a, b; QueryPerformanceCounter(&a);
        Render();
        QueryPerformanceCounter(&b);
        if (g_rol.on) { double ms = (b.QuadPart - a.QuadPart) * 1000.0 / Qpf(); g_rol.n++; g_rol.soma += ms; g_rol.pior = std::max(g_rol.pior, ms); }
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEMOVE: {
        D2D1_POINT_2F p = ToDip(GET_X_LPARAM(l), GET_Y_LPARAM(l));
        if (g_drag.g >= 0 && (w & MK_LBUTTON)) { SliderTo({ H_SLIDER, g_drag.track, g_drag.g, g_drag.r }, p.x); return 0; }
        if (g_barraPega >= 0) {
            if (!(w & MK_LBUTTON)) { g_barraPega = -1; ReleaseCapture(); Invalidate(); return 0; }
            float maxS = MaxScroll(), top, hh, by, bh;
            BarraGeo(maxS, top, hh, by, bh);
            if (hh > bh) RolaPara((p.y - g_barraPega - top) / (hh - bh) * maxS, false);
            return 0;
        }
        if (bool nb = NaBarra(p); nb != g_barraHover) { g_barraHover = nb; Invalidate(); }
        bool hl = p.x >= 10 && p.x < 84 && p.y < 40;
        ampliacao::Verde(h, hl && p.x >= 58 && p.x < 81);
        if (hl != g_hoverLights) { g_hoverLights = hl; Invalidate(); }
        TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, h, 0 };
        TrackMouseEvent(&tme);
        const Hit* ht = HitAt(p);
        bool hand = ht && (ht->kind == H_SIDE || ht->kind == H_ACCOUNT);
        (void)hand;
        SetCursor(LoadCursorW(nullptr, ht && ht->kind == H_SEARCH ? IDC_IBEAM : IDC_ARROW));
        return 0;
    }
    case WM_MOUSELEAVE:
        ampliacao::Verde(h, false);
        if (g_hoverLights || g_barraHover) { g_hoverLights = g_barraHover = false; Invalidate(); }
        return 0;
    case WM_SETCURSOR: if (LOWORD(l) == HTCLIENT) return TRUE; break;
    case WM_LBUTTONDOWN: {
        SetFocus(h);
        D2D1_POINT_2F p = ToDip(GET_X_LPARAM(l), GET_Y_LPARAM(l));
        // Close button hit test (top-right corner)
        auto s = ClientDip();
        float btnW = 12 * g_scale, btnH = 12 * g_scale;
        float btnX = s.width - btnW - 8 * g_scale;
        float btnY = TOOL_H + 4 * g_scale;
        if (p.x >= btnX && p.x < btnX + btnW && p.y >= btnY && p.y < btnY + btnH) {
            PostMessageW(h, WM_CLOSE, 0, 0);
            return 0;
        }
        if (NaBarra(p)) {
            float maxS = MaxScroll(), top, hh, by, bh;
            BarraGeo(maxS, top, hh, by, bh);
            if (p.y >= by && p.y <= by + bh) { g_barraPega = p.y - by; SetCapture(h); Invalidate(); }
            else RolaPara(g_scrollTarget + (p.y < by ? -1 : 1) * (ClientDip().height - TOOL_H - 40), true);  // the rail: a screen
            return 0;
        }
        Click(p, false);
        return 0;
    }
    case WM_LBUTTONUP:
        if (g_barraPega >= 0) { g_barraPega = -1; ReleaseCapture(); Invalidate(); return 0; }
        if (g_drag.g >= 0) { g_drag.g = g_drag.r = -1; g_sliding = false; FlushSlide(); ReleaseCapture(); ShowPage(); Invalidate(); }
        return 0;
    case WM_MOUSEWHEEL: {
        POINT pt{ GET_X_LPARAM(l), GET_Y_LPARAM(l) };
        ScreenToClient(h, &pt);
        float d = -GET_WHEEL_DELTA_WPARAM(w) / 120.f * 48;
        if (pt.x / g_scale < SIDE_W) g_sideScroll = std::clamp(g_sideScroll + d, 0.f, SideMaxScroll());
        else {
            g_scrollTarget = std::clamp(g_scrollTarget + d, 0.f, MaxScroll());
            g_barraAte = GetTickCount() + 900; SetTimer(h, T_BARRA, 950, nullptr);
            if (!g_rol.on) { g_rol = {}; g_rol.on = true; QueryPerformanceCounter(&g_rol.ini); g_rol.ult = g_rol.ini; }
            LigaRelogio(h);
        }
        Invalidate();
        return 0;
    }
    case WM_TIMER:
        if (w == T_SLIDE) { FlushSlide(); return 0; }
        if (w == T_BARRA) { KillTimer(h, T_BARRA); Invalidate(); return 0; }  // the scroll indicator disappears
        if (w == T_FRENTE) {  // already showing (the Shell has finished the opening animation): forward for real
            KillTimer(h, T_FRENTE);
            if (GetForegroundWindow() != h) { LiberaFrente(); SetForegroundWindow(h); }
            BringWindowToTop(h);
            return 0;
        }
        if (w == T_REFRESH) {
            if (tahoe::Reload()) { g_tahoe = tahoe::On(); g_dark = ReadDark(); ApplyWindowTheme(); shadow::Update(); Invalidate(); }
            if (!g_sheet.open && g_drag.g < 0 && !ctxmenu::IsOpen()) {
                bool d = ReadDark();
                if (d != g_dark) { g_dark = d; ApplyWindowTheme(); }
                LoadSettings();
                ShowPage();
                Invalidate();
            }
        } else if (w == T_ANIM) {
            // I go through real time (previously 30% per 15 ms tick: SetTimer runs at ~64 Hz and scrolling was jerky)
            LARGE_INTEGER now; QueryPerformanceCounter(&now);
            double dt = g_rol.on ? (now.QuadPart - g_rol.ult.QuadPart) * 1000.0 / Qpf() : 15.0;
            if (g_rol.on) g_rol.ult = now;
            float diff = g_scrollTarget - g_scroll;
            // issue #176: 30% do que falta a cada 15 ms levava ~200 ms para assentar e parecia atrasado; 45% assenta em
            // ~70 ms (95%), ainda suave, mais perto da rolagem do Mac, que segue a roda quase na hora
            if (std::fabs(diff) < 0.5f) g_scroll = g_scrollTarget; else g_scroll += diff * (float)(1.0 - std::pow(0.55, std::clamp(dt, 1.0, 60.0) / 15.0));
            if (g_scroll == g_scrollTarget && g_rol.on) {
                double tot = (now.QuadPart - g_rol.ini.QuadPart) * 1000.0 / Qpf();
                double q = g_rol.n ? g_rol.n : 1;
                Log(L"rolagem: %d quadros em %.0f ms (%.0f quadros/s; desenho médio %.2f ms, pior %.2f ms; por quadro: conteúdo %.2f, cena desfocada %.2f, lateral %.2f, EndDraw %.2f, Present %.2f)", g_rol.n, tot,
                    tot > 0 ? g_rol.n * 1000.0 / tot : 0.0, g_rol.n ? g_rol.soma / g_rol.n : 0.0, g_rol.pior,
                    g_rol.parte[0] / q, g_rol.parte[1] / q, g_rol.parte[2] / q, g_rol.parte[3] / q, g_rol.parte[4] / q);
                g_rol.on = false;
            }
            if (g_scroll == g_scrollTarget) g_relogio = false;  // arrived: the rhythm thread for
            if (g_scroll == g_scrollTarget && g_toggleAnim.empty()) KillTimer(h, T_ANIM);
            Invalidate();
        } else if (w == T_CARET) {
            if (!g_searchFocus && !g_sheet.open) KillTimer(h, T_CARET);
            Invalidate();
        }
        return 0;
    case WM_KEYDOWN: {
        bool shift = GetKeyState(VK_SHIFT) < 0, ctrl = GetKeyState(VK_CONTROL) < 0;
        if (ctrl && w == 'Q') { PostMessageW(h, WM_CLOSE, 0, 0); return 0; }  // Cmd+Q (Ctrl+Q), as on Mac: exit Settings
        if (ctrl && (w == 'H' || w == 'M')) { ShowWindow(h, SW_MINIMIZE); return 0; }  // Cmd+H /Cmd+M, como no Mac
        if (g_sheet.open) {
            if (w == VK_ESCAPE) { CloseSheet(); return 0; }
            if (w == VK_RETURN) { auto f = g_sheet.ok; std::wstring t = g_sheet.field.text; CloseSheet(); if (f) f(t); return 0; }
            if (g_sheet.field.OnKey((UINT)w, shift, ctrl)) { g_caretAt = GetTickCount(); Invalidate(); }
            return 0;
        }
        if (ctrl && w == 'F') { g_searchFocus = true; g_search.Select(0, (int)g_search.text.size()); SetTimer(h, T_CARET, 530, nullptr); Invalidate(); return 0; }
        if (ctrl && w == 'W') { PostMessageW(h, WM_CLOSE, 0, 0); return 0; }
        if (ctrl && w == VK_OEM_4) { Go(-1); return 0; }
        if (ctrl && w == VK_OEM_6) { Go(1); return 0; }
        if (g_searchFocus) {
            if (w == VK_ESCAPE) { g_search.SetText(L"", false); g_searchFocus = false; UpdateSideVisible(); Invalidate(); return 0; }
            if (w == VK_RETURN && !g_sideVisible.empty()) { SelectSide(g_sideVisible[0]); return 0; }
            if (g_search.OnKey((UINT)w, shift, ctrl)) { g_caretAt = GetTickCount(); UpdateSideVisible(); Invalidate(); }
            return 0;
        }
        if (w == VK_NEXT || w == VK_PRIOR || w == VK_HOME || w == VK_END || w == VK_SPACE) {  // scroll the content
            float tela = ClientDip().height - TOOL_H - 40;
            float y = w == VK_HOME ? 0 : w == VK_END ? MaxScroll() : g_scrollTarget + ((w == VK_PRIOR || (w == VK_SPACE && shift)) ? -tela : tela);
            RolaPara(y, true);
            return 0;
        }
        if (w == VK_UP || w == VK_DOWN) {  // walk through the sidebar
            int cur = g_histAt >= 0 ? g_hist[g_histAt].side : -1;
            auto it = std::find(g_sideVisible.begin(), g_sideVisible.end(), cur);
            int pos = it == g_sideVisible.end() ? 0 : (int)(it - g_sideVisible.begin()) + (w == VK_DOWN ? 1 : -1);
            if (pos >= 0 && pos < (int)g_sideVisible.size()) SelectSide(g_sideVisible[pos]);
            return 0;
        }
        return 0;
    }
    case WM_CHAR: {
        wchar_t ch = (wchar_t)w;
        if (ch < 32) return 0;
        if (g_sheet.open) { g_sheet.field.OnChar(ch); g_caretAt = GetTickCount(); Invalidate(); return 0; }
        if (!g_searchFocus) { g_searchFocus = true; SetTimer(h, T_CARET, 530, nullptr); }  // digitar vai para a busca, como no Mac
        g_search.OnChar(ch);
        g_caretAt = GetTickCount();
        UpdateSideVisible();
        if (!g_sideVisible.empty()) {}
        Invalidate();
        return 0;
    }
    case WM_COPYDATA: {  // another instance asked for a page
        auto* cd = (COPYDATASTRUCT*)l;
        if (cd->dwData == 0x414A5354 && cd->cbData) {
            std::wstring id((const wchar_t*)cd->lpData, cd->cbData / sizeof(wchar_t));
            int i = SidebarIndexFor(id);
            if (PedidoRenomear(id)) {}
            else if (i >= 0) SelectSide(i);
            else if (id == L"atualizacao") { int g = SidebarIndexFor(L"geral"); if (g >= 0) SelectSide(g); OpenUpdatePage(); }
        }
        if (IsIconic(h)) ShowWindow(h, SW_RESTORE);
        LiberaFrente(); SetForegroundWindow(h);  // already open: forward even behind another app
        BringWindowToTop(h);
        return TRUE;
    }
    case WM_APP_REBUILD:
        if (tahoe::Reload()) { g_tahoe = tahoe::On(); g_dark = ReadDark(); ApplyWindowTheme(); shadow::Update(); }  // Theme changed right here
        if (g_drag.g < 0 && !ctxmenu::IsOpen()) ShowPage();
        Invalidate();
        return 0;
    case WM_APP_NA_INTERFACE: { auto* f = (std::function<void()>*)l; if (f) { (*f)(); delete f; } return 0; }
    case WM_APP_BITMAP: {
        auto* res = (BmpResult*)l;
        ID2D1Bitmap* b = res->px.empty() ? nullptr : gfx::CreateBitmapBGRA(res->w, res->h, res->px.data(), res->w * 4);
        {
            std::lock_guard<std::mutex> lk(g_bmpMx);
            g_bmps[res->key] = b;
            g_bmpPending.erase(res->key);
        }
        delete res;
        Invalidate();
        return 0;
    }
    case WM_EXITSIZEMOVE: GuardaJanela(h); break;
    case WM_CLOSE: GuardaJanela(h); DestroyWindow(h); return 0;
    case WM_DESTROY: shadow::Destroy(); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// Rename an app (Discord request, 11/24/2026): Dock and Launchpad open Settings with
// --page="rename:<current name>|<key>|<key>..." (the keys of the icon itself: the .exe and the original name). The leaf
// text is filled in; the new name goes to %APPDATA%\Shell\nomes-apps.txt ("key<TAB>name"), which the Shell rereads
// alone. Empty = return to original name.
bool PedidoRenomear(const std::wstring& id) {
    if (id.rfind(L"renomear:", 0) != 0) return false;
    std::vector<std::wstring> p;
    for (size_t a = 9;;) { size_t b = id.find(L'|', a); p.push_back(id.substr(a, b == std::wstring::npos ? b : b - a)); if (b == std::wstring::npos) break; a = b + 1; }
    if (p.size() < 2) return true;
    std::wstring atual = p[0];
    std::vector<std::wstring> chaves(p.begin() + 1, p.end());
    if (int d = SidebarIndexFor(L"dock"); d >= 0) SelectSide(d);
    ::AskText(std::wstring(Tr(L"Renomear")) + L" “" + atual + L"”", Tr(L"O nome novo aparece no Dock, no Launchpad e na barra de menus. Deixe vazio para voltar ao nome original."),
            L"Renomear", false, [chaves](const std::wstring& novo0) {
        std::wstring novo = novo0;
        for (auto& c : novo) if (c == L'\t' || c == L'\r' || c == L'\n') c = L' ';
        while (!novo.empty() && novo.back() == L' ') novo.pop_back();
        while (!novo.empty() && novo.front() == L' ') novo.erase(0, 1);
        std::wstring f = g_settingsPath.substr(0, g_settingsPath.find_last_of(L'\\')) + L"\\nomes-apps.txt";
        std::vector<std::wstring> linhas;
        FILE* fp = nullptr;
        if (!_wfopen_s(&fp, f.c_str(), L"r, ccs=UTF-8") && fp) {
            wchar_t line[1024];
            while (fgetws(line, 1024, fp)) {
                std::wstring s = line;
                while (!s.empty() && (s.back() == L'\n' || s.back() == L'\r')) s.pop_back();
                size_t tab = s.find(L'\t');
                if (tab == std::wstring::npos) continue;
                bool minha = false;
                for (auto& k : chaves) if (!_wcsicmp(s.substr(0, tab).c_str(), k.c_str())) minha = true;
                if (!minha) linhas.push_back(s);
            }
            fclose(fp);
        }
        if (!novo.empty()) for (auto& k : chaves) linhas.push_back(k + L"\t" + novo);
        if (!_wfopen_s(&fp, f.c_str(), L"w, ccs=UTF-8") && fp) {
            for (auto& l : linhas) fwprintf(fp, L"%ls\n", l.c_str());
            fclose(fp);
        }
        if (HWND sh = FindWindowW(L"ShellMensagens", nullptr)) {  // Dock and Launchpad redesign now
            static UINT m = RegisterWindowMessageW(L"ShellIconeMudou");
            PostMessageW(sh, m, 0, 0);
        }
    }, atual);
    return true;
}

std::wstring PageArg(int argc, wchar_t** argv) {
    for (int i = 1; i < argc; i++) {
        std::wstring a = argv[i];
        if (a.rfind(L"--pagina=", 0) == 0) return a.substr(9);
        if (a.rfind(L"ms-settings:", 0) == 0) return a;
    }
    return L"";
}

}  // Namespace

int aj::Menu(D2D1_RECT_F anchor, const std::vector<std::wstring>& opts, int cur) {
    std::vector<ctxmenu::Item> items;
    for (int i = 0; i < (int)opts.size(); i++) { ctxmenu::Item it; it.label = Tr(opts[i]); it.id = i + 1; it.checked = i == cur; items.push_back(it); }
    POINT pt{ (LONG)(anchor.left * g_scale), (LONG)(anchor.bottom * g_scale) };
    ClientToScreen(g_hwnd, &pt);
    int id = ctxmenu::ShowItems(g_hwnd, pt, items);
    Invalidate();
    return id > 0 ? id - 1 : -1;
}

void aj::PopupBadge(Ctx& c, float cx, float cy) {
    if (g_tahoe) {
        c.br->SetColor(g_dark ? D2D1::ColorF(1, 1, 1, 0.10f) : D2D1::ColorF(0, 0, 0, 0.06f));
        c.dc->FillEllipse(D2D1::Ellipse({ cx, cy }, 10, 10), c.br);
    }
    DrawUpDown(c, cx, cy, g_tahoe ? c.text : c.text2);
}

void aj::ButtonFace(Ctx& c, D2D1_RECT_F b, const std::wstring& label) { DrawButton(c, b, label, true); }

// Password request (Wi-Fi) and similar: sheet above the content, like on Mac.
void AskText(const std::wstring& title, const std::wstring& message, const std::wstring& okLabel, bool password,
             std::function<void(const std::wstring&)> ok, const std::wstring& prefill) {
    g_sheet.open = true;
    g_sheet.title = title; g_sheet.message = message; g_sheet.okLabel = okLabel; g_sheet.password = password;
    g_sheet.field.SetText(prefill, false);
    if (!prefill.empty()) g_sheet.field.Select(0, (int)prefill.size());
    g_sheet.ok = ok;
    g_caretAt = GetTickCount();
    SetTimer(g_hwnd, T_CARET, 530, nullptr);
    Invalidate();
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, LPWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::wstring page = PageArg(argc, argv);
    LocalFree(argv);

    // a single window: if it is already open, it only takes you to the requested page
    if (HWND other = FindWindowW(L"AjustesJanela", nullptr)) {
        COPYDATASTRUCT cd{ 0x414A5354, (DWORD)(page.size() * sizeof(wchar_t)), (void*)page.c_str() };
        AllowSetForegroundWindow(ASFW_ANY);
        // with timeout: Settings open and locked left this second process stopped forever
        DWORD_PTR r = 0;
        SendMessageTimeoutW(other, WM_COPYDATA, 0, (LPARAM)&cd, SMTO_ABORTIFHUNG, 3000, &r);
        return 0;
    }

    g_inst = hi;
    PWSTR p = nullptr;
    std::wstring dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &p))) { dir = std::wstring(p) + L"\\Shell"; CoTaskMemFree(p); }
    CreateDirectoryW(dir.c_str(), nullptr);
    g_settingsPath = dir + L"\\ajustes.txt";
    {
        wchar_t exe[MAX_PATH]; GetModuleFileNameW(nullptr, exe, MAX_PATH);
        std::wstring bin = exe; bin = bin.substr(0, bin.find_last_of(L'\\'));
        simbolo::Dir() = bin.substr(0, bin.find_last_of(L'\\')) + L"\\icones\\simbolos";
    }
    _wfopen_s(&g_log, (dir + L"\\ajustes-app.log").c_str(), L"w, ccs=UTF-8");
    LoadSettings();
    OleInitialize(nullptr);
    ctxmenu::Init(hi, g_log);
    g_dark = ReadDark();

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hi;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(hi, MAKEINTRESOURCEW(1));  // .exe icon (Settings.png)
    if (!wc.hIcon) wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.lpszClassName = L"AjustesJanela";
    RegisterClassExW(&wc);

    // 715 x 640 pt, centered on the desktop
    UINT dpi = GetDpiForSystem();
    g_dpi = (float)dpi; g_scale = g_dpi / 96.f;
    RECT wa; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    const bool th0 = tahoe::On(), gg0 = th0 && tahoe::Golden();  // Tahoe: 801 × 625 (guide, section 43); macOS 27: 740×690 (capture)
    int ww = (int)((gg0 ? 740 : th0 ? 801 : 715) * g_scale), wh = (int)(std::min(gg0 ? 690.f : th0 ? 625.f : 640.f, (wa.bottom - wa.top) / g_scale - 60) * g_scale);
    int wx = wa.left + (wa.right - wa.left - ww) / 2, wy = wa.top + (wa.bottom - wa.top - wh) / 2 - (int)(20 * g_scale);
    if (LeJanela(wx, wy, ww, wh, g_scale)) wa.top = std::min<LONG>(wa.top, wy);  // how it was when closing (issue #236)
    g_hwnd = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP, wc.lpszClassName, TrPick(L"Ajustes do Sistema", L"System Settings"), WS_OVERLAPPEDWINDOW,
                             wx, std::max<int>(wy, wa.top), ww, wh, nullptr, nullptr, hi, nullptr);
    ampliacao::Janela(g_hwnd);  // animated open and close (Shell animates)
    g_dpi = (float)GetDpiForWindow(g_hwnd); g_scale = g_dpi / 96.f;
    MARGINS margins{ -1, -1, -1, -1 };
    DwmExtendFrameIntoClientArea(g_hwnd, &margins);
    g_tahoe = tahoe::On();
    ApplyWindowTheme();
    SetWindowPos(g_hwnd, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    if (!gfx::Init(g_hwnd)) { MessageBoxW(nullptr, Tr(L"Não foi possível iniciar o Direct2D."), Tr(L"Ajustes do Sistema"), MB_ICONERROR); return 1; }
    CreateFormats();
    shadow::Create(g_hwnd);

    UpdateSideVisible();
    std::wstring lastPage = aj::Setting(L"ajustes_pagina", L"");
    bool firstRun = page.empty() && lastPage.empty() && aj::Setting(L"workspace_welcome_done", L"0") != L"1";
    int start = SidebarIndexFor(!page.empty() ? page : firstRun ? L"bem-vindo" : lastPage.empty() ? L"geral" : lastPage);
    if (start < 0) start = SidebarIndexFor(L"geral");
    g_hist.push_back({ std::max(start, 0), {} });
    g_histAt = 0;
    ShowPage();
    g_leoAll = page.empty() && !firstRun;  // Leopard: opens in Show All, except on first use of Settings
    if (page == L"atualizacao") OpenUpdatePage();
    PedidoRenomear(page);

    // hidden (cloak) until the first frame was ready: without this the window would appear with the area of
    // right still empty and transparent (what was behind appeared through it for a few frames)
    BOOL cloak = TRUE;
    DwmSetWindowAttribute(g_hwnd, 13 /*Dwmwa cloak*/, &cloak, sizeof(cloak));
    ShowWindow(g_hwnd, SW_SHOW);
    SetForegroundWindow(g_hwnd);
    Render();
    DwmFlush();
    ampliacao::Revelar(g_hwnd);  // open animated (the Shell shows it at the end) or already
    SetTimer(g_hwnd, T_REFRESH, 2500, nullptr);
    // opened by the Dock (the Shell is not in front to pass the turn): the SetForegroundWindow up there, with the
    // window still hidden, it wouldn't start and Settings opened behind the front app
    SetTimer(g_hwnd, T_FRENTE, 350, nullptr);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    OleUninitialize();
    if (g_log) fclose(g_log);
    return 0;
}
