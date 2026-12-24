# conversation-hold-probe

Runs the **conversation hold**'s gate for real, in **private** pseudo consoles, with a stand-in claude as the holder
(OBSERVER.md §22; the gate is `BuildConversationHoldGateScript`, `ClaudeSpawn.h`).

**What the gate does.** Every resume a managed tab launches starts with a small PowerShell gate, inside the tab's launch script.
While a live interactive claude runs that conversation, the gate shows a notice and waits. Three things let the launch go on:

- Enter in the tab ("start it here anyway");
- a GO file naming the gate's own process (▶ Start anyway in Telegram, ▶️ on the hold's notice in Teams);
- the end of that claude.

While it waits, it keeps a HELD file that the Telegram bot and the Teams connector read.

The m5 harness pins the gate's **text**. This probe **runs** it the way a tab does:
`<shell> -NoLogo -NoProfile -NoExit -EncodedCommand <console guard prefix + gate + agent + console guard suffix>`. Both the gate
template and the console guard are read out of `ClaudeSpawn.cpp`, so the probe tests the code as written, never a hand copy.

## Files

| file | what it is |
|---|---|
| `probe.py` | builds the launch script, starts the stand-in holder and the tabs, plays Enter / the GO file / the holder's end, and checks the screen, the HELD and GO files and `hooks.log` |

It reuses `tools/console-guard-probe/guard.py`, which reads the console guard's two literals.

## Run

From this folder, with a Python that has `pywinpty`:

```bash
python -I probe.py both < /dev/null   # PowerShell 7 and Windows PowerShell 5.1 (or: pwsh | ps51)
```

Each scenario prints PASS or FAIL, with the tab's last output when it fails. The exit code is 0 only when every check passed.

| scenario | what it checks |
|---|---|
| free | no holder: the agent starts at once (well inside the 3-second grace), no notice, no HELD file |
| scope | the gate leaves the console guard's own `$h` (its pair of console handles) as it was |
| reused-pid | a presence row whose `procStart` is not the process's own creation time holds nothing |
| grace | a holder that ends inside the grace is waited out without a word |
| ended | the notice, the HELD file (`gatePid`, `holderPid`, `holderCwd`), the `[conv-hold] … tab start held` line; the holder's end starts the agent, the HELD file goes, `released: ended` |
| enter | another key does nothing; Enter starts the agent anyway (`released: enter`) |
| go | a GO file naming another process is ignored and left alone; one naming the gate starts the agent, the gate deletes it (`released: remote`) |

## The holder

The holder is a copy of `PING.EXE` named `claude.exe`, a live process whose name is `claude`, started hidden. Its presence row
goes into a scratch `CLAUDE_CONFIG_DIR`. The row names the conversation, the pid and the process's exact creation FILETIME,
which is what claude writes as `procStart`.

## Measured (2026-11-23, PowerShell 7.6.10 and Windows PowerShell 5.1.26100)

All 23 checks pass in each shell, 46 in all. The agent starts 0.15–0.25 s after the gate begins when nothing holds the
conversation. It starts 0.25–0.40 s after the holder ends inside the grace.

A held tab shows:

```
[Agentmaster] This conversation is already running in another claude (pid 94804, started 08:45:30, in K:\source\Gym.NET).
[Agentmaster] Starting it here too would make two agents work in one conversation, so this tab waits.
[Agentmaster] Press Enter to start it here anyway, or close this tab. It starts by itself when that claude ends.
[Agentmaster] That claude has ended: starting the conversation here.
```

## Rules

- **Always redirect stdin from `/dev/null` (or NUL).** With stdout redirected, pywinpty can hand the shell the parent's stdin.
  Under Claude Code that stdin is a pipe carrying forwarded input (see `tools/console-guard-probe/README.md`).
- Everything lives under `%TEMP%\conversation-hold-probe\<shell>\O'Brien`. The apostrophe in every path checks the gate's
  quoting. The user's `~\.claude` and every Agentmaster profile are never read or written.
- The shells and the stand-in get an environment without `WT_SESSION`, `AM_SESSION` or any `AM_*` / `CCMGR_*` / `CLAUDE_*` /
  `AGENTMASTER_*` variable. To a running Agentmaster's Fleet Observer, the stand-in is then at most an observe-only external
  process for its few seconds, never a claude in the caller's own tab.
- Never point it at a live tab or a real conversation.
