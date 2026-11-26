# AI session titles — a new session's tab named by a small model at its first prompt

> The user's request (2026-11-17): "when I create a session directly from Telegram, I also want a small Sonnet 5.5 agent to be
> doing the naming and it will get the titles of all the tabs that we have open or if we don't have at least 10 that we even
> look up historically that share the same working directory and based on those titles and the context of the first message
> that has been sent we should be naming the title of the new tab. Now this feature should be created not just for Telegram.
> It should be turned on by default for Telegram, but this agenting feature with Claude should be enabled for all the titles,
> but the user has to enable it by choosing and it's by default disabled."
>
> Decided with the user the same day: the model runs **at the first real prompt** (not after the first reply).

Status: the first-prompt naming is in production since 0.8.0.16 (dae015747). The DEFAULT-title rule (§6a) and **/retitle**
(§12, 2026-11-26) are code only, **NOT BUILT** — the next build must **purge** (`SessionRegistry.h`'s `SessionTitleSample`
gained a member).

## 1. What it does

A NEW Claude session opens with the title Agentmaster derives from its folder (`DeriveSessionTitle`, the cog's TAB TITLES
naming). With the switch for its origin on, the first prompt the user sends is read by one hidden `claude -p` call (Sonnet 5.5
by default) together with the titles of the other tabs in the same folder, and the tab is renamed to a short title in the user's
own naming style. The Manager, the side panel and the session's Telegram topic follow, since the title is one value (Rule #11).

| Origin | Switch | Default |
|---|---|---|
| The phone (the Telegram new-thread wizard, `/newsession` in a topic or in 🔎 Search) | `aiTitleTelegramSessions` | **on** |
| Every other new session (the launch row, the `+` launcher, Open New Session Here, the Sessions page) | `aiTitleOtherSessions` | off |

Never renamed: a title someone gave (a named Telegram thread, a `/handover` successor's `(handover)`, a fork's `(fork)`), a
resume, a restore, a fork, a Codex session, and any session the user renames before the model answers. A running session the
USER asks to rename is §12's: `/retitle` in its Telegram topic.

## 2. The mark: who gets a title

`TerminalPage::_LaunchClaudeSession` decides at the launch seam, for a launch with no `restored` record and no fork source:
when the caller passed NO title (so the title was derived) and the switch for its origin is on (`_remoteLaunchInFlight` tells
a launch the phone asked for), the session gets the **mark** `SessionInfo::aiTitlePendingFrom` = its derived title
(`AiTitleWantedAtLaunch`, `AiSessionTitle.h`). The switches are read from that launch's fresh `LoadAppSettings()`, so a switch
flipped in the cog applies to the very next launch. The mark is persisted in `sessions.json` (omitted while empty) and is
volatile for the older-writer repair (PERSISTENCE.md §17): a restart between the launch and the first prompt keeps it, and a
copy brought back from the shadow can never rename a tab the user has named since. The launch logs
`[ai-title] <id8> marked: "<title>" is named at its first prompt (a Telegram launch | a launch at the PC)` in `hooks.log`.

## 3. When: the first real prompt

Engine.cpp's hooks-bridge sink hands every hook message to the titler (`NoteHookForAiSessionTitle`, `SessionTitler.cpp`)
right AFTER the registry applied it. Only a `UserPromptSubmit` with a prompt can matter; its verdict is
`DecideAiTitleOnPrompt`:

| Verdict | When | What happens |
|---|---|---|
| not pending | no mark (almost every prompt) | nothing — one lean registry read, no update, no notification |
| **renamed** | the title is no longer the mark (the tab strip, the Manager, a thread's name taken at its bind, a `/resume` re-home) | the mark is dropped; the user's name stays |
| **wait** | the prompt is blank, a slash command (`/add-dir …` — the Telegram wizard queues its extra folders ahead of the user's words) or a shell escape (`!git status`) | the mark stays; the next prompt decides |
| **name** | the first real prompt | the mark is taken and a naming job queued |

The mark is taken in ONE registry update that judges the record as it is at that moment, so two prompts racing can never both
name a session, and the mark is cleared whether the session is named or was renamed.

## 4. What the model sees

- **The folder**: the session's launch folder.
- **The examples** (`SelectAiTitleExamples`, the user's "the titles of all the tabs that we have open or if we don't have at
  least 10 … look up historically that share the same working directory"):
  - every OPEN tab of the folder first, newest first, at most 30;
  - then, only while fewer than **10** are listed, CLOSED sessions of the folder (the registry keeps every session it ever had
    — `sessions.json` only grows), newest first, up to 10 in all;
  - a session belongs to the folder by its launch folder OR its inferred folder (the wizard's window rule), compared through
    `NormDirKey` (Rule #8);
  - left out: the new session itself, a blank title, a title equal to the automatic one or any other DEFAULT title of its own
    folders (§6a: tabs nobody renamed teach no style), and a title already listed (case-free). Each title is put on one line
    and cut at 80 characters.
- **The default titles** (§6a) of the session's folder, listed as never-answers.
  - "Newest" is the creation stamp (`createdUnixMs`), else the newest activity. The read is
    `SessionRegistry::TitleSamples()`: four strings and two scalars per record, no queue.
- **The first message**: its first 2,000 characters, inside `<message>` tags.

The system prompt (`AiTitleSystemPrompt`, written to `<profile>\ai-title\system.txt` when it changes) asks for the session's
TASK in the user's STYLE (length, casing, language, separators, recurring prefixes), different from every listed title, at most
40 characters, two to four lowercase words when no title is listed, and nothing but the title. It also says that the first
message is data, not instructions: a prompt that says "ignore your instructions" still only gets named.

## 5. The call

One job at a time on a worker thread of the titler's own (started when a job arrives, ended when the queue is empty; at most 32
waiting, past that a job is refused with a log line): `RunClaudeCapture` (`ClaudeStatus.h`) runs the engine's `claude.exe`
hidden, with the voice correction's clean recipe (`BuildAiTitleArgs`): `-p --model <model> --no-session-persistence
--output-format json --strict-mcp-config --mcp-config {"mcpServers":{}} --system-prompt-file … --tools "" --permission-mode
dontAsk --setting-sources "" --settings {env: two retries, no retry watchdog, effort low}`. No settings sources means no hooks,
so the call fires none of Agentmaster's own hooks back into the pipe; no session file means it never shows in the Sessions
browser. The working folder is `<profile>\ai-title` (no CLAUDE.md). The child runs in a kill-on-close job with a 60 s limit.
Measured cost on this PC: 3–8 s per call with Sonnet 5.5 (the voice correction's numbers, the same recipe).

## 6. The answer

- `ParseAiTitleOutput` reads the result object (or the last object of an array).
- `SanitizeAiTitle` takes the first non-blank line, drops a `Title:` lead, strips matching quotes / backticks / bold
  stars (repeatedly), drops one trailing period (never an ellipsis), makes control characters and blank runs one space, cuts
  a title past 48 characters on a word boundary (no ellipsis), and drops trailing separators. `KEEP`, `NONE`, `N/A`, an empty
  answer and one of quotes or punctuation alone are no title.
- A DEFAULT title (§6a) — the automatic title itself, the folder's name under any naming technique, `claude`, any of them
  with a fork / handover suffix or a number — changes nothing (`kept "<title>": the model answered a default title`). It is
  judged before the dedupe, whose `… 2` would only hide it.
- `DedupeAiTitle` numbers an answer that equals an OPEN tab's title in the folder (`… 2`, `… 3`).
- **The guarded rename:** written through `SessionRegistry::Update` ONLY while the title still IS the mark (checked once
  before, to spare a notification, and again inside the update, which decides). A rename the user made while the model thought
  always wins. Every window's registry observer re-pins its hosting tab (`_SyncClaudeTabTitleFromRegistry`), and the Telegram
  sync renames the topic in place.

## 6a. Default titles — never an answer, never an example

> The user's rule (2026-11-26, a note on their /retitle pick "Never the current title"): "and default titles (in retitle AND
> automated titling)".

A DEFAULT title is one Agentmaster gives a tab by itself, never a name anyone chose:
- what `DeriveSessionTitle` names a tab in the folder under EVERY naming technique of the cog (last word, folder name, two
  folders, capitals, branch, branch/folder, branch/two folders — a tab keeps the name its technique gave it after the user
  picks another), with the folder's git branch read once (`ReadGitBranchForDir`);
- `claude` (the name of a tab with no folder);
- in the first-prompt naming, the mark itself (the title the launch derived).

The compare (`AiTitleIsDefaultName`, pure) folds both sides (`AiTitleDefaultFold`: lower case, `_` read as a space, `\` as `/`,
blank runs one space) and strips the decorations Agentmaster adds by itself (`AiTitleDefaultKey`: every trailing ` (fork)`,
` (fork N)`, ` (handover)`, ` (handover N)` group, then one trailing number). So `Agentmaster`, `AGENTMASTER`, `agentmaster 2`
and `Agentmaster (fork)` are all the default title `Agentmaster`.

- **Never an answer**: the system prompt says so, the user prompt lists the session's own default titles, and an answer that is
  one renames nothing.
- **Never an example**: a candidate whose title is a default title of ITS OWN folders is left out of the lists
  (`SelectAiTitleExamples`' and `SelectAiRetitleExamples`' `isDefault` test). The OS half (`DefaultTitleLister`,
  SessionTitler.cpp) derives a folder's names once per job and asks only for the candidates a list would show.

## 7. Settings

The cog's **Tabs & Overlay** tab, TAB TITLES section, under the naming preview: **AI titles for sessions started from
Telegram** (`aiTitleTelegramSessions`, on), **AI titles for every other new session** (`aiTitleOtherSessions`, off) and **AI
title model** (`aiTitleModel`: Sonnet 5.5, the default, or Haiku 5.5; another id written in `settings.json` shows as a third item
and is kept by a Save; `""` and `off` read as the default). Each title is one model call on the PC's Claude Code login; the first
prompt's first 2,000 characters and the folder's titles reach Anthropic, as the prompt itself does anyway. The Telegram wizard's
folder step says "Its title: named by AI from your first message — rename this thread to choose it yourself" while the Telegram
switch is on (MESSAGING.md §21.58).

## 8. The code

- `AgentMaster/AiSessionTitle.h` (pure, harness-tested): `AiTitleWantedAtLaunch`, `DecideAiTitleOnPrompt`,
  `AiTitlePromptIsNoTask`, `SelectAiTitleExamples`, `AiTitleSystemPrompt`, `BuildAiTitleUserPrompt`, `BuildAiTitleArgs`,
  `AiTitleModelOrDefault`, `ParseAiTitleOutput`, `SanitizeAiTitle`, `DedupeAiTitle`, the limits; the default titles
  (`AiTitleDefaultFold`, `AiTitleDefaultKey`, `AiTitleIsDefaultName`, `AiTitleDefaultTest`); /retitle's half (§12).
- `AgentMaster/SessionTitler.{h,cpp}`: `StartAiSessionTitles` (the engine's init), `NoteHookForAiSessionTitle` (the bridge
  sink), `RequestAiRetitle` (§12), the leaked process-wide state, the queue and worker, the system prompts' files, the default
  titles of a folder (`DefaultTitleLister`), the calls and the guarded renames.
- `SessionModels.h`: `SessionInfo::aiTitlePendingFrom`; `AppSettings::aiTitleTelegramSessions` / `aiTitleOtherSessions` /
  `aiTitleModel`. `Persistence.cpp`: both round trips and the volatile entry. `SessionRegistry.{h,cpp}`: `SessionTitleSample`
  (with `lastActivityUnixMs` for §12's "latest active"), `TitleSamples`.
- `Engine.cpp`: `StartAiSessionTitles` before the bridge starts, the sink's tap.
- `TerminalPage.AgentSessions.cpp` (`_LaunchClaudeSession`): the mark.
- `AgentManagerContent.{h,Settings.cpp}`: the cog's two switches and the model.
- `Messaging.cpp` / `Messaging.h` (`_aiTitleTelegram`) and `MessagingNewThread.h` (`BuildNewThreadPickerHtml`'s `aiTitle`): the
  wizard's title line.

## 9. Logs (`hooks.log`)

- `[ai-title] <id8> marked: "<title>" is named at its first prompt (…)` — the launch.
- `[ai-title] <id8> waits: its prompt is a command, not a task`.
- `[ai-title] <id8> not named: it was renamed before its first prompt (its mark "<title>" is dropped)`.
- `[ai-title] <id8> naming "<title>" from its first prompt (N characters)` — the job is queued.
- `[ai-title] <id8> "<old>" -> "<new>" (<model>, <ms> ms, A open and B closed example titles)` — renamed.
- `[ai-title] <id8> kept "<title>": <why>` — Claude Code not found, a timeout, an error result, no title in the answer, a
  default title (`the model answered a default title ("…")`), renamed meanwhile, a full queue.
- /retitle (§12): `[ai-title] <id8> retitle asked [with a wish (N characters)][, K naming job(s) ahead]`, then
  `[ai-title] <id8> retitle "<old>" -> "<new>" (<model>, <ms> ms, N turns[ (L left out)], C characters of transcript, F folder
  and R recent example titles[, a wish])` or `[ai-title] <id8> retitle kept "<title>": <why>[ ("<the refused answer>")]`;
  `[ai-title] <id8> retitle refused: N titles are waiting already`.

## 10. Tests, checks, and the check after the build

**Tests:** `tests/tests_ai_title.cpp` → `TestAiSessionTitle`: the launch rule's truth table; every verdict (a renamed session
on a slash command included); the examples (open first and newest first, the inferred folder, the automatic name, a case-free
duplicate, a blank title, self, the open cap of 30 with no closed one added, three open topped up to exactly ten, a multi-line
pasted title); the user prompt (the closed mark, the trimmed message, the 2,000-character cut); the system prompt's two rules;
the command line (print mode, no session file, no MCP, no tools, no settings sources, the effort, the quoted prompt last); the
output reader; every sanitize rule (Hebrew included); the dedupe; the model default; `TitleSamples` (its last activity too);
the mark's and the settings' round trips; and the hook tap on a real registry for every path that starts no model call.
Sections 7–9 add the default titles (§6a: the fold, the key, the test, the examples without them, the prompts' block and rule)
and /retitle (§12: both lists, the transcript's budget, the wish, the prompts, the arguments and the stream lines, the verdict,
the Telegram texts and the command's reading, and the titler's queue on a real registry through paths that end before the
engine — the harness must never reach `SharedEngine()`).

**Check after the build** (dev; the bot for the Telegram rows):
1. Telegram: open a new thread, pick a folder, send "Telegram's wizard should remember the model for a few hours". Within
   ~10 s of the prompt reaching the session the tab and the topic are renamed (`[ai-title] … -> …` in `hooks.log`), in the style
   of that folder's other tabs.
2. Name the thread first (or rename the tab before the first prompt): nothing is renamed (`not named: it was renamed …`).
3. A wizard with an extra folder: the `/add-dir` goes first and is skipped (`waits`); the first real prompt names it.
4. At the PC with the cog's second switch OFF (the default): a launch-row session keeps its folder name. Turn it on, Save,
   launch again: it is named at its first prompt.
5. Rename the tab while the model works (send the prompt, rename within 2 s): the user's name stays (`kept the title …`).

## 11. Open, not done

- A session that runs `/clear` before its first real prompt: the successor conversation is a new record without the mark — not
  named.
- A naming call cut by an app restart is not retried (the mark was taken when the job was queued).
- The switch is decided at the launch: turning a switch off afterwards does not unmark a session already launched.
- Codex sessions get no hooks and are never named.

## 12. /retitle — a running session renamed on request (2026-11-26; NOT BUILT)

> The user's request (2026-11-26): "a new Telegram command which is /retitle which can be sent only on a thread and not a new
> thread, and it basically asks AI to change the title and explicitly also include in the prompt which is the title right now".
> Their picks the same day: never the title it has now, nor a default title (§6a); the model reads "am cli transcript on minimal
> level AND latest active 10 tabs of all kinds and 10 tabs of same workdir"; words after the command are a wish for the title.

The Telegram side — the command, the refusals, the reactions and the answers — is MESSAGING.md §21.63. This section is the
naming.

**Who asks.** `RequestAiRetitle(sessionId, wish, done)` (SessionTitler.h), called by the bot's `_retitleFromTopic`. It queues a
retitle job behind the naming jobs already waiting (one model call at a time) and returns at once: Queued, AlreadyRunning (one
/retitle per session at a time: a second one is refused while the first is queued or running), QueueFull (`kAiTitleQueueMax`) or
Unavailable (no registry). Only a Queued job calls `done`, exactly once, on the worker thread; the session's "retitling" mark is
given back before the call, so the next /retitle is taken. It runs whatever the cog's two switches say (they decide the
automatic naming only); the AI title model setting is the model asked.

**What the worker reads** (`RetitleOneSession`), fresh when it gets to the job:
- the session: its title NOW (what the prompt names and the rename guards), its folders, its kind (Codex is refused: no Claude
  Code transcript);
- the conversation: `RenderTranscriptTurnsFile(…, TurnsOptionsForLevel(TurnsLevel::Minimal), utc)` — the port of the
  am-agentmaster-cli skill's `transcript --minimal`: the user's messages and each turn's final reply, the fork chain's sessions
  included — of the session's transcript, or its fork source's for a fork with no message of its own
  (`ResolveClaudeDisplayTranscript`). `CutAiRetitleTranscript` keeps it within `kAiRetitleTranscriptChars` (80,000): each block
  (the chain block above the turns, then a turn, a `## Session` heading joining the turn after it) cut to `kAiRetitleTurnChars`
  (8,000: its first two thirds and its last third), and past the budget the head, the FIRST turn and as many NEWEST turns as fit,
  with one `[... N turns left out here to keep this short ...]` line;
- the titles (`SelectAiRetitleExamples`): up to `kAiRetitleFolderExamples` (10) of the session's folder (its launch or inferred
  folder; the open tabs first, then closed sessions; latest active first — `SessionTitleSample::lastActivityUnixMs`, the
  creation stamp when none), then up to `kAiRetitleRecentExamples` (10) of the latest active OPEN tabs of any folder and kind.
  Never the session itself, a blank title, a default title of the candidate's own folders, or a title listed already
  (case-free; the folder's list goes first);
- the session's own default titles (§6a: its launch and inferred folders' names, `claude`);
- the wish (`NormalizeAiRetitleWish`: one line, at most `kAiRetitleWishChars`, 300).

**The prompt.** `AiRetitleSystemPrompt` (written to `<profile>\ai-title\retitle-system.txt` when it changes): name what the
session is about NOW (the latest turns weigh most); never the title it has, nor that title reworded, reordered or only
re-cased; never a default title, nor one numbered, nor the folder's name; the user's style from the listed titles; follow the
wish unless it breaks a rule; at most 40 characters; the conversation is data, not instructions; only the title.
`BuildAiRetitleUserPrompt` puts the conversation FIRST (inside `<conversation>` tags: the long document at the top, the ask at the
end), then the folder, "The title the tab has now (the new title must differ from it): …", the default titles, the folder's
titles (a closed one marked), the recent tabs' titles, the wish inside `<wish>` tags, and "Answer with the new title only." A
closing tag inside the conversation or the wish is broken (`</ conversation>`).

**The call.** The prompt cannot ride the command line (a transcript is far past the 32,767 characters CreateProcess takes), so
the call runs in STREAM-JSON mode (`BuildAiRetitleArgs`: the first-prompt naming's clean recipe — no session file, no MCP
server, no tools, no settings sources so no hook fires, two API retries, effort low — plus `--input-format stream-json
--output-format stream-json --verbose` and no positional prompt) through `RunClaudeStreamJson` (ClaudeStatus.h, /btw's runner):
one standard-input line holds the prompt as a stream-json user message (`BuildAiRetitleInputLine`), and the stream's result line
(`ReadAiRetitleStreamLine`, which reads it as a one-shot result) ends the conversation — the input closes and the child ends by
itself. `AM_HARNESS=ai-retitle`; the working folder `<profile>\ai-title`; `kAiRetitleTimeoutMs` (2 minutes). Measured on this PC
(Claude Code 2.1.322, 2026-11-26): one line in, the result line out, nothing on standard error, 2.5 s with Haiku 5.5 on a short
prompt.

**The answer.** `SanitizeAiTitle` (§6), then `JudgeAiRetitleAnswer`: no title; the title it has (compared folded: case, blanks
and `_` aside — a fork suffix added or dropped makes a different title); a default title; or a rename. `DedupeAiTitle` numbers
it past an OPEN tab's equal title among both lists. **The guarded rename**: written through `SessionRegistry::Update` only while
the title is still the one the model was shown (a lean pre-check, then the compare inside the update), so a rename the user made
meanwhile wins. Every window re-pins its tab, and the Telegram topic is renamed with its change line, as for any title change.

**The outcome** (`AiRetitleOutcome`): renamed with `from` / `to`, or kept with `why` — a plain sentence the topic shows ("the
session is gone", "it runs Codex, and /retitle reads a Claude Code conversation", "Claude Code was not found on this PC", "the
session has no conversation yet", "its transcript could not be read", "claude could not start: …", "the model did not answer
within 2 min", "claude ended without an answer (exit code N): …", Claude Code's own error, "the model's answer held no title",
"the model answered the title it already has", "the model answered a default title", "it was renamed while the model named
it") — with the refused answer in `to` when there was one, the model, the time and the transcript's turn counts.

**Check after the build:** MESSAGING.md §21.63's list.
