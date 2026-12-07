# Plano: continuação do navegador de arquivos (Finder + painel de pastas do Dock)

Estado de partida (2026-12-02): `nav::` (`src/comum/navegador.{h,cpp}`) já é a única cópia de enumeração, ordem,
ocultos, unidades, busca e histórico. O Finder e o painel de pastas do Dock (`src/shell/pilhas.cpp`, modo de navegação)
usam essa mesma engrenagem. Nada aqui recria o que já existe.

## Regras que valem para todo item

1. **Memória**: nada de guardar a pasta inteira além do que já está em `g_tudo` (teto de 4000 entradas, uma pasta por
   vez). Nenhuma lista espelhada, nenhum cache novo de miniaturas, nenhum vetor paralelo.
2. **Latência**: nenhuma ida ao disco na thread da interface. Leitura sempre por `nav::Pedido`; miniatura sempre por
   thread própria; desenho do painel só usa o que já está na memória.
3. **CPU parada**: proibido sondar. Espera por evento do sistema (`WaitForMultipleObjects`), não por relógio.
4. **Disco**: zero arquivo novo em `bin\`, zero asset, zero texto duplicado nos `.inc` (só as chaves que faltavam).
5. **Nada destrutivo**: o painel continua sem arrastar para dentro; apagar arquivo continua sendo só o `DockDrop`.

## Ordem de execução

### 1. Rodapé com página e metadados do item escolhido — *feito agora*
- O que: no rodapé, à esquerda: `2 / 5` (com `+` quando a pasta passou do teto de 4000) e, com um item escolhido,
  tamanho e data dele.
- Por que: numa pasta paginada o usuário não sabia quantas páginas existiam nem via tamanho/data, que o Finder mostra;
  os dados já vinham na enumeração e estavam sendo jogados fora.
- Custo: um `IDWriteTextFormat` a mais e uma chamada de texto por quadro; nenhuma leitura de disco, nenhum byte em disco.

### 2. Vigia da pasta aberta (notificação de mudança) — *feito agora*
- O que: `FindFirstChangeNotificationW` na pasta aberta; uma thread única do processo bloqueada em
  `WaitForMultipleObjects` avisa a janela (`WM_PL_MUDOU`); o painel relê pela thread do navegador e volta na mesma
  página, com o mesmo item escolhido. Rajada de gravação (200 ms) vira um aviso só.
- Por que: hoje o painel só relê pelo menu "Recarregar"; um download que termina não aparece, um arquivo apagado
  continua na grade e abrir o item falha.
- Custo: um evento, um handle de notificação **só enquanto o painel está aberto** (fechado, zero), uma thread ociosa
  parada em espera. Nada de `ReadDirectoryChangesW` com buffer, nada de polling.

### 3. "Mostrar no Finder" em arquivo — *feito agora*
- O que: passa o caminho do arquivo (o Finder já separa arquivo → pasta + seleção); sem o `.exe` do Finder, abre a pasta.
- Por que: abria só a pasta, sem selecionar nada — a única coisa que o item promete.

### 4. Traduções que faltavam — *feito agora*
- O que: `Abrir Pasta`, `Adicionar Pasta ao Dock` (e a variante com `…`) nos 12 `.inc`.
- Por que: eram as únicas chaves visíveis sem tradução; o resto do painel está completo nos 13 idiomas.
- Custo: 3 linhas por idioma.

### 5. Ordenar / mostrar ocultos no próprio painel — *feito agora*
- O que: submenu `Ordenar por` no botão direito do painel (grava em `pilha_ordem`, a chave que o painel já lê, então
  painel e Pilha mostram a mesma ordem) + `Mostrar Arquivos Ocultos` (chave nova `painel_ocultos`), os dois releem a
  pasta mantendo página e item escolhido. Nenhuma frase nova: as do menu do Dock servem.
- Por que: hoje só dá para mudar pelo botão direito do ícone no Dock; dentro da pasta aberta não há como.
- Custo: menu + uma releitura; nenhuma memória nova.

### 6. Arrastar para fora do painel — *próximo, maior*
- O que: `IDropTarget`/`IDropSource` como o `src/finder/drop.cpp` já faz; arrastar copia (Alt cria atalho).
- Por que: é o gesto que falta em relação ao Finder e ao Spotlight (que já arrasta).
- Custo: um `IDataObject` por arrasto, liberado ao soltar; precisa de teste manual com o Explorer.

### 7. Migalhas no título — *depois*
- O que: usar `nav::Migalhas` (declarada, nunca chamada) no título, com trecho clicável.
- Por que: com pastas fundas o título mostra só o último nome; voltar exige Backspace várias vezes.
- Custo: medir texto e mapas de acerto; nenhuma leitura extra.

### 8. Entrada para as unidades no painel — *depois*
- O que: item "Unidades" no painel usando `nav::Discos()` (já existe, não lê conteúdo).
- Por que: chegar em `D:\` pelo painel hoje exige o Finder.

### 9. Cache de miniaturas compartilhado Finder/painel — *só com medida*
- Hoje cada um gera no seu tamanho e guarda em bitmap; compartilhar exige uma chave (caminho + data + tamanho) e
  política de descarte. Só vale se `PERFORMANCE_BASELINE` mostrar custo relevante.

### 10. Testes de `nav::` fora da interface — *quando houver CI de comportamento*
- Um alvo de console lendo pastas de teste (vazia, oculta, nome longo, sem acesso, 50 mil itens) para não depender de
  conferência manual. Nenhum ganho visível ao usuário; por isso fica por último.

## Orçamento desta rodada

| item | RAM | CPU | disco |
| --- | --- | --- | --- |
| rodapé | ~1 formato de texto | 1 `DrawTextW`/quadro | 0 |
| vigia | 1 evento + 1 thread ociosa + 1 handle aberto | 0 parado; 1 leitura por mudança (200 ms de debounce) | 0 |
| "Mostrar no Finder" | 0 | 0 | 0 |
| traduções | 0 | 0 | ~3 linhas × 12 |

## Como conferir (manual, não automatizado)

1. Abrir uma pasta do Dock com muitos arquivos: rodapé mostra `1 / n`; girar a roda muda para `2 / n`; escolher um
   arquivo mostra tamanho e data; escolher uma pasta mostra só a data.
2. Com o painel aberto, salvar um arquivo na pasta por fora: ele aparece sem "Recarregar" e a página não volta para 1.
3. Apagar o arquivo que está escolhido, por fora: ele sai da grade, o painel continua na mesma página.
4. Pasta com mais de 4000 itens: rodapé com `+`.
5. "Mostrar no Finder" num arquivo: o Finder abre a pasta com o arquivo selecionado.
6. Fechar o painel e conferir no Gerenciador de Tarefas que o Shell não ficou com CPU gasta (o vigia para ao fechar).
