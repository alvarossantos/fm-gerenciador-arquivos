# Design — Recentes (Issue #9)

## Intenção

Uma entrada **Recentes** na lateral, visível nos três presets (avançada, equilibrada, compacta), que lista os caminhos abertos pelo próprio fm. A página aparece na aba atual (sem nova janela) com ações Voltar e Avançar; a barra de título mostra “Recentes”.

A abordagem escolhida é **A — lista plana por data**, confirmada com mockup lado a lado contra B (grupos Hoje/Ontem/Anteriores) em janela estreita de 280 px com a paleta ativa do iNiR. Em A, nome e pasta ficam na mesma linha mesmo com truncamento; em B, o caminho indisponível desloca para abaixo do nome e os cabeçalhos de grupo ocupam linhas extras.

## Objetivos

- Entrada **Recentes** na lateral nos três presets, entre ★ Favoritos e Locais.
- Página na aba atual com botões Voltar/Avançar e título “Recentes”.
- **Registro:** Abrir, Abrir com… e Escolher executável… adicionam o caminho ao histórico. Cada caminho ocorre no máximo uma vez; reabrir move a entrada para o topo (mais recente primeiro).
- Limite de **100 arquivos locais**; ao exceder, remove a entrada mais antiga.
- Item indisponível (caminho que não existe mais) permanece na lista, marcado na própria linha (ex.: “indisponível”), sem bloquear abertura de outros itens.
- Caminho completo acessível também por teclado (tooltip/foco na linha + atalho de cópia de caminho).
- Página permite **abrir** o item e **copiar o caminho**.
- Colar, Nova pasta e Subir indisponíveis na rota virtual Recentes; Início permanece só com Locais; fluxo `fm <caminho>` explícito intacto.
- **Limpar histórico…** no **rodapé fixo** da página (não no topo). A confirmação limpa apenas os registros, não arquivos reais.
- Modelo compartilhado entre abas da mesma janela.
- Persistência em `QSettings` com **lock entre processos** e retorno de falha se o lock não puder ser obtido.

## Não-objetivos

- Lixeira (outro recorte da Issue #9).
- Preferência de abertura padrão (outro recorte da Issue #9).
- Sincronizar histórico entre janelas diferentes ou entre máquinas.
- Ícones externos ou folha de estilo nova; reutilizar controles existentes do projeto.

## Anti-objetivos

- Limpar histórico remove arquivos do disco — limpa só registros.
- Esconder itens indisponíveis da lista — permanecem visíveis, marcados.
- Registro para ações que não abrem caminho (ex.: renomear, copiar área de transferência).

## Restrições

- Branch base: `origin/main` em `e71cba9` (PR #25 mesclado, já contém Início, Favoritos, `FavoritesModel` e `HomeRoute`).
- Qt 6.12.1, glibc 2.44, C++17, Linux. Não adicionar dependência.
- Largura de referência para validação visual: **280 px** (mesma do mockup aprovado), sem rolagem horizontal.
- Modelo compartilhado apenas entre abas da **mesma janela**; janelas independentes não compartilham modelo em memória, mas podem gravar no mesmo `QSettings` com lock.
- Lock entre processos em `QSettings`: se outro processo estiver gravando, aguardar com timeout e retornar falha (não travar a interface).
- Máximo 100 entradas; ordem por data de abertura (mais recente primeiro).

## Abordagens consideradas

**A — escolhida pelo solicitante:** lista plana, uma linha por entrada, nome e pasta na mesma linha, rodapé fixo com “Limpar histórico…”. Vantagem: leitura direta, mesmo com nomes duplicados (`relatorio.pdf` em Documentos e em Downloads/Projetos diferenciam pela pasta). Custo: caminho longo sofre truncamento elipses, mitigado por tooltip/cópia por teclado.

**B — rejeitada:** grupos Hoje / Ontem / Anteriores. Cabeçalhos de grupo consomem linhas verticais em janela estreita; o caminho indisponível cai abaixo do nome, dificultando a leitura; não foi escolhida.

## Decisões de implementação

### Estrutura e modelo

- `RecentesModel` (modelo de lista próprio, não `QFileSystemModel`): uma entrada por caminho, pois os registros vêm de várias pastas. Cada entrada guarda: caminho absoluto, nome, pasta (parte diferenciadora quando nomes se repetem), timestamp da última abertura.
- **Disponibilidade é calculada, não persistida:** só caminho e timestamp são gravados. A disponibilidade (`QFileInfo::exists()`) é reavaliada ao mostrar a lista e ao tentar abrir o item. Assim, um item de volume desmontado volta a ficar disponível quando o volume retornar.
- Ordenação: mais recente primeiro. Reabrir move a entrada para o topo e atualiza o timestamp.
- Máximo 100 entradas; ao adicionar a 101ª, remove a mais antiga (fim da lista).
- Item indisponível (`!QFileInfo::exists()`) marcado na linha com selo/texto “indisponível” e nome com tachado (conforme mockup A). Tentar abrir indisponível informa falha sem remover da lista.

### Registro de abertura

- Registrar ações do usuário: **Abrir** (duplo-clique/Enter), **Abrir com…** e **Escolher executável…**.
- Um item entra na lista **após confirmação de abertura bem-sucedida**, testando os três caminhos:
  - `QDesktopServices::openUrl()` retorna `true`;
  - `QProcess::startDetached()` retorna `true`;
  - `gio launch` termina normalmente com código de saída `0`.
- Se qualquer um dos três for `false` / não-zero, ou o usuário cancelar, a lista fica intacta (sem registro, sem entrada fantasma).
- Caminhos locais apenas (file:// ou caminho local absoluto); remotos/rede não entram no histórico.
- Uma entrada por caminho; reabrir reposiciona no topo, não duplica.
- Persistir em `QSettings` (formato Ini, seção `Recentes/entries`), gravando caminho + timestamp (+ disponibilidade reavaliada no momento da gravação).

### Layout da página (A)

- Lista plana, uma linha por entrada.
- Cada linha: ícone de tipo, **nome** e **pasta** na mesma linha, separados por “·”. Quando nomes se repetem, a parte da pasta que diferencia os arquivos tem destaque na leitura (não esconder a pasta).
- Nome truncado com elipses quando necessário; caminho completo acessível por teclado (foco na linha + atalho de cópia) e tooltip ao passar o mouse.
- Indisponível: nome tachado + selo “indisponível” na linha.
- Rodapé fixo com botão “Limpar histórico…”. Clicar abre confirmação (“Tem certeza que deseja limpar o histórico de Recentes?”); confirmado, apaga todos os registros do modelo e do `QSettings`; cancelado, nada muda.
- Colar, Nova pasta e Subir desabilitados/ocultos na rota Recentes.

### Persistência e concorrência

- `QSettings` com lock entre processos (ex.: `QLockFile` em caminho fixo sob `QStandardPaths::AppConfigLocation`).
- O **mesmo lock cobre toda a operação atômica: reler → aplicar a alteração → gravar**, inclusive ao limpar o histórico. Nada é gravado sem ter lido o estado atual sob lock.
- A espera pelo lock ocorre **fora da thread da interface** (worker/thread de fundo ou `QEventLoop` com timeout, nunca bloqueando a UI).
- Se o lock não puder ser obtido dentro do timeout, a operação falha sem travar a interface: a lista visível é preservada inalterada e a mesma janela consegue tentar gravar novamente em uma nova operação.
- Leitura ao iniciar a aba Recentes; gravação imediata a cada registro novo ou limpeza.
- Modelo compartilhado entre abas da mesma janela via ponteiro compartilhado; cada `FileTab` referencia o mesmo `RecentesModel` da janela.

### Integração na lateral

- Entrada “Recentes” nos três presets, entre ★ Favoritos e Locais.
- Clique substitui o conteúdo da aba atual pela página Recentes (Voltar/Avançar funcionam como navegação normal da aba).
- Barra de título mostra “Recentes”.

## Verificação

- Release: `cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON && cmake --build build-release -j4`, zero `warning:`; `ctest --test-dir build-release -V`.
- Mockup A validado em janela de **280 px**: nome e pasta na mesma linha, os dois `relatorio.pdf` continuam distinguíveis pela pasta, caminho indisponível marcado na linha, **“Limpar histórico…” visível no rodapé enquanto a lista rola** (rodapé fixo, não desaparece com scroll da lista).
- Cenários obrigatórios em pasta descartável:
  1. Abrir arquivo → aparece no topo de Recentes; reabrir o mesmo arquivo → reposiciona no topo, não duplica.
  2. Abrir 101 arquivos distintos → a entrada mais antiga some; total mantido em 100.
  3. Abrir caminho que depois é excluído → permanece na lista, marcado indisponível; abrir outro item funciona normalmente.
  4. Caminho indisponível → tentar abrir informa falha; item não é removido automaticamente.
  5. **Registro após confirmação:** `openUrl()` false / `startDetached()` false / `gio launch` código não-zero, e cancelamento do usuário → lista intacta (sem entrada fantasma).
  6. **Disponibilidade recalculada:** item de volume desmontado aparece indisponível; remontar o volume → item volta a ficar disponível na mesma linha, sem recriar entrada.
  7. Limpar histórico… confirmado → lista vazia e `QSettings` sem entradas; cancelado → inalterado.
  8. Duas abas da mesma janela → modelo compartilhado; registro em uma aparece na outra.
  9. Teclado no item → copiar caminho completo na área de transferência.
  10. **Falha de gravação:** lock indisponível → lista visível preservada; mesma janela consegue gravar novamente em operação subsequente.
- Registrar em `docs/superpowers/validation/` o que foi automatizado e o que depende de desktop real.

## Pendente para o implementador

- Nome da classe do modelo e local exato dos arquivos (`src/RecentesModel.*` ou dentro de `src/FileTab.*`); modelo de lista próprio, já que os registros vêm de várias pastas.
- Atalho de teclado para copiar caminho (ex.: Ctrl+C ou Ctrl+Shift+C na linha selecionada).
- Formato exato do selo “indisponível” (cor/texto) reutilizando a paleta do iNiR já definida no tema ativo.
- Caminho do arquivo de lock para `QSettings`, política de timeout e mecanismo de espera fora da thread da interface.
- Definir o caminho de gravação em `QSettings` (seção `Recentes/entries`) e o comportamento de retry quando o lock falhar.
