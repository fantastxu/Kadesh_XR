#!/bin/sh
# Rasterize every controller glyph (both handedness variants) with the game's own code
# (engine/src/SDL/xrglyph.c + nanosvg) into a contact sheet, without the game or a headset.
#   scripts/xrglyph-sheet.sh <output dir>
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:?usage: $0 <output dir>}
mkdir -p "$OUT"
SRC="$ROOT/engine/src"
cc -O2 -std=c99 -DXRGLYPH_OFFLINE -I"$SRC/SDL" -I"$SRC/ThirdParty/nanosvg" -I"$SRC/ThirdParty/stb" \
    "$ROOT/scripts/xrglyph-sheet.c" "$SRC/SDL/xrglyph.c" -lm -o "$OUT/xrglyph-sheet"
"$OUT/xrglyph-sheet" "$OUT"
