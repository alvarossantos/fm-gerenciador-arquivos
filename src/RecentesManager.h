#pragma once
#include <QObject>
#include <QString>
#include <QVector>
#include <QSettings>

#include "RecentesModel.h"

struct RecentOp {
    enum class Kind { Add, Clear };
    Kind kind = Kind::Add;
    QString path;
};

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

signals:
    void changed();
    void finished(bool ok);

private:
    RecentesModel *m_model = nullptr;
    QSettings *m_settings = nullptr;
    QSettings *m_ownedSettings = nullptr;

    void enqueue(const RecentOp &op);
    void processOp(const RecentOp &op);
};
