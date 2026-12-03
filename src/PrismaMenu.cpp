#include "PrismaMenu.h"

#include <QMenu>

namespace PrismaMenu {

void apply(QMenu *menu)
{
    if (!menu)
        return;

    menu->setAttribute(Qt::WA_TranslucentBackground);
    menu->setWindowFlags(menu->windowFlags() | Qt::FramelessWindowHint
                         | Qt::NoDropShadowWindowHint);

    const QList<QMenu *> submenus =
        menu->findChildren<QMenu *>(QString(), Qt::FindDirectChildrenOnly);
    for (QMenu *submenu : submenus)
        apply(submenu);
}

} // namespace PrismaMenu
