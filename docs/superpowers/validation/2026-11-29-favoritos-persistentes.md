# Validação — favoritos persistentes (Issue #9, primeiro recorte)

Branch: `feat/favoritos-persistentes` — base `main@9ef8a3d`.

## Gates

| Gate | Resultado |
|---|---|
| `git diff --check` | vazio |
| Build Release (`cmake --build build-release -j4`) | ok, **0 warnings** |
| CTest Release | **8/8** (100%) |
| CTest Debug | **8/8** (100%) |
| Bench (7 rodadas, 1ª descartada) | **mediana 92,0 ms** das 6 restantes — abaixo do limite de 180 ms |
| Validação visual no iNiR | aprovada pelo usuário nos três presets com `app-palette.json` |

## Bench

Comando (por rodada):

```bash
XDG_CONFIG_HOME=<temp> QT_QPA_PLATFORM=offscreen ./build-release/fm --bench <temp>
```

Rodadas: 159, 157, 121, 95, 87, 89, 86 ms. Descartada a 1ª (159).
Das seis restantes: 157, 121, 95, 89, 87, 86 → mediana **92,0 ms**.
Medida refeita após os ajustes do revisor (build/CTest/bench repetidos).

## Validação visual

Executado na sessão iNiR (`WAYLAND_DISPLAY=wayland-0`, `XDG_CURRENT_DESKTOP=umbriel`),
com `FM_THEME_FILE=~/.local/state/quickshell/user/generated/app-palette.json` e três
diretórios fixados (Projetos, Downloads, Documentos). Capturas em
`/tmp/opencode/fm-visual/{compact,balanced,advanced}.png`.

- Compacta: grupo `★ Favoritos (3)` recolhível na lateral; `Da aba` e `Dispositivos` ocultos.
- Equilibrada e Avançada: favoritos dentro de `Da aba`; sem sobreposição nos painéis.
- Paleta da shell aplicada nos três presets; nenhuma mensagem de erro nos logs de execução.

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
