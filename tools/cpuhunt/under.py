"""under.py - what runs UNDER a given frame in a stacksnap .timeline: an inclusive histogram of the frames below it.

Why: tlan.py names the entry of each busy sample ("XAML input/event routing", "_ApplyTabThemeColorsChunk"); this says
where the time goes inside it, so a fix aims at the real cost. On 2026-12-04 it showed that re-applying the tab colors
spent 69 % of its time in XAML's event table destroying brushes (CEventManager::RemoveObject), and that input routing
spent 86 % in the SendMessage each raised pointer event costs (doc/agentmaster/UI_THREAD.md section 20).

Usage: python -I under.py <timeline> <regex of the anchor frame> [--top 60] [--leaf]
  --leaf  also prints the exclusive leaf histogram of the matching samples.
Only busy samples (C/K) whose stack holds a frame matching the anchor are counted; each frame is counted once per
sample, from the first matching frame down to the leaf. ⚠ A coroutine body's frame ends in "$_ResumeCoro$1": anchor it
with "Name.?_ResumeCoro" (the "$" is a regex character).
"""

import re
import sys
from collections import Counter


def main():
    """Print the histograms.

    Returns:
        0.

    Raises:
        OSError: the timeline cannot be read.
        re.error: the anchor is not a valid regular expression.
        ValueError: a --top value that is not a number.
    """
    args = sys.argv[1:]
    top = 60
    leaf = False
    if "--top" in args:
        i = args.index("--top")
        top = int(args[i + 1])
        del args[i:i + 2]
    if "--leaf" in args:
        leaf = True
        args.remove("--leaf")
    path, anchor = args[0], re.compile(args[1])
    inc = Counter()
    leaves = Counter()
    n = 0
    with open(path, encoding="utf-8-sig") as f:
        for line in f:
            parts = line.rstrip("\n").split("\t", 2)
            if len(parts) < 3 or parts[1] not in ("C", "K"):
                continue
            frames = parts[2].split(";")
            idx = next((i for i, fr in enumerate(frames) if anchor.search(fr)), None)
            if idx is None:
                continue
            n += 1
            seen = set()
            for fr in frames[idx:]:
                key = fr[:150]
                if key not in seen:  # a recursive frame counts once per sample, so a share never passes 100 %
                    seen.add(key)
                    inc[key] += 1
            leaves[frames[-1][:150]] += 1
    print(f"samples under /{anchor.pattern}/: {n}")
    for fr, c in inc.most_common(top):
        print(f"  {c:6d}  {c / max(1, n) * 100:5.1f} %  {fr}")
    if leaf:
        print("\nleaves:")
        for fr, c in leaves.most_common(30):
            print(f"  {c:6d}  {c / max(1, n) * 100:5.1f} %  {fr}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
