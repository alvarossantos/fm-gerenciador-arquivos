#pragma once

#include <QSettings>
#include <QString>

#include <memory>

// Identidade única do aplicativo. Manter a criação de QSettings em um só
// lugar evita que algum consumidor derive o perfil de applicationName() e
// provoque uma "migração invisível" ao renomear o binário.
namespace AppSettings {

inline QString organization()
{
    return QStringLiteral("prisma");
}

inline QString application()
{
    return QStringLiteral("prisma");
}

inline std::unique_ptr<QSettings> create()
{
    return std::make_unique<QSettings>(organization(), application());
}

inline QSettings *createChild(QObject *parent)
{
    return new QSettings(organization(), application(), parent);
}

// PRISMA_* prevalece sobre o alias legado FM_*; vazio conta como ausente.
inline QString themeFileFromEnvironment()
{
    const QString preferred = qEnvironmentVariable("PRISMA_THEME_FILE");
    return preferred.isEmpty() ? qEnvironmentVariable("FM_THEME_FILE") : preferred;
}

inline QString themeModeFromEnvironment(const QString &fallback)
{
    const QString preferred = qEnvironmentVariable("PRISMA_THEME_MODE");
    if (!preferred.isEmpty())
        return preferred;
    const QString legacy = qEnvironmentVariable("FM_THEME_MODE");
    return legacy.isEmpty() ? fallback : legacy;
}

} // namespace AppSettings
