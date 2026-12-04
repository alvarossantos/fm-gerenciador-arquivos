#pragma once
#include <QEvent>
#include <QFileSystemWatcher>
#include <QHash>
#include <QObject>
#include <QPalette>
#include <QTimer>
#include <QVector>

struct PrismaPaletteInfo {
    QString id;
    QString name;
    QString path;
};

// Aplica a paleta ativa do Prisma como QPalette + stylesheet no app inteiro,
// segundo o modo escolhido: System (paleta nativa do ambiente), Shell (JSON
// configurável, recarregado sozinho ao mudar) ou Prisma (paletas embutidas).
class ThemeManager : public QObject {
    Q_OBJECT
public:
    enum class Mode { System, Shell, Prisma };

    explicit ThemeManager(QObject *parent = nullptr);
    void setThemeFile(const QString &path);
    void setShellFile(const QString &path) { setThemeFile(path); }
    QString themeFile() const { return m_path; }

    Mode mode() const { return m_mode; }
    void setMode(Mode mode);
    QPalette nativePalette() const { return m_nativePalette; }

    static QVector<PrismaPaletteInfo> prismaCatalog();
    void setPrismaPalette(const QString &path);

    // Modo inicial: CLI/env forçam Shell nesta execução; sem override, o modo
    // salvo vale (chave vazia/inválida = System, instalação nova).
    static Mode resolveInitialMode(const QString &cliFile, const QString &envFile,
                                   const QString &savedModeKey);
    static QString modeKey(Mode mode);
    static Mode modeFromKey(const QString &key);

signals:
    void themeApplied(bool fromShell);

protected:
    bool eventFilter(QObject *obj, QEvent *event) override;

private slots:
    void reload();

private:
    void rewatch();
    void applyShellColors(const QHash<QString, QColor> &c);
    void applyDefault();

    Mode m_mode = Mode::System;
    QString m_path;
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
    QPalette m_basePalette;
    QPalette m_nativePalette;
    QPalette m_appliedPalette;
    QString m_appliedStyleSheet;
    bool m_applying = false;
    bool m_applied = false;
};
