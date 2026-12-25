// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster M5 harness — the API-ERROR REWIND (HOOKS.md "API-error turns", ApiErrorRewind.{h,cpp}).
//
// What is pinned here:
//   * the planner (PlanApiErrorRewind) on the transcript shapes Claude Code 2.1.291 writes — the 2026-10-17
//     incident's mid-response drop (half-streamed thinking + text above the synthetic error, then its
//     turn_duration, cost-state and last-prompt lines), an error before any output, the first response to
//     a prompt, a resume that died again (its "Continue from where you left off." row stepped over),
//     hook attachments of later resumes, a slash-command skill row as the target;
//   * every refusal: refusal / DLP / safety blocks, a conversation that went on, a user rewind, an already
//     rewound file (idempotent), a cleared conversation, a torn last line, two different responses above
//     the error, a window too short (NeedMoreHistory) and the same bytes as a whole file (UnknownShape);
//   * the marker line itself: valid JSON, Claude Code's own rewind keys, explicit, no "rewound", the
//     newest lastPrompt copied (non-ASCII intact), the session id;
//   * the file-level apply (RewindApiErrorTail) on temp files: appended byte for byte at the end, a second
//     run changes nothing, a torn / healthy / refusal file is left untouched, the 256 KiB -> 16 MiB window
//     widening, a missing file; the session-id front door and the holder wait for an id nobody runs.
// The live behaviour this models (Claude Code continuing the turn after the line) was proven on a
// throwaway session; see the commit that added this file.

#include "m5_tests.h"

#include "../ApiErrorRewind.h"
#include "../ConnectionLostRestart.h" // TestConnectionLostRestart — the automatic restart after a lost connection

#include <algorithm>
#include <fstream>
#include <functional>
#include <optional>
#include <sstream>

namespace
{
    // ---- transcript row builders (UTF-8 JSON lines, Claude Code 2.1.291's shapes, dummy text) ----
    constexpr const char* kSid = "5e551011-0000-4000-8000-000000000001";

    std::string Q(const std::string& s)
    {
        return "\"" + s + "\"";
    }

    std::string Parent(const std::string& parent)
    {
        return parent.empty() ? std::string{ "null" } : Q(parent);
    }

    std::string Common(const std::string& uuid, const std::string& ts)
    {
        return ",\"uuid\":" + Q(uuid) + ",\"timestamp\":" + Q(ts) + ",\"sessionId\":" + Q(kSid) + ",\"version\":\"2.1.291\"";
    }

    std::string UserPrompt(const std::string& uuid, const std::string& parent, const std::string& text)
    {
        return "{\"parentUuid\":" + Parent(parent) + ",\"isSidechain\":false,\"type\":\"user\",\"message\":{\"role\":\"user\",\"content\":" + Q(text) + "}" + Common(uuid, "2026-10-17T15:50:00.000Z") + "}";
    }

    std::string MetaUser(const std::string& uuid, const std::string& parent, const std::string& text)
    {
        return "{\"parentUuid\":" + Parent(parent) + ",\"isSidechain\":false,\"type\":\"user\",\"message\":{\"role\":\"user\",\"content\":[{\"type\":\"text\",\"text\":" + Q(text) + "}]},\"isMeta\":true" + Common(uuid, "2026-10-17T15:50:01.000Z") + "}";
    }

    std::string ToolUse(const std::string& uuid, const std::string& parent, const std::string& msgId, const std::string& toolId)
    {
        return "{\"parentUuid\":" + Parent(parent) + ",\"isSidechain\":false,\"message\":{\"model\":\"claude-opus-5-5\",\"id\":" + Q(msgId) +
               ",\"type\":\"message\",\"role\":\"assistant\",\"content\":[{\"type\":\"tool_use\",\"id\":" + Q(toolId) +
               ",\"name\":\"Bash\",\"input\":{\"command\":\"echo hi\"}}],\"stop_reason\":\"tool_use\"},\"requestId\":\"req_" + msgId + "\",\"type\":\"assistant\"" + Common(uuid, "2026-10-17T15:51:00.000Z") + "}";
    }

    std::string ToolResult(const std::string& uuid, const std::string& parent, const std::string& toolId, const std::string& output = "hi")
    {
        return "{\"parentUuid\":" + Parent(parent) + ",\"isSidechain\":false,\"type\":\"user\",\"message\":{\"role\":\"user\",\"content\":[{\"tool_use_id\":" + Q(toolId) +
               ",\"type\":\"tool_result\",\"content\":" + Q(output) + "}]},\"toolUseResult\":{\"stdout\":" + Q(output) + "}" + Common(uuid, "2026-10-17T15:52:00.000Z") + "}";
    }

    std::string Attachment(const std::string& uuid, const std::string& parent, const std::string& attType)
    {
        return "{\"parentUuid\":" + Parent(parent) + ",\"isSidechain\":false,\"attachment\":{\"type\":" + Q(attType) + "},\"type\":\"attachment\"" + Common(uuid, "2026-10-17T15:52:01.000Z") + "}";
    }

    std::string Partial(const std::string& uuid, const std::string& parent, const std::string& msgId, bool thinking)
    {
        const std::string block = thinking ? std::string{ "{\"type\":\"thinking\",\"thinking\":\"\",\"signature\":\"c2ln\"}" } :
                                             std::string{ "{\"type\":\"text\",\"text\":\"I write the batch-1 benchmark twins:\"}" };
        return "{\"parentUuid\":" + Parent(parent) + ",\"isSidechain\":false,\"message\":{\"model\":\"claude-opus-5-5\",\"id\":" + Q(msgId) +
               ",\"type\":\"message\",\"role\":\"assistant\",\"content\":[" + block + "],\"stop_reason\":\"end_turn\"},\"requestId\":\"req_" + msgId + "\",\"type\":\"assistant\"" + Common(uuid, "2026-10-17T15:56:36.000Z") + "}";
    }

    std::string Reply(const std::string& uuid, const std::string& parent, const std::string& msgId, const std::string& text)
    {
        return "{\"parentUuid\":" + Parent(parent) + ",\"isSidechain\":false,\"message\":{\"model\":\"claude-opus-5-5\",\"id\":" + Q(msgId) +
               ",\"type\":\"message\",\"role\":\"assistant\",\"content\":[{\"type\":\"text\",\"text\":" + Q(text) + "}],\"stop_reason\":\"end_turn\"},\"type\":\"assistant\"" + Common(uuid, "2026-10-17T16:00:00.000Z") + "}";
    }

    // The synthetic API-error row. `extra` adds top-level members (",\"apiError\":\"…\"").
    std::string ApiError(const std::string& uuid, const std::string& parent, const std::string& text, bool truncatedAfterOutput, const std::string& stopReason = "stop_sequence", const std::string& extra = "")
    {
        return "{\"parentUuid\":" + Parent(parent) + ",\"isSidechain\":false,\"type\":\"assistant\",\"message\":{\"id\":\"70a0f90f\",\"model\":\"<synthetic>\",\"role\":\"assistant\",\"stop_reason\":" + Q(stopReason) +
               ",\"stop_sequence\":\"\",\"type\":\"message\",\"content\":[{\"type\":\"text\",\"text\":" + Q(text) + "}]},\"error\":\"server_error\"" +
               (truncatedAfterOutput ? ",\"truncatedAfterOutput\":true" : "") + ",\"isApiErrorMessage\":true" + extra + Common(uuid, "2026-10-17T15:56:48.131Z") + "}";
    }

    std::string TurnDuration(const std::string& uuid, const std::string& parent)
    {
        return "{\"parentUuid\":" + Parent(parent) + ",\"isSidechain\":false,\"type\":\"system\",\"subtype\":\"turn_duration\",\"durationMs\":2410825,\"isMeta\":false" + Common(uuid, "2026-10-17T15:56:48.160Z") + "}";
    }

    std::string LastPrompt(const std::string& leaf, const std::string& lastPrompt = "Finish this", bool isExplicit = false)
    {
        return "{\"type\":\"last-prompt\",\"lastPrompt\":" + Q(lastPrompt) + ",\"leafUuid\":" + Q(leaf) + (isExplicit ? ",\"explicit\":true" : "") + ",\"sessionId\":" + Q(kSid) + "}";
    }

    std::string CostState()
    {
        return std::string{ "{\"type\":\"cost-state\",\"sessionId\":\"" } + kSid + "\",\"totalCostUSD\":20.5}";
    }

    std::string Join(std::initializer_list<std::string> lines)
    {
        std::string out;
        for (const auto& l : lines)
        {
            out += l;
            out += "\n";
        }
        return out;
    }

    // The incident's shape (0391efeb, 2026-10-17): a tool result, a token reminder, the half-streamed
    // response (thinking + text, one message id), the synthetic error, its turn_duration and the
    // bookkeeping lines claude writes after it.
    std::string IncidentTail()
    {
        return Join({
            UserPrompt("u0000001", "", "Finish this"),
            ToolUse("a0000001", "u0000001", "msg_1", "toolu_1"),
            ToolResult("r0000001", "a0000001", "toolu_1"),
            Attachment("g0000001", "r0000001", "total_tokens_reminder"),
            Partial("p0000001", "g0000001", "msg_2", true),
            Partial("p0000002", "p0000001", "msg_2", false),
            ApiError("e0000001", "p0000002", "API Error: Connection lost mid-response. The response above may be incomplete.", true),
            TurnDuration("t0000001", "e0000001"),
            CostState(),
            LastPrompt("t0000001"),
            CostState(),
            CostState(),
        });
    }

    std::optional<json::Value> ParseMarker(const std::string& line)
    {
        const int n = ::MultiByteToWideChar(CP_UTF8, 0, line.data(), static_cast<int>(line.size()), nullptr, 0);
        std::wstring w(static_cast<size_t>(n > 0 ? n : 0), L'\0'); // (not std::max: windows.h's max macro is live in this TU)
        if (n > 0)
        {
            ::MultiByteToWideChar(CP_UTF8, 0, line.data(), static_cast<int>(line.size()), w.data(), n);
        }
        return json::Parse(w);
    }

    // The temp transcripts live in the run's SCRATCH profile (run-m5-tests.bat points AGENTMASTER_PROFILE at a
    // wiped %TEMP% folder; an isolated run at its own), so two harness runs never write the same files.
    std::filesystem::path ScratchDir()
    {
        auto dir = std::filesystem::path{ AgentmasterStateDir() } / L"api-error-rewind";
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        return dir;
    }

    void WriteBytes(const std::filesystem::path& p, const std::string& bytes)
    {
        std::ofstream f(p, std::ios::binary | std::ios::trunc);
        f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }

    std::string ReadBytes(const std::filesystem::path& p)
    {
        std::ifstream f(p, std::ios::binary);
        std::ostringstream ss;
        ss << f.rdbuf();
        return ss.str();
    }

    void TestPlanner()
    {
        const std::wstring sid = L"5e551011-0000-4000-8000-000000000001";

        // 1. the incident: rewound past the half-response + error to the tool result
        {
            const auto p = PlanApiErrorRewind(IncidentTail(), true, sid);
            CHECK(p.verdict == ApiErrorRewindVerdict::Rewind, "rewind: the incident's mid-response drop is rewound");
            CHECK(p.targetUuid == L"r0000001", "rewind: the target is the tool result below the failed response");
            CHECK(p.targetKind == L"tool result", "rewind: the target kind is a tool result (Claude Code continues the turn)");
            CHECK(p.partialRows == 2, "rewind: both half-response rows (thinking + text) are stepped over");
            CHECK(p.rowsAfterError == 1, "rewind: the turn_duration row after the error is counted");
            CHECK(p.errorUuid == L"e0000001", "rewind: the error row is identified");
            CHECK(p.errorKind == L"server_error", "rewind: the error kind is the row's `error` field");
            CHECK(p.errorText == L"API Error: Connection lost mid-response. The response above may be incomplete.", "rewind: the error text is the row's text");
            const auto m = ParseMarker(p.markerLine);
            CHECK(m && m->type == json::Value::Type::Obj, "rewind: the marker line is a JSON object");
            if (m)
            {
                CHECK(m->StrAt(L"type") == L"last-prompt", "rewind: the marker is a last-prompt line");
                CHECK(m->StrAt(L"leafUuid") == L"r0000001", "rewind: the marker's leaf is the target");
                CHECK(m->BoolAt(L"explicit") == true, "rewind: the marker is explicit (the loader keeps it as the leaf)");
                CHECK(m->Find(L"rewound") == nullptr, "rewind: the marker carries no 'rewound' (that would suppress the auto-continue)");
                CHECK(m->StrAt(L"sessionId") == sid, "rewind: the marker names the session");
                CHECK(m->StrAt(L"lastPrompt") == L"Finish this", "rewind: the newest lastPrompt is copied");
                CHECK(m->members.size() == 5 && m->members[0].first == L"type" && m->members[2].first == L"leafUuid" && m->members[3].first == L"explicit",
                      "rewind: Claude Code's own key order (type, lastPrompt, leafUuid, explicit, sessionId)");
            }
            CHECK(p.markerLine.find('\n') == std::string::npos, "rewind: the marker line has no newline of its own");
        }

        // 2. an error before any output (no half-response): still rewound, uniformly
        {
            const auto bytes = Join({
                UserPrompt("u1", "", "go"),
                ToolUse("a1", "u1", "msg_1", "toolu_1"),
                ToolResult("r1", "a1", "toolu_1"),
                Attachment("g1", "r1", "total_tokens_reminder"),
                ApiError("e1", "g1", "API Error: Connection lost before a response was produced. Try again.", false),
                TurnDuration("t1", "e1"),
                LastPrompt("t1"),
            });
            const auto p = PlanApiErrorRewind(bytes, true, sid);
            CHECK(p.verdict == ApiErrorRewindVerdict::Rewind && p.targetUuid == L"r1" && p.partialRows == 0, "rewind: an error before any output is rewound to the tool result");
        }

        // 3. the first response to a prompt failed: the prompt is the target (Claude Code resends it)
        {
            const auto bytes = Join({
                UserPrompt("u1", "", "Fix the bug"),
                ApiError("e1", "u1", "API Error: Overloaded", false),
                TurnDuration("t1", "e1"),
                LastPrompt("t1", "Fix the bug"),
            });
            const auto p = PlanApiErrorRewind(bytes, true, sid);
            CHECK(p.verdict == ApiErrorRewindVerdict::Rewind && p.targetUuid == L"u1" && p.targetKind == L"prompt", "rewind: the first response to a prompt failing rewinds to the prompt");
        }

        // 4. refusal / DLP / safety blocks are never rewound
        {
            const auto refusal = Join({ UserPrompt("u1", "", "x"), ApiError("e1", "u1", "API Error: refused", false, "refusal"), TurnDuration("t1", "e1") });
            CHECK(PlanApiErrorRewind(refusal, true, sid).verdict == ApiErrorRewindVerdict::RefusalError, "refusal: stop_reason refusal is never rewound");
            const auto dlp = Join({ UserPrompt("u1", "", "x"), ApiError("e1", "u1", "API Error: dlp", false, "stop_sequence", ",\"apiError\":\"dlp_request_denied\""), TurnDuration("t1", "e1") });
            CHECK(PlanApiErrorRewind(dlp, true, sid).verdict == ApiErrorRewindVerdict::RefusalError, "refusal: a DLP denial is never rewound");
            const auto safety = Join({ UserPrompt("u1", "", "x"), ApiError("e1", "u1", "API Error: blocked", false, "stop_sequence", ",\"apiError\":\"safety_monitor_blocked\""), TurnDuration("t1", "e1") });
            CHECK(PlanApiErrorRewind(safety, true, sid).verdict == ApiErrorRewindVerdict::RefusalError, "refusal: a safety-monitor block is never rewound");
            const auto rate = Join({ UserPrompt("u1", "", "x"), ApiError("e1", "u1", "API Error: Rate limited", false, "stop_sequence", ",\"apiError\":\"rate_limit\""), TurnDuration("t1", "e1") });
            CHECK(PlanApiErrorRewind(rate, true, sid).verdict == ApiErrorRewindVerdict::Rewind, "rewind: any other apiError kind (rate_limit) is rewound");
        }

        // 5. the conversation went on after the error: nothing to do
        {
            const auto bytes = IncidentTail() + Join({ UserPrompt("u2", "t0000001", "continue"), Reply("a2", "u2", "msg_3", "Done."), LastPrompt("a2", "continue") });
            const auto p = PlanApiErrorRewind(bytes, true, sid);
            CHECK(p.verdict == ApiErrorRewindVerdict::NotApplicable, "not applicable: the user went on after the error");
            // ...even with an explicit marker pointing back at the error's own turn_duration (the safety check)
            const auto odd = bytes + Join({ LastPrompt("t0000001", "x", true) });
            CHECK(PlanApiErrorRewind(odd, true, sid).verdict == ApiErrorRewindVerdict::NotApplicable, "not applicable: newer messages exist after the error, whatever the marker says");
        }

        // 6. idempotent: the incident plus our own marker plans nothing
        {
            const auto first = PlanApiErrorRewind(IncidentTail(), true, sid);
            const auto again = PlanApiErrorRewind(IncidentTail() + first.markerLine + "\n", true, sid);
            CHECK(again.verdict == ApiErrorRewindVerdict::NotApplicable, "idempotent: a rewound transcript plans nothing");
        }

        // 7. a user rewind to before the error (an explicit marker to an earlier row)
        {
            const auto p = PlanApiErrorRewind(IncidentTail() + Join({ LastPrompt("u0000001", "Finish this", true) }), true, sid);
            CHECK(p.verdict == ApiErrorRewindVerdict::NotApplicable, "not applicable: the user rewound off the error");
        }

        // 8. a torn last line
        {
            auto bytes = IncidentTail();
            bytes.pop_back(); // the final "\n"
            CHECK(PlanApiErrorRewind(bytes, true, sid).verdict == ApiErrorRewindVerdict::TornTail, "torn: no newline at the end is refused");
            const std::string healthy = Join({ UserPrompt("u1", "", "x"), Reply("a1", "u1", "m", "ok") });
            CHECK(PlanApiErrorRewind(healthy.substr(0, healthy.size() - 1), true, sid).verdict == ApiErrorRewindVerdict::NotApplicable, "torn: a healthy file mid-write is not reported (the fast exit runs first)");
        }

        // 9. a window too short: NeedMoreHistory; the same bytes as a whole file: UnknownShape
        {
            const auto all = IncidentTail();
            const auto cut = all.find("{\"parentUuid\":\"r0000001\""); // the attachment's line start
            const std::string window = all.substr(cut);
            CHECK(PlanApiErrorRewind(window, false, sid).verdict == ApiErrorRewindVerdict::NeedMoreHistory, "window: the walk leaving the bytes read asks for more history");
            CHECK(PlanApiErrorRewind(window, true, sid).verdict == ApiErrorRewindVerdict::UnknownShape, "window: the same bytes as a whole file are an unknown shape");
        }

        // 10. a resume that died again: Claude Code's continuation row is stepped over too
        {
            const auto first = PlanApiErrorRewind(IncidentTail(), true, sid);
            const auto bytes = IncidentTail() + first.markerLine + "\n" +
                               Join({
                                   MetaUser("c0000001", "g0000001", "Continue from where you left off."),
                                   Partial("p0000003", "c0000001", "msg_4", false),
                                   ApiError("e0000002", "p0000003", "API Error: Connection lost mid-response. The response above may be incomplete.", true),
                                   TurnDuration("t0000002", "e0000002"),
                                   LastPrompt("t0000002"),
                               });
            const auto p = PlanApiErrorRewind(bytes, true, sid);
            CHECK(p.verdict == ApiErrorRewindVerdict::Rewind && p.targetUuid == L"r0000001", "rewind again: a second failure rewinds to the same tool result");
            CHECK(p.resumePromptRows == 1 && p.partialRows == 1, "rewind again: the continuation row and the new half-response are stepped over");
        }

        // 11. hook attachments of later resumes hang off the turn_duration
        {
            const auto bytes = IncidentTail() + Join({ Attachment("h0000001", "t0000001", "hook_success"), Attachment("h0000002", "h0000001", "hook_additional_context"), CostState() });
            const auto p = PlanApiErrorRewind(bytes, true, sid);
            CHECK(p.verdict == ApiErrorRewindVerdict::Rewind && p.targetUuid == L"r0000001" && p.rowsAfterError == 3, "rewind: hook attachments after the error are tolerated");
        }

        // 12. two different responses above the error: left alone
        {
            const auto bytes = Join({
                UserPrompt("u1", "", "x"),
                Reply("a1", "u1", "msg_A", "complete answer"),
                Partial("p1", "a1", "msg_B", false),
                ApiError("e1", "p1", "API Error: Connection lost mid-response.", true),
                TurnDuration("t1", "e1"),
            });
            CHECK(PlanApiErrorRewind(bytes, true, sid).verdict == ApiErrorRewindVerdict::UnknownShape, "unknown: two responses above the error with no user row between");
        }

        // 13. sidechain rows are ignored; 14. no marker at all: the last row is the leaf
        {
            auto bytes = IncidentTail();
            bytes += "{\"parentUuid\":\"zz\",\"isSidechain\":true,\"type\":\"user\",\"message\":{\"role\":\"user\",\"content\":\"subagent\"},\"uuid\":\"s1\"}\n";
            CHECK(PlanApiErrorRewind(bytes, true, sid).verdict == ApiErrorRewindVerdict::Rewind, "sidechain: a subagent row after the error changes nothing");
            const auto noMarker = Join({
                UserPrompt("u1", "", "x"),
                ToolUse("a1", "u1", "msg_1", "toolu_1"),
                ToolResult("r1", "a1", "toolu_1"),
                Partial("p1", "r1", "msg_2", false),
                ApiError("e1", "p1", "API Error: Connection lost mid-response.", true),
                TurnDuration("t1", "e1"),
            });
            const auto p = PlanApiErrorRewind(noMarker, true, sid);
            CHECK(p.verdict == ApiErrorRewindVerdict::Rewind && p.targetUuid == L"r1", "no marker: the last row is the leaf and the rewind still applies");
            const auto m = ParseMarker(p.markerLine);
            CHECK(m && m->Find(L"lastPrompt") == nullptr, "no marker: no lastPrompt to copy, so none is written");
        }

        // 15. a healthy transcript: the fast exit
        {
            const auto bytes = Join({ UserPrompt("u1", "", "x"), Reply("a1", "u1", "m", "ok"), TurnDuration("t1", "a1"), LastPrompt("t1") });
            const auto p = PlanApiErrorRewind(bytes, true, sid);
            CHECK(p.verdict == ApiErrorRewindVerdict::NotApplicable && p.reason.empty() && p.errorUuid.empty(), "healthy: nothing to do, nothing reported");
            CHECK(PlanApiErrorRewind({}, true, sid).verdict == ApiErrorRewindVerdict::NotApplicable, "healthy: an empty transcript is nothing to do");
        }

        // 16. the target is a slash command's skill text (meta): rewound, reported as meta
        {
            const auto bytes = Join({
                UserPrompt("u1", "", "<command-name>/np-function</command-name>"),
                MetaUser("m1", "u1", "When user requests /np-function, follow these instructions"),
                Attachment("g1", "m1", "environment"),
                ApiError("e1", "g1", "API Error: Connection lost before a response was produced.", false),
                TurnDuration("t1", "e1"),
            });
            const auto p = PlanApiErrorRewind(bytes, true, sid);
            CHECK(p.verdict == ApiErrorRewindVerdict::Rewind && p.targetUuid == L"m1" && p.targetKind == L"meta", "rewind: a meta target is rewound and reported as meta");
        }

        // 17. a conversation cleared to empty (a null explicit marker at the end)
        {
            const auto bytes = IncidentTail() + "{\"type\":\"last-prompt\",\"leafUuid\":null,\"explicit\":true,\"sessionId\":\"x\"}\n";
            CHECK(PlanApiErrorRewind(bytes, true, sid).verdict == ApiErrorRewindVerdict::NotApplicable, "cleared: an explicitly emptied conversation plans nothing");
        }

        // 18. a non-ASCII lastPrompt survives (Hebrew + an emoji, written as UTF-8 bytes)
        {
            const std::string hebrew = "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D \xF0\x9F\x98\x80"; // shalom + U+1F600
            const auto bytes = Join({
                UserPrompt("u1", "", hebrew),
                ApiError("e1", "u1", "API Error: Overloaded", false),
                TurnDuration("t1", "e1"),
                LastPrompt("t1", hebrew),
            });
            const auto p = PlanApiErrorRewind(bytes, true, sid);
            const auto m = ParseMarker(p.markerLine);
            const std::wstring expected = L"\x05E9\x05DC\x05D5\x05DD \xD83D\xDE00";
            CHECK(p.verdict == ApiErrorRewindVerdict::Rewind && m && m->StrAt(L"lastPrompt") == expected, "marker: a Hebrew + emoji lastPrompt round-trips through the UTF-8 line");
            CHECK(p.markerLine.find(hebrew) != std::string::npos, "marker: the lastPrompt is written as UTF-8, not escaped");
        }

        // 19. the session id falls back to the error row's own when none is given
        {
            const auto p = PlanApiErrorRewind(IncidentTail(), true, L"");
            const auto m = ParseMarker(p.markerLine);
            CHECK(m && m->StrAt(L"sessionId") == L"5e551011-0000-4000-8000-000000000001", "marker: the error row's sessionId is used when none is passed");
        }
    }

    void TestFileApply()
    {
        const auto dir = ScratchDir();
        const std::wstring sid = L"5e551011-0000-4000-8000-0000000000aa"; // no claude runs this id

        // appended at the end, byte for byte; a second run changes nothing
        {
            const auto path = dir / L"incident.jsonl";
            const auto before = IncidentTail();
            WriteBytes(path, before);
            const auto r = RewindApiErrorTail(path.wstring(), sid);
            CHECK(r.outcome == ApiErrorRewindOutcome::Appended, "apply: the incident file gets the marker");
            CHECK(r.appendedAtByte == before.size(), "apply: the marker's offset is the old end of the file");
            const auto after = ReadBytes(path);
            CHECK(after == before + r.plan.markerLine + "\n", "apply: the file is the old bytes plus exactly one line");
            const auto again = RewindApiErrorTail(path.wstring(), sid);
            CHECK(again.outcome == ApiErrorRewindOutcome::NotNeeded && ReadBytes(path) == after, "apply: a second run writes nothing");
            const auto line = DescribeApiErrorRewind(r, sid, L"restart");
            CHECK(line.find(L"[api-error-rewind] 5e551011 restart: rewound past") == 0 && line.find(L"r0000001") != std::wstring::npos, "apply: the log line names the session, the seam and the target");
        }

        // untouched: a torn file, a healthy file, a refusal
        {
            const auto torn = dir / L"torn.jsonl";
            auto bytes = IncidentTail();
            bytes.pop_back();
            WriteBytes(torn, bytes);
            const auto r = RewindApiErrorTail(torn.wstring(), sid);
            CHECK(r.outcome == ApiErrorRewindOutcome::Skipped && ReadBytes(torn) == bytes, "apply: a torn file is skipped and left untouched");

            const auto healthy = dir / L"healthy.jsonl";
            const auto ok = Join({ UserPrompt("u1", "", "x"), Reply("a1", "u1", "m", "ok") });
            WriteBytes(healthy, ok);
            CHECK(RewindApiErrorTail(healthy.wstring(), sid).outcome == ApiErrorRewindOutcome::NotNeeded && ReadBytes(healthy) == ok, "apply: a healthy file is not touched");

            const auto refusal = dir / L"refusal.jsonl";
            const auto rf = Join({ UserPrompt("u1", "", "x"), ApiError("e1", "u1", "API Error: refused", false, "refusal"), TurnDuration("t1", "e1") });
            WriteBytes(refusal, rf);
            const auto rr = RewindApiErrorTail(refusal.wstring(), sid);
            CHECK(rr.outcome == ApiErrorRewindOutcome::Skipped && ReadBytes(refusal) == rf, "apply: a refusal is skipped and left untouched");
        }

        // the window widening: a tool result bigger than the first 256 KiB window
        {
            const auto big = dir / L"big.jsonl";
            const std::string output(300 * 1024, 'x');
            const auto bytes = Join({
                UserPrompt("u1", "", "x"),
                ToolUse("a1", "u1", "msg_1", "toolu_1"),
                ToolResult("r1", "a1", "toolu_1", output),
                Partial("p1", "r1", "msg_2", false),
                ApiError("e1", "p1", "API Error: Connection lost mid-response.", true),
                TurnDuration("t1", "e1"),
                LastPrompt("t1"),
            });
            WriteBytes(big, bytes);
            const auto r = RewindApiErrorTail(big.wstring(), sid);
            CHECK(r.outcome == ApiErrorRewindOutcome::Appended && r.plan.targetUuid == L"r1", "apply: a target beyond the first window is reached by the wider read");
        }

        // a missing file; an id with no transcript; the holder wait for an id nobody runs
        {
            CHECK(RewindApiErrorTail((dir / L"missing.jsonl").wstring(), sid).outcome == ApiErrorRewindOutcome::Failed, "apply: a missing file is a failure, not a write");
            CHECK(RewindApiErrorTailForSession(L"5e551011-0000-4000-8000-0000000000ff").outcome == ApiErrorRewindOutcome::NotNeeded, "apply: a session with no transcript needs nothing");
            CHECK(PlanApiErrorRewindForSession(L"5e551011-0000-4000-8000-0000000000ff").verdict == ApiErrorRewindVerdict::NotApplicable, "plan: a session with no transcript plans nothing");
            auto w = ProcessExitWait::ForSession(sid);
            CHECK(w.Count() == 0 && w.WaitAll(0), "wait: nobody runs the id, so the wait is over at once");
            auto empty = ProcessExitWait::ForSession(L"");
            CHECK(empty.Count() == 0 && empty.WaitAll(0), "wait: an empty id holds nothing");
            CHECK(LiveClaudeProcessesForSession(sid).empty(), "wait: no live claude for an unused id");
            ProcessExitWait moved = std::move(w);
            CHECK(moved.Count() == 0 && moved.Pids().empty(), "wait: a moved-from waiter hands over its (empty) set");
        }
    }
}

void TestApiErrorRewind()
{
    TestPlanner();
    TestFileApply();
}

// ===== HOOKS.md "Interrupted turns": the user-interrupt rewind, the resume classifier, the switch, the fork stop watch =====
//
// The transcript shapes below are the ones the 2026-10-22 live probes wrote with the real claude.exe 2.1.291 against the e2e
// mock (tools/e2e-spike): an Esc during a reply (e1), during the FIRST and the SECOND tool call of a turn (e2), a fork of a
// session waiting on its second request and stopped by one Esc (e3 / e4), a fork of a session inside a running Bash call
// (e3b). Each probe proved the live behavior these plans model (a resume with the planned line continued the turn; without
// it, nothing); the rows here keep the probes' parent links and kinds with dummy text.
namespace
{
    std::string InterruptRow(const std::string& uuid, const std::string& parent, bool forToolUse, bool shutdown = false)
    {
        const std::string text = forToolUse ? "[Request interrupted by user for tool use]" : "[Request interrupted by user]";
        return "{\"parentUuid\":" + Parent(parent) + ",\"isSidechain\":false,\"type\":\"user\",\"message\":{\"role\":\"user\",\"content\":[{\"type\":\"text\",\"text\":" + Q(text) + "}]}" +
               (shutdown ? ",\"interruptedByShutdown\":true" : "") + Common(uuid, "2026-10-22T10:00:00.000Z") + "}";
    }

    // The result Claude Code writes for a tool call an Esc cut (the probes' "The user doesn't want to proceed ..." row).
    std::string RejectedResult(const std::string& uuid, const std::string& parent, const std::string& toolId, const std::string& extra = "")
    {
        return "{\"parentUuid\":" + Parent(parent) + ",\"isSidechain\":false,\"type\":\"user\",\"message\":{\"role\":\"user\",\"content\":[{\"type\":\"tool_result\",\"content\":" +
               "\"The user doesn't want to proceed with this tool use. The tool use was rejected (eg. if it was a file edit, the new_string was NOT written to the file). STOP what you are doing and wait for the user to tell you how to proceed.\"" +
               ",\"is_error\":true,\"tool_use_id\":" + Q(toolId) + "}]},\"toolUseResult\":\"User rejected tool use\"" + extra + Common(uuid, "2026-10-22T10:00:01.000Z") + "}";
    }

    // A tool_use row with the given tool name (ToolUse above always names Bash).
    std::string ToolCall(const std::string& uuid, const std::string& parent, const std::string& msgId, const std::string& toolId, const std::string& name)
    {
        return "{\"parentUuid\":" + Parent(parent) + ",\"isSidechain\":false,\"message\":{\"model\":\"claude-opus-5-5\",\"id\":" + Q(msgId) +
               ",\"type\":\"message\",\"role\":\"assistant\",\"content\":[{\"type\":\"tool_use\",\"id\":" + Q(toolId) +
               ",\"name\":" + Q(name) + ",\"input\":{}}],\"stop_reason\":null},\"type\":\"assistant\"" + Common(uuid, "2026-10-22T10:00:02.000Z") + "}";
    }

    std::string LastPromptRewound(const std::string& leaf)
    {
        return "{\"type\":\"last-prompt\",\"lastPrompt\":\"x\",\"leafUuid\":" + Q(leaf) + ",\"explicit\":true,\"rewound\":true,\"sessionId\":" + Q(kSid) + "}";
    }

    std::string FileHistorySnapshot()
    {
        return "{\"type\":\"file-history-snapshot\",\"messageId\":\"m\",\"snapshot\":{},\"isSnapshotUpdate\":false}";
    }

    // ---- THE ASIDES' rows (ApiErrorRewind.h, 2026-12-15): Claude Code 2.1.322's shapes from session 5e141ead and the corpus
    // census, dummy text. A string content is written as Claude Code writes these rows (no block array). ----

    // A plain user row with a string content and optional extra top-level members (`extra` starts with a comma).
    std::string UserString(const std::string& uuid, const std::string& parent, const std::string& text, const std::string& extra = "")
    {
        return "{\"parentUuid\":" + Parent(parent) + ",\"isSidechain\":false,\"type\":\"user\",\"message\":{\"role\":\"user\",\"content\":" + Q(text) + "}" + extra + Common(uuid, "2026-12-15T04:42:56.122Z") + "}";
    }

    // The caveat Claude Code writes (meta) right before a local command's echo.
    std::string Caveat(const std::string& uuid, const std::string& parent)
    {
        return UserString(uuid, parent, "<local-command-caveat>The command below was run directly in Claude Code, not sent to you as a request, and its output goes straight to the user. It's recorded here as context for later messages.</local-command-caveat>", ",\"isMeta\":true");
    }

    // A slash command's echo, in 2.1.322's tag order (<command-name> first, each tag on a line of its own).
    std::string CommandEcho(const std::string& uuid, const std::string& parent, const std::string& name, const std::string& args = "")
    {
        return UserString(uuid, parent, "<command-name>/" + name + "</command-name>\\n            <command-message>" + name + "</command-message>\\n            <command-args>" + args + "</command-args>");
    }

    // A local command's output row (stdout, or stderr for a failed command).
    std::string CommandOut(const std::string& uuid, const std::string& parent, const std::string& text, bool isStderr = false)
    {
        const std::string tag = isStderr ? "local-command-stderr" : "local-command-stdout";
        return UserString(uuid, parent, "<" + tag + ">" + text + "</" + tag + ">");
    }

    // The 2.1.322 output form of /reload-plugins and the older strata's echo form: a system/local_command row.
    std::string SystemLocalCommand(const std::string& uuid, const std::string& parent, const std::string& content)
    {
        return "{\"parentUuid\":" + Parent(parent) + ",\"isSidechain\":false,\"type\":\"system\",\"subtype\":\"local_command\",\"content\":" + Q(content) + ",\"level\":\"info\",\"isMeta\":false" + Common(uuid, "2026-12-15T04:42:57.000Z") + "}";
    }

    // A `!` shell line and its output.
    std::string BashIn(const std::string& uuid, const std::string& parent, const std::string& command)
    {
        return UserString(uuid, parent, "<bash-input>" + command + "</bash-input>");
    }

    std::string BashOut(const std::string& uuid, const std::string& parent, const std::string& output)
    {
        return UserString(uuid, parent, "<bash-stdout>" + output + "</bash-stdout><bash-stderr></bash-stderr>");
    }

    // A task notification: transcript-only (a resume's "Background shell command didn't finish …", queueTranscriptOnly) or a
    // real wake that starts a turn.
    std::string TaskNotice(const std::string& uuid, const std::string& parent, bool transcriptOnly)
    {
        return UserString(uuid, parent, "<task-notification>\\n<task-id>b5cvaclz2</task-id>\\n<status>stopped</status>\\n<summary>Background shell command didn't finish before the previous session ended</summary>\\n</task-notification>",
                          std::string{ ",\"origin\":{\"kind\":\"task-notification\"}" } + (transcriptOnly ? ",\"queueTranscriptOnly\":true" : ""));
    }

    // 5e141ead (2026-12-15, 2.1.322): a request that never answered, the user's Esc right under the last tool result (no reply
    // rows), "/login" -> "Login interrupted" (caveat, echo, stdout), the old claude's exit re-stamp naming the caveat, and the
    // first restart's "Background shell command didn't finish …" notice under the stdout.
    std::string EscThenLogin()
    {
        return Join({
            UserPrompt("u0000001", "", "make the exits kinds"),
            ToolCall("a0000001", "u0000001", "msg_1", "toolu_1", "Edit"),
            ToolResult("r0000001", "a0000001", "toolu_1", "updated"),
            LastPrompt("r0000001", "make the exits kinds"),
            InterruptRow("i0000001", "r0000001", false),
            Caveat("c0000001", "i0000001"),
            CommandEcho("k0000001", "c0000001", "login"),
            CommandOut("o0000001", "k0000001", "Login interrupted"),
            FileHistorySnapshot(),
            LastPrompt("c0000001", "make the exits kinds"),
            CostState(),
            TaskNotice("n0000001", "o0000001", true),
            LastPrompt("n0000001", "make the exits kinds"),
        });
    }

    // e1: an Esc in the middle of a reply (streamed text, then the interrupt row), then claude's exit bookkeeping.
    std::string EscDuringReply()
    {
        return Join({
            UserPrompt("u0000001", "", "e1 prompt: refactor the parser"),
            Attachment("g0000001", "u0000001", "date"),
            Attachment("g0000002", "g0000001", "prompt_snapshot"),
            LastPrompt("g0000002", "e1 prompt: refactor the parser"),
            Partial("p0000001", "g0000002", "msg_1", false),
            InterruptRow("i0000001", "p0000001", false),
            FileHistorySnapshot(),
            CostState(),
            LastPrompt("i0000001", "e1 prompt: refactor the parser"),
            CostState(),
        });
    }

    // e2 (second run): an Esc during the SECOND tool call — the first call's result "one" is the step to continue from.
    std::string EscDuringSecondTool()
    {
        return Join({
            UserPrompt("u0000001", "", "e2 prompt"),
            Attachment("g0000001", "u0000001", "prompt_snapshot"),
            ToolUse("a0000001", "g0000001", "msg_1", "toolu_1"),
            ToolResult("r0000001", "a0000001", "toolu_1", "one"),
            Attachment("g0000002", "r0000001", "total_tokens_reminder"),
            ToolUse("a0000002", "g0000002", "msg_2", "toolu_2"),
            LastPrompt("a0000002", "e2 prompt"),
            RejectedResult("x0000001", "a0000002", "toolu_2"),
            InterruptRow("i0000001", "x0000001", true),
            FileHistorySnapshot(),
            CostState(),
            LastPrompt("i0000001", "e2 prompt"),
        });
    }

    void TestInterruptPlanner()
    {
        const std::wstring sid = L"5e551011-0000-4000-8000-000000000001";

        // e1: rewound to the prompt (Claude Code sends it again)
        {
            const auto p = PlanInterruptRewind(EscDuringReply(), true, sid);
            CHECK(p.verdict == InterruptRewindVerdict::Rewind, "interrupt e1: an Esc during a reply is planned");
            CHECK(p.targetUuid == L"u0000001" && p.targetKind == L"prompt", "interrupt e1: the target is the prompt below the interrupted reply");
            CHECK(p.targetText == L"e1 prompt: refactor the parser", "interrupt e1: the prompt's first line is kept for the question");
            CHECK(!p.duringToolUse && p.partialRows == 1 && p.discardedResults == 0, "interrupt e1: one reply row stepped over, during a reply");
            CHECK(p.interruptUuid == L"i0000001" && p.rowsAfterInterrupt == 0, "interrupt e1: the interrupt row is identified");
            const auto m = ParseMarker(p.markerLine);
            CHECK(m && m->StrAt(L"type") == L"last-prompt" && m->StrAt(L"leafUuid") == L"u0000001", "interrupt e1: the marker moves the leaf to the prompt");
            CHECK(m && m->BoolAt(L"explicit") && m->Find(L"rewound") == nullptr, "interrupt e1: the marker is explicit and never 'rewound'");
            CHECK(m && m->StrAt(L"sessionId") == sid && m->StrAt(L"lastPrompt") == L"e1 prompt: refactor the parser", "interrupt e1: the session id and the newest lastPrompt");
            CHECK(p.markerLine.find('\n') == std::string::npos, "interrupt e1: no newline in the marker line");
        }

        // e2: rewound to the first call's result (Claude Code continues the turn)
        {
            const auto p = PlanInterruptRewind(EscDuringSecondTool(), true, sid);
            CHECK(p.verdict == InterruptRewindVerdict::Rewind && p.targetUuid == L"r0000001" && p.targetKind == L"tool result", "interrupt e2: an Esc in the second tool call goes back to the first call's result");
            CHECK(p.duringToolUse && p.discardedResults == 1 && p.partialRows == 1, "interrupt e2: the cut call's result and its tool_use are stepped over");
        }

        // e2 (first run): an Esc during the FIRST call — the cut batch, then the prompt
        {
            const auto bytes = Join({
                UserPrompt("u1", "", "e2 prompt"),
                Attachment("g1", "u1", "prompt_snapshot"),
                ToolUse("a1", "g1", "msg_1", "toolu_1"),
                RejectedResult("x1", "a1", "toolu_1"),
                Attachment("g2", "x1", "prompt_snapshot"),
                InterruptRow("i1", "g2", true),
                LastPrompt("i1", "e2 prompt"),
            });
            const auto p = PlanInterruptRewind(bytes, true, sid);
            CHECK(p.verdict == InterruptRewindVerdict::Rewind && p.targetUuid == L"u1" && p.targetKind == L"prompt" && p.discardedResults == 1, "interrupt: an Esc in the first call rewinds to the prompt");
        }

        // e3/e4: a fork stopped by one Esc — its own "Continue from where you left off." row, then the source's tool result
        {
            const auto bytes = Join({
                UserPrompt("u1", "", "e3 prompt"),
                ToolUse("a1", "u1", "msg_1", "toolu_1"),
                ToolResult("r1", "a1", "toolu_1", "one"),
                Attachment("g1", "r1", "total_tokens_reminder"),
                MetaUser("c1", "g1", "Continue from where you left off."),
                InterruptRow("i1", "c1", false),
                FileHistorySnapshot(),
                LastPrompt("i1", "e3 prompt"),
            });
            const auto p = PlanInterruptRewind(bytes, true, sid);
            CHECK(p.verdict == InterruptRewindVerdict::Rewind && p.targetUuid == L"r1" && p.resumePromptRows == 1, "interrupt e4: a stopped fork rewinds past its continuation row to the tool result");
        }

        // a retried request the Esc ended: the transient error row is stepped over
        {
            const auto bytes = Join({
                UserPrompt("u1", "", "x"),
                ApiError("e1", "u1", "API Error: Overloaded", false),
                InterruptRow("i1", "e1", false),
            });
            const auto p = PlanInterruptRewind(bytes, true, sid);
            CHECK(p.verdict == InterruptRewindVerdict::Rewind && p.targetUuid == L"u1" && p.errorRows == 1, "interrupt: a transient API error above the interrupt is stepped over");
            const auto refused = Join({ UserPrompt("u1", "", "x"), ApiError("e1", "u1", "API Error: refused", false, "refusal"), InterruptRow("i1", "e1", false) });
            CHECK(PlanInterruptRewind(refused, true, sid).verdict == InterruptRewindVerdict::UnknownShape, "interrupt: a refused response above the interrupt is never resent");
        }

        // nothing to take back
        {
            const auto shutdown = Join({ UserPrompt("u1", "", "x"), Partial("p1", "u1", "m1", false), InterruptRow("i1", "p1", false, true) });
            CHECK(PlanInterruptRewind(shutdown, true, sid).verdict == InterruptRewindVerdict::NotApplicable, "interrupt: a SHUTDOWN interrupt is Claude Code's own (it continues it)");
            const auto wentOn = EscDuringReply() + Join({ UserPrompt("u2", "i0000001", "never mind"), Reply("a2", "u2", "msg_2", "ok"), LastPrompt("a2", "never mind") });
            CHECK(PlanInterruptRewind(wentOn, true, sid).verdict == InterruptRewindVerdict::NotApplicable, "interrupt: the conversation went on after the Esc");
            const auto healthy = Join({ UserPrompt("u1", "", "x"), Reply("a1", "u1", "m", "ok"), LastPrompt("a1") });
            const auto hp = PlanInterruptRewind(healthy, true, sid);
            CHECK(hp.verdict == InterruptRewindVerdict::NotApplicable && hp.reason.empty(), "interrupt: a healthy transcript stops at the byte scan");
            CHECK(PlanInterruptRewind({}, true, sid).verdict == InterruptRewindVerdict::NotApplicable, "interrupt: an empty transcript");
            // an interrupt OLDER than the tail (the user went on, and the marker text sits in the history)
            const auto older = EscDuringReply() + Join({ UserPrompt("u3", "i0000001", "again"), Reply("a3", "u3", "msg_3", "done") });
            CHECK(PlanInterruptRewind(older, true, sid).verdict == InterruptRewindVerdict::NotApplicable, "interrupt: an older interrupt in the history is not the tail");
        }

        // idempotent: the marker's own line plans nothing
        {
            const auto first = PlanInterruptRewind(EscDuringReply(), true, sid);
            const auto again = PlanInterruptRewind(EscDuringReply() + first.markerLine + "\n", true, sid);
            CHECK(again.verdict == InterruptRewindVerdict::NotApplicable, "interrupt: a rewound transcript plans nothing (idempotent)");
            // ...and the classifier then sees a prompt it RESENDS (what the probe's resume did)
            const auto c = ClassifyResumeContinuation(EscDuringReply() + first.markerLine + "\n", true);
            CHECK(c.verdict == ResumeContinuation::ContinuesTurn || c.verdict == ResumeContinuation::ResendsPrompt, "interrupt: after the line, a resume continues the turn");
            const auto c2 = ClassifyResumeContinuation(EscDuringSecondTool() + PlanInterruptRewind(EscDuringSecondTool(), true, sid).markerLine + "\n", true);
            CHECK(c2.verdict == ResumeContinuation::ContinuesTurn && c2.tailKind == L"tool result", "interrupt: after the line, a tool-result tail continues the turn");
        }

        // torn, shapes, windows
        {
            auto torn = EscDuringReply();
            torn.pop_back();
            CHECK(PlanInterruptRewind(torn, true, sid).verdict == InterruptRewindVerdict::TornTail, "interrupt: a torn last line is never appended to");
            const auto twoReplies = Join({ UserPrompt("u1", "", "x"), Reply("a1", "u1", "msg_A", "done"), Partial("p1", "a1", "msg_B", false), InterruptRow("i1", "p1", false) });
            CHECK(PlanInterruptRewind(twoReplies, true, sid).verdict == InterruptRewindVerdict::UnknownShape, "interrupt: two replies above the interrupt");
            const auto all = EscDuringSecondTool();
            const auto cut = all.find("{\"parentUuid\":\"r0000001\""); // from the reminder attachment on
            CHECK(PlanInterruptRewind(all.substr(cut), false, sid).verdict == InterruptRewindVerdict::NeedMoreHistory, "interrupt: a short window asks for more history");
            CHECK(PlanInterruptRewind(all.substr(cut), true, sid).verdict == InterruptRewindVerdict::UnknownShape, "interrupt: the same bytes as a whole file are an unknown shape");
            const auto twoInterrupts = Join({ UserPrompt("u1", "", "x"), InterruptRow("i0", "u1", false), Partial("p1", "i0", "m1", false), InterruptRow("i1", "p1", false) });
            CHECK(PlanInterruptRewind(twoInterrupts, true, sid).verdict == InterruptRewindVerdict::UnknownShape, "interrupt: an earlier interrupt above this one");
        }

        // targets Claude Code never continues
        {
            const auto meta = Join({
                UserPrompt("u1", "", "<command-name>/handover</command-name>"),
                MetaUser("m1", "u1", "When the user types /handover, write the briefing"),
                Partial("p1", "m1", "msg_1", false),
                InterruptRow("i1", "p1", false),
            });
            const auto pm = PlanInterruptRewind(meta, true, sid);
            CHECK(pm.verdict == InterruptRewindVerdict::WouldNotContinue && pm.targetKind == L"meta" && pm.markerLine.empty(), "interrupt: a meta target is not offered");
            const auto local = Join({ UserPrompt("u1", "", "<local-command-stdout>ok</local-command-stdout>"), Partial("p1", "u1", "m1", false), InterruptRow("i1", "p1", false) });
            CHECK(PlanInterruptRewind(local, true, sid).targetKind == L"local command", "interrupt: a local command's echo is not offered");
            const auto denied = Join({
                UserPrompt("u1", "", "x"),
                ToolUse("a1", "u1", "msg_1", "toolu_1"),
                RejectedResult("x1", "a1", "toolu_1"),
                Partial("p1", "x1", "msg_2", false),
                InterruptRow("i1", "p1", false),
            });
            const auto pd = PlanInterruptRewind(denied, true, sid);
            CHECK(pd.verdict == InterruptRewindVerdict::WouldNotContinue && pd.targetKind == L"denied tool result", "interrupt: a denied tool result is not offered");
            const auto denialEnds = Join({
                UserPrompt("u1", "", "x"),
                ToolUse("a1", "u1", "msg_1", "toolu_1"),
                "{\"parentUuid\":\"a1\",\"isSidechain\":false,\"type\":\"user\",\"message\":{\"role\":\"user\",\"content\":[{\"type\":\"tool_result\",\"content\":\"no\",\"tool_use_id\":\"toolu_1\"}]},\"toolUseResult\":{\"stdout\":\"no\"},\"toolDenialEndsTurn\":true,\"uuid\":\"r1\",\"sessionId\":\"x\"}",
                Partial("p1", "r1", "msg_2", false),
                InterruptRow("i1", "p1", false),
            });
            CHECK(PlanInterruptRewind(denialEnds, true, sid).verdict == InterruptRewindVerdict::WouldNotContinue, "interrupt: a toolDenialEndsTurn result is not offered");
        }
    }

    // THE ASIDES (ApiErrorRewind.h, 2026-12-15): what the user ran beside the conversation after an Esc is stepped over, named,
    // and taken back with the interrupt; what ends, moves or goes on with the conversation is not.
    void TestInterruptAsides()
    {
        const std::wstring sid = L"5e551011-0000-4000-8000-000000000001";

        // 5e141ead itself: the interrupt behind "/login" and the restart's notice is planned, onto the tool result
        {
            const auto p = PlanInterruptRewind(EscThenLogin(), true, sid);
            CHECK(p.verdict == InterruptRewindVerdict::Rewind && p.targetUuid == L"r0000001" && p.targetKind == L"tool result",
                  "asides 5e141ead: the Esc behind /login and the restart's notice is taken back onto the last tool result");
            CHECK(p.interruptUuid == L"i0000001" && p.partialRows == 0 && p.rowsAfterInterrupt == 4, "asides 5e141ead: the interrupt right under the tool result, four rows after it");
            CHECK(p.asideRows == 4 && p.asides == std::vector<std::wstring>{ L"/login" }, "asides 5e141ead: caveat + echo + output + notice stepped over; only /login is named (the notice is Claude Code's)");
            const auto m = ParseMarker(p.markerLine);
            CHECK(m && m->StrAt(L"leafUuid") == L"r0000001" && m->BoolAt(L"explicit") && m->Find(L"rewound") == nullptr, "asides 5e141ead: the marker moves the leaf above the interrupt (the /login rows go with it)");
            // Before the line Claude Code waits (a local-command tail, the classifier's mirror); after it, the tool result continues
            const auto before = ClassifyResumeContinuation(EscThenLogin(), true);
            CHECK(before.verdict == ResumeContinuation::None && before.tailKind == L"local command", "asides 5e141ead: without the line the resume waits at the local command (what the four restarts met)");
            const auto after = ClassifyResumeContinuation(EscThenLogin() + p.markerLine + "\n", true);
            CHECK(after.verdict == ResumeContinuation::ContinuesTurn && after.tailKind == L"tool result", "asides 5e141ead: after the line the resume continues from the tool result");
            CHECK(PlanInterruptRewind(EscThenLogin() + p.markerLine + "\n", true, sid).verdict == InterruptRewindVerdict::NotApplicable, "asides 5e141ead: a rewound file plans nothing (idempotent)");
            // Its first restart's tail (before the notice existed) plans the same
            const auto firstRestart = EscThenLogin().substr(0, EscThenLogin().find("{\"parentUuid\":\"o0000001\""));
            const auto pf = PlanInterruptRewind(firstRestart, true, sid);
            CHECK(pf.verdict == InterruptRewindVerdict::Rewind && pf.targetUuid == L"r0000001" && pf.asideRows == 3, "asides 5e141ead: the first restart's tail (no notice yet) was plannable too");
        }

        // a `!` line after an Esc during a reply: named with its command, dropped with the interrupt (the user's pick)
        {
            const auto bytes = EscDuringReply() + Join({ Caveat("c1", "i0000001"), BashIn("b1", "c1", "git status"), BashOut("b2", "b1", "clean"), LastPrompt("b2") });
            const auto p = PlanInterruptRewind(bytes, true, sid);
            CHECK(p.verdict == InterruptRewindVerdict::Rewind && p.targetUuid == L"u0000001" && p.targetKind == L"prompt" && p.asides == std::vector<std::wstring>{ L"!git status" },
                  "asides: a ! line after the Esc is stepped over and named");
        }

        // 2.1.322's /reload-plugins: caveat + echo as user rows, its output as a system/local_command row (bookkeeping)
        {
            const auto bytes = EscDuringReply() + Join({ Caveat("c1", "i0000001"), CommandEcho("k1", "c1", "reload-plugins"), SystemLocalCommand("s1", "k1", "<local-command-stdout>Reloaded: 14 plugins</local-command-stdout>") });
            const auto p = PlanInterruptRewind(bytes, true, sid);
            CHECK(p.verdict == InterruptRewindVerdict::Rewind && p.asides == std::vector<std::wstring>{ L"/reload-plugins" } && p.asideRows == 2, "asides: a command whose output is a system row is stepped over too");
        }

        // several commands, in the order run; the question collapses the repeats
        {
            const auto bytes = EscDuringReply() + Join({
                                                      Caveat("c1", "i0000001"),
                                                      CommandEcho("k1", "c1", "login"),
                                                      CommandOut("o1", "k1", "Login interrupted"),
                                                      Caveat("c2", "o1"),
                                                      CommandEcho("k2", "c2", "login"),
                                                      CommandOut("o2", "k2", "Login successful"),
                                                      Caveat("c3", "o2"),
                                                      CommandEcho("k3", "c3", "model", "opus"),
                                                      CommandOut("o3", "k3", "Set model to Opus"),
                                                  });
            const auto p = PlanInterruptRewind(bytes, true, sid);
            CHECK(p.verdict == InterruptRewindVerdict::Rewind && p.asides == (std::vector<std::wstring>{ L"/login", L"/login", L"/model" }) && p.asideRows == 9, "asides: three commands in a row, oldest first");
            CHECK(DescribeAsidesForQuestion(p.asides) == L"/login \x00D7" L"2 and /model", "asides: the question collapses a repeated command");
        }

        // a lone caveat (a command that wrote nothing after it) and a stderr output are asides too
        {
            const auto lone = EscDuringReply() + Join({ Caveat("c1", "i0000001") });
            const auto pl = PlanInterruptRewind(lone, true, sid);
            CHECK(pl.verdict == InterruptRewindVerdict::Rewind && pl.asides.empty() && pl.asideRows == 1, "asides: a lone caveat is stepped over (and names nothing)");
            const auto failed = EscDuringReply() + Join({ Caveat("c1", "i0000001"), CommandEcho("k1", "c1", "mcp"), CommandOut("o1", "k1", "No MCP servers", true) });
            CHECK(PlanInterruptRewind(failed, true, sid).verdict == InterruptRewindVerdict::Rewind, "asides: a command's stderr output is stepped over");
        }

        // a transcript-only notice alone after the Esc (aa493be7, 2026-11-18: a previous restart's notice) no longer hides it
        {
            const auto bytes = EscDuringReply() + Join({ TaskNotice("n1", "i0000001", true) });
            const auto p = PlanInterruptRewind(bytes, true, sid);
            CHECK(p.verdict == InterruptRewindVerdict::Rewind && p.asideRows == 1 && p.asides.empty(), "asides: a resume's transcript-only notice after the Esc is stepped over");
        }

        // never stepped over: what goes on with, ends or moves the conversation
        {
            const auto prompt = EscDuringReply() + Join({ Caveat("c1", "i0000001"), CommandEcho("k1", "c1", "login"), CommandOut("o1", "k1", "Login successful"), UserPrompt("u2", "o1", "go on") });
            CHECK(PlanInterruptRewind(prompt, true, sid).verdict == InterruptRewindVerdict::NotApplicable, "asides: a prompt typed after the command went on with the conversation");
            const auto skill = EscDuringReply() + Join({ CommandEcho("k1", "i0000001", "np-function"), MetaUser("m1", "k1", "Base directory for this skill: ...") });
            CHECK(PlanInterruptRewind(skill, true, sid).verdict == InterruptRewindVerdict::NotApplicable, "asides: a prompt command (its meta expansion) is a request, never an aside");
            const auto skillLeaf = EscDuringReply() + Join({ CommandEcho("k1", "i0000001", "np-function"), MetaUser("m1", "k1", "Base directory for this skill: ..."), LastPrompt("k1", "x", true) });
            CHECK(PlanInterruptRewind(skillLeaf, true, sid).verdict == InterruptRewindVerdict::NotApplicable, "asides: a prompt command's echo is no aside even as the leaf (its expansion is its child)");
            const auto compact = EscDuringReply() + Join({ Caveat("c1", "i0000001"), CommandEcho("k1", "c1", "compact"), CommandOut("o1", "k1", "Compacted") });
            CHECK(PlanInterruptRewind(compact, true, sid).verdict == InterruptRewindVerdict::NotApplicable, "asides: /compact ends the walk (never reach across a compaction)");
            const auto clear = EscDuringReply() + Join({ CommandEcho("k1", "i0000001", "clear"), CommandOut("o1", "k1", "") });
            CHECK(PlanInterruptRewind(clear, true, sid).verdict == InterruptRewindVerdict::NotApplicable, "asides: /clear ends the walk");
            const auto upper = EscDuringReply() + Join({ CommandEcho("k1", "i0000001", "Resume") });
            CHECK(PlanInterruptRewind(upper, true, sid).verdict == InterruptRewindVerdict::NotApplicable, "asides: a boundary command matches without case");
            const auto oldResume = EscDuringReply() + Join({ SystemLocalCommand("s1", "i0000001", "<command-name>/resume</command-name>\\n<command-message>resume</command-message>") });
            CHECK(PlanInterruptRewind(oldResume, true, sid).verdict == InterruptRewindVerdict::NotApplicable, "asides: the older strata's system-row echo of /resume ends the walk too");
            const auto oldStatus = EscDuringReply() + Join({ SystemLocalCommand("s1", "i0000001", "<command-name>/status</command-name>\\n<command-message>status</command-message>") });
            CHECK(PlanInterruptRewind(oldStatus, true, sid).verdict == InterruptRewindVerdict::Rewind, "asides: the older strata's system-row echo of /status stays bookkeeping (as it always was)");
            const auto wake = EscDuringReply() + Join({ TaskNotice("n1", "i0000001", false) });
            CHECK(PlanInterruptRewind(wake, true, sid).verdict == InterruptRewindVerdict::NotApplicable, "asides: a task notification that starts a turn is no aside");
            const auto bashWake = EscDuringReply() + Join({ UserString("w1", "i0000001", "<bash-notification><shell-id>s1</shell-id></bash-notification>") });
            CHECK(PlanInterruptRewind(bashWake, true, sid).verdict == InterruptRewindVerdict::NotApplicable, "asides: a background shell's <bash-notification> wake is no `!` line");
            // a command written after the Esc on ANOTHER branch is not the conversation going on; a prompt there is
            const auto otherBranch = EscDuringReply() + Join({ UserPrompt("u9", "u0000001", "elsewhere"), LastPrompt("i0000001", "x", true) });
            CHECK(PlanInterruptRewind(otherBranch, true, sid).verdict == InterruptRewindVerdict::NotApplicable, "asides: a real message written after the Esc still counts as going on (the belt)");
        }

        // asides typed INSIDE the interrupted turn: stepped over on the way up to the turn's own user row...
        {
            const auto bytes = Join({
                UserPrompt("u1", "", "x"),
                ToolUse("a1", "u1", "msg_1", "toolu_1"),
                ToolResult("r1", "a1", "toolu_1"),
                Caveat("c1", "r1"),
                CommandEcho("k1", "c1", "model"),
                CommandOut("o1", "k1", "Set model to Sonnet"),
                Partial("p1", "o1", "msg_2", false),
                InterruptRow("i1", "p1", false),
            });
            const auto p = PlanInterruptRewind(bytes, true, sid);
            CHECK(p.verdict == InterruptRewindVerdict::Rewind && p.targetUuid == L"r1" && p.partialRows == 1 && p.asideRows == 3 && p.asides.empty(),
                  "asides: a /model typed while the reply streamed is stepped over above the interrupt (counted, not named)");
            // ...also when the command landed between two rows of ONE reply
            const auto inside = Join({
                UserPrompt("u1", "", "x"),
                Partial("p1", "u1", "msg_1", true),
                Caveat("c1", "p1"),
                CommandEcho("k1", "c1", "model"),
                CommandOut("o1", "k1", "Set model to Sonnet"),
                Partial("p2", "o1", "msg_1", false),
                InterruptRow("i1", "p2", false),
            });
            const auto pi = PlanInterruptRewind(inside, true, sid);
            CHECK(pi.verdict == InterruptRewindVerdict::Rewind && pi.targetUuid == L"u1" && pi.partialRows == 2, "asides: a command between two rows of one reply is stepped over");
        }

        // ...but never past a reply ABOVE them: then the interrupted reply answered them (2.1.220 replied to a `!` line)
        {
            const auto bytes = Join({
                UserPrompt("u1", "", "x"),
                Reply("a1", "u1", "msg_A", "done"),
                TurnDuration("t1", "a1"),
                BashIn("b1", "t1", "npx wrangler login"),
                BashOut("b2", "b1", "logged in"),
                Partial("p1", "b2", "msg_B", false),
                InterruptRow("i1", "p1", false),
            });
            const auto p = PlanInterruptRewind(bytes, true, sid);
            CHECK(p.verdict == InterruptRewindVerdict::Rewind && p.targetUuid == L"b2" && p.targetKind == L"local command" && ClassifyResumeContinuation(bytes + p.markerLine + "\n", true).verdict == ResumeContinuation::ContinuesTurn,
                  "asides: a reply that answered a ! line is never stepped past into the finished turn above; a resume answers the line again");
            // The older form: under the caveat the model is told not to answer the line, and a resume waits at it.
            const auto old = Join({
                UserPrompt("u1", "", "x"),
                Reply("a1", "u1", "msg_A", "done"),
                Caveat("v1", "a1"),
                BashIn("b1", "v1", "npx wrangler login"),
                BashOut("b2", "b1", "logged in"),
                Partial("p1", "b2", "msg_B", false),
                InterruptRow("i1", "p1", false),
            });
            const auto q = PlanInterruptRewind(old, true, sid);
            CHECK(q.verdict == InterruptRewindVerdict::WouldNotContinue && q.targetUuid == L"b2" && q.targetKind == L"local command" && q.markerLine.empty(), "asides: under the old caveat nothing would go on from it (not offered)");
        }
    }

    // THE ASIDES for the API-error take-back: "Please run /login" -> /login is still the error the take-back is for, and the
    // automatic restart's gate agrees.
    void TestApiErrorAsides()
    {
        const std::wstring sid = L"5e551011-0000-4000-8000-000000000001";
        const auto signIn = Join({
            UserPrompt("u1", "", "Finish this"),
            ToolUse("a1", "u1", "msg_1", "toolu_1"),
            ToolResult("r1", "a1", "toolu_1"),
            ApiError("e1", "r1", "Not logged in - Please run /login", false),
            TurnDuration("t1", "e1"),
            Caveat("c1", "t1"),
            CommandEcho("k1", "c1", "login"),
            CommandOut("o1", "k1", "Login successful"),
            LastPrompt("c1"),
        });
        const auto p = PlanApiErrorRewind(signIn, true, sid);
        CHECK(p.verdict == ApiErrorRewindVerdict::Rewind && p.targetUuid == L"r1" && p.targetKind == L"tool result" && p.asides == std::vector<std::wstring>{ L"/login" } && p.asideRows == 3,
              "api-error asides: the error behind a /login is taken back onto the tool result, the /login named");
        CHECK(DecideConnectionLostRestartFromPlan(p, 0, AutoRestartHistory{}).verdict == ConnectionLostPlanVerdict::Restart, "api-error asides: the automatic restart's transcript gate lets the sign-in heal through");
        CHECK(PlanApiErrorRewind(signIn + p.markerLine + "\n", true, sid).verdict == ApiErrorRewindVerdict::NotApplicable, "api-error asides: idempotent");

        const auto shell = Join({ UserPrompt("u1", "", "x"), ApiError("e1", "u1", "API Error: Overloaded", false), Caveat("c1", "e1"), BashIn("b1", "c1", "ls"), BashOut("b2", "b1", "a b") });
        const auto ps = PlanApiErrorRewind(shell, true, sid);
        CHECK(ps.verdict == ApiErrorRewindVerdict::Rewind && ps.targetUuid == L"u1" && ps.targetKind == L"prompt" && ps.asides == std::vector<std::wstring>{ L"!ls" }, "api-error asides: a ! line after the error is stepped over and named");

        const auto wentOn = signIn + Join({ UserPrompt("u2", "o1", "continue") });
        CHECK(PlanApiErrorRewind(wentOn, true, sid).verdict == ApiErrorRewindVerdict::NotApplicable, "api-error asides: a prompt after the /login went on with the conversation");
        const auto compacted = Join({ UserPrompt("u1", "", "x"), ApiError("e1", "u1", "API Error: Overloaded", false), Caveat("c1", "e1"), CommandEcho("k1", "c1", "compact"), CommandOut("o1", "k1", "Compacted") });
        CHECK(PlanApiErrorRewind(compacted, true, sid).verdict == ApiErrorRewindVerdict::NotApplicable, "api-error asides: /compact ends the walk");

        // a response that answered a `!` line: its target is that line, whose output a resume answers again (2.1.322 and later) ...
        const std::string cut = "API Error: Connection lost mid-response. The response above may be incomplete.";
        const auto answered = Join({ UserPrompt("u1", "", "x"), Reply("a1", "u1", "msg_A", "done"), BashIn("b1", "a1", "ls"), BashOut("b2", "b1", "a b"), Partial("p1", "b2", "msg_B", false), ApiError("e1", "p1", cut, true) });
        const auto pa = PlanApiErrorRewind(answered, true, sid);
        CHECK(pa.verdict == ApiErrorRewindVerdict::Rewind && pa.targetUuid == L"b2" && pa.targetKind == L"local command" && ApiErrorTakeBackContinues(pa) &&
                  ClassifyResumeContinuation(answered + pa.markerLine + "\n", true).verdict == ResumeContinuation::ContinuesTurn,
              "api-error asides: a response that answered a ! line lands on that line, and a resume answers it again");
        CHECK(DecideConnectionLostRestartFromPlan(pa, 0, AutoRestartHistory{}).verdict == ConnectionLostPlanVerdict::Restart, "api-error asides: ...so the automatic restart restarts it");
        // ... but not in the older form, whose caveat tells the model not to answer: no question, no restart
        const auto caveat = Join({ UserPrompt("u1", "", "x"), Reply("a1", "u1", "msg_A", "done"), Caveat("v1", "a1"), BashIn("b1", "v1", "ls"), BashOut("b2", "b1", "a b"), Partial("p1", "b2", "msg_B", false), ApiError("e1", "p1", cut, true) });
        const auto pc = PlanApiErrorRewind(caveat, true, sid);
        CHECK(pc.verdict == ApiErrorRewindVerdict::Rewind && pc.targetUuid == L"b2" && !ApiErrorTakeBackContinues(pc) && DecideConnectionLostRestartFromPlan(pc, 0, AutoRestartHistory{}).verdict == ConnectionLostPlanVerdict::WouldNotContinue,
              "api-error asides: under the old caveat the line promises no continuation, and the automatic restart leaves it alone");
    }

    void TestResumeClassifier()
    {
        // e3: the source waits on its second request (a tool result, then a reminder attachment): a fork continues
        {
            const auto bytes = Join({
                UserPrompt("u1", "", "e3 prompt"),
                ToolUse("a1", "u1", "msg_1", "toolu_1"),
                ToolResult("r1", "a1", "toolu_1", "one"),
                Attachment("g1", "r1", "total_tokens_reminder"),
                LastPrompt("g1", "e3 prompt"),
            });
            const auto c = ClassifyResumeContinuation(bytes, true);
            CHECK(c.verdict == ResumeContinuation::ContinuesTurn && c.tailKind == L"tool result" && c.droppedTool.empty(), "classify e3: a tool-result tail continues the turn");
        }
        // e3b: the source is INSIDE a Bash call (no result yet): the call is dropped and run again
        {
            const auto bytes = Join({
                UserPrompt("u1", "", "e3b prompt"),
                Attachment("g1", "u1", "prompt_snapshot"),
                ToolCall("a1", "g1", "msg_1", "toolu_1", "Bash"),
            });
            const auto c = ClassifyResumeContinuation(bytes, true);
            CHECK(c.verdict == ResumeContinuation::ContinuesTurn && c.droppedTool == L"Bash", "classify e3b: a call in flight is dropped and its tool named");
            const auto thinking = Join({
                UserPrompt("u1", "", "think first"),
                "{\"parentUuid\":\"u1\",\"isSidechain\":false,\"message\":{\"id\":\"msg_1\",\"role\":\"assistant\",\"content\":[{\"type\":\"thinking\",\"thinking\":\"\",\"signature\":\"x\"}]},\"type\":\"assistant\",\"uuid\":\"t1\",\"sessionId\":\"x\"}",
                ToolCall("a1", "t1", "msg_1", "toolu_1", "Edit"),
            });
            const auto ct = ClassifyResumeContinuation(thinking, true);
            CHECK(ct.verdict == ResumeContinuation::ResendsPrompt && ct.droppedTool == L"Edit" && ct.promptText == L"think first", "classify: a call's orphan thinking goes with it, and the prompt is resent");
            const auto text = Join({ UserPrompt("u1", "", "x"), Partial("p1", "u1", "msg_1", false), ToolCall("a1", "p1", "msg_1", "toolu_1", "Bash") });
            const auto cx = ClassifyResumeContinuation(text, true);
            CHECK(cx.verdict == ResumeContinuation::ResendsPrompt && cx.droppedTool == L"Bash", "classify: a dropped call takes its own response's text with it, and the prompt is resent");
        }
        // finished turns
        {
            const auto reply = Join({ UserPrompt("u1", "", "x"), Reply("a1", "u1", "m1", "done"), TurnDuration("t1", "a1"), LastPrompt("t1") });
            const auto c = ClassifyResumeContinuation(reply, true);
            CHECK(c.verdict == ResumeContinuation::None && c.tailKind == L"reply", "classify: a finished reply");
            CHECK(ClassifyResumeContinuation(EscDuringReply(), true).verdict == ResumeContinuation::None, "classify: a user interrupt is a finished turn");
            const auto shutdown = Join({ UserPrompt("u1", "", "x"), Partial("p1", "u1", "m1", false), InterruptRow("i1", "p1", false, true) });
            CHECK(ClassifyResumeContinuation(shutdown, true).verdict == ResumeContinuation::ContinuesTurn, "classify: a shutdown interrupt continues");
            const auto meta = Join({ UserPrompt("u1", "", "x"), Reply("a1", "u1", "m1", "ok"), MetaUser("m2", "a1", "some meta") });
            CHECK(ClassifyResumeContinuation(meta, true).verdict == ResumeContinuation::None, "classify: a meta tail waits");
            const auto metaUnderAttachment = meta + Join({ Attachment("g9", "m2", "date") });
            CHECK(ClassifyResumeContinuation(metaUnderAttachment, true).verdict == ResumeContinuation::ContinuesTurn, "classify: a meta row under an attachment tail continues (bfo's attachment branch)");
            const auto compact = Join({ "{\"parentUuid\":null,\"isSidechain\":false,\"type\":\"user\",\"message\":{\"role\":\"user\",\"content\":\"summary\"},\"isCompactSummary\":true,\"uuid\":\"cs1\",\"sessionId\":\"x\"}" });
            CHECK(ClassifyResumeContinuation(compact, true).verdict == ResumeContinuation::None, "classify: a compaction summary tail waits");
            const auto denied = Join({ UserPrompt("u1", "", "x"), ToolUse("a1", "u1", "msg_1", "toolu_1"), RejectedResult("x1", "a1", "toolu_1") });
            CHECK(ClassifyResumeContinuation(denied, true).verdict == ResumeContinuation::None, "classify: a rejected tool result waits");
            const auto local = Join({ UserPrompt("u1", "", "<command-name>/model</command-name>") });
            CHECK(ClassifyResumeContinuation(local, true).verdict == ResumeContinuation::None, "classify: a local command waits");
        }
        // continued turns
        {
            const auto prompt = Join({ UserPrompt("u1", "", "Fix the bug\\nsecond line") }); // a JSON "\n" escape (one JSONL line)
            const auto c = ClassifyResumeContinuation(prompt, true);
            CHECK(c.verdict == ResumeContinuation::ResendsPrompt && c.promptText == L"Fix the bug", "classify: a bare prompt is resent (its first line kept)");
            const auto transient = Join({ UserPrompt("u1", "", "x"), ToolUse("a1", "u1", "m1", "toolu_1"), ToolResult("r1", "a1", "toolu_1"), ApiError("e1", "r1", "API Error: Overloaded", false) });
            CHECK(ClassifyResumeContinuation(transient, true).verdict == ResumeContinuation::ContinuesTurn, "classify: a transient API error tail is stepped over");
            const auto refused = Join({ UserPrompt("u1", "", "x"), ApiError("e1", "u1", "API Error: refused", false, "refusal") });
            CHECK(ClassifyResumeContinuation(refused, true).verdict == ResumeContinuation::None, "classify: a refusal is a finished turn");
        }
        // the loader's leaf rules
        {
            const auto rewound = Join({ UserPrompt("u1", "", "x"), Reply("a1", "u1", "m1", "ok"), UserPrompt("u2", "a1", "y"), LastPromptRewound("u2") });
            const auto c = ClassifyResumeContinuation(rewound, true);
            CHECK(c.verdict == ResumeContinuation::None && c.tailKind == L"rewound", "classify: Claude Code's own rewind continues nothing");
            // a partial last line (a running session's file mid-write) is ignored
            auto midWrite = Join({ UserPrompt("u1", "", "x"), ToolUse("a1", "u1", "m1", "toolu_1"), ToolResult("r1", "a1", "toolu_1") });
            midWrite += "{\"parentUuid\":\"r1\",\"isSidechain\":false,\"type\":\"assist";
            CHECK(ClassifyResumeContinuation(midWrite, true).verdict == ResumeContinuation::ContinuesTurn, "classify: a partial last line is ignored");
            CHECK(ClassifyResumeContinuation({}, true).verdict == ResumeContinuation::None, "classify: an empty transcript");
        }
    }

    // ===== THE BURIED TURN (ApiErrorRewind.h; HOOKS.md "Interrupted turns", situation D) =====
    //
    // The shapes are those of the three sessions a day of four unclean Windows restarts left waiting (6c43a7ab, a758e315 and
    // d2d131c7: 2026-12-24, Claude Code 2.1.355) and of the probe that measured what 2.1.322 and 2.1.355 do with each tail
    // (tools/interrupt-probe/buried_probe.py), with dummy text.
    constexpr const wchar_t* kWideSid = L"5e551011-0000-4000-8000-000000000001"; // kSid, for the planners
    constexpr const wchar_t* kNoteStamp = L"2026-12-24T18:53:44.130Z";
    // The question tool whose open dialog all three sessions lost (its row is written only once it is answered or cut).
    constexpr const char* kQuestionTool = "mcp__ask-user-html-question__AskUserHtmlQuestion";

    // A uuid source for the planner's notes: ...d001, ...d002, ... so that every line it writes can be checked member for member.
    std::function<std::wstring()> CountedUuids()
    {
        return [n = 0xd000]() mutable {
            wchar_t uuid[40]{};
            swprintf_s(uuid, L"b0e1f2a3-0000-4000-8000-%012x", static_cast<unsigned>(++n));
            return std::wstring{ uuid };
        };
    }

    // Claude Code's own continuation row, with the members 2.1.355 gives it (a note copies its session facts from such a row).
    std::string Continued(const std::string& uuid, const std::string& parent, const std::string& text = "Continue from where you left off.")
    {
        return "{\"parentUuid\":" + Parent(parent) + ",\"isSidechain\":false,\"type\":\"user\",\"message\":{\"role\":\"user\",\"content\":[{\"type\":\"text\",\"text\":" + Q(text) +
               "}]},\"isMeta\":true,\"rowSource\":\"harness\",\"uuid\":" + Q(uuid) +
               ",\"timestamp\":\"2026-12-24T16:45:53.000Z\",\"turnPosition\":{\"promptIndex\":3,\"turnIndex\":7},\"userType\":\"external\",\"entrypoint\":\"cli\",\"cwd\":\"K:\\\\source\\\\\xD7\x90\xD7\x91\",\"sessionId\":" + Q(kSid) +
               ",\"version\":\"2.1.355\",\"gitBranch\":\"main\",\"slug\":\"quiet-river\"}";
    }

    // Claude Code's filler reply of a resume that had nothing to answer.
    std::string NoResponse(const std::string& uuid, const std::string& parent)
    {
        return "{\"parentUuid\":" + Parent(parent) + ",\"isSidechain\":false,\"type\":\"assistant\",\"message\":{\"id\":\"f1113701\",\"model\":\"<synthetic>\",\"role\":\"assistant\",\"stop_reason\":\"stop_sequence\",\"stop_sequence\":\"\",\"type\":\"message\",\"content\":[{\"type\":\"text\",\"text\":\"No response requested.\"}]}" +
               Common(uuid, "2026-12-24T16:45:54.000Z") + "}";
    }

    // The line 2.1.35x keeps beside a request: the request's last message, so it repeats the continuation's words, and it can be
    // larger than the planners' first window (280,828 bytes in d2d131c7).
    std::string RequestBlob(size_t bytes)
    {
        return std::string{ "{\"type\":\"api-request-blob\",\"sessionId\":\"" } + kSid + "\",\"hash\":\"00ff\",\"message\":{\"role\":\"user\",\"content\":[{\"tool_use_id\":\"toolu_1\",\"type\":\"tool_result\",\"content\":\"" + std::string(bytes, 'x') +
               "\"},{\"type\":\"text\",\"text\":\"Continue from where you left off.\"}]}}";
    }

    // The text a skill added to its turn, under the Skill call's result, and the note under a picture Claude read: meta rows that
    // Claude Code marks as part of the turn they stand in (2.1.35x). `marks` holds the members that do it.
    std::string CompanionRow(const std::string& uuid, const std::string& parent, const std::string& text, const std::string& marks)
    {
        return "{\"parentUuid\":" + Parent(parent) + ",\"isSidechain\":false,\"type\":\"user\",\"message\":{\"role\":\"user\",\"content\":[{\"type\":\"text\",\"text\":" + Q(text) + "}]},\"isMeta\":true" + marks +
               Common(uuid, "2026-12-24T16:44:00.000Z") + "}";
    }
    std::string SkillText(const std::string& uuid, const std::string& parent)
    {
        return CompanionRow(uuid, parent, "Base directory for this skill: x", ",\"turnCompanion\":true,\"sourceToolUseID\":\"toolu_s\"");
    }
    std::string ImageNote(const std::string& uuid, const std::string& parent)
    {
        return CompanionRow(uuid, parent, "[Image: original 735x2400, displayed at 612x2000.]", ",\"turnCompanion\":true");
    }

    // The summary a compaction starts the conversation again with.
    std::string CompactSummary(const std::string& uuid, const std::string& parent)
    {
        return "{\"parentUuid\":" + Parent(parent) + ",\"isSidechain\":false,\"type\":\"user\",\"isCompactSummary\":true,\"message\":{\"role\":\"user\",\"content\":\"This session is being continued from a previous conversation.\"}" +
               Common(uuid, "2026-12-24T16:44:00.000Z") + "}";
    }

    // The system row that marks where a compaction cut the conversation, and an old build's progress row.
    std::string CompactBoundary(const std::string& uuid, const std::string& parent)
    {
        return "{\"parentUuid\":" + Parent(parent) + ",\"isSidechain\":false,\"type\":\"system\",\"subtype\":\"compact_boundary\",\"content\":\"Conversation compacted\"" + Common(uuid, "2026-12-24T16:44:00.000Z") + "}";
    }
    std::string ProgressRow(const std::string& uuid, const std::string& parent)
    {
        return "{\"parentUuid\":" + Parent(parent) + ",\"isSidechain\":false,\"type\":\"progress\",\"data\":{\"type\":\"hook_progress\"}" + Common(uuid, "2026-12-24T16:44:00.000Z") + "}";
    }

    // A tool result whose denial ended the turn (toolDenialEndsTurn): Claude Code never goes on from its batch.
    std::string DenialThatEndsTheTurn(const std::string& uuid, const std::string& parent, const std::string& toolId)
    {
        return "{\"parentUuid\":" + Parent(parent) + ",\"isSidechain\":false,\"type\":\"user\",\"message\":{\"role\":\"user\",\"content\":[{\"type\":\"tool_result\",\"content\":\"no\",\"tool_use_id\":" + Q(toolId) +
               "}]},\"toolUseResult\":{\"stdout\":\"no\"},\"toolDenialEndsTurn\":true" + Common(uuid, "2026-12-24T16:44:00.000Z") + "}";
    }

    // A system/informational row, the kind of the take-back's notes (the planner's own are checked against the exact text elsewhere).
    std::string SystemNote(const std::string& uuid, const std::string& parent)
    {
        return "{\"parentUuid\":" + Parent(parent) + ",\"isSidechain\":false,\"type\":\"system\",\"subtype\":\"informational\",\"content\":\"a note\",\"isMeta\":false,\"level\":\"info\"" + Common(uuid, "2026-12-24T16:40:00.000Z") + "}";
    }

    // 6c43a7ab: a finished step, the file-change notes of the next request, and the continuation the app's end cut while Claude's
    // question was on the screen.
    std::string BuriedUnderNotes()
    {
        return Join({
            UserPrompt("u0000001", "", "add the component coverage"),
            ToolCall("a0000001", "u0000001", "msg_1", "toolu_1", "Edit"),
            ToolResult("r0000001", "a0000001", "toolu_1", "updated"),
            Attachment("g0000001", "r0000001", "edited_text_file"),
            Attachment("g0000002", "g0000001", "edited_text_file"),
            RequestBlob(2400),
            FileHistorySnapshot(),
            Continued("c0000001", "g0000002"),
            LastPrompt("c0000001", "add the component coverage"),
            CostState(),
        });
    }

    // a758e315: the question's own row was written this time; it hangs BESIDE the continuation, from the same note.
    std::string BuriedBesideLostCall()
    {
        return Join({
            UserPrompt("u0000001", "", "deep dive"),
            ToolCall("a0000001", "u0000001", "msg_1", "toolu_1", "Edit"),
            ToolResult("r0000001", "a0000001", "toolu_1", "updated"),
            Attachment("g0000001", "r0000001", "edited_text_file"),
            ToolCall("q0000001", "g0000001", "msg_2", "toolu_2", kQuestionTool),
            Continued("c0000001", "g0000001"),
            RequestBlob(1100),
            LastPrompt("c0000001", "deep dive"),
            CostState(),
        });
    }

    // d2d131c7: the question and the sentence before it hang beside the continuation, and one request line fills more than the
    // planners' first window.
    std::string BuriedBehindBigLine()
    {
        return Join({
            UserPrompt("u0000001", "", "the article series"),
            ToolCall("a0000001", "u0000001", "msg_1", "toolu_1", "Write"),
            ToolResult("r0000001", "a0000001", "toolu_1", "written"),
            Partial("p0000001", "r0000001", "msg_2", false),
            ToolCall("q0000001", "p0000001", "msg_2", "toolu_2", kQuestionTool),
            LastPrompt("q0000001", "the article series"),
            Continued("c0000001", "r0000001"),
            RequestBlob(280 * 1024),
            LastPrompt("c0000001", "the article series"),
            CostState(),
        });
    }

    // What the real claude.exe did with one tail, and what the planner must make of it.
    struct MeasuredTail
    {
        const char* name;
        std::string bytes;
        ResumeContinuation verdict; // None = the resumed claude WAITED; the other two = it went on (a request was seen)
        const wchar_t* target; // the message the take-back points back at; nullptr = nothing to take back here
        size_t closed{ 0 }; // how many rows get the two notes
    };

    // The shapes over a finished step that hang from the row `at`: the step's result `r1`, or an attachment under it. A row's own
    // name says nothing about where it hangs, so the same table is asked twice. `base` holds everything down to `at`.
    std::vector<MeasuredTail> TailsUnder(const std::string& base, const std::string& at)
    {
        const std::string cut = "API Error: Server error mid-response. The response above may be incomplete.";
        const auto model = [](const std::string& parent) {
            return Join({ Caveat("v1", parent), CommandEcho("k1", "v1", "model"), CommandOut("o1", "k1", "Kept model as Opus"), LastPrompt("o1") });
        };
        return {
            // ---- API errors: the walk goes past one, and past a response that had only been thinking
            { "an error before any output", base + Join({ ApiError("e1", at, "API Error: Connection error.", false), LastPrompt("e1") }), ResumeContinuation::ContinuesTurn, nullptr },
            { "thinking, then the error", base + Join({ Partial("t1", at, "msg_B", true), ApiError("e1", "t1", cut, true), LastPrompt("e1") }), ResumeContinuation::ContinuesTurn, nullptr },
            { "thinking, the error, its turn_duration", base + Join({ Partial("t1", at, "msg_B", true), ApiError("e1", "t1", cut, true), TurnDuration("w1", "e1"), LastPrompt("w1") }), ResumeContinuation::ContinuesTurn, nullptr },
            { "thinking and text, then the error", base + Join({ Partial("t1", at, "msg_B", true), Partial("p1", "t1", "msg_B", false), ApiError("e1", "p1", cut, true), LastPrompt("e1") }), ResumeContinuation::None, nullptr },
            // ---- Claude Code's own continuation row, a dead end the loader puts back
            { "the continuation", base + Join({ Continued("c1", at), LastPrompt("c1") }), ResumeContinuation::None, L"r1", 1 },
            { "the continuation, a system row", base + Join({ Continued("c1", at), TurnDuration("w1", "c1"), LastPrompt("w1") }), ResumeContinuation::None, L"r1", 1 },
            // Under an attachment the two keep each other out (it has two rows below it then), so only the one gone past is closed.
            { "two continuations side by side", base + Join({ Continued("c1", at), Continued("c2", at), LastPrompt("c2") }), ResumeContinuation::None, L"r1", at == "r1" ? size_t{ 2 } : size_t{ 1 } },
            { "a rewind's line over the continuation", base + Join({ Continued("c1", at), LastPrompt("c1"), LastPrompt(at, "x", true) }), ResumeContinuation::None, L"r1", 1 },
            { "an error taken back, the continuation", base + Join({ Partial("t1", at, "msg_B", true), ApiError("e1", "t1", cut, true), LastPrompt("e1"), LastPrompt("r1", "x", true), Continued("c1", at), LastPrompt("c1") }), ResumeContinuation::None, L"r1", 1 },
            { "the lost question beside the continuation", base + Join({ ToolCall("q1", at, "msg_Q", "toolu_q", kQuestionTool), Continued("c1", at), LastPrompt("c1") }), ResumeContinuation::None, L"r1", 1 },
            { "a sentence and the lost question beside it", base + Join({ Partial("p1", at, "msg_Q", false), ToolCall("q1", "p1", "msg_Q", "toolu_q", kQuestionTool), Continued("c1", at), LastPrompt("c1") }), ResumeContinuation::None, L"r1", 1 },
            { "one of two parallel calls lost, the continuation",
              base + Join({ ToolCall("a2", at, "msg_K", "toolu_k1", "Bash"), ToolCall("a3", "a2", "msg_K", "toolu_k2", "Bash"), ToolResult("r2", "a2", "toolu_k1"), Continued("c1", "r2"), LastPrompt("c1") }), ResumeContinuation::None, L"r2", 1 },
            // ---- ...and where something hangs from it that is no dead end, the loader leaves it out by itself
            { "the continuation, thinking", base + Join({ Continued("c1", at), Partial("t1", "c1", "msg_B", true), LastPrompt("t1") }), ResumeContinuation::None, L"r1", 0 },
            { "the continuation, /model", base + Join({ Continued("c1", at) }) + model("c1"), ResumeContinuation::None, L"r1", 0 },
            { "the continuation, an attachment", base + Join({ Continued("c1", at), Attachment("g1", "c1", "date"), LastPrompt("g1") }), ResumeContinuation::ContinuesTurn, nullptr },
            { "the continuation, an attachment, the continuation", base + Join({ Continued("c1", at), Attachment("g1", "c1", "date"), Continued("c2", "g1"), LastPrompt("c2") }), ResumeContinuation::None, L"c1", 1 },
            { "the continuation, a call without a result", base + Join({ Continued("c1", at), ToolCall("a2", "c1", "msg_B", "toolu_2", "Bash"), LastPrompt("a2") }), ResumeContinuation::ContinuesTurn, nullptr },
            // ---- the other planners' ends stay theirs
            { "the continuation, an API error", base + Join({ Continued("c1", at), ApiError("e1", "c1", "API Error: Connection error.", false), LastPrompt("e1") }), ResumeContinuation::None, nullptr },
            { "the continuation, thinking, an API error", base + Join({ Continued("c1", at), Partial("t1", "c1", "msg_B", true), ApiError("e1", "t1", cut, true), LastPrompt("e1") }), ResumeContinuation::None, nullptr },
            { "the continuation, the user's Esc", base + Join({ Continued("c1", at), InterruptRow("i1", "c1", false), LastPrompt("i1") }), ResumeContinuation::None, nullptr },
            // ---- a response that was cut
            { "thinking alone", base + Join({ Partial("t1", at, "msg_B", true), LastPrompt("t1") }), ResumeContinuation::ContinuesTurn, nullptr },
            { "text alone", base + Join({ Partial("p1", at, "msg_B", false), LastPrompt("p1") }), ResumeContinuation::None, nullptr },
            { "text and a call of one response", base + Join({ Partial("p1", at, "msg_B", false), ToolCall("a2", "p1", "msg_B", "toolu_2", "Bash"), LastPrompt("a2") }), ResumeContinuation::ContinuesTurn, nullptr },
            { "a reply, a call of another response", base + Join({ Partial("p1", at, "msg_B", false), ToolCall("a2", "p1", "msg_C", "toolu_2", "Bash"), LastPrompt("a2") }), ResumeContinuation::None, nullptr },
            // ---- a skill's text and the note under a picture are judged by the result they belong to; any other meta row is an end
            { "a skill's text", base + Join({ SkillText("m1", at), LastPrompt("m1") }), ResumeContinuation::ContinuesTurn, nullptr },
            { "a skill's text, the continuation", base + Join({ SkillText("m1", at), Continued("c1", "m1"), LastPrompt("c1") }), ResumeContinuation::None, L"m1", 1 },
            { "a picture's note", base + Join({ ImageNote("m1", at), LastPrompt("m1") }), ResumeContinuation::ContinuesTurn, nullptr },
            { "a picture's note, the continuation", base + Join({ ImageNote("m1", at), Continued("c1", "m1"), LastPrompt("c1") }), ResumeContinuation::None, L"m1", 1 },
            { "a rewind's line at a picture's note over the continuation", base + Join({ ImageNote("m1", at), Continued("c1", "m1"), LastPrompt("c1"), LastPrompt("m1", "x", true) }), ResumeContinuation::None, L"m1", 1 },
            { "another meta row", base + Join({ MetaUser("m1", at, "Some meta text."), LastPrompt("m1") }), ResumeContinuation::None, nullptr },
            // ---- what the user ran over a cut-off turn
            { "/model", base + model(at), ResumeContinuation::None, L"r1", 0 },
            { "the placeholder, /model", base + Join({ NoResponse("h1", at) }) + model("h1"), ResumeContinuation::None, L"r1", 0 },
            { "a ! line", base + Join({ BashIn("b1", at, "git status"), BashOut("b2", "b1", "clean"), LastPrompt("b2") }), ResumeContinuation::ContinuesTurn, nullptr },
            { "the continuation, a ! line", base + Join({ Continued("c1", at), BashIn("b1", "c1", "git status"), BashOut("b2", "b1", "clean"), LastPrompt("b2") }), ResumeContinuation::ContinuesTurn, nullptr },
            { "a ! line under the old caveat", base + Join({ Caveat("v1", at), BashIn("b1", "v1", "git status"), BashOut("b2", "b1", "clean"), LastPrompt("b2") }), ResumeContinuation::None, L"r1", 0 },
            { "a ! line without its output", base + Join({ BashIn("b1", at, "git status"), LastPrompt("b1") }), ResumeContinuation::None, L"r1", 0 },
        };
    }

    // Turns that a prompt or a command began over a finished reply, and the finished reply itself.
    std::vector<MeasuredTail> TailsOverAReply(const std::string& done)
    {
        const std::string cut = "API Error: Server error mid-response. The response above may be incomplete.";
        const std::string echo = UserString("k1", "d1", "<command-message>x</command-message>\\n<command-name>/x</command-name>");
        const std::string asks = "Do the thing the command asks for.";
        return {
            { "a finished reply, the continuation", done + Join({ Continued("c1", "d1"), LastPrompt("c1") }), ResumeContinuation::None, nullptr },
            { "a prompt, the continuation", done + Join({ UserPrompt("u2", "d1", "second"), Continued("c1", "u2"), LastPrompt("c1") }), ResumeContinuation::None, L"u2", 1 },
            { "a prompt, an attachment, the continuation", done + Join({ UserPrompt("u2", "d1", "second"), Attachment("g1", "u2", "edited_text_file"), Continued("c1", "g1"), LastPrompt("c1") }), ResumeContinuation::None, L"u2", 1 },
            { "a prompt, an error before any output", done + Join({ UserPrompt("u2", "d1", "second"), ApiError("e1", "u2", "API Error: Connection error.", false), LastPrompt("e1") }), ResumeContinuation::ContinuesTurn, nullptr },
            { "a prompt, thinking, the error", done + Join({ UserPrompt("u2", "d1", "second"), Partial("t1", "u2", "msg_B", true), ApiError("e1", "t1", cut, true), LastPrompt("e1") }), ResumeContinuation::ContinuesTurn, nullptr },
            { "a prompt, thinking", done + Join({ UserPrompt("u2", "d1", "second"), Partial("t1", "u2", "msg_B", true), LastPrompt("t1") }), ResumeContinuation::ResendsPrompt, nullptr },
            { "a prompt, text, the error", done + Join({ UserPrompt("u2", "d1", "second"), Partial("p1", "u2", "msg_B", false), ApiError("e1", "p1", cut, true), LastPrompt("e1") }), ResumeContinuation::None, nullptr },
            { "a ! line after a finished reply", done + Join({ BashIn("b1", "d1", "git status"), BashOut("b2", "b1", "clean"), LastPrompt("b2") }), ResumeContinuation::ContinuesTurn, nullptr },
            { "a finished reply, a picture's note", done + Join({ ImageNote("m1", "d1"), LastPrompt("m1") }), ResumeContinuation::None, nullptr },
            // ---- a picture pasted into the prompt: its note belongs to the prompt
            { "a prompt with a picture", done + Join({ UserPrompt("u2", "d1", "second"), ImageNote("m1", "u2"), LastPrompt("m1") }), ResumeContinuation::ContinuesTurn, nullptr },
            { "a prompt with a picture, the continuation", done + Join({ UserPrompt("u2", "d1", "second"), ImageNote("m1", "u2"), Continued("c1", "m1"), LastPrompt("c1") }), ResumeContinuation::None, L"m1", 1 },
            // ---- the text a command became: only a lost call says that the turn was at work
            { "a command's text", done + Join({ echo, MetaUser("m1", "k1", asks), LastPrompt("m1") }), ResumeContinuation::None, nullptr },
            { "a command's text, a call without a result", done + Join({ echo, MetaUser("m1", "k1", asks), ToolCall("a2", "m1", "msg_B", "toolu_2", "Bash") }), ResumeContinuation::ContinuesTurn, nullptr },
            { "a command's text, a lost call, the continuation", done + Join({ echo, MetaUser("m1", "k1", asks), ToolCall("a2", "m1", "msg_B", "toolu_2", "Bash"), Continued("c1", "m1"), LastPrompt("c1") }), ResumeContinuation::None, L"a2", 1 },
            { "a compaction summary, a lost call, the continuation", done + Join({ CompactSummary("s1", "d1"), ToolCall("a2", "s1", "msg_B", "toolu_2", "Bash"), Continued("c1", "s1"), LastPrompt("c1") }), ResumeContinuation::None, L"a2", 1 },
        };
    }

    // Every tail the probe resumed on 2.1.322 and 2.1.355 (2026-12-24; the switch on, a scripted model): both builds agreed on each.
    // The classifier must predict it, and wherever a cut-off turn waits hidden the planner must point back at the message the turn went
    // on from and close exactly the rows it was measured with.
    void TestMeasuredTails()
    {
        // A finished step under a prompt, then the rows of the case; every exit names its own leaf, as a leaving claude does.
        const std::string step = Join({ UserPrompt("u1", "", "x"), ToolUse("a1", "u1", "msg_A", "toolu_1"), ToolResult("r1", "a1", "toolu_1") });
        const auto check = [](const std::vector<MeasuredTail>& tails, const std::string& where) {
            for (const auto& t : tails)
            {
                const std::string name = " - " + std::string{ t.name } + where;
                CHECK(ClassifyResumeContinuation(t.bytes, true).verdict == t.verdict, ("measured: Claude Code's own resume" + name).c_str());
                const auto p = PlanBuriedTurn(t.bytes, true, kWideSid, CountedUuids(), kNoteStamp);
                const bool takesBack = p.verdict == BuriedTurnVerdict::TakeBack;
                CHECK(takesBack == (t.target != nullptr) && (!t.target || (p.targetUuid == t.target && p.closedRows == t.closed)), ("measured: the take-back" + name).c_str());
                if (takesBack)
                {
                    // With the lines in the file the tail is one Claude Code goes on from, and there is nothing left to take back.
                    const auto after = t.bytes + p.lines + "\n";
                    const auto then = ClassifyResumeContinuation(after, true);
                    CHECK((then.verdict == ResumeContinuation::ContinuesTurn || then.verdict == ResumeContinuation::ResendsPrompt) && then.verdict == p.resume.verdict && then.tailKind == p.resume.tailKind,
                          ("measured: the lines make it go on" + name).c_str());
                    CHECK(PlanBuriedTurn(after, true, kWideSid, CountedUuids(), kNoteStamp).verdict == BuriedTurnVerdict::NotApplicable, ("measured: taken back once" + name).c_str());
                }
            }
        };
        check(TailsUnder(step, "r1"), ", under the step");
        check(TailsUnder(step + Join({ Attachment("g0", "r1", "edited_text_file") }), "g0"), ", under an attachment");
        check(TailsOverAReply(step + Join({ Reply("d1", "r1", "msg_D", "All done.") })), "");
    }

    // The conversation Claude Code's loader builds, where it is not the chain of parents (ApiErrorRewind.cpp's LoadConversation): the
    // rule that made a lost continuation come back whatever a last-prompt line named.
    void TestLoadedConversation()
    {
        const auto step = Join({ UserPrompt("u1", "", "x"), ToolUse("a1", "u1", "msg_A", "toolu_1"), ToolResult("r1", "a1", "toolu_1") });
        const auto verdict = [](const std::string& bytes) { return ClassifyResumeContinuation(bytes, true).verdict; };
        const auto lostUnderStep = step + Join({ Continued("c1", "r1"), LastPrompt("c1") });
        // The marker alone: explicit or plain, the dead end is put back at the end (6c43a7ab, d2d131c7; both builds).
        CHECK(verdict(lostUnderStep + Join({ LastPrompt("r1", "x", true) })) == ResumeContinuation::None, "loader: a rewind's line at the finished step does not free the turn, the lost row comes back");
        // One row below it is not enough, two are.
        CHECK(verdict(lostUnderStep + Join({ SystemNote("n1", "c1"), LastPrompt("r1", "x", true) })) == ResumeContinuation::None, "loader: with one note under it the lost row still comes back");
        CHECK(verdict(lostUnderStep + Join({ SystemNote("n1", "c1"), SystemNote("n2", "c1"), LastPrompt("r1", "x", true) })) == ResumeContinuation::ContinuesTurn, "loader: with two notes under it the lost row stays out");
        // Two notes do nothing where they do not hang from the lost row itself.
        CHECK(verdict(lostUnderStep + Join({ SystemNote("n1", "r1"), SystemNote("n2", "r1"), LastPrompt("r1", "x", true) })) == ResumeContinuation::None, "loader: notes beside the lost row do not close it");
        // Only a response that called a tool brings such rows back: under a finished reply the reply stays the end.
        CHECK(ClassifyResumeContinuation(Join({ UserPrompt("u1", "", "x"), Reply("d1", "u1", "msg_D", "All done."), Continued("c1", "d1"), LastPrompt("c1"), LastPrompt("d1", "x", true) }), true).tailKind == L"reply", "loader: under a reply without a call nothing comes back");
        // Below a prompt there is no response to bring it back.
        CHECK(verdict(Join({ UserPrompt("u1", "", "x"), Continued("c1", "u1"), LastPrompt("c1"), LastPrompt("u1", "x", true) })) == ResumeContinuation::ResendsPrompt, "loader: under a prompt nothing comes back");
        // A lost row under an EARLIER step comes back in its place, not at the end.
        CHECK(verdict(step + Join({ Continued("c1", "r1"), ToolUse("a2", "r1", "msg_B", "toolu_2"), ToolResult("r2", "a2", "toolu_2"), LastPrompt("r2") })) == ResumeContinuation::ContinuesTurn, "loader: a lost row under an earlier step does not reach the end");
        // An attachment that hangs beside the lost row comes back too; written after it, it is the end, and an attachment's end goes on.
        CHECK(verdict(step + Join({ Continued("c1", "r1"), Attachment("g1", "r1", "date"), LastPrompt("r1", "x", true) })) == ResumeContinuation::ContinuesTurn, "loader: an attachment put back after the lost row is the end of the conversation");
        // A compaction boundary is no side row: what hangs above it is a dead end no longer.
        CHECK(verdict(step + Join({ Continued("c1", "r1"), CompactBoundary("x1", "c1"), LastPrompt("r1", "x", true) })) == ResumeContinuation::ContinuesTurn, "loader: a compaction boundary below the lost row keeps it out");
        // `progress` rows are dropped, and what hangs below them hangs one higher.
        CHECK(verdict(step + Join({ ProgressRow("z1", "r1"), Continued("c1", "z1"), LastPrompt("r1", "x", true) })) == ResumeContinuation::None, "loader: a lost row under a progress row is one under the step");
        // Calls made in parallel: the first call's result hangs from the first call's row, off the second one's branch.
        const auto parallel = [](const std::string& first) {
            return Join({ UserPrompt("u1", "", "x"), ToolCall("a1", "u1", "msg_A", "toolu_1", "Bash"), ToolCall("a2", "a1", "msg_A", "toolu_2", "Bash"), first, ToolResult("r2", "a2", "toolu_2") });
        };
        CHECK(verdict(parallel(ToolResult("r1", "a1", "toolu_1"))) == ResumeContinuation::ContinuesTurn, "loader: two finished parallel calls go on");
        CHECK(verdict(parallel(DenialThatEndsTheTurn("r1", "a1", "toolu_1"))) == ResumeContinuation::None, "loader: a parallel call whose denial ended the turn ends it, though it is not on the last result's branch");
        // The bytes read begin below the call: what else hangs from its response is unknown, so nothing may be promised.
        const auto cutWindow = "cut line\n" + Join({ ToolResult("r1", "a1", "toolu_1") });
        CHECK(ClassifyResumeContinuation(cutWindow, false).verdict == ResumeContinuation::NeedMoreHistory, "loader: a window without the last result's call asks for more");
        CHECK(ClassifyResumeContinuation("cut line\n" + Join({ UserPrompt("u2", "gone", "y") }), false).verdict == ResumeContinuation::ResendsPrompt, "loader: a prompt needs no more than itself");
    }

    void TestBuriedTurnPlanner()
    {
        const std::wstring sid = kWideSid;
        const auto plan = [&](const std::string& bytes, bool whole = true) { return PlanBuriedTurn(bytes, whole, sid, CountedUuids(), kNoteStamp); };
        const auto linesOf = [](const std::string& text) {
            std::vector<std::string> lines;
            for (size_t at = 0; at <= text.size();)
            {
                const size_t nl = std::min<size_t>(text.find('\n', at), text.size());
                lines.push_back(text.substr(at, nl - at));
                at = nl + 1;
            }
            return lines;
        };

        // 6c43a7ab: the lost row is closed, the file-change notes stay with the step; all three lines, member for member
        {
            const auto p = plan(BuriedUnderNotes());
            CHECK(p.verdict == BuriedTurnVerdict::TakeBack && p.targetUuid == L"r0000001" && p.closedRows == 1, "buried: the conversation is pointed back at the finished step, and the lost continuation is closed");
            CHECK(p.continuationRows == 1 && p.continuationTimestamp == L"2026-12-24T16:45:53.000Z" && p.asideRows == 0 && p.asides.empty() && p.thinkingRows == 0 && p.placeholderRows == 0 && p.reason.empty(),
                  "buried: one continuation row hid the turn, and the plan says when it was written");
            CHECK(p.resume.verdict == ResumeContinuation::ContinuesTurn && p.resume.tailKind == L"tool result" && p.resume.droppedTool.empty(), "buried: the turn goes on from the finished step");
            const auto lines = linesOf(p.lines);
            CHECK(lines.size() == 3 && p.lines.back() != '\n', "buried: two notes and the marker, one break between two lines, none at the end");
            const auto note = [](const std::string& text, const std::string& uuid) {
                return "{\"parentUuid\":\"c0000001\",\"isSidechain\":false,\"type\":\"system\",\"subtype\":\"informational\",\"content\":\"" + text + "\",\"isMeta\":false,"
                       "\"timestamp\":\"2026-12-24T18:53:44.130Z\",\"uuid\":\"" + uuid + "\",\"level\":\"info\",\"userType\":\"external\",\"entrypoint\":\"cli\",\"cwd\":\"K:\\\\source\\\\\xD7\x90\xD7\x91\",\"sessionId\":\"" +
                       std::string{ kSid } + "\",\"version\":\"2.1.355\",\"gitBranch\":\"main\",\"slug\":\"quiet-river\"}";
            };
            CHECK(lines.size() == 3 && lines[0] == note("Agentmaster: nothing had answered the row above when the turn was taken up again from the step before it.", "b0e1f2a3-0000-4000-8000-00000000d001") &&
                      lines[1] == note("Agentmaster: this second note keeps Claude Code from putting that row back at the end of the conversation.", "b0e1f2a3-0000-4000-8000-00000000d002"),
                  "buried: both notes are system/informational rows under the lost row, with its session facts (a non-ASCII folder intact) and a uuid each");
            CHECK(lines.size() == 3 && lines[2] == "{\"type\":\"last-prompt\",\"lastPrompt\":\"add the component coverage\",\"leafUuid\":\"r0000001\",\"explicit\":true,\"sessionId\":\"" + std::string{ kSid } + "\"}",
                  "buried: the marker is the older rewinds' line (explicit, not rewound), written last");
            // Without the second note the lost row would come back: the mirror has to know that, or a weaker take-back would pass here.
            CHECK(lines.size() == 3 && ClassifyResumeContinuation(BuriedUnderNotes() + lines[0] + "\n" + lines[2] + "\n", true).verdict == ResumeContinuation::None && ClassifyResumeContinuation(BuriedUnderNotes() + lines[2] + "\n", true).verdict == ResumeContinuation::None,
                  "buried: neither the marker alone nor one note frees 6c43a7ab's turn");
        }
        // a758e315: the lost question hangs beside the continuation, from a row the turn goes on from
        {
            const auto p = plan(BuriedBesideLostCall());
            CHECK(p.verdict == BuriedTurnVerdict::TakeBack && p.targetUuid == L"r0000001" && p.closedRows == 1 && p.resume.tailKind == L"tool result" && p.resume.droppedTool.empty(),
                  "buried: a lost call beside the continuation changes nothing when the row above them is enough");
        }
        // e1aada0a and 6efb4353: weeks-old cut-off turns that a /reload-plugins, typed over them, kept from going on (its output is a
        // system row in this Claude Code); in the first one a resume had put its filler reply there before
        {
            const auto step = Join({ UserPrompt("u1", "", "x"), ToolUse("a1", "u1", "m1", "toolu_1"), ToolResult("r1", "a1", "toolu_1") });
            const auto reload = [](const std::string& over) { return Join({ Caveat("v1", over), CommandEcho("k1", "v1", "reload-plugins"), SystemLocalCommand("s1", "k1", "<local-command-stdout>Reloaded</local-command-stdout>"), LastPrompt("k1") }); };
            const auto alone = plan(step + Join({ Attachment("g1", "r1", "edited_text_file") }) + reload("g1"));
            CHECK(alone.verdict == BuriedTurnVerdict::TakeBack && alone.targetUuid == L"r1" && alone.closedRows == 0 && alone.asides == std::vector<std::wstring>{ L"/reload-plugins" } && alone.resume.verdict == ResumeContinuation::ContinuesTurn,
                  "buried: a command typed over a cut-off turn is taken back, and the turn goes on from its step");
            const auto filler = Join({ NoResponse("n1", "r1"), Attachment("g1", "n1", "hook_success"), Attachment("g2", "g1", "hook_additional_context") });
            const auto both = plan(step + filler + reload("g2"));
            CHECK(both.verdict == BuriedTurnVerdict::TakeBack && both.targetUuid == L"r1" && both.placeholderRows == 1 && both.asides == std::vector<std::wstring>{ L"/reload-plugins" } && both.resume.tailKind == L"tool result",
                  "buried: so is one typed over Claude Code's filler reply");
            // f9ce8540: the same rows over the user's own Esc. That turn was stopped on purpose, and nothing may start it again.
            const auto stopped = plan(step + Join({ InterruptRow("r2", "r1", false) }) + Join({ NoResponse("n1", "r2"), Attachment("g1", "n1", "hook_success"), Attachment("g2", "g1", "hook_additional_context") }) + reload("g2"));
            CHECK(stopped.verdict == BuriedTurnVerdict::NotApplicable && stopped.lines.empty() && !stopped.reason.empty(), "buried: over the user's interrupt nothing is taken back");
        }
        // d2d131c7: the first window holds one long line and no row of the conversation: nobody may answer from it
        {
            const auto bytes = BuriedBehindBigLine();
            const auto window = bytes.substr(bytes.size() - 256 * 1024);
            CHECK(plan(window, false).verdict == BuriedTurnVerdict::NeedMoreHistory && ClassifyResumeContinuation(window, false).verdict == ResumeContinuation::NeedMoreHistory,
                  "big line: a window with no conversation row asks for more");
            CHECK(PlanApiErrorRewind(window, false, sid).verdict == ApiErrorRewindVerdict::NeedMoreHistory && PlanInterruptRewind(window, false, sid).verdict == InterruptRewindVerdict::NeedMoreHistory,
                  "big line: so do the API-error and the interrupt planners (their stop may lie above it)");
            const auto p = plan(bytes);
            CHECK(p.verdict == BuriedTurnVerdict::TakeBack && p.targetUuid == L"r0000001" && p.closedRows == 1 && p.resume.tailKind == L"tool result", "big line: with the rows in view the turn goes on from the finished step");
            // A window that does hold a reply answers at once: a healthy session costs one small read.
            const auto healthy = Join({ RequestBlob(100), UserPrompt("u1", "gone", "x"), Reply("a1", "u1", "m1", "ok") });
            CHECK(PlanApiErrorRewind(healthy, false, sid).verdict == ApiErrorRewindVerdict::NotApplicable && PlanInterruptRewind(healthy, false, sid).verdict == InterruptRewindVerdict::NotApplicable &&
                      plan(healthy, false).verdict == BuriedTurnVerdict::NotApplicable,
                  "big line: a window with a reply in it answers without a second read");
        }
        // the first response to a prompt was cut, and so was its continuation: the prompt is sent again
        {
            const auto p = plan(Join({ UserPrompt("u1", "", "fix the flaky test"), Continued("c1", "u1"), LastPrompt("c1") }));
            CHECK(p.verdict == BuriedTurnVerdict::TakeBack && p.targetUuid == L"u1" && p.closedRows == 1 && p.resume.verdict == ResumeContinuation::ResendsPrompt && p.resume.promptText == L"fix the flaky test", "buried: a turn with no step yet goes on from its prompt");
        }
        // Claude Code's longer wording of the same row (in its bundle, in no transcript yet)
        {
            const auto p = plan(Join({ UserPrompt("u1", "", "x"), ToolUse("a1", "u1", "m1", "toolu_1"), ToolResult("r1", "a1", "toolu_1"), Continued("c1", "r1", "Claude Code restarted in the middle of your last turn. Continue from where you left off.") }));
            CHECK(p.verdict == BuriedTurnVerdict::TakeBack && p.continuationRows == 1 && p.targetUuid == L"r1", "buried: the longer continuation text is the same row");
        }
        // what the user ran over the turn is named, oldest first
        {
            const auto p = plan(Join({ UserPrompt("u1", "", "x"), ToolUse("a1", "u1", "m1", "toolu_1"), ToolResult("r1", "a1", "toolu_1"), Continued("c1", "r1"), Caveat("v1", "c1"), CommandEcho("k1", "v1", "login"), CommandOut("o1", "k1", "ok"),
                                       CommandEcho("k2", "o1", "model"), CommandOut("o2", "k2", "Kept"), LastPrompt("o2") }));
            CHECK(p.verdict == BuriedTurnVerdict::TakeBack && p.targetUuid == L"r1" && p.asides == (std::vector<std::wstring>{ L"/login", L"/model" }) && p.asideRows == 5 && p.continuationRows == 1 && p.closedRows == 0,
                  "buried: the commands run over the turn are listed in the order they were run, and a lost row with a command under it needs no note");
        }
        // a resume that went on after a take-back and was cut again: the closed row stays closed, the new one gets notes of its own
        {
            const auto once = plan(BuriedUnderNotes());
            const auto cutAgain = BuriedUnderNotes() + once.lines + "\n" + Join({ Continued("c0000002", "g0000002"), LastPrompt("c0000002") });
            CHECK(ClassifyResumeContinuation(cutAgain, true).verdict == ResumeContinuation::None, "buried: a second continuation cut before its first reply hides the turn again");
            const auto twice = plan(cutAgain);
            CHECK(twice.verdict == BuriedTurnVerdict::TakeBack && twice.targetUuid == L"r0000001" && twice.closedRows == 1 && twice.continuationRows == 1 && twice.lines.find("c0000002") != std::string::npos && twice.lines.find("c0000001") == std::string::npos,
                  "buried: the second take-back closes the new row alone");
            CHECK(ClassifyResumeContinuation(cutAgain + twice.lines + "\n", true).verdict == ResumeContinuation::ContinuesTurn, "buried: and the turn goes on from the same step");
        }
        // two lost rows, one off the branch the leaf names: both are closed, and the plan names the newer one's time
        {
            std::string older = Continued("c1", "r1");
            older.replace(older.find("2026-12-24T16:45:53.000Z"), 24, "2026-12-24T14:00:00.000Z");
            const auto p = plan(Join({ UserPrompt("u1", "", "x"), ToolUse("a1", "u1", "m1", "toolu_1"), ToolResult("r1", "a1", "toolu_1"), older, Continued("c2", "r1"), LastPrompt("c2") }));
            const auto lines = linesOf(p.lines);
            CHECK(p.continuationTimestamp == L"2026-12-24T16:45:53.000Z", "buried: of two lost rows the plan names the newer one's time");
            CHECK(p.verdict == BuriedTurnVerdict::TakeBack && p.closedRows == 2 && p.continuationRows == 2 && lines.size() == 5 && lines[0].find("\"parentUuid\":\"c1\"") != std::string::npos && lines[1].find("\"parentUuid\":\"c1\"") != std::string::npos &&
                      lines[2].find("\"parentUuid\":\"c2\"") != std::string::npos && lines[3].find("\"parentUuid\":\"c2\"") != std::string::npos,
                  "buried: two lost rows get two notes each, in file order");
        }
        // never past a real message or a decision of the user's
        {
            const auto finished = plan(Join({ UserPrompt("u1", "", "x"), Reply("a1", "u1", "m1", "done"), Continued("c1", "a1"), LastPrompt("c1") }));
            CHECK(finished.verdict == BuriedTurnVerdict::NotApplicable && finished.lines.empty() && !finished.reason.empty(), "buried: a finished reply above the continuation hides no turn, and the plan says so");
            const auto meta = plan(Join({ UserPrompt("u1", "", "x"), ToolUse("a1", "u1", "m1", "toolu_1"), ToolResult("r1", "a1", "toolu_1"), MetaUser("m1", "r1", "some other meta text") }));
            CHECK(meta.verdict == BuriedTurnVerdict::NotApplicable && meta.reason.empty(), "buried: any other meta row is a real end");
            const auto putBack = plan(Join({ UserPrompt("u1", "", "x"), ToolUse("a1", "u1", "m1", "toolu_1"), ToolResult("r1", "a1", "toolu_1"), MetaUser("m1", "r1", "some other meta text"), Continued("c1", "r1"), LastPrompt("c1") }));
            CHECK(putBack.verdict == BuriedTurnVerdict::NotApplicable && putBack.lines.empty(), "buried: nor is such a row closed when the loader puts it back");
            const auto typed = plan(Join({ UserPrompt("u1", "", "x"), Reply("a1", "u1", "m1", "done"), UserPrompt("u2", "a1", "Continue from where you left off.") }));
            CHECK(typed.verdict == BuriedTurnVerdict::NotApplicable, "buried: the same words typed by the user are a prompt (sent again by itself), never stepped over");
            // ...and a stop under such a prompt is taken back onto the prompt, never past it
            const auto typedError = Join({ UserPrompt("u1", "", "x"), Reply("a1", "u1", "m1", "done"), UserPrompt("u2", "a1", "Continue from where you left off."), ApiError("e1", "u2", "API Error: Connection error.", false) });
            const auto typedEsc = Join({ UserPrompt("u1", "", "x"), Reply("a1", "u1", "m1", "done"), UserPrompt("u2", "a1", "Continue from where you left off."), Partial("p1", "u2", "m2", false), InterruptRow("i1", "p1", false) });
            CHECK(PlanApiErrorRewind(typedError, true, sid).targetUuid == L"u2" && PlanInterruptRewind(typedEsc, true, sid).targetUuid == L"u2", "the same words typed by the user: an API error and an interrupt under them are taken back onto that prompt");
            const auto compact = plan(Join({ UserPrompt("u1", "", "x"), ToolUse("a1", "u1", "m1", "toolu_1"), ToolResult("r1", "a1", "toolu_1"), Caveat("v1", "r1"), CommandEcho("k1", "v1", "compact"), CommandOut("o1", "k1", "Compacted") }));
            CHECK(compact.verdict == BuriedTurnVerdict::NotApplicable, "buried: a command that moved the conversation (/compact) is never stepped over");
            const auto rewound = plan(Join({ UserPrompt("u1", "", "x"), ToolUse("a1", "u1", "m1", "toolu_1"), ToolResult("r1", "a1", "toolu_1"), Continued("c1", "r1"), LastPromptRewound("c1") }));
            CHECK(rewound.verdict == BuriedTurnVerdict::NotApplicable && rewound.reason.find(L"rewound") != std::wstring::npos, "buried: the user's own rewind is left alone");
            const auto begins = plan(Join({ Continued("c1", ""), LastPrompt("c1") }));
            CHECK(begins.verdict == BuriedTurnVerdict::NotApplicable && begins.reason.find(L"begins") != std::wstring::npos, "buried: nothing above the continuation");
            CHECK(plan({}).verdict == BuriedTurnVerdict::NotApplicable, "buried: an empty transcript");
        }
        // another claude wrote to the same file after the marker: which branch is meant is not ours to decide
        {
            const auto stuck = Join({ UserPrompt("u1", "", "x"), ToolUse("a1", "u1", "m1", "toolu_1"), ToolResult("r1", "a1", "toolu_1"), Continued("c1", "r1"), LastPrompt("c1") });
            const auto other = plan(stuck + Join({ Reply("a9", "r1", "m9", "it went on here") }));
            CHECK(other.verdict == BuriedTurnVerdict::NotApplicable && other.reason.find(L"another branch") != std::wstring::npos, "buried: a conversation that went on beside the marked end is left alone");
            const auto second = plan(stuck + Join({ Continued("c2", "r1") }));
            CHECK(second.verdict == BuriedTurnVerdict::TakeBack && second.closedRows == 2 && second.targetUuid == L"r1", "buried: a second continuation that got no reply either is no such thing");
        }
        // a torn last line, a cut window, ids
        {
            auto torn = BuriedUnderNotes();
            torn.pop_back();
            const auto p = plan(torn);
            CHECK(p.verdict == BuriedTurnVerdict::TornTail && p.lines.empty() && p.targetUuid == L"r0000001", "buried: a file that does not end with a newline gets no line");
            const auto bytes = BuriedUnderNotes();
            const size_t at = bytes.find("{\"parentUuid\":\"g0000002\"");
            CHECK(at != std::string::npos && plan("cut line\n" + bytes.substr(at), false).verdict == BuriedTurnVerdict::NeedMoreHistory, "buried: a window that begins below the turn asks for more");
            const auto own = PlanBuriedTurn(bytes, true, L"", CountedUuids(), kNoteStamp);
            size_t named = 0;
            for (size_t i = own.lines.find(kSid); i != std::string::npos; i = own.lines.find(kSid, i + 1))
            {
                ++named;
            }
            CHECK(own.verdict == BuriedTurnVerdict::TakeBack && named == 3, "buried: without a session id every line takes the conversation's own");
            const auto noUuid = PlanBuriedTurn(bytes, true, sid, [] { return std::wstring{}; }, kNoteStamp);
            CHECK(noUuid.verdict == BuriedTurnVerdict::NotApplicable && noUuid.lines.empty(), "buried: without a uuid for a note nothing is planned (a row closed by one note would come back)");
        }
    }

    // A scoped process-environment override (restored on scope exit), for the resolution tests.
    struct EnvOverride
    {
        std::wstring name;
        std::wstring old;
        bool had{ false };
        EnvOverride(const wchar_t* n, const std::wstring& value) :
            name(n)
        {
            wchar_t buf[32768];
            const DWORD got = ::GetEnvironmentVariableW(n, buf, 32768);
            had = got > 0 && got < 32768;
            if (had)
            {
                old.assign(buf, got);
            }
            ::SetEnvironmentVariableW(n, value.empty() ? nullptr : value.c_str());
        }
        ~EnvOverride()
        {
            ::SetEnvironmentVariableW(name.c_str(), had ? old.c_str() : nullptr);
        }
    };

    void TestAutoContinueSetting()
    {
        CHECK(IsClaudeEnvTruthy(L"1") && IsClaudeEnvTruthy(L"true") && IsClaudeEnvTruthy(L"TRUE") && IsClaudeEnvTruthy(L" yes ") && IsClaudeEnvTruthy(L"On"), "switch: Claude Code's truthy words");
        CHECK(!IsClaudeEnvTruthy(L"0") && !IsClaudeEnvTruthy(L"false") && !IsClaudeEnvTruthy(L"") && !IsClaudeEnvTruthy(L"2") && !IsClaudeEnvTruthy(L"truee") && !IsClaudeEnvTruthy(L"yes please"), "switch: everything else is off");
        CHECK(ClassifyAutoContinueAtRestart(true, true) == AutoContinueAtRestart::On && ClassifyAutoContinueAtRestart(true, false) == AutoContinueAtRestart::On, "switch: on is on wherever it came from");
        CHECK(ClassifyAutoContinueAtRestart(false, false) == AutoContinueAtRestart::TurnedOnForThisRestart && ClassifyAutoContinueAtRestart(false, true) == AutoContinueAtRestart::OffInSettings, "switch: off in a settings file cannot be overridden");

        // The precedence, against a scratch config dir + project (the machine's managed policy, if it sets the key, decides
        // instead: then only the "managed decides" outcome is checked).
        const auto root = ScratchDir() / L"autocontinue";
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
        std::filesystem::create_directories(root / L"config", ec);
        std::filesystem::create_directories(root / L"project" / L".claude", ec);
        EnvOverride configDir(L"CLAUDE_CONFIG_DIR", (root / L"config").wstring());
        EnvOverride processEnv(L"CLAUDE_CODE_RESUME_INTERRUPTED_TURN", L"");
        const std::wstring project = (root / L"project").wstring();
        const auto managed = ResolveClaudeAutoContinue(L"", {});
        if (managed.fromSettingsFile)
        {
            std::wprintf(L"  [note] a managed / user policy file sets the switch here (%s) - precedence checks skipped\n", managed.source.c_str());
            return;
        }
        CHECK(!managed.on && managed.source == L"nowhere", "switch: set nowhere = off");
        {
            // ENV_VARS.md 8, v3 (2026-11-06: "Check if env var for auto resume is coming with agentmaster"): the shipped Global
            // env default reaches every managed spawn's env, so with no settings file of the user's the switch is on there (a
            // settings file that sets it still decides: the precedence checks below).
            const auto seeded = MergeSessionEnv(ApplyEnvDefaults(L"", 0).first, L"");
            const auto s = ResolveClaudeAutoContinue(project, seeded);
            CHECK(s.on && s.source == L"spawn env" && !s.fromSettingsFile, "switch: the shipped default (ENV_VARS.md 8, v3) turns it on through the spawn env");
        }
        {
            EnvOverride on(L"CLAUDE_CODE_RESUME_INTERRUPTED_TURN", L"1");
            const auto s = ResolveClaudeAutoContinue(project, {});
            CHECK(s.on && s.source == L"process env" && !s.fromSettingsFile, "switch: the process env");
        }
        const std::vector<std::pair<std::wstring, std::wstring>> spawnOff{ { L"claude_code_resume_interrupted_turn", L"0" } };
        {
            EnvOverride on(L"CLAUDE_CODE_RESUME_INTERRUPTED_TURN", L"1");
            const auto s = ResolveClaudeAutoContinue(project, spawnOff);
            CHECK(!s.on && s.source == L"spawn env", "switch: the spawn env outranks the process env (names ignore case)");
        }
        WriteBytes(root / L"config" / L"settings.json", "{\"env\":{\"CLAUDE_CODE_RESUME_INTERRUPTED_TURN\":\"1\"}}");
        {
            const auto s = ResolveClaudeAutoContinue(project, spawnOff);
            CHECK(s.on && s.fromSettingsFile && s.source.find(L"settings.json") != std::wstring::npos, "switch: the user's settings file outranks the environment");
        }
        WriteBytes(root / L"project" / L".claude" / L"settings.json", "\xEF\xBB\xBF{\"env\":{\"CLAUDE_CODE_RESUME_INTERRUPTED_TURN\":false}}");
        {
            const auto s = ResolveClaudeAutoContinue(project, {});
            CHECK(!s.on && s.fromSettingsFile && s.value == L"false", "switch: the project file (with a BOM, a JSON boolean) outranks the user's");
        }
        WriteBytes(root / L"project" / L".claude" / L"settings.local.json", "{\"env\":{\"CLAUDE_CODE_RESUME_INTERRUPTED_TURN\":\"yes\"}}");
        {
            const auto s = ResolveClaudeAutoContinue(project, {});
            CHECK(s.on && s.source.find(L"settings.local.json") != std::wstring::npos, "switch: the local project file outranks the shared one");
        }
        WriteBytes(root / L"project" / L".claude" / L"settings.local.json", "{\"env\":{\"OTHER\":\"1\"}}");
        {
            const auto s = ResolveClaudeAutoContinue(project, {});
            CHECK(!s.on && s.source.find(L"settings.local.json") == std::wstring::npos, "switch: a file without the key does not decide");
        }

        // The session-level front doors against the scratch config dir: a transcript of a fork source in a running tool call.
        {
            const std::wstring source = L"5e551011-0000-4000-8000-0000000000b1";
            std::filesystem::create_directories(root / L"config" / L"projects" / L"K--x", ec);
            WriteBytes(root / L"config" / L"projects" / L"K--x" / (source + L".jsonl"),
                       Join({ UserPrompt("u1", "", "e3b prompt"), ToolCall("a1", "u1", "msg_1", "toolu_1", "Bash") }));
            WriteBytes(root / L"config" / L"settings.json", "{\"env\":{\"CLAUDE_CODE_RESUME_INTERRUPTED_TURN\":\"1\"}}");
            std::filesystem::remove(root / L"project" / L".claude" / L"settings.local.json", ec);
            std::filesystem::remove(root / L"project" / L".claude" / L"settings.json", ec);
            const auto c = ClassifyResumeContinuationForSession(source);
            CHECK(c.verdict == ResumeContinuation::ResendsPrompt && c.droppedTool == L"Bash", "fork outlook: the source's transcript is classified through the session id");
            const auto o = AssessForkContinuation(source, false, project, {});
            CHECK(o.ask && o.tail.droppedTool == L"Bash", "fork outlook: a source in a running call is asked about");
            WriteBytes(root / L"config" / L"settings.json", "{\"env\":{\"CLAUDE_CODE_RESUME_INTERRUPTED_TURN\":\"0\"}}");
            CHECK(!AssessForkContinuation(source, true, project, {}).ask, "fork outlook: with the switch off a fork continues nothing - never asked");
            WriteBytes(root / L"config" / L"settings.json", "{\"env\":{\"CLAUDE_CODE_RESUME_INTERRUPTED_TURN\":\"1\"}}");
            CHECK(!AssessForkContinuation(L"5e551011-0000-4000-8000-0000000000b2", true, project, {}).ask, "fork outlook: a source with no transcript forks fresh - never asked");
            const std::wstring finished = L"5e551011-0000-4000-8000-0000000000b3";
            WriteBytes(root / L"config" / L"projects" / L"K--x" / (finished + L".jsonl"), Join({ UserPrompt("u1", "", "x"), Reply("a1", "u1", "m1", "ok") }));
            CHECK(!AssessForkContinuation(finished, false, project, {}).ask, "fork outlook: a finished source at rest is not asked about");
            CHECK(AssessForkContinuation(finished, true, project, {}).ask, "fork outlook: a source the registry says runs is asked about (its tail changes every second)");

            // The RESTART outlook (the third question, 2026-11-06): the fork rule on the conversation the restart resumes — the
            // session's own transcript, else (a never-messaged fork, re-forked) its source's, else a fresh start.
            {
                const auto own = AssessRestartContinuation(source, L"", false, project, {});
                CHECK(own.ask && !own.reforks && own.conversationId == source && own.tail.droppedTool == L"Bash" && own.tail.verdict == ResumeContinuation::ResendsPrompt,
                      "restart outlook: a session whose tail is a call in flight is asked about (its own transcript, the call named)");
                CHECK(!AssessRestartContinuation(finished, L"", false, project, {}).ask && AssessRestartContinuation(finished, L"", true, project, {}).ask,
                      "restart outlook: a finished turn at rest is not asked about; a turn the registry says runs is (the restart's shutdown cuts it)");
                const std::wstring neverMessaged = L"5e551011-0000-4000-8000-0000000000b5"; // no transcript of its own
                const auto fresh = AssessRestartContinuation(neverMessaged, L"", true, project, {});
                CHECK(!fresh.ask && fresh.why.find(L"starts it fresh") != std::wstring::npos, "restart outlook: no transcript and no fork source -> a fresh start, never asked (even 'running')");
                const auto refork = AssessRestartContinuation(neverMessaged, source, false, project, {});
                CHECK(refork.ask && refork.reforks && refork.conversationId == source && refork.tail.droppedTool == L"Bash",
                      "restart outlook: a never-messaged fork re-forks -> its SOURCE's tail decides (a call in flight there: asked)");
                const auto reforkDone = AssessRestartContinuation(neverMessaged, finished, false, project, {});
                CHECK(!reforkDone.ask && reforkDone.reforks && reforkDone.why.find(L"fork source's turn is finished") != std::wstring::npos,
                      "restart outlook: a re-fork of a finished source at rest is not asked about, and says why");
                CHECK(AssessRestartContinuation(neverMessaged, finished, true, project, {}).ask, "restart outlook: ...unless the source's turn runs right now (the caller passes the source's state)");
                const auto orphan = AssessRestartContinuation(neverMessaged, L"5e551011-0000-4000-8000-0000000000b6", true, project, {});
                CHECK(!orphan.ask && orphan.why.find(L"neither the fork nor its source") != std::wstring::npos, "restart outlook: a fork whose source has no transcript either starts fresh - never asked");
                WriteBytes(root / L"config" / L"settings.json", "{\"env\":{\"CLAUDE_CODE_RESUME_INTERRUPTED_TURN\":\"0\"}}");
                const auto off = AssessRestartContinuation(source, L"", true, project, {});
                CHECK(!off.ask && off.why.find(L"does not continue a turn by itself") != std::wstring::npos, "restart outlook: with the switch off the restarted claude waits - never asked, even for a running turn");
                WriteBytes(root / L"config" / L"settings.json", "{\"env\":{\"CLAUDE_CODE_RESUME_INTERRUPTED_TURN\":\"1\"}}");
            }

            // SITUATION B (2026-11-06, the session stuck at "API Error: Server error mid-response. The response above may be
            // incomplete."): a turn that died on an API error after output began. The real shape: a tool result, a THINKING-ONLY
            // half-response, the error (server_error, truncatedAfterOutput) and its turn_duration row.
            {
                const std::wstring errored = L"5e551011-0000-4000-8000-0000000000b7";
                const auto erroredPath = root / L"config" / L"projects" / L"K--x" / (errored + L".jsonl");
                const std::string erroredTail = Join({
                    UserPrompt("u0000001", "", "Finish this"),
                    ToolUse("a0000001", "u0000001", "msg_1", "toolu_1"),
                    ToolResult("r0000001", "a0000001", "toolu_1"),
                    Partial("p0000001", "r0000001", "msg_2", true),
                    ApiError("e0000001", "p0000001", "API Error: Server error mid-response. The response above may be incomplete.", true),
                    TurnDuration("t0000001", "e0000001"),
                });
                WriteBytes(erroredPath, erroredTail);
                const auto tail = ClassifyResumeContinuationForSession(errored);
                CHECK(tail.verdict == ResumeContinuation::ContinuesTurn && tail.tailKind == L"tool result", "api error: Claude Code goes past the error AND the thinking-only half-response by itself (measured on 2.1.322 and 2.1.355)");
                const auto plainRestart = AssessRestartContinuation(errored, L"", false, project, {});
                const auto plainFork = AssessForkContinuation(errored, false, project, {});
                CHECK(plainRestart.ask && !plainRestart.apiError && plainFork.ask && !plainFork.apiError,
                      "api error: without considerApiError (resumeApiErrorTurns off) such a turn is asked about as the plain unfinished one it is");
                {
                    // A half-response that had WRITTEN something is a finished turn to Claude Code: only the take-back lets it go on.
                    const std::wstring wrote = L"5e551011-0000-4000-8000-0000000000ba";
                    WriteBytes(root / L"config" / L"projects" / L"K--x" / (wrote + L".jsonl"), Join({
                                                                                                   UserPrompt("u0000001", "", "Finish this"),
                                                                                                   ToolUse("a0000001", "u0000001", "msg_1", "toolu_1"),
                                                                                                   ToolResult("r0000001", "a0000001", "toolu_1"),
                                                                                                   Partial("p0000001", "r0000001", "msg_2", false),
                                                                                                   ApiError("e0000001", "p0000001", "API Error: Server error mid-response. The response above may be incomplete.", true),
                                                                                                   TurnDuration("t0000001", "e0000001"),
                                                                                               }));
                    CHECK(!AssessRestartContinuation(wrote, L"", false, project, {}).ask && !AssessForkContinuation(wrote, false, project, {}).ask,
                          "api error: after a half-response with text neither question is asked without considerApiError (nothing would go on)");
                    const auto offered = AssessRestartContinuation(wrote, L"", false, project, {}, true);
                    CHECK(offered.ask && offered.apiError && !offered.buriedTurn && AssessForkContinuation(wrote, false, project, {}, true).apiError, "api error: ...and with it both offer the take-back");
                }
                const auto r = AssessRestartContinuation(errored, L"", false, project, {}, true);
                CHECK(r.ask && r.apiError && !r.reforks && r.apiErrorPlan.verdict == ApiErrorRewindVerdict::Rewind && r.apiErrorPlan.targetKind == L"tool result" &&
                          r.apiErrorPlan.errorText.find(L"API Error: Server error mid-response") == 0 && r.apiErrorPlan.errorKind == L"server_error",
                      "api error: the restart offers the take-back (onto the tool result: it carries on), with the error quoted");
                const auto f = AssessForkContinuation(errored, false, project, {}, true);
                CHECK(f.ask && f.apiError && ApiErrorTakeBackContinues(f.apiErrorPlan), "api error: the fork offers the take-back too");
                WriteBytes(root / L"config" / L"settings.json", "{\"env\":{\"CLAUDE_CODE_RESUME_INTERRUPTED_TURN\":\"0\"}}");
                const auto offB = AssessRestartContinuation(errored, L"", false, project, {}, true);
                CHECK(offB.ask && offB.apiError && !offB.autoContinue.on && offB.autoContinue.fromSettingsFile && AssessForkContinuation(errored, false, project, {}, true).ask,
                      "api error: asked with the switch off too (the question then says the next message continues it)");
                WriteBytes(root / L"config" / L"settings.json", "{\"env\":{\"CLAUDE_CODE_RESUME_INTERRUPTED_TURN\":\"1\"}}");
                const auto refork = AssessRestartContinuation(L"5e551011-0000-4000-8000-0000000000b8", errored, false, project, {}, true);
                CHECK(refork.ask && refork.apiError && refork.reforks && refork.conversationId == errored, "api error: a never-messaged fork's re-fork offers its SOURCE's take-back");
                CHECK(!ApiErrorTakeBackContinues(ApiErrorRewindPlan{}), "api error: a plan that is not Rewind offers nothing");

                // The fork's take-back beside a LIVE holder: a heartbeat of THIS process (the harness) naming the conversation with
                // its exact creation stamp, so the holder check opens the pid and matches procStart as it does for a real claude.
                FILETIME created{}, exited{}, kernel{}, user{};
                ::GetProcessTimes(::GetCurrentProcess(), &created, &exited, &kernel, &user);
                const uint64_t procStart = (static_cast<uint64_t>(created.dwHighDateTime) << 32) | created.dwLowDateTime;
                std::string erroredNarrow;
                for (const wchar_t c : errored)
                {
                    erroredNarrow += static_cast<char>(c); // an ASCII GUID
                }
                std::filesystem::create_directories(root / L"config" / L"sessions", ec);
                const auto beat = root / L"config" / L"sessions" / (std::to_wstring(::GetCurrentProcessId()) + L".json");
                WriteBytes(beat, "{\"pid\":" + std::to_string(::GetCurrentProcessId()) + ",\"sessionId\":\"" + erroredNarrow + "\",\"procStart\":\"" + std::to_string(procStart) + "\",\"status\":\"idle\"}");
                CHECK(LiveClaudeProcessesForSession(errored).size() == 1, "fork take-back: the heartbeat makes this process a live holder of the source");
                const auto refused = RewindApiErrorTailForSession(errored);
                CHECK(refused.outcome == ApiErrorRewindOutcome::Skipped && refused.detail.find(L"still runs this conversation") != std::wstring::npos && ReadBytes(erroredPath) == erroredTail,
                      "a RESUME's rewind refuses beside a live holder (its exit would undo the line): nothing written");
                const auto taken = RewindApiErrorTailForForkSource(errored);
                CHECK(taken.outcome == ApiErrorRewindOutcome::Appended && ReadBytes(erroredPath) == erroredTail + taken.plan.markerLine + "\n" && taken.detail.find(L"still runs the source") != std::wstring::npos &&
                          taken.plan.targetUuid == L"r0000001",
                      "fork take-back: ONE line appended beside the live holder (aimed at the tool result), and the result names the holder");
                const auto line = DescribeApiErrorRewind(taken, errored, L"fork");
                CHECK(line.find(L"[api-error-rewind] 5e551011 fork: rewound past") == 0 && line.find(L"still runs the source") != std::wstring::npos, "fork take-back: the log line names the live source claude");
                std::filesystem::remove(beat, ec);
                CHECK(RewindApiErrorTailForForkSource(errored).outcome == ApiErrorRewindOutcome::NotNeeded && ReadBytes(erroredPath) == erroredTail + taken.plan.markerLine + "\n",
                      "fork take-back: a second one writes nothing (the error is taken back already)");
                const auto afterA = AssessForkContinuation(errored, false, project, {}, true);
                CHECK(afterA.ask && !afterA.apiError && afterA.tail.verdict == ResumeContinuation::ContinuesTurn,
                      "fork take-back: once taken back, the next fork's question is situation A (Claude Code continues the turn by itself)");
                CHECK(RewindApiErrorTailForForkSource(L"5e551011-0000-4000-8000-0000000000fe").outcome == ApiErrorRewindOutcome::NotNeeded, "fork take-back: a source with no transcript needs nothing");
            }

            // SITUATION C (2026-11-06: "a restart session (and fork session) that picks uninterrupted removes error and interrupt
            // so auto-resume works"): a fork of a source whose last turn the USER interrupted. A user interrupt is a FINISHED turn
            // to Claude Code's resume (situation A says no), so only the interactive seams' considerUserInterrupt asks — and the
            // take-back goes into the SOURCE's file, beside a live source claude, like B's.
            {
                const std::wstring userStopped = L"5e551011-0000-4000-8000-0000000000b9";
                const auto userStoppedPath = root / L"config" / L"projects" / L"K--x" / (userStopped + L".jsonl");
                WriteBytes(userStoppedPath, EscDuringReply());
                CHECK(!AssessForkContinuation(userStopped, false, project, {}, true).ask, "user interrupt: without considerUserInterrupt (a caller that never heard of C) the fork is not asked about");
                const auto c = AssessForkContinuation(userStopped, false, project, {}, true, true);
                CHECK(c.ask && c.userInterrupt && !c.apiError && c.interruptPlan.verdict == InterruptRewindVerdict::Rewind && c.interruptPlan.targetUuid == L"u0000001" &&
                          c.interruptPlan.targetKind == L"prompt" && !c.interruptPlan.duringToolUse,
                      "user interrupt: the fork offers the take-back of the user's interrupt (onto the prompt: it is sent again)");
                WriteBytes(root / L"config" / L"settings.json", "{\"env\":{\"CLAUDE_CODE_RESUME_INTERRUPTED_TURN\":\"0\"}}");
                const auto offC = AssessForkContinuation(userStopped, false, project, {}, true, true);
                CHECK(offC.ask && offC.userInterrupt && !offC.autoContinue.on && offC.autoContinue.fromSettingsFile,
                      "user interrupt: asked with the switch off too (the question then says the next message continues it)");
                WriteBytes(root / L"config" / L"settings.json", "{\"env\":{\"CLAUDE_CODE_RESUME_INTERRUPTED_TURN\":\"1\"}}");

                // The take-back beside a LIVE source claude (this process, as above): a resume's rewind refuses, the fork's appends.
                FILETIME created{}, exited{}, kernel{}, user{};
                ::GetProcessTimes(::GetCurrentProcess(), &created, &exited, &kernel, &user);
                const uint64_t procStart = (static_cast<uint64_t>(created.dwHighDateTime) << 32) | created.dwLowDateTime;
                std::string sidNarrow;
                for (const wchar_t ch : userStopped)
                {
                    sidNarrow += static_cast<char>(ch); // an ASCII GUID
                }
                std::filesystem::create_directories(root / L"config" / L"sessions", ec);
                const auto beat = root / L"config" / L"sessions" / (std::to_wstring(::GetCurrentProcessId()) + L".json");
                WriteBytes(beat, "{\"pid\":" + std::to_string(::GetCurrentProcessId()) + ",\"sessionId\":\"" + sidNarrow + "\",\"procStart\":\"" + std::to_string(procStart) + "\",\"status\":\"idle\"}");
                const auto refused = RewindInterruptTailForSession(userStopped);
                CHECK(refused.outcome == ApiErrorRewindOutcome::Skipped && ReadBytes(userStoppedPath) == EscDuringReply(),
                      "user interrupt: a RESUME's interrupt rewind refuses beside a live holder (its exit would undo the line): nothing written");
                const auto taken = RewindInterruptTailForForkSource(userStopped);
                CHECK(taken.outcome == ApiErrorRewindOutcome::Appended && ReadBytes(userStoppedPath) == EscDuringReply() + taken.plan.markerLine + "\n" &&
                          taken.plan.targetUuid == L"u0000001" && taken.detail.find(L"still runs the source") != std::wstring::npos,
                      "fork take-back of a user interrupt: ONE line appended beside the live holder (aimed at the prompt), and the result names the holder");
                const auto line = DescribeInterruptRewind(taken, userStopped, L"fork");
                CHECK(line.find(L"[interrupt-rewind] 5e551011 fork: took back") == 0 && line.find(L"still runs the source") != std::wstring::npos &&
                          line.find(L"the fork sends the prompt again") != std::wstring::npos && line.find(L"restarted claude") == std::wstring::npos,
                      "fork take-back of a user interrupt: the log line names the live source claude, and says the FORK goes on (not a restarted claude)");
                std::filesystem::remove(beat, ec);
                CHECK(RewindInterruptTailForForkSource(userStopped).outcome == ApiErrorRewindOutcome::NotNeeded && ReadBytes(userStoppedPath) == EscDuringReply() + taken.plan.markerLine + "\n",
                      "fork take-back of a user interrupt: a second one writes nothing (taken back already)");
                const auto afterC = AssessForkContinuation(userStopped, false, project, {}, true, true);
                // The prompt's own notes (its date, its prompt snapshot) come back below it, so the tail is an attachment: Claude Code
                // goes on with its own continuation row instead of sending the prompt a second time.
                CHECK(afterC.ask && !afterC.userInterrupt && !afterC.apiError && afterC.tail.verdict == ResumeContinuation::ContinuesTurn && afterC.tail.tailKind == L"prompt",
                      "fork take-back of a user interrupt: once taken back, the next fork's question is situation A (Claude Code goes on from the prompt by itself)");
                CHECK(RewindInterruptTailForForkSource(L"5e551011-0000-4000-8000-0000000000fd").outcome == ApiErrorRewindOutcome::NotNeeded, "fork take-back of a user interrupt: a source with no transcript needs nothing");
            }

            // the restart's front doors: a session interrupted during a reply, planned and rewound through its id
            const std::wstring interrupted = L"5e551011-0000-4000-8000-0000000000b4";
            const auto path = root / L"config" / L"projects" / L"K--x" / (interrupted + L".jsonl");
            WriteBytes(path, EscDuringReply());
            const auto plan = PlanInterruptRewindForSession(interrupted);
            CHECK(plan.verdict == InterruptRewindVerdict::Rewind && plan.targetUuid == L"u0000001", "restart: the plan through the session id");
            const auto r = RewindInterruptTailForSession(interrupted);
            CHECK(r.outcome == ApiErrorRewindOutcome::Appended && ReadBytes(path) == EscDuringReply() + r.plan.markerLine + "\n", "restart: one line appended at the end, nothing else touched");
            CHECK(RewindInterruptTailForSession(interrupted).outcome == ApiErrorRewindOutcome::NotNeeded, "restart: a second rewind writes nothing");
            const auto line = DescribeInterruptRewind(r, interrupted, L"restart");
            CHECK(line.find(L"[interrupt-rewind] 5e551011 restart: took back") == 0 && line.find(L"sends the prompt again") != std::wstring::npos, "restart: the log line");
            CHECK(RewindInterruptTailForSession(L"5e551011-0000-4000-8000-0000000000ff").outcome == ApiErrorRewindOutcome::NotNeeded, "restart: no transcript needs nothing");
        }
        std::filesystem::remove_all(root, ec);
    }

    // The buried turn on disk and in the two assessments, against a scratch config dir (as TestAutoContinueSetting's).
    // Where the two older rewinds end (EndTakeBackAt): whether a resume goes on from the row they point at is the classifier's
    // answer and not the row's kind, and a lost row that would come back below it is closed in the same append. Every shape is
    // stopped twice, by an API error and by the user's Esc in the middle of a reply, and what the lines promise is asked of the
    // classifier again once they stand in the file.
    void TestWhereTheRewindsEnd()
    {
        const std::wstring sid = L"6c43a7ab-0000-4000-8000-0000000000e1";
        struct Shape
        {
            const char* what;
            std::vector<std::string> over; // the rows on the finished step's result r1
            std::string top; // the row the stopped reply hangs from: the rewinds' target
            bool goesOn; // a resume goes on from there
            size_t closed; // lost rows that would come back below it
        };
        const std::vector<Shape> shapes{
            { "the step", {}, "r1", true, 0 },
            { "a skill's text", { SkillText("m1", "r1") }, "m1", true, 0 },
            { "a picture's note", { ImageNote("m1", "r1") }, "m1", true, 0 },
            { "an unmarked meta row", { MetaUser("m1", "r1", "Some meta text.") }, "m1", false, 0 },
            { "the step, a lost continuation beside it", { Continued("c1", "r1") }, "r1", true, 1 },
            { "the step, a continuation with an attachment under it", { Continued("c1", "r1"), Attachment("g1", "c1", "edited_text_file") }, "r1", true, 0 }, // it comes back too, and Claude Code goes on from an attachment by itself
            { "the step, two lost continuations", { Continued("c1", "r1"), Continued("c2", "r1") }, "r1", true, 2 },
            { "the step, a continuation closed before", { Continued("c1", "r1"), SystemNote("n1", "c1"), SystemNote("n2", "c1") }, "r1", true, 0 },
            { "a skill's text, a lost continuation beside it", { SkillText("m1", "r1"), Continued("c1", "m1") }, "m1", true, 1 },
            { "an unmarked meta row, a lost continuation beside it", { MetaUser("m1", "r1", "Some meta text."), Continued("c1", "m1") }, "m1", false, 0 },
        };
        const auto stoppedBy = [](const Shape& s, const std::string& stop, const std::string& stopUuid) {
            std::string bytes = Join({ UserPrompt("u1", "", "fix the bug"), ToolUse("a1", "u1", "msg_1", "toolu_1"), ToolResult("r1", "a1", "toolu_1") });
            for (const auto& row : s.over)
            {
                bytes += row + "\n";
            }
            return bytes + Join({ Partial("p1", s.top, "msg_2", false), stop, LastPrompt(stopUuid) });
        };
        const auto lineCount = [](const std::string& lines) { return lines.empty() ? size_t{ 0 } : static_cast<size_t>(std::count(lines.begin(), lines.end(), '\n')) + 1; };
        const auto resumed = [](const std::string& bytes) { return ClassifyResumeContinuation(bytes, true).verdict; };
        for (const auto& s : shapes)
        {
            const std::string name = s.what;
            const std::wstring top(s.top.begin(), s.top.end()); // an ASCII id
            const size_t lines = 1 + 2 * s.closed;
            const auto expected = s.goesOn ? ResumeContinuation::ContinuesTurn : ResumeContinuation::None;

            const auto error = stoppedBy(s, ApiError("e1", "p1", "API Error: Connection lost mid-response. The response above may be incomplete.", true), "e1");
            const auto p = PlanApiErrorRewind(error, true, sid);
            CHECK(resumed(error) == ResumeContinuation::None && p.verdict == ApiErrorRewindVerdict::Rewind && p.targetUuid == top, (name + ", an API error: a resume waits at it, and the take-back points at the row under the failed reply").c_str());
            CHECK(p.continues == s.goesOn && ApiErrorTakeBackContinues(p) == s.goesOn && p.closedRows == s.closed && lineCount(p.markerLine) == lines, (name + ", an API error: what it promises, and one line plus two notes for every lost row").c_str());
            CHECK(resumed(error + p.markerLine + "\n") == expected, (name + ", an API error: the promise holds once the lines are written").c_str());
            // The automatic restart asks the same promise.
            CHECK(DecideConnectionLostRestartFromPlan(p, L"").verdict == (s.goesOn ? ConnectionLostPlanVerdict::Restart : ConnectionLostPlanVerdict::WouldNotContinue), (name + ", an API error: the automatic restart goes by it").c_str());

            const auto esc = stoppedBy(s, InterruptRow("i1", "p1", false), "i1");
            const auto q = PlanInterruptRewind(esc, true, sid);
            CHECK(resumed(esc) == ResumeContinuation::None && q.targetUuid == top && q.verdict == (s.goesOn ? InterruptRewindVerdict::Rewind : InterruptRewindVerdict::WouldNotContinue),
                  (name + ", the user's Esc: \"uninterrupted\" is offered exactly where the turn would go on").c_str());
            CHECK(q.closedRows == s.closed && lineCount(q.markerLine) == (s.goesOn ? lines : 0), (name + ", the user's Esc: the same lines").c_str());
            CHECK(!s.goesOn || resumed(esc + q.markerLine + "\n") == ResumeContinuation::ContinuesTurn, (name + ", the user's Esc: the turn goes on once they are written").c_str());

            // Written lines are never planned again: the stop lies on a dead branch.
            CHECK(PlanApiErrorRewind(error + p.markerLine + "\n", true, sid).verdict == ApiErrorRewindVerdict::NotApplicable && PlanBuriedTurn(error + p.markerLine + "\n", true, sid, CountedUuids(), L"2026-12-24T18:53:44.130Z").verdict == BuriedTurnVerdict::NotApplicable,
                  (name + ", an API error: nothing is left to take back").c_str());
        }

        // Two lost rows: the notes come in the order of the rows they close, the marker last (a line after it would end its hold).
        {
            const auto lines = PlanInterruptRewind(stoppedBy(shapes[6], InterruptRow("i1", "p1", false), "i1"), true, sid).markerLine;
            const auto first = lines.find("{\"parentUuid\":\"c1\"");
            const auto second = lines.find("{\"parentUuid\":\"c2\"");
            const auto marker = lines.find("{\"type\":\"last-prompt\"");
            CHECK(first == 0 && second != std::string::npos && marker != std::string::npos && lines.rfind("{\"parentUuid\":\"c1\"") < second && lines.rfind("{\"parentUuid\":\"c2\"") < marker && lines.find('\n', marker) == std::string::npos,
                  "rewind's end: the notes in the order of the rows they close, the marker last");
        }

        // The bytes read hold the target but not the call above it: whether the step goes on is not known yet, so more is read.
        {
            // Cut inside the call's own line, which a window then drops as a partial one: the result's row is whole.
            const auto fromCall = [](const std::string& bytes) { return bytes.substr(bytes.find("toolu_1")); };
            const auto error = PlanApiErrorRewind(fromCall(stoppedBy(shapes.front(), ApiError("e1", "p1", "API Error: Overloaded", true), "e1")), false, sid);
            CHECK(error.verdict == ApiErrorRewindVerdict::NeedMoreHistory && error.targetUuid == L"r1" && error.markerLine.empty(), "rewind's end: a step whose call is not in the bytes read asks for more history");
            const auto esc = PlanInterruptRewind(fromCall(stoppedBy(shapes.front(), InterruptRow("i1", "p1", false), "i1")), false, sid);
            CHECK(esc.verdict == InterruptRewindVerdict::NeedMoreHistory && esc.targetUuid == L"r1" && esc.markerLine.empty(), "rewind's end: and so does the interrupt's take-back");
        }

        // The log says that rows were closed, and stays as it always was without any.
        {
            ApiErrorRewindResult r;
            r.outcome = ApiErrorRewindOutcome::Appended;
            r.appendedAtByte = 77;
            r.plan = PlanApiErrorRewind(stoppedBy(shapes[4], ApiError("e1", "p1", "API Error: Overloaded", true), "e1"), true, sid);
            CHECK(DescribeApiErrorRewind(r, sid, L"restart").find(L"line at byte 77, after two notes under each of 1 lost row(s) that would have come back; the resumed claude continues the turn") != std::wstring::npos, "rewind's end: the log names the closed row");
            r.plan = PlanApiErrorRewind(stoppedBy(shapes[0], ApiError("e1", "p1", "API Error: Overloaded", true), "e1"), true, sid);
            CHECK(DescribeApiErrorRewind(r, sid, L"restart").find(L"line at byte 77; the resumed claude continues the turn") != std::wstring::npos, "rewind's end: the usual line is unchanged");
            r.plan = PlanApiErrorRewind(stoppedBy(shapes[3], ApiError("e1", "p1", "API Error: Overloaded", true), "e1"), true, sid);
            CHECK(DescribeApiErrorRewind(r, sid, L"restart").find(L"line at byte 77; Claude Code will NOT continue a turn that stops at this row") != std::wstring::npos, "rewind's end: and a row nobody goes on from is said to be one");
            InterruptRewindResult i;
            i.outcome = ApiErrorRewindOutcome::Appended;
            i.appendedAtByte = 78;
            i.plan = PlanInterruptRewind(stoppedBy(shapes[4], InterruptRow("i1", "p1", false), "i1"), true, sid);
            CHECK(DescribeInterruptRewind(i, sid, L"fork").find(L"line at byte 78, after two notes under each of 1 lost row(s) that would have come back; the fork continues the turn") != std::wstring::npos, "rewind's end: the interrupt's line names it too");
        }
    }

    void TestBuriedTurnSeams()
    {
        const auto root = ScratchDir() / L"buried";
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
        const auto projects = root / L"config" / L"projects" / L"K--x";
        std::filesystem::create_directories(projects, ec);
        std::filesystem::create_directories(root / L"config" / L"sessions", ec);
        EnvOverride configDir(L"CLAUDE_CONFIG_DIR", (root / L"config").wstring());
        EnvOverride processEnv(L"CLAUDE_CODE_RESUME_INTERRUPTED_TURN", L"");
        const std::wstring project = (root / L"project").wstring();
        if (ResolveClaudeAutoContinue(L"", {}).fromSettingsFile)
        {
            std::wprintf(L"  [note] a managed policy file sets the switch here - the buried turn's seams are not checked\n");
            return;
        }
        const auto setSwitch = [&](const char* value) { WriteBytes(root / L"config" / L"settings.json", std::string{ "{\"env\":{\"CLAUDE_CODE_RESUME_INTERRUPTED_TURN\":\"" } + value + "\"}}"); };
        const auto fileOf = [&](const std::wstring& id) { return projects / (id + L".jsonl"); };
        // A heartbeat of THIS process naming a conversation, as a claude's own: its exact creation stamp makes it a live holder.
        const auto beatPath = root / L"config" / L"sessions" / (std::to_wstring(::GetCurrentProcessId()) + L".json");
        const auto beat = [&](const std::wstring& id, const char* status) {
            FILETIME created{}, exited{}, kernel{}, user{};
            ::GetProcessTimes(::GetCurrentProcess(), &created, &exited, &kernel, &user);
            const uint64_t procStart = (static_cast<uint64_t>(created.dwHighDateTime) << 32) | created.dwLowDateTime;
            std::string narrow;
            for (const wchar_t ch : id)
            {
                narrow += static_cast<char>(ch); // an ASCII GUID
            }
            WriteBytes(beatPath, "{\"pid\":" + std::to_string(::GetCurrentProcessId()) + ",\"sessionId\":\"" + narrow + "\",\"procStart\":\"" + std::to_string(procStart) + "\",\"status\":\"" + status + "\"}");
        };
        setSwitch("1");

        // 6c43a7ab's restart: the question it never asked, and the lines
        {
            const std::wstring stuck = L"5e551011-0000-4000-8000-0000000000c1";
            const auto before = BuriedUnderNotes();
            WriteBytes(fileOf(stuck), before);
            CHECK(ClassifyResumeContinuationForSession(stuck).verdict == ResumeContinuation::None && PlanBuriedTurnForSession(stuck).verdict == BuriedTurnVerdict::TakeBack, "buried seams: Claude Code would wait at this session, and the planner sees the turn");
            const auto r = AssessRestartContinuation(stuck, L"", false, project, {}, true);
            CHECK(r.ask && r.buriedTurn && !r.apiError && !r.reforks && r.conversationId == stuck && r.tail.verdict == ResumeContinuation::ContinuesTurn && r.tail.tailKind == L"tool result",
                  "buried seams: the restart asks \"interrupted or uninterrupted?\" about the hidden turn");
            const auto f = AssessForkContinuation(stuck, false, project, {}, true, true);
            CHECK(f.ask && f.buriedTurn && !f.apiError && !f.userInterrupt && f.tail.tailKind == L"tool result", "buried seams: and so does a fork of it");
            const auto refork = AssessRestartContinuation(L"5e551011-0000-4000-8000-0000000000c2", stuck, false, project, {}, true);
            CHECK(refork.ask && refork.buriedTurn && refork.reforks && refork.conversationId == stuck, "buried seams: a never-messaged fork's re-fork asks about its SOURCE's hidden turn");
            const auto running = AssessRestartContinuation(stuck, L"", true, project, {}, true);
            CHECK(running.ask && !running.buriedTurn, "buried seams: a turn that runs right now is asked about as one");
            setSwitch("0");
            const auto off = AssessRestartContinuation(stuck, L"", false, project, {}, true);
            CHECK(!off.ask && !off.buriedTurn && off.why.find(L"does not continue a turn by itself") != std::wstring::npos && !AssessForkContinuation(stuck, false, project, {}, true, true).ask,
                  "buried seams: with the switch off nothing would go on after a take-back either, so nothing is asked");
            setSwitch("1");

            // beside a live claude a resume's take-back writes nothing (its exit would name the hidden end again)
            beat(stuck, "idle");
            const auto refused = TakeBackBuriedTurnForSession(stuck);
            CHECK(refused.outcome == ApiErrorRewindOutcome::Skipped && ReadBytes(fileOf(stuck)) == before && refused.detail.find(L"still runs this conversation") != std::wstring::npos, "buried seams: refused beside a live claude, nothing written");
            std::filesystem::remove(beatPath, ec);

            const auto taken = TakeBackBuriedTurnForSession(stuck);
            const auto after = ReadBytes(fileOf(stuck));
            CHECK(taken.outcome == ApiErrorRewindOutcome::Appended && taken.appendedAtByte == before.size() && after == before + taken.plan.lines + "\n", "buried seams: exactly the planned lines are appended at the end");
            std::vector<std::string> uuids;
            for (size_t i = taken.plan.lines.find("\"uuid\":\""); i != std::string::npos; i = taken.plan.lines.find("\"uuid\":\"", i + 1))
            {
                uuids.push_back(taken.plan.lines.substr(i + 8, 37)); // a GUID and its closing quote
            }
            CHECK(uuids.size() == 2 && uuids[0] != uuids[1] && uuids[0].back() == '"' && uuids[1].back() == '"' && taken.plan.lines.find("\"timestamp\":\"20") != std::string::npos && taken.plan.lines.find("Z\"") != std::string::npos,
                  "buried seams: each note gets a uuid of its own, and this moment's timestamp");
            const auto line = DescribeBuriedTurn(taken, stuck, L"restart");
            CHECK(line.find(L"[buried-turn] 5e551011 restart: the cut-off turn is reachable again") == 0 && line.find(L"1 \"Continue from where you left off.\" row(s) that never got a reply (the last at 2026-12-24T16:45:53.000Z)") != std::wstring::npos &&
                      line.find(L"to r0000001 (tool result); the marker, and two notes under each of 1 row(s) that would come back, at byte " + std::to_wstring(before.size())) != std::wstring::npos && line.find(L"the restarted claude continues the turn") != std::wstring::npos,
                  "buried seams: the log line says what hid the turn, where it goes on and who goes on with it");
            const auto again = TakeBackBuriedTurnForSession(stuck);
            CHECK(again.outcome == ApiErrorRewindOutcome::NotNeeded && ReadBytes(fileOf(stuck)) == after, "buried seams: a second take-back writes nothing");
            CHECK(DescribeBuriedTurn(again, stuck, L"restart") == L"[buried-turn] 5e551011 restart: no cut-off turn is hidden at the end of the conversation", "buried seams: and the log says that nothing is hidden");
            const auto next = AssessRestartContinuation(stuck, L"", false, project, {}, true);
            CHECK(next.ask && !next.buriedTurn && next.tail.verdict == ResumeContinuation::ContinuesTurn, "buried seams: once taken back it is a plain unfinished turn (situation A)");
        }

        // d2d131c7: the turn lies above a line larger than the first window; the file-level reads widen to it
        {
            const std::wstring big = L"5e551011-0000-4000-8000-0000000000c3";
            const auto before = BuriedBehindBigLine();
            WriteBytes(fileOf(big), before);
            CHECK(AssessRestartContinuation(big, L"", false, project, {}, true).buriedTurn, "big line: the restart sees the turn above it");
            const auto taken = TakeBackBuriedTurnForSession(big);
            CHECK(taken.outcome == ApiErrorRewindOutcome::Appended && taken.plan.targetUuid == L"r0000001" && ReadBytes(fileOf(big)) == before + taken.plan.lines + "\n", "big line: and takes it back");
            // The older take-backs under such a line: an API error, the user's interrupt.
            const auto error = projects / L"bigerror.jsonl";
            const auto errorBytes = IncidentTail() + Join({ RequestBlob(300 * 1024) });
            WriteBytes(error, errorBytes);
            const auto re = RewindApiErrorTail(error.wstring(), big);
            CHECK(re.outcome == ApiErrorRewindOutcome::Appended && re.plan.targetUuid == L"r0000001", "big line: an API error above it is found and taken back");
            const std::wstring esc = L"5e551011-0000-4000-8000-0000000000c4";
            WriteBytes(fileOf(esc), EscDuringReply() + Join({ RequestBlob(300 * 1024) }));
            const auto ri = RewindInterruptTailForSession(esc);
            CHECK(ri.outcome == ApiErrorRewindOutcome::Appended && ri.plan.targetUuid == L"u0000001", "big line: the user's interrupt above it is found and taken back");
        }

        // a fork's take-back goes into the SOURCE's file: beside a claude at rest, never beside one that works
        {
            const std::wstring source = L"5e551011-0000-4000-8000-0000000000c5";
            const auto before = BuriedBesideLostCall();
            WriteBytes(fileOf(source), before);
            beat(source, "busy");
            const auto working = TakeBackBuriedTurnForForkSource(source);
            CHECK(working.outcome == ApiErrorRewindOutcome::Skipped && ReadBytes(fileOf(source)) == before && working.detail.find(L"works on the source right now") != std::wstring::npos, "buried fork: refused while the source's claude works");
            CHECK(DescribeBuriedTurn(working, source, L"fork").find(L"[buried-turn] 5e551011 fork: NOT taken back") == 0, "buried fork: and the log says why");
            beat(source, "idle");
            const auto taken = TakeBackBuriedTurnForForkSource(source);
            CHECK(taken.outcome == ApiErrorRewindOutcome::Appended && ReadBytes(fileOf(source)) == before + taken.plan.lines + "\n" && taken.detail.find(L"still runs the source") != std::wstring::npos, "buried fork: appended beside a source claude at rest, which the result names");
            CHECK(DescribeBuriedTurn(taken, source, L"fork").find(L"the fork continues the turn") != std::wstring::npos, "buried fork: the log says that the fork goes on");
            std::filesystem::remove(beatPath, ec);
            CHECK(TakeBackBuriedTurnForForkSource(source).outcome == ApiErrorRewindOutcome::NotNeeded, "buried fork: a second fork finds nothing to take back");
            CHECK(TakeBackBuriedTurnForForkSource(L"5e551011-0000-4000-8000-0000000000fc").outcome == ApiErrorRewindOutcome::NotNeeded && TakeBackBuriedTurnForSession(L"5e551011-0000-4000-8000-0000000000fc").outcome == ApiErrorRewindOutcome::NotNeeded &&
                      PlanBuriedTurnForSession(L"5e551011-0000-4000-8000-0000000000fc").verdict == BuriedTurnVerdict::NotApplicable,
                  "buried fork: a session with no transcript needs nothing");
            CHECK(TakeBackBuriedTurn((projects / L"missing.jsonl").wstring(), source).outcome == ApiErrorRewindOutcome::Failed, "buried: a file that cannot be read is a failure, not a write");
        }

        // the questions' order: an API error with the user's /login over it stays the API error's question
        {
            const std::wstring login = L"5e551011-0000-4000-8000-0000000000c6";
            WriteBytes(fileOf(login), Join({ UserPrompt("u1", "", "x"), ToolUse("a1", "u1", "m1", "toolu_1"), ToolResult("r1", "a1", "toolu_1"), ApiError("e1", "r1", "Not logged in \xC2\xB7 Please run /login", false), Caveat("v1", "e1"), CommandEcho("k1", "v1", "login"),
                                             CommandOut("o1", "k1", "Login successful"), LastPrompt("o1") }));
            const auto r = AssessRestartContinuation(login, L"", false, project, {}, true);
            const auto f = AssessForkContinuation(login, false, project, {}, true, true);
            CHECK(r.ask && r.apiError && !r.buriedTurn && f.apiError && !f.buriedTurn && r.apiErrorPlan.asides == std::vector<std::wstring>{ L"/login" }, "questions' order: an API error under a /login is asked about as the API error");
            const auto noErrors = AssessRestartContinuation(login, L"", false, project, {}, false);
            CHECK(noErrors.ask && noErrors.buriedTurn && noErrors.buriedPlan.asides == std::vector<std::wstring>{ L"/login" }, "questions' order: with API errors never taken back, the turn under the /login is still offered");
            // an error, then a continuation that was cut: the API-error planner's walk begins at the continuation, so this one is D's
            const std::wstring later = L"5e551011-0000-4000-8000-0000000000c7";
            WriteBytes(fileOf(later), Join({ UserPrompt("u1", "", "x"), ToolUse("a1", "u1", "m1", "toolu_1"), ToolResult("r1", "a1", "toolu_1"), ApiError("e1", "r1", "API Error: Connection error.", false), Continued("c1", "e1"), LastPrompt("c1") }));
            const auto d = AssessRestartContinuation(later, L"", false, project, {}, true);
            CHECK(d.ask && d.buriedTurn && !d.apiError && d.buriedPlan.targetUuid == L"e1" && d.tail.verdict == ResumeContinuation::ContinuesTurn, "questions' order: a continuation cut after an error is a hidden turn");
        }
        std::filesystem::remove_all(root, ec);
    }

    void TestForkTurnStopDecision()
    {
        ForkTurnStopFacts f;
        CHECK(DecideForkTurnStop(f, 1000) == ForkTurnStopAction::Wait, "stop watch: a dormant fork waits (unbounded)");
        f.connectionGone = true;
        CHECK(DecideForkTurnStop(f, 1000) == ForkTurnStopAction::Gone, "stop watch: a gone connection ends the watch");
        f = {};
        f.started = true;
        f.startedAtMs = 1000;
        CHECK(DecideForkTurnStop(f, 1100) == ForkTurnStopAction::Wait, "stop watch: started, nothing known yet");
        f.heartbeatKnown = true;
        f.turnRunning = true;
        CHECK(DecideForkTurnStop(f, 5900) == ForkTurnStopAction::PressEsc, "stop watch: busy -> Esc at once");
        f.presses = 1;
        f.lastPressMs = 5900;
        CHECK(DecideForkTurnStop(f, 6000) == ForkTurnStopAction::Wait, "stop watch: still busy right after the press -> wait");
        f.turnRunning = false;
        CHECK(DecideForkTurnStop(f, 6000) == ForkTurnStopAction::Stopped, "stop watch: idle after a press -> stopped");
        f.turnRunning = true;
        CHECK(DecideForkTurnStop(f, 5900 + kForkTurnStopVerifyMs) == ForkTurnStopAction::PressEsc, "stop watch: still busy after the verify window -> press again");
        f.presses = kForkTurnStopMaxPresses;
        CHECK(DecideForkTurnStop(f, 5900 + kForkTurnStopVerifyMs) == ForkTurnStopAction::GaveUp, "stop watch: presses spent -> give up");
        // no heartbeat: the registry stands in, believed only after the verify window
        f = {};
        f.started = true;
        f.startedAtMs = 1000;
        f.registryRunning = true;
        CHECK(DecideForkTurnStop(f, 2000) == ForkTurnStopAction::PressEsc, "stop watch: no heartbeat, the registry says Running -> Esc");
        f.presses = 1;
        f.lastPressMs = 2000;
        f.registryRunning = false;
        CHECK(DecideForkTurnStop(f, 2500) == ForkTurnStopAction::Wait && DecideForkTurnStop(f, 2000 + kForkTurnStopVerifyMs) == ForkTurnStopAction::Stopped, "stop watch: the late registry is believed after the verify window");
        // nothing to stop
        f = {};
        f.started = true;
        f.startedAtMs = 1000;
        f.heartbeatKnown = true;
        f.idleBoxSinceMs = 3000;
        CHECK(DecideForkTurnStop(f, 3000 + kForkTurnStopIdleSettleMs - 1) == ForkTurnStopAction::Wait && DecideForkTurnStop(f, 3000 + kForkTurnStopIdleSettleMs) == ForkTurnStopAction::NothingToStop, "stop watch: idle with the box up for the settle -> nothing to stop");
        f.idleBoxSinceMs = 0;
        CHECK(DecideForkTurnStop(f, 1000 + kForkTurnStopStartCapMs) == ForkTurnStopAction::NothingToStop, "stop watch: the start cap ends a watch that never saw a turn");
        CHECK(std::wstring{ ForkTurnStopActionName(ForkTurnStopAction::PressEsc) } == L"press-esc" && std::wstring{ ForkTurnChoiceName(ForkTurnChoice::Interrupted) } == L"interrupted" && std::wstring{ RestartTurnChoiceName(RestartTurnChoice::Uninterrupt) } == L"uninterrupt", "stop watch: the log words");
        CHECK(RestartTurnChoice{} == RestartTurnChoice::KeepInterrupted && ForkTurnChoice{} == ForkTurnChoice::Uninterrupted, "choices: zero is today's behavior");
        // The third question's two answers (2026-11-06): appended after Ask, so 0 / 1 / 2 keep their meaning, and logged by name.
        CHECK(static_cast<int32_t>(RestartTurnChoice::StopContinuedTurn) == 3 && static_cast<int32_t>(RestartTurnChoice::LetTurnContinue) == 4 &&
                  std::wstring{ RestartTurnChoiceName(RestartTurnChoice::StopContinuedTurn) } == L"stop-continued-turn" && std::wstring{ RestartTurnChoiceName(RestartTurnChoice::LetTurnContinue) } == L"let-turn-continue" &&
                  std::wstring{ RestartTurnChoiceName(static_cast<RestartTurnChoice>(9)) } == L"unknown",
              "choices: the restart's interrupted / uninterrupted answers come after Ask, with their own log words");
        // The fork's take-back answers (2026-11-06, situations B and C): appended after Ask too.
        CHECK(static_cast<int32_t>(ForkTurnChoice::TakeBackAndContinue) == 3 && std::wstring{ ForkTurnChoiceName(ForkTurnChoice::TakeBackAndContinue) } == L"take-back-and-continue" &&
                  static_cast<int32_t>(ForkTurnChoice::TakeBackAndInterrupt) == 4 && std::wstring{ ForkTurnChoiceName(ForkTurnChoice::TakeBackAndInterrupt) } == L"take-back-and-interrupt" &&
                  std::wstring{ ForkTurnChoiceName(static_cast<ForkTurnChoice>(9)) } == L"unknown",
              "choices: the fork's take-back answers come after Ask, with their own log words");
        // What each fork answer does: the take-back (B and C's "uninterrupted", B's "interrupted") and the stop watch (A's and
        // B's "interrupted") — the user's rule "interrupted keeps but replaces error with regular interrupt" is the one answer
        // that does both.
        CHECK(!ForkTurnTakesBack(ForkTurnChoice::Uninterrupted) && !ForkTurnTakesBack(ForkTurnChoice::Interrupted) && !ForkTurnTakesBack(ForkTurnChoice::Ask) &&
                  ForkTurnTakesBack(ForkTurnChoice::TakeBackAndContinue) && ForkTurnTakesBack(ForkTurnChoice::TakeBackAndInterrupt),
              "choices: only the two take-back answers take the source's stop back");
        CHECK(!ForkTurnArmsStopWatch(ForkTurnChoice::Uninterrupted) && ForkTurnArmsStopWatch(ForkTurnChoice::Interrupted) && !ForkTurnArmsStopWatch(ForkTurnChoice::Ask) &&
                  !ForkTurnArmsStopWatch(ForkTurnChoice::TakeBackAndContinue) && ForkTurnArmsStopWatch(ForkTurnChoice::TakeBackAndInterrupt),
              "choices: Interrupted and TakeBackAndInterrupt arm the stop watch, nothing else");
        // The pass-throughs (another window's request, the Telegram bot's launch) carry every decided answer and fork a stray Ask
        // or an unknown value as before.
        CHECK(ForkTurnChoiceForLaunch(ForkTurnChoice::Interrupted) == ForkTurnChoice::Interrupted && ForkTurnChoiceForLaunch(ForkTurnChoice::TakeBackAndContinue) == ForkTurnChoice::TakeBackAndContinue &&
                  ForkTurnChoiceForLaunch(ForkTurnChoice::TakeBackAndInterrupt) == ForkTurnChoice::TakeBackAndInterrupt && ForkTurnChoiceForLaunch(ForkTurnChoice::Uninterrupted) == ForkTurnChoice::Uninterrupted &&
                  ForkTurnChoiceForLaunch(ForkTurnChoice::Ask) == ForkTurnChoice::Uninterrupted && ForkTurnChoiceForLaunch(static_cast<ForkTurnChoice>(9)) == ForkTurnChoice::Uninterrupted,
              "choices: a pass-through carries every decided answer; Ask and unknown values fork as before");
        // The [nav] done line's words: the old " (fork interrupted)" kept for Interrupted, the take-backs named, a plain fork bare.
        CHECK(ForkTurnNavSuffix(ForkTurnChoice::Interrupted, false) == L" (fork interrupted)" && ForkTurnNavSuffix(ForkTurnChoice::Uninterrupted, false).empty() &&
                  ForkTurnNavSuffix(ForkTurnChoice::TakeBackAndContinue, true).find(L"fork uninterrupted, after the take-back") != std::wstring::npos &&
                  ForkTurnNavSuffix(ForkTurnChoice::TakeBackAndInterrupt, true).find(L"a regular interrupt replaces it") != std::wstring::npos &&
                  ForkTurnNavSuffix(ForkTurnChoice::TakeBackAndContinue, false).find(L"nothing to take back") != std::wstring::npos,
              "choices: the fork's [nav] words");
    }

    void TestTurnQuestionTexts()
    {
        const auto r = UninterruptQuestionBody(L"Parser work", false, true, L"refactor the parser", AutoContinueAtRestart::On, L"");
        CHECK(r.find(L"\x201CParser work\x201D") != std::wstring::npos && r.find(L"refactor the parser") != std::wstring::npos && r.find(L"sent again") != std::wstring::npos, "texts: the restart question quotes the title and the prompt");
        CHECK(r.find(L"Restart uninterrupted: before the restart") != std::wstring::npos && r.find(L"Restart interrupted: the restarted session waits for you") != std::wstring::npos &&
                  r.find(L"Nothing is deleted") != std::wstring::npos && r.find(L"Keep it interrupted") == std::wstring::npos && r.find(L"Continue the turn") == std::wstring::npos,
              "texts: both answers are explained, by the buttons' names (the words of every restart and fork question since 2026-11-06)");
        const auto t = UninterruptQuestionBody(L"", true, false, L"", AutoContinueAtRestart::TurnedOnForThisRestart, L"");
        CHECK(t.find(L"this session") != std::wstring::npos && t.find(L"during a tool call") != std::wstring::npos && t.find(L"last step that finished") != std::wstring::npos && t.find(L"this one restart sets it") != std::wstring::npos, "texts: a tool-call interrupt, the switch set for the restart");
        const auto o = UninterruptQuestionBody(L"x", false, false, L"", AutoContinueAtRestart::OffInSettings, L"C:\\cfg\\settings.json");
        CHECK(o.find(L"is off (in C:\\cfg\\settings.json)") != std::wstring::npos && o.find(L"next message continues it") != std::wstring::npos, "texts: a switch off in settings says what happens instead");
        const auto f = ForkTurnQuestionBody(L"Build", false, L"Bash", true);
        CHECK(f.find(L"\x201C" L"Build\x201D is in the middle of a turn") == 0 && f.find(L"Bash call it was running runs again") != std::wstring::npos, "texts: the fork question names the re-run tool");
        CHECK(f.find(L"Fork interrupted") != std::wstring::npos && f.find(L"presses Esc") != std::wstring::npos && f.find(L"beside the original") != std::wstring::npos, "texts: both fork answers are explained");
        const auto g = ForkTurnQuestionBody(L"", true, L"", false);
        CHECK(g.find(L"This session stopped in the middle of a turn") == 0 && g.find(L"the last prompt is sent again") != std::wstring::npos, "texts: a turn left unfinished on disk");
        // The third question (2026-11-06): the restart of a turn that would go on, in the fork question's words.
        const auto h = RestartTurnQuestionBody(L"Build", false, L"Bash", true);
        CHECK(h.find(L"\x201C" L"Build\x201D is in the middle of a turn") == 0 && h.find(L"resumes the conversation in a new Claude") != std::wstring::npos &&
                  h.find(L"Bash call it was running runs again") != std::wstring::npos,
              "texts: the restart question names the session, what a restart does, and the re-run tool");
        CHECK(h.find(L"Restart interrupted") != std::wstring::npos && h.find(L"presses Esc") != std::wstring::npos && h.find(L"Restart uninterrupted") != std::wstring::npos &&
                  h.find(L"carries on with the turn") != std::wstring::npos,
              "texts: both restart answers are explained, by the buttons' names");
        const auto i = RestartTurnQuestionBody(L"", true, L"", false);
        CHECK(i.find(L"This session stopped in the middle of a turn") == 0 && i.find(L"the last prompt is sent again") != std::wstring::npos && i.find(L"\x2014 the ") != std::wstring::npos,
              "texts: a restart of a turn left unfinished on disk that resends its prompt");
        const auto j = RestartTurnQuestionBody(L"x", false, L"", true);
        CHECK(j.find(L"\x2014") == std::wstring::npos, "texts: with no tool and no prompt to resend, no dash clause");
        // Situation B (2026-11-06): a turn that died on an API error, for the restart and for the fork.
        const auto k = ApiErrorTurnQuestionBody(false, L"open bugs", L"API Error: Server error mid-response.", false, AutoContinueAtRestart::On, L"");
        CHECK(k.find(L"The last turn of \x201Copen bugs\x201D stopped on an API error: \x201C" L"API Error: Server error mid-response.\x201D") == 0 && k.find(L"Restart uninterrupted: Agentmaster takes the error back") != std::wstring::npos &&
                  k.find(L"continues the turn by itself") != std::wstring::npos && k.find(L"from the last step that finished") != std::wstring::npos &&
                  k.find(L"Restart interrupted: Agentmaster takes the error back too, then presses Esc") != std::wstring::npos && k.find(L"a regular interrupt in place of the error") != std::wstring::npos &&
                  k.find(L"waits at the error for you") == std::wstring::npos,
              "texts: the restart's API-error question quotes the error and explains both answers - interrupted takes the error back too and replaces it with a regular interrupt");
        const auto l = ApiErrorTurnQuestionBody(true, L"", L"", true, AutoContinueAtRestart::TurnedOnForThisRestart, L"");
        CHECK(l.find(L"The last turn of this session stopped on an API error.") == 0 && l.find(L"Fork uninterrupted") != std::wstring::npos && l.find(L"the source stays where it is") != std::wstring::npos &&
                  l.find(L"your prompt is sent again") != std::wstring::npos && l.find(L"this one fork sets it") != std::wstring::npos &&
                  l.find(L"Fork interrupted: Agentmaster takes the error back for the fork too, then locks the fork's tab and presses Esc") != std::wstring::npos,
              "texts: the fork's API-error question - no title, no error text, the prompt resent, the switch set for this fork, interrupted = take-back + Esc");
        const auto m = ApiErrorTurnQuestionBody(false, L"x", L"e", false, AutoContinueAtRestart::OffInSettings, L"C:\\cfg\\settings.json");
        CHECK(m.find(L"is off (in C:\\cfg\\settings.json)") != std::wstring::npos && m.find(L"your next message continues it") != std::wstring::npos && m.find(L"by itself") == std::wstring::npos &&
                  m.find(L"Restart interrupted: Agentmaster takes the error back too, and the restarted Claude waits for you.") != std::wstring::npos && m.find(L"presses Esc") == std::wstring::npos,
              "texts: a switch off in settings says what happens instead of promising an automatic continuation (no Esc: nothing starts to stop)");
        // Situation C (2026-11-06): the fork of a source whose turn the USER interrupted.
        const auto n = ForkInterruptQuestionBody(L"Parser work", false, true, L"refactor the parser", AutoContinueAtRestart::On, L"");
        CHECK(n.find(L"You interrupted \x201CParser work\x201D in the middle of a reply.") == 0 && n.find(L"would wait at your interrupt too") != std::wstring::npos &&
                  n.find(L"Fork uninterrupted: Agentmaster takes the interrupt back for the fork") != std::wstring::npos && n.find(L"the source stays where it is") != std::wstring::npos &&
                  n.find(L"your prompt \x201Crefactor the parser\x201D is sent again") != std::wstring::npos && n.find(L"Fork interrupted: the fork waits for you, interrupted like its source.") != std::wstring::npos,
              "texts: the fork's user-interrupt question quotes the title and the prompt and explains both answers");
        const auto p = ForkInterruptQuestionBody(L"", true, false, L"", AutoContinueAtRestart::TurnedOnForThisRestart, L"");
        CHECK(p.find(L"You interrupted this session during a tool call.") == 0 && p.find(L"from the last step that finished") != std::wstring::npos && p.find(L"this one fork sets it") != std::wstring::npos,
              "texts: a tool-call interrupt, the switch set for this fork");
        const auto q = ForkInterruptQuestionBody(L"x", false, false, L"", AutoContinueAtRestart::OffInSettings, L"C:\\cfg\\settings.json");
        CHECK(q.find(L"is off (in C:\\cfg\\settings.json)") != std::wstring::npos && q.find(L"your next message there continues it") != std::wstring::npos && q.find(L"by itself") == std::wstring::npos,
              "texts: the user-interrupt fork question with the switch off in settings promises nothing automatic");

        // THE ASIDES (2026-12-15): what the user ran after the stop, as the questions list it — and where each question says so.
        CHECK(DescribeAsidesForQuestion({}).empty(), "asides texts: nothing run, nothing said");
        CHECK(DescribeAsidesForQuestion({ L"/login" }) == L"/login", "asides texts: one command");
        CHECK(DescribeAsidesForQuestion({ L"/login", L"/model" }) == L"/login and /model", "asides texts: two commands joined with 'and'");
        CHECK(DescribeAsidesForQuestion({ L"/login", L"/model", L"!git status" }) == L"/login, /model and !git status", "asides texts: three, the last joined with 'and'");
        CHECK(DescribeAsidesForQuestion({ L"a", L"b", L"c", L"d", L"e", L"f", L"g", L"a" }) == L"a \x00D7" L"2, b, c, d, e, and 2 more", "asides texts: repeats counted, past five distinct the rest counted");
        CHECK(r.find(L"What you ran") == std::wstring::npos && k.find(L"What you ran") == std::wstring::npos && n.find(L"What you ran") == std::wstring::npos,
              "asides texts: a question with no asides reads as before");
        const auto ra = UninterruptQuestionBody(L"x", false, false, L"", AutoContinueAtRestart::On, L"", L"/login and !git status");
        CHECK(ra.find(L"What you ran after the interrupt (/login and !git status) goes onto that branch too, so the continued turn does not see it.") != std::wstring::npos &&
                  ra.find(L"What you ran") < ra.find(L"Restart interrupted:"),
              "asides texts: the restart question names them inside the uninterrupted answer (only it takes the interrupt back)");
        const auto ka = ApiErrorTurnQuestionBody(false, L"x", L"Not logged in", false, AutoContinueAtRestart::On, L"", L"/login");
        CHECK(ka.find(L"What you ran after the error (/login) goes with it either way, so the restarted Claude does not see it.") != std::wstring::npos &&
                  ka.find(L"What you ran") < ka.find(L"Restart uninterrupted:"),
              "asides texts: the API-error restart question names them before both answers (both take the error back)");
        const auto la = ApiErrorTurnQuestionBody(true, L"x", L"Not logged in", false, AutoContinueAtRestart::On, L"", L"/login");
        CHECK(la.find(L"What you ran after the error (/login) stays out of the fork either way; the source keeps it.") != std::wstring::npos && la.find(L"What you ran") < la.find(L"Fork uninterrupted:"),
              "asides texts: the API-error fork question says the source keeps them");
        // Situation D (2026-12-24): a cut-off turn hidden under what the user ran is asked about in A's words, naming it once.
        const auto fa = ForkTurnQuestionBody(L"x", false, L"", false, L"/model");
        CHECK(fa.find(L"What you ran after it stopped (/model) stays out of the fork either way; the source keeps it.") != std::wstring::npos && fa.find(L"What you ran") < fa.find(L"Fork interrupted:"),
              "asides texts: the plain fork question names them before both answers");
        const auto ha = RestartTurnQuestionBody(L"x", false, L"", false, L"/login and /model");
        CHECK(ha.find(L"What you ran after it stopped (/login and /model) goes out of the conversation either way, so the restarted Claude does not see it.") != std::wstring::npos && ha.find(L"What you ran") < ha.find(L"Restart interrupted:"),
              "asides texts: and so does the plain restart question");
        CHECK(f.find(L"What you ran") == std::wstring::npos && h.find(L"What you ran") == std::wstring::npos && ForkTurnQuestionBody(L"Build", false, L"Bash", true, L"") == f && RestartTurnQuestionBody(L"Build", false, L"Bash", true, L"") == h,
              "asides texts: a plain unfinished turn reads as before");
        const auto na = ForkInterruptQuestionBody(L"x", false, true, L"p", AutoContinueAtRestart::On, L"", L"/login");
        CHECK(na.find(L"What you ran after the interrupt (/login) stays out of the fork; the source keeps it.") != std::wstring::npos && na.find(L"What you ran") < na.find(L"Fork interrupted:"),
              "asides texts: the user-interrupt fork question names them inside the uninterrupted answer");

        // A FIRST MESSAGE typed in the fork dialog (AI_TITLES.md §14, 2026-12-25): each answer says when it is sent, and a
        // question without one reads as it always did.
        const auto fm = ForkTurnQuestionBody(L"Build", false, L"Bash", true, {}, true);
        CHECK(fm.find(L"presses Esc the moment the fork starts running, then sends your message.") != std::wstring::npos && fm.find(L"on its own, beside the original, then gets your message.") != std::wstring::npos &&
                  fm.find(L"waits for you") == std::wstring::npos,
              "message texts: a turn in flight - both answers send the message after it");
        CHECK(ForkTurnQuestionBody(L"Build", false, L"Bash", true, {}, false) == f && ForkTurnQuestionBody(L"", true, L"", false, {}, true).find(L"runs the turn on its own, then gets your message.") != std::wstring::npos,
              "message texts: no message, today's words; a turn left on disk");
        const auto lm = ApiErrorTurnQuestionBody(true, L"x", L"e", false, AutoContinueAtRestart::On, L"", {}, true);
        CHECK(lm.find(L"It gets your message when that turn is done.") != std::wstring::npos && lm.find(L"a regular interrupt in place of the error, then sends your message.") != std::wstring::npos && lm.find(L"waits for you") == std::wstring::npos,
              "message texts: an API error");
        const auto mm = ApiErrorTurnQuestionBody(true, L"x", L"e", false, AutoContinueAtRestart::OffInSettings, L"C:\\cfg\\settings.json", {}, true);
        CHECK(mm.find(L"so nothing continues by itself: your message continues the turn.") != std::wstring::npos && mm.find(L"takes the error back for the fork too, then sends your message.") != std::wstring::npos &&
                  mm.find(L"your next message there") == std::wstring::npos,
              "message texts: an API error with the switch off in settings");
        CHECK(ApiErrorTurnQuestionBody(false, L"open bugs", L"API Error: Server error mid-response.", false, AutoContinueAtRestart::On, L"", {}, true) == k,
              "message texts: a restart's question has no message box and never speaks of one");
        const auto nm = ForkInterruptQuestionBody(L"Parser work", false, true, L"refactor the parser", AutoContinueAtRestart::On, L"", {}, true);
        CHECK(nm.find(L"It gets your message when that turn is done.") != std::wstring::npos && nm.find(L"Fork interrupted: the fork starts interrupted like its source, and gets your message at once.") != std::wstring::npos,
              "message texts: the user's own interrupt - a plain fork gets it at once");
        CHECK(ForkInterruptQuestionBody(L"x", false, false, L"", AutoContinueAtRestart::OffInSettings, L"", {}, true).find(L"your message continues the turn.") != std::wstring::npos,
              "message texts: the user's own interrupt with the switch off in settings");

        // WHETHER IT WAITS for a turn the fork goes on with (ForkMessageWaitsForTurn), per situation and answer.
        const auto on = AutoContinueAtRestart::On;
        const auto off = AutoContinueAtRestart::OffInSettings;
        CHECK(!ForkMessageWaitsForTurn(false, false, on, ForkTurnChoice::Uninterrupted), "message wait: no question, nothing goes on - it is sent with the launch");
        CHECK(ForkMessageWaitsForTurn(true, false, on, ForkTurnChoice::Interrupted) && ForkMessageWaitsForTurn(true, false, on, ForkTurnChoice::Uninterrupted),
              "message wait: a turn in flight - for the Esc, or for the turn's end");
        CHECK(ForkMessageWaitsForTurn(true, false, on, ForkTurnChoice::TakeBackAndInterrupt) && ForkMessageWaitsForTurn(true, false, on, ForkTurnChoice::TakeBackAndContinue), "message wait: an API error, both answers");
        CHECK(!ForkMessageWaitsForTurn(true, true, on, ForkTurnChoice::Uninterrupted) && ForkMessageWaitsForTurn(true, true, on, ForkTurnChoice::TakeBackAndContinue),
              "message wait: the user's own interrupt - a plain fork takes it at once, a continued turn comes first");
        CHECK(!ForkMessageWaitsForTurn(true, false, off, ForkTurnChoice::TakeBackAndContinue) && !ForkMessageWaitsForTurn(true, true, off, ForkTurnChoice::TakeBackAndContinue) &&
                  ForkMessageWaitsForTurn(true, false, off, ForkTurnChoice::Interrupted),
              "message wait: with the switch off nothing starts by itself, so nothing is waited for - except the stop watch, which is armed whatever happens");
    }
}

void TestInterruptedTurns()
{
    TestInterruptPlanner();
    TestInterruptAsides();
    TestApiErrorAsides();
    TestResumeClassifier();
    TestMeasuredTails();
    TestLoadedConversation();
    TestBuriedTurnPlanner();
    TestWhereTheRewindsEnd();
    TestAutoContinueSetting();
    TestBuriedTurnSeams();
    TestForkTurnStopDecision();
    TestTurnQuestionTexts();
}

// ===== the AUTOMATIC RESTART after a lost connection (ConnectionLostRestart.h; HOOKS.md "Connection lost mid-response — the
// automatic restart"; the user's request of 2026-11-08) =====
namespace
{
    // A system row Claude Code writes after a turn (its away_summary minutes later, …), parented like its other bookkeeping.
    std::string SystemRow(const std::string& uuid, const std::string& parent, const std::string& subtype)
    {
        return "{\"parentUuid\":" + Parent(parent) + ",\"isSidechain\":false,\"type\":\"system\",\"subtype\":" + Q(subtype) + ",\"isMeta\":false" + Common(uuid, "2026-11-08T09:12:02.775Z") + "}";
    }

    // The 2.1.310 shape of the user's session d42f0aea (2026-11-08, the session that prompted the feature; dummy text): a tool
    // result, the NON-explicit last-prompt claude wrote before the reply, the cut half-response (thinking + text, one message
    // id), the error row with its streamCutCause, the turn_duration and the away_summary written minutes later.
    std::string ConnectionLostTail310()
    {
        return Join({
            UserPrompt("u0000001", "", "dedupe the eateries"),
            ToolUse("a0000001", "u0000001", "msg_1", "toolu_1"),
            ToolResult("r0000001", "a0000001", "toolu_1"),
            LastPrompt("r0000001", "dedupe the eateries"),
            Partial("p0000001", "r0000001", "msg_2", true),
            Partial("p0000002", "p0000001", "msg_2", false),
            ApiError("e0000001", "p0000002", "API Error: Connection lost mid-response. The response above may be incomplete.", true, "stop_sequence", ",\"streamCutCause\":\"stale_connection\""),
            TurnDuration("t0000001", "e0000001"),
            SystemRow("s0000001", "t0000001", "away_summary"),
        });
    }

    // The facts of a session the registry gate restarts: every other case below changes ONE of them.
    ConnectionLostRestartFacts GoFacts()
    {
        ConnectionLostRestartFacts f;
        f.settingOn = true;
        f.takeBackOn = true;
        f.isClaude = true;
        f.live = true;
        f.hostedHere = true;
        f.started = true;
        f.external = false;
        f.state = SessionState::Error;
        f.errorDismissed = false;
        f.errorMessage = L"API Error: Connection lost mid-response. The response above may be incomplete."; // a literal: the view never dangles
        return f;
    }

    // The facts of a session that stopped on a FAILED SIGN-IN (2026-11-26), in a2dad9de's shape: its Error episode stamped at
    // `episodeUnixMs`, its login file rewritten 2,498 ms before that stamp (146 ms after the error row: the token race), the first
    // step of the sign-in pace (30 s) ahead. Every sign-in case below changes ONE of them.
    //   episodeUnixMs — the Error episode's start (wall clock).
    // Returns the facts.
    ConnectionLostRestartFacts SignInFacts(int64_t episodeUnixMs)
    {
        auto f = GoFacts();
        f.errorMessage = L"Not logged in \x00B7 Please run /login"; // a literal: the view never dangles
        f.errorEpisodeUnixMs = episodeUnixMs;
        f.loginWrittenUnixMs = episodeUnixMs - 2498;
        f.backoffMs = 30000;
        f.errorAgeMs = 0;
        return f;
    }

    void TestConnectionLostText()
    {
        // Every text Claude Code 2.1.310's bundle writes for a cut-off response (the stream died after output began: "… The
        // response above may be incomplete."; before any output: "… Try again.") is matched — the 2026-11-08 request, and the
        // watchdog's "The response stopped arriving" of the 2026-11-10 report (session 0c947da9).
        const wchar_t* const cutOff[] = {
            L"API Error: Connection lost mid-response. The response above may be incomplete.",
            L"API Error: The response stopped arriving. The response above may be incomplete.",
            L"API Error: Server error mid-response. The response above may be incomplete.",
            L"API Error: Part of the response never arrived. The response above may be incomplete.",
            L"API Error: The response stream was malformed. The response above may be incomplete.",
            L"API Error: Your computer went to sleep mid-response. The response above may be incomplete.",
            L"API Error: Connection closed mid-response. The response above may be incomplete.", // an older Claude Code's wording
            L"API Error: Connection lost before a response was produced. Try again.",
            L"API Error: The response stalled before a response was produced. Try again.",
            L"API Error: Part of the response never arrived and no response was produced. Try again.",
            L"API Error: The response stream was malformed and no response was produced. Try again.",
            L"API Error: Your computer went to sleep before a response was produced. Try again.",
        };
        for (const auto* text : cutOff)
        {
            CHECK(IsCutOffResponseError(text), "cut-off text: every stream cut Claude Code writes is matched");
        }
        CHECK(IsCutOffResponseError(L"api error: the response STOPPED arriving. THE RESPONSE ABOVE MAY BE INCOMPLETE"), "cut-off text: the match ignores ASCII case and the final period");
        CHECK(IsCutOffResponseError(L"\x05E9\x05DC The response above may be incomplete."), "cut-off text: a non-ASCII prefix does not hide the words");
        CHECK(IsCutOffResponseError(L"API Error: Connection lost mid-response.") && IsCutOffResponseError(L"API Error: Server error mid-response"),
              "cut-off text: a \"mid-response\" cut without the trailing sentence is still matched");
        // Not cut-off responses: HTTP errors that outlived Claude Code's retries, usage limits, a refusal, the cut-off TURN's
        // own Error (Agentmaster's text), an older wording without the sentence, unrelated "may be incomplete" messages.
        const wchar_t* const others[] = {
            L"API Error: 500 Internal server error. This is a server-side issue, usually temporary \x2014 try again in a moment.",
            L"API Error: 529 Overloaded. This is a server-side issue, usually temporary \x2014 try again in a moment.",
            L"API Error: Server is temporarily limiting requests (not your usage limit) \x00B7 Rate limited",
            L"You've hit your limit \x00B7 resets 2am (Asia/Jerusalem)",
            L"Prompt is too long",
            L"API Error: Opus 5.5's safeguards flagged this session",
            L"API Error: Stream idle timeout - no chunks received",
            L"The last turn stopped before it finished.",
            L"Failed to extract executable. The download may be incomplete.",
            L"",
        };
        for (const auto* text : others)
        {
            CHECK(!IsCutOffResponseError(text), "cut-off text: an HTTP error, a usage limit, a refusal or an unrelated message is not a cut-off response");
        }
        CHECK(!ContainsAsciiWordsNoCase(L"The response above may be incomplet", kCutOffResponseMidStreamText), "cut-off text: a text shorter than the words never matches");
        CHECK(!ContainsAsciiWordsNoCase(L"anything", L""), "cut-off text: an empty needle matches nothing");
    }

    // The 2026-11-10 classifier (the user: "Search claude code for other variants of errors we should recover from, also
    // consider accepting part of the message and not exact message"): every text below is Claude Code 2.1.310's bundle
    // (`${Kl}: …` templates, kbe()'s connection words) or a real error row of this PC's transcripts (older versions included).
    void TestAutoRestartClassifier()
    {
        using K = AutoRestartErrorKind;
        // Every cut-off response stays a cut-off response (restarted at once, as before).
        const wchar_t* const cutOff[] = {
            L"API Error: Connection lost mid-response. The response above may be incomplete.",
            L"API Error: The response stopped arriving. The response above may be incomplete.",
            L"API Error: Server error mid-response. The response above may be incomplete.",
            L"API Error: Part of the response never arrived. The response above may be incomplete.",
            L"API Error: The response stream was malformed. The response above may be incomplete.",
            L"API Error: Your computer went to sleep mid-response. The response above may be incomplete.",
            L"API Error: Connection closed mid-response. The response above may be incomplete.",
            L"API Error: Connection lost before a response was produced. Try again.",
            L"API Error: The response stalled before a response was produced. Try again.",
            L"API Error: Part of the response never arrived and no response was produced. Try again.",
            L"API Error: The response stream was malformed and no response was produced. Try again.",
            L"API Error: Your computer went to sleep before a response was produced. Try again.",
        };
        for (const auto* text : cutOff)
        {
            CHECK(ClassifyAutoRestartError(text, 0) == K::CutOff, "classifier: every stream cut is a cut-off response (restarted at once)");
        }
        // Temporary failures: what Claude Code writes once its own retries gave up.
        const wchar_t* const transient[] = {
            L"API Error: 500 Internal server error. This is a server-side issue, usually temporary \x2014 try again in a moment. If it persists, check status.claude.com.",
            L"API Error: 529 Overloaded. This is a server-side issue, usually temporary \x2014 try again in a moment. If it persists, check https://status.claude.com.",
            L"API Error: 502 Bad Gateway. This is a server-side issue, usually temporary \x2014 try again in a moment. If it persists, check your inference gateway (gw.example).",
            L"API Error: Repeated 529 Overloaded errors. The API is at capacity \x2014 this is usually temporary. Try again in a moment. If it persists, check https://status.claude.com.",
            L"API Error: 500 {\"type\":\"error\",\"error\":{\"type\":\"api_error\",\"message\":\"Internal server error\"},\"request_id\":\"req_011CaX\"}",
            L"API Error: Internal server error",
            L"API Error: Overloaded",
            L"API Error: Server is temporarily limiting requests (not your usage limit) \x00B7 Rate limited",
            L"API Error: Request rejected (429) \x00B7 this may be a temporary capacity issue. If it persists, check https://status.claude.com.",
            L"API Error: Connection error.",
            L"API Error: Connection dropped (ECONNRESET)",
            L"API Error: Connection lost",
            L"API Error: Connection lost while your computer was asleep",
            L"API Error: Connection closed before the response finished",
            L"API Error: Connection refused \x2014 a firewall or proxy may be blocking it (ECONNREFUSED)",
            L"API Error: Connection to the API was lost (EPIPE). This is usually temporary \x2014 try again.",
            L"API Error: Unable to connect to API (ECONNREFUSED)",
            L"API Error: Unable to connect to API. Check your internet connection",
            L"API Error: Can't reach the API server \x2014 check your internet or DNS (ENOTFOUND)",
            L"API Error: No internet route \x2014 check your connection or VPN (ENETUNREACH)",
            L"API Error: The socket connection was closed unexpectedly. For more information, pass `verbose: true` in the second argument to fetch()",
            L"Request timed out",
            L"API Error: Request timed out. Check your internet connection and proxy settings",
            L"API Error: No response from API (waited 5m). If a proxy or gateway on your network holds responses until they complete, raise API_TIMEOUT_MS or CLAUDE_STREAM_FIRST_BYTE_TIMEOUT_MS to wait longer.",
            L"API Error: Stream idle timeout - no chunks received",
            L"The model returned an empty response (retry also failed).",
            L"The model's tool call could not be parsed (retry also failed).",
        };
        for (const auto* text : transient)
        {
            CHECK(ClassifyAutoRestartError(text, 0) == K::Transient, "classifier: a server-side or network failure after Claude Code's retries is temporary (restarted after a back-off)");
        }
        // 2026-11-26 (the user's "Not logged in · Please run /login" … "we should also try to auto recover from this", and the pick
        // "the /login family"): every FAILED SIGN-IN is its own kind — the rows of this PC (2.1.183, 2.1.217, 2.1.225, 2.1.322) and
        // 2.1.322's bundle texts, interactive and print mode, whatever HTTP status the row carries.
        const wchar_t* const signIn[] = {
            L"Not logged in \x00B7 Please run /login", // a2dad9de 2026-11-26 (2.1.322), 73b9a3aa / c009b25d / d9a8ed72 2026-07-22 (2.1.217)
            L"Not logged in \x00B7 Run /login",
            L"Please run /login \x00B7 API Error: 401 Invalid authentication credentials", // 9c0233a7 / ecec5ae3 2026-06-20 (2.1.183)
            L"Please run /login \x00B7 API Error: 403 Unable to verify organization membership.", // 02ebbb8d 2026-08-24 (2.1.225)
            L"API Error: 403 terminated \x00B7 Please run /login",
            L"API Error: 401 {\"type\":\"error\",\"error\":{\"type\":\"authentication_error\",\"message\":\"OAuth token has expired. Please obtain a new token or refresh your existing token.\"}}",
            L"API Error: 401 {\"type\":\"error\",\"error\":{\"type\":\"authentication_error\",\"message\":\"Invalid authentication credentials\"}}",
            L"OAuth token revoked \x00B7 Please run /login",
            L"Login expired \x00B7 Please run /login",
            L"Login expired \x00B7 Run /login to sign in again, or re-authenticate your Anthropic profile",
            L"Anthropic profile login expired \x00B7 Re-authenticate your Anthropic profile",
            L"Login reached its time limit \x00B7 Please run /login",
            L"Authentication required \x00B7 Sign in again to continue",
            L"Failed to authenticate: this login reached its time limit \x00B7 Sign in again to continue",
            L"Failed to authenticate: this login reached its time limit and cannot be renewed. Run `claude auth login` to sign in again, or use `claude setup-token` and set CLAUDE_CODE_OAUTH_TOKEN for unattended jobs",
            L"Failed to authenticate: OAuth token revoked. Please log in again or contact your administrator.",
            L"Failed to authenticate: OAuth session expired and could not be refreshed",
            L"API Error: 403 {\"type\":\"error\",\"error\":{\"type\":\"permission_error\",\"message\":\"OAuth token has been revoked. Please obtain a new token.\"}}",
            L"API Error: 401 {\"type\":\"error\",\"error\":{\"type\":\"authentication_error\",\"message\":\"OAuth access token has been revoked\"}}",
            L"Could not refresh your login because another Claude Code process is refreshing it (or exited mid-refresh) \x00B7 Try again in a minute; if it keeps happening, close other Claude Code windows or sign in again with /login",
            L"Failed to refresh OAuth token: another Claude Code process is refreshing it or exited mid-refresh. This is usually transient; retry in a minute, and if it persists close other Claude Code processes or sign in again",
        };
        for (const auto* text : signIn)
        {
            CHECK(ClassifyAutoRestartError(text, 0) == K::SignIn, "classifier: a failed sign-in is its own kind (restarted once the shared Claude login changes)");
        }
        CHECK(ClassifyAutoRestartError(L"Not logged in \x00B7 Please run /login", 401) == K::SignIn && ClassifyAutoRestartError(L"Please run /login \x00B7 API Error: 403 Unable to verify organization membership.", 403) == K::SignIn,
              "classifier: a failed sign-in's 401 / 403 never vetoes it (the sign-in phrases come before the 4xx rule)");
        CHECK(ClassifyAutoRestartError(L"Please run /login \x00B7 API Error: 403 {\"error\":{\"message\":\"Your credit balance is too low\"}}", 403) == K::None &&
                  ClassifyAutoRestartError(L"Not logged in \x00B7 Opus is experiencing high load, please use /model to switch to Sonnet", 0) == K::None,
              "classifier: a \"never\" phrase still wins over a sign-in phrase in the same text (rule 1 first)");
        CHECK(ClassifyAutoRestartError(L"NOT LOGGED IN \x00B7 PLEASE RUN /LOGIN", 0) == K::SignIn, "classifier: a sign-in phrase ignores ASCII case too");
        // Errors that need the user: never restarted — the tricky ones first (a "temporary" phrase in a text that needs the user).
        const wchar_t* const never[] = {
            L"API Error: Unable to connect to API: SSL certificate verification failed (SELF_SIGNED_CERT_IN_CHAIN). The certificate comes from an authority Claude Code doesn't trust",
            L"API Error: Unable to connect to API: SSL certificate has expired", // "certificate" alone keeps these two the user's
            L"API Error: Unable to connect to API: Self-signed certificate detected (DEPTH_ZERO_SELF_SIGNED_CERT)",
            L"API Error: Unable to connect to API: SSL error (ERR_SSL_WRONG_VERSION_NUMBER)",
            L"Opus is experiencing high load, please use /model to switch to Sonnet",
            // 2026-11-26: the sign-in texts whose remedy is NOT a working shared login stay the user's.
            L"Invalid API key \x00B7 Fix external API key",
            L"Your organization has disabled API key authentication \x00B7 Run /login to sign in with your claude.ai account",
            L"Your organization has disabled API key authentication \x00B7 Sign in again with your claude.ai account",
            L"Your organization has disabled Claude subscription access for Claude Code \x00B7 Use an Anthropic API key instead, or ask your admin to enable access",
            L"Claude Code can't use your Claude subscription, usually because a payment is past due \x00B7 Pay or renew at https://claude.ai/settings/billing (if you just paid, try again shortly), or use an Anthropic API key instead",
            L"AWS authentication failed \x00B7 run `aws sso login --profile dev` and retry \x00B7 API Error: 401 The security token included in the request is expired",
            L"Your apiKeyHelper script is failing \x00B7 This usually means you need to re-authenticate with your provider \x00B7 Run /status to see the script's error output",
            L"API Error: 403 {\"type\":\"error\",\"error\":{\"type\":\"permission_error\",\"message\":\"OAuth authentication is currently not allowed for this organization.\"}}",
            L"You've hit your limit \x00B7 resets 2am (Asia/Jerusalem)",
            L"You've hit your session limit \x00B7 resets 10:30am (Asia/Jerusalem)",
            L"You're out of extra usage \x00B7 resets 3am (Asia/Jerusalem)",
            L"You're out of usage credits. Run /usage-credits to keep using Fable 5 or /model to switch models.",
            L"Usage credits are required for this model.",
            L"Credit balance is too low",
            L"Prompt is too long",
            L"Prompt is too long \x00B7 the request is ~1000000 tokens (limit 1000000) but this conversation is only ~900000 tokens",
            L"API Error: Opus 5.5 (1M context)'s safeguards flagged this session (https://www.anthropic.com/legal/aup).",
            L"API Error: 400 {\"type\":\"error\",\"error\":{\"type\":\"invalid_request_error\",\"message\":\"Output blocked by content filtering policy\"}}",
            L"API Error: 400 {\"error\":\"Missing model in request body\"}",
            L"API Error: Claude's response exceeded the 32000 output token maximum. To configure this behavior, set the CLAUDE_CODE_MAX_OUTPUT_TOKENS environment variable.",
            L"API Error: The model has reached its context window limit.",
            L"Autocompact is thrashing: the context refilled to the limit within 3 turns of the previous compact, 3 times in a row.",
            L"There's an issue with the selected model (claude-fable-5). It may not exist or you may not have access to it. Run /model to pick a different model.",
            L"API Error: 400 due to tool use concurrency issues. Run /rewind to recover the conversation.",
            L"API Error: Request rejected (429) \x00B7 Rate limit exceeded: free-models-per-day",
            L"API Error: Could not load AWS credentials \x00B7 ExpiredToken. Check or refresh your AWS credentials and try again.",
            L"The last turn stopped before it finished.",
            L"Something no list knows",
            L"",
        };
        for (const auto* text : never)
        {
            CHECK(ClassifyAutoRestartError(text, 0) == K::None, "classifier: an error that needs the user, or an unknown wording, is never restarted");
        }
        // Partial and case-free: the words anywhere, in any ASCII case, with other words around them.
        CHECK(ClassifyAutoRestartError(L"API ERROR: REPEATED 529 OVERLOADED ERRORS", 0) == K::Transient, "classifier: the match ignores ASCII case");
        CHECK(ClassifyAutoRestartError(L"\x05E9\x05D2\x05D9\x05D0\x05D4: upstream says Internal Server Error (retry later)", 0) == K::Transient, "classifier: the words count anywhere, after any prefix");
        // The HTTP status: the row's own, else the one the text names; a user-action status vetoes even a temporary phrase.
        CHECK(ClassifyAutoRestartError(L"Something no list knows", 503) == K::Transient, "classifier: a 5xx status makes an unknown wording temporary");
        CHECK(ClassifyAutoRestartError(L"Something no list knows", 408) == K::Transient, "classifier: ...so does a 408");
        CHECK(ClassifyAutoRestartError(L"Something no list knows", 429) == K::None, "classifier: a bare 429 is a limit, not temporary");
        CHECK(ClassifyAutoRestartError(L"API Error: 503 upstream connect error", 0) == K::Transient, "classifier: the status the text names counts when the row has none");
        CHECK(ClassifyAutoRestartError(L"API Error: 418 I'm a teapot", 0) == K::None, "classifier: a 4xx the text names is the user's");
        CHECK(ClassifyAutoRestartError(L"API Error: Connection error.", 400) == K::None, "classifier: a 4xx status vetoes a temporary phrase (the request itself was refused)");
        CHECK(ClassifyAutoRestartError(L"API Error: Internal server error", 404) == K::None, "classifier: ...whatever the words");
        CHECK(ClassifyAutoRestartError(L"API Error: Connection lost mid-response. The response above may be incomplete.", 529) == K::CutOff, "classifier: a 5xx never turns a cut-off response into a delayed one");
        CHECK(HttpStatusInErrorText(L"API Error: 529 Overloaded.") == 529 && HttpStatusInErrorText(L"api error: 500 {\"type\":\"error\"}") == 500 &&
                  HttpStatusInErrorText(L"Please run /login \x00B7 API Error: 401 Invalid") == 401 && HttpStatusInErrorText(L"API Error: 500") == 500,
              "status in text: three digits right after \"API Error: \", in any case, anywhere, at the end too");
        CHECK(HttpStatusInErrorText(L"API Error: Connection lost") == 0 && HttpStatusInErrorText(L"API Error: 1234 x") == 0 && HttpStatusInErrorText(L"API Error: 50") == 0 &&
                  HttpStatusInErrorText(L"API Error: 042 x") == 0 && HttpStatusInErrorText(L"Request timed out") == 0 && HttpStatusInErrorText(L"") == 0,
              "status in text: no status without exactly three digits (a leading 0, four digits, two, none)");
        CHECK(IsTransientHttpStatus(500) && IsTransientHttpStatus(529) && IsTransientHttpStatus(599) && IsTransientHttpStatus(408) && !IsTransientHttpStatus(429) && !IsTransientHttpStatus(499) &&
                  !IsTransientHttpStatus(600) && !IsTransientHttpStatus(0),
              "status: 408 and 5xx are temporary, nothing else");
        CHECK(IsUserActionHttpStatus(400) && IsUserActionHttpStatus(401) && IsUserActionHttpStatus(413) && IsUserActionHttpStatus(499) && !IsUserActionHttpStatus(408) &&
                  !IsUserActionHttpStatus(429) && !IsUserActionHttpStatus(500) && !IsUserActionHttpStatus(0),
              "status: every 4xx but 408 and 429 needs the user");
        CHECK(std::wstring{ AutoRestartErrorKindWords(K::CutOff) } == L"a cut-off response" && std::wstring{ AutoRestartErrorKindWords(K::Transient) } == L"a temporary API failure" &&
                  std::wstring{ AutoRestartErrorKindWords(K::SignIn) } == L"a failed sign-in" && std::wstring{ AutoRestartErrorKindWords(K::None) } == L"another error" &&
                  std::wstring{ AutoRestartErrorKindWords(static_cast<K>(99)) } == L"another error",
              "classifier: the kinds' log words (a stray value reads as another error)");
        // The position-returning search.
        CHECK(FindAsciiWordsNoCase(L"xx API error: yy", L"api ERROR") == 3 && FindAsciiWordsNoCase(L"abcabc", L"ABC", 1) == 3 && FindAsciiWordsNoCase(L"abc", L"abc", 4) == std::wstring_view::npos &&
                  FindAsciiWordsNoCase(L"abc", L"") == std::wstring_view::npos && FindAsciiWordsNoCase(L"ab", L"abc") == std::wstring_view::npos,
              "find: the first match at or after `from`, case-free; past the end, an empty needle or a longer needle find nothing");
        // The registry's text against the planner's first line (its status counts only for that row).
        CHECK(SameApiErrorText(L"API Error: 529 Overloaded. This is a server-side issue", L"API Error: 529 Overloaded. This is a server-side issue"), "same row: equal texts");
        CHECK(SameApiErrorText(L"  API Error: 500 Internal\nserver error", L"API Error: 500 Internal"), "same row: the planner's first line, after leading white space");
        CHECK(SameApiErrorText(L"API Error: 500 Internal server error and a very long tail", L"API Error: 500 Internal server\x2026"), "same row: the planner's cut line, its ellipsis dropped");
        CHECK(!SameApiErrorText(L"API Error: 500 Internal server error", L"Prompt is too long") && !SameApiErrorText(L"", L"x") && !SameApiErrorText(L"x", L"") && !SameApiErrorText(L"abc", L"\x2026"),
              "same row: another text, or an empty side, is not the same row");
        // The schedule (2026-11-25, the user's "Doubling, for 6 h" with "every 10 min is the max we wait between tries and also
        // 10% jitter"): 30 s, 1, 2, 4, 8, then 10 minutes, each step SHORTENED by a 0-10 % share per session and step.
        CHECK(std::size(kAutoRestartStepsMs) == 6 && kAutoRestartStepsMs[0] == 30000 && kAutoRestartStepsMs[1] == 60000 && kAutoRestartStepsMs[2] == 120000 &&
                  kAutoRestartStepsMs[3] == 240000 && kAutoRestartStepsMs[4] == 480000 && kAutoRestartStepsMs[5] == 600000,
              "schedule: 30 s, 1, 2, 4, 8, then 10 minutes");
        CHECK(kAutoRestartMaxWaitMs == 600000 && kAutoRestartSeriesGapMs == kAutoRestartMaxWaitMs && kAutoRestartSeriesMs == 6LL * 60 * 60 * 1000 && kAutoRestartJitterPercent == 10 &&
                  kAutoRestartWakeGapMs == 10000,
              "schedule: a 10-minute cap (which is also the series' gap), 6 hours, 10 % jitter, woken restarts 10 s apart");
        const wchar_t* const ids[] = { L"0c947da9-4a4b-4bed-b303-6ffafac36195", L"d42f0aea-61a4-43be-93bc-9785cb87a406", L"bd8f5806-dd80-4d2e-8cf4-2354aaf81699", L"s1", L"s2", L"s3", L"" };
        bool spreadSessions = false, spreadSteps = false;
        const int64_t first = AutoRestartBackoffMs(AutoRestartErrorKind::Transient, 5, ids[0]);
        for (const auto* id : ids)
        {
            for (size_t step = 0; step < 12; ++step)
            {
                const int64_t base = kAutoRestartStepsMs[step < std::size(kAutoRestartStepsMs) ? step : std::size(kAutoRestartStepsMs) - 1];
                const int64_t w = AutoRestartBackoffMs(AutoRestartErrorKind::Transient, step, id);
                CHECK(w <= base && w >= base - base * kAutoRestartJitterPercent / 100, "schedule: every wait is its step, at most 10 % shorter, never longer");
                CHECK(w <= kAutoRestartMaxWaitMs, "schedule: no wait is longer than the 10-minute cap (the user's \"10 min is the max\")");
                CHECK(AutoRestartJitterPercent(id, step) >= 0 && AutoRestartJitterPercent(id, step) <= kAutoRestartJitterPercent, "jitter: a share of 0 to 10 %");
                CHECK(AutoRestartBackoffMs(AutoRestartErrorKind::Transient, step, id) == w, "schedule: a session's wait for a step never changes (the gate is re-judged every tick)");
                if (step > 0 && step < 6)
                {
                    spreadSteps = spreadSteps || AutoRestartJitterPercent(id, step) != AutoRestartJitterPercent(id, step - 1);
                }
            }
            spreadSessions = spreadSessions || AutoRestartBackoffMs(AutoRestartErrorKind::Transient, 5, id) != first;
            CHECK(AutoRestartBackoffMs(AutoRestartErrorKind::Transient, 99, id) <= kAutoRestartMaxWaitMs && AutoRestartBackoffMs(AutoRestartErrorKind::Transient, 99, id) >= 540000,
                  "schedule: past the last step it stays at 9-10 minutes");
            CHECK(AutoRestartBackoffMs(AutoRestartErrorKind::CutOff, 0, id) == 0, "schedule: a cut-off response's FIRST restart of a series runs at once (as since 2026-11-08)");
            CHECK(AutoRestartBackoffMs(AutoRestartErrorKind::CutOff, 1, id) == AutoRestartBackoffMs(AutoRestartErrorKind::Transient, 1, id) &&
                      AutoRestartBackoffMs(AutoRestartErrorKind::CutOff, 1, id) >= 54000,
                  "schedule: ...a later one waits its step like a temporary failure (a stream that keeps dropping is paced too)");
            CHECK(AutoRestartBackoffMs(AutoRestartErrorKind::None, 3, id) == 0, "schedule: None waits nothing (the gate ignores it first)");
        }
        CHECK(spreadSessions, "jitter: different sessions get different waits at the cap (a fleet hit by one outage does not restart in the same second)");
        CHECK(spreadSteps, "jitter: a session's share changes from step to step");
        // 2026-11-26: the SIGN-IN pace (the user's "with 30m delay top cap and same scale like now"): the same doubling, 16 minutes,
        // then 30; the same jitter; no restart at once (only a cut-off response's first one is).
        CHECK(std::size(kAutoRestartSignInStepsMs) == 7 && kAutoRestartSignInStepsMs[0] == 30000 && kAutoRestartSignInStepsMs[1] == 60000 &&
                  kAutoRestartSignInStepsMs[2] == 120000 && kAutoRestartSignInStepsMs[3] == 240000 && kAutoRestartSignInStepsMs[4] == 480000 &&
                  kAutoRestartSignInStepsMs[5] == 960000 && kAutoRestartSignInStepsMs[6] == 1800000,
              "sign-in pace: 30 s, 1, 2, 4, 8, 16, then 30 minutes");
        CHECK(kAutoRestartSignInMaxWaitMs == 1800000 && AutoRestartMaxWaitMsFor(AutoRestartErrorKind::SignIn) == 1800000 &&
                  AutoRestartMaxWaitMsFor(AutoRestartErrorKind::Transient) == kAutoRestartMaxWaitMs && AutoRestartMaxWaitMsFor(AutoRestartErrorKind::CutOff) == kAutoRestartMaxWaitMs,
              "sign-in pace: a 30-minute cap for a failed sign-in, the 10-minute one for every other kind");
        CHECK(kAutoRestartSeriesGapMs == 600000, "sign-in pace: the series' gap stays 10 minutes (it is measured from a restart to the next error, not between restarts)");
        for (const auto* id : ids)
        {
            for (size_t step = 0; step < 12; ++step)
            {
                const int64_t base = kAutoRestartSignInStepsMs[step < std::size(kAutoRestartSignInStepsMs) ? step : std::size(kAutoRestartSignInStepsMs) - 1];
                const int64_t w = AutoRestartBackoffMs(AutoRestartErrorKind::SignIn, step, id);
                CHECK(w <= base && w >= base - base * kAutoRestartJitterPercent / 100 && w <= kAutoRestartSignInMaxWaitMs,
                      "sign-in pace: every wait is its step, at most 10 % shorter, never past the 30-minute cap");
                CHECK(step >= 5 || w == AutoRestartBackoffMs(AutoRestartErrorKind::Transient, step, id), "sign-in pace: its first five steps are the same scale as the other kinds' (and the same share)");
            }
            CHECK(AutoRestartBackoffMs(AutoRestartErrorKind::SignIn, 0, id) >= 27000, "sign-in pace: even its first try waits its step (only a cut-off response's first restart runs at once)");
            CHECK(AutoRestartBackoffMs(AutoRestartErrorKind::SignIn, 99, id) >= 1620000 && AutoRestartBackoffMs(AutoRestartErrorKind::SignIn, 99, id) <= 1800000,
                  "sign-in pace: past its last step it stays at 27-30 minutes");
        }
        CHECK(AutoRestartScheduleWords(AutoRestartErrorKind::Transient, L"then every ") == L"30 s, 1, 2, 4, 8, then every 10 minutes" &&
                  AutoRestartScheduleWords(AutoRestartErrorKind::CutOff, L"then every ") == L"30 s, 1, 2, 4, 8, then every 10 minutes" &&
                  AutoRestartScheduleWords(AutoRestartErrorKind::SignIn, L"then ") == L"30 s, 1, 2, 4, 8, 16, then 30 minutes",
              "schedule words: written from the very tables the gate paces by");
        // The series: a new Error episode continues the newest restart's series when it began less than 10 minutes after it.
        constexpr int64_t kMin = 60 * 1000;
        CHECK(!AutoRestartSeriesContinues(0, 5 * kMin), "series: a session never restarted has no series to continue");
        CHECK(AutoRestartSeriesContinues(100 * kMin, 100 * kMin + 36000), "series: the continuation that met Overloaded again 36 s later continues it (this morning's bd8f5806)");
        CHECK(AutoRestartSeriesContinues(100 * kMin, 110 * kMin - 1) && !AutoRestartSeriesContinues(100 * kMin, 110 * kMin),
              "series: ...up to a millisecond before 10 minutes; at 10 minutes the session had recovered - a new series");
        CHECK(AutoRestartSeriesContinues(100 * kMin, 99 * kMin), "series: an episode that began before the restart (the same one, judged again) continues it");
        AutoRestartHistory h;
        h.lastRestartUnixMs = 100 * kMin;
        h.seriesStartUnixMs = 80 * kMin;
        h.seriesRestarts = 4;
        auto v = AutoRestartSeriesFor(h, 101 * kMin);
        CHECK(v.restarts == 4 && v.startUnixMs == 80 * kMin, "series: a continuing episode takes the series' restarts (the next step) and its first error (the 6 hours)");
        v = AutoRestartSeriesFor(h, 130 * kMin);
        CHECK(v.restarts == 0 && v.startUnixMs == 130 * kMin, "series: a later episode starts a new series at itself, at the first step");
        h.seriesStartUnixMs = 0;
        CHECK(AutoRestartSeriesFor(h, 101 * kMin).startUnixMs == 101 * kMin, "series: an unknown start reads as the episode's");
        CHECK(!AutoRestartSeriesOver(0, 999 * kMin) && !AutoRestartSeriesOver(10 * kMin, 10 * kMin + kAutoRestartSeriesMs - 1) && AutoRestartSeriesOver(10 * kMin, 10 * kMin + kAutoRestartSeriesMs),
              "series: over exactly 6 hours after its first error (an unknown start is never over)");
    }

    void TestConnectionLostRegistryGate()
    {
        using G = ConnectionLostRestartGate;
        const auto go = DecideConnectionLostRestart(GoFacts());
        CHECK(go.gate == G::Go && go.reason.empty(), "gate: a started Claude session hosted here, in an unacknowledged lost-connection Error, restarts");
        // Ignore: not this feature's business (nothing is logged for these).
        {
            auto f = GoFacts();
            f.isClaude = false;
            CHECK(DecideConnectionLostRestart(f).gate == G::Ignore, "gate: a Codex session is ignored");
        }
        {
            auto f = GoFacts();
            f.live = false;
            CHECK(DecideConnectionLostRestart(f).gate == G::Ignore, "gate: an archived session is ignored");
        }
        {
            auto f = GoFacts();
            f.hostedHere = false;
            CHECK(DecideConnectionLostRestart(f).gate == G::Ignore, "gate: a session another window hosts is that window's to restart");
        }
        {
            auto f = GoFacts();
            f.state = SessionState::Running;
            CHECK(DecideConnectionLostRestart(f).gate == G::Ignore, "gate: a session that runs again (a retry) is ignored");
            f.state = SessionState::WaitingForInput;
            CHECK(DecideConnectionLostRestart(f).gate == G::Ignore, "gate: a session out of Error (a rewind) is ignored");
        }
        {
            auto f = GoFacts();
            f.errorDismissed = true;
            CHECK(DecideConnectionLostRestart(f).gate == G::Ignore, "gate: an error the user acknowledged (Move to Idle/Done) is ignored");
        }
        {
            auto f = GoFacts();
            // Since the user's "Search claude code for other variants of errors we should recover from" (2026-11-10): an HTTP
            // error that outlived Claude Code's own retries is a TEMPORARY failure — restarted after its back-off.
            f.errorMessage = L"API Error: 529 Overloaded. This is a server-side issue, usually temporary.";
            f.backoffMs = 60000;
            f.errorAgeMs = 0;
            const auto waiting = DecideConnectionLostRestart(f);
            CHECK(waiting.gate == G::Wait && waiting.reason.find(L"wait before the next automatic restart") != std::wstring_view::npos,
                  "gate: a temporary failure (529 Overloaded) waits for its step first, and says so");
            f.restartNow = true;
            CHECK(DecideConnectionLostRestart(f).gate == G::Go, "gate: the user's Restart now skips the wait");
            f.restartNow = false;
            f.errorAgeMs = 59999;
            CHECK(DecideConnectionLostRestart(f).gate == G::Wait, "gate: ...still waiting a millisecond before the back-off ends");
            f.errorAgeMs = 60000;
            CHECK(DecideConnectionLostRestart(f).gate == G::Go, "gate: ...and restarts once it passed");
            f.errorMessage = L"Something the lists do not know";
            f.errorStatus = 503;
            CHECK(DecideConnectionLostRestart(f).gate == G::Go, "gate: the row's HTTP status (503) makes an unknown wording a temporary failure");
            f.errorStatus = 0;
            CHECK(DecideConnectionLostRestart(f).gate == G::Ignore, "gate: ...and without a status the unknown wording is ignored");
            f.errorMessage = L"API Error: Server is temporarily limiting requests (not your usage limit) \x00B7 Rate limited";
            f.errorStatus = 429;
            CHECK(DecideConnectionLostRestart(f).gate == G::Go, "gate: the transient 429 (\"not your usage limit\") restarts once its back-off passed");
            f.errorMessage = L"You've hit your session limit \x00B7 resets 4am (Asia/Jerusalem)";
            CHECK(DecideConnectionLostRestart(f).gate == G::Ignore, "gate: a usage limit (a 429 too) is ignored");
            f.errorStatus = 0;
            f.errorMessage = L"Prompt is too long";
            CHECK(DecideConnectionLostRestart(f).gate == G::Ignore, "gate: an error that needs the user (a prompt too long) is ignored");
            f.errorMessage = L"The last turn stopped before it finished.";
            CHECK(DecideConnectionLostRestart(f).gate == G::Ignore, "gate: a cut-off turn's Error is ignored");
            // The 2026-11-10 report (session 0c947da9): the stream watchdog's cut, and the other members of the family.
            f.errorMessage = L"API Error: The response stopped arriving. The response above may be incomplete.";
            CHECK(DecideConnectionLostRestart(f).gate == G::Go, "gate: \"The response stopped arriving\" (the stream watchdog's cut) restarts too");
            f.errorMessage = L"API Error: Server error mid-response. The response above may be incomplete.";
            CHECK(DecideConnectionLostRestart(f).gate == G::Go, "gate: \"Server error mid-response\" restarts too");
            f.errorMessage = L"API Error: Connection lost before a response was produced. Try again.";
            CHECK(DecideConnectionLostRestart(f).gate == G::Go, "gate: a stream cut before any output restarts too (the claude waits at it all the same)");
        }
        {
            auto f = GoFacts();
            f.started = false;
            CHECK(DecideConnectionLostRestart(f).gate == G::Ignore, "gate: a dormant tab is ignored (its own start takes the error back)");
        }
        // Decline: a lost connection this window will not restart (logged once per episode).
        {
            auto f = GoFacts();
            f.settingOn = false;
            const auto r = DecideConnectionLostRestart(f);
            CHECK(r.gate == G::Decline && r.reason.find(L"Settings") != std::wstring_view::npos, "gate: the switch off declines, naming the setting");
        }
        {
            auto f = GoFacts();
            f.external = true;
            const auto r = DecideConnectionLostRestart(f);
            CHECK(r.gate == G::Decline && r.reason.find(L"adopted") != std::wstring_view::npos, "gate: an adopted session declines (its ConPTY is the user's shell)");
        }
        {
            auto f = GoFacts();
            f.takeBackOn = false;
            CHECK(DecideConnectionLostRestart(f).gate == G::Decline, "gate: without the API-error take-back a restart heals nothing - declined");
        }
        {
            auto f = GoFacts();
            f.stopIntent = true;
            const auto r = DecideConnectionLostRestart(f);
            CHECK(r.gate == G::Decline && r.reason.find(L"interrupted") != std::wstring_view::npos,
                  "gate: a recorded stop intent (Fork / Restart interrupted) declines - \"uninterrupted\" is the answer the user did not give");
            f.draftTyping = true;
            CHECK(DecideConnectionLostRestart(f).gate == G::Decline, "gate order: a stop intent stays a decline whatever holds");
        }
        // 2026-11-25: the user's own Stop (the badge's, Telegram's) declines this Error episode - before the 6 hours and every hold.
        {
            auto f = GoFacts();
            f.userStopped = true;
            f.seriesOver = true;
            f.backgroundWork = true;
            const auto r = DecideConnectionLostRestart(f);
            CHECK(r.gate == G::Decline && r.reason.find(L"you stopped") != std::wstring_view::npos, "gate: the user's Stop declines (no toast follows), before a give-up and a hold");
            f.settingOn = false;
            CHECK(DecideConnectionLostRestart(f).gate == G::Decline && DecideConnectionLostRestart(f).reason.find(L"Settings") != std::wstring_view::npos,
                  "gate order: the switch off is named first");
        }
        // 2026-11-25: a series past its 6 hours gives up (one toast), whatever holds or waits.
        {
            auto f = GoFacts();
            f.seriesOver = true;
            f.draftTyping = true;
            f.backoffMs = 600000;
            const auto r = DecideConnectionLostRestart(f);
            CHECK(r.gate == G::GiveUp && r.reason.find(L"6 hours") != std::wstring_view::npos, "gate: a series past its 6 hours gives up, whatever holds or waits");
            f.started = false;
            CHECK(DecideConnectionLostRestart(f).gate == G::Ignore, "gate order: a dormant tab is ignored before any give-up");
            f.started = true;
            f.external = true;
            CHECK(DecideConnectionLostRestart(f).gate == G::Decline, "gate order: a decline comes before a give-up");
        }
        // Hold: restarted once the reason passes.
        {
            auto f = GoFacts();
            f.draftTyping = true;
            const auto r = DecideConnectionLostRestart(f);
            CHECK(r.gate == G::Hold && r.reason.find(L"typing") != std::wstring_view::npos, "gate: the user typing in the box right now holds the restart (their next keys would be lost)");
            f.draftTyping = false;
            CHECK(DecideConnectionLostRestart(f).gate == G::Go, "gate: an unsent draft alone no longer holds the restart (2026-11-25: it is carried across, \"Always, safely\")");
        }
        {
            auto f = GoFacts();
            f.boxBusy = true;
            CHECK(DecideConnectionLostRestart(f).gate == G::Hold, "gate: a delivery / draft fill / stop watch owning the box holds the restart");
        }
        {
            auto f = GoFacts();
            f.backgroundWork = true;
            CHECK(DecideConnectionLostRestart(f).gate == G::Hold,
                  "gate: background work (a shell, an agent) holds the restart until the judge's verdict is in (2026-12-21: then a restart, a continuation in place, or a hold for the work - tests_bgjudge.cpp)");
        }
        // The order: Ignore before Decline before Hold.
        {
            auto f = GoFacts();
            f.settingOn = false;
            f.draftTyping = true;
            CHECK(DecideConnectionLostRestart(f).gate == G::Decline, "gate order: a declined restart stays declined whatever holds");
        }
        {
            auto f = GoFacts();
            f.state = SessionState::Idle;
            f.settingOn = false;
            CHECK(DecideConnectionLostRestart(f).gate == G::Ignore, "gate order: a session out of Error is ignored, never declined");
        }
        {
            auto f = GoFacts();
            f.started = false;
            f.external = true;
            f.settingOn = false;
            CHECK(DecideConnectionLostRestart(f).gate == G::Ignore, "gate order: a dormant tab is ignored before any decline");
        }
        {
            auto f = GoFacts();
            f.errorMessage = L"Prompt is too long";
            f.draftTyping = true;
            CHECK(DecideConnectionLostRestart(f).gate == G::Ignore, "gate order: an error the restart does not heal never holds");
        }
        // The order around the back-off: it is the restart's own pacing, so a decline and a hold come first.
        {
            auto f = GoFacts();
            f.errorMessage = L"API Error: Overloaded";
            f.errorStatus = 529;
            f.backoffMs = 60000;
            f.draftTyping = true;
            const auto r = DecideConnectionLostRestart(f);
            CHECK(r.gate == G::Hold && r.reason.find(L"typing") != std::wstring_view::npos, "gate order: a temporary failure with the user typing in its box is a hold, not a back-off");
            f.restartNow = true;
            CHECK(DecideConnectionLostRestart(f).gate == G::Hold, "gate order: Restart now skips the wait, never a hold");
            f.restartNow = false;
            f.draftTyping = false;
            CHECK(DecideConnectionLostRestart(f).gate == G::Wait, "gate: \"API Error: Overloaded\" (529, this morning's bd8f5806) waits for its step");
            f.settingOn = false;
            CHECK(DecideConnectionLostRestart(f).gate == G::Decline, "gate order: ...and the switch off declines it before any back-off");
            f.settingOn = true;
            f.started = false;
            CHECK(DecideConnectionLostRestart(f).gate == G::Ignore, "gate order: a dormant tab's temporary failure is ignored (its own start takes it back)");
        }
        {
            auto f = GoFacts(); // a cut-off response
            CHECK(DecideConnectionLostRestart(f).gate == G::Go, "gate: a cut-off response with no wait (its series' first restart) restarts at once");
            f.backoffMs = 60000; // a later restart of its series: the window passes its step
            f.errorAgeMs = 1000;
            CHECK(DecideConnectionLostRestart(f).gate == G::Wait, "gate: ...a later restart of its series waits its step like any other (2026-11-25)");
        }
    }

    // 2026-11-26: the LOGIN WATCH of a failed sign-in (the user's "detect how claude code keeps track of login and just monitor for
    // state change, no reading anything important"): did the shared login change since the failing claude loaded it?
    void TestSignInLoginWatch()
    {
        using C = SignInLoginChange;
        constexpr int64_t E = 100LL * 60 * 60 * 1000; // an Error episode's start (wall clock)
        // a2dad9de (2026-11-26): its login file was rewritten 146 ms AFTER its error row, 2.5 s before the registry stamped the episode.
        CHECK(JudgeSignInLoginChange(E - 2498, E, 0) == C::Changed, "login watch: a2dad9de - a login rewritten around the error is one the failing claude did not have");
        CHECK(JudgeSignInLoginChange(E - kSignInRaceWindowMs + 1, E, 0) == C::Changed && JudgeSignInLoginChange(E - kSignInRaceWindowMs, E, 0) == C::Unchanged,
              "login watch: ...anywhere in the minute before the episode, to the millisecond");
        CHECK(JudgeSignInLoginChange(E - 3600000, E, 0) == C::Unchanged, "login watch: a login written an hour before the error is the one that failed - a restart would fail alike");
        CHECK(JudgeSignInLoginChange(E + 600000, E, 0) == C::Changed, "login watch: a sign-in after the error (the user's /login in any tab) is a change");
        CHECK(JudgeSignInLoginChange(0, E, 0) == C::Unwatched && JudgeSignInLoginChange(-5, E, E - 1000) == C::Unwatched, "login watch: no login file is not watched (the pace alone decides)");
        // After a restart of the series: only a write after that restart is new to the restarted claude (it loaded the login at its start).
        const int64_t restart = E - 5000;
        CHECK(JudgeSignInLoginChange(restart + 1, E, restart) == C::Changed, "login watch: after a restart, a write after it is a change");
        CHECK(JudgeSignInLoginChange(restart, E, restart) == C::Unchanged && JudgeSignInLoginChange(restart - 1000, E, restart) == C::Unchanged,
              "login watch: ...one at or before it is what the restarted claude loaded, even inside the race window (one write never loops)");
        CHECK(kSignInRaceWindowMs == 60000, "login watch: a minute of race window");
        // The wake: only a write well after the episode began is a sign-in that wakes it at once; a write within seconds of the error
        // may be the failing claude's own save of a refreshed token (a2dad9de's came 146 ms after its row), which only the pace restarts.
        CHECK(kSignInWakeSettleMs == 15000, "login wake: 15 s of settle after the episode began");
        CHECK(!SignInLoginWakes(E - 2498, E) && !SignInLoginWakes(E + kSignInWakeSettleMs, E) && SignInLoginWakes(E + kSignInWakeSettleMs + 1, E),
              "login wake: a write before the episode, or within its first 15 s, never wakes it; one after, to the millisecond, does");
        CHECK(SignInLoginWakes(E + 20LL * 60000, E) && !SignInLoginWakes(0, E) && !SignInLoginWakes(0, -kSignInWakeSettleMs - 5),
              "login wake: the user's /login minutes later wakes it; no login file never does (even against a stray episode time)");
    }

    // 2026-11-26: the registry gate on a FAILED SIGN-IN — the login decides, the sign-in pace spaces, 6 hours bound it.
    void TestSignInRegistryGate()
    {
        using G = ConnectionLostRestartGate;
        constexpr int64_t E = 100LL * 60 * 60 * 1000; // an Error episode's start (wall clock)
        // a2dad9de's shape: the login rewritten around the error, so the first try waits its 30 s step, then goes.
        {
            auto f = SignInFacts(E);
            const auto r = DecideConnectionLostRestart(f);
            CHECK(r.gate == G::Wait && r.reason.find(L"changed around the error") != std::wstring_view::npos,
                  "sign-in gate: a2dad9de - the login changed around the error, so the first try waits its 30 s step, and says why");
            f.errorAgeMs = 30000;
            CHECK(DecideConnectionLostRestart(f).gate == G::Go, "sign-in gate: ...and restarts once it passed (a fresh claude reads the new login)");
        }
        // The login has not changed since it failed: no restart, whatever the step says - it HOLDS for a sign-in.
        {
            auto f = SignInFacts(E);
            f.loginWrittenUnixMs = E - 3600000;
            f.errorAgeMs = 5LL * 3600000; // hours after its step passed
            const auto r = DecideConnectionLostRestart(f);
            CHECK(r.gate == G::Hold && r.reason == kSignInHoldReason && r.reason.find(L"/login") != std::wstring_view::npos,
                  "sign-in gate: an unchanged login holds for a sign-in (no restarts on a timer: the user's note), naming /login");
            f.restartNow = true;
            CHECK(DecideConnectionLostRestart(f).gate == G::Go, "sign-in gate: the user's Restart now skips the wait for a sign-in (they asked for a restart)");
            f.restartNow = false;
            f.draftTyping = true;
            CHECK(DecideConnectionLostRestart(f).reason.find(L"typing") != std::wstring_view::npos, "sign-in gate order: the other holds come first (they pass by themselves)");
            f.draftTyping = false;
            f.seriesOver = true;
            const auto over = DecideConnectionLostRestart(f);
            CHECK(over.gate == G::GiveUp && over.reason.find(L"login") != std::wstring_view::npos, "sign-in gate: 6 hours after the first error it gives up (one toast), in its own words");
            f.seriesOver = false;
            f.settingOn = false;
            CHECK(DecideConnectionLostRestart(f).gate == G::Decline, "sign-in gate: the switch off declines it like any other kind");
            f.settingOn = true;
            f.started = false;
            CHECK(DecideConnectionLostRestart(f).gate == G::Ignore, "sign-in gate: a dormant tab is ignored (its own start takes the error back)");
        }
        // A sign-in after the error began (the user's /login, another claude's refresh): the window claimed a wake slot (the backoff).
        {
            auto f = SignInFacts(E);
            f.loginWrittenUnixMs = E + 20LL * 60000;
            f.errorAgeMs = 20LL * 60000 + 2000;
            f.backoffMs = 20LL * 60000 + 10000; // the slot the window claimed: 8 s from now
            const auto r = DecideConnectionLostRestart(f);
            CHECK(r.gate == G::Wait && r.reason.find(L"after a sign-in") != std::wstring_view::npos, "sign-in gate: a sign-in after the error wakes it - its turn in the wake queue, said so");
            f.errorAgeMs = f.backoffMs;
            CHECK(DecideConnectionLostRestart(f).gate == G::Go, "sign-in gate: ...and restarts at its slot");
        }
        // A write within the settle after the episode began (the failing claude's own save): a change, paced by its step - no wake.
        {
            auto f = SignInFacts(E);
            f.loginWrittenUnixMs = E + 3000;
            const auto r = DecideConnectionLostRestart(f);
            CHECK(r.gate == G::Wait && r.reason.find(L"changed around the error") != std::wstring_view::npos && r.reason.find(L"after a sign-in") == std::wstring_view::npos,
                  "sign-in gate: a write 3 s after the episode began is a change paced by its step, never the wake (no loop on a claude's own save)");
        }
        // After a restart of the series that failed again: only a NEW write lets the next try go, and never sooner than its step.
        {
            auto f = SignInFacts(E);
            f.seriesLastRestartUnixMs = E - 8000;
            f.loginWrittenUnixMs = E - 30000; // before that restart: the restarted claude read it, and failed
            f.backoffMs = 60000;
            f.errorAgeMs = 3600000;
            CHECK(DecideConnectionLostRestart(f).gate == G::Hold, "sign-in gate: a restart that failed on an unchanged login waits for a sign-in, not for its step (no restart loop)");
            f.loginWrittenUnixMs = E - 3000; // written after that restart: new to it
            CHECK(DecideConnectionLostRestart(f).gate == G::Go, "sign-in gate: ...a write after that restart lets the next try go once its step passed");
            f.errorAgeMs = 1000;
            CHECK(DecideConnectionLostRestart(f).gate == G::Wait, "sign-in gate: ...never sooner than its step (the pace spaces a login that keeps changing without healing)");
        }
        // No login file to watch (signed out, or a login kept elsewhere): the sign-in pace alone, as the user first asked.
        {
            auto f = SignInFacts(E);
            f.loginWrittenUnixMs = 0;
            f.backoffMs = 1800000;
            f.errorAgeMs = 1000;
            const auto r = DecideConnectionLostRestart(f);
            CHECK(r.gate == G::Wait && r.reason.find(L"cannot be watched") != std::wstring_view::npos, "sign-in gate: an unwatched login waits its step, and says why");
            f.errorAgeMs = 1800000;
            CHECK(DecideConnectionLostRestart(f).gate == G::Go, "sign-in gate: ...and restarts when it passed");
        }
        // Every other kind ignores the login facts.
        {
            auto f = GoFacts();
            f.errorEpisodeUnixMs = E;
            f.loginWrittenUnixMs = E - 3600000;
            CHECK(DecideConnectionLostRestart(f).gate == G::Go, "sign-in gate: a cut-off response never waits for a sign-in");
        }
    }

    void TestConnectionLostTranscriptGate()
    {
        const std::wstring sid = L"5e551011-0000-4000-8000-000000000001";
        const auto plan = PlanApiErrorRewind(ConnectionLostTail310(), true, sid);
        CHECK(plan.verdict == ApiErrorRewindVerdict::Rewind && plan.targetUuid == L"r0000001" && plan.targetKind == L"tool result" && plan.partialRows == 2 && plan.errorUuid == L"e0000001",
              "transcript gate: the 2.1.310 shape (streamCutCause, a non-explicit marker before the reply, an away_summary) plans the take-back onto the tool result");
        const auto go = DecideConnectionLostRestartFromPlan(plan, L"");
        CHECK(go.verdict == ConnectionLostPlanVerdict::Restart && go.reason.empty(), "transcript gate: a new error row restarts");
        CHECK(DecideConnectionLostRestartFromPlan(plan, L"e0000001").verdict == ConnectionLostPlanVerdict::AlreadyRestarted,
              "transcript gate: the error row a restart was already made for is never restarted again (that restart did not take it back)");
        CHECK(DecideConnectionLostRestartFromPlan(plan, L"e0000000").verdict == ConnectionLostPlanVerdict::Restart,
              "transcript gate: another error row restarts (how many a stretch of trouble gets is the series' business since 2026-11-25)");
        {
            // A long series no longer meets a budget here: the registry gate's GiveUp ends it after 6 hours.
            AutoRestartHistory many;
            many.lastErrorUuid = L"e0000000";
            many.seriesRestarts = 25;
            many.lastRestartUnixMs = 1;
            many.seriesStartUnixMs = 1;
            CHECK(DecideConnectionLostRestartFromPlan(plan, 0, many).verdict == ConnectionLostPlanVerdict::Restart, "transcript gate: a 26th restart of a series is not refused here");
        }
        // Already taken back (the line is in the file): nothing left to heal.
        const auto rewound = PlanApiErrorRewind(ConnectionLostTail310() + plan.markerLine + "\n", true, sid);
        CHECK(DecideConnectionLostRestartFromPlan(rewound, L"").verdict == ConnectionLostPlanVerdict::NothingToTakeBack, "transcript gate: a transcript already taken back has nothing to heal");
        // A TEMPORARY failure at the active leaf (2026-11-10): an HTTP error that outlived Claude Code's retries, its first
        // response to a prompt — the take-back lands on the prompt, which the resume sends again.
        {
            const auto bytes = Join({
                UserPrompt("u1", "", "go"),
                ApiError("e1", "u1", "API Error: 529 Overloaded. This is a server-side issue, usually temporary.", false, "stop_sequence", ",\"apiErrorStatus\":529"),
                TurnDuration("t1", "e1"),
            });
            const auto p = PlanApiErrorRewind(bytes, true, sid);
            CHECK(p.verdict == ApiErrorRewindVerdict::Rewind && p.targetUuid == L"u1" && p.targetKind == L"prompt" && p.partialRows == 0,
                  "transcript gate: a 529 after Claude Code's retries plans the take-back onto the prompt");
            AutoRestartHistory none;
            CHECK(DecideConnectionLostRestartFromPlan(p, 529, none).verdict == ConnectionLostPlanVerdict::Restart, "transcript gate: a temporary failure (529 Overloaded) restarts");
            AutoRestartHistory again;
            again.lastErrorUuid = L"e1";
            CHECK(DecideConnectionLostRestartFromPlan(p, 529, again).verdict == ConnectionLostPlanVerdict::AlreadyRestarted, "transcript gate: a temporary failure's row is never restarted twice either");
            CHECK(DecideConnectionLostRestartFromPlan(p, L"e1").verdict == ConnectionLostPlanVerdict::AlreadyRestarted, "transcript gate: ...in the original call shape too");
        }
        // This morning's shape (bd8f5806, 2026-11-25, dummy text): a tool result, then "API Error: Overloaded" with its 529 and
        // error "unknown", then its turn_duration — the take-back lands on the tool result, which the continuation goes on from.
        {
            const auto bytes = Join({
                UserPrompt("u1", "", "go"),
                ToolUse("a1", "u1", "msg_1", "toolu_1"),
                ToolResult("r1", "a1", "toolu_1"),
                ApiError("e1", "r1", "API Error: Overloaded", false, "stop_sequence", ",\"error\":\"unknown\",\"apiErrorStatus\":529,\"failedResponseHadNoToolCall\":true"),
                TurnDuration("t1", "e1"),
            });
            const auto p = PlanApiErrorRewind(bytes, true, sid);
            CHECK(p.verdict == ApiErrorRewindVerdict::Rewind && p.targetUuid == L"r1" && p.targetKind == L"tool result",
                  "transcript gate: \"API Error: Overloaded\" after a tool result plans the take-back onto the tool result");
            CHECK(DecideConnectionLostRestartFromPlan(p, 529, AutoRestartHistory{}).verdict == ConnectionLostPlanVerdict::Restart &&
                      DecideConnectionLostRestartFromPlan(p, 0, AutoRestartHistory{}).verdict == ConnectionLostPlanVerdict::Restart,
                  "transcript gate: ...and restarts it, its words alone (\"overloaded\") enough without the row's 529");
        }
        // 2026-11-26: a2dad9de's shape (dummy text around the real error row): a tool result, then "Not logged in · Please run /login"
        // (error authentication_failed, no apiErrorStatus, no tool call), then its turn_duration — the take-back lands on the tool
        // result, and a failed sign-in restarts like the others (the login watch already agreed in the registry gate).
        {
            const auto bytes = Join({
                UserPrompt("u1", "", "go"),
                ToolUse("a1", "u1", "msg_1", "toolu_1"),
                ToolResult("r1", "a1", "toolu_1"),
                ApiError("e1", "r1", "Not logged in \xC2\xB7 Please run /login", false, "stop_sequence", ",\"error\":\"authentication_failed\",\"failedResponseHadNoToolCall\":true"),
                TurnDuration("t1", "e1"),
            });
            const auto p = PlanApiErrorRewind(bytes, true, sid);
            CHECK(p.verdict == ApiErrorRewindVerdict::Rewind && p.targetUuid == L"r1" && p.targetKind == L"tool result" && p.errorText == L"Not logged in \x00B7 Please run /login",
                  "transcript gate: a2dad9de's \"Not logged in\" after a tool result plans the take-back onto the tool result");
            CHECK(DecideConnectionLostRestartFromPlan(p, 0, AutoRestartHistory{}).verdict == ConnectionLostPlanVerdict::Restart, "transcript gate: ...and restarts it (a failed sign-in, 2026-11-26)");
            AutoRestartHistory again;
            again.lastErrorUuid = L"e1";
            CHECK(DecideConnectionLostRestartFromPlan(p, 0, again).verdict == ConnectionLostPlanVerdict::AlreadyRestarted, "transcript gate: ...never twice for one sign-in row");
        }
        {
            const auto bytes = Join({ UserPrompt("u1", "", "go"), ApiError("e1", "u1", "Please run /login \xC2\xB7 API Error: 401 Invalid authentication credentials", false, "stop_sequence", ",\"apiErrorStatus\":401"), TurnDuration("t1", "e1") });
            CHECK(DecideConnectionLostRestartFromPlan(PlanApiErrorRewind(bytes, true, sid), 401, AutoRestartHistory{}).verdict == ConnectionLostPlanVerdict::Restart,
                  "transcript gate: a 401 \"Please run /login\" restarts onto the prompt (its status never vetoes a failed sign-in)");
        }
        // A wording neither list knows: only the registry's HTTP status makes it a temporary failure.
        {
            const auto bytes = Join({ UserPrompt("u1", "", "go"), ApiError("e1", "u1", "API Error: upstream connect error or disconnect/reset before headers", false), TurnDuration("t1", "e1") });
            const auto p = PlanApiErrorRewind(bytes, true, sid);
            CHECK(DecideConnectionLostRestartFromPlan(p, 503, AutoRestartHistory{}).verdict == ConnectionLostPlanVerdict::Restart, "transcript gate: an unknown wording with the row's 503 restarts");
            CHECK(DecideConnectionLostRestartFromPlan(p, 0, AutoRestartHistory{}).verdict == ConnectionLostPlanVerdict::NotThisError, "transcript gate: ...and without it is left to the user");
        }
        // Another error at the active leaf: one that needs the user (a prompt too long).
        {
            const auto bytes = Join({
                UserPrompt("u1", "", "go"),
                ApiError("e1", "u1", "Prompt is too long", false, "stop_sequence", ",\"apiErrorStatus\":400"),
                TurnDuration("t1", "e1"),
            });
            const auto r = DecideConnectionLostRestartFromPlan(PlanApiErrorRewind(bytes, true, sid), 400, AutoRestartHistory{});
            CHECK(r.verdict == ConnectionLostPlanVerdict::NotThisError && r.reason.find(L"Prompt is too long") != std::wstring::npos, "transcript gate: the transcript's error needs the user - not restarted, and the log quotes it");
        }
        // The 2026-11-10 report's shape (session 0c947da9, 2.1.310, dummy text): a tool result, a THINKING-ONLY half-response, the
        // stream watchdog's error row ("The response stopped arriving", streamCutCause "watchdog") and its turn_duration.
        {
            const auto bytes = Join({
                UserPrompt("u1", "", "cancel and copy prompt"),
                ToolUse("a1", "u1", "msg_1", "toolu_1"),
                ToolResult("r1", "a1", "toolu_1"),
                LastPrompt("r1", "cancel and copy prompt"),
                Partial("p1", "r1", "msg_2", true),
                ApiError("e1", "p1", "API Error: The response stopped arriving. The response above may be incomplete.", true, "stop_sequence", ",\"streamCutCause\":\"watchdog\""),
                TurnDuration("t1", "e1"),
            });
            const auto p = PlanApiErrorRewind(bytes, true, sid);
            CHECK(p.verdict == ApiErrorRewindVerdict::Rewind && p.targetUuid == L"r1" && p.targetKind == L"tool result" && p.partialRows == 1,
                  "transcript gate: the watchdog's cut after a thinking-only half-response plans the take-back onto the tool result");
            CHECK(DecideConnectionLostRestartFromPlan(p, L"").verdict == ConnectionLostPlanVerdict::Restart, "transcript gate: \"The response stopped arriving\" restarts");
        }
        // A stream cut before any output: no half-response, the take-back lands on the tool result all the same.
        {
            const auto bytes = Join({
                UserPrompt("u1", "", "go"),
                ToolUse("a1", "u1", "msg_1", "toolu_1"),
                ToolResult("r1", "a1", "toolu_1"),
                ApiError("e1", "r1", "API Error: The response stalled before a response was produced. Try again.", false, "stop_sequence", ",\"streamCutCause\":\"watchdog\",\"streamWatchdogGaveUp\":true"),
                TurnDuration("t1", "e1"),
            });
            const auto p = PlanApiErrorRewind(bytes, true, sid);
            CHECK(p.verdict == ApiErrorRewindVerdict::Rewind && p.targetUuid == L"r1" && p.partialRows == 0 && DecideConnectionLostRestartFromPlan(p, L"").verdict == ConnectionLostPlanVerdict::Restart,
                  "transcript gate: a stream cut before any output restarts (nothing to step over, the tool result is the target)");
        }
        // The planner leaves the error alone: a refusal, a torn last line, two responses above the error.
        {
            const auto refusal = Join({ UserPrompt("u1", "", "x"), Partial("p1", "u1", "msg_1", false), ApiError("e1", "p1", "API Error: Connection lost mid-response.", true, "refusal"), TurnDuration("t1", "e1") });
            CHECK(DecideConnectionLostRestartFromPlan(PlanApiErrorRewind(refusal, true, sid), L"").verdict == ConnectionLostPlanVerdict::NotTakenBack, "transcript gate: a refused response is never taken back, so never restarted");
            auto torn = ConnectionLostTail310();
            torn.pop_back();
            CHECK(DecideConnectionLostRestartFromPlan(PlanApiErrorRewind(torn, true, sid), L"").verdict == ConnectionLostPlanVerdict::NotTakenBack, "transcript gate: a torn last line is not restarted");
            const auto two = Join({
                UserPrompt("u1", "", "x"),
                Reply("a1", "u1", "msg_A", "complete answer"),
                Partial("p1", "a1", "msg_B", false),
                ApiError("e1", "p1", "API Error: Connection lost mid-response.", true),
                TurnDuration("t1", "e1"),
            });
            const auto r = DecideConnectionLostRestartFromPlan(PlanApiErrorRewind(two, true, sid), L"");
            CHECK(r.verdict == ConnectionLostPlanVerdict::NotTakenBack && !r.reason.empty(), "transcript gate: an unknown shape is not restarted, and the planner's reason is logged");
        }
        // The take-back lands on a row Claude Code would not continue by itself (a slash command's skill text).
        {
            const auto bytes = Join({
                UserPrompt("u1", "", "<command-name>/np-function</command-name>"),
                MetaUser("m1", "u1", "When user requests /np-function, follow these instructions"),
                Partial("p1", "m1", "msg_1", false),
                ApiError("e1", "p1", "API Error: Connection lost mid-response. The response above may be incomplete.", true),
                TurnDuration("t1", "e1"),
            });
            const auto r = DecideConnectionLostRestartFromPlan(PlanApiErrorRewind(bytes, true, sid), L"");
            CHECK(r.verdict == ConnectionLostPlanVerdict::WouldNotContinue && r.reason.find(L"meta") != std::wstring::npos, "transcript gate: a meta target would not continue - not restarted");
        }
        // A healthy transcript (the race where the user retried meanwhile).
        {
            const auto healthy = Join({ UserPrompt("u1", "", "x"), Reply("a1", "u1", "m", "ok"), TurnDuration("t1", "a1") });
            CHECK(DecideConnectionLostRestartFromPlan(PlanApiErrorRewind(healthy, true, sid), L"").verdict == ConnectionLostPlanVerdict::NothingToTakeBack, "transcript gate: no error at the leaf - nothing to heal");
        }
        CHECK(std::wstring{ ConnectionLostPlanVerdictName(ConnectionLostPlanVerdict::Restart) } == L"restart" &&
                  std::wstring{ ConnectionLostPlanVerdictName(ConnectionLostPlanVerdict::AlreadyRestarted) } == L"already-restarted" &&
                  std::wstring{ ConnectionLostPlanVerdictName(static_cast<ConnectionLostPlanVerdict>(99)) } == L"unknown",
              "transcript gate: the verdicts' log words (a stray value reads unknown)");
    }

    void TestConnectionLostOutcome()
    {
        using O = ConnectionLostRestartOutcome;
        // DecideConnectionLostRestartOutcome(live, state, turnEndedSinceRestart, ranSinceRestart, realReplySinceRestart, sinceRestartMs)
        CHECK(DecideConnectionLostRestartOutcome(false, SessionState::Running, true, true, true, 0) == O::Gone, "outcome: a closed session is gone, whatever its state");
        // 2026-11-25: only a real reply heals; a turn that runs is only Continuing.
        CHECK(DecideConnectionLostRestartOutcome(true, SessionState::Running, false, true, false, 4000) == O::Continuing,
              "outcome: the turn runs again but no reply came back yet - continuing (its request may still meet Overloaded)");
        CHECK(DecideConnectionLostRestartOutcome(true, SessionState::Running, false, true, false, 3 * kConnectionLostRestartConfirmMs) == O::Continuing,
              "outcome: ...for as long as it runs (Claude Code may retry in place for minutes): no confirm window while it runs");
        CHECK(DecideConnectionLostRestartOutcome(true, SessionState::NeedsApproval, false, true, false, 9000) == O::Continuing, "outcome: the continuation asks for a permission - continuing too");
        CHECK(DecideConnectionLostRestartOutcome(true, SessionState::Running, false, true, true, 4000) == O::Healed, "outcome: a real reply came back - healed (this one wakes the rest)");
        CHECK(DecideConnectionLostRestartOutcome(true, SessionState::Error, false, true, true, 4000) == O::Healed,
              "outcome: a reply came back and then a NEW error - the restart healed; the new error is an episode of its own");
        CHECK(DecideConnectionLostRestartOutcome(true, SessionState::Error, false, false, false, 5000) == O::Waiting,
              "outcome: Error again during the held start (the error stays the leaf until the take-back line is written) is not a failure");
        CHECK(DecideConnectionLostRestartOutcome(true, SessionState::Error, false, true, false, 5000) == O::NotHealed,
              "outcome: the continuation ran, got no reply and the session is in Error again (Overloaded once more) - not healed, at once");
        CHECK(DecideConnectionLostRestartOutcome(true, SessionState::Idle, false, false, false, kConnectionLostRestartConfirmMs - 1) == O::Waiting, "outcome: still waiting a millisecond before the confirm window ends");
        CHECK(DecideConnectionLostRestartOutcome(true, SessionState::Idle, false, false, false, kConnectionLostRestartConfirmMs) == O::NotHealed, "outcome: the confirm window passed without the turn going on - not healed");
        CHECK(DecideConnectionLostRestartOutcome(true, SessionState::Error, false, false, false, kConnectionLostRestartConfirmMs) == O::NotHealed, "outcome: still in Error after the window - not healed");
        CHECK(DecideConnectionLostRestartOutcome(true, SessionState::WaitingForInput, false, false, false, 3 * kConnectionLostRestartConfirmMs) == O::NotHealed,
              "outcome: the error taken back but nothing continued (a settings file turned the switch off) - not healed");
        CHECK(DecideConnectionLostRestartOutcome(true, SessionState::Done, false, false, false, -5) == O::Waiting, "outcome: a negative clock reads as no time passed");
        CHECK(DecideConnectionLostRestartOutcome(true, SessionState::WaitingForInput, false, true, false, 30000) == O::Ended,
              "outcome: it ran and came to rest out of Error with no reply (the user's Esc) - ended: no failure, no heal, no wake");
        // A turn the new claude ENDED after the restart (a real Stop / a terminal reply line).
        CHECK(DecideConnectionLostRestartOutcome(true, SessionState::WaitingForInput, true, false, false, 3000) == O::Healed,
              "outcome: a continuation answered so fast that no scan saw it run still counts as healed (the e2e mock's case, flows/06 INT-01)");
        CHECK(DecideConnectionLostRestartOutcome(true, SessionState::Idle, true, false, false, 3000) == O::Healed, "outcome: ...in Idle too");
        CHECK(DecideConnectionLostRestartOutcome(true, SessionState::Error, true, false, false, 3000) == O::NotHealed,
              "outcome: a turn that ended with the session in Error again - the continuation failed, not healed (and decided at once, not after the window)");
        CHECK(DecideConnectionLostRestartOutcome(true, SessionState::Running, true, true, false, 3000) == O::Continuing, "outcome: running again outranks an older turn end");
    }

    void TestConnectionLostRunnerGiveBack()
    {
        AutorunnerState a;
        a.mode = AutorunnerMode::Off;
        a.stopOnErrorPausedMode = AutorunnerMode::Full;
        a.stopOnErrorPausedEpisodeMs = 1000;
        CHECK(ShouldGiveRunnerBackAfterRestart(a, 1000), "give-back: the mode the stop-on-error pause took goes back once that episode is healed");
        CHECK(!ShouldGiveRunnerBackAfterRestart(a, 2000), "give-back: a pause of another Error episode is not given back");
        {
            auto b = a;
            b.mode = AutorunnerMode::Full;
            CHECK(!ShouldGiveRunnerBackAfterRestart(b, 1000), "give-back: a runner that runs already is left as it is");
        }
        {
            auto b = a;
            b.stopOnErrorPausedMode = AutorunnerMode::Off;
            CHECK(!ShouldGiveRunnerBackAfterRestart(b, 1000), "give-back: a pause that took nothing gives nothing back");
        }
        {
            auto b = a;
            b.stopOnErrorPausedEpisodeMs = 0;
            CHECK(!ShouldGiveRunnerBackAfterRestart(b, 0), "give-back: an unstamped pause never matches, not even an episode of 0");
        }
        {
            auto b = a;
            ClearInterruptHold(b);
            CHECK(!ShouldGiveRunnerBackAfterRestart(b, 1000) && b.stopOnErrorPausedMode == AutorunnerMode::Off && b.stopOnErrorPausedEpisodeMs == 0 && b.mode == AutorunnerMode::Off,
                  "give-back: every mode decision (ClearInterruptHold) forgets the pause and leaves the mode alone");
        }
        // 2026-11-25: a series heals on a LATER episode than the one whose error paused the runner (this morning's bd8f5806 healed on
        // its second restart): any episode of the healed series counts.
        CHECK(ShouldGiveRunnerBackAfterSeries(a, 1000, 5000), "give-back: the pause of the series' first error comes back when a later episode of it heals");
        CHECK(ShouldGiveRunnerBackAfterSeries(a, 900, 1000) && !ShouldGiveRunnerBackAfterSeries(a, 1100, 5000) && !ShouldGiveRunnerBackAfterSeries(a, 500, 900),
              "give-back: ...only a pause inside the series (from its first error to the healed episode)");
        CHECK(ShouldGiveRunnerBackAfterSeries(a, 0, 1000) && !ShouldGiveRunnerBackAfterSeries(a, 0, 5000), "give-back: an unknown series start is the original rule (the healed episode itself)");
        {
            auto b = a;
            b.mode = AutorunnerMode::Full;
            CHECK(!ShouldGiveRunnerBackAfterSeries(b, 1000, 5000), "give-back: in a series too, a runner that runs already is left as it is");
        }
    }

    void TestConnectionLostLedger()
    {
        constexpr int64_t kMin = 60 * 1000;
        ConnectionLostRestartLedger ledger;
        auto e = ledger.Look(L"s1");
        CHECK(e.lastErrorUuid.empty() && e.lastRestartUnixMs == 0 && e.seriesRestarts == 0, "ledger: a session never restarted has no history");
        // This morning's bd8f5806, replayed in minutes: Overloaded at 10 s, the first restart, Overloaded again 36 s after it.
        auto s = ledger.NoteRestart(L"s1", L"e1", 10000, 1 * kMin);
        CHECK(s.restarts == 1 && s.startUnixMs == 10000, "ledger: the first restart starts a series at its error");
        e = ledger.Look(L"s1");
        CHECK(e.lastErrorUuid == L"e1" && e.lastRestartUnixMs == 1 * kMin && e.seriesRestarts == 1 && e.seriesStartUnixMs == 10000, "ledger: a restart is remembered with its row and its series");
        CHECK(ledger.Look(L"s2").seriesRestarts == 0 && ledger.Look(L"s2").lastErrorUuid.empty(), "ledger: sessions are counted apart");
        s = ledger.NoteRestart(L"s1", L"e2", 1 * kMin + 36000, 3 * kMin);
        CHECK(s.restarts == 2 && s.startUnixMs == 10000, "ledger: an error 36 s after the restart continues the series (its second restart, the same 6 hours)");
        CHECK(AutoRestartSeriesFor(ledger.Look(L"s1"), 3 * kMin + 40000).restarts == 2, "ledger: the next episode's step is the series' count (the third step: 2 minutes)");
        // An error long after the restart (the session worked for half an hour): a new series.
        s = ledger.NoteRestart(L"s1", L"e3", 40 * kMin, 41 * kMin);
        CHECK(s.restarts == 1 && s.startUnixMs == 40 * kMin, "ledger: an error 37 minutes after the last restart starts a new series at the first step");
        // The user's Stop forgets the series.
        ledger.EndSeries(L"s1");
        CHECK(ledger.Look(L"s1").lastRestartUnixMs == 0 && ledger.Look(L"s1").lastErrorUuid.empty(), "ledger: the user's Stop forgets the series and its row");
        CHECK(&SharedConnectionLostRestartLedger() == &SharedConnectionLostRestartLedger(), "ledger: one shared ledger per process");
        // A heal wakes the rest (the user's pick): once per restart, never for a reply older than it.
        {
            ConnectionLostRestartLedger t;
            CHECK(!t.NoteHeal(L"a", 5 * kMin) && t.FleetHealUnixMs() == 0, "heal: a session never restarted heals nothing (its replies are its own business)");
            t.NoteRestart(L"a", L"ea", 0, 1 * kMin);
            CHECK(!t.NoteHeal(L"a", 1 * kMin) && !t.NoteHeal(L"a", 30000), "heal: a reply from before (or at) the restart is not a heal");
            CHECK(t.NoteHeal(L"a", 1 * kMin + 40000) && t.FleetHealUnixMs() == 1 * kMin + 40000, "heal: a reply after the restart is the fleet's heal");
            CHECK(!t.NoteHeal(L"a", 2 * kMin), "heal: ...noted once per restart (the next reply wakes nobody again)");
            t.NoteRestart(L"a", L"ea2", 3 * kMin, 4 * kMin);
            CHECK(t.NoteHeal(L"a", 5 * kMin) && t.FleetHealUnixMs() == 5 * kMin, "heal: a later restart's heal is noted again, and moves the fleet's heal");
            CHECK(!t.NoteHeal(L"b", 9 * kMin) && t.FleetHealUnixMs() == 5 * kMin, "heal: another session's own reply never counts");
            // The wake queue: 10 s apart in the order the sessions claim; idempotent per heal.
            const int64_t heal = t.FleetHealUnixMs();
            const int64_t w1 = t.ClaimWakeSlot(L"w1", heal, 6 * kMin);
            const int64_t w2 = t.ClaimWakeSlot(L"w2", heal, 6 * kMin);
            const int64_t w3 = t.ClaimWakeSlot(L"w3", heal, 6 * kMin + 1000);
            CHECK(w1 == 6 * kMin && w2 == w1 + kAutoRestartWakeGapMs && w3 == w2 + kAutoRestartWakeGapMs, "wake: the woken sessions restart one by one, 10 s apart");
            CHECK(t.ClaimWakeSlot(L"w2", heal, 6 * kMin + 5000) == w2, "wake: a session asking again (the next tick) keeps its slot");
            CHECK(t.ClaimWakeSlot(L"w4", heal, 20 * kMin) == 20 * kMin, "wake: a slot is never in the past (a session that claims late restarts at once)");
            t.NoteRestart(L"w2", L"ew2", 2 * kMin, w2);
            CHECK(t.ClaimWakeSlot(L"w2", heal, 21 * kMin) == 21 * kMin, "wake: the restart spends the slot (a later claim takes a new one, never the spent one)");
            CHECK(t.ClaimWakeSlot(L"w3", heal, 21 * kMin) == w3, "wake: ...while a session that has not restarted yet keeps its own");
            CHECK(t.ClaimWakeSlot(L"w1", heal + 1, 21 * kMin) == 21 * kMin + kAutoRestartWakeGapMs, "wake: a newer heal gives a new slot, after the ones handed out");
        }
    }

    // 2026-11-25: at most one Error toast per error type per 5 minutes (the user's "only one toast of the same error type can be
    // created in 5m (others are no-op if was within recent 5m)").
    void TestErrorToastThrottle()
    {
        CHECK(ErrorToastTypeKey(L"API Error: Overloaded", 529) == L"http 529" && ErrorToastTypeKey(L"API Error: 529 Overloaded. This is a server-side issue", 0) == L"http 529",
              "toast type: the row's status, else the one the text names (bd8f5806's and 3c9c2455's errors are one type)");
        CHECK(ErrorToastTypeKey(L"Prompt is too long \x00B7 the request is ~123456 tokens", 0) == ErrorToastTypeKey(L"Prompt is too long \x00B7 the request is ~98765 tokens", 0),
              "toast type: digits fold, so the same error with another count is one type");
        CHECK(ErrorToastTypeKey(L"  API Error: Connection lost mid-response. The response above may be incomplete.\nmore", 0) ==
                  L"api error: connection lost mid-response. the response above may be incomplete.",
              "toast type: the first line, trimmed, lowered");
        CHECK(ErrorToastTypeKey(L"", 0) == L"error" && ErrorToastTypeKey(std::wstring(300, L'x'), 0).size() == 120, "toast type: an empty text is \"error\"; a long one is cut at 120");
        CHECK(ErrorToastTypeKey(L"Connection error.", 0) != ErrorToastTypeKey(L"Request timed out", 0), "toast type: different words are different types");
        constexpr int64_t kMin = 60 * 1000;
        ErrorToastThrottle t;
        CHECK(t.Allow(L"http 529", 10 * kMin), "throttle: the first toast of a type shows");
        CHECK(!t.Allow(L"http 529", 10 * kMin + 1000) && !t.Allow(L"http 529", 15 * kMin - 1), "throttle: another of the same type within 5 minutes is a no-op");
        CHECK(t.Allow(L"http 500", 11 * kMin), "throttle: another type is its own");
        CHECK(t.Allow(L"http 529", 15 * kMin) && t.LastShownMs(L"http 529") == 15 * kMin, "throttle: 5 minutes after the last shown, the type shows again");
        CHECK(!t.Allow(L"http 529", 14 * kMin), "throttle: a time before the last toast (a clock that went back) is a no-op");
        CHECK(t.LastShownMs(L"never") == 0, "throttle: an unseen type has no last toast");
        for (int i = 0; i < 70; ++i)
        {
            (void)t.Allow(L"type " + std::to_wstring(i), 20 * kMin + i);
        }
        CHECK(t.Allow(L"type 3", 25 * kMin + 10) && !t.Allow(L"type 69", 25 * kMin), "throttle: a full map forgets only the types whose window passed");
        CHECK(&SharedErrorToastThrottle() == &SharedErrorToastThrottle(), "throttle: one shared throttle per process");
    }

    // 2026-11-25: the words the badge, the Telegram card and the toast show.
    void TestAutoRestartWords()
    {
        CHECK(AutoRestartErrorLabel(L"API Error: Overloaded", 529) == L"Overloaded (529)", "label: this morning's error, with its status");
        CHECK(AutoRestartErrorLabel(L"API Error: 529 Overloaded. This is a server-side issue, usually temporary.", 529) == L"529 Overloaded",
              "label: the first sentence; a status the words name is not repeated");
        CHECK(AutoRestartErrorLabel(L"API Error: Connection lost mid-response. The response above may be incomplete.", 0) == L"Connection lost mid-response",
              "label: a cut-off response, without its tail");
        CHECK(AutoRestartErrorLabel(L"API Error: Server is temporarily limiting requests (not your usage limit) \x00B7 Rate limited", 429) ==
                  L"Server is temporarily limiting requests (not yo\x2026 (429)",
              "label: cut at \" · \", at most 48 characters with an ellipsis, then the status");
        CHECK(AutoRestartErrorLabel(L"Request timed out.", 0) == L"Request timed out" && AutoRestartErrorLabel(L"", 0) == L"an API error" &&
                  AutoRestartErrorLabel(L"api error:   ", 0) == L"an API error",
              "label: a final period dropped; an empty error reads \"an API error\"");
        CHECK(AutoRestartCountdownWords(266000) == L"4:26" && AutoRestartCountdownWords(5000) == L"0:05" && AutoRestartCountdownWords(400) == L"0:01" &&
                  AutoRestartCountdownWords(0) == L"0:00" && AutoRestartCountdownWords(-5) == L"0:00" && AutoRestartCountdownWords(3723000) == L"1:02:03",
              "countdown: m:ss, rounded up, h:mm:ss past an hour");
        CHECK(AutoRestartBadgeLine(1000 + 266000, 1000, 2, L"Overloaded (529)") == L"\x27F3 restarts by itself in 4:26 \x00B7 try 2 \x00B7 Overloaded (529)",
              "badge: the countdown, the try and the error");
        CHECK(AutoRestartBadgeLine(1000, 1000, 0, L"") == L"\x27F3 restarting now \x00B7 try 1", "badge: once the time has come, \"restarting now\"; try 0 reads 1");
        CHECK(AutoRestartHoldLine(L"you are typing in its input box", 3, L"Overloaded (529)") ==
                  L"\x23F8 restart waits: you are typing in its input box \x00B7 try 3 \x00B7 Overloaded (529)",
              "badge: a held restart says why");
        CHECK(AutoRestartGiveUpToastText(26, L"Overloaded (529)") == L"Stopped restarting by itself after 26 tries: Overloaded (529). It waits for you." &&
                  AutoRestartGiveUpToastText(1, L"x") == L"Stopped restarting by itself after 1 try: x. It waits for you." &&
                  AutoRestartGiveUpToastText(0, L"") == L"Could not restart by itself: an API error. It waits for you.",
              "toast: the give-up line, its count, singular, and the never-restarted case");
        // 2026-11-26: the badge's tooltip per kind — the 2026-11-25 words for a cut-off response or a temporary failure (unchanged), the
        // login watch for a failed sign-in.
        CHECK(AutoRestartBadgeTip(AutoRestartErrorKind::Transient, L"Overloaded (529)") ==
                  L"The automatic restart: this session stopped on an API error that a restart heals (\"Overloaded (529)\"), so Agentmaster restarts it by itself, uninterrupted \x2014 "
                  L"the turn goes on. It tries after 30 s, 1, 2, 4, 8, then every 10 minutes, for 6 hours after the first error; one toast tells you if it gives up. "
                  L"An unsent draft in its box is typed back after the restart.",
              "badge tip: a temporary failure's tooltip is the 2026-11-25 text, word for word");
        const std::wstring signInTip = AutoRestartBadgeTip(AutoRestartErrorKind::SignIn, L"Not logged in");
        CHECK(signInTip.find(L"failed sign-in (\"Not logged in\")") != std::wstring::npos && signInTip.find(L"/login in any tab") != std::wstring::npos &&
                  signInTip.find(L"never its contents") != std::wstring::npos && signInTip.find(L"30 s, 1, 2, 4, 8, 16, then 30 minutes apart at least, for 6 hours") != std::wstring::npos &&
                  signInTip.find(L"typed back") != std::wstring::npos,
              "badge tip: a failed sign-in's tooltip says it restarts once the login changes, never reads the file, its pace and the draft");
        CHECK(AutoRestartErrorLabel(L"Not logged in \x00B7 Please run /login", 0) == L"Not logged in", "label: a failed sign-in reads by its first words");
        CHECK(AutoRestartHoldLine(kSignInHoldReason, 2, L"Not logged in").rfind(L"\x23F8 restart waits: for a sign-in \x2014 run /login in any tab", 0) == 0,
              "badge: the wait for a sign-in leads with what to do (a row cut at its width still says it)");
    }
}

void TestConnectionLostRestart()
{
    TestConnectionLostText();
    TestAutoRestartClassifier();
    TestConnectionLostRegistryGate();
    TestSignInLoginWatch();
    TestSignInRegistryGate();
    TestConnectionLostTranscriptGate();
    TestConnectionLostOutcome();
    TestConnectionLostRunnerGiveBack();
    TestConnectionLostLedger();
    TestErrorToastThrottle();
    TestAutoRestartWords();
}
