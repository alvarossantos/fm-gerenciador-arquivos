# Acabamento visual do Prisma — plano de implementação

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Unificar a linguagem visual da barra e dos menus nos três temas, com estados claros e movimento discreto (hover 120 ms, entrada de pasta 140 ms), sempre desligável.

**Architecture:** `PrismaMotion` é a cancela única de animação; `PrismaStyle` concentra tokens (raio, altura, duração, cores derivadas da paleta) e os QSS; `PrismaToolButton` pinta e anima seus próprios estados; `MenuHoverStyle` (QProxyStyle) anima o hover dos itens; `FileTab::goTo` dispara o fade de pasta.

**Tech Stack:** C++17/Qt 6 Widgets, CMake, CTest, QSS, QPropertyAnimation, QGraphicsOpacityEffect.

**Spec:** `docs/superpowers/specs/2026-12-05-acabamento-visual-design.md`

## Global Constraints

- Tokens vêm de `PrismaStyle`; nenhum número mágico nos componentes.
- Nunca animar propriedades de layout (largura/altura/posição) — só opacidade e cor.
- `PrismaMotion::enabled()` falso ⇒ estado final imediato (inclusive hover, foco e seleção).
- Não renomear ações, atalhos nem `objectName`s usados pelos testes existentes.
- Modo Sistema: QSS escopado a `QToolBar#navigationToolbar` e aos menus do app.
- Sem trailers de coautoria.

## Review Focus

- Contraste: estado hover/ativo contra o fundo da barra (≥3:1) e texto (≥4,5:1) nos temas claro e escuro.
- `goTo` com o mesmo caminho não deve animar (atualização, busca, zoom).
- Navegações rápidas: fade anterior interrompido, sem reapresentar a pasta anterior, sem mover foco.
- Foco de teclado e Esc continuam funcionando nos menus (regressão do `MainWindow::eventFilter`).
- Botões convertidos mantêm atalhos, tooltips e `objectName`s que os testes usam.

---

### Task 1: Cancela de movimento e tokens

**Files:** Create `src/PrismaMotion.{h,cpp}`, `src/PrismaStyle.{h,cpp}`, `tests/prisma_style_test.cpp`; Modify `CMakeLists.txt`.

**Interfaces:**
- `PrismaMotion::setPreferenceEnabled(bool)`, `setProbe(std::function<bool()>)`, `enabled()`
- `PrismaStyle::radiusControl()`, `radiusMenuItem()`, `durationHover()`, `durationFolder()`, `easingEnter()`
- `PrismaStyle::colorsFor(const QPalette &)` → `PrismaStyle::Colors { hover, active, activeText, focus, surface }`
- `PrismaStyle::contrastRatio(QColor, QColor)` (helper de teste)

- [ ] Testes: gate (env, preferência, probe), tokens, contraste claro/escuro ≥3:1 e texto ≥4,5:1.
- [ ] Rodar e ver falhar; implementar; rodar e ver passar; commit `feat(style): adiciona tokens visuais e cancela de movimento`.

### Task 2: Botões da barra animados

**Files:** Create `src/PrismaToolButton.{h,cpp}`, `tests/toolbutton_state_test.cpp`; Modify `CMakeLists.txt`.

**Interfaces:**
- `PrismaToolButton(QToolButton *parent = nullptr)`: `hoverProgress`, `pressProgress`, `activeProgress` (Q_PROPERTY double)
- `PrismaToolButton::isActive()` = checked (ou ação default marcada) ou menu visível

- [ ] Testes offscreen: hover inicia em 120 ms e atinge 1; saída volta a 0; ativo persiste sem ponteiro; `enabled()` falso ⇒ progresso final imediato; foco desenha contorno sem crash.
- [ ] Implementar; testes verdes; commit `feat(style): botão da barra com estados próprios e animados`.

### Task 3: Hover animado nos menus

**Files:** Create `src/MenuHoverStyle.{h,cpp}`, `tests/menu_hover_test.cpp`; Modify `CMakeLists.txt`.

**Interfaces:**
- `MenuHoverStyle::progress(QMenu *, QAction *)` (acesso para testes)
- instância aplicada via `menu->setStyle(new MenuHoverStyle)` nos menus do app

- [ ] Testes offscreen: hover p/100 ms ≥ 0 e anima até 1; item pai com submenu aberto fica selecionado; teclado (setCurrentAction) também anima; `enabled()` falso ⇒ imediato; Esc fecha (comportamento preservado).
- [ ] Implementar (overlay arredondado por cima do item, com base sem State_Selected); testes verdes; commit `feat(style): hover animado nos itens de menu`.

### Task 4: Ligar na barra, breadcrumb e preferências

**Files:** Modify `src/MainWindow.cpp`, `src/UiPreferences.{h,cpp}`, `tests/mainwindow_test.cpp`.

- [ ] `PrismaToolButton` para os botões da toolbar, breadcrumb e overflow, mantendo ações/atalhos/objectName.
- [ ] `ui/animations` em `UiPreferences` + item no menu Aparência; persistência.
- [ ] Testes: estado ativo persiste, navegação por Tab/Enter abre os menus como antes.
- [ ] Commit `feat(app): aplica o estilo unificado na barra e adiciona preferência de animações`.

### Task 5: Fade de entrada de pasta

**Files:** Modify `src/FileTab.{h,cpp}`, `tests/folder_transition_test.cpp`.

- [ ] Testes: `goTo` para outro diretório inicia o fade e completa em ~140 ms; mesmo caminado não anima; navegação rápida interrompe sem replay; `enabled()` falso ⇒ sem efeito; seleção preservada.
- [ ] Implementar; testes verdes; commit `feat(files): fade curto ao entrar em uma pasta`.

### Task 6: Integrar com os temas

**Files:** Modify `src/ThemeManager.cpp`.

- [ ] Substituir valores fixos do QSS pelos tokens; adicionar estados (foco, pressionado, menu-aberto).
- [ ] Modo Sistema: QSS escopado (`QToolBar#navigationToolbar` + menus do app).
- [ ] Testes existentes verdes; commit `feat(theme): tokens de estilo nos três modos de tema`.

### Task 7: Validação e PR

**Files:** — (ferramenta de captura em `/tmp/opencode`, fora do repo).

- [ ] Build Release + CTest completo + `git diff --check`.
- [ ] Capturas claro/escuro, janela estreita; vídeo curto (hover, submenu, entrada em pasta).
- [ ] Push + PR aberto para revisão visual; commit do design/plano/docs.