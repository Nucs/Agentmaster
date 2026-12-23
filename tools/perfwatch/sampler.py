"""amperf_sampler.py - a multi-hour, read-only performance, memory and disk sampler for Agentmaster.

Why this exists: the owner asked what pressure Agentmaster puts on the PC over hours (CPU, RAM, commit,
disk space, disk I/O) and what bloats its memory and commit. One reading cannot tell growth from a level,
and earlier audits (memory notes 11-03, 11-13, 11-18, 11-20) showed that "Agentmaster" in Task Manager
is the WHOLE process tree (claude.exe, shells, MCP servers), not the app. So this sampler records, on
fixed cadences, every Agentmaster instance's whole tree split by role, the GUI process's own counters
and per-thread CPU, the system's commit and kernel pool, and the profile folders' sizes, into one JSONL
file that a separate analysis script slices afterwards.

Read-only by construction - the consequences matter on a PC that runs ~700 tabs:
  * Process data comes from ONE NtQuerySystemInformation call per tick (no process handle, nothing
    suspended, nothing read from any address space).
  * A few per-process facts (image path, command line, GDI/USER counts, thread names) use
    PROCESS_QUERY_LIMITED_INFORMATION / THREAD_QUERY_LIMITED_INFORMATION handles only.
  * Files are only stat()ed or listed, never opened - the app replaces its state files by atomic rename,
    and a reader's handle on the target can make that rename fail. The one exception is Claude Code's
    small presence heartbeat ~/.claude/sessions/<pid>.json, which Claude Code itself rewrites atomically.

Usage (Python 3.8+, stdlib only; run with -I so nothing beside it is imported):
    python -I amperf_sampler.py <out.jsonl> [--hours 3.2] [--fast 30] [--files 60] [--slow 300]
                                [--folders 900] [--claude-home 1800]

Record kinds written (one JSON object per line, "k" = kind, "t" = UTC ISO time, "lt" = local time):
  fast    every --fast s: system perf info, disk free, per-instance GUI counters + per-thread CPU,
          per-instance per-role aggregates, one row per tree process, the top non-tree processes.
  proc    once per new (pid, create time) seen in a tree: name, role, parent, command line (truncated).
  thread  once per new GUI thread: tid, Win32 start address, description.
  files   every --files s: size + mtime of each profile's key files, Claude heartbeat statuses.
  slow    every --slow s: top kernel pool tags (+ the token tags) and the object type census.
  folders every --folders s: each profile's size by top-level entry (recursive) with file counts.
  claude  every --claude-home s: ~/.claude's size by top-level entry (transcripts, file history, ...).
  error   any section that failed, with its message (a failure never stops the sampler).

The sampler ends by itself after --hours; Ctrl+C or a kill ends it too (each line is flushed).
"""

import argparse
import ctypes
import ctypes.wintypes as wt
import datetime
import json
import os
import re
import struct
import sys
import time
import traceback

# ---------------------------------------------------------------------------------------------------
# Win32 / NT plumbing
# ---------------------------------------------------------------------------------------------------

ntdll = ctypes.WinDLL("ntdll")
kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
user32 = ctypes.WinDLL("user32", use_last_error=True)
psapi = ctypes.WinDLL("psapi", use_last_error=True)

STATUS_INFO_LENGTH_MISMATCH = 0xC0000004
STATUS_BUFFER_TOO_SMALL = 0xC0000023
STATUS_BUFFER_OVERFLOW = 0x80000005

SYSTEM_EXTENDED_PROCESS_INFORMATION = 57  # process rows + extended thread rows (Win32StartAddress)
SYSTEM_POOLTAG_INFORMATION = 22
OBJECT_TYPES_INFORMATION = 3
PROCESS_COMMAND_LINE_INFORMATION = 60

PROCESS_QUERY_LIMITED_INFORMATION = 0x1000
THREAD_QUERY_LIMITED_INFORMATION = 0x0800

# Offsets inside SYSTEM_PROCESS_INFORMATION (x64). The header is 0x100 bytes; the thread array follows.
SPI_HEADER = 0x100
# SYSTEM_EXTENDED_THREAD_INFORMATION is the 0x50-byte SYSTEM_THREAD_INFORMATION plus StackBase,
# StackLimit, Win32StartAddress, TebBase and three reserved pointers: 0x88 bytes per thread.
SETI_SIZE = 0x88

ntdll.NtQuerySystemInformation.argtypes = [wt.ULONG, ctypes.c_void_p, wt.ULONG, ctypes.POINTER(wt.ULONG)]
ntdll.NtQuerySystemInformation.restype = wt.LONG
ntdll.NtQueryObject.argtypes = [wt.HANDLE, wt.ULONG, ctypes.c_void_p, wt.ULONG, ctypes.POINTER(wt.ULONG)]
ntdll.NtQueryObject.restype = wt.LONG
ntdll.NtQueryInformationProcess.argtypes = [wt.HANDLE, wt.ULONG, ctypes.c_void_p, wt.ULONG, ctypes.POINTER(wt.ULONG)]
ntdll.NtQueryInformationProcess.restype = wt.LONG

kernel32.OpenProcess.argtypes = [wt.DWORD, wt.BOOL, wt.DWORD]
kernel32.OpenProcess.restype = wt.HANDLE
kernel32.OpenThread.argtypes = [wt.DWORD, wt.BOOL, wt.DWORD]
kernel32.OpenThread.restype = wt.HANDLE
kernel32.CloseHandle.argtypes = [wt.HANDLE]
kernel32.CloseHandle.restype = wt.BOOL
kernel32.QueryFullProcessImageNameW.argtypes = [wt.HANDLE, wt.DWORD, wt.LPWSTR, ctypes.POINTER(wt.DWORD)]
kernel32.QueryFullProcessImageNameW.restype = wt.BOOL
kernel32.GetDiskFreeSpaceExW.argtypes = [wt.LPCWSTR, ctypes.POINTER(ctypes.c_ulonglong),
                                         ctypes.POINTER(ctypes.c_ulonglong), ctypes.POINTER(ctypes.c_ulonglong)]
kernel32.GetDiskFreeSpaceExW.restype = wt.BOOL
kernel32.GetProcessTimes.argtypes = [wt.HANDLE] + [ctypes.POINTER(wt.FILETIME)] * 4
kernel32.GetProcessTimes.restype = wt.BOOL
kernel32.GetExitCodeProcess.argtypes = [wt.HANDLE, ctypes.POINTER(wt.DWORD)]
kernel32.GetExitCodeProcess.restype = wt.BOOL
user32.GetGuiResources.argtypes = [wt.HANDLE, wt.DWORD]
user32.GetGuiResources.restype = wt.DWORD

try:
    _GetThreadDescription = kernel32.GetThreadDescription
    _GetThreadDescription.argtypes = [wt.HANDLE, ctypes.POINTER(ctypes.c_void_p)]
    _GetThreadDescription.restype = wt.LONG
    kernel32.LocalFree.argtypes = [ctypes.c_void_p]
    kernel32.LocalFree.restype = ctypes.c_void_p
except AttributeError:  # pragma: no cover - Windows 10 1607+ has it; keep the sampler alive without it.
    _GetThreadDescription = None


class PERFORMANCE_INFORMATION(ctypes.Structure):
    """psapi's GetPerformanceInfo block. Page counts (multiply by PageSize); the commit numbers are the
    system-wide commit charge and limit that "Committed" in Task Manager shows."""

    _fields_ = [
        ("cb", wt.DWORD),
        ("CommitTotal", ctypes.c_size_t),
        ("CommitLimit", ctypes.c_size_t),
        ("CommitPeak", ctypes.c_size_t),
        ("PhysicalTotal", ctypes.c_size_t),
        ("PhysicalAvailable", ctypes.c_size_t),
        ("SystemCache", ctypes.c_size_t),
        ("KernelTotal", ctypes.c_size_t),
        ("KernelPaged", ctypes.c_size_t),
        ("KernelNonpaged", ctypes.c_size_t),
        ("PageSize", ctypes.c_size_t),
        ("HandleCount", wt.DWORD),
        ("ProcessCount", wt.DWORD),
        ("ThreadCount", wt.DWORD),
    ]


psapi.GetPerformanceInfo.argtypes = [ctypes.POINTER(PERFORMANCE_INFORMATION), wt.DWORD]
psapi.GetPerformanceInfo.restype = wt.BOOL

MB = 1024 * 1024


def nt_query_growing(query, initial=1 << 20, limit=256 << 20):
    """Run an NT query that reports "buffer too small" until its buffer is big enough.

    Args:
        query: callable(buffer, size, ret_len_ptr) -> NTSTATUS (signed int).
        initial: first buffer size in bytes.
        limit: the largest buffer this will try; a query that still does not fit raises.

    Returns:
        (ctypes buffer, used length) - the buffer stays alive with the caller so pointers the kernel
        wrote into it (UNICODE_STRING buffers) remain valid.

    Raises:
        OSError: the query failed with any status other than a size mismatch, or never fit.
    """
    size = initial
    while size <= limit:
        buf = ctypes.create_string_buffer(size)
        ret = wt.ULONG(0)
        status = query(buf, size, ctypes.byref(ret)) & 0xFFFFFFFF
        if status in (STATUS_INFO_LENGTH_MISMATCH, STATUS_BUFFER_TOO_SMALL, STATUS_BUFFER_OVERFLOW):
            # The process list can grow between the two calls: leave headroom instead of the exact size.
            size = max(size * 2, ret.value + (256 << 10))
            continue
        if status != 0:
            raise OSError(f"NT query failed: 0x{status:08X}")
        return buf, ret.value
    raise OSError("NT query never fit its buffer")


def query_processes():
    """Snapshot every process and its threads with SystemExtendedProcessInformation.

    Returns:
        dict pid -> process dict (name, ppid, create, cpu_ms, memory and I/O counters, threads list of
        (tid, cpu_ms, ctx_switches, state, wait_reason, win32_start)).

    Raises:
        OSError: the system query failed.
    """
    buf, _used = nt_query_growing(
        lambda b, n, r: ntdll.NtQuerySystemInformation(SYSTEM_EXTENDED_PROCESS_INFORMATION, b, n, r),
        initial=8 << 20)
    base = ctypes.addressof(buf)
    raw = buf.raw
    procs = {}
    off = 0
    while True:
        next_off, nthreads = struct.unpack_from("<II", raw, off)
        ws_private = struct.unpack_from("<q", raw, off + 0x08)[0]
        hard_faults = struct.unpack_from("<I", raw, off + 0x10)[0]
        cycles = struct.unpack_from("<Q", raw, off + 0x18)[0]
        create, utime, ktime = struct.unpack_from("<qqq", raw, off + 0x20)
        name_len = struct.unpack_from("<H", raw, off + 0x38)[0]
        name_ptr = struct.unpack_from("<Q", raw, off + 0x40)[0]
        pid, ppid = struct.unpack_from("<QQ", raw, off + 0x50)
        handles = struct.unpack_from("<I", raw, off + 0x60)[0]
        vsize = struct.unpack_from("<Q", raw, off + 0x78)[0]
        pf_count = struct.unpack_from("<I", raw, off + 0x80)[0]
        (peak_ws, ws, _qppp, qpp, _qpnp, qnpp, pagefile, peak_pagefile,
         private_pages) = struct.unpack_from("<9Q", raw, off + 0x88)
        rops, wops, oops, rbytes, wbytes, obytes = struct.unpack_from("<6q", raw, off + 0xD0)
        name = "System Idle Process" if pid == 0 else ""
        if name_ptr and name_len:
            # The kernel points ImageName.Buffer into OUR buffer: translate the address to an offset.
            noff = name_ptr - base
            if 0 <= noff < len(raw):
                name = raw[noff:noff + name_len].decode("utf-16-le", "replace")
        threads = []
        toff = off + SPI_HEADER
        for _ in range(nthreads):
            tk, tu, _tc = struct.unpack_from("<qqq", raw, toff)
            tid = struct.unpack_from("<Q", raw, toff + 0x30)[0]
            ctxsw, tstate, wreason = struct.unpack_from("<III", raw, toff + 0x40)
            w32start = struct.unpack_from("<Q", raw, toff + 0x60)[0]
            threads.append((tid, (tk + tu) // 10000, ctxsw, tstate, wreason, w32start))
            toff += SETI_SIZE
        procs[pid] = {
            "pid": pid, "ppid": ppid, "name": name, "create": create,
            "cpu_ms": (utime + ktime) // 10000, "cycles": cycles,
            "handles": handles, "nthreads": nthreads,
            "ws": ws, "ws_priv": ws_private, "peak_ws": peak_ws,
            "commit": pagefile, "peak_commit": peak_pagefile, "priv_pages": private_pages,
            "vsize": vsize, "pf": pf_count, "hard_faults": hard_faults,
            "qpp": qpp, "qnpp": qnpp,
            "r_ops": rops, "w_ops": wops, "o_ops": oops,
            "r_bytes": rbytes, "w_bytes": wbytes, "o_bytes": obytes,
            "threads": threads,
        }
        if next_off == 0:
            break
        off += next_off
    return procs


SYSTEM_PROCESS_INFORMATION = 5  # the plain form: headers are all the birth tracker reads


def query_process_headers():
    """A light snapshot of every process: pid -> (ppid, create time, image name).

    Why a second, lighter query: the birth tracker runs every second to catch short-lived processes (a
    hook forwarder, a git call) that the 30-s full tick never sees; it skips every thread row.

    Returns:
        dict pid -> (ppid, create, name).

    Raises:
        OSError: the system query failed.
    """
    buf, _used = nt_query_growing(
        lambda b, n, r: ntdll.NtQuerySystemInformation(SYSTEM_PROCESS_INFORMATION, b, n, r), initial=4 << 20)
    base = ctypes.addressof(buf)
    raw = buf.raw
    out = {}
    off = 0
    while True:
        next_off = struct.unpack_from("<I", raw, off)[0]
        create = struct.unpack_from("<q", raw, off + 0x20)[0]
        name_len = struct.unpack_from("<H", raw, off + 0x38)[0]
        name_ptr = struct.unpack_from("<Q", raw, off + 0x40)[0]
        pid, ppid = struct.unpack_from("<QQ", raw, off + 0x50)
        name = ""
        if name_ptr and name_len:
            noff = name_ptr - base
            if 0 <= noff < len(raw):
                name = raw[noff:noff + name_len].decode("utf-16-le", "replace")
        out[pid] = (ppid, create, name)
        if next_off == 0:
            break
        off += next_off
    return out


def token_count():
    """System-wide Token objects and token handles (cheap: one NtQueryObject).

    Returns:
        (objects, handles), or (None, None) when the type census fails.
    """
    try:
        t = object_types().get("Token")
        return (t[0], t[1]) if t else (None, None)
    except OSError:
        return (None, None)


def open_limited(pid):
    """Open a process with PROCESS_QUERY_LIMITED_INFORMATION only (no suspend, no memory access).

    Args:
        pid: process id.

    Returns:
        A HANDLE value, or None when the process is gone or protected.
    """
    h = kernel32.OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, False, pid)
    return h or None


def image_path(pid):
    """Full image path of a process, or "" when it cannot be read (gone, protected).

    Args:
        pid: process id.

    Returns:
        The path string, possibly empty.
    """
    h = open_limited(pid)
    if not h:
        return ""
    try:
        n = wt.DWORD(1024)
        b = ctypes.create_unicode_buffer(n.value)
        if kernel32.QueryFullProcessImageNameW(h, 0, b, ctypes.byref(n)):
            return b.value
        return ""
    finally:
        kernel32.CloseHandle(h)


def command_line(pid):
    """A process's command line through ProcessCommandLineInformation (needs only the limited right).

    Args:
        pid: process id.

    Returns:
        The command line, or "" when it cannot be read.
    """
    h = open_limited(pid)
    if not h:
        return ""
    try:
        def q(b, n, r):
            return ntdll.NtQueryInformationProcess(h, PROCESS_COMMAND_LINE_INFORMATION, b, n, r)
        buf, _ = nt_query_growing(q, initial=4096, limit=1 << 20)
        raw = buf.raw
        length = struct.unpack_from("<H", raw, 0)[0]
        ptr = struct.unpack_from("<Q", raw, 8)[0]
        off = ptr - ctypes.addressof(buf)
        if length and 0 <= off < len(raw):
            return raw[off:off + length].decode("utf-16-le", "replace")
        return ""
    except OSError:
        return ""
    finally:
        kernel32.CloseHandle(h)


def gui_counts(pid):
    """GDI and USER object counts (current and peak) of a process.

    Args:
        pid: process id.

    Returns:
        dict with gdi, user, gdi_peak, user_peak, or {} when the process cannot be opened.
    """
    h = open_limited(pid)
    if not h:
        return {}
    try:
        return {"gdi": user32.GetGuiResources(h, 0), "user": user32.GetGuiResources(h, 1),
                "gdi_peak": user32.GetGuiResources(h, 2), "user_peak": user32.GetGuiResources(h, 4)}
    finally:
        kernel32.CloseHandle(h)


def thread_description(tid):
    """A thread's description (SetThreadDescription), or "" when it has none or cannot be opened.

    Args:
        tid: thread id.

    Returns:
        The description string.
    """
    if _GetThreadDescription is None:
        return ""
    h = kernel32.OpenThread(THREAD_QUERY_LIMITED_INFORMATION, False, tid)
    if not h:
        return ""
    try:
        p = ctypes.c_void_p()
        if _GetThreadDescription(h, ctypes.byref(p)) >= 0 and p.value:
            s = ctypes.wstring_at(p.value)
            kernel32.LocalFree(p)
            return s
        return ""
    finally:
        kernel32.CloseHandle(h)


def perf_info():
    """System-wide commit, RAM, cache and kernel memory, in MB, plus handle/process/thread counts.

    Returns:
        dict of numbers.

    Raises:
        OSError: GetPerformanceInfo failed.
    """
    pi = PERFORMANCE_INFORMATION()
    pi.cb = ctypes.sizeof(pi)
    if not psapi.GetPerformanceInfo(ctypes.byref(pi), pi.cb):
        raise OSError(ctypes.get_last_error(), "GetPerformanceInfo")
    pg = pi.PageSize
    return {
        "commit_mb": round(pi.CommitTotal * pg / MB), "commit_limit_mb": round(pi.CommitLimit * pg / MB),
        "commit_peak_mb": round(pi.CommitPeak * pg / MB),
        "ram_total_mb": round(pi.PhysicalTotal * pg / MB), "ram_avail_mb": round(pi.PhysicalAvailable * pg / MB),
        "cache_mb": round(pi.SystemCache * pg / MB),
        "kernel_paged_mb": round(pi.KernelPaged * pg / MB), "kernel_nonpaged_mb": round(pi.KernelNonpaged * pg / MB),
        "handles": pi.HandleCount, "processes": pi.ProcessCount, "threads": pi.ThreadCount,
    }


def disk_free(roots):
    """Free and total bytes (GB) per drive root.

    Args:
        roots: iterable of "C:\\"-style roots.

    Returns:
        dict root -> [free_gb, total_gb]; a drive that cannot be read is left out.
    """
    out = {}
    for r in roots:
        free, total, _tf = ctypes.c_ulonglong(), ctypes.c_ulonglong(), ctypes.c_ulonglong()
        if kernel32.GetDiskFreeSpaceExW(r, ctypes.byref(free), ctypes.byref(total), ctypes.byref(_tf)):
            out[r[0]] = [round(free.value / 2**30, 2), round(total.value / 2**30, 1)]
    return out


def pool_tags(top=30, always=("Toke", "SeAt", "SeTd", "SeTl", "SeDt", "MmSt", "File", "Ntff", "FMfn")):
    """The kernel pool by tag: the top tags by bytes plus a fixed list (the 11-03 token leak's tags).

    Args:
        top: how many of the largest tags to keep.
        always: tags reported even when they are not in the top.

    Returns:
        dict tag -> [paged_mb, nonpaged_mb, paged_allocs - frees, nonpaged_allocs - frees].

    Raises:
        OSError: the system query failed.
    """
    buf, _ = nt_query_growing(
        lambda b, n, r: ntdll.NtQuerySystemInformation(SYSTEM_POOLTAG_INFORMATION, b, n, r), initial=1 << 20)
    raw = buf.raw
    count = struct.unpack_from("<I", raw, 0)[0]
    rows = []
    for i in range(count):
        o = 8 + i * 40
        tag = raw[o:o + 4].decode("latin-1")
        pa, pf = struct.unpack_from("<II", raw, o + 4)
        pused = struct.unpack_from("<Q", raw, o + 16)[0]
        na, nf = struct.unpack_from("<II", raw, o + 24)
        nused = struct.unpack_from("<Q", raw, o + 32)[0]
        rows.append((tag, pused, nused, pa - pf, na - nf))
    rows.sort(key=lambda r: r[1] + r[2], reverse=True)
    keep = {r[0]: r for r in rows[:top]}
    for r in rows:
        if r[0] in always:
            keep[r[0]] = r
    return {t: [round(p / MB, 1), round(n / MB, 1), pc, nc] for t, (_t, p, n, pc, nc) in keep.items()}


def object_types():
    """System-wide object and handle counts per object type (Token, Process, Thread, File, ...).

    Returns:
        dict type name -> [objects, handles].

    Raises:
        OSError: the query failed.
    """
    buf, _ = nt_query_growing(
        lambda b, n, r: ntdll.NtQueryObject(None, OBJECT_TYPES_INFORMATION, b, n, r), initial=64 << 10)
    raw = buf.raw
    base = ctypes.addressof(buf)
    n = struct.unpack_from("<I", raw, 0)[0]
    off = 8  # the first OBJECT_TYPE_INFORMATION is pointer-aligned after the ULONG count
    out = {}
    for _ in range(n):
        name_len, name_max = struct.unpack_from("<HH", raw, off)
        name_ptr = struct.unpack_from("<Q", raw, off + 8)[0]
        objs, hnds = struct.unpack_from("<II", raw, off + 16)
        noff = name_ptr - base
        name = raw[noff:noff + name_len].decode("utf-16-le", "replace") if 0 <= noff < len(raw) else "?"
        out[name] = [objs, hnds]
        # Each 104-byte entry is followed by its name buffer; the next entry starts pointer-aligned.
        off += 104 + ((name_max + 7) & ~7)
    return out


# ---------------------------------------------------------------------------------------------------
# Agentmaster instances and their trees
# ---------------------------------------------------------------------------------------------------

def instance_of_path(path):
    """Which Agentmaster instance a GUI image path belongs to.

    Args:
        path: the full image path of an Agentmaster.exe / WindowsTerminal.exe.

    Returns:
        "prod" (a Release layout), "dev" (a Debug layout), "other" (any other copy, e.g. the stale
        all-users portable install), or None when the path is not an Agentmaster GUI.
    """
    p = path.lower()
    if not (p.endswith("\\agentmaster.exe") or (p.endswith("\\windowsterminal.exe") and "agentmaster" in p)):
        return None
    if "\\agentmaster-layouts\\release" in p:
        return "prod"
    if "\\agentmaster-layouts\\debug" in p:
        return "dev"
    return "other"


ROLE_KEYS_NODE = ("lazymcp", "store-mailbox", "catalog", "chrome-devtools", "scriptmcp", "tampermonkey",
                  "playwright", "context7", "mcp-remote", "mcp")


def classify(name, cmd):
    """A short role for a tree process, so aggregates say WHAT holds memory (a claude, a hook forwarder,
    an MCP server) rather than only an image name.

    Args:
        name: image name (e.g. "node.exe").
        cmd: command line ("" when unreadable).

    Returns:
        Role string such as "claude", "claude:headless", "ps:hook-forwarder", "node:lazymcp",
        "python:voice_worker.py", or the lower-cased image name.
    """
    n = name.lower()
    c = (cmd or "").lower()
    if n == "claude.exe":
        if "--bg-pty-host" in c:
            return "claude:bg-host"
        if re.search(r"(^|\s)(-p|--print)(\s|$)", c) or "stream-json" in c:
            return "claude:headless"
        if re.search(r"(^|\s)attach(\s|$)", c):
            return "claude:attach"
        if re.search(r"(^|\s)daemon(\s|$)", c):
            return "claude:daemon"
        return "claude"
    if n in ("node.exe", "bun.exe", "deno.exe"):
        for key in ROLE_KEYS_NODE:
            if key in c:
                return f"node:{key}"
        return "node"
    if n.startswith("python") or n == "uv.exe" or n == "uvx.exe":
        m = re.search(r"([\w\-.]+\.py)\b", c)
        if m:
            return f"python:{m.group(1)}"
        m = re.search(r"\s-m\s+([\w\-.]+)", c)
        if m:
            return f"python:-m {m.group(1)}"
        return n.replace(".exe", "")
    if n in ("pwsh.exe", "powershell.exe"):
        if "agentmaster-hook.ps1" in c:
            return "ps:hook-forwarder"
        if "agentmaster-ask.ps1" in c:
            return "ps:ask"
        return "ps:" + n.replace(".exe", "")
    if n == "cmd.exe":
        return "cmd"
    return n


def build_trees(procs, roots):
    """Every descendant of each instance's GUI process.

    A child counts only when it was created after its parent: pids are reused, and a long-dead parent's
    pid may now belong to an unrelated process.

    Args:
        procs: query_processes() result.
        roots: dict pid -> instance name for the GUI processes.

    Returns:
        dict pid -> instance name for every tree member (the roots included).
    """
    children = {}
    for p in procs.values():
        children.setdefault(p["ppid"], []).append(p["pid"])
    member = {}
    for root, inst in roots.items():
        stack = [root]
        member[root] = inst
        while stack:
            cur = stack.pop()
            cur_create = procs[cur]["create"]
            for ch in children.get(cur, ()):
                if ch == cur or ch in member:
                    continue
                if procs[ch]["create"] < cur_create:
                    continue  # pid reuse: this "child" predates its parent
                member[ch] = inst
                stack.append(ch)
    return member


# ---------------------------------------------------------------------------------------------------
# Files and folders
# ---------------------------------------------------------------------------------------------------

KEY_FILES = [
    "hooks.log", "autorunner.log", "scanner.log", "forwarder-errors.log", "voice.log", "messaging.log",
    "sessions.db", "sessions.db-wal", "sessions.db-shm", "sessions.json", "settings.json",
    "tab-trail.json", "open-windows.json", "last-seen-running.json", "filter-folders.json",
    "recent-dirs.json", "dir-colors.json", "templates.json",
    "messaging/telegram/state.json", "messaging/telegram/state.json.prev",
    # MESSAGING.md 21.64: the bot's state store; state.json is its export (rewritten about twice an hour) once it exists.
    "messaging/telegram/state.db", "messaging/telegram/state.db-wal",
    "messaging/telegram/outbox/outbox.jsonl", "messaging/telegram/outbox/dead.jsonl",
    "messaging/telegram/filelinks.json",
]


def stat_key_files(profile):
    """Size and mtime of each key file of a profile, plus the windows/ records (no file is opened).

    Args:
        profile: the profile folder.

    Returns:
        dict relative path -> [size_bytes, mtime_unix_s]; missing files are left out.
    """
    out = {}
    for rel in KEY_FILES:
        try:
            st = os.stat(os.path.join(profile, rel))
            out[rel] = [st.st_size, round(st.st_mtime, 3)]
        except OSError:
            pass
    try:
        for e in os.scandir(os.path.join(profile, "windows")):
            if e.is_file():
                st = e.stat()
                out["windows/" + e.name] = [st.st_size, round(st.st_mtime, 3)]
    except OSError:
        pass
    return out


def tree_size(path, deadline):
    """Recursive size and file count of a folder by listing only (os.scandir never opens files).

    Args:
        path: folder (or file) path.
        deadline: time.monotonic() after which the walk stops early (marked partial).

    Returns:
        (bytes, files, partial_flag).
    """
    total = 0
    files = 0
    partial = False
    stack = [path]
    while stack:
        if time.monotonic() > deadline:
            partial = True
            break
        cur = stack.pop()
        try:
            with os.scandir(cur) as it:
                for e in it:
                    try:
                        if e.is_dir(follow_symlinks=False):
                            stack.append(e.path)
                        else:
                            total += e.stat(follow_symlinks=False).st_size
                            files += 1
                    except OSError:
                        pass
        except NotADirectoryError:
            try:
                total += os.stat(cur).st_size
                files += 1
            except OSError:
                pass
        except OSError:
            pass
    return total, files, partial


def folder_census(root, budget_s=120):
    """Size of each top-level entry of a folder (recursive), for "what takes the disk space".

    Args:
        root: the folder.
        budget_s: total seconds the walk may take; entries walked after it are marked partial.

    Returns:
        dict entry name -> [mb, files, partial(0/1)], plus "_elapsed_s".
    """
    t0 = time.monotonic()
    deadline = t0 + budget_s
    out = {}
    try:
        entries = list(os.scandir(root))
    except OSError as ex:
        return {"_error": str(ex)}
    for e in entries:
        b, f, part = tree_size(e.path, deadline)
        out[e.name] = [round(b / MB, 2), f, int(part)]
    out["_elapsed_s"] = round(time.monotonic() - t0, 2)
    return out


def claude_heartbeats(home, pids):
    """Claude Code's own presence status for each live claude.exe (idle / busy / waiting ...).

    Args:
        home: the Claude config folder (~/.claude).
        pids: claude.exe pids to look up.

    Returns:
        dict pid -> [status, sessionId prefix, kind]; a pid without a heartbeat is left out.
    """
    out = {}
    for pid in pids:
        try:
            with open(os.path.join(home, "sessions", f"{pid}.json"), "r", encoding="utf-8") as f:
                d = json.load(f)
            out[pid] = [d.get("status", "?"), (d.get("sessionId") or "")[:8], d.get("kind", "?")]
        except (OSError, ValueError):
            pass
    return out


# ---------------------------------------------------------------------------------------------------
# The sampler
# ---------------------------------------------------------------------------------------------------

class Sampler:
    """Holds the caches that must outlive one tick (per-process identity, GUI thread names) and writes
    each record kind on its own cadence."""

    def __init__(self, out_path, args):
        """Open the output (append) and set the cadences.

        Args:
            out_path: the JSONL file.
            args: parsed command-line options.
        """
        self.out = open(out_path, "a", encoding="utf-8")
        self.args = args
        self.home = os.path.expanduser("~")
        self.profiles = {"prod": os.path.join(self.home, ".agentmaster"),
                         "dev": os.path.join(self.home, ".agentmaster-dev")}
        self.claude_home = os.path.join(self.home, ".claude")
        self.ident = {}       # (pid, create) -> {"name", "role", "inst"} for tree members already announced
        self.gui_path = {}    # (pid, create) -> instance name (None = not a GUI) for Agentmaster.exe candidates
        self.gui_threads = set()  # (pid, tid) already announced
        self.last = {"files": 0.0, "slow": 0.0, "folders": 0.0, "claude": 0.0}
        # Birth tracking (every second): the previous light snapshot, the known tree membership by
        # (pid, create), and the per-window tallies flushed with each fast record.
        self.prev_heads = None
        self.tree_ident = {}   # (pid, create) -> instance, from fast ticks and classified births
        self.births = {}       # instance -> {"parent>child": count}; "machine" -> {name: count}
        self.birth_total = {"machine": 0}

    def scan_births(self):
        """Diff a light process snapshot against the previous one and tally every new process: by
        instance tree (with parent > child image names) or, outside the trees, by image name.

        Each tree birth is also written as a "birth" record with its command line (when it is still
        alive to be read), so hook forwarders, git calls and MCP launches can be told apart later.
        """
        heads = query_process_headers()
        prev = self.prev_heads
        self.prev_heads = heads
        if prev is None:
            return
        for pid, (ppid, create, name) in heads.items():
            old = prev.get(pid)
            if old is not None and old[1] == create:
                continue  # the same process as last second
            if pid <= 4:
                continue
            inst = None
            cur, cur_create, hops = ppid, create, 0
            parent_name = heads.get(ppid, (0, 0, "?"))[2] if heads.get(ppid, (0, 0, ""))[1] <= create else "?"
            while cur and hops < 64:
                h = heads.get(cur)
                if h is None or h[1] > cur_create:
                    break  # parent gone or a reused pid: stop the walk
                inst = self.tree_ident.get((cur, h[1]))
                if inst:
                    break
                cur, cur_create, hops = h[0], h[1], hops + 1
            self.birth_total["machine"] += 1
            if inst:
                self.tree_ident[(pid, create)] = inst
                key = f"{parent_name.lower()}>{name.lower()}"
                d = self.births.setdefault(inst, {})
                d[key] = d.get(key, 0) + 1
                self.birth_total[inst] = self.birth_total.get(inst, 0) + 1
                self.emit({"k": "birth", "pid": pid, "ppid": ppid, "create": create, "name": name,
                           "parent": parent_name, "inst": inst, "cmd": command_line(pid)[:300]})
            else:
                d = self.births.setdefault("machine", {})
                d[name.lower()] = d.get(name.lower(), 0) + 1

    def emit(self, rec):
        """Write one record line and flush it, so a reader can follow the file while it grows.

        Args:
            rec: the record's fields; the UTC "t" and local "lt" stamps are put in front of them.

        Raises:
            OSError: the output file cannot be written (disk full) - the sampler stops, by design.
        """
        now = datetime.datetime.now(datetime.timezone.utc)
        rec = {"t": now.strftime("%Y-%m-%dT%H:%M:%S.%f")[:-3] + "Z",
               "lt": datetime.datetime.now().strftime("%H:%M:%S"), **rec}
        self.out.write(json.dumps(rec, separators=(",", ":")) + "\n")
        self.out.flush()

    def error(self, where, ex):
        """Record a failed section without stopping the sampler.

        Args:
            where: the section's name ("fast", "slow", "births", ...).
            ex: the exception it raised; its type, message and the traceback's tail are recorded.
        """
        self.emit({"k": "error", "where": where, "msg": f"{type(ex).__name__}: {ex}",
                   "tb": traceback.format_exc()[-600:]})

    def find_roots(self, procs):
        """The GUI process of each running Agentmaster instance (image paths are cached per pid + create time,
        so a GUI is opened once in its life, not once a tick).

        Args:
            procs: query_processes() result.

        Returns:
            dict pid -> instance name.
        """
        roots = {}
        for p in procs.values():
            n = p["name"].lower()
            if n not in ("agentmaster.exe", "windowsterminal.exe"):
                continue
            key = (p["pid"], p["create"])
            if key not in self.gui_path:
                self.gui_path[key] = instance_of_path(image_path(p["pid"]))
            inst = self.gui_path[key]
            if inst:
                roots[p["pid"]] = inst
        return roots

    def tick_fast(self):
        """One fast sample: system, disks, every tree process, GUI details, top non-tree processes.

        Returns:
            (procs, member, roots): the process snapshot, pid -> instance for every tree member, and
            pid -> instance for the GUI roots (the files tick reads the claude.exe members from it).

        Raises:
            OSError: the process snapshot failed (run() records it and goes on).
        """
        rec = {"k": "fast"}
        try:
            rec["sys"] = perf_info()
        except OSError as ex:
            self.error("perf_info", ex)
        rec["disk"] = disk_free(["C:\\", "K:\\", "Q:\\", "X:\\"])
        procs = query_processes()
        roots = self.find_roots(procs)
        member = build_trees(procs, roots)
        rec["roots"] = {inst: pid for pid, inst in roots.items()}

        # Announce new tree members once (identity + command line), then use the cached role.
        for pid, inst in member.items():
            p = procs[pid]
            key = (pid, p["create"])
            if key not in self.ident:
                cmd = command_line(pid)
                role = "gui" if pid in roots else classify(p["name"], cmd)
                self.ident[key] = {"role": role, "inst": inst}
                self.emit({"k": "proc", "pid": pid, "ppid": p["ppid"], "create": p["create"],
                           "name": p["name"], "inst": inst, "role": role, "cmd": cmd[:400]})

        insts = {}
        rows = []
        for pid, inst in member.items():
            p = procs[pid]
            role = self.ident[(pid, p["create"])]["role"]
            agg = insts.setdefault(inst, {"n": 0, "commit_mb": 0.0, "ws_mb": 0.0, "wspriv_mb": 0.0,
                                          "cpu_ms": 0, "w_bytes": 0, "r_bytes": 0, "o_bytes": 0,
                                          "handles": 0, "threads": 0, "roles": {}})
            agg["n"] += 1
            agg["commit_mb"] += p["commit"] / MB
            agg["ws_mb"] += p["ws"] / MB
            agg["wspriv_mb"] += p["ws_priv"] / MB
            agg["cpu_ms"] += p["cpu_ms"]
            agg["w_bytes"] += p["w_bytes"]
            agg["r_bytes"] += p["r_bytes"]
            agg["o_bytes"] += p["o_bytes"]
            agg["handles"] += p["handles"]
            agg["threads"] += p["nthreads"]
            r = agg["roles"].setdefault(role, [0, 0.0, 0.0, 0])
            r[0] += 1
            r[1] += p["commit"] / MB
            r[2] += p["ws_priv"] / MB
            r[3] += p["cpu_ms"]
            rows.append([pid, role, inst, round(p["commit"] / MB, 1), round(p["ws"] / MB, 1),
                         round(p["ws_priv"] / MB, 1), p["cpu_ms"], p["r_bytes"], p["w_bytes"], p["o_bytes"],
                         p["handles"], p["nthreads"], p["hard_faults"], p["create"]])
        for agg in insts.values():
            for k in ("commit_mb", "ws_mb", "wspriv_mb"):
                agg[k] = round(agg[k], 1)
            agg["roles"] = {k: [v[0], round(v[1], 1), round(v[2], 1), v[3]] for k, v in agg["roles"].items()}
        rec["inst"] = insts
        rec["rows"] = rows

        # The GUI processes in detail: counters, GDI/USER, every thread's CPU.
        guis = {}
        for pid, inst in roots.items():
            p = procs[pid]
            g = {k: p[k] for k in ("pid", "create", "cpu_ms", "cycles", "handles", "nthreads", "ws", "ws_priv",
                                   "peak_ws", "commit", "peak_commit", "vsize", "pf", "hard_faults", "qpp", "qnpp",
                                   "r_ops", "w_ops", "o_ops", "r_bytes", "w_bytes", "o_bytes")}
            g.update(gui_counts(pid))
            g["thr"] = [[t[0], t[1], t[2], t[3], t[4]] for t in p["threads"]]
            for t in p["threads"]:
                if (pid, t[0]) not in self.gui_threads:
                    self.gui_threads.add((pid, t[0]))
                    self.emit({"k": "thread", "pid": pid, "inst": inst, "tid": t[0],
                               "start": f"0x{t[5]:X}", "desc": thread_description(t[0])})
            guis[inst + ":" + str(pid)] = g
        rec["gui"] = guis

        # The rest of the machine for context: top processes by commit outside every tree, and by name.
        others = [p for pid, p in procs.items() if pid not in member and pid > 4]
        others.sort(key=lambda p: p["commit"], reverse=True)
        rec["top_other"] = [[p["pid"], p["name"], round(p["commit"] / MB), round(p["ws_priv"] / MB), p["cpu_ms"]]
                            for p in others[:20]]
        byname = {}
        for p in others:
            b = byname.setdefault(p["name"].lower(), [0, 0.0, 0.0, 0])
            b[0] += 1
            b[1] += p["commit"] / MB
            b[2] += p["ws_priv"] / MB
            b[3] += p["cpu_ms"]
        top_names = sorted(byname.items(), key=lambda kv: kv[1][1], reverse=True)[:25]
        rec["other_by_name"] = {k: [v[0], round(v[1]), round(v[2]), v[3]] for k, v in top_names}
        rec["machine_cpu_ms"] = sum(p["cpu_ms"] for pid, p in procs.items() if pid != 0)
        rec["idle_cpu_ms"] = procs.get(0, {}).get("cpu_ms", 0)
        # Births since the last fast record (tallied by the 1-s tracker), then reset the window.
        rec["births"] = self.births
        rec["birth_total"] = dict(self.birth_total)
        self.births = {}
        rec["token"] = token_count()
        # Keep the tree membership current for the birth tracker's ancestor walk.
        for pid, inst in member.items():
            self.tree_ident[(pid, procs[pid]["create"])] = inst
        if len(self.tree_ident) > 200000:  # bound the cache over a long run: keep only live members
            self.tree_ident = {(pid, procs[pid]["create"]): inst for pid, inst in member.items()}
        self.emit(rec)
        return procs, member, roots

    def tick_files(self, procs, member):
        """Key files of each profile, and Claude's heartbeat status for each tree claude.exe.

        Args:
            procs: the fast tick's process snapshot (for the image names).
            member: pid -> instance for every tree member (which claude.exe heartbeats to read).
        """
        rec = {"k": "files", "prof": {}}
        for inst, prof in self.profiles.items():
            if os.path.isdir(prof):
                rec["prof"][inst] = stat_key_files(prof)
        claude_pids = [pid for pid in member if procs[pid]["name"].lower() == "claude.exe"]
        rec["hb"] = {str(k): v for k, v in claude_heartbeats(self.claude_home, claude_pids).items()}
        self.emit(rec)

    def tick_slow(self):
        """The kernel pool by tag and the object census (the token-leak watch of the 11-03 audit)."""
        rec = {"k": "slow"}
        try:
            rec["pool"] = pool_tags()
        except OSError as ex:
            self.error("pool_tags", ex)
        try:
            ot = object_types()
            rec["objtypes"] = {k: v for k, v in ot.items()
                               if k in ("Token", "Process", "Thread", "File", "Event", "Section", "Key",
                                        "Semaphore", "Mutant", "Job", "ALPC Port", "WaitCompletionPacket",
                                        "IoCompletion", "TpWorkerFactory", "EtwRegistration", "Desktop",
                                        "Composition", "DxgkSharedResource", "DxgkSharedSyncObject",
                                        "DxgkCompositionObject", "DxgkSharedSwapChainObject",
                                        "DxgkDisplayManagerObject", "DxgkSharedProtectedSessionObject")}
        except OSError as ex:
            self.error("object_types", ex)
        self.emit(rec)

    def tick_folders(self):
        """Each profile's size by top-level entry."""
        rec = {"k": "folders", "prof": {}}
        for inst, prof in self.profiles.items():
            if os.path.isdir(prof):
                rec["prof"][inst] = folder_census(prof, budget_s=90)
        self.emit(rec)

    def tick_claude(self):
        """~/.claude's size by top-level entry (Claude Code's own disk use the fleet drives)."""
        self.emit({"k": "claude", "home": folder_census(self.claude_home, budget_s=240)})

    def run(self):
        """Sample until --hours have passed (or the process is ended)."""
        end = time.monotonic() + self.args.hours * 3600
        self.emit({"k": "start", "args": vars(self.args), "pid": os.getpid()})
        nxt = time.monotonic()
        while time.monotonic() < end:
            t0 = time.monotonic()
            procs = member = None
            try:
                procs, member, _roots = self.tick_fast()
            except Exception as ex:  # noqa: BLE001 - a sampler must never die on one bad tick
                self.error("fast", ex)
            now = time.monotonic()
            for name, period, fn in (("files", self.args.files, lambda: self.tick_files(procs, member)),
                                     ("slow", self.args.slow, self.tick_slow),
                                     ("folders", self.args.folders, self.tick_folders),
                                     ("claude", self.args.claude_home, self.tick_claude)):
                if name == "files" and procs is None:
                    continue
                if now - self.last[name] >= period:
                    self.last[name] = now
                    try:
                        fn()
                    except Exception as ex:  # noqa: BLE001
                        self.error(name, ex)
            spent = time.monotonic() - t0
            print(f"{datetime.datetime.now():%H:%M:%S} tick {spent * 1000:.0f} ms", flush=True)
            nxt += self.args.fast
            if nxt < time.monotonic():
                nxt = time.monotonic()  # a slow tick (folder walk) - do not try to catch up in a burst
            # Between fast ticks, scan for new processes every --birth seconds.
            while True:
                remaining = nxt - time.monotonic()
                if remaining <= 0:
                    break
                time.sleep(min(self.args.birth, remaining))
                try:
                    self.scan_births()
                except Exception as ex:  # noqa: BLE001
                    self.error("births", ex)
        self.emit({"k": "end"})


def main():
    """Parse options and run the sampler."""
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("out")
    ap.add_argument("--hours", type=float, default=3.2)
    ap.add_argument("--fast", type=float, default=30)
    ap.add_argument("--files", type=float, default=60)
    ap.add_argument("--slow", type=float, default=300)
    ap.add_argument("--folders", type=float, default=900)
    ap.add_argument("--claude-home", type=float, default=1800)
    ap.add_argument("--birth", type=float, default=1.0, help="seconds between process-birth scans")
    args = ap.parse_args()
    Sampler(args.out, args).run()


if __name__ == "__main__":
    main()
