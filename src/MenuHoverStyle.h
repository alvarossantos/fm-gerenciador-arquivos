#pragma once

#include <QHash>
#include <QMenu>
#include <QPointer>
#include <QProxyStyle>
#include <QPropertyAnimation>

// Instala (uma vez) o estilo no aplicativo. Um QSS aplicado por widget cria
// um QStyleSheetStyle por cima do estilo do app, então o proxy precisa estar
// na base da cadeia para continuar desenhando.
void ensureMenuHoverStyle();

// Estilo dos itens de menu: desenha um realce arredondado por cima do item
// (hover ou seleção por teclado) com alfa animado em 120 ms. O item pai de um
// submenu continua destacado enquanto o submenu está aberto, porque o estado
// State_Selected dele permanece ativo.
class MenuHoverStyle : public QProxyStyle
{
    Q_OBJECT

public:
    explicit MenuHoverStyle(QStyle *base = nullptr);

    // Progresso atual do realce (0..1). Exposo para os testes.
    double progress(QMenu *menu, QAction *action) const;

    void drawControl(QStyle::ControlElement element, const QStyleOption *option,
                     QPainter *painter, const QWidget *widget = nullptr) const override;

private:
    double targetFor(const QStyle::ControlElement element, const QStyleOption *option) const;
    void ensureAnimation(QMenu *menu, QAction *action, double target) const;
    mutable QHash<QMenu *, QHash<QAction *, double>> m_progress;
    mutable QHash<QMenu *, QHash<QAction *, QPointer<QVariantAnimation>>> m_animations;
};