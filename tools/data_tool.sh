#!/bin/sh
# Extracts a WipEout 3 CUE/BIN or CHD into assets/ in Docker. Run from the repo
# root: sh tools/data_tool.sh IMAGE [OUT]. disc_import rejects non-SCES-02845 discs.
set -eu

container() {
    W=/src/build/datatool
    OBJ=$W/obj
    DEPS=$W/deps
    PIN=$(sed -n "s/^SDL_RELEASE := //p" src/release_deps.mk | tr -d "\r")
    SRC=$DEPS/$PIN
    SHA=$(sed -n "s/^SDL_RELEASE_SHA256 := //p" src/release_deps.mk | tr -d "\r")
    TAR=$DEPS/$PIN.tar.gz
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

    # Static SDL3 with no windowing backends. Same options as tools/endian_check.sh.
    if [ ! -f "$W/sdl/lib/libSDL3.a" ]; then
        cmake -S "$SRC" -B "$W/sdl-build" -DCMAKE_BUILD_TYPE=Release \
            -DCMAKE_INSTALL_PREFIX="$W/sdl" -DCMAKE_INSTALL_LIBDIR=lib \
            -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF \
            -DSDL_TEST_LIBRARY=OFF -DSDL_UNIX_CONSOLE_BUILD=ON > "$W/sdl-build.log" 2>&1
        cmake --build "$W/sdl-build" -j"$(nproc)" >> "$W/sdl-build.log" 2>&1
        cmake --install "$W/sdl-build" >> "$W/sdl-build.log" 2>&1
    fi

    # A Windows checkout has CRLF endings, which break the build's shell scripts.
    # Build from an LF copy; mtimes are kept so existing objects stay current.
    T=$W/tree
    rm -rf "$T"
    mkdir -p "$T"
    (cd /src && tar --exclude=./build --exclude=./.git -cf - .) | tar -xf - -C "$T"
    (cd "$T" && grep -rlI "$(printf '\r')" . || true) | while IFS= read -r f; do
        sed -i 's/\r$//' "$T/$f"
        touch -r "/src/$f" "$T/$f"
    done

    make -j"$(nproc)" -C "$T" BUILD="$OBJ" MUSIC_CODECS=1 SDL_CFLAGS="-I$W/sdl/include" \
        SDL_LIBS="$W/sdl/lib/libSDL3.a -lm -ldl -lpthread" "$OBJ/wiipout3-data" > "$W/build.log" 2>&1 \
        || { tail -n 20 "$W/build.log"; exit 2; }

    "$OBJ/wiipout3-data" "/disc/$DISC_NAME" /out
}

if [ "${1:-}" = --container ]; then
    container
    exit
fi

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
[ -n "${1:-}" ] || { echo 'usage: make data-tool IMAGE=/path/disc.cue-or-chd [OUT=dir]' >&2; exit 2; }
IMAGE_FILE="$1"
[ -f "$IMAGE_FILE" ] || { echo "missing disc image: $IMAGE_FILE" >&2; exit 2; }
DISC_DIR="$(cd "$(dirname "$IMAGE_FILE")" && pwd)"
DISC_NAME="$(basename "$IMAGE_FILE")"
OUT_DIR="${2:-$ROOT/build/datatool/assets}"
mkdir -p "$OUT_DIR"
OUT_DIR="$(cd "$OUT_DIR" && pwd)"
IMAGE="wiipout3-datatool:1"
if ! docker image inspect "$IMAGE" > /dev/null 2>&1; then
    docker build -t "$IMAGE" "$ROOT/tools/datatool_docker"
fi
# MSYS_NO_PATHCONV stops Git Bash rewriting mount paths; tr drops CRLF from a Windows checkout.
MSYS_NO_PATHCONV=1 docker run --rm -v "$ROOT:/src" -v "$DISC_DIR:/disc:ro" -v "$OUT_DIR:/out" \
    -e DISC_NAME="$DISC_NAME" -w /src "$IMAGE" sh -c "tr -d '\\r' < tools/data_tool.sh | sh -s -- --container"
echo "Copy $OUT_DIR to apps/wiipout3/assets/ on the SD card or USB drive."
