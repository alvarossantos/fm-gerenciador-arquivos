# Favoritos Persistentes — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Persistir favoritos compartilhados entre abas na lateral do fm, com fixar/reordenar/remover/corrigir visíveis nos três presets.

**Architecture:** `FavoritesModel` pertence à `MainWindow` e é a única fonte da verdade; cada `FileTab` recebe o ponteiro, reconstrói sua `QListWidget` a partir dele e reage a `changed()`. A ordem visual nunca é persistida diretamente: `rowsMoved` converte a nova ordem em índices do modelo e chama `reorder()`.

**Tech Stack:** C++17, Qt 6.12.1 Widgets/Test, CMake/CTest, `QSettings` + `QJsonDocument`.

**Spec:** `docs/superpowers/specs/2026-11-29-favoritos-persistentes-design.md`

## Global Constraints

- Branch `feat/favoritos-persistentes`, base `main` em `9ef8a3d`; sem push direto em `main`.
- Nenhuma dependência nova. `-Wall -Wextra` no alvo `fm`; build Release sem warnings.
- Chave de persistência exata: `favorites/items`, JSON array de `{"path":…, "label":…}`.
- `QSettings("fm", "fm")`; testes usam `TempConfig` (`XDG_CONFIG_HOME` temporário).
- Testes com `QT_QPA_PLATFORM=offscreen`; diálogos substituídos por hooks de teste.
- `build-debug/` preservado. Merge do PR só após aprovação explícita.
- Sem `QSKIP`; nenhum teste pode depender de caminho real do usuário.

## Review Focus

- Rótulo Unicode e caminho com espaços sobrevivem ao JSON e à exibição — `addKeepsUnicodeLabelAndSpacedPath` (Task 1).
- Corrigir para caminho já fixado não pode duplicar nem rebaixar outro favorito — `setPathRejectsDuplicate` (Task 1) e `fixDuplicateShowsStatusAndKeepsItem` (Task 3).
- Caminho que desaparece com a janela aberta continua visível e sinalizado no próximo rebuild — `brokenFavoriteAfterExternalRemoval` (Task 2).
- Arraste não pode reordenar itens que não são favoritos — `nonFavoriteItemsRejectDragAndDrop` (Task 4).
- JSON corrompido não impede a abertura da janela — `mainwindowOpensWithCorruptedFavorites` (Task 2).

---

### Task 1: Modelo e persistência

**Files:**
- Create: `src/FavoritesModel.h`, `src/FavoritesModel.cpp`, `tests/favorites_test.cpp`
- Modify: `CMakeLists.txt` (alvo `fm` + novo alvo `favorites_test`)

**Interfaces:**
- Consumes: nada.
- Produces:
  - `struct FavoritesModel::Favorite { QString path; QString label; };`
  - `explicit FavoritesModel(QSettings *settings = nullptr, QObject *parent = nullptr);` (não possui `settings` externo)
  - `QVector<Favorite> items() const`, `int count() const`, `bool isAvailable(int index) const`
  - `bool add(const QString &path, const QString &label = {})`, `bool remove(int index)`
  - `bool move(int from, int to)`, `bool reorder(const QVector<int> &order)`, `bool setPath(int index, const QString &path)`
  - `void changed()` emitido após toda mutação válida
  - `FavoritesModel::Favorite` comparável por `path` e `label` no teste

- [ ] **Step 1: Write the failing tests**

`tests/favorites_test.cpp` (classe `FavoritesModelTest`, `Q_OBJECT`, caso `initTestCase` com `qputenv("XDG_CONFIG_HOME", QTemporaryDir)`):

```cpp
void addPersistsAndEmitsChanged();
void addRejectsDuplicateRootAndEmpty();
void addKeepsUnicodeLabelAndSpacedPath();
void moveAndReorderPreserveLabels();
void setPathRejectsDuplicate();
void setPathKeepsLabelAndPosition();
void malformedJsonStartsEmpty();
void isAvailableUsesDirectory();
```

Asserções obrigatórias: `add("/tmp/fm-a", "A")` e `add("/tmp/fm-b", "B")` → `count()==2`, ordem A,B, 2 emissões de `changed()`; reconstruir modelo com o mesmo `QSettings` → mesma ordem/rótulos; `add("")`, `add("/")` e segunda `add("/tmp/fm-a/")` → `false`, `count()` inalterado; `add("/tmp/área com espaço", "Rótulo Ω")` → rótulo e path exatos após reconstruir; após `move(0,2)` em A,B,C a ordem é B,C,A e `reorder({2,0,1})` devolve A,B,C com rótulos originais; `setPath(0,"/tmp/fm-b")` com B já fixado → `false` e estado intacto; `setPath(0,"/tmp/fm-c")` → path novo, rótulo e índice preservados; `settings.setValue("favorites/items","{")` → `count()==0`; diretório existente vs. inexistente em `isAvailable()`.

- [ ] **Step 2: Run test to verify it fails**

Run: `cmake -S . -B build-debug -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON && cmake --build build-debug -j4 && ctest --test-dir build-debug -R favorites_test -V`
Expected: FAIL — `favorites_test` ainda não existe / símbolos ausentes.

- [ ] **Step 3: Implement `FavoritesModel`**

`add()`: `QDir::cleanPath`, rejeitar vazio/`/`/duplicata, rótulo padrão `QFileInfo(path).fileName()` com home → `"Pasta pessoal"`. `remove()`, `move()`, `reorder()`: validar índices antes de mutar. `setPath()`: validar existência e duplicata, alterar só `path`. Serializar com `QJsonArray` → `QJsonDocument::toJson(Compact)` em `favorites/items`; `sync()` após gravar; carregar com `QJsonDocument::fromJson`, ignorando entradas inválidas e duplicatas. Nenhum `QMessageBox` no modelo.

- [ ] **Step 4: Run test to verify it passes**

Run: `cmake --build build-debug -j4 && ctest --test-dir build-debug -R favorites_test -V`
Expected: PASS (8 casos + `initTestCase`/`cleanupTestCase`).

- [ ] **Step 5: Commit**

```bash
git add src/FavoritesModel.h src/FavoritesModel.cpp tests/favorites_test.cpp CMakeLists.txt
git commit -m "feat: adiciona modelo de favoritos persistido em QSettings"
```

---

### Task 2: Injeção na janela e renderização na lateral

**Files:**
- Modify: `src/MainWindow.h`, `src/MainWindow.cpp`, `src/FileTab.h`, `src/FileTab.cpp`, `CMakeLists.txt`, `tests/mainwindow_test.cpp`

**Interfaces:**
- Consumes: `FavoritesModel` e API da Task 1.
- Produces:
  - `FavoritesModel *MainWindow::favorites();`
  - `void FileTab::setFavorites(FavoritesModel *model);`
  - `static constexpr int FileTab::FavoriteIndexRole = Qt::UserRole + 3;`
  - `void FileTab::toggleFavoritesSection();` (slot privado, invocável por `QMetaObject::invokeMethod`)
  - `using FixPathDialogHook = std::function<QString(const QString &)>; void setFixPathDialogHookForTests(FixPathDialogHook hook);`
  - `src/FavoritesModel.cpp` incluído nos alvos `fm`, `filetab_test` e `mainwindow_test`

- [ ] **Step 1: Write the failing tests**

Novos casos em `tests/mainwindow_test.cpp`, usando `TempConfig`, `QTemporaryDir root` e `MainWindow w(root.path())`:

```cpp
void favoritesAppearInAllTabsAndPresets();
void compactShowsFavoritesSectionHideTab();
void brokenFavoriteAfterExternalRemoval();
void mainwindowOpensWithCorruptedFavorites();
```

- `favoritesAppearInAllTabsAndPresets`: `w.favorites()->add(dirA,"A")`; criar 2ª aba com `findAction(&w,"Nova aba")->trigger()`; em ambos `findChildren<FileTab*>()` o `places` contém item com `Qt::UserRole==dirA` e `FavoriteIndexRole==0`. Repetir para Equilibrada e Avançada via `choosePreset`.
- `compactShowsFavoritesSectionHideTab`: `choosePreset(&w,"Compacta")`; item de seção com `PlaceGroupRole=="favorites"` e texto contendo `Favoritos (1)` está visível; seção `tab` está oculta; `QMetaObject::invokeMethod(tab,"toggleFavoritesSection")` esconde o item do favorito e segunda chamada mostra.
- `brokenFavoriteAfterExternalRemoval`: criar `dir` com `QDir().mkpath`, fixar, remover com `QDir().rmdir`, chamar `w.favorites()->add(outro,"gatilho")`; item do favorito quebrado continua na lista, com `!(flags() & Qt::ItemIsEnabled)` e `toolTip().contains("Caminho indisponível")`.
- `mainwindowOpensWithCorruptedFavorites`: `QSettings("fm","fm").setValue("favorites/items","{")`; `MainWindow w(...)` abre sem crash e a lista não contém itens de favorito.

- [ ] **Step 2: Run test to verify it fails**

Run: `cmake --build build-debug -j4 && ctest --test-dir build-debug -R mainwindow_test -V`
Expected: FAIL — `favorites()` e `setFavorites()` não existem.

- [ ] **Step 3: Own the model and rebuild the sidebar from it**

Em `MainWindow`: membro `FavoritesModel m_favorites`, accessor `favorites()`, `tab->setFavorites(&m_favorites)` em `addTab()` antes de `applyUiPreferences()`. Em `FileTab`: membro `FavoritesModel *m_favorites`, `m_favoritesCollapsed`, `m_rebuilding`; conectar `m_favorites->changed()` a `rebuildPlaces()`. Extrair o corpo atual de `applyUiPreferences()` que reconstrói `m_places` para `rebuildPlaces()`; `applyUiPreferences()` chama `rebuildPlaces()` no fim. Em `rebuildPlaces()`: preservar só entradas com `PlaceGroupRole=="places"`, adicionar seção `favorites` na Compacta e itens de favorito com `FavoriteIndexRole` e grupo `favorites`/`tab` conforme o preset; caminho indisponível → `dialog-warning`, tool-tip e remoção de `Qt::ItemIsEnabled`. Usar delegate local `FavoriteDelegate` em `FileTab.cpp` para desenhar rótulo e caminho em duas linhas.

- [ ] **Step 4: Run test to verify it passes**

Run: `cmake --build build-debug -j4 && ctest --test-dir build-debug -R "favorites_test|mainwindow_test" -V`
Expected: PASS, sem regressão nos casos existentes de places/preset.

- [ ] **Step 5: Commit**

```bash
git add src/MainWindow.h src/MainWindow.cpp src/FileTab.h src/FileTab.cpp CMakeLists.txt tests/mainwindow_test.cpp
git commit -m "feat: mostra favoritos compartilhados na lateral dos três presets"
```

---

### Task 3: Ações de fixar, corrigir, remover e mover

**Files:**
- Modify: `src/FileTab.h`, `src/FileTab.cpp`, `tests/mainwindow_test.cpp`

**Interfaces:**
- Consumes: `MainWindow::favorites()`, `FileTab::FavoriteIndexRole`, `FixPathDialogHook` da Task 2.
- Produces:
  - `using PlacesMenuHook = std::function<void(QMenu *, int)>; void setPlacesMenuHookForTests(PlacesMenuHook hook);`
  - Ações do menu da lateral com `objectName`: `favoriteOpenAction`, `favoriteOpenNewTabAction`, `favoriteMoveUpAction`, `favoriteMoveDownAction`, `favoriteFixAction`, `favoriteRemoveAction`
  - Ação do menu de contexto com `objectName`: `favoritePinAction`
  - Textos exatos: `★ Fixar nos favoritos`, `Corrigir caminho…`, `Remover favorito`, `Mover para cima`, `Mover para baixo`, `Abrir`, `Abrir em nova aba`
  - Status: `Caminho já está nos favoritos`, `Caminho indisponível`, `Favorito fixado`, `Favorito removido`

- [ ] **Step 1: Write the failing tests**

```cpp
void fixFromContextMenuUpdatesBothTabs();
void fixActionDisabledWhenAlreadyFavorite();
void moveAndRemoveFromPlacesMenuSyncTabs();
void fixBrokenPathKeepsLabelAndPosition();
void fixDuplicateShowsStatusAndKeepsItem();
```

Use `setContextMenuHookForTests` + `openEmptyContextMenu(tab)` (helpers existentes) para achar `favoritePinAction` por `objectName()` e dispará-lo; use `setPlacesMenuHookForTests` com `places->setCurrentItem(item)` e emissão de `customContextMenuRequested` para abrir o menu do favorito. `QScopeGuard` restaura os hooks. `setFixPathDialogHookForTests` retorna o novo caminho ou `{}` para cancelar.

Asserções: fixar na aba 0 cria item na aba 1; `favoritePinAction` desabilitado quando o caminho atual já está fixado; `Mover para baixo` troca a ordem no modelo e nas duas abas; `Remover favorito` reduz `count()` e remove das duas abas; corrigir item quebrado no índice 1 preserva rótulo e índice, reabilita o item e limpa o tool-tip; corrigir para caminho duplicado mantém estado e publica `Caminho já está nos favoritos` no `QStatusBar`.

- [ ] **Step 2: Run test to verify it fails**

Run: `cmake --build build-debug -j4 && ctest --test-dir build-debug -R mainwindow_test -V`
Expected: FAIL — hooks e ações não existem.

- [ ] **Step 3: Implement the actions**

- [ ] **Step 3.1: Fixar**

Em `showContextMenu()`, adicionar `★ Fixar nos favoritos` nos ramos de seleção vazia (usa `m_path`) e de uma única pasta (usa `first`); `objectName="favoritePinAction"`, desabilitado se `m_favorites` contém o caminho; ao disparar, `m_favorites->add(path)` e `emit statusMessage(tr("Favorito fixado"))`.

- [ ] **Step 3.2: Menu da lateral**

Conectar `m_places->customContextMenuRequested` a slot que, para o item atual com `FavoriteIndexRole` válido, monta `QMenu` com as seis ações na ordem da lista de textos acima, define `objectName` em cada uma, desabilita `Mover para cima`/`Mover para baixo` nas bordas e chama `PlacesMenuHook` com o índice antes de `exec()`. `Corrigir caminho…` chama o hook de diálogo (padrão: `QFileDialog::getExistingDirectory`) e só chama `setPath()` quando o retorno não é vazio; falha publica `Caminho já está nos favoritos`. `Remover favorito` chama `remove()` e publica `Favorito removido`.

- [ ] **Step 3.3: Atalhos**

Instalar `eventFilter` em `m_places` para `Alt+Key_Up`/`Alt+Key_Down` com favorito selecionado, chamando `move(index,index∓1)`; setas sem modificador continuam navegando.

- [ ] **Step 4: Run test to verify it passes**

Run: `cmake --build build-debug -j4 && ctest --test-dir build-debug -R "favorites_test|mainwindow_test" -V`
Expected: PASS.

- [ ] **Step 5: Commit**

```bash
git add src/FileTab.h src/FileTab.cpp tests/mainwindow_test.cpp
git commit -m "feat: fixar, corrigir, remover e mover favoritos pela interface"
```

---

### Task 4: Reordenação por arraste, persistência após reinício e gates

**Files:**
- Modify: `src/FileTab.cpp`, `tests/mainwindow_test.cpp`, `docs/superpowers/validation/2026-11-29-favoritos-persistentes.md` (create)

**Interfaces:**
- Consumes: `FavoritesModel::reorder()` da Task 1, hooks da Task 3.
- Produces: nenhuma API nova.

- [ ] **Step 1: Write the failing tests**

```cpp
void dragReorderPersistsAndSyncsTabs();
void nonFavoriteItemsRejectDragAndDrop();
void favoritesSurviveRestart();
```

- `dragReorderPersistsAndSyncsTabs`: semear A,B,C; `QMetaObject::invokeMethod(places,"rowsMoved", Q_ARG(QModelIndex,QModelIndex()), Q_ARG(int,0), Q_ARG(int,1), Q_ARG(QModelIndex,QModelIndex()), Q_ARG(int,2))` na aba 0; ordem do modelo vira B,C,A; aba 1 mostra B,C,A; `QSettings("fm","fm").value("favorites/items")` contém B,C,A nessa ordem.
- `nonFavoriteItemsRejectDragAndDrop`: itens de seção e de `places` têm `!(flags() & (Qt::ItemIsDragEnabled | Qt::ItemIsDropEnabled))`; favoritos têm ambos.
- `favoritesSurviveRestart`: dentro de `TempConfig`, fixar via `favoritePinAction`, reordenar via `favoriteMoveDownAction`, destruir `MainWindow`, construir outra e conferir ordem/rótulos.

- [ ] **Step 2: Run test to verify it fails**

Run: `cmake --build build-debug -j4 && ctest --test-dir build-debug -R mainwindow_test -V`
Expected: FAIL — `rowsMoved` ainda não está conectado.

- [ ] **Step 3: Implement drag reorder**

Habilitar `InternalMove`/`MoveAction` somente em itens de favorito (Task 2 já garante as flags). Conectar `QListWidget::rowsMoved`: se `m_rebuilding`, retornar; caso contrário, percorrer a lista na ordem atual coletando `FavoriteIndexRole` dos favoritos e chamar `m_favorites->reorder(order)`. `changed()` dispara `rebuildPlaces()` e realinha os dois lados. Nenhuma escrita direta no `QSettings` fora do modelo.

- [ ] **Step 4: Run all gates**

Run (cada comando separado, registrar saída no doc de validação):

```bash
git diff --check
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON && cmake --build build-release -j4
ctest --test-dir build-release -V
ctest --test-dir build-debug -V
```

Expected: `git diff --check` vazio; Release sem warnings; 7/7 alvos em ambos.

- [ ] **Step 5: Bench e validação visual**

Executar 7 rodadas de `XDG_CONFIG_HOME=<temp> QT_QPA_PLATFORM=offscreen ./build-release/fm --bench <temp>`; descartar a primeira; registrar a mediana das seis e comparar com 180 ms. Validar visualmente os três presets no iNiR com a paleta da shell e registrar no doc de validação.

- [ ] **Step 6: Commit**

```bash
git add src/FileTab.cpp tests/mainwindow_test.cpp docs/superpowers/validation/2026-11-29-favoritos-persistentes.md
git commit -m "test: cobre reordenação, persistência e gates dos favoritos"
```

---

## Handoff

Ao concluir Task 4: revisar o diff completo, abrir PR para `main` referenciando a Issue #9 sem fechá-la (este é o primeiro de vários recortes), aguardar aprovação explícita antes de qualquer merge. Página inicial, recentes e lixeira ficam para o próximo spec/PR.
