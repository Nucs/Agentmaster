// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the summary panel's CONVERSATION LIST: every prompt of a session's whole conversation,
// built oldest first and numbered 1..N as ONE conversation, with a session separator after the last prompt
// of each earlier session the current one continues (a fork's parent, a plan-restart parent, a /clear
// predecessor, a /handover origin). The per-tab summary panel, the side panel's summary and the copied
// Summary all build their Messages section from these rows (AgentTabOverlay.Internal.h RenderSummaryBox).
// The rows stay in that time order; every summary DRAWS them newest first (kSummaryListOrder, the owner's
// pick of 2026-11-28 — the latest message on top, each message keeping its number), through the display-order
// rules below (SummaryDisplayIndex, SummaryMessageNumbering), which every renderer and line matcher shares.
//
// Deliberately LIGHT: plain C++, no WinRT, and only forward declarations of the engine types, because
// AgentTabOverlay.h (included by TerminalPage.cpp and five more TUs) keeps the rows of its current render
// as members and must not drag ProcessInspect.h / TranscriptTurns.h into all of them. The two builders
// are defined in TranscriptTurns.cpp — next to CollectConversationUpstream, whose result they consume —
// which the m5 harness compiles too, so the numbering and ownership rules are unit-tested
// (TestSummaryConversation). So is SummarySeparatorLabel, the text a separator's rule shows, and the two
// header-only display rules every display of the box shares (inline here because the agentmaster CLI links the
// engine's box renderer but not TranscriptTurns.cpp): SummaryCompactionLabel, a compaction line's text, and
// SummaryLineIsListHeader, which sections draw one line per item.

#pragma once

#include <functional>
#include <string>
#include <string_view> // SummaryCompactionLabel's label parsing
#include <vector>

namespace Agentmaster
{
    struct SessionSummary; // ProcessInspect.h — the analyzed current session
    struct ConversationUpstream; // TranscriptTurns.h — the earlier sessions of its chain

    // ONE row of the conversation list — a numbered PROMPT, a SESSION SEPARATOR (sessionId non-empty) placed
    // after the last prompt of an earlier session the current one continues, or a COMPACTION line
    // (compactions non-empty) where a /compact cut the conversation. RenderSummaryBox renders a prompt row as
    // one " N. " line (N = the prompt's place among the list's prompts, counting 1.. across every session — a
    // compaction line never interrupts the count), a separator as a lone `\x1E<full id>` line and a compaction
    // as a lone `\x1D<label>` line (SummaryCompactionLabel); the panel matches the prompt and separator lines
    // back to their rows, in the order they were drawn, and draws a compaction line from its own text. The
    // positions above ("after the last prompt") are the list's TIME order, the order the rows are kept in; the
    // summaries draw the rows newest first (kSummaryListOrder), so on screen a separator sits ABOVE that last
    // prompt and a compaction line above the part it summarized.
    struct SummaryConversationRow
    {
        // Prompt row: the prompt exactly as the summary lists it — unescaped and uncapped (the panel's
        // wrap/truncate rendering applies only to the line it draws); what the row's "Copy Prompt" copies.
        std::wstring text;
        // Prompt row: the prompt's index in the CURRENT session's analyzer list (SessionSummary::userMsgs,
        // the list the ▸ jump resolver and alt+up/down navigate), or -1 when it is not in that list (an
        // earlier session's prompt this session's transcript does not hold, or a part before the current
        // session's last /compact). A row with an index gets the ▸ jump button and the jump highlight.
        int headIndex{ -1 };
        // Separator row: the session whose conversation ends at this point — its FULL id (the panel shows
        // the first 8 characters; a click copies all of it). Empty on a prompt row: the discriminator.
        std::wstring sessionId;
        // Separator row: that session's title ("" when unknown) — for the separator's hover text.
        std::wstring sessionTitle;
        // Separator row: how the next session continued from it — "fork", "plan" (a plan-mode restart),
        // "clear" or "handover" ("" when unknown) — for the separator's hover text, and for its label
        // ("fork" leads the id on the rule — SummarySeparatorLabel).
        std::wstring continuedBy;
        // Compaction row (the summary's compaction lines, 2026-11-20): the label of every /compact that cut the
        // conversation at this point, oldest first — one, or several when no prompt came between them
        // ("compacted · auto · 923k→27k"; ConversationSegment::compactions). Non-empty only on a compaction row:
        // its discriminator (text and sessionId stay empty, headIndex stays -1). The line shows
        // SummaryCompactionLabel(compactions).
        std::vector<std::wstring> compactions;
    };

    // Agentmaster (the summary's message order, 2026-11-28 — the owner's request: "In the tooltip of a session we have
    // 1. 2. 3. ... messages. this order should be reversed"): which end of the conversation a summary's Messages list
    // starts with. Every message KEEPS ITS NUMBER either way — its place in the conversation, 1 = the first message
    // ever typed (the owner's pick over "renumber, newest = 1") — so "Copy prompt N", the ▸ jump, the separators and
    // every copy name one message by one number whichever way the list reads. The session separators and compaction
    // lines stay between the same two messages; read newest first, a separator has its successor's part ABOVE it and
    // the earlier session's own part BELOW it, and a compaction line has the part it summarized below it, so every
    // hover text that says where a part lies must ask the order (the panel's separator and compaction tips do).
    enum class SummaryMessageOrder : unsigned char
    {
        OldestFirst, // " 1. … 2. … N." from the top — the transcript's own (time) order
        NewestFirst, // " N. … 2. … 1." from the top — the latest message on top, the older ones below it
    };

    // The order EVERY summary list of a session's messages is drawn in (the owner's pick of 2026-11-28, "Everywhere"):
    // the per-tab summary panel and the side panel's Sum area (one AgentTabOverlay), the rich hover card (the tab's and
    // the Sum-off side-panel card's), Copy ▸ Summary (every copy menu's "Summary") and the Sessions page's detail box —
    // the latest message on top, so a reader sees it without scrolling and scrolls DOWN to older ones. The one switch:
    // each of those callers passes this, never a literal, so the surfaces can never read two ways. NOT the Agent
    // Manager's Summary tab: it reverses its own list and numbers it 1 = newest, as it did before this rule existed
    // (left as it was by the owner's same pick). OldestFirst remains every renderer's DEFAULT argument, so a caller
    // that passes nothing (that tab, the renderers' unit tests) keeps the transcript's order.
    inline constexpr SummaryMessageOrder kSummaryListOrder = SummaryMessageOrder::NewestFirst;

    // Which ITEM the `k`-th Messages line from the top shows, for a list of `count` items kept in time order (a
    // conversation's rows, SessionSummary::userMsgs, a Codex rollout's prompts): `k` itself for OldestFirst, the
    // mirror `count - 1 - k` for NewestFirst. Every summary renderer walks its list through it, and every reader that
    // matches the rendered lines back to their rows (the panel's _SetSummaryContent, the copy's separator rewrite)
    // walks its rows through it too — the one rule that keeps a line and its row together whichever way the list
    // reads. Pure; header-only (the agentmaster CLI links the engine's box renderer but not TranscriptTurns.cpp).
    //   k     — the line's position from the top of the list, 0-based; must be < count.
    //   count — how many items the list holds; must be > 0.
    //   order — the order the list is drawn in.
    // Returns the item's index in the time-ordered list (0-based). Never throws; a `k` >= `count` is the caller's bug
    // (OldestFirst then answers `k`, NewestFirst wraps around below zero), so every caller bounds `k` first.
    constexpr size_t SummaryDisplayIndex(size_t k, size_t count, SummaryMessageOrder order) noexcept
    {
        return order == SummaryMessageOrder::NewestFirst ? count - 1 - k : k;
    }

    // The numbers a Messages list shows, top to bottom: the TOP line's number and the step to the next line's. A
    // message's number is its place in the time-ordered list (1-based) in either order, so an OldestFirst list counts
    // 1, 2, 3 … down the page and a NewestFirst list counts promptCount, promptCount - 1 … 1 — the same numbers, read
    // the other way. Session separators and compaction lines take no number (the count runs straight past them).
    struct SummaryNumbering
    {
        int first{ 1 }; // the number of the top prompt line
        int step{ 1 }; // added after each prompt line: +1 (OldestFirst) or -1 (NewestFirst)
    };

    // The numbering of a Messages list of `promptCount` prompts drawn in `order` (see SummaryNumbering). Pure;
    // header-only, beside SummaryDisplayIndex, which picks the item each numbered line shows.
    //   promptCount — how many PROMPT lines the list has (SummaryConversationPromptCount for conversation rows, the
    //                 size of a plain prompt list); 0 yields a numbering no line ever uses.
    //   order       — the order the list is drawn in.
    // Returns { 1, +1 } for OldestFirst, { promptCount, -1 } for NewestFirst. Never throws.
    constexpr SummaryNumbering SummaryMessageNumbering(int promptCount, SummaryMessageOrder order) noexcept
    {
        return order == SummaryMessageOrder::NewestFirst ? SummaryNumbering{ promptCount, -1 } : SummaryNumbering{ 1, 1 };
    }

    // Which side of a mark in a Messages list (a session separator, a compaction line) the EARLIER part of the
    // conversation lies on, as the word a hover text says: "above" when the list reads oldest first, "below" when it
    // reads newest first. The panel's separator and compaction tips say where the part a mark closes lies through it
    // (and through SummaryLaterPartSide for the part that came after), so a list drawn in either order never points
    // a reader the wrong way. Pure; header-only.
    //   order — the order the list is drawn in (the panel passes kSummaryListOrder).
    // Returns a static, never-null string: L"above" or L"below". Never throws.
    constexpr const wchar_t* SummaryEarlierPartSide(SummaryMessageOrder order) noexcept
    {
        return order == SummaryMessageOrder::NewestFirst ? L"below" : L"above";
    }

    // The mirror of SummaryEarlierPartSide: the side of a mark the LATER part lies on — "below" when the list reads
    // oldest first, "above" when it reads newest first (a separator's successor session: "The session above is a fork
    // of it."). Pure; header-only.
    //   order — the order the list is drawn in.
    // Returns a static, never-null string: L"below" or L"above". Never throws.
    constexpr const wchar_t* SummaryLaterPartSide(SummaryMessageOrder order) noexcept
    {
        return order == SummaryMessageOrder::NewestFirst ? L"above" : L"below";
    }

    // How many PROMPT rows a conversation list holds — the rows a renderer numbers: neither a session separator
    // (sessionId non-empty) nor a compaction line (compactions non-empty), the renderers' own two discriminators. It is
    // the highest number the list shows, where a NewestFirst list starts counting down (SummaryMessageNumbering).
    // Pure; header-only.
    //   rows — a conversation list (BuildSummaryConversation, CodexSummaryConversation), in any order.
    // Returns the prompt count (0 for an empty list, or one of separators and compaction lines only). Never throws.
    inline int SummaryConversationPromptCount(const std::vector<SummaryConversationRow>& rows) noexcept
    {
        int prompts = 0;
        for (const auto& row : rows)
        {
            if (row.sessionId.empty() && row.compactions.empty())
            {
                ++prompts;
            }
        }
        return prompts;
    }

    // How many compactions' numbers a merged COMPACTION line lists one by one (SummaryCompactionLabel): up to this
    // many, all of them; past it the first and the last around "…" ("917k→23k, …, 930k→26k"). A long autonomous turn
    // can compact ten times with no prompt between (NumSharp's overnight run did), and ten number pairs would run the
    // line far past the summary panel's and the hover card's width — the merged line then still says how many (×10)
    // and the range they spanned. The copied Summary carries the same text.
    constexpr size_t kSummaryCompactionsListed = 3;

    // The text of a COMPACTION line: the one compaction's own label, or — several compactions with no prompt
    // between them — one merged label: "compacted · auto ×2 · 917k→23k, 920k→25k" when they share a trigger, else
    // "compacted ×2 · auto · 917k→23k, manual · 30k→5k"; past kSummaryCompactionsListed compactions only the first
    // and the last are spelled out ("compacted · auto ×10 · 917k→23k, …, 930k→26k"). Every display of the line uses
    // it (the summary panel's rule, the rich hover card's, the copied Summary's plain rule), so one compaction can
    // never read two ways. Pure; header-only so every renderer can call it (the engine's box renderer lives in a
    // unit the agentmaster CLI links, which does not link TranscriptTurns.cpp).
    //   labels — the row's compactions, each "compacted[ · <trigger>][ · <pre>→<post>]" (SeFormatCompactionLabel).
    // Returns the line's label; "" for no label. Throws std::bad_alloc only.
    inline std::wstring SummaryCompactionLabel(const std::vector<std::wstring>& labels)
    {
        if (labels.empty())
        {
            return {};
        }
        if (labels.size() == 1)
        {
            return labels.front();
        }
        constexpr std::wstring_view head = L"compacted";
        constexpr std::wstring_view dot = L" \x00B7 "; // " · " — the label's own field separator
        std::vector<std::wstring> triggers; // each label's trigger ("auto", "manual", "" when it carried none)
        std::vector<std::wstring> tokens; // each label's "<pre>→<post>" ("" when it carried none)
        std::vector<std::wstring> rests; // each label without its leading "compacted · " (the mixed-trigger form)
        for (const auto& l : labels)
        {
            std::wstring_view v{ l };
            if (v.substr(0, head.size()) == head)
            {
                v.remove_prefix(head.size());
                if (v.substr(0, dot.size()) == dot)
                {
                    v.remove_prefix(dot.size());
                }
            }
            rests.emplace_back(v);
            // The first field is the trigger only when it is not the token itself: a label whose metadata carried no
            // trigger reads "compacted · 917k→23k", and its numbers must not pose as a trigger ("→" is the token's).
            const std::wstring_view first = v.substr(0, v.find(dot));
            const bool firstIsToken = first.find(L'\x2192') != std::wstring_view::npos;
            triggers.emplace_back(firstIsToken ? std::wstring_view{} : first);
            if (firstIsToken)
            {
                tokens.emplace_back(first);
            }
            else
            {
                const size_t p = v.find(dot);
                tokens.emplace_back(p == std::wstring_view::npos ? std::wstring_view{} : v.substr(p + dot.size()));
            }
        }
        const std::wstring count = std::wstring{ L" \x00D7" } + std::to_wstring(labels.size()); // " ×2"
        // ", "-joined non-empty parts — all of them up to kSummaryCompactionsListed, else the first, "…" and the last.
        const auto join = [](const std::vector<std::wstring>& parts) {
            std::vector<std::wstring_view> shown;
            for (const auto& part : parts)
            {
                if (!part.empty())
                {
                    shown.emplace_back(part);
                }
            }
            if (shown.size() > kSummaryCompactionsListed)
            {
                shown = { shown.front(), std::wstring_view{ L"\x2026" }, shown.back() };
            }
            std::wstring out;
            for (const auto& part : shown)
            {
                if (!out.empty())
                {
                    out += L", ";
                }
                out += part;
            }
            return out;
        };
        bool sameTrigger = !triggers.front().empty();
        for (const auto& t : triggers)
        {
            sameTrigger = sameTrigger && t == triggers.front();
        }
        std::wstring out{ head };
        if (sameTrigger)
        {
            out += std::wstring{ dot } + triggers.front() + count;
            if (const std::wstring t = join(tokens); !t.empty())
            {
                out += std::wstring{ dot } + t;
            }
            return out;
        }
        out += count;
        if (const std::wstring r = join(rests); !r.empty())
        {
            out += std::wstring{ dot } + r;
        }
        return out;
    }

    // Is this summary-box line a bare "<Label>:" LIST HEADER — the line every "* item" list section of the box opens
    // with ("Skills Loaded:", "Files Created:", "Files Edited:", "Files Read:", and any list section added later)?
    // ASCII letters and spaces, then ONE trailing ':' and nothing after it. Deliberately not one: a numbered prompt that
    // ends in ':' (" 1. do this:" — a leading space and digits, so a wrapped prompt whose continuation lines are
    // Markdown "* " bullets keeps wrapping), "Recap: <text>" / "Tasks:  3 done …" / "Parent: <id>" (text after the
    // colon), and a session separator or compaction line (it opens with its control-character mark, not a letter).
    // The section a list header opens draws its "* " items ONE LINE EACH, cut at the edge, instead of wrapping a long
    // path over several lines. The one rule both displays of the box use — the summary panel
    // (AgentTabOverlay::_SetSummaryContent) and the rich hover card (TtBuildSummaryBody) — so a section can never be a
    // list on one and wrap on the other. Pure; header-only (unit-tested by TestSummaryConversation).
    //   line — one line of the box, without its '\n'.
    // Returns true for a list header. Never throws.
    inline bool SummaryLineIsListHeader(std::wstring_view line) noexcept
    {
        if (line.size() < 2 || line.back() != L':')
        {
            return false;
        }
        const wchar_t first = line.front();
        if (!((first >= L'A' && first <= L'Z') || (first >= L'a' && first <= L'z')))
        {
            return false;
        }
        for (size_t k = 0; k + 1 < line.size(); ++k)
        {
            const wchar_t c = line[k];
            if (!((c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') || c == L' '))
            {
                return false;
            }
        }
        return true;
    }

    // Builds the conversation list of a Claude session: the earlier sessions it continues (`up`, oldest
    // first, a separator closing each), then its own parts before its last /compact, then its current part.
    // Each prompt is listed ONCE, under the session that typed it first: one a FORK copied from its parent
    // (the same transcript-line uuid, ConversationUpstream::uuids) is listed under the parent and dropped
    // from this session's own parts — yet it keeps its ▸ jump index when `a.userMsgs` holds it (the fork's
    // terminal renders it too, so the jump still lands).
    //   a           — the current session's analysis: previousSegments = its own pre-/compact parts;
    //                 userMsgs (+ userMsgUuids, in lockstep) = the part after its last compaction.
    //   up          — the earlier sessions (TranscriptTurns.h CollectConversationUpstream).
    //   showHistory — the ⏮ toggle (AppSettings::summaryPanelShowHistory). OFF lists `a.userMsgs` alone —
    //                 the classic view (a fork's copies of its parent's prompts included), exactly what the
    //                 panel listed before the chain existed — with each row's headIndex == its position.
    //   titleOf     — the title to show for an earlier session ("" = unknown: the transcript's own title,
    //                 ConversationSegment::sessionTitle, is used instead); may be empty.
    // Returns the rows, in display order. A session of `up` whose segments are all empty still gets its
    // separator (it IS a link of the chain). Throws std::bad_alloc only (titleOf's own throws pass through).
    // COMPACTION rows (2026-11-20): with showHistory ON, a compaction row follows every segment a /compact ended
    // (ConversationSegment::compactions — one row per point, several compactions with no prompt between them in one
    // row), after that segment's prompts and before its session's separator. A compaction this session's transcript
    // only COPIED (a fork's copy of its parent's boundary, by uuid in ConversationUpstream::uuids) is drawn in the
    // parent's part alone. The current part ends at no compaction (nothing has ended it yet), and OFF lists none.
    std::vector<SummaryConversationRow> BuildSummaryConversation(const SessionSummary& a,
                                                                 const ConversationUpstream& up,
                                                                 bool showHistory,
                                                                 const std::function<std::wstring(const std::wstring&)>& titleOf);

    // The conversation rows of a Codex session — its rollout's human prompts, in order. No jump index
    // (Codex prompts have no ▸ jump) and no history (a rollout has no chain the summary follows); the rows
    // exist so "Copy Prompt" works on each numbered line exactly as on a Claude session's.
    //   prompts — the rollout's prompts (CodexRolloutInfo::userPrompts), the list RenderCodexSummary numbers.
    // Returns one prompt row per prompt. Throws std::bad_alloc only.
    std::vector<SummaryConversationRow> CodexSummaryConversation(const std::vector<std::wstring>& prompts);

    // The text a SESSION SEPARATOR's rule shows: the session's id, led by the word "fork" when the session
    // that continued it is a FORK of it ("fork 358db618" — the user's request of 2026-10-12: a fork's
    // separator read like any other, so nothing on the rule said that the conversation past it is a fork of
    // this one). The label names the link, not a direction, so it reads the same in either display order
    // (kSummaryListOrder: newest first, the fork's part above the rule and the parent's below). A
    // plan-mode restart, a /clear, a /handover and an unknown link keep the bare id; the separator's hover
    // text names every kind of link, and where each part lies. The ONE rule behind both renderings of a separator — the panel's
    // clickable rule (AgentTabOverlay::_MakeSessionSeparator, 8 characters) and the copied Summary's
    // plain-text rule (CopySummaryAsync, the whole id) — so the two can never name a link differently.
    // The word is display only: a click on the rule still copies the bare id.
    //   row     — a separator row (sessionId non-empty); a prompt row has no label.
    //   idChars — how many leading characters of the id to show: 8 on the panel's rule; 0 shows the whole
    //             id (the copy, where `claude --resume <id>` needs all of it). An id shorter than idChars
    //             shows whole.
    // Returns the label, or "" for a prompt row. Throws std::bad_alloc only.
    std::wstring SummarySeparatorLabel(const SummaryConversationRow& row, size_t idChars);
}
