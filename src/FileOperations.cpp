#include "FileOperations.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QThread>

#include <cerrno>
#include <fcntl.h>
#include <linux/fs.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

QMutex g_hookMutex;
std::function<void()> g_afterChunkHook;
std::function<bool(const QString &, const QString &, int *)> g_publishHook;
std::function<bool(const QString &)> g_verifySourceHook;
std::function<bool(const QString &)> g_removeSourceHook;
std::function<void()> g_conflictPendingHook;

template <typename T>
T copyHook(T &hook)
{
    QMutexLocker locker(&g_hookMutex);
    return hook;
}

void callAfterChunkHook()
{
    const auto hook = copyHook(g_afterChunkHook);
    if (hook)
        hook();
}

bool publishRename(const QString &from, const QString &to, int *errorCode)
{
    const auto hook = copyHook(g_publishHook);
    if (hook) {
        int err = 0;
        const bool doRealRename = hook(from, to, &err);
        if (!doRealRename) {
            if (errorCode)
                *errorCode = err != 0 ? err : EIO;
            return false;
        }
        // doRealRename == true: perform real renameat2; err from hook is ignored.
    }

    const QByteArray src = QFile::encodeName(from);
    const QByteArray dst = QFile::encodeName(to);
    const int rc = ::renameat2(AT_FDCWD, src.constData(), AT_FDCWD, dst.constData(), RENAME_NOREPLACE);
    const int err = rc == 0 ? 0 : errno;
    if (errorCode)
        *errorCode = err;
    return rc == 0;
}

bool removeSourceFile(const QString &path)
{
    const auto hook = copyHook(g_removeSourceHook);
    if (hook)
        return hook(path);
    return QFile::remove(path);
}

QString makeTempPath(const QString &dir, const QString &baseName, QString *error)
{
    for (int i = 0; i < 200; ++i) {
        const quint32 rnd = QRandomGenerator::global()->generate();
        const QString name = QStringLiteral(".fm-op-%1-%2-%3")
                                 .arg(quintptr(QThread::currentThreadId()))
                                 .arg(rnd, 8, 16, QLatin1Char('0'))
                                 .arg(baseName);
        const QString path = QDir(dir).filePath(name);
        const QByteArray encoded = QFile::encodeName(path);
        const int fd = ::open(encoded.constData(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (fd >= 0) {
            ::close(fd);
            // Arquivo vazio criado com O_EXCL; QFile::open(WriteOnly|Truncate) o reutiliza com segurança.
            return path;
        }
        if (errno != EEXIST) {
            if (error)
                *error = QString::fromLocal8Bit(strerror(errno));
            return {};
        }
    }
    if (error)
        *error = QStringLiteral("Não foi possível criar arquivo temporário");
    return {};
}

qint64 fileSizeForProgress(const QString &path)
{
    const QFileInfo fi(path);
    if (fi.isFile() && !fi.isSymLink())
        return fi.size();
    return 0;
}

QByteArray sha256File(const QString &path, QString *error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = f.errorString();
        return {};
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray buf;
    buf.resize(1024 * 1024);
    while (!f.atEnd()) {
        const qint64 n = f.read(buf.data(), buf.size());
        if (n < 0) {
            if (error)
                *error = f.errorString();
            return {};
        }
        hash.addData(QByteArrayView(buf.constData(), int(n)));
    }
    return hash.result();
}

bool verifyRegularFileUnchanged(const QString &path, const QByteArray &expectedDigest, QString *detail)
{
    const auto hook = copyHook(g_verifySourceHook);
    if (hook) {
        if (!hook(path)) {
            if (detail)
                *detail = QStringLiteral("Origem alterada durante a cópia");
            return false;
        }
        return true;
    }

    const QFileInfo fi(path);
    if (!fi.exists() || !fi.isFile() || fi.isSymLink()) {
        if (detail)
            *detail = QStringLiteral("Origem alterada durante a cópia");
        return false;
    }
    QString err;
    const QByteArray actual = sha256File(path, &err);
    if (actual.isEmpty() && !err.isEmpty()) {
        if (detail)
            *detail = QStringLiteral("Origem alterada durante a cópia: %1").arg(err);
        return false;
    }
    if (actual != expectedDigest) {
        if (detail)
            *detail = QStringLiteral("Origem alterada durante a cópia");
        return false;
    }
    return true;
}

const QString kCollisionMessage = QStringLiteral("Já existe um arquivo com esse nome. Escolha outro nome.");

void registerMetaTypes()
{
    static const int r1 = qRegisterMetaType<FileOps::Request>("FileOps::Request");
    static const int r2 = qRegisterMetaType<FileOps::Result>("FileOps::Result");
    static const int r3 = qRegisterMetaType<FileOps::Status>("FileOps::Status");
    static const int r4 = qRegisterMetaType<QVector<FileOps::Result>>("QVector<FileOps::Result>");
    Q_UNUSED(r1); Q_UNUSED(r2); Q_UNUSED(r3); Q_UNUSED(r4);
}

} // namespace

BatchWorker::BatchWorker(quint64 id, const FileOps::Request &request, std::shared_ptr<BatchState> state,
                         QObject *parent)
    : QObject(parent), m_id(id), m_request(request), m_state(std::move(state))
{
    registerMetaTypes();
}

bool BatchWorker::isCanceled() const
{
    if (!m_state)
        return false;
    QMutexLocker locker(&m_state->mutex);
    return m_state->cancelRequested;
}

void BatchWorker::emitProgress(qint64 doneBytes, qint64 totalBytes)
{
    int percent = 100;
    if (totalBytes > 0) {
        const qint64 clamped = qBound<qint64>(0, doneBytes, totalBytes);
        percent = int((clamped * 100) / totalBytes);
    }
    emit progress(m_id, percent, doneBytes, totalBytes);
}

void BatchWorker::run()
{
    registerMetaTypes();
    emit started(m_id);

    QVector<FileOps::Result> results;
    qint64 totalBytes = 0;
    for (const QString &s : m_request.sources)
        totalBytes += fileSizeForProgress(s);

    qint64 doneBytes = 0;
    emitProgress(doneBytes, totalBytes);

    for (const QString &source : m_request.sources) {
        if (isCanceled()) {
            FileOps::Result r;
            r.source = source;
            r.status = FileOps::Status::Canceled;
            results.push_back(r);
            emit itemDone(m_id, r);
            continue;
        }

        FileOps::Result r;
        const QString dest = QDir(m_request.destinationDir).filePath(QFileInfo(source).fileName());
        if (m_request.kind == FileOps::Kind::Copy)
            r = copyFileItem(source, dest, doneBytes, totalBytes);
        else
            r = moveItem(source, dest, doneBytes, totalBytes);
        results.push_back(r);
        emit itemDone(m_id, r);
    }

    emitProgress(doneBytes, totalBytes);
    emit finished(m_id, results);
}

FileOps::Result BatchWorker::copyFileItem(const QString &source, const QString &destination,
                                          qint64 &doneBytes, qint64 totalBytes)
{
    FileOps::Result r;
    r.source = source;
    r.destination = destination;

    const QFileInfo srcInfo(source);
    if (!srcInfo.exists()) {
        r.status = FileOps::Status::Failed;
        r.detail = QStringLiteral("Origem não encontrada");
        return r;
    }

    if (isCanceled()) {
        r.status = FileOps::Status::Canceled;
        return r;
    }

    QFile in(source);
    if (!in.open(QIODevice::ReadOnly)) {
        r.status = FileOps::Status::Failed;
        r.detail = in.errorString();
        return r;
    }

    QString tempErr;
    const QString tempPath = makeTempPath(QFileInfo(destination).absolutePath(), srcInfo.fileName(), &tempErr);
    if (tempPath.isEmpty()) {
        r.status = FileOps::Status::Failed;
        r.detail = tempErr.isEmpty() ? QStringLiteral("Não foi possível criar arquivo temporário") : tempErr;
        return r;
    }
    QFile out(tempPath);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        r.status = FileOps::Status::Failed;
        r.detail = out.errorString();
        QFile::remove(tempPath);
        return r;
    }

    const qint64 chunkSize = 1024 * 1024;
    QByteArray buf;
    buf.resize(int(chunkSize));
    bool canceled = false;
    while (!in.atEnd()) {
        if (isCanceled()) {
            canceled = true;
            break;
        }
        const qint64 n = in.read(buf.data(), buf.size());
        if (n < 0) {
            out.close();
            QFile::remove(tempPath);
            r.status = FileOps::Status::Failed;
            r.detail = in.errorString();
            return r;
        }
        qint64 writtenTotal = 0;
        while (writtenTotal < n) {
            const qint64 w = out.write(buf.constData() + writtenTotal, n - writtenTotal);
            if (w < 0) {
                out.close();
                QFile::remove(tempPath);
                r.status = FileOps::Status::Failed;
                r.detail = out.errorString();
                return r;
            }
            writtenTotal += w;
        }
        if (!out.flush()) {
            out.close();
            QFile::remove(tempPath);
            r.status = FileOps::Status::Failed;
            r.detail = out.errorString();
            return r;
        }
        doneBytes += n;
        r.bytes += n;
        emitProgress(doneBytes, totalBytes);
        callAfterChunkHook();
        if (isCanceled()) {
            canceled = true;
            break;
        }
    }

    in.close();
    out.close();
    if (out.error() != QFileDevice::NoError) {
        QFile::remove(tempPath);
        r.status = FileOps::Status::Failed;
        r.detail = out.errorString();
        return r;
    }

    if (canceled || isCanceled()) {
        QFile::remove(tempPath);
        r.status = FileOps::Status::Canceled;
        // roll back doneBytes for this item? progress reported done bytes - leave as is; simpler
        return r;
    }

    if (!QFile::setPermissions(tempPath, srcInfo.permissions())) {
        QFile::remove(tempPath);
        r.status = FileOps::Status::Failed;
        r.detail = QStringLiteral("Não foi possível preservar permissões do arquivo");
        return r;
    }

    if (isCanceled()) {
        QFile::remove(tempPath);
        r.status = FileOps::Status::Canceled;
        return r;
    }

    int err = 0;
    if (!publishRename(tempPath, destination, &err)) {
        QFile::remove(tempPath);
        if (err == EEXIST)
            r.detail = kCollisionMessage;
        else
            r.detail = QString::fromLocal8Bit(strerror(err));
        r.status = FileOps::Status::Failed;
        return r;
    }

    r.status = FileOps::Status::Done;
    return r;
}

FileOps::Result BatchWorker::moveItem(const QString &source, const QString &destination,
                                      qint64 &doneBytes, qint64 totalBytes)
{
    FileOps::Result r;
    r.source = source;
    r.destination = destination;

    const QFileInfo srcInfo(source);
    if (!srcInfo.exists()) {
        r.status = FileOps::Status::Failed;
        r.detail = QStringLiteral("Origem não encontrada");
        return r;
    }

    if (isCanceled()) {
        r.status = FileOps::Status::Canceled;
        return r;
    }

    // Try direct rename first (same fs)
    int err = 0;
    if (publishRename(source, destination, &err)) {
        const qint64 sz = fileSizeForProgress(destination);
        doneBytes += sz;
        r.bytes = sz;
        emitProgress(doneBytes, totalBytes);
        r.status = FileOps::Status::Done;
        return r;
    }

    if (err == EXDEV) {
        QString digestErr;
        const QByteArray srcDigest = sha256File(source, &digestErr);
        if (srcDigest.isEmpty() && !digestErr.isEmpty()) {
            r.status = FileOps::Status::Failed;
            r.detail = QStringLiteral("Não foi possível verificar origem: %1").arg(digestErr);
            return r;
        }

        FileOps::Result copyRes = copyFileItem(source, destination, doneBytes, totalBytes);
        if (copyRes.status != FileOps::Status::Done) {
            copyRes.source = source;
            copyRes.destination = destination;
            return copyRes;
        }

        QString verifyDetail;
        if (!verifyRegularFileUnchanged(source, srcDigest, &verifyDetail)) {
            copyRes.status = FileOps::Status::PublishedSourceChanged;
            copyRes.detail = verifyDetail.isEmpty() ? QStringLiteral("Origem alterada durante a cópia") : verifyDetail;
            return copyRes;
        }
        if (!removeSourceFile(source)) {
            copyRes.status = FileOps::Status::Done;
            copyRes.detail = QStringLiteral("Cópia concluída, mas a origem não pôde ser removida por completo");
            return copyRes;
        }
        copyRes.status = FileOps::Status::Done;
        return copyRes;
    }

    if (err == EEXIST) {
        r.status = FileOps::Status::Failed;
        r.detail = kCollisionMessage;
    } else {
        r.status = FileOps::Status::Failed;
        r.detail = QString::fromLocal8Bit(strerror(err));
    }
    return r;
}

FileOps::Result BatchWorker::processItem(const QString &source, qint64 &doneBytes, qint64 totalBytes)
{
    const QString dest = QDir(m_request.destinationDir).filePath(QFileInfo(source).fileName());
    if (m_request.kind == FileOps::Kind::Copy)
        return copyFileItem(source, dest, doneBytes, totalBytes);
    return moveItem(source, dest, doneBytes, totalBytes);
}

namespace FileOps {

void requestCancel(const std::shared_ptr<BatchState> &state)
{
    if (!state)
        return;
    QMutexLocker locker(&state->mutex);
    state->cancelRequested = true;
    state->condition.wakeAll();
}

void answerConflict(const std::shared_ptr<BatchState> &state, ConflictChoice choice, bool applyToRest)
{
    if (!state)
        return;
    QMutexLocker locker(&state->mutex);
    state->decision = choice;
    state->applyToRest = applyToRest;
    state->decisionReady = true;
    state->condition.wakeAll();
}

} // namespace FileOps

void setAfterChunkHookForTests(std::function<void()> hook)
{
    QMutexLocker locker(&g_hookMutex);
    g_afterChunkHook = std::move(hook);
}

void setPublishHookForTests(std::function<bool(const QString &, const QString &, int *)> hook)
{
    QMutexLocker locker(&g_hookMutex);
    g_publishHook = std::move(hook);
}

void setVerifySourceHookForTests(std::function<bool(const QString &)> hook)
{
    QMutexLocker locker(&g_hookMutex);
    g_verifySourceHook = std::move(hook);
}

void setRemoveSourceHookForTests(std::function<bool(const QString &)> hook)
{
    QMutexLocker locker(&g_hookMutex);
    g_removeSourceHook = std::move(hook);
}

void setConflictPendingHookForTests(std::function<void()> hook)
{
    QMutexLocker locker(&g_hookMutex);
    g_conflictPendingHook = std::move(hook);
}
