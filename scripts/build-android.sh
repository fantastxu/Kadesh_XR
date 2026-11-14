#!/usr/bin/env bash
# Build engine for Android arm64 and package a debug APK.
# Usage: scripts/build-android.sh [--install]   (--install: adb install, launch, follow logcat)
set -euo pipefail
source "$(dirname "$0")/env.sh"

if [ ! -f "$SYSROOT/lib/libSDL2.so" ]; then
    "$ROOT/scripts/build-sdl2-android.sh"
fi
if [ ! -f "$SYSROOT/lib/libgl4es.a" ]; then
    "$ROOT/scripts/build-gl4es-android.sh"
fi
if [ ! -f "$SYSROOT/include/openxr/openxr.h" ]; then
    "$ROOT/scripts/fetch-openxr-headers.sh"
fi

CROSS="$ROOT/android/cross"
cat > "$CROSS/local-paths.ini" <<EOF
[constants]
ndk = '$NDK'
deps = '$SYSROOT'
EOF

BUILD="$ROOT/engine/build-android"
if [ ! -d "$BUILD" ]; then
    meson setup "$BUILD" "$ROOT/engine" \
        --cross-file "$CROSS/local-paths.ini" \
        --cross-file "$CROSS/aarch64-android32.meson-cross-build-definition.txt" \
        --buildtype=debugoptimized \
        -Ddebug_asserts=false \
        -Dmovies=false
fi
ninja -C "$BUILD"

APK="$ROOT/android/apk"
LIBS="$APK/app/libs/$ANDROID_ABI"
mkdir -p "$LIBS"
cp "$BUILD/libmain.so" "$SYSROOT/lib/libSDL2.so" \
   "$NDK_TOOLCHAIN/sysroot/usr/lib/aarch64-linux-android/libc++_shared.so" "$LIBS/"

echo "sdk.dir=$ANDROID_SDK" > "$APK/local.properties"
(cd "$APK" && ./gradlew assembleDebug)
OUT="$APK/app/build/outputs/apk/debug/app-debug.apk"
echo "APK: $OUT"

if [ "${1:-}" = "--install" ]; then
    "$ADB" install -r "$OUT"
    "$ADB" logcat -c
    "$ADB" shell am start -n "$APP_ID/$APP_ACTIVITY"
    "$ADB" logcat -s SDL SDL/APP Homeworld HWInput
fi
