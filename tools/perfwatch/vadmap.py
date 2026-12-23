"""vadmap.py - what a RUNNING process's commit is made of, read without suspending it.

Why: "Agentmaster.exe commits 1.9 GB" says nothing about what holds it. This walks the target's address space
with VirtualQueryEx (a kernel query per region; the target keeps running) and groups the committed bytes the
way a leak hunt needs them:
  * by region type x state (image / mapped / private, committed / reserved),
  * private commit by ALLOCATION (one VirtualAlloc), tagged when the allocation is a thread stack (from each
    thread's TEB), a segment-heap segment, a segment-heap large block (from the heap's own metadata, read
    with ReadProcessMemory), or a TEB/PEB page,
  * untagged private allocations grouped into SIZE FAMILIES (same reserved span): a family with one member
    per terminal (WT's text buffers reserve their whole scrollback and commit on demand) or per tab shows
    up as a count x size,
  * mapped commit by backing file (pagefile-backed sections - shared memory such as GPU surfaces - have no
    file), image commit by module.

Access: PROCESS_QUERY_INFORMATION | PROCESS_VM_READ on the target, THREAD_QUERY_LIMITED_INFORMATION on its
threads. Nothing is suspended or written. A region can change between two queries (the target allocates
while we walk): totals are a snapshot accurate to a few MB, not to the byte.

Usage:
    python -I vadmap.py <pid> [--json out.json] [--top 25]

Segment-heap layout (Windows 11 26200, from tools/leakhunt/segheap.py's PDB reading):
    _SEGMENT_HEAP: Signature +0x10 (0xDDEEDDEE), LargeAllocMetadata (RTL_RB_TREE) +0x48,
                   SegContexts[2] +0x140, 0xC0 bytes each
    _HEAP_SEG_CONTEXT: SegmentMask +0x00, SegmentListHead +0x48 (LIST_ENTRY; a segment's ListEntry is at
                   its base)
    _HEAP_LARGE_ALLOC_DATA: TreeNode (RTL_BALANCED_NODE: Left +0, Right +8, Parent +0x10),
                   VirtualAddress +0x18 (low 16 bits are flags), AllocationSize +0x20 (bytes)
Every value read from the heap is cross-checked against the VAD walk (a tagged base must be a real private
allocation base), and the counts of rejected entries are printed, so a layout drift shows instead of lying.
"""

import argparse
import collections
import ctypes
import ctypes.wintypes as wt
import json
import struct
import sys
import time

kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
ntdll = ctypes.WinDLL("ntdll")
psapi = ctypes.WinDLL("psapi", use_last_error=True)

PROCESS_QUERY_INFORMATION = 0x0400
PROCESS_VM_READ = 0x0010
THREAD_QUERY_LIMITED_INFORMATION = 0x0800
MEM_COMMIT, MEM_RESERVE, MEM_FREE = 0x1000, 0x2000, 0x10000
MEM_PRIVATE, MEM_MAPPED, MEM_IMAGE = 0x20000, 0x40000, 0x1000000
TYPE_NAME = {MEM_PRIVATE: "private", MEM_MAPPED: "mapped", MEM_IMAGE: "image"}
SEGMENT_HEAP_SIGNATURE = 0xDDEEDDEE
MB = 1024 * 1024


class MBI(ctypes.Structure):
    """MEMORY_BASIC_INFORMATION (64-bit layout)."""

    _fields_ = [("BaseAddress", ctypes.c_ulonglong), ("AllocationBase", ctypes.c_ulonglong),
                ("AllocationProtect", wt.DWORD), ("PartitionId", wt.WORD), ("_pad0", wt.WORD),
                ("RegionSize", ctypes.c_ulonglong), ("State", wt.DWORD), ("Protect", wt.DWORD),
                ("Type", wt.DWORD), ("_pad1", wt.DWORD)]


kernel32.OpenProcess.argtypes = [wt.DWORD, wt.BOOL, wt.DWORD]
kernel32.OpenProcess.restype = wt.HANDLE
kernel32.OpenThread.argtypes = [wt.DWORD, wt.BOOL, wt.DWORD]
kernel32.OpenThread.restype = wt.HANDLE
kernel32.VirtualQueryEx.argtypes = [wt.HANDLE, ctypes.c_void_p, ctypes.POINTER(MBI), ctypes.c_size_t]
kernel32.VirtualQueryEx.restype = ctypes.c_size_t
kernel32.ReadProcessMemory.argtypes = [wt.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t,
                                       ctypes.POINTER(ctypes.c_size_t)]
kernel32.ReadProcessMemory.restype = wt.BOOL
kernel32.CloseHandle.argtypes = [wt.HANDLE]
psapi.GetMappedFileNameW.argtypes = [wt.HANDLE, ctypes.c_void_p, wt.LPWSTR, wt.DWORD]
psapi.GetMappedFileNameW.restype = wt.DWORD
ntdll.NtQueryInformationProcess.argtypes = [wt.HANDLE, wt.ULONG, ctypes.c_void_p, wt.ULONG, ctypes.POINTER(wt.ULONG)]
ntdll.NtQueryInformationThread.argtypes = [wt.HANDLE, wt.ULONG, ctypes.c_void_p, wt.ULONG, ctypes.POINTER(wt.ULONG)]


class Target:
    """An open handle on the target plus safe memory reads."""

    def __init__(self, pid):
        """Open the target for queries and reads.

        Args:
            pid: process id.

        Raises:
            OSError: the process cannot be opened with query + read rights.
        """
        self.pid = pid
        self.h = kernel32.OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, False, pid)
        if not self.h:
            raise OSError(ctypes.get_last_error(), f"OpenProcess({pid})")

    def read(self, addr, size):
        """Read target memory.

        Args:
            addr: address in the target.
            size: bytes.

        Returns:
            bytes, or None when the range is not readable (freed or decommitted under our feet).
        """
        buf = ctypes.create_string_buffer(size)
        got = ctypes.c_size_t(0)
        if not kernel32.ReadProcessMemory(self.h, ctypes.c_void_p(addr), buf, size, ctypes.byref(got)):
            return None
        return buf.raw[:got.value]

    def q(self, addr):
        """Read one little-endian qword of target memory (a pointer or counter in a heap structure).

        Args:
            addr: address in the target.

        Returns:
            The value, or None when the 8 bytes are not readable (freed under our feet).
        """
        b = self.read(addr, 8)
        return struct.unpack("<Q", b)[0] if b and len(b) == 8 else None

    def mapped_name(self, addr):
        """The NT path of the file backing a mapped or image view.

        Args:
            addr: any address inside the view.

        Returns:
            The \\Device\\... path, or "" for a pagefile-backed section (shared memory) or an unknown view.
        """
        b = ctypes.create_unicode_buffer(1024)
        n = psapi.GetMappedFileNameW(self.h, ctypes.c_void_p(addr), b, 1024)
        return b.value if n else ""


def walk_regions(t):
    """Every region of the user address space.

    Args:
        t: Target.

    Returns:
        list of (base, alloc_base, size, state, protect, type, alloc_protect).
    """
    regions = []
    addr = 0
    mbi = MBI()
    top = 0x7FFFFFFF0000
    while addr < top:
        if not kernel32.VirtualQueryEx(t.h, ctypes.c_void_p(addr), ctypes.byref(mbi), ctypes.sizeof(mbi)):
            break
        regions.append((mbi.BaseAddress, mbi.AllocationBase, mbi.RegionSize, mbi.State, mbi.Protect, mbi.Type,
                        mbi.AllocationProtect))
        nxt = mbi.BaseAddress + mbi.RegionSize
        if nxt <= addr:
            break
        addr = nxt
    return regions


def thread_tebs(pid):
    """TEB addresses of the target's threads (ThreadBasicInformation; only the limited query right).

    Args:
        pid: process id.

    Returns:
        dict tid -> TEB address.
    """
    # Enumerate the threads with a Toolhelp snapshot (no rights on the target needed for the list).
    TH32CS_SNAPTHREAD = 0x4

    class THREADENTRY32(ctypes.Structure):
        _fields_ = [("dwSize", wt.DWORD), ("cntUsage", wt.DWORD), ("th32ThreadID", wt.DWORD),
                    ("th32OwnerProcessID", wt.DWORD), ("tpBasePri", wt.LONG), ("tpDeltaPri", wt.LONG),
                    ("dwFlags", wt.DWORD)]

    kernel32.CreateToolhelp32Snapshot.restype = wt.HANDLE
    snap = kernel32.CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0)
    te = THREADENTRY32()
    te.dwSize = ctypes.sizeof(te)
    tids = []
    if kernel32.Thread32First(snap, ctypes.byref(te)):
        while True:
            if te.th32OwnerProcessID == pid:
                tids.append(te.th32ThreadID)
            if not kernel32.Thread32Next(snap, ctypes.byref(te)):
                break
    kernel32.CloseHandle(snap)
    tebs = {}
    for tid in tids:
        h = kernel32.OpenThread(THREAD_QUERY_LIMITED_INFORMATION, False, tid)
        if not h:
            continue
        # THREAD_BASIC_INFORMATION: ExitStatus(4)+pad(4), TebBaseAddress(8), ClientId(16), Affinity(8), Priority(4), Base(4)
        buf = ctypes.create_string_buffer(48)
        ret = wt.ULONG()
        if ntdll.NtQueryInformationThread(h, 0, buf, 48, ctypes.byref(ret)) == 0:
            tebs[tid] = struct.unpack_from("<Q", buf.raw, 8)[0]
        kernel32.CloseHandle(h)
    return tebs


def peb_address(t):
    """The target's PEB address, where the process heap list (NumberOfHeaps, ProcessHeaps) is read from.

    Args:
        t: Target.

    Returns:
        The PEB's address, or None when ProcessBasicInformation fails.
    """
    buf = ctypes.create_string_buffer(48)
    ret = wt.ULONG()
    if ntdll.NtQueryInformationProcess(t.h, 0, buf, 48, ctypes.byref(ret)) != 0:
        return None
    return struct.unpack_from("<Q", buf.raw, 8)[0]


def heap_facts(t, peb, private_bases):
    """Segment-heap segments and large blocks of every process heap, from the heaps' own metadata.

    Args:
        t: Target.
        peb: PEB address.
        private_bases: set of private allocation bases from the VAD walk (the cross-check).

    Returns:
        dict with "heaps" (address -> kind), "segments" (base -> heap), "large" (base -> (heap, size)),
        and "rejected" counters.
    """
    out = {"heaps": {}, "segments": {}, "large": {}, "rejected": collections.Counter(), "ranges": [],
           "roots": {}}
    n = t.read(peb + 0xE8, 4)
    arr = t.q(peb + 0xF0)
    if not n or not arr:
        out["rejected"]["peb"] += 1
        return out
    count = struct.unpack("<I", n)[0]
    raw = t.read(arr, 8 * count) or b""
    heaps = [struct.unpack_from("<Q", raw, 8 * i)[0] for i in range(len(raw) // 8)]
    for hp in heaps:
        sig = t.read(hp + 0x10, 4)
        if sig and struct.unpack("<I", sig)[0] == SEGMENT_HEAP_SIGNATURE:
            out["heaps"][hp] = "segment"
        else:
            out["heaps"][hp] = "nt"
            continue
        # Segments of both contexts: walk each SegmentListHead (bounded).
        for ctx_i in range(2):
            ctx = hp + 0x140 + ctx_i * 0xC0
            mask = t.q(ctx) or 0
            seg_size = ((~mask) + 1) & 0xFFFFFFFFFFFFFFFF if mask else 0
            if not (0x10000 <= seg_size <= (1 << 30)):
                out["rejected"][f"ctx{ctx_i}-bad-mask"] += 1
                continue
            head = ctx + 0x48
            cur = t.q(head)
            steps = 0
            while cur and cur != head and steps < 200000:
                # A segment is a seg_size-aligned block; several can share one VirtualAlloc reservation,
                # so attribute by RANGE (every committed region inside it), not by allocation base.
                if cur & (seg_size - 1) == 0:
                    out["segments"][cur] = (hp, ctx_i)
                    out["ranges"].append((cur, cur + seg_size, f"heap-segment-ctx{ctx_i}"))
                else:
                    out["rejected"]["segment-misaligned"] += 1
                cur = t.q(cur)
                steps += 1
        # Large blocks: an in-order walk of the RB tree at LargeAllocMetadata (+0x48 holds Root).
        root = t.q(hp + 0x48)
        out["roots"][f"0x{hp:X}"] = f"0x{root or 0:X}"
        stack = [root] if root else []
        seen = 0
        while stack and seen < 500000:
            node = stack.pop()
            if not node or node & 0x7:
                out["rejected"]["large-bad-node"] += 1
                continue
            body = t.read(node, 0x28)
            if not body or len(body) < 0x28:
                out["rejected"]["large-unreadable"] += 1
                continue
            left, right = struct.unpack_from("<QQ", body, 0)
            va = struct.unpack_from("<Q", body, 0x18)[0] & ~0xFFFF
            size = struct.unpack_from("<Q", body, 0x20)[0]
            if va in private_bases:
                out["large"][va] = (hp, size)
                out["ranges"].append((va, va + max(size, 1), "heap-large"))
            else:
                out["rejected"]["large-not-a-base"] += 1
            seen += 1
            if left:
                stack.append(left)
            if right:
                stack.append(right)
    return out


def analyse(pid, top):
    """Walk the target and build the report.

    Args:
        pid: process id.
        top: how many rows per ranking.

    Returns:
        dict report (also printed by main()).
    """
    t = Target(pid)
    t0 = time.monotonic()
    regions = walk_regions(t)
    walk_s = time.monotonic() - t0
    by_ts = collections.Counter()
    alloc = {}  # private allocation base -> {"span", "commit", "prot"}
    mapped_commit = collections.Counter()
    image_commit = collections.Counter()
    image_cow = collections.Counter()
    mapped_names = {}
    for base, abase, size, state, prot, typ, aprot in regions:
        if state == MEM_FREE:
            continue
        key = f"{TYPE_NAME.get(typ, typ)}/{'commit' if state == MEM_COMMIT else 'reserve'}"
        by_ts[key] += size
        if typ == MEM_PRIVATE:
            a = alloc.setdefault(abase, {"span": 0, "commit": 0, "prot": collections.Counter()})
            a["span"] += size
            if state == MEM_COMMIT:
                a["commit"] += size
                a["prot"][prot] += size
        elif typ in (MEM_MAPPED, MEM_IMAGE) and state == MEM_COMMIT:
            if abase not in mapped_names:
                mapped_names[abase] = t.mapped_name(abase)
            name = mapped_names[abase] or "(pagefile-backed section)"
            if typ == MEM_MAPPED:
                mapped_commit[name] += size
            else:
                image_commit[name.rsplit("\\", 1)[-1]] += size
                if prot in (0x04, 0x08, 0x40, 0x80):  # RW / WRITECOPY / RWX / RWX-COPY: may charge commit
                    image_cow[name.rsplit("\\", 1)[-1]] += size
    private_bases = set(alloc)

    # Tag RANGES: thread stacks (TEB DeallocationStack +0x1478 .. StackBase +0x08), each TEB page, the
    # segment-heap segments and large blocks (from the heap metadata), the heap headers themselves.
    ranges = []
    tebs = thread_tebs(pid)
    for tid, teb in tebs.items():
        ds = t.q(teb + 0x1478)
        sb = t.q(teb + 0x08)
        if ds and sb and ds < sb:
            ranges.append((ds, sb, "thread-stack"))
        ranges.append((teb, teb + 0x2000, "teb"))
    peb = peb_address(t)
    hf = heap_facts(t, peb, private_bases) if peb else {"heaps": {}, "segments": {}, "large": {},
                                                        "rejected": {}, "ranges": [], "roots": {}}
    ranges.extend(hf["ranges"])
    for hp, kind in hf["heaps"].items():
        ranges.append((hp, hp + 0x2000, f"heap-header-{kind}"))
    ranges.sort()
    starts = [r[0] for r in ranges]

    import bisect

    def tag_of(addr):
        """The tag of the range containing addr, or None.

        Ranges barely overlap (a heap header inside its first segment is the known case), so only the
        three ranges starting closest below addr are checked; the latest-starting (innermost) wins.
        """
        i = bisect.bisect_right(starts, addr) - 1
        for j in range(i, max(i - 3, -1), -1):
            s, e, tg = ranges[j]
            if s <= addr < e:
                return tg
        return None

    tag_tot = collections.Counter()
    tag_regions = collections.Counter()
    untagged_alloc = collections.Counter()  # allocation base -> untagged committed bytes
    for base, abase, size, state, prot, typ, aprot in regions:
        if typ != MEM_PRIVATE or state != MEM_COMMIT:
            continue
        tg = tag_of(base)
        if tg:
            tag_tot[tg] += size
            tag_regions[tg] += 1
        else:
            untagged_alloc[abase] += size
    fam = {}
    for b, c in untagged_alloc.items():
        span = alloc[b]["span"]
        f = fam.setdefault(span, {"count": 0, "commit": 0, "max": 0})
        f["count"] += 1
        f["commit"] += c
        f["max"] = max(f["max"], c)
    private_commit = sum(a["commit"] for a in alloc.values())
    untagged = sum(untagged_alloc.values())
    tag_cnt = tag_regions
    top_untagged = [
        {"base": f"0x{b:X}", "span_mb": round(alloc[b]["span"] / MB, 2), "commit_mb": round(c / MB, 2),
         "prot": ",".join(f"0x{p:X}" for p in alloc[b]["prot"])}
        for b, c in untagged_alloc.most_common(top)]
    rep = {
        "pid": pid, "regions": len(regions), "walk_s": round(walk_s, 2),
        "by_type_state_mb": {k: round(v / MB, 1) for k, v in sorted(by_ts.items())},
        "private_commit_mb": round(private_commit / MB, 1),
        "private_tagged_mb": {k: [tag_cnt[k], round(v / MB, 1)] for k, v in tag_tot.most_common()},
        "private_untagged_mb": round(untagged / MB, 1),
        "untagged_families": [
            {"span_mb": round(s / MB, 3), "count": f["count"], "commit_mb": round(f["commit"] / MB, 1),
             "max_commit_mb": round(f["max"] / MB, 2)}
            for s, f in sorted(fam.items(), key=lambda kv: kv[1]["commit"], reverse=True)[:top]],
        "mapped_commit_mb": [[k, round(v / MB, 1)] for k, v in mapped_commit.most_common(top)],
        "mapped_commit_total_mb": round(sum(mapped_commit.values()) / MB, 1),
        "image_commit_mb": [[k, round(v / MB, 1)] for k, v in image_commit.most_common(top)],
        "image_writable_mb": [[k, round(v / MB, 2)] for k, v in image_cow.most_common(10)],
        "heaps": {f"0x{k:X}": v for k, v in hf["heaps"].items()},
        "heap_segments": len(hf["segments"]), "heap_large_blocks": len(hf["large"]),
        "heap_large_top": sorted(((round(sz / MB, 2), f"0x{b:X}") for b, (_h, sz) in hf["large"].items()),
                                 reverse=True)[:top],
        "rejected": dict(hf["rejected"]),
        "large_roots": hf.get("roots", {}),
        "top_untagged_allocations": top_untagged,
        "threads": len(tebs),
    }
    kernel32.CloseHandle(t.h)
    return rep


def main():
    """Parse options, analyse, print (and optionally save) the report."""
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("pid", type=int)
    ap.add_argument("--json")
    ap.add_argument("--top", type=int, default=25)
    a = ap.parse_args()
    rep = analyse(a.pid, a.top)
    if a.json:
        with open(a.json, "w", encoding="utf-8") as f:
            json.dump(rep, f, indent=1)
    for k, v in rep.items():
        if isinstance(v, list):
            print(f"{k}:")
            for row in v:
                print("   ", row)
        else:
            print(f"{k}: {v}")


if __name__ == "__main__":
    main()
