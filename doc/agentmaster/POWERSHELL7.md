# PowerShell 7: every session runs in it, and Agentmaster installs it

Written 2026-12-22. NOT BUILT. The next build must PURGE: `SessionModels.h` (`AppSettings`), `Engine.h` (`Engine`), `Messaging.h`
(`ServiceHooks`) and `AgentManagerContent.h` gained data members.

A managed session is `claude.exe` (or codex) run inside an interactive PowerShell, so that quitting the agent leaves a prompt at
the working folder instead of a dead pane (`BuildPwshHostedCommandline`). That PowerShell is **PowerShell 7** (`pwsh.exe`). On a
PC without one, no session starts, and Agentmaster offers to install Microsoft's.

Code:
- `AgentMaster/ClaudeSpawn.{h,cpp}`: the search (`FindPowerShell7`, and `FindPowerShell7In` for the harness), whether a found one can
  run now (`PowerShell7Usable`), and how a text's quotes are written for its version (`UsePowerShell7`, `PsProgramArgument`).
- `AgentMaster/PowerShell7Install.{h,cpp}`: the install, a state machine on a thread of its own (`PowerShell7Installer`).
- `AgentMaster/Engine.{h,cpp}`: the cached answer and the gate's check (`pwshExePath`, `EnsurePowerShell7Available`).
- `TerminalPage.AgentPowerShell.cpp`: the question with the install inside, and what waits for it.
- `AgentManagerContent.Settings.cpp`: the Settings rows. `Messaging.Inbound.cpp`: the Telegram bot's refusals.

## 0. The request and the owner's picks

The review of 2026-12-22 found what happened without PowerShell 7: Agentmaster fell back to Windows PowerShell 5.1 without a word,
and 5.1 passes a double quote to a program unescaped, so a `/handover` briefing was cut at its first quoted phrase. The owner:
"We must tackle how we deal with no pwsh 7, and use msi install downloaded from microsoft official to install pwsh 7 and use the
path to it. remember sometimes powerhsell 7 hides via pwsh and not powershell".

Picked from live mock-ups the same day:

| Question | Pick | Not picked |
|---|---|---|
| How the install is offered | **Ask once at start** (Recommended), with the comment "or suggest Install which downloads msi and silently installs while showing user progress" | install by itself; a quiet button only |
| What sessions do meanwhile | **Wait for PowerShell 7** | run on Windows PowerShell 5.1 (the Recommended) |

## 1. The search

`FindPowerShell7` returns the full path, the version and where it was found. It takes the first of:

1. the path in Settings (`AppSettings::powerShell7Path`);
2. `pwsh.exe` on PATH;
3. Program Files (`%ProgramW6432%`, then the ARM and the 32-bit one): `PowerShell\<version>\pwsh.exe`, a stable one before a
   preview, then the newest;
4. the registry's App Paths (Microsoft's installer writes it, into whatever folder it installed);
5. the Microsoft Store's alias, a .NET tool, scoop (its program before its shim), and last a Store preview.

These are the places Windows Terminal looks in for its PowerShell profile, plus PATH, App Paths and the setting.

- **Only a file named `pwsh…exe` counts.** `powershell.exe` is Windows PowerShell 5.1, and its file version is Windows' own (10.0),
  so a version check alone would take it for a newer PowerShell.
- **A version below 7 is passed over** (PowerShell Core 6 has the same file name). A file that says no version is taken: the Store's
  alias is an empty file.
- **A path in Settings that names no PowerShell 7 is passed over**, not an error: a deleted folder must not block a PC that has
  another one. Settings says so.
- **One whose installer is still at work is passed over** (`InstallerAtWorkOn`). Microsoft's installer copies 320 files into the
  folder and ~800 below it, `pwsh.exe` among the first: it is there for 5 to 7 s before it can run (exit -2147450726), so a session
  started then died at once. Measured on install, upgrade and uninstall: the installer writes App Paths when every file is there
  and takes it back before it removes the first, and Windows Installer's mark `Global\_MSIExecute` exists exactly while it runs,
  readable without administrator rights. So: a `pwsh.exe` in Program Files that App Paths does not name, while that mark exists,
  is not finished. ⚠ File times say nothing: the installer sets both to the package's.
- **Always a full path.** ConPTY's `CreateProcessW` appends only `.exe`, and a PowerShell installed a moment ago is on no running
  program's PATH yet.

The hook forwarder still runs in Windows PowerShell 5.1 (`ResolveHookHostExe`, HOOKS.md *Hook invocation*): it starts faster, and
nothing with a quote is handed to a program there.

**PowerShell 7.0 to 7.2** pass a double quote on unescaped, as 5.1 does; from 7.3 on PowerShell escapes it. Every text that goes
through PowerShell to a program (a `/handover` briefing, a preset's note) is written by `PsProgramArgument`, which adds the escaping
for those versions; `UsePowerShell7` tells it the version, and `PsEscapedCost` counts the same text. ⚠ `PsDoubleQuote` alone is right
only for text PowerShell itself reads.

## 2. No session starts without it

The engine keeps the answer (`Engine::pwshExePath`, `powerShell7Ready` for other threads). `EnsurePowerShell7Available` is the
check in front of every start. It costs a file check and one system call while the known one is there. When there is none it searches
again, at most once a second, so a PowerShell installed by other means (winget, the Store) is found at the next start, and one that was
uninstalled is noticed. A found one's folder is put on this process's PATH, because the dormant tabs of a window that was restored
without it start a bare `pwsh.exe`.

| Start | What happens without PowerShell 7 |
|---|---|
| Agentmaster's own start | **The question, once** (§3), in the window in front, or after nine seconds in any. "Not now" (or Esc) is remembered (`powerShell7AskAtStart`) |
| Anything started by hand: a new session, entering a tab that has not started, Activate, Resume, Restore, Fork, Restart, Adopt | **The question, every time.** The start is held and goes on by itself once PowerShell 7 is there. Of several tries the last one is kept |
| Activate All | Held as a whole, one entry per window |
| A reopened window's focused tab | Waits; the Agent Manager page shows. It is entered by itself afterwards, unless the user went elsewhere |
| The restore wake (tabs that were busy at the stop) | Waits: its queue keeps, and its timer looks again |
| The automatic restart (HOOKS.md) | Refused with the reason, each try of its series |
| Telegram: a new session, a resume, a fork, a dormant tab's start, a restart | Refused with the reason in the topic (`PowerShell7MissingText`, `ServiceHooks::startBlocked`) |
| The AI search's resume and fork | Refused with the reason in the answer |

A restored window's tabs are still MADE (dormant), so nothing of the workspace is lost while PowerShell is missing.

**Where the check sits:** `_PowerShellGatePasses` runs first inside `_FolderGatePasses` (FOLDER_GATE.md §3), which every start made
by hand passes, and by itself in front of the managed fork, both Adopts and Activate All. Behind them `_LaunchClaudeSession`,
`_LaunchCodexSession` and `_RestartTabIntoFreshSession` refuse on their own (`[launch-blocked]`), except for a window's restore.
⚠ A new way to start a session goes through `_FolderGatePasses`.

Its state is TU-local: every window shares the one UI thread, and one install serves them all.

## 3. The question and the install

One dialog with four faces, one in the whole app at a time (a start made in another window brings the window that shows it to the
front):

- **The question:** what is missing, what Install does (Microsoft's own installer, from Microsoft's GitHub, its signature checked, one
  question from Windows), and the way without administrator rights. [Install PowerShell 7] [Not now | Cancel].
- **Installing:** a progress bar and one line. [Cancel] while it downloads, [Hide] always: the install goes on, what waits starts when
  it is done, and a failure opens the dialog again.
- **It failed:** why, [Try again] [Microsoft's guide] [Close].
- **Ready:** closes by itself when a held session starts, else waits for OK.

A PowerShell that turns up while the question is open (winget in another window) answers it, within two seconds of being complete.

Three things that only showed in a real window:
- The dialog is as wide as its content, so it jumped with every line of progress: the body has one fixed width.
- The question that opens by itself had the keyboard on Install, so an Enter meant for a terminal began the download. A dialog gives
  the keyboard to the first thing in its content that takes it, else to its first button: there the text takes it (a focusable
  `UserControl` around it). ⚠ Focusing the dialog itself in `Opened` does not hold.
- A button is a third of the dialog wide when there are three: "Microsoft's instructions" was cut off.

**The install** (`PowerShell7Installer::_Run`):

1. **Which version.** `https://aka.ms/pwsh-buildinfo-lts`, Microsoft's pointer to the current long-term release. Only a stable
   `7.6.x` is taken, else the pinned `kPowerShell7PinnedVersion`.
2. **The download.** `PowerShell-<version>-win-<arch>.msi` from the PowerShell project's GitHub release, over https only, for the PC's own
   processor (`IsWow64Process2`), into `<profile>\powershell7\` (a packaged Agentmaster's `%TEMP%` can be a private copy msiexec does not
   see). It has its final name only once it is whole. A 404 falls back to the pinned version.
3. **The signature.** `WinVerifyTrust`, then the signer's organization must be Microsoft Corporation and the chain must end at a
   Microsoft root: "trusted" alone means that SOME known publisher signed it. The checked file is held open so that nobody can write,
   replace or delete it until msiexec is done, because the elevated installer must read the very bytes that were checked.
4. **msiexec** with administrator rights: `/i <file> /qn /norestart ADD_PATH=1`, log in `<profile>\powershell7\install.log`. Windows asks
   the user, and nothing else is shown. Exit codes 0 and 3010 count as installed.
5. **The search again** (§1), and the file is deleted.

A declined question (No, or two minutes without an answer: both are error 1223) keeps the downloaded file for the next try, which
checks it again and asks at once. Closing the dialog deletes it.

⚠ **Only the 7.6 line has an MSI.** Microsoft: "Beginning with the PowerShell 7.7.0 release, there is no MSI package available." 7.6 is
the long-term release, supported until 2028-11-14. After that this unit needs another package (the MSIX installs per user, without
administrator rights, but its `pwsh.exe` is an alias).

## 4. Settings

The cog's Claude tab, POWERSHELL 7: what sessions run in (path, where it was found, version), **Use this pwsh.exe** with Browse…, and
**Install PowerShell 7…** while there is none. The path is the way out where nothing may be installed: Microsoft's ZIP needs no
administrator rights and is on no PATH. It applies on Save (`_PowerShellPathChanged`), to sessions started from then on.

## 5. Logs

`hooks.log`: `[pwsh7]` (the search's result at the start and whenever it changes, every held or refused start, every step of the install
with its time), `[launch-blocked] no PowerShell 7`, and `[nav] pwsh7 ask | install clicked | install cancel clicked | ask hidden | ask
closed`.

## 6. Verified

- **The harness** (`tests_powershell7.cpp`, `TestPowerShell7`): the search on scratch folders with made-up versions, one with its
  installer at work included, the pointer, the address, the words, and the whole state machine with a replaced outside world: every
  way out, a decline followed by a second try, cancels while the server is awaited, an exception, a listener that throws, a
  destruction in the middle. The signature check runs on real files: this unsigned test program, Git's `git.exe` (signed by somebody
  else), Microsoft's `pwsh.exe`, and a copy of it with one byte changed. The quoting of both rules runs whole launch lines in the real
  PowerShells (`tests_powershell.cpp`; 5.1 stands for 7.0 to 7.2 there).
- **PowerShell 7.2.24 and 7.0.13** (2026-12-22, Microsoft's ZIPs on a test desktop): the same quoting tests pass; with the old rule
  taken out, both lose every text with a plain quote.
- **The real server** (2026-12-22): the MSI of 7.6.11 in 4.6 s, 118,083,584 bytes, SHA-256
  `630c66f5d33cc658b30a3d1df597da9a02324a8704f4a912d20a99a09ab9db87`; its signature accepted in 141 ms, a damaged copy refused; 7.7.1's
  MSI answers 404.
- **The dialog and the gate on a screen** (2026-12-22): a small window with this very `TerminalPage.AgentPowerShell.cpp`, the real engine
  and the real installer around a stand-in page, on a clean Windows 11 25H2 desktop without PowerShell 7, started as a normal user, UAC
  on. One click on Install, Windows' own question answered, 7.6.11 installed after 17 to 27 s, the dialog gone by itself, the held
  session started, the reopened window's tab entered. Also: "Not now" remembered; the phone's start refused; Cancel in the download
  (2 ms); No in Windows' question, then Try again without a second download; the dialog hidden, then back with the failure; a
  PowerShell installed by hand while the question was open, taken 7 s after its `pwsh.exe` appeared, once it could run.
- **Not verified:** the gate in a running Agentmaster (each start of §2 at its real door). That needs a build. The windows' code passed
  the syntax check with the app's own compiler flags.

## 7. Limits

- Installing needs an administrator's approval, once: the MSI installs for all users. Without one: the ZIP and the path in Settings.
- Agentmaster installs PowerShell and does not update it; Microsoft Update does (the MSI's own default).
- A PC with only a PowerShell preview in Program Files is asked for PowerShell 7 while any other installation runs: the preview's
  installer registers another name. It ends with that installation.
- PowerShell 7.2 with its experimental argument passing switched on by hand gets the quotes escaped twice.
