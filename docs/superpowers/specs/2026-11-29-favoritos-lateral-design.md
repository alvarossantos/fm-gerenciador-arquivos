# Design: Início só com Locais; favoritos apenas na lateral

## Intenção

Você não quer a grade editável de favoritos na página Início. Quer que o Início mostre
apenas os **Locais**, como no Nautilus, e que as pastas fixadas vivam somente na barra
lateral — com dois caminhos para adicionar: **★ Fixar nos favoritos** no menu da pasta
(no painel de arquivos) e **Adicionar pasta aos favoritos…** no clique direito da lateral.

## Objetivos

- Início: título **Início** + rótulo/grade **Locais**; nada mais.
- Lateral: um único menu de contexto que sempre oferece **Adicionar pasta aos favoritos…**,
  inclusive em espaço vazio, em seções e com a lista de favoritos vazia, nos presets
  Compact, Balanced e Advanced.
- Clique direito num favorito: o mesmo menu acrescenta Abrir, Abrir em nova aba,
  Mover para cima/baixo, Corrigir caminho… e Remover favorito.
- Acesso por teclado preservado: **Menu** / **Shift+F10** na lateral abre o mesmo menu;
  com um favorito selecionado, as ações dele continuam acessíveis.
- Ordem, ações e persistência atuais dos favoritos na lateral permanecem.
- PR #25 e Issue #9 atualizados com este recorte; `Refs #9` mantido no PR.

## Não-objetivos

- Recentes, lixeira e preferência de abertura: continuam pendentes na Issue #9.
- Alterar `FavoritesModel` ou o formato em `fm.conf`.
- Alterar presets, icons, paleta ou o arraste da lateral.
- Novas dependências, injetores ou APIs privadas do Qt.

## Anti-objetivos

- Favoritos de volta no Início (grade, botão ou alça de arraste).
- Botão "+" fixo na lateral.
- Dois menus separados para a lateral.

## Restrições

- C++/Qt 6.12.1, CMake, `fixPathDialogHook` para testar diálogos sem GUI.
- O preset esconde itens da lateral; o menu não pode depender de seção visível.
- PR #25 segue aberto, sem merge sem aprovação explícita.

## Abordagens

1. **Menu único (escolhida)** — `showPlacesContextMenu()` monta um menu que sempre tem
   a ação de adicionar; as ações de item são anexadas quando o clique cai num favorito.
   O diálogo é extraído do antigo `addHomeFavorite()` para um método reutilizável.
   Um único ponto decide o conteúdo; cobre os três presets e a lista vazia.
2. **Dois menus** — manter `execFavoriteMenu()` para favoritos e criar um menu mínimo
   para o restante. Mais próximo do código atual, mas duplica a montagem e pode deixar
   a ação de adicionar ausente em algum clique.
3. **Botão "+" na lateral** — descartado: não é clique direito e cria controle novo.

## Como ficou decidido

- Remover de `FileTab.h/.cpp`: `favoritesLabel`, `m_homeFavorites`, `m_homeAddFavorite`,
  `addHomeFavorite()`, `applyHomeFavoriteOrder()`, `applyHomeFavoriteVisualOrder()`,
  os connects `rowsMoved`/`indexesMoved` da grade, os connects de clique/menu dela,
  o `setTabOrder` e o bloco do `eventFilter` que tratava essa grade e o botão.
- `rebuildHome()` passa a limpar e preencher apenas `m_homeLocations`.
- Extrair o seletor de pastas para `addFavoriteViaDialog()`; ele usa
  `fixPathDialogHook` ou `QFileDialog::getExistingDirectory` e `FavoritesModel::add()`,
  com o mesmo tratamento de duplicata do código atual.
- `showPlacesContextMenu()` e o atalho de teclado chamam a mesma montagem de menu:
  sempre **Adicionar pasta aos favoritos…**; se `FavoriteIndexRole` for válido,
  anexa as ações atuais. `★ Fixar nos favoritos` permanece intacto no menu do painel.
- Testes: remover os que dependem da grade do Início; reescrever
  `homeRebuildsOnModelMutation` para observar a lateral; acrescentar teste que abre
  o menu da lateral vazia nos três presets, adiciona uma pasta via hook e confirma a
  pasta após reabrir o `QSettings`.
- Documentação de validação, descrição da Issue #9 e do PR #25 atualizadas; `Refs #9`.

## Deixado para quem implementar

- Nome exato do método extraído e redação final das descrições de Issue/PR.
- manter `homeLocationsOnlyShowExistingPlaces` e os testes de rota `fm://inicio`.
