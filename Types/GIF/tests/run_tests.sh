#!/bin/sh
# Build and run the GIF plugin tests against an already-built GView tree.
# Usage: Types/GIF/tests/run_tests.sh [build-dir] [bin-dir]
set -eu

ROOT="$(CDPATH= cd -- "$(dirname "$0")/../../.." && pwd)"
BUILD_DIR="${1:-$ROOT/build}"
BIN_DIR="${2:-}"

if [ -z "$BIN_DIR" ]; then
    if [ -d "$ROOT/bin/Release" ]; then
        BIN_DIR="$ROOT/bin/Release"
    elif [ -d "$ROOT/bin/Debug" ]; then
        BIN_DIR="$ROOT/bin/Debug"
    else
        echo "Could not find bin/Release or bin/Debug. Build GView first." >&2
        exit 1
    fi
fi

mkdir -p "$BUILD_DIR"
OUT="$BUILD_DIR/gif_plugin_tests"
SAN_FLAGS=""
if [ "${GIF_TEST_SANITIZE:-0}" = "1" ]; then
    SAN_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer"
fi

# shellcheck disable=SC2086
g++ -std=c++20 -O0 -g -DBUILD_FOR_UNIX $SAN_FLAGS \
    -I"$ROOT/Types/GIF/include" \
    -I"$ROOT/GViewCore/include" \
    -I"$ROOT/AppCUI" \
    "$ROOT/Types/GIF/tests/test_gif.cpp" \
    "$ROOT/Types/GIF/src/GIFFile.cpp" \
    "$ROOT/Types/GIF/src/stb_image_impl.cpp" \
    -L"$BIN_DIR" -lGViewCore -lAppCUI \
    -Wl,-rpath,"$BIN_DIR" \
    -o "$OUT"

"$OUT"
