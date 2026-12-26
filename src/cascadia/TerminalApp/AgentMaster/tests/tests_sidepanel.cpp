// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster M5 test harness - the SIDE PANEL's pure helpers (SIDE_PANEL.md section 2c) and the session timing line its
// cards share with the Triage Board's cards and the Explorer tree's rows.
//
// TestSessionTimingText pins that line (AgentMaster/SessionTimingText.h): "created 4d1h, active 2m4s ago" on a fixed
// clock - the user's two examples, the word thresholds ("created now" under 5 minutes, "created recently" under an
// hour), the units (y / d / h for created, + m / s for active, seconds only under an hour, no month), the active part
// left out when it is 0, and the unknown / clock-skew edges; plus a sweep over 3 years of ages.
//
// TestKeyedListDiff pins the card list's order planner (AgentMaster/KeyedListDiff.h): for every
// (current, target) pair it checks that applying the planned operations in order turns current into
// EXACTLY target, that every index is in range when its operation runs (the XAML panel would throw
// E_INVALIDARG otherwise), and that the plan is MINIMAL - one Remove per vanished key, one Insert per
// new key, and |survivors| - LIS moves (checked against an independent O(n^2) longest-increasing-
// subsequence count, so a bug in the planner's patience-sorting LIS can't hide behind itself).
// Exhaustive over every permutation of 5 keys plus a seeded random sweep with removals and insertions.
//
// TestPointerCardPlacement pins where the header's "+" launcher card opens (AgentMaster/PointerCardPlacement.h,
// SIDE_PANEL.md section 2e): its corner at the click point, extending toward the window's center (each axis decided by
// the click's half, the exact middle counting as the left / top half), clamped inside the window with a margin, a card
// larger than the window pinned to the near margin, an unmeasured window never clamped, and every NaN / infinity /
// negative input neutralized; plus a seeded sweep of the invariants over random clicks, cards and windows.
//
// TestLauncherRules pins the LAUNCHER's pure rules (AgentMaster/LauncherRules.h; TAB_STRIP.md "The + button: the
// launcher", SIDE_PANEL.md section 2e): the persisted kind token both ways (case, blanks, damaged and future values all
// read as Claude; a shell pick without a GUID is written as Claude), the GUID compare (case, braces, empties), the
// profile lookups over a new-tab menu tree with a folder (found anywhere, the default first, the first profile when none
// is the default), a remembered pick checked against what the host offers now (a gone profile, a host without Codex or
// shells: Claude), which card rows show, the folder a + opens on (the focused tab's, in its order of sources), and the
// Launch button's words per kind.
//
// TestSubmenuCardPlacement pins where the funnel panel's "By Folder..." row opens its hover SUBMENU (PlaceSubmenuCard, the
// same header, SIDE_PANEL.md section 2l "The By Folder submenu"): beside the panel's right edge when the whole card fits
// there, else beside its left edge, else on the roomier side clamped into the window; its top level with the row and
// clamped; an unmeasured window never clamped; NaN / negative / reversed inputs neutralized; plus a seeded sweep - inside
// the window, never over the panel while a side holds it, the right side first, exactly gap off the panel.
//
// TestVirtualListWindow pins which rows of the VIRTUALIZED card list get cards (AgentMaster/VirtualListWindow.h,
// SIDE_PANEL.md section 2f): the row arithmetic at exact row boundaries and outside the content, the viewport clamp
// for a list that just shrank, the policy's hysteresis (the realized range is kept while it covers the viewport's
// NEAR rows, replaced by the FAR rows otherwise, trimmed when much larger), the reveal range (it holds the asked-for
// row, and after either minimum scroll the plan keeps it - no second pass), the spacer heights (the content is
// count * stride tall whatever is realized), the median stride (an outlier cannot move it), and a seeded scroll
// simulation over random lists, strides and viewports: the visible rows always have cards, the realized range stays
// bounded, and a scroll of one row per step re-plans only every few rows.
//
// TestStatusIconMotion pins WHEN the status icon's three motions may run (AgentMaster/StatusIconMotion.h, SIDE_PANEL.md
// section 2g) - the tab header's rule, which the side panel's card icon now shares: the named cases the rule exists for
// (a collapsed panel, a card scrolled away, Windows' animation effects off, a dormant tab's remembered draft, the ring as
// an alert), then all 128 combinations of the seven inputs against an independent statement of each motion's gates.
//
// TestSidePanelAiList pins WHEN the side panel's AI view changes its list (AgentMaster/SidePanelAiList.h, SIDE_PANEL.md
// section 2h; the user's rule of 2026-11-05, "update the list only at the end when the result is final"): the step every
// event kind takes, running or not; the comparison that decides whether a request's end replaces the list (the flag, the
// ids, their order, each why); and whole requests replayed through a small model of the view - a request that searches,
// shows, shows again and answers changes the list ONCE, at its end, to the last show; one that answers in words changes
// nothing; a request that ends in a failure after a show still lands its pick; a reset clears at once.
//
// TestSidePanelAiCopy pins the AI strip's crossed circle and the copy button under it (AgentMaster/SidePanelAiCopy.h,
// SIDE_PANEL.md section 2h; the user's two requests of 2026-11-10): the box refill (an empty or blank box gets the newest
// request on one line, a box with words keeps them, no request writes nothing); the fold of the conversation's record (the
// plan before a tool call left out, the text after the last call as the reply, several blocks joined, a failure's notice, a
// request stopped without a reply, a running newest request whether or not the record holds it yet, items of no turn and
// compaction notices skipped, a request lost to the record's cap with its orphaned reply, a gap from a replaced request never
// blamed on the cap); the whole Markdown text of a known conversation, byte for byte; the text's edges (one request, running,
// a list that fits nothing, no list, the list of the answer before a running request, the cap's note, a missing or two-line
// title, a two-digit item's indent, a reply of two paragraphs, code spans around backticks, no time, nothing to copy); and the
// local time stamp's shape.
//
// TestAiToggleSignal pins the AI TOGGLES' SIGNALS (AgentMaster/AiToggleSignal.h, SIDE_PANEL.md section 2h "The AI toggle's
// signals"; the user's request and picks of 2026-11-19): what the agent leaves waiting when a request ends (nothing while an AI
// view shows the conversation or when the request was stopped; else answered or failed), the signal ONE toggle shows for all
// 2 x 2 x 2 x 3 inputs (its own view, whether it can be seen, a running request, the waiting outcome) against an independent
// statement, the user's scenes (cards on screen while a request runs; the answer landing unseen, then read; a collapsed panel;
// a failed request), and the ItemStatus words the e2e driver reads.
//
// TestSidePanelPins pins the cards' PIN TO TOP (AgentMaster/SidePanelPins.h, SIDE_PANEL.md section 2j): the pins first, the
// newest on top, the board's order for the rest; a pin again bringing a card back to the top on any clock; the comparator's
// strict weak ordering; the stamp's edges; the pin a tab keeps when it switches conversation; the sessions.json key (apart
// from Telegram's never-idle pin) and the registry's lean copies.
//
// TestSidePanelFilters pins the funnel's FILTERS (AgentMaster/SidePanelFilters.h, SIDE_PANEL.md section 2l): the facet bits
// and the "every facet but one" question the panel's counts ask; the six states' bits; the "active within" boundary; which
// records filter at all; the edits (a folder trimmed, deduped by its key and re-choosing its subfolders; a state, a tag
// case-insensitively, a window); the matcher - an empty record passes everything, a folder with and without its subfolders
// at a segment boundary and through the inferred folder, OR inside a facet, AND across facets, the flags each narrowing,
// Untagged; the chips in the facets' order with their words and what each chip's x leaves; and the record's JSON - a round
// trip, the empty record, every malformed part read as "not set", and the window record's key written only while a filter
// is set. Then By Folder's PICK HISTORY and its hover submenu (the user's request of 2026-11-10): a pick on top, a repick in
// any spelling moved up with its new choice, several picks at once, the seeding that adds only missing folders, the cap of
// ten, the JSON and the filter-folders.json document, the file itself through the `...In` seams on a scratch profile (no
// file for a seeding that adds nothing, the freshest-file read-modify-write, the writer stamp); the submenu's lines (the
// record's unlisted folders first and checked, the history's order, the record's spelling and choice on a checked line), the
// toggle judged against the record as it is, a line turned off turning back on as it was, the removal by any spelling, the
// line's words, and a line's coverage equal to the matcher's By Folder verdict for that folder alone. And THE CARD'S FILTER
// MENU (the user's request of 2026-11-12): the two facets only a card sets, Branch and ForkFamily (the record, what applies,
// the matcher - a branch exactly, a family by membership; several of each since 2026-11-28, OR between them -, their chips
// after the folders' (one chip naming every value), their x and click, a pick resuming, their JSON - one value as before,
// several with the list beside it, and the list an older build left stale - and what normalizing keeps); the fork family
// as the connected component of the fork links, ids in any case, and the union of several families in one walk; the Folder
// submenu's levels (nearest first, no drive or share root, any spelling, the cap) and a line's dim hint (a short path whole,
// a deep one cut in the middle around an ellipsis, never longer than its cap); and a card pick - since the user's request
// of 2026-11-28 ("ALL those filters there should not be replacing but appending themselves to existing filter") a pick
// ADDS: the record of each line, each kind added beside whatever the filter holds (the other picks, the switches and the
// typed text untouched), the check while a pick is in effect (by identity), its click taking that one pick out, a dimmed
// or paused pick switched on, a fork family named twice taken out in one click, a line that names nothing. And CLOSED TABS
// (the user's request of 2026-12-24, "a row for Closed Tabs which allows to only show closed tabs or exclude filterwise closed
// tabs"), By State's seventh value: its bit, words and record keys; what each mix of picks and NOTs lists, a closed session
// judged by that value alone whatever state its record says; the states' own edits, switches, pause and "a pick resumes"; the
// one answer the list gives for every closed session, equal to the matcher over every By State record there is; the counts;
// the chips' words and tooltips; and the JSON - keys of its own, all 128 sets of the seven values, wrong types, the record.
//
// TestSidePanelQueue pins the funnel's BY QUEUE filters and the queue's mark on a card (AgentMaster/SidePanelQueue.h and
// QueueGlance.h, SIDE_PANEL.md section 2l "By Queue"; the user's request of 2026-12-25, "I want filters about queue"): the
// numbers and the statuses, their bits, stored tokens and words ("2 or more queued"); a queue at a glance - what waits, what
// goes next, how the last one fared by the time it went - and the registry's queue-less copies carrying it, dropped by a write;
// ON HOLD or ON ITS WAY as the TWIN of the scheduler's DecideAdvance: 23,040 sessions (every state, tab, pause, input box, open
// question, spent limit and kind of next prompt) judged by both, the same reason first, every reason met, and the holds that
// pass by themselves called none; the facts, the mark, its words and its whole tooltip; then the two facets as filters - the
// edits (Queued completing and emptying its three numbers), the matcher, the counts held to what each row's click lists, the
// chips, the record's five keys, the menus' Queue line and its Leave out twin, a closed session's queue.
//
// TestSidePanelStripReveal pins WHEN the collapsed panel's card shows (AgentMaster/SidePanelStripReveal.h, SIDE_PANEL.md
// sections 2m and 2q; the user's requests of 2026-11-12 and 2026-11-20): near = within 25 DIPs of the 12 DIP card (37 from
// the docked edge of the content, inclusive, any height, mirrored docked right, never outside the area, bad inputs
// neutralized); the rule - an approach shows it, away hides it, a drag passing by and a press beside the card keep it away
// until the pointer has left, a press on the card keeps it, a finger's taps, the watch that only hides, the after-collapse
// linger; all 288 input combinations against a second statement of the rule; one user's visit event by event.
//
// TestSidePanelLeatherCard pins what the collapsed card LOOKS like and where it is (AgentMaster/SidePanelLeatherCard.h,
// SIDE_PANEL.md section 2q; the user's picks of 2026-11-20 - designs 1 and 7, "Switchable in settings"): the size and place
// (12 x 40 DIPs, 80 DIPs down); the settings word both ways (an unknown word, a wrong case, a cast integer: Cognac); each
// leather's numbers as the chosen mocks drew them; the hover / pressed tones (exact bytes, alpha kept, the direction of each);
// the thread's path for both layouts (start, steps, corners, inside the card, the chevron inside the stitching); the grain's
// hash, noise and value pinned to values computed independently from the mocks' JavaScript (so the app's grain IS the
// mocks'); and the grain bitmap - its size, its refusals, premultiplied white-or-black pixels, both signs present, the
// strength bound, determinism, each pixel equal to the noise at its center, and whole-bitmap fingerprints at two scales.
//
// TestSessionTitleEdit pins what the side panel's floating RENAME CARD writes (AgentMaster/SessionTitleEdit.h, SIDE_PANEL.md
// section 2o; the user's request of 2026-11-18, "refactor the sidemenu's rename to be at the card and update all"): the trim
// every rename path applies (spaces, tabs and line breaks at the ends; inner breaks kept); the box's copy of a title (CR LF and
// LF respelled as the TextBox's lone CR, a CR title untouched); the line-break-blind comparison; the commit's verdict - blank
// writes nothing, an untouched card writes nothing whatever breaks the title was stored with, an edit (a case change too)
// writes the trimmed text; and the header's first line.
//
// TestSidePanelHistory pins the header's "Sess" toggle's rules (AgentMaster/SidePanelHistory.h, SIDE_PANEL.md section 2r; the
// user's request of 2026-11-23, "make the sidemenu become the sessions page just by searching", and their picks: closed only
// below the open cards, the names rule with the hover panel's scopes, "Grows as you scroll", dimmed): the scope bits and their
// stored tokens (all sixteen masks round-trip, case, separators, an unknown or partial token skipped); the text rule over a
// closed row's names - AND across fields, the folder slash-insensitive, a whole GUID as identity on the id or the fork parent,
// Fuzzy only when picked, a quoted phrase exact - and its touched paths (a folder, a leaf, never for a GUID); the facts a
// closed row gives the funnel's matcher (a pick of session states, Unread and Pinned hide it, Closed tabs lists it or leaves
// it out, its star, draft, tags, activity, folders and branch are judged, the same facts as an OPEN card keep their old
// verdict); CLOSED TABS (section 2l, the user's request of 2026-12-24): the query's filters are all that applies but By State,
// and that one verdict asked by the list itself instead lists the very same rows, over a grid of rows and records; which
// filter changes must ask the query again; the line that says the header's Closed is off; the order of every card order behind
// the tiers, unknown times last, and a strict weak ordering over a seeded mix with equal and unknown keys; the ranges' rule; the
// divider band's geometry (uniform offsets above, inside and below the band, the spacers on each side, an extent that is the
// same for every realized range); and the words (the count's separators, the divider, the footer). And the button's THREE VIEWS
// (section 2w; the user's request of 2026-12-25, "a new tristate where it shows only closed"): the step from one to the next,
// each view stored as its two booleans and read back, the view a window opens in (its own choice, else the default's, and never
// an "only" borrowed from there), the words of the status, the log and the hover panel, and the line of a list that cannot hold
// anything - never beside the other line, over every set of picked and left-out states.
//
// TestSidePanelHeader pins the HEADER LINE (AgentMaster/SidePanelHeader.h, SIDE_PANEL.md section 2w; the user's requests of
// 2026-12-25: the search box hidden by a search icon, pictures on the buttons, the arrows in the side panel, and every button's
// visibility "toggleable from menu ... persists across all windows"): the strip's items and their stored words (any case and
// separator, unknown words hiding nothing and surviving every click, all 64 sets round-tripped); for all 64 sets of hidden
// buttons in both docks which button is off the line and the column of each one (the tools side by side from the window's edge,
// mirrored between the docks, the arrows by the terminal with Back left of Forward, the free room between them); the panel's
// narrowest width; the strip's arrow keys; and the Search button's blue dot, status and tooltip.
//
// TestSidePanelStats pins the side panel's STATS ROW (AgentMaster/SidePanelStats.h, SIDE_PANEL.md section 2s; the user's
// request of 2026-11-26, "a whole row dedicated to stats ... each o is a circle colored like in the card's status", and their
// picks: always in card mode, a click toggles the state filter, a gray half-filled closed circle, only states with sessions):
// the places (the six states in the board's order, the closed circle last; an unknown state counted nowhere); the counts as
// the list update gathers them, replayed on the pure matcher - with no filter, a folder, a paused row or the state chip off
// they add up to the list, and with a state picked the picked circle counts exactly the cards listed while an unpicked one
// counts what a click would add, under every other filter; with the header's Closed on the closed circle joins that sum, and
// its count is the funnel's Closed tabs row's; the circles - only states with sessions show, a picked state keeps its circle
// at 0, an applied pick rings bright and dims the others, a paused row or an off chip holds the picks (faint ring) and dims
// nothing, another facet's chip leaves it alone, the closed circle is picked, left out, ringed and dimmed like a state's
// (the user's request of 2026-12-24); the count's words ("1119 of 1119" filtered, "N sessions" not, singular) and tooltip; and
// every circle's tooltip (each click case, the paused row's note, the closed circle's word on the header's Closed), name and
// status. And the QUEUE's circle (the user's pick of 2026-12-25), last on the line: it answers to By Queue's numbers alone -
// ringed with all three of Queued, plain with some, dimmed by "0" alone, never by a state -, its count and its texts.
//
// TestSidePanelTabCard pins where the card of the TAB ON SCREEN is (AgentMaster/SidePanelTabCard.h, SIDE_PANEL.md section 2x;
// the user's request of 2026-12-26, "When user changes the selected tab, the cards in sidemenu needs to scroll to the selected
// to have it in view", and their four picks): when a row shows whole (the slack at both edges, a view smaller than a row, no
// size, no numbers); where a tab change takes the list - a card in view leaves it alone, one out of view rests a third of the
// way down, the first and the last cards against the list's ends, a low list never cutting the card off, a far card hopped to
// from the side the list comes from; where the stand-in card is - at the edge its row left by, on top when the text or a filter
// hides it, nowhere for a session not listed yet, a hidden list, the setting off or a list under two rows, its own room never
// making it blink; and when a glide is over - at the goal only, a hop's late event never, a refused animation answered by one
// jump, the user's own scrolling waited out. Then a seeded sweep over random lists: after every plan the card shows whole and no
// stand-in is left, the plan asked again after a hop is a plain glide to the same place, and the view a hop lands in has every
// card, in the real planner (VirtualListWindow.h).

#include "m5_tests.h"

#include "../AiToggleSignal.h" // the AI toggles' signals: what a request's end leaves waiting, one toggle's signal (TestAiToggleSignal)
#include "../KeyedListDiff.h"
#include "../LauncherRules.h" // the launcher's kind token, shell choices, rows, folder and labels (TestLauncherRules)
#include "../PointerCardPlacement.h" // the "+" launcher card's tooltip-like placement (TestPointerCardPlacement)
#include "../SessionTimingText.h" // the cards' and rows' "created 4d1h, active 2m4s ago" (TestSessionTimingText)
#include "../SessionTitleEdit.h" // the rename card's trim, box text, comparison and commit verdict (TestSessionTitleEdit)
#include "../SidePanelAiList.h" // the AI view's list rule: only a request's end or a reset changes it (TestSidePanelAiList)
#include "../SidePanelAiCopy.h" // the crossed circle's refill and the copy button's Markdown (TestSidePanelAiCopy)
#include "../SidePanelFilters.h" // the funnel's FILTERS: facets, matcher, edits, chips, the record's JSON (TestSidePanelFilters)
#include "../SidePanelHeader.h" // the header line: the buttons' places in both docks, the hidden ones' words, the narrowest width, the Search button (TestSidePanelHeader)
#include "../SidePanelHistory.h" // the Sess toggle's closed-session history: scopes, text rule, facts, order, ranges, divider geometry (TestSidePanelHistory)
#include "../SidePanelPins.h" // Pin to Top: pinned cards first, the newest pin on top, the pin stamp, the re-home carry (TestSidePanelPins)
#include "../SidePanelQueue.h" // By Queue: the numbers, the statuses, a session's queue facts, the card's mark and its tooltip (TestSidePanelQueue)
#include "../SidePanelStats.h" // the stats row under the filter box: the per-state counts, the circles, the count's words, every circle's texts (TestSidePanelStats)
#include "../SidePanelTabCard.h" // the card of the tab on screen: when it shows whole, where a tab change takes the list, where its stand-in is (TestSidePanelTabCard)
#include "../SidePanelStripReveal.h" // the collapsed card's auto-hide: when the pointer is near it, and the card's next state (TestSidePanelStripReveal)
#include "../SidePanelCardReach.h" // the collapsed card's reach: the day count, the 5-day line, the zone around the card (TestSidePanelCardReach)
#include "../SidePanelLeatherCard.h" // the collapsed card's look and place: the leathers, the tones, the thread's path, the grain (TestSidePanelLeatherCard)
#include "../StatusIconMotion.h" // the status icon's motion rule, shared by the tab header and the card icon (TestStatusIconMotion)
#include "../VirtualListWindow.h" // the virtualized card list's realized rows (TestVirtualListWindow)

#include <algorithm>
#include <cmath> // std::fabs / std::nan / HUGE_VAL - TestPointerCardPlacement
#include <cstdint>
#include <string>
#include <tuple> // std::make_tuple - TestSidePanelLeatherCard's grain fingerprints
#include <unordered_map>
#include <utility> // std::make_pair - TestSidePanelLeatherCard's pixel reads
#include <vector>
#include <unordered_set>
#include <vector>

namespace
{
    using KeyList = std::vector<std::wstring>;

    // The length of a longest strictly increasing subsequence of `seq` - the textbook O(n^2) dynamic
    // program, deliberately NOT the planner's algorithm, so the two cross-check each other.
    //   seq     - the values.
    //   returns - the length (0 for an empty input).
    size_t LisLengthSlow(const std::vector<size_t>& seq)
    {
        std::vector<size_t> best(seq.size(), 1);
        size_t longest = 0;
        for (size_t i = 0; i < seq.size(); ++i)
        {
            for (size_t j = 0; j < i; ++j)
            {
                if (seq[j] < seq[i])
                {
                    best[i] = (std::max)(best[i], best[j] + 1);
                }
            }
            longest = (std::max)(longest, best[i]);
        }
        return longest;
    }

    // The fewest moves any plan can make: the survivors (keys in both lists), in their CURRENT order,
    // mapped to their TARGET positions; whatever lies outside a longest increasing run of those must move.
    //   current, target - the two lists (unique keys).
    //   returns         - |survivors| - LIS.
    size_t MinimumMoves(const KeyList& current, const KeyList& target)
    {
        std::vector<size_t> positions;
        for (const auto& key : current)
        {
            const auto it = std::find(target.begin(), target.end(), key);
            if (it != target.end())
            {
                positions.push_back(static_cast<size_t>(it - target.begin()));
            }
        }
        return positions.size() - LisLengthSlow(positions);
    }

    // The outcome of checking one (current, target) pair.
    struct PlanCheck
    {
        bool reachesTarget{ false }; // applying the plan in order yields exactly `target`
        bool indexesValid{ false }; // every op's indexes were in range when it ran (XAML's own preconditions)
        bool minimal{ false }; // removes / inserts / moves equal their lower bounds
        size_t removes{ 0 };
        size_t inserts{ 0 };
        size_t moves{ 0 };
    };

    // Plan current -> target, apply the plan to a copy of current, and judge it.
    //   current, target - the two lists (unique keys).
    //   returns         - the verdicts + the op counts.
    PlanCheck CheckPlan(const KeyList& current, const KeyList& target)
    {
        PlanCheck result;
        result.indexesValid = true;
        KeyList list = current;
        for (const auto& op : PlanKeyedListOps(current, target))
        {
            // The XAML preconditions, checked BEFORE the apply: RemoveAt/Move need from < size, Move needs
            // to < size, InsertAt needs to <= size.
            switch (op.kind)
            {
            case KeyedListOpKind::Remove:
                ++result.removes;
                result.indexesValid = result.indexesValid && op.from < list.size() && list[op.from] == op.key;
                break;
            case KeyedListOpKind::Insert:
                ++result.inserts;
                result.indexesValid = result.indexesValid && op.to <= list.size();
                break;
            case KeyedListOpKind::Move:
                ++result.moves;
                result.indexesValid = result.indexesValid && op.from < list.size() && op.to < list.size() && list[op.from] == op.key && op.from != op.to;
                break;
            }
            if (!ApplyKeyedListOp(list, op))
            {
                result.indexesValid = false;
                return result;
            }
        }
        result.reachesTarget = (list == target);
        size_t vanished = 0;
        for (const auto& key : current)
        {
            vanished += (std::find(target.begin(), target.end(), key) == target.end()) ? 1 : 0;
        }
        size_t added = 0;
        for (const auto& key : target)
        {
            added += (std::find(current.begin(), current.end(), key) == current.end()) ? 1 : 0;
        }
        result.minimal = result.removes == vanished && result.inserts == added && result.moves == MinimumMoves(current, target);
        return result;
    }

    // A tiny deterministic generator (an LCG): the random sweep must be the same on every run.
    struct Lcg
    {
        uint64_t state;
        // returns - the next pseudo-random value in [0, bound); bound must be > 0.
        size_t Next(size_t bound)
        {
            state = state * 6364136223846793005ull + 1442695040888963407ull;
            return static_cast<size_t>((state >> 33) % bound);
        }
    };
}

void TestKeyedListDiff()
{
    std::wprintf(L"\n[TestKeyedListDiff]\n");

    // --- the named shapes a card list actually goes through ---
    {
        const KeyList five{ L"A", L"B", L"C", L"D", L"E" };
        CHECK(PlanKeyedListOps(five, five).empty(), "list diff: an unchanged list plans nothing (no XAML edit at all)");
        CHECK(PlanKeyedListOps({}, {}).empty(), "list diff: empty -> empty plans nothing");

        const auto build = CheckPlan({}, five);
        CHECK(build.reachesTarget && build.indexesValid && build.inserts == 5 && build.removes == 0 && build.moves == 0,
              "list diff: the first build is 5 inserts");
        {
            const auto ops = PlanKeyedListOps({}, five);
            bool frontToBack = ops.size() == 5;
            for (size_t i = 0; frontToBack && i < ops.size(); ++i)
            {
                frontToBack = ops[i].kind == KeyedListOpKind::Insert && ops[i].to == i && ops[i].key == five[i];
            }
            CHECK(frontToBack, "list diff: the first build appends front to back (Insert at 0, 1, 2, ...)");
        }
        const auto clear = CheckPlan(five, {});
        CHECK(clear.reachesTarget && clear.indexesValid && clear.removes == 5 && clear.inserts == 0 && clear.moves == 0,
              "list diff: emptying the list is 5 removes");
        {
            const auto ops = PlanKeyedListOps(five, {});
            bool highestFirst = ops.size() == 5;
            for (size_t i = 0; highestFirst && i < ops.size(); ++i)
            {
                highestFirst = ops[i].kind == KeyedListOpKind::Remove && ops[i].from == 4 - i;
            }
            CHECK(highestFirst, "list diff: removes run from the highest index down (each index stays valid)");
        }

        // MOST ACTIVE: the session that just worked jumps to the top - ONE move.
        const auto toFront = CheckPlan(five, { L"E", L"A", L"B", L"C", L"D" });
        CHECK(toFront.reachesTarget && toFront.indexesValid && toFront.moves == 1 && toFront.inserts == 0 && toFront.removes == 0,
              "list diff: a card moving to the top is ONE move");
        // A running session stops and sinks to the bottom - still ONE move (a forward walk would make 4).
        const auto toBack = CheckPlan(five, { L"B", L"C", L"D", L"E", L"A" });
        CHECK(toBack.reachesTarget && toBack.indexesValid && toBack.moves == 1, "list diff: a card sinking to the bottom is ONE move");
        const auto middle = CheckPlan(five, { L"A", L"D", L"B", L"C", L"E" });
        CHECK(middle.reachesTarget && middle.indexesValid && middle.moves == 1, "list diff: a card moving up inside the list is ONE move");
        const auto swap = CheckPlan(five, { L"B", L"A", L"C", L"D", L"E" });
        CHECK(swap.reachesTarget && swap.indexesValid && swap.moves == 1, "list diff: two neighbours swapping is ONE move");
        const auto reversed = CheckPlan(five, { L"E", L"D", L"C", L"B", L"A" });
        CHECK(reversed.reachesTarget && reversed.indexesValid && reversed.moves == 4, "list diff: a full reversal of 5 is 4 moves (the minimum)");

        // A new session's card at the top (a launch), a closed one leaving (a close), both at once.
        const auto launch = CheckPlan(five, { L"N", L"A", L"B", L"C", L"D", L"E" });
        CHECK(launch.reachesTarget && launch.indexesValid && launch.inserts == 1 && launch.moves == 0 && launch.removes == 0,
              "list diff: a new card at the top is one insert and nothing else");
        const auto close = CheckPlan(five, { L"A", L"B", L"D", L"E" });
        CHECK(close.reachesTarget && close.indexesValid && close.removes == 1 && close.moves == 0 && close.inserts == 0,
              "list diff: a closed card is one remove and nothing else");
        const auto mixed = CheckPlan({ L"A", L"B", L"C" }, { L"X", L"C", L"A", L"Y" });
        CHECK(mixed.reachesTarget && mixed.indexesValid && mixed.minimal && mixed.removes == 1 && mixed.inserts == 2 && mixed.moves == 1,
              "list diff: remove + inserts + a move together, minimal");
        // A filter keystroke: most cards leave, the rest keep their order - removes only.
        const auto filtered = CheckPlan(five, { L"B", L"D" });
        CHECK(filtered.reachesTarget && filtered.indexesValid && filtered.removes == 3 && filtered.moves == 0 && filtered.inserts == 0,
              "list diff: narrowing the filter only removes cards");
        const auto unfiltered = CheckPlan({ L"B", L"D" }, five);
        CHECK(unfiltered.reachesTarget && unfiltered.indexesValid && unfiltered.inserts == 3 && unfiltered.moves == 0 && unfiltered.removes == 0,
              "list diff: clearing the filter only inserts cards");
    }

    // --- ApplyKeyedListOp refuses an out-of-range op and leaves the list as it was ---
    {
        KeyList list{ L"A", L"B" };
        CHECK(!ApplyKeyedListOp(list, KeyedListOp{ KeyedListOpKind::Remove, 2, 0, L"X" }), "apply: a Remove past the end is refused");
        CHECK(!ApplyKeyedListOp(list, KeyedListOp{ KeyedListOpKind::Insert, 0, 3, L"X" }), "apply: an Insert past size is refused");
        CHECK(!ApplyKeyedListOp(list, KeyedListOp{ KeyedListOpKind::Move, 0, 2, L"A" }), "apply: a Move to size is refused (post-move index < size)");
        CHECK(list == KeyList({ L"A", L"B" }), "apply: a refused op changes nothing");
        CHECK(ApplyKeyedListOp(list, KeyedListOp{ KeyedListOpKind::Insert, 0, 2, L"C" }) && list == KeyList({ L"A", L"B", L"C" }),
              "apply: an Insert AT size appends");
        CHECK(ApplyKeyedListOp(list, KeyedListOp{ KeyedListOpKind::Move, 0, 2, L"A" }) && list == KeyList({ L"B", L"C", L"A" }),
              "apply: Move(from, to) leaves the element AT `to` (XAML UIElementCollection.Move semantics)");
        CHECK(ApplyKeyedListOp(list, KeyedListOp{ KeyedListOpKind::Move, 2, 0, L"A" }) && list == KeyList({ L"A", L"B", L"C" }),
              "apply: a backward Move too");
    }

    // --- exhaustive: every permutation of 5 keys, from the identity ---
    {
        KeyList current{ L"A", L"B", L"C", L"D", L"E" };
        KeyList target = current;
        size_t cases = 0;
        size_t failures = 0;
        do
        {
            const auto c = CheckPlan(current, target);
            ++cases;
            failures += (c.reachesTarget && c.indexesValid && c.minimal && c.removes == 0 && c.inserts == 0) ? 0 : 1;
        } while (std::next_permutation(target.begin(), target.end()));
        CHECK(cases == 120 && failures == 0, "list diff: all 120 permutations of 5 cards reach the target with the minimum of moves");
    }

    // --- random sweep: a 9-key universe, random subsets in random orders on both sides ---
    {
        const KeyList universe{ L"k0", L"k1", L"k2", L"k3", L"k4", L"k5", L"k6", L"k7", L"k8" };
        Lcg rng{ 0x5EED5EEDull };
        // A random subset of `universe` in a random order.
        const auto randomList = [&]() {
            KeyList pool = universe;
            for (size_t i = pool.size(); i > 1; --i)
            {
                std::swap(pool[i - 1], pool[rng.Next(i)]); // Fisher-Yates
            }
            pool.resize(rng.Next(pool.size() + 1));
            return pool;
        };
        size_t failures = 0;
        size_t moved = 0;
        for (int round = 0; round < 3000; ++round)
        {
            const KeyList current = randomList();
            const KeyList target = randomList();
            const auto c = CheckPlan(current, target);
            failures += (c.reachesTarget && c.indexesValid && c.minimal) ? 0 : 1;
            moved += c.moves;
        }
        CHECK(failures == 0, "list diff: 3000 random (current, target) pairs - every plan reaches its target, in range, minimal");
        CHECK(moved > 0, "list diff: the sweep exercised moves (not only inserts/removes)");
    }

    // --- a big list: the release's 466-card window, one card jumping from the bottom to the top ---
    {
        KeyList current;
        for (int i = 0; i < 466; ++i)
        {
            current.push_back(L"s" + std::to_wstring(i));
        }
        KeyList target = current;
        std::rotate(target.begin(), target.end() - 1, target.end());
        const auto c = CheckPlan(current, target);
        CHECK(c.reachesTarget && c.indexesValid && c.moves == 1 && c.removes == 0 && c.inserts == 0,
              "list diff: 466 cards, the last one jumps to the top - ONE move");
        KeyList sunk = current;
        std::rotate(sunk.begin(), sunk.begin() + 1, sunk.end());
        const auto d = CheckPlan(current, sunk);
        CHECK(d.reachesTarget && d.indexesValid && d.moves == 1, "list diff: 466 cards, the first one sinks to the bottom - ONE move");
    }
}

namespace
{
    // One expected timing text: counts a CHECK, and on a mismatch prints what came out next to what was wanted (the
    // CHECK line alone names only the case).
    //   got  - the formatted text.
    //   want - the expected text.
    //   what - the case's description for the [FAIL] line.
    // Returns nothing. Throws nothing the harness does not already allow (wprintf).
    void ExpectTimingText(const std::wstring& got, const wchar_t* want, const char* what)
    {
        if (got != want)
        {
            std::wprintf(L"    got \"%ls\", want \"%ls\"\n", got.c_str(), want);
        }
        CHECK(got == want, what);
    }
}

// The session timing line of the side-panel cards, the Triage Board's cards and the Explorer tree's rows
// (AgentMaster/SessionTimingText.h): "created 4d1h, active 2m4s ago", replacing the unreadable "-7h5m/7h6m/2m4s"
// (2026-10-05). Pins the user's rules on a fixed clock: "created" in years / days / hours only, "created recently"
// under an hour, "created now" under 5 minutes; "active ... ago" in y / d / h / m / s (seconds only under an hour) and
// left out when it is 0; no month unit, so 'm' is minutes only; and the unknown / clock-skew edges.
void TestSessionTimingText()
{
    std::wprintf(L"\n[TestSessionTimingText]\n");
    constexpr int64_t s = kTimingMsPerSecond;
    constexpr int64_t m = kTimingMsPerMinute;
    constexpr int64_t h = kTimingMsPerHour;
    constexpr int64_t d = kTimingMsPerDay;
    constexpr int64_t y = kTimingMsPerYear;
    constexpr int64_t now = 1'800'000'000'000; // a fixed instant (2027-01-15): every case below is relative to it

    // --- the user's own examples ---
    ExpectTimingText(FormatSessionTimingLine(now - (4 * d + 1 * h + 30 * m + 15 * s), now - (2 * m + 4 * s), now),
                     L"created 4d1h, active 2m4s ago", "timing: the user's example - created 4d1h (minutes cut), active 2m4s ago");
    ExpectTimingText(FormatSessionTimingLine(now - (1 * y + 4 * d + 1 * h + 20 * m), now, now),
                     L"created 1y4d1h", "timing: the user's example - created 1y4d1h, the active part left out when it is 0");

    // --- created: the words under an hour, then years / days / hours ---
    ExpectTimingText(FormatSessionTimingLine(now, 0, now), L"created now", "timing: created this instant -> \"created now\"");
    ExpectTimingText(FormatSessionTimingLine(now - (4 * m + 59 * s), 0, now), L"created now", "timing: created 4m59s ago -> still \"now\" (< 5 min)");
    ExpectTimingText(FormatSessionTimingLine(now - 5 * m, 0, now), L"created recently", "timing: created exactly 5 min ago -> \"recently\" (the boundary)");
    ExpectTimingText(FormatSessionTimingLine(now - (59 * m + 59 * s), 0, now), L"created recently", "timing: created 59m59s ago -> still \"recently\" (< 1 h)");
    ExpectTimingText(FormatSessionTimingLine(now - 1 * h, 0, now), L"created 1h", "timing: created exactly 1 h ago -> \"1h\" (the boundary)");
    ExpectTimingText(FormatSessionTimingLine(now - (1 * h + 59 * m + 59 * s), 0, now), L"created 1h", "timing: created 1h59m59s ago -> \"1h\" (cut, never rounded up)");
    ExpectTimingText(FormatSessionTimingLine(now - (45 * d + 3 * h), 0, now), L"created 45d3h", "timing: 45 days -> \"45d3h\" (no month unit)");
    ExpectTimingText(FormatSessionTimingLine(now - (1 * y + 5 * h), 0, now), L"created 1y5h", "timing: a zero day count is left out -> \"1y5h\"");
    ExpectTimingText(FormatSessionTimingLine(now - (2 * y + 30 * m), 0, now), L"created 2y", "timing: whole years -> \"2y\"");
    ExpectTimingText(FormatSessionTimingLine(now + 10 * m, 0, now), L"created now", "timing: a creation stamp in the future (clock skew) reads \"now\"");

    // --- active ... ago: seconds under an hour, minutes as the floor above it, left out when 0 ---
    ExpectTimingText(FormatSessionTimingLine(now - 2 * d, 0, now), L"created 2d", "timing: no recorded activity (0) -> no active part");
    ExpectTimingText(FormatSessionTimingLine(now - 2 * d, now - 999, now), L"created 2d", "timing: activity under a second ago is the 0 that is left out");
    ExpectTimingText(FormatSessionTimingLine(now - 2 * d, now + 5 * s, now), L"created 2d", "timing: an activity stamp in the future reads as 0 and is left out");
    ExpectTimingText(FormatSessionTimingLine(now - 2 * d, now - 1 * s, now), L"created 2d, active 1s ago", "timing: activity 1 s ago");
    ExpectTimingText(FormatSessionTimingLine(now - 2 * d, now - 45 * s, now), L"created 2d, active 45s ago", "timing: activity 45 s ago");
    ExpectTimingText(FormatSessionTimingLine(now - 2 * d, now - 1 * m, now), L"created 2d, active 1m ago", "timing: a zero second count is left out -> \"1m\"");
    ExpectTimingText(FormatSessionTimingLine(now - 2 * d, now - (59 * m + 59 * s), now), L"created 2d, active 59m59s ago", "timing: just under an hour keeps its seconds");
    ExpectTimingText(FormatSessionTimingLine(now - 2 * d, now - (1 * h + 30 * s), now), L"created 2d, active 1h ago", "timing: from an hour on the seconds go -> \"1h\"");
    ExpectTimingText(FormatSessionTimingLine(now - 2 * d, now - (2 * h + 30 * m + 59 * s), now), L"created 2d, active 2h30m ago", "timing: hours and minutes");
    ExpectTimingText(FormatSessionTimingLine(now - 9 * d, now - (3 * d + 2 * h + 15 * m), now), L"created 9d, active 3d2h15m ago", "timing: days, hours and minutes");
    ExpectTimingText(FormatSessionTimingLine(now - 2 * y, now - 400 * d, now), L"created 2y, active 1y35d ago", "timing: years in the active part too");
    ExpectTimingText(FormatSessionTimingLine(now - 3 * m, now - 12 * s, now), L"created now, active 12s ago", "timing: \"created now\" with its activity");
    ExpectTimingText(FormatSessionTimingLine(now - 20 * m, now - (4 * m + 4 * s), now), L"created recently, active 4m4s ago", "timing: \"created recently\" with its activity");

    // --- unknown creation, and an activity stamp older than the creation ---
    ExpectTimingText(FormatSessionTimingLine(0, now - 10 * s, now), L"", "timing: no creation time -> no line at all (a never-prompted session)");
    ExpectTimingText(FormatSessionTimingLine(-5, now - 10 * s, now), L"", "timing: a negative creation time is unknown too");
    ExpectTimingText(FormatSessionTimingLine(now - 3 * h, now - 5 * h, now), L"created 3h, active 3h ago",
                     "timing: activity before the creation is raised to the creation (the old line's clamp)");

    // --- the units, swept: 'm' only ever means minutes, the created span never shows minutes or seconds, the
    //     active span never shows seconds from an hour on, and neither span is ever empty where a value is due ---
    {
        size_t createdBad = 0;
        size_t activeBad = 0;
        size_t lineBad = 0;
        size_t cases = 0;
        for (int64_t age = 0; age < 3 * y; age += 7919 * s + 13) // a prime stride: lands on every unit mix
        {
            ++cases;
            const std::wstring created = FormatCreatedSpan(age);
            if (age >= kCreatedRecentlyMs)
            {
                // A number: digits and y / d / h only, never empty.
                const bool ok = !created.empty() && created.find_first_not_of(L"0123456789ydh") == std::wstring::npos;
                createdBad += ok ? 0 : 1;
            }
            else
            {
                createdBad += (created == (age < kCreatedNowMs ? L"now" : L"recently")) ? 0 : 1;
            }
            const std::wstring active = FormatActiveAgoSpan(age);
            if (age < kTimingMsPerSecond)
            {
                activeBad += active.empty() ? 0 : 1;
            }
            else
            {
                const bool allowedChars = active.find_first_not_of(L"0123456789ydhms") == std::wstring::npos;
                const bool secondsOk = age < kTimingMsPerHour || active.find(L's') == std::wstring::npos;
                activeBad += (!active.empty() && allowedChars && secondsOk) ? 0 : 1;
            }
            const std::wstring line = FormatSessionTimingLine(now - age, now - age / 2, now);
            lineBad += (line.rfind(L"created ", 0) == 0) ? 0 : 1;
        }
        CHECK(cases > 10000, "timing sweep: covered more than 10000 ages across 3 years");
        CHECK(createdBad == 0, "timing sweep: the created span is \"now\" / \"recently\" under an hour, else only y / d / h - never minutes or seconds");
        CHECK(activeBad == 0, "timing sweep: the active span is empty under a second, else y / d / h / m (+ s only under an hour), never empty");
        CHECK(lineBad == 0, "timing sweep: every line with a creation time starts \"created \"");
    }
}

namespace
{
    // One placement case: checks all four results and prints what came back when any of them differs, so a failing
    // case names its numbers instead of only its label.
    //   got   - the placement under test.
    //   left  - the expected left edge.
    //   top   - the expected top edge.
    //   right - the expected towardRight.
    //   down  - the expected towardDown.
    //   what  - the case's label (the CHECK message).
    void ExpectCardPlacement(const PointerCardPlacement& got, double left, double top, bool right, bool down, const char* what)
    {
        const bool ok = std::fabs(got.left - left) < 1e-9 && std::fabs(got.top - top) < 1e-9 && got.towardRight == right && got.towardDown == down;
        if (!ok)
        {
            std::wprintf(L"    got left=%g top=%g right=%d down=%d, want left=%g top=%g right=%d down=%d\n",
                         got.left,
                         got.top,
                         got.towardRight ? 1 : 0,
                         got.towardDown ? 1 : 0,
                         left,
                         top,
                         right ? 1 : 0,
                         down ? 1 : 0);
        }
        CHECK(ok, what);
    }

    // One axis of the sweep's invariants: a card that fits lands inside [margin, area - margin - size] and, when its
    // unclamped position is inside that band too, sits exactly `gap` away from the click; a card that doesn't fit is
    // pinned to the near margin.
    //   start      - the placed edge (left / top).
    //   size       - the card's extent on the axis.
    //   area       - the window's extent on the axis (measured, > 0).
    //   click      - the click coordinate.
    //   forward    - the direction the placement took (right / down).
    //   outside    - incremented for a placement outside the band (or not pinned when too large).
    //   notAtClick - incremented for an unclamped placement that is not gap away from the click.
    void CheckCardAxis(double start, double size, double area, double click, bool forward, size_t& outside, size_t& notAtClick)
    {
        const double lo = kPointerCardMarginDips;
        const double hi = area - kPointerCardMarginDips - size;
        if (hi < lo)
        {
            outside += std::fabs(start - lo) < 1e-9 ? 0 : 1; // too large: pinned to the near margin
            return;
        }
        outside += (start >= lo - 1e-9 && start <= hi + 1e-9) ? 0 : 1;
        const double unclamped = forward ? (click + kPointerCardGapDips) : (click - kPointerCardGapDips - size);
        if (unclamped >= lo && unclamped <= hi)
        {
            notAtClick += std::fabs(start - unclamped) < 1e-9 ? 0 : 1; // inside the window: exactly at the click
        }
    }
}

// Where the side panel's "+" launcher card opens (AgentMaster/PointerCardPlacement.h): "cornered to the cursor" and
// extending toward the window's center, the user's tooltip-like rule (2026-10-06), kept inside the window.
void TestPointerCardPlacement()
{
    std::wprintf(L"\n[TestPointerCardPlacement]\n");
    const double nan = std::nan("");
    const double inf = HUGE_VAL;

    // --- the four quadrants of a 1600 x 900 window, a 600 x 60 card (default gap 2, margin 8) ---
    ExpectCardPlacement(PlacePointerCard(40, 60, 600, 60, 1600, 900), 42, 62, true, true,
                        "card placement: a click near the top-left corner opens down-right, the corner just past the click");
    ExpectCardPlacement(PlacePointerCard(1560, 60, 600, 60, 1600, 900), 958, 62, false, true,
                        "card placement: near the top-right corner it opens down-left (the card's RIGHT edge at the click)");
    ExpectCardPlacement(PlacePointerCard(40, 880, 600, 60, 1600, 900), 42, 818, true, false,
                        "card placement: near the bottom-left corner it opens up-right (the card's BOTTOM edge at the click)");
    ExpectCardPlacement(PlacePointerCard(1560, 880, 600, 60, 1600, 900), 958, 818, false, false,
                        "card placement: near the bottom-right corner it opens up-left");

    // --- the middle line counts as the left / top half ---
    ExpectCardPlacement(PlacePointerCard(800, 450, 600, 60, 1600, 900), 802, 452, true, true,
                        "card placement: a click exactly on the center lines extends right and down");
    ExpectCardPlacement(PlacePointerCard(800.5, 450.5, 600, 60, 1600, 900), 198.5, 388.5, false, false,
                        "card placement: half a DIP past the center lines flips both axes");

    // --- the clamp: an edge the card would cross stops at the margin ---
    ExpectCardPlacement(PlacePointerCard(300, 40, 800, 60, 1000, 900), 192, 42, true, true,
                        "card placement: a rightward card that would cross the right edge stops 8 DIP inside it");
    ExpectCardPlacement(PlacePointerCard(700, 40, 800, 60, 1000, 900), 8, 42, false, true,
                        "card placement: a leftward card that would cross the left edge stops 8 DIP inside it");
    ExpectCardPlacement(PlacePointerCard(40, 500, 300, 700, 1600, 800), 42, 8, true, false,
                        "card placement: an upward card taller than the room above stops at the top margin");
    ExpectCardPlacement(PlacePointerCard(40, 300, 300, 700, 1600, 800), 42, 92, true, true,
                        "card placement: a downward card that would cross the bottom edge stops 8 DIP above it");

    // --- a card larger than the window is pinned to the near (left / top) margin, whatever the click ---
    ExpectCardPlacement(PlacePointerCard(100, 50, 1200, 60, 1000, 900), 8, 52, true, true,
                        "card placement: a card wider than the window starts at the left margin (clicked on the left)");
    ExpectCardPlacement(PlacePointerCard(900, 50, 1200, 60, 1000, 900), 8, 52, false, true,
                        "card placement: ... and when clicked on the right (its start stays visible)");
    ExpectCardPlacement(PlacePointerCard(100, 50, 984, 60, 1000, 900), 8, 52, true, true,
                        "card placement: a card exactly as wide as the window minus both margins sits at the margin");

    // --- an unmeasured window: no clamp, and no middle to flip on (forward = right / down) ---
    ExpectCardPlacement(PlacePointerCard(300, 40, 600, 60, 0, 0), 302, 42, true, true,
                        "card placement: an unmeasured window (0 x 0) is not clamped");
    ExpectCardPlacement(PlacePointerCard(5000, 4000, 600, 60, 0, 0), 5002, 4002, true, true,
                        "card placement: ... even far outside, and it extends right / down (no middle to compare with)");
    ExpectCardPlacement(PlacePointerCard(2000, 60, 600, 60, nan, -1), 2002, 62, true, true,
                        "card placement: a NaN or negative window size reads as unmeasured");

    // --- non-finite and negative inputs are neutralized (no NaN can reach a XAML offset) ---
    ExpectCardPlacement(PlacePointerCard(nan, nan, 600, 60, 1600, 900), 8, 8, true, true,
                        "card placement: a NaN click reads as (0, 0): right / down, clamped to the margins");
    ExpectCardPlacement(PlacePointerCard(inf, -inf, 600, 60, 1600, 900), 8, 8, true, true,
                        "card placement: an infinite click reads as (0, 0) too");
    ExpectCardPlacement(PlacePointerCard(40, 60, -50, nan, 1600, 900), 42, 62, true, true,
                        "card placement: a negative or NaN card size reads as 0");
    ExpectCardPlacement(PlacePointerCard(40, 60, 600, 60, 1600, 900, -5, -5), 40, 60, true, true,
                        "card placement: a negative gap and margin read as 0 (the corner exactly on the click)");
    ExpectCardPlacement(PlacePointerCard(1590, 10, 600, 60, 1600, 900, 10, 20), 980, 20, false, true,
                        "card placement: a custom gap (10) and margin (20) both apply");

    // --- a seeded sweep of the invariants ---
    {
        uint64_t seed = 0x9E3779B97F4A7C15ull;
        // splitmix64 -> [0, span): deterministic, so a failure reproduces exactly.
        const auto next = [&seed](double span) {
            seed += 0x9E3779B97F4A7C15ull;
            uint64_t z = seed;
            z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
            z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
            z ^= z >> 31;
            return span * static_cast<double>(z >> 11) / 9007199254740992.0;
        };
        size_t outside = 0; // a fitting card placed outside [margin, area - margin - size], or a too-large one not pinned
        size_t notAtClick = 0; // an unclamped card whose corner is not gap away from the click
        size_t wrongDirection = 0; // a direction that disagrees with the click's half
        size_t cases = 0;
        for (int i = 0; i < 20000; ++i)
        {
            const double aw = 200.0 + next(3000.0);
            const double ah = 150.0 + next(2000.0);
            const double cw = next(1500.0);
            const double ch = next(400.0);
            const double x = next(aw);
            const double y = next(ah);
            const auto p = PlacePointerCard(x, y, cw, ch, aw, ah);
            ++cases;
            wrongDirection += (p.towardRight == (x <= aw / 2.0) && p.towardDown == (y <= ah / 2.0)) ? 0 : 1;
            CheckCardAxis(p.left, cw, aw, x, p.towardRight, outside, notAtClick);
            CheckCardAxis(p.top, ch, ah, y, p.towardDown, outside, notAtClick);
        }
        CHECK(cases == 20000, "card placement sweep: 20000 random clicks, cards and windows");
        CHECK(wrongDirection == 0, "card placement sweep: every direction follows the click's half of the window");
        CHECK(outside == 0, "card placement sweep: a card that fits always lands inside the margins; one that doesn't is pinned to the near margin");
        CHECK(notAtClick == 0, "card placement sweep: an unclamped card always has its corner exactly gap away from the click");
    }
}

namespace
{
    // One submenu placement case: checks the three results and prints what came back when any differs, so a failing case
    // names its numbers instead of only its label (ExpectCardPlacement's rule).
    //   got     - the placement under test.
    //   left    - the expected left edge.
    //   top     - the expected top edge.
    //   onRight - the expected side.
    //   what    - the case's label (the CHECK message).
    void ExpectSubmenuPlacement(const SubmenuCardPlacement& got, double left, double top, bool onRight, const char* what)
    {
        const bool ok = std::fabs(got.left - left) < 1e-9 && std::fabs(got.top - top) < 1e-9 && got.onRight == onRight;
        if (!ok)
        {
            std::wprintf(L"    got left=%g top=%g right=%d, want left=%g top=%g right=%d\n", got.left, got.top, got.onRight ? 1 : 0, left, top, onRight ? 1 : 0);
        }
        CHECK(ok, what);
    }
}

// Where By Folder's hover submenu opens (AgentMaster/PointerCardPlacement.h PlaceSubmenuCard, SIDE_PANEL.md section 2l "The
// By Folder submenu"): beside the panel's right edge, else its left edge, else on the roomier side clamped into the window;
// its top level with the hovered row, clamped; an unmeasured window never clamped; every NaN / negative input neutralized;
// plus a seeded sweep of the invariants (inside the window, and never over the panel while a side holds the whole card).
void TestSubmenuCardPlacement()
{
    std::wprintf(L"\n[TestSubmenuCardPlacement]\n");
    const double nan = std::nan("");

    // --- the sides: a 400 x 300 submenu in a 1600 x 900 window (default gap 2, margin 8) ---
    ExpectSubmenuPlacement(PlaceSubmenuCard(100, 350, 40, 400, 300, 1600, 900), 352, 40, true,
                           "submenu placement: room on the right: beside the panel's right edge, 2 DIP off, its top as asked");
    ExpectSubmenuPlacement(PlaceSubmenuCard(1200, 1450, 40, 400, 300, 1600, 900), 798, 40, false,
                           "submenu placement: no room on the right: beside the panel's left edge");
    ExpectSubmenuPlacement(PlaceSubmenuCard(940, 1190, 40, 400, 300, 1600, 900), 1192, 40, true,
                           "submenu placement: a card ending exactly at the right margin still opens on the right");
    ExpectSubmenuPlacement(PlaceSubmenuCard(940, 1191, 40, 400, 300, 1600, 900), 538, 40, false,
                           "submenu placement: one DIP more and it opens on the left");

    // --- neither side holds the whole card: the roomier side, clamped into the window ---
    ExpectSubmenuPlacement(PlaceSubmenuCard(150, 400, 40, 400, 300, 700, 900), 292, 40, true,
                           "submenu placement: neither side fits: the roomier right side, clamped 8 DIP inside the right edge");
    ExpectSubmenuPlacement(PlaceSubmenuCard(300, 550, 40, 400, 300, 700, 900), 8, 40, false,
                           "submenu placement: neither side fits: the roomier left side, clamped to the left margin");
    ExpectSubmenuPlacement(PlaceSubmenuCard(100, 350, 40, 900, 300, 600, 900), 8, 40, true,
                           "submenu placement: a card wider than the window is pinned to the left margin (its start stays visible)");
    ExpectSubmenuPlacement(PlaceSubmenuCard(995, 1245, 40, 400, 300, 1000, 900), 592, 40, false,
                           "submenu placement: a panel reaching past the right edge: the left side would end 1 DIP too far right, so it is clamped");

    // --- vertically: level with the row, clamped ---
    ExpectSubmenuPlacement(PlaceSubmenuCard(100, 350, 800, 400, 300, 1600, 900), 352, 592, true,
                           "submenu placement: a row near the bottom: the card rises to stay 8 DIP above the bottom edge");
    ExpectSubmenuPlacement(PlaceSubmenuCard(100, 350, -20, 400, 300, 1600, 900), 352, 8, true,
                           "submenu placement: a top above the window is clamped to the top margin");
    ExpectSubmenuPlacement(PlaceSubmenuCard(100, 350, 300, 400, 1000, 1600, 900), 352, 8, true,
                           "submenu placement: a card taller than the window is pinned to the top margin");

    // --- an unmeasured window: no clamp, the right side ---
    ExpectSubmenuPlacement(PlaceSubmenuCard(1200, 1450, 5000, 400, 300, 0, 0), 1452, 5000, true,
                           "submenu placement: an unmeasured window (0 x 0) is not clamped and opens on the right");
    ExpectSubmenuPlacement(PlaceSubmenuCard(1200, 1450, 40, 400, 300, nan, -1), 1452, 40, true,
                           "submenu placement: a NaN or negative window size reads as unmeasured");

    // --- non-finite and negative inputs are neutralized (no NaN can reach a XAML offset) ---
    ExpectSubmenuPlacement(PlaceSubmenuCard(nan, nan, nan, 400, 300, 1600, 900), 8, 8, true,
                           "submenu placement: a NaN parent and top read as 0 (the card's left edge, 2 DIP off, is inside the margin: clamped to it)");
    ExpectSubmenuPlacement(PlaceSubmenuCard(350, 100, 40, 400, 300, 1600, 900), 352, 40, true,
                           "submenu placement: a parent whose right edge lies left of its left edge reads as a parent of no width");
    ExpectSubmenuPlacement(PlaceSubmenuCard(100, 350, 40, -5, nan, 1600, 900), 352, 40, true,
                           "submenu placement: a negative or NaN card size reads as 0");
    ExpectSubmenuPlacement(PlaceSubmenuCard(100, 350, 40, 400, 300, 1600, 900, -5, -5), 350, 40, true,
                           "submenu placement: a negative gap and margin read as 0 (the card touching the panel)");
    ExpectSubmenuPlacement(PlaceSubmenuCard(1180, 1400, 10, 400, 300, 1600, 900, 6, 20), 774, 20, false,
                           "submenu placement: a custom gap (6) and margin (20) both apply");

    // --- a seeded sweep of the invariants ---
    {
        uint64_t seed = 0xD1B54A32D192ED03ull;
        // splitmix64 -> [0, span): deterministic, so a failure reproduces exactly.
        const auto next = [&seed](double span) {
            seed += 0x9E3779B97F4A7C15ull;
            uint64_t z = seed;
            z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
            z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
            z ^= z >> 31;
            return span * static_cast<double>(z >> 11) / 9007199254740992.0;
        };
        const double m = kPointerCardMarginDips;
        const double g = kPointerCardGapDips;
        size_t outside = 0; // a card that fits the window placed outside [margin, area - margin - size], or one too large not pinned
        size_t overParent = 0; // a card over the panel although one side holds it whole
        size_t notPreferred = 0; // a card on the left although the right side holds it, or not exactly gap off the side it took
        size_t cases = 0;
        for (int i = 0; i < 20000; ++i)
        {
            const double aw = 300.0 + next(3000.0);
            const double ah = 200.0 + next(1600.0);
            const double pw = 50.0 + next(400.0);
            const double pl = next(aw);
            const double pr = pl + pw;
            const double w = next(900.0);
            const double h = next(700.0);
            const double t = next(ah * 1.2) - ah * 0.1;
            const auto p = PlaceSubmenuCard(pl, pr, t, w, h, aw, ah);
            ++cases;
            const auto axisOk = [&](double start, double size, double area) {
                const double hi = area - m - size;
                return hi < m ? std::fabs(start - m) < 1e-9 : (start >= m - 1e-9 && start <= hi + 1e-9);
            };
            outside += (axisOk(p.left, w, aw) && axisOk(p.top, h, ah)) ? 0 : 1;
            // A side holds the card when the whole card lies inside the margins there (the parent may reach past the right
            // edge in this sweep: pl is anywhere in the window and pw is added to it).
            const bool fitsRight = pr + g >= m && pr + g + w <= aw - m;
            const bool fitsLeft = pl - g - w >= m && pl - g <= aw - m;
            if (fitsRight || fitsLeft)
            {
                overParent += (p.left >= pr + g - 1e-9 || p.left + w <= pl - g + 1e-9) ? 0 : 1;
                const bool expectRight = fitsRight;
                const double expectLeft = expectRight ? pr + g : pl - g - w;
                notPreferred += (p.onRight == expectRight && std::fabs(p.left - expectLeft) < 1e-9) ? 0 : 1;
            }
        }
        CHECK(cases == 20000, "submenu placement sweep: 20000 random panels, cards, rows and windows");
        CHECK(outside == 0, "submenu placement sweep: a card that fits the window always lands inside its margins; one that doesn't is pinned to the near margin");
        CHECK(overParent == 0, "submenu placement sweep: while a side holds the whole card, it never covers the panel");
        CHECK(notPreferred == 0, "submenu placement sweep: the right side whenever it holds the card, else the left, each exactly gap off the panel");
    }
}

namespace
{
    // One row-range case: checks both ends and prints what came back when they differ, so a failing case names its
    // numbers instead of only its label.
    //   got   - the range under test.
    //   first - the expected first row.
    //   last  - the expected one-past-the-last row.
    //   what  - the case's label (the CHECK message).
    void ExpectRows(const RowRange& got, size_t first, size_t last, const char* what)
    {
        const bool ok = got.first == first && got.last == last;
        if (!ok)
        {
            std::wprintf(L"    got [%zu, %zu), want [%zu, %zu)\n", got.first, got.last, first, last);
        }
        CHECK(ok, what);
    }

    // A deterministic random source for the sweeps (splitmix64), so a failure reproduces exactly from its seed.
    struct SweepRandom
    {
        uint64_t state;

        // A double in [0, span) (0 for span <= 0). Never throws.
        //   span    - the upper bound (exclusive).
        //   returns - the next value.
        double Next(double span) noexcept
        {
            state += 0x9E3779B97F4A7C15ull;
            uint64_t z = state;
            z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
            z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
            z ^= z >> 31;
            return span > 0.0 ? span * static_cast<double>(z >> 11) / 9007199254740992.0 : 0.0;
        }

        // An index in [0, count) (0 for count 0). The product can round up to `count` exactly for 1 draw in 2^53, so
        // the result is clamped. Never throws.
        //   count   - the number of indexes.
        //   returns - the next index.
        size_t NextIndex(size_t count) noexcept
        {
            if (count == 0)
            {
                return 0;
            }
            return (std::min)(count - 1, static_cast<size_t>(Next(static_cast<double>(count))));
        }
    };
}

// Which rows of the side panel's VIRTUALIZED card list get cards (AgentMaster/VirtualListWindow.h, SIDE_PANEL.md section
// 2f). The named cases use the release's GLOBAL list where it matters: 706 rows of 60 DIPs under a 600-DIP viewport,
// so the NEAR margin is 300 DIPs (5 rows) and the FAR margin 600 DIPs (10 rows) on each side.
void TestVirtualListWindow()
{
    std::wprintf(L"\n[TestVirtualListWindow]\n");
    const double nan = std::nan("");
    const double inf = HUGE_VAL;

    // --- RowRange: half-open [first, last) ---
    {
        const RowRange r{ 3, 7 };
        const RowRange inverted{ 7, 3 };
        const RowRange none{};
        CHECK(r.Size() == 4 && !r.Empty(), "row range: [3, 7) holds 4 rows");
        CHECK(inverted.Size() == 0 && inverted.Empty() && RowRange{}.Empty(), "row range: an inverted or default range is empty, size 0");
        CHECK(r.Contains(3) && r.Contains(6) && !r.Contains(7) && !r.Contains(2), "row range: Contains is half-open");
        CHECK(r.Covers(RowRange{ 4, 6 }) && r.Covers(r), "row range: a range covers its sub-ranges and itself");
        CHECK(!r.Covers(RowRange{ 2, 6 }) && !r.Covers(RowRange{ 4, 8 }), "row range: a range does not cover one that sticks out on either side");
        CHECK(r.Covers(none) && r.Covers(RowRange{ 9, 9 }) && none.Covers(none), "row range: an empty range is covered by any range (no row must exist)");
        CHECK(!none.Covers(RowRange{ 0, 1 }), "row range: an empty range covers no row");
        const RowRange same{ 3, 7 };
        const RowRange longer{ 3, 8 };
        CHECK(r == same && !(r == longer), "row range: equality compares both ends");
    }

    // --- RowsInSpan: the rows with any part inside [top, bottom), clamped to the list ---
    ExpectRows(RowsInSpan(706, 60, 0, 60), 0, 1, "span: [0, 60) is row 0 alone");
    ExpectRows(RowsInSpan(706, 60, 60, 120), 1, 2, "span: [60, 120) is row 1 alone - the row starting at 120 is outside (half-open)");
    ExpectRows(RowsInSpan(706, 60, 59.9, 60.1), 0, 2, "span: a span across a row boundary touches both rows");
    ExpectRows(RowsInSpan(706, 60, -100, 100), 0, 2, "span: a span starting above the content is clamped to row 0");
    ExpectRows(RowsInSpan(706, 60, 42000, 99999), 700, 706, "span: a span running past the end is clamped to the last row");
    CHECK(RowsInSpan(706, 60, -500, -100).Empty(), "span: a span above the content holds no row");
    CHECK(RowsInSpan(706, 60, 50000, 60000).Empty(), "span: a span below the content holds no row");
    CHECK(RowsInSpan(706, 60, 100, 100).Empty() && RowsInSpan(706, 60, 100, 50).Empty(), "span: an empty or inverted span holds no row");
    CHECK(RowsInSpan(0, 60, 0, 600).Empty(), "span: an empty list has no rows");
    ExpectRows(RowsInSpan(706, 0, 0, 10), 0, 10, "span: a zero stride counts as 1 DIP");
    ExpectRows(RowsInSpan(706, nan, 0, 10), 0, 10, "span: a NaN stride counts as 1 DIP");
    ExpectRows(RowsInSpan(706, -60, 0, 10), 0, 10, "span: a negative stride counts as 1 DIP");
    CHECK(RowsInSpan(706, 60, nan, 600).Empty() && RowsInSpan(706, 60, 0, inf).Empty() && RowsInSpan(706, 60, -inf, 600).Empty(),
          "span: a non-finite edge holds no row");

    // --- ClampViewTop: [0, count * stride - viewHeight] ---
    CHECK(ClampViewTop(706, 60, 1234.5, 600) == 1234.5, "clamp: an offset inside the content is kept");
    CHECK(ClampViewTop(706, 60, 50000, 600) == 41760, "clamp: an offset past the end is clamped to the last full viewport (42360 - 600)");
    CHECK(ClampViewTop(706, 60, -10, 600) == 0 && ClampViewTop(706, 60, nan, 600) == 0, "clamp: a negative or NaN offset reads as 0");
    CHECK(ClampViewTop(5, 60, 100, 600) == 0, "clamp: a list shorter than its viewport cannot scroll");
    CHECK(ClampViewTop(706, 60, 50000, 0) == 41640, "clamp: a viewport with no height yet counts as 720 DIPs (42360 - 720)");

    // --- WidenedViewportRows: the building block of NEAR and FAR ---
    ExpectRows(WidenedViewportRows(706, 60, 6000, 600, 0, 0), 100, 110, "widened: no margin = the visible rows 100..109");
    ExpectRows(WidenedViewportRows(706, 60, 6000, 600, kVirtualRowsNearViewports, kVirtualRowsNearMinRows), 95, 115,
               "widened: NEAR adds half a viewport (300 DIPs = 5 rows) on each side");
    ExpectRows(WidenedViewportRows(706, 60, 6000, 600, kVirtualRowsFarViewports, kVirtualRowsFarMinRows), 90, 120,
               "widened: FAR adds a viewport (600 DIPs = 10 rows) on each side");
    ExpectRows(WidenedViewportRows(706, 60, 6000, 100, kVirtualRowsNearViewports, kVirtualRowsNearMinRows), 96, 106,
               "widened: under a short viewport NEAR is 4 rows on each side, not half a viewport");
    ExpectRows(WidenedViewportRows(706, 60, 6000, 100, kVirtualRowsFarViewports, kVirtualRowsFarMinRows), 92, 110,
               "widened: ... and FAR 8 rows");

    // --- PlanRealizedRows: keep the range while it covers NEAR, else realize FAR ---
    const RowRange firstPlan = PlanRealizedRows(706, 60, 0, 600, RowRange{});
    ExpectRows(firstPlan, 0, 20, "plan: a list's first plan realizes FAR: the 10 visible rows + 10 below");
    CHECK(PlanRealizedRows(706, 60, 300, 600, firstPlan) == firstPlan, "plan: half a viewport down, the range still covers NEAR - kept");
    ExpectRows(PlanRealizedRows(706, 60, 301, 600, firstPlan), 0, 26, "plan: one DIP further NEAR needs row 20 - the new viewport's FAR rows");
    ExpectRows(PlanRealizedRows(706, 60, 361, 600, firstPlan), 0, 27, "plan: ... at 361 DIPs FAR reaches row 26");
    const RowRange middle = PlanRealizedRows(706, 60, 6000, 600, firstPlan);
    ExpectRows(middle, 90, 120, "plan: a jump to row 100 replaces the range with that viewport's FAR rows");
    CHECK(PlanRealizedRows(706, 60, 5700, 600, middle) == middle && PlanRealizedRows(706, 60, 6300, 600, middle) == middle,
          "plan: a fresh range survives half a viewport of scrolling either way");
    CHECK(!(PlanRealizedRows(706, 60, 5699, 600, middle) == middle) && !(PlanRealizedRows(706, 60, 6301, 600, middle) == middle),
          "plan: ... and not one DIP more");
    CHECK(PlanRealizedRows(706, 60, 6000, 600, middle) == middle, "plan: a plan is a fixed point - planning again for the same viewport changes nothing");
    ExpectRows(PlanRealizedRows(706, 60, 6000, 600, RowRange{ 0, 706 }), 90, 120, "plan: a range much larger than FAR (every row) is trimmed back to FAR");
    ExpectRows(PlanRealizedRows(706, 60, 6000, 600, RowRange{ 75, 135 }), 75, 135, "plan: a range exactly twice FAR's size is kept");
    ExpectRows(PlanRealizedRows(706, 60, 6000, 600, RowRange{ 75, 136 }), 90, 120, "plan: ... one row more and it is trimmed");
    ExpectRows(PlanRealizedRows(10, 60, 0, 600, RowRange{ 0, 50 }), 0, 10, "plan: a range past the end of a list that shrank is clamped to it");
    ExpectRows(PlanRealizedRows(100, 60, 30000, 600, RowRange{}), 80, 100,
               "plan: an offset the shrunk content no longer allows plans from the clamped one (the last viewport, rows 90..99, + 10 above)");
    CHECK(PlanRealizedRows(0, 60, 0, 600, RowRange{ 3, 9 }).Empty(), "plan: an empty list realizes nothing");
    ExpectRows(PlanRealizedRows(706, 60, 0, 0, RowRange{}), 0, 24, "plan: a viewport with no height yet counts as 720 DIPs (12 rows + 12 below)");
    ExpectRows(PlanRealizedRows(706, 60, 0, nan, RowRange{}), 0, 24, "plan: ... so does a NaN height");
    ExpectRows(PlanRealizedRows(5, 60, 0, 600, RowRange{}), 0, 5, "plan: a list shorter than its viewport realizes every row");

    // --- RowsAroundRow: the reveal of a card whose row has none ---
    const RowRange around = RowsAroundRow(706, 60, 500, 600);
    ExpectRows(around, 481, 520, "reveal: row 500 realizes both viewports a minimum scroll can end in (rows 491..509) + FAR (10 rows) on each side");
    CHECK(PlanRealizedRows(706, 60, 29460, 600, around) == around, "reveal: scrolled from above (row 500 at the bottom edge), the plan keeps the range - no second pass");
    CHECK(PlanRealizedRows(706, 60, 30000, 600, around) == around, "reveal: scrolled from below (row 500 at the top edge), the plan keeps it too");
    ExpectRows(RowsAroundRow(706, 60, 0, 600), 0, 20, "reveal: the first row's range is clamped at the top");
    const RowRange lastRow = RowsAroundRow(706, 60, 705, 600);
    ExpectRows(lastRow, 686, 706, "reveal: the last row's range is clamped at the end");
    CHECK(PlanRealizedRows(706, 60, 41760, 600, lastRow) == lastRow, "reveal: ... and the plan at the end of the list keeps it");
    CHECK(RowsAroundRow(706, 60, 706, 600).Empty() && RowsAroundRow(0, 60, 0, 600).Empty(), "reveal: a row past the end gives no range");
    CHECK(RowsAroundRow(706, 60, 300, 0).Contains(300) && RowsAroundRow(706, nan, 300, nan).Contains(300),
          "reveal: the range holds the row whatever the stride and viewport read");

    // --- SpacersFor: the content is count * stride tall whatever is realized ---
    {
        const auto spacers = SpacersFor(706, 60, around);
        CHECK(spacers.top == 28860 && spacers.bottom == 11160, "spacers: rows 481..519 realized = 481 rows above (28860 DIPs) and 186 below (11160)");
        CHECK(spacers.top + static_cast<double>(around.Size()) * 60.0 + spacers.bottom == 706 * 60.0, "spacers: ... the two and the realized rows make the whole list");
        const auto nothing = SpacersFor(706, 60, RowRange{});
        CHECK(nothing.top == 0 && nothing.bottom == 42360, "spacers: nothing realized = one bottom spacer as tall as the list");
        const auto past = SpacersFor(10, 60, RowRange{ 50, 60 });
        CHECK(past.top == 600 && past.bottom == 0, "spacers: a range past the end of a shrunk list is clamped (every row in the top spacer)");
        const auto badStride = SpacersFor(706, nan, RowRange{ 0, 1 });
        CHECK(badStride.top == 0 && badStride.bottom == 705, "spacers: a NaN stride counts as 1 DIP");
    }

    // --- MedianRowHeight / StrideChanged: a stride one card cannot move ---
    CHECK(MedianRowHeight({}, 57.5) == 57.5, "stride: no measurement returns the fallback");
    CHECK(MedianRowHeight({ 60.0 }, 0) == 60.0, "stride: one measurement is the stride");
    CHECK(MedianRowHeight({ 62.0, 58.0, 60.0 }, 0) == 60.0, "stride: the middle of three");
    CHECK(MedianRowHeight({ 60.0, 60.0, 60.0, 120.0 }, 0) == 60.0, "stride: one taller card (an emoji title from a fallback font) does not move it");
    CHECK(MedianRowHeight({ 60.0, 62.0 }, 0) == 62.0, "stride: an even count takes the upper middle value");
    CHECK(MedianRowHeight({ nan, -5.0, 0.0, inf, 61.0 }, 0) == 61.0, "stride: NaN, infinite, negative and zero heights (cards not laid out yet) are ignored");
    CHECK(MedianRowHeight({ nan, 0.0 }, 57.5) == 57.5, "stride: only unusable heights return the fallback");
    CHECK(!StrideChanged(60.0, 60.0) && !StrideChanged(60.0, 60.04), "stride: rounding noise (under 0.05 DIP) is no change");
    CHECK(StrideChanged(60.0, 60.06) && StrideChanged(60.0, 59.9) && StrideChanged(60.0, 75.0), "stride: a real change in either direction is one");

    // --- a seeded sweep of the reveal: wherever the minimum scroll ends, the range covers that viewport and the plan
    //     made there keeps it (the reveal never needs a second realize pass) ---
    {
        SweepRandom random{ 0xD1B54A32D192ED03ull };
        size_t missingRow = 0; // a range without its own row
        size_t uncovered = 0; // a viewport after the minimum scroll with a row outside the range
        size_t secondPass = 0; // a plan at that viewport that differs from the range
        size_t cases = 0;
        for (int i = 0; i < 20000; ++i)
        {
            const size_t count = 1 + random.NextIndex(2000);
            const double stride = 20.0 + random.Next(150.0);
            const double height = 50.0 + random.Next(2000.0);
            const size_t row = random.NextIndex(count);
            const double maxTop = (std::max)(0.0, static_cast<double>(count) * stride - height);
            const double viewTop = random.Next(maxTop);
            const RowRange range = RowsAroundRow(count, stride, row, height);
            missingRow += range.Contains(row) ? 0 : 1;
            // The minimum scroll that shows the whole row (StartBringIntoView with default options), clamped like the
            // ScrollViewer clamps it.
            const double rowTop = static_cast<double>(row) * stride;
            double top = viewTop;
            if (rowTop < viewTop)
            {
                top = rowTop; // the row above the viewport: it ends at the top edge
            }
            else if (rowTop + stride > viewTop + height)
            {
                top = rowTop + stride - height; // below: at the bottom edge
            }
            top = std::clamp(top, 0.0, maxTop);
            uncovered += range.Covers(RowsInSpan(count, stride, top, top + height)) ? 0 : 1;
            secondPass += PlanRealizedRows(count, stride, top, height, range) == range ? 0 : 1;
            ++cases;
        }
        CHECK(cases == 20000, "reveal sweep: 20000 random lists, strides, viewports and rows");
        CHECK(missingRow == 0, "reveal sweep: every range holds its row");
        CHECK(uncovered == 0, "reveal sweep: after the minimum scroll every visible row is realized");
        CHECK(secondPass == 0, "reveal sweep: the plan at the scrolled-to viewport always keeps the range (no second pass)");
    }

    // --- a seeded scroll simulation: wheel notches, thumb jumps and panel resizes over random lists ---
    {
        SweepRandom random{ 0x2545F4914F6CDD1Dull };
        size_t outOfList = 0; // a plan with first > last or last > count
        size_t uncovered = 0; // a visible row without a card
        size_t oversized = 0; // a plan larger than the trim allows
        size_t unstable = 0; // a plan that is not a fixed point of the policy
        size_t steps = 0;
        for (int trial = 0; trial < 300; ++trial)
        {
            const size_t count = random.NextIndex(1500); // 0 rows included: the empty list
            const double stride = 30.0 + random.Next(90.0);
            double height = 100.0 + random.Next(1400.0);
            RowRange current{};
            double top = 0.0;
            for (int step = 0; step < 400; ++step)
            {
                const double pick = random.Next(1.0);
                if (pick < 0.70)
                {
                    top += (random.Next(1.0) < 0.5 ? -1.0 : 1.0) * (stride + random.Next(5.0 * stride)); // a wheel notch or a short drag
                }
                else if (pick < 0.90)
                {
                    top = random.Next(static_cast<double>(count) * stride); // a thumb jump
                }
                else
                {
                    height = 100.0 + random.Next(1400.0); // the panel resized
                }
                top = ClampViewTop(count, stride, top, height); // the ScrollViewer never leaves its extent
                const RowRange plan = PlanRealizedRows(count, stride, top, height, current);
                // (not named `far`: <windows.h> defines far / near as empty macros)
                const RowRange farRows = WidenedViewportRows(count, stride, top, height, kVirtualRowsFarViewports, kVirtualRowsFarMinRows);
                outOfList += (plan.first <= plan.last && plan.last <= count) ? 0 : 1;
                uncovered += plan.Covers(RowsInSpan(count, stride, top, top + height)) ? 0 : 1;
                oversized += plan.Size() <= kVirtualRowsTrimFactor * (std::max)(farRows.Size(), size_t{ 1 }) ? 0 : 1;
                unstable += PlanRealizedRows(count, stride, top, height, plan) == plan ? 0 : 1;
                current = plan;
                ++steps;
            }
        }
        CHECK(steps == 300 * 400, "scroll sweep: 300 random lists, 400 steps each");
        CHECK(outOfList == 0, "scroll sweep: every plan stays inside its list");
        CHECK(uncovered == 0, "scroll sweep: every visible row always has its card");
        CHECK(oversized == 0, "scroll sweep: no plan is larger than twice the FAR range");
        CHECK(unstable == 0, "scroll sweep: every plan is a fixed point (a ViewChanged at the same offset starts no pass)");
    }

    // --- one row per step, top to bottom and back: the hysteresis keeps re-plans to one per several rows ---
    {
        struct Shape
        {
            size_t count;
            double stride;
            double height;
        };
        const Shape shapes[] = {
            { 706, 60.0, 600.0 }, // the release's GLOBAL list: a re-plan every 6 rows
            { 706, 60.0, 100.0 }, // a viewport shorter than 8 rows: the 4- / 8-row margins decide (every 5 rows)
            { 706, 37.3, 913.7 }, // fractional sizes: rounding at the row boundaries
            { 2000, 45.5, 1400.0 },
            { 96, 58.25, 820.0 }, // the release's 96-tab window
        };
        size_t uncovered = 0;
        size_t tooEager = 0;
        for (const auto& shape : shapes)
        {
            const double maxTop = (std::max)(0.0, static_cast<double>(shape.count) * shape.stride - shape.height);
            RowRange current = PlanRealizedRows(shape.count, shape.stride, 0.0, shape.height, RowRange{});
            size_t replans = 0;
            size_t moves = 0;
            const auto stepTo = [&](double top) {
                const RowRange plan = PlanRealizedRows(shape.count, shape.stride, top, shape.height, current);
                replans += plan == current ? 0 : 1;
                uncovered += plan.Covers(RowsInSpan(shape.count, shape.stride, top, top + shape.height)) ? 0 : 1;
                current = plan;
                ++moves;
            };
            for (double top = shape.stride; top < maxTop; top += shape.stride)
            {
                stepTo(top);
            }
            stepTo(maxTop);
            for (double top = maxTop - shape.stride; top > 0.0; top -= shape.stride)
            {
                stepTo(top);
            }
            stepTo(0.0);
            // The FAR margin exceeds the NEAR one by at least 4 rows, so a fresh range lasts at least 4 one-row steps in
            // either direction.
            if (replans > moves / 4 + 2)
            {
                ++tooEager;
                std::wprintf(L"    %zu rows of %g DIPs under %g: %zu re-plans over %zu one-row steps\n", shape.count, shape.stride, shape.height, replans, moves);
            }
        }
        CHECK(uncovered == 0, "row-by-row: every visible row always has its card");
        CHECK(tooEager == 0, "row-by-row: a scroll of one row per step re-plans at most once per 4 rows");
    }
}

void TestStatusIconMotion()
{
    std::wprintf(L"Status icon motion (StatusIconMotion.h, SIDE_PANEL.md section 2g):\n");

    // Everything shown, on a started tab, in the live tree of a shown host, animations on: all three motions run - the
    // steady state of a card whose session has a draft, a warm cache and an unread turn.
    StatusIconMotionInputs all{};
    all.inLiveTree = true;
    all.hostShown = true;
    all.animationsEnabled = true;
    all.pendingShown = true;
    all.pendingMayPulse = true;
    all.cacheWarmShown = true;
    all.flashRingShown = true;
    {
        const auto m = DecideStatusIconMotion(all);
        CHECK(m.pendingPulse && m.cacheWarmCrown && m.flashRingBlink, "motion: everything shown in a visible icon - all three motions run");
    }

    // Nothing shown: nothing moves, however visible the icon is.
    {
        StatusIconMotionInputs none = all;
        none.pendingShown = false;
        none.cacheWarmShown = false;
        none.flashRingShown = false;
        const auto m = DecideStatusIconMotion(none);
        CHECK(!m.pendingPulse && !m.cacheWarmCrown && !m.flashRingBlink, "motion: a hidden indicator never moves");
    }

    // Out of the live tree (a card scrolled out of the realized rows, a header the strip virtualized away): nothing moves,
    // the alert included - the compositor must not animate an element nobody can see.
    {
        StatusIconMotionInputs gone = all;
        gone.inLiveTree = false;
        const auto m = DecideStatusIconMotion(gone);
        CHECK(!m.pendingPulse && !m.cacheWarmCrown && !m.flashRingBlink, "motion: out of the live tree - nothing moves, the ring included");
    }

    // A collapsed side panel: its cards stay LOADED (only the content collapses), so the host gate is what stops them.
    {
        StatusIconMotionInputs collapsed = all;
        collapsed.hostShown = false;
        const auto m = DecideStatusIconMotion(collapsed);
        CHECK(!m.pendingPulse && !m.cacheWarmCrown && !m.flashRingBlink, "motion: a hidden host (a collapsed panel) - nothing moves, though the icon is loaded");
    }

    // Windows' "Animation effects" off: the two DECORATIVE motions stand still, the ALERT keeps blinking (the timer blink
    // it replaced ran whatever the setting said, and a steady ring would read as "nothing new").
    {
        StatusIconMotionInputs still = all;
        still.animationsEnabled = false;
        const auto m = DecideStatusIconMotion(still);
        CHECK(!m.pendingPulse, "motion: animations off - the 3 dots stand still (still shown)");
        CHECK(!m.cacheWarmCrown, "motion: animations off - the crown stands still (the steady glow, no embers)");
        CHECK(m.flashRingBlink, "motion: animations off - the flash ring STILL blinks (an alert, not a decoration)");
    }

    // A dormant tab (window-restored or deactivated, its claude not started): its REMEMBERED draft shows still dots, while
    // its crown and its ring move as on any tab (a manual Mark Unread flashes a dormant tab too).
    {
        StatusIconMotionInputs dormant = all;
        dormant.pendingMayPulse = false;
        const auto m = DecideStatusIconMotion(dormant);
        CHECK(!m.pendingPulse, "motion: a dormant tab's remembered draft - still dots");
        CHECK(m.cacheWarmCrown && m.flashRingBlink, "motion: a dormant tab - the crown and the ring are unaffected by dormancy");
    }

    // The three motions are independent: each depends only on its own "shown" flag (and the shared gates).
    {
        StatusIconMotionInputs ringOnly = all;
        ringOnly.pendingShown = false;
        ringOnly.cacheWarmShown = false;
        const auto m = DecideStatusIconMotion(ringOnly);
        CHECK(!m.pendingPulse && !m.cacheWarmCrown && m.flashRingBlink, "motion: only the ring shown - only the ring blinks");
        StatusIconMotionInputs crownOnly = all;
        crownOnly.pendingShown = false;
        crownOnly.flashRingShown = false;
        const auto c = DecideStatusIconMotion(crownOnly);
        CHECK(!c.pendingPulse && c.cacheWarmCrown && !c.flashRingBlink, "motion: only the crown shown - only the crown moves");
    }

    // Exhaustive: every combination of the seven inputs against an independent statement of each motion's gates (written
    // as the conditions the tab header's _Update*Animation methods test, one by one, not as the function's expressions).
    {
        size_t cases = 0;
        size_t failures = 0;
        for (unsigned bits = 0; bits < 128; ++bits)
        {
            StatusIconMotionInputs in{};
            in.inLiveTree = (bits & 1u) != 0;
            in.hostShown = (bits & 2u) != 0;
            in.animationsEnabled = (bits & 4u) != 0;
            in.pendingShown = (bits & 8u) != 0;
            in.pendingMayPulse = (bits & 16u) != 0;
            in.cacheWarmShown = (bits & 32u) != 0;
            in.flashRingShown = (bits & 64u) != 0;
            const auto m = DecideStatusIconMotion(in);
            // _UpdatePendingAnimation: AgentPendingVisible && !AgentStatusHalfVisible (not dormant) && IsLoaded() && AgentAnimationsEnabled()
            bool pulse = in.pendingShown;
            pulse = pulse && in.pendingMayPulse;
            pulse = pulse && in.inLiveTree && in.hostShown;
            pulse = pulse && in.animationsEnabled;
            // _UpdateCacheWarmAnimation: AgentCacheWarmVisible && IsLoaded() && AgentAnimationsEnabled()
            bool crown = in.cacheWarmShown;
            crown = crown && in.inLiveTree && in.hostShown;
            crown = crown && in.animationsEnabled;
            // _UpdateFlashRingAnimation: AgentFlashRingVisible && IsLoaded() - no animation switch, no dormancy
            bool blink = in.flashRingShown;
            blink = blink && in.inLiveTree && in.hostShown;
            ++cases;
            if (m.pendingPulse != pulse || m.cacheWarmCrown != crown || m.flashRingBlink != blink)
            {
                ++failures;
                std::wprintf(L"    inputs 0x%02X: pulse %d/%d crown %d/%d blink %d/%d (got/expected)\n",
                             bits,
                             m.pendingPulse ? 1 : 0,
                             pulse ? 1 : 0,
                             m.cacheWarmCrown ? 1 : 0,
                             crown ? 1 : 0,
                             m.flashRingBlink ? 1 : 0,
                             blink ? 1 : 0);
            }
        }
        CHECK(cases == 128 && failures == 0, "motion: all 128 input combinations match the tab header's gates, one motion at a time");
    }

    // constexpr: the rule can be evaluated at compile time (a pure function of its inputs, nothing else).
    {
        constexpr StatusIconMotionInputs kAlertOnly{ true, true, false, false, false, false, true };
        constexpr StatusIconMotion kAlertMotion = DecideStatusIconMotion(kAlertOnly);
        static_assert(kAlertMotion.flashRingBlink && !kAlertMotion.pendingPulse && !kAlertMotion.cacheWarmCrown,
                      "the flash ring blinks with animations off; nothing else is shown");
        CHECK(kAlertMotion.flashRingBlink, "motion: the rule is constexpr (evaluated at compile time)");
    }
}

namespace
{
    // A conversation state as the agent's events carry it: the shown flag, the ids and the index-aligned whys.
    SessionSearchSnapshot AiConversation(bool busy, bool hasShown, std::vector<std::wstring> ids, std::vector<std::wstring> whys)
    {
        SessionSearchSnapshot s;
        s.busy = busy;
        s.hasShown = hasShown;
        s.shownIds = std::move(ids);
        s.shownReasons = std::move(whys);
        return s;
    }

    // A small model of the side panel's AI view: the list it shows and how many times it replaced it. apply() is
    // TerminalPage::_OnSidePanelAiEvent's list half, reduced to its data: the step, the comparison, then the adoption that
    // _SidePanelAiAdoptSnapshot performs (the flag, the ids, a why per id that has one).
    struct AiListView
    {
        bool hasShown = false;
        std::vector<std::wstring> ids;
        std::unordered_map<std::wstring, std::wstring> whys;
        int replacements = 0; // list changes the user saw (each a rebuild of the cards)

        void Adopt(const SessionSearchSnapshot& s)
        {
            hasShown = s.hasShown;
            ids = s.hasShown ? s.shownIds : std::vector<std::wstring>{};
            whys.clear();
            for (size_t i = 0; i < ids.size() && i < s.shownReasons.size(); ++i)
            {
                if (!s.shownReasons[i].empty())
                {
                    whys.insert_or_assign(ids[i], s.shownReasons[i]);
                }
            }
            ++replacements;
        }

        void Apply(SessionSearchEventKind kind, const SessionSearchSnapshot& s)
        {
            switch (SidePanelAiListStepFor(kind, s.busy))
            {
            case SidePanelAiListStep::AdoptNow:
                Adopt(s);
                break;
            case SidePanelAiListStep::AdoptIfChanged:
                if (SidePanelAiListDiffers(hasShown, ids, whys, s))
                {
                    Adopt(s);
                }
                break;
            case SidePanelAiListStep::Keep:
            default:
                break;
            }
        }
    };
}

void TestSidePanelAiList()
{
    std::wprintf(L"Side panel AI list (SidePanelAiList.h, SIDE_PANEL.md section 2h):\n");
    using Kind = SessionSearchEventKind;
    using Step = SidePanelAiListStep;

    // The step of every kind, running or not.
    {
        CHECK(SidePanelAiListStepFor(Kind::Candidates, true) == Step::Keep, "ai list: a running search's candidates leave the list alone");
        CHECK(SidePanelAiListStepFor(Kind::Candidates, false) == Step::Keep, "ai list: candidates are never drawn, even with nothing running");
        CHECK(SidePanelAiListStepFor(Kind::Shown, true) == Step::Keep, "ai list: a show while its request runs is held (the model may show again)");
        CHECK(SidePanelAiListStepFor(Kind::Shown, false) == Step::AdoptIfChanged, "ai list: a show with nothing running is final at once");
        bool endsAdopt = true;
        bool resetsAdopt = true;
        bool stripOnlyKeeps = true;
        for (const bool busy : { false, true })
        {
            endsAdopt = endsAdopt && SidePanelAiListStepFor(Kind::Answer, busy) == Step::AdoptIfChanged &&
                        SidePanelAiListStepFor(Kind::Failed, busy) == Step::AdoptIfChanged;
            resetsAdopt = resetsAdopt && SidePanelAiListStepFor(Kind::Reset, busy) == Step::AdoptNow;
            for (const Kind k : { Kind::StateChanged, Kind::Asked, Kind::Searching, Kind::Compacting, Kind::Narration })
            {
                stripOnlyKeeps = stripOnlyKeeps && SidePanelAiListStepFor(k, busy) == Step::Keep;
            }
        }
        CHECK(endsAdopt, "ai list: a request's end (Answer, Failed) takes the conversation's list when it differs");
        CHECK(resetsAdopt, "ai list: a reset clears the list at once");
        CHECK(stripOnlyKeeps, "ai list: state, asked, searching, compacting and narration events change only the strip");
        // A kind the agent adds later: Keep until the rule names it (the default branch).
        CHECK(SidePanelAiListStepFor(static_cast<Kind>(250), true) == Step::Keep, "ai list: an unknown event kind changes nothing");
    }

    // The comparison that decides whether a request's end replaces the cards.
    {
        const std::unordered_map<std::wstring, std::wstring> none;
        const std::unordered_map<std::wstring, std::wstring> whyA{ { L"a", L"edited TabDrag.cpp" } };
        CHECK(!SidePanelAiListDiffers(false, {}, none, AiConversation(false, false, {}, {})), "ai list diff: no list on either side - nothing to take");
        CHECK(SidePanelAiListDiffers(false, {}, none, AiConversation(false, true, {}, {})), "ai list diff: an empty show ('nothing fits') differs from no list yet");
        CHECK(!SidePanelAiListDiffers(true, {}, none, AiConversation(false, true, {}, {})), "ai list diff: 'nothing fits' on both sides - the same");
        CHECK(SidePanelAiListDiffers(true, { L"a" }, none, AiConversation(false, false, {}, {})), "ai list diff: a list on screen against none differs");
        CHECK(!SidePanelAiListDiffers(true, { L"a", L"b" }, whyA, AiConversation(false, true, { L"a", L"b" }, { L"edited TabDrag.cpp", L"" })), "ai list diff: the same ids and whys - the same");
        CHECK(!SidePanelAiListDiffers(true, { L"a", L"b" }, whyA, AiConversation(false, true, { L"a", L"b" }, { L"edited TabDrag.cpp" })), "ai list diff: a shorter why vector reads as no why for the rest");
        CHECK(SidePanelAiListDiffers(true, { L"a", L"b" }, whyA, AiConversation(false, true, { L"b", L"a" }, { L"", L"edited TabDrag.cpp" })), "ai list diff: the same sessions in another order differ");
        CHECK(SidePanelAiListDiffers(true, { L"a", L"b" }, whyA, AiConversation(false, true, { L"a", L"b", L"c" }, { L"edited TabDrag.cpp" })), "ai list diff: one more session differs");
        CHECK(SidePanelAiListDiffers(true, { L"a", L"b" }, whyA, AiConversation(false, true, { L"a" }, { L"edited TabDrag.cpp" })), "ai list diff: one session fewer differs");
        CHECK(SidePanelAiListDiffers(true, { L"a", L"b" }, whyA, AiConversation(false, true, { L"a", L"b" }, { L"read the crash dump", L"" })), "ai list diff: a changed why differs (a show can relist the same sessions with new evidence)");
        CHECK(SidePanelAiListDiffers(true, { L"a", L"b" }, whyA, AiConversation(false, true, { L"a", L"b" }, { L"edited TabDrag.cpp", L"grep: drag" })), "ai list diff: a why added differs");
        CHECK(SidePanelAiListDiffers(true, { L"a", L"b" }, whyA, AiConversation(false, true, { L"a", L"b" }, { L"", L"" })), "ai list diff: a why dropped differs");
    }

    // Whole requests, replayed through the view's list half.
    {
        // The last answer's list is on screen: [x] with its why.
        AiListView view;
        view.Adopt(AiConversation(false, true, { L"x" }, { L"the old pick" }));
        view.replacements = 0;
        const auto old = AiConversation(true, true, { L"x" }, { L"the old pick" }); // the conversation while the next request runs, before its show
        // A request: asked, searching, candidates (twice), a show, a second show, then the answer.
        view.Apply(Kind::Asked, old);
        view.Apply(Kind::Searching, old);
        view.Apply(Kind::Candidates, old);
        view.Apply(Kind::Narration, old);
        view.Apply(Kind::Candidates, old);
        CHECK(view.replacements == 0 && view.ids == std::vector<std::wstring>{ L"x" }, "ai request: a running search's candidates leave the last answer's list on screen");
        view.Apply(Kind::Shown, AiConversation(true, true, { L"a", L"b", L"c" }, { L"w1", L"w2", L"w3" }));
        CHECK(view.replacements == 0 && view.ids == std::vector<std::wstring>{ L"x" }, "ai request: the model's first show is held while the request runs");
        view.Apply(Kind::Shown, AiConversation(true, true, { L"b" }, { L"w2 (narrowed)" }));
        view.Apply(Kind::Compacting, AiConversation(true, true, { L"b" }, { L"w2 (narrowed)" }));
        CHECK(view.replacements == 0 && view.ids == std::vector<std::wstring>{ L"x" }, "ai request: a second, narrowed show is held too");
        view.Apply(Kind::Answer, AiConversation(false, true, { L"b" }, { L"w2 (narrowed)" }));
        CHECK(view.replacements == 1, "ai request: the list changes exactly once per request - at its end");
        CHECK(view.ids == std::vector<std::wstring>{ L"b" } && view.whys.count(L"b") == 1 && view.whys.at(L"b") == L"w2 (narrowed)", "ai request: the end shows the LAST show's pick with its why");
        view.Apply(Kind::StateChanged, AiConversation(false, true, { L"b" }, { L"w2 (narrowed)" }));
        CHECK(view.replacements == 1, "ai request: an event after the end leaves the final list alone");

        // A follow-up the model answers in words, without a show: the cards stay as they are (no rebuild, no scroll jump).
        view.Apply(Kind::Asked, AiConversation(true, true, { L"b" }, { L"w2 (narrowed)" }));
        view.Apply(Kind::Candidates, AiConversation(true, true, { L"b" }, { L"w2 (narrowed)" }));
        view.Apply(Kind::Answer, AiConversation(false, true, { L"b" }, { L"w2 (narrowed)" }));
        CHECK(view.replacements == 1 && view.ids == std::vector<std::wstring>{ L"b" }, "ai request: an answer in words changes nothing on screen");

        // A request that shows, then fails (an API error after the show): the pick is the conversation's list, and it lands at
        // the failure - the request's end.
        view.Apply(Kind::Asked, AiConversation(true, true, { L"b" }, { L"w2 (narrowed)" }));
        view.Apply(Kind::Shown, AiConversation(true, true, { L"c", L"d" }, { L"w3", L"" }));
        CHECK(view.replacements == 1, "ai request: a show before a failure is held while the request runs");
        view.Apply(Kind::Failed, AiConversation(false, true, { L"c", L"d" }, { L"w3", L"" }));
        // The expected list in parentheses: CHECK is a macro, and only parentheses keep the brace list's comma inside one argument.
        CHECK(view.replacements == 2 && (view.ids == std::vector<std::wstring>{ L"c", L"d" }) && view.whys.count(L"d") == 0, "ai request: a failure after a show lands the pick (a session without a why keeps none)");

        // An empty show ("nothing fits") is a result too: it replaces the list at the end with the empty list.
        view.Apply(Kind::Asked, AiConversation(true, true, { L"c", L"d" }, { L"w3", L"" }));
        view.Apply(Kind::Shown, AiConversation(true, true, {}, {}));
        view.Apply(Kind::Answer, AiConversation(false, true, {}, {}));
        CHECK(view.replacements == 3 && view.hasShown && view.ids.empty(), "ai request: an empty show replaces the list at the end ('no session fits')");

        // A reset (the strip's crossed circle) clears at once, a request running or not.
        view.Apply(Kind::Asked, AiConversation(true, true, {}, {}));
        view.Apply(Kind::Reset, AiConversation(false, false, {}, {}));
        CHECK(view.replacements == 4 && !view.hasShown && view.ids.empty(), "ai request: a reset clears the list at once");
    }
}

namespace
{
    // One entry of an AI search conversation's record, as the harness appends it (AgentHarnessCore.h HarnessItem).
    //   kind    - what the entry is (a request, a text block, a tool call or result, a notice).
    //   turn    - the request it belongs to (0 = none).
    //   text    - its text (a request, a text block, a notice, a tool result).
    //   at      - when the harness saw it (Unix ms).
    //   isError - a notice that reports a failure.
    //   returns - the entry.
    //   throws  - std::bad_alloc only.
    HarnessItem AiCopyItem(HarnessItemKind kind, uint64_t turn, std::wstring text, int64_t at = 0, bool isError = false)
    {
        HarnessItem item;
        item.kind = kind;
        item.turn = turn;
        item.atUnixMs = at;
        item.text = std::move(text);
        item.isError = isError;
        return item;
    }

    // The fixed time formatter of the copy tests: "T<ms>", so a heading's time is known whatever this machine's time zone.
    //   ms      - the moment (Unix ms).
    //   returns - "T" and the number.
    //   throws  - std::bad_alloc only.
    std::wstring AiCopyStamp(int64_t ms)
    {
        return L"T" + std::to_wstring(ms);
    }

    // The conversation every copy test starts from: four recorded requests (1, 2, 3, 5 - request 4 was replaced before it
    // started, so the harness never recorded it), around a process notice of no turn and a compaction notice:
    //   1 - a plan, a search, then a reply of TWO text blocks;
    //   2 - a search, then a one-block reply;
    //   3 - a plan, a search, then an error notice (the turn failed);
    //   5 - a plan and a search, then nothing (stopped by Esc).
    //   returns - the record, far below the cap.
    //   throws  - std::bad_alloc only.
    HarnessRecord AiCopyRecord()
    {
        using K = HarnessItemKind;
        HarnessRecord r;
        r.items.push_back(AiCopyItem(K::Notice, 0, L"the process started"));
        r.items.push_back(AiCopyItem(K::User, 1, L"the session where I fixed the tab drag crash", 1000));
        r.items.push_back(AiCopyItem(K::Assistant, 1, L"I'll 1. search 2. read the candidates 3. show them"));
        r.items.push_back(AiCopyItem(K::ToolCall, 1, L""));
        r.items.push_back(AiCopyItem(K::ToolResult, 1, L"14 sessions"));
        r.items.push_back(AiCopyItem(K::Assistant, 1, L"Three sessions worked on the tab drag crash."));
        r.items.push_back(AiCopyItem(K::Assistant, 1, L"The fix is in \"Tab drag: pointer-owned gesture\"."));
        r.items.push_back(AiCopyItem(K::Notice, 1, L"The context was compacted: 210000 -> 30000 tokens."));
        r.items.push_back(AiCopyItem(K::User, 2, L"only the open ones", 2000));
        r.items.push_back(AiCopyItem(K::ToolCall, 2, L""));
        r.items.push_back(AiCopyItem(K::ToolResult, 2, L"1 session"));
        r.items.push_back(AiCopyItem(K::Assistant, 2, L"One of them is open."));
        r.items.push_back(AiCopyItem(K::User, 3, L"and the newest?", 3000));
        r.items.push_back(AiCopyItem(K::Assistant, 3, L"I'll check the newest first."));
        r.items.push_back(AiCopyItem(K::ToolCall, 3, L""));
        r.items.push_back(AiCopyItem(K::Notice, 3, L"Claude Code ended during the turn.", 0, true));
        r.items.push_back(AiCopyItem(K::User, 5, L"stop me", 5000));
        r.items.push_back(AiCopyItem(K::Assistant, 5, L"I'll search."));
        r.items.push_back(AiCopyItem(K::ToolCall, 5, L""));
        r.turns = 5;
        return r;
    }
}

// TestSidePanelAiCopy pins the AI strip's crossed circle and the copy button under it (AgentMaster/SidePanelAiCopy.h,
// SIDE_PANEL.md section 2h; the user's two requests of 2026-11-10) - see the file's header for the list.
void TestSidePanelAiCopy()
{
    std::wprintf(L"Side panel AI copy (SidePanelAiCopy.h, SIDE_PANEL.md section 2h):\n");

    // The box refill: what the crossed circle and the copy button write into the request box.
    {
        CHECK(SidePanelAiRefillText(L"", L"the tab drag crash") == L"the tab drag crash", "ai refill: an empty box gets the newest request back");
        CHECK(SidePanelAiRefillText(L"  \t\r\n ", L"the tab drag crash") == L"the tab drag crash", "ai refill: a box of white space counts as empty");
        CHECK(SidePanelAiRefillText(L"only the open ones", L"the tab drag crash").empty(), "ai refill: a box with words keeps them");
        CHECK(SidePanelAiRefillText(L" x ", L"the tab drag crash").empty(), "ai refill: one visible character in the box is a prompt the user typed");
        CHECK(SidePanelAiRefillText(L"", L"").empty() && SidePanelAiRefillText(L"", L" \r\n\t ").empty(), "ai refill: no request (or white space alone) writes nothing");
        CHECK(SidePanelAiRefillText(L"", L"  the  drag \r\n\r\n  crash\nfix  ") == L"the  drag crash fix", "ai refill: one line - the ends trimmed, a run of line breaks one space, the inner spaces kept");
        CHECK(SidePanelAiRefillText(L"", L"\n\nfirst\r") == L"first", "ai refill: line breaks at the ends leave no space behind");
    }

    // The fold of the record into requests and replies.
    {
        const HarnessRecord record = AiCopyRecord();
        const auto folded = SidePanelAiCopyExchanges(record, 5, L"stop me", false);
        const auto& e = folded.exchanges;
        CHECK(e.size() == 4 && e[0].turn == 1 && e[1].turn == 2 && e[2].turn == 3 && e[3].turn == 5, "ai copy fold: one exchange per recorded request, in order, the replaced request's gap kept");
        CHECK(e.size() == 4 && e[0].askedAtUnixMs == 1000 && e[3].askedAtUnixMs == 5000 && e[0].request == L"the session where I fixed the tab drag crash", "ai copy fold: a request keeps its words and its time");
        CHECK(e.size() == 4 && e[0].reply == L"Three sessions worked on the tab drag crash.\nThe fix is in \"Tab drag: pointer-owned gesture\".", "ai copy fold: the reply is the text after the last tool call, two blocks joined by a line break - the plan before the call is left out");
        CHECK(e.size() == 4 && e[1].reply == L"One of them is open." && !e[1].failed && !e[1].running, "ai copy fold: a one-block reply");
        CHECK(e.size() == 4 && e[2].failed && e[2].reply == L"Claude Code ended during the turn.", "ai copy fold: an error notice makes the turn a failure with its text as the reply (the plan is not the reply)");
        CHECK(e.size() == 4 && e[3].reply.empty() && !e[3].failed && !e[3].running, "ai copy fold: a request stopped after a tool call has no reply");
        CHECK(!folded.earlierDropped, "ai copy fold: a record below its cap never lost a request, even when it starts past request 1");

        // The newest request still runs, and the record holds it: no reply yet, whatever it wrote after its last call.
        HarnessRecord running = record;
        running.items.push_back(AiCopyItem(HarnessItemKind::User, 6, L"the one with the spinner", 6000));
        running.items.push_back(AiCopyItem(HarnessItemKind::Assistant, 6, L"Searching for the spinner"));
        const auto live = SidePanelAiCopyExchanges(running, 6, L"the one with the spinner", true);
        CHECK(live.exchanges.size() == 5 && live.exchanges[4].running && live.exchanges[4].reply.empty() && live.exchanges[4].askedAtUnixMs == 6000, "ai copy fold: a running request the record holds has no reply yet - its text so far may still be its plan");
        CHECK(live.exchanges.size() == 5 && !live.exchanges[3].running && live.exchanges[0].reply == e[0].reply, "ai copy fold: only the NEWEST request runs");
        const auto settled = SidePanelAiCopyExchanges(running, 6, L"the one with the spinner", false);
        CHECK(settled.exchanges.size() == 5 && !settled.exchanges[4].running && settled.exchanges[4].reply == L"Searching for the spinner", "ai copy fold: the same turn at rest has its last text as the reply");

        // The newest request runs, but its turn has not started in the harness yet: the snapshot's words stand in.
        const auto waiting = SidePanelAiCopyExchanges(record, 6, L"  and the spinner one?  ", true);
        CHECK(waiting.exchanges.size() == 5 && waiting.exchanges[4].turn == 6 && waiting.exchanges[4].running && waiting.exchanges[4].request == L"and the spinner one?" && waiting.exchanges[4].askedAtUnixMs == 0, "ai copy fold: a running request not recorded yet is added from the snapshot, trimmed, with no time");
        CHECK(SidePanelAiCopyExchanges(record, 6, L" ", true).exchanges.size() == 4, "ai copy fold: a running request with no words adds nothing");
        CHECK(SidePanelAiCopyExchanges(record, 6, L"never asked", false).exchanges.size() == 4, "ai copy fold: a newest request that does not run adds nothing the record lacks");
    }

    // The record's cap: only a record AT its cap can have lost requests.
    {
        using K = HarnessItemKind;
        HarnessRecord full;
        full.items.push_back(AiCopyItem(K::Assistant, 1, L"the reply of a request the cap dropped"));
        full.items.push_back(AiCopyItem(K::ToolResult, 1, L"its last tool result"));
        uint64_t turn = 2;
        while (full.items.size() < kHarnessMaxItems)
        {
            full.items.push_back(AiCopyItem(K::User, turn, L"request " + std::to_wstring(turn), static_cast<int64_t>(turn)));
            if (full.items.size() < kHarnessMaxItems)
            {
                full.items.push_back(AiCopyItem(K::Assistant, turn, L"reply " + std::to_wstring(turn)));
            }
            ++turn;
        }
        const auto capped = SidePanelAiCopyExchanges(full, turn - 1, L"", false);
        CHECK(capped.earlierDropped && !capped.exchanges.empty() && capped.exchanges.front().turn == 2, "ai copy cap: a full record that lost a request says so, and its orphaned reply is left out");
        bool orphanLeftOut = true;
        for (const auto& x : capped.exchanges)
        {
            orphanLeftOut = orphanLeftOut && x.reply != L"the reply of a request the cap dropped";
        }
        CHECK(orphanLeftOut, "ai copy cap: no exchange carries the dropped request's reply");

        HarnessRecord fullFromOne = full;
        fullFromOne.items.front() = AiCopyItem(K::User, 1, L"request 1", 1);
        fullFromOne.items[1] = AiCopyItem(K::Assistant, 1, L"reply 1");
        const auto whole = SidePanelAiCopyExchanges(fullFromOne, turn - 1, L"", false);
        CHECK(!whole.earlierDropped && whole.exchanges.front().turn == 1, "ai copy cap: a full record that still starts at request 1 lost nothing");

        HarnessRecord fromTwo;
        fromTwo.items.push_back(AiCopyItem(K::User, 2, L"request 2", 2));
        CHECK(!SidePanelAiCopyExchanges(fromTwo, 2, L"", false).earlierDropped, "ai copy cap: below the cap, starting at request 2 (request 1 replaced) is never blamed on the cap");
    }

    // The whole text of a known conversation, byte for byte (the user's approved layout of 2026-11-10).
    {
        SidePanelAiCopyContent content;
        content.conversation = SidePanelAiCopyExchanges(AiCopyRecord(), 5, L"stop me", false);
        content.hasShown = true;
        SidePanelAiCopyListRow open;
        open.id = L"7d1f0c2a-5b3e-4c1a-9f0e-2b6d8e4a1c3f";
        open.title = L"Tab drag: pointer-owned gesture";
        open.state = L"open \x00B7 waiting-for-you";
        open.folder = L"K:\\source\\Agentmaster";
        open.branch = L"agentmaster";
        open.why = L"replaced CanDragTabs with the pointer-owned drag";
        SidePanelAiCopyListRow unknown;
        unknown.id = L"0123abcd-0000-4000-8000-000000000000";
        unknown.state = L"closed";
        content.listed = { open, unknown };
        const std::wstring expected =
            L"## AI search \x00B7 4 requests\n"
            L"\n"
            L"### Request 1 \x00B7 T1000\n"
            L"\n"
            L"**\x276F User**\n"
            L"> the session where I fixed the tab drag crash\n"
            L"\n"
            L"**\x25CF Claude**\n"
            L"> Three sessions worked on the tab drag crash.\n"
            L"> The fix is in \"Tab drag: pointer-owned gesture\".\n"
            L"\n"
            L"### Request 2 \x00B7 T2000\n"
            L"\n"
            L"**\x276F User**\n"
            L"> only the open ones\n"
            L"\n"
            L"**\x25CF Claude**\n"
            L"> One of them is open.\n"
            L"\n"
            L"### Request 3 \x00B7 T3000\n"
            L"\n"
            L"**\x276F User**\n"
            L"> and the newest?\n"
            L"\n"
            L"**\x25CF Claude** \x00B7 failed\n"
            L"> Claude Code ended during the turn.\n"
            L"\n"
            L"### Request 5 \x00B7 T5000\n"
            L"\n"
            L"**\x276F User**\n"
            L"> stop me\n"
            L"\n"
            L"**\x25CF Claude**\n"
            L"> _(no reply \x2014 the request was stopped before Claude answered)_\n"
            L"\n"
            L"### Listed sessions \x00B7 2\n"
            L"\n"
            L"1. **Tab drag: pointer-owned gesture** \x00B7 open \x00B7 waiting-for-you\n"
            L"   `K:\\source\\Agentmaster` \x00B7 `agentmaster`\n"
            L"   id `7d1f0c2a-5b3e-4c1a-9f0e-2b6d8e4a1c3f`\n"
            L"   > replaced CanDragTabs with the pointer-owned drag\n"
            L"2. **session 0123abcd** \x00B7 closed\n"
            L"   id `0123abcd-0000-4000-8000-000000000000`\n";
        const std::wstring text = BuildSidePanelAiCopyText(content, AiCopyStamp);
        CHECK(text == expected, "ai copy text: the whole conversation and the list, byte for byte");
        if (text != expected)
        {
            std::wprintf(L"    got:\n%ls\n    expected:\n%ls\n", text.c_str(), expected.c_str());
        }
    }

    // The text's edges.
    {
        const auto has = [](const std::wstring& text, const std::wstring& part) { return text.find(part) != std::wstring::npos; };
        SidePanelAiCopyContent one;
        SidePanelAiCopyExchange ask;
        ask.turn = 1;
        ask.askedAtUnixMs = 42;
        ask.request = L"the drag crash";
        ask.running = true;
        one.conversation.exchanges = { ask };
        const std::wstring runningText = BuildSidePanelAiCopyText(one, AiCopyStamp);
        CHECK(runningText.rfind(L"## AI search \x00B7 1 request\n", 0) == 0, "ai copy text: one request reads 'request', not 'requests'");
        CHECK(has(runningText, L"**\x25CF Claude**\n> _(still running \x2014 no reply yet)_\n"), "ai copy text: a running request says it has no reply yet");
        CHECK(!has(runningText, L"Listed sessions"), "ai copy text: no list section before the model listed anything");
        CHECK(has(BuildSidePanelAiCopyText(one, {}), L"### Request 1\n\n"), "ai copy text: without a time formatter the heading names no time");

        SidePanelAiCopyContent nothingFits = one;
        nothingFits.hasShown = true;
        CHECK(has(BuildSidePanelAiCopyText(nothingFits, AiCopyStamp), L"### Listed sessions \x00B7 0\n\nNo session fits this request.\n"), "ai copy text: an empty pick reads the view's own 'No session fits this request.'");

        SidePanelAiCopyContent previous = nothingFits;
        previous.listIsPrevious = true;
        CHECK(has(BuildSidePanelAiCopyText(previous, AiCopyStamp), L"_(The list of the answer before the running request: it changes when that request ends.)_"), "ai copy text: while a request runs the list says it is the answer before it");

        SidePanelAiCopyContent dropped = one;
        dropped.conversation.earlierDropped = true;
        CHECK(has(BuildSidePanelAiCopyText(dropped, AiCopyStamp), L"_(The first requests of this conversation are no longer in its record, which keeps its newest " + std::to_wstring(kHarnessMaxItems) + L" entries.)_"), "ai copy text: the cap's note names the cap");

        SidePanelAiCopyContent paragraphs;
        SidePanelAiCopyExchange answered;
        answered.turn = 1;
        answered.request = L"two lines\r\nof request";
        answered.reply = L"para one\n\npara two\n";
        paragraphs.conversation.exchanges = { answered };
        CHECK(has(BuildSidePanelAiCopyText(paragraphs, AiCopyStamp), L"> two lines\n> of request\n\n**\x25CF Claude**\n> para one\n>\n> para two\n"), "ai copy text: a request keeps its lines, a reply's empty line stays inside the quote, the trailing break adds no line");

        SidePanelAiCopyContent many;
        many.hasShown = true;
        for (int i = 1; i <= 10; ++i)
        {
            SidePanelAiCopyListRow row;
            row.id = L"id" + std::to_wstring(i);
            row.title = (i == 1) ? std::wstring{ L"fix\r\nthe drag" } : (L"t" + std::to_wstring(i));
            row.state = L"closed";
            row.why = (i == 10) ? std::wstring{ L"why ten" } : std::wstring{};
            many.listed.push_back(row);
        }
        const std::wstring manyText = BuildSidePanelAiCopyText(many, AiCopyStamp);
        CHECK(manyText.rfind(L"## AI search \x00B7 0 requests\n", 0) == 0, "ai copy text: a list without a recorded request still copies");
        CHECK(has(manyText, L"1. **fix the drag** \x00B7 closed\n   id `id1`\n"), "ai copy text: a title on two lines is written on one");
        CHECK(has(manyText, L"10. **t10** \x00B7 closed\n    id `id10`\n    > why ten\n"), "ai copy text: a two-digit item's lines are indented by its marker's width");
        CHECK(!has(manyText, L"> \n") && !has(manyText, L"`id2`\n   >"), "ai copy text: a session without a why gets no quote");

        CHECK(BuildSidePanelAiCopyText(SidePanelAiCopyContent{}, AiCopyStamp).empty(), "ai copy text: nothing asked and nothing listed copies nothing");
    }

    // Code spans: a path's backslashes and a branch's underscores read as they are, whatever backticks they hold.
    {
        CHECK(SidePanelAiCodeSpan(L"K:\\source\\a_b") == L"`K:\\source\\a_b`", "ai code span: a plain text gets one backtick");
        CHECK(SidePanelAiCodeSpan(L"a`b") == L"``a`b``", "ai code span: an inner backtick needs a longer fence");
        CHECK(SidePanelAiCodeSpan(L"a``b`c") == L"```a``b`c```", "ai code span: the fence is longer than the LONGEST inner run");
        CHECK(SidePanelAiCodeSpan(L"`edge") == L"`` `edge ``", "ai code span: a text that starts with a backtick is padded");
    }

    // The local time stamp: "Mon DD HH:MM" from this machine's clock, nothing for an unknown moment.
    {
        CHECK(SidePanelAiCopyLocalStamp(0).empty() && SidePanelAiCopyLocalStamp(-5).empty(), "ai copy stamp: no moment, no time");
        const int64_t ms = 1'762'780'920'000;
        const time_t seconds = static_cast<time_t>(ms / 1000);
        std::tm local{};
        const bool converted = localtime_s(&local, &seconds) == 0;
        static const wchar_t* const kMonths[] = { L"Jan", L"Feb", L"Mar", L"Apr", L"May", L"Jun", L"Jul", L"Aug", L"Sep", L"Oct", L"Nov", L"Dec" };
        wchar_t want[32]{};
        if (converted)
        {
            std::swprintf(want, 32, L"%ls %02d %02d:%02d", kMonths[local.tm_mon % 12], local.tm_mday, local.tm_hour, local.tm_min);
        }
        const std::wstring stamp = SidePanelAiCopyLocalStamp(ms);
        CHECK(converted && stamp == want && stamp.size() == 12 && stamp[3] == L' ' && stamp[6] == L' ' && stamp[9] == L':', "ai copy stamp: the month's English name, a two-digit day and a 24-hour time");
    }
}

namespace
{
    // One row of the side panel's card list as _SidePanelRebuildCards orders it: the card's pin stamp, and its rank in the
    // board's shared order (MakeSortKey / SortKeyLess, stood in for by a number: lower = earlier).
    struct PinRow
    {
        std::wstring id;
        int64_t pin;
        int boardRank;
    };

    // The list's comparator, written exactly as _SidePanelRebuildCards writes it: the pins first, the board's order for what
    // they leave equal.
    //   a, b    - two rows.
    //   returns - true when a goes before b.
    //   throws  - nothing.
    bool PinRowLess(const PinRow& a, const PinRow& b) noexcept
    {
        const int pin = CompareSidePanelPins(a.pin, b.pin);
        return pin < 0 || (pin == 0 && a.boardRank < b.boardRank);
    }

    // The rows' ids in order, as one string ("bfdg..."), so a CHECK names the whole order at once.
    //   rows    - the rows.
    //   returns - their ids concatenated.
    //   throws  - std::bad_alloc only.
    std::wstring PinRowOrder(const std::vector<PinRow>& rows)
    {
        std::wstring order;
        for (const auto& r : rows)
        {
            order += r.id;
        }
        return order;
    }
}

// TestSidePanelPins pins the side panel's PIN TO TOP (AgentMaster/SidePanelPins.h, SIDE_PANEL.md section 2j; the user's request
// of 2026-11-06, "pinning puts on top and repinning will bring a tab to the top again", and their pick of a pin SEPARATE from
// Telegram's never-idle /pin): which stamps are pins; the pinned-first comparison; a list sorted the way the panel sorts it
// (the pins first, the newest on top, then the board's order) with a pin again bringing the bottom pin to the top; that
// comparator's strict weak ordering over seeded random rows (std::stable_sort needs one); the stamp a pin gets (the clock, past
// the newest pin, never below 1, no overflow at the type's end; a frozen clock still orders a burst of pins); the pin a tab
// keeps when it switches conversation; the sessions.json round trip (written only for a pin, independent of the never-idle
// key, absent / zero / negative / non-number read as not pinned); and the registry: Update reaches the lean copies the cards
// read, and the card pin never holds a session out of Idle (that is the never-idle pin's hold, ApplyPinHold).
void TestSidePanelPins()
{
    std::wprintf(L"Side panel pins (SidePanelPins.h, SIDE_PANEL.md section 2j):\n");
    constexpr auto npos = std::wstring::npos;
    constexpr int64_t kMax = (std::numeric_limits<int64_t>::max)();

    // Which stamps are pins.
    CHECK(!IsSidePanelPinStamp(0), "pins: 0 is not a pin");
    CHECK(!IsSidePanelPinStamp(-5), "pins: a negative stamp (a hand edit) is not a pin");
    CHECK(IsSidePanelPinStamp(1) && IsSidePanelPinStamp(1'762'400'000'000) && IsSidePanelPinStamp(kMax), "pins: every positive stamp is a pin");

    // The pinned-first comparison.
    CHECK(CompareSidePanelPins(0, 0) == 0, "pins: two unpinned rows - the board's order decides");
    CHECK(CompareSidePanelPins(-3, 0) == 0 && CompareSidePanelPins(0, -3) == 0 && CompareSidePanelPins(-3, -9) == 0, "pins: a negative stamp ranks like an unpinned row");
    CHECK(CompareSidePanelPins(100, 0) < 0 && CompareSidePanelPins(0, 100) > 0, "pins: a pinned row goes before an unpinned one, from either side");
    CHECK(CompareSidePanelPins(100, -1) < 0 && CompareSidePanelPins(-1, 100) > 0, "pins: a pinned row goes before a negative-stamped one");
    CHECK(CompareSidePanelPins(200, 100) < 0 && CompareSidePanelPins(100, 200) > 0, "pins: the newer pin goes first - the last card pinned is the top card");
    CHECK(CompareSidePanelPins(100, 100) == 0, "pins: one stamp - the board's order decides");

    // A list sorted the way the side panel sorts it, then a pin again of its bottom pin, then an unpin.
    {
        std::vector<PinRow> rows = {
            { L"a", 0, 0 }, { L"b", 300, 4 }, { L"c", 0, 1 }, { L"d", 100, 2 }, { L"e", 0, 3 }, { L"f", 200, 5 }, { L"g", 100, 6 },
        };
        std::stable_sort(rows.begin(), rows.end(), PinRowLess);
        CHECK(PinRowOrder(rows) == L"bfdgace", "pins order: the pins first, newest on top (b 300, f 200; d and g share 100 and keep the board's order), then the rest in the board's order");
        // Pin again: g, the bottom pin, gets a stamp past the newest pin (b's 300) on a clock that reads 150 (stepped back).
        int64_t newest = 0;
        for (const auto& r : rows)
        {
            newest = (std::max)(newest, r.pin);
        }
        for (auto& r : rows)
        {
            if (r.id == L"g")
            {
                r.pin = NextSidePanelPinStamp(150, newest);
            }
        }
        std::stable_sort(rows.begin(), rows.end(), PinRowLess);
        CHECK(PinRowOrder(rows) == L"gbfdace", "pins order: a pin again brings the bottom pin back to the top, whatever the clock says");
        // Unpin b: it drops back into the board's order (rank 4: after a, c, e), the other pins keep theirs.
        for (auto& r : rows)
        {
            if (r.id == L"b")
            {
                r.pin = 0;
            }
        }
        std::stable_sort(rows.begin(), rows.end(), PinRowLess);
        CHECK(PinRowOrder(rows) == L"gfdaceb", "pins order: an unpinned card goes back to its place in the board's order");
        // Nothing pinned: exactly the board's order.
        for (auto& r : rows)
        {
            r.pin = 0;
        }
        std::stable_sort(rows.begin(), rows.end(), PinRowLess);
        CHECK(PinRowOrder(rows) == L"acdebfg", "pins order: with no pin the list is the board's order, untouched");
    }

    // The comparator is a strict weak ordering (irreflexive, asymmetric, transitive, and its "neither goes first" is transitive
    // too), over seeded random rows with few distinct pins and ranks, so ties of every kind meet.
    {
        bool irreflexive = true;
        bool asymmetric = true;
        bool transitive = true;
        bool equivTransitive = true;
        uint32_t seed = 0x5EED2026u;
        const auto next = [&seed]() {
            seed = seed * 1664525u + 1013904223u; // a fixed LCG: the same rows on every run
            return seed >> 8;
        };
        const int64_t pinChoices[] = { 0, -1, 5, 7, 9, 0 };
        for (int trial = 0; trial < 4; ++trial)
        {
            std::vector<PinRow> rows;
            for (int i = 0; i < 24; ++i)
            {
                rows.push_back(PinRow{ std::to_wstring(i), pinChoices[next() % 6], static_cast<int>(next() % 4) });
            }
            for (const auto& x : rows)
            {
                irreflexive = irreflexive && !PinRowLess(x, x);
                for (const auto& y : rows)
                {
                    asymmetric = asymmetric && !(PinRowLess(x, y) && PinRowLess(y, x));
                    for (const auto& z : rows)
                    {
                        if (PinRowLess(x, y) && PinRowLess(y, z))
                        {
                            transitive = transitive && PinRowLess(x, z);
                        }
                        const bool xyEquiv = !PinRowLess(x, y) && !PinRowLess(y, x);
                        const bool yzEquiv = !PinRowLess(y, z) && !PinRowLess(z, y);
                        if (xyEquiv && yzEquiv)
                        {
                            equivTransitive = equivTransitive && !PinRowLess(x, z) && !PinRowLess(z, x);
                        }
                    }
                }
            }
        }
        CHECK(irreflexive && asymmetric, "pins order: the comparator is irreflexive and asymmetric");
        CHECK(transitive && equivTransitive, "pins order: the comparator and its equivalence are transitive - a strict weak ordering std::stable_sort accepts");
    }

    // The stamp a pin gets.
    CHECK(NextSidePanelPinStamp(1000, 0) == 1000, "pin stamp: nothing pinned - the clock");
    CHECK(NextSidePanelPinStamp(1000, 999) == 1000, "pin stamp: the clock past the newest pin - the clock");
    CHECK(NextSidePanelPinStamp(1000, 1000) == 1001, "pin stamp: two pins in one millisecond - one past the newest");
    CHECK(NextSidePanelPinStamp(500, 1000) == 1001, "pin stamp: a clock stepped back - one past the newest, so the card is still the top one");
    CHECK(NextSidePanelPinStamp(0, 0) == 1 && NextSidePanelPinStamp(-7, 0) == 1, "pin stamp: never below 1 (a pin is a positive stamp)");
    CHECK(NextSidePanelPinStamp(5, -9) == 5, "pin stamp: a negative newest stamp counts as none");
    CHECK(NextSidePanelPinStamp(5, kMax) == kMax && NextSidePanelPinStamp(kMax, kMax) == kMax, "pin stamp: a newest stamp at the type's end returns that end - no wrap to negative");
    {
        // A burst of pins on a frozen clock (each pin again of the card that was on top a moment ago): every stamp is newer.
        int64_t newest = 0;
        bool increasing = true;
        for (int i = 0; i < 1000; ++i)
        {
            const int64_t stamp = NextSidePanelPinStamp(1'762'400'000'000, newest);
            increasing = increasing && stamp > newest && IsSidePanelPinStamp(stamp);
            newest = stamp;
        }
        CHECK(increasing && newest == 1'762'400'000'999, "pin stamp: 1000 pins in one millisecond each land on top (strictly newer stamps)");
    }

    // The pin a tab keeps when it switches conversation (a /clear, a /resume, a /handover-here).
    CHECK(SidePanelPinAfterRehome(0, 0) == 0, "pin carry: neither pinned - the successor is not pinned");
    CHECK(SidePanelPinAfterRehome(0, 500) == 500, "pin carry: the successor takes the replaced card's pin, at its place among the pins");
    CHECK(SidePanelPinAfterRehome(700, 500) == 700 && SidePanelPinAfterRehome(300, 500) == 500, "pin carry: the newer of the two stamps");
    CHECK(SidePanelPinAfterRehome(-1, 500) == 500 && SidePanelPinAfterRehome(500, -1) == 500 && SidePanelPinAfterRehome(-1, -1) == 0, "pin carry: a negative stamp counts as none");

    // sessions.json: the stamp round-trips, apart from Telegram's never-idle key.
    {
        SessionInfo p = MakeSession(L"spin-1");
        p.sidePanelPinnedAtUnixMs = 1'762'400'000'123;
        const auto text = SerializeSessions({ p });
        CHECK(text.find(L"\"sidePanelPinnedAtUnixMs\":1762400000123") != npos, "pins persist: a pinned card's stamp is written");
        CHECK(text.find(L"\"pinned\"") == npos, "pins persist: a card pin writes no never-idle key");
        const auto back = DeserializeSessions(text);
        CHECK(back.size() == 1 && back[0].sidePanelPinnedAtUnixMs == 1'762'400'000'123 && !back[0].pinned, "pins persist: the stamp reads back, and the session is not never-idle pinned");
        CHECK(SerializeSessions({ MakeSession(L"spin-2") }).find(L"sidePanelPinnedAtUnixMs") == npos, "pins persist: nothing written while unpinned (an untouched sessions.json is byte-unchanged)");
        SessionInfo tg = MakeSession(L"spin-3");
        tg.pinned = true;
        const auto tgBack = DeserializeSessions(SerializeSessions({ tg }));
        CHECK(tgBack.size() == 1 && tgBack[0].pinned && tgBack[0].sidePanelPinnedAtUnixMs == 0, "pins persist: Telegram's never-idle pin does not pin the card");
        // Hand edits of the stamp: zero, negative and a non-number read as not pinned; a real stamp stands.
        const std::wstring key = L"\"sidePanelPinnedAtUnixMs\":1762400000123";
        const auto edited = [&](const std::wstring& value) {
            std::wstring t = text;
            const size_t at = t.find(key);
            if (at != npos)
            {
                t.replace(at, key.size(), L"\"sidePanelPinnedAtUnixMs\":" + value);
            }
            const auto rows = DeserializeSessions(t);
            return rows.size() == 1 ? rows[0].sidePanelPinnedAtUnixMs : int64_t{ -42 };
        };
        CHECK(edited(L"0") == 0 && edited(L"-1762400000123") == 0 && edited(L"\"soon\"") == 0 && edited(L"null") == 0, "pins persist: a zero, negative, string or null stamp reads as not pinned");
        CHECK(edited(L"77") == 77, "pins persist: a small positive stamp is a pin");
    }

    // The registry: an Update reaches the lean copies the cards read, and the card pin holds no state.
    {
        SessionRegistry reg;
        SessionInfo r = MakeSession(L"spin-reg");
        r.live = true;
        reg.Upsert(r);
        CHECK(reg.Update(L"spin-reg", [](SessionInfo& s) { s.sidePanelPinnedAtUnixMs = 4242; }), "pins registry: Update knows the session");
        const auto lean = reg.GetWithoutQueue(L"spin-reg");
        const auto cards = reg.SnapshotLiveForCards();
        CHECK(lean && lean->sidePanelPinnedAtUnixMs == 4242, "pins registry: the one-session lean read carries the stamp (the menu reads it)");
        CHECK(cards.size() == 1 && cards[0].sidePanelPinnedAtUnixMs == 4242, "pins registry: the cards' lean snapshot carries the stamp (the list sorts by it)");
        reg.Update(L"spin-reg", [](SessionInfo& s) { s.state = SessionState::Idle; });
        const auto idle = reg.Get(L"spin-reg");
        CHECK(idle && idle->state == SessionState::Idle && !idle->pinned, "pins registry: a card pin never holds a session out of Idle (the never-idle hold is Telegram's pin)");
    }
}

namespace
{
    // One session's filter facts for TestSidePanelFilters: the folder keys from the given folders (NormDirKey, as the panel
    // computes them), the rest as given.
    //   workingDir  - the session's working folder ("" = none).
    //   inferredDir - its inferred folder ("" = none).
    //   state       - its state.
    //   tags        - its tags (null = none).
    //   returns     - the facts.
    SidePanelFilterFacts FilterFacts(const std::wstring& workingDir, const std::wstring& inferredDir, SessionState state = SessionState::Idle, const std::vector<std::wstring>* tags = nullptr)
    {
        SidePanelFilterFacts f;
        f.launchKey = workingDir.empty() ? std::wstring{} : NormDirKey(workingDir);
        f.inferredKey = inferredDir.empty() ? std::wstring{} : NormDirKey(inferredDir);
        f.state = state;
        f.tags = tags;
        return f;
    }
}

void TestSidePanelFilters()
{
    std::wprintf(L"Side panel filters (SidePanelFilters.h, SIDE_PANEL.md section 2l):\n");
    constexpr int64_t kNow = 1'762'600'000'000; // a fixed clock (2025-11-08)

    // The facet bits and the panel counts' question.
    {
        uint32_t all = 0;
        for (uint32_t i = 0; i < kSidePanelFacetCount; ++i)
        {
            all |= SidePanelFacetBit(static_cast<SidePanelFacet>(i));
        }
        CHECK(all == kSidePanelAllFacets && kSidePanelFacetCount == 25, "filters facets: the twenty-five facet bits (eleven + ten NOT twins, then By Queue's two and theirs) are distinct and make the all-pass mask");
        CHECK(static_cast<int>(SidePanelFacet::Text) == 8 && static_cast<int>(SidePanelFacet::Branch) == 9 && static_cast<int>(SidePanelFacet::ForkFamily) == 10,
              "filters facets: Branch and ForkFamily were added at the enum's end - no earlier facet's value moved");
        CHECK(static_cast<int>(SidePanelFacet::NotFolder) == 11 && static_cast<int>(SidePanelFacet::NotForkFamily) == 20,
              "filters facets: the NOT twins were added after ForkFamily - no earlier facet's value moved");
        CHECK(static_cast<int>(SidePanelFacet::Queued) == 21 && static_cast<int>(SidePanelFacet::NotQueueState) == 24, "filters facets: By Queue's four were added after them all");
        const uint32_t allButState = kSidePanelAllFacets & ~SidePanelFacetBit(SidePanelFacet::State);
        CHECK(SidePanelPassesAllBut(allButState, SidePanelFacet::State), "filters facets: failing only By State passes 'every facet but State'");
        CHECK(!SidePanelPassesAllBut(allButState, SidePanelFacet::Tag), "filters facets: failing By State does not pass 'every facet but Tag'");
        CHECK(SidePanelPassesAllBut(kSidePanelAllFacets, SidePanelFacet::Active), "filters facets: a listed session passes 'every facet but X' for any X");
    }

    // The panel's sections and their app-wide memory (SIDE_PANEL.md §2l "The sections remember"; the user's request of
    // 2026-12-04): which of By State / By Queue / By Tag / Active within are expanded, stored as tokens in settings.json.
    {
        const uint32_t state = SidePanelFacetBit(SidePanelFacet::State);
        const uint32_t queue = SidePanelFacetBit(SidePanelFacet::Queued);
        const uint32_t tag = SidePanelFacetBit(SidePanelFacet::Tag);
        const uint32_t active = SidePanelFacetBit(SidePanelFacet::Active);
        CHECK(kSidePanelFilterSectionBits == (state | queue | tag | active), "filters sections: exactly By State, By Queue, By Tag and Active within are sections");
        CHECK(kDefaultSidePanelFilterSections == active, "filters sections: the default opens Active within alone");
        CHECK(SidePanelIsFilterSection(SidePanelFacet::Queued) && !SidePanelIsFilterSection(SidePanelFacet::QueueState) && !SidePanelIsFilterSection(SidePanelFacet::NotQueued),
              "filters sections: By Queue holds two facets, and its first one names the section");
        CHECK(SidePanelIsFilterSection(SidePanelFacet::Tag) && !SidePanelIsFilterSection(SidePanelFacet::Draft) && !SidePanelIsFilterSection(SidePanelFacet::Folder),
              "filters sections: a flag or By Folder is no section");
        // The header's click.
        CHECK(SidePanelToggleFilterSection(active, SidePanelFacet::Active) == 0u, "filters sections: a click folds an open section");
        CHECK(SidePanelToggleFilterSection(active, SidePanelFacet::State) == (state | active), "filters sections: a click opens a folded section and keeps the others");
        CHECK(SidePanelToggleFilterSection(active, SidePanelFacet::Draft) == active, "filters sections: a facet that is no section changes nothing");
        CHECK(SidePanelToggleFilterSection(active | SidePanelFacetBit(SidePanelFacet::Unread), SidePanelFacet::Tag) == (tag | active),
              "filters sections: a stray bit that is no section is dropped on a click");
        // The stored form, both ways.
        CHECK(SidePanelFilterSectionTokens(0) == L"", "filters sections: every section folded stores as \"\"");
        CHECK(SidePanelFilterSectionTokens(active | state) == L"state active" && SidePanelFilterSectionTokens(state | queue | tag | active) == L"state queue tag active",
              "filters sections: the tokens in the panel's order, space-separated");
        CHECK(SidePanelFilterSectionTokens(SidePanelFacetBit(SidePanelFacet::Favorite) | tag) == L"tag", "filters sections: a bit that is no section is never stored");
        CHECK(ParseSidePanelFilterSectionTokens(L"") == 0u && ParseSidePanelFilterSectionTokens(L" ,; ") == 0u, "filters sections: an empty list reads as every section folded");
        CHECK(ParseSidePanelFilterSectionTokens(L"ACTIVE;tag, telepathy  state") == (state | tag | active),
              "filters sections: tokens read without case and with any separator; an unknown token is skipped");
        CHECK(ParseSidePanelFilterSectionTokens(L"activ act ive") == 0u, "filters sections: a partial token is no token");
        // Every set of sections, alone and beside a bit that is no section. Walked as subsets, never as a count up to the mask: By
        // Queue's bit stands far above the others', and the count would run to four million.
        bool roundTrip = true;
        size_t sets = 0;
        for (uint32_t sections = kSidePanelFilterSectionBits;; sections = (sections - 1) & kSidePanelFilterSectionBits)
        {
            for (const uint32_t stray : { 0u, SidePanelFacetBit(SidePanelFacet::Draft) })
            {
                roundTrip = roundTrip && ParseSidePanelFilterSectionTokens(SidePanelFilterSectionTokens(sections | stray)) == sections;
            }
            ++sets;
            if (sections == 0)
            {
                break;
            }
        }
        CHECK(roundTrip && sets == 16, "filters sections: every set of the four round-trips through its tokens (section bits only)");
    }

    // The six states.
    {
        uint32_t seen = 0;
        bool distinct = true;
        for (const auto& choice : kSidePanelStateChoices)
        {
            distinct = distinct && (seen & choice.bit) == 0 && SidePanelStateBit(choice.state) == choice.bit;
            seen |= choice.bit;
        }
        CHECK(distinct && seen == kSidePanelSessionStateBits, "filters states: six distinct bits, one per state, and they make the session states' mask");
        CHECK((seen & kSidePanelClosedStateBit) == 0 && kSidePanelAllStateBits == (seen | kSidePanelClosedStateBit) && kSidePanelAllStateBits == 0x7Fu,
              "filters states: Closed is a seventh bit of its own, and By State's whole mask is the six and it");
        CHECK(std::wstring{ kSidePanelStateChoices[1].label } == L"Waiting for you" && std::wstring{ kSidePanelStateChoices[1].token } == L"waiting", "filters states: WaitingForInput reads 'Waiting for you' and stores 'waiting'");
        // Closed's words and its two keys. They are in saved window records and in the e2e driver: a change here is a change of a
        // stored format, never a rename.
        CHECK(std::wstring{ kSidePanelClosedRowLabel } == L"Closed tabs" && std::wstring{ kSidePanelClosedLabel } == L"Closed" && std::wstring{ kSidePanelClosedToken } == L"closed" &&
                  std::wstring{ kSidePanelNotClosedKey } == L"notClosed",
              "filters states: Closed's row, chip and circle words, its id word and its record keys");
        bool tokenFree = true;
        for (const auto& choice : kSidePanelStateChoices)
        {
            tokenFree = tokenFree && std::wstring{ choice.token } != kSidePanelClosedToken;
        }
        CHECK(tokenFree, "filters states: no session state's token is Closed's (its id and its record key would then mean two things)");
        // A set's words: the board's order, Closed last, whatever order the bits were picked in.
        const uint32_t idle = SidePanelStateBit(SessionState::Idle);
        const uint32_t running = SidePanelStateBit(SessionState::Running);
        CHECK(SidePanelStateWords(0).empty() && SidePanelStateWords(1u << 9).empty(), "filters states: no value, or a bit no value owns, has no words");
        CHECK(SidePanelStateWords(idle | running) == L"Running or Idle" && SidePanelStateWords(kSidePanelClosedStateBit) == L"Closed" &&
                  SidePanelStateWords(kSidePanelClosedStateBit | idle | running) == L"Running or Idle or Closed",
              "filters states: a set's words, in the panel's order with Closed last");
    }

    // Active within: the boundary.
    {
        CHECK(SidePanelActiveWithin(0, kNow, 0), "filters active: any time (0) passes even an unknown activity");
        CHECK(!SidePanelActiveWithin(0, kNow, 60), "filters active: an unknown activity is never within a window");
        CHECK(SidePanelActiveWithin(kNow - 60 * 60'000, kNow, 60), "filters active: exactly 1 h old is within 1 h");
        CHECK(!SidePanelActiveWithin(kNow - 60 * 60'000 - 1, kNow, 60), "filters active: 1 h and 1 ms old is not within 1 h");
        CHECK(SidePanelActiveWithin(kNow + 5'000, kNow, 15), "filters active: a stamp in the future (clock skew) counts as now");
        CHECK(SidePanelActiveChipText(60) == L"active in 1 h" && SidePanelActiveChipText(7) == L"active in 7 min", "filters active: the chip names an offered window by its words, any other in minutes");
    }

    // Which records filter at all.
    {
        SidePanelFilters f;
        CHECK(!SidePanelFiltersActive(f) && SidePanelActiveFacets(f, false) == 0, "filters active: the empty record filters nothing");
        CHECK(SidePanelActiveFacets(f, true) == SidePanelFacetBit(SidePanelFacet::Text), "filters active: the typed text alone is the Text facet");
        f.untagged = true;
        CHECK(SidePanelFiltersActive(f) && SidePanelActiveFacets(f, false) == SidePanelFacetBit(SidePanelFacet::Tag), "filters active: Untagged alone is the Tag facet");
        f = {};
        f.favorite = true;
        f.activeWithinMinutes = 15;
        CHECK(SidePanelActiveFacets(f, false) == (SidePanelFacetBit(SidePanelFacet::Favorite) | SidePanelFacetBit(SidePanelFacet::Active)), "filters active: each flag and the window are their own facets");
    }

    // The edits.
    {
        SidePanelFilters f;
        CHECK(SidePanelAddFolderFilter(f, L"  \"K:/src/app/\"  ", true) && f.folders.size() == 1 && f.folders[0].path == L"K:\\src\\app" && f.folders[0].includeSubfolders,
              "filters edits: a folder is trimmed (spaces, quotes, '/' and the trailing separator) and keeps its subfolders");
        CHECK(!SidePanelAddFolderFilter(f, L"k:\\SRC\\app", true) && f.folders.size() == 1, "filters edits: the same folder in another case is no second pick");
        CHECK(SidePanelAddFolderFilter(f, L"k:\\SRC\\app", false) && f.folders.size() == 1 && !f.folders[0].includeSubfolders && f.folders[0].path == L"K:\\src\\app",
              "filters edits: picking it again unchecked makes it 'exactly' in place (its first spelling kept)");
        CHECK(!SidePanelAddFolderFilter(f, L"src\\app", true) && !SidePanelAddFolderFilter(f, L"K:", true) && !SidePanelAddFolderFilter(f, L"   ", true) && f.folders.size() == 1,
              "filters edits: a relative path, a bare drive and blanks are no folders");
        CHECK(SidePanelAddFolderFilter(f, L"\\\\server\\share\\x", true) && f.folders.size() == 2, "filters edits: a UNC folder is a folder");
        CHECK(SidePanelToggleState(f, kSidePanelStateChoices[0].bit) && f.states == kSidePanelStateChoices[0].bit, "filters edits: a state toggles on");
        CHECK(SidePanelToggleState(f, kSidePanelStateChoices[0].bit) && f.states == 0, "filters edits: and off again");
        CHECK(!SidePanelToggleState(f, 1u << 20) && f.states == 0, "filters edits: a bit no state owns changes nothing");
        CHECK(SidePanelToggleTag(f, L"Release") && f.tags.size() == 1 && f.tags[0] == L"Release", "filters edits: a tag toggles on in its spelling");
        CHECK(SidePanelToggleTag(f, L"release") && f.tags.empty(), "filters edits: and off again in any case");
        CHECK(!SidePanelToggleTag(f, L"   "), "filters edits: a blank tag name changes nothing");
        CHECK(SidePanelSetActiveWithin(f, 60) && f.activeWithinMinutes == 60 && !SidePanelSetActiveWithin(f, 60), "filters edits: a window is set once");
        CHECK(SidePanelSetActiveWithin(f, kSidePanelActiveMaxMinutes + 1) && f.activeWithinMinutes == 0, "filters edits: a window past a year reads as any time");
    }

    // The matcher.
    {
        const std::vector<std::wstring> releaseTags{ L"Release", L"ui" };
        const std::vector<std::wstring> noTags;
        // An empty record passes everything; the typed text is the caller's verdict.
        {
            const SidePanelFilterMatcher m{ SidePanelFilters{}, kNow };
            const auto facts = FilterFacts(L"K:\\a", L"");
            CHECK(m.Passed(facts, true) == kSidePanelAllFacets && m.Matches(facts, true), "filters matcher: no filter lists every session");
            CHECK(!m.Matches(facts, false) && m.Passed(facts, false) == (kSidePanelAllFacets & ~SidePanelFacetBit(SidePanelFacet::Text)), "filters matcher: the typed text's 'no' hides it, and only the Text facet fails");
            CHECK(!m.NeedsTags() && !m.NeedsFavorite() && !m.NeedsUnread(), "filters matcher: an empty record reads no tags, no star, no census");
        }
        // By Folder: subfolders (the default) vs exactly, the segment boundary, the inferred folder, OR between folders.
        {
            SidePanelFilters f;
            SidePanelAddFolderFilter(f, L"K:\\src", true);
            const SidePanelFilterMatcher sub{ f, kNow };
            CHECK(sub.Matches(FilterFacts(L"K:\\src", L""), true), "filters folder: the folder itself");
            CHECK(sub.Matches(FilterFacts(L"k:\\SRC\\app\\e2e", L""), true), "filters folder: a folder under it, in any case");
            CHECK(!sub.Matches(FilterFacts(L"K:\\srcfoo", L""), true), "filters folder: a prefix that is no folder boundary does not match");
            CHECK(sub.Matches(FilterFacts(L"C:\\Users\\me", L"K:\\src\\lib"), true), "filters folder: the inferred folder counts as where the session works");
            CHECK(!sub.Matches(FilterFacts(L"C:\\Users\\me", L""), true), "filters folder: a session elsewhere does not match");
            SidePanelAddFolderFilter(f, L"K:\\src", false);
            const SidePanelFilterMatcher exact{ f, kNow };
            CHECK(exact.Matches(FilterFacts(L"K:\\src", L""), true) && !exact.Matches(FilterFacts(L"K:\\src\\app", L""), true), "filters folder: 'exactly' keeps the folder and drops its subfolders");
            SidePanelAddFolderFilter(f, L"Q:\\tmp\\wt", true);
            const SidePanelFilterMatcher either{ f, kNow };
            CHECK(either.Matches(FilterFacts(L"Q:\\tmp\\wt\\x", L""), true) && either.Matches(FilterFacts(L"K:\\src", L""), true), "filters folder: two folders - a session in either is listed (OR)");
            SidePanelFilters root;
            SidePanelAddFolderFilter(root, L"K:\\", true);
            CHECK(SidePanelFilterMatcher(root, kNow).Matches(FilterFacts(L"K:\\anything\\deep", L""), true), "filters folder: a drive root covers the drive");
        }
        // By State: OR.
        {
            SidePanelFilters f;
            SidePanelToggleState(f, SidePanelStateBit(SessionState::Running));
            SidePanelToggleState(f, SidePanelStateBit(SessionState::WaitingForInput));
            const SidePanelFilterMatcher m{ f, kNow };
            CHECK(m.Matches(FilterFacts(L"", L"", SessionState::Running), true) && m.Matches(FilterFacts(L"", L"", SessionState::WaitingForInput), true), "filters state: either picked state is listed (OR)");
            CHECK(!m.Matches(FilterFacts(L"", L"", SessionState::Idle), true), "filters state: another state is not");
        }
        // By Tag: OR, any case, Untagged.
        {
            SidePanelFilters f;
            SidePanelToggleTag(f, L"release");
            SidePanelToggleTag(f, L"bug");
            const SidePanelFilterMatcher m{ f, kNow };
            CHECK(m.NeedsTags(), "filters tag: a tag pick reads the tags");
            CHECK(m.Matches(FilterFacts(L"", L"", SessionState::Idle, &releaseTags), true), "filters tag: a session carrying a picked tag in another case is listed");
            CHECK(!m.Matches(FilterFacts(L"", L"", SessionState::Idle, &noTags), true) && !m.Matches(FilterFacts(L"", L"", SessionState::Idle, nullptr), true), "filters tag: an untagged session is not (Untagged not picked)");
            f.untagged = true;
            const SidePanelFilterMatcher withUntagged{ f, kNow };
            CHECK(withUntagged.Matches(FilterFacts(L"", L"", SessionState::Idle, nullptr), true) && withUntagged.Matches(FilterFacts(L"", L"", SessionState::Idle, &releaseTags), true),
                  "filters tag: with Untagged picked, an untagged session OR a tagged one is listed");
            SidePanelFilters onlyUntagged;
            onlyUntagged.untagged = true;
            CHECK(!SidePanelFilterMatcher(onlyUntagged, kNow).Matches(FilterFacts(L"", L"", SessionState::Idle, &releaseTags), true), "filters tag: Untagged alone hides every tagged session");
        }
        // The flags (AND) and the window, and AND across facets.
        {
            SidePanelFilters f;
            f.draft = true;
            f.unread = true;
            const SidePanelFilterMatcher m{ f, kNow };
            auto facts = FilterFacts(L"", L"");
            facts.draft = true;
            CHECK(!m.Matches(facts, true), "filters flags: an unsent draft alone does not pass 'draft AND unread'");
            facts.unread = true;
            CHECK(m.Matches(facts, true) && m.NeedsUnread(), "filters flags: both flags hold - listed");
            SidePanelFilters active;
            active.activeWithinMinutes = 15;
            auto recent = FilterFacts(L"", L"");
            recent.lastActivityMs = kNow - 10 * 60'000;
            auto stale = recent;
            stale.lastActivityMs = kNow - 16 * 60'000;
            const SidePanelFilterMatcher w{ active, kNow };
            CHECK(w.Matches(recent, true) && !w.Matches(stale, true), "filters active: 10 min old is within 15 min, 16 min old is not");
            SidePanelFilters both;
            SidePanelAddFolderFilter(both, L"K:\\src", true);
            SidePanelToggleState(both, SidePanelStateBit(SessionState::Running));
            const SidePanelFilterMatcher bm{ both, kNow };
            const auto idleHere = FilterFacts(L"K:\\src\\app", L"", SessionState::Idle);
            const uint32_t passed = bm.Passed(idleHere, true);
            CHECK(!bm.Matches(idleHere, true) && SidePanelPassesAllBut(passed, SidePanelFacet::State) && !SidePanelPassesAllBut(passed, SidePanelFacet::Folder),
                  "filters AND: the right folder in the wrong state is hidden, and counts for By State's rows (every facet but State)");
            SidePanelFilters fav;
            fav.favorite = true;
            auto starred = FilterFacts(L"", L"");
            starred.favorite = true;
            CHECK(SidePanelFilterMatcher(fav, kNow).NeedsFavorite() && SidePanelFilterMatcher(fav, kNow).Matches(starred, true) && !SidePanelFilterMatcher(fav, kNow).Matches(FilterFacts(L"", L""), true),
                  "filters flags: Favorite lists the starred session alone");
        }
    }

    // The chips row.
    {
        CHECK(SidePanelFilterChips(SidePanelFilters{}, L"").empty(), "filters chips: no filter and no text - no chip (the row hides)");
        SidePanelFilters f;
        SidePanelAddFolderFilter(f, L"K:\\source\\Agentmaster", true);
        SidePanelAddFolderFilter(f, L"K:\\work\\webapp", false);
        SidePanelToggleState(f, SidePanelStateBit(SessionState::WaitingForInput));
        SidePanelToggleState(f, SidePanelStateBit(SessionState::Running));
        SidePanelToggleTag(f, L"release");
        f.untagged = true;
        f.draft = true;
        f.favorite = true;
        f.activeWithinMinutes = 60;
        const auto chips = SidePanelFilterChips(f, L"login");
        std::wstring kinds;
        for (const auto& c : chips)
        {
            kinds += std::to_wstring(static_cast<int>(c.kind));
        }
        CHECK(chips.size() == 8 && kinds == L"00123678", "filters chips: one per folder, the states, the tags, each flag set, the window, the text - in the facets' order");
        CHECK(chips.size() == 8 && chips[0].text == L"Agentmaster" && chips[1].text == L"webapp (exactly)" && chips[1].folderIndex == 1, "filters chips: a folder chip shows its leaf, '(exactly)' when unchecked");
        CHECK(chips.size() == 8 && chips[2].text == L"Running or Waiting for you", "filters chips: the states in the board's order, joined with 'or'");
        CHECK(chips.size() == 8 && chips[3].text == L"release or untagged", "filters chips: the tags, then 'untagged'");
        CHECK(chips.size() == 8 && chips[6].text == L"active in 1 h" && chips[7].text == L"\x201Clogin\x201D", "filters chips: the window's words and the typed text in quotes");
        CHECK(chips.size() == 8 && chips[0].tip.find(L"K:\\source\\Agentmaster") != std::wstring::npos && chips[1].tip.find(L"Exactly") != std::wstring::npos, "filters chips: a folder chip's tip names the whole path and its choice");
        // Each chip's x.
        const auto without = [&](size_t i) { return SidePanelFiltersWithoutChip(f, chips[i]); };
        CHECK(without(0).folders.size() == 1 && without(0).folders[0].path == L"K:\\work\\webapp", "filters chips x: a folder chip drops its folder alone");
        CHECK(without(2).states == 0 && without(2).folders.size() == 2, "filters chips x: the states chip drops every state, nothing else");
        CHECK(without(3).tags.empty() && !without(3).untagged, "filters chips x: the tags chip drops the tags and Untagged");
        CHECK(!without(4).draft && without(4).favorite, "filters chips x: a flag chip drops its flag alone");
        CHECK(without(6).activeWithinMinutes == 0, "filters chips x: the window chip drops the window");
        CHECK(without(7) == f, "filters chips x: the text chip leaves the record (the caller empties the box)");
        SidePanelFilterChip stale;
        stale.kind = SidePanelChipKind::Folder;
        stale.folderIndex = 9;
        CHECK(SidePanelFiltersWithoutChip(f, stale) == f, "filters chips x: a folder index past the record drops nothing");
        CHECK(SidePanelFolderLeaf(L"K:\\") == L"K:\\" && SidePanelFolderLeaf(L"\\\\server\\share") == L"share" && SidePanelFolderLeaf(L"K:\\a\\b\\") == L"b", "filters chips: a folder's leaf (a drive root names itself)");
    }

    // PICKED VS APPLIED (SIDE_PANEL.md section 2l "Pause filter, Resume filter and a chip's click"; the user's request of
    // 2026-11-12): what applies of a record whose row is paused or whose chips are switched off, what each click leaves,
    // and what a pick and a typed text resume.
    {
        // The record every case starts from: two folders, two states, a tag, a flag and a window - five facets picked.
        SidePanelFilters f;
        SidePanelAddFolderFilter(f, L"K:\\source\\Agentmaster", true);
        SidePanelAddFolderFilter(f, L"K:\\work\\webapp", false);
        SidePanelToggleState(f, SidePanelStateBit(SessionState::Running));
        SidePanelToggleState(f, SidePanelStateBit(SessionState::WaitingForInput));
        SidePanelToggleTag(f, L"release");
        f.favorite = true;
        f.activeWithinMinutes = 60;
        const uint32_t picked = SidePanelActiveFacets(f, false);
        const uint32_t stateBit = SidePanelFacetBit(SidePanelFacet::State);
        const uint32_t favoriteBit = SidePanelFacetBit(SidePanelFacet::Favorite);

        // What applies.
        {
            CHECK(SidePanelFiltersInEffect(f) == f && SidePanelFacetsInEffect(f) == picked && SidePanelFiltersNarrow(f), "pause in effect: a record with nothing off applies whole");
            CHECK(!SidePanelFiltersNarrow(SidePanelFilters{}) && SidePanelFacetsInEffect(SidePanelFilters{}) == 0, "pause in effect: the empty record narrows nothing");
            auto paused = f;
            paused.paused = true;
            CHECK(SidePanelFiltersActive(paused) && SidePanelActiveFacets(paused, false) == picked, "pause in effect: a paused record still HOLDS its picks (the row shows, the picks are saved)");
            CHECK(SidePanelFiltersInEffect(paused) == SidePanelFilters{} && !SidePanelFiltersNarrow(paused) && SidePanelFacetsInEffect(paused) == 0, "pause in effect: a paused record applies nothing");
            CHECK(!SidePanelTextInEffect(paused, true, false) && !SidePanelAnyChipOn(paused, true, false), "pause in effect: the pause covers the typed text too (everything in the row)");
            CHECK(SidePanelTextInEffect(f, true, false) && !SidePanelTextInEffect(f, true, true) && !SidePanelTextInEffect(f, false, false), "pause in effect: the text applies while typed, not paused and its chip on");
            auto stateOff = f;
            stateOff.offFacets = stateBit;
            const auto applied = SidePanelFiltersInEffect(stateOff);
            CHECK(applied.states == 0 && applied.folders.size() == 2 && applied.tags.size() == 1 && applied.favorite && applied.activeWithinMinutes == 60 && applied.offFacets == 0,
                  "pause in effect: a chip switched off leaves its facet out and every other pick in");
            CHECK(!SidePanelFacetInEffect(stateOff, SidePanelFacet::State) && SidePanelFacetInEffect(stateOff, SidePanelFacet::Favorite) && SidePanelFacetPicked(stateOff, SidePanelFacet::State),
                  "pause in effect: the facet is picked but not in effect; the others are");
            CHECK(!SidePanelFacetInEffect(f, SidePanelFacet::Unread) && !SidePanelFacetInEffect(f, SidePanelFacet::Text), "pause in effect: a facet with no pick, and Text, are never in effect");
            auto oneFolderOff = f;
            oneFolderOff.folders[0].off = true;
            const auto oneFolder = SidePanelFiltersInEffect(oneFolderOff);
            CHECK(oneFolder.folders.size() == 1 && oneFolder.folders[0].path == L"K:\\work\\webapp" && !oneFolder.folders[0].off && SidePanelFacetInEffect(oneFolderOff, SidePanelFacet::Folder),
                  "pause in effect: one folder chip off - the other folder still applies, By Folder still narrows");
            auto bothFoldersOff = oneFolderOff;
            bothFoldersOff.folders[1].off = true;
            CHECK(SidePanelFiltersInEffect(bothFoldersOff).folders.empty() && !SidePanelFacetInEffect(bothFoldersOff, SidePanelFacet::Folder) && SidePanelFiltersNarrow(bothFoldersOff),
                  "pause in effect: every folder chip off - By Folder constrains nothing, the other facets still narrow");
            // The counts' view: the pause lifted, a switched-off chip still left out.
            auto pausedStateOff = stateOff;
            pausedStateOff.paused = true;
            const auto counts = SidePanelFiltersForCounts(pausedStateOff);
            CHECK(counts.states == 0 && counts.folders.size() == 2 && counts.favorite && !counts.paused, "pause counts: the funnel's counts ignore the pause (a pick resumes) and keep a switched-off chip out");
        }

        // The matcher compiles only what applies.
        {
            const auto idleElsewhere = FilterFacts(L"C:\\other", L"", SessionState::Idle);
            CHECK(!SidePanelFilterMatcher(f, kNow).Matches(idleElsewhere, true), "pause matcher: the record hides a session outside every pick");
            auto paused = f;
            paused.paused = true;
            const SidePanelFilterMatcher pm{ paused, kNow };
            CHECK(pm.Matches(idleElsewhere, true) && !pm.NeedsTags() && !pm.NeedsFavorite(), "pause matcher: a paused record lists every session and reads no tags and no star");
            SidePanelFilters stateOnly;
            SidePanelToggleState(stateOnly, SidePanelStateBit(SessionState::Running));
            SidePanelToggleTag(stateOnly, L"release");
            stateOnly.offFacets = SidePanelFacetBit(SidePanelFacet::Tag);
            const SidePanelFilterMatcher sm{ stateOnly, kNow };
            CHECK(sm.Matches(FilterFacts(L"", L"", SessionState::Running), true) && !sm.Matches(FilterFacts(L"", L"", SessionState::Idle), true) && !sm.NeedsTags(),
                  "pause matcher: a switched-off tag chip constrains nothing and reads no tags; the state chip still filters");
            auto folderOff = SidePanelFilters{};
            SidePanelAddFolderFilter(folderOff, L"K:\\src", true);
            SidePanelAddFolderFilter(folderOff, L"Q:\\wt", true);
            folderOff.folders[0].off = true;
            const SidePanelFilterMatcher fm{ folderOff, kNow };
            CHECK(!fm.Matches(FilterFacts(L"K:\\src\\app", L""), true) && fm.Matches(FilterFacts(L"Q:\\wt\\x", L""), true), "pause matcher: a switched-off folder keeps no session; the other folder does");
        }

        // The chips: what is off is dimmed, and still in the row.
        {
            auto paused = f;
            paused.paused = true;
            const auto chips = SidePanelFilterChips(paused, L"login");
            bool allOff = chips.size() == 7;
            for (const auto& c : chips)
            {
                allOff = allOff && c.off;
            }
            CHECK(allOff, "pause chips: a paused row keeps all seven chips - two folders, states, tags, favorite, window, text - every one dimmed");
            auto mixed = f;
            mixed.folders[1].off = true;
            mixed.offFacets = favoriteBit;
            const auto some = SidePanelFilterChips(mixed, L"login", /*textOff*/ true);
            CHECK(some.size() == 7 && !some[0].off && some[1].off && !some[2].off && !some[3].off && some[4].off && !some[5].off && some[6].off,
                  "pause chips: each chip follows its own switch - the second folder, Favorite and the text are dimmed, the rest are lit");
            const auto plain = SidePanelFilterChips(f, L"login");
            CHECK(plain.size() == 7 && !plain[0].off && !plain[6].off, "pause chips: nothing off - no chip is dimmed");
            CHECK(SidePanelChipFacet(SidePanelChipKind::Folder) == SidePanelFacet::Folder && SidePanelChipFacet(SidePanelChipKind::Active) == SidePanelFacet::Active && SidePanelChipFacet(SidePanelChipKind::Text) == SidePanelFacet::Text,
                  "pause chips: a chip's kind maps to its facet");
        }

        // Pause filter / Resume filter.
        {
            auto r = f;
            r.offFacets = stateBit;
            bool textOff = false;
            CHECK(SidePanelAnyChipOn(r, false, false), "pause link: with a chip on, the link reads Pause filter");
            CHECK(SidePanelPauseAll(r) && r.paused && r.offFacets == stateBit && !SidePanelPauseAll(r), "pause link: Pause filter pauses once and keeps every chip's own switch");
            CHECK(!SidePanelAnyChipOn(r, true, false), "pause link: paused - nothing is on, the link reads Resume filter");
            CHECK(SidePanelResumeAll(r, true, textOff) && !r.paused && r.offFacets == stateBit && !textOff, "pause link: Resume filter brings back exactly what applied before (the state chip stays off)");
            // Every chip switched off one by one: Resume filter switches them all on.
            auto none = f;
            none.folders[0].off = true;
            none.folders[1].off = true;
            none.offFacets = SidePanelActiveFacets(none, false) & kSidePanelOffFacetBits;
            bool typedOff = true;
            CHECK(!SidePanelAnyChipOn(none, true, typedOff), "pause link: every chip switched off one by one reads Resume filter too");
            CHECK(SidePanelResumeAll(none, true, typedOff) && none.offFacets == 0 && !none.folders[0].off && !none.folders[1].off && !typedOff && SidePanelFiltersInEffect(none) == f,
                  "pause link: Resume filter with nothing on switches every chip on, the text chip too");
            // A pause over a row whose chips were all off: Resume filter must still leave something applied.
            auto pausedNone = f;
            pausedNone.paused = true;
            pausedNone.folders[0].off = true;
            pausedNone.folders[1].off = true;
            pausedNone.offFacets = SidePanelActiveFacets(pausedNone, false) & kSidePanelOffFacetBits;
            bool noText = false;
            CHECK(SidePanelResumeAll(pausedNone, false, noText) && !pausedNone.paused && SidePanelFiltersNarrow(pausedNone) && pausedNone.offFacets == 0,
                  "pause link: Resume filter never leaves a row that applies nothing");
            auto idle = f;
            bool idleText = false;
            CHECK(!SidePanelResumeAll(idle, false, idleText) && idle == f, "pause link: Resume filter on a row that applies changes nothing");
        }

        // A chip's click.
        {
            auto r = f;
            bool textOff = false;
            const auto chips = SidePanelFilterChips(r, L"login");
            CHECK(chips.size() == 7 && SidePanelToggleChip(r, chips[2], true, textOff) && r.offFacets == stateBit && !r.paused, "chip click: the states chip switches By State off");
            CHECK(SidePanelToggleChip(r, chips[2], true, textOff) && r.offFacets == 0, "chip click: and on again");
            CHECK(SidePanelToggleChip(r, chips[1], true, textOff) && r.folders[1].off && !r.folders[0].off, "chip click: a folder chip switches its own folder alone");
            CHECK(SidePanelToggleChip(r, chips[6], true, textOff) && textOff && r.offFacets == 0, "chip click: the text chip switches the text off (the record keeps its switches)");
            CHECK(!SidePanelToggleChip(r, chips[6], false, textOff), "chip click: the text chip with an empty box changes nothing");
            SidePanelFilterChip staleFolder;
            staleFolder.kind = SidePanelChipKind::Folder;
            staleFolder.folderIndex = 9;
            SidePanelFilterChip noPick;
            noPick.kind = SidePanelChipKind::Unread;
            const auto untouched = r;
            CHECK(!SidePanelToggleChip(r, staleFolder, true, textOff) && !SidePanelToggleChip(r, noPick, true, textOff) && r == untouched, "chip click: a folder past the record and a facet with no pick change nothing");
            // While the row is paused, the clicked chip ALONE comes back.
            auto paused = f;
            paused.paused = true;
            bool pausedText = false;
            CHECK(SidePanelToggleChip(paused, chips[4], true, pausedText) && !paused.paused, "chip click paused: the click lifts the pause");
            CHECK(SidePanelFacetsInEffect(paused) == favoriteBit && pausedText && paused.folders[0].off && paused.folders[1].off,
                  "chip click paused: the clicked chip (Favorite) alone applies - every folder, every other facet and the text are switched off");
            CHECK(SidePanelActiveFacets(paused, false) == picked, "chip click paused: every pick is still in the row");
            auto pausedFolder = f;
            pausedFolder.paused = true;
            bool folderText = false;
            CHECK(SidePanelToggleChip(pausedFolder, chips[0], false, folderText) && !pausedFolder.folders[0].off && pausedFolder.folders[1].off && SidePanelFacetsInEffect(pausedFolder) == SidePanelFacetBit(SidePanelFacet::Folder) && !folderText,
                  "chip click paused: a folder chip brings back that folder alone (no text typed: its switch stays clear)");
            auto pausedTextRow = f;
            pausedTextRow.paused = true;
            bool onlyText = true;
            CHECK(SidePanelToggleChip(pausedTextRow, chips[6], true, onlyText) && !onlyText && !SidePanelFiltersNarrow(pausedTextRow) && SidePanelTextInEffect(pausedTextRow, true, onlyText),
                  "chip click paused: the text chip brings back the typed text alone");
        }

        // A pick resumes; a removal does not.
        {
            auto paused = f;
            paused.paused = true;
            paused.offFacets = favoriteBit;
            auto pick = paused;
            SidePanelToggleState(pick, SidePanelStateBit(SessionState::Idle));
            const auto afterPick = SidePanelFiltersAfterPick(paused, pick);
            CHECK(!afterPick.paused && afterPick.offFacets == favoriteBit, "pick resumes: a state added to a paused row resumes it; a chip switched off by hand stays off");
            auto unpick = paused;
            SidePanelToggleState(unpick, SidePanelStateBit(SessionState::Running));
            CHECK(SidePanelFiltersAfterPick(paused, unpick).paused, "pick resumes: a state REMOVED leaves the row paused");
            const auto chips = SidePanelFilterChips(paused, L"");
            CHECK(chips.size() == 6 && SidePanelFiltersAfterPick(paused, SidePanelFiltersWithoutChip(paused, chips[2])).paused, "pick resumes: a chip's x leaves the row paused");
            auto pauseOnly = f;
            SidePanelPauseAll(pauseOnly);
            CHECK(SidePanelFiltersAfterPick(f, pauseOnly) == pauseOnly, "pick resumes: Pause filter itself adds nothing - it passes through unchanged");
            // A pick in a facet whose chip is switched off switches that chip on.
            auto stateOff = f;
            stateOff.offFacets = stateBit | favoriteBit;
            auto moreState = stateOff;
            SidePanelToggleState(moreState, SidePanelStateBit(SessionState::Error));
            CHECK(SidePanelFiltersAfterPick(stateOff, moreState).offFacets == favoriteBit, "pick resumes: a state added while the states chip is off switches that chip on, and no other");
            auto tagOff = f;
            tagOff.offFacets = SidePanelFacetBit(SidePanelFacet::Tag);
            auto untagged = tagOff;
            untagged.untagged = true;
            auto moreTag = tagOff;
            SidePanelToggleTag(moreTag, L"bug");
            auto sameTag = tagOff;
            sameTag.tags[0] = L"RELEASE"; // the tag it already holds, in another case
            CHECK(SidePanelFiltersAfterPick(tagOff, untagged).offFacets == 0 && SidePanelFiltersAfterPick(tagOff, moreTag).offFacets == 0, "pick resumes: Untagged or a new tag switches the tags chip on");
            CHECK(SidePanelFiltersAfterPick(tagOff, sameTag).offFacets == SidePanelFacetBit(SidePanelFacet::Tag), "pick resumes: the same tag in another case is no new pick");
            auto activeOff = f;
            activeOff.offFacets = SidePanelFacetBit(SidePanelFacet::Active);
            auto moved = activeOff;
            SidePanelSetActiveWithin(moved, 1440);
            auto anyTime = activeOff;
            SidePanelSetActiveWithin(anyTime, 0);
            CHECK(SidePanelFiltersAfterPick(activeOff, moved).offFacets == 0, "pick resumes: a moved window switches its chip on");
            CHECK(NormalizeSidePanelFilters(SidePanelFiltersAfterPick(activeOff, anyTime)).offFacets == 0 && !SidePanelFacetPicked(anyTime, SidePanelFacet::Active),
                  "pick resumes: 'Any time' drops the window, and normalizing drops the switch of a chip that is gone");
            auto flagOn = paused;
            flagOn.unread = true;
            CHECK(!SidePanelFiltersAfterPick(paused, flagOn).paused, "pick resumes: a flag turned on resumes a paused row");
            // Folders: a new one, the same one with another choice, a dimmed one picked again.
            auto folderOff = f;
            folderOff.folders[0].off = true;
            folderOff.paused = true;
            auto repick = folderOff;
            CHECK(SidePanelAddFolderFilter(repick, L"k:\\SOURCE\\agentmaster", true) && !repick.folders[0].off && !repick.paused, "pick resumes: picking a dimmed folder again switches it on and resumes the row");
            auto same = f;
            same.paused = true;
            CHECK(SidePanelAddFolderFilter(same, L"K:\\work\\webapp", false) && !same.paused && same.folders == f.folders, "pick resumes: picking a folder again while paused resumes the row, the folders as they were");
            auto choice = folderOff;
            choice.folders[0].includeSubfolders = false; // an edit made past SidePanelAddFolderFilter: the rule still sees the pick
            const auto afterChoice = SidePanelFiltersAfterPick(folderOff, choice);
            CHECK(!afterChoice.paused && !afterChoice.folders[0].off, "pick resumes: a folder's other choice is a pick - its chip on, the row resumed");
            auto fresh = folderOff;
            fresh.folders.push_back(SidePanelFolderFilter{ L"Q:\\new", true });
            const auto afterFresh = SidePanelFiltersAfterPick(folderOff, fresh);
            CHECK(!afterFresh.paused && afterFresh.folders[0].off && !afterFresh.folders[2].off, "pick resumes: a new folder resumes the row and leaves a dimmed folder dimmed");
            auto dropped = folderOff;
            dropped.folders.erase(dropped.folders.begin() + 1);
            CHECK(SidePanelFiltersAfterPick(folderOff, dropped).paused, "pick resumes: a folder dropped leaves the row paused");
        }

        // Typing resumes; an emptied box does not; a pause with nothing left is dropped.
        {
            auto paused = f;
            paused.paused = true;
            CHECK(!SidePanelFiltersAfterTextChange(paused, true).paused, "pause text: typing in the box resumes a paused row");
            CHECK(SidePanelFiltersAfterTextChange(paused, false).paused, "pause text: emptying the box leaves a row with picks paused");
            SidePanelFilters onlyText;
            onlyText.paused = true; // the pause covers the typed text alone
            CHECK(SidePanelFiltersAfterTextChange(onlyText, false) == SidePanelFilters{}, "pause text: the box emptied with no pick left - the pause is dropped");
            auto keeps = onlyText;
            CHECK(!SidePanelSettlePause(keeps, true) && keeps.paused, "pause settle: a pause over the typed text alone stays while the text is there");
            CHECK(SidePanelSettlePause(keeps, false) && !keeps.paused && !SidePanelSettlePause(keeps, false), "pause settle: no pick and no text - the pause is dropped, once");
            auto withPicks = paused;
            CHECK(!SidePanelSettlePause(withPicks, false) && withPicks.paused, "pause settle: a pause over picks stays");
        }

        // The funnel's words.
        {
            CHECK(SidePanelFiltersStatusText(SidePanelFilters{}).empty(), "pause status: no pick - no words");
            CHECK(SidePanelFiltersStatusText(f) == L"5 filters on", "pause status: five facets on (two folders are one filter)");
            SidePanelFilters one;
            one.draft = true;
            CHECK(SidePanelFiltersStatusText(one) == L"1 filter on", "pause status: one filter, singular");
            auto paused = f;
            paused.paused = true;
            CHECK(SidePanelFiltersStatusText(paused) == L"5 filters paused", "pause status: a paused row");
            auto mixed = f;
            mixed.offFacets = stateBit;
            mixed.folders[0].off = true;
            CHECK(SidePanelFiltersStatusText(mixed) == L"4 filters on, 1 paused", "pause status: one chip off; By Folder still counts as on while one folder is");
            one.offFacets = SidePanelFacetBit(SidePanelFacet::Draft);
            CHECK(SidePanelFiltersStatusText(one) == L"1 filter paused", "pause status: the only filter switched off");
        }

        // Normalizing: a switch with no chip is dropped; the pause is kept.
        {
            SidePanelFilters raw;
            raw.draft = true;
            raw.offFacets = 0xFFFFFFFFu;
            raw.paused = true;
            const auto n = NormalizeSidePanelFilters(raw);
            CHECK(n.offFacets == SidePanelFacetBit(SidePanelFacet::Draft) && n.paused, "pause normalize: off bits are cut to the facets that hold a pick; the pause is kept");
            SidePanelFilters empty;
            empty.offFacets = stateBit;
            empty.paused = true;
            const auto e = NormalizeSidePanelFilters(empty);
            CHECK(e.offFacets == 0 && e.paused, "pause normalize: an empty record keeps no switch, and keeps a pause that may cover the typed text");
            SidePanelFilters dup;
            dup.folders.push_back(SidePanelFolderFilter{ L"K:\\a", true, true });
            dup.folders.push_back(SidePanelFolderFilter{ L"k:\\A", false, false });
            const auto d = NormalizeSidePanelFilters(dup);
            CHECK(d.folders.size() == 1 && d.folders[0].off && d.folders[0].includeSubfolders, "pause normalize: a duplicate folder keeps the first entry's switch with its spelling and choice");
        }

        // By Folder's pick history and its submenu never carry a switch.
        {
            auto record = f;
            record.folders[0].off = true;
            const auto history = SidePanelFolderHistoryAfterPicks(std::vector<SidePanelFolderFilter>{}, record.folders, false);
            CHECK(history.size() == 2 && !history[0].off && !history[1].off, "pause history: a folder switched off in a window enters the shared pick history ON");
            const auto lines = SidePanelFolderMenuLines(history, record);
            CHECK(lines.size() == 2 && lines[0].checked && lines[1].checked, "pause history: a submenu line is checked while its folder is PICKED, switched off or not");
            bool turnedOn = true;
            auto rec = record;
            CHECK(lines.size() == 2 && SidePanelToggleFolderLine(rec, lines[0], turnedOn) && !turnedOn && rec.folders.size() == 1, "pause history: a click on the checked line of a switched-off folder drops the folder");
            auto pausedRec = SidePanelFilters{};
            pausedRec.draft = true;
            pausedRec.paused = true;
            CHECK(lines.size() == 2 && SidePanelToggleFolderLine(pausedRec, lines[0], turnedOn) && turnedOn && !pausedRec.paused && !pausedRec.folders[0].off,
                  "pause history: a line turned on while the row is paused resumes it (a pick resumes)");
        }
    }

    // The record's JSON.
    {
        // json::Parse answers an optional (empty for text that does not parse): a null Value then, which the loader reads as
        // no filter - every text below parses.
        const auto ParseJsonOrNull = [](std::wstring_view text) {
            auto v = json::Parse(text);
            return v ? *v : json::Value{};
        };
        SidePanelFilters f;
        SidePanelAddFolderFilter(f, L"K:\\src", true);
        SidePanelAddFolderFilter(f, L"Q:\\wt", false);
        SidePanelToggleState(f, SidePanelStateBit(SessionState::NeedsApproval));
        SidePanelToggleState(f, SidePanelStateBit(SessionState::Done));
        SidePanelToggleTag(f, L"Release");
        f.untagged = true;
        f.draft = true;
        f.unread = true;
        f.pinned = true;
        f.favorite = true;
        f.activeWithinMinutes = 1440;
        const auto text = json::Dump(SidePanelFiltersToJson(f));
        const auto back = SidePanelFiltersFromJson(ParseJsonOrNull(text));
        CHECK(back == f, "filters json: a full record round-trips");
        CHECK(text.find(L"\"approval\"") != std::wstring::npos && text.find(L"Needs approval") == std::wstring::npos, "filters json: states are stored as tokens, never as their words");
        CHECK(json::Dump(SidePanelFiltersToJson(SidePanelFilters{})) == L"{}", "filters json: the empty record is an empty object");
        const auto bad = SidePanelFiltersFromJson(ParseJsonOrNull(LR"({"folders":[{"path":"src\\rel"},{"path":"K:\\a"},{"path":"k:\\A","subfolders":false},7,{"path":"K:\\b","subfolders":"no"}],
            "states":["running","teleporting",3,"waiting"],"tags":["x","X","",5,"y"],"untagged":"yes","draft":1,"favorite":true,"activeWithinMinutes":-5})"));
        CHECK(bad.folders.size() == 2 && bad.folders[0].path == L"K:\\a" && bad.folders[0].includeSubfolders && bad.folders[1].path == L"K:\\b" && bad.folders[1].includeSubfolders,
              "filters json: a relative folder, a duplicate by case and a non-object are dropped; a non-bool 'subfolders' reads as the default (included)");
        CHECK(bad.states == (SidePanelStateBit(SessionState::Running) | SidePanelStateBit(SessionState::WaitingForInput)), "filters json: an unknown state token and a non-string are ignored");
        CHECK(bad.tags.size() == 2 && bad.tags[0] == L"x" && bad.tags[1] == L"y", "filters json: tags deduped by case (the first spelling), blanks and non-strings dropped");
        CHECK(!bad.untagged && !bad.draft && bad.favorite && bad.activeWithinMinutes == 0, "filters json: a non-bool flag is off, a negative window is any time");
        CHECK(SidePanelFiltersFromJson(ParseJsonOrNull(L"{\"activeWithinMinutes\":1.5}")).activeWithinMinutes == 0 && SidePanelFiltersFromJson(ParseJsonOrNull(L"{\"activeWithinMinutes\":99999999}")).activeWithinMinutes == 0,
              "filters json: a fractional or huge window is any time");
        CHECK(!SidePanelFiltersActive(SidePanelFiltersFromJson(ParseJsonOrNull(L"[1,2]"))), "filters json: a non-object reads as no filter");
        SidePanelFilters masked;
        masked.states = 0xFFFFFFFFu;
        CHECK(NormalizeSidePanelFilters(masked).states == kSidePanelAllStateBits, "filters json: bits no state owns are cut on normalizing");
        // The switches (SIDE_PANEL.md section 2l "Pause filter, Resume filter and a chip's click"): a folder's "off", the
        // record's "off" tokens and "paused" - written only while set, read back tolerantly.
        auto switched = f;
        switched.folders[1].off = true;
        switched.offFacets = SidePanelFacetBit(SidePanelFacet::State) | SidePanelFacetBit(SidePanelFacet::Favorite);
        switched.paused = true;
        const auto switchedText = json::Dump(SidePanelFiltersToJson(switched));
        CHECK(SidePanelFiltersFromJson(ParseJsonOrNull(switchedText)) == switched, "filters json: a folder switched off, two chips switched off and the pause round-trip");
        CHECK(switchedText.find(L"\"off\":[\"state\",\"favorite\"]") != std::wstring::npos && switchedText.find(L"\"paused\":true") != std::wstring::npos,
              "filters json: the switched-off chips are stored as their facets' tokens, the pause as a flag");
        CHECK(text.find(L"\"off\"") == std::wstring::npos && text.find(L"\"paused\"") == std::wstring::npos, "filters json: a record with nothing off writes no switch (the object is as before the feature)");
        SidePanelFilters pausedOnly;
        pausedOnly.paused = true;
        CHECK(json::Dump(SidePanelFiltersToJson(pausedOnly)) == L"{}", "filters json: a pause that covers only the typed text is not saved");
        const auto odd = SidePanelFiltersFromJson(ParseJsonOrNull(LR"({"draft":true,"folders":[{"path":"K:\\a","off":"yes"},{"path":"K:\\b","off":true}],"off":["draft","teleport",3,"state"],"paused":"yes"})"));
        CHECK(odd.folders.size() == 2 && !odd.folders[0].off && odd.folders[1].off, "filters json: a non-bool folder switch reads as on; a true one as off");
        CHECK(odd.offFacets == SidePanelFacetBit(SidePanelFacet::Draft) && !odd.paused, "filters json: an unknown token, a non-string and a switch for a facet with no pick are dropped; a non-bool pause is no pause");
        CHECK(!SidePanelFiltersFromJson(ParseJsonOrNull(L"{\"paused\":true}")).paused && SidePanelFiltersFromJson(ParseJsonOrNull(L"{\"paused\":true,\"draft\":true}")).paused,
              "filters json: a pause with no pick is dropped on load (no typed text is saved); beside a pick it is kept");
    }

    // The window record: the key only while a filter is set, and a round trip through the whole record.
    {
        WindowRecord plain;
        plain.windowId = L"w-filters";
        CHECK(SerializeWindowRecord(plain).find(L"sidePanelFilters") == std::wstring::npos, "filters record: an unfiltered window writes no sidePanelFilters key");
        WindowRecord filtered = plain;
        SidePanelAddFolderFilter(filtered.sidePanelFilters, L"K:\\source\\Agentmaster", false);
        filtered.sidePanelFilters.pinned = true;
        const auto text = SerializeWindowRecord(filtered);
        CHECK(text.find(L"sidePanelFilters") != std::wstring::npos, "filters record: a filtered window writes the key");
        const auto back = DeserializeWindowRecord(text);
        CHECK(back.sidePanelFilters == filtered.sidePanelFilters, "filters record: the filters round-trip through the window record");
        CHECK(!SidePanelFiltersActive(DeserializeWindowRecord(L"{\"version\":1,\"window\":{\"windowId\":\"w\",\"sidePanelFilters\":\"nope\"}}").sidePanelFilters),
              "filters record: a sidePanelFilters of the wrong type reads as no filter");
        // The pause and the chips switched off are part of the window's filters: kept across a restart.
        WindowRecord pausedWindow = filtered;
        pausedWindow.sidePanelFilters.paused = true;
        pausedWindow.sidePanelFilters.folders[0].off = true;
        pausedWindow.sidePanelFilters.offFacets = SidePanelFacetBit(SidePanelFacet::Pinned);
        CHECK(DeserializeWindowRecord(SerializeWindowRecord(pausedWindow)).sidePanelFilters == pausedWindow.sidePanelFilters,
              "filters record: the pause and the switched-off chips round-trip through the window record");
        WindowRecord textPause = plain;
        textPause.sidePanelFilters.paused = true; // a pause over the typed text alone
        CHECK(SerializeWindowRecord(textPause).find(L"sidePanelFilters") == std::wstring::npos, "filters record: a pause with no pick writes no sidePanelFilters key");
    }

    // THE CARD'S FILTER MENU (SIDE_PANEL.md section 2l "The card's Filter menu"; the user's request of 2026-11-12): the two
    // facets only a card sets (Branch, ForkFamily), the fork family itself, the Folder submenu's levels and a line's dim
    // hint, and a pick that ADDS to the filter (the user's request of 2026-11-28; it started the filter over before).
    {
        // Branch and ForkFamily as facets of the record.
        {
            SidePanelFilters f;
            f.branches = { L"agentmaster" };
            CHECK(SidePanelFiltersActive(f) && SidePanelActiveFacets(f, false) == SidePanelFacetBit(SidePanelFacet::Branch) && SidePanelFacetPicked(f, SidePanelFacet::Branch),
                  "card facets: a branch alone is the Branch facet");
            f.forkFamiliesOf = { L"11111111-aaaa-bbbb-cccc-000000000001" };
            CHECK(SidePanelActiveFacets(f, false) == (SidePanelFacetBit(SidePanelFacet::Branch) | SidePanelFacetBit(SidePanelFacet::ForkFamily)) && SidePanelFiltersStatusText(f) == L"2 filters on",
                  "card facets: a fork family is a facet of its own (two filters on)");
            CHECK(SidePanelFiltersInEffect(f) == f, "card facets: both apply while nothing is off");
            auto off = f;
            off.offFacets = SidePanelFacetBit(SidePanelFacet::Branch);
            const auto applied = SidePanelFiltersInEffect(off);
            CHECK(applied.branches.empty() && applied.forkFamiliesOf == f.forkFamiliesOf && !SidePanelFacetInEffect(off, SidePanelFacet::Branch) && SidePanelFacetInEffect(off, SidePanelFacet::ForkFamily),
                  "card facets: the branch chip switched off leaves the branch out and the fork family in");
            CHECK((kSidePanelOffFacetBits & SidePanelFacetBit(SidePanelFacet::Branch)) != 0 && (kSidePanelOffFacetBits & SidePanelFacetBit(SidePanelFacet::ForkFamily)) != 0,
                  "card facets: both chips can be switched off by a click");
            auto two = f;
            two.branches = { L"agentmaster", L"main" };
            CHECK(SidePanelFiltersStatusText(two) == L"2 filters on", "card facets: two branches are still ONE filter (one facet), like two states");
            // The matcher.
            auto here = FilterFacts(L"", L"");
            here.branch = L"agentmaster";
            auto elsewhere = FilterFacts(L"", L"");
            elsewhere.branch = L"Agentmaster";
            SidePanelFilters onlyBranch;
            onlyBranch.branches = { L"agentmaster" };
            const SidePanelFilterMatcher bm{ onlyBranch, kNow };
            CHECK(bm.NeedsBranch() && !bm.NeedsForkFamily() && bm.Matches(here, true) && !bm.Matches(elsewhere, true) && !bm.Matches(FilterFacts(L"", L""), true),
                  "card facets matcher: a branch matches exactly - another case and an unknown branch do not");
            // Several branches: OR between them (a pick adds since 2026-11-28), each still exact.
            auto onMain = FilterFacts(L"", L"");
            onMain.branch = L"main";
            SidePanelFilters twoBranches;
            twoBranches.branches = { L"agentmaster", L"main" };
            const SidePanelFilterMatcher tm{ twoBranches, kNow };
            CHECK(tm.Matches(here, true) && tm.Matches(onMain, true) && !tm.Matches(elsewhere, true) && !tm.Matches(FilterFacts(L"", L""), true),
                  "card facets matcher: two branches list the sessions on either, and still nothing in another case or unknown");
            SidePanelFilters onlyFamily;
            onlyFamily.forkFamiliesOf = { L"anchor" };
            const SidePanelFilterMatcher fm{ onlyFamily, kNow };
            auto member = FilterFacts(L"", L"");
            member.inForkFamily = true;
            const uint32_t outsider = fm.Passed(FilterFacts(L"", L""), true);
            CHECK(fm.NeedsForkFamily() && !fm.NeedsBranch() && fm.Matches(member, true) && !fm.Matches(FilterFacts(L"", L""), true) && SidePanelPassesAllBut(outsider, SidePanelFacet::ForkFamily),
                  "card facets matcher: a fork family lists its members alone, and an outsider fails only that facet");
            auto pausedFamily = onlyFamily;
            pausedFamily.paused = true;
            CHECK(!SidePanelFilterMatcher(pausedFamily, kNow).NeedsForkFamily() && SidePanelFilterMatcher(pausedFamily, kNow).Matches(FilterFacts(L"", L""), true),
                  "card facets matcher: a paused fork family constrains nothing and asks for no membership");
            // The chips: after the folders, before the states.
            SidePanelFilters row;
            SidePanelAddFolderFilter(row, L"K:\\source\\Agentmaster", true);
            row.branches = { L"agentmaster" };
            row.forkFamiliesOf = { L"anchor" };
            SidePanelToggleState(row, SidePanelStateBit(SessionState::Running));
            const auto chips = SidePanelFilterChips(row, L"login", false, std::vector<std::wstring>{ L"login page e2e" });
            std::wstring kinds;
            for (const auto& c : chips)
            {
                kinds += std::to_wstring(static_cast<int>(c.kind)) + L" ";
            }
            CHECK(chips.size() == 5 && kinds == L"0 9 10 1 8 ", "card chips: the row reads folder, branch, fork family, states, text");
            CHECK(chips.size() == 5 && chips[1].text == L"agentmaster" && chips[2].text == L"fork family: login page e2e" && chips[2].tip.find(L"login page e2e") != std::wstring::npos,
                  "card chips: the branch chip shows the branch, the family chip the session it is the family of");
            CHECK(SidePanelFilterChips(row, L"").size() == 4 && SidePanelFilterChips(row, L"")[2].text == L"fork family", "card chips: with no name known the family chip reads 'fork family'");
            CHECK(chips.size() == 5 && SidePanelFiltersWithoutChip(row, chips[1]).branches.empty() && SidePanelFiltersWithoutChip(row, chips[1]).forkFamiliesOf == std::vector<std::wstring>({ L"anchor" }) &&
                      SidePanelFiltersWithoutChip(row, chips[2]).forkFamiliesOf.empty() && SidePanelFiltersWithoutChip(row, chips[2]).branches == std::vector<std::wstring>({ L"agentmaster" }),
                  "card chips x: each of the two chips drops its own pick alone");
            bool textOff = false;
            auto toggled = row;
            CHECK(chips.size() == 5 && SidePanelToggleChip(toggled, chips[2], true, textOff) && toggled.offFacets == SidePanelFacetBit(SidePanelFacet::ForkFamily) && SidePanelFilterChips(toggled, L"")[2].off && !SidePanelFilterChips(toggled, L"")[1].off,
                  "card chips: a click on the family chip switches it off alone");
            CHECK(SidePanelChipFacet(SidePanelChipKind::Branch) == SidePanelFacet::Branch && SidePanelChipFacet(SidePanelChipKind::ForkFamily) == SidePanelFacet::ForkFamily, "card chips: the new kinds map to their facets");
            // Several values: ONE chip naming them all (like the State chip), its x dropping them all.
            auto many = row;
            many.branches = { L"agentmaster", L"main" };
            many.forkFamiliesOf = { L"anchor", L"0123456789abcdef" };
            const auto manyChips = SidePanelFilterChips(many, L"", false, std::vector<std::wstring>{ L"login page e2e" });
            CHECK(manyChips.size() == 4 && manyChips[1].text == L"agentmaster or main" && manyChips[1].tip.find(L"any of the git branches agentmaster or main") != std::wstring::npos,
                  "card chips: two branches are one chip that names both");
            CHECK(manyChips.size() == 4 && manyChips[2].text == L"fork family: login page e2e or 01234567" && manyChips[2].tip.find(L"\x201Clogin page e2e\x201D and 01234567") != std::wstring::npos,
                  "card chips: two families are one chip naming each - a title, or (unknown) the id's first 8 characters");
            CHECK(manyChips.size() == 4 && SidePanelFiltersWithoutChip(many, manyChips[1]).branches.empty() && SidePanelFiltersWithoutChip(many, manyChips[2]).forkFamiliesOf.empty(),
                  "card chips x: the chip of several values drops them all");
            // A pick resumes.
            auto pausedRow = row;
            pausedRow.paused = true;
            pausedRow.offFacets = SidePanelFacetBit(SidePanelFacet::Branch);
            auto otherBranch = pausedRow;
            otherBranch.branches = { L"agentmaster", L"main" };
            const auto resumed = SidePanelFiltersAfterPick(pausedRow, otherBranch);
            CHECK(!resumed.paused && resumed.offFacets == 0, "card facets resume: another branch added switches the branch chip on and resumes the row");
            auto noBranch = pausedRow;
            noBranch.branches.clear();
            CHECK(SidePanelFiltersAfterPick(pausedRow, noBranch).paused, "card facets resume: the branch dropped leaves the row paused");
            auto otherFamily = pausedRow;
            otherFamily.forkFamiliesOf = { L"ANCHOR", L"second" };
            CHECK(!SidePanelFiltersAfterPick(pausedRow, otherFamily).paused, "card facets resume: another family added resumes the row");
            auto sameFamily = pausedRow;
            sameFamily.forkFamiliesOf = { L"ANCHOR" };
            CHECK(SidePanelFiltersAfterPick(pausedRow, sameFamily).paused, "card facets resume: the same anchor in another case adds nothing (ids compare folded)");
        }

        // The JSON of the two facets, and what normalizing accepts.
        {
            const auto parse = [](std::wstring_view text) {
                auto v = json::Parse(text);
                return v ? *v : json::Value{};
            };
            SidePanelFilters f;
            f.branches = { L"feature/side-panel" };
            f.forkFamiliesOf = { L"11111111-aaaa-bbbb-cccc-000000000001" };
            f.offFacets = SidePanelFacetBit(SidePanelFacet::Branch) | SidePanelFacetBit(SidePanelFacet::ForkFamily);
            const auto text = json::Dump(SidePanelFiltersToJson(f));
            CHECK(SidePanelFiltersFromJson(parse(text)) == f, "card facets json: the branch, the family's session and both switches round-trip");
            CHECK(text.find(L"\"branch\":\"feature/side-panel\"") != std::wstring::npos && text.find(L"\"forkFamilyOf\":\"11111111-aaaa-bbbb-cccc-000000000001\"") != std::wstring::npos && text.find(L"\"off\":[\"branch\",\"family\"]") != std::wstring::npos,
                  "card facets json: stored as the branch's name, the session's id and the two facets' tokens");
            CHECK(text.find(L"\"branches\"") == std::wstring::npos && text.find(L"\"forkFamiliesOf\"") == std::wstring::npos,
                  "card facets json: ONE value writes no list - the file is what a build of the one-value record wrote");
            const auto odd = SidePanelFiltersFromJson(parse(LR"({"branch":7,"forkFamilyOf":["x"],"draft":true})"));
            CHECK(odd.branches.empty() && odd.forkFamiliesOf.empty() && odd.draft, "card facets json: a branch or an id that is not a string reads as not set");
            // SEVERAL values (a pick adds since 2026-11-28): the first in the one-value key, the whole list beside it.
            SidePanelFilters multi;
            multi.branches = { L"main", L"feature/x" };
            multi.forkFamiliesOf = { L"aaaa", L"bbbb", L"cccc" };
            const auto multiText = json::Dump(SidePanelFiltersToJson(multi));
            CHECK(multiText.find(L"\"branch\":\"main\"") != std::wstring::npos && multiText.find(L"\"branches\":[\"main\",\"feature/x\"]") != std::wstring::npos &&
                      multiText.find(L"\"forkFamilyOf\":\"aaaa\"") != std::wstring::npos && multiText.find(L"\"forkFamiliesOf\":[\"aaaa\",\"bbbb\",\"cccc\"]") != std::wstring::npos,
                  "card facets json: several values write the first as before plus the whole list");
            CHECK(SidePanelFiltersFromJson(parse(multiText)) == multi, "card facets json: several branches and families round-trip");
            // A build that knows only the one-value key reads the first value and keeps the list as residue; its edits are
            // recognized by the list's head.
            const auto stale = SidePanelFiltersFromJson(parse(LR"({"branch":"other","branches":["main","feature/x"],"forkFamilyOf":"AAAA","forkFamiliesOf":["aaaa","bbbb"]})"));
            CHECK(stale.branches == std::vector<std::wstring>({ L"other" }), "card facets json: a list whose head is not the one value (an older build picked another branch) is stale - the one value alone");
            CHECK(stale.forkFamiliesOf == std::vector<std::wstring>({ L"aaaa", L"bbbb" }), "card facets json: an id list's head matches its one value whatever the case");
            const auto dropped = SidePanelFiltersFromJson(parse(LR"({"branches":["main","feature/x"],"draft":true})"));
            CHECK(dropped.branches.empty() && dropped.draft, "card facets json: a list with no one value beside it (an older build cleared the facet) is stale - no branch");
            const auto junk = SidePanelFiltersFromJson(parse(LR"({"branch":"main","branches":"main"})"));
            CHECK(junk.branches == std::vector<std::wstring>({ L"main" }), "card facets json: a list of the wrong type is ignored - the one value stands");
            SidePanelFilters raw;
            raw.branches = { L"  main \t", L"main", L"Main", L"" };
            raw.forkFamiliesOf = { L"abc\ndef", L"ABCD", L"abcd" };
            const auto n = NormalizeSidePanelFilters(raw);
            CHECK(n.branches == std::vector<std::wstring>({ L"main", L"Main" }) && n.forkFamiliesOf == std::vector<std::wstring>({ L"ABCD" }),
                  "card facets normalize: blanks are cut, a value with a line break or none is dropped, a branch kept once exactly (case matters), an id once folded (the first spelling kept)");
            CHECK(SidePanelOneLineOrEmpty(std::wstring(300, L'x'), kSidePanelBranchMaxChars).empty() && SidePanelOneLineOrEmpty(L"   ", 10).empty() && SidePanelOneLineOrEmpty(L"a b", 10) == L"a b",
                  "card facets normalize: a value past the length cap or all blanks is not kept; an inner space is");
        }

        // The fork family: the connected component of the fork links.
        {
            using Links = std::vector<SidePanelForkLink>;
            // root <- a <- a1 ; root <- b ; other <- c ; lone has no link.
            const Links links{ { L"a", L"root" }, { L"a1", L"a" }, { L"b", L"root" }, { L"c", L"other" } };
            const auto family = SidePanelForkFamily(L"a1", links);
            CHECK(family.size() == 4 && family.count(L"a1") && family.count(L"a") && family.count(L"root") && family.count(L"b"), "fork family: a fork, its parent, the root and the root's other fork are one family");
            CHECK(!family.count(L"c") && !family.count(L"other"), "fork family: an unrelated fork pair stays out");
            CHECK(SidePanelForkFamily(L"root", links) == family && SidePanelForkFamily(L"b", links) == family, "fork family: every member's family is the same set");
            const auto alone = SidePanelForkFamily(L"lone", links);
            CHECK(alone.size() == 1 && alone.count(L"lone"), "fork family: a session in no link is a family of one");
            const Links messy{ { L"A", L"Root" }, { L"a", L"ROOT" }, { L"x", L"x" }, { L"", L"root" }, { L"y", L"" } };
            const auto folded = SidePanelForkFamily(L"ROOT", messy);
            CHECK(folded.size() == 2 && folded.count(L"a") && folded.count(L"root"), "fork family: ids compare whatever their case; a duplicate, a self link and a half link are harmless");
            CHECK(SidePanelFoldId(L"11AA-bbCC") == L"11aa-bbcc", "fork family: an id folds its ASCII letters to lower case");
            // SEVERAL families (the facet holds several anchors since 2026-11-28): the union, in one walk.
            const auto both = SidePanelForkFamilies({ L"A1", L"c" }, links);
            CHECK(both.size() == 6 && both.count(L"a1") && both.count(L"root") && both.count(L"b") && both.count(L"c") && both.count(L"other") && !both.count(L"lone"),
                  "fork families: two anchors list both families (any case), nothing else");
            CHECK(SidePanelForkFamilies({ L"a1", L"b" }, links) == family, "fork families: two anchors of one family are that family once");
            const auto withLone = SidePanelForkFamilies({ L"", L"lone", L"lone" }, links);
            CHECK(withLone.size() == 1 && withLone.count(L"lone") && SidePanelForkFamilies({}, links).empty(), "fork families: an empty id is skipped, a repeated anchor is harmless, no anchor is no family");
        }

        // The Folder submenu's levels: the card's folder and each folder above it, the root left out.
        {
            using Levels = std::vector<std::wstring>;
            CHECK(SidePanelFolderLevels(L"K:\\source\\Agentmaster\\e2e") == Levels({ L"K:\\source\\Agentmaster\\e2e", L"K:\\source\\Agentmaster", L"K:\\source" }),
                  "folder levels: the folder, then each parent, nearest first; the drive's root is left out");
            CHECK(SidePanelFolderLevels(L" \"K:/source/Agentmaster/\" ") == Levels({ L"K:\\source\\Agentmaster", L"K:\\source" }), "folder levels: any spelling is trimmed first");
            CHECK(SidePanelFolderLevels(L"K:\\source") == Levels({ L"K:\\source" }), "folder levels: a folder right under the root lists itself alone");
            CHECK(SidePanelFolderLevels(L"K:\\") == Levels({ L"K:\\" }), "folder levels: a card whose folder IS the root still gets that one line");
            CHECK(SidePanelFolderLevels(L"\\\\server\\share\\a\\b") == Levels({ L"\\\\server\\share\\a\\b", L"\\\\server\\share\\a" }), "folder levels: a share's root is left out too");
            CHECK(SidePanelFolderLevels(L"\\\\server\\share") == Levels({ L"\\\\server\\share" }), "folder levels: a share's root itself lists alone");
            CHECK(SidePanelFolderLevels(L"relative\\dir").empty() && SidePanelFolderLevels(L"").empty() && SidePanelFolderLevels(L"K:\\a\\b", 0).empty(), "folder levels: a relative path, nothing, or no room lists nothing");
            CHECK(SidePanelFolderLevels(L"K:\\1\\2\\3\\4\\5\\6\\7\\8\\9\\10").size() == kSidePanelFolderLevelsMax && SidePanelFolderLevels(L"K:\\1\\2\\3\\4", 2) == Levels({ L"K:\\1\\2\\3\\4", L"K:\\1\\2\\3" }),
                  "folder levels: the list is cut at the most levels");
        }

        // A Folder line's dim hint: the whole path while it is short, else its two ends around an ellipsis.
        {
            const std::wstring deep = L"K:\\source\\Agentmaster\\src\\cascadia\\TerminalApp\\AgentMaster\\tests"; // 64 characters
            CHECK(SidePanelFolderHint(L"K:\\source\\Agentmaster") == L"K:\\source\\Agentmaster" && SidePanelFolderHint(std::wstring(kSidePanelFolderHintMaxChars, L'a')).size() == kSidePanelFolderHintMaxChars,
                  "folder hint: a path that fits is shown whole, up to the cap exactly");
            CHECK(SidePanelFolderHint(deep) == L"K:\\source\\\x2026\\AgentMaster\\tests", "folder hint: a deep path keeps the root with its first folder, then as many whole trailing folders as fit");
            CHECK(SidePanelFolderHint(deep).size() <= kSidePanelFolderHintMaxChars && SidePanelFolderHint(deep, 40) == SidePanelFolderHint(deep) &&
                      SidePanelFolderHint(deep, 41) == L"K:\\source\\\x2026\\TerminalApp\\AgentMaster\\tests" && SidePanelFolderHint(deep, 41).size() == 41,
                  "folder hint: never longer than the cap; one more folder shows only once the cap has room for the whole of it");
            // A first folder that would take more than half the room is left out: the hint is the tail alone.
            CHECK(SidePanelFolderHint(L"K:\\a-very-long-first-folder-name\\projects\\webapp\\src") == L"\x2026\\projects\\webapp\\src", "folder hint: a long first folder gives its room to the path's end");
            // The folder's own name longer than the room: cut inside the name, the END kept (it tells the lines apart).
            const std::wstring longLeaf = L"K:\\w\\" + std::wstring(60, L'x') + L"END";
            const std::wstring leafHint = SidePanelFolderHint(longLeaf);
            CHECK(leafHint.size() == kSidePanelFolderHintMaxChars && leafHint.rfind(L"K:\\w\\\x2026", 0) == 0 && leafHint.size() >= 3 && leafHint.compare(leafHint.size() - 3, 3, L"END") == 0,
                  "folder hint: a name longer than the room is cut inside the name, keeping its end");
            CHECK(SidePanelFolderHint(L"\\\\server\\share\\projects\\agentmaster\\worktrees\\feature") == L"\\\\server\\\x2026\\worktrees\\feature", "folder hint: a share keeps its server as the head");
            CHECK(SidePanelFolderHint(deep, 7) == deep && SidePanelFolderHint(L"").empty(), "folder hint: no room for two ends, or nothing, is returned as it is");
            // Every hint is shorter than its path, and ends as the path ends.
            bool shorter = true;
            for (size_t cap = 8; cap < deep.size(); ++cap)
            {
                const std::wstring hint = SidePanelFolderHint(deep, cap);
                shorter = shorter && hint.size() <= cap && hint.size() < deep.size() && hint.back() == deep.back() && hint.find(L'\x2026') != std::wstring::npos;
            }
            CHECK(shorter, "folder hint: at every cap the hint fits, is shorter than the path, holds the ellipsis and ends as the path ends");
        }

        // A pick ADDS to the filter (the user's request of 2026-11-28: "ALL those filters there should not be replacing but
        // appending themselves to existing filter"; a pick started the filter over before).
        {
            const auto pickOf = [](SidePanelCardPickKind kind, std::wstring value, bool subfolders = true, uint32_t stateBit = 0) {
                SidePanelCardPick p;
                p.kind = kind;
                p.value = std::move(value);
                p.includeSubfolders = subfolders;
                p.stateBit = stateBit;
                return p;
            };
            const uint32_t waiting = SidePanelStateBit(SessionState::WaitingForInput);
            const uint32_t running = SidePanelStateBit(SessionState::Running);
            const auto folderPick = pickOf(SidePanelCardPickKind::Folder, L"K:\\source\\Agentmaster\\e2e");
            const auto exactPick = pickOf(SidePanelCardPickKind::Folder, L"K:\\source\\Agentmaster\\e2e", false);
            const auto statePick = pickOf(SidePanelCardPickKind::State, L"", true, waiting);
            const auto tagPick = pickOf(SidePanelCardPickKind::Tag, L"Release");
            const auto untaggedPick = pickOf(SidePanelCardPickKind::Untagged, L"");
            const auto branchPick = pickOf(SidePanelCardPickKind::Branch, L"agentmaster");
            const auto familyPick = pickOf(SidePanelCardPickKind::ForkFamily, L"11111111-AAAA-bbbb-cccc-000000000001");
            // The record of each line: exactly that one thing (the value its click adds).
            const auto folderOnly = SidePanelFiltersForCardPick(folderPick);
            CHECK(folderOnly.folders.size() == 1 && folderOnly.folders[0].includeSubfolders && SidePanelActiveFacets(folderOnly, false) == SidePanelFacetBit(SidePanelFacet::Folder), "card pick: a folder line is that folder with its subfolders, alone");
            CHECK(!SidePanelFiltersForCardPick(exactPick).folders[0].includeSubfolders, "card pick: the 'exactly' line is that folder without its subfolders");
            CHECK(SidePanelFiltersForCardPick(statePick).states == waiting && SidePanelFiltersForCardPick(tagPick).tags == std::vector<std::wstring>({ L"Release" }) && SidePanelFiltersForCardPick(untaggedPick).untagged,
                  "card pick: a state, a tag and Untagged each make their one pick");
            CHECK(SidePanelFiltersForCardPick(branchPick).branches == std::vector<std::wstring>({ L"agentmaster" }) &&
                      SidePanelFiltersForCardPick(familyPick).forkFamiliesOf == std::vector<std::wstring>({ L"11111111-AAAA-bbbb-cccc-000000000001" }),
                  "card pick: a branch and a fork family each make their one pick");
            CHECK(!SidePanelFiltersActive(SidePanelFiltersForCardPick(pickOf(SidePanelCardPickKind::Folder, L"relative"))) && !SidePanelFiltersActive(SidePanelFiltersForCardPick(pickOf(SidePanelCardPickKind::Tag, L"  "))) &&
                      !SidePanelFiltersActive(SidePanelFiltersForCardPick(pickOf(SidePanelCardPickKind::Branch, L""))) && !SidePanelFiltersActive(SidePanelFiltersForCardPick(pickOf(SidePanelCardPickKind::State, L"", true, 1u << 20))),
                  "card pick: a line that names nothing a filter can hold makes no filter");
            CHECK(SidePanelCardPickFacet(SidePanelCardPickKind::Untagged) == SidePanelFacet::Tag && SidePanelCardPickFacet(SidePanelCardPickKind::Folder) == SidePanelFacet::Folder &&
                      SidePanelCardPickFacet(SidePanelCardPickKind::Branch) == SidePanelFacet::Branch && SidePanelCardPickFacet(SidePanelCardPickKind::ForkFamily) == SidePanelFacet::ForkFamily,
                  "card pick: each line lands in its facet - Untagged in By Tag");
            // ADD: beside whatever the filter holds.
            SidePanelFilters busy;
            SidePanelAddFolderFilter(busy, L"K:\\work\\webapp", true);
            SidePanelToggleState(busy, running);
            busy.unread = true;
            busy.branches = { L"main" };
            auto record = busy;
            CHECK(SidePanelApplyCardPick(record, statePick) == SidePanelCardPickOutcome::Added && record.states == (running | waiting) && record.folders == busy.folders && record.unread && record.branches == busy.branches,
                  "card pick add: a second state widens By State (OR); every other pick stays");
            CHECK(SidePanelFiltersStatusText(record) == L"4 filters on" && SidePanelCardPickApplies(record, statePick), "card pick add: still one State filter (four filters on), and the line now reads checked");
            auto added = busy;
            CHECK(SidePanelApplyCardPick(added, folderPick) == SidePanelCardPickOutcome::Added && added.folders.size() == 2 && added.folders[0].path == L"K:\\work\\webapp" && added.folders[1].includeSubfolders,
                  "card pick add: a folder joins the folders already picked (OR)");
            CHECK(SidePanelApplyCardPick(added, tagPick) == SidePanelCardPickOutcome::Added && added.tags == std::vector<std::wstring>({ L"Release" }), "card pick add: a tag");
            CHECK(SidePanelApplyCardPick(added, untaggedPick) == SidePanelCardPickOutcome::Added && added.untagged && added.tags.size() == 1, "card pick add: Untagged beside the tags (OR within By Tag)");
            CHECK(SidePanelApplyCardPick(added, branchPick) == SidePanelCardPickOutcome::Added && added.branches == std::vector<std::wstring>({ L"main", L"agentmaster" }),
                  "card pick add: a second branch widens By Branch (OR), in the order picked");
            CHECK(SidePanelApplyCardPick(added, familyPick) == SidePanelCardPickOutcome::Added && added.forkFamiliesOf.size() == 1, "card pick add: a fork family");
            CHECK(added.unread && added.states == running && SidePanelFiltersStatusText(added) == L"6 filters on", "card pick add: the other picks never moved - six facets now");
            // A pick IN EFFECT is checked, and its click takes that one pick out.
            auto out = record;
            CHECK(SidePanelApplyCardPick(out, statePick) == SidePanelCardPickOutcome::Removed && out.states == running && out.folders == busy.folders && out.unread && out.branches == busy.branches,
                  "card pick take out: a click on the checked line takes that one state out; the other picks stay");
            CHECK(!SidePanelCardPickApplies(out, statePick) && !SidePanelCardPickPicked(out, statePick), "card pick take out: the line then reads unchecked");
            auto lastOne = SidePanelFiltersForCardPick(statePick);
            CHECK(SidePanelApplyCardPick(lastOne, statePick) == SidePanelCardPickOutcome::Removed && lastOne == SidePanelFilters{}, "card pick take out: the filter's only pick taken out leaves no filter");
            // A pick in the filter but OFF reads unchecked, and its click switches it on - and resumes a paused row.
            auto dimmed = record;
            dimmed.offFacets = SidePanelFacetBit(SidePanelFacet::State) | SidePanelFacetBit(SidePanelFacet::Unread);
            CHECK(SidePanelCardPickPicked(dimmed, statePick) && !SidePanelCardPickApplies(dimmed, statePick), "card pick check: a pick whose chip is dimmed is picked but not in effect - unchecked");
            CHECK(SidePanelApplyCardPick(dimmed, statePick) == SidePanelCardPickOutcome::SwitchedOn && dimmed.offFacets == SidePanelFacetBit(SidePanelFacet::Unread) && dimmed.states == (running | waiting),
                  "card pick switch on: the click switches its own chip on; another dimmed chip stays dimmed");
            auto held = record;
            held.paused = true;
            CHECK(!SidePanelCardPickApplies(held, statePick) && SidePanelApplyCardPick(held, statePick) == SidePanelCardPickOutcome::SwitchedOn && !held.paused && held.states == (running | waiting),
                  "card pick switch on: a pick in a paused row resumes the row (a pick resumes)");
            auto pausedAdd = busy;
            pausedAdd.paused = true;
            pausedAdd.offFacets = SidePanelFacetBit(SidePanelFacet::Branch);
            CHECK(SidePanelApplyCardPick(pausedAdd, branchPick) == SidePanelCardPickOutcome::Added && !pausedAdd.paused && pausedAdd.offFacets == 0 && pausedAdd.branches.size() == 2,
                  "card pick add: a pick added to a paused row resumes it and switches its facet's chip on");
            auto dimFolder = busy;
            SidePanelAddFolderFilter(dimFolder, L"K:\\source\\Agentmaster\\e2e", true);
            dimFolder.folders[1].off = true;
            CHECK(!SidePanelCardPickApplies(dimFolder, folderPick) && SidePanelApplyCardPick(dimFolder, folderPick) == SidePanelCardPickOutcome::SwitchedOn && !dimFolder.folders[1].off && dimFolder.folders.size() == 2,
                  "card pick switch on: a dimmed folder picked again is switched on in its place");
            // A folder's two lines: the same folder, two picks.
            auto both = busy;
            CHECK(SidePanelApplyCardPick(both, exactPick) == SidePanelCardPickOutcome::Added && both.folders.size() == 2 && !both.folders[1].includeSubfolders && SidePanelCardPickApplies(both, exactPick) &&
                      !SidePanelCardPickApplies(both, folderPick),
                  "card pick folder: the 'exactly' line adds the folder without its subfolders; its other line reads unchecked");
            CHECK(SidePanelApplyCardPick(both, folderPick) == SidePanelCardPickOutcome::Added && both.folders.size() == 2 && both.folders[1].includeSubfolders,
                  "card pick folder: the other line of a folder already picked takes its place with its own choice (one folder is one pick)");
            // Identity, not spelling.
            SidePanelFilters spelled;
            SidePanelAddFolderFilter(spelled, L"k:/SOURCE/agentmaster/E2E/", true);
            CHECK(SidePanelCardPickApplies(spelled, folderPick) && !SidePanelCardPickApplies(spelled, exactPick), "card pick check: a folder is the same in any spelling; its 'exactly' twin is another pick");
            CHECK(SidePanelApplyCardPick(spelled, folderPick) == SidePanelCardPickOutcome::Removed && spelled.folders.empty(), "card pick take out: a folder in another spelling is taken out by its line");
            SidePanelFilters tagged;
            SidePanelToggleTag(tagged, L"release");
            CHECK(SidePanelCardPickApplies(tagged, tagPick) && SidePanelApplyCardPick(tagged, tagPick) == SidePanelCardPickOutcome::Removed && tagged.tags.empty(), "card pick check: a tag is the same in any case");
            SidePanelFilters family;
            family.forkFamiliesOf = { L"11111111-aaaa-BBBB-cccc-000000000001" };
            CHECK(SidePanelCardPickApplies(family, familyPick), "card pick check: a session id is the same in any case");
            SidePanelFilters caseBranch;
            caseBranch.branches = { L"Agentmaster" };
            CHECK(!SidePanelCardPickPicked(caseBranch, branchPick) && SidePanelApplyCardPick(caseBranch, branchPick) == SidePanelCardPickOutcome::Added && caseBranch.branches.size() == 2,
                  "card pick check: a branch is compared exactly - another case is another branch");
            // A fork family the filter names through OTHER members (SidePanelCardPick::familyAnchors): the line is checked,
            // and its click takes every such anchor out at once.
            SidePanelFilters named;
            named.forkFamiliesOf = { L"parent-of-card", L"other-family", L"fork-of-card" };
            auto cardFamily = pickOf(SidePanelCardPickKind::ForkFamily, L"the-card");
            CHECK(!SidePanelCardPickPicked(named, cardFamily), "card pick family: with no anchor of its family known, the card's own id is not in the filter");
            cardFamily.familyAnchors = { L"PARENT-OF-CARD", L"fork-of-card" };
            CHECK(SidePanelCardPickApplies(named, cardFamily), "card pick family: the filter names the card's family through other members - the line reads checked");
            CHECK(SidePanelApplyCardPick(named, cardFamily) == SidePanelCardPickOutcome::Removed && named.forkFamiliesOf == std::vector<std::wstring>({ L"other-family" }),
                  "card pick family: its click takes out every anchor of that family in one click; another family stays");
            CHECK(SidePanelApplyCardPick(named, cardFamily) == SidePanelCardPickOutcome::Added && named.forkFamiliesOf == std::vector<std::wstring>({ L"other-family", L"the-card" }),
                  "card pick family: clicked again, it adds the card's own id beside the other family");
            // A line that names nothing leaves the record alone, and is never checked.
            auto untouched = busy;
            CHECK(SidePanelApplyCardPick(untouched, pickOf(SidePanelCardPickKind::Folder, L"not a path")) == SidePanelCardPickOutcome::Nothing && untouched == busy, "card pick: a line that names nothing changes nothing");
            CHECK(!SidePanelCardPickPicked(busy, pickOf(SidePanelCardPickKind::Branch, L"")) && !SidePanelCardPickApplies(busy, pickOf(SidePanelCardPickKind::Branch, L"")), "card pick: a line that names nothing is never checked");
        }

        // The Folder line's OWN click (the user's request of 2026-11-14, their pick "Folder + subfolders"): the card's own
        // folder, its full working folder, with its subfolders - the very pick of the submenu's first line; like every line
        // it ADDS since 2026-11-28.
        {
            const std::vector<std::wstring> levels = SidePanelFolderLevels(L"K:\\source\\Agentmaster\\e2e");
            const SidePanelCardPick line = SidePanelFolderLinePick(levels);
            CHECK(line.kind == SidePanelCardPickKind::Folder && line.value == L"K:\\source\\Agentmaster\\e2e" && line.includeSubfolders,
                  "folder line click: the card's own folder (its full path), with its subfolders");
            SidePanelCardPick first;
            first.kind = SidePanelCardPickKind::Folder;
            first.value = levels.front();
            first.includeSubfolders = true;
            CHECK(SidePanelFiltersForCardPick(line) == SidePanelFiltersForCardPick(first), "folder line click: the same filter as the submenu's first line");
            const uint32_t running = SidePanelStateBit(SessionState::Running);
            SidePanelFilters record;
            SidePanelToggleState(record, running);
            CHECK(SidePanelApplyCardPick(record, line) == SidePanelCardPickOutcome::Added && SidePanelCardPickApplies(record, first) && record.states == running && record.folders.size() == 1,
                  "folder line click: it adds the folder beside the filter already set, and the submenu's first line then reads checked");
            CHECK(SidePanelCardPickApplies(record, line) && SidePanelApplyCardPick(record, first) == SidePanelCardPickOutcome::Removed && record.folders.empty() && record.states == running,
                  "folder line click: the line itself reads checked too, and a click on the first line takes out what the folder line added - the state stays");
            SidePanelFilters exactly;
            SidePanelAddFolderFilter(exactly, levels.front(), false);
            CHECK(!SidePanelCardPickApplies(exactly, line), "folder line click: the folder 'exactly' is another filter - the line is not checked");
            SidePanelFilters other;
            SidePanelAddFolderFilter(other, L"K:\\work", true);
            const SidePanelFilters before = other;
            CHECK(SidePanelFolderLinePick({}).value.empty() && SidePanelApplyCardPick(other, SidePanelFolderLinePick({})) == SidePanelCardPickOutcome::Nothing && other == before,
                  "folder line click: no level names nothing, and changes nothing");
        }

        // The TAB menu's Filter (the user's request of 2026-11-14): the menus' names and ids, and what a pick does to a panel
        // that cannot show its cards (their pick "Show the result").
        {
            CHECK(SidePanelFilterMenuName(SidePanelFilterMenu::Card) == L"card menu" && SidePanelFilterMenuName(SidePanelFilterMenu::Tab) == L"tab menu",
                  "tab menu filter: each menu is named in the nav trail, the card menu's words unchanged");
            CHECK(SidePanelFilterMenuAutomationStem(SidePanelFilterMenu::Card) == L"am.side.cardFilter" && SidePanelFilterMenuAutomationStem(SidePanelFilterMenu::Tab) == L"am.tabmenu.filter",
                  "tab menu filter: the card menu keeps its automation ids, the tab menu has a stem of its own");
            const auto shown = SidePanelRevealForTabMenuPick(false, false, L"ignored out of AI mode");
            CHECK(!shown.expand && !shown.leaveAiView && !shown.aiViewKept, "tab menu reveal: a panel that shows its cards is left as it is");
            const auto collapsed = SidePanelRevealForTabMenuPick(true, false, L"");
            CHECK(collapsed.expand && !collapsed.leaveAiView && !collapsed.aiViewKept, "tab menu reveal: a collapsed panel expands");
            const auto aiEmpty = SidePanelRevealForTabMenuPick(false, true, L"");
            CHECK(!aiEmpty.expand && aiEmpty.leaveAiView && !aiEmpty.aiViewKept, "tab menu reveal: an AI view with an empty box goes back to the cards");
            const auto aiBlank = SidePanelRevealForTabMenuPick(false, true, L" \t\r\n ");
            CHECK(aiBlank.leaveAiView && !aiBlank.aiViewKept, "tab menu reveal: blanks alone are no request - the view goes back to the cards");
            const auto aiRequest = SidePanelRevealForTabMenuPick(false, true, L"  sessions about the e2e gate");
            CHECK(!aiRequest.leaveAiView && aiRequest.aiViewKept && !aiRequest.expand, "tab menu reveal: an unsent request keeps the AI view (the user's words are never emptied)");
            const auto both = SidePanelRevealForTabMenuPick(true, true, L"");
            CHECK(both.expand && both.leaveAiView && !both.aiViewKept, "tab menu reveal: collapsed AND in the AI view - both are undone");
            const auto collapsedRequest = SidePanelRevealForTabMenuPick(true, true, L"x");
            CHECK(collapsedRequest.expand && collapsedRequest.aiViewKept && !collapsedRequest.leaveAiView,
                  "tab menu reveal: a kept AI view still expands, so the user sees the request that kept the cards away");
        }
    }

    // By Folder's PICK HISTORY (its hover submenu, SIDE_PANEL.md section 2l "The By Folder submenu"; the user's request of
    // 2026-11-10): repicking moves to the top, the seeding of a window's own filters, the cap, the JSON and the file.
    using History = std::vector<SidePanelFolderFilter>;
    const History start{ { L"K:\\a", true }, { L"K:\\b", false }, { L"K:\\c", true } };
    {
        auto h = SidePanelFolderHistoryAfterPicks(start, History{ { L"K:\\d", true } }, false);
        CHECK(h.size() == 4 && h[0].path == L"K:\\d" && h[1].path == L"K:\\a" && h[3].path == L"K:\\c", "folder history: a new pick goes on top, the rest keep their order");
        h = SidePanelFolderHistoryAfterPicks(start, History{ { L"  k:/C/  ", false } }, false);
        CHECK(h.size() == 3 && h[0].path == L"k:\\C" && !h[0].includeSubfolders && h[1].path == L"K:\\a" && h[2].path == L"K:\\b",
              "folder history: repicking a folder (any spelling) moves it to the top in the new spelling and choice");
        CHECK(SidePanelFolderHistoryAfterPicks(start, History{ { L"K:\\a", true } }, false) == start, "folder history: repicking the top folder as it was changes nothing");
        h = SidePanelFolderHistoryAfterPicks(start, History{ { L"K:\\x", true }, { L"K:\\c", false } }, false);
        CHECK(h.size() == 4 && h[0].path == L"K:\\x" && h[1].path == L"K:\\c" && !h[1].includeSubfolders && h[2].path == L"K:\\a",
              "folder history: several picks at once: the first ends first");
        h = SidePanelFolderHistoryAfterPicks(start, History{ { L"K:\\b", true }, { L"K:\\e", false } }, true);
        CHECK(h.size() == 4 && h[0].path == L"K:\\e" && h[1].path == L"K:\\a" && h[2].path == L"K:\\b" && !h[2].includeSubfolders,
              "folder history: seeding (onlyMissing) adds only an unlisted folder, on top, and leaves a listed one where and as it is");
        h = SidePanelFolderHistoryAfterPicks(start, History{ { L"K:\\y", true }, { L"k:\\Y", false } }, false);
        CHECK(h.size() == 4 && h[0].path == L"K:\\y" && h[0].includeSubfolders, "folder history: two picks of one folder in one call: the first pick wins");
        h = SidePanelFolderHistoryAfterPicks(start, History{ { L"rel\\dir", true }, { L"", true }, { L"\"K:\\q\"", true } }, false);
        CHECK(h.size() == 4 && h[0].path == L"K:\\q", "folder history: a relative or empty pick is skipped; a quoted path loses its quotes");
        History many;
        for (int i = 0; i < 14; ++i)
        {
            many.push_back(SidePanelFolderFilter{ L"K:\\f" + std::to_wstring(i), true });
        }
        h = SidePanelFolderHistoryAfterPicks(many, History{ { L"K:\\new", true } }, false);
        CHECK(h.size() == kSidePanelFolderHistoryMax && h[0].path == L"K:\\new" && h.back().path == L"K:\\f8", "folder history: the cap keeps the newest ten, the oldest fall off");
        h = SidePanelFolderHistoryAfterPicks(many, History{ { L"K:\\f12", false } }, false);
        CHECK(h.size() == kSidePanelFolderHistoryMax && h[0].path == L"K:\\f12" && !h[0].includeSubfolders && h[1].path == L"K:\\f0",
              "folder history: repicking a folder past the cap brings it back to the top, never as a second copy");
        CHECK(NormalizeSidePanelFolderHistory(History{ { L"K:\\a", true }, { L"k:\\A\\", false }, { L"x", true } }) == History({ { L"K:\\a", true } }),
              "folder history: normalizing keeps a folder's first (newest) entry and drops a relative one");
    }
    {
        // json::Parse answers an optional (empty for text that does not parse): a null Value then.
        const auto parseOrNull = [](std::wstring_view text) {
            auto v = json::Parse(text);
            return v ? *v : json::Value{};
        };
        CHECK(SidePanelFolderHistoryFromJson(parseOrNull(json::Dump(SidePanelFolderHistoryToJson(start)))) == start, "folder history json: the history round-trips");
        const auto bad = SidePanelFolderHistoryFromJson(parseOrNull(LR"([{"path":"K:\\a"},{"path":"k:\\A","subfolders":false},7,{"path":"rel"},{"subfolders":true},{"path":"K:\\b","subfolders":"no"}])"));
        CHECK(bad == History({ { L"K:\\a", true }, { L"K:\\b", true } }),
              "folder history json: a duplicate by case, a non-object, a relative or missing path are dropped; a non-bool subfolders reads as included");
        CHECK(SidePanelFolderHistoryFromJson(parseOrNull(L"{\"folders\":[]}")).empty(), "folder history json: anything but an array is no history");
        const auto doc = SerializeFilterFolderHistory(start);
        CHECK(doc.find(L"\"version\"") != std::wstring::npos && DeserializeFilterFolderHistory(doc) == start, "folder history file: the document ({version, folders}) round-trips");
        CHECK(DeserializeFilterFolderHistory(L"").empty() && DeserializeFilterFolderHistory(L"not json").empty() && DeserializeFilterFolderHistory(L"[1]").empty(),
              "folder history file: no text, text that does not parse, or no object reads as no history");
        CHECK(json::Dump(FilterFoldersRoundTrip(parseOrNull(doc))) == json::Dump(parseOrNull(doc)), "folder history file: its round trip of its own document is the document");
    }
    {
        // The file itself, through the `...In` seams on a scratch profile: a direct harness run must never write the live
        // profile's history (AgentmasterStateDir() is the harness's, resolved once per process).
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring dir = std::wstring{ tmp } + L"am-filterfolders-" + NewSessionId();
        std::filesystem::create_directories(std::filesystem::path{ dir });
        const std::wstring file = dir + L"\\filter-folders.json";
        CHECK(LoadFilterFolderHistoryIn(dir).empty(), "folder history file: a fresh profile has no history");
        CHECK(RememberFilterFolderPicksIn(dir, History{}, true).empty() && !std::filesystem::exists(std::filesystem::path{ file }),
              "folder history file: a seeding that adds nothing writes no file");
        RememberFilterFolderPicksIn(dir, History{ { L"K:\\a", true } }, false);
        RememberFilterFolderPicksIn(dir, History{ { L"K:\\b", false } }, false);
        CHECK(LoadFilterFolderHistoryIn(dir) == History({ { L"K:\\b", false }, { L"K:\\a", true } }), "folder history file: picks are kept, the newest first");
        const auto seeded = RememberFilterFolderPicksIn(dir, History{ { L"K:\\a", false }, { L"K:\\c", true } }, true);
        CHECK(seeded == History({ { L"K:\\c", true }, { L"K:\\b", false }, { L"K:\\a", true } }) && LoadFilterFolderHistoryIn(dir) == seeded,
              "folder history file: a seeding adds only the missing folder, on top, and answers what the file now holds");
        const auto repicked = RememberFilterFolderPicksIn(dir, History{ { L"K:\\a", false } }, false);
        CHECK(repicked.size() == 3 && repicked[0].path == L"K:\\a" && !repicked[0].includeSubfolders && LoadFilterFolderHistoryIn(dir) == repicked,
              "folder history file: a repick moves the folder to the top in the file too");
        CHECK(ReadStateFileUtf8(file).text.find(L"\"writer\"") != std::wstring::npos, "folder history file: written as a state document (its writer stamp)");
        std::error_code ec;
        std::filesystem::remove_all(std::filesystem::path{ dir }, ec);
    }

    // The submenu's LINES and their toggle: the record's unlisted folders first (checked), then the history, checked in the
    // record's spelling and choice; a click judged against the record as it is; a line turned off turns back on as it was.
    {
        SidePanelFilters record;
        SidePanelAddFolderFilter(record, L"K:\\z", true); // filters this window, but no history lists it
        SidePanelAddFolderFilter(record, L"k:\\B", true); // the history lists it as K:\b (exactly)
        const auto lines = SidePanelFolderMenuLines(start, record);
        CHECK(lines.size() == 4 && lines[0].path == L"K:\\z" && lines[0].checked, "folder menu: a filtering folder the history lacks is listed first, checked");
        CHECK(lines.size() == 4 && lines[1].path == L"K:\\a" && !lines[1].checked && lines[1].includeSubfolders, "folder menu: an unpicked line shows the history's spelling and choice");
        CHECK(lines.size() == 4 && lines[2].checked && lines[2].path == L"k:\\B" && lines[2].includeSubfolders,
              "folder menu: a line the window filters by is checked, in the record's spelling and choice");
        CHECK(lines.size() == 4 && lines[3].path == L"K:\\c" && !lines[3].checked, "folder menu: the history's order is kept");
        CHECK(SidePanelFolderMenuLines(History{}, SidePanelFilters{}).empty(), "folder menu: nothing picked and nothing filtering: no line");
        if (lines.size() == 4)
        {
            auto rec = record;
            bool on = true;
            CHECK(SidePanelToggleFolderLine(rec, lines[2], on) && !on && rec.folders.size() == 1 && rec.folders[0].path == L"K:\\z", "folder menu: a click on a checked line drops its folder");
            auto line = lines[2];
            CHECK(!SidePanelSyncFolderMenuLine(line, rec) && !line.checked && line.path == L"k:\\B" && line.includeSubfolders,
                  "folder menu: a line turned off keeps its words (it turns back on as it was)");
            CHECK(SidePanelToggleFolderLine(rec, line, on) && on && rec.folders.size() == 2 && rec.folders[1].includeSubfolders,
                  "folder menu: a click on an unchecked line adds its folder with the line's choice");
            CHECK(!SidePanelSyncFolderMenuLine(line, rec) && line.checked, "folder menu: the line turned on reads checked, its words unchanged");
            auto exact = rec;
            SidePanelAddFolderFilter(exact, L"K:\\b", false);
            CHECK(SidePanelSyncFolderMenuLine(line, exact) && !line.includeSubfolders && line.path == L"k:\\B",
                  "folder menu: a held folder whose choice moved: the line adopts the record's and asks for its words to be rewritten");
            auto stale = lines[1]; // drawn unchecked, but the record took the folder meanwhile
            auto took = record;
            SidePanelAddFolderFilter(took, L"K:\\a", true);
            CHECK(SidePanelToggleFolderLine(took, stale, on) && !on && took.folders.size() == 2, "folder menu: a click is judged against the record as it is, never the check drawn");
        }
        auto dropped = record;
        CHECK(SidePanelRemoveFolderFilter(dropped, L" k:/z/ ") && dropped.folders.size() == 1 && !SidePanelRemoveFolderFilter(dropped, L"K:\\nope"),
              "folder menu: removing matches a folder in any spelling; an unheld one changes nothing");
        CHECK(SidePanelFolderLineName(L"K:\\source\\kvnode", false) == L"kvnode (exactly)" && SidePanelFolderLineName(L"K:\\", true) == L"K:\\",
              "folder menu: a line reads like its chip (the leaf, and (exactly) without subfolders)");

        // A line's count rule is the matcher's By Folder verdict for that one folder.
        const SidePanelFolderMenuLine sub{ L"K:\\src", NormDirKey(L"K:\\src"), true, false };
        const SidePanelFolderMenuLine exactly{ L"K:\\src", NormDirKey(L"K:\\src"), false, false };
        CHECK(SidePanelFolderLineCovers(sub, FilterFacts(L"K:\\src\\app", L"")) && !SidePanelFolderLineCovers(exactly, FilterFacts(L"K:\\src\\app", L"")),
              "folder menu: a line with its subfolders covers a folder under it; exactly does not");
        CHECK(SidePanelFolderLineCovers(exactly, FilterFacts(L"C:\\Users\\me", L"k:\\SRC")) && !SidePanelFolderLineCovers(sub, FilterFacts(L"K:\\srcfoo", L"")),
              "folder menu: the inferred folder counts; a sibling that shares a prefix never does");
        bool agree = true;
        for (const bool withSub : { true, false })
        {
            SidePanelFilters only;
            SidePanelAddFolderFilter(only, L"K:\\src", withSub);
            const SidePanelFilterMatcher matcher(only, kNow);
            const auto& line = withSub ? sub : exactly;
            for (const auto* d : { L"K:\\src", L"K:\\src\\a\\b", L"K:\\srcfoo", L"K:\\", L"D:\\src", L"" })
            {
                const auto facts = FilterFacts(d, L"");
                agree = agree && SidePanelFolderLineCovers(line, facts) == ((matcher.Passed(facts, true) & SidePanelFacetBit(SidePanelFacet::Folder)) != 0);
            }
        }
        CHECK(agree, "folder menu: a line's coverage equals the matcher's By Folder verdict for that folder alone (with and without subfolders)");
    }

    // ===== NOT - LEAVE OUT (SIDE_PANEL.md section 2l "NOT: leave out") =====
    // The user's request of 2026-12-05 ("how should we filter with a NOT, so we can NOT active somehow") and their picks from
    // live mockups: a ⊘ beside each row, the Active NOT reading "not active in 1 h", a NOT chip = "not" + a red edge, and the
    // card / tab Filter menu's LEAVE OUT group + the stats circles' right-click.

    // The twins.
    {
        bool pairs = true;
        for (uint32_t i = 0; i < kSidePanelFacetCount; ++i)
        {
            const auto facet = static_cast<SidePanelFacet>(i);
            if (facet == SidePanelFacet::Text)
            {
                pairs = pairs && SidePanelFacetTwin(facet) == SidePanelFacet::Text && !SidePanelIsNotFacet(facet);
                continue;
            }
            const auto twin = SidePanelFacetTwin(facet);
            pairs = pairs && twin != facet && SidePanelFacetTwin(twin) == facet && SidePanelIsNotFacet(facet) != SidePanelIsNotFacet(twin) &&
                    SidePanelFacetPairBits(facet) == (SidePanelFacetBit(facet) | SidePanelFacetBit(twin));
        }
        CHECK(pairs, "filters NOT: every facet but Text has a twin of the other kind, the twin's twin is itself, and a pair's bits are its two");
        CHECK(SidePanelFacetTwin(SidePanelFacet::Active) == SidePanelFacet::NotActive && SidePanelIsNotFacet(SidePanelFacet::NotActive) && !SidePanelIsNotFacet(SidePanelFacet::Active),
              "filters NOT: Active within's twin is the NOT-active facet");
        const uint32_t failsPair = kSidePanelAllFacets & ~SidePanelFacetPairBits(SidePanelFacet::State);
        CHECK(SidePanelPassesAllButMask(failsPair, SidePanelFacetPairBits(SidePanelFacet::State)) && !SidePanelPassesAllBut(failsPair, SidePanelFacet::State),
              "filters NOT: failing a facet and its twin passes 'all but the pair', never 'all but the one'");
    }

    // THE RULE, for every kind: a ⊘ pick hides EXACTLY the sessions the same ✓ pick alone keeps, and only its own NOT bit
    // fails - over a grid of facts with every edge (a closed session, an unknown activity, an unknown branch, the inferred
    // folder, no tags at all, tags in another case).
    {
        struct NotKind
        {
            const char* name;
            SidePanelFilters pick;
            SidePanelFilters leaveOut;
            SidePanelFacet notFacet;
        };
        std::vector<NotKind> kinds;
        const auto add = [&](const char* name, SidePanelFacet notFacet, const auto& set) {
            NotKind k{ name, {}, {}, notFacet };
            set(k.pick, false);
            set(k.leaveOut, true);
            kinds.push_back(std::move(k));
        };
        add("folder", SidePanelFacet::NotFolder, [](SidePanelFilters& f, bool n) { n ? (void)SidePanelAddNotFolderFilter(f, L"K:\\src", true) : (void)SidePanelAddFolderFilter(f, L"K:\\src", true); });
        add("folder exactly", SidePanelFacet::NotFolder, [](SidePanelFilters& f, bool n) { n ? (void)SidePanelAddNotFolderFilter(f, L"K:\\src", false) : (void)SidePanelAddFolderFilter(f, L"K:\\src", false); });
        add("state", SidePanelFacet::NotState, [](SidePanelFilters& f, bool n) { (n ? f.notStates : f.states) = SidePanelStateBit(SessionState::Running) | SidePanelStateBit(SessionState::Done); });
        // Closed tabs, alone and beside a state (the grid holds every state both open and closed, so a rule that judged a closed
        // session by the state its facts carry would miss here).
        add("closed", SidePanelFacet::NotState, [](SidePanelFilters& f, bool n) { (n ? f.notStates : f.states) = kSidePanelClosedStateBit; });
        add("idle or closed", SidePanelFacet::NotState, [](SidePanelFilters& f, bool n) { (n ? f.notStates : f.states) = SidePanelStateBit(SessionState::Idle) | kSidePanelClosedStateBit; });
        add("tag", SidePanelFacet::NotTag, [](SidePanelFilters& f, bool n) { (n ? f.notTags : f.tags).push_back(L"wip"); });
        add("untagged", SidePanelFacet::NotTag, [](SidePanelFilters& f, bool n) { (n ? f.notUntagged : f.untagged) = true; });
        add("draft", SidePanelFacet::NotDraft, [](SidePanelFilters& f, bool n) { (n ? f.notDraft : f.draft) = true; });
        add("unread", SidePanelFacet::NotUnread, [](SidePanelFilters& f, bool n) { (n ? f.notUnread : f.unread) = true; });
        add("pinned", SidePanelFacet::NotPinned, [](SidePanelFilters& f, bool n) { (n ? f.notPinned : f.pinned) = true; });
        add("favorite", SidePanelFacet::NotFavorite, [](SidePanelFilters& f, bool n) { (n ? f.notFavorite : f.favorite) = true; });
        add("active", SidePanelFacet::NotActive, [](SidePanelFilters& f, bool n) { (n ? f.notActiveWithinMinutes : f.activeWithinMinutes) = 60; });
        add("branch", SidePanelFacet::NotBranch, [](SidePanelFilters& f, bool n) { (n ? f.notBranches : f.branches).push_back(L"main"); });
        add("fork family", SidePanelFacet::NotForkFamily, [](SidePanelFilters& f, bool n) { (n ? f.notForkFamiliesOf : f.forkFamiliesOf).push_back(L"anchor-id"); });
        // By Queue: a session is in one number, and in several statuses or none.
        add("queued", SidePanelFacet::NotQueued, [](SidePanelFilters& f, bool n) { (n ? f.notQueued : f.queued) = kSidePanelSomeQueuedBits; });
        add("queue status", SidePanelFacet::NotQueueState, [](SidePanelFilters& f, bool n) { (n ? f.notQueueStates : f.queueStates) = kSidePanelQueueHoldBit | kSidePanelQueueFailedBit; });
        const std::vector<std::wstring> noTags;
        const std::vector<std::wstring> wip{ L"WIP" }; // another case: a tag is matched folded
        const std::vector<std::wstring> bugWip{ L"bug", L"wip" };
        const std::vector<const std::vector<std::wstring>*> tagSets{ nullptr, &noTags, &wip, &bugWip };
        size_t judged = 0;
        const char* firstMiss = nullptr;
        for (const auto& k : kinds)
        {
            const SidePanelFilterMatcher keep{ k.pick, kNow };
            const SidePanelFilterMatcher hide{ k.leaveOut, kNow };
            for (const auto& choice : kSidePanelStateChoices)
            {
                for (const bool closed : { false, true })
                {
                    for (const auto* tags : tagSets)
                    {
                        for (const bool flags : { false, true })
                        {
                            for (const int64_t agoMinutes : { int64_t{ -1 }, int64_t{ 5 }, int64_t{ 120 } })
                            {
                                for (const wchar_t* branch : { L"", L"main", L"dev" })
                                {
                                    for (const int where : { 0, 1, 2 }) // working under K:\src · working elsewhere, inferred K:\SRC · elsewhere
                                    {
                                        for (const bool member : { false, true })
                                        {
                                            auto f = FilterFacts(where == 0 ? L"K:\\src\\a" : L"D:\\work", where == 1 ? L"k:\\SRC" : L"", choice.state, tags);
                                            f.closed = closed;
                                            f.draft = f.unread = f.pinned = f.favorite = flags;
                                            f.lastActivityMs = agoMinutes < 0 ? 0 : kNow - agoMinutes * 60'000;
                                            f.branch = branch;
                                            f.inForkFamily = member; // the caller's verdicts: the same family in both lists
                                            f.inNotForkFamily = member;
                                            f.queue.waiting = flags ? 2u : 0u;
                                            f.queue.states = flags ? (kSidePanelQueueHoldBit | kSidePanelQueuePausedBit) : (member ? kSidePanelQueueFailedBit : 0u);
                                            const bool kept = keep.Matches(f, true);
                                            const uint32_t passed = hide.Passed(f, true);
                                            const bool listed = passed == kSidePanelAllFacets;
                                            const bool onlyItsBit = listed || passed == (kSidePanelAllFacets & ~SidePanelFacetBit(k.notFacet));
                                            if ((kept == listed || !onlyItsBit) && !firstMiss)
                                            {
                                                firstMiss = k.name;
                                            }
                                            ++judged;
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        if (firstMiss)
        {
            std::wprintf(L"    the first kind that missed: %S\n", firstMiss);
        }
        CHECK(!firstMiss && judged == kinds.size() * 6 * 2 * 4 * 2 * 3 * 3 * 3 * 2,
              "filters NOT: for every kind (folder, exactly, state, closed, a state or closed, tag, untagged, the four flags, active, branch, fork family, queued, queue status) a NOT pick hides exactly what its pick alone keeps - and only its own NOT bit fails");
    }

    // THE RANGE (the user's "NOT active"): ✓ Active within 24 h + ⊘ 1 h lists the sessions active today but quiet this hour.
    {
        SidePanelFilters f;
        CHECK(SidePanelSetActiveWithin(f, 1440) && SidePanelSetNotActiveWithin(f, 60) && f.activeWithinMinutes == 1440 && f.notActiveWithinMinutes == 60,
              "filters NOT active: 24 h and NOT 1 h stand together (a range)");
        const SidePanelFilterMatcher m{ f, kNow };
        const auto at = [&](int64_t agoMinutes) {
            auto facts = FilterFacts(L"K:\\a", L"");
            facts.lastActivityMs = agoMinutes < 0 ? 0 : kNow - agoMinutes * 60'000;
            return m.Matches(facts, true);
        };
        CHECK(!at(5) && at(61) && at(23 * 60) && !at(25 * 60) && !at(-1),
              "filters NOT active: the range keeps 1 h < quiet <= 24 h - not the last hour, not older than a day, not an unknown activity");
        const SidePanelFilterMatcher only{ [] { SidePanelFilters n; n.notActiveWithinMinutes = 60; return n; }(), kNow };
        auto quiet = FilterFacts(L"K:\\a", L"");
        quiet.lastActivityMs = kNow - 3 * 24 * 60 * 60'000LL;
        auto busy = FilterFacts(L"K:\\a", L"");
        busy.lastActivityMs = kNow - 2 * 60'000;
        auto unknown = FilterFacts(L"K:\\a", L"");
        CHECK(only.Matches(quiet, true) && !only.Matches(busy, true) && only.Matches(unknown, true),
              "filters NOT active: NOT active in 1 h alone keeps the quiet sessions (and an unknown activity, which no window holds)");
    }

    // The edits: a value is ✓ or ⊘, never both - the newest pick wins.
    {
        const uint32_t idle = SidePanelStateBit(SessionState::Idle);
        SidePanelFilters f;
        CHECK(SidePanelToggleState(f, idle) && SidePanelToggleNotState(f, idle) && f.notStates == idle && f.states == 0,
              "filters NOT edits: leaving a picked state out takes its pick out");
        CHECK(SidePanelToggleState(f, idle) && f.states == idle && f.notStates == 0, "filters NOT edits: picking a left-out state takes its NOT out");
        CHECK(SidePanelToggleState(f, idle) && f.states == 0 && f.notStates == 0, "filters NOT edits: dropping a pick does not bring back a NOT");
        CHECK(SidePanelToggleNotState(f, idle) && SidePanelToggleNotState(f, idle) && f.notStates == 0 && !SidePanelToggleNotState(f, 1u << 20),
              "filters NOT edits: a NOT state toggles off again; a bit no state owns changes nothing");
        CHECK(SidePanelToggleTag(f, L"Release") && SidePanelToggleNotTag(f, L"RELEASE") && f.tags.empty() && f.notTags.size() == 1 && f.notTags[0] == L"RELEASE",
              "filters NOT edits: leaving a tag out (any case) takes its pick out, in the spelling given");
        CHECK(SidePanelToggleTag(f, L"release") && f.notTags.empty() && f.tags.size() == 1, "filters NOT edits: picking it again takes the NOT out");
        CHECK(SidePanelToggleNotTag(f, L"bug") && SidePanelToggleNotTag(f, L"Bug") && f.notTags.empty() && !SidePanelToggleNotTag(f, L"  "),
              "filters NOT edits: a NOT tag toggles off in any case; a blank name changes nothing");
        CHECK(SidePanelToggleUntagged(f) && SidePanelToggleNotUntagged(f) && f.notUntagged && !f.untagged && SidePanelToggleUntagged(f) && f.untagged && !f.notUntagged,
              "filters NOT edits: Untagged and NOT untagged exclude each other");
        CHECK(SidePanelToggleFlag(f, SidePanelFacet::Draft) && SidePanelToggleNotFlag(f, SidePanelFacet::Draft) && f.notDraft && !f.draft &&
                  SidePanelToggleFlag(f, SidePanelFacet::NotDraft) && f.draft && !f.notDraft,
              "filters NOT edits: a flag and its NOT exclude each other (either twin names the flag)");
        CHECK(SidePanelToggleNotFlag(f, SidePanelFacet::Favorite) && f.notFavorite && !SidePanelToggleFlag(f, SidePanelFacet::State) && !SidePanelToggleNotFlag(f, SidePanelFacet::Text),
              "filters NOT edits: the four flags only");
        SidePanelFilters w;
        CHECK(SidePanelSetActiveWithin(w, 60) && SidePanelSetNotActiveWithin(w, 1440) && w.activeWithinMinutes == 0 && w.notActiveWithinMinutes == 1440,
              "filters NOT edits: NOT 24 h after a 1 h window (nothing could be listed) takes the window out");
        CHECK(SidePanelSetActiveWithin(w, 60) && w.notActiveWithinMinutes == 0 && w.activeWithinMinutes == 60,
              "filters NOT edits: a 1 h window after NOT 24 h takes the NOT out");
        CHECK(SidePanelSetNotActiveWithin(w, 60) && w.activeWithinMinutes == 0 && w.notActiveWithinMinutes == 60,
              "filters NOT edits: NOT of the very window picked takes the pick out");
        CHECK(SidePanelSetActiveWithin(w, 60) && w.notActiveWithinMinutes == 0 && !SidePanelSetActiveWithin(w, 60),
              "filters NOT edits: picking the very window left out takes the NOT out; the same pick again changes nothing");
        CHECK(SidePanelSetNotActiveWithin(w, 15) && w.activeWithinMinutes == 60 && SidePanelSetNotActiveWithin(w, kSidePanelActiveMaxMinutes + 1) && w.notActiveWithinMinutes == 0,
              "filters NOT edits: a shorter NOT stands with the window; a NOT past a year reads as none");
        SidePanelFilters d;
        CHECK(SidePanelAddFolderFilter(d, L"K:\\src", true) && SidePanelAddNotFolderFilter(d, L" k:/SRC/ ", false) && d.folders.empty() && d.notFolders.size() == 1 &&
                  !d.notFolders[0].includeSubfolders,
              "filters NOT edits: leaving a picked folder out (any spelling) takes its pick out");
        CHECK(!SidePanelAddNotFolderFilter(d, L"K:\\src", false) && SidePanelAddNotFolderFilter(d, L"K:\\src", true) && d.notFolders.size() == 1 && d.notFolders[0].includeSubfolders,
              "filters NOT edits: the same NOT again changes nothing; another choice takes its place");
        d.notFolders[0].off = true;
        CHECK(SidePanelAddNotFolderFilter(d, L"K:\\src", true) && !d.notFolders[0].off, "filters NOT edits: leaving a dimmed NOT folder out again switches it on");
        CHECK(SidePanelAddFolderFilter(d, L"K:\\SRC", true) && d.notFolders.empty() && d.folders.size() == 1, "filters NOT edits: picking a left-out folder takes its NOT out");
        CHECK(!SidePanelAddNotFolderFilter(d, L"relative\\x", true), "filters NOT edits: a relative path is never left out");
    }

    // Picked, applied and the counts' record: the NOT facets are filters like the others.
    {
        SidePanelFilters f;
        f.notStates = SidePanelStateBit(SessionState::Done);
        CHECK(SidePanelFiltersActive(f) && SidePanelFiltersHaveNot(f) && SidePanelActiveFacets(f, false) == SidePanelFacetBit(SidePanelFacet::NotState),
              "filters NOT applied: a NOT alone is a pick, of its own facet");
        CHECK(SidePanelFiltersNarrow(f) && SidePanelFiltersStatusText(f) == L"1 filter on", "filters NOT applied: it narrows, and counts as a filter");
        f.offFacets = SidePanelFacetBit(SidePanelFacet::NotState);
        CHECK(!SidePanelFiltersNarrow(f) && SidePanelFiltersInEffect(f).notStates == 0 && SidePanelFiltersStatusText(f) == L"1 filter paused",
              "filters NOT applied: its chip switched off leaves it out of what applies");
        f.offFacets = 0;
        (void)SidePanelAddNotFolderFilter(f, L"K:\\src", true);
        f.notFolders[0].off = true;
        CHECK(!SidePanelFacetInEffect(f, SidePanelFacet::NotFolder) && SidePanelFiltersInEffect(f).notFolders.empty() && SidePanelFacetInEffect(f, SidePanelFacet::NotState),
              "filters NOT applied: a NOT folder switched off applies nothing, like a folder");
        f.paused = true;
        const SidePanelFilterMatcher m{ f, kNow };
        CHECK(m.Matches(FilterFacts(L"K:\\src", L"", SessionState::Done), true) && !m.NeedsFolderKeys(), "filters NOT applied: a paused row applies no NOT");
        SidePanelFilters needs;
        needs.notTags = { L"wip" };
        needs.notFavorite = true;
        needs.notUnread = true;
        needs.notBranches = { L"main" };
        needs.notForkFamiliesOf = { L"x" };
        needs.notFolders = { SidePanelFolderFilter{ L"K:\\src", true } };
        const SidePanelFilterMatcher n{ needs, kNow };
        CHECK(n.NeedsTags() && n.NeedsFavorite() && n.NeedsUnread() && n.NeedsBranch() && n.NeedsNotForkFamily() && !n.NeedsForkFamily() && n.NeedsFolderKeys(),
              "filters NOT applied: a NOT asks the caller for the facts it reads");
    }

    // The counts' helpers: a tag's row and a folder's line lift their OWN NOT, never another.
    {
        SidePanelFilters f;
        f.notTags = { L"wip", L"Bug" };
        f.notFolders = { SidePanelFolderFilter{ L"K:\\src", true }, SidePanelFolderFilter{ L"K:\\src\\app", true } };
        const SidePanelFilterMatcher m{ f, kNow };
        const std::vector<std::wstring> wipOnly{ L"WIP" };
        const std::vector<std::wstring> wipBug{ L"wip", L"bug" };
        CHECK(!m.CarriesOtherNotTag(FilterFacts(L"D:\\x", L"", SessionState::Idle, &wipOnly), FoldTagName(L"wip")) &&
                  m.CarriesOtherNotTag(FilterFacts(L"D:\\x", L"", SessionState::Idle, &wipBug), FoldTagName(L"wip")) &&
                  !m.CarriesOtherNotTag(FilterFacts(L"D:\\x", L"", SessionState::Idle, nullptr), FoldTagName(L"wip")),
              "filters NOT counts: a tag row counts a session whose only NOT tag is its own, never one carrying another");
        CHECK(m.OtherNotFolderCovers(FilterFacts(L"K:\\src\\app\\x", L""), NormDirKey(L"K:\\src")) &&
                  !m.OtherNotFolderCovers(FilterFacts(L"K:\\src\\docs", L""), NormDirKey(L"K:\\src")) &&
                  m.OtherNotFolderCovers(FilterFacts(L"K:\\src\\docs", L""), std::wstring{}),
              "filters NOT counts: a folder line lifts its own NOT folder but not another that still covers the session");
    }

    // Normalizing a hand-edited record: ✓ wins where both are picked; the NOT window must be shorter than the window.
    {
        SidePanelFilters raw;
        raw.states = SidePanelStateBit(SessionState::Idle);
        raw.notStates = SidePanelStateBit(SessionState::Idle) | SidePanelStateBit(SessionState::Done) | (1u << 20);
        raw.tags = { L"wip" };
        raw.notTags = { L"WIP", L"bug", L"BUG", L"  " };
        raw.untagged = true;
        raw.notUntagged = true;
        raw.draft = true;
        raw.notDraft = true;
        raw.notUnread = true;
        raw.activeWithinMinutes = 60;
        raw.notActiveWithinMinutes = 60;
        raw.folders = { SidePanelFolderFilter{ L"K:\\src", true } };
        raw.notFolders = { SidePanelFolderFilter{ L"k:/SRC/", false }, SidePanelFolderFilter{ L"K:\\other", true }, SidePanelFolderFilter{ L"K:\\OTHER", false }, SidePanelFolderFilter{ L"rel", true } };
        raw.branches = { L"main" };
        raw.notBranches = { L"main", L"dev", L"dev", L"a\nb" };
        raw.forkFamiliesOf = { L"ABC" };
        raw.notForkFamiliesOf = { L"abc", L"def", L"DEF" };
        raw.offFacets = SidePanelFacetBit(SidePanelFacet::NotPinned) | SidePanelFacetBit(SidePanelFacet::NotUnread);
        const auto n = NormalizeSidePanelFilters(raw);
        CHECK(n.notStates == SidePanelStateBit(SessionState::Done) && n.notTags == std::vector<std::wstring>{ L"bug" } && !n.notUntagged && !n.notDraft && n.notUnread,
              "filters NOT normalize: a NOT of a value also picked goes (the pick wins); unknown bits, blanks and case duplicates go");
        CHECK(n.notActiveWithinMinutes == 0 && n.activeWithinMinutes == 60, "filters NOT normalize: a NOT window not shorter than the window goes");
        CHECK(n.notFolders.size() == 1 && n.notFolders[0].path == L"K:\\other" && n.notBranches == std::vector<std::wstring>{ L"dev" } &&
                  n.notForkFamiliesOf == std::vector<std::wstring>{ L"def" },
              "filters NOT normalize: folders by key (the picked one goes, a relative one goes), branches exactly and one line, families folded");
        CHECK(n.offFacets == SidePanelFacetBit(SidePanelFacet::NotUnread), "filters NOT normalize: a switch with no NOT pick goes");
        SidePanelFilters shorter;
        shorter.activeWithinMinutes = 1440;
        shorter.notActiveWithinMinutes = 60;
        CHECK(NormalizeSidePanelFilters(shorter).notActiveWithinMinutes == 60, "filters NOT normalize: a shorter NOT window stays (a range)");
    }

    // The chips: each NOT right after its twin's place, its words the twin's ("not" drawn apart), its tip "Leaves out ...".
    {
        SidePanelFilters f;
        f.states = SidePanelStateBit(SessionState::Running);
        f.notStates = SidePanelStateBit(SessionState::Idle) | SidePanelStateBit(SessionState::Done);
        f.notTags = { L"wip" };
        f.notUntagged = true;
        f.notActiveWithinMinutes = 60;
        f.notUnread = true;
        f.notFolders = { SidePanelFolderFilter{ L"K:\\source\\stoploss", true }, SidePanelFolderFilter{ L"K:\\catalog", false } };
        f.notBranches = { L"main" };
        f.notForkFamiliesOf = { L"0123456789ab", L"fedcba987654" };
        const auto chips = SidePanelFilterChips(f, L"", false, {}, { L"stoploss tab", L"" });
        std::vector<SidePanelChipKind> kinds;
        std::vector<std::wstring> words;
        for (const auto& chip : chips)
        {
            kinds.push_back(chip.kind);
            words.push_back(SidePanelChipWords(chip));
        }
        CHECK((kinds == std::vector<SidePanelChipKind>{ SidePanelChipKind::NotFolder, SidePanelChipKind::NotFolder, SidePanelChipKind::NotBranch, SidePanelChipKind::NotForkFamily,
                                                        SidePanelChipKind::State, SidePanelChipKind::NotState, SidePanelChipKind::NotTag, SidePanelChipKind::NotUnread,
                                                        SidePanelChipKind::NotActive }),
              "filters NOT chips: each NOT stands right after its pick's place (folders, branch, family, states, tags, flags, window)");
        CHECK((words == std::vector<std::wstring>{ L"not stoploss", L"not catalog (exactly)", L"not main", L"not fork family: stoploss tab or fedcba98", L"Running",
                                                   L"not Idle or Done", L"not wip or untagged", L"not unread", L"not active in 1 h" }),
              "filters NOT chips: the words are 'not' + the pick's words - the user's 'not active in 1 h'");
        CHECK(chips[0].text == L"stoploss" && SidePanelChipIsNot(chips[0].kind) && !SidePanelChipIsNot(chips[4].kind) && chips[8].text == L"active in 1 h",
              "filters NOT chips: a chip's own text has no 'not' (the chip draws it apart, in the NOT color)");
        bool tips = true;
        for (const auto& chip : chips)
        {
            tips = tips && (SidePanelChipIsNot(chip.kind) == (chip.tip.rfind(L"Leaves out", 0) == 0));
        }
        CHECK(tips && chips[6].tip == L"Leaves out the sessions tagged wip, and the ones that carry no tag." && chips[1].folderIndex == 1,
              "filters NOT chips: every NOT chip's tip says what it leaves out; a NOT folder chip knows its folder");
        auto dim = f;
        dim.notFolders[1].off = true;
        dim.offFacets = SidePanelFacetBit(SidePanelFacet::NotTag);
        const auto dimmed = SidePanelFilterChips(dim, L"");
        CHECK(!dimmed[0].off && dimmed[1].off && dimmed[6].off && !dimmed[5].off, "filters NOT chips: a NOT folder's own switch and a NOT facet's switch dim their chip alone");
        dim.paused = true;
        bool allOff = true;
        for (const auto& chip : SidePanelFilterChips(dim, L""))
        {
            allOff = allOff && chip.off;
        }
        CHECK(allOff, "filters NOT chips: a paused row dims the NOT chips too");
        const auto oneFamily = SidePanelFilterChips([] { SidePanelFilters o; o.notForkFamiliesOf = { L"x" }; return o; }(), L"");
        CHECK(oneFamily.size() == 1 && oneFamily[0].text == L"fork family" && oneFamily[0].tip.rfind(L"Leaves out one session", 0) == 0,
              "filters NOT chips: one unnamed NOT family reads 'not fork family'");
    }

    // The NOT chips' click, ✕, Resume and "a pick resumes".
    {
        SidePanelFilters f;
        f.states = SidePanelStateBit(SessionState::Running);
        f.notStates = SidePanelStateBit(SessionState::Done);
        (void)SidePanelAddNotFolderFilter(f, L"K:\\a", true);
        (void)SidePanelAddNotFolderFilter(f, L"K:\\b", true);
        const auto chips = SidePanelFilterChips(f, L"");
        const auto chipOf = [&](SidePanelChipKind kind, size_t index = 0) {
            for (const auto& chip : chips)
            {
                if (chip.kind == kind && chip.folderIndex == index)
                {
                    return chip;
                }
            }
            return SidePanelFilterChip{};
        };
        const auto withoutNotState = SidePanelFiltersWithoutChip(f, chipOf(SidePanelChipKind::NotState));
        CHECK(withoutNotState.notStates == 0 && withoutNotState.states == f.states, "filters NOT chips: a NOT chip's x drops its NOTs alone, the pick stays");
        const auto withoutB = SidePanelFiltersWithoutChip(f, chipOf(SidePanelChipKind::NotFolder, 1));
        CHECK(withoutB.notFolders.size() == 1 && withoutB.notFolders[0].path == L"K:\\a", "filters NOT chips: a NOT folder chip's x drops that folder");
        bool textOff = false;
        auto t = f;
        CHECK(SidePanelToggleChip(t, chipOf(SidePanelChipKind::NotState), false, textOff) && (t.offFacets & SidePanelFacetBit(SidePanelFacet::NotState)) != 0 &&
                  SidePanelToggleChip(t, chipOf(SidePanelChipKind::NotFolder, 1), false, textOff) && t.notFolders[1].off && !t.notFolders[0].off,
              "filters NOT chips: a click switches a NOT chip off - by its facet, a NOT folder by its own switch");
        auto p = f;
        p.paused = true;
        CHECK(SidePanelToggleChip(p, chipOf(SidePanelChipKind::NotFolder, 0), false, textOff) && !p.paused && !p.notFolders[0].off && p.notFolders[1].off &&
                  (p.offFacets & SidePanelFacetBit(SidePanelFacet::NotState)) != 0 && (p.offFacets & SidePanelFacetBit(SidePanelFacet::State)) != 0,
              "filters NOT chips: a click on a NOT chip of a paused row brings it back ALONE");
        auto r = f;
        r.offFacets = SidePanelFacetBit(SidePanelFacet::State) | SidePanelFacetBit(SidePanelFacet::NotState);
        r.notFolders[0].off = r.notFolders[1].off = true;
        bool rt = false;
        CHECK(SidePanelResumeAll(r, false, rt) && r.offFacets == 0 && !r.notFolders[0].off && !r.notFolders[1].off,
              "filters NOT chips: Resume filter with nothing applying switches every chip on, NOT folders too");
        auto before = f;
        before.paused = true;
        before.offFacets = SidePanelFacetBit(SidePanelFacet::NotTag);
        auto added = before;
        added.notTags = { L"wip" };
        const auto resumed = SidePanelFiltersAfterPick(before, added);
        CHECK(!resumed.paused && (resumed.offFacets & SidePanelFacetBit(SidePanelFacet::NotTag)) == 0, "filters NOT pick: a NOT added resumes the row and its chip is on");
        auto removed = before;
        removed.notStates = 0;
        CHECK(SidePanelFiltersAfterPick(before, removed).paused, "filters NOT pick: a NOT taken out resumes nothing");
        auto window = before;
        window.notActiveWithinMinutes = 15;
        CHECK(!SidePanelFiltersAfterPick(before, window).paused, "filters NOT pick: a NOT window set resumes the row");
    }

    // The window record's JSON: new keys only, an older build's view, tolerant reads.
    {
        SidePanelFilters f;
        f.states = SidePanelStateBit(SessionState::Running);
        f.notStates = SidePanelStateBit(SessionState::Idle) | SidePanelStateBit(SessionState::Done);
        f.notTags = { L"wip", L"Bug" };
        f.notUntagged = true;
        f.notDraft = f.notUnread = f.notPinned = f.notFavorite = true;
        f.notActiveWithinMinutes = 60;
        f.notBranches = { L"main", L"dev" };
        f.notForkFamiliesOf = { L"abc" };
        f.notFolders = { SidePanelFolderFilter{ L"K:\\src", false, true }, SidePanelFolderFilter{ L"K:\\b", true } };
        f.offFacets = SidePanelFacetBit(SidePanelFacet::State) | SidePanelFacetBit(SidePanelFacet::NotTag) | SidePanelFacetBit(SidePanelFacet::NotActive);
        const auto o = SidePanelFiltersToJson(f);
        const auto back = SidePanelFiltersFromJson(o);
        CHECK(back == NormalizeSidePanelFilters(f), "filters NOT json: every NOT member and switch survives a save and a load");
        const auto* off = o.Find(L"off");
        const auto* notOff = o.Find(L"notOff");
        CHECK(off && off->arr.size() == 1 && off->arr[0].str == L"state" && notOff && notOff->arr.size() == 2 && notOff->arr[0].str == L"notTag" && notOff->arr[1].str == L"notActive",
              "filters NOT json: the pick chips' switches stay in 'off', the NOT chips' go to 'notOff' (an older build keeps a key it never reads)");
        const auto* notStates = o.Find(L"notStates");
        CHECK(notStates && notStates->arr.size() == 2 && notStates->arr[0].str == L"idle" && notStates->arr[1].str == L"done" &&
                  o.Find(L"notFolders") && o.Find(L"notFolders")->arr[0].BoolAt(L"off", false) && o.NumAt(L"notActiveWithinMinutes", 0) == 60.0,
              "filters NOT json: the states' tokens, a NOT folder's own switch, the window in minutes");
        SidePanelFilters plain;
        plain.states = SidePanelStateBit(SessionState::Running);
        const auto p = SidePanelFiltersToJson(plain);
        bool noNotKey = true;
        for (const auto& [key, value] : p.members)
        {
            noNotKey = noNotKey && key.rfind(L"not", 0) != 0;
        }
        CHECK(noNotKey, "filters NOT json: a record with no NOT writes no NOT key - the object as before the feature");
        // A JSON text as a value (an unparsable one as null, which reads as no filter).
        const auto parse = [](std::wstring_view text) {
            auto v = json::Parse(text);
            return v ? *v : json::Value{};
        };
        // An older build's save: it rewrites 'off' from the tokens it knows and keeps the NOT keys as residue untouched.
        const auto olderView = SidePanelFiltersFromJson(parse(L"{\"states\":[\"running\"],\"off\":[\"state\",\"notTag\"],\"notTags\":[\"wip\"],\"notOff\":[\"notTag\"]}"));
        CHECK(olderView.notTags == std::vector<std::wstring>{ L"wip" } && (olderView.offFacets & SidePanelFacetBit(SidePanelFacet::NotTag)) != 0 &&
                  (olderView.offFacets & SidePanelFacetBit(SidePanelFacet::State)) != 0,
              "filters NOT json: the NOT switch reads from 'notOff' (a NOT token in 'off' is unknown there and ignored)");
        const auto tolerant = SidePanelFiltersFromJson(parse(
            L"{\"notStates\":\"idle\",\"notTags\":[1,\"ok\"],\"notUntagged\":\"yes\",\"notActiveWithinMinutes\":-5,\"notBranches\":{},\"notFolders\":[{\"path\":\"rel\"},3,{\"path\":\"K:\\\\x\",\"subfolders\":\"no\"}],\"notOff\":[\"bogus\",\"notState\"]}"));
        CHECK(tolerant.notStates == 0 && tolerant.notTags == std::vector<std::wstring>{ L"ok" } && !tolerant.notUntagged && tolerant.notActiveWithinMinutes == 0 &&
                  tolerant.notBranches.empty() && tolerant.notFolders.size() == 1 && tolerant.notFolders[0].includeSubfolders && tolerant.offFacets == 0,
              "filters NOT json: wrong types read as not set, a relative folder goes, an unknown or orphan switch reads as on");
        const auto both = SidePanelFiltersFromJson(parse(L"{\"states\":[\"idle\"],\"notStates\":[\"idle\",\"done\"],\"activeWithinMinutes\":60,\"notActiveWithinMinutes\":1440}"));
        CHECK(both.states == SidePanelStateBit(SessionState::Idle) && both.notStates == SidePanelStateBit(SessionState::Done) && both.notActiveWithinMinutes == 0,
              "filters NOT json: a hand-edited record with both keeps the pick (and drops a NOT window that would list nothing)");
    }

    // The card / tab menu's LEAVE OUT lines (negated picks).
    {
        const uint32_t done = SidePanelStateBit(SessionState::Done);
        SidePanelCardPick notDone;
        notDone.kind = SidePanelCardPickKind::State;
        notDone.stateBit = done;
        notDone.negated = true;
        CHECK(SidePanelCardPickFacetOf(notDone) == SidePanelFacet::NotState && SidePanelFiltersForCardPick(notDone).notStates == done && SidePanelFiltersForCardPick(notDone).states == 0,
              "filters NOT card: a LEAVE OUT line's pick lands in the NOT twin");
        SidePanelFilters f;
        f.states = done | SidePanelStateBit(SessionState::Idle);
        CHECK(SidePanelApplyCardPick(f, notDone) == SidePanelCardPickOutcome::Added && f.notStates == done && f.states == SidePanelStateBit(SessionState::Idle),
              "filters NOT card: 'Not Done' adds the NOT and takes Done's pick out, the other states stay");
        CHECK(SidePanelCardPickApplies(f, notDone) && SidePanelApplyCardPick(f, notDone) == SidePanelCardPickOutcome::Removed && f.notStates == 0,
              "filters NOT card: a checked 'Not Done' takes the NOT out");
        (void)SidePanelApplyCardPick(f, notDone);
        f.offFacets = SidePanelFacetBit(SidePanelFacet::NotState);
        CHECK(!SidePanelCardPickApplies(f, notDone) && SidePanelCardPickPicked(f, notDone) && SidePanelApplyCardPick(f, notDone) == SidePanelCardPickOutcome::SwitchedOn &&
                  f.offFacets == 0,
              "filters NOT card: a dimmed NOT is switched on, not added twice");
        SidePanelCardPick doneLine = notDone;
        doneLine.negated = false;
        CHECK(SidePanelApplyCardPick(f, doneLine) == SidePanelCardPickOutcome::Added && (f.states & done) != 0 && f.notStates == 0,
              "filters NOT card: the plain 'State: Done' line on a left-out Done takes the NOT out");
        SidePanelCardPick notTag;
        notTag.kind = SidePanelCardPickKind::Tag;
        notTag.value = L"WIP";
        notTag.negated = true;
        SidePanelFilters g;
        g.tags = { L"wip", L"bug" };
        CHECK(SidePanelApplyCardPick(g, notTag) == SidePanelCardPickOutcome::Added && g.tags == std::vector<std::wstring>{ L"bug" } && g.notTags.size() == 1,
              "filters NOT card: 'Not tagged WIP' takes the wip pick out (any case)");
        SidePanelCardPick notUntagged;
        notUntagged.kind = SidePanelCardPickKind::Untagged;
        notUntagged.negated = true;
        g.untagged = true;
        CHECK(SidePanelApplyCardPick(g, notUntagged) == SidePanelCardPickOutcome::Added && g.notUntagged && !g.untagged, "filters NOT card: 'Not untagged'");
        SidePanelCardPick notMain;
        notMain.kind = SidePanelCardPickKind::Branch;
        notMain.value = L"main";
        notMain.negated = true;
        g.branches = { L"main", L"dev" };
        CHECK(SidePanelApplyCardPick(g, notMain) == SidePanelCardPickOutcome::Added && g.branches == std::vector<std::wstring>{ L"dev" } && g.notBranches == std::vector<std::wstring>{ L"main" },
              "filters NOT card: 'Not on branch main' takes main's pick out");
        SidePanelCardPick notIn;
        notIn.kind = SidePanelCardPickKind::Folder;
        notIn.value = L"K:\\source\\stoploss";
        notIn.negated = true;
        g.folders = { SidePanelFolderFilter{ L"k:/SOURCE/stoploss", false } };
        CHECK(SidePanelApplyCardPick(g, notIn) == SidePanelCardPickOutcome::Added && g.folders.empty() && g.notFolders.size() == 1 && g.notFolders[0].includeSubfolders,
              "filters NOT card: 'Not in stoploss' takes the folder's pick out (by key, any choice)");
        CHECK(SidePanelCardPickApplies(g, notIn) && SidePanelApplyCardPick(g, notIn) == SidePanelCardPickOutcome::Removed && g.notFolders.empty(),
              "filters NOT card: a checked 'Not in' takes the NOT folder out");
        SidePanelCardPick notFamily;
        notFamily.kind = SidePanelCardPickKind::ForkFamily;
        notFamily.value = L"me";
        notFamily.twinFamilyAnchors = { L"Sibling" };
        notFamily.negated = true;
        g.forkFamiliesOf = { L"SIBLING", L"other" };
        CHECK(SidePanelApplyCardPick(g, notFamily) == SidePanelCardPickOutcome::Added && g.forkFamiliesOf == std::vector<std::wstring>{ L"other" } &&
                  g.notForkFamiliesOf == std::vector<std::wstring>{ L"me" },
              "filters NOT card: 'Not this fork family' takes out every pick naming the card's family");
        SidePanelCardPick familyLine;
        familyLine.kind = SidePanelCardPickKind::ForkFamily;
        familyLine.value = L"me";
        familyLine.twinFamilyAnchors = { L"ME" };
        CHECK(SidePanelApplyCardPick(g, familyLine) == SidePanelCardPickOutcome::Added && g.notForkFamiliesOf.empty() && g.forkFamiliesOf.size() == 2,
              "filters NOT card: the plain Fork family line takes the family's NOT out");
        SidePanelCardPick blank;
        blank.kind = SidePanelCardPickKind::Tag;
        blank.value = L"  ";
        blank.negated = true;
        CHECK(SidePanelApplyCardPick(g, blank) == SidePanelCardPickOutcome::Nothing, "filters NOT card: a line that names nothing changes nothing");
    }

    // By Folder's submenu: the NOT folders are lines too, and a line's ⊘ toggles its folder's NOT.
    {
        const std::vector<SidePanelFolderFilter> history{ { L"K:\\a", true }, { L"K:\\b", false } };
        SidePanelFilters f;
        (void)SidePanelAddNotFolderFilter(f, L"K:\\card", true); // a NOT made from a card's menu: not in the history
        (void)SidePanelAddNotFolderFilter(f, L"k:\\B", true);
        (void)SidePanelAddFolderFilter(f, L"K:\\picked", true);
        const auto lines = SidePanelFolderMenuLines(history, f);
        CHECK(lines.size() == 4 && lines[0].path == L"K:\\picked" && lines[0].checked && lines[1].path == L"K:\\card" && lines[1].negated && !lines[1].checked &&
                  lines[2].path == L"K:\\a" && !lines[2].negated && lines[3].negated && lines[3].path == L"k:\\B" && lines[3].includeSubfolders,
              "folder menu NOT: the checked ones, then the NOT folders the history lacks, then the history - a NOT one marked, in its NOT spelling and choice");
        auto t = f;
        bool leftOut = false;
        CHECK(SidePanelToggleNotFolderLine(t, lines[2], leftOut) && leftOut && t.notFolders.size() == 3, "folder menu NOT: a line's NOT leaves its folder out");
        CHECK(SidePanelToggleNotFolderLine(t, lines[2], leftOut) && !leftOut && t.notFolders.size() == 2, "folder menu NOT: and brings it back");
        CHECK(SidePanelToggleNotFolderLine(t, lines[0], leftOut) && leftOut && t.folders.empty(), "folder menu NOT: leaving a checked folder out takes its pick out");
        bool turnedOn = false;
        CHECK(SidePanelToggleFolderLine(t, lines[1], turnedOn) && turnedOn && t.folders.size() == 1 &&
                  std::none_of(t.notFolders.begin(), t.notFolders.end(), [](const SidePanelFolderFilter& x) { return x.path == L"K:\\card"; }),
              "folder menu NOT: a left-out line's own click picks it and takes its NOT out");
        auto line = lines[3];
        line.negated = false;
        CHECK(!SidePanelSyncFolderMenuLine(line, f) && line.negated && !line.checked, "folder menu NOT: a sync marks a left-out folder's line");
    }

    // CLOSED TABS (SIDE_PANEL.md section 2l "Closed tabs"): By State's seventh value. The user's request of 2026-12-24, "Add to
    // sidemenu's filter a row for Closed Tabs which allows to only show closed tabs or exclude filterwise closed tabs", and their
    // pick of its place, "Inside By State".
    const uint32_t idleBit = SidePanelStateBit(SessionState::Idle);
    const uint32_t runningBit = SidePanelStateBit(SessionState::Running);
    // One session twice, open and closed, with the state its record carries: the state must mean nothing once it has no tab.
    const auto openIn = [](SessionState state) { return FilterFacts(L"K:\\a", L"", state); };
    const auto closedFrom = [](SessionState state) {
        auto f = FilterFacts(L"K:\\a", L"", state);
        f.closed = true;
        return f;
    };
    // Which sessions a pair of masks lists: every state's open and closed session, judged by the matcher.
    //   states, notStates - the By State picks and their NOTs.
    //   opens, closeds    - out: the open sessions' state bits it lists, and whether it lists ALL or NONE of the closed ones
    //                       (anything between would mean a closed session's record state was read).
    const auto listedBy = [&](uint32_t states, uint32_t notStates, uint32_t& opens, bool& allClosed, bool& noClosed) {
        SidePanelFilters f;
        f.states = states;
        f.notStates = notStates;
        const SidePanelFilterMatcher m{ f, kNow };
        opens = 0;
        allClosed = noClosed = true;
        for (const auto& choice : kSidePanelStateChoices)
        {
            opens |= m.Matches(openIn(choice.state), true) ? choice.bit : 0u;
            const bool listed = m.Matches(closedFrom(choice.state), true);
            allClosed = allClosed && listed;
            noClosed = noClosed && !listed;
        }
    };
    {
        bool bits = true;
        for (const auto& choice : kSidePanelStateChoices)
        {
            bits = bits && SidePanelStateBitOf(openIn(choice.state)) == choice.bit && SidePanelStateBitOf(closedFrom(choice.state)) == kSidePanelClosedStateBit;
        }
        CHECK(bits, "filters closed: a session's By State value is its state while it has a tab, and Closed alone once it has none");
        uint32_t opens = 0;
        bool all = false;
        bool none = false;
        listedBy(kSidePanelClosedStateBit, 0, opens, all, none);
        CHECK(opens == 0 && all, "filters closed: the pick lists only closed tabs - no open one in any state (the user's 'only show closed tabs')");
        listedBy(0, kSidePanelClosedStateBit, opens, all, none);
        CHECK(opens == kSidePanelSessionStateBits && none, "filters closed: its NOT leaves every closed tab out and no open one (the user's 'exclude filterwise closed tabs')");
        listedBy(idleBit | kSidePanelClosedStateBit, 0, opens, all, none);
        CHECK(opens == idleBit && all, "filters closed: Idle and Closed add up - the idle cards and the closed tabs");
        listedBy(idleBit, 0, opens, all, none);
        CHECK(opens == idleBit && none, "filters closed: Idle alone hides every closed tab, the ones whose record says Idle too (as before the row existed)");
        listedBy(0, idleBit, opens, all, none);
        CHECK(opens == (kSidePanelSessionStateBits & ~idleBit) && all, "filters closed: 'not Idle' never hides a closed tab, whatever its record says");
        listedBy(idleBit, kSidePanelClosedStateBit, opens, all, none);
        CHECK(opens == idleBit && none, "filters closed: Idle and 'not Closed' together - the idle cards alone");
        listedBy(kSidePanelClosedStateBit, runningBit, opens, all, none);
        CHECK(opens == 0 && all, "filters closed: Closed and 'not Running' together - the closed tabs alone");
        listedBy(kSidePanelAllStateBits, 0, opens, all, none);
        CHECK(opens == kSidePanelSessionStateBits && all, "filters closed: every row of By State checked lists everything");
        listedBy(0, kSidePanelAllStateBits, opens, all, none);
        CHECK(opens == 0 && none, "filters closed: every row of By State left out lists nothing");
        listedBy(0, 0, opens, all, none);
        CHECK(opens == kSidePanelSessionStateBits && all, "filters closed: no pick lists both");
        // A state no entry owns (a newer build's, cast from a hand-edited record): no pick and no NOT claims it, open or closed.
        SidePanelFilterFacts unknown = FilterFacts(L"K:\\a", L"", static_cast<SessionState>(200));
        CHECK(SidePanelStateBitOf(unknown) == 0, "filters closed: an open session in an unknown state has no By State value - never Closed's");
        unknown.closed = true;
        CHECK(SidePanelStateBitOf(unknown) == kSidePanelClosedStateBit, "filters closed: ...and a closed one is Closed whatever its record says");
    }

    // The edits: Closed is picked and left out by the states' own rules, and never touches them.
    {
        SidePanelFilters f;
        CHECK(SidePanelToggleState(f, runningBit) && SidePanelToggleState(f, kSidePanelClosedStateBit) && f.states == (runningBit | kSidePanelClosedStateBit),
              "filters closed edits: picked beside a state, both stay");
        CHECK(SidePanelToggleNotState(f, kSidePanelClosedStateBit) && f.states == runningBit && f.notStates == kSidePanelClosedStateBit,
              "filters closed edits: left out, its pick goes and the state's stays (a value is picked or left out, never both)");
        CHECK(SidePanelToggleState(f, kSidePanelClosedStateBit) && f.states == (runningBit | kSidePanelClosedStateBit) && f.notStates == 0,
              "filters closed edits: picked again, its NOT goes");
        CHECK(SidePanelToggleState(f, kSidePanelClosedStateBit) && f.states == runningBit && f.notStates == 0, "filters closed edits: a second click drops it and brings back no NOT");
        CHECK(SidePanelActiveFacets(SidePanelFilters{ {}, kSidePanelClosedStateBit }, false) == SidePanelFacetBit(SidePanelFacet::State), "filters closed edits: it is By State's pick, no facet of its own");
        SidePanelFilters alone;
        (void)SidePanelToggleState(alone, kSidePanelClosedStateBit);
        CHECK(SidePanelFiltersNarrow(alone) && SidePanelFiltersStatusText(alone) == L"1 filter on", "filters closed edits: alone it narrows the list and counts as one filter (the funnel lights)");
        // The pause, the chip's switch, and "a pick resumes" are By State's.
        auto off = alone;
        off.offFacets = SidePanelFacetBit(SidePanelFacet::State);
        CHECK(!SidePanelFiltersNarrow(off) && SidePanelFilterMatcher(off, kNow).Matches(openIn(SessionState::Idle), true), "filters closed edits: its chip switched off, the open cards are listed again");
        SidePanelFilters paused;
        paused.draft = true;
        paused.paused = true;
        auto picked = paused;
        (void)SidePanelToggleState(picked, kSidePanelClosedStateBit);
        CHECK(!SidePanelFiltersAfterPick(paused, picked).paused, "filters closed edits: picking it resumes a paused row, like any pick");
        auto leftOut = paused;
        (void)SidePanelToggleNotState(leftOut, kSidePanelClosedStateBit);
        CHECK(!SidePanelFiltersAfterPick(paused, leftOut).paused, "filters closed edits: so does leaving it out");
        auto dropped = SidePanelFiltersAfterPick(paused, picked);
        dropped.paused = true;
        auto without = dropped;
        (void)SidePanelToggleState(without, kSidePanelClosedStateBit);
        CHECK(SidePanelFiltersAfterPick(dropped, without).paused, "filters closed edits: dropping it resumes nothing");
        SidePanelFilters stray;
        stray.states = kSidePanelClosedStateBit | (1u << 7) | (1u << 20);
        stray.notStates = kSidePanelClosedStateBit | (1u << 7);
        const auto n = NormalizeSidePanelFilters(stray);
        CHECK(n.states == kSidePanelClosedStateBit && n.notStates == 0, "filters closed edits: normalizing keeps Closed, cuts the bits past it, and lets the pick win over its NOT");
    }

    // The list's own question: do By State and its NOT let closed tabs through? Held equal to the matcher over EVERY pair of
    // masks a record can hold (each of the seven values picked, left out or neither: 3^7), with the pause and both switches.
    {
        size_t judged = 0;
        size_t kept = 0;
        bool same = true;
        const auto closedFacts = closedFrom(SessionState::Idle);
        for (uint32_t states = 0; states <= kSidePanelAllStateBits; ++states)
        {
            for (uint32_t notStates = 0; notStates <= kSidePanelAllStateBits; ++notStates)
            {
                if ((states & notStates) != 0)
                {
                    continue; // a value is picked or left out, never both
                }
                for (const bool paused : { false, true })
                {
                    for (const uint32_t offFacets : { 0u, SidePanelFacetBit(SidePanelFacet::State), SidePanelFacetBit(SidePanelFacet::NotState),
                                                      SidePanelFacetBit(SidePanelFacet::State) | SidePanelFacetBit(SidePanelFacet::NotState) })
                    {
                        SidePanelFilters f;
                        f.states = states;
                        f.notStates = notStates;
                        f.paused = paused;
                        f.offFacets = offFacets;
                        const bool keeps = SidePanelStatesKeepClosed(f);
                        same = same && keeps == SidePanelFilterMatcher(f, kNow).Matches(closedFacts, true);
                        kept += keeps ? 1 : 0;
                        ++judged;
                    }
                }
            }
        }
        CHECK(same && judged == 2187 * 8, "filters closed: the one answer for every closed session equals the matcher's, over every By State record there is");
        CHECK(kept > 0 && kept < judged, "filters closed: ...and that sweep met both answers");
    }

    // The counts: Closed's row counts what its pick would list - every other filter applies, By State and its NOT do not.
    {
        const uint32_t statePair = SidePanelFacetPairBits(SidePanelFacet::State);
        SidePanelFilters f;
        f.states = runningBit;
        f.draft = true;
        const SidePanelFilterMatcher m{ f, kNow };
        auto withDraft = closedFrom(SessionState::Idle);
        withDraft.draft = true;
        const auto noDraft = closedFrom(SessionState::Running);
        CHECK(!m.Matches(withDraft, true) && SidePanelPassesAllButMask(m.Passed(withDraft, true), statePair), "filters closed counts: a closed tab hidden by a state pick alone still counts (a click on Closed would list it)");
        CHECK(!SidePanelPassesAllButMask(m.Passed(noDraft, true), statePair), "filters closed counts: one another filter hides does not");
        SidePanelFilters leftOut;
        leftOut.notStates = kSidePanelClosedStateBit;
        CHECK(SidePanelPassesAllButMask(SidePanelFilterMatcher(leftOut, kNow).Passed(noDraft, true), statePair), "filters closed counts: left out, its row still says how many");
    }

    // The chip: one for By State and one for its NOT, Closed's words last; the tooltips say what a closed tab is and where the
    // list's closed tabs come from (the header's Closed).
    {
        const auto chipsOf = [](uint32_t states, uint32_t notStates) {
            SidePanelFilters f;
            f.states = states;
            f.notStates = notStates;
            return SidePanelFilterChips(f, L"");
        };
        const auto only = chipsOf(kSidePanelClosedStateBit, 0);
        CHECK(only.size() == 1 && only[0].kind == SidePanelChipKind::State && only[0].text == L"Closed" && !only[0].off &&
                  only[0].tip.rfind(L"Closed tabs: the sessions open in no tab, which Closed in the header lists below the cards.", 0) == 0,
              "filters closed chip: 'Closed', and its tooltip says what that is");
        const auto both = chipsOf(idleBit | kSidePanelClosedStateBit, 0);
        CHECK(both.size() == 1 && both[0].text == L"Idle or Closed" &&
                  both[0].tip.rfind(L"Sessions that are Idle now, and closed tabs: the sessions open in no tab, which Closed in the header lists below the cards.", 0) == 0,
              "filters closed chip: beside a state - one chip, both named");
        const auto out = chipsOf(0, kSidePanelClosedStateBit);
        CHECK(out.size() == 1 && out[0].kind == SidePanelChipKind::NotState && SidePanelChipWords(out[0]) == L"not Closed" &&
                  out[0].tip.rfind(L"Leaves out the closed tabs: the sessions open in no tab, which Closed in the header lists below the cards.", 0) == 0,
              "filters closed chip: left out - 'not Closed'");
        const auto outBoth = chipsOf(0, idleBit | kSidePanelClosedStateBit);
        CHECK(outBoth.size() == 1 && SidePanelChipWords(outBoth[0]) == L"not Idle or Closed" &&
                  outBoth[0].tip.rfind(L"Leaves out the sessions that are Idle now, and the closed tabs: the sessions open in no tab, which Closed in the header lists below the cards.", 0) == 0,
              "filters closed chip: left out beside a state");
        CHECK(chipsOf(idleBit | runningBit, 0)[0].tip.rfind(L"Sessions that are Running or Idle now.", 0) == 0 && chipsOf(0, idleBit)[0].tip.rfind(L"Leaves out the sessions that are Idle now.", 0) == 0,
              "filters closed chip: without Closed the tooltips are the states' own, unchanged");
        SidePanelFilters f;
        f.states = idleBit | kSidePanelClosedStateBit;
        f.notStates = runningBit;
        const auto withoutPick = SidePanelFiltersWithoutChip(f, SidePanelFilterChips(f, L"")[0]);
        CHECK(withoutPick.states == 0 && withoutPick.notStates == runningBit, "filters closed chip: its x drops the whole By State pick, Closed with it, and leaves the NOT");
        bool textOff = false;
        CHECK(SidePanelToggleChip(f, SidePanelFilterChips(f, L"")[0], false, textOff) && f.offFacets == SidePanelFacetBit(SidePanelFacet::State) && f.states == (idleBit | kSidePanelClosedStateBit),
              "filters closed chip: a click on it switches the By State pick off as one, and keeps it picked");
    }

    // The window record: keys of its own, never a word in the lists an older build writes again from the words it knows.
    {
        const auto parse = [](std::wstring_view text) {
            auto v = json::Parse(text);
            return v ? *v : json::Value{};
        };
        const auto jsonOf = [](uint32_t states, uint32_t notStates) {
            SidePanelFilters f;
            f.states = states;
            f.notStates = notStates;
            return SidePanelFiltersToJson(f);
        };
        const auto only = jsonOf(kSidePanelClosedStateBit, 0);
        CHECK(only.BoolAt(L"closed", false) && !only.Find(L"states") && !only.Find(L"notClosed") && !only.Find(L"notStates"), "filters closed json: the pick alone is \"closed\": true - no empty states list beside it");
        const auto out = jsonOf(0, kSidePanelClosedStateBit);
        CHECK(out.BoolAt(L"notClosed", false) && !out.Find(L"notStates") && !out.Find(L"closed") && !out.Find(L"states"), "filters closed json: left out is \"notClosed\": true, alone too");
        const auto beside = jsonOf(idleBit | kSidePanelClosedStateBit, runningBit);
        const auto* states = beside.Find(L"states");
        CHECK(states && states->arr.size() == 1 && states->arr[0].str == L"idle" && beside.BoolAt(L"closed", false), "filters closed json: beside a state, the list holds the state alone");
        const auto stateOnly = jsonOf(idleBit, runningBit);
        CHECK(!stateOnly.Find(L"closed") && !stateOnly.Find(L"notClosed"), "filters closed json: a record that names no closed tabs writes neither key (as before the feature)");
        bool roundTrips = true;
        for (uint32_t s = 0; s <= kSidePanelAllStateBits; ++s)
        {
            const auto back = SidePanelFiltersFromJson(jsonOf(s, kSidePanelAllStateBits & ~s));
            roundTrips = roundTrips && back.states == s && back.notStates == (kSidePanelAllStateBits & ~s);
        }
        CHECK(roundTrips, "filters closed json: every set of the seven values, picked or left out, survives a save and a load");
        SidePanelFilters off;
        off.states = kSidePanelClosedStateBit;
        off.notStates = idleBit;
        off.offFacets = SidePanelFacetBit(SidePanelFacet::State);
        off.paused = true;
        CHECK(SidePanelFiltersFromJson(SidePanelFiltersToJson(off)) == off, "filters closed json: its chip's switch and the pause are kept with it");
        const auto wrong = SidePanelFiltersFromJson(parse(L"{\"closed\":\"yes\",\"notClosed\":1,\"states\":[\"closed\",\"idle\"],\"notStates\":[\"notClosed\"]}"));
        CHECK(wrong.states == idleBit && wrong.notStates == 0, "filters closed json: anything but true reads as not picked, and the word inside the lists means nothing");
        const auto both = SidePanelFiltersFromJson(parse(L"{\"closed\":true,\"notClosed\":true}"));
        CHECK(both.states == kSidePanelClosedStateBit && both.notStates == 0, "filters closed json: a hand-edited record with both keeps the pick");
        // The whole window record, where the filters live.
        WindowRecord record;
        record.windowId = L"w";
        record.sidePanelFilters.states = kSidePanelClosedStateBit;
        const auto back = DeserializeWindowRecord(SerializeWindowRecord(record));
        CHECK(back.sidePanelFilters == record.sidePanelFilters && SidePanelFiltersActive(back.sidePanelFilters), "filters closed record: Closed picked alone is saved with its window and comes back");
        record.sidePanelFilters = {};
        record.sidePanelFilters.notStates = kSidePanelClosedStateBit;
        CHECK(DeserializeWindowRecord(SerializeWindowRecord(record)).sidePanelFilters == record.sidePanelFilters, "filters closed record: and so is 'not Closed' alone");
    }
}

namespace
{
    // The strip's rule stated a second time, for the exhaustive cross-check of TestSidePanelStripReveal: one flat chain of
    // the cases in the order SIDE_PANEL.md section 2m lists them, changing two flags, where NextSidePanelStripReveal
    // returns early from nested blocks. A slip in either one shows as a disagreement.
    //   now     - the strip's state before the event.
    //   p       - the event.
    //   returns - the state the section's words give.
    SidePanelStripReveal ExpectedStripReveal(SidePanelStripReveal now, const SidePanelStripPointer& p)
    {
        const bool press = p.kind == SidePanelStripPointerKind::Press;
        const bool watch = p.kind == SidePanelStripPointerKind::Watch;
        bool shown = now.shown;
        bool dismissed = now.dismissed;
        if (press && p.onButton)
        {
            // the button's own press changes nothing
        }
        else if (press && now.shown)
        {
            shown = false; // the press belongs to what is under the strip
            dismissed = p.nearStrip;
        }
        else if (press && !p.hovers && p.nearStrip)
        {
            shown = true; // a finger's tap near the edge
            dismissed = false;
        }
        else if (press)
        {
            dismissed = now.dismissed && p.nearStrip; // a mouse press never shows
        }
        else if (watch && !p.hovers)
        {
            // a finger moved no cursor: the watch has nothing to judge
        }
        else if (!p.nearStrip)
        {
            if (!(now.shown && p.lingering))
            {
                shown = false; // away
                dismissed = false;
            }
        }
        else if (!watch && !now.shown)
        {
            if (p.inContact)
            {
                dismissed = true; // a drag passing by
            }
            else if (!now.dismissed && p.hovers)
            {
                shown = true; // the pointer came close
            }
        }
        return { shown, dismissed };
    }

    // A pointer event for the strip's rule, written in one line at the call.
    //   kind      - move, press or the watch's look.
    //   nearStrip - the pointer is near the strip's place.
    //   inContact - a button is held (or the pen / finger touches).
    //   hovers    - a mouse or a pen (false = a finger).
    //   onButton  - (press) it landed on the expand button.
    //   lingering - the after-collapse linger runs.
    //   returns   - the event.
    constexpr SidePanelStripPointer StripEvent(SidePanelStripPointerKind kind, bool nearStrip, bool inContact = false, bool hovers = true, bool onButton = false, bool lingering = false) noexcept
    {
        SidePanelStripPointer p{};
        p.kind = kind;
        p.nearStrip = nearStrip;
        p.inContact = inContact;
        p.hovers = hovers;
        p.onButton = onButton;
        p.lingering = lingering;
        return p;
    }
}

// TestSidePanelStripReveal pins WHEN the collapsed side panel's card shows (AgentMaster/SidePanelStripReveal.h, SIDE_PANEL.md
// sections 2m and 2q; the user's request of 2026-11-12, "The strip should autohide. If mouse comes close by 40pixels the
// strips appears", kept for the 12 x 40 DIP leather card of 2026-11-20 with their reach of "25 DIP"): the geometry - the
// user's 25 measured from the card's inner edge, so 37 DIPs from the docked edge of the content, inclusive, at any height
// (the rule is horizontal: the card is 40 DIPs tall at 80 DIPs down, but approaching the edge anywhere brings it in),
// mirrored docked right, never outside the area, an unmeasured area and every NaN / negative input neutralized, plus a
// seeded mirror sweep; the rule's named cases - the approach, staying and leaving, a drag passing by, a press beside the
// card (it steps aside until the pointer has left), a press on the card, a finger's taps, the watch that only hides, the
// after-collapse linger; all 288 combinations of the inputs against a second statement of the rule and its invariants;
// and one user's whole visit, event by event. (The rule's "strip" names stay from the strip the card replaced.)
void TestSidePanelStripReveal()
{
    std::wprintf(L"Collapsed card auto-hide (SidePanelStripReveal.h, SIDE_PANEL.md sections 2m and 2q):\n");
    using Kind = SidePanelStripPointerKind;
    constexpr double kStrip = kSidePanelCardWidth; // the card's width, the one the app passes (SidePanelLeatherCard.h)
    constexpr double kW = 1000.0;
    constexpr double kH = 600.0;

    // --- the geometry -------------------------------------------------------------------------------------------------
    static_assert(kSidePanelStripRevealDistance == 25.0, "the reveal distance is the user's 25");
    static_assert(kSidePanelCardWidth == 12.0 && kSidePanelCardHeight == 40.0 && kSidePanelCardTop == 80.0,
                  "the card is the user's 12 x 40, 80 below the content's top");
    // Docked left: the card's place is x in [0, 12); "within 25 of it" reaches x = 37, inclusive.
    CHECK(SidePanelStripPointerNear(true, kW, kH, 0.0, 300.0, kStrip), "card near: docked left, the very edge is near");
    CHECK(SidePanelStripPointerNear(true, kW, kH, 6.0, 300.0, kStrip), "card near: docked left, over the card's own column");
    CHECK(SidePanelStripPointerNear(true, kW, kH, 36.75, 300.0, kStrip), "card near: docked left, 24.75 from the card");
    CHECK(SidePanelStripPointerNear(true, kW, kH, 37.0, 300.0, kStrip), "card near: docked left, exactly 25 from the card is still near");
    CHECK(!SidePanelStripPointerNear(true, kW, kH, 37.25, 300.0, kStrip), "card near: docked left, 25.25 from the card is away");
    CHECK(!SidePanelStripPointerNear(true, kW, kH, 500.0, 300.0, kStrip), "card near: docked left, the middle of the content is away");
    CHECK(!SidePanelStripPointerNear(true, kW, kH, 990.0, 300.0, kStrip), "card near: docked left, the OTHER edge is away");
    // Any height along the edge - the user's "as today": the reach is a band along the whole edge, not around the card.
    CHECK(SidePanelStripPointerNear(true, kW, kH, 20.0, 0.0, kStrip) && SidePanelStripPointerNear(true, kW, kH, 20.0, 599.75, kStrip),
          "card near: the top row and the bottom row of the content count like the card's own rows");
    // Outside the content area the pointer is never near, however close to the card's place.
    CHECK(!SidePanelStripPointerNear(true, kW, kH, -0.25, 300.0, kStrip), "card near: a pointer that left through the docked edge (x < 0) is away");
    CHECK(!SidePanelStripPointerNear(true, kW, kH, 20.0, -1.0, kStrip), "card near: over the tab row above the content (y < 0) is away");
    CHECK(!SidePanelStripPointerNear(true, kW, kH, 20.0, 600.0, kStrip), "card near: the first row below the content (y == height) is away");
    CHECK(!SidePanelStripPointerNear(false, kW, kH, 1000.0, 300.0, kStrip), "card near: docked right, the first column past the content (x == width) is away");
    // Docked right: the mirror image.
    CHECK(SidePanelStripPointerNear(false, kW, kH, 999.75, 300.0, kStrip), "card near: docked right, the very edge is near");
    CHECK(SidePanelStripPointerNear(false, kW, kH, 963.0, 300.0, kStrip), "card near: docked right, exactly 25 from the card is still near");
    CHECK(!SidePanelStripPointerNear(false, kW, kH, 962.75, 300.0, kStrip), "card near: docked right, 25.25 from the card is away");
    CHECK(!SidePanelStripPointerNear(false, kW, kH, 10.0, 300.0, kStrip), "card near: docked right, the left edge is away");
    // Nothing to measure against: never near.
    CHECK(!SidePanelStripPointerNear(true, 0.0, kH, 0.0, 300.0, kStrip) && !SidePanelStripPointerNear(true, kW, 0.0, 0.0, 0.0, kStrip),
          "card near: an unmeasured content area (a 0 width or height) has no edge to be near");
    CHECK(!SidePanelStripPointerNear(true, -5.0, kH, 0.0, 300.0, kStrip), "card near: a negative width reads as unmeasured");
    {
        const double nan = std::nan("");
        CHECK(!SidePanelStripPointerNear(true, nan, kH, 10.0, 300.0, kStrip) && !SidePanelStripPointerNear(true, kW, nan, 10.0, 300.0, kStrip) &&
                  !SidePanelStripPointerNear(true, kW, kH, nan, 300.0, kStrip) && !SidePanelStripPointerNear(true, kW, kH, 10.0, nan, kStrip),
              "card near: a NaN size or coordinate is never near");
        // A broken card width or distance counts as 0, it never widens the reach.
        CHECK(SidePanelStripPointerNear(true, kW, kH, 25.0, 300.0, nan) && !SidePanelStripPointerNear(true, kW, kH, 25.25, 300.0, nan),
              "card near: a NaN card width counts as 0 (the reach is the 25 alone)");
        CHECK(SidePanelStripPointerNear(true, kW, kH, 12.0, 300.0, kStrip, nan) && !SidePanelStripPointerNear(true, kW, kH, 12.25, 300.0, kStrip, nan),
              "card near: a NaN distance counts as 0 (only the card's own column is near)");
    }
    CHECK(SidePanelStripPointerNear(true, kW, kH, 25.0, 300.0, -8.0) && !SidePanelStripPointerNear(true, kW, kH, 25.25, 300.0, -8.0),
          "card near: a negative card width counts as 0");
    CHECK(SidePanelStripPointerNear(true, kW, kH, 12.0, 300.0, kStrip, -1.0) && !SidePanelStripPointerNear(true, kW, kH, 12.25, 300.0, kStrip, -1.0),
          "card near: a negative distance counts as 0");
    CHECK(SidePanelStripPointerNear(true, kW, kH, 92.0, 300.0, kStrip, 80.0) && !SidePanelStripPointerNear(true, kW, kH, 92.25, 300.0, kStrip, 80.0),
          "card near: another distance moves the boundary with it (12 + 80)");
    // A content area narrower than the reach: the whole of it is near, from either dock.
    CHECK(SidePanelStripPointerNear(true, 30.0, kH, 29.0, 10.0, kStrip) && SidePanelStripPointerNear(false, 30.0, kH, 0.0, 10.0, kStrip),
          "card near: a content area narrower than 37 is near all over");
    {
        // An infinite width (never produced by layout; a belt): docked left the edge is where it always is, docked right it
        // is infinitely far.
        CHECK(SidePanelStripPointerNear(true, HUGE_VAL, kH, 20.0, 10.0, kStrip) && !SidePanelStripPointerNear(false, HUGE_VAL, kH, 20.0, 10.0, kStrip),
              "card near: an infinite width keeps the left edge and loses the right one");
    }
    {
        // The two docks are mirror images: a pointer x from the left edge docked left reads like one x from the right edge
        // docked right. Quarter-DIP positions and whole sizes, so every subtraction is exact.
        uint64_t seed = 0xA0761D6478BD642Full;
        const auto next = [&seed](uint64_t span) {
            seed += 0x9E3779B97F4A7C15ull;
            uint64_t z = seed;
            z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
            z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
            z ^= z >> 31;
            return z % span;
        };
        size_t cases = 0;
        size_t mirrorBroken = 0; // the docks disagree about mirrored points
        size_t boundaryBroken = 0; // near does not equal "at most 37 from the docked edge"
        for (int i = 0; i < 20000; ++i)
        {
            const double width = static_cast<double>(1 + next(3000));
            const double height = static_cast<double>(1 + next(2000));
            const double quarters = static_cast<double>(1 + next(static_cast<uint64_t>(width) * 4 - 1)); // 1 .. 4*width - 1
            const double x = quarters / 4.0; // strictly inside (0, width)
            const double y = static_cast<double>(next(static_cast<uint64_t>(height)));
            const bool fromLeft = SidePanelStripPointerNear(true, width, height, x, y, kStrip);
            const bool fromRight = SidePanelStripPointerNear(false, width, height, width - x, y, kStrip);
            ++cases;
            if (fromLeft != fromRight)
            {
                ++mirrorBroken;
            }
            if (fromLeft != (x <= 37.0))
            {
                ++boundaryBroken;
            }
        }
        CHECK(cases == 20000 && mirrorBroken == 0, "card near (sweep): docked right is the mirror image of docked left");
        CHECK(boundaryBroken == 0, "card near (sweep): near is exactly 'at most 37 DIPs from the docked edge', whatever the area's size");
    }

    // --- the rule's named cases ----------------------------------------------------------------------------------------
    const SidePanelStripReveal hidden{ false, false };
    const SidePanelStripReveal shown{ true, false };
    const SidePanelStripReveal dismissed{ false, true };

    // The approach: a mouse arriving near the strip, no button held.
    CHECK(NextSidePanelStripReveal(hidden, StripEvent(Kind::Move, true)) == shown, "strip rule: the pointer comes close - the strip shows");
    CHECK(NextSidePanelStripReveal(hidden, StripEvent(Kind::Move, false)) == hidden, "strip rule: a move far from the strip shows nothing");
    // It stays while the pointer is near and goes when the pointer is away.
    CHECK(NextSidePanelStripReveal(shown, StripEvent(Kind::Move, true)) == shown, "strip rule: it stays while the pointer stays near");
    CHECK(NextSidePanelStripReveal(shown, StripEvent(Kind::Move, true, /*inContact*/ true)) == shown, "strip rule: a held button does not hide a strip that shows");
    CHECK(NextSidePanelStripReveal(shown, StripEvent(Kind::Move, false)) == hidden, "strip rule: the pointer moves away - the strip hides, armed again");

    // A drag passing by (a text selection dragged to the first column) never brings it in, and it stays away until the
    // pointer has left and come back.
    CHECK(NextSidePanelStripReveal(hidden, StripEvent(Kind::Move, true, /*inContact*/ true)) == dismissed, "strip rule: a drag arriving near the strip keeps it hidden");
    CHECK(NextSidePanelStripReveal(dismissed, StripEvent(Kind::Move, true)) == dismissed, "strip rule: after that drag, the released pointer moving near still shows nothing");
    CHECK(NextSidePanelStripReveal(dismissed, StripEvent(Kind::Move, false)) == hidden, "strip rule: the pointer leaves - the strip is armed again");
    CHECK(NextSidePanelStripReveal(dismissed, StripEvent(Kind::Move, false, /*inContact*/ true)) == hidden, "strip rule: leaving with the button still held arms it too");

    // A press beside the button belongs to what is under the strip: the strip steps aside.
    CHECK(NextSidePanelStripReveal(shown, StripEvent(Kind::Press, true, true)) == dismissed, "strip rule: a press beside the button hides the strip until the pointer has left");
    CHECK(NextSidePanelStripReveal(shown, StripEvent(Kind::Press, true, true, true, /*onButton*/ true)) == shown, "strip rule: a press ON the button keeps the strip under it");
    CHECK(NextSidePanelStripReveal(dismissed, StripEvent(Kind::Press, true, true)) == dismissed, "strip rule: a second press at the edge (a double-click) keeps it away");
    CHECK(NextSidePanelStripReveal(hidden, StripEvent(Kind::Press, true, true)) == hidden, "strip rule: a mouse press never shows the strip");
    CHECK(NextSidePanelStripReveal(dismissed, StripEvent(Kind::Press, false, true)) == hidden, "strip rule: a press far from the strip arms it (the pointer is away)");

    // A finger cannot hover: its tap near the edge is the approach; a tap beside the button sends the strip away again.
    CHECK(NextSidePanelStripReveal(hidden, StripEvent(Kind::Press, true, true, /*hovers*/ false)) == shown, "strip rule: a finger's tap near the edge shows the strip");
    CHECK(NextSidePanelStripReveal(dismissed, StripEvent(Kind::Press, true, true, false)) == shown, "strip rule: a finger's tap shows it even after it stepped aside");
    CHECK(NextSidePanelStripReveal(shown, StripEvent(Kind::Press, true, true, false)) == dismissed, "strip rule: a finger's tap beside the button hides it");
    CHECK(NextSidePanelStripReveal(shown, StripEvent(Kind::Press, true, true, false, /*onButton*/ true)) == shown, "strip rule: a finger's tap on the button keeps it for the click");
    CHECK(NextSidePanelStripReveal(hidden, StripEvent(Kind::Press, false, true, false)) == hidden, "strip rule: a finger's tap far from the edge shows nothing");
    CHECK(NextSidePanelStripReveal(hidden, StripEvent(Kind::Move, true, true, false)) == dismissed && NextSidePanelStripReveal(hidden, StripEvent(Kind::Move, true, false, false)) == hidden,
          "strip rule: a finger's move never shows the strip");

    // The watch (the cursor read while the strip shows or waits): it hides and arms, it never shows.
    CHECK(NextSidePanelStripReveal(shown, StripEvent(Kind::Watch, true)) == shown, "strip watch: the cursor still near - the strip stays");
    CHECK(NextSidePanelStripReveal(shown, StripEvent(Kind::Watch, false)) == hidden, "strip watch: the cursor left the window - the strip hides");
    CHECK(NextSidePanelStripReveal(dismissed, StripEvent(Kind::Watch, false)) == hidden, "strip watch: the cursor left - a strip that stepped aside is armed again");
    CHECK(NextSidePanelStripReveal(dismissed, StripEvent(Kind::Watch, true)) == dismissed, "strip watch: the cursor still near - it stays stepped aside");
    CHECK(NextSidePanelStripReveal(hidden, StripEvent(Kind::Watch, true)) == hidden, "strip watch: the watch never shows the strip");
    CHECK(NextSidePanelStripReveal(shown, StripEvent(Kind::Watch, false, false, /*hovers*/ false)) == shown, "strip watch: after a finger's tap the cursor proves nothing - the strip stays");

    // The after-collapse linger: the strip shows for a moment wherever the pointer is.
    CHECK(NextSidePanelStripReveal(shown, StripEvent(Kind::Move, false, false, true, false, /*lingering*/ true)) == shown, "strip linger: a move far away does not hide the just-collapsed strip");
    CHECK(NextSidePanelStripReveal(shown, StripEvent(Kind::Watch, false, false, true, false, true)) == shown, "strip linger: nor does the watch");
    CHECK(NextSidePanelStripReveal(shown, StripEvent(Kind::Watch, false)) == hidden, "strip linger: once it is over, the watch hides the strip");
    CHECK(NextSidePanelStripReveal(shown, StripEvent(Kind::Press, false, true, true, false, true)) == hidden, "strip linger: a press far from the strip ends it at once, armed");
    CHECK(NextSidePanelStripReveal(shown, StripEvent(Kind::Press, true, true, true, false, true)) == dismissed, "strip linger: a press beside the button ends it, stepped aside");
    CHECK(NextSidePanelStripReveal(shown, StripEvent(Kind::Press, true, true, true, true, true)) == shown, "strip linger: a press on the button keeps it for the click");
    CHECK(NextSidePanelStripReveal(hidden, StripEvent(Kind::Move, false, false, true, false, true)) == hidden && NextSidePanelStripReveal(hidden, StripEvent(Kind::Watch, true, false, true, false, true)) == hidden,
          "strip linger: lingering never SHOWS a hidden strip");

    // --- every combination against the second statement and the invariants ----------------------------------------------
    {
        const SidePanelStripReveal states[] = { hidden, shown, dismissed }; // shown + dismissed is not a state
        const Kind kinds[] = { Kind::Move, Kind::Press, Kind::Watch };
        size_t cases = 0;
        size_t disagree = 0; // the rule and its second statement differ
        size_t bothFlags = 0; // shown and dismissed at once
        size_t watchShowed = 0; // the watch turned a hidden strip on
        size_t mousePressShowed = 0; // a mouse or pen press turned a hidden strip on
        size_t showedFromAfar = 0; // a hidden strip turned on with the pointer away
        size_t buttonPressChanged = 0; // a press on the button changed anything
        size_t awayKept = 0; // an away pointer (no linger, a hovering device) left the strip shown or dismissed
        for (const auto& state : states)
        {
            for (const auto kind : kinds)
            {
                for (unsigned bits = 0; bits < 32; ++bits)
                {
                    const auto p = StripEvent(kind, (bits & 1u) != 0, (bits & 2u) != 0, (bits & 4u) != 0, (bits & 8u) != 0, (bits & 16u) != 0);
                    const auto got = NextSidePanelStripReveal(state, p);
                    const auto want = ExpectedStripReveal(state, p);
                    ++cases;
                    if (!(got == want))
                    {
                        ++disagree;
                        std::wprintf(L"    state %d/%d kind %d bits 0x%02X: got %d/%d, expected %d/%d (shown/dismissed)\n",
                                     state.shown ? 1 : 0,
                                     state.dismissed ? 1 : 0,
                                     static_cast<int>(kind),
                                     bits,
                                     got.shown ? 1 : 0,
                                     got.dismissed ? 1 : 0,
                                     want.shown ? 1 : 0,
                                     want.dismissed ? 1 : 0);
                    }
                    bothFlags += (got.shown && got.dismissed) ? 1 : 0;
                    watchShowed += (kind == Kind::Watch && !state.shown && got.shown) ? 1 : 0;
                    mousePressShowed += (kind == Kind::Press && p.hovers && !state.shown && got.shown) ? 1 : 0;
                    showedFromAfar += (!state.shown && got.shown && !p.nearStrip) ? 1 : 0;
                    buttonPressChanged += (kind == Kind::Press && p.onButton && !(got == state)) ? 1 : 0;
                    awayKept += (kind != Kind::Press && !p.nearStrip && !p.lingering && p.hovers && !(got == hidden)) ? 1 : 0;
                }
            }
        }
        CHECK(cases == 288 && disagree == 0, "strip rule: all 288 combinations match the second statement of the rule");
        CHECK(bothFlags == 0, "strip rule: never shown and stepped aside at once");
        CHECK(watchShowed == 0, "strip rule: the watch never shows the strip");
        CHECK(mousePressShowed == 0, "strip rule: a mouse or pen press never shows the strip");
        CHECK(showedFromAfar == 0, "strip rule: the strip never appears while the pointer is away");
        CHECK(buttonPressChanged == 0, "strip rule: a press on the button never changes the strip");
        CHECK(awayKept == 0, "strip rule: an away pointer (no linger) always leaves the strip hidden and armed");
    }

    // --- one visit, event by event --------------------------------------------------------------------------------------
    {
        // The pointer positions go through the real geometry (docked left, a 1000 x 600 content area; the card spans rows
        // 80..120, so the y of 300 used here is BELOW it: every press here is beside the card, never on it).
        const auto at = [&](double x) { return SidePanelStripPointerNear(true, kW, kH, x, 300.0, kStrip); };
        SidePanelStripReveal s{}; // a window that opens with its panel collapsed: hidden
        s = NextSidePanelStripReveal(s, StripEvent(Kind::Move, at(400.0)));
        CHECK(s == hidden, "card visit: working in the middle of the terminal - nothing shows");
        s = NextSidePanelStripReveal(s, StripEvent(Kind::Move, at(38.0)));
        CHECK(s == hidden, "card visit: 26 from the card - still nothing");
        s = NextSidePanelStripReveal(s, StripEvent(Kind::Move, at(35.0)));
        CHECK(s == shown, "card visit: 23 from the card - it shows");
        s = NextSidePanelStripReveal(s, StripEvent(Kind::Move, at(6.0)));
        CHECK(s == shown, "card visit: in the card's own column - it stays");
        // A click on the terminal's first column, below the card: the card steps aside for it.
        s = NextSidePanelStripReveal(s, StripEvent(Kind::Press, at(6.0), true));
        CHECK(s == dismissed, "card visit: a click beside the card - it steps aside");
        s = NextSidePanelStripReveal(s, StripEvent(Kind::Move, at(8.0), true));
        s = NextSidePanelStripReveal(s, StripEvent(Kind::Move, at(20.0)));
        CHECK(s == dismissed, "card visit: selecting and moving at the edge - it stays away");
        s = NextSidePanelStripReveal(s, StripEvent(Kind::Move, at(200.0)));
        CHECK(s == hidden, "card visit: the pointer leaves the edge - armed again");
        s = NextSidePanelStripReveal(s, StripEvent(Kind::Move, at(30.0)));
        CHECK(s == shown, "card visit: back at the edge - it shows again");
        // The pointer leaves the window through the edge: no move reaches the content, the watch sees it.
        s = NextSidePanelStripReveal(s, StripEvent(Kind::Watch, at(-80.0)));
        CHECK(s == hidden, "card visit: the pointer left the window through the edge - the watch hides the card");
        // Back in, onto the card, and a click on it: the card is still there for the click.
        s = NextSidePanelStripReveal(s, StripEvent(Kind::Move, at(8.0)));
        s = NextSidePanelStripReveal(s, StripEvent(Kind::Press, at(8.0), true, true, /*onButton*/ true));
        CHECK(s == shown, "card visit: the click on the card finds it shown (its click expands the panel)");
    }

    // constexpr: both functions are pure and usable at compile time.
    {
        static_assert(SidePanelStripPointerNear(true, 1000.0, 600.0, 37.0, 0.0, 12.0), "25 DIPs from the 12 DIP card is near");
        static_assert(!SidePanelStripPointerNear(true, 1000.0, 600.0, 38.0, 0.0, 12.0), "26 DIPs from it is away");
        static_assert(NextSidePanelStripReveal(SidePanelStripReveal{}, StripEvent(SidePanelStripPointerKind::Move, true)).shown, "an approach shows the strip");
        static_assert(!NextSidePanelStripReveal(SidePanelStripReveal{}, StripEvent(SidePanelStripPointerKind::Watch, true)).shown, "the watch never does");
        static_assert(kSidePanelStripCollapseLingerMs >= 1000 && kSidePanelStripCollapseLingerMs <= 3000,
                      "the after-collapse linger is long enough to be seen (1 s) and short enough not to read as stuck (3 s)");
    }
}

// ---- TestSidePanelLeatherCard (AgentMaster/SidePanelLeatherCard.h) --------------------------------------------------
// The collapsed card's look and place (the file header has the list). The reference values in section 6 were computed by a
// separate port of the mocks' leather.js (JavaScript's 32-bit Math.imul semantics, cross-checked against Node on the hash),
// not by this C++: the app's grain must be the grain the user chose from.
void TestSidePanelLeatherCard()
{
    std::wprintf(L"Collapsed card leather (SidePanelLeatherCard.h, SIDE_PANEL.md section 2q):\n");
    using State = SidePanelCardState;

    // --- 1. the size and the place: the user's numbers -----------------------------------------------------------------
    static_assert(kSidePanelCardWidth == 12.0 && kSidePanelCardHeight == 40.0, "the card is the user's 12 x 40");
    static_assert(kSidePanelCardTop == 80.0, "the card's top is the user's 80 below the content's top");

    // --- 2. the settings word -------------------------------------------------------------------------------------------
    CHECK(SidePanelCardLeatherToken(SidePanelCardLeather::Cognac) == L"cognac" && SidePanelCardLeatherToken(SidePanelCardLeather::Charcoal) == L"charcoal",
          "leather word: each leather has its word");
    CHECK(SidePanelCardLeatherFromToken(L"cognac") == SidePanelCardLeather::Cognac && SidePanelCardLeatherFromToken(L"charcoal") == SidePanelCardLeather::Charcoal,
          "leather word: each word reads back as its leather");
    CHECK(SidePanelCardLeatherFromToken(L"") == SidePanelCardLeather::Cognac && SidePanelCardLeatherFromToken(L"Charcoal") == SidePanelCardLeather::Cognac &&
              SidePanelCardLeatherFromToken(L"oxblood") == SidePanelCardLeather::Cognac,
          "leather word: empty, a wrong case or an unknown leather reads as the default (Cognac)");
    CHECK(SidePanelCardLeatherToken(static_cast<SidePanelCardLeather>(7)) == L"cognac", "leather word: an out-of-range value writes the default's word");
    static_assert(static_cast<int>(SidePanelCardLeather::Cognac) == 0 && static_cast<int>(SidePanelCardLeather::Charcoal) == 1,
                  "the leathers' integers are the cog box's item order");

    // --- 3. each leather's numbers, as the chosen mocks drew them --------------------------------------------------------
    const auto cognac = SidePanelLeatherSpecFor(SidePanelCardLeather::Cognac);
    const auto charcoal = SidePanelLeatherSpecFor(SidePanelCardLeather::Charcoal);
    CHECK(cognac.bodyTop == 0xFFB8743Du && cognac.bodyBottom == 0xFF8A4A20u && cognac.edge == 0xFF4A240Cu && cognac.stitchColor == 0xFFF3E4C2u,
          "leather 1 (Cognac & Cream): the mock's body, rim and cream thread");
    CHECK(cognac.stitchLayout == SidePanelStitchLayout::Closed && cognac.stitchInset == 2.5 && cognac.stitchThickness == 1.0 &&
              cognac.stitchDash == 1.7 && cognac.stitchGap == 1.3 && cognac.radius == 4.0,
          "leather 1: thread all round, 2.5 in, 1.7 stitch / 1.3 gap, corners of 4");
    CHECK(cognac.grainAmp == 0.09 && cognac.grainCell == 2.1 && cognac.grainSeed == 11 && cognac.gloss == 0.12 && cognac.glossEnd == 0.5,
          "leather 1: the mock's grain and gloss");
    CHECK(cognac.chevronColor == 0xFF5A2B0Fu && cognac.chevronLip == 0x8CE2A06Au && cognac.chevronWidth == 1.15 && cognac.chevronLipDy == 0.65,
          "leather 1: the debossed chevron (#E2A06A lip at 0.55)");
    CHECK(charcoal.bodyTop == 0xFF4D4E54u && charcoal.bodyBottom == 0xFF2A2B2Fu && charcoal.edge == 0xFF151517u && charcoal.stitchColor == 0xFFCDD1D9u,
          "leather 7 (Charcoal & Silver): the mock's body, rim and silver thread");
    CHECK(charcoal.stitchLayout == SidePanelStitchLayout::ThreeSided && charcoal.stitchThickness == 0.9 && charcoal.stitchDash == 1.3 && charcoal.stitchGap == 1.2,
          "leather 7: thread on three sides, 0.9 thick, 1.3 stitch / 1.2 gap");
    CHECK(charcoal.grainAmp == 0.16 && charcoal.grainCell == 1.45 && charcoal.grainSeed == 79 && charcoal.stitchShadow == 0xA6000000u,
          "leather 7: the pebbled grain and the black thread shadow at 0.65");
    {
        const auto fallback = SidePanelLeatherSpecFor(static_cast<SidePanelCardLeather>(9));
        CHECK(fallback.bodyTop == cognac.bodyTop && fallback.stitchColor == cognac.stitchColor && fallback.grainSeed == cognac.grainSeed,
              "leather: an out-of-range value draws as Cognac");
    }
    for (const auto& spec : { cognac, charcoal })
    {
        // Sanity a later edit must keep: everything opaque that must be, the thread inside the card with room for the
        // chevron between its two vertical runs, a visible but bounded grain, at least ten stitches along the 40 DIP side.
        const bool opaque = (spec.bodyTop >> 24) == 0xFF && (spec.bodyBottom >> 24) == 0xFF && (spec.edge >> 24) == 0xFF &&
                            (spec.stitchColor >> 24) == 0xFF && (spec.chevronColor >> 24) == 0xFF;
        const double threadLeft = spec.stitchInset + spec.stitchThickness / 2.0;
        const double threadRight = kSidePanelCardWidth - spec.stitchInset - spec.stitchThickness / 2.0;
        const double chevronLeft = spec.chevronCx - spec.chevronHalfWidth - spec.chevronWidth / 2.0;
        const double chevronRight = spec.chevronCx + spec.chevronHalfWidth + spec.chevronWidth / 2.0;
        CHECK(opaque, "leather: the body, the rim, the thread and the chevron are opaque");
        CHECK(spec.stitchInset - spec.stitchThickness / 2.0 >= spec.edgeWidth, "leather: the thread runs inside the rim");
        CHECK(chevronLeft > threadLeft && chevronRight < threadRight, "leather: the chevron sits between the thread's two vertical runs");
        CHECK(spec.chevronCy - spec.chevronHalfHeight > spec.stitchInset && spec.chevronCy + spec.chevronHalfHeight + spec.chevronLipDy < kSidePanelCardHeight - spec.stitchInset,
              "leather: the chevron (and its lip) sits between the thread's top and bottom runs");
        CHECK(spec.grainAmp > 0.0 && spec.grainAmp <= 0.25 && spec.grainCell > 0.5, "leather: a visible grain, never a noise that hides the leather");
        CHECK(spec.stitchDash > 0.0 && spec.stitchGap > 0.0 && (kSidePanelCardHeight - 2.0 * spec.stitchInset) / (spec.stitchDash + spec.stitchGap) >= 10.0,
              "leather: at least ten stitches along the card's long side");
        CHECK(spec.radius > spec.edgeWidth && spec.radius <= kSidePanelCardWidth / 2.0, "leather: rounded free-side corners no wider than half the card");
    }

    // --- 4. the hover and pressed tones -----------------------------------------------------------------------------------
    CHECK(SidePanelLeatherTone(0xFFB8743Du, State::Rest) == 0xFFB8743Du, "tone: rest is the color itself");
    // Hover: 13% of white in. 184 + 71 * 0.13 = 193.23 -> 193; 116 + 139 * 0.13 = 134.07 -> 134; 61 + 194 * 0.13 = 86.22 -> 86.
    CHECK(SidePanelLeatherTone(0xFFB8743Du, State::Hover) == 0xFFC18656u, "tone: hover lightens Cognac's top to #C18656 (the mock's rounding)");
    // Pressed: 20% of black in. 184 * 0.8 = 147.2 -> 147; 116 * 0.8 = 92.8 -> 93; 61 * 0.8 = 48.8 -> 49.
    CHECK(SidePanelLeatherTone(0xFFB8743Du, State::Pressed) == 0xFF935D31u, "tone: pressed darkens Cognac's top to #935D31");
    CHECK(SidePanelLeatherTone(0xFF000000u, State::Hover) == 0xFF212121u && SidePanelLeatherTone(0xFFFFFFFFu, State::Pressed) == 0xFFCCCCCCu,
          "tone: black lifts to #212121, white sinks to #CCCCCC");
    CHECK((SidePanelLeatherTone(0x80123456u, State::Hover) >> 24) == 0x80u && (SidePanelLeatherTone(0x80123456u, State::Pressed) >> 24) == 0x80u,
          "tone: the alpha is kept");
    {
        bool ordered = true; // every channel: pressed <= rest <= hover
        for (const uint32_t c : { cognac.bodyTop, cognac.bodyBottom, charcoal.bodyTop, charcoal.bodyBottom, 0xFF000000u, 0xFFFFFFFFu, 0xFF7F807Fu })
        {
            for (int shift = 0; shift <= 16; shift += 8)
            {
                const auto ch = [&](uint32_t v) { return (v >> shift) & 0xFFu; };
                ordered = ordered && ch(SidePanelLeatherTone(c, State::Pressed)) <= ch(c) && ch(c) <= ch(SidePanelLeatherTone(c, State::Hover));
            }
        }
        CHECK(ordered, "tone: a press never lightens and a hover never darkens any channel");
    }

    // --- 5. the thread's path -------------------------------------------------------------------------------------------
    {
        // (Not named `near`: <windows.h>, which m5_tests.h includes, defines near / far as empty macros.)
        const auto same = [](double a, double b) { return std::fabs(a - b) < 1e-9; };
        const auto loop = SidePanelStitchPathFor(cognac);
        // Inset 2.5, corner radius max(4 - 2.5 + 0.6, 0.8) = 2.1: the mock's rrect(2.5, 2.5, 7, 35, [0, 2.1, 2.1, 0]).
        CHECK(loop.closed && loop.count == 5 && same(loop.startX, 2.5) && same(loop.startY, 2.5), "thread (Cognac): a closed loop from the top-left inset corner");
        CHECK(!loop.steps[0].arc && same(loop.steps[0].x, 7.4) && same(loop.steps[0].y, 2.5), "thread (Cognac): the top line runs to the free corner's start");
        CHECK(loop.steps[1].arc && same(loop.steps[1].x, 9.5) && same(loop.steps[1].y, 4.6) && same(loop.steps[1].radius, 2.1), "thread (Cognac): the free side's top corner, radius 2.1");
        CHECK(!loop.steps[2].arc && same(loop.steps[2].x, 9.5) && same(loop.steps[2].y, 35.4), "thread (Cognac): down the free side");
        CHECK(loop.steps[3].arc && same(loop.steps[3].x, 7.4) && same(loop.steps[3].y, 37.5), "thread (Cognac): the free side's bottom corner");
        CHECK(!loop.steps[4].arc && same(loop.steps[4].x, 2.5) && same(loop.steps[4].y, 37.5), "thread (Cognac): back along the bottom to the docked side (the loop closes up it)");
        const auto run = SidePanelStitchPathFor(charcoal);
        CHECK(!run.closed && run.count == 5 && same(run.startX, 0.0) && same(run.startY, 2.5), "thread (Charcoal): an open run starting AT the docked edge");
        CHECK(!run.steps[4].arc && same(run.steps[4].x, 0.0) && same(run.steps[4].y, 37.5), "thread (Charcoal): it ends at the docked edge too (three sides)");
        bool inside = true;
        for (const auto& path : { loop, run })
        {
            for (size_t i = 0; i < path.count; ++i)
            {
                inside = inside && path.steps[i].x >= 0.0 && path.steps[i].x <= kSidePanelCardWidth && path.steps[i].y >= 0.0 && path.steps[i].y <= kSidePanelCardHeight;
            }
        }
        CHECK(inside, "thread: every point of both paths lies on the card");
        // A tight radius never falls below the floor (a card with tiny corners still turns its thread smoothly).
        auto tight = cognac;
        tight.radius = 1.0;
        CHECK(same(SidePanelStitchPathFor(tight).steps[1].radius, 0.8), "thread: the corner radius has a floor of 0.8");
    }

    // --- 6. the grain's math, pinned to the mocks' JavaScript -------------------------------------------------------------
    CHECK(SidePanelLeatherHash(0, 0, 11) == 0x4902D654u && SidePanelLeatherHash(1, 2, 11) == 0x47A5B655u, "grain hash: the mock's values (seed 11)");
    CHECK(SidePanelLeatherHash(5, 17, 79) == 0x52729BB2u && SidePanelLeatherHash(3, 9, 988) == 0x8AB6C975u, "grain hash: the mock's values (seeds 79, 988)");
    CHECK(std::fabs(SidePanelLeatherValueNoise(1.25, 3.5, 11) - 0.5420102240241249) < 1e-12, "grain noise: the mock's value at (1.25, 3.5)");
    CHECK(std::fabs(SidePanelLeatherGrainAt(6.5, 20.5, 2.1, 11) - 0.35347307706533365) < 1e-12, "grain: Cognac's value at the card's middle, as the mock");
    CHECK(std::fabs(SidePanelLeatherGrainAt(3.25, 30.75, 1.45, 79) - (-0.5552500068905027)) < 1e-12, "grain: Charcoal's value at (3.25, 30.75), as the mock");
    {
        bool bounded = true; // the noise stays in [0, 1) and the grain in [-1.2, 1.2] across the card
        for (int y = 0; y < 80; ++y)
        {
            for (int x = 0; x < 24; ++x)
            {
                const double n = SidePanelLeatherValueNoise(x * 0.37, y * 0.29, 79);
                const double g = SidePanelLeatherGrainAt(x * 0.5, y * 0.5, 1.45, 79);
                bounded = bounded && n >= 0.0 && n < 1.0 && g >= -1.2 && g <= 1.2;
            }
        }
        CHECK(bounded, "grain: the noise stays in [0, 1) and the grain in [-1.2, 1.2]");
    }

    // --- 7. the grain bitmap --------------------------------------------------------------------------------------------
    {
        const auto at100 = FillSidePanelLeatherGrain(cognac, 12, 40);
        CHECK(at100.size() == 12u * 40u * 4u, "grain bitmap: 12 x 40 pixels at 100%, four bytes each");
        CHECK(FillSidePanelLeatherGrain(cognac, 0, 40).empty() && FillSidePanelLeatherGrain(cognac, 12, -1).empty(), "grain bitmap: a size below 1 gives nothing");
        CHECK(FillSidePanelLeatherGrain(cognac, 3000, 2000).empty(), "grain bitmap: over 4 million pixels gives nothing (a broken scale never allocates gigabytes)");
        auto smooth = cognac;
        smooth.grainAmp = 0.0;
        const auto flat = FillSidePanelLeatherGrain(smooth, 12, 40);
        CHECK(flat.size() == 1920u && std::all_of(flat.begin(), flat.end(), [](uint8_t b) { return b == 0; }), "grain bitmap: a smooth leather is a transparent overlay");
        CHECK(at100 == FillSidePanelLeatherGrain(cognac, 12, 40), "grain bitmap: the same leather and size give the same bytes");
        CHECK(at100 != FillSidePanelLeatherGrain(charcoal, 12, 40), "grain bitmap: each leather has its own pattern");

        // Every pixel is premultiplied white or black at its alpha, within the leather's strength. (CHECK prints its message
        // with %S: a narrow string, so each message is built as a std::string and passed by c_str() — the temporary lives
        // to the end of the CHECK's statement.)
        const auto check = [](const std::vector<uint8_t>& px, double amp, const char* what) {
            bool premultiplied = true;
            bool withinStrength = true;
            size_t lights = 0;
            size_t darks = 0;
            const auto cap = static_cast<uint8_t>(std::lround(amp * 1.2 * 255.0));
            for (size_t i = 0; i + 3 < px.size(); i += 4)
            {
                const uint8_t b = px[i], g = px[i + 1], r = px[i + 2], a = px[i + 3];
                premultiplied = premultiplied && b == g && g == r && (b == 0 || b == a);
                withinStrength = withinStrength && a <= cap;
                lights += (b != 0) ? 1u : 0u;
                darks += (b == 0 && a != 0) ? 1u : 0u;
            }
            CHECK(premultiplied, (std::string{ "grain bitmap (" } + what + "): every pixel is premultiplied white or black (B = G = R, 0 or alpha)").c_str());
            CHECK(withinStrength, (std::string{ "grain bitmap (" } + what + "): no pixel stronger than the leather's strength x 1.2").c_str());
            CHECK(lights > 0 && darks > 0, (std::string{ "grain bitmap (" } + what + "): it both lightens and darkens").c_str());
        };
        check(at100, cognac.grainAmp, "Cognac");
        check(FillSidePanelLeatherGrain(charcoal, 18, 60), charcoal.grainAmp, "Charcoal at 150%");

        // Each pixel is the grain at its CENTER in DIPs (per axis: the bitmap spans the whole card).
        const auto pixelAt = [](const std::vector<uint8_t>& px, int w, int x, int y) {
            const size_t i = (static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4u;
            return std::make_pair(px[i], px[i + 3]); // (light, alpha)
        };
        CHECK(pixelAt(at100, 12, 6, 20) == std::make_pair(uint8_t{ 8 }, uint8_t{ 8 }), "grain bitmap: Cognac's pixel (6, 20) at 100% is white at 8/255, as the mock");
        {
            const auto charcoal150 = FillSidePanelLeatherGrain(charcoal, 18, 60);
            CHECK(pixelAt(charcoal150, 18, 4, 45) == std::make_pair(uint8_t{ 0 }, uint8_t{ 17 }), "grain bitmap: Charcoal's pixel (4, 45) at 150% is black at 17/255, as the mock");
        }
        {
            bool centers = true; // a sweep: every pixel against SidePanelLeatherGrainAt at its center, at 125%
            const auto px = FillSidePanelLeatherGrain(charcoal, 15, 50);
            for (int y = 0; y < 50; ++y)
            {
                for (int x = 0; x < 15; ++x)
                {
                    const double t = std::clamp(SidePanelLeatherGrainAt((x + 0.5) / 1.25, (y + 0.5) / 1.25, charcoal.grainCell, charcoal.grainSeed) * charcoal.grainAmp, -1.0, 1.0);
                    const auto alpha = static_cast<uint8_t>(std::lround(std::fabs(t) * 255.0));
                    const auto [light, a] = pixelAt(px, 15, x, y);
                    centers = centers && a == alpha && light == (t > 0.0 ? alpha : 0u);
                }
            }
            CHECK(centers, "grain bitmap: every pixel at 125% is the grain at the pixel's center in DIPs");
        }
        // Whole-bitmap fingerprints, from the mocks' JavaScript: the sum of every alpha, how many pixels lighten and darken.
        const auto fingerprint = [](const std::vector<uint8_t>& px) {
            uint64_t alphaSum = 0;
            size_t lights = 0;
            size_t darks = 0;
            for (size_t i = 0; i + 3 < px.size(); i += 4)
            {
                alphaSum += px[i + 3];
                lights += px[i] != 0 ? 1u : 0u;
                darks += (px[i] == 0 && px[i + 3] != 0) ? 1u : 0u;
            }
            return std::make_tuple(alphaSum, lights, darks);
        };
        CHECK(fingerprint(at100) == std::make_tuple(uint64_t{ 3502 }, size_t{ 246 }, size_t{ 222 }), "grain bitmap: Cognac at 100% matches the mock's fingerprint (3502 / 246 light / 222 dark)");
        CHECK(fingerprint(FillSidePanelLeatherGrain(charcoal, 12, 40)) == std::make_tuple(uint64_t{ 6204 }, size_t{ 249 }, size_t{ 221 }),
              "grain bitmap: Charcoal at 100% matches the mock's fingerprint (6204 / 249 / 221)");
        CHECK(fingerprint(FillSidePanelLeatherGrain(charcoal, 18, 60)) == std::make_tuple(uint64_t{ 13554 }, size_t{ 559 }, size_t{ 497 }),
              "grain bitmap: Charcoal at 150% matches the mock's fingerprint (13554 / 559 / 497)");
    }
}

// ---- TestSidePanelCardReach (AgentMaster/SidePanelCardReach.h) ------------------------------------------------------
namespace
{
    // The zone around the card stated a second time, for the sweeps of TestSidePanelCardReach: the pointer CLAMPED into the
    // card's rectangle gives the rectangle's nearest point, and the pointer is near when its squared distance to that point is
    // within the reach's square — where SidePanelCardPointerNear takes the gaps on each axis with comparisons. A slip in
    // either one shows as a disagreement. The card docked left at the area's left edge (the sweep mirrors it for a right dock).
    //   width, height - the content area, DIPs (above 0).
    //   x, y          - the pointer, DIPs, relative to the area's top-left corner.
    //   returns       - whether the pointer is inside the area and within kSidePanelCardNearReach of the card.
    bool ExpectedNearCardDockedLeft(double width, double height, double x, double y)
    {
        if (x < 0.0 || x >= width || y < 0.0 || y >= height)
        {
            return false;
        }
        const double cx = std::clamp(x, 0.0, kSidePanelCardWidth);
        const double cy = std::clamp(y, kSidePanelCardTop, kSidePanelCardTop + kSidePanelCardHeight);
        return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= kSidePanelCardNearReach * kSidePanelCardNearReach;
    }

    // One event of a window's day-by-day history, for the count's cross-check: a day of use, or the panel open that day.
    struct CardDayEvent
    {
        int32_t day{ 0 }; // the local day number
        bool open{ false }; // true = the panel was open that day (an expand or a collapse); false = a day of use
    };

    // The count stated a second time, for histories whose days never go back: the number of DISTINCT days of use after the
    // last day the panel was open (all of them when it never was) — the user's "each distinct day used", counted from scratch
    // over the whole history instead of step by step.
    //   events  - the history, in order, its days non-decreasing.
    //   returns - the count SidePanelCardDaysAfterUse / AfterOpen must reach.
    int32_t ExpectedCardDaysUnopened(const std::vector<CardDayEvent>& events)
    {
        int32_t lastOpen = 0;
        for (const auto& e : events)
        {
            if (e.open)
            {
                lastOpen = e.day;
            }
        }
        std::unordered_set<int32_t> used;
        for (const auto& e : events)
        {
            if (!e.open && e.day > lastOpen)
            {
                used.insert(e.day);
            }
        }
        return static_cast<int32_t>(used.size());
    }
}

// TestSidePanelCardReach pins HOW FAR the collapsed card reaches for the pointer (AgentMaster/SidePanelCardReach.h,
// SIDE_PANEL.md section 2t; the user's request of 2026-11-27, "if user did not open it for more than 5 days (each distinct day
// used is) then stop using the vertical bar and only with proximity to the card", and their picks the same day: each window
// counts its own days, and 15 DIPs around the card): the local day numbers (known dates from Python's datetime, the leap
// rules, impossible dates refused, a day-by-day sweep from 1970 to 2100 that must step by one and read its civil date and its
// text back), the record's "yyyy-mm-dd" text both ways with every malformed text refused, the stored count's bounds, the
// count's two events (a day of use counts once, a gap of unused days counts nothing, the clock going back re-anchors without
// counting, an unknown day changes nothing, an open starts over and its own day never counts), a seeded sweep of histories
// against a second statement of the count, the 5-day line, the mock's three windows day by day as the user saw them, and the
// zone around the card (its boundary in every direction, the rounded corner, both docks, never outside the area, NaN and
// negative inputs, a seeded sweep against a second statement, and the dispatcher that keeps the whole edge for 5 days).
void TestSidePanelCardReach()
{
    std::wprintf(L"Collapsed card reach (SidePanelCardReach.h, SIDE_PANEL.md section 2t):\n");

    // --- the user's numbers -------------------------------------------------------------------------------------------
    static_assert(kSidePanelCardEdgeDays == 5, "the whole edge for the user's 5 days; more than 5 = near the card");
    static_assert(kSidePanelCardNearReach == 15.0, "the reach around the card is the user's 15 DIP");
    static_assert(SidePanelCardDayNumber(9999, 12, 31) == kSidePanelCardLastDayNumber, "the last numbered day is 9999-12-31");
    static_assert(SidePanelCardReachFor(5) == SidePanelCardReach::Edge && SidePanelCardReachFor(6) == SidePanelCardReach::Card,
                  "day 5 keeps the whole edge; day 6 is the first near-the-card day");

    // --- day numbers ----------------------------------------------------------------------------------------------------
    CHECK(SidePanelCardDayNumber(1970, 1, 2) == 1, "day number: 1970-01-02 is day 1");
    CHECK(SidePanelCardDayNumber(1970, 1, 1) == 0, "day number: 1970-01-01 (number 0) reads as no day");
    CHECK(SidePanelCardDayNumber(1999, 12, 31) == 10956 && SidePanelCardDayNumber(2000, 3, 1) == 11017,
          "day number: 1999-12-31 and 2000-03-01 are Python datetime's day counts");
    CHECK(SidePanelCardDayNumber(2000, 2, 29) == 11016, "day number: 2000-02-29 exists (every 400th year leaps)");
    CHECK(SidePanelCardDayNumber(2024, 2, 29) == 19782, "day number: 2024-02-29 exists (every 4th year leaps)");
    CHECK(SidePanelCardDayNumber(2026, 11, 27) == 20784, "day number: 2026-11-27, the request's day");
    CHECK(SidePanelCardDayNumber(2026, 12, 31) + 1 == SidePanelCardDayNumber(2027, 1, 1), "day number: a year's last day is followed by the next year's first");
    CHECK(SidePanelCardDayNumber(2100, 12, 31) == 47846, "day number: 2100-12-31");
    CHECK(SidePanelCardIsLeapYear(2000) && SidePanelCardIsLeapYear(2024) && !SidePanelCardIsLeapYear(1900) && !SidePanelCardIsLeapYear(2100) &&
              !SidePanelCardIsLeapYear(2026),
          "leap years: every 4th, not every 100th, every 400th");
    CHECK(SidePanelCardDayNumber(2100, 2, 29) == 0 && SidePanelCardDayNumber(2025, 2, 29) == 0, "day number: 29 February outside a leap year is no day");
    CHECK(SidePanelCardDayNumber(2026, 2, 30) == 0 && SidePanelCardDayNumber(2026, 4, 31) == 0 && SidePanelCardDayNumber(2026, 1, 32) == 0,
          "day number: a day past its month's length is no day");
    CHECK(SidePanelCardDayNumber(2026, 13, 1) == 0 && SidePanelCardDayNumber(2026, 0, 10) == 0 && SidePanelCardDayNumber(2026, 1, 0) == 0 &&
              SidePanelCardDayNumber(2026, -1, 5) == 0 && SidePanelCardDayNumber(2026, 5, -3) == 0,
          "day number: month 0 / 13, day 0, negative parts are no day");
    CHECK(SidePanelCardDayNumber(1969, 12, 31) == 0 && SidePanelCardDayNumber(10000, 1, 1) == 0 && SidePanelCardDayNumber(-2026, 11, 27) == 0,
          "day number: a year outside 1970 .. 9999 is no day");
    {
        // Every date from 1970-01-02 to 2100-12-31, in calendar order: each valid one must be the previous one + 1 (so no day
        // is skipped or doubled, leap days included), and must read back as itself through its civil date and its text.
        int32_t expected = 1;
        size_t steps = 0;
        size_t civilBroken = 0;
        size_t textBroken = 0;
        for (int32_t year = 1970; year <= 2100; ++year)
        {
            for (int32_t month = 1; month <= 12; ++month)
            {
                for (int32_t day = 1; day <= 31; ++day)
                {
                    const int32_t n = SidePanelCardDayNumber(year, month, day);
                    if (n == 0)
                    {
                        continue; // an impossible date, or 1970-01-01
                    }
                    steps += n == expected ? 1u : 0u;
                    ++expected;
                    civilBroken += SidePanelCardCivilFromDayNumber(n) == SidePanelCardCivilDate{ year, month, day } ? 0u : 1u;
                    textBroken += SidePanelCardDayFromText(SidePanelCardDayText(n)) == n ? 0u : 1u;
                }
            }
        }
        CHECK(expected == 47847 && steps == 47846, "day number (sweep): every valid date from 1970-01-02 to 2100-12-31 is the previous one + 1 (47846 days)");
        CHECK(civilBroken == 0, "day number (sweep): every day number's civil date is the date it came from");
        CHECK(textBroken == 0, "day text (sweep): every day's text reads back as that day");
    }
    CHECK(SidePanelCardCivilFromDayNumber(kSidePanelCardLastDayNumber) == (SidePanelCardCivilDate{ 9999, 12, 31 }), "civil date: the last numbered day is 9999-12-31");
    CHECK(SidePanelCardCivilFromDayNumber(0) == SidePanelCardCivilDate{} && SidePanelCardCivilFromDayNumber(-5) == SidePanelCardCivilDate{} &&
              SidePanelCardCivilFromDayNumber(kSidePanelCardLastDayNumber + 1) == SidePanelCardCivilDate{},
          "civil date: 0, a negative number and a number past 9999-12-31 are no date");

    // --- the record's text ------------------------------------------------------------------------------------------------
    CHECK(SidePanelCardDayText(20784) == L"2026-11-27", "day text: the request's day reads 2026-11-27");
    CHECK(SidePanelCardDayText(1) == L"1970-01-02", "day text: the month and the day are zero-padded");
    CHECK(SidePanelCardDayText(kSidePanelCardLastDayNumber) == L"9999-12-31", "day text: the last day has four year digits");
    CHECK(SidePanelCardDayText(0).empty() && SidePanelCardDayText(-1).empty() && SidePanelCardDayText(kSidePanelCardLastDayNumber + 1).empty(),
          "day text: no day writes nothing");
    CHECK(SidePanelCardDayFromText(L"2026-11-27") == 20784, "day text: 2026-11-27 reads as the request's day");
    CHECK(SidePanelCardDayFromText(L"") == 0 && SidePanelCardDayFromText(L"2026-11-2") == 0 && SidePanelCardDayFromText(L"2026-11-277") == 0,
          "day text: an empty or wrong-length text is no day");
    CHECK(SidePanelCardDayFromText(L"2026-11-27 ") == 0 && SidePanelCardDayFromText(L" 2026-11-27") == 0, "day text: surrounding white space is no day");
    CHECK(SidePanelCardDayFromText(L"2026/11/27") == 0 && SidePanelCardDayFromText(L"2026-1-127") == 0 && SidePanelCardDayFromText(L"20261127xx") == 0,
          "day text: other separators or places are no day");
    CHECK(SidePanelCardDayFromText(L"2026-11-31") == 0 && SidePanelCardDayFromText(L"2025-02-29") == 0 && SidePanelCardDayFromText(L"2026-00-10") == 0,
          "day text: an impossible date is no day");
    CHECK(SidePanelCardDayFromText(L"1970-01-01") == 0 && SidePanelCardDayFromText(L"1969-12-31") == 0, "day text: a day before 1970-01-02 is no day");
    CHECK(SidePanelCardDayFromText(L"+026-11-27") == 0 && SidePanelCardDayFromText(L"-026-11-27") == 0 && SidePanelCardDayFromText(L"abcd-ef-gh") == 0,
          "day text: a sign or a letter is no digit");
    CHECK(SidePanelCardDayFromText(L"\xFF12\xFF10\xFF12\xFF16-11-27") == 0 && SidePanelCardDayFromText(L"2026-11-\x0662\x0667") == 0,
          "day text: full-width and Arabic-Indic digits are not this format's digits");

    // --- the stored count -----------------------------------------------------------------------------------------------
    CHECK(SidePanelCardDaysFromNumber(6.0) == 6 && SidePanelCardDaysFromNumber(6.9) == 6, "stored count: whole days, a fraction cut off");
    CHECK(SidePanelCardDaysFromNumber(0.0) == 0 && SidePanelCardDaysFromNumber(0.5) == 0 && SidePanelCardDaysFromNumber(-3.0) == 0 &&
              SidePanelCardDaysFromNumber(std::nan("")) == 0 && SidePanelCardDaysFromNumber(-HUGE_VAL) == 0,
          "stored count: below one day, negative and NaN read 0 (the whole edge)");
    CHECK(SidePanelCardDaysFromNumber(1e12) == kSidePanelCardMaxDays && SidePanelCardDaysFromNumber(HUGE_VAL) == kSidePanelCardMaxDays,
          "stored count: a runaway number stops at the cap");

    // --- the count's two events -------------------------------------------------------------------------------------------
    const int32_t d1 = SidePanelCardDayNumber(2026, 11, 27);
    const SidePanelCardDays fresh{};
    auto counted = SidePanelCardDaysAfterUse(fresh, d1);
    CHECK(counted == (SidePanelCardDays{ d1, 1 }), "count: a new window's first day of use counts 1, anchored on that day");
    CHECK(SidePanelCardDaysAfterUse(counted, d1) == counted, "count: the same day again counts nothing (a day counts once)");
    counted = SidePanelCardDaysAfterUse(counted, d1 + 1);
    CHECK(counted == (SidePanelCardDays{ d1 + 1, 2 }), "count: the next day of use counts 2");
    counted = SidePanelCardDaysAfterUse(counted, d1 + 30);
    CHECK(counted == (SidePanelCardDays{ d1 + 30, 3 }), "count: a month without use adds ONE day: only days of use count");
    const auto back = SidePanelCardDaysAfterUse(counted, d1 + 29);
    CHECK(back == (SidePanelCardDays{ d1 + 29, 3 }), "count: the date going back re-anchors without counting");
    CHECK(SidePanelCardDaysAfterUse(back, d1 + 30) == (SidePanelCardDays{ d1 + 30, 4 }), "count: after a re-anchor the next later day counts as usual");
    CHECK(SidePanelCardDaysAfterUse(counted, 0) == counted && SidePanelCardDaysAfterUse(counted, -7) == counted, "count: an unknown day (0, negative) changes nothing");
    CHECK(SidePanelCardDaysAfterUse(SidePanelCardDays{ d1, kSidePanelCardMaxDays }, d1 + 1) == (SidePanelCardDays{ d1 + 1, kSidePanelCardMaxDays }),
          "count: the count stops at its cap, never overflows");
    CHECK(SidePanelCardDaysAfterOpen(counted, d1 + 31) == (SidePanelCardDays{ d1 + 31, 0 }), "open: the count starts over, anchored on the open's day");
    CHECK(SidePanelCardDaysAfterUse(SidePanelCardDaysAfterOpen(counted, d1 + 31), d1 + 31) == (SidePanelCardDays{ d1 + 31, 0 }),
          "open: the open's own day is never a day of use without opening (an expand, or a collapse that ended a time it was open)");
    CHECK(SidePanelCardDaysAfterUse(SidePanelCardDaysAfterOpen(counted, d1 + 31), d1 + 32) == (SidePanelCardDays{ d1 + 32, 1 }), "open: the next day of use counts 1");
    CHECK(SidePanelCardDaysAfterOpen(counted, 0) == (SidePanelCardDays{ counted.lastDay, 0 }), "open: with no date the count still starts over, on the anchor it had");
    CHECK(SidePanelCardDaysAfterOpen(fresh, d1) == (SidePanelCardDays{ d1, 0 }), "open: a new window's first open anchors it");
    {
        // Seeded histories of uses and opens over days that never go back, against a second statement of the count (the
        // distinct days of use after the last open, counted from scratch), plus the step invariants.
        uint64_t seed = 0x5EEDCA4D5EEDCA4Dull;
        const auto next = [&seed](uint64_t span) {
            seed += 0x9E3779B97F4A7C15ull;
            uint64_t z = seed;
            z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
            z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
            z ^= z >> 31;
            return z % span;
        };
        size_t histories = 0;
        size_t mismatched = 0; // the step-by-step count differs from the count from scratch
        size_t stepBroken = 0; // a day of use moved the count by anything but 0 or +1, or an open left days counted
        for (int h = 0; h < 2000; ++h)
        {
            std::vector<CardDayEvent> events;
            SidePanelCardDays state{};
            int32_t day = d1;
            const int length = 1 + static_cast<int>(next(40));
            for (int i = 0; i < length; ++i)
            {
                day += static_cast<int32_t>(next(3)); // the same day again, the next day, or a day later
                const bool open = next(6) == 0;
                events.push_back({ day, open });
                const auto before = state;
                state = open ? SidePanelCardDaysAfterOpen(state, day) : SidePanelCardDaysAfterUse(state, day);
                if (open ? state.unopened != 0 : (state.unopened != before.unopened && state.unopened != before.unopened + 1))
                {
                    ++stepBroken;
                }
                if (state.unopened != ExpectedCardDaysUnopened(events))
                {
                    ++mismatched;
                }
            }
            ++histories;
        }
        CHECK(histories == 2000 && mismatched == 0, "count (sweep): every step of 2000 histories equals the distinct days of use after the last open");
        CHECK(stepBroken == 0, "count (sweep): a day of use moves the count by 0 or 1, an open leaves 0");
    }

    // --- the 5-day line ---------------------------------------------------------------------------------------------------
    CHECK(SidePanelCardReachFor(0) == SidePanelCardReach::Edge && SidePanelCardReachFor(5) == SidePanelCardReach::Edge, "reach: 0 to 5 days keep the whole edge");
    CHECK(SidePanelCardReachFor(6) == SidePanelCardReach::Card && SidePanelCardReachFor(kSidePanelCardMaxDays) == SidePanelCardReach::Card,
          "reach: more than 5 days (6 on) is near the card only");
    CHECK(SidePanelCardReachFor(-1) == SidePanelCardReach::Edge, "reach: a negative count keeps the whole edge (the rule before the feature)");
    {
        // The mock the user answered with (count-window.html, "Each window its own"), day by day: Work is used every day and
        // never opened; Ops is used every day and opened on day 4 (it is used, opened, collapsed and used again that day); New
        // is a window opened on day 7. Each cell: the count, and "c" when only the card's neighborhood brings the card in.
        const int32_t day0 = d1 + 2; // day k of the mock is day0 + k
        SidePanelCardDays work{};
        SidePanelCardDays ops{};
        SidePanelCardDays fresh2{};
        std::wstring workRow;
        std::wstring opsRow;
        std::wstring newRow;
        const auto cell = [](const SidePanelCardDays& c) {
            return std::to_wstring(c.unopened) + (SidePanelCardReachFor(c.unopened) == SidePanelCardReach::Card ? L"c " : L" ");
        };
        for (int32_t k = 1; k <= 10; ++k)
        {
            work = SidePanelCardDaysAfterUse(work, day0 + k);
            ops = SidePanelCardDaysAfterUse(ops, day0 + k);
            if (k == 4)
            {
                ops = SidePanelCardDaysAfterOpen(ops, day0 + k); // the card's click expands the panel
                ops = SidePanelCardDaysAfterOpen(ops, day0 + k); // collapsed again the same day
                ops = SidePanelCardDaysAfterUse(ops, day0 + k); // and used again
            }
            workRow += cell(work);
            opsRow += cell(ops);
            if (k >= 7)
            {
                fresh2 = SidePanelCardDaysAfterUse(fresh2, day0 + k);
                newRow += cell(fresh2);
            }
        }
        CHECK(workRow == L"1 2 3 4 5 6c 7c 8c 9c 10c ", "the mock's Work window: the whole edge for days 1-5, near the card from day 6");
        CHECK(opsRow == L"1 2 3 0 1 2 3 4 5 6c ", "the mock's Ops window: opened on day 4 (0), near the card on day 10");
        CHECK(newRow == L"1 2 3 4 ", "the mock's New window (opened on day 7): its own count from 0, the whole edge");
    }

    // --- the zone around the card ---------------------------------------------------------------------------------------
    constexpr double kW = 1000.0;
    constexpr double kH = 600.0;
    const auto nearCard = [](bool dockLeft, double x, double y) {
        return SidePanelCardPointerNear(dockLeft, kW, kH, x, y, kSidePanelCardWidth, kSidePanelCardTop, kSidePanelCardHeight, kSidePanelCardNearReach);
    };
    // Docked left the card is x in [0, 12], y in [80, 120]; 15 DIPs around it.
    CHECK(nearCard(true, 6.0, 100.0) && nearCard(true, 0.0, 80.0) && nearCard(true, 12.0, 120.0), "near the card: over the card, its corners included");
    CHECK(nearCard(true, 27.0, 100.0) && !nearCard(true, 27.25, 100.0), "near the card: 15 DIPs right of it is near, 15.25 is away");
    CHECK(nearCard(true, 6.0, 65.0) && !nearCard(true, 6.0, 64.75), "near the card: 15 DIPs above it is near, 15.25 is away");
    CHECK(nearCard(true, 6.0, 135.0) && !nearCard(true, 6.0, 135.25), "near the card: 15 DIPs below it is near, 15.25 is away");
    CHECK(nearCard(true, 21.0, 68.0) && !nearCard(true, 21.25, 68.0) && !nearCard(true, 21.0, 67.75),
          "near the card: the corner is rounded: 9 right and 12 above is exactly 15 (near), a quarter further is away");
    CHECK(nearCard(true, 21.0, 132.0) && !nearCard(true, 21.25, 132.0), "near the card: the lower corner is rounded too");
    CHECK(!nearCard(true, 27.0, 65.0), "near the card: the box corner (15 right AND 15 above) is away: the zone is no box");
    CHECK(!nearCard(true, 30.0, 300.0) && !nearCard(true, 2.0, 300.0) && !nearCard(true, 2.0, 10.0), "near the card: the edge elsewhere, above or below, is away");
    CHECK(!nearCard(true, 37.0, 100.0), "near the card: the old reach (25 DIPs from the card) is away");
    // Docked right: the mirror image (the card is x in [988, 1000), the zone reaches x = 973).
    CHECK(nearCard(false, 999.75, 100.0) && nearCard(false, 973.0, 100.0) && !nearCard(false, 972.75, 100.0), "near the card: docked right, the mirror image");
    CHECK(nearCard(false, 979.0, 68.0) && !nearCard(false, 978.75, 68.0), "near the card: docked right, the rounded corner");
    CHECK(!nearCard(false, 6.0, 100.0), "near the card: docked right, the left edge is away");
    // Outside the area: never near, however close to the card's place.
    CHECK(!nearCard(true, -0.25, 100.0) && !nearCard(false, 1000.0, 100.0), "near the card: a pointer that left through the docked edge is away");
    CHECK(SidePanelCardPointerNear(true, kW, kH, 6.0, 0.0, kSidePanelCardWidth, 0.0, kSidePanelCardHeight, kSidePanelCardNearReach) &&
              !SidePanelCardPointerNear(true, kW, kH, 6.0, -0.25, kSidePanelCardWidth, 0.0, kSidePanelCardHeight, kSidePanelCardNearReach),
          "near the card: a card at the area's top is near from the top row, never from above the area");
    CHECK(!SidePanelCardPointerNear(true, kW, 100.0, 6.0, 100.0, kSidePanelCardWidth, kSidePanelCardTop, kSidePanelCardHeight, kSidePanelCardNearReach),
          "near the card: the first row below a short area is away even beside the card");
    // Nothing to measure against, NaN and negative inputs.
    {
        const double nan = std::nan("");
        CHECK(!SidePanelCardPointerNear(true, 0.0, kH, 6.0, 100.0, 12.0, 80.0, 40.0, 15.0) && !SidePanelCardPointerNear(true, kW, -1.0, 6.0, 100.0, 12.0, 80.0, 40.0, 15.0),
              "near the card: an unmeasured area has no card to be near");
        CHECK(!nearCard(true, nan, 100.0) && !nearCard(true, 6.0, nan) && !SidePanelCardPointerNear(true, nan, kH, 6.0, 100.0, 12.0, 80.0, 40.0, 15.0),
              "near the card: a NaN coordinate or size is never near");
        CHECK(!SidePanelCardPointerNear(true, kW, kH, 6.0, 100.0, 12.0, nan, 40.0, 15.0), "near the card: a NaN card top means no place to be near");
        CHECK(SidePanelCardPointerNear(true, kW, kH, 15.0, 100.0, nan, 80.0, 40.0, 15.0) && !SidePanelCardPointerNear(true, kW, kH, 15.25, 100.0, nan, 80.0, 40.0, 15.0),
              "near the card: a NaN card width counts as 0");
        CHECK(SidePanelCardPointerNear(true, kW, kH, 6.0, 95.0, 12.0, 80.0, -40.0, 15.0) && !SidePanelCardPointerNear(true, kW, kH, 6.0, 95.25, 12.0, 80.0, -40.0, 15.0),
              "near the card: a negative card height counts as 0 (the zone is 15 around its top edge)");
        CHECK(SidePanelCardPointerNear(true, kW, kH, 12.0, 120.0, 12.0, 80.0, 40.0, nan) && !SidePanelCardPointerNear(true, kW, kH, 12.25, 120.0, 12.0, 80.0, 40.0, nan) &&
                  !SidePanelCardPointerNear(true, kW, kH, 12.0, 120.25, 12.0, 80.0, 40.0, -5.0),
              "near the card: a NaN or negative reach counts as 0 (only the card's own rectangle is near)");
    }
    {
        // Seeded sweep: the zone against its second statement (docked left), the mirror image docked right, and the card-only
        // zone always INSIDE the whole-edge band — from the 6th day the card only ever shows less, never somewhere new.
        uint64_t seed = 0xC4A2D0F15A5EED01ull;
        const auto next = [&seed](uint64_t span) {
            seed += 0x9E3779B97F4A7C15ull;
            uint64_t z = seed;
            z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
            z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
            z ^= z >> 31;
            return z % span;
        };
        size_t cases = 0;
        size_t secondBroken = 0;
        size_t mirrorBroken = 0;
        size_t outsideBand = 0;
        size_t nears = 0;
        for (int i = 0; i < 40000; ++i)
        {
            const double width = static_cast<double>(1 + next(400));
            const double height = static_cast<double>(1 + next(300));
            // Quarter-DIP positions (exact in binary, so the boundary compares exactly): half of them in the box around the
            // card (x in [0, 40), y in [50, 150), clipped to the area) so the boundary is crossed often, the rest anywhere.
            const bool focus = next(2) == 0;
            const uint64_t xSpan = static_cast<uint64_t>(width) * 4;
            const uint64_t ySpan = static_cast<uint64_t>(height) * 4;
            const double x = static_cast<double>(focus ? next(std::min<uint64_t>(xSpan, 160)) : next(xSpan)) / 4.0; // [0, width)
            const double y = static_cast<double>(focus ? std::min<uint64_t>(ySpan - 1, 200 + next(400)) : next(ySpan)) / 4.0; // [0, height)
            const bool left = SidePanelCardPointerNear(true, width, height, x, y, kSidePanelCardWidth, kSidePanelCardTop, kSidePanelCardHeight, kSidePanelCardNearReach);
            ++cases;
            nears += left ? 1u : 0u;
            secondBroken += left == ExpectedNearCardDockedLeft(width, height, x, y) ? 0u : 1u;
            if (x > 0.0)
            {
                const bool right = SidePanelCardPointerNear(false, width, height, width - x, y, kSidePanelCardWidth, kSidePanelCardTop, kSidePanelCardHeight, kSidePanelCardNearReach);
                mirrorBroken += left == right ? 0u : 1u;
            }
            if (left && !SidePanelStripPointerNear(true, width, height, x, y, kSidePanelCardWidth))
            {
                ++outsideBand;
            }
        }
        CHECK(cases == 40000 && nears > 1000, "near the card (sweep): 40000 cases, many of them near (the sweep crosses the boundary)");
        CHECK(secondBroken == 0, "near the card (sweep): equals the clamp-to-the-card statement of the zone");
        CHECK(mirrorBroken == 0, "near the card (sweep): docked right is the mirror image of docked left");
        CHECK(outsideBand == 0, "near the card (sweep): the card-only zone lies inside the whole-edge band");
    }

    // --- the dispatcher: which "near" each reach reads ------------------------------------------------------------------
    CHECK(SidePanelCardPointerInReach(SidePanelCardReach::Edge, true, kW, kH, 30.0, 300.0) && !SidePanelCardPointerInReach(SidePanelCardReach::Card, true, kW, kH, 30.0, 300.0),
          "reach: the edge far below the card brings it in for 5 days, not after");
    CHECK(SidePanelCardPointerInReach(SidePanelCardReach::Edge, true, kW, kH, 37.0, 10.0) && !SidePanelCardPointerInReach(SidePanelCardReach::Edge, true, kW, kH, 37.25, 10.0),
          "reach: the whole-edge reach is SidePanelStripPointerNear's 37 DIPs at any height");
    CHECK(SidePanelCardPointerInReach(SidePanelCardReach::Card, true, kW, kH, 6.0, 100.0) && SidePanelCardPointerInReach(SidePanelCardReach::Edge, true, kW, kH, 6.0, 100.0),
          "reach: the card's own spot brings it in under both reaches (the e2e driver's click on it still works)");
    CHECK(SidePanelCardPointerInReach(SidePanelCardReach::Card, false, kW, kH, 973.0, 100.0) && !SidePanelCardPointerInReach(SidePanelCardReach::Card, false, kW, kH, 972.75, 100.0),
          "reach: the card-only reach mirrors with the dock");
    {
        size_t broken = 0;
        for (int xi = 0; xi < 200; ++xi)
        {
            for (int yi = 0; yi < 160; ++yi)
            {
                const double x = xi * 0.25;
                const double y = yi * 1.25;
                broken += SidePanelCardPointerInReach(SidePanelCardReach::Edge, true, kW, kH, x, y) == SidePanelStripPointerNear(true, kW, kH, x, y, kSidePanelCardWidth) ? 0u : 1u;
                broken += SidePanelCardPointerInReach(SidePanelCardReach::Card, true, kW, kH, x, y) == nearCard(true, x, y) ? 0u : 1u;
            }
        }
        CHECK(broken == 0, "reach (grid): Edge is exactly the strip's whole-edge near, Card exactly the zone around the card");
    }
}

// ---- TestLauncherRules (AgentMaster/LauncherRules.h) ----------------------------------------------------------------
// The launcher's pure rules (TAB_STRIP.md "The + button: the launcher", SIDE_PANEL.md section 2e, AGENT_MANAGER.md "The
// launch row"): the kind token, the GUID compare, the shell-choice lookups, the remembered pick's fallback, the card's rows,
// the folder a + opens on and the Launch button's words. See the file header for what each group pins.
namespace
{
    // A new-tab menu tree shaped like the owner's (2026-11-14): profiles in list order (the default third), a separator, and
    // an "SSH" folder holding two more profiles.
    //   returns - the tree.
    //   throws  - std::bad_alloc.
    std::vector<LaunchShellChoice> LauncherTestChoices()
    {
        const auto profile = [](const wchar_t* name, const wchar_t* guid, bool isDefault = false) {
            LaunchShellChoice c;
            c.type = LaunchShellChoice::Type::Profile;
            c.name = name;
            c.profileGuid = guid;
            c.isDefault = isDefault;
            return c;
        };
        std::vector<LaunchShellChoice> tree;
        tree.push_back(profile(L"Windows PowerShell", L"{61c54bbd-c2c6-5271-96e7-009a87ff44bf}"));
        tree.push_back(profile(L"Command Prompt", L"{0caa0dad-35be-5f56-a8ff-afceeeaa6101}"));
        tree.push_back(profile(L"PowerShell", L"{574E775E-4F2A-5B96-AC1E-A2962A402336}", true));
        LaunchShellChoice sep;
        sep.type = LaunchShellChoice::Type::Separator;
        tree.push_back(sep);
        LaunchShellChoice ssh;
        ssh.type = LaunchShellChoice::Type::Folder;
        ssh.name = L"SSH";
        ssh.children.push_back(profile(L"SSH - worker", L"{f976fd97-c2b9-537a-9ce4-6965df31d753}"));
        ssh.children.push_back(profile(L"SSH - worker-lan", L"{121e1557-cb02-5a71-a7d7-7004b1a59e05}"));
        tree.push_back(ssh);
        return tree;
    }
}

void TestLauncherRules()
{
    std::wprintf(L"\n[TestLauncherRules]\n");

    // --- the kind token, both ways ---
    {
        LaunchKindPick claude;
        CHECK(FormatLaunchKindToken(claude) == L"claude", "launcher token: Claude is written \"claude\"");
        LaunchKindPick codex;
        codex.kind = LaunchKind::Codex;
        CHECK(FormatLaunchKindToken(codex) == L"codex", "launcher token: Codex is written \"codex\"");
        LaunchKindPick shell;
        shell.kind = LaunchKind::Shell;
        shell.profileGuid = L"{574e775e-4f2a-5b96-ac1e-a2962a402336}";
        CHECK(FormatLaunchKindToken(shell) == L"profile:{574e775e-4f2a-5b96-ac1e-a2962a402336}", "launcher token: a shell is \"profile:\" + its GUID");
        LaunchKindPick emptyShell;
        emptyShell.kind = LaunchKind::Shell;
        CHECK(FormatLaunchKindToken(emptyShell) == L"claude", "launcher token: a shell pick without a GUID is written as Claude (a token never names an empty profile)");

        CHECK(ParseLaunchKindToken(L"claude").kind == LaunchKind::Claude, "launcher token: \"claude\" reads Claude");
        CHECK(ParseLaunchKindToken(L"CODEX").kind == LaunchKind::Codex, "launcher token: the words are case-insensitive");
        CHECK(ParseLaunchKindToken(L"  codex \r\n").kind == LaunchKind::Codex, "launcher token: surrounding blanks are ignored");
        const auto parsed = ParseLaunchKindToken(L"Profile: {0caa0dad-35be-5f56-a8ff-afceeeaa6101} ");
        CHECK(parsed.kind == LaunchKind::Shell && parsed.profileGuid == L"{0caa0dad-35be-5f56-a8ff-afceeeaa6101}",
              "launcher token: \"profile:\" (any case) reads a shell, its GUID trimmed and kept as written");
        CHECK(ParseLaunchKindToken(L"").kind == LaunchKind::Claude, "launcher token: an empty value reads Claude (a fresh profile)");
        CHECK(ParseLaunchKindToken(L"profile:").kind == LaunchKind::Claude && ParseLaunchKindToken(L"profile:   ").profileGuid.empty(),
              "launcher token: \"profile:\" with nothing after it reads Claude");
        CHECK(ParseLaunchKindToken(L"codexx").kind == LaunchKind::Claude && ParseLaunchKindToken(L"gemini").kind == LaunchKind::Claude,
              "launcher token: an unknown or future word reads Claude");
        for (const auto& pick : { claude, codex, shell })
        {
            const auto back = ParseLaunchKindToken(FormatLaunchKindToken(pick));
            CHECK(back.kind == pick.kind && back.profileGuid == pick.profileGuid, "launcher token: every pick survives a write and a read");
        }
    }

    // --- the GUID compare ---
    CHECK(LaunchGuidEquals(L"{574e775e-4f2a-5b96-ac1e-a2962a402336}", L"{574E775E-4F2A-5B96-AC1E-A2962A402336}"), "launcher GUID: case-insensitive");
    CHECK(LaunchGuidEquals(L"574e775e-4f2a-5b96-ac1e-a2962a402336", L"{574e775e-4f2a-5b96-ac1e-a2962a402336}"), "launcher GUID: the braces are optional on either side");
    CHECK(!LaunchGuidEquals(L"", L""), "launcher GUID: two empty strings name no profile");
    CHECK(!LaunchGuidEquals(L"{}", L""), "launcher GUID: empty braces name no profile either");
    CHECK(!LaunchGuidEquals(L"{574e775e-4f2a-5b96-ac1e-a2962a402336}", L"{574e775e-4f2a-5b96-ac1e-a2962a402337}"), "launcher GUID: one digit apart is another profile");

    // --- the lookups over a new-tab menu tree ---
    {
        const auto tree = LauncherTestChoices();
        const auto* const found = FindLaunchShellProfile(tree, L"{f976fd97-C2B9-537a-9ce4-6965df31d753}");
        CHECK(found && found->name == L"SSH - worker", "launcher choices: a profile inside a folder is found (GUID case-insensitive)");
        CHECK(FindLaunchShellProfile(tree, L"{00000000-0000-0000-0000-000000000000}") == nullptr, "launcher choices: an unknown GUID finds nothing");
        CHECK(FindLaunchShellProfile(tree, L"") == nullptr, "launcher choices: an empty GUID finds nothing (the separator and the folder have none)");
        const auto* const def = DefaultLaunchShellProfile(tree);
        CHECK(def && def->name == L"PowerShell", "launcher choices: the default profile is the one marked default, wherever it stands");
        auto noDefault = tree;
        noDefault[2].isDefault = false;
        const auto* const first = DefaultLaunchShellProfile(noDefault);
        CHECK(first && first->name == L"Windows PowerShell", "launcher choices: with no default marked, the first profile in menu order");
        std::vector<LaunchShellChoice> folderOnly;
        folderOnly.push_back(tree[4]);
        folderOnly[0].children[1].isDefault = true;
        const auto* const inFolder = DefaultLaunchShellProfile(folderOnly);
        CHECK(inFolder && inFolder->name == L"SSH - worker-lan", "launcher choices: a default inside a folder is found");
        CHECK(DefaultLaunchShellProfile({}) == nullptr, "launcher choices: an empty tree has no default");
        CHECK(CountLaunchShellProfiles(tree) == 5, "launcher choices: five profiles, counted through the folder (the separator and the folder are no profile)");
    }

    // --- a remembered pick checked against what the host offers now ---
    {
        const auto tree = LauncherTestChoices();
        LaunchKindPick wantShell;
        wantShell.kind = LaunchKind::Shell;
        wantShell.profileGuid = L"574e775e-4f2a-5b96-ac1e-a2962a402336";
        const auto resolved = ResolveLaunchKindPick(wantShell, tree, true, true);
        CHECK(resolved.kind == LaunchKind::Shell && resolved.profileGuid == L"{574E775E-4F2A-5B96-AC1E-A2962A402336}",
              "launcher pick: a remembered profile that still exists is kept, its GUID respelled as the menu has it");
        LaunchKindPick gone = wantShell;
        gone.profileGuid = L"{deadbeef-0000-0000-0000-000000000000}";
        CHECK(ResolveLaunchKindPick(gone, tree, true, true).kind == LaunchKind::Claude,
              "launcher pick: a remembered profile that is gone falls back to Claude, never to another shell");
        CHECK(ResolveLaunchKindPick(wantShell, tree, true, false).kind == LaunchKind::Claude,
              "launcher pick: a shell pick on a host that cannot start shells falls back to Claude");
        LaunchKindPick wantCodex;
        wantCodex.kind = LaunchKind::Codex;
        CHECK(ResolveLaunchKindPick(wantCodex, tree, true, true).kind == LaunchKind::Codex, "launcher pick: Codex stays Codex where Codex can start");
        CHECK(ResolveLaunchKindPick(wantCodex, tree, false, true).kind == LaunchKind::Claude, "launcher pick: Codex on a host without Codex falls back to Claude");
        CHECK(ResolveLaunchKindPick(LaunchKindPick{}, {}, false, false).kind == LaunchKind::Claude, "launcher pick: Claude is always Claude");
    }

    // --- which rows of the card show ---
    CHECK(LauncherShowsModelRows(LaunchKind::Claude, false), "launcher rows: a new Claude session shows the MODEL and PRESET rows");
    CHECK(!LauncherShowsModelRows(LaunchKind::Claude, true), "launcher rows: a session id in the box (Resume / Fork on its own snapshot) hides them");
    CHECK(!LauncherShowsModelRows(LaunchKind::Codex, false), "launcher rows: Codex hides them");
    CHECK(!LauncherShowsModelRows(LaunchKind::Shell, false), "launcher rows: a shell hides them");

    // --- the folder a + opens on: the focused tab's ---
    CHECK(PickLauncherFolder(L"K:\\source\\Agentmaster", L"C:\\x", L"C:\\y", L"K:\\z") == L"K:\\source\\Agentmaster",
          "launcher folder: a managed session's effective folder comes first");
    CHECK(PickLauncherFolder(L"", L"K:\\source\\proxmox\\scripts", L"K:\\source\\proxmox", L"K:\\source\\Agentmaster") == L"K:\\source\\proxmox\\scripts",
          "launcher folder: a shell's reported folder (OSC 9;9) before its observed one");
    CHECK(PickLauncherFolder(L"  ", L"", L"K:\\source\\proxmox", L"K:\\source\\Agentmaster") == L"K:\\source\\proxmox",
          "launcher folder: the observed folder when the shell reports none (blank candidates are skipped)");
    CHECK(PickLauncherFolder(L"", L"", L"", L"K:\\source\\Agentmaster") == L"K:\\source\\Agentmaster",
          "launcher folder: the shared launch box when the focused tab names no folder (the Agent Manager page is up)");
    CHECK(PickLauncherFolder(L"", L"\t", L"", L"").empty(), "launcher folder: nothing at all reads empty (the launch seam then uses its own default)");

    // --- the Launch button's words ---
    CHECK(LaunchButtonLabel(LaunchKind::Claude, L"", false) == L"Launch Claude" && LaunchButtonLabel(LaunchKind::Claude, L"", true) == L"Create & Launch Claude",
          "launcher label: Claude keeps its words");
    CHECK(LaunchButtonLabel(LaunchKind::Codex, L"", false) == L"Launch Codex" && LaunchButtonLabel(LaunchKind::Codex, L"", true) == L"Create & Launch Codex",
          "launcher label: Codex keeps its words");
    CHECK(LaunchButtonLabel(LaunchKind::Shell, L"PowerShell", false) == L"Open PowerShell", "launcher label: a shell OPENS");
    CHECK(LaunchButtonLabel(LaunchKind::Shell, L"Command Prompt", true) == L"Create & Open Command Prompt", "launcher label: a shell in a folder to create");
    CHECK(LaunchButtonLabel(LaunchKind::Shell, L"", false) == L"Open shell", "launcher label: a nameless profile reads \"shell\"");
    // With a first message on the card (AI_TITLES.md §14) the button says that the launch sends it.
    CHECK(LaunchButtonLabel(LaunchKind::Claude, L"", false, true) == L"Launch & send" && LaunchButtonLabel(LaunchKind::Claude, L"", true, true) == L"Create, launch & send",
          "launcher label: a typed message is sent with the launch");
    CHECK(LaunchButtonLabel(LaunchKind::Codex, L"", false, true) == L"Launch Codex" && LaunchButtonLabel(LaunchKind::Shell, L"PowerShell", false, true) == L"Open PowerShell",
          "launcher label: a message left from Claude never changes another kind's words");
}

// TestSessionTitleEdit pins what the side panel's floating RENAME CARD hands the one rename seam (AgentMaster/SessionTitleEdit.h,
// SIDE_PANEL.md section 2o): the trim every rename path applies, the box's copy of a title (the TextBox shows a line break only as
// a lone CR), the line-break-blind comparison, the commit's verdict (blank or untouched writes nothing, an edit writes the
// trimmed text) and the header's first line. Two-line titles with a lone CR are the user's everyday titles (187 of production's
// 1,731 on 2026-10-18), so every rule is checked on one too.
void TestSessionTitleEdit()
{
    std::wprintf(L"Session title edit (SessionTitleEdit.h, SIDE_PANEL.md section 2o):\n");

    // --- the trim: the same " \t\r\n" set the tree's editor, the tab renamer and the tab -> registry mirror trim ---
    CHECK(TrimEditedSessionTitle(L"  Fix the login test \t") == L"Fix the login test", "title trim: spaces and tabs at both ends go");
    CHECK(TrimEditedSessionTitle(L"\r\nrelease notes\r\n\r") == L"release notes", "title trim: line breaks at both ends go (a habitual Return after the name)");
    CHECK(TrimEditedSessionTitle(L"  BetterClipboard\ron-launch  ") == L"BetterClipboard\ron-launch", "title trim: a two-line title keeps its inner lone CR");
    CHECK(TrimEditedSessionTitle(L"a  \t b") == L"a  \t b", "title trim: blanks INSIDE the title are the user's");
    CHECK(TrimEditedSessionTitle(L"").empty() && TrimEditedSessionTitle(L" \t\r\n \r").empty(), "title trim: an empty or all-blank text trims to nothing");
    CHECK(TrimEditedSessionTitle(L"x") == L"x" && TrimEditedSessionTitle(L" x") == L"x" && TrimEditedSessionTitle(L"x ") == L"x", "title trim: one-character titles");
    CHECK(TrimEditedSessionTitle(L"\x00A0name\x00A0") == L"\x00A0name\x00A0", "title trim: a no-break space is not in the set (no rename path trims it)");

    // --- the box's copy: every break a lone CR, so the TextBox shows the title's lines ---
    CHECK(SessionTitleBoxText(L"one line") == L"one line", "title box: a one-line title is unchanged");
    CHECK(SessionTitleBoxText(L"a\rb") == L"a\rb", "title box: a lone-CR title (the TextBox's own spelling) is unchanged");
    CHECK(SessionTitleBoxText(L"a\nb") == L"a\rb", "title box: a lone LF becomes a CR (the TextBox shows no LF break)");
    CHECK(SessionTitleBoxText(L"a\r\nb") == L"a\rb", "title box: a CR LF pair is ONE break, one CR");
    CHECK(SessionTitleBoxText(L"a\n\rb") == L"a\r\rb", "title box: LF then CR are two breaks (an LF, then a lone CR)");
    CHECK(SessionTitleBoxText(L"a\r\n\r\nb\n") == L"a\r\rb\r", "title box: several pairs and a trailing LF");
    CHECK(SessionTitleBoxText(L"\r") == L"\r" && SessionTitleBoxText(L"\n") == L"\r" && SessionTitleBoxText(L"").empty(), "title box: a bare break and the empty title");

    // --- the comparison: the same characters, breaks spelled any way ---
    CHECK(SessionTitlesMatch(L"a\rb", L"a\r\nb") && SessionTitlesMatch(L"a\nb", L"a\rb") && SessionTitlesMatch(L"a\r\nb", L"a\nb"), "title match: CR, LF and CR LF are one break");
    CHECK(!SessionTitlesMatch(L"a\rb", L"a\r\rb"), "title match: one break is not two");
    CHECK(!SessionTitlesMatch(L"Release notes", L"release notes"), "title match: case counts (a case change is a rename)");
    CHECK(!SessionTitlesMatch(L"ab", L"a b") && !SessionTitlesMatch(L"ab", L"a\rb"), "title match: a space or a break inserted is a change");
    CHECK(SessionTitlesMatch(L"", L""), "title match: two empty titles match");

    // --- the commit's verdict ---
    {
        const auto unchanged = SessionTitleToCommit(L"Fix the login test", L"Fix the login test");
        CHECK(!unchanged.has_value(), "title commit: an untouched card (Enter at once, a click away) writes nothing");
        const auto padded = SessionTitleToCommit(L"Fix the login test", L"  Fix the login test\r");
        CHECK(!padded.has_value(), "title commit: the same title with blanks at its ends is no change either");
        const auto lfStored = SessionTitleToCommit(L"BetterClipboard\non-launch", L"BetterClipboard\ron-launch");
        CHECK(!lfStored.has_value(), "title commit: an LF-stored two-line title the box handed back with a CR is NOT a rename (no rewrite of its breaks)");
        const auto crlfStored = SessionTitleToCommit(L"ab\r\ncd", L"ab\rcd");
        CHECK(!crlfStored.has_value(), "title commit: the same for a CR LF title");
        const auto blank = SessionTitleToCommit(L"Fix the login test", L" \t\r ");
        CHECK(!blank.has_value(), "title commit: a blank box renames nothing (a title never goes empty)");
        const auto emptyBox = SessionTitleToCommit(L"Fix the login test", L"");
        CHECK(!emptyBox.has_value(), "title commit: an emptied box renames nothing");

        const auto edited = SessionTitleToCommit(L"Fix the login test", L"  Fix the flaky login test \r");
        CHECK(edited.has_value() && *edited == L"Fix the flaky login test", "title commit: an edit writes the TRIMMED text");
        const auto caseOnly = SessionTitleToCommit(L"release notes", L"Release notes");
        CHECK(caseOnly.has_value() && *caseOnly == L"Release notes", "title commit: a case-only change is a rename");
        const auto secondLine = SessionTitleToCommit(L"BetterClipboard", L"BetterClipboard\ron-launch");
        CHECK(secondLine.has_value() && *secondLine == L"BetterClipboard\ron-launch", "title commit: adding a second line writes it with the box's lone CR");
        const auto oneLine = SessionTitleToCommit(L"BetterClipboard\ron-launch", L"BetterClipboard on-launch");
        CHECK(oneLine.has_value() && *oneLine == L"BetterClipboard on-launch", "title commit: joining two lines into one is a rename");
        const auto fromEmpty = SessionTitleToCommit(L"", L"kvnode bench");
        CHECK(fromEmpty.has_value() && *fromEmpty == L"kvnode bench", "title commit: a session without a title gets the typed one");
        const auto paddedOpened = SessionTitleToCommit(L"  kvnode bench ", L"kvnode bench");
        CHECK(!paddedOpened.has_value(), "title commit: the opened title is trimmed too before the comparison");
    }

    // --- the header's first line ---
    CHECK(FirstSessionTitleLine(L"BetterClipboard\ron-launch") == L"BetterClipboard", "title header: the first line of a lone-CR title");
    CHECK(FirstSessionTitleLine(L"a\nb") == L"a" && FirstSessionTitleLine(L"a\r\nb") == L"a", "title header: the first line of an LF and a CR LF title");
    CHECK(FirstSessionTitleLine(L"one line") == L"one line" && FirstSessionTitleLine(L"").empty() && FirstSessionTitleLine(L"\rsecond").empty(),
          "title header: a one-line title whole, an empty one empty, a title that starts with a break has an empty first line");
}

// TestAiToggleSignal pins the AI TOGGLES' SIGNALS (AgentMaster/AiToggleSignal.h, SIDE_PANEL.md section 2h "The AI toggle's
// signals"; see the file header).
void TestAiToggleSignal()
{
    std::wprintf(L"AI toggle signals (AiToggleSignal.h, SIDE_PANEL.md section 2h):\n");
    using Unseen = AiSearchUnseen;
    using Signal = AiToggleSignal;

    // --- what a request's end leaves waiting (the agent's rule, applied at the newest request's end) ---
    {
        CHECK(AiSearchUnseenAtTurnEnd(false, false, false) == Unseen::Answered, "turn end: answered while no view showed it - the answer waits");
        CHECK(AiSearchUnseenAtTurnEnd(false, true, false) == Unseen::Failed, "turn end: failed while no view showed it - the failure waits");
        CHECK(AiSearchUnseenAtTurnEnd(true, false, false) == Unseen::None, "turn end: a view showed the answer land - nothing waits (the user's pick: having one open counts as read)");
        CHECK(AiSearchUnseenAtTurnEnd(true, true, false) == Unseen::None, "turn end: a view showed the failure land - nothing waits");
        bool stoppedNeverWaits = true;
        for (const bool showing : { false, true })
        {
            for (const bool error : { false, true })
            {
                stoppedNeverWaits = stoppedNeverWaits && AiSearchUnseenAtTurnEnd(showing, error, true) == Unseen::None;
            }
        }
        CHECK(stoppedNeverWaits, "turn end: a stopped request (Esc in a request box, or replaced by a newer one) never leaves anything waiting");
    }

    // --- one toggle's signal: every input against the rule stated again ---
    {
        size_t combinations = 0;
        size_t mismatches = 0;
        for (const bool viewOn : { false, true })
        {
            for (const bool shown : { false, true })
            {
                for (const bool busy : { false, true })
                {
                    for (const Unseen unseen : { Unseen::None, Unseen::Answered, Unseen::Failed })
                    {
                        ++combinations;
                        // In other words: a toggle SPEAKS only while its own view is off and someone can see it; then a running
                        // request comes before a waiting outcome, and the outcome picks the color.
                        const bool speaks = !viewOn && shown;
                        Signal expected = Signal::Rest;
                        if (speaks && busy)
                        {
                            expected = Signal::Running;
                        }
                        else if (speaks && unseen == Unseen::Answered)
                        {
                            expected = Signal::Answered;
                        }
                        else if (speaks && unseen == Unseen::Failed)
                        {
                            expected = Signal::Failed;
                        }
                        if (DecideAiToggleSignal(viewOn, shown, busy, unseen) != expected)
                        {
                            ++mismatches;
                        }
                    }
                }
            }
        }
        CHECK(combinations == 24 && mismatches == 0, "toggle signal: all 24 input combinations match the rule stated again");
        CHECK(DecideAiToggleSignal(false, true, false, static_cast<Unseen>(77)) == Signal::Rest, "toggle signal: an unknown outcome value shows nothing");
    }

    // --- the user's scenes, in order ---
    {
        CHECK(DecideAiToggleSignal(false, true, true, Unseen::None) == Signal::Running, "scene: AI off, the cards on screen, a request runs - the toggle runs (the orbit)");
        CHECK(DecideAiToggleSignal(true, true, true, Unseen::None) == Signal::Rest, "scene: AI on while a request runs - the strip moves, the toggle stays quiet");
        const auto waiting = AiSearchUnseenAtTurnEnd(false, false, false);
        CHECK(DecideAiToggleSignal(false, true, false, waiting) == Signal::Answered, "scene: the answer lands while every view is off - the toggle blinks green");
        CHECK(DecideAiToggleSignal(false, false, false, waiting) == Signal::Rest, "scene: the panel collapsed (or a Sessions page over it) - its toggle animates nothing");
        CHECK(DecideAiToggleSignal(false, true, false, waiting) == Signal::Answered, "scene: expanded again - the waiting answer still blinks (until you look)");
        CHECK(DecideAiToggleSignal(true, true, false, waiting) == Signal::Rest, "scene: AI on - the toggle that blinked is quiet (and the agent clears the outcome everywhere)");
        CHECK(DecideAiToggleSignal(false, true, false, Unseen::None) == Signal::Rest, "scene: AI off again after reading it - nothing waits, the toggle is plain");
        CHECK(DecideAiToggleSignal(false, true, true, Unseen::Answered) == Signal::Running, "scene: a new request runs while an older answer waits - running wins");
        CHECK(DecideAiToggleSignal(false, true, false, AiSearchUnseenAtTurnEnd(false, true, false)) == Signal::Failed, "scene: the request fails unseen - the toggle blinks red");
    }

    // --- the ItemStatus words: one spelling for both toggles (the e2e driver reads them) ---
    {
        CHECK(std::wstring{ AiToggleSignalStatus(Signal::Running) } == L"request running", "toggle status: running");
        CHECK(std::wstring{ AiToggleSignalStatus(Signal::Answered) } == L"answer waiting", "toggle status: an answer waits");
        CHECK(std::wstring{ AiToggleSignalStatus(Signal::Failed) } == L"failure waiting", "toggle status: a failure waits");
        CHECK(std::wstring{ AiToggleSignalStatus(Signal::Rest) }.empty(), "toggle status: at rest the status is cleared");
        const wchar_t* const unknown = AiToggleSignalStatus(static_cast<Signal>(77));
        CHECK(unknown != nullptr && std::wstring{ unknown }.empty(), "toggle status: an unknown signal reads as rest, never null");
    }

    // The rules are constexpr: the look can never come from a table filled at run time.
    static_assert(DecideAiToggleSignal(false, true, true, AiSearchUnseen::None) == AiToggleSignal::Running, "the toggle rule is a compile-time rule");
    static_assert(AiSearchUnseenAtTurnEnd(false, true, false) == AiSearchUnseen::Failed, "the turn-end rule is a compile-time rule");
}

namespace
{
    // One closed session for TestSidePanelHistory: the facts the history query would build from the index and the registry.
    //   id, title, dir - the session id, its title and its (launch = shown) folder.
    //   lastMs         - its last activity (also its creation and its turn boundary unless a test sets them).
    //   returns        - the row.
    SidePanelHistoryRow HistoryRow(const std::wstring& id, const std::wstring& title, const std::wstring& dir, int64_t lastMs)
    {
        SidePanelHistoryRow r;
        r.id = id;
        r.title = title;
        r.dir = dir;
        r.shownDir = dir;
        r.createdMs = lastMs;
        r.lastActivityMs = lastMs;
        r.turnMs = lastMs;
        r.hasMessages = true;
        return r;
    }

    // Does the text rule list a row? Every term must hit the names (or a touched path when `paths` holds some): the history
    // query's per-term rule, written here the way TerminalPage.AgentSidePanel.cpp applies it.
    //   row   - the closed session.
    //   text  - the typed text.
    //   fuzzy - the Fuzzy scope.
    //   paths - the session's touched paths (the Paths scope on when non-empty).
    //   returns - the verdict.
    bool HistoryTextLists(const SidePanelHistoryRow& row, const std::wstring& text, bool fuzzy, const std::vector<std::wstring>& paths = {})
    {
        const auto terms = ParseSessionQuery(text);
        const auto fields = SidePanelHistoryFoldFields(row);
        for (const auto& t : terms)
        {
            bool hit = SidePanelHistoryTermHitsNames(fields, t, fuzzy);
            if (!hit && !t.isGuid)
            {
                for (const auto& p : paths)
                {
                    if (SidePanelHistoryTermHitsPath(FoldLower(p), t, fuzzy))
                    {
                        hit = true;
                        break;
                    }
                }
            }
            if (!hit)
            {
                return false;
            }
        }
        return true;
    }
}

void TestSidePanelHistory()
{
    std::wprintf(L"Side panel history (SidePanelHistory.h, SIDE_PANEL.md section 2r - the Sess toggle):\n");
    constexpr int64_t kNow = 1'763'900'000'000; // a fixed clock (2025-11-23)

    // --- the scopes: bits, tokens, the stored form both ways ---
    {
        uint32_t all = 0;
        bool distinct = true;
        for (const auto& choice : kSidePanelHistoryScopeChoices)
        {
            distinct = distinct && (all & choice.bit) == 0 && choice.bit != 0;
            all |= choice.bit;
        }
        CHECK(distinct && all == kSidePanelHistoryAllScopes && std::size(kSidePanelHistoryScopeChoices) == 4, "history scopes: four distinct bits make the all-scopes mask");
        CHECK(SidePanelHistoryScopeTokens(0).empty(), "history scopes: no scope is stored as an empty string");
        CHECK(SidePanelHistoryScopeTokens(kSidePanelHistoryAllScopes) == L"paths prompts replies fuzzy", "history scopes: every scope in the panel's order");
        CHECK(SidePanelHistoryScopeTokens(kSidePanelHistoryScopeFuzzy | kSidePanelHistoryScopePaths) == L"paths fuzzy", "history scopes: the panel's order, never the order picked");
        CHECK(SidePanelHistoryScopeTokens(0xF0u).empty(), "history scopes: bits no scope owns write nothing");
        bool roundTrips = true;
        for (uint32_t mask = 0; mask <= kSidePanelHistoryAllScopes; ++mask)
        {
            roundTrips = roundTrips && ParseSidePanelHistoryScopeTokens(SidePanelHistoryScopeTokens(mask)) == mask;
        }
        CHECK(roundTrips, "history scopes: all sixteen masks round-trip through their tokens");
        CHECK(ParseSidePanelHistoryScopeTokens(L"  PATHS,,prompts ;Fuzzy\treplies ") == kSidePanelHistoryAllScopes, "history scopes: tokens read in any case with spaces, commas, semicolons or tabs");
        CHECK(ParseSidePanelHistoryScopeTokens(L"telepathy paths x") == kSidePanelHistoryScopePaths, "history scopes: an unknown token is skipped, the known ones kept");
        CHECK(ParseSidePanelHistoryScopeTokens(L"pathsx prompt") == 0u, "history scopes: a token must match whole (no prefix, no suffix)");
        CHECK(ParseSidePanelHistoryScopeTokens(L"") == 0u, "history scopes: an empty value is no scope");
        CHECK(!SidePanelHistoryWantsContent(0) && !SidePanelHistoryWantsContent(kSidePanelHistoryScopePaths | kSidePanelHistoryScopeFuzzy), "history scopes: paths and fuzzy read no transcript");
        CHECK(SidePanelHistoryWantsContent(kSidePanelHistoryScopePrompts) && SidePanelHistoryWantsContent(kSidePanelHistoryScopeReplies), "history scopes: your prompts and Claude's replies ask for the background content search");
    }

    // --- the text rule: the open cards' rule over a closed session's names ---
    {
        auto row = HistoryRow(L"3f9a2c1e-1111-2222-3333-444455556666", L"Telegram queue tickets", L"K:\\source\\Agentmaster", kNow);
        row.branch = L"agentmaster";
        row.forkParentId = L"aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee";
        CHECK(HistoryTextLists(row, L"", false), "history text: no text lists every row");
        CHECK(HistoryTextLists(row, L"queue", false) && HistoryTextLists(row, L"TELEGRAM", false), "history text: a title word, in any case");
        CHECK(HistoryTextLists(row, L"source/agentmaster", false), "history text: the folder matches slash-insensitively");
        CHECK(HistoryTextLists(row, L"agentmaster queue", false), "history text: terms AND across different fields (folder and title)");
        CHECK(!HistoryTextLists(row, L"queue proxmox", false), "history text: every term must land somewhere");
        CHECK(HistoryTextLists(row, L"3f9a2c1e", false), "history text: a piece of the id is text");
        CHECK(HistoryTextLists(row, L"3f9a2c1e-1111-2222-3333-444455556666", false), "history text: the whole id is its identity");
        CHECK(HistoryTextLists(row, L"{AAAAAAAA-BBBB-CCCC-DDDD-EEEEEEEEEEEE}", false), "history text: the fork parent's whole id (braces, any case) lists its fork");
        CHECK(!HistoryTextLists(row, L"3f9a2c1e-1111-2222-3333-444455556667", false), "history text: another whole id is an identity claim that fails (never a substring hit)");
        CHECK(!HistoryTextLists(row, L"tlgrm", false) && HistoryTextLists(row, L"tlgrm", true), "history text: letters in order hit only with the Fuzzy scope");
        CHECK(!HistoryTextLists(row, L"\"tlgrm\"", true), "history text: a quoted phrase stays exact under Fuzzy");
        CHECK(!HistoryTextLists(row, L"backup.sh", false), "history text: without the paths, a touched file does not list the row");
        const std::vector<std::wstring> paths{ L"K:\\homelab\\proxmox\\backup.sh", L"C:/Users/eli/notes.md" };
        CHECK(HistoryTextLists(row, L"backup.sh", false, paths), "history text: a touched file's name lists the row with the paths");
        CHECK(HistoryTextLists(row, L"homelab/proxmox", false, paths), "history text: a touched folder lists it, slash-insensitively");
        CHECK(HistoryTextLists(row, L"queue notes.md", false, paths), "history text: one term on the title, the other on a touched path");
        CHECK(!HistoryTextLists(row, L"3f9a2c1e-1111-2222-3333-444455556667", false, { L"K:\\x\\3f9a2c1e-1111-2222-3333-444455556667.txt" }), "history text: a GUID term never asks the paths (identity only)");
        CHECK(!SidePanelHistoryTermHitsPath(L"", ParseSessionQuery(L"x").front(), false), "history text: an empty path hits nothing");
    }

    // --- the facts a closed row gives the funnel's matcher ---
    {
        auto row = HistoryRow(L"r1", L"proxmox backup job", L"K:\\homelab\\proxmox", kNow - 2LL * 3600 * 1000);
        row.inferredDir = L"K:\\homelab";
        row.branch = L"main";
        row.tags = { L"Release" };
        row.favorite = true;
        row.draft = true;
        const auto facts = SidePanelHistoryFactsOf(row, /*folderKeys*/ true, /*inForkFamily*/ false);
        CHECK(facts.closed && !facts.unread && !facts.pinned, "history facts: closed, never unread, never pinned");
        CHECK(facts.tags == &row.tags && facts.favorite && facts.draft && facts.branch == L"main", "history facts: the tags (by pointer), the star, the draft and the branch are the row's");
        CHECK(facts.launchKey == NormDirKey(L"K:\\homelab\\proxmox") && facts.inferredKey == NormDirKey(L"K:\\homelab"), "history facts: the folder keys of the launch and inferred folders");
        const auto noKeys = SidePanelHistoryFactsOf(row, /*folderKeys*/ false, /*inForkFamily*/ true);
        CHECK(noKeys.launchKey.empty() && noKeys.inferredKey.empty() && noKeys.inForkFamily, "history facts: no folder keys unless asked; the fork family verdict is the caller's");

        SidePanelFilters none;
        CHECK(SidePanelFilterMatcher(none, kNow).Matches(facts, true), "history facts: no filter lists a closed row");
        SidePanelFilters idle;
        (void)SidePanelToggleState(idle, SidePanelStateBit(SessionState::Idle));
        CHECK(!SidePanelFilterMatcher(idle, kNow).Matches(facts, true), "history facts: a pick of session states hides a closed row - even Idle, the state its facts carry");
        SidePanelFilterFacts open = facts;
        open.closed = false;
        CHECK(SidePanelFilterMatcher(idle, kNow).Matches(open, true), "history facts: the same facts as an OPEN card still pass Idle (open cards unchanged)");
        SidePanelFilters closedPick;
        (void)SidePanelToggleState(closedPick, kSidePanelClosedStateBit);
        CHECK(SidePanelFilterMatcher(closedPick, kNow).Matches(facts, true) && !SidePanelFilterMatcher(closedPick, kNow).Matches(open, true),
              "history facts: Closed tabs lists the closed row and hides the same session as an open card");
        SidePanelFilters closedOut;
        (void)SidePanelToggleNotState(closedOut, kSidePanelClosedStateBit);
        CHECK(!SidePanelFilterMatcher(closedOut, kNow).Matches(facts, true) && SidePanelFilterMatcher(closedOut, kNow).Matches(open, true),
              "history facts: Closed tabs left out hides the closed row and keeps the open card");
        SidePanelFilters unread;
        unread.unread = true;
        SidePanelFilters pinned;
        pinned.pinned = true;
        CHECK(!SidePanelFilterMatcher(unread, kNow).Matches(facts, true) && !SidePanelFilterMatcher(pinned, kNow).Matches(facts, true), "history facts: Unread and Pinned hide every closed row");
        SidePanelFilters fav;
        fav.favorite = true;
        fav.draft = true;
        CHECK(SidePanelFilterMatcher(fav, kNow).Matches(facts, true), "history facts: Favorite and Unsent draft judge the closed row's own star and draft");
        SidePanelFilters tag;
        (void)SidePanelToggleTag(tag, L"release");
        CHECK(SidePanelFilterMatcher(tag, kNow).Matches(facts, true), "history facts: By Tag reads the row's tags (folded)");
        SidePanelFilters recent;
        (void)SidePanelSetActiveWithin(recent, 60);
        SidePanelFilters day;
        (void)SidePanelSetActiveWithin(day, 1440);
        CHECK(!SidePanelFilterMatcher(recent, kNow).Matches(facts, true) && SidePanelFilterMatcher(day, kNow).Matches(facts, true), "history facts: Active within judges the row's last activity (2 h ago: not in 1 h, in 24 h)");
        SidePanelFilters folder;
        (void)SidePanelAddFolderFilter(folder, L"K:\\homelab", /*includeSubfolders*/ false);
        CHECK(SidePanelFilterMatcher(folder, kNow).Matches(facts, true), "history facts: By Folder (exactly) covers the row through its inferred folder");
        CHECK(!SidePanelFilterMatcher(folder, kNow).Matches(noKeys, true), "history facts: without folder keys By Folder covers nothing (the caller must ask for them)");
        SidePanelFilters branch;
        branch.branches = { L"main" };
        CHECK(SidePanelFilterMatcher(branch, kNow).Matches(facts, true), "history facts: By Branch reads the row's branch");
        CHECK(!SidePanelFilterMatcher(none, kNow).Matches(facts, false), "history facts: the text's verdict still decides");
    }

    // --- CLOSED TABS (SIDE_PANEL.md section 2l "Closed tabs"): the query is asked without By State, and the list gives that one
    //     verdict itself, so a click on a state never waits for the worker ---
    {
        const uint32_t runningBit = SidePanelStateBit(SessionState::Running);
        SidePanelFilters f;
        f.states = runningBit | kSidePanelClosedStateBit;
        f.notStates = SidePanelStateBit(SessionState::Done);
        f.favorite = true;
        f.tags = { L"release" };
        (void)SidePanelAddFolderFilter(f, L"K:\\homelab", /*includeSubfolders*/ true);
        auto stateless = f;
        stateless.states = stateless.notStates = 0;
        CHECK(SidePanelHistoryQueryFilters(f) == stateless, "history query: everything that applies but By State and its NOT");
        auto draftOff = f;
        draftOff.draft = true;
        draftOff.offFacets = SidePanelFacetBit(SidePanelFacet::Draft);
        CHECK(SidePanelHistoryQueryFilters(draftOff) == stateless, "history query: a chip switched off is not asked for, nor its switch");
        auto paused = f;
        paused.paused = true;
        CHECK(SidePanelHistoryQueryFilters(paused) == SidePanelFilters{}, "history query: a paused row asks for every closed session");

        // THE SPLIT CHANGES NOTHING: for every closed row and every record, "the list lets closed rows through AND the query
        // found this one" is the matcher's own verdict on the whole record.
        std::vector<SidePanelHistoryRow> rows;
        for (const bool star : { false, true })
        {
            for (const bool drafted : { false, true })
            {
                for (const wchar_t* dir : { L"K:\\homelab\\proxmox", L"D:\\work" })
                {
                    for (const int64_t agoMinutes : { int64_t{ 5 }, int64_t{ 300 } })
                    {
                        auto row = HistoryRow(std::to_wstring(rows.size()), L"t", dir, kNow - agoMinutes * 60'000);
                        row.favorite = star;
                        row.draft = drafted;
                        row.branch = star ? L"main" : L"dev";
                        if (drafted)
                        {
                            row.tags = { L"Release" };
                        }
                        rows.push_back(std::move(row));
                    }
                }
            }
        }
        std::vector<SidePanelFilters> others(1); // the empty record first
        {
            SidePanelFilters o;
            o.favorite = true;
            others.push_back(o);
            o = {};
            o.notDraft = true;
            others.push_back(o);
            o = {};
            (void)SidePanelAddFolderFilter(o, L"K:\\homelab", true);
            o.activeWithinMinutes = 60;
            others.push_back(o);
            o = {};
            o.tags = { L"release" };
            o.notBranches = { L"main" };
            others.push_back(o);
            o = {};
            o.unread = true; // hides every closed row: the query then finds none, whatever By State says
            others.push_back(o);
        }
        bool same = true;
        size_t judged = 0;
        size_t listed = 0;
        for (const auto& other : others)
        {
            for (const uint32_t states : { 0u, runningBit, kSidePanelClosedStateBit, runningBit | kSidePanelClosedStateBit })
            {
                for (const uint32_t notStates : { 0u, SidePanelStateBit(SessionState::Idle), kSidePanelClosedStateBit })
                {
                    if ((states & notStates) != 0)
                    {
                        continue; // a value is picked or left out, never both
                    }
                    for (const bool pausedRow : { false, true })
                    {
                        for (const uint32_t offFacets : { 0u, SidePanelFacetBit(SidePanelFacet::State), SidePanelFacetBit(SidePanelFacet::NotState), SidePanelFacetBit(SidePanelFacet::Favorite) })
                        {
                            auto record = other;
                            record.states = states;
                            record.notStates = notStates;
                            record.paused = pausedRow;
                            record.offFacets = offFacets;
                            const SidePanelFilterMatcher whole{ record, kNow };
                            const SidePanelFilterMatcher query{ SidePanelHistoryQueryFilters(record), kNow };
                            const bool listKeeps = SidePanelStatesKeepClosed(record);
                            for (const auto& row : rows)
                            {
                                const auto facts = SidePanelHistoryFactsOf(row, /*folderKeys*/ true, false);
                                const bool wanted = whole.Matches(facts, true);
                                same = same && wanted == (listKeeps && query.Matches(facts, true));
                                listed += wanted ? 1 : 0;
                                ++judged;
                            }
                        }
                    }
                }
            }
        }
        CHECK(same && judged == others.size() * 10 * 2 * 4 * rows.size() && listed > 0 && listed < judged, // 10: the 4 x 3 mask pairs less the two that overlap
              "history query: By State taken out of the query and asked by the list itself lists exactly what the whole filter lists");
    }

    // --- when a filter change must ask the closed list's query again ---
    {
        const uint32_t idleBit = SidePanelStateBit(SessionState::Idle);
        const auto states = [](uint32_t picked, uint32_t leftOut) {
            SidePanelFilters f;
            f.states = picked;
            f.notStates = leftOut;
            return f;
        };
        CHECK(!SidePanelHistoryAnswerMoved({}, states(idleBit, 0), false, false) && !SidePanelHistoryAnswerMoved(states(idleBit, 0), states(idleBit | kSidePanelClosedStateBit, 0), false, false) &&
                  !SidePanelHistoryAnswerMoved(states(0, 0), states(0, kSidePanelClosedStateBit), true, false) && !SidePanelHistoryAnswerMoved(states(idleBit, idleBit << 1), {}, true, false),
              "history again: By State picked, widened, left out or dropped - the same rows, nothing is asked");
        auto stateOff = states(idleBit, 0);
        stateOff.offFacets = SidePanelFacetBit(SidePanelFacet::State);
        CHECK(!SidePanelHistoryAnswerMoved(states(idleBit, 0), stateOff, true, false), "history again: the state chip switched off - nothing is asked");
        SidePanelFilters draft;
        draft.draft = true;
        CHECK(SidePanelHistoryAnswerMoved({}, draft, false, false) && SidePanelHistoryAnswerMoved(draft, {}, false, false), "history again: any other filter picked or dropped asks");
        auto draftOff = draft;
        draftOff.offFacets = SidePanelFacetBit(SidePanelFacet::Draft);
        CHECK(SidePanelHistoryAnswerMoved(draft, draftOff, false, false) && SidePanelHistoryAnswerMoved(draftOff, draft, false, false), "history again: its chip switched off or on asks");
        auto draftPaused = draft;
        draftPaused.paused = true;
        auto resumedByState = draft;
        resumedByState.states = kSidePanelClosedStateBit;
        CHECK(SidePanelHistoryAnswerMoved(draftPaused, resumedByState, false, false), "history again: a state picked in a paused row brings the other filters back - asks");
        auto idlePaused = states(idleBit, 0);
        idlePaused.paused = true;
        const auto resumed = states(idleBit | kSidePanelClosedStateBit, 0);
        CHECK(!SidePanelHistoryAnswerMoved(idlePaused, resumed, false, false), "history again: ...but nothing is asked when only states were paused");
        CHECK(SidePanelHistoryAnswerMoved(idlePaused, resumed, true, false), "history again: ...and a typed text, which the pause covered, applies again - asks");
        CHECK(!SidePanelHistoryAnswerMoved(idlePaused, resumed, true, true), "history again: ...unless the text's own chip is off");
        CHECK(!SidePanelHistoryAnswerMoved(draft, draft, true, false), "history again: the same record asks nothing");
    }

    // --- the line that says why the filter's closed tabs are not there: the header's Closed is off ---
    {
        const std::wstring_view words = L"No closed tabs: Closed is off in the header";
        SidePanelFilters f;
        CHECK(SidePanelClosedOffHint(f, false).empty() && SidePanelClosedOffHint(f, true).empty(), "closed off line: nothing while no filter asks for closed tabs");
        f.states = kSidePanelClosedStateBit;
        CHECK(SidePanelClosedOffHint(f, false) == words && SidePanelClosedOffHint(f, true).empty(), "closed off line: Closed tabs picked - said while the header's Closed is off, gone once it is on");
        f.states |= SidePanelStateBit(SessionState::Idle);
        CHECK(SidePanelClosedOffHint(f, false) == words, "closed off line: beside a state too");
        auto off = f;
        off.offFacets = SidePanelFacetBit(SidePanelFacet::State);
        auto paused = f;
        paused.paused = true;
        CHECK(SidePanelClosedOffHint(off, false).empty() && SidePanelClosedOffHint(paused, false).empty(), "closed off line: a pick that is off asks for nothing");
        SidePanelFilters out;
        out.notStates = kSidePanelClosedStateBit;
        SidePanelFilters idle;
        idle.states = SidePanelStateBit(SessionState::Idle);
        CHECK(SidePanelClosedOffHint(out, false).empty() && SidePanelClosedOffHint(idle, false).empty(), "closed off line: nothing while closed tabs are left out, or only states are picked");
    }

    // --- the three views the Closed button steps through (SIDE_PANEL.md section 2w) ---
    {
        using View = SidePanelClosedView;
        CHECK(SidePanelNextClosedView(View::OpenOnly) == View::OpenAndClosed && SidePanelNextClosedView(View::OpenAndClosed) == View::ClosedOnly &&
                  SidePanelNextClosedView(View::ClosedOnly) == View::OpenOnly,
              "closed views: a click steps on - open, open and closed, only closed, open again");
        CHECK(SidePanelClosedViewOf(false, false) == View::OpenOnly && SidePanelClosedViewOf(true, false) == View::OpenAndClosed && SidePanelClosedViewOf(true, true) == View::ClosedOnly,
              "closed views: the two stored booleans");
        CHECK(SidePanelClosedViewOf(false, true) == View::OpenOnly, "closed views: an 'only' left beside 'off' (an older build switched it off) lists the open sessions, never an empty list");
        bool survives = true;
        bool listsSomething = true;
        for (const auto view : { View::OpenOnly, View::OpenAndClosed, View::ClosedOnly })
        {
            // The app keeps a view as the two members it writes from these two answers.
            survives = survives && SidePanelClosedViewOf(SidePanelViewListsClosed(view), !SidePanelViewListsOpen(view)) == view;
            listsSomething = listsSomething && (SidePanelViewListsClosed(view) || SidePanelViewListsOpen(view));
        }
        CHECK(survives, "closed views: each one survives being kept as its two booleans");
        CHECK(listsSomething && !SidePanelViewListsClosed(View::OpenOnly) && SidePanelViewListsOpen(View::OpenAndClosed) && SidePanelViewListsClosed(View::OpenAndClosed) && !SidePanelViewListsOpen(View::ClosedOnly),
              "closed views: what each one lists");

        // The view a window opens in: its own choice when its record has one, else the last one picked in any window.
        CHECK(SidePanelClosedViewSeed(-1, -1, true, true) == View::ClosedOnly && SidePanelClosedViewSeed(-1, -1, true, false) == View::OpenAndClosed && SidePanelClosedViewSeed(-1, -1, false, true) == View::OpenOnly,
              "closed views: a window that never chose opens in the last view picked anywhere");
        CHECK(SidePanelClosedViewSeed(1, 1, false, false) == View::ClosedOnly && SidePanelClosedViewSeed(1, 0, true, true) == View::OpenAndClosed && SidePanelClosedViewSeed(0, 0, true, true) == View::OpenOnly,
              "closed views: the window's own choice wins over the default");
        CHECK(SidePanelClosedViewSeed(1, -1, true, true) == View::OpenAndClosed, "closed views: a record from before the third view stays 'open and closed' - it borrows no 'only' from the default");
        CHECK(SidePanelClosedViewSeed(-1, 1, true, false) == View::OpenAndClosed, "closed views: ...and an 'only' alone in a record is no choice of its own");

        CHECK(std::wstring_view{ SidePanelClosedViewStatus(View::OpenOnly) } == L"off" && std::wstring_view{ SidePanelClosedViewStatus(View::OpenAndClosed) } == L"on" &&
                  std::wstring_view{ SidePanelClosedViewStatus(View::ClosedOnly) } == L"only",
              "closed views: the button's status words ('off' and 'on' as with two states)");
        CHECK(std::wstring_view{ SidePanelClosedViewWords(View::OpenOnly) } == L"Open sessions" && std::wstring_view{ SidePanelClosedViewWords(View::OpenAndClosed) } == L"Open and closed sessions" &&
                  std::wstring_view{ SidePanelClosedViewWords(View::ClosedOnly) } == L"Only closed sessions",
              "closed views: the log's words");
        CHECK(std::wstring_view{ SidePanelClosedViewPanelLine(View::OpenOnly) } == L"Open sessions. A click adds the closed ones." &&
                  std::wstring_view{ SidePanelClosedViewPanelLine(View::OpenAndClosed) } == L"Open and closed sessions. A click leaves only the closed ones." &&
                  std::wstring_view{ SidePanelClosedViewPanelLine(View::ClosedOnly) } == L"Only closed sessions. A click brings the open ones back.",
              "closed views: the hover panel says what is listed and what the next click does");
        bool startsWithItsWords = true;
        for (const auto view : { View::OpenOnly, View::OpenAndClosed, View::ClosedOnly })
        {
            startsWithItsWords = startsWithItsWords && std::wstring_view{ SidePanelClosedViewPanelLine(view) }.starts_with(std::wstring{ SidePanelClosedViewWords(view) } + L". ");
        }
        CHECK(startsWithItsWords, "closed views: the hover panel names a view as the log does");
    }

    // --- the line of a list that cannot hold anything: only closed sessions listed, and the state filter keeps none of them ---
    {
        using View = SidePanelClosedView;
        const std::wstring_view words = L"No open tabs: Closed lists only closed ones";
        SidePanelFilters none;
        CHECK(SidePanelOnlyClosedHint(none, View::ClosedOnly).empty(), "only closed line: nothing while no state is picked or left out");
        SidePanelFilters running;
        running.states = SidePanelStateBit(SessionState::Running);
        CHECK(SidePanelOnlyClosedHint(running, View::ClosedOnly) == words, "only closed line: Running picked while only closed sessions are listed - said, with the button that decides it");
        CHECK(SidePanelOnlyClosedHint(running, View::OpenAndClosed).empty() && SidePanelOnlyClosedHint(running, View::OpenOnly).empty(), "only closed line: the other two views list open sessions, so the filter's own list says enough");
        auto withClosed = running;
        withClosed.states |= kSidePanelClosedStateBit;
        SidePanelFilters out;
        out.notStates = kSidePanelClosedStateBit;
        CHECK(SidePanelOnlyClosedHint(withClosed, View::ClosedOnly).empty() && SidePanelOnlyClosedHint(out, View::ClosedOnly) == words, "only closed line: gone with Closed tabs picked too, said when they are left out");
        auto off = running;
        off.offFacets = SidePanelFacetBit(SidePanelFacet::State);
        auto paused = running;
        paused.paused = true;
        CHECK(SidePanelOnlyClosedHint(off, View::ClosedOnly).empty() && SidePanelOnlyClosedHint(paused, View::ClosedOnly).empty(), "only closed line: a pick that is off hides nothing");
        // Every set of picked and left-out states (a state is never both) in every view: the list's last line has at most one
        // reason, and this one is said exactly when neither an open nor a closed session can be listed.
        bool oneReason = true;
        bool exact = true;
        for (uint32_t states = 0; states < 128; ++states)
        {
            for (uint32_t notStates = 0; notStates < 128; ++notStates)
            {
                if ((states & notStates) != 0)
                {
                    continue;
                }
                SidePanelFilters f;
                f.states = states;
                f.notStates = notStates;
                const bool keepsClosed = (states == 0 || (states & kSidePanelClosedStateBit) != 0) && (notStates & kSidePanelClosedStateBit) == 0;
                for (const auto view : { View::OpenOnly, View::OpenAndClosed, View::ClosedOnly })
                {
                    const bool only = !SidePanelOnlyClosedHint(f, view).empty();
                    oneReason = oneReason && !(only && !SidePanelClosedOffHint(f, SidePanelViewListsClosed(view)).empty());
                    exact = exact && only == (view == View::ClosedOnly && !keepsClosed);
                }
            }
        }
        CHECK(oneReason, "only closed line: never together with 'Closed is off in the header' - over every set of states and every view");
        CHECK(exact, "only closed line: said exactly when the view leaves out the open sessions and the filter the closed ones");
    }

    // --- the order: the card order applied to history, behind the tiers ---
    {
        auto a = HistoryRow(L"a", L"Alpha", L"K:\\x", 1000);
        auto b = HistoryRow(L"b", L"beta", L"K:\\x", 3000);
        auto c = HistoryRow(L"c", L"Gamma", L"K:\\x", 2000);
        a.createdMs = 50;
        b.createdMs = 10;
        c.createdMs = 30;
        a.turnMs = 5;
        b.turnMs = 7;
        c.turnMs = 9;
        const auto ordered = [](ExplorerSort mode, std::vector<SidePanelHistoryRow> rows) {
            std::sort(rows.begin(), rows.end(), [mode](const SidePanelHistoryRow& x, const SidePanelHistoryRow& y) { return SidePanelHistoryLess(mode, x, y); });
            std::wstring ids;
            for (const auto& r : rows)
            {
                ids += r.id;
            }
            return ids;
        };
        CHECK(ordered(ExplorerSort::MostActive, { a, b, c }) == L"bca", "history order: MOST ACTIVE = the last activity, newest first");
        CHECK(ordered(ExplorerSort::ByPid, { a, b, c }) == L"bca", "history order: BY PID reads like MOST ACTIVE (a closed session has no pid)");
        CHECK(ordered(ExplorerSort::MostRecent, { a, b, c }) == L"cba", "history order: MOST RECENT = the newest turn boundary");
        CHECK(ordered(ExplorerSort::Newest, { a, b, c }) == L"acb", "history order: NEWEST = created, newest first");
        CHECK(ordered(ExplorerSort::Oldest, { a, b, c }) == L"bca", "history order: OLDEST = created, oldest first");
        CHECK(ordered(ExplorerSort::Alpha, { c, b, a }) == L"abc", "history order: A-Z by title, case-insensitive");
        auto tier1 = HistoryRow(L"z", L"Zeta", L"K:\\x", 9999);
        tier1.tier = 1;
        CHECK(ordered(ExplorerSort::MostActive, { tier1, a, b, c }) == L"bcaz", "history order: a row found only in its conversation comes after every name match, however recent");
        auto unknownA = HistoryRow(L"u1", L"Same", L"K:\\x", 0);
        auto unknownB = HistoryRow(L"u2", L"Same", L"K:\\x", -5);
        CHECK(ordered(ExplorerSort::MostActive, { unknownB, a, unknownA }) == L"au1u2", "history order: unknown times sort last, then by title, then by id");
        CHECK(ordered(ExplorerSort::Oldest, { unknownA, b, unknownB }) == L"bu1u2", "history order: OLDEST puts unknown creation times last too");

        // A strict weak ordering over a seeded mix with duplicate and unknown keys: irreflexive, asymmetric and transitive
        // (checked over every triple), so std::sort's contract holds for every mode.
        std::vector<SidePanelHistoryRow> mix;
        uint64_t seed = 0x5E55'2026'1123ull;
        const auto next = [&seed]() { seed = seed * 6364136223846793005ull + 1442695040888963407ull; return seed >> 33; };
        for (int i = 0; i < 24; ++i)
        {
            auto r = HistoryRow(std::to_wstring(i), (next() % 2) ? L"same" : L"Other", L"K:\\x", static_cast<int64_t>(next() % 4) - 1);
            r.createdMs = static_cast<int64_t>(next() % 4) - 1;
            r.turnMs = static_cast<int64_t>(next() % 4) - 1;
            r.tier = static_cast<uint8_t>(next() % 2);
            mix.push_back(std::move(r));
        }
        bool strictWeak = true;
        for (const auto mode : { ExplorerSort::Newest, ExplorerSort::Oldest, ExplorerSort::MostActive, ExplorerSort::Alpha, ExplorerSort::ByPid, ExplorerSort::MostRecent })
        {
            for (const auto& x : mix)
            {
                strictWeak = strictWeak && !SidePanelHistoryLess(mode, x, x);
                for (const auto& y : mix)
                {
                    const bool xy = SidePanelHistoryLess(mode, x, y);
                    strictWeak = strictWeak && !(xy && SidePanelHistoryLess(mode, y, x));
                    for (const auto& z : mix)
                    {
                        if (xy && SidePanelHistoryLess(mode, y, z))
                        {
                            strictWeak = strictWeak && SidePanelHistoryLess(mode, x, z);
                        }
                    }
                }
            }
        }
        CHECK(strictWeak, "history order: a strict weak ordering in every mode (irreflexive, asymmetric, transitive) with unknown and equal keys");
    }

    // --- the ranges: grows as you scroll ---
    {
        CHECK(kSidePanelHistoryFirstRange == 40 && kSidePanelHistoryRangeStep == 40, "history ranges: 40 rows first, 40 more each time (the user's mockup)");
        // 10 open cards above, 40 history rows loaded of 500, a viewport of 9 rows.
        CHECK(SidePanelHistoryNextLoaded(40, 500, 10, 20, 9) == 40, "history ranges: realized rows far from the end - nothing due");
        CHECK(SidePanelHistoryNextLoaded(40, 500, 10, 41, 9) == 80, "history ranges: within one viewport of the end - the next 40 are due");
        CHECK(SidePanelHistoryNextLoaded(40, 500, 10, 50, 9) == 80, "history ranges: at the very end - the next 40");
        CHECK(SidePanelHistoryNextLoaded(480, 500, 10, 490, 9) == 500, "history ranges: the last range stops at the total");
        CHECK(SidePanelHistoryNextLoaded(500, 500, 10, 510, 9) == 500, "history ranges: everything loaded - nothing more");
        CHECK(SidePanelHistoryNextLoaded(600, 500, 10, 0, 9) == 500, "history ranges: a loaded count past a shrunk total is cut to it");
        CHECK(SidePanelHistoryNextLoaded(40, 500, 10, 49, 0) == 80, "history ranges: a viewport of no rows counts as one");
        CHECK(SidePanelHistoryNextLoaded(0, 3, 0, 0, 9) == 3, "history ranges: an empty list asks for its first rows");
    }

    // --- the divider's geometry ---
    {
        SidePanelListGeometry none;
        none.count = 100;
        none.stride = 66.0;
        CHECK(!none.HasHeader(), "history geometry: no header row, no band");
        CHECK(SidePanelUniformOffset(none, 1234.5) == 1234.5, "history geometry: without a band every offset is uniform already");
        const auto plain = SidePanelSpacersWithHeader(none, RowRange{ 10, 20 });
        CHECK(plain.top == 660.0 && plain.bottom == 80.0 * 66.0, "history geometry: without a band the spacers are SpacersFor's");

        SidePanelListGeometry geo;
        geo.count = 100;
        geo.stride = 66.0;
        geo.headerRow = 12;
        geo.headerHeight = 20.0;
        const double bandTop = 12 * 66.0;
        CHECK(geo.HasHeader(), "history geometry: a header row inside the list has a band");
        CHECK(SidePanelUniformOffset(geo, 100.0) == 100.0 && SidePanelUniformOffset(geo, bandTop) == bandTop, "history geometry: above the band nothing moves");
        CHECK(SidePanelUniformOffset(geo, bandTop + 7.0) == bandTop && SidePanelUniformOffset(geo, bandTop + 19.9) == bandTop, "history geometry: inside the band the offset is its row's top");
        CHECK(SidePanelUniformOffset(geo, bandTop + 20.0 + 5.0) == bandTop + 5.0, "history geometry: below the band its height is taken off");
        CHECK(std::isnan(SidePanelUniformOffset(geo, std::nan(""))), "history geometry: a non-finite offset comes back as it is");
        const auto above = SidePanelSpacersWithHeader(geo, RowRange{ 20, 30 });
        CHECK(above.top == 20 * 66.0 + 20.0 && above.bottom == 70 * 66.0, "history geometry: the band's row above the cards - the top spacer holds it");
        const auto below = SidePanelSpacersWithHeader(geo, RowRange{ 0, 10 });
        CHECK(below.top == 0.0 && below.bottom == 90 * 66.0 + 20.0, "history geometry: the band's row below the cards - the bottom spacer holds it");
        const auto inside = SidePanelSpacersWithHeader(geo, RowRange{ 10, 15 });
        CHECK(inside.top == 10 * 66.0 && inside.bottom == 85 * 66.0, "history geometry: the band's row has a card - the card holds the band, neither spacer does");
        // The list is count * stride + band tall whichever rows are realized (a realized band row's card is stride + band).
        bool constant = true;
        for (size_t first = 0; first <= geo.count; first += 3)
        {
            for (size_t last = first; last <= geo.count; last += 7)
            {
                const auto s = SidePanelSpacersWithHeader(geo, RowRange{ first, last });
                const bool bandCard = geo.headerRow >= first && geo.headerRow < last;
                const double cards = static_cast<double>(last - first) * geo.stride + (bandCard ? geo.headerHeight : 0.0);
                constant = constant && std::fabs(s.top + cards + s.bottom - (geo.count * geo.stride + geo.headerHeight)) < 1e-6;
            }
        }
        CHECK(constant, "history geometry: the extent is the same for every realized range (a scroll in flight never sees it move)");
        SidePanelListGeometry past = geo;
        past.headerRow = 100; // == count: no row carries it
        CHECK(!past.HasHeader() && SidePanelUniformOffset(past, 9999.0) == 9999.0, "history geometry: a header row past the list is no band");
    }

    // --- the words ---
    {
        CHECK(SidePanelHistoryCountText(0) == L"0" && SidePanelHistoryCountText(7) == L"7" && SidePanelHistoryCountText(999) == L"999", "history words: small counts have no separator");
        CHECK(SidePanelHistoryCountText(1000) == L"1,000" && SidePanelHistoryCountText(1284) == L"1,284", "history words: thousands");
        CHECK(SidePanelHistoryCountText(1000000) == L"1,000,000" && SidePanelHistoryCountText(12345678) == L"12,345,678", "history words: millions");
        CHECK(SidePanelHistoryDividerText(1284) == L"CLOSED \x00B7 1,284", "history words: the divider band");
        CHECK(SidePanelHistoryFooterText(true, 0, 0) == L"Reading the closed sessions\x2026", "history words: the footer before the first result");
        CHECK(SidePanelHistoryFooterText(false, 120, 1284) == L"Loading 40 more\x2026 (120 of 1,284)", "history words: the footer while a range is due");
        CHECK(SidePanelHistoryFooterText(false, 1270, 1284) == L"Loading 14 more\x2026 (1,270 of 1,284)", "history words: the last range names what is left");
        CHECK(SidePanelHistoryFooterText(false, 1284, 1284).empty(), "history words: no footer once everything is loaded");
    }
}

// TestSidePanelStats pins the STATS ROW's rules (AgentMaster/SidePanelStats.h, SIDE_PANEL.md section 2s; the user's request of
// 2026-11-26 - "a whole row dedicated to stats ... 'o4 o1 o5 o2  1119 of 1119', each o is a circle colored like in the
// card's status" - and their picks: always in card mode, a click toggles the state filter, a closed circle, only states
// with sessions). See the file header for what each block proves.
void TestSidePanelStats()
{
    std::wprintf(L"Side panel stats row (SidePanelStats.h, SIDE_PANEL.md section 2s):\n");
    const uint32_t runningBit = kSidePanelStateChoices[0].bit;
    const uint32_t errorBit = kSidePanelStateChoices[3].bit;

    // --- the places: the six states in the board's order, the closed circle, the queue's ---
    {
        CHECK(kSidePanelStatsStateCount == 6 && kSidePanelStatsCircleCount == 8 && kSidePanelStatsClosedIndex == 6 && kSidePanelStatsQueuedIndex == 7, "stats places: six state circles, then the closed one, then the queue's");
        CHECK(SidePanelStatsStateIndex(SessionState::Running) == 0 && SidePanelStatsStateIndex(SessionState::WaitingForInput) == 1 &&
                  SidePanelStatsStateIndex(SessionState::NeedsApproval) == 2 && SidePanelStatsStateIndex(SessionState::Error) == 3 &&
                  SidePanelStatsStateIndex(SessionState::Idle) == 4 && SidePanelStatsStateIndex(SessionState::Done) == 5,
              "stats places: the states in the board's column order (Running, Waiting for you, Needs approval, Error, Idle, Done)");
        CHECK(SidePanelStatsStateIndex(static_cast<SessionState>(200)) == kSidePanelStatsStateCount, "stats places: a state no entry owns has no place (never a wrong circle)");
        SidePanelStatsCounts counts;
        counts.Note(SessionState::Running);
        counts.Note(SessionState::Running);
        counts.Note(SessionState::Idle);
        counts.Note(static_cast<SessionState>(200));
        CHECK(counts.states[0] == 2 && counts.states[4] == 1 && counts.states[1] == 0 && counts.states[2] == 0 && counts.states[3] == 0 && counts.states[5] == 0 && counts.closed == 0,
              "stats counts: Note counts a session in its state's place, an unknown state nowhere, never the closed count");
    }

    // --- the counts as the list update gathers them: the app's loop replayed on the pure matcher (faceted By State) ---
    {
        constexpr int64_t kNow = 1'764'115'200'000; // a fixed clock (2025-11-26)
        struct Row
        {
            const wchar_t* dir;
            SessionState state;
        };
        const Row rows[] = {
            { L"K:\\src\\app", SessionState::Running },
            { L"K:\\src\\app", SessionState::Running },
            { L"K:\\src\\app", SessionState::WaitingForInput },
            { L"K:\\src\\app", SessionState::Idle },
            { L"K:\\other", SessionState::Running },
            { L"K:\\other", SessionState::NeedsApproval },
        };
        // TerminalPage::_SidePanelRebuildCards's rule: no matcher while nothing applies (every session listed and counted);
        // else a session counts in its circle when every facet but State passes, and is listed when every facet passes.
        const auto gather = [&](const SidePanelFilters& f, size_t& listed) {
            SidePanelStatsCounts counts;
            listed = 0;
            const bool narrows = SidePanelFiltersNarrow(f);
            const SidePanelFilterMatcher matcher{ f, kNow };
            for (const auto& row : rows)
            {
                if (!narrows)
                {
                    counts.Note(row.state);
                    ++listed;
                    continue;
                }
                const uint32_t passed = matcher.Passed(FilterFacts(row.dir, L"", row.state), /*textOk*/ true);
                if (SidePanelPassesAllBut(passed, SidePanelFacet::State))
                {
                    counts.Note(row.state);
                }
                listed += passed == kSidePanelAllFacets ? 1 : 0;
            }
            return counts;
        };
        const auto sum = [](const SidePanelStatsCounts& c) {
            size_t n = 0;
            for (const size_t v : c.states)
            {
                n += v;
            }
            return n;
        };
        size_t listed = 0;
        const auto all = gather(SidePanelFilters{}, listed);
        CHECK(listed == 6 && all.states[0] == 3 && all.states[1] == 1 && all.states[2] == 1 && all.states[4] == 1 && sum(all) == listed,
              "stats gather: no filter - every session counted in its state, the circles add up to the list");
        SidePanelFilters folder;
        (void)SidePanelAddFolderFilter(folder, L"K:\\src\\app", /*includeSubfolders*/ true);
        const auto inApp = gather(folder, listed);
        CHECK(listed == 4 && inApp.states[0] == 2 && inApp.states[1] == 1 && inApp.states[4] == 1 && inApp.states[2] == 0 && sum(inApp) == listed,
              "stats gather: a folder filter - only its sessions counted, still adding up to the list");
        SidePanelFilters running = folder;
        (void)SidePanelToggleState(running, runningBit);
        const auto faceted = gather(running, listed);
        CHECK(listed == 2 && faceted.states[0] == 2, "stats gather: folder AND Running - the Running circle counts exactly the cards listed");
        CHECK(faceted.states[1] == 1 && faceted.states[4] == 1 && faceted.states[2] == 0,
              "stats gather: ...and an unpicked circle counts what a click would add - the folder still applies to it (the other folder's Needs approval stays out)");
        SidePanelFilters paused = running;
        paused.paused = true;
        const auto whilePaused = gather(paused, listed);
        CHECK(listed == 6 && whilePaused.states[0] == 3 && whilePaused.states[2] == 1 && sum(whilePaused) == listed, "stats gather: a paused row - everything listed, everything counted");
        SidePanelFilters stateOff = running;
        stateOff.offFacets = SidePanelFacetBit(SidePanelFacet::State);
        const auto chipOff = gather(stateOff, listed);
        CHECK(listed == 4 && chipOff.states[0] == 2 && chipOff.states[1] == 1 && sum(chipOff) == listed, "stats gather: the state chip switched off - the folder alone narrows, and the circles add up again");

        // ...and with the header's Closed on: the closed list's query is asked WITHOUT By State (SidePanelHistoryQueryFilters), its
        // row count is the closed circle's count, and the list shows all of them or none (SidePanelStatesKeepClosed). The same
        // two numbers as the funnel's: its Closed tabs row counts the closed sessions that pass everything but By State's pair.
        const wchar_t* const closedDirs[] = { L"K:\\src\\app", L"K:\\src\\app\\tools", L"K:\\other" };
        const auto withClosed = [&](const SidePanelFilters& f, size_t& listedAll, size_t& funnelRow) {
            auto counts = gather(f, listedAll);
            const SidePanelFilterMatcher query{ SidePanelHistoryQueryFilters(f), kNow };
            const SidePanelFilterMatcher funnel{ SidePanelFiltersForCounts(f), kNow };
            funnelRow = 0;
            for (const auto* dir : closedDirs)
            {
                auto facts = FilterFacts(dir, L"", SessionState::Running); // the state its record carries: read by nothing below
                facts.closed = true;
                counts.closed += query.Matches(facts, true) ? 1 : 0;
                funnelRow += SidePanelPassesAllButMask(funnel.Passed(facts, true), SidePanelFacetPairBits(SidePanelFacet::State)) ? 1 : 0;
            }
            listedAll += SidePanelStatesKeepClosed(f) ? counts.closed : 0;
            return counts;
        };
        size_t funnelRow = 0;
        const auto everything = withClosed(SidePanelFilters{}, listed, funnelRow);
        CHECK(listed == 9 && everything.closed == 3 && funnelRow == 3 && sum(everything) + everything.closed == listed, "stats gather: Closed on, no filter - the closed circle adds its sessions, and all the circles add up to the list");
        const auto closedInApp = withClosed(folder, listed, funnelRow);
        CHECK(listed == 6 && closedInApp.closed == 2 && funnelRow == 2 && sum(closedInApp) + closedInApp.closed == listed, "stats gather: a folder filter narrows the closed ones too");
        SidePanelFilters onlyClosed = folder;
        (void)SidePanelToggleState(onlyClosed, kSidePanelClosedStateBit);
        const auto closedOnly = withClosed(onlyClosed, listed, funnelRow);
        CHECK(listed == 2 && closedOnly.closed == 2 && funnelRow == 2 && closedOnly.states[0] == 2 && closedOnly.states[1] == 1,
              "stats gather: Closed picked - its circle counts exactly the list, the open states' circles what a click would add");
        const auto hidden = withClosed(running, listed, funnelRow);
        CHECK(listed == 2 && hidden.closed == 2 && funnelRow == 2, "stats gather: Running picked - the closed ones are not listed, and their circle still says how many a click brings back");
        SidePanelFilters noClosed = folder;
        (void)SidePanelToggleNotState(noClosed, kSidePanelClosedStateBit);
        const auto leftOut = withClosed(noClosed, listed, funnelRow);
        CHECK(listed == 4 && leftOut.closed == 2 && funnelRow == 2, "stats gather: Closed left out - the open cards alone, the count kept");
        SidePanelFilters closedPaused = onlyClosed;
        closedPaused.paused = true;
        const auto whilePausedToo = withClosed(closedPaused, listed, funnelRow);
        CHECK(listed == 9 && whilePausedToo.closed == 3, "stats gather: the paused row lists everything again, closed ones included");
    }

    // --- the circles: which show and how each looks ---
    {
        SidePanelStatsCounts counts; // the user's "o4 o1 o5 o2": Running 4, Waiting for you 1, Needs approval 5, Idle 2
        counts.states[0] = 4;
        counts.states[1] = 1;
        counts.states[2] = 5;
        counts.states[4] = 2;
        const auto plain = SidePanelStatsCircles(counts, SidePanelFilters{});
        CHECK(plain.size() == kSidePanelStatsCircleCount, "stats circles: one per place, every time (the app keeps a cell per place)");
        CHECK(plain[0].shown && plain[1].shown && plain[2].shown && !plain[3].shown && plain[4].shown && !plain[5].shown && !plain[6].shown,
              "stats circles: only the states with sessions show (Error and Done have none), and no closed circle without closed sessions");
        CHECK(plain[0].count == 4 && plain[1].count == 1 && plain[2].count == 5 && plain[4].count == 2 && plain[3].count == 0, "stats circles: each carries its state's count");
        bool untouched = true;
        for (const auto& circle : plain)
        {
            untouched = untouched && circle.pick == SidePanelStatsPick::None && !circle.dimmed;
        }
        CHECK(untouched, "stats circles: with no filter nothing is ringed or dimmed");
        CHECK(!plain[0].closed && plain[0].state == SessionState::Running && plain[0].bit == runningBit && std::wstring{ plain[0].token } == L"running" &&
                  std::wstring{ plain[2].label } == L"Needs approval" && std::wstring{ plain[2].token } == L"approval",
              "stats circles: a state circle carries its state, its By State bit, its token and its words");
        CHECK(plain[6].closed && plain[6].bit == kSidePanelClosedStateBit && std::wstring{ plain[6].token } == L"closed" && std::wstring{ plain[6].label } == L"Closed",
              "stats circles: the place after the states is the closed circle, and its clicks are By State's Closed tabs row's (its bit)");
        bool oneClosed = true;
        for (size_t i = 0; i < kSidePanelStatsStateCount; ++i)
        {
            oneClosed = oneClosed && !plain[i].closed && plain[i].bit != kSidePanelClosedStateBit;
        }
        CHECK(oneClosed, "stats circles: ...and no other circle is");

        SidePanelStatsCounts withClosed = counts;
        withClosed.closed = 1107; // the user's 1119 = 12 open + 1107 closed
        const auto sess = SidePanelStatsCircles(withClosed, SidePanelFilters{});
        CHECK(sess[6].shown && sess[6].count == 1107 && sess[6].pick == SidePanelStatsPick::None && !sess[6].dimmed, "stats circles: closed sessions listed show the closed circle with their count");

        SidePanelFilters picked;
        (void)SidePanelToggleState(picked, runningBit);
        (void)SidePanelToggleState(picked, errorBit); // a state with no session
        const auto applied = SidePanelStatsCircles(withClosed, picked);
        CHECK(applied[0].pick == SidePanelStatsPick::Applied && !applied[0].dimmed, "stats circles: a picked state that applies - a bright ring, never dimmed");
        CHECK(applied[3].shown && applied[3].count == 0 && applied[3].pick == SidePanelStatsPick::Applied,
              "stats circles: a picked state with NO session keeps its circle at 0 (dropping the pick needs no funnel)");
        CHECK(applied[1].dimmed && applied[2].dimmed && applied[4].dimmed && applied[1].pick == SidePanelStatsPick::None && applied[2].count == 5,
              "stats circles: the unpicked states dim while the state filter applies, and keep their counts (a click adds them)");
        CHECK(!applied[5].shown, "stats circles: an unpicked state with no session still takes no room");
        CHECK(applied[6].shown && applied[6].dimmed && applied[6].pick == SidePanelStatsPick::None && applied[6].count == 1107,
              "stats circles: the closed circle dims with the others while the state filter hides its sessions, and keeps its count");

        // CLOSED picked: a circle like the others - ringed, the open states dimmed, never dimmed itself.
        SidePanelFilters closedPick;
        (void)SidePanelToggleState(closedPick, kSidePanelClosedStateBit);
        const auto only = SidePanelStatsCircles(withClosed, closedPick);
        CHECK(only[6].pick == SidePanelStatsPick::Applied && !only[6].dimmed && only[6].shown && only[0].dimmed && only[1].dimmed && only[4].dimmed,
              "stats circles: Closed picked - its ring is bright and every open state's circle dims");
        const auto toggleOff = SidePanelStatsCircles(counts, closedPick); // the header's Closed off: the list holds none
        CHECK(toggleOff[6].shown && toggleOff[6].count == 0 && toggleOff[6].pick == SidePanelStatsPick::Applied,
              "stats circles: Closed picked while the header's Closed is off - the circle stays at 0, so the pick can be dropped from the row");
        SidePanelFilters closedHeld = closedPick;
        closedHeld.paused = true;
        CHECK(SidePanelStatsCircles(withClosed, closedHeld)[6].pick == SidePanelStatsPick::Off && !SidePanelStatsCircles(withClosed, closedHeld)[0].dimmed,
              "stats circles: Closed picked in a paused row - held, nothing dims");
        SidePanelFilters closedOut;
        (void)SidePanelToggleNotState(closedOut, kSidePanelClosedStateBit);
        const auto without = SidePanelStatsCircles(withClosed, closedOut);
        CHECK(without[6].pick == SidePanelStatsPick::NotApplied && !without[6].dimmed && without[6].count == 1107 && without[0].pick == SidePanelStatsPick::None && !without[0].dimmed,
              "stats circles: Closed left out - the NOT ring on its circle alone, its count kept");
        CHECK(SidePanelStatsCircles(counts, closedOut)[6].shown, "stats circles: ...and it stays at 0 with the header's Closed off, so the NOT can be dropped from the row");

        SidePanelFilters paused = picked;
        paused.paused = true;
        const auto held = SidePanelStatsCircles(counts, paused);
        CHECK(held[0].pick == SidePanelStatsPick::Off && held[3].pick == SidePanelStatsPick::Off && held[3].shown,
              "stats circles: a paused row - the picks are held (a faint ring), a picked empty state still shows");
        CHECK(!held[0].dimmed && !held[1].dimmed && !held[2].dimmed && !held[4].dimmed, "stats circles: a paused row lists every state - nothing dims");
        SidePanelFilters chipOff = picked;
        chipOff.offFacets = SidePanelFacetBit(SidePanelFacet::State);
        const auto off = SidePanelStatsCircles(counts, chipOff);
        CHECK(off[0].pick == SidePanelStatsPick::Off && !off[1].dimmed, "stats circles: the state chip switched off - held, nothing dims");
        SidePanelFilters otherOff = picked;
        otherOff.draft = true;
        otherOff.offFacets = SidePanelFacetBit(SidePanelFacet::Draft);
        const auto other = SidePanelStatsCircles(counts, otherOff);
        CHECK(other[0].pick == SidePanelStatsPick::Applied && other[1].dimmed, "stats circles: another chip switched off leaves the state filter applying");
    }

    // --- the count's words and tooltip ---
    {
        CHECK(SidePanelStatsCountWords(1119, 1119, true) == L"1119 of 1119", "stats count: 'N of M' while a filter is picked - the user's '1119 of 1119', no separator");
        CHECK(SidePanelStatsCountWords(7, 12, true) == L"7 of 12", "stats count: a narrowed list");
        CHECK(SidePanelStatsCountWords(12, 12, false) == L"12 sessions" && SidePanelStatsCountWords(1, 1, false) == L"1 session" &&
                  SidePanelStatsCountWords(0, 0, false) == L"0 sessions",
              "stats count: 'N sessions' with nothing picked or typed (one session singular)");
        CHECK(SidePanelStatsSessions(1) == L"1 session" && SidePanelStatsSessions(2) == L"2 sessions", "stats count: the noun's number");
        CHECK(SidePanelStatsCountTip(true, L" in this window") == L"Cards listed of the sessions in this window (Card scope in the \x22EF menu).",
              "stats count tip: filtered names the cards listed and the scope");
        CHECK(SidePanelStatsCountTip(false, L" across all windows, closed ones included") ==
                  L"All the sessions across all windows, closed ones included (Card scope in the \x22EF menu).",
              "stats count tip: unfiltered, the scope's words (closed ones included) end the phrase");
        CHECK(SidePanelStatsCountTip(true, L" closed on this computer", false) == L"Cards listed of the sessions closed on this computer." &&
                  SidePanelStatsCountTip(false, L" closed on this computer", false) == L"All the sessions closed on this computer.",
              "stats count tip: with only closed sessions listed, no word of the card scope - it does not decide them");
    }

    // --- every circle's tooltip, name and status: what a click does NOW ---
    {
        SidePanelStatsCounts counts;
        counts.states[0] = 4;
        counts.states[1] = 1;
        counts.closed = 1;
        const auto none = SidePanelStatsCircles(counts, SidePanelFilters{});
        CHECK(SidePanelStatsCircleTip(none[0], SidePanelFilters{}) ==
                  L"Running \x00B7 4 sessions. Click to list only the Running sessions; click more circles to add their states. Right-click to leave Running out of the list.",
              "stats tip: no state picked - a click lists only that state, a right-click leaves it out");
        SidePanelFilters pausedFolder;
        (void)SidePanelAddFolderFilter(pausedFolder, L"K:\\src", true);
        pausedFolder.paused = true;
        const auto pausedNone = SidePanelStatsCircles(counts, pausedFolder);
        CHECK(SidePanelStatsCircleTip(pausedNone[0], pausedFolder) ==
                  L"Running \x00B7 4 sessions. Click to list only the Running sessions; click more circles to add their states. The paused filters apply again with it. Right-click to leave Running out of the list.",
              "stats tip: in a paused row the click resumes it (a pick resumes), and the tip says so");

        SidePanelFilters picked;
        (void)SidePanelToggleState(picked, runningBit);
        const auto applied = SidePanelStatsCircles(counts, picked);
        CHECK(SidePanelStatsCircleTip(applied[0], picked) == L"Running \x00B7 4 sessions, listed by the state filter. Click to drop Running from it. Right-click to leave Running out of the list.",
              "stats tip: a picked state that applies - a click drops it");
        CHECK(SidePanelStatsCircleTip(applied[1], picked) ==
                  L"Waiting for you \x00B7 1 session, not listed now: the state filter lists other states. Click to add Waiting for you to it. Right-click to leave Waiting for you out of the list.",
              "stats tip: a dimmed state - a click adds it (one session singular)");

        SidePanelFilters paused = picked;
        paused.paused = true;
        const auto held = SidePanelStatsCircles(counts, paused);
        CHECK(SidePanelStatsCircleTip(held[0], paused) == L"Running \x00B7 4 sessions. Running is in the state filter, which is paused. Click to drop it from the filter. Right-click to leave Running out of the list.",
              "stats tip: a picked state in a paused row - a click drops it (a removal never resumes)");
        CHECK(SidePanelStatsCircleTip(held[1], paused) ==
                  L"Waiting for you \x00B7 1 session. Click to add Waiting for you to the state filter: the paused filters apply again with it. Right-click to leave Waiting for you out of the list.",
              "stats tip: an unpicked state beside held picks in a paused row - a click ADDS to them (never 'only this one') and resumes the row");
        SidePanelFilters chipOff = picked;
        chipOff.offFacets = SidePanelFacetBit(SidePanelFacet::State);
        const auto off = SidePanelStatsCircles(counts, chipOff);
        CHECK(SidePanelStatsCircleTip(off[0], chipOff) ==
                  L"Running \x00B7 4 sessions. Running is in the state filter, whose chip is switched off. Click to drop it from the filter. Right-click to leave Running out of the list.",
              "stats tip: a picked state whose chip is off says so");
        CHECK(SidePanelStatsCircleTip(off[1], chipOff) ==
                  L"Waiting for you \x00B7 1 session. Click to add Waiting for you to the state filter, which then applies again. Right-click to leave Waiting for you out of the list.",
              "stats tip: an unpicked state beside held picks whose chip is off - a click adds it and switches the state filter on");

        // The closed circle: a state's words, plus what it counts and where the list's closed sessions come from.
        const std::wstring note = L" The list holds closed sessions only while Closed in the header is on.";
        CHECK(SidePanelStatsCircleTip(none[6], SidePanelFilters{}) ==
                  L"Closed \x00B7 1 session open in no tab. Click to list only the Closed sessions; click more circles to add their states. Right-click to leave Closed out of the list." + note,
              "stats tip: the closed circle says what it counts, offers both clicks, and names the header's Closed toggle (one session singular)");
        SidePanelStatsCounts many;
        many.closed = 1107;
        CHECK(SidePanelStatsCircleTip(SidePanelStatsCircles(many, picked)[6], picked) ==
                  L"Closed \x00B7 1107 sessions open in no tab, not listed now: the state filter lists other states. Click to add Closed to it. Right-click to leave Closed out of the list." + note,
              "stats tip: the closed circle dimmed by a state pick - a click adds it");
        SidePanelFilters closedPick;
        (void)SidePanelToggleState(closedPick, kSidePanelClosedStateBit);
        CHECK(SidePanelStatsCircleTip(SidePanelStatsCircles(many, closedPick)[6], closedPick) ==
                  L"Closed \x00B7 1107 sessions open in no tab, listed by the state filter. Click to drop Closed from it. Right-click to leave Closed out of the list." + note,
              "stats tip: the closed circle picked - a click drops it");
        SidePanelFilters closedOut;
        (void)SidePanelToggleNotState(closedOut, kSidePanelClosedStateBit);
        CHECK(SidePanelStatsCircleTip(SidePanelStatsCircles(many, closedOut)[6], closedOut) ==
                  L"Closed \x00B7 1107 sessions open in no tab, left out of the list (not Closed). Right-click to bring them back; click to list only the Closed sessions instead." + note,
              "stats tip: the closed circle left out - the right-click brings them back");
        auto closedOutPaused = closedOut;
        closedOutPaused.paused = true;
        CHECK(SidePanelStatsCircleTip(SidePanelStatsCircles(many, closedOutPaused)[6], closedOutPaused) ==
                  L"Closed \x00B7 1107 sessions open in no tab. Closed is left out by a filter that is paused. Right-click to drop that; click to list the Closed sessions instead." + note,
              "stats tip: the closed circle left out in a paused row says so");
        bool noteOnlyThere = true;
        for (size_t i = 0; i < kSidePanelStatsStateCount; ++i)
        {
            noteOnlyThere = noteOnlyThere && SidePanelStatsCircleTip(none[i], SidePanelFilters{}).find(L"Closed") == std::wstring::npos;
        }
        CHECK(noteOnlyThere, "stats tip: a state's circle says nothing of closed sessions");

        CHECK(SidePanelStatsCircleName(none[0]) == L"Running, 4 sessions" && SidePanelStatsCircleName(none[1]) == L"Waiting for you, 1 session" &&
                  SidePanelStatsCircleName(none[6]) == L"Closed, 1 session",
              "stats name: the state's words and the count (the closed circle's too)");
        CHECK(SidePanelStatsCircleStatus(SidePanelStatsCircles(many, closedPick)[6]) == L"checked" && SidePanelStatsCircleStatus(SidePanelStatsCircles(many, closedOut)[6]) == L"left out" &&
                  SidePanelStatsCircleStatus(SidePanelStatsCircles(many, picked)[6]) == L"not listed",
              "stats status: the closed circle's ring and dimming in the states' words");
        CHECK(SidePanelStatsCircleStatus(applied[0]) == L"checked" && SidePanelStatsCircleStatus(held[0]) == L"checked; paused" &&
                  SidePanelStatsCircleStatus(applied[1]) == L"not listed" && SidePanelStatsCircleStatus(none[0]).empty() && SidePanelStatsCircleStatus(none[6]).empty(),
              "stats status: checked / checked; paused / not listed / nothing - the ring and the dimming in words");
    }

    // --- NOT (SIDE_PANEL.md section 2l "NOT: leave out"; the user's pick "+ menu + stats circles"): a right-click leaves a state
    //     out; its circle wears the NOT ring and keeps its count, never dimmed ---
    {
        SidePanelStatsCounts counts;
        counts.states[0] = 4; // Running
        counts.states[4] = 2; // Idle
        const uint32_t idleBit = kSidePanelStateChoices[4].bit;
        const uint32_t doneBit = kSidePanelStateChoices[5].bit;
        SidePanelFilters notIdle;
        notIdle.notStates = idleBit | doneBit;
        const auto c = SidePanelStatsCircles(counts, notIdle);
        CHECK(c[4].pick == SidePanelStatsPick::NotApplied && !c[4].dimmed && c[4].shown && c[4].count == 2 && SidePanelStatsPickIsNot(c[4].pick),
              "stats NOT: a left-out state's circle - the bright NOT ring, its count kept, never dimmed");
        CHECK(c[5].shown && c[5].count == 0 && c[5].pick == SidePanelStatsPick::NotApplied,
              "stats NOT: a left-out state with no session keeps its circle (the NOT can be dropped from the row)");
        CHECK(c[0].pick == SidePanelStatsPick::None && !c[0].dimmed, "stats NOT: the other states are neither ringed nor dimmed by a NOT");
        auto paused = notIdle;
        paused.paused = true;
        auto chipOff = notIdle;
        chipOff.offFacets = SidePanelFacetBit(SidePanelFacet::NotState);
        CHECK(SidePanelStatsCircles(counts, paused)[4].pick == SidePanelStatsPick::NotOff && SidePanelStatsCircles(counts, chipOff)[4].pick == SidePanelStatsPick::NotOff,
              "stats NOT: a paused row, or the 'not' chip switched off - the faint NOT ring");
        SidePanelFilters mixed;
        mixed.states = kSidePanelStateChoices[0].bit;
        mixed.notStates = idleBit;
        const auto m = SidePanelStatsCircles(counts, mixed);
        CHECK(m[0].pick == SidePanelStatsPick::Applied && m[4].pick == SidePanelStatsPick::NotApplied && !m[4].dimmed && m[1].dimmed,
              "stats NOT: with a state picked too, the left-out one keeps its NOT ring undimmed while the other unpicked ones dim");
        CHECK(SidePanelStatsCircleTip(c[4], notIdle) == L"Idle \x00B7 2 sessions, left out of the list (not Idle). Right-click to bring them back; click to list only the Idle sessions instead.",
              "stats NOT tip: a left-out state - the right-click brings it back, the click picks it instead");
        CHECK(SidePanelStatsCircleTip(SidePanelStatsCircles(counts, paused)[4], paused) ==
                  L"Idle \x00B7 2 sessions. Idle is left out by a filter that is paused. Right-click to drop that; click to list the Idle sessions instead.",
              "stats NOT tip: a left-out state in a paused row says so");
        CHECK(SidePanelStatsCircleTip(SidePanelStatsCircles(counts, chipOff)[4], chipOff) ==
                  L"Idle \x00B7 2 sessions. Idle is left out by the \x201Cnot\x201D chip, which is switched off. Right-click to drop that; click to list the Idle sessions instead.",
              "stats NOT tip: a left-out state whose chip is off says so");
        CHECK(SidePanelStatsCircleStatus(c[4]) == L"left out" && SidePanelStatsCircleStatus(SidePanelStatsCircles(counts, paused)[4]) == L"left out; paused",
              "stats NOT status: left out / left out; paused");
        CHECK(!SidePanelStatsPickIsNot(SidePanelStatsPick::Applied) && !SidePanelStatsPickIsNot(SidePanelStatsPick::None) && SidePanelStatsPickIsNot(SidePanelStatsPick::NotOff),
              "stats NOT: only the two NOT picks are NOT");
    }

    // --- THE QUEUE's circle (SIDE_PANEL.md section 2l "By Queue"; the user's pick of 2026-12-25, "Counts line + right-click
    //     menus"): the funnel's Queued row on the line, answering to By Queue's numbers alone ---
    {
        constexpr size_t at = kSidePanelStatsQueuedIndex;
        constexpr uint32_t two = 1u << 2;
        SidePanelStatsCounts counts;
        counts.states[0] = 4;
        counts.queued = 3;
        const auto circleOf = [&](const SidePanelFilters& f) { return SidePanelStatsCircles(counts, f)[at]; };
        const auto tipOf = [&](const SidePanelFilters& f) { return SidePanelStatsCircleTip(circleOf(f), f); };
        const std::wstring head = L"Queued \x00B7 3 sessions with a prompt waiting in the Prompt Queue";
        const std::wstring rightClick = L" Right-click to leave the queued sessions out of the list.";

        const SidePanelFilters none{};
        const auto plain = circleOf(none);
        CHECK(plain.queued && !plain.closed && plain.shown && plain.count == 3 && plain.bit == kSidePanelSomeQueuedBits && std::wstring{ plain.token } == L"queued" && plain.pick == SidePanelStatsPick::None && !plain.dimmed,
              "stats queue: the last circle counts the queued sessions, and its clicks are the Queued row's three numbers");
        bool onlyOne = true;
        const auto everyone = SidePanelStatsCircles(counts, none);
        for (size_t i = 0; i < at; ++i)
        {
            onlyOne = onlyOne && !everyone[i].queued;
        }
        CHECK(onlyOne && !SidePanelStatsCircles(SidePanelStatsCounts{}, none)[at].shown, "stats queue: no other circle is the queue's, and it takes no room while nothing waits");

        SidePanelFilters queued;
        queued.queued = kSidePanelSomeQueuedBits;
        const auto applied = SidePanelStatsCircles(counts, queued);
        CHECK(applied[at].pick == SidePanelStatsPick::Applied && !applied[at].dimmed && applied[0].pick == SidePanelStatsPick::None && !applied[0].dimmed,
              "stats queue: Queued picked rings it, and neither rings nor dims a state's circle");
        SidePanelFilters running;
        running.states = runningBit;
        CHECK(circleOf(running).pick == SidePanelStatsPick::None && !circleOf(running).dimmed, "stats queue: a state picked leaves it alone");
        SidePanelFilters someOfIt;
        someOfIt.queued = two;
        CHECK(circleOf(someOfIt).pick == SidePanelStatsPick::None && !circleOf(someOfIt).dimmed && circleOf(someOfIt).shown, "stats queue: one of its numbers alone neither rings nor dims it");
        SidePanelFilters nothingQueued;
        nothingQueued.queued = kSidePanelQueuedZeroBit;
        CHECK(circleOf(nothingQueued).dimmed && circleOf(nothingQueued).pick == SidePanelStatsPick::None, "stats queue: '0' alone hides its sessions, so it dims and keeps its count");
        SidePanelFilters without;
        without.notQueued = kSidePanelSomeQueuedBits;
        CHECK(circleOf(without).pick == SidePanelStatsPick::NotApplied && !circleOf(without).dimmed, "stats queue: Queued left out wears the NOT ring");
        auto queuedPaused = queued;
        queuedPaused.paused = true;
        auto withoutOff = without;
        withoutOff.offFacets = SidePanelFacetBit(SidePanelFacet::NotQueued);
        CHECK(circleOf(queuedPaused).pick == SidePanelStatsPick::Off && circleOf(withoutOff).pick == SidePanelStatsPick::NotOff, "stats queue: a paused row or a switched-off chip leaves the ring faint");
        CHECK(SidePanelStatsCircles(SidePanelStatsCounts{}, queued)[at].shown && SidePanelStatsCircles(SidePanelStatsCounts{}, without)[at].shown,
              "stats queue: picked or left out, it stays at 0, so the pick can be dropped from the line");

        CHECK(tipOf(none) == head + L". Click to list only the queued sessions." + rightClick, "stats queue tip: a click lists the queued sessions, a right-click leaves them out");
        CHECK(tipOf(queued) == head + L", listed by the queue filter. Click to drop Queued from it." + rightClick, "stats queue tip: picked");
        CHECK(tipOf(queuedPaused) == head + L". Queued is in the queue filter, which is paused. Click to drop it from the filter." + rightClick, "stats queue tip: picked in a paused row");
        auto queuedOff = queued;
        queuedOff.offFacets = SidePanelFacetBit(SidePanelFacet::Queued);
        CHECK(tipOf(queuedOff) == head + L". Queued is in the queue filter, whose chip is switched off. Click to drop it from the filter." + rightClick, "stats queue tip: picked, its chip switched off");
        CHECK(tipOf(nothingQueued) == head + L", not listed now: the queue filter lists the sessions with nothing queued. Click to add Queued to it." + rightClick, "stats queue tip: dimmed by '0'");
        CHECK(tipOf(someOfIt) == head + L". The queue filter holds 2 queued: click to add every queued session to it." + rightClick, "stats queue tip: some of its numbers picked - the click picks the rest");
        CHECK(tipOf(without) == head + L", left out of the list (not queued). Right-click to bring them back; click to list only the queued sessions instead.", "stats queue tip: left out");
        CHECK(tipOf(withoutOff) == head + L". They are left out by the \x201Cnot\x201D chip, which is switched off. Right-click to drop that; click to list the queued sessions instead.",
              "stats queue tip: left out, the chip switched off");
        SidePanelFilters pausedOther;
        pausedOther.draft = true;
        pausedOther.paused = true;
        CHECK(tipOf(pausedOther) == head + L". Click to list only the queued sessions. The paused filters apply again with it." + rightClick, "stats queue tip: in a paused row the click resumes it, and says so");
        CHECK(SidePanelStatsCircleName(plain) == L"Queued, 3 sessions" && SidePanelStatsCircleStatus(applied[at]) == L"checked" && SidePanelStatsCircleStatus(circleOf(without)) == L"left out" &&
                  SidePanelStatsCircleStatus(circleOf(nothingQueued)) == L"not listed",
              "stats queue: its name and status, in the other circles' words");

        // The count as the list update gathers it (TerminalPage::_SidePanelRebuildCards): the queued sessions that every filter but the
        // numbers keeps - so with a state picked it says how many of THAT state a click would list.
        struct Row
        {
            SessionState state;
            uint32_t waiting;
        };
        const Row rows[] = { { SessionState::Running, 0 }, { SessionState::Running, 2 }, { SessionState::Idle, 1 }, { SessionState::Idle, 0 } };
        const auto gather = [&](const SidePanelFilters& f, size_t& listed) {
            const SidePanelFilterMatcher m{ f, 1'766'600'000'000 };
            size_t n = 0;
            listed = 0;
            for (const auto& row : rows)
            {
                auto facts = FilterFacts(L"K:\\a", L"", row.state);
                facts.queue.waiting = row.waiting;
                const uint32_t passed = m.Passed(facts, true);
                n += row.waiting != 0 && SidePanelPassesAllButMask(passed, SidePanelFacetPairBits(SidePanelFacet::Queued)) ? 1 : 0;
                listed += passed == kSidePanelAllFacets ? 1 : 0;
            }
            return n;
        };
        size_t listed = 0;
        CHECK(gather(none, listed) == 2 && listed == 4 && gather(queued, listed) == 2 && listed == 2, "stats queue count: with Queued picked it counts exactly the cards listed");
        CHECK(gather(running, listed) == 1 && listed == 2 && gather(nothingQueued, listed) == 2 && listed == 2 && gather(without, listed) == 2 && listed == 2,
              "stats queue count: another filter narrows it; By Queue's own numbers never do, so it says what a click would bring");
    }
}

// SidePanelQueue.h and QueueGlance.h (SIDE_PANEL.md section 2l "By Queue"): see the file header for what is pinned.
namespace
{
    // One prompt of a queue, for TestSidePanelQueue.
    //   status  - where it stands.
    //   sentAt  - when it went out (0 = never).
    //   origin  - queued (Autorun) or typed into the terminal (Typed).
    //   text    - its words.
    //   returns - the prompt.
    QueuedPrompt GlancePrompt(PromptStatus status, int64_t sentAt = 0, PromptOrigin origin = PromptOrigin::Autorun, const std::wstring& text = L"do it")
    {
        QueuedPrompt p;
        p.id = L"p";
        p.text = text;
        p.status = status;
        p.origin = origin;
        p.sentAtUnixMs = sentAt;
        return p;
    }

    // An open session at rest, its claude started, its runner on Auto: nothing holds its queue. Every case below starts from it.
    //   queue   - its Prompt Queue.
    //   returns - the session.
    SessionInfo GlanceSession(std::vector<QueuedPrompt> queue)
    {
        SessionInfo s = MakeSession(L"glance", SessionState::WaitingForInput);
        s.live = true;
        s.started = true;
        s.autorunner.mode = AutorunnerMode::Full;
        s.queue = std::move(queue);
        return s;
    }

    // One session's filter facts with a queue: what By Queue's two facets read.
    //   waiting - how many prompts wait.
    //   states  - the statuses it is in (kSidePanelQueue...Bit).
    //   state   - its session state.
    //   returns - the facts.
    SidePanelFilterFacts QueueFacts(uint32_t waiting, uint32_t states, SessionState state = SessionState::Idle)
    {
        SidePanelFilterFacts f = FilterFacts(L"K:\\a", L"", state);
        f.queue.waiting = waiting;
        f.queue.states = states;
        return f;
    }
}

void TestSidePanelQueue()
{
    std::wprintf(L"Side panel queue filters (SidePanelQueue.h + QueueGlance.h, SIDE_PANEL.md section 2l \"By Queue\"):\n");
    constexpr int64_t kNow = 1'766'600'000'000; // a fixed clock (2025-12-24)
    constexpr uint32_t zero = kSidePanelQueuedZeroBit;
    constexpr uint32_t one = 1u << 1;
    constexpr uint32_t two = 1u << 2;
    constexpr uint32_t many = 1u << 3;
    constexpr uint32_t some = kSidePanelSomeQueuedBits;
    constexpr uint32_t hold = kSidePanelQueueHoldBit;
    constexpr uint32_t way = kSidePanelQueueWayBit;
    constexpr uint32_t failedBit = kSidePanelQueueFailedBit;
    constexpr uint32_t sentBit = kSidePanelQueueSentBit;
    constexpr uint32_t pausedBit = kSidePanelQueuePausedBit;
    const auto waits = GlancePrompt(PromptStatus::Pending);

    // --- HOW MANY wait: the numbers, their bits and words ---
    {
        uint32_t all = 0;
        bool table = true;
        for (size_t i = 0; i < std::size(kSidePanelQueuedChoices); ++i)
        {
            const auto& choice = kSidePanelQueuedChoices[i];
            table = table && choice.bit != 0 && (all & choice.bit) == 0 && choice.from == i; // a bit each, and the numbers in order
            all |= choice.bit;
        }
        CHECK(table && std::size(kSidePanelQueuedChoices) == 4 && all == kSidePanelAllQueuedBits && some == (one | two | many) && all == (zero | some),
              "queue numbers: 0, 1, 2 and 3 or more, a bit each; Queued is every one but 0");
        // The words stored in saved window records and used in every id: a change here is a change of a stored format.
        CHECK(std::wstring{ kSidePanelQueuedChoices[0].token } == L"0" && std::wstring{ kSidePanelQueuedChoices[1].token } == L"1" &&
                  std::wstring{ kSidePanelQueuedChoices[2].token } == L"2" && std::wstring{ kSidePanelQueuedChoices[3].token } == L"3+" &&
                  std::wstring{ kSidePanelQueuedChoices[3].label } == L"3 or more" && std::wstring{ kSidePanelQueuedToken } == L"queued" && std::wstring{ kSidePanelQueuedLabel } == L"Queued",
              "queue numbers: their stored words and their rows' words");
        CHECK(SidePanelQueuedBit(0) == zero && SidePanelQueuedBit(1) == one && SidePanelQueuedBit(2) == two && SidePanelQueuedBit(3) == many && SidePanelQueuedBit(199) == many,
              "queue numbers: every queue is in exactly one, a long one in '3 or more'");
        CHECK(SidePanelQueuedRowPickOf(0) == SidePanelQueuedRowPick::None && SidePanelQueuedRowPickOf(zero) == SidePanelQueuedRowPick::None &&
                  SidePanelQueuedRowPickOf(one) == SidePanelQueuedRowPick::Some && SidePanelQueuedRowPickOf(zero | one | many) == SidePanelQueuedRowPick::Some &&
                  SidePanelQueuedRowPickOf(some) == SidePanelQueuedRowPick::All && SidePanelQueuedRowPickOf(all) == SidePanelQueuedRowPick::All,
              "queue numbers: the Queued row is checked with all of its three, half-checked with some, and never asks about 0");
        CHECK(SidePanelQueuedPickCount(0) == 0 && SidePanelQueuedPickCount(one) == 1 && SidePanelQueuedPickCount(zero | two) == 2 && SidePanelQueuedPickCount(some) == 1 &&
                  SidePanelQueuedPickCount(all) == 2,
              "queue numbers: Queued picked whole counts as one pick in the section's '1 on', as it was one click");
        CHECK(SidePanelQueuedWords(0).empty() && SidePanelQueuedWords(1u << 9).empty() && SidePanelQueuedWords(some) == L"queued" && SidePanelQueuedWords(zero) == L"0 queued" &&
                  SidePanelQueuedWords(one) == L"1 queued" && SidePanelQueuedWords(one | two) == L"1 or 2 queued" && SidePanelQueuedWords(many) == L"3 or more queued" &&
                  SidePanelQueuedWords(all) == L"any number queued",
              "queue words: a chip names its numbers, and the whole of Queued as 'queued'");
        CHECK(SidePanelQueuedWords(two | many) == L"2 or more queued" && SidePanelQueuedWords(zero | two | many) == L"0 or 2 or more queued" &&
                  SidePanelQueuedWords(zero | one | two) == L"0, 1 or 2 queued" && SidePanelQueuedWords(one | many) == L"1 or 3 or more queued",
              "queue words: a run that reaches the open end reads as one ('2 or more', never '2 or 3 or more')");
        CHECK(SidePanelQueuedMeaning(zero) == L"no prompt" && SidePanelQueuedMeaning(some) == L"at least one prompt" && SidePanelQueuedMeaning(one) == L"1 prompt" &&
                  SidePanelQueuedMeaning(one | two) == L"1 or 2 prompts" && SidePanelQueuedMeaning(all) == L"any number of prompts" && SidePanelQueuedMeaning(0).empty(),
              "queue words: what a set of numbers means, in a tooltip's sentence");
    }

    // --- HOW IT GOES: the statuses, their bits and words ---
    {
        uint32_t all = 0;
        bool table = true;
        std::wstring tokens;
        for (const auto& choice : kSidePanelQueueStateChoices)
        {
            table = table && choice.bit != 0 && (all & choice.bit) == 0 && SidePanelQueueStateChoiceOf(choice.bit) == &choice && choice.means[0] != L'\0' && choice.leaveOut[0] == L'N';
            all |= choice.bit;
            tokens += std::wstring{ choice.token } + L" ";
        }
        CHECK(table && std::size(kSidePanelQueueStateChoices) == 5 && all == kSidePanelAllQueueStateBits, "queue statuses: five, a bit each, each with its meaning and its Leave out words");
        CHECK(tokens == L"hold way failed sent paused ", "queue statuses: their stored words, in the panel's order");
        CHECK(SidePanelQueueStateChoiceOf(0) == nullptr && SidePanelQueueStateChoiceOf(hold | way) == nullptr && SidePanelQueueStateChoiceOf(1u << 9) == nullptr,
              "queue statuses: a value no entry owns has no entry");
        CHECK(SidePanelQueueStateWords(0).empty() && SidePanelQueueStateWords(1u << 9).empty() && SidePanelQueueStateWords(failedBit | hold) == L"on hold or failed prompt" &&
                  SidePanelQueueStateWords(pausedBit) == L"runner paused",
              "queue statuses: a set's words, in the panel's order whatever order they were picked in");
        CHECK(SidePanelQueueStateMeaning(failedBit) == L"whose last prompt did not arrive, with nothing sent since" &&
                  SidePanelQueueStateMeaning(failedBit | sentBit).find(L"nothing sent since; or whose") != std::wstring::npos,
              "queue statuses: a set's meaning parts its members by '; or ' (they hold commas of their own)");
        // The one status a card's Filter menu offers: what the user has to act on first.
        const auto menu = [](uint32_t states) {
            const auto* const choice = SidePanelQueueMenuState(states);
            return choice ? choice->bit : 0u;
        };
        CHECK(menu(0) == 0 && menu(kSidePanelAllQueueStateBits) == failedBit && menu(hold | pausedBit) == hold && menu(way) == way && menu(pausedBit | sentBit) == pausedBit && menu(sentBit) == sentBit,
              "queue statuses: a menu offers the most telling one - a failure, then what the waiting prompts do, then the runner's switch, then all sent");
    }

    // --- a queue at a glance: what waits, what goes next, how the last one fared ---
    {
        CHECK(QueueGlanceOf({}) == QueueGlance{} && LastMessageSent({}, /*queuedOnly*/ false) == nullptr, "queue glance: an empty queue says nothing");
        const auto mixed = QueueGlanceOf({ GlancePrompt(PromptStatus::Sent, 10), waits, GlancePrompt(PromptStatus::Held), GlancePrompt(PromptStatus::Skipped), waits });
        CHECK(mixed.waiting == 3, "queue glance: Pending and legacy Held prompts wait; a sent and a skipped one do not");

        // The FIRST waiting prompt speaks for what goes next.
        auto phone = waits;
        phone.remoteSource = L"telegram:1:2";
        phone.guardPattern = std::wstring{ kAnswersQuestionOk };
        auto leftOver = phone;
        leftOver.remoteLeftOver = true;
        auto manual = waits;
        manual.gate = PromptGate::Manual;
        auto voice = phone;
        voice.text.clear();
        voice.remoteTranscribing = true;
        const auto phoneNext = QueueGlanceOf({ phone, manual });
        CHECK(phoneNext.nextFromPhone && phoneNext.nextAnswersQuestion && !phoneNext.nextSendNowOnly && !phoneNext.nextTranscribing, "queue glance: a phone prompt goes next, with its pass and its answer");
        const auto manualNext = QueueGlanceOf({ GlancePrompt(PromptStatus::Sent, 10), manual, phone });
        CHECK(manualNext.nextSendNowOnly && !manualNext.nextFromPhone && !manualNext.nextAnswersQuestion, "queue glance: what stands behind the next prompt does not speak for it");
        const auto leftOverNext = QueueGlanceOf({ leftOver });
        CHECK(!leftOverNext.nextFromPhone && !leftOverNext.nextAnswersQuestion, "queue glance: a left-over phone prompt lost its pass, and answers nothing by itself");
        CHECK(QueueGlanceOf({ voice }).nextTranscribing, "queue glance: a voice note that is still being written out");

        // How the last one fared: by the time it went, not by its place.
        const auto failed = GlancePrompt(PromptStatus::Failed, 100);
        const auto sentBefore = GlancePrompt(PromptStatus::Sent, 50);
        const auto sentAfter = GlancePrompt(PromptStatus::Sent, 200);
        const auto typedAfter = GlancePrompt(PromptStatus::Sent, 200, PromptOrigin::Typed);
        const auto afterFailure = QueueGlanceOf({ sentBefore, failed, waits, waits });
        CHECK(afterFailure.lastFailed && !afterFailure.lastSent && afterFailure.waiting == 2, "queue glance: a failure with others waiting behind it says both");
        const auto recovered = QueueGlanceOf({ failed, sentAfter });
        CHECK(!recovered.lastFailed && recovered.lastSent, "queue glance: a prompt sent after it clears the failure");
        const auto answered = QueueGlanceOf({ failed, typedAfter });
        CHECK(!answered.lastFailed && !answered.lastSent, "queue glance: so does a message typed into the terminal - but the last QUEUED prompt still failed, so nothing reads 'all sent'");
        CHECK(!QueueGlanceOf({ sentAfter, failed }).lastFailed, "queue glance: the last to go is the last by time (Send now can send the third prompt first)");
        CHECK(QueueGlanceOf({ GlancePrompt(PromptStatus::Sent, 100), failed }).lastFailed && !QueueGlanceOf({ failed, GlancePrompt(PromptStatus::Sent, 100) }).lastFailed,
              "queue glance: two of one stamp go by their place");
        CHECK(!QueueGlanceOf({ typedAfter }).lastSent, "queue glance: a session nobody queued for never reads 'all sent'");
        const std::vector<QueuedPrompt> both{ failed, typedAfter };
        CHECK(LastMessageSent(both, /*queuedOnly*/ true) == &both[0] && LastMessageSent(both, /*queuedOnly*/ false) == &both[1], "queue glance: the last message, and the last queued one");

        // A record with its queue, and a copy that carries the glance instead.
        const auto full = GlanceSession({ waits, waits });
        auto lean = full;
        lean.queue.clear();
        lean.queueGlance = QueueGlanceOf(full.queue);
        CHECK(QueueGlanceFor(full).waiting == 2 && QueueGlanceFor(lean) == QueueGlanceFor(full) && QueueGlanceFor(SessionInfo{}) == QueueGlance{},
              "queue glance: read from a full record's queue, and from the glance of a copy without one");
    }

    // --- the registry hands the glance out with every copy that leaves the queue out ---
    {
        // How many wait according to a lean copy; a copy that still holds the queue answers with a number no case expects.
        const auto leanWaits = [](const SessionInfo& s) { return s.queue.empty() ? s.queueGlance.waiting : 1000u; };
        SessionRegistry reg;
        SessionInfo r = GlanceSession({ waits, waits });
        r.id = L"glance-reg";
        reg.Upsert(r);
        const auto one1 = reg.GetWithoutQueue(L"glance-reg");
        const auto card = reg.GetForCards(L"glance-reg");
        const auto cards = reg.SnapshotLiveForCards();
        const auto shared = reg.SharedLiveForCards();
        CHECK(one1 && leanWaits(*one1) == 2 && card && leanWaits(*card) == 2 && cards.size() == 1 && leanWaits(cards[0]) == 2 && shared.size() == 1 && leanWaits(*shared[0]) == 2,
              "queue registry: the one-session reads and both card snapshots say how many wait");
        const auto full = reg.Get(L"glance-reg");
        CHECK(full && full->queue.size() == 2 && full->queueGlance == QueueGlance{} && QueueGlanceFor(*full).waiting == 2, "queue registry: a full copy has its queue and no glance of its own");
        CHECK(reg.Update(L"glance-reg", [](SessionInfo& s) {
                  s.queue[0].status = PromptStatus::Sent;
                  s.queue[0].sentAtUnixMs = 5;
              }),
              "queue registry: Update knows the session");
        const auto next = reg.SharedLiveForCards();
        const auto oneMore = reg.GetWithoutQueue(L"glance-reg");
        CHECK(next.size() == 1 && leanWaits(*next[0]) == 1 && oneMore && leanWaits(*oneMore) == 1 && leanWaits(*shared[0]) == 2,
              "queue registry: a write moves the next copy's glance, never that of a copy a reader still holds");
        CHECK(reg.Update(L"glance-reg", [](SessionInfo& s) { s.live = false; }), "queue registry: the session closes");
        const auto closed = reg.SnapshotArchivedForCards();
        CHECK(closed.size() == 1 && leanWaits(closed[0]) == 1, "queue registry: a closed session's card copy still says what waits there");
    }

    // --- ON HOLD or ON ITS WAY: the twin of the scheduler's DecideAdvance ---
    // Every verdict against the decision the runner itself makes, over a grid of sessions: a hold exactly where the runner says no
    // for a reason that stays, the same reason first, and no hold where it sends or waits for something that passes by itself.
    {
        // How DecideAdvance's reason begins for each hold.
        const auto reasonOf = [](QueueHold verdict) -> const wchar_t* {
            switch (verdict)
            {
            case QueueHold::PauseAll:
                return L"global pause";
            case QueueHold::Interrupted:
                return L"autorunner off (interrupt hold";
            case QueueHold::StoppedOnError:
                return L"autorunner off (error hold";
            case QueueHold::Undelivered:
                return L"autorunner off (a prompt was not delivered";
            case QueueHold::Closed:
                return L"session closed";
            case QueueHold::NotStarted:
                return L"tab dormant";
            case QueueHold::NeedsYou:
            case QueueHold::Error:
            case QueueHold::Ended:
                return L"not ready";
            case QueueHold::Limit:
                return L"maxAutoSends";
            case QueueHold::NoInputBox:
                return L"input box not visible";
            case QueueHold::SendNowOnly:
                return L"manual gate";
            case QueueHold::Question:
                return L"question pending";
            case QueueHold::Paused: // compared whole, below: its words begin the three holds' above
            case QueueHold::None:
            default:
                return L"";
            }
        };
        // What can go next: the runner's own prompt, one from the phone, a phone prompt that lost its pass, one that only Send now
        // sends, one marked as an answer, a voice note still being written out.
        std::vector<QueuedPrompt> nexts(6, waits);
        nexts[1].remoteSource = L"telegram:1:2";
        nexts[1].guardPattern = std::wstring{ kAnswersQuestionOk };
        nexts[2] = nexts[1];
        nexts[2].remoteLeftOver = true;
        nexts[3].gate = PromptGate::Manual;
        nexts[4].guardPattern = std::wstring{ kAnswersQuestionOk };
        nexts[5] = nexts[1];
        nexts[5].text.clear();
        nexts[5].remoteTranscribing = true;
        size_t judged = 0;
        uint32_t seen = 0; // a bit per verdict met
        std::wstring firstMiss;
        for (const SessionState state : { SessionState::Running, SessionState::WaitingForInput, SessionState::NeedsApproval, SessionState::Error, SessionState::Idle, SessionState::Done })
        {
            for (int tab = 0; tab < 4; ++tab) // started · never started · adopted (runs whatever `started` says) · closed
            {
                for (int runner = 0; runner < 5; ++runner) // Auto · the user's pause · after an Esc · on an error · after a lost prompt
                {
                    for (const bool pauseAll : { false, true })
                    {
                        for (const InputBoxState box : { InputBoxState::Unknown, InputBoxState::Empty, InputBoxState::NoBox, InputBoxState::MenuOpen })
                        {
                            for (const bool question : { false, true })
                            {
                                for (const bool spent : { false, true }) // the run's limit of prompts is reached
                                {
                                    for (size_t n = 0; n < nexts.size(); ++n)
                                    {
                                        SessionInfo s = GlanceSession({ nexts[n] });
                                        s.state = state;
                                        s.live = tab != 3;
                                        s.started = tab == 0;
                                        s.external = tab == 2;
                                        s.autorunner.mode = runner == 0 ? AutorunnerMode::Full : AutorunnerMode::Off;
                                        s.autorunner.interruptHeldMode = runner == 2 ? AutorunnerMode::Full : AutorunnerMode::Off;
                                        s.autorunner.stopOnErrorPausedMode = runner == 3 ? AutorunnerMode::Full : AutorunnerMode::Off;
                                        s.autorunner.undeliveredPausedMode = runner == 4 ? AutorunnerMode::Full : AutorunnerMode::Off;
                                        s.autorunner.maxAutoSends = 2;
                                        s.autorunner.autoSendsThisRun = spent ? 2 : 0;
                                        s.pendingBoxState = box;
                                        s.lastMessageWasQuestion = question;
                                        const AdvancePlan plan = DecideAdvance(s, kNow, /*lastHumanInputUnixMs*/ 0, pauseAll);
                                        const QueueHold verdict = WhyQueueHolds(s, QueueGlanceOf(s.queue), pauseAll);
                                        const bool running = state == SessionState::Running;
                                        const bool sends = plan.action == AdvanceAction::Send;
                                        const bool saysNotReady = plan.reason.rfind(L"not ready", 0) == 0;
                                        bool agree = false;
                                        if (verdict == QueueHold::None)
                                        {
                                            // It goes: now, after the running turn, or once the note's words are in.
                                            agree = running ? saysNotReady : (n == 5 ? plan.reason.rfind(L"voice note", 0) == 0 : sends);
                                        }
                                        else if (verdict == QueueHold::Paused)
                                        {
                                            agree = !sends && plan.reason == L"autorunner off";
                                        }
                                        else
                                        {
                                            // While a turn runs the runner says "not ready" and looks no further; the limit and a Send now
                                            // prompt hold the queue past that turn, so the verdict names them already.
                                            const bool behindTheTurn = running && saysNotReady && (verdict == QueueHold::Limit || verdict == QueueHold::SendNowOnly);
                                            agree = !sends && (behindTheTurn || plan.reason.rfind(reasonOf(verdict), 0) == 0);
                                        }
                                        if (!agree && firstMiss.empty())
                                        {
                                            firstMiss = L"state " + std::to_wstring(static_cast<int>(state)) + L", tab " + std::to_wstring(tab) + L", runner " + std::to_wstring(runner) +
                                                        (pauseAll ? L", paused for all" : L"") + L", box " + std::to_wstring(static_cast<int>(box)) + (question ? L", a question" : L"") +
                                                        (spent ? L", limit reached" : L"") + L", next " + std::to_wstring(n) + L": verdict " + std::to_wstring(static_cast<int>(verdict)) +
                                                        L", the runner said '" + plan.reason + L"'";
                                        }
                                        seen |= 1u << static_cast<uint32_t>(verdict);
                                        ++judged;
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        if (!firstMiss.empty())
        {
            std::wprintf(L"    the first session they part on: %s\n", firstMiss.c_str());
        }
        CHECK(firstMiss.empty() && judged == 6u * 4 * 5 * 2 * 4 * 2 * 2 * 6, "queue verdict: on hold or on its way agrees with the runner's own decision for every session of the grid, reason included");
        CHECK(seen == (1u << (static_cast<uint32_t>(QueueHold::Question) + 1)) - 1, "queue verdict: the grid met every reason there is (a new one must join it)");

        // What passes by itself is no hold, though the runner says "not now" to each of these.
        const auto passes = [&](const SessionInfo& s, int64_t humanAt = 0) {
            return DecideAdvance(s, kNow, humanAt, false).action == AdvanceAction::None && WhyQueueHolds(s, QueueGlanceOf(s.queue), false) == QueueHold::None;
        };
        auto settling = GlanceSession({ waits });
        settling.stateChangedAtUnixMs = kNow - 1000;
        auto justSent = GlancePrompt(PromptStatus::Sent, kNow - 500);
        const auto pickup = GlanceSession({ justSent, waits });
        justSent.echoed = true;
        const auto spaced = GlanceSession({ justSent, waits });
        auto delivering = GlanceSession({ waits });
        delivering.deliveryPromptId = L"p0";
        delivering.deliveryOpenedUnixMs = kNow - 10;
        CHECK(passes(settling) && passes(pickup) && passes(spaced) && passes(delivering) && passes(GlanceSession({ waits }), kNow - 500),
              "queue verdict: the settle, a prompt just sent, the spacing, a delivery in flight and the user's typing all pass by themselves");
        auto idlePaused = GlanceSession({ GlancePrompt(PromptStatus::Sent, 5) });
        idlePaused.autorunner.mode = AutorunnerMode::Off;
        CHECK(WhyQueueHolds(idlePaused, QueueGlanceOf(idlePaused.queue), true) == QueueHold::None, "queue verdict: nothing waits, so nothing is held, whatever is paused");

        // The words.
        bool worded = true;
        for (uint32_t v = 1; v <= static_cast<uint32_t>(QueueHold::Question); ++v)
        {
            const std::wstring words = QueueHoldWords(static_cast<QueueHold>(v), 100);
            worded = worded && !words.empty() && words.back() != L'.'; // the tooltip ends the sentence
        }
        CHECK(worded && QueueHoldWords(QueueHold::None, 100).empty(), "queue words: every hold has its words, without the full stop");
        CHECK(QueueHoldWords(QueueHold::Limit, 1) == L"the runner sent its limit of 1 prompt" && QueueHoldWords(QueueHold::Limit, 100) == L"the runner sent its limit of 100 prompts" &&
                  QueueHoldWords(QueueHold::Interrupted, 100) == L"you pressed Esc; it goes on after your next message",
              "queue words: the limit with its number, and what ends an interrupted runner's pause");
        auto runs = GlanceSession({ waits });
        runs.state = SessionState::Running;
        CHECK(QueueGoesWords(runs, QueueGlanceOf(runs.queue)) == L"after the running turn" && QueueGoesWords(GlanceSession({ waits }), QueueGlanceOf({ waits })) == L"within a minute" &&
                  QueueGoesWords(GlanceSession({ nexts[5] }), QueueGlanceOf({ nexts[5] })) == L"once the voice note is written out",
              "queue words: when a queue that nothing holds goes on");
    }

    // --- one session's facts, its card's mark and the mark's tooltip ---
    {
        const auto go = GlanceSession({ waits, waits });
        CHECK((SidePanelQueueFactsOf(go, false) == SidePanelQueueFacts{ 2, way }), "queue facts: two prompts that go by themselves are on their way");
        CHECK((SidePanelQueueFactsOf(go, true) == SidePanelQueueFacts{ 2, hold }), "queue facts: Pause all puts them on hold, and is no pause of the session's own runner");
        auto stopped = go;
        stopped.autorunner.mode = AutorunnerMode::Off;
        CHECK((SidePanelQueueFactsOf(stopped, false) == SidePanelQueueFacts{ 2, hold | pausedBit }), "queue facts: a paused runner - on hold, and Runner paused");
        const auto afterFailure = [&] {
            auto s = GlanceSession({ GlancePrompt(PromptStatus::Failed, 100, PromptOrigin::Autorun, L"first line\nand more"), GlancePrompt(PromptStatus::Pending, 0, PromptOrigin::Autorun, L"run the tests"),
                                     GlancePrompt(PromptStatus::Pending, 0, PromptOrigin::Autorun, L"then push") });
            s.autorunner.mode = AutorunnerMode::Off;
            s.autorunner.undeliveredPausedMode = AutorunnerMode::Full;
            return s;
        }();
        CHECK((SidePanelQueueFactsOf(afterFailure, false) == SidePanelQueueFacts{ 2, hold | failedBit | pausedBit }), "queue facts: a lost prompt with two behind it is in three statuses at once");
        CHECK((SidePanelQueueFactsOf(GlanceSession({ GlancePrompt(PromptStatus::Sent, 5) }), false) == SidePanelQueueFacts{ 0, sentBit }), "queue facts: nothing left, the last queued prompt sent - All sent");
        CHECK((SidePanelQueueFactsOf(GlanceSession({}), false) == SidePanelQueueFacts{} &&
               SidePanelQueueFactsOf(GlanceSession({ GlancePrompt(PromptStatus::Sent, 5, PromptOrigin::Typed) }), false) == SidePanelQueueFacts{}),
              "queue facts: a session nobody ever queued for is in no status");
        SessionInfo codex = GlanceSession({});
        codex.kind = AgentKind::Codex;
        codex.autorunner.mode = AutorunnerMode::Off;
        CHECK(SidePanelQueueFactsOf(codex, false).states == 0, "queue facts: a Codex session has no runner to be paused");
        auto closed = go;
        closed.live = false;
        CHECK((SidePanelQueueFactsOf(closed, false) == SidePanelQueueFacts{ 2, hold } && SidePanelQueueFactsOf(closed, true) == SidePanelQueueFacts{ 2, hold }),
              "queue facts: what waits in a closed session is on hold, whatever Pause all says");

        // The mark.
        CHECK(!SidePanelQueueMarkOf({}).Shown() && !SidePanelQueueMarkOf({ 0, sentBit | pausedBit }).Shown(), "queue mark: nothing waiting and nothing failed - no mark");
        CHECK((SidePanelQueueMarkOf({ 3, hold | failedBit }) == SidePanelQueueMark{ true, 3, true } && SidePanelQueueMarkOf({ 1, way }) == SidePanelQueueMark{ false, 1, false }),
              "queue mark: the failure, the number and its sign");
        CHECK(SidePanelQueueMarkWords({ false, 1, false }) == L"1 prompt waits, on its way" && SidePanelQueueMarkWords({ false, 2, true }) == L"2 prompts wait, on hold" &&
                  SidePanelQueueMarkWords({ true, 0, false }) == L"a prompt failed" && SidePanelQueueMarkWords({ true, 3, true }) == L"a prompt failed, 3 prompts wait, on hold" &&
                  SidePanelQueueMarkWords({}).empty(),
              "queue mark: its words for a screen reader (no ';', which parts a card's facts)");

        // The tooltip: what failed, what waits and why, the prompts in order.
        CHECK(SidePanelQueueTip(afterFailure, false) ==
                  L"This prompt did not arrive, and nothing was sent after it:\nfirst line...\n\n2 prompts wait\n"
                  L"On hold: a prompt did not reach Claude; it goes on once you switch the runner back to Auto.\n1. run the tests\n2. then push",
              "queue tooltip: a failure and the queue behind it, with what ends the pause");
        auto runs = GlanceSession({ GlancePrompt(PromptStatus::Pending, 0, PromptOrigin::Autorun, L"run the tests") });
        runs.state = SessionState::Running;
        CHECK(SidePanelQueueTip(runs, false) == L"1 prompt waits\nOn its way: after the running turn.\n1. run the tests", "queue tooltip: one prompt on its way");
        CHECK(SidePanelQueueTip(GlanceSession({ GlancePrompt(PromptStatus::Sent, 5) }), true).empty(), "queue tooltip: none without a mark");
        std::vector<QueuedPrompt> eleven(11, waits);
        eleven[0].text = std::wstring(200, L'x');
        eleven[1].text.clear();
        eleven[1].remoteTranscribing = true;
        eleven[1].label = L"voice note";
        const std::wstring longTip = SidePanelQueueTip(GlanceSession(eleven), false);
        CHECK(longTip.find(L"\n1. " + std::wstring(kSidePanelQueueTipChars, L'x') + L"...\n2. voice note\n3. do it") != std::wstring::npos &&
                  longTip.find(L"\n8. do it\n\x2026 and 3 more") != std::wstring::npos && longTip.find(L"\n9.") == std::wstring::npos,
              "queue tooltip: a long prompt cut, a voice note by its label, the first eight listed and the rest counted");
    }

    // --- the record's edits: the rows' clicks and their NOT ---
    {
        SidePanelFilters f;
        CHECK(SidePanelToggleQueued(f, two) && f.queued == two && SidePanelFiltersActive(f) && SidePanelActiveFacets(f, false) == SidePanelFacetBit(SidePanelFacet::Queued),
              "queue edits: a number is a pick, of the numbers' facet");
        CHECK(SidePanelToggleQueued(f, some) && f.queued == some, "queue edits: a click on a half-picked Queued picks the rest");
        CHECK(SidePanelToggleQueued(f, some) && f.queued == 0 && !SidePanelFiltersActive(f), "queue edits: and the next one drops them all");
        f.queued = kSidePanelAllQueuedBits;
        CHECK(SidePanelToggleQueued(f, some) && f.queued == zero, "queue edits: Queued's click never moves 0");
        CHECK(SidePanelToggleNotQueued(f, some) && f.notQueued == some && f.queued == zero, "queue edits: NOT Queued leaves the queued sessions out, and 0 stays picked");
        CHECK(SidePanelToggleQueued(f, one) && f.queued == (zero | one) && f.notQueued == (two | many), "queue edits: picking one number lifts that number's NOT alone");
        CHECK(!SidePanelToggleQueued(f, 1u << 9) && !SidePanelToggleNotQueued(f, 0) && f.queued == (zero | one), "queue edits: a value no row owns changes nothing");
        SidePanelFilters g;
        CHECK(SidePanelToggleQueueState(g, hold) && SidePanelToggleQueueState(g, failedBit) && g.queueStates == (hold | failedBit) &&
                  SidePanelActiveFacets(g, false) == SidePanelFacetBit(SidePanelFacet::QueueState),
              "queue edits: statuses add up, in a facet of their own");
        CHECK(SidePanelToggleNotQueueState(g, failedBit) && g.queueStates == hold && g.notQueueStates == failedBit && SidePanelFiltersHaveNot(g), "queue edits: a status is picked or left out, never both");
        CHECK(SidePanelToggleQueueState(g, failedBit) && g.queueStates == (hold | failedBit) && g.notQueueStates == 0 && !SidePanelToggleQueueState(g, 1u << 9),
              "queue edits: picking it again takes its NOT out; an unknown status changes nothing");
        SidePanelFilters two2;
        two2.queued = some;
        two2.notQueueStates = failedBit;
        CHECK(SidePanelFiltersStatusText(two2) == L"2 filters on", "queue edits: the two questions are two filters");
    }

    // --- what the two facets list ---
    {
        const auto lists = [&](const SidePanelFilters& f, uint32_t waiting, uint32_t states) { return SidePanelFilterMatcher{ f, kNow }.Matches(QueueFacts(waiting, states), true); };
        SidePanelFilters exactlyTwo;
        exactlyTwo.queued = two;
        CHECK(lists(exactlyTwo, 2, hold) && !lists(exactlyTwo, 1, hold) && !lists(exactlyTwo, 3, hold) && !lists(exactlyTwo, 0, sentBit), "queue matcher: a number lists exactly the queues of that length");
        SidePanelFilters queued;
        queued.queued = some;
        CHECK(lists(queued, 1, way) && lists(queued, 40, hold) && !lists(queued, 0, sentBit), "queue matcher: Queued lists every session with something waiting");
        SidePanelFilters either;
        either.queueStates = hold | failedBit;
        CHECK(lists(either, 2, hold) && lists(either, 0, failedBit) && !lists(either, 2, way) && !lists(either, 0, 0), "queue matcher: two statuses widen the list; a session in none matches none");
        SidePanelFilters both;
        both.queued = two;
        both.queueStates = hold;
        CHECK(lists(both, 2, hold) && !lists(both, 2, way) && !lists(both, 1, hold), "queue matcher: a number and a status narrow together");
        SidePanelFilters noFailed;
        noFailed.notQueueStates = failedBit;
        CHECK(!lists(noFailed, 2, hold | failedBit) && lists(noFailed, 2, hold) && lists(noFailed, 0, 0), "queue matcher: a status left out hides every session in it, whatever else it is in");
        SidePanelFilters noQueued;
        noQueued.notQueued = some;
        CHECK(lists(noQueued, 0, sentBit) && !lists(noQueued, 1, way), "queue matcher: Queued left out keeps the sessions with nothing waiting");
        auto paused = queued;
        paused.paused = true;
        auto chipOff = queued;
        chipOff.offFacets = SidePanelFacetBit(SidePanelFacet::Queued);
        CHECK(lists(paused, 0, 0) && lists(chipOff, 0, 0) && SidePanelFiltersActive(chipOff) && !SidePanelFiltersNarrow(chipOff) && SidePanelFiltersInEffect(chipOff).queued == 0,
              "queue matcher: a paused row, or the chip switched off, narrows nothing");
    }

    // --- the funnel's counts: what a row's click would list ---
    // The rule of TerminalPage::_SidePanelFilterCensus, held to the click itself: over every session a queue can make and every set of
    // statuses left out, a row counts exactly the cards its click lists.
    {
        std::vector<SidePanelFilterFacts> sessions;
        for (uint32_t waiting = 0; waiting <= 4; ++waiting)
        {
            for (uint32_t states = 0; states <= kSidePanelAllQueueStateBits; ++states)
            {
                sessions.push_back(QueueFacts(waiting, states));
            }
        }
        const auto listedBy = [&](const SidePanelFilters& record) {
            const SidePanelFilterMatcher m{ record, kNow };
            return static_cast<size_t>(std::count_if(sessions.begin(), sessions.end(), [&](const SidePanelFilterFacts& s) { return m.Matches(s, true); }));
        };
        bool promised = true;
        for (uint32_t notStates = 0; notStates <= kSidePanelAllQueueStateBits; ++notStates)
        {
            for (const uint32_t notQueued : { 0u, two, some })
            {
                SidePanelFilters record;
                record.notQueueStates = notStates;
                record.notQueued = notQueued;
                const SidePanelFilterMatcher now{ record, kNow };
                size_t numbers[4]{};
                size_t statuses[5]{};
                for (const auto& s : sessions)
                {
                    const uint32_t passed = now.Passed(s, true);
                    for (size_t i = 0; i < 4; ++i)
                    {
                        numbers[i] += SidePanelPassesAllButMask(passed, SidePanelFacetPairBits(SidePanelFacet::Queued)) && SidePanelQueuedBit(s.queue.waiting) == kSidePanelQueuedChoices[i].bit ? 1u : 0u;
                    }
                    for (size_t i = 0; i < 5; ++i)
                    {
                        const uint32_t bit = kSidePanelQueueStateChoices[i].bit;
                        statuses[i] += SidePanelPassesAllButMask(passed, SidePanelFacetPairBits(SidePanelFacet::QueueState)) && (s.queue.states & bit) != 0 && !now.OtherNotQueueStateHides(s, bit) ? 1u : 0u;
                    }
                }
                for (size_t i = 0; i < 4; ++i)
                {
                    auto clicked = record;
                    (void)SidePanelToggleQueued(clicked, kSidePanelQueuedChoices[i].bit);
                    promised = promised && listedBy(clicked) == numbers[i];
                }
                auto queued = record;
                (void)SidePanelToggleQueued(queued, some);
                promised = promised && listedBy(queued) == numbers[1] + numbers[2] + numbers[3];
                for (size_t i = 0; i < 5; ++i)
                {
                    auto clicked = record;
                    (void)SidePanelToggleQueueState(clicked, kSidePanelQueueStateChoices[i].bit);
                    promised = promised && listedBy(clicked) == statuses[i];
                }
            }
        }
        CHECK(promised, "queue counts: every row counts exactly what its click lists - its own NOT lifted, every other one standing");
    }

    // --- the chips: after the states, each NOT right after its pick ---
    {
        SidePanelFilters f;
        f.states = SidePanelStateBit(SessionState::Idle);
        f.queued = two | many;
        f.notQueued = one;
        f.queueStates = hold;
        f.notQueueStates = failedBit;
        f.tags = { L"wip" };
        const auto chips = SidePanelFilterChips(f, L"");
        std::vector<SidePanelChipKind> kinds;
        std::vector<std::wstring> words;
        for (const auto& chip : chips)
        {
            kinds.push_back(chip.kind);
            words.push_back(SidePanelChipWords(chip));
        }
        CHECK((kinds == std::vector<SidePanelChipKind>{ SidePanelChipKind::State, SidePanelChipKind::Queued, SidePanelChipKind::NotQueued, SidePanelChipKind::QueueState, SidePanelChipKind::NotQueueState,
                                                        SidePanelChipKind::Tag }),
              "queue chips: they stand after the states' chip and before the tags'");
        CHECK((words == std::vector<std::wstring>{ L"Idle", L"2 or more queued", L"not 1 queued", L"on hold", L"not failed prompt", L"wip" }), "queue chips: their words");
        CHECK(chips[1].tip == L"Sessions with 2 or more prompts waiting in their Prompt Queue." && chips[2].tip == L"Leaves out the sessions with 1 prompt waiting in their Prompt Queue." &&
                  chips[3].tip.rfind(L"Sessions whose next prompt waits until somebody acts", 0) == 0 && chips[4].tip == L"Leaves out the sessions whose last prompt did not arrive, with nothing sent since.",
              "queue chips: their tooltips");
        // The x drops one question's picks; a click switches that chip alone off and on; a pick resumes a paused row.
        CHECK(SidePanelFiltersWithoutChip(f, chips[1]).queued == 0 && SidePanelFiltersWithoutChip(f, chips[1]).notQueued == one && SidePanelFiltersWithoutChip(f, chips[2]).notQueued == 0 &&
                  SidePanelFiltersWithoutChip(f, chips[3]).queueStates == 0 && SidePanelFiltersWithoutChip(f, chips[4]).notQueueStates == 0 && SidePanelFiltersWithoutChip(f, chips[4]).queueStates == hold,
              "queue chips: a chip's x takes its own picks and nothing else");
        auto clicked = f;
        bool textOff = false;
        CHECK(SidePanelToggleChip(clicked, chips[4], false, textOff) && clicked.offFacets == SidePanelFacetBit(SidePanelFacet::NotQueueState) && SidePanelFilterChips(clicked, L"")[4].off &&
                  !SidePanelFilterChips(clicked, L"")[3].off,
              "queue chips: a click on one switches it off alone");
        auto before = f;
        before.paused = true;
        before.offFacets = SidePanelFacetBit(SidePanelFacet::QueueState);
        auto added = before;
        (void)SidePanelToggleQueueState(added, way);
        const auto resumed = SidePanelFiltersAfterPick(before, added);
        CHECK(!resumed.paused && resumed.offFacets == 0 && resumed.queueStates == (hold | way), "queue chips: a status added resumes the row and switches its chip on");
        auto dropped = before;
        (void)SidePanelToggleQueued(dropped, two);
        CHECK(SidePanelFiltersAfterPick(before, dropped).paused, "queue chips: a number dropped resumes nothing");
    }

    // --- the window record ---
    {
        SidePanelFilters f;
        f.queued = zero | many;
        f.queueStates = way | sentBit;
        f.notQueued = two;
        f.notQueueStates = pausedBit;
        f.offFacets = SidePanelFacetBit(SidePanelFacet::Queued) | SidePanelFacetBit(SidePanelFacet::NotQueueState);
        const auto o = SidePanelFiltersToJson(f);
        CHECK(SidePanelFiltersFromJson(o) == f, "queue json: every pick and switch survives a save and a load");
        // One list's tokens, joined: "0 3+".
        const auto tokens = [&](const wchar_t* key) {
            std::wstring joined;
            if (const auto* list = o.Find(key))
            {
                for (const auto& item : list->arr)
                {
                    joined += (joined.empty() ? L"" : L" ") + item.str;
                }
            }
            return joined;
        };
        CHECK(tokens(L"queued") == L"0 3+" && tokens(L"queue") == L"way sent" && tokens(L"notQueued") == L"2" && tokens(L"notQueue") == L"paused" && tokens(L"queueOff") == L"queued notQueue",
              "queue json: five keys of its own, as words");
        CHECK(!o.Find(L"off") && !o.Find(L"notOff") && !o.Find(L"states"), "queue json: nothing of it in the lists an older build writes again from the words it knows");
        SidePanelFilters other;
        other.draft = true;
        const auto plain = SidePanelFiltersToJson(other);
        CHECK(!plain.Find(L"queued") && !plain.Find(L"queue") && !plain.Find(L"notQueued") && !plain.Find(L"notQueue") && !plain.Find(L"queueOff"), "queue json: a record without it is written as before");
        bool every = true;
        for (uint32_t picked = 0; picked <= kSidePanelAllQueueStateBits; ++picked)
        {
            for (uint32_t left = 0; left <= kSidePanelAllQueueStateBits; ++left)
            {
                SidePanelFilters r;
                r.queueStates = picked;
                r.notQueueStates = left;
                r.queued = picked & kSidePanelAllQueuedBits;
                r.notQueued = left & kSidePanelAllQueuedBits;
                every = every && SidePanelFiltersFromJson(SidePanelFiltersToJson(r)) == NormalizeSidePanelFilters(r);
            }
        }
        CHECK(every, "queue json: every set of statuses and numbers, picked and left out, round-trips");
        const auto parse = [](std::wstring_view text) {
            auto v = json::Parse(text);
            return v ? *v : json::Value{};
        };
        const auto odd = SidePanelFiltersFromJson(parse(L"{\"queued\":\"2\",\"queue\":[1,\"hold\",\"telepathy\"],\"notQueued\":[],\"notQueue\":{\"a\":1},\"queueOff\":[\"queue\",\"bogus\",\"notQueued\"]}"));
        CHECK(odd.queued == 0 && odd.queueStates == hold && odd.notQueued == 0 && odd.notQueueStates == 0 && odd.offFacets == SidePanelFacetBit(SidePanelFacet::QueueState),
              "queue json: wrong types read as nothing picked, an unknown word is skipped, a switch without a pick goes");
        const auto both = SidePanelFiltersFromJson(parse(L"{\"queued\":[\"1\",\"2\"],\"notQueued\":[\"2\",\"3+\"],\"queue\":[\"hold\"],\"notQueue\":[\"hold\",\"way\"]}"));
        CHECK(both.queued == (one | two) && both.notQueued == many && both.queueStates == hold && both.notQueueStates == way, "queue json: a hand-edited record with both keeps the pick");
        SidePanelFilters stray;
        stray.queued = 1u << 9;
        stray.notQueueStates = 1u << 9;
        CHECK(!SidePanelFiltersActive(NormalizeSidePanelFilters(stray)), "queue json: a bit no row owns never stays in a record");
        WindowRecord record;
        record.windowId = L"w";
        record.sidePanelFilters.notQueued = some;
        CHECK(DeserializeWindowRecord(SerializeWindowRecord(record)).sidePanelFilters == record.sidePanelFilters, "queue record: 'not queued' alone is saved with its window and comes back");
    }

    // --- a card's (and a tab's) Filter menu: the Queue line and its Leave out twin ---
    {
        SidePanelCardPick line;
        line.kind = SidePanelCardPickKind::QueueState;
        line.stateBit = hold;
        CHECK(SidePanelCardPickFacetOf(line) == SidePanelFacet::QueueState && SidePanelFiltersForCardPick(line).queueStates == hold && SidePanelFiltersForCardPick(line).states == 0,
              "queue menu: 'Queue: on hold' picks that status, and never a session state of the same bit");
        SidePanelFilters f;
        f.queueStates = failedBit;
        f.queued = two;
        f.states = SidePanelStateBit(SessionState::Idle);
        CHECK(SidePanelApplyCardPick(f, line) == SidePanelCardPickOutcome::Added && f.queueStates == (failedBit | hold) && f.queued == two && f.states == SidePanelStateBit(SessionState::Idle),
              "queue menu: a pick joins the filter, everything else stays");
        CHECK(SidePanelCardPickApplies(f, line) && SidePanelApplyCardPick(f, line) == SidePanelCardPickOutcome::Removed && f.queueStates == failedBit, "queue menu: a checked line takes its own pick out");
        (void)SidePanelApplyCardPick(f, line);
        f.offFacets = SidePanelFacetBit(SidePanelFacet::QueueState);
        CHECK(!SidePanelCardPickApplies(f, line) && SidePanelApplyCardPick(f, line) == SidePanelCardPickOutcome::SwitchedOn && f.offFacets == 0, "queue menu: a dimmed pick is switched on");
        auto leaveOut = line;
        leaveOut.negated = true;
        CHECK(SidePanelCardPickFacetOf(leaveOut) == SidePanelFacet::NotQueueState && SidePanelApplyCardPick(f, leaveOut) == SidePanelCardPickOutcome::Added && f.notQueueStates == hold && f.queueStates == failedBit,
              "queue menu: 'Not on hold' leaves it out and takes its pick out");
        CHECK(SidePanelCardPickApplies(f, leaveOut) && SidePanelApplyCardPick(f, leaveOut) == SidePanelCardPickOutcome::Removed && f.notQueueStates == 0, "queue menu: and brings it back");
        SidePanelCardPick nothing;
        nothing.kind = SidePanelCardPickKind::QueueState;
        CHECK(SidePanelApplyCardPick(f, nothing) == SidePanelCardPickOutcome::Nothing, "queue menu: a line without a status changes nothing");
    }

    // --- a closed session's queue is judged like an open one's ---
    {
        auto row = HistoryRow(L"r1", L"t", L"K:\\a", kNow);
        CHECK(SidePanelHistoryFactsOf(row, false, false).queue == SidePanelQueueFacts{}, "queue closed: a session that was never a tab here has nothing queued");
        row.queue.waiting = 2;
        row.queue.states = hold;
        const auto facts = SidePanelHistoryFactsOf(row, false, false);
        SidePanelFilters queued;
        queued.queued = some;
        queued.states = SidePanelStateBit(SessionState::Running) | kSidePanelClosedStateBit;
        const auto query = SidePanelHistoryQueryFilters(queued);
        CHECK(facts.queue == row.queue && SidePanelFilterMatcher(queued, kNow).Matches(facts, true) && query.queued == some && query.states == 0,
              "queue closed: its facts are the row's, and the closed list's query asks for By Queue but not By State");
    }
}

// SidePanelHeader.h (SIDE_PANEL.md section 2w): see the file header for what is pinned.
void TestSidePanelHeader()
{
    using Button = SidePanelHeaderButton;
    using Item = SidePanelHeaderItem;
    // The line's buttons as the user picked them (2026-12-25): the six tools from the window's edge in, then the two arrows.
    // A second statement of the order, on purpose not derived from the header's own tables.
    const std::vector<Button> tools{ Button::More, Button::Summary, Button::Closed, Button::Search, Button::Filter, Button::New };
    const std::vector<Button> arrows{ Button::Back, Button::Forward };
    // ...and which item of the menu's strip takes a button off the line; the menu's own button has none.
    const std::vector<std::pair<Button, Item>> itemOf{
        { Button::Summary, Item::Summary }, { Button::Closed, Item::Closed }, { Button::Search, Item::Search }, { Button::Filter, Item::Filter }, { Button::New, Item::New }, { Button::Back, Item::Trail }, { Button::Forward, Item::Trail }
    };
    const auto shownWith = [&itemOf](Button button, uint32_t hidden) {
        for (const auto& [b, item] : itemOf)
        {
            if (b == button)
            {
                return (hidden & SidePanelHeaderItemBit(item)) == 0;
            }
        }
        return true; // the menu button
    };

    // --- the items of the strip ---
    {
        CHECK(kSidePanelHeaderItemCount == 6 && kSidePanelHeaderAllItems == 0x3Fu, "header items: six cells in the strip, one bit each");
        bool inOrder = true;
        bool wordsUnique = true;
        std::unordered_set<std::wstring> words;
        for (size_t i = 0; i < kSidePanelHeaderItemCount; ++i)
        {
            const auto& info = kSidePanelHeaderItems[i];
            // The painter and the keyboard index the table by the item's own value: a row out of place would switch another button.
            inOrder = inOrder && static_cast<size_t>(info.item) == i && SidePanelHeaderItemBit(info.item) == (1u << i);
            wordsUnique = wordsUnique && words.insert(info.token).second;
        }
        CHECK(inOrder, "header items: the table stands in the items' own order (a cell's index IS its item)");
        CHECK(wordsUnique, "header items: no two items share a stored word");
        CHECK(std::wstring_view{ kSidePanelHeaderItems[0].label } == L"Back" && std::wstring_view{ kSidePanelHeaderItems[0].name } == L"Back and Forward",
              "header items: the arrows are one cell, first in the strip, its full name saying both");
    }

    // --- the stored words ---
    {
        CHECK(ParseSidePanelHiddenButtons(L"") == 0u, "header words: nothing stored = every button on the line");
        const uint32_t sum = SidePanelHeaderItemBit(Item::Summary);
        const uint32_t closed = SidePanelHeaderItemBit(Item::Closed);
        const uint32_t trail = SidePanelHeaderItemBit(Item::Trail);
        CHECK(ParseSidePanelHiddenButtons(L"sum") == sum && ParseSidePanelHiddenButtons(L"trail closed") == (trail | closed), "header words: one word, two words");
        CHECK(ParseSidePanelHiddenButtons(L" Sum,CLOSED ;\ttrail, ") == (sum | closed | trail), "header words: any case, any separator, blanks at the ends");
        CHECK(ParseSidePanelHiddenButtons(L"sum sum") == sum, "header words: a word said twice hides once");
        CHECK(ParseSidePanelHiddenButtons(L"zoom su summary close more 1") == 0u,
              "header words: an unknown word, a part of one, a longer one, the menu's own button and a number hide nothing (damage only shows more)");
        CHECK(ParseSidePanelHiddenButtons(L"zoom new") == SidePanelHeaderItemBit(Item::New), "header words: an unknown word does not spoil the known one beside it");

        CHECK(SidePanelHiddenButtonsWith(L"", Item::Summary, true) == L"sum" && SidePanelHiddenButtonsWith(L"sum", Item::Summary, false).empty(), "header click: hide one, show it again");
        CHECK(SidePanelHiddenButtonsWith(L"sum", Item::Summary, true) == L"sum" && SidePanelHiddenButtonsWith(L"sum", Item::New, false) == L"sum", "header click: a click that changes nothing leaves the list");
        CHECK(SidePanelHiddenButtonsWith(L"new CLOSED", Item::Trail, true) == L"trail closed new", "header click: the known words in the strip's order and spelling, whatever order they were in");
        CHECK(SidePanelHiddenButtonsWith(L"Zoom sum zip", Item::Summary, false) == L"Zoom zip" && SidePanelHiddenButtonsWith(L"Zoom", Item::Closed, true) == L"closed Zoom",
              "header click: a newer build's words stay, as they were spelled, through every click here");

        // Every set of hidden buttons, made click by click, is stored and read back as itself.
        bool roundTrip = true;
        for (uint32_t mask = 0; mask <= kSidePanelHeaderAllItems; ++mask)
        {
            std::wstring text;
            for (const auto& info : kSidePanelHeaderItems)
            {
                if ((mask & SidePanelHeaderItemBit(info.item)) != 0)
                {
                    text = SidePanelHiddenButtonsWith(text, info.item, true);
                }
            }
            roundTrip = roundTrip && ParseSidePanelHiddenButtons(text) == mask;
            // ...and each click from there moves exactly its own button.
            for (const auto& info : kSidePanelHeaderItems)
            {
                const uint32_t bit = SidePanelHeaderItemBit(info.item);
                const bool hide = (mask & bit) == 0;
                roundTrip = roundTrip && ParseSidePanelHiddenButtons(SidePanelHiddenButtonsWith(text, info.item, hide)) == (mask ^ bit);
            }
        }
        CHECK(roundTrip, "header click: all 64 sets round-trip through their words, and a click moves one button");
    }

    // --- which button is off the line, and where each one stands: all 64 sets in both docks ---
    {
        bool hiddenRight = true;
        bool toolsFromTheEdge = true;
        bool arrowsAtTheTerminal = true;
        bool starBetween = true;
        bool hiddenAtTheStar = true;
        bool mirrored = true;
        for (uint32_t hidden = 0; hidden <= kSidePanelHeaderAllItems; ++hidden)
        {
            for (const auto& list : { tools, arrows })
            {
                for (const auto b : list)
                {
                    hiddenRight = hiddenRight && SidePanelHeaderButtonHidden(b, hidden) == !shownWith(b, hidden);
                }
            }
            for (const bool left : { true, false })
            {
                const int32_t star = SidePanelHeaderStarColumn(left);
                const int32_t last = kSidePanelHeaderColumns - 1;
                int32_t place = 0; // tools shown so far, from the window's edge
                for (const auto b : tools)
                {
                    const int32_t column = SidePanelHeaderColumnOf(b, hidden, left);
                    if (!shownWith(b, hidden))
                    {
                        hiddenAtTheStar = hiddenAtTheStar && column == star;
                        continue;
                    }
                    toolsFromTheEdge = toolsFromTheEdge && column == (left ? place : last - place);
                    starBetween = starBetween && (left ? column < star : column > star);
                    mirrored = mirrored && column == last - SidePanelHeaderColumnOf(b, hidden, !left);
                    ++place;
                }
                const int32_t back = SidePanelHeaderColumnOf(Button::Back, hidden, left);
                const int32_t forward = SidePanelHeaderColumnOf(Button::Forward, hidden, left);
                if (shownWith(Button::Back, hidden))
                {
                    // The two columns by the terminal, Back on the left of Forward in both docks.
                    arrowsAtTheTerminal = arrowsAtTheTerminal && back == (left ? last - 1 : 0) && forward == back + 1;
                    starBetween = starBetween && (left ? back > star : forward < star);
                }
                else
                {
                    hiddenAtTheStar = hiddenAtTheStar && back == star && forward == star;
                }
            }
        }
        CHECK(hiddenRight, "header line: a button is off the line exactly when its item is hidden, both arrows with their one item, the menu never");
        CHECK(!SidePanelHeaderButtonHidden(Button::More, 0xFFFFFFFFu), "header line: no stored value takes the menu button away (it holds the way back)");
        CHECK(toolsFromTheEdge, "header line: the shown tools stand side by side from the window's edge, with no gap where one is hidden");
        CHECK(arrowsAtTheTerminal, "header line: the arrows stand by the terminal, Back left of Forward in both docks, whatever is hidden");
        CHECK(starBetween, "header line: the free room lies between the tools and the arrows, so nothing shares its column with it");
        CHECK(hiddenAtTheStar, "header line: a hidden button waits in the free room's column, where it moves nothing");
        CHECK(mirrored, "header line: the tools of one dock are the mirror image of the other's");
        CHECK(SidePanelHeaderColumnOf(Button::Summary, 0, true) == 1 && SidePanelHeaderColumnOf(Button::New, 0, true) == 5 && SidePanelHeaderColumnOf(Button::Back, 0, true) == 7 &&
                  SidePanelHeaderColumnOf(Button::More, 0, false) == 8 && SidePanelHeaderColumnOf(Button::New, 0, false) == 3 && SidePanelHeaderColumnOf(Button::Forward, 0, false) == 1,
              "header line: the full line's columns, named (docked left, then docked right)");
        const uint32_t noSum = SidePanelHeaderItemBit(Item::Summary);
        CHECK(SidePanelHeaderColumnOf(Button::Closed, noSum, true) == 1 && SidePanelHeaderColumnOf(Button::New, noSum, true) == 4, "header line: with Sum hidden, the tools after it move up one place");
    }

    // --- how narrow the panel may get ---
    {
        CHECK(SidePanelHeaderButtonWidth(Button::Search) == 26.0 && SidePanelHeaderButtonWidth(Button::Back) == 22.0, "header width: a tool is 26 DIPs wide, an arrow 22");
        CHECK(SidePanelHeaderMinWidth(0) == 237.0, "header width: the full line needs 237 DIPs");
        CHECK(SidePanelHeaderMinWidth(SidePanelHeaderItemBit(Item::Trail)) == 193.0 && SidePanelHeaderMinWidth(kSidePanelHeaderAllItems) == 63.0,
              "header width: without the arrows 193, with the menu button alone 63");
        bool adds = true;
        for (uint32_t hidden = 0; hidden <= kSidePanelHeaderAllItems; ++hidden)
        {
            double expected = 2.0 * 4.0 + 8.0 * 3.0 + 5.0; // the padding, the eight gaps (XAML keeps the ones beside empty columns), the rounding slack
            for (const auto b : tools)
            {
                expected += shownWith(b, hidden) ? 26.0 : 0.0;
            }
            for (const auto b : arrows)
            {
                expected += shownWith(b, hidden) ? 22.0 : 0.0;
            }
            adds = adds && SidePanelHeaderMinWidth(hidden) == expected;
        }
        CHECK(adds, "header width: for every set of hidden buttons, the shown ones and nothing else");
    }

    // --- the strip's keyboard ---
    {
        constexpr size_t none = SIZE_MAX;
        const size_t last = kSidePanelHeaderItemCount - 1;
        CHECK(SidePanelStripCellAfter(none, 1) == 0 && SidePanelStripCellAfter(none, -1) == last, "strip keys: from outside, right starts at the first cell and left at the last");
        CHECK(SidePanelStripCellAfter(2, 1) == 3 && SidePanelStripCellAfter(2, -1) == 1, "strip keys: one cell at a time");
        CHECK(SidePanelStripCellAfter(last, 1) == last && SidePanelStripCellAfter(0, -1) == 0, "strip keys: they stop at the ends");
        CHECK(SidePanelStripCellAfter(3, 0) == 3 && SidePanelStripCellAfter(none, 0) == none, "strip keys: no step moves nothing");
    }

    // --- the Search button: its dot, its status, its tooltip ---
    {
        CHECK(SidePanelSearchDotShown(true, true) && !SidePanelSearchDotShown(true, false) && !SidePanelSearchDotShown(false, true) && !SidePanelSearchDotShown(false, false),
              "search button: the blue dot shows only while the box is hidden and something in it still narrows the list");
        CHECK(SidePanelSearchStatus(false, false) == L"shown" && SidePanelSearchStatus(false, true) == L"shown" && SidePanelSearchStatus(true, false) == L"hidden" &&
                  SidePanelSearchStatus(true, true) == L"hidden; still filtering",
              "search button: its state in words, the dot's meaning included");
        CHECK(SidePanelSearchTip(false, false) == SidePanelSearchTip(false, true) && SidePanelSearchTip(false, true).starts_with(L"Hide the search box"), "search button tip: while the box shows, what a click hides");
        CHECK(SidePanelSearchTip(true, false).starts_with(L"Show the search box") && SidePanelSearchTip(true, false).find(L"dot") == std::wstring_view::npos,
              "search button tip: while it is hidden, what a click brings back - and no word of a dot that is not there");
        CHECK(SidePanelSearchTip(true, true).starts_with(L"Show the search box") && SidePanelSearchTip(true, true).find(L"blue dot") != std::wstring_view::npos, "search button tip: the dot explained while it shows");
    }
}

namespace
{
    // One scroll plan: whether the list moves, whether it hops first, and the offsets, compared to a thousandth of a DIP (a
    // third of a view is not a round number). Prints what came back when it differs.
    //   got   - the plan under test.
    //   move  - whether the list has to move.
    //   hop   - whether it hops first.
    //   hopTo - where it hops to; not looked at without `hop`.
    //   to    - where it comes to rest.
    //   what  - the case's label (the CHECK message).
    void ExpectScroll(const SidePanelTabCardScroll& got, bool move, bool hop, double hopTo, double to, const char* what)
    {
        const bool ok = got.move == move && got.hop == hop && (!hop || std::fabs(got.hopTo - hopTo) < 0.001) && std::fabs(got.to - to) < 0.001;
        if (!ok)
        {
            std::wprintf(L"    got move=%d hop=%d hopTo=%g to=%g, want move=%d hop=%d hopTo=%g to=%g\n", got.move ? 1 : 0, got.hop ? 1 : 0, got.hopTo, got.to, move ? 1 : 0, hop ? 1 : 0, hopTo, to);
        }
        CHECK(ok, what);
    }
}

void TestSidePanelTabCard()
{
    std::wprintf(L"The card of the tab on screen (SidePanelTabCard.h, SIDE_PANEL.md section 2x):\n");

    using Side = SidePanelTabCardSide;
    using Place = SidePanelTabCardPlace;
    using Step = SidePanelTabCardGlideStep;

    // The worked examples: the card list's own stride, a view of ten cards, a list of a hundred (so it scrolls 5,940 DIPs).
    const double row = 66.0;
    const double view = 660.0;
    const double scrollable = 100.0 * row - view;
    const double nan = std::nan("");
    const double inf = HUGE_VAL;

    // --- does a row show whole, and if not, which way is it ---
    {
        CHECK(SidePanelTabCardSideOf(1300.0, row, 1000.0, view) == Side::InView, "side: a row in the middle of the view shows whole");
        CHECK(SidePanelTabCardSideOf(998.0, row, 1000.0, view) == Side::InView && SidePanelTabCardSideOf(997.9, row, 1000.0, view) == Side::Above,
              "side: 2 DIPs may be cut off at the top (the card's margin); more, and it is above");
        CHECK(SidePanelTabCardSideOf(1596.0, row, 1000.0, view) == Side::InView && SidePanelTabCardSideOf(1596.1, row, 1000.0, view) == Side::Below,
              "side: 2 DIPs may be cut off at the bottom; more, and it is below");
        CHECK(SidePanelTabCardSideOf(0.0, row, 1000.0, view) == Side::Above && SidePanelTabCardSideOf(6534.0, row, 1000.0, view) == Side::Below, "side: the list's first and last rows, both out of view");
        CHECK(SidePanelTabCardSideOf(1000.0, row, 1000.0, 40.0) == Side::Below && SidePanelTabCardSideOf(990.0, row, 1000.0, 40.0) == Side::Above,
              "side: a row that sticks out at both edges of a very low view goes by its top");
        CHECK(SidePanelTabCardSideOf(0.0, row, 1000.0, 0.0) == Side::InView && SidePanelTabCardSideOf(0.0, 0.0, 1000.0, view) == Side::InView, "side: a view or a row without a height is not judged");
        CHECK(SidePanelTabCardSideOf(nan, row, 1000.0, view) == Side::InView && SidePanelTabCardSideOf(inf, row, 1000.0, view) == Side::InView &&
                  SidePanelTabCardSideOf(0.0, row, nan, view) == Side::InView && SidePanelTabCardSideOf(0.0, row, 1000.0, inf) == Side::InView,
              "side: nor is anything that is not a number");
    }

    // --- where a tab change takes the list ---
    {
        ExpectScroll(PlanSidePanelTabCardScroll(5.0 * row, row, 100.0, view, scrollable), false, false, 0.0, 100.0, "scroll: a card that shows whole leaves the list alone");
        ExpectScroll(PlanSidePanelTabCardScroll(10.0 * row, row, 0.0, view, scrollable), true, false, 0.0, 440.0, "scroll: a card just below the view comes to rest a third of the way down");
        ExpectScroll(PlanSidePanelTabCardScroll(29.0 * row, row, 2000.0, view, scrollable), true, false, 0.0, 1694.0, "scroll: a card just above the view comes to rest at the same place");
        ExpectScroll(PlanSidePanelTabCardScroll(50.0 * row, row, 0.0, view, scrollable), true, true, 2552.0, 3080.0, "scroll: a card far below is hopped to from above, and the list glides the last 528 DIPs");
        ExpectScroll(PlanSidePanelTabCardScroll(30.0 * row, row, 3080.0, view, scrollable), true, true, 2288.0, 1760.0, "scroll: a card far above is hopped to from below");
        ExpectScroll(PlanSidePanelTabCardScroll(0.0, row, 300.0, view, scrollable), true, false, 0.0, 0.0, "scroll: the first card goes back to the very top");
        ExpectScroll(PlanSidePanelTabCardScroll(0.0, row, 3080.0, view, scrollable), true, true, 528.0, 0.0, "scroll: ... from far away too");
        ExpectScroll(PlanSidePanelTabCardScroll(99.0 * row, row, 0.0, view, scrollable), true, true, 5412.0, 5940.0, "scroll: the last card rests as high as the list's end lets it");
        ExpectScroll(PlanSidePanelTabCardScroll(99.0 * row, row, 5940.0, view, scrollable), false, false, 0.0, 5940.0, "scroll: at the list's end the last card shows whole");

        // The hop is over: asked again from there, the plan is a plain glide to the same place.
        ExpectScroll(PlanSidePanelTabCardScroll(50.0 * row, row, 2552.0, view, scrollable), true, false, 0.0, 3080.0, "scroll: after the hop down, a plain glide");
        ExpectScroll(PlanSidePanelTabCardScroll(30.0 * row, row, 2288.0, view, scrollable), true, false, 0.0, 1760.0, "scroll: after the hop up, a plain glide");
        ExpectScroll(PlanSidePanelTabCardScroll(0.0, row, 528.0, view, scrollable), true, false, 0.0, 0.0, "scroll: after the hop to the list's top, a plain glide");
        ExpectScroll(PlanSidePanelTabCardScroll(99.0 * row, row, 5412.0, view, scrollable), true, false, 0.0, 5940.0, "scroll: after the hop to its end, a plain glide");

        // How far a glide may be: 1.3 views, 780 DIPs in a view of 600.
        ExpectScroll(PlanSidePanelTabCardScroll(979.0, row, 0.0, 600.0, 6000.0), true, false, 0.0, 779.0, "scroll: 779 DIPs in a view of 600 is still one glide");
        ExpectScroll(PlanSidePanelTabCardScroll(981.0, row, 0.0, 600.0, 6000.0), true, true, 301.0, 781.0, "scroll: 781 hops first");

        // A list so low that a third of it above the card would push the card out at the bottom.
        ExpectScroll(PlanSidePanelTabCardScroll(660.0, row, 600.0, 80.0, 6520.0), true, false, 0.0, 646.0, "scroll: in a view of 80 only 14 DIPs fit above the card");
        ExpectScroll(PlanSidePanelTabCardScroll(660.0, row, 640.0, 50.0, 6550.0), true, false, 0.0, 660.0, "scroll: in a view lower than a card its top is what shows");

        // A list that cannot scroll stays where it is, whatever it says about itself.
        ExpectScroll(PlanSidePanelTabCardScroll(660.0, row, 0.0, view, 0.0), false, false, 0.0, 0.0, "scroll: nowhere to go");
        ExpectScroll(PlanSidePanelTabCardScroll(660.0, row, 0.0, view, nan), false, false, 0.0, 0.0, "scroll: an extent that is not a number counts as nowhere to go");
        ExpectScroll(PlanSidePanelTabCardScroll(660.0, row, 0.0, view, -5.0), false, false, 0.0, 0.0, "scroll: so does a negative one");
    }

    // --- where the stand-in card is ---
    {
        SidePanelTabCardFacts seen; // the tab's card at rest, a third of the way down
        seen.on = true;
        seen.listShown = true;
        seen.listed = true;
        seen.rowTop = 50.0 * row;
        seen.rowHeight = row;
        seen.offset = 3080.0;
        seen.viewport = view;
        seen.listHeight = view;
        const auto with = [&seen](const auto& change) {
            auto facts = seen;
            change(facts);
            return SidePanelTabCardPlaceFor(facts);
        };
        CHECK(SidePanelTabCardPlaceFor(SidePanelTabCardFacts{}) == Place::None, "stand-in: none for the empty facts");
        CHECK(SidePanelTabCardPlaceFor(seen) == Place::None, "stand-in: none while the card itself shows whole");
        CHECK(with([](auto& f) { f.offset = 5000.0; }) == Place::Top && with([](auto& f) { f.offset = 0.0; }) == Place::Bottom, "stand-in: at the edge the card left by");
        CHECK(with([](auto& f) { f.offset = 0.0; f.on = false; }) == Place::None, "stand-in: none with the setting off, or for a tab without a session");
        CHECK(with([](auto& f) { f.offset = 0.0; f.listShown = false; }) == Place::None, "stand-in: none while the list is not on screen");
        CHECK(with([](auto& f) { f.listed = false; }) == Place::None, "stand-in: none for a session the list has not heard of");
        CHECK(with([](auto& f) { f.listed = false; f.leftOut = true; }) == Place::OnTop, "stand-in: on top when the typed text or a filter hides the card");
        CHECK(with([](auto& f) { f.leftOut = true; }) == Place::None && with([](auto& f) { f.leftOut = true; f.offset = 0.0; }) == Place::Bottom, "stand-in: a card with a row is judged by its row");

        // Two rows is the least the list must be, by its whole height: the room for a card on top takes a row off the view.
        CHECK(with([](auto& f) { f.offset = 0.0; f.listHeight = 132.0; }) == Place::Bottom && with([](auto& f) { f.offset = 0.0; f.listHeight = 131.0; }) == Place::None, "stand-in: none in a list lower than two cards");
        CHECK(with([](auto& f) { f.listed = false; f.leftOut = true; f.listHeight = 132.0; f.viewport = 66.0; }) == Place::OnTop, "stand-in: the room it takes on top never makes the list too low for it");
        CHECK(with([&](auto& f) { f.offset = 0.0; f.listHeight = nan; }) == Place::None && with([](auto& f) { f.offset = 0.0; f.rowHeight = 0.0; }) == Place::None, "stand-in: none before the list has a size");
    }

    // --- when a glide is over ---
    {
        SidePanelTabCardGlide glide; // from the hop's landing to the goal, asked at 1,000 ms
        glide.from = 2552.0;
        glide.to = 3080.0;
        glide.askedMs = 1000;
        CHECK(NextSidePanelTabCardGlideStep(glide, 3080.0, 1400, true) == Step::Over && NextSidePanelTabCardGlideStep(glide, 3079.2, 1400, true) == Step::Over, "glide: over once the list settles at its goal, a rounded offset included");
        CHECK(NextSidePanelTabCardGlideStep(glide, 3080.0, 1400, false) == Step::Over, "glide: the clock sees it there too");
        CHECK(NextSidePanelTabCardGlideStep(glide, 3078.0, 1400, true) == Step::Wait, "glide: not over two DIPs short of the goal");
        CHECK(NextSidePanelTabCardGlideStep(glide, 2552.0, 1010, true) == Step::Wait && NextSidePanelTabCardGlideStep(glide, 2552.0, 2500, true) == Step::Wait, "glide: the hop's own settled event, however late, ends nothing");
        CHECK(NextSidePanelTabCardGlideStep(glide, 2552.0, 1899, false) == Step::Wait && NextSidePanelTabCardGlideStep(glide, 2552.0, 1900, false) == Step::Jump, "glide: a list that has not moved after 900 ms is sent there without one");
        glide.jumped = true;
        CHECK(NextSidePanelTabCardGlideStep(glide, 2552.0, 1900, false) == Step::Over, "glide: ... once; a list that will not move either way is not asked again");
        glide.jumped = false;
        glide.movedMs = 1701;
        CHECK(NextSidePanelTabCardGlideStep(glide, 2900.0, 1900, false) == Step::Wait, "glide: a list that is still moving elsewhere is waited for");
        glide.movedMs = 1700;
        CHECK(NextSidePanelTabCardGlideStep(glide, 2900.0, 1900, false) == Step::Over, "glide: over once it has stood still for 200 ms, wherever the user took it");
        CHECK(NextSidePanelTabCardGlideStep(glide, 2900.0, 1800, false) == Step::Wait, "glide: never before it is due, except at the goal");
    }

    // --- random lists and tab changes: what the page relies on, against the list's own planner ---
    {
        SweepRandom random{ 0x7ABCA4D };
        size_t still = 0;
        size_t glides = 0;
        size_t hops = 0;
        size_t restless = 0; // the list moved although the card showed whole
        size_t missed = 0; // it did not move although the card did not
        size_t outside = 0; // an offset the list does not have
        size_t cut = 0; // the card does not show whole where the list comes to rest
        size_t twice = 0; // the card shows whole and its stand-in stands beside it
        size_t tooLong = 0; // a glide of more than 1.3 views
        size_t otherGoal = 0; // the plan asked again after the hop is not a plain glide to the same place
        size_t wrongSide = 0; // the hop does not lie between where the list was and its goal
        size_t blank = 0; // the view a hop lands in has a row without a card
        for (int list = 0; list < 400; ++list)
        {
            const size_t count = 1 + random.NextIndex(1500);
            const double stride = 37.0 + random.Next(50.0);
            const double height = stride + random.Next(1400.0); // from a view of one card up
            const double greatest = (std::max)(0.0, static_cast<double>(count) * stride - height);
            for (int change = 0; change < 100; ++change)
            {
                const size_t index = random.NextIndex(count);
                const double from = random.Next(greatest);
                const double top = static_cast<double>(index) * stride;
                const auto plan = PlanSidePanelTabCardScroll(top, stride, from, height, greatest);
                const bool whole = SidePanelTabCardSideOf(top, stride, from, height) == Side::InView;
                still += plan.move ? 0 : 1;
                glides += plan.move && !plan.hop ? 1 : 0;
                hops += plan.hop ? 1 : 0;
                restless += whole && (plan.move || plan.to != from) ? 1 : 0;
                missed += !whole && !plan.move ? 1 : 0;
                outside += plan.to < 0.0 || plan.to > greatest || (plan.hop && (plan.hopTo < 0.0 || plan.hopTo > greatest)) ? 1 : 0;
                cut += SidePanelTabCardSideOf(top, stride, plan.to, height) == Side::InView ? 0 : 1;
                SidePanelTabCardFacts facts;
                facts.on = facts.listShown = facts.listed = true;
                facts.rowTop = top;
                facts.rowHeight = stride;
                facts.offset = plan.to;
                facts.viewport = facts.listHeight = height;
                twice += SidePanelTabCardPlaceFor(facts) == Place::None ? 0 : 1;
                tooLong += std::fabs(plan.to - (plan.hop ? plan.hopTo : from)) > 1.3 * height + 0.001 ? 1 : 0;
                if (plan.hop)
                {
                    const auto again = PlanSidePanelTabCardScroll(top, stride, plan.hopTo, height, greatest);
                    otherGoal += again.move && !again.hop && std::fabs(again.to - plan.to) < 0.001 ? 0 : 1;
                    wrongSide += (from < plan.hopTo && plan.hopTo < plan.to) || (from > plan.hopTo && plan.hopTo > plan.to) ? 0 : 1;
                    // The page builds the cards around the row first, then hops.
                    blank += RowsAroundRow(count, stride, index, height).Covers(RowsInSpan(count, stride, plan.hopTo, plan.hopTo + height)) ? 0 : 1;
                }
            }
        }
        CHECK(still > 1000 && glides > 1000 && hops > 30000, "sweep: every kind of tab change is well covered");
        CHECK(restless == 0, "sweep: the list never moves for a card that shows whole");
        CHECK(missed == 0, "sweep: it always moves for one that does not");
        CHECK(outside == 0, "sweep: every offset is one the list has");
        CHECK(cut == 0, "sweep: the card always shows whole where the list comes to rest");
        CHECK(twice == 0, "sweep: a card the list was taken to never has a stand-in as well");
        CHECK(tooLong == 0, "sweep: no glide is longer than 1.3 views");
        CHECK(otherGoal == 0, "sweep: after a hop, one plain glide to the same place");
        CHECK(wrongSide == 0, "sweep: a hop always lands on the side the list comes from");
        CHECK(blank == 0, "sweep: the view a hop lands in has every card");
    }
}
