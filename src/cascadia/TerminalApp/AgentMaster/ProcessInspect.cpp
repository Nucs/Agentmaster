// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// ======================================================================================
// Agentmaster ProcessInspect -- Fleet Observer primitives (6 partial files)
// Out-of-band process/transcript inspection (OBSERVER.md): PEB reads, transcript resolution +
// content, Codex rollout, the session-end.js summary analyzer, and window activation. Plain C++
// (no WinRT/PCH). Split from the former 4950-line ProcessInspect.cpp by section; all share the
// ProcessInspect.Internal.h primitives. The public API is declared in ProcessInspect.h.
//
// Partial files in this group (★ marks THIS file):
// ★ ProcessInspect.cpp             - CORE: process enumeration (Toolhelp) + PEB facts read/classify
//   ProcessInspect.Internal.h      - shared file-local primitives: x64 PEB reads, string/file helpers, transcript globbing (anonymous namespace, a per-TU copy)
//   ProcessInspect.Transcript.cpp  - Claude transcript resolution + timing/title/prompts + git plumbing + Codex (C1) facts/rollout
//   ProcessInspect.Content.cpp     - conversation-text read + the session-end.js summary analyzer + Codex (C2) rollout-tail state
//   ProcessInspect.Window.cpp      - Bring Window To Front (its own UIA-helper anon ns + the public window/tab-pick API)
//   ProcessInspect.Summary.cpp     - the shared summary-box renderers (the per-tab overlay + the Sessions page)
// ======================================================================================
//
// Agentmaster engine TU (no WinRT/PCH). ProcessInspect CORE: process enumeration + PEB reads + facts. Split by section; see ProcessInspect.h / OBSERVER.md. Transcript/Content/Window/Summary live in sibling TUs.
#include "ProcessInspect.h"

#include <windows.h>
#include <appmodel.h> // GetPackageFamilyName (host terminal: real WT vs Agentmaster vs Dev)
#include <tlhelp32.h> // CreateToolhelp32Snapshot

// Bring Window To Front (BringClaudeWindowToFront): COM + UI Automation client for the WT tab
// pick. Raw COM via WRL ComPtr — still no WinRT, still standalone-harness friendly. The explicit
// objbase/oleauto includes keep this TU independent of WIN32_LEAN_AND_MEAN trimming windows.h.
#include <objbase.h> // CoInitializeEx / CoCreateInstance
#include <oleauto.h> // SysStringLen / SysFreeString (UIA names are BSTRs)
#include <UIAutomation.h> // IUIAutomation* (tab enumeration + SelectionItem.Select)
#include <wrl/client.h> // Microsoft::WRL::ComPtr

#include <algorithm>
#include <cwctype> // towlower (tab-name heuristics)
#include <string_view>
#include <unordered_map>
#include <unordered_set>

#include "BackgroundSessions.h" // kPresenceKindBackground + BackgroundIdEquals (FindLiveBackgroundJobId, OBSERVER.md §21)
#include "ClaudeSpawn.h" // ClaudeProjectsDir() — the live Claude transcript root
#include "Json.h" // transcript line parsing (ReadTranscriptInfo)
#include "TranscriptStore.h" // IsNoiseUserPrompt + PickDisplayTitle (the shared prompt-noise + title-precedence rules)
#include "ProcessInspect.Internal.h" // the shared file-local PEB/string/file primitives

namespace Agentmaster
{
    // ===== OS-touching: enumeration + PEB reads ============================================

    std::vector<ProcEntry> SnapshotProcesses()
    {
        std::vector<ProcEntry> out;
        const HANDLE snap = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap == INVALID_HANDLE_VALUE)
        {
            return out;
        }
        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(pe); // MUST be set before Process32FirstW or it silently returns nothing
        if (::Process32FirstW(snap, &pe))
        {
            do
            {
                ProcEntry e;
                e.pid = pe.th32ProcessID;
                e.ppid = pe.th32ParentProcessID;
                e.image = pe.szExeFile;
                out.push_back(std::move(e));
            } while (::Process32NextW(snap, &pe));
        }
        ::CloseHandle(snap);
        return out;
    }

    std::wstring ReadProcessCwd(uint32_t pid)
    {
        const HANDLE h = OpenForRead(pid);
        if (h == nullptr)
        {
            return {};
        }
        std::wstring result;
        if (!TargetIsWow64(h))
        {
            if (void* params = ReadProcParams(h))
            {
                result = ReadUnicodeStringField(h, params, kParamsCurrentDirectory);
            }
        }
        ::CloseHandle(h);
        while (!result.empty() && (result.back() == L'\\' || result.back() == L'/'))
        {
            result.pop_back();
        }
        return result;
    }

    std::wstring ReadProcessCommandLine(uint32_t pid)
    {
        const HANDLE h = OpenForRead(pid);
        if (h == nullptr)
        {
            return {};
        }
        std::wstring result;
        if (!TargetIsWow64(h))
        {
            if (void* params = ReadProcParams(h))
            {
                result = ReadUnicodeStringField(h, params, kParamsCommandLine);
            }
        }
        ::CloseHandle(h);
        return result;
    }

    uint16_t ReadProcessImageSubsystem(uint32_t pid)
    {
        const HANDLE h = OpenForRead(pid);
        if (h == nullptr)
        {
            return 0;
        }
        uint16_t subsystem = 0;
        if (!TargetIsWow64(h)) // x64 PEB / PE layout only (matches the other reads)
        {
            if (const auto ntqip = GetNtQip())
            {
                struct PBI
                {
                    LONG_PTR ExitStatus;
                    PVOID PebBaseAddress;
                    ULONG_PTR Reserved[4];
                } pbi{};
                SIZE_T got = 0;
                BYTE* imageBase = nullptr;
                // PEB.ImageBaseAddress @ +0x10 == the main module's load address.
                if (ntqip(h, 0 /*ProcessBasicInformation*/, &pbi, sizeof(pbi), nullptr) == 0 && pbi.PebBaseAddress != nullptr &&
                    ::ReadProcessMemory(h, static_cast<BYTE*>(pbi.PebBaseAddress) + 0x10, &imageBase, sizeof(imageBase), &got) && imageBase != nullptr)
                {
                    LONG ntOff = 0; // IMAGE_DOS_HEADER.e_lfanew @ +0x3C -> the PE header
                    if (::ReadProcessMemory(h, imageBase + 0x3C, &ntOff, sizeof(ntOff), &got) && ntOff > 0 && ntOff < 0x1000000)
                    {
                        // IMAGE_NT_HEADERS = Signature(4) + IMAGE_FILE_HEADER(0x14) + IMAGE_OPTIONAL_HEADER.
                        // OptionalHeader.Subsystem is at +0x44 for BOTH PE32 and PE32+ (in PE32+ the wider
                        // 8-byte ImageBase exactly offsets the absent 4-byte BaseOfData), so no magic check.
                        uint16_t sub = 0;
                        if (::ReadProcessMemory(h, imageBase + ntOff + 0x18 + 0x44, &sub, sizeof(sub), &got))
                        {
                            subsystem = sub;
                        }
                    }
                }
            }
        }
        ::CloseHandle(h);
        return subsystem;
    }

    std::wstring ReadProcessPackageFamily(uint32_t pid)
    {
        const HANDLE h = OpenForQuery(pid); // PROCESS_QUERY_LIMITED_INFORMATION suffices
        if (h == nullptr)
        {
            return {};
        }
        std::wstring out;
        UINT32 len = 0;
        // First call sizes the buffer (ERROR_INSUFFICIENT_BUFFER); APPMODEL_ERROR_NO_PACKAGE for an
        // unpackaged process. `len` includes the NUL.
        if (::GetPackageFamilyName(h, &len, nullptr) == ERROR_INSUFFICIENT_BUFFER && len > 1)
        {
            std::wstring buf(len, L'\0');
            if (::GetPackageFamilyName(h, &len, buf.data()) == ERROR_SUCCESS && len > 0)
            {
                buf.resize(len - 1); // drop the trailing NUL
                out = std::move(buf);
            }
        }
        ::CloseHandle(h);
        return out;
    }

    std::wstring ReadProcessImagePath(uint32_t pid)
    {
        const HANDLE h = OpenForQuery(pid);
        if (h == nullptr)
        {
            return {};
        }
        std::wstring out;
        wchar_t buf[MAX_PATH * 2];
        DWORD sz = static_cast<DWORD>(std::size(buf));
        if (::QueryFullProcessImageNameW(h, 0, buf, &sz) && sz > 0)
        {
            out.assign(buf, sz);
        }
        ::CloseHandle(h);
        return out;
    }

    std::unordered_map<std::wstring, std::wstring> ReadProcessEnv(uint32_t pid)
    {
        std::unordered_map<std::wstring, std::wstring> out;
        const HANDLE h = OpenForRead(pid);
        if (h == nullptr)
        {
            return out;
        }
        if (!TargetIsWow64(h))
        {
            if (void* params = ReadProcParams(h))
            {
                void* envPtr = nullptr;
                ULONG_PTR envSize = 0;
                SIZE_T got = 0;
                ::ReadProcessMemory(h, static_cast<BYTE*>(params) + kParamsEnvironment, &envPtr, sizeof(envPtr), &got);
                ::ReadProcessMemory(h, static_cast<BYTE*>(params) + kParamsEnvironmentSize, &envSize, sizeof(envSize), &got);
                if (envPtr != nullptr)
                {
                    constexpr SIZE_T kCap = 1u << 20; // 1 MiB ceiling on the env block
                    std::wstring blob;
                    const auto tryRead = [&](SIZE_T bytes) -> bool {
                        if (bytes < sizeof(wchar_t))
                        {
                            return false;
                        }
                        bytes &= ~static_cast<SIZE_T>(1); // even byte count
                        blob.assign(bytes / sizeof(wchar_t), L'\0');
                        SIZE_T rd = 0;
                        if (::ReadProcessMemory(h, envPtr, blob.data(), bytes, &rd) && rd >= sizeof(wchar_t))
                        {
                            blob.resize(rd / sizeof(wchar_t));
                            return true;
                        }
                        return false;
                    };
                    bool ok = false;
                    if (envSize >= sizeof(wchar_t) && envSize <= kCap)
                    {
                        ok = tryRead(static_cast<SIZE_T>(envSize)); // the authoritative size (the common path)
                    }
                    if (!ok)
                    {
                        // EnvironmentSize unset/insane: fall back to bounded reads that stop on the
                        // first that doesn't cross unmapped memory.
                        for (const SIZE_T guess : { static_cast<SIZE_T>(65536), static_cast<SIZE_T>(16384), static_cast<SIZE_T>(4096) })
                        {
                            if (tryRead(guess))
                            {
                                ok = true;
                                break;
                            }
                        }
                    }
                    if (ok)
                    {
                        ParseEnvBlock(blob, out);
                    }
                }
            }
        }
        ::CloseHandle(h);
        return out;
    }

    int64_t ProcessStartUnixMs(uint32_t pid)
    {
        const HANDLE h = OpenForQuery(pid);
        if (h == nullptr)
        {
            return 0;
        }
        FILETIME creation{}, exit{}, kernel{}, user{};
        int64_t ms = 0;
        if (::GetProcessTimes(h, &creation, &exit, &kernel, &user))
        {
            ms = FileTimeToUnixMs(creation);
        }
        ::CloseHandle(h);
        return ms;
    }

    bool ProcessAlive(uint32_t pid)
    {
        if (pid == 0)
        {
            return false;
        }
        // Agentmaster: prefer the UNAMBIGUOUS wait-based liveness test over GetExitCodeProcess == STILL_ACTIVE
        // (259). The exit-code path has a classic footgun: a process that genuinely exits with code 259
        // reads as "still active" forever. WaitForSingleObject(h, 0) has no such ambiguity — the process
        // object is signaled (WAIT_OBJECT_0) once it has exited, and WAIT_TIMEOUT means it is still
        // running. This needs SYNCHRONIZE rights, which we have on our own claude children (the common
        // case). (Residual, still LOW: this keys on pid alone — a recycled pid for a NEW process reads as
        // alive. Pairing the recorded process start-time would close that, but the callers don't thread a
        // start-time through yet.)
        if (const HANDLE hs = ::OpenProcess(SYNCHRONIZE, FALSE, pid))
        {
            const DWORD w = ::WaitForSingleObject(hs, 0);
            ::CloseHandle(hs);
            return w == WAIT_TIMEOUT; // signaled => exited; timeout => still running
        }
        // No SYNCHRONIZE rights (an elevated / other-user external claude). Fall back to the query path:
        // an open failure here means gone/denied -> treat as not-alive for our cache (unchanged behavior).
        const HANDLE h = OpenForQuery(pid);
        if (h == nullptr)
        {
            return false;
        }
        DWORD code = 0;
        bool alive = false;
        if (::GetExitCodeProcess(h, &code))
        {
            alive = (code == STILL_ACTIVE);
        }
        ::CloseHandle(h);
        return alive;
    }

    // ===== Who sent a hook (HOOKS.md "Nested claudes") =======================================

    namespace
    {
        /// <summary>How many processes ResolveHookSender climbs at most. A real chain holds four to eight (forwarder, a shell,
        /// claude, a tool's shell, claude, the tab's PowerShell); the bound only stops a damaged parent chain from looping.</summary>
        constexpr int kHookAncestorsMax = 32;

        /// <summary>Reads one process of the chain: its image, its start and its parent's id.</summary>
        /// <param name="pid">The process to read.</param>
        /// <param name="out">Receives the process (pid always; image and start only as far as they could be read).</param>
        /// <param name="parentPid">Receives the parent's id, 0 when unread. It may name a process that is gone, or a stranger
        /// that got its id since: the caller checks the start times.</param>
        /// <returns>False when the process could not be opened (it exited, or it is protected).</returns>
        /// <exception cref="std::bad_alloc">If the image's name cannot be allocated.</exception>
        bool ReadHookAncestor(uint32_t pid, HookAncestor& out, uint32_t& parentPid)
        {
            out = HookAncestor{};
            parentPid = 0;
            // PROCESS_QUERY_LIMITED_INFORMATION is enough for all three reads, and it is granted across integrity levels, so an
            // elevated claude in a tab is recognized too.
            const HANDLE h = OpenForQuery(pid);
            if (h == nullptr)
            {
                return false;
            }
            out.pid = pid;
            FILETIME creation{}, exit{}, kernel{}, user{};
            if (::GetProcessTimes(h, &creation, &exit, &kernel, &user))
            {
                out.startUnixMs = FileTimeToUnixMs(creation);
            }
            if (const auto ntqip = GetNtQip())
            {
                // PROCESS_BASIC_INFORMATION; the parent's id (InheritedFromUniqueProcessId) is its last member.
                struct Basic
                {
                    LONG_PTR exitStatus;
                    PVOID pebBaseAddress;
                    ULONG_PTR affinityMask;
                    LONG_PTR basePriority;
                    ULONG_PTR uniqueProcessId;
                    ULONG_PTR inheritedFromUniqueProcessId;
                } basic{};
                if (ntqip(h, 0 /*ProcessBasicInformation*/, &basic, sizeof(basic), nullptr) == 0)
                {
                    parentPid = static_cast<uint32_t>(basic.inheritedFromUniqueProcessId);
                }
            }
            wchar_t path[MAX_PATH * 2];
            DWORD length = static_cast<DWORD>(std::size(path));
            // The name goes in last, and the handle is closed first: the assignment below is the only step that can throw.
            const bool named = ::QueryFullProcessImageNameW(h, 0, path, &length) != FALSE && length > 0;
            ::CloseHandle(h);
            if (named)
            {
                const std::wstring_view full{ path, length };
                const auto cut = full.find_last_of(L"\\/");
                out.image.assign(cut == std::wstring_view::npos ? full : full.substr(cut + 1));
            }
            return true;
        }
    }

    HookSender JudgeHookSender(const std::vector<HookAncestor>& chain) noexcept
    {
        HookSender sender;
        for (const auto& process : chain)
        {
            if (!ImageNameEq(process.image, L"claude.exe"))
            {
                continue; // the forwarder itself, or a shell between two of them
            }
            if (sender.claudePid != 0)
            {
                sender.insideAnotherClaude = true; // a second claude above the first: the first was started by it
                break;
            }
            sender.claudePid = process.pid;
            sender.claudeStartUnixMs = process.startUnixMs;
        }
        return sender;
    }

    HookSender ResolveHookSender(uint32_t forwarderPid) noexcept
    {
        try
        {
            std::vector<HookAncestor> chain;
            // The walk ends at our own process: every tab's shell is our child, so whatever stands above us (a claude whose tool
            // started this Agentmaster, say) has nothing to do with the tab.
            const uint32_t self = ::GetCurrentProcessId();
            uint32_t pid = forwarderPid;
            int64_t childStartMs = 0;
            while (pid != 0 && pid != self && chain.size() < static_cast<size_t>(kHookAncestorsMax))
            {
                HookAncestor process;
                uint32_t parentPid = 0;
                if (!ReadHookAncestor(pid, process, parentPid))
                {
                    break; // gone or unreadable: what stands below it is still judged
                }
                if (childStartMs != 0 && process.startUnixMs > childStartMs)
                {
                    break; // younger than its "child": the real parent exited and its id went to a stranger
                }
                childStartMs = process.startUnixMs;
                chain.push_back(std::move(process));
                pid = parentPid;
            }
            return JudgeHookSender(chain);
        }
        catch (...)
        {
            // Rule #18. Recovery: the sender stays unknown, and the hook is handled as it was before senders were read.
            LogSwallowedException(L"ResolveHookSender");
            return HookSender{};
        }
    }

    // ===== Orphaned console groups — the reaper's primitives (OBSERVER.md §13a) ==============

    uint32_t ReadConsoleHostPid(uint32_t pid)
    {
        // ProcessConsoleHostProcess (PROCESSINFOCLASS 49): a ULONG_PTR whose upper bits are the
        // console host's pid and whose low 2 bits are flags (Task Manager masks them the same way).
        // PROCESS_QUERY_LIMITED_INFORMATION suffices — no VM read, so this also answers for a process
        // whose PEB we could not read. Any failure reads 0 == unknown (never "dead").
        const auto ntqip = GetNtQip();
        if (pid == 0 || ntqip == nullptr)
        {
            return 0;
        }
        const HANDLE h = OpenForQuery(pid);
        if (h == nullptr)
        {
            return 0;
        }
        ULONG_PTR host = 0;
        ULONG got = 0;
        const LONG st = ntqip(h, 49 /*ProcessConsoleHostProcess*/, &host, sizeof(host), &got);
        ::CloseHandle(h);
        if (st != 0)
        {
            return 0;
        }
        return static_cast<uint32_t>(host & ~static_cast<ULONG_PTR>(3));
    }

    bool TerminateProcessById(uint32_t pid, uint32_t exitCode, uint32_t* lastErrorOut)
    {
        if (lastErrorOut)
        {
            *lastErrorOut = 0;
        }
        if (pid == 0)
        {
            if (lastErrorOut)
            {
                *lastErrorOut = ERROR_INVALID_PARAMETER;
            }
            return false;
        }
        const HANDLE h = ::OpenProcess(PROCESS_TERMINATE, FALSE, pid);
        if (h == nullptr)
        {
            if (lastErrorOut)
            {
                *lastErrorOut = ::GetLastError();
            }
            return false;
        }
        const BOOL ok = ::TerminateProcess(h, exitCode);
        const DWORD err = ok ? 0 : ::GetLastError();
        ::CloseHandle(h);
        if (lastErrorOut)
        {
            *lastErrorOut = err;
        }
        return ok == TRUE;
    }

    bool DecideOrphanReap(const OrphanReapInput& in, int64_t graceMs)
    {
        if (!in.amStamped || in.rostered) // not ours to touch / provably live-hosted
        {
            return false;
        }
        if (in.consoleHostPid == 0 || in.hostAlive) // unknown console (never on a failed read) / a live host
        {
            return false;
        }
        if (in.deadSinceMs <= 0 || in.nowMs < in.deadSinceMs) // first sighting (the caller stamps it) / a clock oddity
        {
            return false;
        }
        return (in.nowMs - in.deadSinceMs) >= graceMs;
    }

    std::vector<uint32_t> CollectDeadConsoleGroup(const std::vector<ProcEntry>& snap,
                                                  uint32_t anchorPid,
                                                  uint32_t deadHostPid,
                                                  const std::function<uint32_t(uint32_t)>& hostOf)
    {
        std::vector<uint32_t> out;
        if (anchorPid == 0 || deadHostPid == 0)
        {
            return out;
        }
        const auto findEntry = [&snap](uint32_t pid) -> const ProcEntry* {
            for (const auto& e : snap)
            {
                if (e.pid == pid)
                {
                    return &e;
                }
            }
            return nullptr;
        };
        const auto onDeadConsole = [&](uint32_t pid) { return hostOf && hostOf(pid) == deadHostPid; };

        // UP: the wrapper chain (pwsh -> ... ) that shares the dead console. Stops at a process on
        // another console or one not in the snapshot (the dead terminal). A pid-cycle belt (a
        // recycled ppid pointing back down the chain) is bounded by the `seen` set.
        std::vector<uint32_t> ancestors; // nearest first
        std::unordered_set<uint32_t> seen{ anchorPid };
        if (const auto* a = findEntry(anchorPid))
        {
            uint32_t p = a->ppid;
            while (p != 0 && seen.insert(p).second)
            {
                const auto* pe = findEntry(p);
                if (pe == nullptr || !onDeadConsole(p))
                {
                    break;
                }
                ancestors.push_back(p);
                p = pe->ppid;
            }
        }
        // Emit topmost-first so a wrapper is terminated before the process it wraps (either order
        // works for TerminateProcess; this reads naturally in the log).
        for (auto it = ancestors.rbegin(); it != ancestors.rend(); ++it)
        {
            out.push_back(*it);
        }
        out.push_back(anchorPid);

        // DOWN: BFS from every group member, descending only through processes on the dead console —
        // a child on its OWN console (an MCP server's conhost) is a different console group and its
        // subtree inherits THAT console, so the walk does not enter it.
        std::vector<uint32_t> queue = out;
        for (size_t qi = 0; qi < queue.size(); ++qi)
        {
            const uint32_t parent = queue[qi];
            for (const auto& e : snap)
            {
                if (e.ppid != parent || e.pid == parent || !seen.insert(e.pid).second)
                {
                    continue;
                }
                if (!onDeadConsole(e.pid))
                {
                    continue;
                }
                out.push_back(e.pid);
                queue.push_back(e.pid);
            }
        }
        return out;
    }

    // ===== PURE: tree helpers ==============================================================

    bool ImageNameEq(std::wstring_view a, std::wstring_view b)
    {
        if (a.size() != b.size())
        {
            return false;
        }
        for (size_t i = 0; i < a.size(); ++i)
        {
            if (LowerAscii(a[i]) != LowerAscii(b[i]))
            {
                return false;
            }
        }
        return true;
    }

    uint32_t FindDescendantByImage(const std::vector<ProcEntry>& snap, uint32_t root, std::wstring_view imageLeaf)
    {
        if (root == 0)
        {
            return 0;
        }
        // Descendant-OR-SELF: the root itself may BE the image. A Manager-launched claude is the
        // ConPTY ROOT (direct CreateProcessW — no shell in between), so the old children-only walk
        // never matched it: the observer's roster correlation read the tab as "no claude here",
        // the tab's activity misclassified, and the registry never received the out-of-band
        // enrichment (conversation timing / presence / model facts) for Launched sessions. The
        // root must EXIST in the snapshot to match (an unknown pid still returns 0).
        for (const auto& e : snap)
        {
            if (e.pid == root && ImageNameEq(e.image, imageLeaf))
            {
                return root;
            }
        }
        std::vector<uint32_t> frontier{ root };
        std::unordered_set<uint32_t> seen{ root };
        for (size_t i = 0; i < frontier.size(); ++i)
        {
            const uint32_t cur = frontier[i];
            for (const auto& e : snap)
            {
                if (e.ppid != cur || seen.count(e.pid) != 0)
                {
                    continue;
                }
                if (ImageNameEq(e.image, imageLeaf))
                {
                    return e.pid; // shallowest match (BFS level order), like the old FindClaudeDescendantPid
                }
                seen.insert(e.pid);
                frontier.push_back(e.pid);
            }
        }
        return 0;
    }

    std::vector<uint32_t> ChildrenOf(const std::vector<ProcEntry>& snap, uint32_t parent)
    {
        std::vector<uint32_t> out;
        for (const auto& e : snap)
        {
            if (e.ppid == parent)
            {
                out.push_back(e.pid);
            }
        }
        return out;
    }

    bool IsShellImage(std::wstring_view image)
    {
        static constexpr const wchar_t* kShells[] = {
            L"pwsh.exe", L"powershell.exe", L"cmd.exe", L"bash.exe", L"sh.exe", L"wsl.exe", L"zsh.exe"
        };
        for (const auto* s : kShells)
        {
            if (ImageNameEq(image, s))
            {
                return true;
            }
        }
        return false;
    }

    // Console host plumbing a shell/claude carries that is NOT "a command in progress".
    static bool IsConsoleInfra(std::wstring_view image)
    {
        return ImageNameEq(image, L"conhost.exe") || ImageNameEq(image, L"OpenConsole.exe");
    }

    bool HasActiveChild(const std::vector<ProcEntry>& snap, uint32_t pid)
    {
        if (pid == 0)
        {
            return false;
        }
        for (const auto& e : snap)
        {
            if (e.ppid == pid && !IsConsoleInfra(e.image))
            {
                return true;
            }
        }
        return false;
    }

    bool HasNonShellChild(const std::vector<ProcEntry>& snap, uint32_t pid)
    {
        if (pid == 0)
        {
            return false;
        }
        for (const auto& e : snap)
        {
            if (e.ppid == pid && !IsShellImage(e.image) && !IsConsoleInfra(e.image))
            {
                return true;
            }
        }
        return false;
    }

    std::vector<uint32_t> CommandChildrenOf(const std::vector<ProcEntry>& snap, uint32_t shellPid)
    {
        std::vector<uint32_t> out;
        if (shellPid == 0)
        {
            return out;
        }
        for (const auto& e : snap)
        {
            if (e.ppid == shellPid && !IsConsoleInfra(e.image))
            {
                out.push_back(e.pid);
            }
        }
        return out;
    }

    ShellCwd ResolveShellCwd(const std::vector<ProcEntry>& snap, uint32_t shellPid, std::wstring_view shellImage)
    {
        // Newest command child first: it was spawned at the shell's CURRENT $PWD, so its PEB cwd is
        // the most recent live working dir (the older ones may predate a `cd`). Its cwd is the truth
        // for ANY shell (cmd / pwsh / powershell) — children inherit the live cwd at spawn.
        uint32_t newestChild = 0;
        int64_t newestStart = -1;
        for (const uint32_t childPid : CommandChildrenOf(snap, shellPid))
        {
            const int64_t st = ProcessStartUnixMs(childPid);
            if (st >= newestStart)
            {
                newestStart = st;
                newestChild = childPid;
            }
        }
        if (newestChild != 0)
        {
            if (auto cwd = ReadProcessCwd(newestChild); !cwd.empty())
            {
                return { std::move(cwd), true };
            }
        }
        // No usable child: the shell's OWN PEB cwd. Accurate for cmd.exe (it syncs on `cd`); for
        // pwsh/powershell this is the frozen launch dir (Set-Location never touches the process cwd),
        // so it's flagged unreliable and a caller should prefer an earlier child-derived reading.
        auto own = ReadProcessCwd(shellPid);
        const bool reliable = !own.empty() && ImageNameEq(shellImage, L"cmd.exe");
        return { std::move(own), reliable };
    }

    uint32_t FindTerminalHostPid(const std::vector<ProcEntry>& snap, uint32_t pid)
    {
        if (pid == 0)
        {
            return 0;
        }
        std::unordered_map<uint32_t, const ProcEntry*> byPid;
        byPid.reserve(snap.size());
        for (const auto& e : snap)
        {
            byPid.emplace(e.pid, &e);
        }
        uint32_t cur = pid;
        std::unordered_set<uint32_t> seen;
        for (int depth = 0; depth < 24 && cur != 0 && seen.insert(cur).second; ++depth)
        {
            const auto it = byPid.find(cur);
            if (it == byPid.end())
            {
                break; // ancestor exited (an orphan)
            }
            const ProcEntry& e = *it->second;
            // Agentmaster.exe = OUR fork's GUI binary (the renamed WindowsTerminal output) — a
            // SIBLING install's claudes must still resolve their hosting terminal after the
            // rename; WindowsTerminal.exe stays for the real Windows Terminal AND pre-rename
            // Agentmaster installs still running the old binary name.
            if (depth > 0 && (ImageNameEq(e.image, L"Agentmaster.exe") || ImageNameEq(e.image, L"WindowsTerminal.exe") || ImageNameEq(e.image, L"wt.exe")))
            {
                return e.pid; // the hosting terminal (skip self at depth 0)
            }
            cur = e.ppid;
        }
        return 0;
    }

    // Name a hosting terminal PROCESS by identity: package family first (authoritative, works for both
    // loose-registered and MSIX installs), image path as the unpackaged fallback. (OBSERVER.md §11c)
    static std::wstring TerminalHostLabel(uint32_t terminalPid)
    {
        const std::wstring fam = ReadProcessPackageFamily(terminalPid);
        if (StartsWithCI(fam, L"AgentmasterDev")) // Dev FIRST — "Agentmaster" is a prefix of it
        {
            return L"Agentmaster Dev";
        }
        if (StartsWithCI(fam, L"Agentmaster"))
        {
            return L"Agentmaster";
        }
        if (StartsWithCI(fam, L"Microsoft.WindowsTerminal") || StartsWithCI(fam, L"WindowsTerminalDev"))
        {
            return L"Windows Terminal";
        }
        // No / foreign package identity: classify by the image path (a loose build).
        const std::wstring path = ReadProcessImagePath(terminalPid);
        if (ContainsCI(path, L"Agentmaster"))
        {
            if (ContainsCI(path, L"\\Debug\\"))
            {
                return L"Agentmaster Dev";
            }
            return L"Agentmaster"; // Release loose, or an MSIX path
        }
        return L"Windows Terminal"; // a WT-class host we can't pin further
    }

    std::wstring ResolveExternalHostLabel(const std::vector<ProcEntry>& snap, uint32_t claudePid, bool amSessionPresent)
    {
        if (const uint32_t hostPid = FindTerminalHostPid(snap, claudePid); hostPid != 0)
        {
            return TerminalHostLabel(hostPid); // a live terminal ancestor — authoritative
        }
        // No live WindowsTerminal ancestor. An AM_SESSION stamp means an Agentmaster instance launched
        // it (its host terminal has since exited — an orphan); we can't tell release/dev from a dead
        // host, so label it generically.
        if (amSessionPresent)
        {
            return L"Agentmaster";
        }
        // Console-hosted (cmd / pwsh launched outside a terminal): name the nearest shell ancestor.
        std::unordered_map<uint32_t, const ProcEntry*> byPid;
        byPid.reserve(snap.size());
        for (const auto& e : snap)
        {
            byPid.emplace(e.pid, &e);
        }
        uint32_t cur = claudePid;
        std::unordered_set<uint32_t> seen;
        for (int depth = 0; depth < 24 && cur != 0 && seen.insert(cur).second; ++depth)
        {
            const auto it = byPid.find(cur);
            if (it == byPid.end())
            {
                break;
            }
            const ProcEntry& e = *it->second;
            if (depth > 0 && IsShellImage(e.image))
            {
                std::wstring leaf{ e.image };
                if (const auto dot = leaf.rfind(L".exe"); dot != std::wstring::npos)
                {
                    leaf.resize(dot);
                }
                return leaf;
            }
            cur = e.ppid;
        }
        return {};
    }

    // ===== PURE: command-line + env parsing ================================================

    std::wstring EnvLookup(const std::unordered_map<std::wstring, std::wstring>& env, std::wstring_view name)
    {
        // Env names are case-insensitive on Windows; the map keeps original case, so scan with a
        // case-insensitive compare. Maps are small (a few dozen entries) and this runs a handful of
        // times per claude, so a linear scan is fine.
        for (const auto& [k, v] : env)
        {
            if (ImageNameEq(k, name))
            {
                return v;
            }
        }
        return {};
    }

    std::optional<std::wstring> ExtractCmdlineArg(std::wstring_view commandline, std::wstring_view flag)
    {
        const auto toks = TokenizeCmdline(commandline);
        for (size_t i = 0; i < toks.size(); ++i)
        {
            const std::wstring_view t = toks[i];
            if (t == flag)
            {
                // exact "--flag" -> the next token is its value
                if (i + 1 < toks.size())
                {
                    return toks[i + 1];
                }
                return std::nullopt;
            }
            // "--flag=value"
            if (t.size() > flag.size() + 1 && t.compare(0, flag.size(), flag) == 0 && t[flag.size()] == L'=')
            {
                return std::wstring{ t.substr(flag.size() + 1) };
            }
        }
        return std::nullopt;
    }

    void ParseClaudeFacts(std::wstring_view commandline, const std::unordered_map<std::wstring, std::wstring>& env, ClaudeProcessFacts& facts)
    {
        // --- correlation / ownership (env) ---
        facts.wtSession = EnvLookup(env, L"WT_SESSION");
        facts.amSession = EnvLookup(env, L"AM_SESSION");
        // Agentmaster: a harness child (the Sessions AI search's hidden claude) says so itself.
        facts.harnessName = EnvLookup(env, kHarnessEnvMarker);

        // --- model: --model X, else ANTHROPIC_MODEL, else CLAUDE_CODE_MODEL ---
        if (const auto v = ExtractCmdlineArg(commandline, L"--model"))
        {
            facts.model = *v;
        }
        if (facts.model.empty())
        {
            facts.model = EnvLookup(env, L"ANTHROPIC_MODEL");
        }
        if (facts.model.empty())
        {
            facts.model = EnvLookup(env, L"CLAUDE_CODE_MODEL");
        }

        // --- effort: --effort X, else CLAUDE_CODE_EFFORT_LEVEL ---
        if (const auto v = ExtractCmdlineArg(commandline, L"--effort"))
        {
            facts.effort = *v;
        }
        if (facts.effort.empty())
        {
            facts.effort = EnvLookup(env, L"CLAUDE_CODE_EFFORT_LEVEL");
        }

        // --- permission mode / resume / session-id (cmdline only) ---
        if (const auto v = ExtractCmdlineArg(commandline, L"--permission-mode"))
        {
            facts.permissionMode = *v;
        }
        if (const auto v = ExtractCmdlineArg(commandline, L"--resume"))
        {
            facts.resumeTarget = *v;
        }
        if (const auto v = ExtractCmdlineArg(commandline, L"--session-id"))
        {
            facts.sessionIdArg = *v;
        }

        // --- background job? (bg session kind / any CLAUDE_BG_* / daemon-run cmdline) ---
        facts.sessionName = EnvLookup(env, L"CLAUDE_CODE_SESSION_NAME");
        bool background = ImageNameEq(EnvLookup(env, L"CLAUDE_CODE_SESSION_KIND"), L"bg");
        if (!background)
        {
            for (const auto& [k, v] : env)
            {
                if (StartsWithCI(k, L"CLAUDE_BG_"))
                {
                    background = true;
                    break;
                }
            }
        }
        if (!background && (ContainsCI(commandline, L"daemon run") || ContainsCI(commandline, L"--bg-pty-host")))
        {
            background = true;
        }
        facts.background = background;

        // --- Agentmaster (OBSERVER.md §21): the parent of a background session (BackgroundParentFromLaunch's inputs) ---
        // The daemon gives a `/fork` task "<self>|<fork boundary>|<source id>"; a `/fork` or `/bg` that moved a window's
        // conversation into the daemon runs `--fork-session --resume <that conversation's transcript>`. The flag is matched as
        // a whole argument (ExtractCmdlineArg's tokenizer), so a prompt that merely mentions it does not count.
        facts.resumeSourceAlive = EnvLookup(env, L"CLAUDE_CODE_RESUME_SOURCE_ALIVE");
        facts.forkSession = false;
        for (const auto& tok : TokenizeCmdline(commandline))
        {
            if (tok == L"--")
            {
                break; // a hosted command line follows (the pty host's): its flags are not this process's
            }
            if (tok == L"--fork-session")
            {
                facts.forkSession = true;
                break;
            }
        }
    }

    std::wstring WindowIdFromAmSession(std::wstring_view amSession)
    {
        const auto colon = amSession.find(L':');
        if (colon == std::wstring_view::npos)
        {
            return {}; // a bare "<processGuid>" (hand-typed `+`-tab claude) carries no window id
        }
        return std::wstring{ amSession.substr(colon + 1) };
    }

    RunningApp ClassifyRunningApp(std::wstring_view amSession, std::wstring_view wtSession, std::wstring_view ourAmSession)
    {
        // OBSERVER.md §7 / §19-Q1: our stamp -> Agentmaster; a bare WT_SESSION (no AM_SESSION) ->
        // external WindowsTerminal; anything else (incl. a FOREIGN AM_SESSION) -> Other. AM_SESSION
        // is "<processGuid>" for a hand-typed `+`-tab claude (it inherits our process env) or
        // "<processGuid>:<windowId>" for a Manager-Launched one (the launching window appends its
        // id via spec.env), so match on the GUID PREFIX — both forms are ours. A foreign-instance
        // claude is never bound regardless (its wtSession isn't in this window's roster).
        const auto guidPrefix = [](std::wstring_view s) -> std::wstring_view {
            const auto colon = s.find(L':');
            return colon == std::wstring_view::npos ? s : s.substr(0, colon);
        };
        if (!ourAmSession.empty() && !amSession.empty() && guidPrefix(amSession) == guidPrefix(ourAmSession))
        {
            return RunningApp::Agentmaster;
        }
        if (amSession.empty() && !wtSession.empty())
        {
            return RunningApp::WindowsTerminal;
        }
        return RunningApp::Other;
    }

    bool IsClaudeDesktopGuiApp(const ClaudeProcessFacts& facts)
    {
        // IMAGE_SUBSYSTEM_WINDOWS_GUI == 2. The Claude Code CLI is a console app (CUI == 3); the
        // Claude desktop app (Electron) + every renderer/gpu/utility/crashpad child share one GUI
        // binary. Only a confirmed GUI subsystem is the desktop app — 0 (undeterminable) stays a
        // candidate CLI so an elevated session is never hidden (see the header note).
        return facts.subsystem == IMAGE_SUBSYSTEM_WINDOWS_GUI;
    }

    // ===== OS-touching: full facts read ====================================================

    std::wstring FindLiveBackgroundJobId(std::wstring_view sessionId) noexcept
    {
        try
        {
            if (sessionId.empty())
            {
                return {};
            }
            for (const auto& row : ReadSessionPresence())
            {
                // Only a WORKING background session holds a conversation: an interactive row is a terminal's own claude (a
                // resume of ITS conversation is the duplicate case, OBSERVER.md §20), and a spare's id is a placeholder.
                if (row.kind != kPresenceKindBackground || row.spare || row.jobId.empty() || !BackgroundIdEquals(row.sessionId, sessionId))
                {
                    continue;
                }
                // The row must be its live process's own: a crashed job's file lingers, and Windows reuses pids.
                if (!ProcessAlive(row.pid) || !PresenceRowMatchesProcess(row, ProcessStartUnixMs(row.pid)))
                {
                    continue;
                }
                return row.jobId;
            }
        }
        catch (...)
        {
            // std::bad_alloc reading the rows: answer "no job", so the launch resumes as before (a copy at worst, never a
            // lost launch). Logged, Rule #18.
            LogSwallowedException(L"FindLiveBackgroundJobId");
        }
        return {};
    }

    bool PresenceRowRunsConversation(const SessionPresenceRow& row, std::wstring_view sessionId) noexcept
    {
        if (sessionId.empty() || !BackgroundIdEquals(row.sessionId, sessionId))
        {
            return false;
        }
        // Only an interactive claude runs a conversation in a terminal: a "bg" row is a background job (attached to, never
        // resumed beside: SetBackgroundJobLookup), a "daemon" / "daemon-worker" row runs none. An empty kind is a claude before
        // 2.1.3xx, which wrote no kind and was always interactive.
        if (!row.kind.empty() && row.kind != L"interactive")
        {
            return false;
        }
        // A spare's id is a placeholder; a window whose conversation moved into a job (parkedJobId) shows that job and runs no more
        // turns of the id its row still names (OBSERVER.md §21).
        return !row.spare && row.parkedJobId.empty();
    }

    namespace
    {
        // The one reading of both entry points: the rows given, filtered and proved against their processes.
        //   rows      — presence rows, raw (ReadSessionPresence / ReadSessionPresenceIn).
        //   sessionId — the conversation (non-empty).
        //   returns   — the first live holder, or nullopt. Throws std::bad_alloc only (copying the cwd).
        std::optional<LiveConversationHolder> FirstLiveHolderIn(const std::vector<SessionPresenceRow>& rows, std::wstring_view sessionId)
        {
            for (const auto& row : rows)
            {
                if (!PresenceRowRunsConversation(row, sessionId))
                {
                    continue;
                }
                // The row must be its live process's own: a crashed claude's file lingers, and Windows reuses pids. The
                // creation time is read with QUERY_LIMITED rights, which a normal process has on an elevated one too.
                if (!ProcessAlive(row.pid))
                {
                    continue;
                }
                const int64_t started = ProcessStartUnixMs(row.pid);
                if (!PresenceRowMatchesProcess(row, started))
                {
                    continue;
                }
                LiveConversationHolder holder;
                holder.pid = row.pid;
                holder.startUnixMs = started > 0 ? started : row.startedAtMs;
                holder.cwd = row.cwd;
                return holder;
            }
            return std::nullopt;
        }
    }

    std::optional<LiveConversationHolder> FindLiveClaudeOnConversationIn(std::wstring_view sessionsDir, std::wstring_view sessionId) noexcept
    {
        try
        {
            if (sessionId.empty() || sessionsDir.empty())
            {
                return std::nullopt;
            }
            return FirstLiveHolderIn(ReadSessionPresenceIn(sessionsDir), sessionId);
        }
        catch (...)
        {
            // std::bad_alloc reading the rows: answer "no holder" (as FindLiveClaudeOnConversation). Logged, Rule #18.
            LogSwallowedException(L"FindLiveClaudeOnConversationIn");
        }
        return std::nullopt;
    }

    std::optional<LiveConversationHolder> FindLiveClaudeOnConversation(std::wstring_view sessionId) noexcept
    {
        try
        {
            if (sessionId.empty())
            {
                return std::nullopt;
            }
            // The live presence directory (claude's <CLAUDE_CONFIG_DIR | ~\.claude>\sessions, as ReadSessionPresence reads it).
            return FirstLiveHolderIn(ReadSessionPresence(), sessionId);
        }
        catch (...)
        {
            // std::bad_alloc reading the rows: answer "no holder", so the start goes on as it always did — the launch script's own
            // gate still looks again at the real start. Logged, Rule #18.
            LogSwallowedException(L"FindLiveClaudeOnConversation");
        }
        return std::nullopt;
    }

    std::wstring ConversationHolderText(const LiveConversationHolder& holder, std::wstring_view clockText)
    {
        std::wstring text = L"a live claude (pid " + std::to_wstring(holder.pid);
        if (!clockText.empty())
        {
            text += L", started ";
            text += clockText;
        }
        if (!holder.cwd.empty())
        {
            text += L", in ";
            text += holder.cwd;
        }
        text += L')';
        return text;
    }

    std::wstring LocalClockText(int64_t unixMs)
    {
        if (unixMs <= 0)
        {
            return {};
        }
        // Unix ms -> FILETIME (100-ns ticks since 1601), then the local wall clock, the zone hooks.log's own stamps are written in.
        constexpr uint64_t kUnixEpochAsFileTime = 116444736000000000ULL;
        const uint64_t ticks = static_cast<uint64_t>(unixMs) * 10000ULL + kUnixEpochAsFileTime;
        FILETIME utc{ static_cast<DWORD>(ticks & 0xFFFFFFFFULL), static_cast<DWORD>(ticks >> 32) };
        FILETIME local{};
        SYSTEMTIME st{};
        if (!::FileTimeToLocalFileTime(&utc, &local) || !::FileTimeToSystemTime(&local, &st))
        {
            return {};
        }
        // Two digits each, by hand: this unit includes no printf family.
        const auto two = [](WORD v) {
            std::wstring s = std::to_wstring(static_cast<unsigned>(v));
            return s.size() < 2 ? L"0" + s : s;
        };
        return two(st.wHour) + L":" + two(st.wMinute) + L":" + two(st.wSecond);
    }

    ClaudeProcessFacts ReadClaudeFacts(uint32_t pid)
    {
        ClaudeProcessFacts f;
        f.pid = pid;
        f.startUnixMs = ProcessStartUnixMs(pid);
        f.cwd = ReadProcessCwd(pid);
        f.commandline = ReadProcessCommandLine(pid);
        f.subsystem = ReadProcessImageSubsystem(pid); // console (CLI) vs GUI (the desktop Electron app)
        const auto env = ReadProcessEnv(pid);
        ParseClaudeFacts(f.commandline, env, f);
        // parentPid + runningApp are left for the caller (it has the snapshot + its own AM_SESSION).
        f.alive = true;
        return f;
    }

}
