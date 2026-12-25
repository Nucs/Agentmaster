# The tab strip

How Agentmaster draws and drives Windows Terminal's tab strip: the indicators on each tab header, the
tab menu, tab size, revealing a tab, dragging tabs, the `+` button (Agentmaster's launcher), the `▾` menu button, the
scroll arrows and the auto-hiding tab row. Code: `TabHeaderControl.{xaml,h,cpp}`, `TerminalTabStatus.{h,idl}`,
`Tab.{h,cpp}`, `TabManagement.cpp`, `TerminalPage.AgentEngine.cpp` (the drag gesture, the scroll arrows),
`AgentMaster/TabDragMath.h` (the pure placement math), `TabRowControl.xaml` + `TerminalPage.AgentSidePanel.cpp` +
`AgentLaunchBar.{h,cpp}` + `AgentMaster/LauncherRules.h` (the launcher), `TerminalPage.AgentTabRow.cpp` +
`AgentMaster/TabRowAutoHide.h` + `src/cascadia/WindowsTerminal/NonClientIslandWindow.{h,cpp}` (the auto-hiding row and
the `▾` menu), `TerminalPage.AgentTabTrail.cpp` + `AgentMaster/TabTrail.h` (the `‹` `›` buttons: [`TAB_TRAIL.md`](TAB_TRAIL.md)).

## Back and Forward: the ‹ › buttons

Written 2026-11-25 (in production 0.8.0.25 and dev 0.0.1.47). The strip's header holds, from the left: the elevation shield,
then **‹ ›** (Back and Forward through the tabs visited, across every window), then Home, then the `<` scroll arrow.

- A click steps one stop — or, by a setting (2026-12-25, NOT BUILT yet), goes to the tab on the left / right of this one
  ([`TAB_TRAIL.md`](TAB_TRAIL.md) *What a click on ‹ › does*). A right-click, Shift+F10, the Menu key, a finger's hold, or a mouse
  press held half a second opens the list of the stops in that direction.
- The side panel's header has the same pair, at its end by the terminal (SIDE_PANEL.md §2w; 2026-12-25, NOT BUILT yet).
- The buttons are sized and drawn like Home.
- The tooltip names where a click goes.
- The `▾` menu's **Tab history…** item sits between auto-hide and Keep awake (which stands right above Sessions…). It opens
  the whole trail under `▾`.

Everything else (the keys Alt+[ / Alt+], the rules, the reopen dialog, `tab-trail.json`) is in
[`TAB_TRAIL.md`](TAB_TRAIL.md).

## The + button: the launcher

Built 2026-11-14, NOT BUILT yet (the next build must PURGE: `SessionModels.h`, `TerminalPage.h` and
`AgentManagerContent.h` changed). The user's request: "Lets discuss the + and downarrow. We have a + in side menu but
thats also supposed to support powershell. Then we also have model picking menu. I need this integrated into something
for agentmaster and not old windows terminal functionality". Their four picks the same day (design-ask with mockups of
their own models, presets, profiles and folders):

| Question | Their pick |
|---|---|
| What + and ▾ do | **One + panel, no ▾** — "The dropmenu of FOLDER is same like the + of sidemenu" |
| How a launcher picks Claude / Codex / a shell | **The kind chip opens a menu** — "on all menus of this kind" |
| The folder a + opens on | **The focused tab's folder** (the side panel's + too) |
| Ctrl+Shift+T | **Follows the new +** |

**What the strip shows.** The split button keeps its control (Windows Terminal's code that themes it, attaches its
profile flyout and reads it runs unchanged) but its ▾ part is gone: `SplitButtonSecondaryButtonSize` 0 and a transparent
`SplitButtonBorderBrushDivider` in `TabRowControl.xaml`. `#am.strip.new`; an Agentmaster tooltip
(`_LauncherDecorateNewTabButton`; the XAML tooltip was removed — the shared tip replaces and then clears one). A
separate `▾` MENU button now stands right of `+` (the user's pick of 2026-11-15 for the auto-hide toggle: *Auto-hiding
the tab row*, below); it opens a menu, never Windows Terminal's profile list.

**What opens it** (`TerminalPage::_LauncherOpenFromTabStrip`):

- a click on `+` (a second click closes the card it opened: its press counts as inside the card);
- the `openNewTabDropdown` action — **Ctrl+Shift+Space**, and **Ctrl+Shift+T** (Agentmaster's `defaults.json` binds it
  to `Terminal.OpenNewTabDropdown`; `newTab` keeps its palette entry, Ctrl+Shift+1…9 keep opening profile 1…9);
- the split button's own drop-down keys, Alt+Down and F4 (a `PreviewKeyDown` turns them into the launcher);
- a **folder dropped** on `+` (the card opens on that folder; a drop of several items opens it on the first);
- **Open New Session Here…** / **New Session Here…** in every menu that has it (2026-12-25, NOT BUILT yet; the user's "And no
  >, new and fork become a dialog", [AI_TITLES.md](AI_TITLES.md) §14): the card at the pointer, on the folder that line names, a
  Claude session whatever `+` started last, the caret in the message box; the new tab opens next to that session's tab
  (`_LauncherOpenForMenu`, SIDE_PANEL.md §2k). A press on either `+` closes such a card and opens its own.

**What stays Windows Terminal's:** Alt+click `+` splits the focused pane, Shift+click opens a new window, Ctrl+click an
elevated one — all with the default profile (`_LauncherNewTabModifiersHeld` → `_OpenNewTerminalViaDropdown`), and the
same modifiers on a drop. Windows Terminal's profile menu is still built (`_CreateNewTabFlyout`), no longer opened.

**The card** is the side panel's `+` card (SIDE_PANEL.md §2e), anchored under `+`'s bottom center (the window's top
center when the strip is hidden), placed by `PlacePointerCard` toward the window's center:

```
 [● Claude ⌄] [ K:\source\Agentmaster        ] [Launch Claude]     ← the kind chip, the folder box, Launch (Fork for an id)
 MESSAGE [ First message (optional)                             ]     ← since 2026-12-25 (NOT BUILT yet)
 TITLE   [ ✦ quic retry budget                          Tab ⟳ ]     ← the same: a suggested title, dim; two more below
           ( ✦ http/3 bench ) ( ✦ retry flags )
 MODEL   (Default) (Fable) (Opus) (Sonnet) (Astra) (Sol) (Sol 6.1) (Specify…)
 PRESET  (MiMo Flash Abliterated · NanoGPT) (GLM-5.3 Flash Uncensored · NanoGPT) (Apex …)
 ─────────────────────────────────────────────────────────────
 ⟲ Sessions…    ⚙ Agentmaster settings    ▭ Windows Terminal ⌄
 └ the folder list (Browse…, RECENT, GIT WORKTREES, SUBFOLDERS) opens with the card, UNDER the card, from the card's left
   edge and as wide as the card
```

- **The kind chip** (`#am.launcher.kind`, named "What to launch: <kind>"): a click opens a menu — **Claude**, **Codex**,
  then **every profile of Windows Terminal's new-tab menu** in its order (`_LauncherShellChoices`, which reads
  `GlobalSettings().NewTabMenu()` the way `_CreateNewTabFlyoutItems` does: folders such as the user's "SSH" stay
  submenus, an empty folder is dropped, an auto-inline folder of one entry is inlined, actions are left out; the default
  profile is bold; each entry wears its profile's icon through `_CreateNewTabFlyoutIcon`). The same chip is on the Agent
  Manager's launch row (AGENT_MANAGER.md *The launch row*). A pick hands the keyboard back to the box.
- **A shell** is directory-only, like Codex: Launch reads **Open \<profile\>** / **Create & Open \<profile\>**
  (`LaunchButtonLabel`); a session id turns the box red; an empty box opens the profile in its own starting directory.
  `_LauncherSpawnShell`: `NewTerminalArgs` with the profile's GUID and the folder → `_MakePane` → `_CreateNewTabFromPane`
  (the tab Windows Terminal's menu opened; over the Agent Manager page it shows). Logs `[nav] launcher shell begin / end`.
- **MESSAGE and TITLE** (2026-12-25, NOT BUILT yet; [AI_TITLES.md](AI_TITLES.md) §14 has the design, the rules and the calls): the
  session's first message, optional and gray while empty, and its title, with three titles suggested by the AI and ⟳ for new
  ones. A typed message turns Launch into **Launch & send**. They show with the pills, for a NEW Claude session only
  (`AgentOpeningFields`, AgentLaunchRows — the fork dialog has the same rows). A card closed by a click elsewhere keeps what was
  typed for ten minutes; Escape drops it.
- **The pills** (MODEL and PRESET, only for a NEW Claude session: `LauncherShowsModelRows` hides them for Codex, a shell
  and a session id): Default · each launch model (AppSettings `launchModels`) · Specify… (the page's model prompt; the
  typed id becomes a lit pill of its own) · each visible preset, or one **Add presets…** while there is none. One is lit
  (ItemStatus "selected"); every open starts on **Default** (a preset never sticks unseen). A pill never takes focus, so
  Enter still launches. Launch has **no hover menu** here (`AgentLaunchBarHost::hoverModelMenu` false); the Agent
  Manager's row keeps its own.
- **The folder** (`_LauncherFolderForFocusedTab`, `PickLauncherFolder`): a managed session's effective folder; else a
  shell's OSC 9;9 folder; else the folder the Fleet Observer read for that shell (the window restore's source); else the
  Agent Manager's box text (the page is up). The box still mirrors into the Agent Manager's box.
- **The remembered kind:** a user's pick on the chip is written to `settings.json` `launcherKind` ("claude" / "codex" /
  "profile:{guid}"; a freshest-disk RMW, `_LauncherRememberKind`) and every open of the card starts on it
  (`ApplyLaunchKindPick`: a profile gone since, or a kind the host cannot start, falls back to Claude). The Agent
  Manager's row keeps its own kind per window.
- **Keys:** Enter in the folder, the message or the title box launches what is lit (it only committed the path before), on the
  KEY-UP; Shift+Enter in the message and the title starts a line; Tab in the title box takes the dim title as text; Esc closes
  the folder list, then the card.
- **The footer:** Sessions… (the Sessions browser) · Agentmaster settings (the Agent Manager's ⚙ IN PLACE, since
  2026-11-26: over the tab on screen, or the page's own cog on the Agent Manager page — `_OpenAgentmasterSettingsInPlace`,
  the seam of the side panel's `⋯ ▸ Settings` and the `▾` menu, SIDE_PANEL.md §2i *Settings over the tab*; it closes the
  card, then opens the settings one LOW-priority tick later, behind the card's own hand-back of the keyboard to the
  terminal. Before, it showed the page and opened its ⚙ there) · Windows Terminal ⌄ (Settings, Command palette, About —
  what the old ▾ menu held). None takes the keyboard.
- **Logs:** `[nav] tab strip launcher open (+ click | keys | keys on + | folder dropped) kind=<token>`, `[launchbar] kind
  picked: <token>`, `[launcher] target <model>`.
- **Tests:** `TestLauncherRules` (the m5 harness: the token, the lookups, the fallback, the rows, the folder, the
  labels), `tests_persistence` (`launcherKind`); e2e `test_launcher.py` (TAB-12) and `test_side_panel.py` SP-05.

## The scroll arrows

- **The user's report (2026-11-14): "The < and > needs to be vertically centered with the + and V down arrow."** MUX
  2.8's `TabScrollViewerStyle` wraps each scroll `RepeatButton` in a Border (`ScrollDecreaseButtonContainer` /
  `ScrollIncreaseButtonContainer`) with `VerticalAlignment="Bottom"` and a vertical padding of its own, while `+` is
  centred in the row (`Height 24` in a stretched slot). On a row taller than a button plus that padding — a taller tab
  (the cog's tab min height, a larger title font) — the arrows sat below `+`.
- **Now** `_EnsureTabStripScrollArrowsCentered` (from `_EnsureTabStripScrollViewer`, which `_UpdateManagerNavButtons`
  runs on every tab add / remove / switch) finds both Borders in the strip's ScrollViewer template once it is applied,
  sets `VerticalAlignment Center` and drops their top / bottom padding (left / right kept, so the strip's horizontal
  layout and `TabDragMath` are unchanged), then latches; `[strip] scroll arrows centred on the tab row (level with +)`
  once per window. The walk visits the template only (it skips the `ScrollContentPresenter`, which holds every tab).
  In production from 0.8.0.14 on (777ce6b25).

## ‹, › and Home, centred on the row

- **The user's report (2026-12-01): "we sometimes have a tab with 2 or 3+ vertical lines. that causes the tabs row to
  increase height. Problem is the buttons on the left "< > Home" are not vertically centering like the "+ V" on the
  right side."** A tab whose title has two or more lines (the rename box takes a line break, and the user writes such
  titles on purpose) is taller than a one-line tab, and the row grows to it.
- **Why only the left ones sank.** MUX 2.8's TabView template (`Generic.xaml`: `TabContainerGrid`, one row) gives the
  strip's header (`LeftContentPresenter`, `TabStripHeader`) and footer (`RightContentPresenter`, `TabStripFooter`) its
  WHOLE height; only the tab list itself is top-aligned. In the footer, `+` (`NewTabButton`) and `▾`
  (`TabRowMenuButton`) are `Height="24"` with `VerticalAlignment="Stretch"` — a fixed height under Stretch, which XAML
  centres — so they always sat on the row's middle line. In the header, `‹` (`TabTrailBackButton`), `›`
  (`TabTrailForwardButton`) and Home (`ManagerHomeButton`) were the same 24-DIP buttons with the same 4-DIP margins
  above and below, but `VerticalAlignment="Bottom"`: identical on a one-line row of 32 DIPs, 4 DIPs off the bottom on
  any taller one.
- **Now** the three are `VerticalAlignment="Center"` (`TabRowControl.xaml`; no code sets their alignment, size or
  margins). Both sides are placed at (row − 24) / 2: Center does that for every row height, and `+`'s Stretch does it
  for every row of at least 32 DIPs — which the row always is, since the header alone asks for 32. The elevation shield
  (`EA18`, shown only in an instance with administrator rights) was already on that line (a stretched icon with even
  margins; its glyph sits in the icon's middle) and is unchanged. ⚠ A button added to the header takes the same
  `Height`, margins and `Center`, or it leaves `+`'s line.
- NOT BUILT yet (2026-12-01; no purge: only XAML attribute values and comments changed).

## Auto-hiding the tab row

Built 2026-11-15, NOT BUILT yet (the next build must PURGE: `SessionModels.h`, `TerminalPage.h`,
`AgentManagerContent.h`, `TerminalPage.idl`, `TerminalWindow.idl` and `TabRowControl.xaml` changed). The user's request:
"I want to add a autohide of the top row with tabs row and home button and + and V and minimize, maximize, close
buttons. This row needs to be autohiding and functioning similar to windows taskbar autohide. Add a new configuration in
settings too, default false. synced to the V menu item. It should bo toggleable via the V icon". Their picks the same day
(design-ask with live demos):

| Question | Their pick |
|---|---|
| Where the toggle lives (777ce6b25 had removed the ▾ on their "One + panel, no ▾") | **▾ beside + again** — a menu button |
| How the row hides and comes back | **Like the taskbar** — "but no 2px line stays, 0" |
| What else brings it out | **Peek on keyboard tab switch** and **Stay out on the Manager page** |

**What hides.** The whole title bar — the tab row (Home, the tabs, `<` `>`, `+`, `▾`), the drag bar and the minimize /
maximize / close buttons: Windows Terminal's `TitlebarControl`, owned by the window host (`NonClientIslandWindow`,
WindowsTerminal.exe). With the setting on, the bar leaves its own grid row and lies OVER the top of the content (the
content row, `Canvas.ZIndex` 1): the content gains the row's height once, and the terminal never resizes for the row again
(a resize would make every Claude Code session redraw). Away, the bar is parked its own height PLUS `kTabRowAwayExtraDip`
(8 DIPs) above the island (its `Translation`), where the island clips it, and takes no input (`IsHitTestVisible` false) —
never `Visibility`, which would re-measure the whole tab strip at every reveal. Nothing of it stays on screen (the user's
"no 2px line"): the 8-DIP margin takes along what the bar draws a little past its bottom edge (the strip's 1-px line, a
status dot's -1 margin).

**The tag ribbons** (the user's report of 2026-11-23: "When we hide and a tab has tags then the tag shows at the top (we
didnt hide far enough for tag to not show)"): a tagged tab's ribbons are a parented popup (`HeaderTagBookmarksPopup`)
drawn in the island's popup root at the spot it was OPENED — XAML does not move an open parented popup with its tab (the
header re-places it by closing and reopening it, TAGS.md *Popup rules*), and the bar's `Translation` re-places nothing —
so the ribbons stayed open over the terminal at the tab's old bottom edge. Now the window host reports the row's AWAY
state (`TitlebarAwayChanged`: true when its slide away starts or it is placed away, false once it is fully back — the
moments the drag bar window goes and returns, raised from `_ResizeDragBarWindow`) → AppHost → `TerminalWindow::
TabRowAwayChanged` → the page → every tab header's `SetTagRibbonsAway` (`_PositionTagBadgesNow` keeps the popup closed
while away, like a tab scrolled out of the strip, and the row's return schedules one placement that reopens it where the
tab now is). A tab born while the row is away gets the state from `_InitializeTab`. The ribbons therefore vanish as the
row starts to leave and come back the moment it has landed.

**The rule** (pure: `AgentMaster/TabRowAutoHide.h`; pinned by `TestTabRowAutoHide`, `tests_tabrow.cpp`):

- **Comes out** when the pointer RESTS 0.15 s (`kTabRowRevealDelayMs`) in the window's top 4 DIPs (`kTabRowEdgeDip`,
  measured from the client area's top: a restored window's one-pixel frame border row, a maximized window's screen edge).
  A pointer that only crosses the edge, leaving the window upward, never brings it.
- **A drag from the terminal** (a selection pulled to the top row) never brings it, and it stays away until the pointer
  has left the edge band (the side panel strip's rule). A drag that started elsewhere (a folder dragged from Explorer onto
  `+`) brings it like a plain approach, once a look sees it (*Open* below: none does yet).
- **At once** for the HOLD (the window shows its Agent Manager page), a PEEK (a tab dragged in from another window is one,
  *A tab dragged in from another window* below), and the keyboard moving into the row (a tab
  rename started by its key, Tab navigation). While HELD the bar is DOCKED: it takes its own row again, above the page
  (`_AutoHidePlace`), so the Manager page's own toolbar never lies under it; leaving the page for a tab floats it again
  (the content's height changes then, but no terminal is on screen while the page is).
- **Stays** while: the pointer is in the row or 8 DIPs below it (`kTabRowStayBelowDip`); the pointer is over any popup of
  the window (a menu hanging below it, the `+` card, a tooltip); the keyboard is in the row by the keyboard or in its text
  box, or inside an open popup (the `▾` menu, a tab's menu, the `+` card's box); a button is held from a press in the row
  (a tab drag); the hold; a peek; a finger.
- **Goes** 0.6 s (`kTabRowHideDelayMs`) after the last reason ended; a reason coming back meanwhile cancels the wait. A
  peek that was the last reason ends with itself (out for 1.5 s, not 1.5 + 0.6).
- **A finger** cannot rest: a tap in the top 16 DIPs (`kTabRowTouchEdgeDip`) brings the row out until a tap elsewhere
  (or a mouse move, which hands it back to the cursor's rule).
- A window that cannot show its title bar (minimized, focus mode, full screen without tabs) forgets everything: the row is
  hidden at once and nothing stays pending. Full screen WITH tabs (`showTabsFullscreen`) auto-hides against the screen's
  top edge.
- **Never from above the open side panel** (below): the top edge over the expanded side panel's column brings nothing.

**The motion:** a 0.15 s composition slide of the bar's `Translation` (`UIElement::StartAnimation`, eased out coming, in
going), placed at once while Windows' "Animation effects" are off (`SPI_GETCLIENTAREAANIMATION`). It is one-shot: XAML
follows the Translation for hit testing during those 0.15 s only — not the ambient loops `AgentAmbientAnimation.h` keeps
off XAML elements. A slide reversed midway leaves from where it got to; at its end (a one-shot `WM_TIMER`) the static
Translation is pinned, which ends the animation for good.

**The window host's half** (`NonClientIslandWindow`: `SetTitlebarAutoHide(enabled, hold, noRevealLeftDip,
noRevealRightDip)`, `PeekTitlebar(ms, instant)`; the two ends: *Never from above the open side panel* below):

- **When it looks:** every 100 ms (`kTabRowWatchMs`, a `WM_TIMER`) while the row is out and not held — the pointer can
  leave through the drag bar window (an HWND) without any XAML event — and exactly at the end of a rest, a hide delay or a
  peek. A hidden row with nothing pending runs no timer; events start its looks: a pointer move near the top (fed by
  the message loop, UI_THREAD.md §20f: `WindowEmperor::_routeLoopPointerMove` → `AppHost::OnLoopPointerMove` →
  `NonClientIslandWindow::AutoHideOnLoopPointerMove`, before XAML dispatches the move — no XAML handler on the pointer's
  path; the `handledEventsToo` handler on the island's root grid is only the fallback until the loop's first move, which
  removes it and logs `[tabrow] the message loop feeds the pointer moves`; a row that is out costs a move nothing, every
  other move one coordinate read), a move over the frame border
  row (`WM_NCMOUSEMOVE` / `WM_MOUSEMOVE` on the window itself), a press, a size / maximize / DPI / mode change, the
  title bar getting focus, the page's calls.
- **What it reads:** `GetCursorPos` + `WindowFromPoint` (another window covering ours never counts; a windowed popup
  ours owns does), the client area's top and width, the island's rectangle, `GetAsyncKeyState` for the buttons, where the
  held button went down (a XAML press: the row or the content), the focus (`FocusManager::GetFocusedElement`) walked up to
  the bar or to an open popup's child, each open popup's rectangle (`GetOpenPopupsForXamlRoot`), and the page's no-reveal
  ends (the open side panel's column, which the edge band leaves out).
- **What follows the row:** the drag bar window (the caption buttons, the window drag, the top resize band, Snap Layouts)
  is hidden while the row is away and comes back at the slide's end; `_OnNcHitTest` stops calling the band under an away
  row a caption; `GetTotalNonClientExclusiveSize` stops counting the bar's height (window sizing, snap to grid).
- **An opaque bar:** floating over the terminal, the bar wears `TabRowOpaqueBrush` of the app's brush — a translucent solid
  gets full alpha, a fully transparent one (Mica) or none gets the theme's tab-row color (`#2E2E2E` dark, `#F3F3F3`
  light); acrylic and other brushes stay. Turning the setting off gives back the app's brush unchanged.
- A hidden row re-parks at its new height when its height changes (a DPI change, the cog's tab height); every away
  position comes from one helper, `_AutoHideAwayY` (-(height + `kTabRowAwayExtraDip`)).
- **Logs** (hooks.log, through the EXE-safe `Startup::Note`): `[tabrow] auto-hide on` / `off`, `held out` / `hold
  released`, `reveal (<why>)`, `hide`, the no-reveal ends' lines (below), and every caught failure as `[tabrow] <context>
  threw (0x…)`.

**The page's half** (`TerminalPage.AgentTabRow.cpp`): `_ApplyTabRowAutoHide` decides on (the setting AND tabs in the
title bar), held (on AND the Agent Manager page on screen) and the no-reveal ends (the open side panel, below) and raises
`TabRowAutoHideChanged` → `TerminalWindow` → AppHost → `SetTitlebarAutoHide`; `_PeekTabRow` raises `TabRowPeekRequested`
→ `PeekTitlebar`. Applied at engine init, by the setting's writer, by the cross-window broadcast, by `_ShowManagerPage` /
`_HideManagerPage`, and wherever the side panel's column or its cover changes (below). Peeks: `nextTab`,
`prevTab` and `switchToTab` (Ctrl+Tab, Ctrl+Shift+Tab, Ctrl+Alt+1…9: `kTabRowPeekMs`, 1.5 s, sliding); the launcher opened
from the strip (`_LauncherOpenFromTabStrip`: `kTabRowLauncherPeekMs`, placed at once, so `+` is where the card's anchor
measures it — Ctrl+Shift+T on a hidden row; the card's own keyboard then holds the row while it is open).

**The setting** `autoHideTabRow` (default off, GLOBAL; SETTINGS.md *Tabs & Overlay*): two INSTANT writers of one field —
the `▾` menu's item and the cog's switch (Tabs & Overlay › TAB STRIP, `#am.settings.autoHideTabRow`) — both through
`_SetTabRowAutoHide`: a freshest-disk RMW of the field, applied here, broadcast to every other window, and the cog's switch
re-synced (`SyncTabRowAutoHideSwitch`, behind a latch so a programmatic set never re-fires it; an open cog in another
window follows through `ApplyExternalSettings`). The switch re-seeds from disk at every cog open, and both cog-Save
preserve blocks keep the field. Turning it on starts the row OUT: it leaves 0.6 s after the pointer is elsewhere, so the
user sees where it went. With the system title bar (Windows Terminal's `showTabsInTitlebar` off) there is no row the window
can slide: the page tells the host "off" and the menu item is disabled with that reason.

**The ▾ menu button** (`TabRowMenuButton` in `TabRowControl.xaml`, `#am.strip.menu`): a plain Button right of `+`, in the
old ▾'s look (the TabView button colors, the SplitButton template's fallback chevron E96E at 8). Its MenuFlyout is filled
at every open (`_TabRowMenuFill`), so its check is never stale:

```
 ⌃ Auto-hide the tab row        ✓     #am.strip.menu.autoHide
 ─────────────────────────────
 ◷ Tab history…                         #am.strip.menu.tabHistory   (TAB_TRAIL.md; the icon font's Recent)
 ☾ Keep awake [Off|Always|While running] #am.strip.menu.keepAwake (+ .off / .always / .whileRunning; 2026-12-04, NOT BUILT)
 ⟲ Sessions…                            #am.strip.menu.sessions
 ⚙ Agentmaster settings                 #am.strip.menu.settings
 ▭ Windows Terminal               ▸     #am.strip.menu.terminal  (Settings · Command palette · About)
```

Each command runs one dispatcher tick after its click (`_TabRowRunMenuCommand`), the toggle first re-checking the state
its item showed (a menu left open while another window flipped the setting never inverts it); Windows Terminal's Settings
runs at the click, because it reads the click's Alt / Shift.

**Keep awake** (2026-12-04, NOT BUILT; the user's request "In sidemenu 3 dots icon and top bar V button, add a tristate Keep
Awake we have in agent manager tab", and their picks: a SEGMENTED row, right above Sessions…): the app-wide Keep Awake
(AGENT_MANAGER.md *Keep Awake*) as one row — "Keep awake" with the mode's icon, tinted green while the PC is held awake and
amber while a mode asks but nothing is held, then three segments, **Off · Always · While running**, the current one filled
like the Agent Manager button. A segment's click takes effect AT the click (not a tick later: it changes only colors) and
the menu STAYS OPEN; a click on the icon or the label does nothing; with the keyboard the row is one menu line whose ← / →
step the segments. The side panel's `⋯` menu carries the same row above its own Sessions… (SIDE_PANEL.md §2i); one builder
makes both (`TerminalPage::_MakeKeepAwakeMenuItem`).

**Agentmaster settings opens IN PLACE** (2026-11-26, NOT BUILT; the user's request: "the V at the top bar (next to +)
settings sends user to the agent manager page and it should not. In both cases have settings open in-place page like it
does in agent manager page"): over the tab on screen, the tab staying selected and Home unlit, or the page's own cog
while the Agent Manager page is on screen. It goes through the side panel's seam, `_OpenAgentmasterSettingsInPlace(L"tab row
menu")` (SIDE_PANEL.md §2i *Settings over the tab*, which also covers the Sessions browser and the keyboard). The menu
hands the focus back to the `▾` button as it closes, and the button lies inside the tab strip, so the card's close gives the
keyboard to the current tab's terminal. Before, the item showed the Agent Manager page and opened its ⚙ there.

**Sessions… has a copy** in the side panel's `⋯` menu, right above its Settings (2026-11-24, NOT BUILT; SIDE_PANEL.md §2i
*Sessions…*, `#am.side.sessions`): the same words, glyph, tip sentence and action (`_ShowSessionsPage`). ⚠ Change both
together.

**Open:** with the system title bar nothing auto-hides (a page-side overlay of the tab row alone is not built); Windows' own
auto-hide taskbar at the top edge keeps its 2-pixel strip above a maximized window (`_OnNcCalcSize`), so the row's band
starts below it; whether the slide reads as smooth on the user's machine, and the timings, are owed to a build (live checks
below); a file or folder dragged from another program does not bring a hidden row out, so a folder cannot be dropped on a
hidden `+` (found by reading on 2026-12-25, not run: Windows' own drag-and-drop holds the mouse, so this window gets
`DragOver` events and no pointer moves, and the window host only listens for moves).

**Tests:** `TestTabRowAutoHide` (the m5 harness: the bands at every scale and for broken inputs, every named case, all
40,960 input combinations over the reachable states against a second statement of the rule, three visits event by event);
`tests_persistence` (`autoHideTabRow`: round trip, default, absent key, wrong type). E2E: flows TAB-13 (spec only).
**Owed after a build (PURGED):** the rest at the top of a restored and of a maximized window; the slide both ways and
with animation effects off; the row staying under the `▾` menu, a tab's menu, the `+` card, a tab drag and a rename; a
selection pulled to the top row; Ctrl+Tab's peek; the Agent Manager page's hold; the caption buttons, Snap Layouts, the
window drag and the top resize band on an out row, and none of them on an away one; the cog's switch and the menu item in
step across two windows; the terminal's size unchanged by every reveal.

### Never from above the open side panel

Built 2026-11-28, NOT BUILT yet (the next build must PURGE: `TerminalPage.idl`, `TerminalWindow.idl` and `TerminalPage.h`'s
data members changed). The user's request: "When sidemenu is open but top bar is auto-collapsed, dont let top bar open if
its above side menu". The side panel's header (`+`, the funnel, Sum, Closed, `⋯`) sits right under the window's top edge,
so a pointer heading for it — or overshooting to the top on the way — rested in the 4-DIP band and the row slid down over
the very buttons it was going for.

- **What changed:** while the side panel is EXPANDED and on screen, the top edge above its column and its 3-DIP splitter
  never brings the row out: neither a rest (mouse, pen) nor a finger's tap in the top 16 DIPs. A rest that started above
  the terminal and slides over the panel's part is cancelled, like a rest that left the edge. The rest of the edge works
  as before.
- **What did not:** everything else that brings the row (a rest above the terminal, Ctrl+Tab's peek, a tab dragged in from
  another window, the keyboard, the Agent Manager page's hold), and the STAY rule: once out, the row stays while the pointer
  is anywhere in it, above the panel included. Home, `‹ ›` and the first tabs lie there when the panel is docked left, the
  caption buttons when it is docked right. ⚠ So with a right-docked panel, a maximized window's top-right corner no longer
  reveals the row: come down at the top above the terminal, then move along the row to ✕.
- **When it does not apply:** the panel collapsed (its leather card takes no column), not built, or covered by the
  Sessions page (a full-window page over the whole content: the whole edge reveals while it shows). Agentmaster's settings
  over a tab dim the panel but leave it in place, so the rule holds then.
- **The page's half** (`TerminalPage.AgentTabRow.cpp`): `_TabRowNoRevealEnds` measures the edge's NO-REVEAL ENDS — the
  panel's column plus the splitter column in DIPs, at the window edge it is docked to, read from `ContentArea`'s column
  definitions (which `_SidePanelApplyLayout` writes in pixels before the layout pass that applies them). `_ApplyTabRowAutoHide`
  sends them with the setting and the hold (`TabRowAutoHideChanged` → `TerminalWindow::TabRowNoRevealLeftDip` /
  `TabRowNoRevealRightDip` → AppHost → `SetTitlebarAutoHide(enabled, hold, noRevealLeftDip, noRevealRightDip)`), measured
  only while auto-hide is on, and raised only when an end moved by half a DIP or more. It is re-applied at the end of every
  `_SidePanelApplyLayout` (an expand or a collapse, a dock flip, a width drag, a window resize), by the Sessions page's show
  and hide, and by the page overlays' dismiss (a tab switch) and restore (back on the Manager page).
- **The window host's half** (`NonClientIslandWindow`): the look narrows its edge band to `TabRowRevealSpan` (the client
  width minus the ends, in whole screen pixels; the stay band keeps the whole width). A pointer move near the top tests the
  ends in DIPs first (`TabRowInNoRevealEnd`, `kTabRowNoRevealSlackDip` = 1 DIP inside an end), so a move along the top of the
  panel costs one coordinate read and no look, and the slack keeps the DIP test from ever skipping a look the pixel rule
  would reveal on (the harness sweeps every common scale for it). A finger's tap uses the exact DIP test. The frame border
  row's moves look as before; the look itself applies the ends.
- **Logs:** `[tabrow] the top edge never reveals the row over the left 323 DIPs (the open side panel)` when WHICH ends are
  quiet changes (the panel opened, closed or moved to the other edge; added to `auto-hide on` when it turns on with a panel
  open), and `[tabrow] the whole top edge reveals the row` when they go. A width change alone logs nothing: a window resize
  moves it.
- **Tests:** `TestTabRowAutoHide`'s no-reveal block (the span at every dock, scale and broken input, the DIP test, a
  1.4-million-point sweep proving the move filter never skips a revealing look, which fails 72 times without the slack) and a
  visit beside a left-docked panel (no rest above the panel, a reveal above the terminal, staying over the panel's part,
  a rest slid into the panel cancelled, a finger's tap on the header). E2E: flows TAB-13 E9 (spec only).
- **Owed after a build (PURGED):** with the panel docked left and then right, a rest at the top above it brings nothing
  while a rest above the terminal brings the row, which then stays while the pointer moves along it over the panel; the
  boundary at the splitter at 100 % and 150 %; a finger's tap on the panel's header; a collapse, an expand and a dock flip
  moving the quiet part at once (their `[tabrow]` lines); the Sessions page lifting it; a window resize keeping it on the
  panel's new width.

### A tab dragged in from another window

Written 2026-12-25, NOT BUILT yet (the next build must PURGE: `TerminalPage.h` gained a data member). The user's report:
"With two windows and the tabs row auto-hidden, we can't drag from window 2 to window 1 while window 1's tabs bar is hidden.
during drag and drop it does not show".

- **Why it failed.** Their own try is in production's hooks.log (0.8.0.25, 2026-12-25 21:21:51 to 21:21:55): a tab dragged for
  3.6 s with no `[tabrow] reveal`, dropped back on its strip, and half a second later the plain rest at the other window's
  top edge brought its row. Two causes:
  1. **Nobody looked.** A tab drag belongs to the window it started in, which holds the pointer until the release (*Dragging
     tabs*). No pointer move reaches the window under the cursor, and a hidden row runs no timer, so its rule never got a
     look, not even with the pointer resting on the top edge.
  2. **The drop zone had left with the row.** The dock probe measured the strip with `TransformToVisual(nullptr)`, and XAML
     adds an ancestor's `Translation` to that, which is how a hidden row is parked (its height + 8 DIPs above the window).
     So a release on the row's place, 5 DIPs or more below the top, read as a miss and tore the tab out into a new window.
- **Now** the hidden row slides out as soon as a tab dragged out of another window is over this one: ANYWHERE over it, above
  the open side panel too, not only at the top edge. The strip is what the tab is being carried to, and it has to be seen
  before it can be aimed at (the price: a tab that only crosses a window brings its row out for a moment). It stays while the
  tab is over the window and goes 0.6 s after the tab left, was torn out or cancelled; dropped on the strip, it stays under
  the pointer like any row that is out.
- **The drop zone is the row's OUT place** (`TabStripPlaceWhenOut`: the strip measured inside the title bar, whose own place
  when out is the island's top-left corner), whatever the row is doing: a tab released there docks even while the row is still
  sliding. A window that cannot show its row (focus mode, full screen without tabs: a collapsed title bar) is no target, so a
  release over it tears the tab out. ⚠ The strip's height does not tell that case: XAML lays out nothing below a collapsed
  element, so the strip keeps its last height.
- **How it is held:** by a PEEK, never by a flag. The dragging window's Preview probe (every pointer move, every 50 ms) calls
  `_TabRowTabDragOver`, which peeks for `kTabRowTabDragPeekMs` (0.6 s, the hide delay) at most every `kTabRowTabDragRenewMs`
  (0.1 s: `TabRowTabDragPeekDue`; a peek costs the window host a whole look). ⚠ The drag lives in another window, which can
  close or fail without a word to this one: a flag nobody takes back would leave the row out for good, a peek that is not
  renewed ends by itself.
- **Logs:** `[nav] tab-drag-over window <id> (its auto-hidden tab row comes out)`, once per visit, then the host's
  `[tabrow] reveal (peek)`, both between the drag's `tab-drag-begin` and `tab-drag-end`. The first without the second = the
  window host refused the peek.
- **Tests:** `TestTabRowAutoHide`'s third visit (the target window run millisecond by millisecond, probe, peek and watch as
  the app drives them: out at the first probe, one slide for a 3 s visit, gone 0.5 to 0.6 s after the tab left, a drop on the
  strip, a crossing, a gap in the probes, a dismissed row). E2E: flows TAB-05 E6 and TAB-13 E10 (spec only).
- **Owed after a build (PURGED):** two windows on two screens with auto-hide on: the row coming out as the tab enters the other
  window, over its terminal and over its side panel; the caret following the pointer on it; a drop at a slot and one right of
  the tabs; a release within the slide; Esc and a tear-out over the terminal, each followed by the row leaving; a drag across
  a window without stopping; focus mode and F11 as no target; the same docks with auto-hide off, unchanged.

## The header

- Every classified tab's header reads `[icon] ● <title>`. The dot is a state-colored `Ellipse` with a
  thin black stroke in `TabHeaderControl.xaml`'s indicator row (dot-wrap margin `0,1,6,-1`; a
  `TabViewItemHeaderIconMargin` override `0,0,4,0` on the `TabView` in `TabRowControl.xaml`), bound to
  `TerminalTabStatus.AgentStatusVisible` / `AgentStatusBrush` and set idempotently by
  `_SetTabAgentDot(tab, color?)`, which also hands over the state word for UI Automation. Tab icons are
  hidden by default (`showTabIcon`).
- **Colors** (`AgentStatusColors.h`, `AgentStatusColorFor`): a managed session wears its Triage-Board
  state color — Running blue · Waiting goldenrod · NeedsApproval orange-red · Error crimson · Done green ·
  Idle gray; a managed Codex at its 3-state floor (Running · Waiting · Idle). An observed, unmanaged tab
  (pwsh / cmd / a claude not yet prompted / an external codex) wears a dim gray dot. ⚠
  `AgentManagerContent.cpp` keeps its own identical `StateColor` table for the board: change both.
- **The flash ring (unread):** when a session leaves Running for Idle, WaitingForInput or NeedsApproval
  (not Done or Error) on a tab that is not the focused tab of the active window, its dot grows a ring
  drawn behind it (`TerminalTabStatus.AgentFlashRingVisible`, `_EvaluateAgentFlash`). Visiting the tab
  clears it (`_VisitTabClearFlash`, from `_OnTabSelectionChanged`), and so does activating a background
  window whose selected tab rang (`_OnAgentWindowActivated`). The tab menu's Mark Unread sets it by
  hand. A session archived and later restored forgets its last state, so it never flashes spuriously.
  The ring's color and opacity come from `flashRingColor` (`#AARRGGBB`, default `#CCFF0000`) through the
  per-window `_flashRingBrush` (`_RefreshFlashRingBrush`, live on Save and across windows). Every ring
  blinks in lockstep, 600 ms on / 600 ms off: the page sets the flag once per flash and the header runs
  `AgentLockstepBlink`, a composition expression on the ring's `Opacity` that follows one shared clock
  per UI thread (`TabHeaderControl::_UpdateFlashRingAnimation`). ⚠ Never set the ring's `Opacity`: a
  static set cancels the blink, and it is how the blink ends. `_OnAgentFlashTick` (600 ms) only
  re-asserts rings, prunes closed tabs and publishes the unread census (the taskbar count).
- **The 3 dots** of an unsent draft sit below the dot (`HeaderPendingDots`, `AgentPendingVisible` /
  `AgentPendingBrush`, `_SetTabPending`). They pulse (`AgentDotsPulse`) only on a started tab whose
  header is in the live tree, with Windows' animation effects on; otherwise they stand still (a dormant
  tab's remembered draft). Their color is the light/dark pair picked by the tab color's luminance
  (`PendingDotsColorFor`, PENDING_INPUT.md).
- **The spark crown** (`HeaderCacheWarmGlow` + `HeaderCacheWarmSparks`): a soft amber glow behind the dot
  and three embers rising from it while the session is at rest and its server-side prompt cache is still
  warm — the tab twin of the board's ⚡ glyph, from the same predicate (`ServerCacheStillWarm`,
  `serverCacheMinutes`, default 5; never while Running). It is polled on the scanner's ~2.5 s tick
  (`_ScanCacheWarmTabs` → `_SetTabCacheWarm` → `AgentCacheWarmVisible` / `AgentCacheWarmBrush`), because
  warmth ends on a clock, not an event. The glow loops through `AgentOpacityLoop` (two concentric flat
  discs in one Grid, breathing together); the embers are composition visuals (`AgentEmberSparks`)
  colored by a fire pair picked against the tab's rendered background (`CacheWarmSparkColorFor`:
  `#FFC107` on a dark tab, `#B02A00` on a light one; copied by `_SyncCacheWarmEmberColor`). The embers
  are drawn last (over the favorite crown), the glow first (under the flash ring); each ember rests at
  opacity 0 and rises ≤ 3 DIP inside the 18 px cell. Animated only while the header is in the live tree
  and Windows' animation effects are on (a still crown = the steady glow, embers hidden). The embers'
  container hangs on the sparks canvas only while they run (UI_THREAD.md §20g, item 7; NOT BUILT yet): a
  stop detaches it, so XAML's frame walk no longer visits a crown that was warm once for the rest of the run.
- **The favorite marker** (FAVORITES.md §5a), chosen by `favoriteIcon`: **Crown** (default) — a gold
  (`#F5C242`) `Path` crown at the dot's north-west, tilted, drawn over the dot — or **Star** — the dot as
  the center of a white, gold-tipped five-point star drawn behind it. `HeaderAgentFavoriteCrown` /
  `HeaderAgentFavoriteStar`, mutually exclusive through `AgentFavoriteVisible` /
  `AgentFavoriteStarVisible` (`_SetTabAgentFavorite`, `_RefreshTabFavoriteCrown`,
  `_RefreshAllFavoriteIcons`, from the durable `IsSessionFavorite`). Never a title prefix (Rule #11).
- **The selection pill:** a translucent accent pill behind the tab (`HeaderAgentSelectionPill`,
  `AgentSelectionVisible` / `AgentSelectionBrush` at ~40% alpha, `_SetTabSelectionPill`) while the
  Agent Manager page shows and the session is hovered or selected there.
- **Tag ribbons** hang ~70% below the tab's bottom edge from an always-open parented popup
  (`HeaderTagBookmarksPopup`; [TAGS.md](TAGS.md)).
- **The note glyph** (2026-11-16, [SESSION_NOTES.md](SESSION_NOTES.md) §4b): a small QuickNote glyph after the title of a
  tab whose session has a note (`HeaderAgentNoteGlyph`, the title row's third, Auto column, so the title trims before
  it), x:Load-bound to `TerminalTabStatus.AgentNoteVisible` — an un-noted tab creates no element. Not hit-testable:
  the tab's rich card shows the note right under its title. Set by `_SetTabAgentNote` / `_RefreshTabNote` (launch, bind,
  a save here) and `_RefreshAllTabNotesIfChanged` (the notes epoch, from the liveness sweep).
- **The rich tooltip** (a session-aware hover card) is `AgentSessionToolTipHost`
  ([HANDOVER_tab-tooltip.md](HANDOVER_tab-tooltip.md): its lifecycle, invariants and crash history);
  its tag row's opacity is `tooltipTagsOpacity` (0.9).
- The side panel's cards wear the same icon through `AgentStatusGlyph`, the code twin of
  `HeaderAgentStatusDotWrap` (one blink clock; `AgentMakeCacheWarmGlow`; motion rules in
  `AgentMaster/StatusIconMotion.h`). ⚠ A change to the wrap's elements or to
  `TabHeaderControl::_Update*Animation`'s gates must be made in the twin too.

## The tab menu

Agentmaster's items in a tab's context menu (shown for a managed session unless noted; visibility set
when the flyout opens): Activate Tab and Activate All Tabs (N) for dormant tabs, Rename Automatically right under Rename tab
(F2) (2026-12-24, NOT BUILT; a Claude session only: the AI writes a new title from the conversation, and the tab's title pulses
until it is in — [AI_TITLES.md](AI_TITLES.md) §13; `TabHeaderControl::SetTitlePulse`), Set Note… (F3) / Edit Note… (F3) under it
([SESSION_NOTES.md](SESSION_NOTES.md) §3a: the note editor card under the tab; F3 is the
`agentOpenSessionNote` action, which passes the key through on a shell tab), Mark Unread, Open In
Explorer (`OpenSessionFolder`: the effective folder), Copy ▸ (`CopySessionField`), Show Transcript (F4)
([TRANSCRIPT_OVERLAY.md](TRANSCRIPT_OVERLAY.md) §3m: F4 is the `agentShowSessionTranscript` action — the focused tab's
transcript, F4 again closes the view; it passes the key through on a shell tab), Tags,
Filter ▸ right under Tags (the side panel card menu's Filter lines for the tab's session, filled at every open by
`TerminalPage::_SidePanelFillTabFilterMenu`; a pick narrows this window's side panel and brings its cards on screen —
[SIDE_PANEL.md](SIDE_PANEL.md) §2l *The Folder line's own click, and the tab menu's Filter*),
Favorite / Unfavorite, New Session Here… and Fork session… (each opens its dialog, where the first message, the title, the
model and the preset are picked — [AI_TITLES.md](AI_TITLES.md) §14, 2026-12-25, NOT BUILT; before, submenus of models —; a
Codex tab's two lines have no "…" and act at once; a shell tab's Fork session is Windows Terminal's duplicate tab;
`Tab::SetAgentLaunchLines`), Restart session, Deactivate ▸ (a mouse
or pen click on the line itself parks this tab, the same as its Deactivate Tab, unless the tab is already parked;
resting on it opens the submenu — `AgentWireSubmenuHeaderClick`, AGENT_MANAGER.md *Deactivating sessions*)
and Close ▸ (a click on the line itself closes this tab, the same as Close tab right below it, with the same
question first — 2026-12-24, NOT BUILT; AGENT_MANAGER.md *Closing sessions* —; resting on it: Close tabs to the
left / right, Other tabs, Of Same Folder, Other of Same Folder, All tabs, ★ Favorite & Close All Tabs). Their
behavior: [AGENT_MANAGER.md](AGENT_MANAGER.md) (*Closing sessions*, *Deactivating sessions*). In the Remove-colors mode Change tab color and `openTabColorPicker` are
disabled on every tab; the color flyout opens with its Custom and Advanced sections expanded
(`tabColorPickerCustomOpen`, `tabColorPickerAdvancedOpen`). The close button and middle-click close
follow `showTabCloseButton` and `closeTabOnMiddleClick`.

## Size

- **Settings** (GLOBAL; applied live on Save and across windows by `_ApplyTabSizingSettings`, and at
  engine init before the first tab; logged `[tab-size]`): `tabWidthMode` — Windows Terminal setting
  (the default: Terminal's own `tabWidthMode`) · Equal width · Fit to title · Compact; `tabMinWidth` /
  `tabMaxWidth` (130 / 240 px, band 40–1000; the max is raised to the min, `NormalizeTabWidthRange`);
  `tabTitleFontSize` (12, 8–28) and `tabTitleFontWeight` (Normal / SemiBold / Bold; the rename box
  follows); `tabMinHeight` (32 px, 20–120). A "Reset tab size to defaults" link resets the form.
- **How each lever lands:** Equal width re-publishes the `TabViewItemMinWidth` / `TabViewItemMaxWidth`
  application resources at the root of `Application.Resources` (`_PublishTabWidthBounds`; MUX reads
  them on every width pass) and forces a width pass (`_ForceTabStripWidthPass`, then
  `_ClearTabStripListMaxWidth`); the resources are process-wide, so a per-window record
  (`_tabSizingApplied*`) decides the forced pass in a window reached by the broadcast. Fit to title and
  Compact set per-item `MinWidth` / `MaxWidth`; the height is per-tab `MinHeight`; the font is
  `TabHeaderControl::ApplyTitleFont` on the title and the multi-line reserver TextBlocks. A default
  clears Agentmaster's local value, so the XAML styles govern. The effective mode also reaches
  `Tab::_UpdateHeaderControlMaxWidth` (the rename box's cap) through `SetTabWidthModeOverride`.
- **The title stays inside its tab:** it sits in the star column of the header's 2-column title row
  (`HeaderTitleRow`) with `TextTrimming="CharacterEllipsis"`, so a long title ends in "…" and the close
  button and separator stay visible; the rename box shares that column (MinWidth 40). In Equal width
  the selected tab is held at the maximum width while its rename box is open (`RenamingTabWidth`, 200 px
  floor, `Tab::RenamerOpenChanged` → `_ApplyTabSizingToTab`).
- **Equal width never widens a tab for its title** (min / max only clamp the share every tab gets);
  Fit to title does, up to the maximum. A hint under the sliders says so (`_UpdateTabWidthHint`).

## Revealing a tab

- **The strip virtualizes:** its `ItemsStackPanel` derealizes far-off tabs (windows hold hundreds), and
  `StartBringIntoView` silently does nothing on a derealized `TabViewItem`.
- **The strip ignores bring-into-view requests:** `_EnsureTabStripScrollViewer` sets
  `BringIntoViewOnFocusChange(false)` on its ScrollViewer when it binds it (one `[strip] bring-into-view
  off` line per window). MUX's `OnItemsPresenterSizeChanged` → `BringSelectedTabIntoView` runs on every
  content resize, and a big strip's content resizes while the user scrolls. XAML acts on a request from
  inside the ScrollViewer only when the request is forced or `BringIntoViewOnFocusChange` is true;
  `ChangeView` and `ListView::ScrollIntoView` are not such requests.
- **`_RevealTabInStrip` is the only way the strip scrolls to a tab.** The tab-switch funnel
  (`_UpdatedSelectedTab`) calls `_RevealTabInStrip(tab, leaveFullyVisibleInPlace=true)`: ScrollIntoView
  plus a precise pass on Low-priority retries for a far tab; a tab already wholly on screen never moves.
  The placement is the pure `DecideTabStripRevealOffset` (`TabDragMath.h`, `TestTabStripReveal`),
  measured viewport-relative (MUX 2.8.4 puts the `<` / `>` buttons beside the viewport, not over it);
  `_revealTabStripGeneration` stops an older retry chain. Selecting the tab that is already selected
  (`_FocusClaudeSessionTab`) and a card click on the Manager page (`_RevealClickedSessionTab`) reveal
  explicitly; a renaming tab is kept on screen after every size change (`_TrackRenamingTabInStrip`);
  after a Deactivate the strip is kept where it was (`_KeepTabHeaderInView`).
- **The scroll extent is an estimate:** the panel records one width per laid-out index
  (`StackingLayoutStrategyImpl::RegisterSize`) and estimates every other tab at the average
  (`EstimateNonGroupedExtent`); a record goes stale when a width changes while its tab is not laid out,
  so the extent changes while the user scrolls and an offset never maps steadily to an index.
- ⚠ Never `StartBringIntoView` a tab; never compute a scroll offset from an index; never `ScrollIntoView`
  a tab the strip has not laid out yet (the next measure anchors it at index × average width).
- **New tabs:** `_InitializeTab` selects the new tab with the tab-switch funnel held
  (`_holdTabSwitchForNewTab`), settles the strip, then runs the held switch. Settle only with the tab that
  must end up on screen already selected, and never right after a new tab's content swap (its first
  layout would start its terminal before `_LaunchClaudeSession` wires the session). Inside
  `_OnFirstLayout` every settle is a no-op (the layout manager's reentrancy guard), which keeps a window
  restore fast and its tabs dormant.
- **Moves and removals:** `_TryMoveTab` suppresses the funnel while the tab is out of `TabItems`
  (`_movingTab`), so the momentary neighbor selection marks nothing read and wakes nothing. `_RemoveTab`'s
  successor selection bypasses the funnel (`_removing`) and calls `_ApplyAgentTabSelection` itself. ⚠ Add
  any new per-selection effect to `_ApplyAgentTabSelection`, never inline in `_OnTabSelectionChanged`.

## Dragging tabs

- **Native MUX drag is off:** `CanReorderTabs(false)` + `CanDragTabs(false)` (`TerminalPage::Create`,
  the configuration Windows Terminal ships for elevated windows), and every `TabViewItem` is pinned
  `CanDrag(false)` by `_ApplyTabDragPolicy`. The reason is CLAUDE.md's Gotcha *MUX TabView drag-start
  null-deref*: any native drag on a scrolled, overflowed strip can crash inside MUX.
- **Reorder and tear-out are a pointer-owned gesture** (`_WireTabReorderGesture` / `_TabReorder*`):
  press a header (mouse or pen; touch keeps native strip panning); past a 6 DIP threshold the pointer is
  captured on the TabView, and an accent insertion caret (parented in the TabView's template root, since
  with tabs in the titlebar the tab row is not under `Root()`) tracks the midpoint rule over the realized
  headers only (`DecideTabInsertionSlot`), with edge auto-scroll (per move, plus a 50 ms hold-still
  `SafeDispatcherTimer`). Nothing moves until the release, then one `_TryMoveTab` (UIA announce, settle).
  A release clear of the strip tears the tab out into a new window through the native downstream
  (`_sendDraggedTabToWindow`); Esc cancels.
- **Docking into another window:** a release over another Agentmaster window's tab-strip row moves the tab
  into that window at the aimed slot, and the target's own caret previews the slot while the drag hovers
  its strip. Each window registers a dock target (`Engine::RegisterWindowDockTarget`: its top-level HWND
  and a probe; `FindWindowDockProbe`; detached in `~TerminalPage`); the dragging window finds the
  top-level window under the cursor (`WindowFromPoint` → `GA_ROOT`, z-order-true, its own excluded) and
  calls that window's probe synchronously (every window lives on the Emperor's one UI thread). The probe
  (`_DockProbeHit`) maps screen → client → island DIPs → TabView-local, hit-tests the strip row (y only,
  12 DIP slack; a drop right of the tabs appends) and answers the slot with the same `TabDragMath`; in
  preview mode it lights the target's caret (`_UpdateDockPreview` / `_ClearDockPreview`) and brings an
  auto-hidden tab row out. The row counts where it is when OUT, never where a hidden one is parked, and a
  window that cannot show it (focus mode, full screen without tabs) is no target (*A tab dragged in from
  another window*, above). The send is the
  native downstream: `_sendDraggedTabToWindow(<window id>, slot)` → `_MoveContent` →
  `AppHost::_handleMoveContent` → the target's `AttachContent` + `_TryMoveTab`; then the target window is
  foregrounded. A foreign process's window or any failure reads as a miss and tears out.
- The OLE receive side (`AllowDropTabs`, `_onTabStripDragOver` / `_onTabStripDrop`) and the native drag
  handlers stay wired and inert.
- **Logs:** `[nav] tab-drag-begin <ident>` ↔ `tab-drag-end` (`from=N to=M` / `(docked into window <id> at
  slot N)` / `(no same-window reorder)` / `(torn out to a new window)` / `(cancelled: esc|capture
  lost|tab closed mid-drag)` / `(tear-out refused: not a terminal tab)`; a begin with no end = died
  mid-drag), `[nav] tab-drag-over window <id> (its auto-hidden tab row comes out)`,
  `[nav] tab-move <ident> idx=N -> M`, `[nav] tab-send-to-window <ident> win=<id|-1> idx=N`,
  `[tab-new] idx=N tabs=M <ident>`, `[tabdrag-guard]` (`<ident>` = `_DescribeTabForLog`).
- ⚠ Route every `TabItems()` mutation through `_SettleTabStripLayout()` (an `UpdateLayout()` after
  `_InitializeTab` / `_RemoveTab` / `_TryMoveTab`) and `_ApplyTabDragPolicy(tvi)`.

## Header layout rules

- **A `TabViewItem` never clamps its children's desired size:** XAML treats each item of a ListView on an
  ItemsStackPanel as a non-clipping subtree (`FrameworkElement::MeasureCore`;
  `ListViewBase::PreProcessContentPreparation`). `Width` / `MaxWidth` still clamp and a
  `ScrollContentPresenter` clamps itself, but a TextBlock in a horizontal StackPanel reports its whole
  text; the tab then arranges its content at that width and clips it at its own. Bound every header
  child that can grow (a Grid star column + `TextTrimming`, or `MaxWidth`).
- **A `TabViewItem` takes every mouse or pen LEFT press before your handler:** XAML runs the class
  handler first, and `ListViewBaseItem::OnPointerPressed` marks a left press handled (right and middle
  presses stay unhandled); the selection happens on the release (`OnPointerReleased` performs the queued
  tap unless the release arrives handled). Register with handledEventsToo
  (`AddHandler(UIElement::PointerPressedEvent(), box_value(PointerEventHandler{…}), true)`), tell a press
  on an inner control (the close button, the rename box) from a press on the tab by walking
  `OriginalSource` up to the item (`ResolveTabPressTarget`), and keep a click from selecting by marking
  its release handled below the item (a one-shot `PointerReleased` on the template root,
  `_ArmTabShiftActivateRelease`). Shift+Click on a dormant tab activates it in place. Every ListView /
  GridView item behaves the same.
- `_updateAllTabCloseButtons()` re-applies the theme's close-button visibility to every tab on every
  theme or settings apply: a tab that must keep `CloseButtonVisibility::Never` needs a skip there.
