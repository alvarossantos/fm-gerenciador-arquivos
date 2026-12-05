#include "PrismaMotion.h"
#include "PrismaStyle.h"
#include "PrismaToolButton.h"

#include <QHBoxLayout>
#include <QMenu>
#include <QWidget>
#include <QtTest>

using namespace PrismaMotion;

class ToolButtonStateTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void hoverAnimatesToFull();
    void hoverReturnsAfterLeave();
    void activePersistsWithoutPointer();
    void menuOpenCountsAsActive();
    void disabledMotionJumpsToFinalState();
    void geometryTokensApplied();
    void cleanupTestCase();
};

void ToolButtonStateTest::initTestCase()
{
    qputenv("PRISMA_NO_ANIMATIONS", QByteArray());
    setPreferenceEnabled(true);
    setProbe(nullptr);
}

void ToolButtonStateTest::hoverAnimatesToFull()
{
    PrismaToolButton button;
    button.resize(80, PrismaStyle::buttonMinHeight());
    button.show();
    QVERIFY(QTest::qWaitForWindowExposed(&button));

    QCOMPARE(button.hoverProgress(), 0.0);
    QTest::mouseMove(&button, QPoint(button.width() / 2, button.height() / 2));
    // Destaque perceptível já no primeiro quadro: em poucos ms > 0.
    QTest::qWait(30);
    QVERIFY(button.hoverProgress() > 0.0);
    // E completa dentro da duração do token.
    QTest::qWait(200);
    QCOMPARE(button.hoverProgress(), 1.0);
}

void ToolButtonStateTest::hoverReturnsAfterLeave()
{
    // O leave só é sintetizado quando o ponteiro passa por cima de outro
    // widget: dois botões lado a lado no mesmo pai.
    QWidget host;
    QHBoxLayout layout(&host);
    PrismaToolButton button;
    PrismaToolButton other;
    layout.addWidget(&button);
    layout.addWidget(&other);
    host.resize(240, PrismaStyle::buttonMinHeight());
    host.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host));

    QTest::mouseMove(&button, QPoint(button.width() / 2, button.height() / 2));
    QTest::qWait(250);
    QCOMPARE(button.hoverProgress(), 1.0);

    QTest::mouseMove(&other, QPoint(other.width() / 2, other.height() / 2));
    QTest::qWait(300);
    QCOMPARE(button.hoverProgress(), 0.0);
}

void ToolButtonStateTest::activePersistsWithoutPointer()
{
    PrismaToolButton button;
    button.setCheckable(true);
    button.resize(80, PrismaStyle::buttonMinHeight());
    button.show();
    QVERIFY(QTest::qWaitForWindowExposed(&button));

    button.setChecked(true);
    QTest::qWait(250);
    QCOMPARE(button.activeProgress(), 1.0);
    QVERIFY(button.isActive());

    // Ponteiro fora: o estado ativo permanece.
    QTest::mouseMove(&button, QPoint(-40, -40));
    QTest::qWait(250);
    QCOMPARE(button.activeProgress(), 1.0);

    button.setChecked(false);
    QTest::qWait(250);
    QCOMPARE(button.activeProgress(), 0.0);
}

void ToolButtonStateTest::menuOpenCountsAsActive()
{
    PrismaToolButton button;
    QMenu *menu = new QMenu(&button);
    menu->addAction(QStringLiteral("Item"));
    button.setMenu(menu);
    button.setPopupMode(QToolButton::InstantPopup);
    button.resize(120, PrismaStyle::buttonMinHeight());
    button.show();
    QVERIFY(QTest::qWaitForWindowExposed(&button));

    QCOMPARE(button.activeProgress(), 0.0);
    menu->popup(button.mapToGlobal(QPoint(0, button.height())));
    QVERIFY(menu->isVisible());
    QTest::qWait(250);
    QCOMPARE(button.activeProgress(), 1.0);

    menu->close();
    QTest::qWait(250);
    QCOMPARE(button.activeProgress(), 0.0);
}

void ToolButtonStateTest::disabledMotionJumpsToFinalState()
{
    setPreferenceEnabled(false);
    PrismaToolButton button;
    button.setCheckable(true);
    button.resize(80, PrismaStyle::buttonMinHeight());
    button.show();
    QVERIFY(QTest::qWaitForWindowExposed(&button));

    button.setChecked(true);
    QCOMPARE(button.activeProgress(), 1.0);   // imediato, sem animação

    QTest::mouseMove(&button, QPoint(button.width() / 2, button.height() / 2));
    QCOMPARE(button.hoverProgress(), 1.0);    // hover pronto no primeiro quadro

    // Foco continua desenhando (não depende de animação).
    button.setFocus();
    QVERIFY(button.hasFocus());
    button.grab(); // renderiza sem crash com o contorno de foco
}

void ToolButtonStateTest::geometryTokensApplied()
{
    PrismaToolButton button;
    button.resize(80, PrismaStyle::buttonMinHeight());
    QCOMPARE(button.minimumHeight(), PrismaStyle::buttonMinHeight());
    QCOMPARE(button.width(), 80);
    QCOMPARE(button.height(), PrismaStyle::buttonMinHeight());
    QCOMPARE(PrismaStyle::radiusControl(), 8);
    QCOMPARE(PrismaStyle::radiusMenuItem(), 6);
}

void ToolButtonStateTest::cleanupTestCase()
{
    setPreferenceEnabled(true);
    setProbe(nullptr);
    qputenv("PRISMA_NO_ANIMATIONS", QByteArray());
}

QTEST_MAIN(ToolButtonStateTest)

#include "toolbutton_state_test.moc"