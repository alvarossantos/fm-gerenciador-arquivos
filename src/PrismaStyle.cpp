#include "PrismaStyle.h"

#include <QEasingCurve>

#include <cmath>
#include <QFontMetrics>

namespace PrismaStyle {

namespace {

QColor mix(const QColor &a, const QColor &b, qreal t)
{
    return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t,
                            a.greenF() + (b.greenF() - a.greenF()) * t,
                            a.blueF() + (b.blueF() - a.blueF()) * t,
                            a.alphaF() + (b.alphaF() - a.alphaF()) * t);
}

qreal linearize(qreal channel)
{
    return channel <= 0.03928 ? channel / 12.92
                              : std::pow((channel + 0.055) / 1.055, 2.4);
}

qreal luminance(const QColor &c)
{
    return 0.2126 * linearize(c.redF()) + 0.7152 * linearize(c.greenF())
           + 0.0722 * linearize(c.blueF());
}

} // namespace

int radiusControl()
{
    return 8;
}

int radiusMenuItem()
{
    return 6;
}

int buttonMinHeight()
{
    return 32;
}

int menuItemPaddingVertical()
{
    return 6;
}

int menuItemPaddingHorizontal()
{
    return 22;
}

int durationHover()
{
    return 120;
}

int durationHoverOut()
{
    return 100;
}

int durationFolder()
{
    return 140;
}

QEasingCurve easingEnter()
{
    QEasingCurve c(QEasingCurve::OutCubic);
    return c;
}

QEasingCurve easingExit()
{
    QEasingCurve c(QEasingCurve::InCubic);
    return c;
}

Colors colorsFor(const QPalette &palette)
{
    const QColor base = palette.color(QPalette::Window);
    const QColor text = palette.color(QPalette::WindowText);
    const QColor highlight = palette.color(QPalette::Highlight);
    const QColor onHighlight = palette.color(QPalette::HighlightedText);
    // Superfície de realce: um passo acima do fundo, sempre visível em claro
    // e escuro. AlternateBase costuma ser essa "camada" nas paletas do Qt.
    QColor layer = palette.color(QPalette::AlternateBase);
    if (!layer.isValid() || contrastRatio(layer, base) < 1.12)
        layer = mix(base, text, 0.10);

    Colors c;
    c.surface = base;
    c.hover = layer;
    c.active = highlight;
    c.activeText = (contrastRatio(onHighlight, highlight) >= 3.0) ? onHighlight
                                                                : (luminance(highlight) < 0.5 ? QColor(255, 255, 255)
                                                                                               : QColor(0, 0, 0));
    c.focus = highlight;
    c.pressed = mix(layer, highlight, 0.22);
    QColor disabled = text;
    disabled.setAlphaF(0.4);
    c.disabledText = disabled;
    return c;
}

qreal contrastRatio(const QColor &a, const QColor &b)
{
    const qreal la = luminance(a);
    const qreal lb = luminance(b);
    const qreal hi = std::max(la, lb);
    const qreal lo = std::min(la, lb);
    return (hi + 0.05) / (lo + 0.05);
}

QString controlsStyleSheet(const QPalette &palette, bool scoped)
{
    const Colors c = colorsFor(palette);
    const QString scope = scoped ? QStringLiteral("QToolBar#navigationToolbar ")
                                 : QStringLiteral("QToolBar ");
    // Nos modos Shell/Prisma o QSS global já cuida de listas e abas; aqui só
    // a barra e os menus, que são o escopo deste trabalho.
    const QString qss = QStringLiteral(
        "%1QToolButton { border-radius: %2px; padding: 5px; min-height: %3px; }"
        "%1QToolButton:hover { background: %4; }"
        "%1QToolButton:pressed { background: %5; }"
        "%1QToolButton:checked { background: %6; color: %7; }"
        "%1QToolButton:focus { border: 2px solid %8; }"
        "QMenu { background: %9; border: 1px solid %10; border-radius: %2px; padding: 4px; }"
        "QMenu::item { padding: %11px %12px; border-radius: %13px; }"
        "QMenu::item:disabled { color: %14; background: transparent; }"
        "QMenu::separator { background: %10; height: 1px; margin: 3px 2px; }")
        .arg(scope,
             QString::number(radiusControl()),
             QString::number(buttonMinHeight()),
             c.hover.name(QColor::HexArgb),
             c.pressed.name(QColor::HexArgb),
             c.active.name(QColor::HexArgb),
             c.activeText.name(QColor::HexArgb),
             c.focus.name(QColor::HexArgb),
             c.surface.name(QColor::HexArgb),
             palette.color(QPalette::Mid).name(QColor::HexArgb),
             QString::number(menuItemPaddingVertical()),
             QString::number(menuItemPaddingHorizontal()),
             QString::number(radiusMenuItem()),
             c.disabledText.name(QColor::HexArgb));
    return qss;
}

} // namespace PrismaStyle