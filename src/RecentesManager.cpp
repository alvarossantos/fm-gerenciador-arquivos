#include "RecentesManager.h"
#include "RecentesWorker.h"

RecentesManager::RecentesManager(QSettings *settings, QObject *parent)
    : QObject(parent), m_settings(settings)
{
    if (!m_settings)
        m_ownedSettings = new QSettings(QStringLiteral("fm"), QStringLiteral("fm"), this);
    if (!m_settings)
        m_settings = m_ownedSettings;

    m_model = new RecentesModel(m_settings, this);

    m_worker = new RecentesWorker(m_settings, this);

    // Quando o worker termina, atualiza o modelo visível na thread da interface.
    connect(m_worker, &RecentesWorker::done, this, [this](bool ok) {
        Q_EMIT finished(ok);
        if (ok) {
            m_model->load();
            Q_EMIT changed();
        }
    });
}

RecentesManager::~RecentesManager()
{
    delete m_worker;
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

void RecentesManager::add(const QString &path)
{
    m_worker->enqueue(RecentOp{RecentOp::Kind::Add, path});
}

void RecentesManager::clear()
{
    m_worker->enqueue(RecentOp{RecentOp::Kind::Clear, {}});
}
