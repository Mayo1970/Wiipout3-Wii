#!/bin/sh
# Replays tests/demos/race1.dmo with the Wii host core on a little-endian host and
# a 32-bit big-endian PowerPC host (qemu-user); each must match every picture check.
# Run from the repo root. Env: WIIPOUT3_ASSETS (data tool output, default build/datatool/assets).
set -eu

container() {
    OUT=/src/build/endian
    mkdir -p "$OUT/logs"
    T=$OUT/tree
    rm -rf "$T"
    mkdir -p "$T"
    # A Windows checkout has CRLF endings, which break the build. Build from an LF copy.
    (cd /src && tar --exclude=./build --exclude=./.git -cf - .) | tar -xf - -C "$T"
    (cd "$T" && grep -rlI "$(printf '\r')" . || true) | while IFS= read -r f; do
        sed -i 's/\r$//' "$T/$f"
    done
    mkdir -p "$OUT/le" "$OUT/be"

    # The Wii host core with the SDL shim: no SDL3 anywhere in this build.
    make -j"$(nproc)" -C "$T" WII_HOST=1 BUILD="$OUT/le" MUSIC_CODECS=1 MUSIC_SNDFILE=0 \
        SDL_CFLAGS=-Isrc/wii/shim SDL_LIBS= "$OUT/le/wiipout3-replay" > "$OUT/logs/le-build.log" 2>&1 \
        || { tail -n 20 "$OUT/logs/le-build.log"; exit 2; }
    # PowerPC has no lock-free 64-bit atomics; libatomic supplies them.
    make -j"$(nproc)" -C "$T" WII_HOST=1 BUILD="$OUT/be" MUSIC_CODECS=1 MUSIC_SNDFILE=0 \
        SDL_CFLAGS=-Isrc/wii/shim SDL_LIBS= CC=powerpc-linux-gnu-gcc AR=powerpc-linux-gnu-ar \
        REPLAY_LIBS="-lm -pthread -latomic" "$OUT/be/wiipout3-replay" > "$OUT/logs/be-build.log" 2>&1 \
        || { tail -n 20 "$OUT/logs/be-build.log"; exit 2; }

    cd "$T"
    "$OUT/le/wiipout3-replay" /assets tests/demos/race1.dmo > "$OUT/logs/le-replay.log" 2>&1 || true
    qemu-ppc -L /usr/powerpc-linux-gnu "$OUT/be/wiipout3-replay" /assets tests/demos/race1.dmo \
        > "$OUT/logs/be-replay.log" 2>&1 || true

    bad=0
    printf '\n%-20s %s\n' host result
    for side in le be; do
        line=$(grep 'demo: .*checkpoints' "$OUT/logs/$side-replay.log" | tail -n 1)
        case $line in *"all matching"*) r=PASS ;; *) r=FAIL; bad=1 ;; esac
        printf '%-20s %s: %s\n' "$side" "$r" "${line#*demo: }"
    done
    [ "$bad" -eq 0 ] || { echo "RESULT: race1.dmo does not replay on every host"; exit 1; }
    echo "RESULT: race1.dmo replays with every picture check matching on both hosts"
}

if [ "${1:-}" = --container ]; then
    container
    exit
fi

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
IMAGE="${WIIPOUT3_ENDIAN_IMAGE:-wiipout3-endian:1}"
ASSETS="${WIIPOUT3_ASSETS:-$ROOT/build/datatool/assets}"
[ -f "$ASSETS/manifest.txt" ] || { echo "missing data: $ASSETS/manifest.txt (run sh tools/data_tool.sh first)" >&2; exit 2; }
ASSETS_DIR="$(cd "$ASSETS" && pwd)"
mkdir -p "$ROOT/build/endian"
if ! docker image inspect "$IMAGE" > /dev/null 2>&1; then
    docker build -t "$IMAGE" "$ROOT/tools/endian_docker"
fi
# MSYS_NO_PATHCONV stops Git Bash rewriting mount paths; tr drops CRLF from a Windows checkout.
MSYS_NO_PATHCONV=1 exec docker run --rm -v "$(cygpath -m "$ROOT"):/src" -v "$(cygpath -m "$ASSETS_DIR"):/assets:ro" \
    -w /src "$IMAGE" sh -c "tr -d '\\r' < tools/endian_check.sh | sh -s -- --container"
