#!/usr/bin/env bash
# Copy the game data from the Mac install to the headset (skips files already there with the same size).
# Usage: scripts/push-gamedata.sh [--device <serial>] [source dir]
#   source dir  default ~/Library/Application Support/Homeworld
#   --device    the headset (or ANDROID_SERIAL); needed only with several attached
set -euo pipefail
source "$(dirname "$0")/env.sh"

SRC=""
DEVICE=""
while [ $# -gt 0 ]; do
    case "$1" in
        --device)
            DEVICE="${2:-}"
            if [ -z "$DEVICE" ]; then echo "--device needs a serial (see: adb devices)" >&2; exit 1; fi
            shift ;;
        -*) echo "unknown option: $1" >&2; exit 1 ;;
        *)
            if [ -n "$SRC" ]; then echo "more than one source folder: $1" >&2; exit 1; fi
            SRC="$1" ;;
    esac
    shift
done
SRC="${SRC:-$HOME/Library/Application Support/Homeworld}"

choose_device "$DEVICE"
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
