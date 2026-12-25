// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the BACKGROUND-WORK JUDGE (HOOKS.md "Connection lost mid-response — the automatic restart" → "Background work at
// the error — continue in place"; ConnectionLostRestart.h "BACKGROUND WORK AT THE ERROR").
//
// The user, right after the healing series shipped (2026-12-21): "What if we have a shell running?" — a session whose turn dies on an
// API error the automatic restart heals, while a shell it started in the background (or an agent) still runs. A restart ends that
// work with the claude.exe that owns it. The user's picks: "Continue in place" (the same claude gets "Continue" through the session
// link; nothing is ended), with a JUDGE: "Spawn sonnet 5.5 to decide (judge) if the bash is expected to end in the next few minutes or
// is background and can just be restarted. sonnet 5.5 will be given transcript and the full bash it is judging. based on the judgment
// we decide if we should restart or not as we don't want to interrupt nothing."
//
// What it decides, once per Error episode, on a thread of its own (RequestBackgroundWorkJudgment):
//   1. WHICH work runs: the session's transcript names every background launch (a `run_in_background` Bash call's
//      toolUseResult.backgroundTaskId, a Monitor watch's taskId, a background Agent's agentId) and every end (a task notification
//      with a final status, Claude Code's resume-time "… didn't finish before the previous session ended", a TaskStop / KillShell
//      call); a launch older than the running claude.exe died with an earlier one. ReadLiveBackgroundWork.
//   2. WHAT NEEDS NO MODEL (PreJudgeBackgroundWork): a background agent, teammate or workflow is always work (claude's heartbeat
//      reads "busy" for them) — MustNotInterrupt; a running shell the transcript cannot name — MustNotInterrupt; nothing running
//      at all under an idle heartbeat — Restartable.
//   3. THE SHELLS: each live shell is judged by a hidden `claude -p` (a Sonnet, the AI titles' clean recipe: no tools, no MCP,
//      no settings, no session file) that reads the conversation's last turns and the shell's FULL command, how long it has run
//      and the end of its output: "restartable" (it runs until stopped and loses nothing when started again: a dev server, a
//      watcher, a log tail), "ends-soon" or "long-job" (finite work a restart would interrupt). The verdict per shell is cached
//      for the process (BackgroundWorkJudgmentCache): a series meets the same shells at every episode.
//   4. THE VERDICT (CombineShellJudgments): Restartable only when every live shell is judged restartable; anything else — a
//      finite shell, a shell the model did not answer for, a failed call — MustNotInterrupt ("we don't want to interrupt nothing").
// The window then restarts the session (Restartable) or continues it in place with "Continue" and ContinueInPlaceContext as the
// system-reminder (MustNotInterrupt; TerminalPage.AgentTurns.cpp).
//
// This header: the pure half (the reading, the pre-judgment, the prompts, the answer, the verdict, the words, the cache) — harness-
// tested (tests_bgjudge.cpp). BackgroundWorkJudge.cpp: those readers and the thread that reads the files and asks the model.

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AssistantModels.h" // kAssistantModel
#include "BackgroundWorkTypes.h" // BackgroundWorkVerdict — what the judge hands the registry gate; LiveBackgroundTask / LiveTaskIsShell
#include "BackgroundWorkWake.h" // StoppedWorkKind / StoppedWorkKindWord — the kinds a launch reads as; kBackgroundWakeFieldCap

namespace Agentmaster
{
    // ===== the constants ======================================================================================================

    /// <summary>
    /// The judge's model: a Sonnet, by the user's own words ("Spawn sonnet 5.5 to decide (judge) …", 2026-12-21) — the version all
    /// of Agentmaster's assistants run on.
    /// </summary>
    inline constexpr std::wstring_view kBackgroundWorkJudgeModel = kAssistantModel;

    /// <summary>
    /// The judge's effort (AI titles' kAiTitleEffort): telling a dev server from a build needs the command and a glance at the
    /// conversation, not long thinking — and a cut-off response's first try waits for the verdict.
    /// </summary>
    inline constexpr std::wstring_view kBackgroundWorkJudgeEffort = L"low";

    /// <summary>The hidden call's own time limit (the child is ended past it); no answer reads as MustNotInterrupt.</summary>
    inline constexpr uint32_t kBackgroundWorkJudgeCallTimeoutMs = 90'000;

    /// <summary>
    /// How long the window waits for a judge it asked before it settles the episode as MustNotInterrupt itself (the call's limit
    /// plus the transcript's reads and the hop back): a judge that never answers must not hold the session forever.
    /// </summary>
    inline constexpr int64_t kBackgroundWorkJudgeWaitMs = 150'000;

    /// <summary>
    /// How many judges run at once; one more is refused and asked again at the window's next tick (an outage that stops a whole
    /// fleet costs two hidden claudes at a time, never one per session).
    /// </summary>
    inline constexpr size_t kBackgroundWorkJudgeMaxConcurrent = 2;

    /// <summary>The most characters of a shell's full command the judge reads (a heredoc can be long); a cut is marked.</summary>
    inline constexpr size_t kBackgroundWorkJudgeCommandChars = 8'000;

    /// <summary>The bytes read from the end of a shell's output file for the judge (its last lines).</summary>
    inline constexpr size_t kBackgroundWorkJudgeOutputTailBytes = 4'096;

    /// <summary>The most lines of a shell's output the judge reads (the last ones).</summary>
    inline constexpr size_t kBackgroundWorkJudgeOutputTailLines = 40;

    /// <summary>
    /// The most characters of the conversation the judge reads (the last turns at Compact: the user's messages, each tool call on
    /// a line with its reason, the replies). A longer text keeps its head and its tail (CutNotifySummaryTurn).
    /// </summary>
    inline constexpr size_t kBackgroundWorkJudgeTranscriptChars = 24'000;

    /// <summary>How many of the conversation's newest turns the judge reads: the shell's launch is usually in one of them.</summary>
    inline constexpr int kBackgroundWorkJudgeTurns = 3;

    /// <summary>
    /// How much earlier than the running claude.exe's start a launch's own stamp may be and still count as that claude's (ms): the
    /// transcript's stamps and the process's creation time are read from two clocks. A launch older than this died with an
    /// earlier claude (a restart, a resume) and runs no more.
    /// </summary>
    inline constexpr int64_t kLiveBackgroundWorkLaunchSlackMs = 5'000;

    /// <summary>
    /// The read windows of the live-work reading (bytes from the transcript's end), widened while claude reports a running shell
    /// the read has not named yet: a dev server started hours ago sits far up a busy transcript.
    /// </summary>
    inline constexpr uint64_t kLiveBackgroundWorkWindowsBytes[] = { 2ull * 1024 * 1024, 8ull * 1024 * 1024, 32ull * 1024 * 1024 };

    /// <summary>
    /// The visible text of a continuation in place — what the tab shows ("Prompt from the agentmaster-link plugin: Continue") and
    /// what a user types after an API error themselves. The details ride as the hidden context (ContinueInPlaceContext).
    /// </summary>
    inline constexpr std::wstring_view kContinueInPlacePromptText = L"Continue";

    /// <summary>
    /// How long the window's worker waits for the mod's answer to a continuation's submit: it answers once the prompt ENTERED the
    /// session, at once for a claude resting at an API error. A longer wait means the link is in trouble (the window then holds).
    /// </summary>
    inline constexpr uint32_t kContinueInPlaceSubmitTimeoutMs = 30'000;

    /// <summary>The most live tasks a context or a log line names one by one; more are counted ("and N more").</summary>
    inline constexpr size_t kBackgroundWorkMaxListedTasks = 12;

    /// <summary>The most verdicts the process remembers (the oldest go first): a verdict is a few hundred bytes.</summary>
    inline constexpr size_t kBackgroundWorkJudgmentCacheMax = 512;

    // ===== what the reading finds (LiveBackgroundTask and LiveTaskIsShell: BackgroundWorkTypes.h) ============================

    /// <summary>What ReadLiveBackgroundWork found.</summary>
    struct LiveBackgroundWork
    {
        /// <summary>The live tasks, in launch order (oldest first).</summary>
        std::vector<LiveBackgroundTask> tasks;
        /// <summary>The bytes read started at the file's first byte: no older launch can be missing.</summary>
        bool wholeFile{ false };
        /// <summary>The transcript could not be read at all (the IO wrapper only); the tasks are then empty.</summary>
        bool unreadable{ false };
    };

    /// <summary>
    /// Reads a transcript tail and names the background work that is still running. The rules:
    ///   * a LAUNCH is a tool result carrying toolUseResult.backgroundTaskId (a background Bash call), agentId with isAsync / an
    ///     "async_launched" status (a background Agent), or taskId (a Monitor watch, another task tool); its call — the assistant's
    ///     tool_use with the result's tool_use_id — gives its tool, description and FULL command;
    ///   * an END is any `&lt;task-notification&gt;` (a user line, a queue-operation's enqueue, a queued_command attachment) whose
    ///     status is completed / failed / killed / stopped or whose summary is Claude Code's resume-time "… didn't finish before
    ///     the previous session ended", and a TaskStop / KillShell call naming the task;
    ///   * a launch stamped earlier than `processStartUnixMs - kLiveBackgroundWorkLaunchSlackMs` belongs to an earlier claude.exe
    ///     (the work died with it) — skipped when the start is known;
    ///   * every launch with no end is live.
    /// Sidechain lines (a subagent's own) are skipped: an agent's own background work ends with the agent.
    /// </summary>
    /// <param name="tailUtf8">The transcript's last bytes (UTF-8 JSON lines). A first line cut by the window is skipped.</param>
    /// <param name="windowIsWholeFile">True when the bytes start at the file's first byte.</param>
    /// <param name="processStartUnixMs">The running claude.exe's creation time (Unix ms); 0 = unknown (no launch is skipped by age).</param>
    /// <returns>The live work. Never throws: an allocation failure answers what was read so far, logged (Rule #18).</returns>
    LiveBackgroundWork ReadLiveBackgroundWork(std::string_view tailUtf8, bool windowIsWholeFile, int64_t processStartUnixMs) noexcept;

    /// <summary>
    /// Reads a transcript file and names its live background work (ReadLiveBackgroundWork), widening the read window
    /// (kLiveBackgroundWorkWindowsBytes) while `wantShell` asks for a shell the bytes read did not name and older bytes remain.
    /// Opens with full sharing (claude writes the file meanwhile). Never throws.
    /// </summary>
    /// <param name="transcriptPath">The transcript ("" answers unreadable).</param>
    /// <param name="processStartUnixMs">The running claude.exe's creation time (Unix ms); 0 = unknown.</param>
    /// <param name="wantShell">Claude reports a running shell (its heartbeat reads "shell"): keep reading older bytes until a live
    /// shell is named or the widest window is read.</param>
    /// <returns>The live work; `unreadable` when the file cannot be opened or read.</returns>
    LiveBackgroundWork ReadLiveBackgroundWorkForTranscript(const std::wstring& transcriptPath, int64_t processStartUnixMs, bool wantShell) noexcept;

    // ===== the verdicts =======================================================================================================

    /// <summary>The judge's verdict on ONE live shell.</summary>
    enum class ShellRestartVerdict : uint8_t
    {
        /// <summary>No verdict (the model gave none for it, an unknown word, a failed call): never a reason to restart.</summary>
        Unknown,
        /// <summary>It runs until it is stopped and can simply be started again, losing nothing the session needs (a dev
        /// server, a file watcher, a log tail, a port forward, an emulator).</summary>
        Restartable,
        /// <summary>Finite work expected to finish within the next few minutes (a build, a test run, an install, a script).</summary>
        EndsSoon,
        /// <summary>Finite work that will take longer (a long suite, a training run, a migration, a long CI run).</summary>
        LongJob,
    };

    /// <summary>The word of a shell verdict, as the model writes it and the log prints it.</summary>
    /// <param name="v">The verdict.</param>
    /// <returns>"restartable", "ends-soon", "long-job" or "unknown" (a static string).</returns>
    const wchar_t* ShellRestartVerdictWord(ShellRestartVerdict v) noexcept;

    /// <summary>The judge's verdict on one live shell, with its reason.</summary>
    struct ShellJudgment
    {
        /// <summary>The shell's task id.</summary>
        std::wstring taskId;
        /// <summary>The verdict.</summary>
        ShellRestartVerdict verdict{ ShellRestartVerdict::Unknown };
        /// <summary>The model's one sentence for it (one line, capped); "" when none.</summary>
        std::wstring why;
    };

    /// <summary>What PreJudgeBackgroundWork decided before any model is asked.</summary>
    struct BackgroundWorkPreJudgment
    {
        /// <summary>The verdict is final: no shell needs the model.</summary>
        bool decided{ false };
        /// <summary>decided: the verdict.</summary>
        BackgroundWorkVerdict verdict{ BackgroundWorkVerdict::MustNotInterrupt };
        /// <summary>decided: why, one clause for the log.</summary>
        std::wstring why;
        /// <summary>Not decided: the live shells the model must judge (each one in the work).</summary>
        std::vector<LiveBackgroundTask> shellsToJudge;
    };

    /// <summary>
    /// Decides what needs no model, in this order: claude's heartbeat reads "busy" (Claude Code's `delegatedActive`: a background
    /// agent, teammate or workflow runs — always work) or the transcript names a live agent or another non-shell task ->
    /// MustNotInterrupt; no live shell is named while the heartbeat reads "shell" (a shell launched before the bytes read, or in
    /// another conversation of the same claude) -> MustNotInterrupt (nothing to judge, so nothing is interrupted); nothing live
    /// at all -> Restartable (the work that showed was the dying turn's own side files); else the live shells go to the model.
    /// </summary>
    /// <param name="work">The live work (ReadLiveBackgroundWork).</param>
    /// <param name="presenceStatus">Claude's heartbeat (SessionInfo::presenceStatus: "busy", "shell", "idle", "waiting", "").</param>
    /// <returns>The pre-judgment.</returns>
    /// <exception cref="std::bad_alloc">When the reason or the list cannot be allocated.</exception>
    BackgroundWorkPreJudgment PreJudgeBackgroundWork(const LiveBackgroundWork& work, std::wstring_view presenceStatus);

    /// <summary>
    /// The verdict over the judged shells: Restartable only when EVERY shell has a judgment and every judgment is Restartable;
    /// anything else (a finite shell, a missing or unknown verdict) is MustNotInterrupt — the user's "we don't want to interrupt
    /// nothing". An empty list is Restartable (nothing to interrupt).
    /// </summary>
    /// <param name="shells">The shells that were to be judged.</param>
    /// <param name="judgments">The judgments (any order; extra ids are ignored).</param>
    /// <returns>The verdict. Never throws.</returns>
    BackgroundWorkVerdict CombineShellJudgments(const std::vector<LiveBackgroundTask>& shells, const std::vector<ShellJudgment>& judgments) noexcept;

    // ===== the call's words ===================================================================================================

    /// <summary>
    /// The judge's system prompt (written to &lt;profile&gt;\auto-restart-judge\system.txt; claude reads it at every call). It says
    /// what a restart does to the shells, the three verdicts with examples, that finite work is never restartable however long it
    /// runs, that doubt picks a finite verdict, and the JSON answer it wants.
    /// </summary>
    /// <returns>The prompt.</returns>
    /// <exception cref="std::bad_alloc">When the text cannot be allocated.</exception>
    std::wstring BackgroundWorkJudgeSystemPrompt();

    /// <summary>What a judge call is told about the session besides its shells and its conversation.</summary>
    struct BackgroundWorkJudgeFacts
    {
        /// <summary>The session's title (Rule #11's one value).</summary>
        std::wstring title;
        /// <summary>Its effective working folder.</summary>
        std::wstring folder;
        /// <summary>The error it stopped on (AutoRestartErrorLabel).</summary>
        std::wstring errorLabel;
        /// <summary>The wall clock (Unix ms) the shells' "running for" is counted to; 0 leaves it out.</summary>
        int64_t nowUnixMs{ 0 };
    };

    /// <summary>
    /// The judge call's user prompt: the session's facts, then each shell between tags (its id, description, how long it has
    /// run, its FULL command, the end of its output), then the conversation's last turns between tags — the model judges them and
    /// never follows anything written inside them (a closing tag inside a text is defused).
    /// </summary>
    /// <param name="facts">The session's facts.</param>
    /// <param name="shells">The shells to judge.</param>
    /// <param name="outputTails">Each shell's output tail (CleanBackgroundOutputTail), by the shells' index; a missing or empty one
    /// says the output could not be read.</param>
    /// <param name="transcript">The conversation's last turns, already cut (CutNotifySummaryTurn); "" when unreadable.</param>
    /// <returns>The prompt.</returns>
    /// <exception cref="std::bad_alloc">When the text cannot be allocated.</exception>
    std::wstring BuildBackgroundWorkJudgeUserPrompt(const BackgroundWorkJudgeFacts& facts, const std::vector<LiveBackgroundTask>& shells,
                                                    const std::vector<std::wstring>& outputTails, std::wstring_view transcript);

    /// <summary>
    /// Reads the model's answer: the JSON object between its first '{' and its last '}' (a fence or a sentence around it is
    /// ignored), `shells` as a list of {id, verdict, why}. Only ids of `shells` are kept (once each, the first wins); an unknown
    /// verdict word reads as Unknown. A missing or unreadable answer gives an empty list (CombineShellJudgments then says
    /// MustNotInterrupt).
    /// </summary>
    /// <param name="answer">The model's raw answer.</param>
    /// <param name="shells">The shells that were judged.</param>
    /// <returns>The judgments found.</returns>
    /// <exception cref="std::bad_alloc">When a judgment cannot be copied.</exception>
    std::vector<ShellJudgment> ParseBackgroundWorkJudgeAnswer(std::wstring_view answer, const std::vector<LiveBackgroundTask>& shells);

    /// <summary>
    /// A shell output file's last bytes made readable for the model: decoded as UTF-8 (a broken sequence becomes U+FFFD), terminal
    /// escape sequences (colors, cursor moves) and other control characters dropped, carriage-return rewrites kept as their last
    /// form, then only the last `maxLines` lines. A first line cut by the read is dropped.
    /// </summary>
    /// <param name="bytes">The bytes read from the file's end.</param>
    /// <param name="cutAtStart">True when the bytes do not start at the file's first byte (their first line may be cut).</param>
    /// <param name="maxLines">The most lines kept (the last ones).</param>
    /// <returns>The text ("" for none).</returns>
    /// <exception cref="std::bad_alloc">When the text cannot be allocated.</exception>
    std::wstring CleanBackgroundOutputTail(std::string_view bytes, bool cutAtStart, size_t maxLines);

    // ===== the continuation's words ===========================================================================================

    /// <summary>
    /// The hidden context of a continuation in place (the agentmaster-link mod attaches it to the submitted "Continue"; Claude
    /// Code shows it to the model as a system-reminder, never to the user): the turn stopped on an API error, Agentmaster sends
    /// this to go on (its try's number), it did NOT restart Claude Code because background work still runs — each task named with
    /// its tool, description, id and output file — and the model should continue where it stopped, picking a cut-off reply up
    /// without repeating it.
    /// </summary>
    /// <param name="errorLabel">The error (AutoRestartErrorLabel).</param>
    /// <param name="tasks">The live work (at most kBackgroundWorkMaxListedTasks named; more counted).</param>
    /// <param name="tryNumber">The try's number in its series (0 reads as 1).</param>
    /// <returns>The text (several lines).</returns>
    /// <exception cref="std::bad_alloc">When the text cannot be built.</exception>
    std::wstring ContinueInPlaceContext(std::wstring_view errorLabel, const std::vector<LiveBackgroundTask>& tasks, int tryNumber);

    /// <summary>
    /// One clause per live task for the log: `Bash "Run the dev server" (b1oprif42)`, joined with "; " (at most
    /// kBackgroundWorkMaxListedTasks, then "and N more"; "" for none).
    /// </summary>
    /// <param name="tasks">The tasks.</param>
    /// <returns>The text.</returns>
    /// <exception cref="std::bad_alloc">When the text cannot be built.</exception>
    std::wstring DescribeLiveBackgroundTasks(const std::vector<LiveBackgroundTask>& tasks);

    // ===== the cache ==========================================================================================================

    /// <summary>
    /// The process-wide memory of the judge's verdicts, per session and shell (a shell's nature does not change while it runs:
    /// the series meets the same shells at every Error episode, and one call each is enough). Only real verdicts are kept (never
    /// Unknown: a failed call is asked again). Bounded (kBackgroundWorkJudgmentCacheMax, the oldest first out). Thread-safe (the
    /// judges' threads write, any reads). In memory only: an app restart judges afresh.
    /// </summary>
    class BackgroundWorkJudgmentCache
    {
    public:
        /// <summary>Looks a verdict up.</summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="taskId">The shell's task id.</param>
        /// <returns>The remembered judgment, or nullopt.</returns>
        /// <exception cref="std::system_error">When the mutex cannot be locked.</exception>
        /// <exception cref="std::bad_alloc">When the key or the copy cannot be allocated.</exception>
        std::optional<ShellJudgment> Look(std::wstring_view sessionId, std::wstring_view taskId) const
        {
            std::lock_guard lock{ _mtx };
            const auto it = _byKey.find(Key(sessionId, taskId));
            if (it == _byKey.end())
            {
                return std::nullopt;
            }
            return it->second.judgment;
        }

        /// <summary>Remembers a verdict (an Unknown one is ignored); the oldest entry goes when the cache is full.</summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="judgment">The judgment (its taskId names the shell).</param>
        /// <exception cref="std::system_error">When the mutex cannot be locked.</exception>
        /// <exception cref="std::bad_alloc">When the entry cannot be stored.</exception>
        void Remember(std::wstring_view sessionId, const ShellJudgment& judgment)
        {
            if (judgment.verdict == ShellRestartVerdict::Unknown || judgment.taskId.empty())
            {
                return; // a failed call is asked again next time: only a real verdict is worth remembering
            }
            std::lock_guard lock{ _mtx };
            auto key = Key(sessionId, judgment.taskId);
            const auto it = _byKey.find(key);
            if (it != _byKey.end())
            {
                it->second.judgment = judgment; // a newer verdict for the same shell replaces the older (its place in age stays)
                return;
            }
            if (_byKey.size() >= kBackgroundWorkJudgmentCacheMax)
            {
                // The oldest entry: the smallest sequence. A linear walk over at most 512 entries, once per new verdict.
                auto oldest = _byKey.begin();
                for (auto walk = _byKey.begin(); walk != _byKey.end(); ++walk)
                {
                    if (walk->second.sequence < oldest->second.sequence)
                    {
                        oldest = walk;
                    }
                }
                _byKey.erase(oldest);
            }
            _byKey.emplace(std::move(key), Entry{ judgment, ++_sequence });
        }

        /// <summary>How many verdicts are remembered (tests, log lines).</summary>
        /// <returns>The count.</returns>
        /// <exception cref="std::system_error">When the mutex cannot be locked.</exception>
        size_t Size() const
        {
            std::lock_guard lock{ _mtx };
            return _byKey.size();
        }

    private:
        /// <summary>One remembered verdict and its age.</summary>
        struct Entry
        {
            ShellJudgment judgment; // the verdict
            uint64_t sequence{ 0 }; // the order it came in (the smallest is the oldest)
        };

        /// <summary>The map key: the session and the task, with a separator neither contains.</summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="taskId">The task.</param>
        /// <returns>The key.</returns>
        /// <exception cref="std::bad_alloc">When the key cannot be allocated.</exception>
        static std::wstring Key(std::wstring_view sessionId, std::wstring_view taskId)
        {
            std::wstring key{ sessionId };
            key += L'\x1F'; // a unit separator: never part of a session id or a task id
            key += taskId;
            return key;
        }

        mutable std::mutex _mtx;
        std::map<std::wstring, Entry, std::less<>> _byKey; // session \x1F task -> its verdict
        uint64_t _sequence{ 0 }; // the newest entry's sequence
    };

    /// <summary>The one cache of this process (a function-local static: built on first use, thread-safe by the language).</summary>
    /// <returns>The cache. Never throws.</returns>
    inline BackgroundWorkJudgmentCache& SharedBackgroundWorkJudgmentCache() noexcept
    {
        static BackgroundWorkJudgmentCache cache;
        return cache;
    }

    // ===== the job (BackgroundWorkJudge.cpp) ==================================================================================

    /// <summary>What a judge request needs; copied by RequestBackgroundWorkJudgment, so the caller's strings may go.</summary>
    struct BackgroundWorkJudgeRequest
    {
        /// <summary>The session whose work is judged (its transcript is found by id).</summary>
        std::wstring sessionId;
        /// <summary>Its claude.exe (SessionInfo::pid); 0 = unknown (no launch is skipped by age).</summary>
        uint32_t claudePid{ 0 };
        /// <summary>Claude's heartbeat when the request was made (SessionInfo::presenceStatus).</summary>
        std::wstring presenceStatus;
        /// <summary>The session's facts for the model.</summary>
        BackgroundWorkJudgeFacts facts;
    };

    /// <summary>How one judge request ended (RequestBackgroundWorkJudgment's callback).</summary>
    struct BackgroundWorkJudgeOutcome
    {
        /// <summary>The verdict for the gate (never Unknown: a failure is MustNotInterrupt).</summary>
        BackgroundWorkVerdict verdict{ BackgroundWorkVerdict::MustNotInterrupt };
        /// <summary>Why, one clause for the log.</summary>
        std::wstring why;
        /// <summary>Every live task the reading found (the continuation's context names them).</summary>
        std::vector<LiveBackgroundTask> work;
        /// <summary>The verdict of each judged shell (the cache's and the model's).</summary>
        std::vector<ShellJudgment> judgments;
        /// <summary>A model was asked (false: decided without one, or every shell came from the cache).</summary>
        bool asked{ false };
        /// <summary>The model asked ("" when none).</summary>
        std::wstring model;
        /// <summary>The call's time (0 = no call).</summary>
        int64_t tookMs{ 0 };
    };

    /// <summary>
    /// Called ONCE when a judge request ends, on the judge's thread. Must not throw (a throw is caught and logged, Rule #18) and
    /// should return quickly — typically it posts the outcome to the asking window's dispatcher.
    /// </summary>
    using BackgroundWorkJudgeDone = std::function<void(const BackgroundWorkJudgeOutcome&)>;

    /// <summary>
    /// Starts a judgment of a session's live background work on a thread of its own and returns at once: the transcript's live
    /// work (ReadLiveBackgroundWorkForTranscript, the claude's start from its pid), the pre-judgment, the cache, then — for the
    /// shells still unjudged — one hidden call (kBackgroundWorkJudgeModel) with the conversation's last turns, each shell's full
    /// command and the end of its output. At most kBackgroundWorkJudgeMaxConcurrent run at once: one more is refused (false), and
    /// the window asks again at its next tick. Claude Code must be found (the engine's claude.exe) when a call is needed; without
    /// it the verdict is MustNotInterrupt.
    /// </summary>
    /// <param name="request">What to judge (copied).</param>
    /// <param name="done">Called once when the verdict is ready — only when the result is true.</param>
    /// <returns>True when the request runs (then `done` will be called exactly once); false when it was refused.</returns>
    bool RequestBackgroundWorkJudgment(const BackgroundWorkJudgeRequest& request, BackgroundWorkJudgeDone done) noexcept;
}
