"""The tab's context menu (doc/agentmaster/flows/23-tab-context-menu.md, TCM).

Every test right-clicks a tab and works the menu the way a user does: hover a ▸ to open a submenu, click an item.
The checks read the menu itself (UI Automation: what is shown, what is enabled), the engine's record
(sessions.json, the session store), the log's [nav] trail, the clipboard, the processes and the mock.
"""
import json
import time

import pytest

from amdriver import inputs, uia, win32
from amdriver.session import wait_new_session, wait_until_no_claude
from amdriver.ui.dialogs import Dialog
from amdriver.ui.launchdialogs import FORK_ASKS, ForkDialog, fork_from, new_session_from
from amdriver.ui.menus import Menu
from amdriver.waits import hold_true, wait_until

SHELL = "Administrator: Windows PowerShell"
"""The default tab of a fresh window in the guest (Windows PowerShell; the guest's user is an administrator)."""

SESSION_MENU = [
    "Rename tab (F2)", "Copy", "Show Transcript", "Mark Unread", "Open In Explorer", "Move to Idle/Done",
    "Favorite", "Tags", "Split tab", "Move tab", "Change tab color", "Export text", "Find", "New Session Here",
    "Restart session", "Fork session", "Deactivate", "Close", "Close tab",
]
SESSION_MENU_WITH_FILTER = (SESSION_MENU[:SESSION_MENU.index("Tags") + 1] + ["Filter"]
                            + SESSION_MENU[SESSION_MENU.index("Tags") + 1:])
"""SESSION_MENU with the tab menu's "Filter ▸" right under Tags — the side panel card menu's Filter lines for the tab's
session (SIDE_PANEL.md §2l "The Folder line's own click, and the tab menu's Filter"; flows/23 TCM-10). A build of the branch
since 2026-11-14 (8c7960496) holds it; no published release does yet, so test_menu_fits_the_tab accepts both forms."""
SHOW_TRANSCRIPT = "Show Transcript"
"""The tab menu's Show Transcript item as every published release names it (SESSION_MENU holds this form)."""
SHOW_TRANSCRIPT_F4 = "Show Transcript (F4)"
"""The same item since 2026-11-26: its label names F4, the agentShowSessionTranscript action's default key, as "Rename tab
(F2)" names F2 (TRANSCRIPT_OVERLAY.md §3m; flows/23's menu table). No published release holds it yet, so
test_menu_fits_the_tab folds it back into SHOW_TRANSCRIPT before comparing, and TCM-05 clicks whichever form is shown."""
UNDER_RENAME = ["Rename Automatically", "Set Note… (F3)"]
"""The session tab menu's lines right under "Rename tab (F2)", in order, each only on a build that has it: Rename Automatically
since 2026-12-24 (AI_TITLES.md §13; flows/23 TCM-12) and Set Note… (F3) since 2026-11-16 (SESSION_NOTES.md §3a). SESSION_MENU is
the menu without them, so test_menu_fits_the_tab checks their place and takes them out before comparing."""
SESSION_SUBMENUS = ["Copy", "Move tab", "New Session Here", "Fork session", "Deactivate", "Close"]
"""The session tab menu's lines that open a submenu, in order, on a build without the Filter line."""
SESSION_SUBMENUS_WITH_FILTER = ["Copy", "Filter", "Move tab", "New Session Here", "Fork session", "Deactivate", "Close"]
"""SESSION_SUBMENUS on a build with the tab menu's Filter ▸ (it is a submenu, right under Tags)."""
LAUNCH_LINES = ("New Session Here", "Fork session")
"""The two lines that start a session. On a build since 2026-12-25 they open a dialog in one click and end in "…" (flows/23
TCM-07, TCM-14); before, they are submenus of models. The lists here hold the old names: test_menu_fits_the_tab takes the "…"
off before comparing, and checks for itself that a line with it is no submenu."""
SHELL_MENU = [
    "Rename tab (F2)", "Split tab", "Move tab", "Change tab color", "Export text", "Find", "New Session Here",
    "Restart session", "Fork session", "Close", "Close tab",
]
COPY_MENU = ["Session Id", "Copy Path", "Copy Branch Name", "Copy Current Prompt", "Claude Launch CLI", "Summary",
             "Transcript"]
TRANSCRIPT_MENU = ["Show", "Default", "Max", "Full", "Compact", "Minimal"]
DEACTIVATE_MENU = ["Deactivate Tab", "Tabs to the Left", "Tabs to the Right", "Other Tabs", "Of Same Folder",
                   "Other of Same Folder", "All Tabs"]
DEACTIVATE_IDLE = "Deactivate All Idle Tabs"
"""Deactivate ▸'s item after DEACTIVATE_MENU since 2026-10-24 (0.8.1 holds it; 0.8.0 ends at "All Tabs").
test_menu_fits_the_tab accepts the submenu with or without it, so it passes on every build;
test_tab_lifecycle.py::test_deactivate_all_idle_tabs (needs_fix "TAB-F1") proves the item."""
DEACTIVATE_WAITING = "Deactivate All Waiting-for-you"
"""Deactivate ▸'s last item since 2026-11-04, after DEACTIVATE_IDLE (no published release holds it yet; 0.8.1 ends at
DEACTIVATE_IDLE). test_menu_fits_the_tab accepts all three forms; test_tab_lifecycle.py::
test_deactivate_all_waiting_tabs (needs_fix "TAB-F2") proves the item."""
CLOSE_MENU_SESSION = ["Close tabs to the left", "Close tabs to the right", "Close other tabs", "Of Same Folder",
                      "Other of Same Folder", "Close all tabs", "★ Favorite & close all tabs"]
"""Close ▸ on a session tab with one pane ("Close pane" shows only when the tab is split)."""
MOVE_MENU = ["Move tab to new window", "Move right", "Move left", "Move to start", "Move to end"]
SENTINEL = "e2e-clipboard-sentinel"


def _copy(am, title: str, *path: str) -> str:
    """Choose a Copy ▸ item on a tab and return what reached the clipboard.

    Args:
        am: The app.
        title: The tab.
        *path: The submenu path under Copy ▸ (e.g. "Session Id", or "Transcript", "Default").
    Returns:
        The clipboard's text once it changed.
    Raises:
        WaitTimeout: When the clipboard did not change.
    """
    win32.set_clipboard_text(SENTINEL)
    am.window.tabs.context_menu(title).choose_path("Copy", *path)
    return wait_until(lambda: (lambda t: t if t != SENTINEL else None)(win32.clipboard_text()), 15.0,
                      what=f"the clipboard after Copy ▸ {' ▸ '.join(path)}")


# ---- TCM-01 -------------------------------------------------------------------------------------------


@pytest.mark.p0
@pytest.mark.flow("TCM-01")
def test_menu_fits_the_tab(am, s1):
    """TCM-01 phases 1–3: the session tab's menu, the shell tab's, and a dormant tab's.

    Args:
        am: The app.
        s1: F-S.
    """
    w = am.window
    # 1. The session tab, Waiting for you: every session item, in order.
    menu = w.tabs.context_menu("t1")
    # A build since 2026-11-14 has Filter ▸ under Tags (SESSION_MENU_WITH_FILTER); an older one has not. A build since
    # 2026-11-26 names F4 in Show Transcript's label (SHOW_TRANSCRIPT_F4): folded back to the plain form, so the same two
    # lists hold either way.
    names = [SHOW_TRANSCRIPT if n == SHOW_TRANSCRIPT_F4 else n for n in menu.names()]
    asks = f"{LAUNCH_LINES[0]}…" in names  # a build whose two launch lines open their dialogs
    names = [n[:-1] if n[:-1] in LAUNCH_LINES else n for n in names]
    # What stands right under Rename depends on the build (UNDER_RENAME): it must be there and in that order, then it goes.
    under_rename = [n for n in UNDER_RENAME if n in names]
    assert names[1:1 + len(under_rename)] == under_rename, names
    names = [n for n in names if n not in under_rename]
    assert names in (SESSION_MENU, SESSION_MENU_WITH_FILTER), names
    subs = [i.name for i in menu.items() if i.is_sub]
    assert subs in [[n for n in lines if not (asks and n in LAUNCH_LINES)] for lines in (SESSION_SUBMENUS, SESSION_SUBMENUS_WITH_FILTER)], subs
    copy = menu.submenu("Copy")
    assert copy.names() == COPY_MENU
    assert copy.submenu("Transcript").names() == TRANSCRIPT_MENU
    menu.close()
    menu = w.tabs.context_menu("t1")
    deactivate_names = menu.submenu("Deactivate").names()
    # 0.8.0's submenu ends at "All Tabs"; 0.8.1 adds DEACTIVATE_IDLE after it (TAB-F1); a build of the branch since
    # 2026-11-04 adds DEACTIVATE_WAITING after that (TAB-F2).
    assert deactivate_names in (DEACTIVATE_MENU, DEACTIVATE_MENU + [DEACTIVATE_IDLE],
                                DEACTIVATE_MENU + [DEACTIVATE_IDLE, DEACTIVATE_WAITING]), deactivate_names
    menu.close()
    menu = w.tabs.context_menu("t1")
    close = menu.submenu("Close")
    assert close.names() == CLOSE_MENU_SESSION
    menu.close()
    menu = w.tabs.context_menu("t1")
    assert menu.submenu("Move tab").names() == MOVE_MENU
    menu.close()
    if not asks:  # the models and presets are the dialogs' pills now (TCM-14)
        menu = w.tabs.context_menu("t1")
        fork = menu.submenu("Fork session")
        assert fork.names()[:2] == ["Default", "Specify…"] and "Add presets…" in fork.names()
        menu.close()

    # 2. The shell tab: no session item, no Deactivate; Fork session is Windows Terminal's plain duplicate, without a "…".
    menu = w.tabs.context_menu(SHELL)
    assert menu.names() == [f"{n}…" if asks and n == LAUNCH_LINES[0] else n for n in SHELL_MENU]
    assert not menu.item("Fork session").is_sub and menu.item(f"{LAUNCH_LINES[0]}…" if asks else LAUNCH_LINES[0]).is_sub != asks
    close = menu.submenu("Close")
    assert "Of Same Folder" not in close.names() and "Other of Same Folder" not in close.names()
    assert "★ Favorite & close all tabs" in close.names()  # the WINDOW holds a managed session
    menu.close()

    # 3. Dormant: Deactivate Tab parks it; the menu then leads with Activate and grays Deactivate Tab.
    pid_before = s1.claude_pids()
    assert pid_before, "the session's claude.exe is not running"
    w.tabs.context_menu("t1").choose_path("Deactivate", "Deactivate Tab")
    wait_until_no_claude(am, s1)
    menu = w.tabs.context_menu("t1")
    assert menu.names()[0] == "Activate Tab (Shift+Click)"
    deactivate = menu.submenu("Deactivate")
    assert not deactivate.enabled("Deactivate Tab")
    assert deactivate.enabled("All Tabs") and deactivate.enabled("Of Same Folder")
    menu.close()
    # Activate starts it in place: a new claude, the same conversation.
    w.tabs.context_menu("t1").choose("Activate Tab (Shift+Click)")
    wait_until(lambda: s1.claude_pids(), 30, what="the activated session's claude")
    assert s1.claude_pids() != pid_before


@pytest.mark.p1
@pytest.mark.flow("TCM-01")
def test_triage_item_follows_the_state(am, s1):
    """TCM-01 E1 + TCM-09 phase 5: the triage item's direction follows the session's state, and moves it.

    Args:
        am: The app.
        s1: F-S (Waiting for you).
    """
    w = am.window
    pid = s1.claude_pids()
    w.tabs.context_menu("t1").choose("Move to Idle/Done")
    s1.wait_state("Idle", timeout_s=10)
    menu = w.tabs.context_menu("t1")
    assert "Move to Waiting-for-you" in menu.names() and "Move to Idle/Done" not in menu.names()
    menu.choose("Move to Waiting-for-you")
    s1.wait_state("WaitingForInput", timeout_s=10)
    assert s1.claude_pids() == pid  # the triage move never touches the claude
    # Running: the item is hidden while a turn runs (a held turn, released afterwards).
    s1.ask('hold on [[mock say "working"; hold g1; reply "done"]]', wait="sent")
    am.mock.wait_holding("g1", timeout_s=30)
    s1.wait_state("Running", timeout_s=15)
    menu = w.tabs.context_menu("t1")
    assert not any(n.startswith("Move to ") for n in menu.names()), menu.names()
    menu.close()
    am.mock.release("g1")
    s1.wait_state("WaitingForInput", timeout_s=30)


# ---- TCM-02 -------------------------------------------------------------------------------------------


@pytest.mark.p1
@pytest.mark.flow("TCM-02")
def test_position_decides_what_is_enabled(am, s2):
    """TCM-02: the left-most, right-most and middle tabs gray exactly the items that could reach no tab.

    Args:
        am: The app.
        s2: F-S2 (tabs: the shell, t1, t2).
    """
    w = am.window
    assert w.tabs.titles() == [SHELL, "t1", "t2"]

    def states(title: str, sub: str) -> dict:
        """The enabled state of a submenu's items on one tab.

        Args:
            title: The tab.
            sub: The submenu.
        Returns:
            {item: enabled}.
        """
        menu = w.tabs.context_menu(title)
        try:
            return {i.name: i.enabled for i in menu.submenu(sub).items()}
        finally:
            Menu.dismiss_all(am)

    left_close, right_close = states(SHELL, "Close"), states("t2", "Close")
    assert not left_close["Close tabs to the left"] and left_close["Close tabs to the right"]
    assert right_close["Close tabs to the left"] and not right_close["Close tabs to the right"]
    left_move, right_move, mid_move = states(SHELL, "Move tab"), states("t2", "Move tab"), states("t1", "Move tab")
    assert not left_move["Move left"] and not left_move["Move to start"]
    assert left_move["Move right"] and left_move["Move to end"]
    assert not right_move["Move right"] and not right_move["Move to end"]
    assert right_move["Move left"] and right_move["Move to start"]
    assert all(mid_move.values()), mid_move
    mid_deactivate, right_deactivate = states("t1", "Deactivate"), states("t2", "Deactivate")
    assert all(mid_deactivate.values()), mid_deactivate
    assert not right_deactivate["Tabs to the Right"] and right_deactivate["Tabs to the Left"]


# ---- TCM-03 -------------------------------------------------------------------------------------------


@pytest.mark.p0
@pytest.mark.flow("TCM-03")
def test_rename_renames_the_session_everywhere(am, s1):
    """TCM-03 phase 1 and edges E2–E3: one title on every surface; surrounding spaces trimmed; Esc cancels.

    Args:
        am: The app.
        s1: F-S.
    """
    w = am.window
    mark = am.profile.hooks.mark()
    w.tabs.rename("t1", "alpha")
    w.tabs.wait_tab("alpha")
    w.wait_title("alpha")
    am.profile.wait_session(lambda s: s.id == s1.id and s.title == "alpha", 10, what="the renamed title on disk")
    w.side_panel.wait_card("alpha")
    am.profile.hooks.wait(r"\[nav\] rename", since=mark)
    page = w.manager.open()
    page.wait_card("alpha")
    s1.select()
    # E2: surrounding spaces are trimmed.
    w.tabs.rename("alpha", "  beta  ")
    w.tabs.wait_tab("beta")
    am.profile.wait_session(lambda s: s.id == s1.id and s.title == "beta", 10, what="the trimmed title on disk")
    # E3: Esc cancels.
    w.tabs.context_menu("beta").choose("Rename tab (F2)")
    box = wait_until(w.tabs.rename_box, 5.0, what="the rename box")
    box.focus()
    inputs.keys("ctrl+a")
    inputs.type_text("gamma")
    inputs.keys("esc")
    wait_until(lambda: w.tabs.rename_box() is None, 5.0, what="the box to close")
    time.sleep(1.5)  # a wrong commit would show by now
    assert w.tabs.find("beta") is not None and s1.title == "beta"


@pytest.mark.p1
@pytest.mark.flow("TCM-03")
@pytest.mark.known_defect("TCM-K1")
def test_known_defect_blank_rename_shows_claudes_own_title(am, s1):
    """TCM-K1 (expected failure once fixed): a blank rename is refused for the SESSION (sessions.json keeps the title)
    but the TAB then shows Claude Code's own terminal title ("✳ <Claude's session title>") instead of the session's —
    the one-title rule (CLAUDE.md Rule #11) broken. `_SyncClaudeTitleFromTab` is meant to re-pin the managed name on
    an emptied rename; measured on 0.8.0 (2026-10-23), the tab is left floating with the OSC title.

    The test asserts TODAY's behavior; when it starts failing, the defect is fixed: assert the tab reads "alpha".

    Args:
        am: The app.
        s1: F-S.
    """
    w = am.window
    w.tabs.rename("t1", "alpha")
    am.profile.wait_session(lambda s: s.id == s1.id and s.title == "alpha", 10, what="the renamed title on disk")
    w.tabs.context_menu("alpha").choose("Rename tab (F2)")
    box = wait_until(w.tabs.rename_box, 5.0, what="the rename box")
    box.focus()
    inputs.keys("ctrl+a", "delete", "shift+enter")
    wait_until(lambda: w.tabs.rename_box() is None, 5.0, what="the box to close")
    time.sleep(1.5)  # the re-pin would have happened by now
    assert s1.title == "alpha"  # the session's title is kept (correct)
    tab_title = w.tabs.items()[1].title
    assert tab_title != "alpha" and "Mock session title" in tab_title, tab_title  # expected: "alpha"


# ---- TCM-04 -------------------------------------------------------------------------------------------


@pytest.mark.p1
@pytest.mark.flow("TCM-04")
def test_copy_puts_the_sessions_facts_on_the_clipboard(am, mock):
    """TCM-04: each Copy ▸ item copies one fact of the session.

    Args:
        am: The app.
        mock: The scripted model.
    """
    folder = am.iso.git_folder("t1", branch="feature/x")
    s1 = am.launch("t1")
    assert str(s1.folder) == str(folder)
    w = am.window
    mark = am.profile.hooks.mark()
    assert _copy(am, "t1", "Session Id") == s1.id
    assert _copy(am, "t1", "Copy Path").rstrip("\\") == str(folder)
    assert _copy(am, "t1", "Copy Branch Name") == "feature/x"
    cli = _copy(am, "t1", "Claude Launch CLI")
    assert cli.startswith("& ") and "claude.exe" in cli.lower() and s1.id in cli and "--settings" in cli
    summary = _copy(am, "t1", "Summary")
    assert s1.id in summary and "ready" in summary
    transcript = _copy(am, "t1", "Transcript", "Default")
    assert "ready" in transcript
    # The unsent draft: typed, not sent; the copy reads it live and leaves it in the box.
    w.terminal.focus()
    w.terminal.type("draft text")
    wait_until(lambda: (w.terminal.input_box() or None) and w.terminal.input_box().draft == "draft text", 10,
               what="the draft in the box")
    assert _copy(am, "t1", "Copy Current Prompt") == "draft text"
    assert w.terminal.input_box().draft == "draft text"
    fields = [m.group(1) for m in am.profile.hooks.find(r"\[nav\] copy ([a-z-]+)", since=mark)]
    for field in ("session-id", "path", "branch", "claude-cli", "summary", "transcript-default", "current-prompt"):
        assert field in fields, fields


# ---- TCM-05 -------------------------------------------------------------------------------------------


@pytest.mark.p1
@pytest.mark.flow("TCM-05")
def test_show_transcript_mark_unread_favorite(am, s2):
    """TCM-05 phases 1, 2 and 4: Show Transcript opens and Esc closes; Mark Unread is logged; Favorite flips.

    Args:
        am: The app.
        s2: F-S2.
    """
    a, b = s2
    w = am.window
    mark = am.profile.hooks.mark()
    # The item's label names F4 on a build since 2026-11-26 (SHOW_TRANSCRIPT_F4); click whichever form this build shows.
    menu = w.tabs.context_menu("t1")
    menu.choose(SHOW_TRANSCRIPT_F4 if menu.has(SHOW_TRANSCRIPT_F4) else SHOW_TRANSCRIPT)
    am.profile.hooks.wait(rf"\[nav\] transcript-show {a.short}", since=mark)
    time.sleep(1.0)
    inputs.keys("esc")
    am.profile.hooks.wait(rf"\[nav\] transcript-close {a.short} \(esc", since=mark)
    # Mark Unread on t1 while t2 is selected.
    b.select()
    w.tabs.context_menu("t1").choose("Mark Unread")
    am.profile.hooks.wait(r"\[nav\] mark-unread", since=mark)
    # Favorite: the label flips, the store records it, Unfavorite reverses.
    w.tabs.context_menu("t2").choose("Favorite")
    wait_until(lambda: am.profile.session_store(b.id).get("favorite") in (True, "true", "1", 1), 10,
               what="the star in the session store", describe=lambda: am.profile.session_store(b.id))
    menu = w.tabs.context_menu("t2")
    assert "Unfavorite" in menu.names() and "Favorite" not in menu.names()
    menu.choose("Unfavorite")
    wait_until(lambda: am.profile.session_store(b.id).get("favorite") in (None, False, "false", "0", 0), 10,
               what="the star removed", describe=lambda: am.profile.session_store(b.id))


@pytest.mark.p1
@pytest.mark.flow("TCM-05")
def test_open_in_explorer_opens_the_folder(am, s1):
    """TCM-05 phase 3: Open In Explorer opens a File Explorer window on the session's folder.

    Args:
        am: The app.
        s1: F-S.
    """
    before = {w.hwnd for w in win32.top_windows() if w.cls == "CabinetWClass"}
    mark = am.profile.hooks.mark()
    am.window.tabs.context_menu("t1").choose("Open In Explorer")
    am.profile.hooks.wait(r"\[nav\] open-path", since=mark)
    new = wait_until(lambda: [w for w in win32.top_windows() if w.cls == "CabinetWClass" and w.hwnd not in before],
                     15, what="a File Explorer window")
    try:
        # File Explorer titles its window "File Explorer" while it loads, then by the folder.
        wait_until(lambda: any(x.title.startswith("t1") for x in win32.top_windows() if x.hwnd == new[0].hwnd), 15,
                   what="the Explorer window titled by the folder",
                   describe=lambda: [x.title for x in win32.top_windows() if x.hwnd == new[0].hwnd])
    finally:
        for w in new:
            win32.post_close(w.hwnd)


# ---- TCM-06 -------------------------------------------------------------------------------------------


@pytest.mark.p1
@pytest.mark.flow("TCM-06")
def test_move_tab_reorders_the_strip(am, s2):
    """TCM-06 phases 1–2: Move to start / end / left / right on a tab.

    Args:
        am: The app.
        s2: F-S2 (the shell, t1, t2).
    """
    w = am.window
    mark = am.profile.hooks.mark()
    w.tabs.context_menu("t2").choose_path("Move tab", "Move to start")
    wait_until(lambda: w.tabs.titles() == ["t2", SHELL, "t1"], 5, what="t2 first", describe=w.tabs.titles)
    am.profile.hooks.wait(r"\[nav\] tab-move .*idx=2 -> 0", since=mark)
    assert w.tabs.selected().title == "t2"  # it was selected and stays so
    w.tabs.context_menu("t2").choose_path("Move tab", "Move to end")
    wait_until(lambda: w.tabs.titles() == [SHELL, "t1", "t2"], 5, what="t2 last", describe=w.tabs.titles)
    w.tabs.context_menu("t2").choose_path("Move tab", "Move left")
    wait_until(lambda: w.tabs.titles() == [SHELL, "t2", "t1"], 5, what="t2 one left", describe=w.tabs.titles)
    w.tabs.context_menu("t2").choose_path("Move tab", "Move right")
    wait_until(lambda: w.tabs.titles() == [SHELL, "t1", "t2"], 5, what="t2 back", describe=w.tabs.titles)


# ---- TCM-07 -------------------------------------------------------------------------------------------


@pytest.mark.p0
@pytest.mark.flow("TCM-07")
def test_fork_session_branches_the_conversation(am, s1, mock):
    """TCM-07 phase 2 and E1: Fork session (its dialog's Fork, or ▸ Default before 2026-12-25) opens "t1 (fork)" next to the
    source, carrying the conversation; a fork of the fork is "(fork 2)".

    Args:
        am: The app.
        s1: F-S.
        mock: The scripted model.
    """
    w = am.window
    s1.ask('first words [[mock reply "noted"]]')
    turns_before = len(am.claude.user_prompts(s1.id))
    mark = am.profile.hooks.mark()
    fork_from(w.tabs.context_menu("t1"), w)
    fork = wait_new_session(am, mark, pattern=r"\[nav\] fork-managed-done new=([0-9a-f]{8})", mock=mock)
    assert fork.id != s1.id
    assert fork.record().title == "t1 (fork)"
    w.tabs.wait_selected("t1 (fork)")
    assert w.tabs.titles().index("t1 (fork)") == w.tabs.titles().index("t1") + 1
    w.terminal.wait_input_box()
    seq = mock.last_seq()
    fork.ask('after the fork [[mock reply "forked"]]')
    first = [e for e in mock.requests(session=fork.id, since=seq, kind="main")][0]
    assert first["n_msgs"] > 1, first  # the fork's model call carries the source's conversation
    assert len(am.claude.user_prompts(s1.id)) == turns_before  # the source is untouched
    # E1: a fork of the fork.
    mark = am.profile.hooks.mark()
    fork_from(w.tabs.context_menu("t1 (fork)"), w)
    fork2 = wait_new_session(am, mark, pattern=r"\[nav\] fork-managed-done new=([0-9a-f]{8})", mock=mock)
    assert fork2.record().title == "t1 (fork 2)"


@pytest.mark.p0
@pytest.mark.flow("TCM-07")
def test_new_session_here_starts_a_fresh_session(am, s1, mock):
    """TCM-07 phase 1: New Session Here (its card's Launch, or ▸ Default before 2026-12-25) starts a new, independent session in
    the same folder.

    Args:
        am: The app.
        s1: F-S.
        mock: The scripted model.
    """
    w = am.window
    first_turn_of_s1 = [e for e in mock.requests(session=s1.id, kind="main") if e.get("k", 0) == 0][0]
    mark = am.profile.hooks.mark()
    new_session_from(w.tabs.context_menu("t1"), w)
    new = wait_new_session(am, mark, pattern=r"\[nav\] open-new claude done new=([0-9a-f]{8})", mock=mock)
    assert new.id != s1.id and new.record().working_dir.rstrip("\\") == str(s1.folder)
    assert len([t for t in w.tabs.titles() if t == "t1"]) == 2  # same folder, same derived title
    w.terminal.wait_input_box()
    seq = mock.last_seq()
    w.terminal.submit('fresh start [[mock reply "hi"]]')
    first = mock.wait_prompt("fresh start", since=seq)
    # A fresh conversation: its first request is as long as t1's FIRST request was (nothing of t1's history).
    assert first["session"] == new.id and first["n_msgs"] == first_turn_of_s1["n_msgs"], (first, first_turn_of_s1)


# ---- TCM-08 -------------------------------------------------------------------------------------------


@pytest.mark.p0
@pytest.mark.flow("TCM-08")
def test_restart_session_resumes_the_same_conversation(am, s1, mock):
    """TCM-08: Restart session ends the claude and resumes the same conversation in the same tab.

    Args:
        am: The app.
        s1: F-S.
        mock: The scripted model.
    """
    w = am.window
    pids = s1.claude_pids()
    mark = am.profile.hooks.mark()
    w.tabs.context_menu("t1").choose("Restart session")
    # The tab menu's Restart logs the mechanism line (the board's / tree's Restart adds [nav] restart-begin/done).
    am.profile.hooks.wait(rf"\[restart\] claude {s1.id} \(resume\)", since=mark, timeout_s=30)
    wait_until(lambda: s1.claude_pids() and s1.claude_pids() != pids, 30, what="a new claude for the session")
    w.terminal.wait_input_box()
    assert w.tabs.selected().title == "t1"
    seq = mock.last_seq()
    s1.ask('after restart [[mock reply "still here"]]')
    first = [e for e in mock.requests(session=s1.id, since=seq, kind="main")][0]
    assert first["n_msgs"] > 1  # the resumed conversation came along
    time.sleep(3)
    assert s1.record().id == s1.id and w.tabs.find("t1") is not None  # not archived afterwards


# ---- TCM-09 -------------------------------------------------------------------------------------------


@pytest.mark.p0
@pytest.mark.flow("TCM-09")
def test_close_tab_asks_and_keeps_the_session(am, s2):
    """TCM-09 phases 1–3: Close tab asks; Cancel keeps; Close archives (record and transcript kept);
    ★ Favorite & Close also stars.

    Args:
        am: The app.
        s2: F-S2.
    """
    a, b = s2
    w = am.window
    w.tabs.context_menu("t1").choose("Close tab")
    dlg = Dialog.wait(am, title="Close session?")
    assert dlg.buttons() == ["Close", "★ Favorite & Close", "Cancel"]
    dlg.press("Cancel")
    assert w.tabs.find("t1") is not None and a.claude_pids()
    mark = am.profile.hooks.mark()
    w.tabs.context_menu("t1").choose("Close tab")
    Dialog.wait(am, title="Close session?").press("Close")
    w.tabs.wait_gone("t1")
    am.profile.hooks.wait(rf"\[nav\] close-done.*{a.short}|\[nav\] close-done", since=mark)
    wait_until_no_claude(am, a)
    assert am.profile.session(a.id) is not None  # kept, resumable from Sessions
    assert am.claude.transcript_path(a.id) is not None  # nothing on disk deleted
    w.tabs.context_menu("t2").choose("Close tab")
    Dialog.wait(am, title="Close session?").press("★ Favorite & Close")
    w.tabs.wait_gone("t2")
    wait_until(lambda: am.profile.session_store(b.id).get("favorite") in (True, "true", "1", 1), 10,
               what="the star", describe=lambda: am.profile.session_store(b.id))


@pytest.mark.p1
@pytest.mark.flow("TCM-09")
def test_close_other_tabs_asks_once(am, s2):
    """TCM-09 phase 4: Close ▸ Close other tabs over two sessions asks ONE question.

    Args:
        am: The app.
        s2: F-S2.
    """
    w = am.window
    w.tabs.context_menu(SHELL).choose_path("Close", "Close other tabs")
    dlg = Dialog.wait(am)
    assert "Close All" in dlg.buttons() and "Cancel All" in dlg.buttons(), dlg.buttons()
    dlg.press("Close All")
    wait_until(lambda: w.tabs.titles() == [SHELL], 15, what="only the shell left", describe=w.tabs.titles)
    assert Dialog.find(am) is None  # one question, not one per session


# ---- TCM-11 + TCM-13 · a click on a ▸ line itself ---------------------------------------------------------------


@pytest.mark.p1
@pytest.mark.flow("TCM-11")
@pytest.mark.needs_fix("TCM-F1")
def test_click_on_deactivate_parks_this_tab(am, s2):
    """TCM-11 phases 1, 2 and 4: a click on the Deactivate line itself parks this tab and no other, without a question,
    like its Deactivate Tab; resting on the line only opens the submenu; on a tab that is already parked the click parks
    nothing (Deactivate Tab is grayed) and only opens the submenu.

    A build of the branch since 2026-11-14 holds the line's own click, no published release does: needs_fix("TCM-F1").

    Args:
        am: The app.
        s2: F-S2 (tabs: the shell, t1, t2).
    """
    a, b = s2
    w = am.window
    # 2. Resting on the line opens the submenu and parks nothing.
    mark = am.profile.hooks.mark()
    menu = w.tabs.context_menu("t1")
    assert menu.submenu("Deactivate").names()[0] == "Deactivate Tab"
    Menu.dismiss_all(am)
    assert not am.profile.hooks.find(r"\[nav\] deactivate-begin", since=mark) and a.running()
    # 1. The click: t1 parks in its place, nothing asks, t2 keeps running.
    w.tabs.context_menu("t1").click_line("Deactivate")
    am.profile.hooks.wait(r"\[nav\] deactivate-done scope=this parked=1 skipped=0", since=mark, timeout_s=20)
    a.wait_parked(since=mark)
    assert Dialog.find(am) is None
    assert w.tabs.titles() == [SHELL, "t1", "t2"] and b.running()
    # 4. The parked tab: the click runs nothing, so the line does what any ▸ line does — its submenu opens.
    mark = am.profile.hooks.mark()
    menu = w.tabs.context_menu("t1")
    menu.click_line("Deactivate", wait_close=False)
    wait_until(lambda: menu.item("Deactivate").expanded, 5, what="the parked tab's Deactivate ▸ open")
    Menu.dismiss_all(am)
    time.sleep(1.0)  # a wrong park would have logged by now
    assert not am.profile.hooks.find(r"\[nav\] deactivate-begin", since=mark)


@pytest.mark.p1
@pytest.mark.flow("TCM-13")
@pytest.mark.needs_fix("TCM-F2")
def test_click_on_close_closes_this_tab(am, s2):
    """TCM-13 phases 1–3 and E1: a click on the Close line itself is Close tab — the same question, the same close, this
    tab only —; resting on the line only opens the submenu; a shell tab asks its own question.

    t2 is the right-most tab on purpose: the submenu's first line, Close tabs to the left, would take the shell and t1
    instead, so a click that ran the wrong line shows at once.

    No published release holds the line's own click (2026-12-24): needs_fix("TCM-F2").

    Args:
        am: The app.
        s2: F-S2 (tabs: the shell, t1, t2).
    """
    a, b = s2
    w = am.window
    pids = b.claude_pids()
    # 1. The click asks what Close tab asks; Cancel keeps the tab and its claude.
    mark = am.profile.hooks.mark()
    w.tabs.context_menu("t2").click_line("Close")
    dlg = Dialog.wait(am, title="Close session?")
    assert dlg.buttons() == ["Close", "★ Favorite & Close", "Cancel"], dlg.buttons()
    dlg.press("Cancel")
    am.profile.hooks.wait(r"\[nav\] tab menu: the Close line's own click", since=mark)
    am.profile.hooks.wait(rf"\[nav\] close-cancelled {b.short}", since=mark)
    assert w.tabs.titles() == [SHELL, "t1", "t2"] and b.claude_pids() == pids
    # 2. Resting on the line opens the submenu and asks nothing.
    menu = w.tabs.context_menu("t2")
    assert menu.submenu("Close").names()[0] == "Close tabs to the left"
    Menu.dismiss_all(am)
    assert Dialog.find(am) is None
    # 3. The click, answered Close: t2 goes and stays resumable; the tabs to its left are untouched.
    mark = am.profile.hooks.mark()
    w.tabs.context_menu("t2").click_line("Close")
    Dialog.wait(am, title="Close session?").press("Close")
    w.tabs.wait_gone("t2")
    am.profile.hooks.wait(rf"\[nav\] close-begin {b.short}", since=mark)
    wait_until_no_claude(am, b)
    assert am.profile.session(b.id) is not None and am.claude.transcript_path(b.id) is not None
    assert w.tabs.titles() == [SHELL, "t1"] and a.running()
    # E1. A shell tab's Close line asks the shell tab's question.
    w.tabs.context_menu(SHELL).click_line("Close")
    dlg = Dialog.wait(am, title="Close tab?")
    assert dlg.buttons() == ["Close", "Cancel"], dlg.buttons()
    dlg.press("Cancel")
    assert w.tabs.titles() == [SHELL, "t1"]


@pytest.mark.p1
@pytest.mark.flow("TCM-12")
@pytest.mark.needs_fix("TCM-F4")
def test_rename_automatically_again_takes_the_next_title(am, s1, mock):
    """TCM-12 phases 2 and 5: Rename Automatically asks the model for several titles at once and takes the best; clicked again
    while the session has said nothing new, it takes the next one with no request at all. A new turn asks the model again.

    The hidden call quotes the session's conversation, so the script of its last turn answers the call too.

    Args:
        am: The app.
        s1: F-S.
        mock: The scripted model.
    """
    w = am.window
    s1.ask('name this [[mock reply "alpha parser\\nbeta lexer\\ngamma tables\\ndelta tokens\\nepsilon trees"]]')
    seq = mock.last_seq()
    w.tabs.context_menu("t1").choose("Rename Automatically")
    wait_until(lambda: s1.record().title == "alpha parser", 60, what="the best title", describe=lambda: s1.record().title)
    assert len(mock.requests(since=seq, kind="titles")) == 1
    w.tabs.context_menu("alpha parser").choose("Rename Automatically")
    wait_until(lambda: s1.record().title == "beta lexer", 10, what="the next title of the same answer", describe=lambda: s1.record().title)
    assert len(mock.requests(since=seq, kind="titles")) == 1  # it was there already
    # A new turn: the session may be about something else now. The model is asked again, and a title given before never comes back.
    s1.ask('and now [[mock reply "alpha parser\\nzeta graphs"]]')
    w.tabs.context_menu("beta lexer").choose("Rename Automatically")
    wait_until(lambda: s1.record().title == "zeta graphs", 60, what="a title from a new answer", describe=lambda: s1.record().title)
    assert len(mock.requests(since=seq, kind="titles")) == 2


# ---- batch 2: restart, a second window, models, Tags ---------------------------------------------------------


@pytest.mark.p0
@pytest.mark.flow("TCM-03")
def test_restart_restores_the_renamed_tab_dormant(am, s2):
    """TCM-03 phase 2 + TCM-01 phase 3 after a restart (F-RS: the window's ✕ → Close Window, then a new start):
    the window record keeps both Claude tabs; the renamed tab comes back titled `alpha` and DORMANT (the window
    reopens to t2, so t1's claude is not started, and its menu leads with Activate); that Activate Tab starts it on
    the same conversation, in place (t2 stays selected; its Shift+Click twin on the tab switched instead on 0.8.0 —
    TAB-K4, fixed in code 2026-10-23).

    Args:
        am: The app.
        s2: F-S2 (t2 selected: the window reopens to a Claude tab — with a SHELL tab focused, the last Claude tab
            starts too: TAB-10 E1, TAB-K2, a feature).
    """
    a, b = s2
    w = am.window
    w.tabs.rename("t1", "alpha")
    am.profile.wait_session(lambda s: s.id == a.id and s.title == "alpha", 10, what="the renamed title on disk")
    b.select()
    am.close()
    kinds = [(t.get("kind"), (t.get("sessionId") or "")[:8]) for r in am.profile.window_records()
             for t in r.get("window", {}).get("tabs", [])]
    assert ("Claude", a.short) in kinds and ("Claude", b.short) in kinds, \
        f"TAB-K1 reproduced? the close saved the Claude tabs as: {kinds}"
    am.kill()
    am.start()
    w = am.window
    w.tabs.wait_tab("alpha", timeout_s=30)
    w.tabs.wait_selected("t2", timeout_s=30)
    wait_until(lambda: b.claude_pids(), 30, what="the focused tab's claude (t2) started at the reopen")
    time.sleep(3)  # a wrongly woken tab would have started its claude by now
    assert not a.claude_pids()
    menu = w.tabs.context_menu("alpha")
    assert menu.names()[0] == "Activate Tab (Shift+Click)"
    menu.choose("Activate Tab (Shift+Click)")
    wait_until(lambda: any("--resume" in c for c in a.claude_cmdlines()), 30,
               what="the activated tab's claude resuming the conversation", describe=a.claude_cmdlines)
    assert w.tabs.selected().title == "t2"


@pytest.mark.p1
@pytest.mark.flow("TAB-10")
def test_a_shell_focused_reopen_starts_the_last_claude_tab(am, s2):
    """TAB-10 E1 — TAB-K2, a FEATURE (the user's decision of 2026-10-23; the suite had filed it as a known defect that
    morning): when a SHELL tab was the focused tab at the quit, the reopened window selects the shell AND starts the
    LAST restored Claude tab, and only that one. The window restore opens every Claude ref first, in record order,
    each new tab selecting itself, and selects the focused tab by a SwitchToTab at the END of the shells' startup batch
    (the shells are created asynchronously); in between, the last Claude tab is the selected, SHOWN tab, and a shown
    terminal starts (TerminalPage::_RestoreWindowTabs). Every other Claude tab stays dormant (no claude.exe, its menu
    leads with Activate) until it is entered or activated — t1 is Waiting, so the restore wake (INT-04) leaves it
    alone too.

    Measured on 0.8.0: with the shell and t1 only, t1's claude.exe running 5 s after the reopen (the known-defect test
    this replaces — "the FIRST Claude tab", which one Claude tab cannot tell from the last); with the shell, t1 and t2,
    t2's claude (`[nav] tab-focus <t2>` at the reopen, run nf-080).

    Args:
        am: The app.
        s2: F-S2 (the strip: the shell, t1, t2).
    """
    a, b = s2
    w = am.window
    w.tabs.select(SHELL)
    time.sleep(2)  # past the window record's autosave debounce
    am.close()
    am.kill()
    am.start()
    w = am.window
    w.tabs.wait_selected(SHELL, timeout_s=30)
    b.wait_running(30)  # the last Claude tab starts with the window
    hold_true(lambda: not a.claude_pids(), 3.0, what="the first Claude tab stays dormant")
    assert w.tabs.selected().title == SHELL
    assert w.tabs.context_menu("t1").names()[0] == "Activate Tab (Shift+Click)"
    Menu.dismiss_all(am)


@pytest.mark.p2
@pytest.mark.flow("TAB-10")
@pytest.mark.known_defect("TAB-K5")
def test_known_defect_a_claude_focused_reopen_also_starts_the_last_claude_tab(am, s2):
    """TAB-K5 (expected failure once fixed): with a shell tab in the strip, a reopen whose focused tab was a Claude tab
    other than the LAST one starts the focused tab AND the last Claude tab. It is TAB-K2's mechanism (that one, with a
    SHELL focused, is a feature): the window restore opens every Claude ref first, each new tab selecting itself, and
    selects the focused tab only by a SwitchToTab at the end of the shells' asynchronous startup batch, so the last
    Claude tab is the shown tab in between, and a shown terminal starts. Without a shell tab the focused tab is
    selected at once and only it starts. Measured on 0.8.0 (2026-10-23, run nf-080b, a probe): after the reopen the
    strip read t1, t2, the shell, t1 selected, and both claudes ran.

    The test asserts TODAY's behavior; when it starts failing, the defect is fixed: assert t2 stays dormant. (If the
    user rules it the same feature as TAB-K2, it becomes that feature's test instead.)

    Args:
        am: The app.
        s2: F-S2 (the strip: the shell, t1, t2).
    """
    a, b = s2
    w = am.window
    w.tabs.select("t1")
    time.sleep(2)  # past the window record's autosave debounce
    am.close()
    am.kill()
    am.start()
    w = am.window
    w.tabs.wait_selected("t1", timeout_s=30)
    a.wait_running(30)  # the focused tab starts, as it should
    b.wait_running(15)  # TAB-K5: the last Claude tab starts too (expected: dormant)
    assert w.tabs.selected().title == "t1"


@pytest.mark.p1
@pytest.mark.flow("TCM-06")
def test_move_tab_to_new_window(am, s1):
    """TCM-06 phase 3: Move tab ▸ Move tab to new window — a second window holds the tab, the claude keeps
    running, and each window's LOCAL side panel lists its own sessions.

    Args:
        am: The app.
        s1: F-S.
    """
    w1 = am.window
    pids = s1.claude_pids()
    mark = am.profile.hooks.mark()
    w1.tabs.context_menu("t1").choose_path("Move tab", "Move tab to new window")
    w2 = wait_until(lambda: next((w for w in am.windows() if w.hwnd != w1.hwnd), None), 20, what="a second window")
    w2.tabs.wait_tab("t1")
    w1.tabs.wait_gone("t1")
    assert s1.claude_pids() == pids  # the session moved, its claude did not restart
    am.profile.hooks.wait(rf"\[nav\] move-out {s1.short} \(tab moved to another window\)", since=mark)
    wait_until(lambda: w1.side_panel.count_line() == "0 sessions in this window", 10, what="window 1 lists none",
               describe=w1.side_panel.count_line)
    wait_until(lambda: w2.side_panel.count_line() == "1 session in this window", 10, what="window 2 lists t1",
               describe=w2.side_panel.count_line)


@pytest.mark.p1
@pytest.mark.flow("TCM-07")
def test_fork_on_a_model_and_on_a_specified_model(am, s1, mock):
    """TCM-07 phases 3–4: a fork on Sonnet runs --model sonnet; Specify… launches a typed id, which reaches the model; the
    next Specify… opens pre-filled with it, and Cancel launches nothing. The picks are the fork dialog's pills, or Fork
    session ▸'s entries on a build before 2026-12-25.

    Args:
        am: The app.
        s1: F-S.
        mock: The scripted model.
    """
    w = am.window

    def specify():
        """Open the "Specify a model" card for a fork of t1.

        Returns:
            The fork dialog it was opened from, or None on a build whose menu opens the card itself.
        """
        menu = w.tabs.context_menu("t1")
        line = next((n for n in menu.names() if n in FORK_ASKS), None)
        if line is None:
            menu.submenu("Fork session").choose("Specify…")
            return None
        menu.choose(line)
        dialog = ForkDialog.wait(w)
        dialog.pick("Specify…")
        return dialog

    mark = am.profile.hooks.mark()
    fork_from(w.tabs.context_menu("t1"), w, "Sonnet")
    fork = wait_new_session(am, mark, pattern=r"\[nav\] fork-managed-done new=([0-9a-f]{8})", mock=mock)
    wait_until(lambda: any("--model sonnet" in c for c in fork.claude_cmdlines()), 30,
               what="the fork's claude on --model sonnet", describe=fork.claude_cmdlines)
    # Specify… a model id.
    mark = am.profile.hooks.mark()
    dialog = specify()
    w.specify.wait_open().use("claude-mock-1")
    if dialog is not None:
        wait_until(lambda: any("claude-mock-1" in p.name and p.item_status == "selected" for p in dialog.pills()), 5, what="the typed model lit")
        dialog.press("Fork")
    fork2 = wait_new_session(am, mark, pattern=r"\[nav\] fork-managed-done new=([0-9a-f]{8})", mock=mock)
    wait_until(lambda: any("--model claude-mock-1" in c for c in fork2.claude_cmdlines()), 30,
               what="the second fork's claude on --model claude-mock-1", describe=fork2.claude_cmdlines)
    w.tabs.wait_selected(fork2.title)
    w.terminal.wait_input_box()
    seq = mock.last_seq()
    fork2.ask('model check [[mock reply "m"]]')
    first = [e for e in mock.requests(session=fork2.id, since=seq, kind="main")][0]
    assert first["model"] == "claude-mock-1", first
    # The next Specify… opens pre-filled; Cancel launches nothing.
    mark = am.profile.hooks.mark()
    dialog = specify()
    card = w.specify.wait_open()
    assert card.value() == "claude-mock-1"
    card.press("Cancel")
    if dialog is not None:
        assert dialog.is_open()  # the prompt's Cancel picks nothing; the dialog under it is answered on its own
        dialog.press("Cancel")
    time.sleep(1.5)  # a wrong launch would have logged by now
    assert not am.profile.hooks.find(r"fork-managed-begin", since=mark)


def _focus_is_tag_box() -> bool:
    """Whether the keyboard focus is in the Tags panel's name box.

    Returns:
        True when the focused element is the edit named 'tag name'.
    """
    focused = uia.focused()
    return focused is not None and focused.role == "edit" and focused.name == "tag name"


def _focus_is_terminal() -> bool:
    """Whether the keyboard focus is in a terminal.

    Returns:
        True when the focused element is a TermControl.
    """
    focused = uia.focused()
    return focused is not None and focused.class_name == "TermControl"


@pytest.mark.p1
@pytest.mark.flow("TCM-05")
@pytest.mark.needs_fix("TCM-K2")
def test_tags_from_the_tab_menu_take_the_keyboard(am, s1):
    """TCM-05 phase 5 (TCM-K2's fix, 2026-10-23): Tags chosen from the TAB's menu opens the Tags panel with the
    keyboard in its 'tag name' box, and keeps it there past the menu's close: typed text goes into the box, never
    into Claude's input box, and Esc closes the panel and reaches nothing else — a running turn goes on. The keyboard
    then goes back to the terminal. On 0.8.0 the tab menu's late Closed handed the keyboard back to the terminal
    after the panel had focused its box: the typed text landed in Claude's box and Esc went to claude (TCM-K2).

    The turn is HELD at a mock gate while the panel is up: an ESC that reached claude would abort its request, and the
    gate would lose its waiter. hooks.log says where the keyboard went at the close ("[focus] the Tags panel closed:
    …"), printed for the record.

    Args:
        am: The app.
        s1: F-S.
    """
    w = am.window
    s1.ask('tag while working [[mock say "working"; hold gt; reply "done"]]', wait="sent")
    am.mock.wait_holding("gt", timeout_s=30)
    s1.wait_state("Running", timeout_s=15)
    mark = am.profile.hooks.mark()
    w.tabs.context_menu("t1").choose("Tags")
    panel = w.tags.wait_open()
    wait_until(_focus_is_tag_box, 5, what="the keyboard in the panel's 'tag name' box", describe=uia.focused)
    # The tab menu's Closed comes after its close animation, well after the panel took the keyboard; it was the
    # hand-back that pulled the keyboard out of the box (TCM-K2). Past it, the box must still hold the keyboard.
    hold_true(_focus_is_tag_box, 1.5, what="the keyboard stays in the panel's box past the tab menu's close",
              describe=uia.focused)
    inputs.type_text("zz")
    wait_until(lambda: panel.box().value == "zz", 5, what="the typed text in the panel's box",
               describe=lambda: panel.box().value)
    box = w.terminal.input_box()
    assert box is None or "zz" not in box.draft, box  # nothing reached Claude's input box
    inputs.keys("esc")
    wait_until(lambda: not panel.is_open(), 5, what="Esc closes the Tags panel")
    wait_until(_focus_is_terminal, 5, what="the keyboard back in the terminal", describe=uia.focused)
    hold_true(lambda: am.mock.gates().get("gt", {}).get("waiting", 0) > 0 and s1.state == "Running", 2.0,
              what="the held turn still running (no ESC reached claude)",
              describe=lambda: (am.mock.gates().get("gt"), s1.state))
    focus_line = am.profile.hooks.find(r"\[focus\] the Tags panel closed: (.*)", since=mark)
    print("TCM-05 phase 5: " + (focus_line[0].group(1) if focus_line else "no [focus] line in hooks.log"))
    am.mock.release("gt")
    s1.wait_state("WaitingForInput", timeout_s=30)
    # The panel still adds and stores a tag, from the keyboard alone now: no click into the box first.
    w.tabs.context_menu("t1").choose("Tags")
    panel = w.tags.wait_open()
    wait_until(_focus_is_tag_box, 5, what="the keyboard in the panel's box again", describe=uia.focused)
    inputs.type_text("e2e-tag")
    inputs.keys("enter")
    wait_until(lambda: "e2e-tag" in panel.texts(), 5, what="tag 'e2e-tag' in the panel", describe=panel.texts)
    assert panel.count()[0] == 1
    wait_until(lambda: "e2e-tag" in json.dumps(am.profile.session_store(s1.id)), 10, what="the tag stored",
               describe=lambda: am.profile.session_store(s1.id))
    inputs.keys("esc")
    wait_until(lambda: not panel.is_open(), 5, what="Esc closes the panel again")
    assert s1.state == "WaitingForInput"  # nothing the panel's keys did reached claude
