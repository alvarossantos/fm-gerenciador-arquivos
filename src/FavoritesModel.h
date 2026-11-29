#pragma once
#include <QObject>
#include <QString>
#include <QVector>

class QLockFile;
class QSettings;

class FavoritesModel : public QObject {
    Q_OBJECT
public:
    struct Favorite {
        QString path;
        QString label;
        bool operator==(const Favorite &other) const { return path == other.path && label == other.label; }
        bool operator!=(const Favorite &other) const { return !(*this == other); }
    };

    explicit FavoritesModel(QSettings *settings = nullptr, QObject *parent = nullptr);

    QVector<Favorite> items() const;
    int count() const;
    bool isAvailable(int index) const;

    bool add(const QString &path, const QString &label = {});
    bool remove(int index);
    bool move(int from, int to);
    bool reorder(const QVector<int> &order);
    bool setPath(int index, const QString &path);

signals:
    void changed();

private:
    using Items = QVector<Favorite>;

    void load();
    QString lockFilePath() const;
    bool lockForWrite(QLockFile &lock) const;
    Items persisted() const;
    void save(const Items &items);
    static int indexOfPath(const Items &items, const QString &path);

    QVector<Favorite> m_items;
    QSettings *m_settings = nullptr;
    QSettings *m_ownedSettings = nullptr;
};
