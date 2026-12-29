#!/usr/bin/env bash
# Kadesh XR: copy the Homeworld game data from your own Steam copy to the headset over USB.
#
# Usage: ./install-data.sh [--device <serial>] [folder containing homeworld.big, HW_Comp.vce, HW_Music.wxd]
#
# --device (or ANDROID_SERIAL) picks the headset when several Android devices are connected.
#
# Without a folder it looks in the usual Steam library locations for
#   steamapps/common/Homeworld/Homeworld1Classic/Data
# (Homeworld Remastered Collection). Needs adb (Android platform-tools) and a headset in
# developer mode, connected by USB, with Kadesh XR installed.
set -euo pipefail

APP_ID="me.bowie.kadeshxr"
DEST="/sdcard/Android/data/$APP_ID/files"
FILES=(Homeworld.big HW_Comp.vce HW_Music.wxd)

die() { echo "Error: $*" >&2; exit 1; }

SRC=""
WANT="${ANDROID_SERIAL:-}"
while [ $# -gt 0 ]; do
    case "$1" in
        --device)
            WANT="${2:-}"
            [ -n "$WANT" ] || die "--device needs a serial number."
            shift ;;
        --*) die "unknown option: $1" ;;
        *)
            [ -z "$SRC" ] || die "more than one folder given: $1 (put a path with spaces in quotes)"
            SRC="$1" ;;
    esac
    shift
done

# --- adb ---
ADB_OVERRIDE="${ADB:-}"  # set ADB=/path/to/adb to pick one
ADB=""
for c in "$ADB_OVERRIDE" "$(command -v adb 2>/dev/null || true)" \
         "$HOME/Library/Android/sdk/platform-tools/adb" "$HOME/Android/Sdk/platform-tools/adb"; do
    if [ -n "$c" ] && [ -x "$c" ]; then ADB="$c"; break; fi
done
[ -n "$ADB" ] || die "adb not found. Install Android platform-tools (https://developer.android.com/tools/releases/platform-tools) and put adb on your PATH."

# --- which device ---
tab="$(printf '\t')"
count=0; found=""; only=""; lines=""
while IFS= read -r line; do
    case "$line" in *"$tab"*) ;; *) continue ;; esac
    serial="${line%%"$tab"*}"
    state="${line#*"$tab"}"
    count=$((count + 1)); only="$serial"
    if [ -z "$WANT" ] || [ "$serial" = "$WANT" ]; then found="$state"; fi
    model="($state)"
    if [ "$state" = device ]; then
        # (stdin closed: adb shell would eat the rest of the list)
        model="$("$ADB" -s "$serial" shell getprop ro.product.model </dev/null 2>/dev/null | tr -d '\r' || true)"
    fi
    lines="$lines
  $serial  $model"
done <<EOF_DEVICES
$("$ADB" devices 2>/dev/null | tr -d '\r' || true)
EOF_DEVICES
[ "$count" != 0 ] || die "no headset found. Connect the headset by USB, put it on and allow USB debugging, then run this again."
if [ -z "$WANT" ]; then
    [ "$count" = 1 ] || die "several Android devices are connected. Unplug the others, or run again with --device <serial>:$lines"
    WANT="$only"
fi
[ -n "$found" ] || die "device $WANT is not connected. Connected:$lines"
[ "$found" = device ] || die "the headset $WANT is not ready ($found). Put it on and allow USB debugging, then run this again."
export ANDROID_SERIAL="$WANT"   # every adb call below uses it

# --- find the data folder ---
find_file() {  # case-insensitive lookup of $2 in folder $1
    local f
    for f in "$1"/*; do
        [ -f "$f" ] || continue
        if [ "$(basename "$f" | tr '[:upper:]' '[:lower:]')" = "$(echo "$2" | tr '[:upper:]' '[:lower:]')" ]; then
            echo "$f"; return 0
        fi
    done
    return 1
}
has_data() { local n; for n in "${FILES[@]}"; do find_file "$1" "$n" >/dev/null || return 1; done; }

if [ -z "$SRC" ]; then
    libraries=("$HOME/.local/share/Steam" "$HOME/.steam/steam" "$HOME/.steam/root"
               "$HOME/.var/app/com.valvesoftware.Steam/.local/share/Steam"
               "$HOME/Library/Application Support/Steam")
    # Extra Steam libraries listed in libraryfolders.vdf ("path" "...").
    for base in "${libraries[@]}"; do
        vdf="$base/steamapps/libraryfolders.vdf"
        [ -f "$vdf" ] || continue
        while IFS= read -r p; do libraries+=("$p"); done < <(sed -n 's/^[[:space:]]*"path"[[:space:]]*"\(.*\)"/\1/p' "$vdf")
    done
    for lib in "${libraries[@]}"; do
        cand="$lib/steamapps/common/Homeworld/Homeworld1Classic/Data"
        if [ -d "$cand" ] && has_data "$cand"; then SRC="$cand"; break; fi
    done
    [ -n "$SRC" ] || die "Homeworld Remastered Collection data not found in the usual Steam folders.
Run again with the folder that contains homeworld.big, HW_Comp.vce and HW_Music.wxd:
  $0 \"/path/to/Homeworld/Homeworld1Classic/Data\""
fi
[ -d "$SRC" ] || die "not a folder: $SRC"
has_data "$SRC" || die "$SRC must contain homeworld.big (or Homeworld.big), HW_Comp.vce and HW_Music.wxd."
echo "Game data: $SRC"

# --- push ---
"$ADB" shell mkdir -p "$DEST"
for name in "${FILES[@]}"; do
    src="$(find_file "$SRC" "$name")"
    size="$(wc -c < "$src" | tr -d ' ')"
    remote="$("$ADB" shell stat -c %s "$DEST/$name" 2>/dev/null | tr -d '\r' || true)"
    if [ "$size" = "$remote" ]; then
        echo "$name: already on the headset"
        continue
    fi
    echo "Copying $(basename "$src") -> $DEST/$name ($((size / 1048576)) MB)"
    "$ADB" push "$src" "$DEST/$name"   # the destination name fixes the case (Homeworld.big)
    remote="$("$ADB" shell stat -c %s "$DEST/$name" 2>/dev/null | tr -d '\r' || true)"
    [ "$size" = "$remote" ] || die "$name: size on the headset ($remote) differs from the source ($size)."
done
echo "Done. Start Kadesh XR from the headset's app library (on Quest: Unknown Sources)."
