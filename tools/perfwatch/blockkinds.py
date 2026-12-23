"""blockkinds.py - what the vftable-less heap blocks of one size are: text, pointer structures, or numbers.

Why: 730 MB of production's 1.6 GB live heap is in blocks without a known vftable, mostly tiny (32 / 48 / 64 B).
A census by class cannot see them; their CONTENT can: a block of UTF-16 text is a string's buffer (std::wstring
past its small-string buffer, an HSTRING, a path), a block of heap pointers is a node of some structure (a list
or tree node, a XAML property entry, an event-handler list), mostly-zero or small-integer blocks are counters or
flags. Sampling a few thousand blocks per size gives the mix, and the most common decoded texts show WHICH
strings fill the heap (session ids, paths, titles, tooltip texts ...).

Usage: python -I blockkinds.py <dump> <blocks.tsv from segheap.py> <segheap.py path> [--sizes 32,48,64,80,128]
                               [--per-size 3000]
Read-only: it maps the dump file; nothing touches the live process.
"""

import argparse
import collections
import importlib.util
import random
import re
import struct


def load_segheap(path):
    """Import tools/leakhunt/segheap.py by path (its Dump class reads memory out of a minidump by address).

    Args:
        path: segheap.py's path.

    Returns:
        The loaded module.

    Raises:
        OSError / SyntaxError: the file cannot be read or loaded.
    """
    spec = importlib.util.spec_from_file_location("segheap", path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def classify(data, heap_lo, heap_hi):
    """Label one block's bytes.

    Args:
        data: the block's bytes.
        heap_lo / heap_hi: the address range that counts as "a heap pointer".

    Returns:
        (label, text or None) - label in utf16-text / pointers / mixed / zeros / numbers.
    """
    if not data:
        return "unreadable", None
    # UTF-16 text: printable BMP code units, at least 4 of them before a NUL or the end.
    units = struct.unpack("<%dH" % (len(data) // 2), data[: len(data) // 2 * 2])
    n = 0
    for u in units:
        if u == 0:
            break
        if 0x20 <= u < 0xD800 or u in (9, 10, 13):
            n += 1
        else:
            n = -1
            break
    if n >= 4:
        text = data[: n * 2].decode("utf-16-le", "replace")
        return "utf16-text", text
    # Narrow text (UTF-8 / ASCII): the JSON and log strings of the engine.
    m = re.match(rb"[\x20-\x7e\t\r\n]{8,}", data)
    if m:
        return "ascii-text", m.group(0).decode("ascii", "replace")
    qwords = struct.unpack("<%dQ" % (len(data) // 8), data[: len(data) // 8 * 8])
    ptrs = sum(1 for q in qwords if heap_lo <= q < heap_hi or 0x7FF000000000 <= q < 0x7FFFFFFFFFFF)
    zeros = sum(1 for q in qwords if q == 0)
    if ptrs >= max(1, len(qwords) // 2):
        return "pointers", None
    if zeros == len(qwords):
        return "zeros", None
    if ptrs:
        return "mixed", None
    return "numbers", None


def main():
    """Sample blocks per size and print the mix and the most common texts."""
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("dump")
    ap.add_argument("blocks")
    ap.add_argument("segheap")
    ap.add_argument("--sizes", default="32,48,64,80,96,128,16384,23968")
    ap.add_argument("--per-size", type=int, default=3000)
    a = ap.parse_args()
    sizes = {int(s) for s in a.sizes.split(",")}
    sh = load_segheap(a.segheap)
    dump = sh.Dump(a.dump)
    # Reservoir-sample each size's blocks in one pass over the 15M-line list.
    res = {s: [] for s in sizes}
    seen = collections.Counter()
    rng = random.Random(7)
    lo, hi = 1 << 62, 0
    with open(a.blocks, encoding="ascii") as f:
        for line in f:
            p = line.split("\t")
            size = int(p[1])
            addr = int(p[0], 16)
            lo = min(lo, addr)
            hi = max(hi, addr)
            if size not in sizes:
                continue
            seen[size] += 1
            r = res[size]
            if len(r) < a.per_size:
                r.append(addr)
            else:
                j = rng.randrange(seen[size])
                if j < a.per_size:
                    r[j] = addr
    for size in sorted(sizes):
        kinds = collections.Counter()
        texts = collections.Counter()
        for addr in res[size]:
            label, text = classify(dump.read(addr, min(size, 256)), lo, hi + (1 << 32))
            kinds[label] += 1
            if text:
                # Normalise ids and numbers so the same KIND of string groups together.
                t = re.sub(r"[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}", "<guid>", text)
                t = re.sub(r"\d+", "#", t)[:70]
                texts[t] += 1
        tot = sum(kinds.values()) or 1
        print(f"\n== {size} B blocks: {seen[size]:,} live (sampled {tot}): " +
              ", ".join(f"{k} {v * 100 // tot}%" for k, v in kinds.most_common()))
        for t, c in texts.most_common(12):
            print(f"     {c:5d}  {t!r}")


if __name__ == "__main__":
    main()
