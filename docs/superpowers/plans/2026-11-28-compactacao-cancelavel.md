# Compactação cancelável com publicação atômica Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Fazer `FileTab::compress()` gravar em temporário no mesmo diretório, permitir cancelamento e publicar o pacote só após sucesso com `renameat2(..., RENAME_NOREPLACE)`, preservando qualquer destino existente.

**Architecture:** Um único `runBsdtar()` continua dono do `QProcess`, do diálogo indeterminado e da limpeza; ganha parâmetros com valores padrão para modo, estado de cancelamento compartilhado e rotina de remoção do temporário. `compress()` valida formato/nome, cria o `QTemporaryFile` com a extensão do formato, passa os itens depois de `--` e publica com callback atômico. Temporário, cancelamento e publicação entram no mesmo commit: nenhum commit intermediário anuncia sucesso sem pacote publicado. A extração mantém o comportamento atual porque todos os parâmetros novos têm padrão.

**Tech Stack:** C++17, Qt6 Widgets/Test, `bsdtar` (libarchive), `renameat2()` da glibc (`<stdio.h>`, `_GNU_SOURCE`), CTest.

**Spec:** `docs/superpowers/specs/2026-11-28-compactacao-cancelavel-design.md`

## Global Constraints

- Branch `feat/compactacao-cancelavel`; base `main` em `11bd166`. Não commitar em `main`.
- Nenhuma dependência nova; `bsdtar` continua sendo o único executador e o formato vem da extensão do arquivo passado a `-a`.
- `runBsdtar()` precisa continuar atendendo a extração: todo parâmetro novo tem valor padrão e a extração não muda de comportamento.
- Aviso exato de colisão: `Já existe um arquivo com esse nome. Escolha outro nome.`
- Publicação: `renameat2(AT_FDCWD, temporario, AT_FDCWD, final, RENAME_NOREPLACE)` via libc, sem números de syscall e sem fallback que sobrescreva.
- `EEXIST` = colisão; `EINVAL`/`ENOSYS`/`EOPNOTSUPP` = sistema sem suporte, destino preservado; qualquer outro erro = falha de publicação.
- Limpeza: `QFile::remove()` para o arquivo temporário da compactação; `QDir::removeRecursively()` para a pasta da extração. Ordem obrigatória: `open()` → `fileName()` válido → `close()` → guarda `destroyed` instalada → **só então** `setAutoRemove(false)`.
- Fechamento da aba: marcar cancelado **antes** de interromper/aguardar; `finished` com `NormalExit`/`0` durante o fechamento não publica. Se a espera expirar com processo possivelmente ativo, preservar o temporário.
- Sufixo do temporário vem do formato selecionado; nome final com sufixo incompatível gera aviso e nenhum processo. Itens passados depois de `--`.
- Nenhum commit pode deixar a compactação anunciando `Criado:` sem ter publicado o arquivo final.
- Comandos de verificação: `cmake --build build-release -j4` com zero `warning:` e `QT_QPA_PLATFORM=offscreen timeout 180s ctest --test-dir build-release --output-on-failure` (6/6 alvos).

## Review Focus

- Nome final com sufixo de outro formato (`zip` + `pacote.tar.zst`): deve avisar e não iniciar processo — teste `compressRejectsIncompatibleSuffix` (Task 1).
- Item cujo nome começa com `-` (`-inicio.txt`): precisa chegar ao backend depois de `--`, não como opção — teste `compressPassesLeadingDashAfterDoubleDash` (Task 1).
- Arquivo criado no destino enquanto `bsdtar` roda: `RENAME_NOREPLACE` falha, bytes preexistentes intactos, nada publicado com outro nome — teste `compressCollisionDuringRunPreservesExistingFile` (Task 2).
- `finished(NormalExit, 0)` entregue durante o fechamento da aba: callback cancelado não publica nem apaga arquivo em uso — teste `closingTabDuringCompressionSuppressesPublish` (Task 3).
- `bsdtar` real com `.tar.zst`: pacote publicado como arquivo regular continua extraível depois da limpeza — linha de dados `tar.zst` de `compressRoundTripsZipAndTarZst` (Task 4).

---

### Task 1: Validar formato/nome e montar argumentos seguros

**Files:**
- Modify: `src/FileTab.cpp` (`compress()` em `:1598-1622`)
- Test: `tests/filetab_test.cpp` (helpers `acceptName` em `:84`, slots novos)

**Interfaces:**
- Consumes: `compress(const QStringList &paths)` privado, acionado pelo menu de contexto; diálogos `QInputDialog::getItem()` e `getText()` atuais.
- Produces: `QString suffixForFormat(const QString &fmt)` (estático, anônimo, em `FileTab.cpp`) retornando `'.' + fmt`; validação de sufixo antes de criar temporário; argumentos terminando em `--` seguidos dos nomes relativos.

- [ ] **Step 1: estender o fake `bsdtar` para registrar argumentos**

Em `installFakeBsdtar()` (`tests/filetab_test.cpp:221`), acrescentar no início do script, depois de `out=.`:
```sh
[ -n "$FM_FAKE_ARGS_LOG" ] && printf '%s\n' "$@" >> "$FM_FAKE_ARGS_LOG"
```
Manter `ok/fail/slow/later/shortslow/two` intactos.

- [ ] **Step 2: escrever o teste de sufixo incompatível**

`void FileTabTest::compressRejectsIncompatibleSuffix()`: criar `root` com `alpha.txt`, instalar fake `ok`, ajustar `PATH`, criar `FileTab tab(root)`, agendar `QTimer::singleShot(0, ...)` que escolhe `zip` no primeiro `QInputDialog` (`findChild<QComboBox*>()->setCurrentText`) e chama `acceptName("pacote.tar.zst")` no segundo. Conectar `statusMessage` a `QString status`. Acionar `Compactar…` no menu de contexto da linha `alpha.txt`. Verificar: nenhum `QProgressDialog` filho de `tab`, nenhum arquivo `pacote.tar.zst`, `status` contém `deve terminar em .zip`, `FM_FAKE_ARGS_LOG` vazio.

- [ ] **Step 3: rodar o teste e ver a falha**

Run: `cmake --build build-debug -j4 && (cd build-debug && QT_QPA_PLATFORM=offscreen timeout 180s ctest -R filetab_test --output-on-failure)`
Expected: FAIL — o código atual aceita o nome e inicia o processo.

- [ ] **Step 4: implementar validação e argumentos em `compress()`**

Depois do `getText()`, calcular `suffix = suffixForFormat(fmt)`. Se `!name.endsWith(suffix, Qt::CaseInsensitive)`, emitir `statusMessage(tr("O nome deve terminar em %1 para o formato selecionado.").arg(suffix))` e retornar. Ao montar `args`, trocar o laço por `args << QStringLiteral("--")` antes dos nomes relativos. Nenhuma outra mudança nesta task.

- [ ] **Step 5: escrever o teste do nome com hífen**

`void FileTabTest::compressPassesLeadingDashAfterDoubleDash()`: criar `-inicio.txt` em `root`, fake `ok`, `FM_FAKE_ARGS_LOG` apontando para arquivo dentro de `dir`, escolher formato `zip` e nome `-inicio.zip`. Verificar que `args` lidos no log contêm `--` e, logo depois, `-inicio.txt`. A publicação entra na Task 2, junto com o restante do fluxo de produção.

- [ ] **Step 6: rodar os dois testes e commitar**

Run: comando do Step 3.
Expected: PASS.
Commit: `git add src/FileTab.cpp tests/filetab_test.cpp && git commit -m "test: valida sufixo e argumentos da compactação"`.

### Task 2: Temporário, cancelamento e publicação atômica no mesmo commit

**Files:**
- Modify: `src/FileTab.h:120-125`, `src/FileTab.cpp:1537-1622`
- Test: `tests/filetab_test.cpp` (helper `tempArchives`, slots novos)

**Interfaces:**
- Consumes: validação e `--` da Task 1.
- Produces:
```cpp
enum class BsdtarOperation { Extract, Compress };
QProcess *runBsdtar(const QStringList &args, const QString &okMessage,
                    QProgressDialog *progress = nullptr,
                    const QString &scratch = QString(),
                    std::function<bool()> publish = {},
                    const std::shared_ptr<bool> &keepScratch = {},
                    BsdtarOperation operation = BsdtarOperation::Extract,
                    std::function<void()> removeScratch = {},
                    const std::shared_ptr<bool> &canceled = nullptr);
```
  - `removeScratch` vazia ⇒ `QDir(scratch).removeRecursively()` (extração); quando fornecida ⇒ `QFile::remove(temp)` (compactação), usada no `cleanup` e no guarda.
  - `canceled` nulo ⇒ `runBsdtar()` cria o estado; `operation` escolhe os textos (`Compactando…` / `Criado: %1` / `Compactação cancelada` para `Compress`; textos atuais para `Extract`).
  - `bool renameNoReplace(const QString &from, const QString &to, int *errorCode)` em namespace anônimo.
  - `tempArchives(const QString &dir)` no teste lista entradas que começam com `.fm-compress-`.

- [ ] **Step 1: acrescentar modo `race` ao fake**

Estender `installFakeBsdtar()`: `race)` grava `concorrente\n` em `$FM_FAKE_DEST`, faz `sleep 1` e sai 0. Manter os demais modos.

- [ ] **Step 2: escrever os cinco testes do fluxo de produção**

1. `compressSuccessPublishesTemporaryArchive()`: fake `later`, formato `zip`, nome `pacote.zip` — durante a execução `tempArchives(root).size() == 1`; após `Criado: pacote.zip`, `QFileInfo(pacote.zip).isFile() && !isSymLink()` e `tempArchives(root).isEmpty()`.
2. `compressFailureRemovesTemporaryArchive()`: fake `fail`, status `Falhou:`, sem pacote e sem temporário.
3. `compressCancelRemovesTemporaryArchive()`: fake `slow`, clicar em `Cancelar` no `QProgressDialog`, status `Compactação cancelada`, sem pacote e sem temporário.
4. `compressCollisionBeforeStartPreservesExistingFile()`: gravar `original\n` em `pacote.zip`, fake `ok` com log de argumentos — aviso exato, bytes idênticos, log vazio, nenhum `.fm-compress-*`, nenhum outro pacote.
5. `compressCollisionDuringRunPreservesExistingFile()`: começar sem `pacote.zip`, fake `race` com `FM_FAKE_DEST` no caminho final — o arquivo aparece com `concorrente\n` depois da checagem prévia; aviso exato, `readAll() == "concorrente\n"` byte a byte, nenhum pacote com outro nome, temporário removido.

- [ ] **Step 3: rodar os cinco testes e ver a falha**

Run: comando da Task 1, Step 3.
Expected: FAIL — não há temporário, diálogo nem publicação na compactação.

- [ ] **Step 4: criar temporário, diálogo e publicação**

Em `compress()`: checar `QFileInfo::exists(final) || isSymLink()` antes de qualquer processo e emitir o aviso exato se ocupado. Criar `QTemporaryFile` com template `.fm-compress-XXXXXX + suffix` em `QDir(m_path)`; se `!open()` ou `fileName().isEmpty()`, emitir `Não foi possível criar o arquivo temporário` e retornar. Capturar `temp`, chamar `tmp.close()` **antes** de iniciar o `bsdtar`. Criar `keepScratch`, `removeScratch = [temp]{ QFile::remove(temp); }`, diálogo idêntico ao da extração, `canceled`, `publish` com `renameNoReplace()` e os textos de erro do spec. Chamar `runBsdtar(args com `-f` no temporário, ..., BsdtarOperation::Compress, removeScratch, canceled)`, conectar o guarda `destroyed` com `removeScratch` e **só então** `tmp.setAutoRemove(false)`.

- [ ] **Step 5: estender `runBsdtar()` sem mudar a extração**

Adicionar os três parâmetros finais com padrão; usar `removeScratch ? removeScratch() : QDir(scratch).removeRecursively()` no `cleanup` e no guarda; preservar `if (*canceled)` antes de `publish()`. Implementar `renameNoReplace()` com `renameat2(...)` da libc, `errno` salvo imediatamente, `EEXIST`/`EINVAL`/`ENOSYS`/`EOPNOTSUPP`/demais erros conforme Global Constraints; nunca `QFile::rename()` como fallback.

- [ ] **Step 6: rodar suite, commitar**

Run: comando da Task 1, Step 3, incluindo todos os testes de extração como regressão.
Expected: PASS. Nenhum commit intermediário emitiu `Criado:` sem arquivo publicado.
Commit: `git add src/FileTab.h src/FileTab.cpp tests/filetab_test.cpp && git commit -m "feat: compacta em temporário e publica com renameat2"`.

### Task 3: Fechamento da aba com `finished` de sucesso determinístico

**Files:**
- Modify: `src/FileTab.h` (hooks de teste), `src/FileTab.cpp` (guardas `destroyed`), `tests/filetab_test.cpp`

**Interfaces:**
- Consumes: `canceled`, `removeScratch`, `publish` da Task 2.
- Produces: `using ProcessStopHook = std::function<void(QProcess *)>; void setProcessStopHookForTests(ProcessStopHook hook);` e `void stopProcess(QProcess *)` em `FileTab.cpp`, que chama o hook quando instalado e `QProcess::kill()` otherwise. `compress()` e `extract()` passam o mesmo `canceled` a `runBsdtar()` e ao guarda.

- [ ] **Step 1: acrescentar modo `cleanexit` ao fake**

Estender `installFakeBsdtar()`: `cleanexit)` espera `$FM_FAKE_GO` existir (`while [ ! -f "$FM_FAKE_GO" ]; do sleep 0.05; done`) e sai `0`. É o único modo que permite `NormalExit/0` disparado no momento escolhido pelo teste.

- [ ] **Step 2: escrever o teste de `finished` de sucesso durante o fechamento**

`closingTabDuringCompressionSuppressesPublish()`: fake `cleanexit`, formato `zip`/`pacote.zip`, esperar `tempArchives(root).size() == 1`. Instalar `setProcessStopHookForTests` que cria o arquivo `$FM_FAKE_GO` em vez de matar o processo, e `setWaitForProcessHookForTests` que faz `p->waitForFinished(1000); QCoreApplication::processEvents();` até entregar `finished` e devolve `p->state() == QProcess::NotRunning`. `delete tab`. Verificar: nenhum `pacote.zip`, nenhum pacote com outro nome e `tempArchives(root).isEmpty()`. **RED esperado:** sem marcar `canceled`, o `publish()` roda em `NormalExit/0` e cria `pacote.zip` — o teste falha. **GREEN:** não publica e limpa.

- [ ] **Step 3: escrever testes de parada confirmada e timeout**

`closingTabStopsCompressionBeforeCleanup()`: fake `shortslow`, `delete tab`, tempo < 2500 ms e temporário removido. `closingTabKeepsTemporaryArchiveWhenProcessDoesNotStop()`: espelhar `closingTabKeepsScratchWhenProcessDoesNotStop` (`:2570`) com fake `slow`, hook retornando `false`, verificar `msecs == 2000` com processo ativo, temporário preservado e nenhum pacote publicado.

- [ ] **Step 4: rodar os três testes e ver o RED do Step 2**

Run: comando da Task 1, Step 3.
Expected: `closingTabDuringCompressionSuppressesPublish` falha publicando `pacote.zip`; os outros dois podem passar.

- [ ] **Step 5: marcar cancelamento antes de interromper**

Em ambos os guardas `destroyed`, fazer `*canceled = true` como primeira instrução, antes de `stopProcess()` e `waitForFinished(2000)`. Manter `if (*canceled)` antes de `publish()` no handler `finished`. Usar `removeScratch` da compactação no guarda; timeout continua setando `keepScratch` e preservando o arquivo.

- [ ] **Step 6: rodar suite, commitar**

Run: comando da Task 1, Step 3, incluindo os dois testes de fechamento da extração como regressão.
Expected: PASS.
Commit: `git add src/FileTab.h src/FileTab.cpp tests/filetab_test.cpp && git commit -m "fix: cancela antes de parar processo no fechamento da aba"`.

### Task 4: Ida e volta com `bsdtar` real e verificação final

**Files:**
- Test: `tests/filetab_test.cpp` (`compressRoundTripsZipAndTarZst_data` e `compressRoundTripsZipAndTarZst`)
- Create: `docs/superpowers/validation/2026-11-28-compactacao-cancelavel.md`

**Interfaces:**
- Consumes: pacote publicado pela Task 2 e política de fechamento da Task 3.
- Produces: relatório com comandos, resultados e limitações; suíte completa verde.

- [ ] **Step 1: escrever teste de ida e volta com linhas de dados separadas**

`void FileTabTest::compressRoundTripsZipAndTarZst_data()`: `QTest::addColumn<QString>("format")` e `("name")`; `QTest::newRow("zip") << "zip" << "pacote.zip"` e `QTest::newRow("tar.zst") << "tar.zst" << "pacote.tar.zst"`. No slot, `QFETCH` ambos; usar `bsdtar` real (sem fake), criar `alpha.txt` (`conteúdo\n`) e `-inicio.txt` (`hífen\n`), compactar pelo menu com o formato/nome da linha. Verificar `isFile() && !isSymLink()`, `tempArchives(root).isEmpty()`, chamar `extract(package, true)` e comparar os dois arquivos extraídos byte a byte. Se o backend não suportar o formato dessa linha, `QFAIL` com motivo explícito — nunca `QSKIP` que silencie a lacuna e nunca impedir a execução da outra linha.

- [ ] **Step 2: rodar e verificar as duas linhas**

Run: comando da Task 1, Step 3.
Expected: PASS com `zip` e `tar.zst` executados separadamente no output.

- [ ] **Step 3: verificação final em Release**

Run: `cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON && cmake --build build-release -j4 > /tmp/fm7-release-build.log 2>&1; grep -c 'warning:' /tmp/fm7-release-build.log` e `QT_QPA_PLATFORM=offscreen timeout 180s ctest --test-dir build-release --output-on-failure`.
Expected: `0` avisos; 6/6 alvos; `git diff --check` limpo.

- [ ] **Step 4: escrever relatório e commitar**

No relatório: comandos, contagem de casos e resultados por critério de aceite da Issue #7 — colisão antes e durante a operação com comparação byte a byte, cancelamento, falha, `finished` de sucesso no fechamento, temporário preservado apenas quando o término não pôde ser confirmado, e ida e volta ZIP/TAR.ZST — além do que dependeria de validação manual no desktop.
Commit: `git add tests/filetab_test.cpp docs/superpowers/validation/2026-11-28-compactacao-cancelavel.md && git commit -m "test: valida compactação cancelável e ida e volta"`.
