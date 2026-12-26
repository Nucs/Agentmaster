"""The side panel: its header, the session cards, the summary below them, and the + launcher card.

Measured (0.8.0, docked left, 422 px wide in a 1920 px window): the panel's controls are direct children of the
window's content element (after the page's, when the page shows):
    header      button 'Launch a session' (the +) · ToggleButton 'Sum' · 'LOCAL'/'GLOBAL' · the sort ('MOST
                ACTIVE' …) · ToggleButton '⌖' · '⇄' (dock side) · '«' (collapse)
    filter      edit 'filter sessions'
    count       text 'N session(s) in this window' / '… across all windows' (and 'N of M …' when filtered)
    cards       a ScrollViewer whose texts are, per card: title · state word · timing · '<leaf> / <branch>'
                (a card is a Border, not a control: it is clicked through its title text)
    summary     (Sum on) the followed / peeked session's title, its times line, three buttons, a ScrollViewer of
                its numbered prompts
The + card is an in-window Popup holding '●' 'Claude', the folder box and 'Launch Claude'; its folder list is a
second Popup whose rows include 'Browse…' and section headers ('RECENT', 'SUBFOLDERS OF …', 'MATCHES …').

THE LAUNCHER PANEL (TAB_STRIP.md "The + button: the launcher", SIDE_PANEL.md §2e; a build of 2026-11-14 or later): the
same card, opened by this + AND by the tab strip's + (tabstrip.TabStrip.open_launcher). Its agent element is the KIND CHIP,
a button `#am.launcher.kind` named "What to launch: Claude" (or Codex, or the picked profile) whose click opens a MenuFlyout
of Claude, Codex and the Windows Terminal profiles; below the row, for a new Claude session only, the MODEL pills
(`#am.launcher.models` row; pills `#am.launcher.model.default`, `…model.<model id>`, `…model.specify`) and the PRESET pills
(`#am.launcher.presets`; `…preset.<preset id>` or `…preset.add`), the lit pill's ItemStatus "selected"; then the footer
(`#am.launcher.sessions`, `#am.launcher.settings`, `#am.launcher.terminal`). The folder list hangs under the whole card. The
box opens on the FOCUSED TAB's folder, and Enter in the box launches (no longer only commits the path). Launch has no hover
menu in this card (the models are the pills). A build of 2026-12-25 or later (NOT BUILT on that day) has two rows more, for a
new Claude session only, right under the launch row: the first MESSAGE and the TITLE (launchdialogs.OpeningRows, `rows`; a
typed message makes Launch read "Launch & send"), and the same card opens from every menu's "New Session Here…" /
"Open New Session Here…", at the pointer, on that session's folder, the caret in the message box.

Accessibility metadata (E2E_TESTING.md §6.3; a build of 2026-10-23 or later — NOT in 0.8.0): the header's controls
have AutomationIds (am.side.launch / filter / sum / scope / sort / scrollToTab / dock / collapse, the strip's
am.side.expand), and the glyph-only ones NAMES instead of their glyphs (⌖ "Scroll to the selected tab", ⇄ "Dock side",
the chevrons "Collapse the side panel" / "Expand the side panel"); `button` and `strip_button` find them by id first and
by their 0.8.0 glyphs second. A card's TITLE text carries am.side.card.<key> and the card's ItemStatus (the state word,
then "codex", "unread", "unsent draft", "cache warm", "tags: …", "selected" as they hold).

The ⋯ menu (SIDE_PANEL.md §2i; a build of 2026-11-03 or later — NOT in 0.8.x): the header line is only '+' · 'Sum' ·
'⋯' (button "More options", am.side.more). The ⋯ opens a MenuFlyout whose items keep the ids of the buttons they
replaced: 'Scroll to the selected tab' (am.side.scrollToTab, a ToggleMenuFlyoutItem: its toggle state is the setting) ·
'Card scope: LOCAL' ▸ (am.side.scope; entries am.side.scope.local / .global) · 'Card order: <the order's word>' ▸
(MOST RECENT unless settings.json's boardSort stores another; am.side.sort; entries am.side.sort.<active | recent |
newest | oldest | alpha>, the settings.json tokens) · a separator (not reported) ·
'Dock on the right' / 'Dock on the left' (am.side.dock) · 'Collapse the side panel' (am.side.collapse). The panel's own
methods (scope, toggle_scope, set_scope, flip_dock, collapse) work on both header shapes: through the ⋯ menu when the
build has it, through the old buttons otherwise. A build of 2026-11-20 or later (NOT BUILT on that day) ends the menu with
a second separator and 'Settings' (am.side.settings): the Agent Manager's settings card shown OVER the tab on screen
(SIDE_PANEL.md §2i "Settings over the tab") — the tab stays selected, the card's controls join the window's content tree
(its title text "Agentmaster Settings", its "Cancel" / "Save" buttons), and the keyboard goes into its first top tab. A
build of 2026-11-24 or later (NOT BUILT on that day) has 'Sessions…' (am.side.sessions) right above Settings, after the
same separator: the tab row ▾ menu's item, copied — the Sessions browser over the whole window (the page the Agent
Manager toolbar's "Sessions" opens, sessions.SessionsPage), the tab still selected under it, the keyboard in its search
box; its Back returns to the tab. ⚠ Not the header's "Sess" toggle (SESS_ID, am.side.sess).

The line MIRRORS with the dock (the user's layout of 2026-11-04, a build of that day or later): ⋯ sits at the window's
edge, so docked right the line reads '+' · 'Sum' · '⋯' (right-aligned) and docked left '⋯' · 'Sum' · '+' (left-aligned),
and the menu hangs from ⋯'s outer edge (its left edge docked left, its right edge docked right). The dock moves grid
columns only, never the header's children, so read the line's order from the buttons' screen positions (header_buttons),
not from the tree; cards_view's "the ScrollViewer after +" walk holds in either dock, since the three buttons precede
the cards whatever their order. The 2026-11-03 build kept '+ Sum ⋯' right-aligned in both docks and listed the dock
item first, above Scroll to the selected tab.

The FILTERS (SIDE_PANEL.md §2l; a build of 2026-11-08 or later — NOT BUILT on that day): a fourth header button, the
funnel (ToggleButton "Filter the cards", am.side.funnel), between '+' and 'Sum' since the user's swap of 2026-11-10 (the
innermost of the line before): '⋯' · 'Sum' · funnel · '+' docked left, '+' · funnel · 'Sum' · '⋯' docked right
(HEADER_ORDER), appended LAST to the header's children. '+' and the funnel are both Segoe Fluent Icons glyphs (Add and
Filter) in one box, so their buttons are one size (no text of their own: read them by AutomationId). Its click opens an
in-window Popup that looks like a menu and stays open while you pick (no id of its own — a Border has no automation
peer —; its rows am.side.filter.byFolder, .section.<state|tag|active>, .state.<token>, .tag.<folded name>, .untagged,
.active.<any|15|60|1440|10080>, .flag.<draft|unread|pinned|favorite>, .clear; a pick row's ItemStatus is "checked"). By
Folder… opens the + card in folder-pick mode (its box am.side.folderCard.box, am.side.folderCard.subfolders, the button
'Filter' am.side.folderCard.filter). The COUNT LINE is gone from the screen in card mode: its words ('2 sessions in this
window', '1 of 3 sessions across all windows') are the filter box's ItemStatus instead, and count_line reads them
there first. While a filter (or typed text) narrows the list, a row of chips shows under the box (found by its
am.side.filterRow.count 'N of M'; a chip's words am.side.chip.<folder.N | state | tag | draft | unread | pinned |
favorite | active | text>, its ✕ <chip id>.remove, am.side.filterRow.clear). In AI mode the count line still shows the
AI view's words.

THE STATS ROW (SIDE_PANEL.md §2s; a build of 2026-11-26 or later — NOT BUILT on that day): the row under the filter box
shows ALWAYS in card mode, as two lines. The first is the stats line: a circle per state with sessions, each a button
'am.side.stats.<running|waiting|approval|error|idle|done>' named '<State>, N sessions' whose click toggles that state in By
State (ItemStatus 'checked' / 'checked; paused' / 'not listed' / ''), the closed sessions' half-filled dot while Closed lists
them ('am.side.stats.closed': a button like the others since the Closed tabs row, below; before it a text named 'closed, N
sessions'), then the count — still 'am.side.filterRow.count' — reading 'N sessions', or 'N of M' while a filter is picked or
text typed. The chips, Pause filter and Clear are the second line, shown only while a filter is picked or text typed.
stats_circles / stats_count / stats_circle read them.

CLOSED TABS (SIDE_PANEL.md §2l "Closed tabs"; a build of 2026-12-24 or later — NOT BUILT on that day): By State's seventh
row, after Done: am.side.filter.state.closed 'Closed tabs' (its ⊘ am.side.filter.state.closed.not), a state row like the six
above it. Checked, the list holds only the closed sessions; left out, none of them. The header's Closed toggle (SESS_ID)
still decides alone whether the list has closed sessions at all: with it off the row counts 0, and with the row checked the
list is empty but for one line at its end, 'No closed tabs: Closed is off in the header' (am.side.history.footer). The stats
line's closed circle is this row's: named 'Closed, N sessions', a click checks the row, a right-click leaves it out, and its
ItemStatus reads as a state circle's.

BY QUEUE (SIDE_PANEL.md §2l "By Queue"; a build of 2026-12-25 or later — NOT BUILT on that day): a funnel section under By State,
am.side.filter.section.queue: 'Queued' (am.side.filter.queued: ItemStatus 'checked' with its three numbers picked, 'partly checked'
with some), the numbers .queued.<0|1|2|3+> (named '2 queued'), the statuses .queue.<hold|way|failed|sent|paused>, each + '.not';
the chips am.side.chip.<queued|queue|notQueued|notQueue>. The stats line's last circle is the Queued row's ('am.side.stats.queued',
'Queued, N sessions', absent while nothing waits): a queued session is counted in its state's circle too, so never add it to them.
A card shows its queue at the right end of its folder line: the text am.side.queue.<key>, named 'Queue: 2 prompts wait, on hold'
(QUEUE_MARK_ID_PREFIX), absent on a card with nothing waiting and no failed prompt; the card's ItemStatus says it too ('queue: …').

PAUSE FILTER / RESUME FILTER and a chip's click (SIDE_PANEL.md §2l; a build of 2026-11-12 or later — NOT BUILT on that
day): a filter can be OFF without being dropped. Each chip's body is a button, <chip id>.toggle (named 'Pause the filter
<words>' / 'Resume the filter <words>'; ItemStatus 'paused' while that filter is off), and a link stands before Clear,
am.side.filterRow.pause (PAUSE_LINK_ID: named 'Pause filter' while something in the row applies, 'Resume filter' —
ItemStatus 'paused' — while nothing does). The row stays on screen while paused; the count words then read like an
unfiltered list's ('2 sessions in this window'), and the funnel's ItemStatus reads 'N filters paused'. A click on the row
within the system's double-click time of a toggle is ignored by the app: leave more than that (500 ms by default) between
two clicks on the row.

THE CARD'S FILTER MENU (SIDE_PANEL.md §2l; a build of 2026-11-12 or later — NOT BUILT on that day): a session card's
right-click menu has 'Filter' under Tags (CARD_FILTER_ID), a submenu of the card's own values: Folder (a submenu: the
card's folder, each folder above it, then '<leaf> (exactly)'), 'State: <state>', 'Tag: <tag>' per tag or 'Untagged',
'Branch: <branch>', 'Fork family', and — while the row holds a chip — 'Pause filter' / 'Resume filter' and 'Clear all
filters'. A pick ADDS to the filter (a build of 2026-11-28 or later; before, a pick STARTED THE FILTER OVER: one chip
left, the filter box emptied): the other chips and the typed text stay, a second pick of one kind widens that kind's
chip ('Running or Waiting for you'). A line whose pick is in effect has ItemStatus 'checked' and its words start with
'✓ ' — several lines can be checked at once —; a click on it takes that one pick out. Branch and fork family are chips of
their own (am.side.chip.branch, am.side.chip.family), each ONE chip naming every branch / family picked. An AI search
result card's menu has no Filter.

THE COLLAPSED STRIP HIDES ITSELF (SIDE_PANEL.md §2m; a build of 2026-11-12 or later): a collapsed panel takes no column.
Its 20 px strip floats over the content's docked edge, hidden, and shows while the pointer is within 40 px of it (60 px
from the edge, at any height); it lingers ~1.5 s after a collapse. The chevron (STRIP_ID) stays in the tree with its
rectangle while hidden — the app hides the strip by opacity — so `strip_button` and its real click work as before (the
pointer's arrival brings the strip in before the press). Its ItemStatus is 'hidden' (STRIP_HIDDEN_STATUS) while the strip
is hidden and empty while it shows: `strip_hidden` reads it, `wait_strip` waits for it. A press on the strip beside the
chevron goes to the terminal and hides the strip until the pointer has left the 60 px and come back. On an older build
the strip is a 20 px column that always shows, and the status is always empty.

THE STRIP IS A LEATHER CARD (SIDE_PANEL.md §2q; a build of 2026-11-20 or later — NOT BUILT on that day): the same id
(STRIP_ID), status and rule, but the button is a 12 x 40 DIP card on the docked edge, 80 DIPs below the content's top,
the WHOLE card the button (no band, no chevron button inside); the reach is 25 DIPs (37 from the edge, at any height). A
press near the edge that is not on the card goes to the terminal and sends the card away. The methods keep their strip_*
names: `strip_button` returns the card.

THE HEADER LINE IN PICTURES (SIDE_PANEL.md §2w; a build of 2026-12-25 or later — NOT BUILT on that day): eight buttons, each
a drawing, read by AutomationId or name (Sum keeps its NAME "Sum", though its face is a page now). From the window's edge to
the terminal: ⋯ · Sum · Closed · Search · funnel · + ····· ‹ › (HEADER_ORDER). New on the line:
  - SEARCH_ID, the magnifier "Search box": a click hides the filter box, the stats line and the chips — they leave the tree,
    so filter_box raises, count_line reads "" and stats_circles {} — and brings them back; the cards stay filtered. Its
    ItemStatus is 'shown', 'hidden', or 'hidden; still filtering' (its blue dot). search_shown / show_search.
  - The Closed button (SESS_ID) steps through THREE views, its ItemStatus 'off' (open sessions), 'on' (open and closed),
    'only' (only closed: the list starts with the divider, and the count words read '… sessions closed on this computer').
    closed_view / set_closed_view. Its hover panel's first line, 'am.side.sess.view', says the view in words.
  - BACK_ID / FORWARD_ID, the tab row's ‹ › again (tabstrip's am.strip.back / .forward), Back left of Forward in both docks.
The ⋯ menu gained, below Card order and a separator, the STRIP of the line's buttons (MORE_ITEM_IDS["buttons"], one menu item
holding a button per header button, 'am.side.buttons.<trail | sum | closed | search | filter | new>', ItemStatus 'shown' /
'hidden'; a click takes the button off the line of every window, or puts it back, and the menu stays open:
toggle_header_item) and 'am.side.arrows' ▸ ('.trail' the tab you were at, '.neighbor' the tab on the left or right). ⋯ itself
cannot be hidden, so it is the panel's anchor (_anchor); + was before, and the user can hide it now.

THE CARD OF THE TAB ON SCREEN (SIDE_PANEL.md §2x; a build of 2026-12-26 or later — NOT BUILT on that day): a tab change takes the
list to the new tab's card. A card out of view comes to rest a third of the way down; for one that shows whole nothing moves; and
the card lights up for a second (no element says so). While the tab stays, a card that leaves the view STANDS IN at the edge it
left by, and one that the typed text or a filter keeps out of the list stands on top of it, in a room one card high: a second card
of the same look in the same ScrollViewer, after the rows. Its title's text is am.side.tabcard.<key>, with a list card's
ItemStatus, and its arrow am.side.tabcard.arrow is named by the way its place is (absent on top). tab_card reads it; cards, titles
and card leave it out, so they stay what the LIST holds. The ⋯ menu's ⌖ item switches all of it: settings.json
`sidePanelTabCardInView`, on unless it is false (an older build saves `sidePanelScrollToSelectedTab`, and its list stops at the
nearest edge). hooks.log says where a tab change took the list: '[sidepanel] tab card <key>: row 3, 0 -> 123', '… row 2 is in
view', '… hidden by the text or a filter, so on top of the list'.
"""
from __future__ import annotations

import re
import time
from dataclasses import dataclass, field
from typing import Optional

from .. import inputs, uia
from ..waits import wait_until
from .manager import STATE_WORDS
from .menus import Menu, MenuItem

PLUS_NAME = "Launch a session"
COUNT_RE = re.compile(r"^(\d+)(?: of (\d+))? sessions? (in this window|across all windows|closed on this computer)")
"""The count line's words. The last form is the list of ONLY closed sessions (closed_view 'only'), which no scope decides."""
GLYPH_IDS = {"⌖": "am.side.scrollToTab", "⇄": "am.side.dock", "«": "am.side.collapse",
             "»": "am.side.collapse"}
"""The header's glyph buttons as 0.8.0 names them (⌖ ⇄ « ») -> their AutomationIds on a build with the metadata, where
they are named by what they do instead. The header's collapse chevron points toward the docked edge (« docked left)."""
CARD_ID_PREFIX = "am.side.card."
"""The AutomationId prefix of a card's title text (the session id's first 8 characters follow)."""
TAB_CARD_ID_PREFIX = "am.side.tabcard."
"""The stand-in for the card of the tab on screen (SIDE_PANEL.md §2x; a build of 2026-12-26 or later): `<prefix><key>` its title's
text, `<prefix>arrow` its arrow, `<prefix>note.<key>` and `<prefix>queue.<key>` its note glyph and its queue mark. Out of the tree
while the card itself shows whole in the list."""
TAB_CARD_ARROW_ID = TAB_CARD_ID_PREFIX + "arrow"
"""The arrow at the right end of the stand-in's band: it says which way the card's place in the list is, and so where a click goes.
Absent while the stand-in is on top of the list: a card that is hidden has no place in it."""
TAB_CARD_PLACES = {"Its place is further up": "top", "Its place is further down": "bottom"}
"""The arrow's accessible names -> the edge of the list the stand-in is at."""
STRIP_ID = "am.side.expand"
"""The collapsed panel's way back by AutomationId: the strip's chevron (» docked left, « docked right) until 2026-11-19,
the whole leather card on a build of 2026-11-20 or later (SIDE_PANEL.md §2q)."""
STRIP_HIDDEN_STATUS = "hidden"
"""The chevron's ItemStatus while the collapsed strip is hidden (SIDE_PANEL.md §2m; a build of 2026-11-12 or later): the
strip hides itself and shows while the pointer is near; the status is empty while it shows, and always on older builds."""
MORE_ID = "am.side.more"
"""The header's ⋯ button (a build with the ⋯ menu, SIDE_PANEL.md §2i) by AutomationId."""
MORE_ITEM_IDS = {"dock": "am.side.dock", "scroll": "am.side.scrollToTab", "scope": "am.side.scope",
                 "order": "am.side.sort", "collapse": "am.side.collapse", "sessions": "am.side.sessions",
                 "settings": "am.side.settings", "keepAwake": "am.side.keepAwake", "buttons": "am.side.buttons",
                 "arrows": "am.side.arrows"}
"""The ⋯ menu's items by what they do -> their AutomationIds (the ids of the header buttons they replaced; Settings' is new,
2026-11-20, Sessions…' 2026-11-24, Keep awake's row 2026-12-04, the buttons' strip and what ‹ › go to 2026-12-25)."""
MORE_ITEM_ORDER = ["scroll", "scope", "order", "buttons", "arrows", "dock", "collapse", "keepAwake", "sessions", "settings"]
"""The ⋯ menu's items top to bottom (the user's order of 2026-11-04: the dock moved below the separator, before the
collapse; Settings last, below a further separator, since 2026-11-20 — a build before that ends with the collapse; Sessions…
right above Settings, below the same separator, since 2026-11-24 — a build from 2026-11-20 to 2026-11-23 has Settings
alone there; the Keep awake row above Sessions… since 2026-12-04; the strip of the header's buttons and what ‹ › go to, in a
group of their own above the dock, since 2026-12-25; the separators are not reported). The 2026-11-03 build listed the dock
first."""
HEADER_ITEM_TOKENS = ("trail", "sum", "closed", "search", "filter", "new")
"""The strip's cells left to right (SIDE_PANEL.md §2w): each one's id is MORE_ITEM_IDS["buttons"] + "." + its token, the word
settings.json's `sidePanelHiddenButtons` holds while that button is hidden ('trail' = ‹ and › together)."""
SETTINGS_CARD_TITLE = "Agentmaster Settings"
"""The settings card's title text (a text element in the window's content tree while the card shows — over the Agent
Manager page from its ⚙, or over the tab on screen from ⋯ ▸ Settings; a closed card is out of the tree)."""
SETTINGS_TAB_NAMES = ("Sessions", "Presets", "Prompt Queue Runner", "Behavior", "Commands", "Notifications", "Messaging",
                      "Tabs & Overlay", "Claude", "About")
"""The settings card's top tabs (buttons named by their words), left to right: a fresh open shows the first and puts the
keyboard on it when the card opens over a tab."""
FUNNEL_ID = "am.side.funnel"
"""The header's filter button (the funnel, SIDE_PANEL.md §2l; a build of 2026-11-08 or later) by AutomationId."""
SEARCH_ID = "am.side.search"
"""The header's Search button (the magnifier beside the funnel, SIDE_PANEL.md §2w; a build of 2026-12-25 or later): it shows
and hides the filter box (FILTER_BOX_ID), the stats line and the chips. ItemStatus 'shown' / 'hidden' / 'hidden; still
filtering'."""
BACK_ID = "am.side.back"
"""The header's ‹ (SIDE_PANEL.md §2w; a build of 2026-12-25 or later): the tab row's Back again. ItemStatus '' while a click
goes somewhere, 'closed sessions only' / 'no tab there' while only its right-click list has something, 'nothing' (disabled)."""
FORWARD_ID = "am.side.forward"
"""The header's ›, as BACK_ID."""
CLOSED_VIEWS = ("off", "on", "only")
"""The Closed button's ItemStatus words in the order its clicks step through them (SIDE_PANEL.md §2w): open sessions, open and
closed, only closed. A build before 2026-12-25 steps between the first two."""
SESS_ID = "am.side.sess"
"""The header's "Sess" toggle (SIDE_PANEL.md §2r; a build of 2026-11-23 or later) by AutomationId — its face reads "Closed" on
a build of 2026-11-26 or later (SIDE_PANEL.md §2s), "Sess" before, and is the pile of closed cards on a build of 2026-12-25 or
later (§2w): named "Closed sessions" throughout, its ItemStatus "on" / "off", and "only" since the third view. On, the closed sessions follow the open cards below a divider whose words are the element
'am.side.history.divider' ("CLOSED · N"); each closed card's title ItemStatus starts with "closed"; the list's last line is
'am.side.history.footer'. Resting on it opens its hover panel: 'am.side.sess.count', 'am.side.sess.index' and the scope rows
'am.side.sess.scope.<paths|prompts|replies|fuzzy>' (ItemStatus "checked" / "unchecked")."""
FILTER_BOX_ID = "am.side.filter"
"""The filter box by AutomationId: since the filters (SIDE_PANEL.md §2l) its ItemStatus holds the old count line's words."""
PAUSE_LINK_ID = "am.side.filterRow.pause"
"""The chips row's link before Clear (SIDE_PANEL.md §2l "Pause filter, Resume filter and a chip's click"; a build of
2026-11-12 or later). ONE id for both states: its name is 'Pause filter' or 'Resume filter', its ItemStatus 'paused' while
nothing in the row applies."""
CHIP_ID_PREFIX = "am.side.chip."
"""A chip's ids all start with this: `<prefix><kind>` its words, `...<kind>.toggle` its body (a button whose click
switches the filter off and on; ItemStatus 'paused' while off), `...<kind>.remove` its ✕."""
CHIP_PART_SUFFIXES = (".remove", ".toggle")
"""The id endings of a chip's BUTTONS: an id that starts with CHIP_ID_PREFIX and ends in none of these is a chip's words."""
STATS_ID_PREFIX = "am.side.stats."
"""The stats line's circles (SIDE_PANEL.md §2s; a build of 2026-11-26 or later): `<prefix><By State token>` a state's
circle (a button: its click toggles the state in By State), `<prefix>closed` the closed sessions' circle (a button too since
the Closed tabs row, a build of 2026-12-24 or later; before it a text: no click), `<prefix>queued` the queue's circle (By Queue's
Queued row; a build of 2026-12-25 or later). A circle with no session is collapsed (absent from UI Automation), unless its value is
picked or left out."""
QUEUE_MARK_ID_PREFIX = "am.side.queue."
"""The queue's mark on a card's folder line (SIDE_PANEL.md §2l "By Queue"; a build of 2026-12-25 or later): `<prefix><key>`, the key
as in CARD_ID_PREFIX's ids; named 'Queue: ' + what the card shows ('2 prompts wait, on hold', 'a prompt failed, 3 prompts wait, on
hold'). No element while nothing waits and the last prompt did not fail."""
STATS_COUNT_ID = "am.side.filterRow.count"
"""The stats line's count after the circles: 'N sessions', or 'N of M' while a filter is picked or text is typed (the chips
row's own count's id, kept: on a build before 2026-11-26 it shows only while the chips row does, always 'N of M')."""
STATS_COUNT_RE = re.compile(r", (\d+) sessions?$")
"""A circle's accessible name ends in its count: 'Running, 4 sessions', 'Closed, 1 session'."""
CARD_FILTER_ID = "am.side.cardFilter"
"""A session card's right-click menu ▸ Filter, under Tags (SIDE_PANEL.md §2l "The card's Filter menu"; a build of
2026-11-12 or later). Its lines' ids are this plus: '.folder' (the Folder submenu), '.folder.<N>' (N = the level, 0 = the
card's own folder), '.folder.exact', '.state', '.tag.<folded name>', '.untagged', '.branch', '.family', '.pause', '.clear'.
A pick line's ItemStatus is 'checked' while it is the whole filter (its words then start with '✓ ')."""
HEADER_ORDER = {"right": [BACK_ID, FORWARD_ID, "am.side.launch", FUNNEL_ID, SEARCH_ID, SESS_ID, "am.side.sum", MORE_ID],
                "left": [MORE_ID, "am.side.sum", SESS_ID, SEARCH_ID, FUNNEL_ID, "am.side.launch", BACK_ID, FORWARD_ID]}
"""The header line's buttons LEFT TO RIGHT on screen with none of them hidden, per dock side -> their AutomationIds: the six
tools mirror with the dock, ⋯ always at the window's edge (the user's layout of 2026-11-04; header_buttons reads it), '+'
always the innermost tool and the funnel beside it (the user's swap of 2026-11-10, SIDE_PANEL.md §2l), Closed beside Sum (the
user's "To the right to Sum", 2026-11-23, §2r), Search beside the funnel; ‹ › stand at the terminal's end, Back left of
Forward in BOTH docks (the user's picks of 2026-12-25, §2w). A build before 2026-12-25 has neither SEARCH_ID nor ‹ › ('⋯ Sum
Closed ⏷ +'); one before 2026-11-23 no SESS_ID either; a build of 2026-11-08 to 2026-11-10 has the funnel innermost ('⋯ Sum +
⏷'); a build before the filters shows the three-button line without FUNNEL_ID."""
ORDER_TOKENS = {"MOST ACTIVE": "active", "MOST RECENT": "recent", "NEWEST": "newest", "OLDEST": "oldest", "A–Z": "alpha"}
"""The Card order submenu's words, top to bottom -> the settings.json `boardSort` token (its entry is am.side.sort.<token>)."""


@dataclass
class PanelCard:
    """One session card of the side panel.

    Attributes:
        title_el: The title's text element (the card is clicked through it).
        title: The session's title.
        state: The state word.
        texts: Every text of the card, in order (title, state, timing, subline ...).
    """

    title_el: uia.Element
    title: str
    state: str
    texts: list = field(default_factory=list)

    @property
    def status(self) -> str:
        """The card's ItemStatus, read off its title text ("" on 0.8.0).

        Returns:
            The status.
        """
        return self.title_el.item_status

    @property
    def selected(self) -> Optional[bool]:
        """Whether this is the panel's selected (followed or peeked) card.

        Returns:
            True / False — or None when the build exposes no status (0.8.0: read the summary's title instead).
        """
        if not self.status:
            return None
        return "selected" in self.status.split("; ")

    @property
    def session_key(self) -> str:
        """The session's key (its id's first 8 characters), read off the title's AutomationId ("" on 0.8.0).

        Returns:
            The key.
        """
        aid = self.title_el.automation_id
        return aid[len(CARD_ID_PREFIX):] if aid.startswith(CARD_ID_PREFIX) else ""

    def click(self) -> None:
        """Click the card (peek: the summary shows this session; the tab stays).

        Returns:
            None.
        """
        self.title_el.click(offset=(8, self.title_el.rect[3] // 2))

    def double_click(self) -> None:
        """Double-click the card (jump to its tab).

        Returns:
            None.
        """
        self.title_el.click(count=2, offset=(8, self.title_el.rect[3] // 2))

    def right_click(self) -> None:
        """Right-click the card (its session menu).

        Returns:
            None.
        """
        self.title_el.click("right", offset=(8, self.title_el.rect[3] // 2))

    def hover(self) -> None:
        """Rest the pointer on the card.

        Returns:
            None.
        """
        x, y, w, h = self.title_el.rect
        inputs.move(x + 8, y + h // 2)


@dataclass
class TabCard(PanelCard):
    """The stand-in for the card of the tab on screen (SIDE_PANEL.md §2x): that card again, outside the list's rows.

    Its gestures are a list card's, but a click also takes the list to the card's place (not while it stands on top of the list,
    where the card has none).

    Attributes:
        place: Where it stands: "top" or "bottom", the edge of the list its own row is past, or "on top", above the first row,
            while the typed text or a filter keeps the card out of the list.
    """

    place: str = ""

    @property
    def session_key(self) -> str:
        """The session's key (its id's first 8 characters), read off the title's AutomationId.

        Returns:
            The key.
        """
        return self.title_el.automation_id[len(TAB_CARD_ID_PREFIX):]


class SidePanel:
    """A window's side panel.

    Attributes:
        window: The MainWindow.
    """

    def __init__(self, window) -> None:
        """Bind to a window.

        Args:
            window: The MainWindow.
        Returns:
            None.
        """
        self.window = window

    # ---- locating ---------------------------------------------------------------------------------

    def _kids(self, kids: Optional[list] = None) -> list[uia.Element]:
        """The content's children (read now unless given).

        Args:
            kids: A list read already.
        Returns:
            The elements.
        """
        return kids if kids is not None else self.window.content_children()

    def plus(self, kids: Optional[list] = None) -> Optional[uia.Element]:
        """The + button (the header's anchor).

        Args:
            kids: The content's children, when read already.
        Returns:
            The button, or None while the panel is collapsed or absent.
        """
        return next((k for k in self._kids(kids) if k.role == "button" and k.name == PLUS_NAME), None)

    def _anchor(self, kids: list[uia.Element]) -> Optional[uia.Element]:
        """The header button everything else of the panel is found from: ⋯, the one button the user cannot hide
        (SIDE_PANEL.md §2w), else the + of a build before the ⋯ menu.

        Args:
            kids: The content's children.
        Returns:
            The button, or None while the panel is collapsed or absent.
        """
        more = next((k for k in kids if k.role == "button" and k.automation_id == MORE_ID), None)
        return more if more is not None else self.plus(kids)

    def cards_view(self, kids: Optional[list] = None) -> Optional[uia.Element]:
        """The cards' ScrollViewer: the first one after the header's buttons, below them and in their band.

        Args:
            kids: The content's children, when read already.
        Returns:
            The element, or None while collapsed.
        """
        kids = self._kids(kids)
        anchor = self._anchor(kids)
        if anchor is None:
            return None
        after = False
        for k in kids:
            if k is anchor:
                after = True
                continue
            if after and k.role == "pane" and k.class_name == "ScrollViewer" and k.rect[1] > anchor.rect[1] \
                    and k.rect[0] <= anchor.center[0] < k.rect[0] + k.rect[2]:
                return k
        return None

    def band(self, kids: Optional[list] = None) -> Optional[tuple[int, int]]:
        """The panel's horizontal band on screen.

        Args:
            kids: The content's children, when read already.
        Returns:
            (left x, right x), or None when the panel is collapsed or absent.
        """
        view = self.cards_view(kids)
        if view is None:
            return None
        return view.rect[0], view.rect[0] + view.rect[2]

    def controls(self, kids: Optional[list] = None) -> list[uia.Element]:
        """The panel's controls (the content's children inside its band).

        Args:
            kids: The content's children, when read already.
        Returns:
            The elements, in tree order.
        """
        kids = self._kids(kids)
        band = self.band(kids)
        if band is None:
            return []
        return [k for k in kids if band[0] <= k.center[0] < band[1]]

    def button(self, name: str) -> uia.Element:
        """A header button by its name ('Sum', 'LOCAL', '⌖', '⇄', '«' ...).

        A glyph name (GLYPH_IDS) is looked up by its AutomationId first: a build with the accessibility metadata names
        those buttons by what they do ("Dock side"), and only 0.8.0 still names them by their glyphs. On a build with
        the ⋯ menu only '+', 'Sum' and '⋯' are buttons: reach the others through the methods below (scope, set_scope,
        flip_dock, collapse) or open_more_menu, which work on both header shapes.

        Args:
            name: The exact name (a glyph as 0.8.0 names it, or the button's word).
        Returns:
            The element.
        Raises:
            LookupError: When there is none.
        """
        controls = self.controls()
        aid = GLYPH_IDS.get(name)
        if aid is not None:
            for k in controls:
                if k.role == "button" and k.automation_id == aid:
                    return k
        for k in controls:
            if k.role == "button" and k.name == name:
                return k
        raise LookupError(f"the side panel has no button {name!r}; it has "
                          f"{[k.name for k in self.controls() if k.role == 'button' and k.name]}")

    # ---- the header -------------------------------------------------------------------------------

    def more_button(self, kids: Optional[list] = None) -> Optional[uia.Element]:
        """The header's ⋯ button.

        Args:
            kids: The content's children, when read already.
        Returns:
            The button, or None on a build whose header still shows every control as a button (0.8.x), and while the
            panel is collapsed.
        """
        return next((k for k in self.controls(kids) if k.role == "button" and k.automation_id == MORE_ID), None)

    def header_buttons(self) -> list[uia.Element]:
        """The header line's buttons, LEFT TO RIGHT on screen: every button of the panel above the filter box (the AI
        toggle sits inside the box, so it is not one of them) — or above the cards, while the Search button hides the box
        (SIDE_PANEL.md §2w). Ordered by position, not by tree order: the line mirrors with the dock by moving grid columns,
        and the tree keeps the build's order (HEADER_ORDER has both shapes). A button the user hid is out of the tree.

        Returns:
            The buttons ([] while the panel is collapsed or absent).
        """
        kids = self._kids()
        controls = self.controls(kids)
        if not controls:
            return []
        box = next((k for k in controls if k.role == "edit" and k.name == "filter sessions"), None)
        top = (box if box is not None else self.cards_view(kids)).rect[1]
        return sorted((k for k in controls if k.role == "button" and k.rect[1] < top), key=lambda k: k.rect[0])

    def header_button(self, aid: str) -> uia.Element:
        """One of the header's buttons by its AutomationId.

        Args:
            aid: The id (SEARCH_ID, SESS_ID, BACK_ID, FORWARD_ID, FUNNEL_ID ...).
        Returns:
            The button.
        Raises:
            LookupError: When the line has no such button: the panel is collapsed, the user hid it (SIDE_PANEL.md §2w), or the
                build predates it.
        """
        for k in self.controls():
            if k.role == "button" and k.automation_id == aid:
                return k
        raise LookupError(f"the side panel's header has no {aid!r}; it has {[k.automation_id for k in self.header_buttons()]}")

    def search_shown(self) -> bool:
        """Whether the filter box, the stats line and the chips are on screen (the Search button's ItemStatus).

        Returns:
            True while they show; False while the Search button hides them.
        Raises:
            LookupError: As header_button (a build before 2026-12-25 always shows them).
        """
        return self.header_button(SEARCH_ID).item_status == "shown"

    def show_search(self, on: bool) -> None:
        """Show or hide the filter box, the stats line and the chips with the Search button (SIDE_PANEL.md §2w). What they
        filter keeps filtering; showing puts the caret in the box.

        Args:
            on: The wanted state.
        Returns:
            None, once the button says so.
        Raises:
            LookupError: As header_button.
            WaitTimeout: When it did not change.
        """
        if self.search_shown() != on:
            self.header_button(SEARCH_ID).click()
            wait_until(lambda: self.search_shown() == on, 5.0, what=f"the filter box {'shown' if on else 'hidden'}",
                       describe=lambda: self.header_button(SEARCH_ID).item_status)

    def closed_view(self) -> str:
        """Which sessions the list holds (the Closed button's ItemStatus, SIDE_PANEL.md §2w).

        Returns:
            One of CLOSED_VIEWS: 'off' (open sessions), 'on' (open and closed), 'only' (only closed).
        Raises:
            LookupError: As header_button.
        """
        return self.header_button(SESS_ID).item_status

    def set_closed_view(self, view: str) -> None:
        """Click the Closed button until the list holds what is wanted (each click steps on: CLOSED_VIEWS, then the first one
        again).

        Args:
            view: One of CLOSED_VIEWS.
        Returns:
            None, once the button says so. The closed sessions come from a query on a worker: wait for the divider.
        Raises:
            ValueError: For another word.
            LookupError: As header_button.
            WaitTimeout: When a click changed nothing, or the button never reads the view (a build with two views asked for
                'only').
        """
        if view not in CLOSED_VIEWS:
            raise ValueError(f"no such view: {view!r}")
        for _ in CLOSED_VIEWS:
            now = self.closed_view()
            if now == view:
                return
            self.header_button(SESS_ID).click()
            wait_until(lambda before=now: self.closed_view() != before, 5.0, what=f"the Closed button past {now!r}")
        wait_until(lambda: self.closed_view() == view, 1.0, what=f"the closed view {view!r}", describe=self.closed_view)

    def header_item_cell(self, menu: Menu, token: str) -> uia.Element:
        """One cell of the strip in the open ⋯ menu (SIDE_PANEL.md §2w "The buttons you see").

        Args:
            menu: The open ⋯ menu.
            token: One of HEADER_ITEM_TOKENS.
        Returns:
            The cell's button; its ItemStatus is 'shown' while its header button is on the line, 'hidden' while it is not.
        Raises:
            LookupError: When the menu has no such cell (a build before 2026-12-25), or it closed.
        """
        aid = f"{MORE_ITEM_IDS['buttons']}.{token}"
        cell = menu.element().find(aid=aid)
        if cell is None:
            raise LookupError(f"the ⋯ menu has no cell {aid!r}")
        return cell

    def toggle_header_item(self, *tokens: str) -> None:
        """Take header buttons off the line, or put them back: ⋯, a click in each one's cell — the menu stays open between
        them —, then Esc. The change reaches every window and settings.json (`sidePanelHiddenButtons`).

        Args:
            *tokens: HEADER_ITEM_TOKENS words, clicked in this order.
        Returns:
            None (the menu closed).
        Raises:
            LookupError / WaitTimeout: As open_more_menu and header_item_cell, or when a click did not flip its cell.
        """
        menu = self.open_more_menu()
        try:
            for token in tokens:
                before = self.header_item_cell(menu, token).item_status
                self.header_item_cell(menu, token).click()
                wait_until(lambda t=token, was=before: self.header_item_cell(menu, t).item_status != was, 5.0,
                           what=f"the strip's {token} cell to flip")
        finally:
            Menu.dismiss_all(self.window.app)

    def open_more_menu(self) -> Menu:
        """Click ⋯ and wait for its menu (read once it stopped moving: the menu slides into place).

        Returns:
            The open menu.
        Raises:
            LookupError: When this build has no ⋯ button, or the panel is collapsed.
            WaitTimeout: When no menu opened.
        """
        btn = self.more_button()
        if btn is None:
            raise LookupError("the side panel has no ⋯ button (a build before the ⋯ menu shows each control as a "
                              "button, and a collapsed panel shows none)")
        before = Menu.open_hwnds(self.window.app)
        btn.click()
        menu = Menu.wait_new(self.window.app, before)
        menu.stable_items()
        return menu

    @staticmethod
    def more_item(menu: Menu, aid: str) -> MenuItem:
        """An item of the ⋯ menu (or one of its submenus) by its AutomationId — its TEXT changes with the state ("Dock on
        the right", "Card scope: LOCAL"), its id does not.

        Args:
            menu: The open menu level.
            aid: The AutomationId (MORE_ITEM_IDS, am.side.scope.<local|global>, am.side.sort.<token>).
        Returns:
            The item, read once the menu stopped moving.
        Raises:
            LookupError: When no item of that level has the id (the message lists the level's ids).
        """
        items = menu.stable_items()
        for it in items:
            if it.el.automation_id == aid:
                return it
        raise LookupError(f"no menu item {aid!r}; the menu: {[(i.name, i.el.automation_id) for i in items]}")

    def choose_more(self, *aids: str) -> None:
        """Walk the ⋯ menu by AutomationIds and choose the last: choose_more("am.side.scope", "am.side.scope.global").

        Every menu is closed (Esc) when a step fails, so the next step of a test starts from a closed menu.

        Args:
            *aids: The submenus' ids, then the command's.
        Returns:
            None (the menus closed; the command runs one dispatcher tick later — wait for its effect).
        Raises:
            LookupError / AssertionError / WaitTimeout: As open_more_menu, more_item, Menu.submenu and Menu.choose.
        """
        menu = self.open_more_menu()
        try:
            for aid in aids[:-1]:
                menu = menu.submenu(self.more_item(menu, aid).name)
            menu.choose(self.more_item(menu, aids[-1]).name)
        except Exception:
            Menu.dismiss_all(self.window.app)
            raise

    def scope(self) -> str:
        """LOCAL or GLOBAL.

        Read from the LOCAL / GLOBAL button on a build that has one, else from the count line, which names the scope
        ("… in this window" / "… across all windows") and needs no menu to be opened.

        Returns:
            "LOCAL", "GLOBAL", or "" when neither tells (a collapsed panel, the AI view's count line, a filter box the Search
            button hides, a list of only closed sessions — which are the whole computer's in either scope).
        """
        controls = self.controls()
        word = next((k.name for k in controls if k.role == "button" and k.name in ("LOCAL", "GLOBAL")), "")
        if word:
            return word
        # The count words: the filter box's ItemStatus on a build with the filters (SIDE_PANEL.md §2l), the count line's
        # text before them (count_line reads both).
        m = COUNT_RE.match(self.count_line())
        if m:
            return {"in this window": "LOCAL", "across all windows": "GLOBAL"}.get(m.group(3), "")
        return ""

    def set_scope(self, scope: str) -> None:
        """Put the card list on a scope: ⋯ ▸ Card scope ▸ LOCAL / GLOBAL, or a click on the old toggle when it differs.

        Args:
            scope: "LOCAL" or "GLOBAL".
        Returns:
            None, once scope() reads it.
        Raises:
            ValueError: For another word.
            WaitTimeout: When the scope did not change.
        """
        if scope not in ("LOCAL", "GLOBAL"):
            raise ValueError(f"no such scope: {scope!r}")
        if self.more_button() is not None:
            self.choose_more(MORE_ITEM_IDS["scope"], f"am.side.scope.{scope.lower()}")
        elif self.scope() != scope:
            self.button(self.scope()).click()
        wait_until(lambda: self.scope() == scope, 5.0, what=f"the panel's scope {scope}", describe=self.count_line)

    def toggle_scope(self) -> str:
        """Switch LOCAL <-> GLOBAL (the ⋯ menu's Card scope, or the old toggle).

        Returns:
            The new scope.
        Raises:
            LookupError: When the scope cannot be read.
            WaitTimeout: When it did not change.
        """
        before = self.scope()
        if not before:
            raise LookupError("the panel's scope cannot be read (collapsed, or the AI view's count line)")
        after = "GLOBAL" if before == "LOCAL" else "LOCAL"
        self.set_scope(after)
        return after

    def flip_dock(self) -> str:
        """Dock the panel on the other side: ⋯ ▸ Dock on the right / left, or the old ⇄ button.

        Returns:
            The new side ("left" / "right").
        Raises:
            WaitTimeout: When the panel did not move.
        """
        before = self.dock_side()
        want = "right" if before == "left" else "left"
        if self.more_button() is not None:
            self.choose_more(MORE_ITEM_IDS["dock"])
        else:
            self.button("⇄").click()
        return wait_until(lambda: (lambda s: s if s == want else None)(self.dock_side()), 5.0,
                          what=f"the panel docked {want}", describe=self.dock_side)

    def settings_card(self) -> Optional[uia.Element]:
        """The settings card's title text while the card is on screen in this window — over the tab (⋯ ▸ Settings) or
        over the Agent Manager page (its ⚙) alike; a closed card, or one left open on a page that is not shown, is out
        of the tree.

        Returns:
            The title element, or None.
        """
        return self.window.content().find(role="text", name=SETTINGS_CARD_TITLE)

    def settings_button(self, name: str) -> uia.Element:
        """One of the open settings card's buttons by its words ("Cancel", "Save", a top tab's name).

        Args:
            name: The button's name.
        Returns:
            The button.
        Raises:
            LookupError: When no such button is on screen, or more than one (another surface's button of that name would
                make the click ambiguous).
        """
        found = self.window.content().find_all(role="button", name=name)
        if len(found) != 1:
            raise LookupError(f"{len(found)} buttons named {name!r} in the window (the settings card must show exactly one)")
        return found[0]

    def open_settings(self) -> uia.Element:
        """⋯ ▸ Settings (a build of 2026-11-20 or later): the Agent Manager's settings card over the tab on screen — or,
        on the Agent Manager page, the page's own card.

        Returns:
            The card's title element, once it shows.
        Raises:
            LookupError: As choose_more (a build without the item: no 'am.side.settings' in the menu).
            WaitTimeout: When no card showed.
        """
        self.choose_more(MORE_ITEM_IDS["settings"])
        return wait_until(self.settings_card, 10.0, what="the settings card")

    def open_sessions(self, timeout_s: float = 20.0):
        """⋯ ▸ Sessions… (a build of 2026-11-24 or later): the Sessions browser over the whole window — the tab row ▾ menu's
        item, copied right above Settings (SIDE_PANEL.md §2i "Sessions…"). Unlike SessionsPage.open (the Agent Manager
        toolbar's "Sessions"), it opens the page from where the window is: over a tab, the tab stays selected under it.

        Args:
            timeout_s: How long the page may take to show (its build is deferred; its rows render after a gather).
        Returns:
            The window's SessionsPage, once its Back button shows.
        Raises:
            LookupError: As choose_more (a build without the item: no 'am.side.sessions' in the menu).
            WaitTimeout: When the app never logged `[nav] sessions-page shown`, or the page never showed.
        """
        page = self.window.sessions
        mark = self.window.app.profile.hooks.mark()
        self.choose_more(MORE_ITEM_IDS["sessions"])
        # The nav line pairs the open with this choice (a page already shown before the mark would not satisfy it).
        self.window.app.profile.hooks.wait(r"\[nav\] sessions-page shown", since=mark, timeout_s=timeout_s)
        wait_until(page.showing, timeout_s, what="the Sessions page")
        return page

    def sum_on(self) -> bool:
        """Whether Sum is on (the summary shows under the cards).

        Returns:
            Its toggle state.
        """
        return self.button("Sum").toggle_state == 1

    def set_sum(self, on: bool) -> None:
        """Turn Sum on or off.

        Args:
            on: The wanted state.
        Returns:
            None.
        """
        if self.sum_on() != on:
            self.button("Sum").click()
            wait_until(lambda: self.sum_on() == on, 5.0, what=f"Sum {'on' if on else 'off'}")

    def count_line(self) -> str:
        """The count line's words ('2 sessions in this window', '1 of 3 sessions …').

        A build with the filters (SIDE_PANEL.md §2l, 2026-11-08) shows no count line in card mode (the user's "replaced by
        a row only shown when filter is on"): the same words are the filter box's ItemStatus, read first. An older build
        shows them as the count line's text, read second.

        Returns:
            The words ("" when absent: a collapsed panel, the AI view, whose count line says something else, or a filter box
            the Search button hides, SIDE_PANEL.md §2w).
        """
        controls = self.controls()
        box = next((k for k in controls if k.automation_id == FILTER_BOX_ID), None)
        if box is not None and COUNT_RE.match(box.item_status):
            return box.item_status
        return next((k.name for k in controls if k.role == "text" and COUNT_RE.match(k.name)), "")

    def funnel(self) -> Optional[uia.Element]:
        """The header's filter button (the funnel, SIDE_PANEL.md §2l).

        Returns:
            The button, or None on a build before the filters and while the panel is collapsed.
        """
        return next((k for k in self.controls() if k.automation_id == FUNNEL_ID), None)

    def filter_chips(self) -> list[str]:
        """The chips row's words, left to right (SIDE_PANEL.md §2l): one per filter, e.g. ['Agentmaster', 'Running'].

        Returns:
            The chips' words ([] while no filter narrows the list, and on a build before the filters).
        """
        chips = [k for k in self.controls() if k.automation_id.startswith(CHIP_ID_PREFIX) and not k.automation_id.endswith(CHIP_PART_SUFFIXES)]
        return [k.name for k in sorted(chips, key=lambda k: (k.rect[1], k.rect[0]))]

    def pause_link(self) -> Optional[uia.Element]:
        """The chips row's 'Pause filter' / 'Resume filter' link (SIDE_PANEL.md §2l).

        Returns:
            The link (its name says which click it is), or None while the row is hidden and on a build before 2026-11-12.
        """
        return next((k for k in self.controls() if k.automation_id == PAUSE_LINK_ID), None)

    def filter_paused(self) -> bool:
        """Whether NOTHING in the chips row applies: the row is paused, or every chip was switched off one by one.

        Returns:
            True while the link reads 'Resume filter' (its ItemStatus is 'paused'); False while it reads 'Pause filter',
            while the row is hidden, and on a build before 2026-11-12.
        """
        link = self.pause_link()
        return link is not None and link.item_status == "paused"

    def chip_toggle(self, kind: str) -> uia.Element:
        """The body of one chip: the button whose click switches that filter off and on again.

        Args:
            kind: The chip's id word: 'folder.0' (the first folder chip), 'state', 'tag', 'draft', 'unread', 'pinned',
                'favorite', 'active' or 'text'.
        Returns:
            The button; its ItemStatus is 'paused' while that filter is off.
        Raises:
            LookupError: When the row holds no such chip (or the build predates the chips' toggles).
        """
        wanted = f"{CHIP_ID_PREFIX}{kind}.toggle"
        for k in self.controls():
            if k.automation_id == wanted:
                return k
        raise LookupError(f"no chip toggle {wanted}")

    def paused_chips(self) -> list[str]:
        """The id words of the chips whose filter is OFF (dimmed), left to right: e.g. ['state', 'text'].

        Returns:
            The kinds ([] when every chip applies, while the row is hidden, and on a build before 2026-11-12).
        """
        toggles = [k for k in self.controls() if k.automation_id.startswith(CHIP_ID_PREFIX) and k.automation_id.endswith(".toggle") and k.item_status == "paused"]
        return [k.automation_id[len(CHIP_ID_PREFIX):-len(".toggle")] for k in sorted(toggles, key=lambda k: (k.rect[1], k.rect[0]))]

    def stats_circles(self) -> dict[str, tuple[int, str]]:
        """The stats line's circles, left to right (SIDE_PANEL.md §2s): each circle's token -> (its count, its ItemStatus).

        A state's token is its By State token ('running', 'waiting', 'approval', 'error', 'idle', 'done'); its status is
        'checked' (picked, the state filter applying), 'checked; paused' (picked, the filter paused or its chip off), 'left
        out' / 'left out; paused' (its ⊘: a build of 2026-12-05 or later), 'not listed' (dimmed: the state filter applies and
        does not pick it) or ''. The closed circle's token is 'closed'; its status reads the same since the Closed tabs row (a
        build of 2026-12-24 or later) and is always '' before it. The queue's circle ('queued', a build of 2026-12-25 or later)
        counts sessions the other circles count too: leave it out of a sum. A state with no session has no circle unless it is
        picked or left out.

        Returns:
            The circles in screen order (a dict keeps insertion order); a count that could not be read from the name is -1.
            {} on a build before the stats row, while the panel is collapsed, and in AI mode (the row is hidden there).
        """
        found = [k for k in self.controls() if k.automation_id.startswith(STATS_ID_PREFIX)]
        circles: dict[str, tuple[int, str]] = {}
        for k in sorted(found, key=lambda k: (k.rect[1], k.rect[0])):
            m = STATS_COUNT_RE.search(k.name)
            circles[k.automation_id[len(STATS_ID_PREFIX):]] = (int(m.group(1)) if m else -1, k.item_status)
        return circles

    def stats_count(self) -> str:
        """The stats line's count words (SIDE_PANEL.md §2s): '12 sessions', or '7 of 12' while a filter is picked or typed.

        Returns:
            The words; "" while the row is hidden (a collapsed panel, AI mode, a panel whose first list update has not run).
        """
        return next((k.name for k in self.controls() if k.automation_id == STATS_COUNT_ID), "")

    def stats_circle(self, token: str) -> uia.Element:
        """One circle's button, to click (a click toggles its value in By State, after the app's double-click guard: leave
        more than the system's double-click time between two clicks on the row).

        Args:
            token: The state's By State token ('running', 'waiting', 'approval', 'error', 'idle', 'done'), 'closed' for the
                closed sessions' circle (the Closed tabs row's: it never moves the header's Closed toggle), or 'queued' for the
                queue's (By Queue's Queued row).
        Returns:
            The button (its name '<State>, N sessions', its ItemStatus as stats_circles reads it).
        Raises:
            LookupError: When the row shows no circle for that value (no session in it, not picked and not left out), or on a
                build before the stats row. For 'closed' also on a build before 2026-12-24, whose closed circle is no button:
                read it through stats_circles there.
        """
        wanted = f"{STATS_ID_PREFIX}{token}"
        for k in self.controls():
            if k.automation_id == wanted and k.role == "button":
                return k
        raise LookupError(f"no stats circle {wanted}")

    def filter_box(self) -> uia.Element:
        """The filter box.

        Returns:
            The edit.
        Raises:
            LookupError: When absent: the panel is collapsed, or the Search button hides the box (show_search).
        """
        for k in self.controls():
            if k.role == "edit" and k.name == "filter sessions":
                return k
        raise LookupError("no filter box")

    def dock_side(self) -> str:
        """Which side of the window the panel sits on.

        Returns:
            "left" or "right" ("" when collapsed).
        """
        band = self.band()
        if band is None:
            return ""
        wx, _, ww, _ = self.window.rect()
        return "left" if (band[0] + band[1]) / 2 < wx + ww / 2 else "right"

    def collapsed(self) -> bool:
        """Whether the panel is collapsed to its strip.

        Returns:
            True when collapsed (no + button shows).
        """
        return self.plus() is None

    def collapse(self) -> None:
        """Collapse the panel (⋯ ▸ Collapse the side panel, or the old « button) and wait for the strip.

        Returns:
            None.
        Raises:
            WaitTimeout: When the panel stayed expanded.
        """
        if self.more_button() is not None:
            self.choose_more(MORE_ITEM_IDS["collapse"])
        else:
            self.button("«").click()
        wait_until(self.collapsed, 5.0, what="the panel collapsed")

    def strip_button(self) -> Optional[uia.Element]:
        """The collapsed panel's way back — the strip's chevron, or the leather card on a 2026-11-20 build (the whole card
        is the button): by its AutomationId (STRIP_ID), else — 0.8.0 — by its glyph (» while docked left; the header's own
        chevron is gone while collapsed, so the glyph is unambiguous then).

        Returns:
            The button, or None while the panel is expanded.
        """
        kids = self.window.content_children()
        by_id = next((k for k in kids if k.role == "button" and k.automation_id == STRIP_ID), None)
        if by_id is not None:
            return by_id
        if self.plus(kids) is not None:
            return None  # expanded: a chevron in the content is the header's own collapse button
        return next((k for k in kids if k.role == "button" and k.name in ("»", "«")), None)

    def expand(self) -> None:
        """Click the collapsed strip's chevron and wait for the panel.

        Returns:
            None.
        Raises:
            WaitTimeout: When there is no chevron or the panel stayed collapsed.
        """
        chevron = wait_until(self.strip_button, 5.0, what="the collapsed strip's chevron")
        chevron.click()
        wait_until(lambda: not self.collapsed(), 5.0, what="the panel expanded")

    def strip_hidden(self) -> Optional[bool]:
        """Whether the collapsed strip is hidden right now (SIDE_PANEL.md §2m: it hides itself and shows while the
        pointer is within 40 px of it). Read off the chevron's ItemStatus: UI Automation reports no opacity.

        Returns:
            True while hidden, False while it shows; None while the panel is expanded (no chevron). On a build from
            before the auto-hide the status is always empty, so this reads False whenever the panel is collapsed.
        """
        chevron = self.strip_button()
        if chevron is None:
            return None
        return chevron.item_status == STRIP_HIDDEN_STATUS

    def wait_strip(self, hidden: bool, timeout_s: float = 5.0) -> None:
        """Wait until the collapsed strip is hidden, or shows.

        Args:
            hidden: The state to wait for (True = hidden).
            timeout_s: How long it may take. A hide after a collapse takes the app's 1.5 s linger plus its 0.2 s watch.
        Returns:
            None.
        Raises:
            WaitTimeout: When the strip did not get there (the message says what it read last; None = the panel is
                expanded).
        """
        wait_until(lambda: self.strip_hidden() is hidden, timeout_s,
                   what=f"the collapsed strip {'hidden' if hidden else 'shown'}", describe=self.strip_hidden)

    # ---- the cards --------------------------------------------------------------------------------

    def _card_texts(self) -> tuple[list[uia.Element], list[uia.Element]]:
        """The texts in the cards' ScrollViewer, the list's own apart from the stand-in's (SIDE_PANEL.md §2x).

        The stand-in hangs in the same ScrollViewer, after the rows. Its texts begin with its title's, the first one with an id of
        TAB_CARD_ID_PREFIX, and go on until a list card's title follows or the tree ends.

        Returns:
            (the list's texts, the stand-in's), each in tree order; ([], []) while the panel is collapsed.
        """
        view = self.cards_view()
        own: list[uia.Element] = []
        stand_in: list[uia.Element] = []
        if view is None:
            return own, stand_in
        in_stand_in = False
        for _, el in view.walk(max_depth=8):
            if el.role != "text" or not el.name:
                continue
            if el.automation_id.startswith(TAB_CARD_ID_PREFIX):
                in_stand_in = True
            elif el.automation_id.startswith(CARD_ID_PREFIX):
                in_stand_in = False
            (stand_in if in_stand_in else own).append(el)
        return own, stand_in

    def tab_card(self) -> Optional[TabCard]:
        """The stand-in for the card of the tab on screen (SIDE_PANEL.md §2x; a build of 2026-12-26 or later).

        Returns:
            The card, its `place` saying where it stands. None while the tab's own card shows whole in the list, while the tab on
            screen has no session, with ⌖ off, and on an older build.
        """
        _, texts = self._card_texts()
        if not texts:
            return None
        arrow = next((el for el in texts if el.automation_id == TAB_CARD_ARROW_ID), None)
        state = next((el.name for el in texts if el.name in STATE_WORDS), "")
        place = "on top" if arrow is None else TAB_CARD_PLACES.get(arrow.name, "")
        return TabCard(texts[0], texts[0].name, state, [el.name for el in texts if el is not arrow], place)

    def cards(self) -> list[PanelCard]:
        """The visible cards of the list, top to bottom.

        Returns:
            The cards (realized ones only: the list is virtualized). The stand-in for the tab's card is not one of them
            (tab_card).
        """
        texts, _ = self._card_texts()
        cards: list[PanelCard] = []
        for i, el in enumerate(texts):
            if el.name in STATE_WORDS and i > 0:
                title_el = texts[i - 1]
                if cards and cards[-1].texts and cards[-1].texts[-1] == title_el.name:
                    cards[-1].texts.pop()
                cards.append(PanelCard(title_el, title_el.name, el.name, [title_el.name, el.name]))
            elif cards:
                cards[-1].texts.append(el.name)
        return cards

    def titles(self) -> list[str]:
        """The visible cards' titles, top to bottom: the OPEN sessions' (a closed one's label is no state word —
        closed_titles).

        Returns:
            The titles.
        """
        return [c.title for c in self.cards()]

    def closed_titles(self) -> list[str]:
        """The titles of the visible CLOSED cards, top to bottom (SIDE_PANEL.md §2r; a build of 2026-11-23 or later): the title
        texts whose ItemStatus starts with "closed".

        Returns:
            The titles ([] while the list holds no closed session, and while the panel is collapsed).
        """
        view = self.cards_view()
        if view is None:
            return []
        return [el.name for _, el in view.walk(max_depth=8)
                if el.role == "text" and el.automation_id.startswith(CARD_ID_PREFIX) and el.item_status.split("; ")[0] == "closed"]

    def card(self, title: str) -> PanelCard:
        """A card by its title.

        Args:
            title: The session's title.
        Returns:
            The card.
        Raises:
            LookupError: When it is not shown.
        """
        for c in self.cards():
            if c.title == title:
                return c
        raise LookupError(f"no side-panel card {title!r}; cards: {self.titles()}")

    def wait_card(self, title: str, state: Optional[str] = None, timeout_s: float = 15.0) -> PanelCard:
        """Wait for a card (optionally showing a state word).

        Args:
            title: The session's title.
            state: The state word it must show (None = any).
            timeout_s: How long.
        Returns:
            The card.
        Raises:
            WaitTimeout: When it never showed so.
        """
        def found():
            """One look at the cards.

            Returns:
                The card or None.
            """
            return next((c for c in self.cards() if c.title == title and (state is None or c.state == state)), None)

        return wait_until(found, timeout_s, what=f"side-panel card {title!r} {state or ''}".strip(),
                          describe=lambda: [(c.title, c.state) for c in self.cards()])

    # ---- the summary ------------------------------------------------------------------------------

    def summary_texts(self) -> list[str]:
        """The texts of the summary under the cards (Sum on): the session's title first.

        Returns:
            The texts ([] with Sum off or nothing to show).
        """
        kids = self.window.content_children()
        view = self.cards_view(kids)
        if view is None:
            return []
        band = view.rect[0], view.rect[0] + view.rect[2]
        bottom = view.rect[1] + view.rect[3]
        out = []
        for k in kids:
            if not (band[0] <= k.center[0] < band[1]) or k.rect[1] < bottom:
                continue
            if k.role == "text" and k.name:
                out.append(k.name)
            elif k.role == "pane":
                out.extend(k.texts(max_depth=6))
        return out

    def summary_title(self) -> str:
        """The title of the session the summary shows.

        Returns:
            The title ("" when none).
        """
        texts = self.summary_texts()
        return texts[0] if texts else ""

    # ---- the + card -------------------------------------------------------------------------------

    def open_launcher(self) -> "LauncherCard":
        """Click + and return the launcher card.

        Returns:
            The LauncherCard.
        Raises:
            WaitTimeout: When it did not open.
        """
        self.window.focus()
        plus = self.plus()
        if plus is None:
            raise LookupError("the panel is collapsed: no + button")
        plus.click()
        card = LauncherCard(self.window)
        wait_until(card.is_open, 5.0, what="the + launcher card")
        return card


class LauncherCard:
    """The + launcher card (an in-window Popup with the Agent Manager's launch row).

    Attributes:
        window: The MainWindow.
        rows: Its MESSAGE and TITLE rows (a build of 2026-12-25 or later; rows.shown() says whether they are there).
    """

    def __init__(self, window) -> None:
        """Bind to a window.

        Args:
            window: The MainWindow.
        Returns:
            None.
        """
        from .launchdialogs import OpeningRows  # here: launchdialogs reads this module too
        self.window = window
        self.rows = OpeningRows("am.launcher", self.element)

    def popups(self) -> list[uia.Element]:
        """The content's in-window popups.

        Returns:
            The `window 'Popup'` elements.
        """
        return [k for k in self.window.content_children() if k.role == "window" and k.class_name == "Popup"]

    def element(self) -> Optional[uia.Element]:
        """The card (the popup holding the folder box and the Launch button).

        Returns:
            The element, or None when closed.
        """
        for p in self.popups():
            if p.find(role="edit", name="working directory (the M axis)", max_depth=3) is not None:
                return p
        return None

    def is_open(self) -> bool:
        """Whether the card shows.

        Returns:
            True while open.
        """
        return self.element() is not None

    def box(self) -> uia.Element:
        """The card's folder box.

        Returns:
            The edit.
        Raises:
            LookupError: When the card is closed.
        """
        card = self.element()
        if card is None:
            raise LookupError("the + card is closed")
        return card.find(role="edit", name="working directory (the M axis)", max_depth=3)

    def launch_button(self) -> uia.Element:
        """The card's Launch button.

        Returns:
            The button.
        Raises:
            LookupError: When the card is closed.
        """
        from .manager import LAUNCH_NAMES
        card = self.element()
        if card is None:
            raise LookupError("the + card is closed")
        for el in card.find_all(role="button", max_depth=3):
            # The launcher panel's shells read "Open <profile>" / "Create & Open <profile>", and a typed first message makes a
            # Claude launch read "Launch & send" (LaunchButtonLabel).
            if (el.name in LAUNCH_NAMES or el.name in ("Launch & send", "Create, launch & send")
                    or el.name.startswith("Open ") or el.name.startswith("Create & Open ")):
                return el
        raise LookupError("the + card has no Launch button")

    # ---- the launcher panel (a build of 2026-11-14 or later) ----------------------------------------------------------

    def kind_chip(self) -> uia.Element:
        """The kind chip (`#am.launcher.kind`): its name says what Launch starts ("What to launch: Claude").

        Returns:
            The button.
        Raises:
            LookupError: When the card is closed or has no chip (a build before the launcher panel).
        """
        card = self.element()
        if card is None:
            raise LookupError("the + card is closed")
        chip = card.find(aid="am.launcher.kind", max_depth=4)
        if chip is None:
            raise LookupError("the card has no kind chip (a build before the launcher panel?)")
        return chip

    def kind(self) -> str:
        """What the kind chip names ("Claude", "Codex", or a profile's name).

        Returns:
            The words after "What to launch: " ("" when the chip has another name).
        """
        name = self.kind_chip().name
        prefix = "What to launch: "
        return name[len(prefix):] if name.startswith(prefix) else ""

    def pick_kind(self, name: str) -> None:
        """Open the kind chip's menu and pick an entry (a profile inside a folder: pick the folder's entries yourself).

        Args:
            name: The entry ("Claude", "Codex", "Windows PowerShell", …).
        Returns:
            None (the chip names the pick when this returns).
        Raises:
            WaitTimeout: When the menu did not open or the chip did not change.
        """
        from .menus import Menu
        before = Menu.open_hwnds(self.window.app)
        self.kind_chip().click()
        menu = Menu.wait_new(self.window.app, before)
        menu.choose(name)
        wait_until(lambda: self.kind() == name, 5.0, what=f"the kind chip to name {name!r}")

    def pills(self) -> list[uia.Element]:
        """Every MODEL / PRESET pill on screen, in order (buttons whose AutomationId starts with am.launcher.model. or
        am.launcher.preset.).

        Returns:
            The pills ([] while the rows are hidden: Codex, a shell, or a session id in the box).
        """
        card = self.element()
        if card is None:
            return []
        return [el for el in card.find_all(role="button", max_depth=4)
                if el.automation_id.startswith("am.launcher.model.") or el.automation_id.startswith("am.launcher.preset.")]

    def lit_pill(self) -> Optional[uia.Element]:
        """The lit pill (ItemStatus "selected"): what a plain Launch starts a new Claude session with.

        Returns:
            It, or None (no pill on screen).
        """
        return next((p for p in self.pills() if p.item_status == "selected"), None)

    def folder_list(self) -> Optional[uia.Element]:
        """The folder list under the box.

        Returns:
            Its popup, or None when closed.
        """
        for p in self.popups():
            if any(t == "Browse…" for t in p.texts(max_depth=4)):
                return p
        return None

    def folder_list_texts(self) -> list[str]:
        """The folder list's texts (sections and rows).

        Returns:
            The texts ([] when closed).
        """
        lst = self.folder_list()
        return lst.texts(max_depth=6) if lst is not None else []

    def type_folder(self, folder: str) -> None:
        """Replace the box's text by typing.

        Args:
            folder: The path.
        Returns:
            None.
        """
        inputs.keys("ctrl+a")
        inputs.type_text(str(folder), delay_s=0.002)
        wait_until(lambda: self.box().value == str(folder), 5.0, what="the folder in the + card's box")

    def launch(self) -> None:
        """Click Launch.

        Returns:
            None.
        """
        self.launch_button().click()
        time.sleep(0.2)
