// The System Settings pages, in the order and with the names of macOS Sequoia (pt-BR). Each
// shows and changes the Windows equivalent; what cannot be done here opens the Windows page.
#include "ajustes.h"
#include "../comum/fonte_cjk.h" // the reservation for Korean, Japanese and Chinese
#include <set>
#include <mutex>
#include <thread>
#include <atomic>
#include <shlobj.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <shellapi.h>
#include <wincodec.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include "../comum/simbolos.h"  // SF symbols from Liquid Glass (Golden Gate) preview
#include "../comum/siri.h"      // Siri with user key (issue #39)
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")

void AskText(const std::wstring& title, const std::wstring& message, const std::wstring& okLabel, bool password,
             std::function<void(const std::wstring&)> ok, const std::wstring& prefill = L"");

using namespace aj;

// Issue #346: Names under thumbnails (Icon and Widget Style) went over each other in languages
// of long words (Vietnamese: "Trong suốt", "Nhuộm màu"). The space between them grows with the wider name.
static float g_estiloPasso = 0;   // step between macOS 26/27 thumbnails, measured in last drawing (click uses the same)
static float g_estiloCelula = 0;  // the same for the old version (Tahoe)
static float LarguraRotulo(const wchar_t* pt, IDWriteTextFormat* tf) {
    static IDWriteFactory* dw = [] { IDWriteFactory* f = nullptr; DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)&f); return f; }();
    if (!dw || !tf) return 0;
    std::wstring s = Tr(pt);
    IDWriteTextLayout* tl = nullptr;
    float w = 0;
    if (SUCCEEDED(dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), tf, 4000, 100, &tl))) { DWRITE_TEXT_METRICS m{}; tl->GetMetrics(&m); w = m.width; tl->Release(); }
    return w;
}

Page Armazenamento();

namespace {

// square colors (those in Mac Settings)
const UINT32 C_BLUE = 0x0A84FF, C_GREEN = 0x34C759, C_GRAY = 0x8E8E93, C_DARK = 0x2C2C2E, C_RED = 0xFF3B30, C_PINK = 0xFF2D55,
             C_INDIGO = 0x5856D6, C_PURPLE = 0xAF52DE, C_CYAN = 0x32ADE6, C_ORANGE = 0xFF9500, C_TEAL = 0x30B0C7;

std::wstring Fmt(const wchar_t* f, ...) {
    wchar_t buf[512];
    va_list a; va_start(a, f); vswprintf_s(buf, Tr(f), a); va_end(a);  // the format in the chosen language (same %d/%ls)
    return buf;
}

std::wstring Size(ULONGLONG b) {
    double gb = b / 1e9;
    return gb >= 1000 ? Fmt(L"%.2f TB", gb / 1000) : gb >= 10 ? Fmt(L"%.0f GB", gb) : Fmt(L"%.1f GB", gb);
}

Row Value(const std::wstring& label, std::function<std::wstring()> v) { Row r; r.kind = Kind::Value; r.label = label; r.value = v; return r; }
Row Value(const std::wstring& label, const std::wstring& v) { return Value(label, [v] { return v; }); }
Row Toggle(const std::wstring& label, std::function<bool()> get, std::function<void(bool)> set, const std::wstring& detail = L"") {
    Row r; r.kind = Kind::Toggle; r.label = label; r.get = get; r.set = set; r.detail = detail; return r;
}
Row Popup(const std::wstring& label, std::vector<std::wstring> opts, std::function<int()> get, std::function<void(int)> set) {
    Row r; r.kind = Kind::Popup; r.label = label; r.options = opts; r.getIdx = get; r.setIdx = set; return r;
}
Row Slider(const std::wstring& label, float mn, float mx, std::function<float()> get, std::function<void(float)> set,
           const std::wstring& minG = L"", const std::wstring& maxG = L"") {
    Row r; r.kind = Kind::Slider; r.label = label; r.min = mn; r.max = mx; r.getF = get; r.setF = set; r.minGlyph = minG; r.maxGlyph = maxG; return r;
}
Row Link(const std::wstring& label, std::function<void()> click, wchar_t icon = 0, UINT32 color = 0, std::function<std::wstring()> v = nullptr) {
    Row r; r.kind = Kind::Link; r.label = label; r.click = click; r.icon = icon; r.iconColor = color; r.value = v; return r;
}
Row Uri(const std::wstring& label, const std::wstring& uri, wchar_t icon = 0, UINT32 color = 0) {
    return Link(label, [uri] { OpenUri(uri); }, icon, color);
}
Row Button(const std::wstring& label, const std::wstring& button, std::function<void()> click, const std::wstring& detail = L"") {
    Row r; r.kind = Kind::Button; r.label = label; r.button = button; r.click = click; r.detail = detail; return r;
}
Row Note(const std::wstring& text) {  // line of gray text only (explanation)
    Row r; r.kind = Kind::Custom;
    r.height = 0;
    r.draw = [text](Ctx& c, D2D1_RECT_F rr) {
        c.note->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
        Text(c, text, D2D1::RectF(rr.left + 10, rr.top + 9, rr.right - 10, rr.bottom), c.note, c.text2);
        c.note->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    };
    r.height = 38;
    return r;
}
Group G(std::vector<Row> rows, const std::wstring& title = L"", const std::wstring& sub = L"") { Group g; g.rows = std::move(rows); g.title = title; g.subtitle = sub; return g; }

// buttons aligned to the right, outside the boxes (e.g. "Advanced…", "System Report…")
Row Buttons(std::vector<std::pair<std::wstring, std::function<void()>>> bs) {
    Row r; r.kind = Kind::Custom; r.height = 34;
    r.draw = [bs](Ctx& c, D2D1_RECT_F rr) {
        float right = rr.right;
        for (int i = (int)bs.size() - 1; i >= 0; i--) {
            float w = 0;
            IDWriteTextLayout* tl = nullptr;
            if (SUCCEEDED(gfx::dw->CreateTextLayout(bs[i].first.c_str(), (UINT32)bs[i].first.size(), c.center, 400, 30, &tl))) { DWRITE_TEXT_METRICS m{}; tl->GetMetrics(&m); w = m.width; tl->Release(); }
            w = std::max(w + (tahoe::On() ? 28 : 22), 60.f);
            D2D1_RECT_F b = tahoe::On() ? D2D1::RectF(right - w, rr.top + 4, right, rr.top + 30) : D2D1::RectF(right - w, rr.top + 6, right, rr.top + 28);
            ButtonFace(c, b, bs[i].first);
            right = b.left - 10;
        }
    };
    r.clickAt = [bs](D2D1_POINT_2F p, D2D1_RECT_F rr) {
        float right = rr.right;
        for (int i = (int)bs.size() - 1; i >= 0; i--) {
            float w = 0;
            IDWriteTextLayout* tl = nullptr;
            IDWriteTextFormat* tf = nullptr;
            cjk::Format(gfx::dw, L"SF Pro Text", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 13, L"pt-br", &tf);
            if (tf && SUCCEEDED(gfx::dw->CreateTextLayout(bs[i].first.c_str(), (UINT32)bs[i].first.size(), tf, 400, 30, &tl))) { DWRITE_TEXT_METRICS m{}; tl->GetMetrics(&m); w = m.width; tl->Release(); }
            if (tf) tf->Release();
            w = std::max(w + (tahoe::On() ? 28 : 22), 60.f);
            if (p.x >= right - w && p.x <= right && p.y >= rr.top + 4 && p.y <= rr.top + 30) { bs[i].second(); return; }
            right -= w + 10;
        }
    };
    return r;
}
Group Plain(Row r) { Group g; g.box = false; g.rows.push_back(r); return g; }

// large header at the top of pages like Wi-Fi and Bluetooth (icon + title + description)
Row Hero(wchar_t glyph, UINT32 color, const std::wstring& title, const std::wstring& text) {
    Row r; r.kind = Kind::Custom; r.height = 112;
    r.draw = [=](Ctx& c, D2D1_RECT_F rr) {
        float cx = (rr.left + rr.right) / 2;
        Tile(c, D2D1::RectF(cx - 24, rr.top + 14, cx + 24, rr.top + 62), glyph, color, SymbolFor(title));
        IDWriteTextFormat* tf = nullptr;
        cjk::Format(gfx::dw, L"SF Pro Display", nullptr, DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 15, L"pt-br", &tf);
        if (tf) { tf->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER); Text(c, title, D2D1::RectF(rr.left + 10, rr.top + 66, rr.right - 10, rr.top + 86), tf, c.text); tf->Release(); }
        c.note->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        c.note->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
        Text(c, text, D2D1::RectF(rr.left + 40, rr.top + 87, rr.right - 40, rr.bottom), c.note, c.text2);
        c.note->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        c.note->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    };
    return r;
}

// ----reused across multiple pages
const std::vector<int> MINUTES = { 1, 2, 3, 5, 10, 15, 20, 30, 45, 60, 120, 180, 300, 0 };
std::vector<std::wstring> MinuteLabels(const wchar_t* prefix) {
    std::vector<std::wstring> r;
    for (int m : MINUTES) r.push_back(m == 0 ? L"Nunca" : m < 60 ? Fmt(L"%ls%d minuto%ls", Tr(prefix), m, m > 1 ? L"s" : L"") : Fmt(L"%ls%d hora%ls", Tr(prefix), m / 60, m >= 120 ? L"s" : L""));
    return r;
}
int MinuteIndex(int m) {
    if (m == 0) return (int)MINUTES.size() - 1;
    for (int i = 0; i < (int)MINUTES.size() - 1; i++) if (MINUTES[i] >= m) return i;
    return (int)MINUTES.size() - 2;
}

// ================= Account
Page Conta() {
    const sys::Info& inf = sys::About();
    Page p;
    Row head; head.kind = Kind::Custom; head.height = 150;
    head.draw = [&inf](Ctx& c, D2D1_RECT_F rr) {
        float cx = (rr.left + rr.right) / 2;
        D2D1_POINT_2F m{ cx, rr.top + 52 };
        if (ID2D1Bitmap* pic = sys::AccountPicture()) {
            ID2D1Factory* f = nullptr; c.dc->GetFactory(&f);
            ID2D1EllipseGeometry* eg = nullptr; f->CreateEllipseGeometry(D2D1::Ellipse(m, 40, 40), &eg);
            c.dc->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), eg), nullptr);
            c.dc->DrawBitmap(pic, D2D1::RectF(m.x - 40, m.y - 40, m.x + 40, m.y + 40), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
            c.dc->PopLayer();
            eg->Release(); f->Release();
        } else {
            c.br->SetColor(D2D1::ColorF(0.6f, 0.6f, 0.63f, 1));
            c.dc->FillEllipse(D2D1::Ellipse(m, 40, 40), c.br);
        }
        IDWriteTextFormat* tf = nullptr;
        cjk::Format(gfx::dw, L"SF Pro Display", nullptr, DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 20, L"pt-br", &tf);
        if (tf) { tf->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER); Text(c, inf.fullName, D2D1::RectF(rr.left, rr.top + 100, rr.right, rr.top + 126), tf, c.text); tf->Release(); }
        c.note->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        Text(c, inf.user + L" · " + inf.computer, D2D1::RectF(rr.left, rr.top + 126, rr.right, rr.top + 144), c.note, c.text2);
        c.note->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    };
    p.groups.push_back(Plain(head));
    p.groups.push_back(G({ Uri(L"Informações Pessoais", L"ms-settings:yourinfo", 0xE77B, C_GRAY),
                           Uri(L"Início de Sessão e Segurança", L"ms-settings:signinoptions", 0xE72E, C_GRAY),
                           Uri(L"E-mail e Contas", L"ms-settings:emailandaccounts", L'@', C_BLUE) }));
    p.groups.push_back(G({ Uri(L"Família", L"ms-settings:family-group", 0xE716, C_BLUE),
                           Uri(L"Backup do Windows (OneDrive)", L"ms-settings:backup", 0xE753, C_CYAN) }));
    return p;
}

// ================= And loyal
Page WiFi() {
    Page p;
    int st = sys::RadioState(sys::RADIO_WIFI);
    if (!sys::WifiPresent() && st == -1) {
        p.groups.push_back(Plain(Hero(0xE701, C_BLUE, L"Wi‑Fi", L"Nenhum adaptador de Wi‑Fi foi encontrado neste computador. A conexão de rede está em Rede.")));
        p.groups.push_back(G({ Link(L"Rede", [] { int i = SidebarIndexFor(L"rede"); (void)i; OpenUri(L"ms-settings:network"); }, 0xE774, C_BLUE) }));
        return p;
    }
    // as in macOS 26: icon, title with explanation below and key on the right
    Row t = Toggle(L"Wi‑Fi", [] { return sys::RadioState(sys::RADIO_WIFI) == 1; }, [](bool on) { sys::SetRadio(sys::RADIO_WIFI, on); },
                   L"Configure o Wi‑Fi para conectar este computador à internet sem fio. Ligue o Wi‑Fi e escolha uma rede.");
    t.icon = 0xE701; t.iconColor = C_BLUE;
    t.height = 64;
    std::wstring cur = sys::WifiCurrent();
    Group top = G({ t });
    if (!cur.empty() && st != 0) {  // current network: name, "● Connected" in green, padlock, signal and Details…
        int sig = 100; bool sec = true;
        for (auto& n : sys::WifiNetworks()) if (n.connected) { sig = n.signal; sec = n.secure; }
        Row r; r.kind = Kind::Custom; r.height = 54;
        r.draw = [cur, sig, sec](Ctx& c, D2D1_RECT_F rr) {
            Text(c, cur, D2D1::RectF(rr.left + 10, rr.top + 7, rr.right - 160, rr.top + 27), c.body, c.text);
            c.br->SetColor(D2D1::ColorF(0.20f, 0.78f, 0.35f, 1));
            c.dc->FillEllipse(D2D1::Ellipse({ rr.left + 15, rr.top + 37 }, 4.5f, 4.5f), c.br);
            Text(c, L"Conectado", D2D1::RectF(rr.left + 25, rr.top + 27, rr.right - 160, rr.top + 47), c.note, c.text2);
            D2D1_RECT_F b = D2D1::RectF(rr.right - 10 - 96, (rr.top + rr.bottom) / 2 - 13, rr.right - 10, (rr.top + rr.bottom) / 2 + 13);
            ButtonFace(c, b, L"Detalhes…");
            float x = b.left - 12;
            D2D1_COLOR_F w = c.text; w.a *= sig > 66 ? 1 : sig > 33 ? 0.75f : 0.5f;
            Text(c, std::wstring(1, (wchar_t)0xE701), D2D1::RectF(x - 18, rr.top, x, rr.bottom), c.glyphSmall, w);
            if (sec) Text(c, std::wstring(1, (wchar_t)0xE72E), D2D1::RectF(x - 40, rr.top, x - 22, rr.bottom), c.glyphSmall, c.text);
        };
        r.clickAt = [](D2D1_POINT_2F pt, D2D1_RECT_F rr) { if (pt.x > rr.right - 110) OpenUri(L"ms-settings:network-wifi"); };
        top.rows.push_back(r);
    }
    p.groups.push_back(top);
    if (st == 0) return p;
    auto nets = sys::WifiNetworks();
    Group known = G({}, L"Redes Conhecidas"), other = G({}, L"Outras Redes");
    for (auto& n : nets) {
        if (n.connected) continue;
        Row r; r.kind = Kind::Custom; r.height = 42;
        std::wstring ssid = n.ssid; bool secure = n.secure, isKnown = n.known; int signal = n.signal;
        r.draw = [ssid, secure, signal](Ctx& c, D2D1_RECT_F rr) {
            Text(c, ssid, D2D1::RectF(rr.left + 30, rr.top, rr.right - 80, rr.bottom), c.body, c.text);
            float x = rr.right - 12;
            D2D1_COLOR_F weak = c.text; weak.a *= signal > 66 ? 1 : signal > 33 ? 0.7f : 0.45f;
            Text(c, std::wstring(1, (wchar_t)0xE701), D2D1::RectF(x - 18, rr.top, x, rr.bottom), c.glyphSmall, weak);
            if (secure) Text(c, std::wstring(1, (wchar_t)0xE72E), D2D1::RectF(x - 40, rr.top, x - 22, rr.bottom), c.glyphSmall, c.text);
        };
        r.clickAt = [ssid, secure, isKnown](D2D1_POINT_2F, D2D1_RECT_F) {
            if (isKnown || !secure) { sys::WifiConnect(ssid, L"", secure); Rebuild(); return; }
            AskText(Tr(L"A rede Wi‑Fi “") + ssid + Tr(L"” requer uma senha."), L"", L"Conectar", true,
                    [ssid](const std::wstring& pw) { sys::WifiConnect(ssid, pw, true); Rebuild(); });
        };
        (isKnown ? known : other).rows.push_back(r);
    }
    if (!known.rows.empty()) p.groups.push_back(known);
    if (!other.rows.empty()) p.groups.push_back(other);
    if (!cur.empty()) p.groups.push_back(G({ Button(Tr(L"Desconectar de “") + cur + L"”", L"Desconectar", [] { sys::WifiDisconnect(); Rebuild(); }) }));
    p.groups.push_back(Plain(Buttons({ { L"Avançado…", [] { OpenUri(L"ms-settings:network-wifisettings"); } } })));
    return p;
}

// ================= Bluetooth
Page Bluetooth() {
    Page p;
    int st = sys::RadioState(sys::RADIO_BT);
    if (st == -1) {
        p.groups.push_back(Plain(Hero(0xE702, C_BLUE, L"Bluetooth", L"Nenhum adaptador Bluetooth foi encontrado neste computador.")));
        return p;
    }
    wchar_t name[64]; DWORD n = 64; GetComputerNameW(name, &n);
    Row t = Toggle(L"Bluetooth", [] { return sys::RadioState(sys::RADIO_BT) == 1; }, [](bool on) { sys::SetRadio(sys::RADIO_BT, on); },
                   L"Conecte acessórios para ouvir música, digitar e jogar.");
    t.icon = 0xE702; t.iconColor = C_BLUE;
    Group top = G({ t });
    if (st == 1) top.rows.push_back(Note(std::wstring(Tr(L"Este computador está detectável como “")) + name + Tr(L"” enquanto os ajustes do Bluetooth estão abertos.")));
    p.groups.push_back(top);
    if (st == 0) return p;
    Group mine = G({}, L"Meus Dispositivos");
    for (auto& d : sys::BluetoothDevices()) {
        // icon by type (Bluetooth class: peripheral = mouse/keyboard, audio = headset), name and status at the bottom, (i) on the right
        Row r; r.kind = Kind::Custom; r.height = 52;
        std::wstring nm = d.name; bool con = d.connected; ULONG cls = d.cls;
        r.draw = [nm, con, cls](Ctx& c, D2D1_RECT_F rr) {
            ULONG major = (cls >> 8) & 0x1F, minor = (cls >> 2) & 0x3F;
            wchar_t g = major == 4 ? 0xE7F6 /*Fone*/ : major == 5 ? ((minor & 0x10) ? 0xE765 /*Keyboard*/ : 0xE962 /*Mouse*/) : major == 2 ? 0xE8EA /*Cell phone*/ : 0xE702;
            Text(c, std::wstring(1, g), D2D1::RectF(rr.left + 10, rr.top, rr.left + 36, rr.bottom), c.glyph, c.text2);
            Text(c, nm, D2D1::RectF(rr.left + 46, rr.top + 7, rr.right - 50, rr.top + 27), c.body, c.text);
            Text(c, con ? L"Conectado" : L"Não Conectado", D2D1::RectF(rr.left + 46, rr.top + 27, rr.right - 50, rr.top + 45), c.note, c.text2);
            float cx = rr.right - 22, cy = (rr.top + rr.bottom) / 2;  // (i)
            c.br->SetColor(c.text2);
            c.dc->DrawEllipse(D2D1::Ellipse({ cx, cy }, 9, 9), c.br, 1.2f);
            Text(c, L"i", D2D1::RectF(cx - 9, cy - 9, cx + 9, cy + 9), c.center, c.text2);
        };
        r.clickAt = [](D2D1_POINT_2F, D2D1_RECT_F) { OpenUri(L"ms-settings:bluetooth"); };
        mine.rows.push_back(r);
    }
    if (mine.rows.empty()) mine.rows.push_back(Note(L"Nenhum dispositivo emparelhado."));
    p.groups.push_back(mine);
    p.groups.push_back(G({ Button(L"Novo dispositivo", L"Adicionar…", [] {
        wchar_t sysdir[MAX_PATH]; GetSystemDirectoryW(sysdir, MAX_PATH);
        ShellExecuteW(nullptr, L"open", (std::wstring(sysdir) + L"\\DevicePairingWizard.exe").c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }) }, L"Dispositivos Próximos"));
    p.groups.push_back(Plain(Buttons({ { L"Avançado…", [] { OpenUri(L"ms-settings:bluetooth"); } } })));
    return p;
}

// ================= Network
Page RedeDetalhe(sys::NetIf n) {
    Page p;
    p.groups.push_back(G({ Value(L"Status", n.up ? L"Conectado" : L"Não conectado"), Value(L"Tipo", n.kind), Value(L"Endereço IP", n.ip.empty() ? L"—" : n.ip) }));
    p.groups.push_back(Plain(Buttons({ { L"Ajustes do Adaptador…", [] { OpenUri(L"ms-settings:network-advancedsettings"); } } })));
    return p;
}

Page Rede() {
    Page p;
    Group ifs = G({});
    for (auto& n : sys::Interfaces()) {
        Row r = Link(n.name, [n] { Push(n.name, [n] { return RedeDetalhe(n); }); }, n.kind == L"Ethernet" ? (wchar_t)0xE839 : (wchar_t)0xE701, C_BLUE,
                     [up = n.up] { return std::wstring(up ? L"Conectado" : L"Não conectado"); });
        ifs.rows.push_back(r);
    }
    if (ifs.rows.empty()) ifs.rows.push_back(Note(L"Nenhum adaptador de rede encontrado."));
    p.groups.push_back(ifs);
    p.groups.push_back(G({ Uri(L"Firewall", L"windowsdefender://network", 0xE83D, C_RED),
                           Uri(L"VPN", L"ms-settings:network-vpn", 0xE705, C_BLUE),
                           Uri(L"Proxies", L"ms-settings:network-proxy", 0xE774, C_GRAY) }, L"Outros Serviços"));
    return p;
}

// ================= Power/Battery
Page Energia() {
    Page p;
    int pct = 0; bool charging = false;
    if (sys::HasBattery(&pct, &charging))
        p.groups.push_back(G({ Value(L"Nível da Bateria", Fmt(L"%d%%%ls", pct, charging ? Tr(L" (carregando)") : L"")) }));
    p.groups.push_back(G({ Popup(L"Modo de Energia", { L"Economia de Energia", L"Equilibrado", L"Melhor Desempenho" }, [] { return sys::PowerMode(); },
                                 [](int i) { sys::SetPowerMode(i); }) }));
    p.groups.push_back(G({ Popup(L"Desligar a tela quando inativo", MinuteLabels(L"Após "), [] { return MinuteIndex(sys::DisplayOffMinutes()); },
                                 [](int i) { sys::SetDisplayOffMinutes(MINUTES[i]); }),
                           Popup(L"Repousar quando inativo", MinuteLabels(L"Após "), [] { return MinuteIndex(sys::SleepMinutes()); },
                                 [](int i) { sys::SetSleepMinutes(MINUTES[i]); }) }));
    // Mac Nap App (shell\memoria.cpp): Shell puts those out of sight into Windows efficiency mode
    p.groups.push_back(G({ Toggle(L"Soneca de Apps", [] { return Setting(L"app_nap", L"1") != L"0"; },
                                  [](bool v) { SetSetting(L"app_nap", v ? L"1" : L"0"); },
                                  L"Programas com todas as janelas escondidas, minimizadas ou cobertas por 30 segundos passam a gastar menos processador, como o App Nap do Mac. Voltam ao normal assim que aparecem. Não vale para o que está tocando ou gravando som.") }));
    // Mac Game Mode (shell\game.cpp): game in front → the Shell turns off what weighs the most until the game closes
    p.groups.push_back(G({ Toggle(L"Modo Jogo", [] { return Setting(L"modo_jogo", L"1") != L"0"; },
                                  [](bool v) { SetSetting(L"modo_jogo", v ? L"1" : L"0"); },
                                  L"Quando um jogo vem para a frente, o WacOS desliga o vidro real, os efeitos que acompanham o mouse e os Cantos Ativos e passa a usar menos processador, até o jogo fechar. Jogos que não forem reconhecidos podem ser postos em jogos.txt, na pasta de ajustes.") }));
    p.groups.push_back(Plain(Buttons({ { L"Opções de Energia…", [] { OpenUri(L"ms-settings:powersleep"); } } })));
    return p;
}

// ================= General
Page Sobre() {
    const sys::Info& i = sys::About();
    Page p;
    Row head; head.kind = Kind::Custom; head.height = 150;
    std::wstring model = i.model.empty() ? L"PC" : i.model;
    head.draw = [model](Ctx& c, D2D1_RECT_F rr) {
        float cx = (rr.left + rr.right) / 2;
        // drawn monitor (in place of Mac photo)
        D2D1_RECT_F scr = D2D1::RectF(cx - 52, rr.top + 14, cx + 52, rr.top + 80);
        c.br->SetColor(D2D1::ColorF(0.12f, 0.12f, 0.13f, 1));
        c.dc->FillRoundedRectangle(D2D1::RoundedRect(scr, 5, 5), c.br);
        ID2D1GradientStopCollection* st = nullptr;
        D2D1_GRADIENT_STOP gs[2] = { { 0, D2D1::ColorF(0.24f, 0.55f, 0.95f, 1) }, { 1, D2D1::ColorF(0.55f, 0.32f, 0.85f, 1) } };
        c.dc->CreateGradientStopCollection(gs, 2, &st);
        ID2D1LinearGradientBrush* lg = nullptr;
        if (st) c.dc->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({ scr.left, scr.top }, { scr.right, scr.bottom }), st, &lg);
        if (lg) { c.dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(scr.left + 3, scr.top + 3, scr.right - 3, scr.bottom - 3), 3, 3), lg); lg->Release(); }
        if (st) st->Release();
        c.br->SetColor(c.dark ? D2D1::ColorF(0.6f, 0.6f, 0.62f, 1) : D2D1::ColorF(0.72f, 0.72f, 0.74f, 1));
        c.dc->FillRectangle(D2D1::RectF(cx - 8, scr.bottom, cx + 8, scr.bottom + 12), c.br);
        c.dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 24, scr.bottom + 11, cx + 24, scr.bottom + 15), 2, 2), c.br);
        IDWriteTextFormat* tf = nullptr;
        cjk::Format(gfx::dw, L"SF Pro Display", nullptr, DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 20, L"pt-br", &tf);
        if (tf) { tf->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER); Text(c, model, D2D1::RectF(rr.left, rr.top + 102, rr.right, rr.top + 128), tf, c.text); tf->Release(); }
    };
    p.groups.push_back(Plain(head));
    p.groups.push_back(G({ Value(L"Nome", i.computer), Value(L"Processador", i.cpu), Value(L"Memória", i.ram), Value(L"Gráficos", i.gpu) }));
    // Experimental > "Hide mentions of Windows" (issue #159): without Windows and compilation line
    if (Setting(L"ocultar_windows", L"0") != L"1")
        p.groups.push_back(G({ Value(L"Windows", i.windows), Value(L"Compilação", i.build) }, L"Sistema"));
    auto mode = sys::CurrentResolution();
    p.groups.push_back(G({ Button(L"Tela", L"Ajustes de Telas…", [] { int k = SidebarIndexFor(L"telas"); if (k >= 0) { HWND w = Window(); COPYDATASTRUCT cd{ 0x414A5354, 10, (void*)L"telas" }; SendMessageW(w, WM_COPYDATA, 0, (LPARAM)&cd); } },
                                  Fmt(L"%d × %d", mode.w, mode.h)) }, L"Telas"));
    std::vector<Row> disks;
    for (auto& d : sys::Disks())
        disks.push_back(Button(d.label.empty() ? d.root : d.label + L" (" + d.root.substr(0, 2) + L")", L"Ajustes de Armazenamento…",
                               [] { Push(L"Armazenamento", Armazenamento); },
                               Size(d.free) + Tr(L" disponíveis de ") + Size(d.total)));
    if (!disks.empty()) p.groups.push_back(G(disks, L"Armazenamento"));
    // what the Apple menu's "About This Mac" shows (about_mac=, src\shell\about.cpp): this PC or Mac Studio for decoration
    p.groups.push_back(G({ Popup(L"Sobre Este Mac mostra", { L"Este PC", L"Mac Studio" },
                                 [] { return Setting(L"sobre_mac", L"pc") == L"macstudio" ? 1 : 0; },
                                 [](int i) { SetSetting(L"sobre_mac", i == 1 ? L"macstudio" : L"pc"); }),
                           Note(L"A janela do menu da Apple: os dados reais deste computador ou um Mac Studio de enfeite.") }, L"Menu da Apple"));
    p.groups.push_back(Plain(Buttons({ { L"Relatório do Sistema…",[] { ShellExecuteW(nullptr, L"open", L"msinfo32.exe", nullptr, nullptr, SW_SHOWNORMAL); } } })));
    return p;
}

}  // Namespace

Page Armazenamento() {
    Page p;
    for (auto& d : sys::Disks()) {
        Row r; r.kind = Kind::Custom; r.height = 84;
        std::wstring name = (d.label.empty() ? std::wstring(Tr(L"Disco Local")) : d.label) + L" (" + d.root.substr(0, 2) + L")";
        ULONGLONG total = d.total, freeB = d.free;
        r.draw = [name, total, freeB](Ctx& c, D2D1_RECT_F rr) {
            Text(c, name, D2D1::RectF(rr.left + 12, rr.top + 10, rr.right - 12, rr.top + 28), c.bold, c.text);
            Text(c, Size(total - freeB) + Tr(L" usados de ") + Size(total), D2D1::RectF(rr.left + 12, rr.top + 28, rr.right - 12, rr.top + 44), c.note, c.text2);
            D2D1_RECT_F bar = D2D1::RectF(rr.left + 12, rr.top + 52, rr.right - 12, rr.top + 66);
            c.br->SetColor(c.dark ? D2D1::ColorF(1, 1, 1, 0.10f) : D2D1::ColorF(0, 0, 0, 0.07f));
            c.dc->FillRoundedRectangle(D2D1::RoundedRect(bar, 4, 4), c.br);
            float k = total ? (float)(total - freeB) / total : 0;
            c.br->SetColor(D2D1::ColorF(1.0f, 0.62f, 0.04f, 1));
            c.dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(bar.left, bar.top, bar.left + (bar.right - bar.left) * k, bar.bottom), 4, 4), c.br);
        };
        p.groups.push_back(G({ r }));
    }
    p.groups.push_back(Plain(Buttons({ { L"Recomendações…", [] { OpenUri(L"ms-settings:storagesense"); } } })));
    return p;
}

namespace {

// ----WacOS update via GitHub (tools\update-github.ps1). When opening the page, Settings checks itself,
// in a thread, the installed version (bin\versao.txt), the newest published version and the missing commits; the button only
// appears when you have something to install and runs the same script, which downloads and changes only what changed.
static std::wstring BinDir();
struct Upd { int state = 0; std::wstring atual, novo, data, erro; std::vector<std::wstring> faltam; };  // 0 nada, 1 procurando, 2 pronto
static Upd g_upd;
static std::mutex g_updMu;
static std::wstring UpdScript() {
    std::wstring root = BinDir(); root = root.substr(0, root.find_last_of(L'\\'));
    return root + L"\\tools\\atualizar-github.ps1";
}
static void UpdCheck() {
    { std::lock_guard<std::mutex> lk(g_updMu); if (g_upd.state == 1) return; g_upd.state = 1; }
    std::thread([] {
        Upd u; u.state = 2;
        wchar_t tmp[MAX_PATH], f[MAX_PATH]; GetTempPathW(MAX_PATH, tmp); GetTempFileNameW(tmp, L"wac", 0, f);
        std::wstring cmd = L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"" + UpdScript() + L"\" -Verificar -Saida \"" + f + L"\" -Bin \"" + BinDir() + L"\"";
        STARTUPINFOW si{ sizeof(si) }; PROCESS_INFORMATION pi{};
        if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
            // network stopped: closes the script (previously it continued to run hidden after Adjustments gave up)
            if (WaitForSingleObject(pi.hProcess, 45000) == WAIT_TIMEOUT) TerminateProcess(pi.hProcess, 1);
            CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
        }
        FILE* fp = nullptr;
        if (!_wfopen_s(&fp, f, L"r, ccs=UTF-8") && fp) {
            wchar_t line[1024];
            while (fgetws(line, 1024, fp)) {
                std::wstring l = line;
                while (!l.empty() && (l.back() == L'\n' || l.back() == L'\r')) l.pop_back();
                if (!l.empty() && l[0] == 0xFEFF) l.erase(0, 1);
                auto val = [&](const wchar_t* k) { size_t n = wcslen(k); return l.compare(0, n, k) == 0 ? l.substr(n) : std::wstring(1, 0); };
                if (auto v = val(L"atual="); v != std::wstring(1, 0)) u.atual = v;
                else if (auto v2 = val(L"novo="); v2 != std::wstring(1, 0)) u.novo = v2;
                else if (auto v3 = val(L"data="); v3 != std::wstring(1, 0)) u.data = v3;
                else if (auto v4 = val(L"erro="); v4 != std::wstring(1, 0)) u.erro = v4;
                else if (auto v5 = val(L"commit="); v5 != std::wstring(1, 0)) u.faltam.push_back(v5);
            }
            fclose(fp);
        } else u.erro = Tr(L"não deu para conferir agora");
        DeleteFileW(f);
        if (u.novo.empty() && u.erro.empty()) u.erro = Tr(L"não deu para conferir agora");
        { std::lock_guard<std::mutex> lk(g_updMu); g_upd = u; }
        aj::Rebuild();
    }).detach();
}

Page Atualizacao() {
    const sys::Info& i = sys::About();
    Page p;
    Upd u;
    { std::lock_guard<std::mutex> lk(g_updMu); u = g_upd; }
    if (u.state == 0) { UpdCheck(); u.state = 1; }
    bool tem = u.state == 2 && !u.novo.empty() && u.novo != u.atual;
    std::vector<Row> rows;
    rows.push_back(Value(L"Versão instalada", u.atual.empty() ? (u.state == 2 ? Tr(L"desconhecida") : Tr(L"Procurando…")) : u.atual));
    rows.push_back(Value(L"Versão mais nova", u.state == 1 ? Tr(L"Procurando…") : !u.erro.empty() ? u.erro : u.novo + (u.data.empty() ? L"" : L" (" + u.data + L")")));
    if (tem) {
        std::wstring label = u.faltam.empty() ? Tr(L"Há uma versão nova do WacOS.")
                           : std::to_wstring(u.faltam.size()) + (u.faltam.size() == 1 ? Tr(L" mudança para instalar.") : Tr(L" mudanças para instalar."));
        rows.push_back(Button(label, L"Atualizar Agora", [] {
            // the WacOS installer (WacOSSetup.exe, in the installation folder): download, check and install, with its own window
            std::wstring setup = BinDir().substr(0, BinDir().find_last_of(L'\\')) + L"\\WacOSSetup.exe";
            if (GetFileAttributesW(setup.c_str()) != INVALID_FILE_ATTRIBUTES) {
                ShellExecuteW(nullptr, L"open", setup.c_str(), L"--atualizar", nullptr, SW_SHOWNORMAL);
                return;
            }
            std::wstring cmd = L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"" + UpdScript() + L"\"";
            STARTUPINFOW si{ sizeof(si) }; PROCESS_INFORMATION pi{};
            if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NEW_CONSOLE, nullptr, nullptr, &si, &pi)) { CloseHandle(pi.hThread); CloseHandle(pi.hProcess); }
        }));
    } else if (u.state == 2 && u.erro.empty()) rows.push_back(Note(Tr(L"O WacOS está atualizado.")));
    rows.push_back(Button(L"Confere de novo no GitHub.", L"Procurar Atualizações", [] { { std::lock_guard<std::mutex> lk(g_updMu); g_upd.state = 0; } aj::Rebuild(); }));
    p.groups.push_back(G(rows, L"WacOS"));
    p.groups.push_back(G({ Toggle(L"Avisar quando houver atualização", [] { return Setting(L"avisar_atualizacao", L"1") != L"0"; },
                                  [](bool v) { SetSetting(L"avisar_atualizacao", v ? L"1" : L"0"); },
                                  L"O WacOS confere o GitHub ao entrar e a cada 6 horas e mostra uma notificação quando sai uma versão nova."),
                           Toggle(L"Instalar atualizações automaticamente", [] { return Setting(L"atualizacao_automatica", L"0") != L"0"; },
                                  [](bool v) { SetSetting(L"atualizacao_automatica", v ? L"1" : L"0"); },
                                  L"Quando sai uma versão nova no GitHub, o WacOS baixa e instala sozinho, mantendo seus ajustes. Ele fecha e abre de novo para aplicar.") }));
    if (tem && !u.faltam.empty()) {
        std::vector<Row> ch;
        for (size_t k = 0; k < u.faltam.size() && k < 15; k++) ch.push_back(Note(L"• " + u.faltam[k]));
        if (u.faltam.size() > 15) ch.push_back(Note(L"… +" + std::to_wstring(u.faltam.size() - 15)));
        p.groups.push_back(G(ch, L"O que falta"));
    }
    p.groups.push_back(G({ Button(L"O Windows Update cuida das atualizações deste computador.", L"Abrir o Windows Update…", [] { OpenUri(L"ms-settings:windowsupdate"); }) }, L"Windows"));
    p.groups.push_back(G({ Value(L"Instalado", i.windows + L" (" + i.build + L")"), Link(L"Atualizações Automáticas", [] { OpenUri(L"ms-settings:windowsupdate-options"); }) }));
    return p;
}

Page Inicio() {
    Page p;
    Group g = G({}, L"Abrir ao Iniciar Sessão", L"Estes itens abrem automaticamente quando você inicia a sessão.");
    for (auto& s : sys::StartupItems()) {
        std::wstring name = s.name;
        g.rows.push_back(Toggle(name, [name] { for (auto& x : sys::StartupItems()) if (x.name == name) return x.enabled; return false; },
                                [name](bool on) { sys::SetStartupEnabled(name, on); }));
    }
    if (g.rows.empty()) g.rows.push_back(Note(L"Nenhum item."));
    p.groups.push_back(g);
    p.groups.push_back(Plain(Buttons({ { L"Mais Itens…", [] { OpenUri(L"ms-settings:startupapps"); } } })));
    return p;
}

Page DataHora() {
    Page p;
    TIME_ZONE_INFORMATION tz{};
    GetTimeZoneInformation(&tz);
    std::wstring zone = tz.StandardName;
    p.groups.push_back(G({
        Value(L"Data e hora", [] {
            SYSTEMTIME st; GetLocalTime(&st);
            wchar_t d[64], t[32];
            GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_LONGDATE, &st, nullptr, d, 64, nullptr);
            GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &st, nullptr, t, 32);
            return std::wstring(d) + L", " + t;
        }),
        Value(L"Fuso horário", zone),
    }));
    p.groups.push_back(Plain(Buttons({ { L"Ajustar…", [] { OpenUri(L"ms-settings:dateandtime"); } } })));
    return p;
}

// ================= WacOS itself (General): open when entering Windows, folders in Finder, shutdown
// A tarefa agendada "WacOS" (a mesma do instalador e do docs\iniciar-com-windows.ps1) abre o Shell no login.
static std::wstring BinDir() {
    wchar_t exe[MAX_PATH]; GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring d = exe;
    return d.substr(0, d.find_last_of(L'\\'));
}
static DWORD RunHidden(std::wstring cmd, DWORD waitMs = 15000) {
    STARTUPINFOW si{ sizeof(si) }; PROCESS_INFORMATION pi{};
    DWORD code = 1;
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return code;
    WaitForSingleObject(pi.hProcess, waitMs);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    return code;
}
static bool ShellAutoStart() { return RunHidden(L"schtasks.exe /Query /TN WacOS", 5000) == 0; }
// The "Open when entering Windows" key read the status of running schtasks.exe EVERY DRAW of the line (13-33 ms per
// process, measured on 11/20/2026): scrolling the General page to the end, where it is, blocked the scrolling (each frame
// expected a lawsuit). Now the status is read once, in a thread, and saved; Clicking changes what is saved instantly.
static std::atomic<int> g_autoStart{ -1 };  // -1 unread, -2 reading, 0/1
static bool ShellAutoStartCached() {
    int v = g_autoStart.load();
    if (v == -1 && g_autoStart.compare_exchange_strong(v, -2))
        std::thread([] { g_autoStart = ShellAutoStart() ? 1 : 0; aj::Rebuild(); }).detach();
    return g_autoStart.load() == 1;
}
static void SetShellAutoStart(bool on);
static void SetShellAutoStartAsync(bool on) {
    g_autoStart = on ? 1 : 0;
    std::thread([on] { SetShellAutoStart(on); g_autoStart = ShellAutoStart() ? 1 : 0; aj::Rebuild(); }).detach();
}
static void SetShellAutoStart(bool on) {
    if (!on) { RunHidden(L"schtasks.exe /Delete /TN WacOS /F"); return; }
    // text in PowerShell single quotes: single quote doubles (folder from a user like O'Brien)
    auto lit = [](std::wstring s) { for (size_t i = 0; (i = s.find(L'\'', i)) != std::wstring::npos; i += 2) s.insert(i, 1, L'\''); return L"'" + s + L"'"; };
    std::wstring exe = BinDir() + L"\\WacOSShell.exe";
    // when logging in, only for this user, without administrator (schtasks /SC ONLOGON would ask for administrator)
    std::wstring ps = L"$u = $env:USERDOMAIN + '\\' + $env:USERNAME; Register-ScheduledTask -TaskName WacOS -Force "
                      L"-Action (New-ScheduledTaskAction -Execute " + lit(exe) + L" -WorkingDirectory " + lit(BinDir()) + L") "
                      L"-Trigger (New-ScheduledTaskTrigger -AtLogOn -User $u) "
                      L"-Settings (New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit ([TimeSpan]::Zero) -Priority 4 -MultipleInstances IgnoreNew) "
                      L"-Principal (New-ScheduledTaskPrincipal -UserId $u -LogonType Interactive -RunLevel Limited) | Out-Null";
    // The command is encoded (-EncodedCommand: UTF-16 in base64), without quotes on the command line. Before I went to
    // -Command "...", e as aspas duplas de dentro ($u="...") fechavam o argumento no meio: erro de sintaxe, a tarefa
    // was never created and "Open when entering Windows" was turned off again without warning (PR #17 pointed out, 11/21/2026).
    static const char* B64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string bytes;
    for (wchar_t c : ps) { bytes += (char)(c & 0xFF); bytes += (char)((c >> 8) & 0xFF); }
    std::wstring enc;
    for (size_t i = 0; i < bytes.size(); i += 3) {
        unsigned v = (unsigned char)bytes[i] << 16 | (i + 1 < bytes.size() ? (unsigned char)bytes[i + 1] << 8 : 0) | (i + 2 < bytes.size() ? (unsigned char)bytes[i + 2] : 0);
        enc += (wchar_t)B64[(v >> 18) & 63]; enc += (wchar_t)B64[(v >> 12) & 63];
        enc += i + 1 < bytes.size() ? (wchar_t)B64[(v >> 6) & 63] : L'=';
        enc += i + 2 < bytes.size() ? (wchar_t)B64[v & 63] : L'=';
    }
    RunHidden(L"powershell.exe -NoProfile -ExecutionPolicy Bypass -EncodedCommand " + enc, 30000);
}
// "Open in place of the Windows desktop" (issue #39): WacOSShell becomes this user's Windows shell
// (HKCU\...\Winlogon, Shell value). It opens right at login, in the place where Explorer would open, and the Shell puts Explorer
// in the background alone (mesa.cpp, StartExplorer). When turned off, the value is erased and is valid for Windows (explorer.exe).
static const wchar_t* WINLOGON_K = L"Software\\Microsoft\\Windows NT\\CurrentVersion\\Winlogon";
static bool ShellDoWindows() {
    wchar_t b[1024]; DWORD cb = sizeof(b);
    if (RegGetValueW(HKEY_CURRENT_USER, WINLOGON_K, L"Shell", RRF_RT_REG_SZ, nullptr, b, &cb) != ERROR_SUCCESS) return false;
    std::wstring v = b; for (auto& c : v) c = (wchar_t)towlower(c);
    return v.find(L"wacosshell.exe") != std::wstring::npos || v.find(L"sequoiashell.exe") != std::wstring::npos;
}
// The value that was already there (another user's custom shell) is stored in winlogon_shell_antes and returns to
// turn off; Before it was overwritten and, when turned off, it was erased. Turning off only changes the value when it is that of WacOS.
static void SetShellDoWindows(bool on) {
    if (!on) {
        if (!ShellDoWindows()) return;
        std::wstring antes = Setting(L"winlogon_shell_antes", L"");
        if (antes.empty()) RegDeleteKeyValueW(HKEY_CURRENT_USER, WINLOGON_K, L"Shell");
        else RegSetKeyValueW(HKEY_CURRENT_USER, WINLOGON_K, L"Shell", REG_SZ, antes.c_str(), (DWORD)(antes.size() + 1) * 2);
        SetSetting(L"winlogon_shell_antes", L"");
        return;
    }
    std::wstring exe = BinDir() + L"\\WacOSShell.exe";
    if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    int r = MessageBoxW(GetActiveWindow(),
        Tr(L"No próximo login, o WacOS abre no lugar da área de trabalho do Windows, antes do Explorador, sem a tela do Windows "
           L"aparecer antes. O Explorador continua rodando no fundo.\n\nSe algo der errado, aperte Ctrl+Alt+Shift+F11 para voltar ao "
           L"Explorador, ou desligue esta opção. Desinstalar o WacOS também desfaz isso."),
        Tr(L"Abrir no lugar da área de trabalho do Windows?"), MB_OKCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2);
    if (r != IDOK) return;
    if (!ShellDoWindows()) {  // what was before (empty = the Windows one)
        wchar_t b[1024] = {}; DWORD cb = sizeof(b);
        bool tem = RegGetValueW(HKEY_CURRENT_USER, WINLOGON_K, L"Shell", RRF_RT_REG_SZ, nullptr, b, &cb) == ERROR_SUCCESS && b[0];
        SetSetting(L"winlogon_shell_antes", tem ? std::wstring(b) : std::wstring());
    }
    std::wstring v = L"\"" + exe + L"\"";
    RegSetKeyValueW(HKEY_CURRENT_USER, WINLOGON_K, L"Shell", REG_SZ, v.c_str(), (DWORD)(v.size() + 1) * 2);
}
static void TurnShellOff() {
    int r = MessageBoxW(GetActiveWindow(),
        Tr(L"O WacOS vai fechar agora e não vai mais abrir ao entrar no Windows. A barra de tarefas e o "
           L"Explorador do Windows voltam como antes, e as pastas voltam a abrir no Explorador.\n\n"
           L"Para usar de novo: abra \"WacOS\" no Menu Iniciar."),
        Tr(L"Desligar o WacOS?"), MB_OKCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2);
    if (r != IDOK) return;
    SetShellAutoStart(false);
    g_autoStart = 0;
    SetShellDoWindows(false);  // the next login opens the Explorer again
    RunHidden(L"\"" + BinDir() + L"\\WacOSFinder.exe\" --padrao off --quieto");  // folders return to Explorer
    SetSetting(L"finder_padrao", L"0");
    SetSetting(L"finder_volta", L"1");  // the Shell, when opened again, reconnects the Finder (issue #1: Win+E was in the Explorer)
    if (HWND h = FindWindowW(L"ShellMensagens", nullptr)) PostMessageW(h, WM_HOTKEY, 1, 0);  // the same as "exit shell"
}

Page Geral() {
    Page p;
    if (Setting(L"liquid_glass", L"0") == L"1" && Setting(L"golden_gate", L"0") == L"1") {
        // macOS 27 (Settings-General capture, 2x): 163.5 card at top with 50 icon (center at 50), "General" at
        // bold 22 (center at 99) and gray description 13 centered below
        Row hero; hero.kind = Kind::Custom; hero.height = 163.5f;
        hero.draw = [](Ctx& c, D2D1_RECT_F rr) {
            float cx = (rr.left + rr.right) / 2;
            Tile(c, D2D1::RectF(cx - 25, rr.top + 25, cx + 25, rr.top + 75), 0xE713, C_GRAY, L"gearshape.fill");
            static IDWriteTextFormat* tfBig = nullptr;
            if (!tfBig) { IDWriteFactory* dw = nullptr; DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)&dw);
                if (dw) { cjk::Format(dw, L"SF Pro Display", nullptr, DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 22, L"", &tfBig); dw->Release(); }
                if (tfBig) { tfBig->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER); tfBig->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER); } }
            if (tfBig) Text(c, L"Geral", D2D1::RectF(rr.left, rr.top + 85, rr.right, rr.top + 113), tfBig, c.text);
            DWRITE_WORD_WRAPPING ww = c.noteCenter->GetWordWrapping();
            c.noteCenter->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
            Text(c, L"Gerencie a configuração geral e as preferências do computador, como atualizações de software, idioma, compartilhamento e mais.",
                 D2D1::RectF(rr.left + 30, rr.top + 106, rr.right - 30, rr.top + 146), c.noteCenter, c.text2);
            c.noteCenter->SetWordWrapping(ww);
        };
        p.groups.push_back(G({ hero }));
    }
    p.groups.push_back(G({ Link(L"Sobre", [] { Push(L"Sobre", Sobre); }, 0xE7F4, C_GRAY),
                           Link(L"Atualização de Software", [] { Push(L"Atualização de Software", Atualizacao); }, 0xE895, C_GRAY) }));
    p.groups.push_back(G({ Link(L"Armazenamento", [] { Push(L"Armazenamento", Armazenamento); }, 0xEDA2, C_GRAY) }));
    p.groups.push_back(G({ Uri(L"Compartilhamento por Proximidade", L"ms-settings:crossdevice", 0xE72D, C_BLUE),
                           Link(L"Itens de Início", [] { Push(L"Itens de Início", Inicio); }, 0xE8FD, C_GRAY) }));
    // WacOS language (language=<code> in settings.txt, language.h): the Shell changes on the fly; this app too;
    // other open apps read the language when opened. Each language appears with its name in the language itself.
    std::vector<std::wstring> langs;
    for (int l : idioma::kMenuOrder) langs.push_back(idioma::kInfo[l].native);
    Row lang = Popup(L"Idioma", langs, [] {
                         int cur = idioma::FromCode(Setting(L"idioma", L"en"));
                         for (int i = 0; i < idioma::COUNT; i++) if (idioma::kMenuOrder[i] == cur) return i;
                         return 0;
                     },
                     [](int i) {
                         int l = idioma::kMenuOrder[std::clamp(i, 0, idioma::COUNT - 1)];
                         SetSetting(L"idioma", idioma::kInfo[l].code);
                         idioma::Set(l);
                         SetWindowTextW(Window(), TrPick(L"Ajustes do Sistema", L"System Settings"));
                         Rebuild();
                     });
    lang.icon = 0xE774; lang.iconColor = C_BLUE;
    p.groups.push_back(G({ lang, Note(L"O Shell muda na hora. Os apps abertos (Finder, Notas, Terminal…) mudam ao serem reabertos.") },
                         L"Idioma do WacOS"));
    p.groups.push_back(G({ Uri(L"Idioma e Região", L"ms-settings:regionlanguage", 0xE774, C_BLUE),
                           Link(L"Data e Hora", [] { Push(L"Data e Hora", DataHora); }, 0xE787, C_BLUE) }));
    p.groups.push_back(G({ Uri(L"Compartilhamento", L"ms-settings:sharedexperiences", 0xE72D, C_GRAY),
                           Uri(L"Histórico de Arquivos", L"control.exe /name Microsoft.FileHistory", 0xE81C, C_GREEN),
                           Uri(L"Transferir ou Redefinir", L"ms-settings:recovery", 0xE777, C_GRAY) }));
    p.groups.push_back(G({ Toggle(L"Abrir ao entrar no Windows", [] { return ShellAutoStartCached(); }, [](bool on) { SetShellAutoStartAsync(on); }),
                           Toggle(L"Abrir pastas no Finder", [] { return Setting(L"finder_padrao", L"1") == L"1"; },
                                  [](bool on) {
                                      SetSetting(L"finder_padrao", on ? L"1" : L"0");
                                      // in a thread: Finder writes to the Registry and Settings waits for up to 15 s while stopped
                                      std::thread([on] { RunHidden(L"\"" + BinDir() + L"\\WacOSFinder.exe\" --quieto --padrao " + (on ? L"on" : L"off")); }).detach();
                                  }, L"Downloads do navegador, \"Mostrar na pasta\" e o Win+E também"),
                           // Just the Dock and the menu bar (modo=dock, shell::SoDock): the rest is up to Windows. Folders return to
                           // Explorer (the "Open folders in Finder" from before is saved and returns to full mode). Restarts the shell.
                           Popup(L"Modo do WacOS", { L"Completo", L"Só o Dock e a barra de menus" },
                                 [] { return Setting(L"modo", L"completo") == L"dock" ? 1 : 0; },
                                 [](int i) {
                                     bool dock = i == 1;
                                     if (dock == (Setting(L"modo", L"completo") == L"dock")) return;
                                     if (dock) {
                                         SetSetting(L"finder_padrao_antes", Setting(L"finder_padrao", L"1"));
                                         SetSetting(L"finder_padrao", L"0");
                                         RunHidden(L"\"" + BinDir() + L"\\WacOSFinder.exe\" --quieto --padrao off");
                                     } else if (Setting(L"finder_padrao_antes", L"1") == L"1") {
                                         SetSetting(L"finder_padrao", L"1");
                                         RunHidden(L"\"" + BinDir() + L"\\WacOSFinder.exe\" --quieto --padrao on");
                                     }
                                     SetSetting(L"modo", dock ? L"dock" : L"completo");
                                     static UINT msg = RegisterWindowMessageW(L"ShellReiniciar");
                                     HWND sh = FindWindowExW(HWND_MESSAGE, nullptr, L"ShellMensagens", nullptr);
                                     if (!sh) sh = FindWindowW(L"ShellMensagens", nullptr);
                                     if (sh) PostMessageW(sh, msg, 0, 0);
                                 }),
                           // restarts only the Shell (bar, Dock, table, glass): the same as "ShellRestart" that the update uses
                           Button(L"Reiniciar o WacOS", L"Reiniciar", [] {
                               static UINT msg = RegisterWindowMessageW(L"ShellReiniciar");
                               HWND sh = FindWindowExW(HWND_MESSAGE, nullptr, L"ShellMensagens", nullptr);
                               if (!sh) sh = FindWindowW(L"ShellMensagens", nullptr);
                               if (sh) PostMessageW(sh, msg, 0, 0);
                               else ShellExecuteW(nullptr, L"open", (BinDir() + L"\\WacOSShell.exe").c_str(), nullptr, nullptr, SW_SHOWNORMAL);  // the shell is not running: open
                           }, L"Fecha e abre de novo a barra de menus, o Dock, a mesa e o vidro, sem sair do Windows. Os seus apps continuam abertos."),
                           Button(L"Parar de usar o WacOS", L"Desligar…", [] { TurnShellOff(); },
                                  L"Fecha o Shell e devolve a barra de tarefas e o Explorador do Windows") }, L"WacOS",
                         L"Só o Dock e a barra de menus: a área de trabalho, as pastas, o Alt+Tab, a tecla Windows, a captura de tela e as barras de título ficam com o Windows."));
    return p;
}

// ================= Accessibility
Page Acessibilidade() {
    Page p;
    p.groups.push_back(G({ Uri(L"Narrador", L"ms-settings:easeofaccess-narrator", 0xE7F5, C_DARK),
                           Uri(L"Lupa", L"ms-settings:easeofaccess-magnifier", 0xE71E, C_DARK),
                           Uri(L"Tela", L"ms-settings:easeofaccess-display", 0xE7F4, C_BLUE),
                           Uri(L"Tamanho do Texto", L"ms-settings:easeofaccess-display", 0xE8D2, C_BLUE),
                           Uri(L"Filtros de Cor", L"ms-settings:easeofaccess-colorfilter", 0xE790, C_ORANGE) }, L"Visão"));
    p.groups.push_back(G({ Uri(L"Áudio", L"ms-settings:easeofaccess-audio", 0xE767, C_PINK),
                           Uri(L"Legendas", L"ms-settings:easeofaccess-closedcaptioning", 0xE7F0, C_GRAY) }, L"Audição"));
    p.groups.push_back(G({ Uri(L"Controle por Voz", L"ms-settings:easeofaccess-speechrecognition", 0xE720, C_BLUE),
                           Uri(L"Teclado", L"ms-settings:easeofaccess-keyboard", 0xE765, C_GRAY),
                           Uri(L"Ponteiro do Mouse", L"ms-settings:easeofaccess-mousepointer", 0xE962, C_GRAY) }, L"Motor"));
    // Reduce Mac Motion (Accessibility > Display): Windows, Spotlight, and Notification Center appear instantly,
    // Control Center with fade only (measured on macOS 26; Shell: anim::reduceMotion)
    p.groups.push_back(G({ Toggle(L"Reduzir movimento", [] { return Setting(L"reduzir_movimento", L"0") == L"1"; },
                                  [](bool v) { SetSetting(L"reduzir_movimento", v ? L"1" : L"0"); Rebuild(); },
                                  L"Troca os movimentos e as mudanças de tamanho por cortes secos ou fades curtos.") }, L"Movimento"));
    return p;
}

// ================= Appearance
const std::vector<std::pair<std::wstring, UINT32>> ACCENTS = {
    { L"multicor", 0 }, { L"azul", 0x007AFF }, { L"roxo", 0x953D96 }, { L"rosa", 0xF74F9E }, { L"vermelho", 0xE0383E },
    { L"laranja", 0xF7821B }, { L"amarelo", 0xFCB827 }, { L"verde", 0x62BA46 }, { L"grafite", 0x8C8C8C } };
const wchar_t* ACCENT_NAMES[] = { L"Multicor", L"Azul", L"Roxo", L"Rosa", L"Vermelho", L"Laranja", L"Amarelo", L"Verde", L"Grafite" };

Page TransparenciaEfeitos();

Row TemaRow() {
    // Topic: Sequoia's glass, macOS Tahoe's Liquid Glass, or macOS Golden Gate (macOS 27: the Tahoe with buttons
    // Aqua glass, a single, smaller corner on all windows and transparency control). Golden Gate =
    // liquid_glass=1 + golden_gate=1, so everything that only knows the Tahoe continues to work. Glass details in
    // Transparency and Effects.
    // Mac OS X Leopard (10.5, 2007) = leopard=1 WITHOUT liquid_glass: Sequoia underneath (anything that doesn't
    // Leopard continues in the Sequoia look) and, above, Aqua from 2007: clear menu bar with graphite apple, Dock
    // on a mirrored shelf, gel buttons and metallic gray bars. Turning the Liquid Glass on elsewhere turns off the
    // Leopard alone (leopard is only valid with liquid_glass=0).
    // Released on 11/20/2026 (previously it only appeared with leopard_previa=1): the package includes icons\leopard and cursor\Leopard.
    // user order: newest first (0 Golden Gate, 1 Tahoe, 2 Sequoia, 3 Leopard)
    std::vector<std::wstring> temas = { L"macOS Golden Gate", L"macOS Tahoe", L"macOS Sequoia", L"Mac OS X Leopard" };
    return Popup(L"Tema", temas,
                     [] {
                         if (Setting(L"liquid_glass", L"0") != L"1") return Setting(L"leopard", L"0") == L"1" ? 3 : 2;
                         return Setting(L"golden_gate", L"0") == L"1" ? 0 : 1;
                     },
                     [](int i) {
                         if (i == 0) SetSetting(L"liquid_estilo", L"nitido");  // the Golden Gate glass is the slider
                         SetSetting(L"leopard", i == 3 ? L"1" : L"0");
                         SetSetting(L"golden_gate", i == 0 ? L"1" : L"0");
                         SetSetting(L"liquid_glass", i == 0 || i == 1 ? L"1" : L"0");
                         // user's wallpaper never changes when switching themes (user asked for it)
                         Rebuild();
                     });
}

Row GlassEstiloRow(bool title = true) {  // title = false: under the photo of the new page, which already has the title
    Row glass; glass.kind = Kind::Custom; glass.height = 96;
    glass.enabled = Setting(L"reduzir_transparencia", L"0") != L"1";
    glass.draw = [title](Ctx& c, D2D1_RECT_F rr) {
        if (title) Text(c, L"Liquid Glass", D2D1::RectF(rr.left + 10, rr.top + 8, rr.left + 160, rr.top + 28), c.body, c.text);
        const wchar_t* names[2] = { L"Transparente", L"Tingido" };
        int cur = Setting(L"liquid_estilo", L"nitido") == L"tingido" ? 1 : 0;
        float w = 66, h = 44, gap = 16, x = rr.right - 10 - 2 * w - gap;
        for (int k = 0; k < 2; k++, x += w + gap) {
            D2D1_RECT_F t = D2D1::RectF(x, rr.top + 12, x + w, rr.top + 12 + h);
            // colored wallpaper behind and a glass plate on top: clear (transparent) or matte (tinted)
            ID2D1GradientStopCollection* gs = nullptr;
            D2D1_GRADIENT_STOP st[2] = { { 0, D2D1::ColorF(0.30f, 0.55f, 0.98f, 1) }, { 1, D2D1::ColorF(0.95f, 0.50f, 0.55f, 1) } };
            c.dc->CreateGradientStopCollection(st, 2, &gs);
            ID2D1LinearGradientBrush* lg = nullptr;
            if (gs) c.dc->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({ t.left, t.top }, { t.right, t.bottom }), gs, &lg);
            if (lg) { c.dc->FillRoundedRectangle(D2D1::RoundedRect(t, 6, 6), lg); lg->Release(); }
            if (gs) gs->Release();
            D2D1_RECT_F pl = D2D1::RectF(t.left + 9, t.top + 9, t.right - 9, t.bottom - 9);
            c.br->SetColor(k == 0 ? D2D1::ColorF(1, 1, 1, 0.18f) : (c.dark ? D2D1::ColorF(0.16f, 0.16f, 0.17f, 0.82f) : D2D1::ColorF(0.97f, 0.97f, 0.98f, 0.85f)));
            c.dc->FillRoundedRectangle(D2D1::RoundedRect(pl, 8, 8), c.br);
            c.br->SetColor(D2D1::ColorF(1, 1, 1, 0.75f));
            c.dc->DrawRoundedRectangle(D2D1::RoundedRect(pl, 8, 8), c.br, 0.8f);
            if (k == cur) { c.br->SetColor(c.accent); c.dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(t.left - 3, t.top - 3, t.right + 3, t.bottom + 3), 8, 8), c.br, 2.5f); }
            Text(c, names[k], D2D1::RectF(t.left - 12, t.bottom + 6, t.right + 12, t.bottom + 24), c.noteCenter, k == cur ? c.text : c.text2);
        }
    };
    glass.clickAt = [](D2D1_POINT_2F pt, D2D1_RECT_F rr) {
        float w = 66, gap = 16, x = rr.right - 10 - 2 * w - gap;
        for (int k = 0; k < 2; k++, x += w + gap)
            if (pt.x >= x - 6 && pt.x <= x + w + 6) { SetSetting(L"liquid_estilo", k == 0 ? L"nitido" : L"tingido"); Rebuild(); }
    };
    return glass;
}

Page AparenciaGolden();
Page AparenciaLeopard();
Page Aparencia() {
    // Mac OS X Leopard: 10.5's Appearance panel (Aqua pop-ups instead of modern macOS thumbnails)
    if (Setting(L"leopard", L"0") == L"1" && Setting(L"liquid_glass", L"0") != L"1") return AparenciaLeopard();
    // the macOS 27 page is valid for the three themes (the user requested): on the Tahoe the photo is chosen Transparent /
    // Dyed in place of control; in Sequoia (without Liquid Glass) just Appearance, Theme and the rest. The old one is in reserve.
    if (true) return AparenciaGolden();
    Page p;
    Row modes; modes.kind = Kind::Custom; modes.height = 108;
    auto modeIdx = [] { return Setting(L"aparencia_auto", L"0") == L"1" ? 0 : sys::Theme() == 0 ? 1 : 2; };
    modes.draw = [modeIdx](Ctx& c, D2D1_RECT_F rr) {
        Text(c, L"Aparência", D2D1::RectF(rr.left + 10, rr.top + 8, rr.left + 140, rr.top + 28), c.body, c.text);
        const wchar_t* names[3] = { L"Automático", L"Claro", L"Escuro" };
        int cur = modeIdx();
        float w = 66, h = 44, gap = 16, x = rr.right - 10 - 3 * w - 2 * gap;
        for (int k = 0; k < 3; k++) {
            D2D1_RECT_F t = D2D1::RectF(x, rr.top + 14, x + w, rr.top + 14 + h);
            // thumbnail: background + light/dark window (automatic: half of each)
            auto mini = [&](bool dark, D2D1_RECT_F clip) {
                c.dc->PushAxisAlignedClip(clip, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                c.br->SetColor(dark ? D2D1::ColorF(0.12f, 0.2f, 0.42f, 1) : D2D1::ColorF(0.45f, 0.68f, 0.95f, 1));
                c.dc->FillRoundedRectangle(D2D1::RoundedRect(t, 6, 6), c.br);
                D2D1_RECT_F win = D2D1::RectF(t.left + 10, t.top + 8, t.right - 10, t.bottom - 6);
                c.br->SetColor(dark ? D2D1::ColorF(0.17f, 0.17f, 0.18f, 1) : D2D1::ColorF(0.97f, 0.97f, 0.97f, 1));
                c.dc->FillRoundedRectangle(D2D1::RoundedRect(win, 3, 3), c.br);
                c.br->SetColor(dark ? D2D1::ColorF(0.3f, 0.3f, 0.32f, 1) : D2D1::ColorF(0.85f, 0.85f, 0.86f, 1));
                c.dc->FillRectangle(D2D1::RectF(win.left, win.top + 3, win.left + 12, win.bottom - 1), c.br);
                c.br->SetColor(c.accent);
                c.dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(win.left + 16, win.top + 6, win.left + 32, win.top + 10), 2, 2), c.br);
                c.dc->PopAxisAlignedClip();
            };
            if (k == 0) { mini(false, D2D1::RectF(t.left, t.top, (t.left + t.right) / 2, t.bottom)); mini(true, D2D1::RectF((t.left + t.right) / 2, t.top, t.right, t.bottom)); }
            else mini(k == 2, t);
            if (k == cur) { c.br->SetColor(c.accent); c.dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(t.left - 3, t.top - 3, t.right + 3, t.bottom + 3), 8, 8), c.br, 2.5f); }
            Text(c, names[k], D2D1::RectF(t.left - 10, t.bottom + 6, t.right + 10, t.bottom + 24), c.noteCenter, k == cur ? c.text : c.text2);
            x += w + gap;
        }
    };
    modes.clickAt = [](D2D1_POINT_2F pt, D2D1_RECT_F rr) {
        float w = 66, gap = 16, x = rr.right - 10 - 3 * w - 2 * gap;
        for (int k = 0; k < 3; k++, x += w + gap) {
            if (pt.x < x - 6 || pt.x > x + w + 6) continue;
            if (k == 0) {  // automatic: bright during the day, dark at night (Shell switches at the right time)
                SetSetting(L"aparencia_auto", L"1");
                SYSTEMTIME st; GetLocalTime(&st);
                sys::SetTheme(st.wHour >= 7 && st.wHour < 19 ? 0 : 1);
            } else {
                SetSetting(L"aparencia_auto", L"0");
                sys::SetTheme(k == 1 ? 0 : 1);
            }
            SetSetting(L"tema", L"auto");
            Rebuild();
        }
    };
    Row acc; acc.kind = Kind::Custom; acc.height = 56;
    acc.draw = [](Ctx& c, D2D1_RECT_F rr) {
        Text(c, L"Cor de destaque", D2D1::RectF(rr.left + 10, rr.top, rr.left + 160, rr.top + 38), c.body, c.text);
        std::wstring cur = Setting(L"destaque", L"azul");
        float x = rr.right - 10 - 9 * 22 + 8;
        for (int k = 0; k < 9; k++, x += 22) {
            D2D1_POINT_2F m{ x, rr.top + 19 };
            if (k == 0) {  // multicolor: rainbow
                const UINT32 cols[6] = { 0xE0383E, 0xF7821B, 0xFCB827, 0x62BA46, 0x007AFF, 0x953D96 };
                for (int s = 0; s < 6; s++) {
                    c.br->SetColor(D2D1::ColorF(((cols[s] >> 16) & 255) / 255.f, ((cols[s] >> 8) & 255) / 255.f, (cols[s] & 255) / 255.f, 1));
                    c.dc->PushAxisAlignedClip(D2D1::RectF(m.x - 8 + s * 16 / 6.f, m.y - 8, m.x - 8 + (s + 1) * 16 / 6.f, m.y + 8), D2D1_ANTIALIAS_MODE_ALIASED);
                    c.dc->FillEllipse(D2D1::Ellipse(m, 8, 8), c.br);
                    c.dc->PopAxisAlignedClip();
                }
            } else {
                UINT32 col = ACCENTS[k].second;
                c.br->SetColor(D2D1::ColorF(((col >> 16) & 255) / 255.f, ((col >> 8) & 255) / 255.f, (col & 255) / 255.f, 1));
                c.dc->FillEllipse(D2D1::Ellipse(m, 8, 8), c.br);
            }
            c.br->SetColor(D2D1::ColorF(0, 0, 0, 0.12f));
            c.dc->DrawEllipse(D2D1::Ellipse(m, 8, 8), c.br, 0.6f);
            if (ACCENTS[k].first == cur) { c.br->SetColor(D2D1::ColorF(1, 1, 1, 1)); c.dc->FillEllipse(D2D1::Ellipse(m, 3, 3), c.br); }
        }
        std::wstring name = L"Azul";
        for (int k = 0; k < 9; k++) if (ACCENTS[k].first == cur) name = ACCENT_NAMES[k];
        c.note->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
        Text(c, name, D2D1::RectF(rr.left, rr.top + 30, rr.right - 10, rr.top + 48), c.note, c.text2);
        c.note->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    };
    acc.clickAt = [](D2D1_POINT_2F pt, D2D1_RECT_F rr) {
        float x = rr.right - 10 - 9 * 22 + 8;
        for (int k = 0; k < 9; k++, x += 22)
            if (std::fabs(pt.x - x) <= 10 && std::fabs(pt.y - (rr.top + 19)) <= 10) { SetSetting(L"destaque", ACCENTS[k].first);  /* multicolor stays multicolor (issue #240); the color is blue */ Rebuild(); }
    };
    Row tema = TemaRow();
    // the Theme is always free: with "Reduce transparency" the glass only becomes opaque (like on Mac)
    bool tahoeOn = Setting(L"liquid_glass", L"0") == L"1";
    if (!tahoeOn) { p.groups.push_back(G({ tema, modes, acc })); }
    else {
        // macOS 26 (Appearance): "Liquid Glass" with choice of Clear/Tyed (26.1) and "Icons and Widgets Style"
        // in thumbnails — Standard, Dark, Transparent (the translucent mode), and Tinted. Fine transparency remains in
        // Transparency and Effects.
        Row glass = GlassEstiloRow();
        p.groups.push_back(G({ tema, modes, glass }));
        static const wchar_t* ESTILOS[] = { L"padrao", L"escuro", L"transparente", L"tingido" };
        Row icons; icons.kind = Kind::Custom; icons.height = 96;
        icons.draw = [](Ctx& c, D2D1_RECT_F rr) {
            Text(c, L"Estilo de ícones e widgets", D2D1::RectF(rr.left + 10, rr.top + 8, rr.left + 200, rr.top + 28), c.body, c.text);
            const wchar_t* names[4] = { L"Padrão", L"Escuro", L"Transparente", L"Tingido" };
            std::wstring v = Setting(L"estilo_icones", L"padrao");
            int cur = 0;
            for (int k = 0; k < 4; k++) if (v == ESTILOS[k]) cur = k;
            float w = 52, h = 44, gap = 14;
            float rot = 0;
            for (int k = 0; k < 4; k++) rot = std::max(rot, LarguraRotulo(names[k], c.noteCenter));
            gap = std::max(gap, rot + 6 - w);
            g_estiloCelula = w + gap;
            float x = rr.right - 10 - 4 * w - 3 * gap;
            for (int k = 0; k < 4; k++, x += w + gap) {
                D2D1_RECT_F t = D2D1::RectF(x, rr.top + 12, x + w, rr.top + 12 + h);
                c.br->SetColor(c.dark ? D2D1::ColorF(0.22f, 0.22f, 0.24f, 1) : D2D1::ColorF(0.88f, 0.89f, 0.92f, 1));
                c.dc->FillRoundedRectangle(D2D1::RoundedRect(t, 6, 6), c.br);
                // the example icon (rounded square with a leaf) in each style
                float s = 28, cx = (t.left + t.right) / 2, cy = (t.top + t.bottom) / 2;
                D2D1_RECT_F ic = D2D1::RectF(cx - s / 2, cy - s / 2, cx + s / 2, cy + s / 2);
                D2D1_COLOR_F bg, fg;
                if (k == 0) { bg = D2D1::ColorF(1, 1, 1, 1); fg = D2D1::ColorF(0.20f, 0.70f, 0.30f, 1); }
                else if (k == 1) { bg = D2D1::ColorF(0.13f, 0.13f, 0.14f, 1); fg = D2D1::ColorF(0.30f, 0.82f, 0.42f, 1); }
                else if (k == 2) { bg = D2D1::ColorF(1, 1, 1, c.dark ? 0.16f : 0.45f); fg = D2D1::ColorF(1, 1, 1, 0.92f); }
                else { bg = D2D1::ColorF(c.accent.r * 0.35f, c.accent.g * 0.35f, c.accent.b * 0.35f, 1); fg = c.accent; }
                c.br->SetColor(bg);
                c.dc->FillRoundedRectangle(D2D1::RoundedRect(ic, 7, 7), c.br);
                if (k == 2) { c.br->SetColor(D2D1::ColorF(1, 1, 1, 0.8f)); c.dc->DrawRoundedRectangle(D2D1::RoundedRect(ic, 7, 7), c.br, 0.8f); }
                c.br->SetColor(fg);
                c.dc->FillEllipse(D2D1::Ellipse({ cx, cy }, 7, 7), c.br);
                if (k == cur) { c.br->SetColor(c.accent); c.dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(t.left - 3, t.top - 3, t.right + 3, t.bottom + 3), 8, 8), c.br, 2.5f); }
                Text(c, names[k], D2D1::RectF(t.left - gap / 2, t.bottom + 6, t.right + gap / 2, t.bottom + 24), c.noteCenter, k == cur ? c.text : c.text2);
            }
        };
        icons.clickAt = [](D2D1_POINT_2F pt, D2D1_RECT_F rr) {
            float w = 52, gap = std::max(14.f, g_estiloCelula - w), x = rr.right - 10 - 4 * w - 3 * gap;
            for (int k = 0; k < 4; k++, x += w + gap)
                if (pt.x >= x - 5 && pt.x <= x + w + 5) { SetSetting(L"estilo_icones", ESTILOS[k]); Rebuild(); }
        };
        p.groups.push_back(G({ acc, icons }, L"Tema"));
    }
    // scrollbars: "Always" = Windows bars always visible (DynamicScrollbars = 0)
    p.groups.push_back(G({ Popup(L"Mostrar barras de rolagem", { L"Ao rolar", L"Sempre" },
                                 [] { DWORD v = 1, cb = sizeof(v); RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\Accessibility", L"DynamicScrollbars", RRF_RT_REG_DWORD, nullptr, &v, &cb); return v ? 0 : 1; },
                                 [](int i) {
                                     DWORD v = i == 0 ? 1 : 0;
                                     RegSetKeyValueW(HKEY_CURRENT_USER, L"Control Panel\\Accessibility", L"DynamicScrollbars", REG_DWORD, &v, sizeof(v));
                                     SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, (LPARAM)L"Accessibility", SMTO_ABORTIFHUNG, 200, nullptr);
                                 }) }));
    if (Setting(L"liquid_glass", L"0") == L"1") p.groups.back().title = L"Janelas";
    p.groups.push_back(G({ Link(L"Transparência e Efeitos", [] { Push(L"Transparência e Efeitos", TransparenciaEfeitos); }, 0xE790, C_BLUE) }));
    return p;
}

// ================= Appearance in macOS 27 Golden Gate
// Copiada da captura 2x dos Ajustes do macOS 27 (512 Pixels, Settings-Appearance.png), medidas em pt a partir da
// box (see Documents\macOS27-Theme-Reference\MEDIDAS.md):
//   box 1: Appearance (85.5) with thumbnails 71.5 x 48.5 pitch 82 (Light, Dark, Auto), the last one at 11 of the
//            edge, 10.5 from top, labels centered at 69; Liquid Glass (196 + 36) with photo 267.5 x 179.5 at 10 da
//            borda e 11 do alto, e o controle (trilho a 213 / 33,5 das bordas)
//   "Theme" (57.5 between boxes); box 2: Color (61) with 23.5 dots, step 36, the last one at 21.75 from the edge and the
//            centro a 21,25 do alto, nome da escolhida embaixo; Cor do realce do texto (37,5)
//   box 3: Icon and widget style (87.5) with 29.5 comics, step 51.5, 13 from the edge and 24 from the top, labels
//            at 54; Folder color (40). Menus: 16 dot, text at 8.5 from the edge and the round button at 13.5 from the edge.
static D2D1_COLOR_F GGRgb(UINT32 c, float a = 1) { return D2D1::ColorF(((c >> 16) & 255) / 255.f, ((c >> 8) & 255) / 255.f, (c & 255) / 255.f, a); }

// Text highlight color: Windows selection color (HKCU\Control Panel\Colors\Hilight + SetSysColors, valid immediately
// for classic programs). The original is saved in highlight_original on the first change and returns with "Automatic"
// (registrado em docs\registro-mudancas.txt).
static const UINT32 GG_REALCE[9] = { 0, 0x007AFF, 0x953D96, 0xF74F9E, 0xE0383E, 0xF7821B, 0xFFC726, 0x62BA46, 0x989898 };
static void GGAplicaRealce(int i) {
    wchar_t cur[64] = {}; DWORD cb = sizeof(cur);
    RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\Colors", L"Hilight", RRF_RT_REG_SZ, nullptr, cur, &cb);
    std::wstring orig = Setting(L"realce_original", L"");
    if (i <= 0) {
        if (orig.empty()) { SetSetting(L"realce_texto", L"0"); return; }
        int r = 0, g = 0, b = 0;
        if (swscanf_s(orig.c_str(), L"%d %d %d", &r, &g, &b) == 3) {
            RegSetKeyValueW(HKEY_CURRENT_USER, L"Control Panel\\Colors", L"Hilight", REG_SZ, orig.c_str(), (DWORD)((orig.size() + 1) * sizeof(wchar_t)));
            INT el = COLOR_HIGHLIGHT; COLORREF cr = RGB(r, g, b); SetSysColors(1, &el, &cr);
        }
        SetSetting(L"realce_original", L"");
        SetSetting(L"realce_texto", L"0");
        return;
    }
    if (orig.empty() && cur[0]) SetSetting(L"realce_original", cur);
    UINT32 c = GG_REALCE[i];
    int r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255;
    wchar_t v[32]; swprintf_s(v, L"%d %d %d", r, g, b);
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Control Panel\\Colors", L"Hilight", REG_SZ, v, (DWORD)((wcslen(v) + 1) * sizeof(wchar_t)));
    INT el = COLOR_HIGHLIGHT; COLORREF cr = RGB(r, g, b); SetSysColors(1, &el, &cr);
    SetSetting(L"realce_texto", std::to_wstring(i));
}

// "Use Aurora": that of the user's wallpaper collection (Images\Wallpapers macOS\Leopard) or, without it, what
// comes with WacOS (icones\leopard\aurora.jpg). Before, I only looked in the Profile Images folder: for those who didn't have the
// collection the button did nothing (11/21/2026).
static void UsarAurora() {
    const wchar_t* nome = L"\\Wallpapers macOS\\Leopard\\os-x-leopard-aurora-5120x3200-24048.jpg";
    std::vector<std::wstring> cands;
    wchar_t prof[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"USERPROFILE", prof, MAX_PATH)) cands.push_back(std::wstring(prof) + L"\\Pictures" + nome);
    PWSTR pics = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Pictures, 0, nullptr, &pics))) { cands.push_back(std::wstring(pics) + nome); CoTaskMemFree(pics); }
    wchar_t exe[MAX_PATH] = {}; GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring inst = exe; inst = inst.substr(0, inst.find_last_of(L'\\')); inst = inst.substr(0, inst.find_last_of(L'\\'));  // bin\ -> installation
    cands.push_back(inst + L"\\icones\\leopard\\aurora.jpg");
    for (auto& f : cands)
        if (GetFileAttributesW(f.c_str()) != INVALID_FILE_ATTRIBUTES) { sys::SetWallpaper(f); break; }
    Rebuild();
}

Page AparenciaGolden() {
    Page p;
    // ----Appearance: Light, Dark, Automatic
    Row modes; modes.kind = Kind::Custom; modes.height = 85.5f;
    auto modeIdx = [] { return Setting(L"aparencia_auto", L"0") == L"1" ? 2 : sys::Theme() == 0 ? 0 : 1; };
    modes.draw = [modeIdx](Ctx& c, D2D1_RECT_F rr) {
        Text(c, L"Aparência", D2D1::RectF(rr.left + 10, rr.top + 8, rr.left + 160, rr.top + 28), c.body, c.text);
        const wchar_t* names[3] = { L"Claro", L"Escuro", L"Automático" };
        int cur = modeIdx();
        float w = 71.5f, h = 48.5f, pitch = 82, x = rr.right - 11 - w - 2 * pitch;
        for (int k = 0; k < 3; k++, x += pitch) {
            D2D1_RECT_F t = D2D1::RectF(x, rr.top + 10.5f, x + w, rr.top + 10.5f + h);
            ID2D1Factory* fac = nullptr; c.dc->GetFactory(&fac);
            ID2D1RoundedRectangleGeometry* rg = nullptr; fac->CreateRoundedRectangleGeometry(D2D1::RoundedRect(t, 7, 7), &rg);
            c.dc->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), rg), nullptr);
            auto mini = [&](bool dark, D2D1_RECT_F clip) {
                c.dc->PushAxisAlignedClip(clip, D2D1_ANTIALIAS_MODE_ALIASED);
                // the blue macOS 27 thumbnails wallpaper (light: pale sky -> blue; dark: deep indigo)
                D2D1_GRADIENT_STOP st[3] = { { 0, dark ? D2D1::ColorF(0.33f, 0.33f, 0.72f, 1) : D2D1::ColorF(0.80f, 0.82f, 0.86f, 1) },
                                             { 0.55f, dark ? D2D1::ColorF(0.14f, 0.16f, 0.52f, 1) : D2D1::ColorF(0.35f, 0.58f, 0.92f, 1) },
                                             { 1, dark ? D2D1::ColorF(0.05f, 0.07f, 0.28f, 1) : D2D1::ColorF(0.10f, 0.36f, 0.85f, 1) } };
                ID2D1GradientStopCollection* gs = nullptr; ID2D1LinearGradientBrush* lb = nullptr;
                if (SUCCEEDED(c.dc->CreateGradientStopCollection(st, 3, &gs)) &&
                    SUCCEEDED(c.dc->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({ t.left, t.top }, { t.right, t.bottom }), gs, &lb)))
                    c.dc->FillRectangle(t, lb);
                if (lb) lb->Release();
                if (gs) gs->Release();
                // top left window with the bar in the highlight color
                D2D1_RECT_F top = D2D1::RectF(t.left + 3, t.top + 3, t.left + 44, t.top + 21);
                c.br->SetColor(dark ? D2D1::ColorF(0.10f, 0.10f, 0.22f, 0.85f) : D2D1::ColorF(1, 1, 1, 0.72f));
                c.dc->FillRoundedRectangle(D2D1::RoundedRect(top, 3.5f, 3.5f), c.br);
                c.br->SetColor(c.accent);
                c.dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(top.left + 3, top.top + 8, top.right - 3, top.top + 14), 1.5f, 1.5f), c.br);
                // bottom right window with three buttons
                D2D1_RECT_F win = D2D1::RectF(t.left + 19, t.top + 26, t.right + 6, t.bottom + 6);
                c.br->SetColor(dark ? D2D1::ColorF(0.07f, 0.07f, 0.09f, 1) : D2D1::ColorF(0.97f, 0.97f, 0.97f, 1));
                c.dc->FillRoundedRectangle(D2D1::RoundedRect(win, 5, 5), c.br);
                const UINT32 lights[3] = { 0xFF6159, 0xFEBC2E, 0x28C840 };
                for (int d = 0; d < 3; d++) {
                    c.br->SetColor(GGRgb(lights[d]));
                    c.dc->FillEllipse(D2D1::Ellipse({ win.left + 11 + d * 7.5f, win.top + 11 }, 2.6f, 2.6f), c.br);
                }
                c.dc->PopAxisAlignedClip();
            };
            if (k == 2) { mini(false, D2D1::RectF(t.left, t.top, (t.left + t.right) / 2, t.bottom)); mini(true, D2D1::RectF((t.left + t.right) / 2, t.top, t.right, t.bottom)); }
            else mini(k == 1, t);
            c.dc->PopLayer();
            if (rg) rg->Release();
            if (fac) fac->Release();
            c.br->SetColor(c.dark ? D2D1::ColorF(1, 1, 1, 0.12f) : D2D1::ColorF(0, 0, 0, 0.10f));
            c.dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(t.left + 0.25f, t.top + 0.25f, t.right - 0.25f, t.bottom - 0.25f), 7, 7), c.br, 0.5f);
            if (k == cur) { c.br->SetColor(c.accent); c.dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(t.left - 2, t.top - 2, t.right + 2, t.bottom + 2), 9, 9), c.br, 3); }
            // 11 pt label (chosen in bold), centered at 69 from the top of the line
            Text(c, names[k], D2D1::RectF(t.left - 20, rr.top + 61, t.right + 20, rr.top + 77), k == cur && c.noteBoldCenter ? c.noteBoldCenter : c.noteCenter, k == cur ? c.text : c.text2);
        }
    };
    modes.clickAt = [](D2D1_POINT_2F pt, D2D1_RECT_F rr) {
        float w = 71.5f, pitch = 82, x = rr.right - 11 - w - 2 * pitch;
        for (int k = 0; k < 3; k++, x += pitch) {
            if (pt.x < x - 4 || pt.x > x + w + 4) continue;
            if (k == 2) {  // automatic: bright during the day, dark at night (Shell switches at the right time)
                SetSetting(L"aparencia_auto", L"1");
                SYSTEMTIME st; GetLocalTime(&st);
                sys::SetTheme(st.wHour >= 7 && st.wHour < 19 ? 0 : 1);
            } else {
                SetSetting(L"aparencia_auto", L"0");
                sys::SetTheme(k == 0 ? 0 : 1);
            }
            SetSetting(L"tema", L"auto");
            Rebuild();
        }
    };
    // ----Liquid Glass: the photo with the example glass bar and the control below
    bool reduce = Setting(L"reduzir_transparencia", L"0") == L"1";
    const bool liquidOn = Setting(L"liquid_glass", L"0") == L"1", goldenOn = liquidOn && Setting(L"golden_gate", L"0") == L"1";
    Row prev; prev.kind = Kind::Custom; prev.height = 196;
    prev.enabled = !reduce;
    // issue #33 ("at Tahoe or Golden Gate, scrolling Appearance goes crazy"): the photo was searched for EVERY FRAME, and
    // where the photo of the Golden Gate does not exist (on the PC of the person who downloaded it) this asked Explorer for the wallpaper
    // COM, between processes, at each scrolling frame. It is now read once, when assembling the page.
    std::wstring photo;
    {
        wchar_t prof[MAX_PATH];
        if (GetEnvironmentVariableW(L"USERPROFILE", prof, MAX_PATH)) photo = std::wstring(prof) + L"\\Pictures\\Wallpapers macOS\\macOS 27\\macos-27-golden-4096x2160-27635.jpg";
        if (photo.empty() || GetFileAttributesW(photo.c_str()) == INVALID_FILE_ATTRIBUTES) photo = sys::Wallpaper();
    }
    prev.draw = [photo](Ctx& c, D2D1_RECT_F rr) {
        Text(c, L"Liquid Glass", D2D1::RectF(rr.left + 10, rr.top + 9.5f, rr.left + 160, rr.top + 29.5f), c.body, c.text);
        float w = 267.5f, h = 179.5f;
        D2D1_RECT_F t = D2D1::RectF(rr.right - 10 - w, rr.top + 11, rr.right - 10, rr.top + 11 + h);
        ID2D1Factory* fac = nullptr; c.dc->GetFactory(&fac);
        ID2D1RoundedRectangleGeometry* rg = nullptr; fac->CreateRoundedRectangleGeometry(D2D1::RoundedRect(t, 14, 14), &rg);
        c.dc->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), rg), nullptr);
        c.br->SetColor(D2D1::ColorF(0.45f, 0.62f, 0.80f, 1));
        c.dc->FillRectangle(t, c.br);
        D2D1_RECT_F card = D2D1::RectF(t.left, t.bottom - 34.5f, t.right, t.bottom);
        if (ID2D1Bitmap* b = BitmapFromFile(photo, 640)) {  // the photo occupies what is above the card
            auto s2 = b->GetSize();
            float ph = card.top - t.top, k = std::max(w / s2.width, ph / s2.height);
            float bw = s2.width * k, bh = s2.height * k, cx = (t.left + t.right) / 2, cy = t.top + ph / 2;
            c.dc->PushAxisAlignedClip(D2D1::RectF(t.left, t.top, t.right, card.top), D2D1_ANTIALIAS_MODE_ALIASED);
            c.dc->DrawBitmap(b, D2D1::RectF(cx - bw / 2, cy - bh / 2, cx + bw / 2, cy + bh / 2), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
            c.dc->PopAxisAlignedClip();
        }
        // bottom card (measured: 234,230,224 in light) with the title in bold, cut by the edge as in the reference
        c.br->SetColor(c.dark ? D2D1::ColorF(0.16f, 0.16f, 0.17f, 1) : GGRgb(0xEAE6E0));
        c.dc->FillRectangle(card, c.br);
        Text(c, L"Golden Gate Bridge", D2D1::RectF(card.left + 16.5f, card.top + 9, card.right - 10, card.top + 42), c.title, c.dark ? c.text : D2D1::ColorF(0, 0, 0, 0.85f));
        // barra de vidro: quanto mais para a direita o controle, mais opaco o vidro
        // Golden Gate: control; Tahoe: Clear (almost nothing) or Tinted (matte)
        float v = Setting(L"golden_gate", L"0") == L"1" ? std::clamp((float)_wtof(Setting(L"vidro_tinta", L"0.5").c_str()), 0.f, 1.f)
                                                        : Setting(L"liquid_estilo", L"nitido") == L"tingido" ? 0.85f : 0.15f;
        D2D1_COLOR_F fill = c.dark ? D2D1::ColorF(0.20f, 0.20f, 0.21f, 0.18f + 0.72f * v) : D2D1::ColorF(1, 1, 1, 0.28f + 0.66f * v);
        D2D1_COLOR_F ink = c.dark ? D2D1::ColorF(1, 1, 1, 0.9f) : D2D1::ColorF(0, 0, 0, 0.82f);
        auto pill = [&](D2D1_RECT_F q) {
            float rad = (q.bottom - q.top) / 2;
            c.br->SetColor(D2D1::ColorF(0, 0, 0, 0.08f));
            c.dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(q.left, q.top + 1, q.right, q.bottom + 1.5f), rad, rad), c.br);
            c.br->SetColor(fill);
            c.dc->FillRoundedRectangle(D2D1::RoundedRect(q, rad, rad), c.br);
            c.br->SetColor(D2D1::ColorF(1, 1, 1, c.dark ? 0.25f : 0.8f));
            c.dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(q.left + 0.5f, q.top + 0.5f, q.right - 0.5f, q.bottom - 0.5f), rad - 0.5f, rad - 0.5f), c.br, 0.8f);
        };
        float y0 = t.top + 8, hh = 36;
        D2D1_RECT_F g1 = D2D1::RectF(t.left + 8, y0, t.left + 8 + 73.5f, y0 + hh);
        D2D1_RECT_F g2 = D2D1::RectF(g1.right + 7.5f, y0, g1.right + 7.5f + hh, y0 + hh);
        D2D1_RECT_F g3 = D2D1::RectF(g2.right + 7.5f, y0, t.right - 8.5f, y0 + hh);
        pill(g1); pill(g2); pill(g3);
        c.br->SetColor(ink);
        simbolo::Draw(c.dc, L"square.and.arrow.up", D2D1::RectF(g1.left + 11, y0 + 8, g1.left + 29, y0 + 28), c.br);
        for (int k = 0; k < 3; k++) c.dc->FillEllipse(D2D1::Ellipse({ g1.left + 49.5f + k * 5.5f, y0 + hh / 2 }, 1.5f, 1.5f), c.br);
        c.dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(g2.left + 13, y0 + 13, g2.right - 8, y0 + 27), 3, 3), c.br, 1.5f);
        c.dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(g2.left + 9, y0 + 9, g2.right - 12, y0 + 23), 3, 3), c.br, 1.5f);
        simbolo::Draw(c.dc, L"magnifyingglass", D2D1::RectF(g3.left + 10, y0 + 11, g3.left + 24, y0 + 25), c.br);
        Text(c, L"Buscar", D2D1::RectF(g3.left + 32, y0, g3.right - 6, y0 + hh), c.body, c.dark ? D2D1::ColorF(1, 1, 1, 0.6f) : D2D1::ColorF(0, 0, 0, 0.5f));
        c.dc->PopLayer();
        if (rg) rg->Release();
        if (fac) fac->Release();
    };
    Row gg = Slider(L"", 0, 1, [] { return (float)_wtof(Setting(L"vidro_tinta", L"0.5").c_str()); },
                    [](float v) { wchar_t b[16]; swprintf_s(b, L"%.2f", v); SetSetting(L"vidro_tinta", b); Redraw(); }, L"", L"");
    gg.height = 36; gg.noLine = true; gg.gg = true; gg.enabled = !reduce;
    if (goldenOn) p.groups.push_back(G({ modes, prev, gg }));
    else if (liquidOn) { Row ge = GlassEstiloRow(false); ge.noLine = true; p.groups.push_back(G({ modes, prev, ge })); }
    else p.groups.push_back(G({ modes }));

    // ---- Tema: cor de destaque (Multicor + 10 cores; as do macOS 27 lidas na captura) e cor do realce do texto
    Row color; color.kind = Kind::Custom; color.height = 61;
    static const UINT32 GG_COLS[10] = { 0, 0x007AFF, 0x953D96, 0xF74F9E, 0xE0383E, 0xF7821B, 0xFFC726, 0x62BA46, 0x989898, 0x98A8D9 };
    static const wchar_t* GG_KEYS[10] = { L"multicor", L"azul", L"roxo", L"rosa", L"vermelho", L"laranja", L"amarelo", L"verde", L"grafite", L"lavanda" };
    static const wchar_t* GG_NAMES[10] = { L"Multicor", L"Azul", L"Roxo", L"Rosa", L"Vermelho", L"Laranja", L"Amarelo", L"Verde", L"Grafite", L"Lavanda" };
    color.draw = [](Ctx& c, D2D1_RECT_F rr) {
        Text(c, L"Cor", D2D1::RectF(rr.left + 10, rr.top + 8, rr.left + 120, rr.top + 28), c.body, c.text);
        std::wstring cur = Setting(L"destaque", L"azul");
        int sel = 1;
        for (int k = 0; k < 10; k++) if (cur == GG_KEYS[k]) sel = k;
        ID2D1Factory* f = nullptr; c.dc->GetFactory(&f);
        for (int k = 0; k < 10; k++) {
            D2D1_POINT_2F m{ rr.right - 21.75f - (9 - k) * 36.f, rr.top + 21.25f };
            if (k == 0) {  // multicolor: color wheel made into slices
                for (int s = 0; s < 36 && f; s++) {
                    float a0 = s * 10.f * 3.14159f / 180, a1 = (s + 1.2f) * 10.f * 3.14159f / 180;
                    float hue = s / 36.f;
                    float r = std::clamp(std::fabs(hue * 6 - 3) - 1, 0.f, 1.f), g = std::clamp(2 - std::fabs(hue * 6 - 2), 0.f, 1.f), b = std::clamp(2 - std::fabs(hue * 6 - 4), 0.f, 1.f);
                    ID2D1PathGeometry* pg = nullptr;
                    if (SUCCEEDED(f->CreatePathGeometry(&pg))) {
                        ID2D1GeometrySink* sk = nullptr;
                        if (SUCCEEDED(pg->Open(&sk))) {
                            sk->BeginFigure(m, D2D1_FIGURE_BEGIN_FILLED);
                            sk->AddLine({ m.x + 11.75f * std::cos(a0), m.y + 11.75f * std::sin(a0) });
                            sk->AddLine({ m.x + 11.75f * std::cos(a1), m.y + 11.75f * std::sin(a1) });
                            sk->EndFigure(D2D1_FIGURE_END_CLOSED);
                            sk->Close(); sk->Release();
                        }
                        c.br->SetColor(D2D1::ColorF(r, g, b, 1));
                        c.dc->FillGeometry(pg, c.br);
                        pg->Release();
                    }
                }
            } else {
                c.br->SetColor(GGRgb(GG_COLS[k]));
                c.dc->FillEllipse(D2D1::Ellipse(m, 11.75f, 11.75f), c.br);
            }
            if (k == sel) {  // anel na cor de destaque, com um respiro da cor da caixa
                c.br->SetColor(c.dark ? D2D1::ColorF(0.19f, 0.19f, 0.19f, 1) : D2D1::ColorF(0.97f, 0.97f, 0.97f, 1));
                c.dc->DrawEllipse(D2D1::Ellipse(m, 12.9f, 12.9f), c.br, 1.5f);
                c.br->SetColor(c.accent);
                c.dc->DrawEllipse(D2D1::Ellipse(m, 14.5f, 14.5f), c.br, 2.5f);
                Text(c, GG_NAMES[k], D2D1::RectF(m.x - 50, rr.top + 36, m.x + 50, rr.top + 52), c.noteCenter, c.text2);  // 11 pt, a 44 do alto
            }
        }
        if (f) f->Release();
    };
    color.clickAt = [](D2D1_POINT_2F pt, D2D1_RECT_F rr) {
        for (int k = 0; k < 10; k++) {
            float x = rr.right - 21.75f - (9 - k) * 36.f;
            if (std::fabs(pt.x - x) <= 15 && std::fabs(pt.y - (rr.top + 21.25f)) <= 15) { SetSetting(L"destaque", GG_KEYS[k]);  /* multicolor becomes multicolor (issue #240) */ Rebuild(); }
        }
    };
    Row hl = Popup(L"Cor do realce do texto", { L"Automática", L"Azul", L"Roxo", L"Rosa", L"Vermelho", L"Laranja", L"Amarelo", L"Verde", L"Grafite" },
                   [] { return std::clamp(_wtoi(Setting(L"realce_texto", L"0").c_str()), 0, 8); }, [](int i) { GGAplicaRealce(i); Rebuild(); });
    hl.gg = true; hl.height = 37.5f;
    hl.dot = [](int i) { return i <= 0 ? D2D1::ColorF(0, 0, 0, -1) : GGRgb(GG_REALCE[std::clamp(i, 0, 8)]); };
    p.groups.push_back(G({ color, hl }, L"Tema"));

    // ----Style of icons and widgets (the Weather symbol in each style) and color of folders
    static const wchar_t* ESTILOS[] = { L"padrao", L"escuro", L"transparente", L"tingido" };
    Row icons; icons.kind = Kind::Custom;
    // with Dark chosen, macOS 27 shows "Always /Auto" underneath (Auto: dark only in dark mode) and the line grows
    icons.height = Setting(L"estilo_icones", L"padrao") == L"escuro" ? 102.5f : 87.5f;
    icons.draw = [](Ctx& c, D2D1_RECT_F rr) {
        Text(c, L"Estilo de ícones e widgets", D2D1::RectF(rr.left + 10, rr.top + 8, rr.left + 220, rr.top + 28), c.body, c.text);
        const wchar_t* names[4] = { L"Padrão", L"Escuro", L"Transparente", L"Tingido" };
        std::wstring v = Setting(L"estilo_icones", L"padrao");
        int cur = 0;
        for (int k = 0; k < 4; k++) if (v == ESTILOS[k]) cur = k;
        const float s = 29.5f;
        float pitch = 51.5f;
        {
            float rot = 0;
            for (int k = 0; k < 4; k++) rot = std::max(rot, LarguraRotulo(names[k], k == cur && c.noteBoldCenter ? c.noteBoldCenter : c.noteCenter));
            pitch = std::max(pitch, rot + 6);
            g_estiloPasso = pitch;
        }
        for (int k = 0; k < 4; k++) {
            float x = rr.right - 13 - s - (3 - k) * pitch;
            D2D1_RECT_F t = D2D1::RectF(x, rr.top + 13, x + s, rr.top + 13 + s);  // measured: 13 from the top of the line
            D2D1_COLOR_F top, bot;
            if (k == 0) { top = GGRgb(0x5AB8F5); bot = GGRgb(0x1E7AE6); }
            else if (k == 1) { top = GGRgb(0x2A2A2C); bot = GGRgb(0x0E0E10); }
            else if (k == 2) { top = GGRgb(0xA9A9AE); bot = GGRgb(0x7E7E84); }
            else { top = D2D1::ColorF(std::min(1.f, c.accent.r + 0.25f), std::min(1.f, c.accent.g + 0.25f), std::min(1.f, c.accent.b + 0.25f), 1); bot = c.accent; }
            D2D1_GRADIENT_STOP st[2] = { { 0, top }, { 1, bot } };
            ID2D1GradientStopCollection* gs = nullptr; ID2D1LinearGradientBrush* lb = nullptr;
            if (SUCCEEDED(c.dc->CreateGradientStopCollection(st, 2, &gs)) &&
                SUCCEEDED(c.dc->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({ t.left, t.top }, { t.left, t.bottom }), gs, &lb)))
                c.dc->FillRoundedRectangle(D2D1::RoundedRect(t, 7, 7), lb);
            if (lb) lb->Release();
            if (gs) gs->Release();
            // cloud with the sun behind (the reference Weather icon)
            float cx = (t.left + t.right) / 2, cy = (t.top + t.bottom) / 2;
            if (k <= 1) { c.br->SetColor(GGRgb(0xFFC52E)); c.dc->FillEllipse(D2D1::Ellipse({ cx + 4.5f, cy - 4 }, 5.5f, 5.5f), c.br); }
            c.br->SetColor(k == 2 ? D2D1::ColorF(0.93f, 0.93f, 0.95f, 1) : D2D1::ColorF(1, 1, 1, 1));
            c.dc->FillEllipse(D2D1::Ellipse({ cx - 4, cy + 2.5f }, 5, 4.5f), c.br);
            c.dc->FillEllipse(D2D1::Ellipse({ cx + 1, cy }, 5.5f, 5.5f), c.br);
            c.dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 9, cy + 1.5f, cx + 9, cy + 7.5f), 3, 3), c.br);
            if (k == cur) { c.br->SetColor(c.accent); c.dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(t.left - 2.5f, t.top - 2.5f, t.right + 2.5f, t.bottom + 2.5f), 9, 9), c.br, 3); }
            Text(c, names[k], D2D1::RectF((t.left + t.right) / 2 - pitch / 2, rr.top + 46, (t.left + t.right) / 2 + pitch / 2, rr.top + 62), k == cur && c.noteBoldCenter ? c.noteBoldCenter : c.noteCenter, k == cur ? c.text : c.text2);
        }
        if (cur == 1) {  // medido: bolinhas a 123,5 e 52,5 da borda, textos a 13 delas, centro a 85,5 do alto
            bool autoOn = Setting(L"estilo_escuro_auto", L"0") == L"1";
            float cy = rr.top + 85.5f;
            const wchar_t* labels[2] = { L"Sempre", L"Automático" };
            float xs[2] = { rr.right - 123.5f, rr.right - 52.5f };
            for (int k = 0; k < 2; k++) {
                bool on = (k == 1) == autoOn;
                D2D1_POINT_2F m{ xs[k], cy };
                if (on) {
                    c.br->SetColor(c.accent); c.dc->FillEllipse(D2D1::Ellipse(m, 7, 7), c.br);
                    c.br->SetColor(D2D1::ColorF(1, 1, 1, 1)); c.dc->FillEllipse(D2D1::Ellipse(m, 2.8f, 2.8f), c.br);
                } else {
                    c.br->SetColor(c.dark ? D2D1::ColorF(1, 1, 1, 0.16f) : D2D1::ColorF(0, 0, 0, 0.08f)); c.dc->FillEllipse(D2D1::Ellipse(m, 7, 7), c.br);
                }
                Text(c, labels[k], D2D1::RectF(m.x + 13, cy - 10, m.x + 80, cy + 10), c.body, c.text);
            }
        }
    };
    icons.clickAt = [](D2D1_POINT_2F pt, D2D1_RECT_F rr) {
        const float s = 29.5f, pitch = std::max(51.5f, g_estiloPasso);
        for (int k = 0; k < 4; k++) {
            float x = rr.right - 13 - s - (3 - k) * pitch;
            if (pt.x >= x - 10 && pt.x <= x + s + 10 && pt.y >= rr.top + 8 && pt.y <= rr.top + 64) { SetSetting(L"estilo_icones", ESTILOS[k]); Rebuild(); }
        }
        if (Setting(L"estilo_icones", L"padrao") == L"escuro" && std::fabs(pt.y - (rr.top + 85.5f)) <= 10) {
            if (pt.x >= rr.right - 132 && pt.x < rr.right - 60) { SetSetting(L"estilo_escuro_auto", L"0"); Rebuild(); }
            else if (pt.x >= rr.right - 60) { SetSetting(L"estilo_escuro_auto", L"1"); Rebuild(); }
        }
    };
    // Folder color: "Automatic" follows the highlight color; the others reflect the common Finder folders (the same colors
    // from Customize Folder, finder\pastacor.cpp), saved in color_folders (-1 = automatic)
    static const UINT32 GG_PASTAS[9] = { 0xFF453A, 0xFF9F0A, 0xFFD60A, 0x30D158, 0x64D2FF, 0x0A84FF, 0xBF5AF2, 0xFF375F, 0x8E8E93 };
    Row folder = Popup(L"Cor das pastas", { L"Automática", L"Vermelho", L"Laranja", L"Amarelo", L"Verde", L"Menta", L"Azul", L"Roxo", L"Rosa", L"Cinza" },
                       [] { return std::clamp(_wtoi(Setting(L"cor_pastas", L"-1").c_str()) + 1, 0, 9); },
                       [](int i) { SetSetting(L"cor_pastas", std::to_wstring(i - 1)); Rebuild(); });
    folder.gg = true; folder.height = 40;
    folder.dot = [](int i) { return i <= 0 ? Accent() : GGRgb(GG_PASTAS[std::clamp(i - 1, 0, 8)]); };
    p.groups.push_back(G({ icons, folder }));

    // ----Windows (scrollbars), Transparency and Effects and the WacOS theme
    p.groups.push_back(G({ Popup(L"Mostrar barras de rolagem", { L"Ao rolar", L"Sempre" },
                                 [] { DWORD v = 1, cb = sizeof(v); RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\Accessibility", L"DynamicScrollbars", RRF_RT_REG_DWORD, nullptr, &v, &cb); return v ? 0 : 1; },
                                 [](int i) {
                                     DWORD v = i == 0 ? 1 : 0;
                                     RegSetKeyValueW(HKEY_CURRENT_USER, L"Control Panel\\Accessibility", L"DynamicScrollbars", REG_DWORD, &v, sizeof(v));
                                     SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, (LPARAM)L"Accessibility", SMTO_ABORTIFHUNG, 200, nullptr);
                                 }) }, L"Janelas"));
    p.groups.push_back(G({ Link(L"Transparência e Efeitos", [] { Push(L"Transparência e Efeitos", TransparenciaEfeitos); }, 0xE790, C_BLUE) }));
    Row tema = TemaRow();
    tema.label = L"Estilo do WacOS";
    if (Setting(L"leopard", L"0") == L"1" && Setting(L"liquid_glass", L"0") != L"1") {
        // Leopard: Aurora (the default wallpaper in 10.5) just as a suggestion; changing the theme never changes the role of
        // user's wall (his request), this button is the one who changes
        Row aurora = Button(L"Papel de parede do Leopard", L"Usar o Aurora", UsarAurora, L"Aurora, o papel de parede original do Mac OS X Leopard. Trocar de tema não muda o seu papel de parede.");
        p.groups.push_back(G({ tema, aurora }));
    } else p.groups.push_back(G({ tema }));
    return p;
}

// ================= Appearance on Mac OS X Leopard
// The 10.5 System Preferences "Appearance" pane: Appearance (Blue/Graphite: buttons, menus, and windows), Color
// highlighting (text selection), scroll bars, the translucent menu bar (10.5.2), and the WacOS theme.
Page AparenciaLeopard() {
    Page p;
    p.groups.push_back(G({
        Popup(L"Aparência", { L"Azul", L"Grafite" }, [] { return Setting(L"destaque", L"azul") == L"grafite" ? 1 : 0; },
              [](int i) { SetSetting(L"destaque", i == 1 ? L"grafite" : L"azul"); Rebuild(); }),
        Popup(L"Cor de realce", { L"Automática", L"Azul", L"Roxo", L"Rosa", L"Vermelho", L"Laranja", L"Amarelo", L"Verde", L"Grafite" },
              [] { return std::clamp(_wtoi(Setting(L"realce_texto", L"0").c_str()), 0, 8); }, [](int i) { GGAplicaRealce(i); Rebuild(); }),
        Note(L"A aparência vale para os botões, menus e janelas."),
    }));
    p.groups.push_back(G({
        Popup(L"Mostrar barras de rolagem", { L"Ao rolar", L"Sempre" },
              [] { DWORD v = 1, cb = sizeof(v); RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\Accessibility", L"DynamicScrollbars", RRF_RT_REG_DWORD, nullptr, &v, &cb); return v ? 0 : 1; },
              [](int i) {
                  DWORD v = i == 0 ? 1 : 0;
                  RegSetKeyValueW(HKEY_CURRENT_USER, L"Control Panel\\Accessibility", L"DynamicScrollbars", REG_DWORD, &v, sizeof(v));
                  SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, (LPARAM)L"Accessibility", SMTO_ABORTIFHUNG, 200, nullptr);
              }),
        Toggle(L"Barra de menus translúcida", [] { return Setting(L"barra_translucida", L"1") == L"1"; },
               [](bool v) { SetSetting(L"barra_translucida", v ? L"1" : L"0"); Rebuild(); }),
    }));
    Row tema = TemaRow();
    tema.label = L"Estilo do WacOS";
    Row aurora = Button(L"Papel de parede do Leopard", L"Usar o Aurora", UsarAurora, L"Aurora, o papel de parede original do Mac OS X Leopard. Trocar de tema não muda o seu papel de parede.");
    p.groups.push_back(G({ tema, aurora }));
    return p;
}

// ================= Appearance > Transparency and Effects
// The Shell glass (Dock, menu bar, menus, Control Center, Spotlight and panels): the
// Sequoia, or macOS Tahoe's Liquid Glass (edge lens, specular glow, round corners)
// in "Sharp" or "Tinted", as in 26.1. Everything goes to %APPDATA%\Shell\ajustes.txt and the Shell
// reapply immediately (ShellAjustesMudaram message).
Page TransparenciaEfeitos() {
    Page p;
    auto on = [](const wchar_t* k, const wchar_t* d) { return Setting(k, d) == L"1"; };
    auto num = [](const wchar_t* k, const wchar_t* d) { return (float)_wtof(Setting(k, d).c_str()); };
    bool liquid = on(L"liquid_glass", L"0"), reduce = on(L"reduzir_transparencia", L"0");
    // light mode on (same account as src/shell/leve.cpp): Shell does not turn on the real glass and the glass becomes frosted
    // even with the button turned on (issue #31: seemed broken, "Reset Liquid Glass" did nothing)
    bool leveOn = [] {
        auto m = Setting(L"modo_leve", L"auto");
        if (m == L"1") return true;
        if (m == L"0") return false;
        MEMORYSTATUSEX ms{ sizeof(ms) }; GlobalMemoryStatusEx(&ms);
        SYSTEM_INFO si{}; GetNativeSystemInfo(&si);
        SYSTEM_POWER_STATUS ps{};
        bool bat = GetSystemPowerStatus(&ps) && ps.ACLineStatus == 0;
        return bat || ms.ullTotalPhys / (1024.0 * 1024 * 1024) <= 10.0 || si.dwNumberOfProcessors <= 4;
    }();

    // material: three miniatures (wallpaper with a glass Dock on top)
    Row mat; mat.kind = Kind::Custom; mat.height = 112;
    auto current = [] {
        if (Setting(L"liquid_glass", L"0") != L"1") return 0;
        return Setting(L"liquid_estilo", L"nitido") == L"tingido" ? 2 : 1;
    };
    mat.draw = [current](Ctx& c, D2D1_RECT_F rr) {
        Text(c, L"Material", D2D1::RectF(rr.left + 10, rr.top, rr.left + 160, rr.top + 38), c.body, c.text);
        const wchar_t* names[3] = { L"Sequoia", L"Nítido", L"Tingido" };
        int cur = current();
        float w = 92, h = 58, gap = 16, x = rr.right - 10 - 3 * w - 2 * gap;
        for (int k = 0; k < 3; k++, x += w + gap) {
            D2D1_RECT_F t = D2D1::RectF(x, rr.top + 12, x + w, rr.top + 12 + h);
            // wallpaper: gradient with two spots of color
            ID2D1GradientStopCollection* gs = nullptr;
            D2D1_GRADIENT_STOP st[3] = { { 0, c.dark ? D2D1::ColorF(0.10f, 0.16f, 0.38f, 1) : D2D1::ColorF(0.38f, 0.62f, 0.98f, 1) },
                                         { 0.55f, c.dark ? D2D1::ColorF(0.30f, 0.12f, 0.40f, 1) : D2D1::ColorF(0.78f, 0.52f, 0.95f, 1) },
                                         { 1, c.dark ? D2D1::ColorF(0.55f, 0.20f, 0.25f, 1) : D2D1::ColorF(1.0f, 0.62f, 0.45f, 1) } };
            c.dc->CreateGradientStopCollection(st, 3, &gs);
            ID2D1LinearGradientBrush* lg = nullptr;
            if (gs) c.dc->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({ t.left, t.top }, { t.right, t.bottom }), gs, &lg);
            if (lg) { c.dc->FillRoundedRectangle(D2D1::RoundedRect(t, 6, 6), lg); lg->Release(); }
            if (gs) gs->Release();
            c.br->SetColor(D2D1::ColorF(1.0f, 0.85f, 0.35f, 0.85f));
            c.dc->FillEllipse(D2D1::Ellipse({ t.left + 30, t.bottom - 14 }, 10, 10), c.br);
            c.br->SetColor(D2D1::ColorF(0.2f, 0.85f, 0.75f, 0.8f));
            c.dc->FillEllipse(D2D1::Ellipse({ t.right - 24, t.bottom - 20 }, 8, 8), c.br);
            // Glass dock
            D2D1_RECT_F d = D2D1::RectF(t.left + 12, t.bottom - 22, t.right - 12, t.bottom - 7);
            float rad = k == 0 ? 3.5f : 7.5f;
            float a = k == 0 ? 0.42f : k == 1 ? 0.16f : 0.62f;
            c.br->SetColor(c.dark ? D2D1::ColorF(0.13f, 0.14f, 0.15f, a + 0.1f) : D2D1::ColorF(1, 1, 1, a));
            c.dc->FillRoundedRectangle(D2D1::RoundedRect(d, rad, rad), c.br);
            if (k == 0) {
                c.br->SetColor(D2D1::ColorF(1, 1, 1, 0.5f));
                c.dc->DrawRoundedRectangle(D2D1::RoundedRect(d, rad, rad), c.br, 0.6f);
            } else {  // specular contour (clear top left and bottom right)
                D2D1_GRADIENT_STOP rs[3] = { { 0, D2D1::ColorF(1, 1, 1, 0.95f) }, { 0.5f, D2D1::ColorF(1, 1, 1, 0.15f) }, { 1, D2D1::ColorF(1, 1, 1, 0.7f) } };
                gs = nullptr; lg = nullptr;
                c.dc->CreateGradientStopCollection(rs, 3, &gs);
                if (gs) c.dc->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({ d.left, d.top }, { d.right, d.bottom }), gs, &lg);
                if (lg) { c.dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(d.left + 0.5f, d.top + 0.5f, d.right - 0.5f, d.bottom - 0.5f), rad - 0.5f, rad - 0.5f), lg, 1.0f); lg->Release(); }
                if (gs) gs->Release();
                c.br->SetColor(D2D1::ColorF(1, 1, 1, 0.22f));
                c.dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(d.left + 3, d.top + 1.5f, d.right - 3, d.top + 4.5f), 1.5f, 1.5f), c.br);
            }
            const UINT32 col[4] = { 0x0A84FF, 0x34C759, 0xFF9500, 0xFF2D55 };
            for (int i = 0; i < 4; i++) {  // Icons
                c.br->SetColor(D2D1::ColorF(((col[i] >> 16) & 255) / 255.f, ((col[i] >> 8) & 255) / 255.f, (col[i] & 255) / 255.f, 1));
                float ix = d.left + 7 + i * ((d.right - d.left - 14 - 9) / 3);
                c.dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(ix, d.top + 3, ix + 9, d.top + 12), 2.2f, 2.2f), c.br);
            }
            if (k == cur) { c.br->SetColor(c.accent); c.dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(t.left - 3, t.top - 3, t.right + 3, t.bottom + 3), 8, 8), c.br, 2.5f); }
            Text(c, names[k], D2D1::RectF(t.left - 10, t.bottom + 6, t.right + 10, t.bottom + 24), c.noteCenter, k == cur ? c.text : c.text2);
        }
    };
    mat.clickAt = [](D2D1_POINT_2F pt, D2D1_RECT_F rr) {
        float w = 92, gap = 16, x = rr.right - 10 - 3 * w - 2 * gap;
        for (int k = 0; k < 3; k++, x += w + gap) {
            if (pt.x < x - 6 || pt.x > x + w + 6) continue;
            if (k == 0) { SetSetting(L"liquid_glass", L"0"); SetSetting(L"golden_gate", L"0"); SetSetting(L"leopard", L"0"); }  // Sequoia: leaves the Golden Gate and Leopard too
            else { SetSetting(L"liquid_estilo", k == 1 ? L"nitido" : L"tingido"); SetSetting(L"liquid_glass", L"1"); }
            Rebuild();
        }
    };
    Row lg = Toggle(L"Liquid Glass", [] { return Setting(L"liquid_glass", L"0") == L"1"; },
                    [](bool v) { SetSetting(L"liquid_glass", v ? L"1" : L"0"); if (!v) SetSetting(L"golden_gate", L"0"); else SetSetting(L"leopard", L"0"); Rebuild(); },
                    L"O vidro do macOS Tahoe: pouco fosco e mais vivo, com brilho nas bordas e cantos mais redondos.");
    lg.enabled = !reduce;
    // real glass: the screen underneath, with real refraction at the edge (like the Tahoe); off, the glass
    // matte (appears in recordings of other programs, which do not see the real glass pieces)
    Row real = Toggle(L"Vidro real (refração)", [] { return Setting(L"vidro_real", L"1") == L"1"; },
                      [](bool v) { SetSetting(L"vidro_real", v ? L"1" : L"0"); Rebuild(); },
                      L"O fundo aparece através do vidro e dobra nas bordas, com o brilho da luz na borda, como no Tahoe. Desligado, o vidro fica fosco.");
    real.enabled = liquid && !reduce && !leveOn;
    Row refr = Slider(L"Refração nas bordas", 0, 1, [num] { return num(L"liquid_refracao", L"0.6"); },
                      [](float v) { wchar_t b[16]; swprintf_s(b, L"%.2f", v); SetSetting(L"liquid_refracao", b); }, L"Nenhum", L"Forte");
    refr.enabled = liquid && !reduce;
    refr.hasDef = true; refr.def = 0.6f;
    // (the real glass is mounted on the rear windows and appears in the recordings: there is nothing else to change to record)
    Row redo = Button(L"Se o vidro ficar fosco, preto ou parado, refaz o Liquid Glass sem reiniciar o Shell.", L"Reiniciar o Liquid Glass", [] {
        static UINT msg = RegisterWindowMessageW(L"ShellReiniciarVidro");
        HWND sh = FindWindowExW(HWND_MESSAGE, nullptr, L"ShellMensagens", nullptr);
        if (!sh) sh = FindWindowW(L"ShellMensagens", nullptr);
        if (sh) PostMessageW(sh, msg, 0, 0);
    });
    redo.enabled = liquid && !reduce;
    // issues #138 and #140: Windows "transparency effects" turned off leaves the Windows blur solid, and with it the
    // WacOS frosted glass (Dock, bar, notifications, second monitor). Say it here and call with one click.
    {
        DWORD v = 1, n = sizeof(v);
        bool semTransp = RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                                      L"EnableTransparency", RRF_RT_REG_DWORD, nullptr, &v, &n) == ERROR_SUCCESS && v == 0;
        if (semTransp && !reduce) {
            Row liga = Button(L"\"Efeitos de transparência\" está desligado nas Configurações do Windows (Personalização > Cores). Com ele desligado, o vidro fosco fica sólido.",
                              L"Ligar", [] {
                DWORD um = 1;
                RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                                L"EnableTransparency", REG_DWORD, &um, sizeof(um));
                DWORD_PTR r = 0;
                SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, (LPARAM)L"ImmersiveColorSet", SMTO_ABORTIFHUNG, 500, &r);
                Rebuild();
            });
            p.groups.push_back(G({ liga }, L"Transparência do Windows"));
        }
        // issue #174: Windows Power Saver also turns off Windows blur (without touching the above setting)
        SYSTEM_POWER_STATUS ps{};
        if (!semTransp && !reduce && GetSystemPowerStatus(&ps) && ps.SystemStatusFlag == 1)
            p.groups.push_back(G({ Note(L"A Economia de energia do Windows está ligada e desliga a transparência do Windows: o vidro fosco fica sólido até ela desligar (Configurações do Windows > Sistema > Energia e bateria).") },
                                 L"Transparência do Windows"));
    }
    if (liquid && !reduce && leveOn)
        p.groups.push_back(G({ mat, lg, real, Note(L"O Modo leve está ligado e deixa o vidro fosco. Para usar o vidro real, mude o Modo leve para Desligado, em Desempenho, mais abaixo."), refr, redo },
                             L"Vidro", L"Vale para o Dock, a barra de menus, os menus, a Central de Controle, o Spotlight e os painéis do Shell."));
    else if (reduce)  // issue #140: glass options are grayed out; here it says why
        p.groups.push_back(G({ mat, lg, Note(L"\"Reduzir transparência\" está ligado, mais abaixo: ele deixa o vidro quase opaco e trava o Liquid Glass e o vidro real. Desligue para mudar estas opções."), real, refr, redo },
                             L"Vidro", L"Vale para o Dock, a barra de menus, os menus, a Central de Controle, o Spotlight e os painéis do Shell."));
    else
        p.groups.push_back(G({ mat, lg, real, refr, redo }, L"Vidro", L"Vale para o Dock, a barra de menus, os menus, a Central de Controle, o Spotlight e os painéis do Shell."));

    Row red = Toggle(L"Reduzir transparência", [] { return Setting(L"reduzir_transparencia", L"0") == L"1"; },
                     [](bool v) { SetSetting(L"reduzir_transparencia", v ? L"1" : L"0"); Rebuild(); },
                     L"Deixa o vidro quase opaco (e desliga o Liquid Glass).");
    Row tint = Slider(L"Transparência do vidro", 0, 1, [num] { return num(L"vidro_tinta", L"0.5"); },
                      [](float v) { wchar_t b[16]; swprintf_s(b, L"%.2f", v); SetSetting(L"vidro_tinta", b); }, L"Transparente", L"Opaco");
    tint.enabled = !reduce;
    tint.hasDef = true; tint.def = 0.5f;
    Row bar = Toggle(L"Mostrar fundo da barra de menus", [] { return Setting(L"barra_fundo", L"1") != L"0"; },
                     [](bool v) { SetSetting(L"barra_fundo", v ? L"1" : L"0"); },
                     L"Desligado, a barra fica sem fundo, só com o papel de parede atrás (como no Tahoe).");
    bar.enabled = !reduce && !liquid;  // no Tahoe a barra nunca tem fundo, como no macOS 26
    // no Tahoe: a barra pode ter o vidro do Dock (barra_vidro; o Shell confere a cada segundo)
    Row barGlass = Toggle(L"Barra de menus de vidro (Liquid Glass)", [] { return Setting(L"barra_vidro", L"0") == L"1"; },
                          [](bool v) { SetSetting(L"barra_vidro", v ? L"1" : L"0"); },
                          L"O vidro do Dock atrás da barra de menus: as letras ficam legíveis em qualquer papel de parede.");
    barGlass.enabled = !reduce && liquid;
    // menus (de contexto, da barra de menus e os do Windows) com o vidro do Dock em vez do vidro tingido (menu_vidro)
    Row menuGlass = Toggle(L"Menus de vidro (Liquid Glass)", [] { return Setting(L"menu_vidro", L"0") == L"1"; },
                           [](bool v) { SetSetting(L"menu_vidro", v ? L"1" : L"0"); },
                           L"Os menus (clique direito, barra de menus e Dock) ficam com o vidro claro do Dock, com refração na borda.");
    menuGlass.enabled = !reduce && liquid;
    // macOS 26: "Allow to tint windows with the wallpaper" (the apps sidebar takes the color from it)
    Row wtint = Toggle(L"Permitir tingir janelas com o papel de parede", [] { return Setting(L"tingir_janelas", L"1") != L"0"; },
                       [](bool v) { SetSetting(L"tingir_janelas", v ? L"1" : L"0"); },
                       L"A barra lateral dos apps (Lembretes, Calendário, Contatos, Fotos, Música) ganha um pouco da cor do papel de parede. Vale ao abrir o app de novo.");
    p.groups.push_back(G({ red, tint, bar, barGlass, menuGlass, wtint }, L"Transparência"));

    Row genie = Toggle(L"Efeito gênio ao minimizar", [] { return Setting(L"genio", L"1") == L"1"; },
                       [](bool v) { SetSetting(L"genio", v ? L"1" : L"0"); });
    Row anim = Toggle(L"Animar aplicativos ao abrir", [] { return Setting(L"animar_abertura", L"1") == L"1"; },
                      [](bool v) { SetSetting(L"animar_abertura", v ? L"1" : L"0"); });
    p.groups.push_back(G({ genie, anim }, L"Efeitos"));

    // Light mode (src/shell/leve.cpp): Weak PC or notebook on battery
    Row leve = Popup(L"Modo leve", { L"Automático", L"Ligado", L"Desligado" },
                     [] { auto v = Setting(L"modo_leve", L"auto"); return v == L"1" ? 1 : v == L"0" ? 2 : 0; },
                     [](int i) { SetSetting(L"modo_leve", i == 1 ? L"1" : i == 2 ? L"0" : L"auto"); Rebuild(); });
    p.groups.push_back(G({ leve, Note(L"Menos vidro e animações a 60 quadros por segundo, para PCs com vídeo integrado ou pouca memória. "
                                      L"No Automático, liga na bateria e em PCs com até 8 GB de memória ou 4 núcleos.") }, L"Desempenho"));
    return p;
}

// ================= Apple Intelligence and Siri → Copilot and Speech
// Siri with the user's own key (issue #39): src/comum/siri.h. Settings does not have a text field, so the key is a
// model outside the list enter via the clipboard (copy on the provider's website, "Paste").
static std::wstring TextoCopiado() {
    std::wstring t;
    if (!OpenClipboard(nullptr)) return t;
    if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) { if (auto* p = (const wchar_t*)GlobalLock(h)) { t = p; GlobalUnlock(h); } }
    CloseClipboard();
    while (!t.empty() && iswspace(t.back())) t.pop_back();
    size_t i = 0; while (i < t.size() && iswspace(t[i])) i++;
    return t.substr(i);
}
// the list of service models (siri::ListaModelos) in a thread: saved in siri_modelos_<n> and, if the chosen model is not
// nela (saiu do ar), troca pelo preferido da lista
static std::atomic<int> g_siriBuscando{ 0 };
static std::wstring g_siriErro;
static void SiriBuscaModelos(int prov) {
    if (g_siriBuscando.exchange(prov)) return;
    Rebuild();
    std::thread([prov] {
        std::wstring erro;
        auto l = siri::ListaModelos(prov, erro);
        // the result is valid in the interface thread: Setting/SetSetting and g_siriErro (read when drawing the page) are not
        // for two threads at the same time
        aj::NaInterface([prov, l, erro] {
            if (!l.empty()) {
                std::wstring junta; for (auto& m : l) junta += (junta.empty() ? L"" : L"|") + m;
                SetSetting((L"siri_modelos_" + std::to_wstring(prov)).c_str(), junta);
                std::wstring atual = Setting(L"siri_modelo", L"");
                if (_wtoi(Setting(L"siri_provedor", L"0").c_str()) == prov && std::find(l.begin(), l.end(), atual) == l.end()) SetSetting(L"siri_modelo", l[0]);
                g_siriErro.clear();
            } else g_siriErro = Tr(erro);  // "keyless" /"connectionless" (siri.h) in WacOS language
            g_siriBuscando = 0;
            aj::Rebuild();
        });
    }).detach();
}
Page Inteligencia() {
    Page p;
    p.groups.push_back(Plain(Hero(0xE720, C_PURPLE, L"Siri", L"Pergunte pelo Spotlight: digite a pergunta e escolha \"Perguntar à Siri\". A Siri usa um serviço de IA com a sua própria chave, um modelo no próprio PC ou um app de IA que já está instalado.")));
    const auto& provs = siri::Provedores();
    int prov = std::clamp(_wtoi(Setting(L"siri_provedor", L"0").c_str()), 0, (int)provs.size() - 1);
    std::vector<std::wstring> nomes;
    for (auto& pv : provs) nomes.push_back(pv.nome);
    Row rp = Popup(L"Serviço", nomes, [prov] { return prov; }, [](int i) {
        SetSetting(L"siri_provedor", std::to_wstring(i));
        const auto& v = siri::Provedores();
        if (i <= 0 || i >= (int)v.size()) { Rebuild(); return; }
        // the model: the first from the last list that the service gave, or the suggestion
        std::wstring lista = Setting((L"siri_modelos_" + std::to_wstring(i)).c_str(), L"");
        std::wstring primeiro = lista.substr(0, lista.find(L'|'));
        SetSetting(L"siri_modelo", !primeiro.empty() ? primeiro : !v[i].modelos.empty() ? std::wstring(v[i].modelos[0]) : L"");
        // without a key to request (local) or with the key already attached: searches the current list
        if (*v[i].caminhoModelos && (!v[i].precisaChave || !siri::LeChave(i).empty())) SiriBuscaModelos(i);
        Rebuild();
    });
    std::vector<Row> rows{ rp };
    std::wstring nota;
    if (prov > 0) {
        const auto& pv = provs[prov];
        if (pv.fmt == siri::F_CLI) {
            nota = std::wstring(Tr(L"Usa o app instalado neste PC, com a conta que já está entrada nele (sem chave aqui). As respostas demoram um pouco mais.")) + L" " + pv.site;
        } else {
            // the service list (the last one that came) or the suggestions
            std::vector<std::wstring> ms;
            std::wstring lista = Setting((L"siri_modelos_" + std::to_wstring(prov)).c_str(), L"");
            for (size_t a = 0; a < lista.size();) {
                size_t b = lista.find(L'|', a); if (b == std::wstring::npos) b = lista.size();
                if (b > a) ms.push_back(lista.substr(a, b - a));
                a = b + 1;
            }
            if (ms.empty()) for (auto m : pv.modelos) ms.push_back(m);
            if (ms.size() > 60) ms.resize(60);  // OpenRouter has hundreds: the first 60 (the preferred one comes first)
            std::wstring atual = Setting(L"siri_modelo", ms.empty() ? L"" : ms[0].c_str());
            if (!atual.empty() && std::find(ms.begin(), ms.end(), atual) == ms.end()) ms.insert(ms.begin(), atual);
            if (!ms.empty()) {
                int sel = (int)(std::find(ms.begin(), ms.end(), atual) - ms.begin());
                rows.push_back(Popup(L"Modelo", ms, [sel] { return sel; }, [ms](int i) { if (i >= 0 && i < (int)ms.size()) SetSetting(L"siri_modelo", ms[i]); Rebuild(); }));
            }
            std::wstring det = g_siriBuscando ? Tr(L"Buscando os modelos…")
                             : !g_siriErro.empty() ? std::wstring(Tr(L"Não deu para buscar:")) + L" " + g_siriErro
                             : Tr(L"Busca no serviço os modelos que a sua conta pode usar agora.");
            rows.push_back(Button(L"Lista de modelos", L"Atualizar", [prov] { SiriBuscaModelos(prov); }, det));
            if (pv.fmt == siri::F_GEMINI)  // issue #42: answers with Google search (Gemini leaves it to the API itself)
                rows.push_back(Toggle(L"Pesquisar na web", [] { return Setting(L"siri_web", L"1") != L"0"; }, [](bool v) { SetSetting(L"siri_web", v ? L"1" : L"0"); },
                                      L"Para notícias, clima e o que aconteceu hoje, o Gemini pesquisa no Google antes de responder."));
            rows.push_back(Button(L"Usar outro modelo", L"Colar nome", [] {
                std::wstring t = TextoCopiado();
                if (!t.empty() && t.size() < 120 && t.find_first_of(L" \r\n\t\"") == std::wstring::npos) SetSetting(L"siri_modelo", t);
                Rebuild();
            }, L"Copie o nome do modelo no site do serviço e cole aqui."));
            if (pv.precisaChave) {
                std::wstring k = siri::LeChave(prov);
                rows.push_back(Button(L"Chave da API", L"Colar chave", [prov] {
                    std::wstring t = TextoCopiado();
                    if (!t.empty() && t.size() < 400 && t.find_first_of(L" \r\n\t") == std::wstring::npos && siri::GravaChave(prov, t)) SiriBuscaModelos(prov);
                    Rebuild();
                }, k.empty() ? Tr(L"Nenhuma chave. Copie a chave e clique em Colar chave.") : siri::ChaveMascarada(k)));
                if (!k.empty()) rows.push_back(Button(L"Apagar a chave deste PC", L"Apagar", [prov] { siri::GravaChave(prov, L""); Rebuild(); }));
                nota = std::wstring(Tr(L"Pegue a chave no site do serviço e use \"Colar chave\". A chave fica cifrada nesta conta do Windows, e as perguntas vão direto do PC para o serviço.")) + L" " + pv.site;
            } else nota = std::wstring(Tr(L"Roda no próprio PC: as perguntas não saem dele. Abra o app antes de perguntar.")) + L" " + pv.site;
        }
    }
    p.groups.push_back(G(rows, L"Siri", nota));
    {   // issue #38: personalized instructions (what Siri knows about you and how to respond), in an editable .txt
        std::wstring ins = siri::Instrucoes();
        std::wstring det = ins.empty() ? std::wstring(Tr(L"Nenhuma. Escreva o que a Siri deve saber sobre você e como ela deve responder."))
                                       : (ins.size() > 90 ? ins.substr(0, 90) + L"…" : ins);
        for (auto& c : det) if (c == L'\r' || c == L'\n') c = L' ';
        p.groups.push_back(G({ Button(L"Instruções personalizadas", L"Editar…", [] {
            std::wstring f = siri::ArquivoInstrucoes();
            if (f.empty()) return;
            if (GetFileAttributesW(f.c_str()) == INVALID_FILE_ATTRIBUTES) {
                FILE* fp = nullptr;
                if (!_wfopen_s(&fp, f.c_str(), L"w, ccs=UTF-8") && fp) {
                    fwprintf(fp, L"%ls\n%ls\n\n", Tr(L"# Instruções personalizadas da Siri: escreva abaixo o que ela deve saber sobre você e como deve responder."),
                             Tr(L"# Linhas que começam com # são ignoradas. Salve o arquivo; vale já na próxima pergunta."));
                    fclose(fp);
                }
            }
            ShellExecuteW(nullptr, L"open", f.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }, det) }, L"", Tr(L"Vão junto com cada pergunta, em qualquer serviço (inclusive os modelos no PC).")));
    }
    p.groups.push_back(Plain(Hero(0xE720, C_PURPLE, L"Assistente e Fala", L"No Windows, o assistente é o Copilot e o reconhecimento de fala fica nos ajustes de Fala.")));
    p.groups.push_back(G({ Uri(L"Copilot", L"ms-copilot:", 0xE99A, C_PURPLE), Uri(L"Fala", L"ms-settings:speech", 0xE720, C_GRAY) }));
    return p;
}

// ================= Control Center (our menu bar)
Page CentralControle() {
    Page p;
    auto showHide = [](const wchar_t* key, const wchar_t* def) {
        std::wstring k = key, d = def;
        return std::make_pair(std::function<int()>([k, d] { return Setting(k.c_str(), d.c_str()) == L"1" ? 0 : 1; }),
                              std::function<void(int)>([k](int i) { SetSetting(k.c_str(), i == 0 ? L"1" : L"0"); }));
    };
    auto wifi = showHide(L"barra_wifi", L"1"), spot = showHide(L"barra_spotlight", L"1");
    Row w = Popup(L"Wi‑Fi", { L"Mostrar na Barra de Menus", L"Não Mostrar na Barra de Menus" }, wifi.first, wifi.second); w.icon = 0xE701; w.iconColor = C_BLUE;
    Row s = Popup(L"Spotlight", { L"Mostrar na Barra de Menus", L"Não Mostrar na Barra de Menus" }, spot.first, spot.second); s.icon = 0xE721; s.iconColor = C_GRAY;
    // sound and Bluetooth: off bar by default, like on Mac
    auto som = showHide(L"barra_som", L"0"), bt = showHide(L"barra_bluetooth", L"0");
    Row so = Popup(L"Som", { L"Mostrar na Barra de Menus", L"Não Mostrar na Barra de Menus" }, som.first, som.second); so.icon = 0xE767; so.iconColor = C_PURPLE;
    Row b = Popup(L"Bluetooth", { L"Mostrar na Barra de Menus", L"Não Mostrar na Barra de Menus" }, bt.first, bt.second); b.icon = 0xE702; b.iconColor = C_BLUE;
    // Siri in the corner of the bar (appears with a service chosen in Apple Intelligence and Siri)
    auto siriB = showHide(L"barra_siri", L"1");
    Row si = Popup(L"Siri", { L"Mostrar na Barra de Menus", L"Não Mostrar na Barra de Menus" }, siriB.first, siriB.second); si.icon = 0xE720; si.iconColor = C_PURPLE;
    p.groups.push_back(G({ w, b, so, s, si }, L"Módulos da Central de Controle", L"Estes módulos ficam na Central de Controle. Você pode escolher quando eles também aparecem na barra de menus."));
    // tray icons: saved (list on the right button of the Control Center, like a Mac without an arrow),
    // on the little arrow » or all on the bar
    Row tray = Popup(L"Ícones dos aplicativos", { L"Guardados (botão direito na Central de Controle)", L"Agrupados no menu »", L"Sempre na barra de menus" },
                     [] { return Setting(L"barra_icones_todos", L"0") == L"1" ? 2 : Setting(L"barra_seta", L"0") == L"1" ? 1 : 0; },
                     [](int i) { SetSetting(L"barra_icones_todos", i == 2 ? L"1" : L"0"); SetSetting(L"barra_seta", i == 1 ? L"1" : L"0"); });
    tray.icon = 0xE71D; tray.iconColor = C_GRAY;
    Row trayStyle = Popup(L"Estilo dos ícones da barra de menus", { L"Original", L"Minimal" },
                          [] { return Setting(L"barra_icone_estilo", L"minimal") == L"original" ? 0 : 1; },
                          [](int i) { SetSetting(L"barra_icone_estilo", i == 0 ? L"original" : L"minimal"); });
    trayStyle.icon = 0xE790; trayStyle.iconColor = C_GRAY;
    Row trayGray = Toggle(L"Filtro em tons de cinza para ícones originais", [] { return Setting(L"barra_icone_cinza", L"1") != L"0"; },
                          [](bool v) { SetSetting(L"barra_icone_cinza", v ? L"1" : L"0"); },
                          L"Aplica um filtro monocromático aos ícones originais na barra de menus. O estilo Minimal usa ícones macOS integrados apenas para aplicativos compatíveis.");
    trayGray.icon = 0xE771; trayGray.iconColor = C_GRAY;
    // the bar glass is also visible here (previously only in Appearance > Transparency and Effects); the same glass bar
    Row barGlass = Toggle(L"Barra de menus de vidro (Liquid Glass)", [] { return Setting(L"barra_vidro", L"0") == L"1"; },
                          [](bool v) { SetSetting(L"barra_vidro", v ? L"1" : L"0"); },
                          L"O vidro do Dock atrás da barra de menus: as letras ficam legíveis em qualquer papel de parede.");
    barGlass.icon = 0xE790; barGlass.iconColor = C_BLUE;
    barGlass.enabled = Setting(L"liquid_glass", L"0") == L"1" && Setting(L"reduzir_transparencia", L"0") != L"1" && Setting(L"leopard", L"0") != L"1";
    p.groups.push_back(G({ tray, trayStyle, trayGray, barGlass }, L"Barra de Menus", L"Ícones que os aplicativos põem na área de notificação do Windows."));
    // issue #44: system usage in the bar (like Stats and iStat Menus on Mac)
    auto uso = [](const wchar_t* rotulo, const wchar_t* chave, wchar_t icone) {
        std::wstring k = chave;
        Row r = Toggle(rotulo, [k] { return Setting(k.c_str(), L"0") == L"1"; }, [k](bool v) { SetSetting(k.c_str(), v ? L"1" : L"0"); });
        r.icon = icone; r.iconColor = C_GRAY;
        return r;
    };
    p.groups.push_back(G({ uso(L"CPU", L"barra_cpu", 0xE950), uso(L"GPU", L"barra_gpu", 0xE7F4), uso(L"Memória", L"barra_memoria", 0xE964),
                           uso(L"Disco", L"barra_disco", 0xEDA2) },
                         L"Uso do Sistema", L"Mostra o uso em porcentagem na barra de menus, atualizado a cada segundo. O disco é o espaço ocupado no disco do Windows. Clique para abrir o Monitor de Atividade."));
    Row clock = Popup(L"Relógio", { L"Dia, data e hora", L"Só a hora" }, [] { return Setting(L"relogio_curto", L"0") == L"1" ? 1 : 0; },
                      [](int i) { SetSetting(L"relogio_curto", i == 1 ? L"1" : L"0"); });
    clock.icon = 0xE787; clock.iconColor = C_GRAY;
    // issue #43: 24 hours or 12 hours (AM/PM); Automatic follows Windows time format
    Row formato = Popup(L"Formato da hora", { L"Automático", L"24 horas", L"12 horas (AM/PM)" },
                        [] { auto v = Setting(L"relogio_formato", L"auto"); return v == L"24" ? 1 : v == L"12" ? 2 : 0; },
                        [](int i) { SetSetting(L"relogio_formato", i == 1 ? L"24" : i == 2 ? L"12" : L"auto"); });
    formato.icon = 0xE916; formato.iconColor = C_GRAY;
    // issues #247 and #264: Celsius or Fahrenheit (widgets, Weather app); Automatic follows Windows region
    Row temp = Popup(L"Temperatura", { L"Automático", L"Celsius (°C)", L"Fahrenheit (°F)" },
                     [] { auto v = Setting(L"temperatura", L"auto"); return v == L"c" ? 1 : v == L"f" ? 2 : 0; },
                     [](int i) { SetSetting(L"temperatura", i == 1 ? L"c" : i == 2 ? L"f" : L"auto"); });
    temp.icon = 0xE9CA; temp.iconColor = C_GRAY;
    // issue #38: seconds on bar clock
    Row segundos = Toggle(L"Mostrar os segundos", [] { return Setting(L"relogio_segundos", L"0") == L"1"; },
                          [](bool v) { SetSetting(L"relogio_segundos", v ? L"1" : L"0"); });
    segundos.icon = 0xE916; segundos.iconColor = C_GRAY;
    // Reddit (dognite, 11/20/2026): no bar on secondary monitors (the top of them goes back to the windows)
    Row todos = Toggle(L"Mostrar a barra de menus em todos os monitores", [] { return Setting(L"barra_todos_monitores", L"1") != L"0"; },
                       [](bool v) { SetSetting(L"barra_todos_monitores", v ? L"1" : L"0"); },
                       L"Desligado, a barra de menus fica só no monitor principal e os outros usam a tela inteira.");
    todos.icon = 0xE7F4; todos.iconColor = C_GRAY;
    // issue #8: the orange (microphone) /green (camera) dot between Control Center and the date, like on macOS
    Row priv = Toggle(L"Mostrar o uso do microfone e da câmera", [] { return Setting(L"barra_privacidade", L"1") != L"0"; },
                      [](bool v) { SetSetting(L"barra_privacidade", v ? L"1" : L"0"); },
                      L"Uma bolinha laranja (microfone) ou verde (câmera) aparece ao lado da data enquanto um app usa um deles.");
    priv.icon = 0xE720; priv.iconColor = C_ORANGE;
    // issue #29: sem barra em cima, junto do Dock
    Row baixo = Toggle(L"Barra de menus embaixo, junto do Dock", [] { return Setting(L"barra_embaixo", L"0") == L"1"; },
                       [](bool v) { SetSetting(L"barra_embaixo", v ? L"1" : L"0"); },
                       L"Os menus ficam à esquerda do Dock e os ícones e o relógio à direita. Precisa do Dock embaixo, no monitor principal; não vale no tema Leopard.");
    baixo.icon = 0xE90E; baixo.iconColor = C_GRAY;
    // issue #40: como no Mac, a barra some e as janelas usam o topo da tela; aparece com o ponteiro no topo
    Row ocultar = Toggle(L"Ocultar e mostrar a barra de menus automaticamente", [] { return Setting(L"barra_ocultar", L"0") == L"1"; },
                         [](bool v) { SetSetting(L"barra_ocultar", v ? L"1" : L"0"); },
                         L"As janelas usam a tela inteira. Leve o ponteiro até o topo da tela para a barra aparecer.");
    ocultar.icon = 0xE8A7; ocultar.iconColor = C_GRAY;
    // issue #179: tira a barra de menus de vez (para usar outra, como a YASB); volta desligando aqui
    Row desligar = Toggle(L"Desligar a barra de menus", [] { return Setting(L"barra_desligada", L"0") == L"1"; },
                          [](bool v) { SetSetting(L"barra_desligada", v ? L"1" : L"0"); },
                          L"A barra de menus não aparece e as janelas usam o topo da tela. Para ela voltar, desligue esta opção aqui (abra o Ajustes pelo Spotlight ou por Win+I).");
    desligar.icon = 0xE8A7; desligar.iconColor = C_GRAY;
    // issue #53: em tela cheia (fora de jogos) a barra aparece com o ponteiro no topo, como no Mac
    Row telaCheia = Toggle(L"Mostrar a barra de menus em tela cheia", [] { return Setting(L"barra_tela_cheia", L"1") == L"1"; },
                           [](bool v) { SetSetting(L"barra_tela_cheia", v ? L"1" : L"0"); },
                           L"Com um app em tela cheia, leve o ponteiro até o topo da tela para a barra aparecer. Nunca em jogos.");
    telaCheia.icon = 0xE740; telaCheia.iconColor = C_GRAY;
    // issue #68: a altura da barra (a do tema, menos 3 ou mais 6 pt)
    Row altura = Popup(L"Altura da barra de menus", { L"Menor", L"Padrão", L"Maior" },
                       [] { std::wstring a = Setting(L"barra_altura", L"padrao"); return a == L"menor" ? 0 : a == L"maior" ? 2 : 1; },
                       [](int i) { SetSetting(L"barra_altura", i == 0 ? L"menor" : i == 2 ? L"maior" : L"padrao"); });
    altura.icon = 0xE8A7; altura.iconColor = C_GRAY;
    // issue #150: the Windows logo instead of the apple, in the corner of the bar
    Row logo = Popup(L"Logo da barra de menus", { L"Maçã", L"Windows" },
                     [] { return Setting(L"logo_barra", L"apple") == L"windows" ? 1 : 0; },
                     [](int i) { SetSetting(L"logo_barra", i == 1 ? L"windows" : L"apple"); });
    logo.icon = 0xE782; logo.iconColor = C_GRAY;
    p.groups.push_back(G({ clock, formato, segundos, temp, desligar, ocultar, telaCheia, altura, logo, baixo, todos, priv }));
    return p;
}

static float NumSetting(const wchar_t* k, float def) { std::wstring v = Setting(k, L""); return v.empty() ? def : (float)_wtof(v.c_str()); }
static std::function<void(float)> SetNum(const wchar_t* k) { std::wstring kk = k; return [kk](float v) { SetSetting(kk.c_str(), std::to_wstring((int)std::lround(v))); }; }

// ================= Dynamic Island (issue #8: own page; previously it was at the end of the Control Center)
Page IlhaDinamica() {
    Page p;
    // Dynamic Island (src/shell/ilha.cpp): off by default; the other options are only valid with it turned on
    auto on = [](const wchar_t* k, const wchar_t* d) { std::wstring kk = k, dd = d; return std::function<bool()>([kk, dd] { return Setting(kk.c_str(), dd.c_str()) == L"1"; }); };
    auto set = [](const wchar_t* k) { std::wstring kk = k; return std::function<void(bool)>([kk](bool v) { SetSetting(kk.c_str(), v ? L"1" : L"0"); Rebuild(); }); };
    std::vector<Row> ilha = { Toggle(L"Ilha Dinâmica", on(L"ilha", L"0"), set(L"ilha"),
                                     L"Mostra no topo da tela a música tocando, timers, notificações, downloads, o volume e uma estante de arquivos. Passe o ponteiro sobre ela para abrir.") };
    if (Setting(L"ilha", L"0") == L"1") {
        // style: notch (notch stuck to the top), island (pill always in the bar) or only when something happens
        Row est = Popup(L"Estilo", { L"Notch", L"Ilha", L"Só quando houver algo" },
                        [] { std::wstring v = Setting(L"ilha_estilo", L"notch"); return v == L"ilha" ? 1 : v == L"notificacao" ? 2 : 0; },
                        [](int i) { SetSetting(L"ilha_estilo", i == 1 ? L"ilha" : i == 2 ? L"notificacao" : L"notch"); });
        ilha.push_back(est);
        ilha.push_back(Toggle(L"Abrir ao passar o ponteiro", on(L"ilha_passar", L"1"), set(L"ilha_passar")));
        ilha.push_back(Toggle(L"Mostrar notificações na ilha", on(L"ilha_notificacoes", L"1"), set(L"ilha_notificacoes")));
        ilha.push_back(Toggle(L"Mostrar o volume na ilha", on(L"ilha_volume", L"1"), set(L"ilha_volume")));
        ilha.push_back(Toggle(L"Avisar “Copiado” ao copiar", on(L"ilha_copiado", L"1"), set(L"ilha_copiado"),
                              L"Um aviso rápido na ilha quando você copia um texto, uma imagem ou arquivos."));
    }
    // issue #40: with the island turned off (or in the "Only when there is something" style), it appears on the Shelf when dragging a file to the top
    if (Setting(L"ilha", L"0") != L"1" || Setting(L"ilha_estilo", L"notch") == L"notificacao")
        ilha.push_back(Toggle(L"Mostrar ao arrastar arquivos", on(L"ilha_arrastar", L"1"), set(L"ilha_arrastar"),
                              L"Arraste um arquivo até o topo da tela e a ilha aparece aberta na Estante, mesmo quando ela não fica à mostra."));
    p.groups.push_back(G(ilha, L"Ilha Dinâmica"));
    if (Setting(L"ilha", L"0") == L"1") {
        bool tahoe = Setting(L"liquid_glass", L"0") == L"1";
        std::vector<Row> fundo = { Toggle(L"Fundo de vidro", on(L"ilha_vidro", L"0"), set(L"ilha_vidro"),
                                          L"Deixa a ilha com transparência em vidro (Liquid Glass ou fosco), como o Dock e os outros módulos.") };
        if (Setting(L"ilha_vidro", L"0") == L"1") {
            static const wchar_t* cores[] = { L"auto", L"clara", L"escura", L"destaque" };
            Row cor = Popup(L"Cor do vidro", { L"Automática", L"Clara", L"Escura", L"Cor de destaque" },
                            [] { std::wstring v = Setting(L"ilha_cor", L"auto"); for (int i = 0; i < 4; i++) if (v == cores[i]) return i; return 0; },
                            [](int i) { SetSetting(L"ilha_cor", cores[std::clamp(i, 0, 3)]); });
            float opacDef = tahoe ? 39.f : 45.f;
            Row opac = Slider(L"Opacidade do vidro", 0, 100, [opacDef] { return NumSetting(L"ilha_opacidade", opacDef); }, SetNum(L"ilha_opacidade"), L"Transparente", L"Sólido");
            opac.hasDef = true; opac.def = opacDef;
            fundo.push_back(cor);
            fundo.push_back(opac);
        }
        p.groups.push_back(G(fundo, L"Fundo"));
        p.groups.push_back(G({ Note(L"Na ilha também ficam a bolinha laranja (microfone) ou verde (câmera) em uso, o timer (aba Timer: pausar, parar, ±1 minuto) e o histórico do que você copiou (aba Transferência).") }));
    }
    return p;
}

// ================= Customizing the Dock /Table (request dated 11/20/2026, in the MyDockFinder line)
// The Shell reads each key (dock.cpp ReadSettings, mesa.cpp ReadMedidas, widgets.cpp SettingsChanged) as soon as the
// settings.txt changes. Empty key = the measured standard of the Mac in each theme.
static Row Flag(const std::wstring& label, const wchar_t* k, const wchar_t* def, const std::wstring& detail = L"") {
    std::wstring kk = k, dd = def;
    return Toggle(label, [kk, dd] { return Setting(kk.c_str(), dd.c_str()) != L"0"; }, [kk](bool on) { SetSetting(kk.c_str(), on ? L"1" : L"0"); }, detail);
}
static std::wstring IconesDockDir() {
    PWSTR p = nullptr;
    std::wstring d;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &p))) { d = std::wstring(p) + L"\\Shell\\icones-dock"; CoTaskMemFree(p); }
    return d;
}

Page PersonalizarDock() {
    Page p;
    bool tahoe = Setting(L"liquid_glass", L"0") == L"1";
    Row esp = Slider(L"Espaço entre os ícones", 0, 32, [] { return NumSetting(L"dock_espaco", 0); }, SetNum(L"dock_espaco"), L"Juntos", L"Separados");
    esp.hasDef = true; esp.def = 0;
    Row marg = Slider(L"Distância da borda da tela", 0, 40, [] { return NumSetting(L"dock_margem", 5); }, SetNum(L"dock_margem"), L"Encostado", L"Longe");
    marg.hasDef = true; marg.def = 5;
    // no Mac a janela maximizada encosta no Dock; quem quiser um respiro entre os dois escolhe aqui (issue #8)
    Row folga = Slider(L"Espaço acima das janelas maximizadas", 0, 24, [] { return NumSetting(L"dock_folga", 0); }, SetNum(L"dock_folga"), L"Encostado", L"Longe");
    folga.hasDef = true; folga.def = 0;
    p.groups.push_back(G({ esp, marg, folga }, L"Tamanho e Espaço"));
    float raioDef = tahoe ? 61.f : 43.f, opacDef = tahoe ? 39.f : 45.f;
    Row raio = Slider(L"Arredondamento dos cantos", 0, 100, [raioDef] { return NumSetting(L"dock_raio", raioDef); }, SetNum(L"dock_raio"), L"Reto", L"Pílula");
    raio.hasDef = true; raio.def = raioDef;
    static const wchar_t* cores[] = { L"auto", L"clara", L"escura", L"destaque" };
    Row cor = Popup(L"Cor do vidro", { L"Automática", L"Clara", L"Escura", L"Cor de destaque" },
                    [] { std::wstring v = Setting(L"dock_cor", L"auto"); for (int i = 0; i < 4; i++) if (v == cores[i]) return i; return 0; },
                    [](int i) { SetSetting(L"dock_cor", cores[std::clamp(i, 0, 3)]); });
    Row opac = Slider(L"Opacidade do vidro", 0, 100, [opacDef] { return NumSetting(L"dock_opacidade", opacDef); }, SetNum(L"dock_opacidade"), L"Transparente", L"Sólido");
    opac.hasDef = true; opac.def = opacDef;
    p.groups.push_back(G({ raio, cor, opac }, L"Fundo"));
    Row ind = Popup(L"Indicador de app aberto", { L"Ponto", L"Traço" }, [] { return Setting(L"dock_indicador", L"ponto") == L"traco" ? 1 : 0; },
                    [](int i) { SetSetting(L"dock_indicador", i == 1 ? L"traco" : L"ponto"); });
    // issue #40: Launchpad icons smaller (grid remains the same)
    Row lpIcones = Popup(L"Tamanho dos ícones do Launchpad", { L"Large", L"Médio", L"Small" },
                         [] { double v = _wtof(Setting(L"launchpad_icones", L"1").c_str()); return v < 0.78 ? 2 : v < 0.93 ? 1 : 0; },
                         [](int i) { SetSetting(L"launchpad_icones", i == 2 ? L"0.7" : i == 1 ? L"0.85" : L"1"); });
    p.groups.push_back(G({ Flag(L"Mostrar o Finder", L"dock_finder", L"1", L"Desligado, o Finder só aparece no Dock com uma janela aberta."),
                           Flag(L"Mostrar o Launchpad", L"dock_launchpad", L"1"), lpIcones, Flag(L"Mostrar a divisória", L"dock_separador", L"1"),
                           Flag(L"Separar os apps abertos que não estão no Dock", L"dock_separar_abertos", L"1"),
                           Flag(L"Pôr os ícones fora do formato num quadrado cinza (Tahoe e Golden Gate)", L"dock_icones_cinza", L"1"),
                           Flag(L"Mostrar o nome ao passar o ponteiro", L"dock_rotulos", L"1"), ind,
                           Flag(L"Mostrar indicadores de aplicativos abertos", L"indicadores", L"1"),
                           Flag(L"Animar aplicativos ao abrir", L"animar_abertura", L"1"),
                           Flag(L"Pular quando chega uma notificação", L"pulo_notificacao", L"1") }, L"Itens e Animações"));
    p.groups.push_back(G({ Button(L"Ícones próprios", L"Abrir a Pasta…", [] {
                               std::wstring d = IconesDockDir();
                               if (d.empty()) return;
                               SHCreateDirectoryExW(nullptr, d.c_str(), nullptr);
                               ShellExecuteW(nullptr, L"open", d.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                           }, L"Ponha um PNG com o nome do .exe (chrome.png, discord.png) ou do app (Google Chrome.png) nesta pasta para trocar o ícone dele no Dock. Imagens de 512 × 512 com a margem do Mac ficam melhores.") }, L"Ícones"));
    p.groups.push_back(Plain(Buttons({ { L"Restore Defaults", [] {
        for (auto k : { L"dock_espaco", L"dock_margem", L"dock_folga", L"dock_raio", L"dock_opacidade" }) SetSetting(k, L"");
        SetSetting(L"dock_cor", L"auto"); SetSetting(L"dock_indicador", L"ponto");
        for (auto k : { L"dock_launchpad", L"dock_separador", L"dock_separar_abertos", L"dock_rotulos" }) SetSetting(k, L"1");
        Rebuild();
    } } })));
    return p;
}

Page PersonalizarMesa() {
    Page p;
    Row tam = Slider(L"Icon size", 16, 128, [] { return NumSetting(L"mesa_icone_tamanho", 64); }, SetNum(L"mesa_icone_tamanho"), L"Small", L"Large");
    tam.hasDef = true; tam.def = 64;
    Row esp = Slider(L"Grid spacing", -20, 80, [] { return NumSetting(L"mesa_espaco", 0); }, SetNum(L"mesa_espaco"), L"Compact", L"Spacious");
    esp.hasDef = true; esp.def = 0;
    Row txt = Slider(L"Text size", 10, 16, [] { return NumSetting(L"mesa_texto", 12); }, SetNum(L"mesa_texto"), L"10", L"16");
    txt.hasDef = true; txt.def = 12;
    p.groups.push_back(G({ Flag(L"Show desktop icons", L"mesa_icones", L"1"), tam, esp, txt,
                           Toggle(L"Align to grid", [] { return Setting(L"mesa_grade", L"0") == L"1"; }, [](bool on) { SetSetting(L"mesa_grade", on ? L"1" : L"0"); }),
                           Toggle(L"Use Stacks", [] { return Setting(L"mesa_pilhas", L"0") == L"1"; }, [](bool on) { SetSetting(L"mesa_pilhas", on ? L"1" : L"0"); },
                                  L"Groups desktop files by type.") }, L"Desktop Icons"));
    p.groups.push_back(G({ Flag(L"Tempo", L"widget.tempo.on", L"1"), Flag(L"Relógio", L"widget.relogio.on", L"1"), Flag(L"Calendário", L"widget.calendario.on", L"1"),
                           Flag(L"Relógio Mundial", L"widget.mundial.on", L"1"), Flag(L"Nascer do Sol", L"widget.sol.on", L"1") }, L"Desktop Widgets"));
    p.groups.push_back(Plain(Buttons({ { L"Restore Defaults", [] {
        for (auto k : { L"mesa_icone_tamanho", L"mesa_espaco", L"mesa_texto" }) SetSetting(k, L"");
        Rebuild();
    } } })));
    return p;
}

static const wchar_t* kWorkspaceProfileSettings[] = {
    L"aparencia_auto", L"liquid_glass", L"golden_gate", L"leopard", L"liquid_estilo", L"destaque",
    L"dock_posicao", L"dock_monitor", L"dock_cor", L"dock_opacidade", L"dock_indicador", L"dock_rotulos",
    L"dock_espaco", L"dock_margem", L"dock_folga", L"dock_raio",
    L"mesa_icones", L"mesa_grade", L"mesa_pilhas", L"mesa_icone_tamanho", L"mesa_espaco", L"mesa_texto",
    L"widget.tempo.on", L"widget.relogio.on", L"widget.calendario.on", L"widget.mundial.on", L"widget.sol.on",
    L"papel_animado_arquivo", L"papel_animado_pausado", L"papel_animado_loop", L"papel_animado"
};

static std::wstring WorkspaceProfileKey(const std::wstring& id, const wchar_t* key) {
    return L"workspace_" + id + L"_" + key;
}

static void SaveWorkspaceProfile(const std::wstring& id) {
    for (const wchar_t* key : kWorkspaceProfileSettings)
        SetSetting(WorkspaceProfileKey(id, key).c_str(), Setting(key, L""));
    SetSetting(WorkspaceProfileKey(id, L"wallpaper").c_str(), sys::Wallpaper());
    SetSetting(WorkspaceProfileKey(id, L"saved").c_str(), L"1");
    Rebuild();
}

static void ApplyWorkspaceProfile(const std::wstring& id) {
    if (Setting(WorkspaceProfileKey(id, L"saved").c_str(), L"0") != L"1") return;
    std::wstring wallpaper = Setting(WorkspaceProfileKey(id, L"wallpaper").c_str(), L"");
    bool wallpaperFailed = false;
    if (!wallpaper.empty() && !sys::SetWallpaper(wallpaper)) wallpaperFailed = true;
    for (const wchar_t* key : kWorkspaceProfileSettings)
        SetSetting(key, Setting(WorkspaceProfileKey(id, key).c_str(), L""));
    if (wallpaperFailed)
        MessageBoxW(Window(), L"The saved wallpaper could not be restored. Other profile settings were applied.",
                    L"WacOS Workspace", MB_OK | MB_ICONWARNING);
    Rebuild();
}

// ================= Mesa is Dotsk
Page MesaDock() {
    Page p;
    auto num = [](const wchar_t* k, const wchar_t* d) { return (float)_wtof(Setting(k, d).c_str()); };
    auto flag = [](const wchar_t* k, const wchar_t* d) { std::wstring kk = k, dd = d; return std::function<bool()>([kk, dd] { return Setting(kk.c_str(), dd.c_str()) == L"1"; }); };
    auto setFlag = [](const wchar_t* k) { std::wstring kk = k; return std::function<void(bool)>([kk](bool on) { SetSetting(kk.c_str(), on ? L"1" : L"0"); }); };
    Row size = Slider(L"Tamanho", 16, 128, [num] { return num(L"tamanho", L"48"); }, [](float v) { SetSetting(L"tamanho", std::to_wstring((int)std::lround(v))); }, L"Small", L"Large");
    Row mag = Toggle(L"Ampliação", flag(L"ampliacao", L"0"), setFlag(L"ampliacao"));
    Row magSize = Slider(L"Tamanho da ampliação", 16, 256, [num] { return num(L"ampliacao_tamanho", L"128"); },
                         [](float v) { SetSetting(L"ampliacao_tamanho", std::to_wstring((int)std::lround(v))); }, L"Small", L"Large");
    magSize.enabled = Setting(L"ampliacao", L"0") == L"1";
    size.hasDef = true; size.def = 48;
    magSize.hasDef = true; magSize.def = 128;
    // dock_posicao = baixo | esquerda | direita (o Dock do Leopard, a prateleira em perspectiva, fica sempre embaixo)
    Row pos = Popup(L"Posição na tela", { L"Esquerda", L"Embaixo", L"Direita" }, [] {
        std::wstring v = Setting(L"dock_posicao", L"baixo");
        return v == L"esquerda" ? 0 : v == L"direita" ? 2 : 1;
    }, [](int i) { SetSetting(L"dock_posicao", i == 0 ? L"esquerda" : i == 2 ? L"direita" : L"baixo"); });
    // Monitor do Dock (dock_monitor = nome do monitor, ex. \\.\DISPLAY2; vazio = o principal). A barra de
    // menus are available on everyone; the Dock only in this one.
    std::vector<std::wstring> monDev{ L"", L"todos" }, monName{ L"Tela principal", L"Todos os monitores" };  // PR #355: "all" is an option, the default follows the main one
    {
        struct Ctx { std::vector<std::wstring>*dev, *name; } ctx{ &monDev, &monName };
        EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR hm, HDC, LPRECT, LPARAM p) -> BOOL {
            auto* c = (Ctx*)p;
            MONITORINFOEXW mi{}; mi.cbSize = sizeof(mi);
            if (!GetMonitorInfoW(hm, &mi) || (mi.dwFlags & MONITORINFOF_PRIMARY)) return TRUE;
            DISPLAY_DEVICEW dd{ sizeof(dd) };
            std::wstring name = mi.szDevice;
            if (name.rfind(L"\\\\.\\", 0) == 0) name = name.substr(4);  // \\.\DISPLAY2 -> DISPLAY2
            if (EnumDisplayDevicesW(mi.szDevice, 0, &dd, 0) && dd.DeviceString[0]) name += std::wstring(L" (") + dd.DeviceString + L")";
            c->dev->push_back(mi.szDevice);
            c->name->push_back(name);
            return TRUE;
        }, (LPARAM)&ctx);
    }
    Row monRow = Popup(L"Monitor do Dock", monName,
                       [monDev] { std::wstring v = Setting(L"dock_monitor", L""); for (int i = 0; i < (int)monDev.size(); i++) if (!_wcsicmp(v.c_str(), monDev[i].c_str())) return i; return 0; },
                       [monDev](int i) { SetSetting(L"dock_monitor", monDev[std::clamp(i, 0, (int)monDev.size() - 1)]); });
    monRow.enabled = monDev.size() > 2;
    // Smart: only hides when a window touches the Dock (request from a user on Reddit)
    // issue #179: "Off" removes the Dock for good (to use another one, like MyDockFinder), without reserving space
    Row hide = Popup(L"Ocultar o Dock", { L"Nunca", L"Automaticamente", L"Quando uma janela encostar nele", L"Desligado (nunca aparece)" },
                     [] { std::wstring v = Setting(L"ocultar", L"0"); return v == L"1" ? 1 : v == L"inteligente" ? 2 : v == L"desligado" ? 3 : 0; },
                     [](int i) { SetSetting(L"ocultar", i == 1 ? L"1" : i == 2 ? L"inteligente" : i == 3 ? L"desligado" : L"0"); });
    // issue #8 (macOS: "Minimize windows to app icon"): The minimized window goes to the app icon, without the
    // thumbnail between Downloads and the Recycle Bin; clicking the icon brings back
    Row minIcon = Toggle(L"Minimizar janelas no ícone do aplicativo", flag(L"dock_minimizar_no_icone", L"0"), setFlag(L"dock_minimizar_no_icone"));
    Row anim = Toggle(L"Animar aplicativos ao abrir", flag(L"animar_abertura", L"1"), setFlag(L"animar_abertura"));
    Row ind = Toggle(L"Mostrar indicadores de aplicativos abertos", flag(L"indicadores", L"1"), setFlag(L"indicadores"));
    Row dl = Toggle(L"Mostrar a pasta Downloads no Dock", flag(L"dock_downloads", L"1"), setFlag(L"dock_downloads"));
    Row pers = Link(L"Personalizar o Dock…", [] { Push(L"Personalizar o Dock", PersonalizarDock); });
    p.groups.push_back(G({ size, mag, magSize, pos, monRow, hide, minIcon, anim, ind, dl, pers }, L"Dock"));
    // as in macOS 15/26 (Desk & Dock > Desktop & Visual Organizer)
    // macOS 14+: "Show Items: On Table" (same as "Hide Table Icons" table menu)
    Row icons = Toggle(L"Mostrar ícones na mesa", [] { return Setting(L"mesa_icones", L"1") != L"0"; }, [](bool v) { SetSetting(L"mesa_icones", v ? L"1" : L"0"); });
    Row persMesa = Link(L"Personalizar a Mesa…", [] { Push(L"Personalizar a Mesa", PersonalizarMesa); });
    p.groups.push_back(G({ icons, persMesa, Popup(L"Clicar no papel de parede para mostrar a mesa", { L"Sempre", L"Só no Organizador Visual", L"Nunca" },
                                 [] { std::wstring v = Setting(L"clique_mostra_mesa", L"palco"); return v == L"1" ? 0 : v == L"0" ? 2 : 1; },
                                 [](int i) { SetSetting(L"clique_mostra_mesa", i == 0 ? L"1" : i == 2 ? L"0" : L"palco"); }) }, L"Área de Trabalho"));
    p.groups.push_back(G({ Toggle(L"Arrastar janelas para as bordas da tela para organizar", [] { return sys::SnapEnabled(); },
                                  [](bool on) { sys::SetSnapEnabled(on); if (on && Setting(L"encaixe_windows", L"0") == L"1") SystemParametersInfoW(0x0083, TRUE, nullptr, 0); }),
                           // Windows Snap instead of ours: dragging a maximized app (Chrome, Discord) demaximizes it (PR #14)
                           Toggle(L"Usar o encaixe do Windows (Snap)", [] { return Setting(L"encaixe_windows", L"0") == L"1"; },
                                  [](bool v) {
                                      SetSetting(L"encaixe_windows", v ? L"1" : L"0");
                                      // right away, without restarting the Shell (0x0083 = SPI_SETWINARRANGING, only in this session)
                                      if (v && sys::SnapEnabled()) SystemParametersInfoW(0x0083, TRUE, nullptr, 0);
                                      else if (!v && FindWindowW(L"ShellMensagens", nullptr)) SystemParametersInfoW(0x0083, FALSE, nullptr, 0);
                                  }),
                           // issue #4: as on Mac, the Finder remains in Alt+Tab even without a window; off, only with window open
                           Toggle(L"Mostrar o Finder no Alt+Tab mesmo sem janelas", [] { return Setting(L"seletor_finder", L"1") != L"0"; },
                                  [](bool v) { SetSetting(L"seletor_finder", v ? L"1" : L"0"); }),
                           Uri(L"Navegador padrão", L"ms-settings:defaultapps") }, L"Janelas"));
    {
        std::vector<Row> profiles;
        const std::pair<const wchar_t*, const wchar_t*> choices[] = {
            { L"Trabalho", L"trabalho" }, { L"Foco", L"foco" }, { L"Criativo", L"criativo" }
        };
        for (const auto& choice : choices) {
            std::wstring label = choice.first, id = choice.second;
            profiles.push_back(Button(label, Tr(L"Salvar"), [id] { SaveWorkspaceProfile(id); }, Tr(L"Substituir o perfil salvo com as configurações atuais.")));
            Row apply = Button(label, Tr(L"Aplicar"), [id] { ApplyWorkspaceProfile(id); }, Tr(L"Restaura aparência, Dock, mesa, widgets e papel de parede."));
            apply.enabled = Setting(WorkspaceProfileKey(id, L"saved").c_str(), L"0") == L"1";
            profiles.push_back(std::move(apply));
        }
        profiles.push_back(Note(L"Salve e aplique até três perfis de personalização. Os atalhos e as posições dos ícones da mesa não são alterados."));
        p.groups.push_back(G(std::move(profiles), L"Perfis do Espaço de Trabalho"));
    }
    // Visual Organizer (Stage Manager): only the front app on the screen, the others in a strip to the left
    p.groups.push_back(G({ Toggle(L"Organizador Visual", flag(L"organizador", L"0"), setFlag(L"organizador")) }, L"",
                         L"Os outros apps ficam numa faixa à esquerda; clique numa miniatura para trazer o app."));
    // Active Corners (as on Mac): one action per corner of the screen; the shell reads canto_se/sd/ie/id
    {
        static const wchar_t* vals[] = { L"nada", L"mission", L"janelas", L"mesa", L"launchpad", L"notificacoes", L"central", L"spotlight", L"bloquear", L"tela", L"nota" };
        static const std::vector<std::wstring> names = { L"Nada", L"Mission Control", L"Janelas do Aplicativo", L"Mesa", L"Launchpad", L"Central de Notificações",
                                                         L"Central de Controle", L"Spotlight", L"Bloquear Tela", L"Descansar a Tela", L"Nota Rápida" };
        const int NV = (int)(sizeof(vals) / sizeof(vals[0]));
        auto corner = [](const wchar_t* label, const wchar_t* key, const wchar_t* def) {
            std::wstring k = key, d = def;
            return Popup(label, names,
                         [k, d] { std::wstring v = Setting(k.c_str(), d.c_str()); for (int i = 0; i < NV; i++) if (v == vals[i]) return i; return 0; },
                         [k](int i) { SetSetting(k.c_str(), vals[std::clamp(i, 0, NV - 1)]); });
        };
        p.groups.push_back(G({ corner(L"Canto superior esquerdo", L"canto_se", L"nada"), corner(L"Canto superior direito", L"canto_sd", L"nada"),
                               corner(L"Canto inferior esquerdo", L"canto_ie", L"nada"), corner(L"Canto inferior direito", L"canto_id", L"nota"),
                               Note(L"Leve o ponteiro até um canto da tela para fazer a ação. Não funciona arrastando nem com um app em tela cheia.") },
                             L"Cantos Ativos"));
    }
    return p;
}

Page Fundo();

Page BoasVindas() {
    Page p;
    bool returning = Setting(L"workspace_welcome_done", L"0") == L"1";
    bool savedProfile = false;
    for (const wchar_t* id : { L"trabalho", L"foco", L"criativo" })
        savedProfile |= Setting(WorkspaceProfileKey(id, L"saved").c_str(), L"0") == L"1";
    p.groups.push_back(G({
        Note(returning ? L"Welcome back. Your WacOS settings and workspace profiles are ready whenever you want to adjust them."
                       : L"Welcome to WacOS. Choose a starting point, then personalize your wallpaper, appearance, desktop, and Dock."),
        Note(savedProfile ? L"You already have saved workspace profiles. Apply one in Desktop & Dock."
                          : L"Workspace profiles can save your appearance, wallpaper, desktop widgets, and Dock for later.")
    }, L"Bem-vindo ao WacOS"));
    p.groups.push_back(G({
        Button(L"Aparência", L"Abrir", [] {
            SetSetting(L"workspace_welcome_done", L"1");
            SetSetting(L"ajustes_pagina", L"aparencia");
            Push(L"Aparência", Aparencia);
        }, L"Escolha o tema e as cores."),
        Button(L"Imagem de Fundo", L"Abrir", [] {
            SetSetting(L"workspace_welcome_done", L"1");
            SetSetting(L"ajustes_pagina", L"fundo");
            Push(L"Imagem de Fundo", Fundo);
        }, L"Escolha uma imagem ou vídeo para a mesa."),
        Button(L"Mesa e Dock", L"Abrir", [] {
            SetSetting(L"workspace_welcome_done", L"1");
            SetSetting(L"ajustes_pagina", L"dock");
            Push(L"Mesa e Dock", MesaDock);
        }, L"Configure ícones, widgets, Dock e perfis.")
    }, L"Personalize o WacOS"));
    p.groups.push_back(Plain(Buttons({ { L"Concluir", [] {
        SetSetting(L"workspace_welcome_done", L"1");
        SetSetting(L"ajustes_pagina", L"geral");
        Push(L"Geral", Geral);
    } } })));
    return p;
}

// ================= Screens
static bool g_allRes;  // Screens: "Show all resolutions"

Page Telas() {
    Page p;
    DISPLAY_DEVICEW dd{ sizeof(dd) }, mon{ sizeof(mon) };
    std::wstring name = L"Tela";
    for (DWORD k = 0; EnumDisplayDevicesW(nullptr, k, &dd, 0); k++)
        if (dd.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) { if (EnumDisplayDevicesW(dd.DeviceName, 0, &mon, 0) && mon.DeviceString[0]) name = mon.DeviceString; break; }
    auto mode = sys::CurrentResolution();
    std::wstring wall = sys::Wallpaper();
    // monitor with the background image on the screen and the foot, as in macOS 26; name below
    Row head; head.kind = Kind::Custom; head.height = 150;
    head.draw = [name, mode, wall](Ctx& c, D2D1_RECT_F rr) {
        float cx = (rr.left + rr.right) / 2;
        float ar = mode.h ? (float)mode.w / mode.h : 1.6f;
        float h = 78, w = std::min(220.f, h * ar);
        D2D1_RECT_F scr = D2D1::RectF(cx - w / 2, rr.top + 14, cx + w / 2, rr.top + 14 + h);
        c.br->SetColor(D2D1::ColorF(0.08f, 0.08f, 0.09f, 1));
        c.dc->FillRoundedRectangle(D2D1::RoundedRect(scr, 5, 5), c.br);
        D2D1_RECT_F in = D2D1::RectF(scr.left + 3, scr.top + 3, scr.right - 3, scr.bottom - 3);
        if (ID2D1Bitmap* b = BitmapFromFile(wall, 480)) {
            auto s2 = b->GetSize();
            float k = std::max((in.right - in.left) / s2.width, (in.bottom - in.top) / s2.height);
            float dw = s2.width * k, dh = s2.height * k, mx = (in.left + in.right) / 2, my = (in.top + in.bottom) / 2;
            c.dc->PushAxisAlignedClip(in, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            c.dc->DrawBitmap(b, D2D1::RectF(mx - dw / 2, my - dh / 2, mx + dw / 2, my + dh / 2), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
            c.dc->PopAxisAlignedClip();
        } else { c.br->SetColor(c.accent); c.dc->FillRectangle(in, c.br); }
        c.br->SetColor(D2D1::ColorF(0.55f, 0.55f, 0.57f, 1));  // Late
        c.dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 22, scr.bottom, cx + 22, scr.bottom + 6), 1.5f, 1.5f), c.br);
        Text(c, name, D2D1::RectF(rr.left, scr.bottom + 14, rr.right, scr.bottom + 34), c.center, c.text);
        // setinha embaixo do nome (a tela escolhida), como no Mac
        c.br->SetColor(c.dark ? D2D1::ColorF(1, 1, 1, 0.10f) : D2D1::ColorF(0, 0, 0, 0.08f));
        c.dc->FillRectangle(D2D1::RectF(rr.left - 20, rr.bottom - 1, rr.right + 20, rr.bottom), c.br);
    };
    p.groups.push_back(Plain(head));

    // resolutions in a list inside the box (the current one highlighted); "Show all" opens those of other proportions
    auto res = sys::Resolutions();
    std::vector<sys::Mode> shown;
    float curAr = mode.h ? (float)mode.w / mode.h : 0;
    for (auto& m : res) {
        bool dup = false;
        for (auto& o : shown) if (o.w == m.w && o.h == m.h) dup = true;
        if (dup) continue;
        if (!g_allRes && m.h && std::fabs((float)m.w / m.h - curAr) > 0.02f) continue;
        shown.push_back(m);
    }
    std::sort(shown.begin(), shown.end(), [](const sys::Mode& a, const sys::Mode& b) { return a.w * a.h > b.w * b.h; });
    if (!g_allRes && shown.size() > 6) {  // at 6 around the current
        int ci = 0;
        for (int k = 0; k < (int)shown.size(); k++) if (shown[k].w == mode.w && shown[k].h == mode.h) ci = k;
        int from = std::clamp(ci - 2, 0, (int)shown.size() - 6);
        shown = std::vector<sys::Mode>(shown.begin() + from, shown.begin() + from + 6);
    }
    Group rg = G({});
    if (!shown.empty()) {
        Row list; list.kind = Kind::Custom; list.height = 8 + shown.size() * 34.f;
        list.draw = [shown, mode](Ctx& c, D2D1_RECT_F rr) {
            for (size_t k = 0; k < shown.size(); k++) {
                D2D1_RECT_F r = D2D1::RectF(rr.left + 8, rr.top + 4 + k * 34, rr.right - 8, rr.top + 4 + (k + 1) * 34);
                bool cur = shown[k].w == mode.w && shown[k].h == mode.h;
                if (cur) { c.br->SetColor(c.dark ? D2D1::ColorF(1, 1, 1, 0.16f) : D2D1::ColorF(0, 0, 0, 0.08f)); c.dc->FillRoundedRectangle(D2D1::RoundedRect(r, 6, 6), c.br); }
                else if (k > 0 && !(shown[k - 1].w == mode.w && shown[k - 1].h == mode.h)) {
                    c.br->SetColor(c.line); c.dc->FillRectangle(D2D1::RectF(r.left + 10, r.top - 0.5f, r.right - 10, r.top + 0.5f), c.br);
                }
                Text(c, std::to_wstring(shown[k].w) + L" × " + std::to_wstring(shown[k].h), D2D1::RectF(r.left + 10, r.top, r.right - 10, r.bottom), c.body, c.text);
            }
        };
        list.clickAt = [shown](D2D1_POINT_2F pt, D2D1_RECT_F rr) {
            int k = (int)((pt.y - rr.top - 4) / 34);
            if (k >= 0 && k < (int)shown.size()) { sys::SetResolution(shown[k]); Rebuild(); }
        };
        rg.rows.push_back(list);
    }
    rg.rows.push_back(Toggle(L"Mostrar todas as resoluções", [] { return g_allRes; }, [](bool on) { g_allRes = on; Rebuild(); }));
    p.groups.push_back(rg);

    float b = sys::Brightness();
    if (b >= 0) p.groups.push_back(G({ Slider(L"Brilho", 0, 1, [] { return std::max(0.f, sys::Brightness()); }, [](float v) { sys::SetBrightness(v); },
                                              std::wstring(1, (wchar_t)0xE706), std::wstring(1, (wchar_t)0xE706)) }));
    auto rates = sys::RefreshRates();
    if (rates.size() > 1) {
        std::vector<std::wstring> ol;
        int cr = sys::RefreshRate(), ci = 0;
        for (int k = 0; k < (int)rates.size(); k++) { ol.push_back(std::to_wstring(rates[k]) + Tr(L" Hertz")); if (rates[k] == cr) ci = k; }
        p.groups.push_back(G({ Popup(L"Taxa de atualização", ol, [ci] { return ci; }, [rates](int k) { sys::SetRefreshRate(rates[k]); }) }));
    }
    p.groups.push_back(G({ Link(L"Escala", [] { OpenUri(L"ms-settings:display"); }, 0, 0, [] { return Fmt(L"%d%%", (int)std::lround(sys::ScaleFactor() * 100)); }) }));
    p.groups.push_back(Plain(Buttons({ { L"Avançado…", [] { OpenUri(L"ms-settings:display-advanced"); } }, { L"Night Shift…", [] { OpenUri(L"ms-settings:nightlight"); } } })));
    return p;
}

// ================= Screen Saver
const wchar_t* SAVER_FILES[] = { L"", L"scrnsave.scr", L"Bubbles.scr", L"Ribbons.scr", L"Mystify.scr", L"PhotoScreensaver.scr", L"ssText3d.scr" };
const wchar_t* SAVER_NAMES[] = { L"Nenhum", L"Em Branco", L"Bolhas", L"Fitas", L"Mistificar", L"Fotos", L"Texto 3D" };

Page Protetor() {
    Page p;
    std::vector<std::wstring> names(std::begin(SAVER_NAMES), std::end(SAVER_NAMES));
    p.groups.push_back(G({
        Popup(L"Protetor de tela", names,
              [] {
                  wchar_t buf[MAX_PATH] = {}; DWORD cb = sizeof(buf);
                  RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\Desktop", L"SCRNSAVE.EXE", RRF_RT_REG_SZ, nullptr, buf, &cb);
                  std::wstring f = PathFindFileNameW(buf);
                  for (int i = 1; i < 7; i++) if (_wcsicmp(f.c_str(), SAVER_FILES[i]) == 0) return i;
                  return 0;
              },
              [](int i) {
                  wchar_t sysdir[MAX_PATH]; GetSystemDirectoryW(sysdir, MAX_PATH);
                  if (i == 0) { RegDeleteKeyValueW(HKEY_CURRENT_USER, L"Control Panel\\Desktop", L"SCRNSAVE.EXE"); SystemParametersInfoW(SPI_SETSCREENSAVEACTIVE, FALSE, nullptr, SPIF_UPDATEINIFILE | SPIF_SENDCHANGE); return; }
                  std::wstring path = std::wstring(sysdir) + L"\\" + SAVER_FILES[i];
                  RegSetKeyValueW(HKEY_CURRENT_USER, L"Control Panel\\Desktop", L"SCRNSAVE.EXE", REG_SZ, path.c_str(), (DWORD)((path.size() + 1) * 2));
                  SystemParametersInfoW(SPI_SETSCREENSAVEACTIVE, TRUE, nullptr, SPIF_UPDATEINIFILE | SPIF_SENDCHANGE);
              }),
        Popup(L"Iniciar o protetor de tela quando inativo", MinuteLabels(L"Após "),
              [] { UINT s = 0; SystemParametersInfoW(SPI_GETSCREENSAVETIMEOUT, 0, &s, 0); BOOL on = FALSE; SystemParametersInfoW(SPI_GETSCREENSAVEACTIVE, 0, &on, 0); return MinuteIndex(on ? (int)(s / 60) : 0); },
              [](int i) { if (MINUTES[i]) SystemParametersInfoW(SPI_SETSCREENSAVETIMEOUT, MINUTES[i] * 60, nullptr, SPIF_UPDATEINIFILE | SPIF_SENDCHANGE);
                          else SystemParametersInfoW(SPI_SETSCREENSAVEACTIVE, FALSE, nullptr, SPIF_UPDATEINIFILE | SPIF_SENDCHANGE); }),
    }));
    p.groups.push_back(Plain(Buttons({ { L"Pré-visualizar", [] {
        wchar_t buf[MAX_PATH] = {}; DWORD cb = sizeof(buf);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\Desktop", L"SCRNSAVE.EXE", RRF_RT_REG_SZ, nullptr, buf, &cb) == ERROR_SUCCESS)
            ShellExecuteW(nullptr, L"open", buf, L"/s", nullptr, SW_SHOWNORMAL);
    } } })));
    return p;
}

// ================= Spotlight
Page Spotlight() {
    Page p;
    // issue #50: the shortcut that opens Spotlight (in the Shell it reads shortcut_spotlight; Win+Space is the Mac's, Cmd+Space)
    Row atalho = Popup(L"Atalho do Spotlight", { L"Win+Espaço", L"Alt+Espaço", L"Ctrl+Espaço" },
                       [] { std::wstring v = Setting(L"atalho_spotlight", L"win"); return v == L"alt" ? 1 : v == L"ctrl" ? 2 : 0; },
                       [](int i) { SetSetting(L"atalho_spotlight", i == 1 ? L"alt" : i == 2 ? L"ctrl" : L"win"); });
    p.groups.push_back(G({ atalho }, L"Teclado", L"Com Alt+Espaço ou Ctrl+Espaço, o Win+Espaço volta a trocar o idioma do teclado no Windows."));
    p.groups.push_back(G({ Uri(L"Permissões de Pesquisa", L"ms-settings:search-permissions", 0xE721, C_GRAY),
                           Uri(L"Pesquisa no Windows (Indexação)", L"ms-settings:cortana-windowssearch", 0xE8B7, C_BLUE) },
                         L"Resultados da Pesquisa", L"O Spotlight usa o índice de pesquisa do Windows para achar arquivos."));
    return p;
}

// ================= Background Image
const wchar_t* FIT_NAMES[] = { L"Centralizar", L"Lado a Lado", L"Esticar", L"Ajustar à Tela", L"Preencher Tela", L"Estender" };

static bool g_allPhotos;  // Background Image: "Show All"

void AddPhoto() {
    IFileOpenDialog* d = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&d)))) return;
    COMDLG_FILTERSPEC spec[] = { { Tr(L"Imagens"), L"*.jpg;*.jpeg;*.png;*.bmp" } };
    d->SetFileTypes(1, spec);
    if (SUCCEEDED(d->Show(Window()))) {
        IShellItem* it = nullptr;
        if (SUCCEEDED(d->GetResult(&it))) {
            PWSTR path = nullptr;
            if (SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &path))) { sys::SetWallpaper(path); CoTaskMemFree(path); }
            it->Release();
        }
    }
    d->Release();
    Rebuild();
}

// Live wallpaper: you choose the video (the Media Foundation decides what plays: mp4, m4v, wmv, avi, mov…)
void EscolherVideo() {
    IFileOpenDialog* d = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&d)))) return;
    COMDLG_FILTERSPEC spec[] = {
        { Tr(L"Vídeos"), L"*.mp4;*.m4v;*.wmv;*.avi;*.mov;*.mkv" },
        { Tr(L"Todos os arquivos"), L"*.*" },
    };
    d->SetFileTypes(2, spec);
    if (SUCCEEDED(d->Show(Window()))) {
        IShellItem* it = nullptr;
        if (SUCCEEDED(d->GetResult(&it))) {
            PWSTR path = nullptr;
            if (SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                SetSetting(L"papel_animado_arquivo", path);
                SetSetting(L"papel_animado", L"1");         // Choosing the video now turns on the animated wallpaper
                SetSetting(L"papel_animado_pausado", L"0"); // and now play
                CoTaskMemFree(path);
            }
            it->Release();
        }
    }
    d->Release();
    Rebuild();
}

Page Fundo() {
    Page p;
    std::wstring cur = sys::Wallpaper();
    // as in macOS 26: the current image on the left; on the right, in a box, the name and setting (menu), and below
    // the buttons
    Row head; head.kind = Kind::Custom; head.height = 128;
    auto layout = [](D2D1_RECT_F rr, D2D1_RECT_F& t, D2D1_RECT_F& box, D2D1_RECT_F& b1, D2D1_RECT_F& b2) {
        t = D2D1::RectF(rr.left, rr.top + 6, rr.left + 190, rr.top + 6 + 112);
        box = D2D1::RectF(t.right + 16, rr.top + 6, rr.right, rr.top + 6 + 50);
        // buttons below the box, aligned to the right of it (without going over the image in a narrow window)
        float bw = std::min(146.f, (box.right - box.left - 10) / 2);
        b2 = D2D1::RectF(box.right - bw, box.bottom + 12, box.right, box.bottom + 38);
        b1 = D2D1::RectF(b2.left - 10 - bw, box.bottom + 12, b2.left - 10, box.bottom + 38);
    };
    head.draw = [cur, layout](Ctx& c, D2D1_RECT_F rr) {
        D2D1_RECT_F t, box, b1, b2; layout(rr, t, box, b1, b2);
        c.br->SetColor(c.dark ? D2D1::ColorF(1, 1, 1, 0.08f) : D2D1::ColorF(0, 0, 0, 0.06f));
        c.dc->FillRoundedRectangle(D2D1::RoundedRect(t, 8, 8), c.br);
        if (ID2D1Bitmap* b = BitmapFromFile(cur, 400)) {
            auto s2 = b->GetSize();
            float k = std::max((t.right - t.left) / s2.width, (t.bottom - t.top) / s2.height);
            float w = s2.width * k, h = s2.height * k, cx = (t.left + t.right) / 2, cy = (t.top + t.bottom) / 2;
            ID2D1Factory* f = nullptr; c.dc->GetFactory(&f);
            ID2D1RoundedRectangleGeometry* rg = nullptr; f->CreateRoundedRectangleGeometry(D2D1::RoundedRect(t, 8, 8), &rg);
            c.dc->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), rg), nullptr);
            c.dc->DrawBitmap(b, D2D1::RectF(cx - w / 2, cy - h / 2, cx + w / 2, cy + h / 2), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
            c.dc->PopLayer();
            rg->Release(); f->Release();
        }
        c.br->SetColor(c.group);
        c.dc->FillRoundedRectangle(D2D1::RoundedRect(box, 12, 12), c.br);
        std::wstring n = PathFindFileNameW(cur.c_str());
        size_t dot = n.rfind(L'.'); if (dot != std::wstring::npos) n = n.substr(0, dot);
        std::wstring fit = FIT_NAMES[std::clamp(sys::WallpaperFit(), 0, 5)];
        float fw = 0;
        IDWriteTextLayout* tl = nullptr;
        if (SUCCEEDED(gfx::dw->CreateTextLayout(fit.c_str(), (UINT32)fit.size(), c.body, 400, 30, &tl))) { DWRITE_TEXT_METRICS m{}; tl->GetMetrics(&m); fw = m.width; tl->Release(); }
        Text(c, n.empty() ? L"Imagem de fundo" : n, D2D1::RectF(box.left + 12, box.top, box.right - fw - 50, box.bottom), c.body, c.text);
        Text(c, fit, D2D1::RectF(box.right - 38 - fw, box.top, box.right - 30, box.bottom), c.body, c.text);
        PopupBadge(c, box.right - 18, (box.top + box.bottom) / 2);
        ButtonFace(c, b1, L"Protetor de Tela…");
        ButtonFace(c, b2, L"Adicionar Foto…");
    };
    head.clickAt = [layout](D2D1_POINT_2F pt, D2D1_RECT_F rr) {
        D2D1_RECT_F t, box, b1, b2; layout(rr, t, box, b1, b2);
        auto in = [&](D2D1_RECT_F r) { return pt.x >= r.left && pt.x < r.right && pt.y >= r.top && pt.y < r.bottom; };
        if (in(box)) {
            int k = Menu(D2D1::RectF(box.right - 160, box.top, box.right, box.bottom), std::vector<std::wstring>(std::begin(FIT_NAMES), std::end(FIT_NAMES)), sys::WallpaperFit());
            if (k >= 0) { sys::SetWallpaperFit(k); Rebuild(); }
        } else if (in(b1)) Push(L"Protetor de Tela", Protetor);
        else if (in(b2)) AddPhoto();
    };
    p.groups.push_back(Plain(head));
    // Animated wallpaper: a video behind the desktop icons (no sound; pauses alone with the screen off, the
    // computer suspended, session locked, or an app in full screen)
    {
        std::wstring arq = Setting(L"papel_animado_arquivo", L"");
        std::wstring nomeArq = arq.empty() ? Tr(L"No video selected") : PathFindFileNameW(arq.c_str());
        // the file may have been moved or deleted: the Shell returns to the static wallpaper and the reason appears here
        if (!arq.empty() && GetFileAttributesW(arq.c_str()) == INVALID_FILE_ATTRIBUTES)
            nomeArq = std::wstring(Tr(L"File not found")) + L": " + nomeArq;
        p.groups.push_back(G({
            Flag(L"Live Wallpaper", L"papel_animado", L"0"),
            Button(L"Video", L"Choose…", EscolherVideo, nomeArq),
            Toggle(L"Play", [] { return Setting(L"papel_animado_pausado", L"0") == L"0"; },
                   [](bool on) { SetSetting(L"papel_animado_pausado", on ? L"0" : L"1"); }),
            Flag(L"Loop", L"papel_animado_loop", L"1"),
            Note(L"The video plays without sound and pauses automatically when the display turns off, the computer suspends, the session is locked, or an app goes full-screen."),
        }));
    }
    {
        std::vector<Row> rows;
        for (int i = 0; i < 8; ++i) {
            std::wstring item = Setting((L"papel_hist_" + std::to_wstring(i)).c_str(), L"");
            if (item.size() < 3 || item[1] != L'|') continue;
            bool video = towlower(item[0]) == L'v';
            std::wstring path = item.substr(2);
            if (path.empty()) continue;
            std::wstring label = PathFindFileNameW(path.c_str());
            bool exists = GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
            if (!exists)
                label = std::wstring(Tr(L"File not found")) + L": " + label;
            Row restore = Button(label, Tr(L"Usar"), [video, path] {
                if (video) {
                    SetSetting(L"papel_animado_arquivo", path);
                    SetSetting(L"papel_animado", L"1");
                    SetSetting(L"papel_animado_pausado", L"0");
                } else if (!sys::SetWallpaper(path)) {
                    MessageBoxW(Window(), L"WacOS could not apply the selected wallpaper.", L"WacOS", MB_OK | MB_ICONERROR);
                }
            }, video ? L"Video" : L"Image");
            restore.enabled = exists;
            rows.push_back(std::move(restore));
        }
        if (!rows.empty()) p.groups.push_back(G(std::move(rows), L"Histórico de Papéis de Parede"));
    }
    // sections like in macOS 26 Settings: Dynamic Wallpapers (one per system version, from newest
    // to the oldest; "Show All" opens them all), Your Photos (with "Add Photo…" first), the Aerials by
    // category (Landscape, Cities, Underwater, Earth) and Mac. The system ones are in
    // Pictures\Wallpapers macOS\<version> and the Aerials in Pictures\Wallpapers macOS\Aerials\<category>.
    struct Item { std::wstring path, label; };
    struct Sec { std::wstring title; std::vector<Item> items; };
    static std::vector<Sec> secs;
    static DWORD at = 0;
    if (secs.empty() || GetTickCount() - at > 30000) {
        secs.clear();
        at = GetTickCount();
        // in the profile's Pictures folder (outside OneDrive: that's ~2 GB that doesn't need to go to the cloud); if not
        // exists, in the Windows Pictures folder
        std::wstring macDir;
        wchar_t prof[MAX_PATH];
        if (GetEnvironmentVariableW(L"USERPROFILE", prof, MAX_PATH)) {
            std::wstring d = std::wstring(prof) + L"\\Pictures\\Wallpapers macOS";
            if (GetFileAttributesW(d.c_str()) != INVALID_FILE_ATTRIBUTES) macDir = d;
        }
        PWSTR pics = nullptr;
        if (macDir.empty() && SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Pictures, 0, nullptr, &pics))) { macDir = std::wstring(pics) + L"\\Wallpapers macOS"; CoTaskMemFree(pics); }
        auto list = [](const std::wstring& dir) {
            std::vector<std::wstring> files;
            WIN32_FIND_DATAW fd;
            HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
            if (h != INVALID_HANDLE_VALUE) {
                do {
                    if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
                    std::wstring ext = PathFindExtensionW(fd.cFileName);
                    for (auto& ch : ext) ch = towlower(ch);
                    if (ext == L".jpg" || ext == L".jpeg" || ext == L".png") files.push_back(dir + L"\\" + fd.cFileName);
                } while (FindNextFileW(h, &fd));
                FindClose(h);
            }
            std::sort(files.begin(), files.end());
            return files;
        };
        auto stem = [](const std::wstring& f) {
            std::wstring n = PathFindFileNameW(f.c_str());
            size_t dot = n.rfind(L'.');
            return dot == std::wstring::npos ? n : n.substr(0, dot);
        };
        // dynamic: the first of each version comes first (the closed row shows Tahoe, Sequoia, Sonoma…)
        static const wchar_t* VERS[] = { L"Tahoe", L"macOS 27", L"Sequoia", L"Sonoma", L"Ventura", L"Monterey", L"Big Sur", L"Catalina", L"Mojave",
                                         L"High Sierra", L"Sierra", L"El Capitan", L"Yosemite", L"Mavericks", L"Mountain Lion", L"Lion",
                                         L"Snow Leopard", L"Leopard", L"Tiger", L"Panther", L"Jaguar", L"Cheetah" };
        Sec dyn{ L"Papéis de Parede Dinâmicos", {} };
        std::vector<Item> rest;
        for (auto* v : VERS) {
            auto files = list(macDir + L"\\" + v);
            for (size_t k = 0; k < files.size(); k++) (k == 0 ? dyn.items : rest).push_back({ files[k], v });
        }
        dyn.items.insert(dyn.items.end(), rest.begin(), rest.end());
        if (!dyn.items.empty()) secs.push_back(dyn);
        // your photos: the other wallpaper folders (without the macOS ones); "Add Photo…" is the first frame
        Sec mine{ L"Suas Fotos", { { L"*adicionar*", L"Adicionar Foto…" } } };
        for (auto& f : sys::WallpaperChoices())
            if (macDir.empty() || _wcsnicmp(f.c_str(), macDir.c_str(), macDir.size())) mine.items.push_back({ f, stem(f) });
        secs.push_back(mine);
        for (auto* c : { L"Paisagem", L"Cidades", L"Debaixo d'Água", L"Terra" }) {
            Sec a{ c, {} };
            for (auto& f : list(macDir + L"\\Aerials\\" + c)) a.items.push_back({ f, stem(f) });
            if (!a.items.empty()) secs.push_back(a);
        }
        Sec mac{ L"Mac", {} };
        for (auto& f : list(macDir + L"\\Mac")) {  // website file name without resolution and number
            std::wstring n = stem(f), nice;
            std::vector<std::wstring> parts; std::wstring cur2;
            for (wchar_t ch : n) { if (ch == L'-' || ch == L'_') { if (!cur2.empty()) parts.push_back(cur2); cur2.clear(); } else cur2 += ch; }
            if (!cur2.empty()) parts.push_back(cur2);
            while (!parts.empty() && iswdigit(parts.back()[0])) parts.pop_back();
            for (size_t k = 0; k < parts.size() && k < 3; k++) {
                std::wstring w2 = parts[k];
                if (w2 == L"macos") w2 = L"macOS"; else if (w2 == L"imac") w2 = L"iMac"; else if (w2 == L"macbook") w2 = L"MacBook"; else if (!w2.empty()) w2[0] = towupper(w2[0]);
                nice += (nice.empty() ? L"" : L" ") + w2;
            }
            mac.items.push_back({ f, nice });
        }
        if (!mac.items.empty()) secs.push_back(mac);
    }
    static std::set<std::wstring> openSecs;  // open sections ("Show All")
    const float TW = 104, TH = 64, LABEL = 20, GAP = 12, HEAD = 30;
    for (size_t si = 0; si < secs.size(); si++) {
        std::wstring title = secs[si].title;
        const std::vector<Item>* items = &secs[si].items;
        int perRow = 4;
        bool open = openSecs.count(title) > 0;
        size_t count = open ? items->size() : std::min<size_t>(items->size(), perRow);
        Row grid; grid.kind = Kind::Custom;
        grid.height = HEAD + ((float)((count + perRow - 1) / perRow)) * (TH + LABEL + GAP) + 10;
        grid.draw = [cur, TW, TH, LABEL, GAP, HEAD, count, title, items, open](Ctx& c, D2D1_RECT_F rr) {
            Text(c, title, D2D1::RectF(rr.left + 2, rr.top, rr.right - 160, rr.top + 24), c.bold, c.text);
            if (items->size() > 4) {
                c.body->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
                Text(c, open ? std::wstring(L"Mostrar Menos") : Fmt(L"Mostrar Todas (%d)", (int)items->size()), D2D1::RectF(rr.right - 200, rr.top, rr.right, rr.top + 24), c.body, c.text2);
                c.body->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            }
            rr.top += HEAD;
            int perRow = std::max(1, (int)((rr.right - rr.left + GAP) / (TW + GAP)));
            float tw = (rr.right - rr.left - (perRow - 1) * GAP) / perRow, th = tw * TH / TW;
            for (size_t i = 0; i < count; i++) {
                float x = rr.left + (i % perRow) * (tw + GAP), y = rr.top + (i / perRow) * (th + LABEL + GAP);
                D2D1_RECT_F t = D2D1::RectF(x, y, x + tw, y + th);
                c.br->SetColor(c.dark ? D2D1::ColorF(1, 1, 1, 0.06f) : D2D1::ColorF(0, 0, 0, 0.05f));
                c.dc->FillRoundedRectangle(D2D1::RoundedRect(t, 6, 6), c.br);
                const Item& it = (*items)[i];
                if (it.path == L"*adicionar*") {  // "Add Photo…" frame: photo with a + in the middle
                    float cx = (t.left + t.right) / 2, cy = (t.top + t.bottom) / 2;
                    c.br->SetColor(c.text2);
                    c.dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 13, cy - 10, cx + 11, cy + 8), 3, 3), c.br, 1.5f);
                    c.dc->FillEllipse(D2D1::Ellipse({ cx + 11, cy + 8 }, 7, 7), c.br);
                    c.br->SetColor(c.dark ? D2D1::ColorF(0.2f, 0.2f, 0.21f, 1) : D2D1::ColorF(1, 1, 1, 1));
                    c.dc->FillRectangle(D2D1::RectF(cx + 10.2f, cy + 4.5f, cx + 11.8f, cy + 11.5f), c.br);
                    c.dc->FillRectangle(D2D1::RectF(cx + 7.5f, cy + 7.2f, cx + 14.5f, cy + 8.8f), c.br);
                    Text(c, it.label, D2D1::RectF(t.left, t.bottom + 3, t.right, t.bottom + LABEL), c.noteCenter, c.text);
                    continue;
                }
                if (ID2D1Bitmap* b = BitmapFromFile(it.path, 256)) {
                    auto s2 = b->GetSize();
                    float k = std::max(tw / s2.width, th / s2.height);
                    float w = s2.width * k, h = s2.height * k, cx = (t.left + t.right) / 2, cy = (t.top + t.bottom) / 2;
                    ID2D1Factory* fac = nullptr; c.dc->GetFactory(&fac);
                    ID2D1RoundedRectangleGeometry* rg = nullptr; fac->CreateRoundedRectangleGeometry(D2D1::RoundedRect(t, 6, 6), &rg);
                    c.dc->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), rg), nullptr);
                    c.dc->DrawBitmap(b, D2D1::RectF(cx - w / 2, cy - h / 2, cx + w / 2, cy + h / 2), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
                    c.dc->PopLayer();
                    rg->Release(); fac->Release();
                }
                if (_wcsicmp(it.path.c_str(), cur.c_str()) == 0) {
                    c.br->SetColor(c.accent);
                    c.dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(t.left - 2.5f, t.top - 2.5f, t.right + 2.5f, t.bottom + 2.5f), 8, 8), c.br, 2.5f);
                }
                Text(c, it.label, D2D1::RectF(t.left, t.bottom + 3, t.right, t.bottom + LABEL), c.noteCenter, c.text);
            }
        };
        grid.clickAt = [TW, TH, LABEL, GAP, HEAD, count, title, items](D2D1_POINT_2F pt, D2D1_RECT_F rr) {
            if (pt.y < rr.top + HEAD) {
                if (pt.x > rr.right - 200 && items->size() > 4) { if (openSecs.count(title)) openSecs.erase(title); else openSecs.insert(title); Rebuild(); }
                return;
            }
            rr.top += HEAD;
            int perRow = std::max(1, (int)((rr.right - rr.left + GAP) / (TW + GAP)));
            float tw = (rr.right - rr.left - (perRow - 1) * GAP) / perRow, th = tw * TH / TW;
            int col = (int)((pt.x - rr.left) / (tw + GAP)), row = (int)((pt.y - rr.top) / (th + LABEL + GAP));
            size_t i = (size_t)row * perRow + col;
            if (col < 0 || col >= perRow || i >= count) return;
            if ((*items)[i].path == L"*adicionar*") { AddPhoto(); return; }
            sys::SetWallpaper((*items)[i].path);
            Rebuild();
        };
        Group g; g.box = false; g.rows.push_back(grid);
        p.groups.push_back(g);
    }
    return p;
}

// ================= Notifications
Page Notificacoes() {
    Page p;
    const wchar_t* key = L"Software\\Microsoft\\Windows\\CurrentVersion\\PushNotifications";
    p.groups.push_back(G({ Toggle(L"Permitir notificações",
                                  [key] { DWORD v = 1, cb = sizeof(v); RegGetValueW(HKEY_CURRENT_USER, key, L"ToastEnabled", RRF_RT_REG_DWORD, nullptr, &v, &cb); return v != 0; },
                                  [key](bool on) { DWORD v = on; RegSetKeyValueW(HKEY_CURRENT_USER, key, L"ToastEnabled", REG_DWORD, &v, sizeof(v)); },
                                  L"Desligado, os aplicativos não mostram avisos (pode ser preciso reiniciar a sessão).") }));
    p.groups.push_back(G({ Uri(L"Notificações por Aplicativo", L"ms-settings:notifications", 0xEA8F, C_RED) }, L"Notificações dos Aplicativos"));
    // banners and WacOS Notification Center (notificacoes.cpp)
    Row dur = Slider(L"Tempo do banner na tela", 2, 30, [] { return NumSetting(L"notif_duracao", 5); }, SetNum(L"notif_duracao"), L"2 s", L"30 s");
    dur.hasDef = true; dur.def = 5;
    p.groups.push_back(G({ Flag(L"Banners do Mac", L"banners_mac", L"1", L"Os avisos dos aplicativos aparecem no canto de cima, no visual do Mac."), dur,
                           Flag(L"Calendário na Central de Notificações", L"central_calendario", L"1"),
                           Flag(L"Relógio na Central de Notificações", L"central_relogio", L"1") }, L"Central de Notificações"));
    return p;
}

// ================= Which
int g_soundTab = 0;
Page Som() {
    Page p;
    p.groups.push_back(G({ Link(L"Sons de alerta", [] { ShellExecuteW(nullptr, L"open", L"control.exe", L"mmsys.cpl,,2", nullptr, SW_SHOWNORMAL); }) }, L"Efeitos Sonoros"));
    Row tabs; tabs.kind = Kind::Custom; tabs.height = 44;
    tabs.draw = [](Ctx& c, D2D1_RECT_F rr) {
        float w = 160, cx = (rr.left + rr.right) / 2;
        D2D1_RECT_F seg = D2D1::RectF(cx - w / 2, rr.top + 10, cx + w / 2, rr.top + 34);
        c.br->SetColor(c.dark ? D2D1::ColorF(1, 1, 1, 0.08f) : D2D1::ColorF(0, 0, 0, 0.06f));
        c.dc->FillRoundedRectangle(D2D1::RoundedRect(seg, 6, 6), c.br);
        D2D1_RECT_F on = g_soundTab == 0 ? D2D1::RectF(seg.left + 2, seg.top + 2, cx - 1, seg.bottom - 2) : D2D1::RectF(cx + 1, seg.top + 2, seg.right - 2, seg.bottom - 2);
        c.br->SetColor(c.dark ? D2D1::ColorF(1, 1, 1, 0.22f) : D2D1::ColorF(1, 1, 1, 1));
        c.dc->FillRoundedRectangle(D2D1::RoundedRect(on, 5, 5), c.br);
        Text(c, L"Saída", D2D1::RectF(seg.left, seg.top, cx, seg.bottom), c.center, c.text);
        Text(c, L"Entrada", D2D1::RectF(cx, seg.top, seg.right, seg.bottom), c.center, c.text);
    };
    tabs.clickAt = [](D2D1_POINT_2F pt, D2D1_RECT_F rr) { g_soundTab = pt.x < (rr.left + rr.right) / 2 ? 0 : 1; Rebuild(); };
    Group io = G({ tabs }, L"Saída e Entrada");
    bool out = g_soundTab == 0;
    for (auto& d : sys::AudioDevices(out)) {
        Row r; r.kind = Kind::Custom; r.height = 34;
        std::wstring id = d.id, name = d.name; bool def = d.isDefault;
        r.draw = [name, def](Ctx& c, D2D1_RECT_F rr) {
            D2D1_RECT_F b = D2D1::RectF(rr.left + 6, rr.top + 2, rr.right - 6, rr.bottom - 2);
            if (def) { c.br->SetColor(c.accent); c.dc->FillRoundedRectangle(D2D1::RoundedRect(b, 5, 5), c.br); }
            Text(c, name, D2D1::RectF(b.left + 10, b.top, b.right - 10, b.bottom), c.body, def ? D2D1::ColorF(1, 1, 1, 1) : c.text);
        };
        r.clickAt = [id](D2D1_POINT_2F, D2D1_RECT_F) { sys::SetDefaultAudio(id); Rebuild(); };
        io.rows.push_back(r);
    }
    if (out) {
        Row vol = Slider(L"Volume de saída", 0, 1, [] { return sys::Volume(); }, [](float v) { sys::SetVolume(v); }, std::wstring(1, (wchar_t)0xE993), std::wstring(1, (wchar_t)0xE995));
        Row mute = Toggle(L"Mudo", [] { return sys::Muted(); }, [](bool m) { sys::SetMuted(m); });
        io.rows.push_back(vol);
        io.rows.push_back(mute);
    } else if (sys::InputVolume() >= 0) {
        io.rows.push_back(Slider(L"Volume de entrada", 0, 1, [] { return std::max(0.f, sys::InputVolume()); }, [](float v) { sys::SetInputVolume(v); },
                                 std::wstring(1, (wchar_t)0xE720), std::wstring(1, (wchar_t)0xE720)));
    }
    p.groups.push_back(io);
    p.groups.push_back(Plain(Buttons({ { L"Mais Ajustes de Som…", [] { OpenUri(L"ms-settings:sound"); } } })));
    return p;
}

// ================= Focus, Usage Time
Page Foco() {
    Page p;
    p.groups.push_back(Plain(Hero(0xE708, C_INDIGO, L"Foco", L"O Foco silencia notificações enquanto você trabalha. No Windows ele se chama Não Incomodar e Sessões de Foco.")));
    p.groups.push_back(G({ Uri(L"Não Incomodar", L"ms-settings:notifications", 0xE708, C_INDIGO), Uri(L"Sessões de Foco", L"ms-clock:", 0xE916, C_INDIGO) }));
    return p;
}
Page TempoUso() {
    Page p;
    p.groups.push_back(Plain(Hero(0xE916, C_INDIGO, L"Tempo de Uso", L"O tempo de uso e os limites ficam no Microsoft Family Safety.")));
    p.groups.push_back(G({ Uri(L"Família e Limites", L"ms-settings:family-group", 0xE716, C_INDIGO), Uri(L"Histórico de Atividades", L"ms-settings:privacy-activityhistory", 0xE81C, C_GRAY) }));
    return p;
}

// ================= Lock Screen
Page TelaBloqueada() {
    Page p;
    // the WacOS lock screen background image came out with it (11/21/2026); Here's what's on Windows
    p.groups.push_back(G({
        Popup(L"Desligar a tela quando inativo", MinuteLabels(L"Após "), [] { return MinuteIndex(sys::DisplayOffMinutes()); }, [](int i) { sys::SetDisplayOffMinutes(MINUTES[i]); }),
        Toggle(L"Exigir senha ao sair do protetor de tela",
               [] { wchar_t v[8] = L"0"; DWORD cb = sizeof(v); RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\Desktop", L"ScreenSaverIsSecure", RRF_RT_REG_SZ, nullptr, v, &cb); return v[0] == L'1'; },
               [](bool on) { const wchar_t* v = on ? L"1" : L"0"; RegSetKeyValueW(HKEY_CURRENT_USER, L"Control Panel\\Desktop", L"ScreenSaverIsSecure", REG_SZ, v, 4); }),
    }));
    return p;
}

// ================= Privacy and Security
Page Privacidade() {
    Page p;
    p.groups.push_back(G({ Uri(L"Serviços de Localização", L"ms-settings:privacy-location", 0xE707, C_BLUE),
                           Uri(L"Câmera", L"ms-settings:privacy-webcam", 0xE722, C_GRAY),
                           Uri(L"Microfone", L"ms-settings:privacy-microphone", 0xE720, C_ORANGE),
                           Uri(L"Contatos", L"ms-settings:privacy-contacts", 0xE77B, C_GRAY),
                           Uri(L"Calendários", L"ms-settings:privacy-calendar", 0xE787, C_RED),
                           Uri(L"Fotos", L"ms-settings:privacy-pictures", 0xE8B9, C_PINK),
                           Uri(L"Arquivos e Pastas", L"ms-settings:privacy-documents", 0xE8B7, C_BLUE),
                           Uri(L"Acesso Total ao Disco", L"ms-settings:privacy-broadfilesystemaccess", 0xEDA2, C_GRAY) }, L"Privacidade"));
    p.groups.push_back(G({ Uri(L"Análise e Melhorias", L"ms-settings:privacy-feedback", 0xE9D9, C_BLUE),
                           Uri(L"Publicidade", L"ms-settings:privacy-general", 0xE789, C_BLUE) }));
    p.groups.push_back(G({ Uri(L"Segurança do Windows", L"windowsdefender:", 0xE83D, C_BLUE),
                           Uri(L"Encontrar Meu Dispositivo", L"ms-settings:findmydevice", 0xE707, C_GREEN) }, L"Segurança"));
    return p;
}

// ================= Touch ID and Password → Windows Hello
Page Senha() {
    Page p;
    p.groups.push_back(Plain(Hero(0xE928, C_PINK, L"Windows Hello e Senha", L"Digital, rosto, PIN e a senha de início de sessão.")));
    p.groups.push_back(G({ Uri(L"Opções de Início de Sessão", L"ms-settings:signinoptions", 0xE928, C_PINK),
                           Uri(L"Configurar Digital", L"ms-settings:signinoptions-launchfingerprintenrollment", 0xE928, C_PINK),
                           Uri(L"Configurar Rosto", L"ms-settings:signinoptions-launchfaceenrollment", 0xE77B, C_GRAY) }));
    return p;
}

// ================= Users and Groups
Page Usuarios() {
    Page p;
    const sys::Info& inf = sys::About();
    Group g = G({});
    for (auto& u : sys::LocalUsers()) {
        Row r = Value(u, _wcsicmp(u.c_str(), inf.user.c_str()) == 0 ? L"Você" : L"");
        r.icon = 0xE77B; r.iconColor = C_GRAY;
        g.rows.push_back(r);
    }
    if (g.rows.empty()) g.rows.push_back(Value(inf.fullName, L"Você"));
    p.groups.push_back(g);
    p.groups.push_back(Plain(Buttons({ { L"Adicionar Usuário…", [] { OpenUri(L"ms-settings:otherusers"); } } })));
    return p;
}

Page ContasInternet() {
    Page p;
    p.groups.push_back(G({ Uri(L"E-mail e Contas", L"ms-settings:emailandaccounts", L'@', C_BLUE), Uri(L"Contas de Trabalho ou Escola", L"ms-settings:workplace", 0xE821, C_GRAY) }));
    return p;
}
Page Jogos() {
    Page p;
    p.groups.push_back(G({ Uri(L"Barra de Jogo", L"ms-settings:gaming-gamebar", 0xE7FC, C_GREEN), Uri(L"Capturas", L"ms-settings:gaming-gamedvr", 0xE714, C_GRAY),
                           Uri(L"Modo de Jogo", L"ms-settings:gaming-gamemode", 0xE945, C_GREEN) }));
    return p;
}
Page Nuvem() {
    Page p;
    p.groups.push_back(Plain(Hero(0xE753, C_CYAN, L"OneDrive", L"No Windows, a nuvem dos seus arquivos e fotos é o OneDrive.")));
    p.groups.push_back(G({ Uri(L"Backup do Windows", L"ms-settings:backup", 0xE753, C_CYAN) }));
    return p;
}

// ================= Keyboard, Mouse, Trackpad, Printers
// Screenshot: where the screenshots go (issue #8, 11/21/2026: "I didn't find the option in the configuration"). The app
// capture stores the options in %APPDATA%\Shell\captura.txt (destination=0 Desktop, 1 Documents, 2 Clipboard,
// 3 Images › Screenshots (the default), 4 Other Location with other=<folder>); here it reads and writes only these two lines.
static std::wstring CapturaTxt() {
    PWSTR p = nullptr; std::wstring d;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &p))) { d = std::wstring(p) + L"\\Shell\\captura.txt"; CoTaskMemFree(p); }
    return d;
}
static std::vector<std::wstring> CapturaLinhas() {
    std::vector<std::wstring> v;
    FILE* f = nullptr;
    if (_wfopen_s(&f, CapturaTxt().c_str(), L"r, ccs=UTF-8") || !f) return v;
    wchar_t line[1024];
    while (fgetws(line, 1024, f)) {
        std::wstring l = line;
        while (!l.empty() && (l.back() == L'\n' || l.back() == L'\r')) l.pop_back();
        if (!l.empty() && l[0] == 0xFEFF) l.erase(0, 1);
        if (!l.empty()) v.push_back(l);
    }
    fclose(f);
    return v;
}
static std::wstring CapturaValor(const wchar_t* key, const wchar_t* def) {
    std::wstring k = std::wstring(key) + L"=";
    for (auto& l : CapturaLinhas()) if (l.rfind(k, 0) == 0) return l.substr(k.size());
    return def;
}
static void CapturaGravar(int dest, const std::wstring* outro) {
    auto v = CapturaLinhas();
    v.erase(std::remove_if(v.begin(), v.end(), [&](const std::wstring& l) { return l.rfind(L"destino=", 0) == 0 || (outro && l.rfind(L"outro=", 0) == 0); }), v.end());
    v.push_back(L"destino=" + std::to_wstring(dest));
    if (outro) v.push_back(L"outro=" + *outro);
    std::wstring path = CapturaTxt();
    SHCreateDirectoryExW(nullptr, path.substr(0, path.find_last_of(L'\\')).c_str(), nullptr);
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"w, ccs=UTF-8") || !f) return;
    for (auto& l : v) fwprintf(f, L"%ls\n", l.c_str());
    fclose(f);
}
static bool EscolherPastaCaptura(std::wstring& out) {
    IFileOpenDialog* d = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) return false;
    DWORD o = 0; d->GetOptions(&o); d->SetOptions(o | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    d->SetTitle(Tr(L"Salvar Capturas de Tela em"));
    bool ok = false;
    if (SUCCEEDED(d->Show(Window()))) {
        IShellItem* it = nullptr;
        if (SUCCEEDED(d->GetResult(&it))) {
            PWSTR p = nullptr;
            if (SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p))) { out = p; CoTaskMemFree(p); ok = true; }
            it->Release();
        }
    }
    d->Release();
    return ok;
}

Page Teclado() {
    Page p;
    {
        // menu order: Desktop, Documents, Pictures › Screenshots, Clipboard, Other Location
        static const int kDest[5] = { 0, 1, 3, 2, 4 };
        std::wstring outro = CapturaValor(L"outro", L"");
        std::wstring outroNome = outro.empty() ? std::wstring(Tr(L"Outro Local…")) : std::wstring(PathFindFileNameW(outro.c_str()));
        p.groups.push_back(G({ Popup(L"Salvar em", { L"Mesa", L"Documentos", L"Imagens › Capturas de Tela", L"Área de Transferência", outroNome },
                                     [] {
                                         int d = _wtoi(CapturaValor(L"destino", L"3").c_str());
                                         for (int i = 0; i < 5; i++) if (kDest[i] == d) return i;
                                         return 2;
                                     },
                                     [](int i) {
                                         int d = kDest[std::clamp(i, 0, 4)];
                                         if (d == 4) {
                                             std::wstring pasta;
                                             if (!EscolherPastaCaptura(pasta)) { Rebuild(); return; }
                                             CapturaGravar(4, &pasta);
                                         } else CapturaGravar(d, nullptr);
                                         Rebuild();
                                     }),
                               Note(L"Win+Shift+3 tela inteira, Win+Shift+4 região, Win+Shift+5 a barra de Captura de Tela (com as mesmas opções em Opções). Segure Ctrl para copiar em vez de salvar.") },
                             L"Capturas de Tela"));
    }
    p.groups.push_back(G({
        Slider(L"Repetição de tecla", 0, 31, [] { return (float)sys::KeyRepeat(); }, [](float v) { sys::SetKeyRepeat((int)std::lround(v)); }, L"Lenta", L"Rápida"),
        Slider(L"Atraso até repetir", 0, 3, [] { return (float)(3 - sys::KeyDelay()); }, [](float v) { sys::SetKeyDelay(3 - (int)std::lround(v)); }, L"Longo", L"Curto"),
    }));
    p.groups.push_back(G({ Uri(L"Fontes de Entrada", L"ms-settings:keyboard", 0xE765, C_GRAY), Uri(L"Ditado", L"ms-settings:speech", 0xE720, C_GRAY),
                           Uri(L"Digitação", L"ms-settings:typing", 0xE765, C_GRAY) }, L"Entrada de Texto"));
    p.groups.push_back(G({ Toggle(L"Atalhos do Mac para apps", [] { return Setting(L"atalhos_mac", L"1") == L"1"; },
                                  [](bool on) { SetSetting(L"atalhos_mac", on ? L"1" : L"0"); }),
                           Toggle(L"Alt+Tab: seletor de apps do Mac", [] { return Setting(L"seletor_mac", L"1") != L"0"; },
                                  [](bool on) { SetSetting(L"seletor_mac", on ? L"1" : L"0"); }),
                           Popup(L"Win+H", { L"Ocultar o app", L"Digitação por voz do Windows" },
                                 [] { return Setting(L"atalho_win_h", L"ocultar") == L"voz" ? 1 : 0; },
                                 [](int i) { SetSetting(L"atalho_win_h", i == 1 ? L"voz" : L"ocultar"); }),
                           Note(L"Win+Q encerra o app, Win+H oculta o app e Win+W fecha a janela, como Command no Mac. Desligado, esses atalhos voltam ao Windows.") },
                         L"Atalhos"));
    p.groups.push_back(G({
        Toggle(L"Trocar Alt e Ctrl esquerdos", [] { return Setting(L"trocar_alt_ctrl_esquerdos", L"0") == L"1"; },
               [](bool on) { SetSetting(L"trocar_alt_ctrl_esquerdos", on ? L"1" : L"0"); }),
        Toggle(L"Atalhos de Espaço do Mac", [] { return Setting(L"atalhos_espaco_mac", L"0") == L"1"; },
               [](bool on) { SetSetting(L"atalhos_espaco_mac", on ? L"1" : L"0"); }),
        Note(L"Alt esquerdo + Espaço abre o Spotlight. Ctrl esquerdo + Espaço alterna o idioma de entrada."),
        Toggle(L"Evitar conflitos com outros mapeadores", [] { return Setting(L"parar_mapeamentos_externos", L"0") == L"1"; },
               [](bool on) { SetSetting(L"parar_mapeamentos_externos", on ? L"1" : L"0"); }),
        Note(L"Encerra o Keyboard Manager do PowerToys enquanto o mapeamento do WacOS está ativo. Para reativá-lo, desligue esta opção e reative o módulo no PowerToys. Saia dos scripts do AutoHotkey antes de usar o mapeamento do WacOS.") },
        L"Mapeamento do Teclado"));
    return p;
}
Page Mouse() {
    Page p;
    p.groups.push_back(G({
        Slider(L"Velocidade de rastreamento", 1, 20, [] { return (float)sys::MouseSpeed(); }, [](float v) { sys::SetMouseSpeed((int)std::lround(v)); }, L"Lenta", L"Rápida"),
        Slider(L"Velocidade do clique duplo", 200, 900, [] { return (float)(1100 - sys::DoubleClickMs()); }, [](float v) { sys::SetDoubleClickMs(1100 - (int)std::lround(v)); }, L"Lenta", L"Rápida"),
        Slider(L"Velocidade de rolagem", 1, 20, [] { return (float)sys::WheelLines(); }, [](float v) { sys::SetWheelLines((int)std::lround(v)); }, L"Lenta", L"Rápida"),
        Popup(L"Clique secundário", { L"Clicar no Lado Direito", L"Clicar no Lado Esquerdo" }, [] { return sys::ButtonsSwapped() ? 1 : 0; }, [](int i) { sys::SetButtonsSwapped(i == 1); }),
    }));
    p.groups.push_back(Plain(Buttons({ { L"Avançado…", [] { OpenUri(L"ms-settings:mousetouchpad"); } } })));
    return p;
}
Page Trackpad() {
    Page p;
    p.groups.push_back(G({ Uri(L"Toque e Gestos", L"ms-settings:devices-touchpad", 0xEFA5, C_GRAY) }));
    return p;
}
Page Impressoras() {
    Page p;
    auto list = sys::Printers();
    if (!list.empty()) {
        std::vector<std::wstring> opts = list;
        p.groups.push_back(G({ Popup(L"Impressora padrão", opts, [list] { auto d = sys::DefaultPrinter(); for (int i = 0; i < (int)list.size(); i++) if (list[i] == d) return i; return -1; },
                                     [list](int i) { sys::SetPrinterDefault(list[i]); }) }));
        Group g = G({}, L"Impressoras");
        for (auto& n : list) { Row r = Value(n, L""); r.icon = 0xE749; r.iconColor = C_GRAY; g.rows.push_back(r); }
        p.groups.push_back(g);
    } else p.groups.push_back(G({ Note(L"Nenhuma impressora.") }));
    p.groups.push_back(Plain(Buttons({ { L"Adicionar Impressora, Scanner ou Fax…", [] { OpenUri(L"ms-settings:printers"); } } })));
    return p;
}

}  // Namespace

// ================= Experimental: what is still being tested, in one place (user request, 11/23/2026)
static void ReiniciaShell() {
    static UINT msg = RegisterWindowMessageW(L"ShellReiniciar");
    HWND sh = FindWindowExW(HWND_MESSAGE, nullptr, L"ShellMensagens", nullptr);
    if (!sh) sh = FindWindowW(L"ShellMensagens", nullptr);
    if (sh) PostMessageW(sh, msg, 0, 0);
}
Page Experimental() {
    Page p;
    p.groups.push_back(Plain(Hero(0xE945, C_ORANGE, L"Experimental", L"Recursos que ainda estão em teste. Podem mudar ou ter falhas: ligue para experimentar e conte o que achou no GitHub do WacOS.")));
    // Mac title bar in Windows programs (WacOSWindow.dll): on by default; turning off restarts the shell
    Row tit = Toggle(L"Barra de título do Mac em todos os apps", [] { return Setting(L"janelas_mac", L"1") != L"0"; },
                     [](bool v) { SetSetting(L"janelas_mac", v ? L"1" : L"0"); ReiniciaShell(); },
                     L"Os programas do Windows ganham a barra de título e os três botões do Mac. Ao mudar, o WacOS reinicia (os apps continuam abertos).");
    // Edge, Chrome, Figma, Discord, VS Code...: the three Mac buttons in their bar; off by default (11/22/2026)
    Row propria = Toggle(L"Botões do Mac nos apps com barra própria", [] { return Setting(L"barra_mac_propria", L"0") == L"1"; },
                         [](bool v) { SetSetting(L"barra_mac_propria", v ? L"1" : L"0"); },
                         L"Edge, Chrome, Figma, Discord, VS Code e outros apps que desenham a própria barra ganham os botões do Mac no lugar dos do Windows. Vale para as janelas abertas depois de mudar.");
    p.groups.push_back(G({ tit, propria }, L"Janelas"));
    Row shellWin = Toggle(L"Abrir no lugar da área de trabalho do Windows", [] { return ShellDoWindows(); }, [](bool on) { SetShellDoWindows(on); Rebuild(); },
                          L"O WacOS abre já no login, sem a área de trabalho do Windows piscar antes. Vale no próximo login.");
    // Issue #159: Hides the Windows name in About this Mac (Settings and the “About This Mac” window)
    Row semWin = Toggle(L"Ocultar menções ao Windows", [] { return Setting(L"ocultar_windows", L"0") == L"1"; },
                        [](bool v) { SetSetting(L"ocultar_windows", v ? L"1" : L"0"); Rebuild(); },
                        L"Tira a versão e a compilação do Windows do Sobre. Reabra a janela \"Sobre Este Mac\" para ver a mudança.");
    p.groups.push_back(G({ shellWin, semWin }, L"Sistema"));
    // BETA-TEST (27/11/2026): switch to the Rust edition with WacOSTrack (done in the Rust edition: --para-rust changes the
    // login task, redirects Open/Save and opens the shell in Rust; without it rising well in 90 s, or with two falls in
    // 10 min, come back alone). Here the state is always "off": with the beta on, Rust Settings is running.
    {
        Row beta = Toggle(L"Usar a edição em Rust", [] { return false; }, [](bool on) {
            if (!on) return;
            int r = MessageBoxW(GetActiveWindow(),
                Tr(L"O WacOS vai fechar e a versão nova, em Rust, abre no lugar dele, com os mesmos ajustes. Ela também passa a abrir no login. Para voltar, desligue esta opção nos Ajustes dela."),
                Tr(L"Trocar para o WacOS em Rust?"), MB_OKCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2);
            if (r != IDOK) { Rebuild(); return; }
            wchar_t loc[MAX_PATH] = {};
            GetEnvironmentVariableW(L"LOCALAPPDATA", loc, MAX_PATH);
            std::wstring rust = std::wstring(loc) + L"\\Programs\\WacOS-Rust\\bin\\WacOSTroca.exe";
            std::wstring cmd = GetFileAttributesW(rust.c_str()) != INVALID_FILE_ATTRIBUTES
                ? L"\"" + rust + L"\" --para-rust"
                : L"\"" + BinDir() + L"\\WacOSTroca.exe\" --instalar --para-rust";  // not yet installed: download the release
            STARTUPINFOW si{ sizeof(si) }; PROCESS_INFORMATION pi{};
            if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | DETACHED_PROCESS, nullptr, nullptr, &si, &pi)) {
                CloseHandle(pi.hThread); CloseHandle(pi.hProcess);  // loose: Settings may close
            }
            Rebuild();
        }, L"Versão nova do WacOS, reescrita em Rust: mais leve e em teste. Se ela não abrir direito, ou fechar sozinha duas vezes em 10 minutos, o WacOS de sempre volta sozinho.");
        std::vector<Row> linhas{ beta };
        // why did it come back alone last time (WacOSTroca writes ultima_volta= in %APPDATA%\Shell\beta.txt)
        PWSTR ad = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &ad))) {
            std::wstring f = std::wstring(ad) + L"\\Shell\\beta.txt";
            CoTaskMemFree(ad);
            FILE* fp = nullptr;
            if (!_wfopen_s(&fp, f.c_str(), L"r, ccs=UTF-8") && fp) {
                wchar_t line[512];
                while (fgetws(line, 512, fp)) {
                    std::wstring s = line;
                    while (!s.empty() && iswspace(s.back())) s.pop_back();
                    if (s.rfind(L"ultima_volta=", 0) != 0) continue;
                    std::wstring m = s.substr(13);
                    if (!m.empty() && m != L"pedido do usuário")
                        linhas.push_back(Note(std::wstring(Tr(L"Da última vez, o WacOS voltou sozinho para a versão de sempre:")) + L" " + Tr(m.c_str()) + L"."));
                }
                fclose(fp);
            }
        }
        p.groups.push_back(G(linhas, L"BETA-TEST"));
    }
    return p;
}

std::vector<SideItem>& SidebarItems() {
    static std::vector<SideItem> items;
    if (!items.empty()) return items;
    bool battery = sys::HasBattery(nullptr, nullptr);
    items = {
        { L"Bem-vindo", 0xE8FA, C_BLUE, BoasVindas, 0, L"começar início introdução welcome", L"bem-vindo" },
        { L"Wi‑Fi", 0xE701, C_BLUE, WiFi, 0, L"wifi rede sem fio internet", L"wifi" },
        { L"Bluetooth", 0xE702, C_BLUE, Bluetooth, 0, L"fone mouse teclado dispositivos", L"bluetooth" },
        { L"Rede", 0xE774, C_BLUE, Rede, 0, L"ethernet internet ip firewall vpn proxy", L"rede" },
        { battery ? L"Bateria" : L"Energia", (wchar_t)(battery ? 0xE83F : 0xE945), C_GREEN, Energia, 0, L"energia bateria repouso suspender modo desempenho", L"energia" },
        { L"Geral", 0xE713, C_GRAY, Geral, 1, L"sobre atualização armazenamento data hora idioma início", L"geral" },
        { L"Acessibilidade", 0xE776, C_BLUE, Acessibilidade, 1, L"narrador lupa legendas", L"acessibilidade" },
        { L"Aparência", 1, 0x1C1C1E, Aparencia, 1, L"tema escuro claro destaque cor", L"aparencia" },
        { L"Apple Intelligence e Siri", 0xE720, C_PURPLE, Inteligencia, 1, L"copilot fala voz assistente", L"inteligencia" },
        { L"Central de Controle", 0xE9E9, C_GRAY, CentralControle, 1, L"barra de menus relógio ícones microfone câmera", L"central" },
        { L"Ilha Dinâmica", 0xE7F4, 0x1C1C1E, IlhaDinamica, 1, L"notch ilha dinâmica música timer copiado estante", L"ilha" },
        { L"Mesa e Dock", 0xE7F4, 0x1C1C1E, MesaDock, 1, L"dock tamanho ampliação ocultar janelas", L"dock" },
        { L"Telas", 0xE706, C_BLUE, Telas, 1, L"monitor brilho resolução escala night shift", L"telas" },
        { L"Protetor de Tela", 0xE8B9, C_CYAN, Protetor, 1, L"proteção de tela", L"protetor" },
        { L"Spotlight", 0xE721, C_GRAY, Spotlight, 1, L"pesquisa busca índice", L"spotlight" },
        { L"Imagem de Fundo", 0xE771, C_TEAL, Fundo, 1, L"papel de parede wallpaper", L"fundo" },
        { L"Notificações", 0xEA8F, C_RED, Notificacoes, 2, L"avisos alertas", L"notificacoes" },
        { L"Som", 0xE767, C_PINK, Som, 2, L"volume saída entrada alto-falante microfone", L"som" },
        { L"Foco", 0xE708, C_INDIGO, Foco, 2, L"não incomodar", L"foco" },
        { L"Tempo de Uso", 0xE916, C_INDIGO, TempoUso, 2, L"família limites", L"tempo" },
        { L"Tela Bloqueada", 0xE72E, 0x1C1C1E, TelaBloqueada, 3, L"bloqueio senha protetor", L"bloqueio" },
        { L"Privacidade e Segurança", 0xE8D7, C_BLUE, Privacidade, 3, L"localização câmera microfone permissões segurança", L"privacidade" },
        { L"Touch ID e Senha", 0xE928, C_PINK, Senha, 3, L"windows hello digital pin senha", L"senha" },
        { L"Usuários e Grupos", 0xE716, C_BLUE, Usuarios, 3, L"contas usuários", L"usuarios" },
        { L"Contas de Internet", L'@', C_BLUE, ContasInternet, 4, L"email e-mail contas", L"contas" },
        { L"Game Center", 0xE7FC, C_GREEN, Jogos, 4, L"jogos xbox", L"jogos" },
        { L"iCloud", 0xE753, C_CYAN, Nuvem, 4, L"onedrive nuvem backup", L"nuvem" },
        { L"Teclado", 0xE765, C_GRAY, Teclado, 5, L"repetição teclas digitação", L"teclado" },
        { L"Mouse", 0xE962, C_GRAY, Mouse, 5, L"rastreamento clique rolagem", L"mouse" },
        { L"Trackpad", 0xEFA5, C_GRAY, Trackpad, 5, L"touchpad gestos", L"trackpad" },
        { L"Impressoras e Scanners", 0xE749, C_GRAY, Impressoras, 5, L"imprimir scanner", L"impressoras" },
        { L"Experimental", 0xE945, C_ORANGE, Experimental, 6, L"experimental teste beta barra de título botões shell login", L"experimental" },
        { L"Conta", 0xE77B, C_GRAY, Conta, 9, L"conta usuário perfil", L"conta" },
    };
    return items;
}

// SF Symbol used in Sequoia Settings for each item (.svg name in icons\symbols)
std::wstring SymbolFor(const std::wstring& label) {
    static const std::map<std::wstring, std::wstring> m = {
        { L"Wi‑Fi", L"wifi" }, { L"Rede", L"globe" }, { L"Energia", L"bolt.fill" }, { L"Bateria", L"battery.100percent" },
        { L"Geral", L"gearshape.fill" }, { L"Experimental", L"sparkles" }, { L"Acessibilidade", L"accessibility" }, { L"Aparência", L"circle.lefthalf.filled" },
        { L"Apple Intelligence e Siri", L"apple.intelligence" }, { L"Siri", L"apple.intelligence" }, { L"Assistente e Fala", L"apple.intelligence" }, { L"Central de Controle", L"switch.2" },
        { L"Ilha Dinâmica", L"menubar.dock.rectangle" }, { L"Mostrar o uso do microfone e da câmera", L"microphone.fill" },
        { L"Mesa e Dock", L"dock.rectangle" }, { L"Telas", L"sun.max.fill" }, { L"Protetor de Tela", L"photo.on.rectangle.angled" },
        { L"Spotlight", L"magnifyingglass" }, { L"Imagem de Fundo", L"camera.macro" }, { L"Notificações", L"bell.badge.fill" },
        { L"Som", L"speaker.wave.3.fill" }, { L"Foco", L"moon.fill" }, { L"Tempo de Uso", L"hourglass" }, { L"Tela Bloqueada", L"lock.fill" },
        { L"Privacidade e Segurança", L"hand.raised.fill" }, { L"Touch ID e Senha", L"touchid" }, { L"Windows Hello e Senha", L"touchid" },
        { L"Usuários e Grupos", L"person.2.fill" }, { L"Contas de Internet", L"at" }, { L"Game Center", L"gamecontroller.fill" },
        { L"iCloud", L"icloud.fill" }, { L"OneDrive", L"icloud.fill" }, { L"Teclado", L"keyboard.fill" }, { L"Mouse", L"computermouse.fill" },
        { L"Trackpad", L"rectangle.and.hand.point.up.left.fill" }, { L"Impressoras e Scanners", L"printer.fill" },
        // page lines
        { L"Sobre", L"desktopcomputer" }, { L"Atualização de Software", L"gear.badge" }, { L"Armazenamento", L"internaldrive.fill" },
        { L"Compartilhamento por Proximidade", L"airplay.audio" }, { L"Itens de Início", L"list.bullet" }, { L"Idioma e Região", L"globe" },
        { L"Data e Hora", L"calendar.badge.clock" }, { L"Compartilhamento", L"square.and.arrow.up.fill" },
        { L"Histórico de Arquivos", L"clock.arrow.trianglehead.counterclockwise.rotate.90" }, { L"Transferir ou Redefinir", L"arrow.counterclockwise" },
        { L"Narrador", L"person.wave.2.fill" }, { L"Lupa", L"plus.magnifyingglass" }, { L"Tela", L"display" }, { L"Tamanho do Texto", L"textformat.size" },
        { L"Filtros de Cor", L"camera.filters" }, { L"Áudio", L"speaker.wave.2.fill" }, { L"Legendas", L"captions.bubble.fill" },
        { L"Controle por Voz", L"microphone.fill" }, { L"Ponteiro do Mouse", L"cursorarrow.rays" },
        { L"Transparência e Efeitos", L"sparkles" }, { L"Copilot", L"apple.intelligence" }, { L"Fala", L"microphone.fill" },
        { L"Spotlight ", L"magnifyingglass" }, { L"Ícones dos aplicativos", L"square.grid.2x2.fill" }, { L"Relógio", L"clock.arrow.trianglehead.counterclockwise.rotate.90" },
        { L"Firewall", L"shield.lefthalf.filled" }, { L"VPN", L"network" }, { L"Proxies", L"network" },
        { L"Informações Pessoais", L"person.fill" }, { L"Início de Sessão e Segurança", L"lock.shield.fill" }, { L"E-mail e Contas", L"at" },
        { L"Família", L"person.2.fill" }, { L"Backup do Windows (OneDrive)", L"icloud.fill" }, { L"Backup do Windows", L"icloud.fill" },
        { L"Serviços de Localização", L"location.fill" }, { L"Câmera", L"camera.fill" }, { L"Microfone", L"microphone.fill" },
        { L"Contatos", L"person.crop.circle" }, { L"Calendários", L"calendar" }, { L"Fotos", L"photo.fill" }, { L"Arquivos e Pastas", L"folder.fill" },
        { L"Acesso Total ao Disco", L"externaldrive.fill" }, { L"Análise e Melhorias", L"chart.bar.fill" }, { L"Publicidade", L"megaphone.fill" },
        { L"Segurança do Windows", L"lock.shield.fill" }, { L"Encontrar Meu Dispositivo", L"location.circle.fill" },
        { L"Opções de Início de Sessão", L"touchid" }, { L"Configurar Digital", L"touchid" }, { L"Configurar Rosto", L"faceid" },
        { L"Imagem e Mensagem da Tela de Bloqueio", L"lock.rectangle.fill" }, { L"Notificações por Aplicativo", L"bell.badge.fill" },
        { L"Não Incomodar", L"moon.fill" }, { L"Sessões de Foco", L"timer" }, { L"Família e Limites", L"hourglass" },
        { L"Histórico de Atividades", L"clock.arrow.trianglehead.counterclockwise.rotate.90" },
        { L"Contas de Trabalho ou Escola", L"briefcase.fill" }, { L"Barra de Jogo", L"gamecontroller.fill" }, { L"Capturas", L"record.circle.fill" },
        { L"Modo de Jogo", L"bolt.fill" }, { L"Fontes de Entrada", L"keyboard.fill" }, { L"Ditado", L"microphone.fill" }, { L"Digitação", L"keyboard" },
        { L"Toque e Gestos", L"rectangle.and.hand.point.up.left.fill" },
    };
    auto it = m.find(label);
    if (it != m.end()) return it->second;
    return L"";
}

// --pagina=update (new Shell version warning): General > Software Update
void OpenUpdatePage() { aj::Push(L"Atualização de Software", Atualizacao); }

int SidebarIndexFor(const std::wstring& idOrUri) {
    auto& items = SidebarItems();
    std::wstring id = idOrUri;
    // ms-settings links: → equivalent page
    static const std::pair<const wchar_t*, const wchar_t*> uris[] = {
        { L"ms-settings:network-wifi", L"wifi" }, { L"ms-settings:bluetooth", L"bluetooth" }, { L"ms-settings:network", L"rede" },
        { L"ms-settings:powersleep", L"energia" }, { L"ms-settings:batterysaver", L"energia" }, { L"ms-settings:about", L"geral" },
        { L"ms-settings:easeofaccess", L"acessibilidade" }, { L"ms-settings:colors", L"aparencia" }, { L"ms-settings:personalization-colors", L"aparencia" },
        { L"ms-settings:taskbar", L"dock" }, { L"ms-settings:display", L"telas" }, { L"ms-settings:lockscreen", L"bloqueio" },
        { L"ms-settings:personalization-background", L"fundo" }, { L"ms-settings:personalization", L"fundo" }, { L"ms-settings:notifications", L"notificacoes" },
        { L"ms-settings:sound", L"som" }, { L"ms-settings:quiethours", L"foco" }, { L"ms-settings:privacy", L"privacidade" },
        { L"ms-settings:signinoptions", L"senha" }, { L"ms-settings:otherusers", L"usuarios" }, { L"ms-settings:yourinfo", L"conta" },
        { L"ms-settings:emailandaccounts", L"contas" }, { L"ms-settings:gaming", L"jogos" }, { L"ms-settings:typing", L"teclado" },
        { L"ms-settings:keyboard", L"teclado" }, { L"ms-settings:mousetouchpad", L"mouse" }, { L"ms-settings:devices-touchpad", L"trackpad" },
        { L"ms-settings:printers", L"impressoras" }, { L"ms-settings:dateandtime", L"geral" }, { L"ms-settings:windowsupdate", L"geral" },
        { L"ms-settings:storagesense", L"geral" }, { L"ms-settings:search", L"spotlight" } };
    if (id.rfind(L"ms-settings:", 0) == 0) {
        std::wstring best;
        size_t len = 0;
        for (auto& [u, pid] : uris) { size_t n = wcslen(u); if (id.compare(0, n, u) == 0 && n > len) { len = n; best = pid; } }
        id = best.empty() ? L"geral" : best;
    }
    for (int i = 0; i < (int)items.size(); i++) if (items[i].id == id) return i;
    return -1;
}
