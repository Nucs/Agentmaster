# The missing-folder gate: asking before a start in a folder that is gone

Written 2026-12-05. NOT BUILT. No purge needed: `TerminalPage.h` and `Messaging.h` gained member functions only, no data
member, no `.idl`, no `SessionModels.h`.

A session whose working folder was moved, renamed or deleted fails every start. Windows Terminal cannot create the process
in that folder ("Could not access starting directory", error 0x8007010B, ERROR_DIRECTORY), the tab shows only that error,
and the liveness sweep archives the session about 1.6 s later. This gate asks before such a start, and can point the
session at the folder's new place.

Code:
- `AgentMaster/SessionFolderMove.{h,cpp}`: the engine half. It holds Claude Code's project folder name, the folder probe, and
  the move's plan and transaction. The engine harness tests it (`tests_folder_move.cpp`, `TestSessionFolderMove`).
- `TerminalPage.AgentFolderGate.cpp`: the window half. It holds the gate, the dialogs, the picker, the move on a worker, the
  record, the rebuild of a dormant tab, and the automatic starts' skips.
- `Messaging.Inbound.cpp` (`_folderMissingNote`, `_startDormantTab`, and the checks before each restart) and
  `Messaging.Queue.cpp`: the Telegram bot's half.
- The seams are listed in §3.

## 1. The request and the user's picks

The trigger was production on 2026-12-05 (HANDOVER_tab-tooltip.md §9, crash #8). The user moved `K:\source\KvNode`. The
session "httpasm" (cwd there) then failed its launch at every restore. Its lingering side-panel card, hovered, crashed the
app (fixed separately, 47bd1408d). The request: "Can agentmaster show a dialog before the session loads a breaks that warns
and asks if user is sure with cancel".

The user picked from live mockups (AskUserHtmlQuestion) the same day:

| Question | Pick | Not picked |
|---|---|---|
| When | **Every start made by hand asks** (Recommended). Starts nobody clicked never start in a missing folder, and no dialog opens by itself | ask only on entering a tab or resuming; ask at every start, automatic ones too |
| Buttons | **[Choose the folder…] [Start anyway] [Cancel]**, Cancel the default. The user's note: "With backup and swap, ensuring atomicity and no mistakes" | Start anyway / Cancel; + Close tab |
| Transcripts | **Move them (backup + swap)**, although a resume finds a conversation from any folder (proven below) | leave them where they are (the Recommended) |
| Sessions | **Only this session** | every session of the folder, with an "only this one" button; every session, no choice |
| Memory | **Copy it** (Recommended): only into a new folder that has none; the original stays | leave it; move it |

**Proven before the design** (Claude Code 2.1.322, an isolated `CLAUDE_CONFIG_DIR`, a scripted fake API, both headless and
in the real TUI). Take a conversation filed under folder A, delete A, and start `claude --resume <id>` in folder B. Claude
Code loads the history (the API received the first message), adds "Environment update: Primary working directory: B", and
keeps appending to the file under A's project folder. Moving the files is therefore not needed for the resume itself. What
the move adds, proven on the real httpasm in §7: Claude Code's own `/resume` list in the new folder shows the session, and its
project memory follows.

## 2. What each start does when the folder is missing

| Start | What happens |
|---|---|
| You enter a tab that has not started (click, keys, a jump) | **The dialog.** The selection goes back to the tab you were on (or the Agent Manager page stays), so the un-started control is never laid out and never starts |
| Activate (a tab's menu, Shift+Click, a launch from the Manager page) | The dialog |
| Resume / Restore from the Sessions page, the side panel, the AI search, the tab trail | The dialog, before any record is seeded |
| Fork (the Sessions page, the side panel) | The dialog. Choose the folder moves the SOURCE session, then forks in the new folder. Since 2026-12-25 (NOT BUILT) it comes BEFORE the fork dialog (AI_TITLES.md §14), so its Cancel cannot throw away a message already typed there |
| Restart (the tab menu, the exit banner's Enter, the board) | The dialog, before the interrupted-turn question |
| A new session in a missing folder (Claude or Codex) | The dialog. Choose the folder opens the new session in the folder picked (nothing to move) |
| A reopened window's focused tab | **Waits.** The Agent Manager page shows instead, and the restore wake's barrier stops watching that tab |
| The restore wake (busy tabs at start) | **Skipped.** No pacing slot is spent, and one `[folder-gate]` line is logged |
| Activate All | **Skipped.** The skipped tabs are named in ONE notice when the drip ends |
| The automatic restart (HOOKS.md) | **Refused.** `_connectionLostRestartRefusal` says why, and each try of its series is refused until the folder is back |
| Telegram: a resume, a fork or a new session from the phone | **Refused.** The reason goes back to the topic (`_NoteRemoteLaunchRefusal`) |
| Telegram: a dormant tab's start (a queued message, /steer, a ticket's Steer, a retry, ▶ Reactivate, /activate) | **The tab stays dormant.** The bot checks the folder itself, through its bounded `SharedFolderProber`, and tells the topic: at most once per session in 10 minutes for queued messages, and always for /activate and Reactivate. The PC's `start` action refuses too (the belt) |
| Telegram: a restart (🔄 Restart Session, /restartsession, the restart questions' buttons, ▶ Reactivate of an errored or exited session) | **Refused with the reason**, by the bot BEFORE it asks the window and before any question about the turn. The window's restart sink carries no origin, so without this check a phone restart would ask at the PC |

**Start anyway** starts as before (and fails). It is an approval for that session (or, for a new session, that folder) for
60 s, so that the start's own chain passes: a resume that opens a dormant tab and then starts it in place goes through two
gates. **Cancel** starts nothing and changes nothing.

Which folders count as missing (`ProbeWorkingFolder`, one `GetFileAttributesW` per start):
- **Missing:** not found, path not found, an invalid name.
- **Not a folder:** a file now has the folder's name.
- **Unreachable:** a drive with no medium, a share offline.
- **Present:** an access refusal and any other error. The gate never blocks a start it cannot judge.

## 3. The seams

**PowerShell 7 comes first** (POWERSHELL7.md §2). `_FolderGatePasses` asks `_PowerShellGatePasses` before it looks at the folder:
without PowerShell 7 no session starts, whatever its folder. A start held there runs this gate again once PowerShell is there, and
the reopened window's focused tab, the restore wake, Activate All and the bot's `_folderMissingNote` judge in the same order.

- `TabManagement.cpp` `_OnTabSelectionChanged`: `_FolderGateHoldsTabSelection(tab, RemovedItems()[0])` runs before
  `_HideManagerPage`. It uses the Shift+Click veto's own revert (`_revertingTabSelection`).
- `TerminalPage.AgentObserver.cpp`: `_ActivateDormantSession` (the gate), and `_ActivateAllDripStep`, which skips and then
  calls `_FolderGateFinishBulkSkips` at the drain.
- `TerminalPage.AgentWindowRecord.cpp`: the reopen's re-select (`_FolderGateRestoreFocusWaits`; `selSessionId` is cleared
  for the wake's barrier) and `_StepRestoreWakeQueue`.
- `TerminalPage.AgentSessionsPageActions.cpp`: `_ResumeSessionFromDisk`, `_ForkSessionFromDisk`.
- `TerminalPage.AgentSessions.cpp`:
  - `_SpawnClaudeSession`, `_SpawnCodexSession`, `_RestoreArchivedSession`.
  - `_RestartManagedSession`. A held restart returns TRUE (handled), so the pane never falls through to the upstream shell
    replay.
- `TerminalPage.cpp` `_restartPaneConnection`: the gate before `_AskBeforeRestartIfInterrupted`.
- `TerminalPage.AgentMessaging.cpp` `_RemoteSessionAction("start")`: the belt.

The gate asks on the NEXT tick (`Dispatcher().RunAsync`), never from inside the caller's event handler. A second start of
the same session while its dialog is up asks nothing more (`g_folderGateAsking`). The gate's state is TU-local (every window
shares the one UI thread), because a `TerminalPage` data member would need a purged build.

## 4. Choose the folder…: the move

1. **The picker** opens at the missing folder's nearest existing parent (`NearestExistingFolder`), through
   `DialogEcho::ShowFileDialog`.
2. **Refused while a live claude runs the conversation** (`FindLiveClaudeOnConversation`, OBSERVER.md §22). A file that
   claude appends to must not move under it.
3. **The plan, on a worker** (`PlanSessionFolderMove`). It finds the transcript in every project folder, the `<id>\`
   sidecar folder, the target project (`<projects>\ClaudeProjectFolderName(new folder)`), and the memory's verdict. It
   changes nothing. It refuses when:
   - the conversation is filed in two project folders;
   - the target already holds this id's transcript or folder;
   - the new folder does not exist, or is the session's own folder;
   - a sidecar holds a link.
4. **The confirmation** says exactly what moves, where to, the memory's verdict, and that only this session moves.
5. **The move, on a worker, as one transaction** (`MoveSessionFolder`; every start of the session is held meanwhile,
   `g_folderGateMoving`):
   1. The backup folder `<profile>\backups\<yyyy-MM-dd HH-mm-ss> folder move <id8>\`, with a README "IN PROGRESS".
   2. The originals are COPIED into it. Each copy is verified by SHA-256 (CNG, streamed in 1 MiB blocks).
   3. Copies go into the new project folder under temporary names (`.<id>.jsonl.am-move-…`, `.<id>.am-move-…`), verified the
      same way. Neither Claude Code nor Agentmaster's lookup (`<id>.jsonl` exactly) can take a half-made copy for the
      session.
   4. The memory is copied beside its place (`.memory.am-copy-…`), every file verified.
   5. The original transcript is hashed again. If it changed, nothing moves.
   6–8. The copies are renamed into place, never over a file. An EMPTY memory folder there gives way first.
   9. **THE POINT OF NO RETURN:** the original transcript is removed. Until then the originals were never touched.
   10. The original's sidecar folder is removed. This is best effort: whatever stays is reported as a leftover (its copies
       are in the backup and in the new place).
   11. The README says DONE. It holds the digest, every path, the session's record before the move, and how to undo it by
       hand.

   **A failure at steps 1–9 removes every copy the move made**, newest first, and puts back an empty memory folder it took
   away. The files are then exactly as they were. The harness proves this for every step, and a negative control (the same
   tests against a copy with the rollback switched off) fails at steps 2–9. The README never starts with the version
   snapshots' marker, so their prune (`StateBackups.h`) never removes this folder.
6. **The record** (`_FolderGateApplyMove`):
   - `workingDir` becomes the new folder. `inferredWorkingDir` is re-rooted when it lay under the old folder.
   - `PersistFleetNow` commits it at once.
   - The folder's tab color and its per-folder environment are copied to the new folder when the new folder has none.
   - A dormant tab hosted here gets a new never-started connection built for the new folder (`_FolderGateRearmDormantTab`).
     This is the park's connection recipe and its donor-pane swap, WITHOUT the park's record normalization: only `tabToken`
     changes, and the injector, the badge and the started-tracking follow the new control. The tab is then repainted.
7. **The start runs again** (`proceed(newFolder)`), and the gate passes: the folder is there now.

A Codex session moves nothing on disk (its rollouts are filed by date, not by folder): only its record changes.

**Claude Code's names** (2.1.322, read in its binary):
- **The project folder** is `V0`. Every UTF-16 code unit that is not an ASCII letter or digit becomes `-`. A name longer
  than 200 units is cut to 200, then `-` and the base-36 of `abs(h)` are added, where `h = (h << 5) - h + unit` over the
  WHOLE path, as a 32-bit int.
- **The project memory** is `<config>\projects\<V0 of the canonical git root>\memory` (`resolveEntry`/`defaultKey`). The
  canonical git root is the main worktree of a linked worktree, else the git top level, else the folder itself.
- **The old folder is gone,** so its git root cannot be read: its memory is looked for under the folder's own name.

## 5. Logs

- `hooks.log`'s `[folder-gate]` lines: a held start ("… held: <folder> doesn't exist any more … - asking"), an automatic
  skip, a refusal, the move with every step and its backup, the record's change, and a dormant tab's rebuild.
- `[nav] folder-gate ask | choose | start-anyway | cancel | choose-cancel | move-cancel | move-begin | move-done`.
- The bot logs `[msg] <sid8> not started (<where>): its folder is missing` and `[nav] remote telegram start … -> held`.

## 6. Limits

- A RUNNING session whose folder vanished under it is not moved: the move refuses while a claude runs the conversation.
  Deactivate it first, then start it.
- A session started in a SUBFOLDER of a repository keeps the repository root's memory key in Claude Code. The missing old
  folder's root is unknown, so its memory is looked for under the folder's own name only.
- The inferred working folder is re-derived from the transcript's tool paths, which still name the old folder. In the
  "inferred" tab-color mode the color and grouping can follow the old folder until new work dominates.
- An Activate All of tabs in several windows shows one notice per window.
- The move shows no progress while it runs: about 2.5 s for httpasm's 516 MB on the Q: NVMe (§7), more on a slower drive.
  Meanwhile the session's starts are held (a click on its tab logs "held: its move … runs now").

## 7. Verified on this PC's real data (2026-12-05, before any build)

Every real file was only read. The moves ran on byte copies in isolated scratch worlds on Q:, and the real `claude.exe`
(2.1.322) ran only against scratch `CLAUDE_CONFIG_DIR`s with a scripted fake API. The driver `fgverify.exe` linked the real
`SessionFolderMove.cpp`; the scripts are `fg_*.py` (the session's scratchpad).

- **Claude Code's project names:** `ClaudeProjectFolderName` gives exactly the folder Claude Code filed each of the 4,986
  real transcripts in. Six sessions entered a Claude worktree right after starting: each is filed under its worktree's
  name, which the rule also gives.
- **Its memory key:** all 71 real `memory` folders that can still be judged are named by the canonical git root of their
  sessions' folders. None of the 16 sessions started in a repo subfolder or a worktree has a `memory` under its own name.
  The reserved names found in real project folders: `memory` (115) and `.session-aliases` (26). The latter is per project
  folder, so the move leaves it in place.
- **What the gate holds in production today** (a byte copy of `sessions.db`):
  - 48 of 2,418 sessions have a missing folder;
  - **31 are open tabs**, all in one window: 29 of KvNode (now `K:\source\AsmFoundation\KvAsm`, spelled `KvNode` and
    `kvnode`), one of AsmSdk, one of a removed worktree.
  - Their plans, read-only against the real projects folder: 42 would move (1.21 GB), 6 have no transcript (only the
    record changes), and none is refused. For KvAsm the memory is not copied: it already has 47 memory files.
  - No real session is filed in two project folders (0 of 5,245).
- **httpasm's move, in a copy:** the plan names the real target project, 516,451,984 bytes and 37 tool results. A failure
  injected at step 9 put all 158 files back byte for byte. The move took 2.5 s, the result was byte-identical to the real
  original, and only that session moved.
- **The real Claude Code on the moved session:** `--resume` in the new folder sent the whole conversation since its last
  compaction (585 messages, 2.0 MB), with its last real reply and the COPIED memory. It noted "Primary working directory:
  … (was K:\source\KvNode)", appended the turn to the MOVED file, and created nothing under the old project.
- **Claude Code's own `/resume` in the new folder** lists the moved httpasm ("Running takes lots of time, … · 492.5MB").
  A session left in the old project is not listed ("No conversations found in this project").
- **Claude Code behaviors seen on the way:**
  - The picker hides sessions whose latest turn ran in print mode (`-p`). Agentmaster's resumes are interactive, so this
    does not concern them.
  - Any start in a folder creates an EMPTY `memory` folder in that folder's project. This is why the plan counts an empty
    memory folder as none.
  - A resume from another folder in `-p` mode writes no `.session-aliases`.
- **No harm:** after the whole run the 158 real files it read were byte-identical, no project folder for a scratch path
  appeared, and the real `~/.claude.json` never named the scratch worlds. The worlds (4.2 GB of copies) were deleted.
