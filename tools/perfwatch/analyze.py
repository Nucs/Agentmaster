"""amperf_analyze.py - summarise an amperf_sampler.py JSONL capture into the numbers a pressure-point report needs.

Why: the sampler writes ~400 records an hour of raw counters; the questions are rates and trends - how fast the
GUI burns CPU and on which threads, how fast each tree's commit moves and which roles hold it, how many bytes the
app writes and to which files, how fast the profile's logs grow, how fast the kernel token leak climbs, and how
many processes the sessions spawn. This reads the capture once and prints each of those as a short table.

Every rate is computed on the samples' own UTC clock (record "t"), from the first to the last sample of the window,
so a slow tick or a gap never inflates a rate. Cumulative counters (CPU, I/O) are differenced per process identity
(pid + create time) and a process that appears or disappears mid-window contributes only its own deltas.

Usage:
    python -I amperf_analyze.py <amperf.jsonl> [--exclude-session <claude pid>] [--from HH:MM] [--to HH:MM]
    --exclude-session  a claude.exe pid whose whole subtree (this analysing session, its sampler and its
                       experiments) is left out of the dev instance's numbers.
    --from / --to      local-time window (HH:MM) to restrict the samples to.
"""

import argparse
import collections
import datetime
import json
import statistics
import sys

MB = 1024 * 1024


def ts(s):
    """Parse a record's UTC "t" stamp into an aware datetime (every rate is computed on this clock).

    Args:
        s: the stamp, e.g. "2026-12-03T17:22:15.095Z".

    Returns:
        A timezone-aware datetime.

    Raises:
        ValueError: the stamp is malformed.
    """
    return datetime.datetime.fromisoformat(s.replace("Z", "+00:00"))


def load(path, t_from=None, t_to=None):
    """Read the capture.

    Args:
        path: the JSONL file.
        t_from / t_to: optional "HH:MM" local-time bounds (inclusive) on the "lt" stamp.

    Returns:
        dict kind -> list of records, plus "proc" identities and "thread" descriptions.
    """
    recs = collections.defaultdict(list)
    with open(path, encoding="utf-8") as f:
        for line in f:
            try:
                d = json.loads(line)
            except ValueError:
                continue  # the line being written while we read
            lt = d.get("lt", "")[:5]
            if d["k"] in ("fast", "files", "slow", "folders", "claude", "birth"):
                if t_from and lt < t_from:
                    continue
                if t_to and lt > t_to:
                    continue
            recs[d["k"]].append(d)
    return recs


def subtree_pids(recs, root_pid):
    """Every pid announced (proc records) whose parent chain reaches root_pid.

    Args:
        recs: the loaded capture.
        root_pid: the excluded session's claude.exe pid.

    Returns:
        set of pids (root included).
    """
    parent = {}
    for p in recs["proc"]:
        parent[p["pid"]] = p["ppid"]
    for b in recs["birth"]:
        parent.setdefault(b["pid"], b["ppid"])
    out = {root_pid}
    changed = True
    while changed:
        changed = False
        for pid, pp in parent.items():
            if pid not in out and pp in out:
                out.add(pid)
                changed = True
    return out


def fmt_mb(x):
    """Format a megabyte figure with thousands separators and one decimal.

    Args:
        x: the value in MB.

    Returns:
        The formatted string.
    """
    return f"{x:,.1f}"


def section(title):
    """Print a section header line.

    Args:
        title: the section's name.
    """
    print(f"\n=== {title} " + "=" * max(0, 100 - len(title)))


def main():
    """Load, compute, print."""
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("path")
    ap.add_argument("--exclude-session", type=int, default=0)
    ap.add_argument("--from", dest="t_from")
    ap.add_argument("--to", dest="t_to")
    a = ap.parse_args()
    recs = load(a.path, a.t_from, a.t_to)
    fast = recs["fast"]
    if len(fast) < 2:
        print("not enough samples")
        return
    t0, t1 = ts(fast[0]["t"]), ts(fast[-1]["t"])
    span = (t1 - t0).total_seconds()
    excl = subtree_pids(recs, a.exclude_session) if a.exclude_session else set()
    print(f"window {fast[0]['lt']} -> {fast[-1]['lt']} local, {span / 60:.1f} min, {len(fast)} fast samples"
          + (f"; excluding {len(excl)} pids of session {a.exclude_session}" if excl else ""))

    # ---------------------------------------------------------------------------------------- system
    section("System (start / min / max / end)")
    for key in ("commit_mb", "ram_avail_mb", "kernel_paged_mb", "kernel_nonpaged_mb", "cache_mb", "processes",
                "handles", "threads"):
        v = [f["sys"][key] for f in fast if "sys" in f]
        print(f"  {key:20s} {v[0]:>10,} {min(v):>10,} {max(v):>10,} {v[-1]:>10,}")
    tok = [(ts(f["t"]), f["token"][0]) for f in fast if f.get("token") and f["token"][0]]
    if len(tok) >= 2:
        dt = (tok[-1][0] - tok[0][0]).total_seconds()
        rate = (tok[-1][1] - tok[0][1]) / dt
        print(f"  Token objects        {tok[0][1]:,} -> {tok[-1][1]:,}  = {rate:+.2f}/s = {rate * 86400:+,.0f}/day")
    slow = recs["slow"]
    if len(slow) >= 2:
        tags = ("Toke", "SeAt", "SeTd", "SeTl", "SeDt")
        def leakmb(r):
            return sum(r["pool"].get(t, [0, 0])[0] + r["pool"].get(t, [0, 0])[1] for t in tags)
        d0, d1 = leakmb(slow[0]), leakmb(slow[-1])
        dt = (ts(slow[-1]["t"]) - ts(slow[0]["t"])).total_seconds()
        print(f"  token-leak pool tags {d0:,.0f} MB -> {d1:,.0f} MB = {(d1 - d0) / dt * 86400:+,.0f} MB/day")
    disks = {k: (fast[0]["disk"].get(k, [0])[0], fast[-1]["disk"].get(k, [0])[0]) for k in fast[0]["disk"]}
    print("  disk free GB         " + "  ".join(f"{k}: {a_:.2f}->{b_:.2f}" for k, (a_, b_) in disks.items()))

    # --------------------------------------------------------------------------------- instance trees
    for inst in ("prod", "dev"):
        series = []
        for f in fast:
            agg = collections.Counter()
            roles = collections.defaultdict(lambda: [0, 0.0, 0.0])
            for row in f["rows"]:
                pid, role, rinst, commit, ws, wspriv = row[0], row[1], row[2], row[3], row[4], row[5]
                if rinst != inst or pid in excl:
                    continue
                agg["n"] += 1
                agg["commit"] += commit
                agg["wspriv"] += wspriv
                r = roles[role]
                r[0] += 1
                r[1] += commit
                r[2] += wspriv
            series.append((f, agg, roles))
        if not any(s[1]["n"] for s in series):
            continue
        section(f"{inst}: whole tree (commit / private WS MB)")
        c = [s[1]["commit"] for s in series]
        w = [s[1]["wspriv"] for s in series]
        n = [s[1]["n"] for s in series]
        print(f"  processes {n[0]} -> {n[-1]} (min {min(n)}, max {max(n)})")
        print(f"  commit    {fmt_mb(c[0])} -> {fmt_mb(c[-1])}  (min {fmt_mb(min(c))}, max {fmt_mb(max(c))}, "
              f"median {fmt_mb(statistics.median(c))})")
        print(f"  privWS    {fmt_mb(w[0])} -> {fmt_mb(w[-1])}  (median {fmt_mb(statistics.median(w))})")
        # Roles at the median sample (by commit).
        mid = series[len(series) // 2][2]
        print("  roles at the middle sample: count / commit MB / private WS MB")
        for role, (cnt, com, wsp) in sorted(mid.items(), key=lambda kv: kv[1][1], reverse=True)[:16]:
            print(f"    {role:34s} {cnt:4d} {fmt_mb(com):>10} {fmt_mb(wsp):>10}   ({com / max(cnt, 1):,.0f} MB each)")

        # CPU and I/O per role over the window (deltas per process identity).
        first = {}
        last = {}
        for f in fast:
            for row in f["rows"]:
                if row[2] != inst or row[0] in excl:
                    continue
                key = (row[0], row[13])
                first.setdefault(key, (ts(f["t"]), row))
                last[key] = (ts(f["t"]), row)
        cpu_role = collections.Counter()
        io_role = collections.defaultdict(lambda: [0, 0, 0])
        for key, (tl, rl) in last.items():
            tf, rf = first[key]
            cpu_role[rl[1]] += rl[6] - rf[6]
            io = io_role[rl[1]]
            io[0] += rl[7] - rf[7]
            io[1] += rl[8] - rf[8]
            io[2] += rl[9] - rf[9]
        tot_cpu = sum(cpu_role.values())
        print(f"  CPU over the window (processes alive at 2+ samples): {tot_cpu / span / 10:.1f}% of one core in all")
        for role, ms in cpu_role.most_common(10):
            print(f"    {role:34s} {ms / span / 10:6.2f}% of a core")
        print("  I/O over the window (all handles: files, pipes, sockets) - MB read / written / other")
        for role, (r_, w_, o_) in sorted(io_role.items(), key=lambda kv: kv[1][1], reverse=True)[:8]:
            print(f"    {role:34s} {r_ / MB:10,.1f} {w_ / MB:10,.1f} {o_ / MB:10,.1f}")

        # The GUI itself.
        guis = [(ts(f["t"]), g) for f in fast for k, g in f["gui"].items() if k.startswith(inst + ":")]
        if len(guis) >= 2:
            section(f"{inst}: GUI process")
            (ta, ga), (tb, gb) = guis[0], guis[-1]
            if ga["pid"] != gb["pid"]:
                print(f"  ! the GUI changed pid {ga['pid']} -> {gb['pid']} (restart); rates use the last process only")
                same = [(t, g) for t, g in guis if g["pid"] == gb["pid"]]
                (ta, ga) = same[0]
            dt = (tb - ta).total_seconds()
            print(f"  pid {gb['pid']}  CPU {(gb['cpu_ms'] - ga['cpu_ms']) / dt / 10:.1f}% of one core "
                  f"({(gb['cpu_ms'] - ga['cpu_ms']) / dt:.0f} ms/s)")
            for k in ("commit", "ws", "ws_priv", "peak_commit", "peak_ws"):
                v = [g[k] / MB for _, g in guis if g["pid"] == gb["pid"]]
                print(f"  {k:12s} {fmt_mb(v[0])} -> {fmt_mb(v[-1])}  (min {fmt_mb(min(v))}, max {fmt_mb(max(v))})")
            for k in ("handles", "nthreads", "gdi", "user"):
                v = [g.get(k, 0) for _, g in guis if g["pid"] == gb["pid"]]
                print(f"  {k:12s} {v[0]} -> {v[-1]}  (min {min(v)}, max {max(v)})")
            print(f"  I/O MB/h  read {(gb['r_bytes'] - ga['r_bytes']) / dt * 3600 / MB:,.0f}  "
                  f"write {(gb['w_bytes'] - ga['w_bytes']) / dt * 3600 / MB:,.1f}  "
                  f"other {(gb['o_bytes'] - ga['o_bytes']) / dt * 3600 / MB:,.1f}   "
                  f"ops/s r {(gb['r_ops'] - ga['r_ops']) / dt:.1f} w {(gb['w_ops'] - ga['w_ops']) / dt:.1f} "
                  f"o {(gb['o_ops'] - ga['o_ops']) / dt:.1f}")
            print(f"  page faults/s {(gb['pf'] - ga['pf']) / dt:,.0f}   hard faults/s {(gb['hard_faults'] - ga['hard_faults']) / dt:.1f}")
            # Per-thread CPU.
            ta_thr = {t[0]: t for t in ga["thr"]}
            desc = {d["tid"]: (d.get("desc") or "", d.get("start")) for d in recs["thread"] if d["pid"] == gb["pid"]}
            rows = []
            for t in gb["thr"]:
                prev = ta_thr.get(t[0])
                if prev:
                    rows.append((t[1] - prev[1], t[2] - prev[2], t[0]))
            rows.sort(reverse=True)
            print("  top threads by CPU over the window: tid, % of a core, context switches/s, start, description")
            for cpu, cs, tid in rows[:12]:
                d, st = desc.get(tid, ("", "?"))
                print(f"    {tid:7d} {cpu / dt / 10:6.2f}%  {cs / dt:8.1f}/s  {st:>16s}  {d}")

    # -------------------------------------------------------------------------------------- files
    files = recs["files"]
    if len(files) >= 2:
        section("Profile files: growth and rewrites over the window")
        for inst in ("prod", "dev"):
            seq = [(ts(f["t"]), f["prof"].get(inst, {})) for f in files]
            names = set()
            for _, d in seq:
                names.update(d)
            rows = []
            for name in names:
                pts = [(t, d[name]) for t, d in seq if name in d]
                if len(pts) < 2:
                    continue
                growth = pts[-1][1][0] - pts[0][1][0]
                rewrites = sum(1 for i in range(1, len(pts)) if pts[i][1][1] != pts[i - 1][1][1])
                # bytes a rewrite-whole-file writer pays: the size at each changed sample
                rewrite_bytes = sum(pts[i][1][0] for i in range(1, len(pts)) if pts[i][1][1] != pts[i - 1][1][1])
                rows.append((growth, rewrites, rewrite_bytes, name, pts[-1][1][0]))
            dt = (seq[-1][0] - seq[0][0]).total_seconds()
            print(f"  {inst}: file, size now MB, growth MB/h, samples with a new mtime (of {len(seq) - 1}), "
                  f"whole-file bytes if each change rewrote it (MB/h)")
            # Rank by what the writes cost: a file rewritten whole (Telegram's state.json) can SHRINK while it is
            # written hundreds of MB an hour, so growth alone would sort it last and the cut would hide it.
            for growth, rw, rwb, name, size in sorted(rows, key=lambda r: (r[2], r[1], r[0]), reverse=True)[:14]:
                if rw == 0 and growth == 0:
                    continue
                print(f"    {name[:46]:46s} {size / MB:9.2f} {growth / dt * 3600 / MB:9.2f} {rw:5d} "
                      f"{rwb / dt * 3600 / MB:9.2f}")

    # ---------------------------------------------------------------------------------- births
    section("Process births (1-s scan) per instance and kind")
    kinds = collections.Counter()
    for b in recs["birth"]:
        if b["pid"] in excl or b["ppid"] in excl:
            continue
        c = (b.get("cmd") or "").lower()
        n = b["name"].lower()
        p = (b.get("parent") or "").lower()
        if "statusline" in c or (p == "bash.exe" and n == "jq.exe"):
            k = "statusline (bash/jq)"
        elif "agentmaster-hook.ps1" in c:
            k = "hook forwarder"
        elif n == "conhost.exe":
            k = "conhost"
        elif n in ("bash.exe", "sh.exe"):
            k = "bash (tool calls, scripts)"
        else:
            k = n
        kinds[(b["inst"], k)] += 1
    bt0 = recs["birth"][0]["t"] if recs["birth"] else None
    if bt0:
        bspan = (ts(recs["birth"][-1]["t"]) - ts(bt0)).total_seconds() or 1
        for inst in ("prod", "dev"):
            tot = sum(v for (i, _k), v in kinds.items() if i == inst)
            print(f"  {inst}: {tot} births = {tot / bspan:.2f}/s")
            for (i, k), v in kinds.most_common():
                if i == inst and v >= 5:
                    print(f"     {k:34s} {v:6d}  {v / bspan * 3600:8.0f}/h")
        mtot = fast[-1].get("birth_total", {}).get("machine", 0)
        print(f"  machine-wide births counted by the tracker: {mtot} ({mtot / span:.2f}/s)")

    # ----------------------------------------------------------------------------- claude states
    if files:
        section("Claude Code sessions in the trees: status from the heartbeat (at the last files sample)")
        last_hb = files[-1].get("hb", {})
        st = collections.Counter(v[0] for v in last_hb.values())
        print("  " + ", ".join(f"{k}: {v}" for k, v in st.most_common()))
        # Commit by status at the last fast sample.
        lastf = fast[-1]
        by = collections.defaultdict(lambda: [0, 0.0, 0.0])
        for row in lastf["rows"]:
            if row[1] == "claude" and str(row[0]) in last_hb and row[0] not in excl:
                s_ = last_hb[str(row[0])][0]
                by[(row[2], s_)][0] += 1
                by[(row[2], s_)][1] += row[3]
                by[(row[2], s_)][2] += row[5]
        for (inst, s_), (cnt, com, wsp) in sorted(by.items()):
            print(f"    {inst:5s} {s_:10s} {cnt:3d} claude.exe  commit {fmt_mb(com):>9} MB  private WS {fmt_mb(wsp):>9} MB")

    # ----------------------------------------------------------------------------------- folders
    fol = recs["folders"]
    if fol:
        section("Profile folders by top-level entry (first -> last census), MB")
        for inst in ("prod", "dev"):
            a0 = fol[0]["prof"].get(inst, {})
            a1 = fol[-1]["prof"].get(inst, {})
            tot0 = sum(v[0] for k, v in a0.items() if not k.startswith("_"))
            tot1 = sum(v[0] for k, v in a1.items() if not k.startswith("_"))
            print(f"  {inst}: total {tot0:,.1f} -> {tot1:,.1f} MB (walk {a1.get('_elapsed_s')} s)")
            rows = sorted(((v[0], k, v[1], a0.get(k, [0])[0]) for k, v in a1.items() if not k.startswith("_")),
                          reverse=True)[:12]
            for mb, k, nfiles, mb0 in rows:
                print(f"     {k:34s} {mb:10,.1f} MB {nfiles:8d} files  ({mb - mb0:+.1f})")
    cl = recs["claude"]
    if cl:
        section("~/.claude by top-level entry (last census), MB")
        h = cl[-1]["home"]
        rows = sorted(((v[0], k, v[1], v[2]) for k, v in h.items() if not k.startswith("_")), reverse=True)[:12]
        print(f"  total {sum(r[0] for r in rows):,.0f} MB in the top 12 (walk {h.get('_elapsed_s')} s)")
        for mb, k, nfiles, part in rows:
            print(f"     {k:34s} {mb:10,.1f} MB {nfiles:8d} files{'  (partial)' if part else ''}")
        if len(cl) >= 2:
            p0 = cl[0]["home"].get("projects", [0])[0]
            p1 = cl[-1]["home"].get("projects", [0])[0]
            dt = (ts(cl[-1]["t"]) - ts(cl[0]["t"])).total_seconds()
            print(f"  projects/ grew {p1 - p0:+,.1f} MB over {dt / 60:.0f} min = {(p1 - p0) / dt * 86400 / 1024:+.2f} GB/day")


if __name__ == "__main__":
    main()
