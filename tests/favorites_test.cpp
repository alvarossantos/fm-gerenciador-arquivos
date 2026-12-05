#include <QtTest>

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QProcess>
#include <QScopeGuard>
#include "AppSettings.h"


#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThread>

#include <memory>

#include "FavoritesModel.h"

class FavoritesModelTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();

    void addPersistsAndEmitsChanged();
    void addRejectsDuplicateRootAndEmpty();
    void addKeepsUnicodeLabelAndSpacedPath();
    void moveAndReorderPreserveLabels();
    void setPathRejectsDuplicate();
    void setPathKeepsLabelAndPosition();
    void malformedJsonStartsEmpty();
    void isAvailableUsesDirectory();
    void twoLiveModelsPreserveEachOthersAdditions();
    void concurrentProcessesKeepBothAdditions();
    void saveFailureIsReportedAndNotApplied();
    void saveRetriesInSameWindowAfterWriteIsReleased();

private:
    static QSettings settings()
    {
        return QSettings(AppSettings::organization(), AppSettings::application());
    }

    QByteArray m_previousConfig;
    bool m_hadConfig = false;
    QString m_previousPath;
    std::unique_ptr<QTemporaryDir> m_config;
};

void FavoritesModelTest::initTestCase()
{
    m_previousConfig = qgetenv("XDG_CONFIG_HOME");
    m_hadConfig = !m_previousConfig.isNull();
    m_config = std::make_unique<QTemporaryDir>();
    QVERIFY(m_config->isValid());
    m_previousPath = QFileInfo(settings().fileName()).absolutePath();
    QVERIFY(qputenv("XDG_CONFIG_HOME", m_config->path().toUtf8()));
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_config->path());
}

void FavoritesModelTest::cleanupTestCase()
{
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_previousPath);
    if (m_hadConfig)
        qputenv("XDG_CONFIG_HOME", m_previousConfig);
    else
        qunsetenv("XDG_CONFIG_HOME");
}

void FavoritesModelTest::addPersistsAndEmitsChanged()
{
    QSettings s = settings();
    s.remove(QStringLiteral("favorites/items"));
    FavoritesModel model(&s);
    QSignalSpy spy(&model, &FavoritesModel::changed);

    QVERIFY(model.add(QStringLiteral("/tmp/fm-a"), QStringLiteral("A")));
    QVERIFY(model.add(QStringLiteral("/tmp/fm-b"), QStringLiteral("B")));
    QCOMPARE(model.count(), 2);
    QCOMPARE(spy.count(), 2);
    QCOMPARE(model.items().at(0).path, QStringLiteral("/tmp/fm-a"));
    QCOMPARE(model.items().at(0).label, QStringLiteral("A"));
    QCOMPARE(model.items().at(1).path, QStringLiteral("/tmp/fm-b"));
    QCOMPARE(model.items().at(1).label, QStringLiteral("B"));

    FavoritesModel reopened(&s);
    QCOMPARE(reopened.count(), 2);
    QCOMPARE(reopened.items().at(0).path, QStringLiteral("/tmp/fm-a"));
    QCOMPARE(reopened.items().at(1).label, QStringLiteral("B"));
}

void FavoritesModelTest::addRejectsDuplicateRootAndEmpty()
{
    QSettings s = settings();
    s.remove(QStringLiteral("favorites/items"));
    FavoritesModel model(&s);

    QVERIFY(!model.add(QString()));
    QVERIFY(!model.add(QStringLiteral("/")));
    QVERIFY(model.add(QStringLiteral("/tmp/fm-a"), QStringLiteral("A")));
    QVERIFY(!model.add(QStringLiteral("/tmp/fm-a/")));
    QCOMPARE(model.count(), 1);
    QCOMPARE(model.items().first().label, QStringLiteral("A"));
}

void FavoritesModelTest::addKeepsUnicodeLabelAndSpacedPath()
{
    QSettings s = settings();
    s.remove(QStringLiteral("favorites/items"));
    FavoritesModel model(&s);

    QVERIFY(model.add(QStringLiteral("/tmp/área com espaço"), QStringLiteral("Rótulo Ω")));

    FavoritesModel reopened(&s);
    QCOMPARE(reopened.count(), 1);
    QCOMPARE(reopened.items().first().path, QStringLiteral("/tmp/área com espaço"));
    QCOMPARE(reopened.items().first().label, QStringLiteral("Rótulo Ω"));
}

void FavoritesModelTest::moveAndReorderPreserveLabels()
{
    QSettings s = settings();
    s.remove(QStringLiteral("favorites/items"));
    FavoritesModel model(&s);
    QVERIFY(model.add(QStringLiteral("/tmp/fm-a"), QStringLiteral("A")));
    QVERIFY(model.add(QStringLiteral("/tmp/fm-b"), QStringLiteral("B")));
    QVERIFY(model.add(QStringLiteral("/tmp/fm-c"), QStringLiteral("C")));

    QVERIFY(model.move(0, 2));
    QCOMPARE(model.items().at(0).label, QStringLiteral("B"));
    QCOMPARE(model.items().at(1).label, QStringLiteral("C"));
    QCOMPARE(model.items().at(2).label, QStringLiteral("A"));

    QVERIFY(model.reorder({ 2, 0, 1 }));
    QCOMPARE(model.items().at(0).label, QStringLiteral("A"));
    QCOMPARE(model.items().at(1).label, QStringLiteral("B"));
    QCOMPARE(model.items().at(2).label, QStringLiteral("C"));
    QCOMPARE(model.items().at(0).path, QStringLiteral("/tmp/fm-a"));
}

void FavoritesModelTest::setPathRejectsDuplicate()
{
    QSettings s = settings();
    s.remove(QStringLiteral("favorites/items"));
    FavoritesModel model(&s);
    QVERIFY(model.add(QStringLiteral("/tmp/fm-a"), QStringLiteral("A")));
    QVERIFY(model.add(QStringLiteral("/tmp/fm-b"), QStringLiteral("B")));

    QVERIFY(!model.setPath(0, QStringLiteral("/tmp/fm-b")));
    QCOMPARE(model.count(), 2);
    QCOMPARE(model.items().at(0).path, QStringLiteral("/tmp/fm-a"));
    QCOMPARE(model.items().at(1).path, QStringLiteral("/tmp/fm-b"));
}

void FavoritesModelTest::setPathKeepsLabelAndPosition()
{
    QSettings s = settings();
    s.remove(QStringLiteral("favorites/items"));
    QTemporaryDir target;
    QVERIFY(target.isValid());
    FavoritesModel model(&s);
    QVERIFY(model.add(QStringLiteral("/tmp/fm-a"), QStringLiteral("Rótulo fixo")));
    QVERIFY(model.add(QStringLiteral("/tmp/fm-b"), QStringLiteral("B")));

    QVERIFY(model.setPath(0, target.path()));
    QCOMPARE(model.count(), 2);
    QCOMPARE(model.items().at(0).path, QDir::cleanPath(target.path()));
    QCOMPARE(model.items().at(0).label, QStringLiteral("Rótulo fixo"));
    QCOMPARE(model.items().at(1).label, QStringLiteral("B"));
}

void FavoritesModelTest::malformedJsonStartsEmpty()
{
    QSettings s = settings();
    s.setValue(QStringLiteral("favorites/items"), QStringLiteral("{"));
    FavoritesModel model(&s);
    QCOMPARE(model.count(), 0);
}

void FavoritesModelTest::isAvailableUsesDirectory()
{
    QSettings s = settings();
    s.remove(QStringLiteral("favorites/items"));
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    FavoritesModel model(&s);
    QVERIFY(model.add(dir.path()));
    QVERIFY(model.add(dir.path() + QStringLiteral("/nao-existe-xyz")));
    QVERIFY(model.isAvailable(0));
    QVERIFY(!model.isAvailable(1));
}

void FavoritesModelTest::twoLiveModelsPreserveEachOthersAdditions()
{
    QSettings s = settings();
    s.remove(QStringLiteral("favorites/items"));
    FavoritesModel first(&s);
    FavoritesModel second(&s);

    QVERIFY(first.add(QStringLiteral("/tmp/fm-janela-a"), QStringLiteral("A")));
    QVERIFY(second.add(QStringLiteral("/tmp/fm-janela-b"), QStringLiteral("B")));
    QVERIFY(first.add(QStringLiteral("/tmp/fm-janela-c"), QStringLiteral("C")));

    FavoritesModel reopened(&s);
    QCOMPARE(reopened.count(), 3);
    QCOMPARE(reopened.items().at(0).path, QStringLiteral("/tmp/fm-janela-a"));
    QCOMPARE(reopened.items().at(1).path, QStringLiteral("/tmp/fm-janela-b"));
    QCOMPARE(reopened.items().at(2).path, QStringLiteral("/tmp/fm-janela-c"));
}

void FavoritesModelTest::concurrentProcessesKeepBothAdditions()
{
    QSettings s = settings();
    s.remove(QStringLiteral("favorites/items"));
    s.sync();
    QVERIFY(QDir().mkpath(QFileInfo(s.fileName()).absolutePath()));

    const QString a = QStringLiteral("/tmp/fm-proc-a");
    const QString b = QStringLiteral("/tmp/fm-proc-b");
    const QString started = m_config->filePath(QStringLiteral("child-started"));
    const QString done = m_config->filePath(QStringLiteral("child-done"));
    QFile::remove(started);
    QFile::remove(done);

    QLockFile lock(s.fileName() + QStringLiteral(".favorites.lock"));
    lock.setStaleLockTime(30000);
    QVERIFY2(lock.tryLock(5000), "não conseguiu segurar o lock de favoritos");

    QProcess child;
    child.setProgram(QCoreApplication::applicationFilePath());
    child.setArguments({ QStringLiteral("--child-add"), b, QStringLiteral("B"), started, done });
    child.start();
    QVERIFY2(child.waitForStarted(5000), qPrintable(child.errorString()));

    QElapsedTimer wait;
    wait.start();
    while (!QFile::exists(started) && wait.elapsed() < 5000)
        QThread::msleep(10);
    QVERIFY2(QFile::exists(started), "processo filho não iniciou a mutação");

    QJsonArray array;
    QJsonObject object;
    object.insert(QStringLiteral("path"), a);
    object.insert(QStringLiteral("label"), QStringLiteral("A"));
    array.append(object);
    QSettings writer = settings();
    writer.setValue(QStringLiteral("favorites/items"),
                    QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact)));
    writer.sync();
    lock.unlock();

    QVERIFY2(child.waitForFinished(10000), qPrintable(child.errorString()));
    QCOMPARE(child.exitCode(), 0);
    QVERIFY2(QFile::exists(done), "processo filho não concluiu a mutação");

    FavoritesModel reopened(&s);
    QCOMPARE(reopened.count(), 2);
    QCOMPARE(reopened.items().at(0).path, a);
    QCOMPARE(reopened.items().at(1).path, b);
}

void FavoritesModelTest::saveFailureIsReportedAndNotApplied()
{
    const QString blocked = m_config->filePath(QStringLiteral("bloqueado"));
    QVERIFY(QDir().mkpath(blocked + QStringLiteral("/prisma")));
    QVERIFY(QDir().mkpath(blocked + QStringLiteral("/prisma/prisma.conf")));
    const QString previousPath = QFileInfo(settings().fileName()).absolutePath();
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, blocked);
    const auto restore = qScopeGuard(
        [previousPath] { QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, previousPath); });

    QSettings s = settings();
    FavoritesModel model(&s);
    QSignalSpy spy(&model, &FavoritesModel::changed);

    QVERIFY2(!model.add(QStringLiteral("/tmp/fm-sem-gravacao"), QStringLiteral("X")),
             "add retornou sucesso com QSettings::AccessError");
    QCOMPARE(model.count(), 0);
    QCOMPARE(spy.count(), 0);

    FavoritesModel check(&s);
    QCOMPARE(check.count(), 0);
}

void FavoritesModelTest::saveRetriesInSameWindowAfterWriteIsReleased()
{
    const QString blocked = m_config->filePath(QStringLiteral("recuperacao"));
    QVERIFY(QDir().mkpath(blocked + QStringLiteral("/prisma/prisma.conf")));
    const QString previousPath = QFileInfo(settings().fileName()).absolutePath();
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, blocked);
    const auto restore = qScopeGuard(
        [previousPath] { QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, previousPath); });

    const QString path = QStringLiteral("/tmp/fm-recuperacao");
    const QString label = QStringLiteral("R");
    {
        QSettings s = settings();
        FavoritesModel model(&s);
        QSignalSpy spy(&model, &FavoritesModel::changed);

        QVERIFY2(!model.add(path, label), "add retornou sucesso com escrita bloqueada");
        QCOMPARE(model.count(), 0);
        QCOMPARE(spy.count(), 0);

        QVERIFY(QDir(blocked + QStringLiteral("/prisma")).rmdir(QStringLiteral("prisma.conf")));
        QVERIFY2(model.add(path, label),
                 "a mesma janela nao conseguiu salvar apos liberar a escrita");
        QCOMPARE(model.count(), 1);
        QCOMPARE(spy.count(), 1);
        QCOMPARE(model.items().first().path, path);
        QCOMPARE(model.items().first().label, label);
    }

    QSettings reopenedSettings = settings();
    FavoritesModel reopened(&reopenedSettings);
    QCOMPARE(reopened.count(), 1);
    QCOMPARE(reopened.items().first().path, path);
    QCOMPARE(reopened.items().first().label, label);
}

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    const QStringList args = app.arguments();
    if (args.size() == 6 && args.at(1) == QStringLiteral("--child-add")) {
        const auto touch = [](const QString &file) {
            QFile marker(file);
            if (marker.open(QIODevice::WriteOnly))
                marker.write("ok");
        };
        touch(args.at(4));
        QSettings s(AppSettings::organization(), AppSettings::application());
        FavoritesModel model(&s);
        const bool ok = model.add(args.at(2), args.at(3));
        touch(args.at(5));
        return ok ? 0 : 1;
    }

    FavoritesModelTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "favorites_test.moc"
