#pragma once

#include <QIcon>
#include <QString>

// Ícones próprios do Prisma: SVGs monocromáticos embutidos no QRC e tingidos
// com a cor de texto da paleta ativa (ButtonText / Disabled ButtonText).
namespace PrismaIcons {

QIcon icon(const QString &name);
void clearCache();

} // namespace PrismaIcons
