// Navegador de arquivos compartilhado: a única implementação de enumeração de pastas, unidades, metadados, ordenação,
// migalhas e histórico do WacOS. Usado pelo Finder (WacOSFinder.exe) e pelas pastas do Dock (src/shell/pilhas.cpp):
// os dois mostram o mesmo conteúdo, na mesma ordem, com as mesmas regras de arquivo oculto e de erro.
//
// Só Win32/shell32: nada de Direct2D, de janela ou de tradução aqui (o texto de erro sai como chave para o Tr() de
// quem chamou). Nada é guardado entre chamadas: quem quiser cache (miniaturas, listas) guarda do lado de lá.
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace nav {

// ------------------------------------------------------------------ leitura

enum class Ordem { Nome, Modificado, Criado, Tipo, Tamanho };

struct Opcoes {
    bool ocultos = false;         // mostra o que começa com ponto e o que é oculto/sistema (como "Mostrar Arquivos Ocultos")
    Ordem ordem = Ordem::Nome;
    bool decrescente = false;
    bool pastasPrimeiro = true;
    size_t limite = 0;            // 0 = sem limite; ao chegar nele para de ler (pastas grandes: o Dock pede 500)
};

struct Entrada {
    std::wstring nome;    // como está no disco
    std::wstring rotulo;  // como aparece: atalho sem o ".lnk" (o Finder e o Dock mostram assim)
    std::wstring caminho; // completo
    bool pasta = false;
    bool atalho = false;  // ".lnk"
    bool oculto = false;
    DWORD atributos = 0;
    uint64_t tamanho = 0;    // bytes
    uint64_t modificado = 0; // FILETIME (100 ns desde 1601)
    uint64_t criado = 0;
};

enum class Erro { Ok, NaoExiste, NaoEPasta, SemAcesso, Desconectado, Outro };

struct Resultado {
    std::vector<Entrada> itens;
    Erro erro = Erro::Ok;
    DWORD codigo = 0;      // GetLastError do erro (0 quando Ok)
    size_t total = 0;      // quantos itens havia (depois do filtro de ocultos, antes do limite)
    bool completo = true;  // false: parou no limite de Opcoes::limite
    bool ok() const { return erro == Erro::Ok; }
};

// Lê a pasta inteira (de uma vez, sem carregar o disco todo na memória: só as entradas daquela pasta), já ordenada e
// sem os ocultos quando Opcoes::ocultos é false. `cancelar`, se dado, é chamado a cada 256 entradas: true desiste e
// devolve o que já leu (erro Ok, completo false).
Resultado LerPasta(const std::wstring& pasta, const Opcoes& o = Opcoes(), const std::function<bool()>& cancelar = {});

// A pasta existe e pode ser lida? (não lê o conteúdo)
Erro Checar(const std::wstring& pasta, DWORD* codigo = nullptr);
bool Existe(const std::wstring& caminho);
bool EPasta(const std::wstring& caminho);

// Chave para Tr(): "Pasta não encontrada", "Sem permissão para abrir esta pasta"...
std::wstring TextoErro(Erro e);

// ------------------------------------------------------------------ caminhos

std::wstring Juntar(const std::wstring& dir, const std::wstring& nome);  // com a barra certa, sem duplicar
std::wstring Pai(const std::wstring& p);
std::wstring Nome(const std::wstring& p);   // último componente ("C:\" -> "C:\")
std::wstring CaminhoLongo(const std::wstring& p);  // \\?\ para caminhos acima de MAX_PATH (e UNC)
bool MesmoCaminho(const std::wstring& a, const std::wstring& b);
// "C:\", "Users", "ana", "Documentos" — para a barra de migalhas
std::vector<std::wstring> Migalhas(const std::wstring& p);
// "1,2 MB" / "824 KB" (o Finder tem a versão dele com o idioma; esta serve ao Dock e a textos internos)
std::wstring Tamanho(uint64_t bytes);

// ------------------------------------------------------------------ unidades

struct Disco {
    std::wstring raiz;    // "C:\"
    std::wstring rotulo;  // "Windows (C:)" como no Explorer
    UINT tipo = 0;        // DRIVE_FIXED, DRIVE_REMOVABLE, DRIVE_REMOTE...
    bool remoto = false;
};

// Só as unidades com sistema de arquivos montado (fixas, removíveis e de rede); nada de enumerar o conteúdo.
std::vector<Disco> Discos();

// O desenho da pasta para as conhecidas tem glifo próprio ("folder docs", "folder downloads"...), como no Mac; as
// demais usam a pasta azul comum. Usado pelo ícone do Dock e pelo painel de pastas.
std::wstring IconePasta(const std::wstring& caminho);

// ------------------------------------------------------------------ busca

// Varredura pelo nome (subpastas incluídas, sem entrar em junções/atalhos de pasta nem em ocultos) para pastas que o
// índice do Windows Search não cobre. Devolve quantos achou; para quando `aoAchar` devolve false ou em `max`.
size_t Buscar(const std::wstring& raiz, const std::wstring& termo, size_t max,
              const std::function<bool(const Entrada&)>& aoAchar, const std::function<bool()>& cancelar = {});

// ------------------------------------------------------------------ histórico

// Voltar/Avançar de uma superfície de navegação (o Finder tem o dele com abas; o Dock usa este).
class Historico {
public:
    void Ir(const std::wstring& p);  // entra na pasta (limpa o "avançar")
    bool Voltar(std::wstring& p);
    bool Avancar(std::wstring& p);
    bool TemVoltar() const { return !tras_.empty(); }
    bool TemAvancar() const { return !frente_.empty(); }
    const std::wstring& Atual() const { return atual_; }
    void Limpar();

private:
    std::vector<std::wstring> tras_, frente_;
    std::wstring atual_;
};

// ------------------------------------------------------------------ assíncrono

// Enumeração fora da thread da interface, com cancelamento por geração: um pedido novo descarta o anterior (a thread
// velha vê que a geração mudou e não entrega nada). `entrega` roda na thread de trabalho: quem chama faz o
// PostMessageW para a janela dele (o mesmo desenho das miniaturas do Dock).
class Pedido {
public:
    using Entrega = std::function<void(size_t geracao, Resultado&&)>;
    Pedido();
    ~Pedido();
    void Pedir(const std::wstring& pasta, const Opcoes& o, Entrega entrega);
    void Cancelar();
    size_t Geracao() const;

private:
    struct Estado;
    std::shared_ptr<Estado> est_;
};

}  // namespace nav
