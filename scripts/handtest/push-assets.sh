#!/bin/bash
# Copy the hand recognition test's step list, cards and voice lines (scripts/handtest/out/, made by
# gen-assets.py) to the headset: /sdcard/Android/data/<APP_ID>/files/handtest/.
# Run results (handtest/runs/) are left alone. Usage:
#   scripts/handtest/push-assets.sh [--device <serial>]   (or ANDROID_SERIAL; only with several attached)
# Bash (on Windows use Git Bash). Without it: adb push steps.txt, cards/ and audio/ into that folder,
# or push nothing and the game shows its built-in English prompts as text on the HUD.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
source "$HERE/../env.sh"
DEVICE=""
while [ $# -gt 0 ]; do
    case "$1" in
        --device)
            DEVICE="${2:-}"
            if [ -z "$DEVICE" ]; then echo "--device needs a serial (see: adb devices)" >&2; exit 1; fi
            shift ;;
        *) echo "unknown option: $1" >&2; exit 1 ;;
    esac
    shift
done
OUT="$HERE/out"
DEST="/sdcard/Android/data/$APP_ID/files/handtest"
if [ ! -d "$OUT/cards" ]; then
    echo "no $OUT/cards: run python3 -I scripts/handtest/gen-assets.py first" >&2
    exit 1
fi
choose_device "$DEVICE"
"$ADB" shell mkdir -p "$DEST/cards" "$DEST/audio"
# made by adb's shell user: the game must create runs/ in it; keep the setgid bit (group ext_data_rw),
# without it files pushed later vanish and the game's run files can't be read over adb
"$ADB" shell chmod 2777 "$DEST"
"$ADB" push "$HERE/steps.txt" "$DEST/steps.txt" >/dev/null
"$ADB" push "$OUT/cards/." "$DEST/cards/" >/dev/null
[ -d "$OUT/audio" ] && "$ADB" push "$OUT/audio/." "$DEST/audio/" >/dev/null
echo "pushed to $DEST: steps.txt, $(ls "$OUT/cards" | wc -l | tr -d ' ') cards, $(ls "$OUT/audio" 2>/dev/null | wc -l | tr -d ' ') voice lines"
