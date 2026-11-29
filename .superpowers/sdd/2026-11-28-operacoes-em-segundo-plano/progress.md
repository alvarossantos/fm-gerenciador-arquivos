# SDD ledger — plan: docs/superpowers/plans/2026-11-28-operacoes-em-segundo-plano.md

Quinta rodada de feedback do PR #23 (branch `feat/operacoes-em-segundo-plano`, HEAD de partida `89a6d4f`). PR permanece aberto; sem merge.

## Verificação do achado (receiving-code-review + systematic-debugging)

- **Bloqueio de perda de dados — confirmado.** `copyEntry()` (`src/FileOperations.cpp`) só compara o item preparado com o snapshot em dois caminhos parciais: o digest incremental dos bytes copiados vale para `S_ISREG`, e a árvore preparada (`preparedTreeMatches()`) roda apenas quando `isRootDir` e o tipo é diretório. Um item avulso que muda de tipo entre o snapshot e a cópia — regular virando link — entra no ramo `S_ISLNK`, que não compara tipo nem texto de `readlink()` com o esperado. O link é publicado, a origem restaurada passa na verificação pós-publicação e o arquivo original é apagado.
- **Requisito do solicitante:** validar **todo item preparado** contra o snapshot antes de publicar, incluindo arquivos avulsos e links. O teste de regressão deve confirmar que a troca de tipo impede a publicação e preserva o conteúdo original.
- **Fluxo:** a validação deve ser unificada em `copyEntry()`, logo antes de `publishRename()`, usando o caminho relativo do item dentro da origem (raiz = `""`) para localizar a entrada esperada no mapa do snapshot.

## Rulings desta rodada

- Ruling: achado tecnicamente correto; corrigir na mesma branch com TDD, sem merge e sem push antes da re-revisão. Custo se errado: novo ciclo; PR permanece aberto.
- Ruling: passar o caminho relativo como parâmetro explícito na recursão de `copyEntry()` (em vez de derivá-lo por manipulação de string), e validar o item preparado contra a entrada esperada: tipo via `lstat(tempPath)`, texto de link via `readLinkText(tempPath)`, digest de regular via hash acumulado dos bytes gravados e, para a raiz de pasta, a árvore completa já existente. Custo se errado: um parâmetro extra na recursão; benefício é uma única validação aplicada a todos os tipos.
- Ruling: manter `Failed` com detail exato `Origem alterada durante a cópia` para qualquer divergência pré-publicação — nada é publicado e a origem permanece. Custo se errado: ajuste de expectativa; benefício é consistência com as duas rodadas anteriores.
- Ruling: verificação externa relatada pelo solicitante — Release sem avisos, seis alvos CTest passaram, `operations_test` com 50 aprovações incluindo os novos testes de digest e `EXDEV` real, caso de socket Unix excluído pelo `EPERM` de `bind()`. Não reproduzida localmente. Custo se errado: afirmação externa atribuída ao solicitante.

## Histórico

- **RED:** `swappedRegularForLinkDuringCopyAbortsBeforePublish` falhou com `Done`
  (0) contra `Failed` (1) depois de preservar o inode do arquivo via
  `QFile::rename()` na troca; a primeira versão com `remove`/`symlink` já
  acionava o hook de verificação e provava a publicação indevida.
- **RED (itens avulsos de link):** desabilitando a validação unificada,
  `swappedLinkForRegularDuringCopyAbortsBeforePublish` e
  `changedLinkTargetDuringCopyAbortsBeforePublish` acionaram o hook de
  verificação pós-publicação.
- **GREEN:** `copyEntry()` passou a receber o caminho relativo; `preparedEntryMatches()`
  compara tipo, digest dos bytes gravados e texto de link do item preparado com
  a entrada esperada. Mapa de digests por caminho absoluto e `ExpectedSource::root`
  removidos. Verificação da árvore completa mantida na raiz de pasta.
- **Gates:** Debug 7/7 (11,93s), Release 7/7 (10,97s), 0 warnings,
  `git diff --check` limpo, `operations_test` 56/56, `mainwindow_test` 47/47.
- **Re-revisão escopada (`89a6d4f..28eb254`):** 0 Critical, 0 Important,
  0 Minor; bloqueio de perda de dados `ADDRESSED`, nenhuma regressão nova.
- **Pendente:** push e atualização do corpo do PR #23. Sem merge até aprovação
  explícita.
