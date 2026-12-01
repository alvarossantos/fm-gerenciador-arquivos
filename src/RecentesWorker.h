#pragma once
#include <QObject>
#include <QSettings>
#include <QVector>
#include <QMutex>
#include <QDateTime>
#include <QFileInfo>

#include "RecentesManager.h"

class RecentesWorker : public QObject {
    Q_OBJECT
public:
    explicit RecentesWorker(QObject *parent = nullptr);

    void setSettings(QSettings *settings);
    void enqueue(const RecentOp &op);
    bool hasPendingWork();

public slots:
    void processNext();

signals:
    void done(bool ok, QVector<RecentEntry> items);
    void idle();
    void lockAttempting();

private:
    QVector<RecentOp> takeAll();
    QSettings *m_settings = nullptr;
    QMutex m_queueMutex;
    QVector<RecentOp> m_ops;
};
