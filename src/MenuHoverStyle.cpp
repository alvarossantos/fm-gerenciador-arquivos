#include "MenuHoverStyle.h"

#include "PrismaMotion.h"
#include "PrismaStyle.h"

#include <QAction>
#include <QApplication>
#include <QMenu>
#include <QPainter>
#include <QStyleOptionMenuItem>
#include <QVariantAnimation>

void ensureMenuHoverStyle()
{
    QStyle *appStyle = QApplication::style();
    if (qobject_cast<MenuHoverStyle *>(appStyle))
        return;
    QApplication::setStyle(new MenuHoverStyle(appStyle));
}

MenuHoverStyle::MenuHoverStyle(QStyle *base)
    : QProxyStyle(base)
{
}

double MenuHoverStyle::progress(QMenu *menu, QAction *action) const
{
    return m_progress.value(menu).value(action, 0.0);
}

void MenuHoverStyle::ensureAnimation(QMenu *menu, QAction *action, double target) const
{
    if (!menu || !action || action->isSeparator())
        return;

    auto &animations = m_animations[menu];
    QVariantAnimation *animation = animations.value(action);
    if (animation && animation->endValue().toDouble() == target)
        return; // já animando para o mesmo destino

    if (!PrismaMotion::enabled()) {
        m_progress[menu][action] = target;
        menu->update();
        return;
    }

    // Item ainda não rastreado já começa no destino: um item nunca destacado
    // não deve "apagar" um destaque que não existia.
    const bool known = m_progress.contains(menu) && m_progress[menu].contains(action);
    const double from = known ? m_progress[menu].value(action) : target;
    if (!known || qFuzzyCompare(from, target)) {
        // Sem estado anterior, ou já no destino: grava direto, sem animação.
        m_progress[menu][action] = target;
        menu->update();
        return;
    }
    if (!animation) {
        animation = new QVariantAnimation(const_cast<MenuHoverStyle *>(this));
        animation->setDuration(PrismaStyle::durationHover());
        animation->setEasingCurve(PrismaStyle::easingEnter());
        connect(animation, &QVariantAnimation::valueChanged, this,
                [this, menu, action](const QVariant &value) {
                    m_progress[menu][action] = value.toDouble();
                    menu->update();
                });
        connect(menu, &QObject::destroyed, this, [this, menu] {
            m_progress.remove(menu);
            m_animations.remove(menu);
        });
        animations[action] = animation;
    }

    animation->stop();
    animation->setStartValue(from);
    animation->setEndValue(target);
    animation->start();
}

double MenuHoverStyle::targetFor(const QStyle::ControlElement element,
                                 const QStyleOption *option) const
{
    Q_UNUSED(element)
    const auto *item = qstyleoption_cast<const QStyleOptionMenuItem *>(option);
    if (!item)
        return 0.0;
    return (item->state & QStyle::State_Selected) ? 1.0 : 0.0;
}

void MenuHoverStyle::drawControl(QStyle::ControlElement element,
                                 const QStyleOption *option, QPainter *painter,
                                 const QWidget *widget) const
{
    if (element != QStyle::CE_MenuItem) {
        QProxyStyle::drawControl(element, option, painter, widget);
        return;
    }

    const auto *item = qstyleoption_cast<const QStyleOptionMenuItem *>(option);
    QMenu *menu = widget ? qobject_cast<QMenu *>(const_cast<QWidget *>(widget)) : nullptr;
    if (!item || !menu || item->menuItemType == QStyleOptionMenuItem::Separator) {
        QProxyStyle::drawControl(element, option, painter, widget);
        return;
    }

    // Base desenha ícone, texto, atalho e seta do submenu sem o realce padrão.
    QStyleOptionMenuItem plain(*item);
    plain.state &= ~QStyle::State_Selected;
    QProxyStyle::drawControl(element, &plain, painter, widget);

    QAction *action = menu->actionAt(QPoint(item->rect.left() + 4,
                                           item->rect.center().y()));
    if (!action)
        action = menu->activeAction();

    const double target = targetFor(element, option);
    ensureAnimation(menu, action, target);

    const double progress = qBound(0.0, m_progress.value(menu).value(action, target), 1.0);
    if (progress <= 0.0 || target <= 0.0)
        return;

    const PrismaStyle::Colors colors = PrismaStyle::colorsFor(
        qApp->palette());
    QColor highlight = colors.hover;
    highlight.setAlphaF(0.85 * progress);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(Qt::NoPen);
    painter->setBrush(highlight);
    const QRect r = item->rect.adjusted(2, 1, -2, -1);
    painter->drawRoundedRect(r, PrismaStyle::radiusMenuItem(), PrismaStyle::radiusMenuItem());
    painter->restore();
}