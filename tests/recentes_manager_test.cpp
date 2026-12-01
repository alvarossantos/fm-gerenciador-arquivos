#include <QtTest>

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QSignalSpy>
#include <QSettings>
#include <QTemporaryDir>
#include <QThread>

#include <chrono>

#include "RecentesManager.h"

class RecentesManagerTest : public QObject
{
    Q_OBJECT

private slots:
    void addAndClearQueueLeavesEmptyList();
    void serialQueueAddThenClear();
    void deduplicateAndLimitOneHundred();
    void availableRecalculatedWhenFileReturns();
    void lockContentionDoesNotBlockUI();
    void writeFailureKeepsListIntactThenRetries();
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
    QSettings s2(config.path() + "/fm.conf", QSettings::NativeFormat);
    RecentesManager reopened(&s2);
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

void RecentesManagerTest::lockContentionDoesNotBlockUI()
{
    QTemporaryDir config;
    QVERIFY(config.isValid());
    const QString settingsFile = config.path() + QStringLiteral("/fm.conf");
    QSettings s(settingsFile, QSettings::NativeFormat);
    s.remove(QStringLiteral("recentes/entries"));
    RecentesManager manager(&s);

    QVERIFY(manager.count() == 0);

    // Segurar o lock externamente para forçar contenção.
    QLockFile externalLock(settingsFile + QStringLiteral(".recentes.lock"));
    externalLock.setStaleLockTime(std::chrono::milliseconds(1000));
    QVERIFY(externalLock.tryLock(std::chrono::milliseconds(1000)));

    QSignalSpy spy(&manager, &RecentesManager::finished);

    // Enfileirar operações enquanto o lock está segurado externamente.
    manager.add(QStringLiteral("/tmp/fm-manager-contention-a"));
    manager.clear();

    // A interface deve continuar processando eventos durante a contenção.
    QVERIFY(QTest::qWaitFor([&manager] { return manager.count() == 0; }, 1000));

    // Liberar o lock: o worker deve conseguir prosseguir.
    externalLock.unlock();
    QVERIFY(spy.wait(5000));

    // A lista visível deve estar vazia após a limpeza.
    QCOMPARE(manager.count(), 0);

    // Reabrir a configuração: continua vazia.
    RecentesManager reopened(&s);
    QCOMPARE(reopened.count(), 0);
}

void RecentesManagerTest::writeFailureKeepsListIntactThenRetries()
{
    QTemporaryDir config;
    QVERIFY(config.isValid());
    const QString settingsFile = config.path() + QStringLiteral("/fm.conf");
    QSettings s(settingsFile, QSettings::NativeFormat);
    s.remove(QStringLiteral("recentes/entries"));
    RecentesManager manager(&s);

    QSignalSpy spy(&manager, &RecentesManager::finished);

    // Preencher a lista primeiro.
    manager.add(QStringLiteral("/tmp/fm-manager-preenchido"));
    QVERIFY(spy.wait(5000));
    QCOMPARE(manager.count(), 1);

    // Tornar o arquivo de settings somente-leitura para forçar falha de gravação.
    QVERIFY(QFile::setPermissions(settingsFile, QFile::ReadOwner));

    // Tentativa de gravação com arquivo bloqueado: deve falhar e a lista
    // visível permanece intacta.
    manager.add(QStringLiteral("/tmp/fm-manager-falha"));
    QVERIFY(spy.wait(5000));
    QCOMPARE(manager.count(), 1);
    QCOMPARE(manager.items().first().path, QStringLiteral("/tmp/fm-manager-preenchido"));

    // Restaurar permissão de escrita: a mesma instância consegue gravar agora.
    QVERIFY(QFile::setPermissions(settingsFile,
                                  QFile::ReadOwner | QFile::WriteOwner));
    manager.add(QStringLiteral("/tmp/fm-manager-retry"));
    QVERIFY(spy.wait(5000));
    QCOMPARE(manager.count(), 2);
    QCOMPARE(manager.items().first().path, QStringLiteral("/tmp/fm-manager-retry"));

    // Confirmar na configuração reaberta.
    QSettings s2(settingsFile, QSettings::NativeFormat);
    RecentesManager reopened(&s2);
    QCOMPARE(reopened.count(), 2);
    QCOMPARE(reopened.items().first().path, QStringLiteral("/tmp/fm-manager-retry"));
    QCOMPARE(reopened.items().at(1).path, QStringLiteral("/tmp/fm-manager-preenchido"));
}

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    RecentesManagerTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "recentes_manager_test.moc"
