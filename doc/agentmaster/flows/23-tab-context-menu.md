# 23 · The tab's context menu (TCM)

> Conventions and fixtures: [README.md](README.md). Spec: `Tab.cpp` (`_CreateContextMenu`, `_EnableMenuItems`,
> `_AppendDeactivateMenuItems`, `_AppendCloseMenuItems`, the `SetAgent*` visibility setters) and `TerminalPage.cpp`
> (the flyout's `Opening` handler that decides what a tab's menu shows); CLAUDE.md *Persistence + archive/restore*
> (Deactivate, Close), *Settings cog* (launch models, Specify…), *Per-tab link badge* (the copy menu's fields);
> FAVORITES.md; TRANSCRIPT_OVERLAY.md; PENDING_INPUT.md §8 (Copy Current Prompt).

**What shipped.** Windows Terminal's tab menu grew Agentmaster's session actions over the 0.7.x line: **Copy ▸**
(Session Id, Path, Branch Name, Current Prompt, the launch command line, Summary, **Transcript ▸** at five levels),
**Mark Unread**, **Open In Explorer**, the triage move, **Favorite**, **Tags**, **New Session Here** and **Fork
session** with a model per launch (Default, Specify…, the launch models, then the presets), **Restart session**,
**Move tab ▸ Move to start / end**, and **Close tabs to the left**. 0.7.7: **Deactivate ▸** (Deactivate Tab, Other
Tabs, All Tabs) and **Close ▸ Of Same Folder / Other of Same Folder**. 0.7.9: **Show Transcript**, Copy ▸
**Transcript ▸** levels, the presets in every launch menu, Deactivate's left / right / folder scopes, Specify…
remembers the last pick. 2026-12-25 (NOT BUILT): **New Session Here…** and **Fork session…** open a DIALOG — a title
with suggested ones, an optional first message, the model and the preset (TCM-14); until then both were submenus of
models. This file covers the MENU — what it shows on which tab, what is enabled where, and what each
command does; the deeper behavior of Deactivate, Close and the strip lives in [07](07-tabs-park-close-dock.md)
(TAB-01 … TAB-09), of the transcript view in [16](16-transcripts-and-summaries.md).

## Lifecycle model

```text
 right-click a tab ─► Opening: the page decides, FOR THIS TAB NOW (the menu is never cached):
     │                   session or shell · Claude or Codex · adopted or launched · dormant or started ·
     │                   the session's state (the triage item) · the window holds a managed session (★ close-all) ·
     │                   the tab color mode (Change tab color)
     ├─ hover a ▸ item ─► its submenu opens beside it (a second popup)
     ├─ choose an item ─► the menu closes, the command runs on THIS tab (not on the selected one);
     │                   one that ends in "…" opens its dialog or its editor for this tab first
     └─ Esc / click outside ─► closed, focus back to the terminal
```

**The menu, top to bottom** (measured on 0.8.0, a started Claude session tab Waiting for you):

| Item | Session tab | Shell tab | Note |
|---|---|---|---|
| Activate Tab (Shift+Click) | only when DORMANT | — | first item when shown |
| Rename tab (F2) | ✓ | ✓ | |
| Rename Automatically | ✓, never for Codex | — | 2026-12-24, NOT BUILT: the AI writes the session a new title from its conversation; the tab's title pulses until it is in; gray while one is on its way — TCM-12. `test_tab_menu.py` accepts the menu with and without it |
| Set Note… (F3) · Edit Note… (F3) | ✓ | — | SESSION_NOTES.md §3a; the label follows the note |
| Copy ▸ | ✓ | — | Session Id · Copy Path · Copy Branch Name · Copy Current Prompt (Claude) · Claude Launch CLI or Codex Launch CLI · Summary · Transcript ▸ (Show, then the levels) |
| Show Transcript | ✓ | — | 2026-11-26, NOT BUILT: reads "Show Transcript (F4)" — F4, the `agentShowSessionTranscript` action, shows the FOCUSED tab's transcript and closes the view again (TRANSCRIPT_OVERLAY.md §3m); `test_tab_menu.py` accepts both labels |
| Mark Unread | ✓ | — | |
| Open In Explorer | ✓ | — | |
| Move to Idle/Done · Move to Waiting-for-you | by state | — | Waiting / Error → "Move to Idle/Done"; Idle / Done → "Move to Waiting-for-you"; Running / Needs-approval → hidden |
| Favorite · Unfavorite | ✓ | — | the label follows the star |
| Tags | ✓ | — | |
| Filter ▸ | ✓ | — | 2026-11-14, NOT BUILT: the side panel card menu's Filter lines for this session (Folder ▸ — a click on Folder itself picks the whole working folder —, State, the tags or Untagged, Branch, Fork family; Pause / Resume filter and Clear all filters while the panel's row holds a chip); a pick filters this window's side panel and brings its cards on screen — TCM-10 |
| Split tab | ✓ | ✓ | |
| Move tab ▸ | ✓ | ✓ | Move tab to new window · Move right · Move left · Move to start · Move to end |
| Change tab color | ✓ | ✓ | disabled in the "Remove colors" mode |
| Export text · Find | ✓ | ✓ | |
| New Session Here… | ✓ ("New Session Here" for Codex: at once) | ✓ | the new-session card on this tab's folder (TCM-14). Before 2026-12-25 "New Session Here ▸": Default · Specify… · the launch models · (presets) · Add presets…; `test_tab_menu.py` accepts both forms |
| Restart session | ✓ | ✓ | |
| Fork session… | ✓ ("Fork session" for Codex: at once) | "Fork session" = Windows Terminal's duplicate tab | the fork dialog (TCM-14). Before 2026-12-25 "Fork session ▸" with the same submenu |
| Deactivate ▸ | ✓, never for an ADOPTED session | — | a mouse or pen click on the line itself parks this tab, like Deactivate Tab (2026-11-14; nothing for a dormant tab — TCM-11) · Deactivate Tab (disabled when dormant) · Tabs to the Left · Tabs to the Right · Other Tabs · Of Same Folder · Other of Same Folder · All Tabs · Deactivate All Idle Tabs (2026-10-24, NOT BUILT: the window's Idle sessions — asking "This window / All windows" first when other windows hold Idle tabs too; disabled while none would park in any window — flows/07 TAB-02 phases 7–8) · Deactivate All Waiting-for-you (2026-11-04, NOT BUILT: the same for the window's Waiting-for-you sessions, which keep that state when parked; its own gate — flows/07 TAB-02 phases 9–10) |
| Close ▸ | ✓ | ✓ | a mouse or pen click on the line itself closes this tab, like Close tab below it, with the same question first (2026-12-24, NOT BUILT — TCM-13) · Close tabs to the left · Close tabs to the right · Close other tabs · Of Same Folder · Other of Same Folder (session) · Close all tabs · ★ Favorite & close all tabs (when the window holds a managed session) · Close pane (only when the tab is split) |
| Close tab | ✓ | ✓ | |

**Accessible names (UI Automation).** The menu is a MenuFlyout in its own popup window; every item is a `menu item`
named by its text (class MenuFlyoutItem, or MenuFlyoutSubItem with an expand state); a hidden item is absent, a
disabled one has IsEnabled false; a submenu opens in a second popup window.

---

### TCM-01 · The menu fits the tab it was opened on

> **Since** 0.7.x · **P0** · **Needs** F-S, the default shell tab · **Spec** `TerminalPage.cpp` flyout `Opening`

**Promise.** A session tab's menu offers the session actions; a shell tab's menu offers none of them (and no
Deactivate); a parked tab offers Activate; every item reflects the tab NOW, not when the menu was first built.

**Phases**
1. **Session tab.** *Do:* F-S; right-click the session's tab. *Expect:* exactly the "Session tab" column above, in
   that order, with "Move to Idle/Done" (Waiting for you) and "Favorite"; Close ▸ includes Of Same Folder, Other of
   Same Folder and ★ Favorite & close all tabs.
2. **Shell tab.** *Do:* right-click the window's PowerShell tab. *Expect:* none of Copy ▸, Show Transcript, Mark
   Unread, Open In Explorer, the triage item, Favorite, Tags, Deactivate ▸; Fork session is a plain item (no
   submenu and no "…"); Close ▸ has no folder items but still ★ Favorite & close all tabs (the window holds a session).
3. **Dormant tab.** *Do:* Deactivate ▸ Deactivate Tab on the session (or restart, F-RS). *Expect:* "Activate Tab
   (Shift+Click)" is the FIRST item; Deactivate ▸ Deactivate Tab is disabled; the other Deactivate scopes stay
   enabled.
4. **A shell that became a session.** *Do:* in the PowerShell tab run `claude`, send a prompt. *Expect:* once the
   Fleet Observer binds it (its first prompt), the same tab's menu shows the session items — but Deactivate ▸ stays
   hidden (an ADOPTED session's ConPTY is the user's shell).

**Edge cases**
- **E1 The triage item follows the state** — Running → absent; Waiting → "Move to Idle/Done"; Idle → "Move to
  Waiting-for-you"; Error → "Move to Idle/Done" (the error dismissal).
- **E2 Favorite's label** — "Unfavorite" on a starred session.
- **E3 "Remove colors" tab coloring** (the cog) → Change tab color disabled on every tab.
- **E4 A Codex session** → Copy ▸ shows "Codex Launch CLI" and no "Copy Current Prompt"; its new-session and fork lines
  have no "…" and act at once.
- **E5 The launch models change** in the cog → the two dialogs' MODEL pills show the new models at the next open (no
  restart).
- **E6 A window with no managed session** → ★ Favorite & close all tabs is hidden.

---

### TCM-02 · Position decides what is enabled

> **Since** 0.7.x · **P1** · **Needs** three tabs (F-S2 + the shell) · **Spec** `Tab::_EnableMenuItems`

**Promise.** An item that could reach no tab is grayed, never a silent no-op: the gates follow the tab's position.

**Phases**
1. **Left-most tab.** *Expect:* Close ▸ Close tabs to the left, Move tab ▸ Move left and Move to start, Deactivate ▸
   Tabs to the Left — disabled; their right twins enabled.
2. **Right-most tab.** *Expect:* the mirror image: the "right" / "end" items disabled.
3. **A middle tab.** *Expect:* every position item enabled.
4. **One tab only.** *Expect:* Close other tabs and Deactivate ▸ Other Tabs disabled.

**Edge cases**
- **E1 An enabled scope that reaches only shells** (Deactivate ▸ Tabs to the Right over shell tabs) parks nothing:
  `[nav] deactivate-done … parked=0` — enabled by position, not by content (documented, not a defect).
- **E2 The two state items are the ones gated by CONTENT** (Deactivate All Idle Tabs since 2026-10-24, in 0.8.1;
  Deactivate All Waiting-for-you 2026-11-04, NOT BUILT): each enabled only while a window — this one, or another one, which the
  click's "This window / All windows" question reaches (flows/07 TAB-02 phases 8 and 10) — holds a session in its
  state (Idle / Waiting-for-you) that a park would accept (the page counts them at the flyout's Opening), whatever
  the tab's position; each has its own gate, so one can be enabled while the other is grayed. They are also the
  only Deactivate items that can ask before they park.

---

### TCM-03 · Rename tab (F2) renames the session everywhere

> **Since** ≤ 0.7.7 · **P0** · **Needs** F-S · **Spec** CLAUDE.md Correctness Rule #11

**Promise.** One title: renaming the tab renames the session on every surface and on disk.

**Phases**
1. **Rename.** *Do:* tab menu → Rename tab (F2); select all; type `alpha`; **Shift+Enter** (the default commit mode,
   "click away or Shift+Enter": a plain Enter types a line break into the title). *Expect:* the box closes; the tab
   reads `alpha`; within ~1 s sessions.json's title is `alpha`; the side panel card and the board card read `alpha`;
   the window title reads `alpha`. *Check:* [ENG] sessions.json; [UI] the strip, the panel, the board; [LOG] `[nav]
   rename`.
2. **Restart.** *Do:* F-RS. *Expect:* the restored tab is titled `alpha`.

**Edge cases**
- **E1 A blank rename** (select all, Delete, Shift+Enter) → rejected: the title stays `t1` everywhere — today the
  session keeps it but the TAB shows Claude Code's own terminal title (TCM-K1).
- **E2 Surrounding spaces** (`  beta  `) → stored and shown as `beta`.
- **E3 Esc** → cancels, the title unchanged.
- **E4 F2** on the selected tab opens the same box.
- **E5 The commit mode** — the default ("click away or Shift+Enter"): Enter adds a line break (a multi-line title),
  Shift+Enter or a click outside commits; the cog's "Enter" mode: Enter commits.

---

### TCM-04 · Copy ▸ puts the session's facts on the clipboard

> **Since** ≤ 0.7.7; Transcript ▸ levels 0.7.9 · **P1** · **Needs** F-S in a git repository (`git init -b feature/x`)
> · **Spec** `AgentCopyActions.h` / `AgentTabOverlay.Actions.cpp` (`CopySessionField`)

**Promise.** Each Copy item puts exactly one fact of THIS session on the clipboard, the same as the badge's copy menu
and the board's.

**Phases**
1. **Session Id** → the conversation id (a GUID == sessions.json `id`).
2. **Copy Path** → the session's effective working folder (`C:\e2e\w\<test>\t1`).
3. **Copy Branch Name** → `feature/x`. *Edge:* a folder outside git → the clipboard is left unchanged (nothing to
   copy).
4. **Copy Current Prompt** → type `draft text` into the box WITHOUT sending; the item copies `draft text`; the box
   keeps it.
5. **Claude Launch CLI** → a PowerShell-runnable line: `& "…claude.exe" … --settings "…" … <the session id>`.
6. **Summary** → the full summary box, holding the session id and the first prompt.
7. **Transcript ▸ Default** → Markdown holding `ready` (the first prompt) and the reply.

*Check:* [OS] the clipboard; [LOG] one `[nav] copy <field>` per item (`session-id`, `path`, `branch`,
`current-prompt`, `claude-cli`, `summary`, `transcript-default`).

**Edge cases**
- **E1 A paste placeholder** in the draft (`[Pasted text #1 +40 lines]`) → Copy Current Prompt copies the pasted text
  itself (PENDING_INPUT.md §8e).
- **E2 A fork with no messages** → Summary and Transcript copy the SOURCE's conversation (TRANSCRIPT_OVERLAY.md §3e).

---

### TCM-05 · Show Transcript, Mark Unread, Open In Explorer, Favorite, Tags

> **Since** ≤ 0.7.7; Show Transcript 0.7.9 · **P1** · **Needs** F-S2 · **Spec** TRANSCRIPT_OVERLAY.md;
> NOTIFICATIONS.md §8; FAVORITES.md §5

**Phases**
1. **Show Transcript.** *Expect:* the reading view over the window (one tab per level, the conversation as Markdown);
   Esc closes it and the terminal gets the focus back (no ESC reaches claude). *Check:* [LOG] `[nav] transcript-show
   <sid8>` and `transcript-close <sid8> (esc)`.
2. **Mark Unread** on B while A is selected. *Expect:* B's dot grows the flash ring; the taskbar count reads 1;
   selecting B clears both. *Check:* [LOG] `[nav] mark-unread`; [OS] the overlay icon.
3. **Open In Explorer.** *Expect:* a File Explorer window on the session's folder. *Check:* [OS] a new explorer.exe
   window whose title is the folder's name; [LOG] `[nav] open-path`.
4. **Favorite.** *Expect:* the menu item reads "Unfavorite" at the next open; the tab wears the favorite crown;
   `session-store\<id>.json` holds `"favorite"`. Unfavorite reverses all three.
5. **Tags.** *Expect:* the Tags panel opens under the tab: a name box (with the keyboard focus), the color
   swatches, the tag list; a typed name + Enter adds the tag (`N of M tags`, the session store's `tags`); Esc
   closes it on the key-up and reaches nothing else — a running turn goes on — and the keyboard goes back to the
   terminal. *Check:* [UIA] the focused element is the edit `tag name` from ~one tick after the open and stays it
   past the menu's close; after Esc, a `TermControl`; [LOG] `[focus] tab menu closed while the keyboard is in an open
   popup (Windows.UI.Xaml.Controls.TextBox): no hand-back to the terminal` and `[focus] the Tags panel closed: the
   keyboard went back to …`. On 0.8.0 the focus stayed in the terminal (TCM-K2, fixed in code 2026-10-23, NOT BUILT
   into a release).

---

### TCM-06 · Move tab ▸ reorders the strip

> **Since** ≤ 0.7.7 · **P1** · **Needs** three tabs · **Spec** `TerminalPage::_TryMoveTab`

**Phases**
1. **Move to start** on the right-most tab → it is first; the selection stays where it was. *Check:* [LOG] `[nav]
   tab-move <ident> idx=2 -> 0`.
2. **Move right / left / to end** → one step / the end, each logged.
3. **Move tab to new window** → a second window opens holding the tab; the session's claude keeps running (same pid);
   the first window's LOCAL side panel no longer lists it, the second's does. *Check:* [LOG] `[move-out] <id>
   (Claude tab leaving this window; …)` and `[nav] move-out <sid8> (tab moved to another window)` (the gesture's tear-out
   logs `tab-send-to-window … win=-1` instead).

**Edge cases**
- **E1 The moved tab was selected** → it stays selected, its neighbor is NOT marked read (TAB-08).

---

### TCM-07 · New Session Here… and Fork session… start a new session from this tab

> **Since** ≤ 0.7.7; models 0.7.x; presets 0.7.9; the dialogs 2026-12-25 (NOT BUILT; what they add is TCM-14) · **P0** ·
> **Needs** F-S, mock · **Spec** CLAUDE.md *Settings cog* (launchModels, Specify…); HARNESSES.md; AI_TITLES.md §14

**Promise.** Both start a NEW managed session from the tab they were opened on — New Session Here in its folder, Fork
session as a branch of its conversation — on the model picked in the dialog that the line opens (in its submenu on a build
before 2026-12-25: `launchdialogs.py` `new_session_from` / `fork_from` do either, so the tests run on both).

**Phases**
1. **New Session Here…, then Enter.** *Expect:* a new tab (selected), a new session id, the same folder, titled by the
   folder; a fresh conversation (its first request to the mock carries no earlier messages). *Check:* [LOG] `[nav]
   open-new claude dir=<folder>` … `done new=<sid8>`.
2. **Fork session…, then Enter (Fork).** *Expect:* a new tab `t1 (fork)` right after the source, selected; the fork's first
   prompt reaches the model WITH the source's conversation before it; the source session is untouched (same id,
   same transcript length). *Check:* [LOG] `[nav] fork-managed-begin` … `fork-managed-done new=<sid8> from=<sid8>`;
   [MOCK] the fork's request holds the source's prompt.
3. **A model.** *Do:* Fork session…, the MODEL pill **Sonnet**, Fork. *Expect:* the fork's claude runs `--model sonnet` (its command line);
   the mock sees the model Claude Code resolved for it.
4. **Specify…** *Do:* Fork session…, the pill **Specify…** → the "Specify a model" card → type `claude-mock-1` → **Use
   this model** (or Enter in the box, acted on its key-up). *Expect:* a pill `claude-mock-1` stands lit in the dialog. *Do:*
   Fork. *Expect:* the fork runs `--model claude-mock-1`; the next Specify… opens pre-filled with it; its **Cancel** picks
   nothing and leaves the dialog open. (Before 2026-12-25 the card launched by itself.)

**Edge cases**
- **E1 Fork of a fork** → titled `t1 (fork 2)` (never `t1 (fork) (fork)`).
- **E2 A fork with no message yet, then a restart** → it is re-forked into the SAME id (its branch is not lost).
- **E3 New Session Here… on a SHELL tab** → a Claude session in the shell's current folder.
- **E4 Fork session on a shell tab** → Windows Terminal's duplicate tab (a second shell), no session.
- **E5 The source's unsent draft** is carried into the fork's box (DRF fork carry) — unless the fork dialog was given a
  first message: the fork opens with that, and the source keeps its draft.

---

### TCM-08 · Restart session

> **Since** ≤ 0.7.7 · **P0** · **Needs** F-S · **Spec** RESTART.md; HOOKS.md *Retired hosts*

**Promise.** Restart ends the tab's claude and starts it again on the SAME conversation, in the same tab.

**Phases**
1. **Restart.** *Expect:* the old claude exits, a new claude starts with `--resume <same id>`; the tab, its title
   and the session id stay; the state settles at Waiting for you (or Idle); the record is NOT archived afterwards.
   *Check:* [OS] a new claude pid; [LOG] `[restart] claude <id> (resume)` (the tab menu's Restart; the board's / tree's
   Restart and `/restartsession` add `[nav] restart-begin` … `restart-done`); [ENG] the same id, live.
2. **Continue.** *Do:* a prompt. *Expect:* the model receives it with the earlier conversation (the resume worked).

**Edge cases**
- **E1 Restart during a running turn** → cut off (CLAUDE.md *Cut-off turns*): Error until the next message — or, from
  the build after 5bc91d3de (NOT BUILT), a "Restart interrupted / uninterrupted" question (INT-05 for a turn the user
  interrupted, INT-08 for one that would go on, INT-09 for an API error).
- **E2 Restart on a dormant tab** → starts it in place (like Activate).
- **E3 Restart on a shell tab** → Windows Terminal's restart: a fresh shell in the same pane.

---

### TCM-09 · Close tab, Close ▸, and the triage move

> **Since** ≤ 0.7.7 · **P0** · **Needs** F-S2 · **Spec** FAVORITES.md §4; CLAUDE.md *Persistence + archive/restore*

**Promise.** Closing a session asks first and never deletes it; a batch asks once; the triage item moves a session
between the board's columns without touching its claude.

**Phases**
1. **Close tab → Cancel.** *Expect:* the dialog "Close session?" (Close · ★ Favorite & Close · Cancel); Cancel keeps
   the tab and its claude.
2. **Close tab → Close.** *Expect:* the tab goes; the claude exits; the record stays in sessions.json (resumable
   from Sessions); nothing on disk is deleted (the transcript stays). *Check:* [LOG] `[nav] close-begin` …
   `close-done`.
3. **★ Favorite & Close** on the other session → closed AND starred (`session-store` favorite).
4. **Close ▸ Close other tabs** with two sessions and a shell → ONE dialog (Close All · ★ Favorite & Close All ·
   Cancel All); Close All closes the others, the menu's tab stays.
5. **Move to Idle/Done** on a Waiting session → its state reads Idle, its card moves to the Idle / Done column, the
   menu offers "Move to Waiting-for-you" next; that item moves it back. Its claude is untouched (same pid).

**Edge cases**
- **E1 Close tab on a shell tab** → it asks too: "Close tab?" — `"<title>" will be closed.` (Close · Cancel); measured on
  0.8.0 (the close confirmation cannot be turned off, CLAUDE.md *Settings cog*).
- **E2 Closing the last tab** → the window stays on its Agent Manager page (MGR-03).
- **E3 Closing onto dormant neighbors** → the page shows instead of waking one (TAB-04).
- **E4 Close ▸ Of Same Folder** → TAB-03.

### TCM-10 · Filter ▸ narrows the side panel to sessions like this tab's

> **Since** 2026-11-14 (NOT BUILT) · **P1** · **Needs** F-S2 (two sessions in two folders A and B, in different states;
> one of them tagged), a shell tab · **Spec** SIDE_PANEL.md §2l *The Folder line's own click, and the tab menu's
> Filter*; the lines themselves: SP-17

**Promise.** A session tab's menu has **Filter ▸** right under Tags, with exactly the lines a side panel card's Filter
offers for that session; a pick filters THIS window's side panel the way the card's pick does (since 2026-11-28, NOT
BUILT: it ADDS to the filter — the other chips and the typed text stay; a line whose pick is in effect shows ✓ and takes
that pick out; SP-17), and brings the cards on screen: a collapsed panel expands, and the AI search view goes back to the
cards — unless its box holds a request not sent yet, which is never emptied (the view then stays, the filter set
behind it).

**Phases**
1. **Where it is.** *Do:* right-click A's tab. *Expect:* "Filter" (`am.tabmenu.filter`) right under Tags; its lines
   are SP-17 phase 1's, with the stem `am.tabmenu.filter` (`…folder`, `…state`, `…tag.<folded name>` or `…untagged`,
   `…branch`, `…family`). *Do:* right-click the shell tab. *Expect:* no Filter line.
2. **A pick.** *Do:* A's tab ▸ Filter › State. *Expect:* the menu closes; the side panel's row shows one chip, A's
   state; `[nav] sidepanel filter tab menu: add state -> 1 filter on`. *Do:* B's tab ▸ Filter › State. *Expect:* one
   state chip naming both states (OR).
3. **Folder's own click.** *Do:* A's tab ▸ Filter › click Folder (no waiting). *Expect:* A's folder (with its
   subfolders) joins the state chip; `[nav] sidepanel filter tab menu: the Folder line's own click`, then `... add folder
   (with subfolders)`. *Do:* open the menu again. *Expect:* "✓ Folder" (ItemStatus "checked") and "✓ State: `<A's
   state>`"; a click on Folder takes the folder out, the state chip stays.
4. **Collapsed.** *Do:* collapse the panel (⋯ ▸ Collapse); A's tab ▸ Filter › State. *Expect:* the panel expands with
   the filter applied; `[nav] sidepanel expand`.
5. **The AI view.** *Do:* turn the AI toggle on with an empty box; B's tab ▸ Filter › State. *Expect:* the cards come
   back, filtered (`sidepanel ai off box=0`). *Do:* AI on again, type a request without sending it; A's tab ▸ Filter ›
   Clear all filters (set a filter first if none). *Expect:* the AI view stays with the request in the box; `[nav]
   sidepanel filter tab menu: the AI view stays (its box holds a request of N characters)`; AI off shows the cards with
   no filter.
6. **The two links.** *Do:* with a filter set, A's tab ▸ Filter › Pause filter. *Expect:* the row is paused (SP-15);
   the line now reads Resume filter.

**Edge cases**
- **E1 A dormant tab** → its menu has Filter (its session is open); the pick does not start its claude.
- **E2 A tab of another window** → its Filter filters THAT window's side panel, never this one's.
- **E3 A Codex tab** → Filter is offered (a managed session), with the lines its facts allow.

### TCM-11 · A click on Deactivate parks this tab

> **Since** 2026-11-14 (no published release holds it; the user's own build does, and there it works) · **P1** ·
> **Needs** F-S2 (two sessions, one running) · **Spec** AGENT_MANAGER.md *Deactivating sessions* ("The line's own
> click")

**Promise.** A mouse or pen click on the **Deactivate** line itself parks this tab — exactly what its **Deactivate
Tab** does (no question; a running turn is cut off) — while resting on the line, the keyboard and a finger's tap still
open the submenu with its other scopes. A tab that is already parked: the click parks nothing.

**Phases**
1. **The click.** *Do:* right-click t1 (running) and click Deactivate at once (no rest). *Expect:* the menu closes, t1
   parks (dormant, kept in place). *Check:* [LOG] `[nav] deactivate-begin scope=this` / `deactivate-done … parked=1`.
2. **Resting opens.** *Do:* right-click t2, rest the pointer on Deactivate. *Expect:* the submenu opens; nothing parks.
3. **The keyboard.** *Do:* right-click t2, arrow to Deactivate, press Enter. *Expect:* the submenu opens; nothing parks.
4. **A parked tab.** *Do:* right-click t1 (parked in phase 1), click Deactivate. *Expect:* nothing parks (Deactivate Tab
   is grayed); the click opens the submenu, as on any ▸ line.

**Edge cases**
- **E1 A press elsewhere released on Deactivate**, or a press on it released off it → nothing parks.
- **E2 A touch screen** → a tap on Deactivate opens the submenu.
- **E3 The session menus** (a side panel card, a board card, a tree row) → the same click (flows/02 SP-02 phase 10).

---

### TCM-12 · Rename Automatically writes a new title

> **Since** 2026-12-24, NOT BUILT · **P1** · **Needs** F-S with two finished turns, and the mock model answering the hidden
> `claude -p` naming call · **Spec** AI_TITLES.md §13

**Promise.** One click gives the session a title written from its conversation, everywhere its title shows; a title the user
typed meanwhile is never overwritten; when no title comes, the old one stands and hooks.log says why.

**Phases**
1. **The line.** *Do:* right-click the session's tab. *Expect:* **Rename Automatically** directly below "Rename tab (F2)", enabled
   (`am.tabmenu.autorename`); a shell tab's menu has none.
2. **The rename.** *Do:* click it. *Expect:* the title pulses on the tab and on the side panel card, never on the Agent Manager page;
   within ~10 s the tab, the card, the board card and sessions.db carry one new title, and nothing pulses. *Check:* [UI] the ItemStatus
   of `am.tab.<key>` and `am.side.card.<key>` holds `being renamed`, then no more; [LOG] `[nav] rename automatically <id8> (tab
   menu)`, `[ai-title] <id8> retitle asked`, `… retitle "<old>" -> "<new>"`.
3. **One at a time.** *Do:* click it with a held answer, open the menu again. *Expect:* the line is disabled until the title is in.
4. **The other menus.** *Do:* the same from a side panel card, a board card, a tree row, a Sessions row (below Edit Title).
   *Expect:* the same result; `(session menu)` / `(sessions page)` in the `[nav]` line.
5. **Another one.** *Do:* click it again, with no prompt sent since. *Expect:* the next title is there at once, with no request to the
   model (four times: the first answer held five titles). *Do:* once more. *Expect:* the model is asked for five more in the same
   conversation; none of the titles so far comes back. *Do:* send a prompt, click again. *Expect:* a new answer, from the
   conversation with that prompt in it. *Check:* [MOCK] the number of `titles` requests; [LOG] `… (left from the answer before, 3 more
   titles ready)`, `… 5 more asked in the same conversation …`.

**Edge cases**
- **E1 Renamed by hand meanwhile** (F2 while the answer is held) → the typed title stays; `it was renamed while the model named it`.
- **E2 The model answers the title it has, or the folder's name** → kept; the log says which.
- **E3 No conversation yet** → no change now; the first prompt names it (`its first prompt names it`).
- **E4 No claude.exe** → the "Claude Code (native) not found" notice, no pulse.
- **E5 A session on disk only** (the Sessions page) → its new title shows there and after a restart; no tab opens.

---

### TCM-13 · A click on Close closes this tab

> **Since** 2026-12-24, NOT BUILT · **P1** · **Needs** F-S2 (the shell, t1, t2) · **Spec** AGENT_MANAGER.md *Closing
> sessions* ("The Close line's own click")

**Promise.** A mouse or pen click on the **Close** line itself closes this tab — exactly what **Close tab**, the item right
below it, does, with the same question first — and never another tab. Resting on the line, the keyboard and a finger's tap
still open the submenu.

**Phases**
1. **The click asks.** *Do:* right-click t2 and click Close at once (no rest). *Expect:* the menu closes and "Close
   session?" opens (Close · ★ Favorite & Close · Cancel); Cancel keeps the tab and its claude. *Check:* [LOG] `[nav] tab
   menu: the Close line's own click`, then `[nav] close-cancelled <t2>`.
2. **Resting opens.** *Do:* right-click t2, rest the pointer on Close. *Expect:* the submenu opens (Close tabs to the left
   · …); nothing is asked.
3. **The click closes.** *Do:* phase 1 again, answered Close. *Expect:* t2 goes, resumable from Sessions; the shell and t1,
   the tabs to its LEFT, stay (the submenu's first line would have closed them). *Check:* [LOG] `[nav] close-begin <t2>` …
   `close-done`.
4. **The notification card.** *Do:* right-click the card of a session whose tab has tabs to its left, click Close.
   *Expect:* its window comes forward and asks "Close session?" for THAT session. *Check:* [LOG] `[nav] notify-card menu
   <id8>: "Close tab" picked …` — never "Close tabs to the left".
5. **The question turned off.** *Do:* the cog's Behavior tab ▸ "Confirm before closing a session" off, Save; click Close on a
   session tab. *Expect:* it closes at once, as Close tab does then.

**Edge cases**
- **E1 A shell tab** → its own question, "Close tab?" (Close · Cancel).
- **E2 A parked tab** → the click closes it: Close tab is never grayed.
- **E3 A press elsewhere released on Close**, or a press on it released off it → nothing closes.
- **E4 A touch screen, the keyboard** → a tap, Enter, Space or → opens the submenu.
- **E5 The session menus** (a side panel card, a board card, a tree row) → the same click (flows/02 SP-02 phase 11).

---

### TCM-14 · The launch dialogs: a title, suggested titles and a first message

> **Since** 2026-12-25, NOT BUILT · **P0** · **Needs** F-S, mock, keys (F-W2 for phase 9) · **Spec** AI_TITLES.md §14;
> TAB_STRIP.md *The + button: the launcher*; HOOKS.md *Interrupted turns* (the question inside the fork dialog)

**Promise.** Before a new session or a fork starts, its dialog takes a **title** — the user's own, or one of three the AI
suggests, with ⟳ for new ones — and an optional **first message**. One click on New Session Here… / Fork session… opens it; no
line has a submenu of models any more. The launch never waits for the AI, and a click elsewhere never loses what was typed.

**Phases**
1. **Fork a session at rest.** *Do:* right-click t1 → Fork session…. *Expect:* the window dims under a card **Fork “t1”**:
   MESSAGE (the caret in it, a gray "First message (optional)"), TITLE (`t1 (fork)`, dim), MODEL (Default lit), PRESET, then
   **Fork** (Enter) · **Cancel**, and no question. *Do:* Esc. *Expect:* it closes, nothing is forked, t1's claude got no ESC.
   *Check:* [LOG] `[nav] fork-dialog <t1>`, `fork-answer <t1> -> cancelled (no fork)`; [UIA] `#am.fork.title` ItemStatus
   `automatic: t1 (fork)`.
2. **A title and a message.** *Do:* the dialog again; type a message, a title, Enter in the title box. *Expect:* the fork opens
   right after t1 under that title; its first turn is that message, with t1's conversation before it; t1 gets nothing. *Check:*
   [LOG] `fork-answer <t1> -> fork (uninterrupted)`, `[launch-rows] fork: title "…" (settled), message N characters`; [MOCK]
   the message's request carries t1's prompt before it.
3. **New Session Here….** *Do:* right-click t1 → New Session Here…. *Expect:* the `+` card at the pointer on t1's folder, a
   Claude session, the caret in MESSAGE; the folder list hangs under the whole card, from its left edge. *Do:* type a message.
   *Expect:* Launch reads **Launch & send**. *Do:* Enter. *Expect:* the new tab stands right after t1 and answers the message.
4. **A message the command line cannot carry.** *Do:* a new session with `- first line` ⇧Enter `- second line` as its message.
   *Expect:* one first prompt, both lines, whole. *Check:* [LOG] `[first-message] <new8> queued …`, then `… handed to its input
   box …`; [MOCK] one request holds both lines.
5. **⟳.** *Do:* type a message, click ⟳. *Expect:* within a few seconds a title stands dim in the box with the sparkle and "Tab",
   two more as pills under it. *Do:* click a pill. *Expect:* it goes into the box and lights, and the first title joins as the
   third pill. *Do:* Tab in the title box. *Expect:* the title is text now, the keyboard still in the box. *Do:* launch. *Expect:*
   the session has that title and keeps it. *Check:* [LOG] `[ai-title] titles #N asked (new session, from its message…)` → `->
   “…”, “…”, “…”`. *Do:* ⟳ again before the launch. *Expect:* three others, sooner than the first ones, none seen before. *Check:*
   [MOCK] the second `titles` request holds the first question, its answer and "Answer with 3 more"; [LOG] `asked (…, after #N)`, `…
   3 more in the same conversation`. *Do:* change the message, ⟳. *Expect:* titles for the new message, from a new conversation.
6. **What was typed survives.** *Do:* `+`, type half a message, click into the terminal; `+` again. *Expect:* the text is back.
   *Do:* Esc until the card closes; `+` again. *Expect:* an empty box.
7. **A fork that goes on with a turn.** *Do:* t1 running; Fork session…; type a message. *Expect:* above the buttons **Fork a
   session in the middle of a turn?** with its explanation right under it, which says when the message goes; **Fork interrupted**
   (Enter) · **Fork uninterrupted** · **Cancel**. *Do:* Fork uninterrupted. *Expect:* the fork runs the turn, and the message is its
   next prompt, never one inside it. The other answer: the turn is stopped by one Esc, then the message goes (INT-06 phase 5).
8. **By itself.** *Do:* the cog ▸ Tabs & Overlay ▸ TAB TITLES ▸ **AI titles for every other new session** on, Save; `+`, type a
   message of more than eight characters and stop. *Expect:* titles come by themselves about two seconds later; new ones after the next pause;
   typing in the title box ends them. *Do:* Enter right after the last letter of another message. *Expect:* the tab opens at once
   under its folder's name, its title pulses, and the title lands a moment later. *Check:* [LOG] `… titles #N land later`,
   `[ai-title] titles #N on <new8>: "<folder>" -> "…"`.
9. **Two windows.** *Do:* the side panel on GLOBAL, a card of the OTHER window's session → Fork session…, answer it here.
   *Expect:* the dialog opens here; the fork opens right after its source, in that window, which comes to the front.

**Edge cases**
- **E1 The title left alone in a fork** (the switch on, no message) → the fork's first prompt names it (AI_TITLES.md §14c).
- **E2 The switch off** → nothing is asked until ⟳, and the title that stands is final.
- **E3 A Codex session** → its two lines (New Session Here, in a card's menu Open New Codex Session Here, and Fork session)
  have no "…" and act at once.
- **E4 A shell tab** → New Session Here… opens the card on the shell's folder; Fork session is Windows Terminal's duplicate tab.
- **E5 Ctrl+Shift+D** on a session tab → the fork dialog.
- **E6 A turn that begins while the dialog is open** → the answer brings the question up first, everything typed kept; one that
  ended meanwhile → a plain fork, whichever button was pressed.
- **E7 While the fork dialog is open** Ctrl+Tab, Alt+[ and a click beside the card do nothing; **Specify…** opens its prompt above
  the dialog, and its Escape closes only the prompt.
- **E8 A launch that opens no tab** (no native claude.exe, a preset without its key) → its own notice, and the next open of the
  dialog holds what was typed.
- **E9 A source whose folder is gone** (fork from disk) → the missing-folder question first, then the dialog (FOLDER_GATE.md §2).
- **E10 Two lines in a title** (Shift+Enter) → kept as two lines on the tab; ` / ` in every log.
- **E11 A one-word message** (`update`, `/compact`) → typed into the session, never read as Claude Code's own command line verb.
- **E12 A Paused runner** → the message goes all the same; until then the card's queue mark says "on hold".

---

## Known defects (expected failures until fixed)

### TCM-K1 · A blank rename leaves the tab showing Claude Code's own title
> **P1** · Found by the e2e suite on 2026-10-23 against 0.8.0 (`e2e/suites/test_tab_menu.py`
> `test_known_defect_blank_rename_shows_claudes_own_title`)

Rename tab (F2) → select all → Delete → Shift+Enter on a session renamed `alpha`: sessions.json keeps `alpha` (the
blank rename is refused, correctly), but the tab — and with it the window title — then reads Claude Code's own
terminal title (`✳ Mock session title` under the mock: the `✳` status glyph and the title Claude Code generated), so
the tab and the session no longer share one title (CLAUDE.md Rule #11). `_SyncClaudeTitleFromTab` is meant to re-pin
the managed name when the override is emptied; the cause of the miss is not identified yet. **Expected:** the tab
reads `alpha` again.

### TCM-K2 · Tags from the tab menu leaves the keyboard in the terminal — FIXED in code 2026-10-23 (NOT BUILT into a release)
> **P1** · Found by the e2e suite on 2026-10-23 against 0.8.0 (its known-defect test, replaced by
> `e2e/suites/test_tab_menu.py::test_tags_from_the_tab_menu_take_the_keyboard`, marked `needs_fix("TCM-K2")`).
> **The fix:** the tab menu's `Closed` hand-back stands aside while the keyboard is inside an open popup; the Tags
> panel closes on the Escape KEY-UP and gives the keyboard back when it closes; the "Specify a model" prompt that the
> tab menu's model submenus open gives it back the same way (`AgentPanelFocus.h`, `Tab.cpp`). What it was on 0.8.0:

Tab menu → **Tags**: the panel opens, but the focused element stays the terminal (UI Automation, polled 1.5 s):
a typed tag name lands in Claude's input box as an unsent draft, and **Esc goes to claude** — it would interrupt a
running turn — while the panel stays open. The panel works once clicked into (a name + Enter adds and stores the tag).
**Cause (by reading):** the tab menu's `Closed` handler raises `RequestFocusActiveControl` (Windows Terminal's
GH#5750: "toss the focus back to our control" after a menu) unless a RENAME is in progress — the Tags panel's own
focus is taken back. **Expected:** the panel's name box has the focus; Esc closes the panel and reaches nothing else.

**How it happened, from the WinUI source** (microsoft-ui-xaml, read 2026-10-23):
- `MenuFlyoutItem::Invoke` raises Click FIRST and closes the menu after it. The menu's popup closes in that same call
  and gives the focus back to what had it before the menu opened (`CPopup::Close`, its light-dismiss branch).
- The Tags handler opens the panel one dispatcher tick later and focuses its box one tick after that: the box had the
  keyboard within a few milliseconds.
- The menu's `Closed` EVENT comes much later: `FlyoutBase` raises it from its presenter's `Unloaded`, after the close
  animation (`FlyoutBase::OnPresenterUnloaded`). Its GH#5750 hand-back (`_FocusCurrentTab`) then focused the
  terminal and took the keyboard out of the box. The same happened to the "Specify a model" prompt that a tab menu's
  New Session Here ▸ / Fork session ▸ opens.

**The fix, in three parts:**
1. **`Tab.cpp`, the menu's `Closed`:** the hand-back is skipped while the keyboard is inside an open popup
   (`AgentFocusInOpenPopup`: the focused element lies under the Child of a popup that `GetOpenPopupsForXamlRoot` lists).
   An Esc that dismisses the menu leaves the focus on the tab or the terminal, never in a popup, so GH#5750's own case
   still gets the hand-back. The color picker is not affected: its Flyout opens only after the menu's `Closed` (WinUI
   stages a flyout that opens while another one closes). One `[focus] tab menu closed while the keyboard is in an open
   popup (<class>): no hand-back to the terminal` line per such close.
2. **The Tags panel closes on the Escape KEY-UP** (a key-down inside the panel arms it, any other key-down disarms;
   both hooks `handledEventsToo` on the card). On the key-down, the rest of the keystroke — its ESC character — went to
   whatever got the keyboard next, which is claude once the keyboard goes back to the terminal; by the key-up the
   character has gone to the panel's own box (the Specify prompt's rule; upstream's tab renamer closes on key-up too).
3. **The panel gives the keyboard back when it closes while holding it.** It is a plain Popup: closing it with the
   focus inside only removes the focused box, and the focus manager then moves the focus to the next focusable
   element it finds (`CFocusManager::SetFocusOnNextFocusableElement`) — anywhere in the window. `_CloseTagEditorPopup`
   and `_HideSpecifyModel` now ask `AgentPanelHoldsKeyboard` BEFORE the close and then call `_ReturnKeyboardAfterPanel`:
   the Control that held the keyboard when the panel opened (`AgentCaptureFocusReturn`, read right before the box takes
   it — the terminal, a board card, a Sessions row), else the current tab. A tab header counts as "the current tab":
   after a tab's menu the keyboard belongs to the terminal (GH#5750's rule). A close the panel did not hold the
   keyboard for moves no focus (an outside press already focused what it hit; a tab switch already focused the new
   tab). One `[focus] <panel> closed: the keyboard went back to …` line per such close.

⚠ `TerminalPage` gained data members (`_tagEditorReturnFocus`, `_tagEditorEscArmed`, `_specifyModelReturnFocus`):
the next build must purge.
