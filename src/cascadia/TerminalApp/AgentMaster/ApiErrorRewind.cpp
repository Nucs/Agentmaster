// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the API-ERROR REWIND (HOOKS.md "API-error turns"), the USER-INTERRUPT REWIND and the resume
// classifier (HOOKS.md "Interrupted turns"). See ApiErrorRewind.h for the incidents, Claude Code's resume rule
// these work with, and the timing rule they must keep. Plain C++ + Win32 (no WinRT, no PCH): TerminalAppLib and
// the m5 harness compile this same file.
//
// One parse serves all four (ParseBranch): the transcript's rows, Claude Code's active leaf and the message at
// the end of the active branch, exactly as the API-error planner always computed them. Each planner then walks
// from that message in its own way, and both rewinds build the same marker line and append it the same way.
// Both rewind PLANNERS judge the branch's end past the asides (WalkBranchEndPastAsides: a local command, a `!` line, a
// resume's transcript-only notice — ApiErrorRewind.h's THE ASIDES); the classifier does not, because Claude Code's
// own resume judges such a tail as it stands (it waits at a local command, and answers a `!` line's output) and the
// classifier mirrors it. Both ask the classifier about the row they end at (EndTakeBackAt). The classifier judges the end of
// the conversation Claude Code's LOADER builds (LoadConversation), which is not the chain of parents: the loader puts rows
// back that hang beside it. The BURIED-TURN planner (PlanBuriedImpl) stands on the classifier: where it says that nothing
// would go on, the planner looks under the rows that make it say so (Claude Code's own continuation that never got a reply,
// its placeholder, the asides) for a cut-off turn they hide.

#include "ApiErrorRewind.h"

#include "ClaudeSpawn.h" // ResolveClaudeTranscriptPath, ShortId, LogSwallowedException, NewSessionId (the uuids of the buried turn's notes)
#include "Json.h"
#include "SessionScanner.h" // IsResumePlaceholder: the scanner's one test for Claude Code's "No response requested." line
#include "TranscriptStore.h" // ReadSessionPresence, PresenceRowMatchesProcess

#include <windows.h>

#include <algorithm>
#include <climits> // INT_MAX (the Win32 UTF conversions take int lengths)
#include <unordered_map>
#include <unordered_set>

namespace Agentmaster
{
    namespace
    {
        // Claude Code's own continuation prompt (2.1.291: `Hie`). Its resume path appends it as a META user
        // row before it re-sends an interrupted turn, so a resume that died AGAIN leaves it between the real
        // tool result and the new error. It is Claude Code's text, not the user's: the walk steps over it
        // (otherwise the rewind would land ON it, and Claude Code never continues a turn whose tail is a meta
        // row). The CLAUDE_CODE_RESUME_PROMPT override is not followed (not set on this machine).
        constexpr std::wstring_view kClaudeResumePrompt = L"Continue from where you left off.";
        // The other opening 2.1.355's bundle holds for the same row ("Claude Code restarted in the middle of your last turn.
        // Continue from where you left off. …"). In no transcript yet (2026-12-24); IsContinuationRow reads it all the same,
        // because a wording it does not know would leave a cut-off turn stuck under its own continuation.
        constexpr std::wstring_view kClaudeRestartedPrompt = L"Claude Code restarted in the middle of your last turn.";

        // The byte pattern every API-error row carries (Claude Code writes compact JSON). A window without it
        // cannot end in an API error, which keeps the common case — a restart of a healthy session — at one
        // read and one scan, with no JSON parsing at all.
        constexpr std::string_view kApiErrorNeedle = "\"isApiErrorMessage\":true";

        // Claude Code's two USER-interrupt rows (2.1.291: `VS` and `gu`), written as the text of a user row under
        // the reply an Esc cut off. The second one marks an Esc DURING a tool call (its batch's results above it
        // are the "doesn't want to proceed" rejections Claude Code writes for the cut calls).
        constexpr std::wstring_view kInterruptMarker = L"[Request interrupted by user]";
        constexpr std::wstring_view kInterruptMarkerToolUse = L"[Request interrupted by user for tool use]";
        // The bytes both interrupt rows share (no JSON escaping applies to them). A window without them cannot
        // end in a user interrupt: the interrupt planner's fast exit, like kApiErrorNeedle's.
        constexpr std::string_view kInterruptNeedle = "[Request interrupted by user";

        // The start of the tool-result text Claude Code writes for a tool call the user rejected or an Esc cut
        // ("The user doesn't want to proceed with this tool use. …" and "The user doesn't want to take this action
        // right now. …"). Claude Code's classifier never continues a turn whose tail results are ALL such texts
        // (2.1.291's SMt), so neither a rewind nor a fork prediction may count on it.
        constexpr std::wstring_view kRejectedToolResultPrefix = L"The user doesn't want to";

        // The bytes every assistant row carries, API-error rows included (compact JSON; inside a string the quotes are escaped,
        // so quoted JSON never matches). HoldsAssistantRow looks for them.
        constexpr std::string_view kAssistantRowNeedle = "\"type\":\"assistant\"";

        // Read windows, in order: most tails fit the first. The second is for the lines Claude Code 2.1.35x writes AFTER the
        // last row (an `api-request-blob` per request, up to 280 KB measured: the first window then holds no row at all) and
        // for a big tool result between the error and its user row; the third for a huge one; the last is the whole file,
        // capped so a pathological transcript cannot make one restart read gigabytes (the planner then reports
        // NeedMoreHistory as Skipped).
        constexpr uint64_t kReadWindows[] = { 256ull * 1024, 2ull * 1024 * 1024, 16ull * 1024 * 1024, 256ull * 1024 * 1024 };

        // UTF-8 -> UTF-16. Claude transcripts are UTF-8 JSON lines. Empty on empty input or a conversion
        // failure (invalid sequences are replaced, so a failure means only an absurd length).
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

        // UTF-16 -> UTF-8 for the marker line. A lone surrogate (only possible in the copied lastPrompt
        // display text) becomes U+FFFD, which keeps the line valid JSON.
        std::string WideToUtf8(std::wstring_view s)
        {
            if (s.empty() || s.size() > static_cast<size_t>(INT_MAX))
            {
                return {};
            }
            const int n = ::WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
            if (n <= 0)
            {
                return {};
            }
            std::string out(static_cast<size_t>(n), '\0');
            ::WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n, nullptr, nullptr);
            return out;
        }

        // FILETIME -> Unix ms, truncating exactly like ProcessInspect's FileTimeToUnixMs (whose copy is
        // private to the ProcessInspect TUs). It must match bit for bit: PresenceRowMatchesProcess compares
        // the result with the heartbeat's procStart, decoded by that same truncation, within 1 ms.
        int64_t FileTimeToUnixMsLocal(const FILETIME& ft) noexcept
        {
            ULARGE_INTEGER u;
            u.LowPart = ft.dwLowDateTime;
            u.HighPart = ft.dwHighDateTime;
            constexpr uint64_t kEpochDiff = 116444736000000000ull; // 1601-01-01 -> 1970-01-01 in 100 ns
            if (u.QuadPart < kEpochDiff)
            {
                return 0;
            }
            return static_cast<int64_t>((u.QuadPart - kEpochDiff) / 10000ull);
        }

        // Session ids are lowercase GUIDs everywhere Claude Code writes them, but the registry and the
        // heartbeat are separate producers: compare ASCII case-insensitively so a case difference can never
        // hide a live holder (a missed holder is the one failure here that loses the rewind).
        bool SessionIdEq(std::wstring_view a, std::wstring_view b) noexcept
        {
            if (a.size() != b.size())
            {
                return false;
            }
            for (size_t i = 0; i < a.size(); ++i)
            {
                wchar_t x = a[i], y = b[i];
                if (x >= L'A' && x <= L'Z')
                {
                    x = static_cast<wchar_t>(x - L'A' + L'a');
                }
                if (y >= L'A' && y <= L'Z')
                {
                    y = static_cast<wchar_t>(y - L'A' + L'a');
                }
                if (x != y)
                {
                    return false;
                }
            }
            return true;
        }

        // The text of a message's content: a plain string, or its text blocks concatenated.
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
                        text += blk.StrAt(L"text");
                    }
                }
            }
            return text;
        }

        // The first line of `s`, trimmed, at most `cap` characters (an ellipsis marks a cut). Log text only.
        std::wstring FirstLineCapped(std::wstring_view s, size_t cap)
        {
            size_t b = 0;
            while (b < s.size() && (s[b] == L' ' || s[b] == L'\t' || s[b] == L'\r' || s[b] == L'\n'))
            {
                ++b;
            }
            size_t e = s.find_first_of(L"\r\n", b);
            if (e == std::wstring_view::npos)
            {
                e = s.size();
            }
            std::wstring line{ s.substr(b, e - b) };
            if (line.size() > cap)
            {
                line.resize(cap);
                line += L"\x2026";
            }
            return line;
        }

        // The body between the first `open` tag in `text` and the `close` tag after it, trimmed of surrounding whitespace
        // (Claude Code indents its echo's tags on lines of their own). "" when either tag is missing — a caller then treats
        // the row as naming nothing (an echo with no name is still an echo; IsAsideRow decides on its shape, not its name).
        //   text  — the row's text.
        //   open  — the opening tag, e.g. L"<command-name>".
        //   close — the closing tag, e.g. L"</command-name>".
        // Returns the body. Throws std::bad_alloc only.
        std::wstring TagBody(std::wstring_view text, std::wstring_view open, std::wstring_view close)
        {
            const size_t a = text.find(open);
            if (a == std::wstring_view::npos)
            {
                return {};
            }
            const size_t from = a + open.size();
            const size_t b = text.find(close, from);
            if (b == std::wstring_view::npos)
            {
                return {};
            }
            std::wstring_view body = text.substr(from, b - from);
            while (!body.empty() && (body.front() == L' ' || body.front() == L'\t' || body.front() == L'\r' || body.front() == L'\n'))
            {
                body.remove_prefix(1);
            }
            while (!body.empty() && (body.back() == L' ' || body.back() == L'\t' || body.back() == L'\r' || body.back() == L'\n'))
            {
                body.remove_suffix(1);
            }
            return std::wstring{ body };
        }

        // Claude Code's slash commands that END or MOVE the conversation instead of sitting beside it (ApiErrorRewind.h's THE
        // ASIDES): /clear (and its aliases /reset and /new) starts another conversation, /compact replaces the history with a
        // summary, /resume and /rewind change which conversation or row the session goes on from, and /branch, /fork and /bg
        // (2.1.322's background sessions) move it into a copy. Stepping over one of these would take back a stop the user went
        // past on purpose, or reach across a compaction into history Claude Code no longer loads — so every walk stops at its
        // echo, in either form (a user row, or the older strata's system/local_command row). ASCII case is ignored: Claude
        // Code's names are lowercase, and a capitalized spelling must not slip through.
        //   name — the command as its echo names it ("/compact"; "" for an echo with no name tag — not a boundary).
        // Returns true for a boundary command. Never throws.
        bool IsConversationBoundaryCommand(std::wstring_view name) noexcept
        {
            static constexpr std::wstring_view kBoundaryCommands[] = { L"/clear", L"/reset", L"/new", L"/compact", L"/resume", L"/rewind", L"/branch", L"/fork", L"/bg" };
            for (const auto candidate : kBoundaryCommands)
            {
                if (name.size() != candidate.size())
                {
                    continue;
                }
                bool same = true;
                for (size_t i = 0; i < candidate.size(); ++i)
                {
                    wchar_t c = name[i];
                    if (c >= L'A' && c <= L'Z')
                    {
                        c = static_cast<wchar_t>(c - L'A' + L'a');
                    }
                    if (c != candidate[i])
                    {
                        same = false;
                        break;
                    }
                }
                if (same)
                {
                    return true;
                }
            }
            return false;
        }

        // One transcript row (a user / assistant / system / attachment / progress line with a uuid), reduced
        // to the facts the planner reads. `order` is the line's index in the window (file order).
        struct Row
        {
            size_t order{ 0 };
            std::wstring type;
            std::wstring uuid;
            std::wstring parent; // "" for a root (null / absent parentUuid)
            std::wstring sessionId;
            std::wstring timestamp;
            std::wstring messageId; // assistant: message.id — the rows of ONE API response share it
            std::wstring text; // user: the content text; assistant: its text blocks
            std::wstring errorKind; // the API-error row's `error` field
            bool apiError{ false }; // top-level isApiErrorMessage
            bool refusalClass{ false }; // an API-error row Claude Code counts as COMPLETE (refusal / DLP / safety block)
            bool isMeta{ false };
            bool compactSummary{ false };
            bool toolResult{ false }; // user: a tool_result block first, or a toolUseResult payload
            bool forkBriefing{ false }; // attachment of type fork_briefing — never the loader's "last row"
            // ---- the interrupt planner's and the resume classifier's facts (HOOKS.md "Interrupted turns") ----
            bool interruptedByShutdown{ false }; // user: Claude Code wrote this interrupt row at a SHUTDOWN (it continues those turns)
            bool toolDenialEndsTurn{ false }; // user tool result: top-level toolDenialEndsTurn (2.1.291's bMt — never continued)
            bool backgroundedByTurnAbort{ false }; // user tool result: toolUseResult.backgroundedByTurnAbort (wMt — never continued)
            bool allResultsRejected{ false }; // user: every tool_result block's text is a rejection (SMt — never continued)
            bool localCommand{ false }; // user: the echo of a local slash command (never continued) or a `!` shell line (its output is: shellOutput)
            bool queuedTaskNotification{ false }; // user: a queued task notification kept for the transcript only (eV — skipped from the tail)
            bool taskNotification{ false }; // user: origin.kind == "task-notification" (tgn — continued as a turn)
            bool hasToolUse{ false }; // assistant: at least one tool_use block
            bool thinkingOnly{ false }; // assistant: nothing but thinking / redacted_thinking blocks
            std::wstring toolUseName; // assistant: the first tool_use block's name (the fork question names it)
            // ---- what the user did BESIDE the conversation (ApiErrorRewind.h's THE ASIDES, 2026-12-15) — each a finer cut of
            // localCommand, read by IsAsideRow; a tool result is never any of them ----
            bool localCommandCaveat{ false }; // user: Claude Code's <local-command-caveat> row (meta), written right before a local command's echo
            bool localCommandOutput{ false }; // user: a local command's <local-command-stdout> / <local-command-stderr> row
            bool commandEcho{ false }; // user: a slash command's echo (<command-name> / <command-message> first) — a local OR a prompt command
            std::wstring commandName; // commandEcho: the command as its <command-name> tag names it ("/login"; "" when the tag is missing)
            bool shellLine{ false }; // user: a `!` shell line (<bash-input>) or its output (<bash-stdout> / <bash-stderr>) — never <bash-notification>, a wake
            std::wstring shellInput; // <bash-input>: the command line between the tags (whole; AsideLabel caps it)
            bool shellOutput{ false }; // <bash-stdout> / <bash-stderr>: the end of a `!` line, which Claude Code ANSWERS (ShellOutputIsAnswered)
            bool boundarySystemCommand{ false }; // system: the older strata's system/local_command echo of a command that ends or moves the conversation (IsConversationBoundaryCommand)
            // ---- the loader's and the buried-turn planner's facts (LoadConversation; ApiErrorRewind.h's THE BURIED TURN) ----
            bool compactBoundary{ false }; // system: subtype compact_boundary, the one system row the loader neither puts back nor keeps inside a batch
            bool companion{ false }; // user: a row Claude Code added to a turn (turnCompanion, or a skill's text with its sourceToolUseID): a tail of those is judged by the row it belongs to
            bool resumePlaceholder{ false }; // assistant: Claude Code's own "No response requested." line (IsResumePlaceholder); no model said it
            size_t lineAt{ 0 }; // where the row's line starts in BranchParse::text (a note copies its session facts from the row it closes)
            size_t lineLen{ 0 }; // that line's length, without its line break
        };

        bool IsBookkeepingType(std::wstring_view type) noexcept
        {
            return type == L"system" || type == L"attachment" || type == L"progress";
        }

        // Is `row` Claude Code's OWN continuation: the meta user row its resume writes before it goes on with an unfinished turn
        // ("Continue from where you left off.", alone in every transcript so far; the bundle also holds longer forms that begin
        // the same way)? Only a META row counts: the user may type the same words, and their prompt must never be stepped over.
        //   row — any row.
        // Returns true for such a row. Never throws.
        bool IsContinuationRow(const Row& row) noexcept
        {
            return row.type == L"user" && row.isMeta && !row.toolResult &&
                   (row.text.rfind(kClaudeResumePrompt, 0) == 0 || row.text.rfind(kClaudeRestartedPrompt, 0) == 0);
        }

        // May a planner trust a window that LACKS its stop row's bytes? Only when the window holds a complete assistant row: a
        // stop older than the window then has that reply after it, and such a stop is never taken back ("the conversation went
        // on"). Without one the window may hold nothing but the lines Claude Code writes between requests: an
        // `api-request-blob` of 280 KB filled the whole first window of session d2d131c7 (2026-12-24), and its silence was read
        // as "no error, no interrupt". A larger window must be read then.
        //   tailUtf8 — a window that does not start at byte 0 (its first line may be partial, so it does not count).
        // Returns true when such a row is in the window. Never throws.
        bool HoldsAssistantRow(std::string_view tailUtf8) noexcept
        {
            const size_t firstLineEnd = tailUtf8.find('\n');
            return firstLineEnd != std::string_view::npos && tailUtf8.find(kAssistantRowNeedle, firstLineEnd) != std::string_view::npos;
        }

        ApiErrorRewindPlan Verdict(ApiErrorRewindPlan plan, ApiErrorRewindVerdict v, std::wstring reason)
        {
            plan.verdict = v;
            plan.reason = std::move(reason);
            return plan;
        }

        // What ParseBranch found (ApiErrorRewind.cpp's header comment): the rows of the bytes read, Claude Code's
        // active leaf, and the MESSAGE at the end of the active branch — or why there is none.
        struct BranchParse
        {
            // Why the parse stopped. Every planner maps these onto its own verdicts (the API-error planner keeps
            // the reasons it always logged).
            enum class Status
            {
                Ok, // messageIndex / leafIndex name the active branch's message and leaf
                NoRows, // no conversation rows in the bytes read
                Cleared, // the conversation was cleared to empty (a null explicit last-prompt at the end)
                MarkerOutsideWindow, // the active-leaf marker names a row older than the bytes read (window not whole)
                NoMessage, // the active branch has no user / assistant row (a root bookkeeping row, a cycle)
                LeftWindow, // the active branch leaves the bytes read before a message
            };
            Status status{ Status::Ok };
            std::wstring text; // the bytes read, as UTF-16 (Row::lineAt / lineLen index it)
            std::vector<Row> rows; // the main-branch rows of the window, file order
            std::unordered_map<std::wstring, size_t> byUuid; // uuid -> index in rows; LAST occurrence wins, as in Claude Code's loader map
            std::wstring lastPromptText; // the newest last-prompt display text (copied into a marker line)
            bool haveLastPrompt{ false };
            size_t leafIndex{ 0 }; // Ok: the active leaf (Claude Code's loader rule)
            size_t messageIndex{ 0 }; // Ok: the first user / assistant row at or above the leaf
            // Ok: the leaf is the last last-prompt marker's leaf, and that marker said "rewound":true — Claude
            // Code's own rewind (double Esc), after which a resume continues nothing.
            bool leafRewound{ false };
            // Ok: the leaf is that marker's, not the file's last row. leafMarkerOrder is the marker's line: rows written after it
            // lie on another branch, which the loader does not follow (the buried-turn planner then leaves the file alone).
            bool leafFromMarker{ false };
            size_t leafMarkerOrder{ 0 };
        };

        // Split the window into rows and replay Claude Code's loader: the active leaf, then up through bookkeeping
        // rows to the branch's message. The API-error planner's parse, moved here unchanged so the interrupt
        // planner and the resume classifier see exactly the branch it sees.
        //   tailUtf8          — the bytes read (complete lines; a partial LAST line has no "\n" and is not a line).
        //   windowIsWholeFile — the bytes start at byte 0 (else the first line may be partial and is dropped).
        //   out               — receives the parse (its status says how far it got).
        // Throws std::bad_alloc only (callers wrap it).
        void ParseBranch(std::string_view tailUtf8, bool windowIsWholeFile, BranchParse& out)
        {
            out.text = Utf8ToWide(tailUtf8);
            const std::wstring& text = out.text;
            std::vector<std::wstring_view> lines;
            for (size_t start = 0;;)
            {
                const size_t nl = text.find(L'\n', start);
                if (nl == std::wstring::npos)
                {
                    break;
                }
                std::wstring_view line{ text.data() + start, nl - start };
                while (!line.empty() && line.back() == L'\r')
                {
                    line.remove_suffix(1);
                }
                lines.push_back(line);
                start = nl + 1;
            }
            // A window that does not start at byte 0 may begin mid-line: drop that first line (when it was
            // whole after all, the cost is one row the walk can still ask for with a larger window).
            if (!windowIsWholeFile && !lines.empty())
            {
                lines.erase(lines.begin());
            }

            auto& rows = out.rows;
            auto& byUuid = out.byUuid; // uuid -> index in rows; LAST occurrence wins, as in Claude Code's loader map
            // Claude Code's loader state for the active leaf, replayed in file order (ApiErrorRewind.h):
            //   leafMarker   — Yn: the last last-prompt leafUuid (a null-explicit "cleared" marker empties it);
            //   explicitLeaf — io: that marker was explicit (or re-stamped the same leaf right after an
            //                  explicit one); ANY later transcript row resets it;
            //   cleared      — bo: a null-explicit marker with no leaf marker or row after it (an empty
            //                  conversation on load).
            //   markerRewound — that marker said "rewound":true (Claude Code's own double-Esc rewind), carried
            //                  across a re-stamp of the same leaf like explicitLeaf (the interrupt work's addition:
            //                  the resume classifier must know that such a leaf is never continued).
            std::wstring leafMarker;
            size_t leafMarkerOrder = 0;
            bool explicitLeaf = false;
            bool cleared = false;
            bool markerRewound = false;

            for (size_t i = 0; i < lines.size(); ++i)
            {
                const auto& line = lines[i];
                if (line.empty())
                {
                    continue;
                }
                const auto parsed = json::Parse(line);
                if (!parsed || parsed->type != json::Value::Type::Obj)
                {
                    continue; // not a JSON object line — Claude Code's loader skips it too
                }
                const auto& o = *parsed;
                const std::wstring type = o.StrAt(L"type");
                if (type == L"last-prompt")
                {
                    if (const auto* lp = o.Find(L"lastPrompt"); lp && lp->type == json::Value::Type::Str)
                    {
                        out.lastPromptText = lp->str; // the newest display text, copied into our marker
                        out.haveLastPrompt = true;
                    }
                    const auto* leaf = o.Find(L"leafUuid");
                    if (!leaf)
                    {
                        continue; // a marker without leafUuid carries no leaf (it moves nothing)
                    }
                    if (leaf->type == json::Value::Type::Str && !leaf->str.empty())
                    {
                        const bool sameLeaf = leaf->str == leafMarker;
                        explicitLeaf = o.BoolAt(L"explicit") || (explicitLeaf && sameLeaf);
                        markerRewound = o.BoolAt(L"rewound") || (markerRewound && sameLeaf);
                        leafMarker = leaf->str;
                        leafMarkerOrder = i;
                        cleared = false;
                    }
                    else if (leaf->type == json::Value::Type::Null && o.BoolAt(L"explicit"))
                    {
                        leafMarker.clear();
                        explicitLeaf = false;
                        markerRewound = false;
                        cleared = true;
                    }
                    continue;
                }
                if (type != L"user" && type != L"assistant" && !IsBookkeepingType(type))
                {
                    continue; // cost-state, mode, file-history-*, queue-operation, … carry no conversation
                }
                if (o.BoolAt(L"isSidechain"))
                {
                    continue; // a subagent's row: never on the main branch
                }
                Row r;
                r.uuid = o.StrAt(L"uuid");
                if (r.uuid.empty())
                {
                    continue;
                }
                r.order = i;
                r.lineAt = static_cast<size_t>(line.data() - text.data());
                r.lineLen = line.size();
                r.type = type;
                r.parent = o.StrAt(L"parentUuid");
                r.sessionId = o.StrAt(L"sessionId");
                r.timestamp = o.StrAt(L"timestamp");
                r.isMeta = o.BoolAt(L"isMeta");
                r.compactSummary = o.BoolAt(L"isCompactSummary");
                if (type == L"attachment")
                {
                    if (const auto* att = o.Find(L"attachment"); att && att->type == json::Value::Type::Obj)
                    {
                        r.forkBriefing = att->StrAt(L"type") == L"fork_briefing";
                    }
                }
                r.compactBoundary = type == L"system" && o.StrAt(L"subtype") == L"compact_boundary";
                if (type == L"system" && o.StrAt(L"subtype") == L"local_command")
                {
                    // The older strata's slash-command echo (a system row — bookkeeping to every walk, so such a command was
                    // stepped over all along): one that ends or moves the conversation must still STOP the asides' walk
                    // (WalkBranchEndPastAsides), exactly as its user-row form does.
                    r.boundarySystemCommand = IsConversationBoundaryCommand(TagBody(o.StrAt(L"content"), L"<command-name>", L"</command-name>"));
                }
                const auto* msg = o.Find(L"message");
                const json::Value* content = (msg && msg->type == json::Value::Type::Obj) ? msg->Find(L"content") : nullptr;
                if (type == L"assistant")
                {
                    r.apiError = o.BoolAt(L"isApiErrorMessage");
                    r.errorKind = o.StrAt(L"error");
                    if (msg && msg->type == json::Value::Type::Obj)
                    {
                        r.messageId = msg->StrAt(L"id");
                        // Claude Code 2.1.291's xfo(): these API-error rows are a COMPLETED turn, never a
                        // transient failure — its classifier does not skip them, and neither do we.
                        const std::wstring apiErr = o.StrAt(L"apiError");
                        r.refusalClass = r.apiError &&
                                         (msg->StrAt(L"stop_reason") == L"refusal" ||
                                          apiErr == L"dlp_request_denied" ||
                                          apiErr == L"safety_monitor_blocked");
                    }
                    r.text = ContentText(content);
                    r.resumePlaceholder = msg && msg->type == json::Value::Type::Obj && IsResumePlaceholder(msg->StrAt(L"model"), r.apiError, r.text);
                    // The resume classifier's facts: a tool_use block makes the row a CALL (dropped by Claude
                    // Code's loader while it has no result), and a row of nothing but thinking is the orphan
                    // that goes with a dropped call.
                    if (content && content->type == json::Value::Type::Arr && !content->arr.empty())
                    {
                        bool onlyThinking = true;
                        for (const auto& blk : content->arr)
                        {
                            if (blk.type != json::Value::Type::Obj)
                            {
                                onlyThinking = false;
                                continue;
                            }
                            const std::wstring bt = blk.StrAt(L"type");
                            if (bt == L"tool_use")
                            {
                                if (!r.hasToolUse)
                                {
                                    r.toolUseName = blk.StrAt(L"name");
                                }
                                r.hasToolUse = true;
                            }
                            if (bt != L"thinking" && bt != L"redacted_thinking")
                            {
                                onlyThinking = false;
                            }
                        }
                        r.thinkingOnly = onlyThinking;
                    }
                }
                else if (type == L"user")
                {
                    r.text = ContentText(content);
                    if (content && content->type == json::Value::Type::Arr && !content->arr.empty() &&
                        content->arr.front().type == json::Value::Type::Obj &&
                        content->arr.front().StrAt(L"type") == L"tool_result")
                    {
                        r.toolResult = true;
                    }
                    if (const auto* tur = o.Find(L"toolUseResult"); tur && tur->type != json::Value::Type::Null)
                    {
                        r.toolResult = true; // Claude Code's t$(): a toolUseResult payload marks a tool turn too
                        if (tur->type == json::Value::Type::Obj)
                        {
                            r.backgroundedByTurnAbort = tur->BoolAt(L"backgroundedByTurnAbort");
                        }
                    }
                    r.interruptedByShutdown = o.BoolAt(L"interruptedByShutdown");
                    r.toolDenialEndsTurn = o.BoolAt(L"toolDenialEndsTurn");
                    r.companion = o.BoolAt(L"turnCompanion") || !o.StrAt(L"sourceToolUseID").empty();
                    // SMt: EVERY block a tool_result whose text is a rejection. A plain-string content or a mixed
                    // block list is no rejection row.
                    if (content && content->type == json::Value::Type::Arr && !content->arr.empty())
                    {
                        bool allRejected = true;
                        for (const auto& blk : content->arr)
                        {
                            if (blk.type != json::Value::Type::Obj || blk.StrAt(L"type") != L"tool_result")
                            {
                                allRejected = false;
                                break;
                            }
                            const std::wstring resultText = ContentText(blk.Find(L"content"));
                            if (resultText.rfind(kRejectedToolResultPrefix, 0) != 0)
                            {
                                allRejected = false;
                                break;
                            }
                        }
                        r.allResultsRejected = allRejected;
                    }
                    // A local slash command's echo (`<command-name>…`, its stdout / stderr / caveat) or a `!` shell
                    // line (`<bash-input>`, `<bash-stdout>`): Claude Code's resume continues none of them (Z2).
                    {
                        size_t lead = 0;
                        while (lead < r.text.size() && (r.text[lead] == L' ' || r.text[lead] == L'\n' || r.text[lead] == L'\r' || r.text[lead] == L'\t'))
                        {
                            ++lead;
                        }
                        const std::wstring_view head = std::wstring_view{ r.text }.substr(lead);
                        r.localCommand = head.rfind(L"<command-", 0) == 0 || head.rfind(L"<local-command-", 0) == 0 || head.rfind(L"<bash-", 0) == 0;
                        // The asides' finer facts (IsAsideRow). Only a row that does NOT carry a tool result: a tool's output
                        // can begin with any text, and a tool result is the turn's own step, never something beside it.
                        if (r.localCommand && !r.toolResult)
                        {
                            r.localCommandCaveat = head.rfind(L"<local-command-caveat>", 0) == 0;
                            r.localCommandOutput = head.rfind(L"<local-command-stdout>", 0) == 0 || head.rfind(L"<local-command-stderr>", 0) == 0;
                            // Both tag orders occur (the June-2026 strata wrote <command-message> first; current Claude Code
                            // writes <command-name> first), so the name is found wherever its tag is (CommandWatch's rule).
                            r.commandEcho = head.rfind(L"<command-name>", 0) == 0 || head.rfind(L"<command-message>", 0) == 0;
                            if (r.commandEcho)
                            {
                                r.commandName = TagBody(head, L"<command-name>", L"</command-name>");
                            }
                            // `<bash-` alone would also take <bash-notification>, a background shell's completion WAKE (a real
                            // turn follows it): only the three rows of a `!` line the user typed count.
                            r.shellOutput = head.rfind(L"<bash-stdout>", 0) == 0 || head.rfind(L"<bash-stderr>", 0) == 0;
                            r.shellLine = r.shellOutput || head.rfind(L"<bash-input>", 0) == 0;
                            if (head.rfind(L"<bash-input>", 0) == 0)
                            {
                                r.shellInput = TagBody(head, L"<bash-input>", L"</bash-input>");
                            }
                        }
                    }
                    if (const auto* origin = o.Find(L"origin"); origin && origin->type == json::Value::Type::Obj)
                    {
                        r.taskNotification = origin->StrAt(L"kind") == L"task-notification";
                    }
                    r.queuedTaskNotification = r.taskNotification && o.BoolAt(L"queueTranscriptOnly");
                }
                if (!r.forkBriefing)
                {
                    explicitLeaf = false; // a later transcript row ends an explicit marker's hold (the loader's io=false)
                    cleared = false;
                }
                byUuid[r.uuid] = rows.size();
                rows.push_back(std::move(r));
            }

            const Row* lastRow = nullptr; // the loader's `wn`: the last main-branch row, a fork briefing excepted
            for (auto it = rows.rbegin(); it != rows.rend(); ++it)
            {
                if (!it->forkBriefing)
                {
                    lastRow = &*it;
                    break;
                }
            }
            if (!lastRow)
            {
                out.status = BranchParse::Status::NoRows;
                return;
            }
            if (cleared)
            {
                out.status = BranchParse::Status::Cleared;
                return;
            }

            // Does `row` descend from `ancestorUuid` (Claude Code's FCn with direct=true)? Bounded walk: a
            // parent cycle or a parent outside the window ends it with "no".
            const auto descendsFrom = [&](const Row* row, const std::wstring& ancestorUuid) {
                for (size_t guard = 0; row && guard <= rows.size(); ++guard)
                {
                    if (row->uuid == ancestorUuid)
                    {
                        return true;
                    }
                    const auto it = byUuid.find(row->parent);
                    row = (it == byUuid.end()) ? nullptr : &rows[it->second];
                }
                return false;
            };

            // The active leaf, as Claude Code's loader picks it (see ApiErrorRewind.h).
            std::wstring leaf = lastRow->uuid;
            if (!leafMarker.empty())
            {
                const auto it = byUuid.find(leafMarker);
                if (it == byUuid.end())
                {
                    if (!windowIsWholeFile)
                    {
                        out.status = BranchParse::Status::MarkerOutsideWindow;
                        return;
                    }
                    // Not in the whole file either: the loader falls back to the last row (leaf stays).
                }
                else
                {
                    const bool explicitAtEnd = explicitLeaf && lastRow->order < leafMarkerOrder;
                    if (explicitAtEnd || lastRow->uuid == leafMarker || !descendsFrom(lastRow, leafMarker))
                    {
                        leaf = leafMarker;
                        out.leafRewound = markerRewound;
                        out.leafFromMarker = lastRow->uuid != leafMarker;
                        out.leafMarkerOrder = leafMarkerOrder;
                    }
                    // else: the last row continues the marked leaf, so the loader takes the last row.
                }
            }

            // Up through system / attachment / progress rows to the leaf's MESSAGE (the first user / assistant).
            // `leaf` is always a key of byUuid here (the last row, or a marker leaf found above).
            out.leafIndex = byUuid.at(leaf);
            size_t at = out.leafIndex;
            for (size_t guard = 0; IsBookkeepingType(rows[at].type); ++guard)
            {
                const Row& e = rows[at];
                const auto it = byUuid.find(e.parent);
                if (e.parent.empty() || guard > rows.size())
                {
                    out.status = BranchParse::Status::NoMessage;
                    return;
                }
                if (it == byUuid.end())
                {
                    out.status = BranchParse::Status::LeftWindow;
                    return;
                }
                at = it->second;
            }
            out.messageIndex = at;
            out.status = BranchParse::Status::Ok;
        }

        // ---- THE ASIDES (ApiErrorRewind.h): what the user did beside the conversation after a stop -------------------------

        // Did this slash-command echo EXPAND into a prompt for the model — a prompt command (a skill, a custom command, /init,
        // /review)? Claude Code writes such a command's meta expansion as the echo's DIRECT child in the same batch (the
        // 2026-12-15 census: every caveat-less echo of /np-function, /commit-now, /compress, /handover, … has one), and the
        // model then answers it: a request, never an aside. A local command's children are its output (a user
        // <local-command-stdout> row, or a system local_command row), a later command's caveat, or nothing.
        //   b    — the parse.
        //   echo — the echo row (Row::commandEcho).
        // Returns true when a meta child other than a caveat exists in the bytes read (children come after their parent, and
        // the expansion is written with the echo, so an echo inside the window has its expansion inside it too). Never throws.
        bool EchoExpandedIntoPrompt(const BranchParse& b, const Row& echo) noexcept
        {
            const auto it = b.byUuid.find(echo.uuid);
            if (it == b.byUuid.end())
            {
                return false;
            }
            for (size_t i = it->second + 1; i < b.rows.size(); ++i)
            {
                const Row& child = b.rows[i];
                if (child.parent == echo.uuid && child.type == L"user" && child.isMeta && !child.localCommandCaveat && !child.toolResult)
                {
                    return true;
                }
            }
            return false;
        }

        // Is `row` an ASIDE — something the user (or a resume) did beside the conversation, never a request to the model?
        //   * a local slash command's caveat, echo or output — an echo only when it neither ends / moves the conversation
        //     (IsConversationBoundaryCommand) nor expanded into a prompt (EchoExpandedIntoPrompt);
        //   * a `!` shell line or its output;
        //   * a task notification Claude Code kept for the transcript only (a resume's "Background shell command didn't finish
        //     before the previous session ended": queueTranscriptOnly — it starts no turn).
        // A boundary command's caveat and output are asides; only its echo stops a walk — the echo is the row that says what
        // the command did.
        //   b   — the parse (an echo's children are looked up in it).
        //   row — any row.
        // Returns true for an aside USER row; false for everything else, bookkeeping rows included (the walks step over those
        // on their own rule). Never throws.
        bool IsAsideRow(const BranchParse& b, const Row& row) noexcept
        {
            if (row.type != L"user" || row.toolResult)
            {
                return false;
            }
            if (row.queuedTaskNotification || row.localCommandCaveat || row.localCommandOutput || row.shellLine)
            {
                return true;
            }
            if (row.commandEcho)
            {
                return !IsConversationBoundaryCommand(row.commandName) && !EchoExpandedIntoPrompt(b, row);
            }
            return false;
        }

        // What an aside names for the questions (ApiErrorRewindPlan::asides): a command echo's "/login" ("a slash command"
        // when its echo carries no name tag), a `!` line's "!git status" (the command's first line, at most 40 characters).
        // "" for the rows that only belong to such an entry (a caveat, an output) and for Claude Code's own notices: the
        // questions list what the USER ran.
        //   row — an aside row (IsAsideRow).
        // Returns the label. Throws std::bad_alloc only.
        std::wstring AsideLabel(const Row& row)
        {
            if (row.commandEcho)
            {
                return row.commandName.empty() ? std::wstring{ L"a slash command" } : row.commandName;
            }
            if (row.shellLine && !row.shellInput.empty())
            {
                return L"!" + FirstLineCapped(row.shellInput, 40);
            }
            return {};
        }

        // Where the active branch REALLY ends: the first row above the active leaf that is neither bookkeeping nor an aside —
        // the row both planners judge (the interrupt, the API error, or anything else). A boundary command's system-row echo
        // (Row::boundarySystemCommand) is no bookkeeping here: the walk stops on it, and its planner then finds no stop.
        struct BranchEnd
        {
            enum class Status
            {
                Ok, // messageIndex names that row
                NoMessage, // the walk reached the root (or went round a parent cycle) before such a row
                LeftWindow, // the walk left the bytes read before such a row
            };
            Status status{ Status::Ok };
            size_t messageIndex{ 0 }; // Ok: the row's index in BranchParse::rows
            size_t asideRows{ 0 }; // aside rows stepped over (Claude Code's notices included)
            std::vector<std::wstring> asides; // the AsideLabel of each one that names something, OLDEST first
        };

        // Walk from the active leaf (BranchParse::leafIndex) up over bookkeeping rows and asides (IsAsideRow) to the branch's
        // real end. ParseBranch's own messageIndex stops at the first user / assistant row, which is an aside's echo after
        // 5e141ead's "/login" — the reason its restart asked nothing.
        //   b — a parse whose status is Ok.
        // Returns the end (its status says whether the walk found a row). Throws std::bad_alloc only.
        BranchEnd WalkBranchEndPastAsides(const BranchParse& b)
        {
            BranchEnd end;
            const auto& rows = b.rows;
            size_t at = b.leafIndex;
            for (size_t guard = 0;; ++guard)
            {
                const Row& r = rows[at];
                const bool aside = IsAsideRow(b, r);
                if (!aside && (!IsBookkeepingType(r.type) || r.boundarySystemCommand))
                {
                    break;
                }
                if (aside)
                {
                    ++end.asideRows;
                    if (auto label = AsideLabel(r); !label.empty())
                    {
                        end.asides.push_back(std::move(label));
                    }
                }
                if (r.parent.empty() || guard > rows.size())
                {
                    end.status = BranchEnd::Status::NoMessage;
                    return end;
                }
                const auto it = b.byUuid.find(r.parent);
                if (it == b.byUuid.end())
                {
                    end.status = BranchEnd::Status::LeftWindow;
                    return end;
                }
                at = it->second;
            }
            // Walked newest first; the questions list them in the order the user ran them.
            std::reverse(end.asides.begin(), end.asides.end());
            end.messageIndex = at;
            return end;
        }

        // Is the assistant row `cur`, met right above asides on the walk up from a stop, the SAME response as the rows below
        // those asides — a command typed while that response streamed — rather than an older one the asides came after?
        //   cur              — the assistant row met.
        //   sawPartial       — the walk already stepped over rows of the stopped response.
        //   partialMessageId — that response's message.id ("" when unknown).
        // Returns true when the asides sit inside one response (the walk goes on); false when the response below them answered
        // them (Claude Code 2.1.220 replied to a `!` line) or nothing of the stopped response came below them. Never throws.
        bool AsidesInsideOneResponse(const Row& cur, bool sawPartial, const std::wstring& partialMessageId) noexcept
        {
            return sawPartial && !cur.apiError && !partialMessageId.empty() && cur.messageId == partialMessageId;
        }

        // One "…, N row(s) beside the conversation (/login, !git status)" clause for the rewind logs; "" with none, so a log
        // line of a stop with no asides reads exactly as before.
        //   asideRows — the rows stepped over.
        //   asides    — what the user ran there (oldest first).
        // Returns the clause. Throws std::bad_alloc only.
        std::wstring AsidesForLog(size_t asideRows, const std::vector<std::wstring>& asides)
        {
            if (asideRows == 0)
            {
                return {};
            }
            std::wstring s = L", " + std::to_wstring(asideRows) + L" row(s) beside the conversation";
            if (!asides.empty())
            {
                s += L" (";
                for (size_t i = 0; i < asides.size(); ++i)
                {
                    s += (i ? L", " : L"") + asides[i];
                }
                s += L")";
            }
            return s;
        }

        // One ", after two notes under each of N lost row(s) that would have come back" clause for the rewind logs; "" with none, so
        // the line of the usual take-back reads as it always did.
        //   closedRows — the rows closed in the same append.
        // Returns the clause. Throws std::bad_alloc only.
        std::wstring ClosedForLog(size_t closedRows)
        {
            return closedRows == 0 ? std::wstring{} : L", after two notes under each of " + std::to_wstring(closedRows) + L" lost row(s) that would have come back";
        }

        // The rewind's marker: Claude Code's own rewind line (its key order: type, lastPrompt, leafUuid,
        // explicit, sessionId), WITHOUT "rewound" — that flag would make the next resume treat the leaf as a
        // user's deliberate rewind and refuse to continue the turn. Shared by both rewinds and the buried turn's take-back so
        // their lines can never differ.
        //   b                 — the parse (its newest lastPrompt text is copied when it has one).
        //   targetUuid        — the new active leaf.
        //   sessionId         — the conversation id for the line; empty takes `fallbackSessionId`.
        //   fallbackSessionId — the id the deciding row itself carries.
        // Returns the UTF-8 line without its newline; empty when it could not be encoded.
        // Throws std::bad_alloc only.
        std::string BuildRewindMarkerLine(const BranchParse& b, const std::wstring& targetUuid, std::wstring_view sessionId, const std::wstring& fallbackSessionId)
        {
            auto marker = json::Value::MkObj();
            marker.Set(L"type", json::Value::MkStr(L"last-prompt"));
            if (b.haveLastPrompt)
            {
                marker.Set(L"lastPrompt", json::Value::MkStr(b.lastPromptText));
            }
            marker.Set(L"leafUuid", json::Value::MkStr(targetUuid));
            marker.Set(L"explicit", json::Value::MkBool(true));
            const std::wstring sid = !sessionId.empty() ? std::wstring{ sessionId } : fallbackSessionId;
            if (!sid.empty())
            {
                marker.Set(L"sessionId", json::Value::MkStr(sid));
            }
            return WideToUtf8(json::Dump(marker));
        }

        // What a resumed claude does once the API-error or the interrupt rewind points the conversation at a row, and what the
        // append needs for it.
        struct TakeBackEnd
        {
            bool goesOn{ false }; // it goes on with the turn, or sends the prompt again, by itself
            bool needMoreHistory{ false }; // the bytes read do not settle it: read a larger window
            size_t closedRows{ 0 }; // rows that would come back below the target and make it wait there (THE BURIED TURN); `lines` closes them
            std::string lines; // closedRows > 0 only: the notes and the marker, one line each, for one append
        };

        // Defined below the loader's mirror and the buried turn's lines, which it uses.
        TakeBackEnd EndTakeBackAt(const BranchParse& b, const Row& target, bool windowIsWholeFile, std::wstring_view sessionId);

        ApiErrorRewindPlan PlanImpl(std::string_view tailUtf8, bool windowIsWholeFile, std::wstring_view sessionId)
        {
            ApiErrorRewindPlan plan;
            if (tailUtf8.empty())
            {
                return plan; // an empty transcript ends in nothing
            }
            // The fast exit FIRST: a window with no API-error row at all cannot end in one, whatever else
            // it holds — and that is every healthy session's restart. (Checked before the torn-tail test so
            // a healthy session caught mid-write is not reported as "torn" by a feature it never needed.)
            if (tailUtf8.find(kApiErrorNeedle) == std::string_view::npos)
            {
                if (windowIsWholeFile || HoldsAssistantRow(tailUtf8))
                {
                    return plan;
                }
                return Verdict(std::move(plan), ApiErrorRewindVerdict::NeedMoreHistory, L"no reply in the bytes read");
            }
            // Claude Code ends every line with "\n" (append-only JSONL). A last byte that is not one means a
            // writer is in the middle of a line, or died there: appending would glue the marker onto it.
            if (tailUtf8.back() != '\n')
            {
                return Verdict(std::move(plan), ApiErrorRewindVerdict::TornTail, L"the transcript does not end with a newline (a write is in progress, or one was cut off)");
            }

            BranchParse branch;
            ParseBranch(tailUtf8, windowIsWholeFile, branch);
            switch (branch.status)
            {
            case BranchParse::Status::Ok:
                break;
            case BranchParse::Status::NoRows:
                return Verdict(std::move(plan), windowIsWholeFile ? ApiErrorRewindVerdict::NotApplicable : ApiErrorRewindVerdict::NeedMoreHistory, L"no conversation rows in the bytes read");
            case BranchParse::Status::Cleared:
                return Verdict(std::move(plan), ApiErrorRewindVerdict::NotApplicable, L"the conversation was cleared to empty");
            case BranchParse::Status::MarkerOutsideWindow:
                return Verdict(std::move(plan), ApiErrorRewindVerdict::NeedMoreHistory, L"the active-leaf marker names a row older than the bytes read");
            case BranchParse::Status::NoMessage:
                return Verdict(std::move(plan), ApiErrorRewindVerdict::NotApplicable, L"no message on the active branch");
            case BranchParse::Status::LeftWindow:
                return Verdict(std::move(plan), windowIsWholeFile ? ApiErrorRewindVerdict::NotApplicable : ApiErrorRewindVerdict::NeedMoreHistory, L"the active branch leaves the bytes read before a message");
            }
            const auto& rows = branch.rows;
            const auto& byUuid = branch.byUuid;
            // The branch's REAL end: what the user ran beside the conversation after the error ("Please run /login", then
            // /login -> "Login successful", a `!` line) and a resume's transcript-only notice are stepped over (THE ASIDES,
            // ApiErrorRewind.h) — they never reached the model, so the error is still the turn's end, and the take-back moves
            // them onto the dead branch with it.
            const BranchEnd end = WalkBranchEndPastAsides(branch);
            if (end.status == BranchEnd::Status::NoMessage)
            {
                return Verdict(std::move(plan), ApiErrorRewindVerdict::NotApplicable, L"no message on the active branch");
            }
            if (end.status == BranchEnd::Status::LeftWindow)
            {
                return Verdict(std::move(plan), windowIsWholeFile ? ApiErrorRewindVerdict::NotApplicable : ApiErrorRewindVerdict::NeedMoreHistory, L"the active branch leaves the bytes read before a message");
            }
            const Row* e = &rows[end.messageIndex];
            if (e->type != L"assistant" || !e->apiError)
            {
                return plan; // NotApplicable: the active branch ends in a real message (the usual case)
            }
            plan.errorUuid = e->uuid;
            plan.errorText = FirstLineCapped(e->text, 160);
            plan.errorKind = e->errorKind;
            plan.errorTimestamp = e->timestamp;
            plan.asideRows = end.asideRows;
            plan.asides = end.asides;
            if (e->refusalClass)
            {
                return Verdict(std::move(plan), ApiErrorRewindVerdict::RefusalError, L"a refusal / DLP / safety block is not a transient failure \x2014 it is never resent");
            }
            for (const auto& r : rows)
            {
                if (r.order > e->order)
                {
                    // A message written after the error went on with the conversation — unless it is an aside (THE ASIDES): a
                    // command beside it, a `!` line, a resume's notice, none of which the model was asked about.
                    if ((r.type == L"user" || r.type == L"assistant") && !IsAsideRow(branch, r))
                    {
                        return Verdict(std::move(plan), ApiErrorRewindVerdict::NotApplicable, L"the conversation went on after the error");
                    }
                    ++plan.rowsAfterError;
                }
            }

            // Up from the error to the user row below the failed response, stepping over that response's own
            // rows (one message id), bookkeeping rows, earlier error rows of the same failure, Claude Code's
            // own "Continue from where you left off." rows, and asides typed DURING the failed turn (a /model
            // while its request streamed) — unless a response sits right above those asides: then the response
            // below them answered them, and the walk stops at the lowest of them (answeredAside).
            std::wstring partialMessageId;
            bool sawPartial = false;
            const Row* cur = e;
            const Row* target = nullptr;
            const Row* answeredAside = nullptr; // the lowest aside met since the last row of the failed response
            for (size_t guard = 0; guard <= rows.size() && !target; ++guard)
            {
                if (cur->parent.empty())
                {
                    if (answeredAside)
                    {
                        // The conversation BEGAN with the asides (nothing above them): the failed turn grew from them, like a
                        // reply above them would say — the lowest is the target.
                        target = answeredAside;
                        break;
                    }
                    return Verdict(std::move(plan), ApiErrorRewindVerdict::UnknownShape, L"no user row above the error");
                }
                const auto it = byUuid.find(cur->parent);
                if (it == byUuid.end())
                {
                    return Verdict(std::move(plan), windowIsWholeFile ? ApiErrorRewindVerdict::UnknownShape : ApiErrorRewindVerdict::NeedMoreHistory, L"the rows above the error leave the bytes read before a user row");
                }
                cur = &rows[it->second];
                if (cur->type == L"assistant")
                {
                    if (answeredAside && !AsidesInsideOneResponse(*cur, sawPartial, partialMessageId))
                    {
                        // A response right above the asides: the turn below grew FROM them (Claude Code answers a `!` line), so
                        // stepping on would take an older, finished turn's reply back. The lowest aside is where this turn began.
                        target = answeredAside;
                        break;
                    }
                    answeredAside = nullptr; // typed while this same response streamed: the walk goes on through it
                    if (cur->apiError)
                    {
                        continue; // an earlier error row of the same failure
                    }
                    if (sawPartial && !partialMessageId.empty() && !cur->messageId.empty() && cur->messageId != partialMessageId)
                    {
                        return Verdict(std::move(plan), ApiErrorRewindVerdict::UnknownShape, L"two different responses sit above the error with no user row between them");
                    }
                    if (!sawPartial || partialMessageId.empty())
                    {
                        partialMessageId = cur->messageId;
                    }
                    sawPartial = true;
                    ++plan.partialRows;
                    continue;
                }
                if (cur->type == L"user")
                {
                    if (IsContinuationRow(*cur))
                    {
                        ++plan.resumePromptRows; // a resume that died again: rewind past Claude Code's own continuation too
                        continue;
                    }
                    if (IsAsideRow(branch, *cur))
                    {
                        // Something the user ran while the failed turn ran: it goes onto the dead branch with the error, and the
                        // walk goes on to the turn's own user row (unless a response above it says the turn grew from it).
                        ++plan.asideRows;
                        if (!answeredAside)
                        {
                            answeredAside = cur;
                        }
                        continue;
                    }
                    target = cur;
                }
                // system / attachment / progress between the user row and the response: stepped over
            }
            if (!target)
            {
                return Verdict(std::move(plan), ApiErrorRewindVerdict::UnknownShape, L"the walk above the error did not end (a parent cycle)");
            }

            plan.targetUuid = target->uuid;
            // A local command's row (a boundary command's echo, or the aside a response answered) and a transcript-only notice get a
            // name of their own: of a "prompt" the questions say that it is sent again.
            plan.targetKind = target->toolResult ? L"tool result" :
                              (target->compactSummary ? L"compact summary" :
                                                        (target->isMeta ? L"meta" :
                                                                          (target->localCommand ? L"local command" :
                                                                                                  (target->queuedTaskNotification ? L"task notification" : L"prompt"))));

            // What a resume does there is the classifier's to say, not the kind's: a skill's text and a picture's note are meta rows
            // the turn goes on from. The questions and the automatic restart's gate promise nothing else.
            auto there = EndTakeBackAt(branch, *target, windowIsWholeFile, sessionId);
            if (there.needMoreHistory)
            {
                return Verdict(std::move(plan), ApiErrorRewindVerdict::NeedMoreHistory, L"the step under the error is not in the bytes read");
            }
            plan.continues = there.goesOn;
            plan.closedRows = there.closedRows;

            // The marker: Claude Code's own rewind line (its key order: type, lastPrompt, leafUuid, explicit,
            // sessionId), WITHOUT "rewound" — that flag would make the next resume treat the leaf as a
            // user's deliberate rewind and refuse to continue the turn. (Built by the helper both rewinds share.)
            plan.markerLine = there.closedRows > 0 ? std::move(there.lines) : BuildRewindMarkerLine(branch, target->uuid, sessionId, e->sessionId);
            if (plan.markerLine.empty())
            {
                return Verdict(std::move(plan), ApiErrorRewindVerdict::UnknownShape, L"the marker line could not be encoded");
            }
            plan.verdict = ApiErrorRewindVerdict::Rewind;
            return plan;
        }

        // ---- the USER-INTERRUPT planner (HOOKS.md "Interrupted turns") ---------------------------------------

        InterruptRewindPlan InterruptVerdict(InterruptRewindPlan plan, InterruptRewindVerdict v, std::wstring reason)
        {
            plan.verdict = v;
            plan.reason = std::move(reason);
            return plan;
        }

        // Is `row` a user interrupt row (its whole text one of Claude Code's two interrupt markers)?
        bool IsInterruptRow(const Row& row) noexcept
        {
            return row.type == L"user" && (row.text == kInterruptMarker || row.text == kInterruptMarkerToolUse);
        }

        // Would Claude Code's classifier CONTINUE a turn whose tail is the tool-result row `target`? Not when every
        // result is a rejection (SMt), when the abort backgrounded the tool (wMt), or when a tool result of the same
        // batch — between `target` and the reply that made the calls — carries toolDenialEndsTurn (bMt walks from
        // the tail up to the previous assistant row).
        //   target — the tool-result row.
        //   stepUp — () -> const Row*: the next row up, starting with the one above `target`; nullptr ends the walk (it must end one
        //            day, a parent cycle included). The interrupt planner steps up the parents; the classifier steps up the loaded
        //            conversation, where the results of calls made in parallel stand between `target` and the reply although they
        //            are not its parents.
        //   why    — receives the reason when the answer is no.
        // Returns true when the turn would be continued. Throws std::bad_alloc only.
        template<typename StepUp>
        bool ToolResultContinues(const Row& target, StepUp&& stepUp, std::wstring& why)
        {
            if (target.allResultsRejected)
            {
                why = L"denied tool result";
                return false;
            }
            if (target.backgroundedByTurnAbort)
            {
                why = L"backgrounded tool result";
                return false;
            }
            // Up to the reply that made the calls: the batch ends there.
            for (const Row* cur = &target; cur && cur->type != L"assistant"; cur = stepUp())
            {
                if (cur->type == L"user" && cur->toolResult && cur->toolDenialEndsTurn)
                {
                    why = L"denied tool result";
                    return false;
                }
            }
            return true;
        }

        InterruptRewindPlan PlanInterruptImpl(std::string_view tailUtf8, bool windowIsWholeFile, std::wstring_view sessionId)
        {
            InterruptRewindPlan plan;
            if (tailUtf8.empty())
            {
                return plan; // an empty transcript ends in nothing
            }
            // The fast exit FIRST, like the API-error planner's: a window holding no interrupt row cannot end in
            // one — the common restart (a session at rest after a finished turn) stops at one byte scan.
            if (tailUtf8.find(kInterruptNeedle) == std::string_view::npos)
            {
                if (windowIsWholeFile || HoldsAssistantRow(tailUtf8))
                {
                    return plan;
                }
                return InterruptVerdict(std::move(plan), InterruptRewindVerdict::NeedMoreHistory, L"no reply in the bytes read");
            }
            if (tailUtf8.back() != '\n')
            {
                return InterruptVerdict(std::move(plan), InterruptRewindVerdict::TornTail, L"the transcript does not end with a newline (a write is in progress, or one was cut off)");
            }

            BranchParse branch;
            ParseBranch(tailUtf8, windowIsWholeFile, branch);
            switch (branch.status)
            {
            case BranchParse::Status::Ok:
                break;
            case BranchParse::Status::NoRows:
                return InterruptVerdict(std::move(plan), windowIsWholeFile ? InterruptRewindVerdict::NotApplicable : InterruptRewindVerdict::NeedMoreHistory, L"no conversation rows in the bytes read");
            case BranchParse::Status::Cleared:
                return InterruptVerdict(std::move(plan), InterruptRewindVerdict::NotApplicable, L"the conversation was cleared to empty");
            case BranchParse::Status::MarkerOutsideWindow:
                return InterruptVerdict(std::move(plan), InterruptRewindVerdict::NeedMoreHistory, L"the active-leaf marker names a row older than the bytes read");
            case BranchParse::Status::NoMessage:
                return InterruptVerdict(std::move(plan), InterruptRewindVerdict::NotApplicable, L"no message on the active branch");
            case BranchParse::Status::LeftWindow:
                return InterruptVerdict(std::move(plan), windowIsWholeFile ? InterruptRewindVerdict::NotApplicable : InterruptRewindVerdict::NeedMoreHistory, L"the active branch leaves the bytes read before a message");
            }
            const auto& rows = branch.rows;
            const auto& byUuid = branch.byUuid;
            // The branch's REAL end (THE ASIDES, ApiErrorRewind.h): 5e141ead's Esc was followed by "/login" -> "Login
            // interrupted" and, after its first restart, Claude Code's "Background shell command didn't finish …" notice — none
            // a request to the model, so the interrupt is still the turn's end, and the take-back moves them onto the dead
            // branch with it.
            const BranchEnd end = WalkBranchEndPastAsides(branch);
            if (end.status == BranchEnd::Status::NoMessage)
            {
                return InterruptVerdict(std::move(plan), InterruptRewindVerdict::NotApplicable, L"no message on the active branch");
            }
            if (end.status == BranchEnd::Status::LeftWindow)
            {
                return InterruptVerdict(std::move(plan), windowIsWholeFile ? InterruptRewindVerdict::NotApplicable : InterruptRewindVerdict::NeedMoreHistory, L"the active branch leaves the bytes read before a message");
            }
            const Row* e = &rows[end.messageIndex];
            if (!IsInterruptRow(*e))
            {
                return plan; // NotApplicable: the active branch ends in something else (the usual case)
            }
            if (e->interruptedByShutdown)
            {
                // Claude Code wrote this interrupt itself while shutting down (a Restart, an app close): its resume
                // CONTINUES such a turn by itself (2.1.291's _Mt) — nothing to take back, nothing to ask.
                return InterruptVerdict(std::move(plan), InterruptRewindVerdict::NotApplicable, L"a shutdown interrupted the turn, not the user \x2014 Claude Code continues it by itself");
            }
            plan.interruptUuid = e->uuid;
            plan.interruptTimestamp = e->timestamp;
            plan.duringToolUse = e->text == kInterruptMarkerToolUse;
            plan.asideRows = end.asideRows;
            plan.asides = end.asides;
            for (const auto& r : rows)
            {
                if (r.order > e->order)
                {
                    // A message written after the Esc went on with the conversation — unless it is an aside (THE ASIDES): a
                    // command beside it, a `!` line, a resume's notice, none of which the model was asked about.
                    if ((r.type == L"user" || r.type == L"assistant") && !IsAsideRow(branch, r))
                    {
                        return InterruptVerdict(std::move(plan), InterruptRewindVerdict::NotApplicable, L"the conversation went on after the interrupt");
                    }
                    ++plan.rowsAfterInterrupt;
                }
            }

            // Up from the interrupt row to the user row below the interrupted reply (the probe-measured shapes,
            // HOOKS.md "Interrupted turns"): the reply's own rows (one message id), bookkeeping rows, transient
            // API-error rows, Claude Code's own "Continue from where you left off." rows, asides typed DURING the
            // turn (unless a reply sits right above them: then the reply below them answered them, and the walk
            // stops at the lowest of them) and — for an Esc during a tool call — the cut batch's results between
            // the interrupt and the reply.
            std::wstring partialMessageId;
            bool sawPartial = false;
            const Row* cur = e;
            const Row* target = nullptr;
            const Row* answeredAside = nullptr; // the lowest aside met since the last row of the interrupted reply
            for (size_t guard = 0; guard <= rows.size() && !target; ++guard)
            {
                if (cur->parent.empty())
                {
                    if (answeredAside)
                    {
                        // The conversation BEGAN with the asides (nothing above them): the interrupted reply answered them, like
                        // a reply above them would say — the lowest is the target.
                        target = answeredAside;
                        break;
                    }
                    return InterruptVerdict(std::move(plan), InterruptRewindVerdict::UnknownShape, L"no user row above the interrupt");
                }
                const auto it = byUuid.find(cur->parent);
                if (it == byUuid.end())
                {
                    return InterruptVerdict(std::move(plan), windowIsWholeFile ? InterruptRewindVerdict::UnknownShape : InterruptRewindVerdict::NeedMoreHistory, L"the rows above the interrupt leave the bytes read before a user row");
                }
                cur = &rows[it->second];
                if (IsBookkeepingType(cur->type))
                {
                    continue; // hook attachments, the prompt snapshot, turn bookkeeping
                }
                if (cur->type == L"assistant")
                {
                    if (answeredAside && !AsidesInsideOneResponse(*cur, sawPartial, partialMessageId))
                    {
                        // A reply right above the asides: the turn below grew FROM them (a reply to a `!` line), so stepping on
                        // would take an older, finished reply back. The lowest aside is where the interrupted turn began.
                        target = answeredAside;
                        break;
                    }
                    answeredAside = nullptr; // typed while this same reply streamed: the walk goes on through it
                    if (cur->apiError)
                    {
                        if (cur->refusalClass)
                        {
                            // A refused request is a FINISHED turn to Claude Code; resending it would repeat
                            // what Anthropic refused (the API-error rewind's rule).
                            return InterruptVerdict(std::move(plan), InterruptRewindVerdict::UnknownShape, L"a refused response sits above the interrupt");
                        }
                        ++plan.errorRows; // a retried request the Esc ended
                        continue;
                    }
                    if (sawPartial && !partialMessageId.empty() && !cur->messageId.empty() && cur->messageId != partialMessageId)
                    {
                        return InterruptVerdict(std::move(plan), InterruptRewindVerdict::UnknownShape, L"two different replies sit above the interrupt with no user row between them");
                    }
                    if (!sawPartial || partialMessageId.empty())
                    {
                        partialMessageId = cur->messageId;
                    }
                    sawPartial = true;
                    ++plan.partialRows;
                    continue;
                }
                if (cur->type == L"user")
                {
                    if (IsContinuationRow(*cur))
                    {
                        // A resume's (or a fork's) own continuation that the Esc then stopped: rewind past it, so
                        // the next resume makes a fresh one instead of resting on a meta row it never continues.
                        ++plan.resumePromptRows;
                        continue;
                    }
                    if (plan.duringToolUse && !sawPartial && cur->toolResult)
                    {
                        // The results Claude Code wrote for the calls the Esc cut ("doesn't want to proceed"), and
                        // any call of the same batch that finished: the rewind re-does the whole step.
                        ++plan.discardedResults;
                        continue;
                    }
                    if (IsAsideRow(branch, *cur))
                    {
                        // Something the user ran while the turn ran (a /model during the reply): it goes onto the dead branch
                        // with the interrupt, and the walk goes on to the turn's own user row (unless a reply above it says
                        // the turn grew from it).
                        ++plan.asideRows;
                        if (!answeredAside)
                        {
                            answeredAside = cur;
                        }
                        continue;
                    }
                    if (IsInterruptRow(*cur))
                    {
                        return InterruptVerdict(std::move(plan), InterruptRewindVerdict::UnknownShape, L"an earlier interrupt sits above this one");
                    }
                    target = cur;
                }
            }
            if (!target)
            {
                return InterruptVerdict(std::move(plan), InterruptRewindVerdict::UnknownShape, L"the walk above the interrupt did not end (a parent cycle)");
            }

            plan.targetUuid = target->uuid;
            if (target->toolResult)
            {
                std::wstring why;
                const Row* step = target;
                size_t steps = 0;
                const auto parentUp = [&]() -> const Row* {
                    const auto it = byUuid.find(step->parent);
                    step = (it == byUuid.end() || ++steps > rows.size()) ? nullptr : &rows[it->second]; // the count ends a parent cycle
                    return step;
                };
                plan.targetKind = ToolResultContinues(*target, parentUp, why) ? std::wstring{ L"tool result" } : why;
            }
            else if (target->compactSummary)
            {
                plan.targetKind = L"compact summary";
            }
            else if (target->isMeta)
            {
                plan.targetKind = L"meta";
            }
            else if (target->localCommand)
            {
                plan.targetKind = L"local command";
            }
            else if (target->queuedTaskNotification)
            {
                // A transcript-only notice as the target (only as an aside a reply sat on — never seen in the corpus): Claude Code
                // steps over such a row from a tail and judges the row above it, so a take-back landing here promises nothing.
                plan.targetKind = L"task notification";
            }
            else
            {
                plan.targetKind = L"prompt";
                plan.targetText = FirstLineCapped(target->text, 160);
            }
            // The kind names the row; whether a resume goes on from it is the classifier's to say (the API-error planner's rule: a
            // skill's text is a meta row the turn goes on from).
            auto there = EndTakeBackAt(branch, *target, windowIsWholeFile, sessionId);
            if (there.needMoreHistory)
            {
                return InterruptVerdict(std::move(plan), InterruptRewindVerdict::NeedMoreHistory, L"the step under the interrupt is not in the bytes read");
            }
            if (!there.goesOn)
            {
                return InterruptVerdict(std::move(plan), InterruptRewindVerdict::WouldNotContinue, L"Claude Code does not continue a turn that stops at a " + plan.targetKind + L" \x2014 a rewind would only hide the interrupted reply");
            }

            plan.closedRows = there.closedRows;
            plan.markerLine = there.closedRows > 0 ? std::move(there.lines) : BuildRewindMarkerLine(branch, target->uuid, sessionId, e->sessionId);
            if (plan.markerLine.empty())
            {
                return InterruptVerdict(std::move(plan), InterruptRewindVerdict::UnknownShape, L"the marker line could not be encoded");
            }
            plan.verdict = InterruptRewindVerdict::Rewind;
            return plan;
        }

        // ---- the RESUME CLASSIFIER (2.1.291's bfo, mirrored — ApiErrorRewind.h; its rules for a dropped call, a thinking-only
        // row, a `!` line and a skill's text follow 2.1.322's n_n and were measured on 2.1.322 and 2.1.355 on 2026-12-24) ------

        ResumeContinuationPlan ContinuationVerdict(ResumeContinuation v, std::wstring tailKind, std::wstring reason)
        {
            ResumeContinuationPlan plan;
            plan.verdict = v;
            plan.tailKind = std::move(tailKind);
            plan.reason = std::move(reason);
            return plan;
        }

        // Would a resume go on with the turn, in either of Claude Code's two ways?
        //   p — a classifier's answer.
        // Returns true for ContinuesTurn and ResendsPrompt. Never throws.
        bool GoesOn(const ResumeContinuationPlan& p) noexcept
        {
            return p.verdict == ResumeContinuation::ContinuesTurn || p.verdict == ResumeContinuation::ResendsPrompt;
        }

        // Is `row` a thinking-only row Claude Code's loader throws away (2.1.322's vCo): no other row of its response holds
        // anything but thinking? Such a row is what a response leaves behind when it was cut before its text or its call, and the
        // classifier never sees it. A row with no message id has no response to belong to and goes too.
        //   rows — the parse's rows.
        //   row  — any row.
        // Returns true for such an orphan. Never throws.
        bool IsOrphanThinking(const std::vector<Row>& rows, const Row& row) noexcept
        {
            if (row.type != L"assistant" || !row.thinkingOnly || row.apiError)
            {
                return false;
            }
            if (row.messageId.empty())
            {
                return true;
            }
            for (const auto& other : rows)
            {
                if (other.type == L"assistant" && !other.thinkingOnly && other.messageId == row.messageId)
                {
                    return false; // its response said or called something: the thinking belongs to it
                }
            }
            return true;
        }

        // ---- the conversation as Claude Code's LOADER builds it (read in 2.1.322's bundle: A7t, pWo, mye and dWo; measured on it and
        // on 2.1.355, 2026-12-24) ----------------------------------------------------------------------------------------------------
        //
        // A resume judges the end of THIS list, not of the chain of parents. The loader goes from the active leaf's message up to the
        // root and then PUTS BACK rows that hang beside that chain:
        //   * the other rows of every response on the chain (calls made in parallel) and their results;
        //   * the SIDE rows (an attachment, a system row, a meta user row) that hang from a response that called a tool, from its
        //     results, or from a side row of its batch, when nothing but side rows hangs below them, one under another, to a dead end;
        //   * every bookkeeping row below the leaf's message.
        // That is how a "Continue from where you left off." row nobody answered comes back to the END of the conversation, whatever row
        // a last-prompt line names, and why THE BURIED TURN (ApiErrorRewind.h) needs more than such a line. Three of the loader's
        // steps are left out, because none of them moves the end: a result found by its call's id instead of its parent, the rows a
        // user's own rewind cut, the regrouping of a response whose rows were split.

        // "No such row", for every index into BranchParse::rows below.
        constexpr size_t kNoRow = static_cast<size_t>(-1);

        // Who hangs from whom, as the loader sees it: built once per parse, asked by every question about it.
        struct RowLinks
        {
            std::vector<size_t> parent; // the row it hangs from, with `progress` rows stepped over (the loader drops those and hangs what is below them one higher); kNoRow: a root, or a parent that is not in the bytes read
            std::vector<size_t> firstChild; // the first row that hangs from it, in file order; kNoRow: a dead end
            std::vector<size_t> nextSibling; // the next row that hangs from the same parent, in file order; kNoRow: the last one
            std::unordered_map<std::wstring, std::vector<size_t>> responses; // message.id -> the rows of that API response, in file order
        };

        // Index a parse for the loader's questions.
        //   b — a parse that holds rows.
        // Returns the links. Of a row written twice only the last copy hangs from anything (Claude Code's map keeps one row per uuid).
        // Throws std::bad_alloc only.
        RowLinks BuildRowLinks(const BranchParse& b)
        {
            const auto& rows = b.rows;
            RowLinks links;
            links.parent.assign(rows.size(), kNoRow);
            links.firstChild.assign(rows.size(), kNoRow);
            links.nextSibling.assign(rows.size(), kNoRow);
            const auto isCurrent = [&](size_t i) { return b.byUuid.at(rows[i].uuid) == i; };
            // From the last row to the first, each put at the head of its parent's list: the lists then read in file order.
            for (size_t i = rows.size(); i-- > 0;)
            {
                auto up = b.byUuid.find(rows[i].parent);
                for (size_t guard = 0; up != b.byUuid.end() && rows[up->second].type == L"progress" && guard <= rows.size(); ++guard)
                {
                    up = b.byUuid.find(rows[up->second].parent);
                }
                if (up == b.byUuid.end())
                {
                    continue;
                }
                links.parent[i] = up->second;
                if (rows[i].type != L"progress" && isCurrent(i))
                {
                    links.nextSibling[i] = links.firstChild[up->second];
                    links.firstChild[up->second] = i;
                }
            }
            for (size_t i = 0; i < rows.size(); ++i)
            {
                if (rows[i].type == L"assistant" && !rows[i].messageId.empty() && isCurrent(i))
                {
                    links.responses[rows[i].messageId].push_back(i);
                }
            }
            return links;
        }

        // Is `row` a SIDE row: one the loader may put back by itself (its LF)? An attachment, a system row that is no compaction
        // boundary, a meta user row that carries no tool result. Claude Code's own continuation row is one, and so is the text a skill
        // adds; a prompt, a result and every assistant row are not.
        //   row — any row.
        // Returns true for a side row. Never throws.
        bool IsSideRow(const Row& row) noexcept
        {
            if (row.type == L"system")
            {
                return !row.compactBoundary;
            }
            return row.type == L"attachment" || (row.type == L"user" && row.isMeta && !row.toolResult);
        }

        // May `row` stand inside the batch of the response `messageId` (the loader's j_e)? A batch is that response's rows, its calls'
        // results and what Claude Code writes between them; a prompt, another response and a compaction end it.
        //   row       — a row below the response on the chain of parents.
        //   messageId — the response's message.id.
        // Returns true when the batch goes on through it. Never throws.
        bool JoinsBatch(const Row& row, const std::wstring& messageId) noexcept
        {
            if (row.type == L"assistant")
            {
                return row.messageId == messageId;
            }
            return row.type == L"user" ? (row.isMeta || row.toolResult) : !row.compactBoundary;
        }

        // The side rows the loader puts back from `first` down (its mye): `first` and what hangs below it, one row under another, to a
        // dead end.
        //   b / links — the parse and its links.
        //   first     — the topmost row of the chain (a child of a row of the conversation).
        //   inList    — per row: it is in the conversation already.
        //   closed    — rows that count as having two more rows under them: the notes of the buried turn's take-back, not written yet.
        // Returns the chain, top to bottom. EMPTY, so that none of it comes back, when one of its rows is in the conversation already,
        // is no side row, or has two rows below it that are not in the conversation. That last rule is what the take-back's two notes
        // use. Throws std::bad_alloc only.
        std::vector<size_t> SideChainFrom(const BranchParse& b, const RowLinks& links, size_t first, const std::vector<char>& inList, const std::vector<size_t>& closed)
        {
            std::vector<size_t> chain;
            for (size_t at = first; at != kNoRow;)
            {
                // The length bound is the guard against a row that hangs from itself.
                if (inList[at] || !IsSideRow(b.rows[at]) || chain.size() > b.rows.size() || std::find(closed.begin(), closed.end(), at) != closed.end())
                {
                    return {};
                }
                chain.push_back(at);
                size_t below = kNoRow;
                for (size_t k = links.firstChild[at]; k != kNoRow; k = links.nextSibling[k])
                {
                    if (inList[k])
                    {
                        continue;
                    }
                    if (below != kNoRow)
                    {
                        return {}; // two rows below it: the loader does not choose between them, it leaves the whole chain out
                    }
                    below = k;
                }
                at = below;
            }
            return chain;
        }

        // What LoadConversation built.
        struct LoadedConversation
        {
            std::vector<size_t> rows; // the conversation, oldest first (indices into BranchParse::rows)
            std::vector<char> onBranch; // per row of the parse: it stands on the leaf's own chain of parents. A row that is in `rows` without this mark was put back.
            bool noMessage{ false }; // no user or assistant row at or above the leaf: there is no conversation to judge
            bool cut{ false }; // the chain of parents leaves the bytes read
        };

        // Build the conversation the loader makes of a parse when `leaf` is the active leaf.
        //   b / links         — the parse and its links.
        //   leaf              — the row taken as the active leaf (any row; its message is the first user / assistant row at or above it).
        //   windowIsWholeFile — the bytes read start at byte 0 (else a missing parent means "older than the bytes").
        //   closed            — rows the take-back is about to close (SideChainFrom).
        // Returns the conversation. Throws std::bad_alloc only.
        LoadedConversation LoadConversation(const BranchParse& b, const RowLinks& links, size_t leaf, bool windowIsWholeFile, const std::vector<size_t>& closed)
        {
            const auto& rows = b.rows;
            LoadedConversation out;
            out.onBranch.assign(rows.size(), 0);
            const auto leavesTheBytes = [&](size_t i) { return !windowIsWholeFile && links.parent[i] == kNoRow && !rows[i].parent.empty(); };

            size_t message = leaf;
            for (size_t guard = 0; IsBookkeepingType(rows[message].type); ++guard)
            {
                if (links.parent[message] == kNoRow || guard > rows.size())
                {
                    out.noMessage = true;
                    out.cut = leavesTheBytes(message);
                    return out;
                }
                message = links.parent[message];
            }
            std::vector<size_t> chain;
            for (size_t i = message; i != kNoRow && !out.onBranch[i]; i = links.parent[i])
            {
                out.onBranch[i] = 1;
                chain.push_back(i);
            }
            std::reverse(chain.begin(), chain.end());
            out.cut = leavesTheBytes(chain.front());

            std::vector<size_t> place(rows.size(), kNoRow); // where a row of the chain stands in it
            for (size_t c = 0; c < chain.size(); ++c)
            {
                place[chain[c]] = c;
            }
            std::vector<char> inList = out.onBranch;

            // One entry per response on the chain that brings something back: the span of the chain its batch covers, the rows that are
            // merged into that span by file order, and the ones that go right after a side row of the chain they hang from.
            struct Batch
            {
                size_t first{ 0 };
                size_t end{ 0 };
                std::vector<size_t> putBack;
                std::unordered_map<size_t, std::vector<size_t>> after;
            };
            std::vector<Batch> batches;
            std::unordered_set<std::wstring> seen;
            for (size_t c = 0; c < chain.size(); ++c)
            {
                const Row& head = rows[chain[c]];
                if (head.type != L"assistant" || head.messageId.empty() || !seen.insert(head.messageId).second)
                {
                    continue;
                }
                const auto& response = links.responses.at(head.messageId);
                Batch batch;
                batch.first = c;
                batch.end = c + 1;
                bool calls = false;
                std::vector<size_t> own; // the response's rows and its calls' results: what side rows come back from
                for (const size_t r : response)
                {
                    calls = calls || rows[r].hasToolUse;
                    own.push_back(r);
                    for (size_t k = links.firstChild[r]; k != kNoRow; k = links.nextSibling[k])
                    {
                        if (rows[k].type == L"user" && rows[k].toolResult)
                        {
                            own.push_back(k);
                        }
                    }
                    if (place[r] != kNoRow && place[r] >= batch.end)
                    {
                        batch.end = place[r] + 1;
                    }
                }
                for (const size_t r : own)
                {
                    if (!inList[r])
                    {
                        inList[r] = 1;
                        batch.putBack.push_back(r);
                    }
                }
                while (batch.end < chain.size() && JoinsBatch(rows[chain[batch.end]], head.messageId))
                {
                    ++batch.end;
                }
                if (calls)
                {
                    const auto bringBack = [&](size_t above, std::vector<size_t>& to) {
                        for (size_t k = links.firstChild[above]; k != kNoRow; k = links.nextSibling[k])
                        {
                            for (const size_t side : SideChainFrom(b, links, k, inList, closed))
                            {
                                inList[side] = 1;
                                to.push_back(side);
                            }
                        }
                    };
                    for (const size_t r : own)
                    {
                        bringBack(r, batch.putBack);
                    }
                    for (size_t i = c + 1; i < batch.end; ++i)
                    {
                        if (IsSideRow(rows[chain[i]]))
                        {
                            std::vector<size_t> below;
                            bringBack(chain[i], below);
                            if (!below.empty())
                            {
                                batch.after.emplace(chain[i], std::move(below));
                            }
                        }
                    }
                }
                if (batch.putBack.empty() && batch.after.empty())
                {
                    continue;
                }
                // Two batches that overlap (a response whose rows are split by another one's) are merged as one span.
                if (!batches.empty() && batch.first < batches.back().end)
                {
                    Batch& last = batches.back();
                    last.end = std::max<size_t>(last.end, batch.end);
                    last.putBack.insert(last.putBack.end(), batch.putBack.begin(), batch.putBack.end());
                    for (auto& [above, below] : batch.after)
                    {
                        auto& to = last.after[above];
                        to.insert(to.end(), below.begin(), below.end());
                    }
                }
                else
                {
                    batches.push_back(std::move(batch));
                }
            }

            // The chain with each batch's rows put back in. A row's index is its place in the file, so the merge compares indices.
            size_t next = 0;
            for (auto& batch : batches)
            {
                std::sort(batch.putBack.begin(), batch.putBack.end());
                for (; next <= batch.first; ++next)
                {
                    out.rows.push_back(chain[next]);
                }
                size_t p = 0;
                for (; next < batch.end; ++next)
                {
                    for (; p < batch.putBack.size() && batch.putBack[p] < chain[next]; ++p)
                    {
                        out.rows.push_back(batch.putBack[p]);
                    }
                    out.rows.push_back(chain[next]);
                    if (const auto below = batch.after.find(chain[next]); below != batch.after.end())
                    {
                        out.rows.insert(out.rows.end(), below->second.begin(), below->second.end());
                    }
                }
                out.rows.insert(out.rows.end(), batch.putBack.begin() + static_cast<ptrdiff_t>(p), batch.putBack.end());
            }
            out.rows.insert(out.rows.end(), chain.begin() + static_cast<ptrdiff_t>(next), chain.end());

            // Last, what hangs below the message through bookkeeping rows alone (the loader sorts it by timestamp, which is file order).
            std::vector<size_t> below;
            std::vector<size_t> open{ message };
            while (!open.empty())
            {
                const size_t above = open.back();
                open.pop_back();
                for (size_t k = links.firstChild[above]; k != kNoRow; k = links.nextSibling[k])
                {
                    if (!inList[k] && IsBookkeepingType(rows[k].type))
                    {
                        inList[k] = 1;
                        below.push_back(k);
                        open.push_back(k);
                    }
                }
            }
            std::sort(below.begin(), below.end());
            out.rows.insert(out.rows.end(), below.begin(), below.end());
            return out;
        }

        // Does Claude Code ANSWER the `!` shell line whose output is the tail row? It does since at least 2.1.322 (its pRr): the
        // output is a request like a prompt, so a turn cut before the answer is continued, the output included. Only the older
        // form is not: the <local-command-caveat> row ("DO NOT respond to these messages") right above the line's input.
        // Measured on 2.1.322 and 2.1.355 (2026-12-24): [line, output] goes on, [caveat, line, output] waits.
        //   rows — the parse's rows.
        //   list — the loaded conversation.
        //   at   — the output row's place in it (Row::shellOutput).
        // Returns true when it is answered (also when the rows above it are not in the bytes read: no caveat was seen). Never
        // throws.
        bool ShellOutputIsAnswered(const std::vector<Row>& rows, const std::vector<size_t>& list, size_t at) noexcept
        {
            bool sawInput = false;
            while (at-- > 0)
            {
                const Row& above = rows[list[at]];
                if (IsBookkeepingType(above.type))
                {
                    continue;
                }
                if (!sawInput && above.shellLine && !above.shellOutput)
                {
                    sawInput = true; // the line itself: the row above it decides
                    continue;
                }
                return !(sawInput && above.localCommandCaveat);
            }
            return true;
        }

        // What the walk from the tail went past before it reached the deciding row: each changes what that row means.
        struct TailWalk
        {
            // A tool call with no result was dropped (Claude Code's "unresolved call"): the turn was plainly at work, so a row that
            // is nothing to go on with by itself (a meta row, a compaction summary, a local command) is continued after all.
            bool droppedCall{ false };
            std::wstring droppedTool; // the lowest dropped call's tool name (the questions say it runs again)
            // The responses a call was dropped from: Claude Code drops their text and thinking rows with the call (dropSiblingBlocks).
            std::unordered_set<std::wstring> droppedResponses;
            bool skippedQueued{ false }; // a transcript-only task notification (bfo's `h`)
            bool skippedError{ false }; // a transient API error: the prompt below it is continued, not sent again
            bool wentPastReply{ false }; // any assistant row at all: the tail row is then not the conversation's last message, and Claude Code's companion rule (ClassifyTail) asks for exactly that
        };

        // Does Claude Code's tail walk go past the assistant row `a`? A transient API error, a call with no result, the rest of
        // that call's response, and a thinking-only orphan: none of them ends a turn. Anything else is a reply.
        //   rows — the parse's rows.
        //   a    — an assistant row met on the walk; every row after it in the conversation was gone past already, so a call here has
        //          no result (a result would have been the tail).
        //   walk — updated with what this row was.
        // Returns true when the walk goes on. Throws std::bad_alloc only.
        bool TailWalkGoesPast(const std::vector<Row>& rows, const Row& a, TailWalk& walk)
        {
            if (a.apiError)
            {
                if (a.refusalClass)
                {
                    return false; // a refusal, a DLP denial, a safety block: a finished turn
                }
                walk.skippedError = true;
                walk.wentPastReply = true;
                return true;
            }
            if (a.hasToolUse)
            {
                // The loader drops the call and the turn continues from the row before its response, so a fork (a restart) runs
                // the call AGAIN.
                if (walk.droppedTool.empty())
                {
                    walk.droppedTool = a.toolUseName;
                }
                walk.droppedCall = true;
                walk.wentPastReply = true;
                if (!a.messageId.empty())
                {
                    walk.droppedResponses.insert(a.messageId);
                }
                return true;
            }
            if (!a.messageId.empty() && walk.droppedResponses.find(a.messageId) != walk.droppedResponses.end())
            {
                return true; // the dropped call's own text or thinking
            }
            if (!IsOrphanThinking(rows, a))
            {
                return false;
            }
            walk.wentPastReply = true;
            return true;
        }

        // The verdict for a USER row reached from the tail (bfo's `S` user branch when `viaAttachment` is false,
        // its attachment branch's user checks when true — the two differ for a meta row, a `!` line and a plain prompt).
        //   rows           — the parse's rows.
        //   list           — the loaded conversation.
        //   at             — the user row's place in it.
        //   viaAttachment  — the tail was an attachment above which this row was found.
        //   walk           — what was gone past on the way (a dropped call, a queued notification, an API error).
        // Returns the verdict (its droppedTool is the caller's). Throws std::bad_alloc only.
        ResumeContinuationPlan ClassifyUserTail(const std::vector<Row>& rows, const std::vector<size_t>& list, size_t at, bool viaAttachment, const TailWalk& walk)
        {
            const Row& s = rows[list[at]];
            if (s.compactSummary)
            {
                return walk.droppedCall ? ContinuationVerdict(ResumeContinuation::ContinuesTurn, L"compact summary", {}) :
                                          ContinuationVerdict(ResumeContinuation::None, L"compact summary", L"the branch ends at a compaction summary");
            }
            if (IsInterruptRow(s))
            {
                return s.interruptedByShutdown ? ContinuationVerdict(ResumeContinuation::ContinuesTurn, L"interrupt", {}) :
                                                 ContinuationVerdict(ResumeContinuation::None, L"interrupt", L"the user interrupted the turn");
            }
            if (s.shellLine && (viaAttachment || (s.shellOutput && ShellOutputIsAnswered(rows, list, at))))
            {
                return ContinuationVerdict(ResumeContinuation::ContinuesTurn, L"shell command", {}); // a `!` line whose answer was cut
            }
            if (s.localCommand)
            {
                return walk.droppedCall ? ContinuationVerdict(ResumeContinuation::ContinuesTurn, L"local command", {}) :
                                          ContinuationVerdict(ResumeContinuation::None, L"local command", L"the branch ends at a local command");
            }
            if (s.toolResult)
            {
                std::wstring why;
                size_t up = at;
                const auto rowAbove = [&]() -> const Row* { return up > 0 ? &rows[list[--up]] : nullptr; };
                if (!ToolResultContinues(s, rowAbove, why))
                {
                    return ContinuationVerdict(ResumeContinuation::None, why, L"the branch ends at a " + why);
                }
                return ContinuationVerdict(ResumeContinuation::ContinuesTurn, L"tool result", {});
            }
            if (viaAttachment)
            {
                // bfo's attachment branch has no meta / prompt case: anything else above an attachment tail is
                // continued as a turn.
                return ContinuationVerdict(ResumeContinuation::ContinuesTurn, s.isMeta ? L"meta" : L"prompt", {});
            }
            if (s.isMeta)
            {
                return walk.droppedCall ? ContinuationVerdict(ResumeContinuation::ContinuesTurn, L"meta", {}) :
                                          ContinuationVerdict(ResumeContinuation::None, L"meta", L"the branch ends at a meta row");
            }
            if (s.taskNotification)
            {
                return ContinuationVerdict(ResumeContinuation::ContinuesTurn, L"task notification", {});
            }
            if (walk.skippedQueued || walk.skippedError)
            {
                return ContinuationVerdict(ResumeContinuation::ContinuesTurn, L"prompt", {});
            }
            auto plan = ContinuationVerdict(ResumeContinuation::ResendsPrompt, L"prompt", {});
            plan.promptText = FirstLineCapped(s.text, 160);
            return plan;
        }

        // The classifier's walk over a loaded conversation: past what Claude Code's tail walk goes past (and past a call in flight,
        // which its loader drops), then a verdict on the row it stops at.
        //   rows      — the parse's rows.
        //   loaded    — the conversation.
        //   end       — how many of its rows count, from the oldest (all of them, but for the companion rule's second look).
        //   walk      — updated with what was gone past.
        //   decidedAt — receives the place in the conversation of the row that decided (kNoRow: the walk met none).
        // Returns the verdict (its droppedTool is the caller's). Throws std::bad_alloc only.
        ResumeContinuationPlan ClassifyTail(const std::vector<Row>& rows, const LoadedConversation& loaded, size_t end, TailWalk& walk, size_t& decidedAt)
        {
            const auto& list = loaded.rows;
            decidedAt = kNoRow;
            size_t at = end;
            for (; at > 0; --at)
            {
                const Row& r = rows[list[at - 1]];
                if (r.type == L"system" || r.type == L"progress")
                {
                    continue;
                }
                if (r.type == L"user" && r.queuedTaskNotification)
                {
                    walk.skippedQueued = true;
                    continue;
                }
                if (r.type == L"assistant" && TailWalkGoesPast(rows, r, walk))
                {
                    continue;
                }
                break;
            }
            if (at == 0)
            {
                if (loaded.cut)
                {
                    return ContinuationVerdict(ResumeContinuation::NeedMoreHistory, {}, L"the tail's walk left the bytes read");
                }
                // A conversation that began with the dropped call's response: "unresolved call" to Claude Code, so it goes on.
                return walk.droppedCall ? ContinuationVerdict(ResumeContinuation::ContinuesTurn, L"tool call", {}) :
                                          ContinuationVerdict(ResumeContinuation::None, L"empty", L"nothing on the branch above the tail");
            }
            decidedAt = at - 1;
            const Row& s = rows[list[decidedAt]];
            if (s.type == L"assistant")
            {
                return ContinuationVerdict(ResumeContinuation::None, L"reply", L"the turn ended with a reply");
            }
            if (s.type == L"user")
            {
                if (s.companion && s.isMeta && !s.localCommand && !walk.droppedCall && !walk.wentPastReply)
                {
                    // The text a skill (or a slash command) added to the turn, with nothing after it: 2.1.322 and later judge the
                    // result or the prompt it belongs to (its yRr). A reply in between means that it belongs to nothing open.
                    bool belongsNowhere = false;
                    for (size_t above = decidedAt; !belongsNowhere && above-- > 0;)
                    {
                        const Row& r = rows[list[above]];
                        if (r.type == L"user" && (r.toolResult || !r.companion))
                        {
                            auto plan = ClassifyTail(rows, loaded, above + 1, walk, decidedAt);
                            if (plan.verdict == ResumeContinuation::ResendsPrompt)
                            {
                                plan = ContinuationVerdict(ResumeContinuation::ContinuesTurn, plan.tailKind, {}); // the text is part of the turn already: it goes on, nothing is sent again
                            }
                            return plan;
                        }
                        belongsNowhere = r.type == L"assistant" || (r.type == L"user" && !r.isMeta);
                    }
                    if (!belongsNowhere && loaded.cut)
                    {
                        return ContinuationVerdict(ResumeContinuation::NeedMoreHistory, {}, L"the tail's walk left the bytes read");
                    }
                }
                return ClassifyUserTail(rows, list, decidedAt, false, walk);
            }
            // An attachment tail: bfo's attachment branch walks up past bookkeeping
            // to the first message. A reply there means the turn had finished (an API-error reply included:
            // a refusal is complete, and a transient error above an attachment tail is a finished retry).
            size_t up = decidedAt;
            for (; up > 0; --up)
            {
                const Row& r = rows[list[up - 1]];
                if (r.type == L"user" && r.queuedTaskNotification)
                {
                    walk.skippedQueued = true;
                    continue;
                }
                if (IsBookkeepingType(r.type) || (r.type == L"assistant" && TailWalkGoesPast(rows, r, walk)))
                {
                    continue;
                }
                break;
            }
            if (up == 0)
            {
                return loaded.cut ? ContinuationVerdict(ResumeContinuation::NeedMoreHistory, {}, L"the tail's walk left the bytes read") :
                                    ContinuationVerdict(ResumeContinuation::ContinuesTurn, L"attachment", {});
            }
            decidedAt = up - 1;
            if (rows[list[decidedAt]].type == L"assistant")
            {
                return ContinuationVerdict(ResumeContinuation::None, L"reply", L"the turn ended with a reply");
            }
            return ClassifyUserTail(rows, list, decidedAt, true, walk);
        }

        // Are the bytes read enough to know what the loader puts back below the row at `at`? Only when the response its batch belongs to
        // begins in them, or when a prompt says that no batch reaches it: the rows that hang from a response are found through it.
        //   rows — the parse's rows.
        //   list — a loaded conversation whose chain of parents leaves the bytes read.
        //   at   — the place of the row that decided.
        // Returns false when a larger window must be read first. Never throws.
        bool BatchBeginsInBytes(const std::vector<Row>& rows, const std::vector<size_t>& list, size_t at) noexcept
        {
            const Row* response = nullptr;
            for (size_t i = at + 1; i-- > 0;)
            {
                const Row& r = rows[list[i]];
                if (response)
                {
                    if (r.type != L"assistant" || r.messageId != response->messageId)
                    {
                        return true; // the row above the response
                    }
                }
                else if (r.type == L"assistant")
                {
                    response = &r;
                }
                else if (r.type == L"user" && !r.isMeta && !r.toolResult)
                {
                    return true;
                }
            }
            return false;
        }

        // The classifier for ANY row taken as the active leaf, the way a last-prompt line would name it: the conversation the loader
        // builds from there (LoadConversation), then the verdict on its end. The classifier asks it about the leaf; the buried-turn
        // planner about the rows above what hides the turn.
        //   branch            — a parse whose status is Ok.
        //   links             — its links.
        //   leaf              — the row taken as the leaf.
        //   windowIsWholeFile — the bytes read start at byte 0 (else a walk that leaves them asks for more history).
        //   closed            — rows the take-back is about to close (SideChainFrom); empty for the file as it is.
        //   putBackStop       — optional: receives the row that decided when the loader had PUT IT BACK (kNoRow otherwise): a row of
        //                       that kind can be closed, one on the leaf's own branch cannot.
        // Returns the plan. Throws std::bad_alloc only.
        ResumeContinuationPlan ClassifyFrom(const BranchParse& branch, const RowLinks& links, size_t leaf, bool windowIsWholeFile, const std::vector<size_t>& closed = {}, size_t* putBackStop = nullptr)
        {
            if (putBackStop)
            {
                *putBackStop = kNoRow;
            }
            const auto loaded = LoadConversation(branch, links, leaf, windowIsWholeFile, closed);
            if (loaded.noMessage)
            {
                return loaded.cut ? ContinuationVerdict(ResumeContinuation::NeedMoreHistory, {}, L"the tail's walk left the bytes read") :
                                    ContinuationVerdict(ResumeContinuation::None, L"empty", L"no message on the active branch");
            }
            TailWalk walk;
            size_t decidedAt = kNoRow;
            auto plan = ClassifyTail(branch.rows, loaded, loaded.rows.size(), walk, decidedAt);
            if (GoesOn(plan))
            {
                if (loaded.cut && decidedAt != kNoRow && !BatchBeginsInBytes(branch.rows, loaded.rows, decidedAt))
                {
                    return ContinuationVerdict(ResumeContinuation::NeedMoreHistory, {}, L"the call above the tail is not in the bytes read");
                }
                plan.droppedTool = walk.droppedTool;
            }
            if (putBackStop && decidedAt != kNoRow && !loaded.onBranch[loaded.rows[decidedAt]])
            {
                *putBackStop = loaded.rows[decidedAt];
            }
            return plan;
        }

        ResumeContinuationPlan ClassifyImpl(std::string_view tailUtf8, bool windowIsWholeFile)
        {
            if (tailUtf8.empty())
            {
                return ContinuationVerdict(ResumeContinuation::None, L"empty", L"an empty transcript");
            }
            BranchParse branch;
            ParseBranch(tailUtf8, windowIsWholeFile, branch);
            switch (branch.status)
            {
            case BranchParse::Status::Ok:
                break;
            case BranchParse::Status::NoRows:
                return windowIsWholeFile ? ContinuationVerdict(ResumeContinuation::None, L"empty", L"no conversation rows in the bytes read") :
                                           ContinuationVerdict(ResumeContinuation::NeedMoreHistory, {}, L"no conversation rows in the bytes read");
            case BranchParse::Status::Cleared:
                return ContinuationVerdict(ResumeContinuation::None, L"empty", L"the conversation was cleared to empty");
            case BranchParse::Status::MarkerOutsideWindow:
                return ContinuationVerdict(ResumeContinuation::NeedMoreHistory, {}, L"the active-leaf marker names a row older than the bytes read");
            case BranchParse::Status::NoMessage:
                return ContinuationVerdict(ResumeContinuation::None, L"empty", L"no message on the active branch");
            case BranchParse::Status::LeftWindow:
                return windowIsWholeFile ? ContinuationVerdict(ResumeContinuation::None, L"empty", L"the active branch has no message") :
                                           ContinuationVerdict(ResumeContinuation::NeedMoreHistory, {}, L"the active branch leaves the bytes read before a message");
            }
            if (branch.leafRewound)
            {
                return ContinuationVerdict(ResumeContinuation::None, L"rewound", L"the user rewound the conversation here (Claude Code continues nothing after its own rewind)");
            }
            return ClassifyFrom(branch, BuildRowLinks(branch), branch.leafIndex, windowIsWholeFile);
        }

        // ---- the BURIED-TURN planner (HOOKS.md "Interrupted turns", situation D; ApiErrorRewind.h's THE BURIED TURN) ----------

        // The classifier's answer for `leaf` as the active leaf once every row is closed that the loader would put back at the end of
        // the conversation and wait at. Only rows nobody was asked anything in are closed (Claude Code's own continuation, the asides);
        // the first other row there is a real end.
        //   branch / links    — the parse and its links.
        //   leaf              — the row the take-back would point at.
        //   windowIsWholeFile — the bytes read start at byte 0.
        //   toClose           — in: rows closed whatever the loader does with them; out: with the ones this answer needs, in no order.
        // Returns the answer. Throws std::bad_alloc only.
        ResumeContinuationPlan GoOnFrom(const BranchParse& branch, const RowLinks& links, size_t leaf, bool windowIsWholeFile, std::vector<size_t>& toClose)
        {
            for (;;)
            {
                size_t putBack = kNoRow;
                auto then = ClassifyFrom(branch, links, leaf, windowIsWholeFile, toClose, &putBack);
                if (then.verdict != ResumeContinuation::None || putBack == kNoRow || !(IsContinuationRow(branch.rows[putBack]) || IsAsideRow(branch, branch.rows[putBack])))
                {
                    return then;
                }
                if (std::find(toClose.begin(), toClose.end(), putBack) != toClose.end())
                {
                    return then; // closed already, and there again: the mirror contradicts itself. "It waits" is the answer that writes nothing, and the loop ends
                }
                toClose.push_back(putBack);
            }
        }

        // What the two rows under a CLOSED row say. Nobody sees them as a rule: the row they hang from is no longer part of the loaded
        // conversation, and neither are they. Where the conversation does go on from that row (a fork's source whose claude still stood
        // there), they show as two dim lines and never reach the model. So the words are plain, and true in both cases.
        constexpr std::wstring_view kClosedRowNote = L"Agentmaster: nothing had answered the row above when the turn was taken up again from the step before it.";
        constexpr std::wstring_view kClosedRowSecondNote = L"Agentmaster: this second note keeps Claude Code from putting that row back at the end of the conversation.";

        BuriedTurnPlan BuriedVerdict(BuriedTurnPlan plan, BuriedTurnVerdict v, std::wstring reason)
        {
            plan.verdict = v;
            plan.reason = std::move(reason);
            return plan;
        }

        // The call with no result that Claude Code's loader dropped before it wrote the continuation row `c`: the newest one whose
        // response hangs from the row `c` hangs from. It is needed where ONLY that call made Claude Code go on (the row above it is
        // a meta row, a compaction summary or a local command: a turn that a skill's text started, or the first step after a
        // compaction). The continuation row does not hang from the call, so on its own branch nothing says the turn was at work;
        // the call taken as the leaf says it again (measured on 2.1.322 and 2.1.355, 2026-12-24).
        //   b     — the parse.
        //   above — the row `c` hangs from.
        //   c     — the continuation row.
        // Returns the call's index in the parse's rows, kNoRow when there is none. Never throws.
        size_t DroppedCallBeside(const BranchParse& b, const Row& above, const Row& c) noexcept
        {
            for (size_t i = b.rows.size(); i-- > 0;)
            {
                const Row& call = b.rows[i];
                if (call.order >= c.order)
                {
                    continue;
                }
                if (call.order <= above.order)
                {
                    break; // everything further up is older than the row the call would hang from
                }
                if (call.type != L"assistant" || !call.hasToolUse || call.apiError)
                {
                    continue;
                }
                // Up through the other rows of the call's response (its thinking, its text) to the row above it.
                const Row* cur = &call;
                for (size_t guard = 0; guard <= b.rows.size(); ++guard)
                {
                    if (cur->parent == above.uuid)
                    {
                        return i;
                    }
                    const auto up = b.byUuid.find(cur->parent);
                    if (up == b.byUuid.end())
                    {
                        break;
                    }
                    cur = &b.rows[up->second];
                    if (cur->type != L"assistant" || cur->messageId.empty() || cur->messageId != call.messageId)
                    {
                        break;
                    }
                }
            }
            return kNoRow;
        }

        // One note under a closed row: an ordinary `system` / `informational` row, the kind Claude Code writes for its own notices, with
        // the members and the order 2.1.355 gives them.
        //   b             — the parse.
        //   closed        — the row it hangs from, whose session facts (cwd, version, git branch, …) it copies.
        //   text          — what it says.
        //   sessionId     — the conversation id; empty takes the closed row's own.
        //   uuid          — the note's new uuid.
        //   timestamp     — the note's timestamp ("2026-12-24T18:53:44.130Z").
        // Returns the UTF-8 line without a line break; empty when it could not be encoded. Throws std::bad_alloc only.
        std::string BuildClosingNote(const BranchParse& b, const Row& closed, std::wstring_view text, std::wstring_view sessionId, const std::wstring& uuid, std::wstring_view timestamp)
        {
            const auto source = json::Parse(std::wstring_view{ b.text }.substr(closed.lineAt, closed.lineLen));
            auto note = json::Value::MkObj();
            const auto copy = [&](const wchar_t* key) {
                if (source && source->type == json::Value::Type::Obj)
                {
                    if (const auto* v = source->Find(key); v && v->type == json::Value::Type::Str)
                    {
                        note.Set(key, *v);
                    }
                }
            };
            note.Set(L"parentUuid", json::Value::MkStr(closed.uuid));
            note.Set(L"isSidechain", json::Value::MkBool(false));
            note.Set(L"type", json::Value::MkStr(L"system"));
            note.Set(L"subtype", json::Value::MkStr(L"informational"));
            note.Set(L"content", json::Value::MkStr(std::wstring{ text }));
            note.Set(L"isMeta", json::Value::MkBool(false));
            note.Set(L"timestamp", json::Value::MkStr(std::wstring{ timestamp }));
            note.Set(L"uuid", json::Value::MkStr(uuid));
            note.Set(L"level", json::Value::MkStr(L"info"));
            copy(L"userType");
            copy(L"entrypoint");
            copy(L"cwd");
            const std::wstring sid = !sessionId.empty() ? std::wstring{ sessionId } : closed.sessionId;
            if (!sid.empty())
            {
                note.Set(L"sessionId", json::Value::MkStr(sid));
            }
            copy(L"version");
            copy(L"gitBranch");
            copy(L"slug");
            return WideToUtf8(json::Dump(note));
        }

        // The lines of the take-back: two notes under every row that is closed, then the marker the older rewinds write.
        //   ⚠ TWO notes: the loader puts a dead-end row back when at most one row hangs from it (SideChainFrom), so one note changes
        //   nothing (measured: with one the resume waits, with two it goes on).
        //   ⚠ The marker comes last and is explicit: a row written after an explicit marker ends its hold, and without a marker the
        //   leaf the dying or leaving claude named wins.
        //   b         — the parse.
        //   target    — the message the conversation is pointed back at.
        //   closed    — the rows to close (indices into the parse's rows), in file order; may be empty.
        //   sessionId — the conversation id for every line; empty takes the closed row's own (the marker: the target's).
        //   newUuid   — gives a new uuid for each note.
        //   timestamp — the notes' timestamp.
        // Returns the UTF-8 lines with one line break between them and none at the end; empty when one could not be made. Throws
        // std::bad_alloc, and whatever newUuid throws.
        std::string BuildBuriedTurnLines(const BranchParse& b, const Row& target, const std::vector<size_t>& closed, std::wstring_view sessionId, const std::function<std::wstring()>& newUuid, std::wstring_view timestamp)
        {
            std::string lines;
            for (const size_t c : closed)
            {
                for (const auto text : { kClosedRowNote, kClosedRowSecondNote })
                {
                    const std::wstring uuid = newUuid();
                    const std::string note = uuid.empty() ? std::string{} : BuildClosingNote(b, b.rows[c], text, sessionId, uuid, timestamp);
                    if (note.empty())
                    {
                        return {}; // a row with one note alone would come back: rather no line at all
                    }
                    lines += note + "\n";
                }
            }
            const std::string marker = BuildRewindMarkerLine(b, target.uuid, sessionId, target.sessionId);
            return marker.empty() ? std::string{} : lines + marker;
        }

        // Plan the take-back (PlanBuriedTurn's contract, without its catch).
        //   tailUtf8          — the bytes read.
        //   windowIsWholeFile — they start at byte 0.
        //   sessionId         — the conversation id for the lines.
        //   newUuid           — gives a new uuid for each note.
        //   timestamp         — the notes' timestamp.
        // Returns the plan. Throws std::bad_alloc, and whatever newUuid throws.
        BuriedTurnPlan PlanBuriedImpl(std::string_view tailUtf8, bool windowIsWholeFile, std::wstring_view sessionId, const std::function<std::wstring()>& newUuid, std::wstring_view timestamp)
        {
            BuriedTurnPlan plan;
            if (tailUtf8.empty())
            {
                return plan; // an empty transcript hides nothing
            }
            BranchParse branch;
            ParseBranch(tailUtf8, windowIsWholeFile, branch);
            const auto unlessWhole = windowIsWholeFile ? BuriedTurnVerdict::NotApplicable : BuriedTurnVerdict::NeedMoreHistory;
            switch (branch.status)
            {
            case BranchParse::Status::Ok:
                break;
            case BranchParse::Status::NoRows:
                return BuriedVerdict(std::move(plan), unlessWhole, L"no conversation rows in the bytes read");
            case BranchParse::Status::Cleared:
                return BuriedVerdict(std::move(plan), BuriedTurnVerdict::NotApplicable, L"the conversation was cleared to empty");
            case BranchParse::Status::MarkerOutsideWindow:
                return BuriedVerdict(std::move(plan), BuriedTurnVerdict::NeedMoreHistory, L"the active-leaf marker names a row older than the bytes read");
            case BranchParse::Status::NoMessage:
                return BuriedVerdict(std::move(plan), BuriedTurnVerdict::NotApplicable, L"no message on the active branch");
            case BranchParse::Status::LeftWindow:
                return BuriedVerdict(std::move(plan), unlessWhole, L"the active branch leaves the bytes read before a message");
            }
            if (branch.leafRewound)
            {
                return BuriedVerdict(std::move(plan), BuriedTurnVerdict::NotApplicable, L"the user rewound the conversation here");
            }
            const auto& rows = branch.rows;
            const RowLinks links = BuildRowLinks(branch);
            // Claude Code first: a tail it goes on from by itself hides nothing, and a take-back there could only lose something (the
            // output of a `!` line it was about to answer).
            const auto byItself = ClassifyFrom(branch, links, branch.leafIndex, windowIsWholeFile);
            if (byItself.verdict == ResumeContinuation::NeedMoreHistory)
            {
                return BuriedVerdict(std::move(plan), BuriedTurnVerdict::NeedMoreHistory, byItself.reason);
            }
            if (GoesOn(byItself))
            {
                return plan;
            }
            // Rows written after the marker that names the active leaf lie on a branch the loader does not follow: another claude
            // wrote to this file. Which of the two the user means is not ours to decide.
            if (branch.leafFromMarker)
            {
                for (const auto& r : rows)
                {
                    if (r.order > branch.leafMarkerOrder && (r.type == L"user" || r.type == L"assistant") && !IsAsideRow(branch, r) && !IsContinuationRow(r) && !r.resumePlaceholder)
                    {
                        return BuriedVerdict(std::move(plan), BuriedTurnVerdict::NotApplicable, L"the conversation went on on another branch");
                    }
                }
            }

            std::vector<char> counted(rows.size(), 0); // rows the plan's counts hold already (a closed row may be one gone past on the way up)
            size_t newestContinuation = kNoRow;
            const auto countContinuation = [&](size_t i) {
                ++plan.continuationRows;
                if (newestContinuation == kNoRow || i > newestContinuation)
                {
                    newestContinuation = i;
                    plan.continuationTimestamp = rows[i].timestamp; // when the turn was last picked up, and lost again
                }
            };
            // GoOnFrom on this parse.
            //   leaf    — the candidate.
            //   toClose — in: rows closed whatever the loader does with them; out: with the ones this answer needs.
            const auto goOnFrom = [&](size_t leaf, std::vector<size_t>& toClose) { return GoOnFrom(branch, links, leaf, windowIsWholeFile, toClose); };
            // The plan that points the conversation back at `leaf`.
            //   leaf    — the row the turn goes on from (its message is what the marker names: the loader starts there anyway).
            //   then    — what a resumed claude does with it.
            //   toClose — the rows to close.
            const auto takeBack = [&](size_t leaf, ResumeContinuationPlan then, std::vector<size_t> toClose) -> BuriedTurnPlan {
                std::sort(toClose.begin(), toClose.end());
                for (const size_t c : toClose)
                {
                    if (!counted[c])
                    {
                        if (IsContinuationRow(rows[c]))
                        {
                            countContinuation(c);
                        }
                        else
                        {
                            ++plan.asideRows;
                        }
                    }
                }
                // Walked newest first; the questions list what the user ran in the order it was run.
                std::reverse(plan.asides.begin(), plan.asides.end());
                while (IsBookkeepingType(rows[leaf].type) && links.parent[leaf] != kNoRow)
                {
                    leaf = links.parent[leaf];
                }
                plan.targetUuid = rows[leaf].uuid;
                plan.resume = std::move(then);
                if (tailUtf8.back() != '\n')
                {
                    return BuriedVerdict(std::move(plan), BuriedTurnVerdict::TornTail, L"the transcript does not end with a newline (a write is in progress, or one was cut off)");
                }
                plan.closedRows = toClose.size();
                plan.lines = BuildBuriedTurnLines(branch, rows[leaf], toClose, sessionId, newUuid, timestamp);
                if (plan.lines.empty())
                {
                    return BuriedVerdict(std::move(plan), BuriedTurnVerdict::NotApplicable, L"the lines could not be encoded");
                }
                plan.verdict = BuriedTurnVerdict::TakeBack;
                return std::move(plan);
            };

            // The leaf may be the finished step itself (an earlier take-back named it) with a lost continuation put back under it.
            {
                std::vector<size_t> toClose;
                if (auto then = goOnFrom(branch.leafIndex, toClose); GoesOn(then))
                {
                    return takeBack(branch.leafIndex, std::move(then), std::move(toClose));
                }
            }

            // Down from the leaf's end to the turn: past bookkeeping, and past the rows nobody was asked anything in (Claude Code's own
            // continuation, its placeholder, an orphaned thinking row, the asides). Above each of those the classifier is asked
            // again; the first row it goes on from is where the turn was cut, so nothing more than what hides it is given up.
            const std::vector<char> nothingLoaded(rows.size(), 0);
            std::vector<size_t> lost; // the continuation rows gone past that could come back: closed for good, also where this loader would leave them out
            size_t at = branch.leafIndex;
            for (size_t guard = 0; guard <= rows.size(); ++guard)
            {
                const Row& cur = rows[at];
                const bool continuation = IsContinuationRow(cur);
                const bool aside = !continuation && IsAsideRow(branch, cur);
                const bool thinking = IsOrphanThinking(rows, cur);
                const bool hides = continuation || aside || thinking || cur.resumePlaceholder;
                if (!hides && (!IsBookkeepingType(cur.type) || cur.boundarySystemCommand))
                {
                    // A real end: a reply, the user's interrupt, an API error, a command that moved the conversation. Those are the
                    // other planners' (or nobody's); with nothing gone past there is no story to log either.
                    const bool wentPast = plan.continuationRows + plan.asideRows + plan.placeholderRows + plan.thinkingRows > 0;
                    return BuriedVerdict(std::move(plan), BuriedTurnVerdict::NotApplicable, wentPast ? std::wstring{ L"no cut-off turn under them: the row there is one Claude Code does not go on from" } : std::wstring{});
                }
                counted[at] = 1;
                if (continuation)
                {
                    countContinuation(at);
                    if (!SideChainFrom(branch, links, at, nothingLoaded, {}).empty())
                    {
                        lost.push_back(at);
                    }
                }
                else if (aside)
                {
                    ++plan.asideRows;
                    if (auto label = AsideLabel(cur); !label.empty())
                    {
                        plan.asides.push_back(std::move(label));
                    }
                }
                else if (thinking)
                {
                    ++plan.thinkingRows;
                }
                else if (cur.resumePlaceholder)
                {
                    ++plan.placeholderRows;
                }
                if (cur.parent.empty())
                {
                    return BuriedVerdict(std::move(plan), BuriedTurnVerdict::NotApplicable, L"the conversation begins with them");
                }
                const size_t above = links.parent[at];
                if (above == kNoRow)
                {
                    return BuriedVerdict(std::move(plan), unlessWhole, L"the rows above them are not in the bytes read");
                }
                if (hides)
                {
                    size_t leaf = above;
                    std::vector<size_t> toClose = lost;
                    auto then = goOnFrom(above, toClose);
                    if (then.verdict == ResumeContinuation::None && continuation)
                    {
                        if (const size_t call = DroppedCallBeside(branch, rows[above], cur); call != kNoRow)
                        {
                            std::vector<size_t> besideCall = lost;
                            if (auto viaCall = goOnFrom(call, besideCall); GoesOn(viaCall))
                            {
                                leaf = call;
                                then = std::move(viaCall);
                                toClose = std::move(besideCall);
                            }
                        }
                    }
                    if (then.verdict == ResumeContinuation::NeedMoreHistory)
                    {
                        return BuriedVerdict(std::move(plan), BuriedTurnVerdict::NeedMoreHistory, then.reason);
                    }
                    if (GoesOn(then))
                    {
                        return takeBack(leaf, std::move(then), std::move(toClose));
                    }
                }
                at = above;
            }
            return BuriedVerdict(std::move(plan), BuriedTurnVerdict::NotApplicable, L"the walk above them did not end (a parent cycle)");
        }

        // This moment as Claude Code stamps its rows ("2026-12-24T18:53:44.130Z", UTC): the notes' timestamp.
        // Returns the stamp. Throws std::bad_alloc only.
        std::wstring UtcRowStampNow()
        {
            SYSTEMTIME t{};
            ::GetSystemTime(&t);
            wchar_t buf[40]{};
            ::swprintf_s(buf, L"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
            return buf;
        }

        // Where the API-error and the interrupt rewind end: what a resume does with the conversation once it is pointed at `target`,
        // and the lines that keep a lost row from coming back below it.
        //   b                 — a parse whose status is Ok.
        //   target            — one of its rows: the message the rewind names.
        //   windowIsWholeFile — the bytes read start at byte 0.
        //   sessionId         — the conversation id for the lines; empty takes the rows' own.
        // Returns the answer. Rows are closed only where the turn then goes on: a conversation that waits anyway is left with the
        // marker alone. Throws std::bad_alloc only.
        TakeBackEnd EndTakeBackAt(const BranchParse& b, const Row& target, bool windowIsWholeFile, std::wstring_view sessionId)
        {
            TakeBackEnd end;
            std::vector<size_t> toClose;
            const auto then = GoOnFrom(b, BuildRowLinks(b), static_cast<size_t>(&target - b.rows.data()), windowIsWholeFile, toClose);
            end.needMoreHistory = then.verdict == ResumeContinuation::NeedMoreHistory;
            end.goesOn = GoesOn(then);
            if (end.goesOn && !toClose.empty())
            {
                std::sort(toClose.begin(), toClose.end()); // the notes are written in the order of the rows they close
                end.lines = BuildBuriedTurnLines(b, target, toClose, sessionId, &NewSessionId, UtcRowStampNow());
                end.closedRows = end.lines.empty() ? 0 : toClose.size();
                end.goesOn = !end.lines.empty(); // without its notes the row comes back, and the resume waits
            }
            return end;
        }

        // Read the last `window` bytes of `path` (all of it when smaller). `fileSize` is the size at the
        // read — the append later refuses unless the file still has exactly that size. Returns false when
        // the file cannot be opened or read.
        bool ReadTail(const std::wstring& path, uint64_t window, std::string& out, uint64_t& fileSize, bool& wholeFile)
        {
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
            out.assign(static_cast<size_t>(fileSize - start), '\0');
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
            // A short read means the file shrank under us; plan on what was read — the size check before
            // the append then refuses (the file is no longer what it was).
            out.resize(got);
            return true;
        }

        // Read + plan with the widening windows. `fileSize` is the size of the LAST read.
        ApiErrorRewindPlan ReadAndPlan(const std::wstring& path, std::wstring_view sessionId, uint64_t& fileSize, bool& readOk)
        {
            ApiErrorRewindPlan plan;
            readOk = true;
            for (const uint64_t window : kReadWindows)
            {
                std::string bytes;
                bool whole = false;
                if (!ReadTail(path, window, bytes, fileSize, whole))
                {
                    readOk = false;
                    return plan;
                }
                plan = PlanApiErrorRewind(bytes, whole, sessionId);
                if (plan.verdict != ApiErrorRewindVerdict::NeedMoreHistory || whole)
                {
                    break;
                }
            }
            return plan;
        }

        std::wstring JoinPids(const std::vector<uint32_t>& pids)
        {
            std::wstring s;
            for (const auto pid : pids)
            {
                if (!s.empty())
                {
                    s += L", ";
                }
                s += std::to_wstring(pid);
            }
            return s;
        }

        // Read + plan with the widening windows, for the interrupt planner and the classifier (ReadAndPlan's loop,
        // with the planner and its "needs more history" test passed in).
        //   path     — the transcript.
        //   planFn   — (std::string_view bytes, bool wholeFile) -> Plan.
        //   needMore — (const Plan&) -> bool: the plan asked for a larger window.
        //   fileSize — receives the size of the LAST read (the append's size check).
        //   readOk   — receives false when the file could not be opened or read.
        // Returns the last plan (a default-constructed one when the first read failed).
        // Throws std::bad_alloc only.
        template<typename Plan, typename PlanFn, typename NeedMoreFn>
        Plan ReadAndPlanWith(const std::wstring& path, PlanFn&& planFn, NeedMoreFn&& needMore, uint64_t& fileSize, bool& readOk)
        {
            Plan plan{};
            readOk = true;
            for (const uint64_t window : kReadWindows)
            {
                std::string bytes;
                bool whole = false;
                if (!ReadTail(path, window, bytes, fileSize, whole))
                {
                    readOk = false;
                    return plan;
                }
                plan = planFn(std::string_view{ bytes }, whole);
                if (!needMore(plan) || whole)
                {
                    break;
                }
            }
            return plan;
        }

        // The ONE append both rewinds make — RewindApiErrorTail's mechanics, moved here so the interrupt rewind
        // cannot drift from them: refuse while a live claude's heartbeat names the conversation (its exit
        // re-stamps its own leaf and would silently undo the line — ApiErrorRewind.h, TIMING), re-check that the
        // file still has the size the plan was made on, and append the line plus "\n" with ONE FILE_APPEND_DATA
        // write, the way claude itself appends.
        //   path           — the transcript.
        //   sessionId      — the conversation (the holder check).
        //   sizeAtRead     — the size the plan was made on.
        //   markerLine     — the line, without its newline (the buried turn: its notes and its marker, joined by newlines. Still ONE
        //                    write, so no reader ever sees a row closed by one note alone, or the notes without the marker).
        //   whatExitUndoes — what a live holder's exit would put back ("the error", "the interrupt"), for the detail.
        //   outcome        — receives Appended, Skipped or Failed.
        //   appendedAtByte — receives the line's offset (Appended only).
        //   detail         — receives why (Skipped / Failed only); with allowLiveHolder, an Appended line that a live claude
        //                    holds names that claude here ("" when none held it).
        //   allowLiveHolder — the FORK's take-back only (RewindApiErrorTailForForkSource): append although a live claude runs
        //                    the conversation. The line is meant for a FORK's loader, which reads the file once, at its start;
        //                    the live claude never re-reads its file, and its exit re-stamps its own leaf, which only that
        //                    conversation's OWN next resume reads — so nothing it runs is changed. false = refuse (every resume).
        // Throws std::bad_alloc only (the callers wrap it).
        void AppendRewindLine(const std::wstring& path, std::wstring_view sessionId, uint64_t sizeAtRead, const std::string& markerLine, std::wstring_view whatExitUndoes, ApiErrorRewindOutcome& outcome, uint64_t& appendedAtByte, std::wstring& detail, bool allowLiveHolder = false)
        {
            // Nobody may hold the conversation: a live claude that ran the failed turn re-stamps the error
            // branch as its leaf at exit and would silently undo the line (ApiErrorRewind.h, TIMING). The
            // seams that end a claude wait for its exit first; this is the belt for every caller. The fork's
            // take-back needs the line only until the fork has read the file, so it may append beside a holder.
            const auto holders = LiveClaudeProcessesForSession(sessionId);
            if (!holders.empty() && !allowLiveHolder)
            {
                outcome = ApiErrorRewindOutcome::Skipped;
                detail = L"claude pid " + JoinPids(holders) + L" still runs this conversation (its exit would put " + std::wstring{ whatExitUndoes } + L" back as the active leaf)";
                return;
            }

            // FILE_APPEND_DATA without FILE_WRITE_DATA: every write lands at the end of the file whatever
            // the file pointer — the same append-only write claude itself makes. FILE_READ_ATTRIBUTES is for
            // the size check below.
            const HANDLE h = ::CreateFileW(path.c_str(), FILE_APPEND_DATA | FILE_READ_ATTRIBUTES,
                                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h == INVALID_HANDLE_VALUE)
            {
                outcome = ApiErrorRewindOutcome::Failed;
                detail = L"the transcript could not be opened for append (error " + std::to_wstring(::GetLastError()) + L")";
                return;
            }
            LARGE_INTEGER sz{};
            const bool sized = ::GetFileSizeEx(h, &sz) != FALSE;
            if (!sized || static_cast<uint64_t>(sz.QuadPart) != sizeAtRead)
            {
                // The file changed between the read and now (a writer the holder check could not see, e.g.
                // a claude that started this very moment): the plan no longer describes the tail.
                ::CloseHandle(h);
                outcome = ApiErrorRewindOutcome::Skipped;
                detail = sized ? (L"the transcript changed while it was planned (" + std::to_wstring(sizeAtRead) + L" -> " + std::to_wstring(sz.QuadPart) + L" bytes)") :
                                 L"the transcript's size could not be read before the append";
                return;
            }
            const std::string line = markerLine + "\n";
            DWORD written = 0;
            const BOOL ok = ::WriteFile(h, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
            const DWORD writeError = ok ? 0 : ::GetLastError();
            ::CloseHandle(h);
            if (!ok || written != line.size())
            {
                // A short write leaves a torn last line: Claude Code's loader skips a line it cannot parse,
                // and the next plan here reports TornTail instead of appending onto it.
                outcome = ApiErrorRewindOutcome::Failed;
                detail = L"the append failed (error " + std::to_wstring(writeError) + L", " + std::to_wstring(written) + L" of " + std::to_wstring(line.size()) + L" bytes written)";
                return;
            }
            outcome = ApiErrorRewindOutcome::Appended;
            appendedAtByte = sizeAtRead;
            if (!holders.empty())
            {
                // Only reachable with allowLiveHolder: say who still runs the source, and why that is fine for a fork.
                detail = L"claude pid " + JoinPids(holders) + L" still runs the source: it never re-reads its file, and its exit puts " + std::wstring{ whatExitUndoes } +
                         L" back for the source's own next resume only";
            }
        }

        // The live claude of a conversation that is not at rest, for the buried turn's fork take-back: that claude hangs its next
        // rows from the hidden end, so a marker written beside it would leave them on a dead branch if it were killed before it
        // named its own leaf again. Read from its heartbeat; a status this build does not know counts as work.
        //   sessionId — the conversation.
        // Returns "claude pid 1234 (busy)" for the first such claude, "" when every live one is idle or none runs.
        // Throws std::bad_alloc only.
        std::wstring WorkingHolder(std::wstring_view sessionId)
        {
            const auto pids = LiveClaudeProcessesForSession(sessionId);
            if (pids.empty())
            {
                return {};
            }
            for (const auto& row : ReadSessionPresence())
            {
                if (row.status != L"idle" && SessionIdEq(row.sessionId, sessionId) && std::find(pids.begin(), pids.end(), row.pid) != pids.end())
                {
                    return L"claude pid " + std::to_wstring(row.pid) + L" (" + (row.status.empty() ? std::wstring{ L"no status" } : row.status) + L")";
                }
            }
            return {};
        }

        // Read + plan the buried turn with the widening windows; every note gets a uuid no other line has, and this moment as its
        // timestamp.
        //   path      — the transcript.
        //   sessionId — the conversation id for the lines.
        //   fileSize  — receives the size of the last read (the append's size check).
        //   readOk    — receives false when the file could not be opened or read.
        // Returns the plan. Throws std::bad_alloc only.
        BuriedTurnPlan ReadAndPlanBuried(const std::wstring& path, std::wstring_view sessionId, uint64_t& fileSize, bool& readOk)
        {
            return ReadAndPlanWith<BuriedTurnPlan>(
                path,
                [sessionId](std::string_view bytes, bool whole) { return PlanBuriedTurn(bytes, whole, sessionId, &NewSessionId, UtcRowStampNow()); },
                [](const BuriedTurnPlan& p) { return p.verdict == BuriedTurnVerdict::NeedMoreHistory; },
                fileSize,
                readOk);
        }

        // Plan + append for one transcript: both public take-backs of the buried turn.
        //   path       — the transcript.
        //   sessionId  — the conversation.
        //   forkSource — the fork's take-back: a live claude at rest does not refuse it, a working one does (WorkingHolder).
        // Returns the outcome. Throws std::bad_alloc only (the callers wrap it).
        BuriedTurnResult TakeBackBuriedAt(const std::wstring& path, std::wstring_view sessionId, bool forkSource)
        {
            BuriedTurnResult r;
            uint64_t sizeAtRead = 0;
            bool readOk = true;
            r.plan = ReadAndPlanBuried(path, sessionId, sizeAtRead, readOk);
            if (!readOk)
            {
                r.outcome = ApiErrorRewindOutcome::Failed;
                r.detail = L"the transcript could not be read (error " + std::to_wstring(::GetLastError()) + L")";
                return r;
            }
            if (r.plan.verdict == BuriedTurnVerdict::NotApplicable)
            {
                return r; // NotNeeded: the turn is finished, or Claude Code goes on with it by itself
            }
            if (r.plan.verdict != BuriedTurnVerdict::TakeBack)
            {
                r.outcome = ApiErrorRewindOutcome::Skipped;
                r.detail = r.plan.reason;
                return r;
            }
            if (forkSource)
            {
                if (const auto working = WorkingHolder(sessionId); !working.empty())
                {
                    r.outcome = ApiErrorRewindOutcome::Skipped;
                    r.detail = working + L" works on the source right now, and its next rows must stay on the active branch";
                    return r;
                }
            }
            AppendRewindLine(path, sessionId, sizeAtRead, r.plan.lines, L"the end Claude Code waits at", r.outcome, r.appendedAtByte, r.detail, forkSource);
            return r;
        }

        // A file read for ResolveClaudeAutoContinue: the whole file when it holds at most `cap` bytes, "" when it
        // is missing, bigger, or unreadable (a settings file is a few KB; a huge one is not worth parsing here).
        //   path — the file.
        //   cap  — the largest size read.
        // Returns the UTF-8 bytes. Throws std::bad_alloc only.
        std::string ReadSmallFile(const std::wstring& path, uint64_t cap)
        {
            std::string bytes;
            uint64_t size = 0;
            bool whole = false;
            if (!ReadTail(path, cap + 1, bytes, size, whole) || !whole || size > cap)
            {
                return {};
            }
            return bytes;
        }

        // The value of `env[key]` in one Claude Code settings file, when the file sets it.
        //   path  — the settings file.
        //   key   — the variable.
        //   value — receives the value (a string; a number or a boolean is written as JSON would show it).
        // Returns true when the file exists, parses, and its "env" object has the key.
        // Throws std::bad_alloc only.
        bool SettingsFileEnvValue(const std::wstring& path, std::wstring_view key, std::wstring& value)
        {
            const std::string bytes = ReadSmallFile(path, 4ull * 1024 * 1024);
            if (bytes.empty())
            {
                return false;
            }
            // Strip a UTF-8 BOM (an editor's), which the JSON reader would not accept.
            std::string_view body{ bytes };
            if (body.size() >= 3 && static_cast<unsigned char>(body[0]) == 0xEF && static_cast<unsigned char>(body[1]) == 0xBB && static_cast<unsigned char>(body[2]) == 0xBF)
            {
                body.remove_prefix(3);
            }
            const auto parsed = json::Parse(Utf8ToWide(body));
            if (!parsed || parsed->type != json::Value::Type::Obj)
            {
                return false;
            }
            const auto* env = parsed->Find(L"env");
            if (!env || env->type != json::Value::Type::Obj)
            {
                return false;
            }
            const auto* v = env->Find(std::wstring{ key });
            if (!v)
            {
                return false;
            }
            switch (v->type)
            {
            case json::Value::Type::Str:
                value = v->str;
                break;
            case json::Value::Type::Bool:
                value = v->boolean ? L"true" : L"false";
                break;
            case json::Value::Type::Num:
                value = std::to_wstring(static_cast<long long>(v->num));
                break;
            default:
                value.clear();
                break;
            }
            return true;
        }

        // One environment variable of THIS process ("" when unset).
        //   name — the variable.
        // Returns its value. Throws std::bad_alloc only.
        std::wstring ProcessEnv(const wchar_t* name)
        {
            const DWORD need = ::GetEnvironmentVariableW(name, nullptr, 0);
            if (need == 0)
            {
                return {};
            }
            std::wstring v(static_cast<size_t>(need), L'\0');
            const DWORD got = ::GetEnvironmentVariableW(name, v.data(), need);
            v.resize(got < need ? got : 0);
            return v;
        }
    }

    ApiErrorRewindPlan PlanApiErrorRewind(std::string_view tailUtf8, bool windowIsWholeFile, std::wstring_view sessionId) noexcept
    {
        try
        {
            return PlanImpl(tailUtf8, windowIsWholeFile, sessionId);
        }
        catch (...)
        {
            // A planner failure must never cost the restart: report "nothing to do" and keep the trace
            // (Rule #18). Allocation failures on a huge window are the realistic cause.
            LogSwallowedException(L"PlanApiErrorRewind");
            ApiErrorRewindPlan plan;
            plan.reason = L"planner failed";
            return plan;
        }
    }

    ApiErrorRewindResult RewindApiErrorTail(const std::wstring& transcriptPath, std::wstring_view sessionId) noexcept
    {
        ApiErrorRewindResult r;
        try
        {
            uint64_t sizeAtRead = 0;
            bool readOk = true;
            r.plan = ReadAndPlan(transcriptPath, sessionId, sizeAtRead, readOk);
            if (!readOk)
            {
                r.outcome = ApiErrorRewindOutcome::Failed;
                r.detail = L"the transcript could not be read (error " + std::to_wstring(::GetLastError()) + L")";
                return r;
            }
            if (r.plan.verdict == ApiErrorRewindVerdict::NotApplicable)
            {
                return r; // NotNeeded
            }
            if (r.plan.verdict != ApiErrorRewindVerdict::Rewind)
            {
                r.outcome = ApiErrorRewindOutcome::Skipped;
                r.detail = r.plan.reason;
                return r;
            }
            // The holder refusal, the size re-check and the single append (AppendRewindLine — the interrupt rewind
            // makes the very same append).
            AppendRewindLine(transcriptPath, sessionId, sizeAtRead, r.plan.markerLine, L"the error", r.outcome, r.appendedAtByte, r.detail);
        }
        catch (...)
        {
            LogSwallowedException(L"RewindApiErrorTail");
            r.outcome = ApiErrorRewindOutcome::Failed;
            r.detail = L"an exception was thrown (see the [exc] line above)";
        }
        return r;
    }

    ApiErrorRewindResult RewindApiErrorTailForSession(std::wstring_view sessionId) noexcept
    {
        try
        {
            const std::wstring path = ResolveClaudeTranscriptPath(sessionId);
            if (path.empty())
            {
                return {}; // NotNeeded: never prompted, nothing to resume
            }
            return RewindApiErrorTail(path, sessionId);
        }
        catch (...)
        {
            LogSwallowedException(L"RewindApiErrorTailForSession");
            ApiErrorRewindResult r;
            r.outcome = ApiErrorRewindOutcome::Failed;
            r.detail = L"an exception was thrown (see the [exc] line above)";
            return r;
        }
    }

    ApiErrorRewindResult RewindApiErrorTailForForkSource(std::wstring_view sourceId) noexcept
    {
        ApiErrorRewindResult r;
        try
        {
            const std::wstring path = ResolveClaudeTranscriptPath(sourceId);
            if (path.empty())
            {
                return r; // NotNeeded: a source with no transcript forks fresh — there is no error to take back
            }
            uint64_t sizeAtRead = 0;
            bool readOk = true;
            r.plan = ReadAndPlan(path, sourceId, sizeAtRead, readOk);
            if (!readOk)
            {
                r.outcome = ApiErrorRewindOutcome::Failed;
                r.detail = L"the source's transcript could not be read (error " + std::to_wstring(::GetLastError()) + L")";
                return r;
            }
            if (r.plan.verdict == ApiErrorRewindVerdict::NotApplicable)
            {
                return r; // NotNeeded: the error was taken back already (an earlier fork, a restart) or the source went on
            }
            if (r.plan.verdict != ApiErrorRewindVerdict::Rewind)
            {
                r.outcome = ApiErrorRewindOutcome::Skipped;
                r.detail = r.plan.reason;
                return r;
            }
            // The size re-check and the single append of every rewind — but a live claude of the SOURCE does not refuse it
            // (AppendRewindLine's allowLiveHolder: the fork reads the file once, at its start; see the header).
            AppendRewindLine(path, sourceId, sizeAtRead, r.plan.markerLine, L"the error", r.outcome, r.appendedAtByte, r.detail, /*allowLiveHolder*/ true);
        }
        catch (...)
        {
            LogSwallowedException(L"RewindApiErrorTailForForkSource");
            r.outcome = ApiErrorRewindOutcome::Failed;
            r.detail = L"an exception was thrown (see the [exc] line above)";
        }
        return r;
    }

    ApiErrorRewindPlan PlanApiErrorRewindForSession(std::wstring_view sessionId) noexcept
    {
        try
        {
            const std::wstring path = ResolveClaudeTranscriptPath(sessionId);
            if (path.empty())
            {
                return {};
            }
            uint64_t size = 0;
            bool readOk = true;
            auto plan = ReadAndPlan(path, sessionId, size, readOk);
            return readOk ? plan : ApiErrorRewindPlan{};
        }
        catch (...)
        {
            LogSwallowedException(L"PlanApiErrorRewindForSession");
            return {};
        }
    }

    std::wstring DescribeApiErrorRewind(const ApiErrorRewindResult& r, std::wstring_view sessionId, std::wstring_view seam)
    {
        std::wstring s = L"[api-error-rewind] " + ShortId(std::wstring{ sessionId }) + L" " + std::wstring{ seam } + L": ";
        const auto& p = r.plan;
        std::wstring error;
        if (!p.errorUuid.empty())
        {
            error = L"\"" + p.errorText + L"\" (" + (p.errorKind.empty() ? std::wstring{ L"no kind" } : p.errorKind) + L", " + p.errorTimestamp + L")";
        }
        switch (r.outcome)
        {
        case ApiErrorRewindOutcome::Appended:
            // The asides clause (", N row(s) beside the conversation (/login)") appears only when the walk stepped over any, so
            // the line of an error nobody ran anything after reads as it always did.
            s += L"rewound past " + error + L" \x2014 " + std::to_wstring(p.partialRows) + L" half-response row(s), " +
                 std::to_wstring(p.resumePromptRows) + L" earlier continue row(s), " + std::to_wstring(p.rowsAfterError) +
                 L" row(s) after it" + AsidesForLog(p.asideRows, p.asides) + L" \x2014 to " + ShortId(p.targetUuid) + L" (" + p.targetKind + L"); line at byte " + std::to_wstring(r.appendedAtByte) + ClosedForLog(p.closedRows) +
                 (p.continues ? L"; the resumed claude continues the turn" : L"; Claude Code will NOT continue a turn that stops at this row \x2014 type to go on");
            if (!r.detail.empty())
            {
                s += L" (" + r.detail + L")"; // the fork's take-back beside a live source claude (RewindApiErrorTailForForkSource)
            }
            break;
        case ApiErrorRewindOutcome::NotNeeded:
            s += L"no API error at the end of the conversation";
            break;
        case ApiErrorRewindOutcome::Skipped:
            s += L"NOT rewound \x2014 " + r.detail + (error.empty() ? std::wstring{} : (L" " + error));
            break;
        case ApiErrorRewindOutcome::Failed:
            s += L"FAILED \x2014 " + r.detail + (error.empty() ? std::wstring{} : (L" " + error));
            break;
        }
        return s;
    }

    // ===== the USER-INTERRUPT rewind (HOOKS.md "Interrupted turns") ============================================

    InterruptRewindPlan PlanInterruptRewind(std::string_view tailUtf8, bool windowIsWholeFile, std::wstring_view sessionId) noexcept
    {
        try
        {
            return PlanInterruptImpl(tailUtf8, windowIsWholeFile, sessionId);
        }
        catch (...)
        {
            // A planner failure must never cost the restart (or ask a question about nothing): "nothing to do",
            // with the trace kept (Rule #18).
            LogSwallowedException(L"PlanInterruptRewind");
            InterruptRewindPlan plan;
            plan.reason = L"planner failed";
            return plan;
        }
    }

    InterruptRewindResult RewindInterruptTail(const std::wstring& transcriptPath, std::wstring_view sessionId) noexcept
    {
        InterruptRewindResult r;
        try
        {
            uint64_t sizeAtRead = 0;
            bool readOk = true;
            r.plan = ReadAndPlanWith<InterruptRewindPlan>(
                transcriptPath,
                [sessionId](std::string_view bytes, bool whole) { return PlanInterruptRewind(bytes, whole, sessionId); },
                [](const InterruptRewindPlan& p) { return p.verdict == InterruptRewindVerdict::NeedMoreHistory; },
                sizeAtRead,
                readOk);
            if (!readOk)
            {
                r.outcome = ApiErrorRewindOutcome::Failed;
                r.detail = L"the transcript could not be read (error " + std::to_wstring(::GetLastError()) + L")";
                return r;
            }
            if (r.plan.verdict == InterruptRewindVerdict::NotApplicable)
            {
                return r; // NotNeeded: the user (or a hook, or the old claude's last lines) moved on
            }
            if (r.plan.verdict != InterruptRewindVerdict::Rewind)
            {
                r.outcome = ApiErrorRewindOutcome::Skipped;
                r.detail = r.plan.reason;
                return r;
            }
            AppendRewindLine(transcriptPath, sessionId, sizeAtRead, r.plan.markerLine, L"the interrupt", r.outcome, r.appendedAtByte, r.detail);
        }
        catch (...)
        {
            LogSwallowedException(L"RewindInterruptTail");
            r.outcome = ApiErrorRewindOutcome::Failed;
            r.detail = L"an exception was thrown (see the [exc] line above)";
        }
        return r;
    }

    InterruptRewindResult RewindInterruptTailForSession(std::wstring_view sessionId) noexcept
    {
        try
        {
            const std::wstring path = ResolveClaudeTranscriptPath(sessionId);
            if (path.empty())
            {
                return {}; // NotNeeded: never prompted, nothing to resume
            }
            return RewindInterruptTail(path, sessionId);
        }
        catch (...)
        {
            LogSwallowedException(L"RewindInterruptTailForSession");
            InterruptRewindResult r;
            r.outcome = ApiErrorRewindOutcome::Failed;
            r.detail = L"an exception was thrown (see the [exc] line above)";
            return r;
        }
    }

    InterruptRewindResult RewindInterruptTailForForkSource(std::wstring_view sourceId) noexcept
    {
        InterruptRewindResult r;
        try
        {
            const std::wstring path = ResolveClaudeTranscriptPath(sourceId);
            if (path.empty())
            {
                return r; // NotNeeded: a source with no transcript forks fresh — there is no interrupt to take back
            }
            uint64_t sizeAtRead = 0;
            bool readOk = true;
            r.plan = ReadAndPlanWith<InterruptRewindPlan>(
                path,
                [sourceId](std::string_view bytes, bool whole) { return PlanInterruptRewind(bytes, whole, sourceId); },
                [](const InterruptRewindPlan& p) { return p.verdict == InterruptRewindVerdict::NeedMoreHistory; },
                sizeAtRead,
                readOk);
            if (!readOk)
            {
                r.outcome = ApiErrorRewindOutcome::Failed;
                r.detail = L"the source's transcript could not be read (error " + std::to_wstring(::GetLastError()) + L")";
                return r;
            }
            if (r.plan.verdict == InterruptRewindVerdict::NotApplicable)
            {
                return r; // NotNeeded: taken back already (an earlier fork, a restart's "uninterrupted") or the source went on
            }
            if (r.plan.verdict != InterruptRewindVerdict::Rewind)
            {
                r.outcome = ApiErrorRewindOutcome::Skipped;
                r.detail = r.plan.reason;
                return r;
            }
            // The fork's take-back: the source's live claude does not refuse it (AppendRewindLine's allowLiveHolder — the fork
            // reads the file once, at its start; RewindApiErrorTailForForkSource's reasoning, header).
            AppendRewindLine(path, sourceId, sizeAtRead, r.plan.markerLine, L"the interrupt", r.outcome, r.appendedAtByte, r.detail, /*allowLiveHolder*/ true);
        }
        catch (...)
        {
            LogSwallowedException(L"RewindInterruptTailForForkSource");
            r.outcome = ApiErrorRewindOutcome::Failed;
            r.detail = L"an exception was thrown (see the [exc] line above)";
        }
        return r;
    }

    InterruptRewindPlan PlanInterruptRewindForSession(std::wstring_view sessionId) noexcept
    {
        try
        {
            const std::wstring path = ResolveClaudeTranscriptPath(sessionId);
            if (path.empty())
            {
                return {};
            }
            uint64_t size = 0;
            bool readOk = true;
            auto plan = ReadAndPlanWith<InterruptRewindPlan>(
                path,
                [sessionId](std::string_view bytes, bool whole) { return PlanInterruptRewind(bytes, whole, sessionId); },
                [](const InterruptRewindPlan& p) { return p.verdict == InterruptRewindVerdict::NeedMoreHistory; },
                size,
                readOk);
            return readOk ? plan : InterruptRewindPlan{};
        }
        catch (...)
        {
            LogSwallowedException(L"PlanInterruptRewindForSession");
            return {};
        }
    }

    std::wstring DescribeInterruptRewind(const InterruptRewindResult& r, std::wstring_view sessionId, std::wstring_view seam)
    {
        std::wstring s = L"[interrupt-rewind] " + ShortId(std::wstring{ sessionId }) + L" " + std::wstring{ seam } + L": ";
        const auto& p = r.plan;
        std::wstring interrupt;
        if (!p.interruptUuid.empty())
        {
            interrupt = std::wstring{ p.duringToolUse ? L"the interrupt during a tool call" : L"the interrupt during a reply" } + L" (" + ShortId(p.interruptUuid) + L", " + p.interruptTimestamp + L")";
        }
        // Who reads the line next: the fork for a fork's take-back (the line is in the SOURCE's file, and the fork that starts
        // right after reads it — RewindInterruptTailForForkSource's seam words start with "fork"), else the restarted claude.
        const std::wstring reader = seam.substr(0, 4) == L"fork" ? L"the fork" : L"the restarted claude";
        switch (r.outcome)
        {
        case ApiErrorRewindOutcome::Appended:
            // The asides clause appears only when the walk stepped over any (5e141ead: ", 4 row(s) beside the conversation
            // (/login)"), so the line of a plain Esc reads as it always did.
            s += L"took back " + interrupt + L" \x2014 " + std::to_wstring(p.partialRows) + L" interrupted-reply row(s), " +
                 std::to_wstring(p.discardedResults) + L" cut tool result(s), " + std::to_wstring(p.resumePromptRows) + L" earlier continue row(s), " +
                 std::to_wstring(p.errorRows) + L" error row(s), " + std::to_wstring(p.rowsAfterInterrupt) + L" row(s) after it" + AsidesForLog(p.asideRows, p.asides) + L" \x2014 to " +
                 ShortId(p.targetUuid) + L" (" + p.targetKind + L"); line at byte " + std::to_wstring(r.appendedAtByte) + ClosedForLog(p.closedRows) +
                 (p.targetKind == L"prompt" ? (L"; " + reader + L" sends the prompt again") : (L"; " + reader + L" continues the turn"));
            if (!r.detail.empty())
            {
                s += L" (" + r.detail + L")"; // the fork's take-back beside a live source claude (RewindInterruptTailForForkSource)
            }
            break;
        case ApiErrorRewindOutcome::NotNeeded:
            s += L"no user interrupt at the end of the conversation any more \x2014 nothing to take back";
            break;
        case ApiErrorRewindOutcome::Skipped:
            s += L"NOT taken back \x2014 " + r.detail + (interrupt.empty() ? std::wstring{} : (L" " + interrupt));
            break;
        case ApiErrorRewindOutcome::Failed:
            s += L"FAILED \x2014 " + r.detail + (interrupt.empty() ? std::wstring{} : (L" " + interrupt));
            break;
        }
        return s;
    }

    // ===== would a resume / a fork continue the turn by itself? =================================================

    ResumeContinuationPlan ClassifyResumeContinuation(std::string_view tailUtf8, bool windowIsWholeFile) noexcept
    {
        try
        {
            return ClassifyImpl(tailUtf8, windowIsWholeFile);
        }
        catch (...)
        {
            // A classifier failure means "no prediction": the fork seams then ask only when the source's live
            // state says it runs (Rule #18: the trace is kept).
            LogSwallowedException(L"ClassifyResumeContinuation");
            ResumeContinuationPlan plan;
            plan.reason = L"classifier failed";
            return plan;
        }
    }

    ResumeContinuationPlan ClassifyResumeContinuationForSession(std::wstring_view sessionId) noexcept
    {
        try
        {
            const std::wstring path = ResolveClaudeTranscriptPath(sessionId);
            if (path.empty())
            {
                ResumeContinuationPlan plan;
                plan.tailKind = L"empty";
                plan.reason = L"no transcript";
                return plan;
            }
            uint64_t size = 0;
            bool readOk = true;
            auto plan = ReadAndPlanWith<ResumeContinuationPlan>(
                path,
                [](std::string_view bytes, bool whole) { return ClassifyResumeContinuation(bytes, whole); },
                [](const ResumeContinuationPlan& p) { return p.verdict == ResumeContinuation::NeedMoreHistory; },
                size,
                readOk);
            if (!readOk)
            {
                ResumeContinuationPlan unreadable;
                unreadable.reason = L"the transcript could not be read";
                return unreadable;
            }
            return plan;
        }
        catch (...)
        {
            LogSwallowedException(L"ClassifyResumeContinuationForSession");
            ResumeContinuationPlan plan;
            plan.reason = L"classifier failed";
            return plan;
        }
    }

    // ===== THE BURIED TURN (HOOKS.md "Interrupted turns", situation D) =========================================

    BuriedTurnPlan PlanBuriedTurn(std::string_view tailUtf8, bool windowIsWholeFile, std::wstring_view sessionId, const std::function<std::wstring()>& newUuid, std::wstring_view timestamp) noexcept
    {
        try
        {
            return PlanBuriedImpl(tailUtf8, windowIsWholeFile, sessionId, newUuid, timestamp);
        }
        catch (...)
        {
            // A planner failure must never cost the start (Rule #18: the trace is kept): "nothing buried", and the resumed claude
            // waits where it would have waited anyway.
            LogSwallowedException(L"PlanBuriedTurn");
            BuriedTurnPlan plan;
            plan.reason = L"planner failed";
            return plan;
        }
    }

    BuriedTurnPlan PlanBuriedTurnForSession(std::wstring_view sessionId) noexcept
    {
        try
        {
            const std::wstring path = ResolveClaudeTranscriptPath(sessionId);
            if (path.empty())
            {
                return {};
            }
            uint64_t size = 0;
            bool readOk = true;
            auto plan = ReadAndPlanBuried(path, sessionId, size, readOk);
            return readOk ? plan : BuriedTurnPlan{};
        }
        catch (...)
        {
            LogSwallowedException(L"PlanBuriedTurnForSession");
            return {};
        }
    }

    BuriedTurnResult TakeBackBuriedTurn(const std::wstring& transcriptPath, std::wstring_view sessionId) noexcept
    {
        try
        {
            return TakeBackBuriedAt(transcriptPath, sessionId, /*forkSource*/ false);
        }
        catch (...)
        {
            LogSwallowedException(L"TakeBackBuriedTurn");
            BuriedTurnResult r;
            r.outcome = ApiErrorRewindOutcome::Failed;
            r.detail = L"an exception was thrown (see the [exc] line above)";
            return r;
        }
    }

    BuriedTurnResult TakeBackBuriedTurnForSession(std::wstring_view sessionId) noexcept
    {
        try
        {
            const std::wstring path = ResolveClaudeTranscriptPath(sessionId);
            if (path.empty())
            {
                return {}; // NotNeeded: never prompted, nothing to resume
            }
            return TakeBackBuriedTurn(path, sessionId);
        }
        catch (...)
        {
            LogSwallowedException(L"TakeBackBuriedTurnForSession");
            BuriedTurnResult r;
            r.outcome = ApiErrorRewindOutcome::Failed;
            r.detail = L"an exception was thrown (see the [exc] line above)";
            return r;
        }
    }

    BuriedTurnResult TakeBackBuriedTurnForForkSource(std::wstring_view sourceId) noexcept
    {
        try
        {
            const std::wstring path = ResolveClaudeTranscriptPath(sourceId);
            if (path.empty())
            {
                return {}; // NotNeeded: a source with no transcript forks fresh
            }
            return TakeBackBuriedAt(path, sourceId, /*forkSource*/ true);
        }
        catch (...)
        {
            LogSwallowedException(L"TakeBackBuriedTurnForForkSource");
            BuriedTurnResult r;
            r.outcome = ApiErrorRewindOutcome::Failed;
            r.detail = L"an exception was thrown (see the [exc] line above)";
            return r;
        }
    }

    std::wstring DescribeBuriedTurn(const BuriedTurnResult& r, std::wstring_view sessionId, std::wstring_view seam)
    {
        std::wstring s = L"[buried-turn] " + ShortId(std::wstring{ sessionId }) + L" " + std::wstring{ seam } + L": ";
        const auto& p = r.plan;
        // What hid the turn, in the order a reader looks for it: Claude Code's own rows first, then the user's.
        std::wstring hidden;
        const auto part = [&hidden](size_t n, std::wstring_view what) {
            if (n > 0)
            {
                hidden += (hidden.empty() ? L"" : L", ") + std::to_wstring(n) + L" " + std::wstring{ what };
            }
        };
        part(p.continuationRows, L"\"Continue from where you left off.\" row(s) that never got a reply");
        if (p.continuationRows > 0 && !p.continuationTimestamp.empty())
        {
            hidden += L" (the last at " + p.continuationTimestamp + L")";
        }
        part(p.placeholderRows, L"placeholder row(s)");
        part(p.thinkingRows, L"thinking-only row(s)");
        hidden += hidden.empty() && p.asideRows > 0 ? AsidesForLog(p.asideRows, p.asides).substr(2) : AsidesForLog(p.asideRows, p.asides);
        // Who reads the lines next, as in the interrupt rewind's log line: the fork for a fork's take-back, else the restarted claude.
        const std::wstring reader = seam.substr(0, 4) == L"fork" ? L"the fork" : L"the restarted claude";
        switch (r.outcome)
        {
        case ApiErrorRewindOutcome::Appended:
            s += L"the cut-off turn is reachable again \x2014 past " + hidden + L", to " + ShortId(p.targetUuid) + L" (" + p.resume.tailKind + L"); " +
                 (p.closedRows > 0 ? L"the marker, and two notes under each of " + std::to_wstring(p.closedRows) + L" row(s) that would come back, at byte " : std::wstring{ L"marker at byte " }) + std::to_wstring(r.appendedAtByte) +
                 (p.resume.verdict == ResumeContinuation::ResendsPrompt ? (L"; " + reader + L" sends the prompt again") : (L"; " + reader + L" continues the turn"));
            if (!r.detail.empty())
            {
                s += L" (" + r.detail + L")"; // the fork's take-back beside a source claude at rest
            }
            break;
        case ApiErrorRewindOutcome::NotNeeded:
            s += L"no cut-off turn is hidden at the end of the conversation";
            if (!hidden.empty() || !p.reason.empty())
            {
                s += L" (" + hidden + (hidden.empty() || p.reason.empty() ? L"" : L"; ") + p.reason + L")";
            }
            break;
        case ApiErrorRewindOutcome::Skipped:
            s += L"NOT taken back \x2014 " + r.detail + (hidden.empty() ? std::wstring{} : (L"; the turn stays hidden under " + hidden));
            break;
        case ApiErrorRewindOutcome::Failed:
            s += L"FAILED \x2014 " + r.detail + (hidden.empty() ? std::wstring{} : (L"; the turn stays hidden under " + hidden));
            break;
        }
        return s;
    }

    AutoContinueSetting ResolveClaudeAutoContinue(std::wstring_view cwd, const std::vector<std::pair<std::wstring, std::wstring>>& spawnEnv) noexcept
    {
        AutoContinueSetting result;
        try
        {
            const auto decide = [&](const std::wstring& value, std::wstring source, bool fromFile) {
                result.value = value;
                result.on = IsClaudeEnvTruthy(value);
                result.source = std::move(source);
                result.fromSettingsFile = fromFile;
            };
            // Claude Code's settings precedence, highest first: the managed policy, then the project's local and
            // shared files, then the user's. The first file whose "env" sets the key decides, because Claude Code
            // merges the env blocks key by key with the higher scope winning.
            std::vector<std::wstring> files;
            for (const wchar_t* root : { L"ProgramFiles", L"ProgramData" })
            {
                const std::wstring base = ProcessEnv(root);
                if (!base.empty())
                {
                    files.push_back(base + L"\\ClaudeCode\\managed-settings.json");
                }
            }
            if (!cwd.empty())
            {
                std::wstring dir{ cwd };
                while (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'/'))
                {
                    dir.pop_back();
                }
                if (!dir.empty())
                {
                    files.push_back(dir + L"\\.claude\\settings.local.json");
                    files.push_back(dir + L"\\.claude\\settings.json");
                }
            }
            {
                std::wstring config = ProcessEnv(L"CLAUDE_CONFIG_DIR");
                if (config.empty())
                {
                    const std::wstring home = ProcessEnv(L"USERPROFILE");
                    if (!home.empty())
                    {
                        config = home + L"\\.claude";
                    }
                }
                if (!config.empty())
                {
                    files.push_back(config + L"\\settings.json");
                }
            }
            const std::wstring key{ kClaudeResumeInterruptedTurnEnv };
            for (const auto& file : files)
            {
                std::wstring value;
                if (SettingsFileEnvValue(file, key, value))
                {
                    decide(value, file, true);
                    return result;
                }
            }
            // No settings file sets it: the claude's own environment decides — the launch's additions first (they
            // are applied over Agentmaster's environment when the claude is created), then Agentmaster's own.
            for (const auto& [name, value] : spawnEnv)
            {
                if (SessionIdEq(name, key)) // an ASCII case-insensitive compare: Windows variable names ignore case
                {
                    decide(value, L"spawn env", false);
                    return result;
                }
            }
            const std::wstring processValue = ProcessEnv(kClaudeResumeInterruptedTurnEnv.data());
            if (!processValue.empty())
            {
                decide(processValue, L"process env", false);
                return result;
            }
            result.source = L"nowhere";
        }
        catch (...)
        {
            LogSwallowedException(L"ResolveClaudeAutoContinue");
            result = AutoContinueSetting{};
            result.source = L"error";
        }
        return result;
    }

    ForkContinuationOutlook AssessForkContinuation(std::wstring_view sourceId, bool sourceRunning, std::wstring_view cwd, const std::vector<std::pair<std::wstring, std::wstring>>& spawnEnv, bool considerApiError, bool considerUserInterrupt) noexcept
    {
        ForkContinuationOutlook outlook;
        try
        {
            outlook.sourceRunning = sourceRunning;
            outlook.tail = ClassifyResumeContinuationForSession(sourceId);
            if (outlook.tail.reason == L"no transcript")
            {
                outlook.why = L"the source has no transcript (the fork starts fresh)";
                return outlook;
            }
            // Situation A — Claude Code continues the turn in the fork by itself. The switch first: with it off, Claude Code
            // only PREPARES the continuation, and a fork waits whatever its source was doing — there is nothing to stop.
            outlook.autoContinue = ResolveClaudeAutoContinue(cwd, spawnEnv);
            if (outlook.autoContinue.on && sourceRunning)
            {
                outlook.ask = true;
                return outlook;
            }
            // Situation B's plan, read before A is answered: an error that CUT a response keeps B's question, which quotes the error and
            // whose answers take it back, also where Claude Code would go on by itself. It does when the cut response had been
            // thinking alone: the loader throws such a row away, and the tail walk goes past the error (measured on 2.1.322 and
            // 2.1.355, 2026-12-24). An error BEFORE any output stays A's.
            if (considerApiError)
            {
                outlook.apiErrorPlan = PlanApiErrorRewindForSession(sourceId);
            }
            const bool errorOffered = considerApiError && ApiErrorTakeBackContinues(outlook.apiErrorPlan);
            const bool errorCutResponse = errorOffered && outlook.apiErrorPlan.partialRows > 0;
            if (outlook.autoContinue.on && GoesOn(outlook.tail) && !errorCutResponse)
            {
                outlook.ask = true;
                return outlook;
            }
            // Situation B (2026-11-06) — the source's turn died on an API error after output began: its half-response reads
            // as a finished turn (so A said no), and only Agentmaster's take-back would let a fork continue it. Offered only
            // when the take-back lands on a row Claude Code continues from (a tool result, a prompt); asked whatever the switch
            // says, because "Fork uninterrupted" sets it for the fork's start when no settings file decides.
            if (errorOffered)
            {
                outlook.apiError = true;
                outlook.ask = true;
                return outlook;
            }
            // Situation D (2026-12-24) — A again, hidden: the source's turn was cut off, but Claude Code sees only the rows over it (its
            // own continuation that never got a reply, what the user ran beside it) and would wait in the fork. Agentmaster's
            // take-back makes it A, so the question and its words are A's, and `tail` says what the fork then does. Only with the
            // switch on: without it nothing would go on after the take-back either.
            if (outlook.autoContinue.on)
            {
                outlook.buriedPlan = PlanBuriedTurnForSession(sourceId);
                if (outlook.buriedPlan.verdict == BuriedTurnVerdict::TakeBack)
                {
                    outlook.buriedTurn = true;
                    outlook.tail = outlook.buriedPlan.resume;
                    outlook.ask = true;
                    return outlook;
                }
            }
            // Situation C (2026-11-06) — the source's turn ended in the USER's interrupt (Esc), a finished turn to Claude Code's
            // resume: a fork waits at it unless Agentmaster takes the interrupt back for it (RewindInterruptTailForForkSource,
            // the restart's first-question planner). Asked whatever the switch says, as B is.
            if (considerUserInterrupt)
            {
                outlook.interruptPlan = PlanInterruptRewindForSession(sourceId);
                if (outlook.interruptPlan.verdict == InterruptRewindVerdict::Rewind)
                {
                    outlook.userInterrupt = true;
                    outlook.ask = true;
                    return outlook;
                }
            }
            if (!outlook.autoContinue.on)
            {
                outlook.why = std::wstring{ kClaudeResumeInterruptedTurnEnv } + L" is off (" + outlook.autoContinue.source + L") \x2014 a fork does not continue a turn by itself";
                return outlook;
            }
            outlook.why = L"the source's turn is finished (" + outlook.tail.tailKind + (outlook.tail.reason.empty() ? std::wstring{} : (L": " + outlook.tail.reason)) + L")";
        }
        catch (...)
        {
            LogSwallowedException(L"AssessForkContinuation");
            outlook = ForkContinuationOutlook{};
            outlook.why = L"the assessment failed (see the [exc] line above)";
        }
        return outlook;
    }

    RestartContinuationOutlook AssessRestartContinuation(std::wstring_view sessionId, std::wstring_view forkParentId, bool turnRunning, std::wstring_view cwd, const std::vector<std::pair<std::wstring, std::wstring>>& spawnEnv, bool considerApiError) noexcept
    {
        RestartContinuationOutlook outlook;
        try
        {
            outlook.turnRunning = turnRunning;
            outlook.conversationId = std::wstring{ sessionId };
            outlook.tail = ClassifyResumeContinuationForSession(sessionId);
            if (outlook.tail.reason == L"no transcript")
            {
                // BuildClaudeRestartSpec's order: the own transcript wins; without one a fork RE-FORKS its source into the same
                // id (the restarted claude then reads the SOURCE's tail); without either the restart starts a fresh
                // conversation under the same id, which has no turn to continue.
                if (forkParentId.empty())
                {
                    outlook.why = L"the session has no transcript yet (the restart starts it fresh)";
                    return outlook;
                }
                outlook.reforks = true;
                outlook.conversationId = std::wstring{ forkParentId };
                outlook.tail = ClassifyResumeContinuationForSession(forkParentId);
                if (outlook.tail.reason == L"no transcript")
                {
                    outlook.why = L"neither the fork nor its source has a transcript (the restart starts it fresh)";
                    return outlook;
                }
            }
            // Situation A — the restarted claude continues the turn by itself. The switch first, as for a fork: with it off the
            // restarted claude waits whatever the turn was doing.
            outlook.autoContinue = ResolveClaudeAutoContinue(cwd, spawnEnv);
            if (outlook.autoContinue.on && turnRunning)
            {
                outlook.ask = true;
                return outlook;
            }
            // Situation B's plan before A's answer, as in AssessForkContinuation: an error that cut a response keeps B's question, also
            // where the cut response had been thinking alone and Claude Code would go on by itself (measured 2026-12-24).
            if (considerApiError)
            {
                outlook.apiErrorPlan = PlanApiErrorRewindForSession(outlook.conversationId);
            }
            const bool errorOffered = considerApiError && ApiErrorTakeBackContinues(outlook.apiErrorPlan);
            const bool errorCutResponse = errorOffered && outlook.apiErrorPlan.partialRows > 0;
            if (outlook.autoContinue.on && GoesOn(outlook.tail) && !errorCutResponse)
            {
                outlook.ask = true;
                return outlook;
            }
            // Situation B (2026-11-06) — the turn died on an API error after output began (its half-response reads as a finished
            // turn, so A said no) and Agentmaster's take-back would let the restarted claude continue it: the restart's own
            // API-error rewind for a resume, the fork-source take-back for a re-fork. Offered only when the take-back lands on a
            // row Claude Code continues from, whatever the switch says ("Restart uninterrupted" sets it for this start when no
            // settings file decides).
            if (errorOffered)
            {
                outlook.apiError = true;
                outlook.ask = true;
                return outlook;
            }
            // Situation D (2026-12-24, session 6c43a7ab: a restart that asked nothing and resumed nothing) — A again, hidden: the turn
            // was cut off, but the conversation ends in rows Claude Code waits at (its own "Continue from where you left off." that
            // was cut before a reply, what the user ran beside the turn). The restart's take-back makes it A, so the question and
            // its words are A's, and `tail` says what the restarted claude then does. Only with the switch on, as A.
            if (outlook.autoContinue.on)
            {
                outlook.buriedPlan = PlanBuriedTurnForSession(outlook.conversationId);
                if (outlook.buriedPlan.verdict == BuriedTurnVerdict::TakeBack)
                {
                    outlook.buriedTurn = true;
                    outlook.tail = outlook.buriedPlan.resume;
                    outlook.ask = true;
                    return outlook;
                }
            }
            if (!outlook.autoContinue.on)
            {
                outlook.why = std::wstring{ kClaudeResumeInterruptedTurnEnv } + L" is off (" + outlook.autoContinue.source + L") \x2014 the restarted claude does not continue a turn by itself";
                return outlook;
            }
            outlook.why = std::wstring{ outlook.reforks ? L"the fork source's turn is finished (" : L"the turn is finished (" } + outlook.tail.tailKind +
                          (outlook.tail.reason.empty() ? std::wstring{} : (L": " + outlook.tail.reason)) + L")";
        }
        catch (...)
        {
            // Rule #18. Recovery: "do not ask" — the restart then goes as it always did (the turn continues by itself).
            LogSwallowedException(L"AssessRestartContinuation");
            outlook = RestartContinuationOutlook{};
            outlook.why = L"the assessment failed (see the [exc] line above)";
        }
        return outlook;
    }

    ProcessExitWait::~ProcessExitWait()
    {
        _CloseAll();
    }

    ProcessExitWait::ProcessExitWait(ProcessExitWait&& other) noexcept :
        _procs(std::move(other._procs))
    {
        other._procs.clear();
    }

    ProcessExitWait& ProcessExitWait::operator=(ProcessExitWait&& other) noexcept
    {
        if (this != &other)
        {
            _CloseAll();
            _procs = std::move(other._procs);
            other._procs.clear();
        }
        return *this;
    }

    void ProcessExitWait::_CloseAll() noexcept
    {
        for (auto& [pid, h] : _procs)
        {
            if (h)
            {
                ::CloseHandle(static_cast<HANDLE>(h));
            }
        }
        _procs.clear();
    }

    ProcessExitWait ProcessExitWait::ForSession(std::wstring_view sessionId) noexcept
    {
        ProcessExitWait w;
        if (sessionId.empty())
        {
            return w;
        }
        try
        {
            std::unordered_set<uint32_t> seen;
            for (const auto& row : ReadSessionPresence())
            {
                if (row.pid == 0 || !SessionIdEq(row.sessionId, sessionId) || !seen.insert(row.pid).second)
                {
                    continue;
                }
                // SYNCHRONIZE for the wait, limited query for the creation time. A process we may not open
                // (gone already, or elevated beyond our reach) cannot be waited on and is left out.
                const HANDLE h = ::OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, row.pid);
                if (!h)
                {
                    continue;
                }
                if (::WaitForSingleObject(h, 0) != WAIT_TIMEOUT)
                {
                    ::CloseHandle(h); // exited already (its heartbeat file lingers after a crash)
                    continue;
                }
                // The PID-reuse guard, on the HANDLE we will wait on: the heartbeat must be this process's
                // (procStart == its creation time), else a recycled pid would make us wait on a stranger.
                FILETIME created{}, exited{}, kernel{}, user{};
                const int64_t startMs = ::GetProcessTimes(h, &created, &exited, &kernel, &user) ? FileTimeToUnixMsLocal(created) : 0;
                if (!PresenceRowMatchesProcess(row, startMs))
                {
                    ::CloseHandle(h);
                    continue;
                }
                w._procs.emplace_back(row.pid, h);
            }
        }
        catch (...)
        {
            LogSwallowedException(L"ProcessExitWait::ForSession");
        }
        return w;
    }

    bool ProcessExitWait::WaitAll(uint32_t timeoutMs) noexcept
    {
        // One deadline for all of them: the processes exit concurrently, so the total wait is the slowest
        // one, never the sum.
        const ULONGLONG deadline = ::GetTickCount64() + timeoutMs;
        for (const auto& [pid, h] : _procs)
        {
            const ULONGLONG now = ::GetTickCount64();
            const DWORD left = now >= deadline ? 0 : static_cast<DWORD>(std::min<ULONGLONG>(deadline - now, INFINITE - 1));
            if (::WaitForSingleObject(static_cast<HANDLE>(h), left) != WAIT_OBJECT_0)
            {
                return false;
            }
        }
        return true;
    }

    std::vector<uint32_t> ProcessExitWait::Pids() const
    {
        std::vector<uint32_t> pids;
        pids.reserve(_procs.size());
        for (const auto& [pid, h] : _procs)
        {
            pids.push_back(pid);
        }
        return pids;
    }

    std::vector<uint32_t> LiveClaudeProcessesForSession(std::wstring_view sessionId) noexcept
    {
        try
        {
            return ProcessExitWait::ForSession(sessionId).Pids();
        }
        catch (...)
        {
            LogSwallowedException(L"LiveClaudeProcessesForSession");
            return {};
        }
    }
}
