#!/usr/bin/env bash
# Build the native macOS desktop version. Usage: scripts/build-mac.sh [--run]
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="$ROOT/engine/build-mac"

# ASan deadlocks during runtime init on this macOS/Apple clang combo (before main), so sanitizers stay off.
if [ ! -d "$BUILD" ]; then
    meson setup "$BUILD" "$ROOT/engine" --buildtype=debugoptimized -Db_sanitize=none -Dmovies=false
fi
# Version shown in the game: VERSION-dev <hash> (scripts/version.sh).
"$ROOT/scripts/version.sh" --configure "$BUILD"
ninja -C "$BUILD"

if [ "${1:-}" = "--run" ]; then
    cd "$BUILD"
    HW_Data="$HOME/Library/Application Support/Homeworld" ./homeworld
fi
