#!/usr/bin/env bash
# Build engine for Android arm64 and package a debug APK.
# Usage: scripts/build-android.sh [--install] [--xr-operator]
#   --install      adb install, launch, follow logcat
#   --xr-operator  bundle the Meta XR Operator API layer (AI agent MCP access; debug use only)
set -euo pipefail
source "$(dirname "$0")/env.sh"

INSTALL=0
XR_OPERATOR=0
for arg in "$@"; do
    case "$arg" in
        --install) INSTALL=1 ;;
        --xr-operator) XR_OPERATOR=1 ;;
        *) echo "unknown option: $arg" >&2; exit 1 ;;
    esac
done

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

# Meta XR Operator: Gradle adds this folder to the debug source set only when it exists.
XROP="$APK/app/xroperator"
rm -rf "$XROP"
if [ "$XR_OPERATOR" = 1 ]; then
    # The "unity" AAR is plain Android (no Unity classes): the layer .so, its implicit-layer
    # manifest, the MediaProjection Java classes for screen capture, and the manifest entries
    # (INTERNET for the MCP server on port 8720, com.oculus.experimental.enabled).
    AAR="$XR_OPERATOR_DIR/android/XrApiLayer_METAX_operator_unity_android.aar"
    if [ ! -f "$AAR" ]; then
        echo "Meta XR Operator not found at $XR_OPERATOR_DIR (run: $METAVR tools install xroperator)" >&2
        exit 1
    fi
    mkdir -p "$XROP"
    cp "$AAR" "$XROP/xr-operator.aar"
    echo "Bundling Meta XR Operator $XR_OPERATOR_VERSION"
fi

echo "sdk.dir=$ANDROID_SDK" > "$APK/local.properties"
(cd "$APK" && ./gradlew assembleDebug)
OUT="$APK/app/build/outputs/apk/debug/app-debug.apk"
echo "APK: $OUT"

if [ "$INSTALL" = 1 ]; then
    "$ADB" install -r "$OUT"
    if [ "$XR_OPERATOR" = 1 ]; then
        # None of these survive a headset reboot. prox_close keeps the headset rendering off-face
        # (undo: am broadcast -a com.oculus.vrpowermanager.automation_disable).
        "$ADB" shell setprop debug.oculus.experimentalEnabled 1
        "$ADB" shell setprop debug.meta_xr_operator.request_capture_permission 1
        # Pre-grant MediaProjection so the capture consent dialog doesn't show (and steal input
        # focus) on every launch. Kept across install -r, cleared by uninstall.
        # Undo: appops set $APP_ID PROJECT_MEDIA default
        "$ADB" shell appops set "$APP_ID" PROJECT_MEDIA allow
        "$ADB" shell am broadcast -a com.oculus.vrpowermanager.prox_close >/dev/null
        "$ADB" forward tcp:8720 tcp:8720
    fi
    "$ADB" logcat -c
    "$ADB" shell am start -n "$APP_ID/$APP_ACTIVITY"
    "$ADB" logcat -s SDL SDL/APP Homeworld HWInput
fi
