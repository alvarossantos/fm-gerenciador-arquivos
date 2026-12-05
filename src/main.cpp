#include "AppSettings.h"
#include "MainWindow.h"
#include "PrismaMotion.h"
#include "SettingsMigration.h"
#include "ThemeManager.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QElapsedTimer>
#include <QMessageBox>
#include <QProcess>
#include <QSettings>
#include <QStyleFactory>

#include <cstdio>

// Migração do perfil fm -> prisma antes de qualquer leitura/gravação de
// preferências. Falhar aqui é intencional: iniciar com preferências vazias (ou
// gravar o que seria uma migração incompleta) é pior do que não iniciar.
// Retorna false quando o usuário desistiu.
static bool migrateProfileOrAskToRetry()
{
    for (;;) {
        const SettingsMigration::Result result = SettingsMigration::ensureMigrated();
        if (result.ok())
            return true;

        fprintf(stderr, "prisma: %s\n", qPrintable(result.error));

        const bool interactive = qEnvironmentVariableIsEmpty("PRISMA_NONINTERACTIVE")
                                  && !QApplication::platformName().endsWith(QLatin1String("offscreen"))
                                  && !QApplication::platformName().endsWith(QLatin1String("minimal"));
        if (!interactive)
            return false;

        const QMessageBox::StandardButton choice = QMessageBox::critical(
            nullptr, QStringLiteral("Prisma"),
            QStringLiteral("Não foi possível migrar suas configurações para o perfil Prisma.\n\n"
                           "%1\n\n"
                           "O perfil anterior foi preservado. Verifique permissões e espaço "
                           "em disco e tente novamente.").arg(result.error),
            QMessageBox::Retry | QMessageBox::Close,
            QMessageBox::Retry);
        if (choice == QMessageBox::Retry)
            continue;
        return false;
    }
}

int main(int argc, char *argv[])
{
    QElapsedTimer elapsed;
    elapsed.start();

    QApplication app(argc, argv);

    // Movimento: preferência do usuário (menu Aparência) e, quando disponível,
    // a preferência do ambiente. Sem gsettings/sem schema, o app anima.
    PrismaMotion::setProbe([]() -> bool {
        QProcess probe;
        probe.start(QStringLiteral("gsettings"),
                    {QStringLiteral("get"),
                     QStringLiteral("org.gnome.desktop.interface"),
                     QStringLiteral("enable-animations")});
        if (!probe.waitForFinished(500))
            return true;
        const QByteArray out = probe.readAllStandardOutput().trimmed();
        if (out.isEmpty())
            return true;
        return out == "true";
    });

    QApplication::setApplicationName(AppSettings::application());
    QApplication::setOrganizationName(AppSettings::organization());
    QApplication::setDesktopFileName(AppSettings::application());

    if (!migrateProfileOrAskToRetry())
        return 1;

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
    const auto s = AppSettings::create();
    const QString cliFile = parser.value(themeOpt);
    const QString envFile = AppSettings::themeFileFromEnvironment();
    if (!s->contains(QStringLiteral("theme/mode")) && s->contains(QStringLiteral("theme/file")))
        s->setValue(QStringLiteral("theme/mode"), QStringLiteral("shell"));
    const QString shellFile = !cliFile.isEmpty() ? cliFile
                              : !envFile.isEmpty() ? envFile
                              : s->value(QStringLiteral("theme/file")).toString();

    const ThemeManager::Mode initialMode = ThemeManager::resolveInitialMode(
        cliFile, envFile, s->value(QStringLiteral("theme/mode")).toString());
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
    QObject::connect(&w, &MainWindow::newWindowRequested, &w,
                     [&w](const QStringList &args) { w.openNewWindow(args); });
    w.setBenchMode(parser.isSet(benchOpt));
    QObject::connect(&w, &MainWindow::firstPaint, &w, [&elapsed] {
        std::fprintf(stderr, "tempo até a primeira pintura: %lld ms\n",
                     static_cast<long long>(elapsed.elapsed()));
    });
    w.show();
    return app.exec();
}
