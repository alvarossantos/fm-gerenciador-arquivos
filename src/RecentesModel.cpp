#include "RecentesModel.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSettings>

#include <chrono>

namespace {
constexpr char kEntriesKey[] = "recentes/entries";
constexpr char kPathKey[] = "path";
constexpr char kFolderKey[] = "folder";
constexpr char kOpenedAtKey[] = "openedAt";
constexpr int kMaxEntries = 100;
}

RecentesModel::RecentesModel(QSettings *settings, QObject *parent)
    : QObject(parent), m_settings(settings)
{
    if (!m_settings)
        m_ownedSettings = new QSettings(QStringLiteral("fm"), QStringLiteral("fm"), this);
    if (!m_settings)
        m_settings = m_ownedSettings;
    load();
}

QVector<RecentEntry> RecentesModel::items() const
{
    return m_items;
}

int RecentesModel::count() const
{
    return m_items.size();
}

bool RecentesModel::isAvailable(int index) const
{
    // Disponibilidade é calculada, não persistida: reavalia sempre.
    return index >= 0 && index < m_items.size() && QFileInfo(m_items.at(index).path).exists();
}

bool RecentesModel::add(const QString &path)
{
    const QString clean = QDir::cleanPath(path);
    if (clean.isEmpty() || clean == QStringLiteral("/"))
        return false;

    QLockFile lock(lockFilePath());
    if (!lockForWrite(lock))
        return false;

    Items current = persisted();

    const int at = indexOfPath(current, clean);
    if (at >= 0) {
        // Reabrir: move a entrada existente para o topo e atualiza o timestamp.
        RecentEntry entry = current.takeAt(at);
        entry.openedAt = QDateTime::currentDateTimeUtc();
        entry.folder = folderOf(clean);
        current.prepend(entry);
    } else {
        // Nova entrada no topo.
        current.prepend({ clean, folderOf(clean), QDateTime::currentDateTimeUtc() });
    }

    // Limite de 100 entradas: remove as mais antigas.
    while (current.size() > kMaxEntries)
        current.removeLast();

    if (!save(current)) {
        lock.unlock();
        return false;
    }
    m_items = current;
    lock.unlock();
    emit changed();
    return true;
}

bool RecentesModel::remove(int index)
{
    if (index < 0 || index >= m_items.size())
        return false;

    QLockFile lock(lockFilePath());
    if (!lockForWrite(lock))
        return false;

    const QString path = m_items.at(index).path;
    Items current = persisted();
    const int at = indexOfPath(current, path);
    if (at < 0) {
        lock.unlock();
        return false;
    }
    current.removeAt(at);
    if (!save(current)) {
        lock.unlock();
        return false;
    }
    m_items = current;
    lock.unlock();
    emit changed();
    return true;
}

void RecentesModel::clear()
{
    QLockFile lock(lockFilePath());
    if (!lockForWrite(lock))
        return;

    Items current = persisted();
    current.clear();
    if (!save(current)) {
        lock.unlock();
        return;
    }
    m_items.clear();
    lock.unlock();
    emit changed();
}

void RecentesModel::load()
{
    m_items = persisted();
}

QString RecentesModel::lockFilePath() const
{
    return m_settings->fileName() + QStringLiteral(".recentes.lock");
}

bool RecentesModel::lockForWrite(QLockFile &lock) const
{
    QDir().mkpath(QFileInfo(lock.fileName()).absolutePath());
    lock.setStaleLockTime(std::chrono::milliseconds(30000));
    return lock.tryLock(std::chrono::milliseconds(5000));
}

RecentesModel::Items RecentesModel::persisted() const
{
    Items items;
    m_settings->sync();
    const QByteArray raw = m_settings->value(QLatin1String(kEntriesKey)).toByteArray();
    if (raw.isEmpty())
        return items;

    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &error);
    if (error.error != QJsonParseError::NoError || !doc.isArray())
        return items;

    for (const QJsonValue &value : doc.array()) {
        if (!value.isObject())
            continue;
        const QJsonObject object = value.toObject();
        const QString path = object.value(QLatin1String(kPathKey)).toString();
        if (path.isEmpty())
            continue;
        const QString clean = QDir::cleanPath(path);
        if (clean == QStringLiteral("/") || indexOfPath(items, clean) >= 0)
            continue;
        const QString folder = object.value(QLatin1String(kFolderKey)).toString();
        const QString openedAtStr = object.value(QLatin1String(kOpenedAtKey)).toString();
        QDateTime openedAt = QDateTime::fromString(openedAtStr, Qt::ISODateWithMs);
        if (!openedAt.isValid())
            openedAt = QDateTime::currentDateTimeUtc();
        items.append({ clean, folder.isEmpty() ? folderOf(clean) : folder, openedAt });
    }

    // Ordenar: mais recente primeiro.
    std::sort(items.begin(), items.end(),
              [](const RecentEntry &a, const RecentEntry &b) {
                  return a.openedAt > b.openedAt;
              });
    return items;
}

bool RecentesModel::save(const Items &items)
{
    QJsonArray array;
    for (const RecentEntry &entry : items) {
        QJsonObject object;
        object.insert(QLatin1String(kPathKey), entry.path);
        object.insert(QLatin1String(kFolderKey), entry.folder);
        object.insert(QLatin1String(kOpenedAtKey), entry.openedAt.toString(Qt::ISODateWithMs));
        array.append(object);
    }

    const QString payload =
        QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));
    const QVariant previous = m_settings->value(QLatin1String(kEntriesKey));

    QSettings writer(m_settings->fileName(), m_settings->format());
    writer.setValue(QLatin1String(kEntriesKey), payload);
    writer.sync();
    if (writer.status() == QSettings::NoError) {
        m_settings->sync();
        return true;
    }

    if (previous.isValid())
        m_settings->setValue(QLatin1String(kEntriesKey), previous);
    else
        m_settings->remove(QLatin1String(kEntriesKey));
    m_settings->sync();
    return false;
}

int RecentesModel::indexOfPath(const Items &items, const QString &path)
{
    for (int i = 0; i < items.size(); ++i) {
        if (items.at(i).path == path)
            return i;
    }
    return -1;
}

QString RecentesModel::folderOf(const QString &path)
{
    const QFileInfo info(path);
    return info.dir().dirName().isEmpty() ? path : info.dir().dirName();
}
