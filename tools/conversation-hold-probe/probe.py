"""Run the CONVERSATION HOLD's gate for real, in PRIVATE pseudo consoles, against a stand-in "claude" (OBSERVER.md §22).

The gate (ClaudeSpawn.h BuildConversationHoldGateScript) is PowerShell inside every managed resume's launch script: while a
live interactive claude runs the conversation, the tab shows a notice and waits; Enter, a GO file naming the gate's process
(a Start anyway from Telegram or Teams) or that claude's end lets the launch go on. The m5 harness pins the script's TEXT; this probe RUNS
it, the way a managed tab does: `<shell> -NoLogo -NoProfile -NoExit -EncodedCommand <guard prefix + gate + agent + guard
suffix>`, with the gate's template and the console guard both read out of ClaudeSpawn.cpp (never a hand copy). The only
additions are the probe's own markers around it: GATE-BEGIN printed right before the gate (so a test knows the gate runs) and
the stand-in agent after it.

The holder is a copy of PING.EXE named claude.exe (a live process whose name is "claude"), started hidden; its presence row,
written into a scratch CLAUDE_CONFIG_DIR, names the conversation, its pid and its exact creation FILETIME (claude's procStart).
Everything lives under %TEMP%\\conversation-hold-probe\\<shell>\\O'Brien (the apostrophe checks the gate's quoting of its
paths): the user's ~\\.claude and every Agentmaster profile are never touched.

usage:  python -I probe.py [pwsh|ps51|both]  < /dev/null

Scenarios (each prints PASS / FAIL, with the tab's output when it fails):
  free         no holder: the agent starts at once (well inside the 3-second grace), no notice, no HELD file
  scope        the gate leaves the console guard's own variables as they were ($h is still the guard's handle pair)
  reused-pid   a row whose procStart is not the process's own: not a holder, the agent starts at once
  grace        a holder that ends while the gate's 3-second grace runs: no notice, the agent starts right after
  ended        a holder that stays: the notice, the HELD file, the [conv-hold] held line; the holder ends -> the agent starts,
               "That claude has ended", the HELD file gone, the released line
  enter        Enter in the tab -> "Starting it here anyway." and the agent
  go           a GO file naming another process is ignored; one naming the gate -> "(asked from Telegram or Teams)", the agent, and
               the GO file consumed

ALWAYS redirect stdin from /dev/null (or NUL): with stdout redirected, pywinpty can hand the shell the parent's stdin (under
Claude Code a pipe of forwarded input). Needs pywinpty (`winpty`).
"""
import base64
import ctypes
import ctypes.wintypes as wt
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time

import winpty

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, "..", ".."))
SOURCE = os.path.join(REPO, "src", "cascadia", "TerminalApp", "AgentMaster", "ClaudeSpawn.cpp")
sys.dont_write_bytecode = True  # no __pycache__ beside the probes in the repository
sys.path.insert(0, os.path.join(REPO, "tools", "console-guard-probe"))  # `python -I` leaves sys.path without it
import guard  # noqa: E402  (the console guard exactly as the compiler builds it)

SHELLS = {
    "pwsh": r"C:\Program Files\PowerShell\7\pwsh.exe",
    "ps51": r"C:\Windows\System32\WindowsPowerShell\v1.0\powershell.exe",
}
CONVERSATION = "bcb6488d-55bf-4723-8331-5e0021001b37"
ROOT = os.path.join(tempfile.gettempdir(), "conversation-hold-probe")
AGENT_MARK = "AGENT-STARTED"
GATE_MARK = "GATE-BEGIN"
VT = re.compile(r"\x1b\[[0-9;?<>=!]*[ -/]*[@-~]|\x1b\][^\x07\x1b]*(?:\x07|\x1b\\)|\x1b[()][0-9A-Za-z]|\x1b[=>78]")


def child_environment(claude_dir: "str | None" = None) -> dict:
    """Return this process's environment without what ties a child to Agentmaster, a tab or Claude Code.

    Both the shells and the stand-in claude get it. A stand-in that kept the caller's WT_SESSION / AM_SESSION would look, to a
    running Agentmaster's Fleet Observer, like a second claude in the caller's own tab; without them it is at most an
    observe-only external process for the few seconds it lives (it never writes a real presence row).

    Args:
        claude_dir: when given, the scratch CLAUDE_CONFIG_DIR to set (the gate reads its presence rows there).

    Returns:
        A copy of os.environ minus WT_SESSION, AM_SESSION, CLAUDECODE and every AM_* / CCMGR_* / CLAUDE_* / AGENTMASTER_*
        variable, plus CLAUDE_CONFIG_DIR when asked.
    """
    env = {k: v for k, v in os.environ.items()
           if not (k.upper() in ("WT_SESSION", "AM_SESSION", "CLAUDECODE")
                   or k.upper().startswith(("AM_", "CCMGR_", "CLAUDE_", "AGENTMASTER_")))}
    if claude_dir:
        env["CLAUDE_CONFIG_DIR"] = claude_dir
    return env


def gate_template() -> str:
    """Return the gate's PowerShell template exactly as ClaudeSpawn.cpp holds it (the raw literal kConversationHoldGateTemplate).

    Returns:
        The template with its four @@...@@ placeholders.

    Raises:
        OSError: ClaudeSpawn.cpp cannot be read (the probe must run from a repository checkout).
        SystemExit: the literal is missing, or holds a character outside printable ASCII and newlines (the launch's payload
            is meant to stay plain ASCII).
    """
    src = open(SOURCE, encoding="utf-8").read()
    match = re.search(r'LR"AMHOLD\((.*?)\)AMHOLD"', src, re.S)
    if not match:
        raise SystemExit("kConversationHoldGateTemplate not found in " + SOURCE)
    text = match.group(1)
    if any((ord(c) < 0x20 and c != "\n") or ord(c) > 0x7E for c in text):
        raise SystemExit("the gate template holds a character outside printable ASCII")
    return text


def ps_single(value: str) -> str:
    """Quote a value as a PowerShell single-quoted literal, as ClaudeSpawn's PsSingleQuote does (each ' doubled).

    Args:
        value: the text to quote (a path, the conversation id).

    Returns:
        The literal, quotes included.
    """
    return "'" + value.replace("'", "''") + "'"


def build_script(profile: str) -> str:
    """Build the launch's script the way BuildPwshHostedCommandline does: the guard around (gate + newline + the agent).

    Before the gate the probe prints GATE_MARK (so a scenario knows the gate itself runs, not the shell's start-up). The
    agent is cmd.exe printing AGENT_MARK (exit code 0, so the guard's exit note stays silent); the agent line then prints
    the TYPE of the guard's own $h (its pair of console handles, an Object[]), which the gate must not have replaced.

    Args:
        profile: the scratch profile folder (the HELD / GO files and hooks.log go there).

    Returns:
        The whole script.

    Raises:
        OSError, SystemExit: as gate_template and guard.load_template.
    """
    hold = os.path.join(profile, "conversation-hold")
    gate = gate_template()
    gate = gate.replace("@@ID@@", ps_single(CONVERSATION))
    gate = gate.replace("@@GO@@", ps_single(os.path.join(hold, CONVERSATION + ".go")))
    gate = gate.replace("@@HELD@@", ps_single(os.path.join(hold, CONVERSATION + ".held")))
    gate = gate.replace("@@LOG@@", ps_single(os.path.join(profile, "hooks.log")))
    agent = ("& 'C:\\Windows\\System32\\cmd.exe' /c echo " + AGENT_MARK +
             "; Write-Host ('SCOPE h=' + $(if($h){$h.GetType().Name}else{'null'}))")
    return guard.load_template().replace("RUN", "Write-Host '" + GATE_MARK + "'\n" + gate + "\n" + agent)


class Holder:
    """A stand-in claude: PING.EXE copied as claude.exe, started hidden, with its presence row once write_row is called."""

    def __init__(self, bin_dir: str, sessions: str):
        """Start the stand-in (a ten-minute ping, ended by end()).

        Args:
            bin_dir: where claude.exe is copied.
            sessions: the scratch presence folder (<CLAUDE_CONFIG_DIR>\\sessions).

        Raises:
            OSError: PING.EXE cannot be copied, or the copy cannot be started.
        """
        exe = os.path.join(bin_dir, "claude.exe")
        if not os.path.exists(exe):
            shutil.copy2(r"C:\Windows\System32\PING.EXE", exe)
        self.proc = subprocess.Popen([exe, "-n", "600", "127.0.0.1"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                     stdin=subprocess.DEVNULL, env=child_environment(), cwd=bin_dir,
                                     creationflags=0x08000000)  # CREATE_NO_WINDOW
        self.sessions = sessions
        self.row = os.path.join(sessions, f"{self.proc.pid}.json")

    def creation_filetime(self) -> int:
        """Read the stand-in's creation time, the value a claude writes as its row's procStart.

        Returns:
            The creation time as a FILETIME (100-ns ticks since 1601, UTC).

        Raises:
            OSError: the process cannot be opened (it ended).
        """
        k32 = ctypes.windll.kernel32
        h = k32.OpenProcess(0x1000, False, self.proc.pid)  # PROCESS_QUERY_LIMITED_INFORMATION
        if not h:
            raise OSError(f"OpenProcess({self.proc.pid}) failed")
        try:
            create, exit_, kernel, user = wt.FILETIME(), wt.FILETIME(), wt.FILETIME(), wt.FILETIME()
            if not k32.GetProcessTimes(h, ctypes.byref(create), ctypes.byref(exit_), ctypes.byref(kernel), ctypes.byref(user)):
                raise OSError(f"GetProcessTimes({self.proc.pid}) failed")
        finally:
            k32.CloseHandle(h)
        return (create.dwHighDateTime << 32) | create.dwLowDateTime

    def write_row(self, proc_start_offset: int = 0) -> None:
        """Write its presence row (kind interactive), optionally with a WRONG procStart (a reused pid's row).

        Args:
            proc_start_offset: added to the real creation FILETIME (0 = the exact value a claude writes).

        Raises:
            OSError: the row cannot be written, or the process cannot be read (creation_filetime).
        """
        row = {"pid": self.proc.pid, "sessionId": CONVERSATION, "cwd": "K:\\source\\Gym.NET", "startedAt": int(time.time() * 1000),
               "procStart": str(self.creation_filetime() + proc_start_offset), "kind": "interactive"}
        with open(self.row, "w", encoding="utf-8") as f:
            json.dump(row, f)

    def end(self) -> None:
        """End the stand-in (as a claude that dies) and leave its row behind, as a crashed claude does."""
        self.proc.kill()
        self.proc.wait(10)


class Tab:
    """One shell in a private 120x30 pseudo console, running the launch script; collects everything it prints."""

    def __init__(self, shell: str, script: str, claude_dir: str):
        """Spawn the shell.

        Args:
            shell: the PowerShell to run (SHELLS).
            script: the launch script (build_script).
            claude_dir: the scratch CLAUDE_CONFIG_DIR the gate reads.

        Raises:
            OSError: the shell cannot be started (pywinpty).
        """
        # Nothing that ties the shell to a tab, a session or a profile: the gate must only see the scratch folders.
        b64 = base64.b64encode(script.encode("utf-16-le")).decode("ascii")
        self.proc = winpty.PtyProcess.spawn([shell, "-NoLogo", "-NoProfile", "-NoExit", "-EncodedCommand", b64],
                                            dimensions=(30, 120), env=child_environment(claude_dir), cwd=os.path.dirname(claude_dir))
        self.text = ""
        self._lock = threading.Lock()
        threading.Thread(target=self._pump, daemon=True).start()

    def _pump(self) -> None:
        """Copy the console's output into self.text until it closes (pywinpty's read blocks; EOF or a closed console ends it)."""
        while True:
            try:
                chunk = self.proc.read(65536)
            except Exception:  # noqa: BLE001 - EOF or a terminated shell ends the pump; nothing to report
                return
            with self._lock:
                self.text += chunk

    def screen(self) -> str:
        """Read everything printed so far.

        Returns:
            The output with its VT sequences removed (line breaks kept).
        """
        with self._lock:
            raw = self.text
        return VT.sub("", raw)

    def wait_for(self, needle: str, timeout: float) -> bool:
        """Wait until the output holds `needle`.

        Args:
            needle: the text to find (VT sequences are removed first).
            timeout: seconds to wait at most.

        Returns:
            True when the text appeared within the timeout, else False.
        """
        deadline = time.time() + timeout
        while time.time() < deadline:
            if needle in self.screen():
                return True
            time.sleep(0.05)
        return needle in self.screen()

    def shell_pid(self) -> int:
        """Name the shell's own process — what the gate writes as gatePid ($PID) and what a GO file must hold.

        Returns:
            The process id pywinpty started.
        """
        return self.proc.pid

    def close(self) -> None:
        """End the shell and its console (a tab closed); a shell already gone is no error."""
        try:
            self.proc.terminate(force=True)
        except Exception:  # noqa: BLE001 - the shell already ended
            pass


def run(shell_name: str) -> int:
    """Run every scenario with one shell, each in a fresh tab.

    Args:
        shell_name: a key of SHELLS ("pwsh" or "ps51").

    Returns:
        The number of failed checks.

    Raises:
        OSError: a scratch folder, the stand-in or the shell cannot be made.
    """
    shell = SHELLS[shell_name]
    base = os.path.join(ROOT, shell_name)
    shutil.rmtree(base, ignore_errors=True)
    root = os.path.join(base, "O'Brien")  # every path the gate gets holds an apostrophe: its quoting is under test
    claude_dir = os.path.join(root, "claude")
    sessions = os.path.join(claude_dir, "sessions")
    profile = os.path.join(root, "profile")
    hold = os.path.join(profile, "conversation-hold")
    bin_dir = os.path.join(base, "bin")
    for d in (sessions, profile, bin_dir):
        os.makedirs(d, exist_ok=True)
    held = os.path.join(hold, CONVERSATION + ".held")
    go = os.path.join(hold, CONVERSATION + ".go")
    log = os.path.join(profile, "hooks.log")
    script = build_script(profile)
    failures = 0

    def check(name: str, ok: bool, tab: "Tab | None" = None) -> None:
        """Print one check's verdict; on a failure count it and show the tab's last output."""
        nonlocal failures
        print(f"  {'PASS' if ok else 'FAIL'}  [{shell_name}] {name}")
        if not ok:
            failures += 1
            if tab is not None:
                print("        output: " + tab.screen()[-1500:].replace("\n", "\n        "))

    def clean_rows() -> None:
        """Remove every presence row, so the next scenario starts with no holder."""
        for f in os.listdir(sessions):
            os.remove(os.path.join(sessions, f))

    def read(path: str) -> str:
        """Return a file's text, or "" when it does not exist."""
        return open(path, encoding="utf-8").read() if os.path.exists(path) else ""

    # free: no holder at all -> no grace wait, no notice.
    tab = Tab(shell, script, claude_dir)
    began = tab.wait_for(GATE_MARK, 30)
    t0 = time.time()
    started = tab.wait_for(AGENT_MARK, 20)
    dt = time.time() - t0
    check(f"free: the agent starts at once ({dt:.2f} s after the gate began, under the 3-s grace)", began and started and dt < 2.5, tab)
    check("free: no notice, no HELD file", "[Agentmaster]" not in tab.screen() and not os.path.exists(held), tab)
    check("scope: the console guard's own $h is still its handle pair", tab.wait_for("SCOPE h=Object[]", 5), tab)
    tab.close()

    # reused-pid: a row whose procStart is 5 s off is another process's: not a holder, so no grace and no notice.
    holder = Holder(bin_dir, sessions)
    holder.write_row(proc_start_offset=50_000_000)
    tab = Tab(shell, script, claude_dir)
    began = tab.wait_for(GATE_MARK, 30)
    t0 = time.time()
    started = tab.wait_for(AGENT_MARK, 20)
    dt = time.time() - t0
    check(f"reused-pid: a row whose procStart is not the process's own holds nothing ({dt:.2f} s)",
          began and started and dt < 2.5 and "[Agentmaster]" not in tab.screen(), tab)
    tab.close()
    holder.end()
    clean_rows()

    # grace: a holder that ends while the grace runs is waited out without a word.
    holder = Holder(bin_dir, sessions)
    holder.write_row()
    tab = Tab(shell, script, claude_dir)
    began = tab.wait_for(GATE_MARK, 30)
    time.sleep(1.2)
    waited = AGENT_MARK not in tab.screen()
    holder.end()
    t0 = time.time()
    started = tab.wait_for(AGENT_MARK, 10)
    dt = time.time() - t0
    check("grace: the gate waits while the holder lives (1.2 s into the grace, no agent yet)", began and waited, tab)
    check(f"grace: the holder's end inside the grace starts the agent ({dt:.2f} s later)", started and dt < 2.5, tab)
    check("grace: and no notice", "already running in another claude" not in tab.screen() and not os.path.exists(held), tab)
    tab.close()
    clean_rows()

    # ended: a holder that stays (past the grace); then it ends.
    holder = Holder(bin_dir, sessions)
    holder.write_row()
    tab = Tab(shell, script, claude_dir)
    check("ended: the notice names the holder", tab.wait_for(f"already running in another claude (pid {holder.proc.pid}", 30), tab)
    check("ended: the agent waits", AGENT_MARK not in tab.screen(), tab)
    time.sleep(0.5)
    held_text = read(held)
    check("ended: the HELD file names the gate and the holder",
          f"gatePid={tab.shell_pid()}\n" in held_text and f"holderPid={holder.proc.pid}\n" in held_text and "holderCwd=K:\\source\\Gym.NET\n" in held_text, tab)
    check("ended: hooks.log has the held line",
          f"[conv-hold] {CONVERSATION[:8]} tab start held: a live claude (pid {holder.proc.pid}, started " in read(log), tab)
    time.sleep(1.5)
    check("ended: still waiting 2 s later", AGENT_MARK not in tab.screen(), tab)
    holder.end()
    check("ended: the holder's end starts the agent", tab.wait_for(AGENT_MARK, 10) and "That claude has ended" in tab.screen(), tab)
    time.sleep(0.5)
    check("ended: the HELD file is gone, the released line written",
          not os.path.exists(held) and f"[conv-hold] {CONVERSATION[:8]} tab start released: ended" in read(log), tab)
    tab.close()
    clean_rows()

    # enter: Enter in the tab starts it anyway; another key does not.
    holder = Holder(bin_dir, sessions)
    holder.write_row()
    tab = Tab(shell, script, claude_dir)
    check("enter: the notice", tab.wait_for("Press Enter to start it here anyway", 30), tab)
    tab.proc.write("x")
    time.sleep(1.5)
    check("enter: another key does not start it", AGENT_MARK not in tab.screen(), tab)
    tab.proc.write("\r")
    check("enter: Enter starts the agent anyway", tab.wait_for(AGENT_MARK, 10) and "Starting it here anyway." in tab.screen(), tab)
    time.sleep(0.5)
    check("enter: the HELD file is gone, the released line written",
          not os.path.exists(held) and f"[conv-hold] {CONVERSATION[:8]} tab start released: enter" in read(log), tab)
    tab.close()
    holder.end()
    clean_rows()

    # go: a GO file for another process is ignored; one for this gate starts it.
    holder = Holder(bin_dir, sessions)
    holder.write_row()
    tab = Tab(shell, script, claude_dir)
    check("go: the notice", tab.wait_for("Press Enter to start it here anyway", 30), tab)
    os.makedirs(hold, exist_ok=True)
    with open(go, "w", encoding="ascii") as f:
        f.write(str(tab.shell_pid() + 4))
    time.sleep(2.0)
    check("go: a GO file naming another process is ignored (and left alone)", AGENT_MARK not in tab.screen() and os.path.exists(go), tab)
    with open(go, "w", encoding="ascii") as f:
        f.write(str(tab.shell_pid()))  # ConversationHoldGoFileText: the decimal pid alone
    check("go: a GO file naming this gate starts the agent", tab.wait_for(AGENT_MARK, 10) and "(asked from Telegram or Teams)" in tab.screen(), tab)
    time.sleep(0.5)
    check("go: the gate consumed its GO file and removed its HELD file", not os.path.exists(go) and not os.path.exists(held), tab)
    check("go: the released line", f"[conv-hold] {CONVERSATION[:8]} tab start released: remote" in read(log), tab)
    tab.close()
    holder.end()
    clean_rows()
    return failures


def main() -> int:
    """Run the scenarios for the shells asked on the command line (default both).

    Returns:
        0 when every check passed, 1 when any failed, 2 for an unknown shell name.

    Raises:
        OSError: a scratch folder, the stand-in or a shell cannot be made.
        SystemExit: ClaudeSpawn.cpp does not hold the gate or the guard as expected.
    """
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    which = sys.argv[1] if len(sys.argv) > 1 else "both"
    if which not in ("both", *SHELLS):
        print(__doc__)
        return 2
    shells = list(SHELLS) if which == "both" else [which]
    failures = 0
    for name in shells:
        print(f"== {name}: {SHELLS[name]}")
        failures += run(name)
    print(f"{failures} failure(s)")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
