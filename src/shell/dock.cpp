// Dock in macOS Sequoia style. Two windows: background (rounded acrylic) and on top,
// a per-pixel alpha window with icons (can grow outside background on magnification;
// where nothing is drawn, clicks pass through). See docs/dock-e-barra-de-menus.md.
#include "shell.h"
#include <wrl/client.h>
#include "../menu/context_menu.h"
#include "../comum/ajustes_arquivo.h"  // ajarq::GravarTexto (dock-pastas.txt)
#include "../comum/navegador.h"  // folder and disk folder reading (shared with Finder)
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
struct Item { ItemKind kind; int app; float cx = 0, size = 0; HWND win = nullptr; bool leaving = false; int ghost = -1; int folder = -1; };  // ghost: app leaving (index in View().ghosts)  // win: minimized window (I_MINWIN); leaving: leaving Dock  // folder: index in g_folders (I_FOLDER)

// Customization (Settings > Desktop & Dock > Customize Dock, requested 20/11/2026, "like MyDockFinder"). Value
// negative = measured Mac default (measurements for each theme below still apply).
float g_espaco = 0;          // dock_espaco: extra space between icons (pt)
float g_folgaPt = 0;         // dock_folga: space between Dock and maximized windows (pt; Mac doesn't have)
float g_margemPt = -1;       // dock_margem: distance from Dock to screen edge (pt)
float g_raioPct = -1;        // dock_raio: background rounding, 0 (flat) to 1 (pill)
float g_vidroOpac = -1;      // dock_opacidade: glass paint, 0 (only blur) to 1 (solid)
int g_vidroCor = 0;          // dock_cor: 0 auto, 1 light, 2 dark, 3 accent color
bool g_mostraSep = true;     // dock_separador: divider before Downloads and Trash
bool g_separaAbertos = true; // dock_separar_abertos: divider between pinned and open apps not in Dock (issue #49)
bool g_mostraLaunchpad = true;  // dock_launchpad: Launchpad right after Finder
// issue #65 (who uses another file manager): dock_finder=0 removes Finder from Dock; it only appears with
// open window, like an app not in Dock. Launchpad stays at start.
bool g_mostraFinder = true;
int g_indicador = 0;         // dock_indicador: 0 dot, 1 dash
bool g_minNoIcone = false;   // dock_minimizar_no_icone (issue #8): minimized goes to app icon, no thumbnail in Dock
bool g_rotulos = true;       // dock_rotulos: app name on hover
float g_large = 128;        // max size on magnification
bool g_magnify = false;
bool g_autohide = false;
bool g_desligado = false;      // ocultar=desligado (issue #179): Dock never appears and doesn't reserve space
bool g_smart = false;        // smart hiding: only hides when a window touches Dock
// Proportions measured in Sequoia video (80 px icon): icons touch each other
// (space is drawing's own margin), background is icon + ~9% below (where dot sits),
// ~4% on sides and ~10% from screen edge; divider takes half icon.
// Measurements from Sequoia Dock captures, relative to visible icon drawing (A = 0.8 tile):
// step 1.345 A; background edge to drawing 0.224 A (top and sides) and 0.35 A bottom;
// corners 0.3 A; divider adds 0.5 A to step; dot at 0.075 A from bottom edge.
// Glass: blurred background still shows (~70%), with gray paint on top.
const DWORD ACR_DARK = 0x401E1C1C, ACR_LIGHT = 0x40F6F6F6;  // AABBGGRR
// Tahoe (Theme in Settings), measured in macOS 26 Dock (2x, visible icon A = 0.8 tile): visible margin of
// (1080p macOS 26 video, A = 67 px) 0.32 A top, 0.31 A bottom and sides, step 1.35 A,
// corner 0.5 A; open app dot 0.07 A with center at 0.11 A from bottom edge
#define TAHOE_DOCK (liquid::On())
// Mac OS X Leopard: Dock is a perspective glass shelf stuck at bottom of screen; icons stand
// upright on it, reflected on surface, and open app gets blue light in front of shelf (drawn in Paint)
#define LEO_DOCK (liquid::Leopard())
#define PAD_TOP (View().tile * (TAHOE_DOCK ? 0.156f : LEO_DOCK ? 0.06f : 0.099f))
#define PAD_BOTTOM (View().tile * (TAHOE_DOCK ? 0.148f : LEO_DOCK ? 0.36f : 0.196f))  // Leopard: front ~0.32 icon below foot (reference photos)
#define PAD_X (View().tile * (TAHOE_DOCK ? 0.125f : LEO_DOCK ? 0.55f : 0.041f))
#define MARGIN (g_margemPt >= 0 ? g_margemPt : View().tile * (LEO_DOCK ? 0.f : 0.10f))  // Leopard: shelf touches bottom of screen
#define SEP_W (View().tile * (TAHOE_DOCK ? 0.484f : LEO_DOCK ? 0.80f : 0.40f))  // Leopard: wide zebra stripe gap (~0.85 icon in capture)
# // Leopard (vs reference photos): step of ~1.17 icon between drawings
#define SLOT (View().tile * (TAHOE_DOCK ? 1.0625f : LEO_DOCK ? 1.17f : 1.076f) + g_espaco)  // Leopard: step of ~1.17 icon (measured in user's reference photos)
#define DOCK_RADIUS (g_raioPct >= 0 ? (View().tile + PAD_TOP + PAD_BOTTOM) * 0.5f * g_raioPct : View().tile * (TAHOE_DOCK ? 0.40f : 0.28f))  // Tahoe: 0.5 A (measured); Sequoia: 0.3 A
const float ART_PACK_0 = 1.0f;   // package PNGs: already have Mac margin (drawing = 80%)
const float ART_WIN_0 = 0.80f;   // Windows icons (cropped): same visual body
// Leopard: icon drawing fills whole space (in 10.5 icons almost touch, no today's margin)
#define ART_PACK (LEO_DOCK ? 1.25f : ART_PACK_0)
#define ART_WIN (LEO_DOCK ? 1.0f : ART_WIN_0)

HWND g_owner;