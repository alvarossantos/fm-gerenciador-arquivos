#include "PrismaMenu.h"

#include "MenuHoverStyle.h"

#include <QMenu>

namespace PrismaMenu {

void apply(QMenu *menu)
{
    if (!menu)
        return;

    menu->setAttribute(Qt::WA_TranslucentBackground);
    menu->setWindowFlags(menu->windowFlags() | Qt::FramelessWindowHint
                         | Qt::NoDropShadowWindowHint);
    // Realce dos itens animado: estilo na base da cadeia do app (sobrevive ao
    // QSS), não por widget.
    ensureMenuHoverStyle();

    const QList<QMenu *> submenus =
        menu->findChildren<QMenu *>(QString(), Qt::FindDirectChildrenOnly);
    for (QMenu *submenu : submenus)
        apply(submenu);
}

} // namespace PrismaMenu