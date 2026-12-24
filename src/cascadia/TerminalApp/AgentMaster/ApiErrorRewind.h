// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the API-ERROR REWIND (HOOKS.md "API-error turns"): a session whose turn died on an API
// error is resumed so that Claude Code CONTINUES that turn by itself, exactly as it continues a turn that
// was merely cut off (HOOKS.md "Cut-off turns").
//
// THE INCIDENT (2026-10-17, release 0.6.8.21, session 0391efeb "char plan"). A connection drop ended a
// 40-minute turn with "API Error: Connection lost mid-response. The response above may be incomplete."
// "Restart session" resumed the conversation and the new claude just sat there; a fork did the same.
//
// WHY (read off Claude Code 2.1.291's own resume code, then reproduced live): on --resume Claude Code
// classifies the tail of the active branch. It already SKIPS an API-error row (isApiErrorMessage — every
// kind except a refusal, a DLP denial and a safety-monitor block) and, when a tool result or a prompt is
// below it, appends its own meta "Continue from where you left off." and — with
// CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1 in the user's settings — sends it. A drop AFTER output started
// (the error row's truncatedAfterOutput) leaves the half-streamed response's rows (thinking, text, …)
// ABOVE the error; the classifier stops at that assistant row and calls the turn complete. So an error
// before any output resumes on its own, and an error mid-response never does.
//
// THE FIX: append ONE line,
//     {"type":"last-prompt","lastPrompt":…,"leafUuid":"<the user row below the failed response>","explicit":true,"sessionId":…}
// — the very line Claude Code's own rewind (double-Esc) writes, minus its "rewound" flag (that flag
// would make the next resume refuse to continue). The loader takes that row as the active leaf; the
// half-response and the error stay in the file on a dead branch (NOTHING is deleted or rewritten); the
// classifier sees a tool result / a prompt as the tail; the resumed claude continues the turn. Verified
// on a throwaway session: without the line no continue, with it "Continue from where you left off." and
// the reply (the experiment is in this change's commit message).
//
// ⚠ TIMING — append only while NO claude.exe runs the conversation. A claude that ran the failed turn
// remembers the error branch as its leaf and RE-STAMPS it at exit (process.on("exit") ->
// reAppendSessionMetadata writes a non-explicit last-prompt naming its own leaf). Measured: a line
// appended while that claude was alive was overridden by the line its exit wrote. RewindApiErrorTail
// therefore refuses while any live claude's heartbeat names the conversation, and the seams that END a
// running claude first (Restart, Deactivate) wait for its exit with ProcessExitWait.
//
// Pure planner (PlanApiErrorRewind) + one file-level apply (RewindApiErrorTail) + the holder wait. Plain
// C++ + Win32, no WinRT: compiled into TerminalAppLib and the standalone m5 harness (TestApiErrorRewind).
//
// THE SECOND REWIND — a turn the USER interrupted (HOOKS.md "Interrupted turns", 2026-10-22; the user's request:
// "When restarting a session and user has interrupted the session, ask user if he/she would like to uninterrupt
// (we edit the session transcripts on disk before restart)"). Esc mid-turn makes Claude Code write an interrupt
// row ("[Request interrupted by user]", or "... for tool use" during a tool call) under the cut-off reply, and
// its resume classifier counts such a row as a FINISHED turn (2.1.291's _Mt: only an interruptedByShutdown row
// is continued). The same one line, aimed at the user row below the interrupted reply, makes the resumed claude
// continue — measured live against the e2e mock (tools/e2e-spike) with the real 2.1.291: an interrupt during a
// reply resent the prompt, one during the second tool call continued from the first tool's result, and an
// interrupted fork continued after its own "Continue from where you left off." row was stepped over. It is
// never automatic: the Restart seam asks (InterruptedTurns.h, RestartTurnChoice). Same TIMING rule: append only
// once the old claude has exited.
//
// THE CLASSIFIER — would a resume (a fork) continue the turn by itself? (ClassifyResumeContinuation, a mirror of
// 2.1.291's bfo over the active branch's tail.) The Fork seams ask "fork interrupted or uninterrupted?" only when
// it says yes (or the source runs right now) and Claude Code's CLAUDE_CODE_RESUME_INTERRUPTED_TURN is on where
// the fork runs (ResolveClaudeAutoContinue) — AssessForkContinuation. The Restart seams ask the same question for
// the restart ("restart interrupted or uninterrupted?", 2026-11-06) on the conversation the restart resumes —
// AssessRestartContinuation.
//
// THE ASIDES — what the user does BESIDE the conversation after a stop (2026-12-15, the user's report on session 5e141ead:
// an Esc, then "/login" -> "Login interrupted", and four Restarts that asked nothing: "it was supposed to be able to remove
// login as-well to be able to clear interrupte as login is a non-agent command but a UI command that doesn't touch the
// agent. We need that and others fixed"). Claude Code 2.1.2xx-2.1.322 writes a local slash command as USER rows (a
// <local-command-caveat> meta row, the <command-name> echo, its <local-command-stdout>/-stderr output), a `!` shell line
// as <bash-input> / <bash-stdout> rows, and a resume's "Background shell command didn't finish …" as a transcript-only
// task notification (queueTranscriptOnly). None of them is a request to the model, yet each made both planners read
// "the branch ends elsewhere" / "the conversation went on", so the interrupt could not be taken back and an API error
// followed by /login could not either (the automatic restart's gate refused too). Both planners now step over these
// asides from the active leaf down to the stop (IsAsideRow, ApiErrorRewind.cpp), and over the ones typed INSIDE the
// stopped turn on the way up to the target; the take-back moves them onto the dead branch with the stop, and the questions
// NAME what the user ran (the user's pick of 2026-12-15 for `!` lines: "Drop it, named"). Never stepped over: a command
// that ends or moves the conversation (/clear, /compact, /resume, /rewind, /branch, /fork, /bg), a prompt command (an
// echo whose meta expansion is a prompt for the model: a skill, a custom command, /init), a task notification that starts
// a turn, a typed prompt, a reply. The older strata's system/local_command rows were bookkeeping all along. The corpus
// census behind the rule (1,137 transcripts with a stop: its method and numbers) is in this change's commit message and in
// HOOKS.md "Interrupted turns" -> "The asides". The resume CLASSIFIER keeps mirroring Claude Code, which continues nothing
// from a local command's tail, and since at least 2.1.322 does answer a `!` line's output (ShellOutputIsAnswered).
//
// THE BURIED TURN — a cut-off turn Claude Code no longer sees (HOOKS.md "Interrupted turns", situation D; 2026-12-24, the
// user's report "The resume here via restart session did not work", session 6c43a7ab). When a resume goes on with an
// unfinished turn, Claude Code writes its own meta row first ("Continue from where you left off."), and it writes a reply's
// rows only once a message of it has ENDED. A stop inside that first message (the PC going down, the app closing, a question
// still open: its row is written with the answer) therefore leaves the conversation ending at that meta row, and there every
// later resume waits: Claude Code reads it as a finished turn, and so did Agentmaster, whose Restart asked nothing and
// resumed nothing. Three tabs stood like that after four hard stops of one afternoon.
//   The rewinds' line alone does not help here. Claude Code's loader does not stop at the row such a line names: it puts rows
// back that hang beside the branch, and a DEAD-END row under a finished step (a meta user row, an attachment, a system row, with
// nothing but such rows below it, one under another) is one of them. The lost meta row returns to the end of the conversation,
// and the resume waits at it again (read in 2.1.322's bundle, measured on it and on 2.1.355 with a plain and an explicit marker).
//   What the loader leaves out is a dead-end row with TWO rows below it: it does not choose between them. So the take-back
// CLOSES the lost row with two notes hung under it (`system` / `informational` rows, the kind Claude Code writes for its own
// notices) and then writes the rewinds' line, naming the message the turn goes on from. The lost row and its notes are no longer
// part of the loaded conversation: the user does not see them, the model never gets them, and nothing is deleted or rewritten.
// ⚠ One note is not enough: with one the row comes back, note and all, and the resume waits (measured). Six of the ten lost rows
// in this PC's transcripts of 30 days hung directly from a finished step, where every weaker form of this failed.
//   The same line, with no row to close, frees a turn hidden under anything else nobody was asked about: a local command run while
// the turn was cut (two more tabs here had stood under a /reload-plugins for nine days), Claude Code's own "No response requested."
// placeholder, a thinking row whose response never came (the planner's list: PlanBuriedTurn). Two other ends work as well and were
// not taken. An imitated shutdown-interrupt pair would read as an interrupt to everything that looks for one (the Prompt Queue
// Runner's hold, the Telegram topic, the background-work wake), and a placeholder reply under the lost row as a reply; both would
// claim something Claude Code never wrote.
//   This is situation A made true again, not a new choice: with CLAUDE_CODE_RESUME_INTERRUPTED_TURN on, a cut-off turn goes on
// by itself, whether or not something lies on top of it. The seams that start a claude on such a conversation append the lines
// under the same TIMING rule as the rewinds, and the questions ask what they ask for any cut-off turn.
//   The two rewinds above end at a step too, so they ask the same two things about it (EndTakeBackAt, ApiErrorRewind.cpp). Would a
// lost row come back below it? It is closed in the same append. And does a resume go on from it at all? That is the classifier's
// answer, not the row's kind: a skill's text and the note under a picture Claude read are meta rows a turn does go on from (1 of 18
// API errors and 1 of 59 interrupts in this PC's transcripts of 30 days stood right under one).

#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "InterruptedTurns.h" // IsClaudeEnvTruthy (ResolveClaudeAutoContinue) + the restart / fork choices these planners serve

namespace Agentmaster
{
    // What PlanApiErrorRewind found at the tail of a transcript. Only Rewind leads to a write.
    enum class ApiErrorRewindVerdict
    {
        // The active branch does not end in an API error (the usual case: a finished turn, a running
        // one, an already-rewound one) — what the user ran beside the conversation after the error (a local
        // command, a `!` line) and a resume's transcript-only notice are stepped over first, so they never hide
        // the error. Nothing to do — and nothing logged by the seams.
        NotApplicable,
        // Append ApiErrorRewindPlan::markerLine: the active leaf moves to targetUuid.
        Rewind,
        // The active branch ends in a refusal, a DLP denial or a safety-monitor block. Never rewound:
        // resending would repeat a request Anthropic refused, and Claude Code itself counts these turns
        // as complete.
        RefusalError,
        // An API error ends the branch, but the rows above it are not "one cut-off response over a
        // user row" (two different responses with no user row between them, an error at the very root).
        // Left alone rather than guessed at.
        UnknownShape,
        // The walk up from the error left the bytes the caller read before it reached a user row (or the
        // active-leaf marker names a row older than the window). Re-plan with a larger window.
        NeedMoreHistory,
        // The file does not end with a newline: a writer is mid-line, or one died mid-line. Appending
        // would glue the marker onto that torn line, so nothing is appended.
        TornTail,
    };

    // The planner's verdict plus everything the seams log about it.
    struct ApiErrorRewindPlan
    {
        ApiErrorRewindVerdict verdict{ ApiErrorRewindVerdict::NotApplicable };
        // Rewind only: the UTF-8 JSON line to append, WITHOUT its trailing newline (the writer adds it). With closedRows > 0 the
        // notes that close those rows stand before it, one line each, so that one append writes them all.
        std::string markerLine;
        // Rewind only: the uuid of the user row the conversation is rewound to (the new active leaf).
        std::wstring targetUuid;
        // Rewind only: what that row is — "tool result" or "prompt" (Claude Code continues the turn / resends the prompt), "meta"
        // (it goes on from one that came with a step, a skill's text or a picture's note, and from no other), "compact summary" (it
        // will NOT continue by itself; the rewind still takes the error and the half-response off the active branch) or "local
        // command": the row a response ANSWERED, a `!` line's output as a rule (current builds answer it again; not the older form
        // under a caveat). The asides below such a response started it, so the walk stops there instead of stepping over them into
        // an older turn. Log text, and the questions' words; what a resume does there is `continues`.
        std::wstring targetKind;
        // Rewind only: a resume goes on from that row by itself, as the classifier reads a conversation that ends there. Everything
        // that promises a continuation stands on it (ApiErrorTakeBackContinues).
        bool continues{ false };
        // Rewind only: lost rows (Claude Code's own continuation row, an aside) that its loader would put back below that row, where
        // the resume would then wait. Two notes under each keep it away (the header's THE BURIED TURN). 0 as a rule.
        size_t closedRows{ 0 };
        // The error row's uuid, its text (first line, at most 160 characters), its `error` field
        // ("server_error", "rate_limit", "overloaded", … — empty when absent) and its timestamp.
        std::wstring errorUuid;
        std::wstring errorText;
        std::wstring errorKind;
        std::wstring errorTimestamp;
        // Rows of the cut-off response stepped over (its thinking / text / tool_use rows).
        size_t partialRows{ 0 };
        // "Continue from where you left off." rows stepped over (a resume that died again).
        size_t resumePromptRows{ 0 };
        // Transcript rows written after the error (its turn_duration, hook attachments of later resumes, the asides).
        size_t rowsAfterError{ 0 };
        // Rows BESIDE the conversation the walk stepped over (the header's THE ASIDES): a local command's caveat / echo /
        // output, a `!` line and its output, a resume's transcript-only notice — after the error (between it and the active
        // leaf) and inside the failed turn (between its user row and the response). The take-back moves every one of them
        // onto the dead branch with the error, so the continued turn never sees them. Log text.
        size_t asideRows{ 0 };
        // What the USER ran after the error, oldest first, one entry per command: "/login", "!git status" (a notice Claude
        // Code wrote itself is not listed — the user did not run it). The questions name them (DescribeAsidesForQuestion,
        // InterruptedTurns.h), because the take-back hides them from the continued turn — the user's pick of 2026-12-15.
        std::vector<std::wstring> asides;
        // Why a non-Rewind verdict was reached, for the log ("" for NotApplicable / Rewind).
        std::wstring reason;
    };

    // PURE (but for the uuids and the timestamp of the notes, when a row must be closed): plan the rewind from the LAST bytes of a
    // transcript.
    //   tailUtf8          — the bytes from some offset to the END of the file (UTF-8 JSON lines).
    //   windowIsWholeFile — true when tailUtf8 starts at byte 0. False: the first line may be partial and
    //                       is dropped, and a walk that leaves the window answers NeedMoreHistory instead
    //                       of UnknownShape.
    //   sessionId         — written into the marker's "sessionId"; empty takes the error row's own.
    // Returns the plan; never throws (a line that fails to parse is skipped, any internal exception
    // degrades to NotApplicable with the reason "planner failed").
    // The active leaf follows Claude Code's loader: the last last-prompt marker's leafUuid when that row
    // exists — replaced by the last transcript row when that row descends from it and the marker was not
    // an explicit one at the very end — else the last transcript row; then up through system /
    // attachment / progress rows AND the asides (a local command, a `!` line, a transcript-only notice — the
    // header's THE ASIDES) to the first other user / assistant row: the error must be that row. A walk that
    // leaves the window while it steps over asides asks for more history like any other.
    ApiErrorRewindPlan PlanApiErrorRewind(std::string_view tailUtf8, bool windowIsWholeFile, std::wstring_view sessionId) noexcept;

    // How a file-level rewind ended.
    enum class ApiErrorRewindOutcome
    {
        NotNeeded, // the plan was NotApplicable (or the transcript does not exist yet): nothing written
        Appended, // the marker line was appended
        Skipped, // a rewind was due or possible but not done: see detail (a live claude, a torn tail, …)
        Failed, // an I/O error: see detail (nothing, or at most nothing usable, was written)
    };

    // A file-level rewind's result.
    struct ApiErrorRewindResult
    {
        ApiErrorRewindOutcome outcome{ ApiErrorRewindOutcome::NotNeeded };
        ApiErrorRewindPlan plan;
        // Appended only: the file size before the append (the marker's byte offset).
        uint64_t appendedAtByte{ 0 };
        // Skipped / Failed: why, in one sentence. Empty otherwise.
        std::wstring detail;
    };

    // Plan + append, for one transcript file. Reads the last 256 KiB, then 2 MiB, then 16 MiB, then the whole
    // file (at most 256 MiB) while the planner asks for more history; refuses while a live claude's heartbeat
    // names `sessionId` (its exit re-stamp would undo the line — see the header comment); re-checks that
    // the size did not change between the read and the append; appends the marker plus "\n" with ONE
    // FILE_APPEND_DATA write, the way claude itself appends.
    //   transcriptPath — the conversation's .jsonl.
    //   sessionId      — the conversation's id (the holder check and the marker's sessionId).
    // Returns the outcome; never throws (every failure is a Failed / Skipped result with its detail).
    // ⚠ Blocking file I/O (normally one read of <= 256 KiB): fine on the UI thread for a single explicit
    // action, never inside a per-tab loop without a cheap pre-filter.
    ApiErrorRewindResult RewindApiErrorTail(const std::wstring& transcriptPath, std::wstring_view sessionId) noexcept;

    // RewindApiErrorTail for a session id: resolves the transcript (ResolveClaudeTranscriptPath). A
    // session with no transcript yet (never prompted) is NotNeeded.
    //   sessionId — the conversation to rewind.
    // Returns the outcome; never throws.
    ApiErrorRewindResult RewindApiErrorTailForSession(std::wstring_view sessionId) noexcept;

    // Only the planning half of RewindApiErrorTailForSession — no holder check, no write. The Restart
    // seam asks it BEFORE it ends the old claude, to know whether it must hold the new connection's
    // Start until the old one has exited.
    //   sessionId — the conversation to look at.
    // Returns the plan (NotApplicable when there is no transcript); never throws.
    ApiErrorRewindPlan PlanApiErrorRewindForSession(std::wstring_view sessionId) noexcept;

    // Would a resume continue the turn once this plan's line is appended? True only for a Rewind whose target is a row
    // Claude Code's resume continues from (ApiErrorRewindPlan::continues) — a tool result or a meta row that came with a step (it
    // carries on), a prompt (it sends it again); any other meta row or a compaction summary as the target takes the error off the
    // branch, but nothing continues by itself. The rule behind the "uninterrupted" offer of the restart and fork questions
    // (HOOKS.md "Interrupted turns", situation B) and behind the automatic restart's gate. Pure.
    //   plan — a plan of PlanApiErrorRewind / PlanApiErrorRewindForSession.
    // Returns true when the take-back would let the turn go on. Never throws.
    inline bool ApiErrorTakeBackContinues(const ApiErrorRewindPlan& plan) noexcept
    {
        return plan.verdict == ApiErrorRewindVerdict::Rewind && plan.continues;
    }

    // The FORK's take-back (HOOKS.md "Interrupted turns", situation B — the user's request of 2026-11-06: "I want
    // restart/fork to also be able to tackle this error as part of interrupted/uninterrupted choice. removing this error
    // on a starting tab should auto-continue"): append the API-error rewind line to the fork SOURCE's transcript right
    // before a fork's claude reads it, so the fork continues the turn the source's API error cut. A `--fork-session` fork
    // has no file of its own until its first turn, and Claude Code's `--resume-session-at` (which could start it at an
    // earlier row) is honored in print mode only — so the source's file is the only place the line can go.
    // ⚠ The ONE append made while a claude may still run the conversation (RewindApiErrorTail refuses that): the source's
    // live claude never re-reads its file, and its exit re-stamps its own leaf, which only the SOURCE's own next resume
    // reads — the source stays exactly where it was; only a loader that reads the file before that exit (the fork) follows
    // the line. Same planner, size re-check and single FILE_APPEND_DATA write as every rewind.
    //   sourceId — the conversation forked.
    // Returns the outcome (NotNeeded with no transcript or no error to take back; Appended's detail names a live source
    // claude, "" with none); never throws. ⚠ Blocking file I/O (one small read): an explicit-action path only.
    ApiErrorRewindResult RewindApiErrorTailForForkSource(std::wstring_view sourceId) noexcept;

    // One hooks.log line (no "\n") for a result: "[api-error-rewind] <sid8> <seam>: …". `seam` names the
    // caller ("restart", "deactivate", "restore").
    std::wstring DescribeApiErrorRewind(const ApiErrorRewindResult& r, std::wstring_view sessionId, std::wstring_view seam);

    // Handles on the live claude.exe processes running one conversation, opened NOW — before the caller
    // tells them to close — so the later wait can never be fooled by a recycled PID. A process counts
    // when its own heartbeat (~/.claude/sessions/<pid>.json) names the conversation and the file's
    // procStart / startedAt matches the process (PresenceRowMatchesProcess). Move-only; the destructor
    // closes the handles.
    class ProcessExitWait
    {
    public:
        ProcessExitWait() = default;
        ~ProcessExitWait();
        ProcessExitWait(ProcessExitWait&& other) noexcept;
        ProcessExitWait& operator=(ProcessExitWait&& other) noexcept;
        ProcessExitWait(const ProcessExitWait&) = delete;
        ProcessExitWait& operator=(const ProcessExitWait&) = delete;

        // Open the live holders of `sessionId`. An empty result (none running, or none we may open) is
        // valid: WaitAll then returns true at once. Never throws.
        static ProcessExitWait ForSession(std::wstring_view sessionId) noexcept;

        // Wait until every held process has exited, at most `timeoutMs` in total.
        // Returns true when all of them exited (true at once with nothing held); false on the timeout.
        // Never throws. Blocking — call it off the UI thread.
        bool WaitAll(uint32_t timeoutMs) noexcept;

        // The held processes' ids (for the log), in the order they were found.
        std::vector<uint32_t> Pids() const;
        size_t Count() const noexcept { return _procs.size(); }

    private:
        void _CloseAll() noexcept;
        std::vector<std::pair<uint32_t, void*>> _procs; // (pid, process HANDLE opened with SYNCHRONIZE)
    };

    // The pids of the live claude.exe processes whose heartbeat names `sessionId` (ProcessExitWait's
    // rule, handles closed again). Empty when none. Never throws.
    std::vector<uint32_t> LiveClaudeProcessesForSession(std::wstring_view sessionId) noexcept;

    // How long the Restart / Deactivate seams wait for the old claude to exit before they give up on the
    // rewind (Windows ends a console client that ignores CTRL_CLOSE after 5 s; a graceful exit measured
    // ~1 s, a 72-tab drain up to ~3 s per host). The restart still starts after a timeout, un-rewound.
    inline constexpr uint32_t kApiErrorRewindExitWaitMs = 15000;

    // ===== the USER-INTERRUPT rewind (HOOKS.md "Interrupted turns") =========================================

    // What PlanInterruptRewind found at the tail of a transcript. Only Rewind leads to a write (and only after
    // the user said so — the planner itself decides nothing).
    enum class InterruptRewindVerdict
    {
        // The active branch does not end in a user interrupt: a finished turn, a running one, a conversation
        // that went on after the Esc (a typed prompt, a prompt command, a reply — never a local command, a `!`
        // line or a resume's transcript-only notice: those asides are stepped over, the header's THE ASIDES),
        // or an interrupt Claude Code made itself at a shutdown (interruptedByShutdown — continued by Claude
        // Code with no help). Nothing to ask, nothing logged.
        NotApplicable,
        // Append InterruptRewindPlan::markerLine: the active leaf moves to targetUuid and a resumed claude
        // continues the turn (targetKind "prompt": the prompt is sent again; "tool result": it carries on).
        Rewind,
        // The interrupt is the tail, but the row the rewind would land on is one Claude Code never continues
        // from (a meta row that came with no step — a slash command's expanded text —, a compact summary, a local
        // command's echo — a conversation-moving command such as /compact, or a `!` line under the older caveat —, a
        // tool result the user denied): a rewind would only hide the interrupted reply. Left alone, not asked.
        WouldNotContinue,
        // The rows above the interrupt are not "one cut-off reply over a user row" (two replies with no user
        // row between, a refused response, an earlier interrupt, a parent cycle, the root). Left alone.
        UnknownShape,
        // The walk left the bytes read before it reached a user row (or the active-leaf marker names an older
        // row): re-plan with a larger window.
        NeedMoreHistory,
        // The file does not end with a newline (a writer is mid-line): nothing may be appended to it.
        TornTail,
    };

    // The interrupt planner's verdict plus everything the seams show and log about it.
    struct InterruptRewindPlan
    {
        InterruptRewindVerdict verdict{ InterruptRewindVerdict::NotApplicable };
        // Rewind only: the UTF-8 JSON line to append, WITHOUT its trailing newline (the writer adds it) —
        // byte for byte the API-error rewind's line shape (type, lastPrompt, leafUuid, explicit, sessionId), after
        // the notes that close `closedRows`, one line each, when there are any.
        std::string markerLine;
        // Rewind / WouldNotContinue: the uuid of the user row the conversation would be rewound to.
        std::wstring targetUuid;
        // What that row is: "prompt" or "tool result" (continued), "meta" (continued when it came with a step: a skill's
        // text, a picture's note), "local command" (continued when it is a `!` line's output that a reply answered) — or
        // "compact summary", "denied tool result" (never continued: WouldNotContinue).
        std::wstring targetKind;
        // Rewind only: lost rows that Claude Code's loader would put back below the target (ApiErrorRewindPlan::closedRows'
        // rule), closed in the same append. 0 as a rule.
        size_t closedRows{ 0 };
        // "prompt" only: the prompt's first line, at most 160 characters (the restart question quotes it).
        std::wstring targetText;
        // The interrupt row: its uuid, its timestamp, and whether it was written during a tool call
        // ("[Request interrupted by user for tool use]") rather than during a reply.
        std::wstring interruptUuid;
        std::wstring interruptTimestamp;
        bool duringToolUse{ false };
        // Rows of the interrupted reply stepped over (its thinking / text / tool_use rows).
        size_t partialRows{ 0 };
        // Results of the interrupted tool call(s) stepped over (the "doesn't want to proceed" rows of the batch
        // the Esc cut — the rewind re-does that step).
        size_t discardedResults{ 0 };
        // "Continue from where you left off." rows stepped over (a resume's or a fork's own continuation that
        // the Esc then stopped — the probe's interrupted fork).
        size_t resumePromptRows{ 0 };
        // Transient API-error rows stepped over (a retried request the Esc ended).
        size_t errorRows{ 0 };
        // Transcript rows written after the interrupt (hook attachments, turn bookkeeping, the asides).
        size_t rowsAfterInterrupt{ 0 };
        // Rows BESIDE the conversation the walk stepped over (the header's THE ASIDES): a local command's caveat / echo /
        // output (5e141ead's /login), a `!` line and its output, a resume's transcript-only notice (the "Background shell
        // command didn't finish …" a previous restart wrote) — after the interrupt and inside the interrupted turn. The
        // take-back moves them onto the dead branch with the interrupt. Log text.
        size_t asideRows{ 0 };
        // What the USER ran after the interrupt, oldest first, one entry per command: "/login", "!git status" (Claude Code's
        // own notices are not listed). The restart and fork questions name them (DescribeAsidesForQuestion,
        // InterruptedTurns.h): "Restart uninterrupted" hides them from the continued turn — the user's pick of 2026-12-15.
        std::vector<std::wstring> asides;
        // Why a non-Rewind verdict was reached, for the log ("" for NotApplicable without a story / Rewind).
        std::wstring reason;
    };

    // PURE (as PlanApiErrorRewind is): plan the interrupt rewind from the LAST bytes of a transcript (its contract: the
    // bytes from some offset to the end; windowIsWholeFile says whether they start at byte 0; sessionId goes
    // into the marker, empty takes the interrupt row's own).
    //   tailUtf8          — the UTF-8 JSON lines.
    //   windowIsWholeFile — true when tailUtf8 starts at byte 0 (else the first line may be partial and a walk
    //                       leaving the window asks for more history).
    //   sessionId         — the conversation id written into the marker line.
    // Returns the plan; never throws (any internal exception degrades to NotApplicable "planner failed").
    // First, from the active leaf down to the interrupt: bookkeeping rows and the ASIDES (a local command's caveat /
    // echo / output, a `!` line, a resume's transcript-only notice — the header's THE ASIDES) are stepped over and
    // named (asides / asideRows); the first other row must be the interrupt, and no other user / assistant row may
    // have been written after it. Then the walk, from the interrupt row up: bookkeeping rows (system / attachment /
    // progress) are stepped over; assistant rows of ONE response are the interrupted reply (a second response id =
    // UnknownShape); a transient API-error row is stepped over (a refusal-class one = UnknownShape); Claude Code's own
    // "Continue from where you left off." meta row is stepped over; during a tool call, the tool results above
    // the interrupt and below the reply are the cut batch and are stepped over; an aside typed inside the turn is
    // stepped over when a user row is above it (a reply right above it means the interrupted reply answered it: the
    // aside is then the target); the first other user row is the target. It is continued only when the classifier goes
    // on from it: a prompt, a tool result (not denied, not backgrounded by the abort, no toolDenialEndsTurn in its
    // batch), a meta row that came with a step, a `!` line's output.
    InterruptRewindPlan PlanInterruptRewind(std::string_view tailUtf8, bool windowIsWholeFile, std::wstring_view sessionId) noexcept;

    // A file-level interrupt rewind's result (the outcomes are the API-error rewind's four).
    struct InterruptRewindResult
    {
        ApiErrorRewindOutcome outcome{ ApiErrorRewindOutcome::NotNeeded };
        InterruptRewindPlan plan;
        // Appended only: the file size before the append (the marker's byte offset).
        uint64_t appendedAtByte{ 0 };
        // Skipped / Failed: why, in one sentence. Empty otherwise.
        std::wstring detail;
    };

    // Plan + append for one transcript file — RewindApiErrorTail's mechanics exactly (the widening reads, the
    // live-holder refusal, the size re-check, ONE FILE_APPEND_DATA write).
    //   transcriptPath — the conversation's .jsonl.
    //   sessionId      — the conversation's id (the holder check and the marker's sessionId).
    // Returns the outcome; never throws. ⚠ Blocking file I/O: call it off the UI thread, after the old claude
    // exited (the Restart seam's _StartAfterInterruptRewind).
    InterruptRewindResult RewindInterruptTail(const std::wstring& transcriptPath, std::wstring_view sessionId) noexcept;

    // RewindInterruptTail for a session id (ResolveClaudeTranscriptPath). No transcript = NotNeeded.
    //   sessionId — the conversation to rewind.
    // Returns the outcome; never throws.
    InterruptRewindResult RewindInterruptTailForSession(std::wstring_view sessionId) noexcept;

    // The FORK's take-back of the source's USER interrupt (situation C, 2026-11-06: "a restart session (and fork session) that
    // picks uninterrupted removes error and interrupt so auto-resume works"): the interrupt rewind's line appended to the
    // fork SOURCE's transcript right before a fork's claude reads it, so the fork continues the turn the user stopped in the
    // source. ⚠ Like RewindApiErrorTailForForkSource (see there), made beside the source's LIVE claude: it never re-reads its
    // file, and its exit re-stamps its own leaf — the source stays interrupted; only the fork follows the line.
    //   sourceId — the conversation forked.
    // Returns the outcome (NotNeeded with no transcript or nothing to take back; Appended's detail names a live source claude,
    // "" with none); never throws. ⚠ Blocking file I/O (one small read): an explicit-action path only.
    InterruptRewindResult RewindInterruptTailForForkSource(std::wstring_view sourceId) noexcept;

    // Only the planning half of RewindInterruptTailForSession — no holder check, no write. The Restart seams ask
    // it BEFORE they end the old claude (whether to ask the user; whether to hold the new connection's Start).
    //   sessionId — the conversation to look at.
    // Returns the plan (NotApplicable when there is no transcript or it cannot be read); never throws.
    // ⚠ Reads at most 256 KiB in the common case (a bigger window only for a huge tool result): fine on the UI
    // thread for one explicit action, never in a per-tab loop.
    InterruptRewindPlan PlanInterruptRewindForSession(std::wstring_view sessionId) noexcept;

    // One hooks.log line (no "\n") for a result: "[interrupt-rewind] <sid8> <seam>: …". `seam` names the
    // caller ("restart", "fork"). An appended line says who continues next: "the fork" for a seam that starts with
    // "fork" (the take-back in a fork SOURCE's file, RewindInterruptTailForForkSource), else "the restarted claude";
    // its detail (a live source claude the fork's take-back was made beside) follows in parentheses.
    //   r         — the result.
    //   sessionId — the conversation (its short id leads the line).
    //   seam      — the caller's name.
    // Returns the line. Throws std::bad_alloc only.
    std::wstring DescribeInterruptRewind(const InterruptRewindResult& r, std::wstring_view sessionId, std::wstring_view seam);

    // ===== would a resume / a fork continue the turn by itself? =============================================

    // What Claude Code's resume would do with the active branch's tail (2.1.291's bfo, mirrored).
    enum class ResumeContinuation
    {
        None, // a finished turn (a reply, a user interrupt, a meta / compact / local-command tail): it waits
        ContinuesTurn, // "interrupted_turn": it appends "Continue from where you left off." and goes on
        ResendsPrompt, // "interrupted_prompt": it sends the tail's prompt again
        NeedMoreHistory, // the tail's walk left the bytes read: classify again with a larger window
    };

    // The classifier's answer plus what the fork question shows.
    struct ResumeContinuationPlan
    {
        ResumeContinuation verdict{ ResumeContinuation::None };
        // What the deciding row is: "reply", "tool result", "prompt", "interrupt", "meta", "compact summary",
        // "local command", "shell command", "denied tool result", "task notification", "attachment", "tool call" (a
        // conversation that began with the dropped call), "empty" — log and question text.
        std::wstring tailKind;
        // ResendsPrompt: the prompt's first line (at most 160 characters).
        std::wstring promptText;
        // A tool call in flight at the tail (an assistant tool_use with no result yet): its tool name. Claude
        // Code's loader drops such a call and continues from the row before it, so a fork RUNS IT AGAIN — the
        // probe's fork of a session inside `sleep 40` started its own `sleep 40`.
        std::wstring droppedTool;
        // Why None, for the log.
        std::wstring reason;
    };

    // PURE: classify the tail like Claude Code's resume does (the same active-leaf rules as the planners above;
    // a partial last line is ignored, so a transcript caught mid-write classifies on its complete lines).
    //   tailUtf8          — the last bytes of the transcript.
    //   windowIsWholeFile — true when they start at byte 0.
    // Returns the plan; never throws (a failure is None "classifier failed").
    // The tail is the end of the conversation Claude Code's LOADER builds, not of the chain of parents: the loader puts back what
    // hangs beside the branch (the other calls of a parallel response and their results, a dead-end attachment, system row or meta
    // user row under a call's result), so a lost "Continue from where you left off." row is the tail again even when the leaf is
    // the finished step above it (THE BURIED TURN).
    // Mirrored rules: system / progress rows, transcript-only task notifications and transient API-error replies are
    // stepped over from the tail; an assistant tool_use row at the tail is a dropped call, and the text and thinking
    // rows of ITS response go with it (a reply of another response still ends the turn); a thinking-only row whose
    // response holds nothing else is an orphan and is stepped over; any other assistant row = None; a user tail
    // continues unless it is meta, a compact summary, a local command's echo (those three continue after all when a
    // call was dropped), a user interrupt (a shutdown interrupt continues), or a denied / backgrounded tool result; the
    // text a skill or a slash command added to the turn (turnCompanion / sourceToolUseID) is judged by the row it belongs to; the
    // output of a `!` line continues (Claude Code answers it) unless the old caveat row sits above the line; a prompt
    // under a stepped-over API error is continued, not sent again; an attachment tail continues from the first user row
    // above it under the same exceptions, and a reply above it means None. A leaf set by Claude Code's own rewind
    // (last-prompt "rewound":true) means None. The loader's list and the dropped-call, thinking, skill-text and `!` rules are
    // 2.1.322's, measured on it and on 2.1.355 (2026-12-24).
    // Unknown to the mirror (and so never predicted): Claude Code's special tool cards, max-turns endings, and the age past which
    // it leaves a turn alone (CLAUDE_CODE_RESUME_INTERRUPTED_TURN_MAX_AGE_MS).
    ResumeContinuationPlan ClassifyResumeContinuation(std::string_view tailUtf8, bool windowIsWholeFile) noexcept;

    // ClassifyResumeContinuation for a session id (the transcript's last 256 KiB, widening like the planners). A
    // session with no transcript is None "no transcript".
    //   sessionId — the conversation to look at.
    // Returns the plan; never throws. Blocking file I/O (one small read in the common case).
    ResumeContinuationPlan ClassifyResumeContinuationForSession(std::wstring_view sessionId) noexcept;

    // ===== THE BURIED TURN — a cut-off turn Claude Code no longer sees (the header's story) =================

    // What PlanBuriedTurn found at the end of a transcript. Only TakeBack leads to a write.
    enum class BuriedTurnVerdict
    {
        // Nothing is hidden: Claude Code goes on with the turn by itself, or the turn really ended (a reply, the user's
        // interrupt, an API error: the other planners' cases), or the row under what hides the end is one Claude Code does not
        // go on from. BuriedTurnPlan::reason says which, when rows were stepped over.
        NotApplicable,
        // Append BuriedTurnPlan::lines: a resumed claude (a fork that reads the file) then goes on with the turn.
        TakeBack,
        // The walk left the bytes read before it could tell: plan again with a larger window.
        NeedMoreHistory,
        // A cut-off turn is hidden, but the file does not end with a newline (a writer is mid-line, or one died there): nothing
        // may be appended to it.
        TornTail,
    };

    // The planner's verdict plus everything the seams log and the questions say about it.
    struct BuriedTurnPlan
    {
        BuriedTurnVerdict verdict{ BuriedTurnVerdict::NotApplicable };
        // TakeBack only: two notes under each closed row, then the rewinds' last-prompt line, as UTF-8 JSON with ONE newline between
        // two lines and none at the end (the append adds it and writes everything in one call).
        std::string lines;
        // TakeBack / TornTail: the message the last-prompt line names, the new active leaf: a finished tool result, a prompt, or
        // the dropped call that made the turn go on. The attachments below it stay with it (the loader takes them along).
        std::wstring targetUuid;
        // TakeBack only: how many rows get the two notes. 0 where nothing hides the turn that the loader would put back (a local
        // command, a placeholder, a thinking row): the last-prompt line is then the only one.
        size_t closedRows{ 0 };
        // TakeBack / TornTail: what a resumed claude does with the turn once the lines are in the file (ContinuesTurn /
        // ResendsPrompt, the kind of row it goes on from, a dropped call it runs again). The questions are asked about THIS tail.
        ResumeContinuationPlan resume;
        // What lay over the turn, stepped over from the end up or put back there by the loader (log text, and the asides for the
        // questions):
        size_t continuationRows{ 0 }; // Claude Code's own "Continue from where you left off." rows that never got a reply
        std::wstring continuationTimestamp; // the newest of them: when the turn was last picked up and lost again ("" with none)
        size_t placeholderRows{ 0 }; // Claude Code's "No response requested." rows
        size_t thinkingRows{ 0 }; // thinking-only rows whose response never came
        size_t asideRows{ 0 }; // rows beside the conversation (THE ASIDES)
        // What the USER ran there, oldest first ("/model", "!git status"). The take-back leaves it out of the continued turn, so
        // the questions name it (DescribeAsidesForQuestion; the user's pick of 2026-12-15).
        std::vector<std::wstring> asides;
        // Why a non-TakeBack verdict was reached, for the log ("" when nothing was stepped over).
        std::wstring reason;
    };

    // PURE: plan the take-back of a hidden cut-off turn from the LAST bytes of a transcript (PlanApiErrorRewind's contract for
    // the bytes).
    //   tailUtf8          — the UTF-8 JSON lines, from some offset to the end of the file.
    //   windowIsWholeFile — true when they start at byte 0 (else the first line may be partial, and a walk that leaves the bytes
    //                       asks for more history).
    //   sessionId         — the conversation id for every line; empty takes the rows' own.
    //   newUuid           — gives a new uuid for each note (the loader keys rows by it: a repeated one would replace a row). Called
    //                       only for a TakeBack.
    //   timestamp         — the notes' timestamp, as Claude Code stamps rows ("2026-12-24T18:53:44.130Z"). ⚠ It does not make an old
    //                       turn young: Claude Code measures a turn's age (CLAUDE_CODE_RESUME_INTERRUPTED_TURN_MAX_AGE_MS) on its
    //                       messages, so a turn past the user's bound still waits (measured).
    // Returns the plan; never throws (a failure is NotApplicable "planner failed").
    // The rule: ask ClassifyResumeContinuation about the active leaf; only when nothing would go on, first ask again with the
    // lost rows closed that the loader puts back under that leaf, then walk up. Bookkeeping rows are walked past; the rows that hide a
    // turn are Claude Code's own continuation row, its "No response requested." placeholder, a thinking-only row whose response
    // never came, and the asides (a local command, a `!` line under the old caveat, a transcript-only notification). Above each of
    // those the classifier is asked again, and the first row the turn goes on from is the target, so no more is given up than what
    // hides the turn. Where only a dropped tool call made Claude Code go on (a turn a command's text started, the first step after
    // a compaction), that call is the target. Any other row ends the walk: a real message is never stepped over.
    // Closed are the continuation rows gone past that end in a dead end (also where this loader would leave them out: the notes cost
    // nothing, and a loader that takes one more shape back would otherwise wait again), and whatever else the loader would put
    // back at the end that nobody was asked anything in.
    BuriedTurnPlan PlanBuriedTurn(std::string_view tailUtf8, bool windowIsWholeFile, std::wstring_view sessionId, const std::function<std::wstring()>& newUuid, std::wstring_view timestamp) noexcept;

    // PlanBuriedTurn for a session id: no holder check, no write. The seams ask it BEFORE they end the old claude (whether to
    // ask the user; whether to hold the new connection's Start).
    //   sessionId — the conversation to look at.
    // Returns the plan (NotApplicable when there is no transcript or it cannot be read); never throws. ⚠ Blocking file I/O (one
    // read of 256 KiB in the common case): an explicit action, never a per-tab loop without a cheap pre-filter.
    BuriedTurnPlan PlanBuriedTurnForSession(std::wstring_view sessionId) noexcept;

    // A file-level take-back's result (the outcomes are the API-error rewind's four).
    struct BuriedTurnResult
    {
        ApiErrorRewindOutcome outcome{ ApiErrorRewindOutcome::NotNeeded };
        BuriedTurnPlan plan;
        // Appended only: the file size before the append (the first line's byte offset).
        uint64_t appendedAtByte{ 0 };
        // Skipped / Failed: why, in one sentence. Appended by the fork's take-back: the source's live claude, when there is one.
        // Empty otherwise.
        std::wstring detail;
    };

    // Plan + append for one transcript file, with RewindApiErrorTail's mechanics (the widening reads, the refusal beside a live
    // holder, the size re-check, one FILE_APPEND_DATA write for all the lines).
    //   transcriptPath — the conversation's .jsonl.
    //   sessionId      — the conversation's id (the holder check and the lines' sessionId).
    // Returns the outcome; never throws. ⚠ Blocking file I/O, and only after the old claude exited (its exit names the hidden end
    // as its leaf again: ApiErrorRewind.h, TIMING).
    BuriedTurnResult TakeBackBuriedTurn(const std::wstring& transcriptPath, std::wstring_view sessionId) noexcept;

    // TakeBackBuriedTurn for a session id (ResolveClaudeTranscriptPath). No transcript = NotNeeded.
    //   sessionId — the conversation.
    // Returns the outcome; never throws.
    BuriedTurnResult TakeBackBuriedTurnForSession(std::wstring_view sessionId) noexcept;

    // The FORK's take-back: the lines appended to the fork SOURCE's transcript right before a fork's claude reads it, so the
    // fork goes on with the source's hidden turn. A live source claude AT REST is allowed (RewindApiErrorTailForForkSource's
    // reasoning: it never re-reads its file, and its exit names its own leaf again; when the user goes on there, the two notes show
    // as dim lines beside the row they closed, at the source's own next resume). ⚠ One that WORKS refuses it: its next rows
    // hang from the hidden end, and a hard stop before it named its leaf again would leave them on a dead branch. The fork then
    // waits, as it would without the lines.
    //   sourceId — the conversation forked.
    // Returns the outcome (Appended's detail names a live source claude, "" with none); never throws. ⚠ Blocking file I/O (one
    // small read): an explicit-action path only.
    BuriedTurnResult TakeBackBuriedTurnForForkSource(std::wstring_view sourceId) noexcept;

    // One hooks.log line (no "\n") for a result: "[buried-turn] <sid8> <seam>: …". `seam` names the caller ("restart",
    // "deactivate", "restore", "fork"); one that starts with "fork" says that the FORK goes on, else the restarted claude does.
    //   r         — the result.
    //   sessionId — the conversation (its short id leads the line).
    //   seam      — the caller's name.
    // Returns the line. Throws std::bad_alloc only.
    std::wstring DescribeBuriedTurn(const BuriedTurnResult& r, std::wstring_view sessionId, std::wstring_view seam);

    // Where Claude Code's CLAUDE_CODE_RESUME_INTERRUPTED_TURN stands for a claude started in `cwd` with
    // `spawnEnv` added to Agentmaster's own environment.
    struct AutoContinueSetting
    {
        bool on{ false }; // the switch reads truthy (IsClaudeEnvTruthy)
        std::wstring source; // where the deciding value came from (a settings file's path, "spawn env", "process env", "nowhere")
        std::wstring value; // the raw value found ("" when none)
        bool fromSettingsFile{ false }; // a settings file decided (it outranks any environment a launch could set)
    };

    // Resolve the switch the way Claude Code applies it: a settings file's `env` block overrides the process
    // environment, and the first source that sets the key wins in Claude Code's precedence — the managed policy
    // (%ProgramFiles%\ClaudeCode\managed-settings.json, then %ProgramData%\ClaudeCode\…), the project's
    // .claude\settings.local.json and .claude\settings.json under `cwd`, the user's <config>\settings.json
    // (CLAUDE_CONFIG_DIR, else %USERPROFILE%\.claude) — then the spawn environment, then this process's own.
    // The --settings file Agentmaster passes (a preset's env) is not read: a preset does not set this key.
    //   cwd      — the claude's working directory ("" = no project settings).
    //   spawnEnv — the variables the launch adds (ClaudeSpawnSpec::env; empty for none).
    // Returns the setting; never throws (an unreadable file is skipped; a failure is off, source "error").
    AutoContinueSetting ResolveClaudeAutoContinue(std::wstring_view cwd, const std::vector<std::pair<std::wstring, std::wstring>>& spawnEnv) noexcept;

    // The variable's name, for the spawn environment and the logs.
    inline constexpr std::wstring_view kClaudeResumeInterruptedTurnEnv = L"CLAUDE_CODE_RESUME_INTERRUPTED_TURN";

    // Does a fork of a session need the "fork interrupted or uninterrupted?" question? The ONE rule the PC's fork seams
    // and the Telegram bot share (HOOKS.md "Interrupted turns").
    struct ForkContinuationOutlook
    {
        bool ask{ false }; // a fork would (or may) continue the source's turn by itself, or could after a take-back: ask
        bool sourceRunning{ false }; // the caller said the source runs right now (Running / NeedsApproval)
        ResumeContinuationPlan tail; // what the source's transcript ends in (ClassifyResumeContinuationForSession)
        AutoContinueSetting autoContinue; // CLAUDE_CODE_RESUME_INTERRUPTED_TURN where the fork would run
        std::wstring why; // why not asked (for the log): no transcript, the switch is off, the turn is finished
        // Situation B (2026-11-06; only with considerApiError): the source's turn died on an API error after output began, so
        // a fork waits at the error unless Agentmaster takes it back (RewindApiErrorTailForForkSource) — the question's
        // "Fork uninterrupted" is ForkTurnChoice::TakeBackAndContinue, its "Fork interrupted" TakeBackAndInterrupt (the same
        // take-back, then the stop watch's ONE Esc: the user's rule "interrupted keeps but replaces error with regular
        // interrupt"). false = situation A (Claude Code continues by itself), situation C, or no question. Also true where the cut
        // response had been THINKING ALONE, though Claude Code would then go on by itself (measured 2026-12-24): the user is told
        // about the error, and the fork starts without it.
        bool apiError{ false };
        ApiErrorRewindPlan apiErrorPlan; // the source's API-error plan (read with considerApiError while the source does not run)
        // Situation C (2026-11-06; only with considerUserInterrupt): the source's turn ended in the USER's interrupt, so a fork
        // waits at it unless Agentmaster takes it back (RewindInterruptTailForForkSource) — "Fork uninterrupted" is then
        // ForkTurnChoice::TakeBackAndContinue, "Fork interrupted" plain Uninterrupted (the interrupt is a regular one already).
        bool userInterrupt{ false };
        InterruptRewindPlan interruptPlan; // the source's interrupt plan (read only with considerUserInterrupt, no A and no B)
        // Situation D (2026-12-24): the source's turn was cut off and lies hidden (THE BURIED TURN), so a fork waits unless
        // Agentmaster takes it back (TakeBackBuriedTurnForForkSource). It is asked as A, in A's words, with `tail` saying what the
        // fork does after the take-back; the answers are ForkTurnChoice::TakeBackAndContinue and TakeBackAndInterrupt, because the
        // lines must be in the source's file before the fork reads it.
        bool buriedTurn{ false };
        BuriedTurnPlan buriedPlan; // the source's buried-turn plan (read only with the switch on, after A and B said no)
    };

    // Assess a fork of `sourceId`. Situation A: ask when CLAUDE_CODE_RESUME_INTERRUPTED_TURN is on where the fork runs (a
    // fork that cannot send the continuation by itself needs no stopping) AND either the source's transcript tail is one
    // Claude Code continues or the source runs right now (a running session's tail changes every second; its state is the
    // better guide). Else, with considerApiError, situation B: ask when the source's tail is an API error whose take-back
    // would let the fork continue (ApiErrorTakeBackContinues) — whatever the switch says, and ahead of A when the error cut a
    // response that had begun. A source with no transcript forks into a fresh session: never asked. Situation D, after B, is part
    // of A (the switch must be on): a tail Claude Code would wait at, with a cut-off turn hidden under it.
    //   sourceId         — the session forked.
    //   sourceRunning    — the registry says Running / NeedsApproval (false for a closed or unknown session).
    //   cwd              — where the fork runs (the project settings that may set the switch).
    //   spawnEnv         — the environment the fork's launch adds (ResolveSessionEnv for the dir).
    //   considerApiError — offer situation B (AppSettings::resumeApiErrorTurns: off, Agentmaster never takes an API error
    //                      back, and an API-errored source forks as it always did). false = situation A only.
    //   considerUserInterrupt — offer situation C, after A and B said no: the source's tail is the USER's interrupt and the
    //                      interrupt planner (PlanInterruptRewindForSession) can take it back — whatever the switch says.
    //                      The interactive fork seams pass true; false (the default) keeps a caller that never heard of it.
    // Returns the outlook; never throws (a failure is "do not ask", logged).
    ForkContinuationOutlook AssessForkContinuation(std::wstring_view sourceId, bool sourceRunning, std::wstring_view cwd, const std::vector<std::pair<std::wstring, std::wstring>>& spawnEnv, bool considerApiError = false, bool considerUserInterrupt = false) noexcept;

    // Does a RESTART of a session need the third question, "restart interrupted or uninterrupted?" (HOOKS.md "Interrupted
    // turns", the user's request of 2026-11-06)? The ONE rule the PC's restart seams and the Telegram bot share — the fork
    // question's rule, applied to the conversation the restart actually resumes.
    struct RestartContinuationOutlook
    {
        bool ask{ false }; // the restarted claude would (or may) continue a turn by itself: ask
        bool turnRunning{ false }; // the caller said the turn runs right now (see AssessRestartContinuation)
        // The restart RE-FORKS: the session has no transcript of its own (a fork that never got a turn), so the restart
        // resumes its fork source into the same id (BuildClaudeRestartSpec) — the tail below is the SOURCE's.
        bool reforks{ false };
        std::wstring conversationId; // whose transcript the restarted claude reads: the session's, or its source's
        ResumeContinuationPlan tail; // what that transcript ends in (ClassifyResumeContinuationForSession)
        AutoContinueSetting autoContinue; // CLAUDE_CODE_RESUME_INTERRUPTED_TURN where the restarted claude runs
        std::wstring why; // why not asked (for the log): no transcript (fresh), the switch is off, the turn is finished
        // Situation B (2026-11-06; only with considerApiError): the turn died on an API error after output began, so the
        // restarted claude waits at the error unless Agentmaster takes it back — the restart's own API-error rewind for a
        // resume, the fork-source take-back for a re-fork. The question's "Restart uninterrupted" (LetTurnContinue) takes it
        // back and sets the switch for this start; "Restart interrupted" (StopContinuedTurn) does the same and arms the stop
        // watch, whose ONE Esc leaves Claude Code's own interrupt where the error was (the user's rule of 2026-11-06:
        // "interrupted keeps but replaces error with regular interrupt").
        // Also true where the cut response had been thinking alone (ForkContinuationOutlook::apiError).
        bool apiError{ false };
        ApiErrorRewindPlan apiErrorPlan; // the API-error plan of conversationId (read with considerApiError while the turn does not run)
        // Situation D (2026-12-24, session 6c43a7ab): the turn was cut off and lies hidden (THE BURIED TURN), so the restarted
        // claude waits unless Agentmaster takes it back, which every restart of such a conversation does (a re-fork only after an
        // answered question: the lines go into the SOURCE's file). Asked as A, in A's words, with `tail` saying what the restarted
        // claude does after the take-back.
        bool buriedTurn{ false };
        BuriedTurnPlan buriedPlan; // the buried-turn plan of conversationId (read only with the switch on, after A and B said no)
    };

    // Assess a restart of `sessionId`, deciding resume / re-fork / fresh exactly as BuildClaudeRestartSpec does (the
    // session's own transcript; else its fork source's; else a fresh start that continues nothing), then the fork
    // question's rule on that conversation: ask when CLAUDE_CODE_RESUME_INTERRUPTED_TURN is on where the session runs
    // (with it off a resumed claude only PREPARES the continuation and waits — nothing to stop) AND either the tail is one
    // Claude Code continues or the turn runs right now (the restart's own shutdown cuts a running turn, and Claude Code
    // continues an interruptedByShutdown interrupt; a running session's tail changes every second anyway).
    // ⚠ A tail that ends in the USER's interrupt reads as a finished turn here (ClassifyResumeContinuation): that restart
    // is the first question's (PlanInterruptRewindForSession), which a caller asks BEFORE this one.
    // Situation B (considerApiError): when A says no, the conversation's tail is an API error whose take-back would let the
    // restarted claude continue (ApiErrorTakeBackContinues) — asked whatever the switch says, and ahead of A when the error cut a
    // response that had begun.
    // Situation D, after B, is part of A (the switch must be on): a tail Claude Code would wait at, with a cut-off turn hidden
    // under it.
    //   sessionId        — the session restarted (a Claude session; a Codex one is never assessed).
    //   forkParentId     — its fork source (SessionInfo::forkParentId; "" for a session that is no fork) — read only when
    //                      the session has no transcript of its own.
    //   turnRunning      — the registry says the turn runs right now (Running / Needs approval of a live session); for a
    //                      never-messaged fork the caller passes its SOURCE's (the re-fork continues the source's turn).
    //   cwd              — where the session runs (the project settings that may set the switch).
    //   spawnEnv         — the environment the restart's launch adds (ResolveSessionEnv for the dir).
    //   considerApiError — offer situation B (AppSettings::resumeApiErrorTurns: off, no restart takes an API error back).
    // Returns the outlook; never throws (a failure is "do not ask", logged).
    RestartContinuationOutlook AssessRestartContinuation(std::wstring_view sessionId, std::wstring_view forkParentId, bool turnRunning, std::wstring_view cwd, const std::vector<std::pair<std::wstring, std::wstring>>& spawnEnv, bool considerApiError = false) noexcept;
}
