#!/usr/bin/env python3
"""Generate the Quest controller glyphs for the XR build's tutorial images
(Docs/controller-ui-plan.md 4.4, task T-2) as SVG strings in a C header:

    python3 -I scripts/gen-xr-glyphs.py      # writes engine/src/SDL/xrglyph_svg.h

Original vector drawings of a ringless controller with Touch Plus-like
proportions (light body, dark face plate). Every path is hand-written here;
photos were used for proportions only. No Meta artwork, nothing traced.

The SVG must stay inside what nanosvg supports: no filters, no text, no <use>.
Letters (A/B/X/Y, the L/R tag) are stroked paths; the glyph's label word
("CLICK", "HOLD", ...) is drawn by the game with its own font (xrglyph.c).

Each glyph has two variants, by handedness: right-handed (pointer hand =
right controller) and left-handed. Left-handed is not a pixel mirror: the
other controller is drawn (X/Y instead of A/B on the pointer hand, the L/R tag
swaps, the side view faces the other way). The menu button is on the left
controller only and never moves.

Per variant there are two documents:
  base  - the controller with the part to press in orange, arrows, marks, tag
  mask  - only that part's shape, white: xrglyph.c builds the pulsing layer
          from it (the part brightened inside the mask, a blurred glow around)
"""
import math
import os

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, 'engine', 'src', 'SDL', 'xrglyph_svg.h')

ORANGE = '#FF9A1F'
ARROW = '#FFB347'
INK = '#101218'          # dark outline under arrows and marks
LETTER = '#c9ced8'

HEAD = ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 128 128" '
        'width="128" height="128">')
DEFS = (
    '<defs>'
    '<linearGradient id="gShell" x1="0" y1="0" x2="0.25" y2="1">'
    '<stop offset="0" stop-color="#e9ebef"/><stop offset="0.5" stop-color="#c3c7ce"/>'
    '<stop offset="1" stop-color="#8e949e"/></linearGradient>'
    '<linearGradient id="gFace" x1="0.2" y1="0" x2="0.6" y2="1">'
    '<stop offset="0" stop-color="#43464e"/><stop offset="1" stop-color="#1f2125"/></linearGradient>'
    '<radialGradient id="gCap" cx="0.4" cy="0.35" r="0.75">'
    '<stop offset="0" stop-color="#5d626c"/><stop offset="1" stop-color="#26282d"/></radialGradient>'
    '<radialGradient id="gBtn" cx="0.4" cy="0.35" r="0.75">'
    '<stop offset="0" stop-color="#555a64"/><stop offset="1" stop-color="#2a2c31"/></radialGradient>'
    '<radialGradient id="gHi" cx="0.4" cy="0.35" r="0.75">'
    '<stop offset="0" stop-color="#FFD592"/><stop offset="0.55" stop-color="#FFA22E"/>'
    '<stop offset="1" stop-color="#E8760A"/></radialGradient>'
    '<linearGradient id="g3Body" gradientUnits="userSpaceOnUse" x1="60" y1="4" x2="52" y2="58">'
    '<stop offset="0" stop-color="#f1f2f5"/><stop offset="0.45" stop-color="#d3d6dc"/>'
    '<stop offset="0.8" stop-color="#a7acb5"/><stop offset="1" stop-color="#868c96"/></linearGradient>'
    '<linearGradient id="g3Trig" gradientUnits="userSpaceOnUse" x1="4" y1="18" x2="24" y2="40">'
    '<stop offset="0" stop-color="#eef0f3"/><stop offset="0.6" stop-color="#c2c6cd"/>'
    '<stop offset="1" stop-color="#8f959f"/></linearGradient>'
    '<linearGradient id="g3Grip" gradientUnits="userSpaceOnUse" x1="58" y1="22" x2="60" y2="48">'
    '<stop offset="0" stop-color="#f4f5f7"/><stop offset="1" stop-color="#b9bec6"/></linearGradient>'
    '<linearGradient id="g3HiT" gradientUnits="userSpaceOnUse" x1="4" y1="18" x2="24" y2="42">'
    '<stop offset="0" stop-color="#FFD798"/><stop offset="0.5" stop-color="#FFA634"/>'
    '<stop offset="1" stop-color="#E06E06"/></linearGradient>'
    '<linearGradient id="g3HiG" gradientUnits="userSpaceOnUse" x1="58" y1="22" x2="60" y2="48">'
    '<stop offset="0" stop-color="#FFD798"/><stop offset="0.55" stop-color="#FFA634"/>'
    '<stop offset="1" stop-color="#E37309"/></linearGradient>'
    '</defs>')
TAIL = '</svg>'


def f(v):
    """Short number formatting for the generated paths."""
    s = f'{v:.2f}'.rstrip('0').rstrip('.')
    return '0' if s == '-0' else s


def soft_shadow(path, dx, dy, extra=''):
    """nanosvg has no blur: a soft drop shadow as stacked translucent copies."""
    t = f'transform="translate({f(dx)},{f(dy)}){extra}"'
    return (f'<path d="{path}" {t} fill="#000" fill-opacity="0.1" stroke="#000" '
            f'stroke-opacity="0.08" stroke-width="5" stroke-linejoin="round"/>'
            f'<path d="{path}" {t} fill="#000" fill-opacity="0.12" stroke="#000" '
            f'stroke-opacity="0.1" stroke-width="2.4" stroke-linejoin="round"/>')


# ------------------------------------------------------------------ letters
# Stroked letters on a 6 x 10 grid (y down), centred where they are put.
LETTERS = {
    'A': 'M0,10 L3,0 L6,10 M1.1,6.4 H4.9',
    'B': 'M0.4,10 V0 H3.4 A2.4,2.4 0 0 1 3.4,4.8 H0.4 M3.4,4.8 H3.7 '
         'A2.6,2.6 0 0 1 3.7,10 H0.4',
    'X': 'M0.3,0 L5.7,10 M5.7,0 L0.3,10',
    'Y': 'M0.2,0 L3,5 L5.8,0 M3,5 V10',
    'L': 'M0.8,0 V10 H5.6',
    'R': 'M0.6,10 V0 H3.4 A2.5,2.5 0 0 1 3.4,5 H0.6 M3,5 L5.8,10',
}


def letter(ch, cx, cy, height, col, width=1.5):
    s = height / 10.0
    return (f'<path d="{LETTERS[ch]}" transform="translate({f(cx - 3 * s)},{f(cy - 5 * s)}) '
            f'scale({f(s)})" fill="none" stroke="{col}" stroke-width="{f(width / s)}" '
            f'stroke-linecap="round" stroke-linejoin="round"/>')


def badge(hand):
    """L/R corner tag: top right for the right controller, top left for the left."""
    x = 107 if hand == 'R' else 4
    y = 3
    return (f'<rect x="{x}" y="{y}" width="17" height="17" rx="4" fill="{INK}" '
            f'stroke="#c9ced8" stroke-width="1.4"/>' + letter(hand, x + 8.5, y + 8.5, 10, '#e8ebf0', 1.9))


# ------------------------------------------------------------------ overlays
def arrow(x1, y1, x2, y2, w=4.0, head=8.0, col=ARROW):
    """Straight arrow from (x1,y1) to its tip (x2,y2), dark outline first."""
    dx, dy = x2 - x1, y2 - y1
    L = math.hypot(dx, dy)
    ux, uy = dx / L, dy / L
    nx, ny = -uy, ux
    bx, by = x2 - ux * head, y2 - uy * head
    hw = head * 0.72
    shaft = f'M{f(x1)},{f(y1)} L{f(bx + ux * 1.5)},{f(by + uy * 1.5)}'
    tri = (f'M{f(x2)},{f(y2)} L{f(bx + nx * hw)},{f(by + ny * hw)} '
           f'L{f(bx - nx * hw)},{f(by - ny * hw)} Z')
    return (f'<path d="{shaft}" fill="none" stroke="{INK}" stroke-width="{f(w + 3)}" stroke-linecap="round"/>'
            f'<path d="{tri}" fill="{INK}" stroke="{INK}" stroke-width="3" stroke-linejoin="round"/>'
            f'<path d="{shaft}" fill="none" stroke="{col}" stroke-width="{f(w)}" stroke-linecap="round"/>'
            f'<path d="{tri}" fill="{col}" stroke="{col}" stroke-width="0.8" stroke-linejoin="round"/>')


def arrowhead(cx, cy, ang, size=8.0, col=ARROW):
    """Solid triangle centred at (cx,cy) pointing at `ang` degrees."""
    a = math.radians(ang)
    ux, uy = math.cos(a), math.sin(a)
    nx, ny = -uy, ux
    tip = (cx + ux * size * 0.6, cy + uy * size * 0.6)
    b1 = (cx - ux * size * 0.5 + nx * size * 0.75, cy - uy * size * 0.5 + ny * size * 0.75)
    b2 = (cx - ux * size * 0.5 - nx * size * 0.75, cy - uy * size * 0.5 - ny * size * 0.75)
    d = f'M{f(tip[0])},{f(tip[1])} L{f(b1[0])},{f(b1[1])} L{f(b2[0])},{f(b2[1])} Z'
    return (f'<path d="{d}" fill="{INK}" stroke="{INK}" stroke-width="3.2" stroke-linejoin="round"/>'
            f'<path d="{d}" fill="{col}" stroke="{col}" stroke-width="0.8" stroke-linejoin="round"/>')


def tick_marks(cx, cy, angs, r0, r1):
    """Short radial strokes: the "click" marks around a pressed part."""
    out = ''
    for a in angs:
        a = math.radians(a)
        d = (f'M{f(cx + r0 * math.cos(a))},{f(cy + r0 * math.sin(a))} '
             f'L{f(cx + r1 * math.cos(a))},{f(cy + r1 * math.sin(a))}')
        out += (f'<path d="{d}" fill="none" stroke="{INK}" stroke-width="5" stroke-linecap="round"/>'
                f'<path d="{d}" fill="none" stroke="{ARROW}" stroke-width="2.4" stroke-linecap="round"/>')
    return out


# ================================================================== face view
# A controller seen from the front (face plate up): the head is a rounded
# face plate, the handle runs toward the viewer (down). Slim, like the side
# view. Coordinates are for the right controller; the left one is its mirror
# with X/Y and the menu button (letters and marks are put unmirrored). The face
# buttons sit on the inner side of the face plate (left of the stick on the right
# controller, right of it on the left one), the stick on the outer side.
FACE_SHELL = ('M30,40 C30,22 45,10 64,10 C83,10 98,22 98,40 C98,53 91,63 81,68 '
              'C80,85 78,103 75,114 C73,122 56,122 54,114 C51,103 49,85 48,68 '
              'C37,63 30,53 30,40 Z')
FACE_PLATE = ('M34,40 C34,25 47,15 64,15 C81,15 94,25 94,40 C94,52 81,62 64,63 '
              'C47,62 34,52 34,40 Z')
STICK = (77, 36)
STICK_R = 9.5
BTN = {'btn1': (54, 48), 'btn2': (45, 30)}      # A/X (lower), B/Y (upper)
BTN_R = 6.2
SYS = (81, 55)                                   # system button (right), menu (left)
SYS_R_HL = 6.0


def mx(hand, x):
    return x if hand == 'R' else 128 - x


def face_geometry(hand, hl):
    """The controller, mirrored for the left hand. hl: highlighted parts."""
    p = [soft_shadow(FACE_SHELL, 2, 3)]
    p.append(f'<path d="{FACE_SHELL}" fill="url(#gShell)" stroke="#4a505b" '
             'stroke-width="1.3" stroke-linejoin="round"/>')
    # handle shading: the outer side darker, the inner rim lit
    p.append('<path d="M66,70 C74,69.5 80,68.6 81,68 C80,85 78,103 75,114 '
             'C73.6,118.4 70,120.4 66,120.6 C70.6,104 70.6,86 66,70 Z" fill="#5d636d" '
             'fill-opacity="0.45"/>')
    p.append('<path d="M51,74 C52.6,90 54,102 57,112" fill="none" stroke="#ffffff" '
             'stroke-opacity="0.55" stroke-width="1.5" stroke-linecap="round"/>')
    p.append('<path d="M36,29 C42,18 52,12.6 64,12.6 C77,12.6 87,17 93,25" fill="none" '
             'stroke="#ffffff" stroke-opacity="0.8" stroke-width="1.3" stroke-linecap="round"/>')
    p.append(f'<path d="{FACE_PLATE}" fill="url(#gFace)" stroke="#16181c" stroke-width="0.8"/>')
    p.append('<path d="M40,30 C46,22 54,18 64,18 C74,18 83,21 89,27" fill="none" '
             'stroke="#7d838f" stroke-opacity="0.45" stroke-width="1.1" stroke-linecap="round"/>')
    sx, sy = STICK
    p.append(f'<circle cx="{sx}" cy="{sy + 1}" r="{STICK_R + 2.6}" fill="#121316"/>')
    if 'stick' in hl:
        p.append(f'<circle cx="{sx}" cy="{sy}" r="{STICK_R}" fill="url(#gHi)" '
                 'stroke="#FFE6BC" stroke-width="1.1"/>')
        p.append(f'<circle cx="{sx}" cy="{sy}" r="5.4" fill="none" stroke="#B55800" '
                 'stroke-opacity="0.6" stroke-width="1.2"/>')
    else:
        p.append(f'<circle cx="{sx}" cy="{sy}" r="{STICK_R}" fill="url(#gCap)" '
                 'stroke="#7c8292" stroke-width="0.9"/>')
        p.append(f'<circle cx="{sx}" cy="{sy}" r="5.4" fill="none" stroke="#1b1d21" '
                 'stroke-width="1.2"/>')
    for name, (bx, by) in BTN.items():
        if name in hl:
            p.append(f'<circle cx="{bx}" cy="{by}" r="{BTN_R + 1}" fill="url(#gHi)" '
                     'stroke="#FFE6BC" stroke-width="1.1"/>')
        else:
            p.append(f'<circle cx="{bx}" cy="{by + 0.9}" r="{BTN_R + 0.6}" fill="#121316"/>')
            p.append(f'<circle cx="{bx}" cy="{by}" r="{BTN_R}" fill="url(#gBtn)" '
                     'stroke="#727888" stroke-width="0.8"/>')
    x, y = SYS
    if 'sys' in hl:     # small button: drawn a little larger when it is the one to press
        p.append(f'<circle cx="{x}" cy="{y}" r="{SYS_R_HL}" fill="url(#gHi)" '
                 'stroke="#FFE6BC" stroke-width="1"/>')
    else:
        p.append(f'<circle cx="{x}" cy="{y + 0.6}" r="4.1" fill="#121316"/>')
        p.append(f'<circle cx="{x}" cy="{y}" r="3.6" fill="url(#gBtn)" stroke="#6a7080" stroke-width="0.7"/>')
    g = ''.join(p)
    if hand == 'L':
        g = f'<g transform="translate(128,0) scale(-1,1)">{g}</g>'
    return g


def face_marks(hand, hl):
    """Button letters and the system/menu button symbol, put unmirrored."""
    out = []
    names = {'btn1': 'A', 'btn2': 'B'} if hand == 'R' else {'btn1': 'X', 'btn2': 'Y'}
    for key, (bx, by) in BTN.items():
        col = '#5a2a00' if key in hl else LETTER
        out.append(letter(names[key], mx(hand, bx), by, 7.4, col, 1.35))
    x, y = mx(hand, SYS[0]), SYS[1]
    if hand == 'L':     # menu button: three short lines
        hi = 'sys' in hl
        w, gap, col = (2.4, 1.7, '#5a2a00') if hi else (1.7, 1.3, LETTER)
        out += [f'<path d="M{f(x - w)},{f(y - gap + i * gap)} H{f(x + w)}" fill="none" '
                f'stroke="{col}" stroke-width="{0.9 if hi else 0.6}" stroke-linecap="round"/>'
                for i in range(3)]
    else:               # system button: a plain small ring (generic, not a logo)
        out.append(f'<circle cx="{x}" cy="{y}" r="1.4" fill="none" stroke="{LETTER}" '
                   'stroke-width="0.6"/>')
    return ''.join(out)


def face_mask(hand, part):
    if part is None:
        return ''
    if part == 'stick':
        x, y, r = STICK[0], STICK[1], STICK_R + 0.6
    elif part == 'sys':
        (x, y), r = SYS, SYS_R_HL + 1.2
    else:
        (x, y), r = BTN[part], BTN_R + 1.5
    return f'<circle cx="{mx(hand, x)}" cy="{y}" r="{f(r)}" fill="#fff"/>'


# ================================================================== side view
# The inner side of the controller, a little from above: front at the left,
# face plate on top, the trigger a hook under the front of the head, the grip
# a D-shaped panel on the inner side of the handle. Local frame, placed into
# the 128 box by translate(TX,TY) rotate(ROT) scale(SC); the left controller
# is the mirror image (it faces the other way).
ROT = 24.0
SC, TX, TY = 0.9579151833711063, 29.72420590913365, 4.032717438109536

BODY = ('M6,7 C24,5.5 48,6 62,8.5 C80,12 98,26 112,37 '
        'C121,44 125,54 121,62 C117,69 108,71 100,68 '
        'C84,61 62,52 46,46 C40,44 34,43.5 29,42 '
        'C24,40.5 21,36 19.5,31 C18,26 17,22 14,20 '
        'C10,18.5 4,17 3,13 C2.5,10 4,8 6,7 Z')
TRIG = ('M4,12.5 C2.4,25.5 8.6,37 20,43.6 '
        'C24,46 28.4,41.6 25,38.4 '
        'C19,34 15.4,26 15.6,14 Z')
TRIG_SCOOP = ('M15.6,15 C15.4,26 19,34 25,38.4 C24.2,39.6 22.8,39.8 21.6,39 '
              'C16.6,35 13.2,27 13.4,16 Z')
TRIG_HL = 'M5.9,16 C5.4,26.4 10.4,35.8 19.4,41.4'
GRIP = ('M53.4,21.4 C60.4,19.6 70.6,21.4 75.2,27.6 C79.6,33.8 77.4,43 68.4,46.8 '
        'C61.6,49.6 52.4,49.2 46.2,46.8 C44,46 43.6,44 44.4,41.8 '
        'L50.8,23.4 C51.4,22.2 52.2,21.6 53.4,21.4 Z')


def T(x, y, hand):
    """Local side-view coordinates -> glyph coordinates."""
    a = math.radians(ROT)
    X = (x * math.cos(a) - y * math.sin(a)) * SC + TX
    Y = (x * math.sin(a) + y * math.cos(a)) * SC + TY
    return (X if hand == 'R' else 128 - X), Y


def side_local(hl):
    p = [soft_shadow(BODY, 2.5, 3)]
    p.append(f'<path d="{BODY}" fill="url(#g3Body)" stroke="#3f4550" stroke-width="1.2" '
             'stroke-linejoin="round"/>')
    p.append('<path d="M63,11 C80,14.5 96,26 108,36" fill="none" stroke="#ffffff" '
             'stroke-opacity="0.85" stroke-width="2" stroke-linecap="round"/>')
    p.append('<path d="M98,65 C84,60 64,51 50,45.5" fill="none" stroke="#5c626d" '
             'stroke-opacity="0.5" stroke-width="2.4" stroke-linecap="round"/>')
    p.append('<path d="M116,46 C119,52 119,58 116,62" fill="none" stroke="#ffffff" '
             'stroke-opacity="0.5" stroke-width="1.2" stroke-linecap="round"/>')
    p.append('<path d="M61,10.5 C58,18 55,22 52,26" fill="none" stroke="#6b717c" '
             'stroke-width="0.8" stroke-opacity="0.9"/>')
    p.append('<path d="M45.5,43 C44,44 42,43.6 40,42.6" fill="none" stroke="#6b717c" '
             'stroke-width="0.8" stroke-opacity="0.8"/>')
    if 'grip' in hl:
        p.append(f'<path d="{GRIP}" fill="url(#g3HiG)" stroke="#8a3f00" stroke-width="0.9"/>')
        p.append('<path d="M54,23.4 C61,21.8 69.8,23.6 73.4,28.4" fill="none" '
                 'stroke="#FFF1D6" stroke-width="1.3" stroke-linecap="round"/>')
    else:
        p.append(f'<path d="{GRIP}" transform="translate(0.6,1.1)" fill="#4a505b" '
                 'fill-opacity="0.4" stroke="#4a505b" stroke-opacity="0.2" stroke-width="2"/>')
        p.append(f'<path d="{GRIP}" fill="url(#g3Grip)" stroke="#555b66" stroke-width="0.9"/>')
        p.append('<path d="M54,23.4 C61,21.8 69.8,23.6 73.4,28.4" fill="none" '
                 'stroke="#ffffff" stroke-width="1.2" stroke-linecap="round"/>')
    p.append(f'<path d="{TRIG}" transform="translate(1.6,1.2)" fill="#2a2e36" '
             'fill-opacity="0.4" stroke="#2a2e36" stroke-opacity="0.2" stroke-width="2"/>')
    if 'trigger' in hl:
        p.append(f'<path d="{TRIG}" fill="url(#g3HiT)" stroke="#8a3f00" stroke-width="0.9" '
                 'stroke-linejoin="round"/>')
        p.append(f'<path d="{TRIG_SCOOP}" fill="#B25400" fill-opacity="0.75"/>')
        p.append(f'<path d="{TRIG_HL}" fill="none" stroke="#FFF1D6" stroke-width="1.2" '
                 'stroke-linecap="round"/>')
    else:
        p.append(f'<path d="{TRIG}" fill="url(#g3Trig)" stroke="#3f4550" stroke-width="1" '
                 'stroke-linejoin="round"/>')
        p.append(f'<path d="{TRIG_SCOOP}" fill="#6f7580" fill-opacity="0.7"/>')
        p.append(f'<path d="{TRIG_HL}" fill="none" stroke="#ffffff" stroke-opacity="0.8" '
                 'stroke-width="1.1" stroke-linecap="round"/>')
    # head: light rim + dark face disc seen slightly from above
    p.append('<ellipse cx="32" cy="8.6" rx="31.6" ry="8.4" fill="#e9ebef" '
             'stroke="#3f4550" stroke-width="1.1"/>')
    p.append('<ellipse cx="32.4" cy="7.6" rx="28.6" ry="6.4" fill="url(#gFace)" '
             'stroke="#121316" stroke-width="0.6"/>')
    p.append('<path d="M6.5,6 C12,2.4 22,1.3 32,1.3 C42,1.3 52,2.4 58,5.4" fill="none" '
             'stroke="#80868f" stroke-width="0.7" stroke-opacity="0.8"/>')
    for bx, by in ((42.5, 9.4), (51.5, 6.6)):
        p.append(f'<ellipse cx="{bx}" cy="{f(by + 0.6)}" rx="3.9" ry="2.1" fill="#101114"/>')
        p.append(f'<ellipse cx="{bx}" cy="{by}" rx="3.6" ry="1.8" fill="url(#gBtn)" '
                 'stroke="#6e7482" stroke-width="0.4"/>')
    p.append('<ellipse cx="31" cy="11.4" rx="1.8" ry="1" fill="#3a3d44"/>')
    p.append('<ellipse cx="23" cy="7.6" rx="6.6" ry="3.2" fill="#0e0f12"/>')
    p.append('<rect x="20.7" y="-1" width="4.6" height="8" fill="#1c1e22"/>')
    p.append('<ellipse cx="23" cy="-0.6" rx="6.6" ry="2.8" fill="#101114"/>')
    p.append('<ellipse cx="23" cy="-1.3" rx="6.4" ry="2.4" fill="url(#gCap)" '
             'stroke="#6e7482" stroke-width="0.5"/>')
    return ''.join(p)


def side_wrap(hand, inner):
    g = f'<g transform="translate({f(TX)},{f(TY)}) rotate({f(ROT)}) scale({SC:.5f})">{inner}</g>'
    if hand == 'L':
        g = f'<g transform="translate(128,0) scale(-1,1)">{g}</g>'
    return g


def side_mask(hand, part):
    if part is None:
        return ''
    d = TRIG if part == 'trigger' else GRIP
    # a little wider than the part, so the pulsing layer covers its outline
    return side_wrap(hand, f'<path d="{d}" fill="#fff" stroke="#fff" stroke-width="1.2" '
                           'stroke-linejoin="round"/>')


# ================================================================== glyphs
# Roles: 'P' pointer hand (right controller unless left-handed), 'M' modifier
# hand (the other one), 'L' always the left controller (the menu button). Each glyph: (id, role, view, part, label, overlay fn).
# overlay(hand) returns the arrows/marks for that controller, unmirrored.

def ov_stick_dirs(dirs):
    def fn(hand):
        cx, cy = mx(hand, STICK[0]), STICK[1]
        d = 17.0
        o = ''
        for name, (dx, dy, ang) in (('U', (0, -1, -90)), ('D', (0, 1, 90)),
                                    ('L', (-1, 0, 180)), ('R', (1, 0, 0))):
            if name in dirs:
                o += arrowhead(cx + dx * d, cy + dy * d, ang, size=8.5)
        return o
    return fn


def ov_stick_push_right(hand):
    cx, cy = mx(hand, STICK[0]), STICK[1]
    # the stick pushed all the way right: a double chevron. On the left controller (the
    # modifier hand when right-handed) the face buttons are on that side: smaller chevrons,
    # so the outer one stays clear of Y.
    if hand == 'L':
        o = arrowhead(cx + 15.5, cy, 0, size=7.5)
        o += arrowhead(cx + 20.5, cy, 0, size=6)
        return o
    o = arrowhead(cx + 16, cy, 0, size=8.5)
    o += arrowhead(cx + 22.5, cy, 0, size=7)
    return o


def ov_stick_press(hand):
    cx, cy = mx(hand, STICK[0]), STICK[1]
    o = arrow(cx, 1.5, cx, cy - STICK_R - 2.5, w=4, head=8)
    o += tick_marks(cx, cy, (-20, 20, 160, 200), STICK_R + 4, STICK_R + 9.5)
    return o


def ov_stick_hold(hand):
    cx, cy = mx(hand, STICK[0]), STICK[1]
    r = 15.0

    def pt(a):
        return cx + r * math.cos(math.radians(a)), cy + r * math.sin(math.radians(a))
    (x0, y0), (x1, y1) = pt(-90), pt(180)
    arc = f'M{f(x0)},{f(y0)} A{f(r)},{f(r)} 0 1 1 {f(x1)},{f(y1)}'
    return (f'<circle cx="{f(cx)}" cy="{f(cy)}" r="{f(r)}" fill="none" stroke="{INK}" stroke-width="6.5"/>'
            f'<circle cx="{f(cx)}" cy="{f(cy)}" r="{f(r)}" fill="none" stroke="#5b616c" stroke-width="2.6"/>'
            f'<path d="{arc}" fill="none" stroke="{ARROW}" stroke-width="3.6" stroke-linecap="round"/>')


def ov_stick_pick(hand):
    """Radial menu pick: the stick held down (the ring of ov_stick_hold, all grey) and pushed
    toward a sector, then let go. The arrow points up, a little to the outer side: clear of
    the face buttons (inner side) and of the L/R tag (outer corner)."""
    cx, cy = mx(hand, STICK[0]), STICK[1]
    r = 15.0
    a = math.radians(-70 if hand == 'R' else -110)
    x0, y0 = cx + 6 * math.cos(a), cy + 6 * math.sin(a)
    x1, y1 = cx + 29 * math.cos(a), cy + 29 * math.sin(a)
    o = (f'<circle cx="{f(cx)}" cy="{f(cy)}" r="{f(r)}" fill="none" stroke="{INK}" stroke-width="6.5"/>'
         f'<circle cx="{f(cx)}" cy="{f(cy)}" r="{f(r)}" fill="none" stroke="#5b616c" stroke-width="2.6"/>')
    return o + arrow(x0, y0, x1, y1, w=3.8, head=8.5)


def ov_button_press(part):
    def fn(hand):
        bx, by = BTN[part]
        cx = mx(hand, bx)
        # marks on the outer side, away from the other button and the stick
        angs = (-30, 10, 50, 90) if part == 'btn1' else (-90, -50, -10, 30)   # btn2: up, clear of btn1
        if hand == 'R':     # angles above are for buttons right of the stick (left controller)
            angs = tuple(180 - a for a in angs)
        o = tick_marks(cx, by, angs, BTN_R + 4, BTN_R + 9)
        return o
    return fn


def ov_sys_press(hand):
    """Menu button: click marks on the outer side (away from the stick and the face buttons)."""
    cx, cy = mx(hand, SYS[0]), SYS[1]
    angs = (80, 40, 0, -40) if hand == 'R' else (100, 140, 180, 220)
    return tick_marks(cx, cy, angs, SYS_R_HL + 3.5, SYS_R_HL + 8.5)


def ov_pull(hand):
    """Pull arrow in front of the trigger (toward the palm) and click marks."""
    x0, y0 = T(-15, 27, hand)
    x1, y1 = T(3, 27, hand)
    o = arrow(x0, y0, x1, y1, w=3.6, head=7.5)
    tx, ty = T(23, 40, hand)
    angs = (70, 110, 150) if hand == 'R' else (110, 70, 30)
    return o + tick_marks(tx, ty, angs, 6.5, 11.5)


def ov_pull_only(hand):
    x0, y0 = T(-15, 27, hand)
    x1, y1 = T(3, 27, hand)
    return arrow(x0, y0, x1, y1, w=3.6, head=7.5)


def ov_band(hand):
    bw, bh = 30, 24
    bx = 92 if hand == 'R' else 128 - 92 - bw
    by = 24
    o = (f'<rect x="{bx}" y="{by}" width="{bw}" height="{bh}" rx="1.5" fill="none" '
         f'stroke="{INK}" stroke-width="4.4"/>'
         f'<rect x="{bx}" y="{by}" width="{bw}" height="{bh}" rx="1.5" fill="{ORANGE}" '
         f'fill-opacity="0.15" stroke="{ARROW}" stroke-width="1.9" stroke-dasharray="4 2.6"/>')
    o += arrow(bx + 3, by + 3, bx + bw - 2, by + bh - 2, w=3.2, head=7)
    return o + ov_pull_only(hand)


def ov_grip(hand):
    x1, y1 = T(49, 48.5, hand)
    x0, y0 = T(30, 74, hand)
    return arrow(x0, y0, x1, y1, w=3.8, head=8)


# id, role, view, part, label, overlay; ids become XRG_<id> in C.
GLYPHS = [
    ('ROTATE',     'P', 'face', 'stick',   'STICK',       ov_stick_dirs('UDLR')),
    ('ROTATE_LR',  'P', 'face', 'stick',   'STICK',       ov_stick_dirs('LR')),
    ('ROTATE_U',   'P', 'face', 'stick',   'STICK',       ov_stick_dirs('U')),
    ('ROTATE_D',   'P', 'face', 'stick',   'STICK',       ov_stick_dirs('D')),
    ('ZOOM',       'M', 'face', 'stick',   'ZOOM',        ov_stick_dirs('UD')),
    ('ZOOM_IN',    'M', 'face', 'stick',   'ZOOM IN',     ov_stick_dirs('U')),
    ('ZOOM_OUT',   'M', 'face', 'stick',   'ZOOM OUT',    ov_stick_dirs('D')),
    ('CLICK',      'P', 'side', 'trigger', 'CLICK',       ov_pull),
    ('BAND',       'P', 'side', 'trigger', 'HOLD + DRAG', ov_band),
    ('GRIP',       'P', 'side', 'grip',    'GRIP',        ov_grip),
    ('FOCUS',      'P', 'face', 'btn1',    'PRESS',       ov_button_press('btn1')),
    ('MOVE',       'P', 'face', 'stick',   'PRESS',       ov_stick_press),
    ('SHIFT',      'M', 'side', 'grip',    'HOLD',        ov_grip),
    ('CTRL',       'M', 'side', 'trigger', 'HOLD',        ov_pull_only),
    ('ALT',        'M', 'face', 'btn1',    'HOLD',        ov_button_press('btn1')),
    ('SENSORS',    'M', 'face', 'stick',   'PRESS',       ov_stick_press),
    ('NEXT_FORMATION', 'M', 'face', 'stick', 'PUSH + HOLD', ov_stick_push_right),
    ('RADIAL',     'M', 'face', 'stick',   'HOLD',        ov_stick_hold),
    ('RADIAL_PICK', 'M', 'face', 'stick', 'HOLD + PUSH', ov_stick_pick),
    ('BACK',       'P', 'face', 'btn2',    'PRESS',       ov_button_press('btn2')),
    ('MENU',       'L', 'face', 'sys',     'PRESS',       ov_sys_press),
    # plain views, nothing to press: the options' CONTROLLER page (S-2, xrctlpage.c) draws
    # one controller per column with its whole mapping beside it
    ('VIEW_P',      'P', 'face', None,     '',            None),
    ('VIEW_P_SIDE', 'P', 'side', None,     '',            None),
    ('VIEW_M',      'M', 'face', None,     '',            None),
    ('VIEW_M_SIDE', 'M', 'side', None,     '',            None),
]


def controller_hand(role, left_handed):
    pointer = 'L' if left_handed else 'R'
    if role == 'L':
        return 'L'
    if role == 'P':
        return pointer
    return 'R' if pointer == 'L' else 'L'


ROLE_C = {'M': 0, 'P': 1, 'L': 2}      # XrGlyphSvg.pointer


def build(glyph, left_handed):
    gid, role, view, part, label, overlay = glyph
    hand = controller_hand(role, left_handed)
    hl = {part} if part else set()
    if view == 'face':
        base = face_geometry(hand, hl) + face_marks(hand, hl)
        mask = face_mask(hand, part)
        label_right = 1
    else:
        base = side_wrap(hand, side_local(hl))
        mask = side_mask(hand, part)
        label_right = 0 if hand == 'R' else 1   # under the head, away from the handle
    return [base, overlay(hand) if overlay else '', badge(hand)], [mask], label_right


def c_string(s, indent='    '):
    out = []
    while s:
        chunk, s = s[:100], s[100:]
        out.append(indent + '"' + chunk.replace('\\', '\\\\').replace('"', '\\"') + '"')
    return '\n'.join(out)


def split_elements(text, limit=3000):
    """Cut a document part at element boundaries into pieces of at most `limit` characters
    (C99 only promises 4095-character string literals)."""
    pieces, cur = [], ''
    for el in text.replace('><', '>\0<').split('\0'):
        if cur and len(cur) + len(el) > limit:
            pieces.append(cur)
            cur = ''
        cur += el
    if cur:
        pieces.append(cur)
    return pieces


def main():
    frags = {}          # text -> name; shared pieces are stored once
    frag_lines = []

    def frag(text):
        names = []
        for piece in split_elements(text):
            if piece not in frags:
                name = f'xrgF{len(frags)}'
                frags[piece] = name
                frag_lines.append(f'static const char {name}[] =')
                frag_lines.append(c_string(piece) + ';')
            names.append(frags[piece])
        return names

    head = frag(HEAD + DEFS)
    tail = frag(TAIL)
    docs = []           # lines of the per-document lists

    def doc(parts):
        names = head[:]
        for part in parts:
            if part:
                names += frag(part)
        names += tail
        name = f'xrgDoc{len(docs)}'
        docs.append(f'static const char *const {name}[] = {{ ' + ', '.join(names) + ', NULL };')
        return name

    table = []
    for g in GLYPHS:
        v = [build(g, lh) for lh in (False, True)]
        b = [doc(v[0][0]), doc(v[1][0])]
        m = [doc(v[0][1]), doc(v[1][1])]
        table.append(f'    {{ "{g[0].lower()}", "{g[4]}", {{ {v[0][2]}, {v[1][2]} }}, {ROLE_C[g[1]]}, '
                     f'{{ {b[0]}, {b[1]} }}, {{ {m[0]}, {m[1]} }} }},')

    tags = [doc([badge(hand)]) for hand in 'RL']

    lines = [
        '// Generated by scripts/gen-xr-glyphs.py: do not edit, re-run the script.',
        '// Original controller drawings for the XR build (Docs/controller-ui-plan.md 4.4).',
        '#ifndef ___XRGLYPH_SVG_H',
        '#define ___XRGLYPH_SVG_H',
        '',
        'typedef enum',
        '{',
    ]
    lines += [f'    XRG_{g[0]},' for g in GLYPHS]
    lines += ['    XRG_COUNT', '} XrGlyph;', '']
    lines += ['// The drawings themselves: only xrglyph.c defines XRGLYPH_SVG_DATA.',
              '#ifdef XRGLYPH_SVG_DATA', '',
              '// Pieces of SVG, shared between documents. A document is a NULL-terminated',
              '// list of pieces to concatenate.']
    lines += frag_lines + [''] + docs + ['']
    lines += [
        'typedef struct',
        '{',
        '    const char *name;              // lower-case id, e.g. "rotate"',
        '    const char *label;             // word under the drawing, game font',
        '    int labelRight[2];             // head-side corner by handedness (contact sheet only; the game centres labels)',
        '    int pointer;                   // 1: the pointer hand\'s controller, 0: the modifier hand\'s, 2: always the left controller',
        '    const char *const *base[2];    // [0] right-handed, [1] left-handed',
        '    const char *const *mask[2];',
        '} XrGlyphSvg;',
        '',
        'static const XrGlyphSvg xrGlyphSvg[XRG_COUNT] =',
        '{',
    ]
    lines += table
    lines += ['};', '',
              '// The L/R tag alone, where the glyphs have it (the tutorial\'s pictures of hands).',
              f'static const char *const *const xrGlyphTagSvg[2] = {{ {tags[0]}, {tags[1]} }};   // R, L']
    lines += ['', '#endif // XRGLYPH_SVG_DATA', '', '#endif', '']
    with open(OUT, 'w') as fh:
        fh.write('\n'.join(lines))
    print(f'wrote {OUT} ({os.path.getsize(OUT)} bytes, {len(GLYPHS)} glyphs, {len(frags)} pieces)')


if __name__ == '__main__':
    main()
