#!/usr/bin/env bash
# Prova o disparo pelo .desktop instalado: instala em prefixo temporário e
# verifica que /proc/<pid>/exe do processo acionado é <prefixo>/bin/prisma.
set -uo pipefail

source_bin=${PRISMA_SOURCE_BIN:?"PRISMA_SOURCE_BIN não definido"}
prefix=${PRISMA_PREFIX:-/tmp/prisma-launcher-prefix}
build_dir=$(cd "$(dirname "$source_bin")" && pwd)
source_root=$(dirname "$build_dir")

fail() { echo "FALHA: $*" >&2; exit 1; }

rm -rf "$prefix"
cmake --install "$build_dir" --prefix "$prefix" >/dev/null 2>&1 \
    || fail "cmake --install falhou"
[ -x "$prefix/bin/prisma" ] || fail "prefixo sem bin/prisma"
[ -f "$prefix/share/applications/prisma.desktop" ] || fail "prefixo sem .desktop"

apps="$prefix/share/applications"
xdg=/tmp/prisma-launcher-xdg
rm -rf "$xdg" /tmp/prisma-launcher-pasta
mkdir -p "$xdg" /tmp/prisma-launcher-pasta

XDG_DATA_HOME="$prefix" XDG_CONFIG_HOME="$xdg" QT_QPA_PLATFORM=offscreen \
    PATH="$prefix/bin:$PATH" \
    gio launch "$apps/prisma.desktop" /tmp/prisma-launcher-pasta \
        > /tmp/prisma-launcher.log 2>&1 &
launcher_pid=$!

spawned=""
for _ in $(seq 1 60); do
    spawned=""
    for pid in $(pgrep -f 'prisma' || true); do
        [ "$pid" = "$$" ] && continue
        [ "$(readlink "/proc/$pid/exe" 2>/dev/null || true)" = "$prefix/bin/prisma" ] \
            && { spawned=$pid; break; }
    done
    [ -n "$spawned" ] && break
    sleep 0.25
done
if [ -z "$spawned" ]; then
    [ -n "$launcher_pid" ] && kill "$launcher_pid" 2>/dev/null
    cat /tmp/prisma-launcher.log
    fail "lançador instalado não acionou $prefix/bin/prisma"
fi

cmdline=$(tr '\0' ' ' < "/proc/$spawned/cmdline")
exe=$(readlink "/proc/$spawned/exe" 2>/dev/null || true)
echo "   processo: $cmdline"
echo "   exe: $exe"
case "$cmdline" in
    *"prisma /tmp/prisma-launcher-pasta"*) : ;;
    *) kill "$spawned" "$launcher_pid" 2>/dev/null
       fail "lançador não passou a pasta: $cmdline" ;;
esac
[ "$exe" = "$prefix/bin/prisma" ] \
    || { kill "$spawned" "$launcher_pid" 2>/dev/null
         fail "executável inesperado: $exe (esperado $prefix/bin/prisma)"; }

for _ in $(seq 1 40); do
    [ -f "$xdg/prisma/prisma.conf" ] && break
    sleep 0.25
done
kill "$spawned" "$launcher_pid" 2>/dev/null
wait "$launcher_pid" 2>/dev/null
[ -f "$xdg/prisma/prisma.conf" ] || fail "perfil não criado pela abertura via lançador"
echo "ok: .desktop instalado acionou $prefix/bin/prisma com a pasta"
echo "LAUNCHER E2E OK"