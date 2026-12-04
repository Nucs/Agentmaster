// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster M5 — UI_THREAD.md §20i / §20j item 6 (the incremental summary analysis), IncrementalTranscriptAnalysis on real
// files in a scratch folder. The rule every check holds it to: an Update's answer is AnalyzeSessionTranscriptClassic over the
// bytes it consumed (ConsumedBytes) — or over the whole file when it fell back to the classic pass (an unterminated last line
// that already parses):
//   1. growth, one line at a time, over a conversation with tool uses (Read / Write answered later / Edit / TodoWrite), a
//      compaction, a mid-turn queued_command, a recap: every update equal, and most of them incremental;
//   2. a double-ESC rewind: the update that sees it starts over (a whole pass), and the abandoned prompt leaves the list;
//   3. the hold-back: a leaf marker written before its message stops the update before the marker; the message's arrival
//      feeds both incrementally;
//   4. the unterminated last line: a half-written one is not consumed; a complete one without its newline falls back to the
//      classic pass; its newline then feeds it incrementally;
//   5. a replaced file, a shrunk one and one rewritten under the fed end: each starts over;
//   6. a changed question-tool list starts over (the list restored after);
//   7. the cache path (AnalyzeSessionTranscript) over a growing file;
//   8. when this machine has Claude Code transcripts (never in a VM): a few real ones grown in steps.

#include "m5_tests.h"

#include <windows.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "../ClaudeSpawn.h" // ClaudeProjectsDir (check 8: this machine's transcripts)
#include "../ProcessInspect.h"
#include "../QuestionTools.h"

namespace
{
    using Agentmaster::SessionSummary;

    /// <summary>Appends bytes to a file (created when missing).</summary>
    /// <param name="path">The file.</param>
    /// <param name="bytes">The bytes.</param>
    void AppendRaw(const std::wstring& path, const std::string& bytes)
    {
        const HANDLE h = ::CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS,
                                       FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE)
        {
            return;
        }
        DWORD written = 0;
        ::WriteFile(h, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr);
        ::CloseHandle(h);
    }

    /// <summary>Replaces a file's content in place (the same file: truncated, then written).</summary>
    /// <param name="path">The file.</param>
    /// <param name="bytes">The new content.</param>
    void RewriteInPlace(const std::wstring& path, const std::string& bytes)
    {
        const HANDLE h = ::CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, TRUNCATE_EXISTING,
                                       FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE)
        {
            return;
        }
        DWORD written = 0;
        ::WriteFile(h, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr);
        ::CloseHandle(h);
    }

    /// <summary>Reads a whole file's bytes (shared for writing, as the analysis reads).</summary>
    /// <param name="path">The file.</param>
    /// <returns>The bytes; empty when it cannot be read.</returns>
    std::string ReadRaw(const std::wstring& path)
    {
        std::ifstream in{ std::filesystem::path{ path }, std::ios::binary };
        return std::string{ std::istreambuf_iterator<char>{ in }, std::istreambuf_iterator<char>{} };
    }

    /// <summary>Appends one labelled field to a canonical dump (length-prefixed, so two fields can never merge).</summary>
    void Field(std::wstring& out, const wchar_t* tag, const std::wstring& value)
    {
        out += tag;
        out += L'=';
        out += std::to_wstring(value.size());
        out += L':';
        out += value;
        out += L'\n';
    }

    /// <summary>Appends a labelled list to a canonical dump.</summary>
    void Fields(std::wstring& out, const wchar_t* tag, const std::vector<std::wstring>& values)
    {
        Field(out, tag, std::to_wstring(values.size()));
        for (const auto& v : values)
        {
            Field(out, tag, v);
        }
    }

    /// <summary>Every field of a summary as one text, for exact comparison.</summary>
    /// <param name="a">The summary.</param>
    /// <returns>Its canonical text.</returns>
    std::wstring Canon(const SessionSummary& a)
    {
        std::wstring s;
        Field(s, L"found", a.found ? L"1" : L"0");
        Fields(s, L"userMsgs", a.userMsgs);
        Fields(s, L"userMsgUuids", a.userMsgUuids);
        Fields(s, L"filesRead", a.filesRead);
        Fields(s, L"filesCreated", a.filesCreated);
        Fields(s, L"filesEdited", a.filesEdited);
        Fields(s, L"skillsLoaded", a.skillsLoaded);
        Field(s, L"branch", a.branch);
        Field(s, L"awaySummary", a.awaySummary);
        Field(s, L"firstTs", a.firstTs);
        Field(s, L"lastTs", a.lastTs);
        Field(s, L"lastUserTs", a.lastUserTs);
        Field(s, L"tasks", std::to_wstring(a.tasksCompleted) + L"/" + std::to_wstring(a.tasksPending));
        Field(s, L"plan", std::wstring{ a.hasExitPlanMode ? L"E" : L"-" } + (a.hasPlanContent ? L"C" : L"-"));
        Field(s, L"parent", a.parentSessionId);
        Field(s, L"planFile", a.planFilePath);
        Fields(s, L"planFilesRead", a.planFilesRead);
        Field(s, L"compacted", a.compacted ? L"1" : L"0");
        Field(s, L"segs", std::to_wstring(a.previousSegments.size()));
        for (const auto& seg : a.previousSegments)
        {
            Field(s, L"seg.label", seg.label);
            Field(s, L"seg.compactions", std::to_wstring(seg.compactions.size()));
            for (const auto& c : seg.compactions)
            {
                Field(s, L"seg.c", c.label + L"|" + c.uuid);
            }
            Fields(s, L"seg.userMsgs", seg.userMsgs);
            Fields(s, L"seg.uuids", seg.uuids);
        }
        return s;
    }

    /// <summary>
    /// What an Update must answer: the classic analysis of the bytes it consumed — or of the whole file when it fell back to
    /// the classic pass (TailFallbacks moved). A file with bytes but no complete line fed answers `found` with nothing else.
    /// </summary>
    /// <param name="path">The transcript.</param>
    /// <param name="consumed">ConsumedBytes() after the Update.</param>
    /// <param name="fellBack">Whether the Update fell back to the classic pass.</param>
    /// <param name="scratch">A scratch file for the consumed prefix.</param>
    /// <returns>The expected summary.</returns>
    SessionSummary Expected(const std::wstring& path, uint64_t consumed, bool fellBack, const std::wstring& scratch)
    {
        if (fellBack)
        {
            return Agentmaster::AnalyzeSessionTranscriptClassic(path, 0);
        }
        const std::string all = ReadRaw(path);
        std::error_code ec;
        std::filesystem::remove(std::filesystem::path{ scratch }, ec);
        AppendRaw(scratch, all.substr(0, static_cast<size_t>(consumed)));
        SessionSummary want = Agentmaster::AnalyzeSessionTranscriptClassic(scratch, 0);
        if (consumed == 0)
        {
            want.found = !all.empty(); // the file has bytes; no complete line was fed yet
        }
        std::filesystem::remove(std::filesystem::path{ scratch }, ec);
        return want;
    }

    /// <summary>One Update, checked against the rule; returns whether it matched.</summary>
    bool UpdateMatches(Agentmaster::IncrementalTranscriptAnalysis& inc, const std::wstring& path, const std::wstring& scratch)
    {
        const uint64_t fallbacksBefore = inc.TailFallbacks();
        const SessionSummary got = inc.Update(path);
        const SessionSummary want = Expected(path, inc.ConsumedBytes(), inc.TailFallbacks() != fallbacksBefore, scratch);
        return Canon(got) == Canon(want);
    }

    /// <summary>A transcript line: compact JSON and its newline.</summary>
    std::string L(const char* json)
    {
        return std::string{ json } + "\n";
    }

    // The conversation of check 1: prompts, a Read, a Write answered two lines later, a TodoWrite, a compaction, a message
    // typed mid-turn, an Edit, a recap — and the leaf markers Claude Code writes after each prompt.
    const char* const kConversation[] = {
        R"j({"type":"user","userType":"external","uuid":"u1","parentUuid":null,"timestamp":"2026-01-01T10:00:00.000Z","gitBranch":"main","message":{"role":"user","content":"first prompt"}})j",
        R"j({"type":"last-prompt","leafUuid":"u1"})j",
        R"j({"type":"assistant","uuid":"a1","parentUuid":"u1","timestamp":"2026-01-01T10:00:01.000Z","message":{"role":"assistant","content":[{"type":"tool_use","id":"t1","name":"Read","input":{"file_path":"C:\\proj\\alpha.txt"}}]}})j",
        R"j({"type":"user","userType":"external","uuid":"r1","parentUuid":"a1","timestamp":"2026-01-01T10:00:02.000Z","message":{"role":"user","content":[{"type":"tool_result","tool_use_id":"t1","content":"alpha"}]}})j",
        R"j({"type":"assistant","uuid":"a2","parentUuid":"r1","timestamp":"2026-01-01T10:00:03.000Z","message":{"role":"assistant","content":[{"type":"tool_use","id":"t2","name":"Write","input":{"file_path":"C:\\proj\\beta.txt","content":"b"}}]}})j",
        R"j({"type":"assistant","uuid":"a3","parentUuid":"a2","timestamp":"2026-01-01T10:00:04.000Z","message":{"role":"assistant","content":[{"type":"tool_use","id":"t3","name":"TodoWrite","input":{"todos":[{"content":"x","status":"completed"},{"content":"y","status":"pending"}]}}]}})j",
        R"j({"type":"user","userType":"external","uuid":"r2","parentUuid":"a3","timestamp":"2026-01-01T10:00:05.000Z","message":{"role":"user","content":[{"type":"tool_result","tool_use_id":"t2","content":"File created successfully at: C:\\proj\\beta.txt"}]}})j",
        R"j({"type":"system","subtype":"compact_boundary","uuid":"c1","parentUuid":null,"logicalParentUuid":"r2","timestamp":"2026-01-01T10:00:06.000Z","compactMetadata":{"trigger":"manual","preTokens":5000,"postTokens":500}})j",
        R"j({"type":"user","userType":"external","uuid":"u2","parentUuid":"c1","timestamp":"2026-01-01T10:00:07.000Z","message":{"role":"user","content":"second prompt"}})j",
        R"j({"type":"last-prompt","leafUuid":"u2"})j",
        R"j({"type":"attachment","uuid":"q1","parentUuid":"u2","timestamp":"2026-01-01T10:00:08.000Z","attachment":{"type":"queued_command","commandMode":"prompt","prompt":"typed while it ran","origin":{"kind":"human"}}})j",
        R"j({"type":"assistant","uuid":"a4","parentUuid":"q1","timestamp":"2026-01-01T10:00:09.000Z","message":{"role":"assistant","content":[{"type":"tool_use","id":"t4","name":"Edit","input":{"file_path":"C:\\proj\\alpha.txt","old_string":"a","new_string":"b"}}]}})j",
        R"j({"type":"user","userType":"external","uuid":"r4","parentUuid":"a4","timestamp":"2026-01-01T10:00:10.000Z","message":{"role":"user","content":[{"type":"tool_result","tool_use_id":"t4","content":"The file has been updated successfully"}]}})j",
        R"j({"type":"system","subtype":"away_summary","content":"we did things (disable recaps in /config)","timestamp":"2026-01-01T10:00:11.000Z"})j",
    };
}

void TestIncrementalSummaryAnalysis()
{
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path root = fs::temp_directory_path(ec) / (L"agentmaster-m5-incsummary-" + std::to_wstring(::GetCurrentProcessId()));
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::wstring scratch = (root / L"prefix.jsonl").wstring();

    // 1. Growth, one line at a time.
    {
        const std::wstring path = (root / L"grow.jsonl").wstring();
        Agentmaster::IncrementalTranscriptAnalysis inc;
        bool allMatch = true;
        for (const char* line : kConversation)
        {
            AppendRaw(path, L(line));
            allMatch = UpdateMatches(inc, path, scratch) && allMatch;
        }
        CHECK(allMatch, "incremental summary: growth line by line — every update equals the classic analysis of what it consumed");
        // The first update holds the first prompt without its leaf marker (keep every line); the marker's arrival changes
        // that verdict, so the second update starts over once — by design. Every later update is incremental.
        CHECK(inc.WholePasses() == 2 && inc.IncrementalPasses() == std::size(kConversation) - 2,
              "incremental summary: growth — two whole passes (the first, and the first leaf marker's start-over), every later update incremental");
        const SessionSummary s = inc.Update(path);
        CHECK(s.compacted && s.previousSegments.size() == 1 && s.previousSegments[0].userMsgs.size() == 1 &&
                  s.previousSegments[0].userMsgs[0] == L"first prompt",
              "incremental summary: the compaction splits the first prompt into a previous segment");
        CHECK(s.userMsgs.size() == 2 && s.userMsgs[0] == L"second prompt" && s.userMsgs[1] == L"typed while it ran",
              "incremental summary: the current segment holds the second prompt and the message typed mid-turn");
        CHECK(s.filesCreated.size() == 1 && s.filesCreated[0] == L"beta.txt" && s.filesEdited.size() == 1 && s.filesEdited[0] == L"alpha.txt" &&
                  s.filesRead.empty(),
              "incremental summary: the Write answered later counts as created, the Read-then-Edited file as edited only");
        CHECK(s.tasksCompleted == 1 && s.tasksPending == 1 && s.awaySummary == L"we did things" && s.branch == L"main",
              "incremental summary: the tasks, the recap and the branch");
    }

    // 2. A double-ESC rewind.
    {
        const std::wstring path = (root / L"rewind.jsonl").wstring();
        Agentmaster::IncrementalTranscriptAnalysis inc;
        AppendRaw(path, L(R"j({"type":"user","userType":"external","uuid":"u1","parentUuid":null,"timestamp":"2026-01-02T10:00:00.000Z","message":{"role":"user","content":"one"}})j") +
                            L(R"j({"type":"last-prompt","leafUuid":"u1"})j") +
                            L(R"j({"type":"assistant","uuid":"a1","parentUuid":"u1","timestamp":"2026-01-02T10:00:01.000Z","message":{"role":"assistant","content":[{"type":"text","text":"reply one"}]}})j"));
        bool allMatch = UpdateMatches(inc, path, scratch);
        AppendRaw(path, L(R"j({"type":"user","userType":"external","uuid":"u2","parentUuid":"a1","timestamp":"2026-01-02T10:00:02.000Z","message":{"role":"user","content":"two"}})j") +
                            L(R"j({"type":"last-prompt","leafUuid":"u2"})j") +
                            L(R"j({"type":"assistant","uuid":"a2","parentUuid":"u2","timestamp":"2026-01-02T10:00:03.000Z","message":{"role":"assistant","content":[{"type":"text","text":"reply two"}]}})j"));
        allMatch = UpdateMatches(inc, path, scratch) && allMatch;
        const uint64_t wholeBefore = inc.WholePasses();
        // The user rewinds to before "two" and asks "three" instead: "two" and its reply leave the live branch.
        AppendRaw(path, L(R"j({"type":"last-prompt","leafUuid":"a1"})j") +
                            L(R"j({"type":"user","userType":"external","uuid":"u3","parentUuid":"a1","timestamp":"2026-01-02T10:00:04.000Z","message":{"role":"user","content":"three"}})j") +
                            L(R"j({"type":"last-prompt","leafUuid":"u3"})j"));
        allMatch = UpdateMatches(inc, path, scratch) && allMatch;
        CHECK(allMatch, "incremental summary: a rewind — every update equals the classic analysis");
        CHECK(inc.WholePasses() == wholeBefore + 1, "incremental summary: the update that sees the rewind starts over (one whole pass)");
        const SessionSummary s = inc.Update(path);
        CHECK(s.userMsgs.size() == 2 && s.userMsgs[0] == L"one" && s.userMsgs[1] == L"three", "incremental summary: the abandoned prompt is gone after the rewind");
    }

    // 3. The hold-back: a leaf marker written before its message.
    {
        const std::wstring path = (root / L"holdback.jsonl").wstring();
        Agentmaster::IncrementalTranscriptAnalysis inc;
        AppendRaw(path, L(R"j({"type":"user","userType":"external","uuid":"u1","parentUuid":null,"timestamp":"2026-01-03T10:00:00.000Z","message":{"role":"user","content":"one"}})j") +
                            L(R"j({"type":"last-prompt","leafUuid":"u1"})j") +
                            L(R"j({"type":"assistant","uuid":"a1","parentUuid":"u1","timestamp":"2026-01-03T10:00:01.000Z","message":{"role":"assistant","content":[{"type":"text","text":"ok"}]}})j"));
        bool allMatch = UpdateMatches(inc, path, scratch);
        const uint64_t before = ReadRaw(path).size();
        AppendRaw(path, L(R"j({"type":"last-prompt","leafUuid":"u2"})j") +
                            L(R"j({"type":"attachment","uuid":"x1","parentUuid":"a1","timestamp":"2026-01-03T10:00:02.000Z","attachment":{"type":"skill_listing"}})j"));
        const uint64_t heldBefore = inc.HeldBackUpdates();
        allMatch = UpdateMatches(inc, path, scratch) && allMatch;
        CHECK(inc.HeldBackUpdates() == heldBefore + 1 && inc.ConsumedBytes() == before,
              "incremental summary: a marker naming a message not written yet holds the update back to the line before it");
        const uint64_t wholeBefore = inc.WholePasses();
        AppendRaw(path, L(R"j({"type":"user","userType":"external","uuid":"u2","parentUuid":"x1","timestamp":"2026-01-03T10:00:03.000Z","message":{"role":"user","content":"two"}})j"));
        allMatch = UpdateMatches(inc, path, scratch) && allMatch;
        CHECK(inc.ConsumedBytes() == ReadRaw(path).size() && inc.WholePasses() == wholeBefore,
              "incremental summary: the message's arrival feeds the marker and the message incrementally (no start-over)");
        CHECK(allMatch, "incremental summary: the hold-back — every update equals the classic analysis of what it consumed");
    }

    // 4. The unterminated last line.
    {
        const std::wstring path = (root / L"tail.jsonl").wstring();
        Agentmaster::IncrementalTranscriptAnalysis inc;
        AppendRaw(path, L(R"j({"type":"user","userType":"external","uuid":"u1","parentUuid":null,"timestamp":"2026-01-04T10:00:00.000Z","message":{"role":"user","content":"one"}})j"));
        bool allMatch = UpdateMatches(inc, path, scratch);
        const uint64_t lineEnd = ReadRaw(path).size();
        const std::string next = R"j({"type":"user","userType":"external","uuid":"u2","parentUuid":"u1","timestamp":"2026-01-04T10:00:01.000Z","message":{"role":"user","content":"two"}})j";
        AppendRaw(path, next.substr(0, 40)); // a write in progress
        const uint64_t fallbacks = inc.TailFallbacks();
        allMatch = UpdateMatches(inc, path, scratch) && allMatch;
        CHECK(inc.ConsumedBytes() == lineEnd && inc.TailFallbacks() == fallbacks, "incremental summary: a half-written last line is not consumed");
        AppendRaw(path, next.substr(40)); // complete, still without its newline
        allMatch = UpdateMatches(inc, path, scratch) && allMatch;
        CHECK(inc.TailFallbacks() == fallbacks + 1, "incremental summary: a complete last line without its newline is answered by the classic pass");
        CHECK(inc.Update(path).userMsgs.size() == 2, "incremental summary: ... which counts it, as the classic pass always did");
        AppendRaw(path, "\n");
        allMatch = UpdateMatches(inc, path, scratch) && allMatch;
        CHECK(inc.ConsumedBytes() == ReadRaw(path).size(), "incremental summary: its newline feeds it");
        CHECK(allMatch, "incremental summary: the unterminated last line — every update equals the classic analysis");
    }

    // 5. A replaced file, a shrunk one, one rewritten under the fed end.
    {
        const std::wstring path = (root / L"replace.jsonl").wstring();
        Agentmaster::IncrementalTranscriptAnalysis inc;
        std::string first;
        for (int i = 0; i < 30; ++i)
        {
            first += "{\"type\":\"user\",\"userType\":\"external\",\"uuid\":\"p" + std::to_string(i) + "\",\"parentUuid\":" +
                     (i ? "\"p" + std::to_string(i - 1) + "\"" : std::string{ "null" }) + ",\"timestamp\":\"2026-01-05T10:00:00.000Z\",\"message\":{\"role\":\"user\",\"content\":\"prompt " +
                     std::to_string(i) + "\"}}\n";
        }
        AppendRaw(path, first);
        bool allMatch = UpdateMatches(inc, path, scratch);
        uint64_t whole = inc.WholePasses();
        fs::remove(fs::path{ path }, ec);
        AppendRaw(path, L(R"j({"type":"user","userType":"external","uuid":"z1","parentUuid":null,"timestamp":"2026-01-05T11:00:00.000Z","message":{"role":"user","content":"another file"}})j"));
        allMatch = UpdateMatches(inc, path, scratch) && allMatch;
        CHECK(inc.WholePasses() == whole + 1, "incremental summary: a replaced file (another file at the path) starts over");
        whole = inc.WholePasses();
        AppendRaw(path, first); // grows past the old end
        allMatch = UpdateMatches(inc, path, scratch) && allMatch;
        RewriteInPlace(path, first.substr(0, first.size() / 3) + "\n"); // the same file, shorter
        allMatch = UpdateMatches(inc, path, scratch) && allMatch;
        CHECK(inc.WholePasses() >= whole + 1, "incremental summary: a shrunk file starts over");
        whole = inc.WholePasses();
        std::string changed = first;
        changed.replace(changed.find("prompt 5"), 8, "prompt X"); // the same length, a byte inside the fed bytes changed...
        RewriteInPlace(path, changed + first); // ...and the file grew past the old end
        allMatch = UpdateMatches(inc, path, scratch) && allMatch;
        CHECK(allMatch, "incremental summary: replaced / shrunk / rewritten files — every update equals the classic analysis");
    }

    // 6. A changed question-tool list starts over (its verdicts on earlier lines would differ); the list is restored after.
    {
        const auto saved = Agentmaster::InstalledQuestionToolPatterns();
        const std::wstring path = (root / L"tools.jsonl").wstring();
        Agentmaster::IncrementalTranscriptAnalysis inc;
        AppendRaw(path, L(R"j({"type":"user","userType":"external","uuid":"u1","parentUuid":null,"timestamp":"2026-01-06T10:00:00.000Z","message":{"role":"user","content":"one"}})j"));
        bool allMatch = UpdateMatches(inc, path, scratch);
        const uint64_t whole = inc.WholePasses();
        Agentmaster::SetQuestionToolPatterns({ L"mcp__probe__Ask" });
        AppendRaw(path, L(R"j({"type":"assistant","uuid":"a1","parentUuid":"u1","timestamp":"2026-01-06T10:00:01.000Z","message":{"role":"assistant","content":[{"type":"tool_use","id":"k1","name":"mcp__probe__Ask","input":{}}]}})j") +
                            L(R"j({"type":"user","userType":"external","uuid":"r1","parentUuid":"a1","timestamp":"2026-01-06T10:00:09.000Z","message":{"role":"user","content":[{"type":"tool_result","tool_use_id":"k1","content":"the answer"}]}})j"));
        allMatch = UpdateMatches(inc, path, scratch) && allMatch;
        CHECK(inc.WholePasses() == whole + 1, "incremental summary: a changed question-tool list starts over");
        CHECK(inc.Update(path).lastUserTs == L"2026-01-06T10:00:09.000Z", "incremental summary: the answer to a listed question tool advances the last user message");
        Agentmaster::SetQuestionToolPatterns(saved ? *saved : Agentmaster::ParseQuestionToolPatterns(Agentmaster::kDefaultQuestionTools));
        CHECK(allMatch, "incremental summary: a changed question-tool list — every update equals the classic analysis");
    }

    // 7. The cache path (AnalyzeSessionTranscript) over a growing file: it keeps the analysis between calls.
    {
        const std::wstring path = (root / L"cache.jsonl").wstring();
        bool allMatch = true;
        for (size_t i = 0; i < std::size(kConversation); ++i)
        {
            AppendRaw(path, L(kConversation[i]));
            if (i % 3 == 2 || i + 1 == std::size(kConversation))
            {
                // Every line ends with its newline and no marker waits for its message here, so the whole file is consumed.
                allMatch = Canon(Agentmaster::AnalyzeSessionTranscript(path, 0)) == Canon(Agentmaster::AnalyzeSessionTranscriptClassic(path, 0)) && allMatch;
            }
        }
        CHECK(allMatch, "incremental summary: AnalyzeSessionTranscript over a growing file equals the classic analysis at every call");
    }

    // 8. A few real transcripts of this machine (skipped where there are none, e.g. a VM): grown in steps.
    {
        std::vector<std::pair<fs::file_time_type, fs::path>> found;
        const fs::path projects = fs::path{ Agentmaster::ClaudeProjectsDir() };
        if (!projects.empty() && fs::is_directory(projects, ec))
        {
            for (const auto& dir : fs::directory_iterator(projects, ec))
            {
                if (!dir.is_directory(ec))
                {
                    continue;
                }
                for (const auto& f : fs::directory_iterator(dir.path(), ec))
                {
                    const auto size = f.is_regular_file(ec) ? f.file_size(ec) : 0;
                    if (f.path().extension() == L".jsonl" && size >= (64u << 10) && size <= (3u << 20))
                    {
                        found.emplace_back(f.last_write_time(ec), f.path());
                    }
                }
            }
        }
        std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        if (found.size() > 3)
        {
            found.resize(3);
        }
        bool allMatch = true;
        for (const auto& [when, source] : found)
        {
            (void)when;
            const std::string all = ReadRaw(source.wstring());
            const std::wstring path = (root / L"real.jsonl").wstring();
            fs::remove(fs::path{ path }, ec);
            Agentmaster::IncrementalTranscriptAnalysis inc;
            size_t written = 0;
            for (int step = 1; step <= 6; ++step)
            {
                size_t cut = all.size() * static_cast<size_t>(step) / 6;
                const size_t nl = all.rfind('\n', cut ? cut - 1 : 0);
                cut = (step == 6 || nl == std::string::npos) ? all.size() : nl + 1;
                if (cut > written)
                {
                    AppendRaw(path, all.substr(written, cut - written));
                    written = cut;
                }
                allMatch = UpdateMatches(inc, path, scratch) && allMatch;
            }
        }
        if (found.empty())
        {
            std::wprintf(L"  [skip] incremental summary: no Claude Code transcripts on this machine (a VM)\n");
        }
        else
        {
            CHECK(allMatch, "incremental summary: real transcripts grown in six steps — every update equals the classic analysis of what it consumed");
        }
    }

    fs::remove_all(root, ec);
}
