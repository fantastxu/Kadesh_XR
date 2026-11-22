#!/usr/bin/env bash
# Build gl4es as a static library for Android arm64 into deps/sysroot.
#   lib:     deps/sysroot/lib/libgl4es.a
#   headers: deps/sysroot/include/gl4es/{GL,GLES,EGL,KHR,gl4esinit.h,...}
set -euo pipefail
source "$(dirname "$0")/env.sh"

SRC="$DEPS/gl4es-src"
BUILD="$DEPS/gl4es-build"

if [ ! -d "$SRC/.git" ]; then
    git clone --quiet "$GL4ES_REPO" "$SRC"
fi
git -C "$SRC" fetch --quiet origin "$GL4ES_COMMIT" 2>/dev/null || true
git -C "$SRC" -c advice.detachedHead=false checkout --quiet "$GL4ES_COMMIT"
test "$(git -C "$SRC" rev-parse HEAD)" = "$GL4ES_COMMIT"
# Our changes on top (Homeworld XR): scripts/patches/gl4es-*.patch
git -C "$SRC" checkout --quiet -- .
for patch in "$(dirname "$0")"/patches/gl4es-*.patch; do
    git -C "$SRC" apply "$(cd "$(dirname "$patch")" && pwd)/$(basename "$patch")"
done

rm -rf "$BUILD"
cmake -S "$SRC" -B "$BUILD" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI="$ANDROID_ABI" \
    -DANDROID_PLATFORM="android-$ANDROID_API" \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DANDROID=ON \
    -DSTATICLIB=ON \
    -DNO_INIT_CONSTRUCTOR=ON \
    -DUSE_ANDROID_LOG=ON \
    -DNOX11=ON
cmake --build "$BUILD" --target GL

mkdir -p "$SYSROOT/lib" "$SYSROOT/include/gl4es"
cp "$SRC/lib/libGL.a" "$SYSROOT/lib/libgl4es.a"  # gl4es writes its output into the source tree
cp -R "$SRC/include/." "$SYSROOT/include/gl4es/"
echo "gl4es $GL4ES_COMMIT -> $SYSROOT/lib/libgl4es.a"
