# 02 · The fleet side panel (SP)

> Conventions and fixtures: [README.md](README.md). Spec: SIDE_PANEL.md §1–§5; CLAUDE.md *The SIDE PANEL*.

**What shipped.** 0.7.9: a panel that belongs to the window, docked LEFT of the terminal (⇄ flips it): the
session cards (state dot, folder color band, draft dots, timing, tag ribbons, filter box, the board's sort,
per-window LOCAL / GLOBAL) over the summary of the session you are in; card click = peek; ⌖ scrolls to the
selected tab's card (a plain scroll until 2026-12-26, below); **Sum** hides the summary so the cards fill the panel (a card's hover then shows no rich card —
a feature, SP-K2); **+** opens the
launch row in a card at the click; per-window splitters; « collapses. 0.8.0: the card list is virtualized and
a card costs no composition node; the **+** card opens with its folder list ready; one click on Launch
while its preset menu is open. After 0.8.0 (NOT BUILT): each card's dot is the tab strip's status icon — the
draft's three dots under it, the red unread ring, the cache-warm spark crown (SP-08). After 0.8.x (2026-11-03; in dev
0.0.1.42 and production 0.8.0.9): the header line is **+** · **Sum** · **⋯**, and the ⋯ menu holds the dock, ⌖, the
card scope, the card order and the collapse that were buttons on it (SP-10). 2026-11-04 (NOT BUILT): the line mirrors
with the dock — **⋯** · **Sum** · **+** from the window's left edge docked left, ⋯ always at the window's edge — the
menu hangs from ⋯'s outer edge, and the dock item sits below the separator, just above the collapse (SP-10).
2026-11-06 (NOT BUILT): a card's menu pins it to the top of the list, right under Jump to Tab (SP-11); the filter box's
tip waits 3 s like the buttons'. 2026-11-07 (NOT BUILT): a card's Open New Session Here and Fork session open the new tab
right after the card's tab, in that tab's window (SP-12). 2026-11-18 (NOT BUILT): a card's Rename opens a floating rename
card under the card, and its rename reaches the tab, every window and the Telegram topic (SP-18; it did nothing visible
before: SP-K4). 2026-11-20 (NOT BUILT): the ⋯ menu ends with **Settings**, the Agent Manager's settings card over the tab
on screen — the tab stays, the keyboard goes into the card and back (SP-19). 2026-11-24 (NOT BUILT): **Sessions…** right
above it, the tab row ▾ menu's item copied — the Sessions browser over the window (SP-20). 2026-11-26 (NOT BUILT): a STATS
ROW under the filter box, always in card mode — a circle per state with its count, a click toggling that state's filter —
over the chips; the header's Sess reads **Closed** (SP-21). 2026-12-01 (NOT BUILT): the selected card's 1 px ring is one
soft white (#DCDCDC) on every state, no longer its state color (SP-02). 2026-12-25 (NOT BUILT): every button of the header is a
picture, and there are three more: a magnifier that hides the filter box and the rows under it, so only the cards remain, while
the filters keep filtering (SP-23), and ‹ › by the terminal; Closed steps through a third view, only closed sessions (SP-24); a
strip in the ⋯ menu shows or hides each button in every window, and ‹ › go back, or to the tab beside (SP-25). The same day (NOT
BUILT): the funnel filters by the Prompt Queue, and a card shows how many prompts wait and whether they go (SP-26). And (NOT
BUILT) the + card takes the session's first message and its title, with titles suggested by the AI, and is the dialog of every
"Open New Session Here…"; "Fork session…" opens a dialog of its own (SP-05, SP-12, flows/23 TCM-14). 2026-12-26 (NOT BUILT): the
card of the tab on screen is always in view — a tab change glides the list to it and lights it up, it sticks to the edge it leaves
by, and it stands on top of the list when the typed text or a filter hides it (SP-03).

## Lifecycle model

```text
 window opens ─► panel (LEFT, LOCAL, Sum on, ⌖ on) seeded from the global defaults (last resize wins)
   │
   ├─ cards: one per session in scope; edited in place on registry changes (≥ 500 ms apart), timing texts every ~30 s
   ├─ summary: FOLLOWS the focused tab's session ──card click──► PEEK (pinned) ──click into the terminal──► FOLLOW
   ├─ + ─► launcher card at the click (folder list open) ─► launch / Esc×2 / outside / + / tab switch ─► closed
   └─ ⋯ ▸ Collapse (« on 0.8.x) ─► 20 px strip ─► » ─► panel (updates deferred while collapsed, one catch-up)
        (2026-11-12: the strip floats over the terminal's edge, hidden; the pointer within 40 DIPs of it shows it — SP-16)
        (2026-11-20: the strip is a 12 × 40 DIP leather card 80 DIPs down, the whole card the button; reach 25 DIPs — SP-16)
        (2026-11-27: from a window's 6th day of use without opening its panel, only 15 DIPs around the card — SP-16 E9)

 per window (windows/<id>.json): width, split, collapsed, Sum, LOCAL/GLOBAL      global: dock side, ⌖, the defaults
```

---

### SP-01 · The panel shows this window's sessions

> **Since** 0.7.9 · **P0** · **Needs** F-S2, F-W2 · **Spec** SIDE_PANEL.md §1, §2

**Promise.** By default the panel lists the sessions hosted in THIS window, each card showing its state,
folder color, draft dots, timing and tags; GLOBAL widens one window's list to every window.

**Phases**
1. **Default.** *Do:* F-W2 (window 1: A, B; window 2: C). *Expect:* window 1's panel: A and B; count line `2
   of 3 sessions in this window`; window 2: C.
2. **Card content.** *Expect per card:* the title on a band in the session's folder color (black or white text
   by contrast), the state dot + word, the timing line `created …, active … ago` (ends in `…` on a narrow
   panel), `leaf / branch`, tag ribbons in the band's top-right corner, three dots while a draft exists (since
   SP-08, NOT BUILT: under the dot, in the tab's status icon).
3. **State follows.** *Do:* run a turn in A. *Expect:* A's dot and word follow STA-01 within a scan tick.
4. **GLOBAL.** *Do:* window 1's ⋯ ▸ Card scope ▸ GLOBAL (its LOCAL → GLOBAL button on 0.8.x). *Expect:* A, B, C;
   count `… across all windows`; window 2 stays LOCAL (no leak).
5. **Restart.** *Expect:* window 1 reopens GLOBAL, window 2 LOCAL; a NEW window starts LOCAL.

**Edge cases**
- **E1 A tab docked into / torn out of the window** (no registry change) → the LOCAL list follows within a
  tick.
- **E2 Codex session** → a teal `codex` pill.
- **E3 Collapsed** → no updates while collapsed; one catch-up on expand.
- **E4 Filter box** → `ParseSessionQuery` grammar: AND terms, `"quoted phrase"`, a whole session id
  matches the session and its forks.

---

### SP-02 · Following, peeking and jumping

> **Since** 0.7.9 · **P0** · **Needs** F-S2 · **Spec** SIDE_PANEL.md §2, §3

**Promise.** The summary shows the session you are working in; clicking a card peeks at another until you
click back into the terminal; double-click jumps to a card's tab.

**Phases**
1. **Follow.** *Do:* select tab A. *Expect:* A's card highlighted, the summary shows A. Since 2026-12-01 (NOT BUILT;
   SIDE_PANEL.md §2u) the highlight is a 1 px soft-white (#DCDCDC) ring, whatever A's state: an idle A's ring is as
   plain as a running A's. Before, it was a 1 px line in A's state color.
2. **Peek.** *Do:* click B's card. *Expect:* the summary shows B; tab A stays selected; the tab strip does
   NOT move.
3. **Back to work.** *Do:* click into A's terminal. *Expect:* the summary snaps back to A.
4. **Jump.** *Do:* double-click B's card. *Expect:* tab B selected (and scrolled into view in the strip).
5. **Context menu.** *Do:* right-click a card. *Expect:* the board card's session menu, anchored on the card;
   its **Tags** opens the tag panel right under the card.
6. **Deactivate ▸ on a card** (2026-10-23, NOT BUILT). *Do:* right-click B's card (B running, in this window,
   neither the left-most nor the right-most tab). *Expect:* **Deactivate ▸** directly above **Close ▸**, as in
   the tab menu, holding Deactivate Tab · Tabs to the Left · Tabs to the Right · Other Tabs · Of Same Folder ·
   Other of Same Folder · All Tabs · Deactivate All Idle Tabs · Deactivate All Waiting-for-you (no glyphs; the
   idle item since 2026-10-24, the Waiting-for-you item — the last one — since 2026-11-04, NOT BUILT);
   **Deactivate Tab** parks B with no confirm, its tab kept, exactly like the tab menu's item. *Check:* [LOG]
   `[nav] session-menu deactivate this <B8>`, then `[nav] deactivate-begin scope=this` / `deactivate-done …
   parked=1`.
7. **Close ▸ lines up with it.** *Do:* open B's card menu's Close ▸. *Expect:* Close Tab · Tabs to the Left ·
   Tabs to the Right · Other Tabs · Of Same Folder · Other of Same Folder · All Tabs · ★ Favorite & Close All
   Tabs; **Tabs to the Right** asks once ("Close N tabs?") and closes only the tabs right of B's tab.
   *Check:* [LOG] `[nav] session-menu close right <B8>`, then `close-all begin`.
8. **A card menu's action keeps the card and the list** (2026-10-24, NOT BUILT; SP-K3's fix). *Do:* 20+ sessions
   in this window, tab A selected (⋯ ▸ Card order ▸ MOST ACTIVE: A's card at the top); scroll the list down; right-click the 5th
   visible card B (Waiting for you) → **Move to Idle/Done**. *Expect:* B's card stays selected and its state turns
   Idle; the list does not scroll; the summary shows B. *Do:* right-click B's card again and close the menu WITHOUT a
   choice (Esc; again, a click on the panel's count line). *Expect:* the same each time: B stays selected, the list
   stays. *Do:* click into A's terminal. *Expect:* the peek ends: A's card selected and, with ⌖ on, scrolled into
   view (since 2026-12-26, NOT BUILT: the list stays, and A's card is stuck to its top edge — SP-03). *Check:* [LOG] after each
   close, `[sidepanel] focus came back to the terminal from <origin>, not by a click
   into it: the selection stays on <B8> (the focused tab shows <A8>; …)` — `<origin>` says how the menu handed
   focus back (`nowhere (…)` as read in WinUI's source, or the closed menu's own element); `e2e/suites/
   test_side_panel.py::test_card_menu_keeps_the_peek` (`needs_fix("SP-K3")`).
9. **The tab menu's order, and its three items** (2026-11-14, NOT BUILT; AGENT_MANAGER.md *The session menu*). *Do:*
   right-click B's card (B Waiting for you). *Expect:* Jump to Tab · Pin to Top · ─ · Rename (F2) · Copy › · Show
   Transcript · **Mark Unread** · **Open In Explorer** · Move to Idle/Done · **Favorite** · Tags · Filter › · ─ · Open
   New Session Here… · Restart session · Fork session… · ─ · Deactivate › · Close › (the two launch lines were submenus until
   2026-12-25). *Do:* **Mark Unread** (A
   selected). *Expect:* B's tab ring flashes until B's tab is visited. *Check:* [LOG] `[nav] mark-unread <B8>`. *Do:*
   **Open In Explorer**. *Expect:* File Explorer on B's folder (`[nav] open-path`). *Do:* **Favorite**. *Expect:* B's tab
   wears the crown; the card menu now reads **Unfavorite**. *Check:* [LOG] `[nav] favorite <B8> on`.
10. **Deactivate's own click** (2026-11-14). *Do:* right-click B's card (B running), click **Deactivate**
    at once (no rest). *Expect:* the menu closes and B parks, exactly as Deactivate Tab parks it (no question; the
    running turn is cut off). *Check:* [LOG] `[nav] session menu: the Deactivate line's own click <B8>`, then `[nav]
    session-menu deactivate this <B8>` and `deactivate-begin scope=this` / `deactivate-done … parked=1`. *Do:* right-click
    the parked B, click Deactivate. *Expect:* nothing parks (Deactivate Tab is grayed); resting on the line opens the
    submenu.
11. **Close's own click** (2026-12-24, NOT BUILT). *Do:* right-click B's card (A's tab on screen), click **Close** at once
    (no rest). *Expect:* the menu closes and "Close session?" asks about B, exactly as Close Tab does; Close closes B's tab
    and leaves A's alone. *Check:* [LOG] `[nav] session menu: the Close line's own click <B8>`, then `[nav] session-menu
    close this <B8>` and `close-begin` … `close-done`. *Do:* the same on a parked session's card. *Expect:* the same (Close
    Tab is never grayed). Resting on the line opens the submenu.

**Edge cases**
- **E1 On the Agent Manager page** a card click also scrolls the tab strip to that session's tab (even a
  re-click of the selected card).
- **E2 A shell tab focused** → nothing to follow; the current peek is kept.
- **E3 A session in another window** (GLOBAL) → double-click brings that window to the front.
- **E4 The tab menu's gates** (phases 6–7) → on the card of the window's left-most tab, Tabs to the Left is
  grayed in both submenus; right-most → Tabs to the Right; a window's only tab → Other Tabs; a dormant
  session → Deactivate Tab grayed (Activate Tab leads the menu); an adopted session → no Deactivate ▸.
- **E5 Another window's session** (GLOBAL, phases 6–7) → no strip item grayed. Deactivate ▸ Tabs to the
  Right parks the tabs right of that session's tab IN ITS WINDOW, which stays behind; Close ▸ Close Tab
  brings that window to the front and asks there. *Check:* [LOG] `-> handed to the window that hosts its
  tab`, then that window's `[nav] session-menu-remote …` and the tab menu's own lines.
- **E6 A session whose agent exited and that no window hosts** → Close ▸ Close Tab archives it in place
  (`… archived in place`); it leaves the list and stays in Sessions.
- **E7 Deactivate All Idle Tabs on a card** (2026-10-24, NOT BUILT) → the tab menu's item (flows/07 TAB-02
  phase 7) run from the card, in the window whose side panel or page the card is on — whichever window hosts the
  card's session (a card of ANOTHER window's session no longer hands the item to that window). Its Idle sessions
  park, every other one keeps running; when other windows hold Idle tabs too, it asks first in this window
  ("Deactivate idle tabs": This window (N) · All windows (M) · Cancel — flows/07 TAB-02 phase 8); grayed while no
  window holds an Idle tab to park. *Check:* [LOG] `[nav] session-menu deactivate idle <B8>`, then
  `[nav] deactivate-idle-ask from=session menu here=N elsewhere=M` and `[nav] deactivate-done scope=idle parked=N`.
- **E8 The card menu closed with Esc, by any other item (Copy, Mark Unread, Favorite), or by a click outside it**
  (phase 8, NOT BUILT) → the same: B stays selected and the list stays. A click that only closed the menu (XAML
  gives it to no element) does not end the peek — even one on A's terminal; the next click into the terminal does.
- **E9 Show Transcript from B's card menu, then Esc** (phase 8, NOT BUILT) → when the reading view closes, B is still
  selected and the list has not moved.
- **E10 The window comes back to the foreground** (Alt+Tab away and back while peeking B; NOT BUILT) → B stays
  selected: returning to the window is not a touch of the terminal (since the second version of SP-K3's fix; the
  first version, a0e892b90, followed there).
- **E11 Deactivate All Waiting-for-you on a card** (2026-11-04, NOT BUILT; the item after Deactivate All Idle
  Tabs) → the tab menu's item (flows/07 TAB-02 phase 9) run from the card, by E7's rules: in the window whose side
  panel or page the card is on, whichever window hosts the card's session. Its Waiting-for-you sessions park and
  keep that state (the goldenrod dot, the unread ring), every other one keeps running; when other windows hold
  Waiting-for-you tabs too, it asks first in this window ("Deactivate Waiting-for-you tabs": This window (N) · All
  windows (M) · Cancel — flows/07 TAB-02 phase 10); grayed while no window holds one to park, on its own gate (the
  idle item can be enabled while it is grayed). *Check:* [LOG] `[nav] session-menu deactivate waiting <B8>`, then
  `[nav] deactivate-waiting-ask from=session menu here=N elsewhere=M` and `[nav] deactivate-done scope=waiting
  parked=N`.
- **E12 Another window's session** (GLOBAL, phases 9–10; NOT BUILT) → Mark Unread flashes the ring of B's tab IN ITS
  window (`[nav] mark-unread <B8> -> handed to the window that hosts its tab`, then that window's `[nav] remote
  session-action markunread <B8>`); Favorite repaints that window's crown at once (`remote session-action
  refresh-favorite`); Deactivate's click parks the tab there (E5's hand-over), and Close's click brings that window to the
  front to ask, like its Close Tab.
- **E13 The board card and the tree row** (phases 9–11) → the same menu, the same order and the same click (no Pin to
  Top, no Filter: those two are the side panel's own).
- **E14 Deactivate or Close on a touch screen, or with the keyboard** → a tap, Enter, Space or → opens the submenu;
  nothing parks or closes until an item is picked.
- **E15 The selection ring and the hover** (2026-12-01, NOT BUILT; SIDE_PANEL.md §2u) → hovering another card shows its
  half-strength state-color line, as before; hovering the selected card keeps its soft-white ring; when the selection
  moves (a click, a tab switch), no card changes size and the list does not move. The AI view's result cards and a
  selected card in the Closed list wear the same ring (the closed card's dimmed with it).

---

### SP-03 · The card of the tab on screen is always in view (⌖)

> **Since** 0.7.9 as a plain scroll to the nearest edge; what is below since 2026-12-26 (NOT BUILT) · **P1** · **Needs** six sessions
> and a card list 3 to 4 cards tall for phases 1–6, 40+ sessions (mock) for phase 7 · **Spec** SIDE_PANEL.md §2a, §2x, §2f

**Promise.** Changing the tab always leaves its card in sight, and nothing else moves the list. A card out of view is glided to and
stops a third of the way down, and the card lights up for a second, moved or not; only a double-click on the card itself changes the
tab without either. While the tab stays, its card sticks to the edge it left by; hidden by the typed text or a filter, it stands on
top of the list.

**Phases**
1. **A card out of view.** *Do:* NEWEST order, the first card's tab on screen; click the tab of the fourth card. *Expect:* the list
   glides (under half a second) until that card is a third of the way down, whole; it lights up — a white ring and a shine — and is
   an ordinary selected card again after a second. The keyboard stays in the terminal. *Check:* [LOG] `[sidepanel] tab card <sid8>:
   row 3, 0 -> <offset> (window <w8>)`.
2. **A card in view.** *Do:* click the tab of the card above it. *Expect:* the list does not move; the card lights up. *Check:* [LOG]
   `… row 2 is in view`.
3. **The card leaves the view.** *Do:* turn the wheel over the list to its end. *Expect:* as the card's row passes the top edge, the
   card sticks there, over the list, with a shadow below it and ▲ at the right end of its band; no other card moves, and the list
   stays where the wheel left it. Its hover and its right-click menu are the card's; the wheel over it turns the list. *Do:* click
   it. *Expect:* the list glides to the card's place, a third of the way down, and the card there lights up; the stuck one is gone;
   the tab is the same. *Check:* [LOG] `[nav] sidepanel tab card -> its place <sid8>`. Past the bottom edge it is the same with ▼.
4. **A double-click on a card.** *Do:* double-click another card in view. *Expect:* its tab comes up; the list does not move and
   nothing lights up. *Check:* no `tab card` line.
5. **The typed text or a filter hides the card.** *Do:* type a text that leaves another session's card only; then the same with the
   funnel. *Expect:* the tab's card stands on top, one row above the first card of the list: the stuck card's look, without an arrow
   and without any words about it. Empty the box / clear the filter: it is gone. *Check:* [LOG] on a tab change meanwhile, `… hidden by
   the text or a filter, so on top of the list`.
6. **⌖ off.** *Do:* ⋯ ▸ Scroll to the selected tab. *Expect:* a tab change moves nothing, lights nothing and shows no stuck card, in
   every window; settings.json `sidePanelTabCardInView` is false. *Do:* pick it again. *Expect:* the list goes to the tab's card at
   once.
7. **A far card.** *Do:* 40+ sessions; click the tab whose card is the last. *Expect:* the list hops, then glides about a screen; no
   empty stretch; the rows around the card exist (virtualized list). *Check:* [LOG] the line says `after a hop`.
8. **A new session** (launch) → its card is the first (MOST ACTIVE: right under the Running ones; MOST RECENT), and the list goes there.

**Edge cases**
- **E1 Send a prompt with the list scrolled down** (MOST RECENT) → the card becomes the first; the list stays; the card sticks to the
  top edge.
- **E2 A collapsed panel, or the AI view** → a tab change meanwhile is answered when the list is back.
- **E3 A shell's tab, the Agent Manager page, Closed's third view, a list less than two cards tall** → no stuck card.
- **E4 `/clear` in the tab** → the stuck card goes on with the new conversation; the list does not move.
- **E5 A double-click on a listed card while a hidden card is on top** → the cards stay in place until the pointer has left the list,
  then move up by one row.
- **E6 The first start of this build** → ⌖ is on, also in a profile where the older scroll was off.
- **E7 Windows' animations off** → the list still gets there; the light stands still for a second.
- **E8 Pin to Top** → its own scroll, to the top and with no light (SP-11 E1).

*Tests:* `test_side_panel.py::test_the_tabs_card_stays_in_view` (phases 1–6, `needs_fix("SP-F9")`, not run yet), `TestSidePanelTabCard`.

---

### SP-04 · Sum off: cards fill the panel, and a card's hover opens no rich card

> **Since** 0.7.9 · **P1** · **Needs** F-S2 · **Spec** SIDE_PANEL.md §2d

**Phases**
1. **Sum off.** *Do:* click **Sum**. *Expect:* the summary area and its splitter disappear; the cards fill
   the panel.
2. **Hover.** *Do:* rest the pointer on a card. *Expect:* NO rich card opens (a feature, the user's ruling of
   2026-10-24: SP-K2, *Reclassified* below); the same hover on the session's TAB still opens the tab's rich card.
   (Until the ruling this phase expected the rich card beside the panel, SIDE_PANEL.md §2d; the test desktop never
   showed it, on 0.8.0 or 0.8.1.1.)
3. **Leave.** *Expect:* nothing to close; the card and the panel's own controls stay as they were.
4. **Persist.** *Expect:* per window; the last change seeds new windows.

**Edge cases**
- **E2 Tag ribbons** on a card are a tooltip-free zone: hovering them opens the tag hover panel. (E1, "docked right:
  the rich card opens left of the panel", went with phase 2's ruling.)

---

### SP-05 · The + launcher card

> **Since** 0.7.9; folder list ready + one-click Launch 0.8.0 · **P0** · **Needs** mock, keys · **Spec** SIDE_PANEL.md §2e

**Promise.** **+** opens the Agent Manager's launch row in a card at the click, with the caret in the
path box and its folder list open right under it; a launch, Esc twice, a click outside, + again or a tab
switch closes it; no keystroke leaks into the terminal.

**Phases**
1. **Open.** *Do:* click **+** (panel docked left). *Expect:* a card whose corner sits at the click,
   extending toward the window's center, clamped 8 DIP inside the window: `● Claude [ box ] [Launch
   Claude]`; the box shows the Agent Manager box's text; the caret in the box; the folder list (RECENT,
   SUBFOLDERS, Browse…) open right UNDER the box — never over it or Launch.
2. **Edit mirrors.** *Do:* type a folder path. *Expect:* the Agent Manager page's box shows the same text;
   the validation underline (neutral / amber "Create & Launch Claude" / red).
3. **Esc.** *Do:* Esc once. *Expect:* the folder list closes, the card stays. Esc again → the card closes.
   *Check:* the terminal received no ESC (Claude did not interrupt / no stray input).
4. **Launch.** *Do:* + again, pick a recent folder, click **Launch Claude** once. *Expect:* one new session
   (a tab), the card closes. *Check:* [ENG] exactly one new session.
5. **One click, no hover menu** (the launcher panel, 2026-11-14 — TAB-12; SP-K1's fix of the old hover menu before).
   *Do:* + over a tab, type a folder, rest on **Launch Claude**, click ONCE. *Expect:* no menu opens (the models and
   presets are the card's pills, Default lit); one new session in front, the card closed. *Check:* no `a second Launch
   click … was ignored`. Over the PAGE the launch stays behind it (MGR-07 phase 5). The Agent Manager row's Launch keeps
   its hover menu and SP-K1's one-click completion.

> **Since 2026-11-14 (TAB-12, NOT BUILT yet) this card is the LAUNCHER PANEL** (TAB_STRIP.md *The + button: the
> launcher*): phase 1's `● Claude` is the kind chip "What to launch: Claude" (Claude, Codex, the Windows Terminal
> profiles), the box opens on the FOCUSED TAB's folder (the Agent Manager box's text is the fallback), the MODEL / PRESET
> pills and a footer sit under the row, and the folder list hangs under the whole card. E3 changed: Enter in the box
> LAUNCHES.

> **Since 2026-12-25 (NOT BUILT yet) a MESSAGE and a TITLE row stand right under the launch row** for a new Claude session
> (AI_TITLES.md §14; flows/23 TCM-14 walks them): the first message, optional, whose Enter launches and turns the button into
> **Launch & send**, and the title with its suggestions. The folder list hangs from the card's left edge, as wide as the card.
> Every "Open New Session Here…" opens this same card at the pointer, the caret in the message. A card closed by a click
> elsewhere, a tab switch or a collapse keeps both texts for ten minutes; Esc drops them.

**Edge cases**
- **E1 A session id typed** in the box (found on disk) → green underline, **Resume session** + **Fork**.
- **E2 Launch's preset hover menu open** (pointer resting on Launch) → ONE click launches (not a
  double-click); a double-click launches once. (On 0.8.0 the + card needed two clicks: SP-K1, phase 5.)
- **E2b The + card over the Agent Manager page** → the launch keeps the page and selects the new session there
  (MGR-07 phase 5); over a tab it opens in front.
- **E3 Enter** → in the BOX it LAUNCHES what is lit (since the launcher panel, 2026-11-14; while Launch is disabled — a
  red box — it only commits the path, the Agent Manager page's Enter), and so does Enter on the focused **Launch**
  button; both on the KEY-UP, so no CR reaches the terminal (`TerminalPage.AgentSidePanel.cpp`, the card's
  PreviewKeyDown/Up). From 2026-10-23 to 2026-11-14 Enter in the box only committed the path.
- **E4 Card near the window's right/bottom edge** → opens leftward/upward.
- **E5 Window resized while open** → re-placed on the next tick; the list re-anchors.
- **E6 A tab switch / collapse / dock flip** → closes the card.
- **E7 UI Automation invoke** of + (no pointer press) → anchors under the button.
- **E8 Codex** → the chip is Claude-only (tooltip says Codex launches are planned).

---

### SP-06 · Size, dock and collapse are remembered per window

> **Since** 0.7.9 · **P1** · **Needs** F-W2, F-RS · **Spec** SIDE_PANEL.md §4

**Phases**
1. **Drag.** *Do:* drag the vertical splitter (3 px) to widen the panel; drag the horizontal splitter.
   *Expect:* clamped (width 10–50% of the window, split 15–85%); the splitter tooltips never show during a
   drag (they open only after 7 s of rest).
2. **New window.** *Expect:* a new window uses the LAST resize as its default; the first window keeps its
   own.
3. **Collapse.** *Do:* ⋯ ▸ Collapse the side panel (« on 0.8.x). *Expect:* a 20 px strip; » restores; per window,
   last change seeds new windows. On a 2026-11-12 build the strip floats over the terminal's edge and hides itself
   (SP-16): » is still found by its id and its real click restores; on a 2026-11-20 build that id is the leather card.
4. **Dock.** *Do:* ⋯ ▸ Dock on the right (⇄ on 0.8.x). *Expect:* the panel moves to the right of the terminal in
   EVERY window (global); the strip's chevron and the menu's collapse symbol flip; on a 2026-11-04 build the header
   line mirrors too (`⋯ Sum +` → `+ Sum ⋯`, ⋯ at the window's edge — SP-10).
5. **Restart.** *Expect:* everything as left, per window.

**Edge cases**
- **E1 A corrupt record value** (width 0.9 in a window record) → falls back to the global default.
- **E2 Button tooltips** (+, Sum, ⋯ and every item of the ⋯ menu; on 0.8.x +, Sum, LOCAL/GLOBAL, sort, ⌖, ⇄, «) →
  open only after 3 s of rest.

---

### SP-07 · Hundreds of sessions stay cheap

> **Since** 0.8.0 · **P2** · **Needs** 300 sessions (mock; F-CORP-like fleet), the cpuhunt probe · **Spec** SIDE_PANEL.md §2f; UI_THREAD.md §13–§14

**Phases**
1. **Fleet.** 300 sessions in one window, GLOBAL panel.
2. **Scroll.** *Expect:* the scroll extent matches `count × card height`; cards appear as they scroll in;
   no blank gaps; ⌖ reveals far cards.
3. **Idle cost.** *Expect:* the UI thread's busy share stays low at rest (`tools/cpuhunt` threshold to be
   set from the first run), and the composition node count does NOT grow with the number of cards:
   measure it (`tools/leakhunt/xamltree.py`) at 100 and at 300 sessions — the two should differ by
   about one viewport's worth of realized cards, not by 200 cards' nodes. (Production's reference:
   ~700 tabs in two GLOBAL panels walked 3,634 nodes before the fix, 81% of them cards; UI_THREAD.md §13.)

---

### SP-08 · A card's status icon is the tab's

> **Since** after 0.8.0 (NOT BUILT) · **P1** · **Needs** F-S2, F-W2, mock, keys · **Spec** SIDE_PANEL.md §2g

**Promise.** Every card's state dot is the tab strip's own status icon, showing what the tab shows at the same
time: three dots under it while the session's input box holds an unsent draft, the red ring blinking around it
while the tab is unread (in step with the tab's ring, in every window's list), and the spark crown (an amber glow and
rising embers) while the server cache is warm.

**Phases**
1. **The dot.** *Expect:* each card's dot is the tab's: 10 DIP with a thin black outline, its state word beside it
   on the same line, the timing text on that line too.
2. **Draft.** *Do:* type into session A's box without sending. *Expect:* within a scan tick, three dots under A's card
   dot AND under A's tab dot, both pulsing. *Do:* send it. *Expect:* both clear.
3. **Unread.** *Do:* A on a background tab; let a turn end. *Expect:* A's tab and A's card both show the red ring,
   blinking together. *Do:* select tab A. *Expect:* both rings stop at once. *Check:* [LOG] `[unread] 0 -> 1`, then
   `1 -> 0`.
4. **Mark Unread.** *Do:* A's tab menu → Mark Unread. *Expect:* the card rings too, until the tab is visited.
5. **Cache warm.** *Do:* let a turn end. *Expect:* A's card shows the glow and the embers while A's tab does; both go
   out on the same tick once the cache lifetime (`serverCacheMinutes`, 5 by default — shorten it in the cog) has
   passed since the last API turn.
6. **GLOBAL.** *Do:* window 1's panel GLOBAL; a draft, a ring and a warm cache on a session of window 2. *Expect:*
   window 1's card for it shows all three, the ring blinking with window 2's tab.

**Edge cases**
- **E1 A dormant tab with a remembered draft** (restored, never entered) → still dots on its card, as on its tab; the
  card keeps a full dot (the tab's half-hollow dot is not carried over).
- **E2 Windows "Animation effects" off** → still dots and a steady glow without embers on cards AND tabs; the ring
  still blinks.
- **E3 Collapsed panel** → nothing moves while collapsed; on expand the indicators show their current state and move.
- **E4 The cog's "status flashing color" changed** → the cards' rings take the new color at once (one shared brush
  per window, the tabs' own).
- **E5 Cards scrolled out of view and back** (the virtualized list) → a card shows the current indicators within a
  tick; no ring left on a session whose tab was visited meanwhile.
- **E6 A Codex session** → no draft dots and no crown (both are Claude-only, as on its tab); its ring follows its tab's.
- **E7 The ring's size** (2026-11-08, NOT BUILT) → at 100%, a card's ring is 14 px with 2 px of red on every side of
  its dot; its tab's 13 px ring is unchanged (1 px left and above, 2 px right and below). Only the card's ring changed,
  by the user's call. Expected elsewhere (a replica of XAML's layout math, SIDE_PANEL.md §2g *The ring's size*): at
  125% the card's ring is 17 px with 2 px all round, at 150% 21 px with 3 px all round.

---

### SP-09 · The AI search in the side panel

> **Since** 2026-10-31 (in dev 0.0.1.42 and production 0.8.0.9; the loading icon and the end-of-request list 2026-11-05,
> NOT BUILT) · **P1** · **Needs** F-S2, mock (the AI search's model), keys · **Spec** SIDE_PANEL.md §2h; SESSIONS.md §9.6

**Promise.** The filter box's **AI** toggle turns the box into the AI search's request line and shows the model's answer and
its list in place of the cards, as side panel cards with the model's evidence under each — the Sessions page's conversation,
not a second one. Its claude.exe starts only when the box is clicked or a request is sent, and ends after the idle time set
in Settings ▸ Sessions ▸ AI SEARCH (2 hours by default).

**Phases**
1. **Toggle on.** *Do:* type a filter, then click **AI** inside the box. *Expect:* the text stays (now the request), the caret
   after it; the card area shows the strip over the conversation's last list (or an empty one); the count line reads the AI
   hint. *Check:* [LOG] `[nav] sidepanel ai on box=N`, then `[harness] sessions-search: process up` (the caret's focus).
2. **Ask.** *Do:* Enter. *Expect:* the box empties; the strip shows "❯ <request>", a spinning loading icon where the dot
   was (`am.side.ai.busy`), the plan and "Searching …" in blue ("… — N candidates, choosing…" once a search returned
   rows); the count line "AI search — searching…"; the list does NOT change while the request runs (the last answer's
   cards stay, dimmed; no candidate is drawn). At the end the pick replaces the list in one step, each card with its why;
   the answer in the strip, the green dot instead of the spinner. NOT BUILT (2026-11-05): a build of 2026-11-04 or older
   shows the candidates at once and the pick a second later, with no spinner. *Check:* [LOG] `sidepanel ai-ask turn=1
   chars=N`; then `[ai-search] side panel (window …): the idle process parks in 120 min (its request was answered)`.
3. **Results.** *Expect:* an open session's card shows its live state; a closed one reads **closed** in gray; the summary area
   below still follows the focused tab.
4. **Gestures.** *Do:* click an open session's card. *Expect:* the summary peeks it; the Manager lens follows. *Do:*
   double-click it. *Expect:* its tab comes up. *Do:* double-click a closed one. *Expect:* it resumes as a new tab in this
   window. *Do:* right-click a closed one. *Expect:* Resume here · Fork here… · Open New Session Here… · Show Transcript ·
   Copy ▸.
5. **Shared conversation.** *Do:* open the Sessions page, turn its AI on. *Expect:* its list is the side panel's; a follow-up
   asked on the page replaces the side panel's list too.
6. **Toggle off.** *Do:* type text without Enter, click **AI**. *Expect:* the text stays and filters the cards at once; the
   cards are current (a session launched meanwhile is listed), and the list goes to the focused tab's card if the tab was
   changed meanwhile (SP-03 E2). *Check:* [LOG]
   `[nav] sidepanel ai off box=N`.
7. **Persist.** *Do:* close and reopen the window with AI on. *Expect:* it opens in AI mode on the last list and starts no
   claude.exe (no `process up` line until a click into the box).

**Edge cases**
- **E1 Esc during a request** → it stops (`sidepanel ai-stop`); Esc with nothing running does nothing.
- **E2 ⊘** → the conversation resets here and on the Sessions page; the box keeps its text (`ai-reset box=N refill=0`).
- **E3 A Sessions page shows the AI search** → no side-panel park line after a request (the page's rule holds the process).
- **E4 A session Agentmaster never opened** → its card's click opens its transcript reading view (no summary record exists).
- **E5 A restored list of unknown sessions** → their cards read "session <id8> — reading…" and fill in from disk within a
  moment.
- **E6 No native claude.exe** → AI on shows the "Claude not detected" notice and the toggle stays off.
- **E7 A follow-up answered in words** (no show) → the cards stay exactly as they were (no rebuild, no scroll to the top);
  they come back to full brightness at the answer.
- **E8 The panel collapsed during a request** → no ring spins inside the collapsed panel; an expand shows the spinner
  again while the request still runs, or the final list when it ended meanwhile.
- **E9 ⊘ with an EMPTY box** (2026-11-10, NOT BUILT) → during a request and after an answer alike, the conversation resets
  and the newest request is back in the box on one line, the caret after it (`am.side.filter`'s text; `ai-reset box=0
  refill=M`); Enter asks it again as the new conversation's first request. A box of spaces counts as empty.
- **E10 The copy button under ⊘** (2026-11-10, NOT BUILT; `am.side.ai.copy`) → disabled before the first request. After
  two requests and a list, a click puts Markdown on the clipboard: `## AI search · 2 requests`, each request and Claude's
  reply (no plan text), `### Listed sessions · N` with each card's title, state, folder, id and why; the chime plays. During
  a request the running one reads "still running" and the list says it is the answer before it. With the box empty the
  newest request comes back WITHOUT focus (no `process up` after a park). *Check:* [LOG] `sidepanel ai-copy chars=N
  requests=2 listed=N refill=M`.
- **E11 AI off while a request runs** (2026-11-19, NOT BUILT; SIDE_PANEL.md §2h *The AI toggle's signals*) → the cards come
  back and the toggle signals: blue letters, a light orbiting its outline (`am.side.ai` ItemStatus "request running"). AI on
  again → the toggle is accent-filled and still, the strip moves.
- **E12 The answer lands while every AI view is off** → the toggle's outline blinks green (red for a failure) in step with an
  unread tab's ring (ItemStatus "answer waiting" / "failure waiting"), in every window and on a Sessions page's toggle; AI on
  in any of them stops every blink at once; a new request or ⊘ also ends it. *Check:* [LOG] `[ai-search] the request was
  answered while no AI view showed the conversation …`, then `[ai-search] the waiting answer was seen …`.
- **E13 The answer lands while an AI view is on screen** (any window's side panel, expanded, or a Sessions page with its AI
  search) → no toggle blinks anywhere. A collapse stops this panel's signal; an expand brings back a blink that still waits.

---

### SP-10 · The header's ⋯ menu

> **Since** after 0.8.x (2026-11-03: dev 0.0.1.42, production 0.8.0.9; the mirrored line and the dock item's place
> 2026-11-04, NOT BUILT; the pictures, the strip of buttons and what ‹ › go to 2026-12-25, NOT BUILT) · **P1** · **Needs** F-S2 ·
> **Spec** SIDE_PANEL.md §2i, §2w

**Promise.** The header line is **+**, **Sum** and **⋯**, mirrored with the dock so ⋯ is always at the window's edge:
`⋯ Sum +` from the left edge docked left, `+ Sum ⋯` against the right edge docked right. The ⋯ menu hangs from ⋯'s outer
edge and holds what the other five buttons did, in the user's order — Scroll to the selected tab (⌖, a check) · Card
scope ▸ · Card order ▸ · a separator · Dock on the right / left (⇄) · Collapse the side panel — each with its symbol left
of its text and the current state in its text or its check; each item does exactly what its button did.

**Phases**
1. **The line.** *Expect:* docked left (the default) `⋯ Sum +` from the window's left edge, whole on a narrow panel; ⋯ is
   named "More options" (`am.side.more`); its tip opens after 3 s. On a 2026-12-25 build (NOT BUILT) the line is eight pictures:
   `⋯ · Sum · Closed · Search · funnel · +`, and `‹ ›` at the terminal's end (SP-25).
2. **The menu.** *Do:* click ⋯. *Expect:* below the button, its left edge on ⋯'s, inside the panel: `Scroll to the
   selected tab` (checked: ⌖ is on by default) · `Card scope: LOCAL ›` · `Card order: MOST RECENT ›` (the default; the
   order settings.json's `boardSort` stores, when it stores one) · a separator · (2026-12-25, NOT BUILT) the strip `Buttons on
   this line, in every window` · `‹ › go to: the tab you were at ›` · a separator (SP-25) · `Dock
   on the right` · `Collapse the side panel` · (2026-11-20, NOT BUILT) a separator · (2026-12-04, NOT BUILT) `Keep awake` ·
   (2026-11-24, NOT BUILT) `Sessions…` (SP-20) · `Settings` (SP-19). *Do:* Esc.
   *Expect:* the menu closes and nothing changed (no keystroke reached the terminal).
3. **Card scope.** *Do:* ⋯ ▸ Card scope ▸ GLOBAL. *Expect:* the count line `… across all windows`; the next open reads
   `Card scope: GLOBAL` with GLOBAL checked. LOCAL again restores the count line.
4. **Card order.** *Do:* ⋯ ▸ Card order ▸ NEWEST, then OLDEST. *Expect:* the cards re-sort at once (t2 above t1, then t1
   above t2), the Triage Board follows, settings.json `boardSort` reads `newest`, then `oldest`; the next open reads
   `Card order: OLDEST` with OLDEST checked; each entry's tip says what it sorts by.
5. **Scroll to the selected tab.** *Do:* pick it twice. *Expect:* settings.json `sidePanelTabCardInView` off, then on (until
   2026-12-26 the key was `sidePanelScrollToSelectedTab`); the next open shows the check that matches (every open window follows — SP-03).
6. **Dock.** *Do:* ⋯ ▸ Dock on the right. *Expect:* the panel moves right and the line reads `+ Sum ⋯` against the
   window's right edge (on a 2026-12-25 build the six tools mirrored, `‹ ›` at the line's left end); the next open hangs from ⋯'s
   right edge, reads `Dock on the left`, and the collapse symbol is `»`. *Do:* Dock on the left. *Expect:* back, the line `⋯ Sum +` again.
7. **Collapse.** *Do:* ⋯ ▸ Collapse the side panel. *Expect:* the 20 px strip (on a 2026-11-20 build, the leather card);
   its chevron (the card) restores the panel.

**Edge cases**
- **E1 Another window changes a setting while this menu is open** (the order, ⌖, the dock) → the pick acts on what the menu
  showed: a dock or ⌖ item that no longer matches the state does nothing (never flips it back), an order or scope already
  set does nothing; the next open shows the new state.
- **E2 The + launcher card is open** → the press on ⋯ closes it (an outside press), then the menu opens.
- **E3 A card peek** → opening and closing the menu keeps the peeked card selected (the menu's focus hand-back is no touch
  of the terminal, SP-02 phase 8).
- **E4 Docked right** → the menu still opens inside the panel (right edges aligned with ⋯; docked left the left edges).
- **E5 Another window moves the dock** (a settings broadcast) → this window's panel moves and its line mirrors with it.

---

### SP-11 · Pin to Top

> **Since** 2026-11-06 (NOT BUILT) · **P1** · **Needs** F-S2 (+ F-W2 for E3) · **Spec** SIDE_PANEL.md §2j

**Promise.** A card's right-click menu pins it, right under Jump to Tab — the only way in or out. A pinned card goes to
the top of the list, the newest pin on top, and wears a pushpin at its title band's right end (right of any tag
ribbons); **Pin to Top** on a pinned card brings it back to the top; **Unpin** lets it drop back into the chosen order.
Nothing else about the session changes: it is not Telegram's never-idle `/pin`.

**Phases**
1. **The items.** *Do:* right-click B's card. *Expect:* `Pin to Top` (`am.side.pin`) right under `Jump to Tab`, no
   `Unpin`; the Triage Board card's and the tree row's menus have neither.
2. **Pin.** *Do:* Pin to Top on the card that is LOWER in the list. *Expect:* it moves to the top; its band shows the
   pushpin; its title's item status reads `… pinned to the top …`; sessions.json has its `sidePanelPinnedAtUnixMs`; its
   state is unchanged (Waiting stays Waiting, and an Idle card stays Idle).
3. **The newest on top.** *Do:* pin the other card. *Expect:* it is above the first; the first keeps its pushpin.
4. **Pin again.** *Do:* right-click the lower pinned card. *Expect:* `Pin to Top` and `Unpin` (`am.side.unpin`). *Do:* Pin
   to Top. *Expect:* it is the top card again.
5. **Unpin.** *Do:* Unpin the top card. *Expect:* its pushpin is gone and it is back in the order below the other pin;
   the list did not scroll; sessions.json has no stamp for it.
6. **The pushpin is no button.** *Do:* click a pinned card's pushpin. *Expect:* the card is selected (a peek), nothing is
   pinned or unpinned; the card's tooltip names the pin.
7. **Restart.** *Do:* close and reopen the window (or the app). *Expect:* the pinned card is still on top, with its
   pushpin.

**Edge cases**
- **E1 A long list scrolled down** → Pin to Top on a far card scrolls the list to the top, where the card now is — with ⌖
  on and with ⌖ off.
- **E2 A pinned card with tags** → the ribbons stay in the top-right corner, the pushpin right of them; untagging keeps
  the pushpin, unpinning keeps the ribbons; the band is no taller than an unpinned card's.
- **E3 Another window's GLOBAL list** → it re-sorts within ~2.5 s (its registry drain, or the periodic tick); its card
  shows the pushpin.
- **E4 `/clear` in a pinned tab** → the new conversation's card is pinned at the same place; the old conversation,
  resumed later from the Sessions page, is not.
- **E5 Telegram `/pin`** (MESSAGING.md §5.3) → the card neither moves nor shows a pushpin; a card pin never holds a
  session in Waiting for you.
- **E6 The AI view** → a result card of a pinned open session shows the pushpin; Pin to Top from a result card shows it at
  once, and AI off shows the card at the top of the list.

---

### SP-12 · A card's Open New Session Here and Fork session open next to its tab

> **Since** 2026-11-07 (NOT BUILT) · **P1** · **Needs** F-S2 (+ F-W2 for E1) · **Spec** SIDE_PANEL.md §2k

**Promise.** A card menu's **Open New Session Here…** and **Fork session…** open the new tab right AFTER the card's own tab,
in the window that hosts that tab when their dialog is answered — the WT tab menu's "Here" placement — never at the end of the strip, and never in another
window. What opens is what the items always opened (the card's folder, the picked model, a Codex card's codex, a fork's
question when its source is mid-turn). (Each opened a submenu of models until 2026-12-25; the test does either.)

**Phases**
1. **Open New Session Here.** *Do:* with t1's tab left of t2's, right-click t1's card ▸ Open New Session Here…, Enter.
   *Expect:* a new session's tab right after t1's and before t2's, selected; t2 keeps its place.
2. **Fork session.** *Do:* right-click t1's card ▸ Fork session…, Enter (Fork). *Expect:*
   `t1 (fork)` right after t1's tab — before the tab phase 1 opened.
3. **On the Agent Manager page.** *Do:* Home, then a card's Fork session…, Enter. *Expect:* the page stays; the fork is
   selected on it; its tab sits right after the card's tab.

**Edge cases**
- **E1 Another window's session** (the card list on GLOBAL in window A, the card's tab in window B) → the dialog opens in
  window A; once answered, window B comes to the front with the new tab right after the card's tab; window A's strip is
  unchanged.
- **E2 A Codex card** → Open New Codex Session Here and Fork session open next to its tab too.
- **E3 The board card and the tree row** → their Open New Session Here / Fork session still open at the end of the strip of
  the window they were used in.

---

### SP-13 · The filters: the funnel, By Folder and the chips row

> **Since** 2026-11-08 (NOT BUILT) · **P1** · **Needs** F-S2 (two sessions in two folders) · **Spec** SIDE_PANEL.md §2l

**Promise.** The header's funnel opens a panel that looks like a menu and STAYS OPEN while you pick: By Folder… (the `+`
card's own folder picker, with Filter in Launch's place), By State, By Tag, Active within, four flags, Clear all filters. The
cards re-filter at every pick; a row under the filter box — shown only while something narrows the list — says what does,
one chip per filter with ✕, and Clear. Different filters narrow together; picks inside one add up. The window keeps its
filters across a restart; a new window starts unfiltered. With no filter there is no count line on the screen.

**Phases**
1. **No filter, no row.** *Expect:* the header line `⋯ Sum ⏷ +` (docked left; `am.side.launch` innermost, `am.side.funnel`
   beside it — the swap of 2026-11-10; `⋯ Sum + ⏷` on a build before it), the `+` and funnel buttons one size; no chips row
   (`am.side.filterRow.count` absent from the tree — on a build of 2026-11-26 or later it is the STATS LINE's count, always
   there, reading "2 sessions": SP-21; read `filter_chips()` empty instead); the count words read from the filter box's
   ItemStatus (`count_line`) — "2 sessions in this window".
2. **The panel stays open.** *Do:* click the funnel; expand By State; check Running, then Waiting for you. *Expect:* the
   panel (its rows, `am.side.filter.*`) is still open after each click; each row's ItemStatus reads "checked"; the cards list only
   those states; the funnel's ItemStatus "1 filter on"; the chips row shows "N of 2" and one chip "Running or Waiting for
   you" (`am.side.chip.state`).
3. **Close.** *Do:* Escape. *Expect:* the panel closes on the key's release; no ESC reached the terminal (a running claude
   keeps running); the chips stay.
4. **By Folder.** *Do:* funnel ▸ By Folder…. *Expect:* the folder card (`am.side.folderCard.box`) opens where the panel was, its
   box empty and focused, its list open with FOLDERS YOUR SESSIONS WORK IN first (both sessions' folders, "1 session" each).
   *Do:* click A's folder row, then Filter (`am.side.folderCard.filter`). *Expect:* the card closes; only A's card is
   listed (if A is in a listed state); a folder chip with the folder's leaf (`am.side.chip.folder.0`).
5. **Exactly.** *Do:* By Folder… again, type A's folder, uncheck Include subfolders, Enter. *Expect:* the folder chip reads
   "<leaf> (exactly)" (one chip, not two).
6. **The chips' ✕ and Clear.** *Do:* ✕ on the state chip. *Expect:* the state filter is gone, the folder one stays. *Do:*
   Clear (`am.side.filterRow.clear`). *Expect:* every filter gone, the row gone, the funnel unlit, every card back.
7. **Restart.** *Do:* set a filter, close and reopen the window. *Expect:* the same chips and cards; windows/<id>.json has
   `sidePanelFilters`; a NEW window starts unfiltered.

**Edge cases**
- **E1 Typed text** → typing in the filter box alone shows the row with a “text” chip; its ✕ empties the box.
- **E2 A click outside** → a click on a card closes the panel AND selects the card in one click (no light dismiss).
- **E3 AI mode** → AI on: the chips row hides and the count line shows the AI words; AI off: the chips come back.
- **E4 Unread** → with Unread checked, a session that turns unread appears without a registry change (the census hop).
- **E5 Dock right** → the line reads `+ ⏷ Sum ⋯` (`⏷ + Sum ⋯` before the swap of 2026-11-10); the panel opens at the
  click toward the window's center.

### SP-14 · By Folder's hover submenu: the folders picked, each a toggle

> **Since** 2026-11-10 (NOT BUILT) · **P1** · **Needs** F-S2 (two sessions in two folders A and B), two windows for phase 6 ·
> **Spec** SIDE_PANEL.md §2l *The By Folder submenu*

**Promise.** By Folder… stays exactly as it was when CLICKED (the `+` card's folder picker). RESTING the pointer on it (the
system's menu delay), or pressing → on it, opens a submenu beside the panel: **Pick…** (the same picker), a separator, then
one line per folder picked before — the last pick on top. A ✓ marks a folder that filters THIS window now; a click on a line
turns its folder on or off, the submenu stays open and its lines keep their place; a repick moves the folder to the top at
the next open. The list is one for the app (every window shows the same folders), kept across restarts in the profile's
`filter-folders.json`; each window's ✓ marks are its own.

**Phases**
1. **Empty at first.** *Do:* on a fresh profile, open the funnel's panel, rest the pointer on By Folder…. *Expect:* after
   about the menu delay (400 ms by default) the submenu opens beside the panel's right edge (left edge near the window's
   right side), Pick… (`am.side.filter.folderMenu.pick`) level with By Folder…, then "No folder picked yet — Pick… adds one
   here."; no `filter-folders.json` was written by the open.
2. **A click still picks.** *Do:* click By Folder… itself. *Expect:* the panel and the submenu close, the folder card opens
   (SP-13 phase 4 unchanged). *Do:* pick A's folder. *Expect:* `filter-folders.json` lists A.
3. **The line toggles.** *Do:* reopen the panel, rest on By Folder…. *Expect:* one line, A's leaf in bold and its path dim,
   ✓ (`am.side.filter.folderMenu.folder.0`, ItemStatus "checked"), its count. *Do:* click it. *Expect:* the ✓ goes, the
   folder chip goes, every card is back, the submenu is still open and the line still there. *Do:* click it again.
   *Expect:* ✓ and the chip are back.
4. **Repick moves to top.** *Do:* Pick… → B's folder (unchecked Include subfolders). *Expect:* at the next open: B "(exactly)"
   first, A second, both ✓.
5. **Hover rules.** *Do:* with the submenu open, rest on By State. *Expect:* the submenu closes after the delay. *Do:* move
   from By Folder… diagonally into the submenu across By State. *Expect:* it stays open.
6. **One list, own checks.** *Do:* in a second window, open its panel and rest on By Folder…. *Expect:* the same lines in
   the same order, none checked (that window filters nothing); a click there filters THAT window only.
7. **Keyboard.** *Do:* focus By Folder… (the panel's first row), press →. *Expect:* the submenu opens with Pick… focused;
   ↓ walks the lines, Enter toggles one (the submenu stays); ← (or Escape, on its release) closes it and the keyboard is back
   on By Folder…; another Escape closes the panel. No ESC reaches the terminal.
8. **Restart.** *Do:* restart the app. *Expect:* the submenu lists the same folders in the same order.

**Edge cases**
- **E1 An older filter** → a window whose record filters by a folder the history lacks (saved before the submenu existed)
  lists it on top, checked, and from then on it stays listed when turned off.
- **E2 The cap** → after eleven different picks the oldest folder is gone from the list (ten kept).
- **E3 Touch** → a finger never opens the submenu by itself (no hover); a tap on By Folder… opens the folder card.
- **E4 A narrow window** → the submenu opens on the side with room, or clamped inside the window when neither side holds it.

### SP-15 · Pause filter, Resume filter and a chip's click

> **Since** 2026-11-12 (NOT BUILT) · **P1** · **Needs** F-S2 (two sessions in two folders A and B, in different states) ·
> **Spec** SIDE_PANEL.md §2l *Pause filter, Resume filter and a chip's click*

**Promise.** A filter can be switched OFF without being dropped. A click on a chip switches that one filter off and on
again (its ✕ still drops it). **Pause filter**, right before Clear, switches the whole row off — every chip, the typed text
too — and the list shows every session; **Resume filter** brings back exactly the chips that applied before. Whatever is
off keeps its chip, dimmed. A pick that adds a filter, and typing in the filter box, resume a paused row; removing a pick
does not. The window keeps a paused row and a switched-off chip across a restart.

**Phases**
1. **The link.** *Do:* funnel ▸ By State ▸ Running (the state of A alone). *Expect:* the chips row ends in a link named
   "Pause filter" (`am.side.filterRow.pause`, ItemStatus empty) and Clear; only A's card is listed.
2. **Pause.** *Do:* click Pause filter. *Expect:* both cards listed; the count reads "2 of 2" and the filter box's count
   words "2 sessions in this window"; the link is named "Resume filter" (ItemStatus "paused"); the state chip's body
   (`am.side.chip.state.toggle`) has ItemStatus "paused"; the funnel is unlit, its ItemStatus "1 filter paused".
3. **Resume.** *Do:* click Resume filter. *Expect:* only A's card again; the link "Pause filter"; the funnel lit, "1 filter on".
4. **A chip's click.** *Do:* add By Folder = A's folder (two chips); click the state chip's body. *Expect:* that chip
   reads "paused", the folder chip does not; the list is A's folder's sessions in any state; the funnel "1 filter on, 1
   paused". *Do:* click the body again. *Expect:* both chips apply.
5. **Resume restores.** *Do:* switch the state chip off, click Pause filter, then Resume filter. *Expect:* the folder
   chip applies and the state chip is still "paused" — the row as it was before the pause.
6. **This one alone.** *Do:* Pause filter, then click the state chip's body. *Expect:* the state chip applies, the
   folder chip is "paused", the link reads "Pause filter".
7. **A pick resumes.** *Do:* Pause filter; funnel ▸ By State ▸ check a second state. *Expect:* the panel stays open, the
   row resumes: no chip "paused", the list filtered. *Do:* Pause filter; uncheck that state. *Expect:* still paused.
   *Do:* ✕ on the folder chip. *Expect:* the chip is gone, the row still paused.
8. **Typing.** *Do:* with the row paused, type a word in the filter box. *Expect:* the row resumes and the text chip
   applies. *Do:* Pause filter. *Expect:* the text chip (`am.side.chip.text.toggle`) "paused", every card listed, the box
   still holding the word.
9. **Restart.** *Do:* leave one chip switched off and the row paused; close and reopen the window. *Expect:* the same
   chips, the row paused; after Resume filter the same chip is still off. `windows/<id>.json`'s `sidePanelFilters` has
   `"paused": true` and `"off"`.

**Edge cases**
- **E1 Every chip off by hand** → the link reads "Resume filter"; its click switches every chip on.
- **E2 A double-click** → a double-click on Pause filter pauses once (the second click is ignored: `[nav] sidepanel filter
  toggle click ignored`); a double-click on a chip's body switches it once; neither ever drops a filter through a ✕ or Clear.
- **E3 Only typed text** → the row shows the text chip, Pause filter and Clear; paused, emptying the box removes the row,
  and the next text typed filters at once (no pause left behind).
- **E4 The counts** → with the row paused, the panel's row counts still say what a pick would list (a pick resumes).
- **E5 Clear** → drops every filter, every switch and the pause; the row is gone.
- **E6 A folder picked again** → a dimmed folder picked again in the folder card comes back on (and resumes a paused
  row). The submenu's ✓ marks a folder that is PICKED, on or off: a click on it drops the folder. The pick history never
  lists a folder as off.

---

### SP-16 · The collapsed leather card hides itself

> **Since** 2026-11-12 as a strip (in dev 0.0.1.45 and production 0.8.0.16); the leather card 2026-11-20 (NOT BUILT) ·
> **P1** · **Needs** F-S (one session, its terminal on screen), the panel docked left · **Spec** SIDE_PANEL.md §2m, §2q,
> §2t (the reach after 5 days of use without opening, 2026-11-27, NOT BUILT: E9)

**Promise.** A collapsed panel leaves the terminal the whole width. Its way back is a stitched leather card, 12 × 40
DIPs, on the docked edge 80 DIPs below the terminal's top, the whole card the button. It floats over the terminal's
edge and hides itself: it shows for a moment after the collapse, then only while the pointer is within 25 DIPs of it
horizontally (37 DIPs from the edge), at any height. Showing and hiding it never changes the terminal's size. A press
near the edge that is not on the card goes to the terminal and sends the card away until the pointer has left and come
back. The card's ItemStatus reads `hidden` while it is hidden, nothing while it shows. (On a build from 2026-11-12 to
2026-11-19 it is the 20 DIP full-height strip with its chevron, the reach 40 DIPs.)

**Phases**
1. **Collapse.** *Do:* ⋯ ▸ Collapse the side panel; move the pointer to the middle of the terminal. *Expect:* the card
   shows over the terminal's edge for about 1.5 s, then fades out (ItemStatus `hidden`); the terminal's rectangle starts
   at the content's left edge and is as wide as the content; `am.side.expand` is still in the tree with its rectangle,
   three and a third times as tall as it is wide (12 × 40 DIPs), its top 80 DIPs (twice its height) below the content's.
2. **Approach.** *Do:* move the pointer to 200 px from the edge, then to 30 px from it, at the terminal's middle height
   (well below the card). *Expect:* hidden at 200 px; at 30 px the card shows (ItemStatus empty) and stays while the
   pointer rests; the terminal's rectangle is unchanged.
3. **Away.** *Do:* move back to 200 px. *Expect:* the card hides.
4. **A press beside the card.** *Do:* approach again; click the terminal 10 px from the edge at its middle height.
   *Expect:* the card hides at once and the click lands in the terminal; moving the pointer along the edge shows
   nothing; after the pointer went 200 px away and returned, the card shows again.
5. **Out through the edge.** *Do:* with the card showing, move the pointer out of the window past the docked edge.
   *Expect:* the card hides within about a third of a second (the app's watch; no pointer event tells the content).
6. **Expand.** *Do:* click the card. *Expect:* the panel is back at its width, the terminal narrower again; no
   `[exc] sidepanel strip` or `[exc] sidepanel card` line in hooks.log.

**Edge cases**
- **E1 A drag passing by** → a text selection dragged from the middle of the terminal to its first column shows no
  card, during the drag or after the release, until the pointer has left the edge and come back.
- **E2 Click during the linger** → a click into the terminal right after the collapse hides the card at once.
- **E3 Docked right** → the same at the right edge, the card square on the right and its chevron pointing left; a press
  beside it reaches the scroll bar.
- **E4 The Agent Manager page** → with the page showing and the panel collapsed, the card floats over the page's edge
  the same way.
- **E5 A window that opens collapsed** → no card (and no linger) until the pointer comes near.
- **E6 A finger** → a tap near the edge shows the card; a tap beside it hides it; a tap on it expands.
- **E7 A dock flip from another window** → a collapsed window's card moves to the other edge, hidden.
- **E8 The leather** → Settings ▸ Tabs & Overlay ▸ SIDE PANEL ▸ Collapsed card: the preview beside the box follows each
  pick at once; Charcoal & Silver + Save turns every window's card charcoal with silver thread on three sides, and back.
- **E9 More than 5 days of use without opening** (§2t) → with the app closed, give the window's `windows/<id>.json`
  `"sidePanelCardDaysUnopened": 6` and `"sidePanelCardLastDay": "<yesterday>"`, start it, collapse nothing (it opens
  collapsed): the first move over the terminal logs `[sidepanel] card reach: <today>, 7 days of use without opening the
  panel (window …) -> only near the card`; 30 px from the edge at the terminal's middle height shows NOTHING; 20 px from
  the edge at the card's height (100 DIPs down) shows the card; 30 px from the edge at its height is away (15 DIPs from
  the card is 27 from the edge); a click on the card expands the panel and logs the count starting over; ⋯ ▸ Collapse:
  phase 2's approach far below the card shows it again. A second window keeps its own count throughout.

### SP-17 · The card's Filter menu: this card's folder, state, tags, branch and fork family

> **Since** 2026-11-12 (NOT BUILT); **a pick ADDS since 2026-11-28 (NOT BUILT)** · **P1** · **Needs** F-S2 (two sessions in
> two folders A and B, in different states; one of them tagged), a third session forked from one of them for phase 6 ·
> **Spec** SIDE_PANEL.md §2l *The card's Filter menu* and *A pick adds to the filter*

**Promise.** A right-click on a side panel card offers **Filter ›** under Tags: the card's own folder and the folders
above it, its state, each of its tags (or Untagged), its git branch and its fork family, then Pause filter / Resume
filter and Clear all filters while a filter is set. A pick ADDS to the filter (the user's request of 2026-11-28; it
started the filter over before): every other chip and the typed text stay; a second pick of one kind widens that kind
(OR), a pick of another kind narrows the list with the rest (AND). A line whose pick is in effect shows ✓, and a click
on it takes that one pick out. Branch and fork family are filters of their own, one chip each naming every value.

**Phases**
1. **Where it is.** *Do:* right-click A's card. *Expect:* a "Filter" line (`am.side.cardFilter`) right under Tags; its
   submenu holds Folder ›, "State: `<A's state>`" (`am.side.cardFilter.state`), a line per tag of A
   (`am.side.cardFilter.tag.<folded name>`) or Untagged, "Fork family" (`am.side.cardFilter.family`), and — when A's
   folder is a git checkout — "Branch: `<name>`" (`am.side.cardFilter.branch`). No Pause filter and no Clear all filters
   while nothing filters. The board card's and the tree row's menus have no Filter line.
2. **A pick.** *Do:* Filter › State. *Expect:* the menu closes; the chips row shows one chip, A's state
   (`am.side.chip.state`); only the sessions in that state are listed; `[nav] sidepanel filter card menu: add state ->
   1 filter on`.
3. **A pick adds.** *Do:* type a word in the filter box; add a flag in the funnel; right-click A's card ▸ Filter ›
   Folder › the first line (`am.side.cardFilter.folder.0`). *Expect:* A's folder chip JOINS the row: the state chip, the
   flag chip and the typed text (its chip and the box's words) stay; the list is narrowed by all of them;
   `... card menu: add folder (with subfolders) -> 3 filters on`. *Do:* right-click B's card (another state) ▸ Filter ›
   State. *Expect:* the state chip reads "`<A's state>` or `<B's state>`" (one chip, OR).
4. **The folder's levels.** *Do:* open Folder › on A's card again. *Expect:* A's folder first (ItemStatus "checked", its
   words starting with ✓), then each folder above it with its path at the line's right end (a path past 32 characters
   is cut in the middle around "…"; the folder's name at the left is whole), no drive root, then "`<leaf>` (exactly)"
   (`am.side.cardFilter.folder.exact`). *Do:* pick a parent. *Expect:* a second folder chip, the parent's leaf (the two
   folders OR: every session under the parent is listed, as far as the other chips allow).
5. **✓ takes out.** *Do:* right-click A's card ▸ Filter › Folder › the checked line (A's own folder). *Expect:* that
   folder chip goes; the parent's chip, the states, the flag and the typed text stay; `... card menu: take out folder
   (with subfolders) -> 3 filters on`. *Do:* right-click A's card ▸ Filter › the checked State line. *Expect:* the state
   chip reads B's state alone.
6. **Fork family.** *Do:* Clear all filters; fork A (Fork session); right-click the fork's card ▸ Filter. *Expect:* "Fork
   family" with "2 sessions" at its right. *Do:* pick it. *Expect:* one chip "fork family: `<the fork's title>`"
   (`am.side.chip.family`); A and its fork are listed, B is not. *Do:* fork A again. *Expect:* the new fork's card joins
   the list by itself. *Do:* right-click A's card ▸ Filter. *Expect:* Fork family is checked (the filter is A's family
   too, whoever named it); a click on it takes the family out (no filter left). *Do:* fork B, then pick Fork family on
   A's fork and on B's fork. *Expect:* ONE chip naming both ("fork family: `<…>` or `<…>`"), both families listed.
7. **Branch.** *Do:* on a card whose folder is a git checkout, Filter › Branch. *Expect:* one chip with the ⎇ symbol and
   the branch's name (`am.side.chip.branch`); the sessions on that branch are listed. *Do:* Filter › Branch on a card of
   another branch. *Expect:* one chip "`<a>` or `<b>`"; the sessions on either branch are listed; its ✕ drops both.
8. **The two links.** *Do:* with a filter set, right-click a card ▸ Filter › Pause filter. *Expect:* the row is paused
   (SP-15 phase 2), and the line now reads Resume filter. *Do:* Filter › Clear all filters. *Expect:* no filter, the row
   gone.
9. **Restart.** *Do:* set Fork family; close and reopen the window. *Expect:* the family chip and the same cards (at the
   latest a few seconds after the start, once the session index is read); `windows/<id>.json`'s `sidePanelFilters` has
   `"forkFamilyOf"`. With two branches and two families set: `"branch"` / `"forkFamilyOf"` hold the first and
   `"branches"` / `"forkFamiliesOf"` the whole lists, and both chips come back with every value.
10. **Folder's own click** (2026-11-14, NOT BUILT). *Do:* with State set, right-click A's card ▸ Filter › click Folder
    at once (no rest). *Expect:* the menu closes; A's folder with its subfolders joins the State chip (the same pick as
    Folder › the first line); `[nav] sidepanel filter card menu: the Folder line's own click`, then `... add folder (with
    subfolders)`. *Do:* right-click again ▸ Filter. *Expect:* "✓ Folder" (`am.side.cardFilter.folder` ItemStatus
    "checked"), and in its submenu the first line checked too. *Do:* click Folder. *Expect:* the folder chip goes, the
    State chip stays.
11. **Folder still opens.** *Do:* rest the pointer on Folder. *Expect:* its submenu opens (nothing picked). *Do:* Enter
    or → on Folder. *Expect:* the submenu opens, nothing picked.

**Edge cases**
- **E1 A paused row** → a pick from the card's menu resumes the row (every chip that applied before the pause applies
  again, the pick with them); no line shows ✓ while the row is paused.
- **E2 A dimmed chip picked again** → a card pick of the thing a dimmed chip stands for switches that chip on (no ✓ was
  shown); `... switch on <kind>`; another dimmed chip stays dimmed.
- **E3 The folder history** → a folder picked from a card is on top of By Folder's submenu at its next open (SP-14).
- **E4 A card with no tag** → "Untagged" instead of the tag lines.
- **E5 After the forks' first turns** → the family still lists them (their link is in the session index, no longer on
  the registry), also after a restart.
- **E6 The two new chips** → a click on the branch or the family chip dims it (SP-15); its ✕ drops it.
- **E7 The AI view** → an AI search result card's menu has no Filter line.
- **E8 The pick that is already set, plus typed text** → with the state chip set and a word typed, Filter › State reads
  ✓ (the typed text no longer matters to the check); its click takes the state out and leaves the word in the box;
  hooks.log has the `take out state` line.
- **E9 A fork made by hand** → a fork started in a "+" tab (`claude --resume <id> --fork-session`) joins a listed
  family within five minutes (the index is asked that often), or at the next Fork family pick.
- **E10 A title with a line break** → the family chip shows the title on one line.
- **E11 A drag onto or off Folder** → a press on another line released on Folder, or a press on Folder released off
  it, picks nothing.
- **E12 A finger** → a tap on Folder opens its submenu (a finger cannot hover; the tap is its way to the other lines).
- **E13 The tab's menu** → the same lines under a tab's Tags (flows/23 TCM-10).

---

### SP-18 · A card's Rename opens a floating rename card

> **Since** 2026-11-18 (NOT BUILT) · **P1** · **Needs** F-S2 (+ F-W2 for E3, Telegram on for E4) · **Spec** SIDE_PANEL.md §2o

**Promise.** A side panel card's right-click ▸ **Rename** opens a small card floating right under the card, with the whole
title in a box, selected. Enter renames, Esc cancels — both on the key-UP, so claude gets neither key —, Shift+Enter starts
a new line, and a click outside the card (or a tab switch) renames. The rename is a regular rename: the tab title, every
window's cards and the Agent Manager page, and the Telegram topic follow. An untouched or emptied box renames nothing.
SP-K4 was the defect it replaces.

**Phases**
1. **It opens.** *Do:* right-click t1's card (not the focused tab's) ▸ Rename. *Expect:* the item reads "Rename" (no F2,
   `am.sessionmenu.rename`); a card under t1's card: "Rename · `<t1's title>`", the box (`am.side.rename.box`) holding the
   title, all of it selected, with the keyboard; the key hint; Cancel and a blue Rename; `[nav] sidepanel rename card open
   <t1 sid8>`. The Agent Manager page stays hidden.
2. **Enter renames.** *Do:* type `renamed by card`, Enter. *Expect:* the card closes; t1's card, t1's tab title and the tree /
   board (open Home to look) read `renamed by card` within a second; the terminal that had the keyboard has it again, and
   claude received no Enter (its box keeps any draft, no turn starts); `[nav] sidepanel rename card close (enter, renaming)`
   then `[nav] rename <sid8> -> "renamed by card"`; sessions.json holds the title.
3. **Esc cancels.** *Do:* Rename again, type `xyz`, Esc. *Expect:* the card closes, the title is unchanged; claude got no ESC
   (a running turn keeps running); `close (esc, dropped)`.
4. **A click outside renames.** *Do:* Rename, type `clicked away`, click into the terminal. *Expect:* the title is `clicked
   away`; the terminal has the keyboard (the click gave it); `close (click outside, renaming)`.
5. **A second line.** *Do:* Rename, End, Shift+Enter, type `second line`, Enter. *Expect:* a two-line title (the tab's two
   lines, the card's first line); Rename again shows both lines in the box. *Do:* Enter at once. *Expect:* `close (enter,
   unchanged: nothing renamed)`.
6. **Blank and untouched.** *Do:* Rename, empty the box (Ctrl+A, Delete), Enter. *Expect:* the title is unchanged; `blank:
   nothing renamed`. *Do:* Rename, click Cancel. *Expect:* `close (cancel, dropped)`.
7. **A tab switch.** *Do:* Rename, type `switched`, Ctrl+Tab. *Expect:* the card closes and the title is `switched`.

**Edge cases**
- **E1 The AI view** → an AI search result card of an OPEN session has Rename too, opening the same card under the result card;
  the result card shows the new title at once. A closed session's result card keeps its own menu (no Rename).
- **E2 Near the window's edges** → a card near the bottom or a right-docked panel near the right edge: the rename card is
  moved inside the window (it may cover its anchor).
- **E3 Another window's session** (the card list on GLOBAL) → the rename card opens in THIS window; the tab in the other
  window takes the new title within ~2.5 s (its registry observer).
- **E4 Telegram** → the session's topic is renamed by the bot's next topic sync (MESSAGING.md §21).
- **E5 The board and the tree** → their Rename still reads "Rename (F2)" and opens the tree's in-place editor.
- **E6 A second Rename** → Rename on another card while one is open renames the first (`another session's rename`), then opens
  the second.
- **E7 The panel collapsed** while the card is open (⋯ ▸ Collapse) → the click on ⋯ renames and closes it.

---

### SP-19 · ⋯ ▸ Settings opens the settings over the tab

> **Since** 2026-11-20 (in production 0.8.0.18, where it never opened over a tab — every click logged `[exc]
> ShowSettingsOverlayIn: … Element is already the child of another element.`; fixed 2026-11-26, NOT BUILT, when the `▾`
> menu's and the launcher footer's "Agentmaster settings" joined it: E7–E9) · **P1** · **Needs** F-S2 · **Spec**
> SIDE_PANEL.md §2i *Settings over the tab*

**Promise.** The ⋯ menu's last item, **Settings** (the Agent Manager's `⚙` glyph, after its own separator), opens
Agentmaster's settings card OVER the tab on screen: everything below the tab row dims, the tab stays selected, the Agent
Manager page never shows. The keyboard goes into the card, so nothing typed — an Esc above all — reaches the claude under
it; Save, Cancel or a click on the dim close it and give the keyboard back to the terminal. A tab switch takes the card off
the screen with its tab: it waits on the Agent Manager page, still open with its edits. On the page itself, the item is
the page's own `⚙`.

**Phases**
1. **The item.** *Do:* open ⋯. *Expect:* the last item, after a separator, is `Settings` (`am.side.settings`) with the cog
   icon left of it; its tip opens after 3 s.
2. **Over the tab.** *Do:* with t1 shown and its turn held running, ⋯ ▸ Settings. *Expect:* the card ("Agentmaster
   Settings") centered over a dimmed window — the terminal and the side panel; the tab row bright; t1 still selected, the
   title t1's, Home not lit; the keyboard on the card's `Sessions` top tab; `[nav] agentmaster-settings open over the tab
   (from the side panel)`.
3. **Nothing reaches claude.** *Do:* type `zz`, press Esc, Tab a few times. *Expect:* the held turn keeps running, Claude's
   box has no `zz`, the card stays open, the focus never leaves the card (Tab cycles inside it).
4. **Cancel.** *Do:* click Cancel (or the dim). *Expect:* the card is gone, t1 still on screen, the keyboard back in t1's
   terminal (a typed letter lands in Claude's box); `[focus] Agentmaster settings over the tab closed: the keyboard went back
   to the element it came from (…TermControl…)`; `[nav] agentmaster-settings closed over the tab (opened from the side
   panel)`.
5. **A tab switch parks it.** *Do:* ⋯ ▸ Settings, change a field (do not save), click t2's tab. *Expect:* the card goes,
   t2's terminal has the keyboard; `[nav] agentmaster-settings parked on the agent manager page, still open (tab switch)`.
   *Do:* Home. *Expect:* the card over the page, the change still in its field. *Do:* ⋯ ▸ Settings. *Expect:* nothing changes
   (one card, the change kept). *Do:* Cancel.

**Edge cases**
- **E1 Save** → the settings are saved and applied (as from the page), the card goes, the keyboard back in the terminal.
- **E2 What the card opens** → Commands ▸ a successor model's "Specify…" opens its prompt OVER the card, and its Esc / Cancel
  gives the keyboard back to the card; About ▸ Uninstall and the handover definitions' Reinstall show their confirms; the
  Tabs & Overlay opacity dots drag.
- **E3 The Sessions page over it** (the tab row's ▾ ▸ Sessions…) → the page opens over the card; closing it shows the card
  again, the keyboard in the card, not in the terminal.
- **E4 Reopened over another tab** → after phase 5's tab switch (before Home), ⋯ ▸ Settings on t2 brings the same card back
  over t2, the change still in it.
- **E5 On the Agent Manager page** → ⋯ ▸ Settings is the page's `⚙`: the card over the page only (the side panel stays
  bright and usable).
- **E6 No hooks.log `[exc]` line** for any of it — above all no `ShowSettingsOverlayIn: … Element is already the child of
  another element.` (0.8.0.18's failure: the layer's move asked the visual tree for its parent, which is null off the live
  tree).
- **E7 The tab row's ▾ ▸ Agentmaster settings** (`am.strip.menu.settings`, 2026-11-26) → the same card over t1, the tab still
  selected, Home not lit — never the Agent Manager page; `[nav] agentmaster-settings open over the tab (from the tab row
  menu)`; Cancel → the keyboard in t1's terminal (`[focus] … went back to the current tab`: the ▾ button it came from lies in
  the tab strip). On the Agent Manager page → the page's own `⚙`. With the card already over t1 → still one card.
- **E8 The launcher footer's Agentmaster settings** (the strip's `+`, `am.launcher.settings`) → the launcher card closes and the
  settings card opens over t1; `[nav] agentmaster-settings open over the tab (from the launcher)`; Cancel → t1's terminal.
- **E9 Over the Sessions browser** (▾ ▸ Sessions… on t1, then ▾ ▸ Agentmaster settings) → the browser closes (`[nav]
  sessions-page close (agentmaster-settings from the tab row menu)`) and the card shows over t1; Cancel → t1's terminal.

---

### SP-20 · ⋯ ▸ Sessions… opens the Sessions browser

> **Since** 2026-11-24 (NOT BUILT) · **P1** · **Needs** F-S2 · **Spec** SIDE_PANEL.md §2i *Sessions…*

**Promise.** Right above Settings, below the separator the two share, the ⋯ menu holds **Sessions…** — the tab row `▾`
menu's item, copied: the same words, the same clock icon (the icon font's History), the same tip sentence after the
panel's 3 s, the same action. It opens the Sessions browser over the whole window from wherever the window is: over a
tab, the tab stays selected under it (the Agent Manager page never shows); on the Agent Manager page, over the page, as
the page's own "Sessions" does. The keyboard goes into the page's search box; its Back returns to the tab you came from.

**Phases**
1. **The item.** *Do:* with t1 shown, open ⋯. *Expect:* the last two items, after a separator, are `Sessions…`
   (`am.side.sessions`) and `Settings`, each with its icon left of its text; the Sessions… tip ("Open the Sessions browser:
   every Claude Code session on disk, to resume or fork a closed one.") opens after 3 s. *Do:* Esc.
2. **Over the tab.** *Do:* ⋯ ▸ Sessions…. *Expect:* the Sessions browser over the window — the side panel and the
   terminal covered, the tab row still showing above it —, t1 and t2 among its rows; t1 still the selected tab, the window
   title t1's, Home not lit; the keyboard in its search box (a typed letter filters the rows); `[nav] sessions-page
   open-begin`, then `[nav] sessions-page shown` in hooks.log.
3. **Back.** *Do:* click `←  Back`. *Expect:* the page is gone and t1 is on screen, still the selected tab;
   `[nav] sessions-page close (back)`.

**Edge cases**
- **E1 On the Agent Manager page** → ⋯ ▸ Sessions… opens the page over the Agent Manager page, as its toolbar's "Sessions"
  does; Back returns to the Agent Manager page.
- **E2 The same page as the other ways in** → the tab row `▾` ▸ Sessions…, the + launcher's footer and the Agent Manager
  toolbar open the very same page (one per window, built at its first open).
- **E3 Not Sess** → the header's **Sess** toggle (§2r) still only lists the closed sessions below the cards; ⋯ ▸
  Sessions… never touches it.
- **E4 A tab switch while the page shows** (Ctrl+Tab) → the page goes with the switch (every tab switch collapses it,
  `_DismissAgentPageOverlays`); still logically open, it comes back the next time the Agent Manager page shows
  (`_RestoreAgentPageOverlays`) — the page's own rule, the same when it was opened from the `▾` menu.
- **E5 No hooks.log `[exc]` line** for any of it.

### SP-21 · The stats row: a circle per state, a click toggles the state filter

> **Since** 2026-11-26 (NOT BUILT) · **P1** · **Needs** F-S2 (two sessions in two folders A and B; one Running, one Waiting
> for you is best) · **Spec** SIDE_PANEL.md §2s

**Promise.** Under the filter box, in card mode, ALWAYS: a circle per state that has sessions — the tab's own state dot in
the state's color — with its count, the closed sessions' half-filled dot while Closed lists them, then "N sessions" (or "N of
M" while a filter is picked or text typed). A click on a state's circle picks or drops that state in the funnel's By State,
exactly as the funnel's row would: picked circles ringed, the others dimmed but still counted (a click adds them). The chips,
Pause filter and Clear sit on their own line below it, only while a filter is picked or text typed. The header's Sess
toggle reads **Closed**.

**Phases**
1. **No filter.** *Expect:* `stats_count()` reads "2 sessions"; `stats_circles()` holds one circle per state of the two
   sessions (e.g. `running` 1, `waiting` 1), status '' each; no chip (`filter_chips()` empty); the header's `am.side.sess`
   shows "Closed" (on a 2026-12-25 build a pile of closed cards; its name is "Closed sessions" on every build).
2. **Click a circle.** *Do:* click `stats_circle("running")`. *Expect:* only the Running card is listed; `stats_count()` "1 of
   2"; `running` ItemStatus "checked", `waiting` "not listed" with its count kept; the chips line shows the state chip
   (`am.side.chip.state`, "Running"); the funnel's ItemStatus "1 filter on"; `[nav] sidepanel filter stats state -> 1 filter
   on` in hooks.log.
3. **Add a state.** *Do:* wait past the double-click time, click `stats_circle("waiting")`. *Expect:* both cards listed, both
   circles "checked", the chip "Running or Waiting for you"; the funnel's By State rows checked alike.
4. **Pause.** *Do:* Pause filter. *Expect:* both circles "checked; paused", none "not listed"; every card listed; the count
   "2 of 2".
5. **Drop and clear.** *Do:* Clear. *Expect:* no ring, nothing dimmed, no chips line; the count "2 sessions".

**Edge cases**
- **E1 A picked state with no session** → it keeps its circle at 0 (still "checked"), so a click drops it.
- **E2 Closed** → with Closed on, a `closed` circle counts the closed sessions; a state pick hides every one of them and dims
  the circle, its count kept ("not listed"). Its clicks are SP-22's. (On a build before 2026-12-24 the circle is a text, no
  button, and leaves the row under a state pick.)
- **E3 AI mode** → AI on: the row hides (the AI view's count line); AI off: the stats line is back.
- **E4 A double-click on a circle** toggles once (the row's double-click guard).
- **E5 The narrowest panel** → the header line `⋯ Sum Closed ⏷ +` is whole at the panel's 192 DIP floor (on a 2026-12-25 build the
  floor follows the line, 237 DIPs with its eight buttons: SP-25 E1).
- **E6 No hooks.log `[exc]` line** for any of it.

---

### SP-22 · Closed tabs: By State's seventh row lists only the closed sessions, or leaves them out

> **Since** 2026-12-24 (NOT BUILT) · **P1** · **Needs** F-S2 (two open sessions) and at least one closed session with a
> transcript · **Spec** SIDE_PANEL.md §2l *Closed tabs*, §2r, §2s

**Promise.** The funnel's By State ends in a row **Closed tabs** (the tab's half-filled dot): ✓ lists only the closed sessions,
⊘ leaves them out, and it adds up with the states. The header's **Closed** toggle alone decides whether the list holds closed
sessions at all: the filter narrows what is there and never moves the toggle. The stats line's closed circle is the same row.

**Phases**
1. **The row.** *Do:* Closed on (`am.side.sess`); wait for the divider "CLOSED · N"; funnel ▸ By State. *Expect:*
   `am.side.filter.state.closed` ("Closed tabs") is the section's last row and its count is N.
2. **Only closed.** *Do:* click it. *Expect:* the panel stays open, the row's ItemStatus "checked"; both open cards go and the
   list starts with the divider; `stats_count()` "N of N+2"; one chip "Closed" (`am.side.chip.state`); the closed circle
   "checked", the open states' circles "not listed" with their counts; `am.side.sess` still "on".
3. **It adds up.** *Do:* click the row of the state one open session is in. *Expect:* that card above the divider again, the
   closed ones still below it, the chip "<State> or Closed".
4. **Left out.** *Do:* click Closed tabs' ⊘ (`am.side.filter.state.closed.not`), then drop the state. *Expect:* the open cards
   alone, no divider; the chip's words "not Closed" (`am.side.chip.notState`); the closed circle "left out", its count N kept.
5. **The circle.** *Do:* Clear; past the double-click time click `stats_circle("closed")`, then again. *Expect:* as phase 2, then
   everything back. *Do:* right-click it. *Expect:* as phase 4; no menu opens.
6. **The toggle decides.** *Do:* Clear, pick Closed tabs, click `am.side.sess` off. *Expect:* no card; the list's last line reads
   "No closed tabs: Closed is off in the header" (`am.side.history.footer`); the row and the circle count 0, the circle still
   there. *Do:* `am.side.sess` on. *Expect:* the line goes, the closed sessions come; the pick never moved.
7. **Restart.** *Do:* with Closed tabs picked, close and reopen the window. *Expect:* the pick is back; `windows/<id>.json` has
   `"closed": true` in `sidePanelFilters` and no `"states"`.

**Edge cases**
- **E1 A deep scroll survives** → scroll until several ranges are loaded, pick Running on the stats line, drop it: the closed rows
  are back in the same update, as many as were loaded; hooks.log gains no `history query` line for the two clicks.
- **E2 By Folder with Closed tabs picked** → the folder card's list and the submenu's lines count the closed sessions; a pick
  lists that many.
- **E3 A paused row** → a click on Closed tabs resumes it, like any pick.
- **E4 No hooks.log `[exc]` line** for any of it.

---

### SP-23 · The Search button leaves only the cards, and the filters keep filtering

> **Since** 2026-12-25 (NOT BUILT) · **P1** · **Needs** F-S2 · **Spec** SIDE_PANEL.md §2w *The Search button*

**Promise.** A magnifier beside the funnel takes away the filter box, the stats line and the chips, so only the cards remain
under the header's buttons; the next click brings them back. The list does not change: the typed text and the picked filters keep
narrowing it, and a blue dot on the magnifier says so. The funnel works while the box is hidden. Each window remembers it, and a
new window starts like the last change.

**Phases**
1. **Type.** *Do:* type `t1` in the filter box. *Expect:* t1's card alone; the chips line shows the text; the magnifier
   (`am.side.search`, "Search box") is lit, ItemStatus `shown`.
2. **Hide.** *Do:* click the magnifier. *Expect:* the box, the counts and the chips go, and t1's card, still alone, starts right
   under the buttons; the magnifier is no longer lit and wears the blue dot, ItemStatus `hidden; still filtering`; the keyboard is
   in the terminal; `[nav] sidepanel search box -> hidden` in hooks.log, without the text.
3. **Saved.** *Expect:* settings.json `sidePanelSearchHidden` is true (the default for new windows), and so is this window's
   record after its autosave.
4. **Show.** *Do:* click it again. *Expect:* the box with `t1` in it and the caret there, the chips line, t1's card alone. *Do:*
   empty the box. *Expect:* both cards.
5. **Nothing to say.** *Do:* hide it again. *Expect:* both cards, no dot, ItemStatus `hidden`.
6. **The funnel under a hidden box.** *Do:* funnel ▸ By State ▸ the state of one card. *Expect:* that card alone, the funnel lit,
   the dot; the box stays hidden.
7. **Restart.** *Do:* with the box hidden and that filter picked, close and reopen the window. *Expect:* no box, the same card, the
   dot. (A typed text is never kept.)

**Edge cases**
- **E1 The AI view is on, with an unsent request** → hiding the box closes the view: the session cards, not filtered by the
  request. Showing it brings the view back with the request in the box, no caret in it, and no claude.exe started. Meanwhile
  `windows/<id>.json` still has `sidePanelAiMode` on.
- **E2 A paused filter row** (Pause filter), then hidden → no dot: nothing narrows the list.
- **E3 The magnifier taken off the line** (SP-25) while the box is hidden → the box stays hidden and no dot floats in its place;
  the strip brings the button back.
- **E4 The caret is in the box when it is hidden** → the terminal has the keyboard first: the next key goes to claude, never to a
  box nobody sees.
- **E5 No hooks.log `[exc]` line** for any of it.

---

### SP-24 · Closed steps through three views: open sessions, open and closed, only closed

> **Since** 2026-12-25 (NOT BUILT) · **P1** · **Needs** F-S2, one of its sessions with a transcript (closed here) · **Spec**
> SIDE_PANEL.md §2w *Closed's three views*, §2r

**Promise.** Each click on Closed, the pile of cards beside Sum, steps the list on: the open sessions; the open and the closed
ones; only the closed ones; the open ones again. The ✕ on the pile fills up with red as it does. Typed text and filters judge the
closed sessions in both views that list them. Each window remembers its view, and a new window starts like the last change.

**Phases**
1. **Open sessions.** *Do:* close t2. *Expect:* t1's card alone; `am.side.sess` ("Closed sessions") not lit, its ✕ grey,
   ItemStatus `off`.
2. **Open and closed.** *Do:* click Closed. *Expect:* lit, the ✕'s left half red, ItemStatus `on`; t1's card, then "CLOSED · N"
   and the dimmed closed cards, t2's among them.
3. **Only closed.** *Do:* click it. *Expect:* the ✕ all red, ItemStatus `only`; no open card, the list starting with the divider;
   the count "N sessions", of the circles the closed one alone, and the filter box's words "N sessions closed on this computer";
   `[nav] sidepanel sess -> only (Only closed sessions)`; settings.json `sidePanelHistory` AND `sidePanelHistoryOnly` true.
4. **Back.** *Do:* click it. *Expect:* `off`, the ✕ grey, t1's card alone.
5. **In words.** *Do:* rest the pointer on Closed in each view. *Expect:* its hover panel's first line (`am.side.sess.view`) says
   what the list holds and what the next click brings; the count and the scopes below it as before.
6. **A filter that contradicts it.** *Do:* in "only closed", funnel ▸ By State ▸ Running. *Expect:* no card, and the list's last
   line reads "No open tabs: Closed lists only closed ones" (`am.side.history.footer`). *Do:* Clear. *Expect:* the closed cards.
7. **Restart.** *Expect:* the window reopens in the view it was left in; a new window opens in the last one picked anywhere.

**Edge cases**
- **E1 A scrolled list** → a step to or from "only closed" starts the list at its top; the step from open to open and closed moves
  nothing on screen.
- **E2 Card scope LOCAL and GLOBAL** → "only closed" lists the same sessions in either: closed sessions belong to no window.
- **E3 A closed card's double-click in "only closed"** → the session opens in a new tab and its card leaves the list.
- **E4 A build from before the third view** on the same profile → it lists open and closed sessions, never an empty list.
- **E5 No hooks.log `[exc]` line** for any of it.

---

### SP-25 · The ⋯ menu shows or hides each header button, and ‹ › go back or to the tab beside

> **Since** 2026-12-25 (NOT BUILT) · **P1** · **Needs** F-S2 (F-W2 for phase 6) · **Spec** SIDE_PANEL.md §2w *The buttons you
> see*, TAB_TRAIL.md *What a click on ‹ › does*

**Promise.** The header line is eight pictures: ⋯, Sum, Closed, Search, the funnel and + from the window's edge in, and ‹ › by the
terminal. A strip in the ⋯ menu shows them side by side; a click takes one off the line or puts it back, in every window at once and
for good, and the menu stays open. Hiding a button turns nothing off. ‹ › do what the tab row's do: a click goes to the tab you were
at, or, set in the same menu, to the tab on the left or right.

**Phases**
1. **The line.** *Expect:* docked left, `⋯ · Sum · Closed · Search · funnel · +` from the window's edge and `‹ ›` at the terminal's
   end, each a picture, none a tab stop; each names itself in its tip after 3 s (Closed opens its hover panel instead).
2. **Two off.** *Do:* ⋯; in the strip under "Buttons on this line, in every window" click Sum, then Back. *Expect:* each cell goes
   dark, the menu stays open; the two arrows and Sum leave the line and the tools after Sum move up; settings.json
   `sidePanelHiddenButtons` is `trail sum`; the summary area stays under the cards. *Do:* Esc.
3. **Back on.** *Do:* the same two cells again. *Expect:* the whole line, everything where it was; `sidePanelHiddenButtons` empty.
4. **‹ goes back.** *Do:* show t2, then t1, each for more than a second; click ‹. *Expect:* t2.
5. **The tab beside.** *Do:* ⋯ ▸ `‹ › go to: the tab you were at` ▸ The tab on the left or right. *Expect:* settings.json
   `tabArrowsNeighbor` true. *Do:* click ‹. *Expect:* the tab to the left of the one on screen, whatever was visited. *Do:* select
   the last tab. *Expect:* › is dimmed (ItemStatus `no tab there`, or `nothing` when its list is empty too). *Do:* set it back to
   The tab you were at. *Expect:* `tabArrowsNeighbor` false.
6. **Every window.** *Do:* with two windows open, hide the funnel in one. *Expect:* it leaves the other's line at once, and a new
   window has none either.
7. **The keyboard.** *Do:* ⋯, ↓ to the strip, → →, Space. *Expect:* a white edge on the first cell, then on Closed's, which goes
   dark; the menu stays open; Esc closes it and nothing reached the terminal.

**Edge cases**
- **E1 The narrowest panel** → it stops at 237 DIPs with every button on the line, 193 without ‹ ›, never under 192; a button put back
  on a narrow panel widens it at once, and no button is ever cut.
- **E2 ⋯ itself** has no cell: with all six dark the line is ⋯ alone, and the strip brings the rest back.
- **E3 Closed hidden while closed sessions are listed** → they stay; the strip's cell shows the view's own ✕.
- **E4 Docked right** → the tools mirror, ‹ › stand at the panel's left end, Back still left of Forward.
- **E5 A right-click, or a press held half a second, on ‹ or ›** → that direction's list under that arrow; its "Tab history…" opens
  the whole list there.
- **E6 On the Agent Manager page, set to the tab beside** → › goes to the first tab, ‹ to the last.
- **E7 The cog's box** (Tabs & Overlay ▸ TAB STRIP ▸ "A click on the ‹ › arrows goes to", `am.settings.tabArrows`) and the ⋯ menu
  show the same choice, and the tab row's ‹ › follow it too; Alt+[ goes back along the trail in both settings.
- **E8 No hooks.log `[exc]` line** for any of it.

---

### SP-26 · By Queue: how many prompts wait and how the queue goes, on the card and in the filters

> **Since** 2026-12-25 (NOT BUILT) · **P1** · **Needs** F-S2 (two open sessions, A and B, nothing ever queued in either) ·
> **Spec** SIDE_PANEL.md §2l *By Queue*, DELIVERY.md §22

**Promise.** A card shows at the end of its folder line how many prompts wait in its session's Prompt Queue and whether they go by
themselves (`⏳ N`) or stand still until somebody acts (`⏸ N`), and that the last one did not arrive (`✕ failed`). The funnel's By Queue
section lists or leaves out sessions by those very facts; a ⏳ circle on the counts line and a line in the right-click menus do the same.

**Phases**
1. **Nothing queued.** *Expect:* no `am.side.queue.*` on either card, no `am.side.stats.queued`.
2. **On hold.** *Do:* A's runner Paused; queue two prompts in A. *Expect:* A's card shows `⏸ 2` ("Queue: 2 prompts wait, on hold") and
   is as tall as B's; `stats_circles()["queued"]` counts 1; resting on the mark says "On hold: the runner is Paused." over the two
   prompts, and the card's own tooltip stays closed.
3. **The funnel.** *Do:* funnel ▸ By Queue. *Expect:* Queued 1, 0 → 1, 2 → 1, On hold 1, Runner paused as many as are paused. *Do:*
   click Queued. *Expect:* only A listed; 1, 2 and 3 or more "checked", 0 not; one chip "queued" (`am.side.chip.queued`); the ⏳ circle
   "checked", no state circle ringed or dimmed. *Do:* click the row 2. *Expect:* Queued "partly checked", the chip "1 or 3 or more
   queued", no card.
4. **Two questions.** *Do:* Clear; pick 2, then On its way. *Expect:* no card (A is on hold); two chips. *Do:* pick On hold too.
   *Expect:* A; the chip "on hold or on its way".
5. **Left out.** *Do:* Clear; click On hold's ⊘. *Expect:* B alone; the chip's words "not on hold". *Do:* right-click the ⏳ circle past
   the double-click time. *Expect:* the chip "not queued" beside it, the circle "left out".
6. **On its way, then sent.** *Do:* Clear; start a long turn in A and set its runner to Auto. *Expect:* `⏳ 2` ("on its way"), the tip
   "On its way: after the running turn." *Do:* let both prompts go. *Expect:* `⏳ 1`, then no mark; All sent lists A and not B.
7. **Pause all.** *Do:* queue one more in A during a turn; Pause Prompt Queue Runner on the Agent Manager. *Expect:* `⏳ 1` turns into
   `⏸ 1` within a list update, with no change in the session; Resume turns it back.
8. **A failed prompt.** *Do:* make a delivery fail (PQR's lost send) with one more queued behind it. *Expect:* `✕ failed ⏸ 1`; Failed
   prompt lists A. *Do:* type a message into A's terminal. *Expect:* the failure is gone from the card and from the row.
9. **The menus.** *Do:* right-click A's card ▸ Filter, and A's tab ▸ Filter. *Expect:* "Queue: on hold" under State and "Not on hold"
   under Leave out, in both; none on B. A click adds the pick, a second click takes it out.
10. **Restart.** *Do:* with Queued and ⊘ Failed prompt picked, close and reopen the window. *Expect:* both chips are back;
    `windows/<id>.json` has `"queued"` and `"notQueue"` in `sidePanelFilters`; A's mark says on hold (its tab has not started).

**Edge cases**
- **E1 A narrow panel** → the folder's words end in "…"; the mark is whole.
- **E2 Sum off** → the mark's list opens beside no rich card; leaving the mark, the next hover of the card opens the rich card again.
- **E3 A press on the mark** → selects the card, like a press on the folder line.
- **E4 Closed on** → a closed session with a waiting prompt shows `⏸ N` ("its tab is closed") and is counted in the ⏳ circle; a state
  pick that hides the closed sessions takes them out of that count.
- **E5 A phone prompt** → passes a paused runner and Pause all: `⏳ 1`, never ⏸, while its session is at rest or running.
- **E6 A Codex session** → never in Runner paused.
- **E7 No hooks.log `[exc]` line** for any of it.

---

## Known defects (expected failures until fixed)

### SP-K1 · In the + card, Launch needs a second click while its presets menu is open — FIXED in code 2026-10-23 (NOT BUILT into a release)
> **P1** · Found by the e2e suite on 2026-10-23 against 0.8.0 (its known-defect test, replaced by
> `e2e/suites/test_side_panel.py::test_plus_card_launch_takes_one_click_with_its_menu_open`, SP-05 phase 5; since the
> launcher panel of 2026-11-14 the card's Launch has NO hover menu, and that test became
> `test_plus_card_launch_has_no_hover_menu_and_takes_one_click` — the fix still serves the Agent Manager row's Launch).
> **The fix** (`AgentLaunchBar`, the bar both hosts share): the press that closes the menu is also recognized from the
> pointer MESSAGE being processed (`GetPointerInfo` — a busy UI thread may process the press after the physical
> release), and a release WATCH completes an armed press whose release never reached Launch: it polls the physical
> button and, once it is up, judges the press and release points with the last pointer position seen on Launch.
> Every arm, completion and decline is a `[launchbar]` line in hooks.log, so a click that still fails says why.
> **The cause, measured with the test build on 2026-10-23** (e2e run fix1): the press is armed in both hosts, but in the
> card the release never reaches Launch — `… the menu took the press and no release reached Launch; the release watch
> completed the click` — while on the page it does (`… its release on Launch completed the click`). What it was on
> 0.8.0:

With the pointer resting on the + card's **Launch Claude**, its presets hover menu opens (Default · Specify… · the
launch models · Add presets…); one click — a held one, like a hand's — only closes that menu, the card stays open,
and nothing launches; a second click launches. The Agent Manager page's own launch row launches with ONE click in the
same situation (0.8.0's fix, CLAUDE.md Gotchas *A light-dismiss flyout eats the press that dismisses it*), so the
fix does not reach the + card (its Launch sits inside a Popup). **Repro:** + → type a folder → rest on Launch until
the menu shows → click once. **Expected:** one session launched, the card closed (SP-05 E2).

**Related, measured the same day (not a defect for a person):** a press and release delivered together (an
automation's zero-length click) is lost on the page's Launch too, because the fix reads the button's LIVE state
(`GetAsyncKeyState`) when the menu closes and finds it already released. A fast tap on a busy UI thread could meet
the same race.

### SP-K3 · A card menu's action selects the focused tab's card and jumps the list to it — FIXED in code 2026-10-24 (NOT BUILT into a release)
> **P1** · Reported by the user on 2026-10-24: "if I right-click -> Move to Idle/Done then it should not select index
> 0 (top item) and have the scroll jump to the top while the click was in a 5th or whatever index card in the list",
> and again later that day: "When I deselect the right-click menu of sidemenu card, i think it also jumps" (closing
> the menu without a choice). Read from the code and from WinUI's source; not yet reproduced by the e2e suite (SP-02
> phase 8 and E8–E10 are its checks; `e2e/suites/test_side_panel.py::test_card_menu_keeps_the_peek`, `needs_fix`).
> Present since the side panel's follow rule (0.7.9).
> **The cause:** the card's context menu takes keyboard focus when it opens, and when it closes WinUI gives focus back
> to the element that held it, the terminal (`CPopup::Close`). The terminal's `GotFocus` was one of the side panel's
> two "back to work" signals (SIDE_PANEL.md §3), so every way of closing the menu — an item, Esc, a click outside it
> — ended the peek of the card the menu was opened on. The focused tab's card was selected instead and, with ⌖ on
> (the default), the list scrolled to it, usually the top card (MOST ACTIVE / MOST RECENT put the session you work in
> first).
> **The fix** (`TerminalPage.AgentSidePanel.cpp`, `SidePanelFocusArrivalEndsPeek`): the `GotFocus` follows only focus
> that comes from the terminal column itself or from the side panel's own controls. Focus that arrives from NOWHERE —
> how a closing light-dismiss menu hands it back: `CPopup::Close` moves focus off its leaving content first (onto the
> popup itself, or nowhere) and only then restores the terminal — keeps the peek, and so does focus handed back by a
> page overlay, focus from the title bar's tab strip and the window coming back to the foreground. A click into the
> terminal still ends a peek; a click that only closes the menu never reaches the terminal (the popup root takes it).
> **The first version** (a0e892b90, the same day, never built) treated focus from nowhere as the window regaining
> activation and followed, so it fixed neither report; the second version keeps it (SIDE_PANEL.md §3 has the WinUI
> reading). Every kept peek that would have moved the selection writes `[sidepanel] focus came back to the terminal
> from <origin>, …` in hooks.log, `<origin>` naming how focus came back, so a test build shows which case a menu's
> hand-back is. What it was on 0.8.0:

Right-click any card below the focused tab's card → **Move to Idle/Done** (or any other item, or Esc, or a click
outside the menu): the card the menu was about is deselected, the focused tab's card is selected, and with ⌖ on the
list jumps to that card. The same happens when **Show Transcript**'s reading view closes. **Repro:** 10+ sessions,
the focused tab's card at the top, the list scrolled down, right-click a lower card → Move to Idle/Done (or Esc).
**Expected:** SP-02 phase 8.

### SP-K4 · A card's Rename does nothing visible — FIXED in code 2026-11-18 (NOT BUILT into a release)
> **P1** · Reported by the user on 2026-11-18: "In sidemenu, the rename function doesn't work. please refactor the
> sidemenu's rename to be at the card and update all (tab, telegram, like a regular rename does)". Read from the code.
> **The cause:** a side panel card's right-click menu is the Agent Manager's shared session menu, and its **Rename (F2)**
> opened the Explorer tree's in-place editor (`AgentManagerContent::_OnRenameSession`), which lives on the Agent Manager
> page. Beside a terminal tab that page is hidden, so the editor showed nowhere; it was there (and still open) only after
> Home. `BuildSessionMenuFor` documented it as a caveat for hosts outside the page.
> **The fix** (SIDE_PANEL.md §2o; the user's pick "Floating rename card"): the side panel passes its own Rename through the
> session menu's host (`SessionMenuHost::rename`), a floating rename card under the card whose commit is the regular rename
> seam (`_RenameClaudeSession`). **Expected:** SP-18. **Repro on 0.8.0.15:** right-click a card ▸ Rename (F2): nothing
> shows; Home shows the tree's open editor.

## Reclassified: not defects

### SP-K2 · With Sum off, a card's hover opens no rich card — a FEATURE, not a defect
> Filed by the e2e suite on 2026-10-23 against 0.8.0 as a known defect (P1), and **reclassified by the user on
> 2026-10-24: "Mark this as a feature and not a problem."** SP-04 phase 2 expects it;
> `e2e/suites/test_side_panel.py::test_sum_off_card_hover_opens_no_rich_card` proves it (it replaced the known-defect
> test `test_known_defect_sum_off_card_hover_opens_no_rich_card`, which passed on 0.8.0 — run g1full — and on the test
> build 0.8.1.1 — run fixall-0811).

**Sum** off (hooks.log: `[nav] sidepanel summary -> hidden (cards show the rich session tooltip)`), then the pointer
glides onto a card and rests: no tooltip opens (in the first measurement, 9 s with every popup window of the app polled
every 0.3 s). The same glide onto the session's TAB opens its rich card at once (the test's control half), so the input
reaches XAML's tooltip service. What the documents and the code still say: SIDE_PANEL.md §2d describes the rich card
beside the panel, the code keeps its hover host for such cards (`_SidePanelArmCardToolTip`, run from
`_SidePanelApplyCardTipMode`), and the log line above still names it. Why that card never opens was not looked into: it
is not wanted. Whether to remove the unused host and reword the line is the owner's call.

> **2026-12-24 — a likely cause, found while building something else, not fixed.** The rich card's host
> (`AgentSessionToolTipHost`) adds a `Loaded` handler to its card and refuses to touch the tooltip while the card's `IsLoaded()` is
> false — and an element's first `Loaded` handler, added while it is on screen, makes that answer false until the element
> leaves the tree and comes back (CLAUDE.md, Gotcha; `tools/xaml-title-pulse-probe`). So a card that is on screen when **Sum** is
> switched off (the test) gets a host that skips every later update, while a card made with Sum off already (the user's
> window at its start) is hosted before it enters the tree and works. A tab is not affected: its item had `Loaded` handlers from
> the start. Whether that alone keeps the card from opening was not tested.

> **2026-11-19 — the user's own hover DOES open it** ("when we hover (while Sum is off) then to the right of the sidemenu
> shows the tooltip"), and the user asked for its wheel: moved onto the open card, the pointer keeps it open, but the
> wheel did nothing there (the tab's card the same). The card's ToolTip is hit-testable since then and reads the wheel
> itself (SIDE_PANEL.md §2d, HANDOVER_tab-tooltip.md §4b-bis; NOT BUILT yet). This test's result on the e2e desktop is
> untouched by that change: it never decided whether the card opens. Checks owed on a build: the wheel over the open card
> scrolls its body (`[tooltip-wheel] card-tip: … open=1`, then `<sid8> src=card-tip …`; on a tab's card `item-tip`), the
> wheel over the side-panel card or the tab still does, and a click on the open card stays on it.
