"""The launch dialogs (doc/agentmaster/flows/23-tab-context-menu.md TCM-14; AI_TITLES.md §14; the user's request of 2026-12-25):
the new-session card and the fork dialog take a TITLE and a FIRST MESSAGE, suggest titles, and give the session both.

Every test proves behavior no published release holds: needs_fix("TCM-F3"); deselect them on an older build with
`-m "not needs_fix"`. The suggested titles come from the scripted mock: the hidden `claude -p` that writes them inherits the app's
ANTHROPIC_BASE_URL, and the message typed in the dialog carries the script it answers from. The switch that lets a dialog ask by
itself (aiTitleOtherSessions) is OFF by default, so a test asks with ⟳, and no other test of the suite sees a request it did not
make. ⚠ Never ask for titles from a FORK without a message here: the source's conversation holds the mock scripts of its own turns.
"""
import time

import pytest

from amdriver import inputs, uia
from amdriver.session import wait_new_session
from amdriver.ui.launchdialogs import ForkDialog
from amdriver.ui.sidepanel import LauncherCard
from amdriver.waits import hold_true, wait_until

FORKED = r"\[nav\] fork-managed-done new=([0-9a-f]{8})"
OPENED = r"\[nav\] open-new claude done new=([0-9a-f]{8})"


def _focused_id() -> str:
    """The AutomationId of the element that has the keyboard.

    Returns:
        The id ("" when nothing has it).
    """
    el = uia.focused()
    return el.automation_id if el is not None else ""


def _open_fork(am, title: str) -> ForkDialog:
    """Open the fork dialog from a tab's menu.

    Args:
        am: The app.
        title: The tab.
    Returns:
        The dialog.
    """
    am.window.tabs.context_menu(title).choose("Fork session…")
    return ForkDialog.wait(am.window)


def _open_card(am, title: str) -> LauncherCard:
    """Open the new-session card from a tab's menu.

    Args:
        am: The app.
        title: The tab.
    Returns:
        The card.
    """
    am.window.tabs.context_menu(title).choose("New Session Here…")
    card = LauncherCard(am.window)
    wait_until(card.is_open, 5, what="the card the tab menu's line opens")
    return card


@pytest.mark.p0
@pytest.mark.flow("TCM-14")
@pytest.mark.needs_fix("TCM-F3")
def test_fork_dialog_of_a_session_at_rest(am, s1):
    """TCM-14 phase 1: "Fork session…" of a session at rest opens the short dialog — no question, [Fork] [Cancel] —, the caret in
    the message box, the fork's automatic name dim in the title box; Escape cancels it: nothing is forked and no ESC reaches the
    source's claude.

    Args:
        am: The app.
        s1: F-S (Waiting for you).
    """
    w = am.window
    mark = am.profile.hooks.mark()
    dialog = _open_fork(am, "t1")
    assert dialog.heading() == "Fork “t1”", dialog.heading()
    assert dialog.question() == "" and dialog.answers() == ["Fork", "Cancel"], (dialog.question(), dialog.answers())
    assert dialog.rows.title_status() == "automatic: t1 (fork)", dialog.rows.title_status()
    assert [p.name for p in dialog.pills()][0] == "Default" and dialog.pills()[0].item_status == "selected"
    wait_until(lambda: _focused_id() == "am.fork.message", 5, what="the caret in the message box", describe=_focused_id)
    inputs.keys("esc")
    wait_until(lambda: not dialog.is_open(), 5, what="Escape closes the dialog")
    am.profile.hooks.wait(rf"\[nav\] fork-answer {s1.short} -> cancelled", since=mark)
    time.sleep(1.5)  # a wrong fork would have logged by now
    assert not am.profile.hooks.find(r"fork-managed-begin", since=mark)
    assert w.tabs.titles().count("t1 (fork)") == 0 and s1.state == "WaitingForInput"


@pytest.mark.p0
@pytest.mark.flow("TCM-14")
@pytest.mark.needs_fix("TCM-F3")
def test_fork_with_a_title_and_a_first_message(am, s1, mock):
    """TCM-14 phase 2: a title and a first message typed in the fork dialog: Enter in the title box forks (it starts no new line),
    the fork opens under that title, and its first turn is that message, with the source's conversation before it. The source
    gets nothing.

    Args:
        am: The app.
        s1: F-S.
        mock: The scripted model.
    """
    w = am.window
    before = len(am.claude.user_prompts(s1.id))
    dialog = _open_fork(am, "t1")
    dialog.rows.type_message('take another road [[mock reply "on it"]]')
    dialog.rows.type_title("other road")
    assert dialog.rows.title_status() == "your own"
    mark, seq = am.profile.hooks.mark(), mock.last_seq()
    inputs.keys("enter")
    wait_until(lambda: not dialog.is_open(), 5, what="Enter forks")
    fork = wait_new_session(am, mark, pattern=FORKED, mock=mock)
    assert fork.record().title == "other road", fork.record().title
    assert w.tabs.titles().index("other road") == w.tabs.titles().index("t1") + 1, w.tabs.titles()
    first = mock.wait_prompt("take another road", since=seq)
    assert first["session"] == fork.id and first["n_msgs"] > 1, first
    wait_until(lambda: fork.state == "WaitingForInput", 60, what="the fork's first turn done", describe=lambda: fork.state)
    assert len(am.claude.user_prompts(s1.id)) == before  # the source is untouched


@pytest.mark.p0
@pytest.mark.flow("TCM-14")
@pytest.mark.needs_fix("TCM-F3")
def test_new_session_card_from_a_menu(am, s1, mock):
    """TCM-14 phase 3: "New Session Here…" opens the launcher card on the tab's folder, a Claude session, the caret in the message
    box (gray "(optional)" while empty). A typed message turns Launch into "Launch & send"; Enter launches right after the tab,
    and the message is the session's first prompt.

    Args:
        am: The app.
        s1: F-S.
        mock: The scripted model.
    """
    w = am.window
    card = _open_card(am, "t1")
    assert card.box().value.rstrip("\\") == str(s1.folder) and card.kind() == "Claude"
    assert "optional" in card.rows.message_box().name, card.rows.message_box().name
    assert card.rows.title_status() == "automatic: t1", card.rows.title_status()
    wait_until(lambda: _focused_id() == "am.launcher.message", 5, what="the caret in the message box", describe=_focused_id)
    assert card.launch_button().name == "Launch Claude"
    card.rows.type_message('start here [[mock reply "started"]]')
    wait_until(lambda: card.launch_button().name == "Launch & send", 5, what="the button says that it sends")
    mark, seq = am.profile.hooks.mark(), mock.last_seq()
    inputs.keys("enter")
    new = wait_new_session(am, mark, pattern=OPENED, mock=mock)
    wait_until(lambda: not card.is_open(), 5, what="the card closes after the launch")
    first = mock.wait_prompt("start here", since=seq)
    assert first["session"] == new.id, first
    tab, source = w.tabs.by_session(new.id), w.tabs.by_session(s1.id)
    assert tab is not None and source is not None and tab.index == source.index + 1, w.tabs.titles()


@pytest.mark.p1
@pytest.mark.flow("TCM-14")
@pytest.mark.needs_fix("TCM-F3")
def test_a_message_the_command_line_cannot_carry(am, s1, mock):
    """TCM-14 phase 4: a message that starts with "-" (a list) would be read as an option on Claude Code's command line, so it goes
    through the session's queue and into its input box once the session is up — whole, as one message.

    Args:
        am: The app.
        s1: F-S.
        mock: The scripted model.
    """
    card = _open_card(am, "t1")
    card.rows.type_message('- first line\n- second line [[mock reply "both"]]')
    mark, seq = am.profile.hooks.mark(), mock.last_seq()
    card.launch()
    new = wait_new_session(am, mark, pattern=OPENED, mock=mock)
    am.profile.hooks.wait(rf"\[first-message\] {new.short} queued", since=mark)
    first = mock.wait_prompt("- second line", since=seq, timeout_s=90)
    assert first["session"] == new.id and "- first line\n- second line" in first["user_text"].replace("\r\n", "\n"), first
    assert len(mock.prompts(since=seq, session=new.id)) == 1  # once


@pytest.mark.p1
@pytest.mark.flow("TCM-14")
@pytest.mark.needs_fix("TCM-F3")
def test_refresh_brings_three_titles(am, s1, mock):
    """TCM-14 phase 5: ⟳ asks for titles whatever the switch says: the first stands dim in the box, the two others below it; a click
    on one puts it into the box and lights it, and the first joins the others as the third; Tab takes the dim title as text; the
    session opens with the title picked, and nothing renames it afterwards.

    Args:
        am: The app.
        s1: F-S.
        mock: The scripted model.
    """
    card = _open_card(am, "t1")
    card.rows.type_message('fix the login flow [[mock reply "login flow fix\\nquic retry\\nbench table"]]')
    card.rows.refresh()
    card.rows.wait_titles("login flow fix", ["quic retry", "bench table"], timeout_s=40)
    card.rows.picks()[0].click()
    card.rows.wait_titles("quic retry", ["quic retry", "bench table", "login flow fix"])
    assert [p.item_status for p in card.rows.picks()] == ["selected", "", ""], [p.item_status for p in card.rows.picks()]
    # Tab in the title box takes the dim title as text; its pill stays lit.
    card.rows.title_box().click()
    inputs.keys("tab")
    wait_until(lambda: card.rows.title() == "quic retry", 5, what="Tab takes the dim title", describe=card.rows.title)
    assert _focused_id() == "am.launcher.title", _focused_id()
    mark = am.profile.hooks.mark()
    card.launch()
    new = wait_new_session(am, mark, pattern=OPENED, mock=mock)
    assert new.record().title == "quic retry", new.record().title
    hold_true(lambda: new.record().title == "quic retry", 5, what="the picked title stays")


@pytest.mark.p1
@pytest.mark.flow("TCM-14")
@pytest.mark.needs_fix("TCM-F4")
def test_refresh_goes_on_in_the_same_conversation(am, s1, mock):
    """TCM-14 phase 5: ⟳ pressed again asks the SAME hidden claude for three more: the second request carries the first question and
    its answer, and says only how many more; the three new titles replace the old ones. Closing the card ends that claude.

    Args:
        am: The app.
        s1: F-S.
        mock: The scripted model.
    """
    card = _open_card(am, "t1")
    card.rows.type_message('fix the login flow [[mock say "login flow fix\\nquic retry\\nbench table"; next; '
                           'reply "auth bug\\nretry flags\\ntable view"]]')
    mark, seq = am.profile.hooks.mark(), mock.last_seq()
    card.rows.refresh()
    card.rows.wait_titles("login flow fix", ["quic retry", "bench table"], timeout_s=40)
    card.rows.refresh()
    card.rows.wait_titles("auth bug", ["retry flags", "table view"], timeout_s=40)
    asked = mock.requests(since=seq, kind="titles")
    assert len(asked) == 2 and asked[0]["session"] == asked[1]["session"], asked
    assert asked[1]["n_msgs"] > asked[0]["n_msgs"] and "Answer with 3 more" in asked[1]["user_text"], asked[1]
    am.profile.hooks.wait(r"\[ai-title\] titles #\d+ -> .*3 more in the same conversation", since=mark)
    inputs.keys("esc")
    wait_until(lambda: not card.is_open(), 5, what="Escape closes the card")


@pytest.mark.p1
@pytest.mark.flow("TCM-14")
@pytest.mark.needs_fix("TCM-F3")
def test_typed_text_survives_a_click_outside(am, s1):
    """TCM-14 phase 6: the card closed by a click outside keeps what was typed for its next open; Escape throws it away.

    Args:
        am: The app.
        s1: F-S (its terminal takes the click).
    """
    w = am.window
    card = w.tabs.open_launcher()
    card.rows.type_message("half a thought")
    terminal = w.terminal.element()
    terminal.click(offset=(terminal.rect[2] - 80, terminal.rect[3] - 90))  # its far corner: the card hangs under the strip's +
    wait_until(lambda: not card.is_open(), 5, what="a click outside closes the card")
    card = w.tabs.open_launcher()
    wait_until(lambda: card.rows.message() == "half a thought", 5, what="the typed message is back", describe=card.rows.message)
    for _ in range(3):  # the folder list first, then the card
        if not card.is_open():
            break
        inputs.keys("esc")
        time.sleep(0.4)
    assert not card.is_open()
    card = w.tabs.open_launcher()
    assert card.rows.message() == "", card.rows.message()
    assert s1.state == "WaitingForInput"


@pytest.mark.p1
@pytest.mark.slow
@pytest.mark.flow("INT-06")
@pytest.mark.needs_fix("TCM-F3")
def test_a_forks_message_waits_for_the_turn(am, s1, mock):
    """TCM-14 phase 7, INT-06 phase 2: a fork of a session in the middle of a turn asks, its question above its explanation; with a
    message typed the explanation says when it is sent, and after "Fork uninterrupted" the fork runs the turn first: the message
    is its next one.

    Args:
        am: The app.
        s1: F-S.
        mock: The scripted model.
    """
    s1.ask('long job [[mock say "working"; hold g; reply "job done"]]', wait="sent")
    dialog = _open_fork(am, "t1")
    assert dialog.question() == "Fork a session in the middle of a turn?", dialog.question()
    assert dialog.answers() == ["Fork interrupted", "Fork uninterrupted", "Cancel"], dialog.answers()
    texts = dialog.element().texts(max_depth=8)
    assert any(t.startswith("Fork interrupted:") and "waits for you" in t for t in texts), texts
    dialog.rows.type_message('and then this [[mock reply "that too"]]')
    wait_until(lambda: any("then gets your message" in t for t in dialog.element().texts(max_depth=8)), 5, what="the explanation speaks of the message")
    mark, seq = am.profile.hooks.mark(), mock.last_seq()
    dialog.press("Fork uninterrupted")
    fork = wait_new_session(am, mark, pattern=FORKED, mock=mock)
    # The fork goes on with the turn: its request waits at the same gate, and the message is not sent into it.
    wait_until(lambda: mock.requests(session=fork.id, since=seq, kind="main"), 60, what="the fork runs the turn")
    hold_true(lambda: not any("and then this" in e.get("user_text", "") for e in mock.requests(session=fork.id, since=seq, kind="main")), 6,
              what="the message waits while the turn runs")
    mock.release("g")
    first = mock.wait_prompt("and then this", since=seq, timeout_s=90)
    assert first["session"] == fork.id, first
