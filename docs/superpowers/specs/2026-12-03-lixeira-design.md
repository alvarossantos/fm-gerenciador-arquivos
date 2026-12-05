# Lixeira na lateral do Prisma · Issue #9

Proposta para `feat/lixeira`, baseada em `origin/main` no commit `81bbe52`.

Decisões desta rodada: a página **segue o preset** (grade ou lista detalhada, não é
uma página à parte como Recentes); o modelo é **próprio** e entra no lugar do
`QFileSystemModel` enquanto a rota está ativa; a restauração **recria a pasta de
origem** quando ela não existe; o acionamento é **menu de contexto + Enter**.

## Interface

- **Lixeira** aparece na lateral dos três presets, logo abaixo de Recentes, com o
  ícone `user-trash`. Abre na aba atual pela rota `fm://lixeira`, com breadcrumb,
  título **Lixeira — Prisma**, Voltar e Avançar.
- Lista detalhada: colunas **Nome**, **Origem** e **Data de exclusão** (ordenada
  por data, mais recente primeiro). Grade: mesmas informações nas legendas —
  primeira linha origem, segunda data — respeitando os toggles existentes de
  legenda, o zoom, o espaçamento e o preset.
- Nome exibido é o do item original (basename de `Path`), não o identificador
  com sufixo de desambiguação em `Trash/files`.
- Colar, Nova pasta, Novo arquivo, renomear, excluir, compactar/extrair,
  arrastar e soltar e Subir ficam indisponíveis na rota. O campo de caminho da
  toolbar mostra **Lixeira**, e o menu de ordenação fica desabilitado (a ordem
  padrão é por data; clicar no cabeçalho ainda reordena).
- Menu de contexto e Enter: **Restaurar**. Itens com metadado ausente ou
  inválido aparecem com ícone de aviso e ficam indisponíveis, com o motivo na
  barra de status.
- Lista vazia mostra **Lixeira vazia** no lugar das views.
- A primeira entrega cobre a lixeira pessoal. Lixeiras de outros volumes ficam
  para um recorte próprio. Esvaziar, exclusão definitiva pela página,
  preferência de abertura, miniaturas, busca e watcher ficam para etapas
  posteriores.

## Arquitetura

Três peças novas, todas fora da thread da interface no trabalho de I/O:

- **`src/TrashService.{h,cpp}`** — domínio puro e testável. Lê e restaura a
  lixeira pessoal (`QStandardPaths::GenericDataLocation` + `/Trash`), com raiz
  injetável no construtor para testes.

  ```cpp
  struct TrashItem {
      QString id;           // nome em Trash/files
      QString trashedPath;  // Trash/files/<id>
      QString name;         // basename de Path
      QString originDir;    // diretório de Path
      QString originPath;   // Path decodificado
      QDateTime deletedAt;
      bool restorable;
      QString problem;      // motivo quando restorable == false
  };

  enum class RestoreStatus { Ok, MetadataCleanupFailed, Occupied, MissingMetadata, Failed };

  class TrashService {
  public:
      explicit TrashService(const QString &root = defaultTrashRoot());
      QVector<TrashItem> list(QString *error = nullptr) const;
      RestoreStatus restore(const TrashItem &item, QString *detail = nullptr) const;
  };
  ```

- **`src/TrashModel.{h,cpp}`** — `QAbstractTableModel` com três colunas e carga
  assíncrona via `QThreadPool` + contador de geração (resultado antigo é
  descartado). Expõe `IdRole`, `RestorableRole`, `ProblemRole` e as duas roles
  de legenda usadas pelo delegate da grade. `sort()` ordena em memória; padrão
  data decrescente.

- **`FileTab`** — rota `TrashRoute`, `isTrash()` e `isVirtualRoute()` incluindo a
  lixeira. Ao entrar, troca `m_tree`/`m_icons` para o `TrashModel` com root
  inválido; ao sair, devolve `m_proxy` e reaplica o root da pasta. Os pontos que
  hoje usam `m_proxy` diretamente (seleção, menu de contexto, drop, contagem de
  itens) ganham guarda pela rota.

O delegate `GridLegendDelegate` passa a ler `LegendPrimaryRole` e
`LegendSecondaryRole`, com fallback para as colunas 1 e 3; o comportamento do
`QFileSystemModel` não muda.

## Leitura e restauração

- Continue usando `QFile::moveToTrash()` para enviar itens. Para a página,
  emparelhe `files/<identificador>` com `info/<identificador>.trashinfo`.
  Arquivo sem `.trashinfo` vira item indisponível; `.trashinfo` sem arquivo é
  ignorado.
- `Path` é decodificado de percent-encoding em UTF-8. Caminhos relativos são
  resolvidos a partir do diretório que contém a lixeira; componentes `..` são
  recusados. `DeletionDate` é hora local (`yyyy-MM-ddThh:mm:ss`), formatada
  conforme o locale; valor inválido torna o item indisponível.
- Restauração: recria a pasta de origem com `mkpath`, publica com a primitiva
  de renomeação sem sobrescrita já usada pelo projeto
  (`renameat2(RENAME_NOREPLACE)`) e só então remove o `.trashinfo`. Colisão
  (`EEXIST`), volume diferente (`EXDEV`) ou falha de acesso mantêm item e
  metadado e devolvem o motivo. Se só a remoção do metadado falhar, o resultado
  é `MetadataCleanupFailed`: o item foi restaurado e a mensagem diz isso.
- Links simbólicos são movidos sem seguir o destino.
- Atualização: ao entrar na rota, após enviar um item para a Lixeira e após a
  restauração. Histórico das demais rotas é preservado.

## Testes

- `tests/trash_test.cpp` (novo): `XDG_DATA_HOME` isolado definido antes do
  `QApplication`; envia itens reais com `QFile::moveToTrash()` e confere o par
  gravado pelo backend, inclusive acentos, espaços e duplicatas com sufixo.
  Cobre escapes percentuais, `Path` relativo, `..`, `DeletionDate` inválido,
  órfãos dos dois lados, arquivo/pasta/link, colisão, pasta de origem ausente,
  falha de limpeza do metadado (hook) e ordenação.
- `tests/filetab_test.cpp`: entrar/sair da rota devolve o modelo da pasta;
  ações de pasta bloqueadas; menu de contexto e Enter restauram (hook);
  item indisponível não restaura; grade e lista nos três presets.
- `tests/mainwindow_test.cpp`: título **Lixeira — Prisma**, Subir desabilitado,
  campo de caminho e ordenação na rota.
- Hooks no padrão do projeto: raiz da lixeira no `FileTab`, renomeação e
  remoção de metadado no `TrashService`.

## Aceite

- Use pastas descartáveis e `XDG_DATA_HOME` isolado em todos os testes.
- Restaure arquivo, pasta e link simbólico comparando conteúdo e confirmando
  que o metadado só some após o sucesso.
- Valide colisão, pasta original ausente (recriada), metadado inválido e
  mudança de volume.
- Exercite mouse, teclado, Voltar e Avançar nos três presets, além do bloqueio
  das ações de pasta.
- Rode os testes direcionados, a suíte CTest Release e `git diff --check`. Use
  `Refs #9` no PR.

Referências: [Freedesktop Trash Specification](https://specifications.freedesktop.org/trash/1.0/)
e [QFile::moveToTrash](https://doc.qt.io/qt-6/qfile.html#moveToTrash-1).
