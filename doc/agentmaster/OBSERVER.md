# Agentmaster — The Fleet Observer (polling correlation + activity)

> The **pull** half of Agentmaster's state engine: a process- and transcript-driven observer that
> detects, correlates, and enriches **every Claude session and every tab activity** — with **no
> hooks, no shim, no settings changes, and nothing the user can feel** (all reads are out-of-band).
> It is the always-correct floor beneath the lossy hook **push** (`HooksBridge`), and it subsumes the
> old per-tab Toolhelp walk + the global `projects/` discovery scan.
>
> Companions: [`DESIGN.md`](./DESIGN.md) · [`IMPLEMENTATION.md`](./IMPLEMENTATION.md) ·
> [`HOOKS.md`](./HOOKS.md) · [`TAB_OVERLAY.md`](./TAB_OVERLAY.md) · [`PERSISTENCE.md`](./PERSISTENCE.md).

---

## 1. Why this exists (the empirical case)

State is **hook-derived** (Correctness Rule #7), but hooks are lossy and require the transparent
`claude` PATH shim — which a shell `claude` function/alias can shadow, and which `reloadEnvironmentVariables`
can strip. We proved live that a hand-typed `claude` then fires **zero** hooks and is undetectable
by the push path. We then measured the out-of-band alternatives on the live machine (636 processes,
22 live `claude.exe`):

| Technique | Works? | Cost | Notes |
| --- | --- | --- | --- |
| **PEB → cwd** | ✅ | **5.9 µs** | accurate even with no OSC 9;9; **tracks `cd`** across a claude relaunch |
| **PEB → cmdline** | ✅ | ~6 µs | exposes `--resume <path>` / `--session-id` / `--model` / `--effort` / `--permission-mode` |
| **PEB → env** | ✅ | **13.8 µs** | carries **`WT_SESSION`** (exact tab id) + all `CLAUDE_CODE_*` / `CLAUDE_BG_*` |
| **cwd → newest transcript** | ✅ | filesystem | resolves the conversation `sessionId`; content validated ("testy") |
| **open `.jsonl` handle** | ❌ | — | claude opens→appends→**closes** the transcript; never held open (dead end) |
| **Toolhelp snapshot** | ✅ | **~12 ms** | the *only* expensive primitive; PEB reads are µs |
| **`GetProcessesByName`** | ✅ | ~9 ms | full enumeration |
| **cached PID → cwd** | ✅ | **4.6 µs** | steady-state; ~3000× cheaper than re-enumerating |

**Stability proof.** Across *close claude → `cd ..` → reopen claude*, the process changed
(PID 31240→27224) and cwd changed (`Desktop\temp`→`Desktop`), but **`WT_SESSION` stayed identical**
(`e9c916dd…`). `WT_SESSION` is the one identifier that never drifts.

**Conclusions that drive every decision below:**

1. **Key on `WT_SESSION`** (exact tab id; `== ITerminalConnection::SessionId()`), not PPID ancestry
   (reuse/transient) and not the stale tab cwd.
2. **Enumeration is the only cost (~10–12 ms); PEB reads are µs.** Enumerate on a slow heartbeat /
   on change; cache PIDs; steady state is µs.
3. **Read claude's *process* cwd, not the shell's** — PowerShell never syncs its process cwd with
   `Set-Location`, but spawns claude with the right cwd.
4. **Ownership needs a positive stamp** — the real Windows Terminal also sets `WT_SESSION`, so add
   **`AM_SESSION`** to tell *our* claude from an external one.

---

## 2. Goals & non-goals

**Goals**
- Detect + correlate every Claude session in one of our tabs, hooked or not, within ≤ ~3 s.
- Classify **every** tab's foreground activity (Powershell · Cmd · ClaudeCode · Codex · Other) and
  emit **enriched events** with all info extractable at observation time.
- Distinguish **our** claudes (`RunningApp::Agentmaster`) from external ones
  (`RunningApp::WindowsTerminal`).
- Feed the **one** `SessionRegistry`; change nothing downstream architecturally.
- Stay invisible (no stdin writes to any shell) and cheap (µs steady-state).

**Non-goals**
- No screen scraping (Rule #7). State comes from the transcript + process facts only.
- No *driving* of Codex (yet). A Codex session is now **managed** — observe (C1) + state (C2) + the
  launch / restore / window-restore / adopt lifecycle (§11f / §19-Q3), all read out-of-band from its
  rollout (**zero `~/.codex` writes**) — but it is never **driven**: no stdin injector / Prompt Queue Runner /
  Send-now (that is C4). Launch/restore/adopt spawn or `codex resume` a real codex; the **observer
  itself** still never registers or binds a codex (a managed codex is registered by the launch path,
  reconciled by `_ReconcileManagedCodex` — never `ObserveClaude`).
- No new persisted state — the observer's tables are runtime-only.
- No injection by the observer; binding stays on the UI lane (`_BindClaudeSessionToTab`).

---

## 3. Architecture

Three lanes. The two **engine** lanes are plain C++/Win32 (off the UI thread, unit-testable); the
**UI** lane is the only one allowed to touch WinRT, marshaled through the `DispatcherQueue`.

```
 ┌─ M-lane · SessionScanner (EXISTING) ───────────── fast, adaptive (300ms/1.5s) ─┐
 │   per known LIVE session:  ② liveness(cached PID)   ③ transcript tail → state  │
 └─────────────────────────────────────────┬──────────────────────────────────────┘
                                            │ registry deltas (OnHookEvent / Update)
 ┌─ S-lane · ProcessObserver (NEW) ─────────┼───────── slow heartbeat ~2s + on-event ┐
 │   ONE Toolhelp snapshot + PEB reads:                                             │
 │     ① claude census → ClaudeProcessFacts → RunningApp (AM_SESSION/WT_SESSION)    │
 │     classify every roster tab's shell tree → TabActivity                        │
 │     resolve sessionId (cwd → newest .jsonl, tie-break by start≈ctime)           │
 │   feeds registry.ObserveClaude(...) ; publishes the two tables                  │
 └──────────────┬───────────────────────────────────────▲───────────────────────────┘
   CorrelationTable + TabActivityTable ▼ (mutex snap)    │ TabRoster ↑ (mutex snap)
 ┌─ UI lane · TerminalPage probe (per window) ── DispatcherQueue, ONLY WinRT lane ──┐
 │   build roster {WT_SESSION, shellPID, bound}  → PublishRoster                    │
 │   read tables → _BindClaudeSessionToTab + activity badge + sweep dead            │
 └───────────────────────────────────────────────────────────────────────────────────┘
                                            ▼
                              ┌──────────────────────────┐
   PUSH (HooksBridge) ──────► │      SessionRegistry      │ ──► Scheduler · Manager · Overlay · Persist
                              │  one source of truth      │
                              └──────────────────────────┘
```

**Ownership.** All three pieces hang off the process-wide `SharedEngine` (M9). `SessionScanner`
already exists there; `ProcessObserver` is added next to it. Each window registers its UI-lane probe
+ roster channel **by token** and detaches on teardown (Rule #10).

---

## 4. Concepts & taxonomy

```cpp
// AgentMaster/Activity.h   (NEW — plain C++, no WinRT)
namespace Agentmaster
{
    enum class TabActivity { Unknown, Powershell, Cmd, ClaudeCode, Codex, Other };
    enum class RunningApp  { Unknown, Agentmaster, WindowsTerminal, Other };
}
```

- **`TabActivity`** — what a tab is *doing right now*, derived from the deepest meaningful descendant
  of the tab's shell: `claude.exe`→ClaudeCode, `codex.exe`→Codex (enriched from its rollout + a C2
  3-state floor; lifecycle-managed but never DRIVEN — C4; §11f), else the shell
  image → Powershell / Cmd, else Other.
- **`RunningApp`** — who *hosts* a claude: `Agentmaster` (our `AM_SESSION`), `WindowsTerminal`
  (`WT_SESSION` but not our `AM_SESSION`), `Other` (neither). External ones are acknowledged and shown
  observe-only; they never get an injector.

---

## 5. Data models

### 5a. Engine-side (plain C++, `AgentMaster/Activity.h`)

```cpp
// Raw facts read out-of-band from one claude.exe (S-lane, ~15 µs/process).
struct ClaudeProcessFacts
{
    uint32_t     pid{};
    uint32_t     parentPid{};
    int64_t      startUnixMs{};       // GetProcessTimes(creation)
    std::wstring wtSession;           // env WT_SESSION   (exact tab / ConPTY id)
    std::wstring amSession;           // env AM_SESSION   (our ownership stamp; empty if external)
    std::wstring cwd;                 // PEB CurrentDirectory (tracks cd across relaunch)
    std::wstring commandline;         // PEB CommandLine
    // parsed from commandline + CLAUDE_* env:
    std::wstring model;               // --model / CLAUDE_CODE_*
    std::wstring effort;              // --effort / CLAUDE_CODE_EFFORT_LEVEL
    std::wstring permissionMode;      // --permission-mode
    std::wstring resumeTarget;        // --resume <path>
    std::wstring sessionIdArg;        // --session-id <id>  (when explicitly passed)
    bool         background{};        // CLAUDE_CODE_SESSION_KIND=bg / CLAUDE_BG_* / "daemon run"
    std::wstring sessionName;         // CLAUDE_CODE_SESSION_NAME (bg jobs)
    uint16_t     subsystem{};         // PE subsystem: 3 = console (the CLI), 2 = GUI (the desktop
                                      //   Electron app, ALSO Claude.exe — excluded), 0 = unknown
    bool         alive{ true };
    RunningApp   runningApp{ RunningApp::Unknown };
};

// One correlated tab→claude→session row (CorrelationTable; published to the UI lane).
struct CorrelationRow
{
    std::wstring wtSession;           // key
    uint32_t     claudePid{};
    std::wstring cwd;
    std::wstring sessionId;           // resolved from transcript; EMPTY until first prompt
    RunningApp   runningApp{ RunningApp::Unknown };
    bool         alive{ true };
    int64_t      observedUnixMs{};
};

// Per-tab activity for EVERY tab, claude or not (TabActivityTable; published to the UI lane).
struct TabActivityRow
{
    std::wstring wtSession;           // key
    uint32_t     shellPid{};
    TabActivity  activity{ TabActivity::Unknown };
    std::wstring image;               // foreground / shell image leaf ("pwsh.exe", "claude.exe", …)
    std::wstring cwd;                 // for Powershell / Cmd / ClaudeCode
    bool         busy{};              // shell has a running child (a command in progress)
    std::wstring sessionId;           // when activity==ClaudeCode (mirror of the CorrelationRow)
    CodexState   codexState{};        // when activity==Codex: the C2 rollout-tail state (Idle/Running/Waiting)
    int64_t      observedUnixMs{};
};
// Codex also adds `enum class CodexState { Unknown, Idle, Running, Waiting }` + `CodexProcessFacts`, and
// `ExternalClaudeRow` gained `kind` (Claude default), `sandbox`, `approvalMode`, `rolloutPath`, `codexState`.

// UI → engine: this window's tabs, published each probe tick.
struct TabRosterEntry
{
    std::wstring wtSession;           // ITerminalConnection::SessionId() (GuidToPlainString, lower)
    uint32_t     shellPid{};          // GetProcessId( (HANDLE)ConptyConnection::RootProcessHandle() )
    bool         bound{};             // already has an injector in this window
};
```

### 5b. The registry-feed delta (`AgentMaster/Activity.h`)

```cpp
// What the S-lane upserts into the registry for an OUR claude (mirrors HookMessage's role).
struct ObservedClaude
{
    std::wstring sessionId;           // key (may be empty until the transcript exists — see §11d)
    std::wstring tabToken;            // == wtSession (SessionInfo::tabToken)
    std::wstring amSession;
    std::wstring cwd;
    uint32_t     pid{};
    RunningApp   runningApp{ RunningApp::Unknown };
    bool         background{};
    std::wstring model, effort, permissionMode, sessionName;
    std::wstring gitBranch;           // transcript git branch — the LIVE writer for SessionInfo::branch
    std::wstring presenceStatus;      // claude's pid-validated sessions/<pid>.json heartbeat (a FACT, never state)
    std::wstring ownerWindowId;       // owning window (roster key / AM_SESSION suffix; §19-Q1)
    int64_t      observedUnixMs{};
    int64_t      createdUnixMs{}, lastActivityUnixMs{};   // transcript ctime/mtime (per-session timing)
};
```

### 5c. `SessionInfo` enrichment (`AgentMaster/SessionModels.h`)

All **transient** (NOT serialized — PIDs/`WT_SESSION`/`AM_SESSION` are per-run; `Persistence.cpp`
must not write them):

```cpp
// --- live enrichment (runtime only; provenance + process facts) ---
uint32_t     pid{};                   // claude.exe PID (0 = unknown / not running here)
std::wstring liveCwd;                 // PEB cwd (authoritative live dir)
std::wstring model, effort, permissionMode, sessionName;
bool         background{};
RunningApp   runningApp{ RunningApp::Unknown };
std::wstring amSession;               // owning Agentmaster instance
bool         hookWired{};             // have we received ANY hook for this id this run?
int64_t      lastHookUnixMs{};        // provenance: last authoritative push
int64_t      lastObservedUnixMs{};    // last pull observation
```

`SessionInfo::tabToken` already exists (added earlier) and **is** `WT_SESSION`.

**Managed-Codex fields (PERSISTED — durable session identity, NOT transient enrichment; §11f).** The
managed lifecycle added `SessionInfo::kind` (`AgentKind`, Claude default) + `SessionInfo::codexSessionId`
(the rollout uuid = the `codex resume` target, filled by `_ReconcileManagedCodex` on first prompt). Unlike
the fields above, these **are** serialized by `Persistence.cpp` (a Codex record must survive archive →
restore). `TabKind` likewise gained `Codex` for the `WindowRecord` tab refs. The transient enrichment
above is shared by both agent kinds.

---

## 6. Process-inspection primitives — `AgentMaster/ProcessInspect.{h,cpp}` (NEW)

Promote the PEB/Toolhelp helpers currently living anonymously in `ClaudeSpawn.cpp`
(`ReadProcessCwd`, `FindClaudeDescendantPid`, `NameIsClaude`) into a dedicated, reusable, **testable**
TU and extend them. Centralize the x64 PEB offsets in **one** place (`0x20` ProcessParameters, `0x38`
CurrentDirectory, `0x70` CommandLine, `0x80` Environment, `0x3F0` EnvironmentSize) with a one-line
provenance comment ("same technique as WT's `ConptyConnection::_commandlineFromProcess`").

```cpp
namespace Agentmaster
{
    struct ProcEntry { uint32_t pid; uint32_t ppid; std::wstring image; }; // one Toolhelp row

    // ONE snapshot of all processes (the only ~10 ms call). Reused for census + every tab's tree.
    std::vector<ProcEntry> SnapshotProcesses();

    // PEB reads (x64; empty/false on failure — same-user, non-elevated succeeds).
    std::wstring ReadProcessCwd(uint32_t pid);                       // already exists — move here
    std::wstring ReadProcessCommandLine(uint32_t pid);
    std::unordered_map<std::wstring, std::wstring> ReadProcessEnv(uint32_t pid); // NAME->VALUE
    int64_t      ProcessStartUnixMs(uint32_t pid);                  // GetProcessTimes(creation)
    bool         ProcessAlive(uint32_t pid);                        // OpenProcess + GetExitCodeProcess

    // Tree helpers over a snapshot (no extra syscalls). Descendant-OR-SELF: the root itself
    // may BE the image — a Manager-launched claude is the ConPTY root (no shell in between).
    uint32_t                 FindDescendantByImage(const std::vector<ProcEntry>&, uint32_t root,
                                                   std::wstring_view imageLeaf); // e.g. L"claude.exe"
    std::vector<uint32_t>    ChildrenOf(const std::vector<ProcEntry>&, uint32_t parent);

    // Fill a ClaudeProcessFacts for one claude pid (cmdline + env parse). Pure-ish: takes the pid.
    ClaudeProcessFacts ReadClaudeFacts(uint32_t pid);
}
```

`ClaudeSpawn::ClaudeCwdForShell` becomes a thin wrapper:
`FindDescendantByImage(snap, shellPid, L"claude.exe")` → `ReadProcessCwd`. Keep `ClaudeProjectsDir`
and `ResolveClaudeTranscriptPath` where they are.

**`ReadClaudeFacts` parsing rules** (string matching on `commandline` + `env`):
- `model` ← `--model X` else env `ANTHROPIC_MODEL`/`CLAUDE_CODE_*MODEL*` if present.
- `effort` ← `--effort X` else env `CLAUDE_CODE_EFFORT_LEVEL`.
- `permissionMode` ← `--permission-mode X`.
- `resumeTarget` ← `--resume <path>`; `sessionIdArg` ← `--session-id <id>`.
- `background` ← env `CLAUDE_CODE_SESSION_KIND==bg` OR any `CLAUDE_BG_*` present OR commandline
  contains `daemon run` / `--bg-pty-host`.
- `sessionName` ← env `CLAUDE_CODE_SESSION_NAME`.
- `wtSession`/`amSession` ← env `WT_SESSION` / `AM_SESSION`.

---

## 7. `AM_SESSION` — the ownership stamp (`Engine.cpp`)

At engine init (the same block that exports `CCMGR_HOOK_PIPE` and prepends the PATH shim), mint a
per-process GUID and export it so every ConPTY child inherits it (guaranteed by our forced
`reloadEnvironmentVariables=off`):

```cpp
// once, in SharedEngine init, alongside SetEnvironmentVariableW(L"CCMGR_HOOK_PIPE", …)
e->amSession = NewGuidPlainLower();                  // CoCreateGuid -> "xxxxxxxx-...."
::SetEnvironmentVariableW(L"AM_SESSION", e->amSession.c_str());
AppendStateLog(L"hooks.log", L"[engine] AM_SESSION " + e->amSession + L"\n");
```

- Store `e->amSession` on the `Engine` struct; the `ProcessObserver` reads it to classify
  `RunningApp`.
- **Two forms (window attribution SHIPPED — resolves §19-Q1).** The process env var is the bare
  `<instanceGuid>` (one per process), inherited by every ConPTY child (so a hand-typed `+`-tab claude
  carries it). A **Manager-Launched** session additionally carries `AM_SESSION = <instanceGuid>:<windowId>`
  — the launching window appends its id via `spec.env` (`_BuildAgentConnection`), so we can attribute the
  owning window. Classification matches on the GUID **prefix**, so both forms classify `Agentmaster`.
- `Launch`'s direct `CreateProcessW("claude …")` already inherits the process env, so launched
  sessions are also stamped (and trivially classified `Agentmaster`).

Classification (S-lane, per claude facts; `ClassifyRunningApp`):
```
guidPrefix(amSession) == guidPrefix(e->amSession)  -> RunningApp::Agentmaster      (ours; correlate + bind)
amSession.empty() && !wtSession.empty()            -> RunningApp::WindowsTerminal  (external; acknowledge)
else                                               -> RunningApp::Other            (foreign AM_SESSION / bare console; ignore)
```
(`guidPrefix` = the substring before the first `:`, so the launched `<guid>:<windowId>` form and the bare
`<guid>` form both match ours; a foreign instance's GUID does not.)

---

## 8. `ProcessObserver` — the S-lane (`AgentMaster/ProcessObserver.{h,cpp}`, NEW)

A single background worker (mirror `SessionScanner`'s thread/condvar shape) that owns the two tables
and the roster.

```cpp
namespace Agentmaster
{
    class ProcessObserver
    {
    public:
        ProcessObserver(std::shared_ptr<SessionRegistry> registry, std::wstring amSession);
        ~ProcessObserver();                          // Stop()

        void Start();
        void Stop() noexcept;
        void Wake() noexcept;                        // event-driven survey (roster change / PID death)

        // UI lane -> observer (per window, each probe tick). Thread-safe; replaces that window's set.
        void PublishRoster(const std::wstring& windowId, std::vector<TabRosterEntry> roster);
        void UnpublishWindow(const std::wstring& windowId);   // on ~TerminalPage

        // observer -> UI lane (snapshots; copy under lock).
        std::vector<CorrelationRow> Correlation() const;
        std::vector<TabActivityRow> Activity() const;
        std::vector<ExternalClaudeRow>  External() const;   // the WindowsTerminal/Codex observe-only census (§11c/§11f)
        std::vector<SessionPresenceRow> Presence() const;   // pid-validated ~/.claude/sessions/<pid>.json (§8b; SESSIONS.md §7-Q5)

    private:
        void _worker() noexcept;                     // heartbeat ~2s + Wake()
        void _surveyOnce();                          // the whole pass (below)
        // ... registry, amSession, mutex-guarded _rosterByWindow, _correlation, _activity,
        //     _knownPids cache, _lastSurveyMs, condvar/_woken/_running like SessionScanner.
    };
}
```

### 8a. `_surveyOnce()` algorithm

```
snap = SnapshotProcesses()                                  // ~10 ms, ONE call
claudes = snap.filter(image == "claude.exe")                // case-insensitive -> ALSO the desktop app
factsByPid = { pid: ReadClaudeFacts(pid) for pid in claudes }   // ~15 µs each
# Drop the Claude DESKTOP app: an Electron GUI binary ALSO named Claude.exe, whose main + renderer/
# gpu/utility/crashpad children all run with cwd C:\WINDOWS\system32 and would otherwise surface as
# bogus "system32 sessions" in the External group. The CLI is a console app, the desktop app a GUI
# app -> tell them apart by PE subsystem (IsClaudeDesktopGuiApp). 0 (denied/elevated/WOW64) stays a
# candidate CLI so a real elevated session is never hidden.
factsByPid = { pid: f for pid, f in factsByPid if not IsClaudeDesktopGuiApp(f) }
# Drop a HARNESS child (2026-10-10, SDK_HARNESS.md section 5): the headless claude.exe that an
# Agentmaster runs for one of its own features (the Sessions page's AI search). It is not a session.
# Its WT_SESSION and AM_SESSION are removed on purpose, so it would otherwise show as an External
# "console" claude that the user could try to adopt. It says what it is: env AM_HARNESS=<name>
# (ClaudeProcessFacts::harnessName). No External row, no census count, no correlation, no orphan check.
factsByPid = { pid: f for pid, f in factsByPid if f.harnessName == "" }
for f in factsByPid: f.runningApp = classify(f.amSession, f.wtSession, amSession)

roster = merge(_rosterByWindow)                             // all windows' tabs
corr = {}; act = {}
for tab in roster:
    # activity: the tab's shell itself or its deepest meaningful descendant (descendant-or-
    # self: a Manager-launched claude IS the ConPTY root — shellPid == claude pid)
    cpid = FindDescendantByImage(snap, tab.shellPid, "claude.exe")
    if cpid:
        f = factsByPid[cpid]
        sid = ResolveSessionId(f.cwd, f.startUnixMs)        # §8b
        corr[tab.wtSession] = CorrelationRow{ tab.wtSession, cpid, f.cwd, sid, f.runningApp, true }
        act[tab.wtSession]  = TabActivityRow{ ClaudeCode, "claude.exe", f.cwd, sid, ... }
        if f.runningApp == Agentmaster:
            registry.ObserveClaude(ObservedClaude{ sid, tab.wtSession, f.amSession, f.cwd,
                                                   cpid, f.runningApp, f.background,
                                                   f.model, f.effort, f.permissionMode, f.sessionName })
    elif xpid = FindDescendantByImage(snap, tab.shellPid, "codex.exe"):
        # Codex: activity badge enriched with model + C2 state; the FULL External row is emitted by the
        # codex census below (§11f). codexInfo(xpid) is resolved+cached per pid (+ a rollout-tail state).
        act[tab.wtSession] = TabActivityRow{ Codex, "codex.exe", model = codexInfo(xpid).model, codexState }
    else:
        shell = imageOf(snap, tab.shellPid)
        act[tab.wtSession] = TabActivityRow{ classifyShell(shell), shell,
                                             ReadProcessCwd(tab.shellPid),
                                             busy = HasNonShellChild(snap, tab.shellPid) }

# external census: claudes whose wtSession is NOT in our roster but RunningApp==WindowsTerminal
#   -> optionally surface as "external N" (no registry session, observe-only)
# codex census (§11f): EVERY codex.exe -> an ExternalClaudeRow{kind=Codex}, enriched from its rollout
#   (codexInfo + C2 state), same orphan-skip + host-label as claude. The OBSERVER never feeds a codex to
#   ObserveClaude; a MANAGED codex (registered by the launch path) is deduped out via managedCodexTokens.

publish(corr, act)                                          # under the table mutex
_knownPids = { cpid for tabs that correlated }              # for the M-lane / liveness cross-check
```

### 8b. `ResolveSessionId(cwd, startUnixMs)`

```
dir = ClaudeProjectsDir() + "/" + encode(cwd)              // C:\..\Desktop -> C--..-Desktop
candidates = glob(dir + "/*.jsonl")
if empty: return ""                                        // never-prompted yet (see §11d)
# newest by mtime is the active session; if >1 with mtime within a small window AND multiple
# claudes share this cwd, tie-break by |file.ctime - startUnixMs| minimal.
return stem(pick(candidates, startUnixMs))
```

`encode(cwd)`: replace every `:` and `\`/`/` with `-` (matches Claude's project-dir naming, e.g.
`C--Users-ELI-Desktop`). If encoding ever drifts, fall back to scanning each project dir's head line
for a matching `"cwd"` (slower; cache id→cwd).

**Bind precedence (`ResolveObservedId` → presence override).** The id a correlated tab BINDS to is
resolved in this order, **most-authoritative first**: (1) Claude's own **presence heartbeat**
`sessions/<pid>.json` (pid-keyed) — its self-reported *current* conversation; (2) an explicit
`--session-id` / `--resume <guid>` from the cmdline (`ResolveObservedId`); (3) the cwd→newest
transcript fallback (§8b). Presence wins because a launched session's id can **diverge** from the
cmdline `--session-id`: `/resume` and `/clear` switch the live conversation while the cmdline stays
pinned at spawn (a `/compact` does **not** — it is in-place, same id + same file; HOOKS.md
*Compaction*) — so binding by the cmdline showed the tab (and its tab-strip dot) the **stale launch
id's** state (e.g. a phantom `NeedsApproval`/`Idle`) instead of the conversation actually running.
Presence is pid-keyed, so it is immune to the cwd-density mis-bind Rule #14 warns of.

**Presence identity (`PresenceRowMatchesProcess`, `TranscriptStore.h`).** A row is trusted — for the
published `Presence()` table, the `presenceStatus` enrichment, AND the bind — only when it belongs to
the **same live process**: claude ≥ 2.1.2xx writes its own process creation time as `procStart` (a
Windows FILETIME as a decimal string, e.g. `"134347853746656012"`), which is **exactly**
`GetProcessTimes`' creation time (verified on every live row), so a row matches only within 1 ms of the
OS process start (`PresenceProcStartToUnixMs` decodes it with `FileTimeToUnixMs`' own truncation).
An older row without it falls back to the `startedAt` window `[start − 5 s, start + 60 s]` (claude
stamps `startedAt` 0.65–1.5 s after creation), and an unknown process start (a denied query) accepts.
Both stamps are written ONCE at registration and survive every later patch — a `/clear`/`/resume` only
rewrites `sessionId` + `updatedAt` (read from claude 2.1.280's own writer) — so a switched session keeps
matching, while a stale file from a **reused pid** can no longer lend a new claude a dead
conversation's id or paint the dead session with its last status (the table filter previously checked
only "pid alive and a claude.exe"). A brand-new spawn that hasn't written presence yet (or a denied PEB
start time) is absent and falls back to (2) — the launch id, which is correct until a divergence.
(Same precedence + the same identity check in the `agentmaster` CLI.)

**External rows use the same precedence.** An external claude has no `--session-id`, so
`ResolveObservedId` fell to the ctime-closest-to-start heuristic (Rule #14), which is structurally
wrong after the external runs `/clear` (it keeps naming the conversation the process STARTED with) and
empty for a `claude --continue` / picker `--resume` (the resumed transcript predates the process, so it
is rejected) — the live census had 14 of 18 externals with no id at all. The presence override now
applies to external rows too, so their title, timing, recap, read-only plan and **Adopt** (which now
takes the row's id, falling back to the heuristic only when the observer has none) all follow the
conversation the process is on NOW.

### 8c. Trigger & cadence

| Trigger | Action |
| --- | --- |
| heartbeat (default **2000 ms**) | full `_surveyOnce` (catches claude *birth* in a stable tab) |
| `Wake()` from UI (roster changed) | immediate survey |
| `Wake()` from M-lane (a known PID died) | immediate survey (reclassify the tab) |

Cost: one ~10 ms snapshot per 2 s ≈ **0.5 % CPU**, off the UI thread. *Optimization (SHIPPED — O7):* between full surveys the worker ticks every `kObserverFastTickMs`
(1000 ms) and SKIPS the Toolhelp snapshot when the roster is byte-identical to last tick **and** every
correlated `(pid, start-time)` pair is still alive **and** it isn't the slow heartbeat — a µs liveness
check, so steady state is µs (benchmark §1). The full `kObserverHeartbeatMs` (2000 ms) cadence is preserved
so claude *birth* in a stable tab is still caught.

---

## 9. Registry integration — `SessionRegistry::ObserveClaude` (provenance-aware upsert)

```cpp
// SessionRegistry.{h,cpp}
void SessionRegistry::ObserveClaude(const ObservedClaude& o);
```

```
guard lock
it = _sessions.find(o.sessionId)
if not found:
    s = new SessionInfo{ id=o.sessionId, workingDir=o.cwd, external=true, live=true }
    _sessions[o.sessionId] = s
    fireAdoption = true
s = _sessions[o.sessionId]
# ENRICHMENT (always safe — facts, not state):
s.tabToken     = o.tabToken
s.amSession    = o.amSession
s.runningApp   = o.runningApp
s.pid          = o.pid
s.liveCwd      = o.cwd
s.model = o.model; s.effort = o.effort; s.permissionMode = o.permissionMode
s.background = o.background; s.sessionName = o.sessionName
s.live = true
s.lastObservedUnixMs = o.observedUnixMs
if s.workingDir.empty(): s.workingDir = o.cwd
unlock
if fireAdoption: fireAdoptionHandlers(s)     // OUTSIDE the lock (existing pattern)
fireObservers(s, HookEvent::Unknown)         // UI refresh
```

**Provenance rule (push wins for state):** `ObserveClaude` never sets `SessionState`. State stays
owned by `OnHookEvent` (real hooks) and the M-lane's transcript-tail → synthesized `Stop`
(`NextSessionState`) — exactly as today. `hookWired`/`lastHookUnixMs` are set in `OnHookEvent`; the
observer reads them only to *log* provenance, never to override. This keeps Rule #1/#7 intact and
makes hooked and un-hooked sessions converge on the same record.

**Idempotency:** keyed by `sessionId`; re-observing is a cheap merge. Back-filled prompts continue
to flow through the existing idempotent `NoteExternalPrompt` (M-lane), not `ObserveClaude`.

---

## 10. UI lane — `TerminalPage` (the only WinRT thread)

Retire `_DiscoverClaudeTabsByCwd` (the per-tab Toolhelp walk) and the `_ReconcileClaudeTabs`
tabToken poll's *discovery* duties. The existing scanner-ticked probe now does **publish → read →
bind**:

```cpp
// new members
std::shared_ptr<::Agentmaster::ProcessObserver> _observer;     // from SharedEngine
winrt::fire_and_forget _ObserverProbe();                       // replaces _DiscoverClaudeTabsByCwd
```

```
_ObserverProbe():                                  // co_await resume_foreground(Dispatcher())
    roster = []
    for tab in _tabs (skip _managerTab):
        conn = firstTerminalConnection(tab)
        if !conn: continue
        wt  = lower(GuidToPlainString(conn.SessionId()))
        sh  = GetProcessId( (HANDLE)conn.as<ConptyConnection>().RootProcessHandle() )
        roster.push({ wt, sh, bound = tabIsBound(tab) })
    _observer->PublishRoster(_windowId, roster)         // ↑ + Wake() if changed

    corr = _observer->Correlation()                     // ↓ snapshot
    act  = _observer->Activity()
    for tab, wt in rosterTabs:
        c = corr[wt]
        if c && c.runningApp==Agentmaster && !c.sessionId.empty() && !bound(tab):
            _BindClaudeSessionToTab(tab, conn, c.sessionId, c.cwd)   // injector+overlay+title+color
        _SetTabActivityBadge(tab, act[wt])              // badge / overlay mode (§11b)
    _SweepClaudeLiveness()                              // existing archive-on-dead seam
```

- **Roster build** is the only added per-tab WinRT work (`SessionId()` + `RootProcessHandle()` —
  both µs). `tabIsBound` = `_claudeTabs` has an entry whose weak tab == this tab.
- `_BindClaudeSessionToTab` is **unchanged** — the observer only changes the *trigger* and the *key*.
- A row that the survey marks as a duplicate (`CorrelationRow::duplicateOfWt`: its conversation runs in
  another tab that hosts it) is never bound; the tab gets an observe badge (§20).
- Register/unregister with the observer in `_InitAgentmasterEngine` / `~TerminalPage` by token
  (Rule #10): `_observer = engine.observer; … _observer->UnpublishWindow(_windowId)`.

---

## 11. Downstream consumers

### 11a. `Scheduler` / Prompt Queue Runner — no change
Reacts to registry state on the advance seam; the observer feeding the registry drives it. Free
refinements: `s.background==true` or no injector ⇒ never auto-driven (nothing to inject into);
`runningApp==WindowsTerminal` never gets an injector, so it's inert to Prompt Queue Runner.

### 11b. `AgentTabOverlay` — richer badge + activity
Already an id-filtered registry observer (`AddObserver`). Additions:
- Show `model`/`effort`/`kind` in the expanded panel; `runningApp==WindowsTerminal` → `observe`
  (disabled controls, tooltip "external — Windows Terminal").
- `_SetTabActivityBadge` lets the host tab render a dim activity chip even for non-claude tabs
  (`pwsh` / `cmd` / `codex`) or keep the overlay hidden when `activity != ClaudeCode` (per
  `AppSettings.showTabOverlay`).

### 11c. `AgentManagerContent` (Manager tab) — richer snapshot
Already snapshot-driven from the registry. New fields become card/row adornments (`model · effort ·
kind`); add an optional **"External (N)"** group for `runningApp==WindowsTerminal` claudes
(observe-only, no Prompt Queue). No structural change.

**Host label (release/dev/real-WT distinction).** An external row's host must NOT be named by the
parent process's image leaf — our fork's exe was literally `WindowsTerminal.exe` (Agentmaster.exe since the rename, but a PFN-blind image label would still collide with a pre-rename install), so an external claude
in another **Agentmaster** instance read "WindowsTerminal" (indistinguishable from real WT, and from a
dead-host orphan that read "ext"). `ResolveExternalHostLabel(snap, claudePid, amSessionPresent)` instead
walks UP to the hosting terminal (`FindTerminalHostPid` — nearest `Agentmaster.exe`/`WindowsTerminal.exe`/`wt.exe`
ancestor) and names it by **package family** (`ReadProcessPackageFamily`, authoritative for loose-
registered AND MSIX): `Agentmaster_*` → **Agentmaster**, `AgentmasterDev_*` → **Agentmaster Dev**,
`Microsoft.WindowsTerminal*` → **Windows Terminal**; image path is the unpackaged fallback. No live
terminal ancestor + our `AM_SESSION` stamp ⇒ **Agentmaster** (an orphan whose host exited); else the
nearest shell leaf (`cmd`/`pwsh`). Published as `ExternalClaudeRow.hostLabel`; the board ("via …") and
the EXTERNAL tree pill render it.

### 11d. The "session before transcript" case
A correlated claude with **no transcript yet** (never prompted) has `sessionId==""`. Handle by:
- `CorrelationRow.sessionId` empty ⇒ the UI shows the tab as **ClaudeCode (starting…)** via the
  activity badge, but does **not** bind a registry session yet (no id to key on).
- The S-lane's `ResolveSessionId` re-runs each survey; the moment the transcript appears (first
  prompt), `sessionId` fills, `ObserveClaude` creates the record, and the next probe binds.
- If hooks fire first (`SessionStart`), the id arrives via the push path immediately — same record.

⚠ **This state is also what a claude blocked on a startup MODAL looks like** — and that is the one
case where "still starting…" is not transient but *permanent*. Claude's workspace-**trust** dialog
("Quick safety check: Is this a project you created or one you trust?") blocks every interactive
session in an untrusted directory; an unattended ConPTY tab cannot answer it, so the session never
prompts, never writes a transcript, and parks here forever wearing the dim `○ claude · unlinked`
badge. Diagnosing it from the observer's side is impossible by construction (there is nothing to
correlate), so the fix lives at the spawn seam: `EnsureClaudeWorkspaceTrusted` pre-seeds the
workspace's `hasTrustDialogAccepted` key before launch — see [`HOOKS.md`](HOOKS.md) *Workspace
trust*. If a tab ever sits at `(starting…)` indefinitely, look at its screen before suspecting
correlation.

### 11e. `Persistence` — no change
Only the durable `SessionInfo` subset persists (`Persistence.cpp` ToJson/FromJson untouched for the
new transient fields). On restart the observer re-derives everything.

### 11f. Codex (observe C1 + state C2 + the managed launch/restore/adopt lifecycle; resolves §19-Q3)

A second agent — the OpenAI **Codex CLI** (`codex.exe`) — is now a first-class **managed** entity. It
began as the Codex analog of the external census (C1, observe-only) and has since graduated to **state**
(C2) and the **full launch / restore / window-restore / adopt lifecycle** — *lifecycle + state only*:
Agentmaster launches, resumes, archives, window-restores, and adopts Codex sessions, but does **not**
yet DRIVE one (no stdin injector / Prompt Queue Runner / Send-now — that is C4). Everything is read entirely
out-of-band (**zero writes to `~/.codex`**, Rule #13). The three divergences from Claude that shape it:
Codex's config home is **`CODEX_HOME`** (else `~/.codex`), not `~/.claude`; it **cannot pin a session id
at launch** (the id is auto-minted, embedded in the rollout filename — hence the two-id model below); and
model/effort/sandbox/approval usually come from `config.toml`, so they are read from the **rollout**,
not the command line.

- **Primitives (`ProcessInspect`).** `ReadCodexFacts`/`ParseCodexFacts` (PEB cwd/cmdline/env → model
  `--model`/`-m`, sandbox `--sandbox`/`-s`, approval `--ask-for-approval`/`-a`, `WT_SESSION` /
  `AM_SESSION` / `CODEX_HOME`, and an explicit `codex resume <guid>` as the authoritative id);
  `CodexRolloutUuid` (the trailing UUIDv7 of a `rollout-<ISO-ts>-<uuid>` stem); `ResolveCodexSessionIn`
  — Codex shards rollouts by **LOCAL date** (`sessions/YYYY/MM/DD/rollout-*.jsonl`) and the cwd lives
  *inside* the file, so the Claude cwd-encoded glob does NOT apply: scan the start's local day **± 1**,
  confirm each candidate's cwd by a cheap head-scan of its `session_meta` line
  (`ExtractCwdFromTranscriptHead` — cwd precedes the bulky `base_instructions`, so 4 KB suffices), then
  pick by **ctime ≈ start IDENTITY** (`PickNewestTranscript`), falling back to **newest-mtime-in-cwd**
  for a `resume`d session whose rollout predates the process; `ResolveCodexRolloutPathIn` (find a rollout
  by a known uuid — the explicit-resume path); `ParseCodexRolloutText`/`ReadCodexRolloutInfo` (the
  `RolloutLine`/`payload` JSONL: `session_meta`→cwd, the FIRST `turn_context`→model/effort/sandbox/
  approval, `event_msg`/`user_message`→the human prompts + title — the AGENTS.md / context blobs are
  `response_item` user messages and are skipped). All pure parts are unit-tested.
- **S-lane (`ProcessObserver`).** A Codex census parallel to the claude one: in the census EVERY
  `codex.exe` is enriched ONCE per pid (`_codexInfoByPid`, mtime re-stat'd each survey + the C2
  rollout-tail state), classified ours/external by `AM_SESSION`, with the SAME orphan-skip + host-label
  (`ResolveExternalHostLabel`) as the claude census, and emitted as an `ExternalClaudeRow{kind=Codex}`.
  Codex pids join the O7 liveness set (a codex birth/exit forces a full survey); the census log carries
  `codex=N`. The **observer never feeds a codex to `ObserveClaude`** (Rule #13) — a MANAGED codex is
  registered by the launch path and **deduped out** of this census (`managedCodexTokens` — a registry
  record with `kind==Codex && live && tabToken` set), so it shows once; the UI lane's
  `_ReconcileManagedCodex` (not the observer) folds its state onto the record.
- **UI (`AgentManagerContent`).** The External group (Triage Board + Explorer **EXTERNAL**) renders a
  teal **`codex`** pill + `model · sandbox · approval` + timing + the C2 state dot; the right-click menu
  is **kind-aware** — a Codex external offers **Adopt** (bring its rollout under management via a
  Fork-a-copy vs Resume-anyway choice) / **Open
  New Codex Session Here** (a fresh managed codex in the cwd; both route to the Codex launch handler) +
  the agent-agnostic **Bring Window To Front**; **left-click → a read-only Prompt Queue** sourced from the
  rollout. The per-tab observe badge reads `○ codex · <model> · unlinked` (an external/unbound codex); a
  MANAGED codex card/row wears the same teal pill + a 3-state dot, and its tab gets the bound overlay.
- **Data model (`Activity.h`).** New `enum AgentKind { Claude, Codex }` + `CodexProcessFacts`;
  `ExternalClaudeRow` gained `kind` (Claude default — every existing producer/consumer unchanged),
  `sandbox`, `approvalMode`, and the Codex `rolloutPath` (the date-sharded path, carried so the
  read-only plan + future actions need no re-resolve). The type name is kept for a minimal, rebase-cheap
  diff; `kind` discriminates. This is the **light "external-row" path** — see §19-Q3 for the
  external-row-vs-generalized-agent-abstraction choice the later control phases revisit.

**C2 — state via a rollout-tail PULL reconciler (DONE, commit `b91018a77`).** `ClassifyCodexLine` (pure:
an `event_msg` payload → a turn-boundary verdict) + `ReadCodexStateDelta` (a byte-cursor forward delta —
first-sight tail-seek of the last 1 MiB, a 4 MiB catch-up cap, a partial trailing line left unconsumed,
sticky on a quiet read) derive **Idle / Running / Waiting** from the rollout tail: `task_started` →
Running; `task_complete` / `turn_aborted(interrupted)` / `thread_rolled_back` → Waiting;
**last-boundary-wins** (proven over 33 live rollouts — timestamps 100 % monotonic, file-order = truth).
**NeedsApproval / Error are NOT PULL-derivable** (no approval/permission/error event exists in a
rollout), so Codex runs on a **3-state floor**. `CodexState` (`Activity.h`) lands on the board + tree
dot; still observe-only as facts, zero `~/.codex` writes.

**Managed lifecycle — launch / restore / window-restore / adopt (DONE, commits `64b2472e7` · `9922e4658`
· `51a8ca51d` · `efaa586e2`).** A managed Codex is a registry citizen via the **two-id model** (the
§19-Q3 first-class-`AgentKind` choice, NOT a parallel path): `SessionInfo.id` = OUR minted durable handle
(the registry / persistence / `_claudeTabs` key — never re-keyed, since Codex can't pin an id at launch),
`codexSessionId` = the real rollout uuid (the `codex resume` target + the transcript gate), filled by
`_ReconcileManagedCodex` on first prompt. `SessionInfo` gained `kind` (Claude default) + `codexSessionId`;
`TabKind` gained `Codex` (window-record refs + persistence (de)serialize it). Launch = the launch bar's
**Claude⇄Codex toggle** (directory-only — Codex has no typed-id resume/fork) or the EXTERNAL **Open New
Codex Session Here** → `_SpawnCodexSession` → `_LaunchCodexSession` (`BuildCodexCommandline` = `codex` /
`codex resume <uuid>` / `codex fork <uuid>` — fork WINS over resume, mutually exclusive — immediate managed
card, `AM_SESSION` stamp, no `CCMGR_*`); restore = the Archive
page (branch on `kind`, transcript-gated on the rollout, else fresh); window-restore = `_RestoreWindowTabs`;
adopt = `_AdoptExternalCodex(pid,cwd,fork)` (a **Fork-a-copy vs Resume-anyway** choice mirroring
`_AdoptExternalClaude`: fork = `codex fork <uuid>` into a NEW rollout, safe while the original still runs —
no two-writers hazard — else `codex resume <uuid>` take-over; original left running). A managed codex is
**deduped out of the External census** (`managedCodexTokens`) and **never** fed to `ObserveClaude` (it is
registered by the launch path; `_ReconcileManagedCodex` folds its C2 state onto the record). **Lifecycle +
state ONLY** — no injector/Prompt Queue Runner.

**Still deferred:** **C3** — low-latency PUSH by wiring Codex `notify` (turn-complete only) or
`~/.codex/hooks.json` (SessionStart/UserPromptSubmit/Stop/PreToolUse/PermissionRequest — payloads map
~1:1 to our wire line; the forwarder pattern is reusable) to the same bridge; **invasive** — it mutates
the user's GLOBAL Codex config (no per-session `--settings` like Claude) + hook-trust friction, so it is a
product decision. **C4** — bind a stdin injector + Prompt Queue Runner (DRIVE the Codex TUI); launch is
PULL-correlated (no `--session-id` to pin), resume=`codex resume <id>`, fork=`codex fork <id>`, model
fixed on resume; typed-vs-flight echo accounting needs C3's `UserPromptSubmit`.

---

## 12. Threading & synchronization (contract)

| Data | Owner | Writers | Readers | Sync |
| --- | --- | --- | --- | --- |
| `SessionRegistry` | engine | M-lane, S-lane, HooksBridge | all | existing internal `_mtx` |
| `_rosterByWindow` | `ProcessObserver` | UI lanes (N windows) | S-lane | `_rosterMtx` |
| `_correlation`, `_activity` | `ProcessObserver` | S-lane | UI lanes | `_tableMtx` (copy-out) |
| `_knownPids` | `ProcessObserver` | S-lane | S/M-lane | `_tableMtx` |
| tab maps `_claudeTabs`/`_claudeOverlays` | `TerminalPage` | UI lane only | UI lane | UI thread confinement |

- Engine lanes **never** call WinRT. UI lane **never** blocks on a survey — it reads the last
  published snapshot (eventual consistency, ≤ one heartbeat stale).
- Snapshots are copy-under-lock (`std::vector` returns), so readers hold no lock while iterating.
- `PublishRoster` diffs against the window's last roster; on change it `Wake()`s the S-lane.
- Teardown: `Engine` `Stop()`s the observer (join thread); `~TerminalPage` `UnpublishWindow` +
  detaches its probe token before the engine shuts down.
- Async option: the two engine lanes may run as `winrt::resume_background` coroutine loops on
  `Windows::System::Threading::ThreadPool` instead of `std::thread`; keep the **plain-C++** engine on
  `std::thread` to preserve the standalone test harness.

---

## 13. Edge cases & safety

- **Same-cwd ambiguity → solved.** Two claudes in one dir have **different** `WT_SESSION` (different
  tabs) → bound to the right tabs. Their transcripts disambiguate by `start ≈ ctime` (§8b).
- **PowerShell stale cwd → solved** by reading the **claude** process cwd, not the shell's.
- **Elevated / cross-integrity claude:** `OpenProcess(PROCESS_VM_READ)` fails → facts empty → mark
  observe-only (`runningApp=Unknown`, no injector) rather than mis-bind. Log once.
- **WOW64 / 32-bit target:** offsets differ; `claude.exe` is x64 so this is moot — but guard
  `IsWow64Process` and skip (don't misread) if it ever isn't.
- **PID reuse:** never key on PID; PID is a *cache* validated by `ProcessAlive` + re-derived under
  the stable `WT_SESSION`. A dead PID under a still-present `WT_SESSION` ⇒ re-survey finds the new
  one (the close→cd→reopen case we proved).
- **Foreign / nested terminals:** `AM_SESSION` present but `WT_SESSION` not in our roster ⇒
  observe-only. Real-WT claude (no `AM_SESSION`) ⇒ `WindowsTerminal`, never bound.
- **Codex (observe C1 + state C2 + managed lifecycle):** ENRICHED out-of-band from its date-sharded
  rollout (`<CODEX_HOME|~/.codex>/sessions/YYYY/MM/DD/rollout-<ISO-ts>-<uuid>.jsonl`) —
  model/effort/sandbox/approval/title/timing + a 3-state floor (Running/Waiting/Idle — no
  approval/error event in a rollout), classified ours/external by `AM_SESSION` like claude. The
  **observer** never registers/binds a codex (the External census stays observe-only); a MANAGED codex
  (launched/restored/adopted by us) IS a registry citizen via the launch path + the two-id model, but is
  still **never driven** (no injector/Prompt Queue Runner — that is C4). §11f / §19-Q3.
- **Debounce / caps:** survey ≤ 1 Toolhelp/known-interval; hard cap; abortable on `Stop`; the
  observer **never** writes to any shell stdin (invisibility invariant).
- **Orphaned CONSOLE groups → the reaper (§13a, below).** The one exception to "only reads": a
  session *we* launched whose ConPTY host died without its graceful shutdown is terminated.

### 13a. Orphaned console groups — the reaper (2026-09-04)

**The incident.** After a normal X-quit the user found **46 `claude.exe` + 146 `node.exe`** still
running. Forensics (`ProcessConsoleHostProcess` per process, parent chains, the `[engine] bridge
listening` markers in hooks.log): 35 of the claudes were **pwsh+claude pairs launched by release
instance PID 11144 (08-27 → 08-29)**, every one with a **live `pwsh.exe` parent**, a **dead parent
above it** (11144) and a **DEAD console host**; both of that day's normal quits (08:50 and 14:54)
had killed their 27 + 31 sessions cleanly. Instance 11144 had ended on **08-29 16:12** by the deploy
recipe's **force-kill**, whose `Stop-Process` list included **`OpenConsole.exe`** — and the release
loose layout lives under `K:\source\Agentmaster\…\bin\x64\Release`, so the `K:\source\Agentmaster\*`
path filter matched it.

**Why killing the host orphans the clients.** A ConPTY close is graceful *only* through the host:
`ConptyConnection::Close()` (or the terminal process dying — the Emperor's quit is a
`TerminateProcess`) breaks the **signal pipe**, the host's `PtySignalInputThread::_Shutdown` →
`VtIo::SendCloseEvent` → `CloseConsoleProcessState` → `HandleCtrlEvent(CTRL_CLOSE_EVENT)` →
`EndTask` per attached client, and the host exits **after** its clients did. `TerminateProcess` on
`OpenConsole.exe` skips all of it: the clients keep running with a dead console — no terminal can
ever reach them (their stdin/stdout point at nothing), their hook forwarder falls back to
`bridge.json` and feeds a **newer** instance phantom events for conversations it may have resumed
itself (two writers), and their `sessions/<pid>.json` heartbeats confuse pid-keyed binds. Their MCP
`cmd`/`node` children live on their **own** conhosts (alive), which is why `node.exe` piled up too.
The pre-existing orphan test (§11c: *parent* dead) never saw them — the parent pwsh was alive — so
they sat on every Triage Board as **35 phantom `Other` externals for six days** (the census line read
`other=37`: those 35 plus two genuinely console-hosted ones). A 36th leftover was a **lone wrapper** —
a `pwsh -NoExit -EncodedCommand` whose claude had already exited — which is why the reaper anchors on
wrappers too (a pwsh/powershell with a DEAD parent, an `AM_SESSION` env stamp and no claude/codex
descendant), not only on claude/codex facts.

**The reaper.** Primitives in `ProcessInspect` — `ReadConsoleHostPid(pid)`
(`NtQueryInformationProcess(ProcessConsoleHostProcess)`, low flag bits masked; **0 == unknown,
never "dead"**), `TerminateProcessById`, the PURE `DecideOrphanReap(OrphanReapInput, graceMs)` and
the PURE-with-injected-OS `CollectDeadConsoleGroup(snap, anchor, deadHost, hostOf)`. In the S-lane
(`ProcessObserver::_ObserveConsoleOrphan`, run for every **AM_SESSION-stamped, non-rostered**
claude/codex at each full survey — a stamp of *any* instance qualifies: a dead instance's, a sibling
install's, or ours; a rostered session's host is alive by definition):
1. its console host is read; **alive or unknown ⇒ not an orphan** (a prior dead reading was a
   snapshot race and is forgotten);
2. dead ⇒ it **is** an orphan from this survey on — counted in the census `orphan` bucket, **no
   External row** (the phantom cards are gone whether or not the reaper is on), logged once
   `[orphan] claude pid=… console host N is DEAD (no terminal can reach it) …`;
3. after **`kOrphanReapGraceMs` = 5 s** (≥ 3 full surveys — a client still mid-`CTRL_CLOSE` has an
   ALIVE host, so the graceful path is never raced) with the reaper ON, the whole **console group**
   is terminated with `STATUS_CONTROL_C_EXIT` — the walk climbs through parents on the dead console
   (the pwsh wrapper), then descends through children on it (attached tool shells), and **stops at
   any process on another console** (an MCP server exits by itself on stdin EOF, exactly as after a
   graceful close) — logged `[orphan-reap] claude pid=… host=… group=[pwsh.exe:32640 claude.exe:25520]
   …` + `[orphan-reap] terminate FAILED pid=… err=…` per refusal (elevated / other-user).
4. Rule #13 stands: a hand-typed `+`-tab claude (no stamp — WT regenerates the env), a real-WT tab, a
   bare-console claude, any other program — **never a candidate**.

Off-switch **`AppSettings::reapOrphanedSessions`** (default **ON**; cog → Behavior → General "Shut
down sessions whose terminal host has died"; Engine init seeds it, a cog Save pushes it live via
`SetReapOrphanedSessions`) — OFF keeps step 2 (recognized, hidden) and skips step 3. Engine-tested:
`TestOrphanConsoleReaper` (every veto leg of the decision; the group walk over the incident's exact
shape — wrapper + claude + attached bash, never the MCP console nor the live tab beside it; a live
read of the harness's own console host) + the settings round-trip.

**The recipe fix (the actual cause).** A force-kill must end **only the GUI process**
(`Agentmaster.exe`) — never `OpenConsole.exe`: the GUI's death closes the pipe handles and every host
then shuts its clients down gracefully and exits by itself. `CLAUDE.md`'s deploy inner loop and
`Install-Agentmaster.ps1`'s `Stop-RunningUnder` were both corrected (they wait for the hosts to
drain before touching the layout).

---

## 14. Phased rollout (milestones + acceptance)

Each phase ends with: **lib compile-check (no lock) → locked full deploy → live-verify in
`hooks.log`**. (Hold the `build-launch` mutex for any full build/launch/deploy.)

| Phase | Deliverable | Acceptance (live) |
| --- | --- | --- |
| **O1 — primitives** | `ProcessInspect.{h,cpp}` (snapshot, PEB cwd/cmdline/env/start, tree, `ReadClaudeFacts`); standalone tests | unit harness reads our own + a sample claude's cwd/env/cmdline correctly |
| **O2 — `AM_SESSION`** | mint + export in `Engine.cpp`; `[engine] AM_SESSION …` log | a spawned + a hand-typed claude both carry our `AM_SESSION`; real-WT claude does not |
| **O3 — `ObserveClaude`** | registry seam + `SessionInfo` enrichment + provenance | unit: upsert/merge idempotent; state never overwritten by an observation |
| **O4 — `ProcessObserver` S-lane** | census + classify + tables + `PublishRoster`/snapshots; wired into `SharedEngine` | `hooks.log` shows census + `RunningApp` classification each heartbeat |
| **O5 — UI lane swap** | `_ObserverProbe` replaces `_DiscoverClaudeTabsByCwd`; bind via table | hand-typed `claude` (pwsh, after `cd`) → board card + overlay ≤ 3 s; **the `Desktop\temp → cd → testy` scenario binds** |
| **O6 — activity + events** | full `TabActivity` taxonomy; enriched `[activity]` events; overlay/Manager adornments | overlay shows `pwsh → ClaudeCode → pwsh` transitions; external claudes grouped |
| **O7 — hardening** | debounce optimization; elevated/WOW64 guards; retire dead discovery scan | steady-state µs (no enum when unchanged); 24-h soak, no leak/wedge |

`TerminalAppLib.vcxproj`: register `Activity.h`, `ProcessInspect.{h,cpp}`, `ProcessObserver.{h,cpp}`
(the `.cpp` as `<PrecompiledHeader>NotUsing`, like the rest of `AgentMaster/`). Add the new pure
helpers to `AgentMaster/tests/`.

---

## 15. Testing

- **Standalone harness (`AgentMaster/tests/`)** — pure parts only, no WinRT:
  - `ReadClaudeFacts` cmdline/env parsing (feed canned strings → expected model/effort/kind/bg).
  - `ResolveSessionId` encoding + newest/tie-break (temp dir of fake `.jsonl`).
  - `classify(RunningApp)` truth table.
  - `ObserveClaude` upsert/merge + provenance (no state clobber).
  - Tree helpers (`FindDescendantByImage`, `ChildrenOf`) over a canned `ProcEntry` vector.
- **Live integration** — the `Desktop\temp` rig already used: hand-typed claude, `cd`, `--resume`,
  `/resume`, close→reopen; assert bind ≤ 3 s, correct cwd, correct id, stable across restart.
- **Negative** — a claude in the real Windows Terminal: must classify `WindowsTerminal`, never bind,
  never appear on the managed board.
- **Perf** — confirm survey ≈ 10 ms off-thread @ 2 s; UI probe < 1 ms; no UI jank.

---

## 16. Risks & mitigations

| Risk | Mitigation |
| --- | --- |
| Undocumented PEB offsets drift on a future Windows | one centralized helper; WT itself depends on the same read; guarded + best-effort (empty on mismatch, falls back to observe-only) |
| Toolhelp cost at scale | ONE snapshot per survey reused for all tabs + census; 2 s heartbeat; debounce optimization (O7) |
| `encode(cwd)` mismatch vs Claude's scheme | fallback to reading each project dir's head `"cwd"` (cached) |
| Two Agentmaster instances | `AM_SESSION` is per-process GUID → cleanly separable; each binds only its own |
| State flapping push vs pull | provenance: `ObserveClaude` never sets state; hooks + tail own it |
| Privacy (reading env/cmdline) | all local, same-user, never transmitted; redact secrets in any logging |

---

## 17. File-by-file change list

**New**
- `AgentMaster/Activity.h` — enums + `ClaudeProcessFacts`/`CorrelationRow`/`TabActivityRow`/`TabRosterEntry`/`ObservedClaude`.
- `AgentMaster/ProcessInspect.{h,cpp}` — snapshot + PEB reads + tree + `ReadClaudeFacts` (promote from `ClaudeSpawn.cpp`).
- `AgentMaster/ProcessObserver.{h,cpp}` — the S-lane.
- `AgentMaster/tests/*` — new unit cases.

**Modified**
- `AgentMaster/SessionModels.h` — `SessionInfo` enrichment fields (transient).
- `AgentMaster/SessionRegistry.{h,cpp}` — `ObserveClaude`; set `hookWired`/`lastHookUnixMs` in `OnHookEvent`.
- `AgentMaster/Engine.{h,cpp}` — `amSession` field; mint+export `AM_SESSION`; construct/own/Start/Stop `ProcessObserver`; expose `observer`.
- `AgentMaster/ClaudeSpawn.{h,cpp}` — delegate `ClaudeCwdForShell` to `ProcessInspect`; keep `ClaudeProjectsDir`/`ResolveClaudeTranscriptPath`.
- `TerminalApp/TerminalPage.{h,cpp}` — `_observer`; `_ObserverProbe` (replaces `_DiscoverClaudeTabsByCwd`); roster build via `RootProcessHandle`; register/unpublish by token.
- `TerminalApp/AgentTabOverlay.{h,cpp}` — render `model`/`effort`/`kind`/`runningApp`; activity-aware visibility.
- `TerminalApp/AgentManagerContent.{h,cpp}` — adornments + optional External group.
- `TerminalApp/TerminalAppLib.vcxproj` — register the three new files.
- `doc/agentmaster/DESIGN.md` / `IMPLEMENTATION.md` — link this doc; add the observer milestone row.

---

## 18. Correctness rules preserved (do not regress)

- **#7** state from transcript + process facts, never the TUI.
- **#1** "waiting is three states" — unchanged tail→`Stop` path; `ObserveClaude` never sets state.
- **#3 / #9** bind injector by `sessionId`, correlated by exact `WT_SESSION` (+ `AM_SESSION` owner) —
  never guessed.
- **#10** one engine; observer in `SharedEngine`; per-window roster/probe detached by token on teardown.
- **Invisibility invariant** — the observer only *reads* (PEB/Toolhelp/filesystem); it never writes
  to a shell.

---

## 19. Open questions

1. ~~Window attribution in `AM_SESSION` (`:<windowId>`) now, or defer until multi-window observer needs it?~~
   **RESOLVED — shipped (§7):** a Manager-Launched session carries `AM_SESSION = <instanceGuid>:<windowId>`
   (the launching window appends its id via `spec.env`); a hand-typed `+`-tab claude carries the bare
   process `<instanceGuid>`. `ClassifyRunningApp` matches on the GUID **prefix**, so both forms are ours.
2. ~~Surface external (`WindowsTerminal`) claudes in the Manager at all, or only count them?~~
   **RESOLVED — surfaced (§11c):** externals appear as a full **External (N)** group on the Triage Board
   AND in the Explorer Tree's **EXTERNAL** scope — enriched (title / host label / model · effort / timing),
   left-click → a read-only Prompt Queue, right-click → Adopt / Open-New-Session-Here / Bring-Window-To-Front
   — but never bound (observe-only).
3. ~~Codex: keep as bare acknowledge, or reserve an enrichment slot for a future Codex integration?~~
   **RESOLVED — C1 (observe) + C2 (state) + the managed launch/restore/adopt lifecycle shipped (§11f):**
   Codex sessions are detected, rollout-resolved, state-derived, and fully lifecycle-managed
   (launch / restore / window-restore / adopt) — lifecycle + state only, never driven (C4). The C1
   *census* stays the **light external-row** path; the **managed** path took the follow-on's other fork —
   graduating `SessionInfo` to a **first-class `AgentKind`** (`kind` + `codexSessionId`, `TabKind::Codex`),
   so a managed Codex is a registry / persistence / window-record citizen reusing the Claude seams, rather
   than a parallel Codex-managed path. The remaining open question is **C3/C4** (PUSH + driving).
4. O7 debounce: gate on roster-equality + PID-liveness only, or add a `ReadDirectoryChangesW` watch on
   `projects/` to event-drive transcript-appear instead of the heartbeat?

---

## 20. Duplicate conversations — one host tab per conversation (2026-10-14, NOT BUILT yet)

### 20a. The incident

- **What froze:** the release instance (pid 2964) stopped answering on 2026-10-14. Its UI thread was busy,
  RAM use reached 98 %, and a click waited for minutes (the UI half is UI_THREAD.md §12).
- **The trigger:** ONE conversation (`97eb07dd…`) ran in two or three claude processes, each in its own tab
  of one window. Claude Code allows this: a `/resume` of a conversation that is already open, a second
  `claude -c` in the same folder, or a Restart beside a copy that keeps running each start a new process on
  the same conversation. Each process writes the same transcript and reports the same session id in its
  presence heartbeat (`~/.claude/sessions/<pid>.json`).
- **The loop:** the survey reads the presence id first (§8b), so it correlated EVERY such tab to the
  session. A session binds to ONE tab (`_claudeTabs` is keyed by session id), so in each UI-lane tick one
  of the tabs was unbound, and PASS 2 bound it (`[discover] … (observer re-home (moved) wt=…)`). That MOVED
  the session off the other tab, which the next tick bound back. hooks.log holds about 175,000 such binds in
  2.8 days.
- **What each bind cost:**
  - a new per-tab overlay; each overlay leaked its three summary-panel grips (TAB_OVERLAY.md §13k);
  - a synchronous `SaveSessions(Snapshot())` of the whole fleet;
  - registry notifications, so the Agent Manager page rebuilt itself about once a second (UI_THREAD.md §12).
- **Facts flipping:** the copies' observations and hooks wrote their own tab token onto the record in turn.
  The liveness sweep looks for the record's token in the bound tab (`TabLanes::JudgeLiveness`, the lanes
  tick's rule); when the
  token named the other tab, it found no pane and archived the session (`[liveness] dead -> archived`).

### 20b. The rule

- **One host per conversation** (`AgentMaster/ConversationHosts.h`, pure). `PickConversationHost` ranks
  the tabs that run a conversation:
  1. the tab that its window binds to the conversation (`TabRosterEntry::boundSessionId`);
  2. the registry's recorded host (`SessionInfo::tabToken`);
  3. the claude that started first (an unknown start ranks last);
  4. the lower `WT_SESSION` (only so that the same facts always give the same host).
- **Rule 1 is what stops the move:** the tab that already hosts the conversation keeps it while its claude
  runs it. The host changes only when the host's claude exits, switches conversation (`/clear`,
  `/resume`), or its tab closes.
- `FindDuplicateConversations` groups the survey's claims by session id and returns one entry per
  conversation that runs in two or more tabs: its host and the other tabs (the duplicates). A conversation
  in one tab, the normal case, costs one hash-map entry and nothing else.

### 20c. Where it applies

- **The survey** (`ProcessObserver::_surveyOnce`, step 3b): every rostered claude with a session id gives a
  `ConversationClaim`; its `ObservedClaude` waits in `pendingObserved`. After the roster loop:
  - `FindDuplicateConversations` chooses the hosts (rule 2 asks `SessionRegistry::GetTabToken`, once per
    duplicated conversation);
  - each duplicate's correlation row gets `CorrelationRow::duplicateOfWt` = the host's `WT_SESSION`;
  - `SessionRegistry::SetDuplicateConversationHosts` publishes the set BEFORE the feed;
  - only the non-duplicate observations are fed to `ObserveClaude`;
  - `_LogDuplicateConversations` logs a change of the set.
- **Each observation carries its OWN process's heartbeat** (`presenceFactByPid`, 2026-10-15): the
  by-session table holds one row per session id, so with two processes on one conversation it held
  whichever row was read last, and the host's observation could carry a copy's `busy` / `idle` /
  `waiting` (a copy's `busy` promotes the host to Running through `recon-subagent`; its `idle` can end the
  host's turn through `recon-stop-idle`). A process with no row of its own yet still takes the
  conversation's row, as before.
- **The roster** (`TabRosterEntry::boundSessionId`): the UI lane's PASS 1 fills it from `_claudeTabs`;
  `PublishRoster` compares it, so a re-bind reaches the next survey at once (a Wake).
- **The registry** (`SessionInfo` is not changed):
  - `OnHookEvent` drops a hook whose (session id, tab token) pair is a duplicate, whole: no state change, no
    token, no Typed row, no provenance. The first drop per pair is logged (`[duplicate-host] dropped <Event>
    for <sid> from ConPTY <token> …`).
  - `ObserveClaude` drops such an observation silently (a belt: the survey never feeds one).
  - A hook from the same tab for ANOTHER session (that tab ran `/clear` or `/resume` into a conversation of
    its own) is applied as before.
  - The set is REPLACED by each survey, so a tab that is no longer a duplicate is heard again at once.
- **The UI lane** (`TerminalPage::_ObserverProbeBindPass`, the lanes tick's bind pass) never binds a row with `duplicateOfWt`. A
  belt also refuses a row whose conversation this window binds to ANOTHER tab whose claude still runs it
  (a survey that predates the roster publish). Such a tab gets the observe badge
  `○ claude · same conversation as another tab · unlinked` and a gray status dot; one
  `[discover] <sid> wt=<wt> (pid N) not bound: tab wt=<host> hosts the same conversation …` line per pair.
- **The bind chokepoint** (`TerminalPage::_BindClaudeSessionToTab`) refuses a pair that the registry lists
  as a duplicate, whatever path asks (the reconcile tick's `_AdoptExternalSession`, hook adoption):
  `[adopt] <sid> not bound via <origin>: tab wt=<token> runs the same conversation as the tab that hosts it`,
  once per pair (`_duplicateConversationLogged`, pruned when no source reports the pair any more).

### 20d. What still moves a session

- **A new copy can move the session ONCE.** A `/resume` of an open conversation in tab Y sends its
  `SessionStart` (token Y) before the next survey sees Y's claude. The hook stamps the record's token with
  Y; the liveness sweep of the window that binds the session to tab X then finds no pane for Y in X and
  archives the session, and the reconcile tick binds it to Y. On the next survey Y is bound (rule 1), so Y
  hosts and X is a duplicate. The session followed the user's latest `/resume`, and it stays there.
- **The host stops running the conversation:** the next survey sees one tab, the set loses the entry, and
  the remaining tab binds through the ordinary path.

### 20e. Logs

- `[observer] duplicate conversation <sid>: host tab wt=<wt> (pid N), also running in wt=<wt> (pid N) — …`
  when a conversation starts to run in two or more tabs, or its host or duplicates change;
  `[observer] duplicate conversation <sid> resolved — one tab runs it again` when it is back to one tab.
  An unchanged set logs nothing, so a duplicate that lasts for days costs one line.
- `[duplicate-host] dropped …` (registry), `[discover] … not bound …` (UI lane), `[adopt] … not bound via …`
  (bind chokepoint): once per (session, tab) pair while it stays a duplicate.

### 20f. Tests and gaps

- **Tests:** `TestConversationHosts` (the ranking, its order independence, the grouping, the incident's
  three-tab shape) and `TestDuplicateConversationHosts` (the registry drops; the host and other sessions
  still heard; the set replaced; the pure half end to end), in `tests_state.cpp`.
- **Not changed:** two claude processes on one conversation still write ONE transcript (Claude Code's
  behavior; the two-writers hazard of the adopt path). Agentmaster drives only the host: the Prompt Queue
  Runner's injector is the host's.
- **Gap:** a conversation bound in TWO windows (each window binds the session to its own tab) keeps both
  bindings; rules 2–4 pick the host, the other tab's hooks are dropped, and the stdin injector is the one the
  last bind registered. No such state was seen; the incident was one window.

## 21. Claude Code background sessions — a tab follows its conversation into the daemon (2026-11-18, NOT BUILT yet)

### 21a. The report

- **The user, 2026-11-18:** "I did /fork <text> and the tab no longer updates and a new side menu card with guid as
  title actually now has the status updates of the tab that did /fork. the guid card has no tab and double-clicking
  doesn't open the tab. Fix. There are other / commands that are builtin that might break us."
- **What hooks.log and `~/.claude/sessions` showed** (production, the tab "gaprush", conversation `6ab8b1af…`):
  - 06:25:54 the user typed `/fork <task>`. Within 11 seconds three new claude.exe ran under Claude Code's DAEMON,
    none under the tab: `7c488ed3` (the task, in a git worktree), `0fac38d6` (a copy of the tab's own conversation)
    and `0d42712a` (a "spare").
  - Every hook of those three arrived with an EMPTY tabToken (`[bind-try] 0fac38d6 token= …`,
    `[adopt] … observe-only (no tabToken)`), so the hook adoption minted three live, untitled, tab-less
    `external` records: the cards titled with their GUIDs (the side panel's `title.empty() ? id` fallback).
  - The tab's own claude (pid 131124) kept its presence row on `6ab8b1af`, now `idle` for good, with
    `"parkedJobId":"0fac38d6"`; the user's next prompts in that tab fired `UserPromptSubmit` for `0fac38d6`. The tab
    was bound to a conversation that no longer moved, and its status went to the GUID card.

### 21b. How Claude Code 2.1.322 runs background sessions (read from its binary and the incident's files)

- **The daemon.** `claude daemon run --origin transient --spawned-by {"label":"claude","cwd":…,"pid":<the tab's
  claude>}`, started through WMI (its parent is `WmiPrvSE.exe`, so it outlives the tab and Agentmaster). Each JOB is
  `claude --bg-pty-host \\.\pipe\cc-daemon-<id>-pty-<job> <cols> <rows> -- claude --session-id <new> --fork-session
  --resume <source> <respawnFlags>`: a pseudo console of the daemon's own around a claude that has no terminal of the
  user's. `respawnFlags` (the job's `~/.claude/jobs/<job>/state.json`) are the launching claude's own flags, OUR
  `--settings hooks-settings.json` and `--plugin-dir`s included, so every job fires Agentmaster's hooks.
- **The environment.** The daemon inherits the tab's whole environment; its jobs get all of it EXCEPT `WT_SESSION`
  (Claude Code drops it). So a job's hooks carry no tabToken, while `AM_SESSION`, `CCMGR_*`, `AM_LINK` and
  `AM_LINK_TOKEN` stay ("hello from 0fac38d6 (launched as 6ab8b1af)"). A job also gets `CLAUDE_CODE_SESSION_KIND=bg`,
  `CLAUDE_BG_SOURCE` (`slash` for a slash command's job, `spare` for a spare), `CLAUDE_JOB_DIR`,
  `CLAUDE_CODE_SESSION_NAME`, and — a `/fork` task — `CLAUDE_CODE_RESUME_SOURCE_ALIVE=<self>|<fork boundary>|<source id>`.
- **The presence rows** (`~/.claude/sessions/<pid>.json`) gained: `kind` (`interactive` | `bg` | `daemon` |
  `daemon-worker`), `jobId` (a bg row's short id: the session id's first 8 hex digits), `parkedJobId` (an interactive
  row's "session X, moved to the background from this window"), `name` (Claude Code's name for the session), `spare`
  (a pre-started bg process waiting for a job; its session id is a placeholder that never gets a transcript).
- **The park.** `/fork <task>` with the fleet on ("Copy this conversation into a new background session and keep
  working here") runs the task as a job AND moves the window's conversation into a job too: a `--fork-session` COPY
  under a new id, the original transcript ending in `{"type":"continued-in","continuedInSessionId":"<copy>"}`. The
  window writes `parkedJobId`, keeps its own old session id, and runs Claude Code's agent view in-process with that
  job opened (`autoOpenJobId`): the user keeps typing into the copy.
- **`claude attach <id|name>`** ("Open the background session in this terminal. ← returns to agent view, Ctrl+Z drops
  back to your shell. The session keeps running either way.") shows a job in a terminal and wakes a stopped one.
- **`claude --resume <id>` of a conversation a live job holds does NOT open it:** "session X is already running in the
  background, so this started a copy as Y. `claude attach X` opens the original." Two conversations then diverge.
- **The built-in commands and what each does to a tab's conversation** (2.1.322):

  | Command | What Claude Code does | Agentmaster |
  |---|---|---|
  | `/clear` | the same process, a new id (SessionStart `clear`) | re-homes the tab (unchanged) |
  | `/resume <id>` | the same process switches to an existing id | re-homes the tab (unchanged) |
  | `/branch [name]` | writes a copy (every line carries `forkedFrom`) and switches the same process to it (SessionStart `fork`) | re-homes the tab; the branch keeps the tab's name as a fork title (§21c.8) |
  | `/fork <task>` (fleet on) | the task runs as a job; the window's conversation moves into a job (a copy, new id) that the window shows | the tab follows the copy (§21c.1); the task gets a card of its own (§21c.4) |
  | `/fork <directive>` (fleet off) | an in-process background agent with the full context | nothing moves (its hooks name the tab's own session) |
  | `/background` (`/bg`) | moves the window's conversation into a job and frees the terminal | as `/fork`: the tab follows a park; a job no window shows gets its card |
  | `/subtask <task>` | a subagent with the full context whose result comes back (offered with the fleet on) | a job it starts is a background session like any other |
  | `/cd <path>` | moves the transcript to the new folder's project, the SAME id (a `relocated` line) | tracking unchanged; the record keeps its launch folder (§21d) |
  | `/teleport` (`/tp`), `/remote-control` | to the cloud / from claude.ai; a remote bridge | not handled specially (§21d) |
  | `/rename` | Claude Code's own name for the session | ignored for a tab (Rule #11); a tab-less job's card follows it (§21c.4) |
  | `/exit` | the claude exits; the pwsh host stays | unchanged (a `SessionEnd` → Done) |
  | `claude attach`, `claude agents`, `logs`, `stop`, `kill`, `respawn`, `rm`, `daemon` | verbs that run no conversation | never guessed a conversation from their folder (§21c.3) |

### 21c. What Agentmaster does

The pure rules are `AgentMaster/BackgroundSessions.h`; the survey's half is `ProcessObserver::_surveyOnce` (steps 1c,
3 and 3c), the registry's half `SessionRegistry` (`ObserveClaude`, `OnHookEvent`, `RetireBackgroundSpare`,
`TablessLiveSessionIds` / `RetireTablessSession`), the launch half `ClaudeSpawn` (`SetBackgroundJobLookup`,
`BuildClaudeAttachCommandline`) and `TerminalPage` (`_LaunchClaudeSession`, `_OpenBackgroundSessionTab`).

1. **A tab follows its parked conversation.** Step 1c collects the survey's live background jobs (validated "bg" rows
   of OUR claudes — `AM_SESSION`; spares apart) with their parent (`BackgroundParentFromLaunch`:
   `CLAUDE_CODE_RESUME_SOURCE_ALIVE`'s third field, else the `--fork-session --resume <transcript>` stem). In step 3 a
   tab's claude whose own row names a live `parkedJobId` SHOWS that job (`ResolveTabShownBackgroundJob`): the
   observation carries the JOB's session id with THIS tab's `WT_SESSION`, the job's heartbeat, busy children, model and
   folder, `bgJobId`, `bgParentId`, and — when the job's parent is the conversation the tab is bound to —
   `carryTitleFrom`. `ObserveClaude` stamps the tab's token on the job's record and gives it the tab's title; the
   reconcile tick (the lanes tick's reconcile → `_BindClaudeSessionToTab`) re-homes the tab onto it (the old record
   archived; the note, the side panel pin and the managed provenance carried as for a `/clear`), and from then on the
   job's token-less hooks drive the TAB's card. The pid stays the tab's own claude: what Restart and Deactivate end
   (the job is the daemon's and outlives both), and why their rewind seams see the job as a holder they cannot end.
2. **A tab running `claude attach <id|name>`** shows the job its target names (a job id, a session id, a unique
   session-id prefix of 8+ characters, a unique name; an ambiguous one opens nothing).
3. **Verbs never guess.** A claude whose command line is one of Claude Code's verbs (`ParseClaudeCliInvocation`:
   attach, agents, logs, stop, kill, respawn, rm, daemon, the pty host) runs no conversation: it never takes the
   transcript-age fallback (Rule #14's last resort), which would bind its tab to whatever transcript appears next in
   its folder.
4. **A job no tab shows gets a card of its own** (step 3c). A job counts as shown when a tab's claude shows it OR a
   tab is BOUND to its conversation (a restored or deactivated tab whose claude has not started). Every other job is
   observed with no tabToken and `bgDetached`: `ObserveClaude` clears a stale token (an attach tab that closed),
   titles the record with Claude Code's name and follows its renames while the title is still the name it took last
   (`FollowBackgroundSessionName`; a rename in Agentmaster wins from then on), and fires no adoption (nothing to
   bind). Its card sits right below its parent's card (SIDE_PANEL.md §2p), says "background ·" on its folder line,
   and a double-click OPENS it: `_ActivateClaudeSession` → `_OpenBackgroundSessionTab` launches a resume of the record
   right after the parent's tab (the spawn builder turns it into `claude attach <job>`, item 7), so it becomes a
   normal tab, and the Telegram bot gives it a topic like any tab (it lists only records with a tab token).
5. **Spares are forgotten.** A spare's SessionStart made a record under its placeholder id; once that id is proven
   transcript-less (once per id), `RetireBackgroundSpare` removes the record — only while it is exactly what the hook
   made (external, no injector, nothing queued, untitled).
6. **A tab-less record ends.** A live record no tab binds (no token, no injector) whose conversation NO live presence
   row names any more — a detached job that ended, a spare that exited before a survey named it — is retired by
   `RetireTablessSession` once it has been quiet (no hook, no observation) for `kTablessRetireGraceMs` (15 s): removed
   when it never got a transcript, archived otherwise (Rule #16: resumable from the Sessions browser).
7. **Resumes attach.** `BuildClaudeSpawn` (a resume) and `BuildClaudeRestartSpec` (a resume) ask the app-set lookup
   `FindLiveBackgroundJobId` (a direct read of the presence rows: the observer's first survey may not have run when a
   restored tab starts). A live job holding the conversation makes the spec `"<claude.exe>" attach <job>`
   (`ClaudeSpawnSpec::attachJobId`; `[bg-attach]`): a window restore, a Deactivate's re-activation, a Restart, a
   Sessions-page resume and a card's double-click show the running conversation instead of starting a copy. With an
   attach, `_LaunchClaudeSession` keeps the record's live state (no restore normalization, no cut-off flag), types no
   remembered draft, arms no fork stop watch, and makes no API-error rewind; a live job also counts as "the
   conversation exists" before its transcript does. Restart's two questions stand down (`[restart-question]`,
   `[interrupt-rewind]` "not asked/offered — Claude Code background job …"). Every other program that compiles
   `ClaudeSpawn.cpp` leaves the lookup unset and resumes as before.
8. **`/branch` keeps the tab's name.** A SessionStart(source `fork`) with a tabToken whose record has no title — or
   still the folder name a bind derived (`SessionInfo::titleDerivedAtBind`: the observer can bind the branch before
   its hook lands) — takes `DeriveForkTitle(<the other record holding that ConPTY>.title)` ("gaprush" → "gaprush
   (fork)"). Never over a title somebody chose; never for a /clear or a token-less daemon job.
9. **A token-less SessionStart fans out to no window** (`OnHookEvent`): it only logged `[bind-try] … token=` and
   `[adopt] … observe-only (no tabToken)` in every window, several times per `/fork`.

### 21d. Limits

- **The agent view.** After a park the window shows Claude Code's agent view, where the user can open ANOTHER job (←
  returns to the list). Nothing on disk says which job is open, so the tab keeps following the parked one.
- **What moves with a park:** the title, the note and the side panel pin (the re-home's carries). The prompt queue,
  the tags and the favorite stay with the conversation the tab left, as for a `/clear`.
- **Closing a detached card** is refused while its job runs (the existing "claude pid still alive, not hosted in this
  window" rule); stop a job with Claude Code (`claude stop <job>`, `/stop` in the attached tab).
- **`/cd`** keeps the conversation id (the transcript moves), so tracking holds; the record's `workingDir` stays the
  launch folder, so a later resume starts there (Claude Code finds the relocated transcript by its id).
- **`/teleport` and `/remote-control`** are not handled specially: a remote attach switches the process's id like a
  `/resume` (the tab re-homes), its transcript may not be local.
- **A job of ANOTHER Agentmaster instance or of a plain terminal** (a foreign or no `AM_SESSION`) is not ours: it is
  neither followed nor carded, and the census keeps it External.

### 21e. Logs (hooks.log)

- `[bg] tab wt=<wt> (claude pid N, parked its conversation <sid8> | `claude attach`) shows Claude Code background job
  <job> (session <sid8>, pid N, "<name>", from <parent8>): the tab follows that conversation` — once per (tab, job).
- `[bg] <sid8> (Claude Code background job <job>) continues <parent8> in its tab and keeps that tab's title "<title>"`.
- `[bg] Claude Code background job <job> (session <sid8>, pid N, "<name>") runs with no tab of ours: its own card,
  below <parent8>'s; opening it attaches in a new tab (claude attach <job>)` — once per job while it stays tab-less.
- `[bg-spare] <sid8> forgotten: a Claude Code daemon SPARE …`; `[tabless] <sid8> forgotten | archived …`.
- `[bg-attach] <sid8> launch|restart: Claude Code background job <job> runs this conversation - the tab ATTACHES …`;
  `[restart] claude <id> (attach to background job <job>)`; the Deactivate line says "attach to background job".
- `[branch] <sid8> branched in place from <origin8> (SessionStart fork on ConPTY <wt>): its tab keeps the name as "…"`.
- `[nav] activate <sid8> (a background session no tab showed: opened in a new tab here)`.

### 21f. Tests

- `tests_background.cpp`: `TestBackgroundSessionRules` (the command-line split, the verbs, the shown job, the
  attach targets, the parent, the followed name, the sticky order), `TestBackgroundPresenceFacts` (the presence
  fields from files shaped like the incident's, the parent's process facts, the live lookup's "no job"),
  `TestBackgroundAttachSpawn` (`claude attach`, the lookup seam), `TestBackgroundRegistry` (detached jobs, the kept
  tab title, spares, the end of a tab-less record, `/branch` in both orders). `TestRegistryFanout` (tests_state.cpp)
  pins the token-less SessionStart that fans out to no window.
- **Not tested live:** a real `/fork`, `/bg`, `/branch` and `claude attach` in a built Agentmaster (the facts above
  were read from Claude Code 2.1.322's binary and the incident's files; no build was made).

## 22. Never a second claude on one conversation — the conversation hold (2026-11-23, NOT BUILT yet)

### 22a. The incident

- **2026-11-23, production.** The instance ran with administrator rights. Each click on one of its toasts made Windows
  start a normal-rights copy (`Agentmaster.exe -ToastActivated -Embedding`, at 06:40 and 07:04): COM never hands a
  normal-rights client to an elevated class object. Each copy became a second instance on the same profile. It reopened
  all four windows, and its restore wake and every window's focused tab resumed conversations the first instance's
  claudes were still running. With `CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1`, the second claude of a busy conversation
  CONTINUED its turn beside the first: two claudes on one transcript, doing the same work twice.
- **The instance half** is fixed in PROFILES.md §2e: one live instance per profile, machine-wide, and the later launch
  exits. This section is the other half. Whatever starts the second claude (another Agentmaster, another window, a plain
  terminal), a managed tab never starts a claude on a conversation a live claude already runs, unless the user asks.
- **Claude Code does nothing against it:** an interactive `--resume` of a conversation another interactive claude runs
  simply starts. Only a background job's conversation answers "already running in the background" (§21b).
- **The user's pick** (2026-11-23, "Hold the tab (every start)", with "This feature is needed because it happens
  sometimes. Also make sure telegram supports this"): the bulk starts skip such a conversation and log why; a tab that
  starts anyway shows a notice in its terminal and waits. Enter starts it anyway, and it starts by itself once the
  other claude ends. Telegram: MESSAGING.md §21.60. Teams: TEAMS_CHANNEL.md §15.12.

### 22b. Who holds a conversation

- **A live INTERACTIVE claude whose presence row names the conversation** (`<CLAUDE_CONFIG_DIR | ~\.claude>\sessions\
  <pid>.json`). The row must meet four conditions:
  - its `kind` is empty (a claude before 2.1.3xx) or `interactive`;
  - it has no `spare`;
  - it has no `parkedJobId`: a window whose conversation moved into a job runs no more turns of the id it still names
    (§21b);
  - it is its process's own: the pid is alive, and its creation time equals the row's `procStart` to the millisecond
    (`PresenceRowMatchesProcess`). A crashed claude's row lingers, and Windows reuses pids.
- **The C++ and the PowerShell answer it the same way.** `PresenceRowRunsConversation` and
  `FindLiveClaudeOnConversation` / `…In` (ProcessInspect.h) answer for the bulk starts. The gate's `amHolder` is the same
  reading in PowerShell. A creation time the gate may not read counts as a match, the cautious side: an elevated claude
  seen from a normal tab, under Windows PowerShell's stricter handle.
- **Any claude counts**, whoever started it: another tab or window, another Agentmaster, a plain terminal. The only
  limit is that it must write its row into the presence folder of the tab's own `CLAUDE_CONFIG_DIR`, the folder claude
  itself writes.
- **A Claude Code background job** (a `bg` row) is not a holder: a resume of its conversation ATTACHES to it (§21c.7)
  and never starts beside it.

### 22c. The gate: every resume a managed tab launches

- **Which launches get one.** `ConversationHoldGateForSpec(spec)` (ClaudeSpawn.h) gives a gate to every spec that
  RESUMES a conversation (`--resume <id>`, `ResumedConversationOf`). A fresh launch, a fork (`--fork-session`) or an
  attach to a background job gets none, and its launch script is byte for byte what it was.
- **The seams that ask for it:**
  - `_LaunchClaudeSession`: a restored tab, a reopened window's dormant tab, a Sessions-page or Telegram resume, a
    re-activation;
  - Restart;
  - Deactivate's park (the parked tab's later resume);
  - the `/handover-here` seam asks too, and its successor, a new id, gets none.
- **Where it sits.** `BuildPwshHostedCommandline` puts the gate (`BuildConversationHoldGateScript`) FIRST in the tab's
  PowerShell:
  - before a preset's key moves into the environment, so no key sits there while the tab waits;
  - inside the console guard, so a tab closed mid-wait still gets the guard's reset.
- **When it decides.** It runs when the tab's terminal STARTS (its first layout, an Activate, a wake), not when the tab
  is made. A dormant tab therefore decides hours later, with whatever runs then.
- **What it does:**
  1. It looks for a holder. With none, the launch goes on at once (0.15–0.25 s, measured).
  2. **The grace:** a holder that ends within 3 s is waited out without a word. That is a Restart's own old claude,
     still leaving.
  3. **The notice**, in the tab (yellow):

     ```
     [Agentmaster] This conversation is already running in another claude (pid 94804, started 08:45:30, in K:\source\Gym.NET).
     [Agentmaster] Starting it here too would make two agents work in one conversation, so this tab waits.
     [Agentmaster] Press Enter to start it here anyway, or close this tab. It starts by itself when that claude ends.
     ```

     The gate also writes the HELD file `<profile>\conversation-hold\<id>.held` (`gatePid`, `holderPid`,
     `holderStart`, `holderCwd`, `sinceUnixMs`; ConversationHold.h owns the names and the format) and one
     `[conv-hold]` line in hooks.log.
  4. **The wait.** Enter (any other key is read and dropped) and a GO file naming its own process (`<id>.go`, written by
     Telegram's ▶ Start anyway or by ▶️ on the hold's notice in Teams) are read every quarter second; the holder's end is looked for every second. A GO file
     naming another process is ignored, so a stale one never starts a later gate.
  5. **The release.** One line says why it goes on: "Starting it here anyway.", "Starting it here anyway (asked from
     Telegram or Teams).", or "That claude has ended: starting the conversation here.". A gate cannot tell which
     connector wrote its GO file. The HELD file is deleted in a `finally`,
     so Ctrl+C removes it too, and the launch goes on exactly as it would have.
- **It fails open.** A try/catch wraps everything: any failure inside lets the launch go on as before the hold existed.
  A conversation id not in claude's form (`IsConversationHoldId`), or an empty path, builds no gate.
- **Its text.** Its paths go in as PowerShell single-quoted literals (`PsSingleQuote`), and its text is plain ASCII.
  It adds about 3,300 characters of script, about 8,800 on the command line once base64'd. A resume carries no prompt
  on its command line, so even the longest one (long profile, claude and pwsh paths, a preset's key) stays far under
  `CreateProcessW`'s 32,767.

### 22d. The bulk starts skip a held conversation

- **The restore wake** (PERSISTENCE.md §14) does not wake a busy tab whose conversation a live claude already runs. It
  checks when it plans the wake, and again at the wake itself (a claude elsewhere may have started since; then no
  pacing slot is spent). That claude carries the turn, and the tab stays dormant.
- **Activate All Tabs** skips a DORMANT tab (its terminal not connected yet) whose conversation a live claude runs,
  without a pacing slot. A started tab is never asked: its own claude would read as its holder.
- **Everything else that starts a tab goes through the gate**, which shows the notice in the tab: the user's click, a
  jump (a toast, a card, the Manager page, Telegram), a reopened window's focused tab.

### 22e. What a held tab does meanwhile

- **Its terminal runs PowerShell, not claude.** Nothing types into it. The queue's sends, `/steer`, `/enter`, Send now
  and the draft retype all read claude's own input box first (DELIVERY.md, PENDING_INPUT.md), and the gate draws none,
  so a prompt sent meanwhile waits in the queue until the tab's claude starts.
- **The remembered draft** is typed back only while the draft restore still waits for the box. It gives up 10 minutes
  after the tab started (`[draft-restore] … gave up 10 min after start (box never readable)`), and the draft stays
  remembered on the record.
- **The record and its card still follow the conversation's transcript**: the scanner tails the file the holder
  writes, so the card shows the holder's turns.
- **Start anyway** (Enter, Telegram's button, or ▶️ on the notice in Teams) starts claude exactly as the tab would have, beside the holder. With
  `CLAUDE_CODE_RESUME_INTERRUPTED_TURN` on and the holder mid-turn, both claudes continue that turn: the notice's
  "two agents work in one conversation". It is meant for a holder you know is stuck or gone, such as a claude left in
  a dead console (§13a). The gate cannot switch the continuation off for that one start: a settings file that sets the
  switch outranks the environment.

### 22f. Logs (hooks.log)

- `[conv-hold] <id8> tab start held: a live claude (pid N, started HH:MM:SS, in <cwd>) runs this conversation; the tab
  waits for Enter, a Start anyway from Telegram or Teams, or that claude's end` (written by the gate itself, in the
  tab's PowerShell).
- `[conv-hold] <id8> tab start released: enter | remote | ended` (`remote`: a GO file, from either connector).
- `[conv-hold] <id8> not woken by the restore wake: a live claude (…) already runs this conversation (its tab stays
  dormant…)`; the wake's own line lists such a tab as skipped, `<id8>(held: a live claude (…))`.
- `[conv-hold] <id8> not woken by Activate All: a live claude (…) already runs this conversation…`.
- Telegram (MESSAGING.md §21.60): `[msg] <id8> conversation hold: notice posted …`, `… a stale HELD file removed (its
  gate process N ended)`, `[nav] remote telegram start-anyway <id8> -> started (gate process N) | not waiting |
  failed`.
- Teams (TEAMS_CHANNEL.md §15.12): `[teams] <id8> conversation hold: notice queued …`, `… a stale HELD file removed (its
  gate process N ended)`, `[teams] conversation hold: the notice <message id> is watched no longer (its hold ended)`,
  `[nav] remote teams start-anyway <id8> -> started (gate process N) | not waiting | failed`.

### 22g. Tests

- **`TestConversationHold`** (tests_spawn_sched.cpp) covers:
  - the id form, the HELD / GO paths and the HELD parser;
  - the presence row rule;
  - a REAL live holder in a scratch presence folder, using the test's own process and creation time; a wrong
    `procStart`, a `bg` row and a missing folder are refused;
  - the holder's words and `ResumedConversationOf`;
  - the gate's text: the placeholders, the quote doubling (`O'Brien`), ASCII, the grace, the GO match;
  - its place in the hosted line: first, and before a preset's key; the line byte-identical without a gate; the worst
    case under 32,767.
- **`TestConversationHoldTelegram`** (tests_messaging_card.cpp): the notice, the button's data and label, the toasts.
- **`tools/conversation-hold-probe/`** RUNS the gate as written, in private pseudo consoles, under PowerShell 7.6.10
  and Windows PowerShell 5.1. The holder is a stand-in `claude.exe` with a real presence row, and every path holds an
  apostrophe. The scenarios: no holder, a reused pid's row, the grace, the notice with its HELD file and log line, the
  holder's end, Enter (and another key that does nothing), and a GO file for another process (ignored) or for the gate
  (consumed). All 46 checks pass.
- **Not tested live:** a built Agentmaster (no build was made). Live checks owed after a build:
  1. Resume, in a dev tab, a conversation a plain-terminal claude runs: the notice appears; Enter starts it; closing the
     plain claude instead starts it by itself.
  2. Restart a tab: no notice (the grace).
  3. A restart with a busy tab whose conversation another claude runs: the `[conv-hold] … not woken by the restore wake`
     line.
  4. Telegram: the notice in the topic; ▶ Start anyway starts the tab within a second.
  5. Teams: the notice in the session's thread; ▶️ on it starts the tab within a poll.
