#include "PrismaMotion.h"
#include "PrismaStyle.h"

#include <QPalette>
#include <QSignalSpy>
#include <QtTest>

using namespace PrismaMotion;
using namespace PrismaStyle;

class PrismaStyleTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void motionGateCombinesPreferenceProbeAndEnv();
    void motionForcedOffWins();
    void tokensHaveExpectedValues();
    void contrastMeetsWcagForLightAndDark();
    void styleSheetCarriesTokensAndScopes();
    void cleanupTestCase();

private:
    QPalette light() const;
    QPalette dark() const;
};

void PrismaStyleTest::initTestCase()
{
    qputenv("PRISMA_NO_ANIMATIONS", QByteArray());
}

void PrismaStyleTest::motionGateCombinesPreferenceProbeAndEnv()
{
    const auto restore = qScopeGuard([] {
        setPreferenceEnabled(true);
        setProbe(nullptr);
        qputenv("PRISMA_NO_ANIMATIONS", QByteArray());
    });

    setPreferenceEnabled(true);
    setProbe(nullptr);
    QVERIFY(enabled());

    setPreferenceEnabled(false);
    QVERIFY(!enabled());       // preferência desliga
    setPreferenceEnabled(true);

    setProbe([] { return false; });
    QVERIFY(!enabled());       // ambiente desliga
    setProbe([] { return true; });
    QVERIFY(enabled());

    qputenv("PRISMA_NO_ANIMATIONS", "1");
    QVERIFY(forcedOff());
    QVERIFY(!enabled());       // env vence sobre tudo
}

void PrismaStyleTest::motionForcedOffWins()
{
    const auto restore = qScopeGuard([] {
        setPreferenceEnabled(true);
        setProbe(nullptr);
        qputenv("PRISMA_NO_ANIMATIONS", QByteArray());
    });

    setPreferenceEnabled(true);
    setProbe([] { return true; });
    qputenv("PRISMA_NO_ANIMATIONS", "yes");
    QVERIFY(!enabled());
}

void PrismaStyleTest::tokensHaveExpectedValues()
{
    QCOMPARE(radiusControl(), 8);
    QCOMPARE(radiusMenuItem(), 6);
    QCOMPARE(buttonMinHeight(), 32);
    QCOMPARE(durationHover(), 120);
    QCOMPARE(durationHoverOut(), 100);
    QCOMPARE(durationFolder(), 140);
    // Raio do item é concêntrico com o do menu (8 − 2 de padding visual).
    QVERIFY(radiusMenuItem() < radiusControl());
    // Saída do hover mais curta que a entrada.
    QVERIFY(durationHoverOut() < durationHover());
    QVERIFY(durationFolder() < 200);
}

void PrismaStyleTest::contrastMeetsWcagForLightAndDark()
{
    for (const QPalette &p : {light(), dark()}) {
        const Colors c = colorsFor(p);
        // Fundo de estado contra a superfície: pelo menos 1.12 (perceptível).
        QVERIFY2(contrastRatio(c.hover, c.surface) >= 1.12,
                 qPrintable(QStringLiteral("hover pouco visível: %1")
                            .arg(contrastRatio(c.hover, c.surface))));
        // Texto sobre o ativo: 3:1 para componentes, mas miramos 4,5:1
        // porque o ativo carrega ícones + texto.
        QVERIFY2(contrastRatio(c.activeText, c.active) >= 3.0,
                 qPrintable(QStringLiteral("texto sobre ativo abaixo de 3:1: %1")
                            .arg(contrastRatio(c.activeText, c.active))));
        // Ativo contra a superfície: estado clicável/identificável.
        QVERIFY2(contrastRatio(c.active, c.surface) >= 1.5,
                 qPrintable(QStringLiteral("ativo pouco distinto do fundo: %1")
                            .arg(contrastRatio(c.active, c.surface))));
    }
}

void PrismaStyleTest::styleSheetCarriesTokensAndScopes()
{
    for (const QPalette &p : {light(), dark()}) {
        const QString loose = controlsStyleSheet(p, /*scoped=*/false);
        QVERIFY2(loose.contains(QStringLiteral("QToolBar QToolButton")),
                 qPrintable(loose));
        QVERIFY2(loose.contains(QStringLiteral("border-radius: 8px")),
                 qPrintable(loose));
        QVERIFY2(loose.contains(QStringLiteral("min-height: 32px")),
                 qPrintable(loose));
        QVERIFY2(loose.contains(QStringLiteral("QMenu::item {")), qPrintable(loose));
        QVERIFY2(loose.contains(QStringLiteral("border-radius: 6px")),
                 qPrintable(loose));

        const QString scoped = controlsStyleSheet(p, /*scoped=*/true);
        QVERIFY2(scoped.contains(QStringLiteral("QToolBar#navigationToolbar QToolButton")),
                 qPrintable(scoped));
        QVERIFY2(!scoped.contains(QStringLiteral("QToolBar QToolButton")),
                 "modo Sistema não deve estilizar toda toolbar do sistema");
    }
}

void PrismaStyleTest::cleanupTestCase()
{
    setPreferenceEnabled(true);
    setProbe(nullptr);
    qputenv("PRISMA_NO_ANIMATIONS", QByteArray());
}

QPalette PrismaStyleTest::light() const
{
    QPalette p;
    p.setColor(QPalette::Window, QColor(250, 250, 250));
    p.setColor(QPalette::WindowText, QColor(20, 20, 20));
    p.setColor(QPalette::AlternateBase, QColor(235, 235, 235));
    p.setColor(QPalette::Highlight, QColor(0, 90, 200));
    p.setColor(QPalette::HighlightedText, QColor(255, 255, 255));
    p.setColor(QPalette::Mid, QColor(180, 180, 180));
    return p;
}

QPalette PrismaStyleTest::dark() const
{
    QPalette p;
    p.setColor(QPalette::Window, QColor(30, 30, 32));
    p.setColor(QPalette::WindowText, QColor(235, 235, 235));
    p.setColor(QPalette::AlternateBase, QColor(48, 48, 52));
    p.setColor(QPalette::Highlight, QColor(120, 170, 255));
    p.setColor(QPalette::HighlightedText, QColor(15, 20, 30));
    p.setColor(QPalette::Mid, QColor(90, 90, 95));
    return p;
}

QTEST_GUILESS_MAIN(PrismaStyleTest)

#include "prisma_style_test.moc"