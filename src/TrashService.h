#pragma once

#include <QDateTime>
#include <QString>
#include <QVector>

struct TrashItem {
    QString id;
    QString trashedPath;
    QString name;
    QString originDir;
    QString originPath;
    QDateTime deletedAt;
    bool restorable;
    QString problem;
};

enum class RestoreStatus {
    Ok,
    MetadataCleanupFailed,
    Occupied,
    MissingMetadata,
    Failed,
};

class TrashService {
public:
    explicit TrashService(const QString &root = QString());
    static QString defaultTrashRoot();
    QVector<TrashItem> list(QString *error = nullptr) const;
    RestoreStatus restore(const TrashItem &item, QString *detail = nullptr) const;

private:
    QString m_root;
};
