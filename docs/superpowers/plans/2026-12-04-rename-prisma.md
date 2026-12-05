# Renomeação para Prisma — plano de implementação

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Renomear binário/lançador/identidade para `prisma` e migrar o perfil `fm` → `prisma` uma única vez, sem perder preferências.

**Architecture:** Identidade centralizada em `src/AppSettings.h` (header-only) e migração atômica com lock em `src/SettingsMigration.{h,cpp}`. `main.cpp` migra antes de qualquer `QSettings`/worker. Tema aceita `PRISMA_*` com fallback `FM_*`.

**Tech Stack:** C++/Qt 6 Widgets, CMake, CTest, QSettings/QSaveFile/QLockFile.

**Spec:** `docs/superpowers/specs/2026-12-04-rename-prisma-design.md`

## Global Constraints

- Preservar `fm://`, `.fm-op-*`, `.fm-compress-*`, `.fm-extract-*`, `.fm-backup-*` e formatos de clipboard.
- Nunca alterar `fm/fm.conf`; migração só copia.
- `--theme-file` > `PRISMA_*` > `FM_*`.
- Perfil novo existente nunca é sobrescrito.
- Sem trailers de coautoria nos commits.

## Review Focus

- `XDG_CONFIG_HOME` não definido e definido: caminhos precisam casar com o Qt.
- Falha de escrita não pode deixar `prisma.conf` parcial nem iniciar o app.
- Duas primeiras aberturas simultâneas não podem corromper/duplicar a config.
- Legado vazio ou ausente não pode criar perfil falso.
- Reverter para o binário antigo não pode ler o perfil novo.

---

### Task 1: Identidade e migração (TDD)

**Files:** Create `src/AppSettings.h`, `src/SettingsMigration.h`, `src/SettingsMigration.cpp`, `tests/settings_migration_test.cpp`; Modify `CMakeLists.txt`.

**Interfaces:**
- `AppSettings::organization()` / `application()` → `QString` (`"prisma"`)
- `AppSettings::create()` → `std::unique_ptr<QSettings>`; `createChild(QObject*)` → `QSettings*`
- `SettingsMigration::Paths { QString legacyFile, currentFile, lockFile; }`
- `enum class Status { AlreadyCurrent, NoLegacy, Migrated, Failed };`
- `struct Result { Status status; QString error; bool ok() const; }`
- `Paths defaultPaths();` `Result migrate(const Paths &);` `Result ensureMigrated();`

- [ ] Testes: limpo→NoLegacy; só legado→Migrated + bytes iguais + legado intacto; novo existente→AlreadyCurrent sem sobrescrever; lock ocupado→Failed sem arquivo; diretório sem escrita→Failed e retry após corrigir; `defaultPaths()` respeita `XDG_CONFIG_HOME`.
- [ ] Rodar e ver falhar (arquivos não existem).
- [ ] Implementar com `QSaveFile` + `QLockFile` (stale 30 s, espera 10 s) e rechecagem sob lock.
- [ ] Rodar e ver passar; commit `feat(settings): adiciona identidade prisma e migração atômica`.

### Task 2: Renomear alvo, binário, lançador e ligar a migração

**Files:** Modify `CMakeLists.txt`, `src/main.cpp`, `src/MainWindow.cpp`; Rename `packaging/fm.desktop` → `packaging/prisma.desktop`.

- [ ] `project(prisma)`, `add_executable(prisma)`, link/IPO/compile/install e `$<TARGET_FILE:prisma>`.
- [ ] `.desktop`: `Name=Prisma`, `TryExec/Exec=prisma`, `StartupWMClass=prisma`, manter `MimeType=inode/directory` e `%f`.
- [ ] `main.cpp`: `setApplicationName/setDesktopFileName/setOrganizationName("prisma")`; `ensureMigrated()` antes do primeiro `QSettings`, com diálogo «Tentar novamente»/«Sair» e saída 1 em não interativo.
- [ ] `MainWindow.cpp` passa a usar `AppSettings::create*`.
- [ ] Build e commit `feat(app): renomeia binário e lançador para prisma`.

### Task 3: Tema e «Nova janela»

**Files:** Modify `src/ThemeManager.cpp`, `src/main.cpp`, `src/MainWindow.cpp`, `tests/mainwindow_test.cpp`.

- [ ] `PRISMA_THEME_FILE` prevalece sobre `FM_THEME_FILE`; idem `MODE`.
- [ ] `newWindowEnvironment()` remove `FM_THEME_FILE` e `PRISMA_THEME_FILE`.
- [ ] Teste cobre precedência e remoção das duas variantes.
- [ ] Commit `feat(theme): aceita PRISMA_* com aliases FM_*`.

### Task 4: Consumidores de settings, testes e README

**Files:** Modify `src/FavoritesModel.cpp`, `src/RecentesModel.cpp`, `src/RecentesManager.cpp`, `tests/*`, `README.md`.

- [ ] Trocar `QSettings("fm","fm")` por `AppSettings` em produção; ajustar fixtures de teste para a identidade nova.
- [ ] README: `./build/prisma`, `~/.config/prisma/prisma.conf`, migração/volta ao antigo, `PRISMA_*`.
- [ ] CTest verde; commit `test: alinha fixtures ao perfil prisma e documenta migração`.

### Task 5: E2E e validação final

**Files:** Create `tests/settings_migration_e2e.sh`; Modify `CMakeLists.txt`.

- [ ] E2E: instalação limpa; migração com favoritos/recentes/tema/preferências; perfil novo existente; duas aberturas concorrentes; falha de escrita + retry; legado idêntico; reinício lê o novo.
- [ ] `cmake --install build --prefix temp`; validar `bin/prisma`, `.desktop`, `prisma <pasta>` e `--bench`.
- [ ] Build Release + CTest completo + `git diff --check`; commit `test: valida migração e instalação em perfil temporário`.
