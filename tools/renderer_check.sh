#!/bin/sh
# Renderer smoke: shots of a demo from the Wii in Dolphin against the same G frames from
# wiipout3-replay (the desktop Classic picture). Env: WIIPOUT3_ASSETS, RENDER_DEMO, RENDER_SHOTS, SMOKE_GX.
set -eu

container() {
    OUT=/src/build/render
    T=/tmp/tree
    mkdir -p "$T" "$OUT/ref"
    rm -f "$OUT/ref"/*.ppm
    # A Windows checkout has CRLF endings, which break the build. Build from an LF copy.
    (cd /src && tar --exclude=./build --exclude=./.git -cf - .) | tar -xf - -C "$T"
    (cd "$T" && grep -rlI "$(printf '\r')" . || true) | while IFS= read -r f; do
        sed -i 's/\r$//' "$T/$f"
    done
    make -j"$(nproc)" -C "$T" WII_HOST=1 BUILD=/tmp/le MUSIC_CODECS=1 MUSIC_SNDFILE=0 \
        SDL_CFLAGS=-Isrc/wii/shim SDL_LIBS= /tmp/le/wiipout3-replay > "$OUT/ref-build.log" 2>&1 \
        || { tail -n 20 "$OUT/ref-build.log"; exit 2; }
    cd "$T"
    # shellcheck disable=SC2086
    /tmp/le/wiipout3-replay /assets "$1" "$OUT/ref" $2 > "$OUT/ref-replay.log" 2>&1 \
        || { tail -n 5 "$OUT/ref-replay.log"; exit 1; }
}

if [ "${1:-}" = --container ]; then
    container "$2" "$3"
    exit
fi

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
IMAGE="${WIIPOUT3_ENDIAN_IMAGE:-wiipout3-endian:1}"
ASSETS="${WIIPOUT3_ASSETS:-build/datatool/assets}"
DEMO="${RENDER_DEMO:-tests/demos/race1.dmo}"
# race1.dmo: two boot screens, title menu, team select, the first lap (545-3480) and the final-lap banner.
SHOTS="${RENDER_SHOTS:-intro1@100 intro2@375 menu@420 ship@460 race1@600 race2@1100 race3@1700 race4@2100 race5@2500 race6@3000 race7@3600}"
[ -f "$ASSETS/manifest.txt" ] || { echo "missing data: $ASSETS/manifest.txt (run sh tools/data_tool.sh first)" >&2; exit 2; }
case $ASSETS in /*|?:*) echo "WIIPOUT3_ASSETS must be inside the repo, for the Dolphin SD image" >&2; exit 2 ;; esac
NAMES=
for ITEM in $SHOTS; do NAMES="$NAMES ${ITEM%@*}"; done
mkdir -p build/render

echo "== Reference shots (wiipout3-replay, little-endian)"
if ! docker image inspect "$IMAGE" > /dev/null 2>&1; then
    docker build -t "$IMAGE" tools/endian_docker
fi
# MSYS_NO_PATHCONV stops Git Bash rewriting mount paths; tr drops CRLF from a Windows checkout.
MSYS_NO_PATHCONV=1 docker run --rm -v "$(cygpath -m "$ROOT" 2>/dev/null || echo "$ROOT"):/src" \
    -v "$(cygpath -m "$ROOT/$ASSETS" 2>/dev/null || echo "$ROOT/$ASSETS"):/assets:ro" -w /src "$IMAGE" \
    sh -c "tr -d '\\r' < tools/renderer_check.sh | sh -s -- --container \"\$0\" \"\$1\"" "$DEMO" "$SHOTS"
echo "== Wii shots (Dolphin, EuRGB60 480i 4:3, raw XFB dumps)"
SMOKE_SHOTS=1 SMOKE_SHOT_RAW=1 SMOKE_ASPECT=4:3 SMOKE_VIDEO=eurgb60 SMOKE_ASSETS="$ASSETS" SMOKE_DEMO="$DEMO" \
    SMOKE_SHOT_LIST="$SHOTS" TIMEOUT="${TIMEOUT:-3600}" sh tools/dolphin_smoke.sh
grep -a "WIIPOUT3_SHOT .* frame" build/wii-smoke/dolphin.log | tr -d '\r' | sed 's/.*WIIPOUT3_SHOT/WIIPOUT3_SHOT/' \
    > build/render/wii-shots.txt
cat build/render/wii-shots.txt
grep -a "WIIPOUT3_SHOT" build/render/ref-replay.log | tr -d '\r' > build/render/ref-shots.txt
cmp -s build/render/ref-shots.txt build/render/wii-shots.txt \
    || { echo "RESULT: the Wii shot other G frames or sizes than the reference"; exit 1; }

echo "== Compare"
# shellcheck disable=SC2086
MSYS_NO_PATHCONV=1 docker run --rm -v "$(cygpath -m "$ROOT" 2>/dev/null || echo "$ROOT"):/src" -w /src "$IMAGE" \
    python3 tools/shot_compare.py build/render/ref build/wii-smoke/shots build/render/diff $NAMES
echo "RESULT: every shot matches the desktop Classic picture (sheets in build/render/diff)"
