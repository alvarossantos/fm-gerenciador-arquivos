#include <QtTest>

#include <QAbstractButton>
#include <QApplication>
#include <QByteArray>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QMainWindow>
#include <QMimeData>
#include <QPointer>
#include <QProcess>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QStorageInfo>
#include <QTemporaryDir>
#include <QTabWidget>
#include <QThread>

#include <atomic>
#include <cerrno>
#include <cstring>
#include <functional>
#include <memory>

#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include "FileOperations.h"
#include "OperationsManager.h"
#include "OperationsPanel.h"

namespace {

QByteArray fileContents(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return f.readAll();
}

bool writePayload(const QString &path, const QByteArray &payload)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    return f.write(payload) == payload.size() && f.flush();
}

QByteArray linkTarget(const QString &path)
{
    const QByteArray encoded = QFile::encodeName(path);
    QByteArray buffer(4096, Qt::Uninitialized);
    const ssize_t n = ::readlink(encoded.constData(), buffer.data(), buffer.size());
    if (n < 0 || n > buffer.size())
        return {};
    buffer.resize(int(n));
    return buffer;
}

bool restoreTimes(const QString &path, const struct stat &reference)
{
    struct timespec times[2] = { reference.st_atim, reference.st_mtim };
    return ::utimensat(AT_FDCWD, QFile::encodeName(path).constData(), times, 0) == 0;
}

bool setOldTimes(const QString &path, bool noFollow)
{
    struct timespec times[2] = { { 978307200, 0 }, { 978307200, 0 } }; // 2001-01-01
    const int flags = noFollow ? AT_SYMLINK_NOFOLLOW : 0;
    return ::utimensat(AT_FDCWD, QFile::encodeName(path).constData(), times, flags) == 0;
}

bool createUnixSocket(const QString &path)
{
    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0)
        return false;
    const QByteArray encoded = QFile::encodeName(path);
    if (encoded.isEmpty() || encoded.size() >= int(sizeof(sockaddr_un::sun_path))) {
        ::close(fd);
        return false;
    }
    struct sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    ::memcpy(addr.sun_path, encoded.constData(), size_t(encoded.size() + 1));
    const bool ok = ::bind(fd, reinterpret_cast<const sockaddr *>(&addr), sizeof(addr)) == 0;
    ::close(fd);
    return ok;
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

QVector<FileOps::Result> resultsForBatch(const QSignalSpy &spy, quint64 id, bool *found = nullptr)
{
    for (int i = 0; i < spy.count(); ++i) {
        const QList<QVariant> args = spy.at(i);
        if (args.size() >= 2 && args.at(0).value<quint64>() == id) {
            if (found)
                *found = true;
            return args.at(1).value<QVector<FileOps::Result>>();
        }
    }
    if (found)
        *found = false;
    return {};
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

struct ConflictProbe {
    std::atomic<int> calls{0};
    std::atomic<bool> release{false};
};

void installConflictProbe(ConflictProbe &probe)
{
    setConflictPendingHookForTests([&probe] {
        probe.calls.fetch_add(1);
        for (int i = 0; i < 2000 && !probe.release.load(); ++i)
            QThread::msleep(1);
    });
}

std::unique_ptr<WorkerRun> prepareWorker(quint64 id, const FileOps::Request &request,
                                         std::shared_ptr<BatchState> state = {})
{
    auto run = std::make_unique<WorkerRun>();
    run->state = state ? state : std::make_shared<BatchState>();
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
    void alienFileAtTempPathSurvivesFailedPublish();
    void alienLinkAtTempPathSurvivesFailedPublish();
    void progressReportsKnownBytesForFiles();
    void publishHookFalseWithEexistReportsCollision();
    void folderAppearsOnlyAfterWholeTreeAndReadOnlySource();
    void symlinksKeepRawTextIncludingRelativeAndBroken();
    void fifoAndSocketAreRejectedPerItemWithoutBlocking();
    void sourceRewrittenWithSameSizeAndMtimeKeepsBoth();
    void folderGainsFileDuringCopyKeepsBoth();
    void fileAddedAfterVerificationIsPreserved();
    void entryReplacedAfterVerificationIsPreserved();
    void exdevWithChangedSourceKeepsBoth();
    void sameInodeEditAfterVerificationPreservesNewSource();
    void publishedDirectoryChmodUsesDescriptorNotPath();
    void copiedBytesDivergenceBeforePublishPreservesSource();
    void copiedBytesDivergenceInsideDirectoryPreservesSource();
    void missingSnapshotEntryDuringCopyAbortsBeforePublish();
    void extraEntryDuringCopyAbortsBeforePublish();
    void swappedRegularForLinkDuringCopyAbortsBeforePublish();
    void swappedLinkForRegularDuringCopyAbortsBeforePublish();
    void changedLinkTargetDuringCopyAbortsBeforePublish();
    void removalFailureAfterPublishReportsExactMessage();
    void samePathMoveIsNoOpAndFolderIntoItselfIsRejected();
    void readOnlyFolderCollisionRemovesStagingWithoutTouchingDestination();
    void exdevMoveOfReadOnlyFolderRemovesSource();
    void folderIntoItselfThroughSymlinkIsRejected();
    void conflictWaitsThenSkipContinuesBatch();
    void cancelWhileWaitingForConflictWakesWorker();
    void keepBothRaceRetriesAndReportsEffectiveName();
    void keepBothRaceWithBrokenSymlinkDestination();
    void destinationCreatedDuringCopyTriggersConflict();
    void keepBothSameFilesystemRenamesDirectlyWithoutTemp();
    void applyToRestIsScopedToOneBatch();
    void staleConflictAnswerIsNotAppliedToNextQuestion();
    void twoBatchesOneWaitingConflictOtherCompletes();
    void panelAnswerSkipAndPanelCancelWakeWorker();
    void panelAllowsOneAnswerPerConflictQuestion();
    void panelCancelsArchiveAndShowsItsResult();
    void clipboardClaimsSkipSecondMoveBatch();
    void cleanupWaitsForThreadTerminationBeforeDestroyingWorker();
    void batchFinishedSlotCanRestartSameSource();
    void startDuringShutdownIsRejected();
    void shutdownFinishedEmittedOnceWhenRequestedFromBatchFinished();
    void mixedBatchDoneSkippedCanceledWithPerItemSummary();
    void realCrossFilesystemRoundTripWhenOptedIn();
    void copyFolderIntoItselfThroughSymlinkIsRejected();
    void moveSamePathThroughSymlinkIsNoOp();
    void partialSourceRemovalReportsExactPrefixAndPartialDetail();
    void progressForFolderUsesCalculatedTotal();
    void panelShowsCompletedItemsCounter();
    void timestampsFollowDirectoryAndAtimeDecision();
    void cancelBetweenEexistRetriesSkipsNextPublish();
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
    QString privateParent;
    int publishCalls = 0;
    setPublishHookForTests([&publishCalls, &order, &privateParent](const QString &from, const QString &to,
                                                                   int *errorCode) {
        ++publishCalls;
        const bool privateArea = QFileInfo(from).absolutePath().contains(QStringLiteral(".fm-op-"));
        if (privateArea)
            privateParent = QFileInfo(from).absolutePath();
        order << QStringLiteral("publish(%1,%2)")
                     .arg(privateArea ? QStringLiteral("private/") + QFileInfo(from).fileName()
                                      : QFileInfo(from).fileName(),
                          QFileInfo(to).fileName());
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
    // second publish is entry-inside-private-area -> final
    QVERIFY(privateParent.contains(QStringLiteral(".fm-op-")));
    QVERIFY(order.at(1).startsWith(QStringLiteral("publish(private/")));
    QVERIFY(order.at(1).endsWith(QStringLiteral(",moveme.bin)")));
    QCOMPARE(order.last(), QStringLiteral("remove(moveme.bin)"));
    // publish(temp,final) must appear before remove(source)
    const int pubTempIdx = 1;
    const int removeIdx = order.indexOf(QStringLiteral("remove(moveme.bin)"));
    QVERIFY(removeIdx > pubTempIdx);
}

namespace {

bool hasLeftoverStagingDir(const QString &dirPath)
{
    const QDir dir(dirPath);
    const auto entries = dir.entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot);
    for (const QFileInfo &fi : entries) {
        if (fi.fileName().startsWith(QStringLiteral(".fm-op-"))) {
            if (fi.isDir())
                return true;
        } else if (fi.isDir() && hasLeftoverStagingDir(fi.absoluteFilePath())) {
            return true;
        }
    }
    return false;
}

} // namespace

void OperationsTest::alienFileAtTempPathSurvivesFailedPublish()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());

    const QString src = srcRoot.filePath(QStringLiteral("alien-file.bin"));
    const QByteArray original("conteudo-do-lote");
    const QByteArray alien("entrada-alheia");
    QVERIFY(writePayload(src, original));

    std::atomic<int> publishes{0};
    QString alienPath;
    bool replaced = false;
    setPublishHookForTests([&](const QString &from, const QString &, int *errorCode) {
        if (++publishes == 1) {
            if (errorCode)
                *errorCode = EXDEV;
            return false;
        }
        // Substitui a área temporária do lote por um arquivo alheio no mesmo caminho.
        const QString staging = QFileInfo(from).absolutePath();
        if (QFileInfo(staging).fileName().startsWith(QStringLiteral(".fm-op-"))) {
            QDir(staging).removeRecursively();
            alienPath = staging;
        } else {
            QFile::remove(from);
            alienPath = from;
        }
        replaced = writePayload(alienPath, alien);
        if (errorCode)
            *errorCode = EIO;
        return false;
    });
    const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });

    FileOps::Request req;
    req.kind = FileOps::Kind::Move;
    req.destinationDir = dstRoot.path();
    req.sources = QStringList{src};

    auto run = prepareWorker(62, req);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    QVERIFY(replaced);
    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QVERIFY(results.at(0).status != FileOps::Status::Done);
    QVERIFY(QFileInfo::exists(alienPath));
    QVERIFY(QFileInfo(alienPath).isFile());
    QCOMPARE(fileContents(alienPath), alien);
    QCOMPARE(fileContents(src), original);
    QVERIFY(!QFileInfo::exists(dstRoot.filePath(QStringLiteral("alien-file.bin"))));
    QVERIFY(!hasLeftoverStagingDir(dstRoot.path()));
}

void OperationsTest::alienLinkAtTempPathSurvivesFailedPublish()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());

    const QString srcDir = srcRoot.filePath(QStringLiteral("alien-root"));
    QVERIFY(QDir().mkpath(srcDir));
    const QByteArray original("dentro-da-pasta");
    QVERIFY(writePayload(srcDir + QStringLiteral("/inside.txt"), original));
    const QString finalDestination = dstRoot.filePath(QStringLiteral("alien-root"));

    std::atomic<int> publishes{0};
    QString alienPath;
    bool replaced = false;
    setPublishHookForTests([&](const QString &from, const QString &to, int *errorCode) {
        if (to != finalDestination)
            return true; // publicação do filho dentro da área privada da pasta
        if (++publishes == 1) {
            if (errorCode)
                *errorCode = EXDEV;
            return false;
        }
        const QString staging = QFileInfo(from).absolutePath();
        if (QFileInfo(staging).fileName().startsWith(QStringLiteral(".fm-op-"))) {
            QDir(staging).removeRecursively();
            alienPath = staging;
        } else {
            QDir(from).removeRecursively();
            alienPath = from;
        }
        replaced = ::symlink("alvo-alheio", QFile::encodeName(alienPath).constData()) == 0;
        if (errorCode)
            *errorCode = EIO;
        return false;
    });
    const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });

    FileOps::Request req;
    req.kind = FileOps::Kind::Move;
    req.destinationDir = dstRoot.path();
    req.sources = QStringList{srcDir};

    auto run = prepareWorker(63, req);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    QVERIFY(replaced);
    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QVERIFY(results.at(0).status != FileOps::Status::Done);
    QVERIFY(QFileInfo(alienPath).isSymLink()); // link quebrado: isSymLink usa lstat
    QCOMPARE(linkTarget(alienPath), QByteArray("alvo-alheio"));
    QVERIFY(!QFileInfo::exists(finalDestination));
    QVERIFY(!hasLeftoverStagingDir(dstRoot.path()));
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
    setConflictPendingHookForTests(
        [state = run->state] { FileOps::answerConflict(state, ConflictChoice::Skip, false); });
    const auto resetConflict = qScopeGuard([] { setConflictPendingHookForTests({}); });
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    QCOMPARE(finishedSpy.count(), 1);
    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::Skipped);
    QCOMPARE(results.at(0).detail, QStringLiteral("Já existe um arquivo com esse nome. Escolha outro nome."));
    QVERIFY(!QFileInfo::exists(dstDir.filePath(QStringLiteral("colide.txt"))));
    QVERIFY(!hasLeftoverTemp(dstDir.path()));
}

void OperationsTest::folderAppearsOnlyAfterWholeTreeAndReadOnlySource()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());

    const QString srcDir = srcRoot.filePath(QStringLiteral("readonly"));
    QVERIFY(QDir().mkpath(srcDir + QStringLiteral("/sub")));
    QByteArray payload(2 * 1024 * 1024 + 37, '\0');
    for (int i = 0; i < payload.size(); ++i)
        payload[i] = char(i % 251);
    const QByteArray deep("conteudo-profundo");
    QVERIFY(writePayload(srcDir + QStringLiteral("/child.bin"), payload));
    QVERIFY(writePayload(srcDir + QStringLiteral("/sub/deep.txt"), deep));

    struct stat srcRootStat{};
    struct stat srcSubStat{};
    QCOMPARE(::chmod(QFile::encodeName(srcDir).constData(), 0500), 0);
    QCOMPARE(::lstat(QFile::encodeName(srcDir).constData(), &srcRootStat), 0);
    QCOMPARE(::lstat(QFile::encodeName(srcDir + QStringLiteral("/sub")).constData(), &srcSubStat), 0);
    const auto restoreSource = qScopeGuard([&srcDir] {
        ::chmod(QFile::encodeName(srcDir).constData(), 0700);
    });

    const QString finalPath = dstRoot.filePath(QStringLiteral("readonly"));
    const auto restoreDest = qScopeGuard([&finalPath] {
        if (QFileInfo::exists(finalPath))
            ::chmod(QFile::encodeName(finalPath).constData(), 0700);
    });

    int chunks = 0;
    bool finalDuringCopy = false;
    setAfterChunkHookForTests([&chunks, &finalDuringCopy, finalPath] {
        ++chunks;
        if (QFileInfo::exists(finalPath))
            finalDuringCopy = true;
    });
    const auto resetChunk = qScopeGuard([] { setAfterChunkHookForTests({}); });

    int publishes = 0;
    bool finalDuringPublish = false;
    setPublishHookForTests([&](const QString &, const QString &to, int *) {
        if (to == finalPath) {
            ++publishes;
            if (QFileInfo::exists(finalPath))
                finalDuringPublish = true;
        }
        return true;
    });
    const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });

    FileOps::Request req;
    req.kind = FileOps::Kind::Copy;
    req.destinationDir = dstRoot.path();
    req.sources = QStringList{srcDir};

    auto run = prepareWorker(10, req);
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
    QVERIFY(!finalDuringCopy);
    QCOMPARE(publishes, 1);
    QVERIFY(!finalDuringPublish);
    QCOMPARE(fileContents(finalPath + QStringLiteral("/child.bin")), payload);
    QCOMPARE(fileContents(finalPath + QStringLiteral("/sub/deep.txt")), deep);

    struct stat finalStat{};
    struct stat finalSubStat{};
    QCOMPARE(::lstat(QFile::encodeName(finalPath).constData(), &finalStat), 0);
    QCOMPARE(::lstat(QFile::encodeName(finalPath + QStringLiteral("/sub")).constData(), &finalSubStat), 0);
    QCOMPARE(finalStat.st_mode & 0777, srcRootStat.st_mode & 0777);
    QCOMPARE(finalSubStat.st_mode & 0777, srcSubStat.st_mode & 0777);
    QVERIFY(!hasLeftoverTemp(dstRoot.path()));
}

void OperationsTest::symlinksKeepRawTextIncludingRelativeAndBroken()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());

    const QString srcDir = srcRoot.filePath(QStringLiteral("links"));
    QVERIFY(QDir().mkpath(srcDir + QStringLiteral("/sub")));
    QVERIFY(writePayload(srcDir + QStringLiteral("/target.txt"), QByteArray("alvo")));
    QVERIFY(writePayload(srcDir + QStringLiteral("/sub/inner.txt"), QByteArray("interno")));

    const QByteArray relative("target.txt");
    const QByteArray nested("sub/inner.txt");
    const QByteArray broken("nao-existe");
    const QByteArray absolute = QFile::encodeName(srcDir + QStringLiteral("/target.txt"));
    QCOMPARE(::symlink(relative.constData(), QFile::encodeName(srcDir + QStringLiteral("/rel")).constData()), 0);
    QCOMPARE(::symlink(nested.constData(), QFile::encodeName(srcDir + QStringLiteral("/nested")).constData()), 0);
    QCOMPARE(::symlink(broken.constData(), QFile::encodeName(srcDir + QStringLiteral("/broken")).constData()), 0);
    QCOMPARE(::symlink(absolute.constData(), QFile::encodeName(srcDir + QStringLiteral("/abs")).constData()), 0);

    FileOps::Request req;
    req.kind = FileOps::Kind::Copy;
    req.destinationDir = dstRoot.path();
    req.sources = QStringList{srcDir};

    auto run = prepareWorker(11, req);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::Done);

    const QString dstDir = dstRoot.filePath(QStringLiteral("links"));
    QCOMPARE(linkTarget(dstDir + QStringLiteral("/rel")), relative);
    QCOMPARE(linkTarget(dstDir + QStringLiteral("/nested")), nested);
    QCOMPARE(linkTarget(dstDir + QStringLiteral("/broken")), broken);
    QCOMPARE(linkTarget(dstDir + QStringLiteral("/abs")), absolute);
    QCOMPARE(fileContents(dstDir + QStringLiteral("/target.txt")), QByteArray("alvo"));
    QCOMPARE(fileContents(dstDir + QStringLiteral("/sub/inner.txt")), QByteArray("interno"));
    QVERIFY(!hasLeftoverTemp(dstRoot.path()));
}

void OperationsTest::fifoAndSocketAreRejectedPerItemWithoutBlocking()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());

    const QString fifo = srcRoot.filePath(QStringLiteral("pipe.fifo"));
    QCOMPARE(::mkfifo(QFile::encodeName(fifo).constData(), 0600), 0);
    // Mantém uma ponta de escrita aberta: assim um open() indevido não trava o worker.
    const int keepWriter = ::open(QFile::encodeName(fifo).constData(), O_RDWR | O_NONBLOCK);
    QVERIFY(keepWriter >= 0);
    const auto closeWriter = qScopeGuard([keepWriter] { ::close(keepWriter); });

    const QString socketPath = srcRoot.filePath(QStringLiteral("srv.socket"));
    QVERIFY(createUnixSocket(socketPath));

    FileOps::Request req;
    req.kind = FileOps::Kind::Copy;
    req.destinationDir = dstRoot.path();
    req.sources = QStringList{fifo, socketPath};

    auto run = prepareWorker(12, req);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    QCOMPARE(finishedSpy.count(), 1);
    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 2);
    QCOMPARE(results.at(0).status, FileOps::Status::Failed);
    QVERIFY(results.at(0).detail.contains(QStringLiteral("FIFO"), Qt::CaseInsensitive));
    QCOMPARE(results.at(1).status, FileOps::Status::Failed);
    QVERIFY(results.at(1).detail.contains(QStringLiteral("socket"), Qt::CaseInsensitive));
    QVERIFY(!QFileInfo::exists(dstRoot.filePath(QStringLiteral("pipe.fifo"))));
    QVERIFY(!QFileInfo::exists(dstRoot.filePath(QStringLiteral("srv.socket"))));
    QVERIFY(!hasLeftoverTemp(dstRoot.path()));
}

void OperationsTest::sourceRewrittenWithSameSizeAndMtimeKeepsBoth()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());

    const QString srcDir = srcRoot.filePath(QStringLiteral("same"));
    QVERIFY(QDir().mkpath(srcDir));
    const QString child = srcDir + QStringLiteral("/same.bin");
    QByteArray payload(2 * 1024 * 1024 + 11, '\0');
    for (int i = 0; i < payload.size(); ++i)
        payload[i] = char(i % 251);
    QVERIFY(writePayload(child, payload));
    QVERIFY(writePayload(srcDir + QStringLiteral("/small.txt"), QByteArray("pequeno")));
    struct stat before{};
    QCOMPARE(::stat(QFile::encodeName(child).constData(), &before), 0);

    QByteArray rewritten = payload;
    rewritten[0] = 'Z';
    rewritten[rewritten.size() - 1] = 'Y';
    std::atomic<bool> rewroteOnce{false};
    std::atomic<bool> rewriteOk{true};
    setAfterChunkHookForTests([&] {
        if (rewroteOnce.exchange(true))
            return;
        if (!writePayload(child, rewritten) || !restoreTimes(child, before))
            rewriteOk.store(false);
    });
    const auto resetChunk = qScopeGuard([] { setAfterChunkHookForTests({}); });

    int publishes = 0;
    setPublishHookForTests([&publishes](const QString &, const QString &, int *errorCode) {
        ++publishes;
        if (publishes == 1) {
            if (errorCode)
                *errorCode = EXDEV;
            return false;
        }
        return true;
    });
    const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });

    bool removeCalled = false;
    setRemoveSourceHookForTests([&removeCalled](const QString &) {
        removeCalled = true;
        return false;
    });
    const auto resetRemove = qScopeGuard([] { setRemoveSourceHookForTests({}); });

    FileOps::Request req;
    req.kind = FileOps::Kind::Move;
    req.destinationDir = dstRoot.path();
    req.sources = QStringList{srcDir};

    auto run = prepareWorker(13, req);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    QVERIFY(rewriteOk.load());
    QVERIFY(rewroteOnce.load());
    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::Failed);
    QCOMPARE(results.at(0).detail, QStringLiteral("Origem alterada durante a cópia"));

    struct stat after{};
    QCOMPARE(::stat(QFile::encodeName(child).constData(), &after), 0);
    QCOMPARE(after.st_size, before.st_size);
    QCOMPARE(after.st_mtim.tv_sec, before.st_mtim.tv_sec);
    QCOMPARE(after.st_mtim.tv_nsec, before.st_mtim.tv_nsec);
    QCOMPARE(fileContents(child), rewritten);

    QVERIFY(!QFileInfo::exists(dstRoot.filePath(QStringLiteral("same"))));
    QVERIFY(!removeCalled);
    QVERIFY(!hasLeftoverTemp(dstRoot.path()));
}

void OperationsTest::folderGainsFileDuringCopyKeepsBoth()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());

    const QString srcDir = srcRoot.filePath(QStringLiteral("growing"));
    QVERIFY(QDir().mkpath(srcDir));
    QByteArray big(2 * 1024 * 1024 + 23, '\0');
    for (int i = 0; i < big.size(); ++i)
        big[i] = char(i % 251);
    const QByteArray initial("inicial");
    QVERIFY(writePayload(srcDir + QStringLiteral("/big.bin"), big));
    QVERIFY(writePayload(srcDir + QStringLiteral("/initial.txt"), initial));

    std::atomic<bool> addedOnce{false};
    setAfterChunkHookForTests([&] {
        if (addedOnce.exchange(true))
            return;
        writePayload(srcDir + QStringLiteral("/late.txt"), QByteArray("chegou-tarde"));
    });
    const auto resetChunk = qScopeGuard([] { setAfterChunkHookForTests({}); });

    int publishes = 0;
    setPublishHookForTests([&publishes](const QString &, const QString &, int *errorCode) {
        ++publishes;
        if (publishes == 1) {
            if (errorCode)
                *errorCode = EXDEV;
            return false;
        }
        return true;
    });
    const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });

    bool removeCalled = false;
    setRemoveSourceHookForTests([&removeCalled](const QString &) {
        removeCalled = true;
        return false;
    });
    const auto resetRemove = qScopeGuard([] { setRemoveSourceHookForTests({}); });

    FileOps::Request req;
    req.kind = FileOps::Kind::Move;
    req.destinationDir = dstRoot.path();
    req.sources = QStringList{srcDir};

    auto run = prepareWorker(14, req);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    QVERIFY(addedOnce.load());
    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::PublishedSourceChanged);

    const QString dstDir = dstRoot.filePath(QStringLiteral("growing"));
    QCOMPARE(fileContents(dstDir + QStringLiteral("/big.bin")).size(), big.size());
    QCOMPARE(fileContents(dstDir + QStringLiteral("/initial.txt")), initial);
    QVERIFY(!QFileInfo::exists(dstDir + QStringLiteral("/late.txt")));
    QVERIFY(QFileInfo::exists(srcDir + QStringLiteral("/late.txt")));
    QCOMPARE(fileContents(srcDir + QStringLiteral("/big.bin")), big);
    QVERIFY(!removeCalled);
    QVERIFY(!hasLeftoverTemp(dstRoot.path()));
}

void OperationsTest::fileAddedAfterVerificationIsPreserved()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());

    const QString srcDir = srcRoot.filePath(QStringLiteral("late-add"));
    QVERIFY(QDir().mkpath(srcDir));
    const QByteArray payload("copiado-antes-da-verificacao");
    const QByteArray late("acrescentado-depois-da-verificacao");
    QVERIFY(writePayload(srcDir + QStringLiteral("/original.txt"), payload));

    int publishes = 0;
    setPublishHookForTests([&publishes](const QString &, const QString &, int *errorCode) {
        if (++publishes == 1) {
            if (errorCode)
                *errorCode = EXDEV;
            return false;
        }
        return true;
    });
    const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });

    // Verificação concluída: a entrada acrescentada aqui não faz parte da árvore verificada.
    int verifications = 0;
    bool added = false;
    setVerifySourceHookForTests([&](const QString &path) {
        ++verifications;
        added = writePayload(QDir(path).filePath(QStringLiteral("late.txt")), late);
        return true;
    });
    const auto resetVerify = qScopeGuard([] { setVerifySourceHookForTests({}); });

    FileOps::Request req;
    req.kind = FileOps::Kind::Move;
    req.destinationDir = dstRoot.path();
    req.sources = QStringList{srcDir};

    auto run = prepareWorker(60, req);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    QCOMPARE(verifications, 1);
    QVERIFY(added);
    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QVERIFY(results.at(0).status != FileOps::Status::Done);
    QVERIFY(results.at(0).detail.startsWith(
        QStringLiteral("Cópia concluída, mas a origem não pôde ser removida por completo")));
    QVERIFY(QFileInfo::exists(srcDir + QStringLiteral("/late.txt")));
    QCOMPARE(fileContents(srcDir + QStringLiteral("/late.txt")), late);
    QVERIFY(!QFileInfo::exists(srcDir + QStringLiteral("/original.txt")));
    QCOMPARE(fileContents(dstRoot.filePath(QStringLiteral("late-add/original.txt"))), payload);
    QVERIFY(!QFileInfo::exists(dstRoot.filePath(QStringLiteral("late-add/late.txt"))));
    QVERIFY(!hasLeftoverTemp(dstRoot.path()));
}

void OperationsTest::entryReplacedAfterVerificationIsPreserved()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());

    const QString srcDir = srcRoot.filePath(QStringLiteral("replaced"));
    QVERIFY(QDir().mkpath(srcDir));
    const QByteArray original("copiado");
    const QByteArray replacement("substituido-depois-da-verificacao");
    const QString child = srcDir + QStringLiteral("/file.txt");
    QVERIFY(writePayload(child, original));

    int publishes = 0;
    setPublishHookForTests([&publishes](const QString &, const QString &, int *errorCode) {
        if (++publishes == 1) {
            if (errorCode)
                *errorCode = EXDEV;
            return false;
        }
        return true;
    });
    const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });

    bool replaced = false;
    setVerifySourceHookForTests([&](const QString &) {
        replaced = QFile::remove(child) && writePayload(child, replacement);
        return true;
    });
    const auto resetVerify = qScopeGuard([] { setVerifySourceHookForTests({}); });

    FileOps::Request req;
    req.kind = FileOps::Kind::Move;
    req.destinationDir = dstRoot.path();
    req.sources = QStringList{srcDir};

    auto run = prepareWorker(61, req);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    QVERIFY(replaced);
    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QVERIFY(results.at(0).status != FileOps::Status::Done);
    QVERIFY(QFileInfo::exists(child));
    QCOMPARE(fileContents(child), replacement);
    QCOMPARE(fileContents(dstRoot.filePath(QStringLiteral("replaced/file.txt"))), original);
    QVERIFY(!hasLeftoverTemp(dstRoot.path()));
}

void OperationsTest::exdevWithChangedSourceKeepsBoth()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());

    const QString srcDir = srcRoot.filePath(QStringLiteral("changed"));
    QVERIFY(QDir().mkpath(srcDir));
    const QByteArray payload("origem-preservada");
    QVERIFY(writePayload(srcDir + QStringLiteral("/file.bin"), payload));

    int publishes = 0;
    setPublishHookForTests([&publishes](const QString &, const QString &, int *errorCode) {
        ++publishes;
        if (publishes == 1) {
            if (errorCode)
                *errorCode = EXDEV;
            return false;
        }
        return true;
    });
    const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });

    QStringList verified;
    setVerifySourceHookForTests([&verified](const QString &path) {
        verified << path;
        return false;
    });
    const auto resetVerify = qScopeGuard([] { setVerifySourceHookForTests({}); });

    bool removeCalled = false;
    setRemoveSourceHookForTests([&removeCalled](const QString &) {
        removeCalled = true;
        return false;
    });
    const auto resetRemove = qScopeGuard([] { setRemoveSourceHookForTests({}); });

    FileOps::Request req;
    req.kind = FileOps::Kind::Move;
    req.destinationDir = dstRoot.path();
    req.sources = QStringList{srcDir};

    auto run = prepareWorker(15, req);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::PublishedSourceChanged);
    QVERIFY(verified.contains(srcDir));
    QCOMPARE(fileContents(srcDir + QStringLiteral("/file.bin")), payload);
    QCOMPARE(fileContents(dstRoot.filePath(QStringLiteral("changed/file.bin"))), payload);
    QVERIFY(!removeCalled);
    QVERIFY(!hasLeftoverTemp(dstRoot.path()));
}

void OperationsTest::sameInodeEditAfterVerificationPreservesNewSource()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());

    const QString srcDir = srcRoot.filePath(QStringLiteral("same-inode"));
    QVERIFY(QDir().mkpath(srcDir));
    const QString srcFile = srcDir + QStringLiteral("/file.bin");
    const QByteArray original(8 * 1024 * 1024, 'A');
    const QByteArray edited(original.size(), 'B');
    QVERIFY(writePayload(srcFile, original));

    struct stat before {};
    QVERIFY(::stat(QFile::encodeName(srcFile).constData(), &before) == 0);

    int publishes = 0;
    setPublishHookForTests([&publishes](const QString &, const QString &, int *errorCode) {
        if (++publishes == 1) {
            if (errorCode)
                *errorCode = EXDEV;
            return false;
        }
        return true;
    });
    const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });

    bool editedInHook = false;
    setVerifySourceHookForTests([&](const QString &) {
        QFile f(srcFile);
        if (!f.open(QIODevice::ReadWrite | QIODevice::ExistingOnly))
            return false;
        if (f.write(edited) != edited.size())
            return false;
        f.close();
        struct timespec times[2] = {{978307200, 0}, {978307200, 0}};
        ::utimensat(AT_FDCWD, QFile::encodeName(srcFile).constData(), times, 0);
        editedInHook = true;
        return true; // verificação "ok"; a remoção deve detectar a edição
    });
    const auto resetVerify = qScopeGuard([] { setVerifySourceHookForTests({}); });

    FileOps::Request req;
    req.kind = FileOps::Kind::Move;
    req.destinationDir = dstRoot.path();
    req.sources = QStringList{srcDir};

    auto run = prepareWorker(62, req);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    QVERIFY2(editedInHook, "hook edit failed");
    struct stat after {};
    QVERIFY(::stat(QFile::encodeName(srcFile).constData(), &after) == 0);
    QCOMPARE(after.st_dev, before.st_dev);
    QCOMPARE(after.st_ino, before.st_ino);

    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::SourceRemovalIncomplete);
    QVERIFY(QFileInfo::exists(srcFile));
    QCOMPARE(fileContents(srcFile), edited);
    QCOMPARE(fileContents(dstRoot.filePath(QStringLiteral("same-inode/file.bin"))), original);
    QVERIFY(!hasLeftoverTemp(dstRoot.path()));
}

void OperationsTest::removalFailureAfterPublishReportsExactMessage()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());

    const QString srcDir = srcRoot.filePath(QStringLiteral("keep-source"));
    QVERIFY(QDir().mkpath(srcDir));
    const QByteArray payload("copiado");
    QVERIFY(writePayload(srcDir + QStringLiteral("/inside.bin"), payload));

    int publishes = 0;
    setPublishHookForTests([&publishes](const QString &, const QString &, int *errorCode) {
        ++publishes;
        if (publishes == 1) {
            if (errorCode)
                *errorCode = EXDEV;
            return false;
        }
        return true;
    });
    const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });

    int removeCalls = 0;
    setRemoveSourceHookForTests([&removeCalls](const QString &) {
        ++removeCalls;
        return false;
    });
    const auto resetRemove = qScopeGuard([] { setRemoveSourceHookForTests({}); });

    FileOps::Request req;
    req.kind = FileOps::Kind::Move;
    req.destinationDir = dstRoot.path();
    req.sources = QStringList{srcDir};

    auto run = prepareWorker(16, req);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::SourceRemovalIncomplete);
    QCOMPARE(results.at(0).detail,
             QStringLiteral("Cópia concluída, mas a origem não pôde ser removida por completo"));
    QCOMPARE(removeCalls, 1);
    QCOMPARE(fileContents(srcDir + QStringLiteral("/inside.bin")), payload);
    QCOMPARE(fileContents(dstRoot.filePath(QStringLiteral("keep-source/inside.bin"))), payload);
    QVERIFY(!hasLeftoverTemp(dstRoot.path()));
}

void OperationsTest::publishedDirectoryChmodUsesDescriptorNotPath()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());

    const QString srcDir = srcRoot.filePath(QStringLiteral("dir"));
    QVERIFY(QDir().mkpath(srcDir));
    QVERIFY(writePayload(srcDir + QStringLiteral("/file.txt"), QByteArray("payload")));
    QVERIFY(::chmod(QFile::encodeName(srcDir).constData(), 0500) == 0);
    const auto restoreSrcPerm = qScopeGuard([&srcDir] {
        ::chmod(QFile::encodeName(srcDir).constData(), 0700);
    });

    int publishes = 0;
    setPublishHookForTests([&publishes](const QString &, const QString &, int *errorCode) {
        if (++publishes == 1) {
            if (errorCode)
                *errorCode = EXDEV;
            return false;
        }
        return true;
    });
    const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });

    QString movedAway;
    QString impostor;
    setAfterPublishHookForTests([&](const QString &published) {
        if (published != dstRoot.filePath(QStringLiteral("dir")))
            return;
        movedAway = dstRoot.filePath(QStringLiteral("moved-away"));
        impostor = published;
        if (::rename(QFile::encodeName(published).constData(), QFile::encodeName(movedAway).constData()) != 0)
            return;
        ::mkdir(QFile::encodeName(impostor).constData(), 0775);
        ::chmod(QFile::encodeName(impostor).constData(), 0775);
    });
    const auto resetAfterPublish = qScopeGuard([] { setAfterPublishHookForTests({}); });
    setRemoveSourceHookForTests([&](const QString &path) {
        ::chmod(QFile::encodeName(path).constData(), 0700);
        return QDir(path).removeRecursively();
    });
    const auto resetRemove = qScopeGuard([] { setRemoveSourceHookForTests({}); });

    FileOps::Request req;
    req.kind = FileOps::Kind::Move;
    req.destinationDir = dstRoot.path();
    req.sources = QStringList{srcDir};

    auto run = prepareWorker(63, req);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QVERIFY2(results.at(0).status == FileOps::Status::Done, qPrintable(results.at(0).detail));

    struct stat movedStat {};
    struct stat impostorStat {};
    QVERIFY(::stat(QFile::encodeName(movedAway).constData(), &movedStat) == 0);
    QVERIFY(::stat(QFile::encodeName(impostor).constData(), &impostorStat) == 0);
    QCOMPARE(int(movedStat.st_mode & 07777), 0500);
    QCOMPARE(int(impostorStat.st_mode & 07777), 0775);
    QVERIFY(!QFileInfo::exists(srcDir));
    QVERIFY(!hasLeftoverTemp(dstRoot.path()));

    ::chmod(QFile::encodeName(movedAway).constData(), 0700);
    ::chmod(QFile::encodeName(impostor).constData(), 0700);
}

void OperationsTest::extraEntryDuringCopyAbortsBeforePublish()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());

    const QString srcDir = srcRoot.filePath(QStringLiteral("tree"));
    QVERIFY(QDir().mkpath(srcDir));
    const QString bigFile = srcDir + QStringLiteral("/big.bin");
    const QString extraFile = srcDir + QStringLiteral("/extra.bin");
    QVERIFY(writePayload(bigFile, QByteArray(2 * 1024 * 1024 + 9, 'A')));

    int publishes = 0;
    setPublishHookForTests([&publishes](const QString &, const QString &, int *errorCode) {
        if (++publishes == 1) {
            if (errorCode)
                *errorCode = EXDEV;
            return false;
        }
        return true;
    });
    const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });

    bool addedBeforeListing = false;
    setEntryCopyHookForTests([&] {
        if (addedBeforeListing)
            return;
        if (writePayload(extraFile, QByteArray("acrescentada")))
            addedBeforeListing = true;
    });
    const auto resetEntry = qScopeGuard([] { setEntryCopyHookForTests({}); });

    bool restored = false;
    setVerifySourceHookForTests([&](const QString &) {
        if (!QFile::remove(extraFile))
            return false;
        restored = true;
        return true; // origem "íntegra": a entrada sobrou na árvore preparada
    });
    const auto resetVerify = qScopeGuard([] { setVerifySourceHookForTests({}); });

    FileOps::Request req;
    req.kind = FileOps::Kind::Move;
    req.destinationDir = dstRoot.path();
    req.sources = QStringList{srcDir};

    auto run = prepareWorker(73, req);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    QVERIFY2(addedBeforeListing, "a entrada nao entrou antes da listagem");
    QVERIFY(!restored); // abortou antes da verificacao pos-publicacao
    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::Failed);
    QCOMPARE(results.at(0).detail, QStringLiteral("Origem alterada durante a cópia"));
    QVERIFY(QFileInfo::exists(srcDir));
    QVERIFY(QFileInfo::exists(bigFile));
    QVERIFY(!QFileInfo::exists(dstRoot.filePath(QStringLiteral("tree"))));
    QVERIFY(!hasLeftoverTemp(dstRoot.path()));
}

void OperationsTest::swappedLinkForRegularDuringCopyAbortsBeforePublish()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());

    const QString srcLink = srcRoot.filePath(QStringLiteral("link.bin"));
    const QString heldLink = srcRoot.filePath(QStringLiteral("held-link"));
    const QByteArray originalTarget = QFile::encodeName(srcRoot.filePath(QStringLiteral("target.txt")));
    QVERIFY(::symlink(originalTarget.constData(), QFile::encodeName(srcLink).constData()) == 0);

    int publishes = 0;
    setPublishHookForTests([&publishes](const QString &, const QString &, int *errorCode) {
        if (++publishes == 1) {
            if (errorCode)
                *errorCode = EXDEV;
            return false;
        }
        return true;
    });
    const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });

    bool swapped = false;
    setEntryCopyHookForTests([&] {
        if (swapped)
            return;
        if (!QFile::rename(srcLink, heldLink))
            return;
        if (!writePayload(srcLink, QByteArray("arquivo-temporario")))
            return;
        swapped = true;
    });
    const auto resetEntry = qScopeGuard([] { setEntryCopyHookForTests({}); });

    bool restored = false;
    setVerifySourceHookForTests([&](const QString &) {
        if (!QFile::remove(srcLink) || !QFile::rename(heldLink, srcLink))
            return false;
        restored = true;
        return true;
    });
    const auto resetVerify = qScopeGuard([] { setVerifySourceHookForTests({}); });

    FileOps::Request req;
    req.kind = FileOps::Kind::Move;
    req.destinationDir = dstRoot.path();
    req.sources = QStringList{srcLink};

    auto run = prepareWorker(75, req);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    QVERIFY2(swapped, "o link nao foi trocado por arquivo antes da copia");
    QVERIFY(!restored);
    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::Failed);
    QCOMPARE(results.at(0).detail, QStringLiteral("Origem alterada durante a cópia"));
    QVERIFY(!QFileInfo::exists(dstRoot.filePath(QStringLiteral("link.bin"))));
    QVERIFY(!hasLeftoverTemp(dstRoot.path()));

    QVERIFY(QFile::remove(srcLink));
    QVERIFY(QFile::rename(heldLink, srcLink));
    QCOMPARE(linkTarget(srcLink), originalTarget);
}

void OperationsTest::changedLinkTargetDuringCopyAbortsBeforePublish()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());

    const QString srcLink = srcRoot.filePath(QStringLiteral("link.bin"));
    const QByteArray originalTarget = QFile::encodeName(srcRoot.filePath(QStringLiteral("alvo-a")));
    const QByteArray otherTarget = QFile::encodeName(srcRoot.filePath(QStringLiteral("alvo-b")));
    QVERIFY(::symlink(originalTarget.constData(), QFile::encodeName(srcLink).constData()) == 0);

    int publishes = 0;
    setPublishHookForTests([&publishes](const QString &, const QString &, int *errorCode) {
        if (++publishes == 1) {
            if (errorCode)
                *errorCode = EXDEV;
            return false;
        }
        return true;
    });
    const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });

    bool swapped = false;
    setEntryCopyHookForTests([&] {
        if (swapped)
            return;
        if (::unlink(QFile::encodeName(srcLink).constData()) != 0)
            return;
        if (::symlink(otherTarget.constData(), QFile::encodeName(srcLink).constData()) != 0)
            return;
        swapped = true;
    });
    const auto resetEntry = qScopeGuard([] { setEntryCopyHookForTests({}); });

    bool restored = false;
    setVerifySourceHookForTests([&](const QString &) {
        if (::unlink(QFile::encodeName(srcLink).constData()) != 0)
            return false;
        if (::symlink(originalTarget.constData(), QFile::encodeName(srcLink).constData()) != 0)
            return false;
        restored = true;
        return true;
    });
    const auto resetVerify = qScopeGuard([] { setVerifySourceHookForTests({}); });

    FileOps::Request req;
    req.kind = FileOps::Kind::Move;
    req.destinationDir = dstRoot.path();
    req.sources = QStringList{srcLink};

    auto run = prepareWorker(76, req);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    QVERIFY2(swapped, "o texto do link nao foi trocado antes da copia");
    QVERIFY(!restored);
    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::Failed);
    QCOMPARE(results.at(0).detail, QStringLiteral("Origem alterada durante a cópia"));
    QVERIFY(!QFileInfo::exists(dstRoot.filePath(QStringLiteral("link.bin"))));
    QVERIFY(!hasLeftoverTemp(dstRoot.path()));

    QVERIFY(::unlink(QFile::encodeName(srcLink).constData()) == 0);
    QVERIFY(::symlink(originalTarget.constData(), QFile::encodeName(srcLink).constData()) == 0);
    QCOMPARE(linkTarget(srcLink), originalTarget);
}

void OperationsTest::swappedRegularForLinkDuringCopyAbortsBeforePublish()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());

    const QString srcFile = srcRoot.filePath(QStringLiteral("file.bin"));
    const QString heldFile = srcRoot.filePath(QStringLiteral("held.bin"));
    const QString targetFile = srcRoot.filePath(QStringLiteral("target.txt"));
    const QByteArray original(2 * 1024 * 1024 + 13, 'A');
    QVERIFY(writePayload(srcFile, original));
    QVERIFY(writePayload(targetFile, QByteArray("alvo")));

    int publishes = 0;
    setPublishHookForTests([&publishes](const QString &, const QString &, int *errorCode) {
        if (++publishes == 1) {
            if (errorCode)
                *errorCode = EXDEV;
            return false;
        }
        return true;
    });
    const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });

    bool swapped = false;
    setEntryCopyHookForTests([&] {
        if (swapped)
            return;
        if (!QFile::rename(srcFile, heldFile))
            return;
        if (::symlink(QFile::encodeName(targetFile).constData(),
                      QFile::encodeName(srcFile).constData()) != 0) {
            QFile::rename(heldFile, srcFile);
            return;
        }
        swapped = true; // mesmo inode preservado em heldFile
    });
    const auto resetEntry = qScopeGuard([] { setEntryCopyHookForTests({}); });

    bool restored = false;
    setVerifySourceHookForTests([&](const QString &) {
        if (!QFile::remove(srcFile) || !QFile::rename(heldFile, srcFile))
            return false;
        restored = true;
        return true; // origem "íntegra": o tipo mudou só durante a cópia
    });
    const auto resetVerify = qScopeGuard([] { setVerifySourceHookForTests({}); });

    FileOps::Request req;
    req.kind = FileOps::Kind::Move;
    req.destinationDir = dstRoot.path();
    req.sources = QStringList{srcFile};

    auto run = prepareWorker(74, req);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    QVERIFY2(swapped, "o item nao foi trocado por link antes da copia");
    QVERIFY(!restored); // abortou antes da verificacao pos-publicacao
    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::Failed);
    QCOMPARE(results.at(0).detail, QStringLiteral("Origem alterada durante a cópia"));
    QVERIFY(!QFileInfo::exists(dstRoot.filePath(QStringLiteral("file.bin"))));
    QVERIFY(!hasLeftoverTemp(dstRoot.path()));

    // O hook de entry moveu o arquivo original para heldFile; devolver o nome e
    // conferir os bytes prova que a origem nao foi apagada.
    QVERIFY(QFile::remove(srcFile));
    QVERIFY(QFile::rename(heldFile, srcFile));
    QCOMPARE(fileContents(srcFile), original);
}

void OperationsTest::missingSnapshotEntryDuringCopyAbortsBeforePublish()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());

    const QString srcDir = srcRoot.filePath(QStringLiteral("tree"));
    QVERIFY(QDir().mkpath(srcDir));
    const QString bigFile = srcDir + QStringLiteral("/big.bin");
    const QString lateFile = srcDir + QStringLiteral("/late.bin");
    const QString heldFile = srcRoot.filePath(QStringLiteral("held.bin"));
    const QByteArray big(2 * 1024 * 1024 + 17, 'A');
    const QByteArray late("chegou-antes");
    QVERIFY(writePayload(bigFile, big));
    QVERIFY(writePayload(lateFile, late));

    int publishes = 0;
    setPublishHookForTests([&publishes](const QString &, const QString &, int *errorCode) {
        if (++publishes == 1) {
            if (errorCode)
                *errorCode = EXDEV;
            return false;
        }
        return true;
    });
    const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });

    bool removedDuringCopy = false;
    setEntryCopyHookForTests([&] {
        if (removedDuringCopy)
            return;
        if (QFile::rename(lateFile, heldFile))
            removedDuringCopy = true;
    });
    const auto resetChunks = qScopeGuard([] { setEntryCopyHookForTests({}); });

    bool restored = false;
    setVerifySourceHookForTests([&](const QString &) {
        if (!QFile::rename(heldFile, lateFile)) // mesmo inode, conteúdo e mtime
            return false;
        restored = true;
        return true; // origem "íntegra": a entrada faltou na árvore preparada
    });
    const auto resetVerify = qScopeGuard([] { setVerifySourceHookForTests({}); });

    FileOps::Request req;
    req.kind = FileOps::Kind::Move;
    req.destinationDir = dstRoot.path();
    req.sources = QStringList{srcDir};

    auto run = prepareWorker(72, req);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    QVERIFY2(removedDuringCopy, "a entrada nao saiu durante a copia");
    QVERIFY(!restored); // abortou antes da verificacao pos-publicacao
    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::Failed);
    QCOMPARE(results.at(0).detail, QStringLiteral("Origem alterada durante a cópia"));
    QVERIFY(QFileInfo::exists(srcDir));
    QVERIFY(QFileInfo::exists(bigFile));
    QVERIFY(!QFileInfo::exists(dstRoot.filePath(QStringLiteral("tree"))));
    QVERIFY(!hasLeftoverTemp(dstRoot.path()));
}

void OperationsTest::copiedBytesDivergenceBeforePublishPreservesSource()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());

    const QString srcFile = srcRoot.filePath(QStringLiteral("file.bin"));
    const int chunkSize = 1024 * 1024;
    const QByteArray original(chunkSize + 64, 'A');
    QVERIFY(writePayload(srcFile, original));

    struct stat before {};
    QVERIFY(::stat(QFile::encodeName(srcFile).constData(), &before) == 0);

    int publishes = 0;
    setPublishHookForTests([&publishes](const QString &, const QString &, int *errorCode) {
        if (++publishes == 1) {
            if (errorCode)
                *errorCode = EXDEV;
            return false;
        }
        return true;
    });
    const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });

    int chunks = 0;
    bool editedDuringCopy = false;
    setAfterChunkHookForTests([&] {
        if (chunks++ != 0)
            return;
        QFile f(srcFile);
        if (!f.open(QIODevice::ReadWrite | QIODevice::ExistingOnly))
            return;
        if (!f.seek(chunkSize))
            return;
        if (f.write(QByteArray(64, 'B')) == 64)
            editedDuringCopy = true;
    });
    const auto resetChunks = qScopeGuard([] { setAfterChunkHookForTests({}); });

    bool restored = false;
    setVerifySourceHookForTests([&](const QString &) {
        QFile f(srcFile);
        if (!f.open(QIODevice::WriteOnly | QIODevice::ExistingOnly))
            return false;
        if (f.write(original) != original.size())
            return false;
        f.close();
        if (!restoreTimes(srcFile, before))
            return false;
        restored = true;
        return true; // origem "íntegra": a divergência está nos bytes copiados
    });
    const auto resetVerify = qScopeGuard([] { setVerifySourceHookForTests({}); });

    FileOps::Request req;
    req.kind = FileOps::Kind::Move;
    req.destinationDir = dstRoot.path();
    req.sources = QStringList{srcFile};

    auto run = prepareWorker(70, req);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    QVERIFY2(editedDuringCopy, "a origem nao foi alterada durante a copia");
    QVERIFY(!restored); // abortou antes da verificacao pos-publicacao
    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::Failed);
    QCOMPARE(results.at(0).detail, QStringLiteral("Origem alterada durante a cópia"));
    QVERIFY(QFileInfo::exists(srcFile));
    QByteArray edited = original;
    edited.replace(chunkSize, 64, QByteArray(64, 'B'));
    QCOMPARE(fileContents(srcFile), edited);
    QVERIFY(!QFileInfo::exists(dstRoot.filePath(QStringLiteral("file.bin"))));
    QVERIFY(!hasLeftoverTemp(dstRoot.path()));
}

void OperationsTest::copiedBytesDivergenceInsideDirectoryPreservesSource()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());

    const QString srcDir = srcRoot.filePath(QStringLiteral("tree"));
    const QString nestedDir = srcDir + QStringLiteral("/sub");
    QVERIFY(QDir().mkpath(nestedDir));
    const QString srcFile = nestedDir + QStringLiteral("/file.bin");
    const QString sibling = nestedDir + QStringLiteral("/sibling.bin");
    const int chunkSize = 1024 * 1024;
    const QByteArray original(chunkSize + 32, 'A');
    QVERIFY(writePayload(srcFile, original));
    QVERIFY(writePayload(sibling, QByteArray("irmao")));

    struct stat before {};
    QVERIFY(::stat(QFile::encodeName(srcFile).constData(), &before) == 0);

    int publishes = 0;
    setPublishHookForTests([&publishes](const QString &, const QString &, int *errorCode) {
        if (++publishes == 1) {
            if (errorCode)
                *errorCode = EXDEV;
            return false;
        }
        return true;
    });
    const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });

    int chunks = 0;
    bool editedDuringCopy = false;
    setAfterChunkHookForTests([&] {
        if (chunks++ != 0)
            return;
        QFile f(srcFile);
        if (!f.open(QIODevice::ReadWrite | QIODevice::ExistingOnly))
            return;
        if (!f.seek(chunkSize))
            return;
        if (f.write(QByteArray(32, 'B')) == 32)
            editedDuringCopy = true;
    });
    const auto resetChunks = qScopeGuard([] { setAfterChunkHookForTests({}); });

    bool restored = false;
    setVerifySourceHookForTests([&](const QString &) {
        QFile f(srcFile);
        if (!f.open(QIODevice::WriteOnly | QIODevice::ExistingOnly))
            return false;
        if (f.write(original) != original.size())
            return false;
        f.close();
        if (!restoreTimes(srcFile, before))
            return false;
        restored = true;
        return true;
    });
    const auto resetVerify = qScopeGuard([] { setVerifySourceHookForTests({}); });

    FileOps::Request req;
    req.kind = FileOps::Kind::Move;
    req.destinationDir = dstRoot.path();
    req.sources = QStringList{srcDir};

    auto run = prepareWorker(71, req);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    QVERIFY2(editedDuringCopy, "a origem nao foi alterada durante a copia");
    QVERIFY(!restored); // abortou antes da verificacao pos-publicacao
    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::Failed);
    QCOMPARE(results.at(0).detail, QStringLiteral("Origem alterada durante a cópia"));
    QVERIFY(QFileInfo::exists(srcFile));
    QVERIFY(QFileInfo::exists(sibling));
    QByteArray edited = original;
    edited.replace(chunkSize, 32, QByteArray(32, 'B'));
    QCOMPARE(fileContents(srcFile), edited);
    QCOMPARE(fileContents(sibling), QByteArray("irmao"));
    QVERIFY(!QFileInfo::exists(dstRoot.filePath(QStringLiteral("tree"))));
    QVERIFY(!hasLeftoverTemp(dstRoot.path()));
}

void OperationsTest::samePathMoveIsNoOpAndFolderIntoItselfIsRejected()
{
    QTemporaryDir srcRoot;
    QVERIFY(srcRoot.isValid());

    const QString noop = srcRoot.filePath(QStringLiteral("noop.bin"));
    const QByteArray payload("inalterado");
    QVERIFY(writePayload(noop, payload));

    int publishes = 0;
    int chunks = 0;
    setPublishHookForTests([&publishes](const QString &, const QString &, int *) {
        ++publishes;
        return true;
    });
    setAfterChunkHookForTests([&chunks] { ++chunks; });
    const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });
    const auto resetChunk = qScopeGuard([] { setAfterChunkHookForTests({}); });

    FileOps::Request same;
    same.kind = FileOps::Kind::Move;
    same.destinationDir = srcRoot.path();
    same.sources = QStringList{noop};

    auto sameRun = prepareWorker(17, same);
    QSignalSpy finishedSpy(sameRun->worker, &BatchWorker::finished);
    startWorker(*sameRun);
    QVERIFY(finishedSpy.wait(10000));
    sameRun->thread.quit();
    sameRun->thread.wait(5000);

    auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::NoOp);
    QCOMPARE(publishes, 0);
    QCOMPARE(chunks, 0);
    QCOMPARE(fileContents(noop), payload);

    setPublishHookForTests({});
    setAfterChunkHookForTests({});
    publishes = 0;
    chunks = 0;
    setPublishHookForTests([&publishes](const QString &, const QString &, int *) {
        ++publishes;
        return true;
    });
    setAfterChunkHookForTests([&chunks] { ++chunks; });

    const QString outer = srcRoot.filePath(QStringLiteral("outer"));
    QVERIFY(QDir().mkpath(outer + QStringLiteral("/child")));
    QVERIFY(writePayload(outer + QStringLiteral("/child/file.txt"), QByteArray("filho")));

    FileOps::Request inside;
    inside.kind = FileOps::Kind::Move;
    inside.destinationDir = outer;
    inside.sources = QStringList{outer};

    auto insideRun = prepareWorker(18, inside);
    QSignalSpy insideSpy(insideRun->worker, &BatchWorker::finished);
    startWorker(*insideRun);
    QVERIFY(insideSpy.wait(10000));
    insideRun->thread.quit();
    insideRun->thread.wait(5000);

    results = insideSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::Failed);
    QVERIFY(results.at(0).detail.contains(QStringLiteral("si"), Qt::CaseInsensitive));
    QCOMPARE(publishes, 0);
    QCOMPARE(chunks, 0);
    QVERIFY(!QFileInfo::exists(outer + QStringLiteral("/outer")));
    QCOMPARE(fileContents(outer + QStringLiteral("/child/file.txt")), QByteArray("filho"));
    QVERIFY(!hasLeftoverTemp(srcRoot.path()));
}

void OperationsTest::readOnlyFolderCollisionRemovesStagingWithoutTouchingDestination()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());

    const QString srcDir = srcRoot.filePath(QStringLiteral("locked"));
    QVERIFY(QDir().mkpath(srcDir));
    const QByteArray payload("origem-preservada");
    QVERIFY(writePayload(srcDir + QStringLiteral("/child.bin"), payload));
    QCOMPARE(::chmod(QFile::encodeName(srcDir).constData(), 0500), 0);
    const auto restoreSource = qScopeGuard([&srcDir] {
        ::chmod(QFile::encodeName(srcDir).constData(), 0700);
    });

    const QString existing = dstRoot.filePath(QStringLiteral("locked"));
    QVERIFY(QDir().mkpath(existing));
    QVERIFY(writePayload(existing + QStringLiteral("/preexisting.txt"), QByteArray("destino-original")));

    FileOps::Request req;
    req.kind = FileOps::Kind::Copy;
    req.destinationDir = dstRoot.path();
    req.sources = QStringList{srcDir};

    auto run = prepareWorker(19, req);
    setConflictPendingHookForTests(
        [state = run->state] { FileOps::answerConflict(state, ConflictChoice::Skip, false); });
    const auto resetConflict = qScopeGuard([] { setConflictPendingHookForTests({}); });
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::Skipped);
    QCOMPARE(results.at(0).detail, QStringLiteral("Já existe um arquivo com esse nome. Escolha outro nome."));
    QCOMPARE(fileContents(existing + QStringLiteral("/preexisting.txt")), QByteArray("destino-original"));
    QCOMPARE(fileContents(srcDir + QStringLiteral("/child.bin")), payload);
    QVERIFY(!hasLeftoverTemp(dstRoot.path()));
}

void OperationsTest::exdevMoveOfReadOnlyFolderRemovesSource()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());

    const QString finalDir = dstRoot.filePath(QStringLiteral("locked-move"));
    const auto restoreDest = qScopeGuard([&finalDir] {
        if (QFileInfo::exists(finalDir))
            ::chmod(QFile::encodeName(finalDir).constData(), 0700);
    });

    const QString srcDir = srcRoot.filePath(QStringLiteral("locked-move"));
    QVERIFY(QDir().mkpath(srcDir));
    const QByteArray payload("mover-pasta-somente-leitura");
    QVERIFY(writePayload(srcDir + QStringLiteral("/child.bin"), payload));
    QCOMPARE(::chmod(QFile::encodeName(srcDir).constData(), 0500), 0);
    const auto restoreSource = qScopeGuard([&srcDir] {
        if (QFileInfo::exists(srcDir))
            ::chmod(QFile::encodeName(srcDir).constData(), 0700);
    });

    int publishes = 0;
    setPublishHookForTests([&publishes](const QString &, const QString &, int *errorCode) {
        ++publishes;
        if (publishes == 1) {
            if (errorCode)
                *errorCode = EXDEV;
            return false;
        }
        return true;
    });
    const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });

    FileOps::Request req;
    req.kind = FileOps::Kind::Move;
    req.destinationDir = dstRoot.path();
    req.sources = QStringList{srcDir};

    auto run = prepareWorker(20, req);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::Done);
    QCOMPARE(results.at(0).detail, QString());
    QVERIFY(publishes >= 2);
    QCOMPARE(fileContents(dstRoot.filePath(QStringLiteral("locked-move/child.bin"))), payload);
    QVERIFY(!QFileInfo::exists(srcDir));
    QVERIFY(!hasLeftoverTemp(dstRoot.path()));
}

void OperationsTest::folderIntoItselfThroughSymlinkIsRejected()
{
    QTemporaryDir srcRoot;
    QVERIFY(srcRoot.isValid());

    const QString srcDir = srcRoot.filePath(QStringLiteral("outer"));
    QVERIFY(QDir().mkpath(srcDir + QStringLiteral("/child")));
    const QByteArray payload("filho");
    QVERIFY(writePayload(srcDir + QStringLiteral("/child/file.txt"), payload));

    const QString alias = srcRoot.filePath(QStringLiteral("alias"));
    QCOMPARE(::symlink(QFile::encodeName(srcDir).constData(), QFile::encodeName(alias).constData()), 0);

    int publishes = 0;
    int chunks = 0;
    setPublishHookForTests([&publishes](const QString &, const QString &, int *) {
        ++publishes;
        return true;
    });
    setAfterChunkHookForTests([&chunks] { ++chunks; });
    const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });
    const auto resetChunk = qScopeGuard([] { setAfterChunkHookForTests({}); });

    FileOps::Request req;
    req.kind = FileOps::Kind::Move;
    req.destinationDir = alias;
    req.sources = QStringList{srcDir};

    auto run = prepareWorker(21, req);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::Failed);
    QVERIFY(results.at(0).detail.contains(QStringLiteral("dentro de si"), Qt::CaseInsensitive));
    QCOMPARE(publishes, 0);
    QCOMPARE(chunks, 0);
    QCOMPARE(fileContents(srcDir + QStringLiteral("/child/file.txt")), payload);
    QVERIFY(!hasLeftoverTemp(srcRoot.path()));
}

void OperationsTest::conflictWaitsThenSkipContinuesBatch()
{
    QTemporaryDir srcDir;
    QTemporaryDir dstDir;
    QVERIFY(srcDir.isValid());
    QVERIFY(dstDir.isValid());

    const QByteArray payloadA("origem-a");
    const QByteArray payloadB("origem-b");
    const QByteArray preexisting("destino-original");
    const QString srcA = srcDir.filePath(QStringLiteral("a.txt"));
    const QString srcB = srcDir.filePath(QStringLiteral("b.txt"));
    QVERIFY(writePayload(srcA, payloadA));
    QVERIFY(writePayload(srcB, payloadB));
    const QString destA = dstDir.filePath(QStringLiteral("a.txt"));
    QVERIFY(writePayload(destA, preexisting));

    FileOps::Request req;
    req.kind = FileOps::Kind::Copy;
    req.destinationDir = dstDir.path();
    req.sources = QStringList{srcA, srcB};

    auto run = prepareWorker(30, req);
    ConflictProbe probe;
    installConflictProbe(probe);
    const auto resetConflict = qScopeGuard([] { setConflictPendingHookForTests({}); });
    const auto releaseProbe = qScopeGuard([&probe] { probe.release.store(true); });

    QSignalSpy conflictSpy(run->worker, &BatchWorker::conflict);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QTRY_VERIFY_WITH_TIMEOUT(probe.calls.load() >= 1, 3000);
    QCOMPARE(probe.calls.load(), 1);
    QTRY_VERIFY_WITH_TIMEOUT(conflictSpy.count() == 1, 1000);
    QCOMPARE(conflictSpy.at(0).at(1).toString(), srcA);
    QCOMPARE(conflictSpy.at(0).at(2).toString(), destA);

    // O worker está parado: nada é publicado nem removido até a resposta.
    QCOMPARE(finishedSpy.count(), 0);
    QCOMPARE(fileContents(destA), preexisting);
    QCOMPARE(fileContents(srcA), payloadA);
    QVERIFY(!hasLeftoverTemp(dstDir.path()));

    FileOps::answerConflict(run->state, ConflictChoice::Skip, false);
    probe.release.store(true);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    QCOMPARE(finishedSpy.count(), 1);
    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 2);
    QCOMPARE(results.at(0).status, FileOps::Status::Skipped);
    QCOMPARE(results.at(1).status, FileOps::Status::Done);
    QCOMPARE(fileContents(destA), preexisting);
    QCOMPARE(fileContents(srcA), payloadA);
    QCOMPARE(fileContents(dstDir.filePath(QStringLiteral("b.txt"))), payloadB);
    QVERIFY(!QFileInfo::exists(dstDir.filePath(QStringLiteral("a (2).txt"))));
    QVERIFY(!hasLeftoverTemp(dstDir.path()));
}

void OperationsTest::cancelWhileWaitingForConflictWakesWorker()
{
    QTemporaryDir srcDir;
    QTemporaryDir dstDir;
    QVERIFY(srcDir.isValid());
    QVERIFY(dstDir.isValid());

    const QByteArray payload("origem-intacta");
    const QByteArray preexisting("destino-original");
    const QString src = srcDir.filePath(QStringLiteral("wait.txt"));
    QVERIFY(writePayload(src, payload));
    const QString dest = dstDir.filePath(QStringLiteral("wait.txt"));
    QVERIFY(writePayload(dest, preexisting));

    FileOps::Request req;
    req.kind = FileOps::Kind::Copy;
    req.destinationDir = dstDir.path();
    req.sources = QStringList{src};

    auto run = prepareWorker(31, req);
    ConflictProbe probe;
    installConflictProbe(probe);
    const auto resetConflict = qScopeGuard([] { setConflictPendingHookForTests({}); });
    const auto releaseProbe = qScopeGuard([&probe] { probe.release.store(true); });

    int publishes = 0;
    setPublishHookForTests([&publishes](const QString &, const QString &, int *) {
        ++publishes;
        return true;
    });
    const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });

    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QTRY_VERIFY_WITH_TIMEOUT(probe.calls.load() >= 1, 3000);
    QCOMPARE(finishedSpy.count(), 0);

    FileOps::requestCancel(run->state);
    probe.release.store(true);
    QVERIFY(finishedSpy.wait(10000)); // sem publicação a espera teria durado mais que o timeout
    run->thread.quit();
    run->thread.wait(5000);

    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::Canceled);
    QCOMPARE(publishes, 0);
    QCOMPARE(fileContents(src), payload);
    QCOMPARE(fileContents(dest), preexisting);
    QVERIFY(!hasLeftoverTemp(dstDir.path()));
}

void OperationsTest::keepBothRaceRetriesAndReportsEffectiveName()
{
    QTemporaryDir srcDir;
    QTemporaryDir dstDir;
    QVERIFY(srcDir.isValid());
    QVERIFY(dstDir.isValid());

    const QByteArray payload("origem");
    const QByteArray preexisting("destino-original");
    const QString src = srcDir.filePath(QStringLiteral("item.txt"));
    QVERIFY(writePayload(src, payload));
    const QString dest = dstDir.filePath(QStringLiteral("item.txt"));
    QVERIFY(writePayload(dest, preexisting));

    FileOps::Request req;
    req.kind = FileOps::Kind::Copy;
    req.destinationDir = dstDir.path();
    req.sources = QStringList{src};

    auto run = prepareWorker(32, req);
    ConflictProbe probe;
    installConflictProbe(probe);
    const auto resetConflict = qScopeGuard([] { setConflictPendingHookForTests({}); });
    const auto releaseProbe = qScopeGuard([&probe] { probe.release.store(true); });

    QStringList attempted;
    setPublishHookForTests([&attempted](const QString &, const QString &to, int *errorCode) {
        attempted << to;
        if (QFileInfo(to).fileName() == QStringLiteral("item (2).txt")) {
            if (errorCode)
                *errorCode = EEXIST;
            return false; // outra processo tomou o primeiro nome livre
        }
        return true;
    });
    const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });

    QSignalSpy conflictSpy(run->worker, &BatchWorker::conflict);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QTRY_VERIFY_WITH_TIMEOUT(probe.calls.load() >= 1, 3000);
    QCOMPARE(conflictSpy.count(), 1);
    FileOps::answerConflict(run->state, ConflictChoice::KeepBoth, false);
    probe.release.store(true);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::Done);
    QCOMPARE(results.at(0).destination, dstDir.filePath(QStringLiteral("item (3).txt")));
    QVERIFY(attempted.contains(dstDir.filePath(QStringLiteral("item (2).txt"))));
    QVERIFY(attempted.contains(dstDir.filePath(QStringLiteral("item (3).txt"))));
    QCOMPARE(fileContents(results.at(0).destination), payload);
    QCOMPARE(fileContents(dest), preexisting);
    QCOMPARE(fileContents(src), payload);
    QVERIFY(!hasLeftoverTemp(dstDir.path()));
}

void OperationsTest::keepBothRaceWithBrokenSymlinkDestination()
{
    QTemporaryDir srcDir;
    QTemporaryDir dstDir;
    QVERIFY(srcDir.isValid());
    QVERIFY(dstDir.isValid());

    const QByteArray payload("origem");
    const QByteArray brokenTarget("nao-existe");
    const QString src = srcDir.filePath(QStringLiteral("link.txt"));
    QVERIFY(writePayload(src, payload));
    const QString dest = dstDir.filePath(QStringLiteral("link.txt"));
    QCOMPARE(::symlink(brokenTarget.constData(), QFile::encodeName(dest).constData()), 0);

    FileOps::Request req;
    req.kind = FileOps::Kind::Copy;
    req.destinationDir = dstDir.path();
    req.sources = QStringList{src};

    auto run = prepareWorker(33, req);
    ConflictProbe probe;
    installConflictProbe(probe);
    const auto resetConflict = qScopeGuard([] { setConflictPendingHookForTests({}); });
    const auto releaseProbe = qScopeGuard([&probe] { probe.release.store(true); });

    QSignalSpy conflictSpy(run->worker, &BatchWorker::conflict);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QTRY_VERIFY_WITH_TIMEOUT(probe.calls.load() >= 1, 3000);
    QCOMPARE(conflictSpy.count(), 1);
    QCOMPARE(conflictSpy.at(0).at(2).toString(), dest);
    FileOps::answerConflict(run->state, ConflictChoice::KeepBoth, false);
    probe.release.store(true);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::Done);
    QCOMPARE(results.at(0).destination, dstDir.filePath(QStringLiteral("link (2).txt")));
    QCOMPARE(fileContents(results.at(0).destination), payload);
    QVERIFY(QFileInfo(dest).isSymLink());
    QCOMPARE(linkTarget(dest), brokenTarget);
    QVERIFY(!hasLeftoverTemp(dstDir.path()));
}

void OperationsTest::destinationCreatedDuringCopyTriggersConflict()
{
    QTemporaryDir srcDir;
    QTemporaryDir dstDir;
    QVERIFY(srcDir.isValid());
    QVERIFY(dstDir.isValid());

    QByteArray payload(2 * 1024 * 1024 + 17, '\0');
    for (int i = 0; i < payload.size(); ++i)
        payload[i] = char(i % 251);
    const QString src = srcDir.filePath(QStringLiteral("race.bin"));
    QVERIFY(writePayload(src, payload));
    const QString dest = dstDir.filePath(QStringLiteral("race.bin"));
    const QByteArray arrived("criado-durante-copia");

    std::atomic<bool> createdOnce{false};
    setAfterChunkHookForTests([&] {
        if (createdOnce.exchange(true))
            return;
        writePayload(dest, arrived);
    });
    const auto resetChunk = qScopeGuard([] { setAfterChunkHookForTests({}); });

    FileOps::Request req;
    req.kind = FileOps::Kind::Copy;
    req.destinationDir = dstDir.path();
    req.sources = QStringList{src};

    auto run = prepareWorker(34, req);
    ConflictProbe probe;
    installConflictProbe(probe);
    const auto resetConflict = qScopeGuard([] { setConflictPendingHookForTests({}); });
    const auto releaseProbe = qScopeGuard([&probe] { probe.release.store(true); });

    QSignalSpy conflictSpy(run->worker, &BatchWorker::conflict);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QTRY_VERIFY_WITH_TIMEOUT(probe.calls.load() >= 1, 5000);
    QVERIFY(createdOnce.load());
    QTRY_VERIFY_WITH_TIMEOUT(conflictSpy.count() == 1, 1000);
    QCOMPARE(conflictSpy.at(0).at(2).toString(), dest);
    QCOMPARE(finishedSpy.count(), 0);
    QCOMPARE(fileContents(dest), arrived);
    QCOMPARE(fileContents(src), payload);

    FileOps::answerConflict(run->state, ConflictChoice::Skip, false);
    probe.release.store(true);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::Skipped);
    QCOMPARE(fileContents(dest), arrived);
    QCOMPARE(fileContents(src), payload);
    QVERIFY(!hasLeftoverTemp(dstDir.path()));
}

void OperationsTest::keepBothSameFilesystemRenamesDirectlyWithoutTemp()
{
    QTemporaryDir srcDir;
    QTemporaryDir dstDir;
    QVERIFY(srcDir.isValid());
    QVERIFY(dstDir.isValid());

    const QByteArray payload("mover-direto");
    const QByteArray preexisting("destino-original");
    const QString src = srcDir.filePath(QStringLiteral("move.txt"));
    QVERIFY(writePayload(src, payload));
    const QString dest = dstDir.filePath(QStringLiteral("move.txt"));
    QVERIFY(writePayload(dest, preexisting));

    FileOps::Request req;
    req.kind = FileOps::Kind::Move;
    req.destinationDir = dstDir.path();
    req.sources = QStringList{src};

    auto run = prepareWorker(35, req);
    ConflictProbe probe;
    installConflictProbe(probe);
    const auto resetConflict = qScopeGuard([] { setConflictPendingHookForTests({}); });
    const auto releaseProbe = qScopeGuard([&probe] { probe.release.store(true); });

    QStringList attempted;
    setPublishHookForTests([&attempted](const QString &from, const QString &to, int *) {
        attempted << from + QStringLiteral(" -> ") + to;
        return true;
    });
    const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });

    int removals = 0;
    setRemoveSourceHookForTests([&removals](const QString &) {
        ++removals;
        return true;
    });
    const auto resetRemove = qScopeGuard([] { setRemoveSourceHookForTests({}); });

    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QTRY_VERIFY_WITH_TIMEOUT(probe.calls.load() >= 1, 3000);
    FileOps::answerConflict(run->state, ConflictChoice::KeepBoth, false);
    probe.release.store(true);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::Done);
    const QString effective = dstDir.filePath(QStringLiteral("move (2).txt"));
    QCOMPARE(results.at(0).destination, effective);
    QCOMPARE(attempted.size(), 1);
    QCOMPARE(attempted.at(0), src + QStringLiteral(" -> ") + effective);
    QCOMPARE(removals, 0);
    QCOMPARE(fileContents(effective), payload);
    QCOMPARE(fileContents(dest), preexisting);
    QVERIFY(!QFileInfo::exists(src));
    QVERIFY(!hasLeftoverTemp(dstDir.path()));
}

void OperationsTest::applyToRestIsScopedToOneBatch()
{
    QTemporaryDir srcDir;
    QTemporaryDir dstDir;
    QVERIFY(srcDir.isValid());
    QVERIFY(dstDir.isValid());

    const QByteArray first("primeiro");
    const QByteArray second("segundo");
    const QByteArray third("terceiro");
    const QByteArray preexisting("destino-original");
    const QString srcA = srcDir.filePath(QStringLiteral("one.txt"));
    const QString srcB = srcDir.filePath(QStringLiteral("two.txt"));
    const QString srcC = srcDir.filePath(QStringLiteral("three.txt"));
    QVERIFY(writePayload(srcA, first));
    QVERIFY(writePayload(srcB, second));
    QVERIFY(writePayload(srcC, third));
    QVERIFY(writePayload(dstDir.filePath(QStringLiteral("one.txt")), preexisting));
    QVERIFY(writePayload(dstDir.filePath(QStringLiteral("two.txt")), preexisting));
    QVERIFY(writePayload(dstDir.filePath(QStringLiteral("three.txt")), preexisting));

    FileOps::Request batch1;
    batch1.kind = FileOps::Kind::Copy;
    batch1.destinationDir = dstDir.path();
    batch1.sources = QStringList{srcA, srcB};

    ConflictProbe probe;
    installConflictProbe(probe);
    const auto resetConflict = qScopeGuard([] { setConflictPendingHookForTests({}); });
    const auto releaseProbe = qScopeGuard([&probe] { probe.release.store(true); });

    auto run = prepareWorker(36, batch1);
    QSignalSpy conflictSpy1(run->worker, &BatchWorker::conflict);
    QSignalSpy finishedSpy1(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QTRY_VERIFY_WITH_TIMEOUT(probe.calls.load() >= 1, 3000);
    QCOMPARE(conflictSpy1.count(), 1);
    FileOps::answerConflict(run->state, ConflictChoice::KeepBoth, true);
    probe.release.store(true);
    QVERIFY(finishedSpy1.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    QCOMPARE(probe.calls.load(), 1); // o segundo item não pergunta novamente
    const auto results1 = finishedSpy1.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results1.size(), 2);
    QCOMPARE(results1.at(0).status, FileOps::Status::Done);
    QCOMPARE(results1.at(1).status, FileOps::Status::Done);
    QCOMPARE(results1.at(0).destination, dstDir.filePath(QStringLiteral("one (2).txt")));
    QCOMPARE(results1.at(1).destination, dstDir.filePath(QStringLiteral("two (2).txt")));
    {
        QMutexLocker locker(&run->state->mutex);
        QVERIFY(!run->state->applyToRest);
    }

    probe.release.store(false);
    FileOps::Request batch2;
    batch2.kind = FileOps::Kind::Copy;
    batch2.destinationDir = dstDir.path();
    batch2.sources = QStringList{srcC};

    auto next = prepareWorker(37, batch2, run->state);
    QSignalSpy conflictSpy2(next->worker, &BatchWorker::conflict);
    QSignalSpy finishedSpy2(next->worker, &BatchWorker::finished);
    startWorker(*next);
    QTRY_VERIFY_WITH_TIMEOUT(probe.calls.load() >= 2, 3000);
    QCOMPARE(conflictSpy2.count(), 1);
    FileOps::answerConflict(next->state, ConflictChoice::Skip, false);
    probe.release.store(true);
    QVERIFY(finishedSpy2.wait(10000));
    next->thread.quit();
    next->thread.wait(5000);

    const auto results2 = finishedSpy2.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results2.size(), 1);
    QCOMPARE(results2.at(0).status, FileOps::Status::Skipped);
    QVERIFY(!QFileInfo::exists(dstDir.filePath(QStringLiteral("three (2).txt"))));
    QCOMPARE(fileContents(dstDir.filePath(QStringLiteral("three.txt"))), preexisting);
    QVERIFY(!hasLeftoverTemp(dstDir.path()));
}

void OperationsTest::staleConflictAnswerIsNotAppliedToNextQuestion()
{
    QTemporaryDir srcDir;
    QTemporaryDir dstDir;
    QVERIFY(srcDir.isValid());
    QVERIFY(dstDir.isValid());

    const QByteArray first("primeiro");
    const QByteArray second("segundo");
    const QByteArray preexisting("destino-original");
    const QString srcA = srcDir.filePath(QStringLiteral("one.txt"));
    const QString srcB = srcDir.filePath(QStringLiteral("two.txt"));
    QVERIFY(writePayload(srcA, first));
    QVERIFY(writePayload(srcB, second));
    const QString destA = dstDir.filePath(QStringLiteral("one.txt"));
    const QString destB = dstDir.filePath(QStringLiteral("two.txt"));
    QVERIFY(writePayload(destA, preexisting));
    QVERIFY(writePayload(destB, preexisting));

    FileOps::Request req;
    req.kind = FileOps::Kind::Copy;
    req.destinationDir = dstDir.path();
    req.sources = QStringList{srcA, srcB};

    auto run = prepareWorker(38, req);
    auto state = run->state;
    std::atomic<int> calls{0};
    std::atomic<bool> releaseFirst{false};
    std::atomic<bool> releaseSecond{false};
    std::atomic<int> staleSerial{0};

    setConflictPendingHookForTests([&] {
        const int n = calls.fetch_add(1) + 1;
        if (n == 1) {
            while (!releaseFirst.load())
                QThread::msleep(1);
        } else if (n == 2) {
            // Resposta duplicada/tardia da primeira pergunta: carimba o serial antigo.
            QMutexLocker locker(&state->mutex);
            state->decision = ConflictChoice::KeepBoth;
            state->answerSerial = staleSerial.load();
            state->applyToRest = false;
            state->decisionReady = true;
            state->condition.wakeAll();
            while (!releaseSecond.load())
                QThread::msleep(1);
        }
    });
    const auto resetConflict = qScopeGuard([] { setConflictPendingHookForTests({}); });
    const auto releaseAll = qScopeGuard([&] {
        releaseFirst.store(true);
        releaseSecond.store(true);
    });

    QSignalSpy conflictSpy(run->worker, &BatchWorker::conflict);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QTRY_VERIFY_WITH_TIMEOUT(calls.load() >= 1, 3000);
    {
        QMutexLocker locker(&state->mutex);
        staleSerial.store(state->requestSerial);
    }
    QCOMPARE(staleSerial.load(), 1);

    FileOps::answerConflict(state, ConflictChoice::Skip, false);
    {
        QMutexLocker locker(&state->mutex);
        QCOMPARE(state->answerSerial, staleSerial.load());
    }
    releaseFirst.store(true);

    QTRY_VERIFY_WITH_TIMEOUT(calls.load() >= 2, 3000);
    QTRY_VERIFY_WITH_TIMEOUT(conflictSpy.count() == 2, 1000);
    releaseSecond.store(true);

    // Mesmo com a resposta obsoleta acordando o worker, ele continua esperando.
    QTest::qWait(200);
    QCOMPARE(finishedSpy.count(), 0);
    QCOMPARE(fileContents(destB), preexisting);
    QVERIFY(!QFileInfo::exists(dstDir.filePath(QStringLiteral("two (2).txt"))));

    FileOps::answerConflict(state, ConflictChoice::Skip, false); // resposta do serial atual
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    QCOMPARE(calls.load(), 2);
    QCOMPARE(finishedSpy.count(), 1);
    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 2);
    QCOMPARE(results.at(0).status, FileOps::Status::Skipped);
    QCOMPARE(results.at(1).status, FileOps::Status::Skipped);
    QCOMPARE(fileContents(destA), preexisting);
    QCOMPARE(fileContents(destB), preexisting);
    QVERIFY(!hasLeftoverTemp(dstDir.path()));
}

void OperationsTest::twoBatchesOneWaitingConflictOtherCompletes()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());

    const QString srcConflict = srcRoot.filePath(QStringLiteral("conflict.bin"));
    const QString srcDone = srcRoot.filePath(QStringLiteral("empty.bin"));
    const QString srcBlocked = srcRoot.filePath(QStringLiteral("blocked.bin"));
    QVERIFY(writePayload(srcConflict, QByteArray("origem")));
    QFile empty(srcDone);
    QVERIFY(empty.open(QIODevice::WriteOnly));
    empty.close();
    QByteArray bigPayload(2 * 1024 * 1024, 'b');
    QVERIFY(writePayload(srcBlocked, bigPayload));

    const QString dstConflict = dstRoot.filePath(QStringLiteral("conflict.bin"));
    QVERIFY(writePayload(dstConflict, QByteArray("destino")));

    std::atomic<bool> conflictReached{false};
    std::atomic<bool> chunkReached{false};
    std::atomic<bool> releaseChunk{false};
    setConflictPendingHookForTests([&conflictReached] { conflictReached.store(true); });
    setAfterChunkHookForTests([&] {
        if (chunkReached.exchange(true)) {
            while (!releaseChunk.load())
                QThread::msleep(1);
        }
    });
    const auto resetConflict = qScopeGuard([] { setConflictPendingHookForTests({}); });
    const auto resetChunk = qScopeGuard([] { setAfterChunkHookForTests({}); });
    const auto releaseAll = qScopeGuard([&] { releaseChunk.store(true); });

    OperationsManager manager;
    auto *panel = qobject_cast<QDockWidget *>(manager.panelWidget());
    QVERIFY(panel != nullptr);
    QCOMPARE(panel->objectName(), QStringLiteral("operationsPanel"));

    FileOps::Request first;
    first.kind = FileOps::Kind::Copy;
    first.destinationDir = dstRoot.path();
    first.sources = QStringList{srcConflict};
    FileOps::Request second = first;
    second.sources = QStringList{srcDone};
    FileOps::Request third = first;
    third.sources = QStringList{srcBlocked};

    QSignalSpy finishedSpy(&manager, &OperationsManager::batchFinished);
    const quint64 id1 = manager.start(first);
    const quint64 id2 = manager.start(second);
    const quint64 id3 = manager.start(third);
    QCOMPARE(id1, quint64(1));
    QCOMPARE(id2, quint64(2));
    QCOMPARE(id3, quint64(3));

    QTRY_VERIFY_WITH_TIMEOUT(conflictReached.load(), 3000);
    QCOMPARE(finishedSpy.count(), 0); // o conflito pendente não bloqueia os outros lotes
    QVERIFY(finishedSpy.wait(10000));
    bool secondFinished = false;
    const auto secondResults = resultsForBatch(finishedSpy, id2, &secondFinished);
    QVERIFY(secondFinished);
    QCOMPARE(secondResults.size(), 1);
    QCOMPARE(secondResults.at(0).status, FileOps::Status::Done);
    QCOMPARE(finishedSpy.count(), 1); // nenhuma resposta foi dada ao lote 1

    QTRY_VERIFY_WITH_TIMEOUT(chunkReached.load(), 3000);
    auto *skip = panel->findChild<QAbstractButton *>(QStringLiteral("conflictSkip-1"));
    QVERIFY(skip != nullptr);
    skip->click();
    QVERIFY(!skip->isEnabled());
    QVERIFY(finishedSpy.wait(10000));
    bool firstFinished = false;
    const auto firstResults = resultsForBatch(finishedSpy, id1, &firstFinished);
    QVERIFY(firstFinished);
    QCOMPARE(firstResults.size(), 1);
    QCOMPARE(firstResults.at(0).status, FileOps::Status::Skipped);
    QCOMPARE(fileContents(dstConflict), QByteArray("destino"));
    QCOMPARE(fileContents(srcConflict), QByteArray("origem"));

    auto *cancel = panel->findChild<QAbstractButton *>(QStringLiteral("cancelBatch-3"));
    QVERIFY(cancel != nullptr);
    cancel->click();
    releaseChunk.store(true); // libera o bloco atual para o worker observar o cancelamento
    QVERIFY(finishedSpy.wait(10000));
    bool thirdFinished = false;
    const auto thirdResults = resultsForBatch(finishedSpy, id3, &thirdFinished);
    QVERIFY(thirdFinished);
    QCOMPARE(thirdResults.size(), 1);
    QCOMPARE(thirdResults.at(0).status, FileOps::Status::Canceled);
    QCOMPARE(fileContents(srcBlocked), bigPayload);
    QVERIFY(!QFileInfo::exists(dstRoot.filePath(QStringLiteral("blocked.bin"))));
    QVERIFY(!hasLeftoverTemp(dstRoot.path()));
    QVERIFY(!manager.hasActiveBatches());
}

void OperationsTest::panelAnswerSkipAndPanelCancelWakeWorker()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());

    const QString srcConflict = srcRoot.filePath(QStringLiteral("wait.txt"));
    const QString srcCancel = srcRoot.filePath(QStringLiteral("cancel.bin"));
    QVERIFY(writePayload(srcConflict, QByteArray("origem")));
    QByteArray bigPayload(2 * 1024 * 1024, 'c');
    QVERIFY(writePayload(srcCancel, bigPayload));
    const QString dstConflict = dstRoot.filePath(QStringLiteral("wait.txt"));
    QVERIFY(writePayload(dstConflict, QByteArray("destino")));

    std::atomic<bool> conflictReached{false};
    std::atomic<bool> releaseConflict{false};
    std::atomic<bool> chunkReached{false};
    std::atomic<bool> releaseChunk{false};
    setConflictPendingHookForTests([&] {
        conflictReached.store(true);
        while (!releaseConflict.load())
            QThread::msleep(1);
    });
    setAfterChunkHookForTests([&] {
        if (chunkReached.exchange(true)) {
            while (!releaseChunk.load())
                QThread::msleep(1);
        }
    });
    const auto resetConflict = qScopeGuard([] { setConflictPendingHookForTests({}); });
    const auto resetChunk = qScopeGuard([] { setAfterChunkHookForTests({}); });
    const auto releaseAll = qScopeGuard([&] {
        releaseConflict.store(true);
        releaseChunk.store(true);
    });

    OperationsManager manager;
    auto *panel = qobject_cast<OperationsPanel *>(manager.panelWidget());
    QVERIFY(panel != nullptr);

    FileOps::Request conflictRequest;
    conflictRequest.kind = FileOps::Kind::Copy;
    conflictRequest.destinationDir = dstRoot.path();
    conflictRequest.sources = QStringList{srcConflict};
    FileOps::Request cancelRequest = conflictRequest;
    cancelRequest.sources = QStringList{srcCancel};

    QSignalSpy answerSpy(panel, &OperationsPanel::conflictAnswered);
    QSignalSpy finishedSpy(&manager, &OperationsManager::batchFinished);
    const quint64 id1 = manager.start(conflictRequest);
    const quint64 id2 = manager.start(cancelRequest);
    QCOMPARE(id1, quint64(1));
    QCOMPARE(id2, quint64(2));

    QTRY_VERIFY_WITH_TIMEOUT(conflictReached.load(), 3000);
    QCOMPARE(finishedSpy.count(), 0);
    auto *skip = panel->findChild<QAbstractButton *>(QStringLiteral("conflictSkip-1"));
    QVERIFY(skip != nullptr);
    auto *keepBoth = panel->findChild<QAbstractButton *>(QStringLiteral("conflictKeepBoth-1"));
    auto *applyToRest = panel->findChild<QAbstractButton *>(QStringLiteral("conflictApplyToRest-1"));
    QVERIFY(keepBoth != nullptr);
    QVERIFY(applyToRest != nullptr);
    skip->click();
    skip->click(); // resposta duplicada não pode ser confundida com a pergunta seguinte
    releaseConflict.store(true);
    QCOMPARE(answerSpy.count(), 1);
    QVERIFY(!skip->isEnabled());
    QVERIFY(!keepBoth->isEnabled());
    QVERIFY(!applyToRest->isEnabled());

    QVERIFY(finishedSpy.wait(10000));
    bool firstFinished = false;
    const auto firstResults = resultsForBatch(finishedSpy, id1, &firstFinished);
    QVERIFY(firstFinished);
    QCOMPARE(firstResults.size(), 1);
    QCOMPARE(firstResults.at(0).status, FileOps::Status::Skipped);
    QCOMPARE(fileContents(dstConflict), QByteArray("destino"));
    QVERIFY(!QFileInfo::exists(dstRoot.filePath(QStringLiteral("wait (2).txt"))));

    QTRY_VERIFY_WITH_TIMEOUT(chunkReached.load(), 3000);
    auto *cancel = panel->findChild<QAbstractButton *>(QStringLiteral("cancelBatch-2"));
    QVERIFY(cancel != nullptr);
    cancel->click();
    releaseChunk.store(true);
    QVERIFY(finishedSpy.wait(10000));
    bool secondFinished = false;
    const auto secondResults = resultsForBatch(finishedSpy, id2, &secondFinished);
    QVERIFY(secondFinished);
    QCOMPARE(secondResults.size(), 1);
    QCOMPARE(secondResults.at(0).status, FileOps::Status::Canceled);
    QCOMPARE(fileContents(srcCancel), bigPayload);
    QVERIFY(!QFileInfo::exists(dstRoot.filePath(QStringLiteral("cancel.bin"))));
    QVERIFY(!hasLeftoverTemp(dstRoot.path()));
    QVERIFY(!manager.hasActiveBatches());
    manager.answerConflict(id1, ConflictChoice::KeepBoth, false); // sem lote ativo: ignorado
    QVERIFY(!QFileInfo::exists(dstRoot.filePath(QStringLiteral("wait (2).txt"))));
}

void OperationsTest::panelAllowsOneAnswerPerConflictQuestion()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());

    const QString srcA = srcRoot.filePath(QStringLiteral("one.txt"));
    const QString srcB = srcRoot.filePath(QStringLiteral("two.txt"));
    QVERIFY(writePayload(srcA, QByteArray("primeiro")));
    QVERIFY(writePayload(srcB, QByteArray("segundo")));
    const QString dstA = dstRoot.filePath(QStringLiteral("one.txt"));
    const QString dstB = dstRoot.filePath(QStringLiteral("two.txt"));
    QVERIFY(writePayload(dstA, QByteArray("destino-a")));
    QVERIFY(writePayload(dstB, QByteArray("destino-b")));

    std::atomic<int> hookCalls{0};
    std::atomic<bool> releaseFirst{false};
    std::atomic<bool> releaseSecond{false};
    setConflictPendingHookForTests([&] {
        const int call = hookCalls.fetch_add(1) + 1;
        while (!(call == 1 ? releaseFirst.load() : releaseSecond.load()))
            QThread::msleep(1);
    });
    const auto resetHook = qScopeGuard([] { setConflictPendingHookForTests({}); });
    OperationsManager manager;
    const auto releaseAll = qScopeGuard([&] {
        releaseFirst.store(true);
        releaseSecond.store(true);
    });
    auto *panel = qobject_cast<OperationsPanel *>(manager.panelWidget());
    QVERIFY(panel != nullptr);

    FileOps::Request request;
    request.kind = FileOps::Kind::Copy;
    request.destinationDir = dstRoot.path();
    request.sources = QStringList{srcA, srcB};

    QSignalSpy answerSpy(panel, &OperationsPanel::conflictAnswered);
    QSignalSpy finishedSpy(&manager, &OperationsManager::batchFinished);
    manager.start(request);

    QTRY_VERIFY_WITH_TIMEOUT(hookCalls.load() == 1, 3000);
    auto *skip = panel->findChild<QAbstractButton *>(QStringLiteral("conflictSkip-1"));
    QVERIFY(skip != nullptr);
    QVERIFY(skip->isEnabled());
    const auto details = panel->findChildren<QLabel *>(QStringLiteral("conflictMetadata"));
    QCOMPARE(details.size(), 2);
    QTRY_VERIFY(details.at(0)->text().startsWith(QStringLiteral("Existente\n")));
    QVERIFY(details.at(1)->text().startsWith(QStringLiteral("Novo\n")));
    skip->click();
    QCOMPARE(answerSpy.count(), 1);
    QVERIFY(!skip->isEnabled());
    releaseFirst.store(true);

    QTRY_VERIFY_WITH_TIMEOUT(hookCalls.load() == 2, 3000);
    QTRY_VERIFY_WITH_TIMEOUT(skip->isEnabled(), 1000); // nova pergunta reabilita a resposta
    skip->click();
    QCOMPARE(answerSpy.count(), 2);
    releaseSecond.store(true);

    QVERIFY(finishedSpy.wait(10000));
    bool finished = false;
    const auto results = resultsForBatch(finishedSpy, 1, &finished);
    QVERIFY(finished);
    QCOMPARE(results.size(), 2);
    QCOMPARE(results.at(0).status, FileOps::Status::Skipped);
    QCOMPARE(results.at(1).status, FileOps::Status::Skipped);
    QCOMPARE(fileContents(dstA), QByteArray("destino-a"));
    QCOMPARE(fileContents(dstB), QByteArray("destino-b"));
}

void OperationsTest::panelCancelsArchiveAndShowsItsResult()
{
    OperationsPanel panel;
    QProcess process;
    int requests = 0;
    panel.addArchive(&process, QStringLiteral("Compactando para projeto.zip"), [&requests] { ++requests; });
    const auto buttons = panel.findChildren<QAbstractButton *>();
    const auto cancel = std::find_if(buttons.begin(), buttons.end(), [](const QAbstractButton *button) {
        return button->text() == QStringLiteral("Cancelar");
    });
    QVERIFY(cancel != buttons.end());
    (*cancel)->click();
    (*cancel)->click();
    QCOMPARE(requests, 1);

    panel.finishArchive(&process, QStringLiteral("Compactação cancelada"));
    QVERIFY((*cancel)->isHidden());
    const auto *status = panel.findChild<QLabel *>(QStringLiteral("operationStatus"));
    QVERIFY(status);
    QCOMPARE(status->text(), QStringLiteral("Compactação cancelada"));
}

void OperationsTest::clipboardClaimsSkipSecondMoveBatch()
{
    QTemporaryDir srcRoot;
    QTemporaryDir firstDst;
    QTemporaryDir secondDst;
    QVERIFY(srcRoot.isValid());
    QVERIFY(firstDst.isValid());
    QVERIFY(secondDst.isValid());

    const QString src = srcRoot.filePath(QStringLiteral("mover.bin"));
    const QByteArray payload("conteudo-unico");
    QVERIFY(writePayload(src, payload));

    OperationsManager manager;
    const int baseGeneration = manager.clipboardGeneration();
    QVERIFY(QMetaObject::invokeMethod(QApplication::clipboard(), "changed",
                                      Q_ARG(QClipboard::Mode, QClipboard::Clipboard)));
    QCOMPARE(manager.clipboardGeneration(), baseGeneration + 1);

    auto *ownWrite = new QMimeData;
    ownWrite->setData(QStringLiteral("application/x-fm-clipboard-write"), QByteArray("42"));
    QApplication::clipboard()->setMimeData(ownWrite);
    const int afterOwnWrite = manager.clipboardGeneration();
    QVERIFY(QMetaObject::invokeMethod(QApplication::clipboard(), "changed",
                                      Q_ARG(QClipboard::Mode, QClipboard::Clipboard)));
    QCOMPARE(manager.clipboardGeneration(), afterOwnWrite);

    std::atomic<bool> chunkReached{false};
    std::atomic<bool> releaseChunk{false};
    std::atomic<int> publishCalls{0};
    std::atomic<int> removeCalls{0};
    setPublishHookForTests([&publishCalls](const QString &, const QString &, int *errorCode) {
        if (publishCalls.fetch_add(1) == 0) {
            if (errorCode)
                *errorCode = EXDEV;
            return false;
        }
        return true;
    });
    setAfterChunkHookForTests([&] {
        if (!chunkReached.exchange(true)) {
            while (!releaseChunk.load())
                QThread::msleep(1);
        }
    });
    setRemoveSourceHookForTests([&removeCalls](const QString &path) {
        removeCalls.fetch_add(1);
        return QFile::remove(path);
    });
    const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });
    const auto resetChunk = qScopeGuard([] { setAfterChunkHookForTests({}); });
    const auto resetRemove = qScopeGuard([] { setRemoveSourceHookForTests({}); });
    const auto releaseAll = qScopeGuard([&] { releaseChunk.store(true); });

    FileOps::Request first;
    first.kind = FileOps::Kind::Move;
    first.destinationDir = firstDst.path();
    first.sources = QStringList{src};
    FileOps::Request second = first;
    second.destinationDir = secondDst.path();

    QSignalSpy finishedSpy(&manager, &OperationsManager::batchFinished);
    const quint64 id1 = manager.start(first);
    const quint64 id2 = manager.start(second);
    QCOMPARE(id1, quint64(1));
    QCOMPARE(id2, quint64(2));

    QTRY_VERIFY_WITH_TIMEOUT(chunkReached.load(), 3000);

    bool secondFinished = false;
    QVector<FileOps::Result> secondResults;
    QTRY_VERIFY_WITH_TIMEOUT((secondResults = resultsForBatch(finishedSpy, id2, &secondFinished), secondFinished),
                             10000);
    QCOMPARE(secondResults.size(), 1);
    QCOMPARE(secondResults.at(0).status, FileOps::Status::Skipped);
    QCOMPARE(secondResults.at(0).detail, QStringLiteral("Origem já em outro lote de movimentação"));
    QVERIFY(!QFileInfo::exists(secondDst.filePath(QStringLiteral("mover.bin"))));
    QCOMPARE(fileContents(src), payload);

    releaseChunk.store(true);
    bool firstFinished = false;
    QVector<FileOps::Result> firstResults;
    QTRY_VERIFY_WITH_TIMEOUT((firstResults = resultsForBatch(finishedSpy, id1, &firstFinished), firstFinished),
                             10000);
    QCOMPARE(firstResults.size(), 1);
    QCOMPARE(firstResults.at(0).status, FileOps::Status::Done);
    QCOMPARE(fileContents(firstDst.filePath(QStringLiteral("mover.bin"))), payload);
    QVERIFY(!QFileInfo::exists(src));
    QVERIFY(!QFileInfo::exists(secondDst.filePath(QStringLiteral("mover.bin"))));
    QCOMPARE(publishCalls.load(), 2); // somente o primeiro lote publicou
    QCOMPARE(removeCalls.load(), 1);  // somente o primeiro lote removeu
    QVERIFY(!hasLeftoverTemp(firstDst.path()));
    QVERIFY(!hasLeftoverTemp(secondDst.path()));
    QVERIFY(!manager.hasActiveBatches());
}

void OperationsTest::cleanupWaitsForThreadTerminationBeforeDestroyingWorker()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());
    const QString src = srcRoot.filePath(QStringLiteral("blocked-termination.bin"));
    QVERIFY(writePayload(src, QByteArray(2 * 1024 * 1024, 't')));

    OperationsManager manager;
    QSignalSpy finishedSpy(&manager, &OperationsManager::batchFinished);
    FileOps::Request request;
    request.kind = FileOps::Kind::Copy;
    request.destinationDir = dstRoot.path();
    request.sources = QStringList{src};
    manager.start(request);

    auto *thread = manager.findChild<QThread *>();
    QVERIFY(thread != nullptr);
    QPointer<QThread> threadAlive(thread);

    std::atomic<bool> terminationReached{false};
    std::atomic<bool> releaseTermination{false};
    QObject context;
    // Bloqueia a thread dentro de QThread::finished: ela ainda não terminou quando
    // o gerente recebe o sinal de conclusão do worker.
    connect(thread, &QThread::finished, &context,
            [&terminationReached, &releaseTermination] {
                terminationReached.store(true);
                while (!releaseTermination.load())
                    QThread::msleep(1);
            },
            Qt::DirectConnection);
    const auto releaseAll = qScopeGuard([&] { releaseTermination.store(true); });

    QVERIFY(finishedSpy.wait(10000));
    QTRY_VERIFY_WITH_TIMEOUT(terminationReached.load(), 3000);
    QVERIFY(!threadAlive.isNull()); // nenhum objeto é destruído antes do término real
    releaseTermination.store(true);
    QTRY_VERIFY_WITH_TIMEOUT(threadAlive.isNull(), 5000);
    QVERIFY(!manager.hasActiveBatches());
}

void OperationsTest::batchFinishedSlotCanRestartSameSource()
{
    QTemporaryDir srcRoot;
    QTemporaryDir firstDst;
    QTemporaryDir secondDst;
    QVERIFY(srcRoot.isValid());
    QVERIFY(firstDst.isValid());
    QVERIFY(secondDst.isValid());
    const QString src = srcRoot.filePath(QStringLiteral("reclaim.bin"));
    const QByteArray payload("origem-preservada");
    QVERIFY(writePayload(src, payload));

    // A origem permanece disponível: a primeira movimentação usa o caminho EXDEV
    // (cópia + publicação) e a remoção é simulada como falha.
    std::atomic<int> publishCalls{0};
    setPublishHookForTests([&publishCalls](const QString &, const QString &, int *errorCode) {
        if (publishCalls.fetch_add(1) == 0) {
            if (errorCode)
                *errorCode = EXDEV;
            return false;
        }
        return true;
    });
    const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });
    setRemoveSourceHookForTests([](const QString &) { return false; });
    const auto resetRemove = qScopeGuard([] { setRemoveSourceHookForTests({}); });

    OperationsManager manager;
    FileOps::Request request;
    request.kind = FileOps::Kind::Move;
    request.destinationDir = firstDst.path();
    request.sources = QStringList{src};

    quint64 firstId = 0;
    quint64 restartedId = 0;
    bool slotSawActiveBatch = true;
    QSignalSpy finishedSpy(&manager, &OperationsManager::batchFinished);
    connect(&manager, &OperationsManager::batchFinished, this,
            [&](quint64 id, const QVector<FileOps::Result> &) {
                if (id != firstId || restartedId != 0)
                    return;
                slotSawActiveBatch = manager.hasActiveBatches();
                FileOps::Request again = request;
                again.destinationDir = secondDst.path();
                restartedId = manager.start(again);
            });

    firstId = manager.start(request);
    QVERIFY(finishedSpy.wait(10000));
    QVERIFY(restartedId > firstId);
    QVERIFY(!slotSawActiveBatch); // o lote já foi destacado antes do sinal

    bool firstFinished = false;
    const auto firstResults = resultsForBatch(finishedSpy, firstId, &firstFinished);
    QVERIFY(firstFinished);
    QCOMPARE(firstResults.size(), 1);
    // Falha de remoção preserva a origem para o lote seguinte reiniciar a movimentação.
    QCOMPARE(firstResults.at(0).status, FileOps::Status::SourceRemovalIncomplete);

    QTRY_VERIFY_WITH_TIMEOUT(finishedSpy.count() >= 2, 10000);
    bool secondFinished = false;
    const auto secondResults = resultsForBatch(finishedSpy, restartedId, &secondFinished);
    QVERIFY(secondFinished);
    QCOMPARE(secondResults.size(), 1);
    QCOMPARE(secondResults.at(0).status, FileOps::Status::Done);
    QCOMPARE(secondResults.at(0).detail, QString()); // não é Skipped por claim alheio
    QCOMPARE(fileContents(secondDst.filePath(QStringLiteral("reclaim.bin"))), payload);
    QVERIFY(!manager.hasActiveBatches());
}

void OperationsTest::startDuringShutdownIsRejected()
{
    {
        QTemporaryDir srcRoot;
        QVERIFY(srcRoot.isValid());
        const QString src = srcRoot.filePath(QStringLiteral("idle.txt"));
        QVERIFY(writePayload(src, QByteArray("dados")));

        OperationsManager manager;
        QSignalSpy shutdownSpy(&manager, &OperationsManager::shutdownFinished);
        manager.requestShutdown();
        QCOMPARE(shutdownSpy.count(), 1);

        FileOps::Request request;
        request.kind = FileOps::Kind::Copy;
        request.destinationDir = srcRoot.path();
        request.sources = QStringList{src};
        QCOMPARE(manager.start(request), quint64(0));
        QVERIFY(!manager.hasActiveBatches());
        QCOMPARE(shutdownSpy.count(), 1);
    }

    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());
    const QString src = srcRoot.filePath(QStringLiteral("waiting.txt"));
    QVERIFY(writePayload(src, QByteArray("origem")));
    QVERIFY(writePayload(dstRoot.filePath(QStringLiteral("waiting.txt")), QByteArray("destino")));

    std::atomic<bool> conflictReached{false};
    std::atomic<bool> releaseConflict{false};
    setConflictPendingHookForTests([&] {
        conflictReached.store(true);
        while (!releaseConflict.load())
            QThread::msleep(1);
    });
    const auto resetHook = qScopeGuard([] { setConflictPendingHookForTests({}); });
    const auto releaseAll = qScopeGuard([&] { releaseConflict.store(true); });

    OperationsManager manager;
    manager.setShutdownGraceMsForTests(20);
    QSignalSpy finishedSpy(&manager, &OperationsManager::batchFinished);
    QSignalSpy shutdownSpy(&manager, &OperationsManager::shutdownFinished);

    FileOps::Request request;
    request.kind = FileOps::Kind::Copy;
    request.destinationDir = dstRoot.path();
    request.sources = QStringList{src};
    const quint64 id = manager.start(request);
    QTRY_VERIFY_WITH_TIMEOUT(conflictReached.load(), 3000);

    manager.requestShutdown();
    FileOps::Request rejected = request;
    rejected.sources = QStringList{srcRoot.filePath(QStringLiteral("rejeitado.txt"))};
    QCOMPARE(manager.start(rejected), quint64(0));
    QCOMPARE(shutdownSpy.count(), 0);

    releaseConflict.store(true);
    QVERIFY(finishedSpy.wait(10000));
    bool finished = false;
    const auto results = resultsForBatch(finishedSpy, id, &finished);
    QVERIFY(finished);
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::Canceled);
    QCOMPARE(shutdownSpy.count(), 1);
    QVERIFY(!manager.hasActiveBatches());
}

void OperationsTest::shutdownFinishedEmittedOnceWhenRequestedFromBatchFinished()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());
    const QString src = srcRoot.filePath(QStringLiteral("shutdown-on-finish.txt"));
    QVERIFY(writePayload(src, QByteArray("conteudo")));

    OperationsManager manager;
    QSignalSpy finishedSpy(&manager, &OperationsManager::batchFinished);
    QSignalSpy shutdownSpy(&manager, &OperationsManager::shutdownFinished);
    connect(&manager, &OperationsManager::batchFinished, this,
            [&](quint64, const QVector<FileOps::Result> &) { manager.requestShutdown(); });

    FileOps::Request request;
    request.kind = FileOps::Kind::Copy;
    request.destinationDir = dstRoot.path();
    request.sources = QStringList{src};
    const quint64 id = manager.start(request);

    QVERIFY(finishedSpy.wait(10000));
    bool finished = false;
    const auto results = resultsForBatch(finishedSpy, id, &finished);
    QVERIFY(finished);
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::Done);
    QCOMPARE(shutdownSpy.count(), 1); // requestShutdown() e onWorkerFinished() não duplicam
    QVERIFY(!manager.hasActiveBatches());
}

void OperationsTest::mixedBatchDoneSkippedCanceledWithPerItemSummary()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());

    const QByteArray donePayload("item-concluido");
    QByteArray canceledPayload(2 * 1024 * 1024 + 17, '\0');
    for (int i = 0; i < canceledPayload.size(); ++i)
        canceledPayload[i] = char(i % 251);
    const QString srcDone = srcRoot.filePath(QStringLiteral("done.txt"));
    const QString srcConflict = srcRoot.filePath(QStringLiteral("conflict.txt"));
    const QString srcCanceled = srcRoot.filePath(QStringLiteral("canceled.bin"));
    QVERIFY(writePayload(srcDone, donePayload));
    QVERIFY(writePayload(srcConflict, QByteArray("origem-conflito")));
    QVERIFY(writePayload(srcCanceled, canceledPayload));
    const QString dstConflict = dstRoot.filePath(QStringLiteral("conflict.txt"));
    QVERIFY(writePayload(dstConflict, QByteArray("destino-original")));

    QMainWindow window;
    auto *tabs = new QTabWidget(&window);
    tabs->addTab(new QWidget(tabs), QStringLiteral("Origem"));
    tabs->addTab(new QWidget(tabs), QStringLiteral("Destino"));
    window.setCentralWidget(tabs);
    window.show();

    OperationsManager manager;
    auto *panel = qobject_cast<QDockWidget *>(manager.panelWidget());
    QVERIFY(panel != nullptr);
    window.addDockWidget(Qt::BottomDockWidgetArea, panel);
    panel->setVisible(true);
    QVERIFY(panel->isVisible());

    ConflictProbe probe;
    installConflictProbe(probe);
    const auto resetConflict = qScopeGuard([] { setConflictPendingHookForTests({}); });

    std::atomic<quint64> batchId{0};
    std::atomic<bool> conflictAnswered{false};
    std::atomic<bool> cancelRequested{false};
    setAfterChunkHookForTests([&] {
        if (!conflictAnswered.load() || cancelRequested.exchange(true))
            return;
        // O cancelamento é feito na thread da interface para não tocar o hash do gerente
        // a partir do worker; a chamada bloqueante sincroniza o hook com o estado do lote.
        const quint64 id = batchId.load();
        if (QThread::currentThread() == manager.thread()) {
            manager.cancel(id);
        } else {
            QMetaObject::invokeMethod(&manager, [&manager, id] { manager.cancel(id); },
                                      Qt::BlockingQueuedConnection);
        }
    });
    const auto resetChunk = qScopeGuard([] { setAfterChunkHookForTests({}); });

    FileOps::Request request;
    request.kind = FileOps::Kind::Copy;
    request.destinationDir = dstRoot.path();
    request.sources = QStringList{srcDone, srcConflict, srcCanceled};

    QSignalSpy finishedSpy(&manager, &OperationsManager::batchFinished);
    const quint64 id = manager.start(request);
    batchId.store(id);
    QVERIFY(id > 0);

    QTRY_VERIFY_WITH_TIMEOUT(probe.calls.load() >= 1, 3000);
    auto *skip = panel->findChild<QAbstractButton *>(QStringLiteral("conflictSkip-1"));
    QVERIFY(skip != nullptr);
    QVERIFY(skip->isEnabled());
    QCOMPARE(fileContents(dstRoot.filePath(QStringLiteral("done.txt"))), donePayload);
    QCOMPARE(fileContents(dstConflict), QByteArray("destino-original"));
    QVERIFY(!QFileInfo::exists(dstRoot.filePath(QStringLiteral("canceled.bin"))));

    conflictAnswered.store(true);
    skip->click();
    probe.release.store(true);

    QVERIFY(finishedSpy.wait(10000));
    QCOMPARE(finishedSpy.count(), 1);
    bool finished = false;
    const auto results = resultsForBatch(finishedSpy, id, &finished);
    QVERIFY(finished);
    QCOMPARE(results.size(), 3);
    QCOMPARE(results.at(0).status, FileOps::Status::Done);
    QCOMPARE(results.at(1).status, FileOps::Status::Skipped);
    QCOMPARE(results.at(1).detail, QStringLiteral("Já existe um arquivo com esse nome. Escolha outro nome."));
    QCOMPARE(results.at(2).status, FileOps::Status::Canceled);

    QCOMPARE(fileContents(dstRoot.filePath(QStringLiteral("done.txt"))), donePayload);
    QCOMPARE(fileContents(dstConflict), QByteArray("destino-original"));
    QCOMPARE(fileContents(srcConflict), QByteArray("origem-conflito"));
    QCOMPARE(fileContents(srcCanceled), canceledPayload);
    QVERIFY(!QFileInfo::exists(dstRoot.filePath(QStringLiteral("canceled.bin"))));
    QVERIFY(!hasLeftoverTemp(dstRoot.path()));
    QVERIFY(!manager.hasActiveBatches());

    const auto panelText = [panel] {
        QStringList lines;
        for (QLabel *label : panel->findChildren<QLabel *>())
            lines << label->text();
        return lines.join(QLatin1Char('\n'));
    };
    QTRY_VERIFY_WITH_TIMEOUT(panelText().contains(QStringLiteral("concluído: done.txt")), 3000);
    QVERIFY(panelText().contains(QStringLiteral("pulado: conflict.txt")));
    QVERIFY(panelText().contains(QStringLiteral("cancelado: canceled.bin")));

    tabs->setCurrentIndex(1);
    QCOMPARE(tabs->currentIndex(), 1);
    QVERIFY(panel->isVisible());
    const QString afterSwitch = panelText();
    QVERIFY(afterSwitch.contains(QStringLiteral("concluído: done.txt")));
    QVERIFY(afterSwitch.contains(QStringLiteral("pulado: conflict.txt")));
    QVERIFY(afterSwitch.contains(QStringLiteral("cancelado: canceled.bin")));

    tabs->setCurrentIndex(0);
    QCOMPARE(panelText(), afterSwitch);
}

void OperationsTest::realCrossFilesystemRoundTripWhenOptedIn()
{
    if (qEnvironmentVariableIntValue("FM_CROSS_FS_TEST") != 1) {
        qInfo() << "verificação real de EXDEV pendente";
        return;
    }

    const QFileInfo shm(QStringLiteral("/dev/shm"));
    if (!shm.isDir() || !shm.isWritable()) {
        qInfo() << "verificação real de EXDEV pendente: /dev/shm ausente ou sem permissão";
        return;
    }

    QTemporaryDir srcDir;
    QVERIFY(srcDir.isValid());
    QTemporaryDir dstDir(QStringLiteral("/dev/shm/fm-crossfs-XXXXXX"));
    if (!dstDir.isValid()) {
        qInfo() << "verificação real de EXDEV pendente: não foi possível criar diretório em /dev/shm";
        return;
    }

    const QStorageInfo srcStorage(srcDir.path());
    const QStorageInfo dstStorage(dstDir.path());
    if (!srcStorage.isValid() || !dstStorage.isValid()
        || srcStorage.device() == dstStorage.device()) {
        qInfo() << "verificação real de EXDEV pendente: mesmo dispositivo ou volume inválido"
                << srcStorage.device() << dstStorage.device();
        return;
    }
    qInfo() << "EXDEV real:" << srcStorage.device() << "→" << dstStorage.device();

    QByteArray payload(2 * 1024 * 1024 + 11, '\0');
    for (int i = 0; i < payload.size(); ++i)
        payload[i] = char(i % 251);
    const QString source = srcDir.filePath(QStringLiteral("cross.bin"));
    QVERIFY(writePayload(source, payload));

    FileOps::Request outgoing;
    outgoing.kind = FileOps::Kind::Move;
    outgoing.destinationDir = dstDir.path();
    outgoing.sources = QStringList{source};

    auto first = prepareWorker(40, outgoing);
    QSignalSpy firstSpy(first->worker, &BatchWorker::finished);
    startWorker(*first);
    QVERIFY(firstSpy.wait(20000));
    first->thread.quit();
    first->thread.wait(5000);

    QCOMPARE(firstSpy.count(), 1);
    const auto firstResults = firstSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(firstResults.size(), 1);
    QCOMPARE(firstResults.at(0).status, FileOps::Status::Done);
    const QString arrived = dstDir.filePath(QStringLiteral("cross.bin"));
    QCOMPARE(fileContents(arrived), payload);
    QVERIFY(!QFileInfo::exists(source));
    QVERIFY(!hasLeftoverTemp(dstDir.path()));

    FileOps::Request returning;
    returning.kind = FileOps::Kind::Move;
    returning.destinationDir = srcDir.path();
    returning.sources = QStringList{arrived};

    auto second = prepareWorker(41, returning);
    QSignalSpy secondSpy(second->worker, &BatchWorker::finished);
    startWorker(*second);
    QVERIFY(secondSpy.wait(20000));
    second->thread.quit();
    second->thread.wait(5000);

    QCOMPARE(secondSpy.count(), 1);
    const auto secondResults = secondSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(secondResults.size(), 1);
    QCOMPARE(secondResults.at(0).status, FileOps::Status::Done);
    QCOMPARE(fileContents(source), payload);
    QVERIFY(!QFileInfo::exists(arrived));
    QVERIFY(!hasLeftoverTemp(srcDir.path()));
    QVERIFY(!hasLeftoverTemp(dstDir.path()));
}

void OperationsTest::copyFolderIntoItselfThroughSymlinkIsRejected()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());

    const QString src = srcRoot.filePath(QStringLiteral("loop"));
    QVERIFY(QDir().mkpath(src + QStringLiteral("/child")));
    QVERIFY(writePayload(src + QStringLiteral("/child/a.txt"), QByteArray("filho")));
    const QString alias = srcRoot.filePath(QStringLiteral("alias-para-loop"));
    QVERIFY(QFile::link(src, alias));

    FileOps::Request req;
    req.kind = FileOps::Kind::Copy;
    req.destinationDir = alias;
    req.sources = QStringList{src};

    auto run = prepareWorker(50, req);
    std::atomic<int> entries{0};
    setEntryCopyHookForTests([&entries, state = run->state] {
        if (entries.fetch_add(1) + 1 >= 6)
            FileOps::requestCancel(state);
    });
    const auto resetEntries = qScopeGuard([] { setEntryCopyHookForTests({}); });

    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::Failed);
    QVERIFY(results.at(0).detail.contains(QStringLiteral("pasta para dentro de si"), Qt::CaseInsensitive));
    QCOMPARE(entries.load(), 0);
    QVERIFY(!QFileInfo::exists(alias + QStringLiteral("/loop")));
    QVERIFY(!hasLeftoverTemp(srcRoot.path()));
    QVERIFY(!hasLeftoverTemp(dstRoot.path()));
}

void OperationsTest::moveSamePathThroughSymlinkIsNoOp()
{
    QTemporaryDir srcRoot;
    QVERIFY(srcRoot.isValid());

    const QString dir = srcRoot.filePath(QStringLiteral("A"));
    QVERIFY(QDir().mkpath(dir + QStringLiteral("/sub")));
    const QByteArray payload("inalterado");
    QVERIFY(writePayload(dir + QStringLiteral("/f.txt"), payload));
    QVERIFY(writePayload(dir + QStringLiteral("/sub/g.txt"), payload));
    const QString alias = srcRoot.filePath(QStringLiteral("alias-para-A"));
    QVERIFY(QFile::link(dir, alias));

    FileOps::Request req;
    req.kind = FileOps::Kind::Move;
    req.destinationDir = alias;
    req.sources = QStringList{dir + QStringLiteral("/f.txt"), dir + QStringLiteral("/sub")};

    auto run = prepareWorker(51, req);
    std::atomic<int> publishes{0};
    std::atomic<int> conflicts{0};
    setPublishHookForTests([&publishes](const QString &, const QString &, int *) {
        ++publishes;
        return true;
    });
    const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });
    setConflictPendingHookForTests([&conflicts, state = run->state] {
        ++conflicts;
        FileOps::answerConflict(state, ConflictChoice::Skip, false);
    });
    const auto resetConflict = qScopeGuard([] { setConflictPendingHookForTests({}); });

    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 2);
    QCOMPARE(results.at(0).status, FileOps::Status::NoOp);
    QCOMPARE(results.at(1).status, FileOps::Status::NoOp);
    QCOMPARE(publishes.load(), 0);
    QCOMPARE(conflicts.load(), 0);
    QCOMPARE(fileContents(dir + QStringLiteral("/f.txt")), payload);
    QCOMPARE(fileContents(dir + QStringLiteral("/sub/g.txt")), payload);
    QVERIFY(!hasLeftoverTemp(srcRoot.path()));
}

void OperationsTest::partialSourceRemovalReportsExactPrefixAndPartialDetail()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());

    const QString srcDir = srcRoot.filePath(QStringLiteral("parcial"));
    QVERIFY(QDir().mkpath(srcDir));
    const QString gone = srcDir + QStringLiteral("/removido.txt");
    const QString kept = srcDir + QStringLiteral("/mantido.txt");
    QVERIFY(writePayload(gone, QByteArray("um")));
    QVERIFY(writePayload(kept, QByteArray("dois")));

    std::atomic<int> publishes{0};
    setPublishHookForTests([&publishes](const QString &, const QString &, int *errorCode) {
        if (++publishes == 1) {
            if (errorCode)
                *errorCode = EXDEV;
            return false;
        }
        return true;
    });
    const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });

    setRemoveSourceHookForTests([gone](const QString &) {
        QFile::remove(gone);
        return false;
    });
    const auto resetRemove = qScopeGuard([] { setRemoveSourceHookForTests({}); });

    FileOps::Request req;
    req.kind = FileOps::Kind::Move;
    req.destinationDir = dstRoot.path();
    req.sources = QStringList{srcDir};

    auto run = prepareWorker(52, req);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::SourceRemovalIncomplete);
    const QString exact = QStringLiteral("Cópia concluída, mas a origem não pôde ser removida por completo");
    QVERIFY(results.at(0).detail.startsWith(exact));
    QVERIFY(results.at(0).detail.contains(QStringLiteral("remoção parcial"), Qt::CaseInsensitive));
    QVERIFY(!QFileInfo::exists(gone));
    QVERIFY(QFileInfo::exists(kept));
    QCOMPARE(fileContents(dstRoot.filePath(QStringLiteral("parcial/removido.txt"))), QByteArray("um"));
    QVERIFY(!hasLeftoverTemp(dstRoot.path()));
}

void OperationsTest::progressForFolderUsesCalculatedTotal()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());

    const QString srcDir = srcRoot.filePath(QStringLiteral("com-pasta"));
    QVERIFY(QDir().mkpath(srcDir));
    QByteArray payload(3 * 1024 * 1024, 'd');
    for (int i = 0; i < payload.size(); ++i)
        payload[i] = char((i * 7) % 251);
    QVERIFY(writePayload(srcDir + QStringLiteral("/grande.bin"), payload));

    FileOps::Request req;
    req.kind = FileOps::Kind::Copy;
    req.destinationDir = dstRoot.path();
    req.sources = QStringList{srcDir};

    auto run = prepareWorker(53, req);
    QSignalSpy progressSpy(run->worker, &BatchWorker::progress);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    int intermediate = 0;
    for (int i = 0; i < progressSpy.count(); ++i) {
        const QList<QVariant> args = progressSpy.at(i);
        const int percent = args.at(1).toInt();
        const qint64 total = args.at(3).toInt();
        if (total > 0 && percent > 0 && percent < 100) {
            ++intermediate;
            QCOMPARE(total, qint64(payload.size()));
        }
    }
    QVERIFY2(intermediate > 0, "progresso de pasta não reportou total calculado antes de 100%");
    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::Done);
}

void OperationsTest::panelShowsCompletedItemsCounter()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());

    const QStringList names{QStringLiteral("a.txt"), QStringLiteral("b.txt"), QStringLiteral("c.txt")};
    for (const QString &name : names)
        QVERIFY(writePayload(srcRoot.filePath(name), name.toUtf8()));

    FileOps::Request req;
    req.kind = FileOps::Kind::Copy;
    req.destinationDir = dstRoot.path();
    for (const QString &name : names)
        req.sources << srcRoot.filePath(name);

    OperationsManager manager;
    QSignalSpy finishedSpy(&manager, &OperationsManager::batchFinished);
    QVERIFY(manager.start(req) > 0);
    QVERIFY(finishedSpy.wait(10000));
    QApplication::processEvents();

    auto *panel = qobject_cast<OperationsPanel *>(manager.panelWidget());
    QVERIFY(panel);
    QStringList text;
    for (QLabel *label : panel->findChildren<QLabel *>())
        text << label->text();
    const QString joined = text.join(QLatin1Char('\n'));
    QVERIFY2(joined.contains(QStringLiteral("3/3")), "painel não mostra itens concluídos/total");
    QVERIFY(joined.contains(QStringLiteral("concluído: a.txt")));
    QVERIFY(joined.contains(QStringLiteral("concluído: b.txt")));
    QVERIFY(joined.contains(QStringLiteral("concluído: c.txt")));
}

void OperationsTest::timestampsFollowDirectoryAndAtimeDecision()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());

    const QString srcDir = srcRoot.filePath(QStringLiteral("tempos"));
    QVERIFY(QDir().mkpath(srcDir));
    const QString file = srcDir + QStringLiteral("/arquivo.bin");
    QVERIFY(writePayload(file, QByteArray("conteudo")));
    const QString linkPath = srcDir + QStringLiteral("/link");
    QVERIFY(QFile::link(QStringLiteral("alvo-inexistente"), linkPath));
    QVERIFY(setOldTimes(file, false));
    QVERIFY(setOldTimes(linkPath, true));
    QVERIFY(setOldTimes(srcDir, false));

    FileOps::Request req;
    req.kind = FileOps::Kind::Copy;
    req.destinationDir = dstRoot.path();
    req.sources = QStringList{srcDir};

    auto run = prepareWorker(54, req);
    QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
    startWorker(*run);
    QVERIFY(finishedSpy.wait(10000));
    run->thread.quit();
    run->thread.wait(5000);

    const QString dstDir = dstRoot.filePath(QStringLiteral("tempos"));
    struct stat srcFile{};
    struct stat dstFile{};
    struct stat srcLink{};
    struct stat dstLink{};
    struct stat srcFolder{};
    struct stat dstFolder{};
    QCOMPARE(::lstat(QFile::encodeName(file).constData(), &srcFile), 0);
    QCOMPARE(::lstat(QFile::encodeName(dstDir + QStringLiteral("/arquivo.bin")).constData(), &dstFile), 0);
    QCOMPARE(::lstat(QFile::encodeName(linkPath).constData(), &srcLink), 0);
    QCOMPARE(::lstat(QFile::encodeName(dstDir + QStringLiteral("/link")).constData(), &dstLink), 0);
    QCOMPARE(::lstat(QFile::encodeName(srcDir).constData(), &srcFolder), 0);
    QCOMPARE(::lstat(QFile::encodeName(dstDir).constData(), &dstFolder), 0);

    QCOMPARE(dstFile.st_mtim.tv_sec, srcFile.st_mtim.tv_sec);
    QCOMPARE(dstFile.st_mtim.tv_nsec, srcFile.st_mtim.tv_nsec);
    QVERIFY2(dstFile.st_atim.tv_sec > 1600000000, "atime de arquivo foi preservado");
    QCOMPARE(dstLink.st_mtim.tv_sec, srcLink.st_mtim.tv_sec);
    QVERIFY2(dstLink.st_atim.tv_sec > 1600000000, "atime de link foi preservado");
    QVERIFY2(dstFolder.st_mtim.tv_sec > 1600000000, "mtime de diretório foi preservado");
    QVERIFY2(dstFolder.st_atim.tv_sec > 1600000000, "atime de diretório foi preservado");

    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::Done);
}

void OperationsTest::cancelBetweenEexistRetriesSkipsNextPublish()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());

    {
        const QString source = srcRoot.filePath(QStringLiteral("copia.txt"));
        const QString occupied = dstRoot.filePath(QStringLiteral("copia.txt"));
        QVERIFY(writePayload(source, QByteArray("origem-copia")));
        QVERIFY(writePayload(occupied, QByteArray("destino-copia")));

        FileOps::Request req;
        req.kind = FileOps::Kind::Copy;
        req.destinationDir = dstRoot.path();
        req.sources = QStringList{source};

        auto run = prepareWorker(55, req);
        std::atomic<int> publishes{0};
        std::atomic<int> conflicts{0};
        setPublishHookForTests([&publishes, state = run->state](const QString &, const QString &,
                                                                int *errorCode) {
            if (++publishes == 1) {
                if (errorCode)
                    *errorCode = EEXIST;
                FileOps::requestCancel(state);
                return false;
            }
            return true;
        });
        const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });
        setConflictPendingHookForTests([&conflicts, state = run->state] {
            ++conflicts;
            FileOps::answerConflict(state, ConflictChoice::KeepBoth, false);
        });
        const auto resetConflict = qScopeGuard([] { setConflictPendingHookForTests({}); });

        QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
        startWorker(*run);
        QVERIFY(finishedSpy.wait(10000));
        run->thread.quit();
        run->thread.wait(5000);

        const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
        QCOMPARE(results.size(), 1);
        QCOMPARE(results.at(0).status, FileOps::Status::Canceled);
        QCOMPARE(publishes.load(), 1);
        QCOMPARE(conflicts.load(), 1);
        QCOMPARE(fileContents(source), QByteArray("origem-copia"));
        QCOMPARE(fileContents(occupied), QByteArray("destino-copia"));
        QVERIFY(!hasLeftoverTemp(dstRoot.path()));
    }

    {
        const QString source = srcRoot.filePath(QStringLiteral("move.txt"));
        const QString occupied = dstRoot.filePath(QStringLiteral("move.txt"));
        QVERIFY(writePayload(source, QByteArray("origem-move")));
        QVERIFY(writePayload(occupied, QByteArray("destino-move")));

        FileOps::Request req;
        req.kind = FileOps::Kind::Move;
        req.destinationDir = dstRoot.path();
        req.sources = QStringList{source};

        auto run = prepareWorker(56, req);
        std::atomic<int> publishes{0};
        std::atomic<int> conflicts{0};
        setPublishHookForTests([&publishes, state = run->state](const QString &, const QString &,
                                                                int *errorCode) {
            if (++publishes == 1) {
                if (errorCode)
                    *errorCode = EEXIST;
                FileOps::requestCancel(state);
                return false;
            }
            return true;
        });
        const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });
        setConflictPendingHookForTests([&conflicts, state = run->state] {
            ++conflicts;
            FileOps::answerConflict(state, ConflictChoice::KeepBoth, false);
        });
        const auto resetConflict = qScopeGuard([] { setConflictPendingHookForTests({}); });

        QSignalSpy finishedSpy(run->worker, &BatchWorker::finished);
        startWorker(*run);
        QVERIFY(finishedSpy.wait(10000));
        run->thread.quit();
        run->thread.wait(5000);

        const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
        QCOMPARE(results.size(), 1);
        QCOMPARE(results.at(0).status, FileOps::Status::Canceled);
        QCOMPARE(publishes.load(), 1);
        QCOMPARE(conflicts.load(), 1);
        QCOMPARE(fileContents(source), QByteArray("origem-move"));
        QCOMPARE(fileContents(occupied), QByteArray("destino-move"));
        QVERIFY(!hasLeftoverTemp(dstRoot.path()));
    }
}

QTEST_MAIN(OperationsTest)
#include "operations_test.moc"
