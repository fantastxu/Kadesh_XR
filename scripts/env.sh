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

DEPS="$ROOT/deps"
SYSROOT="$DEPS/sysroot"

JAVA_HOME="${JAVA_HOME:-/Applications/Android Studio.app/Contents/jbr/Contents/Home}"
export JAVA_HOME

if [ ! -d "$NDK" ]; then
    echo "NDK not found at $NDK (set ANDROID_NDK_HOME or install NDK $NDK_VERSION via sdkmanager)" >&2
    exit 1
fi
