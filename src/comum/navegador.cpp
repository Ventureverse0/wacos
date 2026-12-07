// Navegador de arquivos compartilhado (ver navegador.h): enumeração, metadados, ordenação, unidades, migalhas,
// histórico e busca. É a única cópia desta lógica no WacOS — o Finder e as pastas do Dock usam esta.
#include "navegador.h"

#include <shlobj.h>
#include <shlwapi.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cwchar>
#include <cwctype>
#include <thread>

namespace nav {
namespace {

// A pasta como o Win32 espera: sem a barra final (a raiz, "C:\", fica como está).
std::wstring SemBarraFinal(const std::wstring& p) {
    std::wstring s = p;
    while (s.size() > 3 && (s.back() == L'\\' || s.back() == L'/')) s.pop_back();
    if (s.size() == 3 && s[1] == L':' && (s[2] == L'\\' || s[2] == L'/')) return s;  // "C:\"
    return s;
}

// Oculta: o que o Explorer esconde (oculto/sistema) e o que o Mac esconde (nome começando em ponto). Com ocultos
// ligados, some só o que é oculto E sistema ao mesmo tempo (como o Finder do WacOS já fazia).
bool Oculta(const WIN32_FIND_DATAW& fd, bool mostrarOcultos) {
    if (mostrarOcultos) return (fd.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) && (fd.dwFileAttributes & FILE_ATTRIBUTE_SYSTEM);
    if (fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) return true;
    return fd.cFileName[0] == L'.';
}

uint64_t DoFileTime(const FILETIME& ft) { return ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime; }

std::wstring Extensao(const std::wstring& nome, bool pasta) {
    if (pasta) return L"";
    const wchar_t* x = wcsrchr(nome.c_str(), L'.');
    std::wstring e = x ? x : L"";
    for (auto& c : e) c = (wchar_t)towlower(c);
    return e;
}

// Nome com ordem natural ("arquivo 2" antes de "arquivo 10"), como o Explorer/Finder fazem.
int Comparar(const Entrada& a, const Entrada& b, const Opcoes& o) {
    switch (o.ordem) {
    case Ordem::Modificado: if (a.modificado != b.modificado) return a.modificado < b.modificado ? -1 : 1; break;
    case Ordem::Criado: if (a.criado != b.criado) return a.criado < b.criado ? -1 : 1; break;
    case Ordem::Tamanho: if (a.tamanho != b.tamanho) return a.tamanho < b.tamanho ? -1 : 1; break;
    case Ordem::Tipo: {
        std::wstring ea = Extensao(a.nome, a.pasta), eb = Extensao(b.nome, b.pasta);
        if (ea != eb) return ea < eb ? -1 : 1;
        break;
    }
    default: break;
    }
    // nome (também desempata data, tamanho e tipo iguais): a lista não muda de ordem entre leituras
    int c = StrCmpLogicalW(a.nome.c_str(), b.nome.c_str());
    return c < 0 ? -1 : c > 0 ? 1 : 0;
}

void Ordenar(std::vector<Entrada>& v, const Opcoes& o) {
    std::stable_sort(v.begin(), v.end(), [&](const Entrada& a, const Entrada& b) {
        if (o.pastasPrimeiro && a.pasta != b.pasta) return a.pasta;  // pastas na frente, como no Finder
        int c = Comparar(a, b, o);
        return o.decrescente ? c > 0 : c < 0;
    });
}

}  // namespace

bool MesmoCaminho(const std::wstring& a, const std::wstring& b) {
    std::wstring x = SemBarraFinal(a), y = SemBarraFinal(b);
    return _wcsicmp(x.c_str(), y.c_str()) == 0;
}

std::wstring Juntar(const std::wstring& dir, const std::wstring& nome) {
    if (dir.empty()) return nome;
    if (nome.empty()) return dir;
    if (dir.back() == L'\\' || dir.back() == L'/') return dir + nome;
    return dir + L"\\" + nome;
}

std::wstring Nome(const std::wstring& p) {
    std::wstring s = SemBarraFinal(p);
    size_t b = s.find_last_of(L"\\/");
    if (b == std::wstring::npos) return s;
    std::wstring n = s.substr(b + 1);
    return n.empty() ? s : n;  // "C:\"
}

std::wstring Pai(const std::wstring& p) {
    std::wstring s = SemBarraFinal(p);
    size_t b = s.find_last_of(L"\\/");
    if (b == std::wstring::npos || b == 0) return s;          // "\\" ou nome solto
    if (b == 2 && s[1] == L':') return s.substr(0, 3);        // "C:\pasta" -> "C:\"
    return s.substr(0, b);
}

// \\?\ só para caminhos longos: é o que deixa FindFirstFileW/anexos passarem de MAX_PATH. UNC vira \\?\UNC\...
std::wstring CaminhoLongo(const std::wstring& p) {
    if (p.size() < 248 || p.rfind(L"\\\\?\\", 0) == 0) return p;
    if (p.rfind(L"\\\\", 0) == 0) return L"\\\\?\\UNC\\" + p.substr(2);
    return L"\\\\?\\" + p;
}

std::vector<std::wstring> Migalhas(const std::wstring& p) {
    std::vector<std::wstring> out;
    std::wstring s = SemBarraFinal(p);
    if (s.empty()) return out;
    if (s.rfind(L"\\\\", 0) == 0) {  // \\servidor\compartilhado\...
        size_t a = s.find(L'\\', 2);
        size_t b = a == std::wstring::npos ? std::wstring::npos : s.find(L'\\', a + 1);
        out.push_back(b == std::wstring::npos ? s : s.substr(0, b));
        if (b == std::wstring::npos) return out;
        size_t i = b + 1;
        while (i <= s.size()) {
            size_t j = s.find(L'\\', i);
            std::wstring c = s.substr(i, j == std::wstring::npos ? std::wstring::npos : j - i);
            if (!c.empty()) out.push_back(c);
            if (j == std::wstring::npos) break;
            i = j + 1;
        }
        return out;
    }
    if (s.size() >= 2 && s[1] == L':') {  // "C:\..." -> "C:\", "Users", ...
        out.push_back(s.substr(0, 2) + L"\\");
        size_t i = s.size() > 3 ? 3 : s.size();
        while (i < s.size()) {
            size_t j = s.find(L'\\', i);
            std::wstring c = s.substr(i, j == std::wstring::npos ? std::wstring::npos : j - i);
            if (!c.empty()) out.push_back(c);
            if (j == std::wstring::npos) break;
            i = j + 1;
        }
        return out;
    }
    out.push_back(s);
    return out;
}

std::wstring Tamanho(uint64_t bytes) {
    wchar_t b[64];
    const wchar_t* u[] = { L"bytes", L"KB", L"MB", L"GB", L"TB" };
    double v = (double)bytes;
    int k = 0;
    while (v >= 1024 && k < 4) { v /= 1024; k++; }
    if (k == 0) swprintf_s(b, L"%llu %ls", (unsigned long long)bytes, u[0]);
    else swprintf_s(b, L"%.1f %ls", v, u[k]);
    return b;
}

Erro Checar(const std::wstring& pasta, DWORD* codigo) {
    DWORD at = GetFileAttributesW(CaminhoLongo(pasta).c_str());
    if (at == INVALID_FILE_ATTRIBUTES) {
        DWORD e = GetLastError();
        if (codigo) *codigo = e;
        if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) return Erro::NaoExiste;
        if (e == ERROR_ACCESS_DENIED) return Erro::SemAcesso;
        if (e == ERROR_NOT_READY || e == ERROR_DEV_NOT_EXIST || e == ERROR_BAD_NETPATH || e == ERROR_BAD_NET_NAME) return Erro::Desconectado;
        return Erro::Outro;
    }
    if (codigo) *codigo = 0;
    if (!(at & FILE_ATTRIBUTE_DIRECTORY)) return Erro::NaoEPasta;
    return Erro::Ok;
}

bool Existe(const std::wstring& caminho) { return GetFileAttributesW(CaminhoLongo(caminho).c_str()) != INVALID_FILE_ATTRIBUTES; }
bool EPasta(const std::wstring& caminho) {
    DWORD at = GetFileAttributesW(CaminhoLongo(caminho).c_str());
    return at != INVALID_FILE_ATTRIBUTES && (at & FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring TextoErro(Erro e) {
    switch (e) {
    case Erro::NaoExiste: return L"Pasta não encontrada";
    case Erro::NaoEPasta: return L"Este item não é uma pasta";
    case Erro::SemAcesso: return L"Sem permissão para abrir esta pasta";
    case Erro::Desconectado: return L"A unidade não está conectada";
    case Erro::Outro: return L"Não foi possível abrir esta pasta";
    case Erro::Ok: break;
    }
    return L"";
}

Resultado LerPasta(const std::wstring& pasta0, const Opcoes& o, const std::function<bool()>& cancelar) {
    Resultado r;
    if (pasta0.empty()) { r.erro = Erro::NaoExiste; return r; }
    const std::wstring pasta = SemBarraFinal(pasta0);
    DWORD cod = 0;
    r.erro = Checar(pasta, &cod);
    r.codigo = cod;
    if (r.erro != Erro::Ok) return r;

    const std::wstring padrao = CaminhoLongo(Juntar(pasta, L"*"));
    WIN32_FIND_DATAW fd{};
    // FindExInfoBasic: não pergunta o nome curto 8.3 (uma ida ao disco a menos por item); LARGE_FETCH: lotes
    HANDLE h = FindFirstFileExW(padrao.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        if (e == ERROR_FILE_NOT_FOUND) { r.erro = Erro::Ok; return r; }  // pasta vazia
        r.erro = (e == ERROR_ACCESS_DENIED) ? Erro::SemAcesso
                 : (e == ERROR_NOT_READY || e == ERROR_BAD_NETPATH) ? Erro::Desconectado : Erro::Outro;
        r.codigo = e;
        return r;
    }
    size_t vistos = 0;
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        if (Oculta(fd, o.ocultos)) continue;
        if (o.limite && r.itens.size() >= o.limite) { r.completo = false; break; }
        Entrada e;
        e.nome = fd.cFileName;
        e.caminho = Juntar(pasta, e.nome);
        e.pasta = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        e.atributos = fd.dwFileAttributes;
        e.atalho = !e.pasta && e.nome.size() > 4 && !_wcsicmp(e.nome.c_str() + e.nome.size() - 4, L".lnk");
        e.oculto = (fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) != 0 || e.nome[0] == L'.';
        e.tamanho = ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
        e.modificado = DoFileTime(fd.ftLastWriteTime);
        e.criado = DoFileTime(fd.ftCreationTime);
        e.rotulo = e.atalho ? e.nome.substr(0, e.nome.size() - 4) : e.nome;
        r.itens.push_back(std::move(e));
        vistos++;
        if (cancelar && (vistos & 0xFF) == 0 && cancelar()) { r.completo = false; break; }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    r.total = r.itens.size();
    Ordenar(r.itens, o);
    return r;
}

std::vector<Disco> Discos() {
    std::vector<Disco> out;
    DWORD mask = GetLogicalDrives();
    for (int d = 0; d < 26; d++) {
        if (!(mask & (1u << d))) continue;
        Disco v;
        v.raiz = std::wstring(1, (wchar_t)(L'A' + d)) + L":\\";
        v.tipo = GetDriveTypeW(v.raiz.c_str());
        if (v.tipo != DRIVE_FIXED && v.tipo != DRIVE_REMOVABLE && v.tipo != DRIVE_REMOTE) continue;  // CD vazio, RAM disk...
        SHFILEINFOW sfi{};
        v.rotulo = SHGetFileInfoW(v.raiz.c_str(), 0, &sfi, sizeof(sfi), SHGFI_DISPLAYNAME) ? sfi.szDisplayName : v.raiz;
        if (v.rotulo.empty()) v.rotulo = v.raiz;
        v.remoto = v.tipo == DRIVE_REMOTE;
        out.push_back(std::move(v));
    }
    return out;
}

std::wstring IconePasta(const std::wstring& caminho) {
    std::wstring a = SemBarraFinal(caminho);
    auto eq = [&](const KNOWNFOLDERID& id) {
        PWSTR p = nullptr;
        std::wstring k;
        if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p))) { k = p; CoTaskMemFree(p); }
        k = SemBarraFinal(k);
        return !k.empty() && !_wcsicmp(a.c_str(), k.c_str());
    };
    if (eq(FOLDERID_Desktop)) return L"folder desktop";
    if (eq(FOLDERID_Documents)) return L"folder docs";
    if (eq(FOLDERID_Downloads)) return L"folder downloads";
    if (eq(FOLDERID_Music)) return L"folder music";
    if (eq(FOLDERID_Pictures)) return L"folder pictures";
    if (eq(FOLDERID_Videos)) return L"folder videos";
    return L"folder default";
}

size_t Buscar(const std::wstring& raiz, const std::wstring& termo, size_t max,
              const std::function<bool(const Entrada&)>& aoAchar, const std::function<bool()>& cancelar) {
    if (termo.empty() || raiz.empty()) return 0;
    size_t n = 0;
    const size_t teto = max ? max : (size_t)-1;  // 0 = sem teto
    std::vector<std::wstring> fila{ SemBarraFinal(raiz) };
    // fila (BFS) com teto de pastas: uma pasta com 200 mil subpastas não pode virar uma lista sem fim na memória
    size_t lidas = 0;
    for (size_t k = 0; k < fila.size() && n < teto && lidas < 20000; k++) {
        if (cancelar && cancelar()) break;
        const std::wstring dir = fila[k];
        Opcoes o;
        o.ocultos = false;
        o.limite = 0;
        Resultado r = LerPasta(dir, o, cancelar);
        if (!r.ok()) continue;
        lidas++;
        for (auto& e : r.itens) {
            if (e.pasta && !(e.atributos & FILE_ATTRIBUTE_REPARSE_POINT)) fila.push_back(e.caminho);
            if (e.nome[0] == L'.') continue;
            if (!StrStrIW(e.nome.c_str(), termo.c_str())) continue;
            n++;
            if (!aoAchar(e) || n >= teto) return n;
        }
    }
    return n;
}

void Historico::Ir(const std::wstring& p) {
    if (p.empty()) return;
    if (!atual_.empty() && !MesmoCaminho(atual_, p)) { tras_.push_back(atual_); frente_.clear(); }
    atual_ = p;
}
bool Historico::Voltar(std::wstring& p) {
    if (tras_.empty()) return false;
    if (!atual_.empty()) frente_.push_back(atual_);
    atual_ = tras_.back();
    tras_.pop_back();
    p = atual_;
    return true;
}
bool Historico::Avancar(std::wstring& p) {
    if (frente_.empty()) return false;
    if (!atual_.empty()) tras_.push_back(atual_);
    atual_ = frente_.back();
    frente_.pop_back();
    p = atual_;
    return true;
}
void Historico::Limpar() { tras_.clear(); frente_.clear(); atual_.clear(); }

struct Pedido::Estado {
    std::atomic<size_t> geracao{ 0 };
};

Pedido::Pedido() : est_(std::make_shared<Estado>()) {}
Pedido::~Pedido() { Cancelar(); }

size_t Pedido::Geracao() const { return est_->geracao.load(); }
void Pedido::Cancelar() { est_->geracao.fetch_add(1); }

void Pedido::Pedir(const std::wstring& pasta, const Opcoes& o, Entrega entrega) {
    std::shared_ptr<Estado> est = est_;
    const size_t g = est->geracao.fetch_add(1) + 1;
    std::thread([est, g, pasta, o, entrega] {
        Opcoes op = o;
        Resultado r = LerPasta(pasta, op, [&est, g] { return est->geracao.load() != g; });
        if (est->geracao.load() != g) return;  // pedido velho: o painel já está em outra pasta
        entrega(g, std::move(r));
    }).detach();
}

}  // namespace nav
