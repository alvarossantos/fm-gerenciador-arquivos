#pragma once

class QMenu;

// Popups de QMenu com fundo translúcido e sem moldura nativa, para que o
// border-radius do QSS desenhe os cantos de verdade.
namespace PrismaMenu {

void apply(QMenu *menu);

} // namespace PrismaMenu
