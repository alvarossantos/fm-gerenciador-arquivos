#include "TrashService.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <QDir>
#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <unistd.h>

namespace {

int hexDigit(int ch);

QString decodePercentEncoded(QString path)
{
    QByteArray bytes;
    bytes.reserve(path.size());
    for (int i = 0; i < path.size(); ++i) {
        const QChar c = path.at(i);
        if (c == QLatin1Char('%') && i + 2 < path.size()) {
            const int h = hexDigit(path.at(i + 1).toLatin1());
            const int l = hexDigit(path.at(i + 2).toLatin1());
            if (h >= 0 && l >= 0) {
                bytes.append(static_cast<char>((h << 4) | l));
                i += 2;
                continue;
            }
        }
        bytes.append(QString(c).toUtf8());
    }
    return QString::fromUtf8(bytes);
}

int hexDigit(int ch)
{
    if (ch >= '0' && ch <= '9')
        return ch - '0';
    if (ch >= 'A' && ch <= 'F')
        return ch - 'A' + 10;
    if (ch >= 'a' && ch <= 'f')
        return ch - 'a' + 10;
    return -1;
}

// Lê um .trashinfo no formato freedesktop e devolve Path e DeletionDate.
struct TrashInfo {
    QString path;
    QDateTime deletionDate;
    bool valid;
};

TrashInfo readTrashinfo(const QString &trashinfoPath)
{
    TrashInfo info;
    info.valid = false;

    QFile file(trashinfoPath);
    if (!file.open(QIODevice::ReadOnly))
        return info;

    const QByteArray raw = file.readAll();
    const QString content = QString::fromUtf8(raw);

    bool inTrashInfo = false;
    for (const QStringView line : QStringView(content).split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        const QString trimmed = line.toString().trimmed();
        if (trimmed == QLatin1String("[Trash Info]")) {
            inTrashInfo = true;
            continue;
        }
        if (trimmed.startsWith(QLatin1Char('[')) && inTrashInfo)
            break;
        if (!inTrashInfo)
            continue;

        const int eq = trimmed.indexOf(QLatin1Char('='));
        if (eq < 0)
            continue;
        const QString key = trimmed.left(eq).trimmed();
        const QString value = trimmed.mid(eq + 1).trimmed();

        if (key == QLatin1String("Path"))
            info.path = value;
        else if (key == QLatin1String("DeletionDate")) {
            info.deletionDate = QDateTime::fromString(value, Qt::ISODate);
            if (!info.deletionDate.isValid())
                info.deletionDate = QDateTime::fromString(value, QStringLiteral("yyyy-MM-ddThh:mm:ss"));
        }
    }

    info.valid = !info.path.isEmpty();
    return info;
}

// Verifica se o caminho (já decodificado) contém componentes ".." que escapem da raiz.
bool hasEscapeDotDot(const QString &path)
{
    const QStringList parts = path.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    for (const QString &part : parts) {
        if (part == QLatin1String(".."))
            return true;
    }
    return false;
}

} // namespace

QString TrashService::defaultTrashRoot()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/Trash";
}

TrashService::TrashService(const QString &root) : m_root(root)
{
    if (m_root.isEmpty())
        m_root = defaultTrashRoot();
}

QVector<TrashItem> TrashService::list(QString *error) const
{
    if (error)
        *error = QString();

    QVector<TrashItem> out;

    const QDir filesDir(m_root + "/files");
    if (!filesDir.exists())
        return out;

    const QStringList files = filesDir.entryList(QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden);
    const QDir infoDir(m_root + "/info");

    for (const QString &id : files) {
        const QString trashedPath = filesDir.filePath(id);
        const QString trashinfoPath = infoDir.filePath(id + QLatin1String(".trashinfo"));

        // .trashinfo sem arquivo correspondente é ignorado
        if (!QFile::exists(trashedPath))
            continue;

        TrashItem item;
        item.id = id;
        item.trashedPath = trashedPath;

        const TrashInfo info = readTrashinfo(trashinfoPath);
        if (!info.valid) {
            item.restorable = false;
            item.problem = QStringLiteral("Metadados ausentes ou inválidos");
            item.name = id;
            item.originPath = QString();
            item.originDir = QString();
            out.append(item);
            continue;
        }

        item.originPath = decodePercentEncoded(info.path);
        const QFileInfo fi(item.originPath);
        item.name = fi.fileName();
        item.originDir = fi.dir().absolutePath();
        item.deletedAt = info.deletionDate;

        // Caminhos relativos são resolvidos a partir do diretório da lixeira pessoal;
        // componentes ".." são recusados.
        if (!QFileInfo(item.originPath).isAbsolute()) {
            const QString resolved = QDir(m_root).absoluteFilePath(item.originPath);
            if (hasEscapeDotDot(item.originPath)) {
                item.restorable = false;
                item.problem = QStringLiteral("Caminho de origem inválido");
                out.append(item);
                continue;
            }
            item.originPath = resolved;
            item.originDir = QFileInfo(resolved).dir().absolutePath();
        } else if (hasEscapeDotDot(item.originPath)) {
            item.restorable = false;
            item.problem = QStringLiteral("Caminho de origem inválido");
            out.append(item);
            continue;
        }

        item.restorable = true;
        out.append(item);
    }

    // Ordena por data de exclusão, mais recente primeiro
    std::sort(out.begin(), out.end(),
              [](const TrashItem &a, const TrashItem &b) {
                  return a.deletedAt > b.deletedAt;
              });

    return out;
}

RestoreStatus TrashService::restore(const TrashItem &item, QString *detail) const
{
    if (detail)
        *detail = QString();

    // Pasta de origem ausente: recusa, mantém item e .trashinfo
    if (!QDir(item.originDir).exists()) {
        if (detail)
            *detail = QStringLiteral("Pasta de origem não existe: %1").arg(item.originDir);
        return RestoreStatus::MissingMetadata;
    }

    const QByteArray src = QFile::encodeName(item.trashedPath);
    const QByteArray dst = QFile::encodeName(item.originPath);

    // Destino ocupado: preserva ambos
    if (QFile::exists(item.originPath)) {
        if (detail)
            *detail = QStringLiteral("Destino já existe: %1").arg(item.originPath);
        return RestoreStatus::Occupied;
    }

    const int rc = ::renameat2(AT_FDCWD, src.constData(), AT_FDCWD, dst.constData(), RENAME_NOREPLACE);
    const int err = rc == 0 ? 0 : errno;

    if (rc != 0) {
        if (err == EXDEV) {
            if (detail)
                *detail = QStringLiteral("Volumes diferentes: não é possível restaurar");
            return RestoreStatus::Failed;
        }
        if (detail)
            *detail = QStringLiteral("Falha ao restaurar: %1").arg(strerror(err));
        return RestoreStatus::Failed;
    }

    // Sucesso: remove o .trashinfo. Se só isso falhar, ainda assim o item foi restaurado.
    const QString trashinfoPath = m_root + "/info/" + item.id + QLatin1String(".trashinfo");
    if (!QFile::remove(trashinfoPath)) {
        if (detail)
            *detail = QStringLiteral("Item restaurado, mas não foi possível remover o metadado");
        return RestoreStatus::MetadataCleanupFailed;
    }

    return RestoreStatus::Ok;
}
