#include "RecentesWorker.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSettings>
#include <QTimer>

#include <algorithm>
#include <chrono>

namespace {
constexpr char kEntriesKey[] = "recentes/entries";
constexpr char kPathKey[] = "path";
constexpr char kFolderKey[] = "folder";
constexpr char kOpenedAtKey[] = "openedAt";
constexpr int kMaxEntries = 100;
}

RecentesWorker::RecentesWorker(QObject *parent)
    : QObject(parent) {}

void RecentesWorker::setSettings(QSettings *settings)
{
    m_settings = settings;
}

void RecentesWorker::enqueue(const RecentOp &op)
{
    bool wasEmpty;
    {
        QMutexLocker locker(&m_queueMutex);
        wasEmpty = m_ops.isEmpty();
        m_ops.append(op);
    }
    if (wasEmpty)
        QTimer::singleShot(0, this, &RecentesWorker::processNext);
}

bool RecentesWorker::hasPendingWork()
{
    QMutexLocker locker(&m_queueMutex);
    return !m_ops.isEmpty();
}

QVector<RecentOp> RecentesWorker::takeAll()
{
    QMutexLocker locker(&m_queueMutex);
    QVector<RecentOp> ops = m_ops;
    m_ops.clear();
    return ops;
}

void RecentesWorker::processNext()
{
    QVector<RecentOp> ops = takeAll();
    if (ops.isEmpty()) {
        Q_EMIT idle();
        return;
    }

    QLockFile lock(m_settings->fileName() + QStringLiteral(".recentes.lock"));
    QDir().mkpath(QFileInfo(lock.fileName()).absolutePath());
    lock.setStaleLockTime(std::chrono::milliseconds(30000));
    Q_EMIT lockAttempting();
    if (!lock.tryLock(std::chrono::milliseconds(5000))) {
        Q_EMIT done(false, {});
        return;
    }

    // 1. Ler estado atual sob lock.
    m_settings->sync();
    const QByteArray raw = m_settings->value(QLatin1String(kEntriesKey)).toByteArray();
    QVector<RecentEntry> items;
    if (!raw.isEmpty()) {
        QJsonParseError error;
        const QJsonDocument doc = QJsonDocument::fromJson(raw, &error);
        if (error.error == QJsonParseError::NoError && doc.isArray()) {
            for (const QJsonValue &value : doc.array()) {
                if (!value.isObject())
                    continue;
                const QJsonObject object = value.toObject();
                const QString path = object.value(QLatin1String(kPathKey)).toString();
                if (path.isEmpty())
                    continue;
                const QString clean = QDir::cleanPath(path);
                if (clean == QLatin1String("/"))
                    continue;
                if (std::any_of(items.begin(), items.end(),
                                [&](const RecentEntry &e) { return e.path == clean; }))
                    continue;
                QString folder = object.value(QLatin1String(kFolderKey)).toString();
                if (folder.isEmpty())
                    folder = QFileInfo(clean).dir().dirName().isEmpty()
                                 ? clean
                                 : QFileInfo(clean).dir().dirName();
                qint64 openedAt = object.value(QLatin1String(kOpenedAtKey)).toVariant().toLongLong();
                items.append({clean, folder, openedAt});
            }
        }
    }

    // 2. Aplicar alteração na memória.
    for (const RecentOp &op : ops) {
        if (op.kind == RecentOp::Kind::Add) {
            const QString clean = QDir::cleanPath(op.path);
            if (clean.isEmpty() || clean == QLatin1String("/"))
                continue;
            const int at = std::find_if(items.begin(), items.end(),
                                        [&](const RecentEntry &e) { return e.path == clean; }) - items.begin();
            RecentEntry entry{clean,
                              QFileInfo(clean).dir().dirName().isEmpty()
                                  ? clean
                                  : QFileInfo(clean).dir().dirName(),
                              QDateTime::currentMSecsSinceEpoch()};
            if (at >= 0 && at < items.size())
                items.remove(at);
            items.prepend(entry);
            while (items.size() > kMaxEntries)
                items.removeLast();
        } else {
            items.clear();
        }
    }

    // Ordenar: mais recente primeiro.
    std::sort(items.begin(), items.end(),
              [](const RecentEntry &a, const RecentEntry &b) {
                  return a.openedAt > b.openedAt;
              });

    // 3. Gravar.
    QJsonArray array;
    for (const RecentEntry &entry : items) {
        QJsonObject object;
        object.insert(QLatin1String(kPathKey), entry.path);
        object.insert(QLatin1String(kFolderKey), entry.folder);
        object.insert(QLatin1String(kOpenedAtKey), entry.openedAt);
        array.append(object);
    }

    const QString payload =
        QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));
    const QVariant previous = m_settings->value(QLatin1String(kEntriesKey));

    QSettings writer(m_settings->fileName(), m_settings->format());
    writer.setValue(QLatin1String(kEntriesKey), payload);
    writer.sync();
    const bool ok = (writer.status() == QSettings::NoError);

    if (ok) {
        m_settings->sync();
    } else {
        if (previous.isValid())
            m_settings->setValue(QLatin1String(kEntriesKey), previous);
        else
            m_settings->remove(QLatin1String(kEntriesKey));
        m_settings->sync();
    }

    lock.unlock();
    Q_EMIT done(ok, items);

    // Sinalizar idle quando a fila está vazia, permitindo fechamento limpo.
    {
        QMutexLocker locker(&m_queueMutex);
        if (m_ops.isEmpty())
            Q_EMIT idle();
    }
}
