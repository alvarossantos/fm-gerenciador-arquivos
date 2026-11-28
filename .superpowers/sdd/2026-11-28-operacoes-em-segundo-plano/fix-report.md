# Fix report — feedback PR #23 (HEAD `ddd6d80`)

## Finding 1 (Alta) — edição no mesmo inode após verificação pode ser perdida

- **Causa raiz**: `removeVerifiedTree()` (`src/FileOperations.cpp`, antes ~521-522) validava apenas `st_dev`, `st_ino` e tipo antes de remover. Escrita no mesmo inode preserva esses campos; a versão nova na origem podia ser apagada após `verifySourceUnchanged()` ter passado.
- **Mudança**: `src/FileOperations.cpp:524-553` — antes de remover entrada não-diretório, revalida metadados completos do snapshot: modo sempre; arquivo regular: `size`, `mtime` (`tv_sec/tv_nsec`) e digest SHA-256 (`sha256File`); link simbólico: texto de `readlink()`. Diretórios mantêm identidade+modo; mtime de diretório não é usado (mudança de filhos é coberta pela árvore verificada). Qualquer divergência/falha de leitura preserva a entrada; se `relative` não vazio retorna `true` (preservada), se raiz retorna `false`, levando o chamador a `SourceRemovalIncomplete`. `verifySourceUnchanged()` e assinatura de hooks mantidas.
- **Teste RED→GREEN**: `OperationsTest::sameInodeEditAfterVerificationPreservesNewSource` (`tests/operations_test.cpp:1133`). RED (com stash da correção, build isolado): `FAIL! Compared values are not the same\nActual (results.at(0).status): 0\nExpected (FileOps::Status::SourceRemovalIncomplete): 6` em `tests/operations_test.cpp:1200`. GREEN após correção: `PASS sameInodeEditAfterVerificationPreservesNewSource` (3 passed, 0 failed, 48ms). O teste injeta EXDEV, sobrescreve conteúdo no mesmo inode dentro de `setVerifySourceHookForTests` (retorna `true`), fixa mtime antigo, confirma `st_dev/st_ino` iguais antes/depois, e asserta `SourceRemovalIncomplete`, origem nova preservada, destino com cópia antiga, remove hook não chamado, sem `.fm-op-*`.

## Finding 2 (Média) — chmod pós-publicação atinge caminho final trocado

- **Causa raiz**: `copyEntry()` publicava e depois aplicava `::chmod()` no `publishTarget` por caminho (`src/FileOperations.cpp`, antes ~812-817). Se a pasta publicada fosse movida e outro diretório ocupasse o nome, o chmod atingia a entrada alheia.
- **Mudança**: `src/FileOperations.cpp:667-675,699-708,829-834` — abre descritor `O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC` da raiz preparada antes da publicação; falha de `open()` aborta antes de publicar com detalhe claro. Após `renameat2` bem-sucedido, aplica `fchmod(rootFd, finalDirMode)` no descritor; fecha por `qScopeGuard`. Janela curta `0700` permanece (documentada). Não afeta filhos (permissões dos filhos já aplicadas no staging antes da publicação).
- **Teste RED→GREEN**: `OperationsTest::publishedDirectoryChmodUsesDescriptorNotPath` (`tests/operations_test.cpp:1257`). RED com correção revertida para `chmod(path)`: `FAIL! Compared values are not the same\nActual (int(movedStat.st_mode & 07777)): 420\nExpected (0500): 320` em `tests/operations_test.cpp:1315` (impostora recebeu chmod). GREEN após fchmod: `PASS publishedDirectoryChmodUsesDescriptorNotPath` (3 passed, 0 failed, 4ms). O teste injeta EXDEV, usa `setRemoveSourceHookForTests` após publicação para mover a pasta publicada, criar impostora `0775` no nome final e remover origem; asserta `Done`, pasta movida `0500`, impostora `0775`, sem `.fm-op-*`.

## Gate

- RED isolado F1: `QT_QPA_PLATFORM=offscreen ./build-debug/operations_test sameInodeEditAfterVerificationPreservesNewSource` → FAIL status 0 vs 6.
- GREEN isolado F1: PASS (48ms). GREEN isolado F2: PASS (4ms). RED F2 (revertido path chmod): FAIL moved 0644 vs 0500.
- `cmake --build build-debug -j4 && QT_QPA_PLATFORM=offscreen ctest --test-dir build-debug --output-on-failure` → 7/7, 100%, 12.18s real.
- `cmake --build build-release -j4 > /tmp/fm8-feedback2-release.log 2>&1; grep -c 'warning:' /tmp/fm8-feedback2-release.log` → exit 0, `0` warnings.
- `QT_QPA_PLATFORM=offscreen ctest --test-dir build-release --output-on-failure` → 7/7, 100%, 12.21s real.
- `git diff --check` → OK.
- `FM_CROSS_FS_TEST=1` não executado; verificação real EXDEV continua externa (solicitante), não reproduzida aqui.

## Concerns

- A revalidação no remove adiciona leitura+hash por arquivo regular removido; custo aceitável pelo ganho de segurança.
- Diretórios não revalidam mtime (intencional: mudança de filhos); modo é revalidado.
- `fchmod` cobre identidade da raiz publicada; a janela `0700` entre publicação e fchmod permanece documentada, não é bug deste finding.
- `EPERM` em `bind()` do socket Unix (`createUnixSocket` em `tests/operations_test.cpp`) não observado neste ambiente; não alterado.
