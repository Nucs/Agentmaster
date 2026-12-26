"""The fleet side panel (doc/agentmaster/flows/02-side-panel.md, SP).

The panel is read through its header buttons, its count line, its cards (title + state word) and the summary
under them; it is driven with real clicks, hovers and keys.
"""
import re
import time

import pytest

from amdriver import inputs, uia
from amdriver.session import wait_new_session, wait_until_no_claude
from amdriver.ui.dialogs import Dialog
from amdriver.ui.launchdialogs import fork_from, new_session_from
from amdriver.ui.menus import Menu
from amdriver.ui.sessions import SEARCH_BOX
from amdriver.ui.sidepanel import (BACK_ID, FILTER_BOX_ID, FORWARD_ID, HEADER_ORDER, MORE_ITEM_IDS, MORE_ITEM_ORDER, ORDER_TOKENS,
                                   SEARCH_ID, SETTINGS_TAB_NAMES)
from amdriver.waits import hold_true, wait_until

SHELL = "Administrator: Windows PowerShell"


@pytest.mark.p0
@pytest.mark.flow("SP-01")
def test_panel_lists_this_windows_sessions(am, s2):
    """SP-01 phases 1, 3 and 4: the cards and the count line; a card follows its session's state; GLOBAL.

    Args:
        am: The app.
        s2: F-S2.
    """
    a, b = s2
    panel = am.window.side_panel
    wait_until(lambda: sorted(panel.titles()) == ["t1", "t2"], 10, what="both cards", describe=panel.titles)
    assert panel.count_line() == "2 sessions in this window"
    # The cards follow the registry within a refresh (edits at least 500 ms apart): t2's turn just ended.
    panel.wait_card("t1", state="waiting-for-you", timeout_s=5)
    panel.wait_card("t2", state="waiting-for-you", timeout_s=5)
    assert panel.scope() == "LOCAL"
    # 3. The state follows: a held turn reads running, then waiting-for-you again.
    a.ask('hold it [[mock say "busy"; hold g; reply "done"]]', wait="sent")
    am.mock.wait_holding("g", timeout_s=30)
    panel.wait_card("t1", state="running", timeout_s=20)
    am.mock.release("g")
    panel.wait_card("t1", state="waiting-for-you", timeout_s=30)
    # 4. GLOBAL: every window's sessions (one window here), and the count line says so.
    assert panel.toggle_scope() == "GLOBAL"
    wait_until(lambda: re.match(r"^2 sessions across all windows", panel.count_line()), 5,
               what="the GLOBAL count line", describe=panel.count_line)
    assert panel.toggle_scope() == "LOCAL"


@pytest.mark.p0
@pytest.mark.flow("SP-02")
def test_follow_peek_and_jump(am, s2):
    """SP-02 phases 1–4: the summary follows the selected tab; a card click peeks (the tab stays); a click into
    the terminal snaps back; a card double-click jumps to its tab.

    Args:
        am: The app.
        s2: F-S2.
    """
    a, b = s2
    w = am.window
    panel = w.side_panel
    a.select()
    wait_until(lambda: panel.summary_title() == "t1", 10, what="the summary on t1", describe=panel.summary_texts)
    titles_before = w.tabs.titles()
    panel.card("t2").click()
    wait_until(lambda: panel.summary_title() == "t2", 10, what="the peek on t2", describe=panel.summary_texts)
    assert w.tabs.selected().title == "t1" and w.tabs.titles() == titles_before
    w.terminal.focus()
    wait_until(lambda: panel.summary_title() == "t1", 10, what="the summary back on t1", describe=panel.summary_texts)
    panel.card("t2").double_click()
    w.tabs.wait_selected("t2")


@pytest.mark.p1
@pytest.mark.flow("SP-02")
def test_card_context_menu(am, s1):
    """SP-02 phase 5: right-clicking a card opens the board card's session menu.

    Args:
        am: The app.
        s1: F-S.
    """
    w = am.window
    before = Menu.open_hwnds(am)
    w.side_panel.card("t1").right_click()
    menu = Menu.wait_new(am, before)
    names = [n.rstrip("…") for n in menu.names()]  # the two launch lines end in "…" on a build since 2026-12-25 (TCM-14)
    for item in ("Jump to Tab", "Move to Idle/Done", "Rename (F2)", "Tags", "Copy", "Show Transcript",
                 "Open New Session Here", "Restart session", "Fork session", "Close"):
        assert item in names, names
    menu.close()


@pytest.mark.p1
@pytest.mark.flow("SP-02")
@pytest.mark.needs_fix("SP-K3")
def test_card_menu_keeps_the_peek(am, s2):
    """SP-02 phase 8 + E8 (SP-K3's fix, 2026-10-24): closing a card's right-click menu keeps that card selected —
    with Esc, with a click outside the menu, and with one of its commands (Move to Idle/Done); a click into the
    terminal still ends the peek. On 0.8.0 the menu handed the keyboard back to the terminal as it closed, the
    terminal's GotFocus ended the peek, and the focused tab's card was selected again (with ⌖ on, the list scrolled to
    it — two cards here, so only the selection is read).

    The app names how each hand-back arrived (`[sidepanel] focus came back to the terminal from <origin>, …`):
    printed for the record, since WinUI's source says "nowhere" (the closing menu moves focus off its own content
    first) and only a real build can confirm it. At least one such line must appear: without it the menus never handed
    focus to the terminal, and this test did not exercise SP-K3's path.

    Args:
        am: The app.
        s2: F-S2 (t1 and t2 in one window).
    """
    a, b = s2
    w = am.window
    panel = w.side_panel
    a.select()
    # The keyboard in t1's terminal first: the menu gives focus back to whatever held it when it opened, and only a
    # return INTO the terminal is the path under test (a real click — it also makes the summary follow t1).
    w.terminal.focus()
    wait_until(lambda: panel.summary_title() == "t1", 10, what="the summary on t1", describe=panel.summary_texts)
    mark = am.profile.hooks.mark()

    def open_menu_on_t2() -> Menu:
        """Right-click t2's card: its menu opens, and the right-click itself peeks at t2 (like a click).

        Returns:
            The open menu.
        """
        before = Menu.open_hwnds(am)
        panel.card("t2").right_click()
        menu = Menu.wait_new(am, before)
        wait_until(lambda: panel.summary_title() == "t2", 10, what="the right-click's peek on t2",
                   describe=panel.summary_texts)
        return menu

    # 1. Esc (Menu.close presses it).
    open_menu_on_t2().close()
    hold_true(lambda: panel.summary_title() == "t2", 2.0, what="t2 still selected after Esc closed its menu",
              describe=panel.summary_texts)
    # 2. A click outside the menu, on the card list's empty area below the two cards: the popup root takes that press (it
    # reaches no element). It was the count line until the filters (SIDE_PANEL.md §2l) took that line off the screen while
    # no filter is on; the empty list area is as inert a target (no card, no control, nothing that takes focus).
    open_menu_on_t2()
    view = panel.cards_view()
    assert view is not None, "the card list's ScrollViewer is not in the tree"
    inputs.click(view.rect[0] + view.rect[2] - 12, view.rect[1] + view.rect[3] - 12)
    wait_until(lambda: not Menu.open_hwnds(am), 5, what="the click outside closes the menu")
    hold_true(lambda: panel.summary_title() == "t2", 2.0, what="t2 still selected after a click outside closed its menu",
              describe=panel.summary_texts)
    # 3. A command: the user's own report ("Move to Idle/Done" selected the top card and jumped the list there).
    open_menu_on_t2().choose("Move to Idle/Done")
    panel.wait_card("t2", state="idle", timeout_s=10)
    hold_true(lambda: panel.summary_title() == "t2", 2.0, what="t2 still selected after Move to Idle/Done",
              describe=panel.summary_texts)
    assert w.tabs.selected().title == "t1"  # the menus never switched the tab
    kept = am.profile.hooks.find(r"\[sidepanel\] focus came back to the terminal from (.*?), not by a click", since=mark)
    for line in kept:
        print("SP-K3: focus came back from " + line.group(1))
    assert kept, "no kept-peek line in hooks.log: no menu handed focus back to the terminal"
    # 4. A click into the terminal ends the peek.
    w.terminal.focus()
    wait_until(lambda: panel.summary_title() == "t1", 10, what="the peek ended by a click into the terminal",
               describe=panel.summary_texts)


@pytest.mark.p1
@pytest.mark.flow("SP-02")
@pytest.mark.needs_fix("TCM-F2")
def test_card_menu_close_line_closes_the_cards_tab(am, s2):
    """SP-02 phase 11: a click on the Close line of a card's menu closes THAT card's tab, like its Close Tab — the same
    question first — and leaves the tab on screen (t1) alone.

    No published release holds the line's own click (2026-12-24): needs_fix("TCM-F2").

    Args:
        am: The app.
        s2: F-S2 (t1 and t2 in one window).
    """
    a, b = s2
    w = am.window
    a.select()
    mark = am.profile.hooks.mark()
    before = Menu.open_hwnds(am)
    w.side_panel.card("t2").right_click()
    Menu.wait_new(am, before).click_line("Close")
    Dialog.wait(am, title="Close session?").press("Close")
    w.tabs.wait_gone("t2")
    am.profile.hooks.wait(rf"\[nav\] session menu: the Close line's own click {b.short}", since=mark)
    am.profile.hooks.wait(rf"\[nav\] session-menu close this {b.short}", since=mark)
    wait_until_no_claude(am, b)
    assert w.tabs.selected().title == "t1" and a.running()
    assert am.profile.session(b.id) is not None  # kept, resumable from Sessions


@pytest.mark.p1
@pytest.mark.flow("SP-03")
@pytest.mark.needs_fix("SP-F9")
@pytest.mark.am_settings(sidePanelSplitFraction=0.25, boardSort="newest")
def test_the_tabs_card_stays_in_view(am):
    """SP-03 phases 1–6 (SP-F9, the user's request of 2026-12-26: "When user changes the selected tab, the cards in sidemenu needs
    to scroll to the selected to have it in view", and their four picks; SIDE_PANEL.md §2x; written 2026-12-26, never run): a tab
    change takes the list to the new tab's card, which comes to rest a third of the way down; a card that already shows whole
    moves nothing; a card scrolled out of view stands in at the edge it left by, and a click on it goes back to its place; a
    double-click on a card moves nothing; a card that the typed text hides stands on top of the list; ⌖ off ends all of it, and ⌖
    on takes the list to the tab's card at once. (The light on the card has no element: UI Automation cannot say it came on.)

    Six sessions under NEWEST, so t6's card is the first and t1's the last and no turn re-sorts them, in a list between three and
    four cards tall: the settings give the cards a quarter of the panel.

    Args:
        am: The app.
    """
    w = am.window
    panel = w.side_panel
    hooks = am.profile.hooks
    sessions = {f"t{n}": am.launch(f"t{n}", prompt=None) for n in range(1, 7)}

    def rows() -> dict[str, int]:
        """Where the cards on screen are.

        Returns:
            Each card's title -> how far below the list's top edge its title starts, in px.
        """
        top = panel.cards_view().rect[1]
        return {c.title: c.title_el.rect[1] - top for c in panel.cards() if c.title_el.visible}

    def at_rest() -> dict[str, int]:
        """Wait until the list stands still: no card moved for 0.7 s, which is longer than a glide takes to start.

        Returns:
            rows() then.
        Raises:
            WaitTimeout: When it kept moving.
        """
        seen, since = rows(), time.monotonic()

        def still() -> bool:
            """One look at the list.

            Returns:
                True once nothing has moved for 0.7 s.
            """
            nonlocal seen, since
            now = rows()
            if now != seen:
                seen, since = now, time.monotonic()
            return time.monotonic() - since >= 0.7

        wait_until(still, 10, what="the card list at rest", describe=rows)
        return seen

    def tab_card_line(title: str, words: str, since: int) -> None:
        """Wait for the app's line about one tab change.

        Args:
            title: The session whose tab was selected.
            words: A regex of what the line says about its card.
            since: A hooks.log mark taken before the change.
        Returns:
            None.
        Raises:
            WaitTimeout: When it never came.
        """
        hooks.wait(rf"\[sidepanel\] tab card {sessions[title].short}: {words}", since=since)

    wait_until(lambda: list(rows())[:2] == ["t6", "t5"], 10, what="the newest cards first", describe=rows)
    seen = at_rest()
    lead, stride = seen["t6"], seen["t5"] - seen["t6"]  # where a title starts in its row, and how high a row is
    view_h = panel.cards_view().rect[3]
    assert 3.0 <= view_h / stride <= 3.9, ("the phases below need a list between 3 and 3.9 cards tall", view_h, stride)

    # 1. The fourth card is below the view: the list glides until it stands a third of the way down.
    mark = hooks.mark()
    w.tabs.select("t3")
    tab_card_line("t3", r"row 3, 0 -> \d+", mark)
    seen = at_rest()
    assert abs(seen["t3"] - lead - view_h / 3) <= 3, (seen, lead, view_h)
    assert panel.tab_card() is None

    # 2. The card above it shows whole: nothing moves.
    mark = hooks.mark()
    w.tabs.select("t4")
    tab_card_line("t4", "row 2 is in view", mark)
    hold_true(lambda: rows() == seen, 1.5, what="the list where it was", describe=rows)

    # 3. The wheel takes the list to its end and t4's card past the top edge: it stands in there, and the list stays where the
    #    user put it. A click on it goes back to its place.
    inputs.scroll(*panel.cards_view().center, 10)
    stuck = wait_until(panel.tab_card, 5, what="t4's card at the list's edge", describe=rows)
    assert (stuck.title, stuck.place, stuck.session_key) == ("t4", "top", sessions["t4"].short), (stuck.title, stuck.place)
    assert stuck.selected
    seen = at_rest()
    hold_true(lambda: rows() == seen, 1.5, what="the list where the user put it", describe=rows)
    mark = hooks.mark()
    panel.tab_card().click()
    hooks.wait(rf"\[nav\] sidepanel tab card -> its place {sessions['t4'].short}", since=mark)
    seen = at_rest()
    assert abs(seen["t4"] - lead - view_h / 3) <= 3, (seen, lead, view_h)
    assert panel.tab_card() is None and w.tabs.selected().title == "t4"

    # 4. A double-click on a card opens its tab and moves nothing: the card is under the pointer.
    mark = hooks.mark()
    panel.card("t5").double_click()
    w.tabs.wait_selected("t5")
    hold_true(lambda: rows() == seen and panel.tab_card() is None, 1.5, what="the list under the pointer", describe=rows)
    assert not hooks.find(r"\[sidepanel\] tab card ", since=mark)

    # 5. The typed text hides t5's card: it stands on top of the list, in a room one card high; without the text it is a card of
    #    the list again.
    panel.filter_box().click()
    inputs.type_text("t2")
    wait_until(lambda: panel.titles() == ["t2"], 5, what="the list narrowed to t2", describe=panel.titles)
    stuck = wait_until(panel.tab_card, 5, what="t5's card on top of the list")
    assert (stuck.title, stuck.place) == ("t5", "on top"), (stuck.title, stuck.place)
    wait_until(lambda: abs(panel.card("t2").title_el.rect[1] - panel.tab_card().title_el.rect[1] - stride) <= 3, 5,
               what="t2's card one row below it", describe=lambda: (panel.tab_card(), rows()))
    inputs.keys("ctrl+a")
    inputs.keys("delete")
    wait_until(lambda: panel.tab_card() is None and "t5" in rows(), 5, what="t5's card back in the list", describe=rows)

    # 6. ⌖ off: t1's card is below the view, and neither the list nor a card says so. On again: the list goes there at once.
    panel.choose_more(MORE_ITEM_IDS["scroll"])
    wait_until(lambda: am.profile.settings().get("sidePanelTabCardInView") is False, 5, what="⌖ off in settings.json")
    seen = at_rest()
    mark = hooks.mark()
    w.tabs.select("t1")
    hold_true(lambda: rows() == seen and panel.tab_card() is None, 2.0, what="nothing moves with ⌖ off", describe=rows)
    assert not hooks.find(r"\[sidepanel\] tab card ", since=mark)
    panel.choose_more(MORE_ITEM_IDS["scroll"])
    tab_card_line("t1", r"row 5, \d+ -> \d+", mark)
    assert "t1" in at_rest() and panel.tab_card() is None


@pytest.mark.p1
@pytest.mark.flow("SP-04")
def test_sum_off_lets_the_cards_fill_the_panel(am, s1):
    """SP-04 phase 1: Sum off removes the summary; Sum on brings it back.

    Args:
        am: The app.
        s1: F-S.
    """
    panel = am.window.side_panel
    assert panel.sum_on()
    height_on = panel.cards_view().rect[3]
    assert panel.summary_title() == "t1"
    panel.set_sum(False)
    wait_until(lambda: panel.summary_texts() == [], 5, what="the summary gone", describe=panel.summary_texts)
    assert panel.cards_view().rect[3] > height_on
    panel.set_sum(True)
    wait_until(lambda: panel.summary_title() == "t1", 5, what="the summary back", describe=panel.summary_texts)


@pytest.mark.p0
@pytest.mark.flow("SP-05")
def test_plus_launcher_card(am, s1, mock):
    """SP-05 phases 1, 3 and 4 (+ E3): + opens the launch row in a card with its folder list open; Esc closes the
    list, a second Esc the card (no ESC reaches claude); Enter in the BOX launches (the launcher panel's rule since
    2026-11-14 — it only committed the path before) and so does Enter on the focused Launch button: each starts exactly
    one session and closes the card, on the key-up (no CR reaches claude).

    Args:
        am: The app.
        s1: F-S (t1's terminal is the one an ESC would reach).
        mock: The scripted model.
    """
    w = am.window
    panel = w.side_panel
    card = panel.open_launcher()
    wait_until(lambda: card.folder_list() is not None, 5, what="the folder list open under the box")
    box = card.box()
    assert box.has_focus, "the caret is not in the + card's box"
    lst = card.folder_list()
    assert lst.rect[1] >= box.rect[1] + box.rect[3] - 2, (lst.rect, box.rect)  # under the box, not over it
    assert "Browse…" in card.folder_list_texts()
    inputs.keys("esc")
    wait_until(lambda: card.folder_list() is None, 5, what="Esc closes the folder list")
    assert card.is_open()
    inputs.keys("esc")
    wait_until(lambda: not card.is_open(), 5, what="a second Esc closes the card")
    assert s1.state == "WaitingForInput" and s1.claude_pids()  # no ESC reached claude (no interrupt)
    # 4 (E3). Launch from the keyboard. Enter in the BOX launches what is lit (the launcher panel, 2026-11-14: "+, Enter"
    # starts a session), on the key-up, so no CR reaches the terminal that takes focus next.
    folder = am.iso.folder("t2")
    card = panel.open_launcher()
    card.type_folder(str(folder))
    sessions_before = {s.id for s in am.profile.sessions()}
    mark = am.profile.hooks.mark()
    inputs.keys("enter")
    new = wait_new_session(am, mark, pattern=r"\[nav\] open-new claude done new=([0-9a-f]{8})", mock=mock)
    wait_until(lambda: not card.is_open(), 5, what="the card closes after the launch")
    w.tabs.wait_selected("t2")
    time.sleep(2)
    assert {s.id for s in am.profile.sessions()} - sessions_before == {new.id}  # exactly one new session
    assert s1.state == "WaitingForInput"  # t1 got no stray Enter
    # ...and Enter on the focused Launch button does the same (its own key-up path).
    folder3 = am.iso.folder("t3")
    card = panel.open_launcher()
    card.type_folder(str(folder3))
    sessions_before = {s.id for s in am.profile.sessions()}
    mark = am.profile.hooks.mark()
    card.launch_button().focus()
    inputs.keys("enter")
    new3 = wait_new_session(am, mark, pattern=r"\[nav\] open-new claude done new=([0-9a-f]{8})", mock=mock)
    wait_until(lambda: not card.is_open(), 5, what="the card closes after the launch")
    w.tabs.wait_selected("t3")
    time.sleep(2)
    assert {s.id for s in am.profile.sessions()} - sessions_before == {new3.id}  # exactly one new session
    assert s1.state == "WaitingForInput"


@pytest.mark.p0
@pytest.mark.flow("SP-05")
@pytest.mark.needs_fix("TAB-12")
def test_plus_card_launch_has_no_hover_menu_and_takes_one_click(am, s1, mock):
    """SP-05 phase 5 (the launcher panel, 2026-11-14; SP-K1's fix before): in the + card, Launch has NO hover menu any
    more — its models and presets are the card's own pills — so resting on Launch opens nothing, and ONE click launches
    exactly one session on the lit pill (Default). The Agent Manager page's own row keeps its hover menu and SP-K1's
    one-click completion (MGR flows).

    Args:
        am: The app.
        s1: F-S (t1 on screen; the card opens over its tab).
        mock: The scripted model.
    """
    w = am.window
    panel = w.side_panel
    card = panel.open_launcher()
    card.type_folder(str(am.iso.folder("t2")))
    lit = card.lit_pill()
    assert lit is not None and lit.automation_id == "am.launcher.model.default", lit  # every open starts on Default
    sessions_before = {s.id for s in am.profile.sessions()}
    before = Menu.open_hwnds(am)
    card.launch_button().hover()
    time.sleep(1.0)  # a hover menu opened at once before; give one its chance to show
    assert Menu.open_hwnds(am) == before, "Launch opened a hover menu in the launcher card"
    mark = am.profile.hooks.mark()
    card.launch_button().click()  # ONE click
    new = wait_new_session(am, mark, pattern=r"\[nav\] open-new claude done new=([0-9a-f]{8})", mock=mock,
                           timeout_s=20)
    wait_until(lambda: not card.is_open(), 5, what="the card closes after the launch")
    w.tabs.wait_selected("t2")  # over a tab, the new tab opens in front
    time.sleep(2)
    assert {s.id for s in am.profile.sessions()} - sessions_before == {new.id}  # exactly one new session
    assert not am.profile.hooks.find(r"\[launchbar\] a second Launch click within the double-click time", since=mark)
    w.terminal.wait_input_box()


@pytest.mark.p1
@pytest.mark.flow("SP-06")
def test_collapse_and_dock(am, s1):
    """SP-06 phases 3 and 4: the collapse shrinks the panel to its strip and the strip's chevron restores it; the
    dock moves it to the other side and back. The driver takes whichever header the build has: the ⋯ menu's
    "Collapse the side panel" and "Dock on the right / left" (SP-10), or the « and ⇄ buttons of 0.8.x.

    Args:
        am: The app.
        s1: F-S.
    """
    w = am.window
    panel = w.side_panel
    assert panel.dock_side() == "left"
    panel.collapse()
    # The strip's chevron: » on 0.8.0, "Expand the side panel" (am.side.expand) on a build with the accessibility
    # metadata — SidePanel.strip_button finds either.
    expand = wait_until(panel.strip_button, 5, what="the collapsed strip's chevron")
    expand.click()
    wait_until(lambda: not panel.collapsed(), 5, what="the panel back")
    assert panel.flip_dock() == "right"
    assert panel.flip_dock() == "left"


def _assert_header_line(panel, side: str) -> None:
    """The header line for a dock side (SIDE_PANEL.md §2i, the user's layout of 2026-11-04; §2w, the eight pictures of 2026-12-25):
    exactly HEADER_ORDER[side] above the filter box, from left to right — ⋯ leftmost docked left, rightmost docked right, the
    tools after it, and ‹ › at the terminal's end — with ⋯ in
    the panel's OUTER half, at the window's edge. Waits up to 5 s: a dock flip re-lays the line in the layout pass that
    moves the panel, and UI Automation can report the old positions for a moment.

    Args:
        panel: The side panel.
        side: The dock side the line is read for, "left" or "right".
    Returns:
        None.
    Raises:
        WaitTimeout: When the line does not read HEADER_ORDER[side] with ⋯ in the outer half within 5 s (the message lists
            the buttons as last read, with their rectangles).
        AssertionError: When ⋯ is not named "More options".
    """
    def line_at_the_outer_end():
        header = panel.header_buttons()
        band = panel.band()
        if band is None or [k.automation_id for k in header] != HEADER_ORDER[side]:
            return None
        more = header[0] if side == "left" else header[-1]
        middle = (band[0] + band[1]) / 2
        return header if (more.center[0] < middle if side == "left" else more.center[0] > middle) else None

    header = wait_until(line_at_the_outer_end, 5, what=f"the header line docked {side}",
                        describe=lambda: [(k.name, k.automation_id, k.rect) for k in panel.header_buttons()])
    more = header[0] if side == "left" else header[-1]
    assert more.name == "More options", (more.name, more.automation_id)


def _assert_menu_hangs_from_the_outer_edge(panel, menu: Menu, side: str) -> None:
    """The ⋯ menu opens BELOW ⋯ and hangs from the button's OUTER edge (SIDE_PANEL.md §2i): docked left its left edge is
    ⋯'s and it spreads right, over the panel; docked right its right edge is ⋯'s and it spreads left. Aligned on the
    other edge, it would reach past the window's edge (where the framework slides or flips it, often over the terminal).

    Args:
        panel: The side panel.
        menu: The open ⋯ menu, read once it stopped moving (open_more_menu waits for that).
        side: The dock side, "left" or "right".
    Returns:
        None.
    Raises:
        AssertionError: When there is no ⋯ button, the menu opens over or above it, or it hangs from the other edge (the
            message carries both rectangles).
    """
    more = panel.more_button()
    assert more is not None, "no ⋯ button"
    mx, my, mw, _ = menu.element().rect
    bx, by, bw, bh = more.rect
    where = f"menu {menu.element().rect} vs ⋯ {more.rect}"
    # 4 px of overlap and 12 px of edge offset absorb the presenter's border and shadow insets; the other edge of the
    # button is a whole button width (~26 px) away, so a menu aligned on it still fails.
    assert my >= by + bh - 4, f"the menu opens over or above ⋯: {where}"
    if side == "left":
        assert abs(mx - bx) <= 12 and mx + mw > bx + bw, f"docked left the menu must hang from ⋯'s LEFT edge: {where}"
    else:
        assert abs((mx + mw) - (bx + bw)) <= 12 and mx < bx, f"docked right the menu must hang from ⋯'s RIGHT edge: {where}"


@pytest.mark.p1
@pytest.mark.flow("SP-10")
@pytest.mark.needs_fix("SP-F1")
def test_more_menu_holds_the_header_controls(am, s2):
    """SP-10 phases 1–7 (SP-F1, the user's layouts of 2026-11-03 and 2026-11-04 — a build with the ⋯ menu; 0.8.x has none,
    and a 2026-11-03 build fails phases 1, 2 and 6 by design: its line does not mirror and its menu lists the dock
    first): docked left the header line is ⋯, Sum and + from the window's edge, docked right its mirror +, Sum, ⋯; the
    ⋯ menu hangs from ⋯'s outer edge and lists ⌖, Card scope ▸, Card order ▸, the dock and the collapse, in that order,
    then Settings last (a build of 2026-11-20 or later: SP-F5 — an older build fails phase 2 on it; SP-19 tests what it
    does) with Sessions… right above it (a build of 2026-11-24 or later: SP-F7 — an older build fails phase 2 on it too;
    SP-20 tests what it does), and the strip of the line's buttons with what ‹ › go to above the dock (a build of 2026-12-25
    or later: SP-F8 — an older build fails phases 1 and 2 on them; SP-25 tests what they do), each showing the current state
    in its text or its check; Esc closes it and changes nothing; ⌖ is read by the key a build of 2026-12-26 or later saves it
    under (SP-F9: SP-03 tests what it does — an older build fails phase 5 on it);
    each item does what its button did — the scope (the count line), the order (the cards and settings.json), ⌖
    (settings.json and the check), the dock (the panel's side, the line's mirror, the menu's edge and the item's words),
    the collapse (the strip).

    Args:
        am: The app.
        s2: F-S2 (t1 launched before t2, so NEWEST and OLDEST order the two cards differently).
    """
    w = am.window
    panel = w.side_panel
    wait_until(lambda: sorted(panel.titles()) == ["t1", "t2"], 10, what="both cards", describe=panel.titles)
    settings = am.profile.settings()
    # The word the app shows for the stored order (SidePanelOrderLabel): an absent key reads as the default MOST RECENT
    # (AppSettings::boardSort), a stray "pid" wears MOST ACTIVE, and any other word the app does not know reads as the
    # default too (ExplorerSortFromString).
    stored_order = settings.get("boardSort", "recent")
    order_word = {token: word for word, token in ORDER_TOKENS.items()}.get(
        stored_order, "MOST ACTIVE" if stored_order == "pid" else "MOST RECENT")
    scroll_on = settings.get("sidePanelTabCardInView", True)
    assert panel.dock_side() == "left"

    # 1. The header line, docked left: ⋯ and the other tools from the window's edge, ‹ › at the terminal's end — no other
    #    button above the filter box (the AI toggle sits inside the box).
    _assert_header_line(panel, "left")

    # 2. The menu: below ⋯, hanging from its left edge over the panel; ten items in the user's order (Settings last since
    #    2026-11-20, Sessions… right above it since 2026-11-24, Keep awake above that since 2026-12-04, the buttons' strip and
    #    what ‹ › go to above the dock since 2026-12-25), the state in their texts and checks.
    menu = panel.open_more_menu()
    _assert_menu_hangs_from_the_outer_edge(panel, menu, "left")
    items = menu.stable_items()
    assert [i.el.automation_id for i in items] == [MORE_ITEM_IDS[k] for k in MORE_ITEM_ORDER], \
        [(i.name, i.el.automation_id) for i in items]
    by_id = {i.el.automation_id: i for i in items}
    assert by_id[MORE_ITEM_IDS["dock"]].name == "Dock on the right"
    assert by_id[MORE_ITEM_IDS["scroll"]].name == "Scroll to the selected tab"
    assert by_id[MORE_ITEM_IDS["scroll"]].el.toggle_state == (1 if scroll_on else 0)
    assert by_id[MORE_ITEM_IDS["scope"]].is_sub and by_id[MORE_ITEM_IDS["scope"]].name == "Card scope: LOCAL"
    assert by_id[MORE_ITEM_IDS["order"]].is_sub and by_id[MORE_ITEM_IDS["order"]].name == f"Card order: {order_word}"
    assert by_id[MORE_ITEM_IDS["collapse"]].name == "Collapse the side panel"
    assert by_id[MORE_ITEM_IDS["sessions"]].name == "Sessions…"  # the tab row ▾ menu's item, copied (SP-20)
    assert by_id[MORE_ITEM_IDS["settings"]].name == "Settings"  # the Agent Manager's cog, last (SP-19)
    # 3. Card scope ▸: LOCAL checked, GLOBAL not; Esc on every level changes nothing.
    sub = menu.submenu(by_id[MORE_ITEM_IDS["scope"]].name)
    assert [(i.el.automation_id, i.el.toggle_state) for i in sub.stable_items()] == \
        [("am.side.scope.local", 1), ("am.side.scope.global", 0)]
    menu.close()
    assert not panel.collapsed() and panel.scope() == "LOCAL" and panel.dock_side() == "left"

    # 4. Card scope ▸ GLOBAL: the count line names every window, the menu's header says GLOBAL; then LOCAL again.
    panel.set_scope("GLOBAL")
    assert re.match(r"^2 sessions across all windows", panel.count_line()), panel.count_line()
    menu = panel.open_more_menu()
    assert panel.more_item(menu, MORE_ITEM_IDS["scope"]).name == "Card scope: GLOBAL"
    menu.close()
    panel.set_scope("LOCAL")

    # 5. Card order ▸: the five orders, the current one checked; NEWEST and OLDEST sort t1 / t2 both ways and are saved.
    menu = panel.open_more_menu()
    sub = menu.submenu(panel.more_item(menu, MORE_ITEM_IDS["order"]).name)
    entries = sub.stable_items()
    assert [i.name for i in entries] == list(ORDER_TOKENS), [i.name for i in entries]
    assert [i.el.automation_id for i in entries] == [f"am.side.sort.{t}" for t in ORDER_TOKENS.values()]
    assert [i.name for i in entries if i.el.toggle_state == 1] == [order_word]
    menu.close()
    for word, titles in (("NEWEST", ["t2", "t1"]), ("OLDEST", ["t1", "t2"])):
        panel.choose_more(MORE_ITEM_IDS["order"], f"am.side.sort.{ORDER_TOKENS[word]}")
        wait_until(lambda token=ORDER_TOKENS[word]: am.profile.settings().get("boardSort") == token, 5,
                   what=f"boardSort {word} in settings.json")
        wait_until(lambda want=titles: panel.titles() == want, 5, what=f"the cards in {word} order", describe=panel.titles)
    menu = panel.open_more_menu()
    assert panel.more_item(menu, MORE_ITEM_IDS["order"]).name == "Card order: OLDEST"
    menu.close()
    panel.choose_more(MORE_ITEM_IDS["order"], f"am.side.sort.{ORDER_TOKENS[order_word]}")  # the order it had

    # 6. ⌖: each pick flips the saved setting, and the next open shows the new check.
    for want in (not scroll_on, scroll_on):
        panel.choose_more(MORE_ITEM_IDS["scroll"])
        wait_until(lambda want_on=want: am.profile.settings().get("sidePanelTabCardInView", True) == want_on, 5,
                   what=f"scroll-to-tab {'on' if want else 'off'} in settings.json")
        menu = panel.open_more_menu()
        assert panel.more_item(menu, MORE_ITEM_IDS["scroll"]).el.toggle_state == (1 if want else 0)
        menu.close()

    # 7. The dock: the item says where the panel goes and takes it there; docked right ⋯ is at the window's right edge with
    #    the tools mirrored and ‹ › at the left, and the menu hangs from ⋯'s right edge; back on the left the line mirrors
    #    again. The collapse leaves the strip, which restores.
    assert panel.flip_dock() == "right"
    _assert_header_line(panel, "right")
    menu = panel.open_more_menu()
    _assert_menu_hangs_from_the_outer_edge(panel, menu, "right")
    assert panel.more_item(menu, MORE_ITEM_IDS["dock"]).name == "Dock on the left"
    menu.close()
    assert panel.flip_dock() == "left"
    _assert_header_line(panel, "left")
    panel.collapse()
    panel.expand()


def _focus_is_terminal() -> bool:
    """Whether the keyboard focus is in a terminal.

    Returns:
        True when the focused element is a TermControl.
    """
    focused = uia.focused()
    return focused is not None and focused.class_name == "TermControl"


def _focus_in_settings_card() -> bool:
    """Whether the keyboard focus is on one of the settings card's top tabs (where the card puts it as it opens over a
    tab; the Agent Manager page, which has a "Sessions" button of its own, is not on screen then).

    Returns:
        True when the focused element is a button named like a top tab.
    """
    focused = uia.focused()
    return focused is not None and focused.role == "button" and focused.name in SETTINGS_TAB_NAMES


@pytest.mark.p1
@pytest.mark.flow("SP-19")
@pytest.mark.needs_fix("SP-F5")
def test_more_menu_settings_opens_over_the_tab(am, s2):
    """SP-19 phases 1–5 (SP-F5, the user's request of 2026-11-20: "put last a Settings with cog icon like in agent manager
    tab. this will open settings in the tab we are at"; SIDE_PANEL.md §2i "Settings over the tab"; written 2026-11-20,
    never run): ⋯ ▸ Settings, the menu's last item, opens Agentmaster's settings card OVER the tab on screen — the tab stays
    selected and the Agent Manager page never shows — with the keyboard in the card, so typed keys and an Esc reach
    nothing behind it (a held turn goes on, nothing lands in Claude's box). Cancel closes it and the keyboard goes back to
    the terminal. A tab switch with the card open takes it off the screen with its tab: it waits on the Agent Manager
    page, still open; there, ⋯ ▸ Settings is the page's own card and changes nothing.

    The turn is HELD at a mock gate while the card is up: an Esc that reached claude would abort its request and the gate
    would lose its waiter (TCM-05 phase 5's proof).

    Args:
        am: The app.
        s2: F-S2 (t1 and t2).
    """
    a, _b = s2
    w = am.window
    panel = w.side_panel
    w.tabs.select("t1")

    # 1. The item: the menu's last, named "Settings".
    menu = panel.open_more_menu()
    items = menu.stable_items()
    assert items and items[-1].el.automation_id == MORE_ITEM_IDS["settings"] and items[-1].name == "Settings", \
        [(i.name, i.el.automation_id) for i in items]
    menu.close()

    # 2. Over the tab: the card shows, t1 stays selected and the page never shows; the keyboard is on the card's first tab.
    a.ask('hold for the settings [[mock say "working"; hold gs; reply "done"]]', wait="sent")
    am.mock.wait_holding("gs", timeout_s=30)
    a.wait_state("Running", timeout_s=15)
    panel.open_settings()
    assert not w.page_showing() and w.tabs.selected().title == "t1"
    wait_until(_focus_in_settings_card, 5, what="the keyboard on the settings card's top tab", describe=uia.focused)

    # 3. Keys reach nothing behind the card: the typed text is not in Claude's box, and Esc stops no turn (nor closes the
    #    card: it never did, on the page either).
    inputs.type_text("zz")
    inputs.keys("esc")
    hold_true(lambda: am.mock.gates().get("gs", {}).get("waiting", 0) > 0 and a.state == "Running", 2.0,
              what="the held turn still running (no Esc reached claude)",
              describe=lambda: (am.mock.gates().get("gs"), a.state))
    box = w.terminal.input_box()
    assert box is None or "zz" not in box.draft, box  # nothing reached Claude's input box
    assert panel.settings_card() is not None

    # 4. Cancel: the card goes, t1 is still on screen, and the keyboard is back in its terminal.
    panel.settings_button("Cancel").invoke()
    wait_until(lambda: panel.settings_card() is None, 5, what="Cancel closes the card")
    assert not w.page_showing() and w.tabs.selected().title == "t1"
    wait_until(_focus_is_terminal, 5, what="the keyboard back in the terminal", describe=uia.focused)
    am.mock.release("gs")
    a.wait_state("WaitingForInput", timeout_s=30)

    # 5. A tab switch with the card open: the card leaves with t1 and the keyboard goes to t2's terminal; the Agent Manager
    #    page then shows the card, still open; ⋯ ▸ Settings there keeps that one card; its Cancel closes it.
    panel.open_settings()
    w.tabs.select("t2")
    wait_until(lambda: panel.settings_card() is None, 5, what="the card gone with t1")
    wait_until(_focus_is_terminal, 5, what="the keyboard in t2's terminal", describe=uia.focused)
    w.manager.open()
    wait_until(panel.settings_card, 10, what="the card still open, on the Agent Manager page")
    panel.choose_more(MORE_ITEM_IDS["settings"])
    hold_true(lambda: panel.settings_card() is not None and w.page_showing(), 1.0, what="one card, on the page",
              describe=lambda: (panel.settings_card(), w.page_showing()))
    panel.settings_button("Cancel").invoke()
    wait_until(lambda: panel.settings_card() is None, 5, what="Cancel closes it on the page")


def _focus_in_sessions_search() -> bool:
    """Whether the keyboard focus is in the Sessions page's search box (where the page puts it each time it opens).

    Returns:
        True when the focused element is the edit named by the box's placeholder (SEARCH_BOX).
    """
    focused = uia.focused()
    return focused is not None and focused.role == "edit" and focused.name == SEARCH_BOX


@pytest.mark.p1
@pytest.mark.flow("SP-20")
@pytest.mark.needs_fix("SP-F7")
def test_more_menu_sessions_opens_the_browser(am, s2):
    """SP-20 phases 1–3 (SP-F7, the user's request of 2026-11-24: "Sessions button in drop menu, please copy it to the side
    menu 3 dots menu, right above Settings"; SIDE_PANEL.md §2i "Sessions…"; written 2026-11-24, never run): ⋯ ▸ Sessions…,
    right above Settings, is the tab row ▾ menu's Sessions… copied. From the tab on screen it opens the Sessions browser
    over the window: the tab stays selected under it, the Agent Manager page never shows, the page lists the session, and
    the keyboard is in the page's search box (the menu's own focus hand-back runs before it, so it never takes the keyboard
    back). The page's Back returns to that tab.

    Args:
        am: The app.
        s2: F-S2 (t1 and t2, each with a finished turn: both have a transcript, so both have a row).
    """
    a, _b = s2
    w = am.window
    panel = w.side_panel
    w.tabs.select(a.title)

    # 1. The item: right above Settings, below the separator the two share, named "Sessions…".
    menu = panel.open_more_menu()
    items = menu.stable_items()
    assert [i.el.automation_id for i in items[-2:]] == [MORE_ITEM_IDS["sessions"], MORE_ITEM_IDS["settings"]], \
        [(i.name, i.el.automation_id) for i in items]
    assert items[-2].name == "Sessions…", items[-2].name
    menu.close()

    # 2. Over the tab: the page shows and lists t1; t1 is still the selected tab, the Agent Manager page never showed, and
    #    the keyboard is in the page's search box.
    page = panel.open_sessions()
    page.wait_row(a.title)
    assert not w.page_showing() and w.tabs.selected().title == a.title
    wait_until(_focus_in_sessions_search, 5, what="the keyboard in the Sessions page's search box", describe=uia.focused)

    # 3. Back: the page closes over t1, still the selected tab, and the Agent Manager page still not shown.
    page.back()
    assert not w.page_showing() and w.tabs.selected().title == a.title


@pytest.mark.p1
@pytest.mark.flow("SP-23")
@pytest.mark.needs_fix("SP-F8")
def test_search_button_hides_the_box_and_keeps_filtering(am, s2):
    """SP-23 phases 1–5 (SP-F8, the user's request of 2026-12-25: "make the search bar on the sidemenu can be hidden via a
    search icon. it also hides the filters and only cards remain", and their pick "Keep filtering"; SIDE_PANEL.md §2w; written
    2026-12-25, never run): the magnifier takes away the filter box, the stats line and the chips — the cards start right
    under the buttons, still narrowed by what was typed, and the button's status (its blue dot) says so —; the keyboard goes
    back to the terminal; the next click brings the box back with its text, the chips, and the caret in it. With nothing
    typed or picked the hidden box says only "hidden".

    Args:
        am: The app.
        s2: F-S2 (t1 and t2).
    """
    panel = am.window.side_panel
    wait_until(lambda: sorted(panel.titles()) == ["t1", "t2"], 10, what="both cards", describe=panel.titles)
    assert panel.search_shown()

    # 1. A typed text narrows the cards, and the chips line says it.
    panel.filter_box().click()
    inputs.type_text("t1")
    wait_until(lambda: panel.titles() == ["t1"], 5, what="the cards narrowed by the typed text", describe=panel.titles)
    wait_until(panel.filter_chips, 5, what="the text's chip")
    top = panel.cards_view().rect[1]

    # 2. Hidden: only the cards are left below the buttons, the same ones; no key can land in a box nobody sees.
    mark = am.profile.hooks.mark()
    panel.show_search(False)
    am.profile.hooks.wait(r"\[nav\] sidepanel search box -> hidden", since=mark)
    wait_until(lambda: panel.cards_view().rect[1] < top, 5, what="the cards right under the buttons",
               describe=lambda: (top, panel.cards_view().rect))
    assert panel.titles() == ["t1"], panel.titles()
    assert not any(k.automation_id == FILTER_BOX_ID for k in panel.controls())
    assert panel.stats_circles() == {} and panel.filter_chips() == []
    assert panel.header_button(SEARCH_ID).item_status == "hidden; still filtering"
    assert [k.automation_id for k in panel.header_buttons()] == HEADER_ORDER["left"]
    wait_until(_focus_is_terminal, 5, what="the keyboard back in the terminal", describe=uia.focused)

    # 3. Saved as the new-window default (the window's own record follows with its autosave).
    wait_until(lambda: am.profile.settings().get("sidePanelSearchHidden") is True, 5, what="the hidden box in settings.json")

    # 4. Shown again: the text is still there and still narrows, the caret is in the box; emptied, every card is back.
    panel.show_search(True)
    wait_until(panel.filter_chips, 5, what="the chips line back")
    assert panel.titles() == ["t1"], panel.titles()
    wait_until(lambda: (lambda f: f is not None and f.automation_id == FILTER_BOX_ID)(uia.focused()), 5,
               what="the caret in the filter box", describe=uia.focused)
    inputs.keys("ctrl+a")
    inputs.keys("delete")
    wait_until(lambda: sorted(panel.titles()) == ["t1", "t2"], 5, what="every card back", describe=panel.titles)

    # 5. Hidden with nothing narrowing the list: no dot.
    panel.show_search(False)
    wait_until(lambda: panel.header_button(SEARCH_ID).item_status == "hidden", 5, what="no word of a filter",
               describe=lambda: panel.header_button(SEARCH_ID).item_status)
    assert sorted(panel.titles()) == ["t1", "t2"], panel.titles()
    panel.show_search(True)


@pytest.mark.p1
@pytest.mark.flow("SP-24")
@pytest.mark.needs_fix("SP-F8")
def test_closed_button_steps_through_three_views(am, s2):
    """SP-24 phases 1–4 (SP-F8, the user's request of 2026-12-25: "I want an icon for a new tristate where it shows only
    closed"; SIDE_PANEL.md §2w; written 2026-12-25, never run): each click on the Closed button steps the list on — the open
    sessions, the open and the closed ones, only the closed ones, the open ones again —, and the button's status names the
    view. With only closed sessions listed the count words speak of the whole computer.

    Args:
        am: The app.
        s2: F-S2; t2 is closed here (its session has a transcript, so it is a closed session of the list).
    """
    w = am.window
    panel = w.side_panel
    w.tabs.close("t2")

    # 1. Off, the default: the open sessions alone.
    wait_until(lambda: panel.titles() == ["t1"], 10, what="t1's card alone", describe=panel.titles)
    assert panel.closed_view() == "off" and panel.closed_titles() == []

    # 2. Open and closed: t2 joins below t1 (a query on a worker, the first one behind the session index).
    panel.set_closed_view("on")
    wait_until(lambda: "t2" in panel.closed_titles(), 60, what="t2 among the closed cards", describe=panel.closed_titles)
    assert panel.titles() == ["t1"], panel.titles()

    # 3. Only closed: t1 leaves, t2 stays; the view is a key of its own beside the boolean an older build reads.
    mark = am.profile.hooks.mark()
    panel.set_closed_view("only")
    am.profile.hooks.wait(r"\[nav\] sidepanel sess -> only", since=mark)
    wait_until(lambda: panel.titles() == [] and "t2" in panel.closed_titles(), 5, what="the closed cards alone",
               describe=lambda: (panel.titles(), panel.closed_titles()))
    assert re.match(r"^\d+ sessions? closed on this computer$", panel.count_line()), panel.count_line()
    settings = am.profile.settings()
    assert settings.get("sidePanelHistory") is True and settings.get("sidePanelHistoryOnly") is True, settings

    # 4. The next click brings the open ones back, and no closed one stays.
    panel.set_closed_view("off")
    wait_until(lambda: panel.titles() == ["t1"] and panel.closed_titles() == [], 5, what="the open cards alone",
               describe=lambda: (panel.titles(), panel.closed_titles()))


@pytest.mark.p1
@pytest.mark.flow("SP-25")
@pytest.mark.needs_fix("SP-F8")
def test_header_buttons_can_be_hidden_and_the_arrows_step(am, s2):
    """SP-25 phases 1–5 (SP-F8, the user's requests of 2026-12-25: "lets add the < > buttons to the sidemenu and have the
    toggleable visibility from menu (and also toggleable visibility to any other which persists across all windows)" and "a
    configuration if left and right actually on click moves to previous tab you were at or moves literally the left tab or
    right tab"; SIDE_PANEL.md §2w, TAB_TRAIL.md; written 2026-12-25, never run): the line holds its eight buttons in order; a
    click in the ⋯ menu's strip takes one off, and what it switched on stays; ‹ goes to the tab you were at, or — set in the
    menu — to the tab on the left.

    Args:
        am: The app.
        s2: F-S2 (t1 and t2, side by side in the strip).
    """
    w = am.window
    panel = w.side_panel
    full = HEADER_ORDER["left"]

    def line() -> list:
        """The header line's ids as they stand now.

        Returns:
            The AutomationIds, left to right.
        """
        return [k.automation_id for k in panel.header_buttons()]

    # 1. The whole line: ⋯ at the window's edge, ‹ › at the terminal's end.
    wait_until(lambda: line() == full, 5, what="the eight buttons in order", describe=line)

    # 2. Sum and ‹ › off the line, in one visit to the menu; the summary under the cards stays, since only the button left.
    panel.toggle_header_item("sum", "trail")
    wait_until(lambda: line() == [i for i in full if i not in ("am.side.sum", BACK_ID, FORWARD_ID)], 5,
               what="the line without Sum and the arrows", describe=line)
    wait_until(lambda: am.profile.settings().get("sidePanelHiddenButtons") == "trail sum", 5, what="the hidden buttons in settings.json",
               describe=lambda: am.profile.settings().get("sidePanelHiddenButtons"))
    assert panel.summary_texts(), "the summary area went with its button"

    # 3. Back on the line, where they were.
    panel.toggle_header_item("trail", "sum")
    wait_until(lambda: line() == full, 5, what="the eight buttons again", describe=line)
    wait_until(lambda: am.profile.settings().get("sidePanelHiddenButtons") == "", 5, what="nothing hidden in settings.json")
    assert panel.sum_on()

    # 4. ‹ goes to the tab you were at (each tab on screen for more than the second below which the trail keeps no stop).
    w.tabs.select("t2")
    time.sleep(1.5)
    w.tabs.select("t1")
    time.sleep(1.5)
    panel.header_button(BACK_ID).click()
    w.tabs.wait_selected("t2")

    # 5. Set to the tab row: from t2 the arrow goes to the tab on its left, whatever was visited; at the row's end › has
    #    nowhere to go and says so.
    panel.choose_more(MORE_ITEM_IDS["arrows"], f"{MORE_ITEM_IDS['arrows']}.neighbor")
    wait_until(lambda: am.profile.settings().get("tabArrowsNeighbor") is True, 5, what="the arrows' setting in settings.json")
    order = w.tabs.titles()
    left = order[order.index("t2") - 1]
    panel.header_button(BACK_ID).click()
    w.tabs.wait_selected(left)
    w.tabs.select(order[-1])
    wait_until(lambda: panel.header_button(FORWARD_ID).item_status in ("no tab there", "nothing"), 5, what="› with no tab on the right",
               describe=lambda: panel.header_button(FORWARD_ID).item_status)
    panel.choose_more(MORE_ITEM_IDS["arrows"], f"{MORE_ITEM_IDS['arrows']}.trail")
    wait_until(lambda: am.profile.settings().get("tabArrowsNeighbor") is False, 5, what="the arrows along the trail again")


@pytest.mark.p1
@pytest.mark.flow("SP-11")
@pytest.mark.needs_fix("SP-F2")
def test_pin_to_top(am, s2):
    """SP-11 phases 1-5 (SP-F2, the user's request of 2026-11-06 - a build with Pin to Top; SIDE_PANEL.md section 2j): a
    card's right-click menu has Pin to Top right under Jump to Tab, and Unpin only on a pinned card; a pin moves the card
    to the top, its item status says "pinned to the top", sessions.json keeps its stamp, and its state stays as it was;
    the newest pin is on top; Pin to Top on the lower pinned card brings it back to the top; Unpin drops it back into the
    order and clears its stamp. (Phases 6-7 and the edge cases - the pushpin's look, a restart, other windows, /clear,
    the AI view - are not covered here.)

    Args:
        am: The app.
        s2: F-S2 (t1 and t2 in one window, both Waiting for you).
    """
    panel = am.window.side_panel
    wait_until(lambda: sorted(panel.titles()) == ["t1", "t2"], 10, what="both cards", describe=panel.titles)
    ids = {"t1": s2[0].id, "t2": s2[1].id}

    def card_menu(title):
        """Open a card's right-click menu.

        Args:
            title: The card's title.
        Returns:
            The menu.
        """
        before = Menu.open_hwnds(am)
        panel.card(title).right_click()
        return Menu.wait_new(am, before)

    def says_pinned(title):
        """Whether a card's item status carries the pin's words.

        Args:
            title: The card's title.
        Returns:
            True when "pinned to the top" is one of its facets.
        """
        return "pinned to the top" in panel.card(title).status.split("; ")

    def stamp(title):
        """The card's pin stamp as sessions.json saved it.

        Args:
            title: The card's title.
        Returns:
            The stamp, 0 when the key is absent (not pinned) or the record is not saved yet.
        """
        rec = am.profile.session(ids[title])
        return int(rec.raw.get("sidePanelPinnedAtUnixMs", 0)) if rec else 0

    # 1. The items: Pin to Top right under Jump to Tab; no Unpin on a card that is not pinned.
    upper, lower = panel.titles()[0], panel.titles()[1]
    state_before = panel.card(lower).state
    menu = card_menu(lower)
    names = menu.names()
    assert "Pin to Top" in names and names.index("Pin to Top") == names.index("Jump to Tab") + 1, names
    assert "Unpin" not in names, names
    # 2. Pin the lower card: it goes to the top and says so, sessions.json keeps its stamp, and its state is unchanged
    #    (a card pin is not Telegram's never-idle pin).
    menu.choose("Pin to Top")
    wait_until(lambda: panel.titles()[0] == lower, 5, what=f"{lower} at the top", describe=panel.titles)
    wait_until(lambda: says_pinned(lower), 5, what=f"{lower}'s item status names the pin", describe=lambda: panel.card(lower).status)
    wait_until(lambda: stamp(lower) > 0, 5, what=f"{lower}'s stamp in sessions.json")
    assert panel.card(lower).state == state_before, (panel.card(lower).state, state_before)
    assert not says_pinned(upper), panel.card(upper).status
    # 3. Pin the other card: the newest pin is on top, with the newer stamp.
    card_menu(upper).choose("Pin to Top")
    wait_until(lambda: panel.titles() == [upper, lower], 5, what="the newest pin on top", describe=panel.titles)
    wait_until(lambda: stamp(upper) > stamp(lower) > 0, 5, what="a newer stamp for the newer pin")
    # 4. Pin again: the lower pinned card offers Pin to Top and Unpin under it; Pin to Top brings it back to the top.
    menu = card_menu(lower)
    names = menu.names()
    assert "Unpin" in names and names.index("Unpin") == names.index("Pin to Top") + 1, names
    menu.choose("Pin to Top")
    wait_until(lambda: panel.titles() == [lower, upper], 5, what="a pin again back on top", describe=panel.titles)
    # 5. Unpin the top card: it drops below the remaining pin and loses its words and its stamp; the other keeps its pin.
    card_menu(lower).choose("Unpin")
    wait_until(lambda: panel.titles() == [upper, lower], 5, what="the unpinned card below the pin", describe=panel.titles)
    wait_until(lambda: not says_pinned(lower), 5, what=f"{lower}'s item status without the pin")
    wait_until(lambda: stamp(lower) == 0, 5, what=f"{lower}'s stamp gone from sessions.json")
    assert says_pinned(upper), panel.card(upper).status


@pytest.mark.p1
@pytest.mark.flow("SP-16")
@pytest.mark.needs_fix("SP-F6")
def test_collapsed_strip_hides_itself(am, s1):
    """SP-16 phases 1-6 (SP-F6, the user's request of 2026-11-20 - a build with the collapsed LEATHER CARD; SIDE_PANEL.md
    sections 2m and 2q; until then SP-F4's full-height strip): a collapsed panel takes no column and its card - 12 x 40
    DIPs, 80 DIPs below the content's top, the whole card the button - floats over the terminal's edge, hidden; it shows
    for a moment after the collapse, then only while the pointer is within 25 DIPs of it (at any height); the terminal
    never changes size; a press near the edge that is not on the card goes to the terminal and sends the card away until
    the pointer has left and come back; the pointer leaving the window through the edge hides it; a click on the card
    expands the panel. The card's state is read off its ItemStatus ("hidden"; empty while it shows): UI Automation reports
    no opacity. (Docked right, a drag passing by, touch, the Agent Manager page and the leather setting are not covered
    here.) The test keeps its name and the driver its strip_* names: the card took the strip's place, id included.

    The distances are in screen pixels with wide margins, so they hold at any display scale from 100% to 250%: 30 px
    from the edge is within the 37 DIP reach at every scale (it is 30 DIPs at 100%), 200 px is outside it (80 DIPs at
    250%). Every pointer position is at the content's middle height, well below the card.

    Args:
        am: The app.
        s1: F-S (one session, its terminal on screen).
    """
    w = am.window
    panel = w.side_panel
    assert panel.dock_side() == "left"
    width_expanded = w.terminal.element().rect[2]

    def terminal_rect():
        """The terminal's rectangle now.

        Returns:
            (left, top, width, height) in screen pixels.
        """
        return w.terminal.element().rect

    # 1. Collapse: the card shows for its moment (the pointer rests far from the edge), then hides itself; the terminal
    #    has the content's whole width - no column is left for it.
    panel.collapse()
    left, top, width, height = w.content().rect
    mid = top + height // 2  # far below the card, which sits 80 DIPs down
    inputs.move(left + width // 2, mid)
    panel.wait_strip(hidden=True, timeout_s=6)
    hidden_rect = terminal_rect()
    # Within 4 px on each side: no column is left for the collapsed panel.
    assert abs(hidden_rect[0] - left) <= 4 and abs(hidden_rect[2] - width) <= 4, (hidden_rect, (left, top, width, height))
    assert hidden_rect[2] > width_expanded, (hidden_rect, width_expanded)
    card = panel.strip_button()
    assert card is not None and card.visible and card.name == "Expand the side panel", card and card.line()
    # The card's geometry, scale-free: 12 x 40 DIPs (its height is 10/3 of its width, within the pixel rounding), its top
    # 80 DIPs (twice its height) below the content's top, flush with the docked edge - and the test's pointer rows below it.
    card_left, card_top, card_w, card_h = card.rect
    assert abs(card_h * 12 - card_w * 40) <= 40, ("the card is 12 x 40 DIPs", card.rect)
    assert abs((card_top - top) - 2 * card_h) <= 3, ("the card's top is 80 DIPs down", card.rect, (left, top))
    assert abs(card_left - left) <= 2, ("the card sits on the docked edge", card.rect, left)
    assert mid > card_top + card_h + 10, ("the pointer rows are below the card", mid, card.rect)

    # 2. Far from the edge nothing shows; within reach the card shows, at any height; the terminal does not move.
    inputs.move(left + 200, mid)
    hold_true(lambda: panel.strip_hidden() is True, 1.0, what="the card stays hidden with the pointer 200 px from the edge",
              describe=panel.strip_hidden)
    inputs.move(left + 30, mid)
    panel.wait_strip(hidden=False, timeout_s=3)
    assert terminal_rect() == hidden_rect, (terminal_rect(), hidden_rect)
    hold_true(lambda: panel.strip_hidden() is False, 1.0, what="the card stays while the pointer rests near the edge",
              describe=panel.strip_hidden)

    # 3. Away again: it hides.
    inputs.move(left + 200, mid)
    panel.wait_strip(hidden=True, timeout_s=3)

    # 4. A press near the edge that is not on the card belongs to the terminal: the card steps aside, and stays away while
    #    the pointer stays at the edge; leaving and coming back brings it in again.
    inputs.move(left + 30, mid)
    panel.wait_strip(hidden=False, timeout_s=3)
    inputs.click(left + 10, mid)
    panel.wait_strip(hidden=True, timeout_s=3)
    inputs.move(left + 25, mid)
    hold_true(lambda: panel.strip_hidden() is True, 1.0, what="the card stays away after a press at the edge",
              describe=panel.strip_hidden)
    inputs.move(left + 200, mid)
    time.sleep(0.5)  # one tick of the app's watch, so the leave is seen whichever way it is noticed
    inputs.move(left + 30, mid)
    panel.wait_strip(hidden=False, timeout_s=3)

    # 5. The pointer leaves the window through the docked edge: no pointer event tells the content, the app's watch does.
    #    Only when the window leaves room on its left (a maximized window's edge is the screen's).
    if left >= 100:
        inputs.move(left - 60, mid)
        panel.wait_strip(hidden=True, timeout_s=3)
    else:
        print(f"SP-16 phase 5 skipped: the content starts {left} px from the screen's left edge (no room to leave through it)")

    # 6. The card brings the panel back (its real click: the pointer's arrival shows the card before the press).
    panel.expand()
    assert panel.strip_button() is None and panel.dock_side() == "left"
    assert abs(w.terminal.element().rect[2] - width_expanded) <= 2, (w.terminal.element().rect, width_expanded)
    assert not am.profile.hooks.find(r"\[exc\] sidepanel (strip|card)")


@pytest.mark.p1
@pytest.mark.flow("SP-12")
@pytest.mark.needs_fix("SP-F3")
def test_card_menu_opens_next_to_its_tab(am, s2, mock):
    """SP-12 phases 1-2 (SP-F3, the user's rule of 2026-11-07 - a build with it; SIDE_PANEL.md section 2k): a card menu's
    Open New Session Here opens the new session's tab right AFTER the card's own tab - between t1's tab and t2's, not at the
    end of the strip - and Fork session opens "t1 (fork)" right after t1's tab too, before the tab the first step opened
    (each through its dialog on a build since 2026-12-25, through its submenu's Default before). Tabs are found by their session ids: a new session in t1's folder can derive t1's own title.
    (Phase 3, on the Agent Manager page, and the edge cases - another window's session, a Codex card, the board and the
    tree keeping the end of the strip - are not covered here.)

    Args:
        am: The app.
        s2: F-S2 (t1 launched before t2, so t1's tab is left of t2's).
        mock: The scripted model.
    """
    w = am.window
    panel = w.side_panel
    t1, t2 = s2
    wait_until(lambda: sorted(panel.titles()) == ["t1", "t2"], 10, what="both cards", describe=panel.titles)

    def index_of(session):
        """A session's tab position in this window's strip.

        Args:
            session: The Session.
        Returns:
            Its index (0 = left-most), -1 when no tab of this window hosts it.
        """
        tab = w.tabs.by_session(session.id)
        return tab.index if tab else -1

    def card_menu(title):
        """Open a card's right-click menu.

        Args:
            title: The card's title.
        Returns:
            The menu.
        """
        before = Menu.open_hwnds(am)
        panel.card(title).right_click()
        return Menu.wait_new(am, before)

    assert 0 <= index_of(t1) < index_of(t2), w.tabs.titles()
    # 1. Open New Session Here on t1's card: the new tab sits right after t1's and right before t2's, and it went the card's
    #    own way (not the content's spawn, which opened at the end of the strip).
    mark = am.profile.hooks.mark()
    new_session_from(card_menu("t1"), w)
    new = wait_new_session(am, mark, pattern=r"\[nav\] open-new claude done new=([0-9a-f]{8})", mock=mock)
    wait_until(lambda: index_of(new) == index_of(t1) + 1, 10, what="the new session's tab right after t1's", describe=w.tabs.titles)
    assert index_of(t2) == index_of(new) + 1, w.tabs.titles()
    assert am.profile.hooks.find(r"\[nav\] sidepanel new-session next to " + t1.short, since=mark), "the card's own route was not taken"
    # 2. Fork session on t1's card (t1 is at rest: no interrupted-turn question): "t1 (fork)" right after t1's tab,
    #    before the tab step 1 opened.
    mark = am.profile.hooks.mark()
    fork_from(card_menu("t1"), w)
    fork = wait_new_session(am, mark, pattern=r"\[nav\] fork-managed-done new=([0-9a-f]{8})", mock=mock)
    wait_until(lambda: index_of(fork) == index_of(t1) + 1, 10, what="the fork's tab right after t1's", describe=w.tabs.titles)
    assert index_of(new) == index_of(fork) + 1, w.tabs.titles()
    assert fork.record().title == "t1 (fork)"


# ---- batch 2: restart, the hover card -----------------------------------------------------------------------


@pytest.mark.p1
@pytest.mark.flow("SP-06")
def test_panel_state_survives_a_restart(am, s1):
    """SP-06 phase 5 (F-RS): Sum off, GLOBAL and collapsed come back after a restart.

    Args:
        am: The app.
        s1: F-S.
    """
    panel = am.window.side_panel
    panel.set_sum(False)
    assert panel.toggle_scope() == "GLOBAL"
    panel.collapse()
    time.sleep(1.5)  # the window record's debounced save
    am.restart()
    panel = am.window.side_panel
    wait_until(panel.collapsed, 30, what="the panel collapsed after the restart")
    panel.expand()
    assert not panel.sum_on() and panel.scope() == "GLOBAL"


@pytest.mark.p1
@pytest.mark.flow("SP-04")
def test_sum_off_card_hover_opens_no_rich_card(am, s1):
    """SP-04 phase 2 — SP-K2, a FEATURE (the user's ruling of 2026-10-24; the suite had filed it as a known defect on
    2026-10-23): with Sum off, resting the pointer on a side-panel card opens NO rich session card, while the same
    hover on the session's TAB opens one. The tab's half is this test's control: it proves the input reaches XAML's
    tooltip service, so the card's silence is the app's behavior, not the test's. Measured on 0.8.0 and on the test
    build 0.8.1.1 (2026-10-23, runs g1full and fixall-0811): no popup window of the app over the card for the whole
    hold — although hooks.log still says "cards show the rich session tooltip" and SIDE_PANEL.md §2d describes the
    card beside the panel (the code's hover host for such cards stays in place, unused).

    Args:
        am: The app.
        s1: F-S.
    """
    w = am.window
    # Control: the tab header's rich card opens under the same input.
    w.tabs.get("t1").el.hover(glide=True, offset=(30, 16))
    wait_until(am.tooltips, 8, what="the tab's rich card (the control half)")
    inputs.glide(1200, 700)
    wait_until(lambda: not am.tooltips(), 5, what="the tab's card closed")
    w.side_panel.set_sum(False)
    card = w.side_panel.card("t1")
    card.title_el.hover(glide=True, offset=(40, 8))
    hold_true(lambda: not am.tooltips(), 8.0, what="no rich card over the side-panel card (SP-K2, a feature)")
