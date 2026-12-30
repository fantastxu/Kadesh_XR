#!/bin/sh
# Compile engine/src/SDL/xrhelp.c alone on this machine and check which input the tutorial explains
# (delays, mixed hands, lost tracking) and how a string's sections and tokens are resolved. Then
# check every string of the headset build's Tutorial1.kas: sections, controls named, lengths; and
# that every picture of hands the tutorial names (Tutor.c) is there, through to its PNG files.
# No game, no headset.
#   scripts/test-tutorial-text.sh             all checks
#   scripts/test-tutorial-text.sh <git ref>   also list the controllers' texts that differ from that ref's
#   scripts/test-tutorial-text.sh --print     print every string as shown for each input
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
SDL="$ROOT/engine/src/SDL"
KAS=engine/src/Missions/Tutorials/Tutorial1.kas
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
cat > "$OUT/test.c" <<'EOC'
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "xrhelp.h"

static int checks, failed;
#define CHECK(cond) \
    do { checks++; if (!(cond)) { failed++; printf("FAILED line %d: %s\n", __LINE__, #cond); } } while (0)

enum { U = XRHELP_DEVICE_UNKNOWN, H = XRHELP_DEVICE_HAND, C = XRHELP_DEVICE_CONTROLLER };
static XrHelpState st;
static int handsOnly, noMicro;
static int step(int left, int right, unsigned ms)
{
    int d[2] = {left, right};
    return xrHelpStep(&st, d, handsOnly, noMicro, ms);
}
static void reset(void) { memset(&st, 0, sizeof(st)); handsOnly = noMicro = 0; }
static int is(const char *src, int input, int left, unsigned extras, const char *want)
{
    char buf[256];
    int n = xrHelpText(src, input, left, extras, buf, sizeof(buf));
    if (!strcmp(buf, want) && n == (int)strlen(want)) return 1;
    printf("got '%s' (%d)\n", buf, n);
    return 0;
}

int main(int argc, char **argv)
{
    const int CT = XRHELP_CONTROLLERS, MI = XRHELP_HANDS_MICRO, NO = XRHELP_HANDS;
    char small[8];

    if (argc == 4)
    {   // filter: one string per line -> as shown for <input> <left-handed> <extras>
        static char line[16384], out[1024];
        while (fgets(line, sizeof(line), stdin))
        {
            line[strcspn(line, "\n")] = 0;
            int n = xrHelpText(line, atoi(argv[1]), atoi(argv[2]), (unsigned)atoi(argv[3]), out, sizeof(out));
            printf("%d\t%s\n", n, out);
        }
        return 0;
    }

    CHECK(xrHelpDevice("none") == U && xrHelpDevice("") == U);
    CHECK(xrHelpDevice("ext/hand_interaction_ext") == H);
    CHECK(xrHelpDevice("oculus/touch_controller") == C && xrHelpDevice("meta/touch_controller_plus") == C);

    // the start: controllers until a device is seen, the first one at once
    reset();
    CHECK(step(U, U, 0) == CT && step(U, U, 5000) == CT);
    CHECK(step(U, H, 5010) == MI);
    reset();
    CHECK(step(C, U, 0) == CT);

    // both controllers put down, one after the other
    CHECK(step(C, C, 100) == CT && step(H, C, 200) == CT && step(H, C, 9000) == CT);
    CHECK(step(H, H, 10000) == CT && step(H, H, 10999) == CT && step(H, H, 11000) == MI);
    // one picked up: any controller counts, after 0.3 s
    CHECK(step(H, C, 20000) == MI && step(H, C, 20299) == MI && step(H, C, 20300) == CT);
    // a short break starts the wait again
    CHECK(step(H, H, 30000) == CT && step(H, H, 30900) == CT && step(C, H, 30950) == CT && step(H, H, 31000) == CT);
    CHECK(step(H, H, 31999) == CT && step(H, H, 32000) == MI);
    CHECK(step(C, H, 40000) == MI && step(U, H, 40200) == MI && step(C, H, 40400) == MI && step(C, H, 40699) == MI);
    CHECK(step(C, H, 40700) == CT);
    // hands lost: one or both, however long
    CHECK(step(H, H, 50000) == CT && step(H, H, 51000) == MI);
    CHECK(step(U, H, 52000) == MI && step(U, U, 53000) == MI && step(U, U, 99000) == MI && step(H, U, 99100) == MI);
    // controllers lost (asleep): both keep the text; one with the other hand bare goes to the hands
    CHECK(step(C, C, 100000) == MI && step(C, C, 100300) == CT && step(U, U, 100400) == CT && step(U, U, 200000) == CT);
    CHECK(step(U, H, 200100) == CT && step(U, H, 201100) == MI);
    // the clock wraps
    CHECK(step(C, C, 0xffffff00u) == MI && step(C, C, 0x2bu) == MI && step(C, C, 0x2cu) == CT);
    // the binding table in use decides which hands
    CHECK(step(H, H, 1000) == CT && step(H, H, 2000) == MI);
    noMicro = 1;
    CHECK(step(H, H, 2010) == NO);

    // a device without controllers: never theirs, whatever the runtime claims
    reset();
    handsOnly = noMicro = 1;
    CHECK(step(U, U, 0) == NO && step(C, C, 10) == NO && step(C, C, 9000) == NO);
    // ... found out only later
    reset();
    CHECK(step(U, U, 0) == CT);
    handsOnly = noMicro = 1;
    CHECK(step(U, U, 10) == NO);

    // sections
    CHECK(is("plain & text", CT, 0, 3, "plain & text") && is("plain", MI, 1, 3, "plain"));
    CHECK(is("c{h}h", CT, 0, 0, "c") && is("c{h}h", MI, 0, 0, "h") && is("c{h}h", NO, 0, 3, "h"));
    CHECK(is("c{m}q{n}a", CT, 0, 3, "c") && is("c{m}q{n}a", MI, 0, 0, "q") && is("c{m}q{n}a", NO, 0, 0, "a"));
    CHECK(is("c{h}h{+} both{!} own", CT, 0, 0, "c") && is("c{h}h{+} both{!} own", CT, 0, 3, "c both"));
    CHECK(is("c{h}h{+} both{!} own", MI, 0, 0, "h") && is("c{h}h{+} both{!} own", MI, 0, XRHELP_BOTH_INPUTS, "h both"));
    CHECK(is("c{h}h{+} both{!} own", NO, 0, XRHELP_BINDINGS_CHANGED, "h own"));
    CHECK(is("c{h}h{+} both{!} own", MI, 0, 3, "h both own"));
    // tokens, right- and left-handed
    CHECK(is("{right} {Right} {left} {Left} {A}{B}{X}{Y}", CT, 0, 0, "right Right left Left ABXY"));
    CHECK(is("{right} {Right} {left} {Left} {A}{B}{X}{Y}", CT, 1, 0, "left Left right Right XYAB"));
    CHECK(is("{A}{h}your {left} hand", NO, 1, 0, "your right hand") && is("a { b {c} {", CT, 1, 0, "a { b {c} {"));
    // cut at the buffer's end
    CHECK(xrHelpText("123456789", CT, 0, 0, small, sizeof(small)) == 9 && !strcmp(small, "1234567"));

    printf("choice and sections: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
EOC
cc -std=gnu11 -Wall -Wextra -Werror -I"$SDL" -o "$OUT/test" "$OUT/test.c" "$SDL/xrhelp.c" "$SDL/xrcaps.c" -lm
"$OUT/test"

cc -E -P -x c -DHW_ENABLE_XR "$ROOT/$KAS" > "$OUT/new.kp"
MODE=check
[ "$1" = "--print" ] && MODE=print
if [ $# -gt 0 ] && [ "$MODE" = check ]; then
    git -C "$ROOT" show "$1:$KAS" > "$OUT/old.kas"
    # (its includes are relative to the mission's directory)
    cc -E -P -x c -DHW_ENABLE_XR -I"$ROOT/engine/src/Missions/Tutorials" "$OUT/old.kas" > "$OUT/old.kp"
fi
cat > "$OUT/check.py" <<'EOP'
import os, re, subprocess, sys
out, mode = sys.argv[1], sys.argv[2]
BUFFER = 1024       # tutXrResolveText
LINE_CHARS = 26     # characters in a line, at least (the narrowest box, 218 pixels, takes about that)
MAX_LINES = 26      # with that estimate; about 35 fill the window
MARK = re.compile(r'\{([hmn+!])\}')
TOKEN = re.compile(r'\{(right|Right|left|Left|A|B|X|Y)\}')
CONTROL = re.compile(r'\{[ABXY]\}|trigger|thumbstick|\bgrip\b|controller|\bpress|mouse|\bkey\b', re.I)
MICRO = re.compile(r'thumb (forward|back|to the)|\bfist\b|\btap', re.I)
SWAP = dict(right='left', left='right', Right='Left', Left='Right', A='X', X='A', B='Y', Y='B')

def strings(path):
    text = open(path, encoding='latin1').read()
    text = text[text.index('LOCALIZATION'):text.index('ENDL')]
    found = {}
    for m in re.finditer(r'LSTRING_(\w+)\s+((?:"(?:[^"\\]|\\.)*"\s*)+)', text):
        found[m[1]] = re.findall(r'"((?:[^"\\]|\\.)*)"', m[2])
    return found

def shown(lines, given, left, extras):
    r = subprocess.run([out + '/test', str(given), str(left), str(extras)], input='\n'.join(lines) + '\n',
                       capture_output=True, encoding='latin1', check=True).stdout.split('\n')[:-1]
    return [(int(a), b) for a, b in (l.split('\t', 1) for l in r)]

def lines_of(s):
    n = 0
    for part in s.replace('&', '').split('\\n'):
        if not part.strip(): continue
        n += 1
        room = LINE_CHARS
        for word in part.split():
            if len(word) > LINE_CHARS: return 999
            if len(word) > room:
                n += 1
                room = LINE_CHARS
            room -= len(word) + 1
    return n

new = strings(out + '/new.kp')
names = list(new)
bad = []
sectioned = 0
for name in names:
    if len(new[name]) != 5: bad.append('%s: %d languages' % (name, len(new[name])))
    if any(MARK.search(s) for s in new[name][1:]) and len(set(new[name])) != 1:
        bad.append('%s: sections in a translation' % name)
    s = new[name][0]
    marks = MARK.findall(s)
    if '{' in MARK.sub('', TOKEN.sub('', s)): bad.append('%s: unknown token' % name)
    if len(marks) != len(set(marks)): bad.append('%s: a section twice' % name)
    parts = MARK.split(s)
    text = dict(zip([''] + parts[1::2], parts[0::2]))
    kinds = ''.join(m for m in marks if m in 'hmn')
    if kinds not in ('', 'h', 'mn'): bad.append('%s: sections %s' % (name, marks))
    if kinds and not CONTROL.search(text['']): bad.append('%s: sections, but no control named' % name)
    if not kinds and CONTROL.search(s): bad.append('%s: names a control, but has no text for hands' % name)
    sectioned += kinds != ''
    for k in kinds:
        if not text[k].strip(): bad.append('%s: empty {%s}' % (name, k))
        if CONTROL.search(text[k]): bad.append('%s: {%s} names "%s"' % (name, k, CONTROL.search(text[k])[0]))
        if k in 'hn' and MICRO.search(text[k]): bad.append('%s: {%s} needs microgestures or a fist' % (name, k))
english = [new[n][0] for n in names]
longest = {}
for given in range(3):
    for left in range(2):
        for name, (length, s) in zip(names, shown(english, given, left, 3)):
            if mode == 'print' and not left: print('%d %s: %s' % (given, name, s))
            if '{' in s: bad.append('%s: "{" left in the text' % name)
            if length >= BUFFER: bad.append('%s: %d characters' % (name, length))
            n = lines_of(s)
            if n > MAX_LINES: bad.append('%s: about %d lines' % (name, n))
            longest[given] = max(longest.get(given, (0, 0, '')), (length, n, name))
print('strings: %d, %d of them with texts for hands; longest: %s' % (len(names), sectioned,
      ', '.join('%s %d characters (%s)' % (w, longest[i][0], longest[i][2]) for i, w in enumerate(('controllers', 'hands with', 'hands without')))))
if os.path.exists(out + '/old.kp'):
    old = strings(out + '/old.kp')
    differ = sorted(set(old) ^ set(new))
    for left in range(2):       # (that version's own rule, not xrhelp.c: only the tokens)
        want = [TOKEN.sub(lambda m: SWAP[m[1]] if left else m[1], old.get(n, [''])[0]) for n in names]
        for name, w, (_, s) in zip(names, want, shown(english, 0, left, 0)):
            if w != s and name not in differ: differ.append(name)
    differ += [n for n in names if n in old and len(set(old[n])) > 1 and new[n][1:] != old[n][1:]]
    print('controllers\' texts and translations that differ: %s' % (', '.join(differ) or 'none'))
for b in bad: print('FAILED ' + b)
sys.exit(bool(bad))
EOP
cat > "$OUT/pictures.py" <<'EOP'
import os, re, sys
src = sys.argv[1] + '/engine/src/'
read = lambda f: open(src + f, encoding='latin-1').read()
bad = []
tutor = read('Game/Tutor.c')
start = tutor.index('tutXrGlyphMap[] =')
table = tutor[start:tutor.index('};\n', start)]
rows = re.findall(r'\{ "(Tut_\w+)", XRG_\w+,', table)
used = re.findall(r'\{ ("\w+"|NULL), TUT_HAND_\w+, ("[^"]*"|NULL), ("[^"]*"|NULL) \}', table)
if len(used) != 2 * len(rows): bad.append('Tutor.c: %d images, %d pictures of hands' % (len(rows), len(used)))
used = [u for u in used if u[0] != 'NULL']
bad += ['%s has no label' % u[0] for u in used if u[2] == 'NULL']
used = {u[:2] for u in used} | {('"%s"' % p, 'NULL') for p in re.findall(r'\}, "([A-Z_]+)", \d\}', read('SDL/xrctlpage.c'))}
pics = {}
name = r'(BOTH\([^)]*\)|\{[^}]*\})'
for p, arrow, hand, over in re.findall(r'\{ ("\w+"), +("[^"]*"|NULL), +%s, +%s \}' % (name, name), read('SDL/xrhandpic.c')):
    pics[p, arrow] = {n + '_hand' for n in re.findall(r'"(\w+)"', hand)} | {n + '_overlay' for n in re.findall(r'"(\w+)"', over)}
bad += ['no picture %s %s' % u for u in used if u not in pics]
bad += ['picture %s %s is never used' % p for p in pics if p not in used]
wanted = set().union(*pics.values())
built = set(re.findall(r"'(\w+_(?:hand|overlay))'", read('SDL/meson.build')))
files = {f[:-4] for f in os.listdir(src + 'SDL/handpics') if f.endswith('.png')}
for f in sorted(wanted | built | files):
    lacks = [w for w, have in (('xrhandpic.c', wanted), ('meson.build', built), ('handpics/', files)) if f not in have]
    if lacks: bad.append('%s: not in %s' % (f, ', '.join(lacks)))
print('pictures of hands: %d named, %d files' % (len(used), len(files)))
for b in bad: print('FAILED ' + b)
sys.exit(bool(bad))
EOP
python3 -I "$OUT/pictures.py" "$ROOT"
python3 -I "$OUT/check.py" "$OUT" $MODE
