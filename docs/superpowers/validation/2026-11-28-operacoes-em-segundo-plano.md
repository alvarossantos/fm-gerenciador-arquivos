# Validação — operações em segundo plano (Issue #8)

Branch: `feat/operacoes-em-segundo-plano`, base `e92fad6` para a Task 6
(base inicial da Issue: `main` em `e10d98d`). Especificação:
`docs/superpowers/specs/2026-11-28-operacoes-em-segundo-plano-design.md`.
Plano: `docs/superpowers/plans/2026-11-28-operacoes-em-segundo-plano.md`.
Ledger: `.superpowers/sdd/2026-11-28-operacoes-em-segundo-plano/`.

Ambiente: Qt 6.12.1, GCC 16.2.1, Linux; suíte executada com
`QT_QPA_PLATFORM=offscreen`. Nenhuma dependência nova foi introduzida; extração,
compactação, lixeira e `bsdtar` não foram alterados.

## Rodada de feedback do PR #23 (HEAD de partida `da42a88`)

Três achados corrigidos na mesma branch, cada um com teste RED antes da mudança:

1. A remoção da origem agora é delimitada pela árvore verificada
   (`removeVerifiedTree()`): dev+inode+tipo por entrada, entradas acrescentadas
   ou substituídas após a verificação preservadas e `rmdir` da raiz apenas se
   não sobrar filho. `removedAny` continua distingundo remoção parcial.
2. Cada entrada usa uma área privada `.fm-op-*` criada com `mkdir` (falha em
   `EEXIST`), com dev+inode do diretório e da entrada registrados. A limpeza só
   apaga o que ainda pertence ao lote; a publicação sai da entrada interna e o
   diretório privado vazio é removido. A raiz de pasta recebe a permissão final
   **depois** da publicação, porque `renameat2` de diretório `0500` falha com
   `EACCES`.
3. Falha total ou parcial de remoção da origem passa a usar
   `FileOps::Status::SourceRemovalIncomplete` (texto no painel: `publicado com
   remoção incompleta`); `Done` continua apenas para remoção integral. Assim a
   URL da origem permanece no recorte: `urlsMinusSources()` continua removendo
   somente `Done`. A frase exata de falha de remoção permanece como prefixo do
   `detail`.


## Rodada de feedback do PR #23 (HEAD de partida `ddd6d80`)

Dois achados corrigidos com TDD:

1. **Alta — edição no mesmo inode após verificação.** `removeVerifiedTree()`
   passou a revalidar metadados completos do snapshot imediatamente antes de
   remover cada entrada: para arquivo regular, modo, tamanho, mtime e digest
   SHA-256; para link simbólico, modo e texto de `readlink()`; para diretório,
   identidade (dev+inode+tipo) e modo, sem usar mtime de diretório. Divergência
   ou falha de leitura preserva a entrada (não remove); a raiz substituída
   preserva a origem e resulta em `SourceRemovalIncomplete` quando a remoção
   da origem já era necessária. `verifySourceUnchanged()` permanece inalterada.
2. **Média — chmod pós-publicação por caminho.** A raiz de diretório preparada
   recebe um descritor `O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC` aberto
   **antes** da publicação; falha no `open()` aborta antes de publicar. Após
   `renameat2` bem-sucedido, a permissão final é aplicada com `fchmod()` nesse
   descritor, não com `chmod()` por caminho. A janela curta de `0700` na raiz
   publicada permanece documentada (identidade vs. janela são problemas
   distintos).

## Rodada de feedback do PR #23 (HEAD de partida `0886388`)

**Bloqueio de perda de dados — corrigido com TDD.** `collectSnapshot()` já
calculava o SHA-256 da origem no início e `verifySourceUnchanged()` recalculava
a origem antes da remoção, mas o loop de cópia nunca media os bytes efetivamente
gravados. Se a origem era alterada no segundo bloco e restaurada (conteúdo +
`mtime`) antes da verificação, o digest da origem batia, o destino ficava com a
versão alterada e a origem era apagada.

`copyEntry()` agora acumula SHA-256 dos bytes lidos/gravados em cada arquivo
regular e compara com o digest do snapshot **antes da publicação**. A chave do
mapa é `QDir(source).filePath(entry.relative)`, exatamente o caminho passado à
chamada recursiva de `copyEntry()`, em qualquer profundidade. Divergência aborta
com `FileOps::Status::Failed` e detail exato `Origem alterada durante a cópia`:
nada é publicado, a origem permanece e a URL continua no recorte (o clipboard
remove apenas `Done`). `PublishedSourceChanged` fica reservado para falha da
verificação pós-publicação, cujo texto no painel (`publicado com origem alterada`)
não seria honesto se nada tivesse sido publicado.

- `sourceRewrittenWithSameSizeAndMtimeKeepsBoth` passou a esperar `Failed`, sem
  publicação e com a origem preservada na versão alterada.
- `copiedBytesDivergenceBeforePublishPreservesSource` e
  `copiedBytesDivergenceInsideDirectoryPreservesSource` reproduzem o caso do
  feedback: edição no segundo bloco durante a cópia e hook de restauração de
  conteúdo/`mtime` instalado para o caminho antigo — acionado no RED, não no
  GREEN. Os testes assertam `!restored` (prova de que o abort ocorreu antes da
  verificação pós-publicação), origem e irmãos preservados na versão editada,
  nenhum destino publicado e nenhum resíduo `.fm-op-*`. O caso em pasta usa
  `tree/sub/file.bin` para cobrir profundidade ≥ 2 na composição da chave.

## Rodada de feedback do PR #23 (HEAD de partida `86809c1`)

**Bloqueio de perda de dados — corrigido com TDD.** O digest acrescentado na
rodada anterior garantia que cada arquivo **encontrado** durante a cópia fosse
gravado fielmente, mas não garantia que **todas as entradas do snapshot** tivessem
sido encontradas. Se um arquivo saía da pasta depois do snapshot e voltava antes
da verificação da origem, os dois estados batiam, o worker retornava `Done` e a
origem era removida — o arquivo ficava ausente na origem e no destino.

`copyEntry()` agora compara a árvore efetivamente preparada no staging com o
snapshot completo **antes de publicar a pasta**. A comparação usa caminho
relativo, tipo, digest SHA-256 de arquivo regular e texto de `readlink()`;
device, inode, modo, tamanho e `mtime` não entram nela (o staging está em outra
unidade e o `mtime` de diretório muda ao montar a árvore). Entrada faltante ou
acrescentada, divergência de digest ou de texto de link abortam com
`FileOps::Status::Failed` e detail exato `Origem alterada durante a cópia` —
nada é publicado e a origem permanece.

- `missingSnapshotEntryDuringCopyAbortsBeforePublish` reproduz o caso do
  feedback: entrada é movida para fora da pasta antes da listagem de filhos
  (mesmo inode) e volta no hook de verificação. RED: `Done` (0). GREEN: `Failed`,
  origem preservada, nenhum destino publicado.
- `extraEntryDuringCopyAbortsBeforePublish` cobre a entrada acrescentada antes
  da listagem (lado "sobra"). RED: hook de verificação acionado, provando a
  publicação indevida. GREEN: `Failed`, sem publicação.
- `folderGainsFileDuringCopyKeepsBoth` continua válido: ali a entrada aparece
  **depois** da listagem, então não entra no staging; a verificação pós-publicação
  continua sinalizando `PublishedSourceChanged`.

## Rodada de feedback do PR #23 (HEAD de partida `89a6d4f`)

**Bloqueio de perda de dados — corrigido com TDD.** A validação da rodada
anterior cobria a árvore preparada apenas quando a origem do lote era pasta; um
item avulso podia mudar de tipo entre o snapshot e a cópia. Com `EXDEV`
injetado, um arquivo regular foi trocado por link simbólico durante a cópia e
restaurado antes da verificação da origem: o link era publicado, os estados
batiam e o arquivo original era apagado.

`copyEntry()` agora recebe o caminho relativo do item (raiz = `""`, a mesma
convenção de `collectSnapshot()`) e valida **todo item preparado** contra sua
entrada no snapshot, antes de `publishRename()`: tipo via `lstat()` no
temporário, digest SHA-256 dos bytes efetivamente gravados para regulares e
texto de `readlink()` para links. A raiz de pasta continua comparando a árvore
completa. Qualquer divergência aborta com `FileOps::Status::Failed` e detail
exato `Origem alterada durante a cópia` — nada é publicado e a origem permanece.
O mapa de digests por caminho absoluto e o campo `root` de `ExpectedSource`
foram removidos: o mapa relativo único passa a ser a fonte de verdade.

- `swappedRegularForLinkDuringCopyAbortsBeforePublish` reproduz o caso do
  feedback (arquivo movido para `held` com o mesmo inode e link criado no lugar
  antes da listagem/cópia; restauração no hook de verificação). RED: `Done` (0)
  contra `Failed` (1). GREEN: `Failed`, link não publicado, bytes originais
  preservados.
- `swappedLinkForRegularDuringCopyAbortsBeforePublish` e
  `changedLinkTargetDuringCopyAbortsBeforePublish` cobrem os itens avulsos de
  link: link trocado por arquivo e alteração do texto do link. RED nos dois com
  o hook de verificação acionado; GREEN com abort pré-publicação e link original
  restaurado.

## EXDEV injetado vs. verificação real

A suíte padrão é determinística: `setPublishHookForTests()` devolve `false` com
`*errorCode = EXDEV` na primeira renomeação, forçando o caminho
copiar → publicar → verificar origem → remover origem sem depender de um segundo
filesystem. Esse caminho é exercitado pelos testes abaixo, incluídos os casos
acrescentados na rodada de feedback:

| Teste | O que a injeção cobre |
|---|---|
| `exdevInjectedPublishesBeforeRemovingSource` | ordem exata `publish(temp,final)` antes de `remove(source)` |
| `sourceRewrittenWithSameSizeAndMtimeKeepsBoth` | substituição com mesmo tamanho/`mtime` detectada por SHA-256 nos bytes copiados, antes da publicação; origem preservada |
| `copiedBytesDivergenceBeforePublishPreservesSource` / `copiedBytesDivergenceInsideDirectoryPreservesSource` | edição no segundo bloco com origem restaurada no RED; divergência nos bytes copiados aborta antes da publicação, inclusive em `tree/sub/file.bin` |
| `folderGainsFileDuringCopyKeepsBoth` | arquivo acrescentado à pasta durante a cópia; origem preservada |
| `exdevWithChangedSourceKeepsBoth` | verificação da origem antes da remoção; sem remoção quando falha |
| `removalFailureAfterPublishReportsExactMessage` | publicação concluída + falha de remoção com a mensagem exata e `SourceRemovalIncomplete` |
| `exdevMoveOfReadOnlyFolderRemovesSource` | pasta somente leitura publicada e origem removida |
| `fileAddedAfterVerificationIsPreserved` / `entryReplacedAfterVerificationIsPreserved` | entrada acrescentada ou substituída depois da verificação sobrevive; remoção marcada incompleta |
| `alienFileAtTempPathSurvivesFailedPublish` / `alienLinkAtTempPathSurvivesFailedPublish` | entrada alheia no caminho temporário não é apagada pela guarda de limpeza |
| `failedSourceRemovalKeepsClipboardUrlAndPublishedCopy` | recorte real (`QMimeData`) preserva a URL da origem; cópia publicada permanece |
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

**Verificação externa (não reproduzida nesta rodada):** o solicitante validou
um `EXDEV` real entre o volume do workspace e `/dev/shm`. Aqui
`FM_CROSS_FS_TEST=1` **não foi executado**, conforme instrução da rodada; a
cobertura automatizada continua sendo a injeção determinística listada acima.
Na rodada anterior deste documento, a execução opt-in local tinha registrado
pendência por mesmo volume (`tmpfs` → `tmpfs`); esse registro não é uma
verificação real de dois filesystems e não foi repetido agora.

Também foi relatado pelo solicitante que, no ambiente dele, um caso do CTest
falhou na preparação porque `bind()` de socket Unix devolveu `EPERM`
(`createUnixSocket()` em `tests/operations_test.cpp`, usado por
`specialEntriesAreRejectedPerItem`). O teste não foi alterado; neste ambiente
a suíte completa passou antes e depois das mudanças. Limitação de ambiente,
fora do escopo desta rodada.

## Resultados por task

| Task | Entrega | Evidência registrada |
|---|---|---|
| 1 — worker | cópia em blocos, publicação atômica, cancelamento, hooks | `operations_test` 7/7; suíte 7/7 |
| 2 — árvore/integridade | cópia recursiva, permissões, links, FIFO/socket, verificação da origem | `operations_test` 18/18; suíte 7/7 |
| 3 — conflito | espera com serial, cancelamento acordando worker, `KeepBoth`, `applyToRest` | `operations_test` 26/26; suíte 7/7 |
| 4 — gerente/painel | lotes simultâneos, ações do painel, claims, reescrita da área de transferência, lifecycle | `operations_test` 34/34; suíte 7/7 |
| 5 — integração | `FileTab` assíncrono, dock no `MainWindow`, `closeEvent`/shutdown | `operations_test` 34/34; `mainwindow_test` 45/45; suíte 7/7 |
| 6 — aceite | lote misto `Done`/`Skipped`/`Canceled` com resumo por item após trocar de aba; EXDEV opt-in | `operations_test` 36/36; suíte 7/7 (gate Release) |
| feedback do PR #23 | remoção delimitada pelo snapshot, área privada por entrada, status `SourceRemovalIncomplete` | `operations_test` 45/45; `mainwindow_test` 45/45; suíte 7/7 (Debug e Release) |
| feedback do PR #23 (rodada 3) | digest dos bytes copiados comparado com o snapshot antes da publicação | `operations_test` 51/51; `mainwindow_test` 47/47; suíte 7/7 (Debug e Release) |
| feedback do PR #23 (rodada 4) | árvore preparada comparada com o snapshot completo antes de publicar pasta | `operations_test` 53/53; `mainwindow_test` 47/47; suíte 7/7 (Debug e Release) |
| feedback do PR #23 (rodada 5) | todo item preparado validado contra o snapshot antes de publicar, inclusive itens avulsos e links | `operations_test` 56/56; `mainwindow_test` 47/47; suíte 7/7 (Debug e Release) |

O cenário de aceite usa `OperationsManager` + painel real em uma `QMainWindow`
com `QTabWidget`: o conflito é resolvido por `Skip` no botão do painel e o
cancelamento ocorre no primeiro bloco do terceiro item, por `manager.cancel()`
sincronizado com o worker. Após o `batchFinished`, as três linhas de status
(`concluído: done.txt`, `pulado: conflict.txt`, `cancelado: canceled.bin`) são
verificadas antes e depois de trocar de aba e voltar, com os arquivos e o
inventário de temporários conferidos.

## Gate final (quinta rodada de feedback)

Comandos executados após a correção da quinta rodada:

```bash
cmake --build build-debug -j4 && QT_QPA_PLATFORM=offscreen ctest --test-dir build-debug --output-on-failure
cmake --build build-release -j4 > /tmp/fm8-feedback-release.log 2>&1; grep -c 'warning:' /tmp/fm8-feedback-release.log
QT_QPA_PLATFORM=offscreen ctest --test-dir build-release --output-on-failure
git diff --check
```

- Debug: build limpo e **7/7 alvos**, `100% tests passed out of 7`, `Total Test
  time (real) = 11.93 sec`.
- Release: terminou em `[100%] Built target operations_test`, sem erros;
  `grep -c 'warning:' /tmp/fm8-feedback-release.log` imprimiu **`0`**.
- `ctest` Release: **7/7 alvos**, `100% tests passed out of 7`, `Total Test time
  (real) = 10.97 sec` (`operations_test` 56 slots, `mainwindow_test` 47 slots).
- `git diff --check`: saída vazia, exit `0`.
- `FM_CROSS_FS_TEST=1` não foi executado nesta rodada; verificação externa do
  solicitante registrada acima.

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
- Se outra entrada ocupar o caminho `.fm-op-*` da área privada, a guarda a
  preserva e o diretório privado só é removido quando vazio; nesse caso o nome
  `.fm-op-*` pode permanecer enquanto contiver a entrada alheia, mas nenhum
  conteúdo criado pelo lote permanece. Nos caminhos de sucesso/cancelamento
  normais não há resíduo `.fm-op-*`.
