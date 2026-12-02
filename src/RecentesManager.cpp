#include "RecentesManager.h"
#include "RecentesWorker.h"

#include <QEventLoop>
#include <QMetaObject>
#include <QTimer>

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

    // Capturar caminho e formato do settings na thread da interface, para
    // não acessar m_settings de outra thread.
    const QString settingsFileName = m_settings->fileName();
    const QSettings::Format settingsFormat = m_settings->format();

    // Criar o QSettings do worker dentro da thread do worker, com o mesmo
    // caminho do settings do manager para gravar no mesmo arquivo. O QSettings
    // é filho do worker: quando o worker é deletado (deleteLater na thread do
    // worker), o settings é destruído na mesma thread.
    QMetaObject::invokeMethod(m_worker, [this, settingsFileName, settingsFormat]() {
        m_workerSettings = new QSettings(settingsFileName, settingsFormat, m_worker);
        static_cast<RecentesWorker *>(m_worker)->setSettings(m_workerSettings);
    }, Qt::QueuedConnection);

    // Ciclo de vida: quando a thread termina, o worker (e seu QSettings filho)
    // são destruídos na própria thread do worker.
    connect(m_workerThread, &QThread::finished, m_worker, &QObject::deleteLater);

    // O worker processa uma operação por vez na thread dedicada.
    connect(this, &RecentesManager::requestEnqueue, m_worker,
            &RecentesWorker::enqueue, Qt::QueuedConnection);

    // Quando o worker termina, atualiza o modelo visível na thread da interface
    // com os itens já gravados no disco. Publicar o modelo ANTES de emitir
    // finished(true), para que quem recebe o sinal leia a lista atualizada.
    connect(m_worker, &RecentesWorker::done, this, [this](bool ok, QVector<RecentEntry> items) {
        if (ok) {
            m_model->setItems(items);
            Q_EMIT changed();
        }
        Q_EMIT finished(ok);
    });
}

RecentesManager::~RecentesManager()
{
    // Drenar a fila antes de encerrar a thread: uma gravação pendente não
    // pode se perder no fechamento da janela. A checagem roda na thread do
    // worker depois de todos os eventos já enfileirados, então reflete o
    // estado real da fila.
    bool pending = false;
    QMetaObject::invokeMethod(m_worker, [this, &pending] {
        pending = m_worker->hasPendingWork();
    }, Qt::BlockingQueuedConnection);
    if (pending) {
        QEventLoop idleLoop;
        connect(m_worker, &RecentesWorker::idle, &idleLoop, &QEventLoop::quit, Qt::QueuedConnection);
        QTimer::singleShot(5000, &idleLoop, &QEventLoop::quit);
        idleLoop.exec();
    }

    m_workerThread->quit();
    m_workerThread->wait();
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
