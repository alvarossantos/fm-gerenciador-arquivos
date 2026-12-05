#include "TrashService.h"
#include "TrashModel.h"

#include <QtTest>
#include <QShortcut>

static TrashItem placeItemInTrash(const QString &root, const QString &id,
                                  const QString &sourceFile, const QString &pathValue);
static void writeTrashinfo(const QString &root, const QString &id, const QString &contents);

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
    item.restorable = true;
    return item;
}

static void writeTrashinfo(const QString &root, const QString &id, const QString &contents)
{
    QDir infoDir(root + "/info");
    infoDir.mkpath(".");
    const QString path = infoDir.filePath(id + QLatin1String(".trashinfo"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(contents.toUtf8());
}

#include <cerrno>
#include <cstring>
#include <functional>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>

#include <QApplication>
#include <QCoreApplication>
#include <QClipboard>
#include <QColor>
#include <QComboBox>
#include <QDir>
#include <QEvent>
#include <QFileSystemModel>
#include <QGuiApplication>
#include <QHash>
#include <QHeaderView>
#include <QImage>
#include <QItemSelectionModel>
#include <QElapsedTimer>
#include <QFontMetrics>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QScrollBar>
#include <QListWidget>
#include <QMessageBox>
#include <QSignalBlocker>
#include <QMimeData>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QProcess>
#include <QProgressDialog>
#include <QPushButton>
#include <QScopeGuard>
#include <QMenu>
#include <QPointer>
#include <QSettings>
#include <QSignalSpy>
#include <QSemaphore>
#include <QThreadPool>
#include <QStackedWidget>
#include <QStyle>
#include <QStyleOptionViewItem>
#include <QStyledItemDelegate>
#include <QTemporaryDir>
#include <QTimer>
#include <QTreeView>
#include <QUrl>

#include "FavoritesModel.h"
#include "FileTab.h"
#include "PropertiesDialog.h"
#include "RecentesModel.h"
#include "ThumbnailProxy.h"
#include "UiPreferences.h"

namespace {

// Restaura a variável ao estado exato anterior, inclusive quando não existia.
auto setTestEnv(const char *name, const QByteArray &value)
{
    const QByteArray old = qgetenv(name);
    const bool wasSet = !old.isNull();
    qputenv(name, value);
    return qScopeGuard([name, old, wasSet] {
        if (wasSet)
            qputenv(name, old);
        else
            qunsetenv(name);
    });
}

// Conta pedidos de repaint no viewport (update() e o Paint resultante).
class RepaintCounter : public QObject
{
public:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::UpdateRequest || event->type() == QEvent::Paint)
            ++count;
        return QObject::eventFilter(watched, event);
    }
    int count = 0;
};

QAction *actionNamed(QMenu *menu, const QString &text)
{
    if (!menu)
        return nullptr;
    for (QAction *a : menu->actions())
        if (a->text() == text || a->text().section(QLatin1Char('\t'), 0, 0) == text)
            return a;
    return nullptr;
}

QAction *actionByObjectName(QMenu *menu, const QString &name)
{
    if (!menu)
        return nullptr;
    for (QAction *a : menu->actions())
        if (a->objectName() == name)
            return a;
    return nullptr;
}

void openPlacesContextMenuAt(QListWidget *places, const QPoint &pos)
{
    QContextMenuEvent ev(QContextMenuEvent::Mouse, pos, places->viewport()->mapToGlobal(pos));
    QApplication::sendEvent(places->viewport(), &ev);
}

struct PlacesMenuSnapshot {
    static constexpr int NotShown = -99;
    int index = NotShown;
    QStringList objectNames;
    QHash<QString, QString> texts;
    QHash<QString, bool> enabled;

    bool has(const QString &name) const { return objectNames.contains(name); }
};

void closePopups();

// O menu é uma variável local da production code: capturar o QMenu* não
// serviria depois do exec(). Guardar o que o hook vê enquanto o menu vive.
PlacesMenuSnapshot capturePlacesMenu(const std::function<void()> &trigger,
                                     const QString &actionToTrigger = QString())
{
    PlacesMenuSnapshot snap;
    setPlacesMenuHookForTests([&snap, actionToTrigger](QMenu *menu, int index) {
        snap.index = index;
        QPointer<QAction> chosen;
        for (QAction *a : menu->actions()) {
            snap.objectNames << a->objectName();
            snap.texts.insert(a->objectName(), a->text());
            snap.enabled.insert(a->objectName(), a->isEnabled());
            if (a->objectName() == actionToTrigger)
                chosen = a;
        }
        if (chosen) {
            QTimer::singleShot(0, [chosen] {
                if (chosen)
                    chosen->trigger();
                closePopups();
            });
        } else {
            QTimer::singleShot(0, [] { closePopups(); });
        }
    });
    const auto reset = qScopeGuard([] { setPlacesMenuHookForTests({}); });
    trigger();
    QApplication::processEvents();
    return snap;
}

QListWidgetItem *findPlaceItem(QListWidget *places, const QString &path)
{
    const QString clean = QDir::cleanPath(path);
    for (int i = 0; i < places->count(); ++i) {
        QListWidgetItem *it = places->item(i);
        if (it->data(Qt::UserRole).toString() == clean
            && !it->data(FileTab::PlaceSectionRole).isValid())
            return it;
    }
    return nullptr;
}

void acceptName(const QString &name)
{
    QInputDialog *dlg = nullptr;
    for (QWidget *w : qApp->topLevelWidgets())
        if ((dlg = qobject_cast<QInputDialog *>(w)))
            break;
    if (!dlg) {
        qWarning("QInputDialog de nome não encontrado");
        return;
    }
    dlg->setTextValue(name);
    dlg->accept();
}

void acceptNewFileName()
{
    acceptName(QStringLiteral("manual-test.txt"));
}

// Rótulos visíveis do menu, com "---" para separadores e caminho "sub > ação"
// para ações dentro de submenus.
QStringList collectMenuLabels(QMenu *menu, const QString &prefix = QString())
{
    QStringList out;
    if (!menu)
        return out;
    for (QAction *a : menu->actions()) {
        if (a->isSeparator()) {
            out << QStringLiteral("---");
            continue;
        }
        const QString label = prefix.isEmpty() ? a->text() : prefix + QStringLiteral(" > ") + a->text();
        out << label;
        if (a->menu())
            out << collectMenuLabels(a->menu(), label);
    }
    return out;
}

// Rótulos diretos do menu, sem separadores e sem descer em submenus.
QStringList directMenuLabels(QMenu *menu)
{
    QStringList out;
    if (!menu)
        return out;
    for (QAction *a : menu->actions())
        if (!a->isSeparator())
            out << a->text();
    return out;
}

QByteArray fileContents(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return QByteArray();
    return f.readAll();
}

void closePopups()
{
    while (QWidget *p = qApp->activePopupWidget())
        p->close();
}

// Percorre o mesmo QMenu que o usuário vê, incluindo submenus.
void runMenuActionIn(QMenu *menu, const QStringList &labels,
                     const std::function<void()> &before, const std::function<void()> &after)
{
    if (!menu || labels.isEmpty()) {
        qWarning("popup ou ação do menu ausente: %s", qPrintable(labels.join(QLatin1String(" > "))));
        closePopups();
        return;
    }
    QAction *a = actionNamed(menu, labels.first());
    if (!a) {
        qWarning("ação do menu não encontrada: %s", qPrintable(labels.join(QLatin1String(" > "))));
        closePopups();
        return;
    }
    if (labels.size() > 1) {
        QMenu *sub = a->menu();
        QTimer::singleShot(0, [sub, labels, before, after] {
            runMenuActionIn(sub, labels.mid(1), before, after);
        });
        a->hover();
        return;
    }
    if (before)
        before();
    if (after)
        QTimer::singleShot(0, after);
    a->trigger();
    closePopups();
}

void runMenuAction(const QStringList &labels, const std::function<void()> &before = {},
                   const std::function<void()> &after = {})
{
    QTimer::singleShot(0, [labels, before, after] {
        runMenuActionIn(qobject_cast<QMenu *>(qApp->activePopupWidget()), labels, before, after);
    });
}

void openContextMenu(QAbstractItemView *view, const QModelIndex &index = QModelIndex(), int column = 0)
{
    // QWidget de viewport recebe o QContextMenuEvent; o QTreeView emite customContextMenuRequested.
    const QPoint vp = index.isValid() ? view->visualRect(index.siblingAtColumn(column)).center() : QPoint(5, 400);
    QContextMenuEvent ev(QContextMenuEvent::Mouse, vp, view->viewport()->mapToGlobal(vp));
    QApplication::sendEvent(view->viewport(), &ev);
}

// Dispara a ação do menu de contexto identificada por objectName, sem depender do rótulo.
bool triggerActionByObjectName(QAbstractItemView *view, const QString &objectName)
{
    bool found = false;
    setContextMenuHookForTests([&found, objectName](QMenu *menu, const QStringList &) {
        for (QAction *a : menu->actions()) {
            if (a->objectName() != objectName)
                continue;
            found = true;
            const QPointer<QAction> action = a;
            QTimer::singleShot(0, [action] {
                if (action)
                    action->trigger();
                closePopups();
            });
            return;
        }
        QTimer::singleShot(0, [] { closePopups(); });
    });
    const auto reset = qScopeGuard([] { setContextMenuHookForTests({}); });
    openContextMenu(view);
    return found;
}


void installFakeBsdtar(const QString &dir, const QString &mode)
{
    QVERIFY(QDir().mkpath(dir));
    QFile f(QDir(dir).filePath(QStringLiteral("bsdtar")));
    QVERIFY(f.open(QIODevice::WriteOnly));
    const QString script = QStringLiteral(
        "#!/bin/sh\n"
        "out=.\n"
        "[ -n \"$FM_FAKE_ARGS_LOG\" ] && printf '%s\\n' \"$@\" >> \"$FM_FAKE_ARGS_LOG\"\n"
        "while [ $# -gt 0 ]; do\n"
        "  if [ \"$1\" = \"-C\" ]; then shift; out=\"$1\"; fi\n"
        "  shift\n"
        "done\n"
        "printf 'parcial\\n' > \"$out/parcial.txt\"\n"
        "if [ \"%1\" = \"two\" ]; then\n"
        "  printf 'a\\n' > \"$out/a.txt\"; printf 'b\\n' > \"$out/b.txt\"\n"
        "fi\n"
        "case \"%1\" in\n"
        "  ok) exit 0 ;;\n"
        "  fail) echo erro-simulado >&2; exit 1 ;;\n"
        "  slow) exec sleep 30 ;;\n"
        "  later) sleep 1; exit 0 ;;\n"
        "  race) printf 'concorrente\\n' > \"$FM_FAKE_DEST\"; sleep 1; exit 0 ;;\n"
        "  shortslow) sleep 3; exit 0 ;;\n"
        "  cleanexit) while [ ! -f \"$FM_FAKE_GO\" ]; do sleep 0.05; done; exit 0 ;;\n"
        "  two) exit 0 ;;\n"
        "esac\n").arg(mode);
    f.write(script.toUtf8());
    f.close();
    QVERIFY(QFile::setPermissions(f.fileName(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner
                                  | QFile::ReadGroup | QFile::ExeGroup | QFile::ReadOther | QFile::ExeOther));
}

QStringList scratchDirs(const QString &parent)
{
    QStringList out;
    for (const QString &name : QDir(parent).entryList(QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot))
        if (name.startsWith(QStringLiteral(".fm-extract-")))
            out << name;
    return out;
}

QStringList tempArchives(const QString &dir)
{
    QStringList out;
    for (const QString &name : QDir(dir).entryList(QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot))
        if (name.startsWith(QStringLiteral(".fm-compress-")))
            out << name;
    return out;
}

QModelIndex findRowNamed(QTreeView *view, const QString &name)
{
    for (int r = 0; r < view->model()->rowCount(view->rootIndex()); ++r) {
        const QModelIndex i = view->model()->index(r, 0, view->rootIndex());
        if (view->model()->data(i).toString() == name)
            return i;
    }
    return QModelIndex();
}

void triggerCompress(QTreeView *view, const QString &sourceName, const QString &archiveName)
{
    runMenuAction(QStringList{ QStringLiteral("Compactar…") }, {}, [archiveName] {
        QInputDialog *dialog = nullptr;
        for (QWidget *widget : qApp->topLevelWidgets())
            if ((dialog = qobject_cast<QInputDialog *>(widget))) break;
        if (!dialog) return;
        if (auto *combo = dialog->findChild<QComboBox *>()) combo->setCurrentText(QStringLiteral("zip"));
        dialog->accept();
        QTimer::singleShot(0, [archiveName] { acceptName(archiveName); });
    });
    openContextMenu(view, findRowNamed(view, sourceName));
}

void triggerOnRow(QTreeView *view, const QModelIndex &row, const QString &label)
{
    runMenuAction(QStringList{ label });
    openContextMenu(view, row);
}

QStringList captureContextTargets(FileTab &tab, QAbstractItemView *view, const QModelIndex &index,
                                 int column = 0)
{
    QStringList targets;
    setContextMenuHookForTests([&targets](QMenu *, const QStringList &paths) {
        targets = paths;
        QTimer::singleShot(0, [] { closePopups(); });
    });
    const auto cleanup = qScopeGuard([] { setContextMenuHookForTests({}); });
    openContextMenu(view, index, column);
    return targets;
}

struct MenuSnapshot {
    QStringList labels;
    QString pasteData;
};

MenuSnapshot captureMenuSnapshot(FileTab &tab, QTreeView *view, const QModelIndex &index)
{
    MenuSnapshot snap;
    setContextMenuHookForTests([&snap](QMenu *menu, const QStringList &) {
        QTimer::singleShot(0, [] { closePopups(); });
        for (QAction *a : menu->actions()) {
            snap.labels << a->text();
            if (a->objectName() == QStringLiteral("pasteAction"))
                snap.pasteData = a->data().toString();
        }
    });
    const auto reset = qScopeGuard([] { setContextMenuHookForTests({}); });
    openContextMenu(view, index);
    return snap;
}

QStringList stripShortcuts(const QStringList &labels)
{
    QStringList out;
    for (const QString &label : labels)
        out << label.section(QLatin1Char('\t'), 0, 0);
    return out;
}

QString contextTestRoot(QTemporaryDir &dir)
{
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QDir().mkpath(root);
    for (const QString &name : { QStringLiteral("alpha.txt"), QStringLiteral("beta.txt"),
                                 QStringLiteral("gamma.txt") }) {
        QFile f(QDir(root).filePath(name));
        if (!f.open(QIODevice::WriteOnly))
            return QString();
        f.write(name.toUtf8());
    }
    return root;
}

struct LaunchCall {
    QString program;
    QStringList args;
    QString cwd;
};

// Executável falso para tornar a escolha do terminal determinística nos testes.
QString fakeTerminal(const QString &binDir, const QString &name)
{
    if (!QDir().mkpath(binDir))
        return QString();
    const QString exe = QDir(binDir).filePath(name);
    QFile f(exe);
    if (!f.open(QIODevice::WriteOnly))
        return QString();
    f.write("#!/bin/sh\nexit 0\n");
    f.close();
    if (!QFile::setPermissions(exe, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner))
        return QString();
    return exe;
}

QString writeDesktopFile(const QString &path, const QString &name, const QString &exec)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return QString();
    const QString content = QStringLiteral("[Desktop Entry]\nType=Application\nName=%1\nExec=%2\nTerminal=false\n")
                                .arg(name, exec);
    f.write(content.toUtf8());
    f.close();
    return QFileInfo(path).absoluteFilePath();
}

} // namespace

class FileTabTest : public QObject
{
    Q_OBJECT

private slots:
    void homeRouteIsNavigableAndRecordedInHistory();
    void homeRouteDoesNotDuplicateHistory();
    void homeShowsOnlyLocations();
    void homeTabFocusOrderStartsAtLocations();
    void ctrlVInHomeDoesNotRequestOperation();
    void newFolderActionInHomeDoesNotCreateDirectory();
    void homeLocationsOnlyShowExistingPlaces();
    void navigationBackForwardUp();
    void thumbnailIsDeliveredForPng();
    void contextMenuCreateCopyPasteRename();
    void newSubmenuGroupsAndContents();
    void newFromPersonalTemplate();
    void contextMenuTargetOnFirstRow();
    void contextMenuUsesRoundedPopupAttributes();
    void contextMenuTargetOnDetailColumn();
    void contextMenuTargetOnIcons();
    void contextMenuPreservesMultiSelection();
    void contextMenuOutsideSelectionReplacesTarget();
    void f2UsesCurrentIndexWithMultiSelection();
    void menuActionsUseFrozenTarget();
    void copyPathActionsWriteTextToClipboard();
    void contextMenuCompositionByTarget();
    void pasteOverSubfolderUsesCurrentDirectory();
    void openWithUsesDesktopPathAndSeparateArgs();
    void desktopFileForIdPrefersXdgDataDirsOverDefaultHome();
    void desktopFileForIdPrefersFirstXdgDataDir();
    void desktopFileForIdResolvesSubdirectoryId();
    void desktopFileForIdPrefersXdgDataHomeOverDataDirs();
    void desktopFileForIdIgnoresRelativeXdgPaths();
    void openWithFindsNestedDesktopUsingGioId();
    void gioLaunchPassesAccentedPathToDesktopApp();
    void openWithLaunchFailureReportsStatus();
    void openWithCancelStartsNothing();
    void executableChooserLaunchSurvivesTabClose();
    void openWithWithoutAssociationsOffersChooser();
    void orphanDesktopApplicationReportsStatus();
    void terminalUsesTargetDirectory();
    void emptyAreaTerminalUsesCurrentDirectory();
    void missingTerminalReportsStatus();
    void propertiesOfCurrentFolder();
    void refreshRereadsWithoutWatcherAndKeepsHistory();
    void sortSurvivesRefreshInBothViews();
    void sortRejectsInvalidColumnsWithoutChangingState();
    void mimeHookResetRestoresAsyncQueries();
    void extractionFailureDoesNotPublishFolder();
    void compressRejectsIncompatibleSuffix();
    void compressPassesLeadingDashAfterDoubleDash();
    void compressSuccessPublishesTemporaryArchive();
    void compressFailureRemovesTemporaryArchive();
    void compressCancelRemovesTemporaryArchive();
    void compressUsesOperationsPanelControllerWithoutDialog();
    void compressCollisionBeforeStartPreservesExistingFile();
    void compressCollisionDuringRunPreservesExistingFile();
    void compressPublishFailureReportsErrno();
    void compressPublishFailureReportsChmodError();
    void compressRoundTripsZipAndTarZst_data();
    void compressRoundTripsZipAndTarZst();
    void extractionCancelRemovesTemporaryFolder();
    void extractionSuccessPublishesFolder();
    void extractHereFailureLeavesCurrentFolderUntouched();
    void extractHerePublishesFiles();
    void extractHereRollsBackWhenPublishFails();
    void extractHereUsesOriginalDestination();
    void extractHereCancelRemovesTemporaryFolder();
    void extractHereKeepsBackupWhenRestoreFails();
    void closingTabStopsExtractionBeforeCleanup();
    void closingTabKeepsScratchWhenProcessDoesNotStop();
    void closingTabDuringCompressionSuppressesPublish();
    void closingTabStopsCompressionBeforeCleanup();
    void closingTabKeepsTemporaryArchiveWhenProcessDoesNotStop();
    void closingTabAfterCompletedCompressionDoesNotDeleteReusedTemporaryPath();
    void closingTabAfterCompletedExtractionDoesNotDeleteReusedScratchPath();
    void zoomChangesIconAndGridSize();
    void gridCellTracksIconWithoutDoubling();
    void zoomClampsAndSurvivesModeSwitch();
    void gridLegendsReserveCellHeightAtBothZooms();
    void gridSelectionUsesTintedSurfaceAndAccentBorder();
    void gridLegendToggleWithoutHeightChangeRequestsRepaint();
    void viewRefinementsAreApplied();
    void gridCardUsesItsFullCellForSelection();
    void folderFilterMatchesFilesAndDirectoriesInBothViews();
    void homeRecentesUsesSharedHistory();
    void listSelectionStaysContinuousBetweenColumns();
    void zoomResetRestoresInitialSizes();
    void sizeColumnCellsAreRightAligned();
    void presetChangesIconAndColumns();
    void densityChangesRowHeight();
    void previewFollowsPreferences();
    void sectionHeadersAreNotPlaces();
    void menuShortcutsByPreset();
    void menuTargetsUnchanged();
    void nonModalFromMenu();
    void placesMenuOffersAddFavoriteWithoutFavorites();
    void placesAddedFavoriteSurvivesReopen();
    void enterAndExitTrashRouteRestoresProxyModel();
    void trashContextMenuOffersRestore();
    void trashBlocksFolderActions();
    void trashCopyAndCutDoNotExposeOriginPath();
    void trashUnrestorableItemIsNotRestorable();
    void trashEnterRestoresOnceWithoutLauncher();
    void trashTwoRestoresConcurrently();
    void cleanup();
};

void FileTabTest::navigationBackForwardUp()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    const QString sub = QDir(root).filePath(QStringLiteral("sub"));
    QVERIFY(QDir().mkpath(sub));

    FileTab tab(root);
    QCOMPARE(tab.currentPath(), QDir::cleanPath(root));

    tab.goTo(sub);
    QCOMPARE(tab.currentPath(), QDir::cleanPath(sub));
    QVERIFY(tab.canGoBack());

    tab.back();
    QCOMPARE(tab.currentPath(), QDir::cleanPath(root));
    QVERIFY(tab.canGoForward());

    tab.forward();
    QCOMPARE(tab.currentPath(), QDir::cleanPath(sub));

    tab.up();
    QCOMPARE(tab.currentPath(), QDir::cleanPath(root));
}

void FileTabTest::thumbnailIsDeliveredForPng()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QImage img(64, 64, QImage::Format_RGB32);
    img.fill(QColor(QStringLiteral("#ff8800")));
    QVERIFY(img.save(QDir(dir.path()).filePath(QStringLiteral("teste.png")), "PNG"));

    QFileSystemModel model;
    model.setRootPath(dir.path());
    ThumbnailProxy proxy(&model);
    const QModelIndex root = proxy.mapFromSource(model.index(dir.path()));
    QTRY_VERIFY_WITH_TIMEOUT(proxy.rowCount(root) > 0, 3000);
    const QModelIndex idx = proxy.index(0, 0, root);
    QVERIFY2(idx.isValid(), "a imagem de teste deve aparecer no modelo");

    QSignalSpy changed(&proxy, &QAbstractItemModel::dataChanged);
    (void)proxy.data(idx, Qt::DecorationRole); // agenda a miniatura
    QTRY_VERIFY_WITH_TIMEOUT(changed.count() >= 1, 5000);

    const QIcon icon = proxy.data(idx, Qt::DecorationRole).value<QIcon>();
    QVERIFY(!icon.isNull());
}

void FileTabTest::contextMenuCreateCopyPasteRename()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    const QString sub = QDir(root).filePath(QStringLiteral("sub"));
    QVERIFY(QDir().mkpath(sub));
    const QString original = QDir(root).filePath(QStringLiteral("origem.txt"));
    {
        QFile f(original);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("conteudo original\n");
    }

    FileTab tab(root);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(view->model()->rowCount(view->rootIndex()) > 0, 3000);

    auto findRow = [view](const QString &name) {
        for (int r = 0; r < view->model()->rowCount(view->rootIndex()); ++r) {
            const QModelIndex i = view->model()->index(r, 0, view->rootIndex());
            if (view->model()->data(i).toString() == name)
                return i;
        }
        return QModelIndex();
    };
    auto selectRow = [view, findRow](const QString &name) {
        const QModelIndex i = findRow(name);
        view->selectionModel()->select(i, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        view->setCurrentIndex(i);
        return i.isValid();
    };

    // 1) menu de contexto: Novo > Texto (.txt), nome manual-test.txt
    runMenuAction(QStringList{ QStringLiteral("Novo"), QStringLiteral("Texto (.txt)") },
                  {}, acceptNewFileName);
    openContextMenu(view);
    const QString created = QDir(root).filePath(QStringLiteral("manual-test.txt"));
    QVERIFY2(QFileInfo::exists(created), "menu Novo > Texto (.txt) deve criar o arquivo");
    {
        QFile f(created);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("conteudo de teste\n");
    }

    // 2) Copiar no menu, navegar para a subpasta e Colar no menu
    QTRY_VERIFY_WITH_TIMEOUT(findRow(QStringLiteral("manual-test.txt")).isValid(), 3000);
    const QModelIndex srcRow = findRow(QStringLiteral("manual-test.txt"));
    QVERIFY(selectRow(QStringLiteral("manual-test.txt")));
    runMenuAction(QStringList{ QStringLiteral("Copiar") },
                  [selectRow] { selectRow(QStringLiteral("manual-test.txt")); });
    openContextMenu(view, srcRow);
    const QMimeData *clip = QGuiApplication::clipboard()->mimeData();
    QVERIFY(clip && clip->hasUrls());

    tab.goTo(sub);
    runMenuAction(QStringList{ QStringLiteral("Colar") });
    openContextMenu(view);
    const QString pasted = QDir(sub).filePath(QStringLiteral("manual-test.txt"));
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(pasted), 3000);

    // 3) Renomear a cópia pelo menu para copia-renomeada.txt
    QTRY_VERIFY_WITH_TIMEOUT(findRow(QStringLiteral("manual-test.txt")).isValid(), 3000);
    const QModelIndex dstRow = findRow(QStringLiteral("manual-test.txt"));
    QVERIFY(selectRow(QStringLiteral("manual-test.txt")));
    runMenuAction(QStringList{ QStringLiteral("Renomear") },
                  [selectRow] { selectRow(QStringLiteral("manual-test.txt")); });
    openContextMenu(view, dstRow);
    QTRY_VERIFY_WITH_TIMEOUT(view->findChild<QLineEdit *>() != nullptr, 2000);
    QLineEdit *editor = view->findChild<QLineEdit *>();
    editor->setText(QStringLiteral("copia-renomeada.txt"));
    QTest::keyClick(editor, Qt::Key_Return);
    const QString renamed = QDir(sub).filePath(QStringLiteral("copia-renomeada.txt"));
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(renamed), 3000);
    QVERIFY(!QFileInfo::exists(pasted));

    // 4) original intacto; cópia com o mesmo conteúdo
    auto contents = [](const QString &path) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly))
            return QByteArray();
        return f.readAll();
    };
    QCOMPARE(contents(original), QByteArray("conteudo original\n"));
    QCOMPARE(contents(created), QByteArray("conteudo de teste\n"));
    QCOMPARE(contents(renamed), QByteArray("conteudo de teste\n"));
}

void FileTabTest::newSubmenuGroupsAndContents()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    const QString tplDir = QDir(dir.path()).filePath(QStringLiteral("templates"));
    QVERIFY(QDir().mkpath(root));
    QVERIFY(QDir().mkpath(tplDir));
    setTemplatesDirForTests(tplDir);
    const auto resetTemplates = qScopeGuard([] { setTemplatesDirForTests(QString()); });

    FileTab tab(root);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);

    auto captureNovo = [view]() {
        QStringList labels;
        setContextMenuHookForTests([&labels](QMenu *menu, const QStringList &) {
            QAction *novo = actionNamed(menu, QStringLiteral("Novo"));
            labels = novo ? collectMenuLabels(novo->menu()) : QStringList();
            QTimer::singleShot(0, [] { closePopups(); });
        });
        const auto resetHook = qScopeGuard([] { setContextMenuHookForTests({}); });
        openContextMenu(view);
        return labels;
    };

    const QStringList base{
        QStringLiteral("Pasta…"),
        QStringLiteral("Arquivo vazio…"),
        QStringLiteral("Texto (.txt)"),
        QStringLiteral("Markdown (.md)"),
        QStringLiteral("---"),
        QStringLiteral("Código e dados"),
        QStringLiteral("Código e dados > HTML (.html)"),
        QStringLiteral("Código e dados > JSON (.json)"),
        QStringLiteral("Código e dados > Script shell (.sh)"),
        QStringLiteral("Código e dados > Script Python (.py)"),
    };
    // Pasta de modelos vazia: a entrada Modelos não deve aparecer.
    const QStringList emptyLabels = captureNovo();
    QVERIFY2(emptyLabels == base,
             qPrintable(QStringLiteral("roteiros: %1").arg(emptyLabels.join(QLatin1String(" | ")))));

    QFile tpl(QDir(tplDir).filePath(QStringLiteral("modelo.txt")));
    QVERIFY(tpl.open(QIODevice::WriteOnly));
    tpl.write("modelo\n");
    tpl.close();
    const QStringList withTemplate = base + QStringList{ QStringLiteral("---"),
                                                         QStringLiteral("Modelos"),
                                                         QStringLiteral("Modelos > modelo.txt") };
    const QStringList templateLabels = captureNovo();
    QVERIFY2(templateLabels == withTemplate,
             qPrintable(QStringLiteral("roteiros: %1").arg(templateLabels.join(QLatin1String(" | ")))));

    auto createViaMenu = [&](const QStringList &labels, const QString &name) {
        runMenuAction(QStringList{ QStringLiteral("Novo") } + labels, {},
                      [name] { acceptName(name); });
        openContextMenu(view);
    };

    createViaMenu({ QStringLiteral("Pasta…") }, QStringLiteral("pasta-criada"));
    QVERIFY(QFileInfo(QDir(root).filePath(QStringLiteral("pasta-criada"))).isDir());

    createViaMenu({ QStringLiteral("Arquivo vazio…") }, QStringLiteral("vazio"));
    const QString vazio = QDir(root).filePath(QStringLiteral("vazio"));
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(vazio), 3000);
    QCOMPARE(fileContents(vazio), QByteArray());

    createViaMenu({ QStringLiteral("Texto (.txt)") }, QStringLiteral("texto.txt"));
    const QString texto = QDir(root).filePath(QStringLiteral("texto.txt"));
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(texto), 3000);
    QCOMPARE(fileContents(texto), QByteArray());

    createViaMenu({ QStringLiteral("Markdown (.md)") }, QStringLiteral("notas.md"));
    QCOMPARE(fileContents(QDir(root).filePath(QStringLiteral("notas.md"))), QByteArray("# Título\n"));

    createViaMenu({ QStringLiteral("Código e dados"), QStringLiteral("HTML (.html)") },
                  QStringLiteral("pagina.html"));
    QCOMPARE(fileContents(QDir(root).filePath(QStringLiteral("pagina.html"))),
             QByteArray("<!DOCTYPE html>\n<html lang=\"pt-BR\">\n<head>\n  <meta charset=\"utf-8\">\n"
                        "  <title></title>\n</head>\n<body>\n\n</body>\n</html>\n"));

    createViaMenu({ QStringLiteral("Código e dados"), QStringLiteral("JSON (.json)") },
                  QStringLiteral("dados.json"));
    QCOMPARE(fileContents(QDir(root).filePath(QStringLiteral("dados.json"))), QByteArray("{}\n"));

    const QString shell = QDir(root).filePath(QStringLiteral("script.sh"));
    createViaMenu({ QStringLiteral("Código e dados"), QStringLiteral("Script shell (.sh)") },
                  QStringLiteral("script.sh"));
    QCOMPARE(fileContents(shell), QByteArray("#!/usr/bin/env bash\nset -euo pipefail\n\n"));
    QVERIFY2(QFileInfo(shell).permissions() & QFile::ExeOwner, "script.sh precisa ser executável");

    createViaMenu({ QStringLiteral("Código e dados"), QStringLiteral("Script Python (.py)") },
                  QStringLiteral("script.py"));
    QCOMPARE(fileContents(QDir(root).filePath(QStringLiteral("script.py"))),
             QByteArray("#!/usr/bin/env python3\n\n"));
}

void FileTabTest::newFromPersonalTemplate()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    const QString tplDir = QDir(dir.path()).filePath(QStringLiteral("templates"));
    QVERIFY(QDir().mkpath(root));
    QVERIFY(QDir().mkpath(tplDir));
    const QString tplPath = QDir(tplDir).filePath(QStringLiteral("modelo com acento.txt"));
    {
        QFile f(tplPath);
        QVERIFY(f.open(QIODevice::WriteOnly));
        QVERIFY(f.write("conteúdo do modelo\nlinha 2\n") > 0);
    }
    setTemplatesDirForTests(tplDir);
    const auto resetTemplates = qScopeGuard([] { setTemplatesDirForTests(QString()); });

    FileTab tab(root);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);

    runMenuAction(QStringList{ QStringLiteral("Novo"), QStringLiteral("Modelos"),
                               QStringLiteral("modelo com acento.txt") });
    openContextMenu(view);

    const QString created = QDir(root).filePath(QStringLiteral("modelo com acento.txt"));
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(created), 3000);
    QCOMPARE(fileContents(created), fileContents(tplPath));
}

void FileTabTest::contextMenuTargetOnFirstRow()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = contextTestRoot(dir);
    FileTab tab(root);
    tab.show();
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(view->model()->rowCount(view->rootIndex()) > 0, 3000);
    const QModelIndex index = findRowNamed(view, QStringLiteral("alpha.txt"));
    QVERIFY(index.isValid());
    QCOMPARE(captureContextTargets(tab, view, index), QStringList{QDir(root).filePath("alpha.txt")});
}

void FileTabTest::contextMenuUsesRoundedPopupAttributes()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = contextTestRoot(dir);
    FileTab tab(root);
    tab.show();
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(view->model()->rowCount(view->rootIndex()) > 0, 3000);

    bool checked = false;
    setContextMenuHookForTests([&checked](QMenu *menu, const QStringList &) {
        checked = menu->testAttribute(Qt::WA_TranslucentBackground)
            && menu->windowFlags().testFlag(Qt::FramelessWindowHint);
        QTimer::singleShot(0, [] { closePopups(); });
    });
    const auto reset = qScopeGuard([] { setContextMenuHookForTests({}); });
    openContextMenu(view, QModelIndex());
    QVERIFY(checked);
}

void FileTabTest::contextMenuTargetOnDetailColumn()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = contextTestRoot(dir);
    FileTab tab(root);
    tab.show();
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(view->model()->rowCount(view->rootIndex()) > 0, 3000);
    const QModelIndex index = findRowNamed(view, QStringLiteral("beta.txt"));
    QVERIFY(index.isValid());
    QCOMPARE(captureContextTargets(tab, view, index, 1), QStringList{QDir(root).filePath("beta.txt")});
}

void FileTabTest::contextMenuTargetOnIcons()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = contextTestRoot(dir);
    FileTab tab(root);
    tab.setIconMode(true);
    tab.show();
    QListView *view = nullptr;
    for (QListView *candidate : tab.findChildren<QListView *>())
        if (candidate->objectName() == QStringLiteral("fileIcons")) { view = candidate; break; }
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(view->model()->rowCount(view->rootIndex()) > 0, 3000);
    const QModelIndex index = view->model()->index(0, 0, view->rootIndex());
    const QString expected = view->model()->data(index).toString();
    QCOMPARE(captureContextTargets(tab, view, index), QStringList{QDir(root).filePath(expected)});
}

void FileTabTest::contextMenuPreservesMultiSelection()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = contextTestRoot(dir);
    FileTab tab(root);
    tab.show();
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(view->model()->rowCount(view->rootIndex()) > 0, 3000);
    const QModelIndex alpha = findRowNamed(view, QStringLiteral("alpha.txt"));
    const QModelIndex beta = findRowNamed(view, QStringLiteral("beta.txt"));
    view->selectionModel()->select(alpha, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    view->selectionModel()->select(beta, QItemSelectionModel::Select | QItemSelectionModel::Rows);
    QStringList expected{QDir(root).filePath("alpha.txt"), QDir(root).filePath("beta.txt")};
    expected.sort();
    QStringList actual = captureContextTargets(tab, view, beta);
    actual.sort();
    QCOMPARE(actual, expected);
}

void FileTabTest::contextMenuOutsideSelectionReplacesTarget()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = contextTestRoot(dir);
    FileTab tab(root);
    tab.show();
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(view->model()->rowCount(view->rootIndex()) > 0, 3000);
    const QModelIndex alpha = findRowNamed(view, QStringLiteral("alpha.txt"));
    const QModelIndex gamma = findRowNamed(view, QStringLiteral("gamma.txt"));
    view->selectionModel()->select(alpha, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    view->selectionModel()->select(alpha, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    QCOMPARE(captureContextTargets(tab, view, gamma), QStringList{QDir(root).filePath("gamma.txt")});
}

void FileTabTest::f2UsesCurrentIndexWithMultiSelection()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = contextTestRoot(dir);
    FileTab tab(root);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(view->model()->rowCount(view->rootIndex()) >= 3, 3000);

    const QModelIndex alpha = findRowNamed(view, QStringLiteral("alpha.txt"));
    const QModelIndex beta = findRowNamed(view, QStringLiteral("beta.txt"));
    QVERIFY(alpha.isValid() && beta.isValid());
    view->selectionModel()->select(alpha, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    view->selectionModel()->select(beta, QItemSelectionModel::Select | QItemSelectionModel::Rows);
    view->selectionModel()->setCurrentIndex(beta, QItemSelectionModel::NoUpdate);

    // A primeira linha selecionada é alpha.txt, mas o item corrente é beta.txt.
    QCOMPARE(view->selectionModel()->selectedRows().first().data().toString(), QStringLiteral("alpha.txt"));
    QCOMPARE(view->selectionModel()->currentIndex().data().toString(), QStringLiteral("beta.txt"));

    tab.setFocus();
    QTest::keyClick(&tab, Qt::Key_F2);

    QTRY_VERIFY_WITH_TIMEOUT(view->findChild<QLineEdit *>() != nullptr, 2000);
    QLineEdit *editor = view->findChild<QLineEdit *>();
    QVERIFY2(editor->text() == QStringLiteral("beta.txt"),
             qPrintable(QStringLiteral("editor abriu em: %1").arg(editor->text())));
}

void FileTabTest::menuActionsUseFrozenTarget()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));
    for (const QString &name : { QStringLiteral("origem.txt"), QStringLiteral("outro.txt") }) {
        QFile f(QDir(root).filePath(name));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(name.toUtf8());
    }

    FileTab tab(root);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(view->model()->rowCount(view->rootIndex()) > 0, 3000);

    const QModelIndex origin = findRowNamed(view, QStringLiteral("origem.txt"));
    QVERIFY(origin.isValid());
    auto selectRow = [view](const QString &name) {
        const QModelIndex i = findRowNamed(view, name);
        if (!i.isValid())
            return false;
        view->selectionModel()->select(i, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        view->setCurrentIndex(i);
        return true;
    };
    QVERIFY(selectRow(QStringLiteral("origem.txt")));
    QGuiApplication::clipboard()->clear();

    runMenuAction(QStringList{ QStringLiteral("Copiar") },
                  [=] { selectRow(QStringLiteral("outro.txt")); });
    openContextMenu(view, origin);

    // Confirma primeiro que a seleção visual mudou enquanto o menu estava aberto.
    const QModelIndex current = view->selectionModel()->currentIndex();
    QVERIFY(current.isValid());
    QCOMPARE(current.data().toString(), QStringLiteral("outro.txt"));

    const QMimeData *clip = QGuiApplication::clipboard()->mimeData();
    QVERIFY(clip && clip->hasUrls());
    const QList<QUrl> urls = clip->urls();
    QCOMPARE(urls.size(), 1);
    QCOMPARE(urls.first().toLocalFile(), QDir(root).filePath(QStringLiteral("origem.txt")));
}

void FileTabTest::copyPathActionsWriteTextToClipboard()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = contextTestRoot(dir);
    FileTab tab(root);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(view->model()->rowCount(view->rootIndex()) > 0, 3000);

    const QModelIndex alpha = findRowNamed(view, QStringLiteral("alpha.txt"));
    const QModelIndex beta = findRowNamed(view, QStringLiteral("beta.txt"));
    QVERIFY(alpha.isValid());
    QVERIFY(beta.isValid());

    view->selectionModel()->select(alpha, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    view->setCurrentIndex(alpha);
    QGuiApplication::clipboard()->clear();
    runMenuAction(QStringList{ QStringLiteral("Copiar caminho") });
    openContextMenu(view, alpha);
    const QMimeData *one = QGuiApplication::clipboard()->mimeData();
    QVERIFY(one && one->hasText());
    QCOMPARE(one->text(), QDir(root).filePath(QStringLiteral("alpha.txt")));

    // O modelo ordena as linhas; refaz a busca para não usar índices obsoletos.
    const QModelIndex alphaNow = findRowNamed(view, QStringLiteral("alpha.txt"));
    const QModelIndex betaNow = findRowNamed(view, QStringLiteral("beta.txt"));
    QVERIFY(alphaNow.isValid());
    QVERIFY(betaNow.isValid());
    view->selectionModel()->select(alphaNow, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    view->selectionModel()->select(betaNow, QItemSelectionModel::Select | QItemSelectionModel::Rows);
    QGuiApplication::clipboard()->clear();
    runMenuAction(QStringList{ QStringLiteral("Copiar caminhos") });
    openContextMenu(view, betaNow);
    const QMimeData *many = QGuiApplication::clipboard()->mimeData();
    QVERIFY(many && many->hasText());
    const QString expectedPaths = QDir(root).filePath(QStringLiteral("alpha.txt")) + QLatin1Char('\n')
                                + QDir(root).filePath(QStringLiteral("beta.txt"));
    QCOMPARE(many->text(), expectedPaths);
}

void FileTabTest::contextMenuCompositionByTarget()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(QDir(root).filePath(QStringLiteral("sub"))));
    for (const QString &name : { QStringLiteral("alpha.txt"), QStringLiteral("beta.txt"),
                                 QStringLiteral("arquivo.zip") }) {
        QFile f(QDir(root).filePath(name));
        QVERIFY(f.open(QIODevice::WriteOnly));
        QVERIFY(f.write("conteudo\n") > 0);
    }
    QGuiApplication::clipboard()->clear();

    FileTab tab(root);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(view->model()->rowCount(view->rootIndex()) >= 4, 3000);

    struct Snapshot {
        QStringList labels;
        bool pasteEnabled = false;
    };
    auto capture = [view](const QModelIndex &index) {
        Snapshot snap;
        setContextMenuHookForTests([&snap](QMenu *menu, const QStringList &) {
            snap.labels = stripShortcuts(directMenuLabels(menu));
            QAction *paste = actionNamed(menu, QStringLiteral("Colar"));
            snap.pasteEnabled = paste && paste->isEnabled();
            QTimer::singleShot(0, [] { closePopups(); });
        });
        const auto reset = qScopeGuard([] { setContextMenuHookForTests({}); });
        openContextMenu(view, index);
        return snap;
    };
    auto verify = [](const Snapshot &snap, const QStringList &expected, const char *target) {
        QVERIFY2(snap.labels == expected,
                 qPrintable(QStringLiteral("%1: %2").arg(QLatin1String(target),
                                                         snap.labels.join(QLatin1String(" | ")))));
        QVERIFY2(!snap.pasteEnabled, "Colar deve ficar desabilitado com clipboard limpo");
    };

    const QStringList emptyExpected{
        QStringLiteral("Nova pasta…"), QStringLiteral("Novo"), QStringLiteral("Colar"),
        QStringLiteral("Atualizar"), QStringLiteral("Exibir"), QStringLiteral("Abrir terminal aqui"),
        QStringLiteral("Propriedades da pasta")
    };
    const QStringList fileExpected{
        QStringLiteral("Abrir"), QStringLiteral("Abrir com…"), QStringLiteral("Copiar"),
        QStringLiteral("Recortar"), QStringLiteral("Copiar caminho"), QStringLiteral("Colar"),
        QStringLiteral("Novo"), QStringLiteral("Compactar…"), QStringLiteral("Renomear"),
        QStringLiteral("Mover para a lixeira"), QStringLiteral("Excluir permanentemente"),
        QStringLiteral("Propriedades")
    };
    const QStringList dirExpected{
        QStringLiteral("Abrir"), QStringLiteral("Abrir em nova aba"),
        QStringLiteral("Abrir terminal nesta pasta"), QStringLiteral("Copiar"), QStringLiteral("Recortar"),
        QStringLiteral("Copiar caminho"), QStringLiteral("Colar"), QStringLiteral("Novo"),
        QStringLiteral("Compactar…"), QStringLiteral("Renomear"), QStringLiteral("Mover para a lixeira"),
        QStringLiteral("Excluir permanentemente"), QStringLiteral("Propriedades")
    };
    const QStringList manyExpected{
        QStringLiteral("Copiar"), QStringLiteral("Recortar"), QStringLiteral("Copiar caminhos"),
        QStringLiteral("Colar"), QStringLiteral("Compactar…"), QStringLiteral("Mover para a lixeira"),
        QStringLiteral("Excluir permanentemente"), QStringLiteral("Novo")
    };

    verify(capture(QModelIndex()), emptyExpected, "area vazia");

    const QModelIndex alpha = findRowNamed(view, QStringLiteral("alpha.txt"));
    QVERIFY(alpha.isValid());

    view->selectionModel()->select(alpha, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    view->setCurrentIndex(alpha);
    verify(capture(alpha), fileExpected, "arquivo");

    const QModelIndex subNow = findRowNamed(view, QStringLiteral("sub"));
    QVERIFY(subNow.isValid());
    view->selectionModel()->select(subNow, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    view->setCurrentIndex(subNow);
    verify(capture(subNow), dirExpected, "pasta");

    const QModelIndex alphaNow = findRowNamed(view, QStringLiteral("alpha.txt"));
    const QModelIndex betaNow = findRowNamed(view, QStringLiteral("beta.txt"));
    QVERIFY(alphaNow.isValid());
    QVERIFY(betaNow.isValid());
    view->selectionModel()->select(alphaNow, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    view->setCurrentIndex(alphaNow);
    view->selectionModel()->select(betaNow, QItemSelectionModel::Select | QItemSelectionModel::Rows);
    verify(capture(alphaNow), manyExpected, "selecao multipla");

    const QModelIndex zipNow = findRowNamed(view, QStringLiteral("arquivo.zip"));
    QVERIFY(zipNow.isValid());
    QStringList archiveExpected = fileExpected;
    const int afterCompress = archiveExpected.indexOf(QStringLiteral("Compactar…")) + 1;
    archiveExpected.insert(afterCompress, QStringLiteral("Extrair aqui"));
    archiveExpected.insert(afterCompress + 1, QStringLiteral("Extrair em pasta própria"));
    verify(capture(zipNow), archiveExpected, "arquivo compactado");
}

void FileTabTest::pasteOverSubfolderUsesCurrentDirectory()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    const QString sub = QDir(root).filePath(QStringLiteral("sub"));
    QVERIFY(QDir().mkpath(sub));
    const QString source = QDir(root).filePath(QStringLiteral("origem.txt"));
    {
        QFile f(source);
        QVERIFY(f.open(QIODevice::WriteOnly));
        QVERIFY(f.write("conteudo\n") > 0);
    }
    const QString inside = QDir(sub).filePath(QStringLiteral("inside.txt"));
    {
        QFile f(inside);
        QVERIFY(f.open(QIODevice::WriteOnly));
        QVERIFY(f.write("dentro\n") > 0);
    }

    FileTab tab(root);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(view->model()->rowCount(view->rootIndex()) >= 2, 3000);

    const QModelIndex srcRow = findRowNamed(view, QStringLiteral("origem.txt"));
    QVERIFY(srcRow.isValid());
    view->selectionModel()->select(srcRow, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    view->setCurrentIndex(srcRow);
    runMenuAction(QStringList{QStringLiteral("Copiar")});
    openContextMenu(view, srcRow);
    const QMimeData *clip = QGuiApplication::clipboard()->mimeData();
    QVERIFY(clip && clip->hasUrls());

    const QModelIndex subRow = findRowNamed(view, QStringLiteral("sub"));
    QVERIFY(subRow.isValid());
    runMenuAction(QStringList{QStringLiteral("Colar")});
    openContextMenu(view, subRow);

    const QString copyName = QStringLiteral("origem (cópia).txt");
    const QString inRoot = QDir(root).filePath(copyName);
    const QString inSub = QDir(sub).filePath(copyName);
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(inRoot), 3000);
    QVERIFY2(!QFileInfo::exists(inSub), "colar sobre a subpasta nao pode usar o item como destino");

    QVERIFY(tab.goTo(sub));
    QTRY_VERIFY_WITH_TIMEOUT(findRowNamed(view, QStringLiteral("inside.txt")).isValid(), 3000);
    const QModelIndex insideRow = findRowNamed(view, QStringLiteral("inside.txt"));
    QVERIFY(insideRow.isValid());
    runMenuAction(QStringList{QStringLiteral("Colar")});
    openContextMenu(view, insideRow);
    const QString inSubAgain = QDir(sub).filePath(QStringLiteral("origem.txt"));
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(inSubAgain), 3000);
    QCOMPARE(fileContents(inRoot), QByteArray("conteudo\n"));
    QCOMPARE(fileContents(inSubAgain), QByteArray("conteudo\n"));
}

void FileTabTest::openWithUsesDesktopPathAndSeparateArgs()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString apps = QDir(dir.path()).filePath(QStringLiteral("applications"));
    QVERIFY(QDir().mkpath(apps));
    const QString desktop = writeDesktopFile(QDir(apps).filePath(QStringLiteral("tmp.editor.desktop")),
                                             QStringLiteral("Editor de Teste"),
                                             QStringLiteral("/bin/true %f"));
    QVERIFY(!desktop.isEmpty());

    const QByteArray oldXdg = qgetenv("XDG_DATA_HOME");
    qputenv("XDG_DATA_HOME", QDir(dir.path()).absolutePath().toUtf8());
    const auto restoreXdg = qScopeGuard([oldXdg] { qputenv("XDG_DATA_HOME", oldXdg); });

    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));
    const QString file = QDir(root).filePath(QStringLiteral("arquivo com acento.txt"));
    {
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("conteúdo\n");
    }

    LaunchCall call;
    bool called = false;
    setMimeQueryForTests({QStringLiteral("tmp.editor.desktop")});
    setLaunchHookForTests([&](const QString &program, const QStringList &args, const QString &cwd) {
        call = {program, args, cwd};
        called = true;
        return true;
    });
    const auto resetMime = qScopeGuard([] { clearMimeQueryForTestsForTests(); });
    const auto resetLaunch = qScopeGuard([] { setLaunchHookForTests({}); });

    FileTab tab(root);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    const QModelIndex row = findRowNamed(view, QFileInfo(file).fileName());
    QVERIFY(row.isValid());

    runMenuAction(QStringList{QStringLiteral("Abrir com…"), QStringLiteral("Editor de Teste")});
    openContextMenu(view, row);

    QTRY_VERIFY_WITH_TIMEOUT(called, 3000);
    const QStringList expectedArgs{QStringLiteral("launch"), desktop, file};
    QCOMPARE(call.program, QStringLiteral("gio"));
    QCOMPARE(call.args, expectedArgs);
    QVERIFY(call.cwd.isEmpty());
}

void FileTabTest::desktopFileForIdPrefersXdgDataDirsOverDefaultHome()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString fakeHome = QDir(dir.path()).filePath(QStringLiteral("fakehome"));
    const QString xdgHome = QDir(dir.path()).filePath(QStringLiteral("xdghome"));
    const QString dirs1 = QDir(dir.path()).filePath(QStringLiteral("dirs1"));
    const QString dirs2 = QDir(dir.path()).filePath(QStringLiteral("dirs2"));
    QVERIFY(QDir().mkpath(QDir(fakeHome).filePath(QStringLiteral(".local/share/applications"))));
    for (const QString &base : {xdgHome, dirs1, dirs2})
        QVERIFY(QDir().mkpath(QDir(base).filePath(QStringLiteral("applications"))));

    const QString inHome = writeDesktopFile(
        QDir(fakeHome).filePath(QStringLiteral(".local/share/applications/dup.desktop")),
        QStringLiteral("Casa"), QStringLiteral("/bin/true"));
    const QString inDirs = writeDesktopFile(
        QDir(dirs1).filePath(QStringLiteral("applications/dup.desktop")),
        QStringLiteral("Dados"), QStringLiteral("/bin/true"));
    QVERIFY(!inHome.isEmpty());
    QVERIFY(!inDirs.isEmpty());

    const auto restoreHome = setTestEnv("HOME", fakeHome.toUtf8());
    const auto restoreDataHome = setTestEnv("XDG_DATA_HOME", xdgHome.toUtf8());
    const auto restoreDataDirs = setTestEnv("XDG_DATA_DIRS",
                                            (dirs1 + QLatin1Char(':') + dirs2).toUtf8());

    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));
    FileTab tab(root);
    QCOMPARE(tab.desktopFileForId(QStringLiteral("dup.desktop")), QFileInfo(inDirs).absoluteFilePath());
}

void FileTabTest::desktopFileForIdPrefersFirstXdgDataDir()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString xdgHome = QDir(dir.path()).filePath(QStringLiteral("xdghome"));
    const QString dirs1 = QDir(dir.path()).filePath(QStringLiteral("dirs1"));
    const QString dirs2 = QDir(dir.path()).filePath(QStringLiteral("dirs2"));
    for (const QString &base : {xdgHome, dirs1, dirs2})
        QVERIFY(QDir().mkpath(QDir(base).filePath(QStringLiteral("applications"))));

    const QString inDirs = writeDesktopFile(
        QDir(dirs1).filePath(QStringLiteral("applications/dup.desktop")),
        QStringLiteral("Primeiro"), QStringLiteral("/bin/true"));
    QVERIFY(!writeDesktopFile(QDir(dirs2).filePath(QStringLiteral("applications/dup.desktop")),
                              QStringLiteral("Segundo"), QStringLiteral("/bin/true")).isEmpty());

    const auto restoreDataHome = setTestEnv("XDG_DATA_HOME", xdgHome.toUtf8());
    const auto restoreDataDirs = setTestEnv("XDG_DATA_DIRS",
                                            (dirs1 + QLatin1Char(':') + dirs2).toUtf8());

    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));
    FileTab tab(root);
    QCOMPARE(tab.desktopFileForId(QStringLiteral("dup.desktop")), QFileInfo(inDirs).absoluteFilePath());
}

void FileTabTest::desktopFileForIdResolvesSubdirectoryId()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString home = QDir(dir.path()).filePath(QStringLiteral("home"));
    const QString nested = QDir(home).filePath(QStringLiteral("applications/sub/nested.desktop"));
    QVERIFY(QDir().mkpath(QFileInfo(nested).absolutePath()));
    QVERIFY(!writeDesktopFile(nested, QStringLiteral("Aninhado"), QStringLiteral("/bin/true")).isEmpty());

    const auto restoreDataHome = setTestEnv("XDG_DATA_HOME", home.toUtf8());
    const auto restoreDataDirs = setTestEnv("XDG_DATA_DIRS",
                                            QDir(dir.path()).filePath(QStringLiteral("empty-dirs")).toUtf8());

    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));
    FileTab tab(root);
    QCOMPARE(tab.desktopFileForId(QStringLiteral("sub/nested.desktop")),
             QFileInfo(nested).absoluteFilePath());
    QVERIFY(tab.desktopFileForId(QStringLiteral("nested.desktop")).isEmpty());
}

void FileTabTest::desktopFileForIdPrefersXdgDataHomeOverDataDirs()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString xdgHome = QDir(dir.path()).filePath(QStringLiteral("xdghome"));
    const QString dirs1 = QDir(dir.path()).filePath(QStringLiteral("dirs1"));
    for (const QString &base : {xdgHome, dirs1})
        QVERIFY(QDir().mkpath(QDir(base).filePath(QStringLiteral("applications"))));

    const QString inHome = writeDesktopFile(
        QDir(xdgHome).filePath(QStringLiteral("applications/dup.desktop")),
        QStringLiteral("Casa"), QStringLiteral("/bin/true"));
    QVERIFY(!writeDesktopFile(QDir(dirs1).filePath(QStringLiteral("applications/dup.desktop")),
                              QStringLiteral("Dados"), QStringLiteral("/bin/true")).isEmpty());
    QVERIFY(!inHome.isEmpty());

    const auto restoreDataHome = setTestEnv("XDG_DATA_HOME", xdgHome.toUtf8());
    const auto restoreDataDirs = setTestEnv("XDG_DATA_DIRS", dirs1.toUtf8());

    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));
    FileTab tab(root);
    QCOMPARE(tab.desktopFileForId(QStringLiteral("dup.desktop")), QFileInfo(inHome).absoluteFilePath());
}

void FileTabTest::desktopFileForIdIgnoresRelativeXdgPaths()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString previousCwd = QDir::currentPath();
    const auto restoreCwd = qScopeGuard([&previousCwd] { QDir::setCurrent(previousCwd); });
    QVERIFY(QDir::setCurrent(dir.path()));

    // Caminhos XDG relativos devem ser ignorados; o CWD os tornaria existentes.
    const QString relHome = QStringLiteral("relhome");
    const QString relDirs = QStringLiteral("reldirs");
    QVERIFY(QDir().mkpath(QDir(relHome).filePath(QStringLiteral("applications"))));
    QVERIFY(QDir().mkpath(QDir(relDirs).filePath(QStringLiteral("applications"))));
    QVERIFY(!writeDesktopFile(QDir(relHome).filePath(QStringLiteral("applications/dup.desktop")),
                              QStringLiteral("RelHome"), QStringLiteral("/bin/true")).isEmpty());
    QVERIFY(!writeDesktopFile(QDir(relDirs).filePath(QStringLiteral("applications/dup.desktop")),
                              QStringLiteral("RelDirs"), QStringLiteral("/bin/true")).isEmpty());

    const QString fakeHome = QDir(dir.path()).filePath(QStringLiteral("fakehome"));
    QVERIFY(QDir().mkpath(QDir(fakeHome).filePath(QStringLiteral(".local/share/applications"))));
    const QString inHome = writeDesktopFile(
        QDir(fakeHome).filePath(QStringLiteral(".local/share/applications/dup.desktop")),
        QStringLiteral("Casa"), QStringLiteral("/bin/true"));
    QVERIFY(!inHome.isEmpty());

    const auto restoreHome = setTestEnv("HOME", fakeHome.toUtf8());
    const auto restoreDataHome = setTestEnv("XDG_DATA_HOME", relHome.toUtf8());
    const auto restoreDataDirs = setTestEnv("XDG_DATA_DIRS", relDirs.toUtf8());

    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));
    FileTab tab(root);
    QCOMPARE(tab.desktopFileForId(QStringLiteral("dup.desktop")), QFileInfo(inHome).absoluteFilePath());
}

void FileTabTest::openWithFindsNestedDesktopUsingGioId()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString apps = QDir(dir.path()).filePath(QStringLiteral("applications"));
    const QString nested = QDir(apps).filePath(QStringLiteral("sub/nested.desktop"));
    QVERIFY(QDir().mkpath(QFileInfo(nested).absolutePath()));
    {
        QFile f(nested);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("[Desktop Entry]\nType=Application\nName=Editor Aninhado\nExec=/bin/true %f\nMimeType=text/plain;\n");
    }

    const int dbExit = QProcess::execute(QStringLiteral("update-desktop-database"), {apps});
    if (dbExit == -2)
        QSKIP("update-desktop-database não encontrado no ambiente");
    if (dbExit != 0)
        QSKIP("update-desktop-database falhou");

    const auto restoreDataHome = setTestEnv("XDG_DATA_HOME", dir.path().toUtf8());

    QProcess gio;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("LC_ALL"), QStringLiteral("C"));
    gio.setProcessEnvironment(env);
    gio.start(QStringLiteral("gio"), {QStringLiteral("mime"), QStringLiteral("text/plain")});
    QVERIFY2(gio.waitForFinished(10000), qPrintable(gio.errorString()));
    QCOMPARE(gio.exitCode(), 0);
    const QString mimeOut = QString::fromLocal8Bit(gio.readAllStandardOutput());
    const QString mimeErr = QString::fromLocal8Bit(gio.readAllStandardError());

    // Captura o primeiro id devolvido pelo GIO, sem derivá-lo da transformação da produção.
    QString capturedId;
    bool inRegistered = false;
    for (const QString &line : mimeOut.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        const QString text = line.trimmed();
        if (text.startsWith(QStringLiteral("Registered applications:"))) {
            inRegistered = true;
            continue;
        }
        if (inRegistered && text.startsWith(QStringLiteral("Recommended applications:")))
            break;
        if (inRegistered && text.endsWith(QStringLiteral(".desktop"), Qt::CaseInsensitive)) {
            capturedId = text;
            break;
        }
    }
    QVERIFY2(!capturedId.isEmpty(),
             qPrintable(QStringLiteral("gio mime não trouxe nenhum ID .desktop em Registered applications:\n%1\n%2")
                            .arg(mimeOut, mimeErr)));
    // Documentação do comportamento observado; a captura acima não depende desta transformação.
    QCOMPARE(capturedId, QStringLiteral("sub-nested.desktop"));

    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));
    const QString file = QDir(root).filePath(QStringLiteral("notas.txt"));
    {
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("texto\n");
    }

    LaunchCall call;
    bool called = false;
    setMimeQueryForTests({capturedId});
    setLaunchHookForTests([&](const QString &program, const QStringList &args, const QString &cwd) {
        call = {program, args, cwd};
        called = true;
        return true;
    });
    const auto resetMime = qScopeGuard([] { clearMimeQueryForTestsForTests(); });
    const auto resetLaunch = qScopeGuard([] { setLaunchHookForTests({}); });

    FileTab tab(root);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(view->model()->rowCount(view->rootIndex()) >= 1, 3000);
    const QModelIndex row = findRowNamed(view, QFileInfo(file).fileName());
    QVERIFY(row.isValid());

    QStringList labels;
    setContextMenuHookForTests([&](QMenu *menu, const QStringList &) {
        labels = collectMenuLabels(menu);
        QTimer::singleShot(0, [] { closePopups(); });
    });
    const auto resetMenuHook = qScopeGuard([] { setContextMenuHookForTests({}); });
    openContextMenu(view, row);
    QVERIFY2(labels.contains(QStringLiteral("Abrir com… > Editor Aninhado")),
             qPrintable(labels.join(QStringLiteral(" | "))));

    setContextMenuHookForTests({});
    runMenuAction(QStringList{QStringLiteral("Abrir com…"), QStringLiteral("Editor Aninhado")});
    openContextMenu(view, row);
    QTRY_VERIFY_WITH_TIMEOUT(called, 3000);
    const QStringList expectedArgs{QStringLiteral("launch"), nested, file};
    QCOMPARE(call.program, QStringLiteral("gio"));
    QCOMPARE(call.args, expectedArgs);
    QVERIFY(call.cwd.isEmpty());
}

void FileTabTest::gioLaunchPassesAccentedPathToDesktopApp()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString apps = QDir(dir.path()).filePath(QStringLiteral("applications"));
    QVERIFY(QDir().mkpath(apps));

    const QString received = QDir(dir.path()).filePath(QStringLiteral("recebido.txt"));
    const QString capture = QDir(dir.path()).filePath(QStringLiteral("capture.sh"));
    {
        QFile f(capture);
        QVERIFY(f.open(QIODevice::WriteOnly));
        const QString script = QStringLiteral("#!/bin/sh\nprintf '%s' \"$1\" > \"%1\"\n").arg(received);
        f.write(script.toUtf8());
    }
    QVERIFY(QFile::setPermissions(capture, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner
                                  | QFile::ReadGroup | QFile::ExeGroup | QFile::ReadOther | QFile::ExeOther));

    const QString desktop = writeDesktopFile(QDir(apps).filePath(QStringLiteral("test-editor.desktop")),
                                             QStringLiteral("Editor Descartável"),
                                             QStringLiteral("\"%1\" %f").arg(capture));
    QVERIFY(!desktop.isEmpty());

    const QByteArray oldXdg = qgetenv("XDG_DATA_HOME");
    qputenv("XDG_DATA_HOME", QDir(dir.path()).absolutePath().toUtf8());
    const auto restoreXdg = qScopeGuard([oldXdg] { qputenv("XDG_DATA_HOME", oldXdg); });

    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));
    const QString file = QDir(root).filePath(QStringLiteral("arquivo com acento á.txt"));
    {
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("conteúdo\n");
    }

    setLaunchHookForTests({});
    setMimeQueryForTests({QStringLiteral("test-editor.desktop")});
    const auto resetMime = qScopeGuard([] { clearMimeQueryForTestsForTests(); });

    FileTab tab(root);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    QCOMPARE(tab.desktopFileForId(QStringLiteral("test-editor.desktop")), desktop);

    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    const QModelIndex row = findRowNamed(view, QFileInfo(file).fileName());
    QVERIFY(row.isValid());

    runMenuAction(QStringList{QStringLiteral("Abrir com…"), QStringLiteral("Editor Descartável")});
    openContextMenu(view, row);

    QTRY_VERIFY_WITH_TIMEOUT(fileContents(received) == file.toUtf8(), 10000);
    QCOMPARE(fileContents(received), file.toUtf8());
}

void FileTabTest::openWithLaunchFailureReportsStatus()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString apps = QDir(dir.path()).filePath(QStringLiteral("applications"));
    QVERIFY(QDir().mkpath(apps));
    const QString desktop = writeDesktopFile(QDir(apps).filePath(QStringLiteral("fail.desktop")),
                                             QStringLiteral("Falha Teste"),
                                             QStringLiteral("%1/inexistente %f").arg(dir.path()));
    QVERIFY(!desktop.isEmpty());

    const QByteArray oldXdg = qgetenv("XDG_DATA_HOME");
    qputenv("XDG_DATA_HOME", QDir(dir.path()).absolutePath().toUtf8());
    const auto restoreXdg = qScopeGuard([oldXdg] { qputenv("XDG_DATA_HOME", oldXdg); });

    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));
    const QString file = QDir(root).filePath(QStringLiteral("arquivo.txt"));
    { QFile f(file); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("x"); }

    setLaunchHookForTests({});
    setMimeQueryForTests({QStringLiteral("fail.desktop")});
    const auto resetMime = qScopeGuard([] { clearMimeQueryForTestsForTests(); });

    FileTab tab(root);
    QSignalSpy spy(&tab, &FileTab::statusMessage);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    const QModelIndex row = findRowNamed(view, QFileInfo(file).fileName());
    QVERIFY(row.isValid());

    runMenuAction(QStringList{QStringLiteral("Abrir com…"), QStringLiteral("Falha Teste")});
    openContextMenu(view, row);

    const auto hasFailure = [&spy] {
        for (int i = 0; i < spy.count(); ++i)
            if (spy.at(i).value(0).toString().contains(QStringLiteral("Falha")))
                return true;
        return false;
    };
    QTRY_VERIFY_WITH_TIMEOUT(hasFailure(), 10000);
}

void FileTabTest::openWithCancelStartsNothing()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = contextTestRoot(dir);
    const QString file = QDir(root).filePath(QStringLiteral("alpha.txt"));

    LaunchCall call;
    bool launched = false;
    bool chooserCalled = false;
    setMimeQueryForTests({});
    setExecutableChooserForTests([&] { chooserCalled = true; return QString(); });
    setLaunchHookForTests([&](const QString &program, const QStringList &args, const QString &cwd) {
        call = {program, args, cwd};
        launched = true;
        return true;
    });
    const auto resetMime = qScopeGuard([] { clearMimeQueryForTestsForTests(); });
    const auto resetChooser = qScopeGuard([] { setExecutableChooserForTests({}); });
    const auto resetLaunch = qScopeGuard([] { setLaunchHookForTests({}); });

    FileTab tab(root);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    const QModelIndex row = findRowNamed(view, QFileInfo(file).fileName());
    QVERIFY(row.isValid());

    runMenuAction(QStringList{QStringLiteral("Abrir com…"), QStringLiteral("Escolher executável…")});
    openContextMenu(view, row);

    QVERIFY(chooserCalled);
    QVERIFY2(!launched, "cancelar o escolhedor não deve iniciar launch");
    QVERIFY(call.program.isEmpty());
}

void FileTabTest::executableChooserLaunchSurvivesTabClose()
{
    if (!QFileInfo::exists(QStringLiteral("/proc")))
        QSKIP("sem /proc não é possível observar o processo lançado");

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = contextTestRoot(dir);
    const QString file = QDir(root).filePath(QStringLiteral("alpha.txt"));
    const QString script = QDir(dir.path()).filePath(QStringLiteral("app.sh"));
    const QString pidFile = QDir(dir.path()).filePath(QStringLiteral("pid"));
    {
        QFile f(script);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QStringLiteral("#!/bin/sh\nprintf '%s\\n' \"$$\" > \"%1\"\nexec sleep 30\n")
                    .arg(pidFile).toUtf8());
    }
    QVERIFY(QFile::setPermissions(script, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner
                                   | QFile::ReadGroup | QFile::ExeGroup | QFile::ReadOther | QFile::ExeOther));

    QString pid;
    const auto killApp = qScopeGuard([&pid] {
        if (pid.isEmpty())
            return;
        QProcess::execute(QStringLiteral("kill"), QStringList{QStringLiteral("-TERM"), pid});
    });

    setMimeQueryForTests({});
    setExecutableChooserForTests([script] { return script; });
    setLaunchHookForTests({});
    const auto resetMime = qScopeGuard([] { clearMimeQueryForTestsForTests(); });
    const auto resetChooser = qScopeGuard([] { setExecutableChooserForTests({}); });
    const auto resetLaunch = qScopeGuard([] { setLaunchHookForTests({}); });

    auto tab = std::make_unique<FileTab>(root);
    tab->show();
    QVERIFY(QTest::qWaitForWindowExposed(tab.get()));
    auto *view = tab->findChild<QTreeView *>();
    QVERIFY(view);
    const QModelIndex row = findRowNamed(view, QFileInfo(file).fileName());
    QVERIFY(row.isValid());

    runMenuAction(QStringList{QStringLiteral("Abrir com…"), QStringLiteral("Escolher executável…")});
    openContextMenu(view, row);

    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(pidFile), 3000);
    {
        QFile f(pidFile);
        QVERIFY(f.open(QIODevice::ReadOnly));
        pid = QString::fromUtf8(f.readAll()).trimmed();
    }
    QVERIFY(!pid.isEmpty());
    // /proc/<pid> também existe para zombies; o estado em /proc/<pid>/stat decide.
    const auto alive = [](const QString &p) {
        const QString base = QStringLiteral("/proc/") + p;
        if (!QFileInfo::exists(base))
            return false;
        QFile f(base + QStringLiteral("/stat"));
        if (!f.open(QIODevice::ReadOnly))
            return false;
        const QByteArray stat = f.readAll();
        const int close = stat.lastIndexOf(')');
        if (close < 0 || close + 2 >= stat.size())
            return false;
        return stat.at(close + 2) != 'Z';
    };
    QVERIFY2(alive(pid), qPrintable(QStringLiteral("processo %1 não iniciou").arg(pid)));

    tab.reset();
    qApp->processEvents();
    QTest::qWait(100);

    QVERIFY2(alive(pid),
             qPrintable(QStringLiteral("processo %1 ausente ou zombie após fechar a aba").arg(pid)));
}

void FileTabTest::openWithWithoutAssociationsOffersChooser()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = contextTestRoot(dir);

    setMimeQueryForTests({});
    setExecutableChooserForTests([] { return QString(); });
    const auto resetMime = qScopeGuard([] { clearMimeQueryForTestsForTests(); });
    const auto resetChooser = qScopeGuard([] { setExecutableChooserForTests({}); });

    QStringList labels;
    setContextMenuHookForTests([&labels](QMenu *menu, const QStringList &) {
        QAction *openWith = actionNamed(menu, QStringLiteral("Abrir com…"));
        labels = openWith && openWith->menu() ? collectMenuLabels(openWith->menu()) : QStringList();
        QTimer::singleShot(0, [] { closePopups(); });
    });
    const auto resetContext = qScopeGuard([] { setContextMenuHookForTests({}); });

    FileTab tab(root);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    const QModelIndex row = findRowNamed(view, QStringLiteral("alpha.txt"));
    QVERIFY(row.isValid());

    openContextMenu(view, row);

    QCOMPARE(labels, QStringList{QStringLiteral("Escolher executável…")});
}

void FileTabTest::orphanDesktopApplicationReportsStatus()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = contextTestRoot(dir);

    setMimeQueryForTests({QStringLiteral("fantasma-inexistente.desktop")});
    const auto resetMime = qScopeGuard([] { clearMimeQueryForTestsForTests(); });

    FileTab tab(root);
    QSignalSpy spy(&tab, &FileTab::statusMessage);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    const QModelIndex row = findRowNamed(view, QStringLiteral("alpha.txt"));
    QVERIFY(row.isValid());

    runMenuAction(QStringList{QStringLiteral("Abrir com…"),
                              QStringLiteral("fantasma-inexistente.desktop")});
    openContextMenu(view, row);

    const auto reported = [&spy] {
        for (int i = 0; i < spy.count(); ++i)
            if (spy.at(i).value(0).toString() == QStringLiteral("Aplicativo não encontrado"))
                return true;
        return false;
    };
    QTRY_VERIFY_WITH_TIMEOUT(reported(), 3000);
}

void FileTabTest::terminalUsesTargetDirectory()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString bin = QDir(dir.path()).filePath(QStringLiteral("bin"));
    const QString terminal = fakeTerminal(bin, QStringLiteral("foot"));
    QVERIFY2(!terminal.isEmpty(), "terminal falso deve estar executável");
    const QByteArray oldPath = qgetenv("PATH");
    qputenv("PATH", QDir(bin).absolutePath().toUtf8());
    const auto restorePath = qScopeGuard([oldPath] { qputenv("PATH", oldPath); });

    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    const QString sub = QDir(root).filePath(QStringLiteral("sub"));
    QVERIFY(QDir().mkpath(sub));

    LaunchCall call;
    bool called = false;
    setLaunchHookForTests([&](const QString &program, const QStringList &args, const QString &cwd) {
        call = {program, args, cwd};
        called = true;
        return true;
    });
    const auto resetLaunch = qScopeGuard([] { setLaunchHookForTests({}); });

    FileTab tab(root);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(findRowNamed(view, QStringLiteral("sub")).isValid(), 3000);
    const QModelIndex row = findRowNamed(view, QStringLiteral("sub"));
    QVERIFY(row.isValid());

    runMenuAction(QStringList{QStringLiteral("Abrir terminal nesta pasta")});
    openContextMenu(view, row);

    QTRY_VERIFY_WITH_TIMEOUT(called, 3000);
    QCOMPARE(call.program, QFileInfo(terminal).absoluteFilePath());
    QVERIFY2(call.args.isEmpty(), qPrintable(QStringLiteral("args: %1").arg(call.args.join(QLatin1Char(' ')))));
    QCOMPARE(call.cwd, sub);
}

void FileTabTest::emptyAreaTerminalUsesCurrentDirectory()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString bin = QDir(dir.path()).filePath(QStringLiteral("bin"));
    const QString terminal = fakeTerminal(bin, QStringLiteral("foot"));
    QVERIFY2(!terminal.isEmpty(), "terminal falso deve estar executável");
    const QByteArray oldPath = qgetenv("PATH");
    qputenv("PATH", QDir(bin).absolutePath().toUtf8());
    const auto restorePath = qScopeGuard([oldPath] { qputenv("PATH", oldPath); });

    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));

    LaunchCall call;
    bool called = false;
    setLaunchHookForTests([&](const QString &program, const QStringList &args, const QString &cwd) {
        call = {program, args, cwd};
        called = true;
        return true;
    });
    const auto resetLaunch = qScopeGuard([] { setLaunchHookForTests({}); });

    FileTab tab(root);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QVERIFY2(!view->indexAt(QPoint(5, 400)).isValid(), "o ponto do menu deve estar na área vazia");

    runMenuAction(QStringList{QStringLiteral("Abrir terminal aqui")});
    openContextMenu(view);

    QTRY_VERIFY_WITH_TIMEOUT(called, 3000);
    QCOMPARE(call.program, QFileInfo(terminal).absoluteFilePath());
    QVERIFY2(call.args.isEmpty(), qPrintable(QStringLiteral("args: %1").arg(call.args.join(QLatin1Char(' ')))));
    QCOMPARE(call.cwd, root);
}

void FileTabTest::missingTerminalReportsStatus()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString bin = QDir(dir.path()).filePath(QStringLiteral("bin-empty"));
    QVERIFY(QDir().mkpath(bin));
    const QByteArray oldPath = qgetenv("PATH");
    qputenv("PATH", bin.toUtf8());
    const auto restorePath = qScopeGuard([oldPath] { qputenv("PATH", oldPath); });
    setLaunchHookForTests({});

    const QString root = contextTestRoot(dir);
    FileTab tab(root);
    QSignalSpy spy(&tab, &FileTab::statusMessage);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QVERIFY2(!view->indexAt(QPoint(5, 400)).isValid(), "o ponto do menu deve estar na área vazia");

    runMenuAction(QStringList{QStringLiteral("Abrir terminal aqui")});
    openContextMenu(view);

    const auto reported = [&spy] {
        for (int i = 0; i < spy.count(); ++i)
            if (spy.at(i).value(0).toString() == QStringLiteral("Nenhum terminal disponível"))
                return true;
        return false;
    };
    QTRY_VERIFY_WITH_TIMEOUT(reported(), 3000);
}

void FileTabTest::propertiesOfCurrentFolder()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    const QString sub = QDir(root).filePath(QStringLiteral("pasta-de-testes"));
    QVERIFY(QDir().mkpath(sub));

    FileTab tab(root);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(findRowNamed(view, QStringLiteral("pasta-de-testes")).isValid(), 3000);
    QVERIFY(tab.goTo(sub));

    QPointer<PropertiesDialog> dialog;
    setPropertiesDialogHookForTests([&dialog](PropertiesDialog *d) { dialog = d; });
    const auto reset = qScopeGuard([] { setPropertiesDialogHookForTests({}); });

    runMenuAction(QStringList{QStringLiteral("Propriedades da pasta")});
    openContextMenu(view);

    QVERIFY2(dialog, "a ação Propriedades da pasta deve abrir o diálogo");
    QCOMPARE(dialog->path(), QDir::cleanPath(sub));
    QVERIFY2(dialog->windowTitle().contains(QStringLiteral("pasta-de-testes")),
             qPrintable(dialog->windowTitle()));
    dialog->close();
}

void FileTabTest::refreshRereadsWithoutWatcherAndKeepsHistory()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    const QString sub = QDir(root).filePath(QStringLiteral("sub"));
    QVERIFY(QDir().mkpath(sub));

    FileTab tab(root);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    QVERIFY(tab.goTo(root));
    QVERIFY(tab.goTo(sub, true));

    auto *tree = tab.findChild<QTreeView *>();
    QVERIFY(tree);
    QListView *icons = nullptr;
    for (QListView *candidate : tab.findChildren<QListView *>())
        if (candidate->objectName() == QStringLiteral("fileIcons")) { icons = candidate; break; }
    QVERIFY(icons);
    QTRY_VERIFY_WITH_TIMEOUT(tree->rootIndex().isValid(), 3000);

    const auto iconHas = [icons](const QString &name) {
        QAbstractItemModel *m = icons->model();
        const QModelIndex rootIdx = icons->rootIndex();
        for (int r = 0; r < m->rowCount(rootIdx); ++r)
            if (m->data(m->index(r, 0, rootIdx), Qt::DisplayRole).toString() == name)
                return true;
        return false;
    };

    // setRootPath(QString()) desliga o watcher, mas marca o nó de sub como sujo:
    // a visão faz fetchMore no evento seguinte e reinstala o watcher. Drenamos
    // esse fetch enquanto o diretório ainda está intacto e só então desligamos
    // os watchers de vez. Assim a alteração no FS não chega sozinha à visão.
    const auto freezeWatcher = [&](QFileSystemModel *m) -> bool {
        m->setRootPath(QString());
        const QModelIndex subIdx = m->index(sub);
        if (!subIdx.isValid())
            return false;
        bool listed = false;
        const QMetaObject::Connection conn = connect(m, &QFileSystemModel::directoryLoaded, &tab,
                                                     [&](const QString &dir) { if (dir == sub) listed = true; });
        m->fetchMore(subIdx);
        QElapsedTimer timer;
        timer.start();
        while (!listed && timer.elapsed() < 3000)
            QTest::qWait(10);
        disconnect(conn);
        if (!listed)
            return false;
        m->setOption(QFileSystemModel::DontWatchForChanges, true);
        return true;
    };

    auto *model = tab.findChild<QFileSystemModel *>();
    QVERIFY(model);
    QVERIFY2(freezeWatcher(model), "o watcher da pasta precisa ser desligado antes da alteração no FS");

    const QString created = QDir(sub).filePath(QStringLiteral("novo.txt"));
    {
        QFile f(created);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("conteudo\n");
    }
    QTest::qWait(250);
    QVERIFY2(!findRowNamed(tree, QStringLiteral("novo.txt")).isValid(),
             "sem Atualizar o arquivo novo não deve aparecer na lista detalhada");
    QVERIFY2(!iconHas(QStringLiteral("novo.txt")),
             "sem Atualizar o arquivo novo não deve aparecer na grade");

    runMenuAction(QStringList{QStringLiteral("Atualizar")});
    openContextMenu(tree);

    QTRY_VERIFY_WITH_TIMEOUT(findRowNamed(tree, QStringLiteral("novo.txt")).isValid(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(iconHas(QStringLiteral("novo.txt")), 3000);
    QCOMPARE(tab.currentPath(), QDir::cleanPath(sub));
    QVERIFY(tab.canGoBack());
    tab.back();
    QCOMPARE(tab.currentPath(), QDir::cleanPath(root));

    // Sentido inverso: remove o arquivo com o watcher do modelo atual desligado.
    tab.forward();
    QCOMPARE(tab.currentPath(), QDir::cleanPath(sub));
    auto *proxy = qobject_cast<ThumbnailProxy *>(tree->model());
    QVERIFY(proxy);
    auto *currentModel = qobject_cast<QFileSystemModel *>(proxy->sourceModel());
    QVERIFY(currentModel);
    QVERIFY2(freezeWatcher(currentModel), "o novo modelo também precisa ter o watcher desligado");
    QVERIFY(QFile::remove(created));
    QTest::qWait(250);
    QVERIFY2(findRowNamed(tree, QStringLiteral("novo.txt")).isValid(),
             "sem Atualizar o arquivo removido ainda deve constar na lista detalhada");
    QVERIFY2(iconHas(QStringLiteral("novo.txt")),
             "sem Atualizar o arquivo removido ainda deve constar na grade");

    runMenuAction(QStringList{QStringLiteral("Atualizar")});
    openContextMenu(tree);

    QTRY_VERIFY_WITH_TIMEOUT(!findRowNamed(tree, QStringLiteral("novo.txt")).isValid(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(!iconHas(QStringLiteral("novo.txt")), 3000);
    QCOMPARE(tab.currentPath(), QDir::cleanPath(sub));
    QVERIFY(tab.canGoBack());
}

void FileTabTest::sortSurvivesRefreshInBothViews()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    for (const QString &name : { QStringLiteral("a.txt"), QStringLiteral("b.txt"),
                                 QStringLiteral("c.txt") }) {
        QFile f(QDir(dir.path()).filePath(name));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(name.toUtf8());
    }

    FileTab tab(dir.path());
    QSignalSpy spy(&tab, &FileTab::sortChanged);

    auto *tree = tab.findChild<QTreeView *>();
    QVERIFY(tree);
    QListView *icons = nullptr;
    for (QListView *candidate : tab.findChildren<QListView *>())
        if (candidate->objectName() == QStringLiteral("fileIcons")) { icons = candidate; break; }
    QVERIFY(icons);

    // Cada visão é lida por conta própria e comparada com o literal: as duas
    // compartilham o modelo, então compará-las entre si não provaria nada.
    const auto rowNames = [](QAbstractItemView *view) {
        QStringList out;
        QAbstractItemModel *m = view->model();
        const QModelIndex root = view->rootIndex();
        for (int r = 0; r < m->rowCount(root); ++r)
            out << m->data(m->index(r, 0, root), Qt::DisplayRole).toString();
        return out;
    };
    auto treeOrder = [rowNames, tree] { return rowNames(tree); };
    auto iconOrder = [rowNames, icons] { return rowNames(icons); };

    QTRY_VERIFY_WITH_TIMEOUT(treeOrder().size() == 3, 3000);
    QTRY_VERIFY_WITH_TIMEOUT(iconOrder().size() == 3, 3000);

    const QStringList asc { QStringLiteral("a.txt"), QStringLiteral("b.txt"), QStringLiteral("c.txt") };
    const QStringList desc { QStringLiteral("c.txt"), QStringLiteral("b.txt"), QStringLiteral("a.txt") };

    tab.setSort(0, Qt::AscendingOrder);
    QCOMPARE(tab.sortColumn(), 0);
    QCOMPARE(tab.sortOrder(), Qt::AscendingOrder);
    QCOMPARE(treeOrder(), asc);
    QCOMPARE(iconOrder(), asc);

    tab.setSort(0, Qt::DescendingOrder);
    QCOMPARE(tab.sortColumn(), 0);
    QCOMPARE(tab.sortOrder(), Qt::DescendingOrder);
    QCOMPARE(treeOrder(), desc);
    QCOMPARE(iconOrder(), desc);

    QAbstractItemModel *beforeRefresh = tree->model();
    QVERIFY(triggerActionByObjectName(tree, QStringLiteral("refreshAction")));
    QVERIFY2(tree->model() != beforeRefresh,
             "Atualizar não trocou o modelo: a lista pode ter mudado pelo watcher");
    QTRY_VERIFY_WITH_TIMEOUT(treeOrder().size() == 3, 3000);
    QTRY_VERIFY_WITH_TIMEOUT(iconOrder().size() == 3, 3000);
    QCOMPARE(treeOrder(), desc);
    QCOMPARE(iconOrder(), desc);

    QCOMPARE(spy.count(), 2);
    QCOMPARE(spy.at(0).at(0).toInt(), 0);
    QCOMPARE(spy.at(0).at(1).value<Qt::SortOrder>(), Qt::AscendingOrder);
    QCOMPARE(spy.at(1).at(0).toInt(), 0);
    QCOMPARE(spy.at(1).at(1).value<Qt::SortOrder>(), Qt::DescendingOrder);
}

void FileTabTest::gridSelectionUsesTintedSurfaceAndAccentBorder()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    {
        QFile f(QDir(dir.path()).filePath(QStringLiteral("legenda.txt")));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("1234567890");
    }

    FileTab tab(dir.path());
    tab.setGridLegends(true, false);

    QListView *icons = nullptr;
    for (QListView *view : tab.findChildren<QListView *>())
        if (view->objectName() == QStringLiteral("fileIcons"))
            icons = view;
    QVERIFY(icons);
    QTRY_VERIFY_WITH_TIMEOUT(icons->model()->rowCount(icons->rootIndex()) > 0, 3000);
    const QModelIndex index = icons->model()->index(0, 0, icons->rootIndex());
    QVERIFY(index.isValid());
    QVERIFY(!index.siblingAtColumn(1).data(Qt::DisplayRole).toString().isEmpty());

    QAbstractItemDelegate *delegate = icons->itemDelegate();
    QVERIFY(delegate);

    QStyleOptionViewItem option;
    option.initFrom(icons);
    QPalette light = option.palette;
    const QColor accent(20, 60, 120);
    light.setColor(QPalette::Window, Qt::white);
    light.setColor(QPalette::Base, Qt::white);
    light.setColor(QPalette::AlternateBase, QColor(245, 245, 245));
    light.setColor(QPalette::Text, Qt::black);
    light.setColor(QPalette::Highlight, accent);
    option.palette = light;
    option.state |= QStyle::State_Selected;
    option.rect = QRect(0, 0, 320, 80);

    QPixmap shot(option.rect.size());
    shot.fill(QColor(Qt::white));
    QPainter painter(&shot);
    delegate->paint(&painter, option, index);
    painter.end();

    const QImage image = shot.toImage();
    const int legendTop = option.rect.bottom() + 1 - QFontMetrics(option.font).height();
    QCOMPARE(image.pixelColor(option.rect.center().x(), legendTop + 2), QColor(200, 208, 220));
    QCOMPARE(image.pixelColor(option.rect.center().x(), 4), accent);
    QCOMPARE(image.pixelColor(0, 0), QColor(Qt::white));
}

void FileTabTest::gridLegendToggleWithoutHeightChangeRequestsRepaint()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    {
        QFile f(QDir(dir.path()).filePath(QStringLiteral("legenda.txt")));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.close();
    }

    FileTab tab(dir.path());
    tab.setGridLegends(true, false);
    tab.setIconMode(true);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));

    QListView *icons = nullptr;
    for (QListView *view : tab.findChildren<QListView *>())
        if (view->objectName() == QStringLiteral("fileIcons"))
            icons = view;
    QVERIFY(icons);
    QTRY_VERIFY_WITH_TIMEOUT(icons->model()->rowCount(icons->rootIndex()) > 0, 3000);
    QVERIFY(tab.gridSize() && !tab.gridDate());
    const int gridHeight = icons->gridSize().height();
    QVERIFY(gridHeight > 0);

    RepaintCounter counter;
    icons->viewport()->installEventFilter(&counter);
    const auto removeFilter = qScopeGuard([&] { icons->viewport()->removeEventFilter(&counter); });
    QApplication::processEvents();
    counter.count = 0;

    tab.setGridLegends(false, true);
    QVERIFY(!tab.gridSize() && tab.gridDate());
    QCOMPARE(icons->gridSize().height(), gridHeight); // mesma altura: setGridSize não muda nada
    QApplication::processEvents();
    QVERIFY2(counter.count > 0,
             "trocar tamanho por data sem mudar a altura não gerou repaint da legenda");
}

void FileTabTest::sortRejectsInvalidColumnsWithoutChangingState()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    FileTab tab(dir.path());
    QSignalSpy spy(&tab, &FileTab::sortChanged);

    for (int column : {-1, 4}) {
        tab.setSort(column, Qt::DescendingOrder);
        QCOMPARE(tab.sortColumn(), 0);
        QCOMPARE(tab.sortOrder(), Qt::AscendingOrder);
        QCOMPARE(spy.count(), 0);
    }

    tab.setSort(3, Qt::DescendingOrder);
    QCOMPARE(tab.sortColumn(), 3);
    QCOMPARE(spy.count(), 1);
}

void FileTabTest::mimeHookResetRestoresAsyncQueries()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    // Sema um id obsoleto e confirma que o reset devolve as consultas reais.
    setMimeQueryForTests({QStringLiteral("stale.desktop")});
    clearMimeQueryForTestsForTests();

    const QString apps = QDir(dir.path()).filePath(QStringLiteral("applications"));
    const QString bin = QDir(dir.path()).filePath(QStringLiteral("bin"));
    QVERIFY(QDir().mkpath(apps));
    QVERIFY(QDir().mkpath(bin));

    const QString desktop = writeDesktopFile(QDir(apps).filePath(QStringLiteral("real.editor.desktop")),
                                             QStringLiteral("Editor Real"),
                                             QStringLiteral("/bin/true %f"));
    QVERIFY(!desktop.isEmpty());

    {
        QFile xdg(QDir(bin).filePath(QStringLiteral("xdg-mime")));
        QVERIFY(xdg.open(QIODevice::WriteOnly));
        xdg.write("#!/bin/sh\nprintf 'real.editor.desktop\\n'\n");
    }
    {
        QFile gio(QDir(bin).filePath(QStringLiteral("gio")));
        QVERIFY(gio.open(QIODevice::WriteOnly));
        gio.write("#!/bin/sh\nprintf 'Registered applications:\\n\\treal.editor.desktop\\n"
                  "Recommended applications:\\n'\n");
    }
    for (const QString &name : { QStringLiteral("xdg-mime"), QStringLiteral("gio") }) {
        const QString script = QDir(bin).filePath(name);
        QVERIFY(QFile::setPermissions(script, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner
                                      | QFile::ReadGroup | QFile::ExeGroup | QFile::ReadOther | QFile::ExeOther));
    }

    const QByteArray oldPath = qgetenv("PATH");
    qputenv("PATH", bin.toUtf8() + QByteArray(":") + oldPath);
    const auto restorePath = qScopeGuard([oldPath] { qputenv("PATH", oldPath); });
    const QByteArray oldXdg = qgetenv("XDG_DATA_HOME");
    qputenv("XDG_DATA_HOME", QDir(dir.path()).absolutePath().toUtf8());
    const auto restoreXdg = qScopeGuard([oldXdg] { qputenv("XDG_DATA_HOME", oldXdg); });

    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));
    const QString file = QDir(root).filePath(QStringLiteral("consulta real.txt"));
    { QFile f(file); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("conteúdo\n"); }

    FileTab tab(root);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    const QModelIndex row = findRowNamed(view, QFileInfo(file).fileName());
    QVERIFY(row.isValid());

    QStringList labels;
    bool done = false;
    setContextMenuHookForTests([&labels, &done](QMenu *menu, const QStringList &) {
        const QPointer<QMenu> popup = menu;
        auto checks = std::make_shared<int>(0);
        for (int i = 1; i <= 100; ++i) {
            QTimer::singleShot(i * 20, popup.data(), [popup, &labels, &done, checks] {
                if (done || !popup)
                    return;
                if (++(*checks) >= 100) {
                    done = true;
                    QTimer::singleShot(0, popup.data(), [] { closePopups(); });
                    return;
                }
                QAction *openWith = actionNamed(popup.data(), QStringLiteral("Abrir com…"));
                if (!openWith || !openWith->menu())
                    return;
                if (actionNamed(openWith->menu(), QStringLiteral("Editor Real"))) {
                    labels = collectMenuLabels(openWith->menu());
                    done = true;
                    QTimer::singleShot(0, popup.data(), [] { closePopups(); });
                }
            });
        }
    });
    const auto resetContext = qScopeGuard([] { setContextMenuHookForTests({}); });

    openContextMenu(view, row);

    QVERIFY2(done, "as consultas assíncronas devem terminar enquanto o menu está aberto");
    QVERIFY2(labels.contains(QStringLiteral("Editor Real")),
             qPrintable(QStringLiteral("roteiros: %1").arg(labels.join(QLatin1String(" | ")))));
    QVERIFY(labels.contains(QStringLiteral("Escolher executável…")));
}

void FileTabTest::extractionFailureDoesNotPublishFolder()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));
    const QString archive = QDir(root).filePath(QStringLiteral("arquivo.zip"));
    { QFile f(archive); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("fake"); }

    const QString bin = QDir(dir.path()).filePath(QStringLiteral("bin"));
    installFakeBsdtar(bin, QStringLiteral("fail"));
    const QByteArray oldPath = qgetenv("PATH");
    qputenv("PATH", bin.toUtf8() + QByteArray(":") + oldPath);
    QScopeGuard restorePath([oldPath] { qputenv("PATH", oldPath); });

    QString status;
    FileTab tab(root);
    QObject::connect(&tab, &FileTab::statusMessage, &tab, [&status](const QString &s) { status = s; });
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(findRowNamed(view, QStringLiteral("arquivo.zip")).isValid(), 3000);

    triggerOnRow(view, findRowNamed(view, QStringLiteral("arquivo.zip")), QStringLiteral("Extrair em pasta própria"));
    QTRY_VERIFY_WITH_TIMEOUT(status.startsWith(QStringLiteral("Falhou:")), 5000);
    QVERIFY2(!QFileInfo::exists(QDir(root).filePath(QStringLiteral("arquivo"))),
             "falha não deve publicar a pasta final");
    QVERIFY2(scratchDirs(root).isEmpty(), "falha deve remover o temporário");
}

void FileTabTest::compressRejectsIncompatibleSuffix()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));
    QFile alpha(QDir(root).filePath(QStringLiteral("alpha.txt")));
    QVERIFY(alpha.open(QIODevice::WriteOnly));
    alpha.write("alpha\n");
    alpha.close();

    const QString bin = QDir(dir.path()).filePath(QStringLiteral("bin"));
    installFakeBsdtar(bin, QStringLiteral("ok"));
    const QByteArray oldPath = qgetenv("PATH");
    qputenv("PATH", bin.toUtf8() + QByteArray(":") + oldPath);
    QScopeGuard restorePath([oldPath] { qputenv("PATH", oldPath); });
    const QString argsLog = QDir(dir.path()).filePath(QStringLiteral("args.log"));
    QFile log(argsLog);
    QVERIFY(log.open(QIODevice::WriteOnly));
    log.close();
    const auto restoreLog = setTestEnv("FM_FAKE_ARGS_LOG", argsLog.toUtf8());

    QString status;
    FileTab tab(root);
    QObject::connect(&tab, &FileTab::statusMessage, &tab, [&status](const QString &s) { status = s; });
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(findRowNamed(view, QStringLiteral("alpha.txt")).isValid(), 3000);

    runMenuAction(QStringList{ QStringLiteral("Compactar…") }, {}, [] {
        QInputDialog *dialog = nullptr;
        for (QWidget *widget : qApp->topLevelWidgets())
            if ((dialog = qobject_cast<QInputDialog *>(widget)))
                break;
        if (!dialog) {
            qWarning("QInputDialog de formato não encontrado");
            return;
        }
        auto *combo = dialog->findChild<QComboBox *>();
        if (!combo) {
            qWarning("QComboBox de formato não encontrado");
            return;
        }
        combo->setCurrentText(QStringLiteral("zip"));
        dialog->accept();
        QTimer::singleShot(0, [] { acceptName(QStringLiteral("pacote.tar.zst")); });
    });
    openContextMenu(view, findRowNamed(view, QStringLiteral("alpha.txt")));

    QVERIFY(tab.findChildren<QProgressDialog *>().isEmpty());
    QVERIFY(!QFileInfo::exists(QDir(root).filePath(QStringLiteral("pacote.tar.zst"))));
    QVERIFY(status.contains(QStringLiteral("deve terminar em .zip")));
    QCOMPARE(fileContents(argsLog), QByteArray());
}

void FileTabTest::compressPassesLeadingDashAfterDoubleDash()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));
    QFile source(QDir(root).filePath(QStringLiteral("-inicio.txt")));
    QVERIFY(source.open(QIODevice::WriteOnly));
    source.write("inicio\n");
    source.close();

    const QString bin = QDir(dir.path()).filePath(QStringLiteral("bin"));
    installFakeBsdtar(bin, QStringLiteral("ok"));
    const QByteArray oldPath = qgetenv("PATH");
    qputenv("PATH", bin.toUtf8() + QByteArray(":") + oldPath);
    QScopeGuard restorePath([oldPath] { qputenv("PATH", oldPath); });
    const QString argsLog = QDir(dir.path()).filePath(QStringLiteral("args.log"));
    const auto restoreLog = setTestEnv("FM_FAKE_ARGS_LOG", argsLog.toUtf8());

    FileTab tab(root);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(findRowNamed(view, QStringLiteral("-inicio.txt")).isValid(), 3000);

    runMenuAction(QStringList{ QStringLiteral("Compactar…") }, {}, [] {
        QInputDialog *dialog = nullptr;
        for (QWidget *widget : qApp->topLevelWidgets())
            if ((dialog = qobject_cast<QInputDialog *>(widget)))
                break;
        if (!dialog) {
            qWarning("QInputDialog de formato não encontrado");
            return;
        }
        auto *combo = dialog->findChild<QComboBox *>();
        if (!combo) {
            qWarning("QComboBox de formato não encontrado");
            return;
        }
        combo->setCurrentText(QStringLiteral("zip"));
        dialog->accept();
        QTimer::singleShot(0, [] { acceptName(QStringLiteral("-inicio.zip")); });
    });
    openContextMenu(view, findRowNamed(view, QStringLiteral("-inicio.txt")));

    QTRY_VERIFY_WITH_TIMEOUT(!fileContents(argsLog).isEmpty(), 3000);
    const QStringList args = QString::fromUtf8(fileContents(argsLog)).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    const int separator = args.indexOf(QStringLiteral("--"));
    QVERIFY(separator >= 0);
    QVERIFY(separator + 1 < args.size());
    QCOMPARE(args.at(separator + 1), QStringLiteral("-inicio.txt"));
}

void FileTabTest::compressSuccessPublishesTemporaryArchive()
{
    QTemporaryDir dir; QVERIFY(dir.isValid());
    const QString root = QDir(dir.path()).filePath("root"); QDir().mkpath(root);
    QFile src(QDir(root).filePath("alpha.txt")); QVERIFY(src.open(QIODevice::WriteOnly)); src.write("alpha\n"); src.close();
    const QString bin = QDir(dir.path()).filePath("bin"); installFakeBsdtar(bin, "later");
    const QByteArray oldPath = qgetenv("PATH"); qputenv("PATH", bin.toUtf8() + ":" + oldPath);
    QScopeGuard restore([oldPath] { qputenv("PATH", oldPath); });
    QString status; FileTab tab(root); QObject::connect(&tab, &FileTab::statusMessage, &tab, [&](const QString &s) { status=s; });
    tab.show(); QVERIFY(QTest::qWaitForWindowExposed(&tab)); auto *view=tab.findChild<QTreeView *>(); QVERIFY(view);
    QTRY_VERIFY(findRowNamed(view,"alpha.txt").isValid()); triggerCompress(view,"alpha.txt","pacote.zip");
    QTRY_COMPARE_WITH_TIMEOUT(tempArchives(root).size(),1,3000);
    QTRY_COMPARE_WITH_TIMEOUT(status,QString("Criado: pacote.zip"),5000);
    const QFileInfo final(QDir(root).filePath("pacote.zip")); QVERIFY(final.isFile()); QVERIFY(!final.isSymLink()); QVERIFY(tempArchives(root).isEmpty());
}

void FileTabTest::compressFailureRemovesTemporaryArchive()
{
    QTemporaryDir dir; QVERIFY(dir.isValid()); const QString root=QDir(dir.path()).filePath("root"); QDir().mkpath(root);
    QFile src(QDir(root).filePath("alpha.txt")); QVERIFY(src.open(QIODevice::WriteOnly)); src.write("a"); src.close();
    const QString bin=QDir(dir.path()).filePath("bin"); installFakeBsdtar(bin,"fail"); const QByteArray oldPath=qgetenv("PATH"); qputenv("PATH",bin.toUtf8()+":"+oldPath); QScopeGuard restore([oldPath]{qputenv("PATH",oldPath);});
    QString status; FileTab tab(root); QObject::connect(&tab,&FileTab::statusMessage,&tab,[&](const QString&s){status=s;}); tab.show(); QVERIFY(QTest::qWaitForWindowExposed(&tab)); auto *view=tab.findChild<QTreeView *>(); QVERIFY(view); QTRY_VERIFY(findRowNamed(view,"alpha.txt").isValid()); triggerCompress(view,"alpha.txt","pacote.zip");
    QTRY_VERIFY_WITH_TIMEOUT(status.startsWith("Falhou:"),5000); QVERIFY(!QFileInfo::exists(QDir(root).filePath("pacote.zip"))); QVERIFY(tempArchives(root).isEmpty());
}

void FileTabTest::compressCancelRemovesTemporaryArchive()
{
    QTemporaryDir dir; QVERIFY(dir.isValid()); const QString root=QDir(dir.path()).filePath("root"); QDir().mkpath(root);
    QFile src(QDir(root).filePath("alpha.txt")); QVERIFY(src.open(QIODevice::WriteOnly)); src.write("a"); src.close();
    const QString bin=QDir(dir.path()).filePath("bin"); installFakeBsdtar(bin,"slow"); const QByteArray oldPath=qgetenv("PATH"); qputenv("PATH",bin.toUtf8()+":"+oldPath); QScopeGuard restore([oldPath]{qputenv("PATH",oldPath);});
    QString status; FileTab tab(root); QObject::connect(&tab,&FileTab::statusMessage,&tab,[&](const QString&s){status=s;}); tab.show(); QVERIFY(QTest::qWaitForWindowExposed(&tab)); auto *view=tab.findChild<QTreeView *>(); QVERIFY(view); QTRY_VERIFY(findRowNamed(view,"alpha.txt").isValid()); triggerCompress(view,"alpha.txt","pacote.zip");
    QProgressDialog *dlg=nullptr; QTRY_VERIFY_WITH_TIMEOUT((dlg=tab.findChild<QProgressDialog *>()),3000); QTest::mouseClick(dlg->findChild<QPushButton *>(),Qt::LeftButton);
    QTRY_COMPARE_WITH_TIMEOUT(status,QString("Compactação cancelada"),5000); QVERIFY(!QFileInfo::exists(QDir(root).filePath("pacote.zip"))); QVERIFY(tempArchives(root).isEmpty());
}

void FileTabTest::compressUsesOperationsPanelControllerWithoutDialog()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QDir root(dir.path());
    QFile source(root.filePath(QStringLiteral("alpha.txt")));
    QVERIFY(source.open(QIODevice::WriteOnly));
    source.write("conteúdo");
    source.close();
    const QString bin = root.filePath(QStringLiteral("bin"));
    installFakeBsdtar(bin, QStringLiteral("slow"));
    const auto path = setTestEnv("PATH", bin.toUtf8() + ":" + qgetenv("PATH"));

    FileTab tab(dir.path());
    tab.setOperationsEnabled(true);
    std::function<void()> cancel;
    connect(&tab, &FileTab::archiveStarted, &tab,
            [&](QProcess *, const QString &caption, const std::function<void()> &callback) {
                if (caption.contains(QStringLiteral("pacote.zip")))
                    cancel = callback;
            });
    QSignalSpy finished(&tab, &FileTab::archiveFinished);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY(findRowNamed(view, QStringLiteral("alpha.txt")).isValid());
    triggerCompress(view, QStringLiteral("alpha.txt"), QStringLiteral("pacote.zip"));

    QVERIFY(cancel);
    QVERIFY(!tab.findChild<QProgressDialog *>());
    cancel();
    QTRY_COMPARE(finished.count(), 1);
    QCOMPARE(finished.constFirst().at(1).toString(), QStringLiteral("Compactação cancelada"));
    QVERIFY(tempArchives(dir.path()).isEmpty());
    QVERIFY(!root.exists(QStringLiteral("pacote.zip")));
}

void FileTabTest::compressCollisionBeforeStartPreservesExistingFile()
{
    QTemporaryDir dir; QVERIFY(dir.isValid()); const QString root=QDir(dir.path()).filePath("root"); QDir().mkpath(root);
    QFile src(QDir(root).filePath("alpha.txt")); QVERIFY(src.open(QIODevice::WriteOnly)); src.write("a"); src.close(); const QString final=QDir(root).filePath("pacote.zip"); QFile f(final); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("original\n"); f.close();
    const QString bin=QDir(dir.path()).filePath("bin"); installFakeBsdtar(bin,"ok"); const QByteArray oldPath=qgetenv("PATH"); qputenv("PATH",bin.toUtf8()+":"+oldPath); QScopeGuard restore([oldPath]{qputenv("PATH",oldPath);}); const QString logPath=QDir(dir.path()).filePath("args.log"); const auto logEnv=setTestEnv("FM_FAKE_ARGS_LOG",logPath.toUtf8());
    QString status; FileTab tab(root); QObject::connect(&tab,&FileTab::statusMessage,&tab,[&](const QString&s){status=s;}); tab.show(); QVERIFY(QTest::qWaitForWindowExposed(&tab)); auto *view=tab.findChild<QTreeView *>(); QVERIFY(view); QTRY_VERIFY(findRowNamed(view,"alpha.txt").isValid()); triggerCompress(view,"alpha.txt","pacote.zip");
    QTRY_COMPARE_WITH_TIMEOUT(status,QString("Já existe um arquivo com esse nome. Escolha outro nome."),3000); QCOMPARE(fileContents(final),QByteArray("original\n")); QCOMPARE(fileContents(logPath),QByteArray()); QVERIFY(tempArchives(root).isEmpty());
    const QStringList packages = QDir(root).entryList({QStringLiteral("*.zip")}, QDir::Files);
    QVERIFY2(packages == QStringList{QStringLiteral("pacote.zip")},
             qPrintable(QStringLiteral("a colisão antes de iniciar não pode publicar outro pacote; encontrados: %1")
                            .arg(packages.join(QLatin1String(", ")))));
}

void FileTabTest::compressPublishFailureReportsErrno()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));
    QFile src(QDir(root).filePath(QStringLiteral("alpha.txt")));
    QVERIFY(src.open(QIODevice::WriteOnly));
    src.write("alpha\n");
    src.close();

    const QString bin = QDir(dir.path()).filePath(QStringLiteral("bin"));
    installFakeBsdtar(bin, QStringLiteral("ok"));
    const QByteArray oldPath = qgetenv("PATH");
    qputenv("PATH", bin.toUtf8() + QByteArray(":") + oldPath);
    QScopeGuard restorePath([oldPath] { qputenv("PATH", oldPath); });

    setRenameNoReplaceHookForTests([](const QString &, const QString &, int *errorCode) {
        *errorCode = EACCES;
        return false;
    });
    QScopeGuard clearHook([] { setRenameNoReplaceHookForTests({}); });

    QString status;
    FileTab tab(root);
    QObject::connect(&tab, &FileTab::statusMessage, &tab, [&status](const QString &s) { status = s; });
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(findRowNamed(view, QStringLiteral("alpha.txt")).isValid(), 3000);
    triggerCompress(view, QStringLiteral("alpha.txt"), QStringLiteral("pacote.zip"));

    const QString expected = QStringLiteral("Não foi possível publicar o pacote: ")
                             + QString::fromLocal8Bit(std::strerror(EACCES));
    QTRY_COMPARE_WITH_TIMEOUT(status, expected, 5000);
    QVERIFY2(!QFileInfo::exists(QDir(root).filePath(QStringLiteral("pacote.zip"))),
             "falha de publicação não pode criar o pacote final");
    QVERIFY2(tempArchives(root).isEmpty(), "falha de publicação deve limpar o temporário");
}

void FileTabTest::compressPublishFailureReportsChmodError()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));
    QFile src(QDir(root).filePath(QStringLiteral("alpha.txt")));
    QVERIFY(src.open(QIODevice::WriteOnly));
    src.write("alpha\n");
    src.close();

    const QString bin = QDir(dir.path()).filePath(QStringLiteral("bin"));
    installFakeBsdtar(bin, QStringLiteral("ok"));
    const QByteArray oldPath = qgetenv("PATH");
    qputenv("PATH", bin.toUtf8() + QByteArray(":") + oldPath);
    QScopeGuard restorePath([oldPath] { qputenv("PATH", oldPath); });

    setChmodHookForTests([](const char *, unsigned int) {
        errno = EACCES;
        return -1;
    });
    QScopeGuard clearHook([] { setChmodHookForTests({}); });

    QString status;
    FileTab tab(root);
    QObject::connect(&tab, &FileTab::statusMessage, &tab, [&status](const QString &s) { status = s; });
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(findRowNamed(view, QStringLiteral("alpha.txt")).isValid(), 3000);
    triggerCompress(view, QStringLiteral("alpha.txt"), QStringLiteral("pacote.zip"));

    const QString expected = QStringLiteral("Não foi possível publicar o pacote: ")
                             + QString::fromLocal8Bit(std::strerror(EACCES));
    QTRY_COMPARE_WITH_TIMEOUT(status, expected, 5000);
    QVERIFY2(!QFileInfo::exists(QDir(root).filePath(QStringLiteral("pacote.zip"))),
             "falha de chmod não pode publicar o pacote");
    QVERIFY2(tempArchives(root).isEmpty(), "falha de chmod deve limpar o temporário");
}

void FileTabTest::compressCollisionDuringRunPreservesExistingFile()
{
    QTemporaryDir dir; QVERIFY(dir.isValid()); const QString root=QDir(dir.path()).filePath("root"); QDir().mkpath(root);
    QFile src(QDir(root).filePath("alpha.txt")); QVERIFY(src.open(QIODevice::WriteOnly)); src.write("a"); src.close(); const QString final=QDir(root).filePath("pacote.zip");
    const QString bin=QDir(dir.path()).filePath("bin"); installFakeBsdtar(bin,"race"); const QByteArray oldPath=qgetenv("PATH"); qputenv("PATH",bin.toUtf8()+":"+oldPath); QScopeGuard restore([oldPath]{qputenv("PATH",oldPath);}); const auto destEnv=setTestEnv("FM_FAKE_DEST",final.toUtf8());
    QString status; FileTab tab(root); QObject::connect(&tab,&FileTab::statusMessage,&tab,[&](const QString&s){status=s;}); tab.show(); QVERIFY(QTest::qWaitForWindowExposed(&tab)); auto *view=tab.findChild<QTreeView *>(); QVERIFY(view); QTRY_VERIFY(findRowNamed(view,"alpha.txt").isValid()); triggerCompress(view,"alpha.txt","pacote.zip");
    QTRY_COMPARE_WITH_TIMEOUT(status,QString("Já existe um arquivo com esse nome. Escolha outro nome."),5000); QCOMPARE(fileContents(final),QByteArray("concorrente\n")); QVERIFY(tempArchives(root).isEmpty());
    const QStringList packages = QDir(root).entryList({QStringLiteral("*.zip")}, QDir::Files);
    QVERIFY2(packages == QStringList{QStringLiteral("pacote.zip")},
             qPrintable(QStringLiteral("nenhum pacote com outro nome deve ser publicado; encontrados: %1")
                            .arg(packages.join(QLatin1String(", ")))));
}

void FileTabTest::compressRoundTripsZipAndTarZst_data()
{
    QTest::addColumn<QString>("format");
    QTest::addColumn<QString>("name");
    QTest::newRow("zip") << QStringLiteral("zip") << QStringLiteral("pacote.zip");
    QTest::newRow("tar.zst") << QStringLiteral("tar.zst") << QStringLiteral("pacote.tar.zst");
}

void FileTabTest::compressRoundTripsZipAndTarZst()
{
    QFETCH(QString, format);
    QFETCH(QString, name);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));
    const QByteArray alphaBytes("conteúdo\n");
    const QByteArray dashBytes("hífen\n");
    {
        QFile alpha(QDir(root).filePath(QStringLiteral("alpha.txt")));
        QVERIFY(alpha.open(QIODevice::WriteOnly));
        alpha.write(alphaBytes);
    }
    {
        QFile dash(QDir(root).filePath(QStringLiteral("-inicio.txt")));
        QVERIFY(dash.open(QIODevice::WriteOnly));
        dash.write(dashBytes);
    }

    // Sem fake no PATH: o backend real precisa escrever e ler o formato da linha.
    QString status;
    FileTab tab(root);
    QObject::connect(&tab, &FileTab::statusMessage, &tab, [&status](const QString &s) { status = s; });
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(findRowNamed(view, QStringLiteral("alpha.txt")).isValid(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(findRowNamed(view, QStringLiteral("-inicio.txt")).isValid(), 3000);
    const QModelIndex alphaRow = findRowNamed(view, QStringLiteral("alpha.txt"));
    const QModelIndex dashRow = findRowNamed(view, QStringLiteral("-inicio.txt"));
    view->selectionModel()->select(alphaRow, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    view->selectionModel()->select(dashRow, QItemSelectionModel::Select | QItemSelectionModel::Rows);

    runMenuAction(QStringList{ QStringLiteral("Compactar…") }, {}, [format, name] {
        QInputDialog *dialog = nullptr;
        for (QWidget *widget : qApp->topLevelWidgets())
            if ((dialog = qobject_cast<QInputDialog *>(widget)))
                break;
        auto *combo = dialog ? dialog->findChild<QComboBox *>() : nullptr;
        if (!combo || combo->findText(format) < 0) {
            qWarning("QComboBox de formato não oferece %s", qPrintable(format));
            return;
        }
        combo->setCurrentText(format);
        dialog->accept();
        QTimer::singleShot(0, [name] { acceptName(name); });
    });
    openContextMenu(view, alphaRow);

    QTRY_VERIFY_WITH_TIMEOUT(status.startsWith(QStringLiteral("Criado:"))
                             || status.startsWith(QStringLiteral("Falhou:"))
                             || status.contains(QStringLiteral("Não foi possível"))
                             || status.contains(QStringLiteral("não oferece suporte")), 10000);
    if (status != QStringLiteral("Criado: ") + name) {
        QFAIL(qPrintable(QStringLiteral("backend bsdtar real não concluiu %1 (%2): %3")
                             .arg(format, name, status)));
    }
    const QFileInfo package(QDir(root).filePath(name));
    QVERIFY2(package.isFile() && !package.isSymLink(),
             qPrintable(QStringLiteral("%1 precisa ser arquivo regular").arg(name)));
    const mode_t oldMask = umask(0);
    umask(oldMask);
    const mode_t expectedMode = 0666 & ~oldMask;
    struct stat publishedStat {};
    QCOMPARE(::stat(QFile::encodeName(package.filePath()).constData(), &publishedStat), 0);
    QCOMPARE(publishedStat.st_mode & 0777, expectedMode);
    QVERIFY2(tempArchives(root).isEmpty(), "a publicação não pode deixar temporário");

    QTRY_VERIFY_WITH_TIMEOUT(findRowNamed(view, name).isValid(), 3000);
    triggerOnRow(view, findRowNamed(view, name), QStringLiteral("Extrair em pasta própria"));
    QTRY_VERIFY_WITH_TIMEOUT(status.startsWith(QStringLiteral("Extraído em"))
                             || status.startsWith(QStringLiteral("Falhou:"))
                             || status.contains(QStringLiteral("Não foi possível"))
                             || status.contains(QStringLiteral("não oferece suporte")), 10000);
    if (!status.startsWith(QStringLiteral("Extraído em "))) {
        QFAIL(qPrintable(QStringLiteral("backend bsdtar real não extraiu %1 (%2): %3")
                             .arg(format, name, status)));
    }
    const QString extracted = QDir(root).filePath(QStringLiteral("pacote"));
    QVERIFY2(QFileInfo(extracted).isDir(), "a extração em pasta própria deve publicar a pasta");
    QCOMPARE(fileContents(QDir(extracted).filePath(QStringLiteral("alpha.txt"))), alphaBytes);
    QCOMPARE(fileContents(QDir(extracted).filePath(QStringLiteral("-inicio.txt"))), dashBytes);
}

void FileTabTest::extractionCancelRemovesTemporaryFolder()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));
    const QString archive = QDir(root).filePath(QStringLiteral("arquivo.zip"));
    { QFile f(archive); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("fake"); }

    const QString bin = QDir(dir.path()).filePath(QStringLiteral("bin"));
    installFakeBsdtar(bin, QStringLiteral("slow"));
    const QByteArray oldPath = qgetenv("PATH");
    qputenv("PATH", bin.toUtf8() + QByteArray(":") + oldPath);
    QScopeGuard restorePath([oldPath] { qputenv("PATH", oldPath); });

    QString status;
    FileTab tab(root);
    QObject::connect(&tab, &FileTab::statusMessage, &tab, [&status](const QString &s) { status = s; });
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(findRowNamed(view, QStringLiteral("arquivo.zip")).isValid(), 3000);

    triggerOnRow(view, findRowNamed(view, QStringLiteral("arquivo.zip")), QStringLiteral("Extrair em pasta própria"));
    QProgressDialog *dlg = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT([&] {
        for (QObject *o : tab.findChildren<QObject *>())
            if ((dlg = qobject_cast<QProgressDialog *>(o)))
                return true;
        return false;
    }(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(!scratchDirs(root).isEmpty(), 3000);
    const QString scratch = QDir(root).filePath(scratchDirs(root).first());
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(QDir(scratch).filePath(QStringLiteral("parcial.txt"))), 3000);
    bool clicked = false;
    for (QPushButton *b : dlg->findChildren<QPushButton *>())
        if (b->text() == QStringLiteral("Cancelar")) {
            b->click();
            clicked = true;
        }
    QVERIFY(clicked);
    QTRY_VERIFY_WITH_TIMEOUT(status == QStringLiteral("Extração cancelada"), 5000);
    QVERIFY2(!QFileInfo::exists(QDir(root).filePath(QStringLiteral("arquivo"))),
             "cancelamento não deve publicar a pasta final");
    QVERIFY2(scratchDirs(root).isEmpty(), "cancelamento deve remover o temporário");
}

void FileTabTest::extractionSuccessPublishesFolder()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));
    const QString archive = QDir(root).filePath(QStringLiteral("arquivo.zip"));
    { QFile f(archive); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("fake"); }

    const QString bin = QDir(dir.path()).filePath(QStringLiteral("bin"));
    installFakeBsdtar(bin, QStringLiteral("ok"));
    const QByteArray oldPath = qgetenv("PATH");
    qputenv("PATH", bin.toUtf8() + QByteArray(":") + oldPath);
    QScopeGuard restorePath([oldPath] { qputenv("PATH", oldPath); });

    FileTab tab(root);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(findRowNamed(view, QStringLiteral("arquivo.zip")).isValid(), 3000);

    triggerOnRow(view, findRowNamed(view, QStringLiteral("arquivo.zip")), QStringLiteral("Extrair em pasta própria"));
    const QString published = QDir(root).filePath(QStringLiteral("arquivo/parcial.txt"));
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(published), 5000);
    QFile f(published);
    QVERIFY(f.open(QIODevice::ReadOnly));
    QCOMPARE(f.readAll(), QByteArray("parcial\n"));
    QVERIFY2(scratchDirs(root).isEmpty(), "sucesso não deve deixar temporário");
}

void FileTabTest::extractHereFailureLeavesCurrentFolderUntouched()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));
    const QString archive = QDir(root).filePath(QStringLiteral("arquivo.zip"));
    { QFile f(archive); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("fake"); }

    const QString bin = QDir(dir.path()).filePath(QStringLiteral("bin"));
    installFakeBsdtar(bin, QStringLiteral("fail"));
    const QByteArray oldPath = qgetenv("PATH");
    qputenv("PATH", bin.toUtf8() + QByteArray(":") + oldPath);
    QScopeGuard restorePath([oldPath] { qputenv("PATH", oldPath); });

    QString status;
    FileTab tab(root);
    QObject::connect(&tab, &FileTab::statusMessage, &tab, [&status](const QString &s) { status = s; });
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(findRowNamed(view, QStringLiteral("arquivo.zip")).isValid(), 3000);

    triggerOnRow(view, findRowNamed(view, QStringLiteral("arquivo.zip")), QStringLiteral("Extrair aqui"));
    QTRY_VERIFY_WITH_TIMEOUT(status.startsWith(QStringLiteral("Falhou:")), 5000);
    QVERIFY2(!QFileInfo::exists(QDir(root).filePath(QStringLiteral("parcial.txt"))),
             "falha em Extrair aqui não deve deixar arquivo parcial na pasta atual");
    QVERIFY2(scratchDirs(root).isEmpty(), "falha em Extrair aqui deve remover o temporário");
}

void FileTabTest::extractHerePublishesFiles()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));
    const QString archive = QDir(root).filePath(QStringLiteral("arquivo.zip"));
    { QFile f(archive); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("fake"); }

    const QString bin = QDir(dir.path()).filePath(QStringLiteral("bin"));
    installFakeBsdtar(bin, QStringLiteral("ok"));
    const QByteArray oldPath = qgetenv("PATH");
    qputenv("PATH", bin.toUtf8() + QByteArray(":") + oldPath);
    QScopeGuard restorePath([oldPath] { qputenv("PATH", oldPath); });

    FileTab tab(root);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(findRowNamed(view, QStringLiteral("arquivo.zip")).isValid(), 3000);

    triggerOnRow(view, findRowNamed(view, QStringLiteral("arquivo.zip")), QStringLiteral("Extrair aqui"));
    const QString published = QDir(root).filePath(QStringLiteral("parcial.txt"));
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(published), 5000);
    QFile f(published);
    QVERIFY(f.open(QIODevice::ReadOnly));
    QCOMPARE(f.readAll(), QByteArray("parcial\n"));
    QVERIFY2(scratchDirs(root).isEmpty(), "sucesso em Extrair aqui não deve deixar temporário");
}

void FileTabTest::extractHereRollsBackWhenPublishFails()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));
    const QString archive = QDir(root).filePath(QStringLiteral("arquivo.zip"));
    { QFile f(archive); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("fake"); }
    const QString blocking = QDir(root).filePath(QStringLiteral("b.txt"));
    QVERIFY(QDir().mkpath(blocking));
    { QFile f(QDir(blocking).filePath(QStringLiteral("filho.txt")));
      QVERIFY(f.open(QIODevice::WriteOnly)); f.write("original\n"); }
    QVERIFY(QFile::setPermissions(blocking, QFile::ReadOwner | QFile::ExeOwner | QFile::ReadGroup
                                  | QFile::ExeGroup | QFile::ReadOther | QFile::ExeOther));
    QScopeGuard restorePerms([blocking] {
        QFile::setPermissions(blocking, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner
                              | QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup
                              | QFile::ReadOther | QFile::WriteOther | QFile::ExeOther);
    });

    const QString bin = QDir(dir.path()).filePath(QStringLiteral("bin"));
    installFakeBsdtar(bin, QStringLiteral("two"));
    const QByteArray oldPath = qgetenv("PATH");
    qputenv("PATH", bin.toUtf8() + QByteArray(":") + oldPath);
    QScopeGuard restorePath([oldPath] { qputenv("PATH", oldPath); });

    QString status;
    FileTab tab(root);
    QObject::connect(&tab, &FileTab::statusMessage, &tab, [&status](const QString &s) { status = s; });
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(findRowNamed(view, QStringLiteral("arquivo.zip")).isValid(), 3000);

    triggerOnRow(view, findRowNamed(view, QStringLiteral("arquivo.zip")), QStringLiteral("Extrair aqui"));
    QTRY_VERIFY_WITH_TIMEOUT(status == QStringLiteral("Não foi possível publicar a extração"), 5000);
    QVERIFY2(!QFileInfo::exists(QDir(root).filePath(QStringLiteral("a.txt"))),
             "publicação parcial deve ser desfeita");
    QFile f(QDir(blocking).filePath(QStringLiteral("filho.txt")));
    QVERIFY(f.open(QIODevice::ReadOnly));
    QCOMPARE(f.readAll(), QByteArray("original\n"));
    QVERIFY(scratchDirs(root).isEmpty());
}

void FileTabTest::extractHereUsesOriginalDestination()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    const QString sub = QDir(root).filePath(QStringLiteral("sub"));
    QVERIFY(QDir().mkpath(sub));
    const QString archive = QDir(root).filePath(QStringLiteral("arquivo.zip"));
    { QFile f(archive); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("fake"); }

    const QString bin = QDir(dir.path()).filePath(QStringLiteral("bin"));
    installFakeBsdtar(bin, QStringLiteral("later"));
    const QByteArray oldPath = qgetenv("PATH");
    qputenv("PATH", bin.toUtf8() + QByteArray(":") + oldPath);
    QScopeGuard restorePath([oldPath] { qputenv("PATH", oldPath); });

    FileTab tab(root);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(findRowNamed(view, QStringLiteral("arquivo.zip")).isValid(), 3000);

    triggerOnRow(view, findRowNamed(view, QStringLiteral("arquivo.zip")), QStringLiteral("Extrair aqui"));
    tab.goTo(sub);
    const QString rootFile = QDir(root).filePath(QStringLiteral("parcial.txt"));
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(rootFile), 5000);
    QVERIFY2(!QFileInfo::exists(QDir(sub).filePath(QStringLiteral("parcial.txt"))),
             "a extração deve publicar na pasta de origem, não na pasta atual");
    QVERIFY(scratchDirs(root).isEmpty());
}

void FileTabTest::extractHereCancelRemovesTemporaryFolder()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));
    const QString archive = QDir(root).filePath(QStringLiteral("arquivo.zip"));
    { QFile f(archive); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("fake"); }

    const QString bin = QDir(dir.path()).filePath(QStringLiteral("bin"));
    installFakeBsdtar(bin, QStringLiteral("slow"));
    const QByteArray oldPath = qgetenv("PATH");
    qputenv("PATH", bin.toUtf8() + QByteArray(":") + oldPath);
    QScopeGuard restorePath([oldPath] { qputenv("PATH", oldPath); });

    QString status;
    FileTab tab(root);
    QObject::connect(&tab, &FileTab::statusMessage, &tab, [&status](const QString &s) { status = s; });
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(findRowNamed(view, QStringLiteral("arquivo.zip")).isValid(), 3000);

    triggerOnRow(view, findRowNamed(view, QStringLiteral("arquivo.zip")), QStringLiteral("Extrair aqui"));
    QProgressDialog *dlg = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT([&] {
        for (QObject *o : tab.findChildren<QObject *>())
            if ((dlg = qobject_cast<QProgressDialog *>(o)))
                return true;
        return false;
    }(), 3000);
    bool clicked = false;
    for (QPushButton *b : dlg->findChildren<QPushButton *>())
        if (b->text() == QStringLiteral("Cancelar")) {
            b->click();
            clicked = true;
        }
    QVERIFY(clicked);
    QTRY_VERIFY_WITH_TIMEOUT(status == QStringLiteral("Extração cancelada"), 5000);
    QVERIFY2(!QFileInfo::exists(QDir(root).filePath(QStringLiteral("parcial.txt"))),
             "cancelamento em Extrair aqui não deve publicar arquivo");
    QVERIFY(scratchDirs(root).isEmpty());
}

void FileTabTest::extractHereKeepsBackupWhenRestoreFails()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));
    const QString archive = QDir(root).filePath(QStringLiteral("arquivo.zip"));
    { QFile f(archive); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("fake"); }
    const QString original = QDir(root).filePath(QStringLiteral("a.txt"));
    { QFile f(original); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("original\n"); }
    const QString blocking = QDir(root).filePath(QStringLiteral("b.txt"));
    QVERIFY(QDir().mkpath(blocking));
    { QFile f(QDir(blocking).filePath(QStringLiteral("filho.txt")));
      QVERIFY(f.open(QIODevice::WriteOnly)); f.write("original-b\n"); }
    QVERIFY(QFile::setPermissions(blocking, QFile::ReadOwner | QFile::ExeOwner | QFile::ReadGroup
                                  | QFile::ExeGroup | QFile::ReadOther | QFile::ExeOther));
    QScopeGuard restorePerms([blocking] {
        QFile::setPermissions(blocking, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner
                              | QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup
                              | QFile::ReadOther | QFile::WriteOther | QFile::ExeOther);
    });
    setRestoreBackupHookForTests([](const QString &, const QString &) { return false; });
    QScopeGuard clearHook([] { setRestoreBackupHookForTests({}); });

    const QString bin = QDir(dir.path()).filePath(QStringLiteral("bin"));
    installFakeBsdtar(bin, QStringLiteral("two"));
    const QByteArray oldPath = qgetenv("PATH");
    qputenv("PATH", bin.toUtf8() + QByteArray(":") + oldPath);
    QScopeGuard restorePath([oldPath] { qputenv("PATH", oldPath); });

    QStringList statuses;
    FileTab tab(root);
    QObject::connect(&tab, &FileTab::statusMessage, &tab,
                     [&statuses](const QString &s) { statuses.append(s); });
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(findRowNamed(view, QStringLiteral("arquivo.zip")).isValid(), 3000);
    triggerOnRow(view, findRowNamed(view, QStringLiteral("arquivo.zip")), QStringLiteral("Extrair aqui"));
    QTRY_VERIFY_WITH_TIMEOUT(statuses.contains(
                                 QStringLiteral("Não foi possível restaurar o original; cópia mantida em %1")
                                     .arg(QDir(QDir(root).filePath(
                                                   scratchDirs(root).isEmpty() ? QString() : scratchDirs(root).first()))
                                              .filePath(QStringLiteral(".fm-backup-a.txt")))), 5000);
    QVERIFY2(!QFileInfo::exists(original), "original não restaurado não deve parecer publicado");
    const QStringList scratch = scratchDirs(root);
    QCOMPARE(scratch.size(), 1);
    const QString scratchDir = QDir(root).filePath(scratch.first());
    const QStringList backups = QDir(scratchDir).entryList(QDir::Files | QDir::Hidden, QDir::Name);
    QString backupPath;
    for (const QString &name : backups)
        if (name.startsWith(QStringLiteral(".fm-backup-")))
            backupPath = QDir(scratchDir).filePath(name);
    QVERIFY2(!backupPath.isEmpty(), "backup do original deve ser preservado");
    QFile f(backupPath);
    QVERIFY(f.open(QIODevice::ReadOnly));
    QCOMPARE(f.readAll(), QByteArray("original\n"));
}

void FileTabTest::closingTabStopsExtractionBeforeCleanup()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));
    const QString archive = QDir(root).filePath(QStringLiteral("arquivo.zip"));
    { QFile f(archive); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("fake"); }

    const QString bin = QDir(dir.path()).filePath(QStringLiteral("bin"));
    installFakeBsdtar(bin, QStringLiteral("shortslow"));
    const QByteArray oldPath = qgetenv("PATH");
    qputenv("PATH", bin.toUtf8() + QByteArray(":") + oldPath);
    QScopeGuard restorePath([oldPath] { qputenv("PATH", oldPath); });

    auto *tab = new FileTab(root);
    tab->show();
    QVERIFY(QTest::qWaitForWindowExposed(tab));
    auto *view = tab->findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(findRowNamed(view, QStringLiteral("arquivo.zip")).isValid(), 3000);

    triggerOnRow(view, findRowNamed(view, QStringLiteral("arquivo.zip")), QStringLiteral("Extrair aqui"));
    QTRY_VERIFY_WITH_TIMEOUT(!scratchDirs(root).isEmpty(), 3000);
    QElapsedTimer elapsed;
    elapsed.start();
    delete tab;
    QVERIFY2(elapsed.elapsed() < 2500, "fechar a aba deve interromper o processo, não esperar 3 s");
    QTRY_VERIFY_WITH_TIMEOUT(scratchDirs(root).isEmpty(), 3000);
}

void FileTabTest::closingTabKeepsScratchWhenProcessDoesNotStop()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));
    const QString archive = QDir(root).filePath(QStringLiteral("arquivo.zip"));
    { QFile f(archive); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("fake"); }

    const QString bin = QDir(dir.path()).filePath(QStringLiteral("bin"));
    installFakeBsdtar(bin, QStringLiteral("slow"));
    const QByteArray oldPath = qgetenv("PATH");
    qputenv("PATH", bin.toUtf8() + QByteArray(":") + oldPath);
    QScopeGuard restorePath([oldPath] { qputenv("PATH", oldPath); });

    bool hookCalled = false;
    bool hookSawRunning = false;
    setWaitForProcessHookForTests([&](QProcess *proc, int msecs) -> bool {
        hookCalled = true;
        hookSawRunning = msecs == 2000 && proc->state() != QProcess::NotRunning;
        return false;
    });
    QScopeGuard clearHook([] { setWaitForProcessHookForTests({}); });

    auto *tab = new FileTab(root);
    QString status;
    QObject sink;
    QObject::connect(tab, &FileTab::statusMessage, &sink, [&status](const QString &s) { status = s; });
    tab->show();
    QVERIFY(QTest::qWaitForWindowExposed(tab));
    auto *view = tab->findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(findRowNamed(view, QStringLiteral("arquivo.zip")).isValid(), 3000);
    triggerOnRow(view, findRowNamed(view, QStringLiteral("arquivo.zip")), QStringLiteral("Extrair aqui"));
    QTRY_VERIFY_WITH_TIMEOUT(!scratchDirs(root).isEmpty(), 3000);
    const QString preserved = QDir(root).filePath(scratchDirs(root).constFirst());
    delete tab;
    QVERIFY(hookCalled);
    QVERIFY(hookSawRunning);
    QVERIFY2(!scratchDirs(root).isEmpty(), "processo ativo: o temporário não pode ser removido");
    QVERIFY2(status.contains(QStringLiteral("temporário preservado em ") + preserved),
             qPrintable(QStringLiteral("o status precisa informar a pasta preservada; recebido: %1; esperado conter: %2")
                            .arg(status, preserved)));
}

void FileTabTest::closingTabDuringCompressionSuppressesPublish()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));
    QFile src(QDir(root).filePath(QStringLiteral("alpha.txt")));
    QVERIFY(src.open(QIODevice::WriteOnly));
    src.write("alpha\n");
    src.close();

    const QString bin = QDir(dir.path()).filePath(QStringLiteral("bin"));
    installFakeBsdtar(bin, QStringLiteral("cleanexit"));
    const QByteArray oldPath = qgetenv("PATH");
    qputenv("PATH", bin.toUtf8() + QByteArray(":") + oldPath);
    QScopeGuard restorePath([oldPath] { qputenv("PATH", oldPath); });
    const QString goPath = QDir(dir.path()).filePath(QStringLiteral("go"));
    const auto restoreGo = setTestEnv("FM_FAKE_GO", goPath.toUtf8());

    bool stopHookCalled = false;
    bool goCreated = false;
    setProcessStopHookForTests([&](QProcess *proc) {
        stopHookCalled = true;
        Q_UNUSED(proc)
        QFile go(goPath);
        goCreated = go.open(QIODevice::WriteOnly);
        if (goCreated)
            go.close();
    });
    QScopeGuard clearStopHook([] { setProcessStopHookForTests({}); });

    bool waitHookCalled = false;
    int waitHookMsecs = -1;
    setWaitForProcessHookForTests([&](QProcess *proc, int msecs) -> bool {
        waitHookCalled = true;
        waitHookMsecs = msecs;
        for (int i = 0; i < 5 && proc->state() != QProcess::NotRunning; ++i) {
            proc->waitForFinished(1000);
            QCoreApplication::processEvents();
        }
        return proc->state() == QProcess::NotRunning;
    });
    QScopeGuard clearWaitHook([] { setWaitForProcessHookForTests({}); });

    auto *tab = new FileTab(root);
    tab->show();
    QVERIFY(QTest::qWaitForWindowExposed(tab));
    auto *view = tab->findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(findRowNamed(view, QStringLiteral("alpha.txt")).isValid(), 3000);
    triggerCompress(view, QStringLiteral("alpha.txt"), QStringLiteral("pacote.zip"));
    QTRY_COMPARE_WITH_TIMEOUT(tempArchives(root).size(), 1, 3000);

    delete tab;
    QVERIFY(stopHookCalled);
    QVERIFY(goCreated);
    QVERIFY(waitHookCalled);
    QCOMPARE(waitHookMsecs, 2000);
    QVERIFY2(!QFileInfo::exists(QDir(root).filePath(QStringLiteral("pacote.zip"))),
             "finished de sucesso no fechamento não deve publicar o arquivo");
    QVERIFY2(QDir(root).entryList({QStringLiteral("*.zip")}, QDir::Files).isEmpty(),
             "nenhum pacote com outro nome deve ser publicado");
    QVERIFY2(tempArchives(root).isEmpty(), "temporário deve ser removido após finished cancelado");
}

void FileTabTest::closingTabStopsCompressionBeforeCleanup()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));
    QFile src(QDir(root).filePath(QStringLiteral("alpha.txt")));
    QVERIFY(src.open(QIODevice::WriteOnly));
    src.write("alpha\n");
    src.close();

    const QString bin = QDir(dir.path()).filePath(QStringLiteral("bin"));
    installFakeBsdtar(bin, QStringLiteral("shortslow"));
    const QByteArray oldPath = qgetenv("PATH");
    qputenv("PATH", bin.toUtf8() + QByteArray(":") + oldPath);
    QScopeGuard restorePath([oldPath] { qputenv("PATH", oldPath); });

    auto *tab = new FileTab(root);
    tab->show();
    QVERIFY(QTest::qWaitForWindowExposed(tab));
    auto *view = tab->findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(findRowNamed(view, QStringLiteral("alpha.txt")).isValid(), 3000);
    triggerCompress(view, QStringLiteral("alpha.txt"), QStringLiteral("pacote.zip"));
    QTRY_COMPARE_WITH_TIMEOUT(tempArchives(root).size(), 1, 3000);

    QElapsedTimer elapsed;
    elapsed.start();
    delete tab;
    QVERIFY2(elapsed.elapsed() < 2500, "fechar a aba deve interromper a compactação, não esperar 3 s");
    QTRY_VERIFY_WITH_TIMEOUT(tempArchives(root).isEmpty(), 3000);
}

void FileTabTest::closingTabKeepsTemporaryArchiveWhenProcessDoesNotStop()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));
    QFile src(QDir(root).filePath(QStringLiteral("alpha.txt")));
    QVERIFY(src.open(QIODevice::WriteOnly));
    src.write("alpha\n");
    src.close();

    const QString bin = QDir(dir.path()).filePath(QStringLiteral("bin"));
    installFakeBsdtar(bin, QStringLiteral("slow"));
    const QByteArray oldPath = qgetenv("PATH");
    qputenv("PATH", bin.toUtf8() + QByteArray(":") + oldPath);
    QScopeGuard restorePath([oldPath] { qputenv("PATH", oldPath); });

    bool hookCalled = false;
    bool hookSawRunning = false;
    setWaitForProcessHookForTests([&](QProcess *proc, int msecs) -> bool {
        hookCalled = true;
        hookSawRunning = msecs == 2000 && proc->state() != QProcess::NotRunning;
        return false;
    });
    QScopeGuard clearHook([] { setWaitForProcessHookForTests({}); });

    auto *tab = new FileTab(root);
    QString status;
    QObject sink;
    QObject::connect(tab, &FileTab::statusMessage, &sink, [&status](const QString &s) { status = s; });
    tab->show();
    QVERIFY(QTest::qWaitForWindowExposed(tab));
    auto *view = tab->findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(findRowNamed(view, QStringLiteral("alpha.txt")).isValid(), 3000);
    triggerCompress(view, QStringLiteral("alpha.txt"), QStringLiteral("pacote.zip"));
    QTRY_COMPARE_WITH_TIMEOUT(tempArchives(root).size(), 1, 3000);
    const QString preserved = QDir(root).filePath(tempArchives(root).constFirst());

    delete tab;
    QVERIFY(hookCalled);
    QVERIFY(hookSawRunning);
    QVERIFY2(!tempArchives(root).isEmpty(), "processo ativo: o temporário não pode ser removido");
    QVERIFY2(status.contains(QStringLiteral("temporário preservado em ") + preserved),
             qPrintable(QStringLiteral("o status precisa informar o caminho preservado; recebido: %1; esperado conter: %2")
                            .arg(status, preserved)));
    QVERIFY2(QDir(root).entryList({QStringLiteral("*.zip")}, QDir::Files).isEmpty(),
             "nenhum pacote deve ser publicado quando o processo não parou");
}

void FileTabTest::closingTabAfterCompletedCompressionDoesNotDeleteReusedTemporaryPath()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));
    QFile src(QDir(root).filePath(QStringLiteral("alpha.txt")));
    QVERIFY(src.open(QIODevice::WriteOnly));
    src.write("alpha\n");
    src.close();

    const QString bin = QDir(dir.path()).filePath(QStringLiteral("bin"));
    installFakeBsdtar(bin, QStringLiteral("ok"));
    const QByteArray oldPath = qgetenv("PATH");
    qputenv("PATH", bin.toUtf8() + QByteArray(":") + oldPath);
    QScopeGuard restorePath([oldPath] { qputenv("PATH", oldPath); });

    auto *tab = new FileTab(root);
    tab->show();
    QVERIFY(QTest::qWaitForWindowExposed(tab));
    auto *view = tab->findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(findRowNamed(view, QStringLiteral("alpha.txt")).isValid(), 3000);
    triggerCompress(view, QStringLiteral("alpha.txt"), QStringLiteral("pacote.zip"));
    QTRY_COMPARE_WITH_TIMEOUT(tempArchives(root).size(), 1, 3000);
    const QString tempPath = QDir(root).filePath(tempArchives(root).constFirst());
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(QDir(root).filePath(QStringLiteral("pacote.zip")))
                                  && !QFileInfo::exists(tempPath), 5000);

    QFile reused(tempPath);
    QVERIFY(reused.open(QIODevice::WriteOnly));
    reused.write("sobrevivente\n");
    reused.close();

    delete tab;

    QVERIFY2(QFileInfo::exists(tempPath),
             "fechar a aba não pode apagar arquivo que voltou a ocupar o caminho do temporário");
    QCOMPARE(fileContents(tempPath), QByteArray("sobrevivente\n"));
}

void FileTabTest::closingTabAfterCompletedExtractionDoesNotDeleteReusedScratchPath()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));
    QFile archive(QDir(root).filePath(QStringLiteral("arquivo.zip")));
    QVERIFY(archive.open(QIODevice::WriteOnly));
    archive.write("fake");
    archive.close();

    const QString bin = QDir(dir.path()).filePath(QStringLiteral("bin"));
    installFakeBsdtar(bin, QStringLiteral("ok"));
    const QByteArray oldPath = qgetenv("PATH");
    qputenv("PATH", bin.toUtf8() + QByteArray(":") + oldPath);
    QScopeGuard restorePath([oldPath] { qputenv("PATH", oldPath); });

    auto *tab = new FileTab(root);
    tab->show();
    QVERIFY(QTest::qWaitForWindowExposed(tab));
    auto *view = tab->findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(findRowNamed(view, QStringLiteral("arquivo.zip")).isValid(), 3000);
    triggerOnRow(view, findRowNamed(view, QStringLiteral("arquivo.zip")),
                 QStringLiteral("Extrair em pasta própria"));
    QTRY_COMPARE_WITH_TIMEOUT(scratchDirs(root).size(), 1, 3000);
    const QString scratchPath = QDir(root).filePath(scratchDirs(root).constFirst());
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(QDir(root).filePath(QStringLiteral("arquivo/parcial.txt")))
                                  && !QFileInfo::exists(scratchPath), 5000);

    QVERIFY(QDir().mkpath(QDir(scratchPath).filePath(QStringLiteral("reutilizada"))));
    QFile sentinel(QDir(scratchPath).filePath(QStringLiteral("reutilizada/sentinel.txt")));
    QVERIFY(sentinel.open(QIODevice::WriteOnly));
    sentinel.write("sobrevivente\n");
    sentinel.close();

    delete tab;

    QVERIFY2(QFileInfo::exists(QDir(scratchPath).filePath(QStringLiteral("reutilizada/sentinel.txt"))),
             "fechar a aba não pode apagar diretório que voltou a ocupar o caminho do temporário");
    QCOMPARE(fileContents(QDir(scratchPath).filePath(QStringLiteral("reutilizada/sentinel.txt"))),
             QByteArray("sobrevivente\n"));
}

void FileTabTest::zoomChangesIconAndGridSize()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    FileTab tab(dir.path());
    QListView *icons = nullptr;
    for (QListView *view : tab.findChildren<QListView *>())
        if (view->objectName() == QStringLiteral("fileIcons"))
            icons = view;
    QVERIFY(icons);

    QCOMPARE(tab.zoom(), 100);
    tab.setZoom(150);
    QCOMPARE(tab.zoom(), 150);
    QVERIFY(icons->iconSize().width() > 72);
    QVERIFY(icons->gridSize().width() > icons->iconSize().width());
    QVERIFY(icons->gridSize().width() >= 96);
}

void FileTabTest::gridCellTracksIconWithoutDoubling()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    FileTab tab(dir.path());

    QListView *icons = nullptr;
    for (QListView *view : tab.findChildren<QListView *>())
        if (view->objectName() == QStringLiteral("fileIcons"))
            icons = view;
    QVERIFY(icons);

    for (UiPreset preset : {UiPreset::Compact, UiPreset::Balanced, UiPreset::Advanced}) {
        tab.applyUiPreferences(defaultUiPreferences(preset));
        QCOMPARE(icons->gridSize().width(), 96);
        QVERIFY(icons->gridSize().width() >= icons->iconSize().width());
    }

    tab.applyUiPreferences(defaultUiPreferences(UiPreset::Advanced));
    QCOMPARE(icons->iconSize(), QSize(64, 64));
    tab.setZoom(200);
    QCOMPARE(icons->iconSize(), QSize(128, 128));
    QVERIFY(icons->gridSize().width() >= icons->iconSize().width());
    QVERIFY(icons->gridSize().width() < 2 * 96);
}

void FileTabTest::zoomClampsAndSurvivesModeSwitch()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    FileTab tab(dir.path());

    tab.setZoom(500);
    QCOMPARE(tab.zoom(), 200);
    tab.setZoom(10);
    QCOMPARE(tab.zoom(), 50);

    tab.setZoom(150);
    tab.setIconMode(false);
    tab.setIconMode(true);
    QCOMPARE(tab.zoom(), 150);
}

void FileTabTest::gridLegendsReserveCellHeightAtBothZooms()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString name = QStringLiteral(
        "nome-muito-longo-para-testar-legendas-de-tamanho-e-data.txt");
    {
        QFile f(QDir(dir.path()).filePath(name));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.close();
    }

    FileTab tab(dir.path());
    QVERIFY(!tab.gridSize());
    QVERIFY(!tab.gridDate());

    QListView *icons = nullptr;
    for (QListView *view : tab.findChildren<QListView *>())
        if (view->objectName() == QStringLiteral("fileIcons"))
            icons = view;
    QVERIFY(icons);
    QTRY_VERIFY_WITH_TIMEOUT(icons->model()->rowCount(icons->rootIndex()) > 0, 3000);
    const QModelIndex index = icons->model()->index(0, 0, icons->rootIndex());
    QVERIFY(index.isValid());
    QCOMPARE(index.data(Qt::DisplayRole).toString(), name);

    QStyleOptionViewItem option;
    option.initFrom(icons);
    QStyledItemDelegate baseDelegate;
    const int baseHeight = baseDelegate.sizeHint(option, index).height();
    const int lineHeight = QFontMetrics(option.font).height();
    QVERIFY2(lineHeight > 0, "altura de linha inválida");

    tab.setGridLegends(true, true);
    QVERIFY(tab.gridSize());
    QVERIFY(tab.gridDate());
    QAbstractItemDelegate *delegate = icons->itemDelegate();
    QVERIFY(delegate);

    for (int zoom : {50, 200}) {
        tab.setZoom(zoom);
        QCOMPARE(tab.zoom(), zoom);
        const int hint = delegate->sizeHint(option, index).height();
        QVERIFY2(hint >= baseHeight + 2 * lineHeight,
                 qPrintable(QStringLiteral("zoom %1: sizeHint %2, base %3, linha %4")
                                .arg(zoom).arg(hint).arg(baseHeight).arg(lineHeight)));
        QVERIFY2(icons->gridSize().height() >= hint,
                 qPrintable(QStringLiteral("zoom %1: célula %2 < delegate %3")
                                .arg(zoom).arg(icons->gridSize().height()).arg(hint)));
        const int iconSide = 72 * zoom / 100;
        QCOMPARE(icons->iconSize(), QSize(iconSide, iconSide));
    }
}

void FileTabTest::viewRefinementsAreApplied()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    FileTab tab(dir.path());

    auto *tree = tab.findChild<QTreeView *>();
    QVERIFY(tree);
    QCOMPARE(tree->header()->sectionResizeMode(0), QHeaderView::Stretch);
    QVERIFY(!tree->alternatingRowColors());

    QListView *icons = nullptr;
    for (QListView *view : tab.findChildren<QListView *>())
        if (view->objectName() == QStringLiteral("fileIcons"))
            icons = view;
    QVERIFY(icons);
    QCOMPARE(icons->spacing(), 0); // o delegate insere a margem entre cartões
    auto *places = tab.findChild<QListWidget *>(QStringLiteral("places"));
    QVERIFY(places);
    QVERIFY(places->minimumWidth() >= 190);

    for (int col : {1, 2, 3})
        QVERIFY2(tree->model()->headerData(col, Qt::Horizontal, Qt::TextAlignmentRole).toInt() & Qt::AlignRight,
                 qPrintable(QString("coluna %1 sem alinhamento a direita").arg(col)));
}

void FileTabTest::gridCardUsesItsFullCellForSelection()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString name = QStringLiteral("a.txt");
    QFile file(QDir(dir.path()).filePath(name));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.close();

    FileTab tab(dir.path());
    tab.resize(700, 450);
    tab.setIconMode(true);
    tab.show();
    auto *icons = tab.findChild<QListView *>(QStringLiteral("fileIcons"));
    QVERIFY(icons);
    QTRY_COMPARE(icons->model()->rowCount(icons->rootIndex()), 1);
    const QModelIndex index = icons->model()->index(0, 0, icons->rootIndex());
    QCOMPARE(index.data(Qt::DisplayRole).toString(), name);

    for (int zoom : {50, 100}) {
        tab.setZoom(zoom);
        QTRY_COMPARE(icons->visualRect(index).size(), icons->gridSize());
        const QRect cell = icons->visualRect(index);
        const QPoint nearBottomEdge(cell.right() - 8, cell.bottom() - 8);
        QCOMPARE(icons->indexAt(nearBottomEdge), index);
        icons->clearSelection();
        QTest::mouseClick(icons->viewport(), Qt::LeftButton, Qt::NoModifier, nearBottomEdge);
        QVERIFY(icons->selectionModel()->isSelected(index));
    }

    tab.resize(320, 450);
    QTRY_VERIFY(icons->gridSize().width() <= icons->viewport()->width());
    QCOMPARE(icons->indexAt(icons->visualRect(index).center()), index);
}

void FileTabTest::listSelectionStaysContinuousBetweenColumns()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QFile file(QDir(dir.path()).filePath(QStringLiteral("linha.txt")));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.close();

    FileTab tab(dir.path());
    tab.setStyleSheet(QStringLiteral("QTreeView::item:selected { background: #392919; border-radius: 8px; }"));
    tab.resize(950, 400);
    tab.show();
    auto *tree = tab.findChild<QTreeView *>(QStringLiteral("fileList"));
    QVERIFY(tree);
    QTRY_COMPARE(tree->model()->rowCount(tree->rootIndex()), 1);
    const QModelIndex index = tree->model()->index(0, 0, tree->rootIndex());
    tree->selectionModel()->select(index, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);

    const QRect name = tree->visualRect(index);
    const QRect size = tree->visualRect(index.siblingAtColumn(1));
    QCOMPARE(name.right() + 1, size.left());
    const QImage image = tree->viewport()->grab().toImage();
    QCOMPARE(image.pixelColor(name.right(), name.top() + 2), QColor(QStringLiteral("#392919")));
    QCOMPARE(image.pixelColor(size.left(), size.top() + 2), QColor(QStringLiteral("#392919")));
}

void FileTabTest::folderFilterMatchesFilesAndDirectoriesInBothViews()
{
    QTemporaryDir dir;
    const QDir root(dir.path());
    QVERIFY(dir.isValid());
    QVERIFY(root.mkdir(QStringLiteral("Relatorio antigo")));
    for (const auto &name : {QStringLiteral("Relatorio[1].txt"), QStringLiteral("outro.txt")}) {
        QFile file(root.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
    }

    FileTab tab(dir.path());
    auto *tree = tab.findChild<QTreeView *>(QStringLiteral("fileList"));
    auto *grid = tab.findChild<QListView *>(QStringLiteral("fileIcons"));
    QVERIFY(tree && grid);
    const auto visible = [tree, grid](bool icons) {
        QStringList names;
        const QModelIndex root = tree->rootIndex();
        for (int row = 0; row < tree->model()->rowCount(root); ++row) {
            if (!(icons ? grid->isRowHidden(row) : tree->isRowHidden(row, root)))
                names << tree->model()->index(row, 0, root).data().toString();
        }
        return names;
    };
    QTRY_COMPARE(visible(false).size(), 3);
    tab.setFolderFilter(QStringLiteral("RELATORIO"));
    QCOMPARE(visible(false).size(), 2);
    QCOMPARE(visible(true), visible(false));
    tab.setFolderFilter(QStringLiteral("[1]"));
    QCOMPARE(visible(false), QStringList{QStringLiteral("Relatorio[1].txt")});

    // Operações sobre a seleção devem ignorar itens ocultos pela busca.
    tab.resize(800, 500);
    tab.show();
    tree->selectAll();
    QStringList menuSelection;
    setContextMenuHookForTests([&](QMenu *, const QStringList &paths) {
        menuSelection = paths;
        QTimer::singleShot(0, [] { closePopups(); });
    });
    const auto reset = qScopeGuard([] { setContextMenuHookForTests({}); });
    const QModelIndex match = findRowNamed(tree, QStringLiteral("Relatorio[1].txt"));
    QVERIFY(match.isValid());
    openContextMenu(tree, match);
    QCOMPARE(menuSelection, QStringList{root.filePath(QStringLiteral("Relatorio[1].txt"))});

    tab.refreshModel();
    QTRY_COMPARE(visible(false), QStringList{QStringLiteral("Relatorio[1].txt")});
    QCOMPARE(tab.folderFilter(), QStringLiteral("[1]"));
    QVERIFY(tab.goTo(root.filePath(QStringLiteral("Relatorio antigo"))));
    QVERIFY(tab.folderFilter().isEmpty());
}

void FileTabTest::homeRecentesUsesSharedHistory()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QDir root(dir.path());
    QSettings settings(root.filePath(QStringLiteral("recentes.ini")), QSettings::IniFormat);
    RecentesModel recent(&settings);
    QVector<RecentEntry> entries;
    for (int index = 0; index < 6; ++index)
        entries.append({root.filePath(QStringLiteral("arquivo-%1.txt").arg(index)), dir.path(), index + 1});
    recent.setItems(entries);

    FileTab tab(FileTab::HomeRoute);
    tab.setRecentesModel(&recent);
    auto *preview = tab.findChild<QListWidget *>(QStringLiteral("homeRecentes"));
    QVERIFY(preview);
    QCOMPARE(preview->count(), 5);
    QCOMPARE(preview->item(0)->data(Qt::UserRole).toString(), entries.constFirst().path);
    QVERIFY(preview->item(0)->text().contains(QStringLiteral("indisponível")));
    recent.setItems({});
    QCOMPARE(preview->count(), 0);
}

void FileTabTest::zoomResetRestoresInitialSizes()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    FileTab tab(dir.path());

    auto *tree = tab.findChild<QTreeView *>();
    QVERIFY(tree);
    QListView *icons = nullptr;
    for (QListView *view : tab.findChildren<QListView *>())
        if (view->objectName() == QStringLiteral("fileIcons"))
            icons = view;
    QVERIFY(icons);

    const QSize initialTreeIcon = tree->iconSize();
    const QSize initialGrid = icons->gridSize();
    QVERIFY(!initialGrid.isEmpty());

    tab.setZoom(150);
    QVERIFY(icons->gridSize() != initialGrid);

    tab.setZoom(100);
    QCOMPARE(tree->iconSize(), initialTreeIcon);
    QCOMPARE(icons->gridSize(), initialGrid);
}

void FileTabTest::sizeColumnCellsAreRightAligned()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = QDir(dir.path()).filePath(QStringLiteral("medicao.txt"));
    QFile f(file);
    QVERIFY(f.open(QIODevice::WriteOnly));
    QCOMPARE(f.write("1234567890"), 10);
    f.close();

    FileTab tab(dir.path());
    auto *tree = tab.findChild<QTreeView *>();
    QVERIFY(tree);
    auto *model = tree->model();
    QVERIFY(model);

    const QModelIndex root = tree->rootIndex();
    QVERIFY(root.isValid());
    QModelIndex sizeIndex;
    QTRY_VERIFY_WITH_TIMEOUT([&] {
        for (int row = 0; row < model->rowCount(root); ++row) {
            if (model->index(row, 0, root).data(Qt::DisplayRole).toString() == QStringLiteral("medicao.txt")) {
                sizeIndex = model->index(row, 1, root);
                return true;
            }
        }
        return false;
    }(), 2000);
    QVERIFY(sizeIndex.isValid());
    QVERIFY2(!sizeIndex.data(Qt::DisplayRole).toString().isEmpty(), "celula de tamanho vazia");
    QVERIFY2(sizeIndex.data(Qt::TextAlignmentRole).toInt() & Qt::AlignRight,
             "valor de tamanho precisa estar alinhado a direita");
}

void FileTabTest::presetChangesIconAndColumns()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    for (int i = 0; i < 5; ++i) {
        QFile f(QDir(dir.path()).filePath(QStringLiteral("arquivo-%1.txt").arg(i)));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.close();
    }

    FileTab tab(dir.path());
    auto *tree = tab.findChild<QTreeView *>();
    QVERIFY(tree);
    QListView *icons = nullptr;
    for (QListView *view : tab.findChildren<QListView *>())
        if (view->objectName() == QStringLiteral("fileIcons"))
            icons = view;
    QVERIFY(icons);

    tab.applyUiPreferences(defaultUiPreferences(UiPreset::Compact));
    QCOMPARE(icons->iconSize(), QSize(32, 32));
    QVERIFY(!tree->header()->isSectionHidden(0));
    for (int col = 1; col <= 3; ++col)
        QVERIFY(tree->header()->isSectionHidden(col));
    QVERIFY(icons->gridSize().width() > icons->iconSize().width());

    tab.applyUiPreferences(defaultUiPreferences(UiPreset::Advanced));
    QCOMPARE(icons->iconSize(), QSize(64, 64));
    for (int col = 0; col <= 3; ++col)
        QVERIFY(!tree->header()->isSectionHidden(col));
}

void FileTabTest::densityChangesRowHeight()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QFile f(QDir(dir.path()).filePath(QStringLiteral("linha.txt")));
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.close();

    FileTab tab(dir.path());
    auto *tree = tab.findChild<QTreeView *>();
    QVERIFY(tree);
    QTRY_VERIFY_WITH_TIMEOUT(tree->model()->rowCount(tree->rootIndex()) >= 1, 3000);
    const QModelIndex index = tree->model()->index(0, 0, tree->rootIndex());
    QVERIFY(index.isValid());
    const auto rowHeight = [&] {
        return tree->itemDelegate()->sizeHint(QStyleOptionViewItem(), index).height();
    };

    UiPreferences compact = defaultUiPreferences(UiPreset::Compact);
    tab.applyUiPreferences(compact);
    const int compactHeight = rowHeight();
    UiPreferences advanced = defaultUiPreferences(UiPreset::Advanced);
    tab.applyUiPreferences(advanced);
    QVERIFY2(rowHeight() > compactHeight, "densidade alta e baixa precisam produzir alturas distintas");
}

void FileTabTest::previewFollowsPreferences()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    FileTab tab(dir.path());
    auto *preview = tab.findChild<QWidget *>(QStringLiteral("previewPanel"));
    QVERIFY(preview);

    tab.applyUiPreferences(defaultUiPreferences(UiPreset::Advanced));
    QVERIFY(!preview->isHidden());
    tab.applyUiPreferences(defaultUiPreferences(UiPreset::Balanced));
    QVERIFY(preview->isHidden());
}

void FileTabTest::sectionHeadersAreNotPlaces()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString parent = dir.path();
    const QString child = QDir(parent).filePath(QStringLiteral("filho"));
    QVERIFY(QDir(parent).mkdir(QStringLiteral("filho")));
    setPlacesForTests(QStringList{parent, child});
    auto restore = qScopeGuard([] { setPlacesForTests(QStringList{}); });

    FileTab tab(child);
    tab.applyUiPreferences(defaultUiPreferences(UiPreset::Balanced));
    QVERIFY(tab.goTo(child));

    auto *places = tab.findChild<QListWidget *>(QStringLiteral("places"));
    QVERIFY(places);
    QVERIFY(places->currentItem());
    QCOMPARE(places->currentItem()->data(Qt::UserRole).toString(), child);
    QVERIFY(!places->currentItem()->data(FileTab::PlaceSectionRole).isValid());

    int sections = 0;
    int separators = 0;
    for (int i = 0; i < places->count(); ++i) {
        QListWidgetItem *item = places->item(i);
        const QString role = item->data(FileTab::PlaceSectionRole).toString();
        if (role == QStringLiteral("separator")) {
            ++separators;
            continue;
        }
        if (item->data(FileTab::PlaceSectionRole).isValid()) {
            ++sections;
            const QString group = item->data(FileTab::PlaceGroupRole).toString();
            QVERIFY2(group != QStringLiteral("places") && group != QStringLiteral("tab"),
                     "cabeçalhos Lugares/Da aba não devem mais existir");
        }
    }
    QCOMPARE(separators, 1);
    QVERIFY2(sections >= 1, "Dispositivos permanece como cabeçalho da lateral");
}

void FileTabTest::menuShortcutsByPreset()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QFile file(QDir(dir.path()).filePath(QStringLiteral("alpha.txt")));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.close();

    FileTab tab(dir.path());
    auto *tree = tab.findChild<QTreeView *>();
    QVERIFY(tree);
    QTRY_VERIFY_WITH_TIMEOUT(tree->model()->rowCount(tree->rootIndex()) >= 1, 3000);
    const QModelIndex row = findRowNamed(tree, QStringLiteral("alpha.txt"));
    QVERIFY(row.isValid());

    tab.applyUiPreferences(defaultUiPreferences(UiPreset::Compact));
    const MenuSnapshot compact = captureMenuSnapshot(tab, tree, row);
    for (const QString &label : compact.labels)
        QVERIFY2(!label.contains(QLatin1Char('\t')), qPrintable("atalho na Compacta: " + label));

    for (UiPreset preset : {UiPreset::Balanced, UiPreset::Advanced}) {
        tab.applyUiPreferences(defaultUiPreferences(preset));
        const MenuSnapshot snap = captureMenuSnapshot(tab, tree, row);
        bool openHint = false;
        bool propsHint = false;
        for (const QString &label : snap.labels) {
            if (label.startsWith(QStringLiteral("Abrir")))
                openHint = openHint || label.endsWith(QStringLiteral("\tEnter"));
            if (label.startsWith(QStringLiteral("Propriedades")))
                propsHint = propsHint || label.endsWith(QStringLiteral("\tAlt+Enter"));
        }
        QVERIFY2(openHint, "Abrir sem dica de atalho");
        QVERIFY2(propsHint, "Propriedades sem dica de atalho");
    }
}

void FileTabTest::menuTargetsUnchanged()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QFile file(QDir(dir.path()).filePath(QStringLiteral("alpha.txt")));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.close();
    QVERIFY(QDir(dir.path()).mkdir(QStringLiteral("pasta")));

    FileTab tab(dir.path());
    auto *tree = tab.findChild<QTreeView *>();
    QVERIFY(tree);
    QTRY_VERIFY_WITH_TIMEOUT(tree->model()->rowCount(tree->rootIndex()) >= 2, 3000);
    QVERIFY(findRowNamed(tree, QStringLiteral("alpha.txt")).isValid());
    QVERIFY(findRowNamed(tree, QStringLiteral("pasta")).isValid());

    struct Target { QString name; QString fileName; bool emptyArea = false; bool multi = false; };
    const QVector<Target> targets{
        {QStringLiteral("arquivo"), QStringLiteral("alpha.txt")},
        {QStringLiteral("pasta"), QStringLiteral("pasta")},
        {QStringLiteral("seleção múltipla"), QString(), false, true},
        {QStringLiteral("área vazia"), QString(), true},
    };
    QHash<QString, QStringList> baseline;

    for (UiPreset preset : {UiPreset::Balanced, UiPreset::Compact, UiPreset::Advanced}) {
        tab.applyUiPreferences(defaultUiPreferences(preset));
        for (const Target &target : targets) {
            tree->clearSelection();
            if (target.multi) {
                const QItemSelection multi(findRowNamed(tree, QStringLiteral("alpha.txt")),
                                           findRowNamed(tree, QStringLiteral("pasta")));
                tree->selectionModel()->select(multi, QItemSelectionModel::ClearAndSelect);
            } else if (!target.emptyArea) {
                tree->selectionModel()->select(findRowNamed(tree, target.fileName),
                                               QItemSelectionModel::ClearAndSelect);
            }
            const QModelIndex row = target.emptyArea
                                        ? QModelIndex()
                                        : findRowNamed(tree, target.multi ? QStringLiteral("alpha.txt")
                                                                          : target.fileName);
            QVERIFY2(target.emptyArea || row.isValid(), qPrintable("linha ausente: " + target.name));
            const MenuSnapshot snap = captureMenuSnapshot(tab, tree, row);
            const QStringList labels = stripShortcuts(snap.labels);
            const QString key = target.name;
            if (preset == UiPreset::Balanced) {
                baseline[key] = labels;
                QVERIFY2(labels.contains(QStringLiteral("Colar")), "Colar ausente");
            } else {
                QCOMPARE(labels, baseline.value(key));
            }
            QCOMPARE(snap.pasteData, QDir::cleanPath(tab.currentPath()));
        }
    }
}

void FileTabTest::nonModalFromMenu()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = QDir(dir.path()).filePath(QStringLiteral("alvo.txt"));
    QFile f(file);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.close();

    FileTab tab(dir.path());
    tab.applyUiPreferences(defaultUiPreferences(UiPreset::Compact));
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(view->model()->rowCount(view->rootIndex()) >= 1, 3000);
    const QModelIndex row = findRowNamed(view, QStringLiteral("alvo.txt"));
    QVERIFY(row.isValid());
    view->selectionModel()->select(row, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    view->setFocus();

    QPointer<PropertiesDialog> dialog;
    setPropertiesDialogHookForTests([&dialog](PropertiesDialog *d) { dialog = d; });
    const auto reset = qScopeGuard([] { setPropertiesDialogHookForTests({}); });
    QGuiApplication::clipboard()->setText(QStringLiteral("sentinela"));

    runMenuAction(QStringList{QStringLiteral("Propriedades")});
    openContextMenu(view, row);
    QVERIFY(dialog);
    QVERIFY(dialog->isVisible());
    QVERIFY(!dialog->isModal());
    QVERIFY(!QApplication::activeModalWidget());

    closePopups();
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif
    QApplication::setActiveWindow(&tab);
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
    tab.setFocus();
    QTest::keyClick(&tab, Qt::Key_C, Qt::ControlModifier);
    const QMimeData *md = QGuiApplication::clipboard()->mimeData();
    QVERIFY2(md && md->hasUrls(), "Ctrl+C deve copiar com o diálogo aberto");
    QCOMPARE(md->urls().value(0).toLocalFile(), QDir::cleanPath(file));
    dialog->close();
}

void FileTabTest::homeRouteIsNavigableAndRecordedInHistory()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    FileTab tab(dir.path());
    QSignalSpy title(&tab, &FileTab::titleChanged);
    QVERIFY(tab.goTo(FileTab::HomeRoute));
    QCOMPARE(tab.currentPath(), FileTab::HomeRoute);
    QVERIFY(tab.isHome());
    QCOMPARE(tab.currentDirectory(), QDir::cleanPath(dir.path()));
    QVERIFY(tab.canGoBack());
    auto *stack = tab.findChild<QStackedWidget *>();
    QVERIFY(stack);
    QCOMPARE(stack->currentWidget()->objectName(), QStringLiteral("homePage"));
    QCOMPARE(title.last().at(0).toString(), QStringLiteral("Início"));

    QVERIFY(tab.goTo(dir.path()));
    tab.back();
    QVERIFY(tab.isHome());
    tab.forward();
    QCOMPARE(tab.currentPath(), QDir::cleanPath(dir.path()));
}

void FileTabTest::homeRouteDoesNotDuplicateHistory()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    FileTab tab(dir.path());
    QVERIFY(tab.goTo(FileTab::HomeRoute));
    QVERIFY(tab.goTo(FileTab::HomeRoute));
    QVERIFY(tab.goTo(dir.path()));
    tab.back();
    QVERIFY(tab.isHome());
    QVERIFY(tab.canGoBack());
    tab.back();
    QCOMPARE(tab.currentPath(), QDir::cleanPath(dir.path()));
}

void FileTabTest::homeShowsOnlyLocations()
{
    QTemporaryDir dir;
    FileTab tab(dir.path());
    auto *page = tab.findChild<QWidget *>(QStringLiteral("homePage"));
    auto *grid = tab.findChild<QListWidget *>(QStringLiteral("homeFavorites"));
    auto *add = tab.findChild<QPushButton *>(QStringLiteral("homeAddFavorite"));
    auto *chips = tab.findChild<QListWidget *>(QStringLiteral("homeLocations"));
    QVERIFY(page);
    QVERIFY(!grid);
    QVERIFY(!add);
    QVERIFY(chips);
    QVERIFY(chips->count() >= 1);
}

void FileTabTest::ctrlVInHomeDoesNotRequestOperation()
{
    QTemporaryDir dir;
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    const QString sourceDir = QDir(dir.path()).filePath(QStringLiteral("origem"));
    QVERIFY(QDir().mkpath(root));
    QVERIFY(QDir().mkpath(sourceDir));
    const QString source = QDir(sourceDir).filePath(QStringLiteral("origem.txt"));
    { QFile f(source); QVERIFY(f.open(QIODevice::WriteOnly)); QVERIFY(f.write("x") > 0); }
    const QString sentinel = QDir(root).filePath(QStringLiteral("destino.txt"));
    { QFile f(sentinel); QVERIFY(f.open(QIODevice::WriteOnly)); QVERIFY(f.write("antes") > 0); }

    const auto snapshot = [root] {
        QStringList out;
        for (const QString &name : QDir(root).entryList(QDir::Files, QDir::Name)) {
            QFile f(QDir(root).filePath(name));
            if (!f.open(QIODevice::ReadOnly))
                continue;
            out << name + QLatin1Char(':') + QString::fromUtf8(f.readAll());
        }
        return out;
    };
    const QStringList before = snapshot();

    FileTab tab(root);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    tab.activateWindow();
    QSignalSpy ops(&tab, &FileTab::operationRequested);
    QSignalSpy status(&tab, &FileTab::statusMessage);

    auto *mime = new QMimeData;
    mime->setUrls({QUrl::fromLocalFile(source)});
    QGuiApplication::clipboard()->setMimeData(mime);

    QVERIFY(tab.goTo(FileTab::HomeRoute));
    QTest::keyClick(&tab, Qt::Key_V, Qt::ControlModifier);
    QCOMPARE(ops.count(), 0);
    QCOMPARE(snapshot(), before);  // destino real intacto
    QVERIFY(!status.isEmpty());
}

void FileTabTest::newFolderActionInHomeDoesNotCreateDirectory()
{
    QTemporaryDir dir;
    const QString root = QDir(dir.path()).filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(root));
    FileTab tab(root);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    QVERIFY(tab.goTo(FileTab::HomeRoute));
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    // RED: a ação ainda abre o diálogo; aceitar o nome evita travar o teste e
    // deixa a falha ser a criação indevida da pasta.
    runMenuAction(QStringList{QStringLiteral("Novo"), QStringLiteral("Pasta…")}, {},
                  [root] {
                      acceptName(QStringLiteral("pasta-criada"));
                      QVERIFY(!QDir(root).exists(QStringLiteral("pasta-criada")));
                  });
    openContextMenu(view);
}

void FileTabTest::homeTabFocusOrderStartsAtLocations()
{
    QTemporaryDir dir;
    FileTab tab(dir.path());
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    tab.activateWindow();
    QVERIFY(tab.goTo(FileTab::HomeRoute));  // abre o Início antes de testar o foco
    auto *title = tab.findChild<QLabel *>(QStringLiteral("homeTitle"));
    auto *chips = tab.findChild<QListWidget *>(QStringLiteral("homeLocations"));
    QVERIFY(title);
    QVERIFY(chips);
    title->setFocus();
    QCOMPARE(QApplication::focusWidget(), static_cast<QWidget *>(title));
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
    QCOMPARE(QApplication::focusWidget(), static_cast<QWidget *>(chips));
}

void FileTabTest::homeLocationsOnlyShowExistingPlaces()
{
    QTemporaryDir dir;
    const QString ok = QDir(dir.path()).filePath(QStringLiteral("ok"));
    const QString missing = QDir(dir.path()).filePath(QStringLiteral("nao"));
    QVERIFY(QDir().mkpath(ok));
    setPlacesForTests({ok, missing});
    QScopeGuard restore([] { setPlacesForTests({}); });

    FileTab tab(ok);
    auto *chips = tab.findChild<QListWidget *>(QStringLiteral("homeLocations"));
    QVERIFY(chips);
    QCOMPARE(chips->count(), 1);
    QCOMPARE(chips->item(0)->data(Qt::UserRole).toString(), ok);
    emit chips->itemClicked(chips->item(0));
    QCOMPARE(tab.currentPath(), ok);
}

void FileTabTest::placesMenuOffersAddFavoriteWithoutFavorites()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QSettings config(QDir(dir.path()).filePath(QStringLiteral("sem-favoritos.ini")),
                     QSettings::IniFormat);
    FavoritesModel model(&config);
    QVERIFY(model.items().isEmpty());

    const QString place = QDir(dir.path()).filePath(QStringLiteral("lugar"));
    QVERIFY(QDir().mkpath(place));
    setPlacesForTests(QStringList{place});
    const auto restorePlaces = qScopeGuard([] { setPlacesForTests({}); });

    FileTab tab(dir.path());
    tab.setFavorites(&model);
    tab.resize(560, 640); // mantém um ponto vazio para o caminho de mouse sem item
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    auto *places = tab.findChild<QListWidget *>(QStringLiteral("places"));
    QVERIFY(places);

    const QString addLabel = QString::fromUtf8("Adicionar pasta aos favoritos…");
    const auto checkAddOnly = [&](const PlacesMenuSnapshot &snap) {
        QVERIFY2(snap.index != PlacesMenuSnapshot::NotShown, "hook do menu da lateral não disparou");
        QVERIFY2(snap.has(QStringLiteral("favoriteAddAction")), "ação de adicionar ausente no menu");
        QCOMPARE(snap.texts.value(QStringLiteral("favoriteAddAction")), addLabel);
        QVERIFY(snap.enabled.value(QStringLiteral("favoriteAddAction")));
        QVERIFY(!snap.has(QStringLiteral("favoriteOpenAction")));
        QVERIFY(!snap.has(QStringLiteral("favoriteFixAction")));
        QVERIFY(!snap.has(QStringLiteral("favoriteRemoveAction")));
    };
    const auto emptyPoint = [places] {
        const QRect vp = places->viewport()->rect();
        for (int y = vp.top() + 4; y <= vp.bottom() - 4; y += 6)
            for (int x = vp.left() + 4; x <= vp.right() - 4; x += 6)
                if (!places->itemAt(QPoint(x, y)))
                    return QPoint(x, y);
        return QPoint();
    };

    for (UiPreset preset : {UiPreset::Compact, UiPreset::Balanced, UiPreset::Advanced}) {
        tab.applyUiPreferences(defaultUiPreferences(preset));

        QListWidgetItem *plain = findPlaceItem(places, place);
        QVERIFY(plain);
        QVERIFY(!plain->data(FileTab::FavoriteIndexRole).isValid());
        const QRect itemRect = places->visualItemRect(plain);
        QVERIFY(!itemRect.isEmpty());
        PlacesMenuSnapshot snap = capturePlacesMenu([&] {
            openPlacesContextMenuAt(places, itemRect.center());
        });
        checkAddOnly(snap);
        QCOMPARE(snap.index, -1);

        const QPoint empty = emptyPoint();
        QVERIFY2(!places->itemAt(empty), "falta espaço vazio na lateral para o teste");
        snap = capturePlacesMenu([&] { openPlacesContextMenuAt(places, empty); });
        checkAddOnly(snap);
        QCOMPARE(snap.index, -1);

        places->setCurrentItem(nullptr);
        QVERIFY(!places->currentItem());
        snap = capturePlacesMenu([&] { QTest::keyClick(places, Qt::Key_Menu); });
        checkAddOnly(snap);
        QCOMPARE(snap.index, -1);

        places->setCurrentItem(nullptr);
        QVERIFY(!places->currentItem());
        snap = capturePlacesMenu([&] {
            QTest::keyClick(places, Qt::Key_F10, Qt::ShiftModifier);
        });
        checkAddOnly(snap);
        QCOMPARE(snap.index, -1);
    }

    const QString picked = QDir(dir.path()).filePath(QStringLiteral("adicionada"));
    QVERIFY(QDir().mkpath(picked));
    setFixPathDialogHookForTests([picked](const QString &) { return picked; });
    const auto restoreHook = qScopeGuard([] { setFixPathDialogHookForTests({}); });
    QListWidgetItem *plain = findPlaceItem(places, place);
    QVERIFY(plain);
    const QRect itemRect = places->visualItemRect(plain);
    const PlacesMenuSnapshot added = capturePlacesMenu([&] {
        openPlacesContextMenuAt(places, itemRect.center());
    }, QStringLiteral("favoriteAddAction"));
    checkAddOnly(added);
    QCOMPARE(model.items().size(), 1);
    QCOMPARE(model.items().first().path, QDir::cleanPath(picked));

    // Regressão: o centro da área visível só posiciona o menu. Mesmo com um
    // favorito sob ele, um teclado sem item corrente não deve gerar ações de item.
    for (int i = 0; i < 30; ++i) {
        const QString extra = QDir(dir.path()).filePath(QStringLiteral("extra-%1").arg(i));
        QVERIFY(QDir().mkpath(extra));
        QVERIFY(model.add(extra));
    }
    tab.resize(360, 260);
    QApplication::processEvents();
    for (UiPreset preset : {UiPreset::Compact, UiPreset::Balanced, UiPreset::Advanced}) {
        tab.applyUiPreferences(defaultUiPreferences(preset));
        QTRY_VERIFY(places->verticalScrollBar()->maximum() > 0);
        QListWidgetItem *entry = findPlaceItem(places, place);
        QVERIFY(entry);
        places->scrollToItem(entry, QAbstractItemView::PositionAtCenter);
        places->setCurrentItem(entry);
        const QPoint point = places->visualItemRect(entry).center();
        QCOMPARE(places->itemAt(point), entry);
        checkAddOnly(capturePlacesMenu([&] { openPlacesContextMenuAt(places, point); }));
        checkAddOnly(capturePlacesMenu([&] { QTest::keyClick(places, Qt::Key_Menu); }));
        checkAddOnly(capturePlacesMenu([&] {
            QTest::keyClick(places, Qt::Key_F10, Qt::ShiftModifier);
        }));
    }
    tab.applyUiPreferences(defaultUiPreferences(UiPreset::Advanced));
    // Posiciona por pixel para que o centro não coincida com o espaço entre itens.
    places->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    QListWidgetItem *pivot = findPlaceItem(places, QDir(dir.path()).filePath(QStringLiteral("extra-15")));
    QVERIFY(pivot);
    places->scrollToItem(pivot, QAbstractItemView::PositionAtCenter);
    QTRY_COMPARE(places->itemAt(places->viewport()->rect().center()), pivot);

    places->setCurrentItem(nullptr);
    QVERIFY(!places->currentItem());
    const PlacesMenuSnapshot atCenter = capturePlacesMenu([&] {
        QTest::keyClick(places, Qt::Key_Menu);
    });
    checkAddOnly(atCenter);
    QCOMPARE(atCenter.index, -1);
}

void FileTabTest::placesAddedFavoriteSurvivesReopen()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString folder = QDir(dir.path()).filePath(QStringLiteral("nova-pasta"));
    QVERIFY(QDir().mkpath(folder));
    const QString place = QDir(dir.path()).filePath(QStringLiteral("outro-lugar"));
    QVERIFY(QDir().mkpath(place));
    setPlacesForTests(QStringList{place});
    const auto restorePlaces = qScopeGuard([] { setPlacesForTests({}); });

    QSettings config(QDir(dir.path()).filePath(QStringLiteral("favoritos.ini")),
                     QSettings::IniFormat);
    FavoritesModel model(&config);
    QVERIFY(model.items().isEmpty());

    FileTab tab(dir.path());
    tab.setFavorites(&model);
    tab.applyUiPreferences(defaultUiPreferences(UiPreset::Advanced));
    auto *places = tab.findChild<QListWidget *>(QStringLiteral("places"));
    QVERIFY(places);
    QListWidgetItem *plain = findPlaceItem(places, place);
    QVERIFY(plain);
    const QRect itemRect = places->visualItemRect(plain);

    setFixPathDialogHookForTests([folder](const QString &) { return folder; });
    const auto restoreHook = qScopeGuard([] { setFixPathDialogHookForTests({}); });
    const PlacesMenuSnapshot snap = capturePlacesMenu([&] {
        openPlacesContextMenuAt(places, itemRect.center());
    }, QStringLiteral("favoriteAddAction"));
    QVERIFY2(snap.has(QStringLiteral("favoriteAddAction")), "ação de adicionar ausente no menu");
    QCOMPARE(model.items().size(), 1);
    QCOMPARE(model.items().first().path, QDir::cleanPath(folder));

    config.sync();
    QSettings reopened(config.fileName(), QSettings::IniFormat);
    FavoritesModel reopenedModel(&reopened);
    FileTab tab2(dir.path());
    tab2.setFavorites(&reopenedModel);
    auto *places2 = tab2.findChild<QListWidget *>(QStringLiteral("places"));
    QVERIFY(places2);
    QVERIFY2(findPlaceItem(places2, folder), "favorito adicionado não reapareceu na lateral");
}

void FileTabTest::cleanup()
{
    // Limpa a lixeira entre testes para isolamento
    const QString trashRoot = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/Trash";
    QDir filesDir(trashRoot + "/files");
    QDir infoDir(trashRoot + "/info");
    if (filesDir.exists()) {
        for (const QString &f : filesDir.entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden)) {
            const QString path = filesDir.filePath(f);
            QFileInfo fi(path);
            if (fi.isDir())
                QDir(path).removeRecursively();
            else
                QFile::remove(path);
        }
    }
    if (infoDir.exists()) {
        for (const QString &f : infoDir.entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden))
            QFile::remove(infoDir.filePath(f));
    }
}

void FileTabTest::enterAndExitTrashRouteRestoresProxyModel()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    FileTab tab(dir.path());
    auto *trashService = new TrashService;
    tab.setTrashService(trashService);

    QVERIFY(tab.goTo(FileTab::TrashRoute));
    QVERIFY(tab.isTrash());
    QVERIFY(tab.isVirtualRoute());

    // Ao sair da Lixeira, a view voltou ao ThumbnailProxy e ao root da pasta real:
    QVERIFY(tab.goTo(dir.path()));
    QVERIFY(!tab.isTrash());
    QCOMPARE(tab.currentPath(), dir.path());
    QVERIFY(tab.isProxyModelActive());
}

void FileTabTest::trashContextMenuOffersRestore()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    const QString trashRoot = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/Trash";
    // Isolamento: remove itens de testes anteriores
    QDir filesDir(trashRoot + "/files");
    QDir infoDir(trashRoot + "/info");
    if (filesDir.exists()) {
        for (const QString &f : filesDir.entryList(QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden))
            QFile::remove(filesDir.filePath(f));
    }
    if (infoDir.exists()) {
        for (const QString &f : infoDir.entryList(QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden))
            QFile::remove(infoDir.filePath(f));
    }

    const QString sourceDir = trashRoot + "/test-source";
    QDir().mkpath(sourceDir);
    const QString file = sourceDir + "/para restaurar.txt";
    QVERIFY(QFile(file).open(QIODevice::WriteOnly));

    const TrashItem item = placeItemInTrash(trashRoot, QStringLiteral("restaurar.txt"), file, file);

    // Arquivo original removido ao ser enviado para a Lixeira
    QVERIFY(QFile::remove(file));

    FileTab tab(dir.path());
    auto *trashService = new TrashService(trashRoot);
    tab.setTrashService(trashService);
    QVERIFY(tab.goTo(FileTab::TrashRoute));

    // Adiciona o item diretamente ao modelo (evita carga assíncrona)
    tab.trashModel()->applyItems({item});

    // Seleciona o item na view e restaura via Enter/atalho
    QAbstractItemView *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QVERIFY(view->model()->rowCount() > 0);
    const QModelIndex idx = view->model()->index(0, 0);
    view->selectionModel()->select(idx, QItemSelectionModel::Select | QItemSelectionModel::Rows);
    view->setCurrentIndex(idx);

    // Segura a fila de workers para observar a janela enquanto a restauração está pendente.
    QThreadPool *pool = QThreadPool::globalInstance();
    pool->waitForDone();
    const int previousMaxThreads = pool->maxThreadCount();
    pool->setMaxThreadCount(1);
    const auto restorePool = qScopeGuard([pool, previousMaxThreads] {
        pool->waitForDone();
        pool->setMaxThreadCount(previousMaxThreads);
    });
    QSemaphore blockerStarted;
    QSemaphore releaseBlocker;
    pool->start([&] {
        blockerStarted.release();
        releaseBlocker.acquire();
    });
    blockerStarted.acquire();

    // Restaura via método público (mesmo fluxo da ação Restaurar do menu)
    QSignalSpy restoredSpy(&tab, &FileTab::restoreFinished);
    QVERIFY(tab.restoreSelected());
    bool uiProcessedEvent = false;
    bool restoreWasPendingDuringEvent = false;
    QTimer::singleShot(0, &tab, [&] {
        uiProcessedEvent = true;
        restoreWasPendingDuringEvent = QFile::exists(trashRoot + "/files/" + item.id);
        releaseBlocker.release();
    });
    QTRY_VERIFY(uiProcessedEvent);
    QVERIFY(restoreWasPendingDuringEvent);
    QTRY_COMPARE(restoredSpy.count(), 1);

    QVERIFY(!QFile::exists(trashRoot + "/files/" + item.id));
    QVERIFY(!QFile::exists(trashRoot + "/info/" + item.id + QLatin1String(".trashinfo")));
    QVERIFY(QFile::exists(file));
}

void FileTabTest::trashBlocksFolderActions()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    FileTab tab(dir.path());
    auto *trashService = new TrashService;
    tab.setTrashService(trashService);

    QVERIFY(tab.goTo(dir.path()));
    QVERIFY(!tab.isTrash());

    QVERIFY(tab.goTo(FileTab::TrashRoute));
    QVERIFY(tab.isTrash());

    QVERIFY(!tab.findChild<QShortcut *>(QStringLiteral("deleteShortcut"))->isEnabled());
    QVERIFY(!tab.findChild<QShortcut *>(QStringLiteral("shiftDeleteShortcut"))->isEnabled());
    QVERIFY(!tab.findChild<QShortcut *>(QStringLiteral("f2Shortcut"))->isEnabled());
}

void FileTabTest::trashCopyAndCutDoNotExposeOriginPath()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/Trash";
    const QString origin = dir.filePath(QStringLiteral("alvo.txt"));
    QFile source(dir.filePath(QStringLiteral("fonte.txt")));
    QVERIFY(source.open(QIODevice::WriteOnly));
    source.write("conteudo da lixeira");
    source.close();
    const QString id = QFileInfo(dir.path()).fileName();
    const TrashItem item = placeItemInTrash(root, id, source.fileName(), origin);

    FileTab tab(dir.path());
    auto *service = new TrashService;
    tab.setTrashService(service);
    QVERIFY(tab.goTo(FileTab::TrashRoute));
    tab.trashModel()->applyItems({item});
    auto *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    const QModelIndex idx = view->model()->index(0, 0);
    view->setCurrentIndex(idx);
    view->selectionModel()->select(idx, QItemSelectionModel::Select | QItemSelectionModel::Rows);
    QCOMPARE(tab.selectedPaths(), QStringList{});

    QFile occupied(origin);
    QVERIFY(occupied.open(QIODevice::WriteOnly));
    occupied.write("arquivo diferente");
    occupied.close();
    QTest::keyClick(view, Qt::Key_C, Qt::ControlModifier);
    const QMimeData *copied = QApplication::clipboard()->mimeData();
    QVERIFY(!copied || !copied->hasUrls());
    QTest::keyClick(view, Qt::Key_X, Qt::ControlModifier);
    QFile check(origin);
    QVERIFY(check.open(QIODevice::ReadOnly));
    QCOMPARE(check.readAll(), QByteArray("arquivo diferente"));
}

void FileTabTest::trashUnrestorableItemIsNotRestorable()
{
    const QString trashRoot = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/Trash";
    // Isolamento: remove itens de testes anteriores
    QDir filesDir(trashRoot + "/files");
    QDir infoDir(trashRoot + "/info");
    if (filesDir.exists()) {
        for (const QString &f : filesDir.entryList(QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden))
            QFile::remove(filesDir.filePath(f));
    }
    if (infoDir.exists()) {
        for (const QString &f : infoDir.entryList(QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden))
            QFile::remove(infoDir.filePath(f));
    }

    QDir().mkpath(trashRoot + "/files");
    QVERIFY(QFile(filesDir.filePath(QStringLiteral("solto.txt"))).open(QIODevice::WriteOnly));
    // Sem .trashinfo correspondente

    TrashService service(trashRoot);
    QString error;
    const QVector<TrashItem> items = service.list(&error);
    QVERIFY(error.isEmpty());
    QCOMPARE(items.size(), 1);
    QVERIFY(!items.first().restorable);
    QVERIFY(!items.first().problem.isEmpty());
}


void FileTabTest::trashEnterRestoresOnceWithoutLauncher()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString trashRoot = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/Trash";
    // Isolamento
    QDir filesDir(trashRoot + "/files");
    QDir infoDir(trashRoot + "/info");
    if (filesDir.exists()) {
        for (const QString &f : filesDir.entryList(QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden))
            QFile::remove(filesDir.filePath(f));
    }
    if (infoDir.exists()) {
        for (const QString &f : infoDir.entryList(QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden))
            QFile::remove(infoDir.filePath(f));
    }

    QTemporaryDir source(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation));
    QVERIFY(source.isValid());
    const QString file = source.filePath("para abrir.txt");
    QVERIFY(QFile(file).open(QIODevice::WriteOnly));

    const TrashItem item = placeItemInTrash(trashRoot, QStringLiteral("abrir.txt"), file, file);
    QVERIFY(QFile::remove(file)); // arquivo removido ao ser enviado para a Lixeira

    FileTab tab(dir.path());
    auto *trashService = new TrashService(trashRoot);
    tab.setTrashService(trashService);
    QVERIFY(tab.goTo(FileTab::TrashRoute));

    // Nenhum lançador de arquivos deve ser acionado na Lixeira
    bool launcherInvoked = false;
    setOpenUrlHookForTests([&launcherInvoked](const QUrl &) {
        launcherInvoked = true;
        return true;
    });
    const auto restoreHook = qScopeGuard([] { setOpenUrlHookForTests({}); });

    tab.trashModel()->applyItems({item});

    QAbstractItemView *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QVERIFY(view->model()->rowCount() > 0);
    const QModelIndex idx = view->model()->index(0, 0);
    view->selectionModel()->select(idx, QItemSelectionModel::Select | QItemSelectionModel::Rows);
    view->setCurrentIndex(idx);

    // Enter/activated na Lixeira restaura uma única vez (mesmo fluxo de restoreSelected)
    QSignalSpy restoredSpy(&tab, &FileTab::restoreFinished);
    view->setFocus();
    QTest::keyClick(view, Qt::Key_Return);
    QTRY_COMPARE(restoredSpy.count(), 1);

    // O item foi restaurado (não está mais na Lixeira, arquivo original recriado)
    QTRY_VERIFY(!QFile::exists(trashRoot + "/files/" + item.id));
    QTRY_VERIFY(!QFile::exists(trashRoot + "/info/" + item.id + QLatin1String(".trashinfo")));
    QTRY_VERIFY(QFile::exists(file));

    // O lançador de arquivos não foi acionado
    QVERIFY(!launcherInvoked);
}

void FileTabTest::trashTwoRestoresConcurrently()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString trashRoot = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/Trash";
    // Isolamento
    QDir filesDir(trashRoot + "/files");
    QDir infoDir(trashRoot + "/info");
    if (filesDir.exists()) {
        for (const QString &f : filesDir.entryList(QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden))
            QFile::remove(filesDir.filePath(f));
    }
    if (infoDir.exists()) {
        for (const QString &f : infoDir.entryList(QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden))
            QFile::remove(infoDir.filePath(f));
    }

    QTemporaryDir source(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation));
    QVERIFY(source.isValid());
    const QString file1 = source.filePath("arquivo1.txt");
    const QString file2 = source.filePath("arquivo2.txt");
    QVERIFY(QFile(file1).open(QIODevice::WriteOnly));
    QVERIFY(QFile(file2).open(QIODevice::WriteOnly));

    const TrashItem item1 = placeItemInTrash(trashRoot, QStringLiteral("arquivo1.txt"), file1, file1);
    const TrashItem item2 = placeItemInTrash(trashRoot, QStringLiteral("arquivo2.txt"), file2, file2);
    QVERIFY(QFile::remove(file1));
    QVERIFY(QFile::remove(file2));

    FileTab tab(dir.path());
    auto *trashService = new TrashService(trashRoot);
    tab.setTrashService(trashService);
    QVERIFY(tab.goTo(FileTab::TrashRoute));

    tab.trashModel()->applyItems({item1, item2});

    QAbstractItemView *view = tab.findChild<QTreeView *>();
    QVERIFY(view);
    QVERIFY(view->model()->rowCount() == 2);

    // Primeira restauração: seleciona item1 e dispara
    view->selectionModel()->select(view->model()->index(0, 0),
                                   QItemSelectionModel::Select | QItemSelectionModel::Rows);
    view->setCurrentIndex(view->model()->index(0, 0));
    QVERIFY(tab.restoreSelected());

    // Segunda restauração: seleciona item2 e dispara imediatamente,
    // antes de receber o resultado da primeira
    view->selectionModel()->select(view->model()->index(1, 0),
                                   QItemSelectionModel::Select | QItemSelectionModel::Rows);
    view->setCurrentIndex(view->model()->index(1, 0));
    QVERIFY(tab.restoreSelected());

    // Espia as mensagens de status da interface para confirmar que cada destino
    // recebe exatamente sua própria mensagem, independente da ordem de conclusão.
    QSignalSpy statusSpy(&tab, &FileTab::statusMessage);

    // Ambos devem completar: exatamente 2 emissões de restoreFinished
    QSignalSpy restoreSpy(&tab, &FileTab::restoreFinished);
    QTRY_COMPARE(restoreSpy.count(), 2);

    // Duas mensagens de status, uma para cada destino correto
    QTRY_COMPARE(statusSpy.count() >= 2, true);
    int count1 = 0, count2 = 0;
    for (const auto &args : statusSpy) {
        const QString msg = args.at(0).toString();
        if (msg.contains(file1)) ++count1;
        if (msg.contains(file2)) ++count2;
    }
    QCOMPARE(count1, 1);
    QCOMPARE(count2, 1);

    // Ambos os arquivos devem estar nos destinos corretos
    QTRY_VERIFY(QFile::exists(file1));
    QTRY_VERIFY(QFile::exists(file2));
    QTRY_VERIFY(!QFile::exists(trashRoot + "/files/" + item1.id));
    QTRY_VERIFY(!QFile::exists(trashRoot + "/files/" + item2.id));
    QTRY_VERIFY(!QFile::exists(trashRoot + "/info/" + item1.id + ".trashinfo"));
    QTRY_VERIFY(!QFile::exists(trashRoot + "/info/" + item2.id + ".trashinfo"));
}

    QTEST_MAIN(FileTabTest)
#include "filetab_test.moc"
