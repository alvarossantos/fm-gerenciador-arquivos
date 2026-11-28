#include "OperationsManager.h"

#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QFileInfo>
#include <QMimeData>
#include <QThread>
#include <QTimer>
#include <QUrl>

#include "OperationsPanel.h"

namespace {

const auto kClipboardWriteFormat = QStringLiteral("application/x-fm-clipboard-write");
const auto kGnomeCutFormat = QStringLiteral("x-special/gnome-copied-files");
const auto kKdeCutFormat = QStringLiteral("application/x-kde-cutselection");
const auto kUriListFormat = QStringLiteral("text/uri-list");
const auto kClaimedDetail = QStringLiteral("Origem já em outro lote de movimentação");

} // namespace

OperationsManager::OperationsManager(QObject *parent)
    : QObject(parent)
{
    m_panel = new OperationsPanel;
    connect(m_panel, &OperationsPanel::cancelRequested, this, &OperationsManager::cancel);
    connect(m_panel, &OperationsPanel::conflictAnswered, this, [this](quint64 id, ConflictChoice choice,
                                                                      bool applyToRest) {
        answerConflict(id, choice, applyToRest);
    });

    connect(QApplication::clipboard(), &QClipboard::changed, this,
            [this](QClipboard::Mode mode) { onClipboardChanged(int(mode)); });

    m_shutdownTimer = new QTimer(this);
    m_shutdownTimer->setSingleShot(true);
    connect(m_shutdownTimer, &QTimer::timeout, this,
            [this] { emit shutdownStatus(QStringLiteral("encerrando operações...")); });

    m_cleanupTimer = new QTimer(this);
    m_cleanupTimer->setInterval(10);
    connect(m_cleanupTimer, &QTimer::timeout, this, &OperationsManager::finishPendingBatches);
}

OperationsManager::~OperationsManager()
{
    const QList<quint64> ids = m_batches.keys();
    for (quint64 id : ids) {
        auto it = m_batches.find(id);
        if (it != m_batches.end())
            FileOps::requestCancel(it->state);
    }

    // Sem loop de eventos na destruição: espera verificada e indefinida pelo fim real
    // de cada thread antes de liberar worker, thread e estado do lote.
    m_cleanupTimer->stop();
    for (auto it = m_batches.cbegin(); it != m_batches.cend(); ++it)
        destroyBatch(it.value());
    m_batches.clear();
    for (auto it = m_pendingCleanup.cbegin(); it != m_pendingCleanup.cend(); ++it)
        destroyBatch(it.value());
    m_pendingCleanup.clear();

    delete m_panel;
    m_panel = nullptr;
}

quint64 OperationsManager::start(const FileOps::Request &request)
{
    if (m_shuttingDown) {
        emit shutdownStatus(QStringLiteral("encerrando operações; novos lotes não são aceitos"));
        return 0; // nenhum lote novo durante o encerramento
    }

    const quint64 id = m_nextId++;
    Batch batch;
    batch.id = id;
    batch.request = request;
    batch.state = std::make_shared<BatchState>();
    batch.clipboardGenerationAtStart = m_clipboardGeneration;

    if (request.kind == FileOps::Kind::Move) {
        QSet<QString> newSources;
        for (const QString &source : request.sources)
            newSources.insert(sourceKey(source));
        for (const QString &key : newSources) {
            if (m_claimedSources.contains(key))
                batch.claimedSources.insert(key);
        }
        m_claimedSources.unite(newSources);
        batch.clipboard = snapshotClipboard();
    }

    FileOps::Request workerRequest = request;
    workerRequest.sources.clear();
    for (const QString &source : request.sources) {
        if (!batch.claimedSources.contains(sourceKey(source)))
            workerRequest.sources << source;
    }

    auto *thread = new QThread(this);
    auto *worker = new BatchWorker(id, workerRequest, batch.state);
    worker->moveToThread(thread);
    batch.worker = worker;
    batch.thread = thread;

    m_panel->addBatch(id, request);
    m_batches.insert(id, batch);

    connect(worker, &BatchWorker::progress, m_panel,
            [panel = m_panel](quint64 batchId, int percent, qint64 done, qint64 total) {
                panel->setProgress(batchId, percent, done, total);
            },
            Qt::QueuedConnection);
    connect(worker, &BatchWorker::conflict, m_panel,
            [panel = m_panel](quint64 batchId, const QString &source, const QString &destination) {
                panel->askConflict(batchId, source, destination);
            },
            Qt::QueuedConnection);
    connect(worker, &BatchWorker::itemDone, m_panel,
            [panel = m_panel](quint64 batchId, const FileOps::Result &result) {
                panel->addResult(batchId, result);
            },
            Qt::QueuedConnection);
    connect(worker, &BatchWorker::finished, m_panel,
            [panel = m_panel](quint64 batchId) { panel->finishBatch(batchId); }, Qt::QueuedConnection);
    connect(worker, &BatchWorker::finished, this, &OperationsManager::onWorkerFinished,
            Qt::QueuedConnection);
    connect(thread, &QThread::started, worker, &BatchWorker::run);

    thread->start();
    return id;
}

void OperationsManager::cancel(quint64 id)
{
    auto it = m_batches.find(id);
    if (it == m_batches.end())
        return;
    FileOps::requestCancel(it->state);
}

void OperationsManager::answerConflict(quint64 id, ConflictChoice choice, bool applyToRest)
{
    auto it = m_batches.find(id);
    if (it == m_batches.end())
        return;
    FileOps::answerConflict(it->state, choice, applyToRest);
}

bool OperationsManager::hasActiveBatches() const
{
    return !m_batches.isEmpty();
}

int OperationsManager::clipboardGeneration() const
{
    return m_clipboardGeneration;
}

QWidget *OperationsManager::panelWidget() const
{
    return m_panel;
}

void OperationsManager::requestShutdown()
{
    if (m_shuttingDown)
        return;
    m_shuttingDown = true;
    for (auto it = m_batches.cbegin(); it != m_batches.cend(); ++it)
        FileOps::requestCancel(it->state);
    if (m_batches.isEmpty()) {
        if (markShutdownFinished())
            emit shutdownFinished();
        return;
    }
    m_shutdownTimer->start(m_shutdownGraceMs);
}

void OperationsManager::setShutdownGraceMsForTests(int ms)
{
    m_shutdownGraceMs = qMax(0, ms);
}

void OperationsManager::onWorkerFinished(quint64 id, QVector<FileOps::Result> results)
{
    auto it = m_batches.find(id);
    if (it == m_batches.end())
        return;
    // Destaca o lote e libera as origens ANTES de avisar: um slot de batchFinished
    // pode iniciar outro lote com a mesma origem sem receber um Skipped espúrio.
    const Batch batch = detachBatch(id);
    if (batch.worker)
        batch.worker->disconnect();
    mergeClaimedResults(batch, results);
    for (const FileOps::Result &result : results) {
        if (result.status == FileOps::Status::Skipped && result.detail == kClaimedDetail)
            m_panel->addResult(id, result);
    }
    emit batchFinished(id, results);
    rewriteClipboard(id, batch, results);
    scheduleCleanup(batch);

    if (m_shuttingDown && m_batches.isEmpty()) {
        m_shutdownTimer->stop();
        if (markShutdownFinished())
            emit shutdownFinished();
    }
}

bool OperationsManager::markShutdownFinished()
{
    QMutexLocker locker(&m_shutdownMutex);
    if (m_shutdownFinishedEmitted)
        return false;
    m_shutdownFinishedEmitted = true;
    return true;
}

void OperationsManager::onClipboardChanged(int mode)
{
    if (mode != int(QClipboard::Clipboard))
        return;
    const QMimeData *mime = QApplication::clipboard()->mimeData();
    if (mime && mime->hasFormat(kClipboardWriteFormat)) {
        bool ok = false;
        const QByteArray token = mime->data(kClipboardWriteFormat);
        QString::fromLatin1(token).toULongLong(&ok); // escrita própria: não conta como mudança do usuário
        if (ok)
            return;
    }
    ++m_clipboardGeneration;
}

QString OperationsManager::sourceKey(const QString &path)
{
    const QString canonical = QFileInfo(path).canonicalFilePath();
    return QDir::cleanPath(canonical.isEmpty() ? QFileInfo(path).absoluteFilePath() : canonical);
}

OperationsManager::ClipboardSnapshot OperationsManager::snapshotClipboard()
{
    ClipboardSnapshot snapshot;
    const QMimeData *mime = QApplication::clipboard()->mimeData();
    if (!mime)
        return snapshot;
    snapshot.valid = true;
    const QStringList formats = mime->formats();
    for (const QString &format : formats)
        snapshot.formats.insert(format, mime->data(format));
    const QList<QUrl> urls = mime->urls();
    for (const QUrl &url : urls)
        snapshot.urls << url;
    return snapshot;
}

bool OperationsManager::sameSnapshot(const ClipboardSnapshot &a, const ClipboardSnapshot &b)
{
    return a.valid == b.valid && a.formats == b.formats && a.urls == b.urls;
}

QVector<QUrl> OperationsManager::urlsMinusSources(const QVector<QUrl> &urls,
                                                  const QVector<FileOps::Result> &results)
{
    QSet<QString> moved;
    for (const FileOps::Result &result : results) {
        if (result.status == FileOps::Status::Done)
            moved.insert(sourceKey(result.source));
    }
    QVector<QUrl> remaining;
    for (const QUrl &url : urls) {
        if (url.isLocalFile() && moved.contains(sourceKey(url.toLocalFile())))
            continue;
        remaining << url;
    }
    return remaining;
}

void OperationsManager::mergeClaimedResults(const Batch &batch, QVector<FileOps::Result> &results) const
{
    QVector<FileOps::Result> merged;
    int nextWorkerResult = 0;
    for (const QString &source : batch.request.sources) {
        if (batch.claimedSources.contains(sourceKey(source))) {
            FileOps::Result skipped;
            skipped.source = source;
            skipped.destination = QDir(batch.request.destinationDir).filePath(QFileInfo(source).fileName());
            skipped.status = FileOps::Status::Skipped;
            skipped.detail = kClaimedDetail;
            merged << skipped;
        } else if (nextWorkerResult < results.size()) {
            merged << results.at(nextWorkerResult++);
        }
    }
    while (nextWorkerResult < results.size())
        merged << results.at(nextWorkerResult++);
    results = merged;
}

void OperationsManager::rewriteClipboard(quint64 id, const Batch &batch,
                                         const QVector<FileOps::Result> &results)
{
    if (batch.request.kind != FileOps::Kind::Move || !batch.clipboard.valid)
        return;
    if (m_clipboardGeneration != batch.clipboardGenerationAtStart)
        return;
    if (!sameSnapshot(snapshotClipboard(), batch.clipboard))
        return;

    const QVector<QUrl> remaining = urlsMinusSources(batch.clipboard.urls, results);
    if (remaining.size() == batch.clipboard.urls.size())
        return;

    const bool cut = batch.clipboard.formats.value(kKdeCutFormat).startsWith('1')
                     || batch.clipboard.formats.value(kGnomeCutFormat).startsWith("cut");
    auto *mime = new QMimeData;
    for (auto it = batch.clipboard.formats.constBegin(); it != batch.clipboard.formats.constEnd(); ++it) {
        const QString &format = it.key();
        if (format == kClipboardWriteFormat || format == kUriListFormat
            || format == kKdeCutFormat || format == kGnomeCutFormat)
            continue;
        mime->setData(format, it.value());
    }
    mime->setUrls(remaining);
    mime->setData(kKdeCutFormat, cut ? QByteArray("1") : QByteArray("0"));
    QByteArray gnome = cut ? QByteArray("cut") : QByteArray("copy");
    for (const QUrl &url : remaining) {
        gnome += '\n';
        gnome += url.toEncoded();
    }
    mime->setData(kGnomeCutFormat, gnome);
    mime->setData(kClipboardWriteFormat, QByteArray::number(id));
    QApplication::clipboard()->setMimeData(mime);
}

OperationsManager::Batch OperationsManager::detachBatch(quint64 id)
{
    auto it = m_batches.find(id);
    if (it == m_batches.end())
        return {};
    const Batch batch = it.value();
    m_batches.erase(it);
    releaseClaims();
    return batch;
}

void OperationsManager::releaseClaims()
{
    QSet<QString> stillClaimed;
    for (auto active = m_batches.cbegin(); active != m_batches.cend(); ++active) {
        if (active->request.kind != FileOps::Kind::Move)
            continue;
        for (const QString &source : active->request.sources) {
            if (!active->claimedSources.contains(sourceKey(source)))
                stillClaimed.insert(sourceKey(source));
        }
    }
    m_claimedSources = stillClaimed;
}

void OperationsManager::scheduleCleanup(const Batch &batch)
{
    if (!batch.thread || batch.thread->wait(0)) {
        destroyBatch(batch); // thread já terminou: não há por que adiar
        return;
    }
    m_pendingCleanup.insert(batch.id, batch);
    batch.thread->quit();
    if (!m_cleanupTimer->isActive())
        m_cleanupTimer->start();
}

void OperationsManager::finishPendingBatches()
{
    for (auto it = m_pendingCleanup.begin(); it != m_pendingCleanup.end();) {
        const Batch batch = it.value();
        if (!batch.thread || !batch.thread->wait(0)) {
            ++it;
            continue;
        }
        it = m_pendingCleanup.erase(it);
        destroyBatch(batch); // wait(0) confirmou o término real da thread
    }
    if (m_pendingCleanup.isEmpty())
        m_cleanupTimer->stop();
}

void OperationsManager::destroyBatch(const Batch &batch)
{
    if (batch.worker)
        batch.worker->disconnect();
    if (batch.thread) {
        batch.thread->quit();
        batch.thread->wait(); // espera indefinida: worker/estado nunca são destruídos antes do fim
    }
    delete batch.worker;
    if (batch.thread) {
        batch.thread->setParent(nullptr);
        delete batch.thread;
    }
}
