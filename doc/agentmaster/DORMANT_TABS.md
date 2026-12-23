# Dormant tabs without a terminal

Not implemented. The design of stage 4 of pressure point 4 (PRESSURE_POINTS.md): a dormant tab - one whose session has
not started in this run - holds no terminal control at all until it is first needed. The owner's pick for item 4 was
"All + dormant tabs without a terminal"; stages 1-3 (the connection's environment, the deferred badge, the lazy tab
menu) are committed; this one needs dev builds and live tests at every step, so it starts from this inventory.

## What a dormant tab is today

- A reopened window's managed tabs come back dormant (`_RestoreWindowTabs` -> `_RestoreArchivedSession` ->
  `_LaunchClaudeSession(..., restored)`): each gets a real `ConptyConnection` (not started), a `TermControl` (its whole
  `TermControl.xaml` tree: SwapChainPanel, scroll bar, search box, the two CommandBarFlyouts with 9 AppBarButtons), a
  `ControlCore` and a `Terminal`, through `_MakePane(args, ..., existingConnection)`.
- The connection starts on the control's first non-zero layout (CLAUDE.md "A ConPTY connection starts on the control's
  first non-zero layout"), i.e. when the tab is first shown, or when `_ActivateDormantSession`
  (TerminalPage.AgentObserver.cpp) calls `InitializeWithSize` / `StartDormantConnection` for a tab that is not shown
  (Activate, the restore wake, Telegram's reactivate, a fork's start).
- `_DeactivateManagedTab` parks a running tab the same way: it swaps a fresh never-initialized control into the
  session's pane. `SessionInfo::started` mirrors the state (the liveness sweep reconciles it).
- Cost per dormant tab after stages 1-3: the control's XAML tree and its event registrations, the core and terminal
  objects, the connection object. The option page estimated ≈150-250 MB at 1,193 tabs beyond stages 1-3.

## The design

- **`DormantPaneContent`**, a new `IPaneContent` (the pattern of `ScratchpadContent`): an empty, cheap root element and
  the LAUNCH RECIPE - everything `_LaunchClaudeSession` needs to build the real connection and control later (the
  spawn spec or the restored record's id, the profile's NewTerminalArgs, the tab token if one must survive). Its
  `GetNewTerminalArgs` answers like the terminal's would, so persistence and duplication keep working.
- **One materializer**, `_MaterializeDormantTab(tab)`: builds the connection and the `TerminalPaneContent` from the
  recipe and swaps it into the pane - the reverse of `_DeactivateManagedTab`'s swap, reusing its pane-content
  mechanics - then binds what a launch binds (the injector, the prompt submitter, the Enter presser, the roster entry,
  the badge through `_AttachClaudeOverlay`). It never starts the connection itself; layout or
  `_ActivateDormantSession` does, exactly as today.
- **Who materializes**: the tab's first selection (in `_UpdatedSelectedTab`, BEFORE the tab's content goes into
  `_tabContent`, so the first layout starts it as today); `_ActivateDormantSession` (Activate, Activate All, the restore
  wake's pacer, Telegram, a fork); a drag of the tab to another window (or the target window re-creates it dormant).
- **Deactivate** produces a placeholder instead of a never-initialized control, so every park also frees the control.
- **The setting**: `dormantTabsWithoutTerminal` (default OFF until the live checks below pass on dev; then ON).
  Off = today's behavior byte for byte; on = restored and parked managed tabs get the placeholder.

## The seams (each must be read and decided before the code)

1. **The liveness sweep** (the lanes tick's `TabLanes::JudgeLiveness` + `_LaneArchiveDead`, TerminalPage.AgentLanes.cpp): it archives a session whose
   pane it can pinpoint by tab token when that pane is GONE from the tab, with a carve-out for a window-restored tab not
   yet entered (a never-started resume connection). A placeholder must fall under the carve-out - never "pane gone" -
   or every dormant session would be archived. Its `started` reconcile must read a placeholder as dormant.
2. **`_ControlForSession`** (24 callers: 19 in TerminalPage.AgentObserver.cpp, 2 in .AgentMessaging.cpp, 1 each in
   .AgentTurns.cpp, .AgentWindowRecord.cpp, TerminalPage.cpp) and 22 direct `GetActiveTerminalControl()` /
   `GetTermControl()` reads in the TerminalPage.Agent*.cpp files: each is classified as (a) must materialize first
   (it starts or types into the session), (b) reads facts and treats "no control" as dormant (sweeps, scans, screen
   pictures - a parked tab already has no picture), or (c) only runs on the focused tab, which is always materialized.
3. **The roster and the Fleet Observer** (`PublishRoster`, the lanes tick's reconcile and `_ObserverProbeBindPass`): a placeholder has
   no connection, so no `WT_SESSION` and no shell pid; nothing runs, so nothing needs correlating. The binder must not
   read the missing entry as "tab without its claude" (the duplicate-host and re-home paths).
4. **Delivery** (the injector, `SubmitPrompt`, the draft swap, the Enter-retry watch, `/enter`, Esc / Enter from
   Telegram): today a dormant tab is refused ("never types into a dormant tab"); the refusal must hold when no control
   exists, and the bind must happen at materialization.
5. **The restore wake** (`RestoreWakeBarrier`, `RestoreWakePacer`, TerminalPage.AgentWindowRecord.cpp ~1315): it starts
   mid-turn tabs without showing them - through `_ActivateDormantSession`, which materializes first.
6. **Windows Terminal's own paths** over every pane (settings reload `UpdateSettings`, broadcast input, find, export,
   restart connection, split, duplicate, read-only, the tab's title from the control's OSC title): the placeholder
   implements `IPaneContent` so each is a no-op; the managed tab's title is the pinned override (Rule #11), so a
   missing control title changes nothing.
7. **Drag, tear-out and cross-window docking** (TAB_STRIP.md "Dragging tabs"): moving a placeholder tab must move the
   recipe (or re-create the tab dormant in the target window), never a half-made control.
8. **The window record** (`_CaptureWindowRecord`): managed tabs persist as session-id refs from `_claudeTabs`, so a
   placeholder persists like any dormant tab; held tab refs (PERSISTENCE.md §16) are unaffected.
9. **The automatic restart, the conversation hold, the fork stop watch** (HOOKS.md): each acts on a started session;
   each must find "no control" as "not started" and never materialize by accident.
10. **The e2e driver** (`e2e/`, AutomationIds `am.*`): flows that read a dormant tab's terminal (none should) and the
    "Activate" flows (TAB-K2, the restore-wake flows) are the regression net.

## Live checks (a dev build with the setting on)

A restored window of 300+ tabs: heap census and vadmap before / after (the dormant control trees gone); every
dormant tab starts on first selection exactly as today (resume, draft re-typed); Activate, Activate All, the restore
wake, Telegram's reactivate and a fork start a placeholder tab; Deactivate leaves a placeholder; a dormant tab dragged
to another window and torn out; the liveness sweep archives nothing for an hour; Copy ▸ Transcript, the summary, the
side panel card and the notification card of a dormant tab; settings reload and theme change with dormant tabs.
