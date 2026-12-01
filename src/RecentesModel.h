#pragma once
#include <QObject>
#include <QString>
#include <QVector>
#include <QDateTime>

class QLockFile;
class QSettings;

struct RecentEntry {
    QString path;
    QString folder;   // parte do caminho que diferencia quando nomes se repetem
    QDateTime openedAt;
    bool operator==(const RecentEntry &other) const { return path == other.path; }
    bool operator!=(const RecentEntry &other) const { return !(*this == other); }
};

class RecentesModel : public QObject {
    Q_OBJECT
public:
    explicit RecentesModel(QSettings *settings = nullptr, QObject *parent = nullptr);

    QVector<RecentEntry> items() const;
    int count() const;
    bool isAvailable(int index) const;

    // Registra uma abertura: retorna false se o caminho estiver vazio ou a gravação falhar.
    // Reabrir um caminho existente move a entrada para o topo (mais recente primeiro).
    bool add(const QString &path);
    bool remove(int index);
    void clear();

signals:
    void changed();

private:
    using Items = QVector<RecentEntry>;

    void load();
    QString lockFilePath() const;
    bool lockForWrite(QLockFile &lock) const;
    Items persisted() const;
    bool save(const Items &items);
    static int indexOfPath(const Items &items, const QString &path);
    static QString folderOf(const QString &path);

    QVector<RecentEntry> m_items;
    QSettings *m_settings = nullptr;
    QSettings *m_ownedSettings = nullptr;
};
