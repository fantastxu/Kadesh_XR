#!/usr/bin/env bash
# Build engine for Android arm64 and package a debug (default) or signed release APK.
# Usage: scripts/build-android.sh [--install [--device <serial>]] [--xr-operator | --release]
#   --install      adb install, launch, follow logcat
#   --device       the headset to install on (or ANDROID_SERIAL); needed only with several attached
#   --xr-operator  bundle the Meta XR Operator API layer (AI agent MCP access; debug use only;
#                  with --install only on Meta headsets)
#   --release      signed release APK (versionName/versionCode from VERSION, via build.gradle). Signing
#                  settings come from $KADESH_SIGNING_PROPERTIES, default
#                  ~/.kadesh-xr/release-signing.properties (outside the repository).
set -euo pipefail
source "$(dirname "$0")/env.sh"

INSTALL=0
XR_OPERATOR=0
RELEASE=0
DEVICE=""
while [ $# -gt 0 ]; do
    case "$1" in
        --install) INSTALL=1 ;;
        --xr-operator) XR_OPERATOR=1 ;;
        --release) RELEASE=1 ;;
        --device)
            DEVICE="${2:-}"
            if [ -z "$DEVICE" ]; then echo "--device needs a serial (see: adb devices)" >&2; exit 1; fi
            shift ;;
        *) echo "unknown option: $1" >&2; exit 1 ;;
    esac
    shift
done
if [ -n "$DEVICE" ] && [ "$INSTALL" = 0 ]; then
    echo "--device only makes sense with --install" >&2
    exit 1
fi
if [ "$RELEASE" = 1 ] && [ "$XR_OPERATOR" = 1 ]; then
    echo "--release and --xr-operator can't be combined: XR Operator is for debug builds only." >&2
    exit 1
fi
if [ "$RELEASE" = 1 ]; then
    SIGNING="${KADESH_SIGNING_PROPERTIES:-$HOME/.kadesh-xr/release-signing.properties}"
    if [ ! -f "$SIGNING" ]; then
        KEYTOOL="$JAVA_HOME/bin/keytool"
        cat >&2 <<EOM
Release signing settings not found: $SIGNING
Create a keystore and the properties file OUTSIDE the repository, for example:

  mkdir -p ~/.kadesh-xr && chmod 700 ~/.kadesh-xr
  "$KEYTOOL" -genkeypair -keystore ~/.kadesh-xr/release.keystore -storetype PKCS12 \\
      -alias kadeshxr -keyalg RSA -keysize 4096 -validity 10958 -dname "CN=Kadesh XR"
  # then write ~/.kadesh-xr/release-signing.properties (chmod 600):
  #   storeFile=/absolute/path/to/release.keystore
  #   storePassword=...
  #   keyAlias=kadeshxr
  #   keyPassword=...

Or point KADESH_SIGNING_PROPERTIES at an existing file. Keep the keystore safe and backed up:
updates to an installed app must be signed with the same key.
EOM
        exit 1
    fi
    export KADESH_SIGNING_PROPERTIES="$SIGNING"
fi

# Before the build, so that a wrong or missing device doesn't show up only after it.
if [ "$INSTALL" = 1 ]; then
    choose_device "$DEVICE"
    if [ "$XR_OPERATOR" = 1 ]; then
        case "$DEVICE_MAKER" in     # (same test as headset-awake-watch.sh)
        Oculus|Meta*) ;;
        *)
            echo "--xr-operator works only on Meta headsets; $ANDROID_SERIAL is a ${DEVICE_MAKER:-?} ${DEVICE_MODEL:-?}. Install without it." >&2
            exit 1 ;;
        esac
    fi
fi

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
# Version shown in the game: VERSION (release) or VERSION-dev <hash> (scripts/version.sh).
if [ "$RELEASE" = 1 ]; then
    "$ROOT/scripts/version.sh" --release --configure "$BUILD"
else
    "$ROOT/scripts/version.sh" --configure "$BUILD"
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
if [ "$RELEASE" = 1 ]; then
    (cd "$APK" && ./gradlew assembleRelease)
    OUT="$APK/app/build/outputs/apk/release/app-release.apk"
    if [ ! -f "$OUT" ]; then
        echo "No signed APK at $OUT (check $KADESH_SIGNING_PROPERTIES)" >&2
        exit 1
    fi
    "$ANDROID_SDK/build-tools/$(ls "$ANDROID_SDK/build-tools" | sort -V | tail -1)/apksigner" verify "$OUT"
else
    (cd "$APK" && ./gradlew assembleDebug)
    OUT="$APK/app/build/outputs/apk/debug/app-debug.apk"
fi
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
