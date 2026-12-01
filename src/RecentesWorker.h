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
    explicit RecentesWorker(QSettings *settings, QObject *parent = nullptr);

    void enqueue(const RecentOp &op);

public slots:
    void processNext();

signals:
    void done(bool ok);
    void idle();

private:
    QVector<RecentOp> takeAll();
    QSettings *m_settings;
    QMutex m_queueMutex;
    QVector<RecentOp> m_ops;
};
