#pragma once
#include <QModelIndex>
#include <QMetaObject>
#include <QRect>
#include <QSize>
#include <QStringList>
#include <QGraphicsOpacityEffect>
#include <QPointer>
#include <QPropertyAnimation>
#include <QWidget>

#include <functional>
#include <memory>
#include <vector>

#include "FileOperations.h"
#include "UiPreferences.h"
#include "TrashService.h"

class FavoritesModel;
class RecentesModel;
class RecentesManager;
class QAbstractItemView;
class QAction;
class QEvent;
class QFileSystemModel;
class QLabel;
class QListView;
class QListWidget;
class QListWidgetItem;
class QMenu;
class QPoint;
class QMenu;
class QProcess;
class QResizeEvent;
class QPushButton;
class QShortcut;
class QStackedWidget;
class QTreeView;
class QToolButton;
class DensityDelegate;
class GridLegendDelegate;
class PropertiesDialog;
class ThumbnailProxy;
class TrashService;
class TrashModel;

// Produtor que sobrevê à tarefa de restauração: a conexão enfileirada é
// estabelecida antes de iniciar o worker, que entrega o resultado sem
// consultar a aba diretamente.
class TrashRestoreProducer : public QObject {
    Q_OBJECT
public:
    explicit TrashRestoreProducer(QObject *parent = nullptr)
        : QObject(parent) {}

signals:
    void restoreDone(TrashItem item, RestoreStatus status, QString detail);
};

using RestoreBackupHook = std::function<bool(const QString &, const QString &)>;
void setRestoreBackupHookForTests(RestoreBackupHook hook);
using WaitForProcessHook = std::function<bool(QProcess *, int)>;
void setWaitForProcessHookForTests(WaitForProcessHook hook);
using ProcessStopHook = std::function<void(QProcess *)>;
void setProcessStopHookForTests(ProcessStopHook hook);
using RenameNoReplaceHook = std::function<bool(const QString &, const QString &, int *)>;
void setRenameNoReplaceHookForTests(RenameNoReplaceHook hook);
using ChmodHook = std::function<int(const char *, unsigned int)>;
void setChmodHookForTests(ChmodHook hook);
void setPlacesForTests(const QStringList &paths);
void setTemplatesDirForTests(const QString &dir);
using ContextMenuHook = std::function<void(QMenu *, const QStringList &)>;
void setContextMenuHookForTests(ContextMenuHook hook);
void setMimeQueryForTests(const QStringList &ids);
void clearMimeQueryForTestsForTests();
using ExecutableChooserHook = std::function<QString()>;
void setExecutableChooserForTests(ExecutableChooserHook hook);
using LaunchHook = std::function<bool(const QString &, const QStringList &, const QString &)>;
void setLaunchHookForTests(LaunchHook hook);
using PropertiesDialogHook = std::function<void(PropertiesDialog *)>;
void setPropertiesDialogHookForTests(PropertiesDialogHook hook);
using FixPathDialogHook = std::function<QString(const QString &)>;
void setFixPathDialogHookForTests(FixPathDialogHook hook);
using PlacesMenuHook = std::function<void(QMenu *, int)>;
void setPlacesMenuHookForTests(PlacesMenuHook hook);
using OpenUrlHook = std::function<bool(const QUrl &)>;
void setOpenUrlHookForTests(OpenUrlHook hook);
using GioLaunchHook = std::function<int(const QStringList &)>;
void setGioLaunchHookForTests(GioLaunchHook hook);

QRect favoriteDragHandleRect(const QRect &itemRect);
bool favoriteDragHandleAt(QListWidget *view, const QPoint &viewportPos);

class FileTab : public QWidget {
    Q_OBJECT
public:
    explicit FileTab(const QString &startPath, QWidget *parent = nullptr);
    ~FileTab() override;

    static constexpr int PlaceSectionRole = Qt::UserRole + 1;
    static constexpr int PlaceGroupRole = Qt::UserRole + 2;
    static constexpr int FavoriteIndexRole = Qt::UserRole + 3;
    static inline const QString HomeRoute = QStringLiteral("fm://inicio");
    static inline const QString RecentesRoute = QStringLiteral("fm://recentes");
    static inline const QString TrashRoute = QStringLiteral("fm://lixeira");

    void setFavorites(FavoritesModel *model);
    void setRecentesModel(RecentesModel *model);
    void setRecentesManager(RecentesManager *manager);
    void setTrashService(TrashService *service);
    RecentesModel *recentesModel() const { return m_recentes; }
    TrashModel *trashModel() const { return m_trashModel; }
    void applyUiPreferences(const UiPreferences &prefs);
    void setOperationsEnabled(bool enabled) { m_operationsEnabled = enabled; }
    QString menuLabel(const QString &label, const QString &shortcut = QString()) const;
    void compactMenuSeparators(QMenu *menu) const;

    QString desktopFileForId(const QString &id) const;
    QString currentPath() const { return m_path; }
    bool isHome() const { return m_path == HomeRoute; }
    bool isRecentes() const { return m_path == RecentesRoute; }
    bool isTrash() const { return m_path == TrashRoute; }
    bool isVirtualRoute() const { return isHome() || isRecentes() || isTrash(); }
    QString currentDirectory() const { return isVirtualRoute() ? m_realPath : m_path; }
    bool isProxyModelActive() const { return m_proxySourceModel == m_proxy; }
    bool canGoBack() const { return m_histIdx > 0; }
    bool canGoForward() const { return m_histIdx < m_history.size() - 1; }

    QString folderFilter() const { return m_folderFilter; }
    void setFolderFilter(const QString &text);
    void populateNewMenu(QMenu *menu);
    bool goTo(const QString &path, bool addHistory = true);
    void refreshModel();
    void back();
    void forward();
    void up();
    void setIconMode(bool icons);
    void setZoom(int percent);
    int zoom() const { return m_zoom; }
    void setGridLegends(bool size, bool date);
    bool gridSize() const { return m_gridSizeLegend; }
    bool gridDate() const { return m_gridDateLegend; }
    int sortColumn() const { return m_sortColumn; }
    Qt::SortOrder sortOrder() const { return m_sortOrder; }
    void setSort(int column, Qt::SortOrder order);
    void applySort();
    bool restoreSelected();
    QStringList selectedPaths() const;
    void setPreviewVisible(bool visible);
    void setShowHidden(bool show);
    void setViewActions(QAction *list, QAction *grid, QAction *preview, QAction *hidden,
                        QAction *zoomIn, QAction *zoomOut, QAction *zoomReset);

    static void setOpenUrlHookForTests(std::function<bool(const QUrl &)> hook);
    static void setGioLaunchHookForTests(std::function<int(const QStringList &)> hook);

signals:
    void zoomChanged(int percent);
    void sortChanged(int column, Qt::SortOrder order);
    void pathChanged(const QString &path);
    void titleChanged(const QString &title);
    void statusMessage(const QString &text);
    void openInNewTab(const QString &path);
    void customizeRequested();
    void operationRequested(const FileOps::Request &request);
    void restoreFinished(bool restored);
    void archiveStarted(QProcess *process, QString caption, std::function<void()> cancel);
    void archiveFinished(QProcess *process, QString status);

protected:
    bool eventFilter(QObject *obj, QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    bool blockHomeAction();

private slots:
    void handleRestoreFinished(const TrashItem &item, RestoreStatus status, const QString &detail);
    void updateGridCell();
    void applyFolderFilter();
    void rebuildPlaces();
    void rebuildHome();
    void rebuildRecentes();
    void clearRecentes();
    void toggleFavoritesSection();
    void showPlacesContextMenu(const QPoint &pos, QListWidgetItem *target = nullptr);
    void applyFavoriteOrder();

public:
    void openRecentFile(const QString &path);
    void copyRecentPath();
    void openPath(const QString &path);
    void registerOpening(const QString &path);
    void openWithDesktop(const QString &desktop, const QString &path);
    void showContextMenu(const QPoint &pos);

private:
    QAbstractItemView *currentView() const;
    QString pathOf(const QModelIndex &proxyIndex) const;
    void trackFolderFilterModel(ThumbnailProxy *proxy);
    void addViewMenu(QMenu *menu);
    void addOpenWithMenu(QMenu *menu, const QString &path);
    void launchProgram(const QString &program, const QStringList &args, const QString &cwd,
                       bool detached = false, const QString &registerPath = QString());
    void onSelectionChanged();
    void updatePreview();
    void updatePlacesSelection();
    void updatePlacesSeparator();
    void addFavoriteViaDialog();
    void appendFavoriteActions(QMenu *menu, QListWidgetItem *item);
    void addNewMenu(QMenu *menu);

    void copyToClipboard(bool cut, const QStringList &paths);
    void paste();
    void copyPathsToClipboard(const QStringList &paths);
    void trashSelected(const QStringList &paths);
    void deleteSelected(const QStringList &paths);
    void renameCurrent(const QString &path);
    void showProperties(const QString &path);
    void openTerminal(const QString &dir);

    void newFolder();
    void newFile(const QString &suggested, const QString &content = QString(), bool executable = false);
    void newFromTemplate(const QString &templatePath);

    enum class BsdtarOperation { Extract, Compress };
    void compress(const QStringList &paths);
    void extract(const QString &archive, bool intoFolder);
    QProcess *runBsdtar(const QStringList &args, const QString &okMessage, const QString &caption,
                        const QString &scratch = QString(),
                        std::function<bool()> publish = {},
                        const std::shared_ptr<bool> &keepScratch = {},
                        BsdtarOperation operation = BsdtarOperation::Extract,
                        std::function<void()> removeScratch = {},
                        const std::shared_ptr<bool> &canceled = nullptr);

    QFileSystemModel *m_model;
    ThumbnailProxy *m_proxy;
    TrashModel *m_trashModel = nullptr;
    ThumbnailProxy *m_proxySourceModel = nullptr;
    TrashService *m_trashService = nullptr;
    QTreeView *m_tree;
    QListView *m_icons;
    QStackedWidget *m_stack;
    // Transição curta de entrada de pasta (fade na view de arquivos).
    void startFolderTransition(QWidget *page);
    void onFolderFadeFinished();
    void releaseFolderEffect();
    QPointer<QGraphicsOpacityEffect> m_folderEffect;
    QPointer<QPropertyAnimation> m_folderFade;
    QWidget *m_homePage = nullptr;
    QListWidget *m_homeLocations = nullptr;
    QListWidget *m_homeRecentes = nullptr;
    QToolButton *m_homeClearRecentes = nullptr;
    QString m_folderFilter;
    QWidget *m_recentesPage = nullptr;
    QListWidget *m_recentesList = nullptr;
    QPushButton *m_clearRecentesButton = nullptr;
    QListWidget *m_places;
    QWidget *m_previewPanel;
    QLabel *m_previewImage;
    QLabel *m_previewInfo;

    QString m_path;
    QString m_realPath;
    QStringList m_history;
    QStringList m_shutdownStatuses;
    std::vector<std::function<void()>> m_shutdownGuards;
    int m_histIdx = -1;
    bool m_iconMode = false;
    int m_zoom = 100;
    int m_sortColumn = 0;
    Qt::SortOrder m_sortOrder = Qt::AscendingOrder;
    QSize m_treeIconBase;
    QSize m_gridIconBase;
    bool m_gridSizeLegend = false;
    bool m_gridDateLegend = false;
    bool m_operationsEnabled = false;

    QAction *m_listAct = nullptr;
    QAction *m_iconsAct = nullptr;
    QAction *m_previewAct = nullptr;
    QAction *m_hiddenAct = nullptr;
    QAction *m_zoomInAct = nullptr;
    QAction *m_zoomOutAct = nullptr;
    QAction *m_zoomResetAct = nullptr;
    QShortcut *m_deleteShortcut = nullptr;
    QShortcut *m_shiftDeleteShortcut = nullptr;
    QShortcut *m_f2Shortcut = nullptr;
    QShortcut *m_copyShortcut = nullptr;
    DensityDelegate *m_densityDelegate = nullptr;
    GridLegendDelegate *m_gridLegendDelegate = nullptr;
    UiPreferences m_ui;
    bool m_previewWanted = false;
    FavoritesModel *m_favorites = nullptr;
    RecentesModel *m_recentes = nullptr;
    RecentesManager *m_recentesManager = nullptr;
    bool m_favoritesCollapsed = false;
    bool m_rebuilding = false;
};
