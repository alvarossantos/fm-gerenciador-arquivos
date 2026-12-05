#include "PrismaToolButton.h"

#include "PrismaMotion.h"
#include "PrismaStyle.h"

#include <QAction>
#include <QHideEvent>
#include <QMenu>
#include <QPainter>
#include <QPropertyAnimation>
#include <QShowEvent>
#include <QStyleOptionToolButton>
#include <QTimer>

PrismaToolButton::PrismaToolButton(QWidget *parent)
    : QToolButton(parent)
{
    setFocusPolicy(Qt::StrongFocus);
    setMinimumHeight(PrismaStyle::buttonMinHeight());

    // O estado ativo depende de fatores externos (ação marcada, menu visível),
    // então a sincronização é disparada por sinais e por um poller leve
    // enquanto o botão está visível.
    connect(this, &QAbstractButton::toggled, this, &PrismaToolButton::syncActive);
    m_syncTimer = new QTimer(this);
    m_syncTimer->setInterval(80);
    connect(m_syncTimer, &QTimer::timeout, this, &PrismaToolButton::syncActive);
}

// Getters ficam no header (inline); aqui somente os que precisam de update().

void PrismaToolButton::setHoverProgress(double value)
{
    if (qFuzzyCompare(m_hover, value))
        return;
    m_hover = value;
    emit hoverProgressChanged();
    update();
}

void PrismaToolButton::setPressProgress(double value)
{
    if (qFuzzyCompare(m_press, value))
        return;
    m_press = value;
    emit pressProgressChanged();
    update();
}

void PrismaToolButton::setActiveProgress(double value)
{
    if (qFuzzyCompare(m_active, value))
        return;
    m_active = value;
    emit activeProgressChanged();
    update();
}

bool PrismaToolButton::isActive() const
{
    if (isChecked())
        return true;
    if (QAction *act = defaultAction())
        return act->isChecked();
    return menu() && menu()->isVisible();
}

void PrismaToolButton::animate(const QString &property, double target, int durationMs)
{
    const QByteArray name = property.toUtf8();
    if (!PrismaMotion::enabled()) {
        setProperty(name.constData(), target);
        return;
    }
    // Poller e sinais podem pedir o mesmo destino várias vezes: reiniciar a
    // animação a cada vez faria o valor nunca alcançar o alvo.
    if (m_targets.value(name, -1.0) == target)
        return;
    m_targets.insert(name, target);
    auto *animation = new QPropertyAnimation(this, name.constData(), this);
    animation->setDuration(durationMs);
    animation->setStartValue(propertyRead(name.constData()));
    animation->setEndValue(target);
    animation->setEasingCurve(PrismaStyle::easingEnter());
    animation->start(QAbstractAnimation::DeleteWhenStopped);
}

void PrismaToolButton::syncActive()
{
    const double target = isActive() ? 1.0 : 0.0;
    animate(QStringLiteral("activeProgress"), target, PrismaStyle::durationHover());
}

QColor PrismaToolButton::stateColor() const
{
    const PrismaStyle::Colors c = PrismaStyle::colorsFor(palette());
    const qreal hover = m_hover * (1.0 - m_active * 0.5);
    QColor color = c.surface;
    if (m_hover > 0.0) {
        color = QColor::fromRgbF(color.redF() + (c.hover.redF() - color.redF()) * hover,
                                 color.greenF() + (c.hover.greenF() - color.greenF()) * hover,
                                 color.blueF() + (c.hover.blueF() - color.blueF()) * hover);
    }
    if (m_press > 0.0) {
        color = QColor::fromRgbF(color.redF() + (c.pressed.redF() - color.redF()) * m_press,
                                 color.greenF() + (c.pressed.greenF() - color.greenF()) * m_press,
                                 color.blueF() + (c.pressed.blueF() - color.blueF()) * m_press);
    }
    if (m_active > 0.0) {
        color = QColor::fromRgbF(color.redF() + (c.active.redF() - color.redF()) * m_active,
                                 color.greenF() + (c.active.greenF() - color.greenF()) * m_active,
                                 color.blueF() + (c.active.blueF() - color.blueF()) * m_active);
    }
    return color;
}

void PrismaToolButton::enterEvent(QEnterEvent *event)
{
    QToolButton::enterEvent(event);
    animate(QStringLiteral("hoverProgress"), 1.0, PrismaStyle::durationHover());
}

void PrismaToolButton::leaveEvent(QEvent *event)
{
    QToolButton::leaveEvent(event);
    animate(QStringLiteral("hoverProgress"), 0.0, PrismaStyle::durationHoverOut());
}

void PrismaToolButton::showEvent(QShowEvent *event)
{
    QToolButton::showEvent(event);
    m_syncTimer->start();
    syncActive();
}

void PrismaToolButton::hideEvent(QHideEvent *event)
{
    QToolButton::hideEvent(event);
    m_syncTimer->stop();
}

void PrismaToolButton::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);

    const PrismaStyle::Colors c = PrismaStyle::colorsFor(palette());
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    const QRect r = rect().adjusted(1, 1, -1, -1);
    const QColor background = stateColor();
    if (background.alpha() > 0 && background != c.surface) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(background);
        painter.drawRoundedRect(r, PrismaStyle::radiusControl(), PrismaStyle::radiusControl());
    }

    if (hasFocus()) {
        QPen pen(c.focus);
        pen.setWidth(2);
        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(r.adjusted(1, 1, -1, -1), PrismaStyle::radiusControl(),
                                PrismaStyle::radiusControl());
    }

    QStyleOptionToolButton option;
    initStyleOption(&option);
    option.state &= ~QStyle::State_MouseOver;
    option.state &= ~QStyle::State_On;
    style()->drawControl(QStyle::CE_ToolButtonLabel, &option, &painter, this);
}