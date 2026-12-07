// Menu bar at the top, like on macOS Sequoia: logo (system menu), active app name in
// bold, the app's menus; on the right the status icons (tray), network, Spotlight, Control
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
static bool g_desligouBarra;   // the bar was hidden by barra_desligada (BarraVolta only brings it back in that case)
static void BarraVolta();      // the option was turned off: the bar comes back (further below)
static void TiqueOcultar();  // hide the bar automatically (further below, outside the namespace)
namespace {

const float BAR_PT_SEQUOIA = 26;  // bar height (screens without a notch; a bit taller than the Mac's 24 pt, for large screens)
// Tahoe: 30 pt, measured on macOS 26 (macOS26-Theme-Reference guide, sections 13 and 35: frame.maxY − visibleFrame.maxY)
// Leopard: 22 pt, the Mac OS X 10.5 bar
// issue #68: Settings > Control Center > "Menu bar height" (barra_altura = menor | padrao | maior): -3 or
// +6 pt over the theme's. Read at most once per second (BAR_PT is used on every draw).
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
// Tahoe (guide, section 35): each item on the right = the icon + ~8 pt of breathing room on each side (31–42 pt per item)
#define PAD (liquid::On() ? 8.f : PAD_SEQUOIA)

bool g_overflow;  // macOS 27: some tray icon didn't fit in the bar (shows the »)
enum Kind { K_LOGO, K_APP, K_MENU, K_TRAY, K_NET, K_SPOT, K_CC, K_CLOCK, K_LETRA, K_MORE, K_BATT, K_SOUND, K_BT, K_INPUT, K_SIRI, K_STATS };
struct Hit { D2D1_RECT_F r; Kind kind; int index; };

HWND g_bar, g_owner;            // g_bar: the primary monitor's bar
// One bar per monitor (like on the Mac), all with the same content. Each one has its own surface and its
// clickable items; g_cur is the one being drawn/clicked right now (nullptr = the primary), and g_s/g_hits
// point to its own.
struct BarState { ui::Surface s; std::vector<Hit> hits; };
std::map<HWND, BarState> g_state;
std::vector<HWND> g_extras;     // bars of the other monitors
HWND g_cur, g_openBar;
HWND Cur() { return g_cur ? g_cur : g_bar; }
#define g_s (g_state[Cur()].s)
#define g_hits (g_state[Cur()].hits)
int g_open = -1;                 // index in g_hits of the item with an open menu (in the g_openBar bar)
int g_vaoE = 0, g_vaoD = 0;      // bar at the bottom: the Dock's stretch on its line (px of the bar window); 0-0 = on top
HWND g_fg;                       // active app window (excluding ours)
std::wstring g_appName = L"Finder";
std::vector<std::wstring> g_titles;   // menus of the active app
std::vector<int> g_hmenuIndices;    // real index in the HMENU for each visible title
HMENU g_hmenu;                   // the app's real Win32 menu (if any)
bool g_finderActive = true;
bool g_onDesktop = true;         // desktop/home screen active (no app window in front)
IDWriteTextFormat *g_tf, *g_tfBold, *g_tfIcon, *g_tfBadge;

// Like on the Mac, the bar shows little: the tray icons only appear if the user pins them
// ("Show in menu bar"); the others stay in the arrow's list. Saved by name (tip).
std::vector<std::wstring> Shown() {
    std::vector<std::wstring> v;
    std::wstring s = shell::Setting(L"barra_icones", L"");
    size_t a = 0, b;
    while ((b = s.find(L'|', a)) != std::wstring::npos) { if (b > a) v.push_back(s.substr(a, b - a)); a = b + 1; }
    if (a < s.size()) v.push_back(s.substr(a));
    return v;
}
// Electron apps (Discord) set the icon without a tip: "(sem nome)" appeared in the list and it couldn't be pinned, because the
// empty name disappears when reading barra_icones (issue #30). Without a tip, the owning program's name is used (Discord.exe -> Discord): it's stable
// and comes without reading the disk. Cached per window and process (a closed window's number can come back in another app).
std::wstring ProgramaDoIcone(HWND h) {
    DWORD pid = 0;
    if (!h || !GetWindowThreadProcessId(h, &pid) || !pid) return L"";
    static std::map<std::pair<HWND, DWORD>, std::wstring> nomes;
    auto chave = std::make_pair(h, pid);
    if (auto it = nomes.find(chave); it != nomes.end()) return it->second;
    std::wstring nome;
    if (HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        wchar_t b[MAX_PATH]; DWORD n = MAX_PATH;
        if (QueryFullProcessImageNameW(p, 0, b, &n)) {
            nome = b;
            nome = nome.substr(nome.find_last_of(L'\\') + 1);
            if (nome.size() > 4 && !_wcsicmp(nome.c_str() + nome.size() - 4, L".exe")) nome.resize(nome.size() - 4);
            if (!nome.empty()) nome[0] = towupper(nome[0]);
        }
        CloseHandle(p);
    }
    if (nomes.size() > 256) nomes.clear();
    return nomes[chave] = nome;
}
std::wstring TrayKey(const TrayIcon& t) {  // stable name: the tip up to the first line break or ":"; without a tip, the program
    std::wstring k = t.tip.substr(0, t.tip.find_first_of(L"\r\n:"));
    while (!k.empty() && k.back() == L' ') k.pop_back();
    return k.empty() ? ProgramaDoIcone(t.hwnd) : k;
}
// The key stored since issue #237: "@programa" (plus "#{GUID}" when the icon has a GUID). Apps that change the tip
// while running (Vikey: "Vikey", "Vikey – Tiếng Việt", "Vikey – English") went back to the arrow on every change, because the
// key was the tip. The uid is left out: some apps randomize one every time they open (MSI Afterburner). The old keys
// (the tip) remain valid until the icon is pinned again.
std::wstring TrayId(const TrayIcon& t) {
    std::wstring p = ProgramaDoIcone(t.hwnd);
    if (p.empty()) return L"";
    static const GUID zero{};
    if (memcmp(&t.guid, &zero, sizeof(GUID))) {
        wchar_t g[64] = {};
        if (StringFromGUID2(t.guid, g, 64)) return L"@" + p + L"#" + g;
    }
    return L"@" + p;
}
bool IsShown(const TrayIcon& t) {
    if (shell::Setting(L"barra_icones_todos", L"0") == L"1") return true;  // Control Center: "Always in the menu bar"
    std::wstring k = TrayKey(t), id = TrayId(t);
    for (auto& s : Shown()) if (!_wcsicmp(s.c_str(), k.c_str()) || (!id.empty() && !_wcsicmp(s.c_str(), id.c_str()))) return true;
    return false;
}
void SetShown(const TrayIcon& t, bool on) {
    auto v = Shown();
    std::wstring k = TrayKey(t), id = TrayId(t);
    v.erase(std::remove_if(v.begin(), v.end(), [&](const std::wstring& x) { return !_wcsicmp(x.c_str(), k.c_str()) || (!id.empty() && !_wcsicmp(x.c_str(), id.c_str())); }), v.end());
    if (on) v.push_back(id.empty() ? k : id);
    std::wstring out;
    for (auto& x : v) { if (!out.empty()) out += L"|"; out += x; }
    shell::SetSetting(L"barra_icones", out);
}

std::wstring Clean(const wchar_t* s, std::wstring* shortcut = nullptr) {
    std::wstring out;
    for (const wchar_t* p = s; *p; p++) {
        if (*p == L'\t') { if (shortcut) *shortcut = p + 1; break; }
        if (*p == L'&') { if (p[1] == L'&') { out += L'&'; p++; } continue; }
        out += *p;
    }
    return out;
}

// ---- keys for the generic menus (apps without a Win32 menu): sent to the active app
void SendKeys(std::initializer_list<WORD> keys) {
    std::vector<INPUT> in;
    for (WORD k : keys) { INPUT i{ INPUT_KEYBOARD }; i.ki.wVk = k; in.push_back(i); }
    for (auto it = std::rbegin(keys); it != std::rend(keys); ++it) { INPUT i{ INPUT_KEYBOARD }; i.ki.wVk = *it; i.ki.dwFlags = KEYEVENTF_KEYUP; in.push_back(i); }
    SendInput((UINT)in.size(), in.data(), sizeof(INPUT));
}

struct KeyCmd { int id; const wchar_t* label; const wchar_t* shortcut; std::initializer_list<WORD> keys; };
// ids 1000+: keyboard shortcuts sent to the app
const KeyCmd g_keyCmds[] = {
    { 1001, L"Nova Janela", L"Ctrl+N", { VK_CONTROL, 'N' } },
    { 1002, L"Abrir…", L"Ctrl+O", { VK_CONTROL, 'O' } },
    { 1003, L"Fechar Janela", L"Ctrl+W", { VK_CONTROL, 'W' } },
    { 1004, L"Salvar", L"Ctrl+S", { VK_CONTROL, 'S' } },
    { 1005, L"Imprimir…", L"Ctrl+P", { VK_CONTROL, 'P' } },
    { 1010, L"Desfazer", L"Ctrl+Z", { VK_CONTROL, 'Z' } },
    { 1011, L"Refazer", L"Ctrl+Y", { VK_CONTROL, 'Y' } },
    { 1012, L"Recortar", L"Ctrl+X", { VK_CONTROL, 'X' } },
    { 1013, L"Copiar", L"Ctrl+C", { VK_CONTROL, 'C' } },
    { 1014, L"Colar", L"Ctrl+V", { VK_CONTROL, 'V' } },
    { 1015, L"Selecionar Tudo", L"Ctrl+A", { VK_CONTROL, 'A' } },
    { 1016, L"Buscar", L"Ctrl+F", { VK_CONTROL, 'F' } },
    { 1020, L"Nova Aba", L"Ctrl+T", { VK_CONTROL, 'T' } },
    { 1021, L"Nova Pasta", L"Ctrl+Shift+N", { VK_CONTROL, VK_SHIFT, 'N' } },
    { 1022, L"Obter Informações", L"Ctrl+I", { VK_CONTROL, 'I' } },
    { 1023, L"Mover para o Lixo", L"Delete", { VK_DELETE } },
    { 1030, L"como Ícones", L"Ctrl+1", { VK_CONTROL, '1' } },
    { 1031, L"como Lista", L"Ctrl+2", { VK_CONTROL, '2' } },
    { 1032, L"como Colunas", L"Ctrl+3", { VK_CONTROL, '3' } },
    { 1033, L"como Galeria", L"Ctrl+4", { VK_CONTROL, '4' } },
    { 1034, L"Mostrar Opções de Visualização", L"Ctrl+J", { VK_CONTROL, 'J' } },
    { 1040, L"Voltar", L"Alt+←", { VK_MENU, VK_LEFT } },
    { 1041, L"Avançar", L"Alt+→", { VK_MENU, VK_RIGHT } },
    { 1042, L"Pasta Superior", L"Ctrl+↑", { VK_CONTROL, VK_UP } },
    { 1043, L"Ir para a Pasta…", L"Ctrl+Shift+G", { VK_CONTROL, VK_SHIFT, 'G' } },
    { 1051, L"Ajustes…", L"Ctrl+,", { VK_CONTROL, VK_OEM_COMMA } },
    // the apps' own menus for apps without a Win32 menu (AppMenus): each one's Windows shortcuts
    { 5001, L"Nova Janela Anônima", L"Ctrl+Shift+N", { VK_CONTROL, VK_SHIFT, 'N' } },
    { 5002, L"Reabrir Aba Fechada", L"Ctrl+Shift+T", { VK_CONTROL, VK_SHIFT, 'T' } },
    { 5003, L"Abrir Arquivo…", L"Ctrl+O", { VK_CONTROL, 'O' } },
    { 5004, L"Abrir Local…", L"Ctrl+L", { VK_CONTROL, 'L' } },
    { 5005, L"Fechar Janela", L"Ctrl+Shift+W", { VK_CONTROL, VK_SHIFT, 'W' } },
    { 5006, L"Fechar Aba", L"Ctrl+W", { VK_CONTROL, 'W' } },
    { 5007, L"Salvar Página Como…", L"Ctrl+S", { VK_CONTROL, 'S' } },
    { 5010, L"Sempre Mostrar a Barra de Favoritos", L"Ctrl+Shift+B", { VK_CONTROL, VK_SHIFT, 'B' } },
    { 5011, L"Parar", L"Esc", { VK_ESCAPE } },
    { 5012, L"Recarregar Esta Página", L"Ctrl+R", { VK_CONTROL, 'R' } },
    { 5013, L"Forçar Recarregamento", L"Ctrl+Shift+R", { VK_CONTROL, VK_SHIFT, 'R' } },
    { 5014, L"Entrar em Tela Cheia", L"F11", { VK_F11 } },
    { 5015, L"Tamanho Real", L"Ctrl+0", { VK_CONTROL, '0' } },
    { 5016, L"Ampliar", L"Ctrl+=", { VK_CONTROL, VK_OEM_PLUS } },
    { 5017, L"Reduzir", L"Ctrl+-", { VK_CONTROL, VK_OEM_MINUS } },
    { 5018, L"Ferramentas do Desenvolvedor", L"Ctrl+Shift+I", { VK_CONTROL, VK_SHIFT, 'I' } },
    { 5019, L"Ver Código-Fonte", L"Ctrl+U", { VK_CONTROL, 'U' } },
    { 5020, L"Página Inicial", L"Alt+Home", { VK_MENU, VK_HOME } },
    { 5021, L"Mostrar Histórico Completo", L"Ctrl+H", { VK_CONTROL, 'H' } },
    { 5022, L"Limpar Dados de Navegação…", L"Ctrl+Shift+Del", { VK_CONTROL, VK_SHIFT, VK_DELETE } },
    { 5030, L"Gerenciador de Favoritos", L"Ctrl+Shift+O", { VK_CONTROL, VK_SHIFT, 'O' } },
    { 5031, L"Adicionar Esta Página aos Favoritos…", L"Ctrl+D", { VK_CONTROL, 'D' } },
    { 5032, L"Adicionar Todas as Abas aos Favoritos…", L"Ctrl+Shift+D", { VK_CONTROL, VK_SHIFT, 'D' } },
    { 5040, L"Selecionar Próxima Aba", L"Ctrl+Tab", { VK_CONTROL, VK_TAB } },
    { 5041, L"Selecionar Aba Anterior", L"Ctrl+Shift+Tab", { VK_CONTROL, VK_SHIFT, VK_TAB } },
    { 5050, L"Downloads", L"Ctrl+J", { VK_CONTROL, 'J' } },
    { 5051, L"Gerenciador de Tarefas", L"Shift+Esc", { VK_SHIFT, VK_ESCAPE } },
    { 5070, L"Refazer", L"Ctrl+Shift+Z", { VK_CONTROL, VK_SHIFT, 'Z' } },
    { 5071, L"Recarregar", L"Ctrl+R", { VK_CONTROL, 'R' } },
    { 5072, L"Busca Rápida", L"Ctrl+K", { VK_CONTROL, 'K' } },
    { 5080, L"Nova Conversa", L"Ctrl+N", { VK_CONTROL, 'N' } },
    { 5081, L"Novo Grupo", L"Ctrl+Shift+N", { VK_CONTROL, VK_SHIFT, 'N' } },
    // Spotify
    { 5100, L"Nova Playlist", L"Ctrl+N", { VK_CONTROL, 'N' } },
    { 5101, L"Reproduzir/Pausar", L"Espaço", { VK_SPACE } },
    { 5102, L"Próxima", L"Ctrl+→", { VK_CONTROL, VK_RIGHT } },
    { 5103, L"Anterior", L"Ctrl+←", { VK_CONTROL, VK_LEFT } },
    { 5104, L"Aumentar Volume", L"Ctrl+↑", { VK_CONTROL, VK_UP } },
    { 5105, L"Diminuir Volume", L"Ctrl+↓", { VK_CONTROL, VK_DOWN } },
    { 5106, L"Repetir", L"Ctrl+R", { VK_CONTROL, 'R' } },
    { 5107, L"Aleatório", L"Ctrl+S", { VK_CONTROL, 'S' } },
    { 5108, L"Buscar", L"Ctrl+K", { VK_CONTROL, 'K' } },
    // VS Code
    { 5120, L"Novo Arquivo", L"Ctrl+N", { VK_CONTROL, 'N' } },
    { 5121, L"Nova Janela", L"Ctrl+Shift+N", { VK_CONTROL, VK_SHIFT, 'N' } },
    { 5122, L"Salvar Como…", L"Ctrl+Shift+S", { VK_CONTROL, VK_SHIFT, 'S' } },
    { 5123, L"Fechar Editor", L"Ctrl+W", { VK_CONTROL, 'W' } },
    { 5124, L"Substituir", L"Ctrl+H", { VK_CONTROL, 'H' } },
    { 5125, L"Buscar nos Arquivos", L"Ctrl+Shift+F", { VK_CONTROL, VK_SHIFT, 'F' } },
    { 5126, L"Paleta de Comandos…", L"Ctrl+Shift+P", { VK_CONTROL, VK_SHIFT, 'P' } },
    { 5127, L"Explorador", L"Ctrl+Shift+E", { VK_CONTROL, VK_SHIFT, 'E' } },
    { 5128, L"Controle do Código-Fonte", L"Ctrl+Shift+G", { VK_CONTROL, VK_SHIFT, 'G' } },
    { 5129, L"Extensões", L"Ctrl+Shift+X", { VK_CONTROL, VK_SHIFT, 'X' } },
    { 5130, L"Ir para Arquivo…", L"Ctrl+P", { VK_CONTROL, 'P' } },
    { 5131, L"Ir para Linha…", L"Ctrl+G", { VK_CONTROL, 'G' } },
    { 5132, L"Iniciar Depuração", L"F5", { VK_F5 } },
    { 5133, L"Executar sem Depurar", L"Ctrl+F5", { VK_CONTROL, VK_F5 } },
    { 5134, L"Barra Lateral", L"Ctrl+B", { VK_CONTROL, 'B' } },
};

ctxmenu::Item K(int id) {
    for (auto& k : g_keyCmds) if (k.id == id) { ctxmenu::Item i; i.label = Tr(k.label); i.id = id; i.shortcut = Tr(k.shortcut); return i; }
    return {};
}
ctxmenu::Item I(const std::wstring& label, int id, bool disabled = false, bool checked = false) {
    ctxmenu::Item i; i.label = label; i.id = id; i.disabled = disabled; i.checked = checked; return i;
}
ctxmenu::Item Sep() { ctxmenu::Item i; i.separator = true; return i; }

// ---- the app's real Win32 menu → items of our menu
//
// issue #115: this read does SendMessageTimeoutW and Sleep loops to the app that owns the menu; on the
// bar's thread (which is also the Dock's), a slow or hung app froze the bar for seconds on every click.
// It runs on an auxiliary thread with a deadline (3 s): once the deadline is passed, whatever was already read is returned.
// Each item read from the app's menu records where it is (menu and position): our menu's ID is 0x40000000 + the index here.
// In "by position" menus (MNS_NOTIFYBYPOS) the item IDs are usually 0 or repeated.
struct ItemDoApp { HMENU menu; int pos; UINT id; };
std::mutex g_itensMx;
std::vector<ItemDoApp> g_itens;
const int ID_DO_APP = 0x40000000;

// Item chosen in an app's menu: what Windows does when the menu belongs to it. Issue #144 (After Effects: the menu
// opened, but the item did nothing): a menu with MNS_NOTIFYBYPOS receives WM_MENUCOMMAND (position + menu), not
// WM_COMMAND, and some apps only act after seeing the item highlighted (WM_MENUSELECT) and the menu closed. On a thread:
// the app may take a while to respond.
void MandaComando(HWND target, int nosso) {
    ItemDoApp it{};
    {
        std::lock_guard<std::mutex> l(g_itensMx);
        int k = nosso - ID_DO_APP;
        if (k < 0 || k >= (int)g_itens.size()) return;
        it = g_itens[k];
    }
    std::thread([target, it] {
        MENUINFO mi{ sizeof(mi) }; mi.fMask = MIM_STYLE;
        bool porPos = IsMenu(it.menu) && GetMenuInfo(it.menu, &mi) && (mi.dwStyle & MNS_NOTIFYBYPOS);
        // Issue #359 (After Effects again): the app only accepts the command inside the "menu loop", as when its menu
        // is really opened. The same sequence Windows sends: enter the loop, open the bar and the submenu,
        // highlight the item, close and leave the loop; the command comes last.
        auto envia = [&](UINT m, WPARAM w, LPARAM l) { SendMessageTimeoutW(target, m, w, l, SMTO_ABORTIFHUNG, 200, nullptr); };
        HMENU barra = GetMenu(target);
        envia(WM_ENTERMENULOOP, FALSE, 0);
        if (IsMenu(barra)) envia(WM_INITMENU, (WPARAM)barra, 0);
        if (IsMenu(it.menu)) {
            envia(WM_INITMENUPOPUP, (WPARAM)it.menu, 0);
            envia(WM_MENUSELECT, MAKEWPARAM(porPos ? it.pos : it.id, 0), (LPARAM)it.menu);
        }
        envia(WM_MENUSELECT, MAKEWPARAM(0, 0xFFFF), 0);  // the menu closed
        if (IsMenu(it.menu)) envia(WM_UNINITMENUPOPUP, (WPARAM)it.menu, 0);
        envia(WM_EXITMENULOOP, FALSE, 0);
        if (porPos) PostMessageW(target, WM_MENUCOMMAND, (WPARAM)it.pos, (LPARAM)it.menu);
        else PostMessageW(target, WM_COMMAND, MAKEWPARAM(it.id, 0), 0);
        Log(L"menu do app: item %u (posição %d) -> %ls", it.id, it.pos, porPos ? L"WM_MENUCOMMAND" : L"WM_COMMAND");
    }).detach();
}

std::vector<ctxmenu::Item> FromHmenu(HMENU m, int depth, HWND fg, DWORD prazo) {
    std::vector<ctxmenu::Item> out;
    int n = GetMenuItemCount(m);
    for (int k = 0; k < n; k++) {
        if ((int)(GetTickCount() - prazo) >= 0) break;  // deadline passed: keep what was already read
        wchar_t buf[256] = {};
        MENUITEMINFOW mi{ sizeof(mi) };
        mi.fMask = MIIM_STRING | MIIM_FTYPE | MIIM_STATE | MIIM_ID | MIIM_SUBMENU;
        mi.dwTypeData = buf; mi.cch = 255;
        if (!GetMenuItemInfoW(m, k, TRUE, &mi)) continue;
        if (mi.fType & MFT_SEPARATOR) { if (!out.empty() && !out.back().separator) out.push_back(Sep()); continue; }
        if (mi.fType & MFT_OWNERDRAW || !buf[0]) continue;
        ctxmenu::Item it;
        it.label = Clean(buf, &it.shortcut);
        {   // our menu's ID points to the real item (MandaComando)
            std::lock_guard<std::mutex> l(g_itensMx);
            it.id = ID_DO_APP + (int)g_itens.size();
            g_itens.push_back({ m, k, mi.wID });
        }
        it.disabled = (mi.fState & (MFS_DISABLED | MFS_GRAYED)) != 0;
        it.checked = (mi.fState & MFS_CHECKED) != 0;
        if (mi.hSubMenu) {
            if (fg) {
                // some apps only fill the submenu when their item is highlighted (Ableton leaves "*" in the
                // recent sets until it receives WM_MENUSELECT); then it waits a bit if it's still the placeholder
                SendMessageTimeoutW(fg, WM_MENUSELECT, MAKEWPARAM(k, MF_POPUP | MF_HILITE), (LPARAM)m, SMTO_ABORTIFHUNG, 200, nullptr);
                SendMessageTimeoutW(fg, WM_INITMENUPOPUP, (WPARAM)mi.hSubMenu, k, SMTO_ABORTIFHUNG, 200, nullptr);
                for (int t = 0; t < 12 && (int)(GetTickCount() - prazo) < 0; t++) {
                    wchar_t first[8] = {};
                    GetMenuStringW(mi.hSubMenu, 0, first, 8, MF_BYPOSITION);
                    if (wcscmp(first, L"*")) break;
                    SendMessageTimeoutW(fg, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 100, nullptr);
                    Sleep(15);
                }
            }
            if (depth == 0) it.sub = FromHmenu(mi.hSubMenu, 1, fg, prazo);
            else {  // our menu has one submenu level: the deeper ones come in flattened
                out.push_back(Sep());
                for (auto& c : FromHmenu(mi.hSubMenu, 2, fg, prazo)) out.push_back(c);
                out.push_back(Sep());
                continue;
            }
        }
        out.push_back(it);
    }
    while (!out.empty() && out.back().separator) out.pop_back();
    return out;
}

// state of the asynchronous read of the app's menu (issue #115): one click at a time; the result comes back via
// WM_BARMENU. While a read is in flight, another click on a menu title is ignored (the read usually
// takes tens of ms; the bar and the Dock keep responding).
const UINT WM_BARMENU = WM_APP + 46;  // lParam: MenuLido*
struct MenuLido { std::vector<ctxmenu::Item> items; int hit; HWND target; };
std::atomic<bool> g_lendoMenu{ false };

App* ActiveApp() {
    if (g_finderActive || !g_fg) for (auto& a : apps::list) if (a.finder) return &a;
    return g_fg ? apps::OfWindow(g_fg) : nullptr;
}

// ---- system status for the right side of the bar
bool WifiName(std::wstring& ssid) {
    HANDLE h = nullptr; DWORD ver = 0;
    if (WlanOpenHandle(2, nullptr, &ver, &h) != ERROR_SUCCESS) return false;
    bool ok = false;
    PWLAN_INTERFACE_INFO_LIST list = nullptr;
    if (WlanEnumInterfaces(h, nullptr, &list) == ERROR_SUCCESS) {
        for (DWORD i = 0; i < list->dwNumberOfItems && !ok; i++) {
            auto& info = list->InterfaceInfo[i];
            if (info.isState != wlan_interface_state_connected) continue;
            // Connected is the adapter's state. The network name, since Windows 11 24H2, only comes out with the location
            // permission turned on (without it the query fails): before this it became "not connected" (issue #40)
            ok = true;
            PWLAN_CONNECTION_ATTRIBUTES ca = nullptr; DWORD sz = 0;
            if (WlanQueryInterface(h, &info.InterfaceGuid, wlan_intf_opcode_current_connection, nullptr, &sz, (PVOID*)&ca, nullptr) == ERROR_SUCCESS && ca) {
                auto& s = ca->wlanAssociationAttributes.dot11Ssid;
                std::string a((const char*)s.ucSSID, s.uSSIDLength);  // the name comes in UTF-8
                int n = MultiByteToWideChar(CP_UTF8, 0, a.c_str(), (int)a.size(), nullptr, 0);
                ssid.resize(n);
                MultiByteToWideChar(CP_UTF8, 0, a.c_str(), (int)a.size(), ssid.data(), n);
                WlanFreeMemory(ca);
            }
        }
        WlanFreeMemory(list);
    }
    WlanCloseHandle(h, nullptr);
    return ok;
}

// System status for the right-side icons (re-read every second; Bluetooth every 10 s)
struct Status {
    bool wlan = false, wifiOn = false, wired = false;
    bool batt = false, charging = false; int pct = 100;
    bool bt = false;
    bool sound = false, muted = false, phones = false; float vol = 0;
    HKL hkl = nullptr;
    DWORD btAt = 0;
    std::wstring ssid;
    int cpu = -1, gpu = -1, ram = -1, disk = -1;  // issue #44: usage in % (-1 = not read)
} g_st;

// issue #44: what the bar shows of the system usage (bits: 1 CPU, 2 GPU, 4 memory, 8 disk). The interface decides
// (it reads the Settings); the status thread only reads what's turned on.
std::atomic<int> g_usoQuer{ 0 };
void LerUso(Status& st) {
    int q = g_usoQuer.load();
    // CPU: busy time between two reads (every second)
    static ULONGLONG ocioso0, total0;
    if (q & 1) {
        FILETIME fi, fk, fu;
        if (GetSystemTimes(&fi, &fk, &fu)) {
            auto v = [](FILETIME f) { return ((ULONGLONG)f.dwHighDateTime << 32) | f.dwLowDateTime; };
            ULONGLONG ocioso = v(fi), total = v(fk) + v(fu);  // the kernel time already includes the idle time
            if (total0 && total > total0) st.cpu = (int)std::lround(100.0 * (1.0 - (double)(ocioso - ocioso0) / (double)(total - total0)));
            st.cpu = std::clamp(st.cpu, -1, 100);
            ocioso0 = ocioso; total0 = total;
        }
    } else { st.cpu = -1; total0 = 0; }
    // GPU: Windows' "GPU Engine" counter (the same as Task Manager's), 3D engine summed across all apps
    static PDH_HQUERY pq; static PDH_HCOUNTER pc; static bool pdhOk, pdhTentou;
    if (q & 2) {
        if (!pdhTentou) {
            pdhTentou = true;
            pdhOk = PdhOpenQueryW(nullptr, 0, &pq) == ERROR_SUCCESS &&
                    PdhAddEnglishCounterW(pq, L"\\GPU Engine(*engtype_3D)\\Utilization Percentage", 0, &pc) == ERROR_SUCCESS;
            if (pdhOk) PdhCollectQueryData(pq);
        } else if (pdhOk && PdhCollectQueryData(pq) == ERROR_SUCCESS) {
            DWORD sz = 0, n = 0;
            if (PdhGetFormattedCounterArrayW(pc, PDH_FMT_DOUBLE, &sz, &n, nullptr) == PDH_MORE_DATA && sz) {
                std::vector<BYTE> buf(sz);
                auto* it = (PDH_FMT_COUNTERVALUE_ITEM_W*)buf.data();
                if (PdhGetFormattedCounterArrayW(pc, PDH_FMT_DOUBLE, &sz, &n, it) == ERROR_SUCCESS) {
                    double soma = 0;
                    for (DWORD i = 0; i < n; i++) if (it[i].FmtValue.CStatus == PDH_CSTATUS_VALID_DATA || it[i].FmtValue.CStatus == PDH_CSTATUS_NEW_DATA) soma += it[i].FmtValue.doubleValue;
                    st.gpu = std::clamp((int)std::lround(soma), 0, 100);
                }
            }
        }
    } else st.gpu = -1;
    // memory: the load Windows reports
    if (q & 4) { MEMORYSTATUSEX ms{ sizeof(ms) }; st.ram = GlobalMemoryStatusEx(&ms) ? (int)ms.dwMemoryLoad : -1; }
    else st.ram = -1;
    // disk: how much of the Windows disk is used (every 30 s; changes slowly)
    static DWORD discoAt;
    if (q & 8) {
        if (!discoAt || st.disk < 0 || GetTickCount() - discoAt > 30000) {
            discoAt = GetTickCount();
            wchar_t win[MAX_PATH] = L"C:\\";
            if (GetWindowsDirectoryW(win, MAX_PATH) >= 3) win[3] = 0;
            ULARGE_INTEGER livre{}, total{};
            st.disk = GetDiskFreeSpaceExW(win, nullptr, &total, &livre) && total.QuadPart ? (int)std::lround(100.0 * (1.0 - (double)livre.QuadPart / (double)total.QuadPart)) : -1;
        }
    } else { st.disk = -1; discoAt = 0; }
}

bool WifiName(std::wstring& ssid);
std::atomic<bool> g_audioStale{ false };  // the default output changed: re-read the audio object now

void LerStatus(Status& st) {
    static DWORD wifiAt, audioAt;
    static IAudioEndpointVolume* vol;  // the same audio object between reads (before: created and released every second)
    DWORD now = GetTickCount();
    // Wi-Fi: is there an adapter? is it connected? (every 5 s)
    if (!wifiAt || now - wifiAt > 5000) {
        wifiAt = now;
        st.wlan = false;
        HANDLE h = nullptr; DWORD ver = 0;
        if (WlanOpenHandle(2, nullptr, &ver, &h) == ERROR_SUCCESS) {
            PWLAN_INTERFACE_INFO_LIST list = nullptr;
            if (WlanEnumInterfaces(h, nullptr, &list) == ERROR_SUCCESS) { st.wlan = list->dwNumberOfItems > 0; WlanFreeMemory(list); }
            WlanCloseHandle(h, nullptr);
        }
        st.ssid.clear();
        st.wifiOn = st.wlan && WifiName(st.ssid);
        // cable plugged in (Ethernet adapter with network)? Then disconnected Wi-Fi doesn't appear in the bar
        st.wired = false;
        ULONG sz = 16 * 1024;
        std::vector<BYTE> buf(sz);
        DWORD rc = GetAdaptersInfo((IP_ADAPTER_INFO*)buf.data(), &sz);
        if (rc == ERROR_BUFFER_OVERFLOW) { buf.resize(sz); rc = GetAdaptersInfo((IP_ADAPTER_INFO*)buf.data(), &sz); }
        if (rc == NO_ERROR)  // Ethernet adapter with gateway = cable connected to the network
            for (auto* a = (IP_ADAPTER_INFO*)buf.data(); a; a = a->Next)
                if (a->Type == MIB_IF_TYPE_ETHERNET && strcmp(a->GatewayList.IpAddress.String, "0.0.0.0") && a->GatewayList.IpAddress.String[0]) { st.wired = true; break; }
    }
    // battery (only on machines that have one)
    SYSTEM_POWER_STATUS ps{};
    if (GetSystemPowerStatus(&ps) && !(ps.BatteryFlag & 128) && ps.BatteryFlag != 255 && ps.BatteryLifePercent <= 100) {
        st.batt = true; st.pct = ps.BatteryLifePercent; st.charging = ps.ACLineStatus == 1;
    } else st.batt = false;
    // Bluetooth: is there a radio?
    if (!st.btAt || GetTickCount() - st.btAt > 10000) {
        st.btAt = GetTickCount();
        BLUETOOTH_FIND_RADIO_PARAMS fp{ sizeof(fp) }; HANDLE radio = nullptr;
        HBLUETOOTH_RADIO_FIND f = BluetoothFindFirstRadio(&fp, &radio);
        st.bt = f != nullptr;
        if (radio) CloseHandle(radio);
        if (f) BluetoothFindRadioClose(f);
    }
    LerUso(st);
    // sound: volume and mute every second (cheap, on the stored object); the default output and whether it's a headphone every 10 s
    bool fresh = false;
    if (g_audioStale.exchange(false)) audioAt = 0;
    if (vol && audioAt && now - audioAt < 10000) {
        BOOL mute = FALSE;
        if (SUCCEEDED(vol->GetMute(&mute)) && SUCCEEDED(vol->GetMasterVolumeLevelScalar(&st.vol))) { st.muted = mute; fresh = true; }
    }
    if (!fresh) {
    audioAt = now;
    if (vol) { vol->Release(); vol = nullptr; }
    st.sound = false;
    IMMDeviceEnumerator* en = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en)))) {
        IMMDevice* dev = nullptr;
        if (SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev))) {
            if (SUCCEEDED(dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, (void**)&vol))) {
                BOOL mute = FALSE; vol->GetMute(&mute); vol->GetMasterVolumeLevelScalar(&st.vol);
                st.muted = mute; st.sound = true;
            }
            IPropertyStore* ps2 = nullptr;
            st.phones = false;
            if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &ps2))) {
                static const PROPERTYKEY formFactor = { { 0x1da5d803, 0xd492, 0x4edd, { 0x8c, 0x23, 0xe0, 0xc0, 0xff, 0xee, 0x7f, 0x0e } }, 0 };
                PROPVARIANT v; PropVariantInit(&v);
                if (SUCCEEDED(ps2->GetValue(formFactor, &v)) && v.vt == VT_UI4) st.phones = v.ulVal == 3 || v.ulVal == 5;  // headphones / headset
                PropVariantClear(&v);
                ps2->Release();
            }
            dev->Release();
        }
        en->Release();
    }
    }
}

// Everything above asks a Windows service (WLAN, network, Bluetooth, audio) and waits for the answer. On the UI
// thread, with the PC busy, the whole Shell would freeze: WlanOpenHandle took 3.6 s (stack from 2026-11-22, 15:14).
// A single thread reads; the UI takes the last answer and redraws when a different one arrives.
const UINT WM_BARSTATUS = WM_APP + 42;
std::mutex g_stMx;
Status g_stLido;

void PedeStatus() {
    static HANDLE pedido = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    static std::once_flag uma;
    std::call_once(uma, [] {
        std::thread([] {
            CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            Status st;
            while (WaitForSingleObject(pedido, INFINITE) == WAIT_OBJECT_0) {
                LerStatus(st);
                bool mudou;
                {
                    std::lock_guard<std::mutex> l(g_stMx);
                    const Status& a = g_stLido;
                    mudou = a.wlan != st.wlan || a.wifiOn != st.wifiOn || a.wired != st.wired || a.batt != st.batt || a.charging != st.charging ||
                            a.pct != st.pct || a.bt != st.bt || a.sound != st.sound || a.muted != st.muted || a.phones != st.phones ||
                            a.vol != st.vol || a.ssid != st.ssid || a.cpu != st.cpu || a.gpu != st.gpu || a.ram != st.ram || a.disk != st.disk;
                    g_stLido = st;
                }
                if (mudou && g_bar) PostMessageW(g_bar, WM_BARSTATUS, 0, 0);
            }
        }).detach();
    });
    // issue #44: what to read of system usage (the Settings are only read here, on the UI thread)
    g_usoQuer = (shell::Setting(L"barra_cpu", L"0") == L"1" ? 1 : 0) | (shell::Setting(L"barra_gpu", L"0") == L"1" ? 2 : 0) |
                (shell::Setting(L"barra_memoria", L"0") == L"1" ? 4 : 0) | (shell::Setting(L"barra_disco", L"0") == L"1" ? 8 : 0);
    SetEvent(pedido);
}

void PegaStatus() {
    { std::lock_guard<std::mutex> l(g_stMx); g_st = g_stLido; }
    // input source (keyboard) of the foreground app
    HWND fg = GetForegroundWindow();
    g_st.hkl = GetKeyboardLayout(fg ? GetWindowThreadProcessId(fg, nullptr) : 0);
}

void RefreshStatus() {
    if (shell::Setting(L"barra_bluetooth", L"0") == L"1" || !shell::Setting(L"barra_baterias_bt", L"").empty())
        central::RefreshBluetoothBatteries();
    PedeStatus();
    PegaStatus();
}

// "A" for the US keyboard (the Mac's "ABC"), otherwise the country code of the layout (BR, PT, ES…)
std::wstring InputBadge(HKL hkl) {
    WORD layout = HIWORD((ULONG_PTR)hkl), lang = LOWORD((ULONG_PTR)hkl);
    if ((layout & 0xF000) == 0xF000) layout = lang;  // alternate layout: uses the language
    if (layout == 0x0409) return L"A";
    wchar_t name[LOCALE_NAME_MAX_LENGTH] = {};
    if (LCIDToLocaleName(MAKELCID(layout, SORT_DEFAULT), name, LOCALE_NAME_MAX_LENGTH, 0) ||
        LCIDToLocaleName(MAKELCID(lang, SORT_DEFAULT), name, LOCALE_NAME_MAX_LENGTH, 0)) {
        std::wstring n = name;
        size_t d = n.find(L'-');
        std::wstring c = d != std::wstring::npos ? n.substr(d + 1, 2) : n.substr(0, 2);
        for (auto& ch : c) ch = towupper(ch);
        return c;
    }
    return L"?";
}
std::wstring LayoutName(HKL hkl) {
    wchar_t name[LOCALE_NAME_MAX_LENGTH] = {}, disp[128] = {};
    LCIDToLocaleName(MAKELCID(LOWORD((ULONG_PTR)hkl), SORT_DEFAULT), name, LOCALE_NAME_MAX_LENGTH, 0);
    GetLocaleInfoEx(name, LOCALE_SLOCALIZEDDISPLAYNAME, disp, 128);
    std::wstring r = disp[0] ? disp : name;
    if (HIWORD((ULONG_PTR)hkl) == 0x0416) r += L" (ABNT2)";
    return r;
}

IAudioEndpointVolume* Volume() {
    IMMDeviceEnumerator* en = nullptr;
    IAudioEndpointVolume* vol = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en)))) {
        IMMDevice* dev = nullptr;
        if (SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev))) {
            dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, (void**)&vol);
            dev->Release();
        }
        en->Release();
    }
    return vol;
}

std::wstring ClockText() {
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t day[16] = {}, mon[16] = {};
    const wchar_t* loc = idioma::Locale();
    GetDateFormatEx(loc, 0, &st, L"ddd", day, 16, nullptr);
    GetDateFormatEx(loc, 0, &st, L"MMM", mon, 16, nullptr);
    std::wstring d = day, m = mon;
    if (idioma::Pt() && !d.empty() && d.back() != L'.') d += L'.';
    if (idioma::Pt() && !m.empty() && m.back() != L'.') m += L'.';
    wchar_t buf[64];
    if (liquid::Leopard()) {
        // Leopard: only the weekday and the time ("Mon 6:45 PM" in the 10.5 screenshot), in the user's time format
        wchar_t tm[32] = {};
        GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &st, nullptr, tm, 32);
        std::wstring dd = day;
        if (!dd.empty() && dd.back() == L'.') dd.pop_back();
        if (!dd.empty()) dd[0] = towupper(dd[0]);
        swprintf_s(buf, L"%ls %ls", dd.c_str(), tm);
        return buf;
    }
    // relogio_segundos (issue #38, like the Mac's "Show seconds"): 14:05:09; relogio_formato (issue #43): 2:05 PM
    std::wstring hora = shell::Hora(st, shell::Setting(L"relogio_segundos", L"0") == L"1");
    const wchar_t* hm = hora.c_str();
    if (shell::Setting(L"relogio_curto", L"0") == L"1") swprintf_s(buf, L"%ls", hm);
    else if (idioma::En()) swprintf_s(buf, L"%ls %ls %d  %ls", d.c_str(), m.c_str(), st.wDay, hm);  // Tue Nov 10
    else if (idioma::Pt()) swprintf_s(buf, L"%ls %d de %ls  %ls", d.c_str(), st.wDay, m.c_str(), hm);
    else swprintf_s(buf, L"%ls  %ls", idioma::Date(st, idioma::D_WEEKDAY_SHORT).c_str(), hm);  // ven. 20 nov., 11月20日(金)
    return buf;
}

// ---- status icons: HICON → premultiplied BGRA (drawn over black and over white)
struct IconCache { HICON icon; UINT px; std::vector<BYTE> bgra; };
std::vector<IconCache> g_iconCache;

const std::vector<BYTE>& IconPixels(HICON ic, UINT px) {
    for (auto& c : g_iconCache) if (c.icon == ic && c.px == px) return c.bgra;
    if (g_iconCache.size() > 64) g_iconCache.clear();
    // drawn 4× larger and reduced by averaging each 4×4 block (anti-aliasing): at 1080p (17 px) DrawIconEx
    // stretched the 16/32 px icon with nearest-neighbor and the edge came out jagged
    const UINT SS = 4, R = px * SS;
    BITMAPINFO bi{}; bi.bmiHeader = { sizeof(BITMAPINFOHEADER), (LONG)R, -(LONG)R, 1, 32, BI_RGB };
    void *pb, *pw;
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP b = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &pb, nullptr, 0);
    HBITMAP w = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &pw, nullptr, 0);
    IconCache c{ ic, px, std::vector<BYTE>(px * px * 4) };
    if (!b || !w || !pb || !pw) {
        if (b) DeleteObject(b);
        if (w) DeleteObject(w);
        DeleteDC(dc);
        g_iconCache.push_back(std::move(c));
        return g_iconCache.back().bgra;
    }
    memset(pw, 0xFF, R * R * 4);
    HGDIOBJ old = SelectObject(dc, b); DrawIconEx(dc, 0, 0, ic, R, R, 0, nullptr, DI_NORMAL);
    SelectObject(dc, w); DrawIconEx(dc, 0, 0, ic, R, R, 0, nullptr, DI_NORMAL);
    SelectObject(dc, old);
    auto* B = (BYTE*)pb; auto* W = (BYTE*)pw;
    for (UINT y = 0; y < px; y++)
        for (UINT x = 0; x < px; x++) {
            UINT sb = 0, sg = 0, sr = 0, sa = 0;
            for (UINT dy = 0; dy < SS; dy++)
                for (UINT dx = 0; dx < SS; dx++) {
                    size_t i = ((size_t)(y * SS + dy) * R + (x * SS + dx)) * 4;
                    int a = 255 - std::clamp((W[i + 1] - B[i + 1]), 0, 255);  // alpha = 1 - (white - black)
                    sb += B[i + 0]; sg += B[i + 1]; sr += B[i + 2]; sa += (UINT)a;
                }
            const UINT n = SS * SS;
            size_t o = ((size_t)y * px + x) * 4;
            c.bgra[o + 3] = (BYTE)((sa + n / 2) / n);
            c.bgra[o + 0] = (BYTE)std::min<UINT>((sb + n / 2) / n, c.bgra[o + 3]);
            c.bgra[o + 1] = (BYTE)std::min<UINT>((sg + n / 2) / n, c.bgra[o + 3]);
            c.bgra[o + 2] = (BYTE)std::min<UINT>((sr + n / 2) / n, c.bgra[o + 3]);
        }
    DeleteObject(b); DeleteObject(w); DeleteDC(dc);
    g_iconCache.push_back(std::move(c));
    return g_iconCache.back().bgra;
}

// ---- stylized (monochrome SVG) and custom menu bar icons
std::atomic<int> g_trayIconRev{ 0 };
int g_dragTrayIdx = -1;
HWND g_dragBar = nullptr;
float g_dragStartX = 0.f;
bool g_dragMoved = false;

bool CmdHeld() {
    return (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
}

std::wstring LowerStr(std::wstring s) {
    for (auto& c : s) c = towlower(c);
    return s;
}
std::wstring SanitizeTrayKey(std::wstring s) {
    s = LowerStr(std::move(s));
    for (auto& c : s) if (c < 32 || wcschr(L"\\/:*?\"<>|", c)) c = L'_';
    while (!s.empty() && (s.back() == L' ' || s.back() == L'.')) s.pop_back();
    while (!s.empty() && s.front() == L' ') s.erase(0, 1);
    return s;
}
std::wstring TrayFileKey(const TrayIcon& t) {
    std::wstring p = SanitizeTrayKey(ProgramaDoIcone(t.hwnd));
    return p.empty() ? SanitizeTrayKey(TrayKey(t)) : p;
}
std::vector<std::wstring> LoadTrayOrder() {
    std::vector<std::wstring> v;
    std::wstring s = shell::Setting(L"barra_icones_ordem", L"");
    size_t a = 0, b;
    while ((b = s.find(L'|', a)) != std::wstring::npos) { if (b > a) v.push_back(s.substr(a, b - a)); a = b + 1; }
    if (a < s.size()) v.push_back(s.substr(a));
    return v;
}
void SaveTrayOrder(const std::vector<std::wstring>& order) {
    std::wstring out;
    for (auto& k : order) {
        if (k.empty()) continue;
        if (!out.empty()) out += L"|";
        out += k;
    }
    shell::SetSetting(L"barra_icones_ordem", out);
}
std::vector<int> OrderedVisibleTrayIndices() {
    std::vector<int> vis;
    for (int i = 0; i < (int)tray::icons.size(); i++) {
        auto& t = tray::icons[i];
        if (t.hidden || !t.icon || !IsShown(t) || tray::IsPrivacy(t)) continue;
        vis.push_back(i);
    }
    auto saved = LoadTrayOrder();
    if (saved.empty()) return vis;
    std::vector<int> ordered;
    std::vector<bool> used(vis.size(), false);
    for (auto& sk : saved) {
        for (size_t j = 0; j < vis.size(); j++) {
            if (used[j]) continue;
            if (!_wcsicmp(TrayFileKey(tray::icons[vis[j]]).c_str(), sk.c_str())) {
                ordered.push_back(vis[j]);
                used[j] = true;
            }
        }
    }
    for (size_t j = 0; j < vis.size(); j++) if (!used[j]) ordered.push_back(vis[j]);
    return ordered;
}
std::wstring MenubarBuiltinDir() {
    size_t sl = shell::dir.find_last_of(L'\\');
    if (sl == std::wstring::npos) return L"";
    return shell::dir.substr(0, sl) + L"\\icones\\menubar\\";
}
std::wstring MenubarCustomDir() {
    static std::wstring d;
    if (d.empty()) {
        PWSTR p = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &p))) {
            d = std::wstring(p) + L"\\Shell\\icones-menubar\\";
            CoTaskMemFree(p);
        }
    }
    return d;
}
std::wstring BuiltinTraySlug(const TrayIcon& t) {
    std::wstring exe = LowerStr(ProgramaDoIcone(t.hwnd));
    std::wstring tip = LowerStr(TrayKey(t));
    std::wstring fullTip = LowerStr(t.tip);
    auto has = [&](const wchar_t* kw) {
        return exe.find(kw) != std::wstring::npos || tip.find(kw) != std::wstring::npos || fullTip.find(kw) != std::wstring::npos;
    };
    auto eq = [&](const wchar_t* kw) {
        return exe == kw || tip == kw;
    };
    if (has(L"clash-verge") || has(L"clash verge") || has(L"verge-mihomo")) return L"clash-verge";
    if (has(L"clash") || has(L"mihomo") || has(L"flclash")) return L"clash";
    if (has(L"claude")) return L"claude";
    if (has(L"codex") || has(L"chatgpt") || has(L"openai")) return L"codex";
    if (has(L"antigravity")) return L"antigravity";
    if (has(L"figma")) return L"figma";
    if (has(L"notion")) return L"notion";
    if (has(L"eagle")) return L"eagle";
    if (has(L"wechat") || has(L"weixin") || has(L"\x5FAE\x4FE1")) return L"wechat";
    if (has(L"youdaodict") || has(L"youdao") || has(L"\x6709\x9053")) return L"youdaodict";
    if (has(L"onedrive")) return L"onedrive";
    if (has(L"googledrive") || has(L"google drive")) return L"googledrive";
    if (has(L"icloud")) return L"icloud";
    if (has(L"dropbox")) return L"dropbox";
    if (has(L"discord")) return L"discord";
    if (has(L"telegram")) return L"telegram";
    if (has(L"whatsapp")) return L"whatsapp";
    if (has(L"qqmusic") || has(L"qq music") || has(L"qq\x97F3\x4E50")) return L"qqmusic";
    if (eq(L"qq") || eq(L"tim") || has(L"tencent qq") || tip.rfind(L"qq ", 0) == 0 || tip.rfind(L"qq(", 0) == 0) return L"qq";
    if (eq(L"line") || tip.rfind(L"line ", 0) == 0) return L"line";
    if (has(L"outlook") || eq(L"olk")) return L"outlook";
    if (has(L"docker")) return L"docker";
    if (has(L"nvidia") || has(L"nvcontainer") || has(L"nvtray") || has(L"geforce")) return L"nvidia";
    if (has(L"cloudflare") || has(L"warp-cli")) return L"cloudflare";
    if (has(L"sunshine")) return L"sunshine";
    if (has(L"streamdeck") || has(L"stream deck")) return L"streamdeck";
    if (has(L"logioptions") || has(L"logi options") || has(L"logitech")) return L"logioptions";
    if (has(L"flexdesigner") || has(L"flex designer")) return L"flexdesigner";
    if (has(L"grammarly")) return L"grammarly";
    if (has(L"spotify")) return L"spotify";
    if (has(L"cloudmusic") || has(L"netease") || has(L"\x7F51\x6613\x4E91")) return L"neteasemusic";
    if (has(L"steam")) return L"steam";
    if (has(L"epicgames") || has(L"epic games")) return L"epicgames";
    if (has(L"battle.net") || has(L"battlenet")) return L"battlenet";
    if (has(L"ubisoft") || eq(L"upc")) return L"ubisoft";
    if (has(L"powertoys awake") || (has(L"awake") && (exe.find(L"powertoys") != std::wstring::npos || fullTip.find(L"powertoys") != std::wstring::npos))) return L"powertoys-awake";
    if (has(L"powertoys")) return L"powertoys";
    if (has(L"asus")) return L"asus";
    if (has(L"bluetooth")) return L"bluetooth";
    if (has(L"phone link") || has(L"yourphone") || has(L"phoneexperiencehost")) return L"iphone";
    if (has(L"xunlei") || has(L"thunder") || has(L"\x8FC5\x96F7")) return L"xunlei";
    if (has(L"baidunetdisk") || has(L"baidu netdisk") || has(L"\x767E\x5EA6\x7F51\x76D8")) return L"baidunetdisk";
    if (has(L"aliyundrive") || has(L"aliyun drive") || has(L"adrive") || has(L"\x963F\x91CC\x4E91\x76D8")) return L"aliyundrive";
    if (has(L"quarkclouddrive") || has(L"quark drive") || has(L"quark") || has(L"\x5938\x514B\x7F51\x76D8")) return L"quarkdrive";
    if (has(L"uu_agent") || has(L"uubooster") || has(L"uu booster") || has(L"uu\x52A0\x901F\x5668")) return L"uu";
    if (has(L"vortex")) return L"vortex";
    return L"";
}
std::wstring BuiltinTraySvgPath(const TrayIcon& t) {
    std::wstring slug = BuiltinTraySlug(t);
    if (slug.empty()) return L"";
    std::wstring dir = MenubarBuiltinDir();
    if (dir.empty()) return L"";
    std::wstring f = dir + slug + L".svg";
    return GetFileAttributesW(f.c_str()) != INVALID_FILE_ATTRIBUTES ? f : L"";
}
std::wstring CustomTrayIconPath(const std::wstring& key) {
    if (key.empty()) return L"";
    std::wstring dir = MenubarCustomDir();
    if (dir.empty()) return L"";
    std::wstring svg = dir + key + L".svg";
    if (GetFileAttributesW(svg.c_str()) != INVALID_FILE_ATTRIBUTES) return svg;
    std::wstring png = dir + key + L".png";
    if (GetFileAttributesW(png.c_str()) != INVALID_FILE_ATTRIBUTES) return png;
    return L"";
}
bool DeleteCustomTrayFiles(const std::wstring& key) {
    if (key.empty()) return false;
    std::wstring dir = MenubarCustomDir();
    if (dir.empty()) return false;
    bool any = false;
    if (DeleteFileW((dir + key + L".svg").c_str())) any = true;
    if (DeleteFileW((dir + key + L".png").c_str())) any = true;
    return any;
}
std::map<std::wstring, std::wstring> LoadTrayModeOverrides() {
    std::map<std::wstring, std::wstring> m;
    std::wstring s = shell::Setting(L"barra_icone_modos", L"");
    size_t a = 0;
    while (a < s.size()) {
        size_t b = s.find(L'|', a);
        std::wstring tok = b == std::wstring::npos ? s.substr(a) : s.substr(a, b - a);
        size_t eq = tok.find(L'=');
        if (eq != std::wstring::npos && eq > 0 && eq + 1 < tok.size())
            m[LowerStr(tok.substr(0, eq))] = LowerStr(tok.substr(eq + 1));
        if (b == std::wstring::npos) break;
        a = b + 1;
    }
    return m;
}
std::wstring GetTrayModeOverride(const std::wstring& key) {
    auto m = LoadTrayModeOverrides();
    auto it = m.find(LowerStr(key));
    return it == m.end() ? L"" : it->second;
}
void SetTrayModeOverride(const std::wstring& key, const std::wstring& mode) {
    if (key.empty()) return;
    auto m = LoadTrayModeOverrides();
    std::wstring k = LowerStr(key);
    if (mode.empty()) m.erase(k);
    else m[k] = LowerStr(mode);
    std::wstring out;
    for (auto& [mk, mv] : m) {
        if (!out.empty()) out += L"|";
        out += mk + L"=" + mv;
    }
    shell::SetSetting(L"barra_icone_modos", out);
}
bool TrayStyleIsMinimal() { return shell::Setting(L"barra_icone_estilo", L"minimal") == L"minimal"; }
bool TrayOriginalGrayscale() { return shell::Setting(L"barra_icone_cinza", L"1") != L"0"; }

enum TrayVisualKind { TV_ORIGINAL, TV_STYLIZED, TV_CUSTOM };
struct TrayVisual { TrayVisualKind kind = TV_ORIGINAL; std::wstring path; };

TrayVisual EffectiveTrayVisual(const TrayIcon& t) {
    std::wstring key = TrayFileKey(t);
    if (std::wstring custom = CustomTrayIconPath(key); !custom.empty()) return { TV_CUSTOM, custom };
    if (std::wstring builtin = BuiltinTraySvgPath(t); !builtin.empty()) {
        std::wstring ov = GetTrayModeOverride(key);
        bool useMinimal = ov.empty() ? TrayStyleIsMinimal() : (ov == L"minimal");
        if (useMinimal) return { TV_STYLIZED, builtin };
    }
    return { TV_ORIGINAL, L"" };
}

static void ResampleSquare(const std::vector<BYTE>& src, UINT sw, UINT sh, UINT px, float fillRatio, std::vector<BYTE>& out) {
    out.assign((size_t)px * px * 4, 0);
    if (!sw || !sh || !px) return;
    float target = std::max(1.f, px * fillRatio);
    float ox = (px - target) * 0.5f, oy = (px - target) * 0.5f;
    for (UINT y = 0; y < px; y++) {
        float ny = (y + 0.5f - oy) / target;
        if (ny < 0.f || ny >= 1.f) continue;
        float sy0 = std::max(0.f, (y - oy) / target * sh);
        float sy1 = std::min((float)sh, (y + 1.f - oy) / target * sh);
        int iy0 = std::clamp((int)std::floor(sy0), 0, (int)sh - 1);
        int iy1 = std::clamp((int)std::ceil(sy1) - 1, iy0, (int)sh - 1);
        for (UINT x = 0; x < px; x++) {
            float nx = (x + 0.5f - ox) / target;
            if (nx < 0.f || nx >= 1.f) continue;
            float sx0 = std::max(0.f, (x - ox) / target * sw);
            float sx1 = std::min((float)sw, (x + 1.f - ox) / target * sw);
            int ix0 = std::clamp((int)std::floor(sx0), 0, (int)sw - 1);
            int ix1 = std::clamp((int)std::ceil(sx1) - 1, ix0, (int)sw - 1);
            float acc[4] = {}, wsum = 0.f;
            for (int yy = iy0; yy <= iy1; yy++) {
                float wy = std::min(sy1, (float)(yy + 1)) - std::max(sy0, (float)yy);
                if (wy <= 0.f) continue;
                for (int xx = ix0; xx <= ix1; xx++) {
                    float wx = std::min(sx1, (float)(xx + 1)) - std::max(sx0, (float)xx);
                    if (wx <= 0.f) continue;
                    float w = wx * wy;
                    size_t i = ((size_t)yy * sw + xx) * 4;
                    for (int c = 0; c < 4; c++) acc[c] += src[i + c] * w;
                    wsum += w;
                }
            }
            if (wsum > 0.f) {
                size_t o = ((size_t)y * px + x) * 4;
                for (int c = 0; c < 4; c++) out[o + c] = (BYTE)std::clamp((int)std::lround(acc[c] / wsum), 0, 255);
            }
        }
    }
}

bool RasterizeSvg(const std::wstring& path, UINT px, std::vector<BYTE>& out) {
    out.assign((size_t)px * px * 4, 0);
    const UINT R = std::max<UINT>(128, px * 4);
    std::vector<BYTE> hi((size_t)R * R * 4, 0);
    IWICImagingFactory* wic = nullptr;
    ID2D1Factory1* d2d = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) return false;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), nullptr, (void**)&d2d))) {
        wic->Release(); return false;
    }
    bool ok = false;
    IWICBitmap* bmp = nullptr;
    ID2D1RenderTarget* rt = nullptr;
    ID2D1DeviceContext5* dc = nullptr;
    IStream* in = nullptr;
    ID2D1SvgDocument* svg = nullptr;
    if (SUCCEEDED(wic->CreateBitmap(R, R, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bmp))) {
        auto props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        if (SUCCEEDED(d2d->CreateWicBitmapRenderTarget(bmp, props, &rt)) &&
            SUCCEEDED(rt->QueryInterface(&dc)) &&
            SUCCEEDED(SHCreateStreamOnFileEx(path.c_str(), STGM_READ | STGM_SHARE_DENY_NONE, 0, FALSE, nullptr, &in)) &&
            SUCCEEDED(dc->CreateSvgDocument(in, D2D1::SizeF((float)R, (float)R), &svg)) && svg) {
            ID2D1SvgElement* root = nullptr;
            svg->GetRoot(&root);
            if (root) {
                D2D1_SVG_VIEWBOX vb{};
                bool hasVb = root->IsAttributeSpecified(L"viewBox") &&
                             SUCCEEDED(root->GetAttributeValue(L"viewBox", D2D1_SVG_ATTRIBUTE_POD_TYPE_VIEWBOX, &vb, sizeof(vb))) &&
                             vb.width > 0 && vb.height > 0;
                if (!hasVb) {
                    D2D1_SVG_LENGTH w{ 0, D2D1_SVG_LENGTH_UNITS_NUMBER }, h{ 0, D2D1_SVG_LENGTH_UNITS_NUMBER };
                    root->GetAttributeValue(L"width", &w);
                    root->GetAttributeValue(L"height", &h);
                    if (w.value > 0 && h.value > 0 && w.units == D2D1_SVG_LENGTH_UNITS_NUMBER) {
                        vb = { 0, 0, w.value, h.value };
                        root->SetAttributeValue(L"viewBox", D2D1_SVG_ATTRIBUTE_POD_TYPE_VIEWBOX, &vb, sizeof(vb));
                    }
                }
                root->SetAttributeValue(L"width", D2D1_SVG_LENGTH{ (float)R, D2D1_SVG_LENGTH_UNITS_NUMBER });
                root->SetAttributeValue(L"height", D2D1_SVG_LENGTH{ (float)R, D2D1_SVG_LENGTH_UNITS_NUMBER });
                root->Release();
            }
            dc->BeginDraw();
            dc->Clear(D2D1::ColorF(0, 0, 0, 0));
            dc->DrawSvgDocument(svg);
            if (SUCCEEDED(dc->EndDraw()))
                ok = SUCCEEDED(bmp->CopyPixels(nullptr, R * 4, (UINT)hi.size(), hi.data()));
        }
    }
    if (svg) svg->Release();
    if (in) in->Release();
    if (dc) dc->Release();
    if (rt) rt->Release();
    if (bmp) bmp->Release();
    d2d->Release();
    wic->Release();
    if (!ok) return false;
    UINT rw = R, rh = R;
    ui::TrimToSquare(rw, rh, hi);
    ResampleSquare(hi, rw, rh, px, 0.94f, out);
    return true;
}

bool LoadRasterTrayIcon(const std::wstring& path, UINT px, std::vector<BYTE>& out) {
    UINT w = 0, h = 0;
    std::vector<BYTE> src;
    if (!ui::LoadPhoto(path, 256, w, h, src) || !w || !h || src.size() < (size_t)w * h * 4) return false;
    if (w != h) {
        UINT s = std::max(w, h);
        std::vector<BYTE> sq((size_t)s * s * 4, 0);
        UINT ox = (s - w) / 2, oy = (s - h) / 2;
        for (UINT y = 0; y < h; y++) memcpy(&sq[(((size_t)(y + oy)) * s + ox) * 4], &src[(size_t)y * w * 4], (size_t)w * 4);
        src.swap(sq); w = h = s;
    }
    out.assign((size_t)px * px * 4, 0);
    for (UINT y = 0; y < px; y++) {
        float sy = ((y + 0.5f) * h / px) - 0.5f;
        int y0 = std::clamp((int)std::floor(sy), 0, (int)h - 1), y1 = std::min(y0 + 1, (int)h - 1);
        float fy = std::clamp(sy - y0, 0.f, 1.f);
        for (UINT x = 0; x < px; x++) {
            float sx = ((x + 0.5f) * w / px) - 0.5f;
            int x0 = std::clamp((int)std::floor(sx), 0, (int)w - 1), x1 = std::min(x0 + 1, (int)w - 1);
            float fx = std::clamp(sx - x0, 0.f, 1.f);
            size_t i00 = ((size_t)y0 * w + x0) * 4, i10 = ((size_t)y0 * w + x1) * 4;
            size_t i01 = ((size_t)y1 * w + x0) * 4, i11 = ((size_t)y1 * w + x1) * 4;
            size_t o = ((size_t)y * px + x) * 4;
            for (int c = 0; c < 4; c++) {
                float v0 = src[i00 + c] * (1 - fx) + src[i10 + c] * fx;
                float v1 = src[i01 + c] * (1 - fx) + src[i11 + c] * fx;
                out[o + c] = (BYTE)std::clamp((int)std::lround(v0 * (1 - fy) + v1 * fy), 0, 255);
            }
        }
    }
    return true;
}

bool IsMonochromePixels(const std::vector<BYTE>& p) {
    bool white = true, black = true, any = false;
    for (size_t k = 0; k + 3 < p.size(); k += 4) {
        if (p[k + 3] < 64) continue;
        any = true;
        for (int c = 0; c < 3; c++) {
            white &= p[k + c] >= p[k + 3] * 0.85f;
            black &= p[k + c] <= p[k + 3] * 0.15f;
        }
    }
    return any && (white || black);
}

void TintMonochrome(std::vector<BYTE>& p, bool dark, float darkAlpha, float lightAlpha) {
    const BYTE ink = dark ? 255 : 0;
    const float mul = dark ? darkAlpha : lightAlpha;
    for (size_t k = 0; k + 3 < p.size(); k += 4) {
        float a = (p[k + 3] / 255.f) * mul;
        BYTE c = (BYTE)std::lround(ink * a);
        p[k] = p[k + 1] = p[k + 2] = c;
        p[k + 3] = (BYTE)std::lround(a * 255.f);
    }
}

void ApplyGrayscaleFilter(std::vector<BYTE>& mono, bool dark) {
    float lmin = 1, lmax = 0;
    for (size_t k = 0; k + 3 < mono.size(); k += 4) {
        float a = mono[k + 3] / 255.f;
        if (a < 0.5f) continue;
        float l = std::clamp((0.2126f * mono[k + 2] + 0.7152f * mono[k + 1] + 0.0722f * mono[k]) / 255.f / a, 0.f, 1.f);
        lmin = std::min(lmin, l); lmax = std::max(lmax, l);
    }
    bool detail = lmax - lmin > 0.25f;
    BYTE ink = dark ? 255 : 0;
    for (size_t k = 0; k + 3 < mono.size(); k += 4) {
        float a = mono[k + 3] / 255.f;
        if (a <= 0.004f) { mono[k] = mono[k + 1] = mono[k + 2] = mono[k + 3] = 0; continue; }
        float oa = a;
        if (detail) {
            float l = std::clamp((0.2126f * mono[k + 2] + 0.7152f * mono[k + 1] + 0.0722f * mono[k]) / 255.f / a, 0.f, 1.f);
            float t = std::clamp((l - lmin) / (lmax - lmin), 0.f, 1.f);
            oa = a * (dark ? 0.30f + 0.70f * t : 1.f - 0.70f * t);
        }
        oa *= dark ? 0.96f : 0.88f;
        BYTE c = (BYTE)std::lround(ink * oa);
        mono[k] = mono[k + 1] = mono[k + 2] = c;
        mono[k + 3] = (BYTE)std::lround(oa * 255);
    }
}

struct FileIconCacheKey {
    std::wstring path;
    UINT px = 0;
    bool dark = false;
    bool forMenu = false;
    int rev = 0;
    bool operator<(const FileIconCacheKey& o) const {
        return std::tie(path, px, dark, forMenu, rev) < std::tie(o.path, o.px, o.dark, o.forMenu, o.rev);
    }
};
std::map<FileIconCacheKey, std::vector<BYTE>> g_fileIconCache;

std::vector<BYTE> ResolveTrayPixels(const TrayIcon& t, UINT px, bool dark, bool forMenu) {
    TrayVisual vis = EffectiveTrayVisual(t);
    if (vis.kind == TV_STYLIZED || vis.kind == TV_CUSTOM) {
        FileIconCacheKey ck{ vis.path, px, dark, forMenu, g_trayIconRev.load() };
        if (auto it = g_fileIconCache.find(ck); it != g_fileIconCache.end()) return it->second;
        if (g_fileIconCache.size() > 128) g_fileIconCache.clear();
        std::wstring ext = vis.path.size() > 4 ? LowerStr(vis.path.substr(vis.path.size() - 4)) : L"";
        std::vector<BYTE> p;
        bool ok = (ext == L".svg") ? RasterizeSvg(vis.path, px, p) : LoadRasterTrayIcon(vis.path, px, p);
        if (ok && p.size() == (size_t)px * px * 4) {
            if (vis.kind == TV_STYLIZED || IsMonochromePixels(p))
                TintMonochrome(p, dark, forMenu ? 1.0f : 0.96f, forMenu ? 1.0f : 0.88f);
            return g_fileIconCache[ck] = std::move(p);
        }
    }
    std::vector<BYTE> p = IconPixels(t.icon, px);
    if (forMenu) {
        if (IsMonochromePixels(p)) TintMonochrome(p, dark, 1.0f, 1.0f);
    } else if (TrayOriginalGrayscale()) {
        ApplyGrayscaleFilter(p, dark);
    }
    return p;
}

static bool SaveTrayPng(const std::wstring& path, UINT w, UINT h, const std::vector<BYTE>& pbgra) {
    std::vector<BYTE> px(pbgra);
    for (size_t i = 0; i + 3 < px.size(); i += 4)
        if (BYTE a = px[i + 3]; a && a < 255) for (int c = 0; c < 3; c++) px[i + c] = (BYTE)std::min(255, px[i + c] * 255 / a);
    IWICImagingFactory* wic = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) return false;
    bool ok = false;
    IWICStream* st = nullptr; IWICBitmapEncoder* enc = nullptr; IWICBitmapFrameEncode* fr = nullptr;
    std::wstring tmp = path + L".tmp";
    if (SUCCEEDED(wic->CreateStream(&st)) && SUCCEEDED(st->InitializeFromFilename(tmp.c_str(), GENERIC_WRITE)) &&
        SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) && SUCCEEDED(enc->Initialize(st, WICBitmapEncoderNoCache)) &&
        SUCCEEDED(enc->CreateNewFrame(&fr, nullptr)) && SUCCEEDED(fr->Initialize(nullptr)) && SUCCEEDED(fr->SetSize(w, h))) {
        WICPixelFormatGUID f = GUID_WICPixelFormat32bppBGRA;
        ok = SUCCEEDED(fr->SetPixelFormat(&f)) && IsEqualGUID(f, GUID_WICPixelFormat32bppBGRA) &&
             SUCCEEDED(fr->WritePixels(h, w * 4, (UINT)px.size(), px.data())) && SUCCEEDED(fr->Commit()) && SUCCEEDED(enc->Commit());
    }
    if (fr) fr->Release();
    if (enc) enc->Release();
    if (st) st->Release();
    wic->Release();
    ok = ok && MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
    if (!ok) DeleteFileW(tmp.c_str());
    return ok;
}

static void NotifyTrayIconChanged() {
    static UINT msg = RegisterWindowMessageW(L"ShellIconeMudou");
    if (HWND s = FindWindowW(L"ShellMensagens", nullptr)) PostMessageW(s, msg, 0, 0);
}

static bool SaveCustomTrayIcon(const std::wstring& key, const std::wstring& src) {
    if (key.empty() || src.empty()) return false;
    std::wstring dir = MenubarCustomDir();
    if (dir.empty()) return false;
    SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    std::wstring ext = src.size() > 4 ? LowerStr(src.substr(src.size() - 4)) : L"";
    if (ext == L".svg") {
        std::vector<BYTE> test;
        if (!RasterizeSvg(src, 32, test)) return false;
        std::wstring dst = dir + key + L".svg";
        if (!CopyFileW(src.c_str(), dst.c_str(), FALSE)) return false;
        DeleteFileW((dir + key + L".png").c_str());
        return true;
    }
    UINT w = 0, h = 0;
    std::vector<BYTE> px;
    bool isIcon = ext == L".ico" || ext == L".exe" || ext == L".dll" || ext == L".lnk";
    bool ok = isIcon ? ui::ShellImage(src, 256, w, h, px, true) : ui::LoadPhoto(src, 256, w, h, px);
    if (!ok && !isIcon) ok = ui::ShellImage(src, 256, w, h, px, true);
    if (!ok || !w || !h || px.size() < (size_t)w * h * 4) return false;
    if (isIcon) ui::TrimToSquare(w, h, px);
    if (w != h) {
        UINT s = std::max(w, h);
        std::vector<BYTE> sq((size_t)s * s * 4, 0);
        UINT ox = (s - w) / 2, oy = (s - h) / 2;
        for (UINT y = 0; y < h; y++) memcpy(&sq[(((size_t)(y + oy)) * s + ox) * 4], &px[(size_t)y * w * 4], (size_t)w * 4);
        px.swap(sq); w = h = s;
    }
    ui::Downscale(w, h, px, 256);
    if (!SaveTrayPng(dir + key + L".png", w, h, px)) return false;
    DeleteFileW((dir + key + L".svg").c_str());
    return true;
}

void ChooseTrayIcon(const std::wstring& name, const std::wstring& key) {
    std::thread([name, key] {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        std::wstring finder = shell::dir + L"\\" EXE_FINDER;
        if (GetFileAttributesW(finder.c_str()) != INVALID_FILE_ATTRIBUTES) {
            wchar_t tmp[MAX_PATH], res[MAX_PATH];
            GetTempPathW(MAX_PATH, tmp);
            GetTempFileNameW(tmp, L"mbi", 0, res);
            PWSTR pics = nullptr; std::wstring start;
            if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Pictures, 0, nullptr, &pics))) { start = pics; CoTaskMemFree(pics); }
            auto q = [](const std::wstring& s) { return L"\"" + s + L"\""; };
            std::wstring tipos = std::wstring(Tr(L"Imagens")) + L"|*.svg;*.png;*.ico;*.jpg;*.jpeg;*.webp;*.bmp;*.gif;*.tif;*.tiff;*.heic||" +
                                 Tr(L"Ícones e programas") + L"|*.ico;*.exe;*.dll";
            std::wstring cmd = q(finder) + L" " + q(start) + L" --escolher abrir --tipos " + q(tipos) + L" --tipo 0 --ok " + q(Tr(L"Escolher")) +
                               L" --resultado " + q(res);
            STARTUPINFOW si{ sizeof(si) }; PROCESS_INFORMATION pi{};
            if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
                AllowSetForegroundWindow(pi.dwProcessId);
                CloseHandle(pi.hThread);
                WaitForSingleObject(pi.hProcess, INFINITE);
                DWORD code = 1; GetExitCodeProcess(pi.hProcess, &code);
                CloseHandle(pi.hProcess);
                std::wstring path;
                if (code == 0) {
                    FILE* f = nullptr;
                    if (!_wfopen_s(&f, res, L"r, ccs=UTF-8") && f) {
                        wchar_t line[2048];
                        while (path.empty() && fgetws(line, 2048, f)) {
                            std::wstring l = line;
                            while (!l.empty() && (l.back() == L'\n' || l.back() == L'\r')) l.pop_back();
                            if (!l.empty() && l.rfind(L"tipo=", 0) != 0) path = l;
                        }
                        fclose(f);
                    }
                }
                DeleteFileW(res);
                if (!path.empty() && SaveCustomTrayIcon(key, path)) {
                    SetTrayModeOverride(key, L"");
                    NotifyTrayIconChanged();
                }
                CoUninitialize();
                return;
            }
            DeleteFileW(res);
        }
        IFileOpenDialog* dlg = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) {
            std::wstring imgs = Tr(L"Imagens"), icos = Tr(L"Ícones e programas");
            COMDLG_FILTERSPEC f[] = { { imgs.c_str(), L"*.svg;*.png;*.ico;*.jpg;*.jpeg;*.webp;*.bmp;*.gif;*.tif;*.tiff;*.heic" },
                                      { icos.c_str(), L"*.ico;*.exe;*.dll" } };
            dlg->SetFileTypes(2, f);
            wchar_t title[300]; swprintf_s(title, Tr(L"Escolha o novo ícone de “%ls”"), name.c_str());
            dlg->SetTitle(title);
            FILEOPENDIALOGOPTIONS o = 0;
            dlg->GetOptions(&o);
            dlg->SetOptions(o | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST);
            PWSTR pics = nullptr;
            if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Pictures, 0, nullptr, &pics))) {
                IShellItem* fo = nullptr;
                if (SUCCEEDED(SHCreateItemFromParsingName(pics, nullptr, IID_PPV_ARGS(&fo)))) { dlg->SetDefaultFolder(fo); fo->Release(); }
                CoTaskMemFree(pics);
            }
            if (SUCCEEDED(dlg->Show(nullptr))) {
                IShellItem* it = nullptr;
                PWSTR p = nullptr;
                if (SUCCEEDED(dlg->GetResult(&it)) && SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p))) {
                    if (SaveCustomTrayIcon(key, p)) {
                        SetTrayModeOverride(key, L"");
                        NotifyTrayIconChanged();
                    }
                    CoTaskMemFree(p);
                }
                if (it) it->Release();
            }
            dlg->Release();
        }
        CoUninitialize();
    }).detach();
}

// ---- drawing
void DrawLogo(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* br, float cx, float cy) {
    // our own logo (we don't use the Apple brand): four little rounded squares
    float s = 5.4f, g = 1.6f;
    for (int i = 0; i < 4; i++) {
        float x = cx - s - g / 2 + (i % 2) * (s + g), y = cy - s - g / 2 + (i / 2) * (s + g);
        rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, x + s, y + s), 1.5f, 1.5f), br);
    }
}

// issue #150: Windows logo in place of the apple (Settings > Control Center > Menu bar): four straight squares
void DrawWindowsLogo(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* br, float cx, float cy) {
    float s = 6.2f, g = 1.2f;
    for (int i = 0; i < 4; i++) {
        float x = cx - s - g / 2 + (i % 2) * (s + g), y = cy - s - g / 2 + (i / 2) * (s + g);
        rt->FillRectangle(D2D1::RectF(x, y, x + s, y + s), br);
    }
}

void DrawCC(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* br, float cx, float cy) {
    // Control Center: two little switches
    for (int k = 0; k < 2; k++) {
        float y = cy - 3.6f + k * 7.2f;
        D2D1_ROUNDED_RECT rr{ D2D1::RectF(cx - 7.5f, y - 2.8f, cx + 7.5f, y + 2.8f), 2.8f, 2.8f };
        rt->DrawRoundedRectangle(rr, br, 1.2f);
        float kx = k == 0 ? cx - 4.7f : cx + 4.7f;
        rt->FillEllipse(D2D1::Ellipse({ kx, y }, 2.0f, 2.0f), br);
    }
}

// Settings > Transparency and Effects > "Show menu bar background" (off: like in Tahoe)
// In Tahoe (Liquid Glass) the menu bar has no background at all, like in macOS 26: just the wallpaper behind.
bool BarBackground() {
    if (backdrop::Current().reduce || liquid::Leopard()) return true;  // Leopard: the light translucent bar always has a background
    if (menubar::Embaixo()) return false;  // on the Dock's line: no strip across the screen
    if (backdrop::Liquid()) return false;
    return shell::Setting(L"barra_fundo", L"1") != L"0";
}

void BarGlass(HWND bar) {
    if (!bar) return;
    // Leopard: the translucent white gradient comes from Render. Translucent (default): real transparency, NO blur
    // (10.5 let the wallpaper show sharp through the bar); opaque: full acrylic underneath
    const bool leoClear = liquid::Leopard() && shell::Setting(L"barra_translucida", L"1") == L"1";
    if (liquid::Leopard() && !leoClear) { ui::Acrylic(bar, 0xFFE6E6E6u); return; }
    if (!leoClear)
    if (BarBackground()) { ui::Acrylic(bar, ui::Dark() ? 0x2612141Cu : 0x34F4F7FCu); return; }  // semi-transparent glass (glassmorphism): the wallpaper shows softly underneath
    // no background: DWM only respects the alpha of what the bar draws (no blur)
    struct ACCENT_POLICY { int state, flags; DWORD gradient; int anim; };
    struct WCA_DATA { int attr; PVOID data; SIZE_T size; };
    using Fn = BOOL(WINAPI*)(HWND, WCA_DATA*);
    static Fn fn = (Fn)GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute");
    if (!fn) return;
    ACCENT_POLICY ap{ 2 /*ACCENT_ENABLE_TRANSPARENTGRADIENT*/, 2, 0x00000000u, 0 };
    WCA_DATA d{ 19 /*WCA_ACCENT_POLICY*/, &ap, sizeof(ap) };
    fn(bar, &d);
}

// Bar without background (Tahoe): the text and icons follow the brightness of what's behind them, like on the Mac
// (white over dark wallpaper, black over light), not the system theme. The bar is always
// on top of the wallpaper (the desktop starts below it): measures the top of the image.
float g_topR = 0.5f, g_topG = 0.5f, g_topB = 0.5f;  // average color of the top of the wallpaper (Tahoe vibrancy)
bool WallpaperTopDarkFile(bool fallback);
// the color of what's behind the bar: the strip the desktop drew (changes instantly with the wallpaper); without the desktop, the
// wallpaper file
bool WallpaperTopDark(bool fallback) {
    float r, g, b;
    const bool baixo = menubar::Embaixo();
    const int faixa = baixo ? menubar::ReservedBottom(MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY)) : menubar::Height();
    if (!mesa::TopColor(faixa, r, g, b, baixo)) return WallpaperTopDarkFile(fallback);
    g_topR = r; g_topG = g; g_topB = b;
    double luma = 0.2126 * r + 0.7152 * g + 0.0722 * b;
    static int adapt = -1;  // -1 not decided yet, 0 light text, 1 dark text
    static double lastLog = -1;
    bool dark;
    if (liquid::On()) {  // hysteresis 0.40/0.60 (guide, section 2.1)
        if (luma > 0.60) adapt = 1; else if (luma < 0.40) adapt = 0; else if (adapt < 0) adapt = luma >= 0.5 ? 1 : 0;
        dark = adapt == 0;
    } else dark = luma < 0.72;
    if (std::fabs(luma - lastLog) > 0.05) { lastLog = luma; Log(L"barra de menus: atrás dela claridade %.2f -> texto %ls", luma, dark ? L"branco" : L"preto"); }
    return dark;
}
// The wallpaper file on a thread (issue #32): this computation runs on every bar draw and on every 1 s tick,
// and with Explorer in the background (the default, without our desktop to supply the color) it read the Registry and asked the disk for the
// file every time. With the disk busy, GetFileAttributes held the UI for 11 s (sentinel, 2026-11-22 20:49).
// Now the UI uses the last result and requests a new read at most every 4 s.
bool LeTopoDoArquivo(bool fallback, float rgb[3]);
void Render();
bool WallpaperTopDarkFile(bool fallback) {
    static std::atomic<bool> rodando{ false };
    static DWORD quando = 0;
    static int escuro = -1;  // -1: no reading yet
    DWORD agora = GetTickCount();
    if (!rodando && (!quando || agora - quando > 4000)) {
        quando = agora;
        rodando = true;
        std::thread([fallback] {
            HRESULT ci = CoInitializeEx(nullptr, COINIT_MULTITHREADED);  // WIC
            float rgb[3] = { -1, -1, -1 };
            bool d = LeTopoDoArquivo(fallback, rgb);
            if (SUCCEEDED(ci)) CoUninitialize();
            shell::NaInterface([d, r = rgb[0], g = rgb[1], b = rgb[2]] {
                rodando = false;
                bool mudou = escuro != (d ? 1 : 0);
                escuro = d ? 1 : 0;
                if (r >= 0 && (r != g_topR || g != g_topG || b != g_topB)) { g_topR = r; g_topG = g; g_topB = b; mudou = true; }
                if (mudou) Render();
            });
        }).detach();
    }
    return escuro < 0 ? fallback : escuro == 1;
}
// runs on a thread (only one at a time): rgb comes out with the average color of the top, or stays as it was if it didn't read
bool LeTopoDoArquivo(bool fallback, float rgb[3]) {
    static std::wstring lastKey;
    static bool lastDark = true;
    static float lastRGB[3] = { -1, -1, -1 };
    struct Sai { float* o; ~Sai() { if (lastRGB[0] >= 0) for (int i = 0; i < 3; i++) o[i] = lastRGB[i]; } } sai{ rgb };
    // the wallpaper the desktop draws (from the registry); without it, Windows' own
    wchar_t path[MAX_PATH] = {};
    DWORD cb = sizeof(path);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\Desktop", L"WallPaper", RRF_RT_REG_SZ, nullptr, path, &cb) != ERROR_SUCCESS || !path[0]
        || GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES)
        SystemParametersInfoW(SPI_GETDESKWALLPAPER, MAX_PATH, path, 0);
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    if (!path[0] || !GetFileAttributesExW(path, GetFileExInfoStandard, &fa)) {
        static bool warned;
        if (!warned) { warned = true; Log(L"barra de menus: papel de parede não encontrado (%ls)", path); }
        return fallback;
    }
    std::wstring key = std::wstring(path) + L"|" + std::to_wstring(fa.ftLastWriteTime.dwLowDateTime);
    if (key == lastKey) return lastDark;
    lastKey = key;
    lastDark = fallback;
    IWICImagingFactory* wic = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic));
    if (FAILED(hr)) { Log(L"barra de menus: WIC indisponível (0x%08X)", (unsigned)hr); return fallback; }
    IWICBitmapDecoder* dec = nullptr; IWICBitmapFrameDecode* fr = nullptr; IWICBitmapScaler* sc = nullptr; IWICFormatConverter* cv = nullptr;
    const UINT W = 96, H = 54;
    int step = 0;
    if (++step, SUCCEEDED(hr = wic->CreateDecoderFromFilename(path, nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec)) && (++step, SUCCEEDED(hr = dec->GetFrame(0, &fr))) &&
        (++step, SUCCEEDED(hr = wic->CreateBitmapScaler(&sc))) && (++step, SUCCEEDED(hr = sc->Initialize(fr, W, H, WICBitmapInterpolationModeFant))) &&
        (++step, SUCCEEDED(hr = wic->CreateFormatConverter(&cv))) && (++step, SUCCEEDED(hr = cv->Initialize(sc, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)))) {
        std::vector<BYTE> px(W * 3 * 4);  // the first 3 rows (~5% of the top, where the bar sits)
        WICRect top{ 0, 0, (INT)W, 3 };
        if (SUCCEEDED(hr = cv->CopyPixels(&top, W * 4, (UINT)px.size(), px.data()))) {
            double sum = 0, sr = 0, sg = 0, sb = 0;
            for (UINT i = 0; i < W * 3; i++) {
                sum += (0.0722 * px[i * 4] + 0.7152 * px[i * 4 + 1] + 0.2126 * px[i * 4 + 2]) / 255.0;
                sb += px[i * 4] / 255.0; sg += px[i * 4 + 1] / 255.0; sr += px[i * 4 + 2] / 255.0;
            }
            double luma = sum / (W * 3);
            lastRGB[0] = (float)(sr / (W * 3)); lastRGB[1] = (float)(sg / (W * 3)); lastRGB[2] = (float)(sb / (W * 3));
            // Tahoe: adaptation with the macOS 26 glass hysteresis (glassLumaHysteresisRange, guide section 2.1): above
            // 0.60 it becomes dark text, below 0.40 light text, between the two it stays as it was. Sequoia: threshold 0.72.
            static int adapt = -1;  // -1 not decided yet, 0 light text, 1 dark text
            if (liquid::On()) {
                if (luma > 0.60) adapt = 1; else if (luma < 0.40) adapt = 0; else if (adapt < 0) adapt = luma >= 0.5 ? 1 : 0;
                lastDark = adapt == 0;
            } else lastDark = luma < 0.72;  // the Mac only uses dark text over a very light background
            Log(L"barra de menus: topo do papel de parede com claridade %.2f -> texto %ls", luma, lastDark ? L"branco" : L"preto");
        }
    }
    else Log(L"barra de menus: não deu para ler o papel de parede (etapa %d, 0x%08X)", step, (unsigned)hr);
    if (cv) cv->Release(); if (sc) sc->Release(); if (fr) fr->Release(); if (dec) dec->Release();
    wic->Release();
    return lastDark;
}

void Render() {
    if (!g_bar) return;
    HWND bar = Cur();
    g_s.hwnd = bar;
    RECT rc; GetClientRect(bar, &rc);
    float sc = ui::Scale(bar);
    auto* rt = ui::Begin(g_s, rc.right, rc.bottom, sc);
    if (!rt) return;
    float W = rc.right / sc, H = rc.bottom / sc;
    bool dark = ui::Dark();
    // no background, or in Tahoe (the bar's glass is so light that the wallpaper shows almost entirely):
    // the color of the text and icons follows the wallpaper behind
    const bool bgOn0 = BarBackground();
    if (!bgOn0 || liquid::On()) dark = WallpaperTopDark(dark);
    const bool leo = liquid::Leopard();
    // Leopard: Lucida Grande 14 px on the Mac; on Windows, Lucida Sans Unicode (the same original design)
    static IDWriteTextFormat* tfLeo = ui::FormatFace(L"Lucida Sans Unicode", 14, DWRITE_FONT_WEIGHT_NORMAL);
    static IDWriteTextFormat* tfLeoB = ui::FormatFace(L"Lucida Sans Unicode", 14, DWRITE_FONT_WEIGHT_BOLD);
    IDWriteTextFormat* tfN = leo ? tfLeo : g_tf;
    IDWriteTextFormat* tfB = leo ? tfLeoB : g_tfBold;
    if (leo) dark = false;  // Leopard: the bar is always light, with black text (10.5 had no dark mode)
    // Menubar Image from macOS 26 (guide, section 31: Aqua/DarkAqua catalogs): white 90 % in dark, black 85 % in light
    D2D1_COLOR_F fgc = dark ? D2D1::ColorF(1, 1, 1, liquid::On() ? 0.90f : 0.92f) : D2D1::ColorF(0, 0, 0, 0.85f);
    // Liquid Glass without background: just white or black, firmer. It used to pull the wallpaper color saturated 3×
    // (the Mac's "vibrancy") and on a blue wallpaper the text and icons turned cyan.
    if (liquid::On() && !bgOn0) fgc = dark ? D2D1::ColorF(1, 1, 1, 0.96f) : D2D1::ColorF(0, 0, 0, 0.90f);
    ID2D1SolidColorBrush* br = nullptr;
    bool liquid = backdrop::Liquid(), bgOn = BarBackground();
    const bool reduce = backdrop::Current().reduce;
    D2D1_COLOR_F veil = dark ? D2D1::ColorF(0.06f, 0.06f, 0.08f, 0.14f) : D2D1::ColorF(1, 1, 1, 0.18f);
    if (liquid) veil.a = backdrop::Current().tinted ? veil.a : veil.a * 0.45f;
    if (leo) veil.a = 0;  // Leopard: the Render gradient is the whole background
    rt->CreateSolidColorBrush(veil, &br);
    if (veil.a > 0) rt->FillRectangle(D2D1::RectF(0, 0, W, H), br);  // a light tint over the acrylic/glass
    if (!leo && !reduce) {
        // Semi-transparent glassmorphism in the top bar: soft specular highlight on top and a translucent edge at the bottom
        const float topA = dark ? 0.11f : 0.30f;
        const float midA = dark ? 0.05f : 0.14f;
        const float botA = dark ? 0.12f : 0.10f;
        D2D1_GRADIENT_STOP gst[3] = {
            { 0.0f, dark ? D2D1::ColorF(1, 1, 1, topA) : D2D1::ColorF(1, 1, 1, topA) },
            { 0.52f, dark ? D2D1::ColorF(0.10f, 0.11f, 0.16f, midA) : D2D1::ColorF(0.95f, 0.97f, 1.0f, midA) },
            { 1.0f, dark ? D2D1::ColorF(0.05f, 0.06f, 0.10f, botA) : D2D1::ColorF(0.90f, 0.94f, 1.0f, botA) }
        };
        ID2D1GradientStopCollection* gsc = nullptr;
        ID2D1LinearGradientBrush* glb = nullptr;
        if (SUCCEEDED(rt->CreateGradientStopCollection(gst, 3, &gsc)) &&
            SUCCEEDED(rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({ 0, 0 }, { 0, H }), gsc, &glb)))
            rt->FillRectangle(D2D1::RectF(0, 0, W, H), glb);
        if (glb) glb->Release();
        if (gsc) gsc->Release();
        float px = 1 / sc;
        br->SetColor(D2D1::ColorF(1, 1, 1, dark ? 0.18f : 0.46f));
        rt->FillRectangle(D2D1::RectF(0, 0, W, px), br);
        br->SetColor(D2D1::ColorF(1, 1, 1, dark ? 0.12f : 0.36f));
        rt->FillRectangle(D2D1::RectF(0, H - 2 * px, W, H - px), br);
        br->SetColor(D2D1::ColorF(0, 0, 0, dark ? 0.24f : 0.08f));
        rt->FillRectangle(D2D1::RectF(0, H - px, W, H), br);
    }
    if (leo) {
        // Leopard: the 10.5 translucent menu bar — milky white that lets the wallpaper show through a bit,
        // a more gray tone at the bottom, the light line at the top and the dark line at the bottom (the bar's "shadow")
        float px = 1 / sc;
        // measured on a 10.5 screenshot at 1x: 248 at the top -> 204 at the bottom, the bottom line almost black
        // Appearance > "Translucent menu bar" off (10.5.2 introduced the option): opaque
        const float op = shell::Setting(L"barra_translucida", L"1") == L"1" ? 1.f : 1.12f;
        // translucent: ~72 % white (the wallpaper shows sharp, as in the 10.5 screenshots); opaque: full
        const float a0 = op > 1 ? 1.f : 0.74f, a1 = op > 1 ? 1.f : 0.70f;
        D2D1_GRADIENT_STOP st[2] = { { 0, D2D1::ColorF(248 / 255.f, 248 / 255.f, 248 / 255.f, a0) }, { 1, D2D1::ColorF(214 / 255.f, 214 / 255.f, 214 / 255.f, a1) } };
        ID2D1GradientStopCollection* gs = nullptr; ID2D1LinearGradientBrush* lb = nullptr;
        if (SUCCEEDED(rt->CreateGradientStopCollection(st, 2, &gs)) &&
            SUCCEEDED(rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({ 0, 0 }, { 0, H }), gs, &lb)))
            rt->FillRectangle(D2D1::RectF(0, 0, W, H), lb);
        if (lb) lb->Release();
        if (gs) gs->Release();
        br->SetColor(D2D1::ColorF(1, 1, 1, 0.75f));
        rt->FillRectangle(D2D1::RectF(0, 0, W, px), br);
        br->SetColor(D2D1::ColorF(0, 0, 0, 0.62f));
        rt->FillRectangle(D2D1::RectF(0, H - px, W, H), br);
    }
    g_hits.clear();
    // At the bottom, the middle of the line belongs to the Dock: what's on the left ends at limE and the right starts at limD
    float limE = W, limD = 0;
    if (g_vaoD > g_vaoE && bar == g_bar) { limE = g_vaoE / sc - 6; limD = g_vaoD / sc + 6; }
    bool litNow = false;  // Leopard: the lit item shows white text over the blue
    auto highlight = [&](D2D1_RECT_F r) {
        if (leo) {  // Leopard: the Aqua blue highlight spanning the full bar height, no corners
            litNow = true;
            D2D1_GRADIENT_STOP st[2] = { { 0, D2D1::ColorF(0.39f, 0.56f, 0.95f, 1) }, { 1, D2D1::ColorF(0.13f, 0.35f, 0.86f, 1) } };
            ID2D1GradientStopCollection* gs = nullptr; ID2D1LinearGradientBrush* lb = nullptr;
            if (SUCCEEDED(rt->CreateGradientStopCollection(st, 2, &gs)) &&
                SUCCEEDED(rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({ 0, 0 }, { 0, H }), gs, &lb)))
                rt->FillRectangle(D2D1::RectF(r.left, 0, r.right, H - 1 / sc), lb);
            if (lb) lb->Release();
            if (gs) gs->Release();
            return;
        }
        // Semi-transparent glass capsule for the active item (glassmorphism)
        br->SetColor(dark ? D2D1::ColorF(1, 1, 1, 0.22f) : D2D1::ColorF(1, 1, 1, 0.50f));
        float rad = (H - 4) / 2;
        rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(r.left + 1, 2, r.right - 1, H - 2), rad, rad), br);
        br->SetColor(D2D1::ColorF(1, 1, 1, dark ? 0.22f : 0.48f));  // the light edge line
        rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(r.left + 1.5f, 2.5f, r.right - 1.5f, H - 2.5f), rad - 0.5f, rad - 0.5f), br, 0.8f);
    };
    auto add = [&](D2D1_RECT_F r, Kind k, int i) {
        litNow = false;
        g_hits.push_back({ r, k, i });
        bool lit = (k == K_SOUND && (som::IsOpen() || som::HudLit()))  // Sound menu open / Tahoe volume HUD
                || (k == K_CC && central::IsOpen()) || (k == K_CLOCK && (notificacoes::IsOpen() || (liquid::On() && notificacoes::BannerVisible()))) || (k == K_SPOT && spotlight::IsOpen()) || (k == K_SIRI && siri::Aberta());
        if (lit || ((int)g_hits.size() - 1 == g_open && bar == g_openBar)) highlight(r);
    };

    // left (Tahoe, guide section 35: the Apple menu sits at x 10, 34 wide)
    float x = liquid::On() ? 10.f : 8.f;
    add(D2D1::RectF(x, 0, x + 34, H), K_LOGO, 0);
    br->SetColor(litNow ? D2D1::ColorF(1, 1, 1) : fgc);
    if (shell::Setting(L"logo_barra", L"apple") == L"windows") DrawWindowsLogo(rt, br, x + 17, H / 2);
    else if (leo && !litNow) {
        // Leopard: the glossy graphite apple of 10.5 (the blue one was Tiger's): light gray on top, almost black at the bottom;
        // when open, it turns white
        D2D1_GRADIENT_STOP st[3] = { { 0, D2D1::ColorF(0.62f, 0.62f, 0.63f, 1) }, { 0.45f, D2D1::ColorF(0.36f, 0.36f, 0.37f, 1) }, { 1, D2D1::ColorF(0.16f, 0.16f, 0.17f, 1) } };
        ID2D1GradientStopCollection* gs = nullptr; ID2D1LinearGradientBrush* lb = nullptr;
        bool ok = SUCCEEDED(rt->CreateGradientStopCollection(st, 3, &gs)) &&
                  SUCCEEDED(rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({ 0, H / 2 - 7.5f }, { 0, H / 2 + 6.5f }), gs, &lb));
        if (!ok || !simbolo::Draw(rt, L"apple.logo", D2D1::RectF(x + 10, H / 2 - 7.5f, x + 24, H / 2 + 6.5f), lb)) {
            br->SetColor(D2D1::ColorF(0.30f, 0.30f, 0.31f, 1));
            DrawLogo(rt, br, x + 17, H / 2);
        }
        if (lb) lb->Release();
        if (gs) gs->Release();
    } else
    if (!simbolo::Draw(rt, L"apple.logo", D2D1::RectF(x + 10, H / 2 - 7.5f, x + 24, H / 2 + 6.5f), (br->SetColor(litNow ? D2D1::ColorF(1, 1, 1) : fgc), br)))  // the apple from SF Symbols
        DrawLogo(rt, br, x + 17, H / 2);
    x += 34;
    if (float w = ui::TextWidth(tfB, g_appName) + 20; x + w <= limE) {
        add(D2D1::RectF(x, 0, x + w, H), K_APP, 0);
        br->SetColor(litNow ? D2D1::ColorF(1, 1, 1) : fgc);
        rt->DrawTextW(g_appName.c_str(), (UINT32)g_appName.size(), tfB, D2D1::RectF(x + 10, 0, x + w, H), br);
        x += w;
    }
    float leftEnd = x;

    // right (from the edge inward), in the Mac's order: clock, Control Center, Spotlight, input
    // source, Wi-Fi, battery, sound, Bluetooth, the apps' pinned icons and the little arrow for the hidden ones.
    // Each item is the symbol with 10 pt on each side (on the Mac it's one every ~38 pt).
    float r = W - 10;
    auto slot = [&](float iconW, Kind k, int i, float rightInset = -1.f) {  // reserves the space and returns the symbol's box
        if (rightInset < 0) rightInset = PAD;
        float w = iconW + PAD + rightInset;
        if (r - w < limD) return D2D1::RectF(-1000, 0, -1000 + iconW, H);  // the Dock takes the spot: it's left out (not even a click)
        add(D2D1::RectF(r - w, 0, r, H), k, i);
        D2D1_RECT_F box = D2D1::RectF(r - w + PAD, 0, r - rightInset, H);
        r -= w;
        br->SetColor(litNow ? D2D1::ColorF(1, 1, 1) : fgc);
        return box;
    };
    auto sym = [&](const wchar_t* name, D2D1_RECT_F box, float h) {
        return simbolo::Draw(rt, name, D2D1::RectF(box.left, H / 2 - h / 2, box.right, H / 2 + h / 2), br);
    };
    // Leopard (10.5 screenshot): the Spotlight magnifier is the last item, at the far right, and the clock comes before it;
    // (Control Center stays, to the left of the clock: the user wants access to it)
    if (leo && shell::Setting(L"barra_spotlight", L"1") == L"1") {
        auto bx = slot(15, K_SPOT, 0);
        if (!sym(L"magnifyingglass", bx, 15)) rt->DrawTextW(L"", 1, g_tfIcon, bx, br);
    }
    {
        std::wstring t = ClockText();
        float w = ui::TextWidth(tfN, t) + 2 * PAD;
        if (r - w - (18 + 2 * PAD) < limD) {  // at the bottom with little space: just the time, so Control Center fits
            SYSTEMTIME st; GetLocalTime(&st);
            t = shell::Hora(st); w = ui::TextWidth(tfN, t) + 2 * PAD;
        }
        add(D2D1::RectF(r - w, 0, r, H), K_CLOCK, 0);
        br->SetColor(litNow ? D2D1::ColorF(1, 1, 1) : fgc);
        rt->DrawTextW(t.c_str(), (UINT32)t.size(), tfN, D2D1::RectF(r - w + PAD, 0, r, H), br);
        r -= w;
    }
    // #342: the song lyrics up here, to the left of the clock (the line that's playing, truncated if long).
    // Without a track or without lyrics nothing takes the spot; barra_letra=0 removes it.
    if (shell::Setting(L"barra_letra", L"1") != L"0") {
        std::wstring t = ilha::LetraTexto();
        if (!t.empty()) {
            const float maxW = 260.f;
            if (ui::TextWidth(tfN, t) > maxW) {
                std::wstring corte = t;
                while (!corte.empty() && ui::TextWidth(tfN, corte + L"…") > maxW) corte.pop_back();
                t = corte + L"…";
            }
            float w = std::min(ui::TextWidth(tfN, t), maxW) + 2 * PAD;
            if (r - w > limD) {
                add(D2D1::RectF(r - w, 0, r, H), K_LETRA, 0);
                br->SetColor(litNow ? D2D1::ColorF(1, 1, 1) : fgc);
                rt->DrawTextW(t.c_str(), (UINT32)t.size(), tfN, D2D1::RectF(r - w + PAD, 0, r - PAD, H), br);
                r -= w;
            }
        }
    }
    // microphone/camera in use (issue #8, all themes): like on macOS, a 6 pt dot in the gap between Control
    // Center and the date/time: orange = microphone, green = camera (the camera wins). barra_privacidade=0 removes it.
    if (shell::Setting(L"barra_privacidade", L"1") != L"0")
        if (int pv = ilha::Privacidade()) {
            D2D1_COLOR_F antes = br->GetColor();
            br->SetColor(pv & 2 ? D2D1::ColorF(0.20f, 0.78f, 0.35f) : D2D1::ColorF(1.0f, 0.58f, 0.0f));
            rt->FillEllipse(D2D1::Ellipse({ r, H / 2 }, 3, 3), br);  // in the middle of the gap (the two PADs): nothing shifts position
            br->SetColor(antes);  // the following icons (Siri, Control Center) go back to the bar's color
        }
    // Siri between the clock and Control Center, like on macOS (only with a service chosen; barra_siri=0 removes it)
    if (siri::Pronta() && shell::Setting(L"barra_siri", L"1") != L"0") {
        auto bx = slot(16, K_SIRI, 0);
        // like on macOS: the Apple Intelligence symbol in the bar's color, like the other icons (the colorful one stays in the app)
        if (!sym(L"apple.intelligence", bx, 16)) rt->DrawEllipse(D2D1::Ellipse({ (bx.left + bx.right) / 2, H / 2 }, 6.5f, 6.5f), br, 1.6f);
    }
    { auto bx = slot(18, K_CC, 0); if (!sym(L"switch.2", bx, 14)) DrawCC(rt, br, (bx.left + bx.right) / 2, H / 2); }
    if (!leo && shell::Setting(L"barra_spotlight", L"1") == L"1") {
        auto bx = slot(15, K_SPOT, 0);
        if (!sym(L"magnifyingglass", bx, 15)) rt->DrawTextW(L"", 1, g_tfIcon, bx, br);
    }
    if (shell::Setting(L"barra_teclado", L"1") == L"1") {  // input source: the abbreviation in a little square (like the "A" of ABC)
        std::wstring t = InputBadge(g_st.hkl);
        float tw = std::max(15.f, ui::TextWidth(g_tfBadge, t) + 7);
        auto bx = slot(tw, K_INPUT, 0);
        D2D1_RECT_F k = D2D1::RectF(bx.left, H / 2 - 7.5f, bx.right, H / 2 + 7.5f);
        rt->FillRoundedRectangle(D2D1::RoundedRect(k, 3.5f, 3.5f), br);
        br->SetColor(dark ? D2D1::ColorF(0.13f, 0.13f, 0.14f) : D2D1::ColorF(0.96f, 0.96f, 0.96f));
        rt->DrawTextW(t.c_str(), (UINT32)t.size(), g_tfBadge, D2D1::RectF(k.left, k.top - 0.5f, k.right, k.bottom - 0.5f), br);
    }
    const bool showBluetooth = g_st.bt && shell::Setting(L"barra_bluetooth", L"0") == L"1";
    struct BatteryIndicator {
        const wchar_t* symbol;
        const wchar_t* fallback;
        std::wstring percent;
        float width;
    };
    constexpr float iconWidth = 14, iconGap = 3, deviceGap = 7, bluetoothGap = 4;
    std::vector<BatteryIndicator> batteries;
    float btWidth = showBluetooth ? 9.f : 0.f;
    const auto selected = shell::Setting(L"barra_baterias_bt", L"");
    const float btRightInset = !g_hits.empty() && g_hits.back().kind == K_INPUT ? std::min(PAD, 2.f) : PAD;
    if (!selected.empty()) {
        for (const auto& device : central::BluetoothBatteries()) {
            if (selected.find(L"|" + std::to_wstring(device.address) + L"|") == std::wstring::npos) continue;

            const wchar_t* symbol = L"battery.100percent";
            const wchar_t* fallback = L"\uE850";
            auto name = device.name;
            for (auto& ch : name) ch = towlower(ch);
            if (name.find(L"headphone") != std::wstring::npos || name.find(L"headset") != std::wstring::npos ||
                name.find(L"earbud") != std::wstring::npos || name.find(L"airpods") != std::wstring::npos) {
                symbol = L"headphones";
                fallback = L"\uE7F6";
            } else if (name.find(L"controller") != std::wstring::npos || name.find(L"gamepad") != std::wstring::npos ||
                       name.find(L"xbox") != std::wstring::npos || name.find(L"dualsense") != std::wstring::npos) {
                symbol = L"gamecontroller.fill";
                fallback = L"\uE7FC";
            } else if (name.find(L"phone") != std::wstring::npos || name.find(L"galaxy") != std::wstring::npos) {
                symbol = nullptr;
                fallback = L"\uE8EA";
            } else if (name.find(L"keyboard") != std::wstring::npos) {
                symbol = L"keyboard.fill";
            } else if (name.find(L"mouse") != std::wstring::npos) {
                symbol = L"computermouse.fill";
            }
            auto percent = std::to_wstring(device.percent) + L"%";
            float width = iconWidth + iconGap + ui::TextWidth(tfN, percent) + 1;
            float gap = batteries.empty() ? (showBluetooth ? bluetoothGap : 0.f) : deviceGap;
            if (r - btWidth - gap - width - PAD - btRightInset < std::max(limD, leftEnd)) continue;
            btWidth += gap + width;
            batteries.push_back({ symbol, fallback, std::move(percent), width });
        }
    }
    auto drawBluetooth = [&] {
        // The radio and the batteries open the same menu and share the same click area.
        auto group = slot(btWidth, K_BT, 0, batteries.empty() ? PAD : btRightInset);
        float cursor = group.left;
        if (showBluetooth) {
            auto bx = D2D1::RectF(cursor, 0, cursor + 9, H);
            float cx = (bx.left + bx.right) / 2, cy = H / 2, hh = 7.2f, ww = 3.9f;
            ID2D1PathGeometry* g = nullptr;
            if (SUCCEEDED(ui::d2d->CreatePathGeometry(&g))) {
                ID2D1GeometrySink* sk = nullptr; g->Open(&sk);
                sk->BeginFigure({ cx - ww, cy - hh * 0.48f }, D2D1_FIGURE_BEGIN_HOLLOW);
                D2D1_POINT_2F pts[] = { { cx + ww, cy + hh * 0.48f }, { cx, cy + hh }, { cx, cy - hh }, { cx + ww, cy - hh * 0.48f }, { cx - ww, cy + hh * 0.48f } };
                sk->AddLines(pts, 5); sk->EndFigure(D2D1_FIGURE_END_OPEN); sk->Close(); sk->Release();
                ID2D1StrokeStyle* st = nullptr;
                ui::d2d->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND), nullptr, 0, &st);
                rt->DrawGeometry(g, br, 1.5f, st);
                if (st) st->Release();
                g->Release();
            }
            cursor += 9 + bluetoothGap;
        }
        for (const auto& device : batteries) {
            auto icon = D2D1::RectF(cursor, 0, cursor + iconWidth, H);
            if (!device.symbol || !sym(device.symbol, icon, 12)) rt->DrawTextW(device.fallback, 1, g_tfIcon, icon, br);
            auto text = D2D1::RectF(icon.right + iconGap, 0, cursor + device.width, H);
            rt->DrawTextW(device.percent.c_str(), (UINT32)device.percent.size(), tfN, text, br);
            cursor += device.width + deviceGap;
        }
    };
    if (!batteries.empty()) drawBluetooth();
    // like on the Mac: only those that have Wi-Fi; on cable, disconnected Wi-Fi doesn't appear
    if (g_st.wlan && (g_st.wifiOn || !g_st.wired) && shell::Setting(L"barra_wifi", L"1") == L"1") {
        auto bx = slot(18, K_NET, 0);
        if (!sym(g_st.wifiOn ? L"wifi" : L"wifi.slash", bx, 14)) rt->DrawTextW(L"", 1, g_tfIcon, bx, br);
    }
    if (g_st.batt && shell::Setting(L"barra_bateria", L"1") == L"1") {
        const wchar_t* name = g_st.charging ? L"battery.100percent.bolt" : g_st.pct > 87 ? L"battery.100percent" : g_st.pct > 62 ? L"battery.75percent"
                            : g_st.pct > 37 ? L"battery.50percent" : g_st.pct > 12 ? L"battery.25percent" : L"battery.0percent";
        if (liquid::Golden()) {
            // macOS 27 (MacVince video, 2:44): the percentage INSIDE the icon — a filled body of 25 × 12 with corner 4,
            // the number knocked out (and the bolt when charging) and the tip on the right
            auto bx = slot(29, K_BATT, 0);
            float cy = H / 2;
            D2D1_RECT_F body = D2D1::RectF(bx.left, cy - 6, bx.left + 25, cy + 6);
            rt->FillRoundedRectangle(D2D1::RoundedRect(body, 4, 4), br);
            rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(body.right + 1, cy - 2.5f, body.right + 2.8f, cy + 2.5f), 1, 1), br);
            static IDWriteTextFormat* tfB = ui::Format(9.5f, DWRITE_FONT_WEIGHT_BOLD, false, DWRITE_TEXT_ALIGNMENT_CENTER);
            wchar_t num[8]; swprintf_s(num, L"%d", std::clamp(g_st.pct, 0, 100));
            br->SetColor(dark ? D2D1::ColorF(0.15f, 0.13f, 0.12f, 0.92f) : D2D1::ColorF(1, 1, 1, 0.95f));
            D2D1_RECT_F tr = D2D1::RectF(body.left, body.top - 0.5f, body.right - (g_st.charging ? 6.f : 0.f), body.bottom - 0.5f);
            if (tfB) { tfB->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER); rt->DrawTextW(num, (UINT32)wcslen(num), tfB, tr, br); }
            if (g_st.charging) {  // bolt
                float bx0 = body.right - 6.5f;
                ID2D1PathGeometry* g = nullptr;
                if (SUCCEEDED(ui::d2d->CreatePathGeometry(&g))) {
                    ID2D1GeometrySink* sk = nullptr; g->Open(&sk);
                    sk->BeginFigure({ bx0 + 2.6f, cy - 4.5f }, D2D1_FIGURE_BEGIN_FILLED);
                    D2D1_POINT_2F pts[] = { { bx0, cy + 0.6f }, { bx0 + 1.9f, cy + 0.6f }, { bx0 + 1.1f, cy + 4.5f }, { bx0 + 3.8f, cy - 0.8f }, { bx0 + 1.9f, cy - 0.8f } };
                    sk->AddLines(pts, 5); sk->EndFigure(D2D1_FIGURE_END_CLOSED); sk->Close(); sk->Release();
                    rt->FillGeometry(g, br);
                    g->Release();
                }
            }
            br->SetColor(litNow ? D2D1::ColorF(1, 1, 1) : fgc);
        } else {
        auto bx = slot(27, K_BATT, 0);
        sym(name, bx, 13);
        }
    }
    // Sound and Bluetooth: on the Mac they're off the bar by default (Settings > Control Center turns them on)
    if (g_st.sound && shell::Setting(L"barra_som", L"0") == L"1") {
        const wchar_t* name = g_st.muted ? L"speaker.slash.fill" : g_st.phones ? L"headphones" : g_st.vol < 0.01f ? L"speaker.fill"
                            : g_st.vol < 0.34f ? L"speaker.wave.1.fill" : g_st.vol < 0.67f ? L"speaker.wave.2.fill" : L"speaker.wave.3.fill";
        auto bx = slot(g_st.phones ? 16 : 21, K_SOUND, 0);
        sym(name, bx, g_st.phones ? 16 : 14);
    }
    if (batteries.empty() && showBluetooth) drawBluetooth();
    // issue #44: system usage, like the Mac's monitor apps (Stats, iStat Menus): the small name on top and the
    // percentage below, side by side (CPU, GPU, memory, disk). Click: Activity Monitor.
    {
        struct Uso { const wchar_t* chave; const wchar_t* nome; int v; };
        Uso usos[4] = { { L"barra_cpu", L"CPU", g_st.cpu }, { L"barra_gpu", L"GPU", g_st.gpu },
                        { L"barra_memoria", L"MEM", g_st.ram }, { L"barra_disco", L"SSD", g_st.disk } };
        int n = 0;
        for (auto& u : usos) if (shell::Setting(u.chave, L"0") == L"1") n++;
        if (n) {
            static IDWriteTextFormat* tfNome = ui::Format(7.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, false, DWRITE_TEXT_ALIGNMENT_CENTER);
            static IDWriteTextFormat* tfValor = ui::Format(10.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, false, DWRITE_TEXT_ALIGNMENT_CENTER);
            const float cw = 30, gap = 4;
            auto bx = slot(n * cw + (n - 1) * gap, K_STATS, 0);
            float x = bx.left, cy = H / 2;
            for (auto& u : usos) {
                if (shell::Setting(u.chave, L"0") != L"1") continue;
                wchar_t val[8];
                if (u.v < 0) wcscpy_s(val, L"–"); else swprintf_s(val, L"%d%%", u.v);
                std::wstring nome = Tr(u.nome);
                if (tfNome) rt->DrawTextW(nome.c_str(), (UINT32)nome.size(), tfNome, D2D1::RectF(x - 4, cy - 10.5f, x + cw + 4, cy), br);
                if (tfValor) rt->DrawTextW(val, (UINT32)wcslen(val), tfValor, D2D1::RectF(x - 4, cy - 2.5f, x + cw + 4, cy + 11), br);
                x += cw + gap;
            }
        }
    }
    UINT px = (UINT)std::lround(17 * sc);
    auto visTray = OrderedVisibleTrayIndices();
    for (int k = (int)visTray.size() - 1; k >= 0; k--) {
        int i = visTray[k];
        auto& t = tray::icons[i];
        if (r - 37 < (limD > 0 ? limD + 34 : leftEnd + 60)) { g_overflow = true; break; }  // no space: it disappears, like on the Mac (macOS 27: the » appears)
        auto bx = slot(17, K_TRAY, i);
        if (i == g_dragTrayIdx) {
            ID2D1SolidColorBrush* db = nullptr;
            rt->CreateSolidColorBrush(dark ? D2D1::ColorF(1, 1, 1, 0.24f) : D2D1::ColorF(0, 0, 0, 0.16f), &db);
            if (db) {
                float dcx = (bx.left + bx.right) * 0.5f, dcy = H * 0.5f, dsz = std::min(H - 6.f, 22.f); rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(dcx - dsz * 0.5f, dcy - dsz * 0.5f, dcx + dsz * 0.5f, dcy + dsz * 0.5f), 5, 5), db);
                db->Release();
            }
        }
        std::vector<BYTE> mono = ResolveTrayPixels(t, px, dark, false);
        if (ID2D1Bitmap* bmp = ui::Bitmap(rt, px, px, mono)) {
            // on whole pixels (1:1 with the bitmap): off the grid the bitmap was resampled and got blurry/jagged
            float cxp = (bx.left + bx.right) / 2 * sc, cyp = H / 2 * sc;
            float l0 = std::round(cxp - px / 2.f) / sc, t0 = std::round(cyp - px / 2.f) / sc;
            rt->DrawBitmap(bmp, D2D1::RectF(l0, t0, l0 + px / sc, t0 + px / sc), 1, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
            bmp->Release();
        }
    }
    bool anyHidden = false;
    for (auto& t : tray::icons) if (!t.hidden && t.icon && !IsShown(t) && !tray::IsPrivacy(t)) anyHidden = true;
    if (liquid::Golden() && (g_overflow || anyHidden)) {
        // macOS 27 (video, 2:16): when the icons don't fit, a double arrow » shows the hidden ones
        auto bx = slot(14, K_MORE, 0);
        float cx = (bx.left + bx.right) / 2, cy = H / 2;
        for (int k = 0; k < 2; k++) {
            float ox = cx - 3.5f + k * 5.5f;
            rt->DrawLine({ ox - 2.2f, cy - 4.5f }, { ox + 2.2f, cy }, br, 1.5f);
            rt->DrawLine({ ox + 2.2f, cy }, { ox - 2.2f, cy + 4.5f }, br, 1.5f);
        }
        anyHidden = false;  // already drawn
    }
    g_overflow = false;
    // little arrow for the hidden icons: doesn't exist on the Mac, off by default (barra_seta=1 turns it on); the list also
    // opens on the Control Center's right button
    if (anyHidden && shell::Setting(L"barra_seta", L"0") == L"1") {  // little arrow for the hidden icons: the SF Symbols chevron, pointing where they open
        auto bx = slot(8, K_MORE, 0);
        if (!sym(L"chevron.left", bx, 12)) {
            float cx = (bx.left + bx.right) / 2, cy = H / 2;
            rt->DrawLine({ cx + 2, cy - 5 }, { cx - 2.5f, cy }, br, 1.6f);
            rt->DrawLine({ cx - 2.5f, cy }, { cx + 2, cy + 5 }, br, 1.6f);
        }
    }

    // the app's menus (between the name and the icons)
    for (int i = 0; i < (int)g_titles.size(); i++) {
        float w = ui::TextWidth(tfN, g_titles[i]) + 20;
        if (x + w > std::min(r - 8, limE)) break;
        add(D2D1::RectF(x, 0, x + w, H), K_MENU, i);
        br->SetColor(litNow ? D2D1::ColorF(1, 1, 1) : fgc);
        rt->DrawTextW(g_titles[i].c_str(), (UINT32)g_titles[i].size(), tfN, D2D1::RectF(x + 10, 0, x + w, H), br);
        x += w;
    }
    br->Release();
    ui::End(g_s, false);
}

// ---- menus
// Our own menus, like the app's on the Mac, for apps without a Win32 menu (the items send the Windows shortcut of the
// app). Ids: shortcuts from g_keyCmds; 0 = separator. In "Janela" the items come before the window list.
struct MenuDef { const wchar_t* title; std::vector<int> ids; };
const std::vector<MenuDef>* AppMenus(App* app) {
    static const std::vector<MenuDef> browser = {
        { L"Arquivo", { 1020, 1001, 5001, 5002, 0, 5003, 5004, 0, 5005, 5006, 5007, 0, 1005 } },
        { L"Editar", { 1010, 5070, 0, 1012, 1013, 1014, 1015, 0, 1016 } },
        { L"Visualizar", { 5010, 0, 5011, 5012, 5013, 0, 5014, 5015, 5016, 5017, 0, 5018, 5019 } },
        { L"Histórico", { 5020, 1040, 1041, 0, 5021, 5022 } },
        { L"Favoritos", { 5030, 0, 5031, 5032 } },
        { L"Aba", { 5040, 5041 } },
        { L"Janela", { 5050, 5051 } },
    };
    static const std::vector<MenuDef> discord = {
        { L"Editar", { 1010, 5070, 0, 1012, 1013, 1014, 1015 } },
        { L"Visualizar", { 5071, 5072, 0, 5015, 5016, 5017 } },
        { L"Janela", {} },
    };
    static const std::vector<MenuDef> whatsapp = {
        { L"Arquivo", { 5080, 5081, 0, 1003 } },
        { L"Editar", { 1010, 1011, 0, 1012, 1013, 1014, 1015, 0, 1016 } },
        { L"Visualizar", { 5015, 5016, 5017 } },
        { L"Janela", {} },
    };
    static const std::vector<MenuDef> electron = {  // Claude and the like: edit and zoom (the Electron default)
        { L"Arquivo", { 1001, 0, 1003 } },
        { L"Editar", { 1010, 5070, 0, 1012, 1013, 1014, 1015 } },
        { L"Visualizar", { 5071, 0, 5015, 5016, 5017 } },
        { L"Janela", {} },
    };
    // the program of the active window (the Chrome App matches by AUMID and may come without the .exe)
    static HWND s_fg; static std::wstring s_path;  // the bar asks on every update: read once per window
    std::wstring path = app ? app->exe : L"";
    DWORD pid = 0;
    if (g_fg && g_fg == s_fg) { if (!s_path.empty()) path = s_path; }
    else if (g_fg && GetWindowThreadProcessId(g_fg, &pid) && pid) {
        s_fg = g_fg; s_path.clear();
        if (HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
            wchar_t buf[MAX_PATH]; DWORD n = MAX_PATH;
            if (QueryFullProcessImageNameW(p, 0, buf, &n)) path = s_path = buf;
            CloseHandle(p);
        }
    }
    if (path.empty()) return nullptr;
    std::wstring n = path.substr(path.find_last_of(L"\\/") + 1);
    for (auto& c : n) c = towlower(c);
    if (n == L"chrome.exe" || n == L"msedge.exe" || n == L"brave.exe" || n == L"vivaldi.exe") return &browser;
    if (n == L"discord.exe" || n == L"discordptb.exe" || n == L"discordcanary.exe") return &discord;
    if (n.find(L"whatsapp") != std::wstring::npos) return &whatsapp;
    if (n == L"claude.exe") return &electron;
    static const std::vector<MenuDef> spotify = {
        { L"Arquivo", { 5100, 0, 1003 } },
        { L"Editar", { 1010, 1011, 0, 1012, 1013, 1014, 1015, 0, 5108 } },
        { L"Visualizar", { 5015, 5016, 5017 } },
        { L"Reprodução", { 5101, 5102, 5103, 0, 5104, 5105, 0, 5106, 5107 } },
        { L"Janela", {} },
    };
    static const std::vector<MenuDef> vscode = {
        { L"Arquivo", { 5120, 5121, 0, 1002, 0, 1004, 5122, 0, 5123 } },
        { L"Editar", { 1010, 1011, 0, 1012, 1013, 1014, 0, 1016, 5124, 0, 5125 } },
        { L"Seleção", { 1015 } },
        { L"Visualizar", { 5126, 0, 5127, 5125, 5128, 5129, 0, 5134, 0, 5016, 5017, 5015 } },
        { L"Ir", { 5130, 5131 } },
        { L"Executar", { 5132, 5133 } },
        { L"Janela", {} },
    };
    if (n == L"spotify.exe") return &spotify;
    if (n == L"code.exe" || n == L"cursor.exe" || n == L"code - insiders.exe") return &vscode;
    return nullptr;
}

std::vector<std::wstring> GenericTitles(App* app) {
    if (g_onDesktop) return {};  // On the desktop/home screen, the menus only appear when an app is open
    if (!g_finderActive)
        if (auto* defs = AppMenus(app)) {
            std::vector<std::wstring> t;
            for (auto& d : *defs) t.push_back(Tr(d.title));
            return t;
        }
    if (g_finderActive) return { Tr(L"Arquivo"), Tr(L"Editar"), Tr(L"Visualizar"), Tr(L"Ir"), Tr(L"Janela") };
    return { Tr(L"Arquivo"), Tr(L"Editar"), Tr(L"Janela") };
}

std::vector<ctxmenu::Item> GenericMenu(const std::wstring& title, App* app) {
    std::vector<ctxmenu::Item> pre;  // Janela: the app's items before the common ones (minimize, zoom, window list)
    if (auto* defs = g_finderActive ? nullptr : AppMenus(app))
        for (auto& d : *defs) {
            if (title != Tr(d.title)) continue;
            std::vector<ctxmenu::Item> v;
            for (int id : d.ids) v.push_back(id ? K(id) : Sep());
            if (title != Tr(L"Janela")) {
                if (v.empty()) v.push_back(I(Tr(L"Nenhum item"), 0, true));
                return v;
            }
            if (!v.empty()) { pre = v; pre.push_back(Sep()); }
            break;
        }
    if (title == Tr(L"Arquivo")) {
        if (g_finderActive) return { K(1001), K(1020), K(1021), Sep(), K(1002), K(1003), Sep(), K(1022), Sep(), K(1023) };
        return { K(1001), K(1002), Sep(), K(1003), K(1004), Sep(), K(1005) };
    }
    if (title == Tr(L"Editar")) return { K(1010), K(1011), Sep(), K(1012), K(1013), K(1014), K(1015), Sep(), K(1016) };
    if (title == Tr(L"Visualizar")) return { K(1030), K(1031), K(1032), K(1033), Sep(), K(1034) };
    if (title == Tr(L"Ir")) return { K(1040), K(1041), K(1042), Sep(), K(1043), Sep(), I(Tr(L"Recentes"), 1100), I(Tr(L"Documentos"), 1101), I(Tr(L"Mesa"), 1102), I(Tr(L"Downloads"), 1103), I(Tr(L"Início"), 1104), I(Tr(L"Este Computador"), 1105), I(Tr(L"Aplicativos"), 1106) };
    if (title == Tr(L"Janela")) {
        std::vector<ctxmenu::Item> v{ I(Tr(L"Minimizar"), 1200), I(Tr(L"Zoom"), 1201), Sep(), I(Tr(L"Trazer Tudo para a Frente"), 1202) };
        v.insert(v.begin(), pre.begin(), pre.end());
        if (app && !app->wins.empty()) {
            v.push_back(Sep());
            for (int k = 0; k < (int)app->wins.size() && k < 20; k++) {
                auto it = I(app->wins[k].title, 3000 + k);
                it.checked = app->wins[k].hwnd == g_fg;
                v.push_back(it);
            }
        }
        return v;
    }
    return {};
}

std::vector<ctxmenu::Item> LogoMenu() {
    std::vector<ctxmenu::Item> recent;
    {  // Recent Items: the newest shortcuts from shell:Recent
        PWSTR p = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Recent, 0, nullptr, &p))) {
            std::wstring dir = p; CoTaskMemFree(p);
            std::vector<std::pair<ULONGLONG, std::wstring>> files;
            WIN32_FIND_DATAW fd;
            HANDLE h = FindFirstFileW((dir + L"\\*.lnk").c_str(), &fd);
            if (h != INVALID_HANDLE_VALUE) {
                do files.push_back({ ((ULONGLONG)fd.ftLastWriteTime.dwHighDateTime << 32) | fd.ftLastWriteTime.dwLowDateTime, dir + L"\\" + fd.cFileName });
                while (FindNextFileW(h, &fd));
                FindClose(h);
            }
            std::sort(files.begin(), files.end(), [](auto& a, auto& b) { return a.first > b.first; });
            static std::vector<std::wstring> s_recent;
            s_recent.clear();
            for (size_t k = 0; k < files.size() && k < 10; k++) {
                std::wstring n = files[k].second.substr(files[k].second.find_last_of(L'\\') + 1);
                n.resize(n.size() - 4);
                s_recent.push_back(files[k].second);
                recent.push_back(I(n, 4000 + (int)k));
            }
            if (recent.empty()) recent.push_back(I(Tr(L"Nenhum item"), 0, true));
        }
    }
    wchar_t user[128] = L""; DWORD n = 128; GetUserNameW(user, &n);
    ctxmenu::Item rec = I(Tr(L"Itens Recentes"), 0); rec.sub = recent;
    return { I(Tr(L"Sobre Este Mac"), 100), Sep(), I(Tr(L"Ajustes do Sistema…"), 101), I(Tr(L"Microsoft Store…"), 102), Sep(),
             rec, Sep(), I(Tr(L"Forçar Encerrar…"), 103), Sep(), I(Tr(L"Repousar"), 104), I(Tr(L"Reiniciar…"), 105), I(Tr(L"Desligar…"), 106), Sep(),
             I(Tr(L"Bloquear Tela"), 107), I(Tr(L"Encerrar Sessão de ") + std::wstring(user) + L"…", 108), Sep(), I(Tr(L"Sair do Shell (voltar à barra do Windows)"), 109) };
}

std::vector<ctxmenu::Item> AppMenu(App* a) {
    std::wstring n = a ? a->name : g_appName;
    // the shortcuts that already work (Ctrl+Q/Ctrl+H in apps, Win+Alt+H in the Shell): the menu shows them, like on the Mac
    ctxmenu::Item ocultar = I(Tr(L"Ocultar ") + n, 201); ocultar.shortcut = L"Ctrl+H";
    ctxmenu::Item outros = I(Tr(L"Ocultar Outros"), 202); outros.shortcut = L"Win+Alt+H";
    ctxmenu::Item encerrar = I(Tr(L"Encerrar ") + n, 204); encerrar.shortcut = L"Ctrl+Q";
    return { I(Tr(L"Sobre ") + n, 200), Sep(), K(1051), Sep(), ocultar, outros, I(Tr(L"Mostrar Tudo"), 203), Sep(), encerrar };
}


void Shutdown(UINT how) {
    HANDLE tok;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &tok)) {
        TOKEN_PRIVILEGES tp{ 1 };
        LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &tp.Privileges[0].Luid);
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        AdjustTokenPrivileges(tok, FALSE, &tp, 0, nullptr, nullptr);
        CloseHandle(tok);
    }
    ExitWindowsEx(how, SHTDN_REASON_FLAG_PLANNED);
}

void Open(const wchar_t* what, const wchar_t* args = nullptr) {
    if (!wcsncmp(what, L"ms-settings:", 12)) { shell::OpenSettings(what); return; }  // our System Settings
    shell::Abrir(L"open", what, args, nullptr, SW_SHOWNORMAL);
}

void OpenFinder(const std::wstring& args) {
    if (shell::nativo) { shell::AbrirFinder(args); return; }
    for (auto& a : apps::list) if (a.finder) { shell::Abrir(L"open", a.launch.c_str(), args.c_str(), nullptr, SW_SHOWNORMAL); return; }
}

void Run(int id, App* app) {
    for (auto& k : g_keyCmds) if (k.id == id) {  // keyboard shortcut for the active app
        if (g_fg) SetForegroundWindow(g_fg);
        Sleep(30);
        SendKeys(k.keys);
        return;
    }
    if (id >= 1000 && id < 1100) return;
    switch (id) {
    case 100: sobre::Show(); break;
    case 101: shell::OpenSettings(L""); break;
    case 102: Open(L"ms-windows-store:"); break;
    case 103: shell::OpenForceQuit(false); break;
    case 104: SetSuspendState(FALSE, FALSE, FALSE); break;
    // like on the Mac: alert with the computer icon, Cancel | Restart/Shut Down (before it was the Windows box). The icon is
    // the same as About This Mac: the aluminum computer ("this PC" mode, the default) or the Mac Studio
    case 105: alertas::Confirm(Tr(L"Tem certeza de que deseja reiniciar o computador agora?"), L"", Tr(L"Reiniciar"), [] { Shutdown(EWX_REBOOT); }, IconePC()); break;
    case 106: alertas::Confirm(Tr(L"Tem certeza de que deseja desligar o computador agora?"), L"", Tr(L"Desligar"), [] { Shutdown(EWX_POWEROFF); }, IconePC()); break;
    case 107: bloqueio::Lock(); break;  // our lock screen (LockWorkStation stays disabled by policy while the Shell runs: it did nothing, issue #8)
    case 108: alertas::Confirm(Tr(L"Tem certeza de que deseja encerrar todos os aplicativos e sair agora?"), L"", Tr(L"Encerrar Sessão"), [] { ExitWindowsEx(EWX_LOGOFF, 0); }, IconePC()); break;
    case 109: shell::Quit(L"menu do logo"); break;
    case 200: if (app && !app->exe.empty()) shell::Abrir(L"properties", app->exe.c_str(), nullptr, nullptr, SW_SHOWNORMAL); break;
    case 201: if (app) apps::Hide(*app); break;
    case 202: for (auto& a : apps::list) if (&a != app) apps::Hide(a); break;
    case 203: for (auto& a : apps::list) for (auto& w : a.wins) if (w.minimized) ShowWindow(w.hwnd, SW_SHOWNOACTIVATE); break;
    case 204: if (app) apps::Quit(*app); break;
    case 1100: OpenFinder(L"shell:Recent"); break;
    case 1101: OpenFinder(L"shell:Personal"); break;
    case 1102: OpenFinder(L"shell:Desktop"); break;
    case 1103: OpenFinder(L"shell:Downloads"); break;
    case 1104: OpenFinder(L"shell:Profile"); break;
    case 1105: OpenFinder(L"shell:MyComputerFolder"); break;
    case 1106: OpenFinder(L"shell:Common Programs"); break;
    case 1200: if (g_fg) ShowWindow(g_fg, SW_MINIMIZE); break;
    case 1201: if (g_fg) ShowWindow(g_fg, IsZoomed(g_fg) ? SW_RESTORE : SW_MAXIMIZE); break;
    case 1202: if (app) apps::Activate(*app); break;
    }
    if (id >= 3000 && id < 3100 && app && id - 3000 < (int)app->wins.size()) {
        HWND w = app->wins[id - 3000].hwnd;
        if (IsIconic(w)) shell::Restaurar(w);
        SetForegroundWindow(w);
    }
}

int g_closedHit = -1; DWORD g_closedHitAt;  // the title whose menu just closed (clicking it again just closes)
// switching menus with the pointer (issue #58): the new menu opens right after, so the foreground app doesn't get
// foreground back in between (it gained and lost foreground on every title: its window flickered)
bool g_trocando = false;
void ShowAt(int hit, const std::vector<ctxmenu::Item>& items, std::function<void(int)> done) {
    g_open = hit;
    g_openBar = Cur();
    Render();
    float sc = ui::Scale(Cur());
    RECT wr; GetWindowRect(Cur(), &wr);
    POINT pt{ wr.left + (LONG)std::lround(g_hits[hit].r.left * sc), wr.bottom };
    // Tahoe (guide, section 35): the menu opens 1 pt below the bar and 4 pt left of the title (the text is at 10 from the box)
    if (liquid::On()) pt = { wr.left + (LONG)std::lround((g_hits[hit].r.left + 6) * sc), wr.bottom + (LONG)std::lround(sc) };
    if (Cur() == g_bar && menubar::Embaixo()) {  // on the Dock's line the menus go up, centered on the item
        pt = { wr.left + (LONG)std::lround((g_hits[hit].r.left + g_hits[hit].r.right) / 2 * sc), wr.top - (LONG)std::lround(4 * sc) };
        ctxmenu::AboveNext();
    }
    ShowWindow(g_owner, SW_SHOWNA);  // hidden outside the menu: when visible, it received focus when the foreground window was minimized (#199)
    SetForegroundWindow(g_owner);  // the menu closes if the owner window isn't in front
    int id = ctxmenu::ShowItems(g_owner, pt, items);
    ShowWindow(g_owner, SW_HIDE);
    g_closedHit = hit; g_closedHitAt = GetTickCount();
    g_open = -1;
    Render();
    if (g_trocando) g_trocando = false;
    else if (g_fg && IsWindow(g_fg)) SetForegroundWindow(g_fg);
    if (id) done(id);
}

void Click(D2D1_POINT_2F p, bool right) {
    int hit = -1;
    for (int i = 0; i < (int)g_hits.size(); i++)
        if (p.x >= g_hits[i].r.left && p.x < g_hits[i].r.right) { hit = i; break; }
    if (hit < 0) return;
    if (!right && hit == g_closedHit && GetTickCount() - g_closedHitAt < 400) { g_closedHit = -1; return; }  // click on the same title: it only closed
    g_closedHit = -1;
    Hit h = g_hits[hit];
    App* app = ActiveApp();
    float sc = ui::Scale(Cur());
    RECT wr; GetWindowRect(Cur(), &wr);
    POINT spt{ wr.left + (LONG)std::lround((h.r.left + h.r.right) / 2 * sc), wr.bottom };
    switch (h.kind) {
    case K_LOGO: ShowAt(hit, LogoMenu(), [&](int id) {
        if (id >= 4000 && id < 4010) {  // recent item
            PWSTR p = nullptr; SHGetKnownFolderPath(FOLDERID_Recent, 0, nullptr, &p);
            std::wstring dir = p; CoTaskMemFree(p);
            std::vector<std::pair<ULONGLONG, std::wstring>> files;
            WIN32_FIND_DATAW fd; HANDLE fh = FindFirstFileW((dir + L"\\*.lnk").c_str(), &fd);
            if (fh != INVALID_HANDLE_VALUE) { do files.push_back({ ((ULONGLONG)fd.ftLastWriteTime.dwHighDateTime << 32) | fd.ftLastWriteTime.dwLowDateTime, dir + L"\\" + fd.cFileName }); while (FindNextFileW(fh, &fd)); FindClose(fh); }
            std::sort(files.begin(), files.end(), [](auto& a, auto& b) { return a.first > b.first; });
            if (id - 4000 < (int)files.size()) Open(files[id - 4000].second.c_str());
        } else Run(id, app);
    }); break;
    case K_APP: ShowAt(hit, AppMenu(app), [&](int id) { Run(id, app); }); break;
    case K_MENU:
        if (g_hmenu && IsMenu(g_hmenu)) {
            int idx = (h.index >= 0 && h.index < (int)g_hmenuIndices.size()) ? g_hmenuIndices[h.index] : h.index;
            HMENU sub = GetSubMenu(g_hmenu, idx);
            if (!sub) break;
            if (g_lendoMenu.exchange(true)) break;  // already reading another menu (issue #115)
            HWND target = g_fg, bar = Cur(); HMENU top = g_hmenu;
            std::thread([bar, hit, target, top, sub, idx] {
                SendMessageTimeoutW(target, WM_INITMENU, (WPARAM)top, 0, SMTO_ABORTIFHUNG, 200, nullptr);
                SendMessageTimeoutW(target, WM_INITMENUPOPUP, (WPARAM)sub, idx, SMTO_ABORTIFHUNG, 200, nullptr);
                { std::lock_guard<std::mutex> l(g_itensMx); g_itens.clear(); }  // one menu open at a time
                std::unique_ptr<MenuLido> r(new MenuLido{ {}, hit, target });
                if (IsMenu(sub)) r->items = FromHmenu(sub, 0, target, GetTickCount() + 3000);
                if (PostMessageW(bar, WM_BARMENU, 0, (LPARAM)r.get())) r.release();  // otherwise the bar is already dead: the unique_ptr deletes it
                else g_lendoMenu = false;
            }).detach();
        } else ShowAt(hit, GenericMenu(g_titles[h.index], app), [&](int id) { Run(id, app); });
        break;
    case K_TRAY: tray::Click(h.index, right ? WM_RBUTTONUP : WM_LBUTTONUP, spt); break;
    case K_CC:
        if (!right) { central::Toggle(); break; }
        [[fallthrough]];  // right button: the list of hidden icons (the little arrow stays off, like on the Mac)
    case K_MORE: {  // list of hidden icons: open, app menu, show in the bar and customize icon
        std::vector<ctxmenu::Item> items;
        const bool menuDark = ui::Dark() && !liquid::Leopard();
        for (int i = 0; i < (int)tray::icons.size(); i++) {
            auto& t = tray::icons[i];
            if (t.hidden || !t.icon || tray::IsPrivacy(t)) continue;
            std::wstring name = TrayKey(t);
            if (name.empty()) name = Tr(L"(sem nome)");
            ctxmenu::Item it = I(name, 0);
            it.img = 32;
            it.imgPx = ResolveTrayPixels(t, it.img, menuDark, true);
            std::wstring key = TrayFileKey(t);
            bool hasBuiltin = !BuiltinTraySvgPath(t).empty();
            bool hasCustom = !CustomTrayIconPath(key).empty();
            bool hasOverride = !GetTrayModeOverride(key).empty();
            TrayVisual vis = EffectiveTrayVisual(t);
            it.sub = {
                I(Tr(L"Abrir"), 1000 + i * 8),
                I(Tr(L"Menu do App"), 1001 + i * 8),
                Sep(),
                I(Tr(L"Mostrar na barra de menus"), 1002 + i * 8, false, IsShown(t)),
                Sep(),
            };
            if (hasBuiltin)
                it.sub.push_back(I(Tr(L"Usar Ícone Estilizado"), 1003 + i * 8, false, vis.kind == TV_STYLIZED));
            it.sub.push_back(I(Tr(L"Alterar Ícone…"), 1004 + i * 8));
            it.sub.push_back(I(Tr(L"Restaurar Ícone Padrão"), 1005 + i * 8, !(hasCustom || hasOverride)));
            items.push_back(it);
        }
        ShowAt(hit, items, [&](int id) {
            if (id < 1000) return;
            int i = (id - 1000) / 8, op = (id - 1000) % 8;
            if (i < 0 || i >= (int)tray::icons.size()) return;
            auto& t = tray::icons[i];
            std::wstring key = TrayFileKey(t);
            std::wstring name = TrayKey(t);
            if (name.empty()) name = Tr(L"(sem nome)");
            if (op == 2) { SetShown(t, !IsShown(t)); return; }
            if (op == 3) {
                TrayVisual vis = EffectiveTrayVisual(t);
                if (vis.kind == TV_STYLIZED) {
                    SetTrayModeOverride(key, L"original");
                } else {
                    DeleteCustomTrayFiles(key);
                    SetTrayModeOverride(key, L"minimal");
                }
                menubar::IconsChanged();
                return;
            }
            if (op == 4) { ChooseTrayIcon(name, key); return; }
            if (op == 5) {
                DeleteCustomTrayFiles(key);
                SetTrayModeOverride(key, L"");
                menubar::IconsChanged();
                return;
            }
            tray::Click(i, op == 1 ? WM_RBUTTONUP : WM_LBUTTONUP, spt);
        });
        break;
    }
    case K_SPOT: spotlight::Toggle(); break;
    case K_SIRI: siri::Abrir(); break;
    case K_STATS: shell::OpenMonitor(); break;  // issue #44: system usage opens Activity Monitor
    case K_NET: {
        std::wstring ssid = g_st.ssid.empty() ? Tr(L"Conectado") : g_st.ssid;  // without location permission the name doesn't come
        bool wifi = g_st.wifiOn;
        ShowAt(hit, { I(wifi ? L"Wi-Fi: " + ssid : L"Ethernet", 0, true), Sep(), I(Tr(L"Ajustes de Rede…"), 1) }, [](int) { Open(L"ms-settings:network"); });
        break;
    }
    case K_SOUND: {  // the Mac's "Sound" menu (som.cpp): volume, outputs and Sound Settings
        RECT ir{ wr.left + (LONG)std::lround(h.r.left * sc), wr.top, wr.left + (LONG)std::lround(h.r.right * sc), wr.bottom };
        som::Toggle(ir);
        break;
    }
    case K_BT: {
        central::RefreshBluetoothBatteries();
        auto devices = central::BluetoothBatteries();
        auto selected = shell::Setting(L"barra_baterias_bt", L"");
        std::vector<ctxmenu::Item> items{ I(Tr(L"Bluetooth"), 0, true) };
        if (!devices.empty()) {
            items.push_back(Sep());
            items.push_back(I(Tr(L"Mostrar na barra de menus"), 0, true));
            for (size_t i = 0; i < devices.size(); ++i) {
                const auto& device = devices[i];
                auto key = L"|" + std::to_wstring(device.address) + L"|";
                items.push_back(I(device.name + L" " + std::to_wstring(device.percent) + L"%",
                                  (int)i + 3, false, selected.find(key) != std::wstring::npos));
            }
        }
        if (!selected.empty()) items.push_back(I(Tr(L"Limpar"), 2));
        items.push_back(Sep());
        items.push_back(I(Tr(L"Ajustes de Bluetooth…"), 1));
        ShowAt(hit, items, [&](int id) {
            if (id == 1) shell::OpenSettings(L"bluetooth");
            else if (id == 2) shell::SetSetting(L"barra_baterias_bt", L"");
            else if (id >= 3 && (size_t)(id - 3) < devices.size()) {
                auto key = L"|" + std::to_wstring(devices[id - 3].address) + L"|";
                if (auto pos = selected.find(key); pos == std::wstring::npos) selected += key;
                else selected.erase(pos, key.size());
                shell::SetSetting(L"barra_baterias_bt", selected);
            }
        });
        break;
    }
    case K_BATT: {
        wchar_t b[64]; swprintf_s(b, Tr(L"Bateria: %d%%"), g_st.pct);
        ShowAt(hit, { I(b, 0, true), I(g_st.charging ? Tr(L"Fonte de Energia: Carregador") : Tr(L"Fonte de Energia: Bateria"), 0, true), Sep(), I(Tr(L"Ajustes de Bateria…"), 1) },
               [](int) { shell::OpenSettings(L"energia"); });
        break;
    }
    case K_INPUT: {  // the installed input sources; the chosen one goes to the foreground app
        HKL list[32]; int n = GetKeyboardLayoutList(32, list);
        std::vector<ctxmenu::Item> items;
        for (int i = 0; i < n; i++) items.push_back(I(InputBadge(list[i]) + L"   " + LayoutName(list[i]), 100 + i, false, list[i] == g_st.hkl));
        items.push_back(Sep());
        items.push_back(I(Tr(L"Abrir Ajustes de Teclado…"), 1));
        HWND target = g_fg;
        ShowAt(hit, items, [&](int id) {
            if (id == 1) { shell::OpenSettings(L"teclado"); return; }
            if (id >= 100 && id - 100 < n && target) PostMessageW(target, WM_INPUTLANGCHANGEREQUEST, 0, (LPARAM)list[id - 100]);
            RefreshStatus(); Render();
        });
        break;
    }  // Control Center panel (central.cpp)
    case K_LETRA: ilha::LetraToggle(); break;  // #342: toggles the lyrics (in the island and up here)
    case K_CLOCK: {
        if (!right) { notificacoes::Toggle(); break; }  // click: Notification Center; right button: date and settings
        SYSTEMTIME st; GetLocalTime(&st);
        wchar_t full[128] = {};
        GetDateFormatEx(idioma::Locale(), DATE_LONGDATE, &st, nullptr, full, 128, nullptr);
        ShowAt(hit, { I(full, 0, true), Sep(), I(Tr(L"Ajustes de Data e Hora…"), 1) }, [](int) { Open(L"ms-settings:dateandtime"); });
        break;
    }
    }
}

// Draws all the bars (the primary one last: its items go into g_hits of whoever calls without g_cur)
void RenderAll() {
    HWND keep = g_cur;
    for (HWND b : g_extras) if (IsWindowVisible(b)) { g_cur = b; Render(); }
    g_cur = nullptr;
    Render();
    g_cur = keep;
}

// Redraws only when something visible changed (before: the whole bar every second)
void RenderIfChanged() {
    static std::wstring last;
    std::wstring sig = g_appName + L"|" + ClockText() + L"|" + std::to_wstring(ui::Dark()) + L"|" + std::to_wstring(g_titles.size());
    for (auto& t : g_titles) sig += t;
    wchar_t b[128];
    swprintf_s(b, L"|%d%d%d%d%d%d%d|%d|%d|%p|%d", g_st.wlan, g_st.wifiOn, g_st.batt, g_st.charging, g_st.bt, g_st.sound, g_st.muted,
               g_st.pct, (int)std::lround(g_st.vol * 3), (void*)g_st.hkl, g_st.phones);
    sig += b;
    for (auto& t : tray::icons) { swprintf_s(b, L"|%p%d%d", (void*)t.icon, t.hidden, IsShown(t)); sig += b; }
    RECT rc; GetClientRect(g_bar, &rc);
    sig += std::to_wstring(rc.right) + L"x" + std::to_wstring(rc.bottom);
    for (HWND b : g_extras) { GetClientRect(b, &rc); sig += L"|" + std::to_wstring(rc.right) + L"x" + std::to_wstring(IsWindowVisible(b)); }
    sig += L"|" + std::to_wstring(g_vaoE) + L"-" + std::to_wstring(g_vaoD);
    sig += L"|" + shell::Setting(L"barra_icone_estilo", L"minimal") + L"|" + shell::Setting(L"barra_icone_cinza", L"1")
         + L"|" + shell::Setting(L"barra_icone_modos", L"") + L"|" + shell::Setting(L"barra_icones_ordem", L"") + L"|" + std::to_wstring(g_trayIconRev.load()) + L"|" + std::to_wstring(g_dragTrayIdx);
    if (sig == last) return;
    last = sig;
    RenderAll();
}

const UINT WM_BARDISPLAYS = WM_APP + 41;  // monitors changed: rebuilds the bars (outside the WndProc that received the notice)

// The main bar in its place: the top of the monitor, or (barra_embaixo, issue #29) the middle of the Dock's line, with a
// hole in the window where the Dock is, so that clicks and mouse movement keep going to it. The Dock changes width
// on its own (app opened, magnification): the 1 s timer calls it again.
void Assenta() {
    if (!g_bar) return;
    static bool eraEmbaixo;
    static RECT posto;
    const bool baixo = menubar::Embaixo();
    HMONITOR hm = MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{ sizeof(mi) };
    if (!GetMonitorInfoW(hm, &mi)) return;
    RECT q = mi.rcMonitor;
    const int alt = menubar::HeightOn(hm);
    if (baixo) q.top = q.bottom - menubar::ReservedBottom(hm) / 2 - alt / 2;
    q.bottom = q.top + alt;
    const bool mudou = baixo != eraEmbaixo, moveu = baixo && !EqualRect(&q, &posto);
    int e = 0, d = 0;
    if (baixo) {
        RECT v;
        // with the pointer on it, the Dock is magnified: the gap stays as it was (otherwise the menus flickered)
        if (dock::Vidro(&v) && v.bottom > q.top && v.top < q.bottom) {
            e = std::max<int>(0, v.left - q.left); d = std::min<int>(q.right - q.left, v.right - q.left);
            POINT pt; GetCursorPos(&pt);
            if (!mudou && !moveu && g_vaoD > g_vaoE && PtInRect(&v, pt)) { e = g_vaoE; d = g_vaoD; }
        }
    }
    if (!mudou && !moveu && e == g_vaoE && d == g_vaoD) return;
    eraEmbaixo = baixo; posto = q; g_vaoE = e; g_vaoD = d;
    SetWindowPos(g_bar, HWND_TOPMOST, q.left, q.top, q.right - q.left, q.bottom - q.top, SWP_NOACTIVATE);
    HRGN rg = nullptr;
    if (d > e) {
        rg = CreateRectRgn(0, 0, q.right - q.left, q.bottom - q.top);
        HRGN furo = CreateRectRgn(e, 0, d, q.bottom - q.top);
        CombineRgn(rg, rg, furo, RGN_DIFF);
        DeleteObject(furo);
    }
    SetWindowRgn(g_bar, rg, TRUE);  // the window takes ownership of the region
    if (mudou) {
        BarGlass(g_bar);
        Log(L"barra de menus: %ls", baixo ? L"embaixo, na linha do Dock" : L"em cima");
        menubar::Displays();
        return;
    }
    if (baixo) Log(L"barra de menus: embaixo em %d,%d-%d,%d, o Dock de %d a %d", q.left, q.top, q.right, q.bottom, e, d);
    RenderAll();
    if (moveu) shell::ApplyWorkArea();
}

// Glass menu bar (Settings > Transparency > "Glass menu bar", barra_vidro=1, only in Liquid Glass):
// like the Dock, a window right behind each bar with the backdrop's glass (the real one: screen capture, light blur,
// vibrancy, refracting edge and glare). Without it the Tahoe bar has no background at all, and on a wallpaper
// full of detail the letters disappeared (request from 2026-11-22).
std::map<HWND, HWND> g_vidro;  // bar -> the glass window behind it
// the last place/tint passed to each bar's glass: the clock calls SyncVidro every second and, with no change, nothing
// is touched (before: SetWindowPos + backdrop::Set every second, and each SetWindowPos made the real glass rebuild the
// window list and remount the whole background; an identical Set still redrew the piece)
struct VidroUlt { RECT r{}; bool white = false, ok = false; };
std::map<HWND, VidroUlt> g_vidroUlt;
bool GlassBarOn() { return backdrop::Liquid() && !liquid::Leopard() && shell::Setting(L"barra_vidro", L"1") != L"0"; }
LRESULT CALLBACK VidroProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (m == WM_NCHITTEST) return HTTRANSPARENT;
    if (m == WM_PAINT) { PAINTSTRUCT ps; BeginPaint(h, &ps); EndPaint(h, &ps); return 0; }
    return DefWindowProcW(h, m, w, l);
}
void SyncVidro(HWND bar) {
    auto it = g_vidro.find(bar);
    HWND v = it != g_vidro.end() ? it->second : nullptr;
    if (!GlassBarOn() || !IsWindow(bar) || !IsWindowVisible(bar)) {
        if (v && IsWindowVisible(v)) ShowWindow(v, SW_HIDE);
        g_vidroUlt[bar].ok = false;
        return;
    }
    if (!v) {
        if (it != g_vidro.end()) return;  // already failed on this bar
        static bool reg;
        if (!reg) { WNDCLASSW c{}; c.lpfnWndProc = VidroProc; c.hInstance = shell::inst; c.lpszClassName = L"ShellBarraVidro"; RegisterClassW(&c); reg = true; }
        v = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT | WS_EX_NOREDIRECTIONBITMAP, L"ShellBarraVidro", L"",
                            WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, shell::inst, nullptr);
        if (!v || !backdrop::Attach(v)) {
            if (v) DestroyWindow(v);
            g_vidro[bar] = nullptr;
            Log(L"barra de menus: vidro indisponível");
            return;
        }
        apps::ours.push_back(v);
        g_vidro[bar] = v;
    }
    RECT r; GetWindowRect(bar, &r);
    const int w = r.right - r.left, h = r.bottom - r.top;
    if (w <= 0 || h <= 0) { ShowWindow(v, SW_HIDE); g_vidroUlt[bar].ok = false; return; }
    // tint by the text color (which follows the wallpaper): black letters -> light glass; white -> dark glass
    bool white = WallpaperTopDark(ui::Dark());
    VidroUlt& u = g_vidroUlt[bar];
    const bool same = u.ok && EqualRect(&u.r, &r) && u.white == white && IsWindowVisible(v);
    // right behind the bar (the glass doesn't go over anything besides it); only if it changed or something got between the two
    if (!same || GetWindow(bar, GW_HWNDNEXT) != v) SetWindowPos(v, bar, r.left, r.top, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    if (same) return;
    D2D1_COLOR_F tint = white ? D2D1::ColorF(0.08f, 0.09f, 0.14f, 0.22f) : D2D1::ColorF(0.95f, 0.96f, 1.0f, 0.28f);
    backdrop::Set(v, (float)w, (float)h, 0.f, tint);
    u.r = r; u.white = white; u.ok = true;
}
void DropVidro(HWND bar) {
    auto it = g_vidro.find(bar);
    if (it == g_vidro.end()) return;
    if (it->second) { backdrop::Detach(it->second); DestroyWindow(it->second); }
    g_vidro.erase(it);
    g_vidroUlt.erase(bar);
}

LRESULT CALLBACK BarProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_PAINT: { PAINTSTRUCT ps; BeginPaint(h, &ps); EndPaint(h, &ps); HWND keep = g_cur; g_cur = h; Render(); g_cur = keep; return 0; }
    case WM_LBUTTONDOWN: case WM_RBUTTONUP: {
        float sc = ui::Scale(h);
        D2D1_POINT_2F pt{ (short)LOWORD(l) / sc, (short)HIWORD(l) / sc };
        HWND keep = g_cur;
        g_cur = h;  // the menus open below the clicked bar (on its monitor)
        if (m == WM_LBUTTONDOWN && CmdHeld()) {
            for (const auto& t : g_hits) {
                if (t.kind == K_TRAY && pt.x >= t.r.left && pt.x < t.r.right && pt.y >= t.r.top && pt.y < t.r.bottom) {
                    g_dragTrayIdx = t.index;
                    g_dragBar = h;
                    g_dragStartX = pt.x;
                    g_dragMoved = false;
                    SetCapture(h);
                    RenderAll();
                    g_cur = keep;
                    return 0;
                }
            }
        }
        Click(pt, m == WM_RBUTTONUP);
        g_cur = keep;
        return 0;
    }
    case WM_LBUTTONUP:
    case WM_CAPTURECHANGED: {
        if (g_dragTrayIdx >= 0) {
            if (m == WM_LBUTTONUP && GetCapture() == h) ReleaseCapture();
            g_dragTrayIdx = -1;
            g_dragBar = nullptr;
            g_dragMoved = false;
            RenderAll();
            return 0;
        }
        return 0;
    }
    case WM_MOUSEMOVE: {
        if (g_dragTrayIdx >= 0 && h == g_dragBar) {
            float sc = ui::Scale(h);
            float px = (short)LOWORD(l) / sc;
            if (std::abs(px - g_dragStartX) > 3.f) g_dragMoved = true;
            HWND keep = g_cur;
            g_cur = h;
            int targetIdx = -1;
            for (const auto& t : g_hits) {
                if (t.kind != K_TRAY || t.index == g_dragTrayIdx) continue;
                if (px >= t.r.left && px < t.r.right) { targetIdx = t.index; break; }
            }
            if (targetIdx >= 0 && g_dragTrayIdx < (int)tray::icons.size() && targetIdx < (int)tray::icons.size()) {
                auto vis = OrderedVisibleTrayIndices();
                auto itDrag = std::find(vis.begin(), vis.end(), g_dragTrayIdx);
                auto itTgt = std::find(vis.begin(), vis.end(), targetIdx);
                if (itDrag != vis.end() && itTgt != vis.end() && itDrag != itTgt) {
                    int val = *itDrag;
                    vis.erase(itDrag);
                    itTgt = std::find(vis.begin(), vis.end(), targetIdx);
                    // insert before or after target depending on drag direction
                    if (px < (g_hits[0].r.left)) {}
                    size_t posDrag = 0, posTgt = 0;
                    auto orig = OrderedVisibleTrayIndices();
                    for (size_t k = 0; k < orig.size(); k++) {
                        if (orig[k] == g_dragTrayIdx) posDrag = k;
                        if (orig[k] == targetIdx) posTgt = k;
                    }
                    if (posDrag < posTgt) vis.insert(itTgt + 1, val);
                    else vis.insert(itTgt, val);
                    std::vector<std::wstring> newOrder;
                    for (int idx : vis) newOrder.push_back(TrayFileKey(tray::icons[idx]));
                    SaveTrayOrder(newOrder);
                    g_dragMoved = true;
                    RenderAll();
                }
            }
            g_cur = keep;
            return 0;
        }
        // issue #58: with a bar menu open, moving the pointer over another title opens its menu, like on the Mac
        // (closes the open one and the bar receives a click on the new title after the menu loop finishes)
        if (g_open < 0 || h != g_openBar || !ctxmenu::IsOpen() || g_open >= (int)g_hits.size()) return 0;
        Kind ko = g_hits[g_open].kind;
        if (ko != K_LOGO && ko != K_APP && ko != K_MENU) return 0;
        float sc = ui::Scale(h);
        D2D1_POINT_2F p{ (short)LOWORD(l) / sc, (short)HIWORD(l) / sc };
        for (int i = 0; i < (int)g_hits.size(); i++) {
            const Hit& t = g_hits[i];
            if (i == g_open || (t.kind != K_LOGO && t.kind != K_APP && t.kind != K_MENU)) continue;
            if (p.x < t.r.left || p.x >= t.r.right || p.y < t.r.top || p.y >= t.r.bottom) continue;
            g_trocando = true;
            ctxmenu::Close();
            LONG cx = (LONG)std::lround((t.r.left + t.r.right) / 2 * sc), cy = (LONG)std::lround((t.r.top + t.r.bottom) / 2 * sc);
            PostMessageW(h, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(cx, cy));
            break;
        }
        return 0;
    }
    case WM_BARDISPLAYS: menubar::Displays(); return 0;
    case WM_BARMENU: {  // the app's menu read by the helper thread (issue #115)
        std::unique_ptr<MenuLido> r((MenuLido*)l);
        g_lendoMenu = false;
        if (r->items.empty() || !IsWindow(r->target)) return 0;
        if (r->hit < 0 || r->hit >= (int)g_hits.size() || g_hits[r->hit].kind != K_MENU) return 0;  // the bar changed during the reading
        int hit = r->hit; HWND target = r->target;
        ShowAt(hit, r->items, [target](int id) { MandaComando(target, id); });
        return 0;
    }
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_TIMER:
        if (w == 2) { TiqueOcultar(); return 0; }
        if (Desligada()) {  // issue #179: hides the bar (and those of the other monitors) even after turning the option on
            g_desligouBarra = true;
            if (IsWindowVisible(g_bar)) ShowWindow(g_bar, SW_HIDE);
            for (HWND b : g_extras) if (IsWindowVisible(b)) ShowWindow(b, SW_HIDE);
            shell::ApplyWorkArea();
            return 0;
        }
        BarraVolta();
        RefreshStatus(); Assenta(); menubar::Update();
        SyncVidro(g_bar); for (HWND b : g_extras) SyncVidro(b);  // glass bar (PR #18): on/off in Settings, tint, monitors
        if (shell::Setting(L"relogio_segundos", L"0") == L"1") {  // with seconds: the tick falls just after the second turns over
            SYSTEMTIME agora; GetLocalTime(&agora);
            SetTimer(h, 1, 1000 - agora.wMilliseconds + 15, nullptr);
        }
        return 0;
    case WM_WINDOWPOSCHANGED: SyncVidro(h); break;  // the glass follows the bar (place, size, hidden)
    case WM_DESTROY: DropVidro(h); break;
    case WM_BARSTATUS: PegaStatus(); menubar::Update(); return 0;
    case WM_SETTINGCHANGE:  // Windows switched between light and dark
        if (l && !lstrcmpiW((LPCWSTR)l, L"ImmersiveColorSet")) { menubar::ApplyTheme(); dock::ApplyTheme(); }
        break;
    case WM_DPICHANGED: case WM_DISPLAYCHANGE:
        // all the bars receive the notice: only the primary one rebuilds (afterwards, outside this WndProc)
        PostMessageW(g_bar, WM_BARDISPLAYS, 0, 0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

}  // namespace

HWND menubar::Hwnd() { return g_bar; }
void menubar::SoundChanged(bool device) {
    if (!g_bar) return;
    if (device) g_audioStale = true;
    RefreshStatus();
    if (g_open < 0) RenderAll();
}
bool menubar::SoundIcon(RECT* out) {
    if (!g_bar || !IsWindowVisible(Cur())) return false;
    for (auto& h : g_hits)
        if (h.kind == K_SOUND) {
            float sc = ui::Scale(Cur());
            RECT wr; GetWindowRect(Cur(), &wr);
            *out = { wr.left + (LONG)std::lround(h.r.left * sc), wr.top, wr.left + (LONG)std::lround(h.r.right * sc), wr.bottom };
            return true;
        }
    return false;
}
void menubar::ApplyTheme() {
    if (!g_bar) return;
    {   // theme changed (Sequoia 26 pt / Tahoe 30 pt): the bar changes height
        static float lastPt = 0;
        if (lastPt && lastPt != BAR_PT) menubar::Displays();
        lastPt = BAR_PT;
    }
    BarGlass(g_bar);
    InvalidateRect(g_bar, nullptr, FALSE);
    for (HWND b : g_extras) { BarGlass(b); InvalidateRect(b, nullptr, FALSE); }
}
static bool g_fsOn;
static HMONITOR g_fsMon;
// issue #53: in fullscreen, like on the Mac ("Full Screen Only"), the bar appears with the pointer at the top edge and
// disappears when it leaves. Never in a game (engine class, game program or exclusive Direct3D: the bar on top took
// the game out of fullscreen) nor with the screen locked. barra_tela_cheia=0 hides it for good again.
static bool g_fsRevela;
// Hide and show automatically (barra_ocultar=1, Settings > Control Center, like on the Mac; issue #40): the bar doesn't
// reserve the top (maximized windows go all the way up) and only appears with the pointer at the top edge of the screen; it disappears
// when it leaves (and no menu of it is open). With the bar on the Dock's line it doesn't apply.
static bool g_revelada;
// Menu bar turned off (barra_desligada=1, issue #179): never appears and doesn't reserve the top
static bool Desligada() { return shell::Setting(L"barra_desligada", L"0") == L"1"; }
static bool Ocultar();
static void BarraVolta() {
    // option turned off again: the bar comes back. Only when it was this that hid it (the bar also disappears for other reasons,
    // like fullscreen and auto-hide, and those handle the return)
    if (!g_desligouBarra) return;
    g_desligouBarra = false;
    if (IsWindowVisible(g_bar) || g_fsOn || Ocultar()) { shell::ApplyWorkArea(); return; }
    ShowWindow(g_bar, SW_SHOWNOACTIVATE);
    for (HWND b : g_extras) ShowWindow(b, SW_SHOWNOACTIVATE);
    shell::ApplyWorkArea();
}
static bool Ocultar() { return shell::Setting(L"barra_ocultar", L"0") == L"1" && !menubar::Embaixo(); }
static bool Escondida(HWND b, HMONITOR hm) {
    if (Desligada()) return true;
    if (g_fsOn && (!g_fsMon || g_fsMon == hm)) return !(g_fsRevela && g_revelada);
    return Ocultar() && !g_revelada;
}
static void Revela(bool on) {
    if (on == g_revelada) return;
    g_revelada = on;
    std::vector<HWND> all{ g_bar };
    all.insert(all.end(), g_extras.begin(), g_extras.end());
    auto alheias = shell::AlheiasNoTopo();
    for (HWND b : all) {
        bool hide = Escondida(b, MonitorFromWindow(b, MONITOR_DEFAULTTONEAREST));
        if (hide == !IsWindowVisible(b)) continue;
        ShowWindow(b, hide ? SW_HIDE : SW_SHOWNOACTIVATE);
        if (!hide) SetWindowPos(b, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    shell::DevolveAlheias(alheias);
}
// pointer at the top of a monitor with a bar for ~120 ms: shows it; outside it (with slack) for ~400 ms: hides it
static void TiqueOcultar() {
    if (Desligada()) return;
    if (!Ocultar() && !(g_fsOn && g_fsRevela)) { Revela(true); KillTimer(g_bar, 2); return; }
    POINT pt; if (!GetCursorPos(&pt)) return;
    HMONITOR hm = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{ sizeof(mi) }; if (!GetMonitorInfoW(hm, &mi)) return;
    bool temBarra = (mi.dwFlags & MONITORINFOF_PRIMARY) || !g_extras.empty();
    static DWORD noTopo, fora;
    DWORD agora = GetTickCount();
    bool botao = GetAsyncKeyState(VK_LBUTTON) < 0 || GetAsyncKeyState(VK_RBUTTON) < 0;
    if (!g_revelada) {
        bool topo = temBarra && pt.y <= mi.rcMonitor.top + 1 && !botao && !(g_fsOn && !g_fsRevela && (!g_fsMon || g_fsMon == hm));
        if (!topo) { noTopo = 0; return; }
        if (!noTopo) noTopo = agora;
        if (agora - noTopo >= 120) { noTopo = 0; fora = 0; Revela(true); }
        return;
    }
    bool perto = pt.y <= mi.rcMonitor.top + menubar::HeightOn(hm) + 12 || g_open >= 0 || ctxmenu::IsOpen();
    if (perto) { fora = 0; return; }
    if (!fora) fora = agora;
    if (agora - fora >= 400) { fora = 0; Revela(false); }
}
void menubar::SetFullscreen(bool on, HMONITOR mon, HWND janela) {
    if (!g_bar) return;
    bool revela = false;
    if (on && mon && !bloqueio::Active() && shell::Setting(L"barra_tela_cheia", L"1") == L"1") {
        QUERY_USER_NOTIFICATION_STATE q{};
        bool d3d = SUCCEEDED(SHQueryUserNotificationState(&q)) && q == QUERY_USER_NOTIFICATION_STATE::QUNS_RUNNING_D3D_FULL_SCREEN;
        HWND fg = janela ? janela : GetForegroundWindow();  // the fullscreen app, even when another monitor has the focus (issue #126)
        wchar_t cls[64] = {}, path[MAX_PATH] = {};
        GetClassNameW(fg, cls, 64);
        DWORD pid = 0; GetWindowThreadProcessId(fg, &pid);
        if (HANDLE ph = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) { DWORD n = MAX_PATH; QueryFullProcessImageNameW(ph, 0, path, &n); CloseHandle(ph); }
        revela = !d3d && !jogos::ClasseDeJogo(cls) && path[0] && !jogos::ProgramaDeJogo(path);
    }
    if (on && (!g_fsOn || g_fsMon != mon || revela != g_fsRevela)) g_revelada = false;  // entered fullscreen: starts hidden
    if (!on && g_fsOn && !Ocultar()) g_revelada = true;
    g_fsOn = on; g_fsMon = mon; g_fsRevela = revela;
    if (revela) SetTimer(g_bar, 2, 50, nullptr);
    std::vector<HWND> all{ g_bar };
    all.insert(all.end(), g_extras.begin(), g_extras.end());
    auto alheias = shell::AlheiasNoTopo();  // other apps' "always on top" windows (issue #33) come back on top at the end
    struct Fim { std::vector<HWND>& a; ~Fim() { shell::DevolveAlheias(a); } } fim{ alheias };
    for (HWND b : all) {
        bool hide = Escondida(b, MonitorFromWindow(b, MONITOR_DEFAULTTONEAREST));  // only the fullscreen monitor's bar
        if (hide == !IsWindowVisible(b)) continue;
        ShowWindow(b, hide ? SW_HIDE : SW_SHOWNOACTIVATE);
        if (!hide) SetWindowPos(b, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
}
bool shell::Hora12() {
    std::wstring f = shell::Setting(L"relogio_formato", L"auto");
    if (f == L"12") return true;
    if (f == L"24") return false;
    // automatic: the Windows time format ("h:mm tt" = 12-hour; "HH:mm" = 24-hour)
    static std::wstring lido; static bool doze = false; static ULONGLONG quando = 0;
    if (!quando || GetTickCount64() - quando > 60000) {
        wchar_t b[80] = {};
        GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_STIMEFORMAT, b, 80);
        lido = b; quando = GetTickCount64();
        doze = lido.find(L'h') != std::wstring::npos;
    }
    return doze;
}
std::wstring shell::Hora(const SYSTEMTIME& st, bool segundos, bool ampm) {
    wchar_t b[48];
    if (!shell::Hora12()) {
        if (segundos) swprintf_s(b, L"%02d:%02d:%02d", st.wHour, st.wMinute, st.wSecond);
        else swprintf_s(b, L"%02d:%02d", st.wHour, st.wMinute);
        return b;
    }
    int h = st.wHour % 12; if (!h) h = 12;
    wchar_t sufixo[16] = {};  // AM/PM from the Windows locale (or AM/PM)
    if (!GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, st.wHour < 12 ? LOCALE_S1159 : LOCALE_S2359, sufixo, 16) || !sufixo[0])
        wcscpy_s(sufixo, st.wHour < 12 ? L"AM" : L"PM");
    if (segundos) swprintf_s(b, L"%d:%02d:%02d", h, st.wMinute, st.wSecond);
    else swprintf_s(b, L"%d:%02d", h, st.wMinute);
    std::wstring r = b;
    if (ampm) r += std::wstring(L" ") + sufixo;
    return r;
}

int menubar::Height() { return g_bar ? (int)std::lround(BAR_PT * ui::Scale(g_bar)) : (int)std::lround(BAR_PT * GetDpiForSystem() / 96.f); }
int menubar::HeightOn(HMONITOR mon) {
    UINT dx = 96, dy = 96;
    if (FAILED(GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dx, &dy))) dx = GetDpiForSystem();
    return (int)std::lround(BAR_PT * dx / 96.f);
}

static bool AllMonitors() { return shell::Setting(L"barra_todos_monitores", L"1") != L"0"; }
// What the bar occupies at the top of the monitor (desktop, side Dock): 0 on the secondary ones without a bar
int menubar::ReservedOn(HMONITOR mon) {
    MONITORINFO mi{ sizeof(mi) };
    bool prim = GetMonitorInfoW(mon, &mi) && (mi.dwFlags & MONITORINFOF_PRIMARY);
    if (Desligada()) return 0;
    if (menubar::Embaixo()) return 0;  // the top of every monitor goes back to the windows
    if (Ocultar()) return 0;  // hide automatically: the top belongs to the windows, the bar appears on top
    if (prim) return Height();
    return AllMonitors() ? HeightOn(mon) : 0;
}
bool menubar::Embaixo() {
    if (shell::Setting(L"barra_embaixo", L"0") != L"1" || liquid::Leopard()) return false;
    if (!dock::Hwnd() || dock::Posicao() != 0) return false;
    HMONITOR prim = MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    if (dock::MonitorHandle() != prim) return false;
    // Dock too wide (many apps or minimized windows, notebook screen): with no room on the sides for the apple, the
    // app name and the clock, the bar ended up behind the Dock (issue #29, photo of a ThinkPad). So it goes back
    // to the top until the Dock shrinks. 30 pt of slack between entering and leaving, so it doesn't keep jumping.
    static bool cabia = true;
    RECT v; MONITORINFO mi{ sizeof(mi) };
    POINT pt; GetCursorPos(&pt);
    if (dock::Vidro(&v) && !PtInRect(&v, pt) && GetMonitorInfoW(prim, &mi)) {  // magnified by the pointer: doesn't count
        float sc = GetDpiForWindow(dock::Hwnd()) / 96.f;
        float esq = (v.left - mi.rcMonitor.left) / sc, dir = (mi.rcMonitor.right - v.right) / sc;
        float precisa = cabia ? 150.f : 180.f;  // apple + app name on the left; clock and Control Center on the right
        cabia = esq >= precisa && dir >= precisa;
    }
    return cabia;
}
int menubar::ReservedBottom(HMONITOR mon) {
    if (!menubar::Embaixo() || mon != MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY)) return 0;
    return std::max(dock::ReservedHeight(), HeightOn(mon));  // with the Dock hidden, the bar's height is what's left
}
int menubar::TopInset() { return menubar::Embaixo() ? 0 : Height(); }

// One bar per monitor (like on the Mac): the primary one on the primary monitor and an equal one on each of the others.
void menubar::Displays() {
    if (!g_bar) return;
    struct Mon { HMONITOR hm; RECT r; };
    std::vector<Mon> others;
    Mon prim{};
    std::pair<std::vector<Mon>*, Mon*> ctx{ &others, &prim };
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR hm, HDC, LPRECT, LPARAM p) -> BOOL {
        MONITORINFO mi{ sizeof(mi) };
        if (!GetMonitorInfoW(hm, &mi)) return TRUE;
        auto* v = (std::pair<std::vector<Mon>*, Mon*>*)p;
        if (mi.dwFlags & MONITORINFOF_PRIMARY) *v->second = { hm, mi.rcMonitor };
        else v->first->push_back({ hm, mi.rcMonitor });
        return TRUE;
    }, (LPARAM)&ctx);
    if (!prim.hm) { prim.hm = MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY); MONITORINFO mi{ sizeof(mi) }; GetMonitorInfoW(prim.hm, &mi); prim.r = mi.rcMonitor; }
    // "Show the menu bar on all monitors" off (barra_todos_monitores=0): only the primary one's
    const bool baixo = menubar::Embaixo();
    if (!AllMonitors() || baixo) others.clear();
    Assenta();
    if (!baixo) { auto alheias = shell::AlheiasNoTopo(); SetWindowPos(g_bar, HWND_TOPMOST, prim.r.left, prim.r.top, prim.r.right - prim.r.left, HeightOn(prim.hm), SWP_NOACTIVATE); shell::DevolveAlheias(alheias); }
    // left over (monitor turned off): closes
    while (g_extras.size() > others.size()) {
        HWND b = g_extras.back();
        g_extras.pop_back();
        apps::ours.erase(std::remove(apps::ours.begin(), apps::ours.end(), b), apps::ours.end());
        if (g_cur == b) g_cur = nullptr;
        if (g_openBar == b) g_openBar = nullptr;
        DestroyWindow(b);
        g_state.erase(b);
    }
    // missing (new monitor): creates
    while (g_extras.size() < others.size()) {
        HWND b = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"ShellBarraDeMenus", L"Barra de menus", WS_POPUP,
                                 0, 0, 100, 20, nullptr, nullptr, (HINSTANCE)GetWindowLongPtrW(g_bar, GWLP_HINSTANCE), nullptr);
        if (!b) break;
        g_extras.push_back(b);
        apps::ours.push_back(b);
        g_state[b].s.hwnd = b;
        DWORD corner = 1;
        DwmSetWindowAttribute(b, 33, &corner, sizeof(corner));
        BarGlass(b);
    }
    for (size_t i = 0; i < g_extras.size(); i++) {
        const RECT& r = others[i].r;
        bool hide = Escondida(g_extras[i], others[i].hm);
        SetWindowPos(g_extras[i], HWND_TOPMOST, r.left, r.top, r.right - r.left, HeightOn(others[i].hm),
                     SWP_NOACTIVATE | (hide ? SWP_HIDEWINDOW : SWP_SHOWWINDOW));
    }
    if (Ocultar()) { g_revelada = false; if (IsWindowVisible(g_bar)) ShowWindow(g_bar, SW_HIDE); for (HWND b : g_extras) ShowWindow(b, SW_HIDE); SetTimer(g_bar, 2, 50, nullptr); }
    else {
        KillTimer(g_bar, 2);
        g_revelada = false;
        if (!IsWindowVisible(g_bar) && !Escondida(g_bar, prim.hm)) ShowWindow(g_bar, SW_SHOWNOACTIVATE);
    }
    static size_t lastN = (size_t)-1;
    if (lastN != g_extras.size()) { lastN = g_extras.size(); Log(L"barra de menus: %zu monitor(es) a mais", lastN); }
    RenderAll();
    shell::ApplyWorkArea();
}

bool menubar::Create(HINSTANCE hi) {
    WNDCLASSW wc{}; wc.lpfnWndProc = BarProc; wc.hInstance = hi; wc.lpszClassName = L"ShellBarraDeMenus";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    WNDCLASSW oc{}; oc.lpfnWndProc = DefWindowProcW; oc.hInstance = hi; oc.lpszClassName = L"ShellDonoDosMenus";
    RegisterClassW(&oc);
    g_owner = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_LAYERED, oc.lpszClassName, L"", WS_POPUP, -32000, -32000, 1, 1, nullptr, nullptr, hi, nullptr);
    SetLayeredWindowAttributes(g_owner, 0, 0, LWA_ALPHA);
    g_bar = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, wc.lpszClassName, L"Barra de menus", WS_POPUP,
                            0, 0, GetSystemMetrics(SM_CXSCREEN), menubar::Height(), nullptr, nullptr, hi, nullptr);
    if (!g_bar) return false;
    apps::ours.push_back(g_bar);
    apps::ours.push_back(g_owner);
    g_s.hwnd = g_bar;
    DWORD corner = 1;  // no rounded corners
    DwmSetWindowAttribute(g_bar, 33, &corner, sizeof(corner));
    BarGlass(g_bar);
    g_tf = ui::Format(13.5f, DWRITE_FONT_WEIGHT_MEDIUM);  // the Mac draws the bar with vibrancy: the letters look fuller
    g_tfBold = ui::Format(13.5f, DWRITE_FONT_WEIGHT_BOLD);
    g_tfBadge = ui::Format(10, DWRITE_FONT_WEIGHT_NORMAL, false, DWRITE_TEXT_ALIGNMENT_CENTER);  // not bold (issue #8)
    if (g_tfBadge) g_tfBadge->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    g_tfIcon = ui::Format(14, DWRITE_FONT_WEIGHT_NORMAL, true, DWRITE_TEXT_ALIGNMENT_CENTER);
    RefreshStatus();
    ShowWindow(g_bar, SW_SHOWNOACTIVATE);
    SetTimer(g_bar, 1, 1000, nullptr);
    Update();
    Displays();  // an equal bar on each of the other monitors
    return true;
}

void menubar::Update() {
    auto isVisibleReal = [](HWND h) {
        if (!h || !IsWindow(h) || !IsWindowVisible(h) || IsIconic(h)) return false;
        DWORD cloaked = 0;
        if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return false;
        return true;
    };
    HWND fg = GetForegroundWindow();
    if (!fg) {
        g_onDesktop = true; g_finderActive = true; g_fg = nullptr;
    } else if (!apps::IsShellWindow(fg)) {
        HWND root = GetAncestor(fg, GA_ROOTOWNER);
        if (root) fg = root;
        wchar_t cls[64] = {}; GetClassNameW(fg, cls, 64);
        bool desktop = mesa::IsDeskClass(cls) || !wcscmp(cls, L"Shell_TrayWnd") ||
                       !wcscmp(cls, L"Shell_SecondaryTrayWnd") || !wcscmp(cls, L"SequoiaMesaControle");
        if (desktop || !isVisibleReal(fg)) {
            g_onDesktop = true; g_finderActive = true; g_fg = nullptr;
        } else {
            g_onDesktop = false;
            if (fg != g_fg) {
                g_fg = fg;
                App* a = apps::OfWindow(fg);
                g_finderActive = a && a->finder;
            }
        }
    } else if (!isVisibleReal(g_fg)) {
        g_onDesktop = true; g_finderActive = true; g_fg = nullptr;
    }
    App* a = ActiveApp();
    g_appName = a ? (a->finder ? a->name : apps::NomeVisivel(a->name, a->exe.empty() ? a->id : a->exe)) : L"Finder";
    if (wchar_t cls[32] = {}; g_fg && GetClassNameW(g_fg, cls, 32) && !wcscmp(cls, L"AjustesJanela")) g_appName = TrPick(L"Ajustes do Sistema", L"System Settings");
    g_hmenu = (g_fg && !g_finderActive) ? GetMenu(g_fg) : nullptr;
    if (!g_hmenu && g_fg && !g_finderActive) g_hmenu = (HMENU)GetPropW(g_fg, L"MacJanelaMenu");  // taken from the window by MacJanela.dll
    g_titles.clear();
    g_hmenuIndices.clear();
    if (g_hmenu && IsMenu(g_hmenu)) {
        int n = GetMenuItemCount(g_hmenu);
        std::wstring helpLocal = Tr(L"Ajuda");
        auto eqNoCase = [](const std::wstring& s1, const std::wstring& s2) {
            return s1.size() == s2.size() && _wcsicmp(s1.c_str(), s2.c_str()) == 0;
        };
        for (int k = 0; k < n; k++) {
            wchar_t buf[128] = {};
            GetMenuStringW(g_hmenu, k, buf, 127, MF_BYPOSITION);
            std::wstring title = buf[0] ? Clean(buf) : L"?";
            if (eqNoCase(title, L"Help") || eqNoCase(title, L"Ajuda") || eqNoCase(title, helpLocal)) continue;
            g_titles.push_back(title);
            g_hmenuIndices.push_back(k);
        }
    } else {
        g_hmenu = nullptr;
        g_titles = GenericTitles(a);
    }
    if (g_open < 0) RenderIfChanged();
}

void menubar::IconsChanged() {
    g_fileIconCache.clear();
    g_trayIconRev.fetch_add(1);
    if (g_bar) RenderAll();
}
