// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the side panel's "Sess" toggle (SIDE_PANEL.md §2r): the CLOSED sessions listed below the open cards, as
// plain data and pure rules.
//
// The user's request of 2026-11-23: "To the right to Sum, add Sess for Session. This will enable mode that also shows
// searches tabs that are closed in this panel and so any filter i apply also applies on historical. and the side menu cards
// list will be virtualized and as I scroll we scroll ahead of time (asyncly) and insert a range. The idea is make the
// sidemenu become the sessions page just by searching." Their picks the same day (design-ask with mockups):
//   - PLACEMENT: "Below, closed only" — the open cards stay first, exactly as without Sess; below a divider only the sessions
//     that have NO open tab anywhere (a session open in another window shows in neither part while the scope is LOCAL);
//   - SEARCH: the typed text matches "Names, folders, branches, ids" (the open cards' own rule) — and "When Sess is hovered,
//     show a modal": resting on Sess opens a panel with the history's COUNT on top and the Sessions page's optional SCOPES
//     under it (the user's pick "Count, then scopes"): touched files and folders, your prompts, Claude's replies and tool
//     output, fuzzy;
//   - SCROLLING: "Grows as you scroll" — a first range loads at once, the next range is appended when the viewport comes
//     within one screen of the end, and the scrollbar grows with it;
//   - LOOK: "Dimmed" — a closed card is the session card at reduced opacity, its label "closed".
//
// THREE VIEWS (SIDE_PANEL.md §2w; the user's request of 2026-12-25, "I want an icon for a new tristate where it shows only
// closed"): each click on the button steps on — the open sessions, the open and closed ones, only the closed ones
// (SidePanelClosedView). In the third the list is the divider and the closed cards; every count is of closed sessions.
//
// THE RULES this header owns (the app's TerminalPage.AgentSidePanel.cpp applies them; tests_sidepanel.cpp pins them):
//   - the VIEWS: which sessions each holds, the step from one to the next, and how a window's record and the defaults set the
//     first one;
//   - the SCOPES as a bit mask with stable tokens (the window record and settings.json store the tokens, never the bits);
//   - the TEXT rule for a closed session: every term must hit the title, the folder (slash-insensitive), the branch or the
//     id — a whole GUID term is an identity claim on the id or the fork parent — exactly the open cards' rule
//     (SidePanelSessionMatches), with the touched paths as one more haystack while that scope is on;
//   - the FACTS a closed session gives the funnel's matcher (SidePanelFilterFacts with `closed` set: of By State's values it
//     is in Closed alone — SIDE_PANEL.md §2l "Closed tabs" —, it is never unread or pinned), and the filter record a query
//     is built for: what applies WITHOUT By State, whose one verdict for every closed session the list asks itself
//     (SidePanelHistoryQueryFilters, SidePanelFilters.h's SidePanelStatesKeepClosed);
//   - the ORDER: the card order of the ⋯ menu (AppSettings::boardSort), with the rows found only in a conversation
//     (tier 1) after every row found by its names or paths (tier 0) — the Sessions page's "name > path > content";
//   - the RANGES: how many result rows the list holds, and when the next range is due;
//   - the DIVIDER's geometry: the first closed card carries a header band ("CLOSED · 1,284") that makes it taller than the
//     stride, and the virtual list's spacers and viewport math account for it, so the content never shifts when that card
//     enters or leaves the realized range.
//
// Plain C++ (no WinRT, no Win32 beyond what SessionModels.h / Persistence.h bring), header-only: the m5 harness tests it
// without the app.

#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cwctype>
#include <string>
#include <string_view>
#include <vector>

#include "SessionModels.h" // ExplorerSort — the card order the history follows
#include "SessionSearch.h" // SearchTerm / FoldLower / MatchesQueryText / MatchesPathQuery — the Sessions grammar
#include "SidePanelFilters.h" // SidePanelFilterFacts — what a closed session gives the funnel's matcher
#include "VirtualListWindow.h" // RowRange / SpacerHeights / SpacersFor — the divider's geometry over the uniform rows

namespace Agentmaster
{
    // ===== The three views the Closed button steps through (SIDE_PANEL.md §2w) =============================================

    // Which sessions the card list holds. Stored as TWO booleans, never as this value: sidePanelHistory ("closed sessions are
    // listed", the key from before the third view) and sidePanelHistoryOnly ("and nothing else"). A build from before the
    // third view reads the first key alone, so it opens "only closed" as "open and closed" — more cards, never none.
    enum class SidePanelClosedView : uint8_t
    {
        OpenOnly = 0, // the open sessions alone: the ✕ on the button's picture is grey, the button is not lit
        OpenAndClosed, // the open ones, then the closed ones below the divider: the ✕ is half red, the button lit
        ClosedOnly, // the closed ones alone: the ✕ is red, the button lit
    };

    // The view two stored booleans stand for.
    //   history     - closed sessions are listed.
    //   historyOnly - ...and the open ones are not. Read only with `history` on: a leftover "only" beside "off" (an older build
    //                 switched the list off and kept the key it does not know) must not turn an empty list on.
    //   returns     - the view.
    //   throws      - nothing.
    [[nodiscard]] constexpr SidePanelClosedView SidePanelClosedViewOf(bool history, bool historyOnly) noexcept
    {
        return !history ? SidePanelClosedView::OpenOnly : (historyOnly ? SidePanelClosedView::ClosedOnly : SidePanelClosedView::OpenAndClosed);
    }

    // The view the button's next click brings: open → open and closed → only closed → open (the user's order).
    //   view    - the view now.
    //   returns - the next one.
    //   throws  - nothing.
    [[nodiscard]] constexpr SidePanelClosedView SidePanelNextClosedView(SidePanelClosedView view) noexcept
    {
        switch (view)
        {
        case SidePanelClosedView::OpenOnly:
            return SidePanelClosedView::OpenAndClosed;
        case SidePanelClosedView::OpenAndClosed:
            return SidePanelClosedView::ClosedOnly;
        case SidePanelClosedView::ClosedOnly:
        default:
            return SidePanelClosedView::OpenOnly;
        }
    }

    // Does the view list closed sessions? What decides whether the closed list's query runs at all.
    //   view    - the view.
    //   returns - true for all but OpenOnly.
    //   throws  - nothing.
    [[nodiscard]] constexpr bool SidePanelViewListsClosed(SidePanelClosedView view) noexcept
    {
        return view != SidePanelClosedView::OpenOnly;
    }

    // Does the view list OPEN sessions? What the list update, the stats line and the funnel's counts ask before they judge an
    // open session, so all three speak of the same cards.
    //   view    - the view.
    //   returns - true for all but ClosedOnly.
    //   throws  - nothing.
    [[nodiscard]] constexpr bool SidePanelViewListsOpen(SidePanelClosedView view) noexcept
    {
        return view != SidePanelClosedView::ClosedOnly;
    }

    // The view a window opens in: its own last one, or — for a window that never touched the button — the last one picked in any
    // window. The two keys are taken from ONE place: a record that says "closed listed" without the second key (one written
    // before the third view) means "open and closed", and never borrows an "only" from the defaults.
    //   recordHistory  - WindowRecord::sidePanelHistory: 1 listed, 0 not, -1 this window never chose.
    //   recordOnly     - WindowRecord::sidePanelHistoryOnly: 1 only closed, 0 not, -1 absent.
    //   defaultHistory - AppSettings::sidePanelHistory.
    //   defaultOnly    - AppSettings::sidePanelHistoryOnly.
    //   returns        - the view.
    //   throws         - nothing.
    [[nodiscard]] constexpr SidePanelClosedView SidePanelClosedViewSeed(int recordHistory, int recordOnly, bool defaultHistory, bool defaultOnly) noexcept
    {
        return recordHistory >= 0 ? SidePanelClosedViewOf(recordHistory != 0, recordOnly == 1) : SidePanelClosedViewOf(defaultHistory, defaultOnly);
    }

    // The view in one word, the button's UI Automation item status (its accent and its ✕'s colors are pixels only). "on" keeps
    // the word the button had with two states, so a script that reads it still finds open and closed sessions there.
    //   view    - the view.
    //   returns - "off", "on" or "only" (a literal).
    //   throws  - nothing.
    [[nodiscard]] constexpr const wchar_t* SidePanelClosedViewStatus(SidePanelClosedView view) noexcept
    {
        switch (view)
        {
        case SidePanelClosedView::OpenAndClosed:
            return L"on";
        case SidePanelClosedView::ClosedOnly:
            return L"only";
        case SidePanelClosedView::OpenOnly:
        default:
            return L"off";
        }
    }

    // What the view lists, in the words of the log line a step writes.
    //   view    - the view.
    //   returns - "Open sessions", "Open and closed sessions" or "Only closed sessions" (a literal).
    //   throws  - nothing.
    [[nodiscard]] constexpr const wchar_t* SidePanelClosedViewWords(SidePanelClosedView view) noexcept
    {
        switch (view)
        {
        case SidePanelClosedView::OpenAndClosed:
            return L"Open and closed sessions";
        case SidePanelClosedView::ClosedOnly:
            return L"Only closed sessions";
        case SidePanelClosedView::OpenOnly:
        default:
            return L"Open sessions";
        }
    }

    // The first line of the button's hover panel: what the list holds now, and what the next click brings. The button itself
    // tells its three views apart by color alone, so this is where they are said in words.
    //   view    - the view now.
    //   returns - the line (a literal).
    //   throws  - nothing.
    [[nodiscard]] constexpr const wchar_t* SidePanelClosedViewPanelLine(SidePanelClosedView view) noexcept
    {
        switch (view)
        {
        case SidePanelClosedView::OpenAndClosed:
            return L"Open and closed sessions. A click leaves only the closed ones.";
        case SidePanelClosedView::ClosedOnly:
            return L"Only closed sessions. A click brings the open ones back.";
        case SidePanelClosedView::OpenOnly:
        default:
            return L"Open sessions. A click adds the closed ones.";
        }
    }

    // ===== The scopes (the Sess hover panel's "THE TEXT ALSO MATCHES") ===================================================

    // One scope bit. The default (0) is the open cards' rule alone: names, folders, branches, ids.
    inline constexpr uint32_t kSidePanelHistoryScopePaths = 1u << 0; // the files and folders the session's tools touched (instant: the index holds them)
    inline constexpr uint32_t kSidePanelHistoryScopePrompts = 1u << 1; // the user's own prompts in the conversation (a background search)
    inline constexpr uint32_t kSidePanelHistoryScopeReplies = 1u << 2; // Claude's replies and the tools' input and output (a background search, the slowest)
    inline constexpr uint32_t kSidePanelHistoryScopeFuzzy = 1u << 3; // every plain term matches its letters in order, gaps allowed
    // Every scope bit at once: a stored mask is cut to it on load, so a bit no scope owns can never change a search.
    inline constexpr uint32_t kSidePanelHistoryAllScopes = 0xFu;

    // One row of the hover panel's scope list: the bit, the words, the dim hint after them, the stored token and the
    // AutomationId's key. The order is the panel's.
    struct SidePanelHistoryScopeChoice
    {
        uint32_t bit; // its bit in the scope mask
        const wchar_t* label; // the row's words (with the Sessions page's glyph for the scope)
        const wchar_t* hint; // the dim words at the row's right end: what the scope costs
        const wchar_t* token; // the stored token (settings.json, the window record) — never the words: a renamed label keeps a saved pick
        const wchar_t* tip; // the row's tooltip: what the scope adds, in a sentence or two
    };
    inline constexpr SidePanelHistoryScopeChoice kSidePanelHistoryScopeChoices[] = {
        { kSidePanelHistoryScopePaths,
          L"\U0001F4C1\U0001F4C4 Files and folders it touched",
          L"instant",
          L"paths",
          L"The typed words also match every file and folder the session's tools read or wrote (the Sessions page's \U0001F4C1 and \U0001F4C4 scopes). Instant: the session index holds the paths." },
        { kSidePanelHistoryScopePrompts,
          L"\U0001F464 Your prompts",
          L"background",
          L"prompts",
          L"The typed words also match what you typed in each conversation (the Sessions page's \U0001F464 scope). Searched in the background; the sessions it finds are added below the others as they are found." },
        { kSidePanelHistoryScopeReplies,
          L"\U0001F916 Claude's replies and tool output",
          L"background, slow",
          L"replies",
          L"The typed words also match Claude's replies and the tools' input and output (the Sessions page's \U0001F916 scope). The heaviest scope: almost any word appears somewhere, and every transcript is read." },
        { kSidePanelHistoryScopeFuzzy,
          L"(F) Fuzzy",
          L"letters in order",
          L"fuzzy",
          L"A plain word matches its letters in order with gaps allowed (\"spnl\" finds \"side panel\"). A \"quoted phrase\" and a session id stay exact." },
    };

    // The stored form of a scope mask: the tokens of its bits, space-separated, in the panel's order ("" = no scope).
    //   mask    - the scope mask; bits outside kSidePanelHistoryAllScopes are ignored.
    //   returns - e.g. "paths prompts".
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline std::wstring SidePanelHistoryScopeTokens(uint32_t mask)
    {
        std::wstring out;
        for (const auto& choice : kSidePanelHistoryScopeChoices)
        {
            if ((mask & choice.bit) != 0)
            {
                if (!out.empty())
                {
                    out += L' ';
                }
                out += choice.token;
            }
        }
        return out;
    }

    // Read a stored scope list back. Tokens are separated by spaces, commas or semicolons and compared without case; an
    // unknown token (a newer build's scope, a hand edit) is skipped, so a damaged value can only widen the search less.
    //   text    - the stored value.
    //   returns - the scope mask (0 for an empty or unreadable value).
    //   throws  - nothing.
    [[nodiscard]] inline uint32_t ParseSidePanelHistoryScopeTokens(std::wstring_view text) noexcept
    {
        uint32_t mask = 0;
        size_t i = 0;
        while (i < text.size())
        {
            while (i < text.size() && (text[i] == L' ' || text[i] == L',' || text[i] == L';' || text[i] == L'\t'))
            {
                ++i;
            }
            const size_t start = i;
            while (i < text.size() && text[i] != L' ' && text[i] != L',' && text[i] != L';' && text[i] != L'\t')
            {
                ++i;
            }
            const std::wstring_view token = text.substr(start, i - start);
            if (token.empty())
            {
                continue;
            }
            for (const auto& choice : kSidePanelHistoryScopeChoices)
            {
                const std::wstring_view known{ choice.token };
                if (known.size() == token.size() &&
                    std::equal(known.begin(), known.end(), token.begin(), [](wchar_t a, wchar_t b) { return std::towlower(a) == std::towlower(b); }))
                {
                    mask |= choice.bit;
                    break;
                }
            }
        }
        return mask & kSidePanelHistoryAllScopes;
    }

    // Does the mask ask for a CONTENT search (a background read of the transcripts)?
    //   mask    - the scope mask.
    //   returns - true when Your prompts or Claude's replies is on.
    //   throws  - nothing.
    [[nodiscard]] constexpr bool SidePanelHistoryWantsContent(uint32_t mask) noexcept
    {
        return (mask & (kSidePanelHistoryScopePrompts | kSidePanelHistoryScopeReplies)) != 0;
    }

    // ===== One closed session, as the list judges it =====================================================================

    // The facts of ONE closed session the list may show: what the text rule, the funnel's facets and the order read, and
    // what its card shows. Built by the app's history query from the session index (every Claude Code transcript on disk) and
    // the registry's archived record of the session, when it has one (the managed title, color, draft).
    struct SidePanelHistoryRow
    {
        std::wstring id; // the session id
        std::wstring title; // the title the card shows (the registry's managed title, else the index's stored / transcript title)
        std::wstring dir; // the launch folder: where a resume or a fork launches ("" = not known)
        std::wstring shownDir; // the folder the card names and the text matches (the effective working folder; the launch folder when nothing else is known)
        std::wstring inferredDir; // where the session's tool calls concentrate (the registry's inference; "" = unknown) — read by By Folder only
        std::wstring branch; // its git branch ("" = unknown)
        std::wstring forkParentId; // the session it was forked from ("" = none) — a GUID term's identity, and the fork family's link
        int64_t createdMs{ 0 }; // when the conversation was created (Unix ms; 0 = unknown) — NEWEST / OLDEST
        int64_t lastActivityMs{ 0 }; // its last activity (Unix ms; 0 = unknown) — MOST ACTIVE, Active within, the card's "active … ago"
        int64_t turnMs{ 0 }; // the newest turn boundary (MostRecentSortKeyMs for a record the registry knows; the last activity otherwise) — MOST RECENT
        bool known{ false }; // the registry has a record (it was a tab once): a click can show its summary; false = a click opens its transcript
        bool hasMessages{ false }; // it was prompted at least once (a fork can then derive its name from the title)
        bool draft{ false }; // its last tab left an unsent draft (the registry's record keeps it)
        bool favorite{ false }; // it carries the ★
        bool hasNote{ false }; // it has a session note (the band's note glyph)
        std::vector<std::wstring> tags; // its bookmark tags, in the order they were added
        // Its Prompt Queue (SIDE_PANEL.md §2l "By Queue"): a closed session keeps what waited in it, on hold until its tab is back.
        // From the registry's record; a session that was never a tab here has none, which is the default (nothing waits, no status).
        SidePanelQueueFacts queue;
        uint8_t tier{ 0 }; // 0 = listed by its names or paths (or no text), 1 = found only in its conversation (the content scopes)
    };

    // The folded haystacks of one row's text rule: computed once per row per query, every term reads them.
    struct SidePanelHistoryTextFields
    {
        std::wstring title; // FoldLower(title)
        std::wstring dir; // FoldLower(shownDir)
        std::wstring branch; // FoldLower(branch)
        std::wstring id; // FoldLower(id)
        std::wstring fork; // FoldLower(forkParentId)
    };

    // Fold a row's text fields once.
    //   row     - the closed session.
    //   returns - its folded haystacks.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline SidePanelHistoryTextFields SidePanelHistoryFoldFields(const SidePanelHistoryRow& row)
    {
        return SidePanelHistoryTextFields{ FoldLower(row.title), FoldLower(row.shownDir), FoldLower(row.branch), FoldLower(row.id), FoldLower(row.forkParentId) };
    }

    // Does ONE term hit a row's names? The open cards' rule (SidePanelSessionMatches) term by term: a whole GUID term is an
    // identity claim that must EQUAL the id or the fork parent (never a substring); any other term matches the title, the
    // folder (slash-insensitive), the branch or the id.
    // ⚠ The twin of TerminalPage.AgentSidePanel.cpp's SidePanelSessionMatches: a change to one rule changes the other.
    //   fields  - the row's folded haystacks.
    //   term    - one parsed term (ParseSessionQuery).
    //   fuzzy   - the Fuzzy scope: a plain term matches its letters in order (TermIsFuzzy keeps a quoted or GUID term exact).
    //   returns - true when the term lands on one of the names.
    //   throws  - nothing in practice (the matchers read their inputs; only an allocation inside them could throw).
    [[nodiscard]] inline bool SidePanelHistoryTermHitsNames(const SidePanelHistoryTextFields& fields, const SearchTerm& term, bool fuzzy)
    {
        if (term.isGuid)
        {
            return fields.id == term.textLower || (!fields.fork.empty() && fields.fork == term.textLower);
        }
        const bool fz = TermIsFuzzy(term, fuzzy);
        return MatchesQueryText(fields.title, term.textLower, fz) ||
               MatchesPathQuery(fields.dir, term.textLower, fz) ||
               MatchesQueryText(fields.branch, term.textLower, fz) ||
               MatchesQueryText(fields.id, term.textLower, fz);
    }

    // Does ONE term hit a path the session's tools touched? The Sessions page's 📁 / 📄 rules for one path: its folder part
    // matches slash-insensitively (📁), its leaf matches as text (📄; a leaf never holds a separator).
    //   foldedPath - FoldLower of one entry of the index's pathsAccessed.
    //   term       - one parsed, non-GUID term (a GUID term is an identity claim: the caller never asks the paths about it).
    //   fuzzy      - the Fuzzy scope.
    //   returns    - true when the term lands on the path's folder or its leaf.
    //   throws     - nothing in practice (see SidePanelHistoryTermHitsNames).
    [[nodiscard]] inline bool SidePanelHistoryTermHitsPath(std::wstring_view foldedPath, const SearchTerm& term, bool fuzzy)
    {
        const bool fz = TermIsFuzzy(term, fuzzy);
        const size_t cut = foldedPath.find_last_of(L"\\/");
        const std::wstring_view dirPart = cut == std::wstring_view::npos ? std::wstring_view{} : foldedPath.substr(0, cut);
        const std::wstring_view leafPart = cut == std::wstring_view::npos ? foldedPath : foldedPath.substr(cut + 1);
        return (!dirPart.empty() && MatchesPathQuery(dirPart, term.textLower, fz)) || (!leafPart.empty() && MatchesQueryText(leafPart, term.textLower, fz));
    }

    // ===== What a closed session gives the funnel's matcher ================================================================

    // The facets' facts of a closed session (SidePanelFilters.h's SidePanelFilterMatcher judges them like an open card's).
    // A closed session has no live state: `closed` puts it in By State's Closed and in none of the session states, so ✓ Closed
    // keeps it, ⊘ Closed hides it, and a pick of session states alone hides it too. It is never unread (the census counts open
    // tabs) and never pinned (a pin orders the open cards; a closed session keeps its stamp for when it is resumed, but no
    // pin applies below the divider), so those two flags hide it. Its draft, ★, tags, last activity, branch, folders and Prompt
    // Queue are judged as an open card's are.
    //   row             - the closed session. `tags` points into it: the facts are valid only while the row lives.
    //   folderKeys      - fill the folder keys (By Folder or its ⊘ has a pick): a NormDirKey per folder costs a little, so
    //                     only then.
    //   inForkFamily    - the caller's verdict for the Fork family facet (it gathers the links and looks the id up).
    //   inNotForkFamily - the same for the ⊘ Fork family facet (SIDE_PANEL.md §2l "NOT: leave out"): the id is in one of the
    //                     ⊘ families. false (the default) wherever no ⊘ family is picked.
    //   returns         - the facts.
    //   throws          - std::bad_alloc (the folder keys).
    [[nodiscard]] inline SidePanelFilterFacts SidePanelHistoryFactsOf(const SidePanelHistoryRow& row, bool folderKeys, bool inForkFamily, bool inNotForkFamily = false)
    {
        SidePanelFilterFacts f;
        if (folderKeys)
        {
            f.launchKey = row.dir.empty() ? std::wstring{} : NormDirKey(row.dir);
            f.inferredKey = row.inferredDir.empty() ? std::wstring{} : NormDirKey(row.inferredDir);
        }
        f.closed = true; // By State's Closed (SidePanelStateBitOf reads this, never the state below)
        f.state = SessionState::Idle; // unread by the State facet once `closed` is set; Idle keeps a reader that forgets the flag on the quiet side
        f.tags = &row.tags;
        f.draft = row.draft;
        f.unread = false;
        f.pinned = false;
        f.favorite = row.favorite;
        f.lastActivityMs = row.lastActivityMs;
        f.branch = row.branch;
        f.inForkFamily = inForkFamily;
        f.inNotForkFamily = inNotForkFamily;
        f.queue = row.queue;
        return f;
    }

    // The filter record ONE HISTORY QUERY is built for: what applies of the window's record, WITHOUT By State and its ⊘. Those
    // two give every closed session the same verdict (it is in Closed and in no other state), so they decide between all of the
    // query's rows and none of them — and the list decides that itself, the moment a state is clicked
    // (SidePanelStatesKeepClosed), instead of waiting for a worker that can take seconds on a busy PC. It also keeps the query
    // key still under a state click, so the rows already loaded by scrolling are there again when Closed comes back, and
    // lets the stats line's closed circle say how many a click would bring back (its count is the query's own row count).
    // ⚠ So a query's result is NOT "the closed sessions listed": whoever shows it asks SidePanelStatesKeepClosed as well.
    //   filters - the window's record as it is.
    //   returns - the applied picks (no pause, no switched-off chip) with no state pick, ✓ or ⊘.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline SidePanelFilters SidePanelHistoryQueryFilters(const SidePanelFilters& filters)
    {
        SidePanelFilters out = SidePanelFiltersInEffect(filters);
        out.states = 0;
        out.notStates = 0;
        return out;
    }

    // Does a change of the window's filter record leave the closed list's last answer WRONG, so that its query must run again?
    // Not when By State alone moved: the query is built without it (above), so it would walk the whole session index on its
    // worker to find the very same rows, and the list would be merged a second time for nothing. All the rest of what it was
    // asked with counts: the other picks as they apply, and the typed text, which a pause covers — so a state picked in a
    // PAUSED row, which resumes that row, asks again.
    //   before     - the record as it was.
    //   after      - the record as it will be (the one writer's, settled and normalized).
    //   textActive - the filter box holds a query. ⚠ The same for both records: a change of the text itself, or of its chip,
    //                is no part of the record, so the caller watches for it itself (_SidePanelSetFilters compares the text its
    //                last answer was found for).
    //   textOff    - the text's own chip is switched off.
    //   returns    - true when the query must run again.
    //   throws     - std::bad_alloc.
    [[nodiscard]] inline bool SidePanelHistoryAnswerMoved(const SidePanelFilters& before, const SidePanelFilters& after, bool textActive, bool textOff)
    {
        return SidePanelTextInEffect(before, textActive, textOff) != SidePanelTextInEffect(after, textActive, textOff) ||
               !(SidePanelHistoryQueryFilters(before) == SidePanelHistoryQueryFilters(after));
    }

    // ===== The order ========================================================================================================

    // Case-insensitive less over two titles (ordinal, the fold the matchers use), the A–Z order and every mode's tie-break.
    //   a, b    - the two titles.
    //   returns - true when `a` sorts first.
    //   throws  - nothing.
    [[nodiscard]] inline bool SidePanelHistoryTitleLess(std::wstring_view a, std::wstring_view b) noexcept
    {
        const size_t n = (std::min)(a.size(), b.size());
        for (size_t i = 0; i < n; ++i)
        {
            const wchar_t x = static_cast<wchar_t>(std::towlower(a[i]));
            const wchar_t y = static_cast<wchar_t>(std::towlower(b[i]));
            if (x != y)
            {
                return x < y;
            }
        }
        return a.size() < b.size();
    }

    // The list's order for two closed sessions — the ⋯ ▸ Card order applied to history, behind the tiers:
    //   - tier 0 (names or paths matched, or no text) before tier 1 (found only in the conversation): a session the content
    //     search finds is added BELOW the ones listed already (the hover panel's promise, and the Sessions page's tiers);
    //   - NEWEST / OLDEST: the creation time (an unknown one sorts last in both);
    //   - MOST ACTIVE / BY PID: the last activity, newest first (a closed session runs nothing and has no pid);
    //   - MOST RECENT: the newest turn boundary (turnMs), newest first;
    //   - A–Z: the title;
    //   - then the title, then the id, so the order is total and never shuffles between two queries.
    //   mode    - AppSettings::boardSort.
    //   a, b    - the two rows.
    //   returns - true when `a` comes first. A strict weak ordering (std::sort's contract).
    //   throws  - nothing.
    [[nodiscard]] inline bool SidePanelHistoryLess(ExplorerSort mode, const SidePanelHistoryRow& a, const SidePanelHistoryRow& b) noexcept
    {
        if (a.tier != b.tier)
        {
            return a.tier < b.tier;
        }
        // Each time is turned into a KEY first, so every unknown time (0 or less) is the SAME key and sorts after every known
        // one whichever direction the mode reads. (Comparing the raw values would make 0 and -1 "different but neither
        // first", which breaks the transitivity std::sort needs.)
        const auto newestKey = [](int64_t t) noexcept { return t > 0 ? t : 0; }; // descending: 0 is the smallest, so last
        const auto oldestKey = [](int64_t t) noexcept { return t > 0 ? t : INT64_MAX; }; // ascending: INT64_MAX is last
        int64_t ka = 0;
        int64_t kb = 0;
        bool ascending = false;
        bool timed = true;
        switch (mode)
        {
        case ExplorerSort::Newest:
            ka = newestKey(a.createdMs);
            kb = newestKey(b.createdMs);
            break;
        case ExplorerSort::Oldest:
            ka = oldestKey(a.createdMs);
            kb = oldestKey(b.createdMs);
            ascending = true;
            break;
        case ExplorerSort::MostRecent:
            ka = newestKey(a.turnMs);
            kb = newestKey(b.turnMs);
            break;
        case ExplorerSort::Alpha:
            timed = false; // the title is the primary key: the tie-break below
            break;
        case ExplorerSort::MostActive:
        case ExplorerSort::ByPid:
        default:
            ka = newestKey(a.lastActivityMs);
            kb = newestKey(b.lastActivityMs);
            break;
        }
        if (timed && ka != kb)
        {
            return ascending ? ka < kb : ka > kb;
        }
        if (SidePanelHistoryTitleLess(a.title, b.title))
        {
            return true;
        }
        if (SidePanelHistoryTitleLess(b.title, a.title))
        {
            return false;
        }
        return a.id < b.id;
    }

    // ===== The ranges ("grows as you scroll") =============================================================================

    // How many result rows the first range brings in (about four screens of cards: the list never opens short).
    inline constexpr size_t kSidePanelHistoryFirstRange = 40;
    // How many rows each further range appends (the user's mockup: "Loading 40 more…").
    inline constexpr size_t kSidePanelHistoryRangeStep = 40;

    // How many result rows the list should hold after this check: the loaded count, or one range more when the realized rows
    // reach within one viewport of the last loaded row and the result has more. The realized range already reaches a FAR
    // margin (a viewport, VirtualListWindow.h) past the viewport, so "within one viewport of the end" asks for the next
    // range about two screens before the user can see the end — the user's "scroll ahead of time".
    //   loaded        - the result rows the list holds now (each listed below the open cards, unless an open card shows it).
    //   total         - the result's row count.
    //   historyStart  - the list row of the first history row (the open cards' count).
    //   realizedLast  - one past the last realized list row (the virtual list's range end).
    //   viewportRows  - how many rows a viewport shows (its height / the stride; at least 1).
    //   returns       - the new loaded count (== loaded: nothing due), never more than total.
    //   throws        - nothing.
    [[nodiscard]] constexpr size_t SidePanelHistoryNextLoaded(size_t loaded, size_t total, size_t historyStart, size_t realizedLast, size_t viewportRows) noexcept
    {
        if (loaded >= total)
        {
            return total;
        }
        const size_t endRow = historyStart + loaded; // one past the last loaded history row, as a list row
        const size_t ahead = viewportRows > 0 ? viewportRows : 1;
        if (realizedLast + ahead < endRow)
        {
            return loaded; // the realized rows are more than a screen away from the end: nothing due yet
        }
        const size_t next = loaded + kSidePanelHistoryRangeStep;
        return next < total ? next : total;
    }

    // ===== The divider's geometry ===========================================================================================

    // The card list's rows are one stride tall each (VirtualListWindow.h), except the FIRST history card, which carries the
    // divider band on top ("CLOSED · N"): it is `headerHeight` taller. These two helpers keep the virtual list exact around
    // it: the content offset of the viewport is turned into the UNIFORM offset the planner reads (the band counted out), and
    // the band's height is added to whichever spacer stands in for its row while that row has no card.
    struct SidePanelListGeometry
    {
        size_t count{ 0 }; // the list's rows
        double stride{ 0.0 }; // one row's height (DIPs)
        size_t headerRow{ static_cast<size_t>(-1) }; // the row that carries the divider band; size_t(-1) or >= count = none
        double headerHeight{ 0.0 }; // the band's height (DIPs)

        // Is there a band in the list?
        constexpr bool HasHeader() const noexcept { return headerRow < count && headerHeight > 0.0; }
    };

    // The uniform offset of a content offset: the offset the list would have if the divider band were not there. Above the
    // band nothing moves; inside it the offset is the band's row top; below it the band's height is taken off.
    //   geo           - the list's geometry.
    //   contentOffset - DIPs from the top of the list's content (the ScrollViewer's VerticalOffset).
    //   returns       - the uniform offset (>= 0 when the input is). Never throws; a non-finite input comes back as is.
    [[nodiscard]] inline double SidePanelUniformOffset(const SidePanelListGeometry& geo, double contentOffset) noexcept
    {
        if (!geo.HasHeader() || !std::isfinite(contentOffset))
        {
            return contentOffset;
        }
        const double bandTop = static_cast<double>(geo.headerRow) * detail::SaneStride(geo.stride);
        if (contentOffset <= bandTop)
        {
            return contentOffset;
        }
        if (contentOffset < bandTop + geo.headerHeight)
        {
            return bandTop;
        }
        return contentOffset - geo.headerHeight;
    }

    // The spacer heights for a realized range when one row carries the divider band: SpacersFor's, plus the band on the side
    // its row is on while that row has no card (a realized band row's card holds the band itself). So the list is always
    // count × stride + band tall, whichever rows are realized: a scroll in flight never sees its extent move.
    //   geo      - the list's geometry.
    //   realized - the realized rows.
    //   returns  - the two heights, each >= 0. Never throws.
    [[nodiscard]] inline SpacerHeights SidePanelSpacersWithHeader(const SidePanelListGeometry& geo, RowRange realized) noexcept
    {
        SpacerHeights spacers = SpacersFor(geo.count, geo.stride, realized);
        if (!geo.HasHeader())
        {
            return spacers;
        }
        const size_t first = (std::min)(realized.first, geo.count);
        const size_t last = (std::max)(first, (std::min)(realized.last, geo.count));
        if (geo.headerRow < first)
        {
            spacers.top += geo.headerHeight; // the band's row is above the cards: the top spacer stands in for it
        }
        else if (geo.headerRow >= last)
        {
            spacers.bottom += geo.headerHeight; // below the cards (or no card at all): the bottom spacer does
        }
        return spacers;
    }

    // ===== Words ===========================================================================================================

    // A count with thousands separators: 1284 -> "1,284" (the divider, the hover panel's count line).
    //   n       - the count.
    //   returns - its digits in groups of three.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline std::wstring SidePanelHistoryCountText(size_t n)
    {
        const std::wstring digits = std::to_wstring(n);
        std::wstring out;
        out.reserve(digits.size() + digits.size() / 3);
        for (size_t i = 0; i < digits.size(); ++i)
        {
            // A comma before every digit that starts a group of three counted from the right (never before the first).
            if (i != 0 && (digits.size() - i) % 3 == 0)
            {
                out += L',';
            }
            out += digits[i];
        }
        return out;
    }

    // The divider band's words over the first closed card: "CLOSED · 1,284" (how many closed sessions the result lists — the
    // filters and the text applied — not how many are loaded).
    //   total   - the result's row count.
    //   returns - the band's text.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline std::wstring SidePanelHistoryDividerText(size_t total)
    {
        return L"CLOSED \x00B7 " + SidePanelHistoryCountText(total);
    }

    // The line at the end of the list while history is on its way: "Reading the closed sessions…" before the first result,
    // "Loading 40 more… (120 of 1,284)" while a range is due, "" when every result row is in the list.
    //   querying - a query runs and no result is in the list yet.
    //   loaded   - the result rows in the list.
    //   total    - the result's row count.
    //   returns  - the words, or "" for no line.
    //   throws   - std::bad_alloc.
    [[nodiscard]] inline std::wstring SidePanelHistoryFooterText(bool querying, size_t loaded, size_t total)
    {
        if (querying)
        {
            return L"Reading the closed sessions\x2026";
        }
        if (loaded >= total)
        {
            return {};
        }
        const size_t step = (std::min)(kSidePanelHistoryRangeStep, total - loaded);
        return L"Loading " + std::to_wstring(step) + L" more\x2026 (" + SidePanelHistoryCountText(loaded) + L" of " + SidePanelHistoryCountText(total) + L")";
    }

    // The line at the end of the list while the FILTER asks for closed tabs and the LIST holds none, because the header's Closed
    // toggle is off (SIDE_PANEL.md §2l "Closed tabs"). The user's rule is that the toggle "stays working as today while filter
    // is ontop of it filtering it", so ✓ Closed never turns it on — and would otherwise leave an empty list with no word of
    // why. Short enough to say its cause first in a narrow panel, where the end of the line is cut.
    //   filters  - the window's record as it is (a paused or switched-off pick asks for nothing now).
    //   closedOn - the header's Closed toggle.
    //   returns  - the words, or "" for no line (a view of a literal).
    //   throws   - nothing.
    [[nodiscard]] inline std::wstring_view SidePanelClosedOffHint(const SidePanelFilters& filters, bool closedOn) noexcept
    {
        const bool asked = SidePanelFacetInEffect(filters, SidePanelFacet::State) && (filters.states & kSidePanelClosedStateBit) != 0;
        return asked && !closedOn ? std::wstring_view{ L"No closed tabs: Closed is off in the header" } : std::wstring_view{};
    }

    // Its twin in the "only closed" view: the state filter keeps no closed session (✓ Running, ⊘ Closed), so the list is
    // empty whatever is open and whatever is closed — the view leaves out the ones, the filter the others. The line names the
    // button, which is what the user has to click to see what the filter asked for.
    //   filters - the window's record as it is (a paused or switched-off pick hides nothing now).
    //   view    - what the Closed button lists.
    //   returns - the words, or "" for no line (a view of a literal).
    //   throws  - nothing.
    [[nodiscard]] inline std::wstring_view SidePanelOnlyClosedHint(const SidePanelFilters& filters, SidePanelClosedView view) noexcept
    {
        return view == SidePanelClosedView::ClosedOnly && !SidePanelStatesKeepClosed(filters) ? std::wstring_view{ L"No open tabs: Closed lists only closed ones" } : std::wstring_view{};
    }
}
