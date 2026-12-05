# Renomeação do executável, lançador e perfil para Prisma — design

**Issue:** #34 · **Branch:** `enhancement/34-renomeia-executavel-prisma` · **Base:** `main` em `1fda80e`

## Intenção

O produto já se chama Prisma na interface, mas o binário (`fm`), o lançador
(`fm.desktop`), a identidade Qt e o perfil (`~/.config/fm/fm.conf`) continuam
com o nome antigo. A renomeação precisa ser invisível para quem já usa o app:
favoritos, recentes, tema e preferências continuam válidos após a primeira
abertura.

## Objetivos

- Binário e alvo CMake `prisma`; lançador `prisma.desktop`; identidade Qt
  (`applicationName`, `desktopFileName`, organização) `prisma`.
- Perfil novo `prisma/prisma.conf`, derivado do Qt e respeitando
  `XDG_CONFIG_HOME`.
- Migração única de `fm/fm.conf` → `prisma/prisma.conf`, antes de qualquer
  leitura/gravação de preferências e antes de iniciar workers.
- Compatibilidade de tema: `PRISMA_THEME_FILE`/`PRISMA_THEME_MODE` com aliases
  `FM_*`; `PRISMA_*` prevalece; `--theme-file` acima de ambos.
- Preservar `fm://`, `.fm-op-*` e formatos de clipboard.

## Não-objetivos

- Renomear o repositório no GitHub (fica para depois do merge).
- Migrar de volta: o executável antigo continua lendo `fm`. O README explica
  que mudanças feitas no Prisma ficam só no perfil novo.
- Renomear identificadores internos (`fm://`, locks `*.favorites.lock` etc. são
  derivados do caminho do settings e passam a usar `prisma.conf.*` sozinhos).

## Abordagens consideradas

- **A — só a superfície visível, mantendo `QSettings("fm","fm")`.** Menor
  risco, mas deixa `~/.config/fm` para sempre e não atende ao pedido de perfil
  com nome coerente. Rejeitada.
- **B — renomear e migrar uma vez (escolhida).** Perfil novo com cópia atômica
  do legado, lock entre processos e o arquivo antigo preservado como cópia de
  segurança.

## Migração

`src/AppSettings.h` centraliza a identidade (`organization()`/`application()` e
um `create()` que devolve `QSettings("prisma","prisma")`). `src/SettingsMigration`
concentra a lógica e é testável com caminhos explícitos:

1. **Caminho novo existe** → `AlreadyCurrent`, nada é sobrescrito.
2. **Nem novo nem legado** → `NoLegacy`, o app inicia com padrões.
3. **Só legado** → cria o diretório novo, adquire `QLockFile`
   (`prisma/.settings-migration.lock`, stale 30 s, espera 10 s), recheca o
   caminho novo sob o lock, lê o legado inteiro e grava com `QSaveFile`
   (temporário + `fsync` + `rename` atômicos). `commit()` falhou ⇒ `Failed` e
   nenhum arquivo novo parcial. O legado nunca é alterado.
4. **Lock ocupado / erro de leitura/escrita** → `Failed` com motivo. O app
   mostra «Tentar novamente»/«Sair» e sai sem tocar em preferências; a próxima
   abertura tenta de novo. Em `offscreen`/não interativo, imprime o erro e sai
   com código 1.

Duas primeiras aberturas concorrentes: a segunda espera o lock, recheca e vê o
arquivo novo pronto — não copia por cima.

Ordem em `main.cpp`: criar `QApplication`, definir a identidade, migrar, e só
então construir `ThemeManager`, `QSettings` e `MainWindow`.

## Tema e «Nova janela»

`PRISMA_THEME_FILE`/`PRISMA_THEME_MODE` são lidos primeiro; `FM_*` é fallback.
`--theme-file` continua tendo precedência sobre o ambiente. `newWindowEnvironment()`
remove as duas variantes de `*_THEME_FILE` do filho (a fonte shell é repassada
por `--theme-file`); `*_THEME_MODE` continua herdada como hoje.

## Arquivos tocados

- `CMakeLists.txt`, `packaging/fm.desktop` → `packaging/prisma.desktop`
- `src/main.cpp`, `src/MainWindow.cpp`, `src/ThemeManager.cpp`
- `src/AppSettings.h`, `src/SettingsMigration.{h,cpp}` (novos)
- `src/FavoritesModel.cpp`, `src/RecentesModel.cpp`, `src/RecentesManager.cpp`
- `tests/*` (identidade e migração), `tests/settings_migration_e2e.sh` (novo)
- `README.md`

## Validação

Prefixo e perfis temporários: instalação limpa; migração de favoritos, recentes,
tema e preferências; perfil novo já existente; duas primeiras aberturas
concorrentes; falha de escrita seguida de nova tentativa; legado byte a byte
intacto; reinício lendo o perfil novo; lançador, `prisma <pasta>` e «Nova
janela». Build Release, CTest completo e `git diff --check`.
