#pragma once

#define NOMINMAX
#include <windows.h>
#include <cstddef>

struct IMFSample;
struct IMFDXGIDeviceManager;

namespace papelgpu {

struct Monitor {
    HWND mesa = nullptr;
    RECT ret{};
};

bool Preparar(const Monitor* monitores, size_t quantidade);
HRESULT CriarGerenciador(IMFDXGIDeviceManager** gerenciador);
bool Apresentar(IMFSample* quadro, int largura, int altura, bool p010, bool bt709, bool faixaCompleta,
                UINT pixelAspectoN, UINT pixelAspectoD);
HWND Janela(HWND mesa);
void Mostrar(bool visivel);
void Encerrar();

}  // namespace papelgpu