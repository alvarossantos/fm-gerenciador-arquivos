# Prisma — Gerenciador de arquivos

## Dependências (Arch/CachyOS)
    sudo pacman -S qt6-base qt6-svg cmake libarchive   # qt6-svg: ícones; libarchive: bsdtar

## Compilar e rodar
    cmake -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build -j
    ./build/prisma [pasta]

## Tema

**Aparência → Tema** tem três modos:

- **Seguir o sistema**: acompanha claro/escuro pela integração do Qt (KDE Plasma
  nativo; GNOME pelo que a plataforma expõe ao Qt). Sem esquema no ambiente, usa
  a paleta padrão do Qt.
- **Seguir tema da shell**: lê um JSON de cores (estilo matugen/Material You) e
  recarrega sozinho quando o arquivo muda — trocar de wallpaper ou preset na
  shell retema o app com ele aberto.
- **Paleta do Prisma**: paletas fixas embutidas no binário (iRiS capturada,
  iRiS trocada, Angel, Catppuccin Mocha/Latte, Nord, Tokyo Night, Gruvbox) e
  opção de importar um JSON estático.

### Formato aceito em "Seguir tema da shell"

Qualquer shell pode exportar uma paleta compatível: um objeto JSON com chaves de
cores em `snake_case` (`surface`, `on_surface`, `primary`, `on_primary`,
`primary_container`, `surface_container_high`, `outline`, `app_accent`…).
Aceita também cores aninhadas em `colors` e variantes `light`/`dark` (escolha
com `PRISMA_THEME_MODE=dark|light`). Chaves são normalizadas ignorando `_` e `-`.

`PRISMA_THEME_FILE` e `PRISMA_THEME_MODE` prevalecem sobre os nomes antigos
`FM_THEME_FILE` e `FM_THEME_MODE`, que continuam funcionando como alias.

```json
{ "surface": "#14110e", "on_surface": "#f5f5f5", "primary": "#cc925c",
  "on_primary": "#1e1c1b", "surface_container_high": "#2b2723" }
```

Cores de maior prioridade para uma paleta completa: `surface`/`background`,
`on_surface`/`on_background`, `primary`, `on_primary`,
`primary_container`/`secondary_container`, `surface_container*`,
`outline`/`outline_variant`. Chaves ausentes herdam fallbacks da paleta base.

### Ordem da fonte

1. `--theme-file /caminho/paleta.json` (força "Seguir tema da shell" nesta execução)
2. variável `PRISMA_THEME_FILE` (idem; alias legado: `FM_THEME_FILE`)
3. modo/paleta salvos em `~/.config/prisma/prisma.conf` (chaves `theme/mode`,
   `theme/file`, `theme/prismaPalette`, `theme/prismaImportFile`)
4. sem nada: **Seguir o sistema** (paleta padrão do Qt)

O iNiR/iRiS é uma fonte compatível: exporta `app-palette.json` no formato acima.
Não há caminho fixo no lançador. Com uma paleta aplicada, JSON inválido ou
arquivo ausente (ex.: durante a regravação) retêm a última paleta válida.

## Perfil e migração

As preferências ficam em `~/.config/prisma/prisma.conf` (favoritos, recentes,
tema, preferências de interface; respeita `XDG_CONFIG_HOME`).

Na primeira abertura, o Prisma copia o perfil antigo `~/.config/fm/fm.conf` para
o novo caminho, com gravação atômica e lock entre processos. O arquivo antigo é
preservado como cópia de segurança e nunca é alterado. Se o perfil novo já
existir, ele é usado sem sobrescrever; se nenhum existir, o app começa com os
padrões. Se a cópia falhar (permissões, disco cheio), o app avisa e não inicia —
assim ele não grava preferências vazias sobre uma migração incompleta.

Voltar a abrir o app com o binário antigo (`fm`) lê o perfil `fm`: as mudanças
feitas depois no Prisma ficam no perfil novo e não aparecem no executável antigo.

## Atalhos
Alt+←/→/↑ navegar · Ctrl+T/W abas · Ctrl+L barra de caminho · Ctrl+1 ícones/detalhes
F11 pré-visualização · Ctrl+H ocultos · Ctrl+C/X/V · F2 renomear · Del lixeira · Shift+Del excluir

## Estrutura
- src/ThemeManager   paleta + stylesheet a partir do JSON da shell (com watcher)
- src/ThumbnailProxy miniaturas assíncronas (proxy sobre QFileSystemModel)
- src/FileTab        views, painel de lugares, preview, operações, compactar/extrair
- src/MainWindow     abas, toolbar, barra de caminho
