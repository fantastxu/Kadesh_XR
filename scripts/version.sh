#!/usr/bin/env bash
# Version string shown in the game (main menu, pause screen) for our builds. The number comes
# from VERSION at the repository root, which android/apk/app/build.gradle also reads for
# versionName/versionCode: change it there only.
#   scripts/version.sh            prints "0.1.0-dev <short hash>" ("+" appended if the tree has changes)
#   scripts/version.sh --release  prints "0.1.0"
#   ... --configure <meson build dir>  instead sets the build dir's build_version option to it
#       (only when it changed; the build scripts call this before every ninja run, since meson
#       reads the option at configure time)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
RELEASE=0
CONFIGURE=""
while [ $# -gt 0 ]; do
    case "$1" in
        --release) RELEASE=1 ;;
        --configure) CONFIGURE="$2"; shift ;;
        *) echo "usage: $0 [--release] [--configure <meson build dir>]" >&2; exit 1 ;;
    esac
    shift
done

VERSION="$(tr -d '[:space:]' < "$ROOT/VERSION")"
if [ "$RELEASE" = 1 ]; then
    STRING="$VERSION"
else
    HASH="$(git -C "$ROOT" rev-parse --short HEAD 2>/dev/null || true)"
    DIRTY=""
    git -C "$ROOT" diff --quiet HEAD -- 2>/dev/null || DIRTY="+"
    STRING="$VERSION-dev${HASH:+ $HASH$DIRTY}"
fi

if [ -z "$CONFIGURE" ]; then
    echo "$STRING"
    exit 0
fi
CURRENT="$(meson introspect "$CONFIGURE" --buildoptions | python3 -I -c \
    'import json, sys; print(next(o["value"] for o in json.load(sys.stdin) if o["name"] == "build_version"))')"
if [ "$CURRENT" != "$STRING" ]; then
    echo "Build version: $STRING (was: ${CURRENT:-git describe})"
    meson configure "$CONFIGURE" -Dbuild_version="$STRING"
fi
