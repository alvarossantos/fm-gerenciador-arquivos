#include <QtTest>

#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTemporaryDir>

#include "TrashService.h"
#include "TrashModel.h"

class TrashTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();
    void cleanup();

    void listReadsFilesAndTrashinfo();
    void listIgnoresOrphanedTrashinfo();
    void listItemWithoutTrashinfoIsUnrestorable();
    void listDecodesPercentEncodedPath();
    void restoreRemovesTrashinfoAfterSuccess();
    void restoreRejectsOccupiedDestination();
    void restoreRefusesMissingOriginDirectory();
    void restoreHandlesSymlink();
    void restoreRefusesNonexistentOriginDirectory();
    void modelExposesThreeColumns();
    void modelSortsByDateDescendingByDefault();

private:
    QString m_trashRoot;
};

static void writeTrashinfo(const QString &root, const QString &id, const QString &contents)
{
    QDir infoDir(root + "/info");
    infoDir.mkpath(".");
    const QString path = infoDir.filePath(id + QLatin1String(".trashinfo"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(contents.toUtf8());
}

static TrashItem placeItemInTrash(const QString &root, const QString &id,
                                  const QString &sourceFile, const QString &pathValue)
{
    QDir filesDir(root + "/files");
    filesDir.mkpath(".");
    const bool copied = QFile::copy(sourceFile, filesDir.filePath(id));
    if (!copied)
        qFatal("não pôde copiar %s para %s", qPrintable(sourceFile),
               qPrintable(filesDir.filePath(id)));
    writeTrashinfo(root, id,
                   QStringLiteral("[Trash Info]\nPath=%1\nDeletionDate=2026-01-01T00:00:00\n")
                       .arg(pathValue));
    TrashItem item;
    item.id = id;
    item.trashedPath = filesDir.filePath(id);
    item.name = QFileInfo(pathValue).fileName();
    item.originDir = QFileInfo(pathValue).dir().absolutePath();
    item.originPath = pathValue;
    return item;
}

void TrashTest::initTestCase()
{
    m_trashRoot = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/Trash";
    QVERIFY(!m_trashRoot.isEmpty());
    QDir().mkpath(m_trashRoot + "/files");
    QDir().mkpath(m_trashRoot + "/info");
}

void TrashTest::cleanupTestCase()
{
}

void TrashTest::cleanup()
{
    QDir filesDir(m_trashRoot + "/files");
    QDir infoDir(m_trashRoot + "/info");
    if (filesDir.exists()) {
        for (const QString &f : filesDir.entryList(QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden))
            QFile::remove(filesDir.filePath(f));
    }
    if (infoDir.exists()) {
        for (const QString &f : infoDir.entryList(QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden))
            QFile::remove(infoDir.filePath(f));
    }
}

void TrashTest::listReadsFilesAndTrashinfo()
{
    QTemporaryDir source;
    QVERIFY(source.isValid());
    const QString file = source.filePath("relatório final.txt");
    QVERIFY(QFile(file).open(QIODevice::WriteOnly));

    const TrashItem item = placeItemInTrash(m_trashRoot, QStringLiteral("relatorio.txt"),
                                            file, QDir::cleanPath(file));

    TrashService service(m_trashRoot);
    QString error;
    const QVector<TrashItem> items = service.list(&error);
    QVERIFY(error.isEmpty());
    QCOMPARE(items.size(), 1);

    const TrashItem &read = items.first();
    QCOMPARE(read.id, item.id);
    QCOMPARE(read.name, QStringLiteral("relatório final.txt"));
    QCOMPARE(read.trashedPath, m_trashRoot + "/files/" + read.id);
    QCOMPARE(read.originPath, QDir::cleanPath(file));
    QVERIFY(read.restorable);
    QVERIFY(read.deletedAt.isValid());
}

void TrashTest::listIgnoresOrphanedTrashinfo()
{
    writeTrashinfo(m_trashRoot, QStringLiteral("orfao"),
                   QStringLiteral("[Trash Info]\nPath=/tmp/inexistente\n"));

    TrashService service(m_trashRoot);
    QString error;
    const QVector<TrashItem> items = service.list(&error);
    QVERIFY(error.isEmpty());
    QCOMPARE(items.size(), 0);
}

void TrashTest::listItemWithoutTrashinfoIsUnrestorable()
{
    QTemporaryDir source;
    QVERIFY(source.isValid());
    const QString file = source.filePath("solto.txt");
    QVERIFY(QFile(file).open(QIODevice::WriteOnly));

    QDir filesDir(m_trashRoot + "/files");
    filesDir.mkpath(".");
    QVERIFY(QFile::copy(file, filesDir.filePath(QStringLiteral("solto.txt"))));
    // Sem .trashinfo correspondente

    TrashService service(m_trashRoot);
    QString error;
    const QVector<TrashItem> items = service.list(&error);
    QVERIFY(error.isEmpty());
    QCOMPARE(items.size(), 1);
    QVERIFY(!items.first().restorable);
    QVERIFY(!items.first().problem.isEmpty());
}

void TrashTest::listDecodesPercentEncodedPath()
{
    // Percent-encoding de "é.txt" -> "%C3%A9.txt"
    const QString id = QStringLiteral("caf%C3%A9.txt");
    QDir filesDir(m_trashRoot + "/files");
    filesDir.mkpath(".");
    QVERIFY(QFile(filesDir.filePath(id)).open(QIODevice::WriteOnly));
    writeTrashinfo(m_trashRoot, id,
                   QStringLiteral("[Trash Info]\nPath=%C3%A9.txt\nDeletionDate=2026-01-01T00:00:00\n"));

    TrashService service(m_trashRoot);
    QString error;
    const QVector<TrashItem> items = service.list(&error);
    QVERIFY(error.isEmpty());
    QCOMPARE(items.size(), 1);
    QCOMPARE(items.first().name, QStringLiteral("é.txt"));
    QCOMPARE(items.first().originPath, m_trashRoot + QStringLiteral("/é.txt"));
    QVERIFY(items.first().restorable);
}

void TrashTest::restoreRemovesTrashinfoAfterSuccess()
{
    // Arquivo de origem na mesma árvore que a lixeira (mesmo filesystem)
    const QString sourceDir = m_trashRoot + "/test-source";
    QDir().mkpath(sourceDir);
    const QString file = sourceDir + "/para restaurar.txt";
    QVERIFY(QFile(file).open(QIODevice::WriteOnly));

    const TrashItem item = placeItemInTrash(m_trashRoot, QStringLiteral("restaurar.txt"),
                                            file, file);

    // O arquivo original foi removido ao ser enviado para a Lixeira
    QVERIFY(QFile::remove(file));

    TrashService service(m_trashRoot);
    QString detail;
    QCOMPARE(service.restore(item, &detail), RestoreStatus::Ok);
    QVERIFY(detail.isEmpty());

    QVERIFY(!QFile::exists(m_trashRoot + "/files/" + item.id));
    QVERIFY(!QFile::exists(m_trashRoot + "/info/" + item.id + QLatin1String(".trashinfo")));
    QVERIFY(QFile::exists(file));
}

void TrashTest::restoreRejectsOccupiedDestination()
{
    const QString sourceDir = m_trashRoot + "/test-source";
    QDir().mkpath(sourceDir);
    const QString file = sourceDir + "/colisao.txt";
    QVERIFY(QFile(file).open(QIODevice::WriteOnly));

    const TrashItem item = placeItemInTrash(m_trashRoot, QStringLiteral("colisao.txt"),
                                            file, file);

    // Destino já existe: o arquivo de origem ainda está lá
    QVERIFY(QFile::exists(item.originPath));

    TrashService service(m_trashRoot);
    QString detail;
    QCOMPARE(service.restore(item, &detail), RestoreStatus::Occupied);
    QVERIFY(!detail.isEmpty());
    QVERIFY(QFile::exists(m_trashRoot + "/files/" + item.id));
    QVERIFY(QFile::exists(m_trashRoot + "/info/" + item.id + QLatin1String(".trashinfo")));
}

void TrashTest::restoreRefusesMissingOriginDirectory()
{
    const QString sourceDir = m_trashRoot + "/test-source-missing";
    QDir().mkpath(sourceDir);
    const QString file = sourceDir + "/sem pasta.txt";
    QVERIFY(QFile(file).open(QIODevice::WriteOnly));

    const TrashItem item = placeItemInTrash(m_trashRoot, QStringLiteral("sem pasta.txt"),
                                            file, file);

    // Apaga a pasta de origem inteira
    QVERIFY(QDir(sourceDir).removeRecursively());

    TrashService service(m_trashRoot);
    QString detail;
    QCOMPARE(service.restore(item, &detail), RestoreStatus::MissingMetadata);
    QVERIFY(!detail.isEmpty());
    QVERIFY(QFile::exists(m_trashRoot + "/files/" + item.id));
    QVERIFY(QFile::exists(m_trashRoot + "/info/" + item.id + QLatin1String(".trashinfo")));
}

void TrashTest::restoreHandlesSymlink()
{
    const QString sourceDir = m_trashRoot + "/test-source-link";
    QDir().mkpath(sourceDir);
    const QString target = sourceDir + "/alvo.txt";
    QVERIFY(QFile(target).open(QIODevice::WriteOnly));
    const QString link = sourceDir + "/meu link.lnk";
    QVERIFY(QFile::link(target, link));

    const TrashItem item = placeItemInTrash(m_trashRoot, QStringLiteral("link.lnk"),
                                            link, link);

    // O link original foi removido ao ser enviado para a Lixeira
    QVERIFY(QFile::remove(link));

    TrashService service(m_trashRoot);
    QString detail;
    QCOMPARE(service.restore(item, &detail), RestoreStatus::Ok);
    QVERIFY(detail.isEmpty());
    QVERIFY(QFile::exists(link));
}

void TrashTest::restoreRefusesNonexistentOriginDirectory()
{
    QTemporaryDir source;
    QVERIFY(source.isValid());
    const QString file = source.filePath("volume.txt");
    QVERIFY(QFile(file).open(QIODevice::WriteOnly));

    const TrashItem item = placeItemInTrash(m_trashRoot, QStringLiteral("volume.txt"),
                                            file, QStringLiteral("/nonexistent-volume/arquivo.txt"));

    TrashService service(m_trashRoot);
    QString detail;
    QCOMPARE(service.restore(item, &detail), RestoreStatus::MissingMetadata);
    QVERIFY(!detail.isEmpty());
    QVERIFY(QFile::exists(m_trashRoot + "/files/" + item.id));
    QVERIFY(QFile::exists(m_trashRoot + "/info/" + item.id + QLatin1String(".trashinfo")));
}

void TrashTest::modelExposesThreeColumns()
{
    TrashModel model;
    QCOMPARE(model.columnCount(), 3);
    QCOMPARE(model.headerData(0, Qt::Horizontal, Qt::DisplayRole).toString(),
             QStringLiteral("Nome"));
    QCOMPARE(model.headerData(1, Qt::Horizontal, Qt::DisplayRole).toString(),
             QStringLiteral("Origem"));
    QCOMPARE(model.headerData(2, Qt::Horizontal, Qt::DisplayRole).toString(),
             QStringLiteral("Data de exclusão"));
}

void TrashTest::modelSortsByDateDescendingByDefault()
{
    TrashModel model;

    TrashItem newer;
    newer.id = QStringLiteral("a");
    newer.name = QStringLiteral("recente.txt");
    newer.originPath = QStringLiteral("/origem/recente.txt");
    newer.deletedAt = QDateTime::fromString(QStringLiteral("2026-12-03T10:00:00"),
                                            QStringLiteral("yyyy-MM-ddThh:mm:ss"));

    TrashItem older;
    older.id = QStringLiteral("b");
    older.name = QStringLiteral("antigo.txt");
    older.originPath = QStringLiteral("/origem/antigo.txt");
    older.deletedAt = QDateTime::fromString(QStringLiteral("2026-12-01T10:00:00"),
                                            QStringLiteral("yyyy-MM-ddThh:mm:ss"));

    model.applyItems({newer, older});
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(model.data(model.index(0, 0), TrashModel::NameRole).toString(),
             QStringLiteral("recente.txt"));
    QCOMPARE(model.data(model.index(1, 0), TrashModel::NameRole).toString(),
             QStringLiteral("antigo.txt"));
}

int main(int argc, char *argv[])
{
    static QTemporaryDir xdgHome;
    qputenv("XDG_DATA_HOME", xdgHome.path().toUtf8());

    QApplication app(argc, argv);
    TrashTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "trash_test.moc"
