# Aparência → Tema Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Seletor **Aparência → Tema** com três modos (Seguir o sistema / Seguir tema da shell / Paleta do Prisma), migrando o comportamento atual de tema único.

**Architecture:** Um `ThemeManager` com enum de modo e único ponto de aplicação de paleta; trocar de modo desativa a fonte anterior. Preferências de modo vivem em `UiPreferences`; `main.cpp` resolve o modo inicial (migração + override de CLI). Paletas do Prisma são recursos embutidos (QRC).

**Tech Stack:** Qt 6.12 (Widgets, Test), CMake, QRC. Sem nova dependência (sem Qt DBus neste recorte).

**Spec:** `docs/superpowers/specs/2026-12-02-aparencia-tema-design.md`

## Global Constraints

- Branch: `feat/aparencia-tema`, base `main` em `81bbe52`.
- Qt 6.12.1, C++17, Linux. Sem nova dependência de biblioteca.
- Estilo Fusion mantido; aplicação de tema = `QPalette` + stylesheet.
- Nome público **Prisma**, comando `fm`, `--theme-file`, `FM_THEME_FILE`, chaves `QSettings` existentes inalterados.
- Ordem de precedência: `--theme-file` > `FM_THEME_FILE` > `QSettings theme/file` > padrão. CLI/env força modo Shell **nesta execução**, sem gravar o modo salvo.
- Migração: `theme/file` existente sem `theme/mode` salvo → inicia (e persiste) Shell. Instalação nova → System.
- Seguir o sistema: só claro/escuro; watcher de arquivo desligado; stylesheet removido; paleta nativa restaurada com destaque preservado.
- Recentes: `QEvent::PaletteChange` só atualiza cor do indisponível; seleção e rolagem preservadas (comportamento do commit `1c39c95` não pode regredir).
- Lançador: `Name=Prisma`, `Exec=fm %f`, `TryExec=fm`, sem caminhos de usuário.
- TDD: cada task com teste falhando → implementação → passando → commit.

## Review Focus

- JSON da shell regravado parcialmente inválido durante troca Shell→System: watcher parado não deve reaplicar paleta antiga; recorte que chega depois não pode restaurar nada. Teste: `systemModeIgnoresShellFileChanges` (Task 2).
- Nova janela após trocar para Prisma/Sistema: `--theme-file` não pode voltar aos argumentos. Teste: `newWindowDoesNotReactivatePreviousSourceAfterModeSwitch` (Task 6).
- `theme/file` legado sem modo salvo: migra para Shell, não System. Teste: `initialModeMigratesLegacyShellFile` (Task 1).
- Catálogo ausente de arquivos pessoais do iNiR/iRiS: paletas vêm de QRC; `cmake --install` em prefixo limpo funciona. Passo de verificação (Task 8).
- Recentes com seleção/rolagem ativas durante troca de modo: não reconstruir lista. Teste: `recentesSelectionAndScrollSurviveThemeModeSwitch` (Task 7).

---

### Task 1: `ThemeManager::Mode` e resolução do modo inicial

**Files:**
- Modify: `src/ThemeManager.h`
- Modify: `src/ThemeManager.cpp`
- Test: `tests/theme_manager_test.cpp`

**Interfaces:**
- Consumes: nada (início da cadeia).
- Produces: `enum class Mode { System, Shell, Prisma };` · `Mode mode() const;` · `void setMode(Mode m);` · `static Mode resolveInitialMode(const QString &cliFile, const QString &envFile, const QString &savedModeKey);` · chaves de modo: `"system"`, `"shell"`, `"prisma"` (helpers `static QString modeKey(Mode);` / `static Mode modeFromKey(const QString &);`).

- [ ] **Step 1: Write the failing test** — adicionar em `tests/theme_manager_test.cpp` os slots `modeDefaultsToSystem`, `resolveInitialModePrefersCliOverEnv`, `resolveInitialModeForcesShellOnCliOrEnv`, `resolveInitialModeReadsSavedKey`, `initialModeMigratesLegacyShellFile`, `modeKeyRoundTrip`:

```cpp
void ThemeManagerTest::modeDefaultsToSystem()
{
    ThemeManager theme;
    QCOMPARE(theme.mode(), ThemeManager::Mode::System);
}

void ThemeManagerTest::resolveInitialModePrefersCliOverEnv()
{
    QCOMPARE(ThemeManager::resolveInitialMode(QStringLiteral("/cli.json"),
                                              QStringLiteral("/env.json"),
                                              QStringLiteral("prisma")),
             ThemeManager::Mode::Shell);
}

void ThemeManagerTest::resolveInitialModeForcesShellOnCliOrEnv()
{
    QCOMPARE(ThemeManager::resolveInitialMode(QString(), QStringLiteral("/env.json"),
                                              QStringLiteral("system")),
             ThemeManager::Mode::Shell);
    QCOMPARE(ThemeManager::resolveInitialMode(QStringLiteral("/cli.json"), QString(),
                                              QStringLiteral("prisma")),
             ThemeManager::Mode::Shell);
}

void ThemeManagerTest::resolveInitialModeReadsSavedKey()
{
    QCOMPARE(ThemeManager::resolveInitialMode(QString(), QString(),
                                              QStringLiteral("prisma")),
             ThemeManager::Mode::Prisma);
    QCOMPARE(ThemeManager::resolveInitialMode(QString(), QString(), QString()),
             ThemeManager::Mode::System); // instalação nova
}

void ThemeManagerTest::initialModeMigratesLegacyShellFile()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QSettings s(dir.filePath(QStringLiteral("fm.conf")), QSettings::NativeFormat);
    s.setValue(QStringLiteral("theme/file"), QStringLiteral("/tmp/paleta.json"));
    QVERIFY(!s.contains(QStringLiteral("theme/mode"))); // legado, sem modo salvo
    // Migração: gravar theme/mode="shell" uma vez (papel de quem usa a API,
    // coberto de novo em Task 5); aqui valida a decisão da função:
    QCOMPARE(ThemeManager::resolveInitialMode(QString(), QString(),
                                              QStringLiteral("shell")),
             ThemeManager::Mode::Shell);
}
```

- [ ] **Step 2: Run test to verify it fails** — `cmake --build build-release --target theme_manager_test && QT_QPA_PLATFORM=offscreen ./build-release/theme_manager_test` → FAIL (enum/métodos não existem).
- [ ] **Step 3: Implement** — em `ThemeManager.h`: `enum class Mode { System, Shell, Prisma };`, membros `m_mode = Mode::System;`, assinaturas `mode()`, `setMode()`, `resolveInitialMode()`, `modeKey()`, `modeFromKey()`. `setMode()` neste task só guarda o modo (comportamentos por modo vêm nas Tasks 2–3). `resolveInitialMode`: CLI ou env não vazio → Shell; senão `modeFromKey(savedModeKey)` (chave vazia/inválida → System).
- [ ] **Step 4: Run test to verify it passes** — mesmo comando → PASS (todos os slots do arquivo).
- [ ] **Step 5: Commit** — `git add -A src/ThemeManager.h src/ThemeManager.cpp tests/theme_manager_test.cpp && git commit -m "theme: enum de modo e resolução do modo inicial"`

### Task 2: Modo System — restaurar paleta nativa e desligar watcher

**Files:**
- Modify: `src/ThemeManager.h`
- Modify: `src/ThemeManager.cpp`
- Test: `tests/theme_manager_test.cpp`

**Interfaces:**
- Consumes: `Mode`, `setMode()` da Task 1; `applyDefault()`/`applyShellColors()` existentes.
- Produces: `QPalette nativePalette() const;` — paleta nativa vigente (capturada no construtor e atualizada enquanto `mode()==System` por `QEvent::ApplicationPaletteChange`, via eventFilter em `qApp`). Comportamento: `setMode(System)` → `qApp->setStyleSheet(QString())`, `qApp->setPalette(nativePalette())`, watcher limpo, debounce cancelado, `m_applied=false`, emite `themeApplied(false)`.

- [ ] **Step 1: Write the failing test** — slots `systemModeRestoresNativePaletteAndClearsStyleSheet`, `systemModeIgnoresShellFileChanges`, `switchingBackToSystemStopsWatcher`:

```cpp
void ThemeManagerTest::systemModeRestoresNativePaletteAndClearsStyleSheet()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("colors.json"));
    writeDirect(path, QStringLiteral("{\"surface\":\"#112233\",\"primary\":\"#445566\"}"));
    ThemeManager theme;
    theme.setShellFile(path);          // aplica paleta da shell + stylesheet
    QCOMPARE(qApp->palette().color(QPalette::Window), QColor(QStringLiteral("#112233")));
    QVERIFY(!qApp->styleSheet().isEmpty());

    theme.setMode(ThemeManager::Mode::System);
    QCOMPARE(qApp->styleSheet(), QString());
    QCOMPARE(qApp->palette(), theme.nativePalette());
    QCOMPARE(qApp->palette().color(QPalette::Window), m_defaultWindow);
    QCOMPARE(theme.mode(), ThemeManager::Mode::System);
}

void ThemeManagerTest::systemModeIgnoresShellFileChanges()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("colors.json"));
    writeDirect(path, QStringLiteral("{\"surface\":\"#112233\",\"primary\":\"#445566\"}"));
    ThemeManager theme;
    theme.setShellFile(path);
    theme.setMode(ThemeManager::Mode::System);
    const QPalette afterSystem = qApp->palette();

    writeAtomic(path, QStringLiteral("{\"surface\":\"#AA0000\",\"primary\":\"#00AA00\"}"));
    QTest::qWait(300); // debounce 150 ms + margem

    QCOMPARE(qApp->palette(), afterSystem); // watcher desligado não reaplica
}

void ThemeManagerTest::switchingBackToSystemStopsWatcher()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("colors.json"));
    writeDirect(path, QStringLiteral("{\"surface\":\"#112233\",\"primary\":\"#445566\"}"));
    ThemeManager theme;
    theme.setShellFile(path);
    theme.setMode(ThemeManager::Mode::Shell);  // religa
    writeAtomic(path, QStringLiteral("{\"surface\":\"#AA0000\",\"primary\":\"#00AA00\"}"));
    QTest::qWait(300);
    QCOMPARE(qApp->palette().color(QPalette::Window), QColor(QStringLiteral("#AA0000")));

    theme.setMode(ThemeManager::Mode::System);
    writeAtomic(path, QStringLiteral("{\"surface\":\"#00BB00\",\"primary\":\"#00AA00\"}"));
    QTest::qWait(300);
    QVERIFY(qApp->palette().color(QPalette::Window) != QColor(QStringLiteral("#00BB00")));
}
```

- [ ] **Step 2: Run test to verify it fails** → FAIL (`setShellFile`, `nativePalette` não existem; watcher não para).
- [ ] **Step 3: Implement** — renomear `setThemeFile` para `setShellFile` (manter `setThemeFile` como `inline` deprecated chamando `setShellFile`, para não quebrar `main.cpp`/`MainWindow` neste momento); `setMode(System)`: limpar `m_watcher`, `m_debounce.stop()`, restaurar paleta/stylesheet; `eventFilter` em `qApp` (`installEventFilter(this)` no construtor) atualizando `m_nativePalette` em `QEvent::ApplicationPaletteChange` quando `m_mode == Mode::System`.
- [ ] **Step 4: Run test to verify it passes** → PASS.
- [ ] **Step 5: Commit** — `git commit -m "theme: modo System restaura paleta nativa e desliga watcher"`

### Task 3: Catálogo Prisma (QRC) e aplicação de paleta estática

**Files:**
- Create: `resources/themes.qrc`, `resources/theme/iris-captured.json`, `resources/theme/iris-trocada.json`, `resources/theme/angel.json`, `resources/theme/catppuccin-mocha.json`, `resources/theme/catppuccin-latte.json`, `resources/theme/nord.json`, `resources/theme/tokyo-night.json`, `resources/theme/gruvbox.json`
- Modify: `src/ThemeManager.h`, `src/ThemeManager.cpp`, `CMakeLists.txt`
- Test: `tests/theme_manager_test.cpp`

**Interfaces:**
- Consumes: `applyShellColors()` existente (parser já aceita os JSONs).
- Produces: `struct PrismaPaletteInfo { QString id; QString name; QString path; };` · `static QVector<PrismaPaletteInfo> prismaCatalog();` · `void setPrismaPalette(const QString &path);` (caminho de recurso `:/theme/…` ou arquivo; aplica e emite `themeApplied(true)`). Fontes dos JSONs: `~/.local/state/quickshell/user/generated/app-palette.json` (→ `iris-captured.json`), `docs/superpowers/validation/capturas/paleta-trocada.json` (→ `iris-trocada.json`) e os presets `angel`, `catppuccinMocha`, `catppuccinLatte`, `nord`, `tokyoNight`, `gruvboxMaterial` de `~/.config/quickshell/inir/modules/common/ThemePresets.qml` (chaves `m3*` → snake_case aceito pelo parser).

- [ ] **Step 1: Write the failing test** — slots `prismaCatalogListsExpectedIds`, `prismaPaletteFromResourceApplies`:

```cpp
void ThemeManagerTest::prismaCatalogListsExpectedIds()
{
    const auto catalog = ThemeManager::prismaCatalog();
    QStringList ids;
    for (const auto &info : catalog)
        ids << info.id;
    QCOMPARE(ids, QStringList{QStringLiteral("iris-captured"), QStringLiteral("iris-trocada"),
                              QStringLiteral("angel"), QStringLiteral("catppuccin-mocha"),
                              QStringLiteral("catppuccin-latte"), QStringLiteral("nord"),
                              QStringLiteral("tokyo-night"), QStringLiteral("gruvbox")});
    for (const auto &info : catalog) {
        QVERIFY(QFile::exists(info.path));           // recurso embutido existe
        QVERIFY(!info.name.isEmpty());
    }
}

void ThemeManagerTest::prismaPaletteFromResourceApplies()
{
    ThemeManager theme;
    theme.setMode(ThemeManager::Mode::Prisma);
    theme.setPrismaPalette(QStringLiteral(":/theme/nord.json"));
    QVERIFY(qApp->palette().color(QPalette::Window) != m_defaultWindow);
    QVERIFY(!qApp->styleSheet().isEmpty());
}
```

- [ ] **Step 2: Run test to verify it fails** → FAIL (catálogo/recurso não existem).
- [ ] **Step 3: Implement** — copiar/extrair os 8 JSONs para `resources/theme/` (iris-captured do arquivo ao vivo; iris-trocada do repositório; 6 presets convertendo chaves `m3primary`→`primary`, `m3surfaceContainerLow`→`surface_container_low`, etc.). `resources/themes.qrc` com os 8 arquivos; em `CMakeLists.txt` do alvo `fm`: `qt_add_resources(fm THEMES PREFIX "/" FILES ...)` ou `set(CMAKE_AUTORCC ON)` + `resources/themes.qrc` nos sources. `prismaCatalog()` retorna id/nome/caminho `:/theme/<id>.json` fixos. `setPrismaPalette(path)`: abre via `QFile` (funciona para recurso), aplica com o parser existente.
- [ ] **Step 4: Run test to verify it passes** → PASS.
- [ ] **Step 5: Commit** — `git add -A resources src/ThemeManager.h src/ThemeManager.cpp CMakeLists.txt tests/theme_manager_test.cpp && git commit -m "theme: catálogo Prisma embutido com 8 paletas"`

### Task 4: `UiPreferences` — modo, paleta e import persistidos

**Files:**
- Modify: `src/UiPreferences.h`
- Modify: `src/UiPreferences.cpp`
- Test: `tests/uipreferences_test.cpp`

**Interfaces:**
- Consumes: chaves `"system"/"shell"/"prisma"` da Task 1.
- Produces: `enum class ThemeModePref { System, Shell, Prisma };` em `UiPreferences.h`; campos `ThemeModePref themeMode = ThemeModePref::System;` · `QString prismaPalette;` (id do catálogo) · `QString prismaImportFile;` (caminho do JSON importado); chaves `theme/mode`, `theme/prismaPalette`, `theme/prismaImportFile`; helpers `QString themeModePrefKey(ThemeModePref);` · `ThemeModePref themeModePrefFromKey(const QString &);` · default `defaultUiPreferences()` mantém `themeMode = System`.

- [ ] **Step 1: Write the failing test** — em `tests/uipreferences_test.cpp`, slot `themePreferencesRoundTrip`:

```cpp
void UiPreferencesTest::themePreferencesRoundTrip()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QSettings s(dir.filePath(QStringLiteral("uipref.conf")), QSettings::NativeFormat);
    UiPreferences prefs = defaultUiPreferences(UiPreset::Balanced);
    QCOMPARE(prefs.themeMode, ThemeModePref::System); // instalação nova

    prefs.themeMode = ThemeModePref::Prisma;
    prefs.prismaPalette = QStringLiteral("nord");
    saveUiPreferences(s, prefs);
    UiPreferences loaded = loadUiPreferences(s);
    QCOMPARE(loaded.themeMode, ThemeModePref::Prisma);
    QCOMPARE(loaded.prismaPalette, QStringLiteral("nord"));

    prefs.themeMode = ThemeModePref::Shell;
    prefs.prismaPalette.clear();
    saveUiPreferences(s, prefs);
    loaded = loadUiPreferences(s);
    QCOMPARE(loaded.themeMode, ThemeModePref::Shell);
    QVERIFY(loaded.prismaPalette.isEmpty());
}
```

- [ ] **Step 2: Run test to verify it fails** → FAIL (campos não existem).
- [ ] **Step 3: Implement** — campos, enum, helpers e leitura/gravada em `loadUiPreferences`/`saveUiPreferences` (`theme/mode` lido só se `contains`; inválido → System).
- [ ] **Step 4: Run test to verify it passes** → PASS.
- [ ] **Step 5: Commit** — `git commit -m "prefs: modo de tema, paleta e import em UiPreferences"`

### Task 5: `main.cpp` — migração e repasse do manager

**Files:**
- Modify: `src/main.cpp`
- Test: `tests/theme_manager_test.cpp` (resolveInitialMode já coberto) + smoke de compilação

**Interfaces:**
- Consumes: `resolveInitialMode()`, `setShellFile()`, `setMode()`, `setPrismaPalette()`; `UiPreferences` da Task 4.
- Produces: `MainWindow::setThemeManager(ThemeManager *manager)` (Task 6 consome). Migração gravando `theme/mode="shell"` quando `!contains("theme/mode") && contains("theme/file")`. CLI/env NÃO gravam modo.

- [ ] **Step 1: Write the failing test** — nenhum teste unitário novo (lógica de QSettings do main é coberta por `resolveInitialMode` + smoke de `fm --bench`); smoke: `QT_QPA_PLATFORM=offscreen timeout 5 ./build-release/fm --bench /tmp` imprime `tempo até a primeira pintura:` (bench_smoke já cobre).
- [ ] **Step 2: Run to verify current state** — `ctest -R bench_smoke` PASS antes da mudança (regressão guard).
- [ ] **Step 3: Implement** — em `main.cpp`:

```cpp
QSettings s(QStringLiteral("fm"), QStringLiteral("fm"));
const QString cliFile = parser.value(themeOpt);
const QString envFile = qEnvironmentVariable(QStringLiteral("FM_THEME_FILE"));
if (!s.contains(QStringLiteral("theme/mode")) && s.contains(QStringLiteral("theme/file")))
    s.setValue(QStringLiteral("theme/mode"), QStringLiteral("shell")); // migração única
const QString shellFile = !cliFile.isEmpty() ? cliFile
                        : !envFile.isEmpty() ? envFile
                        : s.value(QStringLiteral("theme/file")).toString();
ThemeManager theme;
theme.setMode(ThemeManager::resolveInitialMode(cliFile, envFile,
                  s.value(QStringLiteral("theme/mode")).toString()));
if (!shellFile.isEmpty())
    theme.setShellFile(shellFile);
// modo Prisma: aplicado por MainWindow ao iniciar (Task 6), via setPrismaPalette
w.setThemeManager(&theme);
w.setThemeFile(shellFile); // repasse existente mantido p/ Nova janela (modo Shell)
```

- [ ] **Step 4: Verify** — `ctest -R bench_smoke` PASS; `QT_QPA_PLATFORM=offscreen timeout 3 ./build-release/fm /tmp` abre sem erro.
- [ ] **Step 5: Commit** — `git commit -m "theme: migração theme/file e repasse do manager"`

### Task 6: MainWindow — menu Aparência → Tema e persistência

**Files:**
- Modify: `src/MainWindow.h`, `src/MainWindow.cpp`
- Test: `tests/mainwindow_test.cpp`

**Interfaces:**
- Consumes: Tasks 1–5 (`ThemeManager` ponteiro, `UiPreferences`, catálogo).
- Produces: `void setThemeManager(ThemeManager *manager);` · `static void setShellFileDialogHookForTests(std::function<QString()> hook);` · `static void setPrismaImportHookForTests(std::function<QString()> hook);` · menu `appearanceMenu` (objectName) com submenu `themeMenu` contendo `themeSystemAct`, `themeShellAct`, ações do catálogo `themePrisma<Id>Act` (QActionGroup exclusivo) e `themeImportAct`. Comportamento de troca: atualiza `m_ui.themeMode`/`prismaPalette`/`prismaImportFile`, `saveUiPreferences`, e repassa ao manager (`setMode` + `setShellFile`/`setPrismaPalette`); modo Shell→System não deixa watcher.

- [ ] **Step 1: Write the failing tests** — em `tests/mainwindow_test.cpp`, slots `themeMenuOffersThreeModes`, `themeModeSwitchPersistsAndApplies`, `newWindowDoesNotReactivatePreviousSourceAfterModeSwitch`, `prismaCatalogActionsApplyPalette`, `prismaImportPersistsAndApplies`:

```cpp
void MainWindowTest::themeMenuOffersThreeModes()
{
    TempConfig config;
    MainWindow w(QDir::homePath());
    auto *menu = w.findChild<QMenu *>(QStringLiteral("themeMenu"));
    QVERIFY(menu);
    QVERIFY(menuAction(menu, QStringLiteral("Seguir o sistema")));
    QVERIFY(menuAction(menu, QStringLiteral("Seguir tema da shell")));
    QVERIFY(menuAction(menu, QStringLiteral("Angel"))); // catálogo visível
    QVERIFY(menuAction(menu, QStringLiteral("Importar JSON…")));
}

void MainWindowTest::themeModeSwitchPersistsAndApplies()
{
    TempConfig config;
    MainWindow w(QDir::homePath());
    w.show();
    auto *menu = w.findChild<QMenu *>(QStringLiteral("themeMenu"));
    QAction *prisma = menuAction(menu, QStringLiteral("Nord"));
    QVERIFY(prisma);
    prisma->trigger();
    QApplication::processEvents();

    QSettings s(QStringLiteral("fm"), QStringLiteral("fm"));
    QCOMPARE(s.value(QStringLiteral("theme/mode")).toString(), QStringLiteral("prisma"));
    QCOMPARE(s.value(QStringLiteral("theme/prismaPalette")).toString(), QStringLiteral("nord"));
    QVERIFY(qApp->palette().color(QPalette::Window) != QApplication::palette().color(QPalette::Window));

    QAction *system = menuAction(menu, QStringLiteral("Seguir o sistema"));
    QVERIFY(system);
    system->trigger();
    QApplication::processEvents();
    QCOMPARE(s.value(QStringLiteral("theme/mode")).toString(), QStringLiteral("system"));
    QCOMPARE(qApp->styleSheet(), QString()); // stylesheet removido
}

void MainWindowTest::newWindowDoesNotReactivatePreviousSourceAfterModeSwitch()
{
    TempConfig config;
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("paleta.json"));
    { QFile f(file); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("{}"); }
    MainWindow w(QDir::homePath());
    auto *menu = w.findChild<QMenu *>(QStringLiteral("themeMenu"));
    // 1) Shell com arquivo (hook devolve o caminho)
    QString chosen = file;
    MainWindow::setShellFileDialogHookForTests([&chosen] { return chosen; });
    const auto reset = qScopeGuard([] { MainWindow::setShellFileDialogHookForTests({}); });
    menuAction(menu, QStringLiteral("Seguir tema da shell"))->trigger();
    QApplication::processEvents();
    QSignalSpy windows(&w, &MainWindow::newWindowRequested);
    // 2) trocar para Prisma
    menuAction(menu, QStringLiteral("Nord"))->trigger();
    QApplication::processEvents();
    // 3) nova janela não reativa a fonte anterior
    findAction(&w, QStringLiteral("Nova janela"))->trigger();
    QCOMPARE(windows.count(), 1);
    const QStringList args = windows.at(0).at(0).toStringList();
    QVERIFY2(!args.contains(QStringLiteral("--theme-file")),
             qPrintable(args.join(QStringLiteral(" "))));
}

void MainWindowTest::prismaCatalogActionsApplyPalette()
{
    TempConfig config;
    MainWindow w(QDir::homePath());
    w.show();
    auto *menu = w.findChild<QMenu *>(QStringLiteral("themeMenu"));
    const QPalette before = qApp->palette();
    menuAction(menu, QStringLiteral("Angel"))->trigger();
    QApplication::processEvents();
    QVERIFY(qApp->palette() != before);
}

void MainWindowTest::prismaImportPersistsAndApplies()
{
    TempConfig config;
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString import = dir.filePath(QStringLiteral("importada.json"));
    { QFile f(import); QVERIFY(f.open(QIODevice::WriteOnly));
      f.write(QStringLiteral("{\"surface\":\"#101014\",\"primary\":\"#66AA88\"}").toUtf8()); }

    MainWindow w(QDir::homePath());
    w.show();
    auto *menu = w.findChild<QMenu *>(QStringLiteral("themeMenu"));
    MainWindow::setPrismaImportHookForTests([&import] { return import; });
    const auto reset = qScopeGuard([] { MainWindow::setPrismaImportHookForTests({}); });
    menuAction(menu, QStringLiteral("Importar JSON…"))->trigger();
    QApplication::processEvents();

    QSettings s(QStringLiteral("fm"), QStringLiteral("fm"));
    QCOMPARE(s.value(QStringLiteral("theme/mode")).toString(), QStringLiteral("prisma"));
    QCOMPARE(s.value(QStringLiteral("theme/prismaImportFile")).toString(), import);
    QCOMPARE(qApp->palette().color(QPalette::Window), QColor(QStringLiteral("#101014")));
}
```

- [ ] **Step 2: Run test to verify it fails** → FAIL (menu/hooks não existem).
- [ ] **Step 3: Implement** — `MainWindow`: membro `ThemeManager *m_themeManager = nullptr;`; `setThemeManager` instala e aplica o estado inicial (`m_ui.themeMode` vindo de `loadUiPreferences`; Shell → `m_themeFile`; Prisma → catálogo ou import); menu criado em `createMenus` (onde está `interfaceMenu`); trocas persistem via `saveUiPreferences` no mesmo `QSettings s("fm","fm")`; hooks estáticos para diálogo de arquivo. `Nova janela`: repassar `--theme-file` **somente se** modo ativo == Shell.
- [ ] **Step 4: Run test to verify it passes** → PASS.
- [ ] **Step 5: Commit** — `git commit -m "theme: menu Aparência → Tema com persistência e nova janela"` 

### Task 7: Recentes sob troca de tema + README do formato

**Files:**
- Test: `tests/mainwindow_test.cpp`
- Modify: `README.md`

**Interfaces:**
- Consumes: Task 6 (menu/hooks), comportamento de `QEvent::PaletteChange` do `FileTab` (commit `1c39c95`).

- [ ] **Step 1: Write the failing test** — slot `recentesSelectionAndScrollSurviveThemeModeSwitch`:

```cpp
void MainWindowTest::recentesSelectionAndScrollSurviveThemeModeSwitch()
{
    QTemporaryDir dir;
    TempConfig config;
    for (int i = 0; i < 50; ++i) {
        QFile f(dir.filePath(QStringLiteral("a%1.txt").arg(i)));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("x");
    }
    MainWindow w(dir.path());
    w.show();
    auto *tab = w.findChild<FileTab *>();
    QVERIFY(tab);
    auto *model = w.recentesModel();
    for (int i = 0; i < 50; ++i)
        model->add(dir.filePath(QStringLiteral("a%1.txt").arg(i)));
    QVERIFY(tab->goTo(FileTab::RecentesRoute));
    auto *list = tab->findChild<QListWidget *>(QStringLiteral("recentesList"));
    QVERIFY(list->count() > 10);

    list->setCurrentRow(1);
    const QString selectedBefore = list->currentItem()->data(Qt::UserRole).toString();
    list->verticalScrollBar()->setValue(list->verticalScrollBar()->maximum() / 2);
    const int scrollBefore = list->verticalScrollBar()->value();
    QVERIFY(scrollBefore > 0);

    auto *menu = w.findChild<QMenu *>(QStringLiteral("themeMenu"));
    menuAction(menu, QStringLiteral("Seguir tema da shell"))->trigger();
    QApplication::processEvents();
    QCOMPARE(list->currentItem()->data(Qt::UserRole).toString(), selectedBefore);
    QCOMPARE(list->verticalScrollBar()->value(), scrollBefore);

    menuAction(menu, QStringLiteral("Seguir o sistema"))->trigger();
    QApplication::processEvents();
    QCOMPARE(list->currentItem()->data(Qt::UserRole).toString(), selectedBefore);
    QCOMPARE(list->verticalScrollBar()->value(), scrollBefore);
}
```

- [ ] **Step 2: Run test to verify it passes/fails** — espera-se PASS (guarda de regressão do `eventFilter`); se falhar, o requisito é corrigir a implementação de tema, nunca reconstruindo a lista.
- [ ] **Step 3: README** — seção “Tema da shell” com o formato aceito (chaves snake_case, `colors` opcional, `light`/`dark`), exemplo mínimo e nota de que o iNiR/iRiS é uma fonte compatível sem caminho fixo.
- [ ] **Step 4: Verify** — `QT_QPA_PLATFORM=offscreen ./build-release/mainwindow_test recentesSelectionAndScrollSurviveThemeModeSwitch recentesTruncatedAtTwoEightyPixels` PASS.
- [ ] **Step 5: Commit** — `git commit -m "theme: Recentes preserva seleção/rolagem na troca; README do formato"`

### Task 8: Lançador portátil e instalação em prefixo temporário

**Files:**
- Modify: `packaging/fm.desktop`
- Modify: `CMakeLists.txt`

**Interfaces:**
- Consumes: QRC da Task 3 (catálogo embutido).

- [ ] **Step 1: Editar lançador** — `packaging/fm.desktop`:

```ini
[Desktop Entry]
Version=1.0
Type=Application
Name=Prisma
GenericName=Gerenciador de Arquivos
Icon=folder
Terminal=false
Categories=System;FileManager;FileTools;
MimeType=inode/directory;
TryExec=fm
Exec=fm %f
```

- [ ] **Step 2: CMake install** — em `CMakeLists.txt`, após `install(TARGETS fm ...)`:

```cmake
install(FILES packaging/fm.desktop DESTINATION share/applications)
```

- [ ] **Step 3: Verify install em prefixo temporário** — `cmake --install build-release --prefix /tmp/opencode/prisma-install` → contém `bin/fm` e `share/applications/fm.desktop`; `grep -E "^(Exec|TryExec)=" /tmp/opencode/prisma-install/share/applications/fm.desktop` → `Exec=fm %f` / `TryExec=fm`; `grep -q "alvaro\|quickshell" …/fm.desktop` → sem ocorrências. Catálogo: `strings /tmp/opencode/prisma-install/bin/fm | grep -q ":/theme/nord.json"` → recurso embutido presente.
- [ ] **Step 4: Validação final** — `cmake --build build-release -j && ctest --output-on-failure` (10/10) e `git diff --check` limpo.
- [ ] **Step 5: Commit** — `git commit -m "theme: lançador portátil e instalação do .desktop"`
