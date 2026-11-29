#include "FavoritesModel.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>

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
    if (clean.isEmpty() || clean == QStringLiteral("/") || contains(clean))
        return false;

    QString text = label;
    if (text.isEmpty()) {
        text = clean == QDir::homePath() ? tr("Pasta pessoal") : QFileInfo(clean).fileName();
        if (text.isEmpty())
            text = clean;
    }

    m_items.append({ clean, text });
    save();
    emit changed();
    return true;
}

bool FavoritesModel::remove(int index)
{
    if (index < 0 || index >= m_items.size())
        return false;
    m_items.removeAt(index);
    save();
    emit changed();
    return true;
}

bool FavoritesModel::move(int from, int to)
{
    if (from == to || from < 0 || to < 0 || from >= m_items.size() || to >= m_items.size())
        return false;
    m_items.move(from, to);
    save();
    emit changed();
    return true;
}

bool FavoritesModel::reorder(const QVector<int> &order)
{
    if (order.size() != m_items.size())
        return false;

    QVector<Favorite> reordered;
    reordered.reserve(order.size());
    QVector<bool> seen(m_items.size(), false);
    for (int index : order) {
        if (index < 0 || index >= m_items.size() || seen[index])
            return false;
        seen[index] = true;
        reordered.append(m_items.at(index));
    }
    if (reordered == m_items)
        return false;

    m_items = reordered;
    save();
    emit changed();
    return true;
}

bool FavoritesModel::setPath(int index, const QString &path)
{
    if (index < 0 || index >= m_items.size())
        return false;

    const QString clean = QDir::cleanPath(path);
    if (clean.isEmpty() || clean == QStringLiteral("/"))
        return false;
    for (int i = 0; i < m_items.size(); ++i) {
        if (i != index && m_items.at(i).path == clean)
            return false;
    }
    if (!QDir(clean).exists() || m_items.at(index).path == clean)
        return false;

    m_items[index].path = clean;
    save();
    emit changed();
    return true;
}

void FavoritesModel::load()
{
    const QByteArray raw = m_settings->value(QLatin1String(kItemsKey)).toByteArray();
    if (raw.isEmpty())
        return;

    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &error);
    if (error.error != QJsonParseError::NoError || !doc.isArray())
        return;

    for (const QJsonValue &value : doc.array()) {
        if (!value.isObject())
            continue;
        const QJsonObject object = value.toObject();
        const QString path = object.value(QLatin1String(kPathKey)).toString();
        if (path.isEmpty())
            continue;
        const QString clean = QDir::cleanPath(path);
        if (clean == QStringLiteral("/") || contains(clean))
            continue;
        const QString label = object.value(QLatin1String(kLabelKey)).toString();
        m_items.append({ clean, label.isEmpty() ? QFileInfo(clean).fileName() : label });
    }
}

void FavoritesModel::save()
{
    QJsonArray array;
    for (const Favorite &favorite : m_items) {
        QJsonObject object;
        object.insert(QLatin1String(kPathKey), favorite.path);
        object.insert(QLatin1String(kLabelKey), favorite.label);
        array.append(object);
    }
    m_settings->setValue(QLatin1String(kItemsKey),
                         QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact)));
    m_settings->sync();
}

bool FavoritesModel::contains(const QString &path) const
{
    for (const Favorite &favorite : m_items) {
        if (favorite.path == path)
            return true;
    }
    return false;
}
