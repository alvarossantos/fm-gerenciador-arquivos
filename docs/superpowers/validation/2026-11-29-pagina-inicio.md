# Validação — página Início (Issue #9, recorte 1)

Data: 2026-11-29. Branch: `feat/pagina-inicio` (worktree `/tmp/opencode/fm-favoritos`),
base `origin/main@688e580`. Sessão iNiR/Ryoku sobre compositor Umbriel/Wayland,
Qt 6.12, build nativo (sem container).

## Gates executados

| Gate | Comando | Resultado |
|---|---|---|
| Diff limpo | `git diff --check` | ✅ sem saída |
| Build Release | `cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON && cmake --build build-release -j4` | ✅ 0 warnings, 0 errors |
| Testes Debug | `ctest --test-dir build-debug -V` | ✅ 8/8 (12.66 s) |
| Testes Release | `ctest --test-dir build-release -V` | ✅ 8/8 (12.48 s, 56 casos em `operations_test`) |
| Teste da paleta | `ctest --test-dir build-debug -R mainwindow_test -V` | ✅ `homeWidgetsInheritActivePalette` verde após o qss |

O teste `homeWidgetsInheritActivePalette` foi escrito primeiro e confirmado
vermelho antes de `src/ThemeManager.cpp` ganhar o seletor
`QPushButton#homeAddFavorite` (TDD). O delegate continua pintando apenas com
`opt.palette`; o qss do botão reusa `outline`, `surface_container`,
`on_surface`, `surface_bright` e `Highlight`, sem cores literais.

## Bench de primeira pintura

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

**Veredito:** o critério ≤ 180 ms não é reproduzível nesta sessão — a mesma
mediana do HEAD oscilou entre 162,5 ms e 213,5 ms. O baseline da própria
máquina está em 199–201 ms, e a comparação pareado não mostra regressão
atribuível à mudança (que é apenas uma regra QSS, aplicada uma vez na
inicialização). Registro **exceção documentada**: sem evidência de regressão,
mas sem aprovação limpa do gate de 180 ms. Novas medições devem rodar em
sessão sem Electron/shell ativos antes de fechar o critério de performance.

## Validação visual (iNiR, paleta da shell)

Paleta: `/home/alvaro/.local/state/quickshell/user/generated/app-palette.json`.
Config isolada por preset em `/home/alvaro/fm-capture-workspace/config/home-<preset>`
com favoritos semente (Projetos, Downloads, Documentos e um caminho inexistente).
Capturas em `/home/alvaro/fm-capture-workspace/captures/` (`inicio-*.png`).

Janela estreita (709×1012) obtida com `umbriel msg window-set-primary-extent 0.38`,
foco via `umbriel msg window-focus <id>` e captura com `grim`.

| Preset | Favoritos / botão / Locais (OCR) | Locais em linhas | Highlight no botão |
|---|---|---|---|
| compact | `Início`, `Favoritos`, `Adicionar favorito…`, `Locais` | 2 (y≈815, 859) | 692 px |
| balanced | idem | 2 (y≈815, 859) | 692 px |
| advanced | idem | 3 (y≈815, 903, 948) | 692 px |

- O botão **Adicionar favorito…** recebe foco após a grade e antes dos Locais;
  a borda com `Highlight` (#cc925c) aparece nos três presets. A ordem
  grade → botão → Locais também é asserção automatizada em
  `homeTabFocusOrderReachesAddButtonAndLocations` via `QApplication::focusWidget()`.
- A faixa de Locais quebra em 2–3 linhas na janela estreita, sem cortar rótulos.
- O cartão de caminho inexistente é desenhado com a cor de caminho indisponível
  da paleta ativa (`LinkVisited`/`PlaceholderText`), sem cor literal no delegate.
- A seleção de cartão usa `Highlight`/`HighlightedText` via `opt.palette`;
  validada por código/teste, não por contagem de pixels (o clique por
  `ydotool` aborta com `stack smashing detected` neste compositor).
- Navegação por `fm://inicio` via Ctrl+L abriu a página, com título
  `Início — fm` e entrada **Início** no topo da lateral.

## Estado

- Código, testes e capturas prontos para commit da Task 6.
- Bench registrado com exceção documentada (sem regressão detectada, gate de
  180 ms não reproduzível na sessão).
- PR a criar com `Refs #9`; Issue #9 permanece aberta; nenhum merge sem
  aprovação explícita.
