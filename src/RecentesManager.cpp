#include "RecentesManager.h"
#include "RecentesModel.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>

#include <algorithm>

RecentesManager::RecentesManager(QSettings *settings, QObject *parent)
    : QObject(parent), m_settings(settings)
{
    if (!m_settings)
        m_ownedSettings = new QSettings(QStringLiteral("fm"), QStringLiteral("fm"), this);
    if (!m_settings)
        m_settings = m_ownedSettings;

    m_model = new RecentesModel(m_settings, this);
}

RecentesManager::~RecentesManager()
{
    delete m_model;
    if (m_ownedSettings)
        delete m_ownedSettings;
}

RecentesModel *RecentesManager::model() const
{
    return m_model;
}

QVector<RecentEntry> RecentesManager::items() const
{
    return m_model->items();
}

int RecentesManager::count() const
{
    return m_model->count();
}

bool RecentesManager::isAvailable(int index) const
{
    return m_model->isAvailable(index);
}

void RecentesManager::enqueue(const RecentOp &op)
{
    processOp(op);
}

void RecentesManager::add(const QString &path)
{
    enqueue({RecentOp::Kind::Add, path});
}

void RecentesManager::clear()
{
    enqueue({RecentOp::Kind::Clear, {}});
}

void RecentesManager::processOp(const RecentOp &op)
{
    QVector<RecentEntry> items = m_model->items();

    if (op.kind == RecentOp::Kind::Add) {
        const QString clean = QDir::cleanPath(op.path);
        if (clean.isEmpty() || clean == QLatin1String("/"))
            return;
        RecentEntry entry{clean,
                          QFileInfo(clean).dir().dirName().isEmpty() ? clean : QFileInfo(clean).dir().dirName(),
                          QDateTime::currentMSecsSinceEpoch()};
        items.append(entry);
    } else {
        items.clear();
    }

    m_model->setItems(items);

    // Persistir no QSettings.
    QJsonArray array;
    for (const RecentEntry &entry : items) {
        QJsonObject object;
        object.insert(QLatin1String("path"), entry.path);
        object.insert(QLatin1String("folder"), entry.folder);
        object.insert(QLatin1String("openedAt"), entry.openedAt);
        array.append(object);
    }

    const QString payload =
        QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));
    QSettings writer(m_settings->fileName(), m_settings->format());
    writer.setValue(QLatin1String("recentes/entries"), payload);
    writer.sync();

    Q_EMIT changed();
    Q_EMIT finished(true);
}
