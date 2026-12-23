// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// ======================================================================================
// Agentmaster ProcessInspect -- Fleet Observer primitives (6 partial files)
// Out-of-band process/transcript inspection (OBSERVER.md): PEB reads, transcript resolution +
// content, Codex rollout, the session-end.js summary analyzer, and window activation. Plain C++
// (no WinRT/PCH). Split from the former 4950-line ProcessInspect.cpp by section; all share the
// ProcessInspect.Internal.h primitives. The public API is declared in ProcessInspect.h.
//
// Partial files in this group (★ marks THIS file):
//   ProcessInspect.cpp             - CORE: process enumeration (Toolhelp) + PEB facts read/classify
//   ProcessInspect.Internal.h      - shared file-local primitives: x64 PEB reads, string/file helpers, transcript globbing (anonymous namespace, a per-TU copy)
//   ProcessInspect.Transcript.cpp  - Claude transcript resolution + timing/title/prompts + git plumbing + Codex (C1) facts/rollout
// ★ ProcessInspect.Content.cpp     - conversation-text read + the session-end.js summary analyzer + Codex (C2) rollout-tail state
//   ProcessInspect.Window.cpp      - Bring Window To Front (its own UIA-helper anon ns + the public window/tab-pick API)
//   ProcessInspect.Summary.cpp     - the shared summary-box renderers (the per-tab overlay + the Sessions page)
// ======================================================================================
//
// Agentmaster engine TU. ProcessInspect CONTENT: conversation-text read, the session-end.js summary analyzer (AnalyzeSessionTranscript / lineage / duration / plan-file + Se* noise) and Codex (Phase C2) rollout-tail state. Partial TU of ProcessInspect.cpp.
#include "ProcessInspect.h"

#include <windows.h>
#include <appmodel.h> // GetPackageFamilyName (host terminal: real WT vs Agentmaster vs Dev)
#include <tlhelp32.h> // CreateToolhelp32Snapshot

// Bring Window To Front (BringClaudeWindowToFront): COM + UI Automation client for the WT tab
// pick. Raw COM via WRL ComPtr — still no WinRT, still standalone-harness friendly. The explicit
// objbase/oleauto includes keep this TU independent of WIN32_LEAN_AND_MEAN trimming windows.h.
#include <objbase.h> // CoInitializeEx / CoCreateInstance
#include <oleauto.h> // SysStringLen / SysFreeString (UIA names are BSTRs)
#include <UIAutomation.h> // IUIAutomation* (tab enumeration + SelectionItem.Select)
#include <wrl/client.h> // Microsoft::WRL::ComPtr

#include <algorithm>
#include <condition_variable> // the analyze-cache in-flight serialization (one whole-file analyze per key)
#include <cstring> // std::memmove / std::memcpy - the base64 scrub compacts in place
#include <cwctype> // towlower (tab-name heuristics)
#include <mutex> // the analyze-cache lock
#include <string_view>
#include <unordered_map>
#include <unordered_set>

#include "ClaudeSpawn.h" // ClaudeProjectsDir() — the live Claude transcript root
#include "Json.h" // transcript line parsing (ReadTranscriptInfo)
#include "TranscriptStore.h" // IsNoiseUserPrompt + PickDisplayTitle (the shared prompt-noise + title-precedence rules)
#include "SessionScanner.h" // IsTerminalStopReason + IsUserInterruptMarker — the turn-END predicates the MOST RECENT sort's tail walk shares with the state reconciler
#include "ProcessInspect.Internal.h" // the shared file-local PEB/string/file primitives

namespace Agentmaster
{
    // Agentmaster (analyze footprint): elide huge base64 blobs (pasted-image "data" payloads) from raw
    // transcript UTF-8 before the summary/display readers widen + parse it — see ProcessInspect.h. The
    // scan is byte-level and ASCII-driven (base64 is pure ASCII, so it composes with UTF-8 safely): a
    // candidate is a '"' followed by an unbroken [A-Za-z0-9+/]{kMinRun,} run (+ optional '=' padding)
    // closed by another '"' — i.e. a JSON string whose ENTIRE value is one giant base64 run. Only such
    // whole-string blobs are rewritten (prose/code strings break the run with spaces, escapes, or
    // punctuation long before 4 KiB; a giant bare NUMBER outside a string never sits between quotes),
    // so surrounding JSON stays valid and no displayed text field is ever altered. A blob whose closing
    // quote is past the read window (a truncated head read cut mid-image) is left alone — its line
    // fails json::Parse downstream anyway. Returns the input unchanged (zero-copy) when nothing
    // qualifies. Pure + total.
    //
    // The rewrite is IN PLACE (TRANSCRIPT_PERF.md P5): every elision replaces a run of at least kMinRun bytes with a
    // placeholder of ~30, so the output never grows past the input read so far - the write cursor stays at or behind the
    // bytes already consumed - and the kept text is moved down within the same buffer (memmove: the ranges may overlap).
    // No second buffer and no regrowth: the old copy reserved a quarter of the input, and a mostly-text 500 MB transcript
    // with a few images regrew it four or five times (2.8 s of std::string::append in a traced 14.6 s render).
    std::string ScrubLargeBase64Payloads(std::string bytes)
    {
        static constexpr size_t kMinRun = 4096; // ~3 KiB of binary — no legit prose/code string is one unbroken run this long
        const auto isB64 = [](unsigned char c) {
            return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '+' || c == '/';
        };
        const size_t n = bytes.size();
        size_t written = 0; // the output so far is bytes[0, written) (meaningful only once eliding)
        size_t copied = 0; // input bytes [0, copied) are already in the output; always written <= copied
        bool elided = false;
        size_t i = 0;
        while (i < n)
        {
            if (bytes[i] != '"')
            {
                ++i;
                continue;
            }
            // Candidate string start: measure the base64 run right after the opening quote.
            size_t j = i + 1;
            while (j < n && isB64(static_cast<unsigned char>(bytes[j])))
            {
                ++j;
            }
            const size_t runLen = j - (i + 1);
            size_t runEnd = j;
            while (runEnd < n && bytes[runEnd] == '=' && runEnd - (i + 1) - runLen < 2)
            {
                ++runEnd; // up to two padding '='
            }
            if (runLen >= kMinRun && runEnd < n && bytes[runEnd] == '"')
            {
                // Whole-string blob: keep the quotes, replace the value with a short placeholder. The text since the last
                // blob (with this string's opening quote) moves down to the write cursor first.
                elided = true;
                const size_t keep = (i + 1) - copied;
                if (written != copied)
                {
                    std::memmove(bytes.data() + written, bytes.data() + copied, keep);
                }
                written += keep;
                const std::string placeholder = "<base64 " + std::to_string(runEnd - (i + 1)) + " chars elided>";
                // Within the run being dropped: written + placeholder.size() <= i + 1 + runLen <= runEnd, never past an
                // input byte still to be read.
                std::memcpy(bytes.data() + written, placeholder.data(), placeholder.size());
                written += placeholder.size();
                copied = runEnd; // resume at the closing quote
                i = runEnd + 1;
                continue;
            }
            // Not a blob: skip past what we scanned (never rescan the run).
            i = (j > i + 1) ? j : i + 1;
        }
        if (!elided)
        {
            return bytes; // common case (no images): untouched, no copy
        }
        const size_t tail = n - copied;
        std::memmove(bytes.data() + written, bytes.data() + copied, tail);
        bytes.resize(written + tail);
        return bytes;
    }

    static std::wstring ReadConversationTextImpl(std::wstring_view transcriptPath, bool codex, size_t maxBytes);
    // Agentmaster (extra-safe): never let a transcript-read throw escape into a background coroutine (the
    // copy-transcript action) -- contain it and return empty. See AnalyzeSessionTranscript.
    std::wstring ReadConversationText(std::wstring_view transcriptPath, bool codex, size_t maxBytes)
    {
        try
        {
            return ReadConversationTextImpl(transcriptPath, codex, maxBytes);
        }
        catch (...)
        {
            OutputDebugStringW(L"[Agentmaster] ReadConversationText: swallowed parse exception (no crash)\n");
            LogSwallowedException(L"ReadConversationText"); // + hooks.log: OutputDebugString needs a live debugger
            return {};
        }
    }
    static std::wstring ReadConversationTextImpl(std::wstring_view transcriptPath, bool codex, size_t maxBytes)
    {
        if (transcriptPath.empty())
        {
            return {};
        }
        const std::wstring path{ transcriptPath };
        // Scrub pasted-image base64 blobs BEFORE widening (analyze-footprint; the copied text never
        // contains image bytes anyway — the elide placeholder lives in fields no text block reads).
        const std::string bytes = ScrubLargeBase64Payloads(ReadFileHead(path, maxBytes));
        if (bytes.empty())
        {
            return {};
        }
        const bool truncated = (maxBytes != 0); // a head read may end mid-line -> skip the last segment
        const std::wstring wide = Utf8ToWide(bytes);

        // Agentmaster (revert-aware DISPLAY): the COPIED transcript must be the LIVE conversation only —
        // the chain from the current leaf to root — so a double-ESC rewind's abandoned (interleaved)
        // branch is excluded. Claude only: a Codex rollout is linear (no parentUuid tree), and
        // ActiveBranchUuids returns empty for it anyway. Empty on a truncated head read (no tail leaf
        // marker). SEARCH is a separate path (it keeps every line). See TranscriptStore::ActiveBranchUuids.
        const std::unordered_set<std::wstring> activeBranch = (!codex && !truncated) ? ActiveBranchUuids(wide) : std::unordered_set<std::wstring>{};
        std::unordered_set<std::wstring> seenUuids; // message uuids already emitted — a later occurrence is a re-written copy

        std::wstring out;
        const auto emit = [&out](const wchar_t* who, std::wstring t) {
            // Trim surrounding whitespace/newlines so blocks pack cleanly.
            while (!t.empty() && (t.back() == L'\n' || t.back() == L'\r' || t.back() == L' ' || t.back() == L'\t'))
            {
                t.pop_back();
            }
            size_t b = 0;
            while (b < t.size() && (t[b] == L'\n' || t[b] == L'\r' || t[b] == L' ' || t[b] == L'\t'))
            {
                ++b;
            }
            if (b)
            {
                t.erase(0, b);
            }
            if (t.empty())
            {
                return;
            }
            if (!out.empty())
            {
                out += L"\n\n";
            }
            out += who;
            out += L":\n";
            out += t;
        };

        size_t start = 0;
        for (size_t i = 0; i <= wide.size(); ++i)
        {
            if (i < wide.size() && wide[i] != L'\n')
            {
                continue;
            }
            if (i == wide.size() && truncated)
            {
                break;
            }
            std::wstring_view line(wide.data() + start, i - start);
            start = i + 1;
            while (!line.empty() && line.back() == L'\r')
            {
                line.remove_suffix(1);
            }
            if (line.empty())
            {
                continue;
            }
            const auto parsed = json::Parse(line);
            if (!parsed || parsed->type != json::Value::Type::Obj)
            {
                continue;
            }
            const auto& obj = *parsed;

            if (codex)
            {
                // Codex rollout: the CLEAN visible messages are event_msg/{user_message,agent_message};
                // reasoning, tool calls, response_item context blobs, etc. are all skipped.
                if (obj.StrAt(L"type") != L"event_msg")
                {
                    continue;
                }
                const auto* pl = obj.Find(L"payload");
                if (!pl || pl->type != json::Value::Type::Obj)
                {
                    continue;
                }
                const std::wstring pt = pl->StrAt(L"type");
                if (pt == L"user_message")
                {
                    const std::wstring msg = pl->StrAt(L"message");
                    if (!msg.empty() && !IsNoiseUserPrompt(msg))
                    {
                        emit(L"User", msg);
                    }
                }
                else if (pt == L"agent_message")
                {
                    emit(L"Assistant", pl->StrAt(L"message"));
                }
                continue;
            }

            // Agentmaster (HOOKS.md "Compaction" — re-appended history): a uuid seen earlier in the file is
            // a re-written COPY (a legacy resume re-appended whole histories); emit each message once, at
            // its first — authentic — position. (Kept in lockstep with ReadConversationFollowupTextImpl.)
            if (const std::wstring uuid = obj.StrAt(L"uuid"); !uuid.empty() && !seenUuids.insert(uuid).second)
            {
                continue;
            }
            // Agentmaster (revert-aware): skip a Claude line on a rewound-away branch (its uuid isn't on
            // the active leaf->root chain), so the copied transcript reflects the live conversation only.
            // Empty activeBranch (head read / no leaf marker) => keep all.
            if (!activeBranch.empty())
            {
                if (const std::wstring uuid = obj.StrAt(L"uuid"); !uuid.empty() && activeBranch.count(uuid) == 0)
                {
                    continue;
                }
            }
            // Claude transcript: type user/assistant only; drop meta/compact/sidechain turns.
            const std::wstring lineType = obj.StrAt(L"type");
            const bool isUser = (lineType == L"user");
            const bool isAssistant = (lineType == L"assistant");
            if ((!isUser && !isAssistant) || obj.BoolAt(L"isMeta") || obj.BoolAt(L"isCompactSummary") || obj.BoolAt(L"isSidechain"))
            {
                continue;
            }
            const auto* msg = obj.Find(L"message");
            if (!msg || msg->type != json::Value::Type::Obj)
            {
                continue;
            }
            const auto* content = msg->Find(L"content");
            if (!content)
            {
                continue;
            }
            std::wstring text;
            bool hasToolResult = false;
            if (content->type == json::Value::Type::Str)
            {
                text = content->str;
            }
            else if (content->type == json::Value::Type::Arr)
            {
                for (const auto& blk : content->arr)
                {
                    if (blk.type != json::Value::Type::Obj)
                    {
                        continue;
                    }
                    const std::wstring bt = blk.StrAt(L"type");
                    if (bt == L"tool_result")
                    {
                        hasToolResult = true; // a tool-result turn (user role), not a human message
                        break;
                    }
                    if (bt == L"text")
                    {
                        if (!text.empty())
                        {
                            text += L"\n";
                        }
                        text += blk.StrAt(L"text");
                    }
                    // tool_use / thinking / image / etc. -> skipped (only visible TEXT is kept)
                }
            }
            if (isUser)
            {
                if (hasToolResult || text.empty() || IsNoiseUserPrompt(text))
                {
                    continue; // tool-result turn, empty, or a control marker — not a human message
                }
                emit(L"User", text);
            }
            else // assistant
            {
                if (text.empty())
                {
                    continue; // a pure tool_use / thinking turn — no visible assistant text
                }
                emit(L"Assistant", text);
            }
        }
        return out;
    }

    static std::wstring ReadConversationFollowupTextImpl(std::wstring_view transcriptPath, bool codex, size_t maxBytes);
    // Agentmaster ("Transcript Followup"): the same never-throw containment as ReadConversationText
    // above — the caller is a background fire_and_forget (the copy action), where an escaped parse
    // throw would winrt::terminate() the whole app. Degrade to empty (== no copy).
    std::wstring ReadConversationFollowupText(std::wstring_view transcriptPath, bool codex, size_t maxBytes)
    {
        try
        {
            return ReadConversationFollowupTextImpl(transcriptPath, codex, maxBytes);
        }
        catch (...)
        {
            OutputDebugStringW(L"[Agentmaster] ReadConversationFollowupText: swallowed parse exception (no crash)\n");
            LogSwallowedException(L"ReadConversationFollowupText"); // + hooks.log: OutputDebugString needs a live debugger
            return {};
        }
    }
    // The U+276F/U+25CF PER-TURN brief (the "Transcript Followup" copy — AgentCopyActions.h code 8):
    // a "<Legend>" header naming the two markers, then every turn as
    //     U+276F <the user message, whole>
    //     U+25CF <the assistant's message at the END of that turn>
    // The U+25CF is the turn's LAST visible assistant text (each later text supersedes the previous,
    // so a mid-turn "working on it" note never survives past the final answer); a turn whose reply
    // never came (still running / interrupted / thinking-only) shows just its U+276F block, and a
    // type-ahead batch (several prompts consumed by one turn) folds its U+276F lines into ONE
    // paragraph over the shared reply. Continuation lines indent 2 spaces (the marker + its space)
    // so a block reads aligned under its marker; interior empty lines stay empty; paragraphs (==
    // turns) are blank-line separated. Empty when no visible message exists (never legend-only).
    //
    // ⚠ The read + WALK + FILTERS below are ReadConversationTextImpl's, VERBATIM (the base64 scrub,
    // the re-written-copy skip, the live-branch skip, type user/assistant only, no meta/compact/sidechain, tool_result turns
    // dropped, only `text` blocks visible, IsNoiseUserPrompt on user prompts, the Codex event_msg
    // user_message/agent_message pair) — a deliberate lockstep COPY, not a shared walker, so the
    // long-standing formatter above stays byte-identical (the AgentStatusColors/StateColor
    // precedent). A filter change must land in BOTH loops, or the two Transcript copies drift.
    static std::wstring ReadConversationFollowupTextImpl(std::wstring_view transcriptPath, bool codex, size_t maxBytes)
    {
        if (transcriptPath.empty())
        {
            return {};
        }
        const std::wstring path{ transcriptPath };
        // Scrub pasted-image base64 blobs BEFORE widening (analyze-footprint; the copied text never
        // contains image bytes anyway — the elide placeholder lives in fields no text block reads).
        const std::string bytes = ScrubLargeBase64Payloads(ReadFileHead(path, maxBytes));
        if (bytes.empty())
        {
            return {};
        }
        const bool truncated = (maxBytes != 0); // a head read may end mid-line -> skip the last segment
        const std::wstring wide = Utf8ToWide(bytes);
        // Revert-aware DISPLAY, exactly like ReadConversationTextImpl: only the LIVE conversation —
        // the chain from the current leaf to root — so a rewound-away branch is excluded.
        const std::unordered_set<std::wstring> activeBranch = (!codex && !truncated) ? ActiveBranchUuids(wide) : std::unordered_set<std::wstring>{};

        // The markers, by code point so this source stays pure-ASCII (the PromptAnchor.h idiom):
        // U+276F = the user's prompt caret (Claude's own input-box glyph), U+25CF = the TUI's
        // assistant output bullet — the two glyphs the terminal itself teaches the reader.
        static constexpr const wchar_t* kUserMark = L"\u276F";
        static constexpr const wchar_t* kReplyMark = L"\u25CF";

        std::unordered_set<std::wstring> seenUuids; // message uuids already emitted — a later occurrence is a re-written copy
        std::wstring turns; // the marker blocks; the legend is prepended at the end, only when a turn exists
        std::wstring lastReply; // the current turn's would-be FINAL reply (each later assistant text supersedes it)
        bool turnOpen = false; // a U+276F block emitted whose reply hasn't been — the U+25CF (or a batch's next U+276F) glues onto it

        // Append "<marker> <text>" to `turns`: trimmed exactly like ReadConversationText's emit,
        // every continuation line indented 2 spaces, interior \r dropped (CRLF -> LF), interior
        // EMPTY lines left unpadded (no trailing spaces), no trailing newline. Separation is decided
        // here too: glue == same paragraph/turn (single newline), else a blank line starts a new
        // one. Returns whether anything was emitted (a whitespace-only message is not a message).
        const auto appendBlock = [&turns](const wchar_t* marker, bool glue, std::wstring t) {
            while (!t.empty() && (t.back() == L'\n' || t.back() == L'\r' || t.back() == L' ' || t.back() == L'\t'))
            {
                t.pop_back();
            }
            size_t b = 0;
            while (b < t.size() && (t[b] == L'\n' || t[b] == L'\r' || t[b] == L' ' || t[b] == L'\t'))
            {
                ++b;
            }
            if (b)
            {
                t.erase(0, b);
            }
            if (t.empty())
            {
                return false;
            }
            if (!turns.empty())
            {
                turns += glue ? L"\n" : L"\n\n";
            }
            turns += marker;
            turns += L' ';
            bool atLineStart = false;
            for (const wchar_t ch : t)
            {
                if (ch == L'\r')
                {
                    continue; // CRLF -> LF (the edges are already trimmed; this drops interior \r)
                }
                if (ch == L'\n')
                {
                    turns += L'\n';
                    atLineStart = true;
                    continue;
                }
                if (atLineStart)
                {
                    turns += L"  "; // align the continuation under the marker + its space
                    atLineStart = false;
                }
                turns += ch;
            }
            return true;
        };
        // Seal the previous turn: emit its buffered final reply, glued onto its own U+276F block. A
        // reply that trims to nothing leaves the turn open, so an answerless prompt and its
        // successor still fold into one paragraph instead of stranding a stray separator.
        const auto flushReply = [&]() {
            if (lastReply.empty())
            {
                return;
            }
            if (appendBlock(kReplyMark, /*glue*/ turnOpen, std::move(lastReply)))
            {
                turnOpen = false;
            }
            lastReply.clear();
        };
        const auto onUser = [&](std::wstring t) {
            flushReply(); // any buffered reply belongs to the PREVIOUS turn — close it first
            if (appendBlock(kUserMark, /*glue*/ turnOpen, std::move(t)))
            {
                turnOpen = true;
            }
        };

        size_t start = 0;
        for (size_t i = 0; i <= wide.size(); ++i)
        {
            if (i < wide.size() && wide[i] != L'\n')
            {
                continue;
            }
            if (i == wide.size() && truncated)
            {
                break;
            }
            std::wstring_view line(wide.data() + start, i - start);
            start = i + 1;
            while (!line.empty() && line.back() == L'\r')
            {
                line.remove_suffix(1);
            }
            if (line.empty())
            {
                continue;
            }
            const auto parsed = json::Parse(line);
            if (!parsed || parsed->type != json::Value::Type::Obj)
            {
                continue;
            }
            const auto& obj = *parsed;

            if (codex)
            {
                // Codex rollout: the CLEAN visible messages are event_msg/{user_message,agent_message};
                // reasoning, tool calls, response_item context blobs, etc. are all skipped.
                if (obj.StrAt(L"type") != L"event_msg")
                {
                    continue;
                }
                const auto* pl = obj.Find(L"payload");
                if (!pl || pl->type != json::Value::Type::Obj)
                {
                    continue;
                }
                const std::wstring pt = pl->StrAt(L"type");
                if (pt == L"user_message")
                {
                    std::wstring msg = pl->StrAt(L"message");
                    if (!msg.empty() && !IsNoiseUserPrompt(msg))
                    {
                        onUser(std::move(msg));
                    }
                }
                else if (pt == L"agent_message")
                {
                    if (std::wstring msg = pl->StrAt(L"message"); !msg.empty())
                    {
                        lastReply = std::move(msg); // the turn's LAST agent message wins (an empty one is invisible, never a supersede)
                    }
                }
                continue;
            }

            // Agentmaster (HOOKS.md "Compaction" — re-appended history): each message once, at its first
            // occurrence — ReadConversationTextImpl's copy skip, verbatim (the lockstep rule above).
            if (const std::wstring uuid = obj.StrAt(L"uuid"); !uuid.empty() && !seenUuids.insert(uuid).second)
            {
                continue;
            }
            // Agentmaster (revert-aware): skip a Claude line on a rewound-away branch (its uuid isn't on
            // the active leaf->root chain), so the copied brief reflects the live conversation only.
            // Empty activeBranch (head read / no leaf marker) => keep all.
            if (!activeBranch.empty())
            {
                if (const std::wstring uuid = obj.StrAt(L"uuid"); !uuid.empty() && activeBranch.count(uuid) == 0)
                {
                    continue;
                }
            }
            // Claude transcript: type user/assistant only; drop meta/compact/sidechain turns.
            const std::wstring lineType = obj.StrAt(L"type");
            const bool isUser = (lineType == L"user");
            const bool isAssistant = (lineType == L"assistant");
            if ((!isUser && !isAssistant) || obj.BoolAt(L"isMeta") || obj.BoolAt(L"isCompactSummary") || obj.BoolAt(L"isSidechain"))
            {
                continue;
            }
            const auto* msg = obj.Find(L"message");
            if (!msg || msg->type != json::Value::Type::Obj)
            {
                continue;
            }
            const auto* content = msg->Find(L"content");
            if (!content)
            {
                continue;
            }
            std::wstring text;
            bool hasToolResult = false;
            if (content->type == json::Value::Type::Str)
            {
                text = content->str;
            }
            else if (content->type == json::Value::Type::Arr)
            {
                for (const auto& blk : content->arr)
                {
                    if (blk.type != json::Value::Type::Obj)
                    {
                        continue;
                    }
                    const std::wstring bt = blk.StrAt(L"type");
                    if (bt == L"tool_result")
                    {
                        hasToolResult = true; // a tool-result turn (user role), not a human message
                        break;
                    }
                    if (bt == L"text")
                    {
                        if (!text.empty())
                        {
                            text += L"\n";
                        }
                        text += blk.StrAt(L"text");
                    }
                    // tool_use / thinking / image / etc. -> skipped (only visible TEXT is kept)
                }
            }
            if (isUser)
            {
                if (hasToolResult || text.empty() || IsNoiseUserPrompt(text))
                {
                    continue; // tool-result turn, empty, or a control marker — not a human message
                }
                onUser(std::move(text));
            }
            else // assistant
            {
                if (text.empty())
                {
                    continue; // a pure tool_use / thinking turn — no visible assistant text
                }
                lastReply = std::move(text); // the turn's LAST visible text wins (supersedes a mid-turn note)
            }
        }
        flushReply(); // the final turn's reply (a no-op when the conversation ended answerless)
        if (turns.empty())
        {
            return {}; // no visible message — never a legend-only copy
        }
        std::wstring out;
        out.reserve(turns.size() + 96);
        out += L"<Legend>\n";
        out += kUserMark;
        out += L" The user message\n";
        out += kReplyMark;
        out += L" The assistant message\n";
        out += L"</Legend>\n\n"; // a CLOSED legend block (the user's exact spec), then the turns
        out += turns;
        return out;
    }

    // --- session-end.js port helpers (TAB_OVERLAY.md summary panel) ---
    static std::wstring SeBasename(const std::wstring& fp)
    {
        const auto pos = fp.find_last_of(L"/\\");
        return pos == std::wstring::npos ? fp : fp.substr(pos + 1);
    }
    static bool SeIsPlansPath(const std::wstring& fp)
    {
        std::wstring n = fp; // normalize separators + case, then look for a /plans/ segment (JS: /[/\\]plans[/\\]/i)
        for (auto& c : n)
        {
            if (c == L'\\')
                c = L'/';
            else if (c >= L'A' && c <= L'Z')
                c = static_cast<wchar_t>(c - L'A' + L'a');
        }
        return n.find(L"/plans/") != std::wstring::npos;
    }
    // Agentmaster (summary file labels): ASCII case-insensitive component equality — the two folder
    // names the scratchpad shape keys on (`claude`, `scratchpad`) are ASCII, and a Windows temp path
    // may carry them in any casing.
    static bool SeComponentIs(std::wstring_view part, std::wstring_view nameLower)
    {
        if (part.size() != nameLower.size())
        {
            return false;
        }
        for (size_t i = 0; i < part.size(); ++i)
        {
            wchar_t c = part[i];
            if (c >= L'A' && c <= L'Z')
            {
                c = static_cast<wchar_t>(c - L'A' + L'a');
            }
            if (c != nameLower[i])
            {
                return false;
            }
        }
        return true;
    }
    // The label prefix a session-scratchpad file wears (see SeSummaryFileLabel in the header). The
    // ONLY label form that carries a separator — a bare basename never does — so "starts with this"
    // is an exact test for "a scratchpad entry" (SeSummaryLabelLess groups them last on it).
    static constexpr std::wstring_view kSeScratchpadLabelPrefix = L"scratchpad/";
    std::wstring SeSummaryFileLabel(const std::wstring& fp)
    {
        std::wstring base = SeBasename(fp);
        // Split into non-empty components on either separator (a leading "/" or a UNC "\\" yields
        // empties — skipped, so a doubled separator can never fake a component), then look for a
        // `scratchpad` component sitting exactly THREE below a `claude` one — `claude/<encoded-cwd>/
        // <session-id>/scratchpad` — with at least one more component (the file) beneath it. The
        // shape is Claude Code's session-scratchpad layout verbatim; a `scratchpad` anywhere else
        // (a repo folder of that name, `claude/x/scratchpad`) is NOT the session scratchpad.
        std::vector<std::wstring_view> parts;
        {
            const std::wstring_view v{ fp };
            size_t start = 0;
            while (start <= v.size())
            {
                const size_t end = v.find_first_of(L"/\\", start);
                const std::wstring_view part = v.substr(start, (end == std::wstring_view::npos ? v.size() : end) - start);
                if (!part.empty())
                {
                    parts.push_back(part);
                }
                if (end == std::wstring_view::npos)
                {
                    break;
                }
                start = end + 1;
            }
        }
        if (parts.size() >= 5) // claude / x / y / scratchpad / <file>
        {
            for (size_t i = 3; i + 1 < parts.size(); ++i)
            {
                if (SeComponentIs(parts[i], L"scratchpad") && SeComponentIs(parts[i - 3], L"claude"))
                {
                    std::wstring label{ kSeScratchpadLabelPrefix };
                    label += base;
                    return label;
                }
            }
        }
        return base;
    }
    bool SeSummaryLabelLess(const std::wstring& a, const std::wstring& b)
    {
        const auto isScratch = [](const std::wstring& s) {
            return s.size() > kSeScratchpadLabelPrefix.size() && std::wstring_view{ s }.substr(0, kSeScratchpadLabelPrefix.size()) == kSeScratchpadLabelPrefix;
        };
        const bool sa = isScratch(a), sb = isScratch(b);
        if (sa != sb)
        {
            return !sa; // plain labels first, the scratchpad group last
        }
        return a < b;
    }
    // Agentmaster (summary): the inner text of the FIRST <tag>...</tag> in c, trimmed of surrounding
    // whitespace. Empty if the tag (or its closer) is absent. Used to rebuild a slash-command prompt
    // from its wrapper tags.
    static std::wstring SeExtractTagText(const std::wstring& c, const wchar_t* tag)
    {
        const std::wstring open = std::wstring(L"<") + tag + L">";
        const std::wstring close = std::wstring(L"</") + tag + L">";
        const auto a = c.find(open);
        if (a == std::wstring::npos)
        {
            return {};
        }
        const auto s = a + open.size();
        const auto e = c.find(close, s);
        if (e == std::wstring::npos)
        {
            return {};
        }
        std::wstring inner = c.substr(s, e - s);
        size_t b = 0, en = inner.size();
        while (b < en && (inner[b] == L' ' || inner[b] == L'\t' || inner[b] == L'\r' || inner[b] == L'\n'))
        {
            ++b;
        }
        while (en > b && (inner[en - 1] == L' ' || inner[en - 1] == L'\t' || inner[en - 1] == L'\r' || inner[en - 1] == L'\n'))
        {
            --en;
        }
        return inner.substr(b, en - b);
    }

    // Agentmaster (summary): reconstruct the prompt the user actually typed for a slash command —
    // "/name args" from <command-name>/name</command-name> + <command-args>args</command-args>, with
    // the wrapper tags stripped. Empty when there's no <command-name> (the caller then leaves the
    // content for the noise filter). The bare word in <command-message> is redundant with /name, so
    // it's unused. Args may legitimately contain '<'/'>' (real prompt text) — only the WRAPPER tags
    // are removed, never angle brackets inside the user's own args.
    static std::wstring SeReconstructCommandPrompt(const std::wstring& c)
    {
        std::wstring name = SeExtractTagText(c, L"command-name");
        if (name.empty())
        {
            return {};
        }
        const std::wstring args = SeExtractTagText(c, L"command-args");
        return args.empty() ? name : (name + L" " + args);
    }

    // True iff `c` is a teammate (multi-agent) PROTOCOL message. Claude Code auto-injects an
    // "Another Claude session sent a message:" wrapper around a <teammate-message ...> block whenever a
    // PEER session signals this one. When the block's PAYLOAD is a JSON machine envelope
    // ({"type":"<x>_notification","from":...,"timestamp":...} — on disk today only idle_notification, but
    // the SHAPE generalizes to the whole family: started / completed / error / ...), it is pure signaling,
    // NOT a human prompt, so it must not be numbered in the summary. A FREE-TEXT teammate message (a real
    // request, or a delivered REPORT — e.g. summary="Full CLA audit report") has a PROSE payload (it does
    // NOT begin with {"type":"), so it stays VISIBLE — preserving the deliberate "show real teammate
    // content" decision. Detect by SHAPE (robust to any future protocol `type`, zero false-positive on a
    // prose report that merely mentions a notification): the first non-space char run after the
    // <teammate-message ...> open tag is the JSON envelope `{"type":"`. Pure.
    static bool SeIsTeammateProtocol(const std::wstring& c)
    {
        const size_t tag = c.find(L"<teammate-message");
        if (tag == std::wstring::npos)
        {
            return false;
        }
        const size_t gt = c.find(L'>', tag); // end of the <teammate-message ...> open tag
        if (gt == std::wstring::npos)
        {
            return false;
        }
        size_t p = gt + 1;
        while (p < c.size() && (c[p] == L' ' || c[p] == L'\t' || c[p] == L'\r' || c[p] == L'\n'))
        {
            ++p;
        }
        return c.compare(p, 9, L"{\"type\":\"") == 0; // a JSON machine envelope (protocol) vs a prose message/report
    }

    bool SeIsCommandNoise(const std::wstring& c)
    {
        const auto has = [&](const wchar_t* s) { return c.find(s) != std::wstring::npos; };
        const auto starts = [&](const wchar_t* p) { return c.rfind(p, 0) == 0; };
        // Agentmaster (summary fix): a message PASTED verbatim from Claude Code's own rendered output
        // begins with a TUI marker glyph that NEVER starts a typed HUMAN prompt — ● U+25CF (the
        // assistant/tool bullet), ⏺ U+23FA, or ⎿ U+23BF (the tool-result branch). It only appears when the
        // user pastes assistant/tool output back in, so it is NOT a real user message and must not be
        // numbered in the summary (the "why does my summary list assistant messages" report). Compared by
        // CODE POINT, not a literal, so the source stays pure-ASCII regardless of the compiler's /utf-8 flag.
        // A full-corpus scan (4489 ext-user msgs) found ● dominant; ⏺/⎿ are included defensively.
        if (const size_t nb = c.find_first_not_of(L" \t\r\n"); nb != std::wstring::npos)
        {
            const wchar_t f = c[nb];
            if (f == 0x25CF || f == 0x23FA || f == 0x23BF)
            {
                return true;
            }
        }
        return has(L"<command-message>") || has(L"<command-name>") || has(L"<command-args>") || has(L"<local-command-") ||
               has(L"<bash-input>") || has(L"<bash-stdout>") || has(L"<bash-stderr>") ||
               // Agentmaster (summary refinement): system-injected execution noise that arrives as a
               // "user" message but is NOT a human prompt. (a) background task-finished notices
               // <task-notification> (carry <task-id>/<tool-use-id>/<output-file>); (b) finished
               // background-command results (<output-file>, or a <status>...</status> + <summary>...
               // block); (c) subagent token/timing telemetry footers (<usage>/<subagent_tokens>).
               // Teammate (multi-agent) PROTOCOL signaling — an "Another Claude session sent a message:"
               // wrapper whose <teammate-message> payload is a JSON machine envelope (idle_notification &
               // the rest of the {"type":...,"from":...} family) — is dropped (SeIsTeammateProtocol). A
               // real teammate message / delivered REPORT (prose payload) is intentionally STILL KEPT.
               SeIsTeammateProtocol(c) ||
               has(L"<task-notification>") ||
               has(L"<output-file>") || (has(L"<status>") && has(L"<summary>")) ||
               has(L"<usage>") || has(L"<subagent_tokens>") ||
               // Agentmaster (summary refinement 2 — chosen from a full-corpus jq scan): the bash
               // analog of task-notification (a finished BACKGROUND bash command + its shell id /
               // persisted output — mostly already inside a <bash-stdout> block, but explicit here
               // closes the gap for an output-less command), the system echo of input forwarded to a
               // background task, and injected system reminders.
               has(L"<bash-notification>") || has(L"<shell-id>") || has(L"<persisted-output>") ||
               has(L"<background-task-input>") || has(L"<system-reminder>") ||
               // Agentmaster (summary fix): session-end.js also skips startsWith('\n'), but a full-corpus
               // scan (2765 transcripts / 15314 ext-user msgs) found that rule to be a 100% false positive
               // — all 24 matches were REAL user content (terminal-screen pastes / multi-line prompts that
               // merely begin with a newline), so it only ever emptied the summary. It is dropped here; the
               // caller (AnalyzeSessionTranscript) trims leading whitespace before this check, so these
               // startsWith prefixes still catch a "\nCaveat:"/"\n[Request interrupted"-style noise line.
               starts(L"Caveat:") || starts(L"Overview:") || starts(L"[Request interrupted");
    }
    static bool SeAllWhitespace(const std::wstring& s)
    {
        for (const wchar_t c : s)
        {
            if (c != L' ' && c != L'\t' && c != L'\r' && c != L'\n')
            {
                return false;
            }
        }
        return true;
    }
    static bool SeParseIso(std::wstring_view iso, FILETIME& outUtc)
    {
        int y = 0, mo = 0, d = 0, h = 0, mi = 0, s = 0;
        if (::swscanf_s(std::wstring{ iso }.c_str(), L"%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &s) != 6)
        {
            return false;
        }
        SYSTEMTIME st{};
        st.wYear = static_cast<WORD>(y);
        st.wMonth = static_cast<WORD>(mo);
        st.wDay = static_cast<WORD>(d);
        st.wHour = static_cast<WORD>(h);
        st.wMinute = static_cast<WORD>(mi);
        st.wSecond = static_cast<WORD>(s);
        return ::SystemTimeToFileTime(&st, &outUtc) != FALSE;
    }

    // (forward) the raw user-line text extractor, defined beside the conversation-lineage helpers below:
    // the shared timing walk needs it to recognize the Esc-interrupt marker, which the prompt-noise
    // filters deliberately drop.
    static std::wstring SeUserLineRawText(const json::Value& obj);

    // Agentmaster: the ONE line walk behind LastActivityMsFromTranscriptChunk (newestMs),
    // TurnBoundariesFromTranscriptChunk (the two out-params) AND the tail reader, which wants all three
    // from ONE parse of the chunk — the observer re-reads a busy transcript's tail every survey, so the
    // chunk must never be parsed twice. The boundary extraction runs only when requested (a null out ==
    // not wanted), so the last-activity-only callers pay nothing per line beyond what they always did.
    //
    // The line-derived LAST-ACTIVITY ms from a transcript chunk — the NEWEST `timestamp`
    // among REAL conversation lines (type "user"/"assistant", non-meta/compact/sidechain). WHY this
    // exists vs the file mtime (TranscriptTimes): `claude --resume`, a /model or permission-mode change,
    // and a shell-cwd reset all APPEND UNTIMESTAMPED state lines (`last-prompt`/`mode`/`permission-mode`/
    // `summary`) to the tail — so the file MTIME jumps to resume-time while the conversation did nothing.
    // A restored session focused after a restart would otherwise read "active just now" (it only resumed;
    // measured live: such trailer blocks sit 7–32 h after the last real line). Those lines carry no
    // `timestamp` AND aren't user/assistant, so this skips them — matching TranscriptStore::QuickRowFacts
    // (the Sessions browser's line-derived last-activity) + AnalyzeSessionTranscript's lastTs. "max, not
    // last-seen": a fork's copied tail carries OLD stamps, so the newest among the chunk wins. Pure +
    // total; tolerates a partial leading line (a tail read can start mid-line — it fails json::Parse and
    // is skipped). 0 when the chunk holds no timestamped conversation line.
    //
    // The TURN BOUNDARIES (MOST RECENT sort — see TurnBoundariesFromTranscriptChunk in the header): on a
    // user line the Esc-interrupt marker ENDS the turn (read off the RAW text — the noise filters drop it)
    // and a REAL human prompt (non-empty raw text that is not IsNoiseUserPrompt noise — the registry's own
    // hook-prompt filter, so a command echo never counts) STARTS one; on an assistant line a TERMINAL
    // stop_reason ENDS one. A tool_result user line (empty raw text) and a tool_use assistant line
    // (non-terminal) are neither — the mid-turn traffic MOST ACTIVE reacts to and this order ignores.
    // `newestMs` (out): the last-activity value. `turnStartMs`/`turnEndMs` (optional outs): the boundaries.
    static void SeScanChunkTiming(std::wstring_view chunk, int64_t& newestMs, int64_t* turnStartMs, int64_t* turnEndMs)
    {
        int64_t newest = 0;
        if (turnStartMs)
        {
            *turnStartMs = 0;
        }
        if (turnEndMs)
        {
            *turnEndMs = 0;
        }
        size_t start = 0;
        for (size_t i = 0; i <= chunk.size(); ++i)
        {
            if (i < chunk.size() && chunk[i] != L'\n')
            {
                continue;
            }
            std::wstring_view line(chunk.data() + start, i - start);
            start = i + 1;
            while (!line.empty() && line.back() == L'\r')
            {
                line.remove_suffix(1);
            }
            if (line.empty())
            {
                continue;
            }
            const auto parsed = json::Parse(line);
            if (!parsed || parsed->type != json::Value::Type::Obj)
            {
                continue; // garbage / a partial leading line — skip
            }
            const auto& obj = *parsed;
            // The same real-conversation-line predicate ReadTranscriptInfo / ParseTranscriptDelta use:
            // type user/assistant only; drop meta / compact-summary / sidechain (subagent) turns. The
            // untimestamped trailer/state lines (last-prompt/mode/permission-mode) and the away_summary
            // recap (type "system") are excluded here, so neither inflates "last activity".
            const std::wstring type = obj.StrAt(L"type");
            if ((type != L"user" && type != L"assistant") || obj.BoolAt(L"isMeta") || obj.BoolAt(L"isCompactSummary") || obj.BoolAt(L"isSidechain"))
            {
                continue;
            }
            const std::wstring ts = obj.StrAt(L"timestamp");
            if (ts.empty())
            {
                continue;
            }
            FILETIME ft{};
            if (!SeParseIso(ts, ft))
            {
                continue;
            }
            const int64_t ms = FileTimeToUnixMs(ft);
            if (ms > newest)
            {
                newest = ms;
            }
            if (!turnStartMs && !turnEndMs)
            {
                continue; // last-activity-only caller: no per-line boundary extraction
            }
            if (type == L"assistant")
            {
                // A turn END: a TERMINAL stop_reason means nothing more is coming without new input.
                // "tool_use" (mid-turn) / "" (a streaming or user-cleared tail) never qualify — the
                // whole difference from last-activity.
                if (const auto* m = obj.Find(L"message"); m && m->type == json::Value::Type::Obj && IsTerminalStopReason(m->StrAt(L"stop_reason")))
                {
                    if (turnEndMs && ms > *turnEndMs)
                    {
                        *turnEndMs = ms;
                    }
                }
                continue;
            }
            // A user line. Its RAW text (not the noise-filtered prompt): "" for a tool_result-only line
            // (neither boundary); the Esc-interrupt marker ENDS the turn — it is filtered as noise by
            // every prompt filter, yet it is authoritative "the turn is over NOW" (no clean Stop follows)
            // and its own line stamps when; anything else that is not noise is a human prompt == a START.
            const std::wstring raw = SeUserLineRawText(obj);
            const size_t nb = raw.find_first_not_of(L" \t\r\n");
            if (nb == std::wstring::npos)
            {
                continue; // tool_result-only / whitespace — not a turn boundary
            }
            const std::wstring_view lead = std::wstring_view{ raw }.substr(nb);
            if (IsUserInterruptMarker(lead))
            {
                if (turnEndMs && ms > *turnEndMs)
                {
                    *turnEndMs = ms;
                }
            }
            else if (!IsNoiseUserPrompt(lead))
            {
                if (turnStartMs && ms > *turnStartMs)
                {
                    *turnStartMs = ms;
                }
            }
        }
        newestMs = newest;
    }

    int64_t LastActivityMsFromTranscriptChunk(std::wstring_view chunk)
    {
        int64_t newest = 0;
        SeScanChunkTiming(chunk, newest, nullptr, nullptr); // no boundary outs: the historical per-line cost, unchanged
        return newest;
    }

    void TurnBoundariesFromTranscriptChunk(std::wstring_view chunk, int64_t& turnStartMs, int64_t& turnEndMs)
    {
        int64_t newest = 0; // the last-activity value falls out of the same walk; this caller only wants the boundaries
        SeScanChunkTiming(chunk, newest, &turnStartMs, &turnEndMs);
    }

    // Agentmaster: the line-derived last-activity read from the transcript TAIL — the cheap,
    // mtime-gateable form of TranscriptInfo.lastTs that the Fleet Observer feeds into
    // SessionInfo.convLastActivityUnixMs INSTEAD of the lying file mtime (see
    // LastActivityMsFromTranscriptChunk for WHY mtime lies). Grows the tail window (the literal tail is
    // usually untimestamped state lines, and a single assistant line can exceed 1 MiB) until a
    // timestamped conversation line lands or the cap is hit. Folds in SUBAGENT side-file activity — a
    // running Task/Agent subagent keeps the PARENT transcript quiescent, so its work lives in the side
    // files (the same fold TranscriptTimesIn does), and those files are short-lived/never-resumed so
    // their mtime is honest. 0 when the file is absent / has no timestamped conversation line in the
    // window (the caller then falls back to the mtime). Filesystem only.
    // `turnStartMs` / `turnEndMs` (optional outs, the MOST RECENT sort): the newest turn boundaries in the
    // window (SeScanChunkTiming) — same parse, no second read; see the header for the one window-rule
    // difference they introduce (a boundary-less mid-turn tail grows once to 2 MiB, never to 16).
    int64_t ReadTranscriptLastActivityTailIn(std::wstring_view projectsDir, std::wstring_view cwd, std::wstring_view sessionId, int64_t* apiLineMs, int64_t* turnStartMs, int64_t* turnEndMs)
    {
        if (apiLineMs)
        {
            *apiLineMs = 0;
        }
        if (turnStartMs)
        {
            *turnStartMs = 0;
        }
        if (turnEndMs)
        {
            *turnEndMs = 0;
        }
        if (projectsDir.empty() || cwd.empty() || sessionId.empty())
        {
            return 0;
        }
        const std::wstring path = std::wstring{ projectsDir } + L"\\" + EncodeCwdToProjectDir(cwd) + L"\\" + std::wstring{ sessionId } + L".jsonl";
        int64_t lineMs = 0, tStart = 0, tEnd = 0;
        const bool wantBoundaries = (turnStartMs != nullptr) || (turnEndMs != nullptr);
        for (const size_t window : { size_t{ 256u << 10 }, size_t{ 2u << 20 }, size_t{ 16u << 20 } })
        {
            const std::string bytes = ReadFileTail(path, window);
            if (bytes.empty())
            {
                break; // absent / unreadable / empty
            }
            // ONE parse serves all three values (the walk only extracts boundaries when asked for).
            SeScanChunkTiming(Utf8ToWide(bytes), lineMs, wantBoundaries ? &tStart : nullptr, wantBoundaries ? &tEnd : nullptr);
            const bool wholeFile = bytes.size() < window;
            // The last-activity stop rule is UNCHANGED: the first window holding ANY timestamped
            // conversation line answers it. The boundaries may need more — mid-turn the tail is tool
            // traffic (timestamped, but no boundary) — so with boundaries requested and none found, grow
            // ONCE to the 2 MiB window, never to 16 MiB (a monster turn would re-read it every ~2s):
            // beyond that the hooks / the scanner's pull-echo / the persisted stamps carry the START,
            // and the END lands in the tail the moment the turn completes.
            const bool boundaryMissing = wantBoundaries && tStart == 0 && tEnd == 0 && window < (size_t{ 2u } << 20);
            if (wholeFile || (lineMs != 0 && !boundaryMissing))
            {
                break; // found a conversation timestamp (and a boundary, when one was wanted and reachable), or the whole file already fit this window
            }
        }
        if (apiLineMs)
        {
            *apiLineMs = lineMs; // the PARENT conversation's own last line — the ⚡ API-activity half, deliberately WITHOUT the subagent fold below
        }
        if (turnStartMs)
        {
            *turnStartMs = tStart; // the newest real human prompt in the window (0 == not in the window)
        }
        if (turnEndMs)
        {
            *turnEndMs = tEnd; // the newest terminal-stop assistant line / interrupt marker in the window
        }
        const int64_t subMs = SubagentActivityUnixMs(path); // running-subagent activity (parent quiescent)
        return (std::max<int64_t>)(lineMs, subMs); // explicit template arg + parens dodge the windows.h max() macro
    }

    int64_t ReadTranscriptLastActivityTail(std::wstring_view cwd, std::wstring_view sessionId, int64_t* apiLineMs, int64_t* turnStartMs, int64_t* turnEndMs)
    {
        return ReadTranscriptLastActivityTailIn(ClaudeProjectsDir(), cwd, sessionId, apiLineMs, turnStartMs, turnEndMs);
    }

    // Agentmaster: the RAW text of a user line — its string content, or the FIRST text block of a content
    // array; "" when the line carries no message or no text (a tool_result-only line). NO noise filtering,
    // trimming, or slash-command reconstruction: SeExtractRealUserPrompt (built on this) applies those,
    // and the MOST RECENT sort's tail walk (SeScanChunkTiming) reads THIS to recognize the Esc-interrupt
    // marker, which every prompt filter deliberately drops. `obj`: the parsed transcript line.
    static std::wstring SeUserLineRawText(const json::Value& obj)
    {
        const auto* msg = obj.Find(L"message");
        if (!msg || msg->type != json::Value::Type::Obj)
        {
            return {};
        }
        std::wstring content;
        if (const auto* c = msg->Find(L"content"))
        {
            if (c->type == json::Value::Type::Str)
            {
                content = c->str;
            }
            else if (c->type == json::Value::Type::Arr)
            {
                for (const auto& blk : c->arr)
                {
                    if (blk.type == json::Value::Type::Obj && blk.StrAt(L"type") == L"text")
                    {
                        content = blk.StrAt(L"text");
                        break;
                    }
                }
            }
        }
        return content;
    }

    // Agentmaster (mid-turn messages): the RAW text of a message the user typed WHILE claude was still
    // working — or "" when `obj` is not such a line. Claude Code does NOT write that message as a `user`
    // line. Enter QUEUES it (a uuid-less `queue-operation` enqueue), and when the running turn absorbs it
    // at its next tool-result boundary (a `queue-operation` remove — reason "absorbed_mid_turn" on recent
    // builds) claude appends an ATTACHMENT line ON THE LIVE CHAIN, stamped with the Enter time:
    //     {"type":"attachment","uuid":"…","parentUuid":"<the tool result>","timestamp":"<Enter>",
    //      "userType":"external","attachment":{"type":"queued_command","commandMode":"prompt",
    //      "prompt":"<the text>","origin":{"kind":"human"},"humanTurn":true,…}}
    // (A queued message the turn did NOT absorb is dequeued and submitted later as an ordinary `user`
    // line, so it never takes this shape.) Every reader that lists only `user` lines therefore dropped
    // each mid-turn message: the summary of session f62a102b (2026-10-03, Claude Code 2.1.282) listed
    // its first message but not the second one, typed while the first turn was still running.
    //
    // The same attachment type also carries MACHINE traffic, so only this shape counts as the user's own
    // words (a survey of all 2,192 queued_command lines in 478 local transcripts, Claude Code
    // 2.1.111-2.1.282):
    //   * commandMode "prompt" — "task-notification" (1,983 lines) is a background task finishing;
    //   * no origin (older builds wrote none: 92 lines, every one typed text) or origin.kind "human"
    //     (112) — "peer" (an agent / cross-session message, also flagged isMeta) and
    //     "task-notification" are not the user's words, and an origin of any other JSON shape is refused;
    //   * not isMeta — neither on the attachment nor on the line — and not on a sidechain;
    //   * userType absent or "external" (every observed line says "external").
    // `prompt` is a string, or a content array (a pasted image beside its "[Image #N]" text) whose FIRST
    // text block is taken — SeUserLineRawText's rule for a user line, so both shapes read alike.
    // NO noise filtering, trimming or slash-command reconstruction here: SeExtractQueuedHumanPrompt
    // (built on this) applies those.
    //   obj — the parsed transcript line (any type; a non-attachment line simply answers "").
    // Returns the raw prompt text, or "" when the line is not a human mid-turn message. Pure; never throws
    // beyond std::bad_alloc (the string copy).
    static std::wstring SeQueuedHumanPromptRawText(const json::Value& obj)
    {
        if (obj.StrAt(L"type") != L"attachment" || obj.BoolAt(L"isMeta") || obj.BoolAt(L"isSidechain"))
        {
            return {};
        }
        if (const std::wstring userType = obj.StrAt(L"userType"); !userType.empty() && userType != L"external")
        {
            return {}; // explicitly not the CLI's human user (never observed; refuse rather than guess)
        }
        const auto* att = obj.Find(L"attachment");
        if (!att || att->type != json::Value::Type::Obj || att->StrAt(L"type") != L"queued_command" ||
            att->StrAt(L"commandMode") != L"prompt" || att->BoolAt(L"isMeta"))
        {
            return {}; // another attachment kind, a background-task notice, or injected (meta) context
        }
        // origin: absent / null on older builds — those lines are all typed text. When present, only a
        // HUMAN origin is the user's message: a peer's report or a task notice reaches the model through
        // this same queue, and numbering it in the summary would credit the user with words they never
        // typed.
        if (const auto* origin = att->Find(L"origin"); origin && origin->type != json::Value::Type::Null)
        {
            if (origin->type != json::Value::Type::Obj || origin->StrAt(L"kind") != L"human")
            {
                return {};
            }
        }
        std::wstring content;
        if (const auto* prompt = att->Find(L"prompt"))
        {
            if (prompt->type == json::Value::Type::Str)
            {
                content = prompt->str;
            }
            else if (prompt->type == json::Value::Type::Arr)
            {
                for (const auto& blk : prompt->arr)
                {
                    if (blk.type == json::Value::Type::Obj && blk.StrAt(L"type") == L"text")
                    {
                        content = blk.StrAt(L"text");
                        break;
                    }
                }
            }
        }
        return content;
    }

    // Agentmaster (conversation lineage + mid-turn messages): the shared NORMALIZATION every summary
    // prompt reader applies to a candidate prompt's raw text — slash-command reconstruct -> strip leading
    // whitespace -> drop empty / whitespace-only / SeIsCommandNoise. Factored out of
    // SeExtractRealUserPrompt (behavior unchanged) so the queued-message reader below applies the SAME
    // steps: a mid-turn message is then listed exactly as a typed one would be, and the two can never
    // drift apart. (AnalyzeSessionTranscriptImpl's externalUser branch keeps its own inline copy of these
    // steps — the copy SeExtractRealUserPrompt has always mirrored.)
    //   content — the raw text (SeUserLineRawText / SeQueuedHumanPromptRawText); taken by value and
    //             normalized in place.
    // Returns the prompt as the summary lists it, or "" when it is not a real human prompt. Pure; never
    // throws beyond std::bad_alloc.
    static std::wstring SeNormalizeHumanPromptText(std::wstring content)
    {
        if (!content.empty() && content.find(L"<command-name>") != std::wstring::npos)
        {
            if (std::wstring cmd = SeReconstructCommandPrompt(content); !cmd.empty())
            {
                content = std::move(cmd);
            }
        }
        if (const size_t nb = content.find_first_not_of(L" \t\r\n"); nb == std::wstring::npos)
        {
            content.clear();
        }
        else if (nb > 0)
        {
            content.erase(0, nb);
        }
        if (content.empty() || SeAllWhitespace(content) || SeIsCommandNoise(content))
        {
            return {};
        }
        return content;
    }

    // Agentmaster (conversation lineage): the real human-prompt TEXT from a user line, or "" when it is
    // NOT one (a tool-result turn, a slash-command/bash/notification noise marker, or whitespace-only).
    // Mirrors the externalUser extraction in AnalyzeSessionTranscriptImpl (first text block / string
    // content -> slash-command reconstruct -> strip leading whitespace -> SeIsCommandNoise), so the
    // conversation-SEGMENT collector below can never drift from the live Messages list.
    //   obj — the parsed transcript line (the caller has already checked type "user" + userType "external").
    // Returns the prompt as the summary lists it, or "" when the line is not a real human prompt. Pure;
    // never throws beyond std::bad_alloc.
    static std::wstring SeExtractRealUserPrompt(const json::Value& obj)
    {
        // isCompactSummary == the synthetic "This session is being continued… Summary: …" bridge a
        // /compact writes; it is NOT a human prompt (session-end.js treats it as meta). It rides a
        // userType:"external" user line that SeIsCommandNoise doesn't catch, so guard it explicitly.
        if (obj.BoolAt(L"isCompactSummary") || obj.BoolAt(L"isMeta"))
        {
            return {};
        }
        // "" when there is no message / no text ("" for a tool_result-only line) — the normalizer drops it.
        return SeNormalizeHumanPromptText(SeUserLineRawText(obj));
    }

    // Agentmaster (mid-turn messages): the real human-prompt TEXT of a message the user typed WHILE claude
    // was working (a queued_command attachment line — see SeQueuedHumanPromptRawText for the shape and the
    // corpus survey behind each test), or "" when the line is not one. The queued-message twin of
    // SeExtractRealUserPrompt, through the SAME normalization (SeNormalizeHumanPromptText), so a mid-turn
    // message is listed exactly as a typed prompt would be. Shared by AnalyzeSessionTranscriptImpl (the
    // CURRENT Messages list) and CollectConversationSegments (the previous, /compact-ed segments): one rule
    // in both places, or a mid-turn message could appear in one list and vanish from the other.
    //   obj — the parsed transcript line (any type; only a human queued_command attachment yields text).
    // Returns the prompt as the summary lists it, or "". Pure; never throws beyond std::bad_alloc.
    static std::wstring SeExtractQueuedHumanPrompt(const json::Value& obj)
    {
        return SeNormalizeHumanPromptText(SeQueuedHumanPromptRawText(obj));
    }

    // Agentmaster (conversation lineage): a compact token count for a segment label (409797 -> "409k").
    static std::wstring SeFormatTokens(int64_t n)
    {
        if (n <= 0)
        {
            return {};
        }
        if (n >= 1000000)
        {
            return std::to_wstring(n / 1000000) + L"M";
        }
        if (n >= 1000)
        {
            return std::to_wstring(n / 1000) + L"k";
        }
        return std::to_wstring(n);
    }

    // Agentmaster (conversation lineage): a human label for a compaction boundary's compactMetadata, e.g.
    // "compacted · manual · 409k→5k" (trigger + pre/post token counts when present).
    static std::wstring SeFormatCompactionLabel(const json::Value* md)
    {
        std::wstring label = L"compacted";
        if (md && md->type == json::Value::Type::Obj)
        {
            if (const std::wstring trig = md->StrAt(L"trigger"); !trig.empty())
            {
                label += L" · " + trig;
            }
            const std::wstring pre = SeFormatTokens(md->I64At(L"preTokens"));
            const std::wstring post = SeFormatTokens(md->I64At(L"postTokens"));
            if (!pre.empty() && !post.empty())
            {
                label += L" · " + pre + L"→" + post;
            }
        }
        return label;
    }

    // Agentmaster (UI_THREAD.md §20i, item 6 — the incremental summary analysis): CollectConversationSegments' loop body, fed
    // one parsed line at a time, so a growing transcript keeps its segments and feeds only its new lines
    // (IncrementalTranscriptAnalysis). CollectConversationSegments is a fresh accumulator fed every line of its text: one
    // implementation for both, so the two cannot drift. The line's copy check is the CALLER's (a re-written copy of an
    // earlier line arrives with firstOccurrence false): CollectConversationSegments keeps its own set of seen uuids, the
    // incremental analysis asks its live-branch graph (BranchGraph::FirstLineOf) instead of keeping a second set.
    class TranscriptSegmentAccumulator
    {
    public:
        /// <summary>Starts with one empty segment: the conversation before any compaction boundary.</summary>
        TranscriptSegmentAccumulator() :
            _segs(1)
        {
        }

        /// <summary>
        /// Feeds one parsed line: a compaction boundary closes the current segment (its label and its compaction kept on
        /// it) and opens the next; a real prompt (a typed one, or a message typed mid-turn) joins the current segment once
        /// (deduped within it).
        /// </summary>
        /// <param name="obj">The parsed line (a JSON object).</param>
        /// <param name="firstOccurrence">False for a re-written copy of a line seen earlier (the same uuid): skipped, so a
        /// copied boundary never splits a bogus extra "previous session" out of the copy. True for a line without a uuid.</param>
        /// <exception cref="std::bad_alloc">When a segment, a prompt or a label cannot be stored.</exception>
        void FeedLine(const json::Value& obj, bool firstOccurrence)
        {
            if (!firstOccurrence)
            {
                return; // a re-written copy of an earlier line (the callers' first-occurrence rule)
            }
            // Kept past the copy check: it is also each prompt's identity in `uuids` (the summary's
            // conversation chain drops a fork's copied prompts by uuid, never by text).
            const std::wstring lineUuid = obj.StrAt(L"uuid");
            const std::wstring type = obj.StrAt(L"type");
            if (type == L"system" && obj.StrAt(L"subtype") == L"compact_boundary")
            {
                _segs.back().label = SeFormatCompactionLabel(obj.Find(L"compactMetadata"));
                // Agentmaster (the summary's compaction lines): the boundary that ended this segment, with its uuid —
                // a fork's copy of its parent's boundary keeps the parent's uuid, so the summary can draw it once.
                _segs.back().compactions.push_back(SegmentCompaction{ _segs.back().label, lineUuid });
                _segs.emplace_back();
                _seen.clear();
                return;
            }
            if (type == L"user" && obj.StrAt(L"userType") == L"external")
            {
                if (std::wstring p = SeExtractRealUserPrompt(obj); !p.empty() && _seen.insert(p).second)
                {
                    _segs.back().userMsgs.push_back(std::move(p));
                    _segs.back().uuids.push_back(lineUuid); // lockstep with userMsgs
                }
            }
            // Agentmaster (mid-turn messages): a message the user typed while claude was still working is
            // a queued_command ATTACHMENT line, not a user line (SeQueuedHumanPromptRawText). It belongs to
            // the segment it was absorbed in — by file position, like every prompt here — and goes through
            // the SAME rule AnalyzeSessionTranscriptImpl applies to the current segment, so a compaction
            // never moves a mid-turn message out of sight (it was listed while current, so it must still be
            // listed once it becomes a "previous session").
            else if (type == L"attachment")
            {
                if (std::wstring p = SeExtractQueuedHumanPrompt(obj); !p.empty() && _seen.insert(p).second)
                {
                    _segs.back().userMsgs.push_back(std::move(p));
                    _segs.back().uuids.push_back(lineUuid); // lockstep with userMsgs
                }
            }
        }

        /// <summary>The segments so far, in file order (the last one is the current part).</summary>
        /// <returns>The segments.</returns>
        const std::vector<ConversationSegment>& Segments() const noexcept
        {
            return _segs;
        }

        /// <summary>An estimate of the heap the segments and the dedup set hold (the analysis cache's memory budget).</summary>
        /// <returns>Approximate bytes.</returns>
        size_t EstimatedBytes() const noexcept
        {
            size_t bytes = _segs.capacity() * sizeof(ConversationSegment);
            for (const auto& seg : _segs)
            {
                for (const auto& p : seg.userMsgs)
                {
                    bytes += sizeof(std::wstring) + p.capacity() * sizeof(wchar_t);
                }
                bytes += seg.uuids.size() * (sizeof(std::wstring) + 40 * sizeof(wchar_t));
                bytes += seg.compactions.size() * (sizeof(SegmentCompaction) + 120 * sizeof(wchar_t));
            }
            for (const auto& p : _seen)
            {
                bytes += sizeof(std::wstring) + 64 + p.capacity() * sizeof(wchar_t);
            }
            return bytes;
        }

    private:
        std::vector<ConversationSegment> _segs;
        std::unordered_set<std::wstring> _seen; // dedup within the current segment; resets at each boundary
    };

    std::vector<ConversationSegment> CollectConversationSegments(std::wstring_view transcriptText)
    {
        // Split a transcript's COMPLETE text into segments at each system/compact_boundary, collecting
        // each segment's REAL user prompts (deduped WITHIN the segment, like the live Messages list).
        // The boundary that ENDS a segment supplies its label. Segments are in file order — the LAST is
        // the current/active conversation; the earlier ones are the "previous session(s)" /compact
        // summarized away. By POSITION, deliberately NOT by the leaf chain: although ActiveBranchUuids
        // now crosses a boundary (HOOKS.md "Compaction"), position needs no pointer at all — it survives
        // every writer quirk (a logical parent never written to disk, a preserved tail written after the
        // summary, a copied continuation file) that a chain walk has to work around. AnalyzeSessionTranscript
        // restarts its Messages list at each boundary by the same file-order rule, so the two cannot
        // disagree on where the current segment begins. Pure.
        // Agentmaster (item 6): the loop body is TranscriptSegmentAccumulator::FeedLine; this function feeds it every line.
        TranscriptSegmentAccumulator segments;
        // Agentmaster (HOOKS.md "Compaction" — re-appended history): the FIRST occurrence of a uuid is its
        // authentic position; a later one is a re-written copy (a legacy resume re-appended whole
        // histories, boundaries included). Skipping copies keeps the segments chronological: a copied
        // boundary would otherwise split a bogus extra "previous session" out of the copy.
        std::unordered_set<std::wstring> seenUuids;
        size_t start = 0;
        for (size_t i = 0; i <= transcriptText.size(); ++i)
        {
            if (i < transcriptText.size() && transcriptText[i] != L'\n')
            {
                continue;
            }
            std::wstring_view line = transcriptText.substr(start, i - start);
            start = i + 1;
            while (!line.empty() && line.back() == L'\r')
            {
                line.remove_suffix(1);
            }
            if (line.empty())
            {
                continue;
            }
            const auto parsed = json::Parse(line);
            if (!parsed || parsed->type != json::Value::Type::Obj)
            {
                continue;
            }
            const auto& obj = *parsed;
            const std::wstring lineUuid = obj.StrAt(L"uuid");
            segments.FeedLine(obj, lineUuid.empty() || seenUuids.insert(lineUuid).second);
        }
        return segments.Segments();
    }

    // Agentmaster (the summary's conversation chain): see the header. Dispatches on the line's type to
    // the SAME extractor each summary list already uses — SeExtractRealUserPrompt for a typed prompt (the
    // type/userType gate is the analyzer's externalUser test), SeExtractQueuedHumanPrompt for a message
    // typed mid-turn — so an earlier session's prompts can never be filtered differently from the current
    // session's.
    std::wstring SummaryPromptOfLine(const json::Value& line)
    {
        if (line.type != json::Value::Type::Obj)
        {
            return {};
        }
        const std::wstring type = line.StrAt(L"type");
        if (type == L"user" && line.StrAt(L"userType") == L"external")
        {
            return SeExtractRealUserPrompt(line);
        }
        if (type == L"attachment")
        {
            return SeExtractQueuedHumanPrompt(line);
        }
        return {};
    }

    // Agentmaster (the summary's conversation chain): see the header. The boundary test and the label
    // are CollectConversationSegments' own (SeFormatCompactionLabel), so a chained session splits at its
    // compactions exactly as the current session does.
    std::wstring SummaryCompactionLabelOfLine(const json::Value& line)
    {
        if (line.type != json::Value::Type::Obj || line.StrAt(L"type") != L"system" ||
            line.StrAt(L"subtype") != L"compact_boundary")
        {
            return {};
        }
        return SeFormatCompactionLabel(line.Find(L"compactMetadata"));
    }

    static SessionSummary AnalyzeSessionTranscriptImpl(std::wstring_view transcriptPath, size_t maxBytes);

    // Agentmaster (UI_THREAD.md §20i, item 6 — the incremental summary analysis): the summary analysis's MAIN PASS — the old
    // AnalyzeSessionTranscriptImpl loop body, moved verbatim — fed one parsed line at a time with the two verdicts the
    // CALLER decides: a re-written copy (a later occurrence of a uuid) and the live branch. The classic whole-file analysis
    // (AnalyzeSessionTranscriptImpl) feeds it every line of its text; the incremental one (IncrementalTranscriptAnalysis)
    // keeps one per transcript and feeds it only the transcript's new lines. Finalize applies the end-of-transcript rules
    // to a COPY, so the accumulator can be fed on after a snapshot.
    class SummaryLineAccumulator
    {
    public:
        /// <summary>An accumulator that has seen no line.</summary>
        /// <param name="truncated">A HEAD read (maxBytes != 0): an on-branch compaction boundary then never restarts the
        /// Messages list (a truncated head read gets no previous segments, so cutting there would drop the earlier
        /// prompts from every list).</param>
        explicit SummaryLineAccumulator(bool truncated) noexcept :
            _truncated{ truncated }
        {
        }

        /// <summary>
        /// Feeds one parsed line through the main pass: timestamps, the branch, the compaction restart, the plan-start and
        /// plan-parent signals, the typed and mid-turn prompts, the recap, the tool uses (files, plans, tasks, skills, the
        /// question tools) and the deferred Write verdicts.
        /// </summary>
        /// <param name="obj">The parsed line (a JSON object).</param>
        /// <param name="firstOccurrence">False for a re-written copy of a line seen earlier (the same uuid): skipped — its
        /// content was counted at its first occurrence. True for a line without a uuid.</param>
        /// <param name="onActiveBranch">False for a line a double-ESC rewind abandoned (off the live branch): skipped,
        /// before its timestamp can count. True when the branch is unknown (keep-all) or the line has no uuid.</param>
        /// <exception cref="std::bad_alloc">When a list or a set cannot grow.</exception>
        void FeedLine(const json::Value& obj, bool firstOccurrence, bool onActiveBranch)
        {
            if (!firstOccurrence || !onActiveBranch)
            {
                return; // a re-written copy, or not part of the live conversation (the callers' verdicts)
            }
            const std::wstring lineUuid = obj.StrAt(L"uuid");

            const std::wstring ts = obj.StrAt(L"timestamp");
            if (!ts.empty())
            {
                if (_out.firstTs.empty())
                {
                    _out.firstTs = ts;
                }
                _out.lastTs = ts;
            }
            if (_out.branch.empty())
            {
                const std::wstring gb = obj.StrAt(L"gitBranch");
                if (!gb.empty())
                {
                    _out.branch = gb;
                }
            }

            const std::wstring type = obj.StrAt(L"type");
            const bool externalUser = (type == L"user" && obj.StrAt(L"userType") == L"external");

            // Agentmaster (HOOKS.md "Compaction"): the live branch now CROSSES a /compact boundary
            // (ActiveBranchUuids follows its logical parent, its preserved messages and the leaf written
            // before it), so the conversation before a compaction is on-branch here — which is what keeps the session's true first timestamp
            // (duration), its pre-compaction Files Read/Edited/Created + Skills, and the plan-restart
            // parent link (the TRUE first prompt; before the crossing, the first on-branch external user
            // was the compact SUMMARY, whose "read the full transcript at: <self>.jsonl" named the session
            // itself). The Messages list is the one field that must stay the CURRENT segment: the earlier
            // segments are surfaced separately (out.previousSegments, by the same file-order split in
            // CollectConversationSegments), so restart it at each on-branch boundary — an off-branch one
            // (a rewind past it) never reaches here. Full reads only: a truncated HEAD read gets no
            // previousSegments, so cutting there would drop the earlier prompts from every list.
            if (!_truncated && type == L"system" && obj.StrAt(L"subtype") == L"compact_boundary")
            {
                _out.userMsgs.clear();
                _out.userMsgUuids.clear(); // lockstep with userMsgs
                _seenMsgs.clear(); // dedup is per segment, like CollectConversationSegments
            }

            if (externalUser && _isFirstUser)
            {
                _isFirstUser = false;
                if (const auto* pc = obj.Find(L"planContent");
                    pc && pc->type != json::Value::Type::Null &&
                    !(pc->type == json::Value::Type::Bool && !pc->boolean) &&
                    !(pc->type == json::Value::Type::Str && pc->str.empty()))
                {
                    _out.hasPlanContent = true;
                }
                // Parent: "read the full transcript at: <...>.jsonl" in the (string) content.
                const auto* msg = obj.Find(L"message");
                std::wstring contentStr;
                if (msg && msg->type == json::Value::Type::Obj)
                {
                    if (const auto* c = msg->Find(L"content"); c && c->type == json::Value::Type::Str)
                    {
                        contentStr = c->str;
                    }
                }
                if (!contentStr.empty())
                {
                    std::wstring lc = contentStr;
                    for (auto& ch : lc)
                    {
                        if (ch >= L'A' && ch <= L'Z')
                        {
                            ch = static_cast<wchar_t>(ch - L'A' + L'a');
                        }
                    }
                    const auto mk = lc.find(L"read the full transcript at:");
                    if (mk != std::wstring::npos)
                    {
                        size_t p = mk + 28; // == len("read the full transcript at:")
                        while (p < contentStr.size() && (contentStr[p] == L' ' || contentStr[p] == L'\t'))
                        {
                            ++p;
                        }
                        size_t e = p;
                        while (e < contentStr.size() && contentStr[e] != L' ' && contentStr[e] != L'\t' && contentStr[e] != L'\r' && contentStr[e] != L'\n')
                        {
                            ++e;
                        }
                        const std::wstring tok = contentStr.substr(p, e - p);
                        if (tok.size() >= 6)
                        {
                            std::wstring tl = tok;
                            for (auto& ch : tl)
                            {
                                if (ch >= L'A' && ch <= L'Z')
                                {
                                    ch = static_cast<wchar_t>(ch - L'A' + L'a');
                                }
                            }
                            if (tl.rfind(L".jsonl") == tl.size() - 6)
                            {
                                std::wstring stem = SeBasename(tok);
                                stem.resize(stem.size() - 6); // drop ".jsonl"
                                _out.parentSessionId = stem;
                            }
                        }
                    }
                }
            }

            if (externalUser)
            {
                const auto* msg = obj.Find(L"message");
                if (msg && msg->type == json::Value::Type::Obj)
                {
                    const auto* c = msg->Find(L"content");
                    std::wstring content;
                    if (c)
                    {
                        if (c->type == json::Value::Type::Str)
                        {
                            content = c->str;
                        }
                        else if (c->type == json::Value::Type::Arr)
                        {
                            for (const auto& blk : c->arr)
                            {
                                if (blk.type == json::Value::Type::Obj && blk.StrAt(L"type") == L"text")
                                {
                                    content = blk.StrAt(L"text");
                                    break;
                                }
                            }
                        }
                    }
                    // Agentmaster: a slash command (/clear, /compact, /<custom>, ...) arrives as a user
                    // message wrapped in <command-name>/x</command-name> + <command-args>...</command-args>.
                    // Reconstruct the prompt the user actually typed — "/x args", wrapper tags stripped —
                    // so it reads as a real numbered Message instead of being dropped as noise below. The
                    // reconstructed text has no <command-*> wrappers, so it sails through SeIsCommandNoise;
                    // a malformed wrapper (no reconstruction) keeps the original and is filtered as before.
                    if (!content.empty() && content.find(L"<command-name>") != std::wstring::npos)
                    {
                        if (std::wstring cmd = SeReconstructCommandPrompt(content); !cmd.empty())
                        {
                            content = std::move(cmd);
                        }
                    }
                    // Agentmaster (summary fix): strip leading whitespace/newlines BEFORE the noise
                    // checks AND before storing. A pasted prompt (e.g. a terminal-screen capture) often
                    // begins with a newline — left in place it (a) defeats SeIsCommandNoise's startsWith
                    // prefixes (a "\nCaveat:" line would slip through) and (b) used to get the WHOLE
                    // message dropped by the old startsWith('\n') rule (a 100% false positive, now gone),
                    // leaving the summary panel empty for a session whose only human input is a paste.
                    // A whitespace-only message trims to empty and is dropped by the !content.empty() gate.
                    if (const size_t nb = content.find_first_not_of(L" \t\r\n"); nb == std::wstring::npos)
                    {
                        content.clear();
                    }
                    else if (nb > 0)
                    {
                        content.erase(0, nb);
                    }
                    // isCompactSummary == the synthetic "This session is being continued… Summary: …"
                    // bridge a /compact writes. It rides a userType:"external" user line and is NOT
                    // caught by SeIsCommandNoise, so without this guard it leaked into the Messages list
                    // as a fake "1st message" (session-end.js treats it as meta). The compaction is
                    // surfaced instead by the `compacted` flag + the previous-session segments.
                    if (!content.empty() && !SeAllWhitespace(content) && !SeIsCommandNoise(content) && !obj.BoolAt(L"isCompactSummary") && !obj.BoolAt(L"isMeta"))
                    {
                        // Track the LAST real user prompt's time (for the "last user msg" ago), even if
                        // the text dedups against an earlier identical prompt — recency is what matters.
                        _out.lastUserTs = ts;
                        if (_seenMsgs.insert(content).second)
                        {
                            _out.userMsgs.push_back(content);
                            _out.userMsgUuids.push_back(lineUuid); // lockstep with userMsgs
                        }
                    }
                    // Agentmaster: answering an AskUserQuestion is a real user interaction, so it advances
                    // "last user msg" too — but the answer's content is a tool_result block (not a typed
                    // text prompt), so the text path above skips it. Detect the answer by correlating the
                    // tool_result's tool_use_id back to a prior interactive (AskUserQuestion) tool_use
                    // (interactiveAskIds, populated in the assistant branch below). Advance the TIMESTAMP
                    // only — the synthetic "User has answered your questions…" text stays OUT of the
                    // Messages list (userMsgs is real typed prompts).
                    else if (c && c->type == json::Value::Type::Arr && !_interactiveAskIds.empty())
                    {
                        for (const auto& blk : c->arr)
                        {
                            if (blk.type == json::Value::Type::Obj && blk.StrAt(L"type") == L"tool_result" &&
                                _interactiveAskIds.count(blk.StrAt(L"tool_use_id")) != 0)
                            {
                                _out.lastUserTs = ts;
                                break;
                            }
                        }
                    }
                }
            }

            // Agentmaster (mid-turn messages): a message the user typed WHILE claude was working never
            // becomes a user line — the running turn absorbs it at its next tool-result boundary and claude
            // records it as a queued_command ATTACHMENT on the live chain (SeQueuedHumanPromptRawText: the
            // shape, and why only a human prompt-mode one counts). Without this branch the Messages list
            // dropped every such message — session f62a102b's second message, typed while its first turn
            // ran, never reached the summary. It is listed like a typed prompt: in file order (the point the
            // turn took it in), through the same normalization and the same per-segment dedup — which also
            // folds an older build's rare double delivery (one text written as a user line AND as an
            // attachment). It advances "last user msg" to its OWN timestamp (the Enter time), but only
            // forward: the line is written at absorption, AFTER lines that may carry a later time (e.g. an
            // AskUserQuestion answer given meanwhile), and an older stamp must never pull the clock back.
            // Claude Code's timestamps are uniform ISO-8601 UTC ("YYYY-MM-DDTHH:MM:SS.mmmZ"), so the string
            // order IS the time order.
            if (type == L"attachment")
            {
                if (std::wstring queued = SeExtractQueuedHumanPrompt(obj); !queued.empty())
                {
                    if (!ts.empty() && ts > _out.lastUserTs)
                    {
                        _out.lastUserTs = ts;
                    }
                    if (_seenMsgs.insert(queued).second)
                    {
                        _out.userMsgs.push_back(std::move(queued));
                        _out.userMsgUuids.push_back(lineUuid); // lockstep with userMsgs
                    }
                }
            }

            // Agentmaster: the Claude Code idle RECAP (a {"type":"system","subtype":"away_summary"}
            // line written when the session sits idle >5 min — a one-paragraph "what we did / what's
            // next"). The LAST one wins (newer recaps supersede); the "(disable recaps in /config)" UI
            // hint is stripped (NormalizeRecapText). Empty content is ignored so a malformed line never
            // clears a good recap.
            if (type == L"system" && obj.StrAt(L"subtype") == L"away_summary")
            {
                if (std::wstring r = NormalizeRecapText(obj.StrAt(L"content")); !r.empty())
                {
                    _out.awaySummary = std::move(r);
                }
            }

            if (type == L"assistant")
            {
                const auto* msg = obj.Find(L"message");
                if (msg && msg->type == json::Value::Type::Obj)
                {
                    if (const auto* c = msg->Find(L"content"); c && c->type == json::Value::Type::Arr)
                    {
                        for (const auto& blk : c->arr)
                        {
                            if (blk.type != json::Value::Type::Obj || blk.StrAt(L"type") != L"tool_use")
                            {
                                continue;
                            }
                            const std::wstring name = blk.StrAt(L"name");
                            const auto* input = blk.Find(L"input");
                            std::wstring fp;
                            if (input && input->type == json::Value::Type::Obj)
                            {
                                fp = input->StrAt(L"file_path");
                            }
                            if (!fp.empty())
                            {
                                const std::wstring base = SeSummaryFileLabel(fp); // basename, or scratchpad/<basename>
                                if (name == L"Read")
                                {
                                    if (_seenRead.insert(base).second)
                                    {
                                        _out.filesRead.push_back(base);
                                    }
                                    if (SeIsPlansPath(fp))
                                    {
                                        _out.planFilesRead.push_back(fp);
                                    }
                                }
                                else if (name == L"Edit")
                                {
                                    // Edit always targets an EXISTING file (Claude requires a prior Read).
                                    if (_seenCreated.find(base) == _seenCreated.end() && _seenEdit.insert(base).second)
                                    {
                                        _out.filesEdited.push_back(base);
                                    }
                                }
                                else if (name == L"Write")
                                {
                                    // Defer: created (new file) vs edited (overwrite) is decided by the
                                    // tool_result text, resolved below. Keep the plan-file capture here.
                                    if (const std::wstring id = blk.StrAt(L"id"); !id.empty())
                                    {
                                        _pendingWrites[id] = fp;
                                    }
                                    if (SeIsPlansPath(fp))
                                    {
                                        _out.planFilePath = fp;
                                    }
                                }
                            }
                            if (name == L"TodoWrite" && input && input->type == json::Value::Type::Obj)
                            {
                                if (const auto* todos = input->Find(L"todos"); todos && todos->type == json::Value::Type::Arr)
                                {
                                    _lastTodos = *todos;
                                    _haveTodos = true;
                                }
                            }
                            if (name == L"ExitPlanMode")
                            {
                                _out.hasExitPlanMode = true;
                            }
                            // Agentmaster: remember each interactive tool_use id (AskUserQuestion, or a QUESTION
                            // TOOL the user listed — HOOKS.md "Question tools") so the user's later tool_result
                            // answering it advances "last user msg" (see the externalUser branch above). Asks
                            // SessionScanner.h's IsInteractiveTool itself, so the summary and the state machine
                            // agree on what a question is. ⚠ The analysis is cached by the file's stamp: a
                            // question-tool list change reaches an unchanged transcript at its next write.
                            if (IsInteractiveTool(name))
                            {
                                if (const std::wstring askId = blk.StrAt(L"id"); !askId.empty())
                                {
                                    _interactiveAskIds.insert(askId);
                                }
                            }
                            // Agentmaster: a Skill tool_use LOADS a skill — its input carries the skill
                            // name in `skill` (e.g. {"skill":"codex-cli","args":"..."}). Collect the name
                            // for the summary box's "Skills Loaded" section (deduped + sorted like the file
                            // lists). No file_path, so it lives OUTSIDE the fp block above.
                            if (name == L"Skill" && input && input->type == json::Value::Type::Obj)
                            {
                                if (std::wstring sk = input->StrAt(L"skill"); !sk.empty() && _seenSkills.insert(sk).second)
                                {
                                    _out.skillsLoaded.push_back(std::move(sk));
                                }
                            }
                        }
                    }
                }
            }

            // tool_result blocks (carried in user messages) resolve a deferred Write: "File created
            // successfully at:" => a NEW file (Files Created), anything else (an overwrite) => Files
            // Edited. Created wins over Edited for the same basename.
            if (type == L"user" && !_pendingWrites.empty())
            {
                const auto* msg = obj.Find(L"message");
                if (msg && msg->type == json::Value::Type::Obj)
                {
                    if (const auto* c = msg->Find(L"content"); c && c->type == json::Value::Type::Arr)
                    {
                        for (const auto& blk : c->arr)
                        {
                            if (blk.type != json::Value::Type::Obj || blk.StrAt(L"type") != L"tool_result")
                            {
                                continue;
                            }
                            const auto pw = _pendingWrites.find(blk.StrAt(L"tool_use_id"));
                            if (pw == _pendingWrites.end())
                            {
                                continue;
                            }
                            const std::wstring base = SeSummaryFileLabel(pw->second);
                            _pendingWrites.erase(pw);
                            std::wstring res; // the tool_result text (a string, or {type:text} blocks)
                            if (const auto* rc = blk.Find(L"content"))
                            {
                                if (rc->type == json::Value::Type::Str)
                                {
                                    res = rc->str;
                                }
                                else if (rc->type == json::Value::Type::Arr)
                                {
                                    for (const auto& rb : rc->arr)
                                    {
                                        if (rb.type == json::Value::Type::Obj && rb.StrAt(L"type") == L"text")
                                        {
                                            res += rb.StrAt(L"text");
                                        }
                                    }
                                }
                            }
                            if (res.find(L"File created successfully at:") != std::wstring::npos)
                            {
                                if (_seenCreated.insert(base).second)
                                {
                                    _out.filesCreated.push_back(base);
                                }
                            }
                            else if (_seenCreated.find(base) == _seenCreated.end() && _seenEdit.insert(base).second)
                            {
                                _out.filesEdited.push_back(base);
                            }
                        }
                    }
                }
            }
        }

        /// <summary>
        /// The summary of every line fed so far, with the end-of-transcript rules applied to a COPY: a Write whose
        /// tool_result never arrived counts as edited, the lists sorted (scratchpad labels last), a file under Created or
        /// Edited dropped from Read, and the task counts taken from the last TodoWrite. `found` and `previousSegments` are
        /// the caller's (the bytes read, and the compaction segments).
        /// </summary>
        /// <returns>The summary.</returns>
        /// <exception cref="std::bad_alloc">When the copy cannot be made.</exception>
        SessionSummary Finalize() const
        {
            SessionSummary out = _out;
            // The fallback below adds to the Edited set: a copy, so the accumulator stays as fed (a later line may still
            // resolve the Write).
            std::unordered_set<std::wstring> seenEdit = _seenEdit;
            // Any Write whose tool_result never arrived (a truncated tail) falls back to "edited".
            for (const auto& [id, fp] : _pendingWrites)
            {
                const std::wstring base = SeSummaryFileLabel(fp);
                if (_seenCreated.find(base) == _seenCreated.end() && seenEdit.insert(base).second)
                {
                    out.filesEdited.push_back(base);
                }
            }

            // Agentmaster: ordinal within each origin class, the `scratchpad/…` labels grouped LAST
            // (SeSummaryLabelLess) — repo files first, then the session's scratch files, in every list.
            std::sort(out.filesRead.begin(), out.filesRead.end(), SeSummaryLabelLess);
            std::sort(out.filesCreated.begin(), out.filesCreated.end(), SeSummaryLabelLess);
            std::sort(out.filesEdited.begin(), out.filesEdited.end(), SeSummaryLabelLess);
            std::sort(out.skillsLoaded.begin(), out.skillsLoaded.end());
            // A file shown under Files Created / Files Edited is already accounted for there — drop it
            // from Files Read so the same basename is never listed twice (working on a file is the
            // meaningful line; the read of it is implied). Read keeps only files that were ONLY read.
            if (!out.filesRead.empty() && (!out.filesEdited.empty() || !out.filesCreated.empty()))
            {
                std::unordered_set<std::wstring> written(out.filesEdited.begin(), out.filesEdited.end());
                written.insert(out.filesCreated.begin(), out.filesCreated.end());
                out.filesRead.erase(std::remove_if(out.filesRead.begin(), out.filesRead.end(),
                                                    [&written](const std::wstring& f) { return written.count(f) != 0; }),
                                    out.filesRead.end());
            }
            if (_haveTodos)
            {
                for (const auto& t : _lastTodos.arr)
                {
                    if (t.type != json::Value::Type::Obj)
                    {
                        continue;
                    }
                    const std::wstring st = t.StrAt(L"status");
                    if (st == L"completed")
                    {
                        ++out.tasksCompleted;
                    }
                    else if (st == L"pending" || st == L"in_progress")
                    {
                        ++out.tasksPending;
                    }
                }
            }
            return out;
        }

        /// <summary>An estimate of the heap the accumulator holds (the analysis cache's memory budget).</summary>
        /// <returns>Approximate bytes.</returns>
        size_t EstimatedBytes() const noexcept
        {
            const auto strings = [](const std::vector<std::wstring>& v) {
                size_t bytes = v.capacity() * sizeof(std::wstring);
                for (const auto& s : v)
                {
                    bytes += s.capacity() * sizeof(wchar_t);
                }
                return bytes;
            };
            const auto set = [](const std::unordered_set<std::wstring>& v) {
                size_t bytes = v.bucket_count() * sizeof(void*);
                for (const auto& s : v)
                {
                    bytes += sizeof(std::wstring) + 32 + s.capacity() * sizeof(wchar_t);
                }
                return bytes;
            };
            size_t bytes = strings(_out.userMsgs) + strings(_out.userMsgUuids) + strings(_out.filesRead) + strings(_out.filesCreated) +
                           strings(_out.filesEdited) + strings(_out.skillsLoaded) + strings(_out.planFilesRead);
            bytes += set(_seenMsgs) + set(_seenRead) + set(_seenEdit) + set(_seenCreated) + set(_seenSkills) + set(_interactiveAskIds);
            for (const auto& [id, fp] : _pendingWrites)
            {
                bytes += 2 * sizeof(std::wstring) + 32 + (id.capacity() + fp.capacity()) * sizeof(wchar_t);
            }
            return bytes;
        }

    private:
        bool _truncated; // a HEAD read: no compaction restarts (see the constructor)
        SessionSummary _out; // the lists and stamps so far, before the end-of-transcript rules
        std::unordered_set<std::wstring> _seenMsgs, _seenRead, _seenEdit, _seenCreated, _seenSkills;
        // A Write's created-vs-overwrote verdict is in its tool_result ("File created successfully at:"
        // for a NEW file, "...has been updated successfully" otherwise), which arrives in a later user
        // message — so defer Write classification: map the Write's tool_use id -> its file_path here,
        // resolve it when the matching tool_result is seen, and fall back to "edited" for any with no
        // result by end-of-transcript (a truncated tail).
        std::unordered_map<std::wstring, std::wstring> _pendingWrites;
        // Agentmaster: tool_use ids of interactive blocks seen so far (AskUserQuestion, or a listed QUESTION
        // TOOL) — a later user tool_result answering one is a REAL user interaction (the user chose an
        // answer), so it must advance "last user msg" (out.lastUserTs) like a typed prompt. The
        // interactive-tool set IS SessionScanner.h's IsInteractiveTool (asked directly in FeedLine).
        std::unordered_set<std::wstring> _interactiveAskIds;
        json::Value _lastTodos; // the LAST TodoWrite's todos (the task counts)
        bool _haveTodos = false;
        bool _isFirstUser = true; // the next external user line is the conversation's first (plan-start, plan parent)
    };

    // Agentmaster (item 6): the previous-segments tail of the summary analysis (the old AnalyzeSessionTranscriptImpl's last
    // step, moved verbatim), shared by the classic pass and the incremental one.
    //   out  — the summary to complete (out.compacted and out.previousSegments are set).
    //   segs — the transcript's compaction segments in file order (CollectConversationSegments or the kept accumulator's),
    //          taken by value: the current segment is popped off and the rest moved into `out`.
    // Throws std::bad_alloc only.
    static void ApplyPreviousSegments(SessionSummary& out, std::vector<ConversationSegment> segs)
    {
        // Agentmaster (conversation lineage): split by in-file compaction boundaries. The LAST segment
        // is the active conversation (== out.userMsgs: leaf-filtered above AND restarted at each
        // on-branch boundary, now that the live branch crosses compactions); the EARLIER ones are the
        // "previous session(s)" /compact summarized away — surfaced (oldest first) by the summary panel's
        // previous-sessions toggle. Skipped on a truncated head read (a boundary may be cut off). Only
        // non-empty previous segments are kept (an empty one — e.g. back-to-back compactions — is noise).
        // Agentmaster (the summary's compaction lines): the boundary that ended a DROPPED empty segment still
        // happened — it is carried onto the segment kept before it (ConversationSegment::compactions), so the
        // summary's line there reads "×2" instead of losing it. That includes the empty segments right before the
        // current part: a session compacted twice since its last prompt shows both after that prompt.
        if (segs.size() > 1)
        {
            out.compacted = true;
            segs.pop_back(); // drop the current/active segment (already in out.userMsgs)
            for (auto& s : segs)
            {
                if (!s.userMsgs.empty())
                {
                    out.previousSegments.push_back(std::move(s));
                }
                else if (!out.previousSegments.empty() && !s.compactions.empty())
                {
                    auto& kept = out.previousSegments.back().compactions;
                    kept.insert(kept.end(), s.compactions.begin(), s.compactions.end());
                }
            }
        }
    }

    // ===== the incremental summary analysis (UI_THREAD.md §20i, item 6) ======================================================

    namespace
    {
        // How many bytes one read takes: a whole pass streams the file in chunks of this size, so a 458 MB transcript never
        // sits in memory whole and widened, as the classic pass holds it (~1 GB).
        constexpr uint64_t kIncrementalChunkBytes = 8ull << 20;
        // The main pass reuses the first pass's widened text while the new lines hold at most this many bytes (the usual
        // few KB of growth); a bigger region (a whole pass) is read again instead of kept.
        constexpr size_t kIncrementalKeepTextBytes = 16u << 20;
        // How many bytes before the fed end the prefix check hashes: enough to catch a file rewritten in place, one read.
        constexpr uint64_t kIncrementalPrefixCheckBytes = 4096;

        // Closes a file handle when it leaves scope (the engine does not use wil).
        struct TranscriptHandleCloser
        {
            HANDLE handle;
            ~TranscriptHandleCloser()
            {
                if (handle != INVALID_HANDLE_VALUE)
                {
                    ::CloseHandle(handle);
                }
            }
        };

        // Reads up to `length` bytes of `h` at `offset`.
        // Returns what was read: shorter at the end of the file, empty when the seek or the first read failed.
        // Throws std::bad_alloc only (the buffer).
        std::string ReadTranscriptRange(HANDLE h, uint64_t offset, uint64_t length)
        {
            LARGE_INTEGER at{};
            at.QuadPart = static_cast<LONGLONG>(offset);
            if (length == 0 || !::SetFilePointerEx(h, at, nullptr, FILE_BEGIN))
            {
                return {};
            }
            std::string bytes(static_cast<size_t>(length), '\0');
            size_t got = 0;
            while (got < bytes.size())
            {
                DWORD n = 0;
                const DWORD want = static_cast<DWORD>(std::min<uint64_t>(bytes.size() - got, 1u << 20));
                if (!::ReadFile(h, bytes.data() + got, want, &n, nullptr) || n == 0)
                {
                    break;
                }
                got += n;
            }
            bytes.resize(got);
            return bytes;
        }

        // FNV-1a 64 of `bytes` (the prefix check: a changed byte changes it).
        uint64_t TranscriptBytesHash(std::string_view bytes) noexcept
        {
            uint64_t h = 14695981039346656037ull;
            for (const char c : bytes)
            {
                h ^= static_cast<unsigned char>(c);
                h *= 1099511628211ull;
            }
            return h;
        }

        // The hash of the last kIncrementalPrefixCheckBytes before `end` (fewer at a small offset): what an append can never
        // change, so a different hash means the bytes already fed are not this file's any more.
        // Throws std::bad_alloc only.
        uint64_t TranscriptPrefixTailHash(HANDLE h, uint64_t end)
        {
            const uint64_t from = end > kIncrementalPrefixCheckBytes ? end - kIncrementalPrefixCheckBytes : 0;
            const std::string bytes = ReadTranscriptRange(h, from, end - from);
            // A short read hashes differently from the full one taken at the last feed: a start-over, the safe side.
            return TranscriptBytesHash(bytes) ^ (bytes.size() == end - from ? 0 : 0x9E3779B97F4A7C15ull);
        }

        // Whether two FileIdInfo answers name the same file (volume + 128-bit id).
        bool SameTranscriptFile(const FILE_ID_INFO& a, const FILE_ID_INFO& b) noexcept
        {
            return a.VolumeSerialNumber == b.VolumeSerialNumber && std::memcmp(&a.FileId, &b.FileId, sizeof(a.FileId)) == 0;
        }

        // The HOLD-BACK (item 6): Claude Code sometimes writes a `last-prompt` leaf marker BEFORE the message it names (194 of
        // 10,070 markers in a 460 MB transcript, the message 6-15 lines later). Fed in between, the leaf names no node yet,
        // which the live-branch rule reads as "keep every line" — a different verdict for every earlier line, so a whole
        // pass, and another one once the message is written. An update therefore stops before such a marker when it is among
        // the last kHoldBackLines lines, and the next update feeds it with its message: the answer stays the classic analysis
        // of the lines fed, a few lines behind for a moment. A marker whose node is still missing kHoldBackLines lines later is
        // fed (the classic rule then applies: keep-all, a start-over) — a copied file whose history lives in another file.
        constexpr size_t kHoldBackLines = 64;
        // How many bytes before the end of the complete lines the hold-back looks at (its lines and the nodes they name).
        constexpr uint64_t kHoldBackWindowBytes = 4ull << 20;

        // The offset just past the last '\n' in [from, size), or `from` when there is none (reads backwards in blocks).
        // Throws std::bad_alloc only.
        uint64_t FindTranscriptLineEnd(HANDLE h, uint64_t from, uint64_t size)
        {
            constexpr uint64_t kBlock = 64u << 10;
            uint64_t end = size;
            while (end > from)
            {
                const uint64_t begin = end - from > kBlock ? end - kBlock : from;
                const std::string block = ReadTranscriptRange(h, begin, end - begin);
                if (block.size() != end - begin)
                {
                    return from; // a failed read: feed nothing new now (the next update reads again)
                }
                const size_t nl = block.rfind('\n');
                if (nl != std::string::npos)
                {
                    return begin + nl + 1;
                }
                end = begin;
            }
            return from;
        }

        // The value of a raw JSONL line's `"leafUuid":"…"` field ("" when the line has none). A raw byte search: Claude Code
        // writes compact JSON, and the same text inside a message's string is escaped (\"leafUuid\":\"), so it never matches;
        // a false match could only hold lines back for a moment (the answer stays the classic one of the lines fed).
        std::string RawLeafUuid(std::string_view line)
        {
            constexpr std::string_view kKey = "\"leafUuid\":\"";
            const size_t at = line.find(kKey);
            if (at == std::string_view::npos)
            {
                return {};
            }
            const size_t from = at + kKey.size();
            const size_t to = line.find('"', from);
            return to == std::string_view::npos ? std::string{} : std::string{ line.substr(from, to - from) };
        }

        // How far an update feeds: `completeEnd`, or the start of a run of trailing leaf-marker lines (within the last
        // kHoldBackLines lines of [from, completeEnd)) whose leaves name no node yet — neither one fed before (`graph`) nor
        // one in the bytes the update would feed before that marker. Walks back marker by marker, so the last marker the
        // update feeds names a known node. Never moves before `from`.
        // Throws std::bad_alloc only.
        uint64_t FindTranscriptFeedEnd(HANDLE h, uint64_t from, uint64_t completeEnd, const BranchGraph& graph)
        {
            if (completeEnd <= from)
            {
                return completeEnd;
            }
            const uint64_t winStart = completeEnd - from > kHoldBackWindowBytes ? completeEnd - kHoldBackWindowBytes : from;
            const std::string win = ReadTranscriptRange(h, winStart, completeEnd - winStart);
            if (win.size() != completeEnd - winStart)
            {
                return completeEnd; // a short read: no hold-back (the classic rule applies)
            }
            // The window's complete lines (it ends with '\n'; a window that starts mid-line skips that partial first line).
            std::vector<size_t> starts;
            size_t pos = 0;
            if (winStart > from)
            {
                const size_t nl = win.find('\n');
                if (nl == std::string::npos)
                {
                    return completeEnd;
                }
                pos = nl + 1;
            }
            const size_t firstLine = pos;
            while (pos < win.size())
            {
                starts.push_back(pos);
                const size_t nl = win.find('\n', pos);
                pos = nl == std::string::npos ? win.size() : nl + 1;
            }
            const size_t firstCandidate = starts.size() > kHoldBackLines ? starts.size() - kHoldBackLines : 0;
            size_t hold = starts.size(); // feed every line before starts[hold]; starts.size() = nothing held back
            for (;;)
            {
                size_t m = hold;
                std::string leaf;
                while (m > firstCandidate)
                {
                    --m;
                    const size_t lineEnd = m + 1 < starts.size() ? starts[m + 1] : win.size();
                    leaf = RawLeafUuid(std::string_view{ win }.substr(starts[m], lineEnd - starts[m]));
                    if (!leaf.empty())
                    {
                        break;
                    }
                }
                if (leaf.empty())
                {
                    break; // no marker among the candidate lines before the hold: feed up to it
                }
                if (graph.FirstLineOf(std::wstring(leaf.begin(), leaf.end())) != UINT64_MAX)
                {
                    break; // its node was fed before
                }
                const std::string node = "\"uuid\":\"" + leaf + "\"";
                const size_t holdAt = hold < starts.size() ? starts[hold] : win.size();
                if (std::string_view{ win }.substr(firstLine, holdAt - firstLine).find(node) != std::string_view::npos)
                {
                    break; // its node is among the lines this update feeds
                }
                hold = m; // not written yet: hold back from this marker on, and look at the marker before it
            }
            return hold == starts.size() ? completeEnd : winStart + starts[hold];
        }

        // Calls f(line) for every non-empty line of `text`, each without its trailing '\r's — the classic pass's own split
        // (its loops over the widened text), so both passes see the same lines in the same order.
        template <typename F>
        void ForEachTranscriptLine(std::wstring_view text, F&& f)
        {
            size_t start = 0;
            for (size_t i = 0; i <= text.size(); ++i)
            {
                if (i < text.size() && text[i] != L'\n')
                {
                    continue;
                }
                std::wstring_view line = text.substr(start, i - start);
                start = i + 1;
                while (!line.empty() && line.back() == L'\r')
                {
                    line.remove_suffix(1);
                }
                if (!line.empty())
                {
                    f(line);
                }
            }
        }
    }

    // The kept state of one transcript's analysis (IncrementalTranscriptAnalysis; see ProcessInspect.h).
    struct IncrementalTranscriptAnalysis::Impl
    {
        BranchGraph graph; // the live-branch graph of every line fed (ActiveBranchUuids' pass 1)
        TranscriptSegmentAccumulator segments; // the compaction segments of every line fed
        SummaryLineAccumulator lines{ false }; // the main pass over every line fed (a whole-file analysis: never truncated)
        std::vector<bool> activeMarks; // the live branch every fed line was judged by, per uuid id (empty = keep-all)
        uint64_t consumedBytes = 0; // every byte before this offset (just past a '\n') was fed
        uint64_t linesFed = 0; // non-empty lines fed: the next line's ordinal
        uint64_t prefixHash = 0; // TranscriptPrefixTailHash at consumedBytes
        FILE_ID_INFO fileId{}; // the file fed (a different id = another file at the path)
        bool fileIdKnown = false;
        bool found = false; // the file had bytes at the last feed (SessionSummary::found)
        std::shared_ptr<const std::vector<std::wstring>> questionTools; // the question-tool list the main pass judged by
        uint64_t wholePasses = 0;
        uint64_t incrementalPasses = 0;
        uint64_t tailFallbacks = 0;
        uint64_t heldBackUpdates = 0; // updates that left complete lines for the next one (a leaf marker's message not written yet)

        // Forgets everything fed (the counters stay): the next feed is a whole pass from the first byte.
        // Throws std::bad_alloc only (the fresh members).
        void StartOver()
        {
            graph = BranchGraph{};
            segments = TranscriptSegmentAccumulator{};
            lines = SummaryLineAccumulator{ false };
            activeMarks.clear();
            consumedBytes = 0;
            linesFed = 0;
            prefixHash = 0;
            found = false;
        }

        // Whether every line fed before `earlierLines` keeps its live-branch verdict under `now`: the same keep-all state,
        // and the same membership for every node those lines carried first (a later occurrence is skipped either way, and
        // an edge to a uuid no line carries decides no line). False = a rewind (or a leaf marker appearing, or naming a node
        // written only now) changed an earlier verdict, and those lines must be judged again.
        bool EarlierVerdictsKept(const std::vector<bool>& now, uint64_t earlierLines) const
        {
            if (now.empty() != activeMarks.empty())
            {
                return false; // keep-all on one side only: every earlier line's verdict may differ
            }
            if (now.empty())
            {
                return true; // keep-all before and now: every earlier line was and is kept
            }
            // One mark per uuid id: the ids met since the last update extend the marks (absent = off the branch then).
            const size_t ids = now.size() > activeMarks.size() ? now.size() : activeMarks.size();
            for (size_t id = 0; id < ids; ++id)
            {
                if (graph.FirstLineOfId(static_cast<uint32_t>(id)) >= earlierLines)
                {
                    continue; // first carried by a new line, or by no line (an edge's target): it decides no earlier line
                }
                const bool before = id < activeMarks.size() && activeMarks[id];
                const bool after = id < now.size() && now[id];
                if (before != after)
                {
                    return false; // an earlier line moved on or off the branch
                }
            }
            return true;
        }

        // The summary of everything fed: the main pass finalized on a copy, the bytes' presence, the previous segments.
        // Throws std::bad_alloc only.
        SessionSummary Snapshot() const
        {
            SessionSummary out = lines.Finalize();
            out.found = found;
            ApplyPreviousSegments(out, segments.Segments());
            return out;
        }

        // Feeds the complete lines of [consumedBytes, size) — less a run held back at a leaf marker whose message is not
        // written yet (FindTranscriptFeedEnd) — and answers the summary (Update's work after its checks). Two passes over the
        // new lines, as the classic analysis makes over the whole text: the first feeds the graph and the segments, then the
        // live branch is computed, then the second feeds the main pass with each line's verdicts. When the new lines changed
        // an earlier line's verdict it starts over once and feeds the whole file. The answer is the classic analysis of the
        // lines fed — or, when the file ends in an unterminated line that already parses, one classic pass of the whole file.
        // Throws std::bad_alloc only.
        SessionSummary FeedTo(HANDLE h, uint64_t size, const std::wstring& transcriptPath);
    };

    SessionSummary IncrementalTranscriptAnalysis::Impl::FeedTo(HANDLE h, uint64_t size, const std::wstring& transcriptPath)
    {
        const uint64_t startBytes = consumedBytes;
        const uint64_t startLines = linesFed;

        // What this update feeds: the complete lines added since the last one (up to the last newline; an unterminated last
        // line is usually a write in progress), less a trailing run held back at a leaf marker whose message is not written
        // yet (FindTranscriptFeedEnd).
        const uint64_t completeEnd = FindTranscriptLineEnd(h, startBytes, size);
        const uint64_t feedEnd = FindTranscriptFeedEnd(h, startBytes, completeEnd, graph);

        // PASS 1 (the graph and the segments) over [startBytes, feedEnd), read in chunks. `carry` holds a chunk's bytes after
        // its last newline (a line longer than one chunk). The scrub and the widening run per chunk of COMPLETE lines: a JSON
        // string never spans a newline and a UTF-8 sequence never contains one, so a chunk boundary changes neither.
        std::string carry;
        uint64_t pos = startBytes;
        uint64_t ordinal = startLines;
        std::vector<std::wstring> keptText;
        size_t keptBytes = 0;
        bool keepText = true;
        const auto feedGraph = [this, &ordinal](std::wstring_view line) {
            const uint64_t lineOrdinal = ordinal++;
            const auto parsed = json::Parse(line);
            if (!parsed || parsed->type != json::Value::Type::Obj)
            {
                return; // counted (the ordinal), never fed: as every pass skips it
            }
            graph.FeedLine(*parsed, lineOrdinal);
            const std::wstring uuid = parsed->StrAt(L"uuid");
            // The graph was fed this line first, so its uuid's first line is this one exactly when this is its first occurrence.
            segments.FeedLine(*parsed, uuid.empty() || graph.FirstLineOf(uuid) == lineOrdinal);
        };
        while (pos < feedEnd)
        {
            std::string chunk = ReadTranscriptRange(h, pos, std::min<uint64_t>(kIncrementalChunkBytes, feedEnd - pos));
            if (chunk.empty())
            {
                break; // a failed read: caught below (the two passes would not agree)
            }
            pos += chunk.size();
            carry.append(chunk);
            const size_t lastNewline = carry.rfind('\n');
            if (lastNewline == std::string::npos)
            {
                continue; // one line longer than the chunk so far: keep reading until it ends
            }
            std::string complete = carry.substr(0, lastNewline + 1);
            carry.erase(0, lastNewline + 1);
            std::wstring wide = Utf8ToWide(ScrubLargeBase64Payloads(std::move(complete)));
            ForEachTranscriptLine(wide, feedGraph);
            if (keepText)
            {
                keptBytes += wide.size() * sizeof(wchar_t);
                if (keptBytes <= kIncrementalKeepTextBytes)
                {
                    keptText.push_back(std::move(wide));
                }
                else
                {
                    keepText = false; // a whole pass: the second pass reads the file again rather than keep it all
                    keptText.clear();
                    keptText.shrink_to_fit();
                }
            }
        }
        const uint64_t firstPassEnd = ordinal;
        if (pos != feedEnd || !carry.empty())
        {
            // A read failed, or the bytes changed under the read (feedEnd ends a line, so a full read leaves no carry): the
            // graph may hold part of a line set — forget it all; the next update starts over.
            StartOver();
            return SessionSummary{};
        }

        std::vector<bool> nowActive = graph.ActiveMarks();
        if (startLines > 0 && !EarlierVerdictsKept(nowActive, startLines))
        {
            // The new lines moved the live branch over earlier lines (a double-ESC rewind; a stratum's first leaf marker): those
            // lines must be judged again, so feed the whole file once from its first byte (startLines is 0 then: no recursion).
            StartOver();
            return FeedTo(h, size, transcriptPath);
        }

        // PASS 2 (the main pass) over the same lines, each with the classic pass's two verdicts.
        ordinal = startLines;
        const auto feedLines = [this, &ordinal, &nowActive](std::wstring_view line) {
            const uint64_t lineOrdinal = ordinal++;
            const auto parsed = json::Parse(line);
            if (!parsed || parsed->type != json::Value::Type::Obj)
            {
                return;
            }
            const std::wstring uuid = parsed->StrAt(L"uuid");
            // A re-written copy is a LATER occurrence of a uuid (its first line is another); the live branch is the one the
            // lines fed give now (empty = keep-all), as AnalyzeSessionTranscriptImpl decides both.
            const uint32_t id = uuid.empty() ? BranchGraph::kNoId : graph.IdOf(uuid);
            const bool firstOccurrence = uuid.empty() || graph.FirstLineOfId(id) == lineOrdinal;
            const bool onActiveBranch = nowActive.empty() || uuid.empty() || (id < nowActive.size() && nowActive[id]);
            lines.FeedLine(*parsed, firstOccurrence, onActiveBranch);
        };
        if (keepText)
        {
            for (const auto& wide : keptText)
            {
                ForEachTranscriptLine(wide, feedLines);
            }
        }
        else
        {
            // A region too big to keep (a whole pass): read it again in chunks of complete lines (the file only grows, so the
            // bytes before feedEnd are the ones the first pass read).
            std::string again;
            uint64_t at = startBytes;
            while (at < feedEnd)
            {
                std::string chunk = ReadTranscriptRange(h, at, std::min<uint64_t>(kIncrementalChunkBytes, feedEnd - at));
                if (chunk.empty())
                {
                    break;
                }
                at += chunk.size();
                again.append(chunk);
                const size_t lastNewline = again.rfind('\n');
                if (lastNewline == std::string::npos)
                {
                    continue;
                }
                std::string complete = again.substr(0, lastNewline + 1);
                again.erase(0, lastNewline + 1);
                ForEachTranscriptLine(Utf8ToWide(ScrubLargeBase64Payloads(std::move(complete))), feedLines);
            }
        }
        if (ordinal != firstPassEnd)
        {
            // The second pass did not see the lines the first one fed (a failed re-read, a file rewritten in between): the
            // state is no longer one file's — forget it and answer "cannot read" (the next update starts over).
            StartOver();
            return SessionSummary{};
        }

        activeMarks = std::move(nowActive);
        consumedBytes = feedEnd;
        linesFed = ordinal;
        prefixHash = TranscriptPrefixTailHash(h, feedEnd);
        found = size > 0;
        if (startBytes == 0)
        {
            ++wholePasses;
        }
        else
        {
            ++incrementalPasses;
        }
        if (feedEnd < completeEnd)
        {
            ++heldBackUpdates;
        }

        // The unterminated last line: the classic pass reads it as a line too. When it already parses as a JSON object, only
        // the classic pass gives the classic answer — run it once (rare in a live transcript: Claude Code writes a line and
        // its newline in one write; a hand-written file without a final newline is the usual case), the state staying where
        // it is. Otherwise it fails to parse there as here and changes nothing.
        if (size > completeEnd)
        {
            const std::string rawTail = ReadTranscriptRange(h, completeEnd, size - completeEnd);
            const std::wstring tail = Utf8ToWide(ScrubLargeBase64Payloads(rawTail));
            std::wstring_view tailLine{ tail };
            while (!tailLine.empty() && tailLine.back() == L'\r')
            {
                tailLine.remove_suffix(1);
            }
            if (!tailLine.empty())
            {
                if (const auto parsed = json::Parse(tailLine); parsed && parsed->type == json::Value::Type::Obj)
                {
                    ++tailFallbacks;
                    return AnalyzeSessionTranscriptImpl(transcriptPath, 0);
                }
            }
        }
        return Snapshot();
    }

    IncrementalTranscriptAnalysis::IncrementalTranscriptAnalysis() :
        _impl{ std::make_unique<Impl>() }
    {
    }

    IncrementalTranscriptAnalysis::~IncrementalTranscriptAnalysis() = default;
    IncrementalTranscriptAnalysis::IncrementalTranscriptAnalysis(IncrementalTranscriptAnalysis&&) noexcept = default;
    IncrementalTranscriptAnalysis& IncrementalTranscriptAnalysis::operator=(IncrementalTranscriptAnalysis&&) noexcept = default;

    SessionSummary IncrementalTranscriptAnalysis::Update(const std::wstring& transcriptPath)
    {
        if (!_impl)
        {
            _impl = std::make_unique<Impl>(); // a moved-from analysis starts afresh
        }
        Impl& s = *_impl;
        // The classic pass's read: shared read / write / delete, so a live transcript is read while Claude writes it.
        const HANDLE h = ::CreateFileW(transcriptPath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                       nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE)
        {
            return SessionSummary{}; // ReadFileHead's "cannot read" (found false); the kept state waits for the next update
        }
        const TranscriptHandleCloser closer{ h };
        LARGE_INTEGER sizeNow{};
        if (!::GetFileSizeEx(h, &sizeNow))
        {
            return SessionSummary{}; // as unreadable as a file the classic pass reads 0 bytes of
        }
        const uint64_t size = static_cast<uint64_t>(sizeNow.QuadPart);
        FILE_ID_INFO fileId{};
        const bool fileIdKnown = ::GetFileInformationByHandleEx(h, FileIdInfo, &fileId, sizeof(fileId)) != FALSE;
        const auto questionTools = InstalledQuestionToolPatterns();
        if (s.consumedBytes > 0)
        {
            // The bytes fed must still be this file's first bytes, and the question tools the ones the fed lines were judged
            // by (their "last user msg" verdicts); else start over from the first byte.
            const bool sameFile = !(s.fileIdKnown && fileIdKnown) || SameTranscriptFile(s.fileId, fileId);
            const bool onlyGrew = size >= s.consumedBytes && TranscriptPrefixTailHash(h, s.consumedBytes) == s.prefixHash;
            if (!sameFile || !onlyGrew || s.questionTools != questionTools)
            {
                s.StartOver();
            }
        }
        s.fileId = fileId;
        s.fileIdKnown = fileIdKnown;
        s.questionTools = questionTools;
        return s.FeedTo(h, size, transcriptPath);
    }

    size_t IncrementalTranscriptAnalysis::EstimatedBytes() const noexcept
    {
        if (!_impl)
        {
            return 0;
        }
        const Impl& s = *_impl;
        return sizeof(Impl) + s.graph.EstimatedBytes() + s.segments.EstimatedBytes() + s.lines.EstimatedBytes() + s.activeMarks.capacity() / 8;
    }

    uint64_t IncrementalTranscriptAnalysis::ConsumedBytes() const noexcept
    {
        return _impl ? _impl->consumedBytes : 0;
    }

    uint64_t IncrementalTranscriptAnalysis::WholePasses() const noexcept
    {
        return _impl ? _impl->wholePasses : 0;
    }

    uint64_t IncrementalTranscriptAnalysis::IncrementalPasses() const noexcept
    {
        return _impl ? _impl->incrementalPasses : 0;
    }

    uint64_t IncrementalTranscriptAnalysis::TailFallbacks() const noexcept
    {
        return _impl ? _impl->tailFallbacks : 0;
    }

    uint64_t IncrementalTranscriptAnalysis::HeldBackUpdates() const noexcept
    {
        return _impl ? _impl->heldBackUpdates : 0;
    }

    // Agentmaster (analyze footprint): the process-wide analyze cache + in-flight serialization.
    // The summary surfaces (per-tab overlay panel, the Manager's release Summary pane, the Sessions
    // detail + neighbor prefetches) all whole-file-analyze the SAME transcript within one tick of a
    // resume's SessionStart; before this, one heavy file was read + widened + parsed 2-4x
    // CONCURRENTLY — the transient burst (5-8x file size each) behind the v0.6.x resume crash-loop.
    // Keyed by (path, maxBytes) and validated by (size, mtime): an append moves both => a fresh pass.
    // A caller that finds its key IN FLIGHT blocks on the condvar and then serves the finisher's
    // cached result — so N simultaneous consumers cost ONE analyze + N-1 copies. Throws inside the
    // analysis release the in-flight key via RAII (waiters retry; nothing is cached), and the wrapper's
    // catch still returns empty. Plain statics — the engine has no init order dependency on these.
    //
    // Agentmaster (UI_THREAD.md §20i, item 6 — the incremental summary analysis): a whole-file entry also KEEPS its
    // transcript's analysis (IncrementalTranscriptAnalysis), so the next pass after an append feeds only the new lines: a
    // running session's summary costs its growth, not its size (a 458 MB transcript: ~20 s per pass before, at every 5-s
    // tick of every summary showing it). 12 entries (4 before), within a memory budget for the kept analyses: the least
    // recently used analysis is dropped (its summary kept) when they hold more than kAnalyzeStateBudgetBytes, and one larger
    // than kAnalyzeStateMaxBytes is never kept (its next pass is a whole one again). A kept analysis is taken OUT of its
    // entry while one thread updates it — the in-flight key keeps every other caller of the path waiting meanwhile.
    namespace
    {
        struct AnalyzeCacheEntry
        {
            std::wstring path;
            size_t maxBytes = 0;
            int64_t size = -1;
            int64_t mtime = -1;
            uint64_t lastUse = 0;
            SessionSummary result;
            // The kept analysis of a whole-file entry; null for a head read, while a thread updates it, and once dropped
            // for the budget (the next pass of the path then starts over from the first byte).
            std::unique_ptr<IncrementalTranscriptAnalysis> state;
            size_t stateBytes = 0; // state->EstimatedBytes() when it was stored (0 without a state)
        };
        constexpr size_t kAnalyzeCacheSlots = 12;
        constexpr size_t kAnalyzeStateBudgetBytes = 192ull << 20; // ~192 MB for every kept analysis together
        constexpr size_t kAnalyzeStateMaxBytes = 96ull << 20; // a single analysis above ~96 MB is not kept
        std::mutex g_analyzeMutex;
        std::condition_variable g_analyzeCv;
        std::vector<AnalyzeCacheEntry> g_analyzeCache; // <= kAnalyzeCacheSlots entries
        std::vector<std::pair<std::wstring, size_t>> g_analyzeInFlight; // keys being analyzed RIGHT NOW
        uint64_t g_analyzeUseTick = 0;

        // Takes the least recently used kept analyses out of their entries (their summaries stay) until the kept ones fit the
        // budget; `keep`, the entry just stored, goes last. The analyses taken out go to `dropped`, freed by the caller AFTER
        // the lock (a big analysis takes milliseconds to free). Callers hold g_analyzeMutex and reserved `dropped` for every
        // slot, so the push never allocates. Never throws.
        void EnforceAnalyzeStateBudget(const AnalyzeCacheEntry* keep, std::vector<std::unique_ptr<IncrementalTranscriptAnalysis>>& dropped) noexcept
        {
            for (;;)
            {
                size_t total = 0;
                AnalyzeCacheEntry* oldest = nullptr;
                for (auto& e : g_analyzeCache)
                {
                    if (!e.state)
                    {
                        continue;
                    }
                    total += e.stateBytes;
                    if (&e != keep && (!oldest || e.lastUse < oldest->lastUse))
                    {
                        oldest = &e;
                    }
                }
                if (total <= kAnalyzeStateBudgetBytes || !oldest || dropped.size() == dropped.capacity())
                {
                    return; // fits, or only the new entry's analysis is left (it is within kAnalyzeStateMaxBytes)
                }
                dropped.push_back(std::move(oldest->state));
                oldest->stateBytes = 0;
            }
        }
    }

    static SessionSummary AnalyzeSessionTranscriptCached(std::wstring_view transcriptPath, size_t maxBytes)
    {
        // Stat first: no stat => no cache identity => analyze directly (the classic pass's own read returns
        // empty for a missing file, preserving the legacy "not found" result exactly).
        const std::wstring path{ transcriptPath };
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (!::GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad) ||
            (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        {
            return AnalyzeSessionTranscriptImpl(transcriptPath, maxBytes);
        }
        ULARGE_INTEGER sz{}, mt{};
        sz.LowPart = fad.nFileSizeLow;
        sz.HighPart = fad.nFileSizeHigh;
        mt.LowPart = fad.ftLastWriteTime.dwLowDateTime;
        mt.HighPart = fad.ftLastWriteTime.dwHighDateTime;
        const int64_t size = static_cast<int64_t>(sz.QuadPart);
        const int64_t mtime = static_cast<int64_t>(mt.QuadPart);

        std::unique_ptr<IncrementalTranscriptAnalysis> state; // a whole-file entry's kept analysis, taken out to update
        {
            std::unique_lock<std::mutex> lk(g_analyzeMutex);
            for (;;)
            {
                for (auto& e : g_analyzeCache) // hit: same key, file unchanged since it was computed
                {
                    if (e.maxBytes == maxBytes && e.size == size && e.mtime == mtime && e.path == path)
                    {
                        e.lastUse = ++g_analyzeUseTick;
                        return e.result; // a COPY — callers mutate their result freely
                    }
                }
                const auto key = std::make_pair(path, maxBytes);
                if (std::find(g_analyzeInFlight.begin(), g_analyzeInFlight.end(), key) == g_analyzeInFlight.end())
                {
                    g_analyzeInFlight.push_back(key);
                    break; // we analyze
                }
                g_analyzeCv.wait(lk); // someone else is analyzing this file — wait, then re-check the cache
            }
            if (maxBytes == 0)
            {
                for (auto& e : g_analyzeCache)
                {
                    if (e.maxBytes == 0 && e.path == path && e.state)
                    {
                        state = std::move(e.state); // ours until stored back below (the key is in flight)
                        e.stateBytes = 0;
                        break;
                    }
                }
            }
        }

        // RAII: ALWAYS release the in-flight key + wake waiters — a throw below must not strand them.
        struct InFlightGuard
        {
            std::wstring path;
            size_t maxBytes;
            ~InFlightGuard()
            {
                std::lock_guard<std::mutex> g(g_analyzeMutex);
                const auto key = std::make_pair(path, maxBytes);
                g_analyzeInFlight.erase(std::remove(g_analyzeInFlight.begin(), g_analyzeInFlight.end(), key),
                                        g_analyzeInFlight.end());
                g_analyzeCv.notify_all();
            }
        } guard{ path, maxBytes };

        // A whole-file read goes through the kept analysis (new lines only, or a whole pass the first time); a head read is
        // the classic pass. A throw leaves `state` to die here: a half-fed analysis is never stored back.
        SessionSummary result;
        if (maxBytes == 0)
        {
            if (!state)
            {
                state = std::make_unique<IncrementalTranscriptAnalysis>();
            }
            result = state->Update(path);
        }
        else
        {
            result = AnalyzeSessionTranscriptImpl(transcriptPath, maxBytes);
        }

        // Analyses dropped below (an evicted entry's, the budget's) are freed after the lock, when this goes out of scope;
        // reserved for every slot plus this call's own, so no push under the lock ever allocates.
        std::vector<std::unique_ptr<IncrementalTranscriptAnalysis>> dropped;
        dropped.reserve(kAnalyzeCacheSlots + 1);
        {
            std::lock_guard<std::mutex> g(g_analyzeMutex);
            AnalyzeCacheEntry* slot = nullptr;
            for (auto& e : g_analyzeCache) // reuse this key's stale entry if present
            {
                if (e.maxBytes == maxBytes && e.path == path)
                {
                    slot = &e;
                    break;
                }
            }
            if (!slot && g_analyzeCache.size() < kAnalyzeCacheSlots)
            {
                slot = &g_analyzeCache.emplace_back();
            }
            if (!slot) // evict LRU
            {
                slot = &g_analyzeCache.front();
                for (auto& e : g_analyzeCache)
                {
                    if (e.lastUse < slot->lastUse)
                    {
                        slot = &e;
                    }
                }
            }
            slot->path = path;
            slot->maxBytes = maxBytes;
            slot->size = size;
            slot->mtime = mtime;
            slot->lastUse = ++g_analyzeUseTick;
            slot->result = result;
            if (slot->state)
            {
                dropped.push_back(std::move(slot->state)); // an evicted entry's analysis (another path's)
            }
            slot->stateBytes = 0;
            if (state)
            {
                const size_t bytes = state->EstimatedBytes();
                if (bytes <= kAnalyzeStateMaxBytes)
                {
                    slot->state = std::move(state);
                    slot->stateBytes = bytes;
                }
            }
            EnforceAnalyzeStateBudget(slot, dropped);
        }
        return result; // `dropped`, and an analysis too big to keep, are freed here — outside the lock
    }

    // Agentmaster (extra-safe): a transcript parser must NEVER throw into its caller. Most callers run on
    // a BACKGROUND thread inside a fire_and_forget coroutine (the summary panel, alt-nav, the Sessions
    // browser) or the scanner thread, where an uncaught exception -- a malformed/partial .jsonl, an
    // unguarded substr, a std::bad_alloc on a huge file -- would unwind with no frame to catch it and
    // std::terminate the whole app, taking every session with it. This thin wrapper contains any throw
    // and returns an empty result (== the existing "not found" path); the real work is the Impl below
    // (served through the burst-collapsing cache above). OutputDebugString can't throw, so it stays as
    // the debugger-attached signal — but it is only visible with a debugger attached AT THE TIME, which
    // made these swallows effectively silent in the field. Per the never-lose-a-swallowed-exception
    // policy each now ALSO calls LogSwallowedException (type/hr/message + the VEH-captured throw-site
    // stack -> hooks.log). That costs no purity: this TU already includes ClaudeSpawn.h, and
    // ClaudeSpawn.cpp is linked into BOTH the standalone test harness and the CLI, so the engine still
    // builds exactly where it did before. (Being noexcept + throttled, it can't turn a contained parse
    // bug into a new failure.)
    SessionSummary AnalyzeSessionTranscript(std::wstring_view transcriptPath, size_t maxBytes)
    {
        try
        {
            return AnalyzeSessionTranscriptCached(transcriptPath, maxBytes);
        }
        catch (...)
        {
            OutputDebugStringW(L"[Agentmaster] AnalyzeSessionTranscript: swallowed parse exception (no crash)\n");
            LogSwallowedException(L"AnalyzeSessionTranscript"); // + hooks.log: OutputDebugString needs a live debugger
            return {};
        }
    }

    // Agentmaster (UI_THREAD.md §20i, item 6): the classic analysis without the cache — see ProcessInspect.h. The same
    // containment as AnalyzeSessionTranscript: a throw is logged and answered with an empty summary.
    SessionSummary AnalyzeSessionTranscriptClassic(std::wstring_view transcriptPath, size_t maxBytes) noexcept
    {
        try
        {
            return AnalyzeSessionTranscriptImpl(transcriptPath, maxBytes);
        }
        catch (...)
        {
            OutputDebugStringW(L"[Agentmaster] AnalyzeSessionTranscriptClassic: swallowed parse exception (no crash)\n");
            LogSwallowedException(L"AnalyzeSessionTranscriptClassic");
            return {};
        }
    }

    static std::vector<ConversationSegment> CollectConversationLineageImpl(const std::wstring& sessionId,
                                                                           const std::wstring& cwd,
                                                                           int maxDepth);
    // Agentmaster (extra-safe): the lineage walk re-reads the CURRENT transcript whole + up to
    // maxDepth parent transcripts whole, always from a background fire_and_forget (the overlay's
    // summary loader) — the same no-frame-to-catch context AnalyzeSessionTranscript's wrapper exists
    // for. Its per-hop analyzes are already contained, but its OWN body (path resolution, quick-facts
    // reads, vector splices) was not: a std::bad_alloc mid-walk was a process kill. Contain + return
    // empty ("no parents"), the intended degradation.
    std::vector<ConversationSegment> CollectConversationLineage(const std::wstring& sessionId,
                                                                const std::wstring& cwd,
                                                                int maxDepth)
    {
        try
        {
            return CollectConversationLineageImpl(sessionId, cwd, maxDepth);
        }
        catch (...)
        {
            OutputDebugStringW(L"[Agentmaster] CollectConversationLineage: swallowed exception (no crash)\n");
            LogSwallowedException(L"CollectConversationLineage"); // + hooks.log: OutputDebugString needs a live debugger
            return {};
        }
    }

    static std::vector<ConversationSegment> CollectConversationLineageImpl(const std::wstring& sessionId,
                                                                           const std::wstring& cwd,
                                                                           int maxDepth)
    {
        std::vector<ConversationSegment> lineage;
        if (sessionId.empty())
        {
            return lineage;
        }
        // Cycle-safe: every id we touch (the start + each resolved parent) goes in `seen`, so a
        // pathological loop (a self-pointing parentSessionId, a continuation graph cycle) can't spin.
        std::unordered_set<std::wstring> seen;
        seen.insert(sessionId);

        // State carried hop-to-hop. The FIRST hop needs the CURRENT session's parentSessionId (the
        // plan-restart "read the full transcript at: <parent>.jsonl" link) — read it once here (whole
        // file: the marker rides the first external-user message, but that message can be a large plan
        // paste, so don't risk truncating it). Each later hop gets its parentSessionId from the same
        // read that yields its segments (no extra IO).
        std::wstring curId = sessionId;
        std::wstring curCwd = cwd;
        std::wstring curParentId;
        {
            const std::wstring curPath = ResolveClaudeTranscriptPath(curId);
            if (!curPath.empty())
            {
                curParentId = AnalyzeSessionTranscript(curPath, 0 /* whole file */).parentSessionId;
            }
        }

        for (int depth = 0; depth < maxDepth; ++depth)
        {
            // Resolve cur's predecessor: ONLY a plan-restart PARENT — an EXPLICIT cross-file link the child
            // transcript itself carries ("read the full transcript at: <parent>.jsonl"). The former /clear
            // continuation predecessor (a same-cwd session that merely started shortly before) was REMOVED:
            // there is no solid on-disk signal for a /clear successor (/clear leaves no link; /compact is
            // IN-PLACE in the same file), so the timing heuristic merged unrelated conversations into a
            // false lineage. Plan-restart, by contrast, is a real reference and stays. [Agentmaster]
            std::wstring predId;
            std::wstring predCwd;
            if (!curParentId.empty() && curParentId != curId && !seen.count(curParentId) &&
                !ResolveClaudeTranscriptPath(curParentId).empty())
            {
                predId = curParentId; // plan-restart parent (solid, explicit)
            }
            if (predId.empty())
            {
                break; // no explicit cross-file parent — the lineage ends here
            }
            seen.insert(predId);

            const std::wstring predPath = ResolveClaudeTranscriptPath(predId);
            if (predPath.empty())
            {
                break; // the parent's transcript is gone — stop rather than guess past it
            }
            const auto pa = AnalyzeSessionTranscript(predPath, 0 /* whole file */);

            // The predecessor contributes, OLDEST FIRST: its OWN in-file /compact history, then a
            // segment for its active (leaf) messages — the part its own file did NOT summarize away.
            // So the panel's "previous session N" list spans files seamlessly (a parent that was itself
            // /compact'ed surfaces as several numbered sessions).
            std::vector<ConversationSegment> contribution = pa.previousSegments;
            if (!pa.userMsgs.empty())
            {
                ConversationSegment leaf;
                leaf.userMsgs = pa.userMsgs; // a plain cross-file join => no compaction label (header reads "Previous session N")
                contribution.push_back(std::move(leaf));
            }
            // Prepend the whole contribution BEFORE everything gathered so far — this parent is older.
            lineage.insert(lineage.begin(), contribution.begin(), contribution.end());

            // Advance: the predecessor becomes `cur`. Its parentSessionId comes from the SAME read. Its
            // cwd advances to the predecessor's REAL dir — a plan-parent hop may land in a DIFFERENT dir,
            // so the NEXT hop's plan-parent resolution + segment read look in the right place. One cheap
            // head read; plan hops are rare.
            curId = predId;
            curParentId = pa.parentSessionId;
            if (predCwd.empty())
            {
                predCwd = ReadTranscriptQuickFacts(predPath, 0).cwd;
            }
            if (!predCwd.empty())
            {
                curCwd = predCwd;
            }
        }
        return lineage;
    }

    // Agentmaster (UI_THREAD.md §20i, item 6): the CLASSIC analysis — the whole text read at once, then its three walks (the
    // live branch, the main pass, the compaction segments) — composed from the same pieces the incremental analysis feeds
    // (ActiveBranchUuids / BranchGraph, SummaryLineAccumulator, CollectConversationSegments / TranscriptSegmentAccumulator,
    // ApplyPreviousSegments). What a head read (maxBytes != 0) runs, what a transcript's unterminated-but-parseable last line
    // falls back to, and the reference TestIncrementalSummaryAnalysis compares the incremental analysis with.
    static SessionSummary AnalyzeSessionTranscriptImpl(std::wstring_view transcriptPath, size_t maxBytes)
    {
        SessionSummary out;
        if (transcriptPath.empty())
        {
            return out;
        }
        // Scrub pasted-image base64 blobs BEFORE widening — an image-heavy transcript otherwise costs
        // 5-8x its file size in transient allocations for bytes no summary field ever reads.
        const std::string bytes = ScrubLargeBase64Payloads(ReadFileHead(std::wstring{ transcriptPath }, maxBytes));
        if (bytes.empty())
        {
            return out;
        }
        const bool truncated = (maxBytes != 0);
        const std::wstring wide = Utf8ToWide(bytes);

        // Agentmaster (revert-aware DISPLAY): a Claude double-ESC rewind orphans the abandoned
        // branch's message lines — they stay in the file, INTERLEAVED with the live ones — so the
        // summary panel must show ONLY the live branch (the chain from the current leaf to root).
        // Build that uuid set ONCE and skip any node not on it. Computed on a FULL read only: a
        // truncated head read's tail leaf marker is absent (and an EARLY in-window `last-prompt`
        // marker would name a stale leaf), so `truncated` forces the empty set == keep-all. An
        // empty set also covers pre-marker strata. SEARCH/index deliberately does NOT filter (a
        // reverted message stays findable) — see TranscriptStore::ActiveBranchUuids.
        const std::unordered_set<std::wstring> activeBranch = truncated ? std::unordered_set<std::wstring>{} : ActiveBranchUuids(wide);

        SummaryLineAccumulator lines{ truncated };
        std::unordered_set<std::wstring> seenUuids; // every message uuid processed so far — a later occurrence is a re-written copy (skipped)
        size_t start = 0;
        for (size_t i = 0; i <= wide.size(); ++i)
        {
            if (i < wide.size() && wide[i] != L'\n')
            {
                continue;
            }
            if (i == wide.size() && truncated)
            {
                break;
            }
            std::wstring_view line(wide.data() + start, i - start);
            start = i + 1;
            while (!line.empty() && line.back() == L'\r')
            {
                line.remove_suffix(1);
            }
            if (line.empty())
            {
                continue;
            }
            const auto parsed = json::Parse(line);
            if (!parsed || parsed->type != json::Value::Type::Obj)
            {
                continue;
            }
            const auto& obj = *parsed;

            // Agentmaster (revert-aware): the per-message "IsActiveLeaf" property — false when this line
            // sits on a branch a double-ESC rewind abandoned (its uuid isn't on the current leaf->root
            // chain). uuid-less state/marker lines (mode / permission-mode / last-prompt / snapshot) and
            // the keep-all case (empty set — a head read / no marker) are active. Decided BEFORE the
            // timestamp capture so a discarded turn never sets first/last activity.
            const std::wstring lineUuid = obj.StrAt(L"uuid");
            // Agentmaster (HOOKS.md "Compaction" — re-appended history): a uuid seen EARLIER in the file
            // is a re-written COPY (a legacy resume, Claude Code <= 2.1.147, re-appended whole histories;
            // a partial compaction can re-write a preserved message). Its content was already counted at
            // its first occurrence, so skip it — else, with the live branch now crossing compactions, the
            // copy would re-list every prompt and re-cut the Messages list at each copied boundary.
            const bool firstOccurrence = lineUuid.empty() || seenUuids.insert(lineUuid).second;
            const bool onActiveBranch = activeBranch.empty() || lineUuid.empty() || activeBranch.count(lineUuid) != 0;
            lines.FeedLine(obj, firstOccurrence, onActiveBranch);
        }

        out = lines.Finalize();
        out.found = true;
        // The previous segments: skipped on a truncated head read (a boundary may be cut off); see ApplyPreviousSegments.
        if (!truncated)
        {
            ApplyPreviousSegments(out, CollectConversationSegments(wide));
        }
        return out;
    }

    std::wstring FormatSessionDuration(std::wstring_view startIso, std::wstring_view endIso)
    {
        if (startIso.empty() || endIso.empty())
        {
            return {};
        }
        FILETIME a{}, b{};
        if (!SeParseIso(startIso, a) || !SeParseIso(endIso, b))
        {
            return {};
        }
        ULARGE_INTEGER ua{}, ub{};
        ua.LowPart = a.dwLowDateTime;
        ua.HighPart = a.dwHighDateTime;
        ub.LowPart = b.dwLowDateTime;
        ub.HighPart = b.dwHighDateTime;
        const long long diffSec = ub.QuadPart >= ua.QuadPart ? static_cast<long long>((ub.QuadPart - ua.QuadPart) / 10000000ULL) : 0;
        const long long h = diffSec / 3600, m = (diffSec % 3600) / 60, s = diffSec % 60;
        wchar_t dur[48];
        if (h > 0)
        {
            ::swprintf(dur, 48, L"%lldh %lldm", h, m);
        }
        else if (m > 0)
        {
            ::swprintf(dur, 48, L"%lldm %llds", m, s);
        }
        else
        {
            ::swprintf(dur, 48, L"%llds", s);
        }
        const auto hhmm = [](const FILETIME& utc) -> std::wstring {
            FILETIME lf{};
            SYSTEMTIME st{};
            if (::FileTimeToLocalFileTime(&utc, &lf) && ::FileTimeToSystemTime(&lf, &st))
            {
                wchar_t t[8];
                ::swprintf(t, 8, L"%02d:%02d", st.wHour, st.wMinute);
                return t;
            }
            return L"--:--";
        };
        return std::wstring{ dur } + L" (" + hhmm(a) + L" -> " + hhmm(b) + L")";
    }

    static std::wstring FindPlanFileInTranscriptImpl(std::wstring_view transcriptPath);
    // Agentmaster (extra-safe): the plan-file scan whole-reads + widens + per-line-parses the PARENT
    // transcript (which, being the pre-compact/plan conversation, is often the BIGGEST file in the
    // chain), always from a background thread/coroutine with no frame to catch a throw — the exact
    // uncontained-helper class behind the v0.6.x resume crash-loop (the tooltip lane's hardening
    // comment named this function). Contain + return empty ("no plan file"), the intended degradation.
    std::wstring FindPlanFileInTranscript(std::wstring_view transcriptPath)
    {
        try
        {
            return FindPlanFileInTranscriptImpl(transcriptPath);
        }
        catch (...)
        {
            OutputDebugStringW(L"[Agentmaster] FindPlanFileInTranscript: swallowed exception (no crash)\n");
            LogSwallowedException(L"FindPlanFileInTranscript"); // + hooks.log: OutputDebugString needs a live debugger
            return {};
        }
    }

    static std::wstring FindPlanFileInTranscriptImpl(std::wstring_view transcriptPath)
    {
        if (transcriptPath.empty())
        {
            return {};
        }
        // Scrub pasted-image base64 blobs BEFORE widening (analyze-footprint) — a Write tool_use's
        // file_path never lives inside an image payload.
        const std::string bytes = ScrubLargeBase64Payloads(ReadFileHead(std::wstring{ transcriptPath }, 0));
        if (bytes.empty())
        {
            return {};
        }
        const std::wstring wide = Utf8ToWide(bytes);
        std::wstring planFile;
        size_t start = 0;
        for (size_t i = 0; i <= wide.size(); ++i)
        {
            if (i < wide.size() && wide[i] != L'\n')
            {
                continue;
            }
            std::wstring_view line(wide.data() + start, i - start);
            start = i + 1;
            while (!line.empty() && line.back() == L'\r')
            {
                line.remove_suffix(1);
            }
            if (line.empty())
            {
                continue;
            }
            const auto parsed = json::Parse(line);
            if (!parsed || parsed->type != json::Value::Type::Obj || parsed->StrAt(L"type") != L"assistant")
            {
                continue;
            }
            const auto* msg = parsed->Find(L"message");
            if (!msg || msg->type != json::Value::Type::Obj)
            {
                continue;
            }
            const auto* c = msg->Find(L"content");
            if (!c || c->type != json::Value::Type::Arr)
            {
                continue;
            }
            for (const auto& blk : c->arr)
            {
                if (blk.type != json::Value::Type::Obj || blk.StrAt(L"type") != L"tool_use" || blk.StrAt(L"name") != L"Write")
                {
                    continue;
                }
                if (const auto* input = blk.Find(L"input"); input && input->type == json::Value::Type::Obj)
                {
                    const std::wstring fp = input->StrAt(L"file_path");
                    if (!fp.empty() && SeIsPlansPath(fp))
                    {
                        planFile = fp; // keep the LAST
                    }
                }
            }
        }
        return planFile;
    }

    // ===== Codex turn-state (Phase C2): rollout-tail -> Running / Waiting / Idle ===============

    CodexBoundary ClassifyCodexLine(std::wstring_view jsonLine)
    {
        CodexBoundary b;
        while (!jsonLine.empty() && (jsonLine.back() == L'\r' || jsonLine.back() == L'\n'))
        {
            jsonLine.remove_suffix(1);
        }
        if (jsonLine.empty())
        {
            return b;
        }
        const auto parsed = json::Parse(jsonLine);
        if (!parsed || parsed->type != json::Value::Type::Obj)
        {
            return b;
        }
        const auto& obj = *parsed;
        if (obj.StrAt(L"type") != L"event_msg") // only event_msg payloads carry the turn lifecycle
        {
            return b;
        }
        const auto* pl = obj.Find(L"payload");
        if (!pl || pl->type != json::Value::Type::Obj)
        {
            return b;
        }
        const std::wstring pt = pl->StrAt(L"type");
        if (pt == L"task_started")
        {
            b.isBoundary = true;
            b.state = CodexState::Running; // a turn opened -> the agent is working
        }
        else if (pt == L"task_complete")
        {
            b.isBoundary = true;
            b.state = CodexState::Waiting; // turn done -> waiting for the user
            b.lastAgentMessage = pl->StrAt(L"last_agent_message");
        }
        else if (pt == L"turn_aborted" || pt == L"thread_rolled_back")
        {
            b.isBoundary = true;
            b.state = CodexState::Waiting; // user-interrupted / rolled back -> the turn ended; waiting
        }
        return b;
    }

    CodexState ReadCodexStateDelta(std::wstring_view rolloutPath, int64_t& offsetInOut, CodexState prior, std::wstring* lastAgentMessageOut)
    {
        if (rolloutPath.empty())
        {
            return prior;
        }
        // The last bytes that always contain the most-recent boundary (task_complete ends every
        // at-rest session; turns are frequent enough that ~1 MiB covers several on the heaviest
        // sessions measured). First sight / fall-behind seeks here; a steady forward delta is tiny.
        constexpr int64_t kCodexTailWindowBytes = 1 << 20; // 1 MiB
        constexpr int64_t kCodexMaxCatchupBytes = 4 << 20; // a forward delta beyond this -> tail-seek instead

        const std::wstring path{ rolloutPath };
        const HANDLE h = ::CreateFileW(path.c_str(), GENERIC_READ,
                                       FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                       nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE)
        {
            return prior;
        }
        LARGE_INTEGER szli{};
        if (!::GetFileSizeEx(h, &szli) || szli.QuadPart <= 0)
        {
            ::CloseHandle(h);
            return prior;
        }
        const int64_t size = szli.QuadPart;

        int64_t start = offsetInOut;
        bool skipPartialLead = false;
        if (start <= 0 || start > size || (size - start) > kCodexMaxCatchupBytes)
        {
            start = (size > kCodexTailWindowBytes) ? (size - kCodexTailWindowBytes) : 0;
            skipPartialLead = (start > 0); // a tail seek lands mid-line — drop the partial leading line
        }
        if (start >= size) // nothing new since the last read
        {
            ::CloseHandle(h);
            return prior;
        }

        LARGE_INTEGER mv{};
        mv.QuadPart = start;
        if (!::SetFilePointerEx(h, mv, nullptr, FILE_BEGIN))
        {
            ::CloseHandle(h);
            return prior;
        }
        std::string buf(static_cast<size_t>(size - start), '\0');
        size_t got = 0;
        while (got < buf.size())
        {
            DWORD rd = 0;
            const DWORD chunk = static_cast<DWORD>(std::min<uint64_t>(buf.size() - got, 1u << 20));
            if (!::ReadFile(h, buf.data() + got, chunk, &rd, nullptr) || rd == 0)
            {
                break;
            }
            got += rd;
        }
        buf.resize(got);
        ::CloseHandle(h);

        const size_t lastNl = buf.rfind('\n');
        if (lastNl == std::string::npos)
        {
            return prior; // no complete line yet (a partial append, or a line longer than the window) — don't advance
        }
        size_t lineStart = 0;
        if (skipPartialLead)
        {
            const size_t firstNl = buf.find('\n');
            lineStart = (firstNl == std::string::npos) ? buf.size() : firstNl + 1;
        }

        CodexState result = prior;
        bool saw = false;
        std::wstring lastMsg;
        size_t ls = lineStart;
        for (size_t i = lineStart; i <= lastNl; ++i)
        {
            if (buf[i] != '\n')
            {
                continue;
            }
            if (i > ls)
            {
                const CodexBoundary b = ClassifyCodexLine(Utf8ToWide(buf.substr(ls, i - ls)));
                if (b.isBoundary)
                {
                    result = b.state;
                    saw = true;
                    if (!b.lastAgentMessage.empty())
                    {
                        lastMsg = b.lastAgentMessage;
                    }
                }
            }
            ls = i + 1;
        }
        offsetInOut = start + static_cast<int64_t>(lastNl) + 1; // byte cursor past the last consumed newline
        if (saw && lastAgentMessageOut && !lastMsg.empty())
        {
            *lastAgentMessageOut = lastMsg;
        }
        return saw ? result : prior;
    }
}
