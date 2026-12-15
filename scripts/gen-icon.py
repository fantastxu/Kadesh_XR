#!/usr/bin/env python3
"""Generate the Kadesh XR launcher icon (original artwork, no game assets).

Variants, all drawn procedurally (no fonts, no textures):
  A  a VR headset seen from the front; its visor glass shows a nebula with an original
     capital ship crossing it.
  B  wide geometric "XR" letters over a nebula, with a tactical sensor ring and a small ship.
  C  stereo view from inside a headset: two lens rings styled as sensor rings, one capital
     ship crossing both.
  D  A's headset and glass scene over B's purple/amber nebula; a contact shadow, lifted shell and
     rim/outline lights keep the headset separate from the colourful backdrop.
  D2 D with the headset 6% larger and B's tactical ring behind it; no sensor arc in the glass.

Everything is rendered in float at 2048 px, downscaled with Lanczos and dithered, so the
output is deterministic.

Usage (needs Pillow and numpy):
  python3 scripts/gen-icon.py --variant A --preview out.png      # 1024 px preview only
  python3 scripts/gen-icon.py --variant A --outdir DIR           # DIR/icon-A-1024.png, -192, -48
  python3 scripts/gen-icon.py --sheet DIR                        # all variants + DIR/sheet.png
  python3 scripts/gen-icon.py --sheet DIR --sheet-variants A,B,D,D2 --sheet-name sheet-D.png
  python3 scripts/gen-icon.py --variant A --install              # write the app's mipmap PNGs
"""
import argparse
import math
import os

import numpy as np
from PIL import Image, ImageDraw, ImageFont

R = 2048          # render resolution
MASTER = 1024     # preview / master size

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RES = os.path.join(ROOT, 'android', 'apk', 'app', 'src', 'main', 'res')
SIZES = {'mdpi': 48, 'hdpi': 72, 'xhdpi': 96, 'xxhdpi': 144, 'xxxhdpi': 192}


# ---------------------------------------------------------------------------- helpers

def C(*rgb):
    return np.array(rgb, dtype=np.float32) / 255.0


def grid(n):
    v = (np.arange(n, dtype=np.float32) + 0.5) / n
    return np.meshgrid(v, v)  # xx, yy in 0..1


def resize_f(a, n, filt=Image.BICUBIC):
    return np.asarray(Image.fromarray(a.astype(np.float32), 'F').resize((n, n), filt), dtype=np.float32)


def blur(a, sigma):
    """Gaussian approximated by three box blurs (separable, cumulative sums)."""
    if sigma <= 0.3:
        return a
    r = max(1, int(round(math.sqrt(12 * sigma * sigma / 3 + 1) / 2)))
    out = a.astype(np.float32)
    for axis in (0, 1):
        for _ in range(3):
            pad = [(0, 0)] * out.ndim
            pad[axis] = (r + 1, r)
            p = np.pad(out, pad, mode='edge')
            cs = np.cumsum(p, axis=axis, dtype=np.float64)
            hi = np.take(cs, np.arange(2 * r + 1, cs.shape[axis]), axis=axis)
            lo = np.take(cs, np.arange(0, cs.shape[axis] - 2 * r - 1), axis=axis)
            out = ((hi - lo) / (2 * r + 1)).astype(np.float32)
    return out


def blur_fast(a, sigma, factor=4):
    """Large blurs at reduced resolution."""
    n = a.shape[0]
    if a.ndim == 2:
        small = resize_f(a, n // factor, Image.BOX)
        return resize_f(blur(small, sigma / factor), n)
    return np.dstack([blur_fast(a[..., i], sigma, factor) for i in range(a.shape[2])])


def smoothstep(e0, e1, x):
    t = np.clip((x - e0) / (e1 - e0), 0, 1)
    return t * t * (3 - 2 * t)


def value_noise(rng, res, n):
    g = rng.rand(res + 1, res + 1).astype(np.float32)
    big = resize_f(g, int(n * (res + 1) / res))
    return big[:n, :n]


def fbm(rng, n, base, octaves, gain=0.5):
    out = np.zeros((n, n), np.float32)
    amp, tot = 1.0, 0.0
    for i in range(octaves):
        out += amp * value_noise(rng, base * 2 ** i, n)
        tot += amp
        amp *= gain
    return out / tot


def sample(a, x, y):
    """Bilinear sample of a square array at normalized coords (clamped)."""
    n = a.shape[0]
    fx = np.clip(x * n - 0.5, 0, n - 1.001)
    fy = np.clip(y * n - 0.5, 0, n - 1.001)
    x0, y0 = fx.astype(np.int32), fy.astype(np.int32)
    tx, ty = fx - x0, fy - y0
    a00, a10 = a[y0, x0], a[y0, x0 + 1]
    a01, a11 = a[y0 + 1, x0], a[y0 + 1, x0 + 1]
    return (a00 * (1 - tx) + a10 * tx) * (1 - ty) + (a01 * (1 - tx) + a11 * tx) * ty


def mask_from(draw_fn, n=R):
    """Draw with PIL at 2x into an 'L' image, return float mask 0..1 at n."""
    im = Image.new('L', (n * 2, n * 2), 0)
    draw_fn(ImageDraw.Draw(im), n * 2)
    return np.asarray(im.resize((n, n), Image.BOX), dtype=np.float32) / 255.0


def over(img, colour, alpha):
    a = alpha[..., None]
    col = colour if np.ndim(colour) == 3 else np.asarray(colour, np.float32)[None, None, :]
    return img * (1 - a) + col * a


def add(img, colour, amount):
    col = colour if np.ndim(colour) == 3 else np.asarray(colour, np.float32)[None, None, :]
    return img + col * amount[..., None]


# ---------------------------------------------------------------------------- space

def space(seed, n=R, band_angle=-28.0, band_pos=(0.5, 0.5), band_width=0.20, core=(0.62, 0.42),
          exposure=1.0, purple=C(120, 60, 150), teal=C(40, 140, 150), amber=C(255, 150, 70),
          base_top=C(6, 7, 18), base_bot=C(2, 3, 9), dust=0.75, stars=110, star_seed=None):
    """Deep-space backdrop: a soft painterly nebula band with dust lanes and a warm core."""
    rng = np.random.RandomState(seed)
    m = 1024
    xx, yy = grid(m)
    wx = fbm(rng, m, 3, 4) - 0.5
    wy = fbm(rng, m, 3, 4) - 0.5
    big = fbm(rng, m, 4, 6, 0.55)
    fine = fbm(rng, m, 8, 5, 0.6)
    hue = fbm(rng, m, 2, 4)
    lane_n = fbm(rng, m, 5, 5, 0.55)

    th = math.radians(band_angle)
    ux, uy = math.cos(th), math.sin(th)
    px, py = band_pos
    wxs, wys = xx + 0.22 * wx, yy + 0.22 * wy
    along = (wxs - px) * ux + (wys - py) * uy
    perp = -(wxs - px) * uy + (wys - py) * ux
    perp = perp + 0.05 * np.sin(along * 7.0)

    n1 = sample(big, wxs, wys)
    n2 = sample(fine, xx + 0.08 * wy, yy + 0.08 * wx)
    band = np.exp(-(perp / band_width) ** 2)
    halo = np.exp(-(perp / (band_width * 2.4)) ** 2)
    dens = band * (0.25 + 1.4 * n1 ** 2.2) * (0.7 + 0.6 * n2) + 0.12 * halo * n1

    # Filaments: ridged noise brightening the band's edges.
    rid = 1 - np.abs(2 * sample(fine, wxs * 1.3, wys * 1.3) - 1)
    dens += 0.35 * band ** 0.5 * rid ** 6

    # Dark dust lane running inside the band.
    lane = np.exp(-((perp + 0.02 * np.sin(along * 11)) / (band_width * 0.32)) ** 2)
    lane *= smoothstep(0.35, 0.75, sample(lane_n, wxs, wys))
    dens *= 1 - dust * lane

    t = smoothstep(0.3, 0.7, sample(hue, wxs, wys))
    col = purple[None, None, :] * (1 - t[..., None]) + teal[None, None, :] * t[..., None]

    cx, cy = core
    rc = np.sqrt(((xx - cx) / 1.0) ** 2 + ((yy - cy) / 0.8) ** 2)
    warm = np.exp(-(rc / 0.16) ** 2) * (0.6 + 0.8 * n1)
    warm *= 1 - 0.8 * dust * lane

    base = base_top[None, None, :] * (1 - yy[..., None]) + base_bot[None, None, :] * yy[..., None]
    rgb = base + col * dens[..., None] * 0.55 * exposure + amber[None, None, :] * warm[..., None] * 0.55 * exposure
    rgb += C(255, 230, 200)[None, None, :] * (np.exp(-(rc / 0.05) ** 2) * 0.25 * exposure)[..., None]

    rgb = 1 - np.exp(-rgb * 1.6)  # soft tone map
    rgb = np.dstack([resize_f(rgb[..., i], n) for i in range(3)])

    if stars:
        rgb = starfield(rgb, star_seed if star_seed is not None else seed + 7, stars, dens_map=resize_f(dens, n))
    return rgb


def starfield(img, seed, count, dens_map=None):
    """Sparse, crisp stars: tiny gaussians, a few brighter ones with faint glints."""
    rng = np.random.RandomState(seed)
    n = img.shape[0]
    layer = np.zeros((n, n), np.float32)
    tint = np.zeros((n, n, 3), np.float32)
    for i in range(count):
        x, y = rng.rand() * n, rng.rand() * n
        mag = rng.rand() ** 3
        sig = 1.1 + 1.6 * mag
        amp = 0.35 + 0.65 * mag
        if dens_map is not None:
            amp *= 1 - 0.4 * min(1.0, dens_map[int(y), int(x)])
        r = int(sig * 4) + 2
        x0, x1 = max(0, int(x) - r), min(n, int(x) + r + 1)
        y0, y1 = max(0, int(y) - r), min(n, int(y) + r + 1)
        gx = np.arange(x0, x1) + 0.5 - x
        gy = np.arange(y0, y1) + 0.5 - y
        g = np.exp(-(gx[None, :] ** 2 + gy[:, None] ** 2) / (2 * sig * sig)) * amp
        if mag > 0.55:  # glint
            sx = np.exp(-(gy[:, None] ** 2) / 1.2) * np.exp(-np.abs(gx[None, :]) / (sig * 2.5))
            sy = np.exp(-(gx[None, :] ** 2) / 1.2) * np.exp(-np.abs(gy[:, None]) / (sig * 2.5))
            g = g + (sx + sy) * amp * 0.35
        layer[y0:y1, x0:x1] += g
        hue = rng.rand()
        c = C(200, 215, 255) if hue < 0.6 else (C(255, 225, 190) if hue < 0.85 else C(255, 255, 255))
        tint[y0:y1, x0:x1] += g[..., None] * c
    return img + tint * 0.95


# ---------------------------------------------------------------------------- ship

# Original capital ship, side profile: prow at +x, y down; length 1. A long slender spine with
# a blade prow, a stepped dorsal superstructure with a small bridge, a ventral hull, a forward
# sensor prong and a tall aft engine block. Parts are (polygon, brightness).
PARTS = [
    ([(0.000, -0.040), (0.120, -0.040), (0.150, -0.020), (0.150, 0.028), (0.120, 0.046),
      (0.000, 0.046)], 0.95),                                                        # engine block
    ([(0.100, -0.017), (0.780, -0.013), (1.000, 0.000), (0.800, 0.012), (0.100, 0.018)], 1.0),  # spine
    ([(0.200, -0.016), (0.240, -0.034), (0.430, -0.038), (0.500, -0.026), (0.560, -0.015)], 1.3),  # deck
    ([(0.400, -0.036), (0.425, -0.054), (0.480, -0.054), (0.500, -0.030)], 1.55),  # bridge
    ([(0.140, 0.016), (0.190, 0.036), (0.600, 0.032), (0.680, 0.012)], 0.65),      # ventral hull
    ([(0.660, 0.010), (0.930, 0.016), (0.690, 0.021)], 0.8),                       # sensor prong
]
PANEL_LINES = [((0.24, -0.026), (0.47, -0.028)), ((0.56, -0.002), (0.86, -0.001)),
               ((0.20, 0.026), (0.58, 0.024)), ((0.03, -0.014), (0.12, -0.014)),
               ((0.03, 0.012), (0.12, 0.012))]
LIGHTS = [(0.445, -0.046), (0.462, -0.046), (0.30, -0.028), (0.36, -0.030), (0.62, -0.004),
          (0.70, -0.003)]
ENGINES = [(-0.002, -0.026), (-0.002, -0.004), (-0.002, 0.018), (-0.002, 0.036)]


class Ship:
    def __init__(self, x, y, length, angle_deg, thick=1.0):
        self.x, self.y, self.L = x, y, length
        self.a = math.radians(angle_deg)
        self.k = thick

    def pt(self, u, v, n):
        ca, sa = math.cos(self.a), math.sin(self.a)
        lx, ly = (u - 0.5) * self.L, v * self.L * self.k
        return ((self.x + lx * ca - ly * sa) * n, (self.y + lx * sa + ly * ca) * n)

    def up(self):
        return (math.sin(self.a), -math.cos(self.a))  # hull "up" in screen space

    def poly(self, pts):
        return mask_from(lambda d, s: d.polygon([self.pt(u, v, s) for u, v in pts], fill=255), R)

    def render(self, img, light=C(255, 190, 120), fill_light=C(70, 170, 190), body=C(16, 18, 27),
               engine=C(150, 220, 255), shadow=0.5, plume=1.0):
        n = img.shape[0]
        masks = [(self.poly(pts), b) for pts, b in PARTS]
        hull = np.clip(sum(m for m, _ in masks), 0, 1)
        if shadow:
            img = img * (1 - shadow * blur_fast(hull, n * 0.012)[..., None] * 0.6)
        xx, yy = grid(n)
        ca, sa = math.cos(self.a), math.sin(self.a)
        u = ((xx - self.x) * ca + (yy - self.y) * sa) / self.L + 0.5
        v = (-(xx - self.x) * sa + (yy - self.y) * ca) / (self.L * self.k)
        shade = np.clip(0.55 - v * 9, 0, 1.2)[..., None]
        plates = 0.88 + 0.24 * (np.floor(u * 23.0) % 3 == 1) + 0.08 * np.sin(v * 140.0)
        plates = plates[..., None]
        for m, b in masks:
            col = body[None, None, :] * b * (0.65 + 0.7 * shade) * plates + light[None, None, :] * 0.05 * b * shade
            img = over(img, col, m)
            # Each part's upper edge catches a little light: reads as stepped plating.
            ux, uy = self.up()
            e = max(1, int(n * self.L * self.k * 0.004))
            edge = np.clip(m - np.roll(np.roll(m, int(round(-uy * e)), 0), int(round(-ux * e)), 1), 0, 1)
            img = add(img, light, edge * 0.18 * b)
        # Rim light on the silhouette's top edge, stronger toward the prow and broken up a little;
        # cool bounce light on the bottom edge.
        ux, uy = self.up()
        e = max(1, int(n * self.L * self.k * 0.0055))
        top = np.clip(hull - np.roll(np.roll(hull, int(round(-uy * e)), 0), int(round(-ux * e)), 1), 0, 1)
        bot = np.clip(hull - np.roll(np.roll(hull, int(round(uy * e)), 0), int(round(ux * e)), 1), 0, 1)
        breakup = 0.75 + 0.25 * np.sin(u * 90.0) ** 2
        top = blur(top, 1.0)
        img = add(img, light, top * (0.25 + 0.85 * smoothstep(0.1, 1.0, u)) * breakup)
        img = add(img, light, blur_fast(top, n * 0.004, 2) * 0.25)
        img = add(img, fill_light, bot * 0.35)
        # Panel lines and tiny lights.
        lw = max(1, int(n * self.L * 0.0025))
        det = mask_from(lambda d, s: [d.line([self.pt(*a, s), self.pt(*b, s)], fill=255, width=lw * 2)
                                      for a, b in PANEL_LINES], n) * hull
        img = over(img, C(4, 5, 9), det * 0.7)
        dots = mask_from(lambda d, s: [d.ellipse(_circ(self.pt(u, v, s), lw * 1.3), fill=255)
                                       for u, v in LIGHTS], n)
        img = add(img, C(255, 215, 160), dots * 0.9)
        img = add(img, C(255, 170, 100), blur_fast(dots, n * 0.003, 2) * 1.0)
        # Engines: hot cores, soft glow, a short exhaust plume behind.
        r = n * self.L * self.k * 0.0065
        core = mask_from(lambda d, s: [d.ellipse(_circ(self.pt(u, v, s), r * 2), fill=255)
                                       for u, v in ENGINES], n)
        pl = mask_from(lambda d, s: [d.polygon([self.pt(u, v - 0.007, s), self.pt(u - 0.14, v, s),
                                                self.pt(u, v + 0.007, s)], fill=255)
                                     for u, v in ENGINES], n)
        img = add(img, engine, blur_fast(pl, n * 0.006, 2) * 0.35 * plume)
        img = add(img, engine, blur_fast(core, n * 0.006, 2) * 1.6)
        img = add(img, engine, blur_fast(core, n * 0.022) * 0.9)
        img = add(img, C(235, 250, 255), blur(core, n * 0.0015) * 0.7)
        return img


def _circ(p, r):
    return (p[0] - r, p[1] - r, p[0] + r, p[1] + r)


# ---------------------------------------------------------------------------- HUD

def ring(n, cx, cy, rx, ry, width, arcs=((0, 360),), ticks=0, tick_len=0.0, tick_every=1,
         major_every=0, rot=0.0):
    """Thin sensor-style ellipse arcs with radial ticks, as a float mask."""
    def draw(d, s):
        X, Y, RX, RY = cx * s, cy * s, rx * s, ry * s
        w = max(1, int(width * s))
        for a0, a1 in arcs:
            d.arc((X - RX, Y - RY, X + RX, Y + RY), a0, a1, fill=255, width=w)
        for i in range(0, ticks, tick_every):
            ang = math.radians(rot + 360.0 * i / ticks)
            if not any(_in_arc(math.degrees(ang) % 360, a0, a1) for a0, a1 in arcs):
                continue
            L = tick_len * (1.9 if major_every and i % major_every == 0 else 1.0) * s
            c, si = math.cos(ang), math.sin(ang)
            x0, y0 = X + RX * c, Y + RY * si
            # ticks point inward, scaled by the ellipse's local radius ratio
            d.line([(x0, y0), (x0 - c * L, y0 - si * L * RY / RX)], fill=255, width=w)
    return mask_from(draw, n)


def _in_arc(a, a0, a1):
    if a1 - a0 >= 360:
        return True
    a0, a1 = a0 % 360, a1 % 360
    if a0 <= a1:
        return a0 <= a <= a1
    return a >= a0 or a <= a1


def glow_line(img, m, colour, core=0.9, glow=0.5, sigma=0.004):
    n = img.shape[0]
    img = add(img, colour, blur_fast(m, n * sigma, 2) * glow * 2.5)
    return add(img, colour, m * core)


# ---------------------------------------------------------------------------- variants

def superellipse(cx, cy, a, b, p, notch=None, steps=8000):
    pts = []
    for i in range(steps):
        t = 2 * math.pi * i / steps
        c, s = math.cos(t), math.sin(t)
        x = cx + a * math.copysign(abs(c) ** (2 / p), c)
        y = cy + b * math.copysign(abs(s) ** (2 / p), s)
        if notch and s > 0:
            nx, nw, nh = notch  # nose cut: a smooth dip in the bottom edge
            y -= nh * math.exp(-((x - nx) / nw) ** 2) * min(1.0, s * 3)
        pts.append((x, y))
    return pts


def headset(img, k=1.0, cx=0.5, cy=0.53, pop=0.0, glass_hud=True):
    """A's headset with the nebula + ship scene in its glass, drawn over img.

    k scales the headset about (cx, cy). pop (0..1) adds what a busy backdrop needs to keep the
    headset separate from it: a wider, darker contact shadow, a lifted shell tone, a cool outer
    rim line all the way round and a stronger warm top rim.
    """
    n = R
    xx, yy = grid(n)
    X = lambda x: cx + (x - cx) * k
    Y = lambda y: cy + (y - cy) * k
    # Headset: shell, visor glass, strap stubs.
    shell_pts = superellipse(cx, cy, 0.47 * k, 0.27 * k, 3.4, notch=(cx, 0.085 * k, 0.085 * k))
    glass_pts = superellipse(cx, cy + 0.004 * k, 0.42 * k, 0.22 * k, 3.6, notch=(cx, 0.075 * k, 0.070 * k))
    shell = mask_from(lambda d, s: d.polygon([(x * s, y * s) for x, y in shell_pts], fill=255), n)
    glass = mask_from(lambda d, s: d.polygon([(x * s, y * s) for x, y in glass_pts], fill=255), n)
    strap = mask_from(lambda d, s: [d.rounded_rectangle((x0 * s, Y(cy - 0.07) * s, x1 * s, Y(cy + 0.05) * s),
                                                        radius=0.03 * k * s, fill=255)
                                    for x0, x1 in ((-0.05, X(0.10)), (X(0.90), 1.05))], n)
    body = np.maximum(shell, strap)
    shadow = blur_fast(body, n * 0.03)
    img = img * (1 - 0.75 * shadow[..., None])
    if pop:
        # A broad dark halo, offset down: the headset floats in front of the nebula.
        halo = blur_fast(np.roll(body, int(n * 0.014), 0), n * 0.045)
        img = img * (1 - 0.35 * pop * np.clip(halo * 1.4, 0, 1)[..., None])
    strap_col = C(22, 24, 32)[None, None, :] * (1.15 - 0.6 * (yy[..., None] - Y(cy - 0.07)) / (0.12 * k))
    if pop:
        strap_col = strap_col * (1 + 0.35 * pop)
    img = over(img, strap_col, strap * (1 - shell))
    if pop:
        se = max(1, int(n * 0.004))
        srim = np.clip(strap * (1 - shell) - np.roll(strap * (1 - shell), se, 0), 0, 1)
        img = add(img, C(255, 200, 150), srim * 0.35 * pop)
    # Shell: graphite, lit from above-right by the nebula core.
    sh = C(30, 32, 42)[None, None, :] * (1.25 - 1.0 * ((yy - Y(cy - 0.25)) / (0.5 * k))[..., None])
    if pop:
        # Slightly lifted, cooler graphite with a faint violet bounce from the backdrop.
        sh = sh * (1 + 0.25 * pop) + C(40, 30, 70)[None, None, :] * (0.25 * pop * smoothstep(Y(cy - 0.1), Y(cy + 0.27), yy))[..., None]
    img = over(img, sh, shell)
    e = int(n * 0.006)
    rim = np.clip(shell - np.roll(shell, e, 0), 0, 1)
    img = add(img, C(255, 200, 150), rim * smoothstep(0.1, 0.9, xx) * (0.55 + 0.35 * pop))
    img = add(img, C(120, 200, 230), rim * smoothstep(0.9, 0.1, xx) * (0.35 + 0.2 * pop))
    botrim = np.clip(shell - np.roll(shell, -e, 0), 0, 1)
    img = add(img, C(60, 120, 150), botrim * (0.25 + 0.25 * pop))
    if pop:
        # Thin cool outline around the whole silhouette, slightly glowing.
        outline = np.clip(body - smoothstep(0.8, 1.0, blur(body, n * 0.0025)), 0, 1)
        img = glow_line(img, outline * smoothstep(0.75, 0.2, yy), C(120, 190, 230), core=0.25 * pop,
                        glow=0.06 * pop, sigma=0.003)
    # Inner bezel: a thin dark edge around the glass.
    bezel = np.clip(mask_from(lambda d, s: d.polygon([(x * s, y * s) for x, y in
                                                      superellipse(cx, cy + 0.004 * k, 0.43 * k, 0.23 * k, 3.6,
                                                                   notch=(cx, 0.075 * k, 0.070 * k))], fill=255), n)
                    - glass, 0, 1)
    img = over(img, C(8, 9, 14), bezel)
    # Glass: the vivid scene.
    scene = space(5, n, band_angle=-24, band_pos=(0.5, Y(0.52)), band_width=0.13 * k, core=(X(0.66), Y(0.44)),
                  exposure=1.25, dust=0.8, stars=70, star_seed=23)
    ship = Ship(X(0.48), Y(0.555), 0.68 * k, -9, thick=1.35)
    scene = ship.render(scene)
    if glass_hud:
        hud = ring(n, cx, Y(0.60), 0.33 * k, 0.075 * k, 0.0022, arcs=((195, 345),), ticks=48,
                   tick_len=0.012 * k, major_every=6)
        scene = glow_line(scene, hud, C(110, 220, 230), core=0.55, glow=0.25)
    # Visor sheen: a soft diagonal reflection band and a top-edge falloff.
    sheen = np.exp(-(((xx - cx) * 0.6 + (yy - Y(0.36))) / (0.05 * k)) ** 2) * smoothstep(X(0.85), X(0.2), xx)
    scene = scene + C(180, 200, 255)[None, None, :] * (sheen * 0.10)[..., None]
    vign = smoothstep(0.0, 0.35, blur_fast(glass, n * 0.03))
    scene *= (0.6 + 0.4 * vign)[..., None]
    img = over(img, scene, glass)
    return img


def variant_a():
    # Outside: dim, cool space.
    img = space(11, R, band_angle=-20, band_pos=(0.5, 0.40), band_width=0.16, core=(0.75, 0.30),
                exposure=0.35, dust=0.6, stars=60)
    img *= 0.55
    return headset(img)


def b_backdrop():
    return space(3, R, band_angle=-32, band_pos=(0.52, 0.50), band_width=0.19, core=(0.70, 0.34),
                 exposure=1.0, dust=0.75, stars=120)


def d_backdrop():
    """B's nebula (same seed, palette and band), with its warm core moved up to the top right and a
    little more exposure, so the colour shows around the headset instead of behind it."""
    return space(3, R, band_angle=-32, band_pos=(0.55, 0.47), band_width=0.21, core=(0.76, 0.17),
                 exposure=1.25, dust=0.7, stars=120)


def variant_d():
    """A's headset over B's nebula."""
    return headset(d_backdrop(), pop=1.0)


def variant_d2():
    """D with a slightly larger headset and B's tactical ring behind it."""
    n = R
    img = d_backdrop()
    rmask = ring(n, 0.5, 0.56, 0.47, 0.36, 0.0028, arcs=((0, 360),), ticks=72, tick_len=0.014, major_every=9)
    img = glow_line(img, rmask, C(100, 215, 225), core=0.55, glow=0.25)
    return headset(img, k=1.06, pop=1.0, glass_hud=False)


def xr_letters(d, s):
    """Wide geometric 'XR'. X: two bars, the rising one cut where the falling one crosses."""
    top, bot = 0.365, 0.625
    t = 0.072                      # horizontal stroke thickness
    P = lambda pts: [(x * s, y * s) for x, y in pts]
    # X
    x0, x1 = 0.120, 0.475
    d.polygon(P([(x1 - t, top), (x1, top), (x0 + t, bot), (x0, bot)]), fill=255)   # rising bar
    gap = 0.016
    # Cut the rising bar around the falling bar, then draw the falling bar.
    d.polygon(P([(x0 - gap, top), (x0 + t + gap, top), (x1 + gap, bot), (x1 - t - gap, bot)]), fill=0)
    d.polygon(P([(x0, top), (x0 + t, top), (x1, bot), (x1 - t, bot)]), fill=255)
    # R
    r0, r1 = 0.540, 0.885
    mid = 0.538
    ch = 0.045                     # chamfer
    tv = 0.056                     # thickness of the horizontal strokes
    d.polygon(P([(r0, top), (r1 - ch, top), (r1, top + ch), (r1, mid - ch), (r1 - ch, mid),
                 (r0, mid)]), fill=255)
    d.polygon(P([(r0 + t, top + tv), (r1 - t - ch * 0.4, top + tv), (r1 - t, top + tv + ch * 0.4),
                 (r1 - t, mid - tv - ch * 0.4), (r1 - t - ch * 0.4, mid - tv), (r0 + t, mid - tv)]), fill=0)
    d.polygon(P([(r0, top), (r0 + t, top), (r0 + t, bot), (r0, bot)]), fill=255)
    d.polygon(P([(r1 - 0.16, mid - tv), (r1 - 0.16 + t * 1.05, mid - tv), (r1 + 0.005, bot),
                 (r1 + 0.005 - t * 1.05, bot)]), fill=255)


def variant_b():
    n = R
    img = b_backdrop()
    xx, yy = grid(n)
    # Tactical ring behind the letters (a sensor disc in perspective), with ticks.
    rmask = ring(n, 0.5, 0.56, 0.43, 0.20, 0.0028, arcs=((0, 360),), ticks=72, tick_len=0.014,
                 major_every=9)
    inner = ring(n, 0.5, 0.56, 0.30, 0.14, 0.0018, arcs=((200, 340), (20, 160)))
    img = glow_line(img, rmask, C(100, 215, 225), core=0.55, glow=0.25)
    img = glow_line(img, inner, C(100, 215, 225), core=0.30, glow=0.12)
    # Small ship crossing above the letters, heading up-right.
    img = Ship(0.60, 0.215, 0.36, -8, thick=1.25).render(img, shadow=0.3)
    # Letters: drop shadow, cool glow, brushed silver fill, warm top rim.
    let = mask_from(xr_letters, n)
    img = img * (1 - 0.75 * blur_fast(np.roll(let, int(n * 0.008), 0), n * 0.012)[..., None])
    img = add(img, C(90, 200, 230), blur_fast(let, n * 0.020) * 0.45)
    fill = (C(250, 252, 255)[None, None, :] * (1 - smoothstep(0.37, 0.63, yy)[..., None])
            + C(150, 170, 200)[None, None, :] * smoothstep(0.37, 0.63, yy)[..., None])
    img = over(img, fill, let)
    e = int(n * 0.004)
    rim = np.clip(let - np.roll(let, e, 0), 0, 1)
    img = add(img, C(255, 190, 120), rim * 0.5)
    return img


def variant_c():
    """Stereo lenses seen from inside the headset; the ship flies out of them toward the viewer."""
    n = R
    scene = space(8, n, band_angle=-15, band_pos=(0.5, 0.50), band_width=0.15, core=(0.30, 0.40),
                  exposure=1.25, dust=0.8, stars=90, star_seed=41)
    xx, yy = grid(n)
    lx, rx_, ly, lr = 0.265, 0.735, 0.50, 0.212
    lens = mask_from(lambda d, s: [d.ellipse(_circ((x * s, ly * s), lr * s), fill=255) for x in (lx, rx_)], n)
    # Housing: dark, with a faint face-plate outline around both lenses.
    house = C(11, 12, 18)[None, None, :] * (1.25 - 0.7 * np.sqrt((xx - 0.5) ** 2 + (yy - 0.50) ** 2)[..., None])
    soft = blur_fast(lens, n * 0.004, 2)
    img = house * (1 - soft[..., None]) + scene * soft[..., None]
    img = img + scene * (0.22 * blur_fast(lens, n * 0.05) * (1 - lens))[..., None]
    plate = superellipse(0.5, ly + 0.01, 0.485, 0.29, 3.2, notch=(0.5, 0.07, 0.075))
    pm = mask_from(lambda d, s: d.line([(x * s, y * s) for x, y in plate + plate[:1]], fill=255,
                                       width=int(0.004 * s)), n)
    img = add(img, C(60, 70, 95), pm * (0.35 + 0.5 * smoothstep(0.8, 0.2, yy)))
    for x in (lx, rx_):
        rm = ring(n, x, ly, lr + 0.006, lr + 0.006, 0.0035, arcs=((0, 360),))
        tk = ring(n, x, ly, lr - 0.004, lr - 0.004, 0.0022, arcs=((200, 340), (20, 160)), ticks=60,
                  tick_len=0.012, major_every=5)
        img = glow_line(img, rm, C(110, 215, 230), core=0.75, glow=0.30)
        img = glow_line(img, tk, C(110, 215, 230), core=0.40, glow=0.12)
    # The ship, in front of everything, spans both eyes and crosses the housing between them.
    img = Ship(0.50, 0.505, 0.88, -13, thick=1.3).render(img, shadow=0.7)
    return img


VARIANTS = {'A': variant_a, 'B': variant_b, 'C': variant_c, 'D': variant_d, 'D2': variant_d2}


# ---------------------------------------------------------------------------- output

def to_image(rgb, size, seed=0, sharpen=False):
    rgb = np.clip(rgb, 0, 1)
    ch = [resize_f(rgb[..., i], size, Image.LANCZOS) for i in range(3)]
    out = np.dstack(ch)
    rng = np.random.RandomState(1234 + seed + size)
    out = out * 255 + (rng.rand(size, size, 1) + rng.rand(size, size, 1) - 1.0)  # TPDF dither
    im = Image.fromarray(np.clip(out + 0.5, 0, 255).astype(np.uint8), 'RGB')
    if sharpen:
        from PIL import ImageFilter
        im = im.filter(ImageFilter.UnsharpMask(radius=1.0, percent=60, threshold=1))
    return im


def rounded(im, radius_frac=0.18):
    size = im.size[0]
    k = 4
    mask = Image.new('L', (size * k, size * k), 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, size * k - 1, size * k - 1),
                                           radius=int(size * k * radius_frac), fill=255)
    out = im.convert('RGBA')
    out.putalpha(mask.resize((size, size), Image.LANCZOS))
    return out


def icon(rgb, size):
    return rounded(to_image(rgb, size, sharpen=size <= 96))


def contact_sheet(renders, path):
    big, mid, small = 512, 192, 48
    pad = 40
    w = pad + big + pad + mid + pad + small + pad + 100
    h = pad + len(renders) * (big + pad)
    sheet = Image.new('RGB', (w, h), (36, 38, 44))
    d = ImageDraw.Draw(sheet)
    try:
        font = ImageFont.truetype('/System/Library/Fonts/Helvetica.ttc', 44)
    except OSError:
        font = ImageFont.load_default()
    for i, (name, rgb) in enumerate(renders):
        y = pad + i * (big + pad)
        x = pad
        for sz in (big, mid, small):
            im = icon(rgb, sz)
            sheet.paste(im, (x, y + (big - sz) // 2), im)
            x += sz + pad
        d.text((x, y + big // 2 - 24), name, fill=(230, 230, 235), font=font)
    sheet.save(path)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--variant', choices=list(VARIANTS), default='A')
    ap.add_argument('--preview', help='write a 1024 px preview here')
    ap.add_argument('--outdir', help='write icon-<V>-1024/192/48.png here')
    ap.add_argument('--sheet', help='render all variants into this dir plus sheet.png')
    ap.add_argument('--sheet-variants', help='comma list of variants for --sheet (default: all)')
    ap.add_argument('--sheet-name', default='sheet.png', help='file name of the --sheet contact sheet')
    ap.add_argument('--install', action='store_true', help="write the app's mipmap-*/ic_launcher.png")
    args = ap.parse_args()

    if args.sheet:
        os.makedirs(args.sheet, exist_ok=True)
        renders = []
        names = args.sheet_variants.split(',') if args.sheet_variants else sorted(VARIANTS)
        for v in names:
            rgb = VARIANTS[v]()
            for sz in (MASTER, 192, 48):
                icon(rgb, sz).save(os.path.join(args.sheet, 'icon-%s-%d.png' % (v, sz)))
            renders.append((v, rgb))
            print('rendered', v)
        contact_sheet(renders, os.path.join(args.sheet, args.sheet_name))
        print('wrote', os.path.join(args.sheet, args.sheet_name))
        return

    rgb = VARIANTS[args.variant]()
    if args.preview:
        icon(rgb, MASTER).save(args.preview)
    if args.outdir:
        os.makedirs(args.outdir, exist_ok=True)
        for sz in (MASTER, 192, 48):
            icon(rgb, sz).save(os.path.join(args.outdir, 'icon-%s-%d.png' % (args.variant, sz)))
    if args.install:
        for density, px in SIZES.items():
            path = os.path.join(RES, 'mipmap-' + density, 'ic_launcher.png')
            icon(rgb, px).save(path, optimize=True)
            print('wrote', os.path.relpath(path, ROOT), px)
    if not (args.preview or args.outdir or args.install):
        ap.error('nothing to do: give --preview, --outdir, --sheet or --install')


if __name__ == '__main__':
    main()
