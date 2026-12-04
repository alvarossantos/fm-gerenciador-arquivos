# Presets, ícones próprios e menus arredondados — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Aproximar os ícones da grade, substituir os ícones de tema dos botões por um conjunto Prisma e arredondar de verdade os popups de menu.

**Architecture:** Quatro mudanças focadas nos widgets existentes: fórmula da célula/zoom do `QListView`, um helper `PrismaIcons` que rasteriza SVGs do QRC e tinge pela paleta, uso desse helper na toolbar com recarga em `themeApplied`, e um helper `PrismaMenu` que aplica fundo translúcido/frameless aos popups. Sem QML, sem trocar `QListView`, sem tocar em PR #29.

**Tech Stack:** C++17, Qt 6 Widgets (`QListView`, `QMenu`, `QIcon`, `QImageReader`, QSS), CMake/AUTORCC, Qt Test/CTest.

**Spec:** `docs/superpowers/specs/2026-12-03-ui-presets-icones-design.md`

## Global Constraints

- Branch de trabalho: `feat/ui-presets-icones`, criado de `feat/aparencia-tema` (`0d97c0d`); PR #29 não recebe commits.
- Manter `Qt6::Widgets`; não adicionar `Qt6::Svg` nem dependência externa. SVG é lido via `QImageReader` (plugin `qt6-svg` já presente no sistema).
- CTest base: 10 testes verdes em Release antes de começar.
- `git diff --check 0d97c0d..HEAD` limpo em toda ponta.
- Presets: Compacta 32 px, Equilibrada 48 px, Avançada 64 px; zoom 50–200%.
- Não alterar paletas, `ThemeManager` modos, `--theme-file`, `FM_THEME_FILE`, Recentes ou `openWithDesktop(detached=false)`.
- Comentários e mensagens de commit em pt-BR, no padrão existente (`fix:`, `feat:`).

## Review Focus

- **Troca de paleta com app aberto:** ícones precisam mudar de cor sem reiniciar; menu/menu aberto não pode ficar com cor antiga.
- **Zoom 50% e 200% com duas legendas:** célula deve acomodar texto sem cortar e sem voltar ao vazio do dobro do ícone.
- **Troca de preset com grade aberta:** `gridSize`/`iconSize` recalculados na hora, sem estado preso do preset anterior.
- **Ações desabilitadas:** ícone tingido com `Disabled` deve continuar visível, não sumir no fundo.
- **Popup em Wayland/Niri:** fundo translúcido não pode produzir cantos pretos sem composição; validar na sessão iNiR, não só em offscreen.

---

### Task 1: Célula da grade acompanha o ícone

**Files:**
- Modify: `src/FileTab.cpp:1552-1558` (`applyUiPreferences`)
- Modify: `src/FileTab.cpp:1577-1589` (`setZoom`)
- Modify: `src/FileTab.cpp:696` (`setSpacing`)
- Test: `tests/filetab_test.cpp` (novo caso na classe `FileTabTest`)

**Interfaces:**
- Consumes: `UiPreferences`, `m_gridIconBase`, `m_gridBase`, `setZoom(int)`.
- Produces: nenhuma API nova; comportamento de `applyUiPreferences`/`setZoom` com célula `max(96, ladoDoÍcone + 32)`.

- [ ] **Step 1: Escrever o teste que falha**

Adicionar a declaração na lista de slots de `FileTabTest` e o corpo:

```cpp
void FileTabTest::gridCellTracksIconWithoutDoubling()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    FileTab tab(dir.path());

    QListView *icons = nullptr;
    for (QListView *view : tab.findChildren<QListView *>()) {
        if (view->objectName() == QStringLiteral("fileIcons"))
            icons = view;
    }
    QVERIFY(icons);

    for (UiPreset preset : {UiPreset::Compact, UiPreset::Balanced, UiPreset::Advanced}) {
        tab.applyUiPreferences(defaultUiPreferences(preset));
        QCOMPARE(icons->gridSize().width(), 96);
        QVERIFY(icons->gridSize().width() >= icons->iconSize().width());
    }

    tab.applyUiPreferences(defaultUiPreferences(UiPreset::Advanced));
    QCOMPARE(icons->iconSize(), QSize(64, 64));
    tab.setZoom(200);
    QCOMPARE(icons->iconSize(), QSize(128, 128));
    QVERIFY(icons->gridSize().width() >= icons->iconSize().width());
    QVERIFY(icons->gridSize().width() < 2 * 96);
}
```

- [ ] **Step 2: Rodar e ver falhar**

```bash
cmake --build build-release --target filetab_test -j"$(nproc)"
QT_QPA_PLATFORM=offscreen ./build-release/filetab_test gridCellTracksIconWithoutDoubling
```

Esperado: FAIL em `QCOMPARE(icons->gridSize().width(), 96)` (atual 112/144/176).

- [ ] **Step 3: Implementar a fórmula**

Em `applyUiPreferences`:

```cpp
const int gridCell = qMax(96, prefs.iconSize + 32);
```

Em `setZoom`, calcular a célula a partir do ícone já escalado:

```cpp
const int gridSide = qMax(16, m_gridIconBase.width() * m_zoom / 100);
const int cell = qMax(96, gridSide + 32);
```

Trocar `m_icons->setSpacing(8)` por `m_icons->setSpacing(2)`.

- [ ] **Step 4: Rodar o teste e a classe inteira**

```bash
cmake --build build-release --target filetab_test -j"$(nproc)"
QT_QPA_PLATFORM=offscreen ./build-release/filetab_test gridCellTracksIconWithoutDoubling
QT_QPA_PLATFORM=offscreen ./build-release/filetab_test
```

Esperado: novo caso PASS e os casos existentes de zoom/legenda/preset também PASS.

- [ ] **Step 5: Commit**

```bash
git add src/FileTab.cpp tests/filetab_test.cpp
git commit -m "fix: aproxima ícones da grade e corrige o zoom

A célula deixa de crescer no dobro do ícone; zoom parte do ícone
escalado e mantém o padding fixo. Refs #9"
```

---

### Task 2: Conjunto de ícones Prisma embutido

**Files:**
- Create: `resources/icons.qrc`
- Create: `resources/icons/files.svg`, `back.svg`, `forward.svg`, `up.svg`,
  `view.svg`, `list.svg`, `grid.svg`, `preview.svg`, `hidden.svg`,
  `zoom-in.svg`, `zoom-out.svg`, `zoom-reset.svg`, `new-tab.svg`, `new-window.svg`
- Create: `src/PrismaIcons.h`
- Create: `src/PrismaIcons.cpp`
- Modify: `CMakeLists.txt:14-31` (target `fm`) e `:74` (target `mainwindow_test`)
- Test: `tests/mainwindow_test.cpp`

**Interfaces:**
- Produces:

```cpp
namespace PrismaIcons {
QIcon icon(const QString &name);
void clearCache();
}
```

- `icon()` lê `:/icons/<name>.svg`; retorna `QIcon()` se o recurso não existir.
- `clearCache()` descarta os ícones tingidos (chamado em `themeApplied`).

- [ ] **Step 1: Escrever o teste que falha**

Adicionar `#include "PrismaIcons.h"` em `tests/mainwindow_test.cpp`, declarar o slot e escrever:

```cpp
void MainWindowTest::prismaIconResourcesAreEmbedded()
{
    QVERIFY(QFile::exists(QStringLiteral(":/icons/back.svg")));

    const QIcon icon = PrismaIcons::icon(QStringLiteral("back"));
    QVERIFY(!icon.isNull());
    const QPixmap pm = icon.pixmap(24, 24);
    QVERIFY(!pm.isNull());

    const QImage img = pm.toImage();
    const QColor expected = qApp->palette().color(QPalette::ButtonText);
    bool tinted = false;
    for (int y = 0; y < img.height() && !tinted; ++y) {
        for (int x = 0; x < img.width(); ++x) {
            const QColor c = img.pixelColor(x, y);
            if (c.alpha() > 200 && c.rgb() == expected.rgb()) {
                tinted = true;
                break;
            }
        }
    }
    QVERIFY(tinted);
}
```

- [ ] **Step 2: Rodar e ver falhar**

```bash
cmake --build build-release --target mainwindow_test -j"$(nproc)"
QT_QPA_PLATFORM=offscreen ./build-release/mainwindow_test prismaIconResourcesAreEmbedded
```

Esperado: FAIL (recurso e helper ainda não existem).

- [ ] **Step 3: Criar os SVGs e o QRC**

Cada SVG: `viewBox="0 0 24 24"`, `fill="none"`, `stroke="#FFFFFF"`,
`stroke-width="1.8"`, `stroke-linecap="round"`, `stroke-linejoin="round"`.
Formas: `files` pasta com aba; `back/forward/up` chevrons; `view` lista+grade;
`list` linhas; `grid` quatro quadrados; `preview` painel lateral; `hidden` olho
cortado; `zoom-in/out/reset` lupa com `+`/`-`/`1:1`; `new-tab` aba com `+`;
`new-window` janela com `+`.

`resources/icons.qrc`:

```xml
<RCC>
  <qresource prefix="/icons">
    <file>icons/files.svg</file>
    <file>icons/back.svg</file>
    <file>icons/forward.svg</file>
    <file>icons/up.svg</file>
    <file>icons/view.svg</file>
    <file>icons/list.svg</file>
    <file>icons/grid.svg</file>
    <file>icons/preview.svg</file>
    <file>icons/hidden.svg</file>
    <file>icons/zoom-in.svg</file>
    <file>icons/zoom-out.svg</file>
    <file>icons/zoom-reset.svg</file>
    <file>icons/new-tab.svg</file>
    <file>icons/new-window.svg</file>
  </qresource>
</RCC>
```

- [ ] **Step 4: Implementar `PrismaIcons`**

`PrismaIcons.h`:

```cpp
#pragma once
#include <QIcon>
#include <QString>

namespace PrismaIcons {
QIcon icon(const QString &name);
void clearCache();
}
```

`PrismaIcons.cpp`: cache `QHash<QString, QIcon>`; chave = nome + cor.
Para cada cor (`ButtonText` e `Disabled/ButtonText`), ler o SVG com
`QImageReader`, tingir com `QPainter::CompositionMode_SourceIn`,
adicionar `addPixmap` normal/desabilitado e guardar no cache.
`clearCache()` limpa o hash. Não usar `QIcon::fromTheme` aqui.

- [ ] **Step 5: Ligar o QRC/CMake**

Adicionar `resources/icons.qrc` e `src/PrismaIcons.cpp` em `fm` e
`mainwindow_test`; manter `resources/themes.qrc` como está.

- [ ] **Step 6: Rodar o teste**

```bash
cmake --build build-release --target mainwindow_test -j"$(nproc)"
QT_QPA_PLATFORM=offscreen ./build-release/mainwindow_test prismaIconResourcesAreEmbedded
```

Esperado: PASS.

- [ ] **Step 7: Commit**

```bash
git add resources/icons.qrc resources/icons src/PrismaIcons.h src/PrismaIcons.cpp \
  CMakeLists.txt tests/mainwindow_test.cpp
git commit -m "feat: adiciona conjunto de ícones Prisma embutido

SVGs monocromáticos no QRC, tingidos pela paleta via QImageReader.
Refs #9"
```

---

### Task 3: Toolbar usa os ícones próprios e acompanha o tema

**Files:**
- Modify: `src/MainWindow.h` (declarar `void refreshToolbarIcons();`)
- Modify: `src/MainWindow.cpp:88-213` (criação da toolbar)
- Modify: `src/MainWindow.cpp:673-675` (`setThemeManager`) e `:709-710` (criação tardia)
- Test: `tests/mainwindow_test.cpp`

**Interfaces:**
- Consumes: `PrismaIcons::icon`, `PrismaIcons::clearCache`, `ThemeManager::themeApplied`.
- Produces: `MainWindow::refreshToolbarIcons()` privado.

- [ ] **Step 1: Escrever o teste que falha**

Declarar o slot e escrever:

```cpp
void MainWindowTest::toolbarIconsFollowThemePalette()
{
    TempConfig config;
    MainWindow w(QDir::homePath());
    w.show();

    QAction *back = findAction(&w, QStringLiteral("Voltar"));
    QVERIFY(back);
    QVERIFY(!back->icon().isNull());
    const QImage before = back->icon().pixmap(24, 24).toImage();

    auto *menu = w.findChild<QMenu *>(QStringLiteral("themeMenu"));
    QVERIFY(menu);
    menuAction(menu, QStringLiteral("Nord"))->trigger();
    QApplication::processEvents();

    const QImage after = back->icon().pixmap(24, 24).toImage();
    QVERIFY(before != after);
}
```

- [ ] **Step 2: Rodar e ver falhar**

```bash
cmake --build build-release --target mainwindow_test -j"$(nproc)"
QT_QPA_PLATFORM=offscreen ./build-release/mainwindow_test toolbarIconsFollowThemePalette
```

Esperado: FAIL (ícone ainda vem do tema e não recarrega).

- [ ] **Step 3: Trocar os ícones da toolbar**

Em `MainWindow.cpp`, incluir `PrismaIcons.h` e usar:

```cpp
m_filesMenuButton->setIcon(PrismaIcons::icon(QStringLiteral("files")));
m_back->setIcon(PrismaIcons::icon(QStringLiteral("back")));
m_forward->setIcon(PrismaIcons::icon(QStringLiteral("forward")));
m_up->setIcon(PrismaIcons::icon(QStringLiteral("up")));
m_viewMenuButton->setIcon(PrismaIcons::icon(QStringLiteral("view")));
m_listAct->setIcon(PrismaIcons::icon(QStringLiteral("list")));
m_iconsAct->setIcon(PrismaIcons::icon(QStringLiteral("grid")));
m_previewAct->setIcon(PrismaIcons::icon(QStringLiteral("preview")));
m_hiddenAct->setIcon(PrismaIcons::icon(QStringLiteral("hidden")));
m_zoomInAct->setIcon(PrismaIcons::icon(QStringLiteral("zoom-in")));
m_zoomOutAct->setIcon(PrismaIcons::icon(QStringLiteral("zoom-out")));
m_zoomResetAct->setIcon(PrismaIcons::icon(QStringLiteral("zoom-reset")));
m_newTabAct->setIcon(PrismaIcons::icon(QStringLiteral("new-tab")));
newWindowAct->setIcon(PrismaIcons::icon(QStringLiteral("new-window")));
```

Remover o lambda `icon(...)` só se ele não for mais usado; ícones de contexto/MIME
continuam com `QIcon::fromTheme`.

- [ ] **Step 4: Recarregar quando o tema mudar**

Implementar `refreshToolbarIcons()` reaplicando o bloco acima (extrair um helper
local para não duplicar o mapeamento). Conectar em `setThemeManager` e na criação
tardia de `m_themeManager` com `Qt::UniqueConnection`:

```cpp
connect(m_themeManager, &ThemeManager::themeApplied, this, [this] {
    PrismaIcons::clearCache();
    refreshToolbarIcons();
}, Qt::UniqueConnection);
```

- [ ] **Step 5: Rodar o teste e a classe**

```bash
cmake --build build-release --target mainwindow_test -j"$(nproc)"
QT_QPA_PLATFORM=offscreen ./build-release/mainwindow_test toolbarIconsFollowThemePalette
QT_QPA_PLATFORM=offscreen ./build-release/mainwindow_test
```

Esperado: PASS, inclusive testes de tema existentes.

- [ ] **Step 6: Commit**

```bash
git add src/MainWindow.h src/MainWindow.cpp tests/mainwindow_test.cpp
git commit -m "feat: usa ícones Prisma na toolbar e recarrega com o tema

Refs #9"
```

---

### Task 4: Popups de menu com cantos realmente arredondados

**Files:**
- Create: `src/PrismaMenu.h`
- Create: `src/PrismaMenu.cpp`
- Modify: `src/MainWindow.cpp` (final do construtor + menu do overflow)
- Modify: `src/FileTab.cpp` (antes dos dois `menu.exec`)
- Modify: `src/ThemeManager.cpp:288` (raio do QMenu)
- Modify: `CMakeLists.txt` (adicionar `src/PrismaMenu.cpp` em `fm`, `filetab_test`, `mainwindow_test`)
- Test: `tests/mainwindow_test.cpp`, `tests/filetab_test.cpp`

**Interfaces:**
- Produces:

```cpp
namespace PrismaMenu {
void apply(QMenu *menu); // aplica no menu e nos submenus diretos, recursivamente
}
```

- `apply` define `Qt::WA_TranslucentBackground`, `Qt::FramelessWindowHint` e
  `Qt::NoDropShadowWindowHint`, mantendo `Qt::Popup`.

- [ ] **Step 1: Escrever os testes que falham**

Em `MainWindowTest`:

```cpp
void MainWindowTest::menusUseRoundedPopupAttributes()
{
    TempConfig config;
    MainWindow w(QDir::homePath());
    w.show();

    for (const QString &name : {QStringLiteral("filesMenu"), QStringLiteral("viewMenu"),
                                QStringLiteral("interfaceMenu"), QStringLiteral("appearanceMenu"),
                                QStringLiteral("themeMenu")}) {
        auto *menu = w.findChild<QMenu *>(name);
        QVERIFY2(menu, qPrintable(name));
        QVERIFY2(menu->testAttribute(Qt::WA_TranslucentBackground), qPrintable(name));
        QVERIFY2(menu->windowFlags().testFlag(Qt::FramelessWindowHint), qPrintable(name));
    }
}
```

Em `FileTabTest`, adicionar um caso que abre o menu de contexto com
`openContextMenu(view)` e, no `setContextMenuHookForTests`, afirma:

```cpp
QVERIFY(menu->testAttribute(Qt::WA_TranslucentBackground));
QVERIFY(menu->windowFlags().testFlag(Qt::FramelessWindowHint));
```

- [ ] **Step 2: Rodar e ver falhar**

```bash
cmake --build build-release --target mainwindow_test filetab_test -j"$(nproc)"
QT_QPA_PLATFORM=offscreen ./build-release/mainwindow_test menusUseRoundedPopupAttributes
QT_QPA_PLATFORM=offscreen ./build-release/filetab_test <nome-do-novo-caso>
```

Esperado: FAIL (atributos ainda não aplicados).

- [ ] **Step 3: Implementar `PrismaMenu`**

`PrismaMenu.h`:

```cpp
#pragma once
class QMenu;

namespace PrismaMenu {
void apply(QMenu *menu);
}
```

`PrismaMenu.cpp`: se `menu` for nulo, retornar; aplicar os três flags/atributos;
iterar `menu->findChildren<QMenu *>(QString(), Qt::FindDirectChildrenOnly)` e
chamar `apply` em cada um.

- [ ] **Step 4: Aplicar nos pontos de criação**

- `MainWindow`: ao final do construtor, depois de montar todos os menus:
  `PrismaMenu::apply(m_filesMenu); PrismaMenu::apply(m_viewMenu);`
  e, após criar o menu do overflow, `PrismaMenu::apply(m_overflow->menu());`.
- `FileTab`: antes de `menu.exec(...)` em `showContextMenu` e
  `showPlacesContextMenu`, chamar `PrismaMenu::apply(&menu);`.

- [ ] **Step 5: Ajustar o QSS**

Em `ThemeManager.cpp`, trocar o raio do `QMenu` de `8px` para `10px`; manter
`padding: 4px` e `QMenu::item { border-radius: 6px; }`.

- [ ] **Step 6: Rodar os testes**

```bash
cmake --build build-release --target mainwindow_test filetab_test -j"$(nproc)"
QT_QPA_PLATFORM=offscreen ./build-release/mainwindow_test menusUseRoundedPopupAttributes
QT_QPA_PLATFORM=offscreen ./build-release/filetab_test <nome-do-novo-caso>
QT_QPA_PLATFORM=offscreen ./build-release/mainwindow_test
QT_QPA_PLATFORM=offscreen ./build-release/filetab_test
```

Esperado: PASS.

- [ ] **Step 7: Commit**

```bash
git add src/PrismaMenu.h src/PrismaMenu.cpp src/MainWindow.cpp src/FileTab.cpp \
  src/ThemeManager.cpp CMakeLists.txt tests/mainwindow_test.cpp tests/filetab_test.cpp
git commit -m "fix: arredonda popups de menu de verdade

Fundo translúcido e frameless nos QMenus; raio do QSS em 10px. Refs #9"
```

---

### Task 5: Validação final e instalação em prefixo limpo

**Files:**
- Nenhum arquivo novo; validação apenas.

**Interfaces:**
- Consumes: todas as tasks anteriores.
- Produces: ponta pronta para PR.

- [ ] **Step 1: Suíte completa em Release**

```bash
cmake --build build-release -j"$(nproc)"
ctest --test-dir build-release --timeout 120
```

Esperado: 10/10 (ou 10 + novos casos, todos verdes), sem falhas.

- [ ] **Step 2: Instalação limpa**

```bash
rm -rf /tmp/opencode/prisma-ui-install
cmake --install build-release --prefix /tmp/opencode/prisma-ui-install
rm -rf /tmp/opencode/prisma-ui-home && mkdir -p /tmp/opencode/prisma-ui-home
env -i HOME=/tmp/opencode/prisma-ui-home PATH=/usr/bin:/bin QT_QPA_PLATFORM=offscreen \
  timeout 3 /tmp/opencode/prisma-ui-install/bin/fm /tmp >/dev/null 2>&1
echo "exit=$? (124 = rodou até o timeout)"
```

Esperado: `exit=124`; binário encontra os SVGs embutidos.

- [ ] **Step 3: Diff check**

```bash
git diff --check 0d97c0d..HEAD && echo "diff-check: limpo"
```

Esperado: `diff-check: limpo`.

- [ ] **Step 4: Registrar no ledger e abrir PR**

Registrar as decisões em `.superpowers/sdd/2026-12-03-ui-presets-icones/progress.md`,
fazer push de `feat/ui-presets-icones` e abrir PR com base em `feat/aparencia-tema`
(não em `main`), `Refs #9`. PR #29 permanece aberto e intocado.

- [ ] **Step 5: Validação manual iNiR (pendente no PR)**

Na sessão iNiR: alternar Compacta/Equilibrada/Avançada, testar zoom 50/100/200 com
legendas, trocar paleta ao vivo e abrir menus Arquivos/Visualização/contexto.
Registrar o resultado no PR; não marcar como concluído antes de observar.
