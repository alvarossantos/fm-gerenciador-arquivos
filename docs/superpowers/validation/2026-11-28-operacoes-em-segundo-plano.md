# Validação — operações em segundo plano (Issue #8)

Branch: `feat/operacoes-em-segundo-plano`, base `e92fad6` para a Task 6
(base inicial da Issue: `main` em `e10d98d`). Especificação:
`docs/superpowers/specs/2026-11-28-operacoes-em-segundo-plano-design.md`.
Plano: `docs/superpowers/plans/2026-11-28-operacoes-em-segundo-plano.md`.
Ledger: `.superpowers/sdd/2026-11-28-operacoes-em-segundo-plano/`.

Ambiente: Qt 6.12.1, GCC 16.2.1, Linux; suíte executada com
`QT_QPA_PLATFORM=offscreen`. Nenhuma dependência nova foi introduzida; extração,
compactação, lixeira e `bsdtar` não foram alterados.

## EXDEV injetado vs. verificação real

A suíte padrão é determinística: `setPublishHookForTests()` devolve `false` com
`*errorCode = EXDEV` na primeira renomeação, forçando o caminho
copiar → publicar → verificar origem → remover origem sem depender de um segundo
filesystem. Esse caminho é exercitado por oito testes:

| Teste | O que a injeção cobre |
|---|---|
| `exdevInjectedPublishesBeforeRemovingSource` | ordem exata `publish(temp,final)` antes de `remove(source)` |
| `sourceRewrittenWithSameSizeAndMtimeKeepsBoth` | substituição com mesmo tamanho/`mtime` detectada por SHA-256; origem preservada |
| `folderGainsFileDuringCopyKeepsBoth` | arquivo acrescentado à pasta durante a cópia; origem preservada |
| `exdevWithChangedSourceKeepsBoth` | verificação da origem antes da remoção; sem remoção quando falha |
| `removalFailureAfterPublishReportsExactMessage` | publicação concluída + falha de remoção com a mensagem exata |
| `exdevMoveOfReadOnlyFolderRemovesSource` | pasta somente leitura publicada e origem removida |
| `clipboardClaimsSkipSecondMoveBatch` / `batchFinishedSlotCanRestartSameSource` | um lote publica/remove; o outro é pulado ou reiniciado sem dono espúrio da área de transferência |

As asserções incluem bytes, inventário de `.fm-op-*` e, quando aplicável, a
ordem dos hooks de publicação/remoção. Nenhum `QSKIP` foi introduzido nesta task; o teste opt-in encerra verde sem `QSKIP`.

A ida e volta real é opt-in em
`realCrossFilesystemRoundTripWhenOptedIn()`: exige `FM_CROSS_FS_TEST=1`, origem
em `QTemporaryDir`, destino criado em `/dev/shm` e
`QStorageInfo::device()` diferente entre os dois caminhos. Sem a variável o
teste imprime `verificação real de EXDEV pendente` e retorna verde **sem criar
arquivos**. Se `/dev/shm` não existir, não for gravável ou estiver no mesmo
dispositivo, o teste também registra pendência e retorna verde — nunca pula.
Quando os dispositivos diferem, ele move um arquivo de 2 MiB para `/dev/shm` e
de volta, conferindo `Done`, bytes, ausência da origem e nenhum temporário.

Neste ambiente o comando

```bash
FM_CROSS_FS_TEST=1 QT_QPA_PLATFORM=offscreen ./build-debug/operations_test realCrossFilesystemRoundTripWhenOptedIn
```

resultou em **pendência por mesmo volume**:

```text
QINFO  : OperationsTest::realCrossFilesystemRoundTripWhenOptedIn() verificação real de EXDEV pendente: mesmo dispositivo ou volume inválido "tmpfs" "tmpfs"
PASS   : OperationsTest::realCrossFilesystemRoundTripWhenOptedIn()
Totals: 3 passed, 0 failed, 0 skipped, 0 blacklisted, 1ms
```

Ou seja: `/dev/shm` existe e é gravável, mas `QStorageInfo` reporta `tmpfs`
tanto para a origem em `QTemporaryDir` quanto para o destino; não havia dois
filesystems para exercitar o `EXDEV` real. A cobertura automatizada continua
sendo a injeção determinística listada acima.

## Resultados por task

| Task | Entrega | Evidência registrada |
|---|---|---|
| 1 — worker | cópia em blocos, publicação atômica, cancelamento, hooks | `operations_test` 7/7; suíte 7/7 |
| 2 — árvore/integridade | cópia recursiva, permissões, links, FIFO/socket, verificação da origem | `operations_test` 18/18; suíte 7/7 |
| 3 — conflito | espera com serial, cancelamento acordando worker, `KeepBoth`, `applyToRest` | `operations_test` 26/26; suíte 7/7 |
| 4 — gerente/painel | lotes simultâneos, ações do painel, claims, reescrita da área de transferência, lifecycle | `operations_test` 34/34; suíte 7/7 |
| 5 — integração | `FileTab` assíncrono, dock no `MainWindow`, `closeEvent`/shutdown | `operations_test` 34/34; `mainwindow_test` 45/45; suíte 7/7 |
| 6 — aceite | lote misto `Done`/`Skipped`/`Canceled` com resumo por item após trocar de aba; EXDEV opt-in | `operations_test` 36/36; suíte 7/7 (gate Release) |

O cenário de aceite usa `OperationsManager` + painel real em uma `QMainWindow`
com `QTabWidget`: o conflito é resolvido por `Skip` no botão do painel e o
cancelamento ocorre no primeiro bloco do terceiro item, por `manager.cancel()`
sincronizado com o worker. Após o `batchFinished`, as três linhas de status
(`concluído: done.txt`, `pulado: conflict.txt`, `cancelado: canceled.bin`) são
verificadas antes e depois de trocar de aba e voltar, com os arquivos e o
inventário de temporários conferidos.

## Gate final (Step 4 do plano)

Comandos executados exatamente como no brief:

```bash
cmake --build build-release -j4 > /tmp/fm8-release-build.log 2>&1; grep -c 'warning:' /tmp/fm8-release-build.log
QT_QPA_PLATFORM=offscreen ctest --test-dir build-release --output-on-failure
git diff --check
```

- Build Release: terminou em `[100%] Built target filetab_test`, sem erros;
  `grep -c 'warning:'` imprimiu **`0`** (o `grep` sai com status 1 quando não
  há correspondências, como esperado).
- `ctest`: **7/7 alvos**, `100% tests passed out of 7`, `Total Test time (real)
  = 10.27 sec` (inclui `operations_test` com 36 slots e `mainwindow_test`).
- `git diff --check`: saída vazia, exit `0`.
- `FM_CROSS_FS_TEST=1 ...` na suíte Release não é necessário: o gate padrão
  permanece verde sem o opt-in.

## Ressalvas registradas

- `OperationsManager::~OperationsManager()` chama `thread->wait()` com espera
  indefinida e não passa por `MainWindow::closeEvent()`. Isso foi deliberado
  nas Tasks 4/5 para não destruir worker/thread/estado antes do término real,
  mas permanece como observação: uma thread presa em hook bloqueia o
  destrutor. Nenhuma mudança de código foi feita nesta task.
- `renameat2` com `EINVAL`/`ENOSYS`/`EOPNOTSUPP` falha o item com `strerror`,
  sem detail específico por código (minor deferido da Task 1).
- Caminho assíncrono com falhas mistas de validação no início do lote perdeu a
  contagem `%2 falha(s)` no status (minor deferido da Task 5); casos "só
  falhas" e lote válido permanecem corretos.
- Flake transitório prévio em `filetab_test::executableChooserLaunchSurvivesTabClose`
  (minor deferido da Task 2); não se repetiu nos gates desta task.
- `QWARN ... This plugin does not support propagateSizeHints()` aparece no
  `operations_test` offscreen por causa da `QMainWindow` do cenário de aceite;
  é ruído conhecido da plataforma, não falha de teste.
