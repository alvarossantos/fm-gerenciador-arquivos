# Página Início Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Transformar os favoritos já persistentes em uma página Início editável dentro do `FileTab`, com rota `fm://inicio`, Voltar pelo histórico existente e sincronização com a lateral nos três presets.

**Architecture:** `FileTab` ganha um terceiro widget no `QStackedWidget` (`homePage`) e aceita a rota virtual em `goTo()`, mantendo `m_realPath` separado do caminho exibido. `FavoritesModel` continua sendo a única fonte da verdade; `changed()` reconstrói grade e lateral em todas as abas. Operações de arquivo são bloqueadas na rota; só Nova aba/Nova janela usam a última pasta real.

**Tech Stack:** Qt 6.12, C++17, CMake, QTest, QSettings, QStandardPaths.

**Spec:** `docs/superpowers/specs/2026-11-29-pagina-inicio-design.md`

## Global Constraints

- Branch: `feat/pagina-inicio`, criada a partir de `origin/main` = `688e580` (o `main` local está desatualizado em `9ef8a3d`).
- TDD estrito: escrever o teste, ver FAIL, implementar o mínimo, ver PASS. Nunca pular a etapa vermelha.
- Isolamento: todo teste que cria `FavoritesModel` usa `QSettings` em arquivo temporário (filetab) ou `TempConfig` (mainwindow); nunca grava na config real.
- C++17 (`CMakeLists.txt:4`), sem warnings no build Release.
- Gates por mudança: `git diff --check`; `cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON && cmake --build build-release -j4`; `ctest --test-dir build-debug -V` e `ctest --test-dir build-release -V`: 8/8 alvos.
- Bench: `--bench`, 7 rodadas, descartar a 1ª, mediana das 6 restantes contra 180 ms.
- Issue #9 permanece ABERTA. PR com `Closes`/`Refs` parcial à Issue; **sem merge sem aprovação explícita**.
- `fm <pasta>` vai direto ao destino; `fm` sem argumento abre a pasta pessoal.
- Nenhuma operação de arquivo recebe `fm://inicio`; `Ctrl+V`, `Delete` e `F2` não atuam como operação de arquivo no Início.
- Sem `sudo`, sem instalação de pacotes, sem mudanças fora do worktree `/tmp/opencode/fm-favoritos` e de `/home/alvaro/fm-capture-workspace/captures/`.

## Review Focus

- Rota virtual vazando como pasta real: teste `homeEntryIsFirstAndUniqueAcrossPresetsAndEdits` (Task 3) garante um único **Início** e nenhuma reinserção em `Lugares`.
- `Ctrl+V` no Início copiando para a última pasta invisível: teste `ctrlVInHomeDoesNotRequestOperation` (Task 5) exige zero `operationRequested`.
-Fabricação dupla do item Início ao trocar preset/editar favoritos: teste `homeEntryIsFirstAndUniqueAcrossPresetsAndEdits` (Task 3) cobre os três presets e mutações do modelo.
- Botão **Adicionar favorito…** fora da navegação por `Tab`: teste `homeTabFocusOrderReachesAddButtonAndLocations` (Task 4) verifica a sequência exata.
- Cartão com caminho indisponível perder a edição: teste `homeKeyboardEditsFavorites` (Task 4) exige `F2`/`Delete` funcionando no cartão inválido, e `homeWidgetsInheritActivePalette` (Task 6) exige tooltip/ícone de aviso.

---

### Task 0: Branch e baseline

**Files:**
- Modify: git refs (worktree `/tmp/opencode/fm-favoritos`)
- Create: `docs/superpowers/specs/2026-11-29-pagina-inicio-design.md`, `docs/superpowers/plans/2026-11-29-pagina-inicio.md` (já escritos, ainda untracked)

**Interfaces:**
- Consumes: nada.
- Produces: worktree em `feat/pagina-inicio` @ `688e580`, spec e plan versionados.

- [ ] **Step 1: Criar a branch a partir do merge do PR #24**

Run:
```bash
git fetch origin && git switch -c feat/pagina-inicio origin/main && git log -1 --oneline
```
Expected: `688e580 Merge pull request #24 ...`; `git status --short` mostra apenas `build-debug/` e os dois docs novos.

- [ ] **Step 2: Versionar spec e plano**

Run:
```bash
git add docs/superpowers/specs/2026-11-29-pagina-inicio-design.md docs/superpowers/plans/2026-11-29-pagina-inicio.md
git commit -m "docs: spec e plano da pagina Inicio"
git diff --check
```
Expected: commit criado; `git diff --check` sem saída.

---

### Task 1: Rota `fm://inicio`, histórico e `currentDirectory()`

**Files:**
- Modify: `src/FileTab.h` (membros e API pública), `src/FileTab.cpp` (construtor, `goTo()`, `refreshModel()`, `setIconMode()`)
- Test: `tests/filetab_test.cpp`

**Interfaces:**
- Consumes: `goTo(const QString &, bool)`, `m_history`, `m_stack` existentes.
- Produces: `static inline const QString FileTab::HomeRoute` (`"fm://inicio"`), `bool isHome() const`, `QString currentDirectory() const`, widget `homePage` no `m_stack`.

- [ ] **Step 1: Escrever testes vermelhos em `tests/filetab_test.cpp`**

Adicionar `#include <QStackedWidget>`, declarar em `private slots:` e implementar:

```cpp
void homeRouteIsNavigableAndRecordedInHistory()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    FileTab tab(dir.path());
    QSignalSpy title(&tab, &FileTab::titleChanged);
    QVERIFY(tab.goTo(FileTab::HomeRoute));
    QCOMPARE(tab.currentPath(), FileTab::HomeRoute);
    QVERIFY(tab.isHome());
    QCOMPARE(tab.currentDirectory(), QDir::cleanPath(dir.path()));
    QVERIFY(tab.canGoBack());
    auto *stack = tab.findChild<QStackedWidget *>();
    QVERIFY(stack);
    QCOMPARE(stack->currentWidget()->objectName(), QStringLiteral("homePage"));
    QCOMPARE(title.last().at(0).toString(), QStringLiteral("Início"));

    QVERIFY(tab.goTo(dir.path()));
    tab.back();
    QVERIFY(tab.isHome());
    tab.forward();
    QCOMPARE(tab.currentPath(), QDir::cleanPath(dir.path()));
}

void homeRouteDoesNotDuplicateHistory()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    FileTab tab(dir.path());
    QVERIFY(tab.goTo(FileTab::HomeRoute));
    QVERIFY(tab.goTo(FileTab::HomeRoute));
    QVERIFY(tab.goTo(dir.path()));
    tab.back();
    QVERIFY(tab.isHome());
    QVERIFY(!tab.canGoBack());
}
```

- [ ] **Step 2: Rodar e confirmar falha de compilação / assertion**

Run: `cmake --build build-debug -j4 && ctest --test-dir build-debug -R filetab_test -V`
Expected: FAIL (`HomeRoute` / `isHome` inexistentes). Registrar a falha no journal da spec.

- [ ] **Step 3: Implementar rota e estado**

Em `src/FileTab.h`: `static inline const QString HomeRoute = QStringLiteral("fm://inicio");`, `bool isHome() const { return m_path == HomeRoute; }`, `QString currentDirectory() const { return isHome() ? m_realPath : m_path; }`, membros `QWidget *m_homePage` e `QString m_realPath`.

Em `FileTab::FileTab()`: criar `m_homePage` com `objectName = "homePage"`, fazer `m_stack->addWidget(m_homePage)` antes de `goTo(startPath)` e inicializar `m_realPath = QDir::cleanPath(startPath)`.

Em `goTo()`: detectar `const bool home = path == HomeRoute` antes de `QFileInfo::isDir()`/`isReadable()`; para `home`, `abs = HomeRoute`, sem tocar no modelo; para pasta real, `abs = QDir::cleanPath(fi.absoluteFilePath())` e `m_realPath = abs`. Manter dedupe/atualização de `m_history`. No ramo `home`, trocar `m_stack` para `m_homePage`, limpar seleção das visões e emitir `pathChanged(HomeRoute)` + `titleChanged(tr("Início"))`; no ramo real, restaurar `m_iconMode`.

Em `refreshModel()`: usar `currentDirectory()` como root. Em `setIconMode()`: só trocar o widget do `m_stack` quando `!isHome()`.

- [ ] **Step 4: Rodar testes verdes**

Run: `cmake --build build-debug -j4 && ctest --test-dir build-debug -R filetab_test -V`
Expected: PASS nos dois novos testes e nos existentes.

- [ ] **Step 5: Commit**

```bash
git add src/FileTab.h src/FileTab.cpp tests/filetab_test.cpp
git commit -m "feat: adiciona rota fm://inicio ao historico da aba"
```

---

### Task 2: Grade de favoritos, botão adicionar e Locais

**Files:**
- Modify: `src/FileTab.h`, `src/FileTab.cpp`
- Test: `tests/filetab_test.cpp`

**Interfaces:**
- Consumes: `FavoritesModel::items/add/remove/move/setPath`, `changed()`, `setFixPathDialogHookForTests`, `setPlacesForTests`, `FavoriteIndexRole`.
- Produces: objectNames `homeFavorites`, `homeAddFavorite`, `homeLocations`; `void rebuildHome()`; `HomeFavoriteDelegate`.

- [ ] **Step 1: Escrever testes vermelhos**

Adicionar `#include <QSettings>` em `tests/filetab_test.cpp`. Declarar os slots e implementar:

```cpp
void homeFavoritesFollowModelAndCardOpens()
{
    QTemporaryDir dir;
    QTemporaryDir configDir;
    QSettings config(QDir(configDir.path()).filePath(QStringLiteral("favorites.ini")),
                     QSettings::IniFormat);
    FavoritesModel model(&config);
    const QString good = QDir(dir.path()).filePath(QStringLiteral("bom"));
    const QString missing = QDir(dir.path()).filePath(QStringLiteral("sumido"));
    QVERIFY(QDir().mkpath(good));
    QVERIFY(model.add(good, QStringLiteral("Bom")));
    QVERIFY(model.add(missing, QStringLiteral("Sumido")));

    FileTab tab(dir.path());
    tab.setFavorites(&model);
    auto *grid = tab.findChild<QListWidget *>(QStringLiteral("homeFavorites"));
    QVERIFY(grid);
    QCOMPARE(grid->count(), 2);
    QCOMPARE(grid->item(0)->text(), QStringLiteral("Bom"));
    QCOMPARE(grid->item(0)->data(Qt::UserRole).toString(), good);
    QCOMPARE(grid->item(0)->data(FileTab::FavoriteIndexRole).toInt(), 0);
    QVERIFY(grid->item(1)->toolTip().startsWith(QStringLiteral("Caminho indisponível:")));

    emit grid->itemClicked(grid->item(0));
    QCOMPARE(tab.currentPath(), good);
    const QString before = tab.currentPath();
    emit grid->itemClicked(grid->item(1));
    QCOMPARE(tab.currentPath(), before);
}

void homeAddButtonAddsFavoriteWithHook()
{
    QTemporaryDir dir;
    QTemporaryDir configDir;
    QSettings config(QDir(configDir.path()).filePath(QStringLiteral("favorites.ini")),
                     QSettings::IniFormat);
    FavoritesModel model(&config);
    const QString target = QDir(dir.path()).filePath(QStringLiteral("novo"));
    QVERIFY(QDir().mkpath(target));
    setFixPathDialogHookForTests([target](const QString &) { return target; });
    QScopeGuard restore([] { setFixPathDialogHookForTests({}); });

    FileTab tab(dir.path());
    tab.setFavorites(&model);
    auto *add = tab.findChild<QPushButton *>(QStringLiteral("homeAddFavorite"));
    QVERIFY(add);
    QVERIFY(add->isVisible());
    add->click();
    QCOMPARE(model.count(), 1);
    QCOMPARE(model.items().at(0).path, target);
}

void homeLocationsOnlyShowExistingPlaces()
{
    QTemporaryDir dir;
    const QString ok = QDir(dir.path()).filePath(QStringLiteral("ok"));
    const QString missing = QDir(dir.path()).filePath(QStringLiteral("nao"));
    QVERIFY(QDir().mkpath(ok));
    setPlacesForTests({ok, missing});
    QScopeGuard restore([] { setPlacesForTests({}); });

    FileTab tab(ok);
    auto *chips = tab.findChild<QListWidget *>(QStringLiteral("homeLocations"));
    QVERIFY(chips);
    QCOMPARE(chips->count(), 1);
    QCOMPARE(chips->item(0)->data(Qt::UserRole).toString(), ok);
    emit chips->itemClicked(chips->item(0));
    QCOMPARE(tab.currentPath(), ok);
}

void homeRebuildsOnModelMutation()
{
    QTemporaryDir dir;
    QTemporaryDir configDir;
    QSettings config(QDir(configDir.path()).filePath(QStringLiteral("favorites.ini")),
                     QSettings::IniFormat);
    FavoritesModel model(&config);
    const QString a = QDir(dir.path()).filePath(QStringLiteral("a"));
    const QString b = QDir(dir.path()).filePath(QStringLiteral("b"));
    QVERIFY(QDir().mkpath(a));
    QVERIFY(QDir().mkpath(b));
    FileTab tab(dir.path());
    tab.setFavorites(&model);
    auto *grid = tab.findChild<QListWidget *>(QStringLiteral("homeFavorites"));
    QVERIFY(model.add(a));
    QVERIFY(model.add(b));
    QCOMPARE(grid->count(), 2);
    QVERIFY(model.move(1, 0));
    QCOMPARE(grid->item(0)->data(Qt::UserRole).toString(), b);
    QVERIFY(model.remove(0));
    QCOMPARE(grid->count(), 1);
}
```

- [ ] **Step 2: Rodar e confirmar FAIL**

Run: `cmake --build build-debug -j4 && ctest --test-dir build-debug -R filetab_test -V`
Expected: FAIL por widgets ausentes.

- [ ] **Step 3: Construir a página**

Em `FileTab.h`, declarar `QListWidget *m_homeFavorites`, `QPushButton *m_homeAddFavorite`, `QListWidget *m_homeLocations`, `void rebuildHome()` e guard `bool m_rebuildingHome = false`.

No construtor, dentro de `m_homePage`: `QVBoxLayout` com rótulo `Início`, `homeFavorites` (`IconMode`, `ResizeMode::Adjust`, `InternalMove`, delegate `HomeFavoriteDelegate`, `setContextMenuPolicy(Qt::CustomContextMenu)`), `homeAddFavorite` (`QPushButton`, `setFocusPolicy(Qt::StrongFocus)`, texto `Adicionar favorito…`) e `homeLocations` (`IconMode`, `Flow::LeftToRight`, `ResizeMode::Adjust`, `Movement::Static`).

`rebuildHome()`: com `QSignalBlocker` nos dois lists, preencher favoritos na ordem de `m_favorites->items()` com `FavoriteIndexRole`, `Qt::UserRole`, tooltip de caminho indisponível e flags de arraste; preencher Locais de `placesForTests` (quando não vazio) ou dos seis `QStandardPaths` pedidos pela spec, filtrando `QDir(p).exists()`. Cartão inválido permanece `ItemIsEnabled`.

Ligações: `itemClicked` nos cartões abre o caminho (inválido → `statusMessage`), `rowsMoved` chama `reorder()`, clique no botão reutiliza `FixPathDialogHook`/`QFileDialog::getExistingDirectory` e chama `add()`, `changed()` do modelo chama `rebuildHome()` em `setFavorites()` (desconectando o slot antigo junto com `rebuildPlaces`).

- [ ] **Step 4: Rodar testes verdes**

Run: `cmake --build build-debug -j4 && ctest --test-dir build-debug -R filetab_test -V`
Expected: PASS nos quatro novos testes e nos existentes.

- [ ] **Step 5: Commit**

```bash
git add src/FileTab.h src/FileTab.cpp tests/filetab_test.cpp
git commit -m "feat: pagina Inicio com favoritos e locais"
```

---

### Task 3: Entrada Início na lateral, barra e sincronização entre abas

**Files:**
- Modify: `src/FileTab.cpp`, `src/MainWindow.cpp`
- Test: `tests/mainwindow_test.cpp`

**Interfaces:**
- Consumes: `FileTab::HomeRoute`, `currentDirectory()`, `rebuildHome()`.
- Produces: item `PlaceGroupRole == "home"` na lateral; breadcrumb de rota; `MainWindow` usando `currentDirectory()` para Nova aba/Nova janela.

- [ ] **Step 1: Escrever testes vermelhos**

Adicionar em `MainWindowTest` (use os helpers `findAction`, `breadcrumbButtons`, `selectedPlacePath` já existentes):

```cpp
void homeEntryIsFirstAndUniqueAcrossPresetsAndEdits()
{
    QTemporaryDir dir;
    TempConfig config;  // isola XDG_CONFIG_HOME e QSettings da config real
    MainWindow w(dir.path());
    auto *model = w.favorites();
    QVERIFY(model->add(dir.path()));
    auto *places = w.findChild<QListWidget *>(QStringLiteral("places"));
    QVERIFY(places);
    const auto countHome = [places] {
        int n = 0;
        for (int i = 0; i < places->count(); ++i)
            if (places->item(i)->data(Qt::UserRole).toString() == FileTab::HomeRoute)
                ++n;
        return n;
    };
    QCOMPARE(countHome(), 1);
    QCOMPARE(places->item(0)->data(Qt::UserRole).toString(), FileTab::HomeRoute);
    QVERIFY(!places->item(0)->isHidden());
    for (UiPreset preset : {UiPreset::Compact, UiPreset::Balanced, UiPreset::Advanced}) {
        w.currentTab()->applyUiPreferences(defaultUiPreferences(preset));
        QCOMPARE(countHome(), 1);
        QVERIFY(!places->item(0)->isHidden());
    }
    QVERIFY(model->remove(0));
    QVERIFY(model->add(dir.path()));
    QCOMPARE(countHome(), 1);
}

void homeRouteUpdatesToolbarAndBreadcrumb()
{
    QTemporaryDir dir;
    TempConfig config;  // isola XDG_CONFIG_HOME e QSettings da config real
    MainWindow w(dir.path());
    auto *places = w.findChild<QListWidget *>(QStringLiteral("places"));
    QVERIFY(places);
    places->setCurrentRow(0);
    emit places->itemClicked(places->item(0));
    QVERIFY(w.currentTab()->isHome());
    QVERIFY(w.windowTitle().startsWith(QStringLiteral("Início — fm")));
    QCOMPARE(w.findChild<QLineEdit *>(QStringLiteral("pathEdit"))->text(), FileTab::HomeRoute);
    const auto crumbs = breadcrumbButtons(&w);
    QCOMPARE(crumbs.size(), 1);
    QCOMPARE(crumbs.first()->text(), QStringLiteral("Início"));
    QCOMPARE(crumbs.first()->property("path").toString(), FileTab::HomeRoute);
    findAction(&w, QStringLiteral("Voltar"))->trigger();
    QVERIFY(!w.currentTab()->isHome());
    findAction(&w, QStringLiteral("Avançar"))->trigger();
    QVERIFY(w.currentTab()->isHome());
}

void newTabAndWindowFromHomeUseRealDirectory()
{
    QTemporaryDir dir;
    TempConfig config;  // isola XDG_CONFIG_HOME e QSettings da config real
    MainWindow w(dir.path());
    auto *places = w.findChild<QListWidget *>(QStringLiteral("places"));
    places->setCurrentRow(0);
    emit places->itemClicked(places->item(0));
    QVERIFY(w.currentTab()->isHome());
    QSignalSpy windows(&w, &MainWindow::newWindowRequested);
    findAction(&w, QStringLiteral("Nova aba"))->trigger();
    QCOMPARE(w.currentTab()->currentPath(), QDir::cleanPath(dir.path()));
    findAction(&w, QStringLiteral("Nova janela"))->trigger();
    QCOMPARE(windows.count(), 1);
    QCOMPARE(windows.at(0).at(0).toStringList().first(), QDir::cleanPath(dir.path()));
}

void favoritesSyncBetweenHomeSidebarAndTabs()
{
    QTemporaryDir dir;
    TempConfig config;  // isola XDG_CONFIG_HOME e QSettings da config real
    MainWindow w(dir.path());
    auto *model = w.favorites();
    QVERIFY(model->add(dir.path(), QStringLiteral("Alvo")));
    QSignalSpy changed(model, &FavoritesModel::changed);
    auto tabs = w.findChild<QTabWidget *>();
    findAction(&w, QStringLiteral("Nova aba"))->trigger();
    QCOMPARE(tabs->count(), 2);
    for (int i = 0; i < tabs->count(); ++i) {
        auto *tab = qobject_cast<FileTab *>(tabs->widget(i));
        auto *grid = tab->findChild<QListWidget *>(QStringLiteral("homeFavorites"));
        QCOMPARE(grid->count(), 1);
        auto *places = tab->findChild<QListWidget *>(QStringLiteral("places"));
        int favorites = 0;
        for (int j = 0; j < places->count(); ++j)
            if (places->item(j)->data(FileTab::FavoriteIndexRole).isValid())
                ++favorites;
        QCOMPARE(favorites, 1);
    }
    QVERIFY(changed.count() > 0);
}
```

- [ ] **Step 2: Rodar e confirmar FAIL**

Run: `cmake --build build-debug -j4 && ctest --test-dir build-debug -R mainwindow_test -V`
Expected: FAIL (lateral sem Início / breadcrumb com `/`).

- [ ] **Step 3: Implementar lateral e barra**

Em `FileTab::rebuildPlaces()`: na coleta de `entries`, pular itens com `PlaceGroupRole == "home"` ou `Qt::UserRole == HomeRoute`. Inserir, antes de `addSection("Lugares")`, item `Início` com ícone `go-home`/`user-home`, `PlaceGroupRole = "home"`, `Qt::UserRole = HomeRoute`, sem arraste, sempre visível em qualquer preset. No `itemClicked`, tratar `HomeRoute` antes da verificação de favorito.

Em `updatePlacesSelection()`: quando `isHome()`, selecionar apenas o item `home` e limpar os outros.

Em `MainWindow::rebuildBreadcrumb()`: se `tab->isHome()`, criar um único `breadcrumbButton` com texto `Início`, tooltip e `property("path") == HomeRoute`, e retornar. Em `syncToolbar()`: título `Início — fm` quando `isHome()`.

Em `MainWindow::addTab()` e no action `Nova janela`: trocar `currentPath()` por `currentDirectory()`.

- [ ] **Step 4: Rodar testes verdes**

Run: `cmake --build build-debug -j4 && ctest --test-dir build-debug -R mainwindow_test -V`
Expected: PASS nos quatro novos testes e nos 64 existentes.

- [ ] **Step 5: Commit**

```bash
git add src/FileTab.cpp src/MainWindow.cpp tests/mainwindow_test.cpp
git commit -m "feat: Inicio na lateral e sincronizacao entre abas"
```

---

### Task 4: Teclado, foco e menu do cartão

**Files:**
- Modify: `src/FileTab.cpp` (eventFilter, `setTabOrder`, helper de menu)
- Test: `tests/filetab_test.cpp`

**Interfaces:**
- Consumes: `homeFavorites`, `homeAddFavorite`, `homeLocations`, `rebuildHome()`, `placesMenuHook`.
- Produces: atalhos `Enter`, `Alt+↑/↓`, `F2`, `Delete`, `Menu` na grade; navegação `Tab` grade → botão → Locais.

- [ ] **Step 1: Escrever testes vermelhos**

```cpp
void homeTabFocusOrderReachesAddButtonAndLocations()
{
    QTemporaryDir dir;
    QTemporaryDir configDir;
    QSettings config(QDir(configDir.path()).filePath(QStringLiteral("favorites.ini")),
                     QSettings::IniFormat);
    FavoritesModel model(&config);
    QVERIFY(model.add(dir.path()));
    FileTab tab(dir.path());
    tab.setFavorites(&model);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    QVERIFY(tab.goTo(FileTab::HomeRoute));  // abre o Início antes de testar o foco
    auto *grid = tab.findChild<QListWidget *>(QStringLiteral("homeFavorites"));
    auto *add = tab.findChild<QPushButton *>(QStringLiteral("homeAddFavorite"));
    auto *chips = tab.findChild<QListWidget *>(QStringLiteral("homeLocations"));
    grid->setFocus();
    QCOMPARE(QApplication::focusWidget(), static_cast<QWidget *>(grid));
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
    QCOMPARE(QApplication::focusWidget(), static_cast<QWidget *>(add));
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
    QCOMPARE(QApplication::focusWidget(), static_cast<QWidget *>(chips));
}

void homeKeyboardEditsFavorites()
{
    QTemporaryDir dir;
    QTemporaryDir configDir;
    QSettings config(QDir(configDir.path()).filePath(QStringLiteral("favorites.ini")),
                     QSettings::IniFormat);
    FavoritesModel model(&config);
    const QString a = QDir(dir.path()).filePath(QStringLiteral("a"));
    const QString b = QDir(dir.path()).filePath(QStringLiteral("b"));
    const QString fixed = QDir(dir.path()).filePath(QStringLiteral("fix"));
    QVERIFY(QDir().mkpath(a)); QVERIFY(QDir().mkpath(b)); QVERIFY(QDir().mkpath(fixed));
    QVERIFY(model.add(a)); QVERIFY(model.add(QStringLiteral("/inexistente")));
    setFixPathDialogHookForTests([fixed](const QString &) { return fixed; });
    QScopeGuard restore([] { setFixPathDialogHookForTests({}); });
    FileTab tab(dir.path());
    tab.setFavorites(&model);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *grid = tab.findChild<QListWidget *>(QStringLiteral("homeFavorites"));
    grid->setFocus();
    grid->setCurrentRow(0);
    QTest::keyClick(grid, Qt::Key_Down, Qt::AltModifier);
    QCOMPARE(model.items().at(0).path, QStringLiteral("/inexistente"));
    grid->setCurrentRow(0);  // reconstrução da grade preserva a seleção do cartão movido
    QTest::keyClick(grid, Qt::Key_F2);
    QCOMPARE(model.items().at(0).path, fixed);   // cartão inválido ainda editável
    QTest::keyClick(grid, Qt::Key_Delete);
    QCOMPARE(model.count(), 1);
    QCOMPARE(model.items().at(0).path, a);
    QTest::keyClick(grid, Qt::Key_Return);
    QCOMPARE(tab.currentPath(), a);

    auto *add = tab.findChild<QPushButton *>(QStringLiteral("homeAddFavorite"));
    add->setFocus();
    QTest::keyClick(add, Qt::Key_Space);
    QCOMPARE(model.count(), 2);
}

void homeFavoriteContextMenuHasFavoriteActions()
{
    QTemporaryDir dir;
    QTemporaryDir configDir;
    QSettings config(QDir(configDir.path()).filePath(QStringLiteral("favorites.ini")),
                     QSettings::IniFormat);
    FavoritesModel model(&config);
    QVERIFY(model.add(dir.path()));
    QStringList labels;
    setPlacesMenuHookForTests([&labels](QMenu *menu, int) {
        labels = collectMenuLabels(menu);
        QTimer::singleShot(0, [] {
            for (QWidget *w : qApp->topLevelWidgets())
                if (auto *m = qobject_cast<QMenu *>(w))
                    m->close();
        });
    });
    QScopeGuard restore([] { setPlacesMenuHookForTests({}); });
    FileTab tab(dir.path());
    tab.setFavorites(&model);
    auto *grid = tab.findChild<QListWidget *>(QStringLiteral("homeFavorites"));
    grid->setCurrentRow(0);
    emit grid->customContextMenuRequested(QPoint(5, 5));
    QVERIFY(labels.contains(QStringLiteral("Abrir")));
    QVERIFY(labels.contains(QStringLiteral("Mover para cima")));
    QVERIFY(labels.contains(QStringLiteral("Corrigir caminho…")));
    QVERIFY(labels.contains(QStringLiteral("Remover favorito")));
}
```

- [ ] **Step 2: Rodar e confirmar FAIL**

Run: `cmake --build build-debug -j4 && ctest --test-dir build-debug -R filetab_test -V`
Expected: FAIL (foco/atalhos/menu ainda não tratados).

- [ ] **Step 3: Implementar teclado e menu**

Em `eventFilter()`: tratar `obj == m_homeFavorites` para `Return`/`Enter` (abrir ou avisar), `Menu`/`Shift+F10` (menu), `Alt+Up`/`Alt+Down` (`move`), `F2` (reutilizar o helper de corrigir caminho da lateral), `Delete` (`remove`); `obj == m_homeAddFavorite` para `Return`/`Enter`/`Space` (abrir seletor); `obj == m_homeLocations` para `Return`/`Enter` (navegar).

Extrair o corpo do menu de favoritos da lateral para `execFavoriteMenu(QListWidget *view, QListWidgetItem *item, const QPoint &globalPos)`; chamar essa função tanto em `showPlacesContextMenu()` quanto no novo `customContextMenuRequested` da grade, mantendo `placesMenuHook` nos dois caminhos.

No construtor: `setTabOrder(m_homeFavorites, m_homeAddFavorite)` e `setTabOrder(m_homeAddFavorite, m_homeLocations)`; instalar `eventFilter(this)` nos três widgets. Nos atalhos existentes de `Ctrl+V`, `Delete` e `F2` da aba, adicionar `if (isHome()) return;` antes de chamar as operações de arquivo.

- [ ] **Step 4: Rodar testes verdes**

Run: `cmake --build build-debug -j4 && ctest --test-dir build-debug -R filetab_test -V`
Expected: PASS nos três novos testes e nos existentes.

- [ ] **Step 5: Commit**

```bash
git add src/FileTab.cpp tests/filetab_test.cpp
git commit -m "feat: teclado e menu dos favoritos na pagina Inicio"
```

---

### Task 5: Operações de arquivo bloqueadas no Início

**Files:**
- Modify: `src/FileTab.cpp`, `src/MainWindow.cpp`
- Test: `tests/filetab_test.cpp`, `tests/mainwindow_test.cpp`

**Interfaces:**
- Consumes: `isHome()`, `currentDirectory()`, `FileTab::operationRequested`, `MainWindow::m_up`.
- Produces: guard central `isHome()` nos slots de arquivo; `m_up` desabilitado na rota.

- [ ] **Step 1: Escrever testes vermelhos**

Em `filetab_test.cpp`, adicionar `#include <QGuiApplication>`, `#include <QMimeData>`, `#include <QUrl>` e declarar os slots abaixo. **Nota:** não há atalho de teclado dedicado a Nova pasta no código atual (`Ctrl+N` é Nova janela); o teste exercita a ação real do menu `Novo → Pasta…`, não uma chamada direta ao slot.

```cpp
void ctrlVInHomeDoesNotRequestOperation()
{
    QTemporaryDir dir;
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    const QString sourceDir = QDir(dir.path()).filePath(QStringLiteral("origem"));
    QVERIFY(QDir().mkpath(root));
    QVERIFY(QDir().mkpath(sourceDir));
    const QString source = QDir(sourceDir).filePath(QStringLiteral("origem.txt"));
    { QFile f(source); QVERIFY(f.open(QIODevice::WriteOnly)); QVERIFY(f.write("x") > 0); }
    const QString sentinel = QDir(root).filePath(QStringLiteral("destino.txt"));
    { QFile f(sentinel); QVERIFY(f.open(QIODevice::WriteOnly)); QVERIFY(f.write("antes") > 0); }

    const auto snapshot = [root] {
        QStringList out;
        for (const QString &name : QDir(root).entryList(QDir::Files, QDir::Name)) {
            QFile f(QDir(root).filePath(name));
            QVERIFY(f.open(QIODevice::ReadOnly));
            out << name + QLatin1Char(':') + QString::fromUtf8(f.readAll());
        }
        return out;
    };
    const QStringList before = snapshot();

    FileTab tab(root);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    QSignalSpy ops(&tab, &FileTab::operationRequested);
    QSignalSpy status(&tab, &FileTab::statusMessage);

    auto *mime = new QMimeData;
    mime->setUrls({QUrl::fromLocalFile(source)});
    QGuiApplication::clipboard()->setMimeData(mime);

    QVERIFY(tab.goTo(FileTab::HomeRoute));
    QTest::keyClick(&tab, Qt::Key_V, Qt::ControlModifier);
    QCOMPARE(ops.count(), 0);
    QCOMPARE(snapshot(), before);  // destino real intacto
    QVERIFY(!status.isEmpty());
}

void newFolderActionInHomeDoesNotCreateDirectory()
{
    QTemporaryDir dir;
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));
    FileTab tab(root);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    QVERIFY(tab.goTo(FileTab::HomeRoute));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    emit view->customContextMenuRequested(QPoint(5, 5));
    runMenuAction(QStringList{QStringLiteral("Novo"), QStringLiteral("Pasta…")},
                  [] { QTimer::singleShot(0, [] { acceptName(QStringLiteral("pasta-criada")); }); },
                  [root] { QVERIFY(!QDir(root).exists(QStringLiteral("pasta-criada"))); });
    QTRY_VERIFY_WITH_TIMEOUT(qApp->activePopupWidget() == nullptr, 1000);
}
```

Em `mainwindow_test.cpp`:

```cpp
void upActionIsDisabledOnHome()
{
    QTemporaryDir dir;
    TempConfig config;  // isola XDG_CONFIG_HOME e QSettings da config real
    MainWindow w(dir.path());
    QAction *up = findAction(&w, QStringLiteral("Subir"));
    QVERIFY(up);
    QVERIFY(up->isEnabled());
    auto *places = w.findChild<QListWidget *>(QStringLiteral("places"));
    places->setCurrentRow(0);
    emit places->itemClicked(places->item(0));
    QVERIFY(w.currentTab()->isHome());
    QVERIFY(!up->isEnabled());
    up->trigger();                 // trigger() ignora enabled
    w.currentTab()->up();          // exercita o guard da aba diretamente
    QVERIFY(w.currentTab()->isHome());
}
```

- [ ] **Step 2: Rodar e confirmar FAIL**

Run:
```bash
cmake --build build-debug -j4 && ctest --test-dir build-debug -R 'filetab_test|mainwindow_test' -V
```
Expected: FAIL (`operationRequested` disparado, destino alterado, `pasta-criada` criada; `Subir` ainda habilitado).

- [ ] **Step 3: Implementar bloqueios**

Em `FileTab`: no início de `paste()`, `trashSelected()`, `deleteSelected()`, `renameCurrent()`, `newFolder()`, `newFile()`, `newFromTemplate()`, `compress()`, `extract()`, `openTerminal()` e `showProperties()`, retornar com `emit statusMessage(tr("Ação indisponível no Início"))` quando `isHome()`. Manter `refreshModel()` usando `currentDirectory()` apenas para o modelo. `up()` também retorna com o mesmo aviso.

Em `MainWindow::syncToolbar()`: `m_up->setEnabled(!t->isHome())`; chamar `syncToolbar()` já acontece em `pathChanged`, então a transição para a rota atualiza o action.

- [ ] **Step 4: Rodar testes verdes**

Run:
```bash
cmake --build build-debug -j4 && ctest --test-dir build-debug -R 'filetab_test|mainwindow_test' -V
```
Expected: PASS nos três novos testes e nos existentes.

- [ ] **Step 5: Commit**

```bash
git add src/FileTab.cpp src/MainWindow.cpp tests/filetab_test.cpp tests/mainwindow_test.cpp
git commit -m "fix: bloqueia operacoes de arquivo na pagina Inicio"
```

---

### Task 6: Paleta do tema, validação visual e gates finais

**Files:**
- Modify: `src/ThemeManager.cpp` (selector do botão cartão)
- Test: `tests/mainwindow_test.cpp`

**Interfaces:**
- Consumes: `ThemeManager`, `QApplication::palette()`, `HomeFavoriteDelegate`.
- Produces: botão **Adicionar favorito…** estilizado pela paleta ativa; gates registrados em `docs/superpowers/validation/2026-11-29-pagina-inicio.md`.

- [ ] **Step 1: Escrever teste vermelho**

Em `mainwindow_test.cpp`, adicionar `#include <QTemporaryFile>` e implementar:

```cpp
void homeWidgetsInheritActivePalette()
{
    QTemporaryDir dir;
    QTemporaryFile theme;
    QVERIFY(theme.open());
    theme.write(R"({"primary":"#cc925c","surface":"#14110e","on_surface":"#f5f5f5","outline":"#4f4a46"})");
    theme.flush();
    ThemeManager manager;
    manager.setThemeFile(theme.fileName());

    MainWindow w(dir.path());
    auto *page = w.findChild<QWidget *>(QStringLiteral("homePage"));
    auto *add = w.findChild<QPushButton *>(QStringLiteral("homeAddFavorite"));
    QVERIFY(page); QVERIFY(add);
    QCOMPARE(page->palette(), QApplication::palette());
    QCOMPARE(add->palette(), QApplication::palette());
    QVERIFY(QApplication::styleSheet().contains(QStringLiteral("QPushButton#homeAddFavorite")));
    QVERIFY(QApplication::styleSheet().contains(QApplication::palette().color(QPalette::Highlight).name()));
}
```

- [ ] **Step 2: Rodar e confirmar FAIL**

Run: `cmake --build build-debug -j4 && ctest --test-dir build-debug -R mainwindow_test -V`
Expected: FAIL (stylesheet sem o selector).

- [ ] **Step 3: Aplicar paleta ao botão cartão**

Em `ThemeManager::applyShellColors()`, estender o `qss` com:
`QPushButton#homeAddFavorite { border: 1px dashed %6; border-radius: 8px; padding: 12px; background: %4; color: %5; }`,
`QPushButton#homeAddFavorite:hover { background: %3; }` e
`QPushButton#homeAddFavorite:focus { border: 2px solid %9; }`,
usando os argumentos existentes da string (outline, `surface_container`, `on_surface`, `surface_bright`, `Highlight`). `HomeFavoriteDelegate` deve continuar pintando só com `opt.palette` (`Highlight`/`HighlightedText` para seleção e foco, `LinkVisited`/`PlaceholderText` para caminho indisponível), sem cores literais.

- [ ] **Step 4: Rodar teste verde e gates**

Run:
```bash
cmake --build build-debug -j4 && ctest --test-dir build-debug -V
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON && cmake --build build-release -j4
ctest --test-dir build-release -V
git diff --check
```
Expected: `mainwindow_test` PASS; Debug 8/8; Release compila sem warnings; Release 8/8; `git diff --check` limpo.

- [ ] **Step 5: Bench (7 rodadas)**

Run: `for i in 1 2 3 4 5 6 7; do ./build-release/fm --bench 2>&1 | tail -1; done`
Expected: descartar a 1ª; mediana das 6 ≤ 180 ms; anotar valores e dependências observadas no documento de validação.

- [ ] **Step 6: Validação visual**

Rodar `fm` no iNiR com o `--theme-file` da shell, nos três presets. Conferir: grade de favoritos, botão **Adicionar favorito…** focável, faixa de Locais quebrando em mais linhas em janela estreita, foco/seleção com `Highlight`, cartão inválido com aviso. Salvar capturas em `/home/alvaro/fm-capture-workspace/captures/` e registrar em `docs/superpowers/validation/2026-11-29-pagina-inicio.md`.

- [ ] **Step 7: Commit e PR**

```bash
git add src/ThemeManager.cpp tests/mainwindow_test.cpp docs/superpowers/validation/2026-11-29-pagina-inicio.md
git commit -m "style: paleta do tema na pagina Inicio e validacao"
git push -u origin feat/pagina-inicio
gh pr create --base main --head feat/pagina-inicio --title "feat: pagina Inicio editavel (Issue #9)" --body "Refs #9 — pagina Inicio com favoritos em grade, Locais, rota fm://inicio e operacoes bloqueadas na rota."
```
Expected: PR criado; **não mesclar** sem aprovação explícita; Issue #9 continua aberta.

---

## Self-Review

- **Spec coverage:** rota/histórico (T1), favoritos/Locais/botão (T2), lateral/barra/sync/Nova aba-e-janela (T3), teclado/foco/menu (T4), bloqueio de operações (T5), paleta/visual/gates/PR (T6). Recentes, lixeira e preferência de abertura permanecem fora, como na spec.
- **Type consistency:** `HomeRoute`, `isHome()`, `currentDirectory()`, `rebuildHome()`, objectNames `homePage`/`homeFavorites`/`homeAddFavorite`/`homeLocations` usados com os mesmos nomes em todos os tasks.
- **Review Focus:** cinco linhas acima, cada uma com teste nomeado em T3, T4, T5 ou T6.
- **Proportion:** o plano descreve decisões, assinaturas e asserções; corpos de implementação ficam com o executor.
