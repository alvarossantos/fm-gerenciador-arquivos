# Acabamento visual do Prisma — design

**Issue:** #36 · **Branch:** `enhancement/36-acabamento-visual` · **Base:** `main` em `e73f26d`

## Intenção

A barra e os menus do Prisma hoje têm três linguagens visuais diferentes: o QSS
global só existe nos modos Shell/Prisma, o modo Sistema fica nativo e o menu de
contexto do FileTab tem estilo próprio. O resultado são botões quadrados ao lado
de redondos, estados ativos invisíveis e entrada em pasta sem transição. Este
design unifica a linguagem nos três temas, com movimento discreto e desligável.

## Objetivos

- Tokens de raio, altura, duração, easing e cores de estado em um só lugar,
  derivados da paleta ativa.
- Botões da barra com estados próprios: hover, foco de teclado, pressionado,
  ativo, menu aberto, desabilitado — o ativo persiste depois que o ponteiro sai.
- Menus e submenus com a mesma geometria (raio 8 no menu, 6 no item), hover
  animado em 120 ms com destaque desde o primeiro quadro, item pai destacado
  enquanto o submenu está aberto, foco por teclado e Esc preservados.
- Entrada de pasta com fade de 140 ms ancorado em `goTo()`, sem reapresentar o
  conteúdo anterior, sem atrasar interação nem mover foco.
- Preferência de animação: menu Aparência, `PRISMA_NO_ANIMATIONS`, e detecção do
  ambiente. Desligado ⇒ estados imediatos, inclusive hover, foco e seleção.

## Não-objetivos

- Reestilizar listas, abas, painel lateral ou a página inicial (mantêm o que já
  existe nos modos Shell/Prisma).
- Novas paletas, glassmorphism, sombras elaboradas.
- Qualquer animação que percorra propriedades de layout (largura, altura,
  posição) — apenas opacidade e cor.
- Renomear ações, atalhos ou `objectName`s que os testes usam.

## Abordagens consideradas

- **A — módulo próprio com pintura e animação** *(escolhida)*: `PrismaStyle`
  (tokens + QSS base), `PrismaToolButton` (estados pintados, animados),
  `MenuHoverStyle` (QProxyStyle com overlay animado no item) e fade de pasta no
  `FileTab`. Entrega os quatro pedidos literalmente e é testável em offscreen.
- **B — só QSS**: unifica raio/altura e o estado ativo, mas hover de menu
  troca de cor instantaneamente. Rejeitada: não entrega a animação pedida.
- **C — prévia HTML antes do código**: rejeitada pelo usuário, que quer revisar
  no próprio Prisma.

## Tokens (proposta, valores fixados)

| Token | Valor |
|---|---|
| raio do controle (botões/menu) | 8 px |
| raio do item de menu | 6 px (concêntrico: 8 − padding 2) |
| altura mínima do botão de ícone | 32 px (hit area ≥ 32×32; botões com texto ≥ 36 de altura) |
| hover / foco / pressionado | 120 ms |
| entrada de pasta | 140 ms, `QEasingCurve::OutCubic` |
| saída de hover | 100 ms, mais curta que a entrada |
| ativo (fundo) | `Highlight`/`primary_container` + texto `HighlightedText`/`on` |
| foco de teclado | contorno 2 px `Highlight`, offset −1 |

Cores sempre derivadas da paleta ativa (modo Sistema) ou dos tokens da shell
(modos Shell/Prisma). Contraste mínimo verificado em teste: ≥ 3:1 para fundo de
estado contra a barra e ≥ 4,5:1 para texto.

## Escopo do estilo por modo

- **Shell/Prisma**: QSS global como hoje, com os valores fixos substituídos
  pelos tokens e os estados novos (foco, pressionado, menu-aberto).
- **Sistema**: QSS reduzido, escopado por `objectName` — `QToolBar#navigationToolbar`
  e os menus do app (`filesMenu`, `viewMenu`, `themeMenu`, `appearanceMenu`,
  `interfaceMenu`, `showAllTabsMenu`, `fileContextMenu`). Nada de reestilizar
  widgets de terceiros.

## Movimento

- `PrismaMotion::enabled()` é a única cancela: `PRISMA_NO_ANIMATIONS`, preferência
  `ui/animations` e `enable-animations` do ambiente (via `gsettings`, quando
  disponível; caminho do comando injetável para os testes).
- Botões: `QPropertyAnimation` sobre propriedades próprias `hoverProgress`,
  `pressProgress`, `activeProgress`.
- Menus: `MenuHoverStyle` (QProxyStyle) desenha um overlay arredondado por cima
  do item com alfa animado; remove a dependência de `QMenu::item:selected`.
- Pasta: `QGraphicsOpacityEffect` na view ativa; a animação anterior é
  interrompida, mantendo só o destino atual. O efeito não é aplicado quando o
  movimento está desligado (estado final imediato).

## Arquivos

- Criar: `src/PrismaStyle.{h,cpp}`, `src/PrismaToolButton.{h,cpp}`,
  `src/MenuHoverStyle.{h,cpp}`, `src/PrismaMotion.{h,cpp}` e testes
  (`tests/prisma_style_test.cpp`, `tests/toolbutton_state_test.cpp`,
  `tests/menu_hover_test.cpp`, `tests/folder_transition_test.cpp`).
- Modificar: `src/ThemeManager.cpp`, `src/MainWindow.cpp` (botões da barra, do
  breadcrumb e a preferência no menu Aparência), `src/FileTab.cpp` (`goTo`),
  `src/UiPreferences.{h,cpp}`, `CMakeLists.txt`.

## Validação

- CTest completo em Release (inclui novos testes e regressões existentes),
  `git diff --check`, build sem warnings novos.
- Capturas em claro e escuro, janela estreita e vídeo curto (ferramenta offscreen
  de captura fora do repo, em `/tmp/opencode`).
- Revisão visual do usuário no Prisma instalado, em sessão gráfica.