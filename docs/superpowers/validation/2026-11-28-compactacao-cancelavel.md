# Validação — compactação cancelável com publicação atômica (Issue #7)

Branch: `feat/compactacao-cancelavel` (base `main` em `11bd166`). Especificação:
`docs/superpowers/specs/2026-11-28-compactacao-cancelavel-design.md`. Plano:
`docs/superpowers/plans/2026-11-28-compactacao-cancelavel.md`.

Ambiente: Qt 6.12.1, glibc 2.44, Linux; `/usr/bin/bsdtar` → `bsdtar 3.8.11 -
libarchive 3.8.11 ... libzstd/1.6.0`. O backend real criou e leu `.zip` e
`.tar.zst` antes de o teste de ida e volta ser escrito. Nenhum fake foi
instalado nesse teste e o `PATH` não foi alterado; os demais testes que usam
fake restauram o `PATH` com `QScopeGuard`.

## Comandos executados

| Comando | Resultado observado |
|---|---|
| `cmake --build build-debug -j4` | `Built target filetab_test`, exit 0 |
| `cd build-debug && QT_QPA_PLATFORM=offscreen timeout 180s ./filetab_test compressRoundTripsZipAndTarZst -v2` | `PASS ... (zip)` e `PASS ... (tar.zst)`; `Totals: 4 passed, 0 failed, 0 skipped` (350 ms) |
| `cd build-debug && QT_QPA_PLATFORM=offscreen timeout 180s ./filetab_test compressCollisionDuringRunPreservesExistingFile -v2` | `Totals: 3 passed, 0 failed, 0 skipped` (1134 ms) |
| `cmake --build build-debug -j4 && (cd build-debug && QT_QPA_PLATFORM=offscreen timeout 180s ctest -R filetab_test --output-on-failure)` | `1/1 Test #3: filetab_test ... Passed` (6,11 s) |
| `cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON && cmake --build build-release -j4 > /tmp/fm7-release-build.log 2>&1; grep -c 'warning:' /tmp/fm7-release-build.log` | build exit 0; **`0` avisos** |
| `QT_QPA_PLATFORM=offscreen timeout 180s ctest --test-dir build-release --output-on-failure` | **6/6 alvos**, `100% tests passed`, 9,23 s |
| `cd build-release && QT_QPA_PLATFORM=offscreen timeout 180s ./filetab_test` | `Totals: 80 passed, 0 failed, 0 skipped` (5928 ms), após o feedback do PR #22 |
| `git diff --check` | exit 0, saída vazia |

Feedback do PR #22 (RED → GREEN; detalhes no relatório interno
`pr22-feedback-report.md` do ledger da Issue #7, fora do repositório):

| Teste | RED | GREEN |
|---|---|---|
| `closingTabAfterCompletedCompressionDoesNotDeleteReusedTemporaryPath` | arquivo recriado no caminho do temporário era apagado ao fechar a aba | sobrevive com `sobrevivente\n` |
| `closingTabAfterCompletedExtractionDoesNotDeleteReusedScratchPath` | diretório recriado no caminho do scratch era apagado | sobrevive com o sentinel |
| `compressPublishFailureReportsChmodError` | status era `Criado: pacote.zip` apesar de `chmod` falhar | `Não foi possível publicar o pacote: Permissão negada`, sem pacote e sem temporário |

Contagem adicional: 10 execuções de `FileTabTest::compress*` passaram (8 slots
simples + 2 linhas de dados de `compressRoundTripsZipAndTarZst`) e 7 execuções
de `FileTabTest::closingTab*`. Nenhum teste foi pulado (`QSKIP`); se o
`bsdtar` real não oferecesse um formato, o teste chamaria `QFAIL` com o status
recebido, sem impedir a linha seguinte.

## Resultados por critério de aceite

| Critério | Teste automatizado | Evidência |
|---|---|---|
| Colisão **antes** de iniciar | `compressCollisionBeforeStartPreservesExistingFile` | Aviso exato `Já existe um arquivo com esse nome. Escolha outro nome.`; `pacote.zip` permanece byte a byte igual a `original\n`; log de argumentos vazio (nenhum processo iniciado); nenhum `.fm-compress-*` e nenhum outro pacote |
| Colisão **durante** a operação | `compressCollisionDuringRunPreservesExistingFile` | Fake `race` cria `pacote.zip` depois da checagem prévia; aviso exato; bytes idênticos a `concorrente\n`; inventário `*.zip` igual a somente `pacote.zip` (asserção explícita de que nada foi publicado com outro nome); temporário removido |
| Cancelamento | `compressCancelRemovesTemporaryArchive` | Botão `Cancelar` no diálogo não modal; status `Compactação cancelada`; sem pacote e sem temporário |
| Falha do backend | `compressFailureRemovesTemporaryArchive` | Fake `fail`; status iniciado por `Falhou:`; sem pacote e sem temporário |
| `finished(NormalExit, 0)` no fechamento | `closingTabDuringCompressionSuppressesPublish` | Fake `cleanexit` + hook que libera o término; o cancelamento é marcado antes de interromper, não publica `pacote.zip`, não publica outro nome e remove o temporário |
| Temporário preservado **somente** quando o término não pôde ser confirmado | `closingTabStopsCompressionBeforeCleanup` / `closingTabKeepsTemporaryArchiveWhenProcessDoesNotStop` (e equivalentes de extração) | Parada confirmada: sem pacote e temporário removido; hook de espera que expira em 2000 ms com processo ativo: temporário preservado e nenhum pacote publicado |
| Ida e volta **ZIP** | `compressRoundTripsZipAndTarZst(zip)` | `bsdtar` real grava `pacote.zip` como arquivo regular (`isFile() && !isSymLink()`), sem temporário; extração pelo menu `Extrair em pasta própria` devolve `alpha.txt` (`conteúdo\n`) e `-inicio.txt` (`hífen\n`) byte a byte |
| Ida e volta **TAR.ZST** | `compressRoundTripsZipAndTarZst(tar.zst)` | Mesmas verificações com `pacote.tar.zst`; pacote publicado, temporário limpo e os dois arquivos extraídos idênticos aos originais |
| Entradas protegidas (cobertura colateral das tasks 1–2) | `compressRejectsIncompatibleSuffix`, `compressPassesLeadingDashAfterDoubleDash` | `zip` + `pacote.tar.zst` gera aviso de sufixo e nenhum processo; `-inicio.txt` chega ao backend logo após `--` |
| Guarda de fechamento desarmada após conclusão (feedback do PR #22) | `closingTabAfterCompletedCompressionDoesNotDeleteReusedTemporaryPath`, `closingTabAfterCompletedExtractionDoesNotDeleteReusedScratchPath` | Operação concluída, caminho temporário recriado com novo conteúdo e aba fechada: arquivo/diretório e bytes sobrevivem; testes de preservação no timeout continuam verdes |
| Permissão derivada da máscara sem alterá-la e falha de `chmod` (feedback do PR #22) | `compressPublishFailureReportsChmodError`, `compressRoundTripsZipAndTarZst` | Máscara lida de `/proc/self/status` sem `umask(0)`; `chmod` com retorno verificado — falha aborta a publicação com `strerror(errno)`; modo publicado conferido nas duas linhas de ida e volta |

## Limitações e validação manual pendente

Automatizado com fake (não com `bsdtar` real): cancelamento, falha do backend,
colisão antes/durante e fechamento da aba. O backend real cobre a ida e volta
nos dois formatos, incluindo nome com hífen inicial. A ausência de chamada a
`umask()` no caminho de publicação é verificada por leitura de código: `umask`
não tem getter e a janela antiga era curta demais para observação confiável sem
instrumentação. O hook de `chmod` usado no teste de falha é somente de teste e
não existe no binário `fm`.

Depende de desktop real (Wayland/Ryoku), com janelas e interação humana:

- conferir visualmente que lista, grade, troca de abas e menus continuam
  responsivos durante a compactação de arquivo grande, com o diálogo
  indeterminado não modal;
- clicar `Cancelar` na UI real e observar o status e a pasta sem resíduos;
- fechar a aba com compactação em andamento no compositor real, inclusive o
  caso em que o processo não termina em 2 s (o arquivo temporário preservado
  deve ser anunciado no status);
- verificar o aviso de colisão e a escolha de outro nome pelo usuário;
- validar publicação atômica em sistema de arquivos/kernel sem `renameat2` ou
  sem `RENAME_NOREPLACE` (`EINVAL`/`ENOSYS`/`EOPNOTSUPP`), e destino
  preexistente do tipo link simbólico — o ambiente atual (ext4/glibc 2.44)
  sempre oferece a operação.
