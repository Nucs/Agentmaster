// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster M5 — HOOKS.md "Background work a restart stopped — the wake" (BackgroundWorkWake.h / .cpp):
//   1. Claude Code's resume-time "stopped" notices: one shell, the aggregate (its scan marker left out), an agent; what is
//      not one (the stopped claude's own "was stopped", a completion, an agent restarted, a Monitor event);
//   2. the reading of a tail: the user's 12-04 case (proxmox abbe55db, a background wait loop the turn ended on) wakes; every
//      rule that keeps it asleep, each on its own: no notice yet, an earlier start's notice, a turn after the notice (four
//      shapes, one written ABOVE the notice), a prompt after it, the user's Esc, a turn cut mid-step or on an API error, work
//      older than the last turn; and what does not end the last turn (a task notification's wake, Claude Code's meta
//      continuation, the compact summary); a previous wake ("Resume", a plugin prompt) does;
//   3. the kinds and their words: a Monitor watch, an aggregate of two shells in launch order, a background agent, the
//      output file from the result text or the stopped claude's own notice;
//   4. the windows: a cut first line, a last turn longer than the window (needsMoreHistory), the file reads with their
//      widening, the skipped request copies, a missing file;
//   5. the context, the link command and the mod's answers.
// TerminalPage.AgentBgWake.cpp (the watch, the rest, the send) is the live check (flows/06-interrupted-work.md INT-13).

#include "m5_tests.h"

#include <filesystem>
#include <fstream>
#include <string>

#include "../BackgroundWorkWake.h"

namespace
{
    // ---- line builders: the shapes Claude Code 2.1.322 writes (read off the user's own transcripts, 2026-12-04) ----

    /// <summary>A JSON string's body for `s` (quotes, backslashes and newlines escaped).</summary>
    std::string J(const std::string& s)
    {
        std::string out;
        for (const char c : s)
        {
            if (c == '"' || c == '\\')
            {
                out += '\\';
                out += c;
            }
            else if (c == '\n')
            {
                out += "\\n";
            }
            else
            {
                out += c;
            }
        }
        return out;
    }

    /// <summary>A typed prompt (no origin: the older strata) — a turn's start.</summary>
    std::string Prompt(const std::string& uuid, const std::string& ts, const std::string& text)
    {
        return R"({"parentUuid":null,"isSidechain":false,"type":"user","message":{"role":"user","content":")" + J(text) + R"("},"uuid":")" + uuid + R"(","timestamp":")" + ts + "\"}\n";
    }

    /// <summary>A plugin's prompt (a previous wake: origin plugin) — a turn's start too.</summary>
    std::string PluginPrompt(const std::string& uuid, const std::string& ts, const std::string& text)
    {
        return R"({"parentUuid":"p","isSidechain":false,"type":"user","message":{"role":"user","content":")" + J(text) + R"("},"origin":{"kind":"plugin","name":"agentmaster-link"},"uuid":")" + uuid + R"(","timestamp":")" + ts + "\"}\n";
    }

    /// <summary>Claude Code's own meta continuation prompt — never a turn's start.</summary>
    std::string MetaContinue(const std::string& uuid, const std::string& ts)
    {
        return R"({"parentUuid":"p","isSidechain":false,"type":"user","message":{"role":"user","content":[{"type":"text","text":"Continue from where you left off."}]},"isMeta":true,"uuid":")" + uuid + R"(","timestamp":")" + ts + "\"}\n";
    }

    /// <summary>An assistant row with one tool call (its input given as JSON text).</summary>
    std::string Call(const std::string& uuid, const std::string& ts, const std::string& toolUseId, const std::string& name, const std::string& inputJson)
    {
        return R"({"parentUuid":"p","isSidechain":false,"message":{"model":"m","id":"msg_)" + uuid + R"(","type":"message","role":"assistant","content":[{"type":"tool_use","id":")" + toolUseId + R"(","name":")" + name + R"(","input":)" + inputJson + R"(}],"stop_reason":"tool_use"},"type":"assistant","uuid":")" + uuid + R"(","timestamp":")" + ts + "\"}\n";
    }

    /// <summary>A tool result row (its toolUseResult given as JSON text, "" for none).</summary>
    std::string Result(const std::string& uuid, const std::string& ts, const std::string& toolUseId, const std::string& text, const std::string& turJson)
    {
        std::string s = R"({"parentUuid":"p","isSidechain":false,"type":"user","message":{"role":"user","content":[{"tool_use_id":")" + toolUseId + R"(","type":"tool_result","content":")" + J(text) + R"(","is_error":false}]},"uuid":")" + uuid + R"(","timestamp":")" + ts + "\"";
        if (!turJson.empty())
        {
            s += R"(,"toolUseResult":)" + turJson;
        }
        return s + "}\n";
    }

    /// <summary>An assistant reply that ends the turn.</summary>
    std::string Reply(const std::string& uuid, const std::string& ts, const std::string& text)
    {
        return R"({"parentUuid":"p","isSidechain":false,"message":{"model":"m","id":"msg_)" + uuid + R"(","type":"message","role":"assistant","content":[{"type":"text","text":")" + J(text) + R"("}],"stop_reason":"end_turn"},"type":"assistant","uuid":")" + uuid + R"(","timestamp":")" + ts + "\"}\n";
    }

    /// <summary>An API error reply (a turn that died on the API).</summary>
    std::string ApiError(const std::string& uuid, const std::string& ts)
    {
        return R"({"parentUuid":"p","isSidechain":false,"message":{"model":"<synthetic>","id":"x","type":"message","role":"assistant","content":[{"type":"text","text":"API Error: Overloaded"}],"stop_reason":"stop_sequence"},"isApiErrorMessage":true,"type":"assistant","uuid":")" + uuid + R"(","timestamp":")" + ts + "\"}\n";
    }

    /// <summary>A queue-operation line (enqueue / remove / dequeue) with its content.</summary>
    std::string QueueOp(const std::string& op, const std::string& ts, const std::string& content)
    {
        return R"({"type":"queue-operation","operation":")" + op + R"(","timestamp":")" + ts + R"(","sessionId":"s","content":")" + J(content) + "\"}\n";
    }

    /// <summary>The transcript-only delivery of a notice once the session is idle (origin task-notification).</summary>
    std::string NoticeDelivered(const std::string& uuid, const std::string& ts, const std::string& content)
    {
        return R"({"parentUuid":"p","isSidechain":false,"type":"user","message":{"role":"user","content":")" + J(content) + R"("},"origin":{"kind":"task-notification"},"promptSource":"system","queueTranscriptOnly":true,"uuid":")" + uuid + R"(","timestamp":")" + ts + "\"}\n";
    }

    /// <summary>A queued_command attachment carrying a notice into a running turn.</summary>
    std::string NoticeAttached(const std::string& uuid, const std::string& ts, const std::string& content)
    {
        return R"({"parentUuid":"p","isSidechain":false,"attachment":{"type":"queued_command","prompt":")" + J(content) + R"(","commandMode":"task-notification"},"type":"attachment","uuid":")" + uuid + R"(","timestamp":")" + ts + "\"}\n";
    }

    /// <summary>Bookkeeping that carries no conversation.</summary>
    std::string Bookkeeping(const std::string& ts)
    {
        return R"({"type":"system","subtype":"stop_hook_summary","timestamp":")" + ts + R"(","uuid":"sys1","parentUuid":"p","isSidechain":false})" "\n";
    }

    /// <summary>Claude Code's resume-time notice for ONE shell (its own words).</summary>
    std::string StoppedShellNotice(const std::string& taskId, const std::string& toolUseId)
    {
        return "<task-notification>\n<task-id>" + taskId + "</task-id>\n<tool-use-id>" + toolUseId +
               "</tool-use-id>\n<status>stopped</status>\n<summary>Background shell command didn't finish before the previous session ended</summary>\n"
               "<note>No completion record was found for it in the previous session. Check the output file for partial results before assuming it completed.</note>\n</task-notification>";
    }

    /// <summary>The aggregate notice for several shells (with Claude Code's scan marker).</summary>
    std::string StoppedShellsNotice(const std::string& a, const std::string& b)
    {
        return "<task-notification>\n<task-id>" + a + "</task-id>\n<task-id>" + b +
               "</task-id>\n<task-id>__orphan_summary__:shell</task-id>\n<status>stopped</status>\n<summary>2 background shell command tasks didn't finish before the previous session ended. Task ids: " +
               a + ", " + b + ".</summary>\n<note>They have been marked stopped.</note>\n</task-notification>";
    }

    /// <summary>The notice for one background agent.</summary>
    std::string StoppedAgentNotice(const std::string& agentId, const std::string& description)
    {
        return "<task-notification>\n<task-id>" + agentId + "</task-id>\n<status>stopped</status>\n<summary>Background agent \"" + description +
               "\" didn't finish before the previous session ended</summary>\n<note>Resume it by sending it a message.</note>\n</task-notification>";
    }

    /// <summary>The stopped claude's own exit notice (status killed) — never delivered, so no completion record.</summary>
    std::string KilledNotice(const std::string& taskId, const std::string& toolUseId, const std::string& outputFile, const std::string& description)
    {
        return "<task-notification>\n<task-id>" + taskId + "</task-id>\n<tool-use-id>" + toolUseId + "</tool-use-id>\n<output-file>" + outputFile +
               "</output-file>\n<status>killed</status>\n<summary>Background command \"" + description + "\" was stopped</summary>\n</task-notification>";
    }

    /// <summary>The user's 12-04 case up to the turn's end: a prompt, the background wait loop, its result, the reply.</summary>
    std::string WaitLoopTurn()
    {
        std::string s;
        s += Prompt("u1", "2026-12-04T10:55:00.000Z", "Write the retirement plan, with the research table when worker1 finishes.");
        s += Call("a1", "2026-12-04T11:00:14.000Z", "toolu_wait", "Bash",
                  R"({"command":"end=$((SECONDS+9000)); while [ $SECONDS -lt $end ]; do sleep 60; done","description":"Wait in the background until worker1's research evaluation finishes","run_in_background":true})");
        s += Result("r1", "2026-12-04T11:00:15.403Z", "toolu_wait",
                    "Command running in background with ID: beohybq90. Output is being written to: C:\\T\\tasks\\beohybq90.output. You will be notified when it completes.",
                    R"({"stdout":"","stderr":"","interrupted":false,"backgroundTaskId":"beohybq90"})");
        s += Reply("a2", "2026-12-04T11:09:02.656Z", "The plan is written; the background watcher will bring me back to insert the table.");
        s += Bookkeeping("2026-12-04T11:09:03.107Z");
        return s;
    }

    constexpr const char* kKilledTs = "2026-12-04T11:15:58.436Z"; // the stopped claude's exit
    constexpr const char* kNoticeTs = "2026-12-04T11:16:09.688Z"; // the new claude's notice
    constexpr const char* kDeliveredTs = "2026-12-04T11:16:13.354Z";

    /// <summary>The watched start (the tab's connection start, a few seconds before the new claude's notice).</summary>
    int64_t Start()
    {
        return ParseTranscriptTimestamp(L"2026-12-04T11:16:05.000Z");
    }

    /// <summary>The whole user's case: the turn, the killed exit notice, the new claude's notice, its idle delivery.</summary>
    std::string UserCase()
    {
        std::string s = WaitLoopTurn();
        s += QueueOp("enqueue", kKilledTs, KilledNotice("beohybq90", "toolu_wait", "C:\\T\\tasks\\beohybq90.output", "Wait in the background until worker1's research evaluation finishes"));
        s += QueueOp("enqueue", kNoticeTs, StoppedShellNotice("beohybq90", "toolu_wait"));
        s += QueueOp("dequeue", "2026-12-04T11:16:13.346Z", "");
        s += NoticeDelivered("d1", kDeliveredTs, StoppedShellNotice("beohybq90", "toolu_wait"));
        return s;
    }

    /// <summary>The run's scratch folder for the file reads (inside the harness's scratch profile).</summary>
    std::filesystem::path ScratchDir()
    {
        auto dir = std::filesystem::path{ AgentmasterStateDir() } / L"bg-wake";
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        return dir;
    }

    /// <summary>Writes `bytes` to `p` (truncating).</summary>
    void WriteBytes(const std::filesystem::path& p, const std::string& bytes)
    {
        std::ofstream f(p, std::ios::binary | std::ios::trunc);
        f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
}

void TestBackgroundWorkWake()
{
    std::wprintf(L"Background-work wake (BackgroundWorkWake.h, HOOKS.md \"Background work a restart stopped\"):\n");

    // ---- 1. the notices ------------------------------------------------------------------------------------------------
    {
        std::vector<std::wstring> ids;
        CHECK(ReadStoppedWorkNotice(L"<task-notification>\n<task-id>beohybq90</task-id>\n<tool-use-id>t</tool-use-id>\n<status>stopped</status>\n<summary>Background shell command didn't finish before the previous session ended</summary>\n</task-notification>", ids) &&
                  (ids == std::vector<std::wstring>{ L"beohybq90" }),
              "bgwake: one shell's notice names its task");
        CHECK(ReadStoppedWorkNotice(L"<task-notification>\n<task-id>b83z6s6xn</task-id>\n<task-id>bofw7wabh</task-id>\n<task-id>__orphan_summary__:shell</task-id>\n<status>stopped</status>\n<summary>2 background shell command tasks didn't finish before the previous session ended. Task ids: b83z6s6xn, bofw7wabh.</summary>\n</task-notification>", ids) &&
                  (ids == std::vector<std::wstring>{ L"b83z6s6xn", L"bofw7wabh" }),
              "bgwake: the aggregate names both tasks, its scan marker left out");
        CHECK(ReadStoppedWorkNotice(L"<task-notification>\n<task-id>aff97016310f11697</task-id>\n<status>stopped</status>\n<summary>Background agent \"Find it\" didn't finish before the previous session ended</summary>\n</task-notification>", ids) &&
                  (ids == std::vector<std::wstring>{ L"aff97016310f11697" }),
              "bgwake: an agent's notice names the agent");
        CHECK(!ReadStoppedWorkNotice(L"<task-notification>\n<task-id>beohybq90</task-id>\n<status>killed</status>\n<summary>Background command \"Wait\" was stopped</summary>\n</task-notification>", ids) && ids.empty(),
              "bgwake: the stopped claude's own exit notice is not one (it is never delivered)");
        CHECK(!ReadStoppedWorkNotice(L"<task-notification>\n<task-id>x</task-id>\n<status>completed</status>\n<summary>Background command \"build\" completed (exit code 0)</summary>\n</task-notification>", ids),
              "bgwake: a completion is not one");
        CHECK(!ReadStoppedWorkNotice(L"<task-notification>\n<task-id>x</task-id>\n<summary>Background agent \"Find it\" was restarted after the previous session ended</summary>\n</task-notification>", ids),
              "bgwake: an agent Claude Code restarted itself is not one (its completion wakes the model)");
        CHECK(!ReadStoppedWorkNotice(L"didn't finish before the previous session ended", ids), "bgwake: the phrase outside a task notification is not one");
    }

    // ---- 2. the user's case wakes, and every rule that keeps it asleep --------------------------------------------------
    {
        const std::string tail = UserCase();
        const auto plan = PlanBackgroundWake(tail, true, Start());
        CHECK(plan.verdict == BackgroundWakeVerdict::Wake, "bgwake: the 12-04 case (a wait loop the turn ended on, stopped by the swap) wakes");
        CHECK(plan.tasks.size() == 1 && plan.tasks[0].taskId == L"beohybq90" && plan.tasks[0].kind == StoppedWorkKind::Shell && plan.tasks[0].tool == L"Bash",
              "bgwake: ...naming the Bash task");
        CHECK(!plan.tasks.empty() && plan.tasks[0].description == L"Wait in the background until worker1's research evaluation finishes",
              "bgwake: ...with the call's own description");
        CHECK(!plan.tasks.empty() && plan.tasks[0].outputFile == L"C:\\T\\tasks\\beohybq90.output", "bgwake: ...and the output file its result named");
        CHECK(!plan.tasks.empty() && plan.tasks[0].command.rfind(L"end=$((SECONDS+9000))", 0) == 0, "bgwake: ...and the command's first line");
        CHECK(plan.noticeUnixMs == ParseTranscriptTimestamp(L"2026-12-04T11:16:09.688Z") && (plan.noticeTaskIds == std::vector<std::wstring>{ L"beohybq90" }),
              "bgwake: the notice's stamp and ids are reported");
        CHECK(!plan.needsMoreHistory, "bgwake: a whole file never asks for more");

        // No notice yet: only the turn and the stopped claude's exit line.
        std::string noNotice = WaitLoopTurn() + QueueOp("enqueue", kKilledTs, KilledNotice("beohybq90", "toolu_wait", "C:\\T\\o", "Wait"));
        CHECK(PlanBackgroundWake(noNotice, true, Start()).verdict == BackgroundWakeVerdict::WaitForNotice, "bgwake: before the new claude's notice it waits");
        // An earlier start's notice (stamped before this start, less the slack).
        CHECK(PlanBackgroundWake(tail, true, ParseTranscriptTimestamp(L"2026-12-04T11:20:00.000Z")).verdict == BackgroundWakeVerdict::WaitForNotice,
              "bgwake: a notice from before the watched start is not this start's (an earlier restart's, left to the user)");
        CHECK(PlanBackgroundWake(tail, true, ParseTranscriptTimestamp(L"2026-12-04T11:16:13.000Z")).verdict == BackgroundWakeVerdict::Wake,
              "bgwake: ...but one stamped within the slack before the start still counts");

        // A turn after the notice: four shapes.
        CHECK(PlanBackgroundWake(tail + Reply("a9", "2026-12-04T11:16:20.000Z", "Re-running the wait."), true, Start()).verdict == BackgroundWakeVerdict::TurnRan,
              "bgwake: an assistant line after the notice: a turn ran (the model read it)");
        CHECK(PlanBackgroundWake(WaitLoopTurn() + QueueOp("enqueue", kNoticeTs, StoppedShellNotice("beohybq90", "toolu_wait")) +
                                     QueueOp("remove", "2026-12-04T11:16:12.000Z", StoppedShellNotice("beohybq90", "toolu_wait")),
                                 true, Start())
                      .verdict == BackgroundWakeVerdict::TurnRan,
              "bgwake: a queue remove of the notice (absorbed mid-turn): a turn ran");
        CHECK(PlanBackgroundWake(WaitLoopTurn() + QueueOp("enqueue", kNoticeTs, StoppedShellNotice("beohybq90", "toolu_wait")) +
                                     NoticeAttached("at1", "2026-12-04T11:16:12.000Z", StoppedShellNotice("beohybq90", "toolu_wait")),
                                 true, Start())
                      .verdict == BackgroundWakeVerdict::TurnRan,
              "bgwake: the notice attached to a turn (queued_command): a turn ran");
        {
            // The out-of-order write (12-01's d200c5ad): the new claude's continuation reply sits ABOVE its notice in the file.
            std::string s = WaitLoopTurn();
            s += Reply("a8", "2026-12-04T11:16:11.000Z", "Continuing.");
            s += QueueOp("enqueue", kNoticeTs, StoppedShellNotice("beohybq90", "toolu_wait"));
            CHECK(PlanBackgroundWake(s, true, Start()).verdict == BackgroundWakeVerdict::TurnRan,
                  "bgwake: a reply stamped after the notice but written above it: a turn ran");
        }
        CHECK(PlanBackgroundWake(tail + Prompt("u9", "2026-12-04T11:16:30.000Z", "what happened?"), true, Start()).verdict == BackgroundWakeVerdict::UserTookOver,
              "bgwake: a prompt after the notice: the user took over (it carries the notice)");
        CHECK(PlanBackgroundWake(tail + MetaContinue("m9", "2026-12-04T11:16:30.000Z"), true, Start()).verdict == BackgroundWakeVerdict::Wake,
              "bgwake: Claude Code's meta continuation line alone is no prompt");
    }

    // ---- 2b. how the last turn ended --------------------------------------------------------------------------------------
    {
        const std::string notice = QueueOp("enqueue", kNoticeTs, StoppedShellNotice("beohybq90", "toolu_wait"));
        std::string turn = WaitLoopTurn();
        // The user's Esc after the launch.
        std::string esc = Prompt("u1", "2026-12-04T10:55:00.000Z", "go") +
                          Call("a1", "2026-12-04T11:00:14.000Z", "toolu_wait", "Bash", R"({"command":"sleep 900","description":"Wait","run_in_background":true})") +
                          Result("r1", "2026-12-04T11:00:15.000Z", "toolu_wait", "Command running in background with ID: beohybq90.", R"({"backgroundTaskId":"beohybq90"})") +
                          Prompt("u2", "2026-12-04T11:00:20.000Z", "[Request interrupted by user]");
        CHECK(PlanBackgroundWake(esc + notice, true, Start()).verdict == BackgroundWakeVerdict::LastTurnInterrupted, "bgwake: the user's Esc keeps what the turn started stopped");
        // Cut after a tool result (a mid-turn restart: Claude Code's continuation owns it).
        std::string cut = Prompt("u1", "2026-12-04T10:55:00.000Z", "go") +
                          Call("a1", "2026-12-04T11:00:14.000Z", "toolu_wait", "Bash", R"({"command":"sleep 900","description":"Wait","run_in_background":true})") +
                          Result("r1", "2026-12-04T11:00:15.000Z", "toolu_wait", "Command running in background with ID: beohybq90.", R"({"backgroundTaskId":"beohybq90"})");
        CHECK(PlanBackgroundWake(cut + notice, true, Start()).verdict == BackgroundWakeVerdict::LastTurnUnfinished, "bgwake: a turn cut after a tool result is not this feature's");
        CHECK(PlanBackgroundWake(cut + Call("a2", "2026-12-04T11:00:16.000Z", "toolu_x", "Read", R"({"file_path":"x"})") + notice, true, Start()).verdict == BackgroundWakeVerdict::LastTurnUnfinished,
              "bgwake: ...nor one cut with a call in flight");
        CHECK(PlanBackgroundWake(cut + ApiError("e1", "2026-12-04T11:00:30.000Z") + notice, true, Start()).verdict == BackgroundWakeVerdict::LastTurnUnfinished,
              "bgwake: ...nor one that died on an API error (the automatic restart's)");
        CHECK(PlanBackgroundWake(turn + Prompt("u5", "2026-12-04T11:10:00.000Z", "and the second part?") + notice, true, Start()).verdict == BackgroundWakeVerdict::LastTurnUnfinished,
              "bgwake: ...nor an unanswered prompt (Claude Code sends it again)");

        // Older work: launched before an earlier prompt; the last turn launched nothing.
        std::string older = turn + Prompt("u6", "2026-12-04T11:11:00.000Z", "Now something else.") + Reply("a6", "2026-12-04T11:12:00.000Z", "Done.") + notice;
        const auto o = PlanBackgroundWake(older, true, Start());
        CHECK(o.verdict == BackgroundWakeVerdict::NothingFromLastTurn && o.tasks.empty(), "bgwake: work started before the last turn wakes nothing (the user's pick)");

        // A task notification's wake does not start a new turn: the Monitor launched after the prompt is still the last turn's.
        std::string monitor = Prompt("u1", "2026-12-04T10:00:00.000Z", "benchmark it") +
                              Call("a1", "2026-12-04T10:00:10.000Z", "toolu_mon", "Monitor", R"({"command":"tail -f run.log","description":"Benchmark progress on the worker"})") +
                              Result("r1", "2026-12-04T10:00:11.000Z", "toolu_mon", "Monitor started (task m1, expires in 30m).", R"({"taskId":"m1","timeoutMs":1800000,"persistent":false})") +
                              Reply("a2", "2026-12-04T10:00:20.000Z", "Watching.") +
                              NoticeDelivered("n1", "2026-12-04T10:05:00.000Z", "<task-notification>\n<task-id>m1</task-id>\n<summary>Monitor event: \"Benchmark progress\"</summary>\n<event>round 1</event>\n</task-notification>") +
                              Reply("a3", "2026-12-04T10:05:05.000Z", "Round 1 done; still watching.") +
                              QueueOp("enqueue", kNoticeTs, StoppedShellNotice("m1", "toolu_mon"));
        const auto m = PlanBackgroundWake(monitor, true, Start());
        CHECK(m.verdict == BackgroundWakeVerdict::Wake && m.tasks.size() == 1 && m.tasks[0].kind == StoppedWorkKind::Monitor && m.tasks[0].description == L"Benchmark progress on the worker",
              "bgwake: a Monitor watch woken by its own events is still the last turn's work");

        // A previous wake ("Resume", a plugin prompt) starts a turn: work it started again is the last turn's; work before it is not.
        std::string rewoken = turn + PluginPrompt("w1", "2026-12-04T11:12:00.000Z", "Resume") +
                              Call("a7", "2026-12-04T11:12:10.000Z", "toolu_again", "Bash", R"({"command":"sleep 900","description":"Wait again","run_in_background":true})") +
                              Result("r7", "2026-12-04T11:12:11.000Z", "toolu_again", "Command running in background with ID: again1. Output is being written to: C:\\T\\again1.output.", R"({"backgroundTaskId":"again1"})") +
                              Reply("a8", "2026-12-04T11:12:20.000Z", "Waiting again.") +
                              QueueOp("enqueue", kNoticeTs, StoppedShellsNotice("beohybq90", "again1"));
        const auto r = PlanBackgroundWake(rewoken, true, Start());
        CHECK(r.verdict == BackgroundWakeVerdict::Wake && r.tasks.size() == 1 && r.tasks[0].taskId == L"again1" && r.tasks[0].outputFile == L"C:\\T\\again1.output",
              "bgwake: a previous wake is a turn's start: only what it started again wakes");

        // The compact summary is no prompt.
        std::string compacted = Prompt("u1", "2026-12-04T10:55:00.000Z", "go") +
                                Call("a1", "2026-12-04T11:00:14.000Z", "toolu_wait", "Bash", R"({"command":"sleep 900","description":"Wait","run_in_background":true})") +
                                Result("r1", "2026-12-04T11:00:15.000Z", "toolu_wait", "Command running in background with ID: beohybq90.", R"({"backgroundTaskId":"beohybq90"})") +
                                R"({"parentUuid":null,"isSidechain":false,"type":"user","message":{"role":"user","content":"This session is being continued from a previous conversation."},"isCompactSummary":true,"uuid":"cs","timestamp":"2026-12-04T11:01:00.000Z"})" "\n" +
                                Reply("a2", "2026-12-04T11:02:00.000Z", "Still waiting.") + notice;
        CHECK(PlanBackgroundWake(compacted, true, Start()).verdict == BackgroundWakeVerdict::Wake, "bgwake: the compact summary is no turn's start");
    }

    // ---- 3. the kinds ------------------------------------------------------------------------------------------------------
    {
        // Two shells of the last turn under one aggregate notice: both, in launch order, output files from the results.
        std::string two = Prompt("u1", "2026-12-04T10:00:00.000Z", "fetch both") +
                          Call("a1", "2026-12-04T10:00:01.000Z", "toolu_a", "Bash", R"({"command":"uv run fetch --youtube","description":"Fetch the YouTube transcripts","run_in_background":true})") +
                          Result("r1", "2026-12-04T10:00:02.000Z", "toolu_a", "Command running in background with ID: shA. Output is being written to: C:\\T\\shA.output. You will be notified.", R"({"backgroundTaskId":"shA"})") +
                          Call("a2", "2026-12-04T10:00:03.000Z", "toolu_b", "Bash", R"({"command":"uv run fetch --ontopo","run_in_background":true})") +
                          Result("r2", "2026-12-04T10:00:04.000Z", "toolu_b", "Command running in background with ID: shB. Output is being written to: C:\\T\\shB.output", R"({"backgroundTaskId":"shB"})") +
                          Reply("a3", "2026-12-04T10:00:10.000Z", "Both running; I'll wait.") +
                          QueueOp("enqueue", kNoticeTs, StoppedShellsNotice("shB", "shA"));
        const auto p = PlanBackgroundWake(two, true, Start());
        CHECK(p.verdict == BackgroundWakeVerdict::Wake && p.tasks.size() == 2 && p.tasks[0].taskId == L"shA" && p.tasks[1].taskId == L"shB",
              "bgwake: an aggregate notice's tasks come in launch order");
        CHECK(p.tasks.size() == 2 && p.tasks[0].outputFile == L"C:\\T\\shA.output" && p.tasks[1].outputFile == L"C:\\T\\shB.output" && p.tasks[1].description.empty() && p.tasks[1].command == L"uv run fetch --ontopo",
              "bgwake: ...each with its output file; a call with no description keeps its command");

        // A background agent.
        std::string agent = Prompt("u1", "2026-12-04T10:00:00.000Z", "look it up") +
                            Call("a1", "2026-12-04T10:00:01.000Z", "toolu_ag", "Agent", R"({"description":"Find where the version comes from","prompt":"...","run_in_background":true})") +
                            Result("r1", "2026-12-04T10:00:02.000Z", "toolu_ag", "Async agent launched successfully.", R"({"isAsync":true,"status":"async_launched","agentId":"ag1","description":"Find where the version comes from"})") +
                            Reply("a2", "2026-12-04T10:00:05.000Z", "The agent is looking.") +
                            QueueOp("enqueue", kNoticeTs, StoppedAgentNotice("ag1", "Find where the version comes from"));
        const auto ag = PlanBackgroundWake(agent, true, Start());
        CHECK(ag.verdict == BackgroundWakeVerdict::Wake && ag.tasks.size() == 1 && ag.tasks[0].kind == StoppedWorkKind::Agent && ag.tasks[0].command.empty() &&
                  ag.tasks[0].description == L"Find where the version comes from",
              "bgwake: a background agent the restart stopped wakes too, named by its description");

        // The output file and description from the stopped claude's own exit notice when the launch's result named none.
        std::string bare = Prompt("u1", "2026-12-04T10:00:00.000Z", "wait") +
                           Call("a1", "2026-12-04T10:00:01.000Z", "toolu_w", "Bash", R"({"command":"sleep 900","run_in_background":true})") +
                           Result("r1", "2026-12-04T10:00:02.000Z", "toolu_w", "started", R"({"backgroundTaskId":"bw"})") +
                           Reply("a2", "2026-12-04T10:00:05.000Z", "Waiting.") +
                           QueueOp("enqueue", kKilledTs, KilledNotice("bw", "toolu_w", "C:\\T\\bw.output", "Sleep a while")) +
                           QueueOp("enqueue", kNoticeTs, StoppedShellNotice("bw", "toolu_w"));
        const auto b = PlanBackgroundWake(bare, true, Start());
        CHECK(b.verdict == BackgroundWakeVerdict::Wake && b.tasks.size() == 1 && b.tasks[0].outputFile == L"C:\\T\\bw.output" && b.tasks[0].description == L"Sleep a while",
              "bgwake: the stopped claude's own exit notice fills in the output file and the description");
    }

    // ---- 4. the windows and the file reads ------------------------------------------------------------------------------------
    {
        // A window cut in the middle of the turn's first line: the cut line is skipped, the prompt above is out of the window.
        const std::string tail = UserCase();
        const size_t cut = tail.find("\"toolu_wait\",\"name\""); // inside the call's line
        const auto p = PlanBackgroundWake(std::string_view{ tail }.substr(cut), false, Start());
        CHECK(p.verdict == BackgroundWakeVerdict::Wake && !p.needsMoreHistory, "bgwake: a window without the turn's first prompt still wakes for a launch it holds");
        const size_t cut2 = tail.find("\"r1\""); // inside the result's line: the launch is cut away
        const auto p2 = PlanBackgroundWake(std::string_view{ tail }.substr(cut2), false, Start());
        CHECK(p2.verdict == BackgroundWakeVerdict::NothingFromLastTurn && p2.needsMoreHistory, "bgwake: ...and asks for more when the launch is not in it");

        // The file reads: the cheap read first, then the widening; request copies skipped.
        const auto dir = ScratchDir();
        const auto smallPath = dir / L"small.jsonl";
        WriteBytes(smallPath, tail);
        const auto fp = PlanBackgroundWakeForTranscript(smallPath.wstring(), Start());
        CHECK(fp.verdict == BackgroundWakeVerdict::Wake && fp.tasks.size() == 1, "bgwake: the file read of the user's case wakes");
        CHECK(BackgroundWakeTranscriptSize(smallPath.wstring()) == static_cast<int64_t>(tail.size()), "bgwake: the size gate reads the file's size");
        CHECK(BackgroundWakeTranscriptSize((dir / L"missing.jsonl").wstring()) == -1, "bgwake: ...and -1 for a missing file");
        CHECK(PlanBackgroundWakeForTranscript((dir / L"missing.jsonl").wstring(), Start()).verdict == BackgroundWakeVerdict::NoTranscript, "bgwake: a missing transcript reads as none");
        CHECK(PlanBackgroundWakeForTranscript(L"", Start()).verdict == BackgroundWakeVerdict::NoTranscript, "bgwake: ...and so does no path");

        // A last turn bigger than the notice window: 600 KB of request copies between the launch and the reply.
        std::string big = Prompt("u1", "2026-12-04T10:55:00.000Z", "go");
        big += Call("a1", "2026-12-04T11:00:14.000Z", "toolu_wait", "Bash", R"({"command":"sleep 900","description":"Wait","run_in_background":true})");
        big += Result("r1", "2026-12-04T11:00:15.000Z", "toolu_wait", "Command running in background with ID: beohybq90.", R"({"backgroundTaskId":"beohybq90"})");
        const std::string pad(10'000, 'x');
        for (int i = 0; i < 60; ++i)
        {
            big += R"({"type":"api-request-blob","sessionId":"s","hash":"h","message":{"role":"user","content":")" + pad + "\"}}\n";
        }
        big += Reply("a2", "2026-12-04T11:09:00.000Z", "Waiting for it.");
        big += QueueOp("enqueue", kNoticeTs, StoppedShellNotice("beohybq90", "toolu_wait"));
        const auto bigPath = dir / L"big.jsonl";
        WriteBytes(bigPath, big);
        const auto bp = PlanBackgroundWakeForTranscript(bigPath.wstring(), Start());
        CHECK(big.size() > kBackgroundWakeNoticeWindowBytes && bp.verdict == BackgroundWakeVerdict::Wake && bp.tasks.size() == 1,
              "bgwake: a last turn longer than the notice window is read whole by the wider window");
        const auto waitPath = dir / L"wait.jsonl";
        WriteBytes(waitPath, WaitLoopTurn());
        CHECK(PlanBackgroundWakeForTranscript(waitPath.wstring(), Start()).verdict == BackgroundWakeVerdict::WaitForNotice, "bgwake: a file without the notice yet waits");
    }

    // ---- 5. the context, the command, the answers -----------------------------------------------------------------------------
    {
        const auto plan = PlanBackgroundWake(UserCase(), true, Start());
        const std::wstring ctx = BackgroundWakeContext(plan.tasks, L"resume");
        CHECK(ctx.find(L"it was reopened: Agentmaster itself restarted, or the session was resumed") != std::wstring::npos, "bgwake: the context says how the session came back");
        CHECK(ctx.find(L"Bash \"Wait in the background until worker1's research evaluation finishes\" (task beohybq90; its output so far: C:\\T\\tasks\\beohybq90.output)") != std::wstring::npos,
              "bgwake: ...names the stopped work, its id and its output file");
        CHECK(ctx.find(L"start again") != std::wstring::npos && ctx.find(L"say so briefly and stop") != std::wstring::npos, "bgwake: ...and asks to start again what is still needed, or stop");
        CHECK(BackgroundWakeContext(plan.tasks, L"restart").find(L"its tab was restarted") != std::wstring::npos &&
                  BackgroundWakeContext(plan.tasks, L"deactivate").find(L"deactivated and entered again") != std::wstring::npos &&
                  BackgroundWakeContext(plan.tasks, L"anything").find(L"its tab was restarted") != std::wstring::npos,
              "bgwake: each seam has its words (an unknown one reads as a restart)");
        std::vector<StoppedBackgroundTask> many(kBackgroundWakeMaxListedTasks + 3);
        for (size_t i = 0; i < many.size(); ++i)
        {
            many[i].taskId = L"t" + std::to_wstring(i);
            many[i].kind = StoppedWorkKind::Shell;
        }
        CHECK(BackgroundWakeContext(many, L"restart").find(L"- and 3 more") != std::wstring::npos, "bgwake: a long list is cut with a count");
        CHECK(DescribeStoppedTasks(plan.tasks) == L"Bash \"Wait in the background until worker1's research evaluation finishes\" (beohybq90)", "bgwake: the log's one-line list");

        const auto cmd = BackgroundWakeLinkCommand(kBackgroundWakePromptText, L"ctx");
        const auto* context = cmd.Find(L"context");
        CHECK(cmd.StrAt(L"kind") == L"submit" && cmd.StrAt(L"text") == L"Resume" && context && context->type == json::Value::Type::Arr && context->arr.size() == 1 && context->arr[0].str == L"ctx",
              "bgwake: the link command submits \"Resume\" with the context");
        CHECK(BackgroundWakeLinkCommand(L"Resume", L"").Find(L"context") == nullptr, "bgwake: ...and no context member when there is none");

        auto ok = json::Value::MkObj();
        ok.Set(L"isSubmitted", json::Value::MkBool(true));
        CHECK(ReadBackgroundWakeSubmitResult(ok).submitted, "bgwake: the mod's yes");
        auto dropped = json::Value::MkObj();
        dropped.Set(L"isSubmitted", json::Value::MkBool(false));
        dropped.Set(L"reason", json::Value::MkStr(L"dropped"));
        dropped.Set(L"error", json::Value::MkStr(L"a hook said no"));
        const auto d = ReadBackgroundWakeSubmitResult(dropped);
        CHECK(!d.submitted && d.reason == L"dropped" && d.error == L"a hook said no", "bgwake: a drop and its reason");
        auto old = json::Value::MkObj();
        old.Set(L"isAnswered", json::Value::MkBool(false));
        old.Set(L"reason", json::Value::MkStr(L"unknown-command"));
        CHECK(ReadBackgroundWakeSubmitResult(old).reason == L"unknown-command" && !ReadBackgroundWakeSubmitResult(old).submitted, "bgwake: a mod older than 0.2.0 does not know the command");
        CHECK(!ReadBackgroundWakeSubmitResult(json::Value{}).submitted, "bgwake: anything else is no yes");
        CHECK(std::wstring{ BackgroundWakeVerdictWord(BackgroundWakeVerdict::NothingFromLastTurn) } == L"older work", "bgwake: the verdict words");
    }
}
