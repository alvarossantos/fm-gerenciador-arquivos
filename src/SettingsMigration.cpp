#include "SettingsMigration.h"

#include "AppSettings.h"

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QSaveFile>
#include <QSettings>

#include <chrono>

namespace SettingsMigration {

#ifdef Q_OS_UNIX

namespace {

QString lockPathFor(const QString &currentFile)
{
    return QFileInfo(currentFile).absolutePath()
           + QStringLiteral("/.settings-migration.lock");
}

Result failed(const QString &message)
{
    return {Status::Failed, message};
}

} // namespace

Paths defaultPaths()
{
    const QSettings legacy(QStringLiteral("fm"), QStringLiteral("fm"));
    const QSettings current(AppSettings::organization(), AppSettings::application());

    Paths paths;
    paths.legacyFile = legacy.fileName();
    paths.currentFile = current.fileName();
    paths.lockFile = lockPathFor(paths.currentFile);
    return paths;
}

Result migrate(const Paths &paths)
{
    if (paths.currentFile.isEmpty() || paths.legacyFile.isEmpty())
        return failed(QStringLiteral("caminho de configuração indefinido"));

    // Perfil novo já existe: é a fonte da verdade, nunca sobrescrever.
    if (QFileInfo::exists(paths.currentFile))
        return {Status::AlreadyCurrent, {}};

    const QFileInfo legacy(paths.legacyFile);
    if (!legacy.exists())
        return {Status::NoLegacy, {}};
    if (!legacy.isFile())
        return failed(QStringLiteral("%1 não é um arquivo regular").arg(paths.legacyFile));

    const QString currentDir = QFileInfo(paths.currentFile).absolutePath();
    if (!QDir().mkpath(currentDir))
        return failed(QStringLiteral("não foi possível criar o diretório %1").arg(currentDir));

    QLockFile lock(paths.lockFile.isEmpty() ? lockPathFor(paths.currentFile) : paths.lockFile);
    lock.setStaleLockTime(std::chrono::milliseconds(30000));
    if (!lock.tryLock(std::chrono::milliseconds(paths.lockTimeoutMs)))
        return failed(QStringLiteral("não foi possível obter o lock de migração em %1; "
                                     "outra instância pode estar migrando a configuração")
                          .arg(lock.fileName()));

    // Outra instância pode ter concluído a migração enquanto esperávamos.
    if (QFileInfo::exists(paths.currentFile))
        return {Status::AlreadyCurrent, {}};

    QFile input(paths.legacyFile);
    if (!input.open(QIODevice::ReadOnly))
        return failed(QStringLiteral("não foi possível ler %1: %2")
                          .arg(paths.legacyFile, input.errorString()));
    const QByteArray data = input.readAll();
    if (input.error() != QFile::NoError)
        return failed(QStringLiteral("falha ao ler %1: %2")
                          .arg(paths.legacyFile, input.errorString()));
    input.close();

    // QSaveFile grava em temporário e só publica com rename após o commit:
    // uma falha de escrita não deixa prisma.conf parcial parecendo migração
    // concluída.
    QSaveFile output(paths.currentFile);
    if (!output.open(QIODevice::WriteOnly))
        return failed(QStringLiteral("não foi possível gravar %1: %2")
                          .arg(paths.currentFile, output.errorString()));
    if (output.write(data) != data.size() || !output.commit())
        return failed(QStringLiteral("falha ao gravar %1: %2")
                          .arg(paths.currentFile, output.errorString()));

    return {Status::Migrated, {}};
}

Result ensureMigrated()
{
    return migrate(defaultPaths());
}

#else // Q_OS_UNIX

Paths defaultPaths()
{
    return {};
}

Result migrate(const Paths &)
{
    // Fora do Unix o QSettings pode usar registro; não há arquivo a copiar.
    return {Status::NoLegacy, {}};
}

Result ensureMigrated()
{
    return migrate(defaultPaths());
}

#endif // Q_OS_UNIX

} // namespace SettingsMigration
