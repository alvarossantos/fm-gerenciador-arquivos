# Cópia e movimentação em segundo plano (Issue #8) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** copiar e mover em threads de lote, com publicação atômica por item, conflito resolvido no painel e operações sobrevivendo à troca ou ao fechamento da aba.

**Architecture:** `FileOperations` contém o worker e as primitivas de cópia/publicação; `OperationsManager`, dono do painel e das threads, vive na `MainWindow`; `FileTab` apenas captura a intenção e emite um pedido. Estado de conflito/cancelamento é compartilhado por `QMutex`/`QWaitCondition`, nunca por slot enfileirado no worker.

**Tech Stack:** Qt 6.12.1 (Widgets/Test), C++17, glibc 2.44, `renameat2(..., RENAME_NOREPLACE)`, POSIX `lstat/readlink/symlink/stat`.

**Spec:** `docs/superpowers/specs/2026-11-28-operacoes-em-segundo-plano-design.md` (base `e10d98d`).

## Global Constraints

- Branch `feat/operacoes-em-segundo-plano`; base `main` em `e10d98d`; Issue #8; sem push direto em `main`.
- Nenhuma dependência nova; nenhuma alteração em extração, compactação, lixeira ou `bsdtar`.
- Publicação sempre com `renameat2(AT_FDCWD, ..., RENAME_NOREPLACE)`; `EEXIST` = colisão, `EINVAL`/`ENOSYS`/`EOPNOTSUPP` = sem suporte; sem fallback permissivo.
- Temporário no filesystem de destino; origem removida só depois da publicação e da verificação de integridade.
- Hooks de teste globais, no padrão de `FileTab.h`, sempre limpos com `QScopeGuard`; nenhum `QSKIP` na suíte padrão.
- Painel sem ações de navegação; o worker não recebe chamadas enfileiradas do painel nem `BlockingQueuedConnection`.
- Mensagens exatas: `Já existe um arquivo com esse nome. Escolha outro nome.` (quando aplicável ao item), `Cópia concluída, mas a origem não pôde ser removida por completo`, `Origem já em outro lote de movimentação`.
- Todo teste usa pasta descartável e compara bytes/inventário; `EXDEV` da suíte padrão é injetado, não depende de segundo filesystem.
- Digest de integridade: `QCryptographicHash::Sha256` dos bytes de cada arquivo regular.
- Builds `build-debug/` e `build-release/` já existem. Se algum faltar: `cmake -S . -B <dir> -DCMAKE_BUILD_TYPE=<Debug|Release> -DBUILD_TESTING=ON`. Todo `cmake --build` abaixo assume essa configuração.
- `FileOperations.h` registra `Q_DECLARE_METATYPE` para `FileOps::Request`, `FileOps::Result` e `FileOps::Status`; sinais com esses tipos são enfileirados.

## Review Focus

- Destino ocupado por link quebrado entre a escolha do nome e a publicação: não pode ser sobrescrito — teste `keepBothRaceWithBrokenSymlinkDestination` na Task 3.
- Origem modificada mantendo tamanho e `mtime`: o digest precisa detectar e impedir a remoção — teste `sourceRewrittenWithSameSizeAndMtime` na Task 2.
- `QClipboard::changed` disparado pela própria reescrita do gerente: não pode invalidar o lote seguinte — teste `ownClipboardRewriteDoesNotConsumeNextBatch` na Task 5.
- Aba originadora fechada com conflito pendente e cancelamento pelo painel: origem e destino em conflito intactos — teste `closeOriginTabThenCancelPendingConflict` na Task 5.
- `EXDEV` com origem alterada antes da remoção: não remover e não reportar falha de remoção — teste `exdevWithChangedSourceKeepsBoth` na Task 2.

---

### Task 1: Worker de cópia, publicação atômica e cancelamento por blocos

**Files:**
- Create: `src/FileOperations.h`, `src/FileOperations.cpp`
- Create: `tests/operations_test.cpp`
- Modify: `CMakeLists.txt` (novo alvo `operations_test` com `tests/operations_test.cpp` e `src/FileOperations.cpp`)

**Interfaces:**
- Consumes: nada além de Qt e do padrão de hooks de `src/FileTab.h`.
- Produces: `FileOps::Kind`, `FileOps::Status`, `FileOps::Request { Kind kind; QString destinationDir; QStringList sources; }`, `FileOps::Result { QString source; QString destination; Status status; QString detail; qint64 bytes = 0; }`, `ConflictChoice { None, Skip, KeepBoth }`, `BatchState { QMutex mutex; QWaitCondition condition; bool cancelRequested; ConflictChoice decision; bool decisionReady; bool applyToRest; int requestSerial; }`.
- Produces: `BatchWorker(const quint64 id, const FileOps::Request &, const std::shared_ptr<BatchState> &, QObject *parent)`, slot `run()`, sinais `started(quint64)`, `progress(quint64, int, qint64, qint64)`, `conflict(quint64, QString, QString)`, `itemDone(quint64, FileOps::Result)`, `finished(quint64, QVector<FileOps::Result>)`.
- Produces: funções livres `void requestCancel(const std::shared_ptr<BatchState> &)`, `void answerConflict(const std::shared_ptr<BatchState> &, ConflictChoice, bool applyToRest)`.
- Produces hooks: `setAfterChunkHookForTests(std::function<void()>)`, `setPublishHookForTests(std::function<bool(const QString &, const QString &, int *)>)`, `setVerifySourceHookForTests(std::function<bool(const QString &)>)`, `setRemoveSourceHookForTests(std::function<bool(const QString &)>)`, `setConflictPendingHookForTests(std::function<void()>)`. `int *` no publish hook recebe `errno` injetado (`EXDEV`/`EEXIST`); o hook retorna `false` quando quer simular falha.

- [ ] **Step 1: escrever os testes RED em `tests/operations_test.cpp`**

```cpp
void copyPublishesOnlyAfterFullChunkedCopy();   // 3 MiB, hook conta chunks; final só existe após publish
void cancelBetweenChunksRemovesTempAndKeepsSource(); // hook pede cancel no 1º chunk; sem final, origem íntegra
void exdevInjectedPublishesBeforeRemovingSource();   // publish hook: 1ª chamada EXDEV, 2ª sucesso; log de ordem
void progressReportsKnownBytesForFiles();            // total conhecido somado dos tamanhos
```

Asserções: `QCOMPARE(result.status, FileOps::Status::Done)`; `QCOMPARE(fileContents(final), payload)`; nenhum `.fm-op-*` restante; no teste de EXDEV, a ordem registrada é exatamente `publish(temp,final)` antes de `remove(source)`; em `progressReportsKnownBytesForFiles`, o último `progress` traz `total == payload.size()` e `done == payload.size()`.

- [ ] **Step 2: rodar os testes e confirmar RED**

Run: `cmake --build build-debug -j4 && QT_QPA_PLATFORM=offscreen ./build-debug/operations_test`
Expected: falha de compilação (tipos e worker ainda não existem).

- [ ] **Step 3: implementar tipos, hooks e worker básico**

Copiar em blocos de 1 MiB com `QFile::read/write`, `QFile::setPermissions` no temporário, verificação de cancelamento entre blocos e antes da publicação. `renameNoReplace()` privado usa o hook quando presente; `EXDEV` no rename direto de move aciona o caminho copiar → publicar → remover. `removePath()` usa o hook de remoção quando presente.

- [ ] **Step 4: rodar os testes e confirmar GREEN**

Run: o comando do Step 2.
Expected: `Totals: ... 0 failed`.

- [ ] **Step 5: commit**

```bash
git add src/FileOperations.h src/FileOperations.cpp tests/operations_test.cpp CMakeLists.txt
git commit -m "feat: worker de cópia com publicação atômica e cancelamento"
```

### Task 2: Pastas, links, entradas especiais e integridade da origem

**Files:**
- Modify: `src/FileOperations.cpp`, `tests/operations_test.cpp`

**Interfaces:**
- Consumes: `BatchWorker`, hooks e tipos da Task 1.
- Produces: `FileOps::Status::PublishedSourceChanged` com `detail` contendo o motivo; nomes de arquivos temporários `.fm-op-*`.

- [ ] **Step 1: escrever os testes RED**

```cpp
void folderAppearsOnlyAfterWholeTreeAndReadOnlySource();
void symlinksKeepRawTextIncludingRelativeAndBroken();
void fifoAndSocketAreRejectedPerItemWithoutBlocking();
void sourceRewrittenWithSameSizeAndMtimeKeepsBoth();
void folderGainsFileDuringCopyKeepsBoth();
void exdevWithChangedSourceKeepsBoth();
void removalFailureAfterPublishReportsExactMessage();
void samePathMoveIsNoOpAndFolderIntoItselfIsRejected();
```

Asserções: pasta final inexistente até o hook liberar a publicação; `readlink()` dos links copiados idêntico ao original; `Status::Failed` para FIFO/socket com `detail` dizendo o tipo; `Status::PublishedSourceChanged` nos três casos de mudança, com origem e destino publicado intactos; falha de remoção com `detail == "Cópia concluída, mas a origem não pôde ser removida por completo"`; permissão final da pasta somente leitura aplicada depois dos filhos (`stat()` no final); mover para o mesmo caminho devolve `Status::NoOp` sem tocar nos bytes, e pasta para dentro de si devolve `Status::Failed` sem temporário.

- [ ] **Step 2: rodar os testes e confirmar RED**

Run: `QT_QPA_PLATFORM=offscreen ./build-debug/operations_test`
Expected: falhas nos novos slots.

- [ ] **Step 3: implementar cópia recursiva, verificação e entradas especiais**

Usar `lstat()` antes de abrir qualquer entrada; `S_ISFIFO/S_ISSOCK/S_ISCHR/S_ISBLK` → `Status::Failed`. Snapshot por item: `(dev, ino)`, tipo, tamanho, `mtime`, digest dos bytes copiados e, para pastas, conjunto de caminhos relativos com metadados e texto dos links. Reverificar na origem depois da publicação. Aplicar permissões de diretório em pós-ordem. `mtime` por melhor esforço com aviso em `detail`.

- [ ] **Step 4: rodar os testes e confirmar GREEN**

Run: o comando do Step 2.
Expected: 0 falhas, nenhum teste travado.

- [ ] **Step 5: commit**

```bash
git add src/FileOperations.cpp tests/operations_test.cpp
git commit -m "feat: pastas, links e verificação da origem antes da remoção"
```

### Task 3: Conflito pausado por estado compartilhado

**Files:**
- Modify: `src/FileOperations.cpp`, `tests/operations_test.cpp`

**Interfaces:**
- Consumes: `answerConflict()`, `requestCancel()`, hook `setConflictPendingHookForTests` da Task 1.
- Produces: `Status::Skipped` com origem/destino intactos; `keepBoth` com nome efetivo em `Result.destination`.

- [ ] **Step 1: escrever os testes RED**

```cpp
void conflictWaitsThenSkipContinuesBatch();
void cancelWhileWaitingForConflictWakesWorker();
void keepBothRaceRetriesAndReportsEffectiveName();
void keepBothRaceWithBrokenSymlinkDestination();
void destinationCreatedDuringCopyTriggersConflict();
void keepBothSameFilesystemRenamesDirectlyWithoutTemp();
void applyToRestIsScopedToOneBatch();
```

Asserções: com conflito pendente, hook sinaliza e o worker não publica até `answerConflict`; `Skip` não cria temporário; cancelamento durante a espera gera `Status::Canceled` sem publicação; `EEXIST` injetado no primeiro nome livre leva ao segundo nome e `Result.destination` traz o nome final; destino ocupado — inclusive link quebrado — permanece byte a byte; destino criado durante a cópia gera `conflict` com origem e destino preexistentes intactos; `keepBoth` na mesma unidade renomeia direto, sem `.fm-op-*`; `applyToRest` não afeta lote seguinte.

- [ ] **Step 2: rodar os testes e confirmar RED**

Run: `QT_QPA_PLATFORM=offscreen ./build-debug/operations_test`
Expected: falhas nos novos slots.

- [ ] **Step 3: implementar espera e decisão**

Loop `while (!cancelRequested && !decisionReady) condition.wait(&mutex)`; cancelamento tem precedência ao acordar. `Skip` padrão quando não há decisão; `KeepBoth` gera nome livre, publica com `RENAME_NOREPLACE` e repete em `EEXIST` até 100 tentativas. Na mesma unidade, move com `KeepBoth` renomeia direto para o nome livre. `applyToRest` fica em `BatchState` e é usado sem nova pergunta.

- [ ] **Step 4: rodar os testes e confirmar GREEN**

Run: o comando do Step 2.
Expected: 0 falhas.

- [ ] **Step 5: commit**

```bash
git add src/FileOperations.cpp tests/operations_test.cpp
git commit -m "feat: conflito pausado com decisão e cancelamento por estado compartilhado"
```

### Task 4: Gerente e painel de operações

**Files:**
- Create: `src/OperationsManager.h`, `src/OperationsManager.cpp`, `src/OperationsPanel.h`, `src/OperationsPanel.cpp`
- Modify: `CMakeLists.txt` (acrescentar `src/OperationsManager.cpp` e `src/OperationsPanel.cpp` ao alvo `operations_test`), `tests/operations_test.cpp`

**Interfaces:**
- Consumes: `BatchWorker`, `BatchState`, `FileOps::Request/Result` da Task 1.
- Produces: `OperationsManager(QObject *)`, `quint64 start(const FileOps::Request &)`, `void cancel(quint64)`, `void answerConflict(quint64, ConflictChoice, bool)`, `bool hasActiveBatches() const`, `int clipboardGeneration() const`, `QWidget *panelWidget() const` (o próprio `OperationsPanel`, que já é um `QDockWidget`), `void requestShutdown()`, `void setShutdownGraceMsForTests(int)`, sinais `batchFinished(quint64, QVector<FileOps::Result>)`, `shutdownStatus(QString)`, `shutdownFinished()`.
- Produces: `class OperationsPanel : public QDockWidget`, construtor `explicit OperationsPanel(QWidget *parent = nullptr)`, com `addBatch`, `setProgress`, `askConflict`, `addResult`, `finishBatch` e sinais `cancelRequested(quint64)`, `conflictAnswered(quint64, ConflictChoice, bool)`. ObjectNames: `operationsPanel`, `cancelBatch-<id>`, `conflictSkip-<id>`, `conflictKeepBoth-<id>`, `conflictApplyToRest-<id>`.
- Produces: escrita própria da área de transferência marcada com formato `application/x-fm-clipboard-write` contendo o id do lote; `QClipboard::changed` ignora o incremento de geração quando esse formato corresponde a uma escrita do gerente. Teste emite `changed` com `QMetaObject::invokeMethod(QApplication::clipboard(), "changed", Q_ARG(QClipboard::Mode, QClipboard::Clipboard))` — nenhum sleep.

- [ ] **Step 1: escrever os testes RED**

```cpp
void twoBatchesOneWaitingConflictOtherCompletes();
void panelAnswerSkipAndPanelCancelWakeWorker();
void clipboardClaimsSkipSecondMoveBatch();
```

Asserções: com o hook de conflito pendente do lote 1, o lote 2 termina `Done` antes de qualquer resposta; clicar em `conflictSkip-1` pelo `findChild<QAbstractButton*>` encerra o lote 1 sem publicar; cancelar o lote 2 pelo botão do painel acorda o worker; geração incrementa com `QClipboard::changed` e dois lotes de move com a mesma origem fazem o segundo devolver `Status::Skipped` com `detail == "Origem já em outro lote de movimentação"`.

- [ ] **Step 2: rodar os testes e confirmar RED**

Run: `cmake --build build-debug -j4 && QT_QPA_PLATFORM=offscreen ./build-debug/operations_test`
Expected: falha de compilação (gerente/painel ausentes).

- [ ] **Step 3: implementar gerente, painel e geração de clipboard**

Uma `QThread` por lote, `QPointer<BatchWorker>` no gerente, limpeza ao `finished`. `QClipboard::changed` incrementa `clipboardGeneration`. Conjunto de origens reivindicadas por lotes de move ativo. Painel é um `QDockWidget` com uma linha por lote; a resposta grava em `BatchState` e acorda a condição. Nenhuma chamada enfileirada do painel para o worker.

- [ ] **Step 4: rodar os testes e confirmar GREEN**

Run: o comando do Step 2.
Expected: 0 falhas.

- [ ] **Step 5: commit**

```bash
git add src/OperationsManager.h src/OperationsManager.cpp src/OperationsPanel.h src/OperationsPanel.cpp CMakeLists.txt tests/operations_test.cpp
git commit -m "feat: gerente e painel de operações em segundo plano"
```

### Task 5: Integração com `FileTab` e `MainWindow`, incluindo shutdown

**Files:**
- Modify: `src/FileTab.h`, `src/FileTab.cpp`, `src/MainWindow.h`, `src/MainWindow.cpp`, `CMakeLists.txt`, `tests/mainwindow_test.cpp`, `tests/operations_test.cpp`
- CMake: `fm` e `mainwindow_test` passam a incluir `src/FileOperations.cpp`, `src/OperationsManager.cpp` e `src/OperationsPanel.cpp`; `filetab_test` só precisa do novo header (sinal com `const FileOps::Request &`).

**Interfaces:**
- Consumes: `OperationsManager`, `FileOps::Request`.
- Produces: `FileTab::setOperationsEnabled(bool)` (padrão `false`) e sinal `operationRequested(const FileOps::Request &)`; com o sinal desativado, `paste()` mantém o código síncrono atual. `MainWindow::m_operations` e ação `m_operationsAct` no menu `Visualização`.

- [ ] **Step 1: escrever os testes RED**

```cpp
void pasteWithManagerKeepsResultsAfterTabSwitch();
void closeOriginTabThenCancelPendingConflict();
void closeWindowCancelsAndWaitsAsynchronously();
void ownClipboardRewriteDoesNotConsumeNextBatch();
```

Asserções: com dois tabs, recortar em um e colar gera linha no painel; trocar de aba mantém `itemDone` visível; fechar a aba de origem durante conflito mantém o gerente ativo e o cancelamento pelo painel preserva origem/destino; `closeEvent` com chunk bloqueado não destrói janela nem gerente, emite `shutdownStatus` contendo “encerrando” após a graça (2 s no app, reduzida por `setShutdownGraceMsForTests`) e só fecha depois de `shutdownFinished`; reescrita própria da área de transferência observada por `changed` não impede o próximo lote.

- [ ] **Step 2: rodar os testes e confirmar RED**

Run: `cmake --build build-debug -j4 && QT_QPA_PLATFORM=offscreen ./build-debug/operations_test && QT_QPA_PLATFORM=offscreen ./build-debug/mainwindow_test`
Expected: falhas nos novos slots.

- [ ] **Step 3: implementar integração e encerramento assíncrono**

`paste()` captura urls/marcadores e emite `operationRequested` quando habilitado; `MainWindow::addTab()` chama `setOperationsEnabled(true)`, conecta o sinal ao gerente e adiciona `m_operationsAct` ao menu `Visualização` para mostrar o painel. `closeEvent` chama `requestShutdown()`, adia o fechamento com flag `m_closePending`, mostra status após a graça e reenvia `close()` quando `shutdownFinished` chegar. Gerente e worker permanecem vivos até as threads terminarem.

- [ ] **Step 4: rodar os testes e confirmar GREEN**

Run: o comando do Step 2.
Expected: 0 falhas.

- [ ] **Step 5: commit**

```bash
git add src/FileTab.h src/FileTab.cpp src/MainWindow.h src/MainWindow.cpp CMakeLists.txt tests/mainwindow_test.cpp tests/operations_test.cpp
git commit -m "feat: integra operações ao gerenciador e ao fechamento da janela"
```

### Task 6: Aceite, lote misto e validação final

**Files:**
- Modify: `tests/operations_test.cpp`, `docs/superpowers/validation/2026-11-28-operacoes-em-segundo-plano.md` (criar)

**Interfaces:**
- Consumes: tudo das Tasks 1–5.

- [ ] **Step 1: escrever os testes RED**

```cpp
void mixedBatchDoneSkippedCanceledWithPerItemSummary();
void realCrossFilesystemRoundTripWhenOptedIn();
```

Asserções: lote com um item concluído, um conflito pulado e um cancelado no meio da cópia; resumo por item com os três estados após trocar de aba. O teste real de `EXDEV` só roda com `FM_CROSS_FS_TEST=1`, origem em `QTemporaryDir` e destino em `/dev/shm` após `QStorageInfo` confirmar dispositivos diferentes; sem a variável, imprime `qInfo() << "verificação real de EXDEV pendente"` e encerra verde — nunca `QSKIP`, nunca escrita de arquivo pelo teste.

- [ ] **Step 2: rodar os testes e confirmar RED**

Run: `QT_QPA_PLATFORM=offscreen ./build-debug/operations_test`
Expected: falha no novo slot.

- [ ] **Step 3: implementar o cenário de aceite e o relatório**

Reutilizar hooks das Tasks 1–3; documentar no relatório o que foi automatizado com `EXDEV` injetado e o resultado da verificação opcional (`FM_CROSS_FS_TEST=1`), registrando pendência se `/dev/shm` estiver ausente ou no mesmo volume. Rodar `FM_CROSS_FS_TEST=1 QT_QPA_PLATFORM=offscreen ./build-debug/operations_test realCrossFilesystemRoundTripWhenOptedIn` neste ambiente e anotar o desfecho.

- [ ] **Step 4: rodar o gate final**

Run:
```bash
cmake --build build-release -j4 > /tmp/fm8-release-build.log 2>&1; grep -c 'warning:' /tmp/fm8-release-build.log
QT_QPA_PLATFORM=offscreen ctest --test-dir build-release --output-on-failure
git diff --check
```
Expected: `0` avisos, todos os alvos verdes, `git diff --check` vazio.

- [ ] **Step 5: commit**

```bash
git add tests/operations_test.cpp docs/superpowers/validation/2026-11-28-operacoes-em-segundo-plano.md
git commit -m "docs: valida operações em segundo plano e registra aceite"
```
