#!/bin/sh
# Builds the Wii DOL and boots it headless in Dolphin from a FAT32 SD image, then checks the log.
# Options are environment variables; docs/wii/SMOKE.md lists them.
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
IMAGE="$(printenv DOLPHIN_IMAGE)"
[ -n "$IMAGE" ] || IMAGE=wiipout3-dolphin:2506
TIMEOUT="$(printenv TIMEOUT)"
[ -n "$TIMEOUT" ] || TIMEOUT=120
MARKER="$(printenv SMOKE_MARKER)"
SHOTS="$(printenv SMOKE_SHOTS)"
case $SHOTS in
	''|0) SHOTS=0 ;;
	1) ;;
	*) printf 'SMOKE FAIL: SMOKE_SHOTS must be 1 or unset\n'; exit 2 ;;
esac
SHOT_LIST="$(printenv SMOKE_SHOT_LIST)"
[ -n "$SHOT_LIST" ] || SHOT_LIST="menu@429 race@1085"
SHOT_LIST="$(printf '%s' "$SHOT_LIST" | tr ',' ' ')"
SHOT_NAMES=
for ITEM in $SHOT_LIST; do
	case $ITEM in
		*[!a-z0-9@-]*|@*|*@|*@*@*|*@*[!0-9]*) printf 'SMOKE FAIL: bad SMOKE_SHOT_LIST item %s\n' "$ITEM"; exit 2 ;;
		*@*) SHOT_NAMES="$SHOT_NAMES ${ITEM%@*}" ;;
		*) printf 'SMOKE FAIL: bad SMOKE_SHOT_LIST item %s\n' "$ITEM"; exit 2 ;;
	esac
done
case $(printenv SMOKE_SHOT_RAW) in
	''|0) SHOT_RAW=0 ;;
	1) SHOT_RAW=1 ;;
	*) printf 'SMOKE FAIL: SMOKE_SHOT_RAW must be 1 or unset\n'; exit 2 ;;
esac
# Region and SYSCONF video settings; unset keeps Dolphin's defaults (EuRGB60 480i, 16:9).
VIDEO_ARGS=
WANT_MODE=
WANT_ASPECT=
case $(printenv SMOKE_VIDEO) in
	'') ;;
	ntsc) WANT_MODE="NTSC 480i"; VIDEO_ARGS="-C Dolphin.Core.FallbackRegion=1 -C SYSCONF.IPL.PGS=False" ;;
	ntsc-p) WANT_MODE="NTSC 480p"; VIDEO_ARGS="-C Dolphin.Core.FallbackRegion=1 -C SYSCONF.IPL.PGS=True" ;;
	pal) WANT_MODE="PAL 576i"; VIDEO_ARGS="-C Dolphin.Core.FallbackRegion=2 -C SYSCONF.IPL.PGS=False -C SYSCONF.IPL.E60=False" ;;
	eurgb60) WANT_MODE="EURGB60 480i"; VIDEO_ARGS="-C Dolphin.Core.FallbackRegion=2 -C SYSCONF.IPL.PGS=False -C SYSCONF.IPL.E60=True" ;;
	*) printf 'SMOKE FAIL: SMOKE_VIDEO must be ntsc, ntsc-p, pal or eurgb60\n'; exit 2 ;;
esac
case $(printenv SMOKE_ASPECT) in
	'') ;;
	4:3) WANT_ASPECT=4:3; VIDEO_ARGS="$VIDEO_ARGS -C SYSCONF.IPL.AR=False" ;;
	16:9) WANT_ASPECT=16:9; VIDEO_ARGS="$VIDEO_ARGS -C SYSCONF.IPL.AR=True" ;;
	*) printf 'SMOKE FAIL: SMOKE_ASPECT must be 4:3 or 16:9\n'; exit 2 ;;
esac
if [ -z "$MARKER" ]; then
	if [ "$SHOTS" = 1 ]; then MARKER='WIIPOUT3_SHOT done'; else MARKER='WIIPOUT3: data missing'; fi
fi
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

MAKE_VARS=
if [ "$SHOTS" = 1 ]; then
	MAKE_VARS=WII_SHOTS=1
	mkdir -p "$ROOT/$OUT/shots" || fail "cannot create shots directory"
	rm -f "$ROOT/$OUT/shots"/*.png
	# The pixel check compares the picture at full size and unfiltered.
	[ "$SHOT_RAW" = 1 ] && MAKE_VARS="$MAKE_VARS WII_SAFE_AREA=0"
	printf '%s\n' $SHOT_LIST > "$ROOT/$OUT/shots.txt" || fail "cannot write shots.txt"
fi
case $(printenv SMOKE_GX) in
	''|1) ;;
	0) MAKE_VARS="$MAKE_VARS WII_GX=0" ;;
	*) printf 'SMOKE FAIL: SMOKE_GX must be 0 or 1\n'; exit 2 ;;
esac

# Make does not track CC flags, so the objects that test WIIPOUT3_SHOTS or WIIPOUT3_GX are rebuilt.
rm -f "$ROOT/$OUT/wii/main.o" "$ROOT/$OUT/wii/video.o" "$ROOT/$OUT/wii/gpu_gx.o" "$ROOT/$OUT/game/psyz/gpu.o"
echo "== Wii smoke build"
sh "$ROOT/tools/docker-make.sh" wii "WII_BUILD=$OUT" $MAKE_VARS > "$ROOT/$OUT/build.log" 2>&1 \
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
	if [ "$5" = 1 ]; then
		mcopy -i "$SD" "/src/$OUT/shots.txt" ::/apps/wiipout3/shots.txt
	fi
' sh "$OUT" "$SD_SIZE" "$ASSETS" "$DEMO" "$SHOTS" || fail "FAT32 SD image creation failed"

echo "== Headless Dolphin smoke"
MSYS_NO_PATHCONV=1 docker run --rm --shm-size=4g -v "$(winpath "$ROOT"):/src" -w /src "$IMAGE" sh -c '
	OUT=$1
	TIMEOUT=$2
	MARKER=$3
	SHOTS=$4
	VIDEO_ARGS=$5
	SHOT_RAW=$6
	LOG=/src/$OUT/dolphin.log
	STATUS=/src/$OUT/run.status
	# Frame dumps on the Windows bind mount are too slow, so the user folder lives in /tmp.
	U=/tmp/user
	mkdir -p "$U"
	cp -r "/src/$OUT/user/Config" "$U/"
	DUMPS=$U/Dump/Frames
	if [ "$SHOTS" = 1 ]; then
		export VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.x86_64.json
		GFX_ARGS="-C Dolphin.Core.GFXBackend=Vulkan -C Dolphin.Core.CPUThread=False -C Dolphin.Movie.DumpFrames=True -C Dolphin.Movie.DumpFramesSilent=True -C Graphics.Settings.DumpFramesAsImages=True -C Graphics.Hacks.SkipDuplicateXFBs=False"
		# Type 2 dumps the XFB at its own size, with no aspect scaling.
		[ "$SHOT_RAW" = 1 ] && GFX_ARGS="$GFX_ARGS -C Graphics.Settings.FrameDumpsResolutionType=2"
	else
		GFX_ARGS="-C Dolphin.Core.GFXBackend=Null"
	fi
	: > "$LOG"
	# Dolphin writes the newest dump in place, so a shot takes the newest one that is a whole PNG.
	copy_dump() {
		for F in $(ls "$DUMPS" | grep "^framedump_.*png$" | sort -Vr | head -n 3); do
			cp "$DUMPS/$F" "$1" || continue
			[ "$(tail -c 12 "$1" | od -An -tx1 | tr -d " \n")" = 0000000049454e44ae426082 ] && return 0
		done
		rm -f "$1"
		return 1
	}
	capture_shots() {
		for NAME in $(grep -ao "WIIPOUT3_SHOT [a-z0-9-]* frame" "$LOG" | cut -d" " -f2); do
			[ -s "/src/$OUT/shots/$NAME.png" ] && continue
			sleep 2
			copy_dump "/src/$OUT/shots/$NAME.png" || continue
			ls "$DUMPS" | grep "^framedump_.*png$" | sort -V | head -n -5 | while IFS= read -r OLD; do rm -f "$DUMPS/$OLD"; done
		done
	}
	# Dolphin reads the bind-mounted image very slowly on a Windows host.
	cp "/src/$OUT/sd.raw" /tmp/sd.raw
	# Dolphin ignores SYSCONF settings on the boot that creates the NAND, so a short boot makes it first.
	if [ -n "$VIDEO_ARGS" ]; then
		: > /tmp/first.log
		dolphin-emu-nogui -p headless -u "$U" -C Dolphin.Core.GFXBackend=Null \
			-e "/src/$OUT/boot.dol" > /tmp/first.log 2>&1 &
		P=$!
		T=0
		while [ "$T" -lt 60 ] && ! grep -q "WIIPOUT3: video" /tmp/first.log; do sleep 1; T=$((T+1)); done
		kill -9 "$P" 2>/dev/null
		wait "$P" 2>/dev/null
	fi
	# The GX path reads EFB copies back with the CPU, so they must reach RAM, and rewritten textures be hashed whole.
	GFX_ARGS="$GFX_ARGS -C Graphics.Hacks.EFBToTextureEnable=False -C Graphics.Hacks.DeferEFBCopies=False -C Graphics.Settings.SafeTextureCacheColorSamples=0"
	dolphin-emu-nogui -p headless -u "$U" $GFX_ARGS $VIDEO_ARGS \
		-C "Dolphin.DSP.Backend=No Audio Output" \
		-C "Dolphin.Core.WiiSDCard=True" -C "Dolphin.General.WiiSDCardPath=/tmp/sd.raw" \
		-e "/src/$OUT/boot.dol" > "$LOG" 2>&1 &
	PID=$!
	T=0
	while [ "$T" -lt "$TIMEOUT" ] && kill -0 "$PID" 2>/dev/null && ! grep -qF "$MARKER" "$LOG"; do
		sleep 5
		T=$((T+5))
		if [ "$SHOTS" = 1 ]; then capture_shots; fi
	done
	if grep -qF "$MARKER" "$LOG"; then
		# A crash right after boot must still show in the log.
		sleep 5
		if [ "$SHOTS" = 1 ]; then capture_shots; fi
		printf "marker\n" > "$STATUS"
	elif kill -0 "$PID" 2>/dev/null; then
		printf "timeout\n" > "$STATUS"
	else
		printf "stopped\n" > "$STATUS"
	fi
	kill -9 "$PID" 2>/dev/null || true
	wait "$PID" 2>/dev/null || true
' sh "$OUT" "$TIMEOUT" "$MARKER" "$SHOTS" "$VIDEO_ARGS" "$SHOT_RAW" || fail "Dolphin invocation failed"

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
! grep -aq 'WIIPOUT3_SHOT list missing or bad' "$LOG" || fail "the Wii did not read shots.txt"

MODE_LINE="$(grep -a 'WIIPOUT3: video' "$LOG" | tr -d '\r' | head -n 1)"
[ -n "$MODE_LINE" ] || fail "video mode line missing"
echo "${MODE_LINE#*WIIPOUT3: }"
[ -z "$WANT_MODE" ] || case $MODE_LINE in *"video $WANT_MODE"*) ;; *) fail "video mode is not $WANT_MODE" ;; esac
[ -z "$WANT_ASPECT" ] || case $MODE_LINE in *" $WANT_ASPECT,"*) ;; *) fail "aspect is not $WANT_ASPECT" ;; esac

if [ "$SHOTS" = 1 ]; then
	for NAME in $SHOT_NAMES; do
		PNG="$ROOT/$OUT/shots/$NAME.png"
		[ -f "$PNG" ] || fail "shot $NAME missing (see $OUT/dolphin.log)"
		# A near-black raw shot is a tiny PNG; renderer_check.sh compares its pixels instead.
		[ "$SHOT_RAW" = 1 ] || [ "$(wc -c < "$PNG" | tr -d ' ')" -ge 5120 ] || fail "shot $NAME is under 5 KB"
	done
fi

echo "SMOKE PASS"
