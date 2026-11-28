# SDD ledger — plan: docs/superpowers/plans/2026-11-28-operacoes-em-segundo-plano.md

Segunda rodada de feedback do PR #23 (branch `feat/operacoes-em-segundo-plano`, HEAD de partida `ddd6d80`). PR permanece aberto; sem merge.

## Verificação dos dois achados

1. Alta — confirmado. `removeVerifiedTree()` (`src/FileOperations.cpp:506-553`) compara somente `st_dev`, `st_ino` e tipo com o snapshot (`:521-522`). Uma gravação no mesmo inode preserva os três valores; a versão nova na origem é apagada enquanto o destino fica com a versão antiga. `EntrySnapshot` (`:336-346`) já contém `mode`, `size`, `mtime`, `digest` e `linkText`, mas a remoção não os usa. Causa raiz: verificação completa acontece antes da remoção, e a remoção revalida só identidade, não conteúdo.
2. Média — confirmado. `copyEntry()` publica em `:786` e depois chama `::chmod()` no **caminho final** `publishTarget` (`:789-795`). Se a pasta publicada for movida e outra entrada ocupar o nome, o chmod atinge a entrada alheia. Causa raiz: ajuste de permissão por nome, não pelo descritor da entrada preparada.

## Rulings desta rodada

- Ruling: ambos os achados são tecnicamente corretos; corrigir na mesma branch com TDD e um único wave, sem merge e sem push antes da re-revisão. Custo se errado: novo ciclo de revisão; PR permanece aberto.
- Ruling: a remoção voltará a conferir os metadados completos do snapshot imediatamente antes de apagar (modo, tamanho, mtime e digest para arquivo regular; texto de link para link simbólico), mantendo a checagem de dev+inode+tipo. Para diretórios, manter só identidade + modo — o mtime muda com acréscimo de filhos, que já são preservados pela árvore verificada. Custo se errado: mais leitura/hashing na remoção; benefício é não apagar edição feita depois da verificação.
- Ruling: abrir descritor `O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC` da entrada preparada antes da publicação e aplicar `fchmod()` nesse descritor após o rename; falha de `open()` aborta antes de publicar. A janela curta de `0700` permanece documentada — ela e a identidade da pasta alterada são problemas distintos. Custo se errado: um fd por entrada de diretório raiz; benefício é nunca chmodar entrada alheia que ocupou o nome final.
- Ruling: verificação independente relatada pelo solicitante — Release sem avisos e ida e volta `EXDEV` real entre volume do workspace e `/dev/shm` passou; CTest completo 6/7 pela falha de preparação do socket Unix com `EPERM`, e `operations_test` sem esse caso registrou 46 aprovações e zero falhas. Não reproduzidas localmente; nenhum teste alterado por isso. Custo se errado: afirmação externa explicitamente atribuída ao solicitante.
- Ruling: a re-revisão apontou validação insuficiente no F2, não código errado. Refazer o teste com hook entre publicação e `fchmod` é o ponto de observação correto; preservar a semântica de `removeSourcePath()` e dos hooks de remoção. Custo se errado: novo ciclo de revisão; nada foi mesclado e o PR permanece aberto.
- Ruling: a tentativa com `codex` não concluiu (travamento no worker e mudança colateral em `removeSourcePath()`); readback do diff, reversão da mudança colateral e RED→GREEN refeitos localmente antes de qualquer push. Custo se errado: retrabalho local; nenhuma alteração chegou ao remoto.

## Histórico

- `7a6919b` fix: revalida snapshot na remoção e usa fchmod pós-publicação.
  - F1 Alta: `removeVerifiedTree()` revalida modo/tamanho/mtime/digest SHA-256 (reg) e readlink (symlink) antes de remover; dir identidade+modo. Teste `sameInodeEditAfterVerificationPreservesNewSource` RED status 0 vs 6, GREEN pass.
  - F2 Média: root dir preparada aberta com O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC antes da publicação; falha aborta; pós-rename usa fchmod(fd). O teste inicial com hook de remoção não discriminava a correção (re-revisão: Importante).
  - Refação do teste F2: `setAfterPublishHookForTests` (`src/FileOperations.h:123`, `src/FileOperations.cpp:49,833,1297`), chamado entre publicação e fchmod; impostora criada nesse ponto. RED real com `fchmod` revertido para `chmod(publishTarget)`: moved 0700 (448) vs 0500 (320) em `tests/operations_test.cpp:1322`; GREEN após restaurar fchmod (3 passed, 3ms). Semântica de `removeSourcePath()` e dos hooks de remoção preservada.
  - Gates finais: Debug 7/7 12.40s; Release build exit 0, 0 warnings; Release 7/7 12.07s; git diff --check OK.
  - EXDEV real (`FM_CROSS_FS_TEST=1`) não executado; verificação externa do solicitante. EPERM bind socket não observado/alterado.
- `f19f44b` test: prova fchmod com hook pós-publicação e registra refação.
- Re-revisão escopada `0765229..f19f44b`: validação do F2 ADDRESSED, nenhuma quebra nova Critical/Important, nenhum finding em aberto. Observação não bloqueante: a saída isolada do RED não foi salva em arquivo, mas o RED foi executado e reportado no comando com `chmod(publishTarget)` revertido.
- Ruling: re-revisão limpa; empurrar `f19f44b` para o PR #23 e atualizar o corpo com o segundo wave, o hook pós-publicação e a ressalva da janela `0700`. `main` permanece em `e10d98d`; sem merge.
