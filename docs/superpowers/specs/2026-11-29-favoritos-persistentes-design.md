# Design — favoritos persistentes na lateral (Issue #9, recorte 1)

## Intenção

A Issue #9 pede página inicial, favoritos, recentes e lixeira. Este documento
cobre **somente favoritos persistentes**, base reutilizável pelo recorte da
página inicial. Recentes, lixeira, tela de abertura e última pasta ficam de fora.

Hoje `FileTab::m_places` (`src/FileTab.cpp:577`) é reconstruído por aba em
`applyUiPreferences()` (`src/FileTab.cpp:888`), com grupos `Lugares`, `Da aba`,
`Dispositivos` e controles. O grupo `Da aba` é oculto na Compacta, que é o
preset padrão — um favorito colocado lá ficaria invisível. Não há modelo de
favoritos nem persistência de caminho fora de `ui/` e `window/`.

## Objetivos

- Um `FavoritesModel` por janela, compartilhado por todas as abas, com caminho,
  rótulo e ordem persistidos em `QSettings`.
- Fixar, reordenar, remover e corrigir caminho pela interface, com efeito
  imediato em todas as abas e após reiniciar.
- Favoritos visíveis nos três presets: em `Da aba` na Equilibrada e na Avançada;
  em grupo `★ Favoritos (N)` recolhível na Compacta, mesmo com `Da aba` oculto.
- Caminho indisponível permanece na lista, sinalizado, com ações
  `Corrigir caminho…` e `Remover favorito`. Corrigir preserva rótulo e posição.
- Reordenação por arrastar e soltar, com `Alt+↑`/`Alt+↓` e ações de menu como
  alternativa por teclado.

## Não-objetivos

- Página inicial, recentes, lixeira, restauração e escolha da tela de abertura.
- Última pasta visitada e mudança no comportamento de `main.cpp` com argumento.
- Nova dependência: apenas Qt 6.12.1 Widgets/Test, já usados pelo projeto.
- Refatorar os `QSettings` existentes de tema, UI e geometria.

## Anti-objetivos

- Modelo por aba: cada aba teria sua própria ordem e a sincronização viraria
  reconstrução manual.
- Colocar favoritos só em `Da aba`: desapareceriam na Compacta.
- Reordenação que altera só o `QListWidget`: a ordem visual divergiria da
  persistida e da vista nas outras abas.
- Apagar automaticamente caminho indisponível: o solicitante quer vê-lo para
  corrigir ou remover.

## Restrições

- Branch `feat/favoritos-persistentes`, base `main` em `9ef8a3d` (merge do PR
  #23). A base `b780f73` citada na Issue #9 está defasada.
- Sem push direto em `main`; PR com Issue referenciada e merge só após
  aprovação explícita.
- `build-debug/` permanece. Novo alvo de teste entra em `CMakeLists.txt`.
- Testes com pasta descartável; diálogo de correção substituído por hook,
  seguindo o padrão `setRestoreBackupHookForTests`.
- Paleta da shell lida de `~/.local/state/quickshell/user/generated/app-palette.json`;
  validação visual no iNiR e protocolo `--bench` da Issue #9 (7 rodadas,
  descartar a primeira, mediana das seis contra 180 ms).

## Abordagens consideradas

**A — escolhida pelo solicitante:** grupo `★ Favoritos (N)` recolhível na
Compacta; favoritos direto em `Da aba` nos outros presets. Cabeçalho clicável
alterna a visibilidade dos itens. Mantém os quatro cenários aprovados nos
mockups e não esconde ordem nem caminho quebrado.

**B — rejeitada:** botão `★ Favoritos ▾` com lista suspensa na Compacta. Menos
altura permanente, mas exige clique para ver ordem e item inválido.

**C — rejeitada:** favoritos em grupo próprio nos três presets. Mais simples de
implementar, mas divergia dos mockups aprovados para Equilibrada e Avançada.

**Reordenação — escolhida:** arrastar e soltar pela alça + `Alt+↑`/`Alt+↓` e
ações de menu. Setas sem modificador continuam navegando a lateral.

## Decisões de implementação

### Modelo e persistência

- `src/FavoritesModel.h/.cpp`: `QObject` com `struct Favorite { QString path;
  QString label; }` e `QVector<Favorite>`. Criado pela `MainWindow` e injetado
  em cada `FileTab` por `setFavorites(FavoritesModel *)` antes de
  `applyUiPreferences()`.
- API: `items()`, `count()`, `add(path, label = {})`, `remove(index)`,
  `move(from, to)`, `reorder(QVector<int>)`, `setPath(index, path)`,
  `isAvailable(index)`. Toda mutação válida grava e emite `changed()`.
- `add()` normaliza com `QDir::cleanPath()`, rejeita vazio, `/`, duplicata por
  caminho e deriva o rótulo de `QFileInfo::fileName()` (home → `Pasta pessoal`).
  `setPath()` altera apenas o caminho: rótulo e posição intactos; rejeita
  duplicata e caminho inexistente.
- Chave única: `favorites/items`, com `QJsonArray` de `{"path":…, "label":…}`
  serializado por `QJsonDocument`; `QSettings::sync()` após cada gravação.
  Carregamento tolerante a JSON inválido, rótulo vazio e duplicata (descarta
  as posteriores). Construtor aceita `QSettings*` para testes; sem ponteiro,
  cria `QSettings("fm", "fm")`.

### Lateral e interação

- `FileTab` guarda `m_favorites` e um guard `m_rebuilding`. `rebuildPlaces()`
  substitui a reconstrução atual de `applyUiPreferences()`: preserva apenas as
  entradas do grupo `places`, adiciona seções e itens de favorito e reaplica as
  regras de ocultação por preset. `changed()` do modelo chama
  `rebuildPlaces()` em todas as abas.
- Grupo de favoritos: `favorites` na Compacta, `tab` nas demais. Cada item
  guarda `FavoriteIndexRole = Qt::UserRole + 3` com o índice no modelo;
  `Qt::UserRole` continua sendo o caminho para compatibilidade com
  `updatePlacesSelection()` e com os testes existentes.
- Item de favorito usa delegate mínimo com duas linhas: rótulo e caminho.
  Caminho indisponível ganha ícone `dialog-warning`, tool-tip
  `Caminho indisponível: <path>` e cor de aviso da paleta; o rótulo original
  permanece legível e a navegação por clique é desabilitada até a correção.
- Cabeçalho `★ Favoritos (N)` tem `PlaceSectionRole = "section"` e
  `PlaceGroupRole = "favorites"`; clique alterna `m_favoritesCollapsed` e
  esconde só os itens do grupo. Estado do colapso é por aba, não persistido.
- Menu de contexto do item de favorito: `Abrir`, `Abrir em nova aba`,
  `Mover para cima`, `Mover para baixo`, `Corrigir caminho…`,
  `Remover favorito`. `Alt+↑`/`Alt+↓` executam mover quando um favorito está
  selecionado. `Corrigir caminho…` usa `QFileDialog::getExistingDirectory`
  com hook de teste e chama `setPath()`; falha mostra aviso sem mudar o item.
- `showContextMenu()` de uma única pasta selecionada ganha
  `★ Fixar nos favoritos`, desabilitado quando o caminho já está fixado.
- Reordenação por arraste: só itens de favorito recebem
  `Qt::ItemIsDragEnabled | Qt::ItemIsDropEnabled`. `rowsMoved()` lê os índices
  antigos na nova ordem e chama `FavoritesModel::reorder()`, que dispara
  `changed()` e redesenha a lista — o `QListWidget` nunca é a fonte da verdade.

### Arquivos e testes

- Novos: `src/FavoritesModel.h`, `src/FavoritesModel.cpp`,
  `tests/favorites_test.cpp`, spec este.
- Alterados: `src/FileTab.h/.cpp`, `src/MainWindow.cpp`, `CMakeLists.txt`,
  `tests/mainwindow_test.cpp`.
- `favorites_test`: CRUD, ordem, `reorder`, duplicata, rótulo e posição após
  `setPath`, persistência em `QSettings` temporário, JSON corrompido.
- `mainwindow_test`: fixar pelo menu e ver item em duas abas; reordenar na
  segunda aba e ver a ordem na primeira; corrigir e remover na segunda aba e
  ver na primeira; reiniciar `MainWindow` com o mesmo `QSettings` e confirmar
  lista; Compacta com seção visível, `Da aba` oculto, item inválido sinalizado
  e cabeçalho recolhível.

## Evidência esperada

- `cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON`
  e `cmake --build build-release -j4`, sem warnings.
- `ctest --test-dir build-release -V`: 7/7 alvos (inclui `favorites_test`).
- `git diff --check` limpo.
- Validação visual no iNiR com a paleta da shell nos três presets.
- `--bench`: 7 rodadas, mediana das seis após descartar a primeira contra
  180 ms; registrar dependências observadas.
