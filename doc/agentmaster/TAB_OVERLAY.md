# Agentmaster — Tab Overlay (the per-session "link badge")

> A small, glanceable HUD pinned to the **top-right of every Claude session tab's terminal**,
> showing the **connection between that tab and Agentmaster**: its hook-driven status, whether
> (and how) Prompt Queue Runner is driving it, and what's queued — with on-demand controls. This is the
> per-tab counterpart to the Agent Manager page's Triage Board: the Board is the *fleet* view; this is
> the *here-and-now* view, visible while you actually work inside a session.
> Companions: [`DESIGN.md`](./DESIGN.md) · [`IMPLEMENTATION.md`](./IMPLEMENTATION.md) ·
> [`HOOKS.md`](./HOOKS.md) · [`PERSISTENCE.md`](./PERSISTENCE.md).

---

> **Status — SHIPPED, and beyond this design.** Phase 1 (the badge) and Phase 2 (hover-expand +
> controls) shipped, plus substantial additions this design did not foresee: the badge now shows on
> **every classified tab** (a dim `○ <kind> · unlinked` *observe badge* — `pwsh` / `cmd` /
> unprompted-`claude` / `codex` — that flips in place as activity changes, **not** "no badge" as §8
> originally said); its **row 1** now reads `status · actions · autorunner · queue`, with **link state
> surfaced only when *not* linked** (a linked tab's badge already implies the link), over a dim **second
> `<workdir>/<branch>` row** and a **third `⏳ <next queued prompt, ≤300 chars>` row** (§13i); the always-shown row-1 **action cluster** is a **folder Open-Path + a copy
> menu** (Session Id / Path / Branch / the current unsent prompt / the real Claude·Codex launch CLI /
> Summary / the Transcript ▸ levels Default · Max · Full · Compact · Minimal, with a
> chime) **+ a pencil** that toggles a **second overlay, the SUMMARY PANEL**. The Observer's `model ·
> effort · kind` enrichment feeds the Manager cards / summary panel / observe badge (no longer the
> linked badge's strip). A matching **tab-strip status dot**
> rides every tab header. These are written up in **§13** below; [`../../CLAUDE.md`](../../CLAUDE.md)
> is the authoritative current behavior.

## 1. The two asks (verbatim)

1. **Phase 1 — the badge.** *"Each tab in Agentmaster must get an overlay on the top-right side,
   small font, summarizing the connection between this tab and the Agentmaster. This way the user
   can see if Agentmaster is handling — or how it's handling — the queued messages, autorunner
   mode, and whatever fits well there."*
2. **Phase 2 — the controls.** *"Later on: add buttons to the tab overlay for autorunner control,
   show/hide the queued messages, and whatever fits well there."*

This document finalizes both, plus a small Phase 3 of deferred ideas.

## 2. Decisions (locked)

| Decision | Choice | Notes |
| --- | --- | --- |
| **Resting content** | **1 compact line** | `◐ waiting · Full · ⏳3` — state + autorunner mode + Pending count (link state shows **only when *not* linked**; §13h). |
| **Interaction** | **Dim, expand on hover/click** | Resting badge is dim + compact; hover (or click) expands a panel with buttons + a queue peek. |
| **Phase-2 buttons** | Prompt Queue Runner toggle · Send next now (!) · Show/hide queued · Jump to Manager | The toggle flips Paused ↔ Auto. (A Confirm / Skip pair appeared **contextually** in the SemiAuto mode; it went away with that mode on 2026-10-09.) |
| **Default visibility** | **On, dim until hover** | ~55 % opacity at rest, 1.0 on pointer-over; a Settings-cog toggle (`showTabOverlay`) turns it off. |

Everything below is the implementation of these four choices.

## 3. The "connection" the badge surfaces

The whole point is to make the **tab ⇄ Agentmaster relationship** legible at a glance. Three
orthogonal facts, all already in the model:

### 3a. Link state — *can* Agentmaster act here?
Derived from whether a stdin **injector is bound** to the session id (Correctness Rule #3, #9):

| Link state | When | Badge mark | Controls |
| --- | --- | --- | --- |
| **Managed** | We launched it (`_LaunchClaudeSession`) | *(none — a linked badge's presence implies the link; §13h)* | full |
| **Adopted + bound** | Hand-typed `claude`, correlated to its ConPTY (`_AdoptExternalSession`) | *(none — implied)* | full |
| **Observe-only** | `external` session with no matching connection (a `claude` hosted outside this app) | `observe` / `unlinked` (text) | disabled, with a tooltip |

Source of truth: a new `SessionRegistry::HasInjector(id) const` (trivial — the map already
exists at `_injectors`). The overlay reads it on each refresh. *Don't* key this off
`SessionInfo::external` alone — an adopted session is `external==true` yet fully controllable
once bound.

### 3b. Prompt Queue Runner relationship — *how* is it driving?
From `SessionInfo::autorunner.mode`. The expanded panel spells out the relationship in words so
"how is it handling this" is unambiguous:

| Mode (stored word) | Chip | Meaning |
| --- | --- | --- |
| `Off` | `Paused` (gray) | Nothing is sent by itself. The queue waits for Send now, or for a switch to Auto. |
| `Full` | `Auto` (green) | The next queued prompt goes out by itself when the session is ready. |
| `Off` with an interrupt hold | `Paused → Auto` (green) | The user pressed Esc. The runner returns to Auto on the user's next message (DELIVERY.md §14). |
| `Off` with an error hold | `Paused → Auto` (green) | The session stopped on an error. The runner returns to Auto once the session works again (DELIVERY.md §22). |
| `Off` after an undelivered prompt | `Paused` (goldenrod) | A queued prompt did not reach Claude as a message of its own. The runner stays Paused until the user switches it back (DELIVERY.md §22). |

A pause the runner made by itself also says why at the top of the chip's tooltip (`RunnerPauseReason`; `_shown.pauseCause`
keeps the tooltip from being rewritten while the reason stands).

The chip words come from the one table `AutorunnerModeDisplayName`; the stored words, the logs and
the CLI keep `Off` / `Full`. A third mode, `SemiAuto` (chip `Semi`: "Agentmaster proposes the next
prompt; you confirm"), was removed on 2026-10-09 (DELIVERY.md §17.4). A stored `SemiAuto` loads as
`Off`. The chip is shown in every build since the same day (before: dev-or-debug only).

**The global pause** (2026-10-09, NOT BUILT yet; DELIVERY.md §17.3). While the Agent Manager toolbar's
"Pause Prompt Queue Runner" is on, the chip reads `<current> (Off globally)`:

| Session's own mode | Chip while the pause is on |
| --- | --- |
| Auto | `Auto (Off globally)` |
| Paused | `Paused (Off globally)` |
| Paused by an interrupt hold or an error hold | `Paused → Auto (Off globally)` |

- The mode word keeps its color. ` (Off globally)` follows in gray (`kOffGloballySuffix`).
- The session's own mode is kept. A click on the chip still switches it.
- The chip's tooltip starts with the pause and names where to end it (the Manager toolbar).
- The wording is the user's. It says "Off", because "Paused" is the word for a session's own mode.

Plus the transient annotations that explain *why nothing is moving right now*:
`held: question`
(`lastMessageWasQuestion` + the question-guard), the global pause (the ` (Off globally)` suffix above;
the design seed called it `⏸ paused`), and the
backstop `n/maxAutoSends`. An `error` state (Crimson) signals a `stopOnError` halt, and the chip beside it says that the
halt ends with the error (`Paused → Auto`).

### 3c. Status — *what* is the session doing?
The hook-driven `SessionState`, color-matched **exactly** to the Triage Board so the two views
speak one language. Reuse the existing `StateColor` / `StateGlyph` / `StateLabel` palette
(`AgentManagerContent.cpp:59-117`):

```
Idle ○ Gray   Running ● DodgerBlue   WaitingForInput ◐ Goldenrod
NeedsApproval ⚠ OrangeRed   Error ✕ Crimson   Done ✓ MediumSeaGreen
```

## 4. Visual spec

### Resting (1 compact line, dim)
```
 terminal output…       ┌────────────────────────────────┐
 > _                    │ ◐ waiting · Full · ⏳3 · ⛓linked │   ← ~55% opacity
                        └────────────────────────────────┘
```
> *As shipped (§13h): a **linked** badge omits the `⛓linked` mark (its presence implies the link) and
> drops `model·effort`, so the resting line reads `◐ waiting · Full · ⏳3`; the `observe` / `unlinked`
> text appears only on a non-linked badge.*

### Expanded (hover or click)
```
                        ┌─────────────────────────────────┐
                        │ ◐ waiting · Full        ⛓ linked │
                        │ Agentmaster auto-sends on turn-  │
                        │ complete.                        │
                        │ ⏳ 3 queued · next: "run tests"  │
                        │ ┌─────────────────────────────┐  │   ← queue peek
                        │ │ ⏳ run tests                 │  │     (toggled by
                        │ │ ⏳ commit                    │  │      [Queue])
                        │ │ ⛔ deploy (held: question)   │  │
                        │ └─────────────────────────────┘  │
                        │ [Auto: Full] [Send !] [Queue]    │
                        │ [Jump to Manager]                │
                        └─────────────────────────────────┘
```

Placement & feel:
- **Top-right**, with a **~20 px right margin** so it clears the terminal's vertical scrollbar
  (the `ScrollBarSize` is 16 — see `TermControl.xaml`). A small top margin (~4 px).
- **Theme-aware** brushes pulled from `Application::Current().Resources()` like the Manager
  (`UnfocusedBorderBrush` background, subtle border, rounded corners ~4 px). Monochrome
  geometric glyphs only (the set above) — **no wide color emoji**, to match the Manager and
  render cleanly in Cascadia.
- **Opacity:** 0.55 at rest, 1.0 on `PointerEntered`, back to 0.55 on `PointerExited` (skip the
  fade while expanded/pinned). Small font (~11–12 px).
- **Hit-testing:** the resting badge is click-through-friendly except its own bounds; the
  expanded panel captures taps (a handled `Tapped`, like the Manager's modal cards) so a click
  inside it never reaches the terminal. The badge **never takes keyboard focus** — it must not
  steal focus from the ConPTY (no `IsTabStop`).

## 5. Where it attaches (visual-tree seam)

A terminal pane is `Pane::_borderFirst.Child(_content.GetRoot())`, and for a terminal
`TerminalPaneContent::GetRoot()` returns the **bare `TermControl`** (`TerminalPaneContent.cpp:51`).
To float a HUD over it we wrap that control:

- **`TerminalPaneContent::GetRoot()` returns a cached `Grid { _control, _overlaySlot }`** instead
  of the bare control. `_control` fills the cell; `_overlaySlot` (a `ContentControl` /
  `Border`, `HorizontalAlignment=Right`, `VerticalAlignment=Top`) sits on top, **empty and
  `Collapsed` by default** → **zero visual change for non-Claude panes**.
- This wrapper **travels with the content** across split / zoom / re-parent (Pane re-reads
  `_content.GetRoot()` at `Pane.cpp:1454, 1958`) — unlike appending to `Pane::_root`, which is
  rebuilt on split and would orphan the overlay.
- A non-projected setter `TerminalPaneContent::SetAgentOverlay(FrameworkElement)` fills the slot
  (and toggles its visibility). It is called via `winrt::get_self<implementation::TerminalPaneContent>(…)`
  — **no `.idl` / MIDL change** (same trick as `_GetTabImpl`; mirrors the "no `.idl`" note in
  IMPLEMENTATION.md §Integration).

> **Why always-wrap (even non-Claude panes):** adoption. A hand-typed `claude` starts life in an
> ordinary `+` tab whose pane is a plain `TerminalPaneContent`. Because the slot is *already
> present*, `_AdoptExternalSession` can drop the badge in with `SetAgentOverlay(...)` and **no
> re-parenting**. The cost is one lightweight `Grid` + one `Collapsed` element per terminal pane
> — negligible.

Risk to verify on first build: the extra `Grid` must not disturb `TermControl` sizing
(it is `Stretch`/`Stretch`, so it fills), the SwapChainPanel, or drag-drop (`DragOver`/`Drop`
are handlers *on the control*, unaffected). Low risk, but it touches every terminal pane, so
sanity-check a vanilla split/zoom.

## 6. Who builds & owns it — `AgentTabOverlay`

A **new additive control**, `src/cascadia/TerminalApp/AgentTabOverlay.{h,cpp}`, built
**imperatively** (no IDL/XAML markup), exactly like `AgentManagerContent`. It is **not** an
`IPaneContent` — it's a plain `FrameworkElement`-producing helper the app installs into the
pane's overlay slot.

Session knowledge stays in the **app layer** (`TerminalPage`), never in the generic
`TerminalPaneContent`. The page constructs an `AgentTabOverlay` and wires it at the two seams
that already establish a managed session:

- **`_LaunchClaudeSession(dir, title, restored)`** — after `_CreateNewTabFromPane` + the
  `_claudeTabs[id] = tab` mapping (`TerminalPage.cpp:1099-1103`), reach the new pane's
  `TerminalPaneContent` and `SetAgentOverlay(overlay)`.
- **`_AdoptExternalSession`** — it already has the matching `TerminalPaneContent` in hand
  (`term` at `TerminalPage.cpp:1740`); install the overlay there once bound.

The overlay's wiring mirrors `_WireAgentManagerContent` (reuse, don't duplicate, the existing
seams):

| Overlay needs | Wired to | Reuses |
| --- | --- | --- |
| `sessionId` | set at construction | — |
| read state/queue/mode | shared `SessionRegistry` (`SetRegistry`) | same `shared_ptr` as the Manager |
| **Prompt Queue Runner toggle** | registry `Update` of `autorunner.mode` (`Off` ⇄ `Full`, shown Paused ⇄ Auto) | logic of `AgentManagerContent::_CycleAutorunner` |
| **Send next now (!)** | page callback `sendNextNow(id)` | the Manager's `_DoSendNow` inject path (atomic mark-Sent — Rule #4) |
| ~~**Confirm / Skip**~~ | removed on 2026-10-09 with the SemiAuto mode (it was a page callback → `Scheduler::Confirm(id, bool)`) | — |
| **Jump to Manager** | page callback: focus `_managerTab` + `AgentManagerContent::SelectSession(id)` (new public entry) | the inverse of `_ActivateClaudeSession` |
| link state | `SessionRegistry::HasInjector(id)` (new) | — |
| global pause | pushed in, not pulled: `AgentTabOverlay::SetGlobalPauseShown(bool)`. `_AttachClaudeOverlay` seeds it from `_scheduler->GlobalPaused()`, and the window's global-pause listener re-applies it to every badge (`TerminalPage::_ApplyGlobalPauseShown`). The design seed planned a provider `() -> _scheduler->GlobalPaused()`. | the listener behind the Manager's Pause button (DELIVERY.md §17.3) |

> Switching the Prompt Queue Runner to `Full` (Auto) while the session sits `Idle`/`WaitingForInput`
> naturally kicks the plan: the registry `Update` fires observers → the scheduler's `OnObserved`
> requests an advance (the same change-driven start that lets idle plans begin — Correctness
> Rule #1). No special-casing needed in the overlay.

## 7. Live updates

Mirror the Manager's proven pattern (`AgentManagerContent.cpp:390-416`) but **id-filtered** and
**self-detaching**:

- On `SetRegistry`, `AddObserver([weak, disp, myId](const SessionInfo& s, HookEvent){ if (s.id==myId) disp.TryEnqueue(refresh); })`. Keep the returned `ObserverToken`; **`RemoveObserver` on teardown** (the overlay's `Close`/dtor) — same discipline as the Manager lens (Rule #10), so a closed tab's badge never pins a dead `DispatcherQueue`.
- N sessions ⇒ N observers, each doing an O(1) id check per change — fine at this scale.
- **Global pause** is scheduler state, not a registry event, so no session notify carries it. Since
  2026-10-09 (written that day, NOT BUILT yet) the page **tells every linked overlay** when the pause
  changes. The scheduler calls each window's global-pause listener, the listener hops to the window's
  UI thread, and `TerminalPage::_ApplyGlobalPauseShown` re-reads `GlobalPaused()` and calls
  `SetGlobalPauseShown` on each overlay in `_claudeOverlays`. The overlay stores the value and
  re-renders, so the ` (Off globally)` suffix appears at once, not on the next session event. A new
  overlay is seeded in `_AttachClaudeOverlay`. (The design seed planned a provider that each refresh
  would read, and a `⏸ paused` mark.)
- Refresh is **snapshot-driven** (rebuild the line from `registry->Get(id)`), like the Manager —
  no incremental diffing.

## 8. Scope — which tabs get a badge

| Tab | Badge? |
| --- | --- |
| Managed Claude **or Codex** session (launched / restored) | **Yes** (full linked badge) |
| Adopted Claude session — bound | **Yes** (full) |
| Adopted Claude session — observe-only | **Yes** (observe style, controls disabled) |
| Plain terminal (`pwsh`, `cmd`), a started-but-unprompted `claude`, or an external `codex` | **Yes — a dim `○ <kind> · unlinked` observe badge** that flips kind in place as activity changes, and is promoted to the full linked badge the instant a `claude` resolves a conversation id. *(Originally "No — slot stays empty"; superseded — see §13a.)* |
| The Agent Manager page | **No** (it *is* the manager — a page behind the tab strip's Home button, not a tab; `AgentManagerContent`, not a `TerminalPaneContent`) |

When a session is **archived in place** by the liveness sweep (claude exited, tab left open —
the lanes tick's `_LaneArchiveDead`), the record flips `live=false` and the injector unbinds; the badge
refreshes to a muted `done · not linked` (or hides) so a dead tab doesn't look live.

## 9. Settings — the off switch

Add one field to `AppSettings` (`SessionModels.h`):

```cpp
bool showTabOverlay{ true }; // ON => show the per-tab link badge; default reproduces "always on"
```

Wiring (all existing seams):
- (De)serialize in `Json.h` / `Persistence` (a missing key ⇒ `true`, the no-op default — matches
  the "every default reproduces prior behavior" rule for `settings.json`).
- A `ToggleSwitch _setShowTabOverlay` in the Settings cog overlay (`_BuildSettingsOverlay` /
  `_ShowSettings` / `_SaveSettings`), labeled "Show per-tab status badge."
- On change, the page applies it to every open overlay (show/hide) — same fan-out as the global
  pause nudge.

## 10. Phasing

- **Phase 1 — read-only badge.** §5 attach seam + §6 `AgentTabOverlay` (compact 1-line:
  state + mode + Pending count + link mark) + §7 live updates + §8 scope + §9 off-switch +
  dim-until-hover. Delivers ask #1.
- **Phase 2 — expand + controls.** Hover/click expand → next-prompt preview + the four buttons
  (Prompt Queue Runner cycle, Send now, Queue peek, Jump to Manager) + contextual Confirm / Skip. Delivers
  ask #2.
- **Phase 3 — deferred.** Approve / Deny on `NeedsApproval` (today approvals go through the
  in-terminal y/n; surfacing them on the badge means building a separate approval path — no Approval
  Policy is implemented yet; `ApprovalPolicy` is only a persisted placeholder — never the prompt
  queue, Rule #1); a live transcript "peek" (`SessionInfo::lastAssistantText`, already
  captured by the scanner); a per-session pause distinct from global pause.

## 11. Correctness rules to respect (do not regress)

- **#1** Prompt Queue Runner readiness / question-guard / approval routing — the overlay only *reflects*
  scheduler state and *requests* the same actions the Manager does; it never invents a new send
  path. Approve/Deny stays out of the prompt queue.
- **#2** A badge button **never** writes a stray CR. "Send now" goes through the inject path that
  marks `Sent` atomically; "Jump to Manager" only focuses a tab.
- **#3 / #9** Control is bound to the **session id** with a real injector; observe-only sessions
  show disabled controls and never bind "the active tab."
- **#4** "Send now" is idempotent (atomic mark-`Sent` before inject) — reuse `_DoSendNow`.
- **#7** Everything shown is **hook-derived** (`SessionState`, queue) — never scraped from the
  Ink TUI.
- **#10** The overlay detaches its registry observer on teardown (token discipline), like the
  Manager lens on the shared (process-wide) engine.
- **#11 / #12** The badge **reads** title/color but is not a second source of truth for either;
  it doesn't rename or recolor.

## 12. New / touched files (summary)

| File | Change |
| --- | --- |
| `AgentTabOverlay.{h,cpp}` | **new** — the imperative badge control (Phase 1 + 2). |
| `TerminalPaneContent.{h,cpp}` | small touch — `GetRoot()` returns the wrapper `Grid`; add non-projected `SetAgentOverlay(...)`. |
| `TerminalPage.{h,cpp}` | install + wire the overlay in `_LaunchClaudeSession` / `_AdoptExternalSession`; the `sendNextNow` / `jumpToManager` callbacks; global-pause + setting fan-out. |
| `AgentMaster/SessionRegistry.{h,cpp}` | add `bool HasInjector(const std::wstring&) const`. |
| `AgentManagerContent.{h,cpp}` | add public `SelectSession(id)` (Jump-to-Manager target); a `_setShowTabOverlay` toggle in the cog. |
| `AgentMaster/SessionModels.h` + `Json.h`/`Persistence` | `AppSettings::showTabOverlay` (+ (de)serialize). |
| `TerminalAppLib.vcxproj` | register `AgentTabOverlay.{h,cpp}`. |
| this doc + `CLAUDE.md` / `DESIGN.md` index links | docs. |

## 13. Shipped additions beyond the original design

The badge shipped (Phase 1 + 2) and then grew well past this spec. The sections above are the design
seed; this section records what actually ships today (authoritative: [`../../CLAUDE.md`](../../CLAUDE.md)).

### 13a. An observe badge on *every* classified tab (supersedes §8's "No")
A non-bound tab is no longer badge-less. The `_ObserverProbe` UI lane reads the Fleet Observer's
correlation/activity tables and shows a registry-LESS **observe badge** — `○ <kind> · unlinked`
(`pwsh` / `cmd` / `codex` / a `claude` that is started-but-not-yet-prompted, §11d-style) — via
`AgentTabOverlay::ShowActivity`. It **flips kind in place** as the tab's activity changes (a `pwsh`
tab → `claude` the moment you run it) and is **promoted** to the bound linked badge the instant a
claude resolves a conversation id (its first prompt). `_DropPendingOverlay` collapses/releases it
when the tab binds, the agent exits, or the tab leaves the window's roster.

### 13b. Enrichment + Codex
The Fleet Observer's **`model · effort · kind`** enrichment (O6) feeds the Manager cards, the summary
panel, and the observe badge (`○ codex · <model>`) — but the linked badge's row 1 itself was
**decluttered** to `status · actions · autorunner · queue` (`model · effort` was dropped from the strip;
§13h). A managed **Codex** session wears the full badge at its 3-state floor (Running / Waiting / Idle —
Codex has no hook-derived NeedsApproval/Error via PULL); an external codex shows `○ codex · <model>`.

### 13c. Second row — `<workdir folder>/<branch>`
The linked badge carries a dim second line (`AgentTabOverlay::_subline`) — the session's root
working-dir folder + its **live** git branch (`ReadGitBranchForDir`, read from `.git/HEAD`, handling
a worktree/submodule `.git` FILE + a detached HEAD → short SHA; distinct from a transcript's
historical first-seen branch). Hidden when there is no dir/branch, and on observe badges.

### 13d. **Action buttons** (row 1, after the status block) — Open Path + copy menu
A linked badge's action buttons are **always visible** (no longer hover-only): they sit in **row 1,
immediately right of the status part** (so the strip reads `status → folder · mail · copy · pencil →
autorunner · queue`): a **folder** button (Open Path → the working dir via `explorer.exe`, off-thread) +
a **mail** button (queue the unsent draft — §13j) + a **copy
menu** + a **pencil**. The copy menu yields `Session Id` ·
`Copy Path` · `Copy Branch Name` · **`Copy Current Prompt`** (the UNSENT draft in the input box —
Claude only; read LIVE from the buffer, falling back to the observer's recorded draft, see below) ·
`Claude Launch CLI` · `Codex Launch CLI` (each the **REAL** full
command — the live process commandline from the PEB, or the builder Launch/Restore would use, *not*
a toy `--resume <id>`) · `Summary` (the full textual session box) · **`Transcript ▸`** — a submenu of
five detail levels, **Default · Max · Full · Compact · Minimal**, each copying the conversation as
Markdown, turn by turn (`AgentMaster/TranscriptTurns.{h,cpp}`, a C++ port of the am-agentmaster-cli
skill's `transcript_turns.py` v9, so the app and the skill copy the same text): **Minimal** = your
messages and each turn's final reply; **Compact** = + where the context was compacted, your answers to
the agent's questions, the slash commands you ran, each subagent's brief and report; **Default** = +
every tool call on one line with how it ended, and the agent's remarks between calls; **Full** = + the
exact command under each Bash call, the first line each call returned, how long each call took; **Max**
= + the full content of every file the agent wrote and a stats line per turn. The sessions this one was
forked or plan-restarted from are rendered too (one history, numbered as one conversation), and so is
an entry per subagent / teammate it spawned. Copy-menu codes **9-13** (`[nav] copy transcript-<level>`
+ a `[transcript] <sid8> copy <level>: chars=N rendered in Xms` mechanism line), rendered off-thread;
every copy menu builds the submenu from the ONE shared `kTranscriptCopyMenu` table
(`AgentCopyActions.h`). A Codex rollout has no turns view, so its levels fall back to the plain-text
readers: Minimal / Compact copy the per-turn `❯ user + ● final reply` brief
(`ReadConversationFollowupText`), Default / Full / Max the whole conversation text
(`ReadConversationText`). The submenu replaced the flat `Transcript` (code 5, `ReadConversationText`)
and `Transcript Followup` (code 8) items; both codes still work for any caller. The submenu's FIRST item
is **`Show`** (then a separator, then the five levels): it opens the transcript in the window-level
reading view instead of copying it — TRANSCRIPT_OVERLAY.md (the overlay fires the page-wired
`SetShowTranscriptHandler`; the summary panel's right-click menu offers the same as **Show Transcript**,
below Copy Summary). Every copy / Open Path plays a
short confirmation chime (`PlaySoundW`). Built only for a LINKED session (never an observe badge); the
buttons stay laid out, while the whole badge is dim at rest and brightens on hover.

**`Copy Current Prompt`** (PENDING_INPUT.md §8) is the one item with two sources, resolved by the pure
`PickCurrentPromptText`: a **LIVE** read of the input box off the terminal buffer this instant
(`TerminalPage::_ReadLiveDraftForSession` → `ControlCore::ReadPendingInputDraft`, wired into the overlay
as `SetLiveDraftHandler`, fully wrapped so *not hosted here / dormant / torn down / threw* all read as
`""`), else the **observer's** recorded `SessionInfo::pendingInput` (one scan tick old, or the persisted
memory across a restart). It copies the draft **verbatim and whole** (multi-line included); with neither
source it copies nothing and does not chime, logging `[pending] <sid8> copy current prompt: nothing`.
The same item, code `7`, is offered by all three copy menus (this one, the Manager's Copy submenu, the WT
tab menu's `Copy >`) through the one shared `CopySessionField`.

### 13e. The SUMMARY PANEL (the pencil → a second overlay)
The pencil toggles a **second overlay** stacked **below the badge** (`TerminalPaneContent::SetAgentSummaryOverlay`,
capped to ≤20 % of the pane width), shown while the **GLOBAL** `AppSettings.showSummaryPanel` is on
(default ON; the pencil hands off to `TerminalPage::_ToggleSummaryPanel` — a freshest-disk
read-modify-write + a live broadcast to every linked overlay in the window; the cog Save preserves
it). It renders the `~/.claude/hooks/session-end.js` box — a faithful C++ port in
`ProcessInspect::AnalyzeSessionTranscript` (user messages [deduped, noise-filtered via
`SeIsCommandNoise`; a message typed **while claude was working** is listed too, at the point the turn
took it — claude stores it as a `queued_command` attachment, never as a user line, so before
2026-10-03 the summary silently dropped it (SESSIONS.md §3)], files read / **created** / edited — each listed by **basename**, except that a
file inside the session **scratchpad** (`<temp>\claude\<encoded-cwd>\<session-id>\scratchpad\…`, the
exact Claude Code layout; any session's) reads **`scratchpad/<basename>`** and sorts LAST in its list
(`SeSummaryFileLabel` / `SeSummaryLabelLess`), so a scratch file is never confused with a repo file of
the same name — sessions write to the scratchpad constantly, and a bare `complex_nan_act.cs` could not
say which one was touched; a repo folder merely NAMED scratchpad stays a bare basename —, branch,
first/last timestamps, tasks, plan
signals, parent/plan) — analyzed **off-thread** (`_LoadSummaryAsync`) and reloaded only when the
transcript **mtime grows** (a quiet tab costs one `GetFileAttributesEx`). **The analysis is incremental**
(UI_THREAD.md §20i, item 6): the process-wide cache (12 transcripts, within ~192 MB) keeps each whole-file analysis
(`IncrementalTranscriptAnalysis`: the live-branch graph `BranchGraph`, the compaction segments, the main pass's lists),
and a grown transcript feeds it only its new complete lines — a 460 MB running session costs ~30 ms per growth instead
of an 11–20 s whole pass (45–105 MB ones: 20–30 ms instead of 2–2.5 s). Its answer is exactly the classic three-walk
analysis (`AnalyzeSessionTranscriptClassic`) of the lines it fed: it starts over from the first byte when the new lines
change an earlier line's live-branch verdict (a double-ESC rewind), when the file was replaced, shrank or changed under
the fed end, or when the question-tool list changed; it leaves an unterminated last line, and a run of at most 64 lines
from a `last-prompt` marker written before its message (Claude Code writes some 6–15 lines early), for the next growth;
an unterminated last line that already parses is answered by one classic pass. Measured on this PC's transcripts at a
150-line cadence: 96–99 % of updates incremental; 152 transcripts identical to the old analyzer, field by field
(`TestIncrementalSummaryAnalysis` holds the rule).

**The view and the pacing** (UI_THREAD.md §20i item 6, the owner's pick "A + incremental analysis"; NOT BUILT yet;
the rules are pure in `AgentMaster/SummaryPacing.h`, `TestSummaryPacing`). Every summary panel — each tab badge's and the
side panel's — has a VIEW the page gives it (`AgentTabOverlay::SetSummaryView`):
- **Unseen** — nobody can see it: its tab is not the selected one, the Agent Manager page covers the window, the window
  is minimized (for the side panel also: collapsed, or under the Sessions page). The panel **sleeps**: its 5-s timer
  stops (no times-line stat on the UI thread), and every refresh — a registry notify, the page's kick, a flag broadcast —
  returns at once, before even the registry copy. Before, every badge made this run kept its timer and its re-analyses
  for as long as the process lived, hidden or not. The move back into view **catches up**: the times line redraws and one
  load runs at once, never paced (a quiet transcript costs one stat).
- **Foreground** — on screen in the active window: a GROWN transcript is analyzed again at most every **max(5 s, 4 × the
  last analysis)**, counted from that analysis's end, so one analysis keeps at most ~20 % of a core busy whatever the
  transcript's size (with the incremental analysis an update is ~30 ms, so a running session keeps its 5-s refresh; a
  start-over of a 460 MB transcript, ~11 s, then waits ~45 s).
- **Background** — on screen in another window: at most every **max(30 s, 4 × the last analysis)**.
The split: the UI thread decides whether a request starts a load at all (`DecideSummaryRefresh`: a growth already seen
and still inside its gap starts none, so a turn's burst of notifies costs nothing); the worker decides after its stat
whether the load analyzes or **defers** (`DecideSummaryLoad`) — a deferral keeps the rendered content AND write time, so
the next check sees the growth again, and the panel's first timer tick past the gap analyzes it. A forced render — the
session's first load, a wrap / truncate / ⏮ change, the ↻ button, a rebind — never waits. A request that lands while a
load runs is re-run by that load's completion (a catch-up stays a catch-up). An analysis of 1 s or more writes one
`[summary] <sid8> analysis took N ms: its panel re-analyzes a growing transcript at most every M s` line in hooks.log.
Who tells the view: `TerminalPage::_SyncOverlayFocusToTab` (every tab switch: the selected tab's badge takes the window's
view, every other one Unseen), `_AttachClaudeOverlay` (before `Initialize`, so a badge made for a hidden tab starts
asleep), `WindowActivated` / `WindowVisibilityChanged` → `_SyncSummaryViews` (the window's view: `_WindowSummaryView`),
and the side panel's own triggers (SIDE_PANEL.md §3). A new overlay starts Foreground, the behavior before the views.

The displayed panel is a
**TRIMMED** view (omits what the badge already shows); the copy menu's `Summary` yields the COMPLETE
box. A live **times bar** ticks *age · last user msg · last activity*. It is **resizable** (left /
bottom / corner grips; size persisted GLOBALLY as pane fractions, or Shift-drag for a per-tab
ephemeral size), with a **wrap-line toggle** (↵: literal `\n` vs real newlines) and a **truncate
toggle** (…: cap long messages, default ON) at the right of the times bar — both GLOBAL + persisted.
Section separators fill border-to-border (a `StackPanel` of monospace `TextBlock`s interleaved with
full-width `Border` rules driven by a `\x1F` sentinel). The `* item` LISTS (Files Created / Edited /
Read, Skills Loaded — any section whose first line is a bare `<Label>:` header, `IsSummaryListHeader`, which
calls the rule the rich hover card shares, `SummaryLineIsListHeader` in `SummaryConversation.h`)
render **NoWrap + clipped** at the panel edge (`TextTrimming::Clip`, no ellipsis) instead of wrapping: a
long file name in a narrow panel used to break into `*` over `myfile.txt`, doubling the list's height;
now each item keeps its single line and runs off the right edge (widen the panel to see more; the text
is whole for selection / the copied Summary). Every other line — headers, Tasks, Recap, the numbered
messages and their wrap-ON continuations (even `* ` markdown bullets inside a prompt) — wraps as
before. Codex renders a reduced box
(`RenderCodexSummary`: model/effort + prompts).

**The WHOLE conversation (2026-10-03, the `⏮` toggle).** The Messages list is no longer only the current
session's file: it lists **every prompt of the conversation the session continues** (built oldest first;
drawn **newest first** since 2026-11-28 — *Newest first* below), **numbered 1..N as ONE conversation**, and a
**session separator** closes each earlier session's part — a thin rule carrying the session id's first 8
characters (`─ 1a2b3c4d ─────`). When the session that continued it is a **fork** of it, the id is led by the
word `fork` (`─ fork 358db618 ─────`; 2026-10-12 — the user's request: a fork's separator read like any other,
so nothing on the rule said that a fork begins there). A plan-mode restart, a `/clear` and a `/handover` keep
the bare id. Clicking a separator copies that session's FULL id — the bare id, never the `fork` word — (with
the copy chime) and pops **"Copied the session id of the conversation below"** (until 2026-11-28 "Copied
session id of up to here"); hovering it names the session, its title, that the conversation below the line is
this session's, and how the session above continued it (a fork / a plan-mode restart / `/clear` /
`/handover`). The chain is followed **upstream only** — a session that forked from, was handed
over from, or `/clear`-ed out of THIS one belongs to its own summary — through four kinds of link:

| Link | How it is found | Where |
|---|---|---|
| **fork** (`--fork-session`, Fork session, Fork here) | the transcript opens with lines COPIED from an older transcript in the same project folder (same uuids, stamped before the file existed) | on disk — `TranscriptTurns` `FindForkParent`, the Copy ▸ Transcript walk |
| **plan-mode restart** | the first prompt says `read the full transcript at: <parent>.jsonl` | on disk — `FindPlanParent` |
| **`/clear`** | the new conversation's `SessionStart(source "clear")` paired with the conversation whose `SessionEnd(reason "clear")` just arrived on the same ConPTY | recorded — `SessionInfo::continuedFromId/continuedVia`, `SessionRegistry::OnHookEvent` (HOOKS.md) |
| **`/handover`** (+ `-here`, `-standby`) | the successor's origin, recorded when `_HandleCommandHandover` spawns it | recorded — the same fields (COMMANDS.md) |

An earlier session contributes only its part **before** its successor began (a fork: up to the last line
it copied; a restart / recorded link: the lines written before the successor's first line), split at its
own `/compact`s, and only its **live branch** (a prompt rewound away is not listed). Each prompt is listed
**once**, under the session that typed it first: a fork's copies of its parent's prompts (same transcript
uuid — `SessionSummary::userMsgUuids`, `ConversationSegment::uuids`) appear under the parent, yet keep their
**▸ jump** when this session's terminal also shows them. The session's own parts before its last
`/compact` follow (no ▸: the jump list restarts at each compaction), then its current part.

The pieces: `TranscriptTurns.h` **`CollectConversationUpstream`** (the chain walk, section 8 — a CHEAP GATE
first: an ordinary session pays one head read; a process-wide 32-slot cache keyed by transcript + birth +
recorded link, shared in-flight work, and only FINAL answers cached — never for a transcript without its
first prompt yet, nor one created < 10 s ago), `SummaryConversation.h` **`BuildSummaryConversation`** (the
rows: prompts + separators, pure, harness-tested) and **`SummarySeparatorLabel`** (a separator row's rule
text — `fork ` + the id when the row's `continuedBy` is exactly `fork`, else the bare id; 8 characters on the
panel, the whole id in the copy; harness-tested), `RenderSummaryBox` (a prompt row = one ` N. ` line, a
separator = a lone `\x1E<full id>` line — the line carries only the id, so both renderings read the link from
the row), and `_SetSummaryContent`, which matches the lines back to the rows
**in order** (`_summaryPromptRows` / `_summarySeparatorRows`) — so `Copy Prompt` works on every row, an
earlier session's included, and a row without a ▸ keeps an invisible stand-in of the button's width so all
prompt text lines up. A reload whose text and rows are unchanged **skips the rebuild** (the list can hold
hundreds of rows; the scroll position stays). The `⏮` toggle (leftmost in the times bar, shown only when
there IS earlier history) flips the GLOBAL `AppSettings::summaryPanelShowHistory` — **default ON**, a NEW
key: the one it replaced (`summaryPanelShowPrevious`, default false, which showed only the pre-`/compact`
parts under `Previous session N` headers) held a stored `false` in every install. OFF lists only the part
after the last compaction. The copied `Summary` always carries the whole conversation, each separator as a
plain `──── <full id> ────` rule (`──── fork <full id> ────` when the session below is a fork of it; the copy
finds each line's row the way the panel does — the next separator row, only when it carries the line's id).

**Compaction lines (2026-11-20, the owner's pick; NOT BUILT yet).** Wherever a `/compact` (manual or auto) cut
the conversation, the Messages list shows a dim labeled rule between the prompts it separated —
`─ compacted · auto · 923k→27k ─────`, the compaction's own label (`SeFormatCompactionLabel`: the trigger, the
tokens before → after) in the session separator's geometry, font and colors (`MakeSummaryCompactionLine`; not
clickable — no hover or press highlight — with a hover text saying what the mark means). The prompt numbers
run straight past it (1..N as before). Several compactions with no prompt between them share ONE line,
`compacted · auto ×2 · 917k→23k, 920k→25k` (past three, only the first and the last pairs around `…`:
`SummaryCompactionLabel`, `kSummaryCompactionsListed`) — a long autonomous turn can compact ten times, and the
owner's report session (8da2a63d) compacted twice after its last prompt. The pieces: a `compact_boundary`
records itself, with its uuid, on the part it ENDED (`ConversationSegment::compactions`, `SegmentCompaction`);
a part that holds no prompt is still dropped, but its compaction is CARRIED onto the part kept before it
(`AnalyzeSessionTranscript`'s previous segments and `CollectConversationUpstream`'s segments alike) — so a
compaction after the last prompt shows after it, though the current part is empty. `BuildSummaryConversation`
adds a COMPACTION row (`SummaryConversationRow::compactions` non-empty — its discriminator) after each part's
prompts and before its session's separator; a boundary the session only COPIED (a fork's copy of its
parent's, matched by uuid in `ConversationUpstream::uuids`) is drawn once, in the parent's part. The toggle
OFF lists none. `RenderSummaryBox` writes a compaction row as a lone `\x1D<label>` line (`kCompactionMark` ==
the engine's `kSummaryCompactionMark`, checked by a `static_assert`); the line carries its whole label, so
`_SetSummaryContent` draws it from its own text, and the publish keeps compaction rows out of
`_summaryPromptRows` / `_summarySeparatorRows` (an empty-text row among the prompt rows would shift every later
prompt's Copy Prompt and ▸ jump). The copied `Summary` turns each into a plain `──── compacted · … ────` rule.
The rich hover card shows the same lines (HANDOVER_tab-tooltip.md §6).

**Newest first (2026-11-28, the owner's request; NOT BUILT yet).** *"In the tooltip of a session we have 1. 2. 3.
... messages. this order should be reversed. the order in sum in sidemenu and overlay - all should be reversed -
latest showing at the top while others require scrolling."* Asked two questions with mock panels, the owner picked
**keep each number** (over "renumber, newest = 1") and **everywhere** (over "only the three named" and "also the
copy"). So every list of a session's messages is drawn with the LATEST message on top and the older ones below it,
reached by scrolling down, each message keeping its time-order number — the list reads `N. … 2. 1.`:

| Surface | Renderer | Order passed |
|---|---|---|
| this per-tab summary panel and the side panel's Sum area (one `AgentTabOverlay`) | `RenderSummaryBox` / `RenderCodexSummary` (`_LoadSummaryAsync`) | `kSummaryListOrder` |
| Copy ▸ Summary (the panel's right-click, every copy menu's `Summary`) | the same, `full = true` (`CopySummaryAsync`) | `kSummaryListOrder` |
| the rich hover card (the tab's, the Sum-off side-panel card's) | the engine's `RenderSessionSummaryBox` / `RenderCodexSummaryBox` (`_EnsureTabTooltipSummary`) | `kSummaryListOrder` |
| the Sessions page's detail box | the engine's `RenderSessionSummaryBox` (`_LoadSessionsSummary`) | `kSummaryListOrder` |
| the Agent Manager's Summary tab | the engine's renderer, after reversing `userMsgs` itself (1 = newest) | none: the default, `OldestFirst` |

- **One switch** (`SummaryConversation.h`): `kSummaryListOrder` = `SummaryMessageOrder::NewestFirst`, passed by every
  caller above; the renderers' DEFAULT stays `OldestFirst`, so the Manager's Summary tab (left as it was: newest first
  but numbered 1 = newest, as every option of the question stated) and the renderers' tests keep the time order.
- **The rows stay in time order.** `BuildSummaryConversation` is unchanged; a renderer walks the rows through
  `SummaryDisplayIndex(k, count, order)` (k-th line from the top → the row `count - 1 - k` newest first) and numbers them
  from `SummaryMessageNumbering(promptCount, order)` (`{ N, -1 }` newest first; `SummaryConversationPromptCount` leaves
  out separator and compaction rows). A separator or compaction row walks in the same mirror, so it still sits between
  the same two prompts: a separator has its successor's part ABOVE it and its own session's part BELOW it, and a
  compaction line has the part it summarized below it. Only the Messages section moves: the Recap above it and the
  Skills / Files lists below it stay where they were.
- **Matching lines back to rows** (`_SetSummaryContent`, the copy's separator rewrite): `_summaryPromptRows` /
  `_summarySeparatorRows` keep the time order (row k is the prompt numbered k + 1, what its Copy Prompt copies and its
  "Copy prompt N" tip names); the matcher counts the lines it matched from the top and asks `SummaryDisplayIndex` for
  the row the next line must belong to — the renderer's own rule. A numbered line is a row's start only when it
  carries that row's number exactly, so in wrap-ON mode a continuation line is taken for a prompt only when it reads
  the next expected number (newest first: one below the prompt it belongs to) — the same exposure the old ascending
  walk had (one above).
- **The hover texts follow the order**: the separator's says the conversation **below** the line is that session's
  and the session **above** continued it; its click pops "Copied the session id of the conversation below"; the
  compaction line's says the compaction summarized everything **below**. The words come from
  `SummaryEarlierPartSide` / `SummaryLaterPartSide`, so a change of `kSummaryListOrder` turns them too.
- **Scrolling:** nothing scrolls the panel by itself — a fresh panel (the side panel builds one per selection) opens at
  its top, so the latest message is the first thing in it; a reload while you read further down keeps your offset (the
  new message pushes the list down by its height); a reload that changes nothing does not rebuild at all.
- **The hover card's line cap** (`TtBuildTooltipCard`, `kTtBodyMaxLines`) now cuts the OLDEST prompts of a very long
  conversation (and the Files lists below them), never the latest.
- Tests: `TestSummaryMessageOrder` (tests_turns.cpp): the constant, the index mirror, the numbering, the prompt count,
  the side words, and the engine's renderers in both orders — a conversation of every row kind, the matcher's walk
  meeting every drawn line's own row, the classic `userMsgs` list with only the Messages moving, a Codex rollout.

**A fork with no messages yet.** A `--fork-session` fork writes no transcript until its first message, so
the panel summarizes its fork source's transcript (`SessionInfo::forkParentId`) — since 88cb5e415, and never
caching that path, so the fork's own transcript takes over on the first reload after it appears. Since
2026-10-05 every other summary of such a fork does the same through ONE resolver,
`ResolveClaudeDisplayTranscript` (`ClaudeSpawn.h`): the copy menu's `Summary` (it used to copy nothing), the
tab hover card (it showed no body) and the Agent Manager's Summary pane (it said "No messages recorded").
The transcript views say so in a note; the summaries do not (TRANSCRIPT_OVERLAY.md §3e).

### 13f. Tab-strip status dot (companion, not the overlay)
Independently of the in-terminal badge, every classified tab's header reads `[icon] ● <title>`: a
state-colored `Ellipse` (thin black stroke) in `TabHeaderControl.xaml`'s indicator row — a managed
session in its Triage-Board state color, an observed-but-unmanaged tab a dim gray (the Agent Manager is a page behind the Home button,
not a tab, so it has no dot). The palette lives once in `AgentStatusColors.h` (board dot + this overlay + the tab-strip dot
all read it).

### 13g. Settings
`AppSettings` gained, beyond `showTabOverlay`: `showSummaryPanel`, `summaryPanelWrapNewlines`,
`summaryPanelTruncate`, and `summaryPanelWidthFraction` / `summaryPanelHeightFraction` — all GLOBAL,
persisted, and written by the overlay's own toggles/grips (not the cog form), with the cog Save
preserving them freshest-from-disk.

### 13h. Final row-1 layout + the link-state rule
Row 1, left → right: the **current model** (dim, `fable-5`; hidden until known: what the last reply ran on) ·
**status** (the Triage-Board-colored dot + label) · the **action cluster** (folder
· mail · copy · pencil — §13d/§13j, a linked session only) · the **Prompt Queue Runner** button (§3b) · the **queue** count
(when Pending > 0) · **link state**. Link state is surfaced **only when NOT linked** — `observe` for an
external claude, `unlinked` otherwise; a **linked** badge shows *nothing* there, because the badge's mere
presence on a managed tab already implies the link. The effort is **not** on this strip — it lives
on the Manager cards / summary panel / observe badge (§13b). **Row 2** is the dim `<workdir folder>/<branch>`
label alone (§13c). (Supersedes the §2 / §3a / §4 design-seed sketches, which showed a `⛓ linked` mark.) The parts are
kept and written in place (§13m).

### 13i. Row 3 — the next-queued-prompt preview
A **third** badge line previews **what the queue will send next**, complementing row 1's `⏳N` count
(which says *how many* are queued): `⏳ <first line of the next prompt, ≤300 chars>`. The "next prompt" is
the **first `Pending` prompt** in `SessionInfo.queue` — the same item `Scheduler::DecideAdvance` would fire
next (the Auto mode's auto-send / Send-now) — so the preview is mode-agnostic: it shows whenever
something is queued, regardless of Prompt Queue Runner mode. The text is the prompt **body's first line** (leading
blank lines skipped, trailing spaces trimmed); a `...` is appended when the first line exceeds **300
chars** *or* there's more content (further lines) behind it, so `...` always means "there's more than
shown". Built (`AgentTabOverlay::_promptLine` + the anon-namespace `FirstLinePreview`) only via `_Refresh`
(a **linked** session), **hidden** when nothing is `Pending` and on observe badges; it **wraps** (so the
full ≤300-char first line can show) but is `MaxWidth`-capped + right-anchored so a long prompt can't
balloon the HUD. The hourglass run is goldenrod (matching the row-1 `⏳N`); a hover tooltip names the row
and reveals the **full** prompt behind the preview.

Two **hold cues** can prefix the row, so a queue the Prompt Queue Runner is deliberately not sending never
reads as stuck:
- **`❓ held — answer the question`** (dark orange) — the question-guard holds the queue (DELIVERY.md §8).
- **`settling`** (steel blue) — the STATE SETTLE hold (DELIVERY.md §16): the next prompt is typed in
  only after the session has held a sendable status for 40 s, counted from the later of its last
  status change and the prompt's queue time.
  - It is computed by the same pure `StateSettleRemainingMs` the scheduler uses.
  - It shows only where the scheduler would otherwise drive the session: open, launched or adopted,
    autorunner on, Idle / Waiting-for-you, and no question held.
  - The end of a settle window notifies nothing, so a one-shot timer (`_ArmSettleRefresh`) redraws
    the row just past it, and the cue clears without waiting for the send.
  - It is hidden while the global pause is on (2026-10-09, NOT BUILT yet): the scheduler answers
    `global pause` before it looks at the settle window, so no send is waited for. Row 1 then says
    why (`<current> (Off globally)`, §3b).

The tooltip explains the active hold and how to release it. While the global pause is on and no
question holds the queue, it says that the queue is off globally and where to resume it.

### 13j. The MAIL button — move the unsent draft to the queue (row 1, between folder and copy)
A **mail** button (`\xE715`, the SAME Segoe Fluent glyph the Manager compose row's "Add to queue" envelope
uses) takes this session's **UNSENT input-box draft**, **queues it** into that session's own
prompt queue, and **clears it out of the input box** — so a prompt you typed in the terminal and
never sent reaches the Prompt Queue Runner without being retyped in the Manager, and you are not left with a
duplicate to delete by hand. A long paste goes with its whole text, not as the `[Pasted text #N]` label the box
shows; when nobody has that text any more, the window asks first (PENDING_INPUT.md §8f). It is the badge's twin of that envelope, appending through the SAME
registry seam as `AgentManagerContent::_OnAddPrompt` (one `Update` → a default `QueuedPrompt` — `Pending` /
`OnTurnComplete`, label = the first 56 chars with newlines flattened — pushed onto `s.queue`), so the
scheduler cannot tell the two apart and the entry shows in Prompt Queue, row 1's `⏳N` and row 3's
next-prompt preview like any other.

**The draft is resolved by the SAME rule as `Copy Current Prompt`** — the pure `PickCurrentPromptText`
over a wrapped LIVE buffer read (`_onReadLiveDraft` → `TerminalPage::_ReadLiveDraftForSession`) else the
observer's `SessionInfo::pendingInput` — so the button, the copy menu and §8a's compose-box pull can never
disagree about what "the current prompt" is. Here the **live** read is normally the one that answers: this
overlay sits INSIDE the session's own pane, so its window always hosts the tab.

**Shown for Claude only** (Codex renders no `❯` box, so it has no draft — and a managed codex has
neither injector nor runner), **in every build since 2026-10-09**. Before, it was gated on
`Profiles::IsDevOrDebugPackage()` exactly like row 1's runner button + `⏳N` count: an ordinary release
did not run the scheduler's auto-advance, so a queue button there would have appended prompts that
nothing would ever send.
`_QueueCurrentPrompt` keeps a kind backstop regardless.

**Enabled only while a draft exists** (`_RefreshQueueButtonEnabled`, called from `_Refresh`): the button is
greyed **disabled** whenever the box is empty and clickable exactly while the session holds an unsent draft —
so an always-present, prominent toolbar button never fires a *silent* no-op on an empty box (the "dead
button" trap the pencil-icon comment records). It keys on the SAME `SessionInfo::pendingInput` signal as the
"3 dots", so the affordance and the indicator agree — clickable iff the dots show — and that signal is
reliable here because `SetPendingInput` fires its notify (which drives `_Refresh`) on precisely the
empty↔non-empty **flip** this predicate turns on. (A text-only draft edit doesn't notify, but it also can't
change the boolean, so nothing is missed; the click still does the authoritative live-else-remembered read.)
**MOVE by default, COPY on Shift+Click** (PENDING_INPUT.md §8d). A plain click **removes** the draft from
Claude's input box after queueing it (the *move* — you don't have to clear the box yourself); **Shift+Click**
**keeps** it in the box (the historical copy, Rule #13 — the read never wrote to the box). Shift is read at
click time via the overlay's shared `IsShiftDown()`. The removal is the DRAFT SWAP's verified clear standing
alone (`TerminalPage::_ClearLiveDraftForSession`): run AFTER the queue append (a failed/empty queue never
touches the box), it locks the control read-only, runs the same `DecideDraftClear` ladder (Ctrl+S stash /
Ctrl+U kill / backspaces, honoring `draftSwapUseCtrlS`) with a settle+re-read per rung, then unlocks — **no
send, no restore** (the draft is safe in the queue). It shares the swap's `_draftSwapsInFlight` box-mutex
(a concurrent send declines), and on a verified clear calls `SetPendingInput(id, "")` so the "3 dots" drop
and this button disables immediately. If the box won't empty, the prompt is still queued and the draft is
left in place (== the Shift+Click outcome), logged `[draft-clear] <sid8> …`.

Deliberately **no re-queue latch** on the queue append: clicking a present draft twice queues it twice
(chime + `⏳N` increment + row-3 preview each time — the Manager envelope's "each click queues" model),
which is both a legitimate act and unblockable-by-a-latch anyway (a text-only draft change raises no notify
to re-arm one) — though with the default move-clear the box empties after the first click, so the button
disables and a second queue needs a fresh draft.
An empty box + no remembered draft is an honest no-op: nothing queued, **no chime**, and a log line
(`[pending] <sid8> queue current prompt: nothing …`) so it is never a silent dead click. A success chimes
and logs `[nav] queue <sid8> "<label>" (overlay draft)` + `[pending] <sid8> queue current prompt:
live|remembered chars=N`.

### 13k. The summary panel's resize grips must not hold themselves (2026-10-14, NOT BUILT yet)

- **The leak:** each of the three grips (left, bottom, corner; `AgentTabOverlay.Summary.cpp`, `wireGrip`)
  registered `PointerEntered` / `PointerExited` handlers that captured the grip itself, to repaint it on
  hover. A `Border` that owns a delegate which owns the same `Border` is a reference cycle, and C++/WinRT
  never collects a cycle. So EVERY overlay ever built left its three grips alive, with their brushes and
  event sources.
- **How much:** the frozen release of 2026-10-14 held 194,698 leaked grip sets. Its re-bind loop
  (OBSERVER.md §20) built a new overlay on every bind, about 175,000 times in 2.8 days.
- **The fix:** the hover handlers reach the grip through `sender` (`sender.try_as<Border>()`), and capture
  only the brushes and the cursor. The press / move / release handlers already did.
- **The rule for every element this overlay builds:** a handler never captures the element it is
  registered on. Use `sender`, or a weak reference (`winrt::make_weak`). The same rule fixed the "Specify a
  model" prompt's Fetch button (`AgentModelPrompt.h`) and the Commands tab's successor-model combos
  (`AgentManagerContent::_WireSuccessorModelCombo`).

### 13l. The automatic restart's row — a countdown with ⟳ Restart now and ✕ Stop (2026-11-25, NOT BUILT)

- **Why:** production session `bd8f5806` stopped on "API Error: Overloaded"; the automatic restart (HOOKS.md
  *Connection lost mid-response — the automatic restart*) waited a minute, then five, and healed it, while nothing
  on screen said a restart was coming: the user opened the tab, saw only the error and reported "This session got
  stuck at this error but did not self recover". The user's pick that day: "Tab badge countdown".
- **What it shows:** a rose row (`_restartRow`) under the badge's second line, at rest as well as on hover, for a
  LINKED session in Error whose hosting window plans an automatic restart (the record's transient
  `autoRestartDueUnixMs` / `autoRestartHold`, published by `_PublishAutoRestartPlan`):
  - `⟳ restarts by itself in 4:26 · try 2 · Overloaded (529)` while it waits for its time — a countdown,
    `m:ss` (`h:mm:ss` past an hour), from `AutoRestartBadgeLine`;
  - `⟳ restarting now · try 2` once its time has come (the transcript read, the restart);
  - `⏸ restart waits: you are typing in its input box · try 2 · Overloaded (529)` while a hold keeps it
    (`AutoRestartHoldLine`; no countdown) — also `⏸ restart waits: judging its background work (would a restart
    interrupt it?)` while the background-work judge rules, and `⏸ restart waits: for its background work to end …` when
    work that must not be interrupted has no session link to continue it in place (2026-12-21);
  - `⟳ continues by itself in 0:27 · try 2 · …` / `⟳ continuing now` when the try CONTINUES the session in place
    (2026-12-21, the record's `autoRestartInPlace`: its claude still runs background work a restart would interrupt, so it
    gets "Continue" through the session link — HOOKS.md *Background work at the error*); its tooltip says it restarts
    nothing, and why;
  - nothing once the plan ends (the restart ran, it healed, the user stopped it, it gave up).
  The text's tooltip names the series (30 s, 1, 2, 4, 8, then every 10 minutes, for 6 hours; one toast if it gives up;
  the unsent draft typed back). For a failed sign-in (2026-11-26) it says the restart comes once the shared Claude login
  changes — the login file's time, never its contents — paced 30 s, 1, 2, 4, 8, 16, then 30 minutes apart at least
  (`AutoRestartBadgeTip`, its schedule written from the gate's own tables), and the row reads `⏸ restart waits: for a
  sign-in — run /login in any tab (the Claude login has not changed since it failed) · try 2 · Not logged in` while the
  login has not changed (HOOKS.md *A failed sign-in*).
- **Its buttons** (built once, `_BuildRestartRow`, only for a linked session; text buttons in the badge's style,
  never tab stops): **⟳ Restart now** (`am.badge.<key8>.restartnow`) runs the planned restart now, skipping the rest
  of its wait — a hold still holds it; it reads **⟳ Continue now** (same id, same action) while the plan continues the
  session in place (2026-12-21); **✕ Stop** (`am.badge.<key8>.restartstop`) leaves this error to the user: no
  restart, no toast, the series forgotten (the next error starts a new one). Both go through
  `SetAutoRestartHandlers` to the hosting page's `_AutoRestartNow` / `_AutoRestartStop` (the same entry points as
  Telegram's 🔁 / ✋, MESSAGING.md §21.62), with a `[nav] auto-restart-now (tab badge) <sid8> -> <answer>` line.
- **Cost:** one `DispatcherTimer` per badge, ticking once a second ONLY while its row counts down (never a
  storyboard: the gotcha "a running storyboard walks the whole tree"), stopped when the plan ends; its Tick reaches
  the overlay through a weak reference and stops itself when the overlay is gone, so no destructor touches it. The
  text is written only when it changes (`_UpdateRestartText`). The row costs nothing on the ~700 other tabs: it is
  collapsed, and `_RefreshRestartRow` reads four fields of the record each repaint.

### 13m. Rows 1–3 edited in place (2026-12-04, NOT BUILT)

- **Why:** every repaint of a linked badge (`_Refresh`: each registry update of its session, a global-pause click, a
  cog Save of the tab colors or the model families) cleared row 1 and made it again — 7 to 11 elements (a `TextBlock`
  per part and per separator, two `Run`s for the status, the mode button with three handlers and its label) — and
  cleared row 3's runs, on every tab, shown or not. Measured on production 0.8.0.21 (15 minutes at rest, 8 running
  sessions): ~0.07 ms/s of the UI thread (4 of 55,625 samples), and a global-pause click rebuilt every badge's row at
  once. Small at rest, but each made or torn-down element walks XAML's event table and a measured `TextBlock` keeps
  ~17 KB of DirectWrite state (CLAUDE.md's gotchas *Per-tab XAML is multiplied by ~700* and *XAML's event table is 32
  linked lists*), and the shown tab's row was rebuilt at every update of a running turn. The owner's pick: "Edit the
  rows in place" (over "Leave it" and "Hidden badges skip their rows").
- **The parts:** `_EnsureBadgeRowParts` builds row 1 ONCE, at the first `_Refresh` of a linked badge, in its fixed
  order — `[model][status][actions][sep][mode][sep][queue][sep][link]` — with every look, tooltip and handler the
  rebuild gave each part (the mode button's click, hand cursor and `am.badge.<key8>.mode`), and row 3's three runs:
  the hold cue, the goldenrod `⏳ ` and the preview. A part with nothing to say is `Collapsed`: a `StackPanel` lays it
  out at no size and UI Automation leaves it out, as the rebuild left it out of the strip. The mode button's text is
  always two runs, the mode words and `(Off globally)` (empty while the global pause is off): one run draws the same
  glyphs as the `Text` property did, and the button's name stays the same words.
- **The writes:** `_shown` (`BadgeRowsShown`) records what each row SHOWS; `_Refresh` writes a property only when its
  value moved — the model text and visibility, the status runs (keyed on the state), the mode color, words and suffix
  (its tooltip with the suffix), the `⏳N` count with its separator, the link state with its separator, the mail
  button's `IsEnabled`, row 2's text, tooltip and visibility, row 3's cue, preview, tooltip and visibility. A part that
  goes away keeps its last text under the collapse.
- ⚠ Only `_Refresh` writes these elements on a linked badge. A new writer must update `_shown` too, or the next
  repaint skips a value it believes is shown. `ShowActivity` clears row 1, so it must never run on a linked badge (it
  does not: an observe badge is its own overlay, `_pendingOverlays`).
- **Cost now:** a repaint that changes nothing writes nothing: a dozen comparisons of strings and integers.
- **Check after the build:** a running session's badge reads as before (model, status, actions, mode, `⏳N`, the next
  prompt, the hold cues); the mode button still switches Paused ↔ Auto, its tooltip leads with the global pause while
  that is on, and Pause / Resume Prompt Queue Runner on the Agent Manager toolbar adds and removes `(Off globally)` on
  every badge; queue and empty a prompt — `⏳N` and row 3 appear and go; a stacksnap of the UI thread during a running
  turn shows no `AgentTabOverlay::_Refresh` element construction.
