#include "FileTab.h"
#include "FavoritesModel.h"
#include "PrismaMotion.h"
#include "PrismaStyle.h"

#include <QAbstractAnimation>
#include <QGraphicsOpacityEffect>
#include <QPropertyAnimation>
#include "RecentesManager.h"
#include "RecentesModel.h"
#include "PrismaMenu.h"
#include "PropertiesDialog.h"
#include "TrashModel.h"
#include "ThumbnailProxy.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QDesktopServices>
#include <QDebug>
#include <QThreadPool>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QKeyEvent>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImageReader>
#include <QInputDialog>
#include <QLabel>
#include <QListView>
#include <QListWidget>
#include <QPushButton>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QMimeData>
#include <QMimeDatabase>
#include <QPainter>
#include <QPair>
#include <QPalette>
#include <QFont>
#include <QColor>
#include <QPointer>
#include <QProcess>
#include <QProcessEnvironment>
#include <QProgressDialog>
#include <QResizeEvent>
#include <QShortcut>
#include <QPainterPath>
#include <QPixmapCache>
#include <QGuiApplication>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QStandardPaths>
#include <QStyle>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QTreeView>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <memory>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <linux/fs.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

QString FileTab::menuLabel(const QString &label, const QString &shortcut) const
{
    if (m_ui.preset == UiPreset::Compact || shortcut.isEmpty())
        return label;
    return label + QLatin1Char('\t') + shortcut;
}

void FileTab::compactMenuSeparators(QMenu *menu) const
{
    if (!menu)
        return;
    const QList<QAction *> actions = menu->actions();
    bool previousSeparator = true;
    for (QAction *a : actions) {
        if (!a->isSeparator()) {
            previousSeparator = false;
            continue;
        }
        if (previousSeparator) {
            menu->removeAction(a);
            delete a;
        }
        previousSeparator = true;
    }
    const QList<QAction *> tail = menu->actions();
    for (auto it = tail.crbegin(); it != tail.crend() && (*it)->isSeparator(); ++it) {
        menu->removeAction(*it);
        delete *it;
    }
}

namespace {

QIcon folderGlyph(const QColor &color)
{
    const QString key = QStringLiteral("prisma-folder-%1").arg(color.rgba());
    QPixmap pixmap;
    if (!QPixmapCache::find(key, &pixmap)) {
        pixmap = QPixmap(144, 144);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.scale(6, 6);
        QPainterPath outline;
        outline.moveTo(4, 5);
        outline.lineTo(9, 5);
        outline.lineTo(12, 8);
        outline.lineTo(20, 8);
        outline.quadTo(22, 8, 22, 10);
        outline.lineTo(22, 18);
        outline.quadTo(22, 20, 20, 20);
        outline.lineTo(4, 20);
        outline.quadTo(2, 20, 2, 18);
        outline.lineTo(2, 7);
        outline.quadTo(2, 5, 4, 5);
        painter.fillPath(outline, color);
        painter.end();
        QPixmapCache::insert(key, pixmap);
    }
    return QIcon(pixmap);
}

constexpr int RecentPathCaptionRole = Qt::UserRole + 10;
constexpr int RecentTimeRole = Qt::UserRole + 11;

QString recentAge(qint64 timestamp)
{
    if (timestamp <= 0)
        return {};
    const QDateTime opened = QDateTime::fromMSecsSinceEpoch(timestamp);
    const qint64 minutes = opened.secsTo(QDateTime::currentDateTime()) / 60;
    if (minutes < 1)
        return QObject::tr("Agora");
    if (minutes < 60)
        return QObject::tr("há %1 min").arg(minutes);
    if (minutes < 24 * 60)
        return QObject::tr("há %1 h").arg(minutes / 60);
    if (opened.date().daysTo(QDate::currentDate()) == 1)
        return QObject::tr("ontem");
    return QLocale().toString(opened.date(), QLocale::ShortFormat);
}

class HomeRecentDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        if (option.rect.width() < 295) {
            QStyledItemDelegate::paint(painter, option, index);
            return;
        }
        QStyleOptionViewItem opt(option);
        initStyleOption(&opt, index);
        const QStyle *style = opt.widget ? opt.widget->style() : QApplication::style();
        const QRect region = style->subElementRect(QStyle::SE_ItemViewItemText, &opt, opt.widget)
                                 .adjusted(2, 0, -10, 0);
        opt.text.clear();
        style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, opt.widget);

        const bool selected = opt.state.testFlag(QStyle::State_Selected);
        const bool unavailable = opt.font.strikeOut();
        const auto primary = opt.palette.color(selected ? QPalette::HighlightedText : QPalette::Text);
        const auto secondary = selected ? primary : opt.palette.color(QPalette::PlaceholderText);
        const QFontMetrics metrics(opt.font);
        const int nameWidth = region.width() * 53 / 100;
        const int timeWidth = qMin(130, region.width() / 4);
        const QRect name(region.left(), region.top(), nameWidth - 12, region.height());
        const QRect folder(region.left() + nameWidth, region.top(), region.width() - nameWidth - timeWidth - 8,
                           region.height());
        const QRect time(region.right() - timeWidth + 1, region.top(), timeWidth, region.height());
        const QString fileName = QFileInfo(index.data(Qt::UserRole).toString()).fileName();

        painter->save();
        painter->setFont(opt.font);
        painter->setPen(unavailable && !selected ? secondary : primary);
        painter->drawText(name, Qt::AlignVCenter | Qt::TextSingleLine, metrics.elidedText(fileName, Qt::ElideMiddle, name.width()));
        QFont detail = opt.font;
        detail.setStrikeOut(false);
        painter->setFont(detail);
        painter->setPen(secondary);
        painter->drawText(folder, Qt::AlignVCenter | Qt::TextSingleLine, QFontMetrics(detail).elidedText(
            index.data(RecentPathCaptionRole).toString(), Qt::ElideMiddle, folder.width()));
        const QString stamp = unavailable ? QObject::tr("Indisponível") : index.data(RecentTimeRole).toString();
        if (unavailable && !selected) {
            QRect chip = time;
            chip.setLeft(chip.right() - QFontMetrics(detail).horizontalAdvance(stamp) - 14);
            chip.adjust(0, 5, 4, -5);
            painter->setPen(Qt::NoPen);
            painter->setBrush(opt.palette.color(QPalette::Button));
            painter->drawRoundedRect(chip, 7, 7);
            painter->setPen(primary);
            painter->drawText(chip, Qt::AlignCenter, stamp);
        } else {
            painter->drawText(time, Qt::AlignRight | Qt::AlignVCenter, stamp);
        }
        painter->restore();
    }
};

} // namespace

class DensityDelegate : public QStyledItemDelegate
{
public:
    explicit DensityDelegate(int height, QObject *parent = nullptr)
        : QStyledItemDelegate(parent), m_height(height) {}

    void setHeight(int height) { m_height = height; }

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QSize hint = QStyledItemDelegate::sizeHint(option, index);
        hint.setHeight(m_height);
        return hint;
    }

protected:
    void initStyleOption(QStyleOptionViewItem *option, const QModelIndex &index) const override
    {
        QStyledItemDelegate::initStyleOption(option, index);
        if (index.column() == 0 && index.data(ThumbnailProxy::FolderRole).toBool())
            option->icon = folderGlyph(option->palette.color(QPalette::Link));
        if (index.column() > 0 && !option->state.testFlag(QStyle::State_Selected))
            option->palette.setColor(QPalette::Text, option->palette.color(QPalette::PlaceholderText));
    }

private:
    int m_height;
};

// Delegate da grade: desenha o nome e acrescenta uma linha por
// legenda ativa (tamanho e/ou data de modificação). A célula reserva a mesma
// altura extra no sizeHint, para que as linhas nunca fiquem cortadas.
class GridLegendDelegate : public QStyledItemDelegate
{
public:
    explicit GridLegendDelegate(QObject *parent = nullptr)
        : QStyledItemDelegate(parent) {}

    void setLegends(bool size, bool date)
    {
        m_size = size;
        m_date = date;
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        QStyleOptionViewItem opt(option);
        initStyleOption(&opt, index);
        const QRect card = opt.rect.adjusted(4, 4, -4, -4);
        if (card.isEmpty())
            return;

        const bool selected = opt.state.testFlag(QStyle::State_Selected);
        const bool hovered = opt.state.testFlag(QStyle::State_MouseOver);
        const bool focused = opt.state.testFlag(QStyle::State_HasFocus);
        const QColor accent = opt.palette.color(QPalette::Highlight);
        const QColor surface = opt.palette.color(hovered ? QPalette::Button : QPalette::AlternateBase);
        const QColor text = opt.palette.color(QPalette::Text);
        const int lineHeight = QFontMetrics(opt.font).height();

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setClipRect(opt.rect, Qt::IntersectClip);
        painter->setPen(selected || focused ? QPen(accent) : QPen(Qt::NoPen));
        if (selected) {
            // Mantém a seleção próxima da superfície em temas claros e escuros.
            const QColor base = opt.palette.color(QPalette::AlternateBase);
            painter->setBrush(QColor::fromRgbF((base.redF() * 4 + accent.redF()) / 5,
                                               (base.greenF() * 4 + accent.greenF()) / 5,
                                               (base.blueF() * 4 + accent.blueF()) / 5));
        } else {
            painter->setBrush(surface);
        }
        painter->drawRoundedRect(QRectF(card).adjusted(0.5, 0.5, -0.5, -0.5), 12, 12);

        const QRect content = card.adjusted(8, 8, -8, -8);
        const int iconHeight = qMax(0, content.height() - (1 + legendLines()) * lineHeight - 6);
        const QSize iconSize = opt.decorationSize.boundedTo(QSize(content.width(), iconHeight));
        QRect iconRect(QPoint(), iconSize);
        iconRect.moveCenter(QPoint(content.center().x(), content.top() + iconHeight / 2));
        const bool folder = index.data(ThumbnailProxy::FolderRole).toBool();
        const QIcon glyph = folder ? folderGlyph(opt.palette.color(QPalette::Link)) : opt.icon;
        if (!iconRect.isEmpty())
            glyph.paint(painter, iconRect, Qt::AlignCenter,
                           opt.state.testFlag(QStyle::State_Enabled) ? QIcon::Normal : QIcon::Disabled);

        painter->setFont(opt.font);
        painter->setPen(text);
        QRect line(content.left(), content.top() + iconHeight + 6, content.width(), lineHeight);
        drawLine(painter, line, opt.text, Qt::ElideMiddle);
        painter->setPen(selected ? text : opt.palette.color(QPalette::PlaceholderText));
        if (m_size) {
            line.translate(0, lineHeight);
            drawLine(painter, line, index.siblingAtColumn(1).data(Qt::DisplayRole).toString());
        }
        if (m_date) {
            line.translate(0, lineHeight);
            drawLine(painter, line, index.siblingAtColumn(3).data(Qt::DisplayRole).toString());
        }
        if (focused) {
            QPen focusPen(text);
            focusPen.setStyle(Qt::DashLine);
            painter->setPen(focusPen);
            painter->setBrush(Qt::NoBrush);
            painter->drawRoundedRect(card.adjusted(3, 3, -3, -3), 9, 9);
        }
        painter->restore();
    }

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        const auto *view = qobject_cast<const QListView *>(option.widget);
        if (view && view->gridSize().isValid())
            return view->gridSize();
        QSize hint = QStyledItemDelegate::sizeHint(option, index);
        hint.rheight() += legendLines() * QFontMetrics(option.font).height();
        return hint;
    }

private:
    int legendLines() const { return (m_size ? 1 : 0) + (m_date ? 1 : 0); }

    static void drawLine(QPainter *painter, const QRect &rect, const QString &text,
                         Qt::TextElideMode elideMode = Qt::ElideRight)
    {
        const QString elided = painter->fontMetrics().elidedText(text, elideMode, rect.width());
        painter->drawText(rect, Qt::AlignCenter | Qt::TextSingleLine, elided);
    }

    bool m_size = false;
    bool m_date = false;
};

namespace {

// ---------- utilidades de arquivo ----------

static QString suffixForFormat(const QString &fmt)
{
    return QLatin1Char('.') + fmt;
}

RenameNoReplaceHook renameNoReplaceHook;
ChmodHook chmodHook;
OpenUrlHook openUrlHook;
GioLaunchHook gioLaunchHook;

static int applyChmod(const char *path, mode_t mode)
{
    return chmodHook ? chmodHook(path, mode) : ::chmod(path, mode);
}

// A máscara do processo não tem getter: umask(0) alteraria todos os arquivos
// criados por outras threads nessa janela. /proc expõe o valor em leitura.
static bool processUmask(mode_t &mask)
{
    QFile status(QStringLiteral("/proc/self/status"));
    // Procfs informa tamanho 0: atEnd() encerraria antes de qualquer leitura.
    if (!status.open(QIODevice::ReadOnly))
        return false;
    const QByteArray content = status.readAll();
    for (const QByteArray &line : content.split('\n')) {
        if (!line.startsWith("Umask:"))
            continue;
        bool ok = false;
        const uint value = line.mid(6).trimmed().toUInt(&ok, 8);
        if (!ok)
            return false;
        mask = mode_t(value);
        return true;
    }
    return false;
}

static bool renameNoReplace(const QString &from, const QString &to, int *errorCode)
{
    if (renameNoReplaceHook)
        return renameNoReplaceHook(from, to, errorCode);
    const QByteArray source = QFile::encodeName(from);
    const QByteArray destination = QFile::encodeName(to);
    const int result = ::renameat2(AT_FDCWD, source.constData(), AT_FDCWD,
                                   destination.constData(), RENAME_NOREPLACE);
    const int savedError = result == 0 ? 0 : errno;
    if (errorCode)
        *errorCode = savedError;
    return result == 0;
}

QString uniquePath(const QString &dir, const QString &name)
{
    const QDir d(dir);
    const QString first = d.filePath(name);
    if (!QFileInfo::exists(first) && !QFileInfo(first).isSymLink())
        return first;

    int dot = name.lastIndexOf(QLatin1Char('.'));
    const int tar = name.lastIndexOf(QStringLiteral(".tar."));
    if (tar > 0)
        dot = tar;
    if (dot <= 0)
        dot = name.size();
    const QString base = name.left(dot);
    const QString suf = name.mid(dot);

    for (int n = 1;; ++n) {
        const QString mid = n == 1 ? QStringLiteral(" (cópia)") : QStringLiteral(" (cópia %1)").arg(n);
        const QString cand = d.filePath(base + mid + suf);
        if (!QFileInfo::exists(cand) && !QFileInfo(cand).isSymLink())
            return cand;
    }
}

bool copyRecursive(const QString &src, const QString &dst)
{
    const QFileInfo fi(src);
    if (fi.isSymLink())
        return QFile::link(fi.symLinkTarget(), dst);
    if (fi.isDir()) {
        if (!QDir().mkpath(dst))
            return false;
        bool ok = true;
        const auto entries = QDir(src).entryInfoList(
            QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
        for (const QFileInfo &e : entries)
            ok = copyRecursive(e.absoluteFilePath(), QDir(dst).filePath(e.fileName())) && ok;
        return ok;
    }
    return QFile::copy(src, dst);
}

bool removePath(const QString &p)
{
    const QFileInfo fi(p);
    if (fi.isDir() && !fi.isSymLink())
        return QDir(p).removeRecursively();
    return QFile::remove(p);
}

const QStringList &archiveSuffixes()
{
    // ordem importa: sufixos compostos primeiro
    static const QStringList s{".tar.gz", ".tar.bz2", ".tar.xz", ".tar.zst", ".tgz", ".tbz2",
                               ".txz", ".tar", ".zip", ".7z", ".rar", ".iso"};
    return s;
}

QString archiveSuffix(const QString &name)
{
    const QString low = name.toLower();
    for (const QString &s : archiveSuffixes())
        if (low.endsWith(s))
            return s;
    return QString();
}

QString desktopAppName(const QString &desktop, const QString &id)
{
    QFile f(desktop);
    if (f.open(QIODevice::ReadOnly)) {
        bool inEntry = false;
        while (!f.atEnd()) {
            const QString line = QString::fromUtf8(f.readLine()).trimmed();
            if (line.startsWith(QLatin1Char('['))) {
                inEntry = line.compare(QStringLiteral("[Desktop Entry]"), Qt::CaseInsensitive) == 0;
                continue;
            }
            if (inEntry && line.startsWith(QStringLiteral("Name="), Qt::CaseInsensitive)) {
                const QString name = line.mid(5).trimmed();
                if (!name.isEmpty())
                    return name;
            }
        }
    }
    return id;
}

QStringList gioRegisteredApps(const QByteArray &output)
{
    QStringList ids;
    bool registered = false;
    const QStringList lines = QString::fromUtf8(output).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    for (const QString &raw : lines) {
        const QString line = raw.trimmed();
        if (line.startsWith(QStringLiteral("Registered applications:"), Qt::CaseInsensitive)) {
            registered = true;
            continue;
        }
        if (!registered)
            continue;
        if (line.startsWith(QStringLiteral("Recommended applications:"), Qt::CaseInsensitive))
            break;
        const QString id = line.section(QLatin1Char('='), 0, 0).trimmed();
        if (id.endsWith(QStringLiteral(".desktop"), Qt::CaseInsensitive))
            ids << id;
    }
    return ids;
}

RestoreBackupHook restoreBackupHook;
WaitForProcessHook waitForProcessHook;
ProcessStopHook processStopHook;
QStringList placesForTests;
QString templatesDirForTests;
ContextMenuHook contextMenuHook;
QStringList mimeIdsForTests;
bool mimeQueryForTestsSet = false;
ExecutableChooserHook executableChooserHook;
LaunchHook launchHook;
PropertiesDialogHook propertiesDialogHook;
FixPathDialogHook fixPathDialogHook;
PlacesMenuHook placesMenuHook;

QString terminalProgram()
{
    for (const QString &name : { QStringLiteral("x-terminal-emulator"), QStringLiteral("foot"),
                                 QStringLiteral("kitty"), QStringLiteral("alacritty"),
                                 QStringLiteral("konsole"), QStringLiteral("gnome-terminal"),
                                 QStringLiteral("xfce4-terminal") }) {
        const QString found = QStandardPaths::findExecutable(name);
        if (!found.isEmpty())
            return found;
    }
    return QString();
}

bool waitForProcess(QProcess *proc, int msecs)
{
    return waitForProcessHook ? waitForProcessHook(proc, msecs) : proc->waitForFinished(msecs);
}

void stopProcess(QProcess *proc)
{
    if (processStopHook)
        processStopHook(proc);
    else
        proc->kill();
}

bool restoreBackup(const QString &backup, const QString &dst)
{
    return restoreBackupHook ? restoreBackupHook(backup, dst) : QFile::rename(backup, dst);
}

} // namespace

void setRestoreBackupHookForTests(RestoreBackupHook hook)
{
    restoreBackupHook = std::move(hook);
}

void setWaitForProcessHookForTests(WaitForProcessHook hook)
{
    waitForProcessHook = std::move(hook);
}

void setProcessStopHookForTests(ProcessStopHook hook)
{
    processStopHook = std::move(hook);
}

void setRenameNoReplaceHookForTests(RenameNoReplaceHook hook)
{
    renameNoReplaceHook = std::move(hook);
}

void setChmodHookForTests(ChmodHook hook)
{
    chmodHook = std::move(hook);
}

void setPlacesForTests(const QStringList &paths)
{
    placesForTests = paths;
}

void setTemplatesDirForTests(const QString &dir)
{
    templatesDirForTests = dir;
}

void setContextMenuHookForTests(ContextMenuHook hook)
{
    contextMenuHook = std::move(hook);
}

void setMimeQueryForTests(const QStringList &ids)
{
    mimeIdsForTests = ids;
    mimeQueryForTestsSet = true;
}

void clearMimeQueryForTestsForTests()
{
    mimeIdsForTests.clear();
    mimeQueryForTestsSet = false;
}

void setExecutableChooserForTests(ExecutableChooserHook hook)
{
    executableChooserHook = std::move(hook);
}

void setLaunchHookForTests(LaunchHook hook)
{
    launchHook = std::move(hook);
}

void setPropertiesDialogHookForTests(PropertiesDialogHook hook)
{
    propertiesDialogHook = std::move(hook);
}

void setFixPathDialogHookForTests(FixPathDialogHook hook)
{
    fixPathDialogHook = std::move(hook);
}

void setPlacesMenuHookForTests(PlacesMenuHook hook)
{
    placesMenuHook = std::move(hook);
}

void setOpenUrlHookForTests(OpenUrlHook hook)
{
    openUrlHook = std::move(hook);
}

void setGioLaunchHookForTests(GioLaunchHook hook)
{
    gioLaunchHook = std::move(hook);
}

QRect favoriteDragHandleRect(const QRect &itemRect)
{
    return QRect(itemRect.right() - 14, itemRect.center().y() - 7, 14, 14);
}

namespace {

class FavoritesListWidget : public QListWidget {
    Q_OBJECT
public:
    using QListWidget::QListWidget;

    bool dragHandleAt(const QModelIndex &index, const QPoint &viewportPos) const
    {
        return index.data(FileTab::FavoriteIndexRole).isValid()
            && favoriteDragHandleRect(visualRect(index)).contains(viewportPos);
    }

protected:
    void mousePressEvent(QMouseEvent *event) override
    {
        m_dragFromHandle = dragHandleAt(indexAt(event->pos()), event->pos());
        QListWidget::mousePressEvent(event);
    }

    void startDrag(Qt::DropActions supportedActions) override
    {
        if (m_dragFromHandle)
            QListWidget::startDrag(supportedActions);
    }

private:
    bool m_dragFromHandle = false;
};

class FavoriteDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        if (index.data(FileTab::PlaceSectionRole).toString() == QLatin1String("separator")) {
            // Divisória não interativa: só a linha, sem destaque, foco ou seleção.
            painter->save();
            painter->setPen(QPen(option.palette.color(QPalette::Active, QPalette::Mid), 1));
            const int y = option.rect.center().y();
            painter->drawLine(option.rect.left() + 10, y, option.rect.right() - 10, y);
            painter->restore();
            return;
        }
        if (!index.data(FileTab::FavoriteIndexRole).isValid()) {
            QStyledItemDelegate::paint(painter, option, index);
            return;
        }

        QStyleOptionViewItem opt(option);
        initStyleOption(&opt, index);
        opt.text.clear();
        QStyledItemDelegate::paint(painter, opt, index);

        const bool broken = !(opt.state & QStyle::State_Enabled);
        const QFontMetrics fm(opt.font);
        const auto *view = qobject_cast<const QListView *>(option.widget);
        const QRect deco = view ? view->style()->subElementRect(
            QStyle::SE_ItemViewItemDecoration, &opt, view) : QRect();
        QRect text = opt.rect.adjusted(6, deco.bottom() - opt.rect.top() + 2, -6, -2);
        painter->save();
        painter->setClipRect(text);
        painter->setPen(opt.palette.color(broken ? QPalette::LinkVisited : QPalette::Text));
        painter->drawText(text.adjusted(0, 0, 0, -fm.height()), Qt::AlignLeft | Qt::AlignVCenter,
                          index.data(Qt::DisplayRole).toString());
        painter->setPen(opt.palette.color(broken ? QPalette::LinkVisited : QPalette::PlaceholderText));
        painter->drawText(text.adjusted(0, fm.height(), 0, 0), Qt::AlignLeft | Qt::AlignVCenter,
                          broken ? QObject::tr("Caminho indisponível: %1")
                                   .arg(index.data(Qt::UserRole).toString())
                                 : index.data(Qt::UserRole).toString());
        painter->restore();

        painter->save();
        painter->setPen(opt.palette.color(QPalette::PlaceholderText));
        const QRect handle = favoriteDragHandleRect(opt.rect);
        for (int row = -1; row <= 1; ++row) {
            for (int col = 0; col < 2; ++col) {
                painter->drawPoint(QPoint(handle.center().x() + col * 4 - 2,
                                          handle.center().y() + row * 4));
            }
        }
        painter->restore();
    }

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        if (index.data(FileTab::PlaceSectionRole).toString() == QLatin1String("separator"))
            return QSize(0, 7);
        const QSize base = QStyledItemDelegate::sizeHint(option, index);
        if (!index.data(FileTab::FavoriteIndexRole).isValid())
            return base;
        const auto *view = qobject_cast<const QListView *>(option.widget);
        const QSize grid = view ? view->gridSize() : QSize();
        return grid.isValid() ? grid : base;
    }
};

} // namespace

bool favoriteDragHandleAt(QListWidget *view, const QPoint &viewportPos)
{
    auto *favorites = qobject_cast<FavoritesListWidget *>(view);
    return favorites && favorites->dragHandleAt(favorites->indexAt(viewportPos), viewportPos);
}

QString FileTab::desktopFileForId(const QString &id) const
{
    if (id.isEmpty())
        return QString();

    const QFileInfo direct(id);
    if (direct.isAbsolute() && direct.exists())
        return direct.absoluteFilePath();

    QStringList roots;
    const QString home = QString::fromLocal8Bit(qgetenv("XDG_DATA_HOME"));
    if (!home.isEmpty() && QFileInfo(home).isAbsolute())
        roots << QFileInfo(home).absoluteFilePath();
    else
        roots << QDir::homePath() + QStringLiteral("/.local/share");

    const QByteArray dirs = qgetenv("XDG_DATA_DIRS");
    int absoluteDirs = 0;
    if (!dirs.isEmpty()) {
        for (const QByteArray &part : dirs.split(':')) {
            const QString dir = QString::fromLocal8Bit(part);
            if (dir.isEmpty() || !QFileInfo(dir).isAbsolute())
                continue;
            roots << QFileInfo(dir).absoluteFilePath();
            ++absoluteDirs;
        }
    }
    if (absoluteDirs == 0)
        roots << QStringLiteral("/usr/local/share") << QStringLiteral("/usr/share");

    QStringList ordered;
    for (const QString &root : roots)
        if (!ordered.contains(root))
            ordered << root;

    for (const QString &root : ordered) {
        const QString apps = QDir(root).absoluteFilePath(QStringLiteral("applications"));
        const QString candidate = QDir(apps).absoluteFilePath(id);
        if (QFileInfo::exists(candidate))
            return QFileInfo(candidate).absoluteFilePath();

        // O GIO codifica o "/" dos ids em subdiretórios como "-".
        if (id.contains(QLatin1Char('-'))) {
            QDirIterator it(apps, QStringList{QStringLiteral("*.desktop")},
                            QDir::Files | QDir::Readable, QDirIterator::Subdirectories);
            while (it.hasNext()) {
                const QString path = it.next();
                const QString encoded = QDir(apps).relativeFilePath(path)
                                            .replace(QLatin1Char('/'), QLatin1Char('-'));
                if (encoded == id)
                    return QFileInfo(path).absoluteFilePath();
            }
        }
    }
    return QString();
}

FileTab::FileTab(const QString &startPath, QWidget *parent) : QWidget(parent)
{
    // ----- modelo -----
    m_model = new QFileSystemModel(this);
    m_model->setReadOnly(false);
    m_model->setFilter(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::AllDirs);
    m_proxy = new ThumbnailProxy(m_model, this);
    m_proxySourceModel = m_proxy;
    m_trashModel = new TrashModel(this);
    connect(m_model, &QFileSystemModel::directoryLoaded, this, [this](const QString &dir) {
        if (dir == currentDirectory() && selectedPaths().isEmpty())
            onSelectionChanged();
    });

    // ----- visão em detalhes -----
    m_tree = new QTreeView;
    m_tree->setObjectName(QStringLiteral("fileList"));
    m_tree->setStyleSheet(QStringLiteral("QTreeView#fileList::item:selected { border-radius: 0; }"));
    m_tree->setModel(m_proxy);
    m_tree->setRootIsDecorated(false);
    m_tree->setItemsExpandable(false);
    m_tree->setSortingEnabled(true);
    connect(m_tree->header(), &QHeaderView::sortIndicatorChanged, this, &FileTab::setSort);
    applySort();
    m_tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_tree->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_tree->setEditTriggers(QAbstractItemView::EditKeyPressed);
    m_tree->setUniformRowHeights(true);
    m_densityDelegate = new DensityDelegate(32, m_tree);
    m_tree->setItemDelegate(m_densityDelegate);
    m_tree->setDragEnabled(true);
    m_tree->setAcceptDrops(true);
    m_tree->setDragDropMode(QAbstractItemView::DragDrop);
    m_tree->setDefaultDropAction(Qt::MoveAction);
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_tree->header()->setStretchLastSection(false);
    m_tree->setColumnWidth(1, 90);
    m_tree->setColumnWidth(2, 175);
    m_tree->setColumnWidth(3, 165);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);

    // ----- visão em ícones (miniaturas) -----
    m_icons = new QListView;
    m_icons->setObjectName(QStringLiteral("fileIcons"));
    m_icons->setModel(m_proxy);
    m_icons->setSelectionModel(m_tree->selectionModel());
    m_icons->setViewMode(QListView::IconMode);
    m_icons->setResizeMode(QListView::Adjust);
    m_icons->setMovement(QListView::Static);
    m_icons->setIconSize(QSize(72, 72));
    m_icons->setGridSize(QSize(104, 104));
    m_gridIconBase = m_icons->iconSize();
    m_treeIconBase = m_tree->iconSize();
    if (m_treeIconBase.width() <= 0) {
        const int pm = style()->pixelMetric(QStyle::PM_ListViewIconSize);
        m_treeIconBase = QSize(pm, pm);
    }
    m_tree->setIconSize(m_treeIconBase);
    m_icons->setSpacing(0);
    m_icons->setMouseTracking(true);
    m_icons->setUniformItemSizes(true);
    m_gridLegendDelegate = new GridLegendDelegate(this);
    m_icons->setItemDelegate(m_gridLegendDelegate);
    m_icons->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_icons->setEditTriggers(QAbstractItemView::EditKeyPressed);
    m_icons->setDragEnabled(true);
    m_icons->setAcceptDrops(true);
    m_icons->setDragDropMode(QAbstractItemView::DragDrop);
    m_icons->setDefaultDropAction(Qt::MoveAction);
    m_icons->setContextMenuPolicy(Qt::CustomContextMenu);
    trackFolderFilterModel(m_proxy);

    m_stack = new QStackedWidget;
    m_stack->addWidget(m_tree);
    m_stack->addWidget(m_icons);
    m_icons->installEventFilter(this);
    m_homePage = new QWidget;
    m_homePage->setObjectName(QStringLiteral("homePage"));
    auto *homeLayout = new QVBoxLayout(m_homePage);
    homeLayout->setContentsMargins(8, 16, 8, 16);
    homeLayout->setSpacing(10);
    auto *homeTitle = new QLabel(tr("Início"), m_homePage);
    QFont titleFont = homeTitle->font();
    titleFont.setBold(true);
    titleFont.setPointSize(titleFont.pointSize() + 4);
    homeTitle->setFont(titleFont);
    homeTitle->setObjectName(QStringLiteral("homeTitle"));
    auto *locationsLabel = new QLabel(tr("Locais"), m_homePage);
    locationsLabel->setObjectName(QStringLiteral("homeLocationsLabel"));
    m_homeLocations = new QListWidget(m_homePage);
    m_homeLocations->setObjectName(QStringLiteral("homeLocations"));
    m_homeLocations->setViewMode(QListWidget::IconMode);
    m_homeLocations->setFlow(QListWidget::LeftToRight);
    m_homeLocations->setResizeMode(QListWidget::Adjust);
    m_homeLocations->setMovement(QListWidget::Static);
    m_homeLocations->setIconSize(QSize(24, 24));
    m_homeLocations->setGridSize(QSize(132, 78));
    m_homeLocations->setItemDelegate(new GridLegendDelegate(m_homeLocations));
    m_homeLocations->setSpacing(0);
    m_homeLocations->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_homeLocations->setMaximumHeight(160);
    m_homeLocations->setFocusPolicy(Qt::StrongFocus);
    connect(m_homeLocations, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        goTo(it->data(Qt::UserRole).toString());
    });

    m_homeLocations->installEventFilter(this);

    homeLayout->addWidget(homeTitle);
    auto *subtitle = new QLabel(tr("Acesse seus locais e continue de onde parou."), m_homePage);
    subtitle->setWordWrap(true);
    subtitle->setStyleSheet(QStringLiteral("color: palette(placeholder-text);"));
    homeLayout->addWidget(subtitle);
    homeLayout->addWidget(locationsLabel);
    homeLayout->addWidget(m_homeLocations, 1);

    auto *recentHeader = new QHBoxLayout;
    recentHeader->addWidget(new QLabel(tr("Recentes"), m_homePage));
    recentHeader->addStretch();
    m_homeClearRecentes = new QToolButton(m_homePage);
    m_homeClearRecentes->setText(tr("Limpar recentes…"));
    m_homeClearRecentes->setToolTip(tr("Limpar recentes…"));
    m_homeClearRecentes->setAccessibleName(tr("Limpar recentes…"));
    m_homeClearRecentes->setIcon(QIcon::fromTheme(QStringLiteral("edit-clear"),
                                                style()->standardIcon(QStyle::SP_DialogResetButton)));
    m_homeClearRecentes->setToolButtonStyle(Qt::ToolButtonIconOnly);
    m_homeClearRecentes->setAutoRaise(true);
    connect(m_homeClearRecentes, &QToolButton::clicked, this, &FileTab::clearRecentes);
    m_homeClearRecentes->setEnabled(false);
    recentHeader->addWidget(m_homeClearRecentes);
    homeLayout->addLayout(recentHeader);
    m_homeRecentes = new QListWidget(m_homePage);
    m_homeRecentes->setObjectName(QStringLiteral("homeRecentes"));
    m_homeRecentes->setTextElideMode(Qt::ElideMiddle);
    m_homeRecentes->setItemDelegate(new HomeRecentDelegate(m_homeRecentes));
    m_homeRecentes->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_homeRecentes->setStyleSheet(QStringLiteral(
        "QListWidget#homeRecentes::item { background: palette(alternate-base);"
        " border-radius: 7px; padding: 6px 8px; }"
        "QListWidget#homeRecentes::item:selected { background: palette(highlight);"
        " color: palette(highlighted-text); }"));
    m_homeRecentes->setSpacing(2);
    connect(m_homeRecentes, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
        openRecentFile(item->data(Qt::UserRole).toString());
    });
    homeLayout->addWidget(m_homeRecentes, 2);
    m_stack->addWidget(m_homePage);
    m_homePage->installEventFilter(this);

    // ----- página Recentes -----
    m_recentesPage = new QWidget;
    m_recentesPage->setObjectName(QStringLiteral("recentesPage"));
    auto *recentesLayout = new QVBoxLayout(m_recentesPage);
    recentesLayout->setContentsMargins(6, 6, 6, 6);
    recentesLayout->setSpacing(6);

    auto *recentesLabel = new QLabel(tr("Recentes"), m_recentesPage);
    recentesLabel->setStyleSheet(QLatin1String("font-weight: 600; font-size: 1.1em;"));
    recentesLayout->addWidget(recentesLabel);

    m_recentesList = new QListWidget(m_recentesPage);
    m_recentesList->setObjectName(QStringLiteral("recentesList"));
    // ElideMiddle mantém o início (nome) e o fim (pasta) visíveis após truncamento,
    // permitindo distinguir entradas com o mesmo nome em pastas diferentes.
    m_recentesList->setTextElideMode(Qt::ElideMiddle);
    m_recentesList->installEventFilter(this);
    m_homeRecentes->installEventFilter(this);
    recentesLayout->addWidget(m_recentesList, 1);

    m_clearRecentesButton = new QPushButton(tr("Limpar histórico…"), m_recentesPage);
    m_clearRecentesButton->setObjectName(QStringLiteral("clearRecentesButton"));
    recentesLayout->addWidget(m_clearRecentesButton, 0, Qt::AlignRight);

    m_stack->addWidget(m_recentesPage);

    connect(m_clearRecentesButton, &QPushButton::clicked, this, &FileTab::clearRecentes);
    connect(m_recentesList, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        const QString path = it->data(Qt::UserRole).toString();
        if (!path.isEmpty())
            openRecentFile(path);
    });

    rebuildHome();

    // ----- painel de lugares -----
    m_places = new FavoritesListWidget;
    m_places->setObjectName(QStringLiteral("places"));
    m_places->setMinimumWidth(190);
    m_places->setFrameShape(QFrame::NoFrame);
    m_places->setStyleSheet(QStringLiteral(
        "QListWidget#places { background: palette(window); padding: 6px; }"
        "QListWidget#places::item { padding: 3px 8px; border-radius: 8px; }"));
    m_places->setIconSize(QSize(20, 20));
    m_places->setItemDelegate(new FavoriteDelegate(m_places));
    m_places->setContextMenuPolicy(Qt::CustomContextMenu);
    m_places->setDragEnabled(true);
    m_places->setAcceptDrops(true);
    m_places->setDragDropMode(QAbstractItemView::InternalMove);
    m_places->setDefaultDropAction(Qt::MoveAction);
    m_places->installEventFilter(this);
    connect(m_places, &QListWidget::customContextMenuRequested, this,
            [this](const QPoint &pos) { showPlacesContextMenu(pos, m_places->itemAt(pos)); });
    connect(m_places->model(), &QAbstractItemModel::rowsMoved, this,
            [this] { applyFavoriteOrder(); });

    struct PlaceItem { QString label; QString path; QString icon; };
    QVector<PlaceItem> places;
    if (!placesForTests.isEmpty()) {
        for (const QString &p : placesForTests) {
            if (p.isEmpty() || p == QStringLiteral("/") || !QDir(p).exists())
                continue;
            QString label = QFileInfo(p).fileName();
            if (p == QDir::homePath())
                label = tr("Pasta pessoal");
            places.append({label, QDir::cleanPath(p), QStringLiteral("folder")});
        }
    } else {
        const struct { QStandardPaths::StandardLocation loc; const char *name; const char *icon; } defs[] = {
            {QStandardPaths::HomeLocation, "Pasta pessoal", "user-home"},
            {QStandardPaths::DesktopLocation, "Área de trabalho", "user-desktop"},
            {QStandardPaths::DocumentsLocation, "Documentos", "folder-documents"},
            {QStandardPaths::DownloadLocation, "Downloads", "folder-download"},
            {QStandardPaths::PicturesLocation, "Imagens", "folder-pictures"},
            {QStandardPaths::MusicLocation, "Músicas", "folder-music"},
            {QStandardPaths::MoviesLocation, "Vídeos", "folder-videos"},
        };
        for (const auto &d : defs) {
            const QString p = QStandardPaths::writableLocation(d.loc);
            if (p.isEmpty() || !QDir(p).exists())
                continue;
            places.append({tr(d.name), QDir::cleanPath(p), QLatin1String(d.icon)});
        }
    }
    for (const auto &entry : places) {
        auto *it = new QListWidgetItem(QIcon::fromTheme(entry.icon, QIcon::fromTheme("folder")),
                                       entry.label, m_places);
        it->setData(Qt::UserRole, entry.path);
    }
    auto *recentesItem = new QListWidgetItem(QIcon::fromTheme("document-open-recent"),
                                             tr("Recentes"), m_places);
    recentesItem->setData(Qt::UserRole, QStringLiteral("fm://recentes"));
    recentesItem->setData(PlaceGroupRole, QStringLiteral("recentes"));
    auto *trashItem = new QListWidgetItem(QIcon::fromTheme("user-trash"),
                                          tr("Lixeira"), m_places);
    trashItem->setData(Qt::UserRole, QStringLiteral("fm://lixeira"));
    trashItem->setData(PlaceGroupRole, QStringLiteral("trash"));
    auto *root = new QListWidgetItem(QIcon::fromTheme("drive-harddisk"), tr("Raiz (/)"), m_places);
    root->setData(Qt::UserRole, QStringLiteral("/"));
    connect(m_places, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        if (it->data(PlaceSectionRole).toString() == QStringLiteral("section")
            && it->data(PlaceGroupRole).toString() == QStringLiteral("favorites")) {
            toggleFavoritesSection();
            return;
        }
        if (it->data(PlaceSectionRole).toString() == QStringLiteral("control")) {
            if (it->data(PlaceGroupRole).toString() == QStringLiteral("control-customize"))
                emit customizeRequested();
            return;
        }
        if (it->data(PlaceSectionRole).isValid())
            return;
        if (it->data(Qt::UserRole).toString() == HomeRoute) {
            goTo(HomeRoute);
            return;
        }
        if (it->data(Qt::UserRole).toString() == RecentesRoute) {
            goTo(RecentesRoute);
            return;
        }
        if (it->data(Qt::UserRole).toString() == TrashRoute) {
            goTo(TrashRoute);
            return;
        }
        if (it->data(FavoriteIndexRole).isValid()) {
            const QString path = it->data(Qt::UserRole).toString();
            if (!QDir(path).exists()) {
                emit statusMessage(
                    tr("Caminho indisponível: use Corrigir caminho no menu da lateral"));
                return;
            }
        }
        goTo(it->data(Qt::UserRole).toString());
    });

    // ----- painel de pré-visualização -----
    m_previewPanel = new QWidget;
    m_previewPanel->setObjectName(QStringLiteral("previewPanel"));
    auto *pl = new QVBoxLayout(m_previewPanel);
    pl->setContentsMargins(10, 10, 10, 10);
    m_previewImage = new QLabel;
    m_previewImage->setAlignment(Qt::AlignCenter);
    m_previewImage->setMinimumSize(200, 200);
    m_previewInfo = new QLabel;
    m_previewInfo->setWordWrap(true);
    m_previewInfo->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    m_previewInfo->setTextInteractionFlags(Qt::TextSelectableByMouse);
    pl->addWidget(m_previewImage);
    pl->addWidget(m_previewInfo, 1);
    m_previewPanel->setVisible(false);

    // ----- layout -----
    auto *split = new QSplitter(Qt::Horizontal);
    split->setChildrenCollapsible(false);
    split->addWidget(m_places);
    split->addWidget(m_stack);
    split->addWidget(m_previewPanel);
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);
    split->setStretchFactor(2, 0);
    split->setSizes({180, 700, 280});
    auto *lay = new QHBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->addWidget(split);

    // ----- sinais -----
    // Enter/activated: abre o item em pastas normais, restaura na Lixeira.
    auto activate = [this](const QModelIndex &idx) {
        if (!idx.isValid())
            return;
        if (isTrash()) {
            // Na Lixeira, activated só restaura (nunca chama o lançador).
            restoreSelected();
        } else {
            openPath(pathOf(idx));
        }
    };
    connect(m_tree, &QTreeView::activated, this, activate);
    connect(m_icons, &QListView::activated, this, activate);
    connect(m_tree, &QWidget::customContextMenuRequested, this, &FileTab::showContextMenu);
    connect(m_icons, &QWidget::customContextMenuRequested, this, &FileTab::showContextMenu);
    connect(m_tree->selectionModel(), &QItemSelectionModel::selectionChanged, this,
            [this] { onSelectionChanged(); });

    // ----- atalhos (escopo: esta aba) -----
    auto sc = [this](const QKeySequence &ks, auto fn) {
        auto *s = new QShortcut(ks, this, fn);
        s->setContext(Qt::WidgetWithChildrenShortcut);
        return s;
    };
    sc(QKeySequence::Copy, [this] {
        if (isTrash())
            return;
        if (m_stack->currentWidget() == m_recentesPage)
            copyRecentPath();
        else
            copyToClipboard(false, selectedPaths());
    });
    sc(QKeySequence::Cut, [this] {
        if (!isTrash())
            copyToClipboard(true, selectedPaths());
    });
    sc(QKeySequence::Paste, [this] {
        if (!isTrash())
            paste();
    });
    m_deleteShortcut = sc(QKeySequence(Qt::Key_Delete),
                          [this] { trashSelected(selectedPaths()); });
    m_deleteShortcut->setObjectName(QStringLiteral("deleteShortcut"));
    m_shiftDeleteShortcut = sc(QKeySequence(Qt::SHIFT | Qt::Key_Delete),
                               [this] { deleteSelected(selectedPaths()); });
    m_shiftDeleteShortcut->setObjectName(QStringLiteral("shiftDeleteShortcut"));
    m_f2Shortcut = sc(QKeySequence(Qt::Key_F2),
                      [this] { renameCurrent(pathOf(currentView()->currentIndex())); });
    m_f2Shortcut->setObjectName(QStringLiteral("f2Shortcut"));

    m_realPath = startPath == HomeRoute ? QDir::homePath() : QDir::cleanPath(startPath);
    goTo(startPath);
}

FileTab::~FileTab()
{
    // As guardas de fechamento precisam rodar antes de QObject::~QObject:
    // em destroyed os sinais da aba já estão desconectados e o aviso de
    // temporário preservado não chegaria aos receptores.
    auto guards = std::move(m_shutdownGuards);
    m_shutdownGuards.clear();
    for (const auto &guard : guards)
        guard();
    // Não limpar: o finished do QProcess filho ainda pode chegar durante a
    // destruição e não deve sobrescrever o aviso com "cancelada".
    for (const QString &message : m_shutdownStatuses)
        emit statusMessage(message);
}

QAbstractItemView *FileTab::currentView() const
{
    return m_iconMode ? static_cast<QAbstractItemView *>(m_icons)
                      : static_cast<QAbstractItemView *>(m_tree);
}

QString FileTab::pathOf(const QModelIndex &proxyIndex) const
{
    if (isTrash())
        return m_trashModel->data(proxyIndex, TrashModel::IdRole).toString();
    if (proxyIndex.model() != m_proxy)
        return {};
    return m_model->filePath(m_proxy->mapToSource(proxyIndex));
}

QStringList FileTab::selectedPaths() const
{
    if (isTrash())
        return {};
    QStringList out;
    const auto sel = m_tree->selectionModel()->selectedIndexes();
    for (const QModelIndex &index : sel) {
        if (index.column() != 0 || index.model() != m_proxy)
            continue;
        if (!m_folderFilter.isEmpty() && m_tree->isRowHidden(index.row(), index.parent()))
            continue;
        const QString path = pathOf(index);
        if (!path.isEmpty())
            out << path;
    }
    return out;
}

// ---------- navegação ----------

void FileTab::updatePlacesSelection()
{
    if (isVirtualRoute()) {
        const QString group = isTrash() ? QStringLiteral("trash")
                                        : isRecentes() ? QStringLiteral("recentes")
                                                       : QStringLiteral("home");
        for (int i = 0; i < m_places->count(); ++i) {
            if (m_places->item(i)->data(PlaceGroupRole).toString() == group) {
                m_places->setCurrentItem(m_places->item(i));
                return;
            }
        }
        m_places->setCurrentItem(nullptr);
        m_places->clearSelection();
        return;
    }

    const QString current = QDir::cleanPath(m_path);
    const QStringList currentParts = current.split(QLatin1Char('/'), Qt::SkipEmptyParts);

    QListWidgetItem *best = nullptr;
    int bestLen = -1;
    for (int i = 0; i < m_places->count(); ++i) {
        QListWidgetItem *it = m_places->item(i);
        if (it->data(PlaceSectionRole).isValid())
            continue;
        const QString place = QDir::cleanPath(it->data(Qt::UserRole).toString());
        if (place == current) {
            m_places->setCurrentItem(it);
            return;
        }
        if (place == QStringLiteral("/"))
            continue;
        const QStringList parts = place.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        if (parts.size() > currentParts.size() || parts.size() <= bestLen)
            continue;
        bool matches = true;
        for (int s = 0; s < parts.size(); ++s) {
            if (parts.at(s) != currentParts.at(s)) {
                matches = false;
                break;
            }
        }
        if (matches) {
            best = it;
            bestLen = parts.size();
        }
    }

    if (best) {
        m_places->setCurrentItem(best);
        return;
    }
    m_places->setCurrentItem(nullptr);
    m_places->clearSelection();
}

bool FileTab::goTo(const QString &path, bool addHistory)
{
    const bool home = path == HomeRoute;
    const bool recentes = path == RecentesRoute;
    const bool trash = path == TrashRoute;
    const bool virtualRoute = home || recentes || trash;

    if (!virtualRoute) {
        const QFileInfo fi(path);
        if (!fi.isDir()) {
            emit statusMessage(tr("Pasta inválida: %1").arg(path));
            return false;
        }
        if (!fi.isReadable()) {
            emit statusMessage(tr("Sem permissão para abrir: %1").arg(path));
            return false;
        }
    }
    const QString abs = home ? HomeRoute
                             : (recentes ? RecentesRoute
                                         : (trash ? TrashRoute : QDir::cleanPath(QFileInfo(path).absoluteFilePath())));
    if (!virtualRoute)
        m_realPath = abs;

    if (addHistory) {
        if (m_histIdx >= 0 && m_history.value(m_histIdx) == abs) {
            updatePlacesSelection();
            return true;
        }
        m_history = m_history.mid(0, m_histIdx + 1);
        m_history << abs;
        m_histIdx = m_history.size() - 1;
    }

    setFolderFilter({});
    m_path = abs;
    setPreviewVisible(m_previewWanted);
    const auto enableFileShortcuts = [this](bool enabled) {
        if (m_deleteShortcut)
            m_deleteShortcut->setEnabled(enabled);
        if (m_shiftDeleteShortcut)
            m_shiftDeleteShortcut->setEnabled(enabled);
        if (m_f2Shortcut)
            m_f2Shortcut->setEnabled(enabled);
    };
    enableFileShortcuts(!virtualRoute);
    m_tree->clearSelection();
    if (home) {
        rebuildHome();
        m_stack->setCurrentWidget(m_homePage);
    } else if (recentes) {
        rebuildRecentes();
        m_stack->setCurrentWidget(m_recentesPage);
    } else if (trash) {
        m_trashModel->refresh();
        m_tree->setModel(m_trashModel);
        m_icons->setModel(m_trashModel);
        m_tree->setRootIndex(QModelIndex());
        m_icons->setRootIndex(QModelIndex());
        m_stack->setCurrentWidget(m_iconMode ? static_cast<QWidget *>(m_icons)
                                             : static_cast<QWidget *>(m_tree));
    } else {
        m_proxySourceModel = m_proxy;
        m_tree->setModel(m_proxy);
        m_icons->setModel(m_proxy);
        m_model->setRootPath(abs);
        const QModelIndex idx = m_proxy->mapFromSource(m_model->index(abs));
        m_tree->setRootIndex(idx);
        m_icons->setRootIndex(idx);
        QWidget *page = m_iconMode ? static_cast<QWidget *>(m_icons)
                                   : static_cast<QWidget *>(m_tree);
        m_stack->setCurrentWidget(page);
        startFolderTransition(page);
    }
    updatePreview();
    updatePlacesSelection();

    emit pathChanged(abs);
    emit titleChanged(home ? tr("Início")
                           : recentes ? tr("Recentes")
                                      : trash ? tr("Lixeira")
                                              : (abs == QLatin1String("/") ? QStringLiteral("/")
                                                                             : QFileInfo(path).fileName()));
    return true;
}

void FileTab::releaseFolderEffect()
{
    // QWidget::setGraphicsEffect(nullptr) destrói o efeito anterior; o QPointer
    // zera sozinho nesse caso. Sem widget dono, a destruição é nossa.
    if (!m_folderEffect)
        return;
    if (QWidget *owner = qobject_cast<QWidget *>(m_folderEffect->parent())) {
        if (owner->graphicsEffect() == m_folderEffect) {
            owner->setGraphicsEffect(nullptr);
            return;
        }
    }
    delete m_folderEffect;
    m_folderEffect = nullptr;
}

void FileTab::onFolderFadeFinished()
{
    releaseFolderEffect();
}

void FileTab::startFolderTransition(QWidget *page)
{
    if (!page)
        return;

    if (!PrismaMotion::enabled()) {
        // Sem animação: nada de efeito pendente, estado final imediato.
        if (m_folderFade)
            m_folderFade->stop();
        releaseFolderEffect();
        return;
    }

    // Efeito anterior sai antes de parar o animador: se stop() disparar
    // finished, onFolderFadeFinished não encontra nada para limpar.
    releaseFolderEffect();
    if (m_folderFade)
        m_folderFade->stop();

    if (!m_folderFade) {
        m_folderFade = new QPropertyAnimation(this);
        connect(m_folderFade, &QPropertyAnimation::finished, this,
                &FileTab::onFolderFadeFinished);
    }

    // Navegações rápidas só deixam o destino atual: o animador é reutilizado,
    // nunca empilhado.
    m_folderEffect = new QGraphicsOpacityEffect(page);
    page->setGraphicsEffect(m_folderEffect);
    m_folderFade->setTargetObject(m_folderEffect);
    m_folderFade->setPropertyName("opacity");
    m_folderFade->setDuration(PrismaStyle::durationFolder());
    m_folderFade->setStartValue(0.0);
    m_folderFade->setEndValue(1.0);
    m_folderFade->setEasingCurve(PrismaStyle::easingEnter());
    m_folderFade->start();
}

bool FileTab::blockHomeAction()
{
    if (!isVirtualRoute())
        return false;
    emit statusMessage(tr("Ação indisponível em %1")
                           .arg(isRecentes() ? tr("Recentes") : tr("Início")));
    return true;
}

void FileTab::setFolderFilter(const QString &text)
{
    const QString query = isVirtualRoute() ? QString() : text.trimmed();
    if (query == m_folderFilter)
        return;
    m_folderFilter = query;
    applyFolderFilter();
}

void FileTab::trackFolderFilterModel(ThumbnailProxy *proxy)
{
    const auto refresh = [this, proxy] {
        if (m_proxy == proxy && !m_folderFilter.isEmpty())
            applyFolderFilter();
    };
    connect(proxy, &QAbstractItemModel::rowsInserted, this, refresh, Qt::QueuedConnection);
    connect(proxy, &QAbstractItemModel::rowsRemoved, this, refresh, Qt::QueuedConnection);
    connect(proxy, &QAbstractItemModel::layoutChanged, this, refresh, Qt::QueuedConnection);
    connect(proxy, &QAbstractItemModel::modelReset, this, refresh, Qt::QueuedConnection);
    connect(proxy, &QAbstractItemModel::dataChanged, this,
            [refresh](const QModelIndex &, const QModelIndex &, const QList<int> &roles) {
                if (roles.isEmpty() || roles.contains(Qt::DisplayRole))
                    refresh();
            }, Qt::QueuedConnection);
}

void FileTab::applyFolderFilter()
{
    const QModelIndex root = m_tree->rootIndex();
    if (root.model() != m_proxy)
        return;
    {
        auto *selection = m_tree->selectionModel();
        const QSignalBlocker blocked(selection);
        for (int row = 0; row < m_proxy->rowCount(root); ++row) {
            const QModelIndex index = m_proxy->index(row, 0, root);
            const bool hidden = !m_folderFilter.isEmpty()
                && !index.data().toString().contains(m_folderFilter, Qt::CaseInsensitive);
            m_tree->setRowHidden(row, root, hidden);
            m_icons->setRowHidden(row, hidden);
            if (hidden && selection->isSelected(index))
                selection->select(index, QItemSelectionModel::Deselect | QItemSelectionModel::Rows);
            if (hidden && selection->currentIndex().row() == row &&
                selection->currentIndex().parent() == root)
                selection->clearCurrentIndex();
        }
    }
    onSelectionChanged();
}

void FileTab::refreshModel()
{
    auto *oldModel = m_model;
    auto *oldProxy = m_proxy;
    auto *oldTreeSelection = m_tree->selectionModel();
    auto *oldIconsSelection = m_icons->selectionModel();
    disconnect(oldTreeSelection, &QItemSelectionModel::selectionChanged, this, nullptr);
    const QSignalBlocker headerSignals(m_tree->header());

    auto *model = new QFileSystemModel(this);
    model->setReadOnly(false);
    model->setFilter(oldModel->filter());
    auto *proxy = new ThumbnailProxy(model, this);
    trackFolderFilterModel(proxy);
    model->setRootPath(currentDirectory());

    m_model = model;
    m_proxy = proxy;

    const QModelIndex rootIndex = m_proxy->mapFromSource(m_model->index(currentDirectory()));
    m_tree->setModel(m_proxy);
    m_icons->setModel(m_proxy);
    m_icons->setSelectionModel(m_tree->selectionModel());
    m_tree->setRootIndex(rootIndex);
    m_icons->setRootIndex(rootIndex);

    connect(m_tree->selectionModel(), &QItemSelectionModel::selectionChanged, this,
            [this] { onSelectionChanged(); });
    connect(m_model, &QFileSystemModel::directoryLoaded, this, [this](const QString &dir) {
        if (dir == currentDirectory() && selectedPaths().isEmpty())
            onSelectionChanged();
    });

    oldTreeSelection->deleteLater();
    if (oldIconsSelection != oldTreeSelection)
        oldIconsSelection->deleteLater();
    oldProxy->deleteLater();
    oldModel->deleteLater();

    applySort();
    if (m_folderFilter.isEmpty())
        onSelectionChanged();
    else
        applyFolderFilter();
}

void FileTab::setSort(int column, Qt::SortOrder order)
{
    if (column < 0 || column > 3)
        return;

    m_sortColumn = column;
    m_sortOrder = order;
    applySort();
    emit sortChanged(column, order);
}

void FileTab::applySort()
{
    // sortByColumn() atualiza o indicador do cabeçalho; bloquear esse sinal
    // evita que a reaplicação programática reentre em setSort().
    const QSignalBlocker blocked(m_tree->header());
    m_tree->sortByColumn(m_sortColumn, m_sortOrder);
}

void FileTab::back()
{
    if (canGoBack())
        goTo(m_history.at(--m_histIdx), false);
}

void FileTab::forward()
{
    if (canGoForward())
        goTo(m_history.at(++m_histIdx), false);
}

void FileTab::up()
{
    if (blockHomeAction())
        return;
    QDir d(m_path);
    if (d.cdUp())
        goTo(d.absolutePath());
}

void FileTab::openPath(const QString &path)
{
    const QFileInfo fi(path);
    if (fi.isDir()) {
        goTo(path);
        return;
    }

    bool opened = false;
    if (openUrlHook)
        opened = openUrlHook(QUrl::fromLocalFile(path));
    else
        opened = QDesktopServices::openUrl(QUrl::fromLocalFile(path));

    if (opened) {
        registerOpening(path);
    } else {
        emit statusMessage(tr("Falha ao abrir o arquivo"));
    }
}

void FileTab::registerOpening(const QString &path)
{
    if (m_recentesManager)
        m_recentesManager->add(path);
}

void FileTab::setFavorites(FavoritesModel *model)
{
    if (m_favorites == model)
        return;
    if (m_favorites)
        disconnect(m_favorites, &FavoritesModel::changed, this, &FileTab::rebuildPlaces);
    m_favorites = model;
    if (m_favorites)
        connect(m_favorites, &FavoritesModel::changed, this, &FileTab::rebuildPlaces);
    rebuildPlaces();
    rebuildHome();
}

void FileTab::setRecentesModel(RecentesModel *model)
{
    if (m_recentes == model)
        return;
    if (m_recentes) {
        disconnect(m_recentes, &RecentesModel::changed, this, &FileTab::rebuildRecentes);
    }
    m_recentes = model;
    if (m_recentes) {
        connect(m_recentes, &RecentesModel::changed, this, &FileTab::rebuildRecentes);
    }
    rebuildPlaces();
    rebuildRecentes();
}

void FileTab::setRecentesManager(RecentesManager *manager)
{
    if (m_recentesManager == manager)
        return;
    if (m_recentesManager) {
        disconnect(m_recentesManager, &RecentesManager::changed, this, &FileTab::rebuildRecentes);
    }
    m_recentesManager = manager;
    if (m_recentesManager) {
        connect(m_recentesManager, &RecentesManager::changed, this, &FileTab::rebuildRecentes);
    }
    rebuildPlaces();
    rebuildRecentes();
}

void FileTab::setTrashService(TrashService *service)
{
    m_trashService = service;
    m_trashModel->setService(service);
}

void FileTab::openRecentFile(const QString &path)
{
    const QFileInfo fi(path);
    if (!fi.exists()) {
        emit statusMessage(tr("Arquivo não encontrado: %1").arg(path));
        return;
    }
    if (fi.isDir()) {
        goTo(path);
        return;
    }
    bool opened = false;
    if (openUrlHook)
        opened = openUrlHook(QUrl::fromLocalFile(path));
    else
        opened = QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    if (opened)
        registerOpening(path);
    else
        emit statusMessage(tr("Falha ao abrir o arquivo"));
}
void FileTab::copyRecentPath()
{
    auto *item = m_recentesList->currentItem();
    if (!item)
        return;
    const QString path = item->data(Qt::UserRole).toString();
    if (!path.isEmpty()) {
        QClipboard *clipboard = QGuiApplication::clipboard();
        clipboard->setText(path);
    }
}

void FileTab::toggleFavoritesSection()
{
    m_favoritesCollapsed = !m_favoritesCollapsed;
    for (int i = 0; i < m_places->count(); ++i) {
        QListWidgetItem *it = m_places->item(i);
        if (it->data(PlaceGroupRole).toString() == QStringLiteral("favorites")
            && !it->data(PlaceSectionRole).isValid())
            it->setHidden(m_favoritesCollapsed);
    }
    updatePlacesSeparator();
}

void FileTab::updatePlacesSeparator()
{
    QListWidgetItem *separator = nullptr;
    bool visibleFavorites = false;
    for (int i = 0; i < m_places->count(); ++i) {
        QListWidgetItem *it = m_places->item(i);
        if (it->data(PlaceSectionRole).toString() == QStringLiteral("separator")) {
            separator = it;
            continue;
        }
        if (it->data(FavoriteIndexRole).isValid() && !it->isHidden())
            visibleFavorites = true;
    }
    if (separator)
        separator->setHidden(!visibleFavorites);
}

void FileTab::rebuildPlaces()
{
    const QSignalBlocker blocker(m_places);
    m_rebuilding = true;

    struct Entry { QIcon icon; QString label; QString path; };
    QVector<Entry> entries;
    for (int i = 0; i < m_places->count(); ++i) {
        QListWidgetItem *it = m_places->item(i);
        if (it->data(PlaceSectionRole).isValid() || it->data(FavoriteIndexRole).isValid())
            continue;
        const QString path = it->data(Qt::UserRole).toString();
        const QString group = it->data(PlaceGroupRole).toString();
        if (path.isEmpty() || path == HomeRoute || path == RecentesRoute
            || path == TrashRoute
            || group == QStringLiteral("home") || group == QStringLiteral("recentes")
            || group == QStringLiteral("trash"))
            continue;
        entries.append({it->icon(), it->text(), path});
    }

    m_places->clear();
    const auto addSection = [this](const QString &label, const QString &group) {
        auto *it = new QListWidgetItem(label, m_places);
        it->setData(PlaceSectionRole, QStringLiteral("section"));
        it->setData(PlaceGroupRole, group);
        it->setFlags(it->flags() & ~(Qt::ItemIsSelectable | Qt::ItemIsDragEnabled
                                     | Qt::ItemIsDropEnabled));
        if (group == QStringLiteral("favorites"))
            it->setFlags(it->flags() | Qt::ItemIsSelectable);
        return it;
    };
    const auto addControl = [this](const QString &label, const QString &group) {
        auto *it = new QListWidgetItem(label, m_places);
        it->setData(PlaceSectionRole, QStringLiteral("control"));
        it->setData(PlaceGroupRole, group);
        it->setFlags(it->flags() & ~(Qt::ItemIsSelectable | Qt::ItemIsDragEnabled
                                     | Qt::ItemIsDropEnabled));
        return it;
    };

    const bool compact = m_ui.preset == UiPreset::Compact;
    auto *home = new QListWidgetItem(
        QIcon::fromTheme(QStringLiteral("go-home"), QIcon::fromTheme(QStringLiteral("user-home"))),
        tr("Início"), m_places);
    home->setData(Qt::UserRole, HomeRoute);
    home->setData(PlaceGroupRole, QStringLiteral("home"));
    home->setFlags(home->flags() & ~(Qt::ItemIsDragEnabled | Qt::ItemIsDropEnabled));
    for (const Entry &entry : entries) {
        auto *it = new QListWidgetItem(entry.icon, entry.label, m_places);
        it->setData(Qt::UserRole, entry.path);
        it->setData(PlaceGroupRole, QStringLiteral("places"));
        it->setFlags(it->flags() & ~(Qt::ItemIsDragEnabled | Qt::ItemIsDropEnabled));
    }
    // Divisória visual entre os atalhos padrão e o bloco seguinte. É um item
    // inerte (sem foco, seleção ou arraste) e só aparece quando há favoritos
    // visíveis depois dela; caso contrário fica oculta.
    auto *separator = new QListWidgetItem(m_places);
    separator->setData(PlaceSectionRole, QStringLiteral("separator"));
    separator->setData(PlaceGroupRole, QStringLiteral("separator"));
    separator->setFlags(Qt::NoItemFlags);
    separator->setSizeHint(QSize(0, 7));
    if (compact) {
        const int total = m_favorites ? m_favorites->count() : 0;
        addSection(tr("★ Favoritos (%1)").arg(total), QStringLiteral("favorites"));
    }
    if (m_favorites) {
        const QVector<FavoritesModel::Favorite> favorites = m_favorites->items();
        for (int i = 0; i < favorites.size(); ++i) {
            const FavoritesModel::Favorite &favorite = favorites.at(i);
            const bool available = QDir(favorite.path).exists();
            auto *it = new QListWidgetItem(
                QIcon::fromTheme(available ? QStringLiteral("folder") : QStringLiteral("dialog-warning")),
                favorite.label, m_places);
            it->setData(Qt::UserRole, favorite.path);
            it->setData(FavoriteIndexRole, i);
            it->setData(PlaceGroupRole, compact ? QStringLiteral("favorites") : QStringLiteral("tab"));
            it->setToolTip(available ? favorite.path : tr("Caminho indisponível: %1").arg(favorite.path));
            it->setFlags(it->flags() | Qt::ItemIsDragEnabled | Qt::ItemIsDropEnabled);
        }
    }
    // Entrada Recentes com grupo próprio (visível nos três presets)
    auto *recentesItem = new QListWidgetItem(QIcon::fromTheme("document-open-recent"),
                                             tr("Recentes"), m_places);
    recentesItem->setData(Qt::UserRole, RecentesRoute);
    recentesItem->setData(PlaceGroupRole, QStringLiteral("recentes"));
    recentesItem->setFlags(recentesItem->flags() & ~(Qt::ItemIsDragEnabled
                                                     | Qt::ItemIsDropEnabled));
    auto *trashItem = new QListWidgetItem(QIcon::fromTheme(QStringLiteral("user-trash")),
                                          tr("Lixeira"), m_places);
    trashItem->setData(Qt::UserRole, TrashRoute);
    trashItem->setData(PlaceGroupRole, QStringLiteral("trash"));
    trashItem->setFlags(trashItem->flags() & ~(Qt::ItemIsDragEnabled
                                               | Qt::ItemIsDropEnabled));
    addControl(tr("Mais…"), QStringLiteral("control-more"));
    addSection(tr("Dispositivos"), QStringLiteral("devices"));
    addControl(tr("Personalizar…"), QStringLiteral("control-customize"));

    for (int i = 0; i < m_places->count(); ++i) {
        const QString group = m_places->item(i)->data(PlaceGroupRole).toString();
        bool hidden = false;
        switch (m_ui.preset) {
        case UiPreset::Compact:
            hidden = group == QStringLiteral("tab") || group == QStringLiteral("devices")
                  || group == QStringLiteral("control-customize")
                  || (m_favoritesCollapsed && group == QStringLiteral("favorites")
                      && !m_places->item(i)->data(PlaceSectionRole).isValid());
            break;
        case UiPreset::Balanced:
            hidden = group == QStringLiteral("devices")
                  || group == QStringLiteral("control-more")
                  || group == QStringLiteral("control-customize");
            break;
        case UiPreset::Advanced:
            hidden = group == QStringLiteral("control-more");
            break;
        }
        // Grupos "recentes" e "trash" nunca são ocultados: visíveis nos três presets
        if (group == QStringLiteral("recentes") || group == QStringLiteral("trash"))
            hidden = false;
        m_places->item(i)->setHidden(hidden);
    }
    updatePlacesSeparator();
    m_rebuilding = false;
    updatePlacesSelection();
}

void FileTab::rebuildHome()
{
    if (!m_homeLocations)
        return;

    const QSignalBlocker locationsBlocker(m_homeLocations);
    m_homeLocations->clear();
    QStringList paths = placesForTests;
    if (paths.isEmpty()) {
        const struct { QStandardPaths::StandardLocation loc; const char *name; const char *icon; } defs[] = {
            {QStandardPaths::HomeLocation, "Pasta pessoal", "user-home"},
            {QStandardPaths::DocumentsLocation, "Documentos", "folder-documents"},
            {QStandardPaths::DownloadLocation, "Downloads", "folder-download"},
            {QStandardPaths::PicturesLocation, "Imagens", "folder-pictures"},
            {QStandardPaths::MusicLocation, "Músicas", "folder-music"},
            {QStandardPaths::MoviesLocation, "Vídeos", "folder-videos"},
        };
        for (const auto &d : defs)
            paths << QStandardPaths::writableLocation(d.loc);
    }
    if (placesForTests.isEmpty())
        paths << QStringLiteral("/");
    for (const QString &path : paths) {
        if (path.isEmpty() || !QDir(path).exists())
            continue;
        const QString clean = QDir::cleanPath(path);
        QString label = clean == QDir::homePath() ? tr("Pasta pessoal") : QFileInfo(clean).fileName();
        QString icon = QStringLiteral("folder");
        if (placesForTests.isEmpty()) {
            if (clean == QDir::homePath()) {
                label = tr("Pasta pessoal");
                icon = QStringLiteral("user-home");
            } else if (path == QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)) {
                label = tr("Documentos");
                icon = QStringLiteral("folder-documents");
            } else if (path == QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)) {
                label = tr("Downloads");
                icon = QStringLiteral("folder-download");
            } else if (path == QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)) {
                label = tr("Imagens");
                icon = QStringLiteral("folder-pictures");
            } else if (path == QStandardPaths::writableLocation(QStandardPaths::MusicLocation)) {
                label = tr("Músicas");
                icon = QStringLiteral("folder-music");
            } else if (path == QStandardPaths::writableLocation(QStandardPaths::MoviesLocation)) {
                label = tr("Vídeos");
                icon = QStringLiteral("folder-videos");
            }
        }
        if (clean == QStringLiteral("/")) {
            label = tr("Raiz (/)");
            icon = QStringLiteral("drive-harddisk");
        }
        auto *it = new QListWidgetItem(QIcon::fromTheme(icon, QIcon::fromTheme("folder")),
                                       label, m_homeLocations);
        it->setData(Qt::UserRole, clean);
        it->setFlags(it->flags() & ~(Qt::ItemIsDragEnabled | Qt::ItemIsDropEnabled));
    }
}

void FileTab::clearRecentes()
{
    if (!m_recentesManager || m_recentesManager->count() == 0)
        return;
    const auto response = QMessageBox::question(this, tr("Limpar histórico de Recentes"),
        tr("Tem certeza que deseja limpar o histórico de Recentes?\nIsso remove apenas os registros, não os arquivos."),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (response == QMessageBox::Yes)
        m_recentesManager->clear();
}

void FileTab::rebuildRecentes()
{
    if (!m_recentesList || !m_recentes)
        return;

    const QSignalBlocker blocker(m_recentesList);
    m_recentesList->clear();
    m_homeRecentes->clear();

    for (const RecentEntry &entry : m_recentes->items()) {
        bool available = m_recentes->isAvailable(m_recentesList->count());

        // Nome e pasta na mesma linha: "nome · pasta"
        const QString folder = QFileInfo(entry.path).dir().dirName();
        const QString displayName = entry.folder.isEmpty() ? QFileInfo(entry.path).fileName()
            : QStringLiteral("%1 · %2").arg(QFileInfo(entry.path).fileName(), folder);

        auto *it = new QListWidgetItem(QIcon::fromTheme("document-open-recent"),
                                       displayName, m_recentesList);
        it->setData(Qt::UserRole, entry.path);
        it->setToolTip(entry.path);
        if (!available) {
            QFont font = it->font();
            font.setStrikeOut(true);
            it->setFont(font);
            // Cor derivada da paleta ativa: texto desabilitado
            it->setForeground(m_recentesList->palette().color(QPalette::Disabled, QPalette::Text));
            it->setText(QStringLiteral("%1 (%2)").arg(displayName, tr("indisponível")));
        }
        if (m_homeRecentes->count() < 5) {
            auto *homeItem = it->clone();
            const QString age = recentAge(entry.openedAt);
            const QString dir = QFileInfo(entry.path).absolutePath();
            const QString home = QDir::homePath();
            homeItem->setData(RecentPathCaptionRole,
                dir.startsWith(home + QLatin1Char('/')) ? QStringLiteral("~") + dir.mid(home.size()) : dir);
            homeItem->setData(RecentTimeRole, age);
            if (available && !age.isEmpty())
                homeItem->setText(tr("%1  ·  %2").arg(displayName, age));
            m_homeRecentes->addItem(homeItem);
        }
    }

    m_clearRecentesButton->setEnabled(m_recentes->count() > 0);
    m_homeClearRecentes->setEnabled(m_recentesManager && m_recentes->count() > 0);
}

void FileTab::addFavoriteViaDialog()
{
    if (!m_favorites) {
        emit statusMessage(tr("Favoritos indisponíveis"));
        return;
    }
    const QString chosen = fixPathDialogHook
        ? fixPathDialogHook(QString())
        : QFileDialog::getExistingDirectory(this, tr("Adicionar favorito"), currentDirectory());
    if (chosen.isEmpty())
        return;
    if (!m_favorites->add(chosen)) {
        const QString clean = QDir::cleanPath(chosen);
        bool duplicate = false;
        for (const FavoritesModel::Favorite &favorite : m_favorites->items()) {
            if (favorite.path == clean) {
                duplicate = true;
                break;
            }
        }
        emit statusMessage(duplicate ? tr("Caminho já está nos favoritos")
                                     : tr("Não foi possível adicionar o favorito"));
    }
}

void FileTab::applyFavoriteOrder()
{
    if (m_rebuilding || !m_favorites)
        return;
    QVector<int> order;
    for (int i = 0; i < m_places->count(); ++i) {
        const QVariant index = m_places->item(i)->data(FavoriteIndexRole);
        if (index.isValid())
            order.append(index.toInt());
    }
    if (!order.isEmpty())
        m_favorites->reorder(order);
}

void FileTab::applyUiPreferences(const UiPreferences &prefs)
{
    m_ui = prefs;
    rebuildPlaces();

    const int treeSide = qMax(8, prefs.iconSize / 2);
    m_treeIconBase = QSize(treeSide, treeSide);
    m_gridIconBase = QSize(prefs.iconSize, prefs.iconSize);
    setGridLegends(prefs.gridSize, prefs.gridDate);

    for (int col = 0; col <= 3; ++col)
        m_tree->header()->setSectionHidden(col,
            !prefs.columns.contains(QString::number(col)));

    const int densityHeight = prefs.density == 0 ? 24 : (prefs.density == 2 ? 38 : 32);
    const int rowHeight = qMax(densityHeight, QFontMetrics(m_tree->font()).height() + 8);
    m_densityDelegate->setHeight(rowHeight);
    m_places->setSpacing(prefs.density == 0 ? 0 : (prefs.density == 2 ? 4 : 2));
    setPreviewVisible(prefs.preview);
    updatePlacesSelection();
}

void FileTab::setIconMode(bool icons)
{
    m_iconMode = icons;
    // Lixeira também usa as duas visões; apenas Início/Recentes têm páginas próprias.
    if (!isVirtualRoute() || isTrash())
        m_stack->setCurrentWidget(icons ? static_cast<QWidget *>(m_icons) : static_cast<QWidget *>(m_tree));
}

void FileTab::setZoom(int percent)
{
    m_zoom = qBound(50, percent, 200);
    const int treeSide = qMax(8, m_treeIconBase.width() * m_zoom / 100);
    const int gridSide = qMax(16, m_gridIconBase.width() * m_zoom / 100);
    m_icons->setIconSize(QSize(gridSide, gridSide));
    updateGridCell();
    m_tree->setIconSize(QSize(treeSide, treeSide));
    emit zoomChanged(m_zoom);
}

void FileTab::updateGridCell()
{
    const int cell = qMax(96, m_gridIconBase.width() * m_zoom / 100 + 32);
    const int legendLines = (m_gridSizeLegend ? 1 : 0) + (m_gridDateLegend ? 1 : 0);
    const int legendHeight = legendLines * QFontMetrics(m_icons->font()).height();
    int width = cell;
    if (m_icons->isVisible()) {
        // Reserva espaço para a barra vertical mesmo antes de a lista carregar.
        const int scrollWidth = m_icons->style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, m_icons);
        const int available = m_icons->maximumViewportSize().width() - scrollWidth;
        width = qBound(1, available, cell);
    }
    const QSize size(width, cell + legendHeight);
    if (m_icons->gridSize() != size)
        m_icons->setGridSize(size);
}

void FileTab::setGridLegends(bool size, bool date)
{
    m_gridSizeLegend = size;
    m_gridDateLegend = date;
    m_gridLegendDelegate->setLegends(size, date);
    setZoom(m_zoom);
    // A altura da célula pode não mudar (ex.: true/false → false/true),
    // mas o texto da legenda muda: garanta o repaint do viewport.
    m_icons->viewport()->update();
}

void FileTab::setPreviewVisible(bool visible)
{
    m_previewWanted = visible;
    m_previewPanel->setVisible(visible && !isVirtualRoute());
    updatePreview();
}

void FileTab::setShowHidden(bool show)
{
    QDir::Filters f = QDir::AllEntries | QDir::NoDotAndDotDot | QDir::AllDirs;
    if (show)
        f |= QDir::Hidden;
    m_model->setFilter(f);
}

void FileTab::setViewActions(QAction *list, QAction *grid, QAction *preview, QAction *hidden,
                             QAction *zoomIn, QAction *zoomOut, QAction *zoomReset)
{
    m_listAct = list;
    m_iconsAct = grid;
    m_previewAct = preview;
    m_hiddenAct = hidden;
    m_zoomInAct = zoomIn;
    m_zoomOutAct = zoomOut;
    m_zoomResetAct = zoomReset;
}

// ---------- seleção / pré-visualização ----------

void FileTab::onSelectionChanged()
{
    const QModelIndex root = m_tree->rootIndex();
    if (m_tree->model() != m_proxy || (root.isValid() && root.model() != m_proxy))
        return;
    updatePreview();
    const QStringList sel = selectedPaths();
    if (sel.isEmpty()) {
        const int total = m_proxy->rowCount(root);
        int visible = total;
        if (!m_folderFilter.isEmpty()) {
            for (int row = 0; row < total; ++row)
                visible -= m_tree->isRowHidden(row, root);
        }
        emit statusMessage(tr("%1 itens").arg(visible));
        return;
    }
    qint64 total = 0;
    bool hasFile = false;
    for (const QString &path : sel) {
        const QFileInfo info(path);
        if (info.isFile()) {
            hasFile = true;
            total += info.size();
        }
    }
    QString message = sel.size() == 1 ? tr("1 item selecionado") : tr("%1 itens selecionados").arg(sel.size());
    if (hasFile)
        message += QStringLiteral(" — ") + QLocale().formattedDataSize(total);
    emit statusMessage(message);
}

void FileTab::updatePreview()
{
    if (!m_previewPanel->isVisible())
        return;

    const QStringList sel = selectedPaths();
    if (sel.size() != 1) {
        m_previewImage->clear();
        m_previewInfo->setText(sel.isEmpty() ? tr("Nenhum item selecionado")
                                             : tr("%1 itens selecionados").arg(sel.size()));
        return;
    }

    const QFileInfo fi(sel.first());
    const QMimeType mt = QMimeDatabase().mimeTypeForFile(fi);
    QString info = fi.fileName() + QLatin1Char('\n') + mt.comment();
    if (fi.isFile())
        info += QLatin1Char('\n') + QLocale().formattedDataSize(fi.size());
    info += QLatin1Char('\n') + QLocale().toString(fi.lastModified(), QLocale::ShortFormat);

    bool shown = false;
    if (fi.isFile() && mt.name().startsWith(QLatin1String("image/")) && fi.size() < 64LL * 1024 * 1024) {
        QImageReader r(fi.absoluteFilePath());
        r.setAutoTransform(true);
        QSize s = r.size();
        if (s.isValid()) {
            info += QStringLiteral("\n%1 × %2 px").arg(s.width()).arg(s.height());
            const int side = qMax(160, m_previewPanel->width() - 24);
            s.scale(side, side, Qt::KeepAspectRatio);
            r.setScaledSize(s);
        }
        const QImage img = r.read();
        if (!img.isNull()) {
            m_previewImage->setPixmap(QPixmap::fromImage(img));
            shown = true;
        }
    }
    if (!shown) {
        const QIcon ic = fi.isDir() ? QIcon::fromTheme("folder")
                                    : QIcon::fromTheme(mt.iconName(), QIcon::fromTheme(mt.genericIconName()));
        m_previewImage->setPixmap(ic.pixmap(96, 96));
    }
    m_previewInfo->setText(info);
}

// ---------- menu de contexto ----------

void FileTab::showContextMenu(const QPoint &pos)
{
    QAbstractItemView *v = currentView();
    const QModelIndex idx = v->indexAt(pos);
    if (idx.isValid()) {
        if (!v->selectionModel()->isSelected(idx)) {
            v->clearSelection();
            v->setCurrentIndex(idx.siblingAtColumn(0));
        }
    } else {
        v->clearSelection();
    }

    const QStringList sel = selectedPaths();
    const bool one = sel.size() == 1;
    const bool oneDir = one && QFileInfo(sel.first()).isDir();
    const QString first = sel.value(0);

    QMenu menu(this);
    menu.setObjectName(QStringLiteral("fileContextMenu"));
    menu.setStyleSheet(QStringLiteral(
        "QMenu#fileContextMenu { background: palette(button); border: 1px solid palette(mid); padding: 5px; }"
        "QMenu#fileContextMenu::item { background: transparent; border-radius: 6px; padding: 7px 22px; }"
        "QMenu#fileContextMenu::item:selected { background: palette(alternate-base); color: palette(text); }"
        "QMenu#fileContextMenu::separator { background: palette(mid); height: 1px; margin: 3px 2px; }"));
    const auto label = [this](const QString &text, const QString &shortcut = QString()) {
        return menuLabel(text, shortcut);
    };

    // ----- rota da Lixeira: apenas Restaurar -----
    if (isTrash()) {
        if (!sel.isEmpty()) {
            const QString first = sel.first();
            menu.addAction(QIcon::fromTheme("edit-undo"),
                           label(tr("Restaurar")), this, [this, first] { restoreSelected(); });
        }
        if (contextMenuHook)
            contextMenuHook(&menu, sel);
        menu.exec(v->viewport()->mapToGlobal(pos));
        return;
    }

    const auto addPaste = [this, &menu, &label] {
        QAction *act = menu.addAction(QIcon::fromTheme("edit-paste"), label(tr("Colar")), this,
                                      [this] { paste(); });
        act->setObjectName(QStringLiteral("pasteAction"));
        act->setData(m_path);
        const QMimeData *md = QGuiApplication::clipboard()->mimeData();
        act->setEnabled(md && md->hasUrls());
    };
    const auto addFavoritePin = [this, &menu, &label](const QString &path) {
        if (!m_favorites || path.isEmpty() || path == QStringLiteral("/"))
            return;
        const QString clean = QDir::cleanPath(path);
        bool already = false;
        for (const FavoritesModel::Favorite &favorite : m_favorites->items()) {
            if (favorite.path == clean) {
                already = true;
                break;
            }
        }
        QAction *act = menu.addAction(QIcon::fromTheme(QStringLiteral("star")),
                                      label(tr("★ Fixar nos favoritos")), this, [this, clean] {
            if (m_favorites->add(clean))
                emit statusMessage(tr("Favorito fixado"));
        });
        act->setObjectName(QStringLiteral("favoritePinAction"));
        act->setEnabled(!already);
    };

    if (sel.isEmpty()) {
        menu.addAction(QIcon::fromTheme("folder-new"), label(tr("Nova pasta…")), this, [this] { newFolder(); });
        addNewMenu(&menu);
        menu.addSeparator();
        addPaste();
        menu.addSeparator();
        QAction *refresh = menu.addAction(QIcon::fromTheme("view-refresh"), label(tr("Atualizar")),
                                          this, [this] { refreshModel(); });
        refresh->setObjectName(QStringLiteral("refreshAction"));
        QMenu *view = menu.addMenu(label(tr("Exibir")));
        addViewMenu(view);
        menu.addAction(label(tr("Abrir terminal aqui")), this, [this] { openTerminal(m_path); });
        menu.addAction(label(tr("Propriedades da pasta")), this, [this] { showProperties(m_path); });
        addFavoritePin(m_path);
    } else if (one) {
        menu.addAction(label(tr("Abrir"), QStringLiteral("Enter")), this, [this, first] { openPath(first); });
        if (oneDir) {
            menu.addAction(label(tr("Abrir em nova aba")), this, [this, first] { emit openInNewTab(first); });
            menu.addAction(label(tr("Abrir terminal nesta pasta")), this, [this, first] { openTerminal(first); });
        } else {
            QMenu *openWith = menu.addMenu(QIcon::fromTheme("applications-accessories"), label(tr("Abrir com…")));
            addOpenWithMenu(openWith, first);
        }
        menu.addSeparator();
        menu.addAction(QIcon::fromTheme("edit-copy"), label(tr("Copiar"), QStringLiteral("Ctrl+C")),
                       this, [this, sel] { copyToClipboard(false, sel); });
        menu.addAction(QIcon::fromTheme("edit-cut"), label(tr("Recortar"), QStringLiteral("Ctrl+X")),
                       this, [this, sel] { copyToClipboard(true, sel); });
        menu.addAction(label(tr("Copiar caminho")), this, [this, first] { copyPathsToClipboard(QStringList{first}); });
        addPaste();
        addNewMenu(&menu);
        menu.addSeparator();
        menu.addAction(QIcon::fromTheme("archive-insert"), label(tr("Compactar…")), this, [this, sel] { compress(sel); });
        if (oneDir) {
            addFavoritePin(first);
        } else if (!archiveSuffix(first).isEmpty()) {
            menu.addAction(QIcon::fromTheme("archive-extract"), label(tr("Extrair aqui")), this, [this, first] { extract(first, false); });
            menu.addAction(label(tr("Extrair em pasta própria")), this, [this, first] { extract(first, true); });
        }
        menu.addAction(label(tr("Renomear"), QStringLiteral("F2")), this, [this, first] { renameCurrent(first); });
        menu.addSeparator();
        menu.addAction(QIcon::fromTheme("user-trash"), label(tr("Mover para a lixeira"), QStringLiteral("Del")),
                       this, [this, sel] { trashSelected(sel); });
        menu.addAction(QIcon::fromTheme("edit-delete"), label(tr("Excluir permanentemente")),
                       this, [this, sel] { deleteSelected(sel); });
        menu.addAction(label(tr("Propriedades"), QStringLiteral("Alt+Enter")), this, [this, first] { showProperties(first); });
    } else {
        menu.addAction(QIcon::fromTheme("edit-copy"), label(tr("Copiar")), this, [this, sel] { copyToClipboard(false, sel); });
        menu.addAction(QIcon::fromTheme("edit-cut"), label(tr("Recortar")), this, [this, sel] { copyToClipboard(true, sel); });
        menu.addAction(label(tr("Copiar caminhos")), this, [this, sel] { copyPathsToClipboard(sel); });
        addPaste();
        menu.addSeparator();
        menu.addAction(QIcon::fromTheme("archive-insert"), label(tr("Compactar…")), this, [this, sel] { compress(sel); });
        menu.addAction(QIcon::fromTheme("user-trash"), label(tr("Mover para a lixeira")), this, [this, sel] { trashSelected(sel); });
        menu.addAction(QIcon::fromTheme("edit-delete"), label(tr("Excluir permanentemente")), this, [this, sel] { deleteSelected(sel); });
        menu.addSeparator();
        addNewMenu(&menu);
    }

    if (m_ui.preset == UiPreset::Compact)
        compactMenuSeparators(&menu);
    PrismaMenu::apply(&menu);
    if (contextMenuHook)
        contextMenuHook(&menu, sel);
    menu.exec(v->viewport()->mapToGlobal(pos));
}

void FileTab::showPlacesContextMenu(const QPoint &pos, QListWidgetItem *target)
{
    QMenu menu(this);
    QAction *add = menu.addAction(tr("Adicionar pasta aos favoritos…"), this,
                                  [this] { addFavoriteViaDialog(); });
    add->setObjectName(QStringLiteral("favoriteAddAction"));
    appendFavoriteActions(&menu, target);
    PrismaMenu::apply(&menu);
    if (placesMenuHook)
        placesMenuHook(&menu, target && target->data(FavoriteIndexRole).isValid()
                                  ? target->data(FavoriteIndexRole).toInt() : -1);
    menu.exec(m_places->viewport()->mapToGlobal(pos));
}

void FileTab::appendFavoriteActions(QMenu *menu, QListWidgetItem *item)
{
    if (!menu || !item || !item->data(FavoriteIndexRole).isValid() || !m_favorites)
        return;
    const int index = item->data(FavoriteIndexRole).toInt();
    if (index < 0 || index >= m_favorites->count())
        return;
    const QString path = item->data(Qt::UserRole).toString();
    const bool available = QDir(path).exists();
    m_places->setCurrentItem(item);

    const auto add = [menu](const QString &text, const QString &name, bool enabled,
                            const std::function<void()> &fn) {
        QAction *action = menu->addAction(text, fn);
        action->setObjectName(name);
        action->setEnabled(enabled);
        return action;
    };
    add(tr("Abrir"), QStringLiteral("favoriteOpenAction"), available,
        [this, path] { goTo(path); });
    add(tr("Abrir em nova aba"), QStringLiteral("favoriteOpenNewTabAction"), available,
        [this, path] { emit openInNewTab(path); });
    add(tr("Mover para cima"), QStringLiteral("favoriteMoveUpAction"), index > 0,
        [this, index] { m_favorites->move(index, index - 1); });
    add(tr("Mover para baixo"), QStringLiteral("favoriteMoveDownAction"),
        index + 1 < m_favorites->count(), [this, index] { m_favorites->move(index, index + 1); });
    add(tr("Corrigir caminho…"), QStringLiteral("favoriteFixAction"), true, [this, index, path] {
        const QString chosen = fixPathDialogHook ? fixPathDialogHook(path)
            : QFileDialog::getExistingDirectory(this, tr("Corrigir caminho"), path);
        if (chosen.isEmpty())
            return;
        if (!m_favorites->setPath(index, chosen)) {
            const QString clean = QDir::cleanPath(chosen);
            bool duplicate = false;
            for (const FavoritesModel::Favorite &favorite : m_favorites->items()) {
                if (favorite.path == clean) {
                    duplicate = true;
                    break;
                }
            }
            emit statusMessage(duplicate ? tr("Caminho já está nos favoritos")
                                         : tr("Não foi possível corrigir o favorito"));
        }
    });
    add(tr("Remover favorito"), QStringLiteral("favoriteRemoveAction"), true, [this, index] {
        if (m_favorites->remove(index))
            emit statusMessage(tr("Favorito removido"));
    });
}

void FileTab::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    m_places->setMinimumWidth(event->size().width() < 380 ? 168 : 190);
}

bool FileTab::eventFilter(QObject *obj, QEvent *event)
{
    if (obj == m_icons && (event->type() == QEvent::Resize || event->type() == QEvent::Show))
        updateGridCell();
    if ((obj == m_recentesList || obj == m_homeRecentes) && event->type() == QEvent::PaletteChange) {
        auto *list = static_cast<QListWidget *>(obj);
        // Atualiza só a cor dos itens indisponíveis: não reconstrói a lista,
        // preservando seleção e posição de rolagem.
        const QColor disabledColor = list->palette().color(QPalette::Disabled, QPalette::Text);
        for (int i = 0; i < list->count(); ++i) {
            QListWidgetItem *it = list->item(i);
            if (it->font().strikeOut())
                it->setForeground(disabledColor);
        }
        return false;
    }
    if (obj == m_homePage && event->type() == QEvent::Resize) {
        const bool wide = m_homePage->width() >= 330;
        m_homePage->layout()->setContentsMargins(wide ? 20 : 8, 16, wide ? 20 : 8, 16);
        m_homeClearRecentes->setToolButtonStyle(wide ? Qt::ToolButtonTextOnly : Qt::ToolButtonIconOnly);
    }
    if (obj == m_homeLocations && (event->type() == QEvent::Resize || event->type() == QEvent::Show)) {
        const int fullWidth = m_homeLocations->maximumViewportSize().width();
        const int scroll = style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, m_homeLocations);
        const QSize grid(qBound(56, fullWidth - scroll, 132), 78);
        if (m_homeLocations->gridSize() != grid)
            m_homeLocations->setGridSize(grid);
        m_homeLocations->setMaximumHeight(fullWidth >= grid.width() * m_homeLocations->count() ? 82 : 160);
    }
    if (obj == m_homeLocations && event->type() == QEvent::KeyPress) {
        auto *key = static_cast<QKeyEvent *>(event);
        QListWidgetItem *current = m_homeLocations->currentItem();
        if (current && (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)) {
            goTo(current->data(Qt::UserRole).toString());
            return true;
        }
    }
    if (obj == m_places && event->type() == QEvent::KeyPress) {
        auto *key = static_cast<QKeyEvent *>(event);
        QListWidgetItem *current = m_places->currentItem();
        const bool favoritesHeader = current
            && current->data(PlaceSectionRole).toString() == QStringLiteral("section")
            && current->data(PlaceGroupRole).toString() == QStringLiteral("favorites");
        if (favoritesHeader && (key->key() == Qt::Key_Space || key->key() == Qt::Key_Return
                                || key->key() == Qt::Key_Enter)) {
            toggleFavoritesSection();
            return true;
        }
        const bool contextKey = key->key() == Qt::Key_Menu
            || (key->key() == Qt::Key_F10 && (key->modifiers() & Qt::ShiftModifier));
        if (contextKey) {
            if (current) {
                showPlacesContextMenu(m_places->visualItemRect(current).center(), current);
            } else {
                // Sem item corrente o centro só posiciona o menu: um favorito
                // sob ele não vira alvo das ações de item.
                showPlacesContextMenu(m_places->viewport()->rect().center(), nullptr);
            }
            return true;
        }
        if (current && current->data(Qt::UserRole).toString() == HomeRoute
            && (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)) {
            goTo(HomeRoute);
            return true;
        }
        if (current && current->data(FavoriteIndexRole).isValid()
            && (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)) {
            const QString path = current->data(Qt::UserRole).toString();
            if (!QDir(path).exists()) {
                emit statusMessage(
                    tr("Caminho indisponível: use Corrigir caminho no menu da lateral"));
            } else {
                goTo(path);
            }
            return true;
        }
        if (key->modifiers() & Qt::AltModifier && m_favorites && m_places->currentItem()
            && m_places->currentItem()->data(FavoriteIndexRole).isValid()) {
            int delta = 0;
            if (key->key() == Qt::Key_Up)
                delta = -1;
            else if (key->key() == Qt::Key_Down)
                delta = 1;
            if (delta != 0) {
                const int index = m_places->currentItem()->data(FavoriteIndexRole).toInt();
                const int target = index + delta;
                if (index >= 0 && target >= 0 && target < m_favorites->count()
                    && m_favorites->move(index, target)) {
                    for (int i = 0; i < m_places->count(); ++i) {
                        const QVariant favoriteIndex = m_places->item(i)->data(FavoriteIndexRole);
                        if (favoriteIndex.isValid() && favoriteIndex.toInt() == target) {
                            m_places->setCurrentItem(m_places->item(i));
                            break;
                        }
                    }
                    return true;
                }
            }
        }
    }
    return QWidget::eventFilter(obj, event);
}

void FileTab::addNewMenu(QMenu *menu)
{
    populateNewMenu(menu->addMenu(QIcon::fromTheme("document-new"), tr("Novo")));
}

void FileTab::populateNewMenu(QMenu *nw)
{
    nw->addAction(QIcon::fromTheme("folder-new"), tr("Pasta…"), this, [this] { newFolder(); });
    nw->addAction(tr("Arquivo vazio…"), this, [this] { newFile("arquivo"); });
    nw->addAction(tr("Texto (.txt)"), this, [this] { newFile("novo.txt"); });
    nw->addAction(tr("Markdown (.md)"), this, [this] { newFile("novo.md", "# Título\n"); });
    nw->addSeparator();

    QMenu *code = nw->addMenu(tr("Código e dados"));
    code->addAction(tr("HTML (.html)"), this, [this] {
        newFile("index.html", "<!DOCTYPE html>\n<html lang=\"pt-BR\">\n<head>\n  <meta charset=\"utf-8\">\n"
                              "  <title></title>\n</head>\n<body>\n\n</body>\n</html>\n");
    });
    code->addAction(tr("JSON (.json)"), this, [this] { newFile("dados.json", "{}\n"); });
    code->addAction(tr("Script shell (.sh)"), this,
                    [this] { newFile("script.sh", "#!/usr/bin/env bash\nset -euo pipefail\n\n", true); });
    code->addAction(tr("Script Python (.py)"), this,
                    [this] { newFile("script.py", "#!/usr/bin/env python3\n\n"); });

    const QString tplDir = templatesDirForTests.isEmpty()
                               ? QStandardPaths::writableLocation(QStandardPaths::TemplatesLocation)
                               : templatesDirForTests;
    const auto tpls = QDir(tplDir).entryInfoList(QDir::Files | QDir::NoDotAndDotDot, QDir::Name);
    if (!tpls.isEmpty()) {
        nw->addSeparator();
        QMenu *tm = nw->addMenu(tr("Modelos"));
        for (const QFileInfo &t : tpls) {
            const QString p = t.absoluteFilePath();
            tm->addAction(t.fileName(), this, [this, p] { newFromTemplate(p); });
        }
    }
}

void FileTab::addViewMenu(QMenu *menu)
{
    if (m_listAct)
        menu->addAction(m_listAct);
    if (m_iconsAct)
        menu->addAction(m_iconsAct);

    menu->addSeparator();
    if (m_previewAct)
        menu->addAction(m_previewAct);
    if (m_hiddenAct)
        menu->addAction(m_hiddenAct);

    menu->addSeparator();
    if (m_zoomInAct)
        menu->addAction(m_zoomInAct);
    if (m_zoomOutAct)
        menu->addAction(m_zoomOutAct);
    if (m_zoomResetAct)
        menu->addAction(m_zoomResetAct);
}

void FileTab::addOpenWithMenu(QMenu *menu, const QString &path)
{
    if (!menu)
        return;

    const QPointer<QMenu> popup = menu;
    QAction *chooser = menu->addAction(tr("Escolher executável…"), this, [this, path] {
        const QString program = executableChooserHook ? executableChooserHook()
                                                      : QFileDialog::getOpenFileName(
                                                            this, tr("Escolher executável…"), m_path);
        if (!program.isEmpty())
            launchProgram(program, QStringList{ path }, QString(), true, path);
    });

    const auto fill = [this, popup, chooser, path](const QStringList &ids) {
        if (!popup)
            return;
        QStringList seen;
        bool added = false;
        for (const QString &id : ids) {
            const QString clean = id.trimmed();
            if (clean.isEmpty() || seen.contains(clean))
                continue;
            seen << clean;
            const QString desktop = desktopFileForId(clean);
            auto *entry = new QAction(desktopAppName(desktop, clean), popup.data());
            popup->insertAction(chooser, entry);
            connect(entry, &QAction::triggered, popup.data(), [this, desktop, path] {
                openWithDesktop(desktop, path);
            });
            added = true;
        }
        if (added)
            popup->insertSeparator(chooser);
    };

    if (mimeQueryForTestsSet) {
        fill(mimeIdsForTests);
        return;
    }

    const QString mime = QMimeDatabase().mimeTypeForFile(QFileInfo(path)).name();
    if (mime.isEmpty())
        return;

    struct QueryState {
        int remaining = 2;
        bool done = false;
        QString defaultId;
        QStringList gioIds;
    };
    auto state = std::make_shared<QueryState>();
    auto defaultDone = std::make_shared<bool>(false);
    auto gioDone = std::make_shared<bool>(false);

    const auto oneDone = [state, fill] {
        if (state->done || --state->remaining > 0)
            return;
        state->done = true;
        QStringList ids;
        if (!state->defaultId.isEmpty())
            ids << state->defaultId;
        ids << state->gioIds;
        fill(ids);
    };

    auto *xdg = new QProcess(this);
    const QPointer<QProcess> xdgGuard = xdg;
    connect(xdg, &QProcess::finished, this,
            [xdgGuard, state, defaultDone, oneDone](int, QProcess::ExitStatus) {
                if (!*defaultDone) {
                    *defaultDone = true;
                    const QString out = QString::fromUtf8(xdgGuard ? xdgGuard->readAllStandardOutput()
                                                                   : QByteArray());
                    state->defaultId = out.trimmed().section(QLatin1Char('\n'), 0, 0).trimmed();
                    oneDone();
                }
                if (xdgGuard)
                    xdgGuard->deleteLater();
            });
    connect(xdg, &QProcess::errorOccurred, this,
            [xdgGuard, defaultDone, oneDone](QProcess::ProcessError) {
                if (!*defaultDone) {
                    *defaultDone = true;
                    oneDone();
                }
                if (xdgGuard)
                    xdgGuard->deleteLater();
            });
    xdg->start(QStringLiteral("xdg-mime"),
               {QStringLiteral("query"), QStringLiteral("default"), mime});

    auto *gio = new QProcess(this);
    const QPointer<QProcess> gioGuard = gio;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("LC_ALL"), QStringLiteral("C"));
    gio->setProcessEnvironment(env);
    connect(gio, &QProcess::finished, this,
            [gioGuard, state, gioDone, oneDone](int, QProcess::ExitStatus) {
                if (!*gioDone) {
                    *gioDone = true;
                    const QByteArray out = gioGuard ? gioGuard->readAllStandardOutput() : QByteArray();
                    state->gioIds = gioRegisteredApps(out);
                    oneDone();
                }
                if (gioGuard)
                    gioGuard->deleteLater();
            });
    connect(gio, &QProcess::errorOccurred, this,
            [gioGuard, gioDone, oneDone](QProcess::ProcessError) {
                if (!*gioDone) {
                    *gioDone = true;
                    oneDone();
                }
                if (gioGuard)
                    gioGuard->deleteLater();
            });
    gio->start(QStringLiteral("gio"), {QStringLiteral("mime"), mime});
}

void FileTab::openWithDesktop(const QString &desktop, const QString &path)
{
    if (desktop.isEmpty() || path.isEmpty()) {
        emit statusMessage(tr("Aplicativo não encontrado"));
        return;
    }
    if (gioLaunchHook) {
        if (gioLaunchHook(QStringList{QStringLiteral("launch"), desktop, path}) == 0)
            registerOpening(path);
        else
            emit statusMessage(tr("Falha ao abrir o arquivo"));
        return;
    }
    launchProgram(QStringLiteral("gio"), QStringList{QStringLiteral("launch"), desktop, path},
                  QString(), false, path);
}

void FileTab::launchProgram(const QString &program, const QStringList &args, const QString &cwd,
                            bool detached, const QString &registerPath)
{
    if (program.isEmpty())
        return;

    if (launchHook) {
        if (!launchHook(program, args, cwd))
            emit statusMessage(tr("Falha ao abrir o arquivo"));
        else if (!registerPath.isEmpty())
            registerOpening(registerPath);
        return;
    }

    if (detached) {
        if (!QProcess::startDetached(program, args, cwd))
            emit statusMessage(tr("Falha ao abrir o arquivo"));
        else if (!registerPath.isEmpty())
            registerOpening(registerPath);
        return;
    }

    auto *proc = new QProcess(this);
    const QPointer<QProcess> guard = proc;
    const auto reported = std::make_shared<bool>(false);
    const auto failure = [this, reported] {
        if (*reported)
            return;
        *reported = true;
        emit statusMessage(tr("Falha ao abrir o arquivo"));
    };
    connect(proc, &QProcess::errorOccurred, this, [guard, failure](QProcess::ProcessError) {
        failure();
        if (guard)
            guard->deleteLater();
    });
    connect(proc, &QProcess::finished, this,
            [guard, failure, reported, registerPath, this](int code, QProcess::ExitStatus status) {
                if (status == QProcess::NormalExit && code == 0) {
                    *reported = true;
                    if (!registerPath.isEmpty())
                        registerOpening(registerPath);
                } else {
                    failure();
                }
                if (guard)
                    guard->deleteLater();
            });
    if (!cwd.isEmpty())
        proc->setWorkingDirectory(cwd);
    proc->start(program, args);
}

// ---------- operações de arquivo ----------

void FileTab::copyToClipboard(bool cut, const QStringList &paths)
{
    if (paths.isEmpty())
        return;

    auto *md = new QMimeData;
    QList<QUrl> urls;
    QByteArray gnome = cut ? "cut" : "copy";
    for (const QString &p : paths) {
        const QUrl u = QUrl::fromLocalFile(p);
        urls << u;
        gnome += '\n' + u.toEncoded();
    }
    md->setUrls(urls);
    md->setData(QStringLiteral("application/x-kde-cutselection"), cut ? "1" : "0");
    md->setData(QStringLiteral("x-special/gnome-copied-files"), gnome);
    QGuiApplication::clipboard()->setMimeData(md);
    emit statusMessage(cut ? tr("%1 item(ns) recortado(s)").arg(paths.size())
                           : tr("%1 item(ns) copiado(s)").arg(paths.size()));
}

void FileTab::copyPathsToClipboard(const QStringList &paths)
{
    if (paths.isEmpty())
        return;

    auto *md = new QMimeData;
    md->setText(paths.join(QLatin1Char('\n')));
    QGuiApplication::clipboard()->setMimeData(md);
}

void FileTab::paste()
{
    if (blockHomeAction())
        return;
    const QMimeData *md = QGuiApplication::clipboard()->mimeData();
    if (!md || !md->hasUrls())
        return;

    const bool cut = md->data(QStringLiteral("application/x-kde-cutselection")).startsWith('1')
                     || md->data(QStringLiteral("x-special/gnome-copied-files")).startsWith("cut");
    QStringList sources;
    int fail = 0;

    for (const QUrl &u : md->urls()) {
        if (!u.isLocalFile())
            continue;
        const QString src = u.toLocalFile();
        const QFileInfo sfi(src);
        if (!sfi.exists() && !sfi.isSymLink()) {
            ++fail;
            continue;
        }
        // não copiar uma pasta para dentro dela mesma
        if (sfi.isDir() && !sfi.isSymLink() && (m_path == src || m_path.startsWith(src + QLatin1Char('/')))) {
            ++fail;
            continue;
        }
        if (cut && sfi.absolutePath() == m_path)
            continue;
        sources << src;
    }

    if (m_operationsEnabled && !sources.isEmpty()) {
        FileOps::Request request;
        request.kind = cut ? FileOps::Kind::Move : FileOps::Kind::Copy;
        request.destinationDir = m_path;
        request.sources = sources;
        emit operationRequested(request); // o status de início é emitido por quem aceita o lote
        return;
    }
    if (m_operationsEnabled && fail && sources.isEmpty()) {
        emit statusMessage(tr("%1 colado(s), %2 falha(s)").arg(0).arg(fail));
        return;
    }

    int ok = 0;
    for (const QString &src : sources) {
        const QFileInfo sfi(src);
        const QString dst = uniquePath(m_path, sfi.fileName());
        bool good;
        if (cut) {
            good = QFile::rename(src, dst);
            if (!good)
                good = copyRecursive(src, dst) && removePath(src);
        } else {
            good = copyRecursive(src, dst);
        }
        good ? ++ok : ++fail;
    }
    if (cut)
        QGuiApplication::clipboard()->clear();

    emit statusMessage(fail ? tr("%1 colado(s), %2 falha(s)").arg(ok).arg(fail)
                            : tr("%1 item(ns) colado(s)").arg(ok));
}

void FileTab::trashSelected(const QStringList &paths)
{
    if (blockHomeAction())
        return;
    int ok = 0, fail = 0;
    for (const QString &p : paths)
        QFile::moveToTrash(p) ? ++ok : ++fail;
    if (!paths.isEmpty())
        emit statusMessage(fail ? tr("%1 na lixeira, %2 falha(s)").arg(ok).arg(fail)
                                : tr("%1 item(ns) movido(s) para a lixeira").arg(ok));
}

void FileTab::deleteSelected(const QStringList &paths)
{
    if (blockHomeAction())
        return;
    if (paths.isEmpty())
        return;
    const auto r = QMessageBox::warning(
        this, tr("Excluir permanentemente"),
        tr("Excluir %1 item(ns) permanentemente? Essa ação não pode ser desfeita.").arg(paths.size()),
        QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
    if (r != QMessageBox::Yes)
        return;
    int fail = 0;
    for (const QString &p : paths)
        if (!removePath(p))
            ++fail;
    emit statusMessage(fail ? tr("%1 item(ns) não puderam ser excluídos").arg(fail) : tr("Excluído"));
}

bool FileTab::restoreSelected()
{
    if (!isTrash())
        return false;

    QAbstractItemView *v = currentView();
    const QModelIndex idx = v->currentIndex();
    if (!idx.isValid())
        return false;

    const TrashItem item = m_trashModel->itemAt(idx.row());
    if (!item.restorable) {
        emit statusMessage(tr("Não é possível restaurar: %1").arg(item.problem));
        return false;
    }

    if (!m_trashService) {
        emit statusMessage(tr("Serviço da lixeira não disponível"));
        return false;
    }

    auto *producer = new TrashRestoreProducer;
    connect(producer, &TrashRestoreProducer::restoreDone,
            this, [this](TrashItem item, RestoreStatus status, QString detail) {
                handleRestoreFinished(item, status, detail);
            }, Qt::QueuedConnection);

    QThreadPool::globalInstance()->start([producer, service = *m_trashService, item] {
        QString detail;
        const RestoreStatus status = service.restore(item, &detail);
        emit producer->restoreDone(item, status, detail);
        producer->deleteLater();
    });
    return true;
}

void FileTab::handleRestoreFinished(const TrashItem &item, RestoreStatus status,
                                    const QString &detail)
{
    switch (status) {
    case RestoreStatus::Ok:
        emit statusMessage(tr("Restaurado em %1").arg(item.originPath));
        m_trashModel->refresh();
        emit restoreFinished(true);
        return;
    case RestoreStatus::MetadataCleanupFailed:
        emit statusMessage(tr("Restaurado, mas não foi possível limpar o metadado"));
        m_trashModel->refresh();
        emit restoreFinished(true);
        return;
    case RestoreStatus::Occupied:
        emit statusMessage(tr("Não é possível restaurar: destino ocupado (%1)").arg(detail));
        emit restoreFinished(false);
        return;
    case RestoreStatus::MissingMetadata:
        emit statusMessage(tr("Não é possível restaurar: %1").arg(detail));
        emit restoreFinished(false);
        return;
    case RestoreStatus::Failed:
        emit statusMessage(tr("Não é possível restaurar: %1").arg(detail));
        emit restoreFinished(false);
        return;
    }
}

void FileTab::renameCurrent(const QString &path)
{
    if (blockHomeAction())
        return;
    if (path.isEmpty())
        return;
    const QModelIndex src = m_model->index(path);
    if (!src.isValid())
        return;
    const QModelIndex idx = m_proxy->mapFromSource(src);
    if (idx.isValid())
        currentView()->edit(idx.siblingAtColumn(0));
}

void FileTab::showProperties(const QString &path)
{
    if (blockHomeAction())
        return;
    auto *dialog = new PropertiesDialog(path, m_ui, this);
    dialog->show();
    if (propertiesDialogHook)
        propertiesDialogHook(dialog);
}

void FileTab::openTerminal(const QString &dir)
{
    if (blockHomeAction())
        return;
    const QString program = terminalProgram();
    if (program.isEmpty()) {
        emit statusMessage(tr("Nenhum terminal disponível"));
        return;
    }

    if (launchHook) {
        if (!launchHook(program, QStringList(), dir))
            emit statusMessage(tr("Falha ao abrir o terminal"));
        return;
    }

    if (!QProcess::startDetached(program, QStringList(), dir))
        emit statusMessage(tr("Falha ao abrir o terminal"));
}

// ---------- criação de arquivos ----------

void FileTab::newFolder()
{
    if (blockHomeAction())
        return;
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("Nova pasta"), tr("Nome:"), QLineEdit::Normal,
                                               tr("Nova pasta"), &ok).trimmed();
    if (!ok || name.isEmpty())
        return;
    if (name.contains(QLatin1Char('/'))) {
        QMessageBox::warning(this, tr("Nome inválido"), tr("O nome não pode conter “/”."));
        return;
    }
    if (QFileInfo::exists(QDir(m_path).filePath(name))) {
        QMessageBox::warning(this, tr("Já existe"), tr("Já existe um item com esse nome."));
        return;
    }
    if (!QDir(m_path).mkdir(name))
        QMessageBox::warning(this, tr("Erro"), tr("Não foi possível criar a pasta."));
}

void FileTab::newFile(const QString &suggested, const QString &content, bool executable)
{
    if (blockHomeAction())
        return;
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("Novo arquivo"), tr("Nome:"), QLineEdit::Normal,
                                               suggested, &ok).trimmed();
    if (!ok || name.isEmpty())
        return;
    if (name.contains(QLatin1Char('/'))) {
        QMessageBox::warning(this, tr("Nome inválido"), tr("O nome não pode conter “/”."));
        return;
    }
    const QString target = QDir(m_path).filePath(name);
    if (QFileInfo::exists(target)) {
        QMessageBox::warning(this, tr("Já existe"), tr("Já existe um item com esse nome."));
        return;
    }
    QFile f(target);
    if (!f.open(QIODevice::WriteOnly)) {
        QMessageBox::warning(this, tr("Erro"), tr("Não foi possível criar o arquivo."));
        return;
    }
    f.write(content.toUtf8());
    f.close();
    if (executable)
        QFile::setPermissions(target, QFile::permissions(target) | QFile::ExeOwner | QFile::ExeGroup | QFile::ExeOther);
    emit statusMessage(tr("Criado: %1").arg(name));
}

void FileTab::newFromTemplate(const QString &templatePath)
{
    if (blockHomeAction())
        return;
    const QString dst = uniquePath(m_path, QFileInfo(templatePath).fileName());
    if (copyRecursive(templatePath, dst))
        emit statusMessage(tr("Criado: %1").arg(QFileInfo(dst).fileName()));
    else
        QMessageBox::warning(this, tr("Erro"), tr("Não foi possível criar a partir do modelo."));
}

// ---------- compactação / descompactação (libarchive via bsdtar) ----------

QProcess *FileTab::runBsdtar(const QStringList &args, const QString &okMessage, const QString &caption,
                             const QString &scratch,
                             std::function<bool()> publish, const std::shared_ptr<bool> &keepScratch,
                             BsdtarOperation operation, std::function<void()> removeScratch,
                             const std::shared_ptr<bool> &canceledState)
{
    auto *p = new QProcess(this);
    const QPointer<FileTab> self = this;
    const QString working = operation == BsdtarOperation::Compress ? tr("Compactando…") : tr("Extraindo…");
    QPointer<QProgressDialog> dlg;
    if (!m_operationsEnabled) {
        dlg = new QProgressDialog(this);
        dlg->setWindowTitle(operation == BsdtarOperation::Compress ? tr("Compactar") : tr("Extrair"));
        dlg->setLabelText(working);
        dlg->setCancelButtonText(tr("Cancelar"));
        dlg->setRange(0, 0);
        dlg->setMinimumDuration(0);
        dlg->setAutoClose(false);
        dlg->setWindowModality(Qt::NonModal);
        dlg->show();
    }
    const auto canceled = canceledState ? canceledState : std::make_shared<bool>(false);
    const auto cleanup = [scratch, keepScratch, removeScratch] {
        if (keepScratch && *keepScratch)
            return;
        if (removeScratch)
            removeScratch();
        else if (!scratch.isEmpty())
            QDir(scratch).removeRecursively();
    };
    const auto finishUi = [p, dlg] {
        if (dlg) {
            const QSignalBlocker blocker(dlg);
            dlg->close();
            dlg->deleteLater();
        }
        p->deleteLater();
    };

    emit statusMessage(working);
    connect(p, &QProcess::errorOccurred, this, [this, p, cleanup, finishUi](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        const QString status = tr("bsdtar não encontrado — instale o pacote libarchive");
        emit statusMessage(status);
        emit archiveFinished(p, status);
        cleanup();
        finishUi();
    });
    connect(p, &QProcess::finished, this,
            [this, self, p, canceled, okMessage, publish, cleanup, finishUi, keepScratch, operation]
            (int code, QProcess::ExitStatus exitStatus) {
        QString status;
        if (*canceled) {
            status = operation == BsdtarOperation::Compress ? tr("Compactação cancelada") : tr("Extração cancelada");
            if (m_shutdownStatuses.isEmpty())
                emit statusMessage(status);
        } else if (exitStatus == QProcess::NormalExit && code == 0) {
            if (!publish || publish()) {
                status = okMessage;
                if (self)
                    emit self->statusMessage(status);
            } else {
                status = tr("Não foi possível publicar o resultado");
                if (self && !(keepScratch && *keepScratch) && operation == BsdtarOperation::Extract)
                    emit self->statusMessage(tr("Não foi possível publicar a extração"));
            }
        } else {
            const QString error = QString::fromLocal8Bit(p->readAllStandardError()).trimmed();
            status = tr("Falhou: %1").arg(error.isEmpty() ? tr("erro desconhecido") : error.left(200));
            emit statusMessage(status);
        }
        cleanup();
        emit archiveFinished(p, status);
        finishUi();
    });
    const auto cancel = [process = QPointer<QProcess>(p), canceled] {
        *canceled = true;
        if (process && process->state() != QProcess::NotRunning)
            process->kill();
    };
    if (dlg)
        connect(dlg, &QProgressDialog::canceled, this, cancel);
    if (m_operationsEnabled)
        emit archiveStarted(p, caption, cancel);
    p->start(QStringLiteral("bsdtar"), args);
    return p;
}

void FileTab::compress(const QStringList &paths)
{
    if (blockHomeAction())
        return;
    if (paths.isEmpty())
        return;
    const QStringList formats{"zip", "tar.gz", "tar.xz", "tar.zst", "tar.bz2", "7z"};
    bool ok = false;
    const QString fmt = QInputDialog::getItem(this, tr("Compactar"), tr("Formato:"), formats, 0, false, &ok);
    if (!ok)
        return;

    const QFileInfo first(paths.first());
    const QString base = paths.size() == 1 ? (first.isDir() ? first.fileName() : first.completeBaseName())
                                           : QFileInfo(m_path).fileName();
    const QString suggested = QFileInfo(uniquePath(m_path, (base.isEmpty() ? QStringLiteral("arquivos") : base)
                                                           + QLatin1Char('.') + fmt)).fileName();
    const QString name = QInputDialog::getText(this, tr("Compactar"), tr("Nome do arquivo:"),
                                               QLineEdit::Normal, suggested, &ok).trimmed();
    if (!ok || name.isEmpty() || name.contains(QLatin1Char('/')))
        return;

    const QString suffix = suffixForFormat(fmt);
    if (!name.endsWith(suffix, Qt::CaseInsensitive)) {
        emit statusMessage(tr("O nome deve terminar em %1 para o formato selecionado.").arg(suffix));
        return;
    }

    const QString finalPath = QDir(m_path).filePath(name);
    if (QFileInfo::exists(finalPath) || QFileInfo(finalPath).isSymLink()) {
        emit statusMessage(tr("Já existe um arquivo com esse nome. Escolha outro nome."));
        return;
    }

    QTemporaryFile tmp(QDir(m_path).filePath(QStringLiteral(".fm-compress-XXXXXX") + suffix));
    if (!tmp.open() || tmp.fileName().isEmpty()) {
        emit statusMessage(tr("Não foi possível criar o arquivo temporário"));
        return;
    }
    const QString temp = tmp.fileName();
    tmp.close();

    auto keepScratch = std::make_shared<bool>(false);
    const auto canceled = std::make_shared<bool>(false);
    // A guarda de fechamento só vale enquanto o caminho temporário pertence a
    // esta operação: cleanup() a desarma ao concluir, para não apagar arquivo
    // que outra operação voltar a criar no mesmo caminho antes do fechamento.
    const auto guardArmed = std::make_shared<bool>(true);
    const auto removeScratch = [temp, guardArmed] {
        *guardArmed = false;
        QFile::remove(temp);
    };
    const QPointer<FileTab> self = this;

    std::function<bool()> publish = [temp, finalPath, self] {
        // O temporário nasce 0600; restaure o modo derivado do umask antes de
        // mover o inode, para o pacote publicado não herdar a permissão interna.
        mode_t mask = 0;
        if (!processUmask(mask)) {
            if (self)
                emit self->statusMessage(tr("Não foi possível publicar o pacote: não foi possível ler a máscara de permissões"));
            return false;
        }
        if (applyChmod(QFile::encodeName(temp).constData(), mode_t(0666 & ~mask)) != 0) {
            const int chmodError = errno;
            if (self)
                emit self->statusMessage(tr("Não foi possível publicar o pacote: %1")
                                             .arg(QString::fromLocal8Bit(std::strerror(chmodError))));
            return false;
        }
        int errorCode = 0;
        const bool renamed = renameNoReplace(temp, finalPath, &errorCode);
        if (!renamed && self) {
            if (errorCode == EEXIST)
                emit self->statusMessage(tr("Já existe um arquivo com esse nome. Escolha outro nome."));
            else if (errorCode == EINVAL || errorCode == ENOSYS || errorCode == EOPNOTSUPP)
                emit self->statusMessage(tr("O sistema não oferece suporte à publicação sem substituição."));
            else
                emit self->statusMessage(tr("Não foi possível publicar o pacote: %1")
                                             .arg(QString::fromLocal8Bit(std::strerror(errorCode))));
        }
        return renamed;
    };

    QStringList args{"-a", "-c", "-f", temp, "-C", m_path};
    args << QStringLiteral("--");
    for (const QString &p : paths)
        args << QFileInfo(p).fileName();
    QProcess *proc = runBsdtar(args, tr("Criado: %1").arg(name), tr("Compactando para %1").arg(name), {}, publish,
                               keepScratch, BsdtarOperation::Compress, removeScratch, canceled);
    const QPointer<QProcess> procGuard = proc;
    m_shutdownGuards.push_back([this, procGuard, removeScratch, keepScratch, canceled, temp, guardArmed] {
        if (!*guardArmed)
            return;
        *guardArmed = false;
        *canceled = true;
        bool stopped = !procGuard || procGuard->state() == QProcess::NotRunning;
        if (!stopped) {
            stopProcess(procGuard.data());
            stopped = waitForProcess(procGuard.data(), 2000);
        }
        if (!stopped) {
            *keepScratch = true;
            m_shutdownStatuses << tr("Processo não terminou; temporário preservado em %1").arg(temp);
        } else if (!(keepScratch && *keepScratch))
            removeScratch();
    });
    tmp.setAutoRemove(false);
}

void FileTab::extract(const QString &archive, bool intoFolder)
{
    if (blockHomeAction())
        return;
    const QString destDir = m_path;
    QString dest = destDir;
    if (intoFolder) {
        QString base = QFileInfo(archive).fileName();
        base.chop(archiveSuffix(base).size());
        dest = uniquePath(m_path, base.isEmpty() ? QStringLiteral("extraido") : base);
    }

    QTemporaryDir tmp(QDir(m_path).filePath(QStringLiteral(".fm-extract-XXXXXX")));
    if (!tmp.isValid()) {
        emit statusMessage(tr("Não foi possível criar a pasta de destino"));
        return;
    }
    tmp.setAutoRemove(false);
    const QString scratch = tmp.path();
    auto keepScratch = std::make_shared<bool>(false);
    const auto canceled = std::make_shared<bool>(false);
    const auto guardArmed = std::make_shared<bool>(true);
    const auto removeScratch = [scratch, guardArmed] {
        *guardArmed = false;
        QDir(scratch).removeRecursively();
    };
    const QPointer<FileTab> self = this;


    std::function<bool()> publish;
    if (intoFolder) {
        publish = [scratch, dest] {
            return !QFileInfo::exists(dest) && QDir().rename(scratch, dest);
        };
    } else {
        publish = [self, destDir, scratch, keepScratch] {
            const auto entries = QDir(scratch).entryInfoList(
                QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
            QList<QPair<QString, QString>> moved;
            QList<QPair<QString, QString>> backedUp;
            bool ok = true;
            for (const QFileInfo &e : entries) {
                const QString src = e.absoluteFilePath();
                const QString dst = QDir(destDir).filePath(e.fileName());
                if (QFileInfo::exists(dst) || QFileInfo(dst).isSymLink()) {
                    const QString backup = uniquePath(scratch, QStringLiteral(".fm-backup-") + e.fileName());
                    if (!QFile::rename(dst, backup)) {
                        ok = false;
                        break;
                    }
                    backedUp.append(qMakePair(backup, dst));
                }
                if (!QFile::rename(src, dst) && !(copyRecursive(src, dst) && removePath(src))) {
                    ok = false;
                    break;
                }
                moved.append(qMakePair(src, dst));
            }
            if (!ok) {
                for (int i = moved.size() - 1; i >= 0; --i)
                    QFile::rename(moved.at(i).second, moved.at(i).first);
                bool restoredAll = true;
                QString failedBackup;
                for (int i = backedUp.size() - 1; i >= 0; --i) {
                    const QString backup = backedUp.at(i).first;
                    if (!restoreBackup(backup, backedUp.at(i).second)) {
                        restoredAll = false;
                        if (failedBackup.isEmpty())
                            failedBackup = backup;
                    }
                }
                if (!restoredAll) {
                    *keepScratch = true;
                    if (self)
                        emit self->statusMessage(tr("Não foi possível restaurar o original; cópia mantida em %1")
                                                     .arg(failedBackup));
                }
            }
            return ok;
        };
    }

    // bsdtar, por padrão, recusa caminhos absolutos e “..” (proteção contra zip-slip).
    QProcess *proc = runBsdtar({"-x", "-f", archive, "-C", scratch}, tr("Extraído em %1").arg(dest),
                               tr("Extraindo %1").arg(QFileInfo(archive).fileName()), scratch, publish, keepScratch, BsdtarOperation::Extract,
                               removeScratch, canceled);
    const QPointer<QProcess> procGuard = proc;
    m_shutdownGuards.push_back([this, procGuard, removeScratch, keepScratch, canceled, scratch, guardArmed] {
        if (!*guardArmed)
            return;
        *guardArmed = false;
        *canceled = true;
        bool stopped = !procGuard || procGuard->state() == QProcess::NotRunning;
        if (!stopped) {
            stopProcess(procGuard.data());
            stopped = waitForProcess(procGuard.data(), 2000);
        }
        if (!stopped) {
            // finished/errorOccurred também limpam; impedir que apaguem arquivo em uso.
            *keepScratch = true;
            m_shutdownStatuses << tr("Processo não terminou; temporário preservado em %1").arg(scratch);
        } else if (!(keepScratch && *keepScratch)) {
            removeScratch();
        }
    });
}

#include "FileTab.moc"
