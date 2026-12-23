# Where the release's CPU goes — the UI thread at fleet scale

Measured 2026-10-03 on the release instance, read-only. No thread of the target was suspended.
This document attributes the "UI thread" row that RENDERING.md §4b left unattributed, and names the
other CPU users of the process.

## 1. Summary

- The release process (`Agentmaster.exe`, pid 160972, 0.6.8.14, layout slot Release-B, started 07:24)
  used **43–60% of one core**. It had 4 windows with 550 tabs (461 + 58 + 28 + 3), 57 initialized
  terminals and 54 `claude.exe` in its process tree.
- The **UI thread** used most of it: **211–614 ms/s** (21–61% of one core) over seven windows.
- Its steady cost is **XAML's 60 Hz frame loop**. Forever storyboards keep the loop running: the
  unsent-draft dots and the cache-warm sparks. Each frame walks the composition tree and ticks every
  running storyboard. Both costs grow with the number of tabs, cards and running animations.
- When sessions are active, two more costs grow with the tab count:
  - Every layout pass raises `LayoutUpdated` to ~1,050 handlers. Each never-initialized terminal has
    one, and each tab header has one.
  - Each tab with bookmark tags re-runs its badge placement after every layout pass. Each run creates
    up to 4 XAML transforms. Releasing each transform costs a linear search in XAML's event manager.
- The engine threads are small: `ProcessObserver` 40–63 ms/s, `SessionScanner` 22–44 ms/s.
- The release held **58 Direct3D devices**. The NVIDIA hang-recovery storms of 09-25 and 10-01 started
  at the 63rd device (RENDERING.md §1). 4 more initialized terminals can start the next one.
- The sessions it hosts are the bigger memory load: the process tree held **42.8 GB** of private
  memory (54 `claude.exe`: 36.6 GB). Machine commit was 179 of 199 GB (90%).

## 2. How it was measured

| Tool | What it gives | Effect on the target |
|---|---|---|
| `tools/threadcensus.cs` | per-thread CPU and wake-ups, grouped by start module; devices; render threads | none (kernel counters only) |
| `tools/stacksnap.cpp` (new) | per-thread CPU over a window; sampled stacks with symbols and inline frames | a microsecond kernel APC per sample |
| Get-Process / Win32_Process deltas | per-process CPU and private memory, the whole process tree | none |
| hooks.log of this run (14,863 lines since 07:24) | stalls, slow tab switches, exceptions | none |

**stacksnap never suspends a thread.** Each sample does three steps:

1. It reads the running thread's registers with `GetThreadContext`. The kernel captures them in a
   special kernel APC, and the thread continues.
2. It copies the used stack (`[RSP, StackBase)`) with one `ReadProcessMemory`.
3. It walks that copy with `StackWalk64` in its own process.

Symbol loads and downloads therefore cost only the sampler's time. `tools/livesample.exe` walks while
the thread is suspended; with a symbol server it froze the release UI for 165 s on 2026-09-27.
stacksnap can use a symbol server safely. Here it used the PDBs in the Release-B layout plus Microsoft's
public symbols, cached in `Q:\tmp\symcache`.

Trade-off: the thread runs between steps 1 and 2 (tens of µs). Some samples have wrong inner frames, or
a walk that stops early. About 30% of the idle window's busy samples ended without reaching the message
pump. Read the percentages as a profile, not as exact values.

## 3. The process, thread by thread

`stacksnap top` and `threadcensus`, 10–20 s windows:

| Thread | CPU (ms/s) | Wake-ups/s | Notes |
|---|---|---|---|
| UI thread (`Agentmaster.exe+0x7E900`, tid 163276) | 211–614 | 254 | all 4 windows share it |
| `ProcessObserver::_worker` | 40–63 | — | full survey every 2 s |
| `SessionScanner::_worker` | 22–44 | — | |
| 57 render threads ("Rendering Output Thread") | 27 total | 82 total | 9 painted in 20 s |
| thread pool (`TppWorkerThread`) | 15–20 total | 90 total | mostly terminals' throttled work (URL patterns, ICU regex) |
| 1,160 NVIDIA threads (`nvwgf2umx.dll`) = 58 devices | 11 total | 3,856 total | 2 of 20 per device poll ~66/s |
| XAML frame thread (`Windows.UI.Xaml.dll+0x6F59C0`) | 2–5 | 64.6 | a continuous 60 Hz loop |

For comparison, the dev instance (1 window, 28 tabs, a Debug build) used 19 ms/s on its UI thread.

## 4. The UI thread

Two profiles, with different load from the sessions. Nobody navigated during either window.

| Share of busy samples | Active window (19:55, 14 s, UI 502 ms/s) | Quiet window (20:03, 180 s, UI 240 ms/s) |
|---|---|---|
| XAML frame tick (`CXcpBrowserHost::OnTick`) | 58% | 60% |
| – composition submit (`SubmitPrimitiveCompositionCommands`) | 18% (~92 ms/s) | 38% (~91 ms/s) |
| – animation tick (`CCoreServices::Tick` → `CTimeManager::Tick`) | 13% | 17% (~42 ms/s) |
| – layout pass, nearly all of it the `LayoutUpdated` raise | 21% (~103 ms/s) | 1.6% (~4 ms/s) |
| Dispatcher-queue callbacks | 21% | 8% |
| – `TabHeaderControl::_PositionTagBadgesNow` | 17% (~84 ms/s) | 1.4% |
| – our periodic lanes (`_ObserverProbeImpl`, `_ReconcileClaudeTabsImpl`, liveness sweep, side panel) | ~3% | ~5% |
| Busy samples | 322 | 2,557 (of 10,329) |

### 4a. The 60 Hz loop and why it never stops

- XAML runs a frame (`CXcpDispatcher::Tick`) on every display refresh while any XAML animation runs.
  The frame thread woke 64.6 times/s for the whole window.
- The dev measurement of commit c77b5fd01 shows the cause: 62 wake-ups/s while one tab's draft dots
  pulsed, 3.2/s after the draft was sent.
- In the release build (no §4c yet), these Forever storyboards run:
  - The draft dots of **51 tab headers**: every open session with a remembered draft, dormant ones
    included (`_UpdatePendingAnimation` starts on the flag only).
  - The draft dots of about **51 side-panel cards**: 45 + 1 + 5 in the three windows whose side panel
    is open. `BuildPendingDots` starts the pulse on `Loaded`. The side panel's card list is a plain
    `StackPanel` in a `ScrollViewer` (`_SidePanelRebuildCards`, TerminalPage.AgentSidePanel.cpp), so all
    cards of the window are loaded: 461 in the big window, scrolled into view or not.
  - The cache-warm sparks of each session at rest within 5 min of its last turn.

### 4b. What one frame costs

- **Composition submit, ~91 ms/s in both windows.** `HWCompTreeNode::UpdateTree` recurses through the
  composition tree. Its time goes to iterating child visual collections (`VisualIterator::MoveNext`,
  `VisualCollection::First`, `get_IsVisible`) and to `CUIElement::IsOffsetIndependentlyAnimating`. The
  cost grows with the number of composition nodes under animated parents. Inferred, not proven: the
  461-card side panel is the largest such collection.
- **Animation tick, ~42 ms/s.** `CStoryboard::ComputeStateImpl` for each running storyboard, plus a
  weak-reference check of each animation target. It grows with the number of running storyboards,
  whether their elements are on screen or not.

### 4c. The `LayoutUpdated` fan-out (active periods)

- After a layout pass, XAML calls every `LayoutUpdated` handler of the thread. Elements outside any
  visual tree are included: the profile shows the dormant terminals' handlers running in the raise.
- ~1,050 handlers are registered:
  - **~493 never-initialized terminals.** `TermControl` subscribes `SwapChainPanel().LayoutUpdated` in
    its constructor (TermControl.cpp:361) and revokes it only after a successful initialization. Each
    call reads `ActualWidth`, `ActualHeight`, `CompositionScaleX` and `CompositionScaleY`, then returns
    because the size is 0. 35% of the raise.
  - **550 tab headers.** `TabHeaderControl` subscribes `HeaderRootGrid().LayoutUpdated` for every
    header (TabHeaderControl.cpp:231). It checks for tags inside the handler. 10% of the raise.
  - XAML's per-handler overhead (`ComPtr` add-ref/release, `GetEventSourceNoRef`): ~40% of the raise.
- In the active window, layout passes ran often enough for the raise to cost ~103 ms/s. Session
  activity (tab-status changes, text updates in some window) drives the passes, not the user.

### 4d. Bookmark-tag badge placement (active periods)

- Each tagged header (7 open tabs) queues `_PositionTagBadgesNow` on every `LayoutUpdated`, loaded or not.
- One run calls `TransformToVisual` up to 4 times (TabHeaderControl.cpp:791, 819, 860, 891).
- Releasing each returned transform runs `CDependencyObject::~CDependencyObject` →
  `CEventManager::RemoveObject` → `xpairlist::RemoveByKey`, a linear search with `AreEqual` per entry.
  The list holds every object with an event registration, which is thousands at this tab count.
- That search was 16.5% of all busy UI samples in the active window.

### 4e. User-visible effect (hooks.log, 07:24–20:10)

- 22 `[tab-switch-settle]` lines: after a tab switch, the UI thread was idle again only after
  0.75–3.4 s, typically ~1 s.
- 4 `[tab-switch-slow]` lines: 260–401 ms, mostly in the content swap.
- One `[ui-stall]` of ~35 s at 11:12, when a dormant tab ("idleon", 26ee0fca) was focused. Its terminal
  got its GPU device 32 s later. No NVIDIA event at that time. No sample covers it; the cause is unknown.
- No `[exc]` or `[wil]` line in the whole run.

## 5. The engine threads

| Thread | Busy-sample share | What it does |
|---|---|---|
| `ProcessObserver` (~49 ms/s in a 120 s window) | `SnapshotProcesses` 42% | a machine-wide process snapshot every 2 s (1,343 processes on this machine) |
| | `_LineDerivedLastActivity` 20% | transcript tail reads |
| | `SessionRegistry::Snapshot` 8% | a FULL copy of all 1,520 records with their queues, every survey, only to collect managed Codex tab tokens (ProcessObserver.cpp:1161) |
| `SessionScanner` (~34 ms/s) | `SessionRegistry::SnapshotLive` 57% | a deep copy of every live session (~550, with queued prompts) on each pass (SessionScanner.cpp:680) |
| | `_reconcileSession` 41% | transcript deltas (`_readDelta` 29%) |

The UI lanes also copy sessions: the liveness sweep calls `SessionRegistry::Get` (a full `SessionInfo`
copy) for each tab on each tick. The `top` snapshot caught the UI thread inside that copy.

## 6. GPU devices

- 1,160 NVIDIA threads ÷ 20 = 58 devices: 57 initialized terminals + XAML's own.
- The storms of 09-25 and 10-01 began at the 63rd device. The previous instance had one on 10-02
  22:00–23:59 (524 `nvlddmkm` Event 153) and more events at 07:19 today, five minutes before this
  instance started.
- Each first visit of a dormant tab, and each new tab, adds a device. §4c releases a hidden terminal's
  device after 60 s hidden; it is built for dev (c77b5fd01), not for the release.

## 7. The hosted sessions and the machine

| Part of the release's process tree (344 processes, 22 s) | CPU (% of one core) | Private memory |
|---|---|---|
| 54 `claude.exe` | 60 | 36.6 GB |
| `Agentmaster.exe` | 52 | 2.4 GB |
| 57 `pwsh` + 57 `OpenConsole` + 56 `conhost` | 0.3 | 2.2 GB |
| 54 `catalog` + 48 `lazymcp` MCP servers | 0 | 1.0 GB |
| a user job (`NumSharp.DotNetRunScript`) | 93 | 0.3 GB |
| **Total** | 205 | **42.8 GB** |

- Machine: 32 logical CPUs at 26% total, run queue 0.7. CPU is not saturated.
- Memory: 8.9 GB free of 63.7 GB; commit 179 of 199 GB (90%). The 11,632 pages/s were file reads
  (0 pages/s written), not paging pressure.

## 8. Fix directions

Ranked by measured cost addressed. Item 1 is done; each of the others needs a build. §10 measures the
release after item 1 and sets the order for the rest.

1. **Ship §4c to the release.** Done: release 0.6.8.15 (2026-10-03). It stops off-screen header
   pulses, shows still dots for dormant tabs (headers, side panel, board), stops hidden terminals from
   painting, and releases a hidden terminal's device after 60 s. It removed the device-limit risk (§6).
   It did not stop the 60 Hz loop (§10).
2. **Virtualize the side panel's card list.** Use an `ItemsRepeater` with a `StackLayout`, or a
   `ListView`. Or start a card's pulse only while the card is in the scroll viewport
   (`EffectiveViewportChanged`). Today all 461 cards of the big window are live, and every card with a
   draft pulses.
3. **Subscribe to `LayoutUpdated` only where it can matter.**
   - `TermControl` (TermControl.cpp:361): subscribe on `Loaded` and revoke on `Unloaded`. A control
     outside a visual tree has no size, so it cannot initialize anyway. The §4c `Loaded` / `Unloaded`
     handlers are the place. Done in code, not built yet (§10a #3: `_UpdateLayoutInitHook`, §10d).
   - `TabHeaderControl` (TabHeaderControl.cpp:231): subscribe only while the header has tags and is
     loaded. Done in code, not built yet (§10a #2: `_UpdateBadgeLayoutHook`).
4. **Badge placement without transforms per pass** (TabHeaderControl.cpp:765). Gate on cheap reads first
   (tab index, strip scroll offset, `ActualOffset`), and call `TransformToVisual` only on a real change.
   Done in code, not built yet (§10a #2: `_BadgePlacementSignature`).
5. **Ambient animations on the Composition API.** Run the pulse and the sparks as composition key-frame
   animations (`ElementCompositionPreview::GetElementVisual`, `IterationBehavior::Forever`) instead of
   XAML storyboards. Composition animations run in the compositor, so XAML's UI-thread loop can stop.
   Verify on dev first: the frame-thread wake rate must drop to ~3/s while a pulse runs.
6. **Engine copies.** Replace the observer's full `Snapshot()` (ProcessObserver.cpp:1161) with a query
   for managed Codex tokens. Give the scanner (SessionScanner.cpp:680) and the liveness sweep a lean
   projection without queues and prompt texts.
7. **The process survey.** `SnapshotProcesses` enumerates all 1,343 processes every 2 s. A longer
   full-survey interval when the roster and the correlated pids did not change would cut most of it.

## 9. How to measure again

```bash
# Build (Git Bash needs the absolute path of the .bat)
cmd //c "K:\\source\\Agentmaster\\tools\\_build_stacksnap.bat"
# Optional OS symbols: copy dbghelp.dll + symsrv.dll from
# "C:\Program Files (x86)\Windows Kits\10\Debuggers\x64" beside stacksnap.exe, then:
export STACKSNAP_SYMSRV='srv*Q:\tmp\symcache*https://msdl.microsoft.com/download/symbols'
# Per-thread CPU + one stack per busy thread (read-only, nothing suspended)
stacksnap.exe top <pid> 10
# Profile threads: the UI thread is the one whose start is Agentmaster!wWinMainCRTStartup in `top`
stacksnap.exe sample <pid> 180 3 <uiTid>        # writes stacksnap_<pid>_<tid>.folded
# Frame-loop rate, devices, render threads
dotnet run tools/threadcensus.cs -- <pid> 20
```

Checks after the fixes:
- XAML frame thread at ~3 wake-ups/s when nothing visible animates.
- `CEventManager::RemoveObject` and `TermControl::_InitializeTerminal` absent from the UI profile.
- NVIDIA threads ÷ 20 ≈ windows + tabs viewed in the last 60 s + 1.

## 10. After §4c: release 0.6.8.15, measured again on 2026-10-04

Release 0.6.8.15 has the RENDERING.md §4c work. It runs from layout slot A as pid 222804, started
2026-10-03 23:13. Its hooks.log has `[render] hidden tabs (settings.json): pause ON, GPU release after
60 s hidden`. The fleet has the same size as in §1: 4 windows, 555 tabs (466 + 58 + 28 + 3), 52
remembered drafts, and the side panel open in 3 windows. Measured 09:08–09:12 with the §2 tools,
read-only: `threadcensus` 20 s, `stacksnap top` 10 s, and `stacksnap sample` 60 s on the UI, scanner
and observer threads. The user worked in the release during the sample.

| Item | 0.6.8.14 (§1–§6) | 0.6.8.15 |
|---|---|---|
| Threads | 1,303 | 137 |
| Initialized terminals | 57 (9 painted in 20 s) | 18 (0 painted in 20 s) |
| D3D11 devices (NVIDIA threads ÷ 20) | 58 | 4 |
| Process CPU | 43–60% of one core | 42% |
| UI thread | 211–614 ms/s | 286–374 ms/s |
| XAML frame thread | 64.6 wake-ups/s | 65.1 wake-ups/s |
| `ProcessObserver` / `SessionScanner` | 40–63 / 22–44 ms/s | 38–41 / 31–44 ms/s |

§4c removed the device risk. It did not stop the 60 Hz loop, so the UI thread did not get cheaper.

UI thread, 60 s sample (374 ms/s, 605 busy samples of 2,011):

| Share of busy samples | Value |
|---|---|
| XAML frame tick (`CXcpBrowserHost::OnTick`) | 49% (~185 ms/s) |
| – composition submit, the tree walk | 46% (~174 ms/s): ~2.7 ms per frame |
| – animation tick (`CTimeManager::Tick`) | 2.5% (~9 ms/s) |
| Walk samples that the sampler could not follow to the frame tick (`UpdateTreeChildren`, `get_Children` → `AllocateItemForPeer`, `VisualIterator`) | 21% (~78 ms/s) more |
| `LayoutUpdated` raise / `_PositionTagBadgesNow` | 0.2% / 0.5% (no session churn in this window) |
| Our lanes (`_ReconcileClaudeTabsImpl`, liveness sweep, observer probe, cache-warm scan, pending scan) | ~6% (~23 ms/s); registry copies are ~15 ms/s of it |

What this shows:
- The frame loop is 50–70% of the UI thread's busy time (~185–260 ms/s).
- A few storyboards are enough to keep the loop at 60 Hz. The animation tick fell from ~42 to ~9 ms/s,
  but each frame still walks the composition tree for ~2.7 ms. The cost of the loop depends on the size
  of the tree, not on the number of animations.
- §4c leaves these Forever storyboards running:
  - the draft dots of a STARTED (or external) session: on its header when the strip has realized the
    header, and on its side-panel card (all cards are loaded, so an off-screen card pulses too);
  - the spark crown of each realized header within 5 min of its session's last turn.
- The costs of session churn (the `LayoutUpdated` raise and the badge placement, sections 4c and 4d
  above) did not show in this window. They stay as found.
- Tab switches: 1 `[tab-switch-settle]` (905 ms) in 47 tab focuses after startup.
- Open: a frame costs ~2.7 ms here against ~1.4 ms in 0.6.8.14 (§4b), with the same fleet. The cause is
  not known. One candidate: 0.6.8.15's side-panel summary lists the whole conversation.

### 10a. The order for the rest: win × ease

| # | Fix (§8 item) | Win | Ease |
|---|---|---|---|
| 1 | Pulses and sparks on the Composition API (item 5) | ~185–260 ms/s, while any indicator animates | Medium: the two storyboards in `TabHeaderControl.cpp` and `BuildPendingDots`; the §4c gates stay |
| 2 | Header `LayoutUpdated` only while the header is tagged and loaded (item 3, second half), and a cheap change check before the badge transforms (item 4) | During session churn: up to ~110 ms/s (the 0.6.8.14 active window in §4) | Easy: Agentmaster code in `TabHeaderControl.cpp` only |
| 3 | `TermControl` `LayoutUpdated` only while loaded (item 3, first half) | During session churn: up to ~55 ms/s | Small, but upstream code on the terminal-start path |
| 4 | Lean registry copies (item 6) | ~15 ms/s on the UI thread, ~17 ms/s on the scanner, ~4 ms/s on the observer | Easy for the observer (a managed-Codex token query); medium for a copy without the prompt queue (the scanner keeps only Sent, unechoed prompts for the lost-send verdict) |
| 5 | A longer survey interval while nothing changes (item 7) | ~10–15 ms/s on the observer thread | Easy code, but a `claude` typed in a `+` tab is found later than the 2 s of today: a product decision |
| 6 | Virtualize the side panel (item 2) | After #1: only the frames that still run | Hard: an `ItemsRepeater` and an element factory in a 2,200-line file |

Notes:
- **#1, check it before you build:** switch off Windows "Animation effects" for 5 minutes. The §4c
  gates then show still dots and a still crown: each header at its next decision, each side-panel card
  at its next rebuild. Then run `threadcensus`. If the frame thread drops to ~3 wake-ups/s and the UI
  thread loses ~200 ms/s, #1 will work. If the frame thread stays at ~65/s, something else keeps the
  loop running, and #1 alone will not help.
- **#1, two traps:** start a composition animation only on an element that animates. A hand-out visual
  (`ElementCompositionPreview::GetElementVisual`) gives the element its own composition node, and each
  frame walks the nodes. Check on dev that a stopped pulse returns to the correct base opacity: set the
  visual's opacity after `StopAnimation`, and compare the still dots and crown with today's.
- **#3:** also try the start from the `Loaded` handler. Otherwise a layout pass that ran before `Loaded`
  leaves the terminal blank until the next pass. Build it alone, so that a blank-tab regression points
  at it.
- **#6:** first measure how much of the walk the side panel causes: collapse the side panel of the big
  window for one minute and sample again.
- Builds: (1) #1 + #2 + the observer part of #4; (2) #3 alone; (3) the rest of #4. #5 needs a decision.
  Do #6 only if the frame walk still shows after #1.

### 10b. #2 in the code (2026-10-04, not built yet)

All in `TabHeaderControl.cpp` / `.h`; no other file changed:
- **The hook.** The constructor no longer subscribes `HeaderRootGrid().LayoutUpdated`.
  `_UpdateBadgeLayoutHook` holds that subscription (a revoker) only while the header has tags AND is in
  the live tree. It runs from `Loaded`, `Unloaded` and `_UpdateTagBadges` (the first tag arms, the last
  one disarms). A strip with 7 tagged tabs now runs 7 header handlers per layout pass, not ~550.
- **The live tree is `IsLoaded()`, not the event** (corrected with #3, §10d). XAML can raise a STALE
  `Unloaded` after the next `Loaded` when an element is re-parented within one tick; a tab move removes
  and re-inserts its `TabViewItem`. The first version trusted the event and could drop the hook of a
  header that was still on screen. Now the method reads `IsLoaded()` and returns whether the hook is
  armed. When it is still armed after an `Unloaded`, that `Unloaded` was stale: the handler schedules a
  full placement at once, which reopens the popup that the handler's close just hid.
- **The gate.** `_PositionTagBadges(fromLayoutPass)`: the hook passes true. It then compares
  `_BadgePlacementSignature()` with `_badgePlacedSignature`, which `_PositionTagBadgesNow` records after
  each completed placement (after its popup open or close). When they match, nothing is scheduled. The
  signature holds plain property reads only: whether the title gives the x, the popup's open state, the
  open gate (IsLoaded + XamlRoot), the badge row's width, the header's height, and the `ActualOffset` of
  every element from the title (or the header grid) up to the root. Where the walk meets the first
  `TabViewItem` it adds its height; where it meets the first `ScrollViewer`, its scroll offsets and
  width. No `TransformToVisual`.
- **Unchanged.** Every other trigger (`SizeChanged` of the header or its tab, the strip's
  `ViewChanged`, `Loaded`, a tag change) skips the gate and schedules the full placement, as before.
  The placement itself is the same code.
- **The limit.** A change that moves no `ActualOffset`, size or scroll offset (an ancestor's
  `RenderTransform` alone) is not seen by a layout pass. Nothing in the tab strip does that, and the next
  explicit trigger re-places the badges.
- **Check after the build.** Tag a tab, then reorder, scroll and resize the strip, and rename the tab:
  the ribbons must follow every time. In a stacksnap profile during session churn,
  `_PositionTagBadgesNow` and `CEventManager::RemoveObject` must be gone or near zero.

### 10c. #1 in the code (2026-10-04, not built yet)

Every looping indicator now runs on the Composition API. No XAML storyboard runs forever any more, so
XAML's frame loop can stop while a pulse or a crown is on screen.

- **New:** `AgentAmbientAnimation.h` / `.cpp` (the `.cpp` added to `TerminalAppLib.vcxproj`).
  - `AgentOpacityLoop`: one XAML element's `Opacity`, run through `UIElement::StartAnimation` (Target
    "Opacity"). The loop is linear, repeats forever, and begins and ends on the element's still value.
  - `AgentDotsPulse`: the three staggered dot loops of a draft cluster.
  - `AgentEmberSparks`: the crown's three embers as composition ellipse visuals of our own, attached to
    the sparks canvas with `ElementCompositionPreview::SetElementChildVisual`.
  - The header only declares; the `.cpp` is the one translation unit that includes the 1.1 MB
    `winrt/Windows.UI.Composition.h`.
  - Added 2026-11-05 (NOT BUILT yet; SESSIONS.md §9.1, SIDE_PANEL.md §2h): `AgentSweepBar`, the AI search strip's
    sweeping light — a gradient sprite in a clipped container of our own on a 2 DIP host, its `Offset.X` an expression
    of a 0 → 1 loop and the host's width (a property-set scalar the owner writes from the host's `SizeChanged`, so no
    hand-out visual and no extra composition node) — and `AgentWorkingIndicator`, that light plus an `AgentOpacityLoop`
    breath of the strip's dot behind one change-gated switch (the breath only while the dot is visible).
- **Changed:**
  - `TabHeaderControl.cpp` / `.h`: the two storyboards became `_pendingDotsPulse`, `_cacheWarmGlow` and
    `_cacheWarmEmbers`. The RENDERING.md §4c gates and the change gates are unchanged. The embers copy
    `AgentCacheWarmBrush`'s color through the `TabStatus` subscription (`_SyncCacheWarmEmberColor`).
  - `TabHeaderControl.xaml`: the three spark ellipses are gone; the canvas only hosts the embers.
  - `AgentManagerContent.Internal.h` `BuildPendingDots` (board and side-panel cards): the same
    `AgentDotsPulse`, started on `Loaded` and stopped on `Unloaded`. The two empty `catch (...)` blocks
    now log (Rule #18).
- **The look is the same.**
  - Dots: 1.0 → 0.3 → 1.0 per 1 s, 160 ms apart. The storyboard ran 0.3 → 1.0 → 0.3, the same wave half
    a cycle later.
  - Glow: 0.45 → 0.62 → 0.28 → 0.45 per 2.8 s, the storyboard's 0.28 ↔ 0.62 breath around the still
    0.45.
  - Embers: the same places, sizes, +1.4 → −1.6 DIP rise, 1150 ms cycle and 0 / 380 / 760 ms stagger.
- **Why these two paths** (read in the WinUI source, the lifted system XAML):
  - `Opacity` through `UIElement::StartAnimation`: `PropertySetListener::ShouldTrackFacadeProperty`
    excludes `Opacity`, so XAML gets no per-frame callback. `HasWUCOpacityAnimation` stops
    `hwwalk.cpp` from culling an element whose static `Opacity` is 0.
  - A hand-out visual (`GetElementVisual`) would be culled at `Opacity` 0. XAML also writes
    `UIElement.Opacity` into it whenever that property changes, and a direct set cancels a running
    composition animation.
  - Motion is never on a XAML element. A `Translation` animation makes XAML dirty the element on every
    frame (`NotifyVector3PropertyChanged` → `NWSetTransformDirty`), for hit-testing.
  - `UIElement::StopAnimation` applies `SetToFinalValue`, then XAML writes the stopped value back into
    the property. Because every loop ends on the still value, a stopped pulse shows exactly the still
    dots, and the write-back changes nothing.
- **Limits:**
  - The embers are composition visuals: no XAML high-contrast opacity override, and positions that
    are not rounded to pixels, at a 2.4 DIP size.
  - The compositor (DWM) still works on every frame while something animates. That cost is off our UI
    thread.
- **Check after the build:**
  - With a draft in a started tab, or a warm crown on screen, XAML's frame thread
    (`Windows.UI.Xaml.dll+0x6F59C0` in `threadcensus`) wakes ~3 times/s, not ~65.
  - In a stacksnap profile, `SubmitPrimitiveCompositionCommands` and `CTimeManager::Tick` drop to near
    zero.
  - The dots pulse in the header and in the side panel. Still dots and the still crown look as before.
  - The embers follow the tab's color, also after a tab-color change.
  - No `[exc]` line with "pending-dots pulse", "cache-warm crown" or "ember color".

### 10d. #3 in the code (2026-10-04, not built yet)

All in `TermControl.cpp` / `.h` (upstream code, marked Agentmaster), plus the #2 correction in §10b:
- **The hook.** The constructor no longer subscribes `SwapChainPanel().LayoutUpdated`, the hook that
  starts a terminal on its first non-zero layout. `_UpdateLayoutInitHook` holds it only while the
  terminal has not started, the control is in the live tree (`IsLoaded()`), the control is not closing,
  and the control is not detached. The §4c `Loaded` and `Unloaded` handlers call it, after
  `_UpdateRenderingSuspension`. A restored tab that nobody opens (~537 on the release) now has no handler
  at all; before, each one ran on every layout pass, read its size and returned.
- **The start on `Loaded`.** Whenever the hook is wanted, the method also tries the start at once. The
  layout pass that sizes the panel can run before XAML raises `Loaded` (the §4c code already notes this
  order), and a hook armed after that pass would wait for another pass that may not come.
  ⚠ Not enough: a mouse move can come between that pass and `Loaded`, and the app then crashed (§10k). The
  panel's `SizeChanged` now starts the terminal in that pass.
  `_InitializeTerminal` returns false for a zero size and for a terminal that already started, so the
  attempt is free when it cannot succeed. The hook is armed BEFORE the attempt, so a start that throws
  (logged) is retried by the next layout pass.
- **The reason.** `_layoutInitReason` (Create; Reattach after `_initializeForAttach`) replaces the
  separate Reattach handler that `_initializeForAttach` used to swap in. A torn-out tab's new control
  sets Reattach before its first `Loaded`.
- **Two belts in the handler.** It drops itself on a closing or detached control. `Detach` revokes the
  `Loaded` / `Unloaded` handlers and nulls `_interactivity`, which the start uses, so a hook left armed
  across a `Detach` must never start: before, the always-on hook could do that on a never-started
  control, if a later layout pass gave it a size.
- **Unchanged.** `InitializeWithSize` (Activate Tab / Activate All) still starts a terminal off screen
  and revokes the hook. A stale `Unloaded` keeps the hook, because the method reads `IsLoaded()`.
- **The risk.** This is the path that starts every terminal. A mistake leaves a tab blank, with its
  claude never started. Build it on its own (§10a).
- **Check after the build, on dev:** a new tab; the first visit of a restored tab; Activate Tab and
  Activate All; a split pane; zoom in and out; a tab torn out into a new window and one docked into
  another window (Reattach); Deactivate, then open the tab again; a window restore with several tabs.
  Every terminal must draw and its claude must start. In a stacksnap profile during session churn,
  `TermControl` frames must be gone from the `LayoutUpdated` raise.

### 10e. Measured again, 10:27–10:33: the fixes are not built yet

No binary has #1–#3 yet: the newest layouts (Debug, Release, Release-B) are from 2026-10-03, before
the fix commits. The release (pid 222804) runs the same code as in §10. Same tools, read-only:
`threadcensus` 30 s, `stacksnap sample` 60 s, and a process-tree census (15 s).

| Item | 09:08 (§10) | 10:27 |
|---|---|---|
| UI thread | 286–374 ms/s | 263–264 ms/s |
| XAML frame thread | 65.1 wake-ups/s | 60.9 wake-ups/s |
| Frame tick, plus walk samples outside it | 70% of busy | 80% of busy (~210 ms/s) |
| Animation tick | ~9 ms/s | ~2 ms/s |
| UI work outside the frame loop | — | ~53 ms/s; registry copies are ~15 ms/s of it |
| `SessionScanner` | 31–44 ms/s | 36 ms/s: `SnapshotLive` 79% (~28 ms/s), of it prompt-queue copies ~14 ms/s; the reconcile itself ~3 ms/s |
| `ProcessObserver` | 38–41 ms/s | 38 ms/s: `SnapshotProcesses` 58% (~22 ms/s), full `Snapshot()` 12% (~5 ms/s) |
| Initialized terminals / painted | 18 / 0 in 20 s | 21 / 0 in 30 s |
| Process tree | — | 121 processes, 45% of one core (Agentmaster 38%, 18 `claude.exe` 6%); private 14.1 GB (Agentmaster 1.0 GB, `claude.exe` 11.9 GB, `pwsh` 0.7 GB) |
| Machine commit | — | 137 of 159 GB (86%) |

What this adds to §10:
- An animation tick of ~2 ms/s means one or two indicators ran. They alone kept the loop at 61 frames/s.
- After #1–#3, the UI thread should keep ~50 ms/s: the work outside the frame loop, plus the frames that
  still run for real changes.
- #4 is bigger than §10a says: ~48 ms/s in total (UI ~15, scanner ~28, observer ~5). After #1–#3 it is
  the largest item on the UI thread and on the engine threads. Its parts:
  - `_ReconcileClaudeTabsImpl` copies every live session with its prompt queue every ~2.5 s, in each
    window, and reads only `id`, `tabToken` and `workingDir`.
  - The liveness sweep calls `Get` per tab and reads only `tabToken`.
  - The cache-warm and pending-input sweeps also call `Get` per tab.
  - The scanner's `SnapshotLive` is 79% of its thread; the reconcile it feeds is ~3 ms/s.
  - The observer's full `Snapshot()` only collects the tab tokens of managed Codex sessions.

### 10f. Can XAML's loop run at 30 Hz? No

- System XAML has no frame-rate setting. Its render thread (`CompositorScheduler::RenderThreadFrame`)
  wakes the UI thread for at most one frame per display refresh. In the release it waits in
  `RefreshRateInfo::WaitForRefreshInterval` → `CDXGIOutput::WaitForVBlank` (the `stacksnap top` stack of
  the XAML frame thread). The WinUI source has the same design: `Scheduler::OnImmediateUIThreadFrame`
  (`dxaml/xcp/components/graphics/Scheduler.cpp`) and `RefreshRateInfo` (`dxaml/xcp/core/compositor/`),
  where the interval comes from DirectComposition's frame statistics, that is, from the monitor.
- A 30 Hz timer of our own would cost more than #1: each XAML frame walks the tree (~2.5 ms), so 30
  frames/s is ~75 ms/s on the UI thread. With #1, a running pulse costs the UI thread nothing.
- After #1, the pulses run in the compositor (DWM) at the display rate. An app cannot set DWM's rate
  either. To reduce DWM's work, have fewer indicators move.
- The terminals already draw only on change, with vsync (`Present1(1, 0)` in AtlasEngine), and hidden
  tabs draw nothing (RENDERING.md §4c): 21 terminals drew 0 frames in 30 s.
- A lower refresh rate for the monitor would halve the loop, but for every app on that display.

### 10g. #4 in the code (2026-10-04, the engine part tested, the UI part not built yet)

The periodic paths that copied whole session records now copy only what they read. A whole record carries
every prompt of the queue history (up to 200 per session) and every transcript text. §10e measured these
copies at ~48 ms/s.

- **New in `SessionRegistry`:**

  | Read | What it copies | Caller (before → after) | Measured cost it removes |
  |---|---|---|---|
  | `LiveTabBindings()` | id, working dir and host token of each live session (`SessionTabBinding`) | `_ReconcileClaudeTabsImpl`: `SnapshotLive` → this | ~9 ms/s, UI thread |
  | `GetTabToken(id)` | the host token alone | the liveness sweep: `Get` → this | ~2 ms/s, UI thread |
  | `GetWithoutQueue(id)` | the record without its queue | the cache-warm and inferred-color sweeps: `Get` → this | ~3 ms/s, UI thread (most of it) |
  | `ManagedCodexTabTokens()` | the host tokens of the managed Codex sessions | the observer survey: `Snapshot()` → this | ~5 ms/s, observer |
  | `SnapshotLiveForScan()` | live records with only the OPEN prompts (Pending, Held, Sent-unechoed), and lastAssistantText, recap, pendingInput and pendingPasteRefs empty | the scanner pass: `SnapshotLive` → this | most of ~28 ms/s, scanner |

- **How a lean copy is made.** `ParkedSessionMembers` moves the members the copy must not contain out of
  the stored record, the record is copied, and the guard moves them back, also when the copy throws.
  Moving a `std::vector` or `std::wstring` is noexcept and constant time. So every other member, a member
  added to `SessionInfo` later included, is copied exactly as `Get` copies it, and no field list can fall
  behind. The parking happens under the registry mutex, which every reader takes, so no thread can see the
  parked state.
- **`SnapshotLive` reserves once.** It counts the live records first. Before, each reallocation of the
  result moved every record already copied: ~21% of the scanner thread.
- **The scanner's contract** (comment at the call): it reads the queue only for open prompts
  (`ScanNeedsFreshTail`, the lost-send pre-filter, `ShouldWarnOnBoxNotVisible`), never the four emptied
  texts, and it `Get`s the fresh record before it changes anything, as before.
- **Not changed:** the Manager lens, the side panel and the pending-input sweep keep `SnapshotLive` / `Get`.
  They read the queue or the draft, and the profiles in §10 and §10e did not show them. (The side panel
  moved to its own lean read, `SnapshotLiveForCards`, in §10j.)
- **Checked:** `TestRegistryLeanReads` in the m5 harness (each read's content and order, the open-prompt
  filter, the emptied texts, the scanner predicates answer the same on the lean copy, and the stored
  record is intact after repeated reads). The three changed engine files compile cleanly with the app's
  warning settings (/W4 /WX, the five always-error warnings, /sdl /permissive-). The harness: 5,325
  checks, 3 failures, the known taskbar-badge baseline. The four `TerminalPage.AgentObserver.cpp` call
  sites are not built.
- **Check after the build:** in a stacksnap profile, `SessionRegistry::SnapshotLive` gone from the UI
  thread and from the scanner, `SessionRegistry::Snapshot` gone from the observer, and the scanner thread
  at a few ms/s while sessions sit idle. The tab reconcile, the liveness sweep (archives a dead claude's
  tab), the spark crown, the inferred tab colors and the managed Codex cards behave as before.

### 10h. What else is in the draw loop (2026-10-04)

Read from the 10:27 profile (§10e) and from the XAML source. The system `Windows.UI.Xaml.dll` of this
Windows build has the same functions as the WinUI source quoted here (checked in its public symbols:
`CFrameworkElement::UpdateRequiresCompNodeForRoundedCorners`, `HWCompTreeNodeWinRT::UpdateRoundedCornerClipVisual`,
`HWCompTreeNodeWinRT::UpdateTreeChildren`).

**One frame** (~2.5–2.7 ms; 61 frames/s on the release):

| Part of the frame | Share |
|---|---|
| The composition walk (`SubmitRenderCommandsToCompositor` → `UpdateTree*`) | 93% |
| DirectManipulation container bookkeeping (`InitializeDirectManipulationContainers`) | 3% |
| Layout, nearly all of it the `LayoutUpdated` raise | 1.5% |
| Storyboard tick | 1.3% |
| Render walk, commit | <1% |

**The walk visits every composition node of every window, on every frame.**
`HWCompTreeNode::UpdateTreeChildren` (WinUI `dxaml/xcp/core/hw/hwcompnode.cpp`) recurses through all
children with no dirty check at that level. In the system DLL, each node also walks its composition visual
collections (`get_Children`, `VisualIterator`, `get_IsVisible`). So the cost of a frame is the number of
composition nodes. An element gets a node for one of the `CompositionRequirement` reasons. The one that
our UI triggers in bulk is **rounded corners**: a `FrameworkElement` whose `CornerRadius` is non-zero
**and that has children** gets a node, so that XAML can clip the children
(`CFrameworkElement::UpdateRequiresCompNodeForRoundedCorners`, `framework.cpp`). A rounded element with no
children is drawn with an alpha mask and gets no node.

**Where our nodes come from:**

| Source | Nodes |
|---|---|
| Side-panel cards (`_SidePanelMakeCard`; `_SidePanelCreateCardView` since §10j, the same two shapes): the card `Border` (`CornerRadius(4)`, child: the card body) and the title band (`CornerRadius(3,3,0,0)`, child: the title). All cards are loaded (a `StackPanel`), on screen or not. | 2 per card: ~1,100 for the ~550 cards of the three open side panels. Since §14 (2026-10-20, not built): 0 per card, and only the cards near the viewport exist |
| The side-panel summary: a `Button` (the stock template is rounded and has content) for each ▸ jump — one per prompt of the selected session's current part, after its last /compact — and for each earlier-session separator | tens per window |
| The tab strip: each realized tab's `TabContainer` (rounded top corners and children, WinUI 2.8.4 `TabView.xaml`) and its rounded close button | ~2 per realized tab (the visible ones plus about two viewports on each side) |
| Popups (the 7 tag-badge rows, a tooltip), per-tab overlay badges, `ScrollViewer`s, terminal `SwapChainPanel`s | a few dozen |

Open: a frame cost ~1.4 ms in 0.6.8.14 and ~2.7 ms in 0.6.8.15, and the cause is not known. The cards
were the same (their rounded shapes date from 2a0a2e001, 2026-09-16). The whole-conversation summary of
0.6.8.15 adds rows, but its rows have no node of their own (a plain `Grid`), and its buttons are tens per
window — too few to double the walk alone. The number of realized tabs and which tabs are selected also
differ between the two measurements.

**What makes XAML draw a frame at all:**

| Source | Rate | Note |
|---|---|---|
| A running storyboard (draft dots, spark crown) | every display frame | fix #1 (c751ed257, not built) |
| The unread flash ring (`_OnAgentFlashTick`): it toggles the ring's **Visibility** | every 600 ms in each window with an unread tab | A Visibility change is a layout pass too. 2 unread tabs in the big window during §10e. After #1 this is the steadiest frame source. Fixed in the code (§10i, not built): a composition blink, no XAML change per blink. |
| Side-panel rebuild (`_SidePanelRebuildCards`): Clear, then re-create every card | at most every 500 ms (`kSidePanelRebuildMinGapMs`) while the fleet changes | ~470 cards and ~940 nodes in the big window, rebuilt each time. Fixed in the code (§10j, not built): the list is edited in place, and an update writes only the values that changed. |
| Side-panel timing refresh | every 30 s | a full `Get` per card, and every card's text is set even when it did not change, so every card is measured again. Fixed in the code (§10j, not built): the same in-place update, from the lean card snapshot; only the texts that moved are set. |
| Registry-driven property changes (status dot, pending dots, crown, overlay badge) | on change | change-gated (`_SetTabAgentDot` / `_SetTabPending` / `_SetTabCacheWarm`) |
| Pointer hover, tooltips (1 s watchdog while one is open), scrolling | on input | normal |
| Agent Manager page timers (1 s countdown, 30 s refresh) | only while the page is shown | |

Not in this loop: the terminals draw on their own render threads, only on change and with vsync, and a
hidden tab draws nothing (RENDERING.md §4c; 21 terminals drew 0 frames in 30 s). Nothing here has a frame
rate to lower (§10f).

**Fix candidates:**

| Fix | Win | Ease |
|---|---|---|
| Flash ring by `Opacity` (or a composition opacity loop) instead of `Visibility` | no layout pass every 600 ms; with a composition loop, no frames either | Easy. Done in the code (§10i, not built) |
| Side-panel timing text: set it only when it changed, from a lean read | no re-measure of every card every 30 s | Very easy. Done in the code (§10j, not built) |
| Card and title band: move the rounded corners to a childless background element behind the content | ~2 fewer nodes per card, ~1,100 in all: likely the largest share of every frame | Easy to medium (check the look). Done in the code (§14, 2026-10-20, not built) |
| Summary ▸ jump and separators: no stock rounded `Button` template (a `CornerRadius` 0 style, or a tap handler on the row) | tens of nodes per window | Easy |
| Side panel: update cards in place, or virtualize (#6) | small rebuilds; only on-screen cards hold nodes | Hard. In place: done in the code (§10j). Virtualize: done in the code (§14, 2026-10-20, not built) |

To measure the side panel's share before any build: collapse the big window's side panel for one minute,
and sample again (`stacksnap sample`, §9). The walk's cost should drop by its share of the nodes.

### 10i. The flash ring in the code (2026-10-04, not built yet)

The unread flash ring blinks on the Composition API. Nothing changes a XAML property per blink, so the ring
causes no layout pass and no XAML frame while it flashes. It still blinks 600 ms on and 600 ms off, in
lockstep across tabs, and a tab that starts flashing mid-cycle takes the current phase.

- **Before:** `_OnAgentFlashTick` toggled `_agentFlashPhase` and set `AgentFlashRingVisible` on every
  flashing tab, every 600 ms, in each window with an unread tab. Every flip was a `Visibility` change:
  a layout pass and a XAML frame.
- **Now:**
  - `AgentAmbientAnimation`:
    - `AgentLockstepBlink` runs a composition `ExpressionAnimation` `clock.Opacity` on the ring's
      `Opacity` (`UIElement::StartAnimation`).
    - ONE `CompositionPropertySet` per UI thread is the clock: a key-frame loop of its scalar, 1 for
      600 ms, then 0 for 600 ms. Each edge takes 0.6 ms, under one display frame.
    - The clock is reference-counted. The first ring of a burst restarts it at the "on" half, so the
      first ring shows at once, as the timer's fresh burst did. The last ring stops it.
    - All windows run on one UI thread, so all rings of all windows blink together.
  - `TabHeaderControl::_UpdateFlashRingAnimation` runs the blink while `AgentFlashRingVisible` is set
    and the header is loaded.
    - It is fed by the same `TabStatus` subscription and `Loaded` / `Unloaded` handlers as the pulses.
    - Unlike the pulses, it is NOT gated on Windows' animation effects or on a started tab: the ring is
      an alert, the timer blink ran under every setting, and Mark Unread flashes dormant tabs too.
  - `TerminalPage`:
    - `_SetTabFlashRing(tab, true)` now means "this ring flashes": it is set once when a flash starts and
      cleared when it ends.
    - `_agentFlashPhase` is gone.
    - The 600 ms timer stays for its bookkeeping: it re-asserts each flashing ring (idempotent: an
      unchanged property raises nothing), prunes sessions whose tab went away (the taskbar count), and
      re-publishes the unread census.
  - `AgentCompositorOf` caches the thread's compositor (`AgentAmbientThread`, heap-allocated per thread
    and never freed, like the tip host).
    - Each `GetElementVisual` forces a composition node on its element for life
      (`m_isUsingHandOffVisual`), and the walk visits every node (§10h).
    - Before, every pulsing dots panel and every crown's canvas got one. Without the cache, every header
      that ever flashed would have got one. Now only the thread's first anchor does.
- **Read in the WinUI source** (`FacadeAnimationHelper.cpp`, `FacadeStorage.cpp`, `UIElement.cpp`,
  `xcpcore.cpp`):
  - The facade takes expression animations. It waits for them with a `CompositionBatchTypes_AllAnimations`
    scoped batch, and it starts through `StartAnimationWithIAnimationObject`, which handles expressions.
  - `UIElement::StopAnimation` lets the scoped batch complete, and then
    `PullFacadePropertyValueFromCompositionObject` writes the stopped value into the property. An
    expression has no stop behavior, so that value could be 0. So a blink ends with a STATIC
    `Opacity(1.0)`:
    - `BeforeSetLocalOpacity` sees the explicit animation (`HasExplicitAnimation` = the bookkeeping entry
      exists).
    - `OnSetLocalOpacity` then calls `CancelSingleAnimation`: it stops the animation and unregisters the
      completion handler, so nothing is written back.
    - This holds even when the value is unchanged, and even after an earlier `StopAnimation` whose batch
      had not completed yet.
  - Leaving the live tree does not drop a facade animation. Only the element's destruction does
    (`StopAllFacadeAnimations` in `~CUIElement`). The header still stops on `Unloaded`, so the last
    flashing header to leave the tree stops the clock.
  - The core's active-facade-animation count (`IncrementActiveFacadeAnimationCount`) only signals test
    idle events. It does not keep XAML's frame loop running. This also confirms #1's premise.
- **Lifetime:**
  - A blink holds the clock from `Start()` to `Stop()`. Its destructor releases a clock it still holds,
    for example when a header is destroyed before its `Unloaded` handler runs.
  - On another thread (a page destroyed on a pool thread, see the CLAUDE.md teardown gotcha), the
    release is posted to the UI thread's `DispatcherQueue`, because the clock's composition objects
    belong to that thread.
  - A clock that is never released would keep the compositor animating for no one.
- **Limits:**
  - A system XAML older than the WinUI source would not cancel on an unchanged value. Then a stopped
    ring keeps a collapsed expression until its next start: no wrong pixel, but a node kept.
  - A failed start leaves the ring shown steadily. It is logged (`[exc] tab-header flash-ring blink`).
  - The compositor (DWM) works on every frame while a ring flashes, as for #1. That cost is off our UI
    thread.
- **Check after the build:**
  - Leave a background tab's turn to end, or Mark Unread two tabs in two windows. The rings blink 600 ms
    on / 600 ms off, together, in both windows.
  - A third ring that starts mid-cycle joins the beat at once.
  - Visiting the tab ends its ring at once. A ring scrolled out of the strip and back still blinks in
    phase.
  - With only rings flashing (no pulse, no crown), XAML's frame thread stays at ~3 wake-ups/s, and a
    stacksnap profile shows no layout pass every 600 ms.
  - No `[exc]` line with "flash-ring blink" or "AgentLockstepBlink".

### 10j. The side-panel card list in place (2026-10-04, the engine part tested, the UI part not built yet)

The side panel edits its card list in place (SIDE_PANEL.md §2c). An update no longer clears the list and
builds every card again.

- **Before:**
  - Each update ran `Children().Clear()` and built every card again: at most every 500 ms while sessions
    changed, and once more every 30 s for the timing texts. In the release's biggest window that was ~466
    cards and ~940 composition nodes, each card with its elements, handlers, tooltip and tag strip.
  - The reads of one update:
    - `SnapshotLive()`: every live record whole, with its queue history and transcript texts.
    - Per card, `GetSessionTags`: one session-store stat.
    - Per card, `ResolveSessionColorHex` → `GetDirColor`: the dir-colors lock, one file stat, a copy of
      the whole color map and a linear scan.
  - The 30 s timing pass did a full `Get` per card and set every card's text, changed or not.
  - The hover ring did a full `Get` on each pointer entry and exit, and the selection restyle did one per
    card.
- **Now:**
  - **Only the differences are written.** `_SidePanelRebuildCards` computes one `AgentSidePanelCardModel`
    per card (`SidePanelCardModelFor`). `_SidePanelApplyCardModel` compares it with the model the card
    shows and writes only the values that changed. An optional part (the codex pill, the draft dots, the
    timing text, the band's tag strip) is added or removed only when its presence changes. When one session
    changes its state, the update writes one dot, one label and one border.
  - **A card is built once per session** (`_SidePanelCreateCardView`).
  - **The order changes with the fewest edits** (`PlanKeyedListOps`, `AgentMaster/KeyedListDiff.h`, pure):
    - Removes run first, from the highest index.
    - The cards on the longest increasing subsequence of their target positions stay where they are.
    - Every other card is moved or inserted right before its target successor.
    - That is the minimum: (cards kept − LIS length) moves. A card that jumps to the top, or sinks to the
      bottom, is one `UIElementCollection.Move`.
    - `Move` reorders the panel's item array without taking the card out of the tree, so the card keeps its
      elements, its pulsing dots and its hover state (to confirm after the build, below).
  - **The reads are lean and run once per update:**
    - `SnapshotLiveForCards()` (new): the live records without the queue, lastAssistantText, recap and
      pendingPasteRefs. It keeps pendingInput, which the dots read. It is the §10g parking with
      `LeanCopyKind::Cards`.
    - ONE `LoadDirColorIndex()`: one stat, one copy, a hash map keyed by `NormDirKey`. Every card resolves
      its color through the 3-argument `ResolveSessionColorHex`, which shares one precedence template with
      the 2-argument one.
    - The tags come from a per-card cache. The cache is read again only when `SessionTagsEpoch()` moved: a
      process-wide counter that SessionStore moves after every changed tag write or tag-color write. All
      windows run in one process, so another window's edit moves it too, and the periodic tick (~2.5 s)
      sees it. The tag colors are read once per epoch.
  - **The timing pass is the same update.** It runs after 30 s without one, and sets only the texts that
    moved.
  - **Hover and selection read the card's model** (`AgentSidePanelCardView::model` / `hovered`): no
    registry read per pointer event.
  - **Recovery.** When the panel and its order mirror disagree, or an edit throws midway, the list is reset
    to empty (logged: `[sidepanel] … out of step` or `[exc] _SidePanelRebuildCards`), and the next tick
    fills it from empty.
- **Not changed:** the composition nodes. The loaded cards keep their ~940 nodes (two rounded shapes with
  children per card, §10h), so the walk of every frame costs the same. The next candidates for that walk
  are in §10h: move the rounding to a childless background element, and virtualize (#6).
- **Checked:**
  - `TestKeyedListDiff` (new, `tests/tests_sidepanel.cpp`) replays each plan onto the current order. The
    result must be the target, and the move count must be the minimum (checked against an O(n²) LIS). It
    covers the named shapes, all 120 orders of 5 cards, 3,000 random lists over a 9-key universe, and
    466-card rotations (one move each).
  - `TestRegistryLeanReads`: `SnapshotLiveForCards` gives the live set and order, no queue, no texts, the
    draft kept, and the stored record is intact after repeated reads.
  - `TestSessionTags`: the epoch moves on a changed tag list (add, remove, a batch with the tags key) and
    on a tag-color change. It does not move on a dedup'd or case-variant write, a title or favorite write,
    a batch without the tags key, or an unchanged or refused color.
  - `TestTabColorModes`: the batch resolve gives the same color as the 2-argument resolver in every mode.
  - The harness: 5,393 checks, 3 failures, the known taskbar-badge baseline. The changed engine files and
    the planner compile cleanly with the app's warning settings (/W4 /WX, the five always-error warnings,
    /sdl /permissive-). `TerminalPage.AgentSidePanel.cpp` and `TerminalPage.h` are not built. They pass a
    syntax-only check: `cl /Zs` with the last build's recorded command line (/W3 /WX + the project's five
    always-error warnings) against its PCH, for `TerminalPage.AgentSidePanel.cpp`, `TerminalPage.cpp` and
    `TerminalPage.AgentEngine.cpp`; a negative control (a TU with an undeclared name) fails as it must.
- **Check after the build:**
  - A session that changes state repaints only its card. The list does not flicker.
  - Launch, close, the filter, LOCAL/GLOBAL and the sort order put the cards in the right order.
  - A hovered card keeps its ring while another card moves. A card's draft dots keep pulsing after it
    moves.
  - A tag added in another window shows on this window's card within ~2.5 s.
  - In a stacksnap profile, no `_SidePanelRebuildCards` share proportional to the card count while one
    session works, and no `SessionRegistry::SnapshotLive` or `Get` under the side panel.
  - No `[sidepanel] … out of step` line in hooks.log.

### 10k. #3 crashed the app: a mouse move reached a terminal that had not started (2026-10-05)

Dev and release crashed the same way, 9 minutes apart. Both binaries were the first to include #3
(071031fdf): dev 0.0.1.2 (`Debug-B`, built 16:11) and release 0.6.8.16 (`Release-B`).

- **The crashes.** Both were the same access violation in `Microsoft.Terminal.Control.dll`.
  - **Dev:** 21:26:03, `0xC0000005` reading `0xFA`, in `TextBuffer::GetSize` (`textBuffer.cpp:798`), then
    `0xC000041D` at the same offset. Dumps: `%LOCALAPPDATA%\CrashDumps\Agentmaster.exe.60656.dmp` and
    `Agentmaster.exe(1).60656.dmp`.
  - **Release:** 21:34:48, reading `0xD8`, in `Terminal::GetHyperlinkIdAtViewportPosition` (`GetSize`
    inlined). Dumps: `Agentmaster.exe.46304.dmp` and `(1)`.
  - **The chain, the same in both:** `TermControl::_PointerMovedHandler` → `ControlInteractivity::PointerMoved`
    → `ControlCore::SetHoveredCell` → `_updateHoveredCell` → `Terminal::GetHyperlinkIdAtViewportPosition` →
    `_ConvertToBufferCell` → `_activeBuffer().GetSize()`. `_mainBuffer` was null: `Terminal::Create` had not
    run, because `ControlCore::Initialize` had not run.
  - **When:** each came less than 0.5 s after a fork. Dev logged `[nav] fork-managed-done new=f0ffd249` at
    21:26:03.300; release logged `new=a98649d6` at 21:34:48.458.
- **What the dump shows** (`TermControl` read from the dev dump: `this` from `_PointerMovedHandler`'s spill
  slot, member offsets from its PDB): `_initializedTerminal = 0`, and `_layoutUpdatedRevoker` empty (no
  hook armed). So `Loaded` had never run on this control. Yet the control was laid out and hit-testable,
  since it received the `PointerMoved`.
- **Why, read off the WinUI 3 source** (the lifted system XAML):
  - XAML raises `Loaded` only inside its frame tick: `CCoreServices::NWDrawTree` calls
    `CEventManager::RaiseLoadedEvent` right after the tick's layout pass.
  - XAML also runs layout passes OUTSIDE the tick: every hit test starts with one
    (`CUIElement::BoundsTestEntry`: "TODO: HitTest: Consider leaving layout stale and only updating layout
    during Tick" → `UpdateLayout()`). Our own `UpdateLayout()` calls are more such passes.
  - So the first mouse move processed between a new tab's content swap and the next tick ran a layout pass
    that sized the new terminal and made it hit-testable. That pass started nothing, because #3 starts the
    terminal only after `Loaded`. The same input event then delivered `PointerMoved` to a terminal with no
    text buffer.
  - A fork is a slow handler (~0.2 s in the dev log): mouse moves queue up behind it and are processed
    before the next tick.
  - Upstream's construction-time `LayoutUpdated` hook was immune: `CLayoutManager::UpdateLayout` raises
    `SizeChanged` and `LayoutUpdated` in every pass, hit-test passes included, so the terminal started
    inside the pass that made it hit-testable.
- **Fix** (`TermControl.cpp` / `.h`, `ControlCore.cpp`):
  - **The start, at the first size.** `_SwapChainSizeChanged` starts a terminal that has not started
    (`_StartTerminalInLayoutPass`): the panel's `SizeChanged` fires in the very pass that first sizes it, a
    hit-test pass included. The conditions are the hook's, without `IsLoaded()`: not started, not closing,
    not detached. It performs `_layoutInitReason`, like the hook. `SizeChanged` is raised per element, and
    only for an element whose size changed, so the never-shown restored tabs keep #3's saving: a control
    outside the tree is never laid out.
  - **The start runs inside a layout pass**, as upstream's always did. The connection starts there, and
    `Initialized` is raised there. The renderer starts suspended until `Loaded` reports the control on screen
    (`_UpdateRenderingSuspension`, §4c).
  - **The hook stays as the belt.** `_UpdateLayoutInitHook` (`Loaded`) and its `LayoutUpdated` hook retry
    a start the first pass could not make: one that threw, or a control that re-entered the tree at its old
    size (no `SizeChanged`).
  - **A belt at the crash site.** `ControlCore::_updateHoveredCell` does nothing until `Initialize` has built
    the buffer, like the other `_initializedTerminal`-guarded methods of `ControlCore`. A hover over a
    terminal whose start failed then does nothing.
  - **The input gate** (`TermControl.cpp`, a later commit the same evening). The hover was not the only path.
    Every mouse path through `ControlInteractivity` reads the same missing buffer, and a terminal whose start
    failed stays hit-testable. Examples: a start that threw, or a pane narrower than its padding (the
    pointer `Grid` has a size, the `SwapChainPanel` has none, so `_InitializeTerminal` refuses).
    - **Press:** the first step, `GetHyperlink` → `GetHyperlinkAtBufferPosition`, reads `_activeBuffer()`.
      Every click would crash, not only a Ctrl+click.
    - **Wheel and scroll bar:** the scroll ends in `Terminal::UserScrollViewport` →
      `_activeBuffer().TriggerScroll()`. The scroll bar keeps its XAML `Maximum="1"` until the start resets
      it, so one click on its arrow is enough.
    - So `_PointerPressedHandler`, `_PointerMovedHandler`, `_PointerReleasedHandler`, `_MouseWheelHandler`,
      `OnMouseWheel` (AppHost's GH#979 wheel, which bypasses `_MouseWheelHandler`) and
      `_ScrollbarChangeHandler` forward nothing to `ControlInteractivity` while `_initializedTerminal` is
      false.
    - **What still runs:** a press still takes the focus and the pointer capture. The release still releases
      the capture and stops auto-scroll. The cursor restore and focus-follows-mouse still run.
    - **Not gated:** keys and characters. `Terminal::SendKeyEvent` reads no buffer, `SendCharEvent` checks
      `_mainBuffer` for null, and an unstarted `ConptyConnection::WriteInput` drops the input.
    - Checked like the rest: `cl /Zs` passes, and a negative control (an undeclared name in each of the six
      gate blocks) fails with C2065 at exactly those six lines.
- **Checked without a build:** `TermControl.cpp` and `ControlCore.cpp` pass `cl /Zs` with the last dev
  build's recorded command lines against its PCH (`Q:\tmp\agentmaster-dev-build\Microsoft.Terminal.Control.Lib`).
  Negative controls (an undeclared name in each new block) fail with C2065 at exactly those lines.
- **NOT BUILT.** Check after the build, on dev:
  - Fork a session from a tab's context menu, and keep moving the mouse over the terminal area while the
    new tab opens. Do this 10 times. The app must not crash. The fork's terminal must draw, and its claude
    must start.
  - Also: Open New Session Here, Ctrl+Shift+D, a plain new tab, and the first visit of a restored tab, each
    with the mouse moving over the terminal area.
  - Repeat the §10d check list: Activate Tab, Activate All, a split pane, zoom, tear-out and dock
    (Reattach), Deactivate and reopen, a window restore.
  - In a stacksnap profile, `TermControl` frames must still be absent from the `LayoutUpdated` raise.
  - The input gate, on a started terminal: click, drag a selection, Ctrl+click a link, the wheel, Ctrl+wheel
    zoom, a scroll-bar drag, and a wheel over an INACTIVE window (the GH#979 path). Each must work as before.

## 11. The bookmark-tag surfaces: every store file read on the UI thread (2026-10-10, not built yet)

**The report (release 0.6.8.18, 2026-10-10):** "Tags are really slow, opening tags panel for the first
time takes >5s, then using it also a bit laggy."

This cost is not a per-frame cost like §4. It is a cost per user action: the UI thread did file I/O for
the whole profile each time the Tags panel opened, each time a tag was toggled, and each time the pointer
rested on a tag ribbon.

### 11a. What was measured

All numbers are from the release profile (`~/.agentmaster`), read-only, on 2026-10-10. The benchmark is a
scratch program that links the repository's `SessionStore.cpp` unchanged.

- **The store is not sparse any more.** `session-store\` held **2,181 files** (dev: 420). Every launched
  session gets a `title` record. Only **9** sessions carried a tag, and 52 a favorite. The files are
  small: 90 KB in total, 41 bytes on average.
- **The registry is large.** `sessions.json` held 1,614 records with 7,234 queued prompts and 7.1 million
  characters of prompt text (9.4 MB on disk).

| Operation (2,181 records, warm disk cache) | Before | After |
|---|---|---|
| List the directory (no file opened) | 3.5–4.5 ms | the same |
| One stat per file | 32–41 ms (79 ms once) | not done in the steady state |
| Open + read each file | 80–155 ms | not done in the steady state |
| `LoadAllSessionTags`, the first call of a process | 80–93 ms | ~141 ms, once, off the UI thread |
| `LoadAllSessionTags`, every later call | 80–93 ms | **~5 ms** |
| Titles + favorites + tags (the Sessions page gather) | 258 ms | **15 ms** |

- **The cold case was not measured directly.** The user's ">5 s" corresponds to more than 2.3 ms per open
  for 2,181 opens. My explanation, not measured: an open of a file that is not in the disk cache reads the disk, and
  Defender scans a file that it has not seen since its last signature update. If that is right, "the first
  time" returns after a restart of Windows and after a signature update.
- **A toggle took less than 289 ms end to end.** hooks.log shows two row clicks 289 ms apart (07:33:51.429
  and 07:33:51.718), the user's pointer move included.

### 11b. Why it was slow

1. **`LoadAllSessionStoreFieldIn` opened, read and parsed every record file on every call.** It is the
   body of `LoadAllSessionTags`, `LoadAllStoredSessionTitles` and `LoadAllFavoriteSessions`. The per-session
   reads had a `(size, mtime)` cache since the 70-tab hotspot fix; the whole-directory reads never used it.
   Its header still said that the store is sparse, "so a full `LoadAll*` scan is cheap".
2. **The Tags panel made that call on the UI thread** in `_RebuildTagEditorList`: at every open, and again
   after every toggle, add and delete.
3. **The same function deep-copied the whole registry** (`Snapshot()`) to read one number per session.
   The registry mutex stayed locked for the length of the copy.
4. **The tag hover panel made the same store scan on every hover** (`_ShowTagHoverPanelNow`), plus one full
   `Get` (the record with its whole prompt queue) per carrier.
5. **A toggle repainted every other tag surface before the panel's own list**, hidden or not:
   - the Sessions page: `_RenderSessionsTable` rebuilt every row of the table (each row builds its context
     menu eagerly), once the page had ever been built, also while it was hidden;
   - the Manager: `RefreshNow`, a full board + tree + plan rebuild while the page is on screen; while it
     is hidden, still a deep copy of every live session for the keep-awake check (While-running mode).
6. **Smaller repeated reads:** `LoadAllTagColors` and `LoadKnownTags` opened and parsed their file on every
   call (each tagged tab's badge re-assert, every board rebuild, every Sessions render). The board read
   `GetSessionTags` for every card on every rebuild (a stat and a record copy per card, up to 4 rebuilds
   per second while the Manager is on screen). A single-field read copied the whole record first, a
   stored draft included.

### 11c. The fixes

- **The scan cache** (`SessionStore.cpp`, `VisitStoreDir`). A whole-directory read lists the directory
  once (`FindFirstFileExW`, basic info, large fetch) and takes each record from the record cache when the
  listing's `(size, mtime)` equals the cached stamp. Only a new or changed record is opened.
  - The listing's stamp is only compared, never stored. Every cached stamp comes from a per-file stat. So
    a file system that reported different stamps through the two calls would cost one stat per record,
    never a re-parse loop. On NTFS they agree: 2,601 existing records and 1,200 fresh atomic writes
    compared equal on 2026-10-10 (`C:` and `Q:`).
  - A write of this process is written through, so the next read needs no open and no stat.
  - **The write-order guard.** A reader parses outside the cache lock. A write of this process can land
    while the reader still holds the older content. Each write-through is numbered, and a reader does not
    store its parse over an entry that a write stored after the read began.
  - `GetSessionStoreFieldIn` copies one field under the lock, not the whole record.
- **The two tag files are cached too.** `LoadAllTagColorsIn` and `LoadKnownTagsIn` answer from memory for
  the cost of one stat. Their read-modify-writes read the file itself, never the cache. One mutex
  serializes every read and write of the two files in this process.
- **No whole-store read on the UI thread while the store is cold.**
  - The engine reads the store once on a background thread at start-up (`Engine.cpp`).
    hooks.log: `[engine] session store warmed: N record(s), M file read(s), X ms`.
    - The thread runs at NORMAL priority on purpose. The pass takes the store's cache lock once per
      record, and the UI thread takes the same lock for every per-card read. A low-priority thread that
      is preempted while it holds that lock, on a machine whose cores are all busy, would make the UI
      thread wait until the scheduler runs that thread again.
  - `SessionStoreScanIsWarm()` tells a caller whether that first read is done. When it is not, the Tags
    panel shows "Loading tags…" and the hover panel shows "loading…". `_WarmTagStoreThenRefresh` reads the
    store on a pool thread and then fills the surface that is still open. hooks.log: `[tags] the session
    store was not read yet when a tag panel opened: …`.
  - While the tag list loads, the "+" stays hidden and Enter adds nothing. An add against an unknown tag
    list would take every name for new: it would recolor an existing tag with the random pre-pick and
    could pass the tag limit.
- **A lean registry read.** `SessionRegistry::HeadlinesOf(ids)` returns id, title, state, live and newest
  activity for the asked sessions only. The Tags panel asks for the tagged sessions; the hover panel asks
  once for all carriers. (Since 2026-10-24 it also returns `started` and `external`: "Deactivate All Idle
  Tabs" sorts a whole window's sessions, and every other window's, with it at each menu open — a dormant
  or adopted one is dropped there, before any whole-record read. Since 2026-11-04 "Deactivate All
  Waiting-for-you" does the same, so a Deactivate ▸ open makes these reads once per state item:
  `TerminalPage::_AnyStateTabToDeactivate`.)
- **The panel answers first.** A tag edit rebuilds the panel's list at once. The Sessions page, the Manager
  board and the side panel are repainted ~40 ms after the last edit (`_QueueTagSurfacesRefresh`, a one-shot
  timer; a burst of edits is one repaint). The session's own tab badges are still repainted at once.
- **A hidden surface costs a flag.**
  - Sessions page hidden: `_sessionsTagsDirty`. The page repaints when it returns with the Manager page; an
    explicit open gathers again anyway.
  - Sessions page shown, no tag facet picked, no recolor: the chips, and the changed row's Tags cell in
    place (`_UpdateSessionsRowTags`). The full table is rebuilt only when a tag facet is picked (the row
    may have to appear or go) or a tag was recolored (every carrier changes).
  - Manager page hidden: `AgentManagerContent::NoteTagsChanged` sets the dirty flag and nothing else.
  - Manager page shown: the board alone is rebuilt (`_Refresh(boardOnly)`). The tree and the Prompt Queue
    show no tag.
- **The board caches its cards' tags** by the tag epoch (`_boardTagsCache`), as the side panel does (§10j).

### 11d. What a tag toggle costs now

Estimated from the measured parts. The app is not built, so no live number exists yet.

- **Manager hidden, Sessions page hidden or never built** (the usual case: the panel was opened from a
  tab): the store write (one small file), one stat per read, one directory listing (~5 ms) and the
  rebuild of at most 40 panel rows. The side panel then re-reads its cards' tags (one stat per card) in
  the deferred repaint.
- **Manager shown:** the same, and one board rebuild ~40 ms later.
- **Sessions page shown:** the same, and the chips plus one row's cell.

### 11e. Checked

- `TestSessionStoreScanCache` (new, `tests/tests_transcript.cpp`) proves the cost by COUNTING, not by
  timing. `SessionStoreRecordFileReads()` counts file opens and `SessionStoreRecordFileStats()` counts
  per-record stats:
  - the first whole-directory read opens each of 40 records once;
  - three later whole-directory reads open no file and stat no record;
  - one changed record costs one open; a deleted record costs nothing; an added one costs one open;
  - a write of this process is followed by a read with no open and no stat;
  - a read-modify-write (a record, `tag-colors.json`, `tags.json`) reads the file, not a stale cached
    copy (staged with an equal-size rewrite at the same modification time);
  - the write-order guard, staged through a test seam (`SetSessionStoreParseHookForTests`);
  - four reader threads beside a writer: no deadlock, no torn record.
- **Negative controls** on a scratch copy of `SessionStore.cpp`: the fast path off, the write-through
  off, the record read-modify-write through the cache, and the guard off. Each one fails the check that
  guards it; the unchanged copy fails none.
- `TestRegistryLeanReads`: `HeadlinesOf` (the asked order, an unknown id left out, an archived record
  answered, the newer of the two activity stamps, `started` / `external` as stored — 2026-10-24 —, the
  stored record untouched).
- **The harness** (isolated copy, scratch profile): 6,164 checks, 3 failures, the known taskbar-badge
  baseline (HEAD: 6,097 checks, the same 3).
  - In 3 of 18 runs (13 on earlier states of this change, 5 on the final one) one real-time scheduler
    check failed too: "woken tab: the queue resumes by itself one settle window after the start" twice,
    "question cleared: the queued prompt fires" once. All three were on the earlier states. Those checks
    sleep for fixed times and do not touch the store.
  - The HEAD build, without this change, shows the same class: run 5 times in turn with the changed build,
    it failed "the held prompt self-releases once the status held for the full window" once, and the
    changed build failed none of them in those 5 runs. The machine was under load each time (a compile or
    a syntax sweep).
- **Not built.** All 89 TUs of `TerminalAppLib` pass `cl /Zs` with the last Debug build's recorded command
  lines (`/W3 /WX` and the five always-error warnings) against its PCH (`pch.cpp` is skipped: it would
  rewrite the PCH). Three probes show that the check reads the changed headers: a correct use compiles, a
  wrong `static_assert` fails with C2338, and a call with too few arguments fails with C2660.

### 11f. Check after the build

- hooks.log has one `[engine] session store warmed:` line shortly after start. Its file-read count is
  about the number of files in `session-store\`.
- Open the Tags panel from a tab's context menu. It opens at once, the first time too.
- Open it in the first second after the app starts. The list reads "Loading tags…" and then fills; hooks.log
  has a `[tags] the session store was not read yet …` line. Type a name meanwhile: the "+" appears when
  the list is in.
- Toggle several tags quickly. Each check mark flips at once. The tab's ribbons, the side-panel card, the
  board card and the Sessions row follow.
- With the Sessions page open and a tag chip picked, untag the listed session: its row leaves the table.
- Recolor a tag (pick a swatch, add the existing name again): every carrier's ribbon changes on the tab
  strip, the board, the side panel and the Sessions page.
- Tag a session in window A: window B's side panel shows it within ~2.5 s, and window B's board at its
  next rebuild.
- Rest the pointer on a tag ribbon: the hover panel opens without a pause and lists the carriers.
- In a `stacksnap` profile taken while tags are toggled, there is no `LoadAllSessionStoreFieldIn` →
  `ParseRecord` stack on the UI thread, and no `SessionRegistry::Snapshot` under `_RebuildTagEditorList`.

### 11g. Not changed

- `_SidePanelRebuildCards` still re-reads every rendered card's tags after a tag edit (one stat per card),
  because the tag epoch is one counter for all sessions.
- `_RefreshAllTabTags` (a recolor) still re-asserts every hosted tab, tagged or not.
- A tag toggle on the Sessions page with a tag facet picked still rebuilds the whole table.
- The Sessions gather still calls `LoadAllStoredSessionTitles`, `LoadAllFavoriteSessions` and
  `LoadAllSessionTags` one after the other. With the scan cache that is three directory listings.
- A tag written by another PROCESS to the same profile is not seen by the board's and the side panel's
  tag caches until the epoch moves. No other process writes tags today.

## 12. The freeze of 2026-10-14: a re-bind loop, three leaks and a rebuild storm (NOT BUILT yet)

**The report (release 0.7.9, the portable install in `~/.agentmaster\bin`, pid 2964):** the window stopped
answering clicks; the machine's RAM use reached 98 %; after the memory was released the window still
looked busy. It was investigated read-only (no thread suspended), then restarted by the user at 17:46; the
restart took the 0.7.10 pre-release, which does not hold these fixes.

### 12a. What was measured

- **The UI thread** was busy without a pause. A stack sampler that never suspends a thread (`stacksnap`,
  Microsoft's public symbols) put most busy samples in XAML's `CEventManager` list scans
  (`xpairlist::Get` / `xpairlist::RemoveByKey`, linear searches over every registered element) under
  `AgentManagerContent::_Refresh` → `_RebuildBoard`.
- **One board rebuild took about 4 s**, and the registry-driven path waited only 250 ms after each one, so
  the UI thread spent about 94 % of its time in rebuilds. Input and rendering got the rest.
- **The heap held 2,920 `ScrollViewer`s** from the Triage Board's columns (a window shows at most 6), each
  still holding its whole card stack (about 50 KB per card). The page was on screen from 16:06:08; while
  it was, the process grew by 2–3 MB a second.
- **The heap held 194,698 sets of the summary panel's resize grips** (three per per-tab overlay).
- **hooks.log** (the release profile): 175,433 lines `[adopt] 97eb07dd… bound via observer re-home (moved)`
  from 2026-10-11 23:28 to 2026-10-14 17:46, and 20,942 lines `[liveness] dead -> archived 97eb07dd…`. No
  such line follows the restart.

### 12b. The chain

1. **One conversation ran in two or three tabs** (a `/resume` of an open conversation, Restart copies). The
   UI lane bound it to each tab in turn, about once a second for 2.8 days (OBSERVER.md §20).
2. **Every bind built a new per-tab overlay**, and each overlay's three resize grips held themselves through
   their own hover handlers, so none was ever freed (TAB_OVERLAY.md §13k).
3. **Every bind changed the registry**, so every window's Agent Manager page rebuilt. With the page on
   screen, each rebuild made all its columns again: a new `ScrollViewer` per column, with new cards.
4. **The replaced `ScrollViewer`s were never freed**, nor the cards in them. What holds them is NOT proven:
   a column `ScrollViewer` registered a `Loaded` handler (the offset restore) only when the column was
   scrolled, and a rebuild could replace it before it loaded.
5. **XAML's event manager keeps per-element lists and searches them linearly.** With hundreds of thousands
   of leaked elements every list operation slowed down, a rebuild took ~4 s, and the 250 ms gap made the
   rebuilds run back to back.

### 12c. The fixes

- **The loop** (OBSERVER.md §20): one host tab per conversation; the other tabs are never bound, and their
  hooks and observations are dropped.
- **The self-holding handlers** (TAB_OVERLAY.md §13k): the overlay grips, the "Specify a model" prompt's
  Fetch button and the Commands tab's successor-model combos reach their element through `sender` or a weak
  reference.
- **The board's columns are PERSISTENT** (`AgentManagerContent::BoardColumnView`, `_EnsureBoardColumn`):
  each window builds each column once, the first time a rebuild shows it. A rebuild rewrites the header's
  count (`_SetBoardColumnCount`, only on a change) and refills the column's card list; it makes no
  `ScrollViewer` and registers no `Loaded` handler. The one `ScrollViewer` per column keeps its offset by
  itself, so `_boardColumnScrollers` / `_boardColumnOffsets` and the restore-on-`Loaded` are gone.
  `_SyncBoardColumnOrder` adds or removes only the Error and External columns, with the fewest removes /
  inserts / moves (`PlanKeyedListOps`, the side panel's recipe), so a column that stays is never taken out
  of the tree. A column that leaves the board drops its cards at once.
- **The registry-driven gap follows the rebuild's cost** (`AgentMaster/RefreshPacing.h`,
  `ManagerRefreshGapMs`): twice the last rebuild's cost, between 250 ms and 5 s. `_Refresh` measures every
  rebuild that runs (`_lastRefreshCostMs`); a rebuild of 1 s or more is logged at most once a minute:
  `[manager] slow rebuild: N ms (live sessions=…, board cards=…, tree rows=…, external=…, board only=…);
  registry-driven rebuilds now wait M ms between them …`.
- **Tests:** `TestConversationHosts`, `TestDuplicateConversationHosts` and `TestRefreshPacing`
  (`tests_state.cpp`). The XAML half (the columns, the UI lane, the bind chokepoint) is not compiled or run
  yet.

### 12d. Not changed

- **The cards are still rebuilt** on every rebuild (the side panel edits its cards in place, §10j; the board
  does not). A card that leaks for another reason still leaks once per rebuild.
- **The focus restore** in `_Refresh` registers a `Loaded` handler on a rebuilt card when the card it
  replaced held keyboard focus (one per rebuild at most). It has the same shape as the column
  `ScrollViewer`'s old handler.
- **The tree and the Prompt Queue** are still cleared and rebuilt on every full rebuild.

### 12e. Check after the build

- hooks.log: no `[adopt] … bound via observer re-home (moved)` run for one session; when two tabs run one
  conversation, one `[observer] duplicate conversation …` line and the `… not bound …` lines, then quiet.
- hooks.log: no `[manager] slow rebuild` line in normal use.
- With the Agent Manager page on screen for an hour, the process's private memory stays flat, and a heap
  census finds at most 6 board `ScrollViewer`s per window.

## 13. Measured again on 2026-10-20: release 0.6.8.22 at ~700 tabs

The user's request: "Are there any cpu hotspots that can be taken care of? can you kindly figure if the release
running (via readonly) is suffering from wasted cpu and time?" Production was measured read-only at night
(02:10–02:45), with its sessions mostly at rest; nothing was suspended, written or attached.

- **The instance:** pid 41148, 0.6.8.22 (the build of 9ad5432f0, `Q:\agentmaster-layouts\Release-B`), up since
  2026-10-19 07:35. It holds every fix of §10 and §12. 4 windows: 556 + 96 + 7 + 47 tabs (the 47-tab window is
  minimized and shows the Agent Manager page); 34 initialized terminals; 32 live `claude.exe`. The session that
  measured runs inside it, so its own `claude.exe`, `bash` and `python` are subtracted below.
- **Tools:** `tools/cpuhunt/proccpu.py` (every process, 60 s), `stacksnap top` (10 s) and `stacksnap sample`
  (60 s, 3 ms, five threads), `threadcensus` (20 s), `tools/cpuhunt/wakes.py` (the frame thread at 20 ms),
  `tools/cpuhunt/uiclass.py` (the UI profile by activity), `tools/leakhunt/xamltree.py` on the heap dump of
  01:02 (MEMORY_LEAKS.md §1), the profile's file times and the process's I/O counters.

### 13a. The process

| Item | Value |
|---|---|
| Machine | ~490% of one core in use, 15% of its 32 CPUs (a game took ~93% of a core): not saturated |
| Production's process | 51.6% of one core (`stacksnap top`); over its life 7.97 h of CPU in 19.1 h = **42% of one core on average** |
| Its tree's other processes | 32 `claude.exe` 30% (the sessions' own work); 34 `pwsh`, 34 `OpenConsole`, 33 `conhost` ~0.1%; 96 MCP servers 0%; no hook forwarder ran in the window |
| Production's disk writes | **279 KB/s** in 0.9 writes/s, nearly all the Telegram bot's state file (§13d) |
| Dev (60 tabs, a Debug build) | 25% of one core in 10 s, 18% over its 8.9 h; its process observer alone 170 ms/s (Debug STL) and its bot's tick 51 ms/s; it writes 32 KB/s the same way |

| Thread | CPU (ms/s) | Wake-ups/s |
|---|---|---|
| UI thread (all 4 windows) | 304–358 | 230–301 |
| `MessagingService::_tickLoop` (the Telegram bot) | 55–57 | 45 |
| `ProcessObserver::_worker` | 42–48 | 24 |
| `SessionScanner::_worker` | 35–42 | 30 |
| thread pool | 10–60 | — |
| render threads (2 of 34 painted in 20 s) | 7–9 | 24 |
| XAML frame thread | 2 | **33–38** |

### 13b. The UI thread: three quarters of it is XAML redrawing

60 s profile, 317 ms/s (`uiclass.py`):

| Activity | Share of busy | ms/s |
|---|---|---|
| Frame tick: the composition-tree walk | 49.9% | ~158 |
| Pieces of the walk the sampler did not follow up to the tick (dcomp's `VisualIterator`, CoreMessaging's `AllocateItemForPeer` / `RemoveItem`) | 12.5% | ~40 |
| Walks that stopped early (critical sections, heap, dcomp release: mostly the walk too) | 17.4% | ~55 |
| Frame tick: animation tick | 1.8% | ~6 |
| `_ObserverProbeImpl` | 7.6% | ~24 |
| `_ScanPendingInputImpl`, `_ReconcileClaudeTabsImpl`, `_ScanCacheWarmTabsImpl`, `_ScanInferredTabColorsImpl`, the side panel's and the Manager page's timers | ~5% | ~16 |
| Input | 2.8% | ~9 |

- **The walk is ~250 ms/s, a quarter of a core all night.** One frame costs ~6.9 ms (2.7 ms on 10-04, §10).
- **No animation keeps the loop running.** The animation tick is 2% (§10c's composition pulses hold), and the
  frame thread wakes in irregular bursts: 0–12 wake-ups per 100 ms, 23 of 101 buckets empty, 33–38 a second.
  So frames follow property changes. Their sources were not identified. Any change in any of the four windows
  starts a frame, e.g. a status dot, a card's text, a counter, the Manager page's 1 s countdown in the
  minimized window, a tooltip, or input. The one painting terminal correlates +0.11 only.

### 13c. Why a frame costs that much: 81% of the nodes are side-panel cards

`xamltree.py nodes` on the dump of 01:02 (every `HWCompTreeNodeWinRT`, its element at +0x98, the element's
parents at +0x38):

| Where the composition nodes are | Nodes | Share |
|---|---|---|
| Side-panel card `Border`s (rounded, with a child, §10h) | 1,467 | 40.4% |
| Their title bands (rounded top corners, with a child) | 1,462 | 40.2% |
| Tab items (`TabViewItem`, realized ones) | 354 | 9.7% |
| Buttons in lists (the side-panel summary's ▸ rows and others) | ~150 | 4% |
| Everything else | ~200 | 6% |
| **Total** | **3,634** | |

- **1,466 cards, two nodes each.** Two windows show the side panel **GLOBAL**, so each lists the whole fleet:
  ~706 cards in the 556-tab window and ~706 in the 96-tab window (window records: `sidePanelGlobal: true`).
  The other two windows add 47 + 7. The list is a `StackPanel`, so every card is loaded, on screen or not
  (§8 item 2 / §10a #6, never done). Every frame, triggered by anything in any window, walks all of them.
  Both the nodes and the off-screen cards are fixed in code since 2026-10-20, in production since 0.6.8.23 and dev since 0.0.1.32 (§14).
- **The same cards hold memory:** `xamltree.py text` finds 13,488 measured TextBlocks in list cards (77% of
  all measured TextBlocks; the count includes the 47 board cards), **~224 MB** of DirectWrite state at
  ~17 KB each (MEMORY_LEAKS.md §4.1).

### 13d. The Telegram bot's tick: 441 topics every 1.5 s, the whole state file every 3.2 s

- **The tick** (`MessagingService::_tickLoop`, every `kTickMs` = 1.5 s) walks EVERY topic with a thread: 441
  here. For each it calls `_session` (`SessionRegistry::Get`: a full `SessionInfo` copy, queued prompts
  included), copies its `TopicRecord` and `Mirror`, runs `_followTranscript` (opens the transcript and reads
  its tail), runs `_refreshCard` (renders and hashes the card), then copies the fields back and sets
  `_stateDirty = true` **unconditionally** (Messaging.cpp:2115 today; :2062 in 9ad5432f0, the build in
  production).
- **So `_saveStateIfDirty`** (gap `kStateSaveGapMs` = 2 s) rewrites the whole state file every ~3.2 s:
  measured 20 rewrites a minute, 465 KB each, after a `CopyFileW` of the old file to `state.json.prev`, with
  `FlushFileBuffers` and a write-through rename. That is the measured 279 KB/s, **~24 GB a day of forced disk
  writes**. Successive versions were byte-identical whenever no session moved: in the sample, the only change
  was this investigation's own session's transcript cursor.
- **Its CPU** (busy samples of the thread): `_followTranscript` ~20%, `_saveStateIfDirty` ~15%, `_syncTopics`
  ~12% (a `SnapshotLiveForCards` each tick), `_refreshCard` ~10%; the rest is mostly the copies and their
  allocations.
- **Fixed in code on 2026-10-20, in production since 0.6.8.23 and dev since 0.0.1.32** ([`MESSAGING.md`](MESSAGING.md) §21.35):
  - The write-back marks the state dirty only for a field that changed, and as PROGRESS. Progress is saved at most
    every 10 s; a structural change still within 2 s.
  - A save whose bytes equal the file's writes nothing, and the backup is copied at most once a minute.
  - The app's last window flushes the state.
  - The card refresh reuses the pass's session copy, and a transcript is opened only when it grew past the cursor.

### 13e. The engine threads and the UI lanes

- **Observer, 42–48 ms/s:** `SnapshotProcesses` 53% (a Toolhelp snapshot of every process on the machine every
  2 s; 120 of its 154 busy samples were in a kernel call), `ReadClaudeFacts` 9%, `ResolveCodexSessionIn` 7%,
  `ReadFileHead` 6.5%, `ReadProcessEnv` 5%.
- **Scanner, 35–42 ms/s:** `_reconcileSession` 70%, in it `ResolveClaudeTranscriptPath` 24%,
  `TranscriptWatcher::Stamp` 16% and `TranscriptIndex::SequencesFor` 13% (string hashing, compares, `Lower`);
  `SnapshotLiveForScan` 20% (a lean copy of ~700 live sessions on every pass).
- **UI lane `_ObserverProbeImpl`, ~24 ms/s:** `weak_ref<Tab>::get` and `IInspectable` comparisons over every
  tab of the window on each tick. `_ScanPendingInputImpl` makes a full `SessionRegistry::Get` per tab.
- **Thread pool:** `AgentTabOverlay::_LoadSummaryAsync` → `AnalyzeSessionTranscript`, and
  `IslandWindow::_TaskbarFrameRunPass` (the 20 s taskbar preview capture, NOTIFICATIONS.md §9).

### 13f. Time the user waits (hooks.log of this run, 07:35 → 02:45)

- **One UI stall of ~44 s at 07:53**, in all four windows, 18 minutes after the start.
- **15 `[tab-switch-settle]`:** 12.7–13.6 s during the restore, then 0.8–3.1 s (the UI thread was not idle
  again within 750 ms of the switch).
- **6 `[manager] slow rebuild`: 1.0–2.7 s per Agent Manager rebuild with 47 board cards**, between 09:59 and
  20:23. So §12e's check ("no slow rebuild in normal use") does not hold. While the minimized window shows
  the page, every registry change can start one, 2–5 s apart. The cards are still rebuilt each time (§12d).
- One `[tab-switch-slow]` (526 ms, the content swap).

### 13g. What to do, by win × ease

| # | Fix | Win (measured basis) | Ease |
|---|---|---|---|
| 1 | Bot: set `_stateDirty` only when a field copied back changed; skip a save whose bytes equal the last write (a hash); keep `.prev` by renaming the old file or once a minute. **Done in code 2026-10-20, in production since 0.6.8.23 and dev since 0.0.1.32** (MESSAGING.md §21.35): a byte compare, `.prev` once a minute, progress saved every 10 s, a flush when the app's last window closes | ~24 GB/day of forced writes, ~8 ms/s | Very easy (Messaging.cpp) |
| 2 | Zero build: switch the 96-tab window's side panel to LOCAL (706 → 96 cards); collapse a side panel that is not needed. Not needed any more once §14 is built (a GLOBAL list then holds only the cards near its viewport) | LOCAL there: ~1,220 of 3,634 nodes (a third of the walk, ~80 ms/s) and ~5,600 measured TextBlocks (~95 MB). Collapsing hides the list and stops its updates; whether XAML also drops the collapsed cards' nodes from its walk is not measured | The user's toggle, reversible |
| 3 | Card and title band: the rounded corners on a childless background element behind the content (§10h). **Done in code 2026-10-20, in production since 0.6.8.23 and dev since 0.0.1.32** (§14) | ~2,929 nodes, 80% of the walk: ~200 ms/s at today's frame rate | Easy to medium (check the look) |
| 4 | Virtualize the side panel's list (§10a #6). **Done in code 2026-10-20, in production since 0.6.8.23 and dev since 0.0.1.32** (§14) | Only on-screen cards exist: their nodes and ~224 MB of DirectWrite state, minus the visible cards | Hard |
| 5 | Bot: no full `Get` per topic (the tick's own `SnapshotLiveForCards` map), follow a transcript only when the watcher's sequence moved, refresh a card only when its inputs changed. **Part done in code 2026-10-20, in production since 0.6.8.23 and dev since 0.0.1.32** (MESSAGING.md §21.35): one `Get` per topic instead of two, and a transcript opened only when it grew (a stat first); the rest is open | most of the bot's ~55 ms/s, and ~300 transcript opens a second | Medium |
| 6 | Observer: a longer full-survey interval while the roster and the correlated pids did not change (§10a #5, a product decision); cache `ResolveCodexSessionIn` | ~25–40 ms/s | Easy code, product decision |
| 7 | Scanner: keep each session's resolved path and keys; visit only sessions whose watcher sequence moved | ~20–30 ms/s | Medium |
| 8 | UI lanes: `_ObserverProbeImpl` by map lookups, not comparisons over every tab; a lean read in `_ScanPendingInputImpl`. **Done in code 2026-11-15, not built** (§19: `AgentClaudeTabIndex`, `GetForCards`, one folder-color snapshot per pass; the window-record capture too) | ~25 ms/s (~41 ms/s at 980 tabs, §19a) | Easy to medium |
| 9 | The Agent Manager rebuild with 47 cards: find why it takes 1–2.7 s (profile it while the page is shown) | up to seconds of UI thread per registry burst | Investigation first |

Estimate, not measured: fixes 1, 3, 5, 6, 7 and 8 together would roughly halve the night-time cost, to about
20–25% of one core. A one-minute experiment measures the walk's share directly: switch the 96-tab window's
side panel to LOCAL and run `stacksnap sample` and `wakes.py` again.

### 13h. How to measure again

```bash
python -I tools/cpuhunt/proccpu.py <pid> 60                    # who uses the CPU: the app, its tree, the machine
cd <scratch> && cp tools/stacksnap.exe "<SDK>/Debuggers/x64/dbghelp.dll" "<SDK>/Debuggers/x64/symsrv.dll" .
export STACKSNAP_SYMSRV='srv*Q:\tmp\symcache*https://msdl.microsoft.com/download/symbols'
./stacksnap.exe top <pid> 10                                   # per-thread CPU + one stack each
./stacksnap.exe sample <pid> 60 3 <uiTid> <botTid> <scannerTid> <observerTid>
python -I tools/cpuhunt/uiclass.py stacksnap_<pid>_<uiTid>.folded <ui ms/s>
dotnet run tools/threadcensus.cs -- <pid> 20                   # frame thread id + wake rate
python -I tools/cpuhunt/wakes.py <pid> <frameTid>              # animation (steady) or changes (bursts)?
python -I tools/leakhunt/xamltree.py <dump> <census.tsv> <blocks.tsv> nodes   # needs a snapdump + census + segheap walk
```

## 14. The side panel's cards: childless rounded shapes and a virtualized list (2026-10-20, in production since 0.6.8.23 and dev since 0.0.1.32)

The user's request, quoting §13g rows 3 and 4 ("draw each card's rounded corners on a background element instead of
the card itself (about 80% of the redraw cost), then load only the cards on screen"): "Kindly fix". Both are in
the code; nothing is built. The design, the known limits and the checks are in
[`SIDE_PANEL.md`](SIDE_PANEL.md) §2f.

### 14a. Why the cards cost every frame (the WinUI source)

- **A rounded element WITH children is a composition node.** `CFrameworkElement::UpdateRequiresCompNodeForRoundedCorners`
  (`dxaml/xcp/core/core/elements/framework.cpp`) sets `CompositionRequirement::HasRoundedCorners` when the
  element's `CornerRadius` is non-zero AND it has children, and unsets it otherwise; it runs when a
  `Border` / `Grid` / `StackPanel` / `RelativePanel` / `ContentPresenter` `CornerRadius` changes, and production's
  dump shows it follows the children too (the old card set its radius before its child, and still had its node).
  The node exists so that XAML can clip the children to the curve.
- **Every frame walks every node.** `HWCompTreeNode::UpdateTreeVirtual` pushes each node's properties and recurses
  into its children (`hwcompnode.cpp`, §10h), with no dirty check at that level. A childless rounded `Border` is
  drawn as render data inside its parent's node (an alpha mask, §10h), and the render walk skips a clean subtree,
  so it costs nothing in a frame that did not change it.
- **The old card had two nodes:** a rounded `Border` holding the card body, and the title band, a rounded
  `Border` holding the title. 1,466 cards × 2 = 2,929 of production's 3,634 nodes (§13c).

### 14b. What changed

- **The shapes** (`_SidePanelCreateCardView`): the card is a `Grid` with a CHILDLESS rounded `Border` behind the
  body in the same cell (the #333 fill, the 1 px border that carries the hover / selection ring), and the band
  area is a `Grid` with a CHILDLESS rounded band behind the title (the folder color, the top corners). The paddings
  became the content's margins, so nothing moves by a pixel. No content needs the clip.
- **The list** (`_SidePanelSyncRealizedCards`, `AgentMaster/VirtualListWindow.h`): one model per listed row, a card
  only for the rows of one range around the viewport, two spacers for the rest (the extent stays `count × stride`),
  re-planned on `ViewChanged` with a half-viewport hysteresis, re-measured after a pass that built cards, and a
  reveal that realizes the rows around a far card before it jumps there.

### 14c. What to expect (estimates, to be measured after the build)

- **Nodes:** production's shape (two GLOBAL lists of ~706 rows) loses the 2,929 card nodes: ~700 nodes remain
  (§13c's tab items, buttons and the rest). The walk scales with the nodes (§10h), so a frame should cost
  ~1.5 ms instead of ~6.9 ms, and the UI thread's ~250 ms/s of walking at 33–38 frames/s about a fifth of that.
- **Memory:** each GLOBAL list holds 20–40 cards instead of ~706, so most of the ~224 MB of DirectWrite state of
  the cards' measured TextBlocks (§13c) goes, with the elements and handlers of ~1,400 cards.
- **Layout:** the panel's StackPanel measures and arranges ~30 children instead of ~706.
- **Not changed:** the Triage Board's cards (`AgentManagerContent::_MakeCard`) still have the old two shapes (47
  in production, on the minimized window's Agent Manager page), and the side-panel summary's ▸ buttons keep the
  stock rounded template (§10h).

### 14d. Checked without a build

- `TestVirtualListWindow` (m5, `tests/tests_sidepanel.cpp`): the policy's arithmetic, its hysteresis on the
  release's shape, the reveal's no-second-pass property, and seeded sweeps (SIDE_PANEL.md §2f lists them).
- `cl /Zs` of the 17 translation units that include `TerminalPage.h`, with a negative control inside
  `_SidePanelSyncRealizedCards`.
- The m5 suite on an isolated tree (HEAD + this change): 9,156 checks, every check of `TestVirtualListWindow`
  passes, and the only failures are the three known `TestTaskbarBadge` checks. (A first run also failed one STATE
  SETTLE timing check of the scheduler, which fails under load; it passed on the rerun.)

### 14e. The next builds must purge

`TerminalPage.h` gained data members and `AgentSidePanelCardView` changed shape. `TerminalPage.h` is not on the
purge-trigger list, so the next Debug AND Release builds must purge by force (the build-install skill §5.8).
Done on 2026-10-20: the Debug and Release builds of 5f70cfda1 were purged by force (`stagebuild.ps1 -ForcePurge`).

### 14f. Check after the build

SIDE_PANEL.md §2f's list, and the numbers of §13 again (§13h): `xamltree.py nodes` on a snapshot dump (no node on
a side-panel card), `stacksnap sample` + `uiclass.py` (the frame walk's ms/s), and `wakes.py` (the frame rate,
which this change should not move: frames follow property changes, §13b).

## 15. Home freezes the app for 2–11 s: the Agent Manager page's catch-up rebuild (2026-11-02)

The report (production 0.8.0.2, the build of f80ac468e, pid 95532, up since 2026-11-01 08:14; 4 windows of
584 + 163 + 47 + 7 tabs, 799 live sessions): "When pressing home button (that opens agent manager tab/page), the
app/ui freezes for 2-4 seconds, sometimes 10s". Investigated read-only: production's hooks.log and window records,
the code, two `stacksnap sample` runs on the UI thread (60 s and 270 s at 3 ms; nothing suspended; the build's PDBs
from `amb fetch b20261101-1 --kind symbols-zip`) and the WinUI source of XAML's event manager. Nothing is fixed yet.

### 15a. What a click on Home runs, on the one UI thread of all four windows

1. `_OnManagerHomeButtonClick` → `_ShowManagerPage(L"home")`: the page's root goes into `_tabContent`, still holding
   the cards and rows of the last time the page was up (they enter the live tree); the strip is deselected and
   `_updateThemeColors()` runs.
2. `_ApplyAgentTabSelection(nullptr)` → `AgentManagerContent::SetLensVisible(true)`. While the page was hidden,
   every registry change only set `_refreshDirty`, so ONE `_Refresh()` runs now, synchronously: `SnapshotLive()`
   (all 799 live sessions), `_RebuildBoard` (each column's cards cleared, then `_MakeCard` for every session in
   scope), `_RebuildTree` (`_treeHost` cleared, then every folder header and row), `_RebuildPlan`, the tag chips and
   the toolbar counts. The `[nav] manager-page show (home)` line is written after it.
3. `BringSelectedIntoView` queues `_boardHost.UpdateLayout()` at Low priority: a synchronous measure and arrange of
   every new card, then `StartBringIntoView` on the selected card and row.
4. Then the first frame can show the page. Steps 1, 3 and 4 are in no logged number.

The 584-tab window's page shows the window's own sessions (LOCAL), so it builds 583 cards and 583 rows, where a
column has room for about ten.

### 15b. What the rebuild costs (production hooks.log)

`[manager] slow rebuild` times step 2 alone, and only a rebuild of 1 s or more, at most once a minute per page:

| Cards = rows | Logged rebuilds | Median | Range |
|---|---|---|---|
| 583 | 60 | 3.2 s | 2.8–11.1 s |
| 582 | 28 | 5.3 s | 1.1–10.2 s |
| 576 | 6 | 6.3 s | 4.3–6.9 s |
| 544–574 | 6 | ~2 s | 1.2–2.9 s |
| 162 | 1 | 1.1 s | — |
| 47 | 158 | 1.1 s | 1.0–7.1 s |

- **Right before a `show (home)`** in the 584-tab window: 2.5, 5.0, 6.5 and 6.9 s. Its other 36 shows logged nothing:
  each came within a minute of a logged rebuild of the same page, which silences the line.
- **The run since 2026-11-01 08:23:** the FIRST rebuild of the 582-card page, at the reopen, took 1.06 s, with no old
  cards to destroy (and the fewest objects registered, §15c). Every later one took 2.9–3.5 s, for 17 hours. So most
  of a rebuild is the teardown of the old cards, which the sample of §15c agrees with.
- **Two windows of 5–11 s rebuilds,** each about an hour, then back to ~3.2 s: 2026-11-01 07:55–08:12 with 62 of
  our claudes running (`census claudes=66 ours=62`), and 11:06–12:02 with 9–10 running and no build-server request
  (`amb list`). Their cause is NOT proven: contention from the rest of the machine (the work below is memory-bound),
  or a bigger event table at that time (§15c). §15e item 4 tells the two apart.

### 15c. Why it is that expensive: XAML's event table is 32 linked lists for the whole process

The 270 s sample caught background rebuilds of the 47-tab window's page (§15d): 57 samples inside `_Refresh`.

| Where the time went | Share |
|---|---|
| `Children().Clear()` of the old cards (`CUIElementCollection::RemoveAllElements`: each element's `LeaveImpl` and destructor) | 46% |
| XAML's event table, here and in the other rows (`CEventManager::RemoveObject` / `RemoveRequest` / `AddRequest` → `xchainedmap::Get` / `Remove` → `xpairlist` scans); its leaf `DataStructureFunctionProvider<CDependencyObject*>::AreEqual` alone | 42% (35%) |
| `_RebuildTree` | 26% |
| `_MakeCard` | 16% |
| `SessionRegistry::SnapshotLive` (799 sessions copied for a 47-card page) | 14% |

- **The event table.** The in-box `Windows.UI.Xaml.dll` keeps one map of every object with event requests; its
  symbols show WinUI 1.5's design (`dxaml/xcp/core/dll/eventmgr.cpp`, which WinUI 3's main branch replaced in
  2026-05, PR 15612015 "Simplify CEventManager"): `m_pRequest = new CEventRequestMap()`, an
  `xchainedmap<CDependencyObject*, xvector<REQUEST*>*>` with its default table of 32 slots (`dxaml/xcp/inc/xmap.h`:
  `DefaultTableSize = 32`). The table never grows; each slot is a linked list searched entry by entry. So every
  lookup or removal walks about 1/32 of all the objects registered in the process.
- **A rebuild pays one walk per element it touches:** an element entering a live tree adds its handlers' requests
  (`CUIElement::EnterImpl` → `AddRequestsInOrder` → `AddRequest`: a `Get`, then a `ContainsKey`), one leaving removes
  them (`LeaveImpl` → `RemoveRequest`), and a destroyed one is removed from the map (`~CUIElement` →
  `RemoveObject`). The page rebuilds IN the live tree (step 1 put the root there first), so the old cards pay the
  leave and the destruction, and the new ones the enter.
- **What one session costs:** a card is about 26 objects (16 elements, two of them `Button`s whose templates apply at
  layout; 6 brushes; 2 `MenuFlyout`s; a `ScalarTransition`) and about 25 handler registrations (6 tipped elements ×
  3 pointer handlers through `AgentSetTip`, 4 hover handlers, `Click`, 2 `Opening`); a tree row is about 10 objects
  and 14 registrations. At 583 sessions a rebuild makes about 21,000 objects and 23,000 registrations, and releases
  as many.
- **The walks are memory-bound** (a cache line per entry), which fits a cost that moves with the rest of the machine
  and with how many objects the four windows hold at that moment.

### 15d. What makes it worse

- **While the page is up, every registry change rebuilds it again,** paced at twice the last cost, at most 5 s
  (`ManagerRefreshGapMs`): with the 584-tab page up and the fleet busy, ~3.2 s of every ~8 s. The page freezes again
  a few seconds after it opened.
- **`SetExternalClaudes` rebuilds a page that is up at once, unpaced:** any change in the External census (a pid, a
  title, a branch, a recap, an outside codex turning running ↔ waiting) calls `_Refresh()` directly, past
  `_RefreshFromRegistryEvent`. 41 of the 57 rebuild samples of §15c came this way.
- **A minimized window's page counts as up.** The 47-tab window sits on its Agent Manager page (its record names no
  focused tab), so it rebuilds in the background (158 logged rebuilds of 1.0–7.1 s), on the thread every other
  window's click waits for.
- **A window's activation re-themes all its tabs.** The dark theme's tab row has an unfocused color (`#333333FF`),
  so each activation change (`_activated` → `_updateThemeColors`) gives every tab a new tab-row color, and each
  colored tab (583 of the 584) rewrites its color dictionaries and runs `_RefreshVisualState` (three
  `RequestedTheme` flips, two `GoToState`), eight tabs per Low-priority step: ~10% of the UI thread's busy time in
  the 60 s sample.
  A click on Home in an inactive window starts both passes at once.

### 15e. Fix directions

1. **Keep the cards and rows, and edit them in place** (the side panel's recipe, §10j: a model per row,
   `PlanKeyedListOps` for the order, a changed card rewrites its texts and brushes): a show then touches only the
   sessions that changed while the page was hidden, and builds and destroys nothing else.
2. **Virtualize the board's columns and the tree** (§14, `AgentMaster/VirtualListWindow.h`): only the cards and rows
   near each viewport exist, about 10–20 per column and 30–40 rows instead of 583 each, which also shrinks the event
   table, the frame walk and the DirectWrite memory for every window.
3. **Cheap, independent of 1 and 2:** route `SetExternalClaudes` through `_RefreshFromRegistryEvent`; treat a
   minimized window's page as hidden; copy only the sessions in scope; and in `_ShowManagerPage` run the catch-up
   before the root enters the live tree, so the old cards are destroyed detached instead of entering the tree first.
4. **To prove the spikes' cause:** log the UI thread's CPU time for the rebuild (`GetThreadTimes`) beside its wall
   time in the `[manager] slow rebuild` line. CPU ≈ wall means more work; CPU ≪ wall means the thread waited.

Recommended: 1 with 2, as the side panel did (§10j, §14), and the first two items of 3 at once.

**Done in code 2026-12-04 (§20j item 4, the owner's pick "The side panel's full recipe" — over "in place + virtualized
tree", "in place only", "only the cheap fixes" and "leave it"; NOT BUILT, a PURGE: `AgentManagerContent.h` members):**
directions 1 and 2 for the board's five state columns AND the Explorer Tree, plus 3's first item.

- Each state column and the tree (LOCAL / GLOBAL) hold only the elements near their viewport, between two spacers
  (`VirtualListWindow.h`), edited with the fewest removes / inserts / moves (`KeyedListDiff.h`). Every card and row has
  a KEY — a 64-bit FNV-1a over every fact it draws (`AgentMaster/BoardVirtualList.h`, `CardKeyBuilder`, harness-tested:
  `TestBoardVirtualList`): a refresh keeps every realized element whose key still matches, remakes a changed one in its
  place, and builds only what a scroll brings in. A Home therefore makes and destroys only the cards and rows whose facts
  changed while the page was hidden, and a refresh while it is up only the changed ones.
- The rows: `_RebuildBoard` writes each column's ids, keys and `_boardSnapshot` indexes, `_SyncBoardColumnRealized`
  realizes them; `_RebuildTree` writes `_treeRows` (`TreeRowSpec`) and `_SyncTreeRealized` realizes them — the old
  element-building blocks moved unchanged into `_MakeTreeHeader` / `_MakeTreeSessionRow` / `_MakeTreeRenameBox`.
  `_boardSnapshot` (the refresh's own `SnapshotLive`) is kept until the next refresh, so a row realized later is built
  from the data it was keyed on. The ticks' lists are rebuilt from the realized elements after each pass. A refresh that
  re-entered a pass is deferred a tick (`_AnyRealizePassRunning`).
- One card height per column (the owner accepted it with the pick): the stride is measured once from the first
  realized cards and every card is pinned to it. So the card's optional parts stopped changing its height: the tag
  strip and the timing, model and queue rows are always there (empty when they have nothing), the draft's dots lead the
  queue row, the codex pill sits beside the folder, and the Error column's reason is clamped to two lines (all of it in
  its tooltip). Tree rows (not the rename box) are pinned to the tree's measured row height.
- The tree groups its sessions by folder ONCE (`NormDirKey`): it walked every session once per folder in five places
  (~700,000 path compares at 960 sessions in ~150 folders), and the LOCAL scope deep-copied every in-scope session
  per rebuild (now pointers into the snapshot).
- `SetExternalClaudes` goes through the paced `_RefreshFromRegistryEvent` (3's first item).
- Not done: 3's "copy only the sessions in scope" (the snapshot is the window's own sessions in the big window anyway)
  and "catch up before the root enters the live tree" (a catch-up builds almost nothing now); 4.

Checked without a build: `cl /Zs` of `AgentManagerContent.Board.cpp`, `.Tree.cpp` and `.cpp` (0 errors; planted errors in
the card key, the column pass, the tree's rows and the tree pass each reported, and nothing else); the engine harness
17,148 checks (`TestBoardVirtualList` all passing; only the 3 known TaskbarBadge failures). After the build: Home in the
960-tab window — the `[manager] slow rebuild` line should be gone (a rebuild well under a second) and `stacksnap` should
show no `RemoveAllElements` burst; scroll each column and the tree fast (no blank band, no jump), select a card far down
(it scrolls into view), rename from the tree, collapse a folder, switch LOCAL / GLOBAL / EXTERNAL.

### 15f. How it was measured

```bash
amb fetch b20261101-1 --kind symbols-zip            # the production build's PDBs, into Q:\buildserver\out\b20261101-1
cd <scratch> && cp tools/stacksnap.exe "<SDK>/Debuggers/x64/dbghelp.dll" "<SDK>/Debuggers/x64/symsrv.dll" .
export STACKSNAP_SYMSRV='Q:\buildserver\out\b20261101-1\syms;srv*Q:\tmp\symcache*https://msdl.microsoft.com/download/symbols'
./stacksnap.exe top <pid> 10                        # the UI thread starts at Agentmaster!wWinMainCRTStartup
./stacksnap.exe sample <pid> 270 3 <uiTid>          # then grep the .folded file for AgentManagerContent::_Refresh
rg "slow rebuild|manager-page show" <profile>/hooks.log
```

## 16. A UI Automation client froze every window: the transcript overlay's flat UIA tree (2026-11-07)

The report (production 0.8.0.10, the 11-06 local artifact of f93329856's era, pid 30268; 4 windows): "agentmaster
froze up, its stack and UI is not responding but i can see text moving. I opened a transcript UI and tried to copy
the transcript". Every window read Not Responding from 08:58:48 for 40+ minutes; the terminals kept drawing (their
render threads are their own), so text still moved.

### 16a. The evidence

- hooks.log: `[nav] transcript-show 489217be (from tab menu)` at 08:58:25, `transcript-level … compact` at 08:58:27,
  `[transcript] 489217be show compact: chars=1269711 blocks=22231 rendered in 10717ms` at 08:58:38, then from 08:59:11
  `[ui-stall] … UI thread has NOT pumped` and `rescue #N … pump=DEAD (probe timed out — a blocked UI thread)`.
- `stacksnap sample` of the UI thread (nothing suspended; Microsoft's public symbols): 100% ON-CPU, every sample under
  the message loop's dispatch of an INCOMING COM call — `RemoteUiaNodeStub::Incoming_Find` → `UiaNode_Find` →
  `UiaNodeTraverser::Traverse` → `UiaNodeTraverser::GetNextSibling` → `CUIAWrapper::Navigate` →
  `AutomationPeer::NavigateCoreImpl` → `AutomationPeer::GetChildren` → `FrameworkElementAutomationPeer::GetChildrenCore`
  → `GetAutomationPeerChildren` (recursing) → `VisualTreeHelper::GetChildrenCount`. Another process (a UI Automation
  client: a clipboard tool, an assistant that reads apps, a screen reader) had asked the window to search its tree.
- The client was not identified: BetterClipboard's app code makes no tree search of other windows; sampling every
  thread of each candidate means a symbol download per module, too slow to finish. It does not matter for the fix.

### 16b. Why one search never ends

From the WinUI source (`dxaml/xcp/dxaml/lib/AutomationPeer_Partial.cpp`, `FrameworkElementAutomationPeer_partial.cpp`;
the OS XAML matches the stack above):

- An element's UIA children are its visual descendants down to the first ones that HAVE a peer
  (`GetAutomationPeerChildren` appends a child with a peer and recurses into one without). A `StackPanel`, `Grid` or
  `Border` has no peer, so the overlay's chunk panels (§4 of TRANSCRIPT_OVERLAY.md: chunks of 200 for layout) were
  transparent: all 22,231 blocks' text elements were ONE child list of the level's scroll view.
- `NavigateCoreImpl(NextSibling)` = `GetParent` → `parent->GetChildren()` (that whole list rebuilt, the visual subtree
  walked again) → `IndexOf(this)`. A search visits the siblings one by one, so it costs (blocks) × (the scroll view's
  whole visual subtree): about 22 k × 100 k node visits, on the UI thread, inside an RPC call nothing cancels, on a PC
  whose UI thread got only 63-73% of a core.

### 16c. The fix (`AgentTranscriptOverlay.cpp`, `AgentTranscriptChunkPanel` + `MakeChunkPanel`)

- Every chunk panel — the level's and an open fold's — is a code-only `StackPanelT<>` subclass whose
  `OnCreateAutomationPeer` returns a plain `FrameworkElementAutomationPeer` (the pattern of upstream's
  `TerminalPage::OnCreateAutomationPeer`), marked `AccessibilityView::Raw`. The Raw tree gains one level: the scroll
  view's list holds the level's chunks (at most kMaxBlocks / kChunkSize = 125) and each chunk's list its own elements
  (at most 200), so the same search is linear in the blocks. Raw keeps the Control and Content views — what a screen
  reader reads — exactly as before: the chunk is skipped and its elements read in order.
- `winrt::make` returns it as a `StackPanel`, so the level views, the reading-position anchor walk and the fold code
  are unchanged. A failed peer is logged (`[exc] AgentTranscriptOverlay chunk automation peer`) and answered with
  null: that chunk is then a plain panel again.
- Checked without a build: `cl /Zs` of the unit against the clean worktree's PCH, PASS; two planted defects FAIL where
  planted (C2440 in the peer's construction; C2664 in C++/WinRT's `detach_from<AutomationPeer>` when the override
  returns the wrong type — the proof that `make` wires the override into XAML's `IUIElementOverrides`).
- Not done: a live measurement of a UIA search over a big level after a build (it is in production 0.8.0.11, §16e).

### 16d. What is left

- An element with many peer-children of its own is still one flat list under its chunk: a Markdown table of R × C
  cells (each cell a text block) costs R × C per sibling step inside that table.
- Any long list of peer-bearing elements in plain panels has the same trap; the Agent Manager board's columns (cards
  of Borders and Grids holding text blocks) are the likeliest, measured nowhere yet. The side panel's cards are
  virtualized (§14) and the tab strip is a virtualizing list.
- A UIA client's call always runs on the UI thread; the fix bounds its cost, it cannot move it.

### 16e. Recovering the frozen instance: the swap could not stop it

The fix went out the same morning (production 0.8.0.11, `e7a8c3aa2`: a purged local Release build of the clean worktree
`Q:\tmp\am-release-wt` into the free slot `Release`, 6 min), and the swap onto it FAILED in a way worth knowing:

- `Swap-AgentmasterLayout.ps1` stopped the frozen GUI (`Stop-Process` at 09:56:17, logged "stopped") but the process
  never finished exiting: 22 minutes later it still had ONE thread (Ready, wait reason 31, no CPU time), 3,918 handles
  and 2.9 GB private bytes, exit code -1 already set, no debugger. `Get-Process` could no longer open it while WMI still
  listed it. Its rundown had not started, so none of its handles closed.
- So its 48 ConPTY hosts never saw a broken pipe ("drained … in 120.2s (48 still alive)" - all their threads in
  ordinary waits), the register failed 12 times on `0x80073D02` ("the following apps need to be closed
  Agentmaster_0.8.0.10"), and the rollback's relaunch started NO process (production's hooks.log has no start line):
  the instance was down with every window gone while the transcript said "rollback: relaunching".
- `Add-AppxPackage -Register <the new layout's AppxManifest.xml> -ForceUpdateFromAnyVersion -ForceApplicationShutdown`
  (under the build-launch mutex) registered the new version in 12 s and ended the stuck process and the 48 hosts with
  their clients (the package's whole process tree: no orphan left for the reaper); `shell:appsFolder\…!App` then
  started 0.8.0.11, which reopened its 4 windows and answered at once.
- Why the last thread never ran is not known (no kernel tools without admin; the package's PLM state reads Unknown, as
  for any full-trust app). The swap script could check the stopped GUI is GONE before draining, and treat a relaunch
  that starts no process as a failed rollback. Both were done on 2026-12-04 (`tools\Swap-AgentmasterLayout.ps1`, "A
  stop that does not take"; the owner's pick, with a 90-s wait): a stopped GUI still listed 90 s after its stop is
  stuck, the drain is skipped and the register runs with `-ForceApplicationShutdown` from the first attempt, the same
  recovery as the one above; when the retries run out with the package still in use, one forced attempt replaces the
  rollback; a rollback's relaunch counts only when a process of it is up 10 s later, else `ROLLBACK FAILED`;
  install-build.ps1 no longer counts a stopped GUI as the old version brought back.

### 16f. How it was measured

```bash
# Which instance: IsHungAppWindow / SendMessageTimeout(WM_NULL) per Agentmaster.exe; the trail before the stall:
rg -n "transcript-show|transcript-level|\[transcript\]|ui-stall" <profile>/hooks.log
cd <scratch> && cp tools/stacksnap.exe "<SDK>/Debuggers/x64/dbghelp.dll" "<SDK>/Debuggers/x64/symsrv.dll" . && touch symsrv.yes
export STACKSNAP_SYMSRV='srv*Q:\symcache*https://msdl.microsoft.com/download/symbols'   # the layout ships our PDBs
./stacksnap.exe sample <pid> 6 300 <uiTid>          # the first run downloads symbols (~2 min); the .folded file holds the stack
```

## 17. Every window switch re-themed every tab: the tab-row color in the tab's render key (2026-11-13)

The report (production 0.8.0.12, pid 114436, up since 2026-11-10; 5 windows of 692 + 181 + 47 + 7 + 1 tabs, 926 live
sessions): "The UI is slow, interacting with tabs or even creating a new tab freezes ui". hooks.log: tab switches
settling in 5–10 s (`[tab-switch-settle] … idle-again-after=10041ms`), content swaps of 0.7–0.9 s, and the window that
sits on its Agent Manager page (181 cards) rebuilding it for 1.0–1.4 s every few minutes (§15).

### 17a. The evidence

`stacksnap sample <pid> 20 50 <uiTid>` (nothing suspended): the UI thread busy 41.5% of the 20 s, and HALF of its busy
samples in one chain — `TerminalPage::_ApplyTabThemeColorsChunk` (a Low-priority dispatcher item, 8 tabs per item) →
`Tab::ThemeColor` → `Tab::_ApplyTabColorOnUIThread` → `Tab::_RecalculateAndApplyTabColor` → `Tab::_RefreshVisualState`
→ `TabViewItem::RequestedTheme` (upstream's "BODGY" Light → Dark → restore flip plus two visual-state changes, which
re-resolve each tab's whole template). The chain starts at `TerminalPage::WindowActivated` → `_updateThemeColors`.

### 17b. Why a window switch costs every tab

- `_updateThemeColors` runs at every window activation AND deactivation and calls `Tab::ThemeColor(tab background,
  unfocused background, tabRowColor)` for every tab of that window.
- With no theme in Terminal's settings, the default `dark` theme applies: its `tabRow` has only an
  `unfocusedBackground` (#333333), so a focused window's row is `TabViewBackground` (#2e2e2e, App.xaml) and an
  unfocused one's #333333. `tabRowColor` therefore changes for every tab at every switch, for the window gaining focus
  and for the one losing it.
- `ThemeColor`'s input gate (the 2026-08-14 RDP fix) skips only identical inputs, and `_ApplyTabColorOnUIThread`'s
  output gate keyed on `{color, _tabRowColor, deselectedTabColor}` — the raw row color — so both missed, and each tab
  rewrote its ~20 theme brushes and ran the triple flip: a 692-tab window paid it for 692 tabs, twice per switch
  between two big windows, in dispatcher items that a click, a tab switch or a new tab had to wait behind.

### 17c. The fix (`Tab.cpp` `_ApplyTabColorOnUIThread`, no Tab layout change)

- The row color reaches this tab's brushes in exactly two places, both a black-or-white font pick: the selected font
  (the color layered on the row) and the deselected font (the translucent deselected color layered on the row).
  Everything else is the tab's own color and its deselected color.
- The output key is now `{color, deselectedTabColor, the two picks}`: a row-color change that flips no pick leaves
  every brush identical and costs one comparison per tab. #2e2e2e ↔ #333333 flips no pick for a normal tab color (the
  threshold is lightness 0.6), so a window switch no longer re-themes anything. A pick that does flip still applies.
- The picks ride in a `til::color`'s red and green bytes, so `_lastAppliedTabColorKey` keeps its type: no change to
  `Tab`'s layout, no purge.
- Checked without a build: `cl /Zs` of Tab.cpp against the release worktree's PCH (`Q:\tmp\am-release-wt`,
  ad89700e3), PASS; a planted defect fails at its line (C2065). Not measured live yet (owed after a build: a 20 s
  `stacksnap sample` while switching between the two big windows should show no `_RefreshVisualState`).

### 17d. What is left

- The Agent Manager page in a background window still rebuilds on registry changes, 1.0–1.4 s for its 181 cards
  (§15's recommendations — keep the cards and edit them in place, or virtualize — are not built). Leaving that window
  on a tab instead of its page stops it.
- A real theme change (a settings reload, a font pick that flips) still re-themes every tab, staggered as before.

### 17e. How it was measured

```bash
cd <scratch> && cp tools/stacksnap.exe "<SDK>/Debuggers/x64/dbghelp.dll" "<SDK>/Debuggers/x64/symsrv.dll" . && touch symsrv.yes
export STACKSNAP_SYMSRV='srv*Q:\symcache*https://msdl.microsoft.com/download/symbols'   # the layout ships our PDBs
uiTid=$(powershell -NoProfile -Command "(Get-Process -Id <pid>).Threads | Sort-Object StartTime | Select -First 1 -ExpandProperty Id")
./stacksnap.exe sample <pid> 20 50 $uiTid          # section (b): our frames, inclusive
rg -n "tab-switch-slow|tab-switch-settle|slow rebuild" <profile>/hooks.log
```

## 18. Agent Manager pages nobody could see froze every window: the background-window rebuild tax (2026-11-13)

The report, the same morning as §17: "We can't lock UI thread like that. I got thread locked again, see why"
(production 0.8.0.12, pid 114436, 928 live sessions).

### 18a. The evidence

- `stacksnap sample <pid> 8 100 <uiTid>` right after the lock: the UI thread at 78% of a core, in
  `AgentManagerContent::_RefreshFromRegistryEvent → _Refresh → _RebuildBoard → UIElementCollection::Clear` (the old
  cards' teardown, each through XAML's event table: `CEventManager::RemoveObject → xchainedmap::Remove`), in
  `_RebuildPlan`, and in §17's tab re-theme.
- hooks.log: `[manager] slow rebuild: 1.1–2.5 s (board cards=181 …)` about once a minute — at most one slow rebuild a
  minute is logged, and the registry-driven pacing allows one every 2× its cost (2.4–5 s).
- The process's top-level windows (EnumWindows, read-only): THREE windows titled "Agent Manager" — two MINIMIZED,
  one maximized on the same monitor at the same rectangle as the window the user worked in ("question"), so fully
  covered by it.

### 18b. Why

`SetLensVisible` means "this window's Agent Manager page is the window's content", not "someone can see it". A
page in a minimized window, or under another window, therefore rebuilt its whole board, tree and plan at every
registry change — with 928 live sessions, changes never stop — on the ONE UI thread all windows share, 1.1–2.5 s
each time (§15: every card destroyed and made again). The user's tab clicks and new tabs waited behind those
rebuilds in windows they WERE looking at.

### 18c. The fix (`AgentManagerContent.{h,cpp}`, `TerminalPage::WindowActivated`; no data member added)

- **The foreground gate:** `_Refresh` now treats a page in a window that is not the OS foreground window like a hidden
  one: `_refreshDirty = true`, no rebuild (it also re-judged the keep-awake hold until 2026-12-04, when the hold moved to
  the app-wide hub, AGENT_MANAGER.md *Keep Awake*: no page reads the fleet for it any more). The test is the existing
  `_windowForegroundProvider` (`GetForegroundWindow() == hwnd`, wired in `_WireAgentManagerContent` for the
  focus-steal fix). Every automatic trigger funnels through `_Refresh`: the registry notify and its trailing
  timer, the 30 s tick's fallback rebuild, `SetExternalClaudes`, `RefreshNow`, `ApplyExternalSettings`,
  `SetLensVisible(true)` in a background window. A click on the page always passes: it made the window the foreground
  window first. No provider (standalone, tests) = always foreground.
- **The catch-up:** `NoteWindowActivated(bool)`, called from `TerminalPage::WindowActivated`; on activation of a window
  whose page is on screen and owed a rebuild, it queues ONE `_Refresh` at Low dispatcher priority (the window's
  activation paints first), re-checks "still owed and on screen" when it runs, stamps the registry pacing after it,
  and contains its own failure (`[exc] AgentManagerContent window catch-up`).
- **The trade-off:** a Manager page in a background window shows the board as it was until its window is
  activated (a dashboard on a second monitor no longer updates by itself while you work in another window); the
  catch-up on activation is still one full rebuild.
- Checked without a build: `cl /Zs` of `AgentManagerContent.cpp` (PASS) and of `TerminalPage.cpp` (PASS from the
  header overlay, `zs_overlay.py` with BASE ad89700e3 — the plain run hits the known `cppwinrt_utils.h` path split),
  against the release worktree's PCH; a planted defect in the catch-up item fails at its line (C2039). The e2e
  driver focuses a window before it opens its Manager page (`ManagerPage.open`); a test that READS another window's
  board without focusing it would now see that board as it was — none was found, watch the next full run.

### 18d. What is left

- A rebuild still recreates every card (§15e 1–2: edit cards in place, virtualize), so a page in the FOREGROUND
  window keeps the 1–2.5 s rebuilds at fleet scale, and so does the one catch-up on activation.
- A page on screen in a visible but not active window (side by side, a second monitor) now goes stale until
  clicked; making rebuilds cheap is what would let it update live again.

## 19. Typing waited behind the observer lane: a scan of the bound-tab map for every tab (2026-11-15)

The report: "Why my mouse moves laggy, and keyboard delays input" (production 0.8.0.13, pid 18812, up since 2026-11-13
13:58; 4 windows of 745 + 181 + 47 + 7 tabs, 969 live sessions, ONE UI thread for all four). Measured read-only from
another session; nothing was suspended. The pointer itself is not Agentmaster's: Windows moves it on its raw input
thread, and Agentmaster is in no input hook chain. Everything the UI thread handles is: keys, clicks, scrolling, hover,
tab switches.

### 19a. The evidence

- **The stalls as the user feels them** (`tools/uistalls.cs`: `WM_NULL` to the largest window every 20 ms, 60 s, 1,836
  sends): p50 0.9 ms, p90 5 ms, p99 65 ms, max 166 ms; 54 sends over 16 ms, 20 over 50 ms, 5 over 100 ms; 2.0 s of the 60
  inside stalls over 50 ms. The worst came back about every 8 s (21.9, 29.9, 37.9, 46.1, 54.1 s into the run).
- **Where the UI thread's time went** (`stacksnap sample 18812 70 5 <uiTid>`: 4,445 samples, 952 busy, 223 ms/s):

  | Activity | Busy samples | Share of busy |
  |---|---|---|
  | XAML's frame tick (`CXcpDispatcher::Tick` → `NWDrawMainTree`: the composition-tree walk of all four windows) | 360 | 37.8 % |
  | The liveness probe's UI lanes (`dispatcher_handler` → `coroutine_handle::resume`) | 264 | 27.7 % |
  | – `_ObserverProbeImpl`: 63 `weak_ref<Tab>::get`, 40 `operator==`, 32 `IUnknown` dtor, 14 `Release`, 10 `Resolve` | 175 | 18.4 % |
  | – `_ScanPendingInputImpl`: 13 the full `SessionRegistry::Get`, 13 the dots color (`ResolveSessionColorHex` → `GetDirColor`) | 31 | 3.3 % |
  | – `_ReconcileClaudeTabsImpl`: 13 `LiveTabBindings`, 10 hash lookups | 29 | 3.0 % |
  | – `_ScanCacheWarmTabsImpl`: 13 `GetWithoutQueue` | 14 | 1.5 % |
  | – `_SweepClaudeLivenessImpl` 6, `_ScanInferredTabColorsImpl` 5, `_SidePanelPeriodicTickImpl` 3, `_PumpDraftRestoresImpl` 1 | 15 | 1.6 % |
  | `AgentManagerContent`'s own methods: `_RefreshTimingTexts` 7 (all of it the `SnapshotLive` copy), `_UpdateCardProgress` 4 (each bar's `RenderTransform` read), its 1 s timer 3 | ~14 | ~1.5 % |

  The linker folds identical function bodies, so a frame can carry another class's name: `AboutDialog`'s factory
  `Release` is the tabs' `Release`, and `implements<AgentManagerContent, IPaneContent>::QueryInterface` (23 samples) is
  the tabs' `QueryInterface` — 18 of its samples ran inside `_ObserverProbeImpl`, from `weak_ref::Resolve` and
  `operator==`. The first rundown's "AgentManagerContent 3.6 %" counted those, so most of it was the observer lane too.
- **A second sample at 20:50** (20 s, the same pid): the same shape — `_ObserverProbeImpl` 46 of 259 busy samples (18 %),
  the frame tick 43 % — while `uistalls` read p50 11 ms and p99 456 ms with the machine's CPU at ~50 %: a UI thread busy a
  quarter of the time that answers in 11 ms at the median is waiting for a core, the machine-wide part the rundown of that
  day kept apart from Agentmaster's own.
- **hooks.log, 11-13 13:58 → 11-15 19:44:** one `[ui-stall]` (~32 s, all four windows, 11-15 13:17; nothing sampled it),
  20 `[tab-switch-settle]` (idle again 0.75–4.3 s after a switch; 23 s once, at the restore), 5 `[tab-switch-slow]`
  (259–465 ms), one 1,063 ms `[manager] slow rebuild` (181 cards).

### 19b. Why

- **`_claudeTabs` maps session → weak tab**, so "which session does this tab host?" (`_ClaudeSessionForTab`, and the
  same loop inlined) walks the whole map: per entry a weak reference resolved, two COM objects compared (a
  QueryInterface on each side when the pointers differ) and both released.
- **`_ObserverProbeImpl` asked it for every tab of its window, twice per sweep:** PASS 1 for the roster, PASS 2 after
  the 300 ms settle, every ~2.5 s, in every window. The 745-tab window, with ~700 bound tabs, made ~745 × ~370 ≈ 275,000
  resolve-and-compare steps per pass (~170 ns each from the profile), so each pass was one dispatcher item of roughly
  45–50 ms, and every window's input waited behind it. §13g #8 named this fix on 2026-10-20 at ~700 tabs (then
  ~24 ms/s); at 980 tabs it cost ~41 ms/s.
- **The same per-tab scan ran in the window-record capture** (`_CaptureWindowRecord`), which follows EVERY tab switch by
  750 ms (`_OnTabSelectionChanged` → `_ScheduleWindowRecordSave`), plus a full `Get` per managed tab to read its kind and
  a copy of the observer's whole activity table for each shell tab without an OSC cwd. Estimated, not measured: ~50 ms
  per save in the 745-tab window, inside the busy time `[tab-switch-settle]` reports.
- **Smaller per-tab costs on the same thread:** `_ScanPendingInputImpl` made a full `Get` (the whole queue history) per
  tab, and its dots color, like the cache-warm scan's spark color, resolved through `GetDirColor`: a `dir-colors.json`
  stat and a copy of the whole color list per tab. `_RefreshPendingDotsContrast` made a full `Get` per bound tab on
  every tab switch.

### 19c. The fix (`AgentClaudeTabIndex.h`, `TerminalPage.AgentObserver.cpp`, `TerminalPage.AgentWindowRecord.cpp`, `AgentManagerContent.cpp`, `SessionRegistry`, the latency monitor; not built)

- **`AgentClaudeTabIndex`** (`AgentClaudeTabIndex.h`, header-only): a snapshot of `_claudeTabs` keyed by each tab's COM
  identity (its `IUnknown`), built in one pass. Each question costs one QueryInterface and one hash lookup. A tab listed
  under two ids answers with the first in the map's iteration order: the scan's answer. ⚠ A snapshot: a pass that
  changes `_claudeTabs` drops it after the change. It holds a reference to every keyed tab (so no freed address can
  answer for another tab), so it never lives across a `co_await`.
- **`_ObserverProbeImpl`:** PASS 1 builds one and resets it before the settle. PASS 2 builds one at its first question
  and drops it after `_BindClaudeSessionToTab` and `_ReconcileManagedCodex`, the two calls in the loop that can change
  `_claudeTabs`, so every answer equals the old scan's.
- **`_CaptureWindowRecord`:** one index; the kind through `SessionRegistry::GetKind` (new: the kind alone) instead of a
  full `Get`; the observer's shell cwds copied once per capture into a WT_SESSION → cwd map, the first row with a cwd
  winning as before.
- **`SessionRegistry::GetForCards`** (new): one record copied like the side panel's card list copies each of its records
  (no queue, no `lastAssistantText` / `recap` / `pendingPasteRefs`; `pendingInput` kept). `_ScanPendingInputImpl` and
  `_RefreshPendingDotsContrast` use it instead of `Get`, `_ScanCacheWarmTabsImpl` and the inferred-color candidate pass
  instead of `GetWithoutQueue`.
- **One folder-color snapshot per pass:** `_PendingDotsColorForTab` and `_CacheWarmSparkColorForTab` take a
  `LoadDirColorIndex()` snapshot as a new last parameter (null keeps the per-call read for a one-off pick); each pass
  reads it at the first tab that needs a color. All 9 `DirColorsFileStamp` samples of 19a came from
  `_PendingDotsColorForTab`.
- **The Agent Manager page's 30 s timing tick** (`AgentManagerContent::_RefreshTimingTexts`, which runs in every window
  whose page is its content): `SnapshotLiveForCards` instead of `SnapshotLive`. The tick reads the ids, the activity and
  creation stamps and `ServerCacheStillWarm`'s fields, all kept by the card list's copy; the full copy of every live
  session's queue history and texts was all of its 7 samples, ~40–50 ms per tick.
- **The latency monitor (the rundown's code fix #5): the stalls a key press feels, in hooks.log** (`UiLatency.h`, pure;
  `Engine.cpp` `RegisterUiLatencyPing` and its thread; `TerminalPage.AgentEngine.cpp` registers each window's ping beside
  its rescuer; LOGGING.md *hooks.log's three layers*). The `[ui-stall]` watchdog sees only 20 s or more, because its
  beats ride the ~2.5 s sweep. Now one engine thread SENDS a `WM_NULL` to each UI thread's message-only rescue window
  every 50 ms (`SMTO_NORMAL`) and times the answer on `QueryUnbiasedInterruptTime`. That clock skips sleep, so a check
  across a sleep never reads as a stall; it moves in timer ticks of ~15.6 ms, plenty for a 100 ms threshold. A minute
  that kept input waiting 100 ms or more writes one `[ui-latency]` line: the counts, the sum, the longest and each wait
  with its seconds before the line, so a periodic stall such as 19a's ~8 s reads as a period in the field. A wait of 1 s
  or more also writes its own line at once. A quiet minute writes nothing; windows that share a UI thread are checked
  once; the thread starts at the first window's registration (never in the harness or the CLI). A probe of the send
  (scratch, real window thread): a prompt answer read 0 ms, a 300 ms busy item 281 ms, a timeout `ERROR_TIMEOUT`, a
  destroyed window `ERROR_INVALID_WINDOW_HANDLE` at once. To a message-only window whose thread `IsHungAppWindow` called
  hung, `SMTO_ABORTIFHUNG` and `SMTO_ERRORONEXIT` still waited for the answer, so the documented early return of the
  former is not reliable either way.
- **Expected, to be measured after a build:** `_ObserverProbeImpl` from ~41 ms/s to a few ms/s, and its two items per
  sweep in the 745-tab window from ~45–50 ms each to a few ms; the 50–166 ms stalls that came with the sweeps should
  mostly go. What stays is §19d.
- **Checked without a build:** `cl /Zs` against the release worktree's PCH (`Q:\tmp\am-release-wt`, ad89700e3) of
  `TerminalPage.AgentObserver.cpp`, `TerminalPage.AgentWindowRecord.cpp`, `TerminalPage.AgentSidePanel.cpp`,
  `TerminalPage.AgentEngine.cpp`, `AgentManagerContent.cpp` and `SessionRegistry.cpp`: PASS; `SessionRegistry.cpp` with
  agentmaster-cli's `/W4 /WX` line: PASS; for the latency monitor, `AgentMaster\Engine.cpp` too (PASS). Nine planted
  defects fail at their line (PASS 1, PASS 2, a coroutine of another lane, a plain function, file scope, the registry, the
  Manager page's timing tick, the monitor's tally call, the window's ping). The m5 harness, isolated: 13,285 checks, the 3
  known `TestTaskbarBadge` failures; the new `GetForCards` / `GetKind` checks pass (`TestRegistryLeanReads`), and so do the
  17 of `TestUiLatencyTally` (the exact summary line, the 1 s line, "<timeout>+", both caps, a clock that goes back).
  `UiLatency.h` also compiled clean at `/W4 /WX` with the `/we` list in the scratch probe.

### 19d. What is left

- **XAML's frame tick, ~84 ms/s** (37.8 % of busy): any property change in any window starts a frame that walks all four
  windows' composition trees; the sources of the changes are not identified (§13b).
- **`_ReconcileClaudeTabsImpl`:** every window copies every live session's binding (`LiveTabBindings`: id, folder,
  token) each sweep and lowercases each token, to keep the few its own tabs host; a registry read that returns only the
  bindings of the window's tokens would cut it.
- **The Agent Manager rebuild** in the window you work in (§15e, §18d).
- **The Agent Manager page's two timers ignore where the page is seen:** the Waiting-for-you countdown
  (`_UpdateCardProgress`, every 1 s) reads and scales each bar even while the page is hidden (4 samples in 19a; a
  `_lensVisible` gate would skip it), and the 30 s timing tick runs for a page in a background or minimized window
  (§18's foreground gate covers `_Refresh` only). Each is small now; neither was changed.
- **The engine threads** (`stacksnap top`, 10 s: `SessionScanner` 84 ms/s, the Telegram bot's tick 59 ms/s,
  `ProcessObserver` 56 ms/s) never block input, but they take CPU from a machine whose load already lengthens every
  wait (19a's second sample); their per-session copies are §13g #5–#7.
- **The ~8 s period of the worst stalls** is not explained (a sweep runs every ~2.5 s, and some lanes throttle inside;
  no timer in the code has that period, and the 20 s taskbar-preview capture runs on a worker). The `[ui-latency]` lines'
  offsets will show whether a period survives the build; if one does, a timed trace (ETW) of the UI thread is next.
- **`_ClaudeSessionForTab` per tab remains** in loops a user starts: Close All's two loops (`TabManagement.cpp`),
  Deactivate's batch (`TerminalPage.AgentSessions.cpp`) and `_ReapplyManagedTabColors` (a color-mode change), one
  quadratic pass per action; and the first sweep after a restore asks it once per newly armed tab tooltip
  (`_ArmTabAgentToolTipHover`'s `justWired`), once per window.

### 19e. Check after the build

- `stacksnap sample <pid> 60 5 <uiTid>`: `_ObserverProbeImpl` well under 1 % of busy samples (was 18.4 %), and no
  `weak_ref<Tab>::get` beneath it.
- `dotnet run tools/uistalls.cs -- <pid> 60 20` at a quiet moment (machine CPU low) in the same fleet: compare p99, max
  and the sends over 50 ms with 19a.
- `rg -n "tab-switch-settle" <profile>/hooks.log` after a few switches in the biggest window: shorter than 19a's.
- `rg -n "ui-latency" <profile>/hooks.log`: one `monitor armed` line per start, then a line only for a minute that kept
  input waiting 100 ms or more; their counts and offsets are the field version of 19a's numbers (and of its ~8 s period).

### 19f. How it was measured

```bash
# The UI thread: the process's first thread
pwsh -NoProfile -Command "(Get-Process -Id <pid>).Threads | Sort-Object StartTime | Select -First 1 Id"
dotnet run tools/uistalls.cs -- <pid> 60 20        # the stalls a key press waits behind (read-only)
./stacksnap.exe sample <pid> 70 5 <uiTid>          # §13h for the setup; never suspends a thread
rg -n "ui-latency|ui-stall|tab-switch-settle|tab-switch-slow|slow rebuild" <profile>/hooks.log   # [ui-latency]: once built
```

## 20. Production 0.8.0.21, read-only: what the UI thread does, and what can leave it (2026-12-04)

The owner's "go over the stats of production (read-only): perf problems, UI thread lags, long running code we can move out
of the UI thread". Production 0.8.0.21 (pid 35340, up since 13:16), 4 windows, 1,196 tabs (960 in one window), 8 running
Claude sessions, the Telegram bot on. Nothing was changed, suspended or injected; findings only (§20j is the list).

### 20a. How it was measured

- `stacksnap sample` of the UI thread (tid 30572, the `[ui-latency]` lines' "UI thread") for 15 minutes, 14:10:17–14:25:26,
  with the build's PDBs (`x20261204-2`'s symbols zip, fetched from worker2's API onto Q:), plus stacksnap's new `.timeline`
  output: each sample's wall-clock time, so a moment hooks.log stamped can be matched to its stacks (`tools/cpuhunt/tlan.py`,
  `under.py`, `around.py`). `tools/uistalls.cs` sent WM_NULL every 20 ms over the same 15 minutes; `stacksnap top` named
  the threads; `tools/perfwatch/lagmine.py` read the 16 runs of hooks.log since the latency monitor (§19).
- ⚠ That run sampled every ~16 ms: `Sleep(4)` rounded up to the 15.6-ms tick, and Windows did not honor `timeBeginPeriod`
  for most of it. stacksnap now waits on a high-resolution waitable timer (every 4–6 ms in a 30-s check). The owner was
  mostly away: three tab switches (small windows), ~20 window activations, a notification card's click, mouse movement
  14:15–14:21. The tab switch in the big window and the Agent Manager page were not caught live; §20h has their history.

### 20b. At rest: fine

- The UI thread: 6.6 % of a core (65.8 ms/s) over the 15 minutes, 7.7 % of the samples busy. WM_NULL round trips: p50
  0.6 ms, p90 1.4, p99 8.9, max 98; 7 of 28,959 over 50 ms, none over 100. `[ui-latency]`: no minute with a wait of
  100 ms or more in the window; five since the start (the longest 1,386 ms at the process's start).
- The engine threads, off the UI thread (`stacksnap top`, 10 s): the Telegram tick 23 ms/s, the scanner 19, the observer
  16, the fleet writer 6, the latency monitor 3.

### 20c. Where the UI thread's busy time goes (the 15 minutes)

| Entry | % of busy | ms/s |
|---|---|---|
| XAML's frame walk (`CXcpBrowserHost::OnTick`) | 21.0 | 16.1 |
| XAML input routing (pointer moves, keys) | 13.1 | 10.1 |
| the message loop, kernel calls, Windows' shcore thread hook (unnamed "other") | ~20 | ~15 |
| `_ReconcileClaudeTabsImpl` | 3.5 | 2.7 |
| `_ScanPendingInputImpl` | 2.4 | 1.9 |
| `_ObserverProbeImpl` | 2.3 | 1.8 |
| `_SweepClaudeLivenessImpl` | 1.4 | 1.0 |
| the re-theme (`_updateThemeColors` + `_ApplyTabThemeColorsChunk`) | 1.6 | 1.2, in bursts |
| the side panel's tick, the cache-warm and inferred-color scans, registry notes | ~2.3 | ~1.8 |

Busy stretches of 40 ms or more: 444, most of them mouse-move stretches (§20f); of our lanes, the observer probe 22, the
liveness sweep 21, the reconcile 19, the pending-input scan 12, the re-theme 8.

### 20d. Every tab switch and window activation re-themes every tab

- `_UpdatedSelectedTab` (every tab switch) and `WindowActivated` (every focus change of a window) call
  `_updateThemeColors()`, which runs `rootPane->UpdateResources(_paneResources)` for EVERY tab at once, then queues
  `Tab::ThemeColor` for every tab in chunks (`_ApplyTabThemeColorsChunk`).
- `Tab::_ApplyTabColorOnUIThread` constructs its eight `SolidColorBrush`es — `Media::SolidColorBrush b{}` creates the
  object — BEFORE the output-equality gate of §17 (0f014a873). An unchanged tab still makes and destroys eight brushes, and
  each destroy is a `CEventManager::RemoveObject`: a linear search of XAML's process-wide event table (§15c). Under
  `_ApplyTabThemeColorsChunk`, 69 % of the samples are that removal.
- Measured: 20 such events in the six active minutes, each ~50–100 ms of UI time (3–6 samples at ~16 ms); in the
  960-tab window each one makes and destroys ~7,700 brushes, and an Alt+Tab pays it twice (the window losing focus and the
  one gaining it). The history of the switch's content-swap lap (median 232 ms in run 13, §20h) fits.
- Fix (on the UI thread; nothing to move, the work is waste): the brushes after the gate (the colors before it are plain
  values); in `_updateThemeColors`, skip both per-tab loops when the window's inputs equal the last apply's (the row color,
  the two tab theme colors evaluated over the focused content's brush, the requested theme, `_activated`); and
  `UpdateResources` only when `_paneResources` changed.
- **Done in code 2026-12-04 (the owner's pick "Both fixes"; NOT BUILT, no purge — no header changed):**
  - `Tab::_ApplyTabColorOnUIThread` works on plain color values up to its output-equality gate and makes its eight
    brushes after it: an Alt+Tab that changes no font pick makes no XAML object.
  - `TerminalPage::_updatePaneResources` keeps the brush objects the panes hold while their color and opacity are
    unchanged (a brush made from a color only when it changes; a resource brush kept when it paints alike).
  - `Pane::UpdateResources` skips its `UpdateVisuals` when handed the three brush objects it already holds (an identity
    compare) and still visits its children: a new pane starts with none, so its first push always applies, and every
    other border change (focus, broadcast, a split) calls `UpdateVisuals` itself.
  - Not done (the owner's "Both fixes", not "Both + skip the batch"): the window-level key that would skip queuing the
    per-tab `ThemeColor` calls; `Tab::ThemeColor`'s own input gate already returns at once for a colored tab whose inputs
    did not change.
  - Checked: `cl /Zs` against the TerminalApp PCH — `Pane.cpp` clean; `Tab.cpp` only HEAD's own projection error (a newer
    IDL member); `TerminalPage.cpp` compiled as an overlay on the check tree's own copy (the plain run stops in the old
    projection before line 5400), clean; a planted error was reported at its line in each of the three.
  - After the build: `under.py` on a recording with Alt+Tabs — no `CSolidColorBrush` destruction under
    `_ApplyTabThemeColorsChunk`, and the re-theme events a few ms each instead of 50–100 ms.

### 20e. The periodic lanes: data work that can leave the UI thread

Each wakes every ~2.5 s on the UI thread and walks every bound tab of its window (~960 in the big one):

- `_ReconcileClaudeTabsImpl` (2.7 ms/s; 19 bursts of 40 ms or more): half in `SessionRegistry::LiveTabBindings` — every
  live session's id, folder and token copied and hashed into maps (§19d) — then a pane walk per tab that formats each
  connection's id (`GuidToPlainString`).
- `_ObserverProbeImpl` (1.8 ms/s; 22 bursts): `ProcessObserver::Activity` copies every tab's activity row each probe
  (25 %), `GuidToPlainString` per tab (14 %).
- `_SweepClaudeLivenessImpl` (1.0 ms/s; 21 bursts): a pane walk and a `GuidToPlainString` per tab, the registry's lock per
  tab (`SetStarted`, which writes nothing when unchanged).
- `_ScanPendingInputImpl` (1.9 ms/s; 12 bursts): `GetForCards` per tab (39 %, a lean copy each), and `LoadDirColorIndex`
  reading and parsing dir-colors.json again every pass (14 %).
- Smaller: `_ScanCacheWarmTabsImpl` and `_ScanInferredTabColorsImpl` (`GetForCards` per tab), `_SidePanelPeriodicTickImpl`.

Fix directions: (1) a per-window tab table kept on the UI thread at add / remove / bind (tab → session id, the WT_SESSION
string, the shell pid, a weak control), so no lane walks panes or formats a GUID per tick; (2) each lane computes on a
worker from that table's snapshot and the registry's shared lean copies (`SharedLiveForCards`, PRESSURE_POINTS.md item 6)
and posts back only the tabs whose UI must change — the UI thread keeps the XAML writes and the terminal-buffer reads,
which concern started tabs only (8 today); (3) the folder colors cached by the file's stamp.

**Done in code 2026-12-04 (the owner's pick "Move the lanes to a worker"; NOT BUILT — a PURGE: `TerminalPage.h` gained
members):** `TerminalPage.AgentLanes.cpp` runs the four lanes as ONE tick (`_RunAgentLanesTick`, from the scanner's
liveness probe in place of the four calls):

1. **UI thread, cheap.** The heartbeat (`NoteUiHeartbeat`) and the note belt; the **tab table** (`_laneTabs`: each tab's
   terminal panes in `WalkTree` order — the connection, its lowercased WT_SESSION formatted once per connection object,
   the shell pid) brought up to date by `_LaneRefreshTable`: only the tabs an event marked (`_LaneMarkTabDirty` from
   `_activePaneChanged`), every tab after `_tabs.VectorChanged`, a connection swap (the two restarts and upstream's) or
   the deactivate's content swap (`_LaneMarkAllDirty`), and every 30 s (the belt); one pass over `_claudeTabs` (each bound
   session's tab key and whether the reconcile would call it set up, and the hover-arm self-heal).
2. **Worker** (`winrt::resume_background`): the panes' connection states (an atomic in the connection), the ConPTY
   shell pids, the registry's `SharedLiveForCards` (one shared pointer per session, no per-tab copy); the decisions over
   plain facts (`AgentMaster/TabLanes.h`, the old rules, pinned by `TestTabLanes`): started changes and deaths
   (`JudgeLiveness`), adoption candidates, the pending scan's sorting (not Claude / swap / restore pending / not started /
   started); the roster published to the observer (`PublishRoster` locks).
3. **UI thread, rare.** Only what changed: every adoption re-checked against `_claudeTabs`; every started change and
   death re-judged over a LIVE walk of that one tab (`_LaneLiveFacts`, the controls' own states) before
   `SetStarted` / the archive (`_LaneArchiveDead`, the sweep's block moved unchanged); a box state set to Unknown only
   after the control is seen not started; a not-started tab's dots painted only when they change (`_laneDotsApplied`;
   every 30 s all of them, the belt for a recolor nobody repainted); the started sessions' input boxes read as before
   (`_PendingScanStarted`, the old per-session body moved unchanged). A stale table can delay an action by a tick, never
   cause a wrong one.
4. **The probe's settle and its copies of the observer's tables** (and the two maps built from them, rows moved, not
   copied) on the worker, then the bind pass on the UI thread (`_ObserverProbeBindPass`, the old second pass; the External
   census pushed first, as before).

The tick never stacks (`_laneTickInFlight`; a tick asked for meanwhile — the Manager's refresh, which now calls
`_ObserverProbe` → `_RunAgentLanesTick` — runs once more after it), and its whole body after the latch runs in one `try`,
so a throw anywhere is logged and the latch still clears. The worker never touches a Tab, a control or XAML; the tick's
frame ends on the UI thread. Kept on the UI thread: the cache-warm and inferred-color scans and the side panel's tick
(not among the four).

Checked without a build: the engine harness on a Q: copy — 17,046 checks, `TestTabLanes` all passing, only the 3 known
TaskbarBadge failures; `cl /Zs` of `TerminalPage.AgentLanes.cpp` (0 errors; three planted errors — the tick, the moved
pending read, the moved bind pass — each reported), `TerminalPage.AgentObserver.cpp`, `.AgentEngine.cpp` and
`.AgentSessions.cpp` (0 errors each), `TerminalPage.cpp` (only HEAD's own 83 old-projection errors; a planted error at
the `_activePaneChanged` mark reported; the restart mark lies past the old projection's reach and was read by hand).
After the build: `tlan.py` on a recording — `_RunAgentLanesTickImpl` a fraction of the old four lanes' ~10 ms/s and no
40-ms+ burst from them; hooks.log keeps its `[reconcile]`, `[liveness] dead -> archived`, `[pending]` and `[discover]`
lines as before (a session's death still archives within a tick or two; a new claude still binds).

### 20f. Moving the mouse

- While the pointer moves over a window, the UI thread runs at up to ~60 % duty, in stretches of 0.3–1 s (the longest
  "bursts" of §20c); a key still gets through between two moves (uistalls' maximum, 98 ms).
- 86 % of input routing is XAML raising each `PointerMoved` to a handler:
  `CEventManager::RaiseRoutedEventBubbling → CXcpBrowserHost::SyncScriptCallbackRequest → SendMessageW` to XAML's own
  window, mostly kernel time, with Windows' shcore thread hook (`CThreadHook::s_CallWndProc`) in every sent message's
  path. Every handler on the pointer's bubble path costs one such SendMessage per move (no third-party hook DLL is loaded:
  only NVIDIA's, Notepad++'s shell extension and Windows' `wtdccm.dll`).
- Over a terminal the path holds three: the terminal's own (`TermControl::_PointerMovedHandler`, 7.7 % of input), the side
  panel's collapsed-card watch on `ContentArea` (handledEventsToo, raised even with the panel expanded, where it only tests
  a flag) and the auto-hide tab row's on the root grid (`_AutoHideOnPointerMoved`, 5.7 %: `GetCurrentPoint(element)` makes
  and destroys a transform object — another event-table search — plus two pointer kernel calls, every move).
- Fix directions: one shared handler for the two Agentmaster watches, attached only while one of them needs it (a
  collapsed panel; auto-hide on and the row away); positions from `GetCurrentPoint(nullptr)` or the cursor, the device
  rects cached.

**Done in code 2026-12-04 (the owner's pick "The loop feeds both watches", over "the loop feeds the row, the panel
watches only when collapsed", "attach each watch only while needed" and "leave it"; NOT BUILT — IDL and `TerminalPage.h`
members: a PURGE, which item 2 needs anyway):** neither watch has a XAML `PointerMoved` handler on the pointer's path any
more. The app's main message loop already retrieved every `WM_POINTERUPDATE` (upstream shows a hidden cursor again from
it); it now hands each one, before `DispatchMessage`, to the window it belongs to:

- `WindowEmperor::_routeLoopPointerMove` — `GetAncestor(msg.hwnd, GA_ROOT)` against each `AppHost`'s window (upstream's
  `_dispatchSpecialKey` mapping, without its fallback) → `AppHost::OnLoopPointerMove`.
- The tab row: `NonClientIslandWindow::AutoHideOnLoopPointerMove` → `_AutoHideOnMove`, the rule the XAML path used, now
  shared by both and asking the device (`IslandWindow::PointerIsTouch`, the mouse's id remembered) and the position
  (`IslandWindow::IslandDipsFromScreen`) only when needed — a row that is out costs a move nothing.
- The side panel's card: while the panel is collapsed the page says so (`ContentPointerMovesWanted` +
  `ContentPointerMovesWantedChanged`, new in `TerminalPage.idl` / `TerminalWindow.idl`), and the AppHost hands each move to
  `TerminalPage::ContentPointerMoved` in island DIPs; the page subtracts the content area's cached origin and judges it
  (`_SidePanelStripJudge`, shared with the press path). Its press handler stays XAML but is attached only while collapsed.
- The XAML move handlers stay as a FALLBACK: attached until the loop's first move for that window reaches them, which
  removes them (`RemoveHandler` with the boxed object; logged once per window as `[tabrow] the message loop feeds the
  pointer moves`). A window whose moves never reached the loop would keep today's behavior.
- Behavior kept, with one difference: the loop sees moves the old ancestor handlers never heard (over a popup above the
  content, over the floating tab row) — the card's zone is the content's edge, so it changes nothing that matters.

Proven first in a real island under a real mouse (`tools/xaml-pointer-watch-probe`, a disposable Windows desktop on
worker2, 2026-12-04): the loop retrieved all 2,130 moves, each addressed to `Windows.UI.Input.InputSite.WindowClass`
under the probe's top-level window; the loop's island DIPs matched XAML's `GetCurrentPoint(nullptr)` 930/930 (worst
0.02 DIP), and through a cached offset `GetCurrentPoint(element)` 930/930; `RemoveHandler` took the handler off the
path (with its own box, and even with a new box of the same delegate) and a re-add brought it back. Per move, in that VM:
312 µs with the terminal's handler and two ancestor watches, 186 µs with the terminal's alone, 179 µs with none — each
ancestor watch 60–90 µs, the terminal's own plain handler ~7 µs.

Checked without a build: `cl /Zs` of `IslandWindow.cpp`, `NonClientIslandWindow.cpp`, `TerminalPage.AgentSidePanel.cpp`
and `TerminalWindow.cpp` (0 errors each; planted errors in the new template, the loop lambda, the DIP helper, the loop
entry and the attach/detach each reported, and nothing else); `WindowEmperor.cpp` and `AppHost.cpp` add only the errors
of the worktree's old `TerminalApp` projection, which lacks the three new `TerminalWindow` members (they exist once the
IDL compiles). After the build: hooks.log's `[tabrow] the message loop feeds the pointer moves` once per window; the
auto-hidden row still comes out at the top and the collapsed card at the edge; a stack recording while the mouse moves
over a terminal shows no `_AutoHideOnPointerMoved` / `_SidePanelStripOnPointer` raise per move and a lower input share.

### 20g. The frame walk

- 16 ms/s at rest; 80 % in `HWCompTreeNodeWinRT::UpdateTreeChildren` — XAML's walk of the WinRT visuals hosted under its
  elements (our Composition-API dots, sparks, rings and status glyphs: `SetElementChildVisual`), iterating each one's
  children and their hit-test visibility every frame, across all four windows. Each hosted visual is paid every frame:
  fewer of them (one shared host per strip or list, detached while still) and fewer property changes at rest lower it. What
  starts each frame at rest is still unmeasured (§19d).
- **Measured before the pick (2026-12-04, the same 15-minute recording, read only):** the frame tick 895 of 55,625 samples
  (16 ms/s, 21 % of the UI thread's busy time at rest). Of the 720 samples that reached `UpdateTreeChildren`: 57 % iterate a
  node's WinRT child-visual list (`VisualIterator`, `VisualCollection`, `get_Children`), 16 % update ScrollViewers'
  DirectManipulation hit-test visuals (`UpdateDManipHitTestVisual`), 10 % the walk itself, 6 % reference counting, 4 % the
  pixel-snapping check, 3 % `IsVisible`. So the cost is the per-node walk, spread over every node — no single hot spot —
  and the nodes' owners were last counted in October (§13c), before the side panel was virtualized. Two sources were
  known from the code: `AgentEmberSparks` kept its container attached for the rest of the run once a crown had been warm
  (every tab header and side-panel card that ever had a warm cache), and every window's hidden Agent Manager page kept its
  1-s Waiting-for-you countdown rescaling bars (§19d).
- **The owner's pick:** "Trim the known + census the build" (over "A + the ▸ buttons as glyphs", "Census production
  first", "Leave it").
- **Done in code 2026-12-04, not built (PURGE: `AgentEmberSparks` gained a member, held by value in `TabHeaderControl` and
  `AgentStatusGlyph`):** `AgentEmberSparks::Stop` detaches the container from its host (`SetElementChildVisual(host,
  nullptr)`) after hiding the embers, and `Start` hangs the same container back (nothing rebuilt); the Agent Manager page's
  `_SyncProgressTimer` runs the drainer only while the page is on screen, and `SetLensVisible` calls it at every show and
  hide (a show paints the fractions of now; contained). Nothing changes on screen. Checked: `cl /Zs` of the touched units
  with the app's flags.
- **After the build — the census that decides the rest:** on the new build (it also carries items 1–6), at rest for 60 s
  in the big window: (1) `stacksnap sample <pid> 60 4 <uiTid>` → the frame tick's ms/s against this section's 16 ms/s;
  (2) a full dump through `tools/leakhunt` (heapcensus, `segheap.py --blocks-out`, then `xamltree.py nodes`) → every
  composition node by owner (tab items' rounded templates, ScrollViewers, the summary's ▸ buttons, our glyphs); the dump
  holds the environment's secrets, so it is deleted right after. The next fix is chosen from that table.

### 20h. The history (hooks.log, 16 runs since 2026-11-16; `lagmine.py`)

- 1,025 waits of 1 s or more. 760 had nothing logged around them (only stack samples can name them); among the rest the
  Agent Manager page's show (30 waits, 110 s, up to 8.7 s) and its rebuilds (23), bind/adopt storms (25, most of them
  0.8.0.20's loop) and `[fleet]` (5, up to 7.9 s).
- The Agent Manager page's `slow rebuild` lines: 780, median 1.55 s, p90 3.3 s, max 35.6 s — every window frozen
  meanwhile (§15; fix directions §15e).
- Slow tab switches (250 ms or more): 475, median 377 ms, the content swap the largest lap in 290 of them; settles of
  750 ms or more: 1,513, median 1.2 s, p90 5.2 s.
- The latest whole 0.8.0.19 run (12-03 19:11 → 12-04 12:47): 132 waits of 100 ms or more, 8 of 1 s or more.

### 20i. Also on the UI thread (small at rest, on the action paths)

- `AppendStateLog` opens, writes and closes hooks.log for every line, under one process-wide mutex: a UI-thread log line
  waits for any worker's line and pays the open and the close (Defender scans at close). A background writer (a queue and
  one thread holding the handle) takes the file off every caller; the logs' move to SQLite (PRESSURE_POINTS.md item 8)
  would start there.
  - **Measured before the pick (2026-12-04, on the owner's PC, C++, 2 × 2,000 lines of ~110 bytes, Defender on):** today
    131–133 µs a line (the same for a 60 MB file); a Win32 open + write + close per line 119–125 µs (so the open and the
    close are ~90 % of it, the C runtime's stream ~7 %); ONE append handle kept open 2.5–2.7 µs; a writer thread's caller
    3.0 µs while the writer sleeps (waking it is a system call too) and 0.12 µs while it is busy, the line landing 12 µs
    (median) to ~1 ms later. Production's share: 1 of 55,625 UI-thread samples at rest (15 minutes of 0.8.0.21), but 29
    of 159 (18 %) in 0.8.0.20's bind loop, most of them in the open and the close. Three writers appended to hooks.log in
    one process, each with its own lock, through the C runtime's seek-then-write append.
  - **Done in code 2026-12-04, not built (no purge):** the owner's pick "Keep the logs open" (over "A writer thread",
    "The logs into SQLite now", "Leave it"), with "allow reading while we hold open". `AgentMaster/LogAppender.h`
    (LOGGING.md *How a line is written*): one `FILE_APPEND_DATA` handle per log file, shared for reading, writing and
    deleting, written synchronously (a line is in the file when the call returns: nothing traded on a crash), closed by a
    thread-pool timer after 250 ms of quiet (chosen from production's own gaps: held ~2 % of the time, 6.8 % of lines
    reopen; 2 s would hold it 10.6 %) or at once when the timer's check finds the file renamed or deleted under it. One
    appender per module: the DLL's `AppendStateLog` and its startup timer share one; the EXE's startup timer has its
    own; every append is atomic. Readers that share writing (every reader in the repo) read it while it is held; one
    that refuses to (.NET's `File.ReadAllText`) is refused only while it is held. Checked: `cl /Zs` with the app's own
    recorded flags (`/W3 /WX /sdl /permissive- /GR-`) of `ClaudeSpawn.cpp` and `Engine.cpp` (each with a planted
    `static_assert` reported), the harness's flags with errors planted in the appender's `Append` and `_Sweep` (both
    reported, nothing else), the EXE's `IslandWindow.cpp` clean and `WindowEmperor.cpp` / `AppHost.cpp` /
    `TerminalPage.cpp` with exactly HEAD's errors (the scratch worktree's older projection); the harness on a Q: copy:
    17,175 checks, the 3 known TaskbarBadge failures only; `TestLogAppender` alone 28 of 28, six runs in a row and four
    processes at once on one shared log (every line whole).
  - **After the build:** hooks.log's lines keep coming with their stamps; a [nav] storm (a Home in the big window, a
    restore) shows no AppendStateLog frames worth counting in a stacksnap recording; `Get-Content -Wait hooks.log` and
    the e2e driver read it while the app runs; Explorer deletes hooks.log while the app runs and a new one starts within
    a second.
- The tab trail's save writes its JSON on the UI thread (`HubSaveIfDirty → SaveTabTrail`, seen at a switch);
  `DeriveSessionTitle → LoadAppSettings` reads settings.json per bind; the side panel's summary builds a whole new
  `AgentTabOverlay` (the badge and the summary panel: the conversation as XAML) at each session change
  (`_SidePanelBindSummary`).
  - **Measured before the pick (2026-12-04, read only):** besides the new overlay per switch (~120 XAML objects made and
    ~120 destroyed, est. 10–25 ms in the 960-tab window: a badge, a copy menu and a restart row the side panel never
    shows, then the rows — production's tabs hold a median of 3 prompts, p90 11), the never-shown badge is rebuilt at
    every change of the shown session, and the summary re-analyzes a GROWN transcript from its first byte at every 5-s
    tick and change — in every window whose side panel shows a running session (collapsed or not), and in every tab
    badge made this run (`showSummaryPanel` defaults on; a hidden tab's 5-s timer keeps running). The whole-file
    analysis at `/O2` on production's transcripts: 4.7 MB 134 ms, 11.7 MB 140 ms, 47.6 MB 1.3 s (the session the
    big window shows), 105 MB 2.5 s, 458 MB 20.3 s — a running big session kept a core busy per consumer. The
    process-wide cache held 4 transcripts.
  - **The owner's pick:** "A + incremental analysis" (over "One overlay, rebound + paced", "Only stop the waste",
    "Leave it").
  - **The engine half — done in code 2026-12-04, not built (no purge):** the analysis is INCREMENTAL
    (`IncrementalTranscriptAnalysis`, `ProcessInspect.h`; TAB_OVERLAY.md §13e). The three walks of the old analyzer were
    moved, verbatim, into per-line pieces — `BranchGraph` (`TranscriptStore.h`: ActiveBranchUuids' graph, fed line by
    line; uuids NUMBERED so its walk is integers), `TranscriptSegmentAccumulator` and `SummaryLineAccumulator`
    (`ProcessInspect.Content.cpp`) — and the classic analysis is now their composition (`AnalyzeSessionTranscriptClassic`).
    The cache (12 transcripts, ~192 MB for the kept analyses, none above ~96 MB) keeps each transcript's analysis and
    feeds it only the complete lines added since, after proving every earlier line keeps its live-branch verdict; it
    starts over on a rewind, a replaced / shrunk / rewritten file or a changed question-tool list, and holds back up to
    64 lines at a `last-prompt` marker written before its message (194 of 10,070 markers in the 460 MB transcript; fed
    in between they forced two whole passes). Measured at a 150-line cadence on real transcripts: per update 20–30 ms
    (45 MB: 31 ms vs a 2.0 s whole pass; 105 MB: 23 ms vs 2.5 s; 464 MB: 32 ms vs 11.4 s — the whole pass itself 1.7×
    faster than before), 96–99 % of updates incremental; the 464 MB transcript's kept state 17 MB. Checked: the OLD
    analyzer (a `/O2` build before the change) and the new one agree field by field on 152 real transcripts (64 KB to
    160 MB, subagents included); 140 of them grown in steps (line cuts, a mid-line cut, a cut before a newline): every
    update equal to the classic analysis of what it consumed; `TestIncrementalSummaryAnalysis` (25 checks); the harness
    17,200 checks, the 3 known TaskbarBadge failures only; `cl /Zs` of both files with the app's and the CLI's recorded
    flags (planted controls reported).
  - **The UI half — done in code 2026-12-04, not built (PURGE: `AgentTabOverlay.h` data members):** the rest of option A.
    - **One summary overlay per window, rebound** (SIDE_PANEL.md §3): the side panel's overlay is SUMMARY-ONLY
      (`AgentTabOverlay(SummaryOnly)`: no badge rows, copy menu or restart row are built, and a registry notify refreshes
      only the summary) and is made once; every later bind `RebindSummary`s it — the observer moves to the new id,
      every per-session fact resets, the body clears, the new session renders as a first load; a generation number
      drops the completion of a load started for the previous session (and leaves the new load's latch alone). A
      switch makes only the new session's rows instead of a whole overlay (~120 objects made + ~120 destroyed).
    - **Sleep while unseen, for every summary panel** (TAB_OVERLAY.md §13e *The view and the pacing*): each panel has a
      view (`SetSummaryView`, the pure rules in `AgentMaster/SummaryPacing.h`). Unseen — a badge whose tab is not the
      selected one or under the Agent Manager page, the side panel's while it is collapsed or under the Sessions page,
      any in a minimized window — sleeps: no 5-s timer (its tick stat'ed the transcript on this UI thread), no registry
      copy, no load; the move back into view catches up at once. This goes past the option's wording on purpose: the
      option named the side panel, and the same waste ran in every tab badge made this run (showSummaryPanel is on by
      default), so the badges sleep by the same rule.
    - **Pacing:** a grown transcript is analyzed again at most every max(5 s, 4 × the last analysis) in the active window
      and max(30 s, 4 × …) in a background one (from the analysis's end: ≤ ~20 % of a core); the UI thread starts no
      load for a growth already seen inside its gap, the worker defers one it finds (`DecideSummaryLoad`); forced renders
      never wait. An analysis of ≥ 1 s logs `[summary] <sid8> analysis took N ms`.
    - The page tells the views: `_SyncOverlayFocusToTab` (every switch), `_AttachClaudeOverlay` (before `Initialize`),
      `WindowActivated` / `WindowVisibilityChanged` → `_SyncSummaryViews` (`_WindowSummaryView`: minimized = Unseen, not
      active = Background), the side panel's collapse and the Sessions page's show / hide / dismiss / restore
      (`_SidePanelSyncSummaryView`).
    - Checked: `TestSummaryPacing` (64 checks: the gaps, both decisions, a simulated panel over a fake clock — the 5-s
      cadence, ≤ 25 % busy with 20-s analyses, 30 s in the background, nothing while Unseen, the unpaced catch-up) at
      `/W4`, with eight mutants of the rules each caught; `cl /Zs` of the eight touched units with the app's flags.
    - **After the build:** in the big window, a tab switch with the side panel open shows the new session's summary at
      once and no `AgentTabOverlay` construction in a stacksnap recording; collapse the panel and a running session's
      transcript is no longer stat'ed every 5 s (Process Monitor on the transcript); a hidden tab's badge has no ticking
      timer; Alt+Tab away from a window whose panel shows a running session — its summary updates about every 30 s.

### 20j. The list (each item the owner's pick; all eight done in code, not built — one purged build carries them)

| # | What | Where it would run | What it buys | Size |
|---|---|---|---|---|
| 1 | The re-theme: brushes after the gate; skip a window whose inputs did not change — **done in code (§20d), not built** | the UI thread, waste removed | every switch and Alt+Tab of the 960-tab window: ~50–100+ ms → ~0 | small |
| 2 | The periodic lanes: a tab table + the lanes' data work on a worker — **done in code (§20e), not built, PURGE** | a worker | ~10 ms/s and ~75 bursts of 40 ms+ per 15 minutes off the UI thread | medium–large |
| 3 | The pointer watches: fed by the message loop, no XAML move handler on the pointer's path — **done in code (§20f), not built, PURGE** | the UI thread, fewer raises | two SendMessage raises fewer per mouse move over a terminal | small–medium |
| 4 | The Agent Manager page: edit in place / virtualize (§15e) — **done in code (§15e "Done in code"), not built, PURGE** | the UI thread, waste removed | Home: a 1.55-s median freeze → small | large |
| 5 | The logs: keep each file open (the owner's pick over a background writer) — **done in code (§20i), not built** | the caller, waste removed | a line 132 µs → 2.6 µs, still in the file when the call returns; a storm's 18 % → ~0.4 % | small |
| 6 | The side panel's summary: one overlay, rebound — the owner's pick "A + incremental analysis"; **done in code (§20i: the incremental analysis, then the rebound summary-only overlay, every summary panel's sleep while unseen and the pacing), not built, PURGE** | the UI thread + the workers | one overlay build fewer per switch; a growing transcript's re-analysis from O(size) to O(growth); no timer, stat or load for an unseen panel | medium–large |
| 7 | The frame walk: fewer hosted visuals — the owner's pick "Trim the known + census the build"; **the two known sources done in code (§20g: still crowns detach their embers, a hidden Agent Manager page stops its countdown), not built, PURGE; the census runs on the new build** | the UI thread | part of 16 ms/s at rest; the census names the rest | small (+ the census) |
| 8 | The tab badge's rows: row 1's parts and row 3's runs kept and written only when they move — found after the list, measured (~0.07 ms/s at rest, 4 of 55,625 samples; a global-pause click rebuilt every badge's row), the owner's pick "Edit the rows in place"; **done in code (TAB_OVERLAY.md §13m), not built, PURGE** | the UI thread, waste removed | 7–11 elements fewer per repaint of every badge, shown or not; the shown tab's row no longer rebuilt at every update of a running turn | small–medium |

### 20k. How to measure again

```bash
# the PDBs of the build production runs (a build-server layout has none): its symbols zip, onto Q:, then unzip *.pdb
# stacksnap in a scratch folder with the SDK's dbghelp.dll + symsrv.dll beside it (§13h)
STACKSNAP_SYMSRV='Q:\buildserver\out\<id>\symbols;srv*Q:\symcache*https://msdl.microsoft.com/download/symbols' \
  ./stacksnap.exe sample <pid> 900 4 <uiTid>         # writes stacksnap_<pid>_<tid>.folded and .timeline
python -I tools/cpuhunt/tlan.py stacksnap_<pid>_<tid>.timeline <hooks lines of that day>
python -I tools/cpuhunt/under.py stacksnap_<pid>_<tid>.timeline "_ApplyTabThemeColorsChunk"
python -I tools/cpuhunt/around.py stacksnap_<pid>_<tid>.timeline <HH:MM:SS.mmm of a [nav] line>
dotnet run tools/uistalls.cs -- <pid> 900 20
python -I tools/perfwatch/lagmine.py <profile>/hooks.log lag.tsv
```
