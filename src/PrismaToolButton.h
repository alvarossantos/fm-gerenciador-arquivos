#pragma once

#include <QHash>
#include <QToolButton>

// Botão da barra com estados próprios e animados: hover, pressionado, ativo
// (checked ou menu aberto) e foco de teclado. A pintura é nossa — o QSS cuida
// do resto dos QToolButtons que não foram convertidos.
class PrismaToolButton : public QToolButton
{
    Q_OBJECT
    Q_PROPERTY(double hoverProgress READ hoverProgress WRITE setHoverProgress NOTIFY hoverProgressChanged)
    Q_PROPERTY(double pressProgress READ pressProgress WRITE setPressProgress NOTIFY pressProgressChanged)
    Q_PROPERTY(double activeProgress READ activeProgress WRITE setActiveProgress NOTIFY activeProgressChanged)

public:
    explicit PrismaToolButton(QWidget *parent = nullptr);

    double hoverProgress() const { return m_hover; }
    double pressProgress() const { return m_press; }
    double activeProgress() const { return m_active; }
    void setHoverProgress(double value);
    void setPressProgress(double value);
    void setActiveProgress(double value);

    // Ativo = ação marcada (ou checked) ou menu visível. Persiste sem ponteiro.
    bool isActive() const;

signals:
    void hoverProgressChanged();
    void pressProgressChanged();
    void activeProgressChanged();

protected:
    void paintEvent(QPaintEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    void animate(const QString &property, double target, int durationMs);
    QHash<QByteArray, double> m_targets;
    double propertyRead(const char *name) const { return property(name).toDouble(); }
    void syncActive();
    QColor stateColor() const;
    QTimer *m_syncTimer = nullptr;
    double m_hover = 0.0;
    double m_press = 0.0;
    double m_active = 0.0;
};