# Shared settings for the Android build scripts. Source, don't execute.

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

ANDROID_SDK="${ANDROID_HOME:-$HOME/Library/Android/sdk}"
NDK_VERSION="27.0.11902837"
NDK="${ANDROID_NDK_HOME:-$ANDROID_SDK/ndk/$NDK_VERSION}"
NDK_TOOLCHAIN="$NDK/toolchains/llvm/prebuilt/darwin-x86_64"
ANDROID_API=32
ANDROID_ABI=arm64-v8a
ADB="$ANDROID_SDK/platform-tools/adb"

# Must match applicationId in android/apk/app/build.gradle.
APP_ID="org.homeworldxr.homeworld"
APP_ACTIVITY="org.homeworldxr.homeworld.HomeworldActivity"  # subclass of SDL's SDLActivity
# Where the game looks for data on the device (SDL_AndroidGetExternalStoragePath).
DEVICE_DATA_DIR="/sdcard/Android/data/$APP_ID/files"

SDL2_VERSION="2.30.9"
SDL2_SHA256="24b574f71c87a763f50704bbb630cbe38298d544a1f890f099a4696b1d6beba4"
SDL2_URL="https://github.com/libsdl-org/SDL/releases/download/release-${SDL2_VERSION}/SDL2-${SDL2_VERSION}.tar.gz"

# gl4es: translates the game's fixed-function GL 1.x into GLES 2 (runs on an ES 3 context too).
# MIT. Pinned to a master commit (latest tag v1.1.6 is from 2024).
GL4ES_REPO="https://github.com/ptitSeb/gl4es.git"
GL4ES_COMMIT="34cd5a0b0cc2f40e2e099700162b98ab2393bda2"  # 2026-09-28

# OpenXR (Apache-2.0). Headers from the Khronos SDK tag; the Android loader .so comes from
# Maven (org.khronos.openxr:openxr_loader_for_android) via Gradle and is dlopen()ed at runtime.
# Keep the version in android/apk/app/build.gradle in sync.
OPENXR_VERSION="1.1.63"
OPENXR_SDK_REPO="https://github.com/KhronosGroup/OpenXR-SDK.git"
OPENXR_SDK_COMMIT="f2448a8797c85814aa892efc1ab8707900fbcc78"  # tag release-1.1.63, 2026-09-02

# Meta XR Operator (experimental OpenXR API layer + MCP server for AI agents; Meta SDK license).
# Installed by `$METAVR tools install xroperator`; bundled into the debug APK only with
# `scripts/build-android.sh --xr-operator`.
METAVR="$ROOT/deps/tools/metavr/node_modules/.bin/metavr"
XR_OPERATOR_VERSION="207.0.1"
XR_OPERATOR_DIR="${XR_OPERATOR_DIR:-$HOME/Library/Application Support/metavr/tools/meta-xr-operator/meta-xr-operator-standalone-public-v$XR_OPERATOR_VERSION}"

DEPS="$ROOT/deps"
SYSROOT="$DEPS/sysroot"

JAVA_HOME="${JAVA_HOME:-/Applications/Android Studio.app/Contents/jbr/Contents/Home}"
export JAVA_HOME

if [ ! -d "$NDK" ]; then
    echo "NDK not found at $NDK (set ANDROID_NDK_HOME or install NDK $NDK_VERSION via sdkmanager)" >&2
    exit 1
fi
