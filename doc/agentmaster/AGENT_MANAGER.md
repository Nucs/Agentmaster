# The Agent Manager page

The page that manages the fleet: a Triage Board, an Explorer Tree and a Prompt Queue, one page per
window, behind the tab strip's Home button. Code: `AgentManagerContent*.cpp` (the page: `.Board`,
`.Tree`, `.AutoTesting`, `.Launch`, `.Settings`), `TerminalPage.AgentEngine.cpp` (showing and hiding
it), `AgentLaunchBar.{h,cpp}` (the launch row), `TabManagement.cpp` (closing tabs).

## The page

- **Not a tab.** `TerminalPage::_CreateAgentManagerPage` (from `_OnFirstLayout`, before the side
  panel) builds the window's one `AgentManagerContent`. `_managerPage` owns it for the window's life;
  it is never in `_tabs`, so no tab loop, drag, close, split or rename reaches it. Its lens starts
  hidden.
- **Showing it:** the Home button (`TabRowControl.xaml` `ManagerHomeButton`, left of the `<` scroll
  arrow) calls `_ShowManagerPage(reason)`. It swaps the page's root into `_tabContent` (the host a
  tab's content uses; the layout and side panel stay), deselects the tab strip (every tab-targeting
  action then no-ops), re-opens a Sessions page left open over it, and runs
  `_ApplyAgentTabSelection(nullptr)` (the lens on screen with a catch-up rebuild, the selection pill,
  bring-into-view). Home paints as the strip's active entry while the page is up. The window title is
  "Agent Manager" ("Agent Manager Dev" in dev), unless the window has a name (*The window name*).
- **The one authority** is `_managerPageVisible`. `_GetFocusedTabIndex` answers `nullopt` while it is
  set, even when MUX re-selected a tab under the page (MUX selects a neighbor when an item leaves a
  selection-less strip; `_RemoveTab` clears it again). `_UpdateManagerSelectionHighlight`,
  `_RevealClickedSessionTab`, `_ManagerPaneNavPreviewKeyDown`, `Title()` and `_updateThemeColors`
  read it.
- **Leaving it:** a tab selection hides the page through the funnel (`_OnTabSelectionChanged` →
  `_HideManagerPage` → `_UpdatedSelectedTab`). Selecting the tab MUX already holds selected raises no
  event, so `_SelectTab`, `_FocusClaudeSessionTab`, a header press and `OpenSettingsUI` call
  `_LeaveManagerPageOntoSelectedTab`. `nextTab` goes to the first tab and `prevTab` to the last; the
  cycle never lands on the page.
- **Zero tabs is a legal state:** a window with no tab shows its page instead of closing.
  `_CompleteInitialization` still raises `Initialized` (else the window stays cloaked); `_SelectTab`,
  `_SelectNextTab`, `_TryMoveTab` and `_WindowSizeChanged` tolerate an empty strip; `_UpdateTabView`
  keeps the tab row visible while a page exists, so Home stays reachable.
- **The page shows by itself** when the last tab closes (the window stays open on the page; the
  Manager-only check then closes the window unless it is the last one), when a close leaves only
  dormant tabs (showing one would start its claude.exe), when the focused tab is deactivated, for a
  window that starts with no tab, and for a window reopened while it was on the Manager (with async
  shell replays, after the batch's last tab: `_showManagerPageAfterStartupBatch`).
- `_MakePane` refuses an `agentManager` pane: there is never a second Manager.
- **Toolbar:** the title row (the brand, the launch row, Launch · Fork · Reopen Windows (N) (`_reopenBtn`,
  shown while N > 0) · Activate All Tabs (N)) over the actions row (the window name (*The window name*) · ⚙ ·
  Sessions · Keep Awake (app-wide: *Keep Awake*) · Pause Prompt Queue Runner).
- The page is always dark (CLAUDE.md *Conventions*).

## The window name

- **What it is:** Windows Terminal's own window name (`WindowProperties::WindowName`, also the `-w <name>`
  target), made visible and saved. A named window's caption is its name and nothing else
  (`TerminalPage::Title`, checked before the `showTitleInTitlebar` gate): its taskbar preview, its Alt+Tab
  entry, its taskbar label and the AI search's window census (`WindowCensus::title`) read it. An unnamed window's
  caption follows the focused tab's title, or "Agent Manager" while the page shows.
- **Where it is set:**
  - **The window menu:** "Rename window…" beside "Settings" in the system menu (`TerminalWindow::Create`,
    through `SystemMenuChangeRequested`): a right-click on the window's taskbar preview, a right-click on the
    title bar's empty strip, or Alt+Space. `TerminalPage::OpenWindowRenamer` summons a minimized or background
    window first (the renamer is a light-dismiss TeachingTip inside the window), then opens WT's renamer (the
    `openWindowRenamer` action) one Low-priority dispatcher turn later.
  - **The Agent Manager header:** the first control of the toolbar's actions row, the name with a rename glyph
    (`Name this window`, dimmed and italic, while unnamed). A click swaps in an inline box (`_windowNameBox`; never
    a ContentDialog, which gets no keys under XAML Islands). Enter commits and Esc cancels, each on its KEY-UP
    (armed in `PreviewKeyDown`), and a click away commits. `_RenameWindowFromManager` normalizes the text
    (`AgentMaster/WindowName.h`: one line, no blank ends, at most 256 UTF-16 code units, never cut inside a
    surrogate pair); an empty name unnames the window.
  - **WT's own entries:** the command palette's "Rename window…" and "Reset window name", and a
    `renameWindow` action. They apply their text as typed (upstream behavior).
- **One path for every rename:** each entry raises `RenameWindowRequested`; TerminalWindow sets the name, and
  `_windowPropertyChanged` → `_OnWindowNameChanged` re-raises `TitleChanged` (AppHost re-reads `Title()`),
  updates the header (`AgentManagerContent::SetWindowName`), schedules the record save and logs
  `[window-name] <windowId> is now "<name>"`. WT's identify toast confirms a rename made after startup.
- **Saved:** `WindowRecord::name` in `windows/<id>.json`, captured live by `_CaptureWindowRecord` and applied
  back when the window claims its record (`_ApplyRecordedWindowName`, at engine init, before `Initialized`, so no
  toast). A window created with a name (`agentmaster -w <name>`) keeps that one, and its next save writes it over
  the record's. ⚠ The key is written even when empty: only a member every save writes is in the default
  document's template, and only such a member comes back through the older-writer repair (PERSISTENCE.md §17)
  after an older build rewrote the file (`TestWindowRecord` and `TestStateCompat` pin both).
- **`_quake`** is WT's quake-mode switch, not a title: `Title()` never shows it, `_CaptureWindowRecord` never saves
  it and `_ApplyRecordedWindowName` refuses it from a hand-edited record, so a hidden drop-down window never
  comes back by itself.
- ⚠ A named window's caption no longer carries the focused tab's title: a script or window switcher that finds a
  window by its caption sees the name.
- **Away from the PC:** every window reports its name in the census (`WindowCensus::name`, apart from
  `WindowCensus::title`, which cannot tell a name from a tab's title). Telegram's new-thread wizard shows a named
  window by its name at its window step — its entry, its button, the default and the launch line — and takes the
  name typed like the number (MESSAGING.md §21.25.8). The AI search's window tools (the 🔎 Search topic and the
  Sessions page) describe a named window by its name and take it as their `window` argument (SESSIONS.md §9.14).
- Logs: `[window-name]` (every change, the record's apply), `[nav] window-rename …` (the header's commit, the
  window menu's open).

## Keep Awake

2026-12-04, NOT BUILT. The user's request: "In sidemenu 3 dots icon and top bar V button, add a tristate "Keep Awake" we
have in agent manager tab", and their picks the same day (four questions with live mock-ups): a SEGMENTED row; right above
Sessions… in both menus; ONE mode for the whole app, Off at every start — "everywhere app-wide, including in agent manager
tab"; no mark outside the menus ("as today, none in new").

- **What it is:** one APP-WIDE mode that keeps this PC and its display from sleeping through a long unattended run:
  - **Off** — the PC sleeps as usual. Every start begins Off: the mode is never saved.
  - **Always** — held for as long as the app runs.
  - **While running** — held only while an OPEN session is Running, so the PC can still sleep once every session
    rests. A closed session never counts.
- **Where it shows** (every surface shows and changes the same mode):
  - the Agent Manager toolbar's button (`am.mgr.toolbar.keepAwake`): a click steps Off → Always → While running → Off
    (`KeepAwakeNextMode`); it reads Keep Awake / Awake On / Running Awake with the mode's icon — moon U+E708, power
    button U+E7E8, play U+E768 (`KeepAwakeModeGlyph`); green while the PC is held awake, amber while a mode asks but
    nothing is held (While running with no session running, or a hold Windows refused), the default chrome for Off;
  - the side panel's `⋯` menu (`am.side.keepAwake`, SIDE_PANEL.md §2i) and the tab row's `▾` menu
    (`am.strip.menu.keepAwake`, TAB_STRIP.md), right above Sessions…: one row, "Keep awake" with the mode's icon (tinted
    green / amber), then three segments, **Off · Always · While running** (`<row id>.<off|always|whileRunning>`), the
    current one filled like the button (Off's in a neutral gray). A segment's click takes effect at once and the menu
    STAYS OPEN; a click on the row's icon or label does nothing; with the keyboard the row is one menu line: ← / → step
    the segments (`KeepAwakeStepMode`, stopping at the ends), Enter closes the menu. The row's ItemStatus: "While
    running; holding the PC awake", "…; waiting for a session", "Always; not holding (refused)", "Off".
- **One owner:** the hub in `AgentMaster/KeepAwake.{h,cpp}` (`SharedKeepAwake()`, a process-lifetime singleton attached
  to the registry by `SharedEngine`) holds the mode and the hold; no surface holds anything. Each window registers a
  listener at engine init (`_keepAwakeListenerToken`, removed in `~TerminalPage`) that hops to its UI thread and repaints
  its button and its live menu rows (`TerminalPage::_ApplyKeepAwakeShown`, which re-reads the hub, so out-of-order hops
  end on the true state); a new Agent Manager page is seeded at wiring (`SetKeepAwakeShown`); a row's own pick repaints
  at once (`_PickKeepAwakeFromMenu`).
- **The hold** is a Windows POWER REQUEST (`PowerCreateRequest` + `PowerSetRequest` SystemRequired and DisplayRequired,
  the pair `ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED` asked for): owned by the process, set and cleared from any thread,
  ended with the process, and listed by `powercfg /requests` under SYSTEM and DISPLAY — "Agentmaster Keep Awake: Always"
  or "Agentmaster Keep Awake: While running - a Claude Code session is running". A change of words (a switch between the
  two holding modes) makes the new request before ending the old one, so the hold never lapses in between.
- **While running** re-judges after registry changes: the hub's one registry observer arms a one-shot thread-pool timer
  (`kKeepAwakeCoalesceMs`, 500 ms) while the mode is While running, and the timer reads the fleet fresh
  (`SharedLiveForScan`: the shared lean records, pointer copies on a quiet fleet) — never the notification's own
  snapshot, because notifications from several threads arrive in any order. Off and Always never read the fleet. A pick
  re-judges at once, on the picking thread, so the clicked surface turns green or amber in the same click.
- **A refused hold** (Windows said no) looks amber and is not asked again until the hub stops wanting a hold (Off, or no
  session running) or the words change with the mode, so a refusal never repeats, with its log line, twice a second.
- **Why one owner:** every window runs on the WindowEmperor's ONE UI thread, and each Agent Manager page used to hold the
  PC itself with `SetThreadExecutionState` — a per-THREAD flag — from its own per-window mode. So switching one window to
  Off released the hold another window had set (whose button stayed green), and a window closed while it held left the
  PC awake with no button showing it. Each hidden page also deep-copied every live session at every registry refresh to
  judge While running (UI_THREAD.md §11b, §18c); the hub's coalesced lean read replaces that.
- **Fallback:** if XAML cannot load the row's template (`XamlReader`: the row is a `MenuFlyoutItem` drawn through a
  `ContentPresenter` of its `Tag`, because a `MenuFlyout` takes only `MenuFlyoutItemBase` items), the menus show
  "Keep awake: <mode> ▸" with three check items instead (logged `[exc] keep-awake menu row: the row template`).
- **Logs** (hooks.log): `[keep-awake] mode <a> -> <b> (from <surface>)` per real change (`the Agent Manager button`,
  `the side panel menu`, `the tab row menu`), `[keep-awake] hold on (mode …)` / `hold off (mode …)`, and the backend's
  failures (`PowerCreateRequest failed (error N)`, …).
- **Tests:** `tests_keepawake.cpp` — the pure rule, and the hub on a FAKE power backend over a real registry (no test
  keeps the machine awake). Live checks owed: both menus' rows (a click keeps the menu open, ← / →, Enter), two windows
  following one pick, `powercfg /requests` listing the hold with its words, the PC not sleeping in Always, and sleeping
  in While running once every session rests.

## Home and the jump-back arrow

- While a session that this window hosts as a live tab is selected on the page (usually the tab the
  user came from, through the selection sync), Home shows ↶ (`E7A7`, the Undo glyph) and a click
  returns to that tab. With nothing to go back to it keeps the Home glyph and a click does nothing.
- One face at a time: `_ApplyManagerHomeButtonFace`, change-gated on the tooltip text, flips the glyph,
  the tooltip (`AgentSetTip`, naming the session by its tab title; open delay 2 × the system hover
  time, `_ManagerHomeButtonTipDelay`) and the accessible name together. `_ManagerJumpBackSessionId`
  decides; the click (`_OnManagerHomeButtonClick`) reads the same live state, never the face. A hover
  re-runs the update, so a rename never leaves a stale title in the tooltip.
- ⚠ The FontIcon must stay the button's direct Content, and the button gets no XAML tooltip
  (`TabRowControl.xaml`).
- A click within the system double-click time of a click that opened the page or jumped back is
  ignored (`[nav] home-button click ignored …`), so a double-click never opens the page and leaves it.

## Launches made on the page

- The launch row's Launch / Resume / Fork, a board, tree or External row menu's Open New Session Here /
  Fork session / Adopt / Codex launch, and the side panel's "+" card while the page shows all run
  through `_LaunchFromManagerPage`. The new tab opens in the background (`_openClaudeTabInBackground`),
  and one Low-priority tick later `_FinishManagerPageLaunch` starts its claude in place
  (`_ActivateDormantSession`) and selects the session on the page (`SelectSession`: card, tree row,
  right pane, the tab's pill, the side panel's card, Home's jump-back). Logged
  `[nav] manager-page launch <sid8> (<origin>): started in place, selected on the page`.
- A Resume of a session that is already open jumps to its tab. A menu's Open New Session Here… and
  every fork open their dialog first (AI_TITLES.md §14) and decide when the user answers it: with the
  page on screen the new tab opens behind it; with a tab on screen by then, in front of it.
- A launch that selects its new tab (a tab menu, the "+" card over a tab, a Sessions-page resume) syncs
  the Manager selection once `_claudeTabs` maps the tab (`_NoteLaunchedSessionTab`, at the end of
  `_LaunchClaudeSession` / `_LaunchCodexSession`).

## Triage Board

- Cards in five state columns (Running · Waiting-for-you · Needs-approval · Error · Idle/Done) plus the
  observe-only **External** census column, which no scope filters.
- Each column is a fixed-width box at full board height: a pinned header over a vertically scrolling
  card list (the board's own ScrollViewer scrolls only horizontally). The columns persist per window
  (`_EnsureBoardColumn`, `BoardColumnView`): a rebuild rewrites the count and refills the cards, and
  `_SyncBoardColumnOrder` adds or removes Error / External with the fewest edits (`PlanKeyedListOps`).
- **Header:** the LOCAL/GLOBAL twin of the tree's scope (`_boardScopeBtn`; in LOCAL the five state
  columns show this window's sessions), `[scope: …]` + **Show all** (only while a folder is scoped,
  `_showAllBtn`), **Clear** (deselects the current card or row, managed or external; hidden while
  nothing is selected, `_clearSelBtn`), then the tag chip row ([TAGS.md](TAGS.md)). The header is a
  2-track Grid: every fixed control in track 0 (`Auto`), the chips in track 1 (`Star`, scrolling).
- **A managed card:** the title sits in a band painted the session's tab color (`ResolveSessionColorHex`;
  rounded top corners, square bottom; the title ink black or white by WCAG luminance,
  `PreferDarkTextOn`), over a neutral body: the codex pill, the working folder (tooltip
  `launched in <cwd>` when the inferred folder differs), `model · effort`, the timing line, the runner
  badge (`⚙ sent/total`) and the amber ⚡ "still server-cached" glyph (`ServerCacheStillWarm`, at rest
  only). The state-colored border shows only on hover (1 px) or selection (2 px). Tag ribbons hang from
  the band's bottom edge (≤ 8 + "+N"). A hover-revealed `⋯` in the top-right corner opens the session
  menu. External cards stay plain.
- **Interactions:** a click selects; a double-click Activates; a right-click (or `⋯`) opens the session
  menu. A title-only `_Refresh` keeps keyboard focus on the clicked card or row (tagged `b:<id>` /
  `t:<id>`, mapped in `_boardCardsById` / `_treeRowsById`, re-focused after the rebuild).
- **Tooltips** open at ~1/3 of the system hover delay (`AgentSetTip`); on the page their text renders in
  a fixed panel nested in the board's top-right corner (`AgentLocalTooltip`, `_managerLocalTip`; the
  settings and claude-missing overlays stay outside it).
- **The panel behaves like a tooltip** (`AgentLocalTooltip::SetTooltipTiming`, the owner's pick of
  2026-11-13 from three live mocks, and 10 s from 5 s / 10 s / by length). A description shows once the pointer RESTS on its
  control for Windows' hover time (`SPI_GETMOUSEHOVERTIME`, 400 ms by default; every move restarts the wait,
  so a pointer sweeping across the page shows nothing, and the board cards' 4 s `kCardTipDelay` applies only
  to the floating fallback of a too-narrow window). It stays while the pointer moves inside that control,
  and hides when the pointer is off it (a gap, another control, out of the toolbar / board / bottom scope),
  on any press in the scope, after 10 s, and when the page hides (`SetLensVisible(false)` → `Hide()`). A
  description hidden by the 10 s limit or a press stays hidden while the pointer stays on its control.
  - **Why:** the panel covers the board's corner, and its sticky default (still the Settings cog's and the
    Sessions page's) kept the last description up for good: moving on never hid it, and nothing else did.
  - **How it notices a leave:** `PointerExited` bubbles, so every exit is judged by the pointer's position
    against each element the timing keeps (the shown control, the control a rest wait is armed on, the
    dismissed control); the 10 s limit is the belt for a pointer that leaves the window without an exit.
- The board and tree show only open (`live`) sessions; a closed session lives in the Sessions browser.

## Explorer Tree

- Working directories → their sessions, grouped by the effective working directory
  (`EffectiveWorkingDir`; the filesystem-aware `PathEq`, Rule #8).
- **Scope:** LOCAL · GLOBAL · EXTERNAL (this window · all windows · the Fleet Observer's externals).
  `_SetTreeScope` is the one mutator behind both scope buttons; the board reads EXTERNAL as GLOBAL (a
  click there flips the shared scope to LOCAL). Persisted per window in the lens (`ManagerState.treeScope`;
  absent = LOCAL).
- **Sort** (`_CycleTreeSort` / `_UpdateTreeSortButton`; GLOBAL and persisted, `AppSettings::treeSort`):
  NEWEST · OLDEST (conversation ctime) · MOST ACTIVE (recency, a Running session pinned on top) ·
  MOST RECENT (turn boundaries and needs-approval edges only: `SessionInfo::turnStartUnixMs` /
  `turnEndUnixMs` / `needsApprovalEdgeUnixMs` — a session moves up when it asks for an approval and
  again when it is answered, SIDE_PANEL.md §2 *Needs approval counts as activity* —, persisted, so
  mid-turn tool calls and side-file writes never move it; no Running pin) · A–Z · BY PID (externals by
  their host shell's pid, managed sessions by the claude pid; then most active). It orders folders and
  rows in every scope (`SortKey` / `MakeSortKey` / `SortKeyLess`); the board and side panel share
  `boardSort` (MOST ACTIVE · MOST RECENT · NEWEST · OLDEST · A–Z). Both start on **MOST RECENT** (the
  `AppSettings` defaults, an absent key and an unknown stored word alike); a click steps on from there
  (the tree to A–Z, the board to NEWEST), and a profile that saved its settings keeps the order it stored.
- **A new session or fork sorts at the top:** the launch seam (`_LaunchClaudeSession` /
  `_LaunchCodexSession`, not on restore) stamps its `lastActivityUnixMs` with its creation time.
- **↻** (`_treeRefreshBtn`) redraws at once and fires `_RefreshObserverData`: a full Fleet Observer
  survey, `_ObserverProbe`, then one more redraw.
- `Enter` = Activate; `Del` = Close; neither types into the terminal (Rule #2).
- **Rename in place** (`_CommitRename`): trimmed; a blank rename keeps the old title (Rule #11).
- **EXTERNAL** (`_RebuildExternalTree`) lists every claude and codex Agentmaster does not manage (real
  Windows Terminal, consoles, sibling installs), grouped by folder. Each row is enriched from its
  transcript: the title, a host label (`ResolveExternalHostLabel`: "Windows Terminal" / "Agentmaster" /
  "Agentmaster Dev" / the shell), the branch, `model · effort · pid`, the timing line. The pid carries
  an underline colored by the host shell (`ExternalClaudeRow::hostPid`, `WindowKeyColor`): claudes of
  one tab share a color.
- **Selecting an external** (a row or a board External card) switches the tree to EXTERNAL with the row
  highlighted, highlights the card, and shows its conversation read-only in the Prompt Queue
  (`_SelectExternal`, `_RebuildExternalPlan`: the human prompts, read off-thread and cached).
- **The External menu** (`_MakeExternalTreeMenu`, the same for row and card): Adopt (Fork a copy —
  `claude --resume <id> --fork-session` into a new transcript, safe while the original runs — or Resume
  anyway; `_AdoptExternalClaude` / `_AdoptExternalCodex`; the original keeps running), Open New Session
  Here, Copy Session Id, Show Transcript, and last Bring Window To Front (`_BringExternalToFront` →
  `ProcessInspect::BringClaudeWindowToFront`: the claude's nearest visible ancestor window is restored
  and foregrounded; in a Windows Terminal-class window its tab is selected through UI Automation when
  one tab scores uniquely best, `PickClaudeTab` / `ScoreClaudeTabName` / `ScoreTabNameTokens`; never
  input into the foreign session).

## The timing line

- Every card and row shows `created 4d1h, active 2m4s ago` (`FormatSessionTimingLine`,
  `AgentMaster/SessionTimingText.h`): created in `y` / `d` / `h` (`created recently` under an hour,
  `created now` under 5 minutes), activity in `y` / `d` / `h` / `m` / `s` (seconds only under an hour),
  omitted when 0; no month unit. Managed sessions read `SessionInfo::convCreated/convLastActivityUnixMs`,
  externals their transcript times. The 30 s tick rewrites the bound timing texts in place
  (`_RefreshTimingTexts`); a full rebuild runs only when a ⚡ glyph must flip.

## Selection sync (Linked Lenses)

- **Activate is cross-window:** `_ActivateClaudeSession` selects locally when this window hosts the tab,
  else fans out through the engine's activate sinks (`Engine::RegisterWindowActivateHandler` /
  `ActivateSessionInOtherWindows`); the hosting window selects the tab and foregrounds itself
  (`_FocusClaudeSessionTab`: restore-if-minimized, `SetForegroundWindow`, the `SwitchToThisWindow`
  fallback). A board or tree double-click, tree `Enter`, the Prompt Queue eye and the Sessions page's
  Jump ride this seam.
- **A background session no tab shows is OPENED** (OBSERVER.md §21, 2026-11-18, NOT BUILT yet): before the fan-out,
  `_OpenBackgroundSessionTab` takes a live record marked `bgDetached` (a Claude Code background job — the task a
  `/fork` spun off, a `/bg` session nobody has open — whose card is its own) and opens it in a new tab of THIS window,
  right after its parent's tab when that tab is here: a resume of the record, which the spawn builder turns into
  `claude attach <job>`. `[nav] activate <id> (a background session no tab showed: opened in a new tab here)`.
- **Switching tabs selects the session on the page:** the tab-switch funnel (`_OnTabSelectionChanged`)
  calls `_SyncManagerSelectionToTab` → `SelectSession` (the same path a card click takes) for the newly
  focused tab's session (Claude or Codex). A click, `Ctrl+Tab` and `switchToTab` all route through it;
  it is gated on `_startupState == Initialized` and is a no-op for a non-session tab.
- **Rename is cross-window:** the rename writes the registry; the hosting window re-pins its tab
  through the registry observer (`_SyncClaudeTabTitleFromRegistry`).
- Selecting any card or row drops the session's folder into the Launch box (unfocused, so no picker
  pops). The selection persists per window in the lens (`ManagerState`).

## The session menu

One menu for a board card, a tree row and a side-panel card (`_MakeLazySessionMenu`, filled in its
`Opening` by `_PopulateSessionMenu`), top to bottom:

```
 Activate Tab (Shift+Click)      a dormant session hosted in this window only
 Jump to Tab
 Pin to Top · Unpin              the side panel card only (SessionMenuHost::afterJumpToTab, SIDE_PANEL.md §2j)
 ─────────────
 Rename (F2)                     on a side panel card "Rename": its floating rename card (SessionMenuHost::rename, SIDE_PANEL.md §2o)
 Rename Automatically            2026-12-24, AI_TITLES.md §13: the AI writes a new title; Claude sessions only (the WT tab menu's twin)
 Set Note… (F3) · Edit Note… (F3)   2026-11-16, SESSION_NOTES.md §3a (the WT tab menu's twin, under the renames)
 Copy                         ›  Session Id, Path, Branch, Current Prompt, Launch CLI, Summary, Transcript ▸
 Show Transcript
 Mark Unread                     2026-11-14
 Open In Explorer                2026-11-14
 Move to Idle/Done · Move to Waiting-for-you   by state
 Favorite · Unfavorite           2026-11-14
 Tags
 Filter                       ›  the side panel card only (SessionMenuHost::afterTags, SIDE_PANEL.md §2l)
 ─────────────
 Open New Session Here…          opens the new-session card on this folder (2026-12-25, AI_TITLES.md §14); Codex: no "…", at once
 Restart session
 Fork session…                   opens the fork dialog (the same day); Codex: no "…", at once
 ─────────────
 Deactivate                   ›  a CLICK on the line parks this session's tab (2026-11-14)
 Close                        ›
```

- **The tab menu's order** (the user's request and picks of 2026-11-14: "Add to sidemenu right click menu context:
  Favorite, Mark Unread, Open In Explorer", in every session menu — "Everywhere, tab strip too" —, "The whole group
  like the tab menu"): the middle group reads as the WT tab menu's (`Tab::_CreateContextMenu`: Rename Tab, Copy ▸,
  Show Transcript, Mark Unread, Open In Explorer, the triage move, Favorite, Tags, Filter ▸). Until then the triage
  move sat right under Jump to Tab (and the host's Pin to Top), and the group read Rename, Tags, Filter ▸, Copy ▸, Show
  Transcript.
- **Rename Automatically** (2026-12-24, NOT BUILT; AI_TITLES.md §13): right under Rename on every surface, run by the page
  (`SetAutoRenameHandler` → `TerminalPage::_RenameSessionAutomatically`), gray while a new title for the session is on its way, id
  `am.sessionmenu.autorename`. The title pulses on the session's tab and its side panel cards until the new one is in; ⚠ never on
  this page (the user's "not on agent manager tab") — its card and row only take the new title.
- **Mark Unread** (the tab menu's twin, `_MarkSessionUnread`: the tab's red ring flashes until the tab is visited, an
  at-rest session moves to Waiting-for-you, the taskbar counts it): run by the page in the window that HOSTS the tab
  (`SetMarkUnreadHandler` → `_MarkSessionUnreadFromMenu`: here, else the session-action fan-out with `markunread`,
  the action Telegram's Mark Unread sends; nothing for a session with no open tab). Logged `[nav] mark-unread <sid8>`
  (+ `-> handed to the window that hosts its tab`).
- **Open In Explorer** (the tab menu's twin): the session's effective folder in File Explorer through the shared
  `OpenSessionFolder` (`AgentCopyActions.h`), run by the content itself (it reads the registry: any window's session).
- **Favorite / Unfavorite** (the tab menu's twin, FAVORITES.md): the label follows the star at the open
  (`IsSessionFavorite`); the click flips it (`SetToggleFavoriteHandler` → `_ToggleSessionFavoriteFromMenu` →
  `_ToggleSessionFavorite`) and, when another window hosts the tab, asks that window to repaint its crown (the
  fan-out's `refresh-favorite`). Logged `[nav] favorite <sid8> on|off`.
- **Open New Session Here… and Fork session…** (2026-12-25, NOT BUILT; the user's "Always the dialog", "And no >, new and
  fork become a dialog"): plain items that open a dialog with an optional first message, the title (three suggested by the AI),
  the model and the preset — AI_TITLES.md §14 is the design. Until then both were submenus of models and presets, and a click
  on one of those launched at once. A board card's and a tree row's new session opens the card at the pointer and lands at the
  end of this window's strip (`SetOpenNewSessionHandler` → `_OpenNewSessionHere`; an External row's passes its folder, since
  it has no record: `_LauncherOpenForMenu`); a side panel card's lands next to its own tab (SIDE_PANEL.md §2k). The fork goes
  through `SetForkManagedSessionHandler` → `_ForkAskingAboutRunningTurn`. A Codex session's lines have no "…" and act at once.
- **Deactivate's and Close's own click:** see *Deactivating sessions* and *Closing sessions* below.

- A board-invoked Rename first makes the tree row renderable (un-collapses its folder, widens a LOCAL
  scope to GLOBAL for a session hosted elsewhere): the in-place editor lives in the tree.
- **A side panel card's Rename** (2026-11-18, SIDE_PANEL.md §2o) does not use that editor: the tree is on this page, which is
  hidden while the side panel sits beside a terminal tab, so the rename showed nothing there. The card's host passes its own
  (`SessionMenuHost::rename` + `renameTip`): the item reads "Rename" (F2 renames the focused tab, not the card's session) and
  opens the side panel's floating rename card under the card, whose commit is the same `_RenameClaudeSession` the tree's
  `_renameHandler` calls. The Rename item's click is deferred and contained on every surface, and its id is
  `am.sessionmenu.rename`.
- **Deactivate ▸ and Close ▸** list the tab menu's scopes row for row: Deactivate Tab / Close Tab ·
  Tabs to the Left · Tabs to the Right · Other Tabs · Of Same Folder · Other of Same Folder · All Tabs,
  plus **★ Favorite & Close All Tabs** under Close and the two state items under Deactivate, **Deactivate
  All Idle Tabs** and **Deactivate All Waiting-for-you**. They are grayed by the tab menu's rules:
  Deactivate Tab on a dormant session, the strip items by where the session's tab sits in this window's
  strip (`SetSessionTabSpotProvider`; nothing grayed for a session another window hosts), each state item
  while no window holds a tab it would park (`SetStateTabsProvider`). Deactivate ▸ shows only for a live,
  non-adopted session; Close ▸ always.
- Every item but Close's two folder items goes through `TerminalPage::_RunSessionMenuScope` and makes
  the tab menu's own call (`_DeactivateTabsFromMenu`, `_HandleCloseTabRequested`, `_CloseTabsBefore`,
  `_RemoveTabs`, `_CloseAllTabs`) on the session's tab in the window that hosts it. Another window's tab
  is handed over through the session-action fan-out (`RequestSessionActionInWindows` with
  `session-menu-deactivate` / `session-menu-close` and the scope code → `_RemoteSessionAction` →
  `_RunSessionMenuScopeHere`), where a Close first brings that window to the front to ask. A Close Tab
  of a session whose agent exited and that no window hosts archives the record in place. The two state
  items run in the window the menu is open in.
- The content's `SessionMenuScope` values are `Tab::kDeactivateScope*` (static_asserted in the wiring),
  plus the page's `kSessionMenuScopeFavoriteAllTabs` (9). Logs `[nav] session-menu <verb> <scope>
  <sid8>` (+ `-> handed to the window that hosts its tab`); the hosting window logs
  `[nav] session-menu-remote …`.

## Closing sessions

- **The Close line's own click** (2026-12-24, NOT BUILT; the user's "in menu context, side menu, or really any context, if
  I click on right click and I deactivate, by clicking on deactivate, it works and it doesn't just open a submenu. I want
  the same for close tab"): a mouse or pen click on **Close** itself — in the tab menu and in every session menu — closes
  THAT tab, exactly as its **Close Tab** does, so it asks first where that item asks (`confirmBeforeKill`; a shell tab
  always). Before, the click only opened the submenu. It is the Deactivate line's rule (*Deactivating sessions* below: the
  same helper; resting on the line, the keyboard and a finger's tap still open the submenu), with two differences. It works
  on a dormant session too (Close Tab is never grayed). And in the TAB menu the item it stands for is not in the submenu:
  "Close tab" is the line right below Close ▸, while the submenu starts with "Close tabs to the left", so
  `Tab::_AppendCloseMenuItems` names that item as the line's twin (`AgentWireSubmenuHeaderClick`'s `twin`), which is what
  the notification card's copy of the menu runs (NOTIFICATIONS.md §11.5). Logs: `[nav] tab menu: the Close line's own
  click`, or `[nav] session menu: the Close line's own click <sid8>`, then the close's own lines; a failure `[exc] tab
  menu: the Close line…` / `session menu: the Close line…`.
- **One close seam** for the tab ✕, tree `Del`, the Manager's Close and the Prompt Queue's Close item:
  `_HandleCloseTabRequested` → `_ArchiveAndCloseClaudeTab`. With `confirmBeforeKill` it asks Close ·
  ★ Favorite & Close (☆ Unfavorite & Close for a starred session, `IsSessionFavorite`) · Cancel. Both
  close paths set `live=false`, clear the injector, persist and close the tab; the record and the
  transcript stay (FAVORITES.md). Logged `[nav] close-begin` ↔ `close-done`.
- **A close answers "Waiting for you".** Every close the user makes — the tab ✕ and every batch below, a
  pane close (`_HandleClosePaneRequested`), the Close of a session whose agent already exited — lands a
  Waiting-for-you session in **Idle** and clears its Mark Unread, inside the same registry `Update` that sets
  `live=false` (`DemoteWaitingOnClose`, `SessionModels.h`). One notify carries both: the Telegram bot deletes
  the topic as closed (MESSAGING.md §21.45), and the save persists Idle, so a later resume reopens the session
  Idle instead of raising the cue again. Every other state is kept (a turn the close cut off stays a cut-off
  turn, HOOKS.md *Cut-off turns*). A pinned session closes Idle too and keeps its pin, so its resume is held
  in Waiting for you again (MESSAGING.md §5.3).
  The `[archive]` / `[pane-close]` line ends in `(waiting for you -> idle)` when the state moved. The dying
  claude's `SessionEnd` can still mark the closed record Done a moment later; a reopen reads Done as Idle too.
  ⚠ Not a window close or a quit (`_ArchiveWindowSessionsOnTeardown`): the window's record brings those tabs
  back with their "Waiting for you" (Rule #16). Deactivate and the liveness sweep keep the state too.
- **A batch** with managed sessions (a window close, the tab menu's Close ›) asks once: Close All ·
  ★ Favorite & Close All · Cancel All; a batch of only shell tabs closes without asking.
- **Of Same Folder / Other of Same Folder** (the session menu and the tab menu's Close ›, shown for a
  session with a folder): `_ConfirmAndCloseClaudeSessionsInFolder` asks once, listing the tab titles
  (≤ 20 + "…and N more"), then `_CloseClaudeSessionsInFolder` closes across windows: local tabs archived
  and closed, other windows' through `CloseSessionInOtherWindows` (→ `_CloseClaudeSessionLocal`), an
  exited session archived in place, an alive-but-unhosted one left open.
- **The close successor:** `_RemoveTab` focuses upstream's pick unless selecting it would start a
  process (any pane `NotConnected`: `_TabSelectionWouldStartProcess`); then the nearest tab that starts
  nothing (in order: the slid-in tab, the old left neighbor, outward right-first; MRU mode: the most
  recently used). When every remaining tab would start something, the page shows
  (`_PickCloseSuccessorTab`, the pure `PickCloseSuccessorIndex` in `TabCloseSuccessor.h`; logged
  `[close-successor]`).

## Deactivating sessions

**Deactivate ▸** (moon glyph `\xE708`, directly above Close ▸ in the tab menu, `Tab::_AppendDeactivateMenuItems`,
and in the session menu) parks managed tabs: claude is shut down, the tab keeps its place, title, color,
tags, queue and runner mode, and the conversation resumes when the tab is entered or activated.

- **The line's own click** (2026-11-14, in production since 0.8.0.14, where the user confirmed it on 2026-12-24; their
  "Deactivate-> should be clickable and not only open menu. same as deactivate this tab", their picks "Everywhere, tab
  strip too" and "Park at once"): a mouse or pen click
  on **Deactivate** itself — in the tab menu and in every session menu — parks THAT tab, exactly as its **Deactivate
  Tab** does (`kDeactivateScopeThisTab`; the session menu's goes through `_RunSessionMenuScope`, so another window's
  tab is parked by its host). Nothing asks first, and a running turn is cut off, as with Deactivate Tab. A dormant
  session's line does nothing on a click (its Deactivate Tab is grayed): it stays a plain submenu. Resting on the line,
  the keyboard (Enter, Space, →) and a finger's tap still open the submenu. ⚠ A `MenuFlyoutSubItem` raises no Click:
  `AgentWireSubmenuHeaderClick` (`AgentMenuHeaderClick.h`, also behind both Close ▸ lines and the Filter menu's Folder
  line) arms on the
  line's own left press and clicks on the release over it (handledEventsToo), hides the menu, and the park runs one
  dispatcher tick later (it swaps the tab's content). Logs: the session menu's `[nav] session menu: the Deactivate
  line's own click <sid8>`, then the park's own lines; a failure `[exc] session menu: the Deactivate line…` / `tab
  menu: the Deactivate line…`.

- **Scopes:** each item raises `Tab::DeactivateTabsRequested` with a `Tab::kDeactivateScope*` code;
  `TerminalPage::_DeactivateTabsFromMenu` picks the tabs (an unknown code parks nothing and is logged).
  The strip scopes (this tab, left, right, other, all) act on this window; `Tab::_EnableMenuItems`
  grays Tabs to the Left on the left-most tab, Tabs to the Right on the right-most and Other Tabs on a
  window's only tab. The folder scopes act on every window, matched by `NormDirKey(EffectiveWorkingDir)`:
  this window parks its own tabs and hands each other session to its host
  (`RegisterWindowDeactivateSessionHandler` / `DeactivateSessionInOtherWindows` →
  `_DeactivateSessionLocal`, one dispatcher item per session). ⚠ No confirmation: a folder scope also
  stops sessions in windows the user is not looking at, and a turn in progress is cut off (the tooltips
  say so).
- **The state items** pick tabs by their session's STATE, not by where they sit; both have no Close twin
  and run one engine, each from its row of `_DeactivateStateScopeFor` (scope code, state, log word, item
  text, question, action word):
  - **Deactivate All Idle Tabs** (scope `kDeactivateScopeIdleTabs` = 7, the word `idle`): the tabs whose
    session is Idle (the gray dot).
  - **Deactivate All Waiting-for-you** (scope `kDeactivateScopeWaitingTabs` = 8, the word `waiting`): the
    tabs whose session is Waiting-for-you (the goldenrod dot: the turn is done, the session waits for the
    next message). No turn is cut off, and the park keeps the state (`RestoredSessionState` preserves
    WaitingForInput), so the dot, the unread ring, the taskbar count and the Telegram topic stay; a prompt
    queued for it waits until the tab is woken (the runner never sends into a dormant tab).
  - **The list** is `_StateTabsToDeactivate(state)`: every tab of the window the menu is open in whose
    session is live, in exactly that state, and accepted by the park (one lean `HeadlinesOf` read; dormant
    and adopted sessions dropped, so a tab the item already parked is never counted again; strip order).
  - **The gray-out** is `_AnyStateTabToDeactivate(state)`, this window's list or the other windows'
    (`_StateSessionsElsewhere`), for both menus (`Tab::SetAgentDeactivateIdleEnabled` /
    `SetAgentDeactivateWaitingEnabled`, the card menu's `SetStateTabsProvider`).
  - **The question:** when other windows hold such tabs too, `_DeactivateStateTabsAsking` asks "Deactivate
    idle tabs" / "Deactivate Waiting-for-you tabs" — This window (N) (default) · All windows (M) · Cancel;
    All windows hands each session to its host (`kDeactivateIdleSessionAction` /
    `kDeactivateWaitingSessionAction` → `_DeactivateStateSessionLocal`, which parks it only if it is still
    live and in that state). With such tabs in this window only, nothing asks.
- **The park** (`_DeactivateManagedTab`) produces a restored tab's own object: it builds the resume-gated
  connection (resume / re-fork a never-messaged fork / fresh with the same id), wraps it in a donor pane
  (`_MakePane(NewTerminalArgs{}, nullptr, conn)`) and swaps the donor's never-initialized control into
  the session's pane (`Tab::ReplacePaneContent` → `Pane::AdoptContentFrom`, tabToken-matched; splits,
  pane id, active pane and the tab object stay). The old control closes like a pane close (graceful
  `CTRL_CLOSE` to the old claude). Then `SessionRegistry::RetireHostToken(<old wt>)`, the record is
  normalized like a reopen (tabToken = the new connection, pid 0, `started=false`, presence cleared),
  the flash and notify trackers are pre-seeded, the injector re-pointed, the overlay re-attached,
  `started` tracked on the new control (`_TrackSessionStartedOn`) and a kept draft re-armed for the
  re-fill. The session keeps its runner mode.
- **Waking:** entering the tab lays the control out and its first-layout init starts the resume;
  Activate Tab, Shift+Click and Activate All Tabs (N) initialize it in place (`InitializeWithSize`).
  `TermControl::StartDormantConnection` + `_WakeDeactivatedTab` start an initialized control that sits
  on a never-started connection.
- **Why the parked record stays parked:** retired hosts (the closing claude's observations and hooks are
  dropped for 10 min, HOOKS.md *Retired hosts*) and the dormant hold (`ScanSessionIsDormant`: the scanner
  never promotes a live, ours, not-started session to Running; `[recon-dormant]` in scanner.log).
- **Refusals:** adopted / external sessions (their ConPTY is the user's own shell); sessions mid-delivery
  (the gate owner holds the box); already-dormant tabs (Deactivate Tab grayed, `SetAgentDeactivateState`).
- **The focused tab:** the page shows first, before the swap (a never-initialized control laid out on
  screen would start at once); a window whose page cannot show keeps its focused tab running (logged).
- **The strip stays where it was:** a wholly visible right-clicked tab is checked again after the work
  (next low-priority tick + 400 ms) and revealed in place if it moved out of view
  (`_KeepTabHeaderInView`); each `[strip] deactivate:` line records the offset and scrollable width.
- An app restart reopens a deactivated tab as a plain restored-dormant tab.
- Logs: `[nav] deactivate-begin` / `deactivate-done` (scope `this` / `others` / `all` / `left` / `right` /
  `folder` / `folder-others` / `idle` / `waiting`; a folder scope adds `elsewhere=<N> dir=<folder>`),
  `[nav] deactivate-idle-ask` / `deactivate-idle-answer` and `[nav] deactivate-waiting-ask` /
  `deactivate-waiting-answer`, per tab `[deactivate] <sid8> … parked dormant …`, and the `[retired-host]`
  lines.

### The low-RAM park

The owner's rule of 2026-12-04 (PRESSURE_POINTS.md item 2, their pick "Park when RAM runs low" with "and only if
session is idle and uninteracted for 24h since becoming idle (or since last interacted +24h)"): while the PC's FREE
RAM is under `lowRamParkBelowMb` (Behavior ▸ MEMORY; 0 = never, the default), Agentmaster parks the session tab that has
been quiet the longest — exactly as Deactivate Tab parks it (`_DeactivateManagedTab`, unchanged) — one tab a minute
across every window, until the RAM is back above the line. A session of ~1 GB (claude.exe) plus its MCP servers
and shells comes back per park; the cost is a 3–5 s wake the next time the tab is entered.

- **Who may go** (`LowRamPark.h`, pure, `TestLowRamPark`): a live, started, own (not adopted) Claude session at rest
  (Idle or Waiting-for-you), whose claude reports itself `idle` in its presence heartbeat (`busy`, `shell` — a
  background shell, maybe a dev server the park would kill —, `waiting` and unknown keep it), not pinned in Telegram,
  with no delivery in flight, no Pending or unechoed Sent prompt in its queue (read from a full `Get` of the one
  candidate: the lean copy's empty queue means "not copied"), not the tab its window shows, and QUIET for
  `lowRamParkIdleHours` (24 by default): the latest of its last activity (`lastActivityUnixMs`: when it became idle),
  the owner's last visit (`readUnixMs`) and last prompt (`turns.lastPromptUnixMs`). No stamp at all, or one in the
  future, keeps the tab. A tab is never forced off by a clock change.
- **When:** each window's liveness sweep (~2.5 s) calls `_MaybeParkIdleTabForLowRam` at its end (after the sweep's own
  erases, never while it walks `_claudeTabs`); the setting, then the window's 30-s throttle (`kLowRamParkCheckMs`), then
  one `GlobalMemoryStatusEx` (`ullAvailPhys`) decide whether it looks at any tab. The quietest parkable tab of THAT window
  is parked only when the window's compare-exchange moves `Engine::lowRamParkLastUnixMs` to now, so the whole process
  parks at most one tab per `kLowRamParkGapMs` (60 s) and the RAM reading settles before the next.
- **Waking** is Deactivate's: entering the tab resumes the conversation (draft re-typed, queue and runner mode kept).
- **Logs:** `[low-ram park] <sid8> free RAM <N> MB < <line> MB; quiet <h> h (>= <hours> h); <k> kept for a queued
  prompt - deactivating`, `[nav] low-ram park begin / end … parked|skipped`, then the park's own `[deactivate]` lines.
- **"Always" (`idleParkAlways`, Behavior ▸ MEMORY's first switch; off by default; the owner's pick of 2026-12-21, "Always,
  after 24 quiet hours"):** the same park without the RAM condition — every check judges the window's tabs with the same
  rules, quiet time and pacing (`IdleParkWanted`). Why: every dormant tab the owner visits starts its claude and nothing
  stopped it again; production's run of 12-15 → 12-20 ended with 41 sessions running, 34 of them untouched for over a
  day (~45 GB of commit with their MCP servers), and the UI froze at its end with the rest of the PC. Replayed from that
  run's log, the rule ends with 7 running (peak 22) and costs 5 resumes in 5 days (8 hours: 4 running, 18 resumes; a cap of
  12: 12 running, 6 resumes). Logged `[idle park] <sid8> quiet <h> h (>= <hours> h); free RAM <N> MB; <k> kept for a
  queued prompt - deactivating` and `[nav] idle park begin / end …` (a crossed RAM line still logs `[low-ram park]`).

## The Prompt Queue

- A tab beside the read-only **Summary** tab (the `[Summary | Prompt Queue]` toggle,
  `autoTestingShowsSummary`).
- **The compose row:** three icon buttons (eye = jump to the live tab · `!` = Send now, which confirms
  first · envelope = add to the queue) beside a multiline textarea that grows as you type. Per-message
  actions are a right-click menu over the messages (`_MakePromptMenu`): Copy on every row (a row
  Agentmaster queued copies paste placeholders as the pasted text), Move up / Move down / Delete on
  upcoming rows.
- **History:** a plain Up / Down walks the prompt history (`_BuildPromptHistory`,
  `_ApplyPromptHistoryText`, the in-progress text kept as `_promptHistoryDraft`); a modified arrow keeps
  its caret / selection meaning. **Ctrl+Shift+Up on an empty box** takes the last Pending prompt back
  into the box (`_PopLastQueuedPromptIntoBox` → `TakeLastPendingPrompt`, found and erased in one
  registry `Update`; logged `[nav] queue-pop`). Focus returns to the box after a queue or send
  (deferred past the Send-now confirm).
- **The unsent draft:** clicking or tabbing into the EMPTY box pulls the session's unsent input-box
  draft in (`_MaybePrefillPromptFromDraft`: the live read, else the remembered draft,
  `PickCurrentPromptText`; gated on edit intent — `GotFocus` with `Pointer|Keyboard` or a `Tapped` —
  and deferred one tick; managed Claude only; one-shot per (session, draft), `_promptPrefill*`; a copy:
  the draft stays in the tab). A non-empty box is reconciled by `EvaluateDraftPull`: an empty box is
  filled; a box whose text the draft strictly continues is extended in place only when that text came
  from Agentmaster (the provenance guard); a box ahead of the draft is never touched; a different draft
  is offered by the pull button beside the templates icon (`_pullDraftBtn`, `\xE896`; shown when the
  box is contained in the draft, or both exceed 50 chars and agree ≥ 80% by `DraftSimilarityPercent`).
  The placeholder text advertises the pull. Logged `[nav] compose pull-draft <sid8> src=… how=…`.
  ⚠ A text-only edit of the draft in the terminal raises no notify, so the button updates on the next
  Manager interaction (PENDING_INPUT.md §8a–§8b). A long paste shows here as its label, as in the tab, and is
  queued and sent with its real text (`_ComposedPrompt`, §8f).
- **The runner toggle** at the tab's top right: gray ○ Paused / green ● Auto, flipping on click
  (`_CycleAutorunner` / `_UpdateAutorunnerButton`). A pause the runner made itself says why (DELIVERY.md §22): an
  interrupt hold reads `Paused → Auto on your next message`, an error's pause `Paused → Auto once the session works
  again` (both hollow, green), the pause after an undelivered prompt `Paused, a prompt did not reach Claude`
  (goldenrod).
- **The queue view** shows every message the session got: a chronological SENT summary (each row tagged
  **auto** in blue — queued and injected by Agentmaster — or **typed** in amber — typed into the
  terminal) over UPCOMING (Pending / Held).
- **Templates** (save / apply / apply to every session in a folder) sit behind a paper icon at the
  textarea's top right, inline rather than in a Flyout so the name box gets keys.

## The launch row

- `AgentLaunchBar` (shared with the launcher card — the side panel's "+" and the tab strip's "+", TAB_STRIP.md *The
  + button: the launcher*): the agent element, the working-folder box with its validation underline and folder
  picker, Launch (with the PRESETS hover menu here; it launches at once, with no dialog — the row has no message and no
  title) and Fork (it opens the fork dialog, AI_TITLES.md §14). A host (`AgentLaunchBarHost`) supplies the callbacks, the
  picker's parent panel, the dialog anchor and the window's one recent-folders list (`AgentLaunchRecentDirs`,
  `AgentManagerContent::LaunchRecentDirs`); `Shutdown()` stops the hover timer and closes an open menu and picker.
- **The kind chip** (the user's picks of 2026-11-14, "Chip opens a menu" — "on all menus of this kind"; NOT BUILT yet):
  the agent element is a chip, `● Claude ⌄`, whose click opens a menu of **Claude**, **Codex** and **every Windows
  Terminal profile** of the new-tab menu (folders as submenus, the default bold, each with its icon); it replaced the
  Claude ⇄ Codex toggle (`AgentLaunchBarHost::kindMenu`; `codexToggle` stays set as the fallback). Picking a shell turns
  Launch into **Open \<profile\>** and opens that profile as a new tab in the box's folder, in front (a shell has no card
  on the page to select): the page's `_LauncherSpawnShell`, wired by `SetShellLaunchHandler` /
  `SetShellChoicesProvider` / `SetLaunchIconFactory`. This row's kind is its own per window (it starts on Claude, as the
  toggle did); only the launcher card remembers its last pick (`launcherKind`).
- **Live validation** (`_ValidateLaunchBox`): an existing folder → neutral, "Launch Claude"; a session
  id with a transcript on disk (`LooksLikeSessionId`, `ClaudeConversationExists`) → green,
  "Resume session" + Fork (`_ResumeSessionFromDisk` / `_ForkSessionFromDisk`); a creatable absolute path
  → amber, "Create & Launch Claude" (`_EnsureLaunchDirExists`); a missing id or malformed path → red,
  disabled. With the kind on Codex the box takes folders only ("Launch Codex", "Create & Launch Codex"), and on a shell
  likewise ("Open PowerShell", "Create & Open PowerShell"; an empty box opens the profile's own starting directory).
- **The folder picker** (`Primitives::Popup`, opened by a pointer or keyboard focus, never a
  programmatic one): Browse…, RECENT (up to `recentDirsLimit`, default 10, the current folder excluded),
  RECENT MATCHES (fuzzy-ranked while typing), GIT WORKTREES, MATCHES / SUBFOLDERS (leaf-prefix
  filtered, `LeafStartsWith`) and `..`; a click navigates and re-lists. It is sized against the window
  (`_LayoutPathPicker`: width ≤ 90% of the pane, height ≤ 90% of the window and the room below the
  box; re-laid on resize by the tick-deferred `_QueuePathPickerRelayout`).
- **The PRESETS hover menu** over Launch: a mouse hover opens it at once, a touch after a 450 ms hold.
  One click launches while it is up: the flyout's light dismiss eats the press, so `Closing` arms it
  (the physical button down by `GetAsyncKeyState`, or the pointer message by `GetPointerInfo`), and the
  release over Launch (`_OnLaunchButtonReleased`) or the release watch (`_OnLaunchReleaseWatchTick`, a
  15 ms timer until the release) completes it; `ClickLaunch` ignores a second click within the
  double-click time; every arm and completion logs `[launchbar]`.
- `Focus()` focuses the box. ⚠ Read a focus arrival in `GettingFocus` (`_cwdBoxFocusArrival`): a
  programmatic focus reads as Pointer/Keyboard by `GotFocus`; a programmatic text write is marked
  (`_programmaticTextPending`) so its late `TextChanged` opens no picker; an open picker re-anchors
  after the next layout pass (`_ArmPathPickerReanchor`).

## Rebuild cost

- The board and tree rebuild from registry snapshots, and only while the page is on screen
  (`SetLensVisible`, driven from the tab-switch funnel; a hidden lens marks itself dirty and catches up
  once on show). Every lens trigger goes through `_Refresh`.
- …and only while the page's window is the FOREGROUND window: a page on screen in a minimized window or behind
  another window marks itself dirty too, and catches up once when its window is activated
  (`NoteWindowActivated`, queued at Low priority behind the activation's own paint; UI_THREAD.md §18). Until then
  a background window's board shows the state it last drew.
- **Virtualized and edited in place** (UI_THREAD.md §20j item 4; the owner's pick "The side panel's full recipe",
  2026-12-04; the side panel's recipe, SIDE_PANEL.md §2f). Each STATE column of the board and the Explorer Tree
  (LOCAL / GLOBAL) holds only the cards / rows near its viewport — `[top spacer][realized][bottom spacer]`, the
  planner `VirtualListWindow.h`, the fewest edits `KeyedListDiff.h` — and every card or row has a KEY
  (`BoardVirtualList.h`'s `CardKeyBuilder`: every fact it draws, framed): a refresh keeps each realized element
  whose key still matches, remakes a changed one in its place, and builds only rows that scroll near the viewport.
  So a show (Home) touches only what changed while the page was hidden. The pieces: `_RebuildBoard` writes each
  column's rows (ids, keys, `_boardSnapshot` indexes) and `_SyncBoardColumnRealized` realizes them;
  `_RebuildTree` writes `_treeRows` (`TreeRowSpec`: folder headers, session rows, the rename box, the empty-tree
  line — folders grouped ONCE by `NormDirKey`) and `_SyncTreeRealized` realizes them; `_boardSnapshot` (the
  refresh's `SnapshotLive`) is kept until the next refresh, so a row a scroll brings in is built from the data its
  key was computed from; the ticks' lists (`_cardTimingBinds`, `_cardProgress`, `_cardWarmShown`,
  `_boardCardsById`, `_rowTimingBinds`, `_treeRowsById`) are rebuilt from the realized elements after each pass;
  `BringSelectedIntoView` realizes the selected card's and row's rows first (`RowsAroundRow`); a refresh that
  re-entered a pass is deferred a tick (`_AnyRealizePassRunning`). The External column and the EXTERNAL tree keep
  plain lists (a handful of rows).
- **One card height per column:** the stride is measured once per column from the first realized cards and
  every card is pinned to it; so a card's optional parts no longer change its height — the tag strip, the timing,
  model and queue rows are always there (empty when they have nothing), the unsent draft's dots lead the queue row,
  the codex pill sits beside the folder, and in the Error column the reason is clamped to two lines (its tooltip
  has all of it). Tree rows (not the rename box) are pinned to the tree's measured row height.
- `SetExternalClaudes` goes through the paced path (`_RefreshFromRegistryEvent`) like every registry change.
- Live sessions only (`SessionRegistry::SnapshotLive()`); menus are built lazily (`_MakeLazySessionMenu`,
  `_MakeLazyExternalMenu`, filled in `Opening`); `LoadDirColors` is cached by the file's (size, mtime);
  `AgentmasterStateDir()` re-asserts its folder at most every 2 s; the package family name is memoized;
  the reopen count has a 5 s TTL.
- The registry-driven rebuild gap follows the rebuild's cost (`AgentMaster/RefreshPacing.h`: 2× the last
  rebuild, 250 ms – 5 s, the gap stamped after the rebuild returns); a rebuild of ≥ 1 s logs
  `[manager] slow rebuild …` at most once a minute.
- ⚠ Never add per-card disk, registry or syscall work (resolve once per rebuild, or cache by file
  stamp), never attach an eagerly built flyout to a rebuilt element, and never call `Snapshot()` on a
  periodic path that needs only live sessions (use the narrowest lean read: `LiveTabBindings`,
  `GetTabToken`, `GetKind`, `GetForCards`, `GetWithoutQueue`, `SnapshotLiveForScan`, `SnapshotLiveForCards`,
  `HeadlinesOf`). A loop over a window's tabs that asks which session each one hosts builds one
  `AgentClaudeTabIndex` for the pass, never a `_ClaudeSessionForTab` per tab (UI_THREAD.md §19).
- A tab switch logs `[tab-switch-slow]` (a 4-lap breakdown when it takes ≥ 250 ms) and
  `[tab-switch-settle]` (when the UI thread is not idle again within 750 ms). A terminal's ticket lock
  (`til::recursive_ticket_lock`) held for seconds by its output or render thread blocks the UI thread's
  pointer handlers; `tools/livesample.exe lockwatch <pid> <uiTid> 24000 40` names the holder (⚠ it
  suspends threads: use it on dev; on production use `tools/stacksnap.cpp`, which never does).
