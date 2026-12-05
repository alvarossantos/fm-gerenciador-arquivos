#include "AppSettings.h"
#include "ThemeManager.h"

#include "AppSettings.h"
#include "PrismaStyle.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>

namespace {

QString norm(QString k)
{
    k.remove('_');
    k.remove('-');
    return k.toLower();
}

QHash<QString, QColor> parseColors(const QByteArray &data)
{
    QHash<QString, QColor> map;
    const QJsonDocument doc = QJsonDocument::fromJson(data);
    if (!doc.isObject())
        return map;

    QJsonObject o = doc.object();
    if (o.value(QStringLiteral("colors")).isObject())
        o = o.value(QStringLiteral("colors")).toObject();
    // PRISMA_* prevalece sobre o alias legado FM_THEME_MODE.
    const QString mode = AppSettings::themeModeFromEnvironment(QStringLiteral("dark"));
    if (o.value(mode).isObject())
        o = o.value(mode).toObject();

    for (auto it = o.begin(); it != o.end(); ++it) {
        if (!it.value().isString())
            continue;
        const QColor c(it.value().toString());
        if (c.isValid())
            map.insert(norm(it.key()), c);
    }
    return map;
}

QColor pick(const QHash<QString, QColor> &m, std::initializer_list<const char *> keys,
            const QColor &fallback)
{
    for (const char *k : keys) {
        const auto it = m.constFind(QString::fromLatin1(k));
        if (it != m.constEnd())
            return it.value();
    }
    return fallback;
}

} // namespace

QVector<PrismaPaletteInfo> ThemeManager::prismaCatalog()
{
    static const QVector<PrismaPaletteInfo> catalog = {
        {QStringLiteral("iris-captured"), QStringLiteral("iRiS (captura)"), QStringLiteral(":/theme/iris-captured.json")},
        {QStringLiteral("iris-trocada"), QStringLiteral("iRiS (trocada)"), QStringLiteral(":/theme/iris-trocada.json")},
        {QStringLiteral("angel"), QStringLiteral("Angel"), QStringLiteral(":/theme/angel.json")},
        {QStringLiteral("catppuccin-mocha"), QStringLiteral("Catppuccin Mocha"), QStringLiteral(":/theme/catppuccin-mocha.json")},
        {QStringLiteral("catppuccin-latte"), QStringLiteral("Catppuccin Latte"), QStringLiteral(":/theme/catppuccin-latte.json")},
        {QStringLiteral("nord"), QStringLiteral("Nord"), QStringLiteral(":/theme/nord.json")},
        {QStringLiteral("tokyo-night"), QStringLiteral("Tokyo Night"), QStringLiteral(":/theme/tokyo-night.json")},
        {QStringLiteral("gruvbox"), QStringLiteral("Gruvbox"), QStringLiteral(":/theme/gruvbox.json")},
    };
    return catalog;
}

void ThemeManager::setPrismaPalette(const QString &path)
{
    m_mode = Mode::Prisma;
    m_path = path;
    // Paleta estática: sem watcher, sem debounce.
    if (!m_watcher.files().isEmpty())
        m_watcher.removePaths(m_watcher.files());
    if (!m_watcher.directories().isEmpty())
        m_watcher.removePaths(m_watcher.directories());
    m_debounce.stop();
    reload();
}

ThemeManager::ThemeManager(QObject *parent)
    : QObject(parent), m_basePalette(qApp->palette()), m_nativePalette(qApp->palette())
{
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(150);
    connect(&m_debounce, &QTimer::timeout, this, &ThemeManager::reload);
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this] { m_debounce.start(); });
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { m_debounce.start(); });
    qApp->installEventFilter(this);
}

QString ThemeManager::modeKey(Mode mode)
{
    switch (mode) {
    case Mode::Shell:
        return QStringLiteral("shell");
    case Mode::Prisma:
        return QStringLiteral("prisma");
    case Mode::System:
        break;
    }
    return QStringLiteral("system");
}

ThemeManager::Mode ThemeManager::modeFromKey(const QString &key)
{
    if (key == QLatin1String("shell"))
        return Mode::Shell;
    if (key == QLatin1String("prisma"))
        return Mode::Prisma;
    return Mode::System;
}

ThemeManager::Mode ThemeManager::resolveInitialMode(const QString &cliFile,
                                                    const QString &envFile,
                                                    const QString &savedModeKey)
{
    if (!cliFile.isEmpty() || !envFile.isEmpty())
        return Mode::Shell;
    return modeFromKey(savedModeKey);
}

void ThemeManager::setMode(Mode mode)
{
    m_mode = mode;
    if (mode == Mode::System) {
        // Desligar a fonte anterior: sem watcher, sem debounce pendente e sem
        // stylesheet; a paleta nativa vigente volta a valer.
        if (!m_watcher.files().isEmpty())
            m_watcher.removePaths(m_watcher.files());
        if (!m_watcher.directories().isEmpty())
            m_watcher.removePaths(m_watcher.directories());
        m_debounce.stop();
        applyDefault();
    }
}

bool ThemeManager::eventFilter(QObject *obj, QEvent *event)
{
    if (obj != qApp || event->type() != QEvent::ApplicationPaletteChange || m_applying)
        return QObject::eventFilter(obj, event);
    if (qApp->palette() == m_appliedPalette)
        return QObject::eventFilter(obj, event);

    // Mudança externa (KDE/GNOME): a paleta nativa nova fica guardada para
    // quando o usuário voltar a System. Com Shell/Prisma ativos, a fonte
    // escolhida continua valendo — reaplicar evita que a troca do sistema
    // sobrescreva o tema selecionado.
    m_nativePalette = qApp->palette();
    if (m_mode == Mode::System) {
        // System usa a paleta nativa diretamente: nada a reaplicar, mas quem
        // tinge recursos a partir dela (ícones) precisa saber da troca.
        m_appliedPalette = m_nativePalette;
        emit themeApplied(false);
        return QObject::eventFilter(obj, event);
    }
    if (m_applied) {
        m_applying = true;
        qApp->setStyleSheet(m_appliedStyleSheet);
        qApp->setPalette(m_appliedPalette);
        m_applying = false;
    }
    return QObject::eventFilter(obj, event);
}

void ThemeManager::setThemeFile(const QString &path)
{
    m_path = path;
    // Ligar a fonte shell também ativa o modo Shell: quem chama está pedindo
    // essa fonte, e o watcher passa a reagir às mudanças do arquivo.
    m_mode = Mode::Shell;
    reload();
}

void ThemeManager::rewatch()
{
    // Muitas shells regravam o arquivo de forma atômica (rename), o que derruba
    // o watch no arquivo; por isso observamos também a pasta e re-adicionamos.
    if (!m_watcher.files().isEmpty())
        m_watcher.removePaths(m_watcher.files());
    if (!m_watcher.directories().isEmpty())
        m_watcher.removePaths(m_watcher.directories());

    const QFileInfo fi(m_path);
    if (fi.exists())
        m_watcher.addPath(fi.absoluteFilePath());
    if (fi.absoluteDir().exists())
        m_watcher.addPath(fi.absolutePath());
}

void ThemeManager::reload()
{
    if (m_mode == Mode::Shell)
        rewatch();

    QFile f(m_path);
    if (!f.open(QIODevice::ReadOnly)) {
        // Mesma regra do JSON inválido: o arquivo pode estar sendo recriado.
        if (!m_applied)
            applyDefault();
        return;
    }
    const auto colors = parseColors(f.readAll());
    if (!colors.contains(QStringLiteral("surface")) && !colors.contains(QStringLiteral("background"))) {
        // Uma gravação pode deixar o JSON inválido por instantes: manter a última
        // paleta boa evita um flash para o padrão do Qt.
        if (!m_applied)
            applyDefault();
        return;
    }
    applyShellColors(colors);
}

void ThemeManager::applyDefault()
{
    m_appliedPalette = m_nativePalette;
    m_applying = true;
    // Limpar o stylesheet antes de repor a paleta: a remoção do stylesheet
    // reajusta a paleta do app e, se viesse depois, sobreporia a nativa.
    // No modo Sistema os controles deste PR ainda recebem o estilo escopado
    // (barra e menus do app), derivado da paleta nativa.
    qApp->setStyleSheet(PrismaStyle::controlsStyleSheet(m_nativePalette, /*scoped=*/true));
    qApp->setPalette(m_nativePalette);
    // O estilo pode resolver papéis ao aplicar a paleta; o que vale como
    // nativa é a paleta efetiva, não a cópia pré-resolução.
    m_nativePalette = qApp->palette();
    m_appliedStyleSheet = PrismaStyle::controlsStyleSheet(m_nativePalette, /*scoped=*/true);
    m_applying = false;
    m_applied = false;
    emit themeApplied(false);
}

void ThemeManager::applyShellColors(const QHash<QString, QColor> &c)
{
    const QColor fb = m_basePalette.color(QPalette::Window);

    const QColor surface   = pick(c, {"surface", "background"}, fb);
    const QColor onSurface = pick(c, {"onsurface", "onbackground"}, m_basePalette.color(QPalette::WindowText));
    const QColor onSurfVar = pick(c, {"onsurfacevariant"}, onSurface);
    const QColor primary   = pick(c, {"primary"}, m_basePalette.color(QPalette::Highlight));
    const QColor onPrimary = pick(c, {"onprimary"}, m_basePalette.color(QPalette::HighlightedText));
    const QColor priCont   = pick(c, {"primarycontainer", "secondarycontainer"}, primary);
    const QColor onPriCont = pick(c, {"onprimarycontainer", "onsecondarycontainer"}, onPrimary);
    const QColor cLow      = pick(c, {"surfacecontainerlow", "surfacecontainer"}, surface);
    const QColor cMid      = pick(c, {"surfacecontainer"}, surface);
    const QColor cHigh     = pick(c, {"surfacecontainerhigh", "surfacecontainer"}, surface);
    const QColor cHighest  = pick(c, {"surfacecontainerhighest", "surfacecontainerhigh"}, cHigh);
    const QColor outline   = pick(c, {"outlinevariant", "outline"}, onSurfVar);

    QPalette p = m_basePalette;
    p.setColor(QPalette::Window, surface);
    p.setColor(QPalette::WindowText, onSurface);
    p.setColor(QPalette::Base, cLow);
    p.setColor(QPalette::AlternateBase, cMid);
    p.setColor(QPalette::Text, onSurface);
    p.setColor(QPalette::Button, cHigh);
    p.setColor(QPalette::ButtonText, onSurface);
    p.setColor(QPalette::BrightText, onPrimary);
    p.setColor(QPalette::Highlight, primary);
    p.setColor(QPalette::HighlightedText, onPrimary);
    p.setColor(QPalette::Link, primary);
    p.setColor(QPalette::ToolTipBase, cHighest);
    p.setColor(QPalette::ToolTipText, onSurface);
    p.setColor(QPalette::PlaceholderText, onSurfVar);
    p.setColor(QPalette::Mid, outline);
    p.setColor(QPalette::Dark, outline);
    p.setColor(QPalette::Light, cHighest);
    p.setColor(QPalette::Midlight, cHigh);

    QColor dis = onSurface;
    dis.setAlphaF(0.4);
    p.setColor(QPalette::Disabled, QPalette::WindowText, dis);
    p.setColor(QPalette::Disabled, QPalette::Text, dis);
    p.setColor(QPalette::Disabled, QPalette::ButtonText, dis);

    const PrismaStyle::Colors styleColors = PrismaStyle::colorsFor(p);
    // Tokens compartilhados: raio, altura e paddings vêm de PrismaStyle. O
    // realce dos itens de menu NÃO é CSS (seria instantâneo): quem pinta é o
    // MenuHoverStyle, na base da cadeia de estilos do app.
    const QString qss = QStringLiteral(
        "QTreeView, QListView, QListWidget { border: none; outline: 0; }"
        "QTreeView::item, QListView::item { border-radius: %1px; padding: 3px; }"
        "QTreeView::item:selected, QListView::item:selected, QListWidget::item:selected"
        "  { background: %2; color: %3; }"
        "QTreeView::item:hover:!selected, QListView::item:hover:!selected, QListWidget::item:hover:!selected"
        "  { background: %4; }"
        "QHeaderView::section { background: %5; color: %6; border: none; padding: 5px 8px; }"
        "QTabBar::tab { padding: 6px 14px; margin: 3px 2px; border-radius: %7px; }"
        "QTabBar::tab:selected { background: %2; color: %3; }"
        "QTabBar::tab:!selected:hover { background: %4; }"
        "QTabWidget::pane { border: none; }"
        "QToolBar { border: none; spacing: 4px; padding: 4px; background: %5; }"
        "QToolButton { border-radius: %7px; padding: 5px; min-height: %8px; }"
        "QToolButton:hover { background: %4; }"
        "QToolButton:pressed { background: %9; }"
        "QToolButton:checked { background: %2; color: %3; }"
        "QToolButton:focus { border: 1px solid %10; }"
        "QLineEdit { border: 1px solid %11; border-radius: %7px; padding: 4px 10px; background: %12; }"
        "QLineEdit:focus { border-color: %13; }"
        "QMenu { background: %12; border: 1px solid %11; border-radius: %7px; padding: 4px; }"
        "QMenu::item { padding: %14px %15px; border-radius: %16px; }"
        "QMenu::item:disabled { color: %17; background: transparent; }"
        "QMenu::separator { background: %11; height: 1px; margin: 3px 2px; }"
        "QSplitter::handle { background: %11; }"
        "QStatusBar { background: %5; }"
        "QTreeView:focus, QListView:focus, QListWidget:focus { border: 1px solid %13; outline: 0; }"
        "QTreeView::item:selected:focus, QListView::item:selected:focus, QListWidget::item:selected:focus"
        "  { background: %13; color: %18; }"
        "QPushButton:disabled { color: %17; border: 1px solid %11; background: %5; }")
        .arg(PrismaStyle::radiusMenuItem())
        .arg(priCont.name())
        .arg(onPriCont.name())
        .arg(cHigh.name())
        .arg(cMid.name())
        .arg(onSurface.name())
        .arg(PrismaStyle::radiusControl())
        .arg(PrismaStyle::buttonMinHeight())
        .arg(styleColors.pressed.name())
        .arg(primary.name())
        .arg(outline.name())
        .arg(cLow.name())
        .arg(primary.name())
        .arg(PrismaStyle::menuItemPaddingVertical())
        .arg(PrismaStyle::menuItemPaddingHorizontal())
        .arg(PrismaStyle::radiusMenuItem())
        .arg(dis.name(QColor::HexArgb))
        .arg(p.color(QPalette::Highlight).name())
        .arg(p.color(QPalette::HighlightedText).name());
    m_appliedStyleSheet = qss;
    m_appliedPalette = p;
    m_applying = true;
    // Stylesheet primeiro, paleta depois: o stylesheet reajusta a paleta, e a
    // paleta aplicada por último é a que deve valer.
    qApp->setStyleSheet(qss);
    qApp->setPalette(p);
    m_applying = false;
    m_applied = true;
    emit themeApplied(true);
}
