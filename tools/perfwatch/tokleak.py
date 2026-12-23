"""tokleak.py - measure how many kernel Token objects a workload leaves behind (the PC's kernel token leak).

Why this exists: on 2026-12-03 the PC held 2.1 million Token objects with only ~2,500 token handles after 7 days up
(~5.9 GB of kernel pool under the Toke / SeAt / SeTd / SeTl / SeDt tags, growing ~1 GB a day), the leak the
11-03 and 11-18 audits saw too. Tokens without handles are held by kernel references, so no process exit frees
them; only a reboot does. These experiments showed WHICH workload leaks them on this PC:

    workload (each run once per spawn)                    leaked tokens per run
    cmd.exe /c exit (with or without its own conhost)     0
    a single MSYS process (usr/bin/true.exe, bash -c exit) 0
    bash forking a subshell only "(exit 0)"               0
    bash exec-only "exec /usr/bin/true"                   ~0.5 (noise)
    bash running a native exe (fork + spawn)              ~2.5
    bash running an MSYS exe (fork + exec)                ~4.0
    Claude Code's statusline render (~/.claude/statusline.sh)  ~14
    a Claude Code Bash tool call running only builtins    0

So the leak is MSYS2 / Cygwin's command execution (bash running a program) on Windows 11 26200: every external
command an MSYS bash runs leaves ~2.5-4 Token objects (~2.9 KB of paged pool each). Agentmaster's sessions feed it
mostly through Claude Code's statusline (rendered for every session, ~1,000 renders an hour across the fleet) and
the commands their Bash tool calls run. The root cause is in Windows (the console host's NotifyConsoleApplication
keeps a reference to the client's primary token: microsoft/terminal#20781, git-for-windows/git#6471); Microsoft
fixed it in KB5132057 (build .10075). Leaked tokens also slow every process creation on the PC (`spawntime`),
and they are freed only by a real Restart (Fast Startup's "Shut down" keeps them).

Method: the system-wide Token object count comes from NtQueryObject(ObjectTypesInformation) (no rights needed).
The count wobbles by ~+-100 within seconds as processes start and end, and it climbs by ~3-5/s from the rest of the
machine, so each workload is measured as (change during N runs) - (change over an idle control window of the same
length right after), divided by N.

Usage (Python 3.8+, stdlib only):
    python -I tokleak.py count                       print the Token objects / handles now
    python -I tokleak.py suite [--n 150]             run the workload table above (a few minutes)
    python -I tokleak.py statusline <transcript.jsonl> [--n 40]
                                                     time Claude Code's statusline as Claude Code runs it
    python -I tokleak.py run --n 100 -- <argv ...>   any command line, run N times
    python -I tokleak.py spawntime [--n 410]         time N process creations (the leak's stalls)

Each spawned process is created with CREATE_NO_WINDOW and its output discarded. Nothing is written anywhere.
"""

import argparse
import ctypes
import ctypes.wintypes as wt
import json
import os
import statistics
import struct
import subprocess
import sys
import time

ntdll = ctypes.WinDLL("ntdll")
ntdll.NtQueryObject.argtypes = [wt.HANDLE, wt.ULONG, ctypes.c_void_p, wt.ULONG, ctypes.POINTER(wt.ULONG)]
ntdll.NtQueryObject.restype = wt.LONG

GIT_BASH = r"C:\Program Files\Git\bin\bash.exe"
MSYS_BIN = r"C:\Program Files\Git\usr\bin"
CREATE_NO_WINDOW = 0x08000000


def token_count():
    """System-wide Token objects and token handles.

    Returns:
        (objects, handles).

    Raises:
        OSError: NtQueryObject failed with anything but a size mismatch.
    """
    size = 64 << 10
    while True:
        buf = ctypes.create_string_buffer(size)
        ret = wt.ULONG()
        st = ntdll.NtQueryObject(None, 3, buf, size, ctypes.byref(ret)) & 0xFFFFFFFF
        if st == 0xC0000004:  # STATUS_INFO_LENGTH_MISMATCH: grow and retry
            size *= 2
            continue
        if st != 0:
            raise OSError(f"NtQueryObject: 0x{st:08X}")
        break
    raw = buf.raw
    base = ctypes.addressof(buf)
    n = struct.unpack_from("<I", raw, 0)[0]
    off = 8  # entries start pointer-aligned after the ULONG count
    for _ in range(n):
        name_len, name_max = struct.unpack_from("<HH", raw, off)
        name_ptr = struct.unpack_from("<Q", raw, off + 8)[0]
        objs, hnds = struct.unpack_from("<II", raw, off + 16)
        noff = name_ptr - base
        if 0 <= noff < len(raw) and raw[noff:noff + name_len].decode("utf-16-le", "replace") == "Token":
            return objs, hnds
        off += 104 + ((name_max + 7) & ~7)  # each 104-byte entry is followed by its name, pointer-aligned
    raise OSError("no Token type in the object type census")


def median_tokens(n=9, pause=0.2):
    """Median Token object count over several reads, because the count wobbles as processes come and go.

    Args:
        n: how many reads.
        pause: seconds between reads.

    Returns:
        The median count (float when n is even).

    Raises:
        OSError: a read failed (see token_count).
    """
    v = []
    for _ in range(n):
        v.append(token_count()[0])
        time.sleep(pause)
    return statistics.median(v)


def measure(label, fn, n):
    """Run fn (which performs n workload runs), then an idle control window of the same length.

    Args:
        label: the row's name.
        fn: callable running the workload n times.
        n: how many runs fn performs (the divisor).

    Returns:
        leaked tokens per run (float); also printed.
    """
    a = median_tokens()
    t0 = time.time()
    fn()
    dt = time.time() - t0
    time.sleep(5)
    b = median_tokens()
    c = median_tokens()
    time.sleep(dt + 5)  # the control spans the same length as the workload plus its settle
    d = median_tokens()
    per = ((b - a) - (d - c)) / n
    print(f"{label:58s} N={n:4d} {dt:6.1f}s  during {b - a:+7.0f}  idle-control {d - c:+7.0f}  => {per:+.2f}/run",
          flush=True)
    return per


def spawner(argv, n, stdin_bytes=None):
    """Build the workload: a callable that runs argv n times, hidden (CREATE_NO_WINDOW), output discarded.

    Args:
        argv: the command line as a list.
        n: how many runs the callable performs.
        stdin_bytes: bytes fed to each run's stdin (None = no stdin), e.g. the statusline's JSON payload.

    Returns:
        A no-argument callable; it raises what subprocess.run raises (OSError when argv[0] is missing).
    """
    def run():
        for _ in range(n):
            subprocess.run(argv, input=stdin_bytes, creationflags=CREATE_NO_WINDOW,
                           stdin=None if stdin_bytes is not None else subprocess.DEVNULL,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return run


def cmd_suite(a):
    """Run the workload table of the module docstring (a few minutes: each row has an idle control window).

    Args:
        a: parsed options; a.n is the runs per row.

    Raises:
        OSError: a Token count read or a spawn failed (Git for Windows must be at its default path).
    """
    n = a.n
    measure("cmd.exe /c exit (own conhost)", spawner([r"C:\Windows\System32\cmd.exe", "/c", "exit 0"], n), n)
    measure("usr/bin/true.exe (one MSYS process)", spawner([MSYS_BIN + r"\true.exe"], n), n)
    measure("usr/bin/bash -c exit (one MSYS process)", spawner([MSYS_BIN + r"\bash.exe", "-c", "exit 0"], n), n)
    measure('bash -c "(exit 0)": fork only', spawner([MSYS_BIN + r"\bash.exe", "-c", "(exit 0); exit 0"], n), n)
    measure('bash -c "exec /usr/bin/true": exec only', spawner([MSYS_BIN + r"\bash.exe", "-c", "exec /usr/bin/true"], n), n)
    measure("bash runs a native exe (fork + spawn)",
            spawner([MSYS_BIN + r"\bash.exe", "-c", "C:/Windows/System32/whoami.exe >/dev/null; exit 0"], n), n)
    measure("bash runs an MSYS exe (fork + exec)",
            spawner([MSYS_BIN + r"\bash.exe", "-c", "/usr/bin/true; exit 0"], n), n)


def cmd_statusline(a):
    """Measure Claude Code's statusline render as Claude Code runs it (Git bash -c with the settings.json command).

    Args:
        a: parsed options; a.transcript is the transcript the payload names (the script reads it), a.n the runs.

    Raises:
        OSError: a Token count read or a spawn failed.
    """
    payload = json.dumps({"model": {"display_name": "Opus"}, "effort": {"level": "max"},
                          "context_window": {"used_percentage": 12}, "transcript_path": a.transcript})
    cmd = 'BASH_ENV= "C:/Program Files/Git/bin/bash.exe" ~/.claude/statusline.sh'
    measure("statusline render", spawner([GIT_BASH, "-c", cmd], a.n, payload.encode()), a.n)


def cmd_run(a):
    """Measure any command line, run a.n times.

    Args:
        a: parsed options; a.argv is the command line (after "--"), a.n the runs.

    Raises:
        OSError: a Token count read or a spawn failed.
    """
    measure(" ".join(a.argv)[:58], spawner(a.argv, a.n), a.n)


def cmd_spawntime(a):
    """Time process creations: the leaked tokens slow CreateProcess down for every program on the PC.

    Why: microsoft/terminal#20781 measured every 41st process start taking longer as the leaked Token objects
    pile up (17 ms at 180k, 65 ms at 679k). On 2026-12-03, at 2.13 million, 25 of 410 cmd.exe starts here took
    ~300-960 ms against a 7-ms median - every new tab, hook forwarder, statusline render and Bash tool call
    pays those stalls. Re-run after the Windows fix (KB5132057, build .10075 or later) and a real Restart.

    Args:
        a: parsed options; a.n is the number of starts.

    Raises:
        OSError: cmd.exe could not be started.
    """
    times = []
    for _ in range(a.n):
        t0 = time.perf_counter()
        p = subprocess.Popen([r"C:\Windows\System32\cmd.exe", "/c", "exit 0"], creationflags=0x8,
                             stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        times.append((time.perf_counter() - t0) * 1000)
        p.wait()  # one process at a time, so a stall is the creation's own, not a queue behind others
    med = statistics.median(times)
    slow = [x for x in times if x > 5 * med]
    print(f"{a.n} process starts: median {med:.2f} ms, max {max(times):.1f} ms; {len(slow)} took over 5x the median "
          f"(mean of those {statistics.mean(slow) if slow else 0:.0f} ms); Token objects now {token_count()[0]:,}")


def main():
    """Parse the subcommand and run it."""
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("count")
    s = sub.add_parser("suite")
    s.add_argument("--n", type=int, default=150)
    s = sub.add_parser("statusline")
    s.add_argument("transcript")
    s.add_argument("--n", type=int, default=40)
    s = sub.add_parser("run")
    s.add_argument("--n", type=int, default=100)
    s.add_argument("argv", nargs=argparse.REMAINDER)
    s = sub.add_parser("spawntime")
    s.add_argument("--n", type=int, default=410)
    a = ap.parse_args()
    if a.cmd == "count":
        objs, hnds = token_count()
        print(f"Token objects {objs:,}  token handles {hnds:,}")
    elif a.cmd == "suite":
        cmd_suite(a)
    elif a.cmd == "statusline":
        cmd_statusline(a)
    elif a.cmd == "spawntime":
        cmd_spawntime(a)
    else:
        if a.argv and a.argv[0] == "--":
            a.argv = a.argv[1:]
        cmd_run(a)


if __name__ == "__main__":
    main()
