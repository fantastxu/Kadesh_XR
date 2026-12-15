#!/usr/bin/env python3
"""Summarize Claude Code session time and token usage for the dev log.

Usage: scripts/session-stats.py [--date YYYY-MM-DD] [--session ID]
  --date     only count events on this local date (default: all)
  --session  session ID (default: every session in this project with events on --date,
             or the most recent session when --date is omitted)
"""
import argparse
import collections
import datetime as dt
import json
import pathlib
import re
import sys

IDLE_GAP = dt.timedelta(minutes=5)

ROOT = pathlib.Path(__file__).resolve().parent.parent
PROJECT_DIR = pathlib.Path.home() / ".claude" / "projects" / re.sub(r"[^A-Za-z0-9]", "-", str(ROOT))


def parse_ts(s):
    return dt.datetime.fromisoformat(s.replace("Z", "+00:00")).astimezone()


def load(path, date):
    """Return (timestamps, {message_id: (model, usage)}) for one transcript file."""
    stamps, usage = [], {}
    for line in path.open():
        try:
            rec = json.loads(line)
        except json.JSONDecodeError:
            continue
        ts = rec.get("timestamp")
        if not ts:
            continue
        t = parse_ts(ts)
        if date and t.date() != date:
            continue
        stamps.append(t)
        msg = rec.get("message") or {}
        if rec.get("type") == "assistant" and msg.get("usage") and msg.get("id"):
            # One response is split across several lines sharing an id; keep one copy.
            usage[msg["id"]] = (msg.get("model", "?"), msg["usage"])
    return sorted(stamps), usage


# Optional, local only (gitignored): one regex per line; subagent labels that match are
# shown as PRIVATE_LABEL in the public dev log.
PRIVATE_LABELS_FILE = ROOT / "scripts" / "session-stats.private"
PRIVATE_LABEL = "private task"


def private_patterns():
    try:
        lines = PRIVATE_LABELS_FILE.read_text().splitlines()
    except OSError:
        return []
    return [re.compile(l.strip(), re.I) for l in lines if l.strip() and not l.lstrip().startswith("#")]


def clean_label(text, limit=60):
    """One short line, safe inside a markdown table cell."""
    text = " ".join(str(text).split()).replace("|", "/").replace("`", "'")
    if any(p.search(text) for p in private_patterns()):
        return PRIVATE_LABEL
    return text if len(text) <= limit else text[:limit - 1].rstrip() + "…"


def spawn_descriptions(main_path):
    """{agentId: description} from the Agent tool results in the parent transcript."""
    out = {}
    for line in main_path.open():
        if '"agentId"' not in line:
            continue
        try:
            res = json.loads(line).get("toolUseResult")
        except json.JSONDecodeError:
            continue
        if isinstance(res, dict) and res.get("agentId") and res.get("description"):
            out.setdefault(res["agentId"], res["description"])
    return out


def agent_label(path, spawned):
    """What a subagent was for: its Agent call's description, else its prompt's first line."""
    meta = path.with_suffix(".meta.json")
    try:
        desc = json.loads(meta.read_text()).get("description")
    except (OSError, json.JSONDecodeError):
        desc = None
    desc = desc or spawned.get(path.stem.removeprefix("agent-"))
    if desc:
        return clean_label(desc)
    for line in path.open():
        try:
            rec = json.loads(line)
        except json.JSONDecodeError:
            continue
        if rec.get("type") != "user":
            continue
        content = (rec.get("message") or {}).get("content")
        if isinstance(content, list):
            content = next((b.get("text") for b in content if isinstance(b, dict) and b.get("type") == "text"), None)
        if isinstance(content, str) and content.strip():
            return clean_label(content.strip().splitlines()[0])
        break
    return ""


def durations(stamps):
    if not stamps:
        return dt.timedelta(), dt.timedelta()
    active = sum((b - a for a, b in zip(stamps, stamps[1:]) if b - a <= IDLE_GAP), dt.timedelta())
    return stamps[-1] - stamps[0], active


def tally(usage):
    by_model = collections.defaultdict(collections.Counter)
    for model, u in usage.values():
        c = by_model[model]
        c["input"] += u.get("input_tokens", 0)
        c["cache_write"] += u.get("cache_creation_input_tokens", 0)
        c["cache_read"] += u.get("cache_read_input_tokens", 0)
        c["output"] += u.get("output_tokens", 0)
        c["requests"] += 1
    return by_model


def fmt_td(td):
    m = int(td.total_seconds() // 60)
    return f"{m // 60}h{m % 60:02d}m"


def fmt_n(n):
    return f"{n / 1e6:.2f}M" if n >= 1e6 else f"{n / 1e3:.1f}K" if n >= 1e3 else str(n)


def row(label, c):
    total_in = c["input"] + c["cache_write"] + c["cache_read"]
    return (f"| {label} | {c['requests']} | {fmt_n(total_in)} | {fmt_n(c['input'])} | "
            f"{fmt_n(c['cache_write'])} | {fmt_n(c['cache_read'])} | {fmt_n(c['output'])} |")


def report(session_id, date):
    main_path = PROJECT_DIR / f"{session_id}.jsonl"
    stamps, usage = load(main_path, date)
    if not stamps:
        return None
    wall, active = durations(stamps)
    lines = [f"**Session `{session_id[:8]}`**: {stamps[0]:%H:%M} – {stamps[-1]:%H:%M}, "
             f"wall clock {fmt_td(wall)}, active {fmt_td(active)} "
             f"(gaps over {int(IDLE_GAP.total_seconds() // 60)} minutes not counted)",
             "",
             "| Scope | Requests | Total input | Uncached input | Cache write | Cache read | Output |",
             "|---|---|---|---|---|---|---|"]
    grand = collections.Counter()
    for model, c in sorted(tally(usage).items()):
        lines.append(row(f"Main session · {model}", c))
        grand.update(c)

    agents = []
    sub_dir = PROJECT_DIR / session_id / "subagents"
    spawned = None
    for p in sorted(sub_dir.glob("*.jsonl")) if sub_dir.is_dir() else []:
        s_stamps, s_usage = load(p, date)
        if not s_stamps:
            continue
        if spawned is None:
            spawned = spawn_descriptions(main_path)
        s_wall, _ = durations(s_stamps)
        label = agent_label(p, spawned)
        short = p.stem.removeprefix("agent-")[:8]
        tag = f" ({label})" if label else ""
        name = short + tag
        agents.append((f"`{short}`{tag}", s_stamps[0], s_wall))
        for model, c in sorted(tally(s_usage).items()):
            lines.append(row(f"Subagent {name} · {model}", c))
            grand.update(c)
    lines.append(row("**Total**", grand))
    lines.append("")
    if agents:
        noun = "subagent" if len(agents) == 1 else "subagents"
        lines.append(f"{len(agents)} {noun}: " + "; ".join(
            f"{name} from {start:%H:%M}, took {fmt_td(wall)}" for name, start, wall in agents))
    else:
        lines.append("Subagents: none")
    return "\n".join(lines)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--date", type=dt.date.fromisoformat)
    ap.add_argument("--session")
    args = ap.parse_args()

    if args.session:
        sessions = [args.session]
    else:
        files = sorted(PROJECT_DIR.glob("*.jsonl"), key=lambda p: p.stat().st_mtime)
        sessions = [p.stem for p in files] if args.date else [p.stem for p in files[-1:]]
    out = [r for r in (report(s, args.date) for s in sessions) if r]
    if not out:
        sys.exit(f"no session events found in {PROJECT_DIR}" + (f" on {args.date}" if args.date else ""))
    print("\n\n".join(out))


if __name__ == "__main__":
    main()
