"""around.py - what the UI thread ran around given moments (a user action's log stamp), from a stacksnap .timeline.

Why: hooks.log stamps the user's actions ([nav] tab-focus, a notification card's click, a rename); the timeline has the
UI thread's stacks on the same clock. Listing the busy samples from a little before to a little after each stamp shows
what the action cost and which code ran, with our deepest meaningful frames, plus a one-character-per-sample strip
(# busy, . waiting) of the window.

Usage: python -I around.py <timeline> <HH:MM:SS.mmm>[,<before s>,<after s>] [...]
  default window: 0.3 s before to 2.0 s after each stamp.
"""

import os
import sys
from collections import Counter

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import tlan  # noqa: E402  (the entry attribution is shared, so both reports name a sample the same way)


def ours_path(fold, depth=5):
    """Our meaningful frames of a sample, root to leaf, the first `depth` of them.

    Args:
        fold: "root;...;leaf".
        depth: how many to keep.

    Returns:
        A " > "-joined short path, or "" when the sample has no frame of ours.
    """
    out = [f.split("!", 1)[-1][:70] for f in fold.split(";") if f.startswith(tlan.OURS) and not tlan.GLUE.search(f)]
    return " > ".join(out[:depth])


def main():
    """Print one block per requested moment.

    Returns:
        0.

    Raises:
        OSError: the timeline cannot be read.
        ValueError: a window bound that is not a number.
    """
    samples = tlan.read_samples(sys.argv[1])
    for spec in sys.argv[2:]:
        parts = spec.split(",")
        at = tlan.parse_time(parts[0])
        if at is None:
            print(f"\n=== {parts[0]}: not a HH:MM:SS.mmm stamp")
            continue
        before = float(parts[1]) if len(parts) > 1 else 0.3
        after = float(parts[2]) if len(parts) > 2 else 2.0
        win = [s for s in samples if at - before <= s[0] <= at + after]
        busy = [s for s in win if s[1] in ("C", "K")]
        print(f"\n=== {parts[0]}  window -{before}s..+{after}s: {len(win)} samples, {len(busy)} busy")
        for e, c in Counter(tlan.entry_of(s[2])[0].split("!", 1)[-1][:110] for s in busy).most_common(10):
            print(f"   {c:4d}  {e}")
        print("   our paths:")
        for pth, c in Counter(ours_path(s[2]) for s in busy).most_common(12):
            if pth:
                print(f"   {c:4d}  {pth[:330]}")
        print("   " + "".join("#" if s[1] in ("C", "K") else "." for s in win)[:200])
    return 0


if __name__ == "__main__":
    sys.exit(main())
