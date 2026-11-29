# Validação — favoritos persistentes (Issue #9, primeiro recorte)

Branch: `feat/favoritos-persistentes` — base `main@9ef8a3d`.

## Gates

| Gate | Resultado |
|---|---|
| `git diff --check` | vazio |
| Build Release (`cmake --build build-release -j4`) | ok, **0 warnings** |
| CTest Release | **8/8** (100%), 3 execuções consecutivas |
| CTest Debug | **8/8** (100%), 3 execuções consecutivas |
| Bench (7 rodadas, 1ª descartada) | **mediana 155,5 ms** das 6 restantes — abaixo do limite de 180 ms |
| Validação visual no iNiR | aprovada pelo usuário nos três presets com `app-palette.json`, capturas refeitas após a alça de arraste |

## Bench

Comando (por rodada):

```bash
XDG_CONFIG_HOME=<temp> QT_QPA_PLATFORM=offscreen ./build-release/fm --bench <temp>
```

Medida original: 159, 157, 121, 95, 87, 89, 86 ms (mediana 92,0 ms).
Medida final, após todas as correções de teclado e da alça: 156, 163, 158, 154, 156,
155, 146 ms. Descartada a 1ª (156); das seis restantes (163, 158, 154, 156, 155, 146),
mediana **155,5 ms**.

## Validação visual

Executado na sessão iNiR (`WAYLAND_DISPLAY=wayland-0`, `XDG_CURRENT_DESKTOP=umbriel`),
com `FM_THEME_FILE=~/.local/state/quickshell/user/generated/app-palette.json` e três
diretórios fixados (Projetos, Downloads, Documentos). Capturas refeitas em workspace
dedicado: `/home/alvaro/fm-capture-workspace/captures/{compact,balanced,advanced}.png`,
com configs e logs em `/home/alvaro/fm-capture-workspace/config/` e `captures/`.

- Compacta: grupo `★ Favoritos (3)` recolhível na lateral, com cabeçalho selecionável
  por teclado; alça de arraste visível no fim de cada favorito; `Da aba` e `Dispositivos` ocultos.
- Equilibrada e Avançada: favoritos dentro de `Da aba`; sem sobreposição nos painéis.
- Paleta da shell aplicada nos três presets; logs de execução vazios nas três capturas.

Confirmação do usuário: **Validado**.

## Notas de implementação

- Qt 6.12 não tem `QFontMetrics::lineHeight()`; o delegate usa `height()`.
- `QSettings("fm", "fm")` mantém o caminho resolvido em cache dentro do processo de teste;
  os testes de favoritos chamam `clearFavorites()` após `TempConfig` para isolamento.
- A reordenação por arraste usa `rowsMoved` do modelo da lateral e reaplica a ordem via
  `FavoritesModel::reorder()`; itens que não são favoritos têm drag/drop desabilitados.
- Revisão fresca do branch apontou quatro pontos, todos corrigidos com teste: clique real
  no cabeçalho `★ Favoritos (N)` alterna o colapso; `setFavorites()` não duplica conexão;
  falha de `Corrigir caminho…` distingue duplicata de caminho inválido; `rebuildPlaces()`
  atualiza a seleção da lateral.
- Segunda rodada de review: persistência concorrente passou a recarregar o estado gravado
  antes de cada mutação e a aplicar a operação por identidade de caminho; cabeçalho
  `favorites` recebe foco e alterna colapso com Espaço/Enter; favorito com caminho
  indisponível mantém `ItemIsEnabled`/`ItemIsSelectable`, abre o menu com a tecla Menu/F10
  e bloqueia a navegação com aviso; `Alt+↑`/`Alt+↓` só realoca a seleção quando
  `FavoriteIndexRole` é válido; arraste começa apenas na alça desenhada pelo delegate.
- Os testes agora fixam `QSettings::setPath()` para o diretório temporário, evitando
  escrita na config real do usuário. A asserção de ordem persistida foi trocada de busca
  de letras no JSON bruto para leitura estruturada via `FavoritesModel` — o nome
  aleatório do `QTemporaryDir` continha `A`/`B`/`C` e causava falha intermitente.
