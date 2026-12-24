"""Live check of THE BURIED TURN (src/cascadia/TerminalApp/AgentMaster/ApiErrorRewind.h; HOOKS.md "Interrupted turns", D).

A cut-off turn that Claude Code no longer sees, because its own "Continue from where you left off." row, a local command or
another row nobody answered lies over it. For every shape below this probe asks the COMPILED code (rewind_probe.exe) what a
resume would do and what Agentmaster would append, and then asks the REAL claude.exe:

    as it is     claude resumes the conversation: a request by itself must be seen exactly where `classify` predicts one
    taken back   the same conversation after `buried-apply` wrote its lines: the turn must go on by itself (the group `stops`:
                 after `error-apply` / `apply`, and then claude must do what the log line said it would)

One base conversation is made with the mock (a prompt, a finished Bash call, the second request in flight, killed). Each case is
a copy of it, cut at the finished step, with rows appended by hand in the shapes real transcripts hold. No request leaves
127.0.0.1, and ~/.claude is never read or written (README.md, "What runs, and what it can touch").

Usage (Git Bash: prefix MSYS_NO_PATHCONV=1):
    python -I buried_probe.py <port> <root> <rewind_probe.exe> <group> [claude.exe]
    <port>   a free port; the probe starts its own mock there
    <root>   a scratch folder; its transcripts are made anew at every run
    <group>  step    the rows hang directly from the finished step
             noted   they hang from an attachment under it (Claude Code's own notes about changed files)
             other   turns that a prompt or a command began, finished turns, and a turn that is cut again and again
             stops   turns that an API error or the user's interrupt ended, taken back by the two older rewinds
    claude.exe  the build to ask (default: spike_env's). ⚠ Its environment always carries the anti-update variables.
Environment:
    BP_POOL  how many claudes run at the same time (default 8: each takes 300 to 400 MB)
    BP_ONLY  run only the cases whose name holds one of these texts, separated by ";"
Prints one line per case and "RESULT: PASS" or "RESULT: FAIL (n)". A group takes one to three minutes: nearly all of it is
claudes starting.
"""
import concurrent.futures
import json
import os
import subprocess
import sys
import time
import uuid

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import interrupt_probe as ip  # noqa: E402

#: How long a resumed claude may take to send its first request, counted from the moment its input box shows. The probe prints the
#: slowest of those that did: keep this well above it, or "it waits" stops being worth believing.
WATCH_S = 5.0
#: The first words of every note Agentmaster writes: none of them may ever reach the model.
NOTE = "Agentmaster:"


def wait(pred, timeout, step=0.2):
    """Poll a condition.

    Args:
        pred: A function returning a truthy value when done.
        timeout: Seconds to wait at most.
        step: Seconds between two polls.
    Returns:
        The seconds it took, or None on the timeout.
    """
    t = time.time()
    while time.time() - t < timeout:
        if pred():
            return time.time() - t
        time.sleep(step)
    return None


def kill(w):
    """End a claude outright, as a power cut would: it writes nothing more, not even the line that names its leaf.

    Args:
        w: The ClaudeWrap.
    """
    subprocess.run(["taskkill", "/F", "/T", "/PID", str(w.pid)], capture_output=True)
    time.sleep(0.4)
    w.close()


class Rows:
    """Builds transcript rows in the shapes Claude Code 2.1.35x writes, with the session facts of a real one."""

    def __init__(self, model):
        """Keep the facts every row repeats.

        Args:
            model: A user row of the base conversation.
        """
        self.common = {k: model[k] for k in ("isSidechain", "userType", "entrypoint", "cwd", "sessionId", "version", "gitBranch") if k in model}
        self.stamp = time.strftime("%Y-%m-%dT%H:%M:%S.000Z", time.gmtime())

    def row(self, parent, **members):
        """One row.

        Args:
            parent: The uuid of the row it hangs from.
            **members: Its own members.
        Returns:
            The row (a dict).
        """
        return dict({"parentUuid": parent, "uuid": str(uuid.uuid4()), "timestamp": self.stamp}, **self.common, **members)

    def user(self, parent, text, **members):
        """A user row holding one text.

        Args:
            parent: The parent's uuid.
            text: The text.
            **members: More members (isMeta, turnCompanion, ...).
        Returns:
            The row.
        """
        return self.row(parent, type="user", message={"role": "user", "content": text}, **members)

    def lost(self, parent):
        """Claude Code's own continuation row, which got no reply.

        Args:
            parent: The parent's uuid.
        Returns:
            The row.
        """
        return self.row(parent, type="user", isMeta=True, rowSource="harness", message={"role": "user", "content": [{"type": "text", "text": ip.CONTINUE}]})

    def said(self, parent, block, response, done=False):
        """One block of an API response.

        Args:
            parent: The parent's uuid.
            block: The content block.
            response: The response's message id (rows of one response share it).
            done: Whether the response ended its turn.
        Returns:
            The row.
        """
        return self.row(parent, type="assistant", message={"id": response, "type": "message", "role": "assistant", "model": "claude-opus-5-6", "content": [block],
                        "stop_reason": "end_turn" if done else None, "stop_sequence": None, "usage": {"input_tokens": 1, "output_tokens": 1}})

    def placeholder(self, parent):
        """Claude Code's "No response requested." row.

        Args:
            parent: The parent's uuid.
        Returns:
            The row.
        """
        return self.row(parent, type="assistant", message={"id": str(uuid.uuid4()), "type": "message", "role": "assistant", "model": "<synthetic>",
                        "content": [{"type": "text", "text": "No response requested."}], "stop_reason": "stop_sequence", "stop_sequence": "",
                        "usage": {"input_tokens": 0, "output_tokens": 0}})

    def result(self, parent, call):
        """A finished call's result.

        Args:
            parent: The uuid of the call's row.
            call: The call's tool_use id.
        Returns:
            The row.
        """
        return self.row(parent, type="user", message={"role": "user", "content": [{"type": "tool_result", "tool_use_id": call, "content": "ok"}]}, toolUseResult={"stdout": "ok"})

    def noted(self, parent):
        """The attachment Claude Code writes about a file that changed on disk.

        Args:
            parent: The parent's uuid.
        Returns:
            The row.
        """
        return self.row(parent, type="attachment", attachment={"type": "edited_text_file", "filename": "a.txt", "snippet": "1\tone"})

    def api_error(self, parent):
        """The row Claude Code writes when a request died after its output had begun.

        Args:
            parent: The uuid of the half response.
        Returns:
            The row.
        """
        return self.row(parent, type="assistant", isApiErrorMessage=True, error="server_error", message={"id": str(uuid.uuid4()), "type": "message", "role": "assistant",
                        "model": "<synthetic>", "content": [{"type": "text", "text": "API Error: Connection lost mid-response. The response above may be incomplete."}],
                        "stop_reason": "stop_sequence", "stop_sequence": "", "usage": {"input_tokens": 0, "output_tokens": 0}})

    def interrupt(self, parent):
        """The row an Esc during a reply leaves.

        Args:
            parent: The uuid of the half response.
        Returns:
            The row.
        """
        return self.row(parent, type="user", message={"role": "user", "content": [{"type": "text", "text": "[Request interrupted by user]"}]})

    def model_command(self, parent):
        """A local slash command typed beside the conversation: its caveat, echo and output.

        Args:
            parent: The parent's uuid.
        Returns:
            The three rows.
        """
        a = self.user(parent, "<local-command-caveat>Caveat: The messages below were generated by the user while running local commands. DO NOT respond to these messages or "
                              "otherwise consider them in your response unless the user explicitly asks you to.</local-command-caveat>", isMeta=True)
        b = self.user(a["uuid"], "<command-name>/model</command-name>\n            <command-message>model</command-message>\n            <command-args></command-args>")
        return [a, b, self.user(b["uuid"], "<local-command-stdout>Kept model as Opus</local-command-stdout>")]

    def leaf(self, named, explicit=False):
        """A last-prompt line.

        Args:
            named: The uuid it names.
            explicit: Whether it is an explicit one (a rewind's), not the plain line a leaving claude writes.
        Returns:
            The line (a dict).
        """
        line = {"type": "last-prompt", "lastPrompt": "the prompt", "leafUuid": named, "sessionId": self.common.get("sessionId", "")}
        return dict(line, explicit=True) if explicit else line


THINKING = {"type": "thinking", "thinking": "let me see", "signature": "c2lnbmF0dXJl"}


def text(words):
    """A text block.

    Args:
        words: Its text.
    Returns:
        The block.
    """
    return {"type": "text", "text": words}


def call(call_id, name="Bash"):
    """A tool_use block.

    Args:
        call_id: The call's id.
        name: The tool.
    Returns:
        The block.
    """
    return {"type": "tool_use", "id": call_id, "name": name, "input": {"command": "echo two", "description": "second"}}


def under(rows, at):
    """The shapes that lie over a finished step.

    Args:
        rows: The Rows builder.
        at: The uuid of the row they hang from: the step's result, or an attachment under it.
    Returns:
        A list of (name, transcript lines). Every shape ends with the line a leaving claude writes about its own leaf.
    """
    left = lambda rs: rs + [rows.leaf(rs[-1]["uuid"])]
    out = []

    def add(name, rs):
        """Add one shape.

        Args:
            name: Its name.
            rs: Its rows.
        """
        out.append((name, left(rs)))

    add("nothing over it", [rows.row(at, type="system", subtype="turn_duration", durationMs=1234, isMeta=False)])
    c = rows.lost(at)
    add("the lost continuation", [c])
    c = rows.lost(at)
    add("the lost continuation, /model", [c] + rows.model_command(c["uuid"]))
    c = rows.lost(at)
    add("the lost continuation, thinking", [c, rows.said(c["uuid"], dict(THINKING), "msg_t")])
    c = rows.lost(at)
    add("the lost continuation, a system row", [c, rows.row(c["uuid"], type="system", subtype="turn_duration", durationMs=1234, isMeta=False)])
    c = rows.lost(at)
    add("the lost continuation, an attachment", [c, rows.noted(c["uuid"])])
    c = rows.lost(at)
    g = rows.noted(c["uuid"])
    add("the lost continuation, an attachment, another", [c, g, rows.lost(g["uuid"])])
    add("two lost continuations side by side", [rows.lost(at), rows.lost(at)])
    add("the lost question beside the lost continuation", [rows.said(at, call("toolu_q", "AskUserQuestion"), "msg_q"), rows.lost(at)])
    p = rows.said(at, text("Now the question."), "msg_q")
    add("a sentence and the lost question beside it", [p, rows.said(p["uuid"], call("toolu_q", "AskUserQuestion"), "msg_q"), rows.lost(at)])
    out.append(("a rewind's line over a lost continuation", left([rows.lost(at)]) + [rows.leaf(at, True)]))
    # Two calls of one response, the second one lost.
    k1 = rows.said(at, call("toolu_k1"), "msg_k")
    k2 = rows.said(k1["uuid"], call("toolu_k2"), "msg_k")
    r1 = rows.result(k1["uuid"], "toolu_k1")
    add("one of two parallel calls lost, the continuation", [k1, k2, r1, rows.lost(r1["uuid"])])
    add("/model alone", rows.model_command(at))
    h = rows.placeholder(at)
    add("the placeholder, /model", [h] + rows.model_command(h["uuid"]))
    b = rows.user(at, "<bash-input>git status</bash-input>")
    add("a ! line without its output", [b])
    v = rows.user(at, "<local-command-caveat>Caveat: The messages below were generated by the user while running local commands.</local-command-caveat>", isMeta=True)
    b = rows.user(v["uuid"], "<bash-input>git status</bash-input>")
    add("a ! line under the old caveat", [v, b, rows.user(b["uuid"], "<bash-stdout>clean</bash-stdout><bash-stderr></bash-stderr>")])
    add("a skill's text", [rows.user(at, "Base directory for this skill: x", isMeta=True, turnCompanion=True, sourceToolUseID="toolu_s")])
    m = rows.user(at, "Base directory for this skill: x", isMeta=True, turnCompanion=True, sourceToolUseID="toolu_s")
    add("a skill's text, the lost continuation", [m, rows.lost(m["uuid"])])
    picture = "[Image: original 735x2400, displayed at 612x2000. Multiply coordinates by 1.20 to map to original image.]"
    add("a picture's note", [rows.user(at, picture, isMeta=True, turnCompanion=True)])
    m = rows.user(at, picture, isMeta=True, turnCompanion=True)
    add("a picture's note, the lost continuation", [m, rows.lost(m["uuid"])])
    m = rows.user(at, picture, isMeta=True, turnCompanion=True)
    out.append(("a rewind's line at a picture's note over it", left([m, rows.lost(m["uuid"])]) + [rows.leaf(m["uuid"], True)]))
    add("another meta row, unmarked", [rows.user(at, "Some meta text.", isMeta=True)])
    return out


def others(rows, at):
    """Turns a prompt or a command began, and finished ones.

    Args:
        rows: The Rows builder.
        at: The uuid of the finished step's result (a reply that ends the turn is put over it first).
    Returns:
        A list of (name, transcript lines), as `under` gives it.
    """
    left = lambda rs: rs + [rows.leaf(rs[-1]["uuid"])]
    end = rows.said(at, text("All done."), "msg_end", done=True)
    out = []

    def add(name, rs):
        """Add one shape over the finished reply.

        Args:
            name: Its name.
            rs: Its rows (the first one hangs from the reply).
        """
        out.append((name, [end] + left(rs)))

    def command():
        """A command and the text it became.

        Returns:
            The two rows.
        """
        a = rows.user(end["uuid"], "<command-message>x</command-message>\n<command-name>/x</command-name>")
        return [a, rows.user(a["uuid"], "Do the thing the command asks for.", isMeta=True)]

    add("a finished reply, the lost continuation", [rows.lost(end["uuid"])])
    p = rows.user(end["uuid"], "and now the second thing")
    add("a prompt, the lost continuation", [p, rows.lost(p["uuid"])])
    p = rows.user(end["uuid"], "and now the second thing")
    g = rows.noted(p["uuid"])
    add("a prompt, an attachment, the lost continuation", [p, g, rows.lost(g["uuid"])])
    add("a finished reply, a picture's note", [rows.user(end["uuid"], "[Image: source: C:\\x\\a.png]", isMeta=True, turnCompanion=True)])
    # A picture pasted into the prompt: Claude Code writes a note about it as a row of its own.
    for lost in (False, True):
        p = rows.user(end["uuid"], "and now the second thing")
        m = rows.user(p["uuid"], "[Image: source: C:\\x\\a.png]", isMeta=True, turnCompanion=True)
        add("a prompt with a picture" + (", the lost continuation" if lost else ""), [p, m] + ([rows.lost(m["uuid"])] if lost else []))
    c = command()
    add("a command's text", c)
    c = command()
    add("a command's text, a lost call, the continuation", c + [rows.said(c[1]["uuid"], call("toolu_c"), "msg_c"), rows.lost(c[1]["uuid"])])
    s = rows.row(end["uuid"], type="user", isCompactSummary=True, isVisibleInTranscriptOnly=True, message={"role": "user", "content": "This session is being continued from a previous conversation."})
    add("a compaction summary, a lost call, the continuation", [s, rows.said(s["uuid"], call("toolu_c"), "msg_c"), rows.lost(s["uuid"])])
    return out


def stopped(rows, at):
    """Turns that an API error or the user's interrupt ended in the middle of a reply: what the two older rewinds take back.

    Args:
        rows: The Rows builder.
        at: The uuid of the finished step's result.
    Returns:
        A list of (name, transcript lines, the mode of rewind_probe.exe that takes the stop back).
    """
    picture = "[Image: original 735x2400, displayed at 612x2000. Multiply coordinates by 1.20 to map to original image.]"
    out = []
    for stop, end, mode in (("an API error", rows.api_error, "error-apply"), ("the user's interrupt", rows.interrupt, "apply")):
        for over, words, marks in (("", "", None),
                                   ("a skill's text, ", "Base directory for this skill: x", {"turnCompanion": True, "sourceToolUseID": "toolu_s"}),
                                   ("a picture's note, ", picture, {"turnCompanion": True}),
                                   ("an unmarked meta row, ", "Some meta text.", {})):
            for lost in (False, True) if marks is None or "sourceToolUseID" in marks else (False,):
                rs = []
                top = at
                if marks is not None:
                    rs.append(rows.user(at, words, isMeta=True, **marks))
                    top = rs[-1]["uuid"]
                if lost:
                    rs.append(rows.lost(top))  # an earlier continuation that got no reply, beside the branch that did
                rs.append(rows.said(top, text("Let me"), "msg_half"))
                rs.append(end(rs[-1]["uuid"]))
                out.append((over + stop + (", a lost continuation beside it" if lost else ""), rs + [rows.leaf(rs[-1]["uuid"])], mode))
        # The reply that was stopped had answered a `!` line, typed after a finished turn; with the older caveat over it, and without.
        for caveat in (False, True):
            rs = [rows.said(at, text("All done."), "msg_end", done=True)]
            if caveat:
                rs.append(rows.user(rs[-1]["uuid"], "<local-command-caveat>Caveat: The messages below were generated by the user while running local commands.</local-command-caveat>", isMeta=True))
            rs.append(rows.user(rs[-1]["uuid"], "<bash-input>git status</bash-input>"))
            rs.append(rows.user(rs[-1]["uuid"], "<bash-stdout>clean</bash-stdout><bash-stderr></bash-stderr>"))
            rs.append(rows.said(rs[-1]["uuid"], text("Let me"), "msg_half"))
            rs.append(end(rs[-1]["uuid"]))
            out.append(("a ! line's answer" + (" under the old caveat, " if caveat else ", ") + stop, rs + [rows.leaf(rs[-1]["uuid"])], mode))
    return out


class Bench:
    """One run: the mock, the base conversation, the compiled planner and the claudes."""

    def __init__(self, port, root, planner):
        """Start the mock and prepare the scratch folders.

        Args:
            port: The mock's port.
            root: The scratch folder.
            planner: The path of rewind_probe.exe.
        Raises:
            OSError: When a folder cannot be made or the mock cannot be started.
        """
        os.makedirs(root, exist_ok=True)
        self.probe = ip.Probe(port, root)
        self.planner = planner
        for old in (self.probe.log, self.probe.log + ".full"):
            if os.path.exists(old):
                os.remove(old)
        self.mock = subprocess.Popen([sys.executable, "-I", os.path.join(ip.REPO, "tools", "e2e-spike", "mockllm.py"), str(port), self.probe.log, "--full"],
                                     stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        time.sleep(0.5)
        self.bad = 0
        self.delays = []  # seconds from the input box to the first request, of every claude that went on

    def base(self):
        """Make the base conversation and cut it at its finished step.

        Returns:
            (its session id, its lines up to and with the step's result, the result row, the prompt's row).
        Raises:
            RuntimeError: When the scripted turn never got as far as its result.
        """
        sid = str(uuid.uuid4())
        w = self.probe.start(["--session-id", sid])
        w.wait_ready(timeout=40)
        w.send_prompt('the prompt [[mock: tool Bash {"command": "echo one", "description": "first"}; delay 60000; say "second"; reply "done"]]')
        done = wait(lambda: any(ip.is_tool_result(r) for r in self.probe.rows(sid)), 25)
        time.sleep(0.8)
        kill(w)
        if done is None:
            raise RuntimeError("the base conversation got no finished step")
        with open(self.probe.tpath(sid), encoding="utf-8") as f:
            lines = [l for l in f.read().split("\n") if l]
        parsed = [json.loads(l) for l in lines]
        at = next(i for i, r in enumerate(parsed) if ip.is_tool_result(r))
        return sid, lines[:at + 1], parsed[at], next(r for r in parsed if r.get("type") == "user")

    def write(self, source, lines, extra):
        """Write a conversation under a session id of its own.

        Args:
            source: The id its lines carry now.
            lines: The lines (str).
            extra: More of them (dicts).
        Returns:
            The new session id.
        """
        sid = str(uuid.uuid4())
        body = "\n".join(lines + [json.dumps(e, separators=(",", ":")) for e in extra]) + "\n"
        with open(self.probe.tpath(sid), "w", encoding="utf-8", newline="\n") as f:
            f.write(body.replace(source, sid))
        return sid

    def ask(self, *args):
        """Ask the compiled planner.

        Args:
            *args: rewind_probe.exe's arguments.
        Returns:
            (exit code, its output). It runs with the scratch config folder, so its holder check sees the probe's claudes only.
        Raises:
            OSError: When the exe cannot be started.
        """
        env = dict(os.environ, CLAUDE_CONFIG_DIR=self.probe.cfg, AGENTMASTER_PROFILE=os.path.join(self.probe.root, "am-profile"))
        r = subprocess.run([self.planner, *args], capture_output=True, text=True, encoding="utf-8", errors="replace", env=env)
        return r.returncode, (r.stdout + r.stderr).strip()

    def goes_on(self, sid, keep=False):
        """Resume a conversation and watch whether it sends a request by itself.

        Args:
            sid: The session id.
            keep: Return the running claude too, instead of ending it.
        Returns:
            True when a request was seen before WATCH_S ran out after the input box showed; with `keep`, (that, the ClaudeWrap).
        """
        since = time.time()
        w = self.probe.start(["--resume", sid])
        seen = []
        ready = []

        def look():
            """Whether the watch is over: a request came, or the box has been there for WATCH_S."""
            if not ready and "\u276f" in w.screen():
                ready.append(time.time())
            if self.probe.requests(sid, since):
                seen.append(True)
                self.delays.append(time.time() - ready[0] if ready else 0.0)
                return True
            return bool(ready) and time.time() - ready[0] > WATCH_S

        wait(look, 45)
        if keep:
            return bool(seen), w
        kill(w)
        return bool(seen)

    def note_reached_model(self, sid):
        """Whether a note of Agentmaster's stands in any request of a session.

        Args:
            sid: The session id.
        Returns:
            True when it does: the lines are for the transcript's reader, never for the model.
        """
        with open(self.probe.log + ".full", encoding="utf-8") as f:
            return any(sid in l and NOTE in json.dumps(json.loads(l)["body"].get("messages")) for l in f)

    def case(self, source, lines, name, extra, mode="buried-apply"):
        """One shape: as it is, and taken back when the planner says so.

        Args:
            source: The base's session id.
            lines: The base's lines.
            name: The shape's name.
            extra: Its lines.
            mode: The mode of rewind_probe.exe that takes it back. Its log line says whether the turn goes on then: always for the
                buried turn, not for an API error taken back to a row Claude Code waits at.
        Returns:
            (name, the printed columns, whether everything was as predicted).
        """
        plain = self.write(source, lines, extra)
        said = self.ask("classify", self.probe.tpath(plain))[1]
        predicted = "verdict=ContinuesTurn" in said or "verdict=ResendsPrompt" in said
        went = self.goes_on(plain)
        fine = went == predicted
        columns = "as it is: %-7s (predicted: %s)" % ("goes on" if went else "waits", "goes on" if predicted else "waits")
        fixed = self.write(source, lines, extra)
        size = os.path.getsize(self.probe.tpath(fixed))
        rc, log = self.ask(mode, self.probe.tpath(fixed), fixed)
        if rc != 0:
            return name, columns + " | not taken back", fine
        with open(self.probe.tpath(fixed), "rb") as f:
            f.seek(size)
            added = f.read().count(b"\n")
        promised = "will NOT continue" not in log
        after = self.goes_on(fixed)
        leaked = self.note_reached_model(fixed)
        return name, columns + " | taken back with %d line(s): %-7s (promised: %s)%s" % (added, "goes on" if after else "waits", "goes on" if promised else "waits",
                                                                                         "  !!! A NOTE REACHED THE MODEL" if leaked else ""), fine and after == promised and not leaked

    def again(self, source, lines, name, extra):
        """A turn whose every continuation is cut before its first reply: taken back, resumed and killed three times over.

        Args:
            source: The base's session id.
            lines: The base's lines.
            name: The shape's name.
            extra: Its lines.
        Returns:
            As `case`.
        """
        sid = self.write(source, lines, extra)
        story = []
        fine = True
        for _ in range(3):
            rc, log = self.ask("buried-apply", self.probe.tpath(sid), sid)
            went, w = self.goes_on(sid, keep=True)
            time.sleep(1.0)
            kill(w)  # the mock holds the answer back, so no reply row exists yet
            waits = "verdict=None" in self.ask("classify", self.probe.tpath(sid))[1]
            fine = fine and rc == 0 and went and waits
            story.append("%s%s" % ("goes on" if went else "WAITS", ", cut: hidden again" if waits else ", cut: NOT hidden"))
        return name, " | ".join(story), fine and not self.note_reached_model(sid)

    def run(self, cases):
        """Run cases side by side and print a line for each, in their order.

        Args:
            cases: A list of (method, source, lines, name, extra), with the take-back's mode after it where it is not the usual one.
        """
        with concurrent.futures.ThreadPoolExecutor(int(os.environ.get("BP_POOL", "8"))) as pool:
            for done in [pool.submit(c[0], *c[1:]) for c in cases]:
                name, columns, fine = done.result()
                self.bad += 0 if fine else 1
                print("  %-4s %-58s %s" % ("ok" if fine else "BAD", name, columns), flush=True)


def main(argv):
    """Run one group.

    Args:
        argv: [port, root, rewind_probe.exe, group, claude.exe].
    Returns:
        0 when every case was as predicted, 1 when not, 2 on a wrong command line.
    """
    if len(argv) < 4 or argv[3] not in ("step", "noted", "other", "stops"):
        print(__doc__)
        return 2
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    if len(argv) > 4:
        ip.CLAUDE = argv[4]
    began = time.time()
    bench = Bench(int(argv[0]), argv[1], argv[2])
    try:
        source, lines, result, prompt = bench.base()
        rows = Rows(prompt)
        note = rows.noted(result["uuid"])
        at, first = (note["uuid"], [note]) if argv[3] == "noted" else (result["uuid"], [])
        if argv[3] == "other":
            cases = [(bench.case, source, lines, n, x) for n, x in others(rows, at)]
            for n, start, x in (("cut three times, under the step", [], result["uuid"]), ("cut three times, under an attachment", [note], note["uuid"])):
                c = rows.lost(x)
                cases.append((bench.again, source, lines, n, start + [c, rows.leaf(c["uuid"])]))
        elif argv[3] == "stops":
            cases = [(bench.case, source, lines, n, x, mode) for n, x, mode in stopped(rows, at)]
        else:
            cases = [(bench.case, source, lines, n, first + x) for n, x in under(rows, at)]
        only = [x for x in os.environ.get("BP_ONLY", "").split(";") if x]
        cases = [c for c in cases if not only or any(x in c[3] for x in only)]
        print("%s, %s" % (ip.CLAUDE, argv[3]))
        bench.run(cases)
    finally:
        bench.mock.kill()
    if bench.delays:
        print("  a claude that goes on sent its request %.1f s after its input box showed (the slowest; the watch is %.0f s)" % (max(bench.delays), WATCH_S))
    print("RESULT: %s, %d cases, %.0f s" % ("PASS" if not bench.bad else "FAIL (%d)" % bench.bad, len(cases), time.time() - began))
    return 1 if bench.bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
