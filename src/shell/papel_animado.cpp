#include "papel_animado.h"
#include "shell.h"

#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace {

struct Quadro {
    int w = 0, h = 0;
    std::vector<BYTE> px;  // BGRA, de cima para baixo
};

struct Config {
    std::wstring arquivo;
    bool loop = true;
    UINT_PTR geracao = 0;
};

// ajustes (thread da interface)
std::atomic<HWND> g_ctl{ nullptr };  // lido também pela thread do vídeo (PostMessage): atômico
bool g_habilitado = false;
std::wstring g_arquivo;
bool g_loop = true;
std::atomic<bool> g_ativo{ false };  // lido também fora da thread da interface (backdrop): só o resultado interessa
std::atomic<unsigned> g_pausa{ 0 };

// thread de decodificação
std::thread g_thread;
std::atomic<bool> g_parar{ false };
std::atomic<bool> g_rodando{ false };  // a thread existe e ainda não terminou
std::atomic<bool> g_falhou{ false };   // arquivo ausente/inválido ou erro de leitura: não tenta de novo sozinho
std::atomic<bool> g_fim{ false };      // o vídeo acabou sem "Repetir": o último quadro fica; o "Reproduzir" começa de novo
std::atomic<UINT_PTR> g_geracao{ 1 };
std::mutex g_bomMx;
std::wstring g_ultimoBom;
HANDLE g_stop = nullptr;    // manual: fim
HANDLE g_resume = nullptr;  // manual: sinalizado = pode decodificar
std::atomic<bool> g_reiniciarRitmo{ false };

// quadro compartilhado (a interface copia para o DIB sem segurar a thread)
std::mutex g_qMx;
std::shared_ptr<Quadro> g_pub, g_bufA, g_bufB;
std::atomic<bool> g_postado{ false };
std::atomic<int> g_stride{ 0 };  // MF_MT_DEFAULT_STRIDE do tipo atual (0 = sem informação: w*4, de baixo para cima)

std::shared_ptr<Quadro> QuadroAtual() {
    std::lock_guard<std::mutex> l(g_qMx);
    return g_pub;
}

std::shared_ptr<Quadro> Reservar(int w, int h) {
    std::lock_guard<std::mutex> l(g_qMx);
    std::shared_ptr<Quadro> q;
    if (g_bufA && g_bufA.use_count() == 1) q = g_bufA;
    else if (g_bufB && g_bufB.use_count() == 1) q = g_bufB;
    if (!q) {
        q = std::make_shared<Quadro>();
        if (!g_bufA) g_bufA = q;
        else if (!g_bufB) g_bufB = q;
        else if (g_pub == g_bufA) g_bufB = q;
        else g_bufA = q;
    }
    if (q->w != w || q->h != h || q->px.size() != (size_t)w * h * 4) {
        q->w = w; q->h = h;
        q->px.assign((size_t)w * h * 4, 0);
    }
    return q;
}

void Publicar(std::shared_ptr<Quadro> q, UINT_PTR geracao) {
    if (geracao != g_geracao.load()) return;
    { std::lock_guard<std::mutex> l(g_qMx); g_pub = std::move(q); }
    HWND ctl = g_ctl.load();
    if (!g_postado.exchange(true) && ctl) PostMessageW(ctl, papelanim::WM_QUADRO, (WPARAM)geracao, 0);
}

// A decodificação parou sem quadro (desligada, arquivo ausente/inválido ou erro): a mesa volta a desenhar o papel de
// parede estático já, sem esperar o próximo redesenho.
void AvisarParou(UINT_PTR geracao, bool falhou = false) {
    HWND ctl = g_ctl.load();
    if (ctl) PostMessageW(ctl, papelanim::WM_PAROU, (WPARAM)geracao, falhou ? 1 : 0);
}

bool EsperarAndar() {
    for (;;) {
        if (g_parar) return false;
        if (!g_pausa.load()) return true;
        HANDLE hs[2] = { g_stop, g_resume };
        DWORD r = WaitForMultipleObjects(2, hs, FALSE, 250);
        if (r == WAIT_OBJECT_0) return false;
    }
}

int Par(int v) {
    if (v & 1) v++;
    return std::max(v, 2);
}

void LerAjustes() {
    g_habilitado = shell::Setting(L"papel_animado", L"0") != L"0";
    g_arquivo = shell::Setting(L"papel_animado_arquivo", L"");
    g_loop = shell::Setting(L"papel_animado_loop", L"1") != L"0";
    bool pausado = shell::Setting(L"papel_animado_pausado", L"0") != L"0";
    {
        std::lock_guard<std::mutex> l(g_bomMx);
        g_ultimoBom = shell::Setting(L"papel_animado_ultimo_bom", L"");
    }
    g_ativo = g_habilitado && !g_arquivo.empty();
    papelanim::DefinirPausa(papelanim::PausaUsuario, pausado);
}

std::wstring UltimoBom() {
    std::lock_guard<std::mutex> l(g_bomMx);
    return g_ultimoBom;
}

void GuardarUltimoBom(const std::wstring& path) {
    {
        std::lock_guard<std::mutex> l(g_bomMx);
        g_ultimoBom = path;
    }
    shell::SetSetting(L"papel_animado_ultimo_bom", path);
}

// Tamanho de saída: nunca maior que o vídeo; só reduz quando o vídeo é maior do que o necessário para cobrir o maior
// monitor, e no máximo ~2560x1440 (3,7 MP). Desenhar faz a escala final (cobrir a tela).
bool EscolherTamanho(UINT32 nw, UINT32 nh, int& ow, int& oh) {
    struct S { UINT32 nw, nh; double k; } st{ nw, nh, 0 };
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR hm, HDC, LPRECT, LPARAM l) -> BOOL {
        auto* st = (S*)l;
        MONITORINFO mi{ sizeof(mi) };
        if (GetMonitorInfoW(hm, &mi)) {
            double W = mi.rcMonitor.right - mi.rcMonitor.left, H = mi.rcMonitor.bottom - mi.rcMonitor.top;
            if (W > 0 && H > 0) st->k = std::max(st->k, std::max(W / st->nw, H / st->nh));
        }
        return TRUE;
    }, (LPARAM)&st);
    double k = st.k > 0 ? std::min(1.0, st.k) : 1.0;
    k = std::min(k, std::sqrt((2560.0 * 1440.0) / ((double)nw * nh)));
    ow = (int)nw; oh = (int)nh;
    if (k < 1.0) {
        ow = std::min((int)nw, Par((int)std::lround(nw * k)));
        oh = std::min((int)nh, Par((int)std::lround(nh * k)));
    }
    return ow > 1 && oh > 1;
}

bool AbrirLeitor(const std::wstring& path, IMFSourceReader** out, int& ow, int& oh, double& fps, std::wstring* erro = nullptr) {
    *out = nullptr;
    auto falha = [&](const std::wstring& motivo) {
        if (erro) *erro = motivo;
        return false;
    };
    if (path.empty()) return falha(L"caminho do vídeo vazio");
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        DWORD e = GetLastError();
        wchar_t msg[64];
        swprintf_s(msg, L"arquivo indisponível (erro %lu)", e);
        return falha(msg);
    }

    IMFAttributes* attr = nullptr;
    HRESULT hr = MFCreateAttributes(&attr, 2);
    if (FAILED(hr)) {
        wchar_t msg[96];
        swprintf_s(msg, L"MFCreateAttributes falhou (0x%08X)", (unsigned)hr);
        return falha(msg);
    }
    attr->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    attr->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
    IMFSourceReader* rd = nullptr;
    hr = MFCreateSourceReaderFromURL(path.c_str(), attr, &rd);
    attr->Release();
    if (FAILED(hr) || !rd) {
        wchar_t msg[112];
        swprintf_s(msg, L"MFCreateSourceReaderFromURL falhou (0x%08X)", (unsigned)hr);
        return falha(msg);
    }

    rd->SetStreamSelection((DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
    rd->SetStreamSelection((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);

    IMFMediaType* nat = nullptr;
    UINT32 nw = 0, nh = 0, num = 0, den = 0;
    hr = rd->GetNativeMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &nat);
    if (SUCCEEDED(hr) && nat) {
        MFGetAttributeSize(nat, MF_MT_FRAME_SIZE, &nw, &nh);
        MFGetAttributeRatio(nat, MF_MT_FRAME_RATE, &num, &den);
        nat->Release();
    } else {
        rd->Release();
        wchar_t msg[112];
        swprintf_s(msg, L"GetNativeMediaType falhou (0x%08X)", (unsigned)hr);
        return falha(msg);
    }
    if (!nw || !nh) { rd->Release(); return falha(L"o fluxo de vídeo não informou dimensões válidas"); }
    double taxa = (num && den) ? (double)num / den : 30.0;

    int w = (int)nw, h = (int)nh;
    if (!EscolherTamanho(nw, nh, w, h)) { rd->Release(); return falha(L"não foi possível escolher o tamanho de decodificação"); }
    double taxaSaida = std::min(taxa, 30.0);

    IMFMediaType* tipo = nullptr;
    hr = MFCreateMediaType(&tipo);
    if (FAILED(hr)) {
        rd->Release();
        wchar_t msg[96];
        swprintf_s(msg, L"MFCreateMediaType falhou (0x%08X)", (unsigned)hr);
        return falha(msg);
    }
    tipo->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    tipo->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    MFSetAttributeSize(tipo, MF_MT_FRAME_SIZE, (UINT32)w, (UINT32)h);
    MFSetAttributeRatio(tipo, MF_MT_FRAME_RATE, (UINT32)std::lround(taxaSaida), 1);
    MFSetAttributeRatio(tipo, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    tipo->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);

    HRESULT hrTaxa = rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, tipo);
    HRESULT hrNativo = E_NOTIMPL;
    HRESULT hrSemTaxa = E_NOTIMPL;
    if (FAILED(hrTaxa) && (UINT64)nw * nh <= (UINT64)3840 * 2160) {
        // alguns decodificadores só aceitam RGB32 na resolução nativa
        hrNativo = MFSetAttributeSize(tipo, MF_MT_FRAME_SIZE, nw, nh);
        if (SUCCEEDED(hrNativo)) hrNativo = rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, tipo);
        if (FAILED(hrNativo)) {
            // alguns decodificadores também recusam a taxa solicitada
            tipo->DeleteItem(MF_MT_FRAME_RATE);
            hrSemTaxa = rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, tipo);
        }
        if (SUCCEEDED(hrNativo) || SUCCEEDED(hrSemTaxa)) { w = (int)nw; h = (int)nh; }
    } else if (FAILED(hrTaxa)) {
        tipo->DeleteItem(MF_MT_FRAME_RATE);
        hrSemTaxa = rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, tipo);
    }
    tipo->Release();
    if (FAILED(hrTaxa) && FAILED(hrNativo) && FAILED(hrSemTaxa)) {
        rd->Release();
        wchar_t msg[192];
        swprintf_s(msg, L"SetCurrentMediaType RGB32 falhou (alvo 0x%08X, resolução nativa 0x%08X, sem taxa 0x%08X)",
            (unsigned)hrTaxa, (unsigned)hrNativo, (unsigned)hrSemTaxa);
        return falha(msg);
    }

    IMFMediaType* cur = nullptr;
    if (SUCCEEDED(rd->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &cur))) {
        UINT32 cw = 0, ch = 0;
        MFGetAttributeSize(cur, MF_MT_FRAME_SIZE, &cw, &ch);
        if (cw && ch) { ow = (int)cw; oh = (int)ch; } else { ow = w; oh = h; }
        UINT32 rn = 0, rd2 = 0;
        if (SUCCEEDED(MFGetAttributeRatio(cur, MF_MT_FRAME_RATE, &rn, &rd2)) && rn && rd2) fps = (double)rn / rd2;
        else fps = taxaSaida;
        LONG stride = 0;
        g_stride = SUCCEEDED(cur->GetUINT32(MF_MT_DEFAULT_STRIDE, (UINT32*)&stride)) ? stride : 0;
        cur->Release();
    } else {
        ow = w; oh = h; fps = taxaSaida;
    }
    if (ow <= 0 || oh <= 0) { rd->Release(); return false; }
    *out = rd;
    return true;
}

bool CopiarQuadro(IMFSample* sample, int w, int h, UINT_PTR geracao) {
    IMFMediaBuffer* buf = nullptr;
    if (FAILED(sample->ConvertToContiguousBuffer(&buf)) || !buf) return false;
    BYTE* p = nullptr; DWORD maxLen = 0, cur = 0;
    if (FAILED(buf->Lock(&p, &maxLen, &cur)) || !p) { buf->Release(); return false; }
    const size_t linha = (size_t)w * 4;
    // RGB32 pode vir com margem no fim da linha (stride > w*4) e de baixo para cima (stride positivo). O sinal do
    // stride diz a orientação; sem a informação, o padrão do RGB32 é de baixo para cima.
    int pitch = w * 4;
    bool topo = false;
    int st = g_stride.load();
    if (st != 0) { pitch = st < 0 ? -st : st; topo = st < 0; }
    if (pitch < (int)linha) pitch = (int)linha;
    // confere o tamanho que o decodificador disse (cur) e o que o buffer realmente tem (maxLen): um quadro menor do
    // que o tipo combinado seria lido além do fim sem isto (C6385 do /analyze)
    const size_t precisa = (size_t)pitch * (size_t)h;
    bool copiado = false;
    if ((size_t)cur >= precisa && (size_t)maxLen >= precisa) {
        auto q = Reservar(w, h);
        if (q) {
            for (int y = 0; y < h; y++) {
                int src = topo ? y : h - 1 - y;
                memcpy(q->px.data() + (size_t)y * linha, p + (size_t)src * pitch, linha);
            }
            Publicar(std::move(q), geracao);
            copiado = geracao == g_geracao.load();
        }
    }
    buf->Unlock();
    buf->Release();
    return copiado;
}

// true: acabou normalmente (fim do vídeo sem "Repetir", que deixa o último quadro). false: pausa pedida ou erro.
bool Decodificar(IMFSourceReader*& rd, const std::wstring& arquivo, int& w, int& h, double& fps, bool loop, UINT_PTR geracao) {
    LONGLONG baseTs = -1;
    DWORD baseTick = 0;
    bool quadroDesdeVolta = false;
    bool reabriuSemQuadro = false;
    bool confirmouArquivo = false;
    // Keep the previous recovery target until this candidate completes a decoded pass.
    auto confirmarArquivo = [&] {
        if (confirmouArquivo) return;
        GuardarUltimoBom(arquivo);
        papelanim::RegistrarHistorico(arquivo, true);
        confirmouArquivo = true;
    };
    for (;;) {
        if (!EsperarAndar()) return false;
        if (g_reiniciarRitmo.exchange(false)) baseTs = -1;

        DWORD idx = 0, flags = 0;
        LONGLONG ts = 0;
        IMFSample* sample = nullptr;
        HRESULT hr = rd->ReadSample((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &idx, &flags, &ts, &sample);
        if (FAILED(hr)) {
            Log(L"papel animado: leitura falhou (0x%08X)", (unsigned)hr);
            return false;
        }
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
            if (sample) sample->Release();
            if (!loop) {
                if (!quadroDesdeVolta) {
                    Log(L"papel animado: o vídeo terminou sem produzir quadros");
                    return false;
                }
                confirmarArquivo();
                return true;  // fica no último quadro, parado
            }
            if (quadroDesdeVolta) {
                PROPVARIANT v{}; v.vt = VT_EMPTY;
                HRESULT volta = rd->SetCurrentPosition(GUID_NULL, v);
                if (SUCCEEDED(volta)) {
                    confirmarArquivo();
                    quadroDesdeVolta = false;
                    baseTs = -1;
                    continue;
                }
                Log(L"papel animado: busca ao início falhou (0x%08X); reabrindo o vídeo", (unsigned)volta);
            }
            if (reabriuSemQuadro) {
                Log(L"papel animado: o vídeo reaberto não produziu quadros; interrompendo para evitar repetição infinita");
                return false;
            }
            rd->Release();
            rd = nullptr;
            int nw = 0, nh = 0;
            double nf = 30;
            std::wstring erro;
            if (!AbrirLeitor(arquivo, &rd, nw, nh, nf, &erro)) {
                Log(L"papel animado: não foi possível reabrir o vídeo para repetir: %ls", erro.c_str());
                return false;
            }
            w = nw; h = nh; fps = nf;
            quadroDesdeVolta = false;
            reabriuSemQuadro = true;
            baseTs = -1;
            continue;
        }
        if (flags & MF_SOURCE_READERF_ERROR) {
            if (sample) sample->Release();
            Log(L"papel animado: erro no fluxo do vídeo");
            return false;
        }
        if (!sample) continue;  // tique do fluxo, sem quadro

        // alguns leitores entregam carimbos zerados: anda pelo intervalo do quadro
        if (ts <= 0) ts = (baseTs >= 0 ? baseTs : 0) + (LONGLONG)(10000000.0 / std::max(1.0, fps));
        if (baseTs < 0 || ts < baseTs) { baseTs = ts; baseTick = GetTickCount(); }
        else {
            double alvo = (double)(ts - baseTs) / 10000.0;
            double agora = (double)(GetTickCount() - baseTick);
            if (alvo > agora + 1) {
                DWORD ms = (DWORD)std::min(alvo - agora, 1000.0);
                if (WaitForSingleObject(g_stop, ms) == WAIT_OBJECT_0) { sample->Release(); return false; }
                if (g_pausa.load()) { baseTs = -1; sample->Release(); continue; }  // pausou: descarta e retoma o ritmo
            }
        }
        if (CopiarQuadro(sample, w, h, geracao)) {
            quadroDesdeVolta = true;
            reabriuSemQuadro = false;
        }
        sample->Release();
    }
    return true;
}

void Trabalhar(Config c) {
    bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    HRESULT mf = MFStartup(MF_VERSION, MFSTARTUP_LITE);
    bool ok = false;
    if (FAILED(mf)) {
        Log(L"papel animado: Media Foundation não iniciou (0x%08X)", (unsigned)mf);
    } else {
        IMFSourceReader* rd = nullptr;
        int w = 0, h = 0;
        double fps = 30;
        std::wstring erro;
        if (AbrirLeitor(c.arquivo, &rd, w, h, fps, &erro)) {
            Log(L"papel animado: %ls (%dx%d, %.1f q/s)", c.arquivo.c_str(), w, h, fps);
            ok = Decodificar(rd, c.arquivo, w, h, fps, c.loop, c.geracao);
            if (rd) rd->Release();
        } else {
            Log(L"papel animado: não abriu o vídeo (%ls); papel de parede estático", erro.c_str());
        }
        MFShutdown();
    }
    if (com) CoUninitialize();
    g_rodando = false;
    if (c.geracao != g_geracao.load()) return;
    g_fim = ok;  // acabou o vídeo (sem "Repetir"): o último quadro fica até o "Reproduzir" ser religado
    // Sem quadro nenhum (não abriu, erro no meio): o vídeo deixa de contar como papel de parede animado e a mesa
    // volta ao papel de parede estático na hora. Ajustes > Fundo mostra "Arquivo não encontrado" e ligar de novo
    // (ou escolher outro vídeo, ou "Reproduzir") tenta outra vez.
    if (!ok && !g_parar.load()) {
        g_falhou = true;
        g_ativo = false;
        AvisarParou(c.geracao, true);
    }
}

}  // namespace

namespace papelanim {

void Iniciar(HWND ctl) {
    g_ctl = ctl;
    LerAjustes();
    if (!g_habilitado || g_arquivo.empty()) { Parar(); return; }
    if (g_rodando) return;                      // já decodificando
    if (g_thread.joinable()) g_thread.join();   // a anterior terminou (fim sem "Repetir", ou erro)
    g_parar = false;
    g_falhou = false;
    g_fim = false;
    if (!g_stop) g_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!g_resume) g_resume = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!g_stop || !g_resume) return;
    ResetEvent(g_stop);
    if (g_pausa.load()) ResetEvent(g_resume); else SetEvent(g_resume);
    Config c{ g_arquivo, g_loop, g_geracao.load() };
    g_rodando = true;  // antes de subir: Iniciar não pode ver a thread nova como "terminada"
    g_thread = std::thread([c] { Trabalhar(c); });
}

void Parar() {
    UINT_PTR geracao = g_geracao.fetch_add(1) + 1;
    g_parar = true;
    if (g_stop) SetEvent(g_stop);
    if (g_resume) SetEvent(g_resume);
    if (g_thread.joinable()) g_thread.join();
    g_rodando = false;
    g_ativo = false;  // sem mesa/vídeo rodando: o fundo volta ao ritmo normal mesmo com o ajuste ligado
    if (g_stop) { CloseHandle(g_stop); g_stop = nullptr; }
    if (g_resume) { CloseHandle(g_resume); g_resume = nullptr; }
    {
        std::lock_guard<std::mutex> l(g_qMx);
        g_pub.reset(); g_bufA.reset(); g_bufB.reset();
    }
    g_postado = false;
    g_falhou = false;
    g_fim = false;
    AvisarParou(geracao);  // desligado nos Ajustes: tira o último quadro da tela
}

void AjustesMudaram() {
    std::wstring arq = shell::Setting(L"papel_animado_arquivo", L"");
    bool hab = shell::Setting(L"papel_animado", L"0") != L"0";
    bool loop = shell::Setting(L"papel_animado_loop", L"1") != L"0";
    bool pausado = shell::Setting(L"papel_animado_pausado", L"0") != L"0";
    bool pausadoAntes = (g_pausa.load() & PausaUsuario) != 0;
    DefinirPausa(PausaUsuario, pausado);
    if (hab == g_habilitado && arq == g_arquivo && loop == g_loop) {
        // a decodificação morreu (arquivo apagado, formato sem decodificador): dar play de novo tenta outra vez. E o
        // vídeo que acabou sem "Repetir" (último quadro na tela) também começa de novo no play.
        if (g_ctl && !g_rodando && hab && !pausado && !arq.empty() && (g_falhou || (g_fim && pausadoAntes))) Iniciar(g_ctl);
        return;
    }
    if (g_thread.joinable()) Parar();
    g_habilitado = hab;
    g_arquivo = arq;
    g_loop = loop;
    g_ativo = g_habilitado && !g_arquivo.empty();
    if (HWND ctl = g_ctl.load()) Iniciar(ctl);
}

void DefinirPausa(unsigned bit, bool on) {
    unsigned antes = g_pausa.load();
    unsigned depois = on ? (antes | bit) : (antes & ~bit);
    if (depois == antes) return;
    g_pausa = depois;
    if (depois == 0) {
        g_reiniciarRitmo = true;
        if (g_resume) SetEvent(g_resume);
    } else if (g_resume) {
        ResetEvent(g_resume);
    }
}

bool Ativo() { return g_ativo.load(); }
bool TemQuadro() { return QuadroAtual() != nullptr; }
bool QuadroVisto(UINT_PTR geracao) {
    if (geracao != g_geracao.load()) return false;
    g_postado = false;
    return true;
}

bool NotificacaoAtual(UINT_PTR geracao) { return geracao == g_geracao.load(); }

bool RestaurarUltimoBom(UINT_PTR geracao) {
    if (geracao != g_geracao.load() || !g_falhou) return false;
    std::wstring bom = UltimoBom();
    if (bom.empty() || !_wcsicmp(bom.c_str(), g_arquivo.c_str()) ||
        GetFileAttributesW(bom.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    Log(L"papel animado: restaurando o último vídeo funcional %ls", bom.c_str());
    shell::SetSetting(L"papel_animado_arquivo", bom);
    AjustesMudaram();
    return true;
}

void PapelEstaticoEscolhido() {
    shell::SetSetting(L"papel_animado", L"0");
    AjustesMudaram();
    {
        std::lock_guard<std::mutex> l(g_bomMx);
        g_ultimoBom.clear();
    }
    shell::SetSetting(L"papel_animado_ultimo_bom", L"");
}

void RegistrarHistorico(const std::wstring& caminho, bool video) {
    if (caminho.empty()) return;
    std::wstring novo = (video ? L"v|" : L"i|") + caminho;
    std::vector<std::wstring> hist;
    for (int i = 0; i < 8; ++i) {
        std::wstring atual = shell::Setting((L"papel_hist_" + std::to_wstring(i)).c_str(), L"");
        if (atual.empty() || !_wcsicmp(atual.c_str(), novo.c_str())) continue;
        hist.push_back(std::move(atual));
    }
    hist.insert(hist.begin(), std::move(novo));
    for (int i = 0; i < 8; ++i)
        shell::SetSetting((L"papel_hist_" + std::to_wstring(i)).c_str(), i < (int)hist.size() ? hist[i] : L"");
}

bool Desenhar(HDC dc, int dw, int dh, const RECT* parte) {
    auto q = QuadroAtual();
    if (!q || q->w <= 0 || q->h <= 0 || !dc) return false;
    RECT u = parte ? *parte : RECT{ 0, 0, dw, dh };
    u.left = std::clamp<LONG>(u.left, 0, dw);
    u.top = std::clamp<LONG>(u.top, 0, dh);
    u.right = std::clamp<LONG>(u.right, 0, dw);
    u.bottom = std::clamp<LONG>(u.bottom, 0, dh);
    if (u.right <= u.left || u.bottom <= u.top) return true;

    const double k = std::max((double)dw / q->w, (double)dh / q->h);  // cobrir
    const double ox = (dw - q->w * k) / 2, oy = (dh - q->h * k) / 2;
    int sx0 = std::clamp((int)std::floor((u.left - ox) / k), 0, q->w);
    int sy0 = std::clamp((int)std::floor((u.top - oy) / k), 0, q->h);
    int sx1 = std::clamp((int)std::ceil((u.right - ox) / k), 0, q->w);
    int sy1 = std::clamp((int)std::ceil((u.bottom - oy) / k), 0, q->h);
    if (sx1 <= sx0 || sy1 <= sy0) return true;

    int dx = (int)std::floor(ox + sx0 * k);
    int dy = (int)std::floor(oy + sy0 * k);
    int dx1 = (int)std::ceil(ox + sx1 * k);
    int dy1 = (int)std::ceil(oy + sy1 * k);
    int ddx = dx1 - dx, ddy = dy1 - dy;
    if (ddx < 1) ddx = 1;
    if (ddy < 1) ddy = 1;

    BITMAPINFO bi{};
    bi.bmiHeader = { sizeof(BITMAPINFOHEADER), q->w, -q->h, 1, 32, BI_RGB };
    SetStretchBltMode(dc, HALFTONE);
    int rows = StretchDIBits(dc, dx, dy, ddx, ddy, sx0, sy0, sx1 - sx0, sy1 - sy0, q->px.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
    return rows != 0 && rows != GDI_ERROR;
}

bool Testar(const std::wstring& caminho, std::wstring& resultado) {
    HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(com)) {
        wchar_t msg[96];
        swprintf_s(msg, L"CoInitializeEx failed (0x%08X)", (unsigned)com);
        resultado = msg;
        return false;
    }
    HRESULT mf = MFStartup(MF_VERSION, MFSTARTUP_LITE);
    if (FAILED(mf)) {
        CoUninitialize();
        wchar_t msg[96];
        swprintf_s(msg, L"Media Foundation startup failed (0x%08X)", (unsigned)mf);
        resultado = msg;
        return false;
    }

    IMFSourceReader* rd = nullptr;
    int w = 0, h = 0;
    double fps = 30;
    bool ok = false;
    std::wstring erro;
    if (!AbrirLeitor(caminho, &rd, w, h, fps, &erro)) {
        resultado = erro;
    } else {
        IMFSample* sample = nullptr;
        HRESULT hr = S_OK;
        DWORD flags = 0;
        for (int i = 0; i < 128 && !sample; i++) {
            hr = rd->ReadSample((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags, nullptr, &sample);
            if (FAILED(hr) || (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_ENDOFSTREAM))) break;
        }
        if (FAILED(hr)) {
            wchar_t msg[96];
            swprintf_s(msg, L"ReadSample failed (0x%08X)", (unsigned)hr);
            resultado = msg;
        } else if (!sample) {
            resultado = L"decoder did not produce a video frame";
        } else if (!CopiarQuadro(sample, w, h, g_geracao.load())) {
            resultado = L"decoded frame could not be published";
        } else {
            const int dw = 320, dh = 180;
            BITMAPINFO bi{};
            bi.bmiHeader = { sizeof(BITMAPINFOHEADER), dw, -dh, 1, 32, BI_RGB };
            HDC screen = GetDC(nullptr);
            void* pixels = nullptr;
            HBITMAP bitmap = screen ? CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &pixels, nullptr, 0) : nullptr;
            HDC dc = bitmap ? CreateCompatibleDC(screen) : nullptr;
            if (!dc || !pixels) {
                resultado = L"could not create the off-screen render target";
            } else {
                HGDIOBJ old = SelectObject(dc, bitmap);
                if (!old || old == HGDI_ERROR) {
                    resultado = L"could not select the off-screen bitmap";
                } else {
                    auto* out = static_cast<DWORD*>(pixels);
                    std::fill(out, out + (size_t)dw * dh, 0x00FF00FF);
                    bool rendered = Desenhar(dc, dw, dh, nullptr);
                    GdiFlush();
                    bool changed = std::any_of(out, out + (size_t)dw * dh, [](DWORD px) { return px != 0x00FF00FF; });
                    ok = rendered && changed;
                    resultado = ok ? L"OK: Media Foundation decoded and rendered an RGB32 frame" :
                        L"decoded frame was not rendered to the off-screen target";
                    SelectObject(dc, old);
                }
            }
            if (dc) DeleteDC(dc);
            if (bitmap) DeleteObject(bitmap);
            if (screen) ReleaseDC(nullptr, screen);
        }
        if (sample) sample->Release();
        rd->Release();
        if (ok) {
            wchar_t msg[80];
            swprintf_s(msg, L" (%dx%d, %.1f fps)", w, h, fps);
            resultado += msg;
        }
    }
    MFShutdown();
    CoUninitialize();
    return ok;
}

namespace {

// Sem cache: a resolução (ou o monitor principal) pode mudar com o Shell aberto, e um tamanho guardado da primeira
// chamada fazia a cor da barra e o brilho dos nomes lerem a faixa errada do quadro depois da troca.
bool TelaPrincipal(int& W, int& H) {
    POINT p{ 0, 0 };
    HMONITOR hm = MonitorFromPoint(p, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{ sizeof(mi) };
    if (!hm || !GetMonitorInfoW(hm, &mi)) return false;
    W = mi.rcMonitor.right - mi.rcMonitor.left;
    H = mi.rcMonitor.bottom - mi.rcMonitor.top;
    return W > 0 && H > 0;
}

}  // namespace

bool CorFaixa(int y0, int y1, float& r, float& g, float& b) {
    auto q = QuadroAtual();
    int W = 0, H = 0;
    if (!q || q->w <= 0 || q->h <= 0 || !TelaPrincipal(W, H)) return false;
    const double k = std::max((double)W / q->w, (double)H / q->h);
    const double oy = (H - q->h * k) / 2;
    int fy0 = std::clamp((int)std::floor((y0 - oy) / k), 0, q->h);
    int fy1 = std::clamp((int)std::ceil((y1 - oy) / k), 0, q->h);
    if (fy1 <= fy0) return false;
    double sr = 0, sg = 0, sb = 0;
    size_t n = 0;
    for (int y = fy0; y < fy1; y += 2)
        for (int x = 0; x < q->w; x += 6) {
            const BYTE* p = &q->px[((size_t)y * q->w + x) * 4];
            sb += p[0]; sg += p[1]; sr += p[2];
            n++;
        }
    if (!n) return false;
    r = (float)(sr / n / 255);
    g = (float)(sg / n / 255);
    b = (float)(sb / n / 255);
    return true;
}

bool BrilhoRegiao(int x, int y, int w, int h, float& brilho) {
    auto q = QuadroAtual();
    int W = 0, H = 0;
    if (!q || q->w <= 0 || q->h <= 0 || w <= 0 || h <= 0 || !TelaPrincipal(W, H)) return false;
    const double k = std::max((double)W / q->w, (double)H / q->h);
    const double ox = (W - q->w * k) / 2, oy = (H - q->h * k) / 2;
    int fx0 = std::clamp((int)std::floor((x - ox) / k), 0, q->w);
    int fy0 = std::clamp((int)std::floor((y - oy) / k), 0, q->h);
    int fx1 = std::clamp((int)std::ceil((x + w - ox) / k), 0, q->w);
    int fy1 = std::clamp((int)std::ceil((y + h - oy) / k), 0, q->h);
    if (fx1 <= fx0 || fy1 <= fy0) return false;
    int hist[32] = {};
    int total = 0;
    const int passoX = std::max(1, (fx1 - fx0) / 24);
    const int passoY = std::max(1, (fy1 - fy0) / 24);
    for (int yy = fy0; yy < fy1; yy += passoY)
        for (int xx = fx0; xx < fx1; xx += passoX) {
            const BYTE* p = &q->px[((size_t)yy * q->w + xx) * 4];
            float lum = (0.2126f * p[2] + 0.7152f * p[1] + 0.0722f * p[0]) / 255.f;
            hist[std::clamp((int)(lum * 32), 0, 31)]++;
            total++;
        }
    if (!total) return false;
    int meio = total / 2, acc = 0;
    for (int i = 0; i < 32; i++) {
        acc += hist[i];
        if (acc >= meio) { brilho = (i + 0.5f) / 32.f; return true; }
    }
    brilho = 0.5f;
    return true;
}

}  // namespace papelanim
