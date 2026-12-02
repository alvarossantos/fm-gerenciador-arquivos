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
    qint64 openedAt;  // epoch milliseconds, 0 = desconhecido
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

    // Atualizar modelo diretamente (usado pelo manager após processar operações)
    void setItems(const QVector<RecentEntry> &items);

    // Recarrega o estado persistido no modelo visível (chamado pelo manager após gravação confirmada).
    void load();

signals:
    void changed();

private:
    using Items = QVector<RecentEntry>;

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
