#!/bin/sh
# Runs the asset capture checks little-endian (native) and big-endian (32-bit
# PowerPC under qemu-user) against one retail import and prints a table.
# Run from the repo root on the host. Env: WIIPOUT3_DISC (the .cue),
# WIIPOUT3_ENDIAN_IMAGE. Everything is written under build/endian/.
set -eu

# Container side: SDL3 for both hosts, the disc import, then every check.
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
    # The Windows checkout has CRLF endings, which break direct execution of
    # shebang scripts such as tools/check_capture.sh. Build from an LF copy;
    # mtimes are kept so existing objects stay up to date.
    mirror_tree() {
        T=$OUT/tree
        rm -rf "$T"
        mkdir -p "$T"
        (cd /src && tar --exclude=./build --exclude=./.git -cf - .) | tar -xf - -C "$T"
        (cd "$T" && find . -type f) | while IFS= read -r f; do
            if grep -Iq . "$T/$f" && grep -q "$(printf '\r')" "$T/$f"; then
                sed -i 's/\r$//' "$T/$f"
                touch -r "/src/$f" "$T/$f"
            fi
        done
    }
    mirror_tree
    mkdir -p "$OUT/le" "$OUT/be"
    sdl_build "$OUT/le"
    sdl_build "$OUT/be" -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=powerpc \
        -DCMAKE_C_COMPILER=powerpc-linux-gnu-gcc

    LE_CF="-I$OUT/le/sdl/include"
    LE_LIBS="$OUT/le/sdl/lib/libSDL3.a -lm -ldl -lpthread"
    BE_CF="-I$OUT/be/sdl/include"
    BE_LIBS="$OUT/be/sdl/lib/libSDL3.a -lm -ldl -lpthread"
    make_le() { make -C "$OUT/tree" BUILD="$OUT/le" MUSIC_CODECS=0 SDL_CFLAGS="$LE_CF" SDL_LIBS="$LE_LIBS" "$@"; }
    # Sanitizer flags are dropped for PowerPC (see ppc-cc); the runner executes under qemu.
    make_be() { make -C "$OUT/tree" BUILD="$OUT/be" MUSIC_CODECS=0 SDL_CFLAGS="$BE_CF" SDL_LIBS="$BE_LIBS" \
        CC="sh /src/tools/endian_docker/ppc-cc" AR=powerpc-linux-gnu-ar \
        CHECK_RUNNER="sh /src/tools/endian_docker/ppc-run" "$@"; }

    make_le "$OUT/le/ship3out"
    ASSETS=$XDG_DATA_HOME/ship3out/assets
    if [ ! -f "$ASSETS/manifest.txt" ]; then
        "$OUT/le/ship3out" --import "/disc/$DISC_NAME" --assets "$ASSETS" > "$OUT/logs/import.log" 2>&1 \
            || { cat "$OUT/logs/import.log"; echo "disc import failed" >&2; exit 2; }
    fi

    # Asset capture aggregates from the Makefile (RUN_CAPTURE / RUN_ASSET_CHECK).
    TARGETS="check-game-boot check-game-boot-split check-game-archive check-game-circuit
        check-game-models check-game-race-assets check-game-race-resources
        check-game-racer-construction check-game-runtime check-game-scene-models
        check-game-ship-construction check-game-text-resources check-game-texture-store
        check-race-prepare check-route-markers check-game-loading-screen
        check-game-race-restart check-game-record-name check-nfe-state check-mdec check-vlc"

    # PASS, FAIL or skipped-77, from make's status and the skip marker it leaves.
    run_target() { # SIDE TARGET
        side=$1 t=$2
        dir=$OUT/$side
        rm -f "$dir/skipped-checks/$t"
        if "make_$side" "$t" > "$OUT/logs/$side-$t.log" 2>&1; then
            if [ -e "$dir/skipped-checks/$t" ]; then echo skipped-77; else echo PASS; fi
        else
            echo FAIL
        fi
    }

    bad=0
    printf '\n%-30s %-12s %-12s\n' check LE BE
    for t in $TARGETS; do
        le=$(run_target le "$t")
        be=$(run_target be "$t")
        printf '%-30s %-12s %-12s\n' "$t" "$le" "$be"
        if [ "$le" = PASS ] && [ "$be" = FAIL ]; then
            bad=1
            echo "--- $t BE first lines:"
            grep -v '^make\[' "$OUT/logs/be-$t.log" | head -n 5 | sed 's/^/    /'
        fi
    done
    echo
    if [ "$bad" -ne 0 ]; then echo "RESULT: big-endian failures where little-endian passed"; exit 1; fi
    echo "RESULT: no big-endian failure where little-endian passed"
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
# MSYS_NO_PATHCONV stops Git Bash from rewriting the mount paths.
MSYS_NO_PATHCONV=1 exec docker run --rm -v "$ROOT:/src" -v "$DISC_DIR:/disc:ro" \
    -e DISC_NAME="$DISC_NAME" -w /src "$IMAGE" sh tools/endian_check.sh --container
