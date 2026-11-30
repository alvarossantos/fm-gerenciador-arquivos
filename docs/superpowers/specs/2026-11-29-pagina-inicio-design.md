# Design — página Início na aba (Issue #9, recorte 2)

## Intenção

A Issue #9 pede página inicial, favoritos, recentes e lixeira. O recorte 1
entregou favoritos persistentes na lateral (`FavoritesModel`). Este recorte
transforma esse mesmo modelo em uma página **Início** editável dentro da aba.
Recentes, lixeira e preferência de tela de abertura continuam fora de escopo;
a Issue #9 permanece aberta.

Opção visual aprovada: **A — Favoritos em grade, Locais em faixa compacta**
(mockups no brainstorming companion, paleta do iNiR). A opção B (duas grades)
foi descartada.

## Estado atual

- `src/main.cpp:50` passa `QDir::homePath()` ou o argumento posicional para
  `MainWindow`; `MainWindow::addTab()` cria um `FileTab` com
  `QFileSystemModel`. Não existe página especial.
- `FileTab::goTo()` (`src/FileTab.cpp:900`) valida `QFileInfo::isDir()`,
  grava `m_path`, atualiza `m_model`/`m_tree`/`m_icons` e empilha a rota em
  `m_history`. `back()`/`forward()` reaplicam `goTo(..., false)`.
- `m_stack` (`src/FileTab.cpp:684`) hoje alterna apenas `m_tree` e `m_icons`.
- `rebuildPlaces()` (`src/FileTab.cpp:1046`) reconstrói a lateral a partir de
  `QStandardPaths`, dos favoritos e do preset.
- `FavoritesModel` já expõe `items/add/remove/move/reorder/setPath` e
  `changed()`; a lateral reage a `changed()` em todas as abas.
- `FileTab::m_path` é usado como diretório de destino em paste, `newFolder`,
  `newFile`, `newFromTemplate`, compressão, extração, terminal e propriedades.

## Decisão de arquitetura

Manter **Início dentro do `FileTab`**, como terceiro widget do `m_stack`,
com rota interna `FileTab::HomeRoute = "fm://inicio"`. O histórico existente
passa a aceitar essa rota, então **Voltar** a partir de um cartão retorna ao
Início sem um segundo sistema de navegação.

- `goTo()` reconhece `HomeRoute` **antes** da validação de diretório. Para a
  rota: deduplica no histórico, mantém `m_realPath` intacto, troca o widget
  atual do `m_stack` para `m_homePage`, limpa seleção das visões de arquivo,
  emite `pathChanged(HomeRoute)` e `titleChanged(tr("Início"))`.
- `m_realPath` guarda a última pasta real visitada e só muda em `goTo()` de
  diretório. Novo método público `currentDirectory()` retorna `m_realPath`
  quando `m_path == HomeRoute`, senão `m_path`.
- **`currentDirectory()` não é destino de operação.** Na rota Início, ações
  que dependem da pasta exibida são desabilitadas, inclusive por atalho:
  **Subir** (`m_up`), **Colar**, **Nova pasta**, novo arquivo/modelo,
  compactar, extrair, terminal e propriedades da pasta. `MainWindow` aplica
  `setEnabled(false)` em `m_up` e nas ações correspondentes em `syncToolbar()`
  quando `pathChanged(HomeRoute)`; `FileTab` protege os atalhos locais
  (`Ctrl+V`, `Delete`, `F2`) e os slots com um guard `isHome()` que emite
  status `Ação indisponível no Início`. `Ctrl+V` no Início não altera a última
  pasta real. `refreshModel()` usa `currentDirectory()` apenas para manter o
  `QFileSystemModel` pronto; nenhuma operação de arquivo recebe a rota.
- `setIconMode()` apenas registra `m_iconMode` enquanto a rota é Início;
  ao voltar para uma pasta real, restaura lista/grade escolhida.
- `MainWindow` continua passando `currentPath()` para título e barra; **somente
  "Nova aba" e "Nova janela"** usam `currentDirectory()` — abra a partir do
  Início, ambas vão para a última pasta real.
- `main.cpp` não muda: `fm <pasta>` vai direto ao destino; `fm` sem argumento
  abre a pasta pessoal. `fm fm://inicio` também passa a ser aceito.

## Página Início

- Novo widget `m_homePage` (objectName `homePage`) com `QVBoxLayout`:
  - Título `Início` e um botão **Voltar** alinhado ao topo (mesma ação do
    botão Voltar da janela).
  - Seção **Favoritos**: `QListWidget` em `IconMode`, `ResizeMode::Adjust`,
    `InternalMove`, objectName `homeFavorites`. Cada cartão guarda
    `FavoriteIndexRole` (índice no modelo) e `Qt::UserRole` (caminho), na
    mesma ordem da lateral. Usa `HomeFavoriteDelegate` próprio, com borda,
    ícone, rótulo, caminho curto e alça de arraste no canto.
  - **Adicionar favorito…** é um `QPushButton` focável (objectName
    `homeAddFavorite`) com aparência de cartão, sempre visível; clique,
    `Enter`/`Return` ou `Espaço` abre o seletor de diretório. Botão próprio é
    necessário porque um item dentro de `QListWidget` não é parada de `Tab`.
  - Seção **Locais**: `QListWidget` horizontal em `IconMode` com
    `Flow::LeftToRight` e `ResizeMode::Adjust`, objectName `homeLocations`;
    quebra em novas linhas quando a janela estreita. Chips com ícone e rótulo.
- **Locais** = Pasta pessoal, Documentos, Downloads, Imagens, Músicas e
  Vídeos, resolvidos pelos mesmos `QStandardPaths::writableLocation()` da
  lateral; apenas pastas com `QDir(p).exists()`. Com `setPlacesForTests()`
  ativo, a faixa usa essa lista de teste (mesmo filtro de existência).
- A página é reconstruída por `rebuildHome()`, conectado a
  `FavoritesModel::changed()` junto com `rebuildPlaces()`. Arrastar cartões
  ou da lateral chama `reorder()`; o modelo emite `changed()` e as duas visões
  em todas as abas são reconstruídas a partir dele. Guards `m_rebuilding` e
  `m_rebuildingHome` evitam reentrada, como na lateral.

## Lateral e barra

- `rebuildPlaces()` passa a inserir, antes da seção `Lugares`, um item
  **Início** com `PlaceGroupRole = "home"`, `Qt::UserRole = HomeRoute` e
  ícone `go-home`/`user-home`. Visível nos três presets — nenhuma regra de
  ocultação atinge esse grupo.
- A coleta de entradas reaproveitadas no início de `rebuildPlaces()` ignora
  itens com `PlaceGroupRole == "home"` ou `Qt::UserRole == HomeRoute`, para
  que a rota virtual nunca seja reinserida como pasta real em `Lugares`.
  Trocar de preset ou editar favoritos deve deixar **exatamente um** Início
  na lateral.
- `updatePlacesSelection()` seleciona o item Início quando `m_path` é a rota;
  o casamento por prefixo de caminho é ignorado para `fm://...`.
- Breadcrumb: quando a rota é Início, `rebuildBreadcrumb()` mostra um único
  botão rotulado **Início**, com tooltip `fm://inicio`, que navega de volta à
  rota. `syncToolbar()` usa `Início — fm` como título da janela; `pathEdit`
  mostra a rota textual para edição (digitá-la também navega ao Início).

## Teclado e paleta

- `eventFilter` da aba passa a tratar também os filhos do `homePage`:
  - `Enter`/`Return` em cartão válido abre na aba atual; em cartão inválido
    mostra aviso e sugere corrigir.
  - `Alt+↑`/`Alt+↓` reordenam; `F2` corrige caminho; `Delete` remove;
    `Menu`/`Shift+F10` abre o menu do cartão.
  - `Enter`/`Return`/`Espaço` no botão **Adicionar favorito…** abre o
    seletor; `Enter` em chip de Locais navega.
  - `Tab` percorre exatamente grade de favoritos → botão **Adicionar
    favorito…** → faixa de Locais (`setTabOrder` e `focusPolicy` explícita).
    `Ctrl+V`, `Delete` e `F2` não atuam como operações de arquivo no Início.
- O menu do cartão reusa as ações da lateral, extraídas para um helper comum:
  `Abrir`, `Abrir em nova aba`, `Mover para cima/baixo`,
  `Corrigir caminho…`, `Remover favorito`.
- Seletor de diretório reutiliza `FixPathDialogHook` de teste.
- `HomeFavoriteDelegate` pinta somente com `QStyleOptionViewItem::palette`:
  seleção usa `Highlight`/`HighlightedText`, foco recebe contorno de 2 px na
  cor `Highlight`, caminho indisponível usa ícone `dialog-warning` e
  `LinkVisited`/`PlaceholderText`, com tooltip `Caminho indisponível: <path>`.
  Nenhuma cor fixa. Item inválido continua habilitado para permitir `F2` e
  `Delete`. A paleta do tema ativo chega automaticamente via `qApp->setPalette`
  do `ThemeManager`; widgets não definem palette local.

## Arquivos e testes

- Novos: spec este.
- Alterados: `src/FileTab.h/.cpp`, `src/MainWindow.cpp`,
  `tests/mainwindow_test.cpp`; `src/main.cpp` só se alguma validação de
  argumento exigir (comportamento pretendido: nenhuma).
- Casos novos em `mainwindow_test`:
  1. item Início first e visível nos três presets;
  2. abrir rota pela lateral atualiza barra/título e empilha histórico;
  3. cartão abre na aba atual; Voltar retorna ao Início; Avançar retorna à
     pasta;
  4. favorito adicionado/corrigido/reordenado/removido na página aparece na
     lateral das duas abas, e a inversão também vale;
  5. Locais mostram só pastas existentes e navegam na aba atual;
  6. teclado: `Enter`, `Alt+↑/↓`, `F2`, `Delete`, `Enter`/`Espaço` no botão
     **Adicionar favorito…** e `Enter` em chip;
  7. sequência de foco: `Tab` da grade para o botão **Adicionar favorito…**
     e depois para Locais, com ativação do botão por teclado;
  8. lista vazia ainda exibe **Adicionar favorito…**;
  9. `Ctrl+V` no Início não cria nada na última pasta real; **Subir** e
     **Nova pasta** (/atalho) estão desabilitados na rota;
  10. exatamente um item **Início** na lateral após trocar os três presets e
      editar favoritos;
  11. widgets da página herdam `QApplication::palette()` e cartão inválido
      mantém tooltip/ícone de aviso;
  12. `fm <pasta>` e `fm` sem argumento continuam indo ao destino (cobertura
      existente de `FileTab`/`MainWindow`, sem regressão).

## Evidência esperada

- TDD: cada caso novo escrito antes da mudança de produção, com falha vermelha
  registrada.
- `git diff --check` limpo.
- Build Release com `-DBUILD_TESTING=ON`, sem warnings.
- CTest Debug e Release: 8/8 alvos, incluindo `mainwindow_test`.
- `--bench`: 7 rodadas, descartar a primeira, mediana das seis contra 180 ms.
- Validação visual no iNiR nos três presets, com foco/seleção e caminho
  indisponível conferidos na paleta do tema ativo; capturas em
  `/home/alvaro/fm-capture-workspace/captures/`.
- PR separado com Issue #9 referenciada, sem fechar a Issue.

## Fora de escopo

Recentes, lixeira/restauração, preferência de tela de abertura, atalhos de
aplicativos na página Início e persistência do estado de colapso/rolagem.
