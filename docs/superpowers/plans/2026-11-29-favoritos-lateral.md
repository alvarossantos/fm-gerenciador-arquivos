# Favoritos na lateral Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Remover a grade de favoritos do Início e concentrar as pastas fixadas na lateral, com adição por clique direito e por teclado.

**Architecture:** `FileTab` continua dono da página Início e da lateral; `FavoritesModel` continua sendo a única fonte de favoritos e persistência. O Início passa a construir só `homeLocations`. O menu da lateral passa a ter um único ponto de montagem, com a ação de adicionar sempre presente e as ações de item anexadas quando o clique cai num favorito.

**Tech Stack:** C++ / Qt 6.12.1 / CMake / QtTest / QSettings via `FavoritesModel` / hooks `setFixPathDialogHookForTests` e `setPlacesMenuHookForTests` / `gh` CLI.

**Spec:** `docs/superpowers/specs/2026-11-29-favoritos-lateral-design.md`

## Global Constraints

- Qt 6.12.1; sem novas dependências, injetores ou APIs privadas do Qt.
- Presets obrigatórios: `Compact`, `Balanced`, `Advanced`.
- Nomes exatos: `Adicionar pasta aos favoritos…`, `★ Fixar nos favoritos`; `objectName` da nova ação: `favoriteAddAction`.
- Mesmo `FavoritesModel` para os dois caminhos de adicionar; ordem/ações/persistência atuais inalterados.
- PR #25 mantém `Refs #9` na primeira linha; sem merge sem aprovação explícita. Issue #9 permanece aberta (recentes, lixeira, preferência de abertura).
- Gates: `git diff --check` limpo; Debug 8/8; Release sem warnings e 8/8; bench 7 rodadas, descartar a 1ª, mediana das 6 contra 180 ms.

## Review Focus

- Clique direito em espaço vazio da lateral com lista de favoritos vazia → `favoriteAddAction` presente e habilitado. Teste: Task 2, step 1.
- `Menu` e `Shift+F10` na lateral sem favorito selecionado → mesma ação disponível. Teste: Task 2, step 1.
- Presets escondem seções diferentes → ação não pode depender de item visível ou de seção `favorites`. Teste: Task 2, step 1.
- Pasta adicionada pelo seletor reaparece na lateral após reabrir `QSettings`. Teste: Task 2, step 1.
- `★ Fixar nos favoritos` continua adicionando direto a pasta do painel, sem diálogo. Teste: Task 2, step 4.

---

### Task 1: Início só com Locais

**Files:**
- Modify: `src/FileTab.h` (remove `m_homeFavorites`, `m_homeAddFavorite`, `addHomeFavorite()`, `applyHomeFavoriteOrder()`, `applyHomeFavoriteVisualOrder()`)
- Modify: `src/FileTab.cpp:696-782` (construção da página), `src/FileTab.cpp:1300-1384` (`rebuildHome()`), `src/FileTab.cpp:1411-1450` (métodos de ordem), `src/FileTab.cpp:1805-1877` (`eventFilter`)
- Modify: `tests/filetab_test.cpp:414-426` (slots) e `tests/filetab_test.cpp:3717-4183` (implementações)
- Modify: `tests/mainwindow_test.cpp:3676-3748`
- Test: `tests/filetab_test.cpp`

**Interfaces:**
- Consumes: `FileTab::HomeRoute`, `homeLocations`, `places`, `FavoritesModel::items()`.
- Produces: página `homePage` sem `homeFavorites` nem `homeAddFavorite`; `homeLocations` é o único widget com foco no Início.

- [ ] **Step 1: Escrever o teste que falha**

Adicionar slot `homeShowsOnlyLocations()` em `tests/filetab_test.cpp` com:
```cpp
FileTab tab(dir.path());
auto *page = tab.findChild<QWidget *>(QStringLiteral("homePage"));
auto *grid = tab.findChild<QListWidget *>(QStringLiteral("homeFavorites"));
auto *add = tab.findChild<QPushButton *>(QStringLiteral("homeAddFavorite"));
auto *chips = tab.findChild<QListWidget *>(QStringLiteral("homeLocations"));
QVERIFY(page);
QVERIFY(!grid);
QVERIFY(!add);
QVERIFY(chips);
QVERIFY(chips->count() >= 1);
```

- [ ] **Step 2: Rodar e confirmar falha**

Run: `cd /tmp/opencode/fm-favoritos/build-release && ./filetab_test homeShowsOnlyLocations`
Expected: FAIL em `QVERIFY(!grid)`.

- [ ] **Step 3: Remover a grade do Início**

Em `src/FileTab.cpp`, remover `favoritesLabel`, `m_homeFavorites` (viewMode, drag/drop, delegate, connects de `itemClicked`/`customContextMenuRequested`/`rowsMoved`/`indexesMoved`), `m_homeAddFavorite`, os dois `setTabOrder`, os `addWidget` correspondentes, os blocos do `eventFilter` para `m_homeFavorites` e `m_homeAddFavorite`, `addHomeFavorite()`, `applyHomeFavoriteOrder()` e `applyHomeFavoriteVisualOrder()`. `rebuildHome()` passa a limpar/preencher apenas `m_homeLocations` e a zerar `m_rebuildingHome`. Remover `#include <algorithm>` e `#include <QPair>` se ficarem sem uso. Remover a conexão `FavoritesModel::changed → rebuildHome()`; manter `changed → rebuildPlaces()`. Em `src/FileTab.h`, remover os membros e declarações correspondentes.

- [ ] **Step 4: Ajustar os testes que dependiam da grade**

Remover os slots e implementações: `homeFavoritesFollowModelAndCardOpens`, `homeFavoriteLabelClickOpensPath`, `homeFavoriteReorderStartsOnlyFromHandle`, `homeFavoriteDragReordersAndPersists`, `homeFavoriteVisualMoveReordersAndPersists`, `homeKeyboardEditsFavorites`, `homeFavoriteContextMenuHasFavoriteActions`, `homeAddButtonAddsFavoriteWithHook`, `homeRebuildsOnModelMutation`. Renomear `homeTabFocusOrderReachesAddButtonAndLocations` para `homeTabFocusOrderStartsAtLocations`: um `Tab` a partir do `homeTitle` deve focar `homeLocations`. Manter `homeRouteIsNavigableAndRecordedInHistory`, `homeRouteDoesNotDuplicateHistory` e `homeLocationsOnlyShowExistingPlaces`.

Em `tests/mainwindow_test.cpp`, adaptar `favoritesSyncBetweenHomeSidebarAndTabs` para `favoritesSyncAcrossSidebarAndTabs`: remover o `grid` e conferir só o `places` de cada aba. Em `homeWidgetsInheritActivePalette`, remover `homeAddFavorite` e suas asserções, mantendo `homePage` e a paleta.

- [ ] **Step 5: Rodar testes e confirmar passagem**

Run: `cd /tmp/opencode/fm-favoritos/build-release && ./filetab_test homeShowsOnlyLocations && ctest --test-dir /tmp/opencode/fm-favoritos/build-release --output-on-failure`
Expected: PASS no novo teste e 8/8 no CTest.

- [ ] **Step 6: Commit**

```bash
cd /tmp/opencode/fm-favoritos
git add src/FileTab.h src/FileTab.cpp tests/filetab_test.cpp tests/mainwindow_test.cpp
git commit -m "refactor: Início mostra apenas Locais"
```

---

### Task 2: Menu único da lateral com adição e teclado

**Files:**
- Modify: `src/FileTab.h` (declara `addFavoriteViaDialog()`, `appendFavoriteActions(QMenu *, QListWidgetItem *)`, `showPlacesContextMenu(const QPoint &)`)
- Modify: `src/FileTab.cpp` (`addHomeFavorite()` → `addFavoriteViaDialog()`; `execFavoriteMenu()` → `appendFavoriteActions()`; `showPlacesContextMenu()`; ramo `m_places` do `eventFilter`)
- Modify: `tests/filetab_test.cpp` (novos slots `placesMenuOffersAddFavoriteWithoutFavorites` e `placesAddedFavoriteSurvivesReopen`)
- Test: `tests/filetab_test.cpp`

**Interfaces:**
- Consumes: `FavoritesModel::add()`, `fixPathDialogHook`, `placesMenuHook(QMenu *, int index)`, `FavoriteIndexRole`, `setPlacesForTests()`.
- Produces: `favoriteAddAction` (`QAction`) em todo menu da lateral; `void showPlacesContextMenu(const QPoint &pos, QListWidgetItem *target = nullptr)` usa `target` — não `itemAt(pos)` — para decidir as ações de favorito; `appendFavoriteActions()` anexa as ações de um favorito; `index == -1` quando não há alvo de favorito.

- [ ] **Step 1: Escrever os testes que falham**

`placesMenuOffersAddFavoriteWithoutFavorites()`: para cada `preset` em `{Compact, Balanced, Advanced}`, chamar `tab.applyUiPreferences(defaultUiPreferences(preset))` com `FavoritesModel` vazio; registrar `setPlacesMenuHookForTests` que guarda o `QMenu*` e lê `actionByObjectName(menu, "favoriteAddAction")`; disparar o menu de duas formas — (a) `QContextMenuEvent` no viewport de `places` sobre item não-favorito e sobre espaço vazio, (b) teclado com `places->setCurrentItem(nullptr)` (limpar explicitamente: `clearSelection()` mantém o item corrente no Qt), `QVERIFY(!places->currentItem())`, então `QTest::keyClick(places, Qt::Key_Menu)` e `QTest::keyClick(places, Qt::Key_F10, Qt::ShiftModifier)`. Em cada caso: `QVERIFY(action); QVERIFY(action->isEnabled()); QCOMPARE(action->text(), QString::fromUtf8("Adicionar pasta aos favoritos…"));`. Um dos casos deve acionar o `action` com `setFixPathDialogHookForTests` retornando uma pasta existente e confirmar `model.items()` com essa pasta.

Acrescentar ao mesmo slot um caso de não-regressão: com um favorito presente sob o centro da área visível, chamar `places->setCurrentItem(nullptr)`, disparar `Qt::Key_Menu` e confirmar que `favoriteAddAction` aparece e que **nenhuma** ação de item (`favoriteOpenAction`, `favoriteFixAction`, `favoriteRemoveAction`) está no menu — o centro da área visível serve só para posicionar, não para escolher alvo.

`placesAddedFavoriteSurvivesReopen()`: usar `QSettings config(... IniFormat)`, `FavoritesModel model(&config)`; adicionar a pasta pelo hook do menu da lateral; `config.sync()`; abrir `QSettings reopened(config.fileName(), QSettings::IniFormat)`, `FavoritesModel reopenedModel(&reopened)`, nova `FileTab tab2(dir.path())`, `tab2.setFavorites(&reopenedModel)`, e confirmar que `places` contém item com `Qt::UserRole == QDir::cleanPath(pasta)`.

- [ ] **Step 2: Rodar e confirmar falha**

Run: `cd /tmp/opencode/fm-favoritos/build-release && ./filetab_test placesMenuOffersAddFavoriteWithoutFavorites`
Expected: FAIL — ação `favoriteAddAction` ausente (menu atual retorna cedo quando `itemAt()` não é favorito).

- [ ] **Step 3: Implementar o menu único e o seletor reutilizável**

Reintroduzir o seletor removido na Task 1 como `void FileTab::addFavoriteViaDialog()`: mesmo corpo do antigo `addHomeFavorite()` (`fixPathDialogHook` ou `QFileDialog::getExistingDirectory`, `m_favorites->add()`, mensagens de duplicata/erro). Declará-lo em `src/FileTab.h`.

Extrair de `execFavoriteMenu()` o método `void FileTab::appendFavoriteActions(QMenu *menu, QListWidgetItem *item)`: se `item` nulo ou sem `FavoriteIndexRole` válido, retornar sem nada; caso contrário adicionar `favoriteOpenAction`, `favoriteOpenNewTabAction`, `favoriteMoveUpAction`, `favoriteMoveDownAction`, `favoriteFixAction`, `favoriteRemoveAction` com os mesmos textos, `objectName`, `enabled` e handlers de hoje.

`void FileTab::showPlacesContextMenu(const QPoint &pos, QListWidgetItem *target = nullptr)`: criar `QMenu menu(this)`; sempre adicionar `menu.addAction(tr("Adicionar pasta aos favoritos…"), this, [this] { addFavoriteViaDialog(); })` com `objectName = "favoriteAddAction"`; chamar `appendFavoriteActions(&menu, target)` — **nunca** `m_places->itemAt(pos)`; chamar `placesMenuHook(&menu, target && target->data(FavoriteIndexRole).isValid() ? target->data(FavoriteIndexRole).toInt() : -1)`; `menu.exec(m_places->viewport()->mapToGlobal(pos))`.

No `connect` de `customContextMenuRequested` de `m_places`, chamar `showPlacesContextMenu(pos, m_places->itemAt(pos))`. No `eventFilter`, ramo `m_places`: `Menu`/`Shift+F10` — se houver `currentItem()`, usar `visualItemRect(current).center()` e passar `current` como `target`; senão usar `viewport()->rect().center()` **apenas para posicionar** e passar `nullptr` como `target`, mesmo que exista um favorito sob esse ponto. Remover a condição que exigia `FavoriteIndexRole` para abrir o menu. Manter o tratamento de `Space`/`Enter` no cabeçalho `favorites`. Remover `execFavoriteMenu()` se não houver mais chamadores.

- [ ] **Step 4: Rodar testes e confirmar passagem**

Run: `cd /tmp/opencode/fm-favoritos/build-release && ./filetab_test placesMenuOffersAddFavoriteWithoutFavorites && ./filetab_test placesAddedFavoriteSurvivesReopen && ctest --test-dir /tmp/opencode/fm-favoritos/build-release --output-on-failure && ctest --test-dir /tmp/opencode/fm-favoritos/build-debug --output-on-failure`
Expected: PASS nos dois testes; 8/8 em Debug e Release.

- [ ] **Step 5: Confirmar que o pin da pasta permanece**

Run: `cd /tmp/opencode/fm-favoritos/build-release && ./mainwindow_test favoritePinActionUpdatesEveryTab && ./mainwindow_test fixActionDisabledWhenAlreadyFavorite && ./mainwindow_test favoritesSurviveRestart`
Expected: PASS — `★ Fixar nos favoritos` continua adicionando direto, sem diálogo, no mesmo `FavoritesModel`.

- [ ] **Step 6: Commit**

```bash
cd /tmp/opencode/fm-favoritos
git add src/FileTab.h src/FileTab.cpp tests/filetab_test.cpp
git commit -m "feat: adiciona pastas pelo menu da lateral em todos os presets"
```

---

### Task 3: Validação final, documentação e PR/Issue

**Files:**
- Modify: `docs/superpowers/validation/2026-11-29-pagina-inicio.md`
- Modify: descrições de Issue #9 e PR #25 via `gh`
- Test: gate completo + bench

**Interfaces:**
- Consumes: binário final `build-release/fm`, documentação de validação, `gh` autenticado.

- [ ] **Step 1: Rodar gates**

```bash
cd /tmp/opencode/fm-favoritos
git diff --check
cmake --build build-release -j$(nproc)
cmake --build build-debug -j$(nproc)
ctest --test-dir build-release --output-on-failure
ctest --test-dir build-debug --output-on-failure
```
Expected: diff limpo, builds sem `warning`/`error`, 8/8 em ambos.

- [ ] **Step 2: Rodar o benchmark final**

```bash
cd /tmp/opencode/fm-favoritos/build-release
for i in 1 2 3 4 5 6 7; do ./fm --bench 2>&1 | tail -1; done
```
Descartar a 1ª rodada; calcular mediana das 6 restantes e comparar com 180 ms. Registrar as 7 linhas e a mediana no doc de validação.

- [ ] **Step 3: Atualizar o doc de validação**

Em `docs/superpowers/validation/2026-11-29-pagina-inicio.md`: remover o arraste da grade do Início dos critérios; substituir pela cobertura do menu único da lateral (clique direito + `Menu`/`Shift+F10`, 3 presets, lista vazia, reabertura); manter o registro do bench pareado anterior como histórico e acrescentar o resultado final; registrar que a lateral já foi validada pelo usuário e que o gesto manual da grade saiu do escopo.

- [ ] **Step 4: Atualizar Issue #9 e PR #25**

Issue #9: escopo agora é Início com Locais + favoritos na lateral com os dois caminhos de adicionar; pendências: recentes, lixeira e preferência de abertura; critérios de aceite ajustados. PR #25: primeira linha `Refs #9 — pagina Inicio com Locais e favoritos na lateral.`; remover a grade do Início e o arraste dos critérios; listar gates e a mediana do bench final; reforçar "sem merge sem aprovação explícita".

```bash
gh issue edit 9 --repo alvarossantos/fm-gerenciador-arquivos --body-file /tmp/opencode/fm-drag/issue9-body.md
gh pr edit 25 --repo alvarossantos/fm-gerenciador-arquivos --body-file /tmp/opencode/fm-drag/pr25-body.md
```

- [ ] **Step 5: Commit e publicar**

```bash
cd /tmp/opencode/fm-favoritos
git add docs/superpowers/validation/2026-11-29-pagina-inicio.md
git commit -m "docs: validação final do recorte Início/Locais e favoritos na lateral"
git push origin feat/pagina-inicio
```
Expected: PR #25 permanece `OPEN`; Issue #9 permanece aberta; sem merge.
