#include "OperationsPanel.h"

#include <QAbstractButton>
#include <QCheckBox>
#include <QFileInfo>
#include <QDateTime>
#include <QDir>
#include <QLocale>
#include <QProcess>
#include <QScrollArea>
#include <QToolButton>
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
    setFeatures(QDockWidget::DockWidgetClosable);
    setStyleSheet(QStringLiteral(
        "QWidget#operationsTitle { background: palette(button); border-radius: 10px; }"
        "QLabel#activeOperations, QLabel#operationStatus { color: palette(placeholder-text); }"
        "QWidget#operationsContents, QScrollArea#operationsScroll { background: palette(button); border: none; }"
        "QWidget#operationCard, QLabel#conflictMetadata { background: palette(alternate-base); border-radius: 10px; }"
        "QLabel#conflictMetadata { padding: 8px; background: palette(base); }"
        "QPushButton[primaryAction=\"true\"] { border-radius: 10px; padding: 5px 10px;"
        " background: palette(highlight); color: palette(highlighted-text); }"
        "QPushButton[primaryAction=\"true\"]:disabled { background: palette(button); color: palette(placeholder-text); }"
        "QProgressBar { min-height: 6px; max-height: 6px; border: none;"
        " border-radius: 3px; background: palette(mid); }"
        "QProgressBar::chunk { background: palette(highlight); border-radius: 3px; }"));

    auto *title = new QWidget(this);
    title->setObjectName(QStringLiteral("operationsTitle"));
    auto *titleLayout = new QHBoxLayout(title);
    titleLayout->setContentsMargins(10, 3, 5, 3);
    auto *heading = new QLabel(tr("Operações"), title);
    QFont titleFont = heading->font();
    titleFont.setBold(true);
    heading->setFont(titleFont);
    titleLayout->addWidget(heading);
    titleLayout->addStretch();
    m_activeCount = new QLabel(title);
    m_activeCount->setObjectName(QStringLiteral("activeOperations"));
    titleLayout->addWidget(m_activeCount);
    auto *close = new QToolButton(title);
    close->setText(QStringLiteral("×"));
    close->setAccessibleName(tr("Fechar painel de operações"));
    connect(close, &QToolButton::clicked, this, &QWidget::hide);
    titleLayout->addWidget(close);
    setTitleBarWidget(title);

    auto *scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("operationsScroll"));
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_contents = new QWidget(scroll);
    m_contents->setObjectName(QStringLiteral("operationsContents"));
    m_layout = new QVBoxLayout(m_contents);
    m_layout->setContentsMargins(8, 8, 8, 8);
    m_layout->addStretch(1);
    scroll->setWidget(m_contents);
    setWidget(scroll);
    updateTitle();
}

int OperationsPanel::preferredHeight(int width) const
{
    const int contentsWidth = qMax(1, width - 16); // moldura e barra de rolagem
    const int contents = m_layout->hasHeightForWidth() ? m_layout->heightForWidth(contentsWidth)
                                                        : m_layout->sizeHint().height();
    return titleBarWidget()->sizeHint().height() + qMax(contents, 48) + 4;
}

OperationsPanel::Row OperationsPanel::createRow(const QString &caption)
{
    Row row;
    row.caption = caption;
    row.widget = new QWidget(m_contents);
    row.widget->setObjectName(QStringLiteral("operationCard"));
    row.widget->setAttribute(Qt::WA_StyledBackground);
    row.layout = new QVBoxLayout(row.widget);
    row.layout->setContentsMargins(10, 8, 10, 8);
    row.title = new QLabel(caption, row.widget);
    row.title->setWordWrap(true);
    row.title->setTextFormat(Qt::PlainText);
    row.title->setTextInteractionFlags(Qt::TextSelectableByMouse);
    row.layout->addWidget(row.title);
    row.progress = new QProgressBar(row.widget);
    row.progress->setRange(0, 0);
    row.progress->setTextVisible(false);
    row.layout->addWidget(row.progress);
    row.status = new QLabel(row.widget);
    row.status->setObjectName(QStringLiteral("operationStatus"));
    row.status->setTextFormat(Qt::PlainText);
    row.status->setWordWrap(true);
    row.layout->addWidget(row.status);
    m_layout->insertWidget(m_layout->count() - 1, row.widget);
    return row;
}

void OperationsPanel::updateTitle()
{
    int active = 0;
    for (const auto &row : m_rows)
        active += !row.finished;
    m_activeCount->setText(tr("%n em andamento", nullptr, active));
    m_layout->activate();
    emit contentHeightChanged();
}

void OperationsPanel::addBatch(quint64 id, const FileOps::Request &request)
{
    if (m_rows.contains(id))
        return;

    const QString caption = request.kind == FileOps::Kind::Move
        ? tr("Movendo %1 para %2") : tr("Copiando %1 para %2");
    const QString destination = QFileInfo(request.destinationDir).fileName();
    const QString items = request.sources.size() == 1 ? tr("1 item") : tr("%1 itens").arg(request.sources.size());
    Row row = createRow(caption.arg(items, destination.isEmpty() ? request.destinationDir : destination));
    row.destination = request.destinationDir;
    row.status->setTextInteractionFlags(Qt::TextSelectableByMouse);
    row.totalItems = request.sources.size();
    updateRowText(row);

    row.conflictWidget = new QWidget(row.widget);
    auto *conflictLayout = new QVBoxLayout(row.conflictWidget);
    conflictLayout->setContentsMargins(0, 0, 0, 0);
    row.conflictLabel = new QLabel(row.conflictWidget);
    row.conflictLabel->setWordWrap(true);
    row.conflictLabel->setTextFormat(Qt::PlainText);
    conflictLayout->addWidget(row.conflictLabel);
    auto *comparison = new QHBoxLayout;
    row.existing = new QLabel(row.conflictWidget);
    row.incoming = new QLabel(row.conflictWidget);
    for (auto *label : {row.existing, row.incoming}) {
        label->setObjectName(QStringLiteral("conflictMetadata"));
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        comparison->addWidget(label, 1);
    }
    conflictLayout->addLayout(comparison);
    auto *choices = new QHBoxLayout;
    row.skip = new QPushButton(tr("Pular este item"), row.conflictWidget);
    row.skip->setObjectName(QStringLiteral("conflictSkip-%1").arg(id));
    row.keepBoth = new QPushButton(tr("Manter ambos"), row.conflictWidget);
    row.keepBoth->setObjectName(QStringLiteral("conflictKeepBoth-%1").arg(id));
    row.keepBoth->setProperty("primaryAction", true);
    auto *apply = new QCheckBox(tr("Aplicar aos próximos conflitos deste lote"), row.conflictWidget);
    apply->setObjectName(QStringLiteral("conflictApplyToRest-%1").arg(id));
    row.applyToRest = apply;
    conflictLayout->addWidget(apply);
    choices->addStretch();
    choices->addWidget(row.skip);
    choices->addWidget(row.keepBoth);
    conflictLayout->addLayout(choices);
    row.conflictWidget->setVisible(false);
    row.layout->addWidget(row.conflictWidget);

    auto *buttons = new QHBoxLayout;
    buttons->addStretch(1);
    row.cancel = new QPushButton(tr("Cancelar lote"), row.widget);
    row.cancel->setObjectName(QStringLiteral("cancelBatch-%1").arg(id));
    buttons->addWidget(row.cancel);
    row.layout->addLayout(buttons);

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

    m_rows.insert(id, row);
    updateTitle();
}

void OperationsPanel::addArchive(QProcess *process, const QString &caption, std::function<void()> cancel)
{
    const quint64 id = m_nextArchiveId++;
    Row row = createRow(caption);
    row.status->setText(tr("Preparando arquivos…"));
    auto *cancelButton = new QPushButton(tr("Cancelar"), row.widget);
    row.layout->addWidget(cancelButton, 0, Qt::AlignRight);
    row.cancel = cancelButton;
    connect(cancelButton, &QPushButton::clicked, process, [cancelButton, cancel] {
        cancelButton->setEnabled(false);
        cancel();
    });
    connect(process, &QObject::destroyed, this, [this, process] {
        if (m_archives.contains(process))
            finishArchive(process, tr("Operação interrompida"));
    });
    m_archives.insert(process, id);
    m_rows.insert(id, row);
    updateTitle();
}

void OperationsPanel::finishArchive(QProcess *process, const QString &status)
{
    const quint64 id = m_archives.take(process);
    auto it = m_rows.find(id);
    if (it == m_rows.end())
        return;
    it->finished = true;
    it->progress->hide();
    it->cancel->hide();
    it->status->setText(status);
    updateTitle();
}

void OperationsPanel::updateRowText(Row &row)
{
    row.title->setText(row.caption);

    QStringList lines;
    lines << row.destination << tr("%1/%2 concluídos").arg(row.completed).arg(row.totalItems);
    if (row.totalBytes >= 0) {
        if (row.totalBytes > 0)
            lines << tr("%1 de %2 · %3%").arg(QLocale().formattedDataSize(row.doneBytes),
                QLocale().formattedDataSize(row.totalBytes)).arg(row.percent);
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
    const QFileInfo existing(destination);
    const QFileInfo incoming(source);
    const auto metadata = [](const QString &title, const QFileInfo &info) {
        const QString size = info.isFile() ? QLocale().formattedDataSize(info.size())
                                          : QObject::tr("Tamanho indisponível");
        const QString date = info.lastModified().isValid()
            ? QLocale().toString(info.lastModified(), QLocale::ShortFormat) : QString();
        return QStringLiteral("%1\n%2\n%3").arg(title, size, date);
    };
    it->conflictLabel->setText(tr("Já existe um item com esse nome\n%1 já existe em %2.")
                                   .arg(existing.fileName(), existing.dir().dirName()));
    it->existing->setText(metadata(tr("Existente"), existing));
    it->incoming->setText(metadata(tr("Novo"), incoming));
    it->conflictWidget->setVisible(true);
    updateTitle();
}

void OperationsPanel::addResult(quint64 id, const FileOps::Result &result)
{
    auto it = m_rows.find(id);
    if (it == m_rows.end())
        return;
    ++it->completed;
    it->results << resultLine(result);
    updateRowText(*it);
    updateTitle();
}

void OperationsPanel::finishBatch(quint64 id)
{
    auto it = m_rows.find(id);
    if (it == m_rows.end())
        return;
    disableConflictButtons(id);
    it->conflictWidget->setVisible(false);
    it->finished = true;
    it->cancel->hide();
    it->progress->hide();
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
    updateTitle();
}

void OperationsPanel::answerConflict(quint64 id, ConflictChoice choice, bool applyToRest)
{
    auto it = m_rows.find(id);
    if (it == m_rows.end() || it->answered || it->canceled)
        return;
    it->answered = true; // uma resposta por pergunta: ignora cliques repetidos
    disableConflictButtons(id);
    it->conflictWidget->hide();
    updateTitle();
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
