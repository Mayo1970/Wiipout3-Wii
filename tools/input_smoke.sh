#!/bin/sh
# Drives live input in headless Dolphin through its pipe controllers and checks the pad words that G gets.
# Run from the repo root. Env: SMOKE_ASSETS (default build/datatool/assets), DOLPHIN_IMAGE,
# INPUT_RUNS (default "1 2 split": the remote's player, or a two-player race).
set -eu

OUT=build/input-smoke

# --- in the container ---
LOG=
PID=
FAILED=0

die() { printf 'INPUT FAIL: %s\n' "$*"; [ -z "$PID" ] || kill -9 "$PID" 2>/dev/null || true; exit 1; }

# The newest logged state: "PAD AXES1 AXES2 MENU", or the one of line $1 and later.
state() { grep -a 'WIIPOUT3_INPUT pad' "$LOG" | tail -n 1 | tr -d '\r' | sed 's/.*pad \([0-9a-f]*\) axes \([0-9a-f]*\) \([0-9a-f]*\) menu \([01]\).*/\1 \2 \3 \4/'; }

send() { # PIPE COMMAND...
	P=$1; shift
	for C in "$@"; do printf '%s\n' "$C" > "$U/Pipes/$P"; done
}

# Waits up to 20 s for a log line from line $1 on that matches $2.
wait_log() {
	N=0
	while [ "$N" -lt 200 ]; do
		tail -n "+$1" "$LOG" | grep -aqE -- "$2" && return 0
		kill -0 "$PID" 2>/dev/null || die "Dolphin stopped"
		sleep 0.1
		N=$((N+1))
	done
	return 1
}

lines() { echo $(($(wc -l < "$LOG") + 1)); }

# The player's half of the pad word; the other half must stay 0.
word() { if [ "$SIDE" = 1 ]; then echo "0000$1"; else echo "${1}0000"; fi; }

result() { # LABEL PASSED(0/1)
	if [ "$2" = 1 ]; then printf 'pass  %s\n' "$1"; else printf 'FAIL  %s (last state: %s)\n' "$1" "$(state)"; FAILED=$((FAILED+1)); fi
}

# check LABEL PIPE PRESS RELEASE WORD MENU: the press gives exactly WORD, the release gives 0.
check() {
	AT=$(lines); OK=1
	send "$2" "$3"
	if [ "$6" = 1 ]; then W="0000$5"; else W=$(word "$5"); fi
	wait_log "$AT" "pad $W axes .* menu $6" || OK=0
	AT=$(lines)
	send "$2" "$4"
	wait_log "$AT" "pad 00000000 axes .* menu $6" || OK=0
	result "$1" "$OK"
}

button() { check "$1" "$2" "PRESS $3" "RELEASE $3" "$4" "$5"; }

# axis LABEL PIPE PRESS RELEASE AXES: an analog stick in a race.
axis() {
	AT=$(lines); OK=1
	if [ "$SIDE" = 1 ]; then W="$5 [0-9a-f]*"; else W="[0-9a-f]* $5"; fi
	send "$2" "$3"
	wait_log "$AT" "pad 00000000 axes $W menu 0" || OK=0
	AT=$(lines)
	send "$2" "$4"
	if [ "$SIDE" = 1 ]; then W="80808080 [0-9a-f]*"; else W="[0-9a-f]* 80808080"; fi
	wait_log "$AT" "axes $W menu 0" || OK=0
	result "$1" "$OK"
}

device() { # LABEL COMMANDS... : swaps the remote's extension
	L=$1; shift
	AT=$(lines)
	for C in "$@"; do send ctl "$C"; done
	OK=1
	wait_log "$AT" "input P$SIDE remote=$L" || OK=0
	result "attach $L" "$OK"
}

# Presses BUTTON until the log has $3, at most 120 times.
tap_until() { # PIPE BUTTON PATTERN
	N=0
	while ! grep -aqE -- "$3" "$LOG"; do
		[ "$N" -lt 120 ] || die "no \"$3\" after $N presses"
		send "$1" "PRESS $2"; sleep 0.3; send "$1" "RELEASE $2"; sleep 0.7
		kill -0 "$PID" 2>/dev/null || die "Dolphin stopped"
		N=$((N+1))
	done
}

tap() { send "$1" "PRESS $2"; sleep 0.3; send "$1" "RELEASE $2"; sleep 0.7; }

pause_check() { # LABEL PIPE PAUSE SELECT: opens the pause menu, then Continue
	# In a one-player race only player 1 can pause; player 2's START must leave the race running.
	if [ "$SIDE" = 2 ] && [ "$RUN" != split ]; then button "$1 (player 2: race goes on)" "$2" "$3" 0008 0; return; fi
	AT=$(lines); OK=1
	send "$2" "PRESS $3"
	wait_log "$AT" "pad $(word 0008) axes .* menu 0" || OK=0
	wait_log "$AT" "pad 00000000 axes .* menu 1" || OK=0
	send "$2" "RELEASE $3"; sleep 0.5
	AT=$(lines)
	send "$2" "PRESS $4"
	wait_log "$AT" "pad [0-9a-f]*4000[0-9a-f]* axes .* menu 1" || OK=0
	wait_log "$AT" "menu 0" || OK=0
	send "$2" "RELEASE $4"; sleep 0.5
	result "$1" "$OK"
}

# The remote is player 1 and the GameCube pad is player 2.
split_checks() {
	# Screen 3 is the main page and 39 the two-player page. Taps then take the first choice of each page.
	tap_until remote Y 'screen 3 '
	# The two-player row is near the bottom, so go up from the top and try each row.
	tap remote D_RIGHT
	for N in 1 2 3 4; do
		tap remote D_RIGHT
		tap remote Y
		case "$(grep -a 'WIIPOUT3_INPUT pad' "$LOG" | tail -n 1)" in *"screen 39 "*) break ;; esac
		tap remote X
	done
	grep -aq 'screen 39 ' "$LOG" || die "no two-player page"
	tap_until remote Y 'WIIPOUT3: race started'
	wait_log 1 "menu 0" || die "no race input"
	# The game blocks a pause until the start countdown is over.
	for N in 1 2 3 4 5; do wait_log 1 'mem race[+]1200 ' && break; done
	wait_log 1 'players 2' || die "the race has one player"
	button "split: player 1 accelerates" remote Y 4000 0
	SIDE=2
	button "split: player 2 accelerates" gc A 4000 0
	AT=$(lines); OK=1
	send remote "PRESS Y"; send gc "PRESS A"
	wait_log "$AT" "pad 40004000 axes .* menu 0" || OK=0
	AT=$(lines)
	send gc "RELEASE A"
	wait_log "$AT" "pad 00004000 axes .* menu 0" || OK=0
	send remote "RELEASE Y"; sleep 0.5
	result "split: both accelerate, player 2 releases" "$OK"
	axis "split: player 2 steers" gc "SET MAIN 0.0 0.5" "SET MAIN 0.5 0.5" "80[01][0-9a-f]8080"
	# Only a race with a second player lets player 2 pause.
	pause_check "split: player 2 pauses and continues" gc START A
	SIDE=1
	pause_check "split: player 1 pauses and continues" remote START Y
	wait_log 1 'mem race ' || die "no memory line"
	grep -a 'WIIPOUT3: mem race ' "$LOG" | tr -d '\r' | sed 's/.*WIIPOUT3: //'
}

finish() {
	kill -0 "$PID" 2>/dev/null || die "Dolphin stopped"
	ERROR=$(grep -aE 'Invalid (read|write)|Unknown instruction|PANIC|Exception|assertion|G stopped' "$LOG" | head -n 1 || true)
	[ -z "$ERROR" ] || die "log: $ERROR"
	kill -9 "$PID" 2>/dev/null || true
	[ "$FAILED" = 0 ] || { echo "INPUT FAIL: $FAILED checks ($1)"; exit 1; }
	echo "INPUT PASS ($1)"
}

container() {
	RUN=$1
	SIDE=$RUN
	[ "$RUN" != split ] || SIDE=1
	LOG=/src/$OUT/player$RUN.log
	U=/tmp/user
	OTHER=$((3-SIDE))
	mkdir -p "$U/Config" "$U/Pipes"
	for P in gc remote more ctl; do mkfifo "$U/Pipes/$P"; done
	printf '[Analytics]\nPermissionAsked = True\nEnabled = False\n[Input]\nBackgroundInput = True\n[Core]\nSIDevice%s = 6\nSIDevice%s = 0\n' \
		$((OTHER-1)) $((SIDE-1)) > "$U/Config/Dolphin.ini"
	printf '[Logs]\nOSREPORT = True\nOSREPORT_HLE = True\n[Options]\nVerbosity = 2\nWriteToConsole = True\n' > "$U/Config/Logger.ini"
	# The remote of the player under test; the GameCube pad is the other player's.
	cat > "$U/Config/WiimoteNew.ini" <<-INI
	[Wiimote$SIDE]
	Source = 1
	Device = Pipe/0/remote
	Buttons/A = \`Button A\`
	Buttons/B = \`Button B\`
	Buttons/1 = \`Button X\`
	Buttons/2 = \`Button Y\`
	Buttons/- = \`Button Z\`
	Buttons/+ = \`Button START\`
	D-Pad/Up = \`Button D_UP\`
	D-Pad/Down = \`Button D_DOWN\`
	D-Pad/Left = \`Button D_LEFT\`
	D-Pad/Right = \`Button D_RIGHT\`
	Tilt/Forward = \`Pipe/0/more:Button D_UP\`
	Tilt/Backward = \`Pipe/0/more:Button D_DOWN\`
	Extension = if(\`Pipe/0/ctl:Button A\`, 1, if(\`Pipe/0/ctl:Button B\`, 2, 0))
	Nunchuk/Buttons/C = \`Pipe/0/more:Button A\`
	Nunchuk/Buttons/Z = \`Pipe/0/more:Button B\`
	Nunchuk/Stick/Up = \`Pipe/0/more:Axis MAIN Y +\`
	Nunchuk/Stick/Down = \`Pipe/0/more:Axis MAIN Y -\`
	Nunchuk/Stick/Left = \`Pipe/0/more:Axis MAIN X -\`
	Nunchuk/Stick/Right = \`Pipe/0/more:Axis MAIN X +\`
	Classic/Buttons/A = \`Button A\`
	Classic/Buttons/B = \`Button B\`
	Classic/Buttons/X = \`Button X\`
	Classic/Buttons/Y = \`Button Y\`
	Classic/Buttons/- = \`Button Z\`
	Classic/Buttons/+ = \`Button START\`
	Classic/Buttons/ZL = \`Pipe/0/more:Button X\`
	Classic/Buttons/ZR = \`Pipe/0/more:Button Y\`
	Classic/Triggers/L = \`Pipe/0/more:Button A\`
	Classic/Triggers/R = \`Pipe/0/more:Button B\`
	Classic/D-Pad/Up = \`Button D_UP\`
	Classic/D-Pad/Down = \`Button D_DOWN\`
	Classic/D-Pad/Left = \`Button D_LEFT\`
	Classic/D-Pad/Right = \`Button D_RIGHT\`
	Classic/Left Stick/Up = \`Pipe/0/more:Axis MAIN Y +\`
	Classic/Left Stick/Down = \`Pipe/0/more:Axis MAIN Y -\`
	Classic/Left Stick/Left = \`Pipe/0/more:Axis MAIN X -\`
	Classic/Left Stick/Right = \`Pipe/0/more:Axis MAIN X +\`
	Classic/Right Stick/Up = \`Pipe/0/more:Axis C Y +\`
	Classic/Right Stick/Down = \`Pipe/0/more:Axis C Y -\`
	Classic/Right Stick/Left = \`Pipe/0/more:Axis C X -\`
	Classic/Right Stick/Right = \`Pipe/0/more:Axis C X +\`
	[Wiimote$OTHER]
	Source = 0
	INI
	cat > "$U/Config/GCPadNew.ini" <<-INI
	[GCPad$OTHER]
	Device = Pipe/0/gc
	Buttons/A = \`Button A\`
	Buttons/B = \`Button B\`
	Buttons/X = \`Button X\`
	Buttons/Y = \`Button Y\`
	Buttons/Z = \`Button Z\`
	Buttons/Start = \`Button START\`
	D-Pad/Up = \`Button D_UP\`
	D-Pad/Down = \`Button D_DOWN\`
	D-Pad/Left = \`Button D_LEFT\`
	D-Pad/Right = \`Button D_RIGHT\`
	Triggers/L = \`Button L\`
	Triggers/R = \`Button R\`
	Main Stick/Up = \`Axis MAIN Y +\`
	Main Stick/Down = \`Axis MAIN Y -\`
	Main Stick/Left = \`Axis MAIN X -\`
	Main Stick/Right = \`Axis MAIN X +\`
	C-Stick/Up = \`Axis C Y +\`
	C-Stick/Down = \`Axis C Y -\`
	C-Stick/Left = \`Axis C X -\`
	C-Stick/Right = \`Axis C X +\`
	INI
	# Dolphin reads the bind-mounted image very slowly on a Windows host.
	cp "/src/$OUT/sd.raw" /tmp/sd.raw
	: > "$LOG"
	dolphin-emu-nogui -p headless -u "$U" -C Dolphin.Core.GFXBackend=Null \
		-C "Dolphin.DSP.Backend=No Audio Output" -C Dolphin.Core.WiiSDCard=True \
		-C Dolphin.General.WiiSDCardPath=/tmp/sd.raw \
		-C Graphics.Hacks.EFBToTextureEnable=False -C Graphics.Hacks.DeferEFBCopies=False \
		-C Graphics.Settings.SafeTextureCacheColorSamples=0 \
		-e "/src/$OUT/boot.dol" > "$LOG" 2>&1 &
	PID=$!
	# A FIFO stays open for writing, so that one printf does not end Dolphin's read.
	exec 3<>"$U/Pipes/gc" 4<>"$U/Pipes/remote" 5<>"$U/Pipes/more" 6<>"$U/Pipes/ctl"
	for P in gc more; do send "$P" "SET MAIN 0.5 0.5" "SET C 0.5 0.5"; done

	wait_log 1 'WIIPOUT3: G started' || wait_log 1 'WIIPOUT3: G started' || die "G did not start"
	wait_log 1 "input P$SIDE remote=sideways" || die "the remote did not connect"

	# The remote starts the race from the menus on its own.
	tap_until remote Y 'WIIPOUT3: menu at frame'
	sleep 1
	if [ "$RUN" = split ]; then split_checks; finish "two-player race"; return; fi
	button "menu: sideways up" remote D_RIGHT 0010 1
	button "menu: sideways down" remote D_LEFT 0040 1
	button "menu: GameCube D-pad down" gc D_DOWN 0040 1
	check "menu: GameCube stick up" gc "SET MAIN 0.5 1.0" "SET MAIN 0.5 0.5" 0010 1
	device nunchuk "PRESS A"
	check "menu: Nunchuk stick down" more "SET MAIN 0.5 0.0" "SET MAIN 0.5 0.5" 0040 1
	check "menu: Nunchuk stick up" more "SET MAIN 0.5 1.0" "SET MAIN 0.5 0.5" 0010 1
	device classic "RELEASE A" "PRESS B"
	button "menu: Classic D-pad down" remote D_DOWN 0040 1
	button "menu: Classic D-pad up" remote D_UP 0010 1
	device sideways "RELEASE B"
	tap_until remote Y 'WIIPOUT3: race started'
	wait_log 1 "menu 0" || die "no race input"
	sleep 3

	button "sideways: accelerate" remote Y 4000 0
	button "sideways: fire" remote X 2000 0
	button "sideways: drop" remote A 8000 0
	button "sideways: hyperthrust" remote B 0800 0
	button "sideways: rear view (hold)" remote Z 0400 0
	button "sideways: left" remote D_UP 0080 0
	button "sideways: right" remote D_DOWN 0020 0
	button "sideways: pitch up" remote D_RIGHT 0010 0
	button "sideways: pitch down" remote D_LEFT 0040 0
	AT=$(lines); OK=1
	send remote "PRESS Z"; sleep 0.1; send remote "RELEASE Z"
	wait_log "$AT" "pad $(word 1000) axes" || OK=0
	result "sideways: change view (tap)" "$OK"
	sleep 0.5
	# Dolphin's Tilt/Backward and Forward give gforce.y of both signs; each must reach one brake.
	check "sideways: tilt one way" more "PRESS D_DOWN" "RELEASE D_DOWN" "0[12]00" 0
	check "sideways: tilt other way" more "PRESS D_UP" "RELEASE D_UP" "0[12]00" 0
	pause_check "sideways: pause and continue" remote START Y

	device nunchuk "PRESS A"
	button "nunchuk: accelerate" remote A 4000 0
	button "nunchuk: fire" remote B 2000 0
	button "nunchuk: hyperthrust" remote X 0800 0
	button "nunchuk: drop" remote Y 8000 0
	button "nunchuk: left airbrake" more B 0100 0
	button "nunchuk: right airbrake" more A 0200 0
	button "nunchuk: rear view (hold)" remote Z 0400 0
	# Camera control is on by default, so the arrows turn the camera and do not steer.
	button "nunchuk: rear view (arrow down)" remote D_DOWN 0400 0
	axis "nunchuk: camera left" remote "PRESS D_LEFT" "RELEASE D_LEFT" "80808000"
	axis "nunchuk: camera right" remote "PRESS D_RIGHT" "RELEASE D_RIGHT" "808080ff"
	axis "nunchuk: camera up" remote "PRESS D_UP" "RELEASE D_UP" "80800080"
	axis "nunchuk: steer left" more "SET MAIN 0.0 0.5" "SET MAIN 0.5 0.5" "(7[ef]|8[01])0[0-9a-f]8080"
	axis "nunchuk: steer right" more "SET MAIN 1.0 0.5" "SET MAIN 0.5 0.5" "(7[ef]|8[01])f[0-9a-f]8080"
	axis "nunchuk: pitch up" more "SET MAIN 0.5 1.0" "SET MAIN 0.5 0.5" "0[0-9a-f]808080"
	axis "nunchuk: pitch down" more "SET MAIN 0.5 0.0" "SET MAIN 0.5 0.5" "f[0-9a-f]808080"
	pause_check "nunchuk: pause and continue" remote START A

	device classic "RELEASE A" "PRESS B"
	button "classic: accelerate" remote B 4000 0
	button "classic: fire" remote Y 2000 0
	button "classic: change view" remote X 1000 0
	button "classic: drop" remote A 8000 0
	button "classic: hyperthrust" remote Z 0800 0
	button "classic: L" more A 0100 0
	button "classic: R" more B 0200 0
	button "classic: ZL" more X 0100 0
	button "classic: ZR" more Y 0200 0
	button "classic: D-pad right" remote D_RIGHT 0020 0
	check "classic: rear view" more "SET C 0.5 0.0" "SET C 0.5 0.5" 0400 0
	axis "classic: camera left" more "SET C 0.0 0.5" "SET C 0.5 0.5" "808080[01][0-9a-f]"
	axis "classic: camera right" more "SET C 1.0 0.5" "SET C 0.5 0.5" "808080[ef][0-9a-f]"
	axis "classic: camera up" more "SET C 0.5 1.0" "SET C 0.5 0.5" "8080[01][0-9a-f]80"
	axis "classic: steer left" more "SET MAIN 0.0 0.5" "SET MAIN 0.5 0.5" "80[01][0-9a-f]8080"
	axis "classic: steer right" more "SET MAIN 1.0 0.5" "SET MAIN 0.5 0.5" "80[ef][0-9a-f]8080"
	axis "classic: pitch up" more "SET MAIN 0.5 1.0" "SET MAIN 0.5 0.5" "[01][0-9a-f]808080"
	pause_check "classic: pause and continue" remote START B

	# Hot-plug with a held button: the swap must not press anything.
	AT=$(lines)
	send remote "PRESS A"
	wait_log "$AT" "pad $(word 8000)" || true
	AT=$(lines)
	device sideways "RELEASE B"
	sleep 1
	OK=1
	tail -n "+$AT" "$LOG" | grep -aE 'WIIPOUT3_INPUT pad' | grep -avqE 'pad (00000000|'"$(word 8000)"') ' && OK=0
	case "$(state)" in "00000000 "*) ;; *) OK=0 ;; esac
	send remote "RELEASE A"
	result "hot-plug with a held button" "$OK"

	# The GameCube pad is the other player's.
	SIDE=$OTHER
	button "gamecube: accelerate" gc A 4000 0
	button "gamecube: fire" gc B 2000 0
	button "gamecube: change view" gc Y 1000 0
	button "gamecube: drop" gc X 8000 0
	button "gamecube: hyperthrust" gc Z 0800 0
	button "gamecube: left airbrake" gc L 0100 0
	button "gamecube: right airbrake" gc R 0200 0
	button "gamecube: D-pad left" gc D_LEFT 0080 0
	check "gamecube: rear view" gc "SET C 0.5 0.0" "SET C 0.5 0.5" 0400 0
	axis "gamecube: camera left" gc "SET C 0.0 0.5" "SET C 0.5 0.5" "808080[01][0-9a-f]"
	axis "gamecube: camera right" gc "SET C 1.0 0.5" "SET C 0.5 0.5" "808080[ef][0-9a-f]"
	axis "gamecube: camera up" gc "SET C 0.5 1.0" "SET C 0.5 0.5" "8080[01][0-9a-f]80"
	axis "gamecube: steer left" gc "SET MAIN 0.0 0.5" "SET MAIN 0.5 0.5" "80[01][0-9a-f]8080"
	axis "gamecube: steer right" gc "SET MAIN 1.0 0.5" "SET MAIN 0.5 0.5" "80[ef][0-9a-f]8080"
	axis "gamecube: pitch down" gc "SET MAIN 0.5 0.0" "SET MAIN 0.5 0.5" "[ef][0-9a-f]808080"
	pause_check "gamecube: pause and continue" gc START A

	finish "remote = player $1"
}

if [ "${1:-}" = --container ]; then
	container "$2"
	exit
fi

# --- on the host ---
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
IMAGE="${DOLPHIN_IMAGE:-wiipout3-dolphin:2506}"
ASSETS="${SMOKE_ASSETS:-build/datatool/assets}"
[ -f "$ROOT/$ASSETS/manifest.txt" ] || { echo "missing data: $ASSETS (run sh tools/data_tool.sh first)"; exit 2; }
winpath() { cygpath -m "$1" 2>/dev/null || echo "$1"; }
export MSYS_NO_PATHCONV=1
mkdir -p "$ROOT/$OUT"
echo "== Wii build with the input log"
sh "$ROOT/tools/docker-make.sh" wii "WII_BUILD=$OUT" WII_INPUT_LOG=1 -j8 > "$ROOT/$OUT/build.log" 2>&1 \
	|| { echo "INPUT FAIL: build (see $OUT/build.log)"; exit 1; }
docker build -q -t "$IMAGE" "$(winpath "$ROOT/tools/dolphin_docker")" > /dev/null
echo "== FAT32 SD image"
docker run --rm -v "$(winpath "$ROOT"):/src" "$IMAGE" sh -ec '
	SD=/tmp/sd.raw
	truncate -s 1G "$SD"
	mkfs.vfat -F 32 "$SD" > /dev/null
	export MTOOLS_SKIP_CHECK=1
	mmd -i "$SD" ::/apps ::/apps/wiipout3
	mcopy -s -i "$SD" "/src/$1" ::/apps/wiipout3/assets
	cp --sparse=always "$SD" "/src/$2/sd.raw"
' sh "$ASSETS" "$OUT"
RUNS="${INPUT_RUNS:-1 2 split}"
echo "== Dolphin, runs: $RUNS"
run() {
	docker run --rm --shm-size=1g -v "$(winpath "$ROOT"):/src" -w /src "$IMAGE" \
		sh -c "tr -d '\\r' < tools/input_smoke.sh > /tmp/smoke.sh && exec sh /tmp/smoke.sh --container $1" \
		> "$ROOT/$OUT/player$1.txt" 2>&1
}
BAD=0
for R in $RUNS; do
	run "$R" || BAD=1
	cat "$ROOT/$OUT/player$R.txt"
done
[ "$BAD" = 0 ] || { echo "INPUT SMOKE FAIL"; exit 1; }
echo "INPUT SMOKE PASS"
