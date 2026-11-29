# Design — cópia e movimentação em segundo plano (Issue #8)

## Intenção

`FileTab::paste()` (`src/FileTab.cpp:1463`) copia e move na thread da interface, em
loop síncrono: `QFile::rename()` para recortar, com fallback
`copyRecursive() && removePath()`; colisão é resolvida por `uniquePath()`, que
renomeia sem perguntar. Não há progresso, cancelamento, resumo por item nem
painel. Queremos operações longas fora da thread da interface, com o destino
publicado por item de forma atômica e sem sobrescrita, e um painel que continue
acessível depois de trocar ou fechar a aba de origem.

Regra central confirmada pelo solicitante: **cada item só aparece no destino
depois que sua cópia terminou; ao mover entre unidades, a origem só é removida
após essa publicação; cancelar antes da publicação preserva a origem e limpa o
temporário.**

## Objetivos

- Executar cópia e movimentação em `QThread` por lote, com progresso por item e
  bytes quando o total for conhecido, cancelamento e resumo por item.
- Painel global na `MainWindow`, navegável e cancelável mesmo com pergunta de
  conflito pendente e após trocar ou fechar a aba que iniciou o lote.
- Conflito de arquivo ou pasta resolvido no próprio painel, nunca em diálogo
  modal: padrão `Pular este item`; alternativa `Manter ambos`; opção
  `Aplicar aos próximos conflitos deste lote`.
- Publicar cada item com operação atômica que recusa sobrescrita. Pasta só
  ganha o nome final depois que toda a árvore foi copiada. Na mesma unidade,
  tentar mover diretamente com a mesma garantia; entre unidades, copiar e
  remover a origem depois.
- Cancelar entre blocos de cópia e imediatamente antes da publicação; itens já
  concluídos permanecem no destino e aparecem no resumo.
- Falha ao remover a origem após publicação preserva o destino e informa
  exatamente **“Cópia concluída, mas a origem não pôde ser removida por
  completo”**, distinguindo remoção parcial de pasta.
- Copiar link simbólico como link, sem percorrer o alvo; bloquear pasta para
  dentro dela mesma, inclusive com destino via link; mover para o mesmo caminho
  é operação sem efeito.
- Ao terminar lote de movimentação, limpar do recorte da área de transferência
  apenas os itens movidos com sucesso e somente se ela ainda contiver o recorte
  daquele lote.

## Não-objetivos

- Não implementar substituir arquivos nem mesclar pastas — entrega própria.
- Não alterar extração, compactação, lixeira, exclusão ou `bsdtar`.
- Não adicionar dependência; Qt 6.12.1 e libc atendem ao necessário.
- Não persistir preferência de conflito entre lotes nem criar desfazer.
- Não tratar cópia em rede ou caminhos remotos.

## Anti-objetivos

- Copiar na thread da interface, usar `QFile::copy()` sem progresso/cancelamento,
  ou checar destino com `QFileInfo::exists()` e depois `QFile::rename()`
  (TOCTOU).
- Diálogo modal de conflito: travaria o painel e o cancelamento.
- Apagar origem antes da publicação integral do item.
- Sobrescrever destino por conveniência ou seguir com callback enfileirado
  dentro da thread do worker enquanto ela espera decisão.
- Transferir posse do lote para a aba que o iniciou.

## Restrições

- Branch `feat/operacoes-em-segundo-plano`, base `main` em `e10d98d`. O corpo da
  Issue #8 cita `b780f73`/v0.1.0, defasado, como ocorreu na Issue #7.
- Qt 6.12.1, glibc 2.44, C++17, Linux. `renameat2(..., RENAME_NOREPLACE)` já é
  usado na compactação e mantém a mesma semântica de `errno`.
- origem, seleção e destino são capturados no início do lote; navegar depois
  não muda o destino.
- Sinais do worker para o painel são `Qt::QueuedConnection`. A decisão e o
  cancelamento **não** podem ser enviados por slot enfileirado ao worker: ele
  pode estar bloqueado esperando. Estado compartilhado por lote com `QMutex` e
  `QWaitCondition`; painel escreve e acorda, cancelar também acorda.
- Sem `BlockingQueuedConnection` do painel para o worker.
- Testes automatizados em pasta descartável; nenhum `QSKIP` para esconder
  formato indisponível.

## Abordagens consideradas

**A — escolhida pelo solicitante:** `OperationsManager` criado pela `MainWindow`,
dono do painel, com uma `QThread` por lote ativo. Fechar a aba de origem deixa o
lote rodando e acessível; um conflito pendente pausa somente o lote que pediu a
decisão. Custo: classes novas e ciclo de vida explícito do worker.

**B — rejeitada:** gerente global com uma única thread e fila serial. Menos
threads, mas um conflito pendente atrasaria todos os lotes seguintes; o
solicitante quer que apenas o lote em conflito pause.

**C — rejeitada:** worker pertencente a cada `FileTab`, painel global só escutando.
Fechar a aba exigiria transferir ou cancelar o lote — a mesma classe de defeito
corrigida na Issue #7.

## Decisões de implementação

### Estrutura e comunicação

- `OperationsManager` (`QObject`) pertence à `MainWindow` e possui o painel;
  cada lote recebe um id, um worker `QObject` em `QThread` própria e um bloco de
  estado compartilhado. A `MainWindow` destrói os workers no fechamento da
  janela, não no fechamento de aba.
- Fechamento da `MainWindow`: `closeEvent` cancela todos os lotes (inclusive os
  aguardando decisão, acordando a `QWaitCondition`) e entra em encerramento
  assíncrono, sem destruir gerente, worker nem estado do lote enquanto houver
  thread ativa. O fechamento é adiado; após 2 s sem término, o painel/status
  informa que ainda há operações encerrando. Quando todas as threads terminarem,
  o gerente limpa os temporários cujo término foi confirmado e preserva os que
  não puderam ser confirmados, com aviso de caminho (política da Issue #7); só
  então a janela fecha. Janela e gerente ficam vivos até as threads terminarem —
  saída forçada pelo usuário é a última saída.
- Painel: `QDockWidget` na área inferior, com ação de exibição no menu
  `Visualização`; aparece ao iniciar o primeiro lote. Cada linha mostra
  operação, destino capturado, `itens concluídos/total`, bytes quando houver
  total, resultado por item, pergunta de conflito inline e botão de cancelar o
  lote. “Navegável” aqui significa que a interface continua responsiva e a
  troca de aba/pasta funciona com conflito pendente; o painel não oferece
  ações de navegação até o destino.
- Estado do lote sob `QMutex`: `cancelRequested`, `decision`, `decisionReady`,
  `applyToRest`, contador de geração da pergunta. Worker espera em loop com
  `QWaitCondition::wait(&mutex)` enquanto não há decisão nem cancelamento; ao
  acordar, cancelamento tem precedência. Painel preenche decisão, liga
  `decisionReady` e chama `wakeOne()`. Cancelar preenche `cancelRequested` e
  chama `wakeOne()` mesmo sem decisão. Nenhum slot do painel é invocado na
  thread do worker.
- Worker emite sinais enfileirados para o painel: lote iniciado, progresso do
  item, pergunta de conflito, item concluído e lote concluído. O resultado por
  item inclui `concluído`, `pulado`, `cancelado`, `falhou`, `sem efeito` e
  `cópia concluída com falha de remoção`; quando aplicável, traz o nome efetivo.

### Preparação e validação do lote

- Capturar no início os caminhos absolutos de origem, a operação e o diretório
  de destino. Calcular o total de bytes no worker, percorrendo pastas sem
  seguir links simbólicos; se não der para calcular, marcar total como
  desconhecido e mostrar só a contagem de itens.
- Mover para o mesmo caminho (origem e destino resolvidos iguais, inclusive
  destino via link) é `sem efeito`: sem cópia, sem remoção, sem conflito.
- Copiar ou mover pasta para dentro dela mesma é recusado antes de criar
  temporário, comparando caminhos canônicos da origem e do destino.
- Link simbólico é copiado com o texto exato de `readlink()`, inclusive relativo
  ou quebrado, recriado com `symlink()` sem resolver nem normalizar o alvo; a
  publicação atômica vale também para ele.
- Entrada que não seja arquivo regular, pasta ou link (FIFO, socket,
  dispositivo) é recusada por item com erro explícito, sem abrir nem ler a
  entrada — o worker não pode bloquear nela.

### Cópia e publicação por item

- Nome desejado é o nome da origem. Se o destino estiver ocupado
  (`exists() || isSymLink()`), o worker pede decisão ao painel e espera no
  estado compartilhado; enquanto espera, os outros lotes seguem.
- `Pular este item` (padrão): nada é criado, origem e destino intactos, item
  marcado como pulado, lote continua. Não há temporário.
- `Manter ambos`: gerar nome livre no destino; copiar para temporário na
  unidade de destino; publicar com `renameat2(AT_FDCWD, temporario, AT_FDCWD,
  final, RENAME_NOREPLACE)`. Se outro processo ocupar o nome entre a escolha
  e a publicação (`EEXIST`), escolher o próximo nome livre e repetir a
  publicação, sem sobrescrever. Limite de 100 tentativas, após o qual o item
  falha com mensagem explícita (decisão do autor do spec, para não loop
  infinito). O nome efetivo vai no resumo. Na movimentação na mesma unidade,
  `Manter ambos` renomeia a origem diretamente para o nome livre com a mesma
  chamada atômica, repetindo em `EEXIST`: sem temporário, sem cópia e sem
  remoção separada. Decisão do autor do spec, coerente com a regra de mover
  direto na mesma unidade.
- `Aplicar aos próximos conflitos deste lote` é uma opção de escopo de lote,
  ligada à decisão tomada; zera no fim do lote e nunca altera lotes futuros.
- Cópia de arquivo em blocos de 1 MiB, verificando cancelamento entre blocos e
  outra vez imediatamente antes da publicação. `QFile::copy()` no Qt 6.12
  preserva só permissões: aqui preservar `QFile::permissions()` no temporário
  (falha de permissão falha o item) e `mtime` por melhor esforço (falha é
  registrada no resumo, sem invalidar o conteúdo). Não preservar `atime` nem
  timestamps de diretórios. Decisão do autor do spec. Pasta é copiada por
  completo para um diretório temporário e só então publicada com o nome final.
- Permissões finais de diretório são aplicadas por último, dos filhos para o
  pai: o temporário permanece gravável durante a cópia e recebe a permissão da
  origem só depois que todos os descendentes foram copiados, o que permite
  copiar pastas de origem somente leitura. Falha ao aplicar a permissão final
  falha o item. Decisão do autor do spec, pedida pelo solicitante.
- `EINVAL`, `ENOSYS`, `EOPNOTSUPP` ou outro erro de `renameat2`: falha clara,
  destino preservado, sem fallback permissivo. `EEXIST` fora do nome escolhido
  volta para a política de conflito do item.
- Na mesma unidade, movimento tenta `renameat2(origem, destino,
  RENAME_NOREPLACE)` direto; com `EEXIST`, aplica a política de conflito; com
  `EXDEV`, cai para copiar para temporário + publicar + remover origem.

### Cancelamento e remoção da origem

- Cancelamento entre blocos ou antes da publicação: remover temporário,
  preservar origem, item marcado `cancelado`. Itens já publicados ficam no
  destino e seguem no resumo. Cancelamento durante espera por conflito acorda o
  worker, descarta a pergunta e não publica nem remove o item.
- Em movimentação, depois da publicação o worker **conclui a tentativa de
  remover a origem daquele item antes** de atender ao cancelamento do restante
  do lote.
- Se a remoção falhar: manter o destino, marcar o item com a mensagem exata
  **“Cópia concluída, mas a origem não pôde ser removida por completo”** e
  diferenciar no resumo remoção totalmente falha de remoção parcial de pasta
  (pelo menos um descendente removido).

### Verificação da origem antes de remover

- Em movimentação entre unidades, antes de qualquer remoção o worker compara a
  origem com o estado capturado no início daquele item: `(device, inode)`, tipo,
  tamanho, `mtime`, digest dos bytes efetivamente copiados e, para pastas, o
  conjunto de caminhos relativos com tipo/tamanho/`mtime`/digest e o texto de
  cada link. Novamente na origem, são conferidos identidade, metadados e digest.
  Substituição, modificação de conteúdo, entrada acrescentada ou removida e
  link alterado impedem a remoção: destino publicado e origem permanecem, item
  marcado `publicado com origem alterada`, com o motivo no resumo.
- Isso não se confunde com falha de remoção: com a origem íntegra e
  `removePath()` falhando, vale a mensagem exata **“Cópia concluída, mas a
  origem não pôde ser removida por completo”**.
- A verificação ocorre depois da publicação e antes da remoção; só depois dela
  o cancelamento do restante do lote é atendido.

### Área de transferência

- Para lotes de movimentação, capturar ao início os urls e os marcadores de
  recorte do mime data. Ao fim, se a área ainda contiver exatamente esse
  recorte, reconstruí-lo sem os urls dos itens movidos com sucesso; urls de
  pulados, falhos, cancelados e sem efeito permanecem. Se o conteúdo mudou
  (outro recorte ou cópia feita depois), não tocar na área de transferência.
- “Exatamente esse recorte” usa duas condições: geração da área de transferência
  da janela e igualdade de urls/marcadores. O gerente incrementa a geração a
  cada sinal `QClipboard::changed` observado; o lote captura geração e conteúdo
  no início e só reescreve a área se ambos forem iguais ao fim. Uma cópia ou
  recorte idêntico feito durante o lote e observado por `changed` incrementa a
  geração e é preservado — a escolha posterior do usuário vence a limpeza do
  lote. Conteúdo diferente também não é alterado.
- O gerente mantém um conjunto de origens reivindicadas por lotes de
  movimentação ativos. Se um segundo lote de movimentação incluir origem já
  reivindicada, esses itens são marcados `pulado` com o motivo “Origem já em
  outro lote de movimentação”: sem segunda cópia, sem segunda remoção e sem
  segundo dono da área de transferência. A reivindicação é liberada ao fim do
  lote; lotes de cópia não reivindicam origem.

## Verificação

- Release: `cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release
  -DBUILD_TESTING=ON && cmake --build build-release -j4`, zero `warning:`;
  `ctest --test-dir build-release -V` com os 6 alvos atuais e o novo alvo de
  operações verdes.
- Hooks de teste injetáveis para tornar determinísticos: pausa entre blocos de
  cópia, publicação, verificação da origem, remoção da origem, decisão de
  conflito, mudança observada na área de transferência e `EXDEV` injetado na
  renomeação. Sem relógio nem sleep longo; nenhum teste pode depender de thread
  timing solto.
- Cenários obrigatórios em pasta descartável, com bytes e inventário conferidos:
  1. **Lote misto:** um item concluído, um conflito pulado (arquivo) e um item
     cancelado no meio da cópia; resumo por item, inclusive após trocar de aba.
  2. **Conflito de pasta** e conflito com destino criado durante a cópia;
     origem e destino preexistentes intactos.
  3. **Manter ambos:** nome livre publicado, nome efetivo no resumo e
     nova corrida no nome sugerido antes da publicação; destino ocupado
     preservado, sem sobrescrita.
  4. **Aplicar aos próximos conflitos:** vale só dentro do lote; lote seguinte
     volta a perguntar.
  5. **Dois lotes:** um aguardando conflito e outro terminando normalmente;
     depois fechar a aba que iniciou o primeiro e cancelá-lo pelo painel,
     deixando origem e destino em conflito intactos.
  6. **Movimento entre unidades:** origem removida só após a publicação; falha
     de remoção depois da publicação mantém a cópia completa no destino e
     informa a mensagem exata; pasta com remoção parcial sinalizada no resumo.
      A suíte padrão injeta `EXDEV` na renomeação e confere a
      ordem publicar → verificar origem → remover; roda em qualquer ambiente. A
      ida e volta real entre dois filesystems é verificação de aceite separada,
      com origem em `QTemporaryDir` e destino em `/dev/shm` quando `QStorageInfo`
      confirmar dispositivos diferentes; ausente ou no mesmo volume, registrar
      pendência em `docs/superpowers/validation/`, sem `QSKIP` na suíte padrão.
  7. **Links e limites:** link copiado como link, pasta para dentro de si
     recusada inclusive por destino via link, mesmo caminho sem efeito.
  8. **Área de transferência:** só itens movidos com sucesso saem do recorte;
     itens pulados permanecem; conteúdo copiado depois não é alterado.
   9. **Integridade da origem:** substituição de arquivo e arquivo acrescentado
      à pasta durante a cópia, com hooks determinísticos; origem e destino
      publicado permanecem e o motivo aparece no resumo.
  10. **Entradas e permissões:** FIFO/socket recusados por item sem bloqueio;
      link relativo e quebrado copiados com texto idêntico; pasta somente
      leitura copiada com a permissão final aplicada depois dos filhos.
  11. **Concorrência:** dois lotes de movimentação com a mesma origem — o
      segundo marca o item como pulado; recópia idêntica observada por
      `QClipboard::changed` preserva o recorte do usuário.
- Registrar em `docs/superpowers/validation/` o que foi automatizado e o que
  depende de desktop real.

## Pendente para o implementador

- Definir a menor divisão em arquivos/classes e o mecanismo de hooks de teste,
  mantendo o worker sem widgets.
- Escolher como calcular e transmitir bytes de pastas grandes sem bloquear a
  interface nem duplicar varredura por item.
- Definir a forma exata de detectar remoção parcial de pasta no resumo.
- Montar o painel com os controles existentes do projeto, sem folha de estilo
  nova nem ícones externos.
