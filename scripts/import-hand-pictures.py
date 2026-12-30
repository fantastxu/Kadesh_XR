#!/usr/bin/env python3
"""Import the pictures of hands for the tutorial (Docs/aura-port-plan.md, AU-6):

    python3 scripts/import-hand-pictures.py [--from DIR]     # needs Pillow and numpy

Reads the layers, 1024 px RGBA PNGs, two per gesture: <name>_hand.png (the hand, with the faint
copies that show it moving) and <name>_overlay.png (arrows and rings; some gestures have none).
Writes those the game uses to engine/src/SDL/handpics/, which the build puts into the program
(xrhandpic.c lists them). All are right hands: the game mirrors them for the left hand.

The hands were made with OpenAI's image generation (through the Codex CLI) for this project.
The layers are not in the repo (DIR is deps/au6-hands/layers by default). Run this again whenever
they change: the same input gives the same files, so only changed pictures show up in git.
"""
import argparse
import os
import sys

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, 'engine', 'src', 'SDL', 'handpics')
LAYERS = os.path.join(ROOT, 'deps', 'au6-hands', 'layers')
SOURCE = 1024       # px, the layers' size; the coordinates below are in it
SIZE = 256          # px, what is kept: the game shows them at 160 px at most
COLOURS = 256       # per picture (palette PNG with alpha): a third of the size of full colour

HANDS = ['point', 'index_pinch', 'index_pinch_drag', 'middle_pinch', 'middle_pinch_drag', 'middle_pinch_push_pull',
         'fist_drag', 'fist_push_pull', 'palm_up', 'palm_down', 'palm_to_face_pinch',
         'thumb_tap', 'thumb_swipe_forward', 'thumb_swipe_back', 'thumb_swipe_left', 'thumb_swipe_right']
NO_OVERLAY = ['point', 'palm_up', 'palm_down']

YY, XX = np.mgrid[0:SOURCE, 0:SOURCE]
# the four arrows around a dragged hand
ARROW = {'l': (XX < 185) & (YY > 430) & (YY < 690), 'r': XX > 820, 'u': YY < 185, 'd': YY > 820}
# the double arrow of push / pull: near end, far end
PUSH_PULL = {'middle_pinch_push_pull': ((672, 650), (822, 345)), 'fist_push_pull': ((560, 600), (760, 270))}
NEAR_HEAD, FAR_HEAD = 114, 56


def erase(name, layer, zone):
    """The overlay without the arrow (or arrow head) in zone, which must hold one."""
    if np.count_nonzero(layer[zone][:, 3] > 128) < 300:
        sys.exit(f'{name}: no arrow where one is expected; were the arrows moved? See ARROW and PUSH_PULL.')
    layer = layer.copy()
    layer[zone] = 0
    return layer


def arrow_end(name, near):
    (x0, y0), (x1, y1) = PUSH_PULL[name]
    length = float(np.hypot(x1 - x0, y1 - y0))
    ux, uy = (x1 - x0) / length, (y1 - y0) / length
    along = (XX - x0) * ux + (YY - y0) * uy
    aside = np.abs((YY - y0) * ux - (XX - x0) * uy)
    return (aside < 115) & ((along < NEAR_HEAD) & (along > -40) if near else (along > length - FAR_HEAD) & (along < length + 40))


def shrink(layer):
    """SIZE px, averaged with premultiplied alpha, so that nothing dark comes in at the edges."""
    return np.array(Image.fromarray(layer).convert('RGBa').resize((SIZE, SIZE), Image.LANCZOS).convert('RGBA'))


def palette_image(a):
    """Palette PNG with alpha: k-means on premultiplied colour + alpha, no dithering."""
    alpha = a[..., 3:].astype(np.float64)
    px = np.concatenate([a[..., :3] * alpha / 255.0, alpha], axis=2).reshape(-1, 4)
    colours, where = np.unique(px, axis=0, return_inverse=True)
    where = where.reshape(-1)
    count = np.bincount(where).astype(np.float64)
    if len(colours) > COLOURS:
        # start: spread over the colours in order of brightness, the clear one always kept
        order = np.argsort(colours.sum(axis=1), kind='stable')
        share = np.cumsum(np.sqrt(count[order]))
        centres = colours[order[np.searchsorted(share, np.linspace(0, share[-1], COLOURS))]].copy()
        centres[0] = 0
        for _ in range(24):
            near = nearest(colours, centres)
            total = np.bincount(near, count, COLOURS)
            for c in range(4):
                s = np.bincount(near, count * colours[:, c], COLOURS)
                centres[:, c] = np.where(total > 0, s / np.maximum(total, 1), centres[:, c])
            centres[0] = 0
        index = nearest(colours, centres)
    else:
        centres, index = colours, np.arange(len(colours))
    # sorted by alpha, then brightness: compresses better
    order = np.lexsort((centres[:, :3].sum(axis=1), centres[:, 3]))
    rank = np.empty(len(order), int)
    rank[order] = np.arange(len(order))
    centres = centres[order]
    opacity = np.clip(np.rint(centres[:, 3]), 0, 255).astype(np.uint8)
    rgb = np.clip(np.rint(centres[:, :3] * 255.0 / np.maximum(centres[:, 3:], 1.0)), 0, 255).astype(np.uint8)
    rgb[opacity == 0] = 0
    image = Image.fromarray(rank[index][where].reshape(SIZE, SIZE).astype(np.uint8))
    image.putpalette(rgb.tobytes())
    image.info['transparency'] = opacity.tobytes()
    return image


def nearest(colours, centres):
    out = np.empty(len(colours), int)
    for i in range(0, len(colours), 4096):
        d = ((colours[i:i + 4096, None, :] - centres[None]) ** 2).sum(axis=2)
        out[i:i + 4096] = d.argmin(axis=1)
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--from', dest='src', default=LAYERS, help='folder with the layers')
    src = ap.parse_args().src

    def load(name):
        path = os.path.join(src, name + '.png')
        if not os.path.exists(path):
            sys.exit(f'missing: {path}')
        image = Image.open(path)
        if image.size != (SOURCE, SOURCE) or image.mode != 'RGBA':
            sys.exit(f'{path}: {image.size} {image.mode}, expected {SOURCE} px RGBA')
        return np.array(image)

    pictures = {}
    for name in HANDS:
        pictures[name + '_hand'] = load(name + '_hand')
        if name in NO_OVERLAY:
            continue
        over = pictures[name + '_overlay'] = load(name + '_overlay')
        if name in ('fist_drag', 'middle_pinch_drag'):          # the steps that ask for one direction
            for keep in ('lr', 'u', 'd'):
                part = over
                for side in 'lrud':
                    if side not in keep:
                        part = erase(name, part, ARROW[side])
                pictures[f'{name}_{keep}_overlay'] = part
        if name in PUSH_PULL:
            pictures[name.replace('push_pull', 'pull') + '_overlay'] = erase(name, over, arrow_end(name, False))
            pictures[name.replace('push_pull', 'push') + '_overlay'] = erase(name, over, arrow_end(name, True))

    os.makedirs(OUT, exist_ok=True)
    total = 0
    for name, layer in pictures.items():
        path = os.path.join(OUT, name + '.png')
        palette_image(shrink(layer)).save(path, 'PNG', optimize=True)
        total += os.path.getsize(path)
    stale = [f for f in os.listdir(OUT) if f.endswith('.png') and f[:-4] not in pictures]
    for f in stale:
        os.remove(os.path.join(OUT, f))
    print(f'{len(pictures)} pictures, {total // 1024} KB in {OUT}' + (f'; removed {", ".join(stale)}' if stale else ''))


if __name__ == '__main__':
    main()
