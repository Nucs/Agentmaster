"""The launch dialogs (AI_TITLES.md §14; a build of 2026-12-25 or later — NOT BUILT on that day): the first message and the title
a new session or a fork is given before it starts.

THE ROWS. The + launcher card (sidepanel.LauncherCard) and the FORK DIALOG carry the same two rows, their ids under the
dialog's stem (`am.launcher` / `am.fork`):
    <stem>.message          the message box (an edit named by its placeholder, "First message (optional)")
    <stem>.title            the title box (an edit named "Title"). Its text is what the USER typed; the title it shows dim while
                            it is empty is a drawing over it, so the box says it in its ItemStatus: 'automatic: <title>' (the
                            name the launch gives by itself), 'suggested: <title>' (the AI's) or 'your own'
    <stem>.title.refresh    ⟳, "New titles" (ItemStatus 'writing' while titles are on their way)
    <stem>.title.pick.<N>   the other suggested titles, named by their title; the one the box shows has ItemStatus 'selected'
A title's second line reads as ' / ' in every name and status.

THE FORK DIALOG. An in-window Popup over the whole (dimmed) window — not a ContentDialog, whose text boxes get no keys —, found by
its heading `am.fork.heading` ('Fork “<title>”'). Below the rows: the MODEL and PRESET pills (`am.fork.model.<default | id |
custom | specify>`, `am.fork.preset.<id | add>`, the lit one 'selected'); then, only when the source's turn would go on in the
fork, the question `am.fork.question` with its explanation; then the answers: `am.fork.go` ('Fork', or 'Fork interrupted' with a
question), `am.fork.uninterrupted` (with a question only) and `am.fork.cancel`. Enter is `am.fork.go`, also from the two boxes
(Shift+Enter starts a line); Escape is Cancel; both act when the key is RELEASED.

THE MENU LINES. "Fork session…" / "Fork here…" open the fork dialog and "New Session Here…" / "Open New Session Here…" the
launcher card, one click each; on an older build the same lines (without the "…") are submenus of models. `fork_from` and
`new_session_from` do either, so a test of what comes AFTER the launch runs on both.
"""
from __future__ import annotations

import time
from typing import Callable, Optional

from .. import inputs, uia
from ..waits import wait_until

FORK_ASKS = ("Fork session…", "Fork here…")
"""The menu lines that open the fork dialog."""
NEW_SESSION_ASKS = ("New Session Here…", "Open New Session Here…")
"""The menu lines that open the launcher card on the session's folder."""


class OpeningRows:
    """The MESSAGE and TITLE rows of one open launch dialog.

    Attributes:
        stem: The dialog's id stem ("am.launcher" / "am.fork").
        root: Returns the dialog's popup element, or None when it is closed.
    """

    def __init__(self, stem: str, root: Callable[[], Optional[uia.Element]]) -> None:
        """Bind to a dialog.

        Args:
            stem: The id stem.
            root: The popup's reader.
        Returns:
            None.
        """
        self.stem = stem
        self.root = root

    def _find(self, key: str) -> Optional[uia.Element]:
        """One element of the rows by its id.

        Args:
            key: The id's end ("message", "title.refresh", …).
        Returns:
            It, or None (the dialog is closed, or the build has no such rows).
        """
        root = self.root()
        return root.find(aid=f"{self.stem}.{key}", max_depth=8) if root is not None else None

    def _box(self, key: str) -> uia.Element:
        """One of the two boxes.

        Args:
            key: "message" or "title".
        Returns:
            The edit.
        Raises:
            LookupError: When it is not on screen (the dialog is closed; a kind without the rows).
        """
        box = self._find(key)
        if box is None:
            raise LookupError(f"no {self.stem}.{key} on screen (a build before the launch dialogs, or the rows are hidden)")
        return box

    def shown(self) -> bool:
        """Whether the rows are on screen.

        Returns:
            True while the message box is there.
        """
        return self._find("message") is not None

    def message(self) -> str:
        """The message box's text.

        Returns:
            The text ("" while empty; the placeholder is not text).
        """
        return self._box("message").value

    def title(self) -> str:
        """The text the user typed into the title box.

        Returns:
            The text ("" while the box only shows a title dim).
        """
        return self._box("title").value

    def title_status(self) -> str:
        """What the title box says about itself: 'automatic: t1', 'suggested: login fix' or 'your own'.

        Returns:
            Its ItemStatus.
        """
        return self._box("title").item_status

    def _type(self, key: str, text: str) -> None:
        """Click into a box and replace its text by typing (a newline as Shift+Enter: Enter launches).

        Args:
            key: "message" or "title".
            text: The text.
        Returns:
            None.
        Raises:
            WaitTimeout: When the box never held it.
        """
        self._box(key).click()
        inputs.keys("ctrl+a", "delete")
        inputs.type_text(text, newline_key="shift+enter")
        wanted = text.replace("\r\n", "\n").replace("\n", "\r")  # a TextBox holds a line break as a lone CR
        wait_until(lambda: self._box(key).value.replace("\r\n", "\r").replace("\n", "\r") == wanted, 5.0,
                   what=f"the typed text in {self.stem}.{key}", describe=lambda: repr(self._box(key).value))

    def type_message(self, text: str) -> None:
        """Type the first message.

        Args:
            text: The message (line breaks allowed).
        Returns:
            None.
        """
        self._type("message", text)

    def type_title(self, text: str) -> None:
        """Type a title.

        Args:
            text: The title (a second line allowed).
        Returns:
            None.
        """
        self._type("title", text)

    def refresh(self) -> None:
        """Click ⟳: three new titles.

        Returns:
            None (the titles come later: wait_titles).
        """
        self._box("title.refresh").click()

    def writing(self) -> bool:
        """Whether titles are being written.

        Returns:
            True while ⟳ spins.
        """
        button = self._find("title.refresh")
        return button is not None and button.item_status == "writing"

    def picks(self) -> list[uia.Element]:
        """The suggested titles below the box, in order.

        Returns:
            The buttons (named by their titles; [] while none was suggested).
        """
        root = self.root()
        if root is None:
            return []
        return [el for el in root.find_all(role="button", max_depth=8) if el.automation_id.startswith(f"{self.stem}.title.pick.")]

    def wait_titles(self, first: str, others: list[str], timeout_s: float = 20.0) -> None:
        """Wait for a set of suggested titles: the first dim in the box, the others below it.

        Args:
            first: The title the box shows.
            others: The pills' titles, in order.
            timeout_s: How long.
        Returns:
            None.
        Raises:
            WaitTimeout: When they never showed so.
        """
        wait_until(lambda: self.title_status() == f"suggested: {first}" and [p.name for p in self.picks()] == others, timeout_s,
                   what=f"the suggested titles {[first, *others]}",
                   describe=lambda: (self.title_status(), [p.name for p in self.picks()], "writing" if self.writing() else "at rest"))


class ForkDialog:
    """The fork dialog.

    Attributes:
        window: The MainWindow that shows it.
        rows: Its MESSAGE and TITLE rows.
    """

    def __init__(self, window) -> None:
        """Bind to a window.

        Args:
            window: The MainWindow.
        Returns:
            None.
        """
        self.window = window
        self.rows = OpeningRows("am.fork", self.element)

    @staticmethod
    def wait(window, timeout_s: float = 10.0) -> "ForkDialog":
        """Wait for the dialog in one window.

        Args:
            window: The MainWindow.
            timeout_s: How long (the source's transcript is read first).
        Returns:
            The dialog.
        Raises:
            WaitTimeout: When it never showed.
        """
        dialog = ForkDialog(window)
        wait_until(dialog.is_open, timeout_s, what="the fork dialog")
        return dialog

    def element(self) -> Optional[uia.Element]:
        """The dialog's popup.

        Returns:
            Its element, or None when closed.
        """
        for p in self.window.content_children():
            if p.role == "window" and p.class_name == "Popup" and p.find(aid="am.fork.heading", max_depth=8) is not None:
                return p
        return None

    def is_open(self) -> bool:
        """Whether it shows.

        Returns:
            True while open.
        """
        return self.element() is not None

    def _part(self, key: str) -> Optional[uia.Element]:
        """One element by its id.

        Args:
            key: The id's end ("heading", "go", "model.default", …).
        Returns:
            It, or None.
        """
        root = self.element()
        return root.find(aid=f"am.fork.{key}", max_depth=8) if root is not None else None

    def heading(self) -> str:
        """The dialog's heading: 'Fork “<the source's title>”'.

        Returns:
            The text ("" when closed).
        """
        el = self._part("heading")
        return el.name if el is not None else ""

    def question(self) -> str:
        """The question about the source's turn.

        Returns:
            The text ("" in the short form: the source is at rest).
        """
        el = self._part("question")
        return el.name if el is not None else ""

    def answers(self) -> list[str]:
        """The answers on screen, left to right.

        Returns:
            Their words (["Fork", "Cancel"], or the three of a question).
        """
        buttons = [b for b in (self._part(k) for k in ("go", "uninterrupted", "cancel")) if b is not None and b.visible]
        return [b.name for b in sorted(buttons, key=lambda b: b.rect[0])]

    def pills(self) -> list[uia.Element]:
        """The MODEL and PRESET pills.

        Returns:
            The buttons, in order.
        """
        root = self.element()
        if root is None:
            return []
        return [el for el in root.find_all(role="button", max_depth=8)
                if el.automation_id.startswith("am.fork.model.") or el.automation_id.startswith("am.fork.preset.")]

    def pick(self, name: str) -> None:
        """Click a MODEL or PRESET pill by its words ("Sonnet", "Default"; "Specify…" opens the prompt instead of lighting).

        Args:
            name: The pill's words.
        Returns:
            None.
        Raises:
            LookupError: When there is no such pill.
            WaitTimeout: When the pill did not light.
        """
        pill = next((p for p in self.pills() if p.name == name), None)
        if pill is None:
            raise LookupError(f"the fork dialog has no pill {name!r}: {[p.name for p in self.pills()]}")
        pill.click()
        if name not in ("Specify…", "Add presets…"):
            wait_until(lambda: any(p.name == name and p.item_status == "selected" for p in self.pills()), 5.0, what=f"the pill {name!r} lit",
                       describe=lambda: [(p.name, p.item_status) for p in self.pills()])

    def press(self, name: str) -> None:
        """Click an answer and wait for the dialog to close.

        Args:
            name: "Fork", "Fork interrupted", "Fork uninterrupted" or "Cancel".
        Returns:
            None.
        Raises:
            LookupError: When it is not offered.
            WaitTimeout: When the dialog stayed.
        """
        for key in ("go", "uninterrupted", "cancel"):
            button = self._part(key)
            if button is not None and button.name == name:
                button.click()
                wait_until(lambda: not self.is_open(), 5.0, what="the fork dialog to close")
                return
        raise LookupError(f"the fork dialog offers {self.answers()}, not {name!r}")


def fork_from(menu, window, model: str = "Default") -> None:
    """Fork from an open tab, card or Sessions row menu, on any build. The source must be at rest: no answer is given to a question.

    Args:
        menu: The open Menu.
        window: The MainWindow it belongs to.
        model: The pill, or the submenu's entry on an older build ("Default", "Sonnet").
    Returns:
        None (the fork is on its way).
    Raises:
        LookupError / WaitTimeout: As the menu and the dialog.
    """
    names = menu.names()
    line = next((n for n in names if n in FORK_ASKS), None)
    if line is None:
        menu.choose_path("Fork here" if "Fork here" in names else "Fork session", model)
        return
    menu.choose(line)
    dialog = ForkDialog.wait(window)
    if model != "Default":
        dialog.pick(model)
    dialog.press("Fork")


def new_session_from(menu, window, model: str = "Default") -> None:
    """Start a new session from an open tab, card or Sessions row menu, on any build.

    Args:
        menu: The open Menu.
        window: The MainWindow it belongs to.
        model: The pill, or the submenu's entry on an older build.
    Returns:
        None (the session is on its way).
    Raises:
        LookupError / WaitTimeout: As the menu and the card.
    """
    from .sidepanel import LauncherCard
    names = menu.names()
    line = next((n for n in names if n in NEW_SESSION_ASKS), None)
    if line is None:
        menu.choose_path("Open New Session Here" if "Open New Session Here" in names else "New Session Here", model)
        return
    menu.choose(line)
    card = LauncherCard(window)
    wait_until(card.is_open, 5.0, what="the launcher card the menu line opens")
    time.sleep(0.2)  # the card takes the keyboard and hangs its folder list one tick after it shows
    if model != "Default":
        pill = next((p for p in card.pills() if p.name == model), None)
        if pill is None:
            raise LookupError(f"the card has no pill {model!r}: {[p.name for p in card.pills()]}")
        pill.click()
        wait_until(lambda: (lit := card.lit_pill()) is not None and lit.name == model, 5.0, what=f"the pill {model!r} lit")
    card.launch()
