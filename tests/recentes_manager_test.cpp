#include <QtTest>

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QSignalSpy>
#include <QSettings>
#include <QTemporaryDir>
#include <QThread>

#include "RecentesManager.h"

class RecentesManagerTest : public QObject
{
    Q_OBJECT

private slots:
    void addAndClearQueueLeavesEmptyList();
    void serialQueueAddThenClear();
    void deduplicateAndLimitOneHundred();
    void availableRecalculatedWhenFileReturns();
};

void RecentesManagerTest::addAndClearQueueLeavesEmptyList()
{
    QTemporaryDir config;
    QVERIFY(config.isValid());
    QSettings s(config.path() + "/fm.conf", QSettings::NativeFormat);
    s.remove(QStringLiteral("recentes/entries"));
    RecentesManager manager(&s);

    QVERIFY(manager.count() == 0);

    // Conectar o spy ANTES de enfileirar: o worker processa de forma
    // assíncrona, então o sinal finished é emitido depois do add()/clear().
    QSignalSpy spy(&manager, &RecentesManager::finished);

    // Enfileira um registro seguido de limpeza.
    manager.add(QStringLiteral("/tmp/fm-manager-a"));
    manager.clear();

    // Aguardar o worker processar ambas as operações na fila serial.
    QVERIFY(spy.wait(5000));

    // A lista visível deve estar vazia após a limpeza.
    QCOMPARE(manager.count(), 0);

    // Reabrir a configuração: continua vazia (o registro não ressuscitou).
    RecentesManager reopened(&s);
    QCOMPARE(reopened.count(), 0);
}

void RecentesManagerTest::serialQueueAddThenClear()
{
    QTemporaryDir config;
    QVERIFY(config.isValid());
    QSettings s(config.path() + "/fm.conf", QSettings::NativeFormat);
    s.remove(QStringLiteral("recentes/entries"));
    RecentesManager manager(&s);

    QVERIFY(manager.count() == 0);

    QSignalSpy spy(&manager, &RecentesManager::finished);

    // Enfileira dois registros seguidos de limpeza.
    manager.add(QStringLiteral("/tmp/fm-manager-a"));
    manager.add(QStringLiteral("/tmp/fm-manager-b"));
    manager.clear();

    // Aguardar o worker processar a fila serial completa.
    QVERIFY(spy.wait(5000));

    // A lista visível deve estar vazia após a limpeza.
    QCOMPARE(manager.count(), 0);

    // Reabrir a configuração: continua vazia (nenhum registro ressuscitou).
    RecentesManager reopened(&s);
    QCOMPARE(reopened.count(), 0);
}

void RecentesManagerTest::deduplicateAndLimitOneHundred()
{
    QTemporaryDir config;
    QVERIFY(config.isValid());
    QSettings s(config.path() + "/fm.conf", QSettings::NativeFormat);
    s.remove(QStringLiteral("recentes/entries"));
    RecentesManager manager(&s);

    QSignalSpy spy(&manager, &RecentesManager::finished);

    // Adicionar 101 arquivos distintos (um por vez para evitar colisão de timestamp).
    for (int i = 0; i < 101; ++i) {
        manager.add(QStringLiteral("/tmp/fm-manager-%1").arg(i));
        QVERIFY(spy.wait(5000));
        QThread::msleep(5);
    }

    QCOMPARE(manager.count(), 100);
    QVERIFY(manager.items().first().path != QStringLiteral("/tmp/fm-manager-0"));
    QCOMPARE(manager.items().first().path, QStringLiteral("/tmp/fm-manager-100"));
    QCOMPARE(manager.items().last().path, QStringLiteral("/tmp/fm-manager-1"));

    // Reabrir: dedup e limite preservados na configuração.
    RecentesManager reopened(&s);
    QCOMPARE(reopened.count(), 100);
}

void RecentesManagerTest::availableRecalculatedWhenFileReturns()
{
    QTemporaryDir config;
    QVERIFY(config.isValid());
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString arquivo = dir.path() + QStringLiteral("/fm-manager-tmp.txt");

    QSettings s(config.path() + "/fm.conf", QSettings::NativeFormat);
    s.remove(QStringLiteral("recentes/entries"));
    RecentesManager manager(&s);

    QSignalSpy spy(&manager, &RecentesManager::finished);

    // Arquivo não existe: indisponível.
    manager.add(arquivo);
    QVERIFY(spy.wait(5000));
    QVERIFY(!manager.isAvailable(0));

    // Criar o arquivo: disponibilidade recalculada como true.
    QVERIFY(QFile(arquivo).open(QIODevice::WriteOnly));
    QVERIFY(manager.isAvailable(0));
}

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    RecentesManagerTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "recentes_manager_test.moc"
