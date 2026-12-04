# Presets de interface, ícones próprios e menus arredondados

## Intenção

Depois de validado o tema no iNiR, três problemas de apresentação ficaram visíveis:

1. Na grade de arquivos, ícones ficam distantes e pequenos mesmo com `iconSize` maior: aumentar o ícone aumenta também o vazio ao redor.
2. Os botões ainda usam ícones do tema do sistema (aparência Dolphin/Breeze), sem identidade própria.
3. Alguns popups de menu têm `border-radius`, mas as pontas continuam quadradas.

## Objetivos

- Aproximar ícones e texto na grade, mantendo legenda e zoom funcionais em Compacta/Equilibrada/Avançada.
- Substituir os ícones dos botões por um conjunto próprio, coerente com as paletas Prisma.
- Fazer todos os popups de `QMenu` terem cantos realmente arredondados.
- Manter PR #29 (`feat/aparencia-tema`) intacto; este trabalho vive em branch e PR separados.

## Não-objetivos

- Trocar ícones de tipo de arquivo/pasta (`QIcon::fromTheme` por MIME) — fora do pedido.
- Reescrever a grade em QML/Quick ou trocar `QListView`.
- Refatoração do CMake, Lixeira, preferência de abertura, sessões reais KDE/GNOME.
- Alterar paletas, `--theme-file`, `FM_THEME_FILE` ou a migração de modo.

## Restrições

- `QListView` em `IconMode` com `GridLegendDelegate`; zoom e legendas já têm testes.
- `ThemeManager` aplica um QSS global; a paleta pode trocar em runtime via Shell/Prisma/System.
- Qualquer ícone embedado precisa estar no QRC e disponível em binário instalado em prefixo limpo.
- Build Release + CTest precisam permanecer verdes; `git diff --check` limpo entre base e HEAD.

## Abordagens consideradas

- **A (escolhida): ajuste cirúrgico.** Corrigir a fórmula da célula e do zoom, incluir SVGs monocromáticos no QRC e um helper único para popups de menu. Mantém os widgets atuais e o custo é baixo.
- **B (rejeitada): delegate dedicado.** Desenhar ícone/texto manualmente daria controle milimétrico, mas duplicaria layout, elide e seleção do `QStyledItemDelegate`, com mais risco e mais testes, sem necessidade para o sintoma relatado.

## Desenho

### 1. Grade dos presets

- Em `FileTab::applyUiPreferences`, trocar `gridCell = max(96, iconSize * 2 + 48)` por `gridCell = max(96, iconSize + 32)`. Resultado: 32→96, 48→96, 64→96; o vazio deixa de crescer no dobro do ícone.
- Em `FileTab::setZoom`, calcular a célula a partir do ícone já escalado (`max(96, iconSide + 32)`), não do `m_gridBase` escalado, e somar `legendHeight` na altura como hoje.
- Reduzir `m_icons->setSpacing(8)` para um valor pequeno (0–2 px), evitando padding duplo com a célula.
- Atualizar os testes de zoom/preset para afirmar que a célula acompanha o ícone de perto e continua acomodando uma ou duas legendas em 50% e 200%.

### 2. Ícones dos botões

- Criar `resources/icons/*.svg` (traço de 1,5–2 px, 24×24, forma geométrica simples) e `resources/icons.qrc`.
- Incluir o QRC em `fm`, `mainwindow_test` e `theme_manager_test` no CMake, ao lado de `themes.qrc`.
- Helper `PrismaIcons::icon(name)` gera `QIcon` a partir do SVG em branco e tinge com a cor de `QPalette::ButtonText`/`WindowText` via `QPainter` com `CompositionMode_SourceIn`, cacheado por nome/cor. Ícones desabilitados usam `QPalette::Disabled, ButtonText`.
- `MainWindow` usa esse helper para os botões da toolbar (Arquivos, Voltar, Avançar, Subir, Visualização, lista, grade, preview, ocultos, zoom in/out/reset, nova aba, nova janela) e atualiza o cache quando `ThemeManager` emitir `themeApplied`.
- Manter `QIcon::fromTheme` para ícones de contexto/MIME, que não foram pedidos.

### 3. Menus arredondados

- Criar helper `makePrismaMenu(parent)` que aplica `Qt::WA_TranslucentBackground`, remove drop shadow nativo e usa `Qt::FramelessWindowHint` mantendo `Qt::Popup`.
- Aplicar em todos os pontos de criação de `QMenu` (`MainWindow` e `FileTab`), inclusive menus de contexto e submenus.
- Ajustar QSS: `QMenu` com raio 10–12 px e `QMenu::item` com raio 6 px, mantendo `padding` para o fundo arredondado não ser cortado.
- Teste verifica o atributo nos menus criados por `MainWindow` e `FileTab`.

## Validação

- `cmake --build build-release -j$(nproc)` sem erros.
- `ctest --test-dir build-release --timeout 120`: 10 testes atuais + novos, verde.
- `git diff --check <base>..HEAD` limpo.
- Inspeção manual na sessão iNiR: presets Compacta/Equilibrada/Avançada, zoom 50/100/200, legenda de tamanho/data, troca de paleta ao vivo e abertura de menus (Arquivos, Visualização, contexto) com cantos arredondados.

## Próximo passo

Aprovação desta spec; depois gerar o plano de implementação com `writing-plans`.
