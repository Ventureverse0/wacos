// System Settings — the macOS Sequoia-style settings app (own shell).
// Reuses the frameless window, the drawing (gfx), the shadow and the text field from Finder.
#pragma once
#include "../finder/finder.h"
#include <functional>
#include <map>
#include <memory>

namespace aj {

// A line inside a group (rounded box), as in Mac Settings lists.
enum class Kind { Value, Toggle, Popup, Slider, Link, Button, Custom };

struct Ctx;  // colors, fonts and brush of the current frame (main.cpp)

struct Row {
    Kind kind = Kind::Value;
    std::wstring label, detail;          // detail: gray text, smaller, below the label
    wchar_t icon = 0;                    // colored square icon on the left (optional)
    UINT32 iconColor = 0;                // 0xRRGGBB of the square
    bool enabled = true;
    std::function<std::wstring()> value;                                   // Value/Popup/Link: text on the right
    std::function<bool()> get; std::function<void(bool)> set;              // Toggle
    std::vector<std::wstring> options;                                     // Popup
    std::function<int()> getIdx; std::function<void(int)> setIdx;          // Popup
    float min = 0, max = 1;                                                // Slider
    std::function<float()> getF; std::function<void(float)> setF;          // Slider (setF on drop and while dragging)
    std::wstring minGlyph, maxGlyph;                                       // Slider: labels/icons at the ends
    bool hasDef = false; float def = 0;                                    // Slider: default value ("Default" mark below and magnet while dragging)
    std::function<void()> click;                                           // Link/Button
    std::wstring button;                                                   // Button: button text on the right
    float height = 0;                                                      // Custom: height (pt); in the others, > 0 fixes the height
    bool noLine = false;                                                   // no divider above (continues the line above)
    bool gg = false;                                                       // Slider/Popup in the macOS 27 design (Appearance)
    std::function<D2D1_COLOR_F(int)> dot;                                  // macOS 27 Popup: option dot (a < 0: "automatic" gradient)
    std::function<void(Ctx&, D2D1_RECT_F)> draw;                           // Custom
    std::function<void(D2D1_POINT_2F, D2D1_RECT_F)> clickAt;               // Custom: click (point, row area)
};

struct Group {
    std::wstring title, subtitle;  // bold title above the box (optional)
    std::vector<Row> rows;
    bool box = true;               // false: no box (e.g. the wallpaper image grid)
};

struct Page {
    std::wstring title;
    std::vector<Group> groups;
};

using Builder = std::function<Page()>;

struct Ctx {
    ID2D1DeviceContext* dc;
    ID2D1SolidColorBrush* br;
    bool dark;
    D2D1_COLOR_F text, text2, text3, accent, line, group, control;
    IDWriteTextFormat *body, *note, *bold, *title, *glyph, *glyphSmall, *center, *noteCenter;
    IDWriteTextFormat* noteBoldCenter = nullptr;  // 11 pt bold, centered (label chosen from the macOS 27 thumbnails)
};

void Push(const std::wstring& title, Builder b);  // opens a subpage (with Back)
void Rebuild();                                   // rebuilds the current page (values changed)
void Redraw();
HWND Window();
void NaInterface(std::function<void()> f);       // runs f on the UI thread (from a thread: Setting/SetSetting are not multi-thread)
bool Dark();
D2D1_COLOR_F Accent();
void OpenUri(const std::wstring& uri);            // ms-settings:..., files, URLs

// Drawing reused by the pages (main.cpp)
void Text(Ctx& c, const std::wstring& s, D2D1_RECT_F r, IDWriteTextFormat* tf, D2D1_COLOR_F col);
void Tile(Ctx& c, D2D1_RECT_F r, wchar_t glyph, UINT32 color, const std::wstring& symbol = L"");  // colored square with a white icon (SF Symbol if any)
ID2D1Bitmap* BitmapFromFile(const std::wstring& path, UINT maxPx);  // thumbnail (cache); nullptr if not loaded yet
int Menu(D2D1_RECT_F anchor, const std::vector<std::wstring>& opts, int cur);  // Mac menu below anchor (DIP); index or -1
void PopupBadge(Ctx& c, float cx, float cy);  // ⌃⌄ (on Tahoe, in a gray circle), as in the row menus
void ButtonFace(Ctx& c, D2D1_RECT_F b, const std::wstring& label);  // common button (on Tahoe, gray capsule)

// Shell settings (Dock, menu bar...): %APPDATA%\Shell\ajustes.txt
std::wstring Setting(const wchar_t* key, const wchar_t* def);
void SetSetting(const wchar_t* key, const std::wstring& v);  // saves and tells the Shell to reload

}  // namespace aj

// ---- paginas.cpp: the sidebar and the content of each page
struct SideItem {
    std::wstring name;
    wchar_t glyph;
    UINT32 color;
    aj::Builder build;
    int group;              // items with the same number stay together (space between groups)
    std::wstring keywords;  // search
    std::wstring id;        // --pagina=<id> and ms-settings links
};
std::vector<SideItem>& SidebarItems();
int SidebarIndexFor(const std::wstring& idOrUri);  // -1 if none
void OpenUpdatePage();  // General > Software Update (--pagina=atualizacao)
std::wstring SymbolFor(const std::wstring& label);  // SF Symbol (icones\simbolos) of the item, "" if none

// ---- sistema.cpp: what each page reads and changes in Windows
namespace sys {
// Sound
float Volume();               // 0..1 (default output)
void SetVolume(float v);
bool Muted();
void SetMuted(bool m);
float InputVolume();
void SetInputVolume(float v);
struct AudioDev { std::wstring id, name; bool isDefault; };
std::vector<AudioDev> AudioDevices(bool output);
bool SetDefaultAudio(const std::wstring& id);

// Wi-Fi (wlanapi)
struct WifiNet { std::wstring ssid; int signal; bool secure, known, connected; };
bool WifiPresent();
std::wstring WifiCurrent();   // "" if disconnected
std::vector<WifiNet> WifiNetworks();  // from the last scan (requests another one in the background)
bool WifiConnect(const std::wstring& ssid, const std::wstring& password, bool secure);
void WifiDisconnect();

// Radios (Windows.Devices.Radios): Wi-Fi and Bluetooth on/off
enum Radio { RADIO_WIFI, RADIO_BT };
int RadioState(Radio r);      // 1 on, 0 off, -1 does not exist (still loading: -2)
void SetRadio(Radio r, bool on);

// Bluetooth
struct BtDev { std::wstring name; bool connected; ULONG cls; };
std::vector<BtDev> BluetoothDevices();

// Network
struct NetIf { std::wstring name, kind, ip; bool up; };
std::vector<NetIf> Interfaces();

// Power
int PowerMode();              // 0 power saver, 1 balanced, 2 performance
void SetPowerMode(int m);
int DisplayOffMinutes();      // 0 = never
void SetDisplayOffMinutes(int m);
int SleepMinutes();
void SetSleepMinutes(int m);
bool HasBattery(int* percent, bool* charging);

// Displays
float Brightness();           // -1 if the monitor does not accept it (DDC/CI)
void SetBrightness(float v);
struct Mode { int w, h; };
std::vector<Mode> Resolutions();
Mode CurrentResolution();
bool SetResolution(Mode m);
int RefreshRate();
std::vector<int> RefreshRates();
bool SetRefreshRate(int hz);
float ScaleFactor();          // 1.0, 1.25...

// Wallpaper
std::wstring Wallpaper();
bool SetWallpaper(const std::wstring& path);
int WallpaperFit();               // DESKTOP_WALLPAPER_POSITION (without Explorer: read from the registry)
void SetWallpaperFit(int pos);
std::vector<std::wstring> WallpaperChoices();

// About
struct Info { std::wstring computer, cpu, gpu, windows, build, model, ram, user, fullName; };
const Info& About();
struct Disk { std::wstring root, label; ULONGLONG total, free; };
std::vector<Disk> Disks();

// Startup items (HKCU Run + StartupApproved, as in Task Manager)
struct Startup { std::wstring name, command; bool enabled; };
std::vector<Startup> StartupItems();
void SetStartupEnabled(const std::wstring& name, bool on);

// Appearance
int Theme();                  // 0 light, 1 dark
void SetTheme(int t);

// Keyboard and mouse
int KeyRepeat();              // 0..31
void SetKeyRepeat(int v);
int KeyDelay();               // 0..3
void SetKeyDelay(int v);
int MouseSpeed();             // 1..20
void SetMouseSpeed(int v);
int DoubleClickMs();
void SetDoubleClickMs(int ms);
bool ButtonsSwapped();
void SetButtonsSwapped(bool s);
int WheelLines();
void SetWheelLines(int n);
bool SnapEnabled();
void SetSnapEnabled(bool on);

// Users and printers
std::vector<std::wstring> LocalUsers();
std::vector<std::wstring> Printers();
std::wstring DefaultPrinter();
void SetPrinterDefault(const std::wstring& name);

ID2D1Bitmap* AccountPicture();  // account photo (nullptr if none)
}
