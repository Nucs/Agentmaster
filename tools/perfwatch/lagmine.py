"""lagmine.py - attribute a profile's historical UI waits (hooks.log [ui-latency] lines) to what the log says ran then.

Why: the in-app latency monitor writes "[ui-latency] UI thread N kept input waiting X ms (answered just now)" for every
wait of 1 s or more, and a per-minute line listing every wait of 100 ms or more with its offset (UI_THREAD.md section
19). The log does not say WHAT held the thread; the lines logged during the wait often do (a [nav] action, a Manager
rebuild, a restore, a bind). This reads hooks.log once and, for every wait, collects the tags and [nav] verbs of the
lines stamped inside it (from 0.3 s before its start). On 2026-12-04 it found that three quarters of production's 1 s+
waits had NOTHING logged around them - the reason to sample stacks (tools/cpuhunt/tlan.py) rather than read logs.

hooks.log has no dates: a run starts at each "[ui-latency] monitor armed" line, and a day changes where the clock goes
back by more than an hour inside a run. Times are compared only within a day of a run.

Usage: python -I lagmine.py <hooks.log> <out.tsv>
Prints a summary per cause signature (count, total and longest wait), for the 1 s+ waits and the 100 ms+ ones, and
writes one row per wait (run, day, end time, ms, kind, signature, the first lines logged inside it) to out.tsv.
"""

import re
import sys
from collections import Counter, defaultdict, deque

STAMP = re.compile(rb"^\[(\d\d):(\d\d):(\d\d)\.(\d\d\d)\] (\[[^\]]+\])?(.*)$")
KEPT = re.compile(rb"kept input waiting (\d+) ms")
MINUTE = re.compile(rb"the last 60 s: input waited .*?each wait in ms @ seconds before this line: ([0-9@. ]+);")
NAV = re.compile(rb"\[nav\] ([a-zA-Z][a-zA-Z0-9_-]*(?: [a-zA-Z][a-zA-Z0-9_-]*)?)")


def secs(m):
    """The stamp's time of day in seconds.

    Args:
        m: a STAMP match.

    Returns:
        Seconds since midnight as a float.
    """
    return int(m.group(1)) * 3600 + int(m.group(2)) * 60 + int(m.group(3)) + int(m.group(4)) / 1000.0


def signature(tags, navs):
    """A short cause signature for one wait.

    Args:
        tags: a Counter of the tags logged inside the wait.
        navs: the [nav] verbs logged inside it.

    Returns:
        "nav: <verbs>" when the user acted, else "tags: <commonest tags>", else "(nothing logged)".
    """
    if navs:
        return "nav: " + ", ".join(sorted(set(navs))[:3])
    top = [k for k, _ in tags.most_common(4) if k != "[ui-latency]"]
    return "tags: " + ", ".join(top[:3]) if top else "(nothing logged)"


def main():
    """Scan the log, print the attribution and write the per-wait rows.

    Returns:
        0.

    Raises:
        OSError: the log cannot be read or the output written.
    """
    path, out_path = sys.argv[1], sys.argv[2]
    recent = deque()  # the last ~40 s of (time, tag, nav verb, text head) of the current day: a wait looks back into it
    run = 0
    day = 0
    last_t = None
    waits = []  # (run, day, end, ms, kind, tags, navs, lines)
    with open(path, "rb") as f:
        for raw in f:
            m = STAMP.match(raw.rstrip(b"\r\n"))
            if not m:
                continue
            t = secs(m)
            tag = (m.group(5) or b"").decode("ascii", "replace")
            rest = m.group(6)
            if b"[ui-latency] monitor armed" in raw:
                run += 1
                day = 0
                recent.clear()
            elif last_t is not None and t < last_t - 3600:
                day += 1
                recent.clear()
            last_t = t
            if tag == "[ui-latency]":
                spans = []
                k = KEPT.search(rest)
                if k:
                    ms = int(k.group(1))
                    spans.append((t - ms / 1000.0, t, ms, "1s+"))
                else:
                    mm = MINUTE.search(rest)
                    if mm:
                        for item in mm.group(1).split():
                            try:
                                w, off = item.split(b"@")
                                ms = int(w)
                                end = t - float(off)
                            except ValueError:
                                continue
                            if ms < 1000:  # a 1 s+ wait has its own line
                                spans.append((end - ms / 1000.0, end, ms, "100ms+"))
                for (start, end, ms, kind) in spans:
                    tags = Counter()
                    navs = []
                    lines = []
                    for (rt, rtag, rnav, rtext) in recent:
                        # A little slack before the start: the line that started the work is often stamped just before.
                        if start - 0.3 <= rt <= end + 0.05:
                            if rtag:
                                tags[rtag] += 1
                            if rnav:
                                navs.append(rnav)
                            if len(lines) < 6:
                                lines.append(rtext)
                    waits.append((run, day, end, ms, kind, tags, navs, lines))
            nav = None
            if tag == "[nav]":
                n = NAV.search(raw)
                if n:
                    nav = n.group(1).decode("ascii", "replace")
            recent.append((t, tag, nav, raw[:160].decode("utf-8", "replace").rstrip()))
            while recent and recent[0][0] < t - 40:
                recent.popleft()

    by = defaultdict(lambda: [0, 0, 0])
    for (run_, day_, end, ms, kind, tags, navs, lines) in waits:
        s = by[(kind, signature(tags, navs))]
        s[0] += 1
        s[1] += ms
        s[2] = max(s[2], ms)
    print(f"runs {run}; waits {len(waits)} ({sum(1 for w in waits if w[4] == '1s+')} of 1 s or more)")
    for kind in ("1s+", "100ms+"):
        rows = sorted(((v[1], v[0], v[2], k[1]) for k, v in by.items() if k[0] == kind), reverse=True)
        print(f"\n== waits {kind}: cause signature, count, total s, longest ms (top 30 by total)")
        for total, n, mx, sig in rows[:30]:
            print(f"  {n:5d}  {total / 1000:8.1f} s  {mx:7d}  {sig[:150]}")
    with open(out_path, "w", encoding="utf-8") as o:
        o.write("run\tday\tend\tms\tkind\tsignature\tlines\n")
        for (run_, day_, end, ms, kind, tags, navs, lines) in waits:
            # The log's own text can hold tabs and lone CRs: flatten them, or a row splits.
            text = " | ".join(lines)[:600].replace("\t", " ").replace("\r", " ").replace("\n", " ")
            o.write(f"{run_}\t{day_}\t{int(end // 3600) % 24:02d}:{int(end % 3600 // 60):02d}:{end % 60:06.3f}\t{ms}\t{kind}\t{signature(tags, navs)}\t{text}\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
