#include "papel_animado_gpu.h"
#include "shell.h"
#include "papel_animado.h"

#include <d3d11_4.h>
#include <dxgi1_2.h>
#include <dcomp.h>
#include <mfapi.h>
#include <mfidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <mutex>
#include <vector>

namespace {

using Microsoft::WRL::ComPtr;
constexpr wchar_t GPU_WALL_CLASS[] = L"WacOSNativeGpuWallpaper";

struct Alvo {
    HWND mesa = nullptr;
    HWND janela = nullptr;
    RECT ret{};
    ComPtr<IDXGISwapChain1> troca;
    ComPtr<IDCompositionTarget> alvo;
    ComPtr<IDCompositionVisual> visual;
    ComPtr<ID3D11VideoProcessorEnumerator> enumerador;
    ComPtr<ID3D11VideoProcessor> processador;
    DXGI_FORMAT fonteFormat = DXGI_FORMAT_UNKNOWN;
    int fonteW = 0, fonteH = 0;
};

std::vector<Alvo> g_alvos;
std::mutex g_mx;
ComPtr<ID3D11Device> g_dispositivo;
ComPtr<ID3D11DeviceContext> g_contexto;
ComPtr<ID3D11VideoDevice> g_video;
ComPtr<ID3D11VideoContext> g_videoContexto;
ComPtr<ID3D11Multithread> g_multithread;
ComPtr<IDCompositionDevice> g_composicao;

LRESULT CALLBACK WallpaperProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (m == WM_NCHITTEST) return HTTRANSPARENT;
    return DefWindowProcW(h, m, w, l);
}

bool RegistrarClasse() {
    WNDCLASSW wc{};
    wc.lpfnWndProc = WallpaperProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = GPU_WALL_CLASS;
    if (RegisterClassW(&wc)) return true;
    return GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}

bool CriarAlvo(const papelgpu::Monitor& mon, Alvo& out) {
    const int w = mon.ret.right - mon.ret.left, h = mon.ret.bottom - mon.ret.top;
    if (!mon.mesa || w <= 0 || h <= 0) return false;

    out.mesa = mon.mesa;
    out.ret = mon.ret;
    out.janela = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP,
        GPU_WALL_CLASS, L"", WS_POPUP, mon.ret.left, mon.ret.top, w, h,
        nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!out.janela) return false;

    IDXGIFactory2* factoryRaw = nullptr;
    HRESULT hr = CreateDXGIFactory2(0, IID_PPV_ARGS(&factoryRaw));
    ComPtr<IDXGIFactory2> factory;
    factory.Attach(factoryRaw);
    if (FAILED(hr) || !factory) return false;

    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = (UINT)w;
    desc.Height = (UINT)h;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    if (FAILED(factory->CreateSwapChainForComposition(g_dispositivo.Get(), &desc, nullptr, &out.troca))) return false;
    if (FAILED(g_composicao->CreateTargetForHwnd(out.janela, FALSE, &out.alvo))) return false;
    if (FAILED(g_composicao->CreateVisual(&out.visual))) return false;
    if (FAILED(out.visual->SetContent(out.troca.Get()))) return false;
    if (FAILED(out.alvo->SetRoot(out.visual.Get()))) return false;
    return true;
}

bool PrepararProcessador(Alvo& alvo, int fonteW, int fonteH, DXGI_FORMAT fonteFormat) {
    if (alvo.processador && alvo.fonteW == fonteW && alvo.fonteH == fonteH && alvo.fonteFormat == fonteFormat) return true;
    alvo.processador.Reset();
    alvo.enumerador.Reset();

    const UINT largura = (UINT)(alvo.ret.right - alvo.ret.left);
    const UINT altura = (UINT)(alvo.ret.bottom - alvo.ret.top);
    D3D11_VIDEO_PROCESSOR_CONTENT_DESC desc{};
    desc.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
    desc.InputFrameRate = { 30, 1 };
    desc.InputWidth = (UINT)fonteW;
    desc.InputHeight = (UINT)fonteH;
    desc.OutputFrameRate = { 30, 1 };
    desc.OutputWidth = largura;
    desc.OutputHeight = altura;
    desc.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
    if (FAILED(g_video->CreateVideoProcessorEnumerator(&desc, &alvo.enumerador))) return false;

    UINT suporte = 0;
    if (FAILED(alvo.enumerador->CheckVideoProcessorFormat(fonteFormat, &suporte)) ||
        !(suporte & D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_INPUT)) return false;
    suporte = 0;
    if (FAILED(alvo.enumerador->CheckVideoProcessorFormat(DXGI_FORMAT_B8G8R8A8_UNORM, &suporte)) ||
        !(suporte & D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_OUTPUT)) return false;
    if (FAILED(g_video->CreateVideoProcessor(alvo.enumerador.Get(), 0, &alvo.processador))) return false;

    alvo.fonteW = fonteW;
    alvo.fonteH = fonteH;
    alvo.fonteFormat = fonteFormat;
    return true;
}

void Recorte(int w, int h, int dw, int dh, UINT parN, UINT parD, RECT& r) {
    const double aspectVideo = (double)w * (parN ? parN : 1) / ((double)h * (parD ? parD : 1));
    const double aspectTela = (double)dw / dh;
    r = { 0, 0, w, h };
    if (aspectVideo > aspectTela) {
        int sw = std::clamp((int)std::floor((double)h * aspectTela * (parD ? parD : 1) / (parN ? parN : 1)), 2, w);
        sw = std::max(2, sw & ~1);
        r.left = ((w - sw) / 2) & ~1;
        r.right = r.left + sw;
    } else if (aspectVideo < aspectTela) {
        int sh = std::clamp((int)std::floor((double)w * (parN ? parN : 1) / (aspectTela * (parD ? parD : 1))), 2, h);
        sh = std::max(2, sh & ~1);
        r.top = ((h - sh) / 2) & ~1;
        r.bottom = r.top + sh;
    }
}

bool ApresentarAlvo(Alvo& alvo, ID3D11Texture2D* textura, UINT subrecurso, int fonteW, int fonteH,
                    DXGI_FORMAT fonteFormat,
                    bool bt709, bool faixaCompleta, UINT parN, UINT parD) {
    if (!PrepararProcessador(alvo, fonteW, fonteH, fonteFormat)) return false;

    D3D11_TEXTURE2D_DESC texturaDesc{};
    textura->GetDesc(&texturaDesc);
    if (texturaDesc.Format != fonteFormat || !texturaDesc.MipLevels) return false;

    D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC entradaDesc{};
    entradaDesc.FourCC = 0;
    entradaDesc.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
    entradaDesc.Texture2D.MipSlice = subrecurso % texturaDesc.MipLevels;
    entradaDesc.Texture2D.ArraySlice = subrecurso / texturaDesc.MipLevels;
    ComPtr<ID3D11VideoProcessorInputView> entrada;
    if (FAILED(g_video->CreateVideoProcessorInputView(textura, alvo.enumerador.Get(), &entradaDesc, &entrada))) return false;

    ComPtr<ID3D11Texture2D> superficie;
    if (FAILED(alvo.troca->GetBuffer(0, IID_PPV_ARGS(&superficie)))) return false;
    D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC saidaDesc{};
    saidaDesc.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
    ComPtr<ID3D11VideoProcessorOutputView> saida;
    if (FAILED(g_video->CreateVideoProcessorOutputView(superficie.Get(), alvo.enumerador.Get(), &saidaDesc, &saida))) return false;

    const int dw = alvo.ret.right - alvo.ret.left, dh = alvo.ret.bottom - alvo.ret.top;
    RECT recorte{};
    Recorte(fonteW, fonteH, dw, dh, parN, parD, recorte);
    RECT destino{ 0, 0, dw, dh };
    g_videoContexto->VideoProcessorSetStreamSourceRect(alvo.processador.Get(), 0, TRUE, &recorte);
    g_videoContexto->VideoProcessorSetOutputTargetRect(alvo.processador.Get(), TRUE, &destino);
    g_videoContexto->VideoProcessorSetStreamAutoProcessingMode(alvo.processador.Get(), 0, FALSE);

    D3D11_VIDEO_PROCESSOR_COLOR_SPACE entradaCor{};
    entradaCor.YCbCr_Matrix = bt709 ? 1u : 0u;
    entradaCor.Nominal_Range = faixaCompleta ? D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_0_255 : D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
    g_videoContexto->VideoProcessorSetStreamColorSpace(alvo.processador.Get(), 0, &entradaCor);
    D3D11_VIDEO_PROCESSOR_COLOR_SPACE saidaCor{};  // RGB 0-255/full range
    g_videoContexto->VideoProcessorSetOutputColorSpace(alvo.processador.Get(), &saidaCor);

    D3D11_VIDEO_PROCESSOR_STREAM fluxo{};
    fluxo.Enable = TRUE;
    fluxo.pInputSurface = entrada.Get();
    HRESULT hr = g_videoContexto->VideoProcessorBlt(alvo.processador.Get(), saida.Get(), 0, 1, &fluxo);
    if (FAILED(hr)) return false;
    hr = alvo.troca->Present(0, 0);
    return SUCCEEDED(hr);
}

void EncerrarInterno() {
    for (auto& alvo : g_alvos) {
        alvo.processador.Reset();
        alvo.enumerador.Reset();
        alvo.visual.Reset();
        alvo.alvo.Reset();
        alvo.troca.Reset();
        if (alvo.janela && IsWindow(alvo.janela)) DestroyWindow(alvo.janela);
    }
    g_alvos.clear();
    if (g_composicao) g_composicao->Commit();
    g_multithread.Reset();
    g_videoContexto.Reset();
    g_video.Reset();
    g_contexto.Reset();
    g_composicao.Reset();
    g_dispositivo.Reset();
}

}  // namespace

namespace papelgpu {

bool Preparar(const Monitor* monitores, size_t quantidade) {
    std::lock_guard<std::mutex> lock(g_mx);
    if (!monitores || !quantidade || !ui::D3DVideoSupported() || !ui::Comp()) return false;
    if (!g_alvos.empty()) {
        bool mesmos = g_alvos.size() == quantidade;
        for (size_t i = 0; mesmos && i < quantidade; ++i)
            mesmos = g_alvos[i].mesa == monitores[i].mesa && EqualRect(&g_alvos[i].ret, &monitores[i].ret);
        if (mesmos) return true;
        EncerrarInterno();
    }

    ID3D11Device* dispositivo = ui::D3D();
    if (!dispositivo) return false;
    g_dispositivo = dispositivo;
    g_composicao = ui::Comp();
    g_dispositivo->GetImmediateContext(&g_contexto);
    if (FAILED(g_dispositivo.As(&g_video)) || FAILED(g_contexto.As(&g_videoContexto))) { EncerrarInterno(); return false; }
    if (FAILED(g_contexto.As(&g_multithread)) || !g_multithread) { EncerrarInterno(); return false; }
    g_multithread->SetMultithreadProtected(TRUE);

    if (!RegistrarClasse()) { EncerrarInterno(); return false; }
    g_alvos.reserve(quantidade);
    for (size_t i = 0; i < quantidade; ++i) {
        Alvo alvo;
        if (!CriarAlvo(monitores[i], alvo)) { g_alvos.push_back(std::move(alvo)); EncerrarInterno(); return false; }
        g_alvos.push_back(std::move(alvo));
    }
    if (FAILED(g_composicao->Commit())) { EncerrarInterno(); return false; }
    return true;
}

HRESULT CriarGerenciador(IMFDXGIDeviceManager** gerenciador) {
    std::lock_guard<std::mutex> lock(g_mx);
    if (!gerenciador) return E_POINTER;
    *gerenciador = nullptr;
    if (!g_dispositivo) return E_NOINTERFACE;
    UINT token = 0;
    ComPtr<IMFDXGIDeviceManager> dxgiManager;
    HRESULT hr = MFCreateDXGIDeviceManager(&token, &dxgiManager);
    if (SUCCEEDED(hr)) hr = dxgiManager->ResetDevice(g_dispositivo.Get(), token);
    if (SUCCEEDED(hr)) *gerenciador = dxgiManager.Detach();
    return hr;
}

bool Apresentar(IMFSample* quadro, int largura, int altura, bool p010, bool bt709, bool faixaCompleta,
                UINT pixelAspectoN, UINT pixelAspectoD) {
    std::lock_guard<std::mutex> lock(g_mx);
    if (!quadro || largura <= 0 || altura <= 0 || g_alvos.empty() || !g_multithread) return false;
    ComPtr<IMFMediaBuffer> buffer;
    if (FAILED(quadro->GetBufferByIndex(0, &buffer))) return false;
    ComPtr<IMFDXGIBuffer> dxgiBuffer;
    if (FAILED(buffer.As(&dxgiBuffer))) return false;
    ComPtr<ID3D11Texture2D> textura;
    if (FAILED(dxgiBuffer->GetResource(IID_PPV_ARGS(&textura)))) return false;
    UINT subrecurso = 0;
    if (FAILED(dxgiBuffer->GetSubresourceIndex(&subrecurso))) return false;
    D3D11_TEXTURE2D_DESC desc{};
    textura->GetDesc(&desc);
    DXGI_FORMAT fonteFormat = p010 ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12;
    if (desc.Format != fonteFormat || desc.Width < (UINT)largura || desc.Height < (UINT)altura) return false;

    g_multithread->Enter();
    bool ok = true;
    for (auto& alvo : g_alvos) {
        if (!ApresentarAlvo(alvo, textura.Get(), subrecurso, largura, altura, fonteFormat, bt709, faixaCompleta,
                            pixelAspectoN, pixelAspectoD)) { ok = false; break; }
    }
    g_multithread->Leave();
    return ok;
}

HWND Janela(HWND mesa) {
    for (const auto& alvo : g_alvos) if (alvo.mesa == mesa) return alvo.janela;
    return nullptr;
}

void Mostrar(bool visivel) {
    for (auto& alvo : g_alvos) if (alvo.janela && IsWindow(alvo.janela))
        ShowWindow(alvo.janela, visivel ? SW_SHOWNOACTIVATE : SW_HIDE);
}

void Encerrar() {
    std::lock_guard<std::mutex> lock(g_mx);
    EncerrarInterno();
}

}  // namespace papelgpu