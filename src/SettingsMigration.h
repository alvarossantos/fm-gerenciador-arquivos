#pragma once

#include <QString>

// Migração única de fm/fm.conf para prisma/prisma.conf.
//
// A cópia usa QSaveFile (temporário + fsync + rename) e um QLockFile entre
// processos, para que duas primeiras aberturas concorrentes não se
// sobrescrevam. O arquivo legado nunca é modificado.
namespace SettingsMigration {

struct Paths {
    QString legacyFile;
    QString currentFile;
    QString lockFile;
    // Tempo de espera pelo lock; exposto para os testes não esperarem 10 s.
    int lockTimeoutMs = 10000;
};

enum class Status {
    AlreadyCurrent, // perfil novo já existe: nada a fazer
    NoLegacy,       // nenhum perfil: iniciar com padrões
    Migrated,       // legado copiado com sucesso
    Failed,         // erro: não iniciar para não gravar preferências vazias
};

struct Result {
    Status status = Status::Failed;
    QString error;

    bool ok() const { return status != Status::Failed; }
};

// Deriva os caminhos do Qt (QSettings), respeitando XDG_CONFIG_HOME.
Paths defaultPaths();

// Migra usando caminhos explícitos. Testável sem tocar no perfil real.
Result migrate(const Paths &paths);

// Atalho de produção: migrate(defaultPaths()).
Result ensureMigrated();

} // namespace SettingsMigration
