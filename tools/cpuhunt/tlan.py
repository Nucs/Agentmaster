"""tlan.py - read a stacksnap .timeline of a UI thread: where its busy time goes, and what each long busy stretch was.

Why: production's UI thread is shared by every window; a key press waits for whatever it is running. The .folded file
says what is costly ON AVERAGE; this script also cuts the samples into BURSTS (runs of busy samples) so a single
200-ms freeze shows up as one item with its own stacks, and matches the bursts to hooks.log's [ui-latency] waits.
Made for the read-only audit of production 0.8.0.21 on 2026-12-04 (doc/agentmaster/UI_THREAD.md section 20).

Input lines (tools/stacksnap.cpp sample mode, stacksnap_<pid>_<tid>.timeline):
    "HH:MM:SS.mmm<TAB>C|K|W|?<TAB>root;...;leaf"   (C on-CPU, K in a kernel call, W waiting: no stack)

Attribution of a busy sample ("entry"): the first frame from the root that belongs to our modules and is not generic
dispatch glue (winrt delegates, wil dispatcher handlers, coroutine resumption shims, the message loop). A coroutine
body keeps its name ("_ReconcileClaudeTabsImpl$_ResumeCoro$1" is the lane itself). A sample with no such frame is named
by the first XAML / system frame that says what it is (the frame walk, layout, input routing, animation, teardown).

Bursts: busy samples whose neighbours are at most max(20 ms, 3 sample spacings) apart join one burst. ⚠ A burst is a
stretch of HIGH DUTY CYCLE, not necessarily one blocking call: mouse moves handled one message at a time show up as a
long burst while every key press still gets through between them - read the [ui-latency] matches and uistalls.cs for
how long input actually waited.

Usage: python -I tlan.py <timeline> [hooks_part.log] [--burst-ms 40] [--top 40]
  hooks_part.log: hooks.log lines of the same day (cut it first: hooks.log has no dates).
Prints the busy share, the busy time by entry (with the two commonest paths of our frames under each), the bursts by
leading entry and the 30 longest, and each logged wait of 100 ms or more inside the recording with what ran in it.
"""

import re
import sys
from collections import Counter, defaultdict

OURS = ("TerminalApp!", "Microsoft.Terminal.", "TerminalConnection!", "Agentmaster!")
# Frames of ours that only carry a call along (delegates, the message loop, coroutine plumbing): skipped when naming
# the entry, so the name is the code that decided to do the work.
GLUE = re.compile(
    r"winrt::impl::|wil::details::|std::coroutine_handle|std::invoke|std::_Func_impl|std::function|"
    r"WindowEmperor::HandleCommandlineArgs|wWinMain|invoke_main|__scrt_common_main|"
    r"winrt::Windows::Foundation::IUnknown|winrt::event<|winrt::delegate|resume_foreground|"
    r"impl::dispatcher|\$_InitCoro|std::_Invoker|til::|wil::|Microsoft::WRL|"
    r"AsyncActionCompletedHandler|AsyncOperationCompletedHandler|winrt::Windows::Foundation::TypedEventHandler"
)
# Named system areas for samples with no frame of ours (checked in order; the first hit wins).
SYSTEM = [
    (re.compile(r"NWDrawTree|DrawFrame|CXcpBrowserHost::OnTick|CCoreServices::Tick|RenderWalk|UpdateTree|HWCompTree"), "XAML frame: composition/render walk"),
    (re.compile(r"CLayoutManager::UpdateLayout|::Measure|::Arrange|MeasureOverride|ArrangeOverride"), "XAML layout (measure/arrange)"),
    (re.compile(r"CInputManager|ProcessPointerInput|RaisePointer|CEventManager::Raise|ProcessInput|InputServices|FocusManager"), "XAML input/event routing"),
    (re.compile(r"Storyboard|CTimeManager|Animation"), "XAML animation tick"),
    (re.compile(r"CEventManager::RemoveObject|CEventManager::AddEventListener|~C[A-Z]|Release|ReleaseAndNull|DestroyObject"), "XAML teardown/event table"),
    (re.compile(r"Automation|UIA|Uia"), "UI Automation"),
    (re.compile(r"DirectWrite|DWrite|dwrite!"), "DirectWrite text"),
    (re.compile(r"d3d11|nvwgf|dxgi|D3D"), "Direct3D"),
]


def parse_time(s):
    """Seconds since midnight from "HH:MM:SS.mmm".

    Args:
        s: the stamp (a leading BOM is tolerated by the callers' utf-8-sig decoding).

    Returns:
        A float, or None when the stamp is unreadable.
    """
    try:
        h, m, rest = s.split(":")
        return int(h) * 3600 + int(m) * 60 + float(rest)
    except ValueError:
        return None


def entry_of(fold):
    """The busy sample's attribution: our first meaningful frame, else a named system area.

    Args:
        fold: "root;...;leaf".

    Returns:
        (entry, path): the entry name, and a short path of our next few meaningful frames under it (for detail).
    """
    frames = fold.split(";")
    ours = [f for f in frames if f.startswith(OURS) and not GLUE.search(f)]
    if ours:
        return ours[0], " > ".join(x.split("!", 1)[-1][:90] for x in ours[:4])
    for rx, name in SYSTEM:
        for f in frames:
            if rx.search(f):
                return name, f[:120]
    # Unnamed: the deepest frame outside ntdll / KERNELBASE says something (a kernel call's user-mode stub).
    for f in reversed(frames):
        if not f.startswith(("ntdll!", "KERNELBASE!", "0x")):
            return "other: " + f[:80], f[:120]
    return "other", ""


def read_samples(path):
    """Read a .timeline file.

    Args:
        path: the file stacksnap wrote.

    Returns:
        A list of (seconds since midnight, class letter, folded stack) in file order.

    Raises:
        OSError: the file cannot be read.
    """
    samples = []
    with open(path, encoding="utf-8-sig") as f:
        for line in f:
            parts = line.rstrip("\n").split("\t", 2)
            if len(parts) < 2:
                continue
            t = parse_time(parts[0])
            if t is not None:
                samples.append((t, parts[1], parts[2] if len(parts) > 2 else ""))
    return samples


def read_waits(log_path):
    """The [ui-latency] waits of 100 ms or more a hooks.log excerpt lists.

    Args:
        log_path: hooks.log lines of one day.

    Returns:
        A list of (start, end, ms) in seconds since midnight: the minute lines' waits under 1 s (each wait of 1 s or
        more has a line of its own) and the 1-s lines.

    Raises:
        OSError: the file cannot be read.
    """
    waits = []
    rx_min = re.compile(r"^\[(\d\d:\d\d:\d\d\.\d\d\d)\] \[ui-latency\] .*each wait in ms @ seconds before this line: ([0-9@. ]+);")
    rx_one = re.compile(r"^\[(\d\d:\d\d:\d\d\.\d\d\d)\] \[ui-latency\] UI thread \d+ kept input waiting (\d+) ms")
    with open(log_path, encoding="utf-8", errors="replace") as f:
        for line in f:
            m1 = rx_one.match(line)
            if m1:
                end = parse_time(m1.group(1))
                waits.append((end - int(m1.group(2)) / 1000.0, end, int(m1.group(2))))
                continue
            m2 = rx_min.match(line)
            if m2:
                t = parse_time(m2.group(1))
                for item in m2.group(2).split():
                    w, off = item.split("@")
                    if int(w) < 1000:
                        end = t - float(off)
                        waits.append((end - int(w) / 1000.0, end, int(w)))
    return waits


def hms(t):
    """"HH:MM:SS.mmm" from seconds since midnight.

    Args:
        t: the time.

    Returns:
        The stamp.
    """
    return f"{int(t // 3600):02d}:{int(t % 3600 // 60):02d}:{t % 60:06.3f}"


def main():
    """Read the timeline (and optionally the day's hooks.log lines) and print the report.

    Returns:
        0.

    Raises:
        OSError: an input file cannot be read.
        ValueError: a --burst-ms / --top value that is not a number.
    """
    args = sys.argv[1:]
    burst_ms = 40.0
    top = 40
    if "--burst-ms" in args:
        i = args.index("--burst-ms")
        burst_ms = float(args[i + 1])
        del args[i:i + 2]
    if "--top" in args:
        i = args.index("--top")
        top = int(args[i + 1])
        del args[i:i + 2]
    samples = read_samples(args[0])
    log_path = args[1] if len(args) > 1 else None
    if not samples:
        print("no samples")
        return 0
    wall = samples[-1][0] - samples[0][0]
    n = len(samples)
    per = wall / max(1, n - 1)  # the mean spacing: one sample stands for this much time
    busy = [s for s in samples if s[1] in ("C", "K")]
    print(f"samples {n} over {wall:.0f} s (one per {per * 1000:.1f} ms); busy {len(busy)} = {len(busy) / n * 100:.1f} % "
          f"(~{len(busy) * per * 1000 / max(wall, 1e-9):.0f} ms/s)")

    entries = Counter()
    paths = defaultdict(Counter)
    for t, c, fold in busy:
        e, p = entry_of(fold)
        entries[e] += 1
        paths[e][p] += 1
    print(f"\n== busy time by entry (top {top}): samples, % of busy, est. ms/s, est. total s")
    for e, cnt in entries.most_common(top):
        print(f"  {cnt:6d}  {cnt / len(busy) * 100:5.1f} %  {cnt * per * 1000 / wall:6.2f}  {cnt * per:7.2f}  {e[:150]}")
        for p, pc in paths[e].most_common(2):
            if p and p != e:
                print(f"          {pc:5d}  {p[:200]}")

    bursts = []
    cur = None
    gap_limit = max(0.020, per * 3)
    for t, c, fold in samples:
        if c in ("C", "K"):
            if cur and t - cur["last"] <= gap_limit:
                cur["last"] = t
                cur["samples"].append(fold)
            else:
                if cur:
                    bursts.append(cur)
                cur = {"first": t, "last": t, "samples": [fold]}
    if cur:
        bursts.append(cur)
    long_bursts = [b for b in bursts if (b["last"] - b["first"] + per) * 1000 >= burst_ms]
    print(f"\n== bursts of {burst_ms:.0f} ms or more: {len(long_bursts)} (of {len(bursts)} busy stretches)")
    print(f"   their total {sum((b['last'] - b['first'] + per) for b in long_bursts):.1f} s; by leading entry:")
    lead = Counter()
    lead_time = Counter()
    for b in long_bursts:
        e = Counter(entry_of(f)[0] for f in b["samples"]).most_common(1)[0][0]
        lead[e] += 1
        lead_time[e] += b["last"] - b["first"] + per
    for e, s in lead_time.most_common(25):
        print(f"  {lead[e]:5d} bursts  {s:7.2f} s  {e[:150]}")
    print("\n   the 30 longest:")
    for b in sorted(long_bursts, key=lambda b: b["last"] - b["first"], reverse=True)[:30]:
        d = (b["last"] - b["first"] + per) * 1000
        c = Counter(entry_of(f)[0] for f in b["samples"])
        desc = "; ".join(f"{k.split('!', 1)[-1][:70]} x{v}" for k, v in c.most_common(3))
        print(f"  {hms(b['first'])}  {d:7.0f} ms  {desc}")

    if log_path:
        t0, t1 = samples[0][0], samples[-1][0]
        inside = [w for w in read_waits(log_path) if t0 <= w[1] <= t1]
        print(f"\n== hooks.log waits of 100 ms or more inside the recording: {len(inside)}")
        for (a, b, ms) in sorted(inside):
            c = Counter(entry_of(fold)[0] for t, cl, fold in samples if a - 0.02 <= t <= b and cl in ("C", "K"))
            desc = "; ".join(f"{k.split('!', 1)[-1][:80]} x{v}" for k, v in c.most_common(4)) or "(no busy sample: the wait was elsewhere)"
            print(f"  {hms(a)}  {ms:5d} ms  {desc}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
