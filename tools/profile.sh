#!/bin/sh
# Profiles races in headless Dolphin: one autopilot race per track, then a table per track.
# Usage: sh tools/profile.sh [TRACK...]; docs/wii/PROFILE.md lists the options and the results.
set -eu
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
IMAGE="${DOLPHIN_IMAGE:-wiipout3-dolphin:2506}"
ASSETS="${SMOKE_ASSETS:-build/datatool/assets}"
SPEED="${PROFILE_SPEED:-phantom}"
JOBS="${PROFILE_JOBS:-4}"
TIMEOUT="${TIMEOUT:-1500}"
SPLIT="${PROFILE_SPLIT:-}"
case "${PROFILE_VIDEO:-pal}" in
	pal) E60=False; MODE="PAL 576i"; OUT=build/profile ;;
	eurgb60) E60=True; MODE="EURGB60 480i"; OUT=build/profile-60 ;;
	*) printf 'PROFILE FAIL: PROFILE_VIDEO must be pal or eurgb60\n'; exit 2 ;;
esac
# Two players: the second team is set, at most 4 ships race, and byte 10 of the settings is the layout.
case $SPLIT in
	'') TEAM2=-; GRID=12; LAYOUT=01; PADS=1; AXES2=00000000 ;;
	horizontal|vertical)
		TEAM2=qirex; GRID=4; PADS=2; AXES2=80808080; OUT=$OUT-$SPLIT
		if [ "$SPLIT" = vertical ]; then LAYOUT=01; else LAYOUT=00; fi ;;
	*) printf 'PROFILE FAIL: PROFILE_SPLIT must be horizontal or vertical\n'; exit 2 ;;
esac
TRACKS="${*:-porto-kora sampa-run hi-fumii p-mar-project stanza-inter mega-mall manor-top terminal}"

fail() { printf 'PROFILE FAIL: %s\n' "$*"; exit 1; }
winpath() { cygpath -w "$1" 2>/dev/null || echo "$1"; }

league() {
	case $1 in
		prototype-[1-6]) echo prototype ;;
		talons-reach|altima-vii|sagarmatha|phenitia-park|terramax|gare-d-europa|odessa-keys|arridos-iv) echo classic ;;
		porto-kora|sampa-run|hi-fumii|p-mar-project|stanza-inter|mega-mall|manor-top|terminal) echo wipeout ;;
		*) return 1 ;;
	esac
}

# `dev 1` gives the ship the autopilot pickup whenever it holds nothing, and the Circle pulses fire it.
# The settings are live play's.
recording() { # TRACK LEAGUE
	echo "session 159390213 0 0 1 0 0 0 0 0 0 0 0"
	echo "original 32767 5f5f0001010c010100${LAYOUT}0010120000000000000000000000000000000000000000000000000000000000000000000000485545504f4e494b00000000504c41594552203200000000"
	echo "race single-race $2 $SPEED $1 feisar $TEAM2 grid $GRID round 1 challenge 0 0 rules 0"
	echo "seeds 12345678 23456789 3456789a 456789ab 56789abc page 0 pal 0"
	echo "pads $PADS"
	echo "dev 1"
	awk -v players="$PADS" -v axes="$AXES2" 'BEGIN {
		fire = players == 2 ? "60006000" : "6000"; go = players == 2 ? "40004000" : "4000"
		for (i = 0; i < 5000; i++) printf "hold %s 2 80808080 %s 0\nhold %s 2 80808080 %s 0\n", fire, axes, go, axes
	}'
}

[ -f "$ROOT/$ASSETS/manifest.txt" ] || fail "no game data in $ASSETS (run tools/data_tool.sh)"
mkdir -p "$ROOT/$OUT"
for T in $TRACKS; do
	L=$(league "$T") || fail "unknown track $T"
	rm -f "$ROOT/$OUT/$T.log"
	recording "$T" "$L" > "$ROOT/$OUT/$T.dmo"
done

echo "== Wii profile build"
sh "$ROOT/tools/docker-make.sh" wii WII_PROFILE=1 -j8 > "$ROOT/$OUT/build.log" 2>&1 || fail "build failed (see $OUT/build.log)"
MSYS_NO_PATHCONV=1 docker build -q -t "$IMAGE" "$(winpath "$ROOT/tools/dolphin_docker")" >/dev/null || fail "Dolphin image build failed"

echo "== Races in Dolphin, $MODE"
# One CPU core for CPU and GPU makes the emulated times repeat, whatever the load of the PC.
MSYS_NO_PATHCONV=1 docker run --rm --shm-size=1g --memory=5g -v "$(winpath "$ROOT"):/src" "$IMAGE" bash -c '
	OUT=/src/$1; ASSETS=/src/$2; JOBS=$3; TIMEOUT=$4; E60=$5; shift 5
	export MTOOLS_SKIP_CHECK=1
	truncate -s 1G /tmp/sd.raw
	mkfs.vfat -F 32 /tmp/sd.raw >/dev/null
	mmd -i /tmp/sd.raw ::/apps ::/apps/wiipout3
	mcopy -s -i /tmp/sd.raw "$ASSETS" ::/apps/wiipout3/assets || exit 1
	cp /src/build/wii-profile/boot.dol /tmp/boot.dol
	dolphin() { # USER_FOLDER ARGS...
		U=$1; shift
		exec dolphin-emu-nogui -p headless -u "$U" -C Dolphin.Core.GFXBackend=Null -C Dolphin.Core.CPUThread=False \
			-C Graphics.Hacks.EFBToTextureEnable=False -C Graphics.Hacks.DeferEFBCopies=False \
			-C Graphics.Settings.SafeTextureCacheColorSamples=0 -C "Dolphin.DSP.Backend=No Audio Output" \
			-C Dolphin.Core.FallbackRegion=2 -C SYSCONF.IPL.PGS=False -C SYSCONF.IPL.E60=$E60 "$@" -e /tmp/boot.dol
	}
	# Runs until the log has a marker; Dolphin ignores SYSCONF settings on the boot that creates the NAND.
	watch() { # LOG PATTERN SECONDS PID
		N=0
		while [ "$N" -lt "$3" ] && ! grep -aqE "$2" "$1" && kill -0 "$4" 2>/dev/null; do sleep 1; N=$((N+1)); done
		kill -9 "$4" 2>/dev/null; wait "$4" 2>/dev/null
	}
	mkdir -p /tmp/user/Config
	printf "[Analytics]\nPermissionAsked = True\nEnabled = False\n" > /tmp/user/Config/Dolphin.ini
	printf "[Logs]\nOSREPORT = True\n[Options]\nVerbosity = 2\nWriteToConsole = True\n" > /tmp/user/Config/Logger.ini
	dolphin /tmp/user > /tmp/first.log 2>&1 &
	watch /tmp/first.log "WIIPOUT3: video" 60 $!
	race() {
		cp --sparse=always /tmp/sd.raw "/tmp/$1.raw"
		cp -r /tmp/user "/tmp/user-$1"
		mcopy -o -i "/tmp/$1.raw" "$OUT/$1.dmo" ::/apps/wiipout3/autoplay.dmo
		dolphin "/tmp/user-$1" -C Dolphin.Core.WiiSDCard=True -C "Dolphin.General.WiiSDCardPath=/tmp/$1.raw" > "/tmp/$1.log" 2>&1 &
		watch "/tmp/$1.log" "WIIPOUT3_PROFILE finish|replay done|G stopped|data missing" "$TIMEOUT" $!
		cp "/tmp/$1.log" "$OUT/$1.log"
		rm -rf "/tmp/$1.raw" "/tmp/user-$1"
		echo "$1 done"
	}
	for T; do
		race "$T" &
		while [ "$(jobs -rp | wc -l)" -ge "$JOBS" ]; do sleep 1; done
	done
	wait
' bash "$OUT" "$ASSETS" "$JOBS" "$TIMEOUT" "$E60" $TRACKS || fail "Dolphin run failed"

cd "$ROOT"
for T in $TRACKS; do grep -aq "WIIPOUT3: video $MODE" "$OUT/$T.log" || fail "$T did not run in $MODE"; done
set --
for T in $TRACKS; do set -- "$@" "$OUT/$T.log"; done
python tools/profile_report.py "$@"
