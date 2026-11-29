# SDD ledger — plan: docs/superpowers/plans/2026-11-28-operacoes-em-segundo-plano.md

Terceira rodada de feedback do PR #23 (branch `feat/operacoes-em-segundo-plano`, HEAD de partida `0886388`). PR permanece aberto; sem merge.

## Verificação do achado (receiving-code-review + systematic-debugging)

- **Bloqueio de perda de dados — confirmado.** `collectSnapshot()` (`src/FileOperations.cpp:360-418`) calcula em `:381` o digest da origem no início (`sha256File(path)`). `verifySourceUnchanged()` (`:426-459`) recalcula a origem no fim e compara com esse snapshot em `:456`. O loop de cópia em `copyEntry()` (`:761-785`) lê `in` e grava `out` sem acumular digest dos bytes efetivamente copiados. Se a origem for modificada no segundo bloco durante a cópia e restaurada (conteúdo + mtime) antes da verificação, o digest da origem bate, a remoção apaga a origem e o destino fica com a versão alterada.
- **Spec confirma o requisito.** `docs/superpowers/specs/2026-11-28-operacoes-em-segundo-plano-design.md:201-205` exige comparar "digest dos bytes efetivamente copiados" com o estado capturado no início, além de conferir novamente a origem.
- **Fluxo:** `BatchWorker::moveItem()` (`:1212-1258`) tira o snapshot, chama `copyFileItem()` (`:1060-1100` → `copyEntry()`), verifica a origem (`:1229`) e remove (`:1235`). A verificação dos bytes copiados deve ocorrer dentro de `copyEntry()`, antes de `publishRename()` (`:822`), para não publicar conteúdo divergente.

## Rulings desta rodada

- Ruling: o achado é tecnicamente correto e está na spec; corrigir na mesma branch com TDD, sem merge e sem push antes da re-revisão. Custo se errado: novo ciclo de revisão; PR permanece aberto.
- Ruling: o snapshot inicial passa a fornecer o digest esperado por arquivo ao `CopyContext`, indexado pelo caminho absoluto da origem de cada entrada; `copyEntry()` acumula SHA-256 dos bytes gravados e compara antes da publicação. Custo se errado: mapa extra no contexto e hash incremental; benefício é não publicar nem apagar quando os bytes divergem.
- Ruling: divergência nos bytes copiados aborta antes da publicação, com status `Failed` e detail exato `Origem alterada durante a cópia` — nada é publicado, a origem permanece e a URL continua no recorte (o clipboard só remove `Done`). `PublishedSourceChanged` continua reservado para falha da verificação pós-publicação, cujo texto no painel ("publicado com origem alterada") seria falso se nada foi publicado. Custo se errado: ajuste de status/testes; benefício é honestidade do resumo.
- Ruling: a verificação vale para arquivos regulares em qualquer profundidade; links e diretórios continuam cobertos pela verificação de texto/metadados da origem, que já existe. Custo se errado: nenhum; não há bytes copiados para esses tipos.
- Ruling: verificação externa relatada pelo solicitante — Release sem avisos, seis alvos CTest passaram, `operations_test` com 48 aprovações incluindo `EXDEV` real e caso de socket Unix excluído pelo `EPERM` de `bind()`. Não reproduzida localmente; nenhum teste alterado por isso. Custo se errado: afirmação externa atribuída ao solicitante.

## Histórico

- **RED:** `copiedBytesDivergenceBeforePublishPreservesSource` e
  `copiedBytesDivergenceInsideDirectoryPreservesSource` falharam com status
  `Done` (0) onde se esperava `Failed` (1) — reprodução exata da perda de dados.
  `sourceRewrittenWithSameSizeAndMtimeKeepsBoth` permaneceu com expectativa antiga
  (`PublishedSourceChanged`) e foi ajustado ao novo contrato.
- **GREEN:** `QCryptographicHash` acumulado em `copyEntry()`; comparação com o
  digest do snapshot antes de `publishRename()`; mapa `expectedDigests` derivado
  das entradas regulares do snapshot em `moveItem()`. Chave
  `QDir(source).filePath(entry.relative)` confere com a chamada recursiva de
  `copyEntry()` em qualquer profundidade.
- **Correção de teste (não produção):** hook de edição trocado de `WriteOnly`
  para `ReadWrite | ExistingOnly` (o `WriteOnly` do Qt truncava o arquivo e
  criava um buraco de zeros). Expectativa final trocada para o conteúdo editado:
  no caminho corrigido o hook de verificação não é chamado, então a origem
  permanece com a edição feita pelo hook — comportamento correto de preservação.
- **Gates locais:** Debug 7/7 (12,17s), Release 7/7 (11,64s), `warning:` = 0,
  `git diff --check` limpo, `operations_test` 51/51, `mainwindow_test` 47/47.
- **Re-revisão escopada (`0886388..6f65c4d`):** 0 Critical, 0 Important,
  bloqueio de perda de dados `ADDRESSED`, nenhuma regressão nova. Dois refinamentos
  de teste aplicados: `QVERIFY(!restored)` prova o abort pré-publicação e o caso
  em pasta passou a usar `tree/sub/file.bin` (profundidade ≥ 2).
- **Pendente:** novo commit com os refinamentos, push e atualização do corpo do PR
  #23. Sem merge até aprovação explícita.
