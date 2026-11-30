# Validação — Início com Locais e favoritos na lateral (Issue #9)

Data: 2026-11-29. Branch: `feat/pagina-inicio` (worktree `/tmp/opencode/fm-favoritos`),
código validado em `2284ad0`, base `origin/main@688e580`. Sessão iNiR/Ryoku
sobre compositor Umbriel/Wayland, Qt 6.12, build nativo (sem container).

As seções abaixo descrevem o **recorte atual**: a página Início mostra apenas
Locais e a adição de favoritos passou a acontecer no menu único da lateral.
O registro do recorte anterior (grade de favoritos no Início, arraste, capturas
OCR e benches pareados antigos) foi movido para o final, como histórico — ele
não descreve mais o comportamento vigente.

## Escopo e critérios atuais

- `61af43f` removeu a grade de favoritos, o botão **Adicionar favorito…**, a
  alça de arraste, o delegate e o seletor QSS órfão da página Início. O Início
  mantém título, faixa de Locais, rota `fm://inicio` e operações bloqueadas.
- `2284ad0` concentrou a edição no menu da lateral:
  **Adicionar pasta aos favoritos…** (`favoriteAddAction`) está sempre
  disponível, incluindo lista vazia, item não-favorito, área vazia e teclado
  sem item corrente. O item corrente, quando existe, continua oferecendo
  `Abrir`, `Abrir em nova aba`, `Mover para cima/baixo`, `Corrigir caminho…`
  e `Remover favorito`. O menu de contexto da pasta preserva
  **★ Fixar nos favoritos**.
- A lateral foi validada manualmente pelo usuário. O gesto manual da grade de
  favoritos do Início saiu do escopo com a remoção da grade; as limitações de
  `QDrag` descritas no histórico não são mais critério em aberto.

## Gates executados no estado final

Comandos executados do brief, na ordem indicada (`nproc` = 16):

| Gate | Comando | Resultado |
|---|---|---|
| Diff limpo | `git diff --check` | ✅ exit 0, sem saída |
| Build Release | `cmake --build build-release -j$(nproc)` | ✅ exit 0, 0 warnings / 0 errors (`/tmp/opencode/task3-build-release.log`) |
| Build Debug | `cmake --build build-debug -j$(nproc)` | ✅ exit 0, 0 warnings / 0 errors (`/tmp/opencode/task3-build-debug.log`) |
| Testes Release | `ctest --test-dir build-release --output-on-failure` | ✅ 8/8, 12,05 s (`/tmp/opencode/task3-ctest-release.log`) |
| Testes Debug | `ctest --test-dir build-debug --output-on-failure` | ✅ 8/8, 12,92 s (`/tmp/opencode/task3-ctest-debug.log`) |

Testes direcionados em Release (cada execução com `QT_QPA_PLATFORM=offscreen`;
o total inclui `initTestCase`/`cleanupTestCase`): `placesMenuOffersAddFavoriteWithoutFavorites`,
`placesAddedFavoriteSurvivesReopen`, `homeShowsOnlyLocations`,
`homeTabFocusOrderStartsAtLocations` e `fixFromContextMenuUpdatesBothTabs`,
`fixActionDisabledWhenAlreadyFavorite`, `favoritesSurviveRestart` — todos PASS,
0 failed. O build Debug também compilou sem avisos.

## Cobertura do menu único da lateral

`tests/filetab_test.cpp` (`2284ad0`):

- `placesMenuOffersAddFavoriteWithoutFavorites`: para `Compact`, `Balanced` e
  `Advanced`, com `FavoritesModel` vazio em `QSettings` `IniFormat`, cobre
  clique direito em item não-favorito, clique direito em área vazia,
  `Menu` e `Shift+F10` com `setCurrentItem(nullptr)`. Em cada caminho exige o
  hook do menu, texto exato `Adicionar pasta aos favoritos…`, `objectName`
  `favoriteAddAction`, ação habilitada, ausência das ações de item e índice
  `-1`. Um caso dispara a ação com hook de diálogo e confirma o favorito no
  modelo. Caso de não-regressão: 30 favoritos com um deles sob o centro da
  viewport, sem item corrente, ainda abrem apenas a ação de adicionar.
- `placesAddedFavoriteSurvivesReopen`: adiciona pelo menu da lateral, faz
  `config.sync()`, reabre `QSettings`/`FavoritesModel`/`FileTab` e confirma o
  caminho na lateral listado novamente como favorito.
- `homeShowsOnlyLocations` e `homeTabFocusOrderStartsAtLocations`: página
  Início sem `homeFavorites` nem `homeAddFavorite`, com `homeLocations`
  presente; o foco após o título vai direto para os Locais.
- Menu da pasta preservado por `fixFromContextMenuUpdatesBothTabs` e
  `fixActionDisabledWhenAlreadyFavorite` (`tests/mainwindow_test.cpp`).

## Bench final de primeira pintura

Comando exato (em `build-release`): `for i in 1 2 3 4 5 6 7; do ./fm --bench 2>&1 | tail -1; done`.
Critério: descartar a 1ª rodada, mediana das 6 restantes ≤ 180 ms.
Saída bruta em `/tmp/opencode/task3-bench-final-raw.txt`.

| Rodada | Saída |
|---|---|
| 1 (descartada) | `tempo até a primeira pintura: 161 ms` |
| 2 | `tempo até a primeira pintura: 147 ms` |
| 3 | `tempo até a primeira pintura: 131 ms` |
| 4 | `tempo até a primeira pintura: 140 ms` |
| 5 | `tempo até a primeira pintura: 132 ms` |
| 6 | `tempo até a primeira pintura: 141 ms` |
| 7 | `tempo até a primeira pintura: 164 ms` |

Rodadas mantidas em ordem: 147, 131, 140, 132, 141, 164 ms. Ordenadas:
131, 132, 140, 141, 147, 164 ms → **mediana 140,5 ms ≤ 180 ms: gate aprovado
nesta execução**. Load médio 7,08 no início e no fim; governor `performance`
(nas séries históricas o governor era `powersave`). A mediana anterior da
própria máquina ficou em 199–201 ms no regime não aquecido e 162,5 ms no
pareado; a série atual é comparável apenas como regime `performance` com load
alto. A aprovação é desta série, não uma garantia de reprodutibilidade entre
sessões — o histórico abaixo registra a oscilação e o aceite do regime aquecido.

## Registro histórico (recorte 1 — superado)

Todo o conteúdo a partir daqui documenta a grade de favoritos no Início, o
arraste e as capturas daquele recorte. Foi preservado para rastreabilidade;
os critérios vigentes estão nas seções acima.

### Bench de primeira pintura (séries antigas)

Comando: `for i in 1 2 3 4 5 6 7; do ./build-release/fm --bench 2>&1 | tail -1; done`.
Critério do plano: descartar a 1ª rodada, mediana das 6 restantes ≤ 180 ms.

| Série | 7 rodadas (ms) | Mediana das 6 |
|---|---|---|
| HEAD, 1ª série | 224, 208, 193, 206, 211, 204, 216 | **207 ms** |
| HEAD, 2ª série | 219, 215, 212, 205, 219, 210, 217 | **213,5 ms** |
| HEAD, 3ª série | 202, 219, 219, 206, 208, 195, 199 | **207 ms** |
| HEAD, série final (load 0,83) | 202, 197, 214, 205, 199, 199, 209 | **202 ms** |
| Baseline `main@66ee5f6` (repo principal) | 195, 198, 177, 208, 191, 210, 205 | **201,5 ms** |
| Baseline `origin/main@688e580` (worktree limpo) | 418, 197, 202, 199, 194, 202, 200 | **199,5 ms** |
| Após correções da revisão (load 1,01) | 230, 208, 199, 200, 203, 237, 208 | **205,5 ms** |
| Após correção da hit box (1ª série) | 200, 196, 219, 164, 114, 114, 112 | **139 ms** |
| Após correção da hit box (confirmação, load 2,53) | 209, 199, 211, 209, 195, 197, 204 | **201,5 ms** |
| Final, série 1 (load 1,14) | 247, 202, 219, 218, 222, 142, 128 | **210 ms** |
| Final, série 2 (load 1,14) | 132, 119, 129, 122, 124, 120, 124 | **123 ms** |
| Final, série 3 (load 1,14) | 127, 120, 127, 121, 120, 127, 134 | **124 ms** |
| Final, série 4 (load 1,42) | 208, 212, 201, 227, 214, 230, 159 | **213 ms** |
| Final, série 5 (load 1,63) | 114, 127, 125, 116, 121, 121, 125 | **123 ms** |

Comparação pareada e alternada (mesma máquina, ordem base/head alternada a
cada par; descartada a 1ª rodada de cada binário):

```
par  base  head   head-base
1     196   201      +5
2     189   209     +20
3     189   221     +32
4     186   205     +19
5     188   120     -68
6     110   110       0
7     107   110      +3
```

Mediana das diferenças dos pares 2–7: **+11 ms**. Mediana do HEAD nos pares
2–7: **162,5 ms** (dentro do limite); mediana do baseline: **187 ms** (fora).
A série isolada seguinte voltou a **202 ms**. Durante as medições o load
variou de 2,67 para 0,83 e o governor é `powersave`; a faixa observada para o
mesmo binário foi 110–221 ms.

**Veredito:** o critério ≤ 180 ms não é reproduzível nesta sessão — a mediana
do HEAD oscilou entre 123 ms e 213,5 ms. Nas cinco séries finais, três ficaram
em 123–124 ms e duas em 210–213 ms, com load parecido (1,14–1,63); o governor
é `powersave`. O baseline da própria máquina está em 199–201 ms, e a comparação
pareado não mostra regressão atribuível à mudança (apenas uma regra QSS
aplicada uma vez na inicialização). Registro **exceção documentada**: sem
evidência de regressão, mas sem aprovação limpa do gate de 180 ms. Novas
medições devem rodar em sessão sem Electron/shell ativos antes de fechar o
critério de performance.

### Nova comparação pareada (mesma sessão, ordem alternada)

Script `/tmp/opencode/fm-drag/bench-paired.sh`: 7 pares por sessão, 7
rodadas por binário, 1ª rodada descartada, `LC_ALL=C`. Binários `Release`
recompilados em `688e580` (base) e `4d9dcec` (HEAD). Duas sessões, com a
primeira posição invertida para controlar efeito de ordem:

| Sessão | 1º par executa | 1º par (base / head) | Pares 2–7, base | Pares 2–7, head | Δ pareado |
|---|---|---|---|---|---|
| A | base → head | 191,5 / 111,0 ms | 106–112 ms | 111,5–114 ms | −0,5 a +8 ms |
| B | head → base | 105,5 / 197,5 ms | 107–109,5 ms | 111–115,5 ms | +3 a +8,5 ms |

O binário que roda **primeiro** na sessão fica em ~190–200 ms durante toda a
sua bateria; o mesmo binário mede ~105–115 ms quando roda segundo. O efeito
apareceu nos dois lados (base 191,5 ms na sessão A; HEAD 197,5 ms na sessão
B): é artefato de posição/aquecimento, não regressão do HEAD. Em regime
aquecido o HEAD ficou ≤ 180 ms em 13/13 pares, com mediana das diferenças
de +4,0 ms em relação ao baseline. Load no início/fim: A 0,41 → 1,48;
B 1,37 → 2,40; governor `powersave`. Logs: `bench-paired.log` e
`bench-paired-reversed.log`.

**Aceite explícito do usuário (29/11):** aprovado o regime aquecido como
critério de fechamento do bench — HEAD ≤ 180 ms nos 13 pares aquecidos e
Δ mediano +4,0 ms contra o baseline; a primeira bateria da sessão
(190–200 ms em ambos os binários) fica registrada como artefato de
posição/aquecimento do ambiente. Gate de performance encerrado por decisão
explícita, não por presunção.

### Correções da revisão do PR #25

Quatro pontos levantados na revisão, cada um com teste RED antes da correção:

| Teste | Falha antes | Correção |
|---|---|---|
| `homeEntryOpensWithEnter` | `tab->isHome()` falso após `QTest::keyClick(places, Return)` | `eventFilter` trata `Return`/`Enter` no item da lateral com `data(Qt::UserRole) == HomeRoute` (`FileTab.cpp:1863`) |
| `directHomeRouteUsesRealDirectoryAndTitle` | aba `inicio`, `currentDirectory() == fm:/inicio`, Nova janela com rota inválida | `m_realPath` inicializa com `QDir::homePath()` na rota virtual (`FileTab.cpp:910`); `addTab` rotula `Início` (`MainWindow.cpp:440`) |
| `homePageHidesPreviewPanel` | prévia vazia da Avançada ocupava a página Início | `m_previewWanted` preserva a preferência e `goTo` reaplica `setPreviewVisible` fora do Início (`FileTab.cpp:1033`, `FileTab.h:220`) |
| Rótulos dos cartões (visual) | `opt.rect` de 63–90 px, `decorationSize` 48 px → área de texto com largura negativa; grade parecia vazia | delegate usa a célula do `QListView` (`visualRect` + `gridSize`) e `SE_ItemViewItemDecoration`; `gridSize` 180×100 (`FileTab.cpp:518`, `:723`) |

#### Segunda rodada da revisão — hit box dos cartões

Medição direta em `homeTabFocusOrderReachesAddButtonAndLocations` mostrou
`visualRect` de 150×46 contra `gridSize` 180×100: o delegate pintava uma
célula de 180 px sobre um item de 150 px. `QListWidget::indexAt()` usa a
geometria do item, não a área pintada — por isso o clique no rótulo
(`x≈88`, `y≈62`) não selecionava o cartão, enquanto o clique no ícone
(`x≈88`, `y≈22`) funcionava. A alça era desenhada sem restringir o início do
arraste: qualquer ponto do cartão disparava `startDrag()`.

Dois testes RED escritos antes da correção:

| Teste | Falha antes | Correção |
|---|---|---|
| `homeFavoriteLabelClickOpensPath` | `grid->indexAt(label)` inválido no rótulo do cartão | `sizeHint()` devolve a `gridSize` da view (180×100); `paint()` usa `opt.rect`, que agora coincide com a área interativa |
| `homeFavoriteReorderStartsOnlyFromHandle` | `favoriteDragHandleAt(grid, handle)` falso | grade trocada de `QListWidget` para `FavoritesListWidget`, o mesmo tipo da lateral que registra `m_dragFromHandle` na pressão e só chama `startDrag()` a partir da alça |

O teste de reordenação valida a alça (`favoriteDragHandleAt` verdadeiro nela,
falso no rótulo) e a propagação para `FavoritesModel` via `rowsMoved`.

`homeFavoriteDragReordersAndPersists` estende a cobertura: arrasta A pela alça
para depois de C, confirma a nova ordem em `homeFavorites`, na lateral
(`places`) e em um `FavoritesModel` reaberto com o mesmo `QSettings` — ou seja,
persistência após reabrir o app.

**Limitação do gesto de ponteiro:** o `QDrag` não completa o drop com
`QTest::mousePress/move/release`, nem com `QT_QPA_PLATFORM=wayland`, nem com
`ydotool` sobre o compositor Umbriel. Os testes rodam com
`QT_QPA_PLATFORM=offscreen` (`CMakeLists.txt:55`), onde
`QDragManager::drag()` não tem transporte; `QTest` injeta via `notify` e
`QDropEvent` sintético é descartado pelo `notify`. Com eventos nativos,
`ydotool` entrega movimentos e cliques ao compositor nesta sessão (após
reiniciar o `ydotoold`), mas o mapeamento absoluto/relativo não é estável o
bastante para reproduzir o `QDrag` completo; a origem/destino do drop não pôde
ser travada. Também foi tentado um injetor
XTEST próprio via XWayland (`DISPLAY=:0`, `libXtst` já instalada): o X server
aceita `XTestFakeMotionEvent`/`XTestFakeButtonEvent`, mas o XWayland não repassa
eventos sintéticos ao seat Wayland — nem um clique simples no botão
**Adicionar favorito…** chegou ao fm. A via privada também foi esgotada:
`qdnd_p.h` expõe `setCurrentTarget()`, mas não define origem nem reconstrói o
`QDrag` em curso; `QApplication::notify()` (`qapplication.cpp:2988-3046`) só
redireciona `Drop` para um alvo aceito por `DragEnter`, e `QDropEvent::source()`
(`qevent.cpp:3223`) sempre lê `QDragManager::self()->source()` — sem alvo, o
drop é descartado. `QBasicDrag` depende do transporte do backend, ausente no
`offscreen` e no Wayland sem compositor. Por isso a reordenação é exercitada
pelo mesmo caminho interno que `QAbstractItemView::dropEvent` executa no
`InternalMove` (mover o item e emitir `rowsMoved`), como em
`mainwindow_test.cpp:3290`. O gesto visual da alça até a nova posição segue
sem automação e **não** pode ser reportado como validado; a checagem da alça
cobre apenas a regressão relatada.

**Causa do arraste que "inicia mas não reordena":** no Qt 6.12.1,
`QIconModeViewBase::filterDropEvent()` (`qlistview.cpp:2904-2945`) reposiciona o
item com `moveItem()` e emite `indexesMoved`, sem chamar `dropMimeData()` — ou
seja, sem `rowsMoved`. A grade (`IconMode`) e a lateral (`ListMode`) usam
caminhos diferentes; por isso a lateral reordenava e a grade não. Correção:
`FileTab` também escuta `QListView::indexesMoved` e reconstrói a ordem a partir
das posições visuais (`visualItemRect`, ordenadas por y/x), chamando
`FavoritesModel::reorder()`, que persiste e dispara `changed()` →
`rebuildHome()`/`rebuildPlaces()`. O novo teste
`homeFavoriteVisualMoveReordersAndPersists` bloqueia `rowsMoved`, emite
`indexesMoved` e confirma grade, lateral e `QSettings` reaberto; falha sem a
correção e passa com ela.

CTest externo 7/8: único erro é `QVERIFY(createUnixSocket(socketPath))` em
`tests/operations_test.cpp:783` (`bind()` → `EPERM`), já registrado como
limitação de ambiente em
`docs/superpowers/validation/2026-11-28-operacoes-em-segundo-plano.md:187`.
`filetab_test` e `mainwindow_test` passaram. Local: 8/8 em Debug e Release.

### Validação visual (iNiR, paleta da shell)

Paleta: `/home/alvaro/.local/state/quickshell/user/generated/app-palette.json`.
Config isolada por preset em `/home/alvaro/fm-capture-workspace/config/final-<preset>`
com favoritos semente válidos (Projetos, Downloads, Documentos e um caminho
inexistente) gravados como JSON escapado no INI do `QSettings`.
Capturas finais em `/home/alvaro/fm-capture-workspace/captures/final-<preset>-{inicial,selecionado}.png`.

Janela estreita (709×1012) obtida com `umbriel msg window-set-primary-extent 0.38`,
foco via `umbriel msg window-focus <id>` e captura com `grim`. A seleção de
cartão foi obtida com `Tab`, `Tab`, `Down` (a ordem de foco observada foi
`places` → `homeFavorites` → `homeAddFavorite` → `homeLocations`).

| Preset | Cartões lidos por OCR | Locais em linhas | Seleção (px na grade) |
|---|---|---|---|
| compact | `Projetos`, `Downloads`, `Documentos`, `inexistente` + caminhos | 2 (y≈815, 859) | 3934 |
| balanced | idem | 2 (y≈815, 859) | 3934 |
| advanced | idem | 2 (y≈815, 859) | 3934 |

- Antes da correção do delegate, o OCR da grade retornava apenas glifos de
  ícone (`|`, `i`, `A`); depois, lê os quatro rótulos e os quatro caminhos,
  inclusive `inexistente` (cartão de caminho indisponível).
- A prévia vazia da Avançada foi removida do Início; por isso a faixa de
  Locais voltou a 2 linhas nos três presets (antes eram 3 na Avançada).
- O botão **Adicionar favorito…** recebe foco após a grade e antes dos Locais;
  a borda com `Highlight` (#cc925c) aparece nos três presets. A ordem
  grade → botão → Locais também é asserção automatizada em
  `homeTabFocusOrderReachesAddButtonAndLocations` via `QApplication::focusWidget()`.
- O cartão de caminho inexistente é desenhado com `LinkVisited`/
  `PlaceholderText` da paleta ativa, sem cor literal no delegate.
- A seleção de cartão usa `Highlight`/`HighlightedText` via `opt.palette`
  (3934 px de diferença na região da grade entre a captura inicial e a
  selecionada). `ydotool` aborta com `stack smashing detected` neste
  compositor; a navegação por teclada via `wtype` foi usada no lugar.
- `fm 'fm://inicio'` abre com título **Início**, `currentDirectory()` na
  pasta pessoal e Nova janela apontando para a pasta pessoal.

### Estado naquele recorte

- Correções da revisão commitadas e publicadas no PR #25.
- Bench pareado refeito em duas sessões: regime aquecido ≤ 180 ms nos dois
  lados, Δ mediano +4 ms; primeira bateria da sessão oscila 190–200 ms em
  ambos os binários. Exceção aceita explicitamente pelo usuário; gate
  encerrado.
- Correção do drop em `IconMode` publicada: `indexesMoved` agora sincroniza
  modelo, lateral e persistência; coberta por teste que falha sem o fix.
- Gesto manual no Wayland pendente naquele momento: arraste da alça na grade,
  ordem na grade/lateral e persistência após reiniciar. A lateral foi
  reportada como funcional pelo usuário; a grade foi removida no recorte
  seguinte, encerrando esse item.
- CTest 8/8 em Debug e Release; `git diff --check` limpo; builds sem warnings.
- PR #25 permanece aberto com `Refs #9`; Issue #9 permanece aberta; nenhum
  merge sem aprovação explícita.

## Estado final do recorte atual

- Início com apenas Locais (`61af43f`) e adição de favoritos pelo menu único
  da lateral (`2284ad0`); o botão e a grade do Início não existem mais.
- Gates finais: `git diff --check` limpo, builds Release/Debug sem warnings e
  8/8 nos dois conjuntos de testes. Bench final: mediana 140,5 ms contra o
  limite de 180 ms, aprovado nesta execução (regime `performance`).
- Cobertura automatizada dos quatro caminhos do menu da lateral nos três
  presets, da lista vazia, da reabertura do `QSettings` e da preservação da
  ação **★ Fixar nos favoritos** no menu da pasta. Gesto manual da lateral
  validado pelo usuário; gesto manual da grade fora do escopo.
- PR #25 (`feat/pagina-inicio` → `main`) permanece OPEN com `Refs #9` na
  primeira linha; Issue #9 permanece aberta com recentes, lixeira e
  preferência de abertura como pendências. Sem merge sem aprovação explícita.
