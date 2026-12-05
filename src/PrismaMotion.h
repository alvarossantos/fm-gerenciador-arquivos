#pragma once

#include <functional>

// Cancela única de movimento. Toda animação do app passa por enabled():
// desligada, os estados visuais aparecem prontos (inclusive hover, foco e
// seleção), sem transição nenhuma.
namespace PrismaMotion {

// Preferência do usuário (menu Aparência → Animações da interface).
void setPreferenceEnabled(bool on);
bool preferenceEnabled();

// Probe do ambiente (ex.: enable-animations do GNOME). Injetável para testes.
using Probe = std::function<bool()>;
void setProbe(Probe probe);

// PRISMA_NO_ANIMATIONS=1 desliga tudo, independente do resto.
bool forcedOff();

// true só quando há movimento permitido: preferência ligada, ambiente
// permitindo e nada forçando desligar.
bool enabled();

} // namespace PrismaMotion