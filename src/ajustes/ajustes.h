//System Settings — the macOS Sequoia visual adjustment app (own shell).
//Reuses the frameless window, drawing (gfx), shadow and text field from Finder.
#pragma once
#include "../finder/finder.h"
#include <functional>
#include <map>
#include <memory>

namespace aj {

//A line within a group (rounded box), like in Mac Settings lists.
enum class Kind { Value, Toggle, Popup, Slider, Link, Button, Custom };
struct Ctx;  //colors, fonts and brush of the current frame (main.cpp)

struct Row {
    Kind kind = Kind::Value;
    std::wstring label, detail;          //detail: gray text, smaller, below the label
    wchar_t icon = 0;                    //colored square icon on the left (optional)
    UINT32 iconColor = 0;                //0xRRGGBB of the square
    bool enabled = true;
std::function<std::wstring()> value;                                   //Value/Popup/Link: text on the right
    std::function<bool()> get; std::function<void(bool)> set;              //Toggle
    std::vector<std::wstring> options;                                     //Popup
    std::function<int()> getIdx; std::function<void(int)> setIdx;          //Popup
    float min = 0, max = 1;                                                //Slider
std::function<float()> getF; std::function<void(float)> setF;          //Slider (setF on drop and drag)
    std::wstring minGlyph, maxGlyph;                                       //Slider: labels/icons at the ends
    bool hasDef = false; float def = 0;                                    //Slider: default value ("Default" mark at the bottom and magnet when dragging)
    std::function<void()> click;                                           //Link/button
std::wstring button;                                                   //Button: button text on the right
    float height = 0;                                                      //Custom: height (pt); in the others, > 0 sets the height
    bool noLine = false;                                                   //without the divider above (continues the top line)
    bool gg = false;                                                       //Slider/Popup in macOS 27 design (Appearance)
std::function<D2D1_COLOR_F(int)> dot;                                  //macOS 27 popup: option dot (a < 0: "automatic" gradient)
    std::function<void(Ctx&, D2D1_RECT_F)> draw;                           //Custom
    std::function<void(D2D1_POINT_2F, D2D1_RECT_F)> clickAt;               //Custom: click (point, line area)
};

structGroup {
    std::wstring title, subtitle;  //bold title above box (optional)
    std::vector<Row> rows;
bool box = true;               //false: no box (e.g. the background image grid)
};

struct Page {
    std::wstring title;
    std::vector<Group> groups;
};

using Builder = std::function<Page()>;

struct Ctx {
    ID2D1DeviceContext*dc;
    ID2D1SolidColorBrush*br;
    bool dark;
    D2D1_COLOR_F text, text2, text3, accent, line, group, control;
    IDWriteTextFormat *body, *note, *bold, *title, *glyph, *glyphSmall, *center, *noteCenter;
IDWriteTextFormat*noteBoldCenter = nullptr;  //11 pt bold, centered (label chosen from macOS 27 thumbnails)
};

void Push(const std::wstring& title, Builder b);  //open a subpage (with Back)
void Rebuild();                                   //rebuild the current page (values have changed)
void Redraw();
HWNDWindow();
void NaInterface(std::function<void()> f);       //run f on the interface thread (for one thread: Setting/SetSetting are not for multiple threads)
bool Dark();
D2D1_COLOR_F Accent();
void OpenUri(const std::wstring& uri);            //ms-settings:..., files, URLs

//Design reused by pages (main.cpp)
void Text(Ctx& c, const std::wstring& s, D2D1_RECT_F r, IDWriteTextFormat*tf, D2D1_COLOR_F col);
void Tile(Ctx& c, D2D1_RECT_F r, wchar_t glyph, UINT32 color, const std::wstring& symbol = L"");  //colored square with white icon (SF Symbol if applicable)
ID2D1Bitmap*BitmapFromFile(const std::wstring& path, UINT maxPx);  //thumbnail (cache); nullptr if you haven't uploaded it yet
int Menu(D2D1_RECT_F anchor, const std::vector<std::wstring>& opts, int cur);  //Mac menu under anchor (DIP); index or -1
void PopupBadge(Ctx& c, float cx, float cy);  //⌃⌄ (on Tahoe, in a gray circle), as in line menus
void ButtonFace(Ctx& c, D2D1_RECT_F b, const std::wstring& label);  //common button (on Tahoe, gray capsule)
//Shell settings (Dock, menu bar...): %APPDATA%\Shell\ajustes.txt
std::wstring Setting(const wchar_t*key, const wchar_t*def);
void SetSetting(const wchar_t*key, const std::wstring& v);  //save and tell shell to reload

} //aj namespace

//----pages.cpp: the sidebar and content of each page
struct SideItem {
    std::wstring name;
    wchar_t glyph;
    UINT32 color;
    aj::Builder build;
int group;              //items with the same number stay together (space between groups)
    std::wstring keywords;  //Search
    std::wstring id;        //--page=<id> and ms-settings links
};
std::vector<SideItem>& SidebarItems();
int SidebarIndexFor(const std::wstring& idOrUri);  //-1 if none
void OpenUpdatePage();  //General > Software Update (--page=update)
std::wstring SymbolFor(const std::wstring& label);  //SF Symbol (icons\symbols) of the item, "" if there is no

//----system.cpp: what each page reads and changes in Windows
namespace sys {
//Seam
float Volume();               //0..1 (standard output)
void SetVolume(float v);
bool Muted();
void SetMuted(bool m);
float InputVolume();
void SetInputVolume(float v);
struct AudioDev { std::wstring id, name; bool isDefault; };
std::vector<AudioDev> AudioDevices(bool output);
bool SetDefaultAudio(const std::wstring& id);

//And in (Walanib)
struct WifiNet { std::wstring ssid; int signal; bool secure, known, connected; };
bool WifiPresent();
std::wstring WifiCurrent();   //"" was disconnected
std::vector<WifiNet> WifiNetworks();  //from the last scan (requests another one in the background)
bool WifiConnect(const std::wstring& ssid, const std::wstring& password, bool secure);
void WifiDisconnect();
//Radios (Windows.Devices.Radios): Wi-Fi and Bluetooth on/off
enum Radio { RADIO_WIFI, RADIO_BT };
int RadioState(Radio r);      //1 on, 0 off, -1 does not exist (still loading: -2)
void SetRadio(Radio r, bool on);

//Bluetooth
struct BtDev { std::wstring name; bool connected; ULONG cls; };
std::vector<BtDev> BluetoothDevices();

//Network
struct NetIf { std::wstring name, kind, ip; bool up; };
std::vector<NetIf> Interfaces();

//Energy
int PowerMode();              //0 economia, 1 equilibrado, 2 desempenho
void SetPowerMode(int m);
int DisplayOffMinutes();      //0 = never
void SetDisplayOffMinutes(int m);
int SleepMinutes();
void SetSleepMinutes(int m);
bool HasBattery(int*percent, bool*charging);

//Screens
float Brightness();           //-1 if the monitor does not accept (DDC/CI)
void SetBrightness(float v);
struct Mode { int w, h; };
std::vector<Mode> Resolutions();
Mode CurrentResolution();
bool SetResolution(Mode m);
int RefreshRate();
std::vector<int> RefreshRates();
bool SetRefreshRate(int hz);
float ScaleFactor();          //1.0, 1.25...

//Background image
std::wstring Wallpaper();
bool SetWallpaper(const std::wstring& path);
int WallpaperFit();               //DESKTOP WALLPAPER POSITRON (without Explorer: registry side)
void SetWallpaperFit(int pos);
std::vector<std::wstring> WallpaperChoices();

//On
struct Info { std::wstring computer, cpu, gpu, windows, build, model, ram, user, fullName; };
const Info& About();
struct Disk { std::wstring root, label; ULONGLONG total, free; };
std::vector<Disk> Disks();

//Startup Items (HKCU Run + StartupApproved, as in Task Manager)
struct Startup { std::wstring name, command; bool enabled; };
std::vector<Startup> StartupItems();
void SetStartupEnabled(const std::wstring& name, bool on);

//Appearance
int Theme();                  //0 claro, 1 escuro
void SetTheme(int t);

//Keyboard and mouse
int KeyRepeat();              //0..31
void SetKeyRepeat(int v);
int KeyDelay();               //0..3
void SetKeyDelay(int v);
int MouseSpeed();             //1..20
void SetMouseSpeed(int v);
int DoubleClickMs();
void SetDoubleClickMs(int ms);
bool ButtonsSwapped();
void SetButtonsSwapped(bool s);
int WheelLines();
void SetWheelLines(int n);
bool SnapEnabled();
void SetSnapEnabled(bool on);

//Users and printers
std::vector<std::wstring> LocalUsers();
std::vector<std::wstring> Printers();
std::wstring DefaultPrinter();
void SetPrinterDefault(const std::wstring& name);

ID2D1Bitmap*AccountPicture();  //account photo (nullptr if there is none)
}