#include <QtTest>

#include <QByteArray>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThread>

#include <cerrno>
#include <memory>

#include "FileOperations.h"

namespace {

QByteArray fileContents(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return f.readAll();
}

bool hasLeftoverTemp(const QString &dirPath)
{
    const QDir dir(dirPath);
    const auto entries = dir.entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot);
    for (const QFileInfo &fi : entries) {
        if (fi.fileName().startsWith(QStringLiteral(".fm-op-")))
            return true;
        if (fi.isDir() && hasLeftoverTemp(fi.absoluteFilePath()))
            return true;
    }
    return false;
}

struct WorkerRun {
    QThread thread;
    BatchWorker *worker = nullptr;
    std::shared_ptr<BatchState> state;

    ~WorkerRun()
    {
        thread.quit();
        thread.wait(5000);
    }
};

std::unique_ptr<WorkerRun> prepareWorker(quint64 id, const FileOps::Request &request)
{
    auto run = std::make_unique<WorkerRun>();
    run->state = std::make_shared<BatchState>();
    run->worker = new BatchWorker(id, request, run->state);
    run->worker->moveToThread(&run->thread);
    QObject::connect(&run->thread, &QThread::started, run->worker, &BatchWorker::run);
    QObject::connect(run->worker, &BatchWorker::finished, &run->thread, &QThread::quit);
    QObject::connect(&run->thread, &QThread::finished, run->worker, &QObject::deleteLater);
    return run;
}

void startWorker(WorkerRun &run)
{
    run.thread.start();
}

} // namespace

class OperationsTest : public QObject
{
    Q_OBJECT

private slots:
    void copyPublishesOnlyAfterFullChunkedCopy();
    void cancelBetweenChunksRemovesTempAndKeepsSource();
    void exdevInjectedPublishesBeforeRemovingSource();
    void progressReportsKnownBytesForFiles();
    void publishHookFalseWithEexistReportsCollision();
};

void OperationsTest::copyPublishesOnlyAfterFullChunkedCopy()
{
    QTemporaryDir srcDir;
    QTemporaryDir dstDir;
    QVERIFY(srcDir.isValid());
    QVERIFY(dstDir.isValid());

    const QString src = srcDir.filePath(QStringLiteral("big.bin"));
    QByteArray payload(3 * 1024 * 1024, '\0');
    for (int i = 0; i < payload.size(); ++i)
        payload[i] = char(i % 251);
    {
        QFile f(src);
        QVERIFY(f.open(QIODevice::WriteOnly));
        QCOMPARE(f.write(payload), qint64(payload.size()));
    }

    const QString finalPath = dstDir.filePath(QStringLiteral("big.bin"));
    int chunks = 0;
    bool finalSeenDuringCopy = false;
    setAfterChunkHookForTests([&chunks, &finalSeenDuringCopy, finalPath] {
        ++chunks;
        if (QFileInfo::exists(finalPath))
            finalSeenDuringCopy = true;
    });
    const auto resetChunk = qScopeGuard([] { setAfterChunkHookForTests({}); });

    bool publishCalled = false;
    setPublishHookForTests([&publishCalled](const QString &, const QString &, int *) {
        publishCalled = true;
        return true; // execute real renameat2
    });
    const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });

    FileOps::Request req;
    req.kind = FileOps::Kind::Copy;
    req.destinationDir = dstDir.path();
    req.sources = QStringList{src};

    auto run = prepareWorker(1, req);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    QCOMPARE(finishedSpy.count(), 1);
    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::Done);
    QVERIFY(chunks >= 2);
    QVERIFY(!finalSeenDuringCopy);
    QVERIFY(publishCalled);
    QCOMPARE(fileContents(finalPath), payload);
    QVERIFY(!hasLeftoverTemp(dstDir.path()));
}

void OperationsTest::cancelBetweenChunksRemovesTempAndKeepsSource()
{
    QTemporaryDir srcDir;
    QTemporaryDir dstDir;
    QVERIFY(srcDir.isValid());
    QVERIFY(dstDir.isValid());

    const QString src = srcDir.filePath(QStringLiteral("big.bin"));
    QByteArray payload(3 * 1024 * 1024, '\0');
    for (int i = 0; i < payload.size(); ++i)
        payload[i] = char((i * 7) % 251);
    {
        QFile f(src);
        QVERIFY(f.open(QIODevice::WriteOnly));
        QCOMPARE(f.write(payload), qint64(payload.size()));
    }

    FileOps::Request req;
    req.kind = FileOps::Kind::Copy;
    req.destinationDir = dstDir.path();
    req.sources = QStringList{src};

    auto run = prepareWorker(2, req);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    setAfterChunkHookForTests([state = run->state] {
        FileOps::requestCancel(state);
    });
    const auto resetChunk = qScopeGuard([] { setAfterChunkHookForTests({}); });
    startWorker(*run);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    QCOMPARE(finishedSpy.count(), 1);
    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::Canceled);
    QVERIFY(!QFileInfo::exists(dstDir.filePath(QStringLiteral("big.bin"))));
    QCOMPARE(fileContents(src), payload);
    QVERIFY(!hasLeftoverTemp(dstDir.path()));
}

void OperationsTest::exdevInjectedPublishesBeforeRemovingSource()
{
    QTemporaryDir srcDir;
    QTemporaryDir dstDir;
    QVERIFY(srcDir.isValid());
    QVERIFY(dstDir.isValid());

    const QString src = srcDir.filePath(QStringLiteral("moveme.bin"));
    const QByteArray payload("conteudo-move-exdev");
    {
        QFile f(src);
        QVERIFY(f.open(QIODevice::WriteOnly));
        QCOMPARE(f.write(payload), qint64(payload.size()));
    }

    QStringList order;
    int publishCalls = 0;
    setPublishHookForTests([&publishCalls, &order](const QString &from, const QString &to, int *errorCode) {
        ++publishCalls;
        order << QStringLiteral("publish(%1,%2)").arg(QFileInfo(from).fileName(), QFileInfo(to).fileName());
        if (publishCalls == 1) {
            if (errorCode)
                *errorCode = EXDEV;
            return false; // simulate failure with injected errno
        }
        return true; // execute real publish
    });
    const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });

    setRemoveSourceHookForTests([&order](const QString &path) {
        order << QStringLiteral("remove(%1)").arg(QFileInfo(path).fileName());
        return QFile::remove(path);
    });
    const auto resetRemove = qScopeGuard([] { setRemoveSourceHookForTests({}); });

    FileOps::Request req;
    req.kind = FileOps::Kind::Move;
    req.destinationDir = dstDir.path();
    req.sources = QStringList{src};

    auto run = prepareWorker(3, req);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    QCOMPARE(finishedSpy.count(), 1);
    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::Done);
    QCOMPARE(fileContents(dstDir.filePath(QStringLiteral("moveme.bin"))), payload);
    QVERIFY(!QFileInfo::exists(src));

    // Order: first publish attempt (direct move, EXDEV), second publish (temp->final), then remove source.
    QVERIFY(order.size() >= 3);
    QCOMPARE(order.at(0), QStringLiteral("publish(moveme.bin,moveme.bin)"));
    // second publish is temp->final
    QVERIFY(order.at(1).startsWith(QStringLiteral("publish(.fm-op-")));
    QVERIFY(order.at(1).endsWith(QStringLiteral(",moveme.bin)")));
    QCOMPARE(order.last(), QStringLiteral("remove(moveme.bin)"));
    // publish(temp,final) must appear before remove(source)
    const int pubTempIdx = 1;
    const int removeIdx = order.indexOf(QStringLiteral("remove(moveme.bin)"));
    QVERIFY(removeIdx > pubTempIdx);
}

void OperationsTest::progressReportsKnownBytesForFiles()
{
    QTemporaryDir srcDir;
    QTemporaryDir dstDir;
    QVERIFY(srcDir.isValid());
    QVERIFY(dstDir.isValid());

    const QString src = srcDir.filePath(QStringLiteral("progress.bin"));
    QByteArray payload(2 * 1024 * 1024 + 123, 'p');
    for (int i = 0; i < payload.size(); ++i)
        payload[i] = char((i * 3) % 251);
    {
        QFile f(src);
        QVERIFY(f.open(QIODevice::WriteOnly));
        QCOMPARE(f.write(payload), qint64(payload.size()));
    }

    FileOps::Request req;
    req.kind = FileOps::Kind::Copy;
    req.destinationDir = dstDir.path();
    req.sources = QStringList{src};

    auto run = prepareWorker(4, req);
    QSignalSpy progressSpy(run->worker, &BatchWorker::progress);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    QVERIFY(!progressSpy.isEmpty());
    const auto last = progressSpy.last();
    QCOMPARE(last.at(0).value<quint64>(), quint64(4));
    QCOMPARE(last.at(2).value<qint64>(), qint64(payload.size()));
    QCOMPARE(last.at(3).value<qint64>(), qint64(payload.size()));

    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::Done);
}

void OperationsTest::publishHookFalseWithEexistReportsCollision()
{
    QTemporaryDir srcDir;
    QTemporaryDir dstDir;
    QVERIFY(srcDir.isValid());
    QVERIFY(dstDir.isValid());

    const QString src = srcDir.filePath(QStringLiteral("colide.txt"));
    const QByteArray payload("origem");
    {
        QFile f(src);
        QVERIFY(f.open(QIODevice::WriteOnly));
        QCOMPARE(f.write(payload), qint64(payload.size()));
    }

    setPublishHookForTests([](const QString &, const QString &, int *errorCode) {
        if (errorCode)
            *errorCode = EEXIST;
        return false; // simulate collision failure
    });
    const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });

    FileOps::Request req;
    req.kind = FileOps::Kind::Copy;
    req.destinationDir = dstDir.path();
    req.sources = QStringList{src};

    auto run = prepareWorker(5, req);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    QCOMPARE(finishedSpy.count(), 1);
    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::Failed);
    QCOMPARE(results.at(0).detail, QStringLiteral("Já existe um arquivo com esse nome. Escolha outro nome."));
    QVERIFY(!QFileInfo::exists(dstDir.filePath(QStringLiteral("colide.txt"))));
    QVERIFY(!hasLeftoverTemp(dstDir.path()));
}

QTEST_MAIN(OperationsTest)
#include "operations_test.moc"
