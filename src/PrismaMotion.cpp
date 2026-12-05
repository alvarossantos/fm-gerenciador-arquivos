#include "PrismaMotion.h"

#include <QString>

#include <cstdlib>

namespace PrismaMotion {

namespace {

bool g_preference = true;
Probe g_probe;

} // namespace

void setPreferenceEnabled(bool on)
{
    g_preference = on;
}

bool preferenceEnabled()
{
    return g_preference;
}

void setProbe(Probe probe)
{
    g_probe = std::move(probe);
}

bool forcedOff()
{
    const QByteArray value = qgetenv("PRISMA_NO_ANIMATIONS");
    return value == "1" || value == "true" || value == "yes";
}

namespace {

// true quando o ambiente permite animação. SemDetection disponível (sem
// gsettings/sem schema), devolve true.
bool environmentAllowsMotion()
{
    if (!g_probe)
        return true;
    return g_probe();
}

} // namespace

bool enabled()
{
    if (forcedOff())
        return false;
    if (!g_preference)
        return false;
    if (!environmentAllowsMotion())
        return false;
    return true;
}

} // namespace PrismaMotion