// Papel de parede animado próprio (vídeo atrás dos ícones da mesa).
//
// O vídeo pode usar quadros NV12 na GPU e uma superfície DirectComposition atrás da camada transparente de ícones;
// quando isso não está disponível, a decodificação RGB32 e o desenho GDI existentes continuam como reserva.
//
// Ajustes (ajustes.txt): papel_animado (0/1), papel_animado_arquivo, papel_animado_pausado (0/1),
// papel_animado_loop (0/1), papel_animado_ultimo_bom (último vídeo validado), papel_hist_0..7.
#pragma once

#define NOMINMAX
#include <windows.h>
#include <cstddef>
#include <string>

namespace papelanim {

// A thread tem um quadro novo: wParam identifica a geração do decodificador.
const UINT WM_QUADRO = WM_APP + 96;
// A decodificação parou sem quadro (desligada, arquivo ausente/inválido ou erro): a mesa volta a pintar o papel de
// parede estático (sem esperar outro redesenho). wParam é a geração; lParam indica falha de decodificação.
const UINT WM_PAROU = WM_APP + 97;
const UINT WM_TRABALHO_TERMINOU = WM_APP + 98;

// Motivos de pausa (bits). O vídeo só decodifica quando nenhum está ligado.
enum : unsigned {
    PausaUsuario = 1u << 0,      // "Reproduzir" desligado nos Ajustes
    PausaInvisivel = 1u << 1,    // nenhuma mesa à vista
    PausaTelaApagada = 1u << 2,  // monitor desligado (economia de energia)
    PausaSuspenso = 1u << 3,     // computador suspenso
    PausaSessaoTravada = 1u << 4,// sessão bloqueada
    PausaTelaCheia = 1u << 5,    // app em tela cheia na frente
    PausaOutroPapel = 1u << 6,   // papel de parede animado de terceiros (a mesa fica transparente)
};

// Thread da interface. Iniciar lê os ajustes e sobe a thread (se houver vídeo ligado); Parar desce e solta tudo.
struct MonitorGPU { HWND mesa = nullptr; RECT ret{}; };
void Iniciar(HWND ctl, const MonitorGPU* monitores = nullptr, size_t quantidade = 0);
void Parar();
void TrabalhoTerminado();
void AguardarEncerramento();
void EncerrarGPU();
bool QuadroGPU();
HWND JanelaGPU(HWND mesa);
void MostrarGPU(bool visivel);
// ajustes.txt mudou: só reinicia a decodificação se o vídeo, o liga/desliga ou o repetir mudaram.
void AjustesMudaram();

void DefinirPausa(unsigned bit, bool on);

// Vídeo ligado e com arquivo escolhido (pode ainda estar abrindo, ou pausado mostrando o último quadro).
bool Ativo();
// Já existe um quadro decodificado para desenhar.
bool TemQuadro();
// A mesa tratou WM_QUADRO. Retorna false se a mensagem pertencer a um decodificador antigo.
bool QuadroVisto(UINT_PTR geracao);
bool NotificacaoAtual(UINT_PTR geracao);
bool RestaurarUltimoBom(UINT_PTR geracao);
void PapelEstaticoEscolhido();
void RegistrarHistorico(const std::wstring& caminho, bool video);
bool Testar(const std::wstring& caminho, std::wstring& resultado);

// Desenha o quadro atual, cobrindo o retângulo (0,0,dw,dh) do dc, só no pedaço `parte` (coordenadas do dc;
// nullptr = tudo). Devolve false se ainda não há quadro.
bool Desenhar(HDC dc, int dw, int dh, const RECT* parte);

// Cor média (0..1) de uma faixa horizontal da tela do monitor principal (para a barra de menus).
bool CorFaixa(int y0, int y1, float& r, float& g, float& b);
// Brilho mediano (0..1) de um retângulo da tela do monitor principal (para o nome dos ícones).
bool BrilhoRegiao(int x, int y, int w, int h, float& brilho);

}  // namespace papelanim
