#pragma once

#include <QAbstractTableModel>
#include <QDateTime>
#include <QVector>

#include "TrashService.h"

class TrashModel : public QAbstractTableModel {
    Q_OBJECT
public:
    explicit TrashModel(QObject *parent = nullptr);

    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation,
                        int role = Qt::DisplayRole) const override;
    bool setData(const QModelIndex &index, const QVariant &value, int role = Qt::EditRole) override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;
    void sort(int column, Qt::SortOrder order = Qt::AscendingOrder) override;

    enum TrashRoles {
        IdRole = Qt::UserRole + 1,
        NameRole,
        OriginRole,
        DateRole,
        RestorableRole,
        ProblemRole,
        LegendPrimaryRole,
        LegendSecondaryRole,
    };

    QVector<TrashItem> items() const { return m_items; }
    TrashItem itemAt(int row) const;

    void setService(TrashService *service);
    bool hasService() const { return m_service != nullptr; }
    void refresh();
    void applyItems(QVector<TrashItem> items);
    bool hasError() const { return m_error; }
    QString errorMessage() const { return m_errorMessage; }

signals:
    void refreshed(int count);
    void errorOccurred(const QString &message);

private:
    TrashService *m_service = nullptr;
    QVector<TrashItem> m_items;
    int m_generation = 0;
    bool m_error = false;
    QString m_errorMessage;
};
