# Acabamento visual — validação

Issue: #36 · branch `enhancement/36-acabamento-visual` · base `e73f26d`.

## Como as imagens foram feitas

Ferramenta de captura **fora do repositório** (`/tmp/opencode/prisma-shots`):
compila `MainWindow`/`FileTab` do branch com AUTOMOC, roda em
`QT_QPA_PLATFORM=offscreen` com perfil e casa temporários (nada toca o perfil
real) e grava PNGs dos estados com `QWidget::render`. As cenas de estado usam
`PrismaMotion` desligado para serem determinísticas; a cena `fade` mantém a
animação ligada e captura 7 quadros a cada 35 ms (a transição dura 140 ms).

## Capturas

| Arquivo | Conteúdo |
|---|---|
| `00-barra.png` | barra completa (claro, tema Sistema) |
| `01-hover-arquivos.png` | hover de 120 ms aplicado em «Arquivos» |
| `02-ativo-grade.png` | destaque persistente com «Grade de ícones» ativa |
| `03-menu-visualizacao.png` | menu «Visualização» aberto com itens padronizados |
| `00-submenu-aparencia.png` | submenu «Aparência» (tema + animações) |
| `00-estreita.png` / `escuro-estreita.png` | barra em janela estreita (420 px) |
| `escuro-*.png` | o mesmo conjunto no tema escuro (paleta Shell) |
| `animacao-fade.gif` | fade de 140 ms ao entrar em pasta (7 quadros) |
| `estados-barra.gif` | sequência barra → hover → ativo → menu aberto |

## O que foi verificado em código (CTest 18/18, build Release)

- hover nasce no primeiro quadro e completa em 120 ms; saída em 100 ms
  (`toolbutton_state_test`)
- item pai destacado enquanto o submenu está aberto; teclado realça o mesmo
  item; Esc fecha o menu (`menu_hover_test`)
- fade de 140 ms só na view de arquivos; mesma pasta/busca/zoom não animam;
  navegações rápidas mantêm só o destino; sem efeito quando desligado
  (`folder_transition_test`)
- contraste dos estados ≥ 3:1 (fundo) e ≥ 3:1 para texto sobre o ativo em
  claro e escuro (`prisma_style_test`)
- tokens compartilhados (raio 8/6, altura mínima 32) e gate de movimento
  (`prisma_style_test`)

## O que NÃO foi verificado aqui

- **Sessão gráfica real (Wayland)**: o ambiente do agente não tem display. O
  comportamento é validado em offscreen; a revisão visual em Wayland fica para
  a sessão do usuário, com o pacote instalado.
- Composição real do `QGraphicsOpacityEffect` sobre o compositor (em offscreen
  a renderização é por software).
- Aparência fora dos três temas previstos (outros estilos Qt).