#pragma once

#include <QByteArray>
#include <QHash>
#include <QMetaType>
#include <QMutex>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QWaitCondition>

#include <atomic>
#include <functional>
#include <memory>

class QMutex;

namespace FileOps {

enum class Kind {
    Copy,
    Move,
};

enum class Status {
    Done,
    Failed,
    Canceled,
    Skipped,
    NoOp,
    PublishedSourceChanged,
    SourceRemovalIncomplete,
};

struct Request {
    Kind kind = Kind::Copy;
    QString destinationDir;
    QStringList sources;
};

struct Result {
    QString source;
    QString destination;
    Status status = Status::Failed;
    QString detail;
    qint64 bytes = 0;
};

} // namespace FileOps

enum class ConflictChoice {
    None,
    Skip,
    KeepBoth,
};

struct BatchState {
    mutable QMutex mutex;
    QWaitCondition condition;
    bool cancelRequested = false;
    ConflictChoice decision = ConflictChoice::None;
    bool decisionReady = false;
    bool applyToRest = false;
    int requestSerial = 0;   // serial da pergunta pendente, monotônico dentro do lote
    int answerSerial = 0;    // serial da pergunta que originou a resposta atual
};

Q_DECLARE_METATYPE(FileOps::Request)
Q_DECLARE_METATYPE(FileOps::Result)
Q_DECLARE_METATYPE(FileOps::Status)
Q_DECLARE_METATYPE(QVector<FileOps::Result>)

struct ConflictResolution {
    enum class Action { Proceed, Skip, Cancel, Fail };
    Action action = Action::Proceed;
    QString destination;
    bool keepBoth = false;
};

// Estado esperado de um item de origem, capturado antes da copia. A chave dos
// mapas e o caminho relativo dentro da arvore (vazio para a raiz).
struct ExpectedTreeEntry {
    int type = 0;
    QByteArray digest;
    QByteArray linkText;
};

struct ExpectedSource {
    QHash<QString, ExpectedTreeEntry> entries;
    QString root;
};

class BatchWorker : public QObject
{
    Q_OBJECT
public:
    BatchWorker(quint64 id, const FileOps::Request &request, std::shared_ptr<BatchState> state,
                QObject *parent = nullptr);

public slots:
    void run();

signals:
    void started(quint64 id);
    void progress(quint64 id, int percent, qint64 done, qint64 total);
    void conflict(quint64 id, QString source, QString destination);
    void itemDone(quint64 id, FileOps::Result result);
    void finished(quint64 id, QVector<FileOps::Result> results);

private:
    FileOps::Result copyFileItem(const QString &source, const QString &destination,
                                 qint64 &doneBytes, qint64 totalBytes, bool keepBothChosen = false,
                                 const ExpectedSource *expected = nullptr);
    FileOps::Result moveItem(const QString &source, const QString &destination,
                             qint64 &doneBytes, qint64 totalBytes);

    bool isCanceled() const;
    void emitProgress(qint64 doneBytes, qint64 totalBytes);
    ConflictChoice reusableDecision() const;
    ConflictChoice askConflict(const QString &source, const QString &destination);
    ConflictResolution resolveConflict(const QString &source, const QString &destination,
                                       bool keepBothChosen);

    quint64 m_id = 0;
    FileOps::Request m_request;
    std::shared_ptr<BatchState> m_state;
};

namespace FileOps {
void requestCancel(const std::shared_ptr<BatchState> &state);
void answerConflict(const std::shared_ptr<BatchState> &state, ConflictChoice choice, bool applyToRest);
} // namespace FileOps

// Hooks de teste (globais). Protegidos por mutex interno; instale antes de iniciar o worker.
// Publish hook: retorna false para simular falha e preencher *errorCode com errno;
// retorna true para executar o renameat2 real (o valor em *errorCode é ignorado).
void setAfterChunkHookForTests(std::function<void()> hook);
void setAfterPublishHookForTests(std::function<void(const QString &)> hook);
void setPublishHookForTests(std::function<bool(const QString &, const QString &, int *)> hook);
void setVerifySourceHookForTests(std::function<bool(const QString &)> hook);
void setRemoveSourceHookForTests(std::function<bool(const QString &)> hook);
void setConflictPendingHookForTests(std::function<void()> hook);
// Chamado no início de cada entrada copiada; usado pelos testes para limitar recursão acidental.
void setEntryCopyHookForTests(std::function<void()> hook);
