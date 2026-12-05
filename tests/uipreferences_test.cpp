#include <QtTest>

#include <functional>

#include <QScopeGuard>
#include <QSettings>
#include <QTemporaryDir>

#include "AppSettings.h"
#include "UiPreferences.h"

class UiPreferencesTest : public QObject {
    Q_OBJECT
private slots:
    void defaultsMatchMockups();
    void missingKeyUsesSelectedPreset();
    void animationsPreferenceRoundTrips();
    void invalidValuesFallBackToPreset();
    void normalizeColumnsSanitizes();
    void roundTrip();
    void themePreferencesRoundTrip();
};

namespace {

struct TempConfig {
    QTemporaryDir dir;
    QByteArray previous = qgetenv("XDG_CONFIG_HOME");
    QScopeGuard<std::function<void()>> restore;

    TempConfig()
        : restore([this] { qputenv("XDG_CONFIG_HOME", previous); })
    {
        QVERIFY2(dir.isValid(), "diretório temporário de config inválido");
        qputenv("XDG_CONFIG_HOME", dir.path().toUtf8());
    }
};

} // namespace

void UiPreferencesTest::defaultsMatchMockups()
{
    const UiPreferences compact = defaultUiPreferences(UiPreset::Compact);
    QCOMPARE(compact.density, 0);
    QCOMPARE(compact.iconSize, 32);
    QCOMPARE(compact.columns, QStringList{QStringLiteral("0")});
    QCOMPARE(compact.preview, false);
    QCOMPARE(compact.gridSize, false);
    QCOMPARE(compact.gridDate, false);

    const QStringList allColumns{QStringLiteral("0"), QStringLiteral("1"),
                                 QStringLiteral("2"), QStringLiteral("3")};
    const UiPreferences balanced = defaultUiPreferences(UiPreset::Balanced);
    QCOMPARE(balanced.density, 1);
    QCOMPARE(balanced.iconSize, 48);
    QCOMPARE(balanced.columns, allColumns);
    QCOMPARE(balanced.preview, false);
    QCOMPARE(balanced.gridSize, false);
    QCOMPARE(balanced.gridDate, false);

    const UiPreferences advanced = defaultUiPreferences(UiPreset::Advanced);
    QCOMPARE(advanced.density, 2);
    QCOMPARE(advanced.iconSize, 64);
    QCOMPARE(advanced.columns, allColumns);
    QCOMPARE(advanced.preview, true);
    QCOMPARE(advanced.gridSize, false);
    QCOMPARE(advanced.gridDate, false);
}

void UiPreferencesTest::animationsPreferenceRoundTrips()
{
    TempConfig config;
    QSettings settings(AppSettings::organization(), AppSettings::application());

    // Padrão: animações ligadas.
    QCOMPARE(loadUiPreferences(settings).animations, true);

    UiPreferences off = loadUiPreferences(settings);
    off.animations = false;
    saveUiPreferences(settings, off);
    QCOMPARE(settings.value(QLatin1String("ui/animations")).toBool(), false);
    QCOMPARE(loadUiPreferences(settings).animations, false);

    UiPreferences on = loadUiPreferences(settings);
    on.animations = true;
    saveUiPreferences(settings, on);
    QCOMPARE(loadUiPreferences(settings).animations, true);
}

void UiPreferencesTest::missingKeyUsesSelectedPreset()
{
    TempConfig config;
    QSettings settings(AppSettings::organization(), AppSettings::application());

    settings.setValue(QStringLiteral("ui/preset"), QStringLiteral("compact"));
    QVERIFY(!settings.contains(QStringLiteral("ui/iconSize")));
    QCOMPARE(loadUiPreferences(settings).iconSize, 32);

    settings.setValue(QStringLiteral("ui/preset"), QStringLiteral("advanced"));
    QVERIFY(!settings.contains(QStringLiteral("ui/preview")));
    QVERIFY(loadUiPreferences(settings).preview);

    QVERIFY(!settings.contains(QStringLiteral("ui/gridSize")));
    QVERIFY(!settings.contains(QStringLiteral("ui/gridDate")));
    const UiPreferences withoutLegends = loadUiPreferences(settings);
    QCOMPARE(withoutLegends.gridSize, false);
    QCOMPARE(withoutLegends.gridDate, false);
}

void UiPreferencesTest::invalidValuesFallBackToPreset()
{
    TempConfig config;
    QSettings settings(AppSettings::organization(), AppSettings::application());
    settings.setValue(QStringLiteral("ui/preset"), QStringLiteral("balanced"));
    settings.setValue(QStringLiteral("ui/density"), 99);
    settings.setValue(QStringLiteral("ui/columns"),
                      QStringList{QStringLiteral("0"), QStringLiteral("9")});

    const UiPreferences loaded = loadUiPreferences(settings);
    QCOMPARE(loaded.density, 1);
    QCOMPARE(loaded.columns, QStringList{QStringLiteral("0")});
}

void UiPreferencesTest::normalizeColumnsSanitizes()
{
    const QStringList onlyName{QStringLiteral("0")};
    const QStringList nameSizeType{QStringLiteral("0"), QStringLiteral("1"),
                                   QStringLiteral("2")};

    QCOMPARE(normalizeColumns({QStringLiteral("0"), QStringLiteral("0"), QStringLiteral("9")},
                              UiPreset::Balanced),
             onlyName);
    QCOMPARE(normalizeColumns({QStringLiteral("1"), QStringLiteral("2")}, UiPreset::Balanced),
             nameSizeType);
    QCOMPARE(normalizeColumns({}, UiPreset::Compact),
             defaultUiPreferences(UiPreset::Compact).columns);
}

void UiPreferencesTest::roundTrip()
{
    TempConfig config;
    UiPreferences prefs = defaultUiPreferences(UiPreset::Advanced);
    prefs.density = 0;
    prefs.iconSize = 32;
    prefs.columns = QStringList{QStringLiteral("0"), QStringLiteral("2")};
    prefs.preview = false;
    prefs.gridSize = true;
    prefs.gridDate = true;

    QSettings settings(AppSettings::organization(), AppSettings::application());
    saveUiPreferences(settings, prefs);
    const UiPreferences loaded = loadUiPreferences(settings);

    QCOMPARE(loaded.preset, UiPreset::Advanced);
    QCOMPARE(loaded.density, 0);
    QCOMPARE(loaded.iconSize, 32);
    QCOMPARE(loaded.columns, prefs.columns);
    QCOMPARE(loaded.preview, false);
    QCOMPARE(loaded.gridSize, true);
    QCOMPARE(loaded.gridDate, true);
}

void UiPreferencesTest::themePreferencesRoundTrip()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QSettings s(dir.filePath(QStringLiteral("uipref.conf")), QSettings::NativeFormat);
    UiPreferences prefs = defaultUiPreferences(UiPreset::Balanced);
    QCOMPARE(prefs.themeMode, ThemeModePref::System);

    prefs.themeMode = ThemeModePref::Prisma;
    prefs.prismaPalette = QStringLiteral("nord");
    saveUiPreferences(s, prefs);
    UiPreferences loaded = loadUiPreferences(s);
    QCOMPARE(loaded.themeMode, ThemeModePref::Prisma);
    QCOMPARE(loaded.prismaPalette, QStringLiteral("nord"));

    prefs.themeMode = ThemeModePref::Shell;
    prefs.prismaPalette.clear();
    saveUiPreferences(s, prefs);
    loaded = loadUiPreferences(s);
    QCOMPARE(loaded.themeMode, ThemeModePref::Shell);
    QVERIFY(loaded.prismaPalette.isEmpty());
}

QTEST_MAIN(UiPreferencesTest)
#include "uipreferences_test.moc"
