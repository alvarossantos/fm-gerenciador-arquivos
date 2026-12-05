#include <QtTest>

#include <QApplication>
#include <QColor>
#include <QFile>
#include <QPalette>
#include <QSaveFile>
#include <QSignalSpy>
#include <QTemporaryDir>

#include "ThemeManager.h"

#include "PrismaStyle.h"

class ThemeManagerTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void modeDefaultsToSystem();
    void resolveInitialModePrefersCliOverEnv();
    void resolveInitialModeForcesShellOnCliOrEnv();
    void resolveInitialModeReadsSavedKey();
    void initialModeMigratesLegacyShellFile();
    void modeKeyRoundTrip();
    void systemModeRestoresNativePaletteAndScopesStyleSheet();
    void nativePaletteFollowsExternalChangesWhileApplied();
    void shellSourceSurvivesExternalPaletteChange();
    void prismaSourceSurvivesExternalPaletteChange();
    void systemModeIgnoresShellFileChanges();
    void switchingBackToSystemStopsWatcher();
    void prismaCatalogListsExpectedIds();
    void prismaPaletteFromResourceApplies();
    void validJsonAppliesPalette();
    void invalidJsonKeepsLastPalette();
    void invalidReloadDoesNotEmitDefault();
    void missingFileKeepsLastPalette();
    void atomicReplaceAppliesNewPalette();
    void missingFileAtStartupUsesDefault();
    void camelCasePaletteWorks();
    void focusAndDisabledStatesUsePalette();

private:
    void writeDirect(const QString &path, const QString &json);
    void writeAtomic(const QString &path, const QString &json);

    QPalette m_basePalette;
    QColor m_defaultWindow;
};

void ThemeManagerTest::initTestCase()
{
    m_basePalette = qApp->palette();
    m_defaultWindow = m_basePalette.color(QPalette::Window);
}

void ThemeManagerTest::init()
{
    qApp->setPalette(m_basePalette);
    qApp->setStyleSheet(QString());
}

void ThemeManagerTest::modeDefaultsToSystem()
{
    ThemeManager theme;
    QCOMPARE(theme.mode(), ThemeManager::Mode::System);
}

void ThemeManagerTest::resolveInitialModePrefersCliOverEnv()
{
    QCOMPARE(ThemeManager::resolveInitialMode(QStringLiteral("/cli.json"),
                                              QStringLiteral("/env.json"),
                                              QStringLiteral("prisma")),
             ThemeManager::Mode::Shell);
}

void ThemeManagerTest::resolveInitialModeForcesShellOnCliOrEnv()
{
    QCOMPARE(ThemeManager::resolveInitialMode(QString(), QStringLiteral("/env.json"),
                                              QStringLiteral("system")),
             ThemeManager::Mode::Shell);
    QCOMPARE(ThemeManager::resolveInitialMode(QStringLiteral("/cli.json"), QString(),
                                              QStringLiteral("prisma")),
             ThemeManager::Mode::Shell);
}

void ThemeManagerTest::resolveInitialModeReadsSavedKey()
{
    QCOMPARE(ThemeManager::resolveInitialMode(QString(), QString(),
                                              QStringLiteral("prisma")),
             ThemeManager::Mode::Prisma);
    QCOMPARE(ThemeManager::resolveInitialMode(QString(), QString(), QString()),
             ThemeManager::Mode::System);
}

void ThemeManagerTest::initialModeMigratesLegacyShellFile()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QSettings s(dir.filePath(QStringLiteral("fm.conf")), QSettings::NativeFormat);
    s.setValue(QStringLiteral("theme/file"), QStringLiteral("/tmp/paleta.json"));
    QVERIFY(!s.contains(QStringLiteral("theme/mode")));
    QCOMPARE(ThemeManager::resolveInitialMode(QString(), QString(),
                                              QStringLiteral("shell")),
             ThemeManager::Mode::Shell);
}

void ThemeManagerTest::modeKeyRoundTrip()
{
    QCOMPARE(ThemeManager::modeFromKey(ThemeManager::modeKey(ThemeManager::Mode::System)),
             ThemeManager::Mode::System);
    QCOMPARE(ThemeManager::modeFromKey(ThemeManager::modeKey(ThemeManager::Mode::Shell)),
             ThemeManager::Mode::Shell);
    QCOMPARE(ThemeManager::modeFromKey(ThemeManager::modeKey(ThemeManager::Mode::Prisma)),
             ThemeManager::Mode::Prisma);
    QCOMPARE(ThemeManager::modeFromKey(QStringLiteral("inexistente")),
             ThemeManager::Mode::System);
}

void ThemeManagerTest::systemModeRestoresNativePaletteAndScopesStyleSheet()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("colors.json"));
    writeDirect(path, QStringLiteral("{\"surface\":\"#112233\",\"primary\":\"#445566\"}"));
    ThemeManager theme;
    theme.setShellFile(path);
    QCOMPARE(qApp->palette().color(QPalette::Window), QColor(QStringLiteral("#112233")));
    QVERIFY(!qApp->styleSheet().isEmpty());

    theme.setMode(ThemeManager::Mode::System);
    // Sistema: paleta nativa, mas os controles deste PR continuam estilizados
    // — escopados à barra e aos menus do app, sem reestilizar o resto.
    QVERIFY(qApp->styleSheet().contains(QStringLiteral("QToolBar#navigationToolbar")));
    QVERIFY(qApp->styleSheet().contains(QStringLiteral("border-radius: 8px")));
    QCOMPARE(qApp->palette(), theme.nativePalette());
    QCOMPARE(qApp->palette().color(QPalette::Window), m_defaultWindow);
    QCOMPARE(theme.mode(), ThemeManager::Mode::System);
}

void ThemeManagerTest::nativePaletteFollowsExternalChangesWhileApplied()
{
    ThemeManager theme;
    theme.setPrismaPalette(QStringLiteral(":/theme/nord.json"));
    QPalette external = m_basePalette;
    external.setColor(QPalette::Window, QColor(QStringLiteral("#123456")));
    // Sistema troca a paleta com o app já retematizado. A referência nativa
    // precisa acompanhar, senão voltar para System restauraria a paleta velha.
    qApp->setPalette(external);
    QCOMPARE(theme.nativePalette().color(QPalette::Window),
             QColor(QStringLiteral("#123456")));

    theme.setMode(ThemeManager::Mode::System);
    QCOMPARE(qApp->palette().color(QPalette::Window), QColor(QStringLiteral("#123456")));
}

void ThemeManagerTest::shellSourceSurvivesExternalPaletteChange()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("colors.json"));
    writeDirect(path, QStringLiteral("{\"surface\":\"#112233\",\"primary\":\"#445566\"}"));
    ThemeManager theme;
    theme.setShellFile(path);
    QCOMPARE(qApp->palette().color(QPalette::Window), QColor(QStringLiteral("#112233")));

    QPalette external = m_basePalette;
    external.setColor(QPalette::Window, QColor(QStringLiteral("#abcdef")));
    qApp->setPalette(external);

    // A fonte escolhida continua valendo; a nativa nova fica guardada.
    QCOMPARE(qApp->palette().color(QPalette::Window), QColor(QStringLiteral("#112233")));
    QCOMPARE(theme.nativePalette().color(QPalette::Window), QColor(QStringLiteral("#abcdef")));

    theme.setMode(ThemeManager::Mode::System);
    QCOMPARE(qApp->palette().color(QPalette::Window), QColor(QStringLiteral("#abcdef")));
}

void ThemeManagerTest::prismaSourceSurvivesExternalPaletteChange()
{
    ThemeManager theme;
    theme.setPrismaPalette(QStringLiteral(":/theme/nord.json"));
    QCOMPARE(qApp->palette().color(QPalette::Window), QColor(QStringLiteral("#2e3440")));

    QPalette external = m_basePalette;
    external.setColor(QPalette::Window, QColor(QStringLiteral("#abcdef")));
    qApp->setPalette(external);

    QCOMPARE(qApp->palette().color(QPalette::Window), QColor(QStringLiteral("#2e3440")));
    QCOMPARE(theme.nativePalette().color(QPalette::Window), QColor(QStringLiteral("#abcdef")));

    theme.setMode(ThemeManager::Mode::System);
    QCOMPARE(qApp->palette().color(QPalette::Window), QColor(QStringLiteral("#abcdef")));
}

void ThemeManagerTest::systemModeIgnoresShellFileChanges()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("colors.json"));
    writeDirect(path, QStringLiteral("{\"surface\":\"#112233\",\"primary\":\"#445566\"}"));
    ThemeManager theme;
    theme.setShellFile(path);
    theme.setMode(ThemeManager::Mode::System);
    const QPalette afterSystem = qApp->palette();

    writeAtomic(path, QStringLiteral("{\"surface\":\"#AA0000\",\"primary\":\"#00AA00\"}"));
    QTest::qWait(300);

    QCOMPARE(qApp->palette(), afterSystem);
}

void ThemeManagerTest::switchingBackToSystemStopsWatcher()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("colors.json"));
    writeDirect(path, QStringLiteral("{\"surface\":\"#112233\",\"primary\":\"#445566\"}"));
    ThemeManager theme;
    theme.setShellFile(path);
    theme.setMode(ThemeManager::Mode::Shell);
    writeAtomic(path, QStringLiteral("{\"surface\":\"#AA0000\",\"primary\":\"#00AA00\"}"));
    QTest::qWait(300);
    QCOMPARE(qApp->palette().color(QPalette::Window), QColor(QStringLiteral("#AA0000")));

    theme.setMode(ThemeManager::Mode::System);
    writeAtomic(path, QStringLiteral("{\"surface\":\"#00BB00\",\"primary\":\"#00AA00\"}"));
    QTest::qWait(300);
    QVERIFY(qApp->palette().color(QPalette::Window) != QColor(QStringLiteral("#00BB00")));
}

void ThemeManagerTest::prismaCatalogListsExpectedIds()
{
    const auto catalog = ThemeManager::prismaCatalog();
    QStringList ids;
    for (const auto &info : catalog)
        ids << info.id;
    const QStringList expected = {QStringLiteral("iris-captured"), QStringLiteral("iris-trocada"),
                                  QStringLiteral("angel"), QStringLiteral("catppuccin-mocha"),
                                  QStringLiteral("catppuccin-latte"), QStringLiteral("nord"),
                                  QStringLiteral("tokyo-night"), QStringLiteral("gruvbox")};
    QCOMPARE(ids, expected);
    for (const auto &info : catalog) {
        QVERIFY(QFile::exists(info.path));
        QVERIFY(!info.name.isEmpty());
    }
}

void ThemeManagerTest::prismaPaletteFromResourceApplies()
{
    ThemeManager theme;
    theme.setMode(ThemeManager::Mode::Prisma);
    theme.setPrismaPalette(QStringLiteral(":/theme/nord.json"));
    QVERIFY(qApp->palette().color(QPalette::Window) != m_defaultWindow);
    QVERIFY(!qApp->styleSheet().isEmpty());
}

void ThemeManagerTest::validJsonAppliesPalette()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("colors.json"));
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write("{\"surface\":\"#112233\",\"primary\":\"#445566\"}");
    f.close();

    ThemeManager theme;
    theme.setThemeFile(path);

    QCOMPARE(qApp->palette().color(QPalette::Window), QColor(QStringLiteral("#112233")));
}

void ThemeManagerTest::writeDirect(const QString &path, const QString &json)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(json.toUtf8());
}

void ThemeManagerTest::writeAtomic(const QString &path, const QString &json)
{
    QSaveFile f(path);
    f.setDirectWriteFallback(false);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(json.toUtf8());
    QVERIFY(f.commit());
}

void ThemeManagerTest::invalidJsonKeepsLastPalette()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("colors.json"));
    writeDirect(path, QStringLiteral("{\"surface\":\"#112233\",\"primary\":\"#445566\"}"));

    ThemeManager theme;
    theme.setThemeFile(path);
    QCOMPARE(qApp->palette().color(QPalette::Window), QColor(QStringLiteral("#112233")));

    writeDirect(path, QStringLiteral("{"));
    QTest::qWait(400);
    QCOMPARE(qApp->palette().color(QPalette::Window), QColor(QStringLiteral("#112233")));
}

void ThemeManagerTest::invalidReloadDoesNotEmitDefault()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("colors.json"));
    writeDirect(path, QStringLiteral("{\"surface\":\"#112233\",\"primary\":\"#445566\"}"));

    ThemeManager theme;
    theme.setThemeFile(path);
    QCOMPARE(qApp->palette().color(QPalette::Window), QColor(QStringLiteral("#112233")));

    QSignalSpy applied(&theme, &ThemeManager::themeApplied);
    writeDirect(path, QStringLiteral("{"));
    // Invoca o reload diretamente: prova que o ramo inválido foi executado,
    // independentemente do debounce do QFileSystemWatcher.
    QVERIFY(QMetaObject::invokeMethod(&theme, "reload"));
    QCOMPARE(applied.count(), 0);
    QCOMPARE(qApp->palette().color(QPalette::Window), QColor(QStringLiteral("#112233")));
}

void ThemeManagerTest::missingFileKeepsLastPalette()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("colors.json"));
    writeDirect(path, QStringLiteral("{\"surface\":\"#112233\",\"primary\":\"#445566\"}"));

    ThemeManager theme;
    theme.setThemeFile(path);
    QCOMPARE(qApp->palette().color(QPalette::Window), QColor(QStringLiteral("#112233")));

    QVERIFY(QFile::remove(path));
    QTest::qWait(400);
    QCOMPARE(qApp->palette().color(QPalette::Window), QColor(QStringLiteral("#112233")));

    // O watcher do diretório deve reaplicar quando o arquivo voltar a existir.
    writeDirect(path, QStringLiteral("{\"surface\":\"#abcdef\",\"primary\":\"#445566\"}"));
    QTRY_COMPARE_WITH_TIMEOUT(qApp->palette().color(QPalette::Window),
                              QColor(QStringLiteral("#abcdef")), 2000);
}

void ThemeManagerTest::atomicReplaceAppliesNewPalette()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("colors.json"));
    writeDirect(path, QStringLiteral("{\"surface\":\"#112233\",\"primary\":\"#445566\"}"));

    ThemeManager theme;
    theme.setThemeFile(path);
    QCOMPARE(qApp->palette().color(QPalette::Window), QColor(QStringLiteral("#112233")));

    writeAtomic(path, QStringLiteral("{\"surface\":\"#abcdef\",\"primary\":\"#445566\"}"));
    QTRY_COMPARE_WITH_TIMEOUT(qApp->palette().color(QPalette::Window),
                              QColor(QStringLiteral("#abcdef")), 2000);

    writeAtomic(path, QStringLiteral("{\"surface\":\"#123456\",\"primary\":\"#445566\"}"));
    QTRY_COMPARE_WITH_TIMEOUT(qApp->palette().color(QPalette::Window),
                              QColor(QStringLiteral("#123456")), 2000);
}

void ThemeManagerTest::missingFileAtStartupUsesDefault()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    ThemeManager theme;
    theme.setThemeFile(dir.filePath(QStringLiteral("nao-existe.json")));
    QCOMPARE(qApp->palette().color(QPalette::Window), m_defaultWindow);
}

void ThemeManagerTest::camelCasePaletteWorks()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("ryoku-colors.json"));
    writeDirect(path, QStringLiteral("{\"surface\":\"#123456\",\"onSurface\":\"#654321\","
                                     "\"primaryContainer\":\"#abcdef\"}"));

    ThemeManager theme;
    theme.setThemeFile(path);

    QCOMPARE(qApp->palette().color(QPalette::Window), QColor(QStringLiteral("#123456")));
    QVERIFY(qApp->styleSheet().contains(QStringLiteral("#abcdef")));
}

void ThemeManagerTest::focusAndDisabledStatesUsePalette()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("colors.json"));
    writeDirect(path, QStringLiteral("{\"surface\":\"#112233\",\"onSurface\":\"#445566\","
                                     "\"primary\":\"#778899\",\"onPrimary\":\"#aabbcc\"}"));

    ThemeManager theme;
    theme.setThemeFile(path);
    const QString qss = qApp->styleSheet();
    const QPalette p = qApp->palette();

    const auto hasRuleWith = [&qss](const QString &selector, const QString &color) {
        const int at = qss.indexOf(selector);
        return at >= 0 && qss.mid(at, 240).contains(color);
    };
    QVERIFY2(hasRuleWith(QStringLiteral("QTreeView:focus"),
                         p.color(QPalette::Highlight).name()),
             qPrintable(qss));
    QVERIFY2(hasRuleWith(QStringLiteral("QListView:focus"),
                         p.color(QPalette::Highlight).name()),
             qPrintable(qss));
    QVERIFY2(hasRuleWith(QStringLiteral("QMenu::item:disabled"),
                         p.color(QPalette::Disabled, QPalette::Text).name(QColor::HexArgb)),
             qPrintable(qss));
    QVERIFY2(hasRuleWith(QStringLiteral("QPushButton:disabled"),
                         p.color(QPalette::Disabled, QPalette::ButtonText).name(QColor::HexArgb)),
             qPrintable(qss));
    QVERIFY(qss.contains(p.color(QPalette::HighlightedText).name()));

    // JSON inválido não pode trocar a paleta nem as regras já aplicadas.
    const QString before = qApp->styleSheet();
    writeDirect(path, QStringLiteral("{"));
    QVERIFY(QMetaObject::invokeMethod(&theme, "reload"));
    QCOMPARE(qApp->styleSheet(), before);
    QCOMPARE(qApp->palette().color(QPalette::Window), QColor(QStringLiteral("#112233")));
}

QTEST_MAIN(ThemeManagerTest)
#include "theme_manager_test.moc"
