#include "FavoritesModel.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSet>
#include <QSettings>

#include <chrono>

namespace {
constexpr char kItemsKey[] = "favorites/items";
constexpr char kPathKey[] = "path";
constexpr char kLabelKey[] = "label";
}

FavoritesModel::FavoritesModel(QSettings *settings, QObject *parent)
    : QObject(parent), m_settings(settings)
{
    if (!m_settings)
        m_ownedSettings = new QSettings(QStringLiteral("fm"), QStringLiteral("fm"), this);
    if (!m_settings)
        m_settings = m_ownedSettings;
    load();
}

QVector<FavoritesModel::Favorite> FavoritesModel::items() const
{
    return m_items;
}

int FavoritesModel::count() const
{
    return m_items.size();
}

bool FavoritesModel::isAvailable(int index) const
{
    return index >= 0 && index < m_items.size() && QDir(m_items.at(index).path).exists();
}

bool FavoritesModel::add(const QString &path, const QString &label)
{
    const QString clean = QDir::cleanPath(path);
    if (clean.isEmpty() || clean == QStringLiteral("/"))
        return false;

    QLockFile lock(lockFilePath());
    if (!lockForWrite(lock))
        return false;

    Items current = persisted();
    if (indexOfPath(current, clean) >= 0)
        return false;

    QString text = label;
    if (text.isEmpty()) {
        text = clean == QDir::homePath() ? tr("Pasta pessoal") : QFileInfo(clean).fileName();
        if (text.isEmpty())
            text = clean;
    }

    current.append({ clean, text });
    if (!save(current))
        return false;
    m_items = current;
    lock.unlock();
    emit changed();
    return true;
}

bool FavoritesModel::remove(int index)
{
    if (index < 0 || index >= m_items.size())
        return false;

    QLockFile lock(lockFilePath());
    if (!lockForWrite(lock))
        return false;

    const QString path = m_items.at(index).path;
    Items current = persisted();
    const int at = indexOfPath(current, path);
    if (at < 0)
        return false;
    current.removeAt(at);
    if (!save(current))
        return false;
    m_items = current;
    lock.unlock();
    emit changed();
    return true;
}

bool FavoritesModel::move(int from, int to)
{
    if (from == to || from < 0 || to < 0 || from >= m_items.size() || to >= m_items.size())
        return false;

    QLockFile lock(lockFilePath());
    if (!lockForWrite(lock))
        return false;

    const QString sourcePath = m_items.at(from).path;
    const QString targetPath = m_items.at(to).path;
    Items current = persisted();
    const int source = indexOfPath(current, sourcePath);
    const int target = indexOfPath(current, targetPath);
    if (source < 0 || target < 0 || source == target)
        return false;
    current.move(source, target);
    if (!save(current))
        return false;
    m_items = current;
    lock.unlock();
    emit changed();
    return true;
}

bool FavoritesModel::reorder(const QVector<int> &order)
{
    QLockFile lock(lockFilePath());
    if (!lockForWrite(lock))
        return false;

    if (order.size() != m_items.size())
        return false;

    QVector<QString> paths;
    QSet<QString> seen;
    for (int index : order) {
        if (index < 0 || index >= m_items.size())
            return false;
        const QString path = m_items.at(index).path;
        if (seen.contains(path))
            return false;
        seen.insert(path);
        paths.append(path);
    }

    Items current = persisted();
    Items reordered;
    reordered.reserve(current.size());
    for (const QString &path : paths) {
        const int at = indexOfPath(current, path);
        if (at < 0)
            return false;
        reordered.append(current.at(at));
    }
    for (const Favorite &favorite : current) {
        if (!seen.contains(favorite.path))
            reordered.append(favorite);
    }
    if (reordered == current)
        return false;

    if (!save(reordered))
        return false;
    m_items = reordered;
    lock.unlock();
    emit changed();
    return true;
}

bool FavoritesModel::setPath(int index, const QString &path)
{
    if (index < 0 || index >= m_items.size())
        return false;

    QLockFile lock(lockFilePath());
    if (!lockForWrite(lock))
        return false;

    const QString oldPath = m_items.at(index).path;
    const QString clean = QDir::cleanPath(path);
    if (clean.isEmpty() || clean == QStringLiteral("/") || !QDir(clean).exists()
        || clean == oldPath)
        return false;

    Items current = persisted();
    const int at = indexOfPath(current, oldPath);
    if (at < 0 || indexOfPath(current, clean) >= 0)
        return false;

    current[at].path = clean;
    if (!save(current))
        return false;
    m_items = current;
    lock.unlock();
    emit changed();
    return true;
}

void FavoritesModel::load()
{
    m_items = persisted();
}

QString FavoritesModel::lockFilePath() const
{
    return m_settings->fileName() + QStringLiteral(".favorites.lock");
}

bool FavoritesModel::lockForWrite(QLockFile &lock) const
{
    QDir().mkpath(QFileInfo(lock.fileName()).absolutePath());
    lock.setStaleLockTime(std::chrono::milliseconds(30000));
    return lock.tryLock(std::chrono::milliseconds(5000));
}

FavoritesModel::Items FavoritesModel::persisted() const
{
    Items items;
    m_settings->sync();
    const QByteArray raw = m_settings->value(QLatin1String(kItemsKey)).toByteArray();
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
        const QString label = object.value(QLatin1String(kLabelKey)).toString();
        items.append({ clean, label.isEmpty() ? QFileInfo(clean).fileName() : label });
    }
    return items;
}

bool FavoritesModel::save(const Items &items)
{
    QJsonArray array;
    for (const Favorite &favorite : items) {
        QJsonObject object;
        object.insert(QLatin1String(kPathKey), favorite.path);
        object.insert(QLatin1String(kLabelKey), favorite.label);
        array.append(object);
    }

    const QString payload =
        QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));
    const QVariant previous = m_settings->value(QLatin1String(kItemsKey));

    // QSettings mantém AccessError após a primeira falha; instância nova mede cada tentativa.
    QSettings writer(m_settings->fileName(), m_settings->format());
    writer.setValue(QLatin1String(kItemsKey), payload);
    writer.sync();
    if (writer.status() == QSettings::NoError) {
        m_settings->sync();
        return true;
    }

    if (previous.isValid())
        m_settings->setValue(QLatin1String(kItemsKey), previous);
    else
        m_settings->remove(QLatin1String(kItemsKey));
    m_settings->sync();
    return false;
}

int FavoritesModel::indexOfPath(const Items &items, const QString &path)
{
    for (int i = 0; i < items.size(); ++i) {
        if (items.at(i).path == path)
            return i;
    }
    return -1;
}
