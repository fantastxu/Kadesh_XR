#!/usr/bin/env python3
"""Generate the prompt cards and voice lines of the hand recognition test (H0).

Developer tool (debug.hw.handtest). Supported on macOS only for now: it uses the system fonts
and the `say`/`afconvert` voices. The output is not in the repo, so on other platforms generate
it yourself: Windows/Linux fall back to Arial/Segoe UI/DejaVu Sans (or pass --font) and skip the
voice lines (the game runs without them; it logs "voice ...: no file").

Reads scripts/handtest/steps.txt and writes, into scripts/handtest/out/ (gitignored: the
output uses system fonts and voices, never commit it):

  cards/<id>.png    1024x512 card per step: a schematic hand drawing (original, drawn here
                    from simple shapes), a coloured hand tag (from the step's hand field) and
                    the prompt (system Latin font)
  audio/<id>.m4a    the prompt read by an English voice (`say`, AAC via `afconvert`)
  audio/_prep.m4a   "put the controller down and get ready" (start of the 10 s preparation)
  audio/_rec.m4a    "start" / _stop.m4a "stop" / _done.m4a "round complete"
  steps.txt         a copy of the step list
  preview.png       all cards on one contact sheet (to check them on the Mac)

Usage (needs Pillow):
  python3 -I scripts/handtest/gen-assets.py                 # everything
  python3 -I scripts/handtest/gen-assets.py --no-audio      # cards only
  python3 -I scripts/handtest/gen-assets.py --only fist_L   # one step
  python3 -I scripts/handtest/gen-assets.py --push          # then scripts/handtest/push-assets.sh
Options: --voice NAME (default Samantha), --font PATH (a .ttc: index 0 regular, 1 bold; other
files are used for both faces). Without `say` or `afconvert` on PATH the voice lines are skipped.

push-assets.sh is bash (on Windows use Git Bash). Without it, `adb push` steps.txt, cards/ and audio/
to /sdcard/Android/data/me.bowie.kadeshxr/files/handtest/, or push nothing: the game then shows its
built-in English prompts as text on the HUD.
"""
import argparse
import math
import re
import os
import shutil
import subprocess
import sys

try:
    from PIL import Image, ImageDraw, ImageFont
except ImportError:
    sys.exit("gen-assets.py needs Pillow (e.g. pip install Pillow, or run it with a Python that has it)")

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "out")
FONT_CANDIDATES = [  # (regular, bold); a .ttc has both faces (index 0 regular, 1 bold)
    ("/System/Library/Fonts/Helvetica.ttc", None),
    ("/System/Library/Fonts/Supplemental/Arial.ttf", "/System/Library/Fonts/Supplemental/Arial Bold.ttf"),
    (r"C:\Windows\Fonts\arial.ttf", r"C:\Windows\Fonts\arialbd.ttf"),
    (r"C:\Windows\Fonts\segoeui.ttf", r"C:\Windows\Fonts\segoeuib.ttf"),
    ("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"),
    ("/usr/share/fonts/TTF/DejaVuSans.ttf", "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf"),
]
CARD_W, CARD_H = 1024, 512
SS = 2                                   # supersampling of the hand drawing

BG = (16, 20, 30, 255)
PANEL = (26, 32, 46, 255)
TEXT = (240, 240, 240, 255)
DIM = (150, 165, 190, 255)
SKIN = (222, 196, 170)
SKIN_DARK = (150, 125, 105)
OUTLINE = (40, 30, 25)
HILITE = (255, 150, 40)                  # curled fingers
TOUCH = (255, 230, 60)                   # contact points
ARROW = (90, 200, 255)
HAND_COL = {"L": (90, 170, 255, 255), "R": (255, 160, 70, 255), "B": (140, 230, 140, 255)}
HAND_TAG = {"L": "LEFT HAND", "R": "RIGHT HAND", "B": "BOTH HANDS"}
FOOTER = "Trigger to start     B to go back"

VOICE_EXTRA = {
    "_prep": "Put the controller down and get ready.",
    "_rec": "Start.",
    "_stop": "Stop.",
    "_done": "This round is complete. Thank you.",
}


def read_steps(path):
    steps = []
    for line in open(path, encoding="utf-8"):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        f = [x.strip() for x in line.split("|")]
        if len(f) < 7:
            sys.exit("steps.txt: need 7 fields: " + line)
        steps.append(dict(id=f[0], round=int(f[1]), hand=f[2], kind=f[3], expect=f[4], diagram=f[5],
                          prompt=f[6]))
    return steps


# ---------------------------------------------------------------------------------------------
# Hand drawing. A right hand seen from its back (as the player sees their own hand held up),
# fingers up, thumb on the left; the left hand is the mirror image. Fingers are chains of
# bones in 3D that curl away from the viewer (into the picture) and are projected with a
# slight view from below, so a curled finger shows as a short stub that bends down.
# ---------------------------------------------------------------------------------------------
FINGERS = {  # base x (knuckle), base y, bone lengths, spread (degrees), width
    "index": (-48, 0, (62, 38, 30), -6, 26),
    "middle": (-14, -6, (68, 42, 32), -1, 27),
    "ring": (20, -2, (62, 38, 30), 4, 25),
    "little": (50, 10, (48, 30, 24), 10, 22),
}
THUMB = ((-62, 78), (44, 36, 30))


def project(p):
    x, y, z = p
    return (x, y + 0.35 * z)


def chain(base, lengths, spread_deg, curl, flex=(80, 100, 70)):
    """3D joints of a finger: starts at base, points up (-y), curls into +z."""
    pts = [base]
    ang = 0.0
    s = math.radians(spread_deg)
    x, y, z = base
    for i, l in enumerate(lengths):
        ang += math.radians(flex[i] * curl)
        dy = -math.cos(ang) * l
        dz = math.sin(ang) * l
        x += math.sin(s) * l * math.cos(ang)
        y += dy * math.cos(s)
        z += dz
        pts.append((x, y, z))
    return pts


class HandPose:
    def __init__(self, curls=None, thumb="side", thumb_target=None, touch=None, hilite=(), loose=0.0):
        self.curls = dict(index=loose, middle=loose, ring=loose, little=loose)
        if curls:
            self.curls.update(curls)
        self.thumb = thumb              # side | up | tucked | pinch:<finger> | on_index
        self.touch = touch
        self.hilite = set(hilite)


def draw_hand(d, cx, cy, scale, pose, mirror=False):
    """Draws a hand centred at (cx, cy). Returns named 2D points (tips etc.)."""
    def tr(p):
        x, y = project(p)
        if mirror:
            x = -x
        return (cx + x * scale, cy + y * scale)

    segs = []
    named = {}
    tips = {}
    for name, (bx, by, lengths, spread, width) in FINGERS.items():
        pts = chain((bx, by, 0.0), lengths, spread, pose.curls[name])
        tips[name] = pts
        curled = pose.curls[name] > 0.45
        col = HILITE if name in pose.hilite or (curled and "curled" in pose.hilite) else SKIN
        for i in range(3):
            a, b = pts[i], pts[i + 1]
            segs.append(((a[2] + b[2]) / 2, a, b, width * (1.0 - 0.08 * i), col))
        named[name + "_tip"] = tr(pts[-1])
        named[name + "_mid"] = tr(((pts[1][0] + pts[2][0]) / 2, (pts[1][1] + pts[2][1]) / 2, (pts[1][2] + pts[2][2]) / 2))
    # thumb
    (tbx, tby), tl = THUMB
    base = (tbx, tby, 0.0)
    if pose.thumb.startswith("pinch:"):
        target = tips[pose.thumb.split(":")[1]][-1]
        target = (target[0] - 2, target[1] + 8, target[2])
        mid = (min(base[0], target[0]) - 34, (base[1] + target[1]) / 2 + 10, target[2] / 2)
        tpts = [base, mid, target]
    elif pose.thumb == "on_index":
        target = tips["index"][2]
        target = (target[0] - 6, target[1] + 4, target[2] - 6)
        mid = (base[0] - 22, (base[1] + target[1]) / 2, -4)
        tpts = [base, mid, target]
    elif pose.thumb == "tucked":
        target = (tips["middle"][1][0], tips["middle"][1][1] + 14, -14)
        mid = (base[0] + 4, base[1] - 26, -10)
        tpts = [base, mid, target]
    elif pose.thumb == "up":
        tpts = [base, (base[0] - 8, base[1] - 44, -6), (base[0] - 12, base[1] - 86, -8)]
    else:  # side: open, out to the left
        tpts = [base, (base[0] - 34, base[1] - 28, 0), (base[0] - 58, base[1] - 60, 0)]
    tcol = HILITE if "thumb" in pose.hilite else SKIN
    for i in range(len(tpts) - 1):
        a, b = tpts[i], tpts[i + 1]
        # a pinching thumb is drawn over the fingers, so the contact shows
        depth = -100 if pose.thumb.startswith("pinch:") else (a[2] + b[2]) / 2 - 2
        segs.append((depth, a, b, 30 - 3 * i, tcol))
    named["thumb_tip"] = tr(tpts[-1])

    # palm (back of the hand), drawn first: fingers curl behind/below it
    palm = [(-66, -4), (66, 2), (62, 96), (24, 120), (-34, 120), (-72, 70)]
    pp = [tr((x, y, 0.0)) for x, y in palm]
    far = [s for s in segs if s[0] > 18]
    near = [s for s in segs if s[0] <= 18]
    for s in sorted(far, key=lambda s: -s[0]):
        _seg(d, tr(s[1]), tr(s[2]), s[3] * scale, s[4], shade=0.75)
    d.polygon(pp, fill=SKIN, outline=OUTLINE, width=max(2, int(3 * scale)))
    # wrist
    w = [tr((-40, 118, 0)), tr((30, 118, 0)), tr((26, 170, 0)), tr((-36, 170, 0))]
    d.polygon(w, fill=SKIN_DARK, outline=OUTLINE, width=max(2, int(3 * scale)))
    for s in sorted(near, key=lambda s: -s[0]):
        _seg(d, tr(s[1]), tr(s[2]), s[3] * scale, s[4], shade=1.0 - min(0.25, max(0.0, s[0]) / 120))
    # knuckle lines
    for name, (bx, by, lengths, spread, width) in FINGERS.items():
        x, y = tr((bx, by + 4, 0))
        d.ellipse([x - 3 * scale, y - 3 * scale, x + 3 * scale, y + 3 * scale], fill=SKIN_DARK)
    if pose.touch:
        x, y = named[pose.touch]
        r = 13 * scale
        d.ellipse([x - r, y - r, x + r, y + r], outline=TOUCH, width=int(5 * scale))
    return named


def _seg(d, a, b, width, col, shade=1.0):
    c = tuple(int(v * shade) for v in col)
    w = int(width)
    d.line([a, b], fill=OUTLINE, width=w + 6)
    d.line([a, b], fill=c, width=w)
    for p in (a, b):
        r = w / 2
        d.ellipse([p[0] - r, p[1] - r, p[0] + r, p[1] + r], fill=c)


def arrow(d, a, b, width=14, col=ARROW, head=34):
    d.line([a, b], fill=col, width=width)
    ang = math.atan2(b[1] - a[1], b[0] - a[0])
    p1 = (b[0] + head * math.cos(ang), b[1] + head * math.sin(ang))
    p2 = (b[0] + head * 0.8 * math.cos(ang + 2.3), b[1] + head * 0.8 * math.sin(ang + 2.3))
    p3 = (b[0] + head * 0.8 * math.cos(ang - 2.3), b[1] + head * 0.8 * math.sin(ang - 2.3))
    d.polygon([p1, p2, p3], fill=col)


def label(d, xy, text, font, col=TEXT, anchor="mm"):
    d.text(xy, text, font=font, fill=col, anchor=anchor, stroke_width=3, stroke_fill=(0, 0, 0))


def side_hand(d, cx, cy, s, vertical=False, palm_side=+1):
    """A flat open hand seen from the side (for palm direction): palm side marked yellow.
    palm_side +1 = palm towards +y (down) in horizontal mode / towards +x in vertical mode."""
    if not vertical:
        body = [(-120, -14), (90, -10), (130, -4), (130, 6), (90, 12), (-120, 16)]
        pts = [(cx + x * s, cy + y * s) for x, y in body]
        d.polygon(pts, fill=SKIN, outline=OUTLINE, width=6)
        # thumb bump
        tb = [(cx - 40 * s, cy + palm_side * 14 * s), (cx + 10 * s, cy + palm_side * 30 * s),
              (cx + 30 * s, cy + palm_side * 18 * s)]
        d.line(tb, fill=OUTLINE, width=34)
        d.line(tb, fill=SKIN, width=26)
        y = cy + palm_side * 17 * s
        d.line([(cx - 115 * s, y), (cx + 120 * s, y)], fill=TOUCH, width=12)
    else:
        body = [(-14, 120), (-10, -90), (-4, -130), (6, -130), (12, -90), (16, 120)]
        pts = [(cx + x * s, cy + y * s) for x, y in body]
        d.polygon(pts, fill=SKIN, outline=OUTLINE, width=6)
        x = cx + palm_side * 17 * s
        d.line([(x, cy - 125 * s), (x, cy + 115 * s)], fill=TOUCH, width=12)


def head_icon(d, cx, cy, r):
    d.ellipse([cx - r, cy - r, cx + r, cy + r], fill=(120, 130, 150), outline=OUTLINE, width=6)
    d.ellipse([cx + r * 0.25, cy - r * 0.3, cx + r * 0.45, cy - r * 0.1], fill=OUTLINE)


FIST = dict(index=1, middle=1, ring=1, little=1)
LOOSE_MICRO = dict(index=0.45, middle=0.6, ring=0.65, little=0.7)


def diagram(name, hand, size, fonts):
    """Draws diagram `name` for hand L/R/B into a size x size RGBA image."""
    S = size * SS
    img = Image.new("RGBA", (S, S), PANEL)
    d = ImageDraw.Draw(img)
    mirror = hand == "L"
    sc = S / 460.0
    cx, cy = S / 2, S * 0.48
    big = fonts["diag"]

    def H(pose, x=cx, y=cy, s=1.55 * sc, m=mirror):
        return draw_hand(d, x, y, s, pose, mirror=m)

    if name == "relaxed":
        p = HandPose(loose=0.28, thumb="side")
        H(p, x=S * 0.28, s=1.05 * sc, m=True)
        H(p, x=S * 0.72, s=1.05 * sc, m=False)
        label(d, (S * 0.28, S * 0.9), "LEFT", big)
        label(d, (S * 0.72, S * 0.9), "RIGHT", big)
    elif name in ("index_pinch", "quick_index"):
        H(HandPose(curls=dict(index=0.3), thumb="pinch:index", touch="index_tip", hilite=("index", "thumb"),
                   loose=0.12))
        if name == "quick_index":
            label(d, (S * 0.82, S * 0.12), "×10", big, col=TOUCH)
    elif name in ("middle_pinch", "quick_middle"):
        H(HandPose(curls=dict(middle=0.35), thumb="pinch:middle", touch="middle_tip", hilite=("middle", "thumb"),
                   loose=0.12))
        if name == "quick_middle":
            label(d, (S * 0.82, S * 0.12), "×10", big, col=TOUCH)
    elif name == "fist":
        H(HandPose(curls=FIST, thumb="tucked", hilite=("curled",)))
    elif name == "fist_forward":
        H(HandPose(curls=FIST, thumb="tucked", hilite=("curled",)), y=S * 0.58, s=1.25 * sc)
        # perspective arrow into the picture: forward, away from the body
        d.polygon([(S * 0.42, S * 0.26), (S * 0.58, S * 0.26), (S * 0.535, S * 0.12), (S * 0.465, S * 0.12)],
                  fill=ARROW)
        d.polygon([(S * 0.44, S * 0.12), (S * 0.56, S * 0.12), (S * 0.5, S * 0.04)], fill=ARROW)
        label(d, (S * 0.78, S * 0.12), "forward", big)
    elif name == "fist_open":
        H(HandPose(curls=FIST, thumb="tucked", hilite=("curled",)), x=S * 0.27, s=1.0 * sc)
        H(HandPose(loose=0.0, thumb="side"), x=S * 0.75, s=1.0 * sc)
        arrow(d, (S * 0.42, S * 0.78), (S * 0.55, S * 0.78), width=int(10 * sc))
        arrow(d, (S * 0.58, S * 0.86), (S * 0.45, S * 0.86), width=int(10 * sc))
        label(d, (S * 0.5, S * 0.12), "×10", big, col=TOUCH)
    elif name == "palm_up":
        side_hand(d, cx, S * 0.62, 1.4 * sc, palm_side=-1)
        arrow(d, (cx, S * 0.52), (cx, S * 0.2), width=int(12 * sc))
        label(d, (cx + S * 0.2, S * 0.3), "palm", big, col=TOUCH)
    elif name == "palm_down":
        side_hand(d, cx, S * 0.38, 1.4 * sc, palm_side=+1)
        arrow(d, (cx, S * 0.48), (cx, S * 0.8), width=int(12 * sc))
        label(d, (cx + S * 0.2, S * 0.7), "palm", big, col=TOUCH)
    elif name == "palm_head":
        head_icon(d, S * 0.2, S * 0.45, S * 0.13)
        side_hand(d, S * 0.72, S * 0.5, 1.2 * sc, vertical=True, palm_side=-1)
        arrow(d, (S * 0.64, S * 0.5), (S * 0.42, S * 0.5), width=int(12 * sc))
        label(d, (S * 0.5, S * 0.88), "palm to face", big, col=TOUCH)
    elif name == "three_curl":
        H(HandPose(curls=dict(index=0.0, middle=1, ring=1, little=1), thumb="side",
                   hilite=("middle", "ring", "little")))
    elif name == "index_curl":
        H(HandPose(curls=dict(index=0.9, middle=0, ring=0, little=0), thumb="side", hilite=("index",)))
    elif name == "pointing":
        H(HandPose(curls=dict(index=0.0, middle=1, ring=1, little=1), thumb="tucked",
                   hilite=("middle", "ring", "little", "thumb")))
    elif name == "thumbs_up":
        H(HandPose(curls=FIST, thumb="up", hilite=("curled",)), y=S * 0.55)
    elif name == "thumb_side":
        H(HandPose(curls=LOOSE_MICRO, thumb="on_index", touch="thumb_tip", hilite=("thumb",)))
    elif name.startswith("drag_"):
        dirn = name[5:]
        H(HandPose(curls=FIST, thumb="tucked", hilite=("curled",)), s=1.05 * sc)
        L = S * 0.36
        vec = dict(up=(0, -1), down=(0, 1), left=(-1, 0), right=(1, 0))
        if dirn in vec:
            vx, vy = vec[dirn]
            a = (cx + vx * S * 0.22, cy + vy * S * 0.22)
            b = (cx + vx * L * 1.05, cy + vy * L * 1.05)
            arrow(d, a, b, width=int(12 * sc))
        elif dirn == "forward":
            d.polygon([(S * 0.66, S * 0.36), (S * 0.78, S * 0.36), (S * 0.75, S * 0.18), (S * 0.69, S * 0.18)],
                      fill=ARROW)
            d.polygon([(S * 0.66, S * 0.18), (S * 0.78, S * 0.18), (S * 0.72, S * 0.08)], fill=ARROW)
            label(d, (S * 0.72, S * 0.45), "forward", big)
        else:
            d.polygon([(S * 0.69, S * 0.12), (S * 0.75, S * 0.12), (S * 0.78, S * 0.3), (S * 0.66, S * 0.3)],
                      fill=ARROW)
            d.polygon([(S * 0.63, S * 0.3), (S * 0.81, S * 0.3), (S * 0.72, S * 0.42)], fill=ARROW)
            label(d, (S * 0.72, S * 0.05), "back", big)
        label(d, (S * 0.18, S * 0.1), "5 cm", big, col=TOUCH)
    elif name.startswith("micro_"):
        what = name[6:]
        n = H(HandPose(curls=LOOSE_MICRO, thumb="on_index", touch="thumb_tip", hilite=("thumb",)))
        tx, ty = n["thumb_tip"]
        if what == "tap":
            for r in (34, 52):
                rr = r * sc
                d.arc([tx - rr, ty - rr, tx + rr, ty + rr], 200, 340, fill=ARROW, width=int(7 * sc))
        else:
            dirn = what.split("_", 1)[1]
            r = S * 0.17
            v = dict(left=(-1, 0), right=(1, 0), forward=(0, -1), back=(0, 1))[dirn]
            arrow(d, (tx - v[0] * r * 0.2, ty - v[1] * r * 0.2), (tx + v[0] * r, ty + v[1] * r),
                  width=int(10 * sc), head=int(26 * sc))
            words = dirn
            label(d, (S * 0.8, S * 0.1), words, big)
        label(d, (S * 0.18, S * 0.1), "×5", big, col=TOUCH)
    else:
        label(d, (cx, cy), "?", big)

    return img.resize((size, size), Image.LANCZOS)


def wrap(d, text, font, width):
    """Wraps text to width, breaking at plain spaces (not between a number and its unit)."""
    text = re.sub(r"(\d) (cm|times)\b", "\\1\u00a0\\2", text)
    lines, cur = [], ""
    for t in text.split(" "):
        trial = (cur + " " + t) if cur else t
        if d.textlength(trial, font=font) <= width:
            cur = trial
        else:
            if cur:
                lines.append(cur)
            cur = t
    if cur:
        lines.append(cur)
    return lines


def card_text(prompt):
    """The prompt without its leading hand ("Left hand: ", "Right hand microgesture: ", ...),
    which the card shows as a coloured tag."""
    m = re.match(r"(left|right|both) hands?( microgesture)?\s*:\s*", prompt, re.I)
    if not m:
        return prompt
    rest = prompt[m.end():]
    rest = rest[:1].upper() + rest[1:]
    return ("Microgesture: " + rest) if m.group(2) else rest


def card(step, index, count, fonts):
    img = Image.new("RGBA", (CARD_W, CARD_H), BG)
    d = ImageDraw.Draw(img)
    dg = diagram(step["diagram"], step["hand"], 460, fonts)
    img.paste(dg, (26, 26))
    d.rectangle([24, 24, 26 + 460 + 1, 26 + 460 + 1], outline=(70, 80, 100), width=2)
    x0, w = 516, CARD_W - 516 - 28
    d.text((x0, 30), f"Round {step['round']}   Step {index} / {count}", font=fonts["small"], fill=DIM)
    hand = step["hand"] if step["hand"] in HAND_TAG else "B"
    y = 78
    d.text((x0, y), HAND_TAG[hand], font=fonts["tag"], fill=HAND_COL[hand])
    y += 74
    text, size = card_text(step["prompt"]), 40
    while True:  # shrink long prompts until they fit above the footer
        font = fonts["text"].font_variant(size=size)
        lines = wrap(d, text, font, w)
        if y + len(lines) * size * 1.3 <= CARD_H - 60 or size <= 26:
            break
        size -= 2
    for line in lines:
        d.text((x0, y), line, font=font, fill=TEXT)
        y += int(size * 1.3)
    d.text((x0, CARD_H - 40), FOOTER, font=fonts["small"], fill=(255, 220, 80))
    return img


def pick_fonts(candidates, given=None):
    """Returns ((regular path, index), (bold path, index)) or None. A .ttc gives both faces by
    index; a .ttf uses its bold partner if that exists, else itself."""
    if given:
        if given.lower().endswith(".ttc"):
            return (given, 0), (given, 1)
        return (given, 0), (given, 0)
    for regular, bold in candidates:
        if not os.path.exists(regular):
            continue
        if regular.lower().endswith(".ttc"):
            return (regular, 0), (regular, 1)
        return (regular, 0), ((bold, 0) if bold and os.path.exists(bold) else (regular, 0))
    return None


def load_font(face, size):
    path, index = face
    if path.lower().endswith(".ttc"):
        return ImageFont.truetype(path, size, index=index)
    return ImageFont.truetype(path, size)


def say(text, voice, path):
    aiff = path[:-4] + ".aiff"
    subprocess.run(["say", "-v", voice, "-o", aiff, text], check=True)
    subprocess.run(["afconvert", "-f", "m4af", "-d", "aac", aiff, path], check=True,
                   stdout=subprocess.DEVNULL)
    os.remove(aiff)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--steps", default=os.path.join(HERE, "steps.txt"))
    ap.add_argument("--out", default=OUT)
    ap.add_argument("--voice", default="Samantha")
    ap.add_argument("--font", default=None)
    ap.add_argument("--only", default=None, help="comma-separated step ids")
    ap.add_argument("--no-audio", action="store_true")
    ap.add_argument("--push", action="store_true", help="run push-assets.sh afterwards")
    a = ap.parse_args()

    faces = pick_fonts(FONT_CANDIDATES, a.font)
    if not faces:
        sys.exit("no known system font found (macOS Helvetica/Arial, Windows Arial/Segoe UI, DejaVu Sans); "
                 "pass --font PATH to a .ttf/.ttc")
    regular, bold = faces
    font = regular[0]
    fonts = dict(text=load_font(regular, 40), tag=load_font(bold, 52), small=load_font(regular, 22),
                 diag=load_font(bold, 34 * SS), diag_small=load_font(regular, 26 * SS))
    if not a.no_audio and not (shutil.which("say") and shutil.which("afconvert")):
        print("no say/afconvert (macOS only): voice lines skipped, the game runs without them")
        a.no_audio = True
    steps = read_steps(a.steps)
    only = set(a.only.split(",")) if a.only else None
    os.makedirs(os.path.join(a.out, "cards"), exist_ok=True)
    os.makedirs(os.path.join(a.out, "audio"), exist_ok=True)
    shutil.copyfile(a.steps, os.path.join(a.out, "steps.txt"))

    per_round = {}
    for s in steps:
        per_round.setdefault(s["round"], []).append(s)
    made = []
    for rnd, lst in sorted(per_round.items()):
        for i, s in enumerate(lst):
            if only and s["id"] not in only:
                continue
            img = card(s, i + 1, len(lst), fonts)
            img.save(os.path.join(a.out, "cards", s["id"] + ".png"), optimize=True)
            made.append(img)
            if not a.no_audio:
                say(s["prompt"], a.voice, os.path.join(a.out, "audio", s["id"] + ".m4a"))
    if not a.no_audio and not only:
        for name, text in VOICE_EXTRA.items():
            say(text, a.voice, os.path.join(a.out, "audio", name + ".m4a"))
    if made:
        cols = 4
        rows = (len(made) + cols - 1) // cols
        tw, th = CARD_W // 3, CARD_H // 3
        sheet = Image.new("RGBA", (cols * tw, rows * th), (0, 0, 0, 255))
        for i, im in enumerate(made):
            sheet.paste(im.resize((tw, th), Image.LANCZOS), ((i % cols) * tw, (i // cols) * th))
        sheet.save(os.path.join(a.out, "preview.png"))
    print(f"{len(made)} cards{'' if a.no_audio else ' and voice lines'} in {a.out} (font {os.path.basename(font)}, "
          f"voice {a.voice})")
    if a.push:
        subprocess.run([os.path.join(HERE, "push-assets.sh")], check=True)


if __name__ == "__main__":
    main()
