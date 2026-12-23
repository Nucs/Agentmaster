"""Aggregate the CALLER chains of one function in an etlprof folded-stacks file (root;...;leaf count per line).

For every stack holding a frame that contains NEEDLE, the DEPTH frames above its innermost occurrence (callers, nearest
first) are joined and summed by count; prints the heaviest chains.
Usage: callers.py <folded.txt> <needle> [depth] [rows]
"""
import sys
from collections import Counter


def main():
    """Read the folded file and print the caller chains of the needle, heaviest first."""
    path, needle = sys.argv[1], sys.argv[2]
    depth = int(sys.argv[3]) if len(sys.argv) > 3 else 4
    rows = int(sys.argv[4]) if len(sys.argv) > 4 else 25
    chains = Counter()
    total = 0
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            stack, _, count = line.rstrip("\n").rpartition(" ")
            frames = stack.split(";")
            at = max((i for i, fr in enumerate(frames) if needle in fr), default=-1)
            if at < 0:
                continue
            n = int(count)
            total += n
            callers = [fr.split("!", 1)[-1][:60] for fr in reversed(frames[max(0, at - depth):at])]
            chains["  <  ".join(callers)] += n
    print(f"{needle}: {total} ms in stacks")
    for chain, n in chains.most_common(rows):
        print(f"{n:8} ms  {chain}")


main()
