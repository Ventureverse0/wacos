// Spotlight, like the Mac one: a glass search field at the top of the screen (Win+Space or the magnifier on the
// menu bar). As you type, the panel grows in a single column: the best result in a card, then Apps,
// System Settings, Documents, Folders, Images (as thumbnails), Music and Movies, Other and Web,
// with the typed text in bold. Sources: apps from the Windows Apps folder, Settings pages,
// the built-in file index (indice.cpp, on a thread), a calculator and "Search the Web".
// Keys: ↑/↓ (and ←/→ in the thumbnails) select, Enter opens, Ctrl+Enter shows in Files, Esc clears/closes.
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

// Measurements of the new Mac Spotlight (pt): panel 600, field 52, radius 18; a single column, with the
// best result in a card (56), headers (24), rows (30) and images as thumbnails (68).
// W, FIELD_H, CARD_H and WIN_H change with the theme (Metricas(), on every open): Sequoia 720 × 60; Tahoe 640 × 56
float W = 720, FIELD_H = 60, CARD_H = 66;
const float RADIUS = 22, PAD = 12, ROW_H = 36, HEAD_H = 28, TILE = 86, TILE_GAP = 10, MAX_LIST_H = 470;
// app grid (Tahoe Apps mode): before, 5 columns of 112 with 64 icons; the macOS 26 Apps (guide,
// section 39, measured) is a panel 764 wide with 7 columns of 112 × 92 cells, 77 icons and 18 name
float APP_CELL_H = 92, APP_ICON = 77, APP_COLS = 7, APP_ICON_TOP = 1, APP_NAME_TOP = 76;
const float CHIPS_H = 42;
float WIN_H = FIELD_H + 1 + MAX_LIST_H;  // the windows always have this size; only the glass clip animates
float CIRC_GAP = 12;
// macOS 27 Golden Gate (2x captures from 512 Pixels: Spotlight-Search-v2, Spotlight-Actions, Apps): the bar is a
// dark, blurred capsule of 520 × 85 and the results come in a separate glass panel, 11 below, with 30 corners;
// rows of 63.5 with a 36 icon and the selected one in a light pill (not blue). Without the capsule with the four circles.
float GG_GAP = 0;
const float GG_BAR_W = 520;
// Tahoe, macOS26-Theme-Reference guide (sections 39 and 56, measured with Accessibility): 640 × 56 bar (the capsule and
// the 4 mode circles, one every 64), list 640 wide, rows of 57 with a 38 icon, top at 30 % of the
// screen height; with results, 26 corners
extern int g_mode;
void Metricas() {
    bool t = liquid::On();
    W = t ? (g_mode == 1 ? 764.f : 640.f) : 720.f;  // Tahoe: Apps (Apps mode) is wider
    FIELD_H = t ? 56.f : 60.f;
    CARD_H = t ? 57.f : 66.f;
    CIRC_GAP = t ? 8.f : 12.f;
    GG_GAP = 0;
    if (t && liquid::Golden()) {
        W = g_mode == 1 ? 842.f : GG_BAR_W;  // Apps (Apps.png capture): 842 panel under the centered 520 bar
        FIELD_H = 85;
        CARD_H = 63.5f;
        GG_GAP = 11;
    }
    if (liquid::Leopard()) {  // Leopard: the 10.5 Spotlight menu, pinned to the menu bar on the right
        W = 380; FIELD_H = 34; CARD_H = 20;
    }
    WIN_H = FIELD_H + 1 + GG_GAP + MAX_LIST_H;
}
const float LEO_ROW = 20, LEO_COL = 112;  // Leopard: 20 rows and the categories column
const UINT WM_SP_FILES = WM_APP + 60, WM_SP_ICON = WM_APP + 61, WM_SP_APPS = WM_APP + 62, WM_SP_FRAME = WM_APP + 63, WM_SP_SUGG = WM_APP + 64, WM_SP_FORA = WM_APP + 65;
const UINT_PTR T_SEARCH = 1, T_CARET = 2, T_ICONS = 3, T_REGRAB = 4, T_VOZ = 5;
// issue #321: clicking another app's text field sometimes does not deactivate Spotlight (Windows does not send
// WM_ACTIVATE): while open, it checks the foreground window and closes when it belongs to another program
const UINT_PTR T_FRENTE = 9;
const UINT WM_SP_VOZ = WM_APP + 66;  // voz.cpp: the spoken text (dictated by the field microphone)

enum Kind { K_APP, K_SETTING, K_DOC, K_FOLDER, K_IMAGE, K_MEDIA, K_OTHER, K_CALC, K_WEB, K_AI };  // K_AI: Ask Siri (issue #39)

struct Result {
    Kind kind;
    std::wstring name, target, detail;  // target: app parsing, page id, path, account text
    int score = 0;
};

enum RowType { R_HEAD, R_CARD, R_ROW, R_TILE, R_APP, R_MODE };  // R_MODE: macOS 27, the modes in the empty Spotlight list  // R_APP: Tahoe app-grid cell (icon and name below)
struct Row {  // header (res < 0), best-result card, row or thumbnail
    std::wstring head;
    int res = -1;
    RowType type = R_ROW;
    D2D1_RECT_F r{};  // position in the content (without scrolling)
    int sect = -1;    // header: the section Kind (for "Show More")
};
std::set<int> g_more, g_canMore;  // sections fully expanded / sections that have more than they show (like on the Mac)

struct LApp { std::wstring name, parsing, lower; int use = 0; std::wstring words; };  // words: aliases (our apps)  // use: how much it is used (Windows UserAssist + opens via Spotlight)
struct SettingPage { const wchar_t* name; const wchar_t* words; const wchar_t* id; };

const SettingPage SETTINGS[] = {
    { L"Wi‑Fi", L"wifi rede sem fio internet wireless network", L"wifi" }, { L"Bluetooth", L"fone mouse teclado dispositivos headphones devices pairing", L"bluetooth" },
    { L"Rede", L"ethernet internet ip firewall vpn proxy network internet connection", L"rede" }, { L"Energia", L"bateria economia repouso power battery sleep", L"energia" },
    { L"Geral", L"sobre atualização armazenamento data hora idioma início general about software update storage date time language startup login", L"geral" },
    { L"Acessibilidade", L"narrador lupa legendas accessibility narrator magnifier captions", L"acessibilidade" }, { L"Aparência", L"tema escuro claro destaque cor appearance theme dark light mode accent color", L"aparencia" },
    { L"Apple Intelligence e Siri", L"copilot fala voz assistente voice speech assistant", L"inteligencia" },
    { L"Central de Controle", L"barra de menus relógio ícones control center menu bar clock tray icons", L"central" }, { L"Mesa e Dock", L"dock tamanho ampliação ocultar janelas desktop dock size magnification autohide windows", L"dock" },
    { L"Telas", L"monitor brilho resolução escala night shift display screen brightness resolution scale night", L"telas" }, { L"Protetor de Tela", L"proteção de tela screen saver screensaver", L"protetor" },
    { L"Spotlight", L"pesquisa busca índice search index", L"spotlight" }, { L"Imagem de Fundo", L"papel de parede wallpaper background desktop picture", L"fundo" },
    { L"Notificações", L"avisos alertas notifications alerts", L"notificacoes" }, { L"Som", L"volume saída entrada alto-falante microfone sound audio speaker output input microphone", L"som" },
    { L"Foco", L"não incomodar focus do not disturb", L"foco" }, { L"Tempo de Uso", L"família limites screen time family", L"tempo" },
    { L"Tela Bloqueada", L"bloqueio senha protetor lock screen password", L"bloqueio" },
    { L"Privacidade e Segurança", L"localização câmera microfone permissões segurança privacy security location camera microphone permissions", L"privacidade" },
    { L"Touch ID e Senha", L"windows hello digital pin senha password fingerprint sign-in", L"senha" }, { L"Usuários e Grupos", L"contas usuários users accounts", L"usuarios" },
    { L"Contas de Internet", L"email e-mail contas internet accounts mail", L"contas" }, { L"Game Center", L"jogos xbox games", L"jogos" },
    { L"iCloud", L"onedrive nuvem backup cloud", L"nuvem" }, { L"Teclado", L"repetição teclas digitação keyboard typing repeat", L"teclado" },
    { L"Mouse", L"rastreamento clique rolagem pointer scroll tracking", L"mouse" }, { L"Trackpad", L"touchpad gestos gestures", L"trackpad" },
    { L"Impressoras e Scanners", L"imprimir scanner printers print", L"impressoras" },
};

// ---- Windows Settings and tools ("device manager", "add or remove programs"): the most searched ones, with aliases
// in English and Portuguese, plus all the Control Panel tasks that Windows lists ("All Tasks", ~200,
// in the system language). abre: ms-settings:, a System32 file or "file|arguments".
struct WinTool { const wchar_t *pt, *en, *abre, *icone, *palavras; };
const WinTool WIN_TOOLS[] = {
    { L"Configurações do Windows", L"Windows Settings", L"ms-settings:", L"", L"settings configuracoes ajustes do windows pc settings" },
    { L"Gerenciador de Dispositivos", L"Device Manager", L"devmgmt.msc", L"", L"devmgmt drivers driver hardware dispositivos devices" },
    { L"Adicionar ou remover programas", L"Add or remove programs", L"ms-settings:appsfeatures", L"", L"uninstall desinstalar apps aplicativos instalados installed features recursos" },
    { L"Programas e Recursos", L"Programs and Features", L"appwiz.cpl", L"", L"appwiz uninstall desinstalar programs programas" },
    { L"Painel de Controle", L"Control Panel", L"control.exe", L"control.exe", L"classic settings painel controle" },
    { L"Gerenciamento de Disco", L"Disk Management", L"diskmgmt.msc", L"", L"diskmgmt partition particao format formatar drive hd ssd" },
    { L"Serviços", L"Services", L"services.msc", L"", L"services servicos windows" },
    { L"Gerenciamento do Computador", L"Computer Management", L"compmgmt.msc", L"", L"compmgmt" },
    { L"Visualizador de Eventos", L"Event Viewer", L"eventvwr.msc", L"", L"eventvwr logs eventos errors erros" },
    { L"Agendador de Tarefas", L"Task Scheduler", L"taskschd.msc", L"", L"taskschd scheduled tasks tarefas agendadas" },
    { L"Gerenciador de Tarefas do Windows", L"Windows Task Manager", L"taskmgr.exe", L"taskmgr.exe", L"task manager taskmgr processos processes" },
    { L"Editor do Registro", L"Registry Editor", L"regedit.exe", L"regedit.exe", L"regedit registry registro" },
    { L"Editor de Política de Grupo", L"Edit Group Policy", L"gpedit.msc", L"", L"gpedit local group policy editor politica" },
    { L"Configuração do Sistema", L"System Configuration", L"msconfig.exe", L"msconfig.exe", L"msconfig boot safe mode modo de seguranca" },
    { L"Informações do Sistema", L"System Information", L"msinfo32.exe", L"msinfo32.exe", L"msinfo32 specs especificacoes" },
    { L"Monitor de Recursos", L"Resource Monitor", L"resmon.exe", L"resmon.exe", L"resmon disk cpu network memoria" },
    { L"Monitor de Desempenho", L"Performance Monitor", L"perfmon.exe", L"perfmon.exe", L"perfmon performance" },
    { L"Limpeza de Disco", L"Disk Cleanup", L"cleanmgr.exe", L"cleanmgr.exe", L"cleanmgr clean temp limpar" },
    { L"Desfragmentar e Otimizar Unidades", L"Defragment and Optimize Drives", L"dfrgui.exe", L"dfrgui.exe", L"defrag trim optimize otimizar" },
    { L"Diagnóstico de Memória", L"Windows Memory Diagnostic", L"mdsched.exe", L"mdsched.exe", L"mdsched ram memory test" },
    { L"Diagnóstico do DirectX", L"DirectX Diagnostic Tool", L"dxdiag.exe", L"dxdiag.exe", L"dxdiag directx gpu" },
    { L"Versão do Windows", L"About Windows", L"winver.exe", L"winver.exe", L"winver version versao build" },
    { L"Mapa de Caracteres", L"Character Map", L"charmap.exe", L"charmap.exe", L"charmap symbols simbolos" },
    { L"Propriedades do Sistema", L"System Properties", L"sysdm.cpl", L"", L"sysdm advanced avancado computer name nome do computador" },
    { L"Variáveis de Ambiente", L"Environment Variables", L"rundll32.exe|sysdm.cpl,EditEnvironmentVariables", L"SystemPropertiesAdvanced.exe", L"env path environment variaveis" },
    { L"Ponto de Restauração", L"System Restore Point", L"SystemPropertiesProtection.exe", L"SystemPropertiesProtection.exe", L"restore restauracao protection protecao" },
    { L"Opções de Desempenho", L"Performance Options", L"SystemPropertiesPerformance.exe", L"SystemPropertiesPerformance.exe", L"visual effects pagefile memoria virtual efeitos" },
    { L"Conexões de Rede", L"Network Connections", L"ncpa.cpl", L"", L"ncpa adapter adaptador ethernet ip" },
    { L"Painel de Som", L"Sound Control Panel", L"mmsys.cpl", L"", L"mmsys playback recording reproducao gravacao audio devices" },
    { L"Propriedades do Mouse", L"Mouse Properties", L"main.cpl", L"", L"pointer cursor ponteiro mouse" },
    { L"Propriedades da Internet", L"Internet Options", L"inetcpl.cpl", L"", L"inetcpl internet proxy" },
    { L"Data e Hora clássico", L"Date and Time control panel", L"timedate.cpl", L"", L"timedate clock relogio" },
    { L"Opções de Energia", L"Power Options", L"powercfg.cpl", L"", L"powercfg power plan plano de energia" },
    { L"Região clássico", L"Region control panel", L"intl.cpl", L"", L"intl region format regiao" },
    { L"Controladores de Jogo", L"Game Controllers", L"joy.cpl", L"", L"joystick controle gamepad calibrate" },
    { L"Firewall do Windows", L"Windows Firewall", L"wf.msc", L"", L"firewall ports portas defender" },
    { L"Dispositivos e Impressoras", L"Devices and Printers", L"control.exe|printers", L"", L"printers impressoras devices" },
    { L"Conexão de Área de Trabalho Remota", L"Remote Desktop Connection", L"mstsc.exe", L"mstsc.exe", L"rdp mstsc remote remoto" },
    { L"Recursos do Windows", L"Turn Windows features on or off", L"OptionalFeatures.exe", L"OptionalFeatures.exe", L"optional features wsl hyper-v net framework recursos" },
    { L"Segurança do Windows", L"Windows Security", L"windowsdefender:", L"", L"defender antivirus virus seguranca" },
    { L"Windows Update", L"Windows Update", L"ms-settings:windowsupdate", L"", L"updates atualizacao atualizar" },
    { L"Histórico de atualizações", L"Update history", L"ms-settings:windowsupdate-history", L"", L"updates kb atualizacoes" },
    { L"Sobre o PC", L"About your PC", L"ms-settings:about", L"", L"specs especificacoes rename pc renomear system sistema" },
    { L"Configurações de Tela", L"Display settings", L"ms-settings:display", L"", L"resolution resolucao scale escala monitor hdr refresh rate hz taxa" },
    { L"Tela avançada", L"Advanced display", L"ms-settings:display-advanced", L"", L"refresh rate hz taxa de atualizacao monitor" },
    { L"Gráficos", L"Graphics settings", L"ms-settings:display-advancedgraphics", L"", L"gpu graphics placa de video graficos" },
    { L"Luz noturna", L"Night light", L"ms-settings:nightlight", L"", L"blue light luz azul" },
    { L"Configurações de Som", L"Sound settings", L"ms-settings:sound", L"", L"audio volume microphone microfone" },
    { L"Misturador de Volume", L"Volume mixer", L"ms-settings:apps-volume", L"", L"mixer volume por app audio" },
    { L"Notificações do Windows", L"Windows notifications", L"ms-settings:notifications", L"", L"notifications avisos toast" },
    { L"Energia e Suspensão", L"Power and sleep", L"ms-settings:powersleep", L"", L"battery bateria sleep suspender screen off" },
    { L"Armazenamento", L"Storage settings", L"ms-settings:storagesense", L"", L"storage sense espaco disk space" },
    { L"Discos e Volumes", L"Disks and volumes", L"ms-settings:disksandvolumes", L"", L"disk ssd drive volume" },
    { L"Multitarefa", L"Multitasking", L"ms-settings:multitasking", L"", L"snap alt tab virtual desktops" },
    { L"Para Desenvolvedores", L"For developers", L"ms-settings:developers", L"", L"developer mode desenvolvedor terminal" },
    { L"Ativação", L"Activation", L"ms-settings:activation", L"", L"license licenca product key chave" },
    { L"Solução de Problemas", L"Troubleshoot", L"ms-settings:troubleshoot", L"", L"troubleshooter fix corrigir problemas" },
    { L"Recuperação", L"Recovery", L"ms-settings:recovery", L"", L"reset restaurar advanced startup bios uefi" },
    { L"Área de Transferência", L"Clipboard settings", L"ms-settings:clipboard", L"", L"clipboard history historico copiar" },
    { L"Área de Trabalho Remota", L"Remote Desktop settings", L"ms-settings:remotedesktop", L"", L"rdp remote remoto" },
    { L"Dispositivos Bluetooth", L"Bluetooth devices", L"ms-settings:bluetooth", L"", L"pair parear add device adicionar dispositivo" },
    { L"Dispositivos conectados", L"Connected devices", L"ms-settings:connecteddevices", L"", L"devices dispositivos" },
    { L"Configurações de Impressoras", L"Printers and scanners", L"ms-settings:printers", L"", L"printer scanner impressora" },
    { L"Configurações do Mouse", L"Mouse settings", L"ms-settings:mousetouchpad", L"", L"mouse speed velocidade scroll" },
    { L"Configurações do Touchpad", L"Touchpad settings", L"ms-settings:devices-touchpad", L"", L"touchpad gestures gestos" },
    { L"Digitação", L"Typing settings", L"ms-settings:typing", L"", L"keyboard teclado autocorrect" },
    { L"Reprodução Automática", L"AutoPlay settings", L"ms-settings:autoplay", L"", L"autoplay usb" },
    { L"Status da Rede", L"Network status", L"ms-settings:network-status", L"", L"internet rede network" },
    { L"Configurações de Wi-Fi", L"Wi-Fi settings", L"ms-settings:network-wifi", L"", L"wifi wireless rede sem fio" },
    { L"Ethernet", L"Ethernet settings", L"ms-settings:network-ethernet", L"", L"cabo lan ip dns" },
    { L"VPN", L"VPN settings", L"ms-settings:network-vpn", L"", L"vpn" },
    { L"Proxy", L"Proxy settings", L"ms-settings:network-proxy", L"", L"proxy" },
    { L"Hotspot Móvel", L"Mobile hotspot", L"ms-settings:network-mobilehotspot", L"", L"hotspot roteador compartilhar internet" },
    { L"Modo Avião", L"Airplane mode", L"ms-settings:network-airplanemode", L"", L"airplane aviao" },
    { L"Personalização", L"Personalization", L"ms-settings:personalization", L"", L"personalize personalizar theme" },
    { L"Plano de Fundo do Windows", L"Windows background", L"ms-settings:personalization-background", L"", L"wallpaper papel de parede" },
    { L"Cores do Windows", L"Windows colors", L"ms-settings:colors", L"", L"dark mode modo escuro accent transparency transparencia" },
    { L"Temas do Windows", L"Windows themes", L"ms-settings:themes", L"", L"themes temas desktop icons" },
    { L"Fontes", L"Fonts", L"ms-settings:fonts", L"", L"fonts fontes" },
    { L"Aplicativos Padrão", L"Default apps", L"ms-settings:defaultapps", L"", L"default browser navegador padrao file association" },
    { L"Aplicativos de Inicialização", L"Startup apps", L"ms-settings:startupapps", L"", L"startup inicializacao autostart iniciar com o windows" },
    { L"Recursos Opcionais", L"Optional features", L"ms-settings:optionalfeatures", L"", L"optional features recursos" },
    { L"Suas Informações", L"Your info", L"ms-settings:yourinfo", L"", L"account conta foto" },
    { L"Opções de Entrada", L"Sign-in options", L"ms-settings:signinoptions", L"", L"pin password senha hello login" },
    { L"Outros Usuários", L"Other users", L"ms-settings:otherusers", L"", L"accounts contas family usuario" },
    { L"Data e Hora", L"Date and time settings", L"ms-settings:dateandtime", L"", L"clock time zone fuso horario relogio" },
    { L"Idioma e Região", L"Language and region", L"ms-settings:regionlanguage", L"", L"language idioma keyboard layout teclado" },
    { L"Modo de Jogo do Windows", L"Windows Game Mode", L"ms-settings:gaming-gamemode", L"", L"game mode jogo" },
    { L"Barra de Jogo", L"Game Bar", L"ms-settings:gaming-gamebar", L"", L"xbox game bar" },
    { L"Tamanho do Texto", L"Text size", L"ms-settings:easeofaccess-display", L"", L"text size acessibilidade fonte" },
    { L"Efeitos Visuais", L"Visual effects", L"ms-settings:easeofaccess-visualeffects", L"", L"animations animacoes transparency transparencia" },
    { L"Privacidade do Windows", L"Windows privacy", L"ms-settings:privacy", L"", L"privacy permissions permissoes" },
    { L"Permissão da Câmera", L"Camera privacy", L"ms-settings:privacy-webcam", L"", L"camera webcam permission" },
    { L"Permissão do Microfone", L"Microphone privacy", L"ms-settings:privacy-microphone", L"", L"microphone microfone permission" },
    { L"Permissão de Localização", L"Location privacy", L"ms-settings:privacy-location", L"", L"location localizacao gps" },
    { L"Criptografia do Dispositivo", L"Device encryption", L"ms-settings:deviceencryption", L"", L"bitlocker encryption criptografia" },
};
const wchar_t WIN_PREFIXO[] = L"win:";  // Result::target of the Windows settings
struct WinItem { std::wstring pt, en, target, busca; };
std::vector<WinItem> g_winItems;                // protected by g_mu
std::map<std::wstring, std::wstring> g_winIcone;  // target -> where the icon comes from; protected by g_mu
// target -> PIDL bytes of the Control Panel tasks (their parse name does not become an item again); g_mu
std::map<std::wstring, std::vector<BYTE>> g_winId;

HWND g_wnd, g_back;
bool g_glass, g_open, g_visible;  // open: accepts keyboard; visible: on screen (includes the closing animation)
// animation (at the monitor's refresh rate): panel height, highlight and scroll slide toward the target; opening and
// closing fade with a slight scale change, like on the Mac
float g_h = FIELD_H, g_selTop = -1, g_selBot = -1, g_scrollNow = 0;
bool g_keyNav;          // macOS 27: the chosen app only appears highlighted after the arrows (the grid opens without highlight)
double g_panelInAt = -1e9;  // macOS 27: when the bottom panel appeared (enters fading, without growing)
double g_openAt, g_closeAt, g_lastFrame;  // ms of anim::Now (high-precision clock)
ui::GpuSurface g_s;
IDWriteTextFormat *g_tfField, *g_tfRow, *g_tfHead, *g_tfTitle, *g_tfSub, *g_tfCell, *g_tfChip;
std::wstring g_query;
bool g_selAll;                   // Ctrl+A: the next character replaces everything
bool g_caretOn = true;
DWORD g_closedAt;
HWND g_prevFg;      // the app that was in front when opening (returns to it when closing with Esc/shortcut, like on the Mac)
int g_regrabs;      // how many times it has already grabbed focus back since opening

std::mutex g_mu;                 // protects g_apps (loaded on a thread)
std::vector<LApp> g_apps;
std::vector<Result> g_res;       // shown results
std::vector<Row> g_rows;
int g_sel = -1;                  // index in g_rows
float g_scroll = 0;
std::atomic<int> g_gen{ 0 };     // file search generation (old responses are ignored)

// icons: key (app:parsing / file:path / pagina) → pixels; GPU bitmaps created while drawing
// small: low-resolution icon (only 16/32/48 px in the program): goes in a gray square, as macOS 26 does
// with non-standard icons; failed: the app has no icon (square with the initial)
struct Icon { UINT w = 0, h = 0; std::vector<BYTE> px; ID2D1Bitmap* bmp = nullptr; bool loading = false, lowres = false, failed = false; };
std::map<std::wstring, Icon> g_icons;
std::mutex g_iconMu;

std::wstring Lower(std::wstring s) { for (auto& c : s) c = towlower(c); return s; }

// without accents, so "configuracoes" finds "Configurações"
std::wstring Fold(const std::wstring& s) {
    std::wstring o = Lower(s);
    static const std::wstring from = L"áàâãäéèêëíìîïóòôõöúùûüçñ", to = L"aaaaaeeeeiiiiooooouuuucn";
    for (auto& c : o) { size_t i = from.find(c); if (i != std::wstring::npos) c = to[i]; }
    return o;
}

// 0 = no match. Start of the name > start of a word > initials > any part.
int Score(const std::wstring& name, const std::wstring& q) {
    std::wstring n = Fold(name);
    if (q.empty()) return 0;
    if (n == q) return 120;
    if (n.rfind(q, 0) == 0) return 100;
    for (size_t i = 1; i < n.size(); i++)
        if ((n[i - 1] == L' ' || n[i - 1] == L'-' || n[i - 1] == L'.') && n.compare(i, q.size(), q) == 0) return 80;
    std::wstring ini;
    bool start = true;
    for (wchar_t c : n) { if (start && iswalnum(c)) ini += c; start = c == L' ' || c == L'-'; }
    if (q.size() >= 2 && ini.rfind(q, 0) == 0) return 70;
    if (n.find(q) != std::wstring::npos) return 50;
    return 0;
}

bool EhWin(const std::wstring& target) { return target.rfind(WIN_PREFIXO, 0) == 0; }
const wchar_t* NomeWin() { return TrPick(L"Configurações do Windows", L"Windows Settings"); }

// All typed words start some word of the setting (name in both languages + aliases), in any order:
// "remove programs" and "manager device" find it. "or", "de" and the like do not count.
bool PalavrasCasam(const std::wstring& busca, const std::wstring& q) {
    if (q.size() < 3) return false;
    bool alguma = false;
    for (size_t a = 0; a < q.size();) {
        size_t b = q.find(L' ', a);
        if (b == std::wstring::npos) b = q.size();
        std::wstring p = q.substr(a, b - a);
        a = b + 1;
        if (p.empty()) continue;
        bool vazia = false;
        for (auto v : { L"or", L"and", L"the", L"to", L"of", L"de", L"do", L"da", L"ou", L"e", L"&" }) vazia |= p == v;
        if (vazia) continue;
        alguma = true;
        size_t k = busca.find(p);
        while (k != std::wstring::npos && k > 0 && iswalnum(busca[k - 1])) k = busca.find(p, k + 1);
        if (k == std::wstring::npos) return false;
    }
    return alguma;
}

bool Skip(const std::wstring& n) {  // shortcuts that are not apps (uninstallers, manuals, websites)
    std::wstring l = Lower(n);
    for (auto w : { L"uninstall", L"desinstalar", L"remover ", L"readme", L"leia-me", L"read me", L"website", L"manual",
                    L"documentation", L"documentação", L"release notes", L"license", L"licença" })
        if (l.find(w) != std::wstring::npos) return true;
    return false;
}

// ---- What the user uses most (like the Mac Spotlight, which learns)
// 1) How many times each app was opened, counted by Windows itself (UserAssist: names in ROT13, count
//    in byte 4 of each value). Serves as a starting point on the first day.
// 2) What was opened via Spotlight and with which typed text ("chr" → Chrome): stored in
//    %APPDATA%\Shell\spotlight-uso.txt (one line per app: target, opens, last use, typed texts).
struct Learned { int opens = 0; long long last = 0; std::vector<std::wstring> queries; };
std::map<std::wstring, Learned> g_learn;   // target (parsing) → use
std::mutex g_learnMu;

std::wstring LearnFile() {
    PWSTR p = nullptr; std::wstring f;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &p))) { f = std::wstring(p) + L"\\Shell\\spotlight-uso.txt"; CoTaskMemFree(p); }
    return f;
}
// Runs every time the app list is rebuilt: REPLACES what is in memory. Before, it added the texts from the
// file to the ones already loaded; on each reload the list doubled and the next SaveLearned wrote the doubled
// list (spotlight-uso.txt reached 442 MB and the Shell 30 GB of memory). Now each app stores at most 8
// different texts, and a file bloated by that error is fixed right here (read in chunks, field by field:
// its lines exceed millions of characters) and rewritten.
constexpr size_t MAX_QUERIES = 8;
void SaveLearned();
void LoadLearned() {
    std::wstring file = LearnFile();
    FILE* f = nullptr;
    if (_wfopen_s(&f, file.c_str(), L"r, ccs=UTF-8") || !f) return;
    std::map<std::wstring, Learned> got;
    bool repaired = false;
    std::vector<std::wstring> fields;
    std::wstring cur;
    bool curTooLong = false;
    auto endField = [&] {
        if (curTooLong) { cur.clear(); repaired = true; }  // absurd text: not something someone typed
        fields.push_back(std::move(cur));
        cur.clear(); curTooLong = false;
        if (fields.size() > 3) {  // typed texts: no repeats, up to 8
            auto& q = fields.back();
            bool drop = q.empty() || fields.size() > 3 + MAX_QUERIES || std::find(fields.begin() + 3, fields.end() - 1, q) != fields.end() - 1;
            if (drop) { if (!q.empty()) repaired = true; fields.pop_back(); }
        }
    };
    auto endLine = [&] {
        endField();
        if (fields.size() >= 3 && !fields[0].empty()) {
            Learned& L = got[fields[0]];
            L.opens = _wtoi(fields[1].c_str()); L.last = _wtoi64(fields[2].c_str());
            L.queries.assign(fields.begin() + 3, fields.end());
        }
        fields.clear();
    };
    static wchar_t buf[64 * 1024];
    bool any = false;
    while (fgetws(buf, (int)std::size(buf), f)) {
        for (const wchar_t* p = buf; *p; p++) {
            wchar_t c = *p;
            if (c == 0xFEFF) continue;
            any = true;
            if (c == L'\n') { endLine(); any = false; }
            else if (c == L'\r') {}
            else if (c == L'\t') endField();
            else if (cur.size() < 256) cur += c;
            else curTooLong = true;
        }
    }
    if (any) endLine();
    fclose(f);
    {
        std::lock_guard<std::mutex> l(g_learnMu);
        g_learn = std::move(got);
    }
    if (repaired) {
        SaveLearned();
        Log(L"spotlight: spotlight-uso.txt consertado (textos repetidos de versões antigas)");
    }
}
void SaveLearned() {
    // The lock comes BEFORE opening: the file was opened (and truncated) outside it, and two consecutive writes (each Learn
    // runs on a thread) overwrote each other on the same file; hence the absurd lines that LoadLearned
    // fixes. Writes to a .tmp and swaps, so a reader never sees the file half-written.
    static std::mutex gravando;
    std::lock_guard<std::mutex> g(gravando);
    std::wstring file = LearnFile(), tmp = file + L".tmp";
    FILE* f = nullptr;
    if (_wfopen_s(&f, tmp.c_str(), L"w, ccs=UTF-8") || !f) return;
    {
        std::lock_guard<std::mutex> l(g_learnMu);
        for (auto& [t, L] : g_learn) {
            fwprintf(f, L"%ls\t%d\t%lld", t.c_str(), L.opens, L.last);
            for (size_t i = 0; i < L.queries.size() && i < MAX_QUERIES; i++) fwprintf(f, L"\t%ls", L.queries[i].c_str());
            fputwc(L'\n', f);
        }
    }
    fclose(f);
    if (!MoveFileExW(tmp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING)) DeleteFileW(tmp.c_str());
}
// opened `target` after typing `q` (already lowercase without accents)
void Learn(const std::wstring& target, const std::wstring& q) {
    {
        std::lock_guard<std::mutex> l(g_learnMu);
        Learned& L = g_learn[target];
        L.opens++;
        L.last = (long long)time(nullptr);
        if (!q.empty()) {
            L.queries.erase(std::remove(L.queries.begin(), L.queries.end(), q), L.queries.end());
            L.queries.insert(L.queries.begin(), q);
            if (L.queries.size() > 8) L.queries.resize(8);
        }
        // the same text does not stay "taught" to two apps: the last chosen one wins
        for (auto& [t, o] : g_learn) if (t != target) o.queries.erase(std::remove(o.queries.begin(), o.queries.end(), q), o.queries.end());
    }
    SaveLearned();
}
// bonus for matching the text: general use (up to +30) and text already used to open this app (+60)
int LearnedBonus(const LApp& a, const std::wstring& q) {
    int bonus = std::min(30, (int)std::lround(7 * std::log2(1.0 + a.use)));
    std::lock_guard<std::mutex> l(g_learnMu);
    auto it = g_learn.find(a.parsing);
    if (it != g_learn.end()) {
        for (auto& lq : it->second.queries)
            if (lq.rfind(q, 0) == 0 || (q.size() >= lq.size() && q.rfind(lq, 0) == 0)) { bonus += 60; break; }
        long long age = (long long)time(nullptr) - it->second.last;
        if (age < 3 * 86400) bonus += 8;  // used in the last few days
    }
    return bonus;
}

// Dock apps: pinned (+20), open now (+12), used in the last 24 h (+6). It is the strongest signal of
// "what I use" (Windows UserAssist only counts what is opened via Start and the taskbar)
int DockBonus(const LApp& a) {
    std::wstring p = Lower(a.parsing), file;
    size_t slash = p.find_last_of(L"\\/");
    if (slash != std::wstring::npos) file = p.substr(slash + 1);
    for (auto& d : apps::list) {
        std::wstring id = Lower(d.id), exe = Lower(d.exe), launch = Lower(d.launch);
        bool same = id == L"aumid:" + p || id == p || launch == L"shell:appsfolder\\" + p ||
                    (!file.empty() && file.size() > 4 && (exe.size() >= file.size() && exe.compare(exe.size() - file.size(), file.size(), file) == 0)) ||
                    !_wcsicmp(d.name.c_str(), a.name.c_str());
        if (!same) continue;
        int b = 0;
        if (d.pinned) b += 20;
        if (!d.wins.empty()) b += 12;
        if (d.lastActive && GetTickCount() - d.lastActive < 24u * 3600 * 1000) b += 6;
        return b;
    }
    return 0;
}

// UserAssist: open count of each program/shortcut/store app, maintained by Windows
std::map<std::wstring, int> UserAssistCounts() {
    std::map<std::wstring, int> out;
    const wchar_t* guids[] = { L"{CEBFF5CD-ACE2-4F4F-9178-9926F41749EA}", L"{F4E57C4B-2036-45F0-A9AB-443BCFE33D9F}" };
    for (auto g : guids) {
        HKEY k = nullptr;
        std::wstring path = std::wstring(L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\UserAssist\\") + g + L"\\Count";
        if (RegOpenKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, KEY_READ, &k) != ERROR_SUCCESS) continue;
        for (DWORD i = 0;; i++) {
            wchar_t name[1024]; DWORD nl = 1024, type = 0; BYTE data[128]; DWORD dl = sizeof(data);
            LONG r = RegEnumValueW(k, i, name, &nl, nullptr, &type, data, &dl);
            if (r == ERROR_NO_MORE_ITEMS) break;
            if (r != ERROR_SUCCESS || dl < 8) continue;
            std::wstring n(name, nl);
            for (auto& c : n) {  // ROT13
                if (c >= L'a' && c <= L'z') c = L'a' + (c - L'a' + 13) % 26;
                else if (c >= L'A' && c <= L'Z') c = L'A' + (c - L'A' + 13) % 26;
            }
            int count = *(int*)(data + 4);
            if (count <= 0 || count > 100000) continue;
            std::wstring key = Lower(n);
            out[key] += count;
            size_t slash = key.find_last_of(L"\\/");  // also by the file name (chrome.exe, firefox.exe…)
            if (slash != std::wstring::npos) out[key.substr(slash + 1)] += count;
        }
        RegCloseKey(k);
    }
    return out;
}

std::atomic<bool> g_appsScanning, g_appsAgain;
std::atomic<ULONGLONG> g_appsAt;  // GetTickCount64 of the last apps read

// On the LoadApps thread (STA), once: listing the Control Panel takes ~1 s.
void LoadWinItems() {
    static bool feito;
    if (feito) return;
    feito = true;
    std::vector<WinItem> v;
    std::map<std::wstring, std::wstring> icones;
    std::map<std::wstring, std::vector<BYTE>> ids;
    std::set<std::wstring> nomes;
    const std::wstring cfg = L"shell:AppsFolder\\windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel";
    wchar_t sys[MAX_PATH] = {}, win[MAX_PATH] = {};
    GetSystemDirectoryW(sys, MAX_PATH);
    GetWindowsDirectoryW(win, MAX_PATH);
    auto acha = [&](const std::wstring& f) -> std::wstring {
        for (auto d : { sys, win }) {
            std::wstring p = std::wstring(d) + L"\\" + f;
            if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) return p;
        }
        return L"";
    };
    for (auto& t : WIN_TOOLS) {
        std::wstring abre = t.abre, icone;
        if (abre.find(L':') == std::wstring::npos) {  // a Windows file
            size_t corte = abre.find(L'|');
            std::wstring arq = acha(abre.substr(0, corte));
            if (arq.empty()) continue;  // does not exist in this edition (gpedit on Home)
            abre = arq + (corte == std::wstring::npos ? L"" : abre.substr(corte));
            icone = t.icone[0] ? acha(t.icone) : arq;
        }
        if (icone.empty()) icone = cfg;
        WinItem w{ t.pt, t.en, WIN_PREFIXO + abre, Fold(std::wstring(t.pt) + L" " + t.en + L" " + t.palavras) };
        nomes.insert(Fold(w.pt)); nomes.insert(Fold(w.en));
        icones[w.target] = icone;
        v.push_back(std::move(w));
    }
    const size_t fixos = v.size();
    IShellItem* pasta = nullptr;
    if (SUCCEEDED(SHCreateItemFromParsingName(L"shell:::{ED7BA470-8E54-465E-825C-99712043E01C}", nullptr, IID_PPV_ARGS(&pasta)))) {
        IEnumShellItems* en = nullptr;
        if (SUCCEEDED(pasta->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(&en)))) {
            IShellItem* it = nullptr;
            while (en->Next(1, &it, nullptr) == S_OK) {
                PWSTR nome = nullptr, parse = nullptr;
                PIDLIST_ABSOLUTE id = nullptr;
                if (SUCCEEDED(SHGetIDListFromObject(it, &id)) && id && SUCCEEDED(it->GetDisplayName(SIGDN_NORMALDISPLAY, &nome)) && SUCCEEDED(it->GetDisplayName(SIGDN_DESKTOPABSOLUTEPARSING, &parse)) &&
                    nome && parse && nomes.insert(Fold(nome)).second) {
                    WinItem w{ nome, nome, std::wstring(WIN_PREFIXO) + parse, Fold(nome) };
                    ids[w.target].assign((const BYTE*)id, (const BYTE*)id + ILGetSize(id));
                    v.push_back(std::move(w));
                }
                CoTaskMemFree(nome); CoTaskMemFree(parse); CoTaskMemFree(id);
                it->Release();
            }
            en->Release();
        }
        pasta->Release();
    }
    const size_t total = v.size();
    { std::lock_guard<std::mutex> l(g_mu); g_winItems = std::move(v); g_winIcone = std::move(icones); g_winId = std::move(ids); }
    Log(L"spotlight: %zu ajustes do Windows (%zu fixos, %zu do Painel de Controle)", total, fixos, total - fixos);
}

// Opens on a thread: with the disk busy, ShellExecute held the UI for seconds.
void AbreWin(const std::wstring& target) {
    AllowSetForegroundWindow(ASFW_ANY);
    std::vector<BYTE> bytes;
    { std::lock_guard<std::mutex> l(g_mu); if (auto it = g_winId.find(target); it != g_winId.end()) bytes = it->second; }
    std::thread([t = target.substr(wcslen(WIN_PREFIXO)), bytes = std::move(bytes)] {
        HRESULT ci = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        SHELLEXECUTEINFOW se{ sizeof(se) };
        se.fMask = SEE_MASK_NOASYNC;
        se.nShow = SW_SHOWNORMAL;
        size_t corte = t.find(L'|');
        std::wstring arq = t.substr(0, corte), args = corte == std::wstring::npos ? L"" : t.substr(corte + 1);
        if (!bytes.empty()) {  // Control Panel task: via the stored item
            se.fMask |= SEE_MASK_IDLIST; se.lpIDList = (void*)bytes.data();
        } else {
            se.lpFile = arq.c_str();
            if (!args.empty()) se.lpParameters = args.c_str();
        }
        if (!ShellExecuteExW(&se)) Log(L"spotlight: ajuste do Windows não abriu (%lu): %ls", GetLastError(), t.c_str());
        if (SUCCEEDED(ci)) CoUninitialize();
    }).detach();
}

void LoadApps() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    std::vector<LApp> found;
    IShellItem* folder = nullptr;
    if (SUCCEEDED(SHCreateItemFromParsingName(L"shell:AppsFolder", nullptr, IID_PPV_ARGS(&folder)))) {
        IEnumShellItems* en = nullptr;
        if (SUCCEEDED(folder->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(&en)))) {
            IShellItem* it = nullptr;
            while (en->Next(1, &it, nullptr) == S_OK) {
                PWSTR name = nullptr, parse = nullptr;
                // Start Menu shortcut for a program that no longer exists (the "Notas" and "Monitor de Atividade" from
                // before WacOS pointed to bin\SequoiaNotes.exe: the app appeared twice, one of them broken)
                if (SUCCEEDED(it->GetDisplayName(SIGDN_NORMALDISPLAY, &name)) && SUCCEEDED(it->GetDisplayName(SIGDN_PARENTRELATIVEPARSING, &parse)) && !Skip(name) &&
                    !(parse[0] && parse[1] == L':' && parse[2] == L'\\' && GetFileAttributesW(parse) == INVALID_FILE_ATTRIBUTES))
                    found.push_back({ name, parse, Fold(name) });
                if (name) CoTaskMemFree(name);
                if (parse) CoTaskMemFree(parse);
                it->Release();
            }
            en->Release();
        }
        folder->Release();
    }
    std::sort(found.begin(), found.end(), [](const LApp& a, const LApp& b) { return a.lower < b.lower; });
    found.erase(std::unique(found.begin(), found.end(), [](const LApp& a, const LApp& b) { return a.lower == b.lower; }), found.end());
    // Our apps always enter, via the .exe (before, only if they had a Start Menu shortcut: on a new
    // PC the Ajustes app did not appear when typing "ajustes"/"settings"). With aliases in Portuguese and English.
    struct Own { const wchar_t* exe; const wchar_t* name; const wchar_t* words; };
    static const Own own[] = {
        { EXE_SETTINGS, L"Ajustes do Sistema", L"ajustes settings system settings configuracoes preferencias opcoes painel de controle" },
        { EXE_FINDER, L"Finder", L"arquivos explorador explorer pastas files gerenciador de arquivos" },
        { EXE_MONITOR, L"Monitor de Atividade", L"activity monitor gerenciador de tarefas task manager processos" },
        { EXE_TERMINAL, L"Terminal", L"prompt cmd powershell console linha de comando" },
        { EXE_NOTES, L"Notas", L"notes anotacoes bloco" },
        { EXE_CALCULATOR, L"Calculadora", L"calculator calc" },
        { EXE_SCREENSHOT, L"Captura de Tela", L"screenshot print captura recorte snipping" },
        { EXE_PREVIEW, L"Pré-Visualização", L"preview visualizador fotos imagens pdf leitor" },
        { EXE_REMINDERS, L"Lembretes", L"reminders tarefas todo afazeres lista" },
        { EXE_CALENDAR, L"Calendário", L"calendar agenda eventos compromissos" },
        { EXE_TEXTEDIT, L"TextEdit", L"editor de texto bloco de notas notepad wordpad rtf documento" },
        { EXE_CLOCK, L"Relógio", L"clock alarme alarm cronometro stopwatch timer temporizador relogio mundial" },
        { EXE_WEATHER, L"Clima", L"weather tempo previsao temperatura chuva" },
        { EXE_CONTACTS, L"Contatos", L"contacts agenda telefones pessoas vcard" },
        { EXE_PHOTOS, L"Fotos", L"photos imagens galeria fotografias" },
        { EXE_QUICKTIME, L"QuickTime Player", L"quicktime video filme player assistir mp4 mov" },
        { EXE_MUSIC, L"Música", L"music musicas player mp3 album artista tocar" },
        { EXE_TIMEMACHINE, L"Time Machine", L"backup historico de arquivos copia de seguranca restaurar" },
    };
    for (auto& o : own) {
        std::wstring exe = shell::dir + L"\\" + o.exe;
        if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        std::wstring le = Lower(exe);
        // the same .exe via the Start Menu shortcut (the installer's "WacOS") does not appear twice
        found.erase(std::remove_if(found.begin(), found.end(), [&](const LApp& a) { return Lower(a.parsing) == le; }), found.end());
        std::wstring nm = Tr(o.name);  // app name in the chosen language; the other stays in the aliases
        LApp a{ nm, exe, Fold(nm) };
        a.words = Fold(std::wstring(o.words) + L" " + o.name);
        found.push_back(a);
    }
    {   // the Shell itself via the Start Menu shortcut is not an app to open from Spotlight
        std::wstring self = Lower(shell::dir + L"\\" EXE_SHELL);
        found.erase(std::remove_if(found.begin(), found.end(), [&](const LApp& a) { return Lower(a.parsing) == self || a.name == L"WacOS"; }), found.end());
    }
    LoadLearned();
    auto ua = UserAssistCounts();
    for (auto& a : found) {
        std::wstring k = Lower(a.parsing);
        int use = 0;
        if (auto it = ua.find(k); it != ua.end()) use = it->second;                // same AUMID or path
        size_t slash = k.find_last_of(L"\\/");
        if (!use && slash != std::wstring::npos) if (auto it = ua.find(k.substr(slash + 1)); it != ua.end()) use = it->second;  // same .exe
        if (!use) if (auto it = ua.find(Lower(a.name) + L".lnk"); it != ua.end()) use = it->second;  // via the Start Menu shortcut
        {
            std::lock_guard<std::mutex> l(g_learnMu);
            if (auto it = g_learn.find(a.parsing); it != g_learn.end()) use += it->second.opens * 3;  // what is opened via Spotlight counts more
        }
        a.use = use;
    }
    { std::lock_guard<std::mutex> l(g_mu); g_apps = std::move(found); }
    g_appsAt = GetTickCount64();
    if (g_wnd) PostMessageW(g_wnd, WM_SP_APPS, 0, 0);  // the apps appear right away; the Windows settings take ~1 s more
    LoadWinItems();
    CoUninitialize();
    if (g_wnd) PostMessageW(g_wnd, WM_SP_APPS, 0, 0);
}

// Reads the apps again on a background thread; requests during a read trigger one more at the end.
void ScanApps() {
    g_appsAgain = true;
    bool idle = false;
    if (!g_appsScanning.compare_exchange_strong(idle, true)) return;
    std::thread([] {
        while (g_appsAgain.exchange(false)) LoadApps();
        g_appsScanning = false;
    }).detach();
}

// ---- calculator: + - × ÷ ^ %, parentheses, comma or decimal point
struct Calc {
    const wchar_t* p; bool ok = true;
    void Ws() { while (*p == L' ') p++; }
    double Num() {
        Ws();
        if (*p == L'(') { p++; double v = Expr(); Ws(); if (*p == L')') p++; else ok = false; return v; }
        if (*p == L'-') { p++; return -Num(); }
        if (*p == L'+') { p++; return Num(); }
        std::wstring s;
        while (iswdigit(*p) || *p == L'.' || *p == L',') { s += *p == L',' ? L'.' : *p; p++; }
        if (s.empty()) { ok = false; return 0; }
        double v = _wtof(s.c_str());
        Ws();
        if (*p == L'%') { p++; v /= 100; }
        return v;
    }
    double Pow() { double b = Num(); Ws(); if (*p == L'^') { p++; return std::pow(b, Pow()); } return b; }
    double Term() {
        double v = Pow();
        for (;;) {
            Ws();
            if (*p == L'*' || *p == L'x' || *p == L'×') { p++; v *= Pow(); }
            else if (*p == L'/' || *p == L'÷') { p++; double d = Pow(); if (d == 0) ok = false; else v /= d; }
            else return v;
        }
    }
    double Expr() {
        double v = Term();
        for (;;) {
            Ws();
            if (*p == L'+') { p++; v += Term(); }
            else if (*p == L'-') { p++; v -= Term(); }
            else return v;
        }
    }
};

bool Calculate(const std::wstring& q, std::wstring& out) {
    bool op = false, digit = false;
    for (wchar_t c : q) {
        if (iswdigit(c)) digit = true;
        else if (wcschr(L"+-*/x×÷^%()", c)) op = true;
        else if (c != L' ' && c != L'.' && c != L',') return false;
    }
    if (!digit || !op) return false;
    Calc c{ q.c_str() };
    double v = c.Expr();
    c.Ws();
    if (!c.ok || *c.p || !std::isfinite(v)) return false;
    wchar_t b[64];
    swprintf_s(b, L"%.10g", v);
    out = b;
    for (auto& ch : out) if (ch == L'.') ch = L',';  // decimal comma, as in Brazil
    return true;
}

// ---- files: Windows Search index (thread)
Kind KindOf(const std::wstring& path, bool dir) {
    if (dir) return K_FOLDER;
    std::wstring e = Lower(path.substr(path.find_last_of(L'.') + 1));
    for (auto x : { L"pdf", L"doc", L"docx", L"txt", L"rtf", L"odt", L"xls", L"xlsx", L"csv", L"ppt", L"pptx", L"md", L"pages", L"key", L"numbers" })
        if (e == x) return K_DOC;
    for (auto x : { L"png", L"jpg", L"jpeg", L"gif", L"bmp", L"webp", L"heic", L"tif", L"tiff", L"svg", L"psd" }) if (e == x) return K_IMAGE;
    for (auto x : { L"mp3", L"wav", L"flac", L"aac", L"m4a", L"ogg", L"mp4", L"mov", L"mkv", L"avi", L"webm", L"als", L"flp", L"cpr" })
        if (e == x) return K_MEDIA;
    return K_OTHER;
}

std::wstring LikeEscape(const std::wstring& q) {
    std::wstring o;
    for (wchar_t c : q) {
        if (c == L'\'') o += L"''";
        else if (c == L'%' || c == L'_' || c == L'[') { o += L'['; o += c; o += L']'; }
        else o += c;
    }
    return o;
}

void SearchFiles(int gen, std::wstring q) {
    auto* out = new std::vector<Result>;
    if (indice::Ready()) {  // our own index (indice.cpp): all in memory, milliseconds
        std::vector<indice::Hit> hits;
        indice::Search(Fold(q), 60, [gen] { return gen != g_gen; }, hits);
        for (auto& h : hits) {
            if (h.name.size() > 4 && !_wcsicmp(h.name.c_str() + h.name.size() - 4, L".lnk")) continue;  // shortcuts: the apps already appear
            out->push_back({ KindOf(h.path, h.dir), h.name, h.path, h.path.substr(0, h.path.find_last_of(L'\\')), h.score });
        }
        if (gen != g_gen || !PostMessageW(g_wnd, WM_SP_FILES, gen, (LPARAM)out)) delete out;
        return;
    }
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);  // index still being built: the Windows Search one
    try {
        _ConnectionPtr con;
        if (SUCCEEDED(con.CreateInstance(__uuidof(Connection)))) {
            con->Open(L"Provider=Search.CollatorDSO;Extended Properties='Application=Windows';", L"", L"", adConnectUnspecified);
            // by name only (like the Spotlight list); most recently used first
            std::wstring sql = L"SELECT TOP 60 System.ItemUrl, System.ItemNameDisplay FROM SystemIndex WHERE System.FileName LIKE '%" + LikeEscape(q) +
                               L"%' AND System.FileExtension <> '.lnk' ORDER BY System.DateModified DESC";
            _RecordsetPtr rs;
            rs.CreateInstance(__uuidof(Recordset));
            rs->Open(sql.c_str(), _variant_t((IDispatch*)con, true), adOpenForwardOnly, adLockReadOnly, adCmdText);
            std::wstring fq = Fold(q);
            while (!rs->AdoEOF && gen == g_gen) {
                _variant_t v = rs->Fields->GetItem(0L)->Value;
                if (v.vt == VT_BSTR) {
                    std::wstring url = v.bstrVal;
                    if (url.rfind(L"file:", 0) == 0) {
                        std::wstring p = url.substr(5);
                        for (auto& c : p) if (c == L'/') c = L'\\';
                        std::wstring low = Lower(p);
                        if (low.find(L"\\appdata\\") == std::wstring::npos && low.find(L"\\$recycle.bin") == std::wstring::npos) {
                            DWORD at = GetFileAttributesW(p.c_str());
                            if (at != INVALID_FILE_ATTRIBUTES) {
                                Result r;
                                r.name = p.substr(p.find_last_of(L'\\') + 1);
                                r.kind = KindOf(p, (at & FILE_ATTRIBUTE_DIRECTORY) != 0);
                                r.target = p;
                                r.detail = p.substr(0, p.find_last_of(L'\\'));
                                r.score = Score(r.name, fq);
                                out->push_back(r);
                            }
                        }
                    }
                }
                rs->MoveNext();
            }
            rs->Close();
            con->Close();
        }
    } catch (_com_error&) {}
    CoUninitialize();
    std::stable_sort(out->begin(), out->end(), [](const Result& a, const Result& b) { return a.score > b.score; });
    if (gen != g_gen || !PostMessageW(g_wnd, WM_SP_FILES, gen, (LPARAM)out)) delete out;
}

// ---- icons (thread per request; a few at a time)
std::wstring IconKey(const Result& r) {
    switch (r.kind) {
    case K_APP: return L"app:" + ui::IconStyleKey() + L":" + r.target;  // style/accent color in the key
    case K_SETTING: return EhWin(r.target) ? r.target : L"ajustes";  // the Windows ones each have their own icon
    case K_CALC: return L"calc";
    case K_WEB: return L"web";
    case K_AI: return L"siri";
    default: return L"file:" + r.target;
    }
}

// The Windows frame around an enlarged small icon: the border (2 px) is almost entirely opaque and, just
// inside it, a near-fully-transparent band. A real full (square) icon has an opaque core;
// a round one has an almost entirely transparent border.
bool Framed(UINT s, const std::vector<BYTE>& px) {
    if (s < 40) return false;
    auto a = [&](UINT x, UINT y) { return px[((size_t)y * s + x) * 4 + 3]; };
    int edge = 0, in = 0, n = 0;
    UINT k = s / 8;  // inner band, at 1/8 of the border
    for (UINT i = 2; i + 2 < s; i++) {
        n++;
        edge += (a(i, 0) > 24 || a(i, 1) > 24) + (a(i, s - 1) > 24 || a(i, s - 2) > 24) + (a(0, i) > 24 || a(1, i) > 24) + (a(s - 1, i) > 24 || a(s - 2, i) > 24);
        if (i > k && i + k < s) in += (a(i, k) < 24) + (a(i, s - 1 - k) < 24) + (a(k, i) < 24) + (a(s - 1 - k, i) < 24);
    }
    return edge > n * 4 * 0.85 && in > (n - 2 * (int)k) * 4 * 0.6;
}

// Icons: one queue and two fixed threads (before, a new thread per icon: while typing, dozens asked
// Windows at the same time and the Spotlight drawing contended with them for the CPU, 40-70 ms frames).
// Most recent first: while typing, earlier results no longer matter.
struct IconJob { Result r; std::wstring key; int px; };
std::deque<IconJob> g_iconQ;
std::condition_variable g_iconCv;
int g_iconWorkers;

void LoadIcon(const Result& copy, const std::wstring& key, int px);

void IconWorker() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);  // drawing comes first
    for (;;) {
        IconJob j;
        {
            std::unique_lock<std::mutex> l(g_iconMu);
            g_iconCv.wait(l, [] { return !g_iconQ.empty(); });
            j = std::move(g_iconQ.back());
            g_iconQ.pop_back();
        }
        LoadIcon(j.r, j.key, j.px);
    }
}

void RequestIcon(const Result& r, int px) {
    std::wstring key = IconKey(r);
    if (key == L"calc" || key == L"web") return;
    {
        std::lock_guard<std::mutex> l(g_iconMu);
        auto& ic = g_icons[key];
        if (ic.loading || !ic.px.empty() || ic.bmp) return;
        ic.loading = true;
        g_iconQ.push_back({ r, key, px });
        while (g_iconQ.size() > 64) {  // requests too old leave the queue (they get requested again if they reappear)
            g_icons[g_iconQ.front().key].loading = false;
            g_iconQ.pop_front();
        }
        while (g_iconWorkers < 2) { g_iconWorkers++; std::thread(IconWorker).detach(); }
    }
    g_iconCv.notify_one();
}

void LoadIcon(const Result& copy, const std::wstring& key, int px) {
    {
        Icon got;
        bool ok = false;
        if (copy.kind == K_APP) {
            std::wstring exe;
            if (copy.target.size() > 4 && !_wcsicmp(copy.target.c_str() + copy.target.size() - 4, L".exe")) exe = copy.target;
            std::wstring png = apps::PackIconByName(copy.name, exe);  // Mac icon when available
            ok = !png.empty() && ui::LoadPng(png, got.w, got.h, got.px);
            if (!ok) {
                // just the icon (without the Windows thumbnail frame, which left the icon tiny inside a
                // box), at the large size; whatever is left around it is cropped
                ok = ui::ShellImage(L"shell:AppsFolder\\" + copy.target, 256, got.w, got.h, got.px, true);
                if (!ok) ok = ui::ShellImage(L"shell:AppsFolder\\" + copy.target, px, got.w, got.h, got.px, false);
                if (!ok && !exe.empty()) ok = ui::ShellImage(exe, 256, got.w, got.h, got.px, true);  // our apps (via the .exe)
                if (ok) {
                    UINT before = got.w;
                    ui::TrimToSquare(got.w, got.h, got.px);
                    // Windows centers the small icon in the large frame without enlarging: what remains is the real size
                    got.lowres = got.w < 96 && got.w < before;
                    // program with only a small icon: at the large size Windows puts a thin frame around it
                    // (opaque outline with an empty core). Then the 48 px icon, without a frame, in the gray square, is used.
                    if (!got.lowres && Framed(got.w, got.px)) {
                        Icon s48;
                        if (ui::ShellImage(L"shell:AppsFolder\\" + copy.target, 48, s48.w, s48.h, s48.px, true)) {
                            ui::TrimToSquare(s48.w, s48.h, s48.px);
                            got = std::move(s48);
                        }
                        got.lowres = true;
                    }
                }
            }
        } else if (copy.kind == K_SETTING && EhWin(copy.target)) {
            std::wstring de;
            std::vector<BYTE> id;
            {
                std::lock_guard<std::mutex> l(g_mu);
                if (auto it = g_winIcone.find(copy.target); it != g_winIcone.end()) de = it->second;
                if (auto it = g_winId.find(copy.target); it != g_winId.end()) id = it->second;
            }
            ok = !id.empty() ? ui::ShellImageId(id, 256, got.w, got.h, got.px)
                             : !de.empty() && ui::ShellImage(de, 256, got.w, got.h, got.px, true);
            if (ok) ui::TrimToSquare(got.w, got.h, got.px);
            else ok = ui::ShellImage(L"shell:AppsFolder\\windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel", 256, got.w, got.h, got.px, true);
        } else if (copy.kind == K_SETTING) {
            std::wstring png = apps::PackIconByName(L"System Settings");
            ok = !png.empty() && ui::LoadPng(png, got.w, got.h, got.px);
            if (!ok) ok = ui::ShellImage(shell::dir + L"\\" EXE_SETTINGS, px, got.w, got.h, got.px, true);
        } else {
            ok = ui::ShellImage(copy.target, px, got.w, got.h, got.px, copy.kind != K_IMAGE);
        }
        {
            std::lock_guard<std::mutex> l(g_iconMu);
            auto& ic = g_icons[key];
            ic.loading = false;
            if (ok) { ic.w = got.w; ic.h = got.h; ic.px = std::move(got.px); ic.lowres = got.lowres; }
            else ic.failed = true;
        }
        if (g_wnd) PostMessageW(g_wnd, WM_SP_ICON, 0, 0);
    }
}

// 0 = normal (or still loading), 1 = small, 2 = no icon
int IconState(const Result& r) {
    std::lock_guard<std::mutex> l(g_iconMu);
    auto it = g_icons.find(IconKey(r));
    if (it == g_icons.end()) return 0;
    return it->second.failed ? 2 : it->second.lowres ? 1 : 0;
}

// at most 3 new icons go up to the GPU per frame (each 256 px one costs ~1 ms); the others on the next
int g_uploads;
double g_uploadFrame;
ID2D1Bitmap* IconFor(ID2D1RenderTarget* rt, const Result& r) {
    std::lock_guard<std::mutex> l(g_iconMu);
    auto it = g_icons.find(IconKey(r));
    if (it == g_icons.end()) return nullptr;
    auto& ic = it->second;
    if (!ic.bmp && !ic.px.empty()) {
        double now = anim::Now();
        if (now - g_uploadFrame > 8) { g_uploadFrame = now; g_uploads = 0; }
        if (g_uploads >= 3) { if (g_wnd) PostMessageW(g_wnd, WM_SP_ICON, 0, 0); return nullptr; }  // requests another frame
        g_uploads++;
        if (r.kind == K_APP) { dock::Cela(ic.w, ic.h, ic.px); std::wstring st = ui::IconStyle(); if (st != L"padrao") ui::StyleIcon(ic.w, ic.h, ic.px, st); }  // issue #45: the gray square too  // Tahoe: Escuro/Transparente/Tingido also here
        ic.bmp = ui::Bitmap(rt, ic.w, ic.h, ic.px); ic.px.clear(); ic.px.shrink_to_fit();
    }
    return ic.bmp;
}

// ---- results and rows
std::vector<Result> g_files;     // last response from the index
std::wstring g_calc;

const wchar_t* Section(Kind k) {
    switch (k) {
    case K_APP: return Tr(L"Aplicativos");
    case K_SETTING: return Tr(L"Ajustes do Sistema");
    case K_DOC: return Tr(L"Documentos");
    case K_FOLDER: return Tr(L"Pastas");
    case K_IMAGE: return Tr(L"Imagens");
    case K_MEDIA: return Tr(L"Músicas e Filmes");
    case K_CALC: return Tr(L"Calculadora");
    case K_WEB: return Tr(L"Web");
    case K_AI: return L"Siri";
    default: return Tr(L"Outros");
    }
}

const wchar_t* KindName(Kind k) {
    switch (k) {
    case K_APP: return Tr(L"Aplicativo");
    case K_SETTING: return Tr(L"Ajustes do Sistema");
    case K_DOC: return Tr(L"Documento");
    case K_FOLDER: return Tr(L"Pasta");
    case K_IMAGE: return Tr(L"Imagem");
    case K_MEDIA: return Tr(L"Mídia");
    case K_CALC: return Tr(L"Calculadora");
    case K_WEB: return Tr(L"Pesquisar na Web");
    case K_AI: return L"Siri";
    default: return Tr(L"Arquivo");
    }
}

// ---- Google suggestions (like the Mac Spotlight web suggestions)
// The typed text goes to suggestqueries.google.com; disable with spotlight_google=0 in the Shell settings.
std::vector<std::wstring> g_sugg;  // suggestions for g_suggFor
std::wstring g_suggFor;

std::wstring UrlEncode(const std::wstring& q) {
    std::wstring u;
    for (wchar_t c : q) {
        if (c < 128 && (iswalnum(c) || c == L'-' || c == L'_' || c == L'.')) u += c;
        else if (c == L' ') u += L'+';
        else {
            char b[8]; int n = WideCharToMultiByte(CP_UTF8, 0, &c, 1, b, 8, nullptr, nullptr);
            for (int i = 0; i < n; i++) { wchar_t h[4]; swprintf_s(h, L"%%%02X", (unsigned char)b[i]); u += h; }
        }
    }
    return u;
}

// ["query",["s1","s2",...],...]: takes the strings from the second item
std::vector<std::wstring> ParseSuggestions(const std::string& body) {
    std::vector<std::wstring> out;
    std::wstring w;
    int n = MultiByteToWideChar(CP_UTF8, 0, body.data(), (int)body.size(), nullptr, 0);
    w.resize(n); MultiByteToWideChar(CP_UTF8, 0, body.data(), (int)body.size(), w.data(), n);
    size_t i = w.find(L'[');
    if (i == std::wstring::npos) return out;
    i = w.find(L'[', i + 1);  // start of the suggestions list
    if (i == std::wstring::npos) return out;
    i++;
    while (i < w.size() && w[i] != L']') {
        if (w[i] != L'"') { i++; continue; }
        std::wstring cur;
        for (i++; i < w.size() && w[i] != L'"'; i++) {
            if (w[i] == L'\\' && i + 1 < w.size()) {
                wchar_t e = w[++i];
                if (e == L'u' && i + 4 < w.size()) { cur += (wchar_t)wcstol(w.substr(i + 1, 4).c_str(), nullptr, 16); i += 4; }
                else if (e == L'n') cur += L' ';
                else cur += e;
            } else cur += w[i];
        }
        i++;
        if (!cur.empty()) out.push_back(cur);
    }
    return out;
}

void FetchSuggestions(int gen, std::wstring q) {
    Sleep(120);  // waits for typing to pause for a moment
    if (gen != g_gen) return;
    auto* out = new std::pair<std::wstring, std::vector<std::wstring>>(q, {});
    HINTERNET ses = WinHttpOpen(L"ShellProprio/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (ses) {
        WinHttpSetTimeouts(ses, 2000, 2000, 2000, 2000);
        HINTERNET con = WinHttpConnect(ses, L"suggestqueries.google.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
        std::wstring path = L"/complete/search?client=chrome&hl=" + std::wstring(idioma::Locale()) + L"&ie=UTF-8&oe=UTF-8&q=" + UrlEncode(q);
        HINTERNET req = con ? WinHttpOpenRequest(con, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
        if (req && WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(req, nullptr)) {
            std::string body;
            DWORD avail = 0;
            while (WinHttpQueryDataAvailable(req, &avail) && avail && body.size() < 64 * 1024) {
                std::string chunk(avail, '\0'); DWORD got = 0;
                if (!WinHttpReadData(req, chunk.data(), avail, &got) || !got) break;
                body.append(chunk.data(), got);
            }
            out->second = ParseSuggestions(body);
        }
        if (req) WinHttpCloseHandle(req);
        if (con) WinHttpCloseHandle(con);
        WinHttpCloseHandle(ses);
    }
    if (gen != g_gen || !g_wnd || !PostMessageW(g_wnd, WM_SP_SUGG, gen, (LPARAM)out)) delete out;
}

int g_mode;  // Tahoe: 0 all, 1 apps, 2 files, 3 actions (circles beside the capsule)
bool ModeAllows(int k);

// ---- Tahoe: panel for each mode (macOS 26 videos). With the field empty, choosing a circle (or the "Apps"
// from the Dock) opens the mode panel: a header with the symbol and the name, a row of filters (app
// categories; file types) and the content: a grid of 5 apps (or a list, on the ⋯ button), file Recents,
// action Suggestions.
int g_chip;          // chosen filter (0 = none)
float g_pill = -1;   // Tahoe: current width of the field glass (animates between the capsule and the whole panel)
double g_listIn;     // when the mode content changed (enters fading in and rising a little)
void Place();
D2D1_COLOR_F TintaGG();
void ModeChanged() {
    g_listIn = anim::Now();
    float w0 = W;
    Metricas();  // Tahoe: entering/leaving Apps changes the panel width
    if (W != w0 && g_visible) { g_pill = W; Place(); }
}
bool g_appsList;     // apps in a list instead of a grid (⋯ button)
std::vector<D2D1_RECT_F> g_chipR;
D2D1_RECT_F g_moreR{};
D2D1_RECT_F g_micR{};  // the field microphone (clicking: dictate the search)

bool ModePanel() { return liquid::On() && g_mode >= 1 && g_mode <= 3; }
std::vector<std::wstring> Chips() {
    std::vector<std::wstring> v;
    if (!liquid::On()) return v;
    if (g_mode == 1) for (int k = 1; k < launchpad::CategoryCount(); k++) v.push_back(launchpad::CategoryName(k));
    else if (g_mode == 2 || (g_mode == 0 && liquid::Golden())) v = { Tr(L"Documentos"), Tr(L"Pastas"), Tr(L"Imagens"), Tr(L"Músicas e Filmes"), Tr(L"Outros") };
    return v;
}
bool HasChips() { return (ModePanel() && g_mode != 3) || (liquid::Golden() && g_mode == 0 && !g_query.empty()); }
// macOS 27: with chips, the list starts 6 below them (26 chips with the center at 33 from the panel top)
float ListTop() { if (liquid::Leopard()) return FIELD_H + 1; return liquid::Golden() && HasChips() ? FIELD_H + GG_GAP + 52 : FIELD_H + 1 + GG_GAP + (HasChips() ? CHIPS_H : 0); }
bool ChipAllows(Kind k, const std::wstring& name) {
    bool ggAll = liquid::Golden() && g_mode == 0;  // macOS 27: the chips in the regular Spotlight too
    if (!g_chip || (!ModePanel() && !ggAll)) return true;
    if (g_mode == 1) return k != K_APP || launchpad::Category(name) == g_chip;
    if (g_mode == 2 || ggAll) {
        static const Kind kinds[] = { K_OTHER, K_DOC, K_FOLDER, K_IMAGE, K_MEDIA, K_OTHER };
        return g_chip < 6 && k == kinds[g_chip];
    }
    return true;
}

// Windows recent files (shortcuts from the Recent folder), newest to oldest
std::vector<Result> RecentFiles(size_t max) {
    std::vector<std::pair<FILETIME, std::wstring>> lnks;
    wchar_t dir[MAX_PATH];
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_RECENT, nullptr, 0, dir))) return {};
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW((std::wstring(dir) + L"\\*.lnk").c_str(), &fd);
    if (f == INVALID_HANDLE_VALUE) return {};
    do lnks.push_back({ fd.ftLastWriteTime, std::wstring(dir) + L"\\" + fd.cFileName }); while (FindNextFileW(f, &fd));
    FindClose(f);
    std::sort(lnks.begin(), lnks.end(), [](auto& a, auto& b) { return CompareFileTime(&a.first, &b.first) > 0; });
    std::vector<Result> out;
    IShellLinkW* sl = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&sl)))) return {};
    IPersistFile* pf = nullptr;
    sl->QueryInterface(IID_PPV_ARGS(&pf));
    for (auto& [t, path] : lnks) {
        if (out.size() >= max || !pf) break;
        if (FAILED(pf->Load(path.c_str(), STGM_READ))) continue;
        wchar_t target[MAX_PATH] = {};
        if (FAILED(sl->GetPath(target, MAX_PATH, nullptr, SLGP_RAWPATH)) || !target[0]) continue;
        DWORD a = GetFileAttributesW(target);
        if (a == INVALID_FILE_ATTRIBUTES) continue;  // deleted or on a drive that is not connected
        std::wstring tp = target;
        size_t sl2 = tp.find_last_of(L'\\');
        bool dirk = (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
        Kind k = KindOf(tp, dirk);
        if (!ChipAllows(k, L"")) continue;
        out.push_back({ k, sl2 == std::wstring::npos ? tp : tp.substr(sl2 + 1), tp, sl2 == std::wstring::npos ? L"" : tp.substr(0, sl2), 0 });
    }
    if (pf) pf->Release();
    sl->Release();
    return out;
}

// Without the Windows recent list (disabled in privacy settings): the files changed last
// in the user folders (only the first level of each, to be fast)
std::vector<Result> RecentByDate(size_t max) {
    static const KNOWNFOLDERID* ids[] = { &FOLDERID_Downloads, &FOLDERID_Documents, &FOLDERID_Desktop, &FOLDERID_Pictures, &FOLDERID_Videos, &FOLDERID_Music };
    std::vector<std::pair<FILETIME, Result>> all;
    for (auto* id : ids) {
        PWSTR p = nullptr;
        if (FAILED(SHGetKnownFolderPath(*id, 0, nullptr, &p))) continue;
        std::wstring dir = p;
        CoTaskMemFree(p);
        WIN32_FIND_DATAW fd;
        HANDLE f = FindFirstFileExW((dir + L"\\*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (f == INVALID_HANDLE_VALUE) continue;
        do {
            if (fd.cFileName[0] == L'.' || (fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM))) continue;
            if (!_wcsicmp(fd.cFileName, L"desktop.ini")) continue;
            bool d = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            std::wstring full = dir + L"\\" + fd.cFileName;
            Kind k = KindOf(full, d);
            if (!ChipAllows(k, L"")) continue;
            all.push_back({ fd.ftLastWriteTime, { k, fd.cFileName, full, dir, 0 } });
        } while (FindNextFileW(f, &fd));
        FindClose(f);
    }
    std::sort(all.begin(), all.end(), [](auto& a, auto& b) { return CompareFileTime(&a.first, &b.first) > 0; });
    std::vector<Result> out;
    for (auto& [t, r] : all) { if (out.size() >= max) break; out.push_back(r); }
    return out;
}

// ---- Apps (Tahoe), like Launchpad: holding an app makes the grid shake; dragging changes the order (the
// apps_ordem setting, names separated by "|"; a new app goes to the end); the × removes the app from the panel (launchpad_ocultos,
// the search still finds it); right-click on the background: Edit Apps, Organize by Name, Bring Back.
bool g_edit;                // the grid is shaking
double g_editAt;
int g_press = -1;           // pressed cell (index in g_rows)
bool g_pressWasSel;         // was already the chosen one: releasing without dragging opens (the second click)
bool g_dragging;
D2D1_POINT_2F g_downPt, g_dragPt;
std::map<std::wstring, D2D1_POINT_2F> g_cellAt;  // where each app is drawn: slides to the new place
const UINT_PTR T_HOLD = 5;
// Drag a result (file, folder, app with .exe) outward, like on the Mac: releasing copies (or creates a shortcut).
int g_fpress = -1;          // pressed file row
bool g_fileDrag;            // the shell drag is in progress (does not close on losing focus)

std::vector<std::wstring> SplitBar(const std::wstring& s) {
    std::vector<std::wstring> v;
    size_t a = 0;
    while (a <= s.size()) {
        size_t b = s.find(L'|', a);
        if (b == std::wstring::npos) b = s.size();
        if (b > a) v.push_back(s.substr(a, b - a));
        a = b + 1;
    }
    return v;
}
std::wstring JoinBar(const std::vector<std::wstring>& v) {
    std::wstring s;
    for (auto& x : v) { if (!s.empty()) s += L'|'; s += x; }
    return s;
}
bool CanArrange() { return g_mode == 1 && !g_appsList && g_chip == 0 && Fold(g_query).empty(); }

void BuildMode() {
    if (g_mode == 1) {
        std::vector<Result> v;
        {
            std::lock_guard<std::mutex> l(g_mu);
            for (auto& a : g_apps)  // without the manually removed ones and, with launchpad_sem_sistema, without the Windows tools
                if (ChipAllows(K_APP, a.name) && !launchpad::Escondido(a.name, a.parsing)) v.push_back({ K_APP, a.name, a.parsing, L"", a.use });
        }
        std::sort(v.begin(), v.end(), [](const Result& a, const Result& b) { return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0; });
        auto ord = SplitBar(shell::Setting(L"apps_ordem", L""));  // the dragged order; those not in it go to the end
        if (!ord.empty()) {
            std::map<std::wstring, int> rank;
            for (int k = 0; k < (int)ord.size(); k++) rank.emplace(ord[k], k);
            auto rk = [&](const Result& r) { auto it = rank.find(r.name); return it == rank.end() ? 1 << 30 : it->second; };
            std::stable_sort(v.begin(), v.end(), [&](const Result& a, const Result& b) { return rk(a) < rk(b); });
        }
        // macOS 27 (Apps.png): the first row is the 7 most used apps, separated from the rest by a thin line
        if (liquid::Golden() && !g_appsList && g_chip == 0 && v.size() > 14) {
            std::vector<Result> top = v;
            std::stable_sort(top.begin(), top.end(), [](const Result& a, const Result& b) { return a.score > b.score; });
            for (int k = 0; k < 7; k++) { g_res.push_back(top[k]); Row s{ L"", (int)g_res.size() - 1, R_APP }; s.sect = 7; g_rows.push_back(s); }
        }
        bool firstAfter = true;
        for (auto& r : v) {
            g_res.push_back(r);
            Row a{ L"", (int)g_res.size() - 1, g_appsList ? R_ROW : R_APP };
            if (firstAfter && !g_rows.empty() && g_rows.back().sect == 7) a.sect = 8;  // the first after the line
            firstAfter = false;
            g_rows.push_back(a);
        }
    } else if (g_mode == 2) {
        // read from disk at most every 5 s (changing filter and coming back does not re-read)
        static std::vector<Result> cache;
        static DWORD at;
        static int chipAt = -1;
        if (cache.empty() || GetTickCount() - at > 5000 || chipAt != g_chip) {
            cache = RecentFiles(40);
            if (cache.empty()) cache = RecentByDate(40);
            at = GetTickCount(); chipAt = g_chip;
        }
        auto v = cache;
        if (!v.empty()) g_rows.push_back({ Tr(L"Recentes"), -1, R_HEAD });
        for (auto& r : v) { g_res.push_back(r); g_rows.push_back({ L"", (int)g_res.size() - 1, R_ROW }); }
    } else if (g_mode == 3) {
        g_rows.push_back({ Tr(L"Sugestões"), -1, R_HEAD });
        for (auto& pg : SETTINGS) { g_res.push_back({ K_SETTING, Tr(pg.name), pg.id, L"", 0 }); g_rows.push_back({ L"", (int)g_res.size() - 1, R_ROW }); }
    }
    for (int i = 0; i < (int)g_rows.size(); i++) if (g_rows[i].res >= 0) { g_sel = i; break; }
    for (int i = 0, n = 0; i < (int)g_rows.size() && n < 25; i++)  // the rest are requested when they appear on screen
        if (g_rows[i].res >= 0) { RequestIcon(g_res[g_rows[i].res], 96); n++; }
}

void Rebuild() {
    g_res.clear();
    g_rows.clear();
    g_canMore.clear();
    g_sel = -1;
    g_scroll = 0;
    std::wstring q = Fold(g_query);
    while (!q.empty() && q.back() == L' ') q.pop_back();
    if (q.empty()) {
        if (ModePanel()) BuildMode();
        else if (liquid::Golden() && g_mode == 0) {
            // macOS 27 (MacVince video, 5:56): with the field empty, the list shows the modes with the shortcuts on the right
            for (int k = 0; k < 4; k++) { Row m; m.type = R_MODE; m.sect = k; g_rows.push_back(m); }
        }
        return;
    }
    std::vector<Result> appsR, setR;
    {
        std::lock_guard<std::mutex> l(g_mu);
        for (auto& a : g_apps) {
            int s = Score(a.name, q);
            if (!a.words.empty() && s < 95) {  // alias: "settings" finds Ajustes do Sistema
                size_t pos = a.words.find(q);
                while (pos != std::wstring::npos && pos > 0 && a.words[pos - 1] != L' ') pos = a.words.find(q, pos + 1);
                if (pos != std::wstring::npos) s = 95;
            }
            if (!s || !ChipAllows(K_APP, a.name)) continue;
            if (s == 80) s = 90;  // start of a word in the name ("chr" in "Google Chrome") is worth almost the start of the name
            appsR.push_back({ K_APP, a.name, a.parsing, L"", s + LearnedBonus(a, q) + DockBonus(a) });
        }
    }
    for (auto& p : SETTINGS) {
        int s = Score(Tr(p.name), q);
        if (!s) s = Score(p.name, q);  // in English, the Portuguese name also finds it
        if (!s && q.size() >= 3 && Fold(p.words).find(q) != std::wstring::npos) s = 40;  // keywords of the page
        if (s) setR.push_back({ K_SETTING, Tr(p.name), p.id, L"", s });
    }
    if (q.size() >= 2) {  // Windows settings and tools; anything already an app with that name does not repeat
        std::set<std::wstring> jaApp;
        for (auto& a : appsR) jaApp.insert(Fold(a.name));
        std::lock_guard<std::mutex> l(g_mu);
        for (auto& w : g_winItems) {
            int pt = Score(w.pt, q), en = Score(w.en, q), s = std::max(pt, en);
            if (s < 55 && PalavrasCasam(w.busca, q)) s = 55;
            if (!s || (q.size() < 3 && s < 70)) continue;  // with two letters, only start of word or initials
            // the name in the WacOS language; when found by the other language, it keeps showing its own
            std::wstring nome = TrPick(w.pt.c_str(), w.en.c_str());
            if (jaApp.count(Fold(w.en)) || jaApp.count(Fold(w.pt))) continue;
            setR.push_back({ K_SETTING, nome, w.target, L"", s });
        }
    }
    auto byScore = [](const Result& a, const Result& b) { return a.score > b.score || (a.score == b.score && a.name.size() < b.name.size()); };
    std::stable_sort(appsR.begin(), appsR.end(), byScore);
    std::stable_sort(setR.begin(), setR.end(), byScore);
    // best result: the calculation; otherwise the app/setting/file with the highest score (the app wins ties)
    std::vector<std::pair<const wchar_t*, std::vector<Result>>> groups;
    Result top{ K_OTHER };
    bool hasTop = false;
    if (Calculate(g_query, g_calc)) { top = { K_CALC, g_calc, g_calc, g_query }; hasTop = true; }
    else {
        // like on the Mac, apps come before settings and files with the same score (and even a slightly lower one)
        const Result* best = nullptr;
        int bestScore = 0;
        const int bonus[] = { 25, 5, 0 };  // app wins over folder/file with a similar score (before: a "Chrome" folder came ahead of Google Chrome)
        int k = 0;
        for (auto* v : { &appsR, &setR, &g_files }) {
            if (!v->empty() && (*v)[0].score + bonus[k] > bestScore) { best = &(*v)[0]; bestScore = best->score + bonus[k]; }
            k++;
        }
        if (best && best->score >= 50) { top = *best; hasTop = true; }
    }
    auto take = [&](std::vector<Result>& v, Kind k, size_t max) {
        std::vector<Result> o;
        if (!ModeAllows(k)) return;
        if (g_more.count(k)) max = 200;
        for (auto& r : v) {
            if (r.kind != k || !ChipAllows(r.kind, r.name)) continue;
            if (hasTop && r.kind == top.kind && r.target == top.target) continue;
            if (o.size() >= max) { g_canMore.insert(k); break; }
            o.push_back(r);
        }
        if (!o.empty()) groups.push_back({ Section(k), o });
    };
    if (hasTop && (!ModeAllows(top.kind) || !ChipAllows(top.kind, top.name))) hasTop = false;  // Tahoe: mode chosen in a circle
    if (hasTop) groups.push_back({ Tr(L"Melhor Resultado"), { top } });
    take(appsR, K_APP, 5);
    take(setR, K_SETTING, 5);
    for (Kind k : { K_DOC, K_FOLDER, K_IMAGE, K_MEDIA, K_OTHER }) take(g_files, k, k == K_IMAGE ? 14 : 4);  // images: two rows
    if (g_mode == 0) {
        std::vector<Result> web{ { K_WEB, Tr(L"Pesquisar no Google por “") + g_query + L"”", g_query } };
        std::wstring fq = Fold(g_query);
        if (Fold(g_suggFor) == fq || (!g_suggFor.empty() && fq.rfind(Fold(g_suggFor), 0) == 0)) {
            for (auto& sg : g_sugg) {
                if (Fold(sg) == fq) continue;
                if (fq.size() > Fold(g_suggFor).size() && Fold(sg).rfind(fq, 0) != 0) continue;  // old suggestion that no longer applies
                web.push_back({ K_WEB, sg, sg });
                if (web.size() >= 5) break;
            }
        }
        if (siri::Pronta()) groups.push_back({ L"Siri", { { K_AI, Tr(L"Perguntar à Siri: “") + g_query + L"”", g_query } } });
        groups.push_back({ Tr(L"Sugestões do Google"), web });
    }
    // macOS 27 Golden Gate: a single list, without headers, without the best-result card and without thumbnails (each
    // result in a 63.5 row with the name and, below it, the type and the place in gray)
    const bool flat = liquid::Golden();
    for (size_t g = 0; g < groups.size(); g++) {
        auto& [head, list] = groups[g];
        bool card = hasTop && g == 0 && !flat;   // best result: card, without header
        bool tiles = !flat && !wcscmp(head, Section(K_IMAGE));
        if (!card && !flat) {
            Row hr{ head, -1, R_HEAD };
            for (int k = K_APP; k <= K_OTHER; k++) if (!wcscmp(head, Section((Kind)k))) hr.sect = k;
            g_rows.push_back(hr);
        }
        for (auto& r : list) { g_res.push_back(r); g_rows.push_back({ L"", (int)g_res.size() - 1, card ? R_CARD : tiles ? R_TILE : R_ROW }); }
    }
    for (int i = 0; i < (int)g_rows.size(); i++) if (g_rows[i].res >= 0) { g_sel = i; break; }
    for (int i = 0, n = 0; i < (int)g_rows.size() && n < 16; i++)
        if (g_rows[i].res >= 0) { RequestIcon(g_res[g_rows[i].res], g_rows[i].type == R_TILE ? 160 : 64); n++; }
}

// positions of everything in the content (from the top of the list); returns the total height
float Layout() {
    if (liquid::Leopard()) {  // Leopard: a single list; each section header goes in the left column of the 1st row
        float y = 4;
        bool first = true;
        for (auto& row : g_rows) {
            if (row.type == R_HEAD) { if (!first) y += 5; row.r = D2D1::RectF(0, y, W, y); first = false; continue; }
            if (row.type == R_APP || row.type == R_MODE) { row.r = D2D1::RectF(0, 0, 0, 0); continue; }
            row.r = D2D1::RectF(0, y, W, y + LEO_ROW);
            y += LEO_ROW;
            first = false;
        }
        return y + 4;
    }
    const bool gg = liquid::Golden();
    float y = gg ? (g_mode == 1 ? 17.5f : HasChips() ? 7.5f : 8.f) : 8, x = PAD;  // (the list already starts 6 below the chips)
    bool inTiles = false;
    // macOS 27 (Apps.png): 7 columns of 115 at 18.5 from the border, rows of 102, a 15 line after the most used
    const float gpad = gg ? 18.5f : PAD, cellW = gg ? 115.f : (W - 2 * PAD) / APP_COLS, cellH = gg ? 102.f : APP_CELL_H;
    int col = 0;
    for (auto& row : g_rows) {
        if (row.type == R_APP) {  // grid of 5, like macOS 26 Apps
            if (row.sect == 8 && col) { col = 0; y += cellH; }
            if (row.sect == 8) y += 15;
            if (col == (int)APP_COLS) { col = 0; y += cellH; }
            row.r = D2D1::RectF(gpad + col * cellW, y, gpad + (col + 1) * cellW, y + cellH);
            col++;
            continue;
        }
        if (col) { y += cellH; col = 0; }
        if (row.type == R_TILE) {
            if (!inTiles) { x = PAD + 4; inTiles = true; }
            if (x + TILE > W - PAD) { x = PAD + 4; y += TILE + TILE_GAP; }
            row.r = D2D1::RectF(x, y, x + TILE, y + TILE);
            x += TILE + TILE_GAP;
            continue;
        }
        if (inTiles) { y += TILE + TILE_GAP; inTiles = false; }
        float h = row.type == R_MODE ? 47.f : row.type == R_HEAD ? HEAD_H : row.type == R_CARD ? CARD_H : liquid::Golden() ? CARD_H : ROW_H;
        row.r = D2D1::RectF(PAD, y, W - PAD, y + h);
        y += h + (row.type == R_CARD ? 4 : 0);
    }
    if (inTiles) y += TILE + TILE_GAP;
    if (col) y += cellH;
    return y + 6;
}

float ListHeight() { return Layout(); }

float PanelH() { return g_rows.empty() && !HasChips() ? FIELD_H : ListTop() + std::min(MAX_LIST_H - (ListTop() - FIELD_H - 1), ListHeight()); }

float Sc() { return ui::Scale(g_wnd); }

struct Pal { D2D1_COLOR_F tint, text, text2, sep, sel, hi, card, place; };
Pal Colors() {
    // macOS 27: Spotlight is always dark and blurred, with white text, also in light mode (capture and video)
    if (liquid::Golden())
        return { D2D1::ColorF(0.09f, 0.07f, 0.06f, 0.42f), D2D1::ColorF(1, 1, 1, 0.95f), D2D1::ColorF(1, 1, 1, 0.55f),
                 D2D1::ColorF(1, 1, 1, 0.10f), D2D1::ColorF(0.04f, 0.45f, 0.96f, 1), D2D1::ColorF(1, 1, 1, 0.14f),
                 D2D1::ColorF(1, 1, 1, 0.08f), D2D1::ColorF(1, 1, 1, 0.50f) };
    if (ui::Dark()) return { D2D1::ColorF(0.12f, 0.12f, 0.13f, 0.62f), D2D1::ColorF(1, 1, 1, 0.92f), D2D1::ColorF(1, 1, 1, 0.50f),
                             D2D1::ColorF(1, 1, 1, 0.10f), D2D1::ColorF(0.04f, 0.40f, 0.86f, 1), D2D1::ColorF(1, 1, 1, 0.12f),
                             D2D1::ColorF(1, 1, 1, 0.07f), D2D1::ColorF(1, 1, 1, 0.32f) };
    return { D2D1::ColorF(0.97f, 0.97f, 0.98f, 0.62f), D2D1::ColorF(0, 0, 0, 0.86f), D2D1::ColorF(0, 0, 0, 0.48f),
             D2D1::ColorF(0, 0, 0, 0.10f), D2D1::ColorF(0.04f, 0.45f, 0.93f, 1), D2D1::ColorF(0, 0, 0, 0.09f),
             D2D1::ColorF(1, 1, 1, 0.55f), D2D1::ColorF(0, 0, 0, 0.28f) };
}

void Text(ID2D1RenderTarget* rt, const std::wstring& s, IDWriteTextFormat* tf, D2D1_RECT_F r, ID2D1SolidColorBrush* br, D2D1_COLOR_F c) {
    br->SetColor(c);
    rt->DrawTextW(s.c_str(), (UINT32)s.size(), tf, r, br, D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

// name with the typed part in bold ("zoom prices"), like on the Mac
void NameText(ID2D1RenderTarget* rt, const std::wstring& s, IDWriteTextFormat* tf, D2D1_RECT_F r, ID2D1SolidColorBrush* br, D2D1_COLOR_F c) {
    IDWriteTextLayout* lay = nullptr;
    if (FAILED(ui::dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), tf, r.right - r.left, r.bottom - r.top, &lay))) return;
    std::wstring q = Fold(g_query);
    while (!q.empty() && q.back() == L' ') q.pop_back();
    size_t at = q.empty() ? std::wstring::npos : Fold(s).find(q);
    if (at != std::wstring::npos) lay->SetFontWeight(DWRITE_FONT_WEIGHT_BOLD, { (UINT32)at, (UINT32)q.size() });
    br->SetColor(c);
    rt->DrawTextLayout({ r.left, r.top }, lay, br, D2D1_DRAW_TEXT_OPTIONS_CLIP);
    lay->Release();
}

void DrawIcon(ID2D1DeviceContext* dc, ID2D1SolidColorBrush* br, const Result& r, D2D1_RECT_F box, const Pal& p) {
    if (r.kind == K_AI) {  // Siri: the Apple Intelligence symbol in purple
        br->SetColor(D2D1::ColorF(0.62f, 0.38f, 1.f));
        float k = (box.right - box.left) * 0.12f;
        simbolo::Draw(dc, L"apple.intelligence", D2D1::RectF(box.left + k, box.top + k, box.right - k, box.bottom - k), br);
        return;
    }
    if (r.kind == K_CALC || r.kind == K_WEB) {
        br->SetColor(p.text2);
        float k = (box.right - box.left) * 0.12f;
        D2D1_RECT_F in{ box.left + k, box.top + k, box.right - k, box.bottom - k };
        if (!simbolo::Draw(dc, r.kind == K_WEB ? L"globe" : L"plus.magnifyingglass", in, br))
            dc->DrawEllipse(D2D1::Ellipse({ (in.left + in.right) / 2, (in.top + in.bottom) / 2 }, (in.right - in.left) / 2, (in.bottom - in.top) / 2), br);
        return;
    }
    int st = r.kind == K_APP ? IconState(r) : 0;
    if (st) {  // Tahoe: off-standard icon (or none) in a gray rounded square
        float S = box.right - box.left, rad = S * 0.225f;
        D2D1_RECT_F q = D2D1::RectF(box.left + S * 0.04f, box.top + S * 0.04f, box.right - S * 0.04f, box.bottom - S * 0.04f);
        ID2D1GradientStopCollection* sc = nullptr;
        D2D1_GRADIENT_STOP gs[2] = { { 0, D2D1::ColorF(0.93f, 0.93f, 0.94f) }, { 1, D2D1::ColorF(0.80f, 0.80f, 0.82f) } };
        if (SUCCEEDED(dc->CreateGradientStopCollection(gs, 2, &sc))) {
            ID2D1LinearGradientBrush* lg = nullptr;
            if (SUCCEEDED(dc->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({ 0, q.top }, { 0, q.bottom }), sc, &lg))) {
                dc->FillRoundedRectangle(D2D1::RoundedRect(q, rad, rad), lg);
                lg->Release();
            }
            sc->Release();
        }
        br->SetColor(D2D1::ColorF(0, 0, 0, 0.10f));
        dc->DrawRoundedRectangle(D2D1::RoundedRect(q, rad, rad), br, std::max(0.5f, S / 96));
        float cx = (q.left + q.right) / 2, cy = (q.top + q.bottom) / 2;
        if (ID2D1Bitmap* b = st == 1 ? IconFor(dc, r) : nullptr) {
            D2D1_SIZE_F bs = b->GetSize();
            float k = S * 0.58f / std::max(bs.width, bs.height);
            float dw = bs.width * k, dh = bs.height * k;
            dc->DrawBitmap(b, D2D1::RectF(cx - dw / 2, cy - dh / 2, cx + dw / 2, cy + dh / 2), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
        } else {  // without an icon: the initial
            std::wstring ini = r.name.empty() ? L"?" : std::wstring(1, (wchar_t)towupper(r.name[0]));
            br->SetColor(D2D1::ColorF(0.35f, 0.35f, 0.38f));
            static IDWriteTextFormat* big = nullptr;
            if (!big) { big = ui::Format(30, DWRITE_FONT_WEIGHT_SEMI_BOLD, false, DWRITE_TEXT_ALIGNMENT_CENTER); if (big) big->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER); }
            if (big) {
                float k = S / 64;
                D2D1_MATRIX_3X2_F old; dc->GetTransform(&old);
                dc->SetTransform(D2D1::Matrix3x2F::Scale(k, k, { cx, cy }) * old);
                dc->DrawTextW(ini.c_str(), (UINT32)ini.size(), big, D2D1::RectF(cx - 32, cy - 32, cx + 32, cy + 32), br);
                dc->SetTransform(old);
            }
        }
        return;
    }
    if (ID2D1Bitmap* b = IconFor(dc, r)) {
        if (r.kind == K_IMAGE) {  // thumbnail: fills the square, cropping what is left over
            D2D1_SIZE_F s = b->GetSize();
            float bw = box.right - box.left, bh = box.bottom - box.top, k = std::max(bw / s.width, bh / s.height);
            float dw = s.width * k, dh = s.height * k, cx = (box.left + box.right) / 2, cy = (box.top + box.bottom) / 2;
            dc->PushAxisAlignedClip(box, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);  // what is left over does not leak out of the square
            dc->DrawBitmap(b, D2D1::RectF(cx - dw / 2, cy - dh / 2, cx + dw / 2, cy + dh / 2), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
            dc->PopAxisAlignedClip();
        } else dc->DrawBitmap(b, box, 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
        return;
    }
    if (r.kind == K_FOLDER) ui::DrawFolder(dc, box, 0);
}

// what goes to the right of the row: the file's folder, "Ajustes do Sistema", ↗ on the web
std::wstring Accessory(const Result& r) {
    switch (r.kind) {
    case K_APP: return L"";
    case K_SETTING: return EhWin(r.target) ? NomeWin() : Tr(L"Ajustes do Sistema");
    case K_WEB: return L"\x2197";
    case K_AI: return L"";
    case K_CALC: return Tr(L"Calculadora");
    default: {
        size_t s = r.detail.find_last_of(L'\\');
        return s == std::wstring::npos ? r.detail : r.detail.substr(s + 1);
    }
    }
}

void Transition(float& fade, float& scale);

// ---- Tahoe (macOS 26 video): only with the field empty, Spotlight is a capsule (width ~6.7 times the
// height) followed by 4 glass circles the size of the height: Apps, Files, Actions and Clipboard.
// Choosing a circle puts the field in that mode (only that type of result).
// (g_mode: declared before Rebuild; the clipboard opens the Windows one)
bool Compact() { return liquid::On() && !liquid::Golden() && g_query.empty() && g_mode == 0 && g_h <= FIELD_H + 1.5f; }
// Tahoe (macOS 26 video, frame by frame): Spotlight opens as a long capsule, without circles. With the
// pointer on it, the right tip retracts quickly (overshoots a little and comes back, on a spring) and what is left becomes a wavy
// blob that splits into the four circles: they come out together, nearly touching, and move apart one after the other;
// the "necks" between them thin until they break (vidro::Gosma); ~400 ms in total.
bool g_reveal;               // the circles have come out (pointer passed over)
D2D1_POINT_2F g_spHover{ -1, -1 };  // the pointer (DIP), for the glow of the glass circles
vidro::LuzSegue g_spLuz;             // the light, behind the pointer with the 0.3 s spring
double g_revealAt = -1e9;
float Since() { return (float)((anim::Now() - g_revealAt) / 1000.0); }
float CircE(int i) {  // 0 = still in the blob, 1 = in place (measured in the video: they separate from ~170 to ~330 ms)
    if (!g_reveal) return 0;
    float t = Since() - 0.15f - i * 0.022f;
    if (t <= 0) return 0;
    if (t > 1.2f) return 1;
    return anim::Spring(t, 0.24f, 0.78f);
}
bool GooAnimating() { return g_reveal && anim::Now() - g_revealAt < 950; }
unsigned g_broken;           // goo necks that already broke (they do not reconnect)
float PillW() { return W - 4 * (FIELD_H + CIRC_GAP); }
float MorphT() { return liquid::On() && !liquid::Golden() && g_pill >= 0 ? std::clamp((g_pill - PillW()) / (W - PillW()), 0.f, 1.f) : 1.f; }  // 0 capsule, 1 panel
D2D1_RECT_F CircleRect(int i) { float x = PillW() + CIRC_GAP + i * (FIELD_H + CIRC_GAP); return D2D1::RectF(x, 0, x + FIELD_H, FIELD_H); }
// circle i now (DIP): starts bunched right after the capsule tip (the blob), grows and moves to its place
D2D1_RECT_F CircleNow(int i, float cdx) {
    D2D1_RECT_F c = CircleRect(i);
    float e = CircE(i), r = FIELD_H / 2;
    // the blob: the four already near the final place, touching (overlapping) and smaller; the tail attached to the capsule
    float xf = (c.left + c.right) / 2 + cdx;
    float x0 = (CircleRect(0).left + CircleRect(0).right) / 2 + cdx;
    float xs = x0 - r * 0.55f + (xf - x0) * 0.62f;
    float cx = xs + (xf - xs) * e;
    float grow = 0.70f + 0.30f * std::min(e, 1.f), sp = std::clamp(e * (1 - e) * 4, 0.f, 1.f);
    float rx = r * grow * (1 + 0.10f * sp), ry = r * grow * (1 - 0.05f * sp);
    return D2D1::RectF(cx - rx, FIELD_H / 2 - ry, cx + rx, FIELD_H / 2 + ry);
}
// the right tip of the capsule (DIP): long until the pointer arrives; then it retracts quickly, overshoots and comes back
float CapEnd(float pw) {
    if (!g_reveal) return W;
    float e = anim::Spring(Since(), 0.20f, 0.64f);  // retracts ~50% in 70 ms, overshoots at ~170 ms and settles at ~400
    return W - (W - pw) * e;
}
const wchar_t* ModeName(int m) { return m == 1 ? Tr(L"Aplicativos") : m == 2 ? Tr(L"Arquivos") : m == 3 ? Tr(L"Ações") : liquid::Golden() ? Tr(L"Pesquisar ou Perguntar") : Tr(L"Busca do Spotlight"); }
const wchar_t* ModeSymbol(int m) { return m == 1 ? L"square.grid.2x2" : m == 2 ? L"folder" : m == 3 ? L"slider.horizontal.3" : L"magnifyingglass"; }
bool ModeAllows(int k) {
    if (g_mode == 1) return k == K_APP || k == K_CALC;
    if (g_mode == 2) return k == K_DOC || k == K_FOLDER || k == K_IMAGE || k == K_MEDIA || k == K_OTHER;
    if (g_mode == 3) return k == K_SETTING;
    return true;
}

// Tahoe: the field alone is a capsule; with results, the glass grows with large corners
float SpotR(float H) {
    if (!liquid::On()) return RADIUS;
    float k = std::clamp((H - FIELD_H) / 40.f, 0.f, 1.f);
    return FIELD_H / 2 + (26.f - FIELD_H / 2) * k;  // collapsed capsule (28) → 26 with results (guide, section 28.2)
}

// Mac OS X Leopard: the 10.5 Spotlight menu (custom drawing). White, attached to the menu bar (rounded bottom
// corners), "Spotlight" in bold and the field in a white pill with the blue ring; the list with the gray categories
// column on the left, rows of 20 with a 16 icon and the selected one in a blue gradient with white text
void PaintLeopard() {
    float sc = Sc();
    int wpx = (int)std::lround(W * sc), hpx = (int)std::lround(WIN_H * sc);
    if (g_back && IsWindowVisible(g_back)) ShowWindow(g_back, SW_HIDE);
    auto* dc = ui::GpuBegin(g_s, wpx, hpx, sc);
    if (!dc) return;
    Pal p = Colors();
    ID2D1SolidColorBrush* br = nullptr;
    dc->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0), &br);
    if (!br) { ui::GpuEnd(g_s); return; }
    float fade, scale;
    Transition(fade, scale);
    dc->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), fade), nullptr);
    static IDWriteTextFormat* tfB = ui::FormatFace(L"Lucida Sans Unicode", 13, DWRITE_FONT_WEIGHT_BOLD);
    static IDWriteTextFormat* tfN = ui::FormatFace(L"Lucida Sans Unicode", 12, DWRITE_FONT_WEIGHT_NORMAL);
    static IDWriteTextFormat* tfH = [] { auto* f = ui::FormatFace(L"Lucida Sans Unicode", 11, DWRITE_FONT_WEIGHT_NORMAL); if (f) f->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING); return f; }();
    float H = std::max(FIELD_H, g_h);
    const float RR = 5;
    br->SetColor(D2D1::ColorF(0, 0, 0, 0.18f));  // short shadow
    dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(1, 2, W - 1, H + 2), RR, RR), br);
    br->SetColor(D2D1::ColorF(1, 1, 1, 0.97f));
    dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(0, 0, W, H), RR, RR), br);
    dc->FillRectangle(D2D1::RectF(0, 0, W, RR), br);  // flat on top (comes out of the menu bar)
    br->SetColor(D2D1::ColorF(0, 0, 0, 0.30f));
    dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(0.5f, -RR, W - 0.5f, H - 0.5f), RR, RR), br, 1);
    // header: "Spotlight" and the field
    br->SetColor(D2D1::ColorF(0, 0, 0, 0.88f));
    dc->DrawTextW(L"Spotlight", 9, tfB, D2D1::RectF(12, 0, 100, FIELD_H), br);
    D2D1_RECT_F f = D2D1::RectF(96, (FIELD_H - 20) / 2, W - 10, (FIELD_H + 20) / 2);
    float fr = (f.bottom - f.top) / 2;
    br->SetColor(D2D1::ColorF(0.36f, 0.60f, 0.95f, 0.75f));
    dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(f.left - 1.5f, f.top - 1.5f, f.right + 1.5f, f.bottom + 1.5f), fr + 1.5f, fr + 1.5f), br, 3);
    br->SetColor(D2D1::ColorF(1, 1, 1, 1));
    dc->FillRoundedRectangle(D2D1::RoundedRect(f, fr, fr), br);
    br->SetColor(D2D1::ColorF(0, 0, 0, 0.10f));
    dc->FillRectangle(D2D1::RectF(f.left + fr * 0.6f, f.top + 1, f.right - fr * 0.6f, f.top + 3), br);
    br->SetColor(D2D1::ColorF(0, 0, 0, 0.45f));
    dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(f.left + 0.5f, f.top + 0.5f, f.right - 0.5f, f.bottom - 0.5f), fr - 0.5f, fr - 0.5f), br, 1);
    br->SetColor(D2D1::ColorF(0.25f, 0.25f, 0.27f, 1));  // the magnifier
    float my = (f.top + f.bottom) / 2;
    dc->DrawEllipse(D2D1::Ellipse({ f.left + 12, my - 1 }, 4, 4), br, 1.5f);
    dc->DrawLine({ f.left + 15, my + 2 }, { f.left + 18, my + 5 }, br, 1.8f);
    D2D1_RECT_F tr = D2D1::RectF(f.left + 24, f.top, f.right - 8, f.bottom);
    float tw = ui::TextWidth(tfN, g_query);
    if (g_selAll && !g_query.empty()) {
        br->SetColor(D2D1::ColorF(0.36f, 0.60f, 0.95f, 0.35f));
        dc->FillRectangle(D2D1::RectF(tr.left, f.top + 3, tr.left + tw, f.bottom - 3), br);
    }
    br->SetColor(D2D1::ColorF(0, 0, 0, 0.9f));
    dc->DrawTextW(g_query.c_str(), (UINT32)g_query.size(), tfN, tr, br, D2D1_DRAW_TEXT_OPTIONS_CLIP);
    if (g_caretOn && !g_selAll) dc->FillRectangle(D2D1::RectF(tr.left + tw + 0.5f, f.top + 4, tr.left + tw + 1.5f, f.bottom - 4), br);
    // the list
    if (H > FIELD_H + 2) {
        float top = ListTop();
        br->SetColor(D2D1::ColorF(0, 0, 0, 0.14f));
        dc->FillRectangle(D2D1::RectF(0, top - 1, W, top), br);
        dc->PushAxisAlignedClip(D2D1::RectF(0, top, W, H - 1), D2D1_ANTIALIAS_MODE_ALIASED);
        br->SetColor(D2D1::ColorF(0.93f, 0.93f, 0.94f, 1));  // the categories column
        dc->FillRectangle(D2D1::RectF(0, top, LEO_COL, H), br);
        br->SetColor(D2D1::ColorF(0, 0, 0, 0.10f));
        dc->FillRectangle(D2D1::RectF(LEO_COL, top, LEO_COL + 1, H), br);
        std::wstring head;
        bool firstOfSect = false, firstSect = true;
        for (int i = 0; i < (int)g_rows.size(); i++) {
            auto& row = g_rows[i];
            if (row.type == R_HEAD) {
                head = row.head; firstOfSect = true;
                if (!firstSect) {  // line between sections
                    float ly = top + row.r.top - g_scroll - 2.5f;
                    br->SetColor(D2D1::ColorF(0, 0, 0, 0.10f));
                    dc->FillRectangle(D2D1::RectF(0, ly, W, ly + 1), br);
                }
                firstSect = false;
                continue;
            }
            if (row.res < 0 || row.res >= (int)g_res.size() || row.r.bottom <= row.r.top) continue;
            D2D1_RECT_F r = D2D1::RectF(row.r.left, top + row.r.top - g_scroll, row.r.right, top + row.r.bottom - g_scroll);
            if (r.bottom < top || r.top > H) { firstOfSect = false; continue; }
            bool sel = i == g_sel;
            if (sel) {
                D2D1_GRADIENT_STOP st[2] = { { 0, D2D1::ColorF(0.39f, 0.56f, 0.96f, 1) }, { 1, D2D1::ColorF(0.13f, 0.35f, 0.88f, 1) } };
                ID2D1GradientStopCollection* gs = nullptr; ID2D1LinearGradientBrush* lb = nullptr;
                if (SUCCEEDED(dc->CreateGradientStopCollection(st, 2, &gs)) &&
                    SUCCEEDED(dc->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({ 0, r.top }, { 0, r.bottom }), gs, &lb)))
                    dc->FillRectangle(D2D1::RectF(LEO_COL + 1, r.top, W, r.bottom), lb);
                if (lb) lb->Release();
                if (gs) gs->Release();
            }
            if (firstOfSect) {
                std::wstring h = row.type == R_CARD ? std::wstring(Tr(L"Melhor Resultado")) : head;
                br->SetColor(D2D1::ColorF(0, 0, 0, 0.55f));
                dc->DrawTextW(h.c_str(), (UINT32)h.size(), tfH, D2D1::RectF(4, r.top, LEO_COL - 8, r.bottom), br, D2D1_DRAW_TEXT_OPTIONS_CLIP);
                firstOfSect = row.type == R_CARD;  // the best result is alone: the section below also shows the name
            }
            const Result& res = g_res[row.res];
            DrawIcon(dc, br, res, D2D1::RectF(LEO_COL + 8, r.top + 2, LEO_COL + 24, r.top + 18), p);
            br->SetColor(sel ? D2D1::ColorF(1, 1, 1, 1) : D2D1::ColorF(0, 0, 0, 0.9f));
            dc->DrawTextW(res.name.c_str(), (UINT32)res.name.size(), tfN, D2D1::RectF(LEO_COL + 30, r.top, W - 8, r.bottom), br, D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }
        dc->PopAxisAlignedClip();
    }
    dc->PopLayer();
    br->Release();
    ui::GpuEnd(g_s);
}

void Paint() {
    if (!g_visible) return;
    if (liquid::Leopard()) { PaintLeopard(); return; }
    double tp0 = anim::Now();
    float sc = Sc();
    int wpx = (int)std::lround(W * sc), hpx = (int)std::lround(WIN_H * sc);
    // drawing inside the glass (same frame as it); the top window stays empty, only for mouse and keyboard
    ID2D1DeviceContext* dc = g_glass ? backdrop::ContentBegin(g_back, wpx, hpx, sc) : nullptr;
    const bool inGlass = dc != nullptr;
    static bool swapCleared;
    if (inGlass && !swapCleared) {  // erases what the top window used to show the old way
        if (auto* d0 = ui::GpuBegin(g_s, wpx, hpx, sc)) { (void)d0; ui::GpuEnd(g_s); }
        swapCleared = true;
    }
    if (!dc) dc = ui::GpuBegin(g_s, wpx, hpx, sc);
    if (!dc) return;
    Pal p = Colors();
    ID2D1SolidColorBrush* br = nullptr;
    dc->CreateSolidColorBrush(p.text, &br);
    float H = g_h;
    float fade, scale;
    Transition(fade, scale);
    if (!inGlass) {  // inside the glass, the scale and opacity are its own (backdrop::Fade)
        dc->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale, { W / 2, FIELD_H / 2 }));
        dc->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), fade), nullptr);
    }
    // glass border: 1 px light on the inside (dark) / dark (light)
    const float R = SpotR(H);
    const float mt = MorphT(), pw = liquid::On() ? std::max(PillW(), std::min(W, g_pill)) : W;
    const bool compact = liquid::On() && mt < 0.995f;  // capsule + circles (or in the middle of the transition to the panel)
    const float ca = 1 - mt, cdx = pw - PillW();     // circles: they fade out and slide with the capsule border
    if (compact) {  // capsule + 4 circles: thin outline on each piece and the symbols
        bool dark = ui::Dark();
        const float capEnd = CapEnd(pw);
        if (GooAnimating() && ca > 0.01f) {  // goo: a single outline around the capsule, the blob and the necks
            std::vector<D2D1_ELLIPSE> cs;
            for (int i = 0; i < 4; i++) { auto c = CircleNow(i, cdx); cs.push_back(D2D1::Ellipse({ (c.left + c.right) / 2, (c.top + c.bottom) / 2 }, (c.right - c.left) / 2, (c.bottom - c.top) / 2)); }
            {   // a neck that went past the point breaks for good (in the video nothing reconnects after releasing)
                float px = capEnd - H / 2, pr = H / 2;
                for (int i = 0; i < 4; i++) {
                    float gap = (cs[i].point.x - cs[i].radiusX) - (px + pr);
                    if (gap > vidro::GosmaRompe(std::min(pr, cs[i].radiusY))) g_broken |= 1u << i;
                    px = cs[i].point.x; pr = cs[i].radiusX;
                }
            }
            ID2D1Factory* fac = nullptr; dc->GetFactory(&fac);
            if (ID2D1Geometry* g = vidro::Gosma(fac, D2D1::RectF(0, 0, capEnd, H), H / 2, cs.data(), (int)cs.size(), g_broken)) {
                if (!backdrop::Real()) { br->SetColor(D2D1::ColorF(1, 1, 1, dark ? 0.10f : 0.40f)); dc->FillGeometry(g, br); }
                br->SetColor(D2D1::ColorF(1, 1, 1, dark ? 0.30f : 0.55f));
                dc->DrawGeometry(g, br, 1.0f);
                g->Release();
            }
            if (fac) fac->Release();
        } else liquid::Rim(dc, D2D1::RectF(0, 0, capEnd, H), std::min(SpotR(H), H / 2), dark, 0.8f);
        if (ca > 0.01f) dc->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), ca * ca), nullptr);
        for (int i = 0; i < 4 && ca > 0.01f; i++) {
            float e = CircE(i);
            if (!g_reveal) continue;  // the capsule is still long
            D2D1_RECT_F c = CircleNow(i, cdx);
            float cr = (c.bottom - c.top) / 2;
            if (!GooAnimating()) {  // settled: each circle with its own border (during the goo the outline is a single one)
                if (!backdrop::Real()) liquid::Tile(dc, c, cr, dark, 1.4f);  // without the real glass: only the capsule has glass
                // the corner glow only lights up on the circle under the pointer, coming from its side (guide, section 29.1)
                bool hov = g_spHover.x >= c.left && g_spHover.x < c.right && g_spHover.y >= c.top && g_spHover.y < c.bottom;
                float lpx = g_spLuz.x >= 0 ? g_spLuz.x : g_spHover.x, lpy = g_spLuz.y >= 0 ? g_spLuz.y : g_spHover.y;
                liquid::Rim(dc, c, cr, dark, 0.8f, hov ? 1.f : 0.f, hov ? std::clamp((lpx - c.left) / (c.right - c.left), 0.f, 1.f) : -1, hov ? std::clamp((lpy - c.top) / (c.bottom - c.top), 0.f, 1.f) : -1);
            }
            static const wchar_t* sym[4] = { L"square.grid.2x2", L"folder", L"slider.horizontal.3", L"rectangle.on.rectangle" };
            br->SetColor(D2D1::ColorF(p.text2.r, p.text2.g, p.text2.b, p.text2.a * std::clamp((e - 0.55f) / 0.4f, 0.f, 1.f)));  // the symbol appears when the circle comes loose
            float cx = (c.left + c.right) / 2, s = 11;
            simbolo::Draw(dc, sym[i], D2D1::RectF(cx - s, FIELD_H / 2 - s, cx + s, FIELD_H / 2 + s), br);
        }
        if (ca > 0.01f) dc->PopLayer();
    } else if (liquid::On()) {
        if ((!backdrop::Liquid() || backdrop::Real()) && !liquid::Golden()) liquid::Rim(dc, D2D1::RectF(0, 0, W, H), R, ui::Dark());  // real glass in pieces: the outline is ours (Golden Gate: each piece has its own)
    } else {
    br->SetColor(ui::Dark() ? D2D1::ColorF(1, 1, 1, 0.14f) : D2D1::ColorF(0, 0, 0, 0.10f));
    dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(0.5f, 0.5f, W - 0.5f, H - 0.5f), R - 0.5f, R - 0.5f), br, 1);
    }

    // Golden Gate: the bar is a dark, blurred capsule (black 88% at top -> 62% at bottom), with white text, and
    // it stays centered when the panel is wider (Apps)
    const bool gg = liquid::Golden();
    const float fpw = gg ? std::min(W, GG_BAR_W) : pw, fx0 = gg ? (W - fpw) / 2 : 0;
    Pal pf = p;
    D2D1_MATRIX_3X2_F fieldOld; dc->GetTransform(&fieldOld);
    if (gg) {
        pf.text = D2D1::ColorF(1, 1, 1, 0.96f); pf.text2 = D2D1::ColorF(1, 1, 1, 0.62f); pf.place = D2D1::ColorF(1, 1, 1, 0.50f);
        D2D1_RECT_F bar = D2D1::RectF(fx0, 0, fx0 + fpw, FIELD_H);
        D2D1_GRADIENT_STOP st[2] = { { 0, D2D1::ColorF(0, 0, 0, 0.88f) }, { 1, D2D1::ColorF(0.10f, 0.08f, 0.07f, 0.62f) } };
        ID2D1GradientStopCollection* gs = nullptr; ID2D1LinearGradientBrush* lb = nullptr;
        if (SUCCEEDED(dc->CreateGradientStopCollection(st, 2, &gs)) &&
            SUCCEEDED(dc->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({ 0, 0 }, { 0, FIELD_H }), gs, &lb)))
            dc->FillRoundedRectangle(D2D1::RoundedRect(bar, FIELD_H / 2, FIELD_H / 2), lb);
        if (lb) lb->Release();
        if (gs) gs->Release();
        liquid::Rim(dc, bar, FIELD_H / 2, true, 0.8f);
        if (H > FIELD_H + 1.5f) liquid::Rim(dc, D2D1::RectF(0, FIELD_H + GG_GAP, W, H), 30, ui::Dark(), 0.8f);
        dc->SetTransform(D2D1::Matrix3x2F::Translation(fx0 + 18, 0) * fieldOld);  // text at 38 from the border (20 + 18)
    }
    // field
    br->SetColor(pf.text2);
    // macOS 27: the mode symbol only appears with the field empty (at 31.5 from the border, the text at 76); while typing, no symbol
    // and the text at 38 (22 pt text)
    if (!gg) simbolo::Draw(dc, ModeSymbol(g_mode), D2D1::RectF(20, FIELD_H / 2 - 12, 44, FIELD_H / 2 + 12), br);
    else if (g_query.empty() && g_mode != 0) simbolo::Draw(dc, ModeSymbol(g_mode), D2D1::RectF(13.5f, FIELD_H / 2 - 12, 37.5f, FIELD_H / 2 + 12), br);
    D2D1_RECT_F field = gg ? D2D1::RectF(g_query.empty() && g_mode != 0 ? 58.f : 20.f, 0, fpw - 38, FIELD_H) : D2D1::RectF(56, 0, fpw - 20, FIELD_H);
    static IDWriteTextFormat* tfFieldGG = ui::Format(22, DWRITE_FONT_WEIGHT_NORMAL);
    IDWriteTextFormat* const tfF = gg && tfFieldGG ? tfFieldGG : g_tfField;
    g_micR = {};
    bool ouvindo = voz::Ouvindo();
    if ((g_query.empty() && g_mode == 0) || ouvindo) {  // microphone (outline) on the right: clicking dictates the search. macOS 27: at ~50 from the border
        float mx = gg ? fpw - 50 - 18 : fpw - 36, my = FIELD_H / 2;
        g_micR = D2D1::RectF(mx - 18 + (gg ? fx0 + 18 : 0), my - 18, mx + 18 + (gg ? fx0 + 18 : 0), my + 18);  // the click is without the drawing offset
        if (ouvindo) {
            float k = 0.5f + 0.5f * (float)std::sin(anim::Now() / 220.0);
            br->SetColor(D2D1::ColorF(1.f, 0.23f, 0.19f, 0.16f + 0.14f * k));
            dc->FillEllipse(D2D1::Ellipse({ mx, my }, 15 + 3 * k, 15 + 3 * k), br);
        }
        br->SetColor(ouvindo ? D2D1::ColorF(1.f, 0.27f, 0.23f) : pf.text2);
        dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(mx - 4.5f, my - 11, mx + 4.5f, my + 3), 4.5f, 4.5f), br, 1.6f);
        ID2D1Factory* fac = nullptr; dc->GetFactory(&fac);
        ID2D1PathGeometry* pg = nullptr;
        if (fac && SUCCEEDED(fac->CreatePathGeometry(&pg))) {
            ID2D1GeometrySink* sk = nullptr;
            if (SUCCEEDED(pg->Open(&sk))) {
                sk->BeginFigure({ mx - 8, my - 3 }, D2D1_FIGURE_BEGIN_HOLLOW);
                sk->AddArc(D2D1::ArcSegment({ mx + 8, my - 3 }, { 8, 8 }, 0, D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
                sk->EndFigure(D2D1_FIGURE_END_OPEN);
                sk->Close(); sk->Release();
            }
            dc->DrawGeometry(pg, br, 1.6f);
            pg->Release();
        }
        if (fac) fac->Release();
        dc->DrawLine({ mx, my + 5 }, { mx, my + 10 }, br, 1.6f);
        dc->DrawLine({ mx - 4, my + 10.5f }, { mx + 4, my + 10.5f }, br, 1.6f);
    }
    if (g_query.empty()) {
        Text(dc, ModeName(g_mode), tfF, field, br, pf.place);
        if (g_mode >= 1 && g_mode <= 3 && !gg) {  // the mode shortcut, on the right (the Mac's "⌘1"; here Ctrl+1); macOS 27: none
            static IDWriteTextFormat* tfKey = ui::Format(13, DWRITE_FONT_WEIGHT_MEDIUM, false, DWRITE_TEXT_ALIGNMENT_TRAILING);
            wchar_t k[16]; swprintf_s(k, L"Ctrl %d", g_mode);
            float right = gg ? fpw - 56 : (ModePanel() && g_mode == 1) ? W - 60 : fpw - 20;  // Golden Gate: at 38 from the border (the drawing goes 18 to the right)
            if (tfKey) Text(dc, k, tfKey, D2D1::RectF(right - 90, 0, right, FIELD_H), br, pf.place);
        }
    } else {
        float tw = ui::TextWidth(tfF, g_query);
        if (g_selAll) {  // everything selected (Ctrl+A / on reopening)
            br->SetColor(D2D1::ColorF(p.sel.r, p.sel.g, p.sel.b, 0.45f));
            dc->FillRectangle(D2D1::RectF(field.left - 1, FIELD_H / 2 - 17, field.left + tw + 1, FIELD_H / 2 + 17), br);
        }
        Text(dc, g_query, tfF, field, br, pf.text);
        // completes the best result in gray ("saf" → "ari"), like on the Mac
        bool completou = false;
        if (!g_selAll && g_sel >= 0 && g_rows[g_sel].res >= 0) {
            const Result& r = g_res[g_rows[g_sel].res];
            if (r.kind != K_WEB && r.kind != K_CALC && r.kind != K_AI && Lower(r.name).rfind(Lower(g_query), 0) == 0 && r.name.size() > g_query.size()) {
                Text(dc, r.name.substr(g_query.size()), tfF, D2D1::RectF(field.left + tw, 0, field.right, FIELD_H), br, pf.place);
                completou = true;
            }
            else if (r.kind == K_CALC) Text(dc, L" = " + r.name, tfF, D2D1::RectF(field.left + tw, 0, field.right, FIELD_H), br, pf.place);
        }
        // with the rest of the name completed in gray, the Mac does not show the cursor bar between the typed part and the gray (it
        // cut off the name: "nvi|DIA App", 22/11/2026)
        if (g_caretOn && !g_selAll && !completou) {
            br->SetColor(p.sel);
            dc->FillRectangle(D2D1::RectF(field.left + tw + 1, FIELD_H / 2 - 16, field.left + tw + 3, FIELD_H / 2 + 16), br);
        }
    }

    if (ModePanel() && g_query.empty() && g_mode == 1) {  // ⋯ button (grid or list), to the right of the field
        float mr = gg ? fpw - 18 - 30 : W - 20;  // Golden Gate: "⋯" loose, without a circle, centered at 45 from the bar border
        g_moreR = D2D1::RectF(mr - 30, FIELD_H / 2 - 15, mr, FIELD_H / 2 + 15);
        float cx = (g_moreR.left + g_moreR.right) / 2;
        br->SetColor(pf.text2);
        if (!gg) dc->DrawEllipse(D2D1::Ellipse({ cx, FIELD_H / 2 }, 11, 11), br, 1.5f);
        for (int k = -1; k <= 1; k++) dc->FillEllipse(D2D1::Ellipse({ cx + k * 5.f, FIELD_H / 2 }, 1.5f, 1.5f), br);
        if (gg) { g_moreR.left += fx0 + 18; g_moreR.right += fx0 + 18; }  // the click is without the drawing offset
    } else g_moreR = {};
    dc->SetTransform(fieldOld);
    if (H > FIELD_H + 1.5f) {
        br->SetColor(p.sep);
        if (gg) {}  // Golden Gate: bar and panel separate, without a divider
        else if (liquid::On()) dc->FillRectangle(D2D1::RectF(20, FIELD_H, W - 20, FIELD_H + 1), br);  // Tahoe: divider detached from the edges
        else dc->FillRectangle(D2D1::RectF(0, FIELD_H, W, FIELD_H + 1), br);
        float listTop = ListTop();
        Layout();
        // new content (mode changed): enters fading in and rising 10 pt, like on the Mac
        float lin = anim::Ease(std::clamp((float)((anim::Now() - g_listIn) / 240.0), 0.f, 1.f));
        // macOS 27: the panel enters only fading in (~140 ms), without rising
        const float ggIn = gg ? anim::Ease(std::clamp((float)((anim::Now() - g_panelInAt) / 140.0), 0.f, 1.f)) : 1.f;
        D2D1_MATRIX_3X2_F listOld; dc->GetTransform(&listOld);
        const bool listAnim = lin < 0.999f || ggIn < 0.999f;
        if (listAnim) {
            dc->SetTransform(D2D1::Matrix3x2F::Translation(0, gg ? 0.f : (1 - lin) * 10) * listOld);
            dc->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), (gg ? 1.f : lin) * ggIn), nullptr);
        }
        if (HasChips()) {  // Tahoe: filter row (categories / types), faint glass pills
            auto chips = Chips();
            g_chipR.clear();
            float x = PAD + 4, cy = gg ? FIELD_H + GG_GAP + 33 : FIELD_H + 1 + GG_GAP + CHIPS_H / 2;  // macOS 27: center at 33 from the top of the panel
            bool dark = ui::Dark();
            static IDWriteTextFormat* tfChipGG = ui::Format(15, DWRITE_FONT_WEIGHT_NORMAL, false, DWRITE_TEXT_ALIGNMENT_CENTER);
            IDWriteTextFormat* tfC = gg && tfChipGG ? tfChipGG : g_tfChip;
            if (tfC) tfC->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            if (gg) x = 20;  // macOS 27: chips of 26 with text of 15, at 20 from the panel edge
            for (int i = 0; i < (int)chips.size(); i++) {
                float tw = ui::TextWidth(tfC, chips[i]), ch = gg ? 13.f : 12.f;
                D2D1_RECT_F c = D2D1::RectF(x, cy - ch, x + tw + (gg ? 24 : 26), cy + ch);  // pills 24 tall (guide, section 39)
                if (c.right > W - PAD) break;
                bool on = g_chip == i + 1;
                br->SetColor(on ? D2D1::ColorF(p.sel.r, p.sel.g, p.sel.b, 0.85f) : dark ? D2D1::ColorF(1, 1, 1, 0.07f) : D2D1::ColorF(1, 1, 1, 0.38f));
                dc->FillRoundedRectangle(D2D1::RoundedRect(c, ch, ch), br);
                if (!on) liquid::Rim(dc, c, ch, dark, 0.6f);
                Text(dc, chips[i], tfC, c, br, on ? D2D1::ColorF(1, 1, 1, 1) : gg ? p.text : p.text2);
                g_chipR.push_back(c);
                x = c.right + 8;
            }
        }
        dc->PushAxisAlignedClip(D2D1::RectF(0, listTop, W, H - 1), D2D1_ANTIALIAS_MODE_ALIASED);
        // macOS 27: what scrolls fades out in the top 26 of the list (before it cut off sharply, stuck to the chips)
        ID2D1LinearGradientBrush* edgeMask = nullptr;
        if (gg && g_scrollNow > 0.5f) {
            D2D1_GRADIENT_STOP st[2] = { { 0, D2D1::ColorF(0, 0, 0, 0) }, { 1, D2D1::ColorF(0, 0, 0, 1) } };
            ID2D1GradientStopCollection* gs = nullptr;
            if (SUCCEEDED(dc->CreateGradientStopCollection(st, 2, &gs)))
                dc->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({ 0, listTop }, { 0, listTop + 26 }), gs, &edgeMask);
            if (gs) gs->Release();
            if (edgeMask) dc->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), 1, edgeMask), nullptr);
        }
        float oy = listTop - g_scrollNow;
        // highlight that slides between rows
        if (g_sel >= 0 && g_rows[g_sel].type == R_ROW && g_selBot > g_selTop) {
            br->SetColor(gg ? (ui::Dark() ? D2D1::ColorF(1, 1, 1, 0.12f) : D2D1::ColorF(1, 1, 1, 0.30f)) : p.hi);  // Golden Gate: light pill
            float hr = gg ? std::min(22.f, (g_selBot - g_selTop) / 2) : liquid::On() ? std::min(16.f, (g_selBot - g_selTop) / 2) : 9.f;  // Tahoe: capsule highlight
            dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(PAD, g_selTop + oy, W - PAD, g_selBot + oy), hr, hr), br);
        }
        for (int i = 0; i < (int)g_rows.size(); i++) {
            const Row& row = g_rows[i];
            D2D1_RECT_F r = D2D1::RectF(row.r.left, row.r.top + oy, row.r.right, row.r.bottom + oy);
            if (r.bottom < listTop || r.top > H) continue;
            bool s = i == g_sel;
            if (row.type == R_MODE) {  // macOS 27: symbol of 24 at 36 from the border, name of 17 at 70 and the shortcut in gray on the right
                static IDWriteTextFormat* tfM = ui::Format(17, DWRITE_FONT_WEIGHT_NORMAL);
                static IDWriteTextFormat* tfK = ui::Format(17, DWRITE_FONT_WEIGHT_NORMAL, false, DWRITE_TEXT_ALIGNMENT_TRAILING);
                static const wchar_t* names[4] = { L"Aplicativos", L"Arquivos", L"Ações", L"Área de Transferência" };
                static const wchar_t* syms[4] = { L"square.grid.2x2", L"folder", L"slider.horizontal.3", L"rectangle.on.rectangle" };
                float cy = (r.top + r.bottom) / 2, ix = r.left + 24;
                if (g_spHover.x >= r.left && g_spHover.x < r.right && g_spHover.y >= r.top && g_spHover.y < r.bottom) { br->SetColor(D2D1::ColorF(1, 1, 1, 0.10f)); dc->FillRoundedRectangle(D2D1::RoundedRect(r, 14, 14), br); }
                br->SetColor(p.text);
                simbolo::Draw(dc, syms[row.sect], D2D1::RectF(ix - 12, cy - 11, ix + 12, cy + 11), br);
                Text(dc, Tr(names[row.sect]), tfM, D2D1::RectF(r.left + 58, r.top, r.right - 90, r.bottom), br, p.text);
                wchar_t k[16]; swprintf_s(k, L"Ctrl %d", row.sect + 1);
                if (tfK) Text(dc, k, tfK, D2D1::RectF(r.right - 140, r.top, r.right - 28, r.bottom), br, p.text2);
                continue;
            }
            if (row.type == R_HEAD) {
                Text(dc, row.head, g_tfHead, D2D1::RectF(r.left + 10, r.top + 8, r.right - 10, r.bottom), br, p.text2);
                bool open = g_more.count(row.sect) > 0;
                if (row.sect >= 0 && (open || g_canMore.count(row.sect))) {
                    static IDWriteTextFormat* tfMore = ui::Format(12, DWRITE_FONT_WEIGHT_MEDIUM, false, DWRITE_TEXT_ALIGNMENT_TRAILING);
                    Text(dc, Tr(open ? L"Mostrar Menos" : L"Mostrar Mais"), tfMore, D2D1::RectF(r.left + 10, r.top + 8, r.right - 10, r.bottom), br, p.text2);
                }
                continue;
            }
            const Result& res = g_res[row.res];
            if (row.type == R_APP) {  // large icon and the name below (two lines at most)
                if (gg && row.sect == 8) {  // macOS 27: the thin line between the most used and the rest
                    br->SetColor(D2D1::ColorF(1, 1, 1, 0.24f));
                    dc->FillRectangle(D2D1::RectF(18.5f, r.top - 8, W - 18.5f, r.top - 7), br);
                }
                if (g_dragging && i == g_press) continue;  // the dragged one goes on top, at the pointer
                if (auto it = g_cellAt.find(res.target); it != g_cellAt.end())  // sliding to the new place
                    r = D2D1::RectF(it->second.x, it->second.y + oy, it->second.x + (row.r.right - row.r.left), it->second.y + oy + (row.r.bottom - row.r.top));
                bool edit = g_edit && CanArrange();
                if (s && !edit && (!gg || g_keyNav)) { br->SetColor(p.hi); dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(r.left + 6, r.top + 4, r.right - 6, r.bottom - 4), 16, 16), br); }
                float cx = (r.left + r.right) / 2;
                D2D1_RECT_F ir = D2D1::RectF(cx - APP_ICON / 2, r.top + APP_ICON_TOP, cx + APP_ICON / 2, r.top + APP_ICON_TOP + APP_ICON);
                D2D1_MATRIX_3X2_F base; dc->GetTransform(&base);
                if (edit) {  // wobbles about 2 degrees, each at its own pace, like in Launchpad
                    float tt = (float)((anim::Now() - g_editAt) / 1000.0);
                    float ang = 2.0f * std::sin(tt * 6.2832f * 3.4f + i * 1.7f);
                    dc->SetTransform(D2D1::Matrix3x2F::Rotation(ang, { cx, (ir.top + ir.bottom) / 2 }) * base);
                }
                if (!IconFor(dc, res)) RequestIcon(res, 96);
                DrawIcon(dc, br, res, ir, p);
                if (edit) {  // the × in the top-left corner
                    D2D1_POINT_2F xc{ ir.left + 7, ir.top + 7 };
                    br->SetColor(D2D1::ColorF(0.30f, 0.30f, 0.32f, 0.95f));
                    dc->FillEllipse(D2D1::Ellipse(xc, 10, 10), br);
                    br->SetColor(D2D1::ColorF(1, 1, 1, 0.95f));
                    dc->DrawEllipse(D2D1::Ellipse(xc, 10, 10), br, 1.2f);
                    dc->DrawLine({ xc.x - 4, xc.y - 4 }, { xc.x + 4, xc.y + 4 }, br, 1.8f);
                    dc->DrawLine({ xc.x - 4, xc.y + 4 }, { xc.x + 4, xc.y - 4 }, br, 1.8f);
                }
                {
                    static IDWriteTextFormat* tfCellGG = ui::Format(13, DWRITE_FONT_WEIGHT_NORMAL, false, DWRITE_TEXT_ALIGNMENT_CENTER);
                    float nt = gg ? 78.f : APP_NAME_TOP;  // macOS 27: name of 13 with center 47 below the icon center
                    static bool trimmed;
                    if (gg && tfCellGG && !trimmed) {  // a single line, ending in "…" (System Informat…), like in macOS 27
                        trimmed = true;
                        tfCellGG->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                        IDWriteInlineObject* dots = nullptr;
                        ui::dw->CreateEllipsisTrimmingSign(tfCellGG, &dots);
                        DWRITE_TRIMMING tr{ DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
                        tfCellGG->SetTrimming(&tr, dots);
                        if (dots) dots->Release();
                    }
                    Text(dc, res.name, gg && tfCellGG ? tfCellGG : g_tfCell, D2D1::RectF(r.left + 2, r.top + nt, r.right - 2, r.top + nt + 18), br, p.text);
                }
                if (edit) dc->SetTransform(base);
                continue;
            }
            if (row.type == R_ROW && !IconFor(dc, res)) RequestIcon(res, 64);
            if (row.type == R_TILE) {
                ID2D1RoundedRectangleGeometry* clip = nullptr;
                ID2D1Factory* fac = nullptr;
                dc->GetFactory(&fac);  // the geometry must be from the same factory as the GPU context
                if (fac) { fac->CreateRoundedRectangleGeometry(D2D1::RoundedRect(r, 10, 10), &clip); fac->Release(); }
                ID2D1Layer* layer = nullptr;
                dc->CreateLayer(&layer);
                if (clip && layer) dc->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), clip), layer);
                br->SetColor(p.card);
                dc->FillRectangle(r, br);
                DrawIcon(dc, br, res, r, p);
                if (clip && layer) dc->PopLayer();
                if (layer) layer->Release();
                if (clip) clip->Release();
                if (s) { br->SetColor(p.sel); dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(r.left - 1.5f, r.top - 1.5f, r.right + 1.5f, r.bottom + 1.5f), 11.5f, 11.5f), br, 3); }
                continue;
            }
            bool card = row.type == R_CARD;
            if (card) {  // best result card: light background and thin border
                float cr = liquid::On() ? 20.f : 14.f;
                br->SetColor(s ? p.hi : p.card);
                dc->FillRoundedRectangle(D2D1::RoundedRect(r, cr, cr), br);
                if (liquid::On()) liquid::Rim(dc, r, cr, ui::Dark(), 0.7f);
                else {
                br->SetColor(p.sep);
                dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(r.left + 0.5f, r.top + 0.5f, r.right - 0.5f, r.bottom - 0.5f), 13.5f, 13.5f), br, 1);
                }
            }
            if (gg && !card) {  // macOS 27: icon of 36 at 30 from the border, name of 17 at 80 and the type · place in gray of 15 below
                static IDWriteTextFormat* tfT = ui::Format(17, DWRITE_FONT_WEIGHT_NORMAL);
                static IDWriteTextFormat* tfS = ui::Format(15, DWRITE_FONT_WEIGHT_NORMAL);
                float cy2 = (r.top + r.bottom) / 2;
                DrawIcon(dc, br, res, D2D1::RectF(r.left + 18, cy2 - 18, r.left + 54, cy2 + 18), p);
                std::wstring name = res.kind == K_CALC ? res.detail + L" = " + res.name : res.name;
                NameText(dc, name, tfT, D2D1::RectF(r.left + 68, r.top + 11, r.right - 14, r.top + 33), br, p.text);
                const wchar_t* kindName = res.kind == K_APP ? L"Aplicativo" : res.kind == K_FOLDER ? L"Pasta" : res.kind == K_DOC ? L"Documento" :
                                          res.kind == K_IMAGE ? L"Imagem" : res.kind == K_WEB ? L"Pesquisar na Web" : nullptr;
                std::wstring acc = Accessory(res), sub = kindName ? Tr(kindName) : L"";
                if (res.kind == K_WEB) acc.clear();
                if (!acc.empty()) sub += (sub.empty() ? L"" : L" · ") + acc;
                if (!sub.empty()) Text(dc, sub, tfS, D2D1::RectF(r.left + 68, r.top + 33, r.right - 14, r.top + 53), br, p.text2);
                continue;
            }
            float ic = card ? (liquid::On() ? 38.f : 40.f) : 24.f, cy = (r.top + r.bottom) / 2;
            if (card) {  // icon in a circle, like on the Mac card (apps keep their own icon)
                if (res.kind != K_APP) {
                    br->SetColor(p.hi);
                    dc->FillEllipse(D2D1::Ellipse({ r.left + 12 + ic / 2, cy }, ic / 2, ic / 2), br);
                    DrawIcon(dc, br, res, D2D1::RectF(r.left + 12 + 8, cy - ic / 2 + 8, r.left + 12 + ic - 8, cy + ic / 2 - 8), p);
                } else DrawIcon(dc, br, res, D2D1::RectF(r.left + 12, cy - ic / 2, r.left + 12 + ic, cy + ic / 2), p);
            } else DrawIcon(dc, br, res, D2D1::RectF(r.left + 8, cy - ic / 2, r.left + 8 + ic, cy + ic / 2), p);
            std::wstring acc = Accessory(res);
            float accW = acc.empty() ? 0 : std::min(200.f, ui::TextWidth(g_tfSub, acc) + 4);
            float tx = r.left + (card ? 12 + ic + 14 : 8 + ic + 10);
            std::wstring name = res.kind == K_CALC ? res.detail + L" = " + res.name : res.name;
            NameText(dc, name, card ? g_tfTitle : g_tfRow, D2D1::RectF(tx, r.top, r.right - accW - 16, r.bottom), br, p.text);
            if (!acc.empty()) Text(dc, acc, g_tfSub, D2D1::RectF(r.right - accW - 12, r.top, r.right - 12, r.bottom), br, p.text2);
        }
        if (g_dragging && g_press >= 0 && g_press < (int)g_rows.size() && g_rows[g_press].res >= 0) {  // the dragged app, at the pointer
            float k = APP_ICON * 1.12f;
            DrawIcon(dc, br, g_res[g_rows[g_press].res], D2D1::RectF(g_dragPt.x - k / 2, g_dragPt.y - k / 2, g_dragPt.x + k / 2, g_dragPt.y + k / 2), p);
        }
        if (edgeMask) { dc->PopLayer(); edgeMask->Release(); }
        dc->PopAxisAlignedClip();
        if (listAnim) { dc->PopLayer(); dc->SetTransform(listOld); }
    }
    if (!inGlass) {
        dc->PopLayer();
        dc->SetTransform(D2D1::IdentityMatrix());
    }
    br->Release();
    if (inGlass) backdrop::ContentEnd(g_back);
    else ui::GpuEnd(g_s);
    double tp1 = anim::Now();
    struct TimeLog { double t0, &t1; ~TimeLog() { double t2 = anim::Now(); static int n; if (t2 - t0 > 10 && n++ < 60) Log(L"spotlight: quadro lento %.1f ms (desenho %.1f, vidro %.1f)", t2 - t0, t1 - t0, t2 - t1); } } tlog{ tp0, tp1 };
    // the glass follows: same height, opacity and scale
    if (g_glass) {
        // Tahoe: Spotlight is milky glass (white ~80% in light), like the capsule from the macOS 26 captures
        // Tahoe (macOS 26 video): light, milky glass that picks up the background color (the capsule turns bluish over blue)
        // Tahoe: measured on screen (guide, sections 52 and 60): dark 0.19 × background + 0.12 (81% of 0.148); light 0.26 × background
        // + 0.73 (74% of 0.986): macOS 26 Spotlight is almost opaque, the "liquid" stays at the border
        D2D1_COLOR_F tint = gg ? TintaGG() : !liquid::On() ? p.tint : ui::Dark() ? D2D1::ColorF(0.148f, 0.148f, 0.155f, 0.81f) : D2D1::ColorF(0.986f, 0.986f, 0.99f, 0.74f);
        if (compact && backdrop::Real()) {  // each piece with its own lens; the circles leave the capsule (and shrink until they disappear)
            float cw = CapEnd(pw);
            std::vector<backdrop::Piece> pcs;
            if (GooAnimating() && ca > 0.04f) {  // the capsule and the blob in a single piece (vidro::Gosma)
                backdrop::Piece g{ D2D1::RectF(0, 0, W * sc, H * sc), H / 2 * sc };
                g.goo = true; g.cap = D2D1::RectF(0, 0, cw * sc, H * sc); g.capR = H / 2 * sc; g.broken = g_broken;
                for (int i = 0; i < 4; i++) {
                    D2D1_RECT_F c = CircleNow(i, cdx);
                    g.circ.push_back(D2D1::Ellipse({ (c.left + c.right) / 2 * sc, (c.top + c.bottom) / 2 * sc }, (c.right - c.left) / 2 * ca * sc, (c.bottom - c.top) / 2 * ca * sc));
                }
                pcs.push_back(g);
            } else {
                pcs.push_back({ D2D1::RectF(0, 0, cw * sc, H * sc), std::min(SpotR(H), H / 2) * sc });
                if (ca > 0.04f && g_reveal)
                    for (int i = 0; i < 4; i++) {
                        D2D1_RECT_F c = CircleNow(i, cdx);
                        float cx = (c.left + c.right) / 2, cy = (c.top + c.bottom) / 2, hw = (c.right - c.left) / 2 * ca, hh = (c.bottom - c.top) / 2 * ca;
                        pcs.push_back({ D2D1::RectF((cx - hw) * sc, (cy - hh) * sc, (cx + hw) * sc, (cy + hh) * sc), hh * sc });
                    }
            }
            backdrop::SetPieces(g_back, W * sc, H * sc, pcs, tint, 10.f);
        } else if (gg && backdrop::Real()) {  // Golden Gate: the bar and the panel in two glass pieces
            tint = TintaGG();  // dark tint over the heavily blurred background (never transparent)
            const float fpw2 = std::min(W, GG_BAR_W), fx2 = (W - fpw2) / 2;
            std::vector<backdrop::Piece> pcs{ { D2D1::RectF(fx2 * sc, 0, (fx2 + fpw2) * sc, FIELD_H * sc), FIELD_H / 2 * sc } };
            if (H > FIELD_H + 1.5f) pcs.push_back({ D2D1::RectF(0, (FIELD_H + GG_GAP) * sc, W * sc, H * sc), 30 * sc });
            backdrop::SetPieces(g_back, W * sc, H * sc, pcs, tint, 10.f);  // the blur follows the control (minimum same as Tahoe)
        } else if (liquid::On() && backdrop::Real()) {  // Tahoe: light glass behind the text, like macOS 26 Spotlight
            std::vector<backdrop::Piece> pcs{ { D2D1::RectF(0, 0, pw * sc, H * sc), SpotR(H) * sc } };
            backdrop::SetPieces(g_back, W * sc, H * sc, pcs, tint, 10.f);
        } else backdrop::Set(g_back, pw * sc, H * sc, SpotR(H) * sc, tint);


        backdrop::Fade(g_back, fade, scale, W * sc / 2, FIELD_H * sc / 2);
    }
}

// The windows are always at maximum size; what grows and shrinks is the glass clip and the drawing.
RECT PlaceRect() {
    float sc = Sc();
    int wpx = (int)std::lround(W * sc), hpx = (int)std::lround(WIN_H * sc);
    MONITORINFO mi{ sizeof(mi) };
    POINT c; GetCursorPos(&c);
    GetMonitorInfoW(MonitorFromPoint(c, MONITOR_DEFAULTTOPRIMARY), &mi);
    RECT m = mi.rcMonitor;
    // on the Mac (Sequoia) the field sits at ~22% of the screen height; on Tahoe at 30% (guide, section 39); the panel grows downward
    int x = m.left + (m.right - m.left - wpx) / 2, y = m.top + (int)((m.bottom - m.top) * (liquid::On() ? 0.30f : 0.22f));
    if (liquid::Leopard()) { x = m.right - wpx - 2; y = m.top + menubar::Height(); }  // Leopard: descends from the magnifier, at the right end
    else {  // issue #88: at 125% (1080p) the Apps panel went past the free area and landed on the Dock: raise whatever is missing
        RECT wk = mi.rcWork;
        int folga = (int)std::lround(12 * sc);
        if (y + hpx > wk.bottom - folga) y = std::max<int>(wk.top + folga, wk.bottom - folga - hpx);
    }
    return { x, y, x + wpx, y + hpx };
}

// Golden Gate: Spotlight text is always white (MEASURES, part 3). Over a white window the blurred glass
// turns light and the Apps panel names disappeared (issue #26, 22/11/2026). On opening (still hidden), it measures what will
// be behind the panel; light, the dark tint becomes stronger.
float g_fundoLum = 0;
void MedeFundo() {
    g_fundoLum = 0;
    RECT r = PlaceRect();
    r.top += (LONG)std::lround((FIELD_H + GG_GAP) * Sc());
    int w = r.right - r.left, h = r.bottom - r.top;
    if (w <= 0 || h <= 0) return;
    const int BW = 24, BH = 16;
    HDC s = GetDC(nullptr); HDC m = CreateCompatibleDC(s);
    BITMAPINFO bi{}; bi.bmiHeader = { sizeof(BITMAPINFOHEADER), BW, -BH, 1, 32, BI_RGB };
    void* bits = nullptr;
    HBITMAP b = CreateDIBSection(s, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (b && bits) {
        HGDIOBJ o = SelectObject(m, b);
        SetStretchBltMode(m, HALFTONE);
        StretchBlt(m, 0, 0, BW, BH, s, r.left, r.top, w, h, SRCCOPY);
        GdiFlush();
        double soma = 0;
        auto* px = (const BYTE*)bits;
        for (int i = 0; i < BW * BH; i++) soma += (0.0722 * px[i * 4] + 0.7152 * px[i * 4 + 1] + 0.2126 * px[i * 4 + 2]) / 255.0;
        g_fundoLum = (float)(soma / (BW * BH));
        SelectObject(m, o);
    }
    if (b) DeleteObject(b);
    DeleteDC(m); ReleaseDC(nullptr, s);
}

// glass tint in Golden Gate: the measured one (0.09; 0.07; 0.06 at 42%) and, with a light background, up to 78%
D2D1_COLOR_F TintaGG() {
    float a = 0.42f + std::clamp((g_fundoLum - 0.35f) / 0.45f, 0.f, 1.f) * 0.36f;
    return D2D1::ColorF(0.09f, 0.07f, 0.06f, a);
}

void Place() {
    RECT pr = PlaceRect();
    int x = pr.left, y = pr.top, wpx = pr.right - pr.left, hpx = pr.bottom - pr.top;
    SetWindowPos(g_wnd, HWND_TOPMOST, x, y, wpx, hpx, SWP_NOACTIVATE);
    SetWindowPos(g_back, g_wnd, x, y, wpx, hpx, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

// One animation frame: approaches height, highlight and scroll to the targets (exponential damping,
// independent of the monitor refresh rate). Returns true while something is still moving.
bool Step() {
    double now = anim::Now();
    float dt = (float)std::clamp((now - g_lastFrame) / 1000.0, 0.0, 0.05);
    g_lastFrame = now;
    auto ease = [dt](float& v, float target, float tau) {
        float d = target - v;
        if (std::fabs(d) < 0.25f) { v = target; return false; }
        v += d * (1 - std::exp(-dt / tau));
        return true;
    };
    bool moving = false;
    if (liquid::On()) moving |= g_spLuz.Passo(g_spHover.y >= 0 && g_spHover.y < FIELD_H ? g_spHover.x : -1, g_spHover.y >= 0 && g_spHover.y < FIELD_H ? g_spHover.y : -1, dt);
    Layout();
    if (g_edit || !g_cellAt.empty()) {  // Apps wobbling: each cell slides to the new place
        for (auto& row : g_rows) {
            if (row.type != R_APP || row.res < 0) continue;
            const std::wstring& t = g_res[row.res].target;
            auto it = g_cellAt.find(t);
            if (it == g_cellAt.end()) { g_cellAt[t] = { row.r.left, row.r.top }; continue; }
            moving |= ease(it->second.x, row.r.left, 0.07f);
            moving |= ease(it->second.y, row.r.top, 0.07f);
        }
        if (!g_edit && !moving) g_cellAt.clear();
        moving |= g_edit;  // wobbling: the clock keeps running
    }
    {  // the capsule stretches to the panel (or back), along with the height
        float tw = liquid::On() && Compact() && g_reveal ? PillW() : W;  // with no pointer over it, the capsule stays long
        if (g_pill < 0) g_pill = tw;
        moving |= ease(g_pill, tw, 0.055f);
        moving |= now - g_listIn < 260;  // content entering
    }
    float targetH = PanelH();
    float listH = std::max(0.f, targetH - ListTop());
    if (liquid::Golden()) {
        // macOS 27 (video, 5:58.8–5:58.9, frame by frame): the panel does not grow; it appears already at final size, faded and
        // blurred, and becomes sharp in ~140 ms. When changing size (typing), it switches directly
        if (g_h <= FIELD_H + 1.5f && targetH > FIELD_H + 1.5f) g_panelInAt = now + (now - g_openAt < 100 ? 110 : 0);  // on opening, the bar comes first and the list ~110 ms later (video)
        g_h = targetH;
        moving |= now - g_panelInAt < 160;  // (includes the wait before starting)
    } else
    moving |= ease(g_h, targetH, 0.045f);  // grows/shrinks fast, like the Mac one
    // scrolling to show the chosen one (with its header)
    if (g_sel >= 0 && g_sel < (int)g_rows.size()) {
        float top = g_rows[g_sel].r.top, bot = g_rows[g_sel].r.bottom;
        if (g_sel > 0 && g_rows[g_sel - 1].type == R_HEAD) top = g_rows[g_sel - 1].r.top;
        // only when the selection changes (arrows, typing): before it applied every frame and the mouse wheel did not scroll, the
        // list came back by itself to the chosen one (17/11/2026: you could not see the rest of the apps)
        static int shown = -2; static size_t shownRows = 0;
        if (g_sel != shown || g_rows.size() != shownRows) {
            shown = g_sel; shownRows = g_rows.size();
            if (bot - g_scroll > listH - 6) g_scroll = bot - listH + 6;
            if (top - g_scroll < 4) g_scroll = std::max(0.f, top - 4);
        }
        if (g_selTop < 0) { g_selTop = g_rows[g_sel].r.top; g_selBot = g_rows[g_sel].r.bottom; }  // first time: without sliding
        moving |= ease(g_selTop, g_rows[g_sel].r.top, 0.05f);
        moving |= ease(g_selBot, g_rows[g_sel].r.bottom, 0.05f);
    } else g_selTop = g_selBot = -1;
    moving |= ease(g_scrollNow, g_scroll, 0.06f);
    if (g_open) {
        moving |= now - g_openAt < 520;  // the opening spring settles
        if (liquid::On()) moving |= GooAnimating();  // the circles leaving the capsule
    } else if (g_visible) {
        // closing. Before, this branch also caught the OPEN Spotlight without Liquid Glass (Sequoia): the window
        // vanished on the 2nd frame and the frame clock stayed on forever (11/11/2026, VM with liquid_glass=0)
        if (now - g_closeAt >= 160) {  // finished closing
            g_visible = false;
            ShowWindow(g_wnd, SW_HIDE);
            ShowWindow(g_back, SW_HIDE);
            return false;
        }
        moving = true;
    }
    return moving;
}

// open: appears with the Mac curve and grows from 96% to 100% in a brisk spring (overshoots a little and settles);
// close: the way back, faster and accelerating
void Transition(float& fade, float& scale) {
    double now = anim::Now();
    anim::Panel p = g_open ? anim::PanelIn(now - g_openAt) : anim::PanelOut(now - g_closeAt);  // the common spring of the panels
    fade = p.fade; scale = p.scale;
}

void Animate() {  // turns on the frame clock until everything stops
    g_lastFrame = anim::Now();
    ui::FrameClock(g_wnd, WM_SP_FRAME, true);
}

void Refresh() {
    Rebuild();
    Animate();
    Paint();
}

void QueryChanged() {
    g_files.clear();
    g_more.clear();  // new text: the sections return to the summary
    ++g_gen;
    Refresh();
    KillTimer(g_wnd, T_SEARCH);
    if (Fold(g_query).size() >= 2) SetTimer(g_wnd, T_SEARCH, 140, nullptr);  // waits to stop typing
    g_caretOn = true;
    SetTimer(g_wnd, T_CARET, 530, nullptr);
}

// The keyboard must come here: Windows only lets the foreground be changed by whoever received the last
// input; by attaching our thread's input to the front app's for an instant, the change goes through
void Grab(HWND w) {
    HWND fg = GetForegroundWindow();
    DWORD fgThread = fg ? GetWindowThreadProcessId(fg, nullptr) : 0, me = GetCurrentThreadId();
    bool attached = fgThread && fgThread != me && AttachThreadInput(me, fgThread, TRUE);
    SetForegroundWindow(w);
    BringWindowToTop(w);
    SetFocus(w);
    if (attached) AttachThreadInput(me, fgThread, FALSE);
}

Composicao g_comp;  // syllable still being composed at the end of the search (composicao.h)

void Close(bool restore = false) {
    if (!g_open) return;
    if (voz::Ouvindo()) voz::Parar();  // dictation does not continue with Spotlight closed
    g_comp.Cancela(g_wnd, g_query);
    g_open = false;
    menubar::SoundChanged(false);  // the magnifier capsule leaves the bar
    g_edit = g_dragging = false; g_press = -1; g_cellAt.clear();
    KillTimer(g_wnd, T_REGRAB);
    KillTimer(g_wnd, T_FRENTE);
    // closed by Esc or the shortcut: the previous app comes back to the front (otherwise Windows picked another,
    // and Notes vanished behind Chrome)
    if (restore && g_prevFg && IsWindow(g_prevFg) && GetForegroundWindow() == g_wnd) Grab(g_prevFg);
    g_closedAt = GetTickCount(); g_closeAt = anim::Now();
    ++g_gen;
    KillTimer(g_wnd, T_SEARCH);
    KillTimer(g_wnd, T_CARET);
    Animate();  // fades out; Step hides the windows at the end
}

void ShowInFinder(const std::wstring& path) {
    for (auto& a : apps::list)
        if (a.finder) { shell::Abrir(L"open", a.launch.c_str(), (L"\"" + path + L"\"").c_str(), nullptr, SW_SHOWNORMAL); return; }
    shell::Abrir(L"open", L"explorer.exe", (L"/select,\"" + path + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
}

void Open(int row, bool reveal) {
    if (row < 0 || row >= (int)g_rows.size() || g_rows[row].res < 0) return;
    Result r = g_res[g_rows[row].res];
    if (r.kind == K_APP && !reveal) {  // learns: this text leads to this app
        std::wstring q = Fold(g_query);
        while (!q.empty() && q.back() == L' ') q.pop_back();
        std::wstring target = r.target;
        std::thread([target, q] { Learn(target, q); }).detach();
        std::lock_guard<std::mutex> l(g_mu);
        for (auto& a : g_apps) if (a.parsing == target) { a.use += 3; break; }
    }
    // issue #311: an already open app (Claude, single-instance Electron) only asks the foreground for its window; without
    // permission Windows denied it and the foreground went to another app. With Spotlight still in front, any process can.
    AllowSetForegroundWindow(ASFW_ANY);
    Close();
    apps::EsperaAbrir();  // the open app stays in front when Spotlight disappears (issue #268)
    switch (r.kind) {
    case K_APP: {
        std::wstring target = L"shell:AppsFolder\\" + r.target;
        if (!reveal && r.target.size() > 4 && r.target.find(L":\\") != std::wstring::npos && !_wcsicmp(r.target.c_str() + r.target.size() - 4, L".exe")) {
            // our apps (and others via .exe): directly
            if (!_wcsicmp(r.target.c_str() + r.target.size() - wcslen(EXE_SETTINGS), EXE_SETTINGS)) shell::OpenSettings(L"");
            else shell::Abrir(L"open", r.target.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            break;
        }
        if (reveal && r.target.find(L":\\") != std::wstring::npos) { ShowInFinder(r.target); break; }  // app with .exe
        if (shell::OpenCalculator(target)) break;  // the Windows Calculator: opens ours
        if (apps::LaunchNoOcclusion(target)) break;
        if (apps::ActivatePackaged(target)) break;  // Windows Security, ChatGPT...: without Explorer, only via the activator
        PIDLIST_ABSOLUTE pidl = nullptr;
        if (SUCCEEDED(SHParseDisplayName(target.c_str(), nullptr, &pidl, 0, nullptr))) {
            SHELLEXECUTEINFOW se{ sizeof(se) };
            se.fMask = SEE_MASK_IDLIST; se.lpIDList = pidl; se.nShow = SW_SHOWNORMAL;
            std::wstring pasta = shell::PastaDoApp(target);  // games that only open from their own folder (issue #38)
            if (!pasta.empty()) se.lpDirectory = pasta.c_str();
            ShellExecuteExW(&se);
            CoTaskMemFree(pidl);
        }
        break;
    }
    case K_SETTING: if (EhWin(r.target)) AbreWin(r.target); else shell::OpenSettings(r.target); break;
    case K_CALC:
        if (OpenClipboard(g_wnd)) {
            EmptyClipboard();
            size_t n = (r.name.size() + 1) * sizeof(wchar_t);
            if (HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, n)) { memcpy(GlobalLock(g), r.name.c_str(), n); GlobalUnlock(g); SetClipboardData(CF_UNICODETEXT, g); }
            CloseClipboard();
        }
        break;
    case K_AI: siri::Perguntar(r.target); break;
    case K_WEB: {
        std::wstring u = L"https://www.google.com/search?q=";
        for (wchar_t c : r.target) {
            if (iswalnum(c) && c < 128) u += c;
            else if (c == L' ') u += L'+';
            else {  // UTF-8 with %XX
                char b[8]; int n = WideCharToMultiByte(CP_UTF8, 0, &c, 1, b, 8, nullptr, nullptr);
                for (int i = 0; i < n; i++) { wchar_t h[4]; swprintf_s(h, L"%%%02X", (unsigned char)b[i]); u += h; }
            }
        }
        shell::Abrir(L"open", u.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        break;
    }
    default:
        if (reveal) ShowInFinder(r.target);
        else if (!AbrirNoAppMac(r.target)) shell::Abrir(L"open", r.target.c_str(), nullptr, r.detail.c_str(), SW_SHOWNORMAL);
        break;
    }
    Log(L"spotlight: %ls %ls", reveal ? L"mostrando" : L"abrindo", r.name.c_str());
}

// On-disk path of the row's result (file, folder, app with .exe/.lnk); empty = not a file
std::wstring RowPath(int i) {
    if (i < 0 || i >= (int)g_rows.size() || g_rows[i].res < 0) return {};
    const Result& r = g_res[g_rows[i].res];
    if (r.kind != K_APP && !(r.kind >= K_DOC && r.kind <= K_OTHER)) return {};
    if (r.target.find(L":\\") == std::wstring::npos) return {};
    if (GetFileAttributesW(r.target.c_str()) == INVALID_FILE_ATTRIBUTES) return {};
    return r.target;
}

// Drags the row's file out (Finder, Desktop, another app). Dropping copies, like in Mac Spotlight.
void StartFileDrag(HWND h, int row) {
    std::wstring path = RowPath(row);
    if (path.empty()) return;
    IDataObject* d = nullptr;
    if (FAILED(ctxmenu::GetUIObject(h, { path }, IID_IDataObject, (void**)&d)) || !d) return;
    // the drag image: the file icon
    IDragSourceHelper* helper = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_DragDropHelper, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&helper)))) {
        HBITMAP hb = nullptr;
        IShellItemImageFactory* f = nullptr;
        if (SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&f)))) {
            f->GetImage({ 64, 64 }, SIIGBF_BIGGERSIZEOK, &hb);
            f->Release();
        }
        if (hb) {
            SHDRAGIMAGE di{};
            BITMAP bm{}; GetObjectW(hb, sizeof(bm), &bm);
            di.sizeDragImage = { bm.bmWidth, std::abs(bm.bmHeight) };
            di.ptOffset = { bm.bmWidth / 2, std::abs(bm.bmHeight) / 2 };
            di.hbmpDragImage = hb;  // the helper becomes the owner of the bitmap
            di.crColorKey = CLR_NONE;
            if (FAILED(helper->InitializeFromBitmap(&di, d))) DeleteObject(hb);
        }
        helper->Release();
    }
    if (GetCapture() == h) ReleaseCapture();
    g_fpress = -1;
    g_fileDrag = true;
    DWORD eff = 0;
    HRESULT hr = SHDoDragDrop(h, d, nullptr, DROPEFFECT_COPY | DROPEFFECT_LINK, &eff);
    g_fileDrag = false;
    d->Release();
    Log(L"spotlight: arrastou %ls → 0x%08X efeito %lu", path.c_str(), (unsigned)hr, eff);
    if (hr == DRAGDROP_S_DROP && eff != DROPEFFECT_NONE) Close(false);  // dropped somewhere: leaves the front
    else if (GetForegroundWindow() != h) Close(false);
}

void Move(int dir) {
    if (g_rows.empty()) return;
    int i = g_sel;
    for (int n = 0; n < (int)g_rows.size(); n++) {
        i += dir;
        if (i < 0 || i >= (int)g_rows.size()) return;
        if (g_rows[i].res >= 0) { g_sel = i; Animate(); Paint(); return; }
    }
}

void Paste() {
    if (!OpenClipboard(g_wnd)) return;
    if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
        if (auto* s = (const wchar_t*)GlobalLock(h)) {
            std::wstring t = s;
            GlobalUnlock(h);
            for (auto& c : t) if (c == L'\r' || c == L'\n' || c == L'\t') c = L' ';
            if (g_selAll) { g_query.clear(); g_selAll = false; }
            g_query += t.substr(0, 200);
        }
    }
    CloseClipboard();
    QueryChanged();
}

D2D1_POINT_2F Pt(LPARAM l) { float sc = Sc(); return { (short)LOWORD(l) / sc, (short)HIWORD(l) / sc }; }

int RowAt(D2D1_POINT_2F p) {  // row/thumbnail under the point (window coordinates)
    if (p.y <= ListTop()) return -1;
    float y = p.y - ListTop() + g_scroll;
    for (int i = 0; i < (int)g_rows.size(); i++) {
        auto& r = g_rows[i].r;
        if (g_rows[i].res >= 0 && p.x >= r.left && p.x < r.right && y >= r.top && y < r.bottom) return i;
    }
    return -1;
}

void StartEdit() {
    g_edit = true;
    g_editAt = anim::Now();
    g_sel = -1;
    Animate();
    Paint();
}
void EndEdit() {
    g_edit = false;
    Animate();
    Paint();
}
void SaveOrder() {  // the current order (all apps not removed)
    std::vector<std::wstring> v;
    for (auto& row : g_rows) if (row.type == R_APP && row.res >= 0 && row.sect != 7) v.push_back(g_res[row.res].name);  // without the most-used row
    shell::SetSetting(L"apps_ordem", JoinBar(v));
    Log(L"spotlight: ordem dos apps guardada (%zu)", v.size());
}
void RebuildKeep() {  // rebuilds the list without returning the scroll to the top
    float sc = g_scroll;
    Rebuild();
    g_scroll = sc; g_scrollNow = sc;
    if (g_edit) g_sel = -1;
    Animate();
    Paint();
}
void HideApp(int row) {
    std::wstring name = g_res[g_rows[row].res].name;
    auto hid = SplitBar(shell::Setting(L"launchpad_ocultos", L""));
    hid.push_back(name);
    shell::SetSetting(L"launchpad_ocultos", JoinBar(hid));
    Log(L"spotlight: \"%ls\" tirado do painel Apps", name.c_str());
    RebuildKeep();
}
void AppsMenu(HWND h, LPARAM l) {
    auto mi = [](const std::wstring& t, int id, bool dis = false) { ctxmenu::Item i; i.label = t; i.id = id; i.disabled = dis; return i; };
    std::vector<ctxmenu::Item> items;
    items.push_back(mi(Tr(g_edit ? L"Concluir Edição" : L"Editar Apps"), 1, !g_edit && !CanArrange()));
    items.push_back(mi(Tr(L"Organizar por Nome"), 2, shell::Setting(L"apps_ordem", L"").empty()));
    bool semSis = shell::Setting(L"launchpad_sem_sistema", L"1") == L"1";
    ctxmenu::Item sys = mi(Tr(L"Ocultar Apps do Sistema"), 3);  // Control Panel, Character Map, Windows Tools...
    sys.checked = semSis;
    items.push_back(sys);
    auto hid = SplitBar(shell::Setting(L"launchpad_ocultos", L""));
    if (!hid.empty()) {
        ctxmenu::Item sub = mi(Tr(L"Trazer de Volta"), 0);
        for (int k = 0; k < (int)hid.size() && k < 40; k++) sub.sub.push_back(mi(hid[k], 100 + k));
        ctxmenu::Item sep; sep.separator = true; sub.sub.push_back(sep);
        sub.sub.push_back(mi(Tr(L"Trazer Todos"), 99));
        items.push_back(sub);
    }
    POINT sp{ (short)LOWORD(l), (short)HIWORD(l) };
    ClientToScreen(h, &sp);
    int id = ctxmenu::ShowItems(h, sp, items);
    if (id == 1) { if (g_edit) EndEdit(); else StartEdit(); }
    else if (id == 2) { shell::SetSetting(L"apps_ordem", L""); RebuildKeep(); }
    else if (id == 3) { shell::SetSetting(L"launchpad_sem_sistema", semSis ? L"0" : L"1"); RebuildKeep(); }
    else if (id == 99) { shell::SetSetting(L"launchpad_ocultos", L""); RebuildKeep(); }
    else if (id >= 100 && id - 100 < (int)hid.size()) {
        hid.erase(hid.begin() + (id - 100));
        shell::SetSetting(L"launchpad_ocultos", JoinBar(hid));
        RebuildKeep();
    }
}

LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_INITMENUPOPUP || m == WM_DRAWITEM || m == WM_MEASUREITEM || m == WM_MENUCHAR) {  // extension submenus (Open with, Send to)
        LRESULT res = 0;
        if (ctxmenu::ForwardOwnerMsg(m, w, l, &res)) return res;
    }
    switch (m) {
    case WM_PAINT: { PAINTSTRUCT ps; BeginPaint(h, &ps); EndPaint(h, &ps); Paint(); return 0; }
    case WM_SP_APPS: if (g_open && (!g_query.empty() || ModePanel())) Refresh(); return 0;
    case WM_SP_ICON:  // icons arrive in droves (the app grid): one repaint for several
        SetTimer(h, T_ICONS, 24, nullptr);
        return 0;
    case WM_SP_FRAME:
        ui::FrameAck(h, WM_SP_FRAME);  // no frame queue: what you type does not wait behind them
        if (!Step()) ui::FrameClock(h, WM_SP_FRAME, false);
        Paint();
        return 0;
    case WM_SP_FILES: {
        auto* v = (std::vector<Result>*)l;
        if ((int)w == g_gen && g_open) {
            // keeps the chosen item if it is still in the list
            std::wstring keep = g_sel >= 0 && g_rows[g_sel].res >= 0 ? IconKey(g_res[g_rows[g_sel].res]) : L"";
            bool moved = g_sel >= 0 && g_rows[g_sel].res >= 0 && g_rows[g_sel].res != 0;
            g_files = std::move(*v);
            Rebuild();
            if (moved) for (int i = 0; i < (int)g_rows.size(); i++) if (g_rows[i].res >= 0 && IconKey(g_res[g_rows[i].res]) == keep) { g_sel = i; break; }
            Animate();
            Paint();
        }
        delete v;
        return 0;
    }
    case WM_SP_SUGG: {
        auto* v = (std::pair<std::wstring, std::vector<std::wstring>>*)l;
        if ((int)w == g_gen && g_open) {
            std::wstring keep = g_sel >= 0 && g_rows[g_sel].res >= 0 ? IconKey(g_res[g_rows[g_sel].res]) : L"";
            bool moved = g_sel >= 0 && g_rows[g_sel].res >= 0 && g_rows[g_sel].res != 0;
            g_suggFor = v->first;
            g_sugg = std::move(v->second);
            Rebuild();
            if (moved) for (int i = 0; i < (int)g_rows.size(); i++) if (g_rows[i].res >= 0 && IconKey(g_res[g_rows[i].res]) == keep) { g_sel = i; break; }
            Animate();
            Paint();
        }
        delete v;
        return 0;
    }
    case WM_SP_VOZ: {  // voz.cpp: the text while speaking and the final one become the search; a warning becomes the search too (in gray it does not work)
        std::unique_ptr<std::wstring> t((std::wstring*)l);
        if (!g_open) return 0;
        if (w == voz::V_PARCIAL || w == voz::V_FINAL) {
            if (!t->empty() || w == voz::V_FINAL) {
                if (!t->empty()) { g_query = *t; g_selAll = false; QueryChanged(); }
            }
            if (w == voz::V_FINAL) KillTimer(h, T_VOZ);
        } else {
            KillTimer(h, T_VOZ);
            Log(L"spotlight: ditado: %ls", t->c_str());
            MessageBeep(MB_ICONWARNING);
            g_query = *t; g_selAll = true; QueryChanged();  // the warning appears in the field, all selected (typing replaces)
        }
        Paint();
        return 0;
    }
    case WM_TIMER:
        if (w == T_SEARCH) {
            KillTimer(h, T_SEARCH);
            std::wstring q = g_query;
            while (!q.empty() && q.back() == L' ') q.pop_back();
            int gen = g_gen;
            std::thread(SearchFiles, gen, q).detach();
            if (!q.empty() && shell::Setting(L"spotlight_google", L"1") == L"1") std::thread(FetchSuggestions, gen, q).detach();
        } else if (w == T_CARET) { g_caretOn = !g_caretOn; Paint(); }
        else if (w == T_VOZ) { if (!voz::Ouvindo()) KillTimer(h, T_VOZ); Paint(); }  // the microphone pulsing
        else if (w == T_REGRAB) { KillTimer(h, T_REGRAB); if (g_open) Grab(h); }
        else if (w == T_FRENTE) {
            if (!g_open) { KillTimer(h, T_FRENTE); return 0; }
            HWND fg = GetForegroundWindow();
            DWORD pid = 0; if (fg) GetWindowThreadProcessId(fg, &pid);
            if (fg && fg != h && pid && pid != GetCurrentProcessId() && !g_fileDrag && anim::Now() - g_openAt > 1500) {
                wchar_t cls[64] = {}; GetClassNameW(fg, cls, 64);
                Log(L"spotlight: outra janela na frente (%ls) sem tirar o foco, fechando", cls);
                Close();
            }
        }
        else if (w == T_ICONS) { KillTimer(h, T_ICONS); Paint(); }
        else if (w == T_HOLD) {  // held an app: the grid wobbles (like in Launchpad)
            KillTimer(h, T_HOLD);
            if (g_press >= 0 && !g_edit && CanArrange()) StartEdit();
        }
        return 0;
    case WM_IME_SETCONTEXT: l &= ~ISC_SHOWUICOMPOSITIONWINDOW; break;  // the composition appears in the field itself
    case WM_IME_STARTCOMPOSITION: case WM_IME_COMPOSITION: case WM_IME_ENDCOMPOSITION: {
        bool mudou = false;
        if (g_selAll && m == WM_IME_STARTCOMPOSITION) { g_query.clear(); g_selAll = false; mudou = true; }
        if (!g_comp.Trata(h, m, l, g_query, mudou)) break;
        if (g_query.size() > 200) g_query.resize(200);
        if (mudou) QueryChanged();
        return 0;
    }
    case WM_CHAR: {
        wchar_t c = (wchar_t)w;
        if (c < 32 || c == 127) return 0;  // Backspace, Enter, Esc and Ctrl+letter come via WM_KEYDOWN
        if (g_selAll) { g_query.clear(); g_selAll = false; }
        if (g_query.size() < 200) g_query += c;
        QueryChanged();
        return 0;
    }
    case WM_KEYDOWN: {
        bool ctrl = GetKeyState(VK_CONTROL) < 0;
        switch (w) {
        case VK_ESCAPE:
            if (g_edit) { EndEdit(); return 0; }
            if (!g_query.empty()) { g_query.clear(); g_selAll = false; QueryChanged(); }
            else if (g_mode) { g_mode = 0; g_chip = 0; Refresh(); return 0; }  // Esc: leaves the circle mode before closing

            else Close(true);
            return 0;
        case VK_RETURN: Open(g_sel, ctrl); return 0;
        case '1': case '2': case '3': case '4':  // Mac ⌘1–⌘4: Apps, Files, Actions, Clipboard
            if (ctrl) {
                if (w == '4') { Close(); INPUT in[4]{}; for (auto& x : in) x.type = INPUT_KEYBOARD;
                    in[0].ki.wVk = VK_LWIN; in[1].ki.wVk = 'V'; in[2].ki.wVk = 'V'; in[2].ki.dwFlags = KEYEVENTF_KEYUP; in[3].ki.wVk = VK_LWIN; in[3].ki.dwFlags = KEYEVENTF_KEYUP;
                    SendInput(4, in, sizeof(INPUT)); return 0; }
                g_mode = (int)(w - '0'); g_chip = 0; g_scroll = 0; g_query.clear(); ModeChanged(); Refresh();
                return 0;
            }
            break;
        case 'Y':  // Mac ⌘Y: Quick Look of the chosen file
            if (ctrl && g_sel >= 0 && g_sel < (int)g_rows.size() && g_rows[g_sel].res >= 0) {
                const Result& r = g_res[g_rows[g_sel].res];
                if (r.kind == K_DOC || r.kind == K_IMAGE || r.kind == K_MEDIA || r.kind == K_OTHER) quicklook::Toggle(r.target);
                return 0;
            }
            break;
        case VK_UP: case VK_DOWN: {  // in the thumbnails, up/down skips the entire row
            g_keyNav = true;
            int dir = w == VK_UP ? -1 : 1;
            if (g_sel >= 0 && g_rows[g_sel].type == R_APP) {  // app grid: the same column in the row above/below
                int i = g_sel + dir * 5;
                if (i >= 0 && i < (int)g_rows.size() && g_rows[i].type == R_APP) { g_sel = i; Animate(); Paint(); }
                return 0;
            }
            if (g_sel >= 0 && g_rows[g_sel].type == R_TILE) {
                int i = g_sel;
                while (i + dir >= 0 && i + dir < (int)g_rows.size() && g_rows[i + dir].type == R_TILE && g_rows[i + dir].r.top == g_rows[g_sel].r.top) i += dir;
                g_sel = i;
            }
            Move(dir);
            return 0;
        }
        case VK_LEFT: case VK_RIGHT:  // between the thumbnails
            g_keyNav = true;
            if (g_sel >= 0 && (g_rows[g_sel].type == R_TILE || g_rows[g_sel].type == R_APP)) {
                int i = g_sel + (w == VK_LEFT ? -1 : 1);
                if (i >= 0 && i < (int)g_rows.size() && g_rows[i].type == g_rows[g_sel].type) { g_sel = i; Animate(); Paint(); }
            }
            return 0;
        case VK_BACK:
            if (g_selAll) { g_query.clear(); g_selAll = false; }
            else if (ctrl) {  // deletes the word
                while (!g_query.empty() && g_query.back() == L' ') g_query.pop_back();
                while (!g_query.empty() && g_query.back() != L' ') g_query.pop_back();
            } else if (!g_query.empty()) g_query.pop_back();
            QueryChanged();
            return 0;
        case 'A': if (ctrl && !g_query.empty()) { g_selAll = true; Paint(); } return 0;
        case 'V': if (ctrl) Paste(); return 0;
        case 'C':
            if (ctrl && g_selAll && OpenClipboard(h)) {
                EmptyClipboard();
                size_t n = (g_query.size() + 1) * sizeof(wchar_t);
                if (HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, n)) { memcpy(GlobalLock(g), g_query.c_str(), n); GlobalUnlock(g); SetClipboardData(CF_UNICODETEXT, g); }
                CloseClipboard();
            }
            return 0;
        }
        return 0;
    }
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK: {
        if (Compact() && g_reveal) {  // Tahoe: the circles beside the capsule
            auto pt = Pt(l);
            for (int i = 0; i < 4; i++) {
                auto c = CircleRect(i);
                if (pt.x < c.left || pt.x >= c.right || pt.y >= FIELD_H) continue;
                if (i == 0) { g_mode = 1; g_chip = 0; g_scroll = 0; ModeChanged(); Refresh(); return 0; }  // Apps: the app grid
                if (i == 3) {  // Clipboard: the Windows history (Win+V)
                    Close();
                    INPUT in[4]{};
                    for (auto& x : in) x.type = INPUT_KEYBOARD;
                    in[0].ki.wVk = VK_LWIN; in[1].ki.wVk = 'V'; in[2].ki.wVk = 'V'; in[2].ki.dwFlags = KEYEVENTF_KEYUP;
                    in[3].ki.wVk = VK_LWIN; in[3].ki.dwFlags = KEYEVENTF_KEYUP;
                    SendInput(4, in, sizeof(INPUT));
                    return 0;
                }
                g_mode = i == 1 ? 2 : 3;
                g_chip = 0; g_scroll = 0;
                ModeChanged();
                Refresh();
                return 0;
            }
            if (pt.x >= PillW() && pt.y < FIELD_H) return 0;  // between the circles
        }
        if (Pt(l).y > g_h) { Close(); return 0; }  // below the panel (the window is larger than it): closes, like clicking outside
        {
            auto pt = Pt(l);
            auto in = [&](D2D1_RECT_F r) { return pt.x >= r.left && pt.x < r.right && pt.y >= r.top && pt.y < r.bottom; };
            if (g_moreR.right > g_moreR.left && in(g_moreR)) { g_appsList = !g_appsList; g_scroll = 0; ModeChanged(); Refresh(); return 0; }  // grid ↔ list
            if (g_micR.right > g_micR.left && in(g_micR)) {  // the microphone: dictates the search (again: stops)
                if (voz::Ouvindo()) { voz::Parar(); KillTimer(h, T_VOZ); }
                else { voz::Ouvir(h, WM_SP_VOZ); SetTimer(h, T_VOZ, 50, nullptr); }
                Paint();
                return 0;
            }
            if (HasChips() && pt.y > FIELD_H && pt.y < ListTop()) {  // filters
                for (int c = 0; c < (int)g_chipR.size(); c++)
                    if (in(g_chipR[c])) { g_chip = g_chip == c + 1 ? 0 : c + 1; g_scroll = 0; ModeChanged(); Refresh(); return 0; }
                return 0;
            }
        }
        {   // "Show More" / "Show Less" on the right of the section header
            auto pt = Pt(l);
            float y = pt.y - ListTop() + g_scroll;
            if (pt.y > ListTop())
                for (auto& row : g_rows) {
                    if (row.type != R_HEAD || row.sect < 0 || y < row.r.top || y >= row.r.bottom || pt.x < row.r.right - 140) continue;
                    if (g_more.count(row.sect)) g_more.erase(row.sect);
                    else if (g_canMore.count(row.sect)) g_more.insert(row.sect);
                    else break;
                    Refresh();
                    return 0;
                }
        }
        int i = RowAt(Pt(l));
        if (i < 0) { if (g_edit) EndEdit(); return 0; }  // clicking the empty area ends editing
        if (g_rows[i].type == R_MODE) {  // macOS 27: the mode row enters it (Clipboard: Win+V)
            int k = g_rows[i].sect;
            if (k == 3) {
                Close();
                INPUT in[4]{};
                for (auto& x : in) x.type = INPUT_KEYBOARD;
                in[0].ki.wVk = VK_LWIN; in[1].ki.wVk = 'V'; in[2].ki.wVk = 'V'; in[2].ki.dwFlags = KEYEVENTF_KEYUP;
                in[3].ki.wVk = VK_LWIN; in[3].ki.dwFlags = KEYEVENTF_KEYUP;
                SendInput(4, in, sizeof(INPUT));
                return 0;
            }
            g_mode = k + 1; g_chip = 0; g_scroll = 0; ModeChanged(); Refresh();
            return 0;
        }
        if (g_rows[i].type == R_APP && CanArrange()) {
            g_press = i; g_dragging = false; g_downPt = Pt(l); g_pressWasSel = i == g_sel;
            SetCapture(h);
            if (g_edit) return 0;  // the × is on release
            if (m == WM_LBUTTONDBLCLK) { ReleaseCapture(); g_press = -1; Open(i, GetKeyState(VK_CONTROL) < 0); return 0; }
            SetTimer(h, T_HOLD, 550, nullptr);
            if (g_sel != i) { g_sel = i; Paint(); }
            return 0;
        }
        if (!RowPath(i).empty()) {  // file: hold and drag takes it out; the second click opens on release
            if (m == WM_LBUTTONDBLCLK) { Open(i, GetKeyState(VK_CONTROL) < 0); return 0; }
            g_fpress = i; g_downPt = Pt(l); g_pressWasSel = i == g_sel;
            SetCapture(h);
            if (g_sel != i) { g_sel = i; Paint(); }
            return 0;
        }
        if (m == WM_LBUTTONDBLCLK || i == g_sel) Open(i, GetKeyState(VK_CONTROL) < 0);  // the first click selects, the second opens
        else { g_sel = i; Paint(); }
        return 0;
    }
    case WM_MOUSEMOVE: {
        if (liquid::On() && g_open) {  // the glow of the circle under the pointer follows the mouse
            D2D1_POINT_2F np = Pt(l);
            bool was = g_spHover.y >= 0 && g_spHover.y < FIELD_H, now = np.y < FIELD_H;
            g_spHover = np;
            if ((was || now) && g_reveal && !GooAnimating()) Animate();  // the light chases the pointer (Step)
        }
        if (liquid::On() && g_open && !g_reveal && g_query.empty() && g_mode == 0 && Pt(l).y < FIELD_H + 8) {
            // Tahoe: the pointer over the capsule releases the circles (the goo)
            g_reveal = true;
            g_revealAt = anim::Now();
            g_broken = 0;
            g_pill = PillW();
            Animate();
        }
        if (g_fpress >= 0) {
            if (!(w & MK_LBUTTON)) { g_fpress = -1; if (GetCapture() == h) ReleaseCapture(); return 0; }
            auto q = Pt(l);
            if (std::hypot(q.x - g_downPt.x, q.y - g_downPt.y) >= 6) StartFileDrag(h, g_fpress);
            return 0;
        }
        if (g_press < 0 || !(w & MK_LBUTTON)) return 0;
        auto p = Pt(l);
        if (!g_dragging && std::hypot(p.x - g_downPt.x, p.y - g_downPt.y) < 6) return 0;
        if (!g_dragging) {  // dragging already enters editing (like on the Mac)
            g_dragging = true;
            KillTimer(h, T_HOLD);
            if (!g_edit) StartEdit();
        }
        g_dragPt = p;
        float listH = PanelH() - ListTop();  // near the top/bottom edge: scrolls
        if (p.y < ListTop() + 24) g_scroll = std::max(0.f, g_scroll - 14);
        else if (p.y > ListTop() + listH - 24) g_scroll = std::min(std::max(0.f, ListHeight() - listH), g_scroll + 14);
        float y = p.y - ListTop() + g_scroll;
        int t = -1; float best = 1e18f;
        for (int k = 0; k < (int)g_rows.size(); k++) {
            if (g_rows[k].type != R_APP) continue;
            float cx = (g_rows[k].r.left + g_rows[k].r.right) / 2, cy = (g_rows[k].r.top + g_rows[k].r.bottom) / 2;
            float d = (p.x - cx) * (p.x - cx) + (y - cy) * (y - cy);
            if (d < best) { best = d; t = k; }
        }
        if (t >= 0 && t != g_press && g_press < (int)g_rows.size()) {
            Row moved = g_rows[g_press];
            g_rows.erase(g_rows.begin() + g_press);
            g_rows.insert(g_rows.begin() + t, moved);
            g_press = t;
        }
        Animate();
        Paint();
        return 0;
    }
    case WM_LBUTTONUP: {
        if (g_fpress >= 0) {
            int i = g_fpress; g_fpress = -1;
            if (GetCapture() == h) ReleaseCapture();
            if (RowAt(Pt(l)) == i && g_pressWasSel) Open(i, GetKeyState(VK_CONTROL) < 0);  // the second click opens
            return 0;
        }
        if (g_press < 0) return 0;
        KillTimer(h, T_HOLD);
        if (GetCapture() == h) ReleaseCapture();
        int i = g_press; g_press = -1;
        if (g_dragging) {
            g_dragging = false;
            SaveOrder();
            Animate();
            Paint();
            return 0;
        }
        auto p = Pt(l);
        if (g_edit) {  // the ×: removes the app from the panel
            if (i < (int)g_rows.size() && g_rows[i].res >= 0) {
                float cx = (g_rows[i].r.left + g_rows[i].r.right) / 2;
                float xx = cx - APP_ICON / 2 + 7, xy = g_rows[i].r.top + APP_ICON_TOP + 7, y = p.y - ListTop() + g_scroll;
                if ((p.x - xx) * (p.x - xx) + (y - xy) * (y - xy) <= 14 * 14) HideApp(i);
            }
            return 0;
        }
        if (RowAt(p) == i && g_pressWasSel) Open(i, GetKeyState(VK_CONTROL) < 0);  // the second click opens
        return 0;
    }
    case WM_RBUTTONUP: {
        int i = RowAt(Pt(l));
        if ((i < 0 || g_rows[i].res < 0) && g_mode == 1 && Fold(g_query).empty()) { AppsMenu(h, l); return 0; }  // Apps panel background
        if (i < 0 || g_rows[i].res < 0) return 0;
        g_sel = i; Animate(); Paint();
        const Result r = g_res[g_rows[i].res];
        std::wstring folder, path;
        if (r.kind == K_APP) {
            if (r.target.find(L":\\") != std::wstring::npos) { path = r.target; folder = path.substr(0, path.find_last_of(L'\\')); }
            else { folder = L"shell:AppsFolder"; path = folder + L"\\" + r.target; }  // app from the Start list (Store or shortcut)
        } else if (r.kind >= K_DOC && r.kind <= K_OTHER && r.target.find(L":\\") != std::wstring::npos) {
            path = r.target;
            size_t s = path.find_last_of(L'\\');
            folder = s == std::wstring::npos ? path : path.substr(0, s);
            if (folder.size() == 2) folder += L'\\';  // C:
        } else return 0;  // account, Google, settings: no menu
        POINT sp{ (short)LOWORD(l), (short)HIWORD(l) };
        ClientToScreen(h, &sp);
        // "Show in Finder" (open the file's location), like in the Mac Spotlight menu
        bool onDisk = path.find(L":\\") != std::wstring::npos;
        std::vector<ctxmenu::Item> extra;
        if (onDisk) extra.push_back({ Tr(L"Mostrar no Finder"), 1, false, false, false, L"Ctrl+Enter", {}, 0xE838 });
        if (r.kind == K_APP && g_mode == 1) extra.push_back({ Tr(L"Ocultar do Launchpad"), 2, false, false, false, L"", {}, 0xED1A });  // Apps panel
        if (!extra.empty()) ctxmenu::ExtraNext(extra);
        auto res = ctxmenu::Show(h, sp, folder, { path }, GetKeyState(VK_SHIFT) < 0);
        ctxmenu::ExtraNext({});
        Log(L"spotlight: menu de %ls%ls", path.c_str(), res.chosen ? L" (comando escolhido)" : L"");
        if (res.extra == 1) { Open(i, true); return 0; }
        if (res.extra == 2) { HideApp(i); return 0; }
        if (res.chosen) Close();
        return 0;
    }
    case WM_CONTEXTMENU: return 0;
    case WM_MOUSEWHEEL: {
        float listH = PanelH() - ListTop();
        g_scroll = std::clamp(g_scroll - GET_WHEEL_DELTA_WPARAM(w) / 120.f * ROW_H * 2, 0.f, std::max(0.f, ListHeight() - listH));
        Animate();
        return 0;
    }
    case WM_SP_FORA:  // click on the wallpaper: not always removes the focus (Explorer desktop underneath), and Spotlight stayed open
        if (g_open && !g_fileDrag) { Log(L"spotlight: clique na mesa, fechando"); Close(); }
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(w) == WA_INACTIVE && g_fileDrag) return 0;  // dragging a file out: StartFileDrag decides
        if (LOWORD(w) == WA_INACTIVE) {
            HWND to = (HWND)l; if (!to) to = GetForegroundWindow();
            wchar_t cls[64] = {}, exe[MAX_PATH] = {}; DWORD pid = 0, n = MAX_PATH;
            if (to) { GetClassNameW(to, cls, 64); GetWindowThreadProcessId(to, &pid); }
            if (HANDLE ph = pid ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) : nullptr) { QueryFullProcessImageNameW(ph, 0, exe, &n); CloseHandle(ph); }
            const wchar_t* b = wcsrchr(exe, L'\\');
            // Right after opening, without a click: Windows removed the focus (activated another window on its own).
            // Grabs it back instead of closing; a click outside closes normally
            bool clicked = GetAsyncKeyState(VK_LBUTTON) < 0 || GetAsyncKeyState(VK_RBUTTON) < 0 || GetAsyncKeyState(VK_MBUTTON) < 0;
            if (g_open && !clicked && anim::Now() - g_openAt < 1500 && g_regrabs < 3) {
                g_regrabs++;
                Log(L"spotlight: o Windows tirou o foco (%ls, %ls) %.0f ms depois de abrir; pegando de volta", cls, b ? b + 1 : exe, anim::Now() - g_openAt);
                SetTimer(h, T_REGRAB, 1, nullptr);
                return 0;
            }
            Log(L"spotlight: perdeu o foco para %ls (%ls) %.0f ms depois de abrir", cls, b ? b + 1 : exe, anim::Now() - g_openAt);
            Close();
        }
        else SetFocus(h);  // activates without focus, the keys would arrive as system keys
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

LRESULT CALLBACK BackProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(h, m, w, l);
}

}  // namespace

RECT spotlight::Lugar() { return PlaceRect(); }
float spotlight::LarguraCampo() {  // the field of search mode (Apps is wider, but the field is not)
    if (liquid::Leopard()) return 560.f;  // the Leopard one is a menu at the right end: Siri keeps its size
    if (!liquid::On()) return 720.f;
    return liquid::Golden() ? GG_BAR_W : 640.f;
}

bool spotlight::Create(HINSTANCE hi) {
    WNDCLASSW wc{}; wc.lpfnWndProc = Proc; wc.hInstance = hi; wc.lpszClassName = L"ShellSpotlight";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW); wc.style = CS_DBLCLKS;
    RegisterClassW(&wc);
    WNDCLASSW bc{}; bc.lpfnWndProc = BackProc; bc.hInstance = hi; bc.lpszClassName = L"ShellSpotlightFundo";
    RegisterClassW(&bc);
    g_wnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP, wc.lpszClassName, L"Spotlight", WS_POPUP,
                            0, 0, 10, 10, nullptr, nullptr, hi, nullptr);
    g_back = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP, bc.lpszClassName, L"", WS_POPUP,
                             0, 0, 10, 10, nullptr, nullptr, hi, nullptr);
    if (!g_wnd || !g_back) return false;
    g_glass = backdrop::Attach(g_back);
    if (!g_glass) {  // without the Composition: acrylic with the DWM corner
        DestroyWindow(g_back);
        g_back = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, bc.lpszClassName, L"", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, hi, nullptr);
        DWORD corner = 2; DwmSetWindowAttribute(g_back, 33, &corner, sizeof(corner));
        ui::Acrylic(g_back, ui::Dark() ? 0x40201E1Eu : 0x40F6F6F6u);
    } else {
        DWORD corner = 1; DwmSetWindowAttribute(g_back, 33, &corner, sizeof(corner));
    }
    COLORREF none = 0xFFFFFFFE;
    DwmSetWindowAttribute(g_back, 34, &none, sizeof(none));
    apps::ours.push_back(g_wnd);
    apps::ours.push_back(g_back);
    g_s.hwnd = g_wnd;
    g_tfField = ui::Format(26, DWRITE_FONT_WEIGHT_NORMAL);
    g_tfRow = ui::Format(14, DWRITE_FONT_WEIGHT_NORMAL);
    g_tfHead = ui::Format(12, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    g_tfTitle = ui::Format(16, DWRITE_FONT_WEIGHT_MEDIUM);
    g_tfSub = ui::Format(12.5f, DWRITE_FONT_WEIGHT_NORMAL, false, DWRITE_TEXT_ALIGNMENT_TRAILING);
    g_tfCell = ui::Format(12.5f, DWRITE_FONT_WEIGHT_NORMAL, false, DWRITE_TEXT_ALIGNMENT_CENTER);
    g_tfChip = ui::Format(12.5f, DWRITE_FONT_WEIGHT_MEDIUM, false, DWRITE_TEXT_ALIGNMENT_CENTER);
    DWRITE_TRIMMING tr{ DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
    for (auto* tf : { g_tfField, g_tfRow, g_tfHead, g_tfTitle, g_tfSub })
        if (tf) { tf->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER); tf->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP); tf->SetTrimming(&tr, nullptr); }
    if (g_tfHead) g_tfHead->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    if (g_tfChip) { g_tfChip->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER); g_tfChip->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP); }
    if (g_tfCell) {  // name below the icon: up to two lines, cut with an ellipsis
        g_tfCell->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
        g_tfCell->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
        g_tfCell->SetTrimming(&tr, nullptr);
    }
    ScanApps();
    return true;
}

void spotlight::Rescan() { ScanApps(); }

// issue #27 (22/11/2026): clicking the wallpaper should close Spotlight, but only Win+Space closed it
void spotlight::ClickedDesktop() { if (g_open && g_wnd) PostMessageW(g_wnd, WM_SP_FORA, 0, 0); }

bool spotlight::IsOpen() { return g_open; }

static void OpenWith(int mode);

void spotlight::Toggle() {
    if (g_open) { Close(true); g_closedAt = 0; return; }  // closed by the shortcut: can reopen immediately (Win+Space in a row)
    if (GetTickCount() - g_closedAt < 300) return;  // the click on the magnifier just closed it (lost focus): does not reopen
    OpenWith(-1);
}

void spotlight::OpenMode(int mode) {
    if (g_open && g_mode == mode && g_query.empty()) { Close(); g_closedAt = 0; return; }
    if (!g_open && GetTickCount() - g_closedAt < 300) return;  // the click on the Dock just closed it (lost focus)
    g_query.clear();
    g_chip = 0;
    if (g_open) { g_mode = mode; g_scroll = 0; ModeChanged(); Refresh(); return; }
    OpenWith(mode);
}

static void OpenWith(int mode) {
    g_open = true;
    menubar::SoundChanged(false);  // the bar icon gets the Tahoe capsule
    if (g_appsAt && GetTickCount64() - g_appsAt > 5 * 60 * 1000) ScanApps();  // just in case: the watcher (instalados.cpp) already notifies on the spot
    if (mode >= 0) g_mode = mode;
    else if (g_query.empty()) g_mode = 0;  // reopens at the capsule with the circles
    if (!g_visible) Metricas();  // the theme (or Apps mode, wider) may have changed since the last time
    g_scroll = 0;
    g_openAt = anim::Now();
    SetTimer(g_wnd, T_FRENTE, 300, nullptr);
    g_keyNav = false;
    const bool wasVisible = g_visible;
    if (!g_visible) { g_h = FIELD_H; g_scrollNow = 0; }  // starts with only the field; the results grow from it
    if (!g_visible && liquid::Golden()) {
        MedeFundo();
        Log(L"spotlight: fundo atrás do painel %.2f (tinta %.0f %%)", g_fundoLum, TintaGG().a * 100);
    }
    g_visible = true;
    g_selTop = g_selBot = -1;
    g_selAll = !g_query.empty();  // like on the Mac: reopens with the last search, all selected
    Rebuild();
    if (!wasVisible) { g_pill = W; g_reveal = false; g_revealAt = -1e9; }  // starts as the long capsule (Tahoe), without the circles
    if (mode >= 1 && ModePanel()) { Layout(); g_h = PanelH(); g_scrollNow = 0; g_pill = W; ModeChanged(); }  // mode panel (Apps): already starts at final size
    if (!g_query.empty() && Fold(g_query).size() >= 2) { ++g_gen; SetTimer(g_wnd, T_SEARCH, 10, nullptr); }
    Place();
    Animate();
    Paint();
    {   // whoever was in front (not the Shell itself): returns to it on close
        HWND fg = GetForegroundWindow(); DWORD pid = 0;
        if (fg) GetWindowThreadProcessId(fg, &pid);
        g_prevFg = fg && pid != GetCurrentProcessId() ? fg : nullptr;
    }
    g_regrabs = 0;
    ShowWindow(g_wnd, SW_SHOW);
    Grab(g_wnd);
    g_caretOn = true;
    SetTimer(g_wnd, T_CARET, 530, nullptr);
}
