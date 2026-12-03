#include "TrashModel.h"
#include <QThreadPool>
#include <QTimer>

TrashModel::TrashModel(QObject *parent)
    : QAbstractTableModel(parent)
{
}

int TrashModel::columnCount(const QModelIndex &) const
{
    return 3;
}

int TrashModel::rowCount(const QModelIndex &) const
{
    return m_items.size();
}

QVariant TrashModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_items.size())
        return QVariant();

    const TrashItem &item = m_items.at(index.row());

    if (role == Qt::DisplayRole) {
        if (index.column() == 0)
            return item.name;
        if (index.column() == 1)
            return item.originPath;
        if (index.column() == 2)
            return item.deletedAt.toString(QStringLiteral("yyyy-MM-dd hh:mm"));
        return QVariant();
    }

    if (role == IdRole)
        return item.id;
    if (role == NameRole)
        return item.name;
    if (role == OriginRole)
        return item.originPath;
    if (role == DateRole)
        return item.deletedAt;
    if (role == RestorableRole)
        return item.restorable;
    if (role == ProblemRole)
        return item.problem;

    // Legendas para a grade (seguindo o preset)
    if (role == LegendPrimaryRole)
        return item.restorable ? item.originPath : item.problem;
    if (role == LegendSecondaryRole)
        return item.deletedAt.toString(QStringLiteral("yyyy-MM-dd hh:mm"));

    return QVariant();
}

QVariant TrashModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole)
        return QVariant();

    switch (section) {
    case 0:
        return QStringLiteral("Nome");
    case 1:
        return QStringLiteral("Origem");
    case 2:
        return QStringLiteral("Data de exclusão");
    default:
        return QVariant();
    }
}

bool TrashModel::setData(const QModelIndex &, const QVariant &, int)
{
    return false;
}

Qt::ItemFlags TrashModel::flags(const QModelIndex &index) const
{
    if (!index.isValid())
        return Qt::NoItemFlags;
    return Qt::ItemIsEnabled | Qt::ItemIsSelectable;
}

void TrashModel::sort(int column, Qt::SortOrder order)
{
    if (column < 0 || column > 2)
        return;

    const bool ascending = order == Qt::AscendingOrder;
    std::sort(m_items.begin(), m_items.end(),
              [column, ascending](const TrashItem &a, const TrashItem &b) {
                  if (column == 2) {
                      // Data: ordem inversa padrão (mais recente primeiro)
                      return ascending ? a.deletedAt < b.deletedAt
                                       : a.deletedAt > b.deletedAt;
                  }
                  if (column == 0)
                      return ascending ? a.name < b.name : a.name > b.name;
                  return ascending ? a.originPath < b.originPath
                                   : a.originPath > b.originPath;
              });
    emit layoutChanged();
}

TrashItem TrashModel::itemAt(int row) const
{
    if (row < 0 || row >= m_items.size())
        return TrashItem();
    return m_items.at(row);
}

void TrashModel::setService(TrashService *service)
{
    m_service = service;
}

void TrashModel::refresh()
{
    if (!m_service)
        return;

    const int generation = ++m_generation;
    m_error = false;
    m_errorMessage.clear();

    auto *producer = new TrashModelRefreshProducer;

    connect(producer, &TrashModelRefreshProducer::itemsReady,
            this, [this](QVector<TrashItem> items, int gen) {
                if (gen != m_generation)
                    return; // resultado obsoleto, descartar
                applyItems(std::move(items));
                emit refreshed(m_items.size());
            }, Qt::QueuedConnection);

    connect(producer, &TrashModelRefreshProducer::errorOccurred,
            this, [this](QString error, int gen) {
                if (gen != m_generation)
                    return; // resultado obsoleto, descartar
                m_error = true;
                m_errorMessage = error;
                emit errorOccurred(error);
            }, Qt::QueuedConnection);

    QThreadPool::globalInstance()->start([producer, service = *m_service, generation] {
        QString error;
        QVector<TrashItem> items = service.list(&error);
        if (error.isEmpty())
            emit producer->itemsReady(std::move(items), generation);
        else
            emit producer->errorOccurred(error, generation);
        producer->deleteLater();
    });
}

void TrashModel::applyItems(QVector<TrashItem> items)
{
    beginResetModel();
    m_items = std::move(items);
    // Ordena por data decrescente (mais recente primeiro)
    std::sort(m_items.begin(), m_items.end(),
              [](const TrashItem &a, const TrashItem &b) {
                  return a.deletedAt > b.deletedAt;
              });
    endResetModel();
}
