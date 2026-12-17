#!/bin/sh
# Builds the Wii DOL, boots it headless in Dolphin from a FAT32 SD image and checks the log.
# Env: SMOKE_MARKER (OSReport line that means pass), TIMEOUT (seconds), DOLPHIN_IMAGE,
# SMOKE_ASSETS (host folder of the PC data tool's output, copied to the SD card),
# SMOKE_DEMO (host .dmo copied to apps/wiipout3/autoplay.dmo and replayed).
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
IMAGE="$(printenv DOLPHIN_IMAGE)"
[ -n "$IMAGE" ] || IMAGE=wiipout3-dolphin:2506
TIMEOUT="$(printenv TIMEOUT)"
[ -n "$TIMEOUT" ] || TIMEOUT=120
MARKER="$(printenv SMOKE_MARKER)"
[ -n "$MARKER" ] || MARKER='WIIPOUT3: data missing'
OUT=build/wii-smoke
winpath() { cygpath -w "$1" 2>/dev/null || echo "$1"; }
fail() { printf 'SMOKE FAIL: %s\n' "$*"; exit 1; }

case $TIMEOUT in *[!0-9]*|'') printf 'SMOKE FAIL: invalid TIMEOUT\n'; exit 2 ;; esac
[ "$TIMEOUT" -gt 0 ] || { printf 'SMOKE FAIL: invalid TIMEOUT\n'; exit 2; }
ASSETS="$(printenv SMOKE_ASSETS)"
DEMO="$(printenv SMOKE_DEMO)"
SD_SIZE=64M
if [ -n "$ASSETS" ]; then
	[ -d "$ROOT/$ASSETS" ] || { printf 'SMOKE FAIL: SMOKE_ASSETS is not a folder\n'; exit 2; }
	SD_SIZE=1G
fi

mkdir -p "$ROOT/$OUT/user/Config" || fail "cannot create smoke output directory"
printf '[Analytics]\nPermissionAsked = True\nEnabled = False\n' > "$ROOT/$OUT/user/Config/Dolphin.ini" || fail "cannot write Dolphin.ini"
printf '[Logs]\nOSREPORT = True\n[Options]\nVerbosity = 2\nWriteToConsole = True\n' > "$ROOT/$OUT/user/Config/Logger.ini" || fail "cannot write Logger.ini"
: > "$ROOT/$OUT/run.status"

echo "== Wii smoke build"
sh "$ROOT/tools/docker-make.sh" wii "WII_BUILD=$OUT" > "$ROOT/$OUT/build.log" 2>&1 \
	|| fail "Wii build failed (see $OUT/build.log)"

echo "== FAT32 SD image"
MSYS_NO_PATHCONV=1 docker build -q -t "$IMAGE" "$(winpath "$ROOT/tools/dolphin_docker")" >/dev/null \
	|| fail "Dolphin image build failed"
MSYS_NO_PATHCONV=1 docker run --rm -v "$(winpath "$ROOT"):/src" -w /src "$IMAGE" sh -c '
	set -e
	OUT=$1
	SD=/src/$OUT/sd.raw
	truncate -s "$2" "$SD"
	mkfs.vfat -F 32 "$SD" >/dev/null
	export MTOOLS_SKIP_CHECK=1
	mmd -i "$SD" ::/apps ::/apps/wiipout3
	mcopy -i "$SD" /src/packaging/wii/meta.xml ::/apps/wiipout3/
	if [ -n "$3" ]; then
		mcopy -s -i "$SD" "/src/$3" ::/apps/wiipout3/assets
	fi
	if [ -n "$4" ]; then
		mcopy -i "$SD" "/src/$4" ::/apps/wiipout3/autoplay.dmo
	fi
' sh "$OUT" "$SD_SIZE" "$ASSETS" "$DEMO" || fail "FAT32 SD image creation failed"

echo "== Headless Dolphin smoke"
MSYS_NO_PATHCONV=1 docker run --rm --shm-size=4g -v "$(winpath "$ROOT"):/src" -w /src "$IMAGE" sh -c '
	OUT=$1
	TIMEOUT=$2
	MARKER=$3
	LOG=/src/$OUT/dolphin.log
	STATUS=/src/$OUT/run.status
	: > "$LOG"
	# Dolphin reads the bind-mounted image very slowly on a Windows host.
	cp "/src/$OUT/sd.raw" /tmp/sd.raw
	dolphin-emu-nogui -p headless -u "/src/$OUT/user" \
		-C "Dolphin.Core.GFXBackend=Null" -C "Dolphin.DSP.Backend=No Audio Output" \
		-C "Dolphin.Core.WiiSDCard=True" -C "Dolphin.General.WiiSDCardPath=/tmp/sd.raw" \
		-e "/src/$OUT/boot.dol" > "$LOG" 2>&1 &
	PID=$!
	T=0
	while [ "$T" -lt "$TIMEOUT" ] && kill -0 "$PID" 2>/dev/null && ! grep -qF "$MARKER" "$LOG"; do
		sleep 5
		T=$((T+5))
	done
	if grep -qF "$MARKER" "$LOG"; then
		# A crash right after boot must still show in the log.
		sleep 5
		printf "marker\n" > "$STATUS"
	elif kill -0 "$PID" 2>/dev/null; then
		printf "timeout\n" > "$STATUS"
	else
		printf "stopped\n" > "$STATUS"
	fi
	kill -9 "$PID" 2>/dev/null || true
	wait "$PID" 2>/dev/null || true
' sh "$OUT" "$TIMEOUT" "$MARKER" || fail "Dolphin invocation failed"

LOG="$ROOT/$OUT/dolphin.log"
[ -f "$LOG" ] || fail "Dolphin log missing"
STATUS="$(cat "$ROOT/$OUT/run.status" 2>/dev/null || true)"
case $STATUS in
	marker) ;;
	timeout) fail "TIMEOUT after $TIMEOUT seconds (marker missing)" ;;
	stopped) fail "Dolphin stopped before marker" ;;
	*) fail "run.status missing" ;;
esac

PATTERN='Invalid (read|write)|Unknown instruction|PANIC|Exception|assertion|Failed to'
ERROR_LINE="$(grep -E "$PATTERN" "$LOG" | tr -d '\r' | head -n 1 || true)"
[ -z "$ERROR_LINE" ] || fail "log: $ERROR_LINE"

echo "SMOKE PASS"
