#!/usr/bin/env bash
# Refuse original Homeworld game data in the repository.
#
# The game data (Homeworld.big, HW_Comp.vce, HW_Music.wxd and anything extracted from them)
# is copyrighted and must never be committed: players bring their own copy.
#
# Usage:
#   scripts/check-no-gamedata.sh                 check every tracked file (the index)
#   scripts/check-no-gamedata.sh --staged        check only files staged for the next commit
#   scripts/check-no-gamedata.sh --install-hook  install a git pre-commit hook that runs --staged
#   scripts/check-no-gamedata.sh --uninstall-hook
#
# A file fails if
#   - its extension is a Homeworld data/archive format (.big .vce .wxd .lif .fib), or
#   - it starts with a Homeworld file signature (big archive, speech, music, textures,
#     front-end screens, fonts, meshes, NIS, lighting, ...), whatever its name, or
#   - it is a binary larger than 1 MiB.
# Paths listed in scripts/check-no-gamedata.allow (shell globs, one per line) are skipped,
# except for the extension rule. Needs git and python3.
# Exit status: 0 clean, 1 something found, 2 usage error.
set -eu

ROOT="$(git -C "$(dirname "$0")" rev-parse --show-toplevel)"
cd "$ROOT"
HOOK_MARK="# installed by scripts/check-no-gamedata.sh"

mode=all
case "${1:-}" in
    "") ;;
    --staged) mode=staged ;;
    --install-hook)
        hook="$(git rev-parse --git-path hooks)/pre-commit"
        if [ -e "$hook" ] && ! grep -qF "$HOOK_MARK" "$hook"; then
            echo "A different pre-commit hook already exists: $hook" >&2
            echo "Add this line to it instead: scripts/check-no-gamedata.sh --staged" >&2
            exit 2
        fi
        mkdir -p "$(dirname "$hook")"
        printf '#!/bin/sh\n%s\nexec "$(git rev-parse --show-toplevel)/scripts/check-no-gamedata.sh" --staged\n' \
            "$HOOK_MARK" > "$hook"
        chmod +x "$hook"
        echo "Installed $hook"
        exit 0 ;;
    --uninstall-hook)
        hook="$(git rev-parse --git-path hooks)/pre-commit"
        if [ -e "$hook" ] && grep -qF "$HOOK_MARK" "$hook"; then rm "$hook"; echo "Removed $hook"; fi
        exit 0 ;;
    -h|--help) sed -n '2,20p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "unknown option: $1 (see --help)" >&2; exit 2 ;;
esac

exec python3 -I - "$mode" "$ROOT/scripts/check-no-gamedata.allow" <<'PYEOF'
import fnmatch, os, subprocess, sys

mode, allow_file = sys.argv[1], sys.argv[2]
MAX_BINARY = 1024 * 1024
EXTENSIONS = ('.big', '.vce', '.wxd', '.lif', '.fib')
# File signatures of the original data formats (engine/src: BigFile.h, texreg.h, FEFlow.h,
# font.h, Light.h, the .ll texture lists, mad files, mesh.h, NIS.h, ship .mex files), plus the
# speech (VCE0) and music (WXD1) containers.
SIGNATURES = (b'RBF1.', b'VCE0', b'WXD1', b'Willy 7', b'Bananna', b'Orannge', b'rrasberry',
              b'Event13', b'Mellonn', b'RMF97ba', b'Crannnberry', b'mannngo', b'Mannngo')

def git(*args):
    return subprocess.run(('git',) + args, check=True, stdout=subprocess.PIPE).stdout

allow = []
if os.path.exists(allow_file):
    for line in open(allow_file, encoding='utf-8'):
        line = line.strip()
        if line and not line.startswith('#'):
            allow.append(line)

entries = []  # (blob id, path)
if mode == 'staged':
    for path in git('diff', '--cached', '--name-only', '--diff-filter=ACMRT', '-z').split(b'\0'):
        if path:
            entries.append((git('rev-parse', b':' + path).strip(), path))
else:
    for rec in git('ls-files', '-s', '-z').split(b'\0'):
        if not rec:
            continue
        meta, path = rec.split(b'\t', 1)
        bits, blob, _stage = meta.split(b' ')
        if bits != b'160000':  # skip submodules
            entries.append((blob, path))

# One cat-file process for all blobs: sizes and the first 8000 bytes.
proc = subprocess.Popen(['git', 'cat-file', '--batch'], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
problems = []
for blob, path in entries:
    proc.stdin.write(blob + b'\n'); proc.stdin.flush()
    header = proc.stdout.readline().split()
    size = int(header[2])
    data = proc.stdout.read(size); proc.stdout.read(1)
    name = path.decode('utf-8', 'replace')
    if name.lower().endswith(EXTENSIONS):
        problems.append((name, 'Homeworld data file extension'))
        continue
    if any(fnmatch.fnmatchcase(name, pat) for pat in allow):
        continue
    sig = next((s for s in SIGNATURES if data.startswith(s)), None)
    if sig:
        problems.append((name, "starts with the Homeworld file signature '%s'" % sig.decode()))
    elif size > MAX_BINARY and b'\0' in data[:8000]:
        problems.append((name, 'binary file of %d KiB' % (size // 1024)))
proc.stdin.close(); proc.wait()

for name, why in problems:
    print('GAME DATA? %s: %s' % (name, why))
if problems:
    print('Original Homeworld game data must never be committed (see README.md, Licensing).', file=sys.stderr)
    print('If a file is really ours or third-party code we may ship, add it to scripts/check-no-gamedata.allow.',
          file=sys.stderr)
    sys.exit(1)
print('check-no-gamedata: %d file(s) checked (%s), no game data found.' % (len(entries), mode))
PYEOF
