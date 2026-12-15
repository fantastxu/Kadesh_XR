#!/usr/bin/env python3
"""Analyse a hand recognition test run (H0): per-step statistics and suggested thresholds.

Reads the per-frame CSV the game writes to <data>/handtest/runs/<run>.csv (fetch it with
  adb pull /sdcard/Android/data/me.bowie.kadeshxr/files/handtest/runs/ <dir>)
and prints, per step (last attempt only) and prompted hand, over the recording phase:
tracked fraction, how often the step's expected shape fired, key raw values, counted
events, drag vectors. Then suggested thresholds, each from "positive" frames (steps where the
gesture was asked for) against "negative" frames (the other held steps):
pinch strength on/off (index, middle), thumb-to-fingertip distance, finger curl curled/straight,
palm up / palm-to-head dot products, quick-pinch duration, spurious pinches while making a fist,
drag distances. Several CSVs (round 1 and round 2) can be given at once.

Also reads the first run format (phase "hold" instead of "rec", no prompted column).
Usage: python3 -I scripts/handtest/analyze.py RUN.csv [RUN2.csv ...]
Only the standard library is used.
"""
import csv
import math
import sys
from collections import defaultdict

SHAPES = ["fist", "three_curl", "index_curl", "pointing", "thumbs_up", "thumb_side",
          "pinch_index", "pinch_middle", "palm_up", "palm_down", "palm_head"]
EXPECT = {  # step id prefix -> expected shape (runs before steps.txt had the column)
    "index_pinch": "pinch_index", "middle_pinch": "pinch_middle", "fist_forward": "fist", "fist_L": "fist",
    "fist_R": "fist", "palm_up": "palm_up", "palm_down": "palm_down", "palm_head": "palm_head",
    "three_curl": "three_curl", "index_curl": "index_curl", "pointing": "pointing", "thumbs_up": "thumbs_up",
    "thumb_side": "thumb_side", "drag_": "fist",
}


def pct(xs, p):
    if not xs:
        return float("nan")
    xs = sorted(xs)
    k = (len(xs) - 1) * p / 100.0
    f, c = math.floor(k), math.ceil(k)
    return xs[f] if f == c else xs[f] + (xs[c] - xs[f]) * (k - f)


def mean(xs):
    return sum(xs) / len(xs) if xs else float("nan")


def fmt(x, d=2):
    return "  -  " if x != x else f"{x:.{d}f}"


def expected_shape(step_id):
    for k, v in EXPECT.items():
        if step_id.startswith(k):
            return v
    return None


def load(paths):
    rows = []
    for path in paths:
        with open(path, newline="") as f:
            first = f.readline()
            if not first.startswith("#"):
                f.seek(0)
            for r in csv.DictReader(f):
                r["_file"] = path
                rows.append(r)
    return rows


def norm(r):
    """Common fields across file versions."""
    phase = r["phase"]
    if phase == "hold":
        phase = "rec"
    sid = r["step_id"]
    if "prompted" in r:
        prompted = r["prompted"] == "1"
    else:
        prompted = not (sid.endswith("_L") or sid.endswith("_R")) or sid.endswith("_" + r["hand"])
        if sid.startswith("drag_"):
            prompted = r["hand"] == "L"
    return dict(file=r["_file"], step=sid, attempt=int(r.get("attempt", 1) or 1), phase=phase, hand=r["hand"],
                prompted=prompted, tracked=r["tracked"] == "1", t=int(r["t_ms"]),
                shapes=int(r["shapes"] or 0), micro=r.get("micro", ""), raw=r)


def f(r, k):
    try:
        return float(r["raw"][k])
    except (KeyError, ValueError):
        return float("nan")


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    rows = [norm(r) for r in load(sys.argv[1:])]
    rec = [r for r in rows if r["phase"] == "rec"]
    if not rec:
        print("no recording-phase rows in", ", ".join(sys.argv[1:]))
        return
    # last attempt per (file, step)
    last = {}
    for r in rec:
        key = (r["file"], r["step"])
        last[key] = max(last.get(key, 0), r["attempt"])
    rec = [r for r in rec if r["attempt"] == last[(r["file"], r["step"])]]
    order = []
    by_step = defaultdict(list)
    for r in rec:
        if r["step"] not in by_step:
            order.append(r["step"])
        by_step[r["step"]].append(r)

    print("Per step (last attempt, recording phase, prompted hand):")
    print(f"{'step':24} {'hand':4} {'frames':>6} {'tracked':>7} {'expect':>14} {'fired':>6}  "
          f"{'pinch_i':>7} {'pinch_m':>7} {'curl i/m/r/l':>19} {'palm_up':>7} {'p_head':>6}  events")
    for sid in order:
        for hand in "LR":
            hr = [r for r in by_step[sid] if r["hand"] == hand and r["prompted"]]
            if not hr:
                continue
            tr = [r for r in hr if r["tracked"]]
            ex = expected_shape(sid)
            fired = mean([1.0 if r["shapes"] & (1 << SHAPES.index(ex)) else 0.0 for r in tr]) if ex and tr else float("nan")
            curls = "/".join(fmt(mean([f(r, k) for r in tr])) for k in ("curl_i", "curl_m", "curl_r", "curl_l"))
            ev = events(hr)
            print(f"{sid:24} {hand:4} {len(hr):6d} {len(tr) / len(hr):7.2f} {ex or '-':>14} {fmt(fired):>6}  "
                  f"{fmt(mean([f(r, 'pinch_i') for r in tr])):>7} {fmt(mean([f(r, 'pinch_m') for r in tr])):>7} "
                  f"{curls:>19} {fmt(mean([f(r, 'palm_up_dot') for r in tr])):>7} "
                  f"{fmt(mean([f(r, 'palm_head_dot') for r in tr])):>6}  {ev}")
            if sid.startswith("drag_") and tr:
                d = drag(tr)
                print(f"{'':24}      drag: right {d[0] * 100:+.1f} up {d[1] * 100:+.1f} fwd {d[2] * 100:+.1f} cm "
                      f"(final - first tracked frame)")

    print()
    print("Suggested thresholds (positive = asked for, negative = other held steps; tracked frames only):")
    hold_steps = [s for s in order if not s.startswith(("quick_", "fist_open", "micro_", "drag_"))]

    def frames(cond_step, key, prompted_only=True):
        out = []
        for sid in hold_steps:
            if not cond_step(sid):
                continue
            for r in by_step[sid]:
                if r["tracked"] and (r["prompted"] or not prompted_only):
                    out.append(f(r, key))
        return [x for x in out if x == x]

    def split(name, pos_pred, key, higher=True, unit=""):
        pos = frames(pos_pred, key)
        neg = frames(lambda s: not pos_pred(s), key)
        if not pos or not neg:
            print(f"  {name:34} not enough data (positive {len(pos)}, negative {len(neg)} frames)")
            return
        if higher:
            p_lo, n_hi = pct(pos, 10), pct(neg, 99)
            gap = p_lo - n_hi
            on = (p_lo + n_hi) / 2 if gap > 0 else p_lo
            off = n_hi + gap * 0.25 if gap > 0 else n_hi
            verdict = "separable" if gap > 0 else "OVERLAP"
            print(f"  {name:34} on > {on:.3f}{unit}  off < {off:.3f}{unit}   [{verdict}: positive p10 {p_lo:.3f}, "
                  f"negative p99 {n_hi:.3f}; {len(pos)}/{len(neg)} frames]")
        else:
            p_hi, n_lo = pct(pos, 90), pct(neg, 1)
            gap = n_lo - p_hi
            on = (p_hi + n_lo) / 2 if gap > 0 else p_hi
            off = n_lo - gap * 0.25 if gap > 0 else n_lo
            verdict = "separable" if gap > 0 else "OVERLAP"
            print(f"  {name:34} on < {on:.3f}{unit}  off > {off:.3f}{unit}   [{verdict}: positive p90 {p_hi:.3f}, "
                  f"negative p1 {n_lo:.3f}; {len(pos)}/{len(neg)} frames]")

    split("index pinch strength", lambda s: s.startswith("index_pinch"), "pinch_i")
    split("middle pinch strength", lambda s: s.startswith("middle_pinch"), "pinch_m")
    split("thumb-index tip distance", lambda s: s.startswith("index_pinch"), "tip_ti_m", higher=False, unit=" m")
    split("thumb-middle tip distance", lambda s: s.startswith("middle_pinch"), "tip_tm_m", higher=False, unit=" m")
    for k, fn in (("curl_i", "index"), ("curl_m", "middle"), ("curl_r", "ring"), ("curl_l", "little")):
        split(f"{fn} curl, fist vs relaxed/open", lambda s: s.startswith(("fist", "thumbs_up")), k)
    split("index curl, index_curl step", lambda s: s.startswith("index_curl"), "curl_i")
    split("palm up dot", lambda s: s.startswith("palm_up"), "palm_up_dot")
    split("palm down (-palm up dot)", lambda s: s.startswith("palm_down"), "palm_up_dot", higher=False)
    split("palm to head dot", lambda s: s.startswith("palm_head"), "palm_head_dot")
    split("thumb to index side", lambda s: s.startswith("thumb_side"), "thumb_side_m", higher=False, unit=" m")

    # quick pinches: durations of the system pinch flag (shape bit) per press
    for which, bit, sid_prefix in (("index", 6, "quick_index"), ("middle", 7, "quick_middle")):
        durs = []
        for sid in order:
            if not sid.startswith(sid_prefix):
                continue
            for hand in "LR":
                hr = sorted([r for r in by_step[sid] if r["hand"] == hand and r["prompted"]], key=lambda r: r["t"])
                start = None
                for r in hr:
                    on = r["tracked"] and (r["shapes"] >> bit) & 1
                    if on and start is None:
                        start = r["t"]
                    elif not on and start is not None:
                        durs.append(r["t"] - start)
                        start = None
        if durs:
            print(f"  quick {which} pinch: {len(durs)} presses, duration median {pct(durs, 50):.0f} ms, "
                  f"p90 {pct(durs, 90):.0f} ms, max {max(durs):.0f} ms -> quick_pinch_ms ~ "
                  f"{max(150, round(pct(durs, 95) * 1.2 / 10) * 10):.0f}")
        else:
            print(f"  quick {which} pinch: no data")
    for sid in order:
        if sid.startswith("fist_open"):
            for hand in "LR":
                hr = [r for r in by_step[sid] if r["hand"] == hand and r["prompted"]]
                if hr:
                    print(f"  {sid}: {events(hr)}  (pinch edges here are spurious pinches while making a fist)")
    drags = [(sid, drag([r for r in by_step[sid] if r["prompted"] and r["tracked"]])) for sid in order
             if sid.startswith("drag_")]
    if drags:
        lens = [math.sqrt(sum(c * c for c in d)) for _, d in drags if d]
        if lens:
            print(f"  drags: final distance median {pct(lens, 50) * 100:.1f} cm, min {min(lens) * 100:.1f} cm -> "
                  f"disc_drag_cm ~ {max(1.5, min(lens) * 100 * 0.5):.1f}")


def events(hr):
    """Edges of the system pinch flags / fist shape and microgestures in a step."""
    hr = sorted(hr, key=lambda r: r["t"])
    counts = defaultdict(int)
    prev = 0
    for r in hr:
        s = r["shapes"] if r["tracked"] else 0
        for name, bit in (("pinch_i", 6), ("pinch_m", 7), ("fist", 0)):
            if (s >> bit) & 1 and not (prev >> bit) & 1:
                counts[name] += 1
        prev = s
        if r["micro"]:
            counts["micro_" + r["micro"]] += 1
    return " ".join(f"{k} {v}" for k, v in sorted(counts.items())) or "-"


def drag(tr):
    if not tr:
        return None
    tr = sorted(tr, key=lambda r: r["t"])
    a, b = tr[0], tr[-1]
    return [f(b, k) - f(a, k) for k in ("pos_right_m", "pos_up_m", "pos_fwd_m")]


if __name__ == "__main__":
    main()
