#pragma once
#include <QObject>
#include <QSettings>
#include <QVector>
#include <QThread>

#include "RecentesModel.h"

struct RecentOp {
    enum class Kind { Add, Clear };
    Kind kind = Kind::Add;
    QString path;
};

class QSettings;
class RecentesWorker;

class RecentesManager : public QObject {
    Q_OBJECT
public:
    explicit RecentesManager(QSettings *settings = nullptr, QObject *parent = nullptr);
    ~RecentesManager() override;

    RecentesModel *model() const;
    QVector<RecentEntry> items() const;
    int count() const;
    bool isAvailable(int index) const;

    void add(const QString &path);
    void clear();

    RecentesWorker *worker() const { return m_worker; }

signals:
    void changed();
    void finished(bool ok);
    void requestEnqueue(const RecentOp &op);

private:
    void onWorkerDone(bool ok, QVector<RecentEntry> items);

    RecentesModel *m_model = nullptr;
    QSettings *m_settings = nullptr;
    QSettings *m_ownedSettings = nullptr;
    QSettings *m_workerSettings = nullptr;
    QThread *m_workerThread = nullptr;
    RecentesWorker *m_worker = nullptr;
};
