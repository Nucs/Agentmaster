// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the BACKGROUND-WORK WAKE's readers (BackgroundWorkWake.h; HOOKS.md "Background work a restart stopped — the
// wake"): the transcript reading that decides whether a resumed session gets the wake, the context's words, the link
// command, and the file reads. No UI, no registry: TerminalPage.AgentBgWake.cpp owns the watch and the send.

#include "BackgroundWorkWake.h"

#include "ClaudeSpawn.h" // LogSwallowedException (Rule #18)
#include "TranscriptStore.h" // IsNoiseUserPrompt, ParseTranscriptTimestamp

#include <windows.h>

#include <algorithm>
#include <climits> // INT_MAX (MultiByteToWideChar takes an int length)
#include <iterator> // std::size (the widest read window)
#include <optional>
#include <unordered_map>
#include <unordered_set>

namespace Agentmaster
{
    namespace
    {
        // UTF-8 -> UTF-16 for one transcript line. A line past INT_MAX bytes (never seen: Claude Code caps a line far below)
        // reads as empty and is skipped like an unparsable one. Throws std::bad_alloc only.
        std::wstring Utf8ToWide(std::string_view s)
        {
            if (s.empty() || s.size() > static_cast<size_t>(INT_MAX))
            {
                return {};
            }
            const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
            if (n <= 0)
            {
                return {};
            }
            std::wstring w(static_cast<size_t>(n), L'\0');
            ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
            return w;
        }

        // Whether a raw line is one the reading never needs, told by its first bytes so its (often megabytes of) JSON is never
        // parsed: Claude Code 2.1.3xx writes these bookkeeping lines with their type first, and the conversation lines start
        // with their parentUuid. A line of an unknown shape is parsed (the top-level type then decides): only the known heavy
        // ones are skipped, so a future key order costs time, never a wrong verdict.
        bool IsSkippableLine(std::string_view line) noexcept
        {
            static constexpr std::string_view kSkipped[] = {
                R"({"type":"api-request)", // api-request-blob / -shape / api-request: the request's copy, often MBs
                R"({"type":"file-history-snapshot")", // the edit history's snapshot
                R"({"type":"cost-state")",
                R"({"type":"last-prompt")",
                R"({"type":"tools-used")",
            };
            for (const auto prefix : kSkipped)
            {
                if (line.substr(0, prefix.size()) == prefix)
                {
                    return true;
                }
            }
            return false;
        }

        // The text of a message's content: a plain string, or its text blocks joined.
        std::wstring ContentText(const json::Value* content)
        {
            if (!content)
            {
                return {};
            }
            if (content->type == json::Value::Type::Str)
            {
                return content->str;
            }
            std::wstring text;
            if (content->type == json::Value::Type::Arr)
            {
                for (const auto& blk : content->arr)
                {
                    if (blk.type == json::Value::Type::Obj && blk.StrAt(L"type") == L"text")
                    {
                        if (!text.empty())
                        {
                            text += L"\n";
                        }
                        text += blk.StrAt(L"text");
                    }
                }
            }
            return text;
        }

        // Whether a content array carries a picture or a document (a prompt with no words is still a prompt).
        bool ContentHasMedia(const json::Value* content)
        {
            if (!content || content->type != json::Value::Type::Arr)
            {
                return false;
            }
            for (const auto& blk : content->arr)
            {
                if (blk.type == json::Value::Type::Obj)
                {
                    const std::wstring t = blk.StrAt(L"type");
                    if (t == L"image" || t == L"document")
                    {
                        return true;
                    }
                }
            }
            return false;
        }

        // The first content block's tool_use_id when the content is a tool result list ("" otherwise).
        std::wstring ToolResultUseId(const json::Value* content)
        {
            if (!content || content->type != json::Value::Type::Arr || content->arr.empty())
            {
                return {};
            }
            const auto& first = content->arr.front();
            if (first.type != json::Value::Type::Obj || first.StrAt(L"type") != L"tool_result")
            {
                return {};
            }
            return first.StrAt(L"tool_use_id");
        }

        // The text of a tool_result list's first block (a string, or its text blocks joined).
        std::wstring ToolResultText(const json::Value* content)
        {
            if (!content || content->type != json::Value::Type::Arr || content->arr.empty() || content->arr.front().type != json::Value::Type::Obj)
            {
                return {};
            }
            return ContentText(content->arr.front().Find(L"content"));
        }

        // The first line of `s`, trimmed, at most kBackgroundWakeFieldCap characters (an ellipsis marks a cut).
        std::wstring FirstLineCapped(std::wstring_view s)
        {
            size_t b = 0;
            while (b < s.size() && (s[b] == L' ' || s[b] == L'\t' || s[b] == L'\r' || s[b] == L'\n'))
            {
                ++b;
            }
            size_t e = s.find(L'\n', b);
            if (e == std::wstring_view::npos)
            {
                e = s.size();
            }
            while (e > b && (s[e - 1] == L' ' || s[e - 1] == L'\t' || s[e - 1] == L'\r'))
            {
                --e;
            }
            std::wstring out{ s.substr(b, e - b) };
            if (out.size() > kBackgroundWakeFieldCap)
            {
                out.resize(kBackgroundWakeFieldCap - 1);
                out += L"\x2026";
            }
            return out;
        }

        // The value between `<tag>` and `</tag>` at or after `from` in `text`; npos-safe. `at` receives the position after the
        // close tag (npos when none).
        std::wstring_view TagValue(std::wstring_view text, std::wstring_view tag, size_t from, size_t& at)
        {
            at = std::wstring_view::npos;
            const std::wstring open = L"<" + std::wstring{ tag } + L">";
            const std::wstring close = L"</" + std::wstring{ tag } + L">";
            const size_t b = text.find(open, from);
            if (b == std::wstring_view::npos)
            {
                return {};
            }
            const size_t vb = b + open.size();
            const size_t e = text.find(close, vb);
            if (e == std::wstring_view::npos)
            {
                return {};
            }
            at = e + close.size();
            return text.substr(vb, e - vb);
        }

        // "Output is being written to: <path>. …" in a background Bash call's result -> the path ("" when absent). The path
        // ends at the first ". " (the sentence's end) or the line's end; a trailing period is dropped.
        std::wstring OutputFileFromResultText(std::wstring_view text)
        {
            static constexpr std::wstring_view kLead = L"Output is being written to: ";
            const size_t b = text.find(kLead);
            if (b == std::wstring_view::npos)
            {
                return {};
            }
            const size_t vb = b + kLead.size();
            size_t e = text.find(L". ", vb);
            const size_t nl = text.find(L'\n', vb);
            if (e == std::wstring_view::npos || (nl != std::wstring_view::npos && nl < e))
            {
                e = nl == std::wstring_view::npos ? text.size() : nl;
            }
            std::wstring path{ text.substr(vb, e - vb) };
            while (!path.empty() && (path.back() == L'.' || path.back() == L' ' || path.back() == L'\r'))
            {
                path.pop_back();
            }
            return path;
        }

        // The description Claude Code's stopped-at-exit notice names: `Background command "<desc>" was stopped` -> <desc>.
        std::wstring DescriptionFromKilledSummary(std::wstring_view summary)
        {
            const size_t b = summary.find(L'"');
            const size_t e = b == std::wstring_view::npos ? std::wstring_view::npos : summary.rfind(L'"');
            if (b == std::wstring_view::npos || e == std::wstring_view::npos || e <= b + 1)
            {
                return {};
            }
            return FirstLineCapped(summary.substr(b + 1, e - b - 1));
        }

        // One launched piece of background work seen in the last turn.
        struct Launch
        {
            std::wstring taskId;
            std::wstring toolUseId;
            std::wstring outputFile;
            StoppedWorkKind kind{ StoppedWorkKind::Unknown };
            size_t order{ 0 }; // its tool result's line index (launch order)
        };

        // One tool call of the last turn (the assistant's tool_use block).
        struct Call
        {
            std::wstring name;
            std::wstring description;
            std::wstring command;
            size_t order{ 0 };
        };

        // How the last conversation line before the notice left the last turn.
        enum class TurnEnd : uint8_t
        {
            Unknown, // no conversation line seen yet (walking back)
            Ended, // an assistant reply that ends the turn
            Interrupted, // the user's Esc
            Unfinished, // a call or result in flight, a shutdown cut, an API error, an unanswered prompt
        };

        // Whether a parsed user line is a REAL prompt — a turn's start: not a tool result, not meta (Claude Code's own
        // continuation prompt is meta), not the compact summary, not a task notification (the model's own background work
        // waking it continues the same work), not a command echo, an interrupt marker or an injected reminder
        // (IsNoiseUserPrompt), and it carries words or a picture. A plugin's prompt (a previous wake) is one.
        bool IsRealPrompt(const json::Value& o)
        {
            if (o.BoolAt(L"isMeta") || o.BoolAt(L"isCompactSummary") || o.BoolAt(L"isSidechain"))
            {
                return false;
            }
            if (const auto* tur = o.Find(L"toolUseResult"); tur && tur->type != json::Value::Type::Null)
            {
                return false;
            }
            const auto* msg = o.Find(L"message");
            const json::Value* content = (msg && msg->type == json::Value::Type::Obj) ? msg->Find(L"content") : nullptr;
            if (!ToolResultUseId(content).empty())
            {
                return false;
            }
            if (const auto* origin = o.Find(L"origin"); origin && origin->type == json::Value::Type::Obj && origin->StrAt(L"kind") == L"task-notification")
            {
                return false;
            }
            const std::wstring text = ContentText(content);
            if (text.find_first_not_of(L" \t\r\n") == std::wstring::npos)
            {
                return ContentHasMedia(content);
            }
            return !IsNoiseUserPrompt(text);
        }

        // Whether a user line is a task notification (its origin, or its text: older lines carry no origin).
        bool IsTaskNotificationLine(const json::Value& o, const std::wstring& text)
        {
            if (const auto* origin = o.Find(L"origin"); origin && origin->type == json::Value::Type::Obj && origin->StrAt(L"kind") == L"task-notification")
            {
                return true;
            }
            const size_t lead = text.find_first_not_of(L" \t\r\n");
            return lead != std::wstring::npos && text.compare(lead, 19, L"<task-notification>") == 0;
        }

        // Stamps the verdict and its reason on `plan` (its other fields left as they are) and hands the plan out by value: the
        // one way PlanBackgroundWake ends, so every exit carries a reason for the [bg-wake] line.
        //   plan    — the plan being built (moved from).
        //   verdict — the verdict.
        //   reason  — one clause for the log.
        // Returns the finished plan. Never throws (moves only).
        BackgroundWakePlan Finish(BackgroundWakePlan& plan, BackgroundWakeVerdict verdict, std::wstring reason) noexcept
        {
            plan.verdict = verdict;
            plan.reason = std::move(reason);
            return std::move(plan);
        }

        // The read of a tail window: the bytes, the file's size, whether the window is the whole file.
        bool ReadTail(const std::wstring& path, uint64_t window, std::string& out, uint64_t& fileSize, bool& wholeFile)
        {
            // Full sharing: the session's claude appends to the file while it is read.
            const HANDLE h = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h == INVALID_HANDLE_VALUE)
            {
                return false;
            }
            LARGE_INTEGER sz{};
            if (!::GetFileSizeEx(h, &sz))
            {
                ::CloseHandle(h);
                return false;
            }
            fileSize = static_cast<uint64_t>(sz.QuadPart);
            const uint64_t start = fileSize > window ? fileSize - window : 0;
            wholeFile = start == 0;
            LARGE_INTEGER li{};
            li.QuadPart = static_cast<LONGLONG>(start);
            if (!::SetFilePointerEx(h, li, nullptr, FILE_BEGIN))
            {
                ::CloseHandle(h);
                return false;
            }
            try
            {
                out.assign(static_cast<size_t>(fileSize - start), '\0');
            }
            catch (...)
            {
                // The handle must not leak on an allocation failure; the caller's catch logs it (Rule #18).
                ::CloseHandle(h);
                throw;
            }
            size_t got = 0;
            while (got < out.size())
            {
                DWORD n = 0;
                const DWORD chunk = static_cast<DWORD>(std::min<uint64_t>(out.size() - got, 1u << 20));
                if (!::ReadFile(h, out.data() + got, chunk, &n, nullptr) || n == 0)
                {
                    break;
                }
                got += n;
            }
            ::CloseHandle(h);
            // A short read means the file shrank under us (never by Claude Code): plan on what was read.
            out.resize(got);
            return true;
        }
    }

    // See BackgroundWorkWake.h.
    bool ReadStoppedWorkNotice(std::wstring_view notificationText, std::vector<std::wstring>& taskIds)
    {
        taskIds.clear();
        if (notificationText.find(L"<task-notification>") == std::wstring_view::npos)
        {
            return false;
        }
        size_t at = 0;
        const std::wstring_view summary = TagValue(notificationText, L"summary", 0, at);
        if (summary.find(kStoppedWorkNoticePhrase) == std::wstring_view::npos)
        {
            return false; // a completion, a kill at exit, an agent "was restarted after …", a Monitor event
        }
        size_t from = 0;
        for (;;)
        {
            size_t next = 0;
            const std::wstring_view id = TagValue(notificationText, L"task-id", from, next);
            if (next == std::wstring_view::npos)
            {
                break;
            }
            from = next;
            if (!id.empty() && id.substr(0, kOrphanSummaryMarkerPrefix.size()) != kOrphanSummaryMarkerPrefix)
            {
                taskIds.emplace_back(id);
            }
        }
        return true;
    }

    // See BackgroundWorkWake.h.
    BackgroundWakePlan PlanBackgroundWake(std::string_view tailUtf8, bool windowIsWholeFile, int64_t startedAtUnixMs) noexcept
    {
        BackgroundWakePlan plan;
        try
        {
            // ---- the lines (byte views; a first line cut by the window is not a line) -------------------------------------------
            std::vector<std::string_view> lines;
            {
                size_t pos = 0;
                if (!windowIsWholeFile)
                {
                    const size_t nl = tailUtf8.find('\n');
                    pos = nl == std::string_view::npos ? tailUtf8.size() : nl + 1;
                }
                while (pos < tailUtf8.size())
                {
                    size_t nl = tailUtf8.find('\n', pos);
                    if (nl == std::string_view::npos)
                    {
                        nl = tailUtf8.size(); // an unterminated last line: parsed if whole, skipped by Parse if torn
                    }
                    std::string_view line = tailUtf8.substr(pos, nl - pos);
                    if (!line.empty() && line.back() == '\r')
                    {
                        line.remove_suffix(1);
                    }
                    lines.push_back(line);
                    pos = nl + 1;
                }
            }
            const auto parse = [&](size_t i) -> std::optional<json::Value> {
                if (IsSkippableLine(lines[i]))
                {
                    return std::nullopt;
                }
                auto v = json::Parse(Utf8ToWide(lines[i]));
                if (!v || v->type != json::Value::Type::Obj)
                {
                    return std::nullopt;
                }
                return v;
            };
            static constexpr std::string_view kQueueOpPrefix = R"({"type":"queue-operation")";

            // ---- 1. the new claude's notices: N = the first one at or after the start (less the slack) ------------------------
            const int64_t bound = startedAtUnixMs - kBackgroundWakeNoticeSlackMs;
            size_t noticeAt = lines.size();
            std::unordered_set<std::wstring> seenIds;
            std::unordered_map<std::wstring, std::wstring> noticeToolUse; // a one-task notice's id -> its <tool-use-id>
            for (size_t i = 0; i < lines.size(); ++i)
            {
                // Cheap gate first: a notice is a queue-operation line, which Claude Code writes type-first.
                if (lines[i].substr(0, kQueueOpPrefix.size()) != kQueueOpPrefix || lines[i].find("previous session ended") == std::string_view::npos)
                {
                    continue;
                }
                const auto o = parse(i);
                if (!o || o->StrAt(L"operation") != L"enqueue")
                {
                    continue;
                }
                const int64_t ts = ParseTranscriptTimestamp(o->StrAt(L"timestamp"));
                if (ts == 0 || ts < bound)
                {
                    continue; // an earlier start's notice: the user's to answer, never this watch's
                }
                const std::wstring content = o->StrAt(L"content");
                std::vector<std::wstring> ids;
                if (!ReadStoppedWorkNotice(content, ids))
                {
                    continue;
                }
                if (noticeAt == lines.size())
                {
                    noticeAt = i;
                    plan.noticeUnixMs = ts;
                }
                size_t at = 0;
                const std::wstring toolUseId{ TagValue(content, L"tool-use-id", 0, at) };
                for (auto& id : ids)
                {
                    if (ids.size() == 1 && !toolUseId.empty())
                    {
                        noticeToolUse[id] = toolUseId;
                    }
                    if (seenIds.insert(id).second)
                    {
                        plan.noticeTaskIds.push_back(std::move(id));
                    }
                }
            }
            if (noticeAt == lines.size())
            {
                return Finish(plan, BackgroundWakeVerdict::WaitForNotice, L"no stopped-work notice from the new claude yet");
            }

            // ---- 2. after the notice: did anything go on? --------------------------------------------------------------------
            for (size_t i = noticeAt + 1; i < lines.size(); ++i)
            {
                const auto o = parse(i);
                if (!o || o->BoolAt(L"isSidechain"))
                {
                    continue;
                }
                const std::wstring type = o->StrAt(L"type");
                if (type == L"assistant")
                {
                    return Finish(plan, BackgroundWakeVerdict::TurnRan, L"a turn ran after the notice (the model has read it)");
                }
                if (type == L"queue-operation" && o->StrAt(L"operation") == L"remove" && o->StrAt(L"content").find(kStoppedWorkNoticePhrase) != std::wstring::npos)
                {
                    return Finish(plan, BackgroundWakeVerdict::TurnRan, L"a running turn absorbed the notice");
                }
                if (type == L"attachment")
                {
                    const auto* att = o->Find(L"attachment");
                    if (att && att->type == json::Value::Type::Obj && att->StrAt(L"type") == L"queued_command" &&
                        att->StrAt(L"prompt").find(kStoppedWorkNoticePhrase) != std::wstring::npos)
                    {
                        return Finish(plan, BackgroundWakeVerdict::TurnRan, L"the notice was attached to a turn");
                    }
                    continue;
                }
                if (type == L"user" && IsRealPrompt(*o))
                {
                    return Finish(plan, BackgroundWakeVerdict::UserTookOver, L"a prompt came after the notice (it carries the notice to the model)");
                }
            }

            // ---- 3 + 4 + 5. before the notice: how the last turn ended, where it began, what it launched ----------------------
            TurnEnd end = TurnEnd::Unknown;
            std::wstring endWhy;
            bool foundBoundary = false;
            std::vector<Launch> launches;
            std::unordered_map<std::wstring, Call> calls; // tool_use id -> the call
            std::unordered_map<std::wstring, std::wstring> killedOutput; // task id -> <output-file> of the stopped claude's own notice
            std::unordered_map<std::wstring, std::wstring> killedDescription; // task id -> its description from that notice
            for (size_t k = noticeAt; k-- > 0;)
            {
                const std::string_view raw = lines[k];
                if (raw.substr(0, kQueueOpPrefix.size()) == kQueueOpPrefix)
                {
                    // The stopped claude's own exit notices ("Background command "…" was stopped", status killed): only their
                    // output file and description are kept — they are never delivered (the process ends), so they are no
                    // completion record (Claude Code's resume still reports the task stopped).
                    if (raw.find("<status>killed</status>") == std::string_view::npos)
                    {
                        continue;
                    }
                    const auto o = parse(k);
                    if (!o || o->StrAt(L"operation") != L"enqueue")
                    {
                        continue;
                    }
                    const std::wstring content = o->StrAt(L"content");
                    size_t at = 0;
                    const std::wstring id{ TagValue(content, L"task-id", 0, at) };
                    if (!id.empty())
                    {
                        const std::wstring_view out = TagValue(content, L"output-file", 0, at);
                        if (!out.empty())
                        {
                            killedOutput.emplace(id, std::wstring{ out });
                        }
                        const std::wstring desc = DescriptionFromKilledSummary(TagValue(content, L"summary", 0, at));
                        if (!desc.empty())
                        {
                            killedDescription.emplace(id, desc);
                        }
                    }
                    continue;
                }
                const auto o = parse(k);
                if (!o || o->BoolAt(L"isSidechain"))
                {
                    continue;
                }
                const std::wstring type = o->StrAt(L"type");
                const auto* msg = o->Find(L"message");
                const json::Value* content = (msg && msg->type == json::Value::Type::Obj) ? msg->Find(L"content") : nullptr;
                if (type == L"assistant")
                {
                    // Claude Code's writes reach the file out of their time order now and then (12-01's d200c5ad: an enqueue
                    // stamped 0.7 s before the line written above it), so a turn the NEW claude ran can sit above its own
                    // notice. Its stamp gives it away: nothing of the stopped claude is later than the new claude's notice,
                    // which it writes while it loads the conversation, before any request.
                    if (ParseTranscriptTimestamp(o->StrAt(L"timestamp")) > plan.noticeUnixMs)
                    {
                        return Finish(plan, BackgroundWakeVerdict::TurnRan, L"a turn of the new claude ran (written above its notice)");
                    }
                    bool hasToolUse = false;
                    bool hasText = false;
                    if (content && content->type == json::Value::Type::Arr)
                    {
                        for (const auto& blk : content->arr)
                        {
                            if (blk.type != json::Value::Type::Obj)
                            {
                                continue;
                            }
                            const std::wstring bt = blk.StrAt(L"type");
                            if (bt == L"tool_use")
                            {
                                hasToolUse = true;
                                Call c;
                                c.name = blk.StrAt(L"name");
                                c.order = k;
                                if (const auto* input = blk.Find(L"input"); input && input->type == json::Value::Type::Obj)
                                {
                                    c.description = FirstLineCapped(input->StrAt(L"description"));
                                    c.command = FirstLineCapped(input->StrAt(L"command"));
                                }
                                calls.emplace(blk.StrAt(L"id"), std::move(c));
                            }
                            else if (bt == L"text")
                            {
                                hasText = true;
                            }
                        }
                    }
                    if (end == TurnEnd::Unknown)
                    {
                        if (o->BoolAt(L"isApiErrorMessage"))
                        {
                            end = TurnEnd::Unfinished;
                            endWhy = L"the last turn died on an API error (the automatic restart and the take-back own it)";
                        }
                        else if (hasToolUse)
                        {
                            end = TurnEnd::Unfinished;
                            endWhy = L"the last turn was cut with a tool call in flight";
                        }
                        else if (hasText)
                        {
                            end = TurnEnd::Ended;
                        }
                        else
                        {
                            end = TurnEnd::Unfinished;
                            endWhy = L"the last turn was cut mid-reply";
                        }
                    }
                    continue;
                }
                if (type != L"user")
                {
                    continue; // system, attachment, progress, bookkeeping: they neither start nor end a turn
                }
                const std::wstring resultUseId = ToolResultUseId(content);
                const auto* tur = o->Find(L"toolUseResult");
                if (!resultUseId.empty() || (tur && tur->type != json::Value::Type::Null))
                {
                    if (end == TurnEnd::Unknown)
                    {
                        end = TurnEnd::Unfinished;
                        endWhy = o->BoolAt(L"interruptedByShutdown") ? L"the last turn was cut by a shutdown" : L"the last turn was cut after a tool result";
                    }
                    if (tur && tur->type == json::Value::Type::Obj)
                    {
                        Launch l;
                        l.toolUseId = resultUseId;
                        l.order = k;
                        if (const std::wstring bg = tur->StrAt(L"backgroundTaskId"); !bg.empty())
                        {
                            l.taskId = bg;
                            l.kind = StoppedWorkKind::Shell;
                            l.outputFile = OutputFileFromResultText(ToolResultText(content));
                        }
                        else if (const std::wstring agent = tur->StrAt(L"agentId"); !agent.empty() && (tur->BoolAt(L"isAsync") || tur->StrAt(L"status") == L"async_launched"))
                        {
                            l.taskId = agent;
                            l.kind = StoppedWorkKind::Agent;
                            l.outputFile = tur->StrAt(L"outputFile");
                        }
                        else if (const std::wstring task = tur->StrAt(L"taskId"); !task.empty())
                        {
                            l.taskId = task;
                            l.kind = StoppedWorkKind::Other; // Monitor or another task tool: its call's name decides below
                            l.outputFile = tur->StrAt(L"outputFile");
                        }
                        if (!l.taskId.empty())
                        {
                            launches.push_back(std::move(l));
                        }
                    }
                    continue;
                }
                const std::wstring text = ContentText(content);
                if (IsTaskNotificationLine(*o, text) || o->BoolAt(L"isMeta") || o->BoolAt(L"isCompactSummary"))
                {
                    continue; // the model's own work waking it, Claude Code's own continuation, the compact summary
                }
                if (text.find(L"[Request interrupted by user") != std::wstring::npos)
                {
                    if (end == TurnEnd::Unknown)
                    {
                        end = TurnEnd::Interrupted;
                        endWhy = L"you interrupted the last turn (Esc): what it started stays stopped";
                    }
                    continue;
                }
                if (IsRealPrompt(*o))
                {
                    if (ParseTranscriptTimestamp(o->StrAt(L"timestamp")) > plan.noticeUnixMs)
                    {
                        // A prompt to the new claude written above its notice (the out-of-order write above): it carries the
                        // notice to the model.
                        return Finish(plan, BackgroundWakeVerdict::UserTookOver, L"a prompt came after the restart (written above the notice)");
                    }
                    if (end == TurnEnd::Unknown)
                    {
                        end = TurnEnd::Unfinished;
                        endWhy = L"the last prompt was never answered (Claude Code's own continuation sends it again)";
                    }
                    foundBoundary = true;
                    break; // the last turn's first prompt: everything launched before it is older work
                }
            }

            if (end == TurnEnd::Interrupted)
            {
                return Finish(plan, BackgroundWakeVerdict::LastTurnInterrupted, std::move(endWhy));
            }
            if (end == TurnEnd::Unfinished)
            {
                return Finish(plan, BackgroundWakeVerdict::LastTurnUnfinished, std::move(endWhy));
            }
            if (!foundBoundary && !windowIsWholeFile)
            {
                plan.needsMoreHistory = true;
            }

            // ---- 5. the notices' tasks the last turn launched ----------------------------------------------------------------
            std::unordered_map<std::wstring, const Launch*> launchById;
            std::unordered_map<std::wstring, const Launch*> launchByUse;
            for (const auto& l : launches)
            {
                launchById.emplace(l.taskId, &l); // first seen walking back = the latest launch of that id
                if (!l.toolUseId.empty())
                {
                    launchByUse.emplace(l.toolUseId, &l);
                }
            }
            std::vector<std::pair<size_t, StoppedBackgroundTask>> found;
            for (const auto& id : plan.noticeTaskIds)
            {
                const Launch* l = nullptr;
                if (const auto it = launchById.find(id); it != launchById.end())
                {
                    l = it->second;
                }
                else if (const auto use = noticeToolUse.find(id); use != noticeToolUse.end())
                {
                    if (const auto byUse = launchByUse.find(use->second); byUse != launchByUse.end())
                    {
                        l = byUse->second;
                    }
                }
                if (!l)
                {
                    continue; // launched before the last turn (or before the window): older work
                }
                StoppedBackgroundTask t;
                t.taskId = id;
                t.kind = l->kind;
                t.outputFile = l->outputFile;
                if (const auto call = calls.find(l->toolUseId); call != calls.end())
                {
                    t.tool = call->second.name;
                    t.description = call->second.description;
                    t.command = t.kind == StoppedWorkKind::Agent ? std::wstring{} : call->second.command;
                    if (t.kind == StoppedWorkKind::Other && call->second.name == L"Monitor")
                    {
                        t.kind = StoppedWorkKind::Monitor;
                    }
                }
                if (t.outputFile.empty())
                {
                    if (const auto ko = killedOutput.find(id); ko != killedOutput.end())
                    {
                        t.outputFile = ko->second;
                    }
                }
                if (t.description.empty())
                {
                    if (const auto kd = killedDescription.find(id); kd != killedDescription.end())
                    {
                        t.description = kd->second;
                    }
                }
                found.emplace_back(l->order, std::move(t));
            }
            if (found.empty())
            {
                if (plan.needsMoreHistory)
                {
                    return Finish(plan, BackgroundWakeVerdict::NothingFromLastTurn, L"the last turn's first prompt is not inside the bytes read (a wider read follows)");
                }
                return Finish(plan, BackgroundWakeVerdict::NothingFromLastTurn, L"the stopped work was started before the last turn (its notice is left for your next message)");
            }
            plan.needsMoreHistory = false; // the last turn's own launches are found: a wider read would add only older work
            std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            for (auto& [order, t] : found)
            {
                plan.tasks.push_back(std::move(t));
            }
            return Finish(plan, BackgroundWakeVerdict::Wake, L"the last turn ended waiting for background work the restart stopped");
        }
        catch (...)
        {
            LogSwallowedException(L"PlanBackgroundWake");
            BackgroundWakePlan failed;
            failed.verdict = BackgroundWakeVerdict::NoTranscript;
            failed.reason = L"the transcript could not be read (out of memory)";
            return failed;
        }
    }

    // See BackgroundWorkWake.h.
    std::wstring BackgroundWakeContext(const std::vector<StoppedBackgroundTask>& tasks, std::wstring_view seam)
    {
        std::wstring why;
        if (seam == L"resume")
        {
            // One seam for both: a reopened window's tab (Agentmaster itself restarted: an update, a crash) and a resume from
            // the Sessions page reach the same launch (_LaunchClaudeSession), which cannot tell them apart.
            why = L"it was reopened: Agentmaster itself restarted, or the session was resumed";
        }
        else if (seam == L"deactivate")
        {
            why = L"its tab was deactivated and entered again";
        }
        else
        {
            why = L"its tab was restarted";
        }
        std::wstring s = L"Agentmaster restarted this session's Claude Code (" + why +
                         L") while background work that your last turn started was still running, so that work was stopped before it finished:\n";
        size_t listed = 0;
        for (const auto& t : tasks)
        {
            if (listed == kBackgroundWakeMaxListedTasks)
            {
                break;
            }
            ++listed;
            s += L"- ";
            s += t.kind == StoppedWorkKind::Agent ? std::wstring{ L"background agent" } : (t.tool.empty() ? std::wstring{ StoppedWorkKindWord(t.kind) } : t.tool);
            if (!t.description.empty())
            {
                s += L" \"" + t.description + L"\"";
            }
            else if (!t.command.empty())
            {
                s += L" `" + t.command + L"`";
            }
            s += t.kind == StoppedWorkKind::Agent ? L" (agent " : L" (task ";
            s += t.taskId;
            if (!t.outputFile.empty())
            {
                s += L"; its output so far: " + t.outputFile;
            }
            s += L")\n";
        }
        if (tasks.size() > listed)
        {
            s += L"- and " + std::to_wstring(tasks.size() - listed) + L" more\n";
        }
        s += L"Claude Code's notice that this work \"" + std::wstring{ kStoppedWorkNoticePhrase } +
             L"\" is about it. Your turn ended waiting for it, and nothing would have woken you: check what each one got done "
             L"(its output file, or the agent's own transcript), start again \x2014 in the background, as before \x2014 whatever your "
             L"work still waits on, then carry on with what you were doing. If none of it is needed any more, say so briefly and stop.";
        return s;
    }

    // See BackgroundWorkWake.h.
    json::Value BackgroundWakeLinkCommand(std::wstring_view text, std::wstring_view context)
    {
        auto cmd = json::Value::MkObj();
        cmd.Set(L"kind", json::Value::MkStr(std::wstring{ kBackgroundWakeLinkKind }));
        cmd.Set(L"text", json::Value::MkStr(std::wstring{ text }));
        if (!context.empty())
        {
            auto arr = json::Value::MkArr();
            arr.Push(json::Value::MkStr(std::wstring{ context }));
            cmd.Set(L"context", std::move(arr));
        }
        return cmd;
    }

    // See BackgroundWorkWake.h.
    BackgroundWakeSubmitAnswer ReadBackgroundWakeSubmitResult(const json::Value& result)
    {
        BackgroundWakeSubmitAnswer a;
        if (result.type != json::Value::Type::Obj)
        {
            a.reason = L"bad-result";
            return a;
        }
        a.submitted = result.BoolAt(L"isSubmitted");
        if (!a.submitted)
        {
            a.reason = result.StrAt(L"reason", L"not-submitted");
            a.error = result.StrAt(L"error");
        }
        return a;
    }

    // See BackgroundWorkWake.h.
    const wchar_t* BackgroundWakeVerdictWord(BackgroundWakeVerdict verdict) noexcept
    {
        switch (verdict)
        {
        case BackgroundWakeVerdict::WaitForNotice:
            return L"wait";
        case BackgroundWakeVerdict::Wake:
            return L"wake";
        case BackgroundWakeVerdict::NothingFromLastTurn:
            return L"older work";
        case BackgroundWakeVerdict::TurnRan:
            return L"a turn ran";
        case BackgroundWakeVerdict::UserTookOver:
            return L"a prompt came";
        case BackgroundWakeVerdict::LastTurnInterrupted:
            return L"interrupted";
        case BackgroundWakeVerdict::LastTurnUnfinished:
            return L"unfinished";
        case BackgroundWakeVerdict::NoTranscript:
        default:
            return L"no transcript";
        }
    }

    // See BackgroundWorkWake.h.
    const wchar_t* StoppedWorkKindWord(StoppedWorkKind kind) noexcept
    {
        switch (kind)
        {
        case StoppedWorkKind::Shell:
            return L"Bash";
        case StoppedWorkKind::Monitor:
            return L"Monitor";
        case StoppedWorkKind::Agent:
            return L"agent";
        case StoppedWorkKind::Other:
            return L"background task";
        case StoppedWorkKind::Unknown:
        default:
            return L"background work";
        }
    }

    // See BackgroundWorkWake.h.
    std::wstring DescribeStoppedTasks(const std::vector<StoppedBackgroundTask>& tasks)
    {
        std::wstring s;
        for (const auto& t : tasks)
        {
            if (!s.empty())
            {
                s += L"; ";
            }
            s += t.tool.empty() ? std::wstring{ StoppedWorkKindWord(t.kind) } : t.tool;
            if (!t.description.empty())
            {
                s += L" \"" + t.description + L"\"";
            }
            s += L" (" + t.taskId + L")";
        }
        return s;
    }

    // See BackgroundWorkWake.h.
    int64_t BackgroundWakeTranscriptSize(const std::wstring& transcriptPath) noexcept
    {
        if (transcriptPath.empty())
        {
            return -1;
        }
        WIN32_FILE_ATTRIBUTE_DATA data{};
        if (!::GetFileAttributesExW(transcriptPath.c_str(), GetFileExInfoStandard, &data))
        {
            return -1;
        }
        return (static_cast<int64_t>(data.nFileSizeHigh) << 32) | static_cast<int64_t>(data.nFileSizeLow);
    }

    // See BackgroundWorkWake.h.
    BackgroundWakePlan PlanBackgroundWakeForTranscript(const std::wstring& transcriptPath, int64_t startedAtUnixMs, uint64_t noticeWindowBytes) noexcept
    {
        try
        {
            if (transcriptPath.empty())
            {
                BackgroundWakePlan none;
                none.verdict = BackgroundWakeVerdict::NoTranscript;
                none.reason = L"the session has no transcript";
                return none;
            }
            // The cheap read first: the new claude's notices are at the file's end, and "none yet" is the common answer. The
            // caller widens it by what the file grew since its first read (see the header), clamped to the windows' range.
            constexpr uint64_t kWidest = kBackgroundWakeReadWindowsBytes[std::size(kBackgroundWakeReadWindowsBytes) - 1];
            const uint64_t firstWindow = (std::min)((std::max)(noticeWindowBytes, kBackgroundWakeNoticeWindowBytes), kWidest);
            std::string bytes;
            uint64_t size = 0;
            bool whole = false;
            if (!ReadTail(transcriptPath, firstWindow, bytes, size, whole))
            {
                BackgroundWakePlan none;
                none.verdict = BackgroundWakeVerdict::NoTranscript;
                none.reason = L"the transcript could not be opened";
                return none;
            }
            auto plan = PlanBackgroundWake(bytes, whole, startedAtUnixMs);
            if (!plan.needsMoreHistory || whole)
            {
                // Decided inside the notice window: no notice yet, something went on after it, the last turn's end, or its
                // launches found — none of these changes with older bytes.
                return plan;
            }
            // The notice is there but the last turn began before the window: read it whole (the turn may be long), widening
            // while its first prompt is not in the window. The widest window's answer stands (a still longer turn's oldest
            // launches count as older work).
            for (const uint64_t window : kBackgroundWakeReadWindowsBytes)
            {
                if (window <= firstWindow)
                {
                    continue; // no wider than what was just read
                }
                if (!ReadTail(transcriptPath, window, bytes, size, whole))
                {
                    break; // keep the last plan read
                }
                plan = PlanBackgroundWake(bytes, whole, startedAtUnixMs);
                if (!plan.needsMoreHistory || whole)
                {
                    break;
                }
            }
            return plan;
        }
        catch (...)
        {
            LogSwallowedException(L"PlanBackgroundWakeForTranscript");
            BackgroundWakePlan failed;
            failed.verdict = BackgroundWakeVerdict::NoTranscript;
            failed.reason = L"the transcript could not be read";
            return failed;
        }
    }
}
