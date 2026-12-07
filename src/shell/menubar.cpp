// Menu bar at top, like macOS Sequoia: logo (system menu), active app name in
// bold, app menus; on the right status icons (tray), network, Spotlight, Control
// Center and clock. See docs/dock-e-barra-de-menus.md.
#include "shell.h"
#include "../comum/simbolos.h"
static const wchar_t* IconePC() { return shell::Setting(L"sobre_mac", L"pc") == L"macstudio" ? L"pack:macstudio" : L"sym:pc"; }
#include "../menu/context_menu.h"
#include <shellapi.h>
#include <shlwapi.h>
#include <d2d1_3.h>
#include <dwmapi.h>
#include <wincodec.h>
#include <shlobj.h>
#include <powrprof.h>
#include <wlanapi.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <bluetoothapis.h>
#include <propsys.h>
#pragma comment(lib, "bthprops.lib")
#include <shellscalingapi.h>
#include <iphlpapi.h>
#pragma comment(lib, "iphlpapi.lib")
#include <pdh.h>
#include <pdhmsg.h>
#pragma comment(lib, "pdh.lib")
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <atomic>
#include <mutex>
#include <thread>
#include "../comum/idioma.h"
#include "../comum/jogos.h"

static bool Desligada();       // barra_desligada (issue #179; further below)
static bool g_desligouBarra;   // bar was hidden by barra_desligada (BarraVolta only restores in this case)
static void BarraVolta();      // option was turned off: bar returns (further below)
static void TiqueOcultar();  // auto-hide bar (further below, outside namespace)
namespace {

const float BAR_PT_SEQUOIA = 26;  // bar height (notchless screens; slightly larger than Mac's 24 pt, for large screens)
// Tahoe: 30 pt, measured in macOS 26 (guide macOS26-Theme-Reference, sections 13 and 35: frame.maxY − visibleFrame.maxY)
// Leopard: 22 pt, Mac OS X 10.5 menu bar
// issue #68: Settings > Control Center > "Menu bar height" (barra_altura = menor | padrao | maior): -3 or
// +6 pt over theme's. Handled at most once per second (BAR_PT used every draw).
static float BarExtra() {
    static float v = 0; static ULONGLONG quando = 0;
    if (!quando || GetTickCount64() - quando > 1000) {
        quando = GetTickCount64();
        std::wstring a = shell::Setting(L"barra_altura", L"padrao");
        v = a == L"maior" ? 6.f : a == L"menor" ? -3.f : 0.f;
    }
    return v;
}
#define BAR_PT ((liquid::On() ? 30.f : liquid::Leopard() ? 22.f : BAR_PT_SEQUOIA) + BarExtra())
const float PAD_SEQUOIA = 10;     // space on each side of a status icon (Mac: ~10 pt, one item every ~38 pt)
// Tahoe (guide, section 35): each right item = icon + ~8 pt breathing room each side (31-42 pt per item)
#define PAD (liquid::On() ? 8.f : PAD_SEQUOIA)

bool g_overflow;  // macOS 27: some tray icon didn't fit in bar (shows »)
enum Kind { K_LOGO, K_APP, K_MENU, K_TRAY, K_NET, K_SPOT, K_CC, K_CLOCK, K_LETRA, K_MORE, K_BATT, K_SOUND, K_BT, K_INPUT, K_SIRI, K_STATS };
struct Hit { D2D1_RECT_F r; Kind kind; int index; };

HWND g_bar, g_owner;            // g_bar: main monitor's bar
// One bar per monitor (like Mac), all with same content. Each has its own surface and
// clickable items; g_cur is the one being drawn/clicked now (nullptr = main), and g_s/g_hits
// point to its.
struct BarState { ui::Surface s; std::vector<Hit> hits; };
std::map<HWND, BarState> g_state;
std::vector<HWND> g_extras;     // other monitors' bars
HWND g_cur, g_openBar;
HWND Cur() { return g_cur ? g_cur : g_bar; }
#define g_s (g_state[Cur()].s)
#define g_hits (g_state[Cur()].hits)
int g_open = -1;                 // index in g_hits of item with open menu (on bar g_openBar)
int g_vaoE = 0, g_vaoD = 0;      // bar at bottom: Dock segment on its line (px of bar window); 0-0 = on top
HWND g_fg;                       // active app window (excluding ours)
std::wstring g_appName = L"Finder";