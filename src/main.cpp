#include "MainWindow.h"
#include "ThemeManager.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QElapsedTimer>
#include <QProcess>
#include <QSettings>
#include <QStyleFactory>

#include <cstdio>

int main(int argc, char *argv[])
{
    QElapsedTimer elapsed;
    elapsed.start();

    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("fm"));
    QApplication::setDesktopFileName(QStringLiteral("fm"));
    // Fusion respeita 100% a QPalette, que é o que o tema da shell altera.
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Gerenciador de arquivos"));
    parser.addHelpOption();
    parser.addPositionalArgument(QStringLiteral("pasta"), QStringLiteral("Pasta inicial"), QStringLiteral("[pasta]"));
    QCommandLineOption themeOpt({QStringLiteral("t"), QStringLiteral("theme-file")},
                                QStringLiteral("JSON com as cores da shell"), QStringLiteral("arquivo"));
    parser.addOption(themeOpt);
    QCommandLineOption benchOpt(QStringLiteral("bench"),
                                QStringLiteral("Mede até a primeira pintura e sai"));
    parser.addOption(benchOpt);
    parser.process(app);

    // Modo de tema: migração única de instalações antigas (theme/file sem
    // theme/mode => Shell); CLI/env forçam Shell nesta execução sem gravar o
    // modo salvo; sem nada disso, o modo salvo vale (nova instalação = System).
    QSettings s(QStringLiteral("fm"), QStringLiteral("fm"));
    const QString cliFile = parser.value(themeOpt);
    const QString envFile = qEnvironmentVariable("FM_THEME_FILE");
    if (!s.contains(QStringLiteral("theme/mode")) && s.contains(QStringLiteral("theme/file")))
        s.setValue(QStringLiteral("theme/mode"), QStringLiteral("shell"));
    const QString shellFile = !cliFile.isEmpty() ? cliFile
                              : !envFile.isEmpty() ? envFile
                              : s.value(QStringLiteral("theme/file")).toString();

    const ThemeManager::Mode initialMode = ThemeManager::resolveInitialMode(
        cliFile, envFile, s.value(QStringLiteral("theme/mode")).toString());
    ThemeManager theme;
    theme.setMode(initialMode);
    // Só a fonte shell é ativada quando o modo efetivo é Shell. Ativar por ter
    // um theme/file salvo sobrescreveria System/Prisma escolhidos no menu.
    if (initialMode == ThemeManager::Mode::Shell && !shellFile.isEmpty())
        theme.setShellFile(shellFile);

    const QStringList args = parser.positionalArguments();
    MainWindow w(args.isEmpty() ? QDir::homePath() : args.first());
    // setThemeFile marca o modo Shell na janela (não persiste): CLI/env valem
    // nesta execução sem gravar por cima do modo salvo.
    if (initialMode == ThemeManager::Mode::Shell)
        w.setThemeFile(shellFile);
    w.setThemeManager(&theme);
    QObject::connect(&w, &MainWindow::newWindowRequested, &w, [](const QStringList &args) {
        QProcess child;
        child.setProgram(QCoreApplication::applicationFilePath());
        child.setArguments(args);
        child.setProcessEnvironment(MainWindow::newWindowEnvironment());
        child.startDetached();
    });
    w.setBenchMode(parser.isSet(benchOpt));
    QObject::connect(&w, &MainWindow::firstPaint, &w, [&elapsed] {
        std::fprintf(stderr, "tempo até a primeira pintura: %lld ms\n",
                     static_cast<long long>(elapsed.elapsed()));
    });
    w.show();
    return app.exec();
}
