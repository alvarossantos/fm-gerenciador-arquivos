#include "OperationsPanel.h"

#include <QAbstractButton>
#include <QCheckBox>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QStringList>
#include <QVBoxLayout>

namespace {

QString statusText(FileOps::Status status)
{
    switch (status) {
    case FileOps::Status::Done:
        return QStringLiteral("concluído");
    case FileOps::Status::Failed:
        return QStringLiteral("falhou");
    case FileOps::Status::Canceled:
        return QStringLiteral("cancelado");
    case FileOps::Status::Skipped:
        return QStringLiteral("pulado");
    case FileOps::Status::NoOp:
        return QStringLiteral("sem efeito");
    case FileOps::Status::PublishedSourceChanged:
        return QStringLiteral("publicado com a origem alterada");
    case FileOps::Status::SourceRemovalIncomplete:
        return QStringLiteral("publicado com remoção incompleta");
    }
    return QStringLiteral("falhou");
}

QString resultLine(const FileOps::Result &result)
{
    QString line = QStringLiteral("%1: %2 → %3")
                       .arg(statusText(result.status), QFileInfo(result.source).fileName(),
                            QFileInfo(result.destination).fileName());
    if (result.bytes > 0)
        line += QStringLiteral(" (%1 bytes)").arg(result.bytes);
    if (!result.detail.isEmpty())
        line += QStringLiteral(" — %1").arg(result.detail);
    return line;
}

} // namespace

OperationsPanel::OperationsPanel(QWidget *parent)
    : QDockWidget(tr("Operações"), parent)
{
    setObjectName(QStringLiteral("operationsPanel"));
    setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable);

    m_contents = new QWidget(this);
    m_layout = new QVBoxLayout(m_contents);
    m_layout->setContentsMargins(8, 8, 8, 8);
    m_layout->addStretch(1);
    setWidget(m_contents);
}

void OperationsPanel::addBatch(quint64 id, const FileOps::Request &request)
{
    if (m_rows.contains(id))
        return;

    Row row;
    row.totalItems = request.sources.size();
    row.totalBytes = -1; // desconhecido até o worker informar o total
    const QString operation = request.kind == FileOps::Kind::Move ? tr("Mover") : tr("Copiar");
    row.caption = QStringLiteral("#%1 %2 → %3").arg(id).arg(operation, request.destinationDir);
    row.widget = new QWidget(m_contents);
    auto *rowLayout = new QVBoxLayout(row.widget);
    rowLayout->setContentsMargins(6, 6, 6, 6);

    row.title = new QLabel(row.widget);
    row.title->setTextInteractionFlags(Qt::TextSelectableByMouse);
    rowLayout->addWidget(row.title);

    row.progress = new QProgressBar(row.widget);
    row.progress->setRange(0, 100);
    row.progress->setValue(0);
    rowLayout->addWidget(row.progress);

    row.status = new QLabel(row.widget);
    row.status->setWordWrap(true);
    rowLayout->addWidget(row.status);
    updateRowText(row);

    row.conflictWidget = new QWidget(row.widget);
    auto *conflictLayout = new QHBoxLayout(row.conflictWidget);
    conflictLayout->setContentsMargins(0, 0, 0, 0);
    row.conflictLabel = new QLabel(row.conflictWidget);
    row.conflictLabel->setWordWrap(true);
    conflictLayout->addWidget(row.conflictLabel, 1);
    row.skip = new QPushButton(tr("Pular este item"), row.conflictWidget);
    row.skip->setObjectName(QStringLiteral("conflictSkip-%1").arg(id));
    row.keepBoth = new QPushButton(tr("Manter ambos"), row.conflictWidget);
    row.keepBoth->setObjectName(QStringLiteral("conflictKeepBoth-%1").arg(id));
    auto *apply = new QCheckBox(tr("Aplicar aos próximos conflitos deste lote"), row.conflictWidget);
    apply->setObjectName(QStringLiteral("conflictApplyToRest-%1").arg(id));
    row.applyToRest = apply;
    conflictLayout->addWidget(row.skip);
    conflictLayout->addWidget(row.keepBoth);
    conflictLayout->addWidget(apply);
    row.conflictWidget->setVisible(false);
    rowLayout->addWidget(row.conflictWidget);

    auto *buttons = new QHBoxLayout;
    buttons->addStretch(1);
    row.cancel = new QPushButton(tr("Cancelar lote"), row.widget);
    row.cancel->setObjectName(QStringLiteral("cancelBatch-%1").arg(id));
    buttons->addWidget(row.cancel);
    rowLayout->addLayout(buttons);

    connect(row.skip, &QAbstractButton::clicked, this, [this, id, apply] {
        answerConflict(id, ConflictChoice::Skip, apply->isChecked());
    });
    connect(row.keepBoth, &QAbstractButton::clicked, this, [this, id, apply] {
        answerConflict(id, ConflictChoice::KeepBoth, apply->isChecked());
    });
    connect(row.cancel, &QAbstractButton::clicked, this, [this, id] {
        auto it = m_rows.find(id);
        if (it == m_rows.end() || it->canceled)
            return;
        it->canceled = true;
        it->cancel->setEnabled(false);
        emit cancelRequested(id);
    });

    m_layout->insertWidget(m_layout->count() - 1, row.widget);
    m_rows.insert(id, row);
}

void OperationsPanel::updateRowText(Row &row)
{
    row.title->setText(QStringLiteral("%1 (%2/%3 item(ns))")
                           .arg(row.caption)
                           .arg(row.completed)
                           .arg(row.totalItems));

    QStringList lines;
    lines << tr("%1/%2 item(ns) concluído(s)").arg(row.completed).arg(row.totalItems);
    if (row.totalBytes >= 0) {
        if (row.totalBytes > 0)
            lines << tr("%1% — %2 de %3 bytes").arg(row.percent).arg(row.doneBytes).arg(row.totalBytes);
        else
            lines << tr("%1% — %2 bytes").arg(row.percent).arg(row.doneBytes);
    }
    // Com total desconhecido não há percentual nem bytes: só a contagem de itens.
    lines << row.results;
    row.status->setText(lines.join(QLatin1Char('\n')));
}

void OperationsPanel::setProgress(quint64 id, int percent, qint64 done, qint64 total)
{
    auto it = m_rows.find(id);
    if (it == m_rows.end())
        return;
    it->percent = percent;
    it->doneBytes = done;
    it->totalBytes = total;
    if (total >= 0) {
        it->progress->setRange(0, 100);
        it->progress->setValue(qBound(0, percent, 100));
    } else {
        it->progress->setRange(0, 0);
        it->progress->setValue(0);
    }
    updateRowText(*it);
}

void OperationsPanel::askConflict(quint64 id, const QString &source, const QString &destination)
{
    auto it = m_rows.find(id);
    if (it == m_rows.end() || it->canceled)
        return;
    // Cada pergunta nova do mesmo lote recebe exatamente uma resposta.
    it->answered = false;
    it->skip->setEnabled(true);
    it->keepBoth->setEnabled(true);
    it->applyToRest->setEnabled(true);
    it->conflictLabel->setText(
        tr("Conflito: %1 → %2").arg(QFileInfo(source).fileName(), QFileInfo(destination).fileName()));
    it->conflictWidget->setVisible(true);
}

void OperationsPanel::addResult(quint64 id, const FileOps::Result &result)
{
    auto it = m_rows.find(id);
    if (it == m_rows.end())
        return;
    ++it->completed;
    it->results << resultLine(result);
    updateRowText(*it);
}

void OperationsPanel::finishBatch(quint64 id)
{
    auto it = m_rows.find(id);
    if (it == m_rows.end())
        return;
    disableConflictButtons(id);
    it->conflictWidget->setVisible(false);
    it->cancel->setEnabled(false);
    if (it->totalBytes >= 0) {
        it->percent = 100;
        it->progress->setRange(0, 100);
        it->progress->setValue(100);
    } else {
        // Total desconhecido: não fingir 100% de bytes.
        it->progress->setRange(0, 0);
        it->progress->setValue(0);
    }
    if (it->results.isEmpty() || it->results.last() != tr("Concluído"))
        it->results << tr("Concluído");
    updateRowText(*it);
}

void OperationsPanel::answerConflict(quint64 id, ConflictChoice choice, bool applyToRest)
{
    auto it = m_rows.find(id);
    if (it == m_rows.end() || it->answered || it->canceled)
        return;
    it->answered = true; // uma resposta por pergunta: ignora cliques repetidos
    disableConflictButtons(id);
    emit conflictAnswered(id, choice, applyToRest);
}

void OperationsPanel::disableConflictButtons(quint64 id)
{
    auto it = m_rows.find(id);
    if (it == m_rows.end())
        return;
    it->skip->setEnabled(false);
    it->keepBoth->setEnabled(false);
    it->applyToRest->setEnabled(false);
}
