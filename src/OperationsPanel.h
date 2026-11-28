#pragma once

#include <QDockWidget>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

#include "FileOperations.h"

class QAbstractButton;
class QLabel;
class QProgressBar;
class QVBoxLayout;

class OperationsPanel : public QDockWidget
{
    Q_OBJECT
public:
    explicit OperationsPanel(QWidget *parent = nullptr);

public slots:
    void addBatch(quint64 id, const FileOps::Request &request);
    void setProgress(quint64 id, int percent, qint64 done, qint64 total);
    void askConflict(quint64 id, const QString &source, const QString &destination);
    void addResult(quint64 id, const FileOps::Result &result);
    void finishBatch(quint64 id);

signals:
    void cancelRequested(quint64 id);
    void conflictAnswered(quint64 id, ConflictChoice choice, bool applyToRest);

private:
    struct Row {
        QWidget *widget = nullptr;
        QLabel *title = nullptr;
        QLabel *status = nullptr;
        QProgressBar *progress = nullptr;
        QWidget *conflictWidget = nullptr;
        QLabel *conflictLabel = nullptr;
        QAbstractButton *skip = nullptr;
        QAbstractButton *keepBoth = nullptr;
        QAbstractButton *applyToRest = nullptr;
        QAbstractButton *cancel = nullptr;
        QStringList results;
        QString caption;
        int totalItems = 0;
        int completed = 0;
        qint64 doneBytes = 0;
        qint64 totalBytes = -1;
        int percent = 100;
        bool answered = false;
        bool canceled = false;
    };

    void answerConflict(quint64 id, ConflictChoice choice, bool applyToRest);
    void disableConflictButtons(quint64 id);
    void updateRowText(Row &row);

    QWidget *m_contents = nullptr;
    QVBoxLayout *m_layout = nullptr;
    QHash<quint64, Row> m_rows;
};
