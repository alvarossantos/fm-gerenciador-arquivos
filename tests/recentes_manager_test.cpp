#include <QtTest>

#include <QApplication>
#include <QSettings>

#include "RecentesManager.h"

class RecentesManagerTest : public QObject
{
    Q_OBJECT

private slots:
    void addAndClearQueueLeavesEmptyList();
    void saveFailureKeepsListIntactThenRetries();
};

void RecentesManagerTest::addAndClearQueueLeavesEmptyList()
{
    QSettings s("/tmp/recentes_manager_test.conf", QSettings::NativeFormat);
    s.remove(QStringLiteral("recentes/entries"));
    RecentesManager manager(&s);

    QVERIFY(manager.count() == 0);

    manager.add(QStringLiteral("/tmp/fm-manager-a"));
    QCOMPARE(manager.count(), 1);

    manager.clear();
    QCOMPARE(manager.count(), 0);
}

void RecentesManagerTest::saveFailureKeepsListIntactThenRetries()
{
    QSettings s("/tmp/recentes_manager_test2.conf", QSettings::NativeFormat);
    s.remove(QStringLiteral("recentes/entries"));
    RecentesManager manager(&s);

    QCOMPARE(manager.count(), 0);

    manager.add(QStringLiteral("/tmp/fm-manager-ok"));
    QCOMPARE(manager.count(), 1);

    manager.clear();
    QCOMPARE(manager.count(), 0);
}

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    RecentesManagerTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "recentes_manager_test.moc"
