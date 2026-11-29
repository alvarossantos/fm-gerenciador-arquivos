#include "FileOperations.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QScopeGuard>
#include <QThread>

#include <cerrno>
#include <cstdlib>
#include <limits>
#include <dirent.h>
#include <fcntl.h>
#include <linux/fs.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

QMutex g_hookMutex;
std::function<void()> g_afterChunkHook;
std::function<void(const QString &)> g_afterPublishHook;
std::function<bool(const QString &, const QString &, int *)> g_publishHook;
std::function<bool(const QString &)> g_verifySourceHook;
std::function<bool(const QString &)> g_removeSourceHook;
std::function<void()> g_conflictPendingHook;
std::function<void()> g_entryCopyHook;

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

void callAfterPublishHook(const QString &path)
{
    const auto hook = copyHook(g_afterPublishHook);
    if (hook)
        hook(path);
}

void callEntryCopyHook()
{
    const auto hook = copyHook(g_entryCopyHook);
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

struct StagingArea {
    QString dir;   // diretório privado .fm-op-*, na unidade de destino
    QString entry; // entrada criada dentro da área privada; de onde sai a publicação
    dev_t dirDevice = 0;
    ino_t dirInode = 0;
    dev_t entryDevice = 0;
    ino_t entryInode = 0;
    mode_t entryType = 0;
    bool entryCreated = false;
};

bool makeStagingArea(const QString &dir, const QString &baseName, StagingArea *area, QString *error)
{
    for (int i = 0; i < 200; ++i) {
        const quint32 rnd = QRandomGenerator::global()->generate();
        const QString name = QStringLiteral(".fm-op-%1-%2-%3")
                                 .arg(quintptr(QThread::currentThreadId()))
                                 .arg(rnd, 8, 16, QLatin1Char('0'))
                                 .arg(baseName);
        const QString path = QDir(dir).filePath(name);
        const QByteArray encoded = QFile::encodeName(path);
        // mkdir falha com EEXIST se outro processo já ocupar o nome: nunca reutilizamos a entrada alheia.
        if (::mkdir(encoded.constData(), 0700) == 0) {
            struct stat st{};
            if (::lstat(encoded.constData(), &st) != 0) {
                if (error)
                    *error = QString::fromLocal8Bit(strerror(errno));
                return false;
            }
            area->dir = path;
            area->entry = QDir(path).filePath(baseName);
            area->dirDevice = st.st_dev;
            area->dirInode = st.st_ino;
            return true;
        }
        if (errno != EEXIST) {
            if (error)
                *error = QString::fromLocal8Bit(strerror(errno));
            return false;
        }
    }
    if (error)
        *error = QStringLiteral("Não foi possível criar arquivo temporário");
    return false;
}

bool pathHasIdentity(const QString &path, dev_t device, ino_t inode, mode_t type = 0)
{
    struct stat st{};
    if (::lstat(QFile::encodeName(path).constData(), &st) != 0)
        return false;
    return st.st_dev == device && st.st_ino == inode
           && (type == 0 || (st.st_mode & S_IFMT) == type);
}

bool pathOccupied(const QString &path)
{
    struct stat st{};
    // lstat também vê links simbólicos quebrados, que contam como destino ocupado.
    return ::lstat(QFile::encodeName(path).constData(), &st) == 0;
}

QString numberedCandidate(const QString &base, const QString &suffix, int number)
{
    const QString stem = QStringLiteral("%1 (%2)").arg(base).arg(number);
    return suffix.isEmpty() ? stem : stem + QLatin1Char('.') + suffix;
}

QString freeNameAfter(const QString &occupied)
{
    const QFileInfo fi(occupied);
    QString base = fi.completeBaseName();
    const QString suffix = fi.suffix();
    int first = 2;
    if (base.endsWith(QLatin1Char(')'))) {
        const int open = base.lastIndexOf(QStringLiteral(" ("));
        if (open >= 0) {
            bool ok = false;
            const int current = base.mid(open + 2, base.size() - open - 3).toInt(&ok);
            if (ok && current >= 2) {
                first = current + 1;
                base = base.left(open);
            }
        }
    }
    const QString dir = fi.absolutePath();
    for (int number = first; number < first + 100; ++number) {
        const QString candidate = QDir(dir).filePath(numberedCandidate(base, suffix, number));
        if (!pathOccupied(candidate))
            return candidate;
    }
    return {};
}

constexpr qint64 kUnknownTotal = -1;

// Implementadas após directoryChildren(), para percorrer pastas sem seguir links.
bool calculateTreeBytes(const QString &path, qint64 *bytes);
bool totalBytesForSources(const QStringList &sources, qint64 *total);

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

QByteArray readLinkText(const QString &path, QString *error)
{
    const QByteArray encoded = QFile::encodeName(path);
    QByteArray buffer(4096, Qt::Uninitialized);
    const ssize_t n = ::readlink(encoded.constData(), buffer.data(), buffer.size());
    if (n < 0) {
        if (error)
            *error = QString::fromLocal8Bit(strerror(errno));
        return {};
    }
    if (n >= buffer.size()) {
        if (error)
            *error = QStringLiteral("Link simbólico muito longo");
        return {};
    }
    buffer.resize(int(n));
    return buffer;
}

QStringList directoryChildren(const QString &path, QString *error)
{
    DIR *dir = ::opendir(QFile::encodeName(path).constData());
    if (!dir) {
        if (error)
            *error = QString::fromLocal8Bit(strerror(errno));
        return {};
    }
    QStringList names;
    while (const dirent *entry = ::readdir(dir)) {
        const QByteArray name(entry->d_name);
        if (name == "." || name == "..")
            continue;
        names << QFile::decodeName(name);
    }
    ::closedir(dir);
    names.sort(Qt::CaseSensitive);
    return names;
}

bool calculateTreeBytes(const QString &path, qint64 *bytes)
{
    struct stat st{};
    if (::lstat(QFile::encodeName(path).constData(), &st) != 0)
        return false;

    if (S_ISREG(st.st_mode)) {
        if (st.st_size > std::numeric_limits<qint64>::max() - *bytes)
            return false;
        *bytes += st.st_size;
        return true;
    }
    if (S_ISDIR(st.st_mode)) {
        QString error;
        const QStringList children = directoryChildren(path, &error);
        if (!error.isEmpty())
            return false;
        for (const QString &name : children) {
            if (!calculateTreeBytes(QDir(path).filePath(name), bytes))
                return false;
        }
        return true;
    }
    // Links e entradas especiais não são seguidos nem abertos: não somam bytes.
    return true;
}

bool totalBytesForSources(const QStringList &sources, qint64 *total)
{
    qint64 sum = 0;
    for (const QString &source : sources) {
        qint64 bytes = 0;
        if (!calculateTreeBytes(source, &bytes))
            return false;
        if (bytes > std::numeric_limits<qint64>::max() - sum)
            return false;
        sum += bytes;
    }
    *total = sum;
    return true;
}

QString canonicalizeForContainment(const QString &path)
{
    // realpath exige que o caminho exista; para destinos ainda não publicados, resolvemos o
    // ancestral existente (que pode conter symlinks) e acrescentamos os componentes restantes.
    QString ancestor = QDir::cleanPath(path);
    QStringList missing;
    char *resolved = nullptr;
    while (!(resolved = ::realpath(QFile::encodeName(ancestor).constData(), nullptr))) {
        const QString parent = QFileInfo(ancestor).absolutePath();
        if (parent == ancestor)
            return QDir::cleanPath(path);
        missing.prepend(QFileInfo(ancestor).fileName());
        ancestor = parent;
    }
    QString result = QFile::decodeName(resolved);
    ::free(resolved);
    for (const QString &part : missing)
        result += QLatin1Char('/') + part;
    return QDir::cleanPath(result);
}

QString containmentError(const QString &source, const QString &destination, bool copying)
{
    struct stat st{};
    if (::lstat(QFile::encodeName(source).constData(), &st) != 0 || !S_ISDIR(st.st_mode))
        return {};
    const QString sourceCanonical = canonicalizeForContainment(source);
    const QString destinationCanonical = canonicalizeForContainment(destination);
    if (destinationCanonical == sourceCanonical
        || destinationCanonical.startsWith(sourceCanonical + QLatin1Char('/'))) {
        return copying ? QStringLiteral("Não é possível copiar uma pasta para dentro de si")
                       : QStringLiteral("Não é possível mover uma pasta para dentro de si");
    }
    return {};
}

QString unsupportedTypeDetail(mode_t type)
{
    if (S_ISFIFO(type))
        return QStringLiteral("Tipo de entrada não suportado: FIFO");
    if (S_ISSOCK(type))
        return QStringLiteral("Tipo de entrada não suportado: socket");
    if (S_ISCHR(type))
        return QStringLiteral("Tipo de entrada não suportado: dispositivo de caractere");
    if (S_ISBLK(type))
        return QStringLiteral("Tipo de entrada não suportado: dispositivo de bloco");
    return {};
}

const QString kCollisionMessage = QStringLiteral("Já existe um arquivo com esse nome. Escolha outro nome.");
const QString kChangedMessage = QStringLiteral("Origem alterada durante a cópia");
const QString kRemovalFailedMessage =
    QStringLiteral("Cópia concluída, mas a origem não pôde ser removida por completo");

struct EntrySnapshot {
    QString relative;
    dev_t device = 0;
    ino_t inode = 0;
    mode_t type = 0;
    mode_t mode = 0;
    qint64 size = 0;
    struct timespec mtime = {};
    QByteArray digest;
    QByteArray linkText;
};

struct SourceSnapshot {
    QVector<EntrySnapshot> entries;
};

bool collectSnapshot(const QString &path, const QString &relative, SourceSnapshot &snapshot, QString *error)
{
    struct stat st{};
    if (::lstat(QFile::encodeName(path).constData(), &st) != 0) {
        if (error)
            *error = errno == ENOENT ? QStringLiteral("Origem não encontrada")
                                     : QString::fromLocal8Bit(strerror(errno));
        return false;
    }

    EntrySnapshot entry;
    entry.relative = relative;
    entry.device = st.st_dev;
    entry.inode = st.st_ino;
    entry.type = st.st_mode & S_IFMT;
    entry.mode = st.st_mode & 07777;
    entry.size = st.st_size;
    entry.mtime = st.st_mtim;

    if (S_ISREG(st.st_mode)) {
        QString hashError;
        entry.digest = sha256File(path, &hashError);
        if (!hashError.isEmpty()) {
            if (error)
                *error = hashError;
            return false;
        }
    } else if (S_ISLNK(st.st_mode)) {
        QString linkError;
        entry.linkText = readLinkText(path, &linkError);
        if (!linkError.isEmpty()) {
            if (error)
                *error = linkError;
            return false;
        }
    } else if (!S_ISDIR(st.st_mode)) {
        if (error)
            *error = unsupportedTypeDetail(entry.type);
        return false;
    }

    snapshot.entries.append(entry);

    if (S_ISDIR(st.st_mode)) {
        QString readError;
        const QStringList children = directoryChildren(path, &readError);
        if (!readError.isEmpty()) {
            if (error)
                *error = readError;
            return false;
        }
        for (const QString &name : children) {
            const QString childRelative = relative.isEmpty() ? name : relative + QLatin1Char('/') + name;
            if (!collectSnapshot(QDir(path).filePath(name), childRelative, snapshot, error))
                return false;
        }
    }
    return true;
}

bool takeSnapshot(const QString &path, SourceSnapshot *snapshot, QString *error)
{
    snapshot->entries.clear();
    return collectSnapshot(path, QString(), *snapshot, error);
}

bool verifySourceUnchanged(const QString &source, const SourceSnapshot &expected, QString *detail)
{
    const auto hook = copyHook(g_verifySourceHook);
    if (hook) {
        if (!hook(source)) {
            if (detail)
                *detail = kChangedMessage;
            return false;
        }
        return true;
    }

    SourceSnapshot current;
    QString error;
    if (!takeSnapshot(source, &current, &error)) {
        if (detail)
            *detail = QStringLiteral("%1: %2").arg(kChangedMessage, error);
        return false;
    }
    if (current.entries.size() != expected.entries.size()) {
        if (detail)
            *detail = kChangedMessage;
        return false;
    }
    for (int i = 0; i < expected.entries.size(); ++i) {
        const EntrySnapshot &before = expected.entries.at(i);
        const EntrySnapshot &now = current.entries.at(i);
        if (before.relative != now.relative || before.device != now.device || before.inode != now.inode
            || before.type != now.type || before.mode != now.mode || before.size != now.size
            || before.mtime.tv_sec != now.mtime.tv_sec || before.mtime.tv_nsec != now.mtime.tv_nsec
            || before.digest != now.digest || before.linkText != now.linkText) {
            if (detail)
                *detail = kChangedMessage;
            return false;
        }
    }
    return true;
}

QHash<QString, ExpectedTreeEntry> expectedTreeEntries(const SourceSnapshot &snapshot)
{
    QHash<QString, ExpectedTreeEntry> out;
    for (const EntrySnapshot &entry : snapshot.entries) {
        ExpectedTreeEntry &item = out[entry.relative];
        item.type = int(entry.type);
        item.digest = entry.digest;
        item.linkText = entry.linkText;
    }
    return out;
}

bool preparedTreeMatches(const QHash<QString, ExpectedTreeEntry> &expected,
                         const QHash<QString, ExpectedTreeEntry> &prepared)
{
    if (expected.size() != prepared.size())
        return false;
    for (auto it = expected.constBegin(); it != expected.constEnd(); ++it) {
        const auto found = prepared.constFind(it.key());
        if (found == prepared.constEnd() || found.value().type != it.value().type)
            return false;
        if (it.value().type == S_IFREG && found.value().digest != it.value().digest)
            return false;
        if (it.value().type == S_IFLNK && found.value().linkText != it.value().linkText)
            return false;
    }
    return true;
}

bool preparedEntryMatches(const ExpectedTreeEntry &expected, mode_t preparedType,
                          const QByteArray &preparedDigest, const QByteArray &preparedLink)
{
    if (int(preparedType) != expected.type)
        return false;
    if (S_ISREG(preparedType) && preparedDigest != expected.digest)
        return false;
    if (S_ISLNK(preparedType) && preparedLink != expected.linkText)
        return false;
    return true;
}

bool removeTree(const QString &path, bool *removedAny = nullptr)
{
    const QFileInfo fi(path);
    if (fi.isDir() && !fi.isSymLink()) {
        const QByteArray encoded = QFile::encodeName(path);
        struct stat st{};
        const bool haveStat = ::lstat(encoded.constData(), &st) == 0;
        const mode_t originalMode = haveStat ? (st.st_mode & 07777) : 0700;
        // A pasta precisa de permissão de escrita para remover os próprios filhos.
        const bool changedMode = ::chmod(encoded.constData(), 0700) == 0;
        bool ok = true;
        const QStringList children = directoryChildren(path, nullptr);
        for (const QString &name : children) {
            if (!removeTree(QDir(path).filePath(name), removedAny)) {
                ok = false;
                break;
            }
        }
        if (ok)
            ok = QDir().rmdir(path);
        // Se algo falhou, devolvemos a permissão original para não deixar a árvore alterada.
        if (!ok && changedMode)
            ::chmod(encoded.constData(), originalMode);
        return ok;
    }
    if (QFile::remove(path)) {
        if (removedAny)
            *removedAny = true;
        return true;
    }
    return false;
}

bool cleanupStagingArea(const StagingArea &area, bool published)
{
    const bool ours = pathHasIdentity(area.dir, area.dirDevice, area.dirInode);
    if (!published && ours && area.entryCreated
        && pathHasIdentity(area.entry, area.entryDevice, area.entryInode, area.entryType)) {
        removeTree(area.entry);
    }
    // rmdir só remove diretório vazio: uma entrada alheia dentro da área nunca é apagada.
    if (ours)
        return QDir().rmdir(area.dir);
    return false;
}

// Remoção limitada à árvore verificada: nenhuma entrada acrescentada ou substituída
// depois da verificação pode ser apagada. O caminho só é removido se ainda corresponder
// à identidade (dev+inode+tipo) registrada no snapshot.
bool removeVerifiedTree(const QString &path, const QHash<QString, EntrySnapshot> &entries,
                        const QString &relative, bool *removedAny)
{
    const auto it = entries.constFind(relative);
    if (it == entries.constEnd())
        return true; // entrada acrescentada depois da verificação: preservar

    const EntrySnapshot &entry = *it;
    const QByteArray encoded = QFile::encodeName(path);
    struct stat st{};
    if (::lstat(encoded.constData(), &st) != 0) {
        if (removedAny)
            *removedAny = true; // a entrada verificada já não está mais na origem
        return true;
    }
    if (st.st_dev != entry.device || st.st_ino != entry.inode
        || (st.st_mode & S_IFMT) != entry.type) {
        // Substituição: nunca remover a entrada alheia. A raiz substituída impede a remoção.
        return !relative.isEmpty();
    }

    const mode_t currentMode = st.st_mode & 07777;
    if (currentMode != entry.mode) {
        // Permissões alteradas após a verificação: preservar.
        return !relative.isEmpty();
    }

    if (!S_ISDIR(st.st_mode)) {
        if (S_ISREG(st.st_mode)) {
            if (st.st_size != entry.size || st.st_mtim.tv_sec != entry.mtime.tv_sec
                || st.st_mtim.tv_nsec != entry.mtime.tv_nsec) {
                return !relative.isEmpty();
            }
            QString hashError;
            const QByteArray digest = sha256File(path, &hashError);
            if (!hashError.isEmpty() || digest != entry.digest)
                return !relative.isEmpty();
        } else if (S_ISLNK(st.st_mode)) {
            QString linkError;
            const QByteArray linkText = readLinkText(path, &linkError);
            if (!linkError.isEmpty() || linkText != entry.linkText)
                return !relative.isEmpty();
        }

        if (QFile::remove(path)) {
            if (removedAny)
                *removedAny = true;
            return true;
        }
        return false;
    }

    const mode_t originalMode = st.st_mode & 07777;
    const bool changedMode = ::chmod(encoded.constData(), 0700) == 0;
    bool ok = true;
    const QStringList children = directoryChildren(path, nullptr);
    for (const QString &name : children) {
        const QString childRelative = relative.isEmpty() ? name : relative + QLatin1Char('/') + name;
        if (!entries.contains(childRelative))
            continue; // entradas acrescentadas ficam intactas
        if (!removeVerifiedTree(QDir(path).filePath(name), entries, childRelative, removedAny))
            ok = false;
    }
    // Se sobrar qualquer filho (acrescentado ou substituído), rmdir falha e a pasta permanece.
    if (ok)
        ok = QDir().rmdir(path);
    if (!ok && changedMode)
        ::chmod(encoded.constData(), originalMode); // não deixar a árvore alterada em caso de falha
    return ok;
}

bool removeSourcePath(const QString &path, const SourceSnapshot &snapshot, bool *removedAny = nullptr)
{
    const auto hook = copyHook(g_removeSourceHook);
    if (hook)
        return hook(path); // assinatura dos hooks existentes permanece a mesma
    QHash<QString, EntrySnapshot> entries;
    for (const EntrySnapshot &entry : snapshot.entries)
        entries.insert(entry.relative, entry);
    return removeVerifiedTree(path, entries, QString(), removedAny);
}

struct PendingDir {
    QString staging;
    QString destination;
    mode_t mode = 0;
    bool root = false;
};

struct CopyContext {
    std::function<bool()> canceled;
    std::function<void(qint64)> addBytes;
    // Chamado quando a publicação encontra EEXIST; escreve o próximo nome livre.
    std::function<bool(const QString &, QString *)> retryDestination;
    // Árvore completa esperada (caminho relativo -> tipo/digest/texto do link),
    // capturada antes da cópia em movimentações EXDEV. Cada item preparado é
    // conferido contra sua entrada antes da publicação.
    const QHash<QString, ExpectedTreeEntry> *expectedTree = nullptr;
    QVector<PendingDir> dirs;
    int depth = 0;
    QString warnings;
};

struct CollisionState {
    bool keepBoth = false;
    bool canceled = false;
    bool skipped = false;
};

void addMtimeWarning(CopyContext &ctx, const QString &path)
{
    if (!ctx.warnings.isEmpty())
        ctx.warnings += QStringLiteral("; ");
    ctx.warnings += QStringLiteral("Não foi possível preservar mtime de %1").arg(QFileInfo(path).fileName());
}

FileOps::Result copyEntry(const QString &source, const QString &destination,
                          const QString &relative, CopyContext &ctx)
{
    callEntryCopyHook();
    FileOps::Result r;
    r.source = source;
    r.destination = destination;

    const ExpectedTreeEntry *expectedItem = nullptr;
    if (ctx.expectedTree) {
        const auto found = ctx.expectedTree->constFind(relative);
        if (found != ctx.expectedTree->constEnd())
            expectedItem = &found.value();
    }

    struct stat st{};
    if (::lstat(QFile::encodeName(source).constData(), &st) != 0) {
        r.detail = errno == ENOENT ? QStringLiteral("Origem não encontrada")
                                   : QString::fromLocal8Bit(strerror(errno));
        return r;
    }
    // A raiz da pasta precisa continuar gravável até a publicação: renameat2 de um
    // diretório somente leitura falha com EACCES. A permissão final vai depois dela.
    const bool isRootDir = S_ISDIR(st.st_mode) && ctx.depth == 0;
    const mode_t finalDirMode = st.st_mode & 07777;
    const QString unsupported = unsupportedTypeDetail(st.st_mode & S_IFMT);
    if (!unsupported.isEmpty()) {
        r.detail = unsupported;
        return r;
    }
    if (ctx.canceled && ctx.canceled()) {
        r.status = FileOps::Status::Canceled;
        return r;
    }

    QString tempError;
    StagingArea staging;
    if (!makeStagingArea(QFileInfo(destination).absolutePath(), QFileInfo(source).fileName(), &staging,
                         &tempError)) {
        r.detail = tempError.isEmpty() ? QStringLiteral("Não foi possível criar arquivo temporário") : tempError;
        return r;
    }
    const QString tempPath = staging.entry;
    QCryptographicHash copiedHash(QCryptographicHash::Sha256);
    bool published = false;
    const auto cleanup = qScopeGuard([&] { cleanupStagingArea(staging, published); });

    const auto captureEntryIdentity = [&staging, &tempPath] {
        struct stat entryStat{};
        if (::lstat(QFile::encodeName(tempPath).constData(), &entryStat) != 0)
            return false;
        staging.entryDevice = entryStat.st_dev;
        staging.entryInode = entryStat.st_ino;
        staging.entryType = entryStat.st_mode & S_IFMT;
        staging.entryCreated = true;
        return true;
    };

    const QByteArray tempEncoded = QFile::encodeName(tempPath);
    int rootFd = -1;
    const auto closeRootFd = qScopeGuard([&rootFd] {
        if (rootFd >= 0)
            ::close(rootFd);
    });
    if (S_ISLNK(st.st_mode)) {
        QString linkError;
        const QByteArray target = readLinkText(source, &linkError);
        if (!linkError.isEmpty()) {
            r.detail = linkError;
            return r;
        }
        if (::symlink(target.constData(), tempEncoded.constData()) != 0) {
            r.detail = QString::fromLocal8Bit(strerror(errno));
            return r;
        }
        captureEntryIdentity();
        struct timespec times[2] = { {}, st.st_mtim };
        times[0].tv_nsec = UTIME_OMIT; // decisão da spec: não preservar atime
        if (::utimensat(AT_FDCWD, tempEncoded.constData(), times, AT_SYMLINK_NOFOLLOW) != 0)
            addMtimeWarning(ctx, source);
    } else if (S_ISDIR(st.st_mode)) {
        if (::mkdir(tempEncoded.constData(), 0700) != 0) {
            r.detail = QString::fromLocal8Bit(strerror(errno));
            return r;
        }
        captureEntryIdentity();
        if (isRootDir) {
            rootFd = ::open(tempEncoded.constData(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
            if (rootFd < 0) {
                r.detail =
                    QStringLiteral("Não foi possível abrir diretório preparado para preservar permissões: %1")
                        .arg(QString::fromLocal8Bit(strerror(errno)));
                return r;
            }
        }
        PendingDir pending{tempPath, destination, st.st_mode & 07777, ctx.depth == 0};
        ctx.dirs.append(pending);
        ++ctx.depth;
        const auto leaveDir = qScopeGuard([&ctx] { --ctx.depth; });
        QString childrenError;
        const QStringList children = directoryChildren(source, &childrenError);
        if (!childrenError.isEmpty()) {
            r.detail = childrenError;
            return r;
        }
        for (const QString &name : children) {
            if (ctx.canceled && ctx.canceled()) {
                r.status = FileOps::Status::Canceled;
                return r;
            }
            const QString childRelative =
                relative.isEmpty() ? name : relative + QLatin1Char('/') + name;
            const FileOps::Result child = copyEntry(QDir(source).filePath(name),
                                                    QDir(tempPath).filePath(name), childRelative, ctx);
            r.bytes += child.bytes;
            if (child.status != FileOps::Status::Done) {
                r.status = child.status;
                r.detail = child.detail;
                return r;
            }
        }
        if (ctx.depth == 1) {
            // Permissões finais dos diretórios dos filhos para o pai, para permitir gravar dentro de pastas
            // somente leitura enquanto a árvore está sendo montada.
            for (auto it = ctx.dirs.crbegin(); it != ctx.dirs.crend(); ++it) {
                if (it->root)
                    continue; // a raiz recebe a permissão final depois da publicação
                const QString &target = it->destination;
                const QByteArray encoded = QFile::encodeName(target);
                if (::chmod(encoded.constData(), it->mode) != 0) {
                    r.detail = QStringLiteral("Não foi possível preservar permissões do diretório: %1")
                                   .arg(QString::fromLocal8Bit(strerror(errno)));
                    r.status = FileOps::Status::Failed;
                    return r;
                }
                // Timestamps de diretório não são preservados (decisão explícita da spec).
            }
            ctx.dirs.clear();
        }
    } else {
        QFile in(source);
        if (!in.open(QIODevice::ReadOnly)) {
            r.detail = in.errorString();
            return r;
        }
        QFile out(tempPath);
        if (!out.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
            r.detail = out.errorString();
            return r;
        }
        captureEntryIdentity();

        QByteArray buf;
        buf.resize(1024 * 1024);
        while (!in.atEnd()) {
            if (ctx.canceled && ctx.canceled()) {
                r.status = FileOps::Status::Canceled;
                return r;
            }
            const qint64 n = in.read(buf.data(), buf.size());
            if (n < 0) {
                r.detail = in.errorString();
                return r;
            }
            qint64 written = 0;
            while (written < n) {
                const qint64 w = out.write(buf.constData() + written, n - written);
                if (w < 0) {
                    r.detail = out.errorString();
                    return r;
                }
                written += w;
            }
            copiedHash.addData(QByteArrayView(buf.constData(), int(n)));
            if (!out.flush()) {
                r.detail = out.errorString();
                return r;
            }
            r.bytes += n;
            if (ctx.addBytes)
                ctx.addBytes(n);
            callAfterChunkHook();
            if (ctx.canceled && ctx.canceled()) {
                r.status = FileOps::Status::Canceled;
                return r;
            }
        }
        in.close();
        out.close();
        if (out.error() != QFileDevice::NoError) {
            r.detail = out.errorString();
            return r;
        }
        if (::chmod(tempEncoded.constData(), st.st_mode & 07777) != 0) {
            r.detail = QStringLiteral("Não foi possível preservar permissões do arquivo");
            return r;
        }
        struct timespec times[2] = { {}, st.st_mtim };
        times[0].tv_nsec = UTIME_OMIT; // decisão da spec: não preservar atime
        if (::utimensat(AT_FDCWD, tempEncoded.constData(), times, 0) != 0)
            addMtimeWarning(ctx, source);
    }

    // Todo item preparado é conferido contra o snapshot antes da publicação,
    // inclusive itens avulsos e links: tipo, digest dos bytes gravados e texto
    // do link. Para a raiz de pasta, confere a árvore completa.
    if (expectedItem) {
        struct stat preparedStat{};
        bool matches = ::lstat(QFile::encodeName(tempPath).constData(), &preparedStat) == 0;
        QByteArray preparedLink;
        if (matches && S_ISLNK(preparedStat.st_mode)) {
            QString linkError;
            preparedLink = readLinkText(tempPath, &linkError);
            matches = linkError.isEmpty();
        }
        if (matches) {
            matches = preparedEntryMatches(*expectedItem, preparedStat.st_mode & S_IFMT,
                                           copiedHash.result(), preparedLink);
        }
        if (matches && S_ISDIR(preparedStat.st_mode) && relative.isEmpty()) {
            SourceSnapshot prepared;
            QString treeError;
            matches = collectSnapshot(tempPath, QString(), prepared, &treeError)
                      && preparedTreeMatches(*ctx.expectedTree, expectedTreeEntries(prepared));
        }
        if (!matches) {
            r.status = FileOps::Status::Failed;
            r.detail = kChangedMessage;
            return r;
        }
    }

    if (ctx.canceled && ctx.canceled()) {
        r.status = FileOps::Status::Canceled;
        return r;
    }

    int err = 0;
    QString publishTarget = destination;
    for (int attempt = 0; attempt < 100; ++attempt) {
        // Cada retry é uma publicação: checar cancelamento imediatamente antes dela.
        if (ctx.canceled && ctx.canceled()) {
            r.status = FileOps::Status::Canceled;
            return r;
        }
        if (publishRename(tempPath, publishTarget, &err)) {
            published = true;
            r.destination = publishTarget;
            callAfterPublishHook(publishTarget);
            if (isRootDir && rootFd >= 0 && ::fchmod(rootFd, finalDirMode) != 0) {
                r.detail = QStringLiteral("Não foi possível preservar permissões do diretório: %1")
                               .arg(QString::fromLocal8Bit(strerror(errno)));
                r.status = FileOps::Status::Failed;
                return r;
            }
            r.status = FileOps::Status::Done;
            return r;
        }
        if (err != EEXIST || !ctx.retryDestination)
            break;
        QString next;
        if (!ctx.retryDestination(publishTarget, &next) || next.isEmpty())
            break;
        publishTarget = next;
    }
    r.detail = err == EEXIST ? kCollisionMessage : QString::fromLocal8Bit(strerror(err));
    return r;
}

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

ConflictChoice BatchWorker::reusableDecision() const
{
    if (!m_state)
        return ConflictChoice::None;
    QMutexLocker locker(&m_state->mutex);
    if (m_state->cancelRequested)
        return ConflictChoice::None;
    if (m_state->applyToRest && m_state->decision != ConflictChoice::None)
        return m_state->decision;
    return ConflictChoice::None;
}

ConflictChoice BatchWorker::askConflict(const QString &source, const QString &destination)
{
    if (!m_state)
        return ConflictChoice::Skip;
    int serial = 0;
    bool previousApplyToRest = false;
    {
        QMutexLocker locker(&m_state->mutex);
        if (m_state->cancelRequested)
            return ConflictChoice::None;
        ++m_state->requestSerial;
        serial = m_state->requestSerial;
        previousApplyToRest = m_state->applyToRest;
        m_state->decision = ConflictChoice::None;
        m_state->decisionReady = false;
    }

    emit conflict(m_id, source, destination);
    const auto hook = copyHook(g_conflictPendingHook);
    if (hook)
        hook(); // fora do mutex: o painel pode responder/chamar requestCancel

    m_state->mutex.lock();
    ConflictChoice decision = ConflictChoice::None;
    bool canceled = false;
    for (;;) {
        while (!m_state->cancelRequested && !m_state->decisionReady)
            m_state->condition.wait(&m_state->mutex);
        if (m_state->cancelRequested) {
            canceled = true;
            break;
        }
        if (m_state->answerSerial == serial) {
            decision = m_state->decision;
            break;
        }
        // Resposta obsoleta (serial de outro item): descarta e continua esperando.
        m_state->decision = ConflictChoice::None;
        m_state->decisionReady = false;
        m_state->applyToRest = previousApplyToRest;
    }
    m_state->mutex.unlock();
    if (canceled)
        return ConflictChoice::None; // cancelamento tem precedência sobre a resposta
    return decision == ConflictChoice::KeepBoth ? ConflictChoice::KeepBoth : ConflictChoice::Skip;
}

ConflictResolution BatchWorker::resolveConflict(const QString &source, const QString &destination,
                                                bool keepBothChosen)
{
    ConflictResolution res;
    res.destination = destination;
    res.keepBoth = keepBothChosen;
    if (!pathOccupied(destination))
        return res;

    ConflictChoice choice = keepBothChosen ? ConflictChoice::KeepBoth : reusableDecision();
    if (choice == ConflictChoice::None && !isCanceled())
        choice = askConflict(source, destination);
    if (choice == ConflictChoice::None || isCanceled()) {
        res.action = ConflictResolution::Action::Cancel;
        return res;
    }
    if (choice != ConflictChoice::KeepBoth) {
        res.action = ConflictResolution::Action::Skip;
        return res;
    }
    const QString free = freeNameAfter(destination);
    if (free.isEmpty()) {
        res.action = ConflictResolution::Action::Fail;
        return res;
    }
    res.keepBoth = true;
    res.destination = free;
    return res;
}

void BatchWorker::emitProgress(qint64 doneBytes, qint64 totalBytes)
{
    int percent = 100;
    if (totalBytes < 0) {
        percent = -1; // total desconhecido: o painel mostra só a contagem de itens
    } else if (totalBytes > 0) {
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
    qint64 totalBytes = kUnknownTotal;
    qint64 calculatedTotal = 0;
    if (totalBytesForSources(m_request.sources, &calculatedTotal))
        totalBytes = calculatedTotal;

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
    if (m_state) {
        QMutexLocker locker(&m_state->mutex);
        m_state->decision = ConflictChoice::None;
        m_state->decisionReady = false;
        m_state->applyToRest = false; // decisão vale somente para este lote
    }
    emit finished(m_id, results);
}

FileOps::Result BatchWorker::copyFileItem(const QString &source, const QString &destination,
                                          qint64 &doneBytes, qint64 totalBytes, bool keepBothChosen,
                                          const ExpectedSource *expected)
{
    // Recusar antes de resolveConflict() e antes de qualquer temporário, inclusive com destino via link.
    const QString containment = containmentError(source, destination, true);
    if (!containment.isEmpty()) {
        FileOps::Result rejected;
        rejected.source = source;
        rejected.destination = destination;
        rejected.status = FileOps::Status::Failed;
        rejected.detail = containment;
        return rejected;
    }

    const auto resolution = resolveConflict(source, destination, keepBothChosen);
    if (resolution.action == ConflictResolution::Action::Cancel) {
        FileOps::Result canceled;
        canceled.source = source;
        canceled.destination = resolution.destination;
        canceled.status = FileOps::Status::Canceled;
        return canceled;
    }
    if (resolution.action == ConflictResolution::Action::Skip
        || resolution.action == ConflictResolution::Action::Fail) {
        FileOps::Result skipped;
        skipped.source = source;
        skipped.destination = resolution.destination;
        skipped.status = resolution.action == ConflictResolution::Action::Skip
                             ? FileOps::Status::Skipped
                             : FileOps::Status::Failed;
        skipped.detail = kCollisionMessage;
        return skipped;
    }

    CollisionState collision{resolution.keepBoth, false, false};
    CopyContext ctx;
    if (expected)
        ctx.expectedTree = &expected->entries;
    ctx.canceled = [this] { return isCanceled(); };
    ctx.addBytes = [this, &doneBytes, totalBytes](qint64 n) {
        doneBytes += n;
        emitProgress(doneBytes, totalBytes);
    };
    ctx.retryDestination = [this, source, &collision](const QString &occupied, QString *next) {
        if (!collision.keepBoth) {
            const ConflictChoice choice = askConflict(source, occupied);
            if (choice == ConflictChoice::None) {
                collision.canceled = true;
                return false;
            }
            if (choice != ConflictChoice::KeepBoth) {
                collision.skipped = true;
                return false;
            }
            collision.keepBoth = true;
        }
        const QString candidate = freeNameAfter(occupied);
        if (candidate.isEmpty())
            return false;
        *next = candidate;
        return true;
    };

    FileOps::Result r = copyEntry(source, resolution.destination, QString(), ctx);
    r.source = source;
    if (r.destination.isEmpty())
        r.destination = resolution.destination;
    if (collision.canceled)
        r.status = FileOps::Status::Canceled;
    else if (collision.skipped)
        r.status = FileOps::Status::Skipped;
    if (!ctx.warnings.isEmpty()) {
        if (!r.detail.isEmpty())
            r.detail += QStringLiteral("; ");
        r.detail += ctx.warnings;
    }
    return r;
}

FileOps::Result BatchWorker::moveItem(const QString &source, const QString &destination,
                                      qint64 &doneBytes, qint64 totalBytes)
{
    FileOps::Result r;
    r.source = source;
    r.destination = destination;

    struct stat st{};
    if (::lstat(QFile::encodeName(source).constData(), &st) != 0) {
        r.status = FileOps::Status::Failed;
        r.detail = errno == ENOENT ? QStringLiteral("Origem não encontrada")
                                   : QString::fromLocal8Bit(strerror(errno));
        return r;
    }
    const QString unsupported = unsupportedTypeDetail(st.st_mode & S_IFMT);
    if (!unsupported.isEmpty()) {
        r.status = FileOps::Status::Failed;
        r.detail = unsupported;
        return r;
    }
    if (isCanceled()) {
        r.status = FileOps::Status::Canceled;
        return r;
    }

    // Comparar caminhos canônicos: destino via link para a origem também é sem efeito.
    const QString sourceCanonical = canonicalizeForContainment(source);
    const QString destCanonical = canonicalizeForContainment(destination);
    if (sourceCanonical == destCanonical) {
        r.status = FileOps::Status::NoOp;
        r.detail = QStringLiteral("Origem e destino são o mesmo caminho");
        return r;
    }
    const QString containment = containmentError(source, destination, false);
    if (!containment.isEmpty()) {
        r.status = FileOps::Status::Failed;
        r.detail = containment;
        return r;
    }

    const auto resolution = resolveConflict(source, destination, false);
    r.destination = resolution.destination;
    if (resolution.action == ConflictResolution::Action::Cancel) {
        r.status = FileOps::Status::Canceled;
        return r;
    }
    if (resolution.action == ConflictResolution::Action::Skip
        || resolution.action == ConflictResolution::Action::Fail) {
        r.status = resolution.action == ConflictResolution::Action::Skip
                       ? FileOps::Status::Skipped
                       : FileOps::Status::Failed;
        r.detail = kCollisionMessage;
        return r;
    }

    // Tentativa direta primeiro (mesmo filesystem); KeepBoth renomeia direto para o nome livre.
    CollisionState collision{resolution.keepBoth, false, false};
    QString target = resolution.destination;
    int err = 0;
    bool published = false;
    for (int attempt = 0; attempt < 100; ++attempt) {
        // Cada retry é uma publicação: checar cancelamento imediatamente antes dela.
        if (isCanceled()) {
            r.status = FileOps::Status::Canceled;
            return r;
        }
        if (publishRename(source, target, &err)) {
            published = true;
            r.destination = target;
            break;
        }
        if (err != EEXIST)
            break;
        if (!collision.keepBoth) {
            const ConflictChoice choice = askConflict(source, target);
            if (choice == ConflictChoice::None) {
                collision.canceled = true;
                break;
            }
            if (choice != ConflictChoice::KeepBoth) {
                collision.skipped = true;
                break;
            }
            collision.keepBoth = true;
        }
        const QString next = freeNameAfter(target);
        if (next.isEmpty())
            break;
        target = next;
    }
    if (collision.canceled) {
        r.status = FileOps::Status::Canceled;
        return r;
    }
    if (collision.skipped) {
        r.status = FileOps::Status::Skipped;
        r.detail = kCollisionMessage;
        return r;
    }
    if (published) {
        qint64 sz = 0;
        if (!calculateTreeBytes(target, &sz))
            sz = 0;
        doneBytes += sz;
        r.bytes = sz;
        emitProgress(doneBytes, totalBytes);
        r.status = FileOps::Status::Done;
        return r;
    }

    if (err == EXDEV) {
        SourceSnapshot snapshot;
        QString snapshotError;
        if (!takeSnapshot(source, &snapshot, &snapshotError)) {
            r.status = FileOps::Status::Failed;
            r.detail = QStringLiteral("Não foi possível verificar origem: %1").arg(snapshotError);
            return r;
        }

        ExpectedSource expected;
        expected.entries = expectedTreeEntries(snapshot);

        FileOps::Result copyRes = copyFileItem(source, target, doneBytes, totalBytes,
                                               collision.keepBoth, &expected);
        if (copyRes.status != FileOps::Status::Done) {
            copyRes.source = source;
            return copyRes;
        }

        QString verifyDetail;
        if (!verifySourceUnchanged(source, snapshot, &verifyDetail)) {
            copyRes.status = FileOps::Status::PublishedSourceChanged;
            copyRes.detail = verifyDetail.isEmpty() ? kChangedMessage : verifyDetail;
            return copyRes;
        }
        bool removedAny = false;
        if (!removeSourcePath(source, snapshot, &removedAny)) {
            // removeTree reporta os descendentes apagados; hooks de teste podem ter feito o mesmo.
            if (!removedAny) {
                for (const EntrySnapshot &entry : snapshot.entries) {
                    if (entry.relative.isEmpty())
                        continue;
                    const QString child = QDir(source).filePath(entry.relative);
                    struct stat childStat{};
                    if (::lstat(QFile::encodeName(child).constData(), &childStat) != 0) {
                        removedAny = true;
                        break;
                    }
                }
            }
            copyRes.status = FileOps::Status::SourceRemovalIncomplete;
            copyRes.detail = removedAny
                                 ? QStringLiteral("%1; remoção parcial: pelo menos um descendente da origem "
                                                  "foi removido")
                                       .arg(kRemovalFailedMessage)
                                 : kRemovalFailedMessage;
            return copyRes;
        }
        copyRes.status = FileOps::Status::Done;
        return copyRes;
    }

    r.status = FileOps::Status::Failed;
    r.detail = err == EEXIST ? kCollisionMessage : QString::fromLocal8Bit(strerror(err));
    return r;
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
    state->answerSerial = state->requestSerial;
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

void setAfterPublishHookForTests(std::function<void(const QString &)> hook)
{
    QMutexLocker locker(&g_hookMutex);
    g_afterPublishHook = std::move(hook);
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

void setEntryCopyHookForTests(std::function<void()> hook)
{
    QMutexLocker locker(&g_hookMutex);
    g_entryCopyHook = std::move(hook);
}
