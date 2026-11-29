# SDD ledger — plan: docs/superpowers/plans/2026-11-28-operacoes-em-segundo-plano.md

Quarta rodada de feedback do PR #23 (branch `feat/operacoes-em-segundo-plano`, HEAD de partida `86809c1`). PR permanece aberto; sem merge.

## Verificação do achado (receiving-code-review + systematic-debugging)

- **Bloqueio de perda de dados — confirmado.** `copyEntry()` (`src/FileOperations.cpp:720`) percorre `directoryChildren(source)` no instante da cópia. Se um arquivo do snapshot sai da pasta nesse intervalo, ele nunca é gravado no staging. `verifySourceUnchanged()` (`:426-463`) compara a **origem** com o snapshot depois da publicação; se o arquivo voltar antes dessa comparação (com conteúdo e `mtime` restaurados), os dois estados batem, o worker retorna `Done` e `removeSourcePath()` apaga a origem. Resultado: entrada ausente na origem e no destino.
- **O que a rodada anterior não cobria.** O digest dos bytes copiados (`:821-830`) garante que cada arquivo **encontrado** foi copiado fielmente, mas não garante que **todas as entradas do snapshot** foram encontradas. Verificar o conteúdo da árvore preparada contra o snapshot completo antes da publicação fecha o buraco exigido pela spec (`docs/superpowers/specs/2026-11-28-operacoes-em-segundo-plano-design.md:201-205`: "conjunto de caminhos relativos com tipo/tamanho/`mtime`/digest e o texto de cada link").
- **Fluxo:** a verificação deve ocorrer no ramo `S_ISDIR` de `copyEntry()`, depois de copiar os filhos e antes de `publishRename()` da raiz (`:846`), para que nada seja publicado quando a árvore divergir.

## Rulings desta rodada

- Ruling: achado tecnicamente correto; corrigir na mesma branch com TDD, sem merge e sem push antes da re-revisão. Custo se errado: novo ciclo; PR permanece aberto.
- Ruling: comparar a árvore efetivamente preparada (`collectSnapshot()` no staging) com o snapshot completo, por caminho relativo, usando apenas tipo, digest de arquivo regular e texto de link. Device/inode/modo/size/mtime do staging não são comparáveis (unidade diferente, `mtime` de diretório muda ao montar a árvore). Custo se errado: leitura/hash extra por pasta; benefício é não publicar árvore incompleta.
- Ruling: entrada faltante **ou** acrescentada na árvore preparada aborta com `Failed` e detail exato `Origem alterada durante a cópia`, antes da publicação. Isso muda o comportamento de `folderGainsFileDuringCopyKeepsBoth` (antes publicava e sinalizava `PublishedSourceChanged`) conforme pedido do solicitante ("se faltar ou sobrar uma entrada ... aborte a publicação"). Custo se errado: ajuste de expectativa em teste existente; benefício é não perder arquivo em nenhum dos sentidos.
- Ruling: verificação de integridade da árvore se aplica somente quando a origem do lote é uma pasta (`ctx.depth == 0` e tipo `S_ISDIR`); arquivo isolado continua coberto pelo digest individual. Links e tipos especiais são comparados por texto/tipo, sem bytes. Custo se errado: nenhum para os demais fluxos.
- Ruling: verificação externa relatada pelo solicitante — Release sem avisos, seis alvos CTest passaram, `operations_test` com 50 aprovações incluindo os novos testes de digest e `EXDEV` real, caso de socket Unix excluído pelo `EPERM` de `bind()`. Teste adicional executado separadamente em cópia temporária. Não reproduzida localmente; nenhum teste alterado por isso. Custo se errado: afirmação externa atribuída ao solicitante.

## Histórico

- **RED:** `missingSnapshotEntryDuringCopyAbortsBeforePublish` falhou com `Done`
  (0) contra `Failed` (1) depois de ajustado para preservar o inode via
  `QFile::rename()` — sem isso a revalidação da rodada 2 transformava o caso em
  `SourceRemovalIncomplete` e mascarava a perda. A primeira versão do teste, com
  `WriteOnly`/`remove`, também foi corrigida: o hook de chunk rodava depois da
  listagem de filhos e produzia "Origem não encontrada".
- **RED (lado "sobra"):** `extraEntryDuringCopyAbortsBeforePublish`, com a
  verificação da árvore temporariamente desabilitada, acionou o hook de
  verificação pós-publicação — prova da publicação indevida.
- **GREEN:** `ExpectedTreeEntry`/`ExpectedSource` no header, mapa de entradas por
  caminho relativo derivado do snapshot, `collectSnapshot()` no staging e
  `preparedTreeMatches()` antes de `publishRename()` da raiz. Suíte: 53/53 e
  47/47, `git diff --check` limpo.
- **Gates:** Debug 7/7 (11,80s), Release 7/7 (11,17s), 0 warnings,
  `git diff --check` limpo, `operations_test` 53/53, `mainwindow_test` 47/47.
- **Re-revisão escopada (`86809c1..967542e`):** 0 Critical, 0 Important,
  0 Minor; bloqueio de perda de dados `ADDRESSED`, nenhuma regressão nova.
- **Pendente:** push e atualização do corpo do PR #23. Sem merge até aprovação
  explícita.
