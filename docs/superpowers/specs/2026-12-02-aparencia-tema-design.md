# Design — Aparência → Tema (Prisma)

## Intenção

Substituir o comportamento atual de tema único (JSON da shell, com fallback para a paleta padrão do Qt) por um seletor **Aparência → Tema** com três modos: **Seguir o sistema**, **Seguir tema da shell** e **Paleta do Prisma**. O objetivo é respeitar a preferência do ambiente gráfico quando ela existe, continuar acompanhando paletas exportadas por qualquer shell por JSON, e oferecer paletas estáticas sem depender de wallpaper.

O nome público do modo dinâmico é **“Seguir tema da shell”**. O iNiR/iRiS é uma **fonte compatível**, não um caminho fixo: qualquer shell pode exportar um JSON no formato documentado e o Prisma acompanha mudanças em tempo real.

## Objetivos

- **Seguir o sistema:** integração nativa do Qt no KDE Plasma (paleta e esquema de cores do ambiente); no GNOME, acompanhar claro/escuro pelo que a integração da plataforma expõe ao Qt. A cor de destaque é preservada quando já vier na paleta nativa. Consulta direta ao portal XDG via Qt DBus fica para etapa posterior. Fallback para a paleta padrão do Qt quando nada disso estiver disponível. Validar KDE Plasma e GNOME separadamente.
- **Seguir tema da shell:** fonte JSON configurável, independente da shell. Preservar `--theme-file`, `FM_THEME_FILE` e a chave `QSettings` existente `theme/file`. Documentar o formato aceito. Acompanhar mudanças com o app aberto e manter a última paleta válida enquanto o JSON é regravado.
- **Paleta do Prisma:** catálogo inicial com as duas paletas capturadas a partir das definições originais **e** os presets fixos disponíveis nessas definições (Angel, Catppuccin Mocha/Latte, Nord, Tokyo Night, Gruvbox). Manter importação de JSON estático. A escolha permanece ativa até o usuário trocar de tema.
- Identificar presets fixos (definição de cores própria) e presets dinâmicos (derivados do papel de parede, como Adaptive e Lume). Neste recorte, usar **as cores dos presets**; diferenciar uma paleta capturada da opção de seguir o iRiS ao vivo.
- Trocar de tema com o app aberto, inclusive em **Recentes com seleção e rolagem ativas**, preservando ambas.
- Lançador portátil: `Exec=fm %f`, `TryExec=fm`, sem caminhos absolutos de usuário.
- Persistir o modo escolhido e a fonte configurada entre execuções.

## Não-objetivos

- Vidro, blur, fontes e fundos (ficam para um recorte posterior).
- Alterar o nome público **Prisma**, o executável/comando `fm`, a abertura de pasta por argumento, `--theme-file`, `FM_THEME_FILE` ou as chaves de `QSettings` existentes.
- Alterar favoritos, recentes ou preferências de interface já persistidas.
- Lixeira e preferência de abertura padrão (Issue #9 continua aberta para esses itens).
- Gerar cores a partir do papel de parede dentro do Prisma; o recorte consome cores já exportadas.

## Anti-objetivos

- Reaplicar a paleta antiga depois de uma troca de modo (o modo anterior deve ser desativado).
- Reconstruir a lista de Recentes ao trocar tema — isso perderia seleção e rolagem, já corrigidas no commit `1c39c95`.
- Trocar `QStyle` para implementar modos; o Fusion atual já respeita integralmente `QPalette`.
- Fixar o caminho do iNiR/iRiS no lançador ou no código como fonte obrigatória.

## Restrições

- Branch base: `origin/main` em `81bbe52` (PRs #27 e #28 mesclados).
- Qt 6.12.1, C++17, Linux. Sem nova dependência de biblioteca.
- Estilo Fusion mantido; a aplicação de tema continua sendo `QPalette` + stylesheet via `ThemeManager`.
- Formato de JSON aceito: objeto com chaves de cores em snake_case (`surface`, `primary`, `on_surface`, `surface_container_high`, `app_accent`, …), opcionalmente aninhado em `colors` e com variantes por `light`/`dark`. Chaves normalizadas como em `ThemeManager::norm()` (`_` e `-` removidos, minúsculas).
- Ordem de precedência: `--theme-file` > `FM_THEME_FILE` > `QSettings theme/file` > padrão. Se `--theme-file` **ou** `FM_THEME_FILE` for informado, a execução **começa em “Seguir tema da shell”** e monitors o JSON. O modo salvo permanece intacto para a próxima execução sem override.
- **Decisão do solicitante:** catálogo inicial = duas paletas capturadas (`~/.local/state/quickshell/user/generated/app-palette.json`, primário `#cc925c`; `docs/superpowers/validation/capturas/paleta-trocada.json`, primário `#7fd1c1`, acento `#ca8aba`) + presets fixos Angel, Catppuccin Mocha, Catppuccin Latte, Nord, Tokyo Night e Gruvbox. A spec deve indicar quais presets das capturas ainda faltam e quais dependem do papel de parede.

## Abordagens consideradas

**A — escolhida pelo solicitante:** estender `ThemeManager` com os modos Sistema, Shell e Prisma, mantendo um único ponto de aplicação da paleta (`applyPalette()`). O modo ativo-Controla qual fonte está ligada; trocar de modo desliga o watcher anterior antes de aplicar a nova paleta. Vantagem: a paleta chega a todos os widgets por `QPalette`, e o `eventFilter` de Recentes reage a `QEvent::PaletteChange` atualizando só a cor dos itens indisponíveis, sem reconstruir a lista — seleção e rolagem permanecem. Custo: `ThemeManager` passa a ter estado de modo e precisa de testes explícitos de desativação.

**B — rejeitada:** um manager por modo. Multiplica watchers e cria janela em que duas fontes aplicam paleta concorrentemente, com risco de a paleta antiga sobrescrever a nova em Recentes.

**C — rejeitada:** trocar `QStyle` por modo. KDE Plasma e GNOME não são selecionáveis via `QStyleFactory`; Fusion + `QPalette` já atende ao recorte.

## Decisões de implementação

### Modo: Seguir o sistema

- **Decisão do solicitante:** neste recorte, acompanhar **somente claro/escuro** pela integração do Qt (`QGuiApplication::styleHints()->colorScheme()` e mudanças de esquema via `QEvent::ThemeChange` / sinal de `QStyleHints`). A cor de destaque é preservada **quando já vier na paleta nativa**; consulta direta ao portal XDG via Qt DBus fica para etapa posterior.
- KDE Plasma e GNOME são validados **separadamente**, com o que cada integração expõe ao Qt.
- Não inscrever watcher de arquivo neste modo.
- Fallback: paleta padrão do Qt (`m_basePalette`) quando o ambiente não fornecer esquema.

### Modo: Seguir tema da shell

- Fonte configurável por caminho de arquivo; os mecanismos existentes continuam válidos: `--theme-file`, `FM_THEME_FILE`, `QSettings theme/file`.
- Manter `QFileSystemWatcher` no arquivo **e** no diretório (regrav atômica troca o inode), com debounce de 150 ms, como hoje.
- Se o arquivo estiver ausente ou inválido durante a regravação, **não** aplicar fallback: preservar a última paleta válida já aplicada. Só aplicar o padrão se nunca houve uma paleta válida na sessão.
- Documentar o formato aceito em `README.md` para que qualquer shell possa exportar uma paleta compatível, citando `app-palette.json` do iNiR/iRiS como exemplo sem fixar o caminho.
- Ao sair deste modo, remover o watcher e cancelar o debounce pendente.

### Modo: Paleta do Prisma

- **Decisão do solicitante:** catálogo inicial = duas paletas capturadas + presets fixos **Angel, Catppuccin Mocha, Catppuccin Latte, Nord, Tokyo Night e Gruvbox**, lidos das definições originais (`modules/common/ThemePresets.qml` do iNiR/iRiS). Manter importação de JSON estático.
- Presets classificados como:
  - **Fixos (embarcados):** Angel, Catppuccin Mocha, Catppuccin Latte, Nord, Tokyo Night, Gruvbox — cada um com cores próprias em `ThemePresets.qml`.
  - **Fixos ainda não embarcados (documentar como pendentes):** os demais presets com cores próprias em `ThemePresets.qml` (Angel Light, Regalia, Regalia Ivory, Iris Ink, Material Black, Kanagawa, Kanagawa Dragon, Samurai, Sakura, Zen Garden, Everforest, Ayu, Catppuccin Macchiato, Matrix, One Dark, Gruvbox Dark, Crush Charm, Catppuccin Frappe, Dracula, Solarized Dark, Monokai Pro, Rose Pine, Synthwave84, Nightowl, Cobalt2, GitHub Dark, Vercel, Zenburn, Mercury, Flexoki, Cursor, Material Ocean, Palenight, Osaka Jade, Monokai, Vesper, Orng, Lucent Orng, Fields of the Shire, Fields of the Shire Light, Vitesse Dark, Vitesse Light).
  - **Dinâmicos (não embarcados):** `Auto (Wallpaper)` e os modos derivados do papel de parede (Adaptive/Lume no iNiR/iRiS). Não são paletas fixas; neste recorte entram só como referência documental, diferenciando “paleta capturada” de “seguir o iRiS ao vivo”.
- A paleta escolhida fica ativa até outra escolha; nenhum watcher ligado.
- Ao importar JSON, validar com o mesmo parser e reportar falha sem trocar a paleta atual.

### Interface e persistência

- Entrada em **Aparência → Tema** com os três modos, opção de arquivo no modo Shell e lista/import no modo Prisma.
- `UiPreferences` ganha campo de modo de tema, persistido junto das preferências existentes; a chave `theme/file` continua independente e preservada.
- **Decisão do implementador (revisor):** na primeira execução, sem preferência salva, o modo é **Seguir o sistema**, com fallback para a paleta padrão do Qt.
- **Decisão do implementador (revisor):** o JSON importado no modo Prisma sobrevive ao reinício — seu caminho vai em campo próprio de `UiPreferences`, reaproveitando o mesmo parser.
- **Decisão do solicitante (precedência):** `--theme-file` tem prioridade sobre `FM_THEME_FILE`. Se qualquer um dos dois for informado, a execução **começa em “Seguir tema da shell”** e monitors o JSON; o modo salvo permanece intacto para a próxima execução, sem override. Ao trocar de modo na interface, a fonte anterior é desativada (watcher removido, debounce cancelado).
- `MainWindow` repassa a preferência ao `ThemeManager` ao iniciar e ao trocar; `newWindowRequested` continua repassando `--theme-file` quando aplicável.
- **Decisão do implementador (revisor):** nenhum caminho fixo de shell (`~/.local/state/quickshell/.../app-palette.json`) permanece como fonte padrão; a precedência termina na paleta padrão do Qt. O iNiR/iRiS entra como exemplo documentado e fonte compatível, nunca como caminho obrigatório.
- Lançador: em `packaging/fm.desktop`, `Name=Prisma`, `Exec=fm %f`, `TryExec=fm`, sem caminhos de usuário.

### Recentes e troca de tema

- `ThemeManager` nunca reconstrói modelos ou listas; apenas aplica `QPalette`/stylesheet.
- `FileTab::eventFilter` trata `QEvent::PaletteChange` em `m_recentesList` atualizando somente a cor dos itens indisponíveis — sem `clear()`/`rebuildRecentes()`.
- Teste de aceite: com 50 entradas, seleção em um item e rolagem em posição > 0, trocar o modo de tema e confirmar que seleção, rolagem e cor do item indisponível acompanham a paleta.

## Validação

### Automatizada (CTest)

- `theme_manager_test`: modo System com esquema claro/escuro simulado; modo Shell com JSON válido, regravação inválida preservando última paleta, troca de modo desligando watcher; modo Prisma com as duas paletas e import.
- `mainwindow_test`: títulos `Início — Prisma`, `Recentes — Prisma` e `<caminho> — Prisma`; preferência de modo persistida; `fm <caminho>` abre o destino.
- `recentes` em `mainwindow_test`: troca de tema com seleção/rolagem ativas (conforme acima).
- Build Release, CTest completo e `git diff --check`.

### Sessões reais (separar resultados no PR)

- **iRiS/iNiR:** JSON real exportado pela shell, troca de wallpaper/preset com o Prisma aberto, atualização em tempo real, última paleta preservada durante regravação.
- **KDE Plasma:** integração nativa do Qt, claro/escuro, cor de destaque quando já vier na paleta nativa, fallback.
- **GNOME:** claro/escuro pelo que a integração da plataforma expõe ao Qt, fallback. Cor de destaque via portal XDG fica pendente para etapa posterior.
- Cada ambiente será marcado como **verificado** ou **pendente** no PR, com o que foi observado; não vou afirmar validação em sessão que não foi executada.

## Decisões do solicitante registradas

- Abordagem **A**: um `ThemeManager` com modos Sistema, Shell e Prisma e único ponto de aplicação da paleta.
- **Paleta do Prisma:** duas paletas capturadas + presets fixos (Angel, Catppuccin Mocha/Latte, Nord, Tokyo Night, Gruvbox), com importação de JSON estático; catálogo inicial com pendências documentadas.
- **Seguir o sistema:** só claro/escuro neste recorte; destaque preservado quando vier na paleta nativa; portal XDG via Qt DBus para depois; KDE e GNOME validados separadamente.
- **Precedência:** `--theme-file` > `FM_THEME_FILE`; qualquer um força o modo Shell nesta execução e monitors o JSON; modo salvo preservado para a próxima execução; trocar de modo desativa a fonte anterior.
- **Seguir tema da shell:** aceita qualquer JSON compatível; iNiR/iRiS é exemplo, sem caminho fixo nem dependência de shell específica no lançador.
