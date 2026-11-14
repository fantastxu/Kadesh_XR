#!/usr/bin/env bash
# Fetch the OpenXR headers (Khronos OpenXR-SDK, pinned tag) into deps/sysroot/include/openxr.
set -euo pipefail
source "$(dirname "$0")/env.sh"

SRC="$DEPS/openxr-sdk"
if [ ! -d "$SRC/.git" ]; then
    git clone --quiet --depth 1 --branch "release-$OPENXR_VERSION" "$OPENXR_SDK_REPO" "$SRC"
fi
test "$(git -C "$SRC" rev-parse HEAD)" = "$OPENXR_SDK_COMMIT"

mkdir -p "$SYSROOT/include"
rm -rf "$SYSROOT/include/openxr"
cp -R "$SRC/include/openxr" "$SYSROOT/include/openxr"
echo "OpenXR headers $OPENXR_VERSION -> $SYSROOT/include/openxr"
