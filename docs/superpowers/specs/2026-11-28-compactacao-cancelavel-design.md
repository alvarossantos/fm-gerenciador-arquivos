# Design — compactação cancelável com publicação atômica (Issue #7)

## Intenção

`FileTab::compress()` hoje monta `bsdtar -a -c -f <nome final>` e roda em background,
mas passa o nome escolhido direto ao backend. Se o usuário cancelar, o `bsdtar`
falhar ou outro processo criar o arquivo no meio da operação, pode aparecer um
pacote parcial ou um arquivo existente ser sobrescrito. Queremos o mesmo contrato
já entregue na extração: operação cancelável, UI responsiva, nada visível antes
do sucesso e limpeza previsível do temporário.

A regra central, confirmada pelo solicitante: **publicar o nome final somente
após sucesso, sem sobrescrita, preservando qualquer arquivo existente em falha,
cancelamento ou colisão.**

## Objetivos

- Diálogo de progresso indeterminado com `Cancelar`; lista, grade e abas
  continuam navegáveis durante a criação de ZIP e TAR.ZST.
- Escrever em arquivo temporário no mesmo diretório do destino, mantendo a
  extensão do formato para o `-a` do `bsdtar` selecionar o backend.
- Avisar antes de iniciar se o nome final já estiver ocupado e usar uma
  operação atômica que recuse colisão no momento da publicação.
- Cancelamento, falha do backend ou colisão: arquivo preexistente intacto,
  nenhum pacote publicado com outro nome e temporário limpo ou preservado pela
  política da extração.
- Resultado publicado é um arquivo regular, extraível depois de removido o
  temporário.

## Não-objetivos

- Não trocar `bsdtar` nem adicionar dependência: continua sendo o único
  executador, com `-a` e formato pela extensão.
- Não adicionar progresso percentual — `bsdtar` não informa progresso.
- Não renomear automaticamente o pacote em colisão: a escolha do usuário no
  diálogo é final, inclusive quando `uniquePath()` sugeriu outro nome.
- Não alterar o comportamento da extração nem dos outros comandos de arquivo.
- Não mexer em `ThemeManager`, `ThumbnailProxy`, `QSettings` ou `MainWindow`.

## Anti-objetivos

- Sobrescrever destino por conveniência (`QSaveFile::commit()`,
  `QFile::rename()` permissivo, `renameat2()` sem `RENAME_NOREPLACE`).
- Publicar nome derivado automaticamente após colisão — o arquivo existente
  precisa permanecer intocável e o usuário decidir outro nome.
- Deixar temporário órfão em fluxo normal de sucesso, falha ou cancelamento.

## Restrições

- Branch `feat/compactacao-cancelavel`, base `main` em `11bd166` (após o PR
  #21). O SHA `b780f73` citado no corpo da Issue #7 está defasado.
- Ambiente local: Qt 6.12.1, glibc 2.44, kernel Linux. `renameat2()` está
  declarado em `<stdio.h>` sob `_GNU_SOURCE`; não usar números de syscall nem
  `syscall()` direto.
- `runBsdtar()` atende extração e compactação: qualquer parâmetro novo precisa
  de valor padrão que preserve o comportamento atual da extração.
- `QTemporaryFile` com template `.fm-compress-XXXXXX.<ext>` no diretório de
  destino; no Linux é preciso chamar `fileName()` para materializar o nome.
- Nenhuma nova `QAction`, classe ou arquivo de código. Mudanças previstas em
  `src/FileTab.h`, `src/FileTab.cpp` e `tests/filetab_test.cpp`.

## Abordagens consideradas

**A — rejeitada:** `QFile::link()` do temporário ao nome final e remoção do
temporário. No Linux, `QFile::link()` cria *link simbólico*; apagar o
temporário deixaria o nome final quebrado. Correção do solicitante registrada.

**B — escolhida pelo solicitante:** `renameat2(AT_FDCWD, temporario,
AT_FDCWD, final, RENAME_NOREPLACE)` via libc. Publica em uma etapa, recusa
qualquer destino ocupado no instante da troca e distingue colisão (`EEXIST`)
de erro de publicação. Custo: depende de glibc/kernel/FS com suporte; quando
não houver suporte, a operação falha com erro em vez de usar caminho inseguro.

**C — rejeitada:** `QFileInfo::exists()` seguido de `QFile::rename()`. A
checagem e a publicação são separadas (TOCTOU): outro processo pode criar o
arquivo no intervalo e ele seria sobrescrito.

**D — rejeitada:** `QTemporaryFile::rename()` (sem sobrescrita desde Qt 6.11).
Faria o mesmo no ambiente atual, mas o solicitante escolheu explicitamente a
função da libc e a semântica de `errno` dela.

## Decisões de implementação

### Diálogo e nome

- Manter os dois diálogos atuais: formato (`zip`, `tar.gz`, `tar.xz`,
  `tar.zst`, `tar.bz2`, `7z`) e nome. `uniquePath()` continua apenas sugerindo
  nome livre ao abrir; o nome confirmado não é alterado depois.
- Capturar no início `m_path`, os nomes relativos dos itens e o nome final,
  como a extração captura `destDir`: trocar de pasta durante a operação não
  muda o destino nem a seleção.
- Antes de criar o temporário ou iniciar o processo, verificar
  `QFileInfo::exists(final) || QFileInfo(final).isSymLink()` (cobre link
  quebrado). Se ocupado: `QMessageBox::warning` com exatamente
  **“Já existe um arquivo com esse nome. Escolha outro nome.”**, nenhum
  processo iniciado, nenhum temporário criado.

### Temporário e backend

- `QTemporaryFile` em `QDir(m_path)`, template
  `.fm-compress-XXXXXX.<extensao>`; chamar `fileName()` e `close()` antes de
  passar o caminho ao `bsdtar`. `setAutoRemove(false)` para o arquivo
  sobreviver até a publicação; a limpeza passa a ser feita pela guarda.
- `bsdtar -a -c -f <temporario> -C <pasta capturada> <itens capturados>`, sem
  mudar a lista de formatos nem a proteção contra caminhos absolutos/`..`.
- Se não for possível criar ou nomear o temporário: avisar, sem iniciar o
  processo, sem tocar no destino.

### Publicação atômica

- Após `finished` com `NormalExit` e código 0, chamar
  `renameat2(AT_FDCWD, temporario, AT_FDCWD, final, RENAME_NOREPLACE)`.
  Salvar `errno` imediatamente; não chamar Qt antes disso.
- `EEXIST`: aviso exato de colisão acima. Nada é publicado com outro nome;
  arquivo preexistente permanece byte a byte; temporário segue a limpeza
  normal.
- Outro `errno` de falha de publicação: status
  `Não foi possível publicar o pacote: <descrição do erro>`. Destino
  preservado; temporário limpo conforme a guarda.
- `EINVAL`, `ENOSYS`, `EOPNOTSUPP` ou libc sem `renameat2`: sistema de
  arquivos/kernel sem suporte à publicação segura; encerrar com erro claro,
  preservar o destino e **não** tentar `rename()` de fallback.
- A checagem prévia do nome é aviso rápido; a garantia contra corrida é a
  recusa atômica do `RENAME_NOREPLACE`.

### Cancelamento, falha e fechamento da aba

- `QProgressDialog` não modal, `setRange(0, 0)`, `setMinimumDuration(0)`,
  `setAutoClose(false)`, botão `Cancelar`. O `canceled` marca o estado e chama
  `QProcess::kill()`; o processamento da UI continua livre.
- Reaproveitar a guarda `destroyed` da extração: ao fechar a aba, matar o
  processo e `waitForFinished(2000)`. Se confirmado parado, remover o
  temporário; se expirar e o processo ainda puder estar ativo, marcar
  `keepScratch` e preservar o temporário. `finished`/`errorOccurred` não podem
  apagar arquivo em uso; status informa o caminho preservado.
- Status da operação: `Compactando…` durante, `Criado: <nome>` no sucesso,
  `Compactação cancelada` no cancelamento e a mensagem de erro do `bsdtar`
  nas falhas do backend. `runBsdtar()` ganha um parâmetro de modo com valor
  padrão de extração para escolher os textos e o rótulo do diálogo, sem
  duplicar a função.

## Verificação

- Release: `cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release
  -DBUILD_TESTING=ON && cmake --build build-release -j4`, zero `warning:`;
  `QT_QPA_PLATFORM=offscreen timeout ... ctest --test-dir build-release -V`
  com os 6 alvos atuais verdes.
- `bsdtar` falso no `PATH` (`installFakeBsdtar()`), modos `ok/fail/slow` e
  um modo controlado que cria o destino enquanto o processo está rodando.
- Casos obrigatórios em `tests/filetab_test.cpp`, com pasta descartável:
  1. **Colisão antes de iniciar:** arquivo com bytes conhecidos, aviso exato,
     `bsdtar` nunca chamado, bytes idênticos, nenhum pacote com outro nome.
  2. **Colisão durante a compactação:** destino criado enquanto `bsdtar`
     roda; publicação falha, bytes do arquivo preexistente idênticos e
     nenhum pacote com outro nome.
  3. **Sucesso:** ZIP e TAR.ZST publicados como arquivo regular
     (`isFile() && !isSymLink()`), temporário removido, extração do pacote
     gerado com o `bsdtar` real e conteúdo conferido (ida e volta).
  4. **Cancelamento:** botão `Cancelar` no fake lento; sem pacote, temporário
     removido, status de cancelamento.
  5. **Falha do backend:** fake `fail`; sem pacote e temporário removido.
  6. **Fechamento da aba:** com término confirmado, temporário removido; com
     hook de timeout, temporário preservado — espelhando os testes da
     extração.
- Em todos os casos, comparar o inventário da pasta antes e depois (ignorando
  apenas o temporário) para provar que nada foi publicado com outro nome.
- Registrar em `docs/superpowers/validation/` o que foi automatizado e o que
  dependeria de validação manual no desktop.

## Pendente para o implementador

- Escolher a menor forma de acrescentar o modo de compactação a
  `runBsdtar()` sem mudar assinaturas chamadas pela extração.
- Ajustar o fake `bsdtar` para expor o caminho do destino e criar o arquivo
  em meio à execução no teste de corrida.
- Confirmar que o `bsdtar` do ambiente suporta escrita de `.zip` e `.tar.zst`
  antes de usar o backend real no teste de ida e volta; se algum formato não
  estiver disponível, registrar a limitação em vez de fingir cobertura.
- Documentar no relatório da branch as decisões acima e qualquer pendência
  de validação manual.
