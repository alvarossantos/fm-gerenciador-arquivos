#!/usr/bin/env bash
# E2E da migração de perfil fm -> prisma em perfil e prefixo temporários.
# Uso: settings_migration_e2e.sh /caminho/do/binario/prisma
set -uo pipefail

bin=${1:?"uso: settings_migration_e2e.sh <binario-prisma>"}
[ -x "$bin" ] || { echo "binário não executável: $bin"; exit 1; }

fail() { echo "FALHA: $*" >&2; exit 1; }

run_app() {  # run_app <xdg> -> exit
    env -u FM_THEME_FILE -u PRISMA_THEME_FILE \
        XDG_CONFIG_HOME="$1" QT_QPA_PLATFORM=offscreen \
        timeout 15 "$bin" --bench /tmp/prisma-e2e-dir >/tmp/prisma-e2e-out.txt 2>&1
}

mkdir -p /tmp/prisma-e2e-dir || fail "mkdir"
rm -rf /tmp/prisma-e2e-xdg-*

echo "== 1. instalação limpa =="
xdg1=/tmp/prisma-e2e-xdg-clean; mkdir -p "$xdg1"
run_app "$xdg1" || { cat /tmp/prisma-e2e-out.txt; fail "abertura limpa falhou"; }
[ ! -e "$xdg1/fm/fm.conf" ] || fail "perfil legado criado em instalação limpa"
echo "ok: sem perfil, app inicia"

echo "== 2. migração do perfil legado =="
xdg2=/tmp/prisma-e2e-xdg-legacy; mkdir -p "$xdg2/fm"
cat > "$xdg2/fm/fm.conf" <<'EOF'
[theme]
mode=Shell
file=/tmp/paleta-shell.json
prismaPalette=Nord
[favoritos]
items=file:///tmp/a, file:///tmp/b
[recentes]
items=file:///docs/x.txt
[ui]
view=Details
EOF
cp "$xdg2/fm/fm.conf" /tmp/prisma-e2e-legacy-copy
run_app "$xdg2" || { cat /tmp/prisma-e2e-out.txt; fail "migração falhou na abertura"; }
[ -f "$xdg2/prisma/prisma.conf" ] || fail "perfil novo não criado"
# A cópia byte a byte é provada no teste unitário; no E2E o app já normaliza
# chaves na primeira execução, então conferimos que os dados do usuário
# chegaram ao perfil novo e que o legado segue intacto.
for kv in 'items=file:///tmp/a, file:///tmp/b' 'items=file:///docs/x.txt' \
          'file=/tmp/paleta-shell.json' 'prismaPalette=Nord'; do
    grep -qF -- "$kv" "$xdg2/prisma/prisma.conf" \
        || fail "dado legado ausente do perfil novo: $kv"
done
diff -q "$xdg2/fm/fm.conf" /tmp/prisma-e2e-legacy-copy >/dev/null \
    || fail "perfil legado foi alterado"
echo "ok: dados legados no perfil novo, legado intacto"

echo "== 3. reinício lê o perfil novo, legado não é a fonte =="
# Marca uma chave só no perfil novo: se o app voltasse a ler o legado, sumiria.
python3 - "$xdg2/prisma/prisma.conf" <<'PYEOF'
import sys
p = sys.argv[1]
s = open(p, encoding='utf-8').read()
open(p, 'w', encoding='utf-8').write(
    s.replace('prismaPalette=Nord', 'prismaPalette=Catppuccin Mocha'))
PYEOF
run_app "$xdg2" || { cat /tmp/prisma-e2e-out.txt; fail "reinício falhou"; }
grep -qF 'prismaPalette=Catppuccin Mocha' "$xdg2/prisma/prisma.conf" \
    || fail "perfil novo voltou a ser o legado"
grep -qF 'prismaPalette=Nord' "$xdg2/fm/fm.conf" || fail "legado mudou após reinício"

echo "ok: perfil novo é a fonte a partir do reinício"

echo "== 4. perfil novo existente não é sobrescrito =="
xdg4=/tmp/prisma-e2e-xdg-existing; mkdir -p "$xdg4/fm" "$xdg4/prisma"
printf '[ui]\nview=Grid\n' > "$xdg4/prisma/prisma.conf"
printf '[ui]\nview=Details\n' > "$xdg4/fm/fm.conf"
run_app "$xdg4" || fail "abertura com perfil existente falhou"
grep -q 'view=Grid' "$xdg4/prisma/prisma.conf" || fail "perfil novo foi sobrescrito"
echo "ok: perfil novo preservado"

echo "== 5. duas primeiras aberturas concorrentes =="
xdg5=/tmp/prisma-e2e-xdg-concurrent; mkdir -p "$xdg5/fm"
cp /tmp/prisma-e2e-legacy-copy "$xdg5/fm/fm.conf"
( run_app "$xdg5" & run_app "$xdg5" & wait ) \
    || fail "aberturas concorrentes falharam"
[ -f "$xdg5/prisma/prisma.conf" ] || fail "perfil novo ausente após concorrência"
grep -c '^\[theme\]' "$xdg5/prisma/prisma.conf" | grep -qx 1 \
    || fail "perfil novo com seções duplicadas (corrompido)"
diff -q "$xdg5/fm/fm.conf" /tmp/prisma-e2e-legacy-copy >/dev/null || fail "legado alterado"
echo "ok: concorrência não corrompeu o perfil"

echo "== 6. falha de escrita, nova tentativa e mensagem clara =="
xdg6=/tmp/prisma-e2e-xdg-blocked; mkdir -p "$xdg6/fm"
cp /tmp/prisma-e2e-legacy-copy "$xdg6/fm/fm.conf"
mkdir -p "$xdg6/prisma"
chmod 500 "$xdg6/prisma"
env -u FM_THEME_FILE -u PRISMA_THEME_FILE PRISMA_NONINTERACTIVE=1 \
    XDG_CONFIG_HOME="$xdg6" QT_QPA_PLATFORM=offscreen \
    timeout 15 "$bin" --bench /tmp/prisma-e2e-dir >/tmp/prisma-e2e-out.txt 2>&1
rc=$?
[ "$rc" -ne 0 ] || fail "app iniciou com diretório de config sem escrita"
grep -q 'prisma:' /tmp/prisma-e2e-out.txt || fail "erro não reportado: $(cat /tmp/prisma-e2e-out.txt)"
[ ! -e "$xdg6/prisma/prisma.conf" ] || fail "perfil novo criado apesar da falha"
chmod 700 "$xdg6/prisma"
run_app "$xdg6" || { cat /tmp/prisma-e2e-out.txt; fail "nova tentativa falhou"; }
[ -f "$xdg6/prisma/prisma.conf" ] || fail "nova tentativa não migrou"
grep -qF 'prismaPalette=Nord' "$xdg6/prisma/prisma.conf" || fail "retry não migrou o conteúdo"
echo "ok: falha clara, sem perfil parcial, retry funciona"

echo "== 7. disparo pelo lançador instalado (.desktop) =="
apps=/tmp/prisma-e2e-apps/share/applications
rm -rf /tmp/prisma-e2e-apps /tmp/prisma-e2e-xdg-launch /tmp/prisma-e2e-pasta
mkdir -p "$apps" /tmp/prisma-e2e-pasta
xdg7=/tmp/prisma-e2e-xdg-launch; mkdir -p "$xdg7"
# Lançador instalado no prefixo quando existir; senão, o do fonte.
if [ -f /tmp/opencode/prisma-prefix/share/applications/prisma.desktop ]; then
    cp /tmp/opencode/prisma-prefix/share/applications/prisma.desktop "$apps/"
elif [ -f packaging/prisma.desktop ]; then
    cp packaging/prisma.desktop "$apps/"
else
    echo "skip: sem lançador para disparar"
fi
launcher_pid=""
spawned=""
cleanup_launcher() {
    [ -n "$spawned" ] && kill "$spawned" 2>/dev/null
    [ -n "$launcher_pid" ] && kill "$launcher_pid" 2>/dev/null
    return 0
}
if command -v gio >/dev/null 2>&1 && [ -f "$apps/prisma.desktop" ]; then
    # Saída do lançador em arquivo: um neto segurando o pipe de stdout faria
    # o CTest esperar até o timeout.
    XDG_DATA_HOME=/tmp/prisma-e2e-apps XDG_CONFIG_HOME="$xdg7"         QT_QPA_PLATFORM=offscreen PATH="$(dirname "$bin"):$PATH"         gio launch "$apps/prisma.desktop" /tmp/prisma-e2e-pasta \
            > /tmp/prisma-e2e-launcher.log 2>&1 &
    launcher_pid=$!
    for _ in $(seq 1 60); do
        spawned=""
        for pid in $(pgrep -f "$(basename "$bin")" || true); do
            [ "$pid" = "$$" ] && continue
            [ "$pid" = "$PPID" ] && continue
            [ "$(readlink "/proc/$pid/exe" 2>/dev/null || true)" = "$bin" ] && { spawned=$pid; break; }
        done
        [ -n "$spawned" ] && break
        sleep 0.25
    done
    if [ -z "$spawned" ]; then
        cleanup_launcher
        cat /tmp/prisma-e2e-launcher.log
        fail "lançador não acionou o executável"
    fi
    ok_proc=1
    for _ in $(seq 1 40); do
        [ -r "/proc/$spawned/cmdline" ] || [ -r "/proc/$spawned/stat" ] || continue
        ok_proc=1; break
    done
    [ -r "/proc/$spawned/cmdline" ] || { cleanup_launcher; fail "processo do lançador não inspecionável"; }
    cmdline=$(tr '\0' ' ' < "/proc/$spawned/cmdline")
    exe=$(readlink "/proc/$spawned/exe" 2>/dev/null || true)
    echo "   processo: $cmdline"
    echo "   exe: $exe"
    case "$cmdline" in
        *"prisma /tmp/prisma-e2e-pasta"*|*"prisma "/tmp/prisma-e2e-pasta*) : ;;
        *) cleanup_launcher; fail "lançador não passou a pasta: $cmdline" ;;
    esac
    case "$exe" in
        "$bin") : ;;
        *) cleanup_launcher; fail "executável inesperado: $exe" ;;
    esac
    # Deixa o app terminar a inicialização e criar o perfil antes de encerrar.
    for _ in $(seq 1 40); do
        [ -f "$xdg7/prisma/prisma.conf" ] && break
        sleep 0.25
    done
    cleanup_launcher
    [ -f "$xdg7/prisma/prisma.conf" ] || fail "perfil não criado pela abertura via lançador"
    echo "ok: lançador instalado acionou $exe com a pasta"
elif command -v gio >/dev/null 2>&1; then
    echo "skip: sem lançador para disparar"
else
    echo "ok: (gio ausente, disparo do lançador coberto na validação manual)"
fi

echo "== 8. prisma <pasta> e encerramento =="
mkdir -p /tmp/prisma-e2e-args/sub
out=$(env XDG_CONFIG_HOME="/tmp/prisma-e2e-xdg-args" QT_QPA_PLATFORM=offscreen \
      timeout 10 "$bin" --bench /tmp/prisma-e2e-args/sub 2>&1)
printf '%s\n' "$out" | grep -qE '^tempo até a primeira pintura: [0-9]+ ms$' \
    || fail "bench com pasta argumental não mediu: $out"
echo "ok: prisma <pasta> aceito"

echo "ALL E2E OK"