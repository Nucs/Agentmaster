"""walrate.py - how much a live SQLite database in WAL mode writes, measured from its -wal file alone, read-only.

Why: the stores Agentmaster keeps in SQLite (the fleet store sessions.db, the Telegram bot's messaging\\telegram\\state.db)
exist to make a save write only what changed. Whether a build lives up to that is a number - KB per minute at rest - and the
app holds the database open with a lock that makes every other connection read-only, so the measurement must not open the
database at all. Reading the -wal file with shared access touches nothing the app owns. First used on 2026-12-04 for
pressure point 7 (doc/agentmaster/PRESSURE_POINTS.md, MESSAGING.md section 21.64): state.db wrote 18 KB a minute where
state.json had been rewritten whole (1.12 MB) every ~11 s.

How: a WAL file is a 32-byte header (magic, version, page size, checkpoint sequence, salt-1, salt-2, two checksums) followed
by frames, each a 24-byte header (page number, the database's size after the commit - non-zero only on a transaction's last
frame -, salt-1, salt-2, two checksums) plus one page. Frames of the current cycle carry the header's salts; a checkpoint
that restarts the log changes the salts, and the next frames overwrite the file from its start (its SIZE never says how
much was written). So the frames written since the cycle began are the leading run whose salts match the header. Sampling
that count over time, and adding the finished cycle's last count whenever the salts change, gives the frames (pages) and
the commits (transactions) written.

Limits: frames written between the last sample and a log restart are not seen, so a run with restarts reports a floor
(the summary counts the restarts); the checksums are not verified (a torn last frame would be counted).

Usage: python -I tools/perfwatch/walrate.py <path to the -wal file> [seconds=180] [interval=5]
Prints one line per sample and a SUMMARY line (KB a minute, GB a day, commits a minute). Exits 0 after a measurement, 1 when
the file is missing at the start or is not a WAL file.
"""

import os
import struct
import sys
import time

# The two magic numbers of a WAL header: the frame checksums' big- and little-endian variants. Anything else is not a WAL.
WAL_MAGICS = (0x377F0682, 0x377F0683)
WAL_HEADER_BYTES = 32
FRAME_HEADER_BYTES = 24


def read_cycle(path):
    """Read the -wal file's current cycle.

    Args:
        path: the -wal file.

    Returns:
        A tuple (salts, page_size, frames, commits, mtime): the header's (salt-1, salt-2), the page size in bytes, how many
        frames of the current cycle the file holds, how many of those end a transaction, and the file's write time (epoch
        seconds). None when the file is shorter than a header or its magic is not a WAL's.

    Raises:
        OSError: the file cannot be opened or read (missing, or locked without read sharing).
    """
    with open(path, "rb") as f:
        data = f.read()
    mtime = os.stat(path).st_mtime
    if len(data) < WAL_HEADER_BYTES:
        return None
    magic, _version, page_size, _ckpt, salt1, salt2 = struct.unpack(">IIIIII", data[:24])
    if magic not in WAL_MAGICS:
        return None
    frames = 0
    commits = 0
    offset = WAL_HEADER_BYTES
    frame_size = FRAME_HEADER_BYTES + page_size
    while offset + frame_size <= len(data):
        _pgno, commit_size, s1, s2 = struct.unpack(">IIII", data[offset:offset + 16])
        # A frame of an older cycle (other salts) ends the current one: the log was restarted and only partly rewritten.
        if (s1, s2) != (salt1, salt2):
            break
        frames += 1
        if commit_size != 0:
            commits += 1
        offset += frame_size
    return (salt1, salt2), page_size, frames, commits, mtime


def main():
    """Sample the WAL for the given time and print the write rate.

    Returns:
        The process exit code: 0 after a measurement, 1 when the file is not a WAL file at the start.

    Raises:
        OSError: the file cannot be read at the start (a sample that fails later is skipped instead).
        ValueError: a seconds or interval argument that is not a number.
    """
    path = sys.argv[1]
    seconds = float(sys.argv[2]) if len(sys.argv) > 2 else 180.0
    interval = float(sys.argv[3]) if len(sys.argv) > 3 else 5.0
    first = read_cycle(path)
    if first is None:
        print("not a WAL file (or shorter than its header):", path, flush=True)
        return 1
    salts, page_size, base_frames, base_commits, _ = first
    # Written during the measurement = the current cycle's growth + every finished cycle's last count; the frames already
    # in the cycle at the start were written before it, so they start the tally negative.
    done_frames = -base_frames
    done_commits = -base_commits
    last_frames, last_commits = base_frames, base_commits
    restarts = 0
    start = time.time()
    # flush=True on every line: redirected to a file, stdout is block-buffered and nothing would show until the end.
    print(f"page size {page_size} B; cycle at start: {base_frames} frames, {base_commits} commits", flush=True)
    while time.time() - start < seconds:
        time.sleep(interval)
        try:
            cur = read_cycle(path)
        except OSError:
            # A sample the app's own rename or checkpoint raced: skip it, the next one counts the same frames.
            continue
        if cur is None:
            continue
        cur_salts, _, frames, commits, mtime = cur
        if cur_salts != salts:
            # A checkpoint restarted the log: the old cycle ended at its last seen count.
            done_frames += last_frames
            done_commits += last_commits
            restarts += 1
            salts = cur_salts
            last_frames, last_commits = 0, 0
        last_frames, last_commits = frames, commits
        elapsed = time.time() - start
        print(f"{time.strftime('%H:%M:%S')} +{elapsed:5.0f}s frames {done_frames + last_frames:6d} commits {done_commits + last_commits:5d}"
              f" restarts {restarts} wal-mtime {time.strftime('%H:%M:%S', time.localtime(mtime))}", flush=True)
    elapsed = time.time() - start
    total_frames = done_frames + last_frames
    total_commits = done_commits + last_commits
    written_kb = total_frames * (page_size + FRAME_HEADER_BYTES) / 1024.0
    per_min_kb = written_kb / (elapsed / 60.0)
    print(f"SUMMARY {elapsed:.0f}s: {total_frames} frames ({written_kb:.0f} KB), {total_commits} commits, {restarts} log restarts;"
          f" {per_min_kb:.0f} KB/min = {per_min_kb * 1440 / 1024 / 1024:.2f} GB/day; {total_commits / (elapsed / 60.0):.1f} commits/min",
          flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
