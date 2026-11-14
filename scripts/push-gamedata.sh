#!/usr/bin/env bash
# Copy the game data from the Mac install to the headset (skips files already there with the same size).
# Usage: scripts/push-gamedata.sh [source dir]   (default: ~/Library/Application Support/Homeworld)
set -euo pipefail
source "$(dirname "$0")/env.sh"

SRC="${1:-$HOME/Library/Application Support/Homeworld}"

"$ADB" shell mkdir -p "$DEVICE_DATA_DIR"
for f in Homeworld.big HW_Comp.vce HW_Music.wxd; do
    if [ ! -f "$SRC/$f" ]; then
        echo "missing $SRC/$f" >&2
        exit 1
    fi
    local_size=$(stat -f %z "$SRC/$f")
    remote_size=$("$ADB" shell stat -c %s "$DEVICE_DATA_DIR/$f" 2>/dev/null | tr -d '\r' || true)
    if [ "$local_size" = "$remote_size" ]; then
        echo "$f: already on device"
    else
        "$ADB" push "$SRC/$f" "$DEVICE_DATA_DIR/$f"
    fi
done
