#include "MenuHoverStyle.h"
#include "PrismaMotion.h"
#include "PrismaStyle.h"

#include <QAction>
#include <QMenu>
#include <QStyleOptionMenuItem>
#include <QTest>
#include <QVariantAnimation>

using namespace PrismaMotion;

class MenuHoverTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void hoverAnimatedHighlight();
    void highlightReturnsAfterLeave();
    void keyboardSelectionAlsoHighlights();
    void parentStaysHighlightedWhileSubmenuOpen();
    void disabledMotionIsImmediate();
    void escapeStillClosesMenu();
    void cleanupTestCase();

private:
    QMenu *makeMenu();
};

void MenuHoverTest::initTestCase()
{
    qputenv("PRISMA_NO_ANIMATIONS", QByteArray());
    setPreferenceEnabled(true);
    setProbe(nullptr);
}

QMenu *MenuHoverTest::makeMenu()
{
    // Um QMenu por teste: o estilo guarda o progresso por (menu, ação).
    auto *menu = new QMenu;
    menu->setObjectName(QStringLiteral("themeMenuTest"));
    menu->setStyle(new MenuHoverStyle(menu->style()));
    menu->addAction(QStringLiteral("Primeiro"));
    QAction *sub = menu->addAction(QStringLiteral("Com submenu"));
    QMenu *child = new QMenu(menu);
    child->addAction(QStringLiteral("Filho A"));
    child->addAction(QStringLiteral("Filho B"));
    sub->setMenu(child);
    menu->addAction(QStringLiteral("Separador acima"))->setSeparator(true);
    menu->addAction(QStringLiteral("Último"));
    return menu;
}

void MenuHoverTest::hoverAnimatedHighlight()
{
    QMenu *menu = makeMenu();
    auto *style = qobject_cast<MenuHoverStyle *>(menu->style());
    QVERIFY(style);
    menu->show();
    QVERIFY(QTest::qWaitForWindowExposed(menu));

    // Sem ponteiro nem teclado, nenhum item começa destacado.
    QAction *first = menu->actions().first();
    QAction *last = menu->actions().last();
    QCOMPARE(style->progress(menu, first), 0.0);
    QCOMPARE(style->progress(menu, last), 0.0);

    const QRect r = menu->actionGeometry(last);
    QTest::mouseMove(menu, r.center());
    QTest::qWait(30);
    QVERIFY2(style->progress(menu, last) > 0.0,
             "destaque deve nascer no primeiro quadro");
    QTest::qWait(250);
    QCOMPARE(style->progress(menu, last), 1.0);
}

void MenuHoverTest::highlightReturnsAfterLeave()
{
    QMenu *menu = makeMenu();
    auto *style = qobject_cast<MenuHoverStyle *>(menu->style());
    menu->show();
    QVERIFY(QTest::qWaitForWindowExposed(menu));

    QAction *first = menu->actions().first();
    QAction *last = menu->actions().last();
    const QRect r = menu->actionGeometry(first);
    QTest::mouseMove(menu, r.center());
    QTest::qWait(300);
    QCOMPARE(style->progress(menu, first), 1.0);

    QTest::mouseMove(menu, menu->actionGeometry(last).center());
    QTest::qWait(300);
    QCOMPARE(style->progress(menu, first), 0.0);
    QCOMPARE(style->progress(menu, last), 1.0);
}

void MenuHoverTest::keyboardSelectionAlsoHighlights()
{
    QMenu *menu = makeMenu();
    auto *style = qobject_cast<MenuHoverStyle *>(menu->style());
    menu->show();
    QVERIFY(QTest::qWaitForWindowExposed(menu));

    QAction *second = menu->actions().at(1);
    menu->setActiveAction(second);
    QTest::qWait(30);
    QVERIFY(style->progress(menu, second) > 0.0);
    QTest::qWait(250);
    QCOMPARE(style->progress(menu, second), 1.0);
}

void MenuHoverTest::parentStaysHighlightedWhileSubmenuOpen()
{
    QMenu *menu = makeMenu();
    auto *style = qobject_cast<MenuHoverStyle *>(menu->style());
    menu->show();
    QVERIFY(QTest::qWaitForWindowExposed(menu));

    QAction *withSub = nullptr;
    for (QAction *a : menu->actions()) {
        if (a->menu()) {
            withSub = a;
            break;
        }
    }
    QVERIFY(withSub);

    // Abre o submenu pela posição do item pai (como o ponteiro faria).
    const QRect r = menu->actionGeometry(withSub);
    QTest::mouseMove(menu, r.center());
    QTest::qWait(400);
    QCOMPARE(style->progress(menu, withSub), 1.0);

    withSub->menu()->popup(menu->mapToGlobal(r.bottomLeft()));
    QVERIFY(withSub->menu()->isVisible());
    QTest::qWait(250);
    // Item pai segue destacado com o submenu aberto.
    QCOMPARE(style->progress(menu, withSub), 1.0);
    withSub->menu()->close();
}

void MenuHoverTest::disabledMotionIsImmediate()
{
    setPreferenceEnabled(false);
    QMenu *menu = makeMenu();
    auto *style = qobject_cast<MenuHoverStyle *>(menu->style());
    menu->show();
    QVERIFY(QTest::qWaitForWindowExposed(menu));

    QAction *first = menu->actions().first();
    menu->setActiveAction(first);
    menu->repaint();
    QCOMPARE(style->progress(menu, first), 1.0);
}

void MenuHoverTest::escapeStillClosesMenu()
{
    QMenu *menu = makeMenu();
    menu->show();
    QVERIFY(QTest::qWaitForWindowExposed(menu));
    QTest::keyClick(menu, Qt::Key_Escape);
    QVERIFY(!menu->isVisible());
}

void MenuHoverTest::cleanupTestCase()
{
    setPreferenceEnabled(true);
    setProbe(nullptr);
    qputenv("PRISMA_NO_ANIMATIONS", QByteArray());
}

QTEST_MAIN(MenuHoverTest)

#include "menu_hover_test.moc"