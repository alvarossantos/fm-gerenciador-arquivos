#include "RecentesManager.h"
#include "RecentesWorker.h"

#include <QMetaObject>

RecentesManager::RecentesManager(QSettings *settings, QObject *parent)
    : QObject(parent), m_settings(settings)
{
    if (!m_settings)
        m_ownedSettings = new QSettings(QStringLiteral("fm"), QStringLiteral("fm"), this);
    if (!m_settings)
        m_settings = m_ownedSettings;

    m_model = new RecentesModel(m_settings, this);

    qRegisterMetaType<RecentOp>("RecentOp");
    qRegisterMetaType<QVector<RecentEntry>>("QVector<RecentEntry>");

    m_workerThread = new QThread(this);
    m_worker = new RecentesWorker();
    m_worker->moveToThread(m_workerThread);
    m_workerThread->start();

    // Criar o QSettings do worker dentro da thread do worker, com o mesmo
    // caminho do settings do manager para gravar no mesmo arquivo.
    QMetaObject::invokeMethod(m_worker, [this]() {
        m_workerSettings = new QSettings(m_settings->fileName(), m_settings->format());
        static_cast<RecentesWorker *>(m_worker)->setSettings(m_workerSettings);
    }, Qt::QueuedConnection);

    // O worker processa uma operação por vez na thread dedicada.
    connect(this, &RecentesManager::requestEnqueue, m_worker,
            &RecentesWorker::enqueue, Qt::QueuedConnection);

    // Quando o worker termina, atualiza o modelo visível na thread da interface
    // com os itens já gravados no disco.
    connect(m_worker, &RecentesWorker::done, this, [this](bool ok, QVector<RecentEntry> items) {
        Q_EMIT finished(ok);
        if (ok) {
            m_model->setItems(items);
            Q_EMIT changed();
        }
    });
}

RecentesManager::~RecentesManager()
{
    m_workerThread->quit();
    m_workerThread->wait();
    delete m_worker;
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

void RecentesManager::add(const QString &path)
{
    Q_EMIT requestEnqueue(RecentOp{RecentOp::Kind::Add, path});
}

void RecentesManager::clear()
{
    Q_EMIT requestEnqueue(RecentOp{RecentOp::Kind::Clear, {}});
}
