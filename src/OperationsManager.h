#pragma once

#include <QHash>
#include <QMutex>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QUrl>
#include <QVector>

#include <memory>

#include "FileOperations.h"

class QThread;
class QTimer;
class QWidget;
class OperationsPanel;

class OperationsManager : public QObject
{
    Q_OBJECT
public:
    explicit OperationsManager(QObject *parent = nullptr);
    ~OperationsManager() override;

    quint64 start(const FileOps::Request &request);
    void cancel(quint64 id);
    void answerConflict(quint64 id, ConflictChoice choice, bool applyToRest);
    bool hasActiveBatches() const;
    int clipboardGeneration() const;
    QWidget *panelWidget() const;
    void requestShutdown();
    void setShutdownGraceMsForTests(int ms);

signals:
    void batchFinished(quint64 id, QVector<FileOps::Result> results);
    void shutdownStatus(QString message);
    void shutdownFinished();

private slots:
    void onWorkerFinished(quint64 id, QVector<FileOps::Result> results);

private:
    struct ClipboardSnapshot {
        QHash<QString, QByteArray> formats;
        QVector<QUrl> urls;
        bool valid = false;
    };

    struct Batch {
        quint64 id = 0;
        QPointer<BatchWorker> worker;
        QThread *thread = nullptr;
        std::shared_ptr<BatchState> state;
        FileOps::Request request;
        QSet<QString> claimedSources;
        ClipboardSnapshot clipboard;
        int clipboardGenerationAtStart = 0;
    };

    void onClipboardChanged(int mode);
    static QString sourceKey(const QString &path);
    static ClipboardSnapshot snapshotClipboard();
    static bool sameSnapshot(const ClipboardSnapshot &a, const ClipboardSnapshot &b);
    static QVector<QUrl> urlsMinusSources(const QVector<QUrl> &urls, const QVector<FileOps::Result> &results);
    void mergeClaimedResults(const Batch &batch, QVector<FileOps::Result> &results) const;
    void rewriteClipboard(quint64 id, const Batch &batch, const QVector<FileOps::Result> &results);
    Batch detachBatch(quint64 id);
    void releaseClaims();
    void scheduleCleanup(const Batch &batch);
    void finishPendingBatches();
    static void destroyBatch(const Batch &batch);
    bool markShutdownFinished();

    OperationsPanel *m_panel = nullptr;
    QHash<quint64, Batch> m_batches;
    QHash<quint64, Batch> m_pendingCleanup;
    QSet<QString> m_claimedSources;
    quint64 m_nextId = 1;
    int m_clipboardGeneration = 0;
    int m_shutdownGraceMs = 2000;
    bool m_shuttingDown = false;
    QMutex m_shutdownMutex;
    bool m_shutdownFinishedEmitted = false;
    QTimer *m_shutdownTimer = nullptr;
    QTimer *m_cleanupTimer = nullptr;
};
