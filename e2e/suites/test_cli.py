"""The `agentmaster` CLI (doc/agentmaster/flows/22-cli-and-session-database.md, CLI).

The CLI is the console program beside the app — `agentmaster-cli.exe` in the install folder (`C:\\e2e\\am` in the
guest) — that reads the profile's files and the processes, app up or down, and answers in text or in a JSON envelope
`{schemaVersion: 2, profile, …}`. These tests run the CLI of the build under test directly, as a script or an agent
would, with the app's own environment (CLAUDE_CONFIG_DIR, PATH, the mock) and with or without the test's
AGENTMASTER_PROFILE.
"""
import json
import os
import subprocess
from pathlib import Path

import pytest

from amdriver.app import find_agentmaster_pids
from amdriver.waits import wait_until

STATE_WAIT_S = 120.0
"""How long a state may take to show on a loaded desktop (test_session_state.py's bound, for the same reasons)."""


def _cli(am, *args: str, inherit_profile: bool = True, timeout_s: float = 60.0) -> subprocess.CompletedProcess:
    """Run the build's agentmaster-cli.exe in the app's environment.

    Args:
        am: The app: its exe names the install folder, its isolation the environment and the working folder.
        *args: The CLI's arguments (e.g. "sessions", "--json").
        inherit_profile: Keep the test's AGENTMASTER_PROFILE, as a shell inside the app has it; False runs the CLI
            the way a plain shell outside any Agentmaster does (no profile in the environment).
        timeout_s: How long the CLI may take.
    Returns:
        The finished process, stdout and stderr as bytes.
    Raises:
        subprocess.TimeoutExpired: When the CLI did not end in time.
        FileNotFoundError: When the install folder holds no agentmaster-cli.exe.
    """
    env = am.iso.env()
    if not inherit_profile:
        env.pop("AGENTMASTER_PROFILE", None)
    return subprocess.run([str(am.exe.with_name("agentmaster-cli.exe")), *args], env=env, capture_output=True,
                          timeout=timeout_s, cwd=str(am.iso.work_dir))


def _same_path(a: Path, b: Path) -> bool:
    """Whether two Windows paths name the same folder (case and separators folded, no file system access).

    Args:
        a: One path.
        b: The other.
    Returns:
        True when they are equal after normalization.
    """
    return os.path.normcase(os.path.normpath(str(a))) == os.path.normcase(os.path.normpath(str(b)))


@pytest.mark.p2
@pytest.mark.flow("CLI-02")
@pytest.mark.needs_fix("CLI-K2")
def test_a_plain_shell_reads_the_installs_own_profile(am):
    """CLI-02 / CLI-K2's fix (4950ece21, 2026-10-23): the CLI beside an unpackaged RELEASE install, run from a plain
    shell — no AGENTMASTER_PROFILE inherited — answers from the profile the app beside it resolves (ResolveProfileDir:
    here no `profile.path` beside the exe, no portable marker, and no saved choice in `~/.agentmaster.profiles`, so
    `%USERPROFILE%\\.agentmaster`), never from `%USERPROFILE%\\.agentmaster-dev`. On 0.8.0 every configuration of the
    CLI carried the dev brand (AGENTMASTER_DEV), so a release CLI called like this read the DEV profile, and created it.

    The call runs while the app is up (on the test's own profile); the CLI's answer is the empty fleet of the profile
    it reads, which is all this test needs: the envelope's `profile` names the folder it read.

    Args:
        am: The app (its install folder holds the CLI under test).
    """
    home = Path(os.environ.get("USERPROFILE", r"C:\Users\Docker"))
    out = _cli(am, "sessions", "--json", inherit_profile=False)
    stderr = out.stderr.decode("utf-8", "replace")
    assert out.returncode == 0, f"exit {out.returncode}: {stderr}"
    reply = json.loads(out.stdout.decode("utf-8-sig"))
    assert reply.get("schemaVersion") == 2, reply
    profile = Path(reply["profile"])
    assert not _same_path(profile, home / ".agentmaster-dev"), f"the release CLI read the DEV profile: {profile}"
    if not (home / ".agentmaster.profiles").exists():
        assert _same_path(profile, home / ".agentmaster"), f"not the install's own profile: {profile}"


def _reply(out: subprocess.CompletedProcess) -> dict:
    """The JSON envelope of a run that must have succeeded.

    Args:
        out: The finished `--json` run.
    Returns:
        The envelope.
    Raises:
        AssertionError: When the exit code is not 0, the output holds a character outside ASCII (PowerShell would read it
            as garbage: CLI.md §5), or the schema is not 2.
    """
    assert out.returncode == 0, f"exit {out.returncode}: {out.stderr.decode('utf-8', 'replace')}"
    assert out.stdout.isascii(), "the --json answer is not ASCII"
    reply = json.loads(out.stdout)
    assert reply.get("schemaVersion") == 2, reply
    return reply


def _app_line(am, tail: str, timeout_s: float = 60.0) -> subprocess.CompletedProcess:
    """Run the APP's own exe with a raw command line: what `agentmaster <tail>` runs in an unpackaged install.

    The line is one string on purpose. Given a list, Python puts quotes only where they are needed, and the plugin that
    opened 54 windows on the owner's PC quoted every argument.

    Args:
        am: The app; its exe is run with its own environment, its output captured.
        tail: Everything after the program's name, as typed.
        timeout_s: How long it may take.
    Returns:
        The finished process, stdout and stderr as bytes.
    Raises:
        subprocess.TimeoutExpired: When it did not end, as an app that opened a window would not.
    """
    return subprocess.run(f'"{am.exe}" {tail}', env=am.iso.env(), capture_output=True, timeout=timeout_s,
                          cwd=str(am.iso.work_dir))


@pytest.mark.p1
@pytest.mark.flow("CLI-01")
@pytest.mark.needs_fix("CLI-K4")
def test_a_session_reads_in_the_cli_as_on_its_card(am, s1):
    """CLI-01 phase 1, E3: the CLI's `state` is the app's (its card said Waiting for you, the CLI Idle), the model is
    the newest reply's (it was blank for every session), the last exchange is there, and the session is found by its title
    and its id in capitals too.

    Args:
        am: The app.
        s1: A session whose first turn ended ("ready").
    """
    def row() -> dict:
        """The session's row in `sessions --json` now.

        Returns:
            The row.
        Raises:
            StopIteration: When the CLI does not list it.
        """
        return next(s for s in _reply(_cli(am, "sessions", "--json"))["sessions"] if s["id"] == s1.id)

    # Both sides move (Waiting for you becomes Idle once the tab is looked at), so they must meet, not match at once.
    wait_until(lambda: row()["state"] == s1.state, 20, what="the CLI's state is the app's")
    now = row()
    assert now["linkState"] == "linked" and now["live"] and now.get("model"), now

    for ref in (s1.title.upper(), s1.id.upper(), s1.short, f'"{s1.title}"'):
        shown = _reply(_cli(am, "show", ref, "--json"))["session"]
        assert shown["id"] == s1.id, f"{ref!r} found {shown['title']!r}"
    assert shown["lastUserPrompt"].startswith("ready") and shown["lastAssistantReply"] == "ready", shown
    assert [m["role"] for m in shown["conversation"]][-2:] == ["user", "assistant"], shown["conversation"]


@pytest.mark.p1
@pytest.mark.flow("CLI-01")
@pytest.mark.needs_fix("CLI-K4")
def test_a_failed_turn_reads_error_and_ends_a_wait_with_its_own_code(am, s1):
    """CLI-01 E5: a turn that died on an API error reads Error with its message (the heartbeat says idle, as after any
    turn), and `show --wait` on it exits 6: it answered 0, and a script took the half turn for the answer.

    Args:
        am: The app.
        s1: A session at rest.
    """
    s1.ask('filter [[mock error 400 invalid_request_error "Output blocked by content filtering policy"]]', wait="sent")
    s1.wait_state("Error", timeout_s=STATE_WAIT_S)
    shown = _reply(_cli(am, "show", s1.id, "--json"))["session"]
    assert shown["state"] == "Error" and "content filtering policy" in shown["errorMessage"], shown
    out = _cli(am, "show", s1.id, "--wait", "10")
    assert out.returncode == 6, f"exit {out.returncode}: {out.stderr.decode('utf-8', 'replace')}"


@pytest.mark.p1
@pytest.mark.flow("CLI-01")
@pytest.mark.needs_fix("CLI-K3")
def test_no_way_of_typing_a_request_opens_a_window(am, s1):
    """CLI-01 E6 (CLI.md §2d): the app's exe answers a request whose verb is in quotes, in capitals or after `--profile`,
    and says what is wrong with a typo. Each of these opened a window with a tab that tried to run it, with exit code 0 and
    no output.

    Args:
        am: The app, whose windows are counted before and after.
        s1: The session asked for.
    """
    windows, processes = set(am.main_hwnds()), find_agentmaster_pids(am.exe)
    for tail in (f'"show" "{s1.id}" "--json"', f"SHOW {s1.id} --json", f'--profile "{am.iso.profile_dir}" show {s1.id} --json'):
        assert _reply(_app_line(am, tail))["session"]["id"] == s1.id, tail
    for tail, says in ((f"shwo {s1.id}", "unknown verb"), ("--jsn sessions", "unknown flag"), ('"sessions --json"', "as one word")):
        out = _app_line(am, tail)
        said = out.stderr.decode("utf-8", "replace")
        assert out.returncode == 2 and says in said and not out.stdout, f"{tail}: exit {out.returncode}, {said!r}"
    assert set(am.main_hwnds()) == windows and find_agentmaster_pids(am.exe) == processes, "a request opened a window"


@pytest.mark.p2
@pytest.mark.flow("CLI-01")
@pytest.mark.needs_fix("CLI-K5")
def test_what_is_wrong_is_refused_and_nothing_is_created(am):
    """CLI-01 phase 4: an unknown value, a flag the verb does not read, a missing reference and a profile folder that is not
    there are usage errors with one line on stderr. Each was read as "no filter" (or as a new, empty profile, whose folder
    the CLI then made) and answered with exit code 0.

    Args:
        am: The app (its environment and working folder).
    """
    missing = am.iso.work_dir / "no-such-profile"
    for args, says in ((("sessions", "--state", "foo"), "no such state"), (("tabs", "--state", "idle"), "says nothing to tabs"),
                       (("sessions", "--instance", "dve"), "no such install"), (("sessions", "foo"), "takes flags only"),
                       (("show",), "which session"), (("show", "x", "--tail", "abc"), "--tail needs a number"),
                       (("sessions", "--dir"), "needs a value"), (("--json",), "which verb"),
                       (("sessions", "--profile", str(missing)), "no profile folder")):
        out = _cli(am, *args)
        said = out.stderr.decode("utf-8", "replace")
        assert out.returncode == 2 and says in said and not out.stdout, f"{args}: exit {out.returncode}, {said!r}"
    assert not missing.exists(), "the CLI created the profile folder it was told to read"


@pytest.mark.p2
@pytest.mark.flow("CLI-02")
@pytest.mark.needs_fix("CLI-K6")
def test_powershell_captures_an_unpackaged_installs_answer(am):
    """CLI-02 phase 4 (CLI.md §2a): with the install folder on PATH, PowerShell's `agentmaster` finds the zip's
    agentmaster.com, waits for it and gets its output and exit code. It found Agentmaster.exe, a GUI program it does not
    wait for, and captured nothing.

    Args:
        am: The app; its install folder must come from a portable zip (the e2e desktop's does).
    """
    script = (f"$env:PATH = '{am.exe.parent};' + $env:PATH; $o = agentmaster sessions --json; "
              "Write-Output $LASTEXITCODE; Write-Output $o")
    out = subprocess.run(["powershell.exe", "-NoProfile", "-Command", script], env=am.iso.env(), capture_output=True,
                         timeout=120, cwd=str(am.iso.work_dir))
    code, _, answer = out.stdout.decode("ascii", "replace").strip().partition("\n")
    assert code.strip() == "0" and json.loads(answer)["schemaVersion"] == 2, out.stdout[:400]
