# Lixeira na lateral do Prisma · Issue #9

Proposta para `feat/lixeira`, baseada em `origin/main` no commit `81bbe52`.

## Interface

- **Lixeira** aparece na lateral dos três presets. Abre na aba atual pela rota `fm://lixeira`, com breadcrumb, título **Lixeira — Prisma**, Voltar e Avançar.
- A lista mostra nome, pasta de origem e data da exclusão. O breadcrumb e o menu indicam a rota virtual, e ações como Colar e Nova pasta ficam indisponíveis.
- **Restaurar** devolve o item à pasta de origem. Se o destino estiver ocupado ou a pasta de origem estiver indisponível, a operação apresenta o motivo e mantém o item na Lixeira.
- A primeira entrega cobre a lixeira pessoal. O suporte às lixeiras de outros volumes fica para um recorte próprio. A interface identifica o alcance da lista. Esvaziar, exclusão definitiva pela página e preferência de abertura ficam para etapas posteriores.

## Leitura e restauração

- Continue usando `QFile::moveToTrash()` para enviar itens. Para a página, leia o diretório `Trash` sob `QStandardPaths::GenericDataLocation`. Emparelhe `files/<identificador>` com `info/<identificador>.trashinfo`.
- Use `Path` para o destino original e `DeletionDate` para a data. Decodifique os escapes percentuais conforme a especificação freedesktop. Resolva caminhos relativos a partir do diretório que contém a lixeira pessoal e recuse componentes `..`. Um item com metadado ausente ou inválido fica indisponível para restauração.
- Execute leitura e restauração fora da thread da interface. Trate o item da lixeira como entrada do sistema de arquivos, incluindo links simbólicos, sem seguir o destino do link.
- Publique a restauração sem sobrescrita usando a primitiva de renomeação já usada pelo projeto. Colisão, falha de acesso ou mudança de volume mantém o item e o metadado na Lixeira. Remova o `.trashinfo` após mover o item com sucesso. Se só a limpeza do metadado falhar, informe que o item foi restaurado.
- Atualize a lista ao entrar na rota, após enviar um item para a Lixeira e após a restauração. Preserve o histórico das demais rotas.

Referências: [Freedesktop Trash Specification](https://specifications.freedesktop.org/trash/1.0/) e [QFile::moveToTrash](https://doc.qt.io/qt-6/qfile.html#moveToTrash-1).

## Aceite

- Use pastas descartáveis e `XDG_DATA_HOME` isolado em todos os testes. Envie um item com Qt e confirme que a página lê o par real gravado pelo backend, inclusive nomes com acentos e espaços.
- Restaure arquivo, pasta e link simbólico. Compare o conteúdo e confirme que o metadado só some após o sucesso.
- Valide colisão com um arquivo ou link no destino, pasta original ausente, metadado inválido, e mudança de volume. Confirme a preservação do item e do destino existente em todos esses casos.
- Exercite mouse, teclado, Voltar e Avançar nos três presets, além do bloqueio de ações de pasta na rota virtual.
- Rode os testes direcionados, a suíte CTest Release e `git diff --check`. Use `Refs #9` no PR. A preferência de abertura segue na Issue.
