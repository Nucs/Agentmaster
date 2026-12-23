// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the BACKGROUND-WORK WAKE (HOOKS.md "Background work a restart stopped — the wake"; the user's request of
// 2026-12-04: "sometimes a session will go idle while a background shell is running and when agentmaster restarts or just
// that tab restarts … it will fail because that shell no longer runs … when a session restarts (excluding forks) how do we
// recover from these").
//
// What Claude Code does (2.1.322, read from its bundle): a turn may end while background work it started still runs — a
// `run_in_background` Bash call, a Monitor watch, a background Agent — and the model waits for that work's completion
// notice to wake it. A restart ends the claude.exe that owns the work, and the resumed claude's own scan (`Ri` / `Vn` / `Mi`)
// finds tasks with no completion record and queues, for each, a task notification whose summary ends
// "… didn't finish before the previous session ended" — with `shouldQuery: false`. The notice is written into the
// transcript (a `queue-operation` enqueue line, then a transcript-only user line once the session is idle), but NOTHING
// wakes the model: the session sits idle until someone types (the user's 12-04 fleet: hours, up to 73 h).
//
// What Agentmaster does about it (the user's picks of 2026-12-04):
//   * Only after a start Agentmaster made on the session's OWN conversation — a reopened window's tab, a Resume, a Restart,
//     a deactivated tab entered again — never a fork (its source still runs the work), never a re-fork, never an attach.
//   * Only for work its LAST turn started (the "I'll wait for it" case): the stopped tasks the notices name, launched after
//     the last real prompt. Older work (a server started turns ago) leaves the notice for the user's next message.
//   * Only when the resumed claude went on with nothing by itself (no continued turn absorbed the notice, nobody typed), and
//     the last turn ENDED (the user's Esc or a cut-off turn are other features' business).
//   * The wake is the word "Resume", submitted by the bundled agentmaster-link mod through `$.prompt.submit` (the model
//     reads it framed as the plugin's message, not the user's words), with what stopped as hidden context the model reads
//     as a system-reminder ("prompt.submit hook additional context: …") — the user's "consider system-reminder".
//
// This header: the pure half (the reading of a transcript tail, the context's words, the link command and its result) —
// harness-tested (tests_bgwake.cpp). BackgroundWorkWake.cpp: the file reads. The per-window watch that arms, waits and
// sends is TerminalPage.AgentBgWake.cpp.

#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "Json.h"

namespace Agentmaster
{
    // ===== the constants ======================================================================================================

    /// <summary>
    /// The phrase every resume-time "stopped" notice of Claude Code ends its summary with (`ot()` in its bundle: shells,
    /// agents, workflows, one or many). The wake's only evidence that a restart stopped background work: Claude Code's own
    /// verdict, never Agentmaster's guess of its scan.
    /// </summary>
    inline constexpr std::wstring_view kStoppedWorkNoticePhrase = L"didn't finish before the previous session ended";

    /// <summary>
    /// The task-id prefix of Claude Code's aggregate notices ("__orphan_summary__:shell"): an internal scan marker, never a
    /// task. Skipped when the notice's ids are read.
    /// </summary>
    inline constexpr std::wstring_view kOrphanSummaryMarkerPrefix = L"__orphan_summary";

    /// <summary>
    /// The text the wake submits — what the user sees in the tab ("Prompt from the agentmaster-link plugin: Resume") and the
    /// model reads framed as the plugin's message. The user's own word for it (their note on the design question, 2026-12-04).
    /// The details ride as hidden context (BackgroundWakeContext), never in this text.
    /// </summary>
    inline constexpr std::wstring_view kBackgroundWakePromptText = L"Resume";

    /// <summary>The session link command kind the agentmaster-link mod (0.2.0+) runs with `$.prompt.submit`.</summary>
    inline constexpr std::wstring_view kBackgroundWakeLinkKind = L"submit";

    /// <summary>
    /// How much earlier than the recorded start a notice's own stamp may be and still count as the new claude's (ms). The
    /// start is stamped when the tab's connection starts, before claude.exe exists, so a real notice is always later; the
    /// slack only absorbs a clock read in another order or a coarse stamp. A notice older than this belongs to an earlier
    /// start and was the user's to answer.
    /// </summary>
    inline constexpr int64_t kBackgroundWakeNoticeSlackMs = 5'000;

    /// <summary>
    /// The first, cheap read (bytes from the transcript's end): Claude Code writes its notices within seconds of the resume,
    /// at the end of the file, so a watch waiting for them reads only this much (and only when the file grew).
    /// </summary>
    inline constexpr uint64_t kBackgroundWakeNoticeWindowBytes = 256ull * 1024;

    /// <summary>
    /// The read windows of the full reading (bytes from the end), widened while the last turn's first prompt is not in the
    /// window: a last turn longer than the largest one leaves its oldest launches unseen (they then count as older work — the
    /// conservative side: no wake).
    /// </summary>
    inline constexpr uint64_t kBackgroundWakeReadWindowsBytes[] = { 2ull * 1024 * 1024, 8ull * 1024 * 1024, 32ull * 1024 * 1024 };

    /// <summary>The longest description or command a stopped task carries into the context (characters).</summary>
    inline constexpr size_t kBackgroundWakeFieldCap = 200;

    /// <summary>The most stopped tasks the context names one by one; more are counted ("and N more").</summary>
    inline constexpr size_t kBackgroundWakeMaxListedTasks = 12;

    // ===== what a reading finds ===============================================================================================

    /// <summary>What kind of background work a stopped task was (the tool that launched it).</summary>
    enum class StoppedWorkKind : uint8_t
    {
        Unknown, // the notice named it, but its launch was not read (an aggregate notice's id with no launch in the window)
        Shell, // Bash with run_in_background (toolUseResult.backgroundTaskId)
        Monitor, // a Monitor watch (toolUseResult.taskId)
        Agent, // a background Agent (toolUseResult.agentId)
        Other, // another tool that hands back a task id (a workflow, a future tool)
    };

    /// <summary>One piece of background work Claude Code reported stopped at the resume, launched in the session's last turn.</summary>
    struct StoppedBackgroundTask
    {
        /// <summary>Claude Code's task id (the notice's &lt;task-id&gt;, the launch's backgroundTaskId / taskId / agentId).</summary>
        std::wstring taskId;
        /// <summary>The kind, from the launch's tool and result.</summary>
        StoppedWorkKind kind{ StoppedWorkKind::Unknown };
        /// <summary>The launching tool's name ("Bash", "Monitor", "Agent", …); "" when the launch was not read.</summary>
        std::wstring tool;
        /// <summary>The call's own `description` (a few words), capped; "" when it gave none.</summary>
        std::wstring description;
        /// <summary>Bash / Monitor: the command's first line, capped; "" for an agent.</summary>
        std::wstring command;
        /// <summary>Where its output went (the launch's "Output is being written to: …", or the stopped claude's own
        /// &lt;output-file&gt;); "" when neither said.</summary>
        std::wstring outputFile;
    };

    /// <summary>What a reading of the transcript says about waking the session.</summary>
    enum class BackgroundWakeVerdict : uint8_t
    {
        /// <summary>No notice from the claude started after the watch's start yet: keep waiting (until the watch gives up).</summary>
        WaitForNotice,
        /// <summary>Send the wake: the notices name work the last turn started, and nothing went on since.</summary>
        Wake,
        /// <summary>Every stopped task was started before the last turn (or its launch is not in the widest window).</summary>
        NothingFromLastTurn,
        /// <summary>A turn ran after the notice (a continued turn absorbed it, a queued prompt went): the model has read it.</summary>
        TurnRan,
        /// <summary>A prompt came after the notice (the user typed, a peer wrote): it carries the notice to the model.</summary>
        UserTookOver,
        /// <summary>The user interrupted the last turn (Esc): what it started stays stopped.</summary>
        LastTurnInterrupted,
        /// <summary>The last turn did not end (cut off mid-step, or it died on an API error): Claude Code's continuation, the
        /// cut-off reader and the automatic restart own it.</summary>
        LastTurnUnfinished,
        /// <summary>The transcript could not be found or read.</summary>
        NoTranscript,
    };

    /// <summary>The outcome of one reading (PlanBackgroundWake).</summary>
    struct BackgroundWakePlan
    {
        /// <summary>The verdict.</summary>
        BackgroundWakeVerdict verdict{ BackgroundWakeVerdict::WaitForNotice };
        /// <summary>One clause for the log: why this verdict.</summary>
        std::wstring reason;
        /// <summary>Wake: the stopped work the last turn started, in launch order. Empty for every other verdict.</summary>
        std::vector<StoppedBackgroundTask> tasks;
        /// <summary>Every task id the new claude's notices named (the log), the aggregate's scan markers left out.</summary>
        std::vector<std::wstring> noticeTaskIds;
        /// <summary>The first such notice's own stamp (Unix ms); 0 while none was found.</summary>
        int64_t noticeUnixMs{ 0 };
        /// <summary>
        /// The reading needs a wider window: the notice is there, but the last turn's first prompt is not inside the bytes
        /// read (the IO wrapper reads again, wider). Never set for a whole-file read.
        /// </summary>
        bool needsMoreHistory{ false };
    };

    // ===== the pure readers ===================================================================================================

    /// <summary>
    /// Whether a task notification's text is one of Claude Code's resume-time "stopped" notices, and the task ids it names.
    /// </summary>
    /// <param name="notificationText">The notice as the transcript holds it (a queue-operation's `content`, a user line's
    /// text): `&lt;task-notification&gt; &lt;task-id&gt;…&lt;/task-id&gt; … &lt;summary&gt;… didn't finish before the previous session
    /// ended&lt;/summary&gt; …`.</param>
    /// <param name="taskIds">Receives the ids in the notice's order, scan markers (kOrphanSummaryMarkerPrefix) left out.</param>
    /// <returns>True for such a notice (even one whose ids are all markers); false for any other text (a completion, an
    /// agent's "was restarted after the previous session ended", a Monitor event).</returns>
    /// <exception cref="std::bad_alloc">When an id cannot be copied.</exception>
    bool ReadStoppedWorkNotice(std::wstring_view notificationText, std::vector<std::wstring>& taskIds);

    /// <summary>
    /// Reads a transcript tail and decides the wake (see BackgroundWakeVerdict). The rules, in order:
    ///   1. The first stopped-work notice enqueued at or after `startedAtUnixMs - kBackgroundWakeNoticeSlackMs` marks the new
    ///      claude (N); without one: WaitForNotice. Every such notice at or after N adds its ids.
    ///   2. After N, an assistant line, a notice absorbed into a turn (a `queued_command` attachment, a queue `remove` of it)
    ///      means a turn ran: TurnRan; a real prompt means UserTookOver.
    ///   3. Before N, the last conversation line says how the last turn ended: the user's interrupt -> LastTurnInterrupted; a
    ///      tool call or result in flight, a shutdown cut, an API error -> LastTurnUnfinished.
    ///   4. The last real prompt before N starts the last turn (task notifications, meta lines, command echoes and the compact
    ///      summary do not); not in the window and the window is not the whole file -> needsMoreHistory.
    ///   5. The notices' tasks launched after that prompt (a tool result carrying the id, or the notice's &lt;tool-use-id&gt;)
    ///      are the wake's; none -> NothingFromLastTurn; else Wake.
    /// </summary>
    /// <param name="tailUtf8">The transcript's last bytes (UTF-8 JSON lines). A first line cut by the window is skipped.</param>
    /// <param name="windowIsWholeFile">True when the bytes start at the file's first byte (nothing is cut, and rule 4 never
    /// asks for more).</param>
    /// <param name="startedAtUnixMs">When the watched start began (Unix ms): the tab's connection start, or the restart.</param>
    /// <returns>The plan. Never throws: an allocation failure answers NoTranscript with the reason.</returns>
    BackgroundWakePlan PlanBackgroundWake(std::string_view tailUtf8, bool windowIsWholeFile, int64_t startedAtUnixMs) noexcept;

    /// <summary>
    /// The hidden context the wake hands the model (the agentmaster-link mod attaches it to the submitted "Resume"; Claude
    /// Code shows it to the model as a system-reminder and never to the user). It says the restart stopped the work, names
    /// each task (its tool, description, id and output file), and asks the model to read what each got done, start again
    /// what its work still waits on and carry on — or say so and stop when none of it is needed.
    /// </summary>
    /// <param name="tasks">The stopped work (BackgroundWakePlan::tasks); at most kBackgroundWakeMaxListedTasks are listed.</param>
    /// <param name="seam">How the session's claude came back: "resume" (a reopened window's tab or a resume: one launch path,
    /// which cannot tell them apart), "restart", "deactivate" (anything else reads as a restart).</param>
    /// <returns>The text (several lines).</returns>
    /// <exception cref="std::bad_alloc">When the text cannot be built.</exception>
    std::wstring BackgroundWakeContext(const std::vector<StoppedBackgroundTask>& tasks, std::wstring_view seam);

    /// <summary>
    /// The session link command that submits the wake: `{"kind":"submit","text":…,"context":[…]}` (SessionLinkServer::Run
    /// adds its "id"). The mod submits `text` through `$.prompt.submit` and attaches `context` from its own prompt.submit hook.
    /// </summary>
    /// <param name="text">The visible text (kBackgroundWakePromptText).</param>
    /// <param name="context">The hidden context; "" sends none.</param>
    /// <returns>The command object.</returns>
    /// <exception cref="std::bad_alloc">When the object cannot be built.</exception>
    json::Value BackgroundWakeLinkCommand(std::wstring_view text, std::wstring_view context);

    /// <summary>What the mod answered to a submit command.</summary>
    struct BackgroundWakeSubmitAnswer
    {
        /// <summary>The prompt entered the session (its turn started, or it waits behind a running one).</summary>
        bool submitted{ false };
        /// <summary>Not submitted: the mod's reason ("dropped" by a hook, "unknown-command" from a mod older than 0.2.0,
        /// "mod-error", "bad-command"); "" when submitted.</summary>
        std::wstring reason;
        /// <summary>Not submitted: the detail (a hook's drop text, an error message); "" otherwise.</summary>
        std::wstring error;
    };

    /// <summary>Reads the mod's result object of a submit command.</summary>
    /// <param name="result">The result as posted (`{isSubmitted, reason?, error?}`); anything else reads as not submitted.</param>
    /// <returns>The answer.</returns>
    /// <exception cref="std::bad_alloc">When the strings cannot be copied.</exception>
    BackgroundWakeSubmitAnswer ReadBackgroundWakeSubmitResult(const json::Value& result);

    /// <summary>The log word for a verdict ("wait", "wake", "older work", "a turn ran", …).</summary>
    /// <param name="verdict">The verdict.</param>
    /// <returns>A static string.</returns>
    const wchar_t* BackgroundWakeVerdictWord(BackgroundWakeVerdict verdict) noexcept;

    /// <summary>The log / context word for a kind ("Bash", "Monitor", "agent", …).</summary>
    /// <param name="kind">The kind.</param>
    /// <returns>A static string.</returns>
    const wchar_t* StoppedWorkKindWord(StoppedWorkKind kind) noexcept;

    /// <summary>
    /// One line per stopped task for the log: `Bash "Wait …" (task beohybq90)`, joined with "; " (no output paths: the log
    /// names what stopped, the context says where its output is).
    /// </summary>
    /// <param name="tasks">The tasks.</param>
    /// <returns>The text ("" for none).</returns>
    /// <exception cref="std::bad_alloc">When the text cannot be built.</exception>
    std::wstring DescribeStoppedTasks(const std::vector<StoppedBackgroundTask>& tasks);

    // ===== the file reads (BackgroundWorkWake.cpp) =============================================================================

    /// <summary>
    /// The transcript's size now (the watch's change gate: it reads again only when the file grew). Never throws.
    /// </summary>
    /// <param name="transcriptPath">The transcript.</param>
    /// <returns>Its size in bytes, or -1 when it cannot be read.</returns>
    int64_t BackgroundWakeTranscriptSize(const std::wstring& transcriptPath) noexcept;

    /// <summary>
    /// Reads the transcript and plans the wake: first the notice window — the common "no notice yet" answer costs that one
    /// read —, then the read windows until the last turn's first prompt is inside one (kBackgroundWakeReadWindowsBytes). Opens
    /// with full sharing (claude writes the file meanwhile). Never throws.
    /// </summary>
    /// <param name="transcriptPath">The transcript ("" answers NoTranscript).</param>
    /// <param name="startedAtUnixMs">When the watched start began (Unix ms).</param>
    /// <param name="noticeWindowBytes">How far back the first read reaches: at least kBackgroundWakeNoticeWindowBytes, at most
    /// the widest read window. ⚠ A watch that reads again must pass what the file grew since its FIRST read plus the notice
    /// window: a session that goes on writing after the notice (a continued turn's request copies run to megabytes) would
    /// otherwise push the notice out of a fixed tail, and the verdict would stay "no notice yet" (found on the PC's own
    /// transcripts, 2026-12-04).</param>
    /// <returns>The plan; NoTranscript when the file cannot be opened or read.</returns>
    BackgroundWakePlan PlanBackgroundWakeForTranscript(const std::wstring& transcriptPath, int64_t startedAtUnixMs, uint64_t noticeWindowBytes = kBackgroundWakeNoticeWindowBytes) noexcept;
}
