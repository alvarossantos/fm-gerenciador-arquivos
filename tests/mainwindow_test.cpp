#include <QtTest>

#include <QAbstractButton>
#include <QAbstractItemModel>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QColor>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QDir>
#include <QElapsedTimer>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include "AppSettings.h"


#include "TrashService.h"
#include "TrashModel.h"
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImage>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QKeySequence>
#include <QPushButton>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPalette>
#include <QPoint>
#include <QPointer>
#include <QScopeGuard>
#include <QProcess>
#include <QSettings>
#include <QSignalSpy>
#include <QScrollBar>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyleOptionViewItem>
#include <QTabBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QThread>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QTreeView>
#include <QUrl>
#include <QVector>

#include <atomic>
#include <functional>

#include "FavoritesModel.h"
#include "FileOperations.h"
#include "FileTab.h"
#include "MainWindow.h"
#include "MenuHoverStyle.h"
#include "PrismaStyle.h"
#include "PrismaMotion.h"
#include "PrismaToolButton.h"
#include "OperationsManager.h"
#include "PrismaIcons.h"
#include "RecentesModel.h"
#include "ThemeManager.h"
#include "UiPreferences.h"

namespace {

QString selectedPlacePath(QWidget *tab)
{
    auto *places = tab->findChild<QListWidget *>(QStringLiteral("places"));
    return places && places->currentItem()
               ? places->currentItem()->data(Qt::UserRole).toString()
               : QString();
}

bool hasSelectedPlace(QWidget *tab)
{
    auto *places = tab->findChild<QListWidget *>(QStringLiteral("places"));
    return places && places->currentItem() != nullptr;
}

int recentesRow(QListWidget *places)
{
    if (!places)
        return -1;
    for (int i = 0; i < places->count(); ++i)
        if (places->item(i)->data(Qt::UserRole).toString() == FileTab::RecentesRoute)
            return i;
    return -1;
}

QList<QToolButton *> breadcrumbButtons(QWidget *window)
{
    return window->findChildren<QToolButton *>(QStringLiteral("breadcrumbButton"));
}

QString lastBreadcrumbPath(QWidget *window)
{
    const auto buttons = breadcrumbButtons(window);
    return buttons.isEmpty() ? QString() : buttons.last()->property("path").toString();
}

QAction *findAction(QWidget *window, const QString &prefix)
{
    for (QAction *a : window->findChildren<QAction *>())
        if (a->text().startsWith(prefix))
            return a;
    return nullptr;
}

QAction *menuAction(QMenu *menu, const QString &text)
{
    if (!menu)
        return nullptr;
    for (QAction *a : menu->actions())
        if (a->text() == text)
            return a;
    return nullptr;
}

QStringList viewMenuLabels(QMenu *menu)
{
    QStringList labels;
    if (!menu)
        return labels;
    for (QAction *a : menu->actions())
        labels << (a->isSeparator() ? QStringLiteral("---") : a->text());
    return labels;
}

QModelIndex findRowNamed(QTreeView *view, const QString &name)
{
    if (!view)
        return {};
    for (int row = 0; row < view->model()->rowCount(view->rootIndex()); ++row) {
        const QModelIndex index = view->model()->index(row, 0, view->rootIndex());
        if (view->model()->data(index).toString() == name)
            return index;
    }
    return {};
}

void closePopups()
{
    while (QWidget *p = qApp->activePopupWidget())
        p->close();
}

bool openEmptyContextMenu(FileTab *tab)
{
    auto *view = tab->findChild<QTreeView *>();
    if (!view)
        return false;
    const QPoint vp(5, 400); // área vazia, abaixo dos itens
    QContextMenuEvent ev(QContextMenuEvent::Mouse, vp, view->viewport()->mapToGlobal(vp));
    QApplication::sendEvent(view->viewport(), &ev);
    return true;
}

bool usesIconMode(const FileTab *tab)
{
    auto *stack = tab->findChild<QStackedWidget *>();
    return stack && qobject_cast<QListView *>(stack->currentWidget()) != nullptr;
}

QStringList viewItemNames(QAbstractItemView *view)
{
    QStringList names;
    if (!view || !view->model())
        return names;
    QAbstractItemModel *model = view->model();
    const QModelIndex root = view->rootIndex();
    for (int row = 0; row < model->rowCount(root); ++row)
        names << model->data(model->index(row, 0, root), Qt::DisplayRole).toString();
    return names;
}

QListView *iconViewOf(FileTab *tab)
{
    for (QListView *candidate : tab->findChildren<QListView *>())
        if (candidate->objectName() == QStringLiteral("fileIcons"))
            return candidate;
    return nullptr;
}

bool triggerRefreshAction(FileTab *tab)
{
    bool triggered = false;
    setContextMenuHookForTests([&triggered](QMenu *menu, const QStringList &) {
        QTimer::singleShot(0, [] { closePopups(); });
        for (QAction *action : menu->actions()) {
            if (action->objectName() != QStringLiteral("refreshAction"))
                continue;
            triggered = true;
            action->trigger();
            break;
        }
    });
    const auto resetHook = qScopeGuard([] { setContextMenuHookForTests({}); });
    const bool opened = openEmptyContextMenu(tab);
    QApplication::processEvents();
    return opened && triggered;
}

QToolBar *toolbar(QWidget *window)
{
    return window->findChild<QToolBar *>();
}

struct TempConfig {
    QTemporaryDir dir;
    QByteArray previousEnv = qgetenv("XDG_CONFIG_HOME");
    bool wasSet = !previousEnv.isNull();
    const QString previousPath = QFileInfo(
        QSettings(AppSettings::organization(), AppSettings::application()).fileName()).absolutePath();
    QScopeGuard<std::function<void()>> restore;

    TempConfig()
        : restore([this] {
              QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, previousPath);
              if (wasSet)
                  qputenv("XDG_CONFIG_HOME", previousEnv);
              else
                  qunsetenv("XDG_CONFIG_HOME");
          })
    {
        qputenv("XDG_CONFIG_HOME", dir.path().toUtf8());
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, dir.path());
    }
};

QAction *choosePreset(QWidget *window, const QString &label)
{
    auto *menu = window->findChild<QMenu *>(QStringLiteral("interfaceMenu"));
    QAction *action = menuAction(menu, label);
    if (action)
        action->trigger();
    return action;
}

int visibleBreadcrumbButtons(QWidget *window)
{
    int count = 0;
    for (QToolButton *b : breadcrumbButtons(window))
        if (b->isVisible())
            ++count;
    return count;
}

bool samePreferences(const UiPreferences &a, const UiPreferences &b)
{
    return a.preset == b.preset && a.density == b.density && a.iconSize == b.iconSize
           && a.columns == b.columns && a.preview == b.preview && a.gridSize == b.gridSize
           && a.gridDate == b.gridDate;
}

QListWidgetItem *findPlace(QListWidget *places, const QString &label)
{
    const auto items = places->findItems(label, Qt::MatchExactly);
    return items.isEmpty() ? nullptr : items.first();
}

bool writePaletteFile(const QString &path, const QString &surface, const QString &primary)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    const QByteArray json = QStringLiteral(
                                "{\"surface\":\"%1\",\"onSurface\":\"#f2f2f2\","
                                "\"primary\":\"%2\",\"onPrimary\":\"#ffffff\","
                                "\"primaryContainer\":\"#333344\"}")
                                .arg(surface, primary)
                                .toUtf8();
    return f.write(json) == json.size();
}

bool menuHasNoEmptyActionText(QMenu *menu)
{
    if (!menu)
        return false;
    for (QAction *a : menu->actions())
        if (!a->isSeparator() && a->text().trimmed().isEmpty())
            return false;
    return true;
}

bool menuActionsAreEnabled(QMenu *menu)
{
    if (!menu)
        return false;
    for (QAction *a : menu->actions())
        if (!a->isSeparator() && !a->isEnabled())
            return false;
    return true;
}

bool tabReachesButton(QWidget *window, QToolButton *button,
                      Qt::KeyboardModifier modifier = Qt::NoModifier)
{
    for (int i = 0; i < 16; ++i) {
        if (button->hasFocus())
            return true;
        QWidget *focus = QApplication::focusWidget();
        QTest::keyClick(focus ? focus : window, Qt::Key_Tab, modifier);
    }
    return button->hasFocus();
}

bool writeTestFile(const QString &path, const QByteArray &payload)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    return f.write(payload) == payload.size() && f.flush();
}

QByteArray readTestFile(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return f.readAll();
}

void setCutClipboard(const QStringList &paths, bool cut = true)
{
    auto *mime = new QMimeData;
    QList<QUrl> urls;
    QByteArray gnome(cut ? "cut" : "copy");
    for (const QString &path : paths) {
        const QUrl url = QUrl::fromLocalFile(path);
        urls << url;
        gnome += '\n' + url.toEncoded();
    }
    mime->setUrls(urls);
    mime->setData(QStringLiteral("application/x-kde-cutselection"), cut ? QByteArray("1")
                                                                        : QByteArray("0"));
    mime->setData(QStringLiteral("x-special/gnome-copied-files"), gnome);
    QApplication::clipboard()->setMimeData(mime);
    QMetaObject::invokeMethod(QApplication::clipboard(), "changed",
                              Q_ARG(QClipboard::Mode, QClipboard::Clipboard));
}

void pasteInto(FileTab *tab)
{
    tab->setFocus();
    QTest::keyClick(tab, Qt::Key_V, Qt::ControlModifier);
    QApplication::processEvents();
}

QString operationsPanelText(QDockWidget *panel)
{
    QStringList lines;
    if (panel)
        for (QLabel *label : panel->findChildren<QLabel *>())
            lines << label->text();
    return lines.join(QLatin1Char('\n'));
}

bool operationsPanelShowsDone(QDockWidget *panel)
{
    if (!panel)
        return false;
    for (QLabel *label : panel->findChildren<QLabel *>())
        if (label->isVisible() && label->text().contains(QStringLiteral("concluído")))
            return true;
    return false;
}

void clearFavorites()
{
    QSettings(AppSettings::organization(), AppSettings::application()).remove(QStringLiteral("favorites/items"));
}

QListWidgetItem *favoriteItem(QListWidget *places, const QString &path)
{
    if (!places)
        return nullptr;
    for (int i = 0; i < places->count(); ++i) {
        QListWidgetItem *item = places->item(i);
        if (item->data(FileTab::FavoriteIndexRole).isValid()
            && item->data(Qt::UserRole).toString() == QDir::cleanPath(path))
            return item;
    }
    return nullptr;
}

QAction *actionByObjectName(QMenu *menu, const QString &name)
{
    if (!menu)
        return nullptr;
    for (QAction *action : menu->actions())
        if (action->objectName() == name)
            return action;
    return nullptr;
}

bool triggerFavoritePinAction(FileTab *tab)
{
    bool triggered = false;
    setContextMenuHookForTests([&triggered](QMenu *menu, const QStringList &) {
        QTimer::singleShot(0, [] { closePopups(); });
        QAction *action = actionByObjectName(menu, QStringLiteral("favoritePinAction"));
        if (action && action->isEnabled()) {
            triggered = true;
            action->trigger();
        }
    });
    const auto restore = qScopeGuard([] { setContextMenuHookForTests({}); });
    const bool opened = openEmptyContextMenu(tab);
    QApplication::processEvents();
    return opened && triggered;
}

bool favoritePinActionEnabled(FileTab *tab)
{
    bool enabled = false;
    setContextMenuHookForTests([&enabled](QMenu *menu, const QStringList &) {
        QTimer::singleShot(0, [] { closePopups(); });
        QAction *action = actionByObjectName(menu, QStringLiteral("favoritePinAction"));
        enabled = action && action->isEnabled();
    });
    const auto restore = qScopeGuard([] { setContextMenuHookForTests({}); });
    openEmptyContextMenu(tab);
    QApplication::processEvents();
    return enabled;
}

bool triggerPlacesFavoriteAction(FileTab *tab, const QString &path, const QString &name)
{
    auto *places = tab->findChild<QListWidget *>(QStringLiteral("places"));
    QListWidgetItem *item = favoriteItem(places, path);
    if (!item)
        return false;
    places->setCurrentItem(item);
    bool triggered = false;
    setPlacesMenuHookForTests([&triggered, name](QMenu *menu, int) {
        QTimer::singleShot(0, [] { closePopups(); });
        QAction *action = actionByObjectName(menu, name);
        if (action && action->isEnabled()) {
            triggered = true;
            action->trigger();
        }
    });
    const auto restore = qScopeGuard([] { setPlacesMenuHookForTests({}); });
    const QRect rect = places->visualItemRect(item);
    QContextMenuEvent ev(QContextMenuEvent::Mouse, rect.center(),
                         places->viewport()->mapToGlobal(rect.center()));
    QApplication::sendEvent(places->viewport(), &ev);
    QApplication::processEvents();
    return triggered;
}

QListWidgetItem *sectionItem(QListWidget *places, const QString &group)
{
    if (!places)
        return nullptr;
    for (int i = 0; i < places->count(); ++i) {
        QListWidgetItem *item = places->item(i);
        if (item->data(FileTab::PlaceSectionRole).isValid()
            && item->data(FileTab::PlaceGroupRole).toString() == group)
            return item;
    }
    return nullptr;
}

QListWidgetItem *separatorItem(QListWidget *places)
{
    return sectionItem(places, QStringLiteral("separator"));
}

} // namespace

class MainWindowTest : public QObject
{
    Q_OBJECT

private slots:
    void homeEntryIsFirstAndUniqueAcrossPresetsAndEdits();
    void homeEntryOpensWithEnter();
    void homeRouteUpdatesToolbarAndBreadcrumb();
    void directHomeRouteUsesRealDirectoryAndTitle();
    void newTabAndWindowFromHomeUseRealDirectory();
    void favoritesSyncAcrossSidebarAndTabs();
    void upActionIsDisabledOnHome();
    void homeWidgetsInheritActivePalette();
    void homePageHidesPreviewPanel();
    void placesHighlightFollowsGoToBackForward();
    void placesHighlightUsesAncestorRules();
    void placesHighlightRejectsPrefixCollision();
    void placesHighlightClearsOutsideRegisteredPlaces();
    void breadcrumbFollowsActiveTab();
    void breadcrumbClickThenBackUsesActiveTabHistory();
    void overflowMenuKeepsCurrentAndNavigates();
    void overflowAndCurrentButtonFitInsideBar();
    void pathEditKeepsInvalidTextAndEscRestores();
    void tabChangeDiscardsPendingEdit();
    void tabBarHiddenWithSingleTab();
    void closingDownToOneTabHidesBarAgain();
    void zoomActionsReachActiveTab();
    void zoomShortcutsFireFromKeyboard();
    void zoomMenuItemsReachActiveTab();
    void shortcutsDialogListsZoomAlternatives();
    void zoomActionsApplyToAllTabs();
    void newTabInheritsCurrentZoom();
    void viewMenuSeparatesZoomFromGridLegends();
    void prismaIconResourcesAreEmbedded();
    void toolbarIconsFollowThemePalette();
    void menusUseRoundedPopupAttributes();
    void toolbarButtonsShareTokensAndActiveState();
    void systemPaletteChangeRetintsToolbarIcons();
    void shortcutActionsHaveReadableLabels();
    void viewModeSwitchesBothWaysFromToolbarAndContextMenu();
    void viewMenuSharesToolbarStateAcrossTabs();
    void sharedActionsSurviveToolbarRemoval();
    void onlyTwoMenusKeepEveryCommand();
    void newWindowForwardsEffectiveThemeFile();
    void narrowWindowKeepsActionsAndAncestors();
    void breadcrumbLimitPerPreset();
    void switchPresetResetsManualAdjustments();
    void restoreDefaultsPersistsAfterRestart();
    void previewTogglePersistsAfterRestart();
    void gridLegendActionsPersistAndApplyToTabs();
    void customizeActionOpensDialog();
    void customizeDialogPersistsManualAdjustments();
    void keyboardOpensMenusAt320InEveryPreset();
    void returnKeysDoNotReopenVisibleMenus();
    void tabsMenuUsesFullPathForDuplicates();
    void localDialogsHaveReadableText();
    void sortIsPerTabAndSurvivesRefresh();
    void paletteChangeKeepsMenusAndFocusReadable();
    void liveThemeReloadKeepsOpenMenuState();
    void pasteWithManagerKeepsResultsAfterTabSwitch();
    void closeOriginTabThenCancelPendingConflict();
    void closeWindowCancelsAndWaitsAsynchronously();
    void ownClipboardRewriteDoesNotConsumeNextBatch();
    void failedSourceRemovalKeepsClipboardUrlAndPublishedCopy();
    void operationsPanelActionTracksDockVisibility();
    void operationsPanelAppearsWithFirstBatch();
    void pasteDuringShutdownDoesNotReportStartedBatch();
    void favoritesAppearInAllTabsAndPresets();
    void compactShowsFavoritesSectionHideTab();
    void sidebarSeparatorReplacesSectionHeaders();
    void sidebarSeparatorOnlyWithVisibleFavorites();
    void sidebarSeparatorFollowsPalette();
    void brokenFavoriteAfterExternalRemoval();
    void mainwindowOpensWithCorruptedFavorites();
    void fixFromContextMenuUpdatesBothTabs();
    void fixActionDisabledWhenAlreadyFavorite();
    void moveAndRemoveFromPlacesMenuSyncTabs();
    void fixBrokenPathKeepsLabelAndPosition();
    void fixDuplicateShowsStatusAndKeepsItem();
    void dragReorderPersistsAndSyncsTabs();
    void nonFavoriteItemsRejectDragAndDrop();
    void favoritesSurviveRestart();
    void favoritesSectionTogglesFromKeyboard();
    void brokenFavoriteReachableByKeyboard();
    void altArrowKeepsSelectionOnFavorite();
    void favoritesDragStartsOnlyFromHandle();
    void validFavoriteOpensWithEnter();
    void recentesOpeningRegistersOnlyOnSuccess();
    void recentesOpeningRegistersViaLaunchAndGio();
    void recentesSidebarEntryIsUniqueAcrossPresetsAndEdits();
    void recentesPageNavigationInAllPresets();
    void recentesClearRequiresConfirmation();
    void recentesClearCancelKeepsHistory();
    void recentesRowShowsNameAndFolderAndCopiesPath();
    void recentesUnavailableEntryIsMarked();
    void themeMenuOffersThreeModes();
    void themeModeSwitchPersistsAndApplies();
    void newWindowDoesNotReactivatePreviousSourceAfterModeSwitch();
    void prismaCatalogActionsApplyPalette();
    void prismaImportPersistsAndApplies();
    void newWindowEnvironmentDropsInheritedShellFile();
    void newWindowSpawnsProgramWithDirectoryAndTheme();
    void themeEnvPrefersPrismaOverLegacy();
    void themeShellActionAvailableWithoutSavedFile();
    void cliThemeFileDoesNotOverwriteSavedMode();
    void interfacePresetKeepsThemeMode();
    void recentesSelectionAndScrollSurviveThemeModeSwitch();
    void recentesExecutableChooserLaunchAndCancel();
    void recentesCopyShortcutCopiesPath();
    void recentesTruncatedAtTwoEightyPixels();
    void trashRouteShowsTitleAndDisablesUp();
    void trashSupportsBothViews();
    void trashPlaceInSidebar();
    void trashLoadsWithoutManualServiceInjection();
};

void MainWindowTest::shortcutActionsHaveReadableLabels()
{
    MainWindow w(QDir::homePath());
    auto *focus = w.findChild<QAction *>(QStringLiteral("focusPathAction"));
    auto *close = w.findChild<QAction *>(QStringLiteral("closeTabAction"));
    QVERIFY(focus && close);
    QCOMPARE(focus->text(), QStringLiteral("Editar caminho"));
    QCOMPARE(close->text(), QStringLiteral("Fechar aba"));
    QCOMPARE(focus->shortcut(), QKeySequence(Qt::CTRL | Qt::Key_L));
    QCOMPARE(close->shortcut(), QKeySequence(Qt::CTRL | Qt::Key_W));
}

void MainWindowTest::viewModeSwitchesBothWaysFromToolbarAndContextMenu()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    MainWindow w(root.path());
    w.show();
    QApplication::processEvents();

    QAction *grid = w.findChild<QAction *>(QStringLiteral("gridViewAction"));
    QAction *list = w.findChild<QAction *>(QStringLiteral("listViewAction"));
    auto *tab = w.findChild<FileTab *>();
    QVERIFY(grid && list && tab);
    auto *stack = tab->findChild<QStackedWidget *>();
    QVERIFY(stack);

    auto verifyMode = [&](bool icons) {
        QCOMPARE(grid->isChecked(), icons);
        if (icons)
            QVERIFY(qobject_cast<QListView *>(stack->currentWidget()));
        else
            QVERIFY(qobject_cast<QTreeView *>(stack->currentWidget()));
    };
    grid->trigger();
    verifyMode(true);
    list->trigger();
    verifyMode(false);
    grid->trigger();
    verifyMode(true);

    auto switchFromContextMenu = [&](const QString &label) {
        bool triggered = false;
        setContextMenuHookForTests([&](QMenu *menu, const QStringList &) {
            QTimer::singleShot(0, [] { closePopups(); });
            QMenu *view = nullptr;
            for (QAction *action : menu->actions())
                if (action->text() == QStringLiteral("Exibir"))
                    view = action->menu();
            QAction *action = menuAction(view, label);
            if (action) {
                triggered = true;
                action->trigger();
            }
        });
        const auto restore = qScopeGuard([] { setContextMenuHookForTests({}); });
        QVERIFY(openEmptyContextMenu(tab));
        QApplication::processEvents();
        QVERIFY(triggered);
    };
    switchFromContextMenu(QStringLiteral("Lista detalhada"));
    verifyMode(false);
    switchFromContextMenu(QStringLiteral("Grade de ícones"));
    verifyMode(true);
}

void MainWindowTest::homePageHidesPreviewPanel()
{
    TempConfig config;
    QTemporaryDir dir;
    MainWindow w(dir.path());
    w.show();
    auto *tab = w.findChild<FileTab *>();
    auto *panel = tab->findChild<QWidget *>(QStringLiteral("previewPanel"));
    QVERIFY(panel);

    w.applyUiPreferences(defaultUiPreferences(UiPreset::Advanced));
    QVERIFY2(panel->isVisible(), "prévia da Avançada não está visível na pasta real");
    tab->goTo(FileTab::HomeRoute);
    QVERIFY2(!panel->isVisible(), "prévia vazia permanece visível na página Início");
    tab->goTo(QDir::cleanPath(dir.path()));
    QVERIFY2(panel->isVisible(), "prévia não voltou ao sair do Início");
}

void MainWindowTest::placesHighlightFollowsGoToBackForward()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString home = QDir(root.path()).filePath(QStringLiteral("home"));
    const QString documents = QDir(root.path()).filePath(QStringLiteral("Documentos"));
    const QString nested = documents + QStringLiteral("/projeto");
    QVERIFY(QDir().mkpath(home));
    QVERIFY(QDir().mkpath(nested));
    setPlacesForTests({home, documents});
    QScopeGuard restore([] { setPlacesForTests({}); });

    FileTab tab(home);
    auto *tree = tab.findChild<QTreeView *>();
    QVERIFY(tree);
    QCOMPARE(selectedPlacePath(&tab), home);

    tab.goTo(nested);
    QCOMPARE(tab.currentPath(), nested);
    QCOMPARE(selectedPlacePath(&tab), documents);
    QVERIFY(!tree->selectionModel()->hasSelection());
    QVERIFY(tab.canGoBack());
    QVERIFY(!tab.canGoForward());

    tab.back();
    QCOMPARE(tab.currentPath(), home);
    QCOMPARE(selectedPlacePath(&tab), home);
    QVERIFY(!tab.canGoBack());
    QVERIFY(tab.canGoForward());

    tab.forward();
    QCOMPARE(tab.currentPath(), nested);
    QCOMPARE(selectedPlacePath(&tab), documents);
    QVERIFY(!tree->selectionModel()->hasSelection());
    QVERIFY(tab.canGoBack());
    QVERIFY(!tab.canGoForward());
}

void MainWindowTest::placesHighlightUsesAncestorRules()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString home = QDir(root.path()).filePath(QStringLiteral("home"));
    const QString documents = QDir(root.path()).filePath(QStringLiteral("Documentos"));
    const QString project = documents + QStringLiteral("/projeto");
    QVERIFY(QDir().mkpath(home));
    QVERIFY(QDir().mkpath(project + QStringLiteral("/sub")));
    QVERIFY(QDir().mkpath(home + QStringLiteral("/outro")));
    setPlacesForTests({home, documents, project});
    QScopeGuard restore([] { setPlacesForTests({}); });

    FileTab tab(home);
    tab.goTo(project + QStringLiteral("/sub"));
    QCOMPARE(selectedPlacePath(&tab), project);

    tab.goTo(home + QStringLiteral("/outro"));
    QCOMPARE(selectedPlacePath(&tab), home);

    tab.goTo(QStringLiteral("/"));
    QCOMPARE(tab.currentPath(), QStringLiteral("/"));
    QCOMPARE(selectedPlacePath(&tab), QStringLiteral("/"));
}

void MainWindowTest::placesHighlightRejectsPrefixCollision()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString home = QDir(root.path()).filePath(QStringLiteral("home"));
    const QString documents = QDir(root.path()).filePath(QStringLiteral("Documentos"));
    const QString documents2 = QDir(root.path()).filePath(QStringLiteral("Documentos2"));
    QVERIFY(QDir().mkpath(home));
    QVERIFY(QDir().mkpath(documents));
    QVERIFY(QDir().mkpath(documents2));
    setPlacesForTests({home, documents});
    QScopeGuard restore([] { setPlacesForTests({}); });

    FileTab tab(home);
    tab.goTo(documents2);
    QCOMPARE(tab.currentPath(), documents2);
    QVERIFY(!hasSelectedPlace(&tab));
    QVERIFY(selectedPlacePath(&tab) != documents);
}

void MainWindowTest::placesHighlightClearsOutsideRegisteredPlaces()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString home = QDir(root.path()).filePath(QStringLiteral("home"));
    const QString documents = QDir(root.path()).filePath(QStringLiteral("Documentos"));
    QVERIFY(QDir().mkpath(home));
    QVERIFY(QDir().mkpath(documents));
    QVERIFY(QDir(QStringLiteral("/etc")).exists());
    setPlacesForTests({home, documents});
    QScopeGuard restore([] { setPlacesForTests({}); });

    FileTab tab(home);
    QVERIFY(hasSelectedPlace(&tab));

    tab.goTo(QStringLiteral("/etc"));
    QCOMPARE(tab.currentPath(), QStringLiteral("/etc"));
    QVERIFY(!hasSelectedPlace(&tab));
    QVERIFY(tab.canGoBack());
}

void MainWindowTest::breadcrumbFollowsActiveTab()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString base = root.path();
    const QString home = QDir(base).filePath(QStringLiteral("home"));
    const QString documents = QDir(base).filePath(QStringLiteral("Documentos"));
    const QString project = documents + QStringLiteral("/projeto");
    const QString downloads = QDir(base).filePath(QStringLiteral("Downloads"));
    const QString downloadTest = downloads + QStringLiteral("/teste");
    QVERIFY(QDir().mkpath(home));
    QVERIFY(QDir().mkpath(project));
    QVERIFY(QDir().mkpath(downloadTest));
    setPlacesForTests({home, documents, downloads});
    QScopeGuard restore([] { setPlacesForTests({}); });

    MainWindow w(project);
    w.show();
    QApplication::processEvents();
    QCOMPARE(lastBreadcrumbPath(&w), project);

    auto *tabs = w.findChild<QTabWidget *>();
    QVERIFY(tabs);
    QAction *newTab = findAction(&w, QStringLiteral("Nova aba"));
    QVERIFY(newTab);
    newTab->trigger();
    QCOMPARE(tabs->count(), 2);
    auto *tab1 = static_cast<FileTab *>(tabs->widget(1));
    tab1->goTo(downloadTest);
    QApplication::processEvents();
    QCOMPARE(lastBreadcrumbPath(&w), downloadTest);

    tabs->setCurrentIndex(0);
    QApplication::processEvents();
    QCOMPARE(lastBreadcrumbPath(&w), project);
    QCOMPARE(selectedPlacePath(tabs->widget(0)), documents);

    tabs->setCurrentIndex(1);
    QApplication::processEvents();
    QCOMPARE(lastBreadcrumbPath(&w), downloadTest);
    QCOMPARE(selectedPlacePath(tabs->widget(1)), downloads);
}

void MainWindowTest::breadcrumbClickThenBackUsesActiveTabHistory()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString base = root.path();
    const QString home = QDir(base).filePath(QStringLiteral("home"));
    const QString documents = QDir(base).filePath(QStringLiteral("Documentos"));
    const QString nested = documents + QStringLiteral("/projeto/sub");
    const QString downloadTest = QDir(base).filePath(QStringLiteral("Downloads/teste"));
    QVERIFY(QDir().mkpath(home));
    QVERIFY(QDir().mkpath(nested));
    QVERIFY(QDir().mkpath(downloadTest));
    setPlacesForTests({home, documents});
    QScopeGuard restore([] { setPlacesForTests({}); });

    MainWindow w(documents);
    w.show();
    QApplication::processEvents();
    auto *tabs = w.findChild<QTabWidget *>();
    QVERIFY(tabs);
    auto *tab0 = static_cast<FileTab *>(tabs->widget(0));

    QAction *newTab = findAction(&w, QStringLiteral("Nova aba"));
    QVERIFY(newTab);
    newTab->trigger();
    auto *tab1 = static_cast<FileTab *>(tabs->widget(1));
    tab1->goTo(downloadTest);
    tabs->setCurrentIndex(0);
    QApplication::processEvents();

    tab0->goTo(nested);
    QToolButton *documentsButton = nullptr;
    for (QToolButton *b : breadcrumbButtons(&w))
        if (b->property("path").toString() == documents)
            documentsButton = b;
    QVERIFY(documentsButton);
    QTest::mouseClick(documentsButton, Qt::LeftButton);
    QCOMPARE(tab0->currentPath(), documents);

    QAction *back = findAction(&w, QStringLiteral("Voltar"));
    QVERIFY(back);
    back->trigger();
    QCOMPARE(tab0->currentPath(), nested);
    QCOMPARE(tab0->canGoForward(), true);
    QCOMPARE(tab1->currentPath(), downloadTest);
}

void MainWindowTest::overflowMenuKeepsCurrentAndNavigates()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString home = QDir(root.path()).filePath(QStringLiteral("home"));
    const QString documents = QDir(root.path()).filePath(QStringLiteral("Documentos"));
    QVERIFY(QDir().mkpath(home));
    QVERIFY(QDir().mkpath(documents));
    setPlacesForTests({home, documents});
    QScopeGuard restore([] { setPlacesForTests({}); });

    MainWindow w(documents);
    w.resize(420, 600);
    w.show();
    QApplication::processEvents();

    const QString deep = documents + QStringLiteral("/a/b/c/d/com espaços");
    QVERIFY(QDir().mkpath(deep));
    auto *tabs = w.findChild<QTabWidget *>();
    QVERIFY(tabs);
    auto *tab = static_cast<FileTab *>(tabs->widget(0));
    tab->goTo(deep);
    QApplication::processEvents();

    auto *overflow = w.findChild<QToolButton *>(QStringLiteral("breadcrumbOverflow"));
    QVERIFY(overflow);
    QMenu *menu = overflow->menu();
    QVERIFY(menu);

    QStringList visiblePaths;
    for (QToolButton *b : breadcrumbButtons(&w))
        if (b->isVisible())
            visiblePaths << b->property("path").toString();
    QStringList menuPaths;
    for (QAction *a : menu->actions())
        menuPaths << a->data().toString();

    const QStringList ancestors = {
        QStringLiteral("/"), documents,
        documents + QStringLiteral("/a"), documents + QStringLiteral("/a/b"),
        documents + QStringLiteral("/a/b/c"), documents + QStringLiteral("/a/b/c/d")
    };
    for (const QString &p : ancestors)
        QVERIFY2(visiblePaths.contains(p) || menuPaths.contains(p), qPrintable("ancestral ausente: " + p));
    QVERIFY2(visiblePaths.contains(deep), "a pasta atual precisa estar visível");
    QVERIFY(menuPaths.contains(documents));

    QAction *documentsAction = nullptr;
    for (QAction *a : menu->actions())
        if (a->data().toString() == documents)
            documentsAction = a;
    QVERIFY(documentsAction);
    documentsAction->trigger();
    QCOMPARE(tab->currentPath(), documents);

    for (QToolButton *b : breadcrumbButtons(&w))
        QVERIFY(!b->property("path").toString().isEmpty());
}

void MainWindowTest::overflowAndCurrentButtonFitInsideBar()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString home = QDir(root.path()).filePath(QStringLiteral("home"));
    const QString documents = QDir(root.path()).filePath(QStringLiteral("Documentos"));
    QVERIFY(QDir().mkpath(home));
    QVERIFY(QDir().mkpath(documents));
    setPlacesForTests({home, documents});
    QScopeGuard restore([] { setPlacesForTests({}); });

    MainWindow w(documents);
    w.show();
    QApplication::processEvents();

    const QString deep = documents + QStringLiteral("/a/b/c/d/e/f/g/h");
    QVERIFY(QDir().mkpath(deep));
    auto *tabs = w.findChild<QTabWidget *>();
    QVERIFY(tabs);
    static_cast<FileTab *>(tabs->widget(0))->goTo(deep);
    QApplication::processEvents();

    auto *overflow = w.findChild<QToolButton *>(QStringLiteral("breadcrumbOverflow"));
    QVERIFY(overflow);
    QWidget *bar = overflow->parentWidget();
    QVERIFY(bar);

    for (int width : {430, 420, 410, 400, 398, 396, 394, 392, 390, 388, 386, 384, 382, 380, 370}) {
        w.resize(width, 600);
        QApplication::processEvents();
        QVERIFY(overflow->isVisible());
        auto *layout = qobject_cast<QHBoxLayout *>(bar->layout());
        QVERIFY(layout);
        int used = 0;
        int items = 0;
        for (QToolButton *b : breadcrumbButtons(&w)) {
            if (!b->isVisible())
                continue;
            used += b->sizeHint().width();
            ++items;
        }
        used += overflow->sizeHint().width();
        ++items;
        used += layout->spacing() * (items - 1);
        const int margins = layout->contentsMargins().left() + layout->contentsMargins().right();
        constexpr int layoutCompression = 4; // o layout comprime o último QToolButton em até 4 px
        QVERIFY2(used <= bar->width() - margins + layoutCompression,
                 qPrintable("largura " + QString::number(width) + ": breadcrumb excede a barra: "
                            + QString::number(used) + " > "
                            + QString::number(bar->width() - margins + layoutCompression)));

        QToolButton *current = nullptr;
        for (QToolButton *b : breadcrumbButtons(&w))
            if (b->property("path").toString() == deep)
                current = b;
        QVERIFY(current);
        QVERIFY(current->isVisible());

        for (QToolButton *b : {overflow, current}) {
            QVERIFY2(b->geometry().left() >= 0,
                     qPrintable("largura " + QString::number(width) + ": botão começa fora da barra: " + b->text()));
            QVERIFY2(b->geometry().right() <= bar->width(),
                     qPrintable("largura " + QString::number(width) + ": botão termina fora da barra: " + b->text()));
        }
    }
}

void MainWindowTest::pathEditKeepsInvalidTextAndEscRestores()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString home = QDir(root.path()).filePath(QStringLiteral("home"));
    const QString project = QDir(root.path()).filePath(QStringLiteral("Documentos/projeto"));
    QVERIFY(QDir().mkpath(home));
    QVERIFY(QDir().mkpath(project));
    setPlacesForTests({home});
    QScopeGuard restore([] { setPlacesForTests({}); });

    MainWindow w(home);
    w.show();
    QApplication::processEvents();
    auto *tabs = w.findChild<QTabWidget *>();
    QVERIFY(tabs);
    auto *tab = static_cast<FileTab *>(tabs->widget(0));
    auto *edit = w.findChild<QLineEdit *>(QStringLiteral("pathEdit"));
    QVERIFY(edit);
    QVERIFY(edit->isHidden());

    QTest::keyClick(&w, Qt::Key_L, Qt::ControlModifier);
    QVERIFY(edit->isVisible());
    QVERIFY(edit->hasFocus());
    QCOMPARE(edit->selectedText(), edit->text());

    QTest::keyClicks(edit, project);
    QTest::keyClick(edit, Qt::Key_Return);
    QApplication::processEvents();
    QCOMPARE(tab->currentPath(), project);
    QVERIFY(edit->isHidden());
    QCOMPARE(lastBreadcrumbPath(&w), project);

    const bool backBefore = tab->canGoBack();
    QTest::keyClick(&w, Qt::Key_L, Qt::ControlModifier);
    const QString invalid = root.path() + QStringLiteral("/nao-existe-fm");
    QTest::keyClicks(edit, invalid);
    QTest::keyClick(edit, Qt::Key_Return);
    QApplication::processEvents();
    QVERIFY(edit->isVisible());
    QCOMPARE(edit->text(), invalid);
    QCOMPARE(tab->currentPath(), project);
    QCOMPARE(tab->canGoBack(), backBefore);
    QVERIFY(w.statusBar()->currentMessage().contains(QStringLiteral("Pasta inválida")));

    QTest::keyClick(edit, Qt::Key_Escape);
    QApplication::processEvents();
    QVERIFY(edit->isHidden());
    QCOMPARE(lastBreadcrumbPath(&w), project);

    QAction *back = findAction(&w, QStringLiteral("Voltar"));
    QAction *forward = findAction(&w, QStringLiteral("Avançar"));
    QVERIFY(back);
    QVERIFY(forward);
    back->trigger();
    QCOMPARE(tab->currentPath(), home);
    forward->trigger();
    QCOMPARE(tab->currentPath(), project);
}

void MainWindowTest::tabChangeDiscardsPendingEdit()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString home = QDir(root.path()).filePath(QStringLiteral("home"));
    const QString downloadTest = QDir(root.path()).filePath(QStringLiteral("Downloads/teste"));
    QVERIFY(QDir().mkpath(home));
    QVERIFY(QDir().mkpath(downloadTest));
    setPlacesForTests({home});
    QScopeGuard restore([] { setPlacesForTests({}); });

    MainWindow w(home);
    w.show();
    QApplication::processEvents();
    auto *tabs = w.findChild<QTabWidget *>();
    QVERIFY(tabs);
    auto *tab0 = static_cast<FileTab *>(tabs->widget(0));
    auto *edit = w.findChild<QLineEdit *>(QStringLiteral("pathEdit"));
    QVERIFY(edit);

    QAction *newTab = findAction(&w, QStringLiteral("Nova aba"));
    QVERIFY(newTab);
    newTab->trigger();
    auto *tab1 = static_cast<FileTab *>(tabs->widget(1));
    tab1->goTo(downloadTest);
    tabs->setCurrentIndex(0);
    QApplication::processEvents();

    QTest::keyClick(&w, Qt::Key_L, Qt::ControlModifier);
    QTest::keyClicks(edit, downloadTest);
    QCOMPARE(edit->text(), downloadTest);
    tabs->setCurrentIndex(1);
    QApplication::processEvents();

    QVERIFY(edit->isHidden());
    QCOMPARE(lastBreadcrumbPath(&w), downloadTest);
    QCOMPARE(edit->text(), downloadTest);

    QTest::keyClick(&w, Qt::Key_Return);
    QApplication::processEvents();
    QCOMPARE(tab0->currentPath(), home);
    QCOMPARE(tab1->currentPath(), downloadTest);
}

void MainWindowTest::tabBarHiddenWithSingleTab()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(QDir().mkpath(root.path()));

    MainWindow w(root.path());
    w.show();
    QApplication::processEvents();

    auto *tabs = w.findChild<QTabWidget *>();
    QVERIFY(tabs);
    auto *bar = tabs->tabBar();
    QVERIFY(bar);
    QCOMPARE(tabs->count(), 1);
    QVERIFY(!bar->isVisible());

    QAction *newTab = findAction(&w, QStringLiteral("Nova aba"));
    QVERIFY(newTab);
    QVERIFY(newTab->isVisible());
    newTab->trigger();
    QApplication::processEvents();
    QCOMPARE(tabs->count(), 2);
    QVERIFY(bar->isVisible());
}

void MainWindowTest::closingDownToOneTabHidesBarAgain()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(QDir().mkpath(root.path()));

    MainWindow w(root.path());
    w.show();
    QApplication::processEvents();

    auto *tabs = w.findChild<QTabWidget *>();
    QVERIFY(tabs);
    auto *bar = tabs->tabBar();
    QVERIFY(bar);
    QAction *newTab = findAction(&w, QStringLiteral("Nova aba"));
    QVERIFY(newTab);
    newTab->trigger();
    newTab->trigger();
    QApplication::processEvents();
    QCOMPARE(tabs->count(), 3);
    QVERIFY(bar->isVisible());

    tabs->setCurrentIndex(2);
    tabs->tabBar()->tabCloseRequested(2);
    QApplication::processEvents();
    QCOMPARE(tabs->count(), 2);
    QVERIFY(bar->isVisible());

    tabs->setCurrentIndex(1);
    tabs->tabBar()->tabCloseRequested(1);
    QApplication::processEvents();
    QCOMPARE(tabs->count(), 1);
    QVERIFY(!bar->isVisible());
    QVERIFY(newTab->isVisible());
}

void MainWindowTest::zoomActionsReachActiveTab()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(QDir().mkpath(root.path()));

    MainWindow w(root.path());
    w.show();
    QApplication::processEvents();

    auto *tabs = w.findChild<QTabWidget *>();
    QVERIFY(tabs);
    auto *tab = static_cast<FileTab *>(tabs->widget(0));
    QVERIFY(tab);
    QCOMPARE(tab->zoom(), 100);

    QAction *zoomIn = findAction(&w, QStringLiteral("Aumentar zoom"));
    QVERIFY(zoomIn);
    zoomIn->trigger();
    QApplication::processEvents();
    QVERIFY(tab->zoom() > 100);

    QAction *zoomOut = findAction(&w, QStringLiteral("Diminuir zoom"));
    QVERIFY(zoomOut);
    zoomOut->trigger();
    QCOMPARE(tab->zoom(), 100);

    QAction *zoomReset = findAction(&w, QStringLiteral("Zoom original"));
    QVERIFY(zoomReset);
    tab->setZoom(200);
    zoomReset->trigger();
    QCOMPARE(tab->zoom(), 100);
}

void MainWindowTest::zoomShortcutsFireFromKeyboard()
{
    TempConfig config;
    QTemporaryDir root;
    QVERIFY(root.isValid());
    for (const QString &name : {QStringLiteral("a.txt"), QStringLiteral("b.txt"),
                                QStringLiteral("c.txt")}) {
        QFile f(root.filePath(name));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("x");
    }

    MainWindow w(root.path());
    w.resize(1000, 700);
    w.show();
    QVERIFY(QTest::qWaitForWindowExposed(&w));
    w.activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(&w));
    QApplication::processEvents();

    auto *tabs = w.findChild<QTabWidget *>();
    QVERIFY(tabs);
    auto *tab = static_cast<FileTab *>(tabs->widget(0));
    QVERIFY(tab);
    auto *listAct = w.findChild<QAction *>(QStringLiteral("listViewAction"));
    auto *gridAct = w.findChild<QAction *>(QStringLiteral("gridViewAction"));
    QVERIFY(listAct && gridAct);

    struct Combo {
        const char *label;
        Qt::Key key;
        Qt::KeyboardModifiers mods;
        int expected;
    };
    const Combo combos[] = {
        {"Ctrl++", Qt::Key_Plus, Qt::ControlModifier, 125},
        {"Ctrl+=", Qt::Key_Equal, Qt::ControlModifier, 125},
        {"Ctrl+Num++", Qt::Key_Plus, Qt::ControlModifier | Qt::KeypadModifier, 125},
        {"Ctrl+-", Qt::Key_Minus, Qt::ControlModifier, 75},
        {"Ctrl+Num+-", Qt::Key_Minus, Qt::ControlModifier | Qt::KeypadModifier, 75},
        {"Ctrl+0", Qt::Key_0, Qt::ControlModifier, 100},
    };

    QStringList failures;
    for (const QString &preset : {QStringLiteral("Equilibrada"), QStringLiteral("Compacta")}) {
        QVERIFY2(choosePreset(&w, preset), qPrintable(preset));
        QApplication::processEvents();
        for (bool grid : {false, true}) {
            (grid ? gridAct : listAct)->trigger();
            QApplication::processEvents();
            auto *view = tab->findChild<QAbstractItemView *>(
                grid ? QStringLiteral("fileIcons") : QStringLiteral("fileList"));
            QVERIFY2(view && view->isVisible(), "vista de arquivos nao localizada");
            view->setFocus(Qt::OtherFocusReason);
            QApplication::processEvents();
            for (const Combo &combo : combos) {
                tab->setZoom(combo.expected == 100 ? 150 : 100);
                QApplication::processEvents();
                QTest::keyClick(w.windowHandle(), combo.key, combo.mods);
                QApplication::processEvents();
                if (tab->zoom() != combo.expected) {
                    failures << QStringLiteral("%1/%2/%3: esperado %4, obtido %5")
                                    .arg(preset,
                                         grid ? QStringLiteral("grade") : QStringLiteral("lista"),
                                         QLatin1String(combo.label))
                                    .arg(combo.expected)
                                    .arg(tab->zoom());
                }
            }
        }
    }
    QVERIFY2(failures.isEmpty(), qPrintable(failures.join(QStringLiteral(" | "))));
}

void MainWindowTest::shortcutsDialogListsZoomAlternatives()
{
    TempConfig config;
    QTemporaryDir root;
    QVERIFY(QDir().mkpath(root.path()));

    MainWindow w(root.path());
    w.show();
    QVERIFY(QTest::qWaitForWindowExposed(&w));
    auto *shortcuts = w.findChild<QAction *>(QStringLiteral("shortcutsAction"));
    QVERIFY(shortcuts);

    QString text;
    QTimer::singleShot(0, [&text] {
        for (QWidget *widget : QApplication::topLevelWidgets()) {
            if (auto *box = qobject_cast<QMessageBox *>(widget)) {
                text = box->text();
                box->accept();
                return;
            }
        }
    });
    shortcuts->trigger();

    QVERIFY2(text.contains(QStringLiteral("Aumentar zoom")), qPrintable(text));
    QVERIFY2(text.contains(QStringLiteral("Ctrl++")), qPrintable(text));
    QVERIFY2(text.contains(QStringLiteral("Ctrl+=")), qPrintable(text));
    QVERIFY2(text.contains(QStringLiteral("Diminuir zoom")), qPrintable(text));
    QVERIFY2(text.contains(QStringLiteral("Ctrl+-")), qPrintable(text));
}

void MainWindowTest::zoomMenuItemsReachActiveTab()
{
    TempConfig config;
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QFile file(root.filePath(QStringLiteral("a.txt")));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("x");
    file.close();

    MainWindow w(root.path());
    w.show();
    QVERIFY(QTest::qWaitForWindowExposed(&w));
    QApplication::processEvents();

    auto *tabs = w.findChild<QTabWidget *>();
    QVERIFY(tabs);
    auto *tab = static_cast<FileTab *>(tabs->widget(0));
    QVERIFY(tab);
    auto *menu = w.findChild<QMenu *>(QStringLiteral("viewMenu"));
    QVERIFY(menu);
    auto *zoomIn = menuAction(menu, QStringLiteral("Aumentar zoom"));
    auto *zoomOut = menuAction(menu, QStringLiteral("Diminuir zoom"));
    auto *zoomReset = menuAction(menu, QStringLiteral("Zoom original"));
    QVERIFY(zoomIn && zoomOut && zoomReset);

    auto activate = [menu](QAction *action) {
        menu->setActiveAction(action);
        QTest::keyClick(menu, Qt::Key_Return);
        QApplication::processEvents();
    };

    QCOMPARE(tab->zoom(), 100);
    activate(zoomIn);
    QCOMPARE(tab->zoom(), 125);
    activate(zoomOut);
    QCOMPARE(tab->zoom(), 100);
    tab->setZoom(200);
    activate(zoomReset);
    QCOMPARE(tab->zoom(), 100);
}

void MainWindowTest::zoomActionsApplyToAllTabs()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(QDir().mkpath(root.path()));

    MainWindow w(root.path());
    w.show();
    QApplication::processEvents();

    auto *tabs = w.findChild<QTabWidget *>();
    QVERIFY(tabs);
    QAction *newTab = findAction(&w, QStringLiteral("Nova aba"));
    QVERIFY(newTab);
    newTab->trigger();
    QApplication::processEvents();
    QCOMPARE(tabs->count(), 2);

    QAction *zoomIn = findAction(&w, QStringLiteral("Aumentar zoom"));
    QVERIFY(zoomIn);
    zoomIn->trigger();
    QApplication::processEvents();

    for (int i = 0; i < tabs->count(); ++i) {
        auto *tab = static_cast<FileTab *>(tabs->widget(i));
        QVERIFY2(tab->zoom() > 100, qPrintable(QString("aba %1 ficou com zoom %2").arg(i).arg(tab->zoom())));
    }
}

void MainWindowTest::newTabInheritsCurrentZoom()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(QDir().mkpath(root.path()));

    MainWindow w(root.path());
    w.show();
    QApplication::processEvents();

    auto *tabs = w.findChild<QTabWidget *>();
    QVERIFY(tabs);
    QAction *zoomIn = findAction(&w, QStringLiteral("Aumentar zoom"));
    QVERIFY(zoomIn);
    QAction *newTab = findAction(&w, QStringLiteral("Nova aba"));
    QVERIFY(newTab);

    zoomIn->trigger();
    QApplication::processEvents();
    QCOMPARE(static_cast<FileTab *>(tabs->widget(0))->zoom(), 125);

    newTab->trigger();
    QApplication::processEvents();
    QCOMPARE(tabs->count(), 2);
    auto *second = static_cast<FileTab *>(tabs->widget(1));
    QCOMPARE(second->zoom(), 125);

    zoomIn->trigger();
    QApplication::processEvents();
    QCOMPARE(static_cast<FileTab *>(tabs->widget(0))->zoom(), 150);
    QCOMPARE(second->zoom(), 150);
}

void MainWindowTest::viewMenuSeparatesZoomFromGridLegends()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString home = QDir(root.path()).filePath(QStringLiteral("home"));
    QVERIFY(QDir().mkpath(home));

    MainWindow w(home);
    auto *menu = w.findChild<QMenu *>(QStringLiteral("viewMenu"));
    QVERIFY(menu);
    auto *zoomOut = findAction(&w, QStringLiteral("Diminuir zoom"));
    auto *zoomIn = findAction(&w, QStringLiteral("Aumentar zoom"));
    auto *zoomReset = findAction(&w, QStringLiteral("Zoom original"));
    auto *size = findAction(&w, QStringLiteral("Mostrar tamanho na grade"));
    auto *date = findAction(&w, QStringLiteral("Mostrar data na grade"));
    QVERIFY(zoomOut && zoomIn && zoomReset && size && date);

    const QStringList labels = viewMenuLabels(menu);
    const QStringList expectedTail{zoomOut->text(), zoomIn->text(), zoomReset->text(),
                                   QStringLiteral("---"), size->text(), date->text()};
    QVERIFY(labels.size() >= expectedTail.size());
    QCOMPARE(labels.mid(labels.size() - expectedTail.size()), expectedTail);
}

void MainWindowTest::prismaIconResourcesAreEmbedded()
{
    QVERIFY(QFile::exists(QStringLiteral(":/icons/back.svg")));

    const QIcon icon = PrismaIcons::icon(QStringLiteral("back"));
    QVERIFY(!icon.isNull());
    const QPixmap pixmap = icon.pixmap(24, 24);
    QVERIFY(!pixmap.isNull());

    const QImage image = pixmap.toImage();
    const QColor expected = QApplication::palette().color(QPalette::ButtonText);
    bool tinted = false;
    for (int y = 0; y < image.height() && !tinted; ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor color = image.pixelColor(x, y);
            // QIcon may round RGB components when converting the pixmap.
            if (color.alpha() > 200
                && qAbs(color.red() - expected.red()) <= 4
                && qAbs(color.green() - expected.green()) <= 4
                && qAbs(color.blue() - expected.blue()) <= 4) {
                tinted = true;
                break;
            }
        }
    }
    QVERIFY(tinted);

    QVERIFY(PrismaIcons::icon(QStringLiteral("nao-existe")).isNull());
}

void MainWindowTest::toolbarIconsFollowThemePalette()
{
    TempConfig config;
    const QPalette originalPalette = qApp->palette();
    const QString originalStyle = qApp->styleSheet();
    const auto restore = qScopeGuard([&originalPalette, &originalStyle] {
        qApp->setPalette(originalPalette);
        qApp->setStyleSheet(originalStyle);
        PrismaIcons::clearCache();
    });
    MainWindow w(QDir::homePath());
    w.show();

    QAction *back = findAction(&w, QStringLiteral("Voltar"));
    QVERIFY(back);
    QVERIFY(!back->icon().isNull());
    const QImage before = back->icon().pixmap(24, 24).toImage();

    auto *menu = w.findChild<QMenu *>(QStringLiteral("themeMenu"));
    QVERIFY(menu);
    menuAction(menu, QStringLiteral("Nord"))->trigger();
    QApplication::processEvents();

    const QImage after = back->icon().pixmap(24, 24).toImage();
    QVERIFY(before != after);

    const QColor expected = QApplication::palette().color(QPalette::ButtonText);
    bool tinted = false;
    for (int y = 0; y < after.height() && !tinted; ++y) {
        for (int x = 0; x < after.width(); ++x) {
            const QColor color = after.pixelColor(x, y);
            if (color.alpha() > 200 && color.rgb() == expected.rgb()) {
                tinted = true;
                break;
            }
        }
    }
    QVERIFY(tinted);
}

void MainWindowTest::menusUseRoundedPopupAttributes()
{
    TempConfig config;
    MainWindow w(QDir::homePath());
    w.show();

    for (const QString &name : {QStringLiteral("filesMenu"), QStringLiteral("viewMenu"),
                                QStringLiteral("interfaceMenu"), QStringLiteral("appearanceMenu"),
                                QStringLiteral("themeMenu"), QStringLiteral("showAllTabsMenu")}) {
        auto *menu = w.findChild<QMenu *>(name);
        QVERIFY2(menu, qPrintable(name));
        QVERIFY2(menu->testAttribute(Qt::WA_TranslucentBackground), qPrintable(name));
        QVERIFY2(menu->windowFlags().testFlag(Qt::FramelessWindowHint), qPrintable(name));
        // Realce dos itens animado (hover 120 ms), não o ::selected do QSS.
        // O QSS do app embrulha o estilo (QStyleSheetStyle): desembrulhar a
        // cadeia até encontrar o MenuHoverStyle.
    }
    // O realce animado vive na base da cadeia: o QSS embrulha o estilo do app
    // (QStyleSheetStyle), e ele delega a pintura dos itens para cá.
    QVERIFY2(qobject_cast<MenuHoverStyle *>(qApp->style()),
             "MenuHoverStyle não instalado no estilo do app");
}

void MainWindowTest::toolbarButtonsShareTokensAndActiveState()
{
    TempConfig config;
    MainWindow w(QDir::homePath());
    w.show();

    // Botões que criamos levam o mesmo raio e altura dos tokens.
    for (const QString &name : {QStringLiteral("filesMenuButton"),
                                QStringLiteral("viewMenuButton"),
                                QStringLiteral("createButton"),
                                QStringLiteral("breadcrumbOverflow")}) {
        auto *button = w.findChild<PrismaToolButton *>(name);
        QVERIFY2(button, qPrintable(name));
        QCOMPARE(button->minimumHeight(), PrismaStyle::buttonMinHeight());
    }
    // Lista/Grade são PrismaToolButton: o ativo persiste sem ponteiro.
    auto *list = w.findChild<QAction *>(QStringLiteral("listViewAction"));
    auto *icons = w.findChild<QAction *>(QStringLiteral("gridViewAction"));
    QVERIFY(list && icons);
    QList<PrismaToolButton *> viewButtons;
    for (auto *b : w.findChildren<PrismaToolButton *>()) {
        if (b->defaultAction() == list || b->defaultAction() == icons)
            viewButtons.append(b);
    }
    QCOMPARE(viewButtons.size(), 2);
    icons->trigger();
    QTest::qWait(250);
    for (auto *b : viewButtons) {
        const bool active = b->defaultAction() == icons;
        QCOMPARE(b->activeProgress(), active ? 1.0 : 0.0);
        // Sem ponteiro sobre o botão, o ativo continua no lugar.
        QCOMPARE(b->isActive(), active);
    }

    // Preferência de animações aparece no menu Aparência e respeita o gate.
    auto *animations = w.findChild<QAction *>(QStringLiteral("animationsAction"));
    QVERIFY(animations);
    QVERIFY(animations->isCheckable());
    QCOMPARE(animations->isChecked(), PrismaMotion::preferenceEnabled());
}

void MainWindowTest::systemPaletteChangeRetintsToolbarIcons()
{
    TempConfig config;
    const QPalette originalPalette = qApp->palette();
    const QString originalStyle = qApp->styleSheet();
    const auto restore = qScopeGuard([&originalPalette, &originalStyle] {
        qApp->setPalette(originalPalette);
        qApp->setStyleSheet(originalStyle);
        PrismaIcons::clearCache();
    });

    ThemeManager theme;
    MainWindow w(QDir::homePath());
    w.setThemeManager(&theme);
    w.show();

    QAction *back = findAction(&w, QStringLiteral("Voltar"));
    QVERIFY(back);
    QVERIFY(!back->icon().isNull());

    QPalette changed = qApp->palette();
    changed.setColor(QPalette::ButtonText, QColor(QStringLiteral("#12ab34")));
    changed.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(QStringLiteral("#8899aa")));
    qApp->setPalette(changed);
    QApplication::processEvents();

    const QColor expected = QApplication::palette().color(QPalette::ButtonText);
    const QColor expectedDisabled =
        QApplication::palette().color(QPalette::Disabled, QPalette::ButtonText);
    QCOMPARE(expected, QColor(QStringLiteral("#12ab34")));
    QCOMPARE(expectedDisabled, QColor(QStringLiteral("#8899aa")));

    // QIcon::pixmap pode converter a cor para o espaço do dispositivo; tolerar
    // alguns níveis mantém o teste estável sem aceitar a cor antiga.
    const auto close = [](const QColor &a, const QColor &b, int tolerance) {
        return qAbs(a.red() - b.red()) <= tolerance
            && qAbs(a.green() - b.green()) <= tolerance
            && qAbs(a.blue() - b.blue()) <= tolerance;
    };
    const auto hasTint = [&close](const QImage &image, const QColor &color) {
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                const QColor pixel = image.pixelColor(x, y);
                if (pixel.alpha() > 200 && close(pixel, color, 4))
                    return true;
            }
        }
        return false;
    };

    const QImage normal = back->icon().pixmap(24, 24).toImage();
    const QImage disabled = back->icon().pixmap(24, 24, QIcon::Disabled).toImage();
    QVERIFY2(hasTint(normal, expected),
             "ícone ativo da toolbar manteve a cor da paleta anterior em modo Sistema");
    QVERIFY2(hasTint(disabled, expectedDisabled),
             "ícone desabilitado da toolbar manteve a cor da paleta anterior em modo Sistema");
}

void MainWindowTest::viewMenuSharesToolbarStateAcrossTabs()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString home = QDir(root.path()).filePath(QStringLiteral("home"));
    QVERIFY(QDir().mkpath(home));

    MainWindow w(home);
    w.show();
    QApplication::processEvents();

    auto *tabs = w.findChild<QTabWidget *>();
    QVERIFY(tabs);
    QCOMPARE(tabs->count(), 1);
    auto *iconsAct = w.findChild<QAction *>(QStringLiteral("gridViewAction"));
    auto *listAct = w.findChild<QAction *>(QStringLiteral("listViewAction"));
    auto *previewAct = findAction(&w, QStringLiteral("Painel de pré-visualização"));
    auto *hiddenAct = findAction(&w, QStringLiteral("Mostrar arquivos ocultos"));
    auto *zoomInAct = findAction(&w, QStringLiteral("Aumentar zoom"));
    auto *zoomOutAct = findAction(&w, QStringLiteral("Diminuir zoom"));
    auto *zoomResetAct = findAction(&w, QStringLiteral("Zoom original"));
    QVERIFY(iconsAct && listAct && previewAct && hiddenAct && zoomInAct && zoomOutAct && zoomResetAct);
    const int windowActions = w.actions().size();

    QAction *newTabAct = findAction(&w, QStringLiteral("Nova aba"));
    QVERIFY(newTabAct);
    newTabAct->trigger();
    QApplication::processEvents();
    QCOMPARE(tabs->count(), 2);
    QCOMPARE(w.actions().size(), windowActions);
    auto *firstTab = static_cast<FileTab *>(tabs->widget(0));
    auto *secondTab = static_cast<FileTab *>(tabs->widget(1));
    QVERIFY(firstTab && secondTab);
    QVERIFY(!iconsAct->isChecked());
    QVERIFY(!usesIconMode(firstTab));
    QVERIFY(!usesIconMode(secondTab));

    const QStringList expectedLabels{
        QStringLiteral("Lista detalhada"), QStringLiteral("Grade de ícones"), QStringLiteral("---"),
        previewAct->text(), hiddenAct->text(), QStringLiteral("---"),
        zoomInAct->text(), zoomOutAct->text(), zoomResetAct->text()
    };

    auto captureViewMenu = [](FileTab *tab, const std::function<void(QMenu *, QMenu *)> &inspect) {
        setContextMenuHookForTests([&inspect](QMenu *menu, const QStringList &) {
            QTimer::singleShot(0, [] { closePopups(); });
            QAction *viewAction = menuAction(menu, QStringLiteral("Exibir"));
            inspect(menu, viewAction ? viewAction->menu() : nullptr);
        });
        const auto resetHook = qScopeGuard([] { setContextMenuHookForTests({}); });
        QVERIFY(openEmptyContextMenu(tab));
        QApplication::processEvents();
    };

    iconsAct->trigger(); // estado vindo da barra
    QVERIFY(iconsAct->isChecked());
    QVERIFY(usesIconMode(firstTab));
    QVERIFY(usesIconMode(secondTab));

    QStringList labels;
    bool localModes = false;
    bool gridFollowsToolbar = false;
    bool injectedAreToolbarActions = false;
    bool noNewWindowActions = false;
    captureViewMenu(firstTab, [&](QMenu *, QMenu *view) {
        labels = viewMenuLabels(view);
        noNewWindowActions = w.actions().size() == windowActions;
        QAction *details = menuAction(view, QStringLiteral("Lista detalhada"));
        QAction *grid = menuAction(view, QStringLiteral("Grade de ícones"));
        localModes = details == listAct && grid == iconsAct
                     && details->isCheckable() && grid->isCheckable()
                     && details->shortcut().isEmpty()
                     && grid->shortcut() == QKeySequence(Qt::CTRL | Qt::Key_1);
        gridFollowsToolbar = grid && grid->isChecked() == iconsAct->isChecked();
        injectedAreToolbarActions =
            menuAction(view, previewAct->text()) == previewAct
            && menuAction(view, hiddenAct->text()) == hiddenAct
            && menuAction(view, zoomInAct->text()) == zoomInAct
            && menuAction(view, zoomOutAct->text()) == zoomOutAct
            && menuAction(view, zoomResetAct->text()) == zoomResetAct;
    });
    QCOMPARE(labels, expectedLabels);
    QVERIFY(localModes);
    QVERIFY(gridFollowsToolbar);
    QVERIFY(injectedAreToolbarActions);
    QVERIFY(noNewWindowActions);

    // Ação do submenu aplica setChecked na ação compartilhada.
    captureViewMenu(firstTab, [&](QMenu *, QMenu *view) {
        QAction *details = menuAction(view, QStringLiteral("Lista detalhada"));
        if (details)
            details->trigger();
    });
    QVERIFY(!iconsAct->isChecked());
    QVERIFY(!usesIconMode(firstTab));
    QVERIFY(!usesIconMode(secondTab));

    // Reabrir em outra aba reflete o estado corrente.
    QStringList labelsSecond;
    bool detailsChecked = false;
    bool gridChecked = false;
    captureViewMenu(secondTab, [&](QMenu *, QMenu *view) {
        labelsSecond = viewMenuLabels(view);
        QAction *details = menuAction(view, QStringLiteral("Lista detalhada"));
        QAction *grid = menuAction(view, QStringLiteral("Grade de ícones"));
        detailsChecked = details && details->isChecked();
        gridChecked = grid && grid->isChecked();
    });
    QCOMPARE(labelsSecond, expectedLabels);
    QVERIFY(detailsChecked);
    QVERIFY(!gridChecked);

    captureViewMenu(secondTab, [&](QMenu *, QMenu *view) {
        QAction *grid = menuAction(view, QStringLiteral("Grade de ícones"));
        if (grid)
            grid->trigger();
    });
    QVERIFY(iconsAct->isChecked());
    QVERIFY(usesIconMode(firstTab));
    QVERIFY(usesIconMode(secondTab));

    listAct->trigger(); // alternância pela barra
    QVERIFY(!iconsAct->isChecked());
    QVERIFY(!usesIconMode(firstTab));
    QVERIFY(!usesIconMode(secondTab));
    QCOMPARE(w.actions().size(), windowActions);

    bool detailsCheckedAgain = false;
    captureViewMenu(firstTab, [&](QMenu *, QMenu *view) {
        QAction *details = menuAction(view, QStringLiteral("Lista detalhada"));
        detailsCheckedAgain = details && details->isChecked();
    });
    QVERIFY(detailsCheckedAgain);
}

void MainWindowTest::sharedActionsSurviveToolbarRemoval()
{
    TempConfig config;
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString home = QDir(root.path()).filePath(QStringLiteral("home"));
    QVERIFY(QDir().mkpath(home));

    MainWindow w(home);
    w.show();
    QApplication::processEvents();
    auto *tabs = w.findChild<QTabWidget *>();
    QVERIFY(tabs);
    findAction(&w, QStringLiteral("Nova aba"))->trigger();
    QApplication::processEvents();
    QCOMPARE(tabs->count(), 2);

    auto *interfaceMenu = w.findChild<QMenu *>(QStringLiteral("interfaceMenu"));
    QVERIFY2(interfaceMenu, "submenu Interface ausente");
    QVERIFY2(choosePreset(&w, QStringLiteral("Compacta")), "ação Compacta ausente");
    QApplication::processEvents();

    auto *files = w.findChild<QMenu *>(QStringLiteral("filesMenu"));
    auto *view = w.findChild<QMenu *>(QStringLiteral("viewMenu"));
    auto *tb = toolbar(&w);
    QVERIFY(files && view && tb);
    const auto inMenus = [files, view](const QString &text) {
        return menuAction(files, text) || menuAction(view, text);
    };
    QAction *icons = w.findChild<QAction *>(QStringLiteral("gridViewAction"));
    QAction *list = w.findChild<QAction *>(QStringLiteral("listViewAction"));
    QAction *zoomIn = findAction(&w, QStringLiteral("Aumentar zoom"));
    QVERIFY(icons && list && zoomIn);
    const QKeySequence zoomShortcut = zoomIn->shortcut();

    QVERIFY2(tb->widgetForAction(icons) == nullptr, "Grade de ícones ainda na toolbar");
    QVERIFY2(tb->widgetForAction(list) == nullptr, "Lista detalhada ainda na toolbar");
    QVERIFY2(tb->widgetForAction(zoomIn) == nullptr, "zoom ainda na toolbar");
    QVERIFY2(inMenus(icons->text()), "Grade de ícones fora dos dois menus");
    QVERIFY2(inMenus(list->text()), "Lista detalhada fora dos dois menus");
    QVERIFY2(inMenus(zoomIn->text()), "zoom fora dos dois menus");
    QCOMPARE(zoomIn->shortcut(), zoomShortcut);
    QCOMPARE(w.actions().count(icons), 1);
    QCOMPARE(w.actions().count(list), 1);
    QCOMPARE(w.actions().count(zoomIn), 1);

    icons->trigger();
    zoomIn->trigger();
    QApplication::processEvents();
    for (int i = 0; i < tabs->count(); ++i) {
        auto *tab = static_cast<FileTab *>(tabs->widget(i));
        QVERIFY2(usesIconMode(tab), "ação recolhida não trocou a visão em todas as abas");
        QCOMPARE(tab->zoom(), 125);
    }

    list->trigger();
    QApplication::processEvents();
    for (int i = 0; i < tabs->count(); ++i) {
        auto *tab = static_cast<FileTab *>(tabs->widget(i));
        QVERIFY2(!usesIconMode(tab), "ação Lista detalhada recolhida não trocou a visão em todas as abas");
        QCOMPARE(tab->zoom(), 125);
    }
}

void MainWindowTest::onlyTwoMenusKeepEveryCommand()
{
    TempConfig config;
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString home = QDir(root.path()).filePath(QStringLiteral("home"));
    QVERIFY(QDir().mkpath(home));

    MainWindow w(home);
    w.show();
    QApplication::processEvents();

    auto *files = w.findChild<QMenu *>(QStringLiteral("filesMenu"));
    auto *view = w.findChild<QMenu *>(QStringLiteral("viewMenu"));
    QVERIFY(files && view);
    QVERIFY2(!w.findChild<QAction *>(QStringLiteral("moreMenu")),
             "terceiro menu Mais opções ainda presente");
    QVERIFY2(!w.findChild<QMenu *>(QStringLiteral("moreMenu")),
             "menu Mais opções ainda presente");

    const auto inMenus = [files, view](const QString &text) {
        return menuAction(files, text) || menuAction(view, text);
    };
    for (const QString &label : {
             QStringLiteral("Nova janela"), QStringLiteral("Nova aba (Ctrl+T)"),
             QStringLiteral("Lista detalhada"), QStringLiteral("Grade de ícones"),
             QStringLiteral("Painel de pré-visualização (F11)"),
             QStringLiteral("Mostrar arquivos ocultos (Ctrl+H)"),
             QStringLiteral("Aumentar zoom"), QStringLiteral("Diminuir zoom"),
             QStringLiteral("Zoom original"),
             QStringLiteral("Mostrar tamanho na grade"), QStringLiteral("Mostrar data na grade")}) {
        QVERIFY2(inMenus(label), qPrintable(QStringLiteral("comando fora dos dois menus: ") + label));
    }

    auto *interfaceMenu = w.findChild<QMenu *>(QStringLiteral("interfaceMenu"));
    QVERIFY2(interfaceMenu, "submenu Interface ausente");
    QVERIFY2(files->actions().contains(interfaceMenu->menuAction())
                 || view->actions().contains(interfaceMenu->menuAction()),
             "submenu Interface não está em Arquivos nem Visualização");

    for (const QString &preset : {QStringLiteral("Compacta"), QStringLiteral("Equilibrada"),
                                  QStringLiteral("Avançada")}) {
        QVERIFY2(choosePreset(&w, preset), qPrintable(preset + QStringLiteral(" inacessível")));
        QVERIFY2(menuAction(interfaceMenu, preset)->isChecked(),
                 qPrintable(preset + QStringLiteral(" não ficou marcada")));
    }
}

void MainWindowTest::newWindowForwardsEffectiveThemeFile()
{
    TempConfig config;
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString home = QDir(root.path()).filePath(QStringLiteral("home"));
    QVERIFY(QDir().mkpath(home));
    const QString theme = QDir(root.path()).filePath(QStringLiteral("theme.json"));
    QFile themeFile(theme);
    QVERIFY(themeFile.open(QIODevice::WriteOnly));
    QVERIFY(themeFile.write("{\"colors\":{\"dark\":{\"primary\":\"#123456\"}}}") > 0);
    themeFile.close();

    MainWindow w(home);
    w.setThemeFile(theme);
    QSignalSpy spy(&w, &MainWindow::newWindowRequested);
    QVERIFY(spy.isValid());
    QAction *action = w.findChild<QAction *>(QStringLiteral("newWindowAction"));
    QVERIFY(action);
    action->trigger();
    QCOMPARE(spy.count(), 1);
    const QStringList args = spy.takeFirst().at(0).toStringList();
    QCOMPARE(args.size(), 3);
    QCOMPARE(args.at(0), home);
    QCOMPARE(args.at(1), QStringLiteral("--theme-file"));
    QCOMPARE(args.at(2), theme);

    MainWindow w2(home);
    QSignalSpy spy2(&w2, &MainWindow::newWindowRequested);
    QVERIFY(spy2.isValid());
    QAction *action2 = w2.findChild<QAction *>(QStringLiteral("newWindowAction"));
    QVERIFY(action2);
    action2->trigger();
    QCOMPARE(spy2.count(), 1);
    QCOMPARE(spy2.takeFirst().at(0).toStringList(), QStringList{home});
}

void MainWindowTest::narrowWindowKeepsActionsAndAncestors()
{
    TempConfig config;
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString deep = QDir(root.path()).filePath(QStringLiteral("a/b/c/d/e"));
    QVERIFY(QDir().mkpath(deep));

    MainWindow w(deep);
    w.resize(320, 680);
    w.show();
    QApplication::processEvents();
    QVERIFY(choosePreset(&w, QStringLiteral("Compacta")));
    QApplication::processEvents();

    auto *files = w.findChild<QMenu *>(QStringLiteral("filesMenu"));
    auto *view = w.findChild<QMenu *>(QStringLiteral("viewMenu"));
    auto *tb = toolbar(&w);
    QVERIFY(files && view && tb);
    const auto inMenus = [files, view](const QString &text) {
        return menuAction(files, text) || menuAction(view, text);
    };
    QAction *list = w.findChild<QAction *>(QStringLiteral("listViewAction"));
    QAction *preview = findAction(&w, QStringLiteral("Painel de pré-visualização"));
    QAction *zoomIn = findAction(&w, QStringLiteral("Aumentar zoom"));
    QVERIFY(list && preview && zoomIn);
    QVERIFY2(tb->widgetForAction(list) == nullptr, "Lista detalhada ainda na toolbar estreita");
    QVERIFY2(inMenus(list->text()), "Lista detalhada fora dos dois menus na janela estreita");
    QVERIFY2(inMenus(preview->text()), "Pré-visualização fora dos dois menus na janela estreita");
    QVERIFY2(inMenus(zoomIn->text()), "zoom fora dos dois menus na janela estreita");

    w.activateWindow();
    QTest::keyClick(&w, Qt::Key_L, Qt::ControlModifier);
    auto *edit = w.findChild<QLineEdit *>(QStringLiteral("pathEdit"));
    QVERIFY(edit);
    QVERIFY2(edit->hasFocus(), "Ctrl+L não focou o campo de caminho");

    QTest::keyClick(edit, Qt::Key_Escape);
    QApplication::processEvents();
    QVERIFY2(!edit->isVisible(), "Esc não fechou a edição do caminho");
    auto *overflow = w.findChild<QToolButton *>(QStringLiteral("breadcrumbOverflow"));
    QVERIFY(overflow && overflow->isVisible());
    bool hasAncestor = false;
    for (QAction *a : overflow->menu()->actions())
        if (a->data().toString().startsWith(QDir::cleanPath(root.path())))
            hasAncestor = true;
    QVERIFY2(hasAncestor, "ancestral oculto ausente no menu do breadcrumb");
}

void MainWindowTest::breadcrumbLimitPerPreset()
{
    TempConfig config;
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString deep = QDir(root.path()).filePath(QStringLiteral("a/b/c/d/e"));
    QVERIFY(QDir().mkpath(deep));

    MainWindow w(deep);
    w.show();
    QApplication::processEvents();
    QVERIFY(choosePreset(&w, QStringLiteral("Compacta")));
    QApplication::processEvents();
    const int compact = visibleBreadcrumbButtons(&w);
    QVERIFY2(compact > 0 && compact <= 2, "Compacta deve limitar o breadcrumb a 2 segmentos");
    auto *overflow = w.findChild<QToolButton *>(QStringLiteral("breadcrumbOverflow"));
    QVERIFY(overflow && overflow->isVisible());

    QVERIFY(choosePreset(&w, QStringLiteral("Avançada")));
    QApplication::processEvents();
    QVERIFY2(visibleBreadcrumbButtons(&w) > compact, "Avançada não ampliou o breadcrumb");
}

void MainWindowTest::switchPresetResetsManualAdjustments()
{
    TempConfig config;
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString home = QDir(root.path()).filePath(QStringLiteral("home"));
    QVERIFY(QDir().mkpath(home));

    MainWindow w(home);
    w.show();
    QApplication::processEvents();
    auto *tabs = w.findChild<QTabWidget *>();
    QVERIFY(tabs);
    findAction(&w, QStringLiteral("Nova aba"))->trigger();
    QApplication::processEvents();
    findAction(&w, QStringLiteral("Aumentar zoom"))->trigger();
    w.findChild<QAction *>(QStringLiteral("gridViewAction"))->trigger();
    QCOMPARE(static_cast<FileTab *>(tabs->widget(0))->zoom(), 125);

    QVERIFY(choosePreset(&w, QStringLiteral("Avançada")));
    QApplication::processEvents();

    const UiPreferences prefs = w.uiPreferences();
    QCOMPARE(prefs.preset, UiPreset::Advanced);
    QCOMPARE(prefs.iconSize, 64);
    QCOMPARE(prefs.density, 2);
    QVERIFY(prefs.preview);
    for (int i = 0; i < tabs->count(); ++i)
        QCOMPARE(static_cast<FileTab *>(tabs->widget(i))->zoom(), 100);
}

void MainWindowTest::restoreDefaultsPersistsAfterRestart()
{
    TempConfig config;
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString home = QDir(root.path()).filePath(QStringLiteral("home"));
    QVERIFY(QDir().mkpath(home));

    {
        MainWindow w(home);
        w.show();
        QApplication::processEvents();
        auto *tabs = w.findChild<QTabWidget *>();
        QVERIFY(tabs);
        QVERIFY(choosePreset(&w, QStringLiteral("Avançada")));
        UiPreferences manual = w.uiPreferences();
        manual.density = 0;
        manual.iconSize = 32;
        w.applyUiPreferences(manual);
        findAction(&w, QStringLiteral("Aumentar zoom"))->trigger();
        QCOMPARE(static_cast<FileTab *>(tabs->widget(0))->zoom(), 125);

        auto *interfaceMenu = w.findChild<QMenu *>(QStringLiteral("interfaceMenu"));
        QVERIFY(interfaceMenu);
        QAction *restore = menuAction(interfaceMenu, QStringLiteral("Restaurar padrões"));
        QVERIFY(restore);
        QVERIFY(!restore->isCheckable());
        restore->trigger();

        QVERIFY2(samePreferences(w.uiPreferences(), defaultUiPreferences(UiPreset::Balanced)),
                 "Restaurar padrões não voltou à Equilibrada");
        for (int i = 0; i < tabs->count(); ++i)
            QCOMPARE(static_cast<FileTab *>(tabs->widget(i))->zoom(), 100);
        auto *status = w.findChild<QStatusBar *>();
        QVERIFY(status);
        QCOMPARE(status->currentMessage(), QStringLiteral("Padrões restaurados"));
        w.close();
    }

    MainWindow restarted(home);
    QVERIFY2(samePreferences(restarted.uiPreferences(), defaultUiPreferences(UiPreset::Balanced)),
             "preferências não sobreviveram ao reinício");
    QSettings settings(AppSettings::organization(), AppSettings::application());
    QCOMPARE(settings.value(QStringLiteral("ui/preset")).toString(), QStringLiteral("balanced"));
}

void MainWindowTest::previewTogglePersistsAfterRestart()
{
    TempConfig config;
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString home = QDir(root.path()).filePath(QStringLiteral("home"));
    QVERIFY(QDir().mkpath(home));

    {
        MainWindow w(home);
        w.show();
        QApplication::processEvents();
        QAction *preview = findAction(&w, QStringLiteral("Painel de pré-visualização"));
        QVERIFY(preview);
        QVERIFY(!preview->isChecked());
        preview->trigger();
        QVERIFY(preview->isChecked());
        QVERIFY2(w.uiPreferences().preview, "prévia não entrou nas preferências");
        QSettings settings(AppSettings::organization(), AppSettings::application());
        QVERIFY(settings.value(QStringLiteral("ui/preview")).toBool());
        w.close();
    }

    MainWindow restarted(home);
    QVERIFY(restarted.uiPreferences().preview);
    QAction *preview = findAction(&restarted, QStringLiteral("Painel de pré-visualização"));
    QVERIFY(preview && preview->isChecked());
}

void MainWindowTest::gridLegendActionsPersistAndApplyToTabs()
{
    TempConfig config;
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString home = QDir(root.path()).filePath(QStringLiteral("home"));
    QVERIFY(QDir().mkpath(home));

    {
        MainWindow w(home);
        auto *viewMenu = w.findChild<QMenu *>(QStringLiteral("viewMenu"));
        auto *size = w.findChild<QAction *>(QStringLiteral("gridSizeAction"));
        auto *date = w.findChild<QAction *>(QStringLiteral("gridDateAction"));
        auto *tab = w.findChild<FileTab *>();
        QVERIFY(viewMenu && size && date && tab);
        QVERIFY(size->isCheckable());
        QVERIFY(date->isCheckable());
        const QList<QAction *> actions = viewMenu->actions();
        QVERIFY(actions.contains(size) && actions.contains(date));
        QCOMPARE(actions.value(actions.size() - 2), size);
        QCOMPARE(actions.last(), date);
        QVERIFY(!size->isChecked() && !date->isChecked());
        QVERIFY(!tab->gridSize() && !tab->gridDate());

        size->trigger();
        QVERIFY(size->isChecked());
        QVERIFY(w.uiPreferences().gridSize);
        QVERIFY(tab->gridSize());
        QSettings settings(AppSettings::organization(), AppSettings::application());
        QVERIFY(settings.value(QStringLiteral("ui/gridSize")).toBool());

        date->trigger();
        QVERIFY(date->isChecked());
        QVERIFY(w.uiPreferences().gridDate);
        QVERIFY(tab->gridDate());
        QVERIFY(settings.value(QStringLiteral("ui/gridDate")).toBool());
        w.close();
    }

    MainWindow restarted(home);
    auto *size = restarted.findChild<QAction *>(QStringLiteral("gridSizeAction"));
    auto *date = restarted.findChild<QAction *>(QStringLiteral("gridDateAction"));
    auto *tab = restarted.findChild<FileTab *>();
    QVERIFY(size && date && tab);
    QVERIFY(size->isChecked() && date->isChecked());
    QVERIFY(restarted.uiPreferences().gridSize && restarted.uiPreferences().gridDate);
    QVERIFY(tab->gridSize() && tab->gridDate());

    auto *interfaceMenu = restarted.findChild<QMenu *>(QStringLiteral("interfaceMenu"));
    QVERIFY(interfaceMenu);
    QAction *restore = menuAction(interfaceMenu, QStringLiteral("Restaurar padrões"));
    QVERIFY(restore);
    restore->trigger();
    QVERIFY2(samePreferences(restarted.uiPreferences(), defaultUiPreferences(UiPreset::Balanced)),
             "Restaurar padrões deve zerar gridSize/gridDate");
    QVERIFY(!size->isChecked() && !date->isChecked());
    QVERIFY(!tab->gridSize() && !tab->gridDate());
    QSettings settings(AppSettings::organization(), AppSettings::application());
    QVERIFY(settings.contains(QStringLiteral("ui/gridSize")));
    QVERIFY(settings.contains(QStringLiteral("ui/gridDate")));
    QVERIFY(!settings.value(QStringLiteral("ui/gridSize")).toBool());
    QVERIFY(!settings.value(QStringLiteral("ui/gridDate")).toBool());
}

void MainWindowTest::customizeActionOpensDialog()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString home = QDir(root.path()).filePath(QStringLiteral("home"));
    QVERIFY(QDir().mkpath(home));

    MainWindow w(home);
    w.show();
    QApplication::processEvents();
    auto *menu = w.findChild<QMenu *>(QStringLiteral("interfaceMenu"));
    QVERIFY(menu);
    QAction *customize = menuAction(menu, QStringLiteral("Personalizar…"));
    QVERIFY2(customize, "Personalizar… ausente do menu Interface");
    customize->trigger();
    QApplication::processEvents();
    QVERIFY2(w.findChild<QDialog *>(QStringLiteral("customizeDialog")),
             "Personalizar… não abriu o painel");
}

void MainWindowTest::customizeDialogPersistsManualAdjustments()
{
    TempConfig config;
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString home = QDir(root.path()).filePath(QStringLiteral("home"));
    QVERIFY(QDir().mkpath(home));
    const QStringList selectedColumns{QStringLiteral("0"), QStringLiteral("3")};

    const auto openCustomize = [](MainWindow *window) {
        auto *places = window->findChild<QListWidget *>(QStringLiteral("places"));
        QVERIFY2(places, "lista lateral ausente");
        QListWidgetItem *entry = findPlace(places, QStringLiteral("Personalizar…"));
        QVERIFY2(entry && !entry->isHidden(), "Personalizar…” ausente na lateral");
        places->scrollToItem(entry);
        QApplication::processEvents();
        QTest::mouseClick(places->viewport(), Qt::LeftButton, Qt::KeyboardModifiers(),
                          places->visualItemRect(entry).center());
        QApplication::processEvents();
    };

    {
        MainWindow w(home);
        w.show();
        QApplication::processEvents();
        QVERIFY(choosePreset(&w, QStringLiteral("Avançada")));
        openCustomize(&w);

        auto *dialog = w.findChild<QDialog *>(QStringLiteral("customizeDialog"));
        QVERIFY2(dialog, "Personalizar… da lateral não abriu o painel");
        auto *density = dialog->findChild<QComboBox *>(QStringLiteral("customDensity"));
        auto *column0 = dialog->findChild<QCheckBox *>(QStringLiteral("customColumn0"));
        auto *column1 = dialog->findChild<QCheckBox *>(QStringLiteral("customColumn1"));
        auto *column2 = dialog->findChild<QCheckBox *>(QStringLiteral("customColumn2"));
        auto *column3 = dialog->findChild<QCheckBox *>(QStringLiteral("customColumn3"));
        auto *iconSize = dialog->findChild<QComboBox *>(QStringLiteral("customIconSize"));
        auto *preview = dialog->findChild<QCheckBox *>(QStringLiteral("customPreview"));
        auto *buttons = dialog->findChild<QDialogButtonBox *>();
        QVERIFY(density && column0 && column1 && column2 && column3 && iconSize && preview
                && buttons);
        QVERIFY(column0->isChecked());
        QVERIFY(!column0->isEnabled());
        column1->setChecked(false);
        column2->setChecked(false);
        density->setCurrentIndex(0);
        iconSize->setCurrentIndex(0);
        preview->setChecked(true);
        QPushButton *ok = buttons->button(QDialogButtonBox::Ok);
        QVERIFY(ok);
        ok->click();
        QApplication::processEvents();

        const UiPreferences prefs = w.uiPreferences();
        QCOMPARE(prefs.preset, UiPreset::Advanced);
        QCOMPARE(prefs.density, 0);
        QCOMPARE(prefs.iconSize, 32);
        QCOMPARE(prefs.columns, selectedColumns);
        QVERIFY(prefs.preview);

        QSettings settings(AppSettings::organization(), AppSettings::application());
        QCOMPARE(settings.value(QStringLiteral("ui/density")).toInt(), 0);
        QCOMPARE(settings.value(QStringLiteral("ui/iconSize")).toInt(), 32);
        QCOMPARE(settings.value(QStringLiteral("ui/columns")).toStringList(), selectedColumns);
        QVERIFY(settings.value(QStringLiteral("ui/preview")).toBool());

        openCustomize(&w);
        auto *reopened = w.findChild<QDialog *>(QStringLiteral("customizeDialog"));
        QVERIFY2(reopened, "diálogo não reabriu após aceitar");
        auto *reopened0 = reopened->findChild<QCheckBox *>(QStringLiteral("customColumn0"));
        auto *reopened1 = reopened->findChild<QCheckBox *>(QStringLiteral("customColumn1"));
        auto *reopened2 = reopened->findChild<QCheckBox *>(QStringLiteral("customColumn2"));
        auto *reopened3 = reopened->findChild<QCheckBox *>(QStringLiteral("customColumn3"));
        QVERIFY(reopened0 && reopened1 && reopened2 && reopened3);
        QVERIFY(reopened0->isChecked());
        QVERIFY(!reopened0->isEnabled());
        QVERIFY(reopened3->isChecked());
        QVERIFY(!reopened1->isChecked());
        QVERIFY(!reopened2->isChecked());
        auto *reopenedButtons = reopened->findChild<QDialogButtonBox *>();
        QVERIFY(reopenedButtons);
        QPushButton *cancel = reopenedButtons->button(QDialogButtonBox::Cancel);
        QVERIFY(cancel);
        cancel->click();
        QApplication::processEvents();
        w.close();
    }

    MainWindow restarted(home);
    UiPreferences expected = defaultUiPreferences(UiPreset::Advanced);
    expected.density = 0;
    expected.iconSize = 32;
    expected.columns = selectedColumns;
    expected.preview = true;
    QVERIFY2(samePreferences(restarted.uiPreferences(), expected),
             "ajustes manuais não sobreviveram ao reinício");

    auto *tree = restarted.findChild<QTreeView *>();
    QVERIFY2(tree, "QTreeView ausente após reinício");
    QHeaderView *header = tree->header();
    QVERIFY(header);
    QVector<int> visibleColumns;
    for (int col = 0; col < 4; ++col)
        if (!header->isSectionHidden(col))
            visibleColumns.append(col);
    QCOMPARE(visibleColumns.size(), 2);
    QCOMPARE(visibleColumns.value(0), 0);
    QCOMPARE(visibleColumns.value(1), 3);
    QVERIFY(!header->isSectionHidden(0));
    QVERIFY(header->isSectionHidden(1));
    QVERIFY(header->isSectionHidden(2));
    QVERIFY(!header->isSectionHidden(3));
}

void MainWindowTest::returnKeysDoNotReopenVisibleMenus()
{
    TempConfig config;
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString home = QDir(root.path()).filePath(QStringLiteral("home"));
    QVERIFY(QDir().mkpath(home));

    MainWindow w(home);
    w.show();
    QApplication::processEvents();
    auto *files = w.findChild<QToolButton *>(QStringLiteral("filesMenuButton"));
    auto *view = w.findChild<QToolButton *>(QStringLiteral("viewMenuButton"));
    QVERIFY(files && files->menu() && view && view->menu());

    const auto pressReturn = [](QToolButton *button) {
        QKeyEvent press(QEvent::KeyPress, Qt::Key_Return, Qt::KeyboardModifiers());
        QApplication::sendEvent(button, &press);
    };

    for (QToolButton *button : {files, view}) {
        QMenu *menu = button->menu();
        menu->close();
        closePopups();
        QApplication::processEvents();

        QSignalSpy aboutToShow(menu, &QMenu::aboutToShow);
        pressReturn(button);
        QVERIFY2(menu->isVisible(), "Return não abriu o menu");
        QCOMPARE(aboutToShow.count(), 1);
        QList<QAction *> enabled;
        for (QAction *a : menu->actions())
            if (!a->isSeparator() && a->isEnabled())
                enabled << a;
        QVERIFY(enabled.size() >= 2);
        QAction *chosen = enabled.last(); // não é o primeiro: popup() reinicia nele

        menu->setActiveAction(chosen);
        QCOMPARE(menu->activeAction(), chosen);

        pressReturn(button);
        QApplication::processEvents();
        QVERIFY2(menu->isVisible(), "Return fechou o menu já visível");
        QVERIFY2(aboutToShow.count() == 1,
                 "Return reabriu o menu já visível (aboutToShow repetido)");
        QVERIFY2(menu->activeAction() == chosen,
                 "Return reiniciou a navegação do menu");

        menu->close();
        closePopups();
        QApplication::processEvents();
    }
}

void MainWindowTest::keyboardOpensMenusAt320InEveryPreset()
{
    TempConfig config;
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString home = QDir(root.path()).filePath(QStringLiteral("home"));
    QVERIFY(QDir().mkpath(home));

    MainWindow w(home);
    w.resize(320, 600);
    w.show();
    QApplication::processEvents();

    auto *tb = toolbar(&w);
    QVERIFY(tb);
    const QString nested = QDir(home).filePath(QStringLiteral("sub"));
    QVERIFY(QDir().mkpath(nested));
    auto *initialTab = w.findChild<FileTab *>();
    QVERIFY(initialTab);
    QVERIFY(initialTab->goTo(nested));
    QVERIFY(initialTab->goTo(home));
    initialTab->back(); // deixa Voltar e Avançar habilitados para a cadeia de foco
    QVERIFY(initialTab->canGoBack());
    QVERIFY(initialTab->canGoForward());
    QApplication::processEvents();
    auto *files = w.findChild<QToolButton *>(QStringLiteral("filesMenuButton"));
    auto *view = w.findChild<QToolButton *>(QStringLiteral("viewMenuButton"));
    QVERIFY(files && view);
    QCOMPARE(files->popupMode(), QToolButton::InstantPopup);
    QCOMPARE(view->popupMode(), QToolButton::InstantPopup);
    QVERIFY(files->menu() && view->menu());
    QCOMPARE(files->menu()->objectName(), QStringLiteral("filesMenu"));
    QCOMPARE(view->menu()->objectName(), QStringLiteral("viewMenu"));

    auto focusName = [](QWidget *w) -> QString {
        if (!w)
            return QStringLiteral("(none)");
        if (auto *button = qobject_cast<QToolButton *>(w)) {
            const QString name = button->objectName();
            if (name == QLatin1String("filesMenuButton"))
                return QStringLiteral("files");
            if (name == QLatin1String("viewMenuButton"))
                return QStringLiteral("view");
            if (name == QLatin1String("breadcrumbOverflow"))
                return QStringLiteral("overflow");
            if (name == QLatin1String("breadcrumbButton"))
                return QStringLiteral("crumb");
            return button->text();
        }
        if (qobject_cast<QListWidget *>(w))
            return QStringLiteral("places");
        if (qobject_cast<QTreeView *>(w))
            return QStringLiteral("tree");
        return QString::fromLatin1(w->metaObject()->className());
    };

    // Cadeia natural da toolbar/central widget: Arquivos entra uma vez, Voltar,
    // Avançar e Subir vêm antes do breadcrumb e Visualização antes da lista.
    const QStringList expected{"files", "Voltar", "Avançar", "Subir", "overflow",
                               "view",  "places", "tree",   "crumb"};

    for (const QString &preset : { QStringLiteral("Compacta"), QStringLiteral("Equilibrada"),
                                   QStringLiteral("Avançada") }) {
        QVERIFY(choosePreset(&w, preset));
        w.resize(320, 600);
        w.activateWindow();
        QApplication::processEvents();

        // Âncora única da asserção: o restante da cadeia é percorrado só com Tab.
        files->setFocus();
        QCOMPARE(focusName(QApplication::focusWidget()), QStringLiteral("files"));
        QStringList seen{focusName(QApplication::focusWidget())};
        for (int i = 0; i < expected.size() - 1; ++i) {
            QWidget *focus = QApplication::focusWidget();
            QTest::keyClick(focus ? focus : static_cast<QWidget *>(&w), Qt::Key_Tab);
            seen << focusName(QApplication::focusWidget());
        }
        QCOMPARE(seen, expected);
        QCOMPARE(seen.filter(QStringLiteral("files")).size(), 1);
        // O último breadcrumb é o fim da cadeia: Tab não reinicia em Arquivos.
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
        QCOMPARE(focusName(QApplication::focusWidget()), QStringLiteral("crumb"));

        auto reachButton = [&](QToolButton *button) {
            for (int i = 0; i < 12; ++i) {
                if (QApplication::focusWidget() == button)
                    return true;
                QWidget *focus = QApplication::focusWidget();
                QTest::keyClick(focus ? focus : static_cast<QWidget *>(&w), Qt::Key_Tab,
                                Qt::ShiftModifier);
            }
            return QApplication::focusWidget() == button;
        };

        for (QToolButton *button : {files, view}) {
            QVERIFY2(button->isVisible(), "Botão de menu desapareceu a 320 px");
            QVERIFY2(reachButton(button),
                     qPrintable(QStringLiteral("%1: Tab não alcançou %2")
                                    .arg(preset, button->objectName())));
            QVERIFY(button->hasFocus());

            for (Qt::Key key : {Qt::Key_Space, Qt::Key_Return, Qt::Key_Enter}) {
                QVERIFY2(reachButton(button), "Foco saiu do botão antes da tecla");
                QTest::keyClick(button, key);
                QVERIFY2(button->menu()->isVisible(),
                         qPrintable(QStringLiteral("%1: %2 não abriu com a tecla %3")
                                        .arg(preset, button->objectName(), QString::number(int(key)))));
                QWidget *popup = qApp->activePopupWidget();
                QTest::keyClick(popup ? popup : static_cast<QWidget *>(button), Qt::Key_Escape);
                QVERIFY2(!button->menu()->isVisible(), "Esc não fechou o menu");
                closePopups();
            }
        }
    }
}

void MainWindowTest::tabsMenuUsesFullPathForDuplicates()
{
    TempConfig config;
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString firstDir =
        QFileInfo(QDir(root.path()).filePath(QStringLiteral("a/proj"))).absoluteFilePath();
    const QString secondDir =
        QFileInfo(QDir(root.path()).filePath(QStringLiteral("b/proj"))).absoluteFilePath();
    const QString nested = QDir(firstDir).filePath(QStringLiteral("sub"));
    QVERIFY(QDir().mkpath(nested));
    QVERIFY(QDir().mkpath(secondDir));
    QFile file(QDir(firstDir).filePath(QStringLiteral("alvo.txt")));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("alvo\n");
    file.close();

    MainWindow w(firstDir);
    w.show();
    QApplication::processEvents();
    auto *tabs = w.findChild<QTabWidget *>();
    QVERIFY(tabs);

    auto *first = static_cast<FileTab *>(tabs->widget(0));
    QVERIFY(first);
    // Histórico primeiro; a seleção de arquivo vem depois, antes de trocar de aba.
    QVERIFY(first->goTo(nested));
    QVERIFY(first->goTo(firstDir)); // volta navegando: histórico fica com Voltar habilitado
    QVERIFY(first->canGoBack());
    QCOMPARE(first->currentPath(), firstDir);
    auto *tree = first->findChild<QTreeView *>();
    QVERIFY(tree);
    const QModelIndex target = findRowNamed(tree, QStringLiteral("alvo.txt"));
    QVERIFY(target.isValid());
    tree->selectionModel()->setCurrentIndex(target, QItemSelectionModel::ClearAndSelect
                                                  | QItemSelectionModel::Rows);
    QCOMPARE(tree->selectionModel()->currentIndex().data().toString(), QStringLiteral("alvo.txt"));

    QAction *newTab = findAction(&w, QStringLiteral("Nova aba"));
    QVERIFY(newTab);
    newTab->trigger();
    QApplication::processEvents();
    QCOMPARE(tabs->count(), 2);
    auto *second = static_cast<FileTab *>(tabs->widget(1));
    QVERIFY(second);
    QVERIFY(second->goTo(secondDir));
    QApplication::processEvents();
    QCOMPARE(tabs->tabText(0), tabs->tabText(1));

    tabs->setCurrentIndex(0);
    QApplication::processEvents();
    auto *menu = w.findChild<QMenu *>(QStringLiteral("showAllTabsMenu"));
    QVERIFY(menu);
    auto openTabsMenu = [&]() {
        menu->popup(QPoint(10, 10));
        QApplication::processEvents();
        return menu->actions();
    };

    QList<QAction *> items = openTabsMenu();
    QCOMPARE(items.size(), 2);
    QCOMPARE(items.at(0)->text(), firstDir);
    QCOMPARE(items.at(1)->text(), secondDir);
    QVERIFY(items.at(0)->isCheckable() && items.at(1)->isCheckable());
    QVERIFY(items.at(0)->isChecked());
    QVERIFY(!items.at(1)->isChecked());

    QTest::keyClick(menu, Qt::Key_Down);
    QCOMPARE(menu->activeAction(), items.at(0));
    QTest::keyClick(menu, Qt::Key_Down);
    QCOMPARE(menu->activeAction(), items.at(1));
    QTest::keyClick(menu, Qt::Key_Up);
    QCOMPARE(menu->activeAction(), items.at(0));
    QTest::keyClick(menu, Qt::Key_Down);
    QTest::keyClick(menu, Qt::Key_Return);
    QApplication::processEvents();
    QCOMPARE(tabs->currentIndex(), 1);
    closePopups();

    // A aba 1 guarda caminho, seleção e histórico enquanto está inativa.
    QCOMPARE(first->currentPath(), firstDir);
    QVERIFY(first->canGoBack());
    QCOMPARE(tree->selectionModel()->currentIndex().data().toString(), QStringLiteral("alvo.txt"));

    items = openTabsMenu();
    QCOMPARE(items.size(), 2);
    QVERIFY(!items.at(0)->isChecked());
    QVERIFY(items.at(1)->isChecked());
    QTest::keyClick(menu, Qt::Key_Down);
    QTest::keyClick(menu, Qt::Key_Escape);
    QApplication::processEvents();
    QVERIFY(!menu->isVisible());
    QCOMPARE(tabs->currentIndex(), 1);
    closePopups();

    items = openTabsMenu();
    QCOMPARE(items.size(), 2);
    QTest::keyClick(menu, Qt::Key_Down);
    QTest::keyClick(menu, Qt::Key_Return);
    QApplication::processEvents();
    closePopups();

    QCOMPARE(tabs->currentIndex(), 0);
    QCOMPARE(first->currentPath(), firstDir);
    QCOMPARE(tree->selectionModel()->currentIndex().data().toString(), QStringLiteral("alvo.txt"));
    QVERIFY(findAction(&w, QStringLiteral("Voltar"))->isEnabled());
}

void MainWindowTest::localDialogsHaveReadableText()
{
    TempConfig config;
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString home = QDir(root.path()).filePath(QStringLiteral("home"));
    QVERIFY(QDir().mkpath(home));

    MainWindow w(home);
    w.show();
    QApplication::processEvents();

    auto *shortcuts = w.findChild<QAction *>(QStringLiteral("shortcutsAction"));
    auto *help = w.findChild<QAction *>(QStringLiteral("helpAction"));
    auto *about = w.findChild<QAction *>(QStringLiteral("aboutAction"));
    QVERIFY(shortcuts && help && about);

    auto dialogText = [](QAction *action) {
        QString text;
        QTimer::singleShot(0, [&] {
            const auto topLevel = qApp->topLevelWidgets();
            for (QWidget *widget : topLevel) {
                if (auto *box = qobject_cast<QMessageBox *>(widget)) {
                    text = box->text();
                    box->done(QMessageBox::Ok);
                    return;
                }
            }
        });
        action->trigger();
        QApplication::processEvents();
        closePopups();
        return text;
    };

    const QString shortcutsText = dialogText(shortcuts);
    QVERIFY2(shortcutsText.contains(QStringLiteral("Editar caminho")), "Ctrl+L ausente nos atalhos");
    QVERIFY2(shortcutsText.contains(QStringLiteral("Ctrl+L")), "Ctrl+L ausente nos atalhos");
    QVERIFY2(shortcutsText.contains(QStringLiteral("Fechar aba")), "Ctrl+W ausente nos atalhos");
    QVERIFY2(shortcutsText.contains(QStringLiteral("Ctrl+W")), "Ctrl+W ausente nos atalhos");
    QVERIFY2(!dialogText(help).isEmpty(), "Ajuda sem texto");
    QVERIFY2(!dialogText(about).isEmpty(), "Sobre o Prisma sem texto");
}

void MainWindowTest::sortIsPerTabAndSurvivesRefresh()
{
    TempConfig config;
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString dir1 = QDir(root.path()).filePath(QStringLiteral("um"));
    const QString dir2 = QDir(root.path()).filePath(QStringLiteral("dois"));
    QVERIFY(QDir().mkpath(dir1));
    QVERIFY(QDir().mkpath(dir2));

    const QStringList aba1Base{QStringLiteral("a1.txt"), QStringLiteral("b1.txt"),
                               QStringLiteral("c1.txt")};
    const QStringList aba2Base{QStringLiteral("a2.txt"), QStringLiteral("b2.txt"),
                               QStringLiteral("c2.txt")};
    const auto writeFile = [](const QString &path, const QString &name) {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly))
            return false;
        file.write(name.toUtf8());
        file.close();
        return true;
    };
    for (const QString &name : aba1Base)
        QVERIFY(writeFile(QDir(dir1).filePath(name), name));
    for (const QString &name : aba2Base)
        QVERIFY(writeFile(QDir(dir2).filePath(name), name));

    MainWindow w(dir1);
    w.show();
    QApplication::processEvents();

    auto *tabs = w.findChild<QTabWidget *>();
    QVERIFY(tabs);
    auto *tab1 = static_cast<FileTab *>(tabs->widget(0));
    QVERIFY(tab1);
    QAction *newTab = findAction(&w, QStringLiteral("Nova aba"));
    QVERIFY(newTab);
    newTab->trigger();
    QApplication::processEvents();
    QCOMPARE(tabs->count(), 2);
    auto *tab2 = static_cast<FileTab *>(tabs->widget(1));
    QVERIFY(tab2 && tab2->goTo(dir2));
    QApplication::processEvents();

    struct SortSpec {
        const char *objectName;
        const char *text;
        QAction *action;
    };
    SortSpec specs[]{
        {"sortNameAsc", "Nome (A–Z)", nullptr},
        {"sortNameDesc", "Nome (Z–A)", nullptr},
        {"sortDateNewest", "Modificação (mais recente)", nullptr},
        {"sortDateOldest", "Modificação (mais antiga)", nullptr},
        {"sortSizeDesc", "Tamanho (maior)", nullptr},
        {"sortSizeAsc", "Tamanho (menor)", nullptr},
        {"sortTypeAsc", "Tipo (A–Z)", nullptr},
        {"sortTypeDesc", "Tipo (Z–A)", nullptr},
    };
    for (SortSpec &spec : specs) {
        spec.action = w.findChild<QAction *>(QString::fromUtf8(spec.objectName));
        QVERIFY2(spec.action,
                 qPrintable(QStringLiteral("ação de ordenação ausente: ")
                            + QString::fromUtf8(spec.objectName)));
        QCOMPARE(spec.action->text(), QString::fromUtf8(spec.text));
        QVERIFY(spec.action->isCheckable());
        QVERIFY(spec.action->shortcut().isEmpty());
        QVERIFY(spec.action->actionGroup());
        QVERIFY(spec.action->actionGroup()->isExclusive());
        QCOMPARE(spec.action->actionGroup(), specs[0].action->actionGroup());
    }
    const auto checkedSortCount = [&specs] {
        int count = 0;
        for (const SortSpec &spec : specs)
            if (spec.action->isChecked())
                ++count;
        return count;
    };
    const QStringList sortLabels{QStringLiteral("---"),
                                 QString::fromUtf8(specs[0].text),
                                 QString::fromUtf8(specs[1].text),
                                 QString::fromUtf8(specs[2].text),
                                 QString::fromUtf8(specs[3].text),
                                 QString::fromUtf8(specs[4].text),
                                 QString::fromUtf8(specs[5].text),
                                 QString::fromUtf8(specs[6].text),
                                 QString::fromUtf8(specs[7].text)};
    auto *viewMenu = w.findChild<QMenu *>(QStringLiteral("viewMenu"));
    QVERIFY(viewMenu);
    const QStringList labels = viewMenuLabels(viewMenu);
    QCOMPARE(labels.mid(2, sortLabels.size()), sortLabels);
    QCOMPARE(labels.value(2 + sortLabels.size()), QStringLiteral("---"));

    QAction *nameAsc = specs[0].action;
    QAction *nameDesc = specs[1].action;
    QAction *list = w.findChild<QAction *>(QStringLiteral("listViewAction"));
    QAction *grid = w.findChild<QAction *>(QStringLiteral("gridViewAction"));
    QVERIFY(list && grid);

    auto *tree1 = tab1->findChild<QTreeView *>();
    auto *tree2 = tab2->findChild<QTreeView *>();
    QListView *icons1 = iconViewOf(tab1);
    QListView *icons2 = iconViewOf(tab2);
    QVERIFY(tree1 && tree2 && icons1 && icons2);
    QTRY_VERIFY_WITH_TIMEOUT(viewItemNames(tree1).size() == aba1Base.size(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(viewItemNames(icons1).size() == aba1Base.size(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(viewItemNames(tree2).size() == aba2Base.size(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(viewItemNames(icons2).size() == aba2Base.size(), 3000);

    const QStringList aba1Desc{QStringLiteral("c1.txt"), QStringLiteral("b1.txt"),
                               QStringLiteral("a1.txt")};
    const auto checkBothViews = [](QTreeView *tree, QListView *icons, const QStringList &expected) {
        QCOMPARE(viewItemNames(tree), expected);
        QCOMPARE(viewItemNames(icons), expected);
    };

    tabs->setCurrentIndex(0); // a nova aba fica ativa ao ser criada
    QApplication::processEvents();

    // Padrão: coluna 0, ascendente, com a marcação correspondente na aba ativa.
    QCOMPARE(tab1->sortColumn(), 0);
    QCOMPARE(tab1->sortOrder(), Qt::AscendingOrder);
    QVERIFY(nameAsc->isChecked());
    QCOMPARE(checkedSortCount(), 1);
    checkBothViews(tree1, icons1, aba1Base);

    nameDesc->trigger();
    QCOMPARE(tab1->sortColumn(), 0);
    QCOMPARE(tab1->sortOrder(), Qt::DescendingOrder);
    QTRY_VERIFY_WITH_TIMEOUT(viewItemNames(tree1) == aba1Desc, 3000);
    checkBothViews(tree1, icons1, aba1Desc);
    QVERIFY(nameDesc->isChecked() && !nameAsc->isChecked());
    QCOMPARE(checkedSortCount(), 1);

    // A aba 2 mantém a própria ordem e a própria marcação.
    tabs->setCurrentIndex(1);
    QApplication::processEvents();
    QCOMPARE(tab2->sortColumn(), 0);
    QCOMPARE(tab2->sortOrder(), Qt::AscendingOrder);
    QVERIFY(nameAsc->isChecked() && !nameDesc->isChecked());
    QCOMPARE(checkedSortCount(), 1);
    checkBothViews(tree2, icons2, aba2Base);
    checkBothViews(tree1, icons1, aba1Desc);

    grid->trigger();
    QApplication::processEvents();
    QVERIFY(usesIconMode(tab2));
    checkBothViews(tree2, icons2, aba2Base);

    // Atualizar precisa mudar a sequência observada: z2.txt entra na lista.
    list->trigger();
    QApplication::processEvents();
    QVERIFY(!usesIconMode(tab2));
    const QStringList aba2ComZ{QStringLiteral("a2.txt"), QStringLiteral("b2.txt"),
                               QStringLiteral("c2.txt"), QStringLiteral("z2.txt")};
    QVERIFY(writeFile(QDir(dir2).filePath(QStringLiteral("z2.txt")), QStringLiteral("z2.txt")));
    QAbstractItemModel *beforeRefresh = tree2->model();
    QVERIFY(triggerRefreshAction(tab2));
    QVERIFY2(tree2->model() != beforeRefresh,
             "Atualizar não trocou o modelo: a lista pode ter mudado pelo watcher");
    QTRY_VERIFY_WITH_TIMEOUT(viewItemNames(tree2) == aba2ComZ, 3000);
    checkBothViews(tree2, icons2, aba2ComZ);
    QVERIFY(nameAsc->isChecked());
    QVERIFY(QFile::remove(QDir(dir2).filePath(QStringLiteral("z2.txt"))));
    beforeRefresh = tree2->model();
    QVERIFY(triggerRefreshAction(tab2));
    QVERIFY2(tree2->model() != beforeRefresh,
             "Atualizar não trocou o modelo: a lista pode ter mudado pelo watcher");
    QTRY_VERIFY_WITH_TIMEOUT(viewItemNames(tree2) == aba2Base, 3000);
    checkBothViews(tree2, icons2, aba2Base);

    // Voltar à aba 1 recupera desc e alterna Lista/Grade sem perder a ordem.
    tabs->setCurrentIndex(0);
    QApplication::processEvents();
    QVERIFY(nameDesc->isChecked() && !nameAsc->isChecked());
    QCOMPARE(checkedSortCount(), 1);
    checkBothViews(tree1, icons1, aba1Desc);
    checkBothViews(tree2, icons2, aba2Base);
    grid->trigger();
    QApplication::processEvents();
    QVERIFY(usesIconMode(tab1));
    checkBothViews(tree1, icons1, aba1Desc);
    list->trigger();
    QApplication::processEvents();
    QVERIFY(!usesIconMode(tab1));
    checkBothViews(tree1, icons1, aba1Desc);

    const QStringList aba1DescComZ{QStringLiteral("z1.txt"), QStringLiteral("c1.txt"),
                                   QStringLiteral("b1.txt"), QStringLiteral("a1.txt")};
    QVERIFY(writeFile(QDir(dir1).filePath(QStringLiteral("z1.txt")), QStringLiteral("z1.txt")));
    beforeRefresh = tree1->model();
    QVERIFY(triggerRefreshAction(tab1));
    QVERIFY2(tree1->model() != beforeRefresh,
             "Atualizar não trocou o modelo: a lista pode ter mudado pelo watcher");
    QTRY_VERIFY_WITH_TIMEOUT(viewItemNames(tree1) == aba1DescComZ, 3000);
    checkBothViews(tree1, icons1, aba1DescComZ);
    QVERIFY(nameDesc->isChecked());
    QVERIFY(QFile::remove(QDir(dir1).filePath(QStringLiteral("z1.txt"))));
    beforeRefresh = tree1->model();
    QVERIFY(triggerRefreshAction(tab1));
    QVERIFY2(tree1->model() != beforeRefresh,
             "Atualizar não trocou o modelo: a lista pode ter mudado pelo watcher");
    QTRY_VERIFY_WITH_TIMEOUT(viewItemNames(tree1) == aba1Desc, 3000);
    checkBothViews(tree1, icons1, aba1Desc);

    // Clique no cabeçalho da coluna 0 inverte para ascendente e synca o menu.
    QHeaderView *header = tree1->header();
    QVERIFY(header);
    const QPoint headerPoint(header->sectionPosition(0) + header->sectionSize(0) / 2,
                             header->viewport()->height() / 2);
    QTest::mouseClick(header->viewport(), Qt::LeftButton, Qt::KeyboardModifiers(), headerPoint);
    QApplication::processEvents();
    QCOMPARE(tab1->sortColumn(), 0);
    QCOMPARE(tab1->sortOrder(), Qt::AscendingOrder);
    QVERIFY(nameAsc->isChecked() && !nameDesc->isChecked());
    QCOMPARE(checkedSortCount(), 1);
    QTRY_VERIFY_WITH_TIMEOUT(viewItemNames(tree1) == aba1Base, 3000);
    checkBothViews(tree1, icons1, aba1Base);
    checkBothViews(tree2, icons2, aba2Base);
}

void MainWindowTest::paletteChangeKeepsMenusAndFocusReadable()
{
    TempConfig config;
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString home = QDir(root.path()).filePath(QStringLiteral("home"));
    const QString nested = QDir(home).filePath(QStringLiteral("sub"));
    QVERIFY(QDir().mkpath(nested));
    const QString palettePath = QDir(root.path()).filePath(QStringLiteral("palette.json"));
    QVERIFY(writePaletteFile(palettePath, QStringLiteral("#112233"),
                             QStringLiteral("#445566")));

    const QPalette originalPalette = qApp->palette();
    const QString originalStyle = qApp->styleSheet();
    const auto restore = qScopeGuard([&originalPalette, &originalStyle] {
        qApp->setPalette(originalPalette);
        qApp->setStyleSheet(originalStyle);
    });

    ThemeManager theme;
    theme.setThemeFile(palettePath); // troca explícita: cobertura de regressão
    QCOMPARE(qApp->palette().color(QPalette::Window), QColor(QStringLiteral("#112233")));

    MainWindow w(home);
    w.resize(320, 600);
    w.show();
    QApplication::processEvents();

    auto *tab = w.findChild<FileTab *>();
    QVERIFY(tab && tab->goTo(nested) && tab->goTo(home));
    tab->back(); // habilita Voltar/Avançar, como na cadeia de foco existente
    QVERIFY(tab->canGoBack() && tab->canGoForward());
    auto *filesButton = w.findChild<QToolButton *>(QStringLiteral("filesMenuButton"));
    auto *viewButton = w.findChild<QToolButton *>(QStringLiteral("viewMenuButton"));
    auto *filesMenu = w.findChild<QMenu *>(QStringLiteral("filesMenu"));
    auto *viewMenu = w.findChild<QMenu *>(QStringLiteral("viewMenu"));
    auto *sort = w.findChild<QAction *>(QStringLiteral("sortSizeDesc"));
    auto *legend = w.findChild<QAction *>(QStringLiteral("gridSizeAction"));
    QVERIFY(filesButton && viewButton && filesMenu && viewMenu && sort && legend);

    viewButton->setFocus();
    viewMenu->popup(viewButton->mapToGlobal(QPoint(0, viewButton->height())));
    QVERIFY(viewMenu->isVisible());
    QVERIFY(menuHasNoEmptyActionText(filesMenu));
    QVERIFY(menuHasNoEmptyActionText(viewMenu));
    QVERIFY(menuActionsAreEnabled(filesMenu));
    QVERIFY(menuActionsAreEnabled(viewMenu));

    sort->trigger();
    legend->trigger();
    QVERIFY(sort->isChecked() && legend->isChecked());
    QVERIFY(viewMenu->isVisible());

    // Troca de tema com setThemeFile(): não é a recarga ao vivo.
    QVERIFY(writePaletteFile(palettePath, QStringLiteral("#abcdef"),
                             QStringLiteral("#778899")));
    theme.setThemeFile(palettePath);
    QCOMPARE(qApp->palette().color(QPalette::Window), QColor(QStringLiteral("#abcdef")));

    QVERIFY(sort->isChecked() && legend->isChecked());
    QVERIFY(menuHasNoEmptyActionText(filesMenu));
    QVERIFY(menuHasNoEmptyActionText(viewMenu));
    QVERIFY(menuActionsAreEnabled(filesMenu));
    QVERIFY(menuActionsAreEnabled(viewMenu));
    QVERIFY(viewMenu->isVisible());

    QWidget *popup = qApp->activePopupWidget();
    QTest::keyClick(popup ? popup : static_cast<QWidget *>(&w), Qt::Key_Escape);
    closePopups();
    filesButton->setFocus();
    QVERIFY2(tabReachesButton(&w, viewButton), "Tab não alcançou Visualização após trocar paleta");
    QVERIFY(viewButton->hasFocus());
    QVERIFY(viewButton->isVisible() && (viewButton->focusPolicy() & Qt::TabFocus));
    QVERIFY2(tabReachesButton(&w, filesButton, Qt::ShiftModifier),
             "Shift+Tab não alcançou Arquivos após trocar paleta");
    QVERIFY(filesButton->hasFocus());
    QVERIFY(filesButton->isVisible() && (filesButton->focusPolicy() & Qt::TabFocus));
}

void MainWindowTest::liveThemeReloadKeepsOpenMenuState()
{
    TempConfig config;
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString home = QDir(root.path()).filePath(QStringLiteral("home"));
    const QString nested = QDir(home).filePath(QStringLiteral("sub"));
    QVERIFY(QDir().mkpath(nested));
    const QString palettePath = QDir(root.path()).filePath(QStringLiteral("palette.json"));
    // palette-A.json: escrito no caminho que o ThemeManager passa a observar.
    QVERIFY(writePaletteFile(palettePath, QStringLiteral("#112233"),
                             QStringLiteral("#445566")));

    const QPalette originalPalette = qApp->palette();
    const QString originalStyle = qApp->styleSheet();
    const auto restore = qScopeGuard([&originalPalette, &originalStyle] {
        qApp->setPalette(originalPalette);
        qApp->setStyleSheet(originalStyle);
    });

    ThemeManager theme;
    theme.setThemeFile(palettePath); // uma única vez: inicia o watcher
    QCOMPARE(qApp->palette().color(QPalette::Window), QColor(QStringLiteral("#112233")));

    MainWindow w(home);
    w.resize(320, 600);
    w.show();
    QApplication::processEvents();
    auto *tab = w.findChild<FileTab *>();
    QVERIFY(tab && tab->goTo(nested) && tab->goTo(home));
    tab->back();
    QVERIFY(tab->canGoBack() && tab->canGoForward());

    auto *filesButton = w.findChild<QToolButton *>(QStringLiteral("filesMenuButton"));
    auto *viewButton = w.findChild<QToolButton *>(QStringLiteral("viewMenuButton"));
    auto *viewMenu = w.findChild<QMenu *>(QStringLiteral("viewMenu"));
    auto *sort = w.findChild<QAction *>(QStringLiteral("sortDateNewest"));
    auto *legend = w.findChild<QAction *>(QStringLiteral("gridDateAction"));
    QVERIFY(filesButton && viewButton && viewMenu && sort && legend);

    sort->trigger();
    legend->trigger();
    QVERIFY(sort->isChecked() && legend->isChecked());
    viewButton->setFocus();
    viewMenu->popup(viewButton->mapToGlobal(QPoint(0, viewButton->height())));
    QVERIFY(viewMenu->isVisible());

    // palette-B.json: mesmo caminho, sem segundo setThemeFile().
    QVERIFY(writePaletteFile(palettePath, QStringLiteral("#abcdef"),
                             QStringLiteral("#778899")));
    QTRY_VERIFY_WITH_TIMEOUT(
        qApp->palette().color(QPalette::Window) == QColor(QStringLiteral("#abcdef")), 3000);
    QVERIFY(sort->isChecked() && legend->isChecked());
    QVERIFY(menuHasNoEmptyActionText(viewMenu));
    QVERIFY(menuActionsAreEnabled(viewMenu));
    QVERIFY(viewMenu->isVisible());

    // O popup tem o teclado enquanto está aberto; a cadeia de foco é conferida
    // depois de fechá-lo, com o menu ainda aberto tendo sobrevivido ao reload.
    QWidget *popup = qApp->activePopupWidget();
    QTest::keyClick(popup ? popup : static_cast<QWidget *>(&w), Qt::Key_Escape);
    closePopups();
    filesButton->setFocus();
    QVERIFY2(tabReachesButton(&w, viewButton), "Tab não alcançou Visualização após reload ao vivo");
    QVERIFY(viewButton->hasFocus());
    QVERIFY(viewButton->isVisible() && (viewButton->focusPolicy() & Qt::TabFocus));
}

void MainWindowTest::pasteWithManagerKeepsResultsAfterTabSwitch()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());
    const QString src = srcRoot.filePath(QStringLiteral("mover.txt"));
    QVERIFY(writeTestFile(src, QByteArray("conteudo")));

    MainWindow w(srcRoot.path());
    w.show();
    QVERIFY(QTest::qWaitForWindowExposed(&w));
    auto *tabs = w.findChild<QTabWidget *>();
    QVERIFY(tabs);
    QAction *newTab = findAction(&w, QStringLiteral("Nova aba"));
    QVERIFY(newTab);
    newTab->trigger();
    QCOMPARE(tabs->count(), 2);
    auto *destination = qobject_cast<FileTab *>(tabs->widget(1));
    QVERIFY(destination);
    QVERIFY(destination->goTo(dstRoot.path()));

    auto *panel = w.findChild<QDockWidget *>(QStringLiteral("operationsPanel"));
    QVERIFY(panel);
    setCutClipboard(QStringList{src});
    pasteInto(destination);

    QTRY_VERIFY_WITH_TIMEOUT(operationsPanelText(panel).contains(dstRoot.path()), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(operationsPanelShowsDone(panel), 10000);
    tabs->setCurrentIndex(0);
    QVERIFY(panel->isVisible());
    QVERIFY(operationsPanelShowsDone(panel));
    QVERIFY(operationsPanelText(panel).contains(QStringLiteral("mover.txt")));
    QVERIFY(!QFileInfo::exists(src));
    QCOMPARE(readTestFile(dstRoot.filePath(QStringLiteral("mover.txt"))), QByteArray("conteudo"));
}

void MainWindowTest::closeOriginTabThenCancelPendingConflict()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());
    const QString src = srcRoot.filePath(QStringLiteral("wait.txt"));
    const QString dst = dstRoot.filePath(QStringLiteral("wait.txt"));
    QVERIFY(writeTestFile(src, QByteArray("origem")));
    QVERIFY(writeTestFile(dst, QByteArray("destino")));

    std::atomic<bool> conflictReached{false};
    std::atomic<bool> releaseConflict{false};
    setConflictPendingHookForTests([&] {
        conflictReached.store(true);
        while (!releaseConflict.load())
            QThread::msleep(1);
    });
    const auto resetHook = qScopeGuard([] { setConflictPendingHookForTests({}); });

    MainWindow w(srcRoot.path());
    // O guard deve ser destruído ANTES de w: se uma verificação falhar com o
    // worker preso no hook, o destrutor de w não pode esperar por ele.
    const auto releaseAll = qScopeGuard([&] { releaseConflict.store(true); });
    w.show();
    QVERIFY(QTest::qWaitForWindowExposed(&w));
    auto *tabs = w.findChild<QTabWidget *>();
    QVERIFY(tabs);
    QAction *newTab = findAction(&w, QStringLiteral("Nova aba"));
    QVERIFY(newTab);
    newTab->trigger();
    newTab->trigger(); // manter duas abas após fechar a origem
    QCOMPARE(tabs->count(), 3);
    auto *destination = qobject_cast<FileTab *>(tabs->widget(1));
    QVERIFY(destination);
    QVERIFY(destination->goTo(dstRoot.path()));
    tabs->setCurrentIndex(1);

    auto *panel = w.findChild<QDockWidget *>(QStringLiteral("operationsPanel"));
    QVERIFY(panel);
    setCutClipboard(QStringList{src});
    pasteInto(destination);
    QTRY_VERIFY_WITH_TIMEOUT(conflictReached.load(), 3000);

    auto *cancel = panel->findChild<QAbstractButton *>(QStringLiteral("cancelBatch-1"));
    QVERIFY(cancel);
    QVERIFY(cancel->isEnabled());
    auto *closeButton = qobject_cast<QAbstractButton *>(
        tabs->tabBar()->tabButton(0, QTabBar::RightSide));
    QVERIFY(closeButton);
    closeButton->click();
    QCOMPARE(tabs->count(), 2);
    QVERIFY(cancel->isEnabled()); // o painel continua acessível após fechar a aba de origem
    QVERIFY(!operationsPanelText(panel).contains(QStringLiteral("encerrando")));
    auto *skip = panel->findChild<QAbstractButton *>(QStringLiteral("conflictSkip-1"));
    QVERIFY(skip);
    QVERIFY(skip->isEnabled());

    cancel->click();
    releaseConflict.store(true);
    QTRY_VERIFY_WITH_TIMEOUT(operationsPanelText(panel).contains(QStringLiteral("cancelado")),
                             10000);
    QVERIFY(!skip->isEnabled());
    QCOMPARE(readTestFile(src), QByteArray("origem"));
    QCOMPARE(readTestFile(dst), QByteArray("destino"));
    QVERIFY(!QFileInfo::exists(dstRoot.filePath(QStringLiteral("wait (2).txt"))));
}

void MainWindowTest::closeWindowCancelsAndWaitsAsynchronously()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());
    const QString src = srcRoot.filePath(QStringLiteral("blocked.bin"));
    const QByteArray payload(2 * 1024 * 1024, 'b');
    QVERIFY(writeTestFile(src, payload));

    std::atomic<bool> chunkReached{false};
    std::atomic<bool> releaseChunk{false};
    setAfterChunkHookForTests([&] {
        if (!chunkReached.exchange(true))
            while (!releaseChunk.load())
                QThread::msleep(1);
    });
    const auto resetHook = qScopeGuard([] { setAfterChunkHookForTests({}); });

    MainWindow w(srcRoot.path());
    const auto releaseAll = qScopeGuard([&] { releaseChunk.store(true); });
    w.show();
    QVERIFY(QTest::qWaitForWindowExposed(&w));
    auto *manager = w.findChild<OperationsManager *>();
    QVERIFY(manager);
    manager->setShutdownGraceMsForTests(20);
    QSignalSpy statusSpy(manager, &OperationsManager::shutdownStatus);
    QSignalSpy shutdownSpy(manager, &OperationsManager::shutdownFinished);
    QPointer<MainWindow> windowAlive(&w);
    QPointer<OperationsManager> managerAlive(manager);

    auto *tabs = w.findChild<QTabWidget *>();
    QVERIFY(tabs);
    QAction *newTab = findAction(&w, QStringLiteral("Nova aba"));
    QVERIFY(newTab);
    newTab->trigger();
    auto *destination = qobject_cast<FileTab *>(tabs->widget(1));
    QVERIFY(destination);
    QVERIFY(destination->goTo(dstRoot.path()));
    setCutClipboard(QStringList{src}, false); // cópia: forced chunked write mesmo no mesmo volume
    pasteInto(destination);
    QTRY_VERIFY_WITH_TIMEOUT(chunkReached.load(), 3000);

    QElapsedTimer timer;
    timer.start();
    w.close();
    QVERIFY2(timer.elapsed() < 1000, "close() não pode bloquear na thread da interface");
    QVERIFY(windowAlive);
    QVERIFY(managerAlive);
    QVERIFY(!w.isHidden());
    QCOMPARE(shutdownSpy.count(), 0);

    auto shutdownStatusSaysClosing = [&statusSpy] {
        for (int i = 0; i < statusSpy.count(); ++i)
            if (statusSpy.at(i).at(0).toString().contains(QStringLiteral("encerrando")))
                return true;
        return false;
    };
    QTRY_VERIFY_WITH_TIMEOUT(shutdownStatusSaysClosing(), 3000);
    QCOMPARE(shutdownSpy.count(), 0);

    releaseChunk.store(true);
    QVERIFY(shutdownSpy.wait(10000));
    QTRY_VERIFY_WITH_TIMEOUT(w.isHidden(), 3000);
    QCOMPARE(readTestFile(src), payload);
    QVERIFY(!QFileInfo::exists(dstRoot.filePath(QStringLiteral("blocked.bin"))));
}

void MainWindowTest::ownClipboardRewriteDoesNotConsumeNextBatch()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());
    const QString first = srcRoot.filePath(QStringLiteral("a.txt"));
    const QString second = srcRoot.filePath(QStringLiteral("b.txt"));
    QVERIFY(writeTestFile(first, QByteArray("primeiro")));
    QVERIFY(writeTestFile(second, QByteArray("segundo")));

    MainWindow w(dstRoot.path());
    w.show();
    QVERIFY(QTest::qWaitForWindowExposed(&w));
    auto *manager = w.findChild<OperationsManager *>();
    QVERIFY(manager);
    auto *panel = w.findChild<QDockWidget *>(QStringLiteral("operationsPanel"));
    QVERIFY(panel);
    auto *tabs = w.findChild<QTabWidget *>();
    QVERIFY(tabs);
    auto *destination = qobject_cast<FileTab *>(tabs->widget(0));
    QVERIFY(destination);
    QSignalSpy finishedSpy(manager, &OperationsManager::batchFinished);

    setCutClipboard(QStringList{first});
    const int initialGeneration = manager->clipboardGeneration();
    pasteInto(destination);
    // processEvents() dentro de pasteInto pode entregar batchFinished antes do wait().
    QTRY_VERIFY_WITH_TIMEOUT(finishedSpy.count() >= 1, 10000);
    QVERIFY(QFileInfo::exists(dstRoot.filePath(QStringLiteral("a.txt"))));
    QVERIFY(QApplication::clipboard()->mimeData()->urls().isEmpty());

    // A reescrita própria deixa a marca; um changed observado depois dela não
    // pode consumir a geração do próximo lote do usuário.
    const int afterRewrite = manager->clipboardGeneration();
    QVERIFY(afterRewrite >= initialGeneration);
    QMetaObject::invokeMethod(QApplication::clipboard(), "changed",
                              Q_ARG(QClipboard::Mode, QClipboard::Clipboard));
    QCOMPARE(manager->clipboardGeneration(), afterRewrite);

    setCutClipboard(QStringList{second});
    QVERIFY(manager->clipboardGeneration() > afterRewrite);
    pasteInto(destination);
    QTRY_VERIFY_WITH_TIMEOUT(finishedSpy.count() >= 2, 10000);
    const auto last = finishedSpy.at(finishedSpy.count() - 1);
    const auto results = last.at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).status, FileOps::Status::Done);
    QVERIFY(operationsPanelShowsDone(panel));
    QCOMPARE(readTestFile(dstRoot.filePath(QStringLiteral("b.txt"))), QByteArray("segundo"));
    QVERIFY(!QFileInfo::exists(second));
}

void MainWindowTest::failedSourceRemovalKeepsClipboardUrlAndPublishedCopy()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());
    const QString src = srcRoot.filePath(QStringLiteral("preserve-cut.txt"));
    const QByteArray payload("copia-publicada-origem-preservada");
    QVERIFY(writeTestFile(src, payload));

    std::atomic<int> publishes{0};
    setPublishHookForTests([&publishes](const QString &, const QString &, int *errorCode) {
        if (++publishes == 1) {
            if (errorCode)
                *errorCode = EXDEV;
            return false;
        }
        return true;
    });
    const auto resetPublish = qScopeGuard([] { setPublishHookForTests({}); });
    setRemoveSourceHookForTests([](const QString &) { return false; });
    const auto resetRemove = qScopeGuard([] { setRemoveSourceHookForTests({}); });

    MainWindow w(srcRoot.path());
    w.show();
    QVERIFY(QTest::qWaitForWindowExposed(&w));
    auto *manager = w.findChild<OperationsManager *>();
    QVERIFY(manager);
    auto *panel = w.findChild<QDockWidget *>(QStringLiteral("operationsPanel"));
    QVERIFY(panel);
    auto *tabs = w.findChild<QTabWidget *>();
    QVERIFY(tabs);
    QAction *newTab = findAction(&w, QStringLiteral("Nova aba"));
    QVERIFY(newTab);
    newTab->trigger();
    auto *destination = qobject_cast<FileTab *>(tabs->widget(1));
    QVERIFY(destination);
    QVERIFY(destination->goTo(dstRoot.path()));
    QSignalSpy finishedSpy(manager, &OperationsManager::batchFinished);

    setCutClipboard(QStringList{src});
    pasteInto(destination);
    QTRY_VERIFY_WITH_TIMEOUT(finishedSpy.count() >= 1, 10000);
    const auto results = finishedSpy.at(0).at(1).value<QVector<FileOps::Result>>();
    QCOMPARE(results.size(), 1);
    QVERIFY(results.at(0).status != FileOps::Status::Done);

    const QMimeData *mime = QApplication::clipboard()->mimeData();
    QVERIFY(mime);
    QVERIFY(mime->urls().contains(QUrl::fromLocalFile(src)));
    QVERIFY(QFileInfo::exists(src));
    QCOMPARE(readTestFile(dstRoot.filePath(QStringLiteral("preserve-cut.txt"))), payload);
    QVERIFY(operationsPanelText(panel).contains(QStringLiteral("remoção incompleta")));
}

void MainWindowTest::operationsPanelActionTracksDockVisibility()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());

    MainWindow w(root.path());
    w.show();
    QVERIFY(QTest::qWaitForWindowExposed(&w));
    auto *panel = w.findChild<QDockWidget *>(QStringLiteral("operationsPanel"));
    QVERIFY(panel);
    auto *action = w.findChild<QAction *>(QStringLiteral("operationsPanelAction"));
    QVERIFY(action);
    QVERIFY(!action->isChecked());
    QVERIFY(!panel->isVisible()); // o painel só aparece quando o primeiro lote é aceito

    panel->hide(); // equivalente ao botão X do dock (já oculto, cobre a sincronização)
    QApplication::processEvents();
    QVERIFY(!panel->isVisible());
    QVERIFY(!action->isChecked());

    action->trigger(); // primeiro clique mostra o painel
    QApplication::processEvents();
    QVERIFY(action->isChecked());
    QVERIFY(panel->isVisible());

    panel->hide(); // equivalente ao botão X do dock
    QApplication::processEvents();
    QVERIFY(!panel->isVisible());
    QVERIFY2(!action->isChecked(), "ação segue marcada depois de fechar o painel pelo dock");

    action->trigger(); // primeiro clique após o hide deve mostrar o painel
    QApplication::processEvents();
    QVERIFY(action->isChecked());
    QVERIFY(panel->isVisible());

    panel->hide();
    QApplication::processEvents();
    QVERIFY(!action->isChecked());
    action->trigger();
    QApplication::processEvents();
    QVERIFY(panel->isVisible());
}

void MainWindowTest::operationsPanelAppearsWithFirstBatch()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());
    const QString source = srcRoot.filePath(QStringLiteral("primeiro-lote.txt"));
    QVERIFY(writeTestFile(source, QByteArray("conteudo")));

    MainWindow w(dstRoot.path());
    w.show();
    QVERIFY(QTest::qWaitForWindowExposed(&w));
    auto *panel = w.findChild<QDockWidget *>(QStringLiteral("operationsPanel"));
    auto *action = w.findChild<QAction *>(QStringLiteral("operationsPanelAction"));
    auto *tabs = w.findChild<QTabWidget *>();
    QVERIFY(panel && action && tabs);
    QVERIFY(!panel->isVisible());
    QVERIFY(!action->isChecked());

    setCutClipboard(QStringList{source});
    pasteInto(qobject_cast<FileTab *>(tabs->widget(0)));
    QTRY_VERIFY_WITH_TIMEOUT(panel->isVisible(), 3000);
    QVERIFY(action->isChecked());
    QTRY_VERIFY_WITH_TIMEOUT(operationsPanelShowsDone(panel), 10000);
    QVERIFY(operationsPanelText(panel).contains(QStringLiteral("primeiro-lote.txt")));
}

void MainWindowTest::pasteDuringShutdownDoesNotReportStartedBatch()
{
    QTemporaryDir srcRoot;
    QTemporaryDir dstRoot;
    QVERIFY(srcRoot.isValid());
    QVERIFY(dstRoot.isValid());
    const QString src = srcRoot.filePath(QStringLiteral("durante-shutdown.txt"));
    QVERIFY(writeTestFile(src, QByteArray("conteudo")));

    MainWindow w(dstRoot.path());
    w.show();
    QVERIFY(QTest::qWaitForWindowExposed(&w));
    auto *manager = w.findChild<OperationsManager *>();
    QVERIFY(manager);
    manager->setShutdownGraceMsForTests(1000);
    QSignalSpy finishedSpy(manager, &OperationsManager::batchFinished);
    auto *status = w.findChild<QStatusBar *>();
    QVERIFY(status);
    auto *tabs = w.findChild<QTabWidget *>();
    QVERIFY(tabs);
    auto *tab = qobject_cast<FileTab *>(tabs->widget(0));
    QVERIFY(tab);
    QSignalSpy tabStatusSpy(tab, &FileTab::statusMessage);

    manager->requestShutdown();
    QVERIFY(!manager->hasActiveBatches());
    status->clearMessage();
    setCutClipboard(QStringList{src}, false); // cópia: o destino é outro diretório
    pasteInto(tab);

    auto noStartedMessage = [](const QSignalSpy &spy) {
        for (int i = 0; i < spy.count(); ++i)
            if (spy.at(i).at(0).toString().contains(QStringLiteral("Operação iniciada")))
                return false;
        return true;
    };
    QVERIFY2(noStartedMessage(tabStatusSpy), "FileTab confirmou lote iniciado durante shutdown");
    QVERIFY2(!status->currentMessage().contains(QStringLiteral("Operação iniciada")),
             "barra de status confirmou lote iniciado durante shutdown");
    QCOMPARE(finishedSpy.count(), 0);
    QVERIFY(!manager->hasActiveBatches());
    QVERIFY(QFileInfo::exists(src));
    QVERIFY(!QFileInfo::exists(dstRoot.filePath(QStringLiteral("durante-shutdown.txt"))));
}

void MainWindowTest::favoritesAppearInAllTabsAndPresets()
{
    TempConfig config;
    clearFavorites();
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString dirA = root.filePath(QStringLiteral("a"));
    QVERIFY(QDir().mkpath(dirA));

    MainWindow w(root.path());
    w.show();
    QVERIFY(w.favorites()->add(dirA, QStringLiteral("A")));
    QVERIFY(findAction(&w, QStringLiteral("Nova aba")));
    findAction(&w, QStringLiteral("Nova aba"))->trigger();
    QApplication::processEvents();

    const QList<FileTab *> tabs = w.findChildren<FileTab *>();
    QCOMPARE(tabs.size(), 2);
    for (const QString &preset : { QStringLiteral("Compacta"), QStringLiteral("Equilibrada"),
                                   QStringLiteral("Avançada") }) {
        QVERIFY2(choosePreset(&w, preset), qPrintable(preset + QStringLiteral(" inacessível")));
        for (FileTab *tab : tabs) {
            auto *places = tab->findChild<QListWidget *>(QStringLiteral("places"));
            QVERIFY(places);
            QListWidgetItem *item = favoriteItem(places, dirA);
            QVERIFY2(item, qPrintable(preset + QStringLiteral(": favorito ausente")));
            QCOMPARE(item->data(FileTab::FavoriteIndexRole).toInt(), 0);
            QVERIFY(!item->isHidden());
        }
    }
}

void MainWindowTest::compactShowsFavoritesSectionHideTab()
{
    TempConfig config;
    clearFavorites();
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString dirA = root.filePath(QStringLiteral("a"));
    QVERIFY(QDir().mkpath(dirA));

    MainWindow w(root.path());
    w.show();
    QVERIFY(choosePreset(&w, QStringLiteral("Compacta")));
    QVERIFY(w.favorites()->add(dirA, QStringLiteral("A")));

    auto *tab = w.findChild<FileTab *>();
    QVERIFY(tab);
    auto *places = tab->findChild<QListWidget *>(QStringLiteral("places"));
    QVERIFY(places);

    QListWidgetItem *section = sectionItem(places, QStringLiteral("favorites"));
    QVERIFY(section);
    QVERIFY(!section->isHidden());
    QVERIFY2(section->text().contains(QStringLiteral("Favoritos (1)")),
             qPrintable(section->text()));
    QVERIFY2(!sectionItem(places, QStringLiteral("places")),
             "cabeçalho Lugares não deve mais existir");
    QVERIFY2(!sectionItem(places, QStringLiteral("tab")),
             "cabeçalho Da aba não deve mais existir");
    QListWidgetItem *separator = separatorItem(places);
    QVERIFY(separator);
    QVERIFY2(!separator->isHidden(), "divisória oculta com favorito visível");

    QListWidgetItem *item = favoriteItem(places, dirA);
    QVERIFY(item);
    QVERIFY(!item->isHidden());
    const QRect sectionRect = places->visualItemRect(section);
    QTest::mouseClick(places->viewport(), Qt::LeftButton, Qt::KeyboardModifiers(),
                      sectionRect.center());
    QVERIFY2(item->isHidden(), "clique no cabeçalho não recolheu os favoritos");
    QVERIFY2(separator->isHidden(), "divisória sobrou com o bloco de favoritos recolhido");
    QTest::mouseClick(places->viewport(), Qt::LeftButton, Qt::KeyboardModifiers(),
                      sectionRect.center());
    QVERIFY2(!item->isHidden(), "clique no cabeçalho não expandiu os favoritos");
    QVERIFY2(!separator->isHidden(), "divisória não voltou com os favoritos expandidos");
}

void MainWindowTest::sidebarSeparatorReplacesSectionHeaders()
{
    TempConfig config;
    clearFavorites();
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString dirA = root.filePath(QStringLiteral("a"));
    QVERIFY(QDir().mkpath(dirA));

    MainWindow w(root.path());
    w.show();
    QVERIFY(w.favorites()->add(dirA, QStringLiteral("A")));

    auto *tab = w.findChild<FileTab *>();
    QVERIFY(tab);
    auto *places = tab->findChild<QListWidget *>(QStringLiteral("places"));
    QVERIFY(places);

    for (const QString &preset : { QStringLiteral("Compacta"), QStringLiteral("Equilibrada"),
                                   QStringLiteral("Avançada") }) {
        QVERIFY2(choosePreset(&w, preset), qPrintable(preset));
        QApplication::processEvents();
        QVERIFY2(!sectionItem(places, QStringLiteral("places")),
                 qPrintable(preset + QStringLiteral(": cabeçalho Lugares presente")));
        QVERIFY2(!sectionItem(places, QStringLiteral("tab")),
                 qPrintable(preset + QStringLiteral(": cabeçalho Da aba presente")));

        QListWidgetItem *separator = separatorItem(places);
        QVERIFY(separator);
        QVERIFY2(!separator->isHidden(),
                 qPrintable(preset + QStringLiteral(": divisória oculta com favorito visível")));
        QCOMPARE(separator->flags(), Qt::ItemFlags(Qt::NoItemFlags));

        int lastPlace = -1;
        int firstFavorite = places->count();
        for (int i = 0; i < places->count(); ++i) {
            QListWidgetItem *item = places->item(i);
            if (item->data(FileTab::PlaceSectionRole).isValid())
                continue;
            if (item->data(FileTab::FavoriteIndexRole).isValid()) {
                firstFavorite = qMin(firstFavorite, i);
                continue;
            }
            const QString group = item->data(FileTab::PlaceGroupRole).toString();
            if (group == QStringLiteral("places") || group == QStringLiteral("home"))
                lastPlace = qMax(lastPlace, i);
        }
        const int separatorRow = places->row(separator);
        QVERIFY2(separatorRow > lastPlace,
                 qPrintable(preset + QStringLiteral(": divisória antes dos atalhos padrão")));
        QVERIFY2(separatorRow < firstFavorite,
                 qPrintable(preset + QStringLiteral(": divisória depois dos favoritos")));
    }
}

void MainWindowTest::sidebarSeparatorOnlyWithVisibleFavorites()
{
    TempConfig config;
    clearFavorites();
    QTemporaryDir root;
    QVERIFY(root.isValid());

    MainWindow w(root.path());
    w.show();
    auto *tab = w.findChild<FileTab *>();
    QVERIFY(tab);
    auto *places = tab->findChild<QListWidget *>(QStringLiteral("places"));
    QVERIFY(places);
    QVERIFY(separatorItem(places));
    QVERIFY2(separatorItem(places)->isHidden(), "divisória visível sem favoritos");

    QVERIFY(choosePreset(&w, QStringLiteral("Compacta")));
    QVERIFY(w.favorites()->add(root.path(), QStringLiteral("A")));
    QApplication::processEvents();
    QVERIFY(!separatorItem(places)->isHidden());

    QListWidgetItem *header = sectionItem(places, QStringLiteral("favorites"));
    QVERIFY(header);
    places->scrollToItem(header);
    QTest::mouseClick(places->viewport(), Qt::LeftButton, Qt::KeyboardModifiers(),
                      places->visualItemRect(header).center());
    QVERIFY2(separatorItem(places)->isHidden(),
             "divisória sobrou com o bloco de favoritos recolhido");
    QTest::mouseClick(places->viewport(), Qt::LeftButton, Qt::KeyboardModifiers(),
                      places->visualItemRect(header).center());
    QVERIFY2(!separatorItem(places)->isHidden(),
             "divisória não voltou com o bloco de favoritos expandido");
}

void MainWindowTest::sidebarSeparatorFollowsPalette()
{
    TempConfig config;
    clearFavorites();
    QTemporaryDir root;
    QVERIFY(root.isValid());

    MainWindow w(root.path());
    w.show();
    QVERIFY(w.favorites()->add(root.path(), QStringLiteral("A")));
    auto *tab = w.findChild<FileTab *>();
    QVERIFY(tab);
    auto *places = tab->findChild<QListWidget *>(QStringLiteral("places"));
    QVERIFY(places);
    QListWidgetItem *separator = separatorItem(places);
    QVERIFY(separator);
    const QModelIndex index = places->indexFromItem(separator);
    QVERIFY(index.isValid());

    const QRect rect(0, 0, 120, 12);
    const auto sample = [&](const QColor &mid) {
        QPalette palette = places->palette();
        palette.setColor(QPalette::Mid, mid);
        QImage image(rect.size(), QImage::Format_ARGB32);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        QStyleOptionViewItem option;
        option.rect = rect;
        option.palette = palette;
        option.state = QStyle::State_Enabled;
        option.font = places->font();
        places->itemDelegate()->paint(&painter, option, index);
        painter.end();
        return image.pixelColor(rect.center().x(), rect.center().y());
    };

    const QColor lightMid(QStringLiteral("#c8c8c8"));
    const QColor darkMid(QStringLiteral("#3c3c3c"));
    QCOMPARE(sample(lightMid), lightMid);
    QCOMPARE(sample(darkMid), darkMid);
}

void MainWindowTest::brokenFavoriteAfterExternalRemoval()
{
    TempConfig config;
    clearFavorites();
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString gone = root.filePath(QStringLiteral("sumiu"));
    const QString other = root.filePath(QStringLiteral("outro"));
    QVERIFY(QDir().mkpath(gone));
    QVERIFY(QDir().mkpath(other));

    MainWindow w(root.path());
    w.show();
    QVERIFY(w.favorites()->add(gone, QStringLiteral("Sumiu")));
    QVERIFY(QDir(root.path()).rmdir(QStringLiteral("sumiu")));
    QVERIFY(w.favorites()->add(other, QStringLiteral("gatilho")));

    auto *places = w.findChild<FileTab *>()->findChild<QListWidget *>(QStringLiteral("places"));
    QVERIFY(places);
    QListWidgetItem *item = favoriteItem(places, gone);
    QVERIFY(item);
    QVERIFY2(item->flags() & Qt::ItemIsEnabled, "favorito quebrado saiu da navegação por teclado");
    QVERIFY2(item->toolTip().contains(QStringLiteral("Caminho indisponível")),
             qPrintable(item->toolTip()));
}

void MainWindowTest::mainwindowOpensWithCorruptedFavorites()
{
    TempConfig config;
    clearFavorites();
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QSettings(AppSettings::organization(), AppSettings::application())
        .setValue(QStringLiteral("favorites/items"), QStringLiteral("{"));

    MainWindow w(root.path());
    w.show();
    auto *places = w.findChild<FileTab *>()->findChild<QListWidget *>(QStringLiteral("places"));
    QVERIFY(places);
    for (int i = 0; i < places->count(); ++i)
        QVERIFY(!places->item(i)->data(FileTab::FavoriteIndexRole).isValid());
}

void MainWindowTest::fixFromContextMenuUpdatesBothTabs()
{
    TempConfig config;
    clearFavorites();
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString dir = root.filePath(QStringLiteral("fixar"));
    QVERIFY(QDir().mkpath(dir));

    MainWindow w(root.path());
    w.show();
    QVERIFY(findAction(&w, QStringLiteral("Nova aba")));
    findAction(&w, QStringLiteral("Nova aba"))->trigger();
    QApplication::processEvents();
    const QList<FileTab *> tabs = w.findChildren<FileTab *>();
    QCOMPARE(tabs.size(), 2);

    tabs.first()->goTo(dir);
    QApplication::processEvents();
    QVERIFY(triggerFavoritePinAction(tabs.first()));

    QCOMPARE(w.favorites()->count(), 1);
    for (FileTab *tab : tabs) {
        auto *places = tab->findChild<QListWidget *>(QStringLiteral("places"));
        QVERIFY(places);
        QVERIFY2(favoriteItem(places, dir), "favorito ausente em uma das abas");
    }
    auto *places = tabs.first()->findChild<QListWidget *>(QStringLiteral("places"));
    QVERIFY(places->currentItem());
    QCOMPARE(places->currentItem()->data(Qt::UserRole).toString(), QDir::cleanPath(dir));
}

void MainWindowTest::fixActionDisabledWhenAlreadyFavorite()
{
    TempConfig config;
    clearFavorites();
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString dir = root.filePath(QStringLiteral("fixar"));
    QVERIFY(QDir().mkpath(dir));

    MainWindow w(root.path());
    w.show();
    auto *tab = w.findChild<FileTab *>();
    QVERIFY(tab);
    tab->goTo(dir);
    QVERIFY(triggerFavoritePinAction(tab));
    QVERIFY(!favoritePinActionEnabled(tab));
}

void MainWindowTest::moveAndRemoveFromPlacesMenuSyncTabs()
{
    TempConfig config;
    clearFavorites();
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString a = root.filePath(QStringLiteral("a"));
    const QString b = root.filePath(QStringLiteral("b"));
    QVERIFY(QDir().mkpath(a));
    QVERIFY(QDir().mkpath(b));

    MainWindow w(root.path());
    w.show();
    QVERIFY(w.favorites()->add(a, QStringLiteral("A")));
    QVERIFY(w.favorites()->add(b, QStringLiteral("B")));
    QVERIFY(findAction(&w, QStringLiteral("Nova aba")));
    findAction(&w, QStringLiteral("Nova aba"))->trigger();
    QApplication::processEvents();
    const QList<FileTab *> tabs = w.findChildren<FileTab *>();
    QCOMPARE(tabs.size(), 2);

    QVERIFY(triggerPlacesFavoriteAction(tabs.first(), a, QStringLiteral("favoriteMoveDownAction")));
    QCOMPARE(w.favorites()->items().at(0).label, QStringLiteral("B"));
    QCOMPARE(w.favorites()->items().at(1).label, QStringLiteral("A"));
    for (FileTab *tab : tabs) {
        auto *places = tab->findChild<QListWidget *>(QStringLiteral("places"));
        QVERIFY(places->indexFromItem(favoriteItem(places, b)).row()
                < places->indexFromItem(favoriteItem(places, a)).row());
    }

    QVERIFY(triggerPlacesFavoriteAction(tabs.first(), b, QStringLiteral("favoriteRemoveAction")));
    QCOMPARE(w.favorites()->count(), 1);
    for (FileTab *tab : tabs) {
        auto *places = tab->findChild<QListWidget *>(QStringLiteral("places"));
        QVERIFY(!favoriteItem(places, b));
        QVERIFY(favoriteItem(places, a));
    }
}

void MainWindowTest::fixBrokenPathKeepsLabelAndPosition()
{
    TempConfig config;
    clearFavorites();
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString first = root.filePath(QStringLiteral("primeiro"));
    const QString broken = root.filePath(QStringLiteral("sumiu"));
    const QString target = root.filePath(QStringLiteral("novo"));
    QVERIFY(QDir().mkpath(first));
    QVERIFY(QDir().mkpath(target));

    MainWindow w(root.path());
    w.show();
    QVERIFY(w.favorites()->add(first, QStringLiteral("Primeiro")));
    QVERIFY(w.favorites()->add(broken, QStringLiteral("Quebrado")));
    QVERIFY(findAction(&w, QStringLiteral("Nova aba")));
    findAction(&w, QStringLiteral("Nova aba"))->trigger();
    QApplication::processEvents();
    const QList<FileTab *> tabs = w.findChildren<FileTab *>();
    QCOMPARE(tabs.size(), 2);

    setFixPathDialogHookForTests([&target](const QString &) { return QDir::cleanPath(target); });
    const auto restoreHook = qScopeGuard([] { setFixPathDialogHookForTests({}); });
    QVERIFY(triggerPlacesFavoriteAction(tabs.first(), broken, QStringLiteral("favoriteFixAction")));

    QCOMPARE(w.favorites()->count(), 2);
    QCOMPARE(w.favorites()->items().at(1).path, QDir::cleanPath(target));
    QCOMPARE(w.favorites()->items().at(1).label, QStringLiteral("Quebrado"));
    for (FileTab *tab : tabs) {
        auto *places = tab->findChild<QListWidget *>(QStringLiteral("places"));
        QListWidgetItem *item = favoriteItem(places, target);
        QVERIFY(item);
        QVERIFY(item->flags() & Qt::ItemIsEnabled);
        QVERIFY(!item->toolTip().contains(QStringLiteral("Caminho indisponível")));
    }
}

void MainWindowTest::fixDuplicateShowsStatusAndKeepsItem()
{
    TempConfig config;
    clearFavorites();
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString a = root.filePath(QStringLiteral("a"));
    const QString b = root.filePath(QStringLiteral("b"));
    QVERIFY(QDir().mkpath(a));
    QVERIFY(QDir().mkpath(b));

    MainWindow w(root.path());
    w.show();
    QVERIFY(w.favorites()->add(a, QStringLiteral("A")));
    QVERIFY(w.favorites()->add(b, QStringLiteral("B")));

    auto *tab = w.findChild<FileTab *>();
    QVERIFY(tab);
    QSignalSpy statusSpy(tab, &FileTab::statusMessage);
    setFixPathDialogHookForTests([&b](const QString &) { return QDir::cleanPath(b); });
    const auto restoreHook = qScopeGuard([] { setFixPathDialogHookForTests({}); });
    QVERIFY(triggerPlacesFavoriteAction(tab, a, QStringLiteral("favoriteFixAction")));

    QCOMPARE(w.favorites()->count(), 2);
    QCOMPARE(w.favorites()->items().at(0).path, QDir::cleanPath(a));
    bool warned = false;
    for (const QList<QVariant> &args : statusSpy)
        if (args.value(0).toString().contains(QStringLiteral("Caminho já está nos favoritos")))
            warned = true;
    QVERIFY(warned);

    statusSpy.clear();
    setFixPathDialogHookForTests([&root](const QString &) {
        return root.filePath(QStringLiteral("inexistente"));
    });
    QVERIFY(triggerPlacesFavoriteAction(tab, a, QStringLiteral("favoriteFixAction")));
    QCOMPARE(w.favorites()->count(), 2);
    warned = false;
    for (const QList<QVariant> &args : statusSpy)
        if (args.value(0).toString().contains(QStringLiteral("Não foi possível corrigir")))
            warned = true;
    QVERIFY(warned);
}

void MainWindowTest::dragReorderPersistsAndSyncsTabs()
{
    TempConfig config;
    clearFavorites();
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString a = root.filePath(QStringLiteral("a"));
    const QString b = root.filePath(QStringLiteral("b"));
    const QString c = root.filePath(QStringLiteral("c"));
    QVERIFY(QDir().mkpath(a));
    QVERIFY(QDir().mkpath(b));
    QVERIFY(QDir().mkpath(c));

    MainWindow w(root.path());
    w.show();
    QVERIFY(w.favorites()->add(a, QStringLiteral("A")));
    QVERIFY(w.favorites()->add(b, QStringLiteral("B")));
    QVERIFY(w.favorites()->add(c, QStringLiteral("C")));
    QVERIFY(findAction(&w, QStringLiteral("Nova aba")));
    findAction(&w, QStringLiteral("Nova aba"))->trigger();
    QApplication::processEvents();
    const QList<FileTab *> tabs = w.findChildren<FileTab *>();
    QCOMPARE(tabs.size(), 2);

    auto *places = tabs.first()->findChild<QListWidget *>(QStringLiteral("places"));
    QVERIFY(places);
    QListWidgetItem *itemA = favoriteItem(places, a);
    QListWidgetItem *itemC = favoriteItem(places, c);
    QVERIFY(itemA && itemC);
    const int rowA = places->row(itemA);
    const int rowC = places->row(itemC);
    places->takeItem(rowA);
    places->insertItem(rowC, itemA);
    QVERIFY(QMetaObject::invokeMethod(places->model(), "rowsMoved", Q_ARG(QModelIndex, QModelIndex()),
                                      Q_ARG(int, rowA), Q_ARG(int, rowA),
                                      Q_ARG(QModelIndex, QModelIndex()), Q_ARG(int, rowC)));
    QApplication::processEvents();

    const QVector<FavoritesModel::Favorite> items = w.favorites()->items();
    QCOMPARE(items.size(), 3);
    QCOMPARE(items.at(0).label, QStringLiteral("B"));
    QCOMPARE(items.at(1).label, QStringLiteral("C"));
    QCOMPARE(items.at(2).label, QStringLiteral("A"));
    for (FileTab *tab : tabs) {
        auto *side = tab->findChild<QListWidget *>(QStringLiteral("places"));
        QCOMPARE(side->indexFromItem(favoriteItem(side, b)).row()
                 < side->indexFromItem(favoriteItem(side, c)).row(), true);
        QCOMPARE(side->indexFromItem(favoriteItem(side, c)).row()
                 < side->indexFromItem(favoriteItem(side, a)).row(), true);
    }
    FavoritesModel persisted;
    QCOMPARE(persisted.count(), 3);
    QCOMPARE(persisted.items().at(0).label, QStringLiteral("B"));
    QCOMPARE(persisted.items().at(1).label, QStringLiteral("C"));
    QCOMPARE(persisted.items().at(2).label, QStringLiteral("A"));
    QCOMPARE(persisted.items().at(0).path, QDir::cleanPath(b));
    QCOMPARE(persisted.items().at(1).path, QDir::cleanPath(c));
    QCOMPARE(persisted.items().at(2).path, QDir::cleanPath(a));
}

void MainWindowTest::nonFavoriteItemsRejectDragAndDrop()
{
    TempConfig config;
    clearFavorites();
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString dir = root.filePath(QStringLiteral("a"));
    QVERIFY(QDir().mkpath(dir));

    MainWindow w(root.path());
    w.show();
    QVERIFY(w.favorites()->add(dir, QStringLiteral("A")));
    auto *places = w.findChild<FileTab *>()->findChild<QListWidget *>(QStringLiteral("places"));
    QVERIFY(places);

    const Qt::ItemFlags forbidden = Qt::ItemIsDragEnabled | Qt::ItemIsDropEnabled;
    QListWidgetItem *separator = separatorItem(places);
    QVERIFY(separator);
    QCOMPARE(separator->flags(), Qt::ItemFlags(Qt::NoItemFlags));
    for (int i = 0; i < places->count(); ++i) {
        QListWidgetItem *item = places->item(i);
        if (item->data(FileTab::FavoriteIndexRole).isValid())
            continue;
        if (!item->data(Qt::UserRole).toString().isEmpty() || item->data(FileTab::PlaceSectionRole).isValid())
            QCOMPARE(item->flags() & forbidden, Qt::ItemFlags{});
    }
    QListWidgetItem *favorite = favoriteItem(places, dir);
    QVERIFY(favorite);
    QVERIFY(favorite->flags() & Qt::ItemIsDragEnabled);
    QVERIFY(favorite->flags() & Qt::ItemIsDropEnabled);
}

void MainWindowTest::favoritesSurviveRestart()
{
    TempConfig config;
    clearFavorites();
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString a = root.filePath(QStringLiteral("a"));
    const QString b = root.filePath(QStringLiteral("b"));
    QVERIFY(QDir().mkpath(a));
    QVERIFY(QDir().mkpath(b));

    {
        MainWindow w(root.path());
        w.show();
        auto *tab = w.findChild<FileTab *>();
        QVERIFY(tab);
        tab->goTo(a);
        QVERIFY(triggerFavoritePinAction(tab));
        tab->goTo(b);
        QVERIFY(triggerFavoritePinAction(tab));
        QVERIFY(triggerPlacesFavoriteAction(tab, a, QStringLiteral("favoriteMoveDownAction")));
        QCOMPARE(w.favorites()->items().at(0).path, QDir::cleanPath(b));
        QCOMPARE(w.favorites()->items().at(1).path, QDir::cleanPath(a));
    }

    {
        MainWindow w(root.path());
        w.show();
        QCOMPARE(w.favorites()->count(), 2);
        QCOMPARE(w.favorites()->items().at(0).path, QDir::cleanPath(b));
        QCOMPARE(w.favorites()->items().at(1).path, QDir::cleanPath(a));
        auto *places = w.findChild<FileTab *>()->findChild<QListWidget *>(QStringLiteral("places"));
        QVERIFY(places);
        QListWidgetItem *itemB = favoriteItem(places, b);
        QListWidgetItem *itemA = favoriteItem(places, a);
        QVERIFY(itemB && itemA);
        QVERIFY(places->indexFromItem(itemB).row() < places->indexFromItem(itemA).row());
    }
}

void MainWindowTest::favoritesSectionTogglesFromKeyboard()
{
    TempConfig config;
    clearFavorites();
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString dirA = root.filePath(QStringLiteral("a"));
    QVERIFY(QDir().mkpath(dirA));

    MainWindow w(root.path());
    w.show();
    QVERIFY(choosePreset(&w, QStringLiteral("Compacta")));
    QVERIFY(w.favorites()->add(dirA, QStringLiteral("A")));

    auto *places = w.findChild<FileTab *>()->findChild<QListWidget *>(QStringLiteral("places"));
    QVERIFY(places);
    QListWidgetItem *section = sectionItem(places, QStringLiteral("favorites"));
    QListWidgetItem *item = favoriteItem(places, dirA);
    QVERIFY(section);
    QVERIFY(item);
    QVERIFY2(section->flags() & Qt::ItemIsSelectable, "cabeçalho não pode receber foco");
    places->setCurrentItem(section);
    QTest::keyClick(places, Qt::Key_Space);
    QVERIFY2(item->isHidden(), "Espaço não recolheu os favoritos");
    QTest::keyClick(places, Qt::Key_Space);
    QVERIFY2(!item->isHidden(), "Espaço não expandiu os favoritos");
}

void MainWindowTest::brokenFavoriteReachableByKeyboard()
{
    TempConfig config;
    clearFavorites();
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString gone = root.filePath(QStringLiteral("sumiu"));
    const QString target = root.filePath(QStringLiteral("novo"));
    QVERIFY(QDir().mkpath(gone));
    QVERIFY(QDir().mkpath(target));

    MainWindow w(root.path());
    w.show();
    QVERIFY(w.favorites()->add(gone, QStringLiteral("Sumiu")));
    QVERIFY(QDir(root.path()).rmdir(QStringLiteral("sumiu")));

    auto *tab = w.findChild<FileTab *>();
    QVERIFY(tab);
    auto *places = tab->findChild<QListWidget *>(QStringLiteral("places"));
    QVERIFY(places);
    QListWidgetItem *broken = favoriteItem(places, gone);
    QVERIFY(broken);
    QVERIFY2(broken->flags() & Qt::ItemIsEnabled, "favorito quebrado saiu da navegação");
    QVERIFY2(broken->flags() & Qt::ItemIsSelectable, "favorito quebrado não pode ser selecionado");

    places->setCurrentItem(nullptr);
    bool reached = false;
    for (int i = 0; i < places->count() + 2 && !reached; ++i) {
        QTest::keyClick(places, Qt::Key_Down);
        reached = places->currentItem() == broken;
    }
    QVERIFY2(reached, "teclado não alcança favorito com caminho indisponível");

    setFixPathDialogHookForTests([&target](const QString &) { return QDir::cleanPath(target); });
    const auto restoreDialog = qScopeGuard([] { setFixPathDialogHookForTests({}); });
    bool fixed = false;
    setPlacesMenuHookForTests([&fixed](QMenu *menu, int) {
        QTimer::singleShot(0, [] { closePopups(); });
        QAction *action = actionByObjectName(menu, QStringLiteral("favoriteFixAction"));
        if (action && action->isEnabled()) {
            fixed = true;
            action->trigger();
        }
    });
    const auto restoreMenu = qScopeGuard([] { setPlacesMenuHookForTests({}); });

    QTest::keyClick(places, Qt::Key_Menu);
    QApplication::processEvents();
    QVERIFY2(fixed, "tecla de contexto não abriu Corrigir caminho para favorito quebrado");
    QCOMPARE(w.favorites()->items().first().path, QDir::cleanPath(target));
    QVERIFY(favoriteItem(places, target));
}

void MainWindowTest::altArrowKeepsSelectionOnFavorite()
{
    TempConfig config;
    clearFavorites();
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString dirA = root.filePath(QStringLiteral("a"));
    const QString dirB = root.filePath(QStringLiteral("b"));
    const QString dirC = root.filePath(QStringLiteral("c"));
    QVERIFY(QDir().mkpath(dirA));
    QVERIFY(QDir().mkpath(dirB));
    QVERIFY(QDir().mkpath(dirC));

    MainWindow w(root.path());
    w.show();
    QVERIFY(w.favorites()->add(dirA, QStringLiteral("A")));
    QVERIFY(w.favorites()->add(dirB, QStringLiteral("B")));
    QVERIFY(w.favorites()->add(dirC, QStringLiteral("C")));

    auto *tab = w.findChild<FileTab *>();
    QVERIFY(tab);
    auto *places = tab->findChild<QListWidget *>(QStringLiteral("places"));
    QVERIFY(places);
    QListWidgetItem *itemB = favoriteItem(places, dirB);
    QVERIFY(itemB);
    places->setCurrentItem(itemB);

    QTest::keyClick(places, Qt::Key_Up, Qt::AltModifier);
    QCOMPARE(selectedPlacePath(tab), QDir::cleanPath(dirB));
    QVERIFY2(places->currentItem()
                 && places->currentItem()->data(FileTab::FavoriteIndexRole).isValid(),
             "Alt+Up selecionou um cabeçalho");
}

void MainWindowTest::favoritesDragStartsOnlyFromHandle()
{
    TempConfig config;
    clearFavorites();
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString a = root.filePath(QStringLiteral("a"));
    const QString b = root.filePath(QStringLiteral("b"));
    QVERIFY(QDir().mkpath(a));
    QVERIFY(QDir().mkpath(b));

    MainWindow w(root.path());
    w.show();
    QVERIFY(w.favorites()->add(a, QStringLiteral("A")));
    QVERIFY(w.favorites()->add(b, QStringLiteral("B")));

    auto *places = w.findChild<FileTab *>()->findChild<QListWidget *>(QStringLiteral("places"));
    QVERIFY(places);
    QListWidgetItem *itemA = favoriteItem(places, a);
    QListWidgetItem *itemB = favoriteItem(places, b);
    QVERIFY(itemA);
    QVERIFY(itemB);
    const QRect rectA = places->visualItemRect(itemA);
    const QRect rectB = places->visualItemRect(itemB);
    QVERIFY2(rectA.isValid() && rectB.isValid(), "favoritos sem geometria visível");
    const QPoint textPos(rectA.left() + 40, rectA.center().y());
    const QPoint handlePos(rectA.right() - 7, rectA.center().y());
    const QPoint target(rectB.center().x(), rectB.center().y());

    QVERIFY2(itemA->flags() & Qt::ItemIsDragEnabled, "favorito não permite arraste pela alça");
    QVERIFY2(!favoriteDragHandleAt(places, textPos), "arraste começa pelo texto do favorito");
    QVERIFY2(favoriteDragHandleAt(places, handlePos), "alça de arraste ausente no favorito");
}

void MainWindowTest::validFavoriteOpensWithEnter()
{
    TempConfig config;
    clearFavorites();
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString start = root.filePath(QStringLiteral("inicio"));
    const QString target = root.filePath(QStringLiteral("alvo"));
    QVERIFY(QDir().mkpath(start));
    QVERIFY(QDir().mkpath(target));

    MainWindow w(start);
    w.show();
    QVERIFY(w.favorites()->add(target, QStringLiteral("Alvo")));

    auto *tab = w.findChild<FileTab *>();
    QVERIFY(tab);
    auto *places = tab->findChild<QListWidget *>(QStringLiteral("places"));
    QVERIFY(places);
    QListWidgetItem *item = favoriteItem(places, target);
    QVERIFY(item);
    places->setCurrentItem(item);
    QCOMPARE(tab->currentPath(), QDir::cleanPath(start));

    QTest::keyClick(places, Qt::Key_Return);
    QApplication::processEvents();
    QCOMPARE(tab->currentPath(), QDir::cleanPath(target));
}



void MainWindowTest::homeEntryIsFirstAndUniqueAcrossPresetsAndEdits()
{
    QTemporaryDir dir;
    TempConfig config;  // isola XDG_CONFIG_HOME e QSettings da config real
    MainWindow w(dir.path());
    auto *model = w.favorites();
    QVERIFY(model->add(dir.path()));
    auto *places = w.findChild<QListWidget *>(QStringLiteral("places"));
    QVERIFY(places);
    const auto countHome = [places] {
        int n = 0;
        for (int i = 0; i < places->count(); ++i)
            if (places->item(i)->data(Qt::UserRole).toString() == FileTab::HomeRoute)
                ++n;
        return n;
    };
    QCOMPARE(countHome(), 1);
    QCOMPARE(places->item(0)->data(Qt::UserRole).toString(), FileTab::HomeRoute);
    QVERIFY(!places->item(0)->isHidden());
    for (UiPreset preset : {UiPreset::Compact, UiPreset::Balanced, UiPreset::Advanced}) {
        qobject_cast<FileTab *>(w.findChild<QTabWidget *>()->currentWidget())->applyUiPreferences(defaultUiPreferences(preset));
        QCOMPARE(countHome(), 1);
        QVERIFY(!places->item(0)->isHidden());
    }
    QVERIFY(model->remove(0));
    QVERIFY(model->add(dir.path()));
    QCOMPARE(countHome(), 1);
}

void MainWindowTest::homeEntryOpensWithEnter()
{
    TempConfig config;
    QTemporaryDir dir;
    MainWindow w(dir.path());
    w.show();
    auto *tab = w.findChild<FileTab *>();
    auto *places = tab->findChild<QListWidget *>(QStringLiteral("places"));
    QVERIFY(places);
    QCOMPARE(places->item(0)->data(Qt::UserRole).toString(), FileTab::HomeRoute);
    places->setCurrentItem(places->item(0));
    QCOMPARE(tab->currentPath(), QDir::cleanPath(dir.path()));

    QTest::keyClick(places, Qt::Key_Return);
    QApplication::processEvents();
    QVERIFY2(tab->isHome(), "Enter na entrada Início da lateral não navegou");
    QCOMPARE(tab->currentPath(), FileTab::HomeRoute);
}

void MainWindowTest::homeRouteUpdatesToolbarAndBreadcrumb()
{
    QTemporaryDir dir;
    TempConfig config;
    MainWindow w(dir.path());
    auto *places = w.findChild<QListWidget *>(QStringLiteral("places"));
    QVERIFY(places);
    places->setCurrentRow(0);
    emit places->itemClicked(places->item(0));
    QVERIFY(qobject_cast<FileTab *>(w.findChild<QTabWidget *>()->currentWidget())->isHome());
    QVERIFY(w.windowTitle().startsWith(QStringLiteral("Início — Prisma")));
    QCOMPARE(w.findChild<QLineEdit *>(QStringLiteral("pathEdit"))->text(), FileTab::HomeRoute);
    const auto crumbs = breadcrumbButtons(&w);
    QCOMPARE(crumbs.size(), 1);
    QCOMPARE(crumbs.first()->text(), QStringLiteral("Início"));
    QCOMPARE(crumbs.first()->property("path").toString(), FileTab::HomeRoute);
    findAction(&w, QStringLiteral("Voltar"))->trigger();
    QVERIFY(!qobject_cast<FileTab *>(w.findChild<QTabWidget *>()->currentWidget())->isHome());
    findAction(&w, QStringLiteral("Avançar"))->trigger();
    QVERIFY(qobject_cast<FileTab *>(w.findChild<QTabWidget *>()->currentWidget())->isHome());
}

void MainWindowTest::directHomeRouteUsesRealDirectoryAndTitle()
{
    TempConfig config;
    MainWindow w(FileTab::HomeRoute);
    w.show();
    auto *tabs = w.findChild<QTabWidget *>();
    QVERIFY(tabs);
    QCOMPARE(tabs->tabText(0), QStringLiteral("Início"));
    auto *tab = qobject_cast<FileTab *>(tabs->widget(0));
    QVERIFY(tab);
    QVERIFY(tab->isHome());
    QCOMPARE(tab->currentDirectory(), QDir::homePath());

    QSignalSpy windows(&w, &MainWindow::newWindowRequested);
    findAction(&w, QStringLiteral("Nova janela"))->trigger();
    QCOMPARE(windows.count(), 1);
    QCOMPARE(windows.at(0).at(0).toStringList().first(), QDir::homePath());

    // Título de uma pasta real: "<pasta> — Prisma"
    QTemporaryDir realDir;
    const QString folder = QDir(realDir.path()).filePath(QStringLiteral("pasta-titulo"));
    QVERIFY(QDir().mkpath(folder));
    QVERIFY(tab->goTo(folder));
    QCOMPARE(w.windowTitle(), QStringLiteral("%1 — Prisma").arg(QDir::cleanPath(folder)));
}

void MainWindowTest::newTabAndWindowFromHomeUseRealDirectory()
{
    QTemporaryDir dir;
    TempConfig config;
    MainWindow w(dir.path());
    auto *places = w.findChild<QListWidget *>(QStringLiteral("places"));
    places->setCurrentRow(0);
    emit places->itemClicked(places->item(0));
    QVERIFY(qobject_cast<FileTab *>(w.findChild<QTabWidget *>()->currentWidget())->isHome());
    QSignalSpy windows(&w, &MainWindow::newWindowRequested);
    findAction(&w, QStringLiteral("Nova aba"))->trigger();
    QCOMPARE(qobject_cast<FileTab *>(w.findChild<QTabWidget *>()->currentWidget())->currentPath(), QDir::cleanPath(dir.path()));
    findAction(&w, QStringLiteral("Nova janela"))->trigger();
    QCOMPARE(windows.count(), 1);
    QCOMPARE(windows.at(0).at(0).toStringList().first(), QDir::cleanPath(dir.path()));
}

void MainWindowTest::favoritesSyncAcrossSidebarAndTabs()
{
    QTemporaryDir dir;
    TempConfig config;
    MainWindow w(dir.path());
    auto *model = w.favorites();
    QSignalSpy changed(model, &FavoritesModel::changed);
    QVERIFY(model->add(dir.path(), QStringLiteral("Alvo")));
    auto tabs = w.findChild<QTabWidget *>();
    findAction(&w, QStringLiteral("Nova aba"))->trigger();
    QCOMPARE(tabs->count(), 2);
    for (int i = 0; i < tabs->count(); ++i) {
        auto *tab = qobject_cast<FileTab *>(tabs->widget(i));
        auto *places = tab->findChild<QListWidget *>(QStringLiteral("places"));
        int favorites = 0;
        for (int j = 0; j < places->count(); ++j)
            if (places->item(j)->data(FileTab::FavoriteIndexRole).isValid())
                ++favorites;
        QCOMPARE(favorites, 1);
    }
    QVERIFY(changed.count() > 0);
}

void MainWindowTest::upActionIsDisabledOnHome()
{
    QTemporaryDir dir;
    TempConfig config;
    MainWindow w(dir.path());
    QAction *up = findAction(&w, QStringLiteral("Subir"));
    QVERIFY(up);
    QVERIFY(up->isEnabled());
    auto *places = w.findChild<QListWidget *>(QStringLiteral("places"));
    places->setCurrentRow(0);
    emit places->itemClicked(places->item(0));
    auto *tab = qobject_cast<FileTab *>(w.findChild<QTabWidget *>()->currentWidget());
    QVERIFY(tab->isHome());
    QVERIFY(!up->isEnabled());
    up->trigger();        // trigger() ignora enabled
    tab->up();            // exercita o guard da aba diretamente
    QVERIFY(tab->isHome());
}

void MainWindowTest::homeWidgetsInheritActivePalette()
{
    QTemporaryDir dir;
    QTemporaryFile theme;
    QVERIFY(theme.open());
    theme.write(R"({"primary":"#cc925c","surface":"#14110e","on_surface":"#f5f5f5","outline":"#4f4a46"})");
    theme.flush();
    const QPalette originalPalette = qApp->palette();
    const QString originalStyle = qApp->styleSheet();
    const auto restore = qScopeGuard([&originalPalette, &originalStyle] {
        qApp->setPalette(originalPalette);
        qApp->setStyleSheet(originalStyle);
    });

    ThemeManager manager;
    manager.setThemeFile(theme.fileName());

    MainWindow w(dir.path());
    auto *page = w.findChild<QWidget *>(QStringLiteral("homePage"));
    QVERIFY(page);
    QCOMPARE(page->palette(), QApplication::palette());
    QVERIFY(qApp->styleSheet().contains(
        QApplication::palette().color(QPalette::Highlight).name()));
}



void MainWindowTest::recentesOpeningRegistersOnlyOnSuccess()
{
    QTemporaryDir dir;
    TempConfig config;
    const QString file = dir.filePath(QStringLiteral("arquivo.txt"));
    {
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("x");
    }

    MainWindow w(dir.path());
    auto *tab = w.findChild<FileTab *>();
    QVERIFY(tab);
    auto *model = w.recentesModel();
    QVERIFY(model);
    QCOMPARE(model->count(), 0);

    setOpenUrlHookForTests([](const QUrl &) { return false; });
    const auto resetHook = qScopeGuard([] { setOpenUrlHookForTests({}); });
    tab->openPath(file);
    QTest::qWait(150);
    QCOMPARE(model->count(), 0);

    setOpenUrlHookForTests([](const QUrl &) { return true; });
    tab->openPath(file);
    QTRY_COMPARE_WITH_TIMEOUT(model->count(), 1, 5000);
    QCOMPARE(model->items().first().path, QDir::cleanPath(file));
}

void MainWindowTest::recentesOpeningRegistersViaLaunchAndGio()
{
    QTemporaryDir dir;
    TempConfig config;
    const QString launchFile = dir.filePath(QStringLiteral("launch.txt"));
    const QString gioFile = dir.filePath(QStringLiteral("gio.txt"));
    for (const QString &path : {launchFile, gioFile}) {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("x");
    }

    MainWindow w(dir.path());
    auto *tab = w.findChild<FileTab *>();
    QVERIFY(tab);
    auto *model = w.recentesModel();
    QVERIFY(model);
    const auto resetHooks = qScopeGuard([] {
        setLaunchHookForTests({});
        setGioLaunchHookForTests({});
    });

    setLaunchHookForTests([](const QString &, const QStringList &, const QString &) {
        return false;
    });
    tab->openWithDesktop(QStringLiteral("app.desktop"), launchFile);
    QTest::qWait(150);
    QCOMPARE(model->count(), 0);

    setLaunchHookForTests([](const QString &, const QStringList &, const QString &) {
        return true;
    });
    tab->openWithDesktop(QStringLiteral("app.desktop"), launchFile);
    QTRY_COMPARE_WITH_TIMEOUT(model->count(), 1, 5000);

    setLaunchHookForTests({});
    setGioLaunchHookForTests([](const QStringList &) { return 1; });
    tab->openWithDesktop(QStringLiteral("app.desktop"), gioFile);
    QTest::qWait(150);
    QCOMPARE(model->count(), 1);

    setGioLaunchHookForTests([](const QStringList &) { return 0; });
    tab->openWithDesktop(QStringLiteral("app.desktop"), gioFile);
    QTRY_COMPARE_WITH_TIMEOUT(model->count(), 2, 5000);
}

void MainWindowTest::recentesSidebarEntryIsUniqueAcrossPresetsAndEdits()
{
    QTemporaryDir dir;
    TempConfig config;
    MainWindow w(dir.path());
    auto *tab = w.findChild<FileTab *>();
    QVERIFY(tab);
    auto *places = tab->findChild<QListWidget *>(QStringLiteral("places"));
    QVERIFY(places);
    auto *model = w.recentesModel();
    QVERIFY(model);

    const auto countRecentes = [places] {
        int n = 0;
        for (int i = 0; i < places->count(); ++i)
            if (places->item(i)->data(Qt::UserRole).toString() == FileTab::RecentesRoute)
                ++n;
        return n;
    };

    QCOMPARE(countRecentes(), 1);
    for (UiPreset preset : {UiPreset::Compact, UiPreset::Balanced, UiPreset::Advanced}) {
        tab->applyUiPreferences(defaultUiPreferences(preset));
        QCOMPARE(countRecentes(), 1);
        const int row = recentesRow(places);
        QVERIFY(row >= 0);
        QVERIFY(!places->item(row)->isHidden());
    }

    QVERIFY(w.favorites()->add(dir.path()));
    QCOMPARE(countRecentes(), 1);
    QVERIFY(w.favorites()->remove(0));
    model->add(dir.filePath(QStringLiteral("registro.txt")));
    QCOMPARE(countRecentes(), 1);
}

void MainWindowTest::recentesPageNavigationInAllPresets()
{
    QTemporaryDir dir;
    TempConfig config;
    const QString file = dir.filePath(QStringLiteral("navegar.txt"));
    {
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("x");
    }

    MainWindow w(dir.path());
    w.show();
    auto *tab = w.findChild<FileTab *>();
    QVERIFY(tab);
    auto *model = w.recentesModel();
    QVERIFY(model->add(file));
    auto *places = tab->findChild<QListWidget *>(QStringLiteral("places"));
    QVERIFY(places);
    auto *stack = tab->findChild<QStackedWidget *>();
    QVERIFY(stack);

    for (UiPreset preset : {UiPreset::Compact, UiPreset::Balanced, UiPreset::Advanced}) {
        QVERIFY(tab->goTo(dir.path()));
        tab->applyUiPreferences(defaultUiPreferences(preset));
        const int row = recentesRow(places);
        QVERIFY(row >= 0);
        places->setCurrentRow(row);
        emit places->itemClicked(places->item(row));
        QApplication::processEvents();

        QVERIFY(tab->isRecentes());
        QCOMPARE(stack->currentWidget()->objectName(), QStringLiteral("recentesPage"));
        QVERIFY(w.windowTitle().startsWith(QStringLiteral("Recentes — Prisma")));
        QCOMPARE(w.findChild<QLineEdit *>(QStringLiteral("pathEdit"))->text(),
                 FileTab::RecentesRoute);
        const auto crumbs = breadcrumbButtons(&w);
        QCOMPARE(crumbs.size(), 1);
        QCOMPARE(crumbs.first()->text(), QStringLiteral("Recentes"));
        QVERIFY(!findAction(&w, QStringLiteral("Subir"))->isEnabled());
        QVERIFY(w.findChild<QWidget *>(QStringLiteral("previewPanel"))->isHidden());

        findAction(&w, QStringLiteral("Voltar"))->trigger();
        QVERIFY(!tab->isRecentes());
        findAction(&w, QStringLiteral("Avançar"))->trigger();
        QVERIFY(tab->isRecentes());
    }
}

void MainWindowTest::recentesClearRequiresConfirmation()
{
    QTemporaryDir dir;
    TempConfig config;
    const QString first = dir.filePath(QStringLiteral("primeiro.txt"));
    const QString second = dir.filePath(QStringLiteral("segundo.txt"));
    for (const QString &path : {first, second}) {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("x");
    }

    MainWindow w(dir.path());
    w.show();
    auto *tab = w.findChild<FileTab *>();
    QVERIFY(tab);
    auto *model = w.recentesModel();
    QVERIFY(model->add(first));
    QVERIFY(model->add(second));
    QCOMPARE(model->count(), 2);

    QVERIFY(tab->goTo(FileTab::RecentesRoute));
    auto *list = tab->findChild<QListWidget *>(QStringLiteral("recentesList"));
    auto *clear = tab->findChild<QPushButton *>(QStringLiteral("clearRecentesButton"));
    QVERIFY(list);
    QVERIFY(clear);
    QCOMPARE(list->count(), 2);

    bool answered = false;
    QTimer::singleShot(0, [&answered] {
        for (QWidget *widget : qApp->topLevelWidgets()) {
            if (auto *box = qobject_cast<QMessageBox *>(widget)) {
                if (QAbstractButton *yes = box->button(QMessageBox::Yes)) {
                    answered = true;
                    yes->click();
                    return;
                }
            }
        }
    });
    clear->click();
    QVERIFY2(answered, "confirmação não apareceu");
    QTRY_COMPARE_WITH_TIMEOUT(model->count(), 0, 5000);
    QTRY_COMPARE_WITH_TIMEOUT(list->count(), 0, 5000);
}

void MainWindowTest::recentesClearCancelKeepsHistory()
{
    QTemporaryDir dir;
    TempConfig config;
    const QString first = dir.filePath(QStringLiteral("primeiro.txt"));
    const QString second = dir.filePath(QStringLiteral("segundo.txt"));
    for (const QString &path : {first, second}) {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("x");
    }

    MainWindow w(dir.path());
    w.show();
    auto *tab = w.findChild<FileTab *>();
    QVERIFY(tab);
    auto *model = w.recentesModel();
    QVERIFY(model->add(first));
    QVERIFY(model->add(second));
    QVERIFY(tab->goTo(FileTab::RecentesRoute));
    auto *list = tab->findChild<QListWidget *>(QStringLiteral("recentesList"));
    auto *clear = tab->findChild<QPushButton *>(QStringLiteral("clearRecentesButton"));
    QVERIFY(list);
    QVERIFY(clear);
    QCOMPARE(list->count(), 2);

    bool answered = false;
    QTimer::singleShot(0, [&answered] {
        for (QWidget *widget : qApp->topLevelWidgets()) {
            if (auto *box = qobject_cast<QMessageBox *>(widget)) {
                if (QAbstractButton *no = box->button(QMessageBox::No)) {
                    answered = true;
                    no->click();
                    return;
                }
            }
        }
    });
    clear->click();
    QVERIFY2(answered, "confirmação não apareceu");
    QTest::qWait(150);
    QCOMPARE(model->count(), 2);
    QCOMPARE(list->count(), 2);
}

void MainWindowTest::recentesRowShowsNameAndFolderAndCopiesPath()
{
    QTemporaryDir dir;
    TempConfig config;
    const QString pastaA = dir.filePath(QStringLiteral("pasta-a"));
    const QString pastaB = dir.filePath(QStringLiteral("pasta-b"));
    QVERIFY(QDir().mkpath(pastaA));
    QVERIFY(QDir().mkpath(pastaB));
    const QString fileA = QDir(pastaA).filePath(QStringLiteral("relatorio.pdf"));
    const QString fileB = QDir(pastaB).filePath(QStringLiteral("relatorio.pdf"));
    for (const QString &path : {fileA, fileB}) {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("x");
    }

    MainWindow w(dir.path());
    w.show();
    auto *tab = w.findChild<FileTab *>();
    QVERIFY(tab);
    auto *model = w.recentesModel();
    QVERIFY(model->add(fileA));
    QVERIFY(model->add(fileB));
    QVERIFY(tab->goTo(FileTab::RecentesRoute));

    auto *list = tab->findChild<QListWidget *>(QStringLiteral("recentesList"));
    QVERIFY(list);
    QCOMPARE(list->count(), 2);
    QStringList texts;
    for (int i = 0; i < list->count(); ++i)
        texts << list->item(i)->text();
    for (const QString &text : texts)
        QVERIFY2(text.contains(QStringLiteral("relatorio.pdf")), qPrintable(text));
    QVERIFY2(texts.at(0) != texts.at(1), "linhas de mesmo nome precisam ser distinguíveis");

    list->setCurrentRow(0);
    const QString expected = list->item(0)->data(Qt::UserRole).toString();
    tab->copyRecentPath();
    QCOMPARE(QGuiApplication::clipboard()->text(), expected);
}

void MainWindowTest::recentesUnavailableEntryIsMarked()
{
    QTemporaryDir dir;
    TempConfig config;
    const QString file = dir.filePath(QStringLiteral("some.txt"));
    {
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("x");
    }

    MainWindow w(dir.path());
    w.show();
    auto *tab = w.findChild<FileTab *>();
    QVERIFY(tab);
    auto *model = w.recentesModel();
    QVERIFY(model->add(file));
    QVERIFY(tab->goTo(FileTab::RecentesRoute));

    auto *list = tab->findChild<QListWidget *>(QStringLiteral("recentesList"));
    QVERIFY(list);
    QCOMPARE(list->count(), 1);
    QVERIFY(!list->item(0)->font().strikeOut());

    QVERIFY(QFile::remove(file));
    QVERIFY(tab->goTo(dir.path()));
    QVERIFY(tab->goTo(FileTab::RecentesRoute));
    QCOMPARE(list->count(), 1);
    QVERIFY(list->item(0)->font().strikeOut());
    QCOMPARE(list->item(0)->toolTip(), QDir::cleanPath(file));
}

void MainWindowTest::themeMenuOffersThreeModes()
{
    TempConfig config;
    MainWindow w(QDir::homePath());
    auto *menu = w.findChild<QMenu *>(QStringLiteral("themeMenu"));
    QVERIFY(menu);
    QVERIFY(menuAction(menu, QStringLiteral("Seguir o sistema")));
    QVERIFY(menuAction(menu, QStringLiteral("Seguir tema da shell")));
    QVERIFY(menuAction(menu, QStringLiteral("Angel")));
    QVERIFY(menuAction(menu, QStringLiteral("Importar JSON…")));
}

void MainWindowTest::themeModeSwitchPersistsAndApplies()
{
    TempConfig config;
    MainWindow w(QDir::homePath());
    w.show();
    auto *menu = w.findChild<QMenu *>(QStringLiteral("themeMenu"));
    const int windowBefore = qApp->palette().color(QPalette::Window).value();
    QAction *prisma = menuAction(menu, QStringLiteral("Nord"));
    QVERIFY(prisma);
    prisma->trigger();
    QApplication::processEvents();

    QSettings s(AppSettings::organization(), AppSettings::application());
    QCOMPARE(s.value(QStringLiteral("theme/mode")).toString(), QStringLiteral("prisma"));
    QCOMPARE(s.value(QStringLiteral("theme/prismaPalette")).toString(), QStringLiteral("nord"));
    QCOMPARE(qApp->palette().color(QPalette::Window), QColor(QStringLiteral("#2e3440")));
    QVERIFY(windowBefore != qApp->palette().color(QPalette::Window).value());

    QAction *system = menuAction(menu, QStringLiteral("Seguir o sistema"));
    QVERIFY(system);
    system->trigger();
    QApplication::processEvents();
    QCOMPARE(s.value(QStringLiteral("theme/mode")).toString(), QStringLiteral("system"));
    // Sistema mantém o estilo escopado à barra e aos menus do app.
    QVERIFY(qApp->styleSheet().contains(QStringLiteral("QToolBar#navigationToolbar")));
}

void MainWindowTest::newWindowDoesNotReactivatePreviousSourceAfterModeSwitch()
{
    TempConfig config;
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("paleta.json"));
    { QFile f(file); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("{}"); }
    MainWindow w(QDir::homePath());
    auto *menu = w.findChild<QMenu *>(QStringLiteral("themeMenu"));
    QString chosen = file;
    MainWindow::setShellFileDialogHookForTests([&chosen] { return chosen; });
    const auto reset = qScopeGuard([] { MainWindow::setShellFileDialogHookForTests({}); });
    menuAction(menu, QStringLiteral("Seguir tema da shell"))->trigger();
    QApplication::processEvents();
    QSignalSpy windows(&w, &MainWindow::newWindowRequested);
    menuAction(menu, QStringLiteral("Nord"))->trigger();
    QApplication::processEvents();
    findAction(&w, QStringLiteral("Nova janela"))->trigger();
    QCOMPARE(windows.count(), 1);
    const QStringList args = windows.at(0).at(0).toStringList();
    QVERIFY2(!args.contains(QStringLiteral("--theme-file")),
             qPrintable(args.join(QStringLiteral(" "))));
}

void MainWindowTest::prismaCatalogActionsApplyPalette()
{
    TempConfig config;
    MainWindow w(QDir::homePath());
    w.show();
    auto *menu = w.findChild<QMenu *>(QStringLiteral("themeMenu"));
    const QPalette before = qApp->palette();
    menuAction(menu, QStringLiteral("Angel"))->trigger();
    QApplication::processEvents();
    QVERIFY(qApp->palette() != before);
}

void MainWindowTest::prismaImportPersistsAndApplies()
{
    TempConfig config;
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString import = dir.filePath(QStringLiteral("importada.json"));
    { QFile f(import); QVERIFY(f.open(QIODevice::WriteOnly));
      f.write(QStringLiteral("{\"surface\":\"#101014\",\"primary\":\"#66AA88\"}").toUtf8()); }

    MainWindow w(QDir::homePath());
    w.show();
    auto *menu = w.findChild<QMenu *>(QStringLiteral("themeMenu"));
    MainWindow::setPrismaImportHookForTests([&import] { return import; });
    const auto reset = qScopeGuard([] { MainWindow::setPrismaImportHookForTests({}); });
    menuAction(menu, QStringLiteral("Importar JSON…"))->trigger();
    QApplication::processEvents();

    QSettings s(AppSettings::organization(), AppSettings::application());
    QCOMPARE(s.value(QStringLiteral("theme/mode")).toString(), QStringLiteral("prisma"));
    QCOMPARE(s.value(QStringLiteral("theme/prismaImportFile")).toString(), import);
    QCOMPARE(qApp->palette().color(QPalette::Window), QColor(QStringLiteral("#101014")));
}

// Gravador de argv + variáveis de tema relevante para o filho, usado para
// observar o spawn real de "Nova janela" sem abrir uma janela de verdade.
static QString writeRecorderScript(const QString &dir)
{
    const QString script = dir + QStringLiteral("/record.sh");
    QFile f(script);
    if (!f.open(QIODevice::WriteOnly))
        return {};
    const QString body = QStringLiteral(
        "#!/bin/sh\n"
        "printf '%s\\n' \"$@\" > %1/argv.txt\n"
        "env > %1/env.txt\n").arg(dir);
    if (f.write(body.toUtf8()) != body.toUtf8().size())
        return {};
    f.close();
    return QFileInfo(script).absoluteFilePath();
}

static QString waitForFile(const QString &path)
{
    for (int i = 0; i < 100 && !QFileInfo::exists(path); ++i)
        QTest::qWait(50);
    return QFileInfo::exists(path) ? path : QString();
}

static QString readText(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(f.readAll());
}

void MainWindowTest::newWindowSpawnsProgramWithDirectoryAndTheme()
{
    // Sem seam, o programa do filho é o executável em execução: no app de
    // verdade, o prisma instalado. A seam só serve para observar o spawn.
    QCOMPARE(MainWindow::newWindowProgram(), QCoreApplication::applicationFilePath());

    TempConfig config;
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString home = QDir(root.path()).filePath(QStringLiteral("home"));
    QVERIFY(QDir().mkpath(home));
    const QString theme = QDir(root.path()).filePath(QStringLiteral("theme.json"));
    { QFile f(theme); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("{}"); }

    const QString recorder = writeRecorderScript(root.path());
    QVERIFY(!recorder.isEmpty());
    QVERIFY(QFile::setPermissions(recorder,
                                  QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner
                                      | QFile::ReadGroup | QFile::ExeGroup
                                      | QFile::ReadOther | QFile::ExeOther));
    MainWindow::setNewWindowProgramForTests(recorder);
    const auto reset = qScopeGuard([] { MainWindow::setNewWindowProgramForTests(QString()); });

    qputenv("PRISMA_THEME_MODE", "dark"); // herdada: sem remoção no filho

    // Caso 1: tema Shell salvo — a fonte vai em --theme-file e o filho não
    // recebe nenhuma variável de arquivo.
    {
        QSettings s(AppSettings::organization(), AppSettings::application());
        s.setValue(QStringLiteral("theme/mode"), QStringLiteral("shell"));
        s.setValue(QStringLiteral("theme/file"), theme);
    }
    {
        MainWindow w(home);
        // Mesma ligação que main.cpp faz.
        QObject::connect(&w, &MainWindow::newWindowRequested, &w,
                         [&w](const QStringList &a) { w.openNewWindow(a); });
        w.setThemeFile(theme);
        auto *action = w.findChild<QAction *>(QStringLiteral("newWindowAction"));
        QVERIFY(action);
        action->trigger();

        const QString argvFile = waitForFile(root.path() + QStringLiteral("/argv.txt"));
        QVERIFY2(!argvFile.isEmpty(), "filho de Nova janela não gravou argv");
        const QStringList argv
            = readText(argvFile).split('\n', Qt::SkipEmptyParts);
        QCOMPARE(argv.value(0), home);
        QCOMPARE(argv.value(1), QStringLiteral("--theme-file"));
        QCOMPARE(argv.value(2), theme);

        const QString envFile = waitForFile(root.path() + QStringLiteral("/env.txt"));
        QVERIFY2(!envFile.isEmpty(), "filho de Nova janela não gravou env");
        const QString envBody = readText(envFile);
        QVERIFY2(!envBody.contains(QStringLiteral("\nFM_THEME_FILE="))
                     && !envBody.startsWith(QStringLiteral("FM_THEME_FILE=")),
                 qPrintable("FM_THEME_FILE vazou para o filho:\n" + envBody));
        QVERIFY2(!envBody.contains(QStringLiteral("\nPRISMA_THEME_FILE="))
                     && !envBody.startsWith(QStringLiteral("PRISMA_THEME_FILE=")),
                 qPrintable("PRISMA_THEME_FILE vazou para o filho:\n" + envBody));
        QVERIFY2(envBody.contains(QStringLiteral("PRISMA_THEME_MODE=dark")),
                 qPrintable("PRISMA_THEME_MODE deveria ser herdada:\n" + envBody));
    }

    // Caso 2: variável legada FM_THEME_FILE força Shell nesta sessão — mesmo
    // caminho: arquivo nos argumentos, variável fora do ambiente do filho.
    QFile::remove(root.path() + QStringLiteral("/argv.txt"));
    QFile::remove(root.path() + QStringLiteral("/env.txt"));
    const QByteArray oldEnv = qgetenv("FM_THEME_FILE");
    qputenv("FM_THEME_FILE", theme.toUtf8());
    const auto restoreEnv = qScopeGuard([&oldEnv] {
        if (oldEnv.isNull())
            qunsetenv("FM_THEME_FILE");
        else
            qputenv("FM_THEME_FILE", oldEnv);
    });
    {
        MainWindow w(home);
        QObject::connect(&w, &MainWindow::newWindowRequested, &w,
                         [&w](const QStringList &a) { w.openNewWindow(a); });
        w.setThemeFile(theme); // espelha o que main.cpp faz com a variável
        auto *action = w.findChild<QAction *>(QStringLiteral("newWindowAction"));
        QVERIFY(action);
        action->trigger();

        // O gravador reescreve o mesmo argv.txt; esperar o novo conteúdo.
        for (int i = 0; i < 100; ++i) {
            QTest::qWait(50);
            const QStringList argv
                = readText(root.path() + QStringLiteral("/argv.txt")).split('\n', Qt::SkipEmptyParts);
            if (argv.value(1) == QStringLiteral("--theme-file"))
                break;
        }
        const QStringList argv
                = readText(root.path() + QStringLiteral("/argv.txt")).split('\n', Qt::SkipEmptyParts);
        QCOMPARE(argv.value(1), QStringLiteral("--theme-file"));
        QCOMPARE(argv.value(2), theme);
        const QString envBody = readText(root.path() + QStringLiteral("/env.txt"));
        QVERIFY2(!envBody.contains(QStringLiteral("\nFM_THEME_FILE="))
                     && !envBody.startsWith(QStringLiteral("FM_THEME_FILE=")),
                 qPrintable("FM_THEME_FILE vazou para o filho:\n" + envBody));
    }
    qunsetenv("PRISMA_THEME_MODE");
}

void MainWindowTest::newWindowEnvironmentDropsInheritedShellFile()
{
    // Processo original iniciado com FM_THEME_FILE/PRISMA_THEME_FILE (modo
    // Shell forçado): a janela filha não pode reativar o JSON herdado. O
    // ambiente do processo atual fica intacto — só o filho recebe o preparado.
    TempConfig config;
    {
        QSettings s(AppSettings::organization(), AppSettings::application());
        s.setValue(QStringLiteral("theme/mode"), QStringLiteral("shell"));
    }
    const QByteArray oldEnv = qgetenv("FM_THEME_FILE");
    const QByteArray oldPrismaEnv = qgetenv("PRISMA_THEME_FILE");
    qputenv("PRISMA_THEME_FILE", "/tmp/paleta-prisma-herdada.json");
    qputenv("FM_THEME_FILE", "/tmp/paleta-herdada.json");
    const auto restoreEnv = qScopeGuard([&oldEnv, &oldPrismaEnv] {
        if (oldEnv.isNull())
            qunsetenv("FM_THEME_FILE");
        else
            qputenv("FM_THEME_FILE", oldEnv);
        if (oldPrismaEnv.isNull())
            qunsetenv("PRISMA_THEME_FILE");
        else
            qputenv("PRISMA_THEME_FILE", oldPrismaEnv);
    });

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("paleta.json"));
    { QFile f(file); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("{}"); }

    MainWindow w(QDir::homePath());
    auto *menu = w.findChild<QMenu *>(QStringLiteral("themeMenu"));
    QString chosen = file;
    MainWindow::setShellFileDialogHookForTests([&chosen] { return chosen; });
    const auto reset = qScopeGuard([] { MainWindow::setShellFileDialogHookForTests({}); });
    menuAction(menu, QStringLiteral("Seguir tema da shell"))->trigger();
    QApplication::processEvents();
    QCOMPARE(qgetenv("FM_THEME_FILE"), QByteArray("/tmp/paleta-herdada.json"));

    menuAction(menu, QStringLiteral("Seguir o sistema"))->trigger();
    QApplication::processEvents();
    QCOMPARE(qgetenv("FM_THEME_FILE"), QByteArray("/tmp/paleta-herdada.json"));

    // Caminho real do lançador de Nova janela: mesmo ambiente do helper. As duas
    // variantes precisam sair do ambiente do filho.
    for (const char *var : {"FM_THEME_FILE", "PRISMA_THEME_FILE"}) {
        QProcess child;
        child.setProcessEnvironment(MainWindow::newWindowEnvironment());
        const QString probe = QStringLiteral("printf '%s' \"${%1:-}\"")
                                  .arg(QString::fromUtf8(var));
        child.start(QStringLiteral("sh"), {QStringLiteral("-c"), probe});
        QVERIFY(child.waitForFinished(5000));
        QCOMPARE(QString::fromUtf8(child.readAllStandardOutput()), QString());
    }
    // O ambiente do processo atual segue intacto.
    QCOMPARE(qgetenv("FM_THEME_FILE"), QByteArray("/tmp/paleta-herdada.json"));
    QCOMPARE(qgetenv("PRISMA_THEME_FILE"), QByteArray("/tmp/paleta-prisma-herdada.json"));
}

void MainWindowTest::themeEnvPrefersPrismaOverLegacy()
{
    // PRISMA_* prevalece sobre o alias legado FM_*; vazio conta como ausente.
    const QByteArray oldFile = qgetenv("FM_THEME_FILE");
    const QByteArray oldPrismaFile = qgetenv("PRISMA_THEME_FILE");
    const QByteArray oldMode = qgetenv("FM_THEME_MODE");
    const QByteArray oldPrismaMode = qgetenv("PRISMA_THEME_MODE");
    const auto restore = qScopeGuard([&] {
        if (oldFile.isNull())
            qunsetenv("FM_THEME_FILE");
        else
            qputenv("FM_THEME_FILE", oldFile);
        if (oldPrismaFile.isNull())
            qunsetenv("PRISMA_THEME_FILE");
        else
            qputenv("PRISMA_THEME_FILE", oldPrismaFile);
        if (oldMode.isNull())
            qunsetenv("FM_THEME_MODE");
        else
            qputenv("FM_THEME_MODE", oldMode);
        if (oldPrismaMode.isNull())
            qunsetenv("PRISMA_THEME_MODE");
        else
            qputenv("PRISMA_THEME_MODE", oldPrismaMode);
    });

    qputenv("FM_THEME_FILE", "/legado.json");
    qputenv("PRISMA_THEME_FILE", "/prisma.json");
    QCOMPARE(AppSettings::themeFileFromEnvironment(), QStringLiteral("/prisma.json"));

    qputenv("PRISMA_THEME_FILE", "");
    QCOMPARE(AppSettings::themeFileFromEnvironment(), QStringLiteral("/legado.json"));

    qunsetenv("FM_THEME_FILE");
    QCOMPARE(AppSettings::themeFileFromEnvironment(), QString());

    qputenv("FM_THEME_MODE", "light");
    qputenv("PRISMA_THEME_MODE", "dark");
    QCOMPARE(AppSettings::themeModeFromEnvironment(QStringLiteral("dark")), QStringLiteral("dark"));

    qputenv("PRISMA_THEME_MODE", "");
    QCOMPARE(AppSettings::themeModeFromEnvironment(QStringLiteral("dark")), QStringLiteral("light"));

    qunsetenv("FM_THEME_MODE");
    QCOMPARE(AppSettings::themeModeFromEnvironment(QStringLiteral("dark")), QStringLiteral("dark"));
}

void MainWindowTest::themeShellActionAvailableWithoutSavedFile()
{
    TempConfig config;
    MainWindow w(QDir::homePath());
    auto *menu = w.findChild<QMenu *>(QStringLiteral("themeMenu"));
    QVERIFY(menu);
    QAction *shell = menuAction(menu, QStringLiteral("Seguir tema da shell"));
    QVERIFY(shell);
    QVERIFY2(shell->isEnabled(),
             "Seguir tema da shell abre o seletor e não pode ficar desabilitado sem arquivo salvo");

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("paleta.json"));
    { QFile f(file); QVERIFY(f.open(QIODevice::WriteOnly));
      f.write("{\"surface\":\"#112233\",\"primary\":\"#445566\"}"); }
    QString chosen = file;
    MainWindow::setShellFileDialogHookForTests([&chosen] { return chosen; });
    const auto reset = qScopeGuard([] { MainWindow::setShellFileDialogHookForTests({}); });
    shell->trigger();
    QApplication::processEvents();
    QCOMPARE(qApp->palette().color(QPalette::Window), QColor(QStringLiteral("#112233")));
}

void MainWindowTest::cliThemeFileDoesNotOverwriteSavedMode()
{
    // --theme-file força Shell nesta execução, mas o modo salvo (System) não
    // pode ser sobrescrito pela aplicação inicial.
    TempConfig config;
    {
        QSettings s(AppSettings::organization(), AppSettings::application());
        s.setValue(QStringLiteral("theme/mode"), QStringLiteral("system"));
    }
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("paleta.json"));
    { QFile f(file); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("{}"); }

    ThemeManager manager;
    MainWindow w(QDir::homePath());
    w.setThemeFile(file);
    w.setThemeManager(&manager);
    QCOMPARE(manager.mode(), ThemeManager::Mode::Shell);
    QCOMPARE(QSettings(AppSettings::organization(), AppSettings::application())
                 .value(QStringLiteral("theme/mode")).toString(),
             QStringLiteral("system"));

    QSignalSpy spy(&w, &MainWindow::newWindowRequested);
    findAction(&w, QStringLiteral("Nova janela"))->trigger();
    QCOMPARE(spy.count(), 1);
    QVERIFY(spy.at(0).at(0).toStringList().contains(QStringLiteral("--theme-file")));

    // Mexer em preferências de interface na sessão forçada também não pode
    // gravar Shell por cima do modo salvo.
    findAction(&w, QStringLiteral("Compacta"))->trigger();
    QApplication::processEvents();
    QCOMPARE(QSettings(AppSettings::organization(), AppSettings::application())
                 .value(QStringLiteral("theme/mode")).toString(),
             QStringLiteral("system"));
    QCOMPARE(manager.mode(), ThemeManager::Mode::Shell);
}

void MainWindowTest::interfacePresetKeepsThemeMode()
{
    // Trocar o preset de interface não pode zerar a escolha de tema.
    TempConfig config;
    MainWindow w(QDir::homePath());
    w.show();
    auto *menu = w.findChild<QMenu *>(QStringLiteral("themeMenu"));
    menuAction(menu, QStringLiteral("Nord"))->trigger();
    QApplication::processEvents();
    QCOMPARE(QSettings(AppSettings::organization(), AppSettings::application())
                 .value(QStringLiteral("theme/mode")).toString(),
             QStringLiteral("prisma"));

    findAction(&w, QStringLiteral("Compacta"))->trigger();
    QApplication::processEvents();
    QSettings s(AppSettings::organization(), AppSettings::application());
    QCOMPARE(s.value(QStringLiteral("theme/mode")).toString(), QStringLiteral("prisma"));
    QCOMPARE(s.value(QStringLiteral("theme/prismaPalette")).toString(), QStringLiteral("nord"));
    QCOMPARE(qApp->palette().color(QPalette::Window), QColor(QStringLiteral("#2e3440")));
}

void MainWindowTest::recentesSelectionAndScrollSurviveThemeModeSwitch()
{
    QTemporaryDir dir;
    TempConfig config;
    for (int i = 0; i < 50; ++i) {
        QFile f(dir.filePath(QStringLiteral("a%1.txt").arg(i)));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("x");
    }
    MainWindow w(dir.path());
    w.show();
    auto *tab = w.findChild<FileTab *>();
    QVERIFY(tab);
    auto *model = w.recentesModel();
    for (int i = 0; i < 50; ++i)
        model->add(dir.filePath(QStringLiteral("a%1.txt").arg(i)));
    QVERIFY(tab->goTo(FileTab::RecentesRoute));
    auto *list = tab->findChild<QListWidget *>(QStringLiteral("recentesList"));
    QVERIFY(list->count() > 10);

    list->setCurrentRow(1);
    const QString selectedBefore = list->currentItem()->data(Qt::UserRole).toString();
    list->verticalScrollBar()->setValue(list->verticalScrollBar()->maximum() / 2);
    const int scrollBefore = list->verticalScrollBar()->value();
    QVERIFY(scrollBefore > 0);

    auto *menu = w.findChild<QMenu *>(QStringLiteral("themeMenu"));
    menuAction(menu, QStringLiteral("Nord"))->trigger();
    QApplication::processEvents();
    QCOMPARE(list->currentItem()->data(Qt::UserRole).toString(), selectedBefore);
    QCOMPARE(list->verticalScrollBar()->value(), scrollBefore);

    menuAction(menu, QStringLiteral("Seguir o sistema"))->trigger();
    QApplication::processEvents();
    QCOMPARE(list->currentItem()->data(Qt::UserRole).toString(), selectedBefore);
    QCOMPARE(list->verticalScrollBar()->value(), scrollBefore);
}

void MainWindowTest::recentesExecutableChooserLaunchAndCancel()
{
    QTemporaryDir dir;
    TempConfig config;
    const QString file = dir.filePath(QStringLiteral("arquivo.txt"));
    {
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("x");
    }

    MainWindow w(dir.path());
    w.show();
    auto *tab = w.findChild<FileTab *>();
    QVERIFY(tab);
    auto *model = w.recentesModel();
    QVERIFY(model);
    QCOMPARE(model->count(), 0);

    // Sem aplicativos registrados: só "Escolher executável…" aparece.
    setMimeQueryForTests({});
    const auto resetMime = qScopeGuard([] { clearMimeQueryForTestsForTests(); });

    auto *view = tab->findChild<QTreeView *>();
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(view->model()->rowCount(view->rootIndex()) > 0, 3000);
    const QModelIndex row = findRowNamed(view, QFileInfo(file).fileName());
    QVERIFY(row.isValid());

    const auto resetHooks = qScopeGuard([] {
        setExecutableChooserForTests({});
        setLaunchHookForTests({});
        setContextMenuHookForTests({});
    });

    const auto openChooser = [&] {
        setContextMenuHookForTests([&](QMenu *menu, const QStringList &) {
            QAction *openWith = menuAction(menu, QStringLiteral("Abrir com…"));
            QVERIFY(openWith && openWith->menu());
            QAction *chooser = menuAction(openWith->menu(), QStringLiteral("Escolher executável…"));
            QVERIFY(chooser);
            chooser->trigger();
            QTimer::singleShot(0, [] { closePopups(); });
        });
        const QPoint vp = view->visualRect(row.siblingAtColumn(0)).center();
        QContextMenuEvent ev(QContextMenuEvent::Mouse, vp, view->viewport()->mapToGlobal(vp));
        QApplication::sendEvent(view->viewport(), &ev);
        QApplication::processEvents();
    };

    // Cancelamento do seletor de executável: não chama o lançador.
    bool launcherCalled = false;
    setLaunchHookForTests([&launcherCalled](const QString &, const QStringList &, const QString &) {
        launcherCalled = true;
        return false;
    });
    setExecutableChooserForTests([]() { return QString(); });
    openChooser();
    QTest::qWait(150);
    QVERIFY(!launcherCalled);
    QCOMPARE(model->count(), 0);

    // Lançamento com falha: não registra.
    setExecutableChooserForTests([]() { return QStringLiteral("/bin/false"); });
    setLaunchHookForTests([](const QString &, const QStringList &, const QString &) {
        return false;
    });
    openChooser();
    QTest::qWait(150);
    QCOMPARE(model->count(), 0);

    // startDetached() aceito: registra.
    setLaunchHookForTests([](const QString &, const QStringList &, const QString &) {
        return true;
    });
    openChooser();
    QTRY_COMPARE_WITH_TIMEOUT(model->count(), 1, 5000);
    QCOMPARE(model->items().first().path, QDir::cleanPath(file));
}

void MainWindowTest::recentesCopyShortcutCopiesPath()
{
    QTemporaryDir dir;
    TempConfig config;
    const QString file = dir.filePath(QStringLiteral("arquivo.txt"));
    {
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("x");
    }

    MainWindow w(dir.path());
    w.show();
    auto *tab = w.findChild<FileTab *>();
    QVERIFY(tab);
    auto *model = w.recentesModel();
    QVERIFY(model->add(file));
    QVERIFY(tab->goTo(FileTab::RecentesRoute));

    auto *list = tab->findChild<QListWidget *>(QStringLiteral("recentesList"));
    QVERIFY(list);
    QCOMPARE(list->count(), 1);
    list->setCurrentRow(0);
    QApplication::processEvents();

    const QString expected = QDir::cleanPath(file);
    QTest::keyClick(list, Qt::Key_C, Qt::ControlModifier);
    QApplication::processEvents();
    QCOMPARE(QGuiApplication::clipboard()->text(), expected);
}

void MainWindowTest::recentesTruncatedAtTwoEightyPixels()
{
    QTemporaryDir dir;
    TempConfig config;
    const QString pastaA = dir.filePath(QStringLiteral("pasta-a"));
    const QString pastaB = dir.filePath(QStringLiteral("pasta-b"));
    QVERIFY(QDir().mkpath(pastaA));
    QVERIFY(QDir().mkpath(pastaB));
    const QString fileA = QDir(pastaA).filePath(QStringLiteral("relatorio.pdf"));
    const QString fileB = QDir(pastaB).filePath(QStringLiteral("relatorio.pdf"));
    for (const QString &path : {fileA, fileB}) {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("x");
    }

    MainWindow w(dir.path());
    w.resize(280, 600);
    w.show();
    auto *tab = w.findChild<FileTab *>();
    QVERIFY(tab);
    QApplication::processEvents();

    auto *model = w.recentesModel();
    QVERIFY(model->add(fileA));
    QVERIFY(model->add(fileB));
    QVERIFY(tab->goTo(FileTab::RecentesRoute));

    auto *list = tab->findChild<QListWidget *>(QStringLiteral("recentesList"));
    QVERIFY(list);
    QCOMPARE(list->count(), 2);

    // Nomes duplicados são distinguíveis pela pasta na linha.
    QStringList texts;
    for (int i = 0; i < list->count(); ++i)
        texts << list->item(i)->text();
    QVERIFY2(texts.at(0) != texts.at(1), "linhas duplicadas precisam ser distinguíveis");
    for (const QString &text : texts)
        QVERIFY2(text.contains(QStringLiteral("relatorio.pdf")), qPrintable(text));

    // Verifica que o texto elidido (o que a interface realmente desenha)
    // exibe partes diferentes das pastas para os dois relatorio.pdf.
    // A lista usa ElideMiddle, que mantém início (nome) e fim (pasta) visíveis.
    const QFontMetrics fm(list->font());
    const int availableWidth = list->viewport()->width() - 40; // margem para ícone e scrollbar
    QStringList elidedTexts;
    for (int i = 0; i < list->count(); ++i) {
        const QString elided = fm.elidedText(list->item(i)->text(), Qt::ElideMiddle, availableWidth);
        QVERIFY2(!elided.isEmpty(), qPrintable(QStringLiteral("item %1 vazio após elidir").arg(i)));
        elidedTexts << elided;
    }
    // Os dois textos elididos devem ser diferentes (pastas diferentes visíveis)
    QVERIFY2(elidedTexts.at(0) != elidedTexts.at(1),
             qPrintable(QStringLiteral("elididos idênticos: %1 == %2")
                            .arg(elidedTexts.at(0), elidedTexts.at(1))));
    // Cada elidido deve conter parte do nome do arquivo e da pasta
    // (ElideMiddle corta o meio, então "relatorio" pode virar "relato" e
    // "pasta-a" pode virar "asta-a", mas as partes visíveis devem diferir)
    for (int i = 0; i < elidedTexts.size(); ++i) {
        const QString elided = elidedTexts.at(i);
        QVERIFY2(elided.contains(QStringLiteral("relat")) || elided.contains(QStringLiteral("relatorio")),
                 qPrintable(QStringLiteral("elidido sem início do nome: %1").arg(elided)));
        QVERIFY2(elided.contains(QStringLiteral("asta")) || elided.contains(QStringLiteral("pasta")),
                 qPrintable(QStringLiteral("elidido sem parte da pasta: %1").arg(elided)));
    }

    // Item indisponível: texto "indisponível", tachado e cor da paleta ativa.
    QVERIFY(QFile::remove(fileA));
    QVERIFY(tab->goTo(dir.path()));
    QVERIFY(tab->goTo(FileTab::RecentesRoute));
    QCOMPARE(list->count(), 2);
    QColor unavailableColor;
    for (int i = 0; i < list->count(); ++i) {
        if (list->item(i)->data(Qt::UserRole).toString() == QDir::cleanPath(fileA)) {
            QVERIFY(list->item(i)->text().contains(QStringLiteral("indisponível")));
            QVERIFY(list->item(i)->font().strikeOut());
            unavailableColor = list->item(i)->foreground().color();
            // A cor deve ser derivada da paleta ativa (texto desabilitado)
            QCOMPARE(unavailableColor,
                     list->palette().color(QPalette::Disabled, QPalette::Text));
        }
    }
    QVERIFY(unavailableColor.isValid());

    // Preenche a lista com muitas entradas para forçar rolagem real
    for (int i = 0; i < 50; ++i) {
        const QString extra = dir.filePath(QStringLiteral("extra-%1.txt").arg(i));
        QFile f(extra);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("x");
        f.close();
        model->add(extra);
    }
    QTRY_VERIFY_WITH_TIMEOUT(list->count() > 10, 5000);

    // Garante que há rolagem real disponível
    QApplication::processEvents();
    QVERIFY2(list->verticalScrollBar()->maximum() > 0,
             qPrintable(QStringLiteral("sem rolagem: max=%1, count=%2, viewport=%3")
                            .arg(list->verticalScrollBar()->maximum())
                            .arg(list->count())
                            .arg(list->viewport()->height())));

    // Seleciona primeiro: setCurrentRow() faz o QListWidget rolar até o item.
    list->setCurrentRow(1);
    const QString selectedBefore = list->currentItem()->data(Qt::UserRole).toString();

    // Depois rola até uma posição maior que zero (rolagem real)
    list->verticalScrollBar()->setValue(list->verticalScrollBar()->maximum() / 2);
    QApplication::processEvents(); // processa eventos pendentes de model->add
    const int scrollBefore = list->verticalScrollBar()->value();
    QVERIFY(scrollBefore > 0);

    // Troca a paleta com a página aberta: o eventFilter atualiza só a cor dos
    // indisponíveis, preservando seleção e posição de rolagem.
    QPalette newPalette = list->palette();
    const QColor newDisabledColor = QColor("#123456");
    newPalette.setColor(QPalette::Disabled, QPalette::Text, newDisabledColor);
    list->setPalette(newPalette);
    QTest::qWait(50); // aguarda o PaletteChange e o QTimer::singleShot do eventFilter

    // A cor do item indisponível deve acompanhar a nova paleta
    for (int i = 0; i < list->count(); ++i) {
        if (list->item(i)->data(Qt::UserRole).toString() == QDir::cleanPath(fileA)) {
            QCOMPARE(list->item(i)->foreground().color(), newDisabledColor);
        }
    }

    // A seleção e a posição de rolagem real devem ser preservadas
    QCOMPARE(list->currentItem()->data(Qt::UserRole).toString(), selectedBefore);
    QCOMPARE(list->verticalScrollBar()->value(), scrollBefore);

    // Rodapé "Limpar histórico…" permanece visível com a lista rolável
    auto *clear = tab->findChild<QPushButton *>(QStringLiteral("clearRecentesButton"));
    QVERIFY(clear);
    QVERIFY(clear->isVisible());
    QVERIFY(clear->isEnabled());
}

void MainWindowTest::trashRouteShowsTitleAndDisablesUp()
{
    MainWindow w(QDir::homePath());
    auto *tab = w.findChild<FileTab *>();
    QVERIFY(tab);
    tab->setTrashService(new TrashService);

    QVERIFY(tab->goTo(FileTab::TrashRoute));
    QCOMPARE(w.windowTitle(), QStringLiteral("Lixeira — Prisma"));

    // Subir está desabilitado em rotas virtuais
    QVERIFY(!w.findChild<QAction *>(QStringLiteral("upAction"))->isEnabled());
}

void MainWindowTest::trashSupportsBothViews()
{
    MainWindow w(QDir::homePath());
    w.show();
    auto *tab = w.findChild<FileTab *>();
    QVERIFY(tab);
    tab->setTrashService(new TrashService);
    QVERIFY(tab->goTo(FileTab::TrashRoute));
    QApplication::processEvents();

    auto *tree = tab->findChild<QTreeView *>(QStringLiteral("fileList"));
    auto *icons = tab->findChild<QListView *>(QStringLiteral("fileIcons"));
    auto *grid = w.findChild<QAction *>(QStringLiteral("gridViewAction"));
    auto *list = w.findChild<QAction *>(QStringLiteral("listViewAction"));
    QVERIFY(tree && icons && grid && list);

    grid->trigger();
    QApplication::processEvents();
    QVERIFY(icons->isVisible());
    QVERIFY(!tree->isVisible());

    list->trigger();
    QApplication::processEvents();
    QVERIFY(tree->isVisible());
    QVERIFY(!icons->isVisible());
}

void MainWindowTest::trashPlaceInSidebar()
{
    MainWindow w(QDir::homePath());
    auto *tab = w.findChild<FileTab *>();
    QVERIFY(tab);

    auto *places = tab->findChild<QListWidget *>(QStringLiteral("places"));
    QVERIFY(places);

    bool foundTrash = false;
    for (int i = 0; i < places->count(); ++i) {
        QListWidgetItem *it = places->item(i);
        if (it->data(Qt::UserRole).toString() == FileTab::TrashRoute) {
            foundTrash = true;
            QCOMPARE(it->text(), QStringLiteral("Lixeira"));
        }
    }
    QVERIFY(foundTrash);

    // A entrada da Lixeira é própria (grupo "trash"), não um lugar genérico:
    // abrir a rota precisa deixá-la selecionada na lateral.
    QVERIFY(tab->goTo(FileTab::TrashRoute));
    QCOMPARE(places->currentRow() >= 0, true);
    QCOMPARE(places->currentItem()->data(Qt::UserRole).toString(), FileTab::TrashRoute);
}

void MainWindowTest::trashLoadsWithoutManualServiceInjection()
{
    MainWindow w(QDir::homePath());
    w.show();
    QApplication::processEvents();

    auto *tab = w.findChild<FileTab *>();
    QVERIFY(tab);
    // Nenhuma injeção manual: o serviço vem do próprio MainWindow.
    QVERIFY(tab->trashModel() != nullptr);
    QVERIFY(tab->trashModel()->hasService());
}

QTEST_MAIN(MainWindowTest)
#include "mainwindow_test.moc"
