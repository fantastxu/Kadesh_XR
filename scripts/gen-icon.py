#!/usr/bin/env python3
"""Generate the Kadesh XR launcher icon (original artwork, no game assets).

A geometric "K" with a tilted orbit ring and a small moon, on a dark space gradient with a
few stars. Writes android/apk/app/src/main/res/mipmap-*/ic_launcher.png and, with --preview
PATH, a 1024 px copy for review.

Usage: python3 scripts/gen-icon.py [--preview out.png]     (needs Pillow)
"""
import math
import os
import random
import sys

from PIL import Image, ImageDraw, ImageFilter

S = 1024  # master size; everything is drawn at 4x and scaled down for anti-aliasing
SS = 4
W = S * SS

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RES = os.path.join(ROOT, 'android', 'apk', 'app', 'src', 'main', 'res')
SIZES = {'mdpi': 48, 'hdpi': 72, 'xhdpi': 96, 'xxhdpi': 144, 'xxxhdpi': 192}

BG_CENTRE = (28, 44, 86)
BG_EDGE = (4, 6, 16)
RING = (90, 200, 255)
K_COLOUR = (236, 242, 255)
MOON = (255, 196, 110)


def background():
    """Radial gradient, centre slightly above the middle, plus deterministic stars."""
    small = 256
    img = Image.new('RGB', (small, small))
    px = img.load()
    cx, cy = small * 0.42, small * 0.38
    rmax = math.hypot(small, small) * 0.62
    for y in range(small):
        for x in range(small):
            t = min(1.0, math.hypot(x - cx, y - cy) / rmax) ** 0.9
            px[x, y] = tuple(int(a + (b - a) * t) for a, b in zip(BG_CENTRE, BG_EDGE))
    img = img.resize((W, W), Image.BICUBIC)
    d = ImageDraw.Draw(img)
    rnd = random.Random(1999)
    for _ in range(70):
        x, y = rnd.uniform(0, W), rnd.uniform(0, W)
        r = rnd.choice((1.2, 1.6, 2.2, 3.0)) * SS * 1.6
        v = rnd.randint(120, 230)
        d.ellipse((x - r, y - r, x + r, y + r), fill=(v, v, min(255, v + 20)))
    return img


RING_CX, RING_CY, RING_RX, RING_RY, RING_TILT = 0.5, 0.52, 0.43, 0.13, -24.0


def ring_halves(width):
    """The orbit ring as two layers: the far half (behind the K) and the near half (in front).

    Drawn as an axis-aligned ellipse outline, split along its major axis, then rotated, so the
    stroke is smooth and the halves meet without seams.
    """
    cx, cy, rx, ry = W * RING_CX, W * RING_CY, W * RING_RX, W * RING_RY
    full = Image.new('RGBA', (W, W), (0, 0, 0, 0))
    ImageDraw.Draw(full).ellipse((cx - rx, cy - ry, cx + rx, cy + ry), outline=RING + (255,), width=width)
    top = Image.new('L', (W, W), 0)
    ImageDraw.Draw(top).rectangle((0, 0, W, cy), fill=255)
    back = Image.new('RGBA', (W, W), (0, 0, 0, 0))
    back.paste(full, (0, 0), top)
    front = Image.new('RGBA', (W, W), (0, 0, 0, 0))
    front.paste(full, (0, 0), top.point(lambda v: 255 - v))
    # PIL rotates counter-clockwise for positive angles; RING_TILT is clockwise-negative on screen.
    rot = lambda im: im.rotate(-RING_TILT, resample=Image.BICUBIC, center=(cx, cy))
    return rot(back), rot(front)


def ring_point(angle):
    """Screen position of the ring's centre line at a parameter angle (y down, 0 = right end)."""
    cx, cy, rx, ry = W * RING_CX, W * RING_CY, W * RING_RX, W * RING_RY
    x, y = rx * math.cos(angle), ry * math.sin(angle)
    t = math.radians(RING_TILT)
    return cx + x * math.cos(t) - y * math.sin(t), cy + x * math.sin(t) + y * math.cos(t)


def k_letter(layer):
    """A blocky, slightly slanted K built from three polygons."""
    d = ImageDraw.Draw(layer)
    u = W / 1024.0

    def P(pts):
        return [(x * u, y * u) for x, y in pts]

    stem_l, stem_r, top, bot = 330, 450, 230, 800
    d.polygon(P([(stem_l, top), (stem_r, top), (stem_r, bot), (stem_l, bot)]), fill=K_COLOUR + (255,))
    # Upper arm and lower leg meet the stem around the middle.
    d.polygon(P([(stem_r - 4, 540), (640, top), (790, top), (stem_r + 70, 590), (stem_r - 4, 650)]),
              fill=K_COLOUR + (255,))
    d.polygon(P([(stem_r + 40, 545), (stem_r + 120, 480), (800, bot), (650, bot)]), fill=K_COLOUR + (255,))


def make_master():
    img = background().convert('RGBA')
    width = int(W * 0.026)

    # Ring behind the K (far half), with a soft glow.
    back, front = ring_halves(width)
    glow = back.filter(ImageFilter.GaussianBlur(W * 0.012))
    img = Image.alpha_composite(img, glow)
    img = Image.alpha_composite(img, back)

    k = Image.new('RGBA', (W, W), (0, 0, 0, 0))
    k_letter(k)
    kglow = k.filter(ImageFilter.GaussianBlur(W * 0.02))
    kglow.putalpha(kglow.getchannel('A').point(lambda a: a * 0.45))
    img = Image.alpha_composite(img, kglow)
    img = Image.alpha_composite(img, k)

    # Ring in front of the K (near half) and a small moon on it.
    mx, my = ring_point(0.45)
    r = W * 0.045
    ImageDraw.Draw(front).ellipse((mx - r, my - r, mx + r, my + r), fill=MOON + (255,))
    fglow = front.filter(ImageFilter.GaussianBlur(W * 0.012))
    img = Image.alpha_composite(img, fglow)
    img = Image.alpha_composite(img, front)

    return img.resize((S, S), Image.LANCZOS)


def rounded(img, radius_frac=0.18):
    """Launcher PNG: rounded square with transparent corners (legacy, non-adaptive icon)."""
    size = img.size[0]
    mask = Image.new('L', (size * SS, size * SS), 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, size * SS - 1, size * SS - 1),
                                           radius=int(size * SS * radius_frac), fill=255)
    out = img.copy()
    out.putalpha(mask.resize((size, size), Image.LANCZOS))
    return out


def main():
    master = rounded(make_master())
    if '--preview' in sys.argv:
        master.save(sys.argv[sys.argv.index('--preview') + 1])
    for density, px in SIZES.items():
        path = os.path.join(RES, 'mipmap-' + density, 'ic_launcher.png')
        master.resize((px, px), Image.LANCZOS).save(path, optimize=True)
        print('wrote', os.path.relpath(path, ROOT), px)


if __name__ == '__main__':
    main()
