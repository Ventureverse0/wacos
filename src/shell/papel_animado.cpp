#include "papel_animado.h"
#include "papel_animado_gpu.h"
#include "shell.h"

#include <d3d11.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace {

struct Quadro {
    int w = 0, h = 0;
    std::vector<BYTE> px;  // BGRA, de cima para baixo
};

struct InfoGpu {
    int w = 0, h = 0;
    double fps = 30;
    UINT parN = 1, parD = 1;
    bool p010 = false;
    bool bt709 = true, faixaCompleta = false;
};

struct Config {
    std::wstring arquivo;
    bool loop = true;
    UINT_PTR geracao = 0;
};

// ajustes (thread da interface)
std::atomic<HWND> g_ctl{ nullptr };  // lido também pela thread do vídeo (PostMessage): atômico
bool g_habilitado = false;
bool g_reiniciarPendente = false;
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
std::atomic<int> g_stride{ 0 };  // MF_MT_DEFAULT_STRIDE do tipo atual; sinal positivo = cima primeiro
std::atomic<bool> g_gpuFalhou{ false };
std::atomic<bool> g_gpuPronto{ false };
std::atomic<bool> g_gpuFrameReady{ false };
std::atomic<LONGLONG> g_posicaoFallback{ 0 };
std::atomic<int> g_backendPublicado{ 0 };  // 1 = GPU-backed presentation, 2 = RGB32 compatibility renderer
std::vector<papelanim::MonitorGPU> g_gpuMonitores;

void DefinirEstado(const wchar_t* estado, const wchar_t* detalhe) {
    shell::SetSetting(L"papel_animado_status", estado);
    shell::SetSetting(L"papel_animado_status_detail", detalhe);
}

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

bool NotificarQuadro(UINT_PTR geracao) {
    if (geracao != g_geracao.load()) return false;
    HWND ctl = g_ctl.load();
    if (!ctl || !IsWindow(ctl) || g_postado.exchange(true)) return false;
    if (!PostMessageW(ctl, papelanim::WM_QUADRO, (WPARAM)geracao, 0)) {
        DWORD erro = GetLastError();
        g_postado = false;
        Log(L"papel animado: não foi possível notificar a mesa (erro %lu)", erro);
        return false;
    }
    return true;
}

void Publicar(std::shared_ptr<Quadro> q, UINT_PTR geracao) {
    if (geracao != g_geracao.load()) return;
    { std::lock_guard<std::mutex> l(g_qMx); g_pub = std::move(q); }
    NotificarQuadro(geracao);
}

bool PublicarGpu(IMFSample* sample, const InfoGpu& info, UINT_PTR geracao) {
    if (!sample || geracao != g_geracao.load()) return false;
    if (!papelgpu::Apresentar(sample, info.w, info.h, info.p010, info.bt709, info.faixaCompleta, info.parN, info.parD)) {
        g_gpuFalhou = true;
        return false;
    }
    if (geracao != g_geracao.load()) return false;
    if (g_backendPublicado.exchange(1) != 1)
        DefinirEstado(L"playing_gpu", L"A decoded video frame is being presented through the GPU-backed wallpaper path.");
    g_gpuFrameReady = true;
    if (!NotificarQuadro(geracao)) {
        g_gpuFrameReady = false;
        return false;
    }
    return true;
}

// A decodificação parou sem quadro (desligada, arquivo ausente/inválido ou erro): a mesa volta a desenhar o papel de
// parede estático já, sem esperar o próximo redesenho.
void AvisarParou(UINT_PTR geracao, bool falhou = false) {
    HWND ctl = g_ctl.load();
    if (ctl && IsWindow(ctl)) PostMessageW(ctl, papelanim::WM_PAROU, (WPARAM)geracao, falhou ? 1 : 0);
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
    HRESULT hrAlvoSemTaxa = E_NOTIMPL;
    HRESULT hrNativo = E_NOTIMPL;
    HRESULT hrNativoSemTaxa = E_NOTIMPL;
    if (FAILED(hrTaxa)) {
        // Alguns leitores recusam só a conversão de taxa. Tente manter a resolução limitada antes de voltar ao 4K.
        tipo->DeleteItem(MF_MT_FRAME_RATE);
        hrAlvoSemTaxa = rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, tipo);
        if (FAILED(hrAlvoSemTaxa) && (UINT64)nw * nh <= (UINT64)3840 * 2160) {
            hrNativo = MFSetAttributeSize(tipo, MF_MT_FRAME_SIZE, nw, nh);
            if (SUCCEEDED(hrNativo)) hrNativo = MFSetAttributeRatio(tipo, MF_MT_FRAME_RATE, (UINT32)std::lround(taxaSaida), 1);
            if (SUCCEEDED(hrNativo)) hrNativo = rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, tipo);
            if (FAILED(hrNativo)) {
                tipo->DeleteItem(MF_MT_FRAME_RATE);
                hrNativoSemTaxa = rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, tipo);
            }
            if (SUCCEEDED(hrNativo) || SUCCEEDED(hrNativoSemTaxa)) { w = (int)nw; h = (int)nh; }
        }
    }
    tipo->Release();
    if (FAILED(hrTaxa) && FAILED(hrAlvoSemTaxa) && FAILED(hrNativo) && FAILED(hrNativoSemTaxa)) {
        rd->Release();
        wchar_t msg[256];
        swprintf_s(msg, L"SetCurrentMediaType RGB32 falhou (alvo 0x%08X, alvo sem taxa 0x%08X, nativo 0x%08X, nativo sem taxa 0x%08X)",
            (unsigned)hrTaxa, (unsigned)hrAlvoSemTaxa, (unsigned)hrNativo, (unsigned)hrNativoSemTaxa);
        return falha(msg);
    }

    IMFMediaType* cur = nullptr;
    if (SUCCEEDED(rd->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &cur))) {
        UINT32 cw = 0, ch = 0;
        MFGetAttributeSize(cur, MF_MT_FRAME_SIZE, &cw, &ch);
        if (cw && ch) { ow = (int)cw; oh = (int)ch; } else { ow = w; oh = h; }
        UINT32 rn = 0, rd2 = 0;
        if (SUCCEEDED(MFGetAttributeRatio(cur, MF_MT_FRAME_RATE, &rn, &rd2)) && rn && rd2) fps = std::min((double)rn / rd2, 30.0);
        else fps = taxaSaida;
        UINT32 stride = 0;
        g_stride = SUCCEEDED(cur->GetUINT32(MF_MT_DEFAULT_STRIDE, &stride)) ? (LONG)stride : 0;
        if (!g_stride.load()) {
            LONG calculado = 0;
            if (SUCCEEDED(MFGetStrideForBitmapInfoHeader(MFVideoFormat_RGB32.Data1, ow, &calculado))) g_stride = calculado;
        }
        cur->Release();
    } else {
        ow = w; oh = h; fps = taxaSaida;
    }
    if (ow <= 0 || oh <= 0) { rd->Release(); return false; }
    *out = rd;
    return true;
}

bool AbrirLeitorGpu(const std::wstring& path, IMFDXGIDeviceManager* gerenciador, IMFSourceReader** out,
                    InfoGpu& info, std::wstring* erro = nullptr) {
    *out = nullptr;
    auto falha = [&](const wchar_t* motivo, HRESULT hr = S_OK) {
        if (erro) {
            if (FAILED(hr)) {
                wchar_t msg[160];
                swprintf_s(msg, L"%ls (0x%08X)", motivo, (unsigned)hr);
                *erro = msg;
            } else *erro = motivo;
        }
        return false;
    };
    if (!gerenciador || path.empty() || GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES)
        return falha(L"arquivo ou gerenciador D3D indisponível");

    IMFAttributes* attr = nullptr;
    HRESULT hr = MFCreateAttributes(&attr, 4);
    if (FAILED(hr)) return falha(L"MFCreateAttributes falhou", hr);
    attr->SetUnknown(MF_SOURCE_READER_D3D_MANAGER, gerenciador);
    attr->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
    attr->SetUINT32(MF_SOURCE_READER_DISABLE_DXVA, FALSE);
    attr->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, FALSE);

    IMFSourceReader* rd = nullptr;
    hr = MFCreateSourceReaderFromURL(path.c_str(), attr, &rd);
    attr->Release();
    if (FAILED(hr) || !rd) return falha(L"Source Reader D3D não abriu", hr);
    rd->SetStreamSelection((DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
    hr = rd->SetStreamSelection((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);
    if (FAILED(hr)) { rd->Release(); return falha(L"seleção do fluxo de vídeo falhou", hr); }

    IMFMediaType* nativo = nullptr;
    hr = rd->GetNativeMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &nativo);
    if (FAILED(hr) || !nativo) { rd->Release(); return falha(L"tipo nativo de vídeo indisponível", hr); }

    UINT32 w = 0, h = 0, num = 0, den = 0, parN = 1, parD = 1;
    MFGetAttributeSize(nativo, MF_MT_FRAME_SIZE, &w, &h);
    MFGetAttributeRatio(nativo, MF_MT_FRAME_RATE, &num, &den);
    if (SUCCEEDED(MFGetAttributeRatio(nativo, MF_MT_PIXEL_ASPECT_RATIO, &parN, &parD)) && parN && parD) {
        info.parN = parN; info.parD = parD;
    }
    UINT32 interlace = MFVideoInterlace_Unknown, matrix = MFVideoTransferMatrix_Unknown, rotation = MFVideoRotationFormat_0;
    UINT32 nominal = MFNominalRange_Unknown, transfer = MFVideoTransFunc_Unknown, primaries = MFVideoPrimaries_Unknown;
    nativo->GetUINT32(MF_MT_INTERLACE_MODE, &interlace);
    nativo->GetUINT32(MF_MT_YUV_MATRIX, &matrix);
    nativo->GetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, &nominal);
    nativo->GetUINT32(MF_MT_TRANSFER_FUNCTION, &transfer);
    nativo->GetUINT32(MF_MT_VIDEO_PRIMARIES, &primaries);
    nativo->GetUINT32(MF_MT_VIDEO_ROTATION, &rotation);
    nativo->Release();

    if (!w || !h || (w | h) & 1 || (UINT64)w * h > (UINT64)3840 * 2160) {
        rd->Release(); return falha(L"dimensões fora do caminho NV12 da GPU");
    }
    if (interlace != MFVideoInterlace_Unknown && interlace != MFVideoInterlace_Progressive) {
        rd->Release(); return falha(L"vídeo entrelaçado: usando o renderizador compatível");
    }
    if (rotation != MFVideoRotationFormat_0) {
        rd->Release(); return falha(L"vídeo rotacionado: usando o renderizador compatível");
    }
    if (matrix != MFVideoTransferMatrix_Unknown && matrix != MFVideoTransferMatrix_BT709 && matrix != MFVideoTransferMatrix_BT601) {
        rd->Release(); return falha(L"matriz de cor não suportada pela conversão NV12");
    }
    if (nominal != MFNominalRange_Unknown && nominal != MFNominalRange_0_255 && nominal != MFNominalRange_16_235) {
        rd->Release(); return falha(L"faixa de cor não suportada pela conversão NV12");
    }
    if (transfer != MFVideoTransFunc_Unknown && transfer != MFVideoTransFunc_709 &&
        transfer != MFVideoTransFunc_22 && transfer != MFVideoTransFunc_sRGB) {
        rd->Release(); return falha(L"transferência HDR ou não padrão: usando o renderizador compatível");
    }
    if (primaries != MFVideoPrimaries_Unknown && primaries != MFVideoPrimaries_BT709 &&
        primaries != MFVideoPrimaries_SMPTE170M && primaries != MFVideoPrimaries_BT470_2_SysBG) {
        rd->Release(); return falha(L"primárias de cor não suportadas pela conversão NV12");
    }

    GUID formatos[] = { MFVideoFormat_NV12, MFVideoFormat_P010 };
    HRESULT negociacao = MF_E_INVALIDMEDIATYPE;
    for (GUID formato : formatos) {
        IMFMediaType* tipo = nullptr;
        hr = MFCreateMediaType(&tipo);
        if (FAILED(hr)) { rd->Release(); return falha(L"MFCreateMediaType falhou", hr); }
        tipo->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        tipo->SetGUID(MF_MT_SUBTYPE, formato);
        MFSetAttributeSize(tipo, MF_MT_FRAME_SIZE, w, h);
        MFSetAttributeRatio(tipo, MF_MT_FRAME_RATE, num ? num : 30, den ? den : 1);
        MFSetAttributeRatio(tipo, MF_MT_PIXEL_ASPECT_RATIO, info.parN, info.parD);
        tipo->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        hr = rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, tipo);
        tipo->Release();
        if (SUCCEEDED(hr)) { negociacao = hr; break; }
        negociacao = hr;
    }
    if (FAILED(negociacao)) { rd->Release(); return falha(L"Source Reader não negociou NV12/P010 DXGI", negociacao); }

    IMFMediaType* atual = nullptr;
    hr = rd->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &atual);
    if (FAILED(hr) || !atual) { rd->Release(); return falha(L"não foi possível confirmar o tipo NV12", hr); }
    GUID subtype{};
    UINT32 cw = 0, ch = 0;
    atual->GetGUID(MF_MT_SUBTYPE, &subtype);
    MFGetAttributeSize(atual, MF_MT_FRAME_SIZE, &cw, &ch);
    if ((subtype != MFVideoFormat_NV12 && subtype != MFVideoFormat_P010) || !cw || !ch || (cw | ch) & 1) {
        atual->Release(); rd->Release(); return falha(L"Source Reader retornou formato GPU incompatível");
    }
    info.w = (int)cw; info.h = (int)ch;
    info.p010 = subtype == MFVideoFormat_P010;
    info.fps = (num && den) ? std::min((double)num / den, 30.0) : 30.0;
    info.bt709 = matrix == MFVideoTransferMatrix_BT709 ||
        (matrix == MFVideoTransferMatrix_Unknown && primaries != MFVideoPrimaries_SMPTE170M &&
         primaries != MFVideoPrimaries_BT470_2_SysBG);
    info.faixaCompleta = nominal == MFNominalRange_0_255;
    UINT32 atualParN = 0, atualParD = 0;
    if (SUCCEEDED(MFGetAttributeRatio(atual, MF_MT_PIXEL_ASPECT_RATIO, &atualParN, &atualParD)) && atualParN && atualParD) {
        info.parN = atualParN; info.parD = atualParD;
    }
    atual->Release();
    *out = rd;
    return true;
}

bool QuadroGpuValido(IMFSample* sample, int w, int h, bool p010) {
    if (!sample) return false;
    IMFMediaBuffer* buffer = nullptr;
    if (FAILED(sample->GetBufferByIndex(0, &buffer)) || !buffer) return false;
    IMFDXGIBuffer* dxgi = nullptr;
    HRESULT hr = buffer->QueryInterface(IID_PPV_ARGS(&dxgi));
    buffer->Release();
    if (FAILED(hr) || !dxgi) return false;
    ID3D11Texture2D* textura = nullptr;
    hr = dxgi->GetResource(IID_PPV_ARGS(&textura));
    dxgi->Release();
    if (FAILED(hr) || !textura) return false;
    D3D11_TEXTURE2D_DESC desc{};
    textura->GetDesc(&desc);
    textura->Release();
    return desc.Format == (p010 ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12) &&
        desc.Width >= (UINT)w && desc.Height >= (UINT)h;
}

bool CopiarLinhas(const BYTE* topo, LONG stride, int w, int h, BYTE* destino) {
    if (!topo || !destino || w <= 0 || h <= 0 || !stride || stride == (std::numeric_limits<LONG>::min)()) return false;
    const size_t linha = (size_t)w * 4;
    const size_t pitch = (size_t)(stride < 0 ? -(int64_t)stride : stride);
    if (pitch < linha || pitch > (size_t)(std::numeric_limits<std::ptrdiff_t>::max)() / (size_t)h) return false;
    if (stride > 0 && pitch == linha) {
        memcpy(destino, topo, linha * (size_t)h);
        return true;
    }
    for (int y = 0; y < h; y++)
        memcpy(destino + (size_t)y * linha, topo + (std::ptrdiff_t)y * stride, linha);
    return true;
}

bool CopiarBufferContiguo(const BYTE* dados, LONG stride, int w, int h, BYTE* destino) {
    if (!dados || !stride || stride == (std::numeric_limits<LONG>::min)() || w <= 0 || h <= 0) return false;
    const size_t pitch = (size_t)(stride < 0 ? -(int64_t)stride : stride);
    if (pitch < (size_t)w * 4 || pitch > SIZE_MAX / (size_t)h) return false;
    const BYTE* topo = stride < 0 ? dados + pitch * (h - 1) : dados;
    return CopiarLinhas(topo, stride, w, h, destino);
}

bool TestarOrientacaoLinhas() {
    const BYTE topoPrimeiro[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    const BYTE baixoPrimeiro[8] = { 5, 6, 7, 8, 1, 2, 3, 4 };
    BYTE destino[8] = {};
    return CopiarBufferContiguo(topoPrimeiro, 4, 1, 2, destino) &&
        memcmp(destino, topoPrimeiro, sizeof(destino)) == 0 &&
        CopiarBufferContiguo(baixoPrimeiro, -4, 1, 2, destino) &&
        memcmp(destino, topoPrimeiro, sizeof(destino)) == 0;
}

bool CopiarQuadro(IMFSample* sample, int w, int h, UINT_PTR geracao) {
    IMFMediaBuffer* buf = nullptr;
    DWORD count = 0;
    HRESULT hr = sample->GetBufferCount(&count);
    if (SUCCEEDED(hr) && count == 1) hr = sample->GetBufferByIndex(0, &buf);
    else hr = E_INVALIDARG;
    if (FAILED(hr) || !buf) {
        if (buf) { buf->Release(); buf = nullptr; }
        if (FAILED(sample->ConvertToContiguousBuffer(&buf)) || !buf) return false;
    }

    auto q = Reservar(w, h);
    if (!q) { buf->Release(); return false; }

    IMF2DBuffer* buf2d = nullptr;
    if (SUCCEEDED(buf->QueryInterface(IID_PPV_ARGS(&buf2d)))) {
        BYTE* scanline0 = nullptr;
        LONG pitch = 0;
        if (SUCCEEDED(buf2d->Lock2D(&scanline0, &pitch))) {
            bool copiado = CopiarLinhas(scanline0, pitch, w, h, q->px.data());
            HRESULT unlock = buf2d->Unlock2D();
            if (FAILED(unlock)) Log(L"papel animado: IMF2DBuffer::Unlock2D falhou (0x%08X)", (unsigned)unlock);
            buf2d->Release();
            buf->Release();
            if (copiado) Publicar(std::move(q), geracao);
            return copiado && geracao == g_geracao.load();
        }
        buf2d->Release();
    }

    BYTE* dados = nullptr; DWORD maxLen = 0, cur = 0;
    if (FAILED(buf->Lock(&dados, &maxLen, &cur)) || !dados) { buf->Release(); return false; }
    LONG stride = g_stride.load();
    if (!stride && FAILED(MFGetStrideForBitmapInfoHeader(MFVideoFormat_RGB32.Data1, (UINT)w, &stride))) stride = w * 4;
    const uint64_t pitch = stride < 0 ? (uint64_t)(-(int64_t)stride) : (uint64_t)stride;
    const uint64_t precisa = pitch * (uint64_t)h;
    bool copiado = false;
    if (pitch >= (uint64_t)w * 4 && precisa <= maxLen && precisa <= cur) {
        copiado = CopiarBufferContiguo(dados, stride, w, h, q->px.data());
        if (copiado) Publicar(std::move(q), geracao);
    }
    HRESULT unlock = buf->Unlock();
    if (FAILED(unlock)) Log(L"papel animado: IMFMediaBuffer::Unlock falhou (0x%08X)", (unsigned)unlock);
    buf->Release();
    return copiado && geracao == g_geracao.load();
}

// true: acabou normalmente (fim do vídeo sem "Repetir", que deixa o último quadro). false: pausa pedida ou erro.
bool Decodificar(IMFSourceReader*& rd, const std::wstring& arquivo, int& w, int& h, double& fps, bool loop, UINT_PTR geracao) {
    LONGLONG baseTs = -1, ultimoTs = -1, ultimoQuadro = -1;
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
        if (g_reiniciarRitmo.exchange(false)) baseTs = ultimoTs = ultimoQuadro = -1;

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
                    baseTs = ultimoTs = ultimoQuadro = -1;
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
            baseTs = ultimoTs = ultimoQuadro = -1;
            continue;
        }
        if (flags & MF_SOURCE_READERF_ERROR) {
            if (sample) sample->Release();
            Log(L"papel animado: erro no fluxo do vídeo");
            return false;
        }
        if (!sample) continue;  // tique do fluxo, sem quadro

        // Alguns leitores entregam carimbos zerados: sintetiza uma linha do tempo monotônica.
        if (ts <= 0) ts = (ultimoTs >= 0 ? ultimoTs : 0) + (LONGLONG)(10000000.0 / std::max(1.0, fps));
        const bool novoRitmo = baseTs < 0 || ts < baseTs;
        if (novoRitmo) { baseTs = ts; baseTick = GetTickCount(); ultimoQuadro = -1; }
        ultimoTs = ts;
        if (!novoRitmo) {
            double alvo = (double)(ts - baseTs) / 10000.0;
            double agora = (double)(GetTickCount() - baseTick);
            if (alvo > agora + 1) {
                DWORD ms = (DWORD)std::min(alvo - agora, 1000.0);
                if (WaitForSingleObject(g_stop, ms) == WAIT_OBJECT_0) { sample->Release(); return false; }
                if (g_pausa.load()) { baseTs = ultimoTs = ultimoQuadro = -1; sample->Release(); continue; }  // pausou: descarta e retoma o ritmo
                agora = (double)(GetTickCount() - baseTick);
            }
            if (agora - alvo > std::max(50.0, 2000.0 / std::max(1.0, fps))) {
                // Reanchor instead of discarding every late frame when decoding remains slower than real time.
                baseTs = ts;
                baseTick = GetTickCount();
            }
        }
        const LONGLONG intervaloMinimo = 10000000 / 30;
        if (ultimoQuadro >= 0 && ts >= ultimoQuadro && ts - ultimoQuadro < intervaloMinimo) {
            sample->Release();
            continue;
        }
        HWND ctl = g_ctl.load();
        if (ctl && g_postado.load()) {
            sample->Release();
            continue;
        }
        if (CopiarQuadro(sample, w, h, geracao)) {
            if (g_backendPublicado.exchange(2) != 2)
                DefinirEstado(L"playing_cpu", L"Playing with the CPU compatibility renderer; the GPU path was unavailable for this video or device.");
            quadroDesdeVolta = true;
            reabriuSemQuadro = false;
            ultimoQuadro = ts;
        }
        sample->Release();
    }
    return true;
}

double RelogioMs() {
    static LARGE_INTEGER frequencia{};
    if (!frequencia.QuadPart) QueryPerformanceFrequency(&frequencia);
    LARGE_INTEGER agora{};
    QueryPerformanceCounter(&agora);
    return frequencia.QuadPart ? 1000.0 * (double)agora.QuadPart / frequencia.QuadPart : (double)GetTickCount64();
}

bool DecodificarGpu(IMFSourceReader*& rd, IMFDXGIDeviceManager* gerenciador, const std::wstring& arquivo,
                    InfoGpu& info, bool loop, UINT_PTR geracao) {
    LONGLONG baseTs = -1, ultimoTs = -1, ultimoQuadro = -1;
    double baseClock = 0;
    bool quadroDesdeVolta = false, reabriuSemQuadro = false, confirmouArquivo = false;
    auto confirmarArquivo = [&] {
        if (confirmouArquivo) return;
        GuardarUltimoBom(arquivo);
        papelanim::RegistrarHistorico(arquivo, true);
        confirmouArquivo = true;
    };

    for (;;) {
        if (!EsperarAndar() || g_gpuFalhou.load()) return false;
        if (g_reiniciarRitmo.exchange(false)) baseTs = ultimoTs = ultimoQuadro = -1;
        if (g_postado.load()) {
            if (WaitForSingleObject(g_stop, 1) == WAIT_OBJECT_0) return false;
            continue;
        }

        DWORD idx = 0, flags = 0;
        LONGLONG ts = 0;
        IMFSample* sample = nullptr;
        HRESULT hr = rd->ReadSample((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &idx, &flags, &ts, &sample);
        if (FAILED(hr)) {
            Log(L"papel animado GPU: ReadSample falhou (0x%08X)", (unsigned)hr);
            return false;
        }
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
            if (sample) sample->Release();
            if (!loop) {
                if (!quadroDesdeVolta) return false;
                confirmarArquivo();
                return true;
            }
            if (quadroDesdeVolta) {
                PROPVARIANT inicio{}; inicio.vt = VT_EMPTY;
                HRESULT seek = rd->SetCurrentPosition(GUID_NULL, inicio);
                if (SUCCEEDED(seek)) {
                    confirmarArquivo();
                    quadroDesdeVolta = false;
                    g_posicaoFallback = 0;
                    baseTs = ultimoTs = ultimoQuadro = -1;
                    continue;
                }
                Log(L"papel animado GPU: busca ao início falhou (0x%08X); reabrindo o vídeo", (unsigned)seek);
            }
            if (reabriuSemQuadro) return false;
            rd->Release(); rd = nullptr;
            std::wstring erro;
            if (!AbrirLeitorGpu(arquivo, gerenciador, &rd, info, &erro)) {
                Log(L"papel animado GPU: não foi possível repetir: %ls", erro.c_str());
                return false;
            }
            reabriuSemQuadro = true;
            g_posicaoFallback = 0;
            baseTs = ultimoTs = ultimoQuadro = -1;
            continue;
        }
        if (flags & MF_SOURCE_READERF_ERROR) {
            if (sample) sample->Release();
            Log(L"papel animado GPU: erro no fluxo do vídeo");
            return false;
        }
        if (!sample) continue;
        if (ts > 0) g_posicaoFallback = ts;
        if (!QuadroGpuValido(sample, info.w, info.h, info.p010)) {
            sample->Release();
            Log(L"papel animado GPU: quadro não veio em textura NV12 DXGI");
            return false;
        }

        if (ts <= 0) ts = (ultimoTs >= 0 ? ultimoTs : 0) + (LONGLONG)(10000000.0 / std::max(1.0, info.fps));
        g_posicaoFallback = ts;
        const bool novoRitmo = baseTs < 0 || ts < baseTs;
        if (novoRitmo) { baseTs = ts; baseClock = RelogioMs(); ultimoQuadro = -1; }
        ultimoTs = ts;
        if (!novoRitmo) {
            const double alvo = (double)(ts - baseTs) / 10000.0;
            double decorrido = RelogioMs() - baseClock;
            if (alvo > decorrido + 1) {
                DWORD espera = (DWORD)std::clamp(alvo - decorrido, 1.0, 1000.0);
                if (WaitForSingleObject(g_stop, espera) == WAIT_OBJECT_0) { sample->Release(); return false; }
                if (g_pausa.load()) { baseTs = ultimoTs = ultimoQuadro = -1; sample->Release(); continue; }
                decorrido = RelogioMs() - baseClock;
            }
            if (decorrido - alvo > std::max(50.0, 2000.0 / std::max(1.0, info.fps))) {
                baseTs = ts;
                baseClock = RelogioMs();
            }
        }
        constexpr LONGLONG intervaloMinimo = 10000000 / 30;
        if (ultimoQuadro >= 0 && ts >= ultimoQuadro && ts - ultimoQuadro < intervaloMinimo) {
            sample->Release();
            continue;
        }
        bool publicado = PublicarGpu(sample, info, geracao);
        sample->Release();
        if (!publicado) return false;
        quadroDesdeVolta = true;
        reabriuSemQuadro = false;
        ultimoQuadro = ts;
    }
}

void Trabalhar(Config c) {
    if (!SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL))
        Log(L"papel animado: não foi possível reduzir a prioridade da thread (%lu)", GetLastError());
    bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    HRESULT mf = MFStartup(MF_VERSION, MFSTARTUP_LITE);
    bool ok = false;
    if (FAILED(mf)) {
        Log(L"papel animado: Media Foundation não iniciou (0x%08X)", (unsigned)mf);
    } else {
        g_posicaoFallback = 0;
        bool iniciouGpu = false;
        IMFDXGIDeviceManager* gerenciador = nullptr;
        if (g_gpuPronto && SUCCEEDED(papelgpu::CriarGerenciador(&gerenciador)) && gerenciador) {
            IMFSourceReader* rdGpu = nullptr;
            InfoGpu info{};
            std::wstring erro;
            if (AbrirLeitorGpu(c.arquivo, gerenciador, &rdGpu, info, &erro)) {
                iniciouGpu = true;
                Log(L"papel animado: GPU %ls (%ls, %dx%d, até %.1f q/s)", info.p010 ? L"P010" : L"NV12", c.arquivo.c_str(), info.w, info.h, info.fps);
                ok = DecodificarGpu(rdGpu, gerenciador, c.arquivo, info, c.loop, c.geracao);
                if (rdGpu) rdGpu->Release();
            } else {
                Log(L"papel animado: caminho GPU indisponível (%ls); tentando RGB32", erro.c_str());
            }
            gerenciador->Release();
        }

        if (!ok && !g_parar.load()) {
            if (iniciouGpu) {
                Log(L"papel animado: o caminho GPU falhou; voltando ao renderizador RGB32");
            }
            g_gpuFalhou = false;
            IMFSourceReader* rd = nullptr;
            int w = 0, h = 0;
            double fps = 30;
            std::wstring erro;
            if (AbrirLeitor(c.arquivo, &rd, w, h, fps, &erro)) {
                LONGLONG posicao = g_posicaoFallback.load();
                if (posicao > 0) {
                    PROPVARIANT destino{}; destino.vt = VT_I8; destino.hVal.QuadPart = posicao;
                    HRESULT seek = rd->SetCurrentPosition(GUID_NULL, destino);
                    if (FAILED(seek)) Log(L"papel animado: não preservou a posição ao voltar ao RGB32 (0x%08X)", (unsigned)seek);
                }
                Log(L"papel animado RGB32: %ls (%dx%d, %.1f q/s)", c.arquivo.c_str(), w, h, fps);
                ok = Decodificar(rd, c.arquivo, w, h, fps, c.loop, c.geracao);
                if (rd) rd->Release();
            } else {
                Log(L"papel animado: não abriu o vídeo (%ls); papel de parede estático", erro.c_str());
            }
        }
        MFShutdown();
    }
    if (com) CoUninitialize();
    g_rodando = false;
    if (c.geracao == g_geracao.load()) {
        g_fim = ok;  // acabou o vídeo (sem "Repetir"): o último quadro fica até o "Reproduzir" ser religado
        // Sem quadro nenhum (não abriu, erro no meio): o vídeo deixa de contar como papel de parede animado e a mesa
        // volta ao papel de parede estático na hora. Ajustes > Fundo mostra "Arquivo não encontrado" e ligar de novo
        // (ou escolher outro vídeo, ou "Reproduzir") tenta outra vez.
        if (!ok && !g_parar.load()) {
            g_falhou = true;
            g_ativo = false;
            DefinirEstado(L"failed", L"Playback failed. The native renderer stopped; Windows or an external desktop background remains active.");
            AvisarParou(c.geracao, true);
        } else if (ok && g_fim && !g_parar.load()) {
            DefinirEstado(L"finished", L"Playback reached the end of the video. The last decoded frame remains visible.");
        }
    }
    if (HWND ctl = g_ctl.load(); ctl && IsWindow(ctl)) PostMessageW(ctl, papelanim::WM_TRABALHO_TERMINOU, (WPARAM)c.geracao, 0);
}

}  // namespace

namespace papelanim {

void Iniciar(HWND ctl, const MonitorGPU* monitores, size_t quantidade) {
    g_ctl = ctl;
    if (monitores && quantidade) {
        try { g_gpuMonitores.assign(monitores, monitores + quantidade); }
        catch (...) { g_gpuMonitores.clear(); g_gpuPronto = false; Log(L"papel animado: sem memória para a lista de monitores GPU; usando RGB32"); }
    }
    LerAjustes();
    if (!g_habilitado || g_arquivo.empty()) {
        DefinirEstado(L"off", L"The native live wallpaper engine is off; Windows or an external wallpaper may be active.");
        Parar(); EncerrarGPU(); return;
    }
    if (g_rodando) {
        if (g_parar) g_reiniciarPendente = true;
        return;
    }
    if (g_thread.joinable()) {
        g_thread.join();  // a thread terminou; recolhe antes de iniciar outra
        if (g_stop) { CloseHandle(g_stop); g_stop = nullptr; }
        if (g_resume) { CloseHandle(g_resume); g_resume = nullptr; }
    }
    if (!g_gpuMonitores.empty()) {
        try {
            std::vector<papelgpu::Monitor> monGpu;
            monGpu.reserve(g_gpuMonitores.size());
            for (const auto& m : g_gpuMonitores) monGpu.push_back({ m.mesa, m.ret });
            g_gpuPronto = papelgpu::Preparar(monGpu.data(), monGpu.size());
        } catch (...) {
            papelgpu::Encerrar();
            g_gpuPronto = false;
        }
        if (!g_gpuPronto) Log(L"papel animado: D3D11/DirectComposition indisponível; usando RGB32");
    }
    g_parar = false;
    g_falhou = false;
    g_fim = false;
    g_gpuFalhou = false;
    g_backendPublicado = 0;
    DefinirEstado(g_pausa.load() ? L"paused" : L"loading",
                  g_pausa.load() ? L"The selected video is paused." : L"The selected video is opening; playback continues on a worker thread.");
    if (!g_stop) g_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!g_resume) g_resume = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!g_stop || !g_resume) {
        if (g_stop) { CloseHandle(g_stop); g_stop = nullptr; }
        if (g_resume) { CloseHandle(g_resume); g_resume = nullptr; }
        g_ativo = false;
        g_falhou = true;
        DefinirEstado(L"failed", L"WacOS could not create the wallpaper decoder's synchronization events.");
        Log(L"papel animado: não foi possível criar os eventos do decodificador");
        AvisarParou(g_geracao.load(), true);
        return;
    }
    ResetEvent(g_stop);
    if (g_pausa.load()) ResetEvent(g_resume); else SetEvent(g_resume);
    Config c{ g_arquivo, g_loop, g_geracao.load() };
    g_rodando = true;  // antes de subir: Iniciar não pode ver a thread nova como "terminada"
    try { g_thread = std::thread([c] { Trabalhar(c); }); }
    catch (...) {
        g_rodando = false;
        g_ativo = false;
        g_falhou = true;
        DefinirEstado(L"failed", L"WacOS could not start the wallpaper decoder thread.");
        if (g_stop) { CloseHandle(g_stop); g_stop = nullptr; }
        if (g_resume) { CloseHandle(g_resume); g_resume = nullptr; }
        Log(L"papel animado: não foi possível iniciar a thread do decodificador");
        AvisarParou(c.geracao, true);
    }
}

void Parar() {
    UINT_PTR geracao = g_geracao.fetch_add(1) + 1;
    g_parar = true;
    g_reiniciarPendente = false;
    if (g_stop) SetEvent(g_stop);
    if (g_resume) SetEvent(g_resume);
    g_ativo = false;  // sem mesa/vídeo rodando: o fundo volta ao ritmo normal mesmo com o ajuste ligado
    {
        std::lock_guard<std::mutex> l(g_qMx);
        g_pub.reset(); g_bufA.reset(); g_bufB.reset();
    }
    g_gpuFrameReady = false;
    papelgpu::Mostrar(false);
    g_postado = false;
    g_falhou = false;
    g_fim = false;
    g_gpuFalhou = false;
    if (!g_rodando && g_thread.joinable()) {
        g_thread.join();
        if (g_stop) { CloseHandle(g_stop); g_stop = nullptr; }
        if (g_resume) { CloseHandle(g_resume); g_resume = nullptr; }
    }
    AvisarParou(geracao);  // desligado nos Ajustes: tira o último quadro da tela
}

void TrabalhoTerminado() {
    if (g_rodando) return;
    if (g_thread.joinable()) g_thread.join();
    if (g_stop) { CloseHandle(g_stop); g_stop = nullptr; }
    if (g_resume) { CloseHandle(g_resume); g_resume = nullptr; }
    if (g_reiniciarPendente && g_ctl && g_habilitado && !g_arquivo.empty()) {
        g_reiniciarPendente = false;
        Iniciar(g_ctl.load());
    }
}

void AguardarEncerramento() {
    bool recebeuQuit = false;
    int codigoQuit = 0;
    while (g_thread.joinable()) {
        HANDLE thread = g_thread.native_handle();
        if (WaitForSingleObject(thread, 0) == WAIT_OBJECT_0) break;
        DWORD wait = MsgWaitForMultipleObjectsEx(1, &thread, 100, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (wait != WAIT_OBJECT_0 + 1) continue;
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { recebeuQuit = true; codigoQuit = (int)msg.wParam; }
            else { TranslateMessage(&msg); DispatchMessageW(&msg); }
        }
    }
    if (g_thread.joinable()) g_thread.join();
    if (g_stop) { CloseHandle(g_stop); g_stop = nullptr; }
    if (g_resume) { CloseHandle(g_resume); g_resume = nullptr; }
    if (recebeuQuit) PostQuitMessage(codigoQuit);
}

void EncerrarGPU() {
    papelgpu::Encerrar();
    g_gpuPronto = false;
    g_gpuMonitores.clear();
    g_gpuFrameReady = false;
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
    if (g_ativo.load()) {
        if (depois) DefinirEstado(L"paused", L"Wallpaper playback is paused by a playback setting or shell state.");
        else if (g_backendPublicado == 1) DefinirEstado(L"playing_gpu", L"A decoded video frame is being presented through the GPU-backed wallpaper path.");
        else if (g_backendPublicado == 2) DefinirEstado(L"playing_cpu", L"Playing with the CPU compatibility renderer.");
        else DefinirEstado(L"loading", L"The selected video is opening; playback continues on a worker thread.");
    }
    if (depois == 0) {
        g_reiniciarRitmo = true;
        if (g_resume) SetEvent(g_resume);
    } else if (g_resume) {
        ResetEvent(g_resume);
    }
}

bool Ativo() { return g_ativo.load(); }
bool TemQuadro() { return QuadroAtual() != nullptr; }
bool QuadroGPU() { return g_gpuFrameReady.exchange(false); }
HWND JanelaGPU(HWND mesa) { return papelgpu::Janela(mesa); }
void MostrarGPU(bool visivel) { papelgpu::Mostrar(visivel); }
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
    if (!TestarOrientacaoLinhas()) {
        resultado = L"internal video row-orientation test failed";
        return false;
    }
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
