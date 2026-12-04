# Pressure points: what Agentmaster and its sessions cost the PC

A 3-hour, read-only watch of production and dev on the owner's PC, 2026-12-03 19:25–22:31 local (UTC+2), asked as
"monitor the performance and disk usage of agentmaster; figure what are the pressure points we need to tackle,
what bloats memory and committed memory". Measured with [`tools/perfwatch`](../../tools/perfwatch/README.md) and
[`tools/leakhunt`](../../tools/leakhunt/README.md); nothing was stopped, and the GUI was paused once for 116 ms
(a PSS snapshot) to take a heap dump.

**The instances:** production 0.8.0.19 (pid 91480, `Q:\agentmaster-layouts\Release`, build `x20261128-1` of
`d2658872f`), 4 windows, **1,193 tabs** (2,384 sessions in the fleet store, 1,191 live), ~11 of them with a
running claude. It had restarted at 19:11 (a failed swap's rollback relaunch). Dev 0.0.1.45 (pid 14192, Debug,
`Debug-B`) with a handful of tabs; the measuring session ran inside dev, so analyze.py's `--exclude-session`
takes its subtree out of dev's numbers. **The PC:** Windows 11 25H2 26200.9974, 64 GB RAM, i9-13900K, up 7 days.

## Ranked

| # | Pressure point | Measured | Owner | Lever |
|---|---|---|---|---|
| 1 | Kernel token leak | 2.15 M Token objects, +3.5/s over the 3 h (≈300 k/day; ~4–5/s in busy stretches), 5.9 GB of kernel pool (+≈0.85 GB/day); process starts stall ~345 ms (25 of 410) | Windows | Install **KB5132057** (build .10075, the fix), then a real Restart |
| 2 | Idle Claude Code sessions | 8 idle claude.exe ≈ 7.2 GB commit; ~0.95 GB each + ~0.2 GB of MCP servers and shells per session | workflow | Deactivate ▸ Deactivate All Idle Tabs; an automatic park after N idle minutes |
| 3 | Statusline renders | 581 renders/h over the 3 h (~1,000/h in the busy first hour) × 9 processes, 452 ms CPU each ≈ 7 % of a core; ~14 leaked tokens each ≈ 2.3/s (≈65 % of #1's rate) | your settings | a native statusline, or one that reads only the transcript tail written since its last run |
| 4 | Per-tab XAML in the GUI | 1.8 GB commit (1,830–1,860 MiB, flat), 1.62 GB live heap ≈ 1.35 MB per tab; menus + tooltips ≈ 245 KB per tab | Agentmaster | build the tab menu on first open, the overlay's rows on first hover, tooltips lazily (≈300–500 MB) |
| 5 | Startup restore freeze | 73 s restore, ~70 s with the UI thread not answering (every window); peak commit 5.07 GB | Agentmaster | lazy per-tab XAML (#4); restore tabs in batches that yield to input |
| 6 | CPU at rest | GUI 25 % of a core over the 3 h (24 % median of 30-s means), ~2,150 file-metadata queries/s; dev's Debug GUI 16 % | Agentmaster | dirty sets and the transcript watcher's index instead of full sweeps |
| 7 | Telegram state rewrites | `state.json` 1.08 MB × 3.7/min + `.prev` (changed in 108 and 95 of 161 minutes); the GUI wrote 241 MB/h over the 3 h (0.36–0.45 GB/h in busy hours) | Agentmaster | per-topic cursors out of the big document (or SQLite), drop long-closed topics |
| 8 | `hooks.log` never rotates | 719 MiB, +3.8 MiB/day; 67 % of new bytes one observer line | Agentmaster | rotate at a size cap |

What is NOT a pressure point: the GUI's commit did not grow, and two heap snapshots 2 h 20 min apart (19:53, 22:13)
differ by +1.5 MB of 1,616 MB, the largest grower +4,367 80-byte blocks (session-id strings): no leak (§4); the fleet store fixed
the 11-20 disk-write problem (SQLite writes ~1 KB per change); the UI is responsive at rest (3 minutes in 3 hours
had any input wait ≥ 100 ms, each ~130–140 ms); GPU memory (Agentmaster under 54 MB; the 4060 Ti 2.6 of 16 GB);
the voice worker (on demand: each Telegram voice note loads its 5.3 GB for 10 idle minutes, as designed); the
`backups/` folder (187 MB, 12 snapshots kept).

## Progress

Worked through one item at a time from 2026-12-04, each by the owner's pick among a recommended way and its
alternatives.

- **1, the token leak — worked around 2026-12-04.** `ForegroundLockTimeout` = 0 in `HKCU\Control Panel\Desktop` and
  live (`SPI_SETFOREGROUNDLOCKTIMEOUT`, sent from a foreground window: from the background it fails with error 87).
  Measured again: an MSYS fork + exec leaks −0.03 tokens per run (was +4.0), a statusline render +1.3 (was +14.2).
  The 5.9 GB already leaked stays until a real Restart; KB5132057 is still the fix, after which the setting can go
  back to its default (2147483647, focus-stealing protection on).
- **2, idle sessions — implemented 2026-12-04; in production since 0.8.0.20 (the purged build `x20261204-1`), not
  exercised live (off: production's `lowRamParkBelowMb` is unset):** the low-RAM park (AGENT_MANAGER.md *The low-RAM
  park*): while free RAM is under `lowRamParkBelowMb` (off by default), the tab quiet the longest — at least
  `lowRamParkIdleHours`, 24 by default, since it went idle or since the owner's last visit or prompt — is parked, one
  per minute across all windows.
- **3, the statusline — done 2026-12-04** (`~/.claude` commit `8f928089`): `~/.claude/scripts/statusline.exe`, a
  byte-identical Rust port of `statusline.sh` (source `~/.claude/src/statusline-rs`; its golden test ran both on 460
  cases, 100 real transcripts among them, every byte identical), is what settings.json's statusLine command runs now.
  Per render, measured in a Job object on a 13.4 MB transcript: 603 ms wall / 276 ms CPU / 9 processes before,
  106 ms / 91 ms / 3 after; most of what is left is the Git Bash Claude Code starts around the command (~65 ms of CPU
  with this PC's `BASH_ENV`). `statusline.sh` stays the specification and the fallback.
- **4, per-tab XAML — stages 1–3 done 2026-12-04, in production since 0.8.0.20 (0.8.0.21 for the fix below); stage 4
  designed** (the owner's pick: "All + dormant tabs without a terminal"). Measured on 0.8.0.21 with perfwatch, 15 minutes
  at rest from 5 minutes after the start (13:21–13:36), against 12-03's 21:00–21:15 with the same analyzer: the GUI's commit
  0.89 GB (879–911 MB) against 1.83 GB, with 1,196 tabs against 1,193 (it grows as tabs are shown: a badge and a menu
  each); handles 2,663 against 2,752. Not moved: the restore's transient peak, 4.88 GB against 5.07 — what stage 4 is for.
  - stage 1 `c588416a2`: a connection builds its client's environment when it launches it (no copy per dormant tab;
    the API keys no longer sit in the heap ~1,200 times);
  - stage 2 `5f2fac25a`: a tab's link badge is made the first time the tab is shown (`_deferredOverlays`), not at its
    bind — one badge at start instead of ~1,200. ⚠ In 0.8.0.20 it looped: the reconcile tick's skip and the adoption's
    fast path still read "a badge exists" (`_claudeOverlays`) as "the session is set up", so every live session in a tab
    nobody had shown was bound again on every tick (9,775 `[bind-try]` lines a minute, every window `[ui-stall]` for
    minutes, the sliced restore starved). Fixed in `9f04969ff` (0.8.0.21): a badge deferred for THE BOUND tab counts as
    in place; 0.8.0.21 logs one `[bind-try]` per new session (per window), none on the ticks;
  - stage 3 `c82f9875d`: a tab's right-click menu is built at its first open (`Tab::EnsureContextMenu`), not with the
    tab — ~70 lines, 45 ToolTips and ~50 member items per tab gone for menus never opened;
  - stage 4: [DORMANT_TABS.md](DORMANT_TABS.md) — a dormant tab holding no terminal control; the seams it must change
    (the liveness sweep's "pane gone" arm first of all), behind a setting, to be built and checked on dev.
- **5, the restore freeze — done 2026-12-04; in production since 0.8.0.20, measured on 0.8.0.21** (the owner's pick:
  "Restore in slices that yield"): the focused tab first, the rest in ~40 ms slices with a low-priority yield between
  them, each waiting tab a `Pending` held ref so no save or close mid-restore loses it ([PERSISTENCE.md §20](PERSISTENCE.md)).
  Measured on 0.8.0.21's start (13:16:04): the four windows' 7 / 47 / 182 / 960 tabs back in 2.3 / 12.9 / 30.5 / 66.2 s
  (the 960 in 511 slices), all done 68 s after the launch; the `[ui-latency]` minutes over it: 3.4 s of input waits in
  all, the longest 1,386 ms at the process's start and 523 ms after, then 0.8 s (the longest 191 ms) — against 12-03's
  73-s restore with the UI ~70 s unresponsive. On 0.8.0.20 the same restore starved: the bind loop under item 4 (stage
  2) kept the UI thread busy and the Low-priority slices stopped at 13:00:38.
- **6, CPU at rest — done 2026-12-04; in production since 0.8.0.20, measured on 0.8.0.21** (the owner's pick: "Cache
  paths, work only on change"). perfwatch, the same two 15-minute windows as item 4: the GUI 13.9 % of a core against
  26.0 % (12-03's whole watch: 22.0–29.1 % in every 10 minutes), its file-metadata ("other") operations 474 a second
  against 2,125 (2,116–2,231), its writes 1.4 MB an hour against 194 (item 7's share); its four busiest threads 4.7 /
  2.8 / 2.1 / 1.8 % against 11.2 / 5.9 / 5.0 / 2.1 % (the first is the UI thread, `[ui-latency]`'s 30572; the others
  are not named without the build's PDBs). Reads, 2.6 GB an hour, follow what the sessions do (12-03: 27 MB to 9.7 GB
  an hour). The watcher's first audits found nothing to correct (an audit logs only corrections).
  Measured first: of production's 1,194 tabs, 87 had no transcript yet, over 311 project folders, and the scanner's
  once-a-minute cross-check walked all 311 for each of them (≈450 probes/s); in weeks of `scanner.log` (both profiles) it
  never logged a miss.
  - **The process-wide transcript index** (HOOKS.md *Transcript watcher*): the scanner publishes its watcher;
    `ResolveClaudeTranscriptPath` takes the index's Found (an Absent is still confirmed by the walk, so launch decisions
    keep the walk's verdict), the new `LookupClaudeTranscriptPath` trusts its Absent too (the Telegram follow's retries, the
    inferred-folder color scan), and the watcher's ten-minute **audit** (one listing for every session, each disagreement
    confirmed 5 s later, `[watch] audit:` lines) replaced the per-session cross-check. The index lists MAX_PATH-long
    project folders in the extended form.
  - **Shared lean records** (`SessionRegistry::SharedLiveForScan` / `SharedLiveForCards`): each live record keeps one
    immutable lean copy, dropped by any write (`Record::Mut`, the only way to write a record: compiler-enforced, 102 sites
    converted). The scanner's 300-ms pass, the scheduler's held advances, Telegram's topic sync and directory count copy
    only what changed; the scanner's cursor cleanup (~1,200 × ~1,200 id compares a pass) runs only after a session left.
  - **The Telegram follow** stats a topic's transcript only when the watch saw it change (`ProcessTranscriptStamp`; a 30-s
    belt; never while a torn line or a capped read is pending).
  - Checked: `/Zs` of every changed unit; the harness on a Q: copy, 16,968 checks (49 new), the 3 known TaskbarBadge
    failures only; then live on production (above).
- **7, Telegram state rewrites — done 2026-12-04; in production since 0.8.0.20 (the move: 12:58, 839 topics), measured
  on 0.8.0.21: 18 KB a minute at rest (16 commits of ~1 page in 4 minutes, ~0.02 GB a day), state.json exported once
  per start and then every 30 min** (the owner's pick: "SQLite topic store", kept apart from sessions.db; the checks
  and a rollback's known limit: [MESSAGING.md §21.64](MESSAGING.md)). Sampled first: a save every ~11 s, every one
  progress only (1–2 topics' cursor, last-message time and card hash), each rewriting the whole 1.12 MB. Now
  [MESSAGING.md §21.64](MESSAGING.md): `messaging\telegram\state.db`
  (SQLite, WAL) holds the state document as a head row and one row per topic, and a save writes only the changed rows (one
  transaction; durable for structural changes). The first start moves state.json in (verified row by row); state.json stays
  as the export older builds read (every 30 min while it changes, and at Stop and the app's close); a state.json another
  build wrote since is imported; a damaged store is set aside and made again. ~10 GB a day → ~0.1 GB.
- **8, hooks.log — left as it is** (the owner's pick: "Leave it", with "We will migrate all to the sqlite": the logs are
  to move into SQLite as a project of their own).

## 1. The kernel token leak (Windows; fed by Git Bash)

- **What leaks:** kernel `Token` objects with no handle (2,149,421 objects vs ~2,400 token handles at 22:30),
  pool tags `Toke` 4.4 GB + `SeAt` 0.78 + `SeTd` 0.29 + `SeTl` 0.26 + `SeDt` 0.21 ≈ 5.9–6.0 GB, 7 days after
  boot, growing +3.5 tokens/s over the 3 h (4–5/s in busy stretches) ≈ 0.85 GB of pool a day (paged pool total
  11 GB). The 11-03 and 11-18 audits saw the same tags.
- **Which workload** (`tokleak.py suite`, each row against an idle control window): `cmd.exe` with or without a
  console host 0; one MSYS process 0; bash forking a subshell 0; bash running a native exe **+2.5 per command**;
  bash running an MSYS exe **+4.0**; one Claude Code statusline render **+14**; a Bash tool call running only
  builtins 0. Plain process creation does not leak (1,000 detached `cmd.exe`: no excess).
- **Cause:** a Windows bug: the console host keeps a reference to the client's primary token on
  `NotifyConsoleApplication` when an MSYS2/Cygwin process execs ([microsoft/terminal#20781](https://github.com/microsoft/terminal/issues/20781),
  [git-for-windows/git#6471](https://github.com/git-for-windows/git/issues/6471), [#6499](https://github.com/git-for-windows/git/issues/6499)).
  Microsoft fixed it in **KB5132057** (build .10075; confirmed in both threads). This PC runs .9974 and has the
  11-23 updates (KB5132061, KB5132688, KB5127690), not the fix. `ForegroundLockTimeout` is the default
  (2147483647); setting it to 0 was the interim workaround. Fast Startup is on, so Shut down keeps the tokens:
  only a Restart frees them.
- **Second cost, process creation:** at 2.13 M tokens, 25 of 410 sequential `cmd.exe` starts took ~300–960 ms
  against a 7-ms median (`tokleak.py spawntime`). Every tab launch, hook forwarder, statusline render, Bash tool
  call and git call pays these stalls (#20781 measured 65 ms at 679 k).
- **Who feeds it here:** over the 3 h the two trees started ~1 process/s (prod 0.79, dev 0.24; the machine 3.2;
  2.3 / 5.5 in the busy first 43 min): Claude Code's statusline renders (prod 1,400 processes/h, 2,900/h busy),
  their console hosts (585/h), Bash tool calls (435/h). Agentmaster's own hook forwarders are ~9/h (exec form,
  Windows PowerShell: no MSYS).

## 2. Claude Code sessions (whole tree)

Task Manager's "Agentmaster" row is the whole tree. Production's median: ~25 GB commit; 11 claude.exe at ~0.96 GB
commit each (8 idle = 7.5 GB, 2 busy = 2.1 GB, by claude's own heartbeat), ~0.15–0.27 GB per session of MCP
servers and shells (lazymcp's node ~95 MB, scriptmcp ~63 MB, catalog.exe ~24 MB, three lazymcp.exe ~5 MB, the
pwsh host ~46 MB, OpenConsole ~2.5 MB, conhosts), plus whatever a session runs (a TraderLab job's five joblib
workers took 11.9 GB at 19:55 and drove free RAM to 1.5 GB, when Windows trimmed the GUI's working set from 1.8
to 1.0 GB). Same per-session figures as 11-03 and 11-13: a claude commits ~1 GB whatever its age.

## 3. Statusline renders

`~/.claude/statusline.sh` (already ported from ~45 processes per render to a single jq pass on 11-13) still
starts **9 processes and burns 452 ms of CPU per render** (1.2 s wall) with a 4.7 MB transcript, because each
render re-scans the session's transcript with `tac` + jq through Git Bash (measured: 20 renders in a job object).
At the fleet's 581 renders/h over the 3 h (~1,000/h in the busy first hour) that is ≈7 % of a core (≈13 % busy)
and ≈2.3 leaked tokens/s (until #1's fix). The cost grows with the transcript. Levers: a native binary (no MSYS, no
fork), or remember the scan's byte offset per transcript.

## 4. Agentmaster.exe memory

- **The counters:** commit 1.83–1.86 GB the whole window (flat: no growth), working set 1.84 GB until memory
  pressure trimmed it to ~1.0 GB, peak commit 5.07 GB during the restore, handles ~2,750, threads ~95, GDI 52,
  USER ~96.
- **What the commit is** (`vadmap.py`, no pause): private 1.80 GB = **1.72 GB process-heap segments** + 16 MB of
  heap large blocks + 4.6 MB of thread stacks + 49 MB other (no per-terminal buffer family: dormant tabs
  allocate no text buffer). Mapped 287 MB (183 MB pagefile-backed sections, sessions.db's map 20 MB, fonts) and
  images (NVIDIA's user-mode driver 192 MB of image commit, 25 MB of it writable) are outside the private bytes.
- **What the heap is** (`snapdump` 19:53 → `heapcensus` → `segheap.py`, RtlpHpHeapGlobals RVA 0x1D2F40 for ntdll
  26100.9974): 1,615.6 MB live in 15.6 M blocks; 885 MB in objects with a vftable, 803 MB of them XAML
  (`Windows.UI.Xaml.dll`). Per tab (1,193): ToolTips 124.5 KB (82,611 objects, 145 MB), menus 120.7 KB (85,024
  MenuFlyoutItems, 10,744 submenus, 9,560 separators: 141 MB), XAML event sources 114 KB (1.09 M, 133 MB), panels
  50 KB, icons 45 KB, delegates 31 KB, brushes 21 KB, TextBlocks 20 KB, Buttons 20 KB, the terminal's right-click
  CommandBarFlyouts 16 KB (10,728 AppBarButtons = 9 per TermControl, upstream `TermControl.xaml`). Untyped blocks
  730 MB: mostly pointer structures (32/48/128-byte classes 64–91 % pointers: XAML's own lists and property
  storage), 5,967 × 16 KB DirectWrite scratch (93 MB), ~220 k session-id strings.
- **Where it comes from in code:**
  - `Tab::_Setup()` (every Tab constructor) calls `_CreateContextMenu()`: the whole ~70-item menu per tab, up front,
    with 45 `ToolTipService::SetToolTip(item, box_value(...))` calls in `Tab.cpp` - each a whole ToolTip object
    (the CLAUDE.md gotcha *Per-tab XAML is multiplied by ~700*; the 10-19 hunt saw 71 k items then).
  - `AgentTabOverlay::Initialize` builds `_BuildActionsRow`, `_BuildRestartRow` and `_BuildSummaryPanel` for every
    linked session's tab (1,195 overlays), each control `AgentSetTip`'d: 92,031 / 91,998 / 91,781 instances of
    `AgentSetTip`'s three pointer-handler lambdas ≈ 92 k tipped elements, while only the focused tab of each
    window ever shows its overlay.
  - Every dormant tab keeps a TermControl (1,192 `TermControl`, `ControlCore`, `Terminal`, `ConptyConnection`).
- **The environment, 1,205 times:** `ConptyConnection::Initialize` copies the whole process environment
  (`_initialEnv = til::env::from_current_environment()`, `ConptyConnection.cpp` ~341) for EVERY connection,
  dormant tabs' never-started ones included (1,192 `ConptyConnection` objects; 1,205–1,216 heap copies of each
  variable name measured in the dump): 179 variables, ~30–45 KB each, 35–53 MB in all, and the API-key variables
  sit in the heap 1,205 times (a heap dump carries them). Capturing the block in `Start()` instead keeps one copy
  per started terminal.
- **Levers, by size:** the tab menu built on first open (its `Opening`, like the Filter submenu already is) and
  tooltips attached lazily: ≈245 KB/tab of typed objects (≈290 MB) plus their event sources and internal blocks;
  the overlay's rows built on first hover / first show; the TermControl's two flyouts deferred (upstream code).

## 5. The startup restore

19:11:08 launch → 19:12:21 all four windows restored: the 1,000-tab window's `restore-window-tabs` 49.8 s, then
11.9 s, 2.5 s, 1.0 s, one after another on the one UI thread; `[ui-latency]` logged "did not answer for 10000 ms"
every 10 s from 19:11:20 to 19:12:20 and waits of 4.1 / 3.3 s after. Commit peaked at 5.07 GB (PeakPagefileUsage)
and the first 11 minutes read ~11 GB. Every window is frozen for the whole minute.

## 6. CPU at rest

Production's GUI: 25 % of a core over the 3 hours (`analyze.py`; by thread: UI 10.1 %, Telegram tick 5.8 %, scanner
4.9 %, observer 2.2 %; 30.7 % in a busy 15-s window at 22:17, the UI thread then 140 ms/s); a 15-s stacksnap window at 20:10 split it into
the UI thread 64.5 ms/s (≈40 % of it XAML's frame tick walking the composition tree, `NWDrawMainTree` →
`HWCompTreeNode::UpdateTreeChildren`; our coroutines ≈11 %: `_ReconcileClaudeTabsImpl`, `_ObserverProbeImpl`,
`_SidePanelPeriodicTickImpl`), the Telegram `_tickLoop` 54 ms/s (`_followTranscript` / `ReadTranscriptTail`,
`_syncTopics`, `SnapshotLiveForCards`, `_sweepSteers`, the state save's JSON dump), the `SessionScanner` 31 ms/s
(57 % `SnapshotLiveForScan` copying every live record each 300-ms pass while anything runs, 16 %
`ResolveClaudeTranscriptPath`), the `ProcessObserver` 20 ms/s (57 % the machine-wide process snapshot). The
GUI's "other" I/O counter runs ~2,160 operations/s: `ResolveClaudeTranscriptPathIn`'s `NtQueryAttributesFile`
probes for every session each scanner pass and each Telegram tick. The lanes scale with the tab count (946 on
11-13, 1,193 now). Dev's Debug GUI: ≈18–33 % of a core, mostly its `ProcessObserver` (11-13's finding).

## 7. Disk writes

`messaging\telegram\state.json` 1,127,845 bytes = 835 topics (~1.4 KB each: `recapText`, `promptText`,
`transcriptPath`, `backfillPath`, ids, stamps), rewritten whole 3.7×/min plus `state.json.prev` 0.7×/min
(`_saveStateIfDirty`: structural changes within 2 s, progress within 10 s) ≈ 0.3–0.4 GB/h ≈ 7–10 GB/day; the
GUI's write counter averaged ≈360–450 MB/h. The fleet store is fine: `sessions.db-wal` takes ~1 KB per change,
checkpoints once a minute (11-20: 1.75 GB/h of `sessions.json` rewrites).

## 8. Disk space

Profile 1.09 GB: `hooks.log` 719 MiB (no rotation anywhere: `AppendStateLog` opens, appends and closes per line;
+3.8 MiB/day, 67 % of it the observer's per-claude `[observer]   ours pid=… rostered …` detail block, re-logged on
any change of the fleet's facts or the keepalive), `backups\` 187 MB (12 version snapshots of ~3,000 files, bounded),
`webview2\` 68 MB, `autorunner.log` 63 MB. `~/.claude` ≈ 40 GB is Claude Code's own (transcripts 21.6 GB in 18,464
files, `file-history` 3.8 GB in 116 k files, `debug` 3.2 GB).

## Measure again

```
python -I tools/perfwatch/tokleak.py count        # after KB5132057 + Restart: near the boot baseline, flat
python -I tools/perfwatch/tokleak.py spawntime    # no ~300-ms stalls
python -I tools/perfwatch/sampler.py Q:\perf\watch.jsonl --hours 3.1
python -I tools/perfwatch/analyze.py Q:\perf\watch.jsonl --exclude-session <your claude pid>
python -I tools/perfwatch/vadmap.py <Agentmaster.exe pid>
```
