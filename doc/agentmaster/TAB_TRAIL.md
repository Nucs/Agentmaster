# The tab trail: Back and Forward through the tabs you visited

Written 2026-11-25. NOT BUILT. The next build must PURGE: `TerminalPage.h` gained data members, and
`TerminalSettingsModel/AllShortcutActions.h` gained three actions, which changes the generated `ShortcutAction` enum and
`ShortcutActionDispatch.idl`.

Agentmaster records the tabs you look at, in every window, as one trail. You can go Back and Forward along it, as in a
browser. The trail survives a restart.

Code:
- `AgentMaster/TabTrail.h`: the pure model. The engine harness tests it (`tests_tabtrail.cpp`, `TestTabTrail`).
- `TerminalPage.AgentTabTrail.cpp`: the process-wide hub and each window's part of the trail.
- `TabRowControl.xaml`: the `‹` `›` buttons.
- `Persistence.{h,cpp}`: `tab-trail.json`.
- `TerminalSettingsModel`: the actions `agentTabTrailBack`, `agentTabTrailForward` and `agentTabTrailList`.

## 1. The user's request and picks

The request, 2026-11-25: "I want moving between tabs history to be recorded so we can go back or forward like in
browser. can you please suggest me where/how user can use the history to navigate".

The user picked from live mockups (AskUserHtmlQuestion) the same day:

| Question | Pick | Not picked |
|---|---|---|
| Where | **‹ › in the tab row** (left of Home) and the **History list** | the mouse's thumb buttons, the side panel's header, a separate "keyboard" and "command palette" entry |
| Keys | **Alt+[ / Alt+]**, keys Windows Terminal does not bind | Alt+← / Alt+→ (on 2026-09-25 the user had Alt+← given back to Windows Terminal), Ctrl+Alt+← / → (Rider's), no key |
| Scope | **Across windows**: one trail for the app | one trail per window |
| Rules | **Skip pass-through tabs**; **Closed sessions stay listed**, with the user's note "there will be a dialog where user needs to click open with info of what it is"; **Remember across restarts** | the Agent Manager page as a stop |

How the picks were read:
- The user did not tick "Keyboard shortcuts" under Where, but did pick a key pair. The keys are bound.
- The command palette entries appear anyway: every Windows Terminal action with a name is listed in the palette and in
  Settings ▸ Actions.
- The mouse's thumb buttons (XButton1 / XButton2) do nothing.

## 2. What the user sees

- **‹ ›** sit left of Home in the tab strip's header, the order a browser's toolbar uses.
  - With Home, they sit on the row's middle line, level with `+` and `▾`, however tall a two- or three-line tab title
    makes the row (TAB_STRIP.md "‹, › and Home, centred on the row").
  - A click goes one stop back or forward.
  - A right-click, Shift+F10, the Menu key, a finger's hold, or a mouse press held for half a second opens that
    direction's list. It works like the browser's back-button menu.
  - A button is disabled when nothing lies that way.
  - A button is dimmed (it still opens its list) when only closed sessions lie that way.
  - The tooltip names where a click goes: "Back to “kvnode” (Alt+[)", plus "in window “Ops”" when the stop is in another
    window.
  - Ids: `am.strip.back` and `am.strip.forward`. Item status: `""` (a step exists), `closed sessions only`, or `nothing`.
- **Alt+[ / Alt+]** step Back and Forward wherever Ctrl+Tab works, including over a focused text box on the Agent Manager
  page (`_ManagerPaneNavPreviewKeyDown`).
  - They are always handled. With nowhere to go, the boundary sound plays (the sound Alt+↑ / Alt+↓ make at the first
    or last prompt), and the key never reaches claude or the shell.
  - A key step peeks an auto-hidden tab row for 1.5 s, as Ctrl+Tab does.
  - defaults.json binds `alt+vk(219)` and `alt+vk(221)`, the [ and ] KEYS. A binding that names the character is
    resolved through the keyboard layout active when the settings load (`VkKeyScanW`). Under the Hebrew layout `]`
    resolves to VK 219, the [ key itself (checked on this PC with `VkKeyScanEx`, 2026-11-25: US `[`→219 `]`→221, Hebrew
    `[`→219 `]`→219), so `"alt+]"` would land on Back's key. VK 219 / 221 are scan codes 0x1A / 0x1B in both layouts.
    Settings shows the bindings as Alt+[ / Alt+].
- **The lists** are menus built when they open.
  - The half lists (‹ or ›) show the stops that way, nearest first, at most 15, and end with **Tab history…**.
  - The whole list (**Tab history…** in the tab row's `▾` menu, the palette's "Tab history…", or a key the user binds
    to `agentTabTrailList`) shows every stop, newest first. It has an AHEAD — FORWARD section, the stop where you are,
    and a BEHIND — BACK section.
  - Each row shows the tab's state dot (a terminal glyph for a shell) and its live title.
  - The dim right-hand column shows "you are here", or "closed ·", the other window's name, and how long ago you left
    the stop.
  - The tooltip shows the folder. A dormant tab's tooltip says that going there starts it.
  - Ids: `am.strip.history.row.<index>` and `am.strip.history.all`. In the `▾` menu: `am.strip.menu.tabHistory`.
- **A closed session's row** is dimmed. Clicking it opens a **dialog** ("Reopen this closed session?") that shows:
  - the title, folder and branch;
  - the agent (Claude Code or Codex);
  - its state when it closed;
  - when it was created and when it was last active;
  - when you left it;
  - its waiting prompts;
  - its note (the first 400 characters);
  - the session id.

  The buttons:
  - **Open** resumes the session as a tab in this window, through `_ResumeSessionFromDisk`. If the session opened
    somewhere else in the meantime, Open jumps to it instead.
  - **Transcript** opens the reading view.
  - **Cancel** closes the dialog.

  The dialog has buttons only and is tagged agentmaster-dark (CLAUDE.md: a text box in a ContentDialog gets no keys
  under XAML Islands). One dialog at a time per window.

## 3. The rules (TabTrail.h)

- **A stop** is a tab you arrived at and stayed on.
  - A **session stop** is named by its session id (`SessionInfo::id`). It survives restarts, moves to another window,
    and Deactivate.
  - A **shell stop** is named by its FIRST terminal's WT_SESSION, lowercased. Focusing another pane of a split does not
    rename it. Its content (the connection) moves with the tab to another window.
  - The Settings tab and the **Agent Manager page are not stops**.
- **An ordinary visit** is anything except the trail's own Back, Forward or list jumps: a click on a tab, Ctrl+Tab,
  Alt+→, a card's double-click, a toast, a launch, or a window coming forward. A visit does the following
  (`TabTrailVisit`):
  1. If you are already on that stop, it only refreshes the stop's facts. A window coming forward is not a new stop.
  2. It stamps the stop you leave, and drops the stops ahead of it (the browser's rule).
  3. **Pass-through:** if the latest ordinary visit ADDED the stop you leave less than 1 s ago (`kTabTrailPassThroughMs`),
     that stop goes too. Only that visit's stop can go: a stop you returned to, or reached with Back or Forward, stays
     however quickly you move on. A negative stay (the wall clock went back) keeps the stop.
  4. A trail that now ends on the same tab returns there: A, then a passed-through X, then A again leaves just A.
  5. Otherwise the stop is added at the end. The trail keeps at most 50 stops (`kTabTrailMaxStops`); the oldest goes
     first.
- **A jump** (Back, Forward, or a list pick) moves the cursor and drops nothing (`TabTrailArrive`). The hub expects the
  arrival for 4 s (`kTabTrailArrivalWindowMs`). The selection that the jump causes, in this window or at the target
  window's activation, only refreshes the stop's facts; it is not recorded as a new visit.
- **Back and Forward** go to the nearest stop in that direction whose tab some window holds and that is not on screen
  (`TabTrailStepTarget`). They step over closed sessions and gone shells. On the Agent Manager page nothing on screen is a
  stop, so Back goes to the stop you were on.
- **A close's successor** is handled by `TabTrailVisitAfterClose`. When you close the tab you are on, Windows Terminal
  shows another tab. If that tab is the nearest live stop behind the closed one, the trail steps back to it: the closed
  stop stays ahead, dimmed, and no duplicate is added. Any other successor counts as an ordinary visit.
- **Only the active window records.** A selection in a background window (a Telegram-driven close, a remote launch) is
  not where the user looks. That window's activation records its tab when the user comes to it. One trail spans every
  window, so moving to another window counts as a stop. A quick Alt+Tab through windows only passes through.
- **The tab switcher** (the command palette's tab-switch mode) previews tabs as you step. The hub records one stop, when
  the palette closes (`_TabTrailNotePaletteClosed`).
- **A conversation switch in place** (/clear, /resume, /handover-here; `_BindClaudeSessionToTab`'s re-home) re-keys the
  stops to the new id (`TabTrailRekeySession`). When a shell tab's `claude` is adopted, its shell stops become the
  session's stops (`TabTrailConvertShellToSession`). After either change, neighbouring stops that name the same tab merge.

## 4. Across windows: the hub

- The trail is ONE per process. It lives in the file-local `TabTrailHub` of `TerminalPage.AgentTabTrail.cpp`. Every
  window runs on the Emperor's one UI thread (UI_THREAD.md), so the trail needs no lock. Only the hub's window list has
  one, because `~TerminalPage` can run on a pool thread.
- Each window registers at engine init (`_TabTrailRegisterWindow`, from `_OnFirstLayout` right after
  `_InitAgentmasterEngine`). It leaves in `~TerminalPage`.
- A window registers functions that hold its page weakly:
  - **holds**: whether it holds a stop's tab. A session's tab is found through `_claudeTabs`, a shell's through
    `_tabTrailShellTabs`. Each is one lookup, not a scan of the strip.
  - **facts**: the title, folder, window name, state dot and whether the tab is dormant.
  - **show**: select the tab, leave the Agent Manager page, reveal the tab in the strip, and bring the window to the front
    (`_FocusClaudeSessionTab`'s recipe).
  - **changed**: repaint ‹ ›.
  - **shellPlaces**: its shell tabs' places.
- Each window keeps `_tabTrailOnScreen`, the stop it shows. It sets the value at every selection and every page show,
  and a re-key updates it. ‹ › and Back / Forward read this value instead of resolving the focused tab's session at every
  trail change (`_ClaudeSessionForTab` scans `_claudeTabs`: UI_THREAD.md §19).

## 5. `tab-trail.json` (Remember across restarts)

- The profile document is `{"version":1,"cursor":N,"stops":[…]}`. Each stop has the fields `kind`, `key` or `shellIndex`,
  `window`, `title`, `folder`, `arrived` and `left`. It is written through `WriteStateDocument`, so it gets the residue
  and the stamp, the state-file guard and the shadow. Its round trip is `TabTrailRoundTrip`. It is registered in the
  older-writer repair with `keepDropped false`, because its loader drops stops on purpose.
- **A session stop** is saved by its id.
- **A shell stop** is saved by its window and its place among that window's shell tabs, in strip order. A WT_SESSION
  means nothing to the next run.
  - At a start the shell stop comes back PENDING: it has no key, is hidden, and is never stepped to.
  - When its window has re-made its shells, the stop takes its tab's key by place (`_TabTrailNoteRestoredShells`). The
    record re-makes shells in strip order. This happens at the end of the batch that `_RestoreWindowTabs` starts
    (`_tabTrailShellsAfterStartupBatch`), or at the end of `_RestoreWindowTabs` when there was no shell.
  - A place the window did not restore is dropped.
  - A window that is not reopened keeps its pending stops until the cap drops them. "Reopen Windows (N)" later can still
    resolve them.
- **When the file is written:**
  - 1.5 s after the latest change (`kTabTrailSaveDelayMs`, per window).
  - At a window's close (`CloseWindow`), before its archive.
  - At a quit (`RequestQuit`, `_QuitForUpdate`). The trail is then FROZEN for the rest of the run, so the teardown of
    the other windows (archived sessions, gone shells) cannot rewrite what the next start reads.
- Before each write, the hub prunes gone shells: a live key that no window holds. A CLOSED SESSION is never pruned. It
  stays, dimmed, so the user can reopen it.
- The first window's registration reads the file once (`[tab-trail] read N stops ...` in hooks.log). An unreadable file
  reads as empty. The state-file guard keeps a copy of it before the next save replaces it (PERSISTENCE.md §15).

## 6. Limits and checks owed

- **A shell's place is approximate.** It counts every non-managed tab in strip order, as the record saves them. A shell
  saved with no actions is not re-made, so the places after it shift by one. The cost: a shell stop could name its
  neighbour after a restart.
- **A shell moved to another window** keeps its key (the connection moves with it). Its stop is found again once the
  new window has shown it (that window records it on arrival). Until then the stop reads as gone, and the next save
  prunes it.
- **Live checks owed on a build:**
  - ‹ › in the header beside Home, at 100 % and 150 %;
  - the hold and the right-click lists (mouse, Shift+F10, touch);
  - Alt+[ / Alt+] on a terminal and on the Agent Manager page (a focused text box);
  - a cross-window Back (the other window comes to the front; no extra stop);
  - Ctrl+Tab stepping leaves one stop;
  - the close successor;
  - the reopen dialog (Open / Transcript / Cancel);
  - a quit and restart with sessions and shells (the trail comes back; shells resolve);
  - the Hebrew keyboard layout.
- **e2e:** no flow is written yet. The ids above are the hooks for one.
