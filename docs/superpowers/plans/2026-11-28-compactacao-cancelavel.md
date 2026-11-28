# Compactação cancelável com publicação atômica Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Fazer `FileTab::compress()` gravar em temporário no mesmo diretório, permitir cancelamento e publicar o pacote só após sucesso com `renameat2(..., RENAME_NOREPLACE)`, preservando qualquer destino existente.

**Architecture:** Um único `runBsdtar()` continua dono do `QProcess`, do diálogo indeterminado e da limpeza; ganha parâmetros com valores padrão para modo, estado de cancelamento compartilhado e rotina de remoção do temporário. `compress()` monta nome/formatos, cria o `QTemporaryFile` com a extensão do formato, passa os itens depois de `--` e fornece o callback de publicação atômica. A extração mantém o comportamento atual porque todos os parâmetros novos têm padrão.

**Tech Stack:** C++17, Qt6 Widgets/Test, `bsdtar` (libarchive), `renameat2()` da glibc (`<stdio.h>`, `_GNU_SOURCE`), CTest.

**Spec:** `docs/superpowers/specs/2026-11-28-compactacao-cancelavel-design.md`

## Global Constraints

- Branch `feat/compactacao-cancelavel`; base `main` em `11bd166`. Não commitar em `main`.
- Nenhuma dependência nova; `bsdtar` continua sendo o único executador e o formato vem da extensão do arquivo passado a `-a`.
- `runBsdtar()` precisa continuar atendendo a extração: todo parâmetro novo tem valor padrão e a extração não muda de comportamento.
- Aviso exato de colisão: `Já existe um arquivo com esse nome. Escolha outro nome.`
- Publicação: `renameat2(AT_FDCWD, temporario, AT_FDCWD, final, RENAME_NOREPLACE)` via libc, sem números de syscall e sem fallback que sobrescreva.
- `EEXIST` = colisão; `EINVAL`/`ENOSYS`/`EOPNOTSUPP` = sistema sem suporte, destino preservado; qualquer outro erro = falha de publicação.
- Limpeza: `QFile::remove()` para o arquivo temporário da compactação; `QDir::removeRecursively()` para a pasta da extração. `autoRemove` só é desativado depois de `fileName()` válido e com a guarda instalada.
- Fechamento da aba: marcar cancelado **antes** de `kill()`/`waitForFinished(2000)`; `finished` durante o fechamento não publica. Se a espera expirar com processo possivelmente ativo, preservar o temporário.
- Sufixo do temporário vem do formato selecionado; nome final com sufixo incompatível gera aviso e nenhum processo. Itens passados depois de `--`.
- Comandos de verificação: `cmake --build build-release -j4` com zero `warning:` e `QT_QPA_PLATFORM=offscreen timeout 180s ctest --test-dir build-release --output-on-failure` (6/6 alvos).

## Review Focus

- Nome final com sufixo de outro formato (`zip` + `pacote.tar.zst`): deve avisar e não iniciar processo — teste `compressRejectsIncompatibleSuffix` (Task 1).
- Item cujo nome começa com `-` (`-inicio.txt`): precisa chegar ao backend depois de `--`, não como opção — teste `compressPassesLeadingDashAfterDoubleDash` (Task 1).
- Arquivo criado no destino enquanto `bsdtar` roda: `RENAME_NOREPLACE` falha, bytes preexistentes intactos, nada publicado com outro nome — teste `compressCollisionDuringRunPreservesExistingFile` (Task 3).
- `finished` entregue durante o fechamento da aba: callback cancelado não publica nem apaga arquivo em uso — teste `closingTabDuringCompressionSuppressesPublish` (Task 4).
- `bsdtar` real com `.tar.zst`: pacote publicado como arquivo regular continua extraível depois da limpeza — teste `compressRoundTripsZipAndTarZst` (Task 5).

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

`void FileTabTest::compressRejectsIncompatibleSuffix()`: criar `root` com `alpha.txt`, instalar fake `ok`, ajustar `PATH`, criar `FileTab tab(root)`, agendar `QTimer::singleShot(0, ...)` que escolhe `zip` no primeiro `QInputDialog` (via `findChild<QComboBox*>()->setCurrentText`) e chama `acceptName("pacote.tar.zst")` no segundo. Conectar `statusMessage` a `QString status`. Acionar `Compactar…` no menu de contexto da linha `alpha.txt`. Verificar: nenhum `QProgressDialog` filho de `tab`, nenhum arquivo `pacote.tar.zst`, `status` contém `deve terminar em .zip`, `FM_FAKE_ARGS_LOG` vazio.

- [ ] **Step 3: rodar o teste e ver a falha**

Run: `cmake --build build-debug -j4 && (cd build-debug && QT_QPA_PLATFORM=offscreen timeout 180s ctest -R filetab_test --output-on-failure)`
Expected: FAIL — o código atual aceita o nome e inicia o processo.

- [ ] **Step 4: implementar validação e argumentos em `compress()`**

Depois do `getText()`, calcular `suffix = suffixForFormat(fmt)`. Se `!name.endsWith(suffix, Qt::CaseInsensitive)`, emitir `statusMessage(tr("O nome deve terminar em %1 para o formato selecionado.").arg(suffix))` e retornar. Ao montar `args`, trocar o laço por `args << QStringLiteral("--")` antes dos nomes relativos. Nenhuma outra mudança nesta task.

- [ ] **Step 5: escrever o teste do nome com hífen**

`void FileTabTest::compressPassesLeadingDashAfterDoubleDash()`: criar `-inicio.txt` em `root`, fake `ok`, `FM_FAKE_ARGS_LOG` apontando para arquivo dentro de `dir`, escolher formato `zip` e nome `-inicio.zip`. Verificar que `args` lidos no log contêm `--` e, logo depois, `-inicio.txt`. A publicação ainda não existe nesta task; a asserção de pacote entra na Task 3.

- [ ] **Step 6: rodar os dois testes e commitar**

Run: comando do Step 3.
Expected: PASS.
Commit: `git add src/FileTab.cpp tests/filetab_test.cpp && git commit -m "test: valida sufixo e argumentos da compactação"`.

### Task 2: Temporário, diálogo cancelável e limpeza do pacote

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
                    std::function<void()> removeScratch = {});
```
  - `removeScratch` vazia ⇒ `QDir(scratch).removeRecursively()` (extração); quando fornecida ⇒ usada no lugar (compactação, com `QFile::remove(temp)`).
  - `operation` escolhe os textos: `Compactando…` / `Criado: %1` / `Compactação cancelada` para `Compress`; os textos atuais para `Extract`.
  - `tempArchives(const QString &dir)` no teste lista entradas que começam com `.fm-compress-`.

- [ ] **Step 1: escrever teste de sucesso com temporário**

`void FileTabTest::compressSuccessUsesTemporaryArchive()`: fake `later` (dorme 1 s), formato `zip`, nome `pacote.zip`. Enquanto o processo roda, verificar `tempArchives(root).size() == 1`. Após o status `Criado: pacote.zip`, verificar `tempArchives(root).isEmpty()` e que `pacote.zip` **ainda não existe** — a publicação entra na Task 3.

- [ ] **Step 2: escrever testes de falha e cancelamento**

`compressFailureRemovesTemporaryArchive()`: fake `fail`, status começa com `Falhou:`, sem pacote, sem temporário. `compressCancelRemovesTemporaryArchive()`: fake `slow`, esperar `tempArchives(root).size() == 1`, clicar no botão `Cancelar` do `QProgressDialog` (padrão já usado em `:2246`), status `Compactação cancelada`, sem pacote, sem temporário.

- [ ] **Step 3: rodar os três testes e ver a falha**

Run: comando da Task 1, Step 3.
Expected: FAIL — não há temporário nem diálogo na compactação.

- [ ] **Step 4: criar o temporário e ligar a limpeza**

Em `compress()`, depois da validação: `QTemporaryFile tmp(QDir(m_path).filePath(".fm-compress-XXXXXX" + suffix))`; se `!tmp.open()` ou `tmp.fileName().isEmpty()`, emitir `Não foi possível criar o arquivo temporário` e retornar. Capturar `temp = tmp.fileName()`. Criar `keepScratch`, diálogo `QProgressDialog` idêntico ao da extração, `removeScratch = [temp]{ QFile::remove(temp); }`, chamar `runBsdtar(args com `-f` apontando para `temp`, ..., progress, temp, publish, keepScratch, BsdtarOperation::Compress, removeScratch)` e conectar o guarda `destroyed` que usa `removeScratch`. **Só depois** disso, com `temp` válido e a guarda instalada, chamar `tmp.setAutoRemove(false)`. Nesta task `publish` ainda pode ser vazio: o pacote final ainda não é produzido.

- [ ] **Step 5: estender `runBsdtar()` sem mudar a extração**

Adicionar os dois parâmetros finais com padrão; usar `removeScratch ? removeScratch() : QDir(scratch).removeRecursively()` no `cleanup` e no guard; escolher as mensagens por `operation`. Conferir que os testes de extração continuam verdes.

- [ ] **Step 6: rodar suite, commitar**

Run: comando da Task 1, Step 3.
Expected: PASS, incluindo os casos de extração.
Commit: `git add src/FileTab.h src/FileTab.cpp tests/filetab_test.cpp && git commit -m "feat: temporário e cancelamento na compactação"`.

### Task 3: Publicação atômica e colisões

**Files:**
- Modify: `src/FileTab.cpp` (`compress()`, helpers anônimos)
- Test: `tests/filetab_test.cpp` (modo `race` no fake, slots novos)

**Interfaces:**
- Consumes: `temp`, `removeScratch`, `keepScratch` e `publish` da Task 2.
- Produces: `bool renameNoReplace(const QString &from, const QString &to, int *errorCode)` em namespace anônimo; `publish` em `compress()` captura `temp`, `final` e `status`.

- [ ] **Step 1: acrescentar modo `race` ao fake**

Estender `installFakeBsdtar()`: `race)` grava `concorrente\n` em `$FM_FAKE_DEST`, faz `sleep 1` e sai 0. Manter os demais modos.

- [ ] **Step 2: escrever teste de colisão antes de iniciar**

`compressCollisionBeforeStartPreservesExistingFile()`: gravar `original\n` em `pacote.zip`, fake `ok` com `FM_FAKE_ARGS_LOG`, escolher `zip`/`pacote.zip`. Verificar aviso exato `Já existe um arquivo com esse nome. Escolha outro nome.`, `QFile(pacote.zip).readAll() == "original\n"`, log vazio, nenhum `.fm-compress-*` e nenhum outro pacote no inventário.

- [ ] **Step 3: escrever teste de colisão durante a execução**

`compressCollisionDuringRunPreservesExistingFile()`: começar sem `pacote.zip`, fake `race` com `FM_FAKE_DEST` apontando para `QDir(root).filePath("pacote.zip")`. O script cria o arquivo com `concorrente\n` enquanto o `bsdtar` roda, depois da checagem prévia. Verificar que o aviso exato aparece, que `readAll()` continua `concorrente\n` byte a byte, que não existe pacote com outro nome e que o temporário foi removido. A Task 3, Step 6 também reforça a asserção do teste da Task 2: `Criado: pacote.zip` agora vem com `QFileInfo(pacote.zip).isFile()`.

- [ ] **Step 4: rodar os dois testes e ver a falha**

Run: comando da Task 1, Step 3.
Expected: FAIL — hoje o destino é sobrescrito ou o aviso não aparece.

- [ ] **Step 5: implementar checagem prévia e publicação**

Em `compress()`, antes de criar o temporário: `QFileInfo final(root, name); if (final.exists() || final.isSymLink())` → aviso exato e retorno. Implementar `renameNoReplace()` com `renameat2(AT_FDCWD, from.toLocal8Bit().constData(), AT_FDCWD, to.toLocal8Bit().constData(), RENAME_NOREPLACE)`, guardado por `_GNU_SOURCE`/glibc; salvar `errno` imediatamente e devolver em `*errorCode`. No `publish`: sucesso → status `Criado: %1`; `EEXIST` → aviso exato; `EINVAL`/`ENOSYS`/`EOPNOTSUPP` → `Sistema de arquivos não suporta publicação atômica; destino preservado.`; demais → `Não foi possível publicar o pacote: %1` com `strerror`. Nunca chamar `QFile::rename()` como fallback. Reativar a asserção de pacote publicado no teste da Task 2.

- [ ] **Step 6: rodar suite, commitar**

Run: comando da Task 1, Step 3.
Expected: PASS.
Commit: `git add src/FileTab.cpp tests/filetab_test.cpp && git commit -m "feat: publica pacote com renameat2 sem sobrescrita"`.

### Task 4: Fechamento da aba e estado de cancelamento compartilhado

**Files:**
- Modify: `src/FileTab.h:120-125`, `src/FileTab.cpp:1537-1596` e guardas em `compress()`/`extract()`
- Test: `tests/filetab_test.cpp` (slots novos)

**Interfaces:**
- Consumes: `keepScratch`, `removeScratch`, `publish` da Task 3.
- Produces: parâmetro adicional `const std::shared_ptr<bool> &canceled = nullptr` em `runBsdtar()` (antes de `operation`); quando nulo, a função cria o estado; `compress()` e `extract()` passam o mesmo ponteiro ao guarda `destroyed`.

- [ ] **Step 1: escrever teste de `finished` durante o fechamento**

`closingTabDuringCompressionSuppressesPublish()`: fake `shortslow`, formato `zip`/`pacote.zip`, esperar `tempArchives(root).size() == 1`. Instalar `setWaitForProcessHookForTests([](QProcess *p, int) { p->waitForFinished(1000); QCoreApplication::processEvents(); return p->state() == QProcess::NotRunning; })` para entregar `finished` dentro do fechamento. `delete tab` e verificar: nenhum `pacote.zip`, nenhum outro pacote, temporário removido e tempo < 2500 ms.

- [ ] **Step 2: escrever teste de timeout na compactação**

`closingTabKeepsTemporaryArchiveWhenProcessDoesNotStop()`: espelhar `closingTabKeepsScratchWhenProcessDoesNotStop` (`:2570`) com fake `slow`, hook retornando `false`, formato `zip`/`pacote.zip`. Verificar que o hook viu `msecs == 2000` com processo ativo, que o temporário permanece e que nenhum pacote foi publicado.

- [ ] **Step 3: rodar os dois testes e ver a falha**

Run: comando da Task 1, Step 3.
Expected: FAIL — o guarda não conhece o estado `canceled`, e a limpeza da compactação ainda usa a rotina de diretório.

- [ ] **Step 4: compartilhar o estado antes de interromper**

Em `runBsdtar()`, usar o `canceled` recebido (ou criar um se nulo). Em `compress()` e `extract()`: criar `canceled = std::make_shared<bool>(false)`, passá-lo a `runBsdtar()` e, no lambda de `destroyed`, fazer `*canceled = true` como primeira instrução, **antes** de `kill()` e `waitForFinished(2000)`. No handler `finished`, manter o `if (*canceled)` antes de qualquer `publish()`. Usar `removeScratch` também no guarda da compactação.

- [ ] **Step 5: rodar suite, commitar**

Run: comando da Task 1, Step 3 — incluir os dois testes de fechamento da extração como regressão.
Expected: PASS.
Commit: `git add src/FileTab.h src/FileTab.cpp tests/filetab_test.cpp && git commit -m "fix: cancela antes de parar processo no fechamento da aba"`.

### Task 5: Ida e volta com `bsdtar` real e verificação final

**Files:**
- Test: `tests/filetab_test.cpp`
- Create: `docs/superpowers/validation/2026-11-28-compactacao-cancelavel.md`

**Interfaces:**
- Consumes: pacote publicado pela Task 3.
- Produces: relatório com comandos, resultados e limitações; suíte completa verde.

- [ ] **Step 1: escrever teste de ida e volta**

`compressRoundTripsZipAndTarZst()`: para cada par (`zip`, `pacote.zip`) e (`tar.zst`, `pacote.tar.zst`), usar `bsdtar` real (sem fake no `PATH`), criar `alpha.txt` com conteúdo conhecido e `-inicio.txt`, compactar pelo menu, verificar `isFile() && !isSymLink()` e temp vazio, então chamar `tab.extract(package, true)` e conferir os dois arquivos extraídos byte a byte. Se `bsdtar` não suportar um dos formatos, `QSKIP` com motivo explícito e registrar no relatório — não marcar como aprovado.

- [ ] **Step 2: rodar e verificar**

Run: comando da Task 1, Step 3.
Expected: PASS (com `QSKIP` justificado apenas se o backend realmente não suportar o formato).

- [ ] **Step 3: verificação final em Release**

Run: `cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON && cmake --build build-release -j4 > /tmp/fm20-release-build.log 2>&1; grep -c 'warning:' /tmp/fm20-release-build.log` e `QT_QPA_PLATFORM=offscreen timeout 180s ctest --test-dir build-release --output-on-failure`.
Expected: `0` avisos; 6/6 alvos; `git diff --check` limpo.

- [ ] **Step 4: escrever relatório e commitar**

No relatório: comandos, contagem de casos, resultados por critério de aceite da Issue #7 (colisão antes/durante com comparação byte a byte, cancelamento, falha, fechamento, ida e volta ZIP/TAR.ZST), e o que dependeria de validação manual no desktop.
Commit: `git add tests/filetab_test.cpp docs/superpowers/validation/2026-11-28-compactacao-cancelavel.md && git commit -m "test: valida compactação cancelável e ida e volta"`.
