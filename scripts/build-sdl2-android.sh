#!/usr/bin/env bash
# Download, verify and build SDL2 for Android arm64 into deps/sysroot.
set -euo pipefail
source "$(dirname "$0")/env.sh"

mkdir -p "$DEPS"
TARBALL="$DEPS/SDL2-$SDL2_VERSION.tar.gz"
SRC="$DEPS/SDL2-$SDL2_VERSION"
BUILD="$DEPS/build-sdl2"

if [ ! -f "$TARBALL" ]; then
    curl -fL -o "$TARBALL" "$SDL2_URL"
fi
echo "$SDL2_SHA256  $TARBALL" | shasum -a 256 -c -

if [ ! -d "$SRC" ]; then
    tar -xzf "$TARBALL" -C "$DEPS"
fi

cmake -S "$SRC" -B "$BUILD" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI="$ANDROID_ABI" \
    -DANDROID_PLATFORM="android-$ANDROID_API" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="$SYSROOT" \
    -DSDL_SHARED=ON \
    -DSDL_STATIC=OFF
cmake --build "$BUILD"
cmake --install "$BUILD"

echo "SDL2 $SDL2_VERSION installed to $SYSROOT"
