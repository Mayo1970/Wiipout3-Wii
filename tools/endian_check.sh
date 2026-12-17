#!/bin/sh
# Replays tests/demos/race1.dmo natively (little-endian) and as 32-bit PowerPC
# (big-endian, qemu-user); each must match all of the demo's picture checks.
# Run from the repo root. Env: WIIPOUT3_DISC (.cue), WIIPOUT3_ENDIAN_IMAGE.
set -eu

container() {
    OUT=/src/build/endian
    export HOME=$OUT/home XDG_DATA_HOME=$OUT/xdg SDL_VIDEO_DRIVER=dummy SDL_AUDIO_DRIVER=dummy
    mkdir -p "$HOME" "$XDG_DATA_HOME" "$OUT/logs"

    # The same pinned SDL release and patch as the Makefile (src/release_deps.mk).
    PIN=$(sed -n "s/^SDL_RELEASE := //p" src/release_deps.mk | tr -d "\r")
    SHA=$(sed -n "s/^SDL_RELEASE_SHA256 := //p" src/release_deps.mk | tr -d "\r")
    DEPS=$OUT/deps
    TAR=$DEPS/$PIN.tar.gz
    SRC=$DEPS/$PIN
    mkdir -p "$DEPS"
    if [ ! -f "$TAR" ]; then
        curl -fsSL -o "$TAR.tmp" "https://github.com/libsdl-org/SDL/releases/download/release-${PIN#SDL3-}/$PIN.tar.gz"
        echo "$SHA  $TAR.tmp" | sha256sum -c -
        mv "$TAR.tmp" "$TAR"
    fi
    if [ ! -f "$SRC/CMakeLists.txt" ]; then
        tar -xzf "$TAR" -C "$DEPS"
        patch -p1 -s -d "$SRC" < src/sdl3-release.patch
    fi

    sdl_build() { # DIR [extra cmake args]: static SDL3 with no windowing backends
        dir=$1; shift
        [ -f "$dir/sdl/lib/libSDL3.a" ] && return 0
        cmake -S "$SRC" -B "$dir/sdl-build" -DCMAKE_BUILD_TYPE=Release \
            -DCMAKE_INSTALL_PREFIX="$dir/sdl" -DCMAKE_INSTALL_LIBDIR=lib \
            -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF \
            -DSDL_TEST_LIBRARY=OFF -DSDL_UNIX_CONSOLE_BUILD=ON "$@" > "$dir/sdl-build.log" 2>&1
        cmake --build "$dir/sdl-build" -j"$(nproc)" >> "$dir/sdl-build.log" 2>&1
        cmake --install "$dir/sdl-build" >> "$dir/sdl-build.log" 2>&1
    }
    # A Windows checkout has CRLF endings, which break the build's shell scripts.
    # Build from an LF copy; mtimes are kept so existing objects stay current.
    T=$OUT/tree
    rm -rf "$T"
    mkdir -p "$T"
    (cd /src && tar --exclude=./build --exclude=./.git -cf - .) | tar -xf - -C "$T"
    (cd "$T" && grep -rlI "$(printf '\r')" . || true) | while IFS= read -r f; do
        sed -i 's/\r$//' "$T/$f"
        touch -r "/src/$f" "$T/$f"
    done
    mkdir -p "$OUT/le" "$OUT/be"
    sdl_build "$OUT/le"
    sdl_build "$OUT/be" -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=powerpc \
        -DCMAKE_C_COMPILER=powerpc-linux-gnu-gcc

    J=$(nproc)
    make -j"$J" -C "$T" BUILD="$OUT/le" MUSIC_CODECS=0 SDL_CFLAGS="-I$OUT/le/sdl/include" \
        SDL_LIBS="$OUT/le/sdl/lib/libSDL3.a -lm -ldl -lpthread" "$OUT/le/ship3out" > "$OUT/logs/le-build.log" 2>&1 \
        || { tail -n 20 "$OUT/logs/le-build.log"; exit 2; }
    # PowerPC has no lock-free 64-bit atomics; libatomic supplies them.
    make -j"$J" -C "$T" BUILD="$OUT/be" MUSIC_CODECS=0 SDL_CFLAGS="-I$OUT/be/sdl/include" \
        SDL_LIBS="$OUT/be/sdl/lib/libSDL3.a -lm -ldl -lpthread -latomic" \
        CC=powerpc-linux-gnu-gcc AR=powerpc-linux-gnu-ar "$OUT/be/ship3out" > "$OUT/logs/be-build.log" 2>&1 \
        || { tail -n 20 "$OUT/logs/be-build.log"; exit 2; }

    ASSETS=$XDG_DATA_HOME/ship3out/assets
    if [ ! -f "$ASSETS/manifest.txt" ]; then
        "$OUT/le/ship3out" --import "/disc/$DISC_NAME" --assets "$ASSETS" > "$OUT/logs/import.log" 2>&1 \
            || { cat "$OUT/logs/import.log"; echo "disc import failed" >&2; exit 2; }
    fi

    REPLAY="--isolated --headless --turbo --fps pal --view classic --assets $ASSETS --replay tests/demos/race1.dmo"
    cd "$T"
    "$OUT/le/ship3out" $REPLAY > "$OUT/logs/le-replay.log" 2>&1 || true
    qemu-ppc -L /usr/powerpc-linux-gnu "$OUT/be/ship3out" $REPLAY > "$OUT/logs/be-replay.log" 2>&1 || true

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
DISC="${WIIPOUT3_DISC:-/d/Repos/Misc/Wipeout3/WipEout 3 - Special Edition (Europe) (En,Fr,De,Es,It).cue}"
[ -f "$DISC" ] || { echo "missing disc image: $DISC" >&2; exit 2; }
DISC_DIR="$(cd "$(dirname "$DISC")" && pwd)"
DISC_NAME="$(basename "$DISC")"
mkdir -p "$ROOT/build/endian"
if ! docker image inspect "$IMAGE" > /dev/null 2>&1; then
    docker build -t "$IMAGE" "$ROOT/tools/endian_docker"
fi
# MSYS_NO_PATHCONV stops Git Bash rewriting mount paths; tr drops CRLF from a Windows checkout.
MSYS_NO_PATHCONV=1 exec docker run --rm -v "$ROOT:/src" -v "$DISC_DIR:/disc:ro" \
    -e DISC_NAME="$DISC_NAME" -w /src "$IMAGE" sh -c "tr -d '\\r' < tools/endian_check.sh | sh -s -- --container"
