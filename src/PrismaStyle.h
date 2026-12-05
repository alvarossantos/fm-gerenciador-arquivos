#pragma once

#include <QColor>
#include <QEasingCurve>
#include <QPalette>

// Linguagem visual compartilhada: raio, altura, duração, easing e cores de
// estado derivadas da paleta ativa. Nenhum componente deve inventar valores
// próprios — tudo vem daqui.
namespace PrismaStyle {

// Geometria
int radiusControl();   // 8 px: botões e menus
int radiusMenuItem();  // 6 px: concêntrico com o do menu (8 − padding 2)
int buttonMinHeight(); // 32 px: hit area mínima confortável
int menuItemPaddingVertical();
int menuItemPaddingHorizontal();

// Movimento (ms)
int durationHover();     // 120 ms
int durationHoverOut();  // 100 ms: saída mais curta que a entrada
int durationFolder();    // 140 ms
QEasingCurve easingEnter();
QEasingCurve easingExit();

// Cores de estado derivadas da paleta.
struct Colors {
    QColor hover;      // fundo do hover/realce
    QColor active;     // fundo do estado ativo (checked / menu aberto)
    QColor activeText; // texto/ícone sobre o ativo
    QColor focus;      // contorno de foco de teclado
    QColor pressed;    // fundo do pressionado
    QColor surface;    // fundo da barra/menu
    QColor disabledText;
};

Colors colorsFor(const QPalette &palette);

// Razão de contraste WCAG entre duas cores (1..21). Usada nos testes e para
// escolher texto legível sobre o fundo ativo.
qreal contrastRatio(const QColor &a, const QColor &b);

// QSS base para os controles deste PR. `scoped` restringe por objectName
// (modo Sistema); sem ele, o QSS é global (modos Shell/Prisma).
QString controlsStyleSheet(const QPalette &palette, bool scoped);

} // namespace PrismaStyle