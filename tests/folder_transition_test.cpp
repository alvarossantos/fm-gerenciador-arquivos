#include "FileTab.h"
#include "PrismaMotion.h"
#include "PrismaStyle.h"

#include <QDir>
#include <QFile>
#include <QGraphicsOpacityEffect>
#include <QModelIndex>
#include <QPropertyAnimation>
#include <QTemporaryDir>
#include <QtTest>

using namespace PrismaMotion;

class FolderTransitionTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void enteringFolderFadesAndFinishes();
    void sameFolderDoesNotAnimate();
    void fastNavigationKeepsOnlyCurrentDestination();
    void motionOffHasNoEffect();
    void cleanupTestCase();

private:
    bool makeTree(const QString &root, const QString &path, QString *out);
};

void FolderTransitionTest::initTestCase()
{
    qputenv("PRISMA_NO_ANIMATIONS", QByteArray());
    setPreferenceEnabled(true);
    setProbe(nullptr);
}

bool FolderTransitionTest::makeTree(const QString &root, const QString &path, QString *out)
{
    const QString full = root + QLatin1Char('/') + path;
    if (!QDir().mkpath(full))
        return false;
    QFile f(full + QStringLiteral("/arquivo.txt"));
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write("x");
    *out = full;
    return true;
}

QGraphicsOpacityEffect *currentEffect(FileTab &tab)
{
    const QList<QGraphicsOpacityEffect *> effects =
        tab.findChildren<QGraphicsOpacityEffect *>();
    return effects.isEmpty() ? nullptr : effects.first();
}

void FolderTransitionTest::enteringFolderFadesAndFinishes()
{
    QTemporaryDir home;
    QVERIFY(home.isValid());
    QString a, b;
    QVERIFY(makeTree(home.path(), QStringLiteral("pasta-a"), &a));
    QVERIFY(makeTree(home.path(), QStringLiteral("pasta-b"), &b));

    FileTab tab(a);
    tab.resize(600, 400);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    QTest::qWait(300); // fade da abertura inicial conclui

    tab.goTo(b);
    QVERIFY2(tab.currentDirectory() == b, "navegação não trocou a pasta");

    // Efeito aplicado na view de arquivos, começando em 0.
    QGraphicsOpacityEffect *effect = currentEffect(tab);
    QVERIFY2(effect, "fade de entrada não aplicado");
    QCOMPARE(effect->opacity(), 0.0);

    // Interação não é bloqueada: a view continua visível e habitada.
    QTest::qWait(60);
    QVERIFY(effect->opacity() > 0.0);
    QVERIFY(tab.isVisible());

    // Termina dentro da duração do token e o efeito é retirado.
    QTest::qWait(PrismaStyle::durationFolder() + 250);
    QVERIFY(currentEffect(tab) == nullptr || currentEffect(tab)->opacity() == 1.0);
}

void FolderTransitionTest::sameFolderDoesNotAnimate()
{
    QTemporaryDir home;
    QVERIFY(home.isValid());
    QString a;
    QVERIFY(makeTree(home.path(), QStringLiteral("mesma"), &a));

    FileTab tab(a);
    tab.resize(600, 400);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    QTest::qWait(300);

    QVERIFY(currentEffect(tab) == nullptr);
    tab.goTo(a); // mesmo caminho: sem transição
    QTest::qWait(120);
    QGraphicsOpacityEffect *effect = currentEffect(tab);
    QVERIFY2(effect == nullptr || effect->opacity() == 1.0,
             "atualização da mesma pasta não deve animar");
    QTest::qWait(300);
    QVERIFY(currentEffect(tab) == nullptr);
}

void FolderTransitionTest::fastNavigationKeepsOnlyCurrentDestination()
{
    QTemporaryDir home;
    QVERIFY(home.isValid());
    QString a, b, c;
    QVERIFY(makeTree(home.path(), QStringLiteral("rapida-a"), &a));
    QVERIFY(makeTree(home.path(), QStringLiteral("rapida-b"), &b));
    QVERIFY(makeTree(home.path(), QStringLiteral("rapida-c"), &c));

    FileTab tab(a);
    tab.resize(600, 400);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    QTest::qWait(300);

    tab.goTo(b);
    QTest::qWait(40);
    tab.goTo(c); // interrompe a anterior
    QTest::qWait(400);

    QCOMPARE(tab.currentDirectory(), c);
    // Nenhum efeito pendente: a animação anterior foi interrompida.
    QGraphicsOpacityEffect *effect = currentEffect(tab);
    QVERIFY(effect == nullptr || qFuzzyCompare(effect->opacity(), 1.0));
    QTest::qWait(300);
    QVERIFY(currentEffect(tab) == nullptr);
}

void FolderTransitionTest::motionOffHasNoEffect()
{
    QTemporaryDir home;
    QVERIFY(home.isValid());
    QString a, b;
    QVERIFY(makeTree(home.path(), QStringLiteral("off-a"), &a));
    QVERIFY(makeTree(home.path(), QStringLiteral("off-b"), &b));

    setPreferenceEnabled(false);
    FileTab tab(a);
    tab.resize(600, 400);
    tab.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tab));
    tab.goTo(b);
    QTest::qWait(200);
    QCOMPARE(tab.currentDirectory(), b);
    QVERIFY2(currentEffect(tab) == nullptr,
             "com animação desligada não pode haver efeito de fade");
    setPreferenceEnabled(true);
}

void FolderTransitionTest::cleanupTestCase()
{
    setPreferenceEnabled(true);
    setProbe(nullptr);
    qputenv("PRISMA_NO_ANIMATIONS", QByteArray());
}

QTEST_MAIN(FolderTransitionTest)

#include "folder_transition_test.moc"