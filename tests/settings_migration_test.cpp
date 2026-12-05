#include "SettingsMigration.h"

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>

#include <chrono>
#include <unistd.h>

using namespace SettingsMigration;

namespace {

QByteArray readAll(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return f.readAll();
}

void writeFile(const QString &path, const QByteArray &content)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        QFAIL("não foi possível escrever o arquivo de teste");
    if (f.write(content) != content.size())
        QFAIL("escrita incompleta");
    f.close();
}

Paths makePaths(const QString &root)
{
    Paths p;
    p.legacyFile = root + "/fm/fm.conf";
    p.currentFile = root + "/prisma/prisma.conf";
    p.lockFile = root + "/prisma/.settings-migration.lock";
    return p;
}

} // namespace

class SettingsMigrationTest : public QObject
{
    Q_OBJECT

private slots:
    void defaultPathsRespectsXdg();
    void cleanInstallIsNoLegacy();
    void migratesLegacyAndPreservesIt();
    void existingCurrentIsNotOverwritten();
    void heldLockFailsWithoutWriting();
    void unwritableDirFailsThenRetrySucceeds();
    void emptyLegacyStillMarksMigration();
};

void SettingsMigrationTest::defaultPathsRespectsXdg()
{
    QTemporaryDir home;
    QVERIFY(home.isValid());

    const QByteArray previous = qgetenv("XDG_CONFIG_HOME");
    const auto restore = qScopeGuard([&previous] {
        if (previous.isNull())
            qunsetenv("XDG_CONFIG_HOME");
        else
            qputenv("XDG_CONFIG_HOME", previous);
    });
    qputenv("XDG_CONFIG_HOME", home.path().toUtf8());

    const Paths paths = defaultPaths();
    QCOMPARE(paths.legacyFile, home.path() + "/fm/fm.conf");
    QCOMPARE(paths.currentFile, home.path() + "/prisma/prisma.conf");
    QCOMPARE(paths.lockFile, home.path() + "/prisma/.settings-migration.lock");
}

void SettingsMigrationTest::cleanInstallIsNoLegacy()
{
    QTemporaryDir home;
    QVERIFY(home.isValid());
    const Paths paths = makePaths(home.path());

    const Result r = migrate(paths);

    QCOMPARE(r.status, Status::NoLegacy);
    QVERIFY(r.ok());
    QVERIFY(!QFileInfo::exists(paths.currentFile));
    QVERIFY(!QFileInfo::exists(paths.lockFile));
    QVERIFY(!QFileInfo::exists(home.path() + "/prisma"));
}

void SettingsMigrationTest::migratesLegacyAndPreservesIt()
{
    QTemporaryDir home;
    QVERIFY(home.isValid());
    QVERIFY(QDir().mkpath(home.path() + "/fm"));

    // Perfil legado realista, gravado pelo próprio QSettings.
    {
        QSettings s(home.path() + "/fm/fm.conf", QSettings::IniFormat);
        s.setValue("favorites/items", QVariantList{"file:///tmp/a", "file:///tmp/b"});
        s.setValue("recentes/items", "file:///docs/x.txt");
        s.setValue("theme/mode", "shell");
        s.setValue("theme/file", "/home/u/paleta.json");
        s.setValue("ui/view", "details");
        s.setValue("theme/prismaPalette", "nord");
        s.sync();
    }
    const QByteArray original = readAll(home.path() + "/fm/fm.conf");
    QVERIFY(!original.isEmpty());

    const Result r = migrate(makePaths(home.path()));

    QCOMPARE(r.status, Status::Migrated);
    QCOMPARE(readAll(home.path() + "/prisma/prisma.conf"), original);
    QCOMPARE(readAll(home.path() + "/fm/fm.conf"), original); // legado intacto

    // As chaves continuam legíveis pelo perfil novo.
    QSettings current(home.path() + "/prisma/prisma.conf", QSettings::IniFormat);
    const QStringList expectedFavorites = QStringList{"file:///tmp/a", "file:///tmp/b"};
    QCOMPARE(current.value("favorites/items").toStringList(), expectedFavorites);
    QCOMPARE(current.value("recentes/items").toString(), QString("file:///docs/x.txt"));
    QCOMPARE(current.value("theme/mode").toString(), QString("shell"));
    QCOMPARE(current.value("theme/file").toString(), QString("/home/u/paleta.json"));
    QCOMPARE(current.value("ui/view").toString(), QString("details"));
    QCOMPARE(current.value("theme/prismaPalette").toString(), QString("nord"));

    // Segunda execução: perfil novo não é tocado.
    const QByteArray afterFirst = readAll(home.path() + "/prisma/prisma.conf");
    const Result second = migrate(makePaths(home.path()));
    QCOMPARE(second.status, Status::AlreadyCurrent);
    QCOMPARE(readAll(home.path() + "/prisma/prisma.conf"), afterFirst);
}

void SettingsMigrationTest::existingCurrentIsNotOverwritten()
{
    QTemporaryDir home;
    QVERIFY(home.isValid());
    QVERIFY(QDir().mkpath(home.path() + "/fm"));
    QVERIFY(QDir().mkpath(home.path() + "/prisma"));
    const QByteArray currentData = QByteArrayLiteral("[theme]\nmode=system\n");
    const QByteArray legacyData = QByteArrayLiteral("[theme]\nmode=shell\nfile=/legado.json\n");
    writeFile(home.path() + "/prisma/prisma.conf", currentData);
    writeFile(home.path() + "/fm/fm.conf", legacyData);

    const Result r = migrate(makePaths(home.path()));

    QCOMPARE(r.status, Status::AlreadyCurrent);
    QCOMPARE(readAll(home.path() + "/prisma/prisma.conf"), currentData);
    QCOMPARE(readAll(home.path() + "/fm/fm.conf"), legacyData);
}

void SettingsMigrationTest::heldLockFailsWithoutWriting()
{
    QTemporaryDir home;
    QVERIFY(home.isValid());
    QVERIFY(QDir().mkpath(home.path() + "/fm"));
    writeFile(home.path() + "/fm/fm.conf", QByteArrayLiteral("[ui]\nview=details\n"));
    QVERIFY(QDir().mkpath(home.path() + "/prisma"));

    QLockFile holder(home.path() + "/prisma/.settings-migration.lock");
    holder.setStaleLockTime(std::chrono::milliseconds(30000));
    QVERIFY2(holder.tryLock(std::chrono::milliseconds(1000)),
             "lock de teste não concedido");

    Paths paths = makePaths(home.path());
    paths.lockTimeoutMs = 50;
    const Result r = migrate(paths);

    QCOMPARE(r.status, Status::Failed);
    QVERIFY(!r.error.isEmpty());
    QVERIFY(!QFileInfo::exists(home.path() + "/prisma/prisma.conf"));
    // Legado intacto.
    QCOMPARE(readAll(home.path() + "/fm/fm.conf"), QByteArrayLiteral("[ui]\nview=details\n"));

    holder.unlock();
}

void SettingsMigrationTest::unwritableDirFailsThenRetrySucceeds()
{
    if (::geteuid() == 0)
        QSKIP("executando como root: chmod não restringe escrita");

    QTemporaryDir home;
    QVERIFY(home.isValid());
    QVERIFY(QDir().mkpath(home.path() + "/fm"));
    writeFile(home.path() + "/fm/fm.conf", QByteArrayLiteral("[ui]\nview=grid\n"));
    QVERIFY(QDir().mkpath(home.path() + "/prisma"));
    QVERIFY(QFile::setPermissions(home.path() + "/prisma",
                                  QFile::ReadOwner | QFile::ExeOwner));

    const Result failedRun = migrate(makePaths(home.path()));
    QCOMPARE(failedRun.status, Status::Failed);
    QVERIFY(!failedRun.error.isEmpty());
    QVERIFY(!QFileInfo::exists(home.path() + "/prisma/prisma.conf"));
    // Nada parcial aceitável no diretório novo.
    const QStringList produced = QDir(home.path() + "/prisma").entryList(QDir::Files);
    QVERIFY2(produced.isEmpty(), qPrintable("arquivos residuais: " + produced.join(", ")));

    QVERIFY(QFile::setPermissions(home.path() + "/prisma",
                                  QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    const Result retry = migrate(makePaths(home.path()));
    QCOMPARE(retry.status, Status::Migrated);
    QCOMPARE(readAll(home.path() + "/prisma/prisma.conf"),
             QByteArrayLiteral("[ui]\nview=grid\n"));
}

void SettingsMigrationTest::emptyLegacyStillMarksMigration()
{
    QTemporaryDir home;
    QVERIFY(home.isValid());
    QVERIFY(QDir().mkpath(home.path() + "/fm"));
    writeFile(home.path() + "/fm/fm.conf", QByteArray());

    const Result r = migrate(makePaths(home.path()));

    QCOMPARE(r.status, Status::Migrated);
    QVERIFY(QFileInfo::exists(home.path() + "/prisma/prisma.conf"));
    QCOMPARE(readAll(home.path() + "/prisma/prisma.conf"), QByteArray());
}

QTEST_GUILESS_MAIN(SettingsMigrationTest)

#include "settings_migration_test.moc"