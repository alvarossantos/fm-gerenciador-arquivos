#include <QtTest>

#include <QApplication>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QProcess>
#include "AppSettings.h"


#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThread>

#include <memory>

#include "RecentesModel.h"

class RecentesModelTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();

    void addPersistsAndEmitsChanged();
    void addRejectsEmptyPath();
    void addRejectsDuplicateKeepsOneEntry();
    void reopenMovesToTop();
    void sortedByMostRecentFirst();
    void limitIsOneHundred();
    void isAvailableRecalculatedWhenFileReturns();
    void clearRemovesAllEntries();
    void clearAfterPendingAddDoesNotResurrectAdd();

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

void RecentesModelTest::initTestCase()
{
    m_previousConfig = qgetenv("XDG_CONFIG_HOME");
    m_hadConfig = !m_previousConfig.isNull();
    m_config = std::make_unique<QTemporaryDir>();
    QVERIFY(m_config->isValid());
    m_previousPath = QFileInfo(settings().fileName()).absolutePath();
    QVERIFY(qputenv("XDG_CONFIG_HOME", m_config->path().toUtf8()));
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_config->path());
}

void RecentesModelTest::cleanupTestCase()
{
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_previousPath);
    if (m_hadConfig)
        qputenv("XDG_CONFIG_HOME", m_previousConfig);
    else
        qunsetenv("XDG_CONFIG_HOME");
}

void RecentesModelTest::addPersistsAndEmitsChanged()
{
    QSettings s = settings();
    s.remove(QStringLiteral("recentes/entries"));
    RecentesModel model(&s);
    QSignalSpy spy(&model, &RecentesModel::changed);

    QVERIFY(model.add(QStringLiteral("/tmp/fm-recente-a")));
    QVERIFY(model.add(QStringLiteral("/tmp/fm-recente-b")));
    QCOMPARE(model.count(), 2);
    QCOMPARE(spy.count(), 2);
    // Mais recente primeiro: b foi adicionado depois, fica no topo.
    QCOMPARE(model.items().at(0).path, QStringLiteral("/tmp/fm-recente-b"));
    QCOMPARE(model.items().at(1).path, QStringLiteral("/tmp/fm-recente-a"));

    RecentesModel reopened(&s);
    QCOMPARE(reopened.count(), 2);
    QCOMPARE(reopened.items().at(0).path, QStringLiteral("/tmp/fm-recente-b"));
    QCOMPARE(reopened.items().at(1).path, QStringLiteral("/tmp/fm-recente-a"));
}

void RecentesModelTest::addRejectsEmptyPath()
{
    QSettings s = settings();
    s.remove(QStringLiteral("recentes/entries"));
    RecentesModel model(&s);

    QVERIFY(!model.add(QString()));
    QCOMPARE(model.count(), 0);
}

void RecentesModelTest::addRejectsDuplicateKeepsOneEntry()
{
    QSettings s = settings();
    s.remove(QStringLiteral("recentes/entries"));
    RecentesModel model(&s);

    QVERIFY(model.add(QStringLiteral("/tmp/fm-recente-a")));
    QVERIFY(model.add(QStringLiteral("/tmp/fm-recente-a")));
    QCOMPARE(model.count(), 1);
    QCOMPARE(model.items().first().path, QStringLiteral("/tmp/fm-recente-a"));
}

void RecentesModelTest::reopenMovesToTop()
{
    QSettings s = settings();
    s.remove(QStringLiteral("recentes/entries"));
    RecentesModel model(&s);

    QVERIFY(model.add(QStringLiteral("/tmp/fm-recente-a")));
    QVERIFY(model.add(QStringLiteral("/tmp/fm-recente-b")));
    QCOMPARE(model.items().at(0).path, QStringLiteral("/tmp/fm-recente-b"));
    QCOMPARE(model.items().at(1).path, QStringLiteral("/tmp/fm-recente-a"));

    // Reabrir o primeiro: ele deve ir para o topo.
    QVERIFY(model.add(QStringLiteral("/tmp/fm-recente-a")));
    QCOMPARE(model.count(), 2);
    QCOMPARE(model.items().at(0).path, QStringLiteral("/tmp/fm-recente-a"));
    QCOMPARE(model.items().at(1).path, QStringLiteral("/tmp/fm-recente-b"));
}

void RecentesModelTest::sortedByMostRecentFirst()
{
    QSettings s = settings();
    s.remove(QStringLiteral("recentes/entries"));
    RecentesModel model(&s);

    QVERIFY(model.add(QStringLiteral("/tmp/fm-recente-a")));
    QThread::msleep(10); // garantir timestamp diferente
    QVERIFY(model.add(QStringLiteral("/tmp/fm-recente-b")));
    QThread::msleep(10);
    QVERIFY(model.add(QStringLiteral("/tmp/fm-recente-c")));

    QCOMPARE(model.count(), 3);
    QCOMPARE(model.items().at(0).path, QStringLiteral("/tmp/fm-recente-c"));
    QCOMPARE(model.items().at(1).path, QStringLiteral("/tmp/fm-recente-b"));
    QCOMPARE(model.items().at(2).path, QStringLiteral("/tmp/fm-recente-a"));
}

void RecentesModelTest::limitIsOneHundred()
{
    QSettings s = settings();
    s.remove(QStringLiteral("recentes/entries"));
    RecentesModel model(&s);

    for (int i = 0; i < 101; ++i) {
        QVERIFY(model.add(QStringLiteral("/tmp/fm-recente-%1").arg(i)));
        QThread::msleep(5);
    }
    QCOMPARE(model.count(), 100);
    // O mais antigo (i=0) deve ter sido removido.
    QVERIFY(model.items().first().path != QStringLiteral("/tmp/fm-recente-0"));
    QCOMPARE(model.items().first().path, QStringLiteral("/tmp/fm-recente-100"));
    QCOMPARE(model.items().last().path, QStringLiteral("/tmp/fm-recente-1"));
}

void RecentesModelTest::isAvailableRecalculatedWhenFileReturns()
{
    QSettings s = settings();
    s.remove(QStringLiteral("recentes/entries"));
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString arquivo = dir.path() + QStringLiteral("/fm-recente-tmp.txt");
    QFile::remove(arquivo);

    RecentesModel model(&s);
    QVERIFY(model.add(arquivo));
    QCOMPARE(model.count(), 1);
    // O arquivo não existe no disco, então isAvailable deve ser false.
    QVERIFY(!model.isAvailable(0));

    // Criar o arquivo: disponibilidade deve ser recalculada como true.
    QVERIFY(QFile(arquivo).open(QIODevice::WriteOnly));
    QVERIFY(model.isAvailable(0));
}

void RecentesModelTest::clearRemovesAllEntries()
{
    QSettings s = settings();
    s.remove(QStringLiteral("recentes/entries"));
    RecentesModel model(&s);
    QVERIFY(model.add(QStringLiteral("/tmp/fm-recente-a")));
    QVERIFY(model.add(QStringLiteral("/tmp/fm-recente-b")));
    QCOMPARE(model.count(), 2);

    model.clear();
    QCOMPARE(model.count(), 0);

    RecentesModel reopened(&s);
    QCOMPARE(reopened.count(), 0);
}

void RecentesModelTest::clearAfterPendingAddDoesNotResurrectAdd()
{
    QSettings s = settings();
    s.remove(QStringLiteral("recentes/entries"));
    RecentesModel model(&s);

    QVERIFY(model.add(QStringLiteral("/tmp/fm-recente-pendente")));
    QCOMPARE(model.count(), 1);

    // Uma limpeza subsequente deve remover também o registro que acabou de entrar.
    model.clear();
    QCOMPARE(model.count(), 0);

    RecentesModel reopened(&s);
    QCOMPARE(reopened.count(), 0);
}

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    RecentesModelTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "recentes_test.moc"
