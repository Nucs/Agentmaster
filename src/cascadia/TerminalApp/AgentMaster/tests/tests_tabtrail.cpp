// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster - M5 standalone test harness: THE TAB TRAIL (AgentMaster/TabTrail.h; doc/agentmaster/TAB_TRAIL.md; the user's
// request of 2026-11-25 — "I want moving between tabs history to be recorded so we can go back or forward like in browser" —
// and their picks the same day: one trail across every window, a tab passed through in under a second is no stop, a closed
// session stays in the lists, the trail survives a restart). Pinned here: which stops are the same stop, what an ordinary
// visit does (the browser's rule, the pass-through rule and the memory it keeps, the cap), a close's successor, where Back
// and Forward go (the tab on screen, the Agent Manager page, closed and gone stops), where a click on the arrows goes when they
// are set to the tab on the left / right (TabArrowNeighbor; the user's request of 2026-12-25), a session's new id and a shell's
// adoption, removal and the merge of neighbors, a restored window's pending shells, the lists' rows, the relative time, and
// tab-trail.json (the document, damaged entries, the cap, the round trip, and the file in a scratch profile). Shared
// CHECK/decls: m5_tests.h.

#include "m5_tests.h"

#include "../TabTrail.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using Agentmaster::TabTrail;
    using Agentmaster::TabTrailStop;
    using Agentmaster::TabTrailStopKind;
    using Agentmaster::TabTrailVisitResult;

    // A list of keys, for comparisons inside CHECK: a braced list there would split into macro arguments at its commas.
    //   keys    - the keys.
    //   returns - them as a vector.
    std::vector<std::wstring> W(std::vector<std::wstring> keys)
    {
        return keys;
    }

    // A list of stop indices, for comparisons inside CHECK (see W).
    //   indices - the indices.
    //   returns - them as a vector.
    std::vector<size_t> Z(std::vector<size_t> indices)
    {
        return indices;
    }

    // A session stop with display facts derived from its key.
    //   key     - the session id (any text: the trail only compares it).
    //   window  - the window that shows it.
    //   returns - the stop.
    TabTrailStop Session(const std::wstring& key, const std::wstring& window = L"w1")
    {
        TabTrailStop s;
        s.kind = TabTrailStopKind::Session;
        s.key = key;
        s.windowId = window;
        s.title = L"title " + key;
        s.folder = L"K:\\src\\" + key;
        return s;
    }

    // A live shell stop (its WT_SESSION key).
    //   key     - the shell key.
    //   window  - the window that shows it.
    //   returns - the stop.
    TabTrailStop Shell(const std::wstring& key, const std::wstring& window = L"w1")
    {
        TabTrailStop s;
        s.kind = TabTrailStopKind::Shell;
        s.key = key;
        s.windowId = window;
        s.title = L"pwsh";
        return s;
    }

    // A shell stop read back from tab-trail.json, waiting for its window's restore.
    //   window  - the window it was saved with.
    //   place   - its place among that window's shell tabs.
    //   returns - the pending stop (no key).
    TabTrailStop Pending(const std::wstring& window, int32_t place)
    {
        TabTrailStop s;
        s.kind = TabTrailStopKind::Shell;
        s.windowId = window;
        s.restoreShellIndex = place;
        s.title = L"pwsh";
        return s;
    }

    // The keys of a trail's stops, in order ("@<window>#<place>" for a pending shell) — what most checks compare.
    //   trail   - the trail.
    //   returns - the keys.
    std::vector<std::wstring> Keys(const TabTrail& trail)
    {
        std::vector<std::wstring> keys;
        for (const auto& s : trail.stops)
        {
            keys.push_back(s.key.empty() ? (L"@" + s.windowId + L"#" + std::to_wstring(s.restoreShellIndex)) : s.key);
        }
        return keys;
    }

    // A trail built by ordinary visits a long time apart (no pass-through), the cursor on the last.
    //   keys    - the session keys, oldest first.
    //   startMs - the first visit's clock; each next one 10 s later.
    //   returns - the trail.
    TabTrail Built(const std::vector<std::wstring>& keys, int64_t startMs = 1'000'000)
    {
        TabTrail trail;
        int64_t now = startMs;
        for (const auto& k : keys)
        {
            Agentmaster::TabTrailVisit(trail, Session(k), now);
            now += 10'000;
        }
        return trail;
    }

    // Everything showable but the listed keys.
    //   hidden  - the keys whose tab does not exist now (a closed session, a gone shell).
    //   returns - the predicate.
    std::function<bool(const TabTrailStop&)> ShowableBut(std::vector<std::wstring> hidden)
    {
        return [hidden = std::move(hidden)](const TabTrailStop& s) {
            if (s.key.empty())
            {
                return false; // a pending shell has no tab yet
            }
            for (const auto& h : hidden)
            {
                if (h == s.key)
                {
                    return false;
                }
            }
            return true;
        };
    }

    // The JSON text of a value, for exact document comparisons.
    //   v       - the value.
    //   returns - its compact text.
    std::wstring Text(const Agentmaster::json::Value& v)
    {
        return Agentmaster::json::Dump(v);
    }

    void TestSameStop()
    {
        using Agentmaster::TabTrailSameStop;
        CHECK(TabTrailSameStop(Session(L"ABC-1"), Session(L"abc-1")), "same stop: a session key compares without regard to ASCII case (GUIDs)");
        CHECK(!TabTrailSameStop(Session(L"a"), Shell(L"a")), "same stop: a session and a shell with the same key are different stops");
        CHECK(!TabTrailSameStop(Session(L"a"), Session(L"b")), "same stop: different keys");
        CHECK(TabTrailSameStop(Session(L"a", L"w1"), Session(L"a", L"w2")), "same stop: the window is a display fact for a session, not part of its name");
        TabTrailStop empty = Session(L"");
        CHECK(!TabTrailSameStop(empty, empty), "same stop: a stop with no key and no restore place matches nothing, itself included");
        CHECK(TabTrailSameStop(Pending(L"W", 2), Pending(L"w", 2)), "same stop: two pending shells of one window at one place are the same stop");
        CHECK(!TabTrailSameStop(Pending(L"w", 2), Pending(L"w", 3)) && !TabTrailSameStop(Pending(L"w", 2), Pending(L"v", 2)),
              "same stop: pending shells differ by place or by window");
        CHECK(!TabTrailSameStop(Pending(L"w", 0), Shell(L"k", L"w")), "same stop: a pending shell never matches a live one (it has no key yet)");
    }

    void TestVisitBasics()
    {
        TabTrail trail;
        CHECK(Agentmaster::TabTrailVisit(trail, Session(L""), 1000) == TabTrailVisitResult::Ignored && trail.stops.empty(), "visit: a stop without a key is ignored");
        CHECK(Agentmaster::TabTrailVisit(trail, Session(L"a"), 1000) == TabTrailVisitResult::Added && trail.cursor == 0, "visit: the first stop is added, the cursor on it");
        auto renamed = Session(L"a", L"w9");
        renamed.title = L"renamed";
        renamed.folder.clear();
        CHECK(Agentmaster::TabTrailVisit(trail, renamed, 2000) == TabTrailVisitResult::Refreshed && trail.stops.size() == 1, "visit: the stop already on is only refreshed (a window brought forward is no new stop)");
        CHECK(trail.stops[0].title == L"renamed" && trail.stops[0].windowId == L"w9" && trail.stops[0].folder == L"K:\\src\\a" && trail.stops[0].arrivedAtUnixMs == 1000,
              "visit: a refresh takes the new title and window, keeps a fact the visit could not read, and keeps the arrival");
        CHECK(Agentmaster::TabTrailVisit(trail, Session(L"b"), 20'000) == TabTrailVisitResult::Added && Keys(trail) == W({ L"a", L"b" }) && trail.cursor == 1,
              "visit: another tab is added at the end");
        CHECK(trail.stops[0].leftAtUnixMs == 20'000 && trail.stops[1].leftAtUnixMs == 0 && trail.stops[1].arrivedAtUnixMs == 20'000, "visit: the stop left is stamped, the new one arrived now");
    }

    void TestBrowserRule()
    {
        TabTrail trail = Built({ L"a", L"b", L"c" });
        Agentmaster::TabTrailArrive(trail, 0, 5'000'000); // Back twice
        CHECK(trail.cursor == 0 && trail.stops.size() == 3, "browser rule: a trail jump moves the cursor and drops nothing (Forward still leads back)");
        CHECK(trail.stops[2].leftAtUnixMs != 0 && trail.stops[0].leftAtUnixMs == 0 && trail.stops[0].arrivedAtUnixMs == 5'000'000, "browser rule: the jump stamps the stop left and the one arrived at");
        CHECK(Agentmaster::TabTrailVisit(trail, Session(L"d"), 6'000'000) == TabTrailVisitResult::Added && Keys(trail) == W({ L"a", L"d" }),
              "browser rule: somewhere new from the middle drops the stops ahead");
        TabTrail again = Built({ L"a", L"b", L"c" });
        Agentmaster::TabTrailArrive(again, 1, 5'000'000);
        CHECK(Agentmaster::TabTrailVisit(again, Session(L"b"), 5'000'500) == TabTrailVisitResult::Refreshed && again.stops.size() == 3,
              "browser rule: re-selecting the tab a jump landed on keeps the stops ahead");
        Agentmaster::TabTrailArrive(again, 99, 6'000'000);
        CHECK(again.cursor == 1, "browser rule: a jump past the end does nothing");
    }

    void TestPassThrough()
    {
        // Stepping through tabs quickly: only where the user stopped stays.
        TabTrail trail;
        Agentmaster::TabTrailVisit(trail, Session(L"a"), 0);
        Agentmaster::TabTrailVisit(trail, Session(L"b"), 5000); // a dwelled 5 s
        Agentmaster::TabTrailVisit(trail, Session(L"c"), 5300); // b only passed through
        Agentmaster::TabTrailVisit(trail, Session(L"d"), 5600); // c too
        CHECK(Keys(trail) == W({ L"a", L"d" }) && trail.cursor == 1, "pass-through: stepping b, c quickly leaves a -> d");
        Agentmaster::TabTrailVisit(trail, Session(L"e"), 9000); // d dwelled 3.4 s
        CHECK(Keys(trail) == W({ L"a", L"d", L"e" }), "pass-through: a stop the user stayed on a second or more stays");

        // Exactly at the threshold it stays; just under it goes.
        TabTrail edge;
        Agentmaster::TabTrailVisit(edge, Session(L"a"), 0);
        Agentmaster::TabTrailVisit(edge, Session(L"b"), 10'000);
        Agentmaster::TabTrailVisit(edge, Session(L"c"), 10'000 + Agentmaster::kTabTrailPassThroughMs);
        CHECK(Keys(edge) == W({ L"a", L"b", L"c" }), "pass-through: a stay of exactly the threshold is a stop");
        Agentmaster::TabTrailVisit(edge, Session(L"d"), 10'000 + Agentmaster::kTabTrailPassThroughMs + Agentmaster::kTabTrailPassThroughMs - 1);
        CHECK(Keys(edge) == W({ L"a", L"b", L"d" }), "pass-through: a stay one ms short of it is not");

        // A, a passed-through X, A again = A, and A was not added by that visit: moving on quickly keeps it.
        TabTrail back;
        Agentmaster::TabTrailVisit(back, Session(L"a"), 0);
        Agentmaster::TabTrailVisit(back, Session(L"x"), 5000);
        CHECK(Agentmaster::TabTrailVisit(back, Session(L"a"), 5300) == TabTrailVisitResult::Returned && Keys(back) == W({ L"a" }),
              "pass-through: A, a passed-through X, then A again is just A (Returned)");
        CHECK(back.stops[0].arrivedAtUnixMs == 5300 && back.stops[0].leftAtUnixMs == 0, "pass-through: the returned stop arrived again now");
        Agentmaster::TabTrailVisit(back, Session(L"b"), 5400);
        CHECK(Keys(back) == W({ L"a", L"b" }), "pass-through: a stop the user RETURNED to is never thrown away by a quick move on");

        // A jump's stop is never a pass-through.
        TabTrail jumped = Built({ L"a", L"b", L"c" });
        Agentmaster::TabTrailArrive(jumped, 1, 9'000'000);
        Agentmaster::TabTrailVisit(jumped, Session(L"d"), 9'000'100);
        CHECK(Keys(jumped) == W({ L"a", L"b", L"d" }), "pass-through: a stop reached by Back / Forward stays, however quickly the user moves on");

        // A clock that went back is no pass-through (a spare stop beats a lost one).
        TabTrail skew;
        Agentmaster::TabTrailVisit(skew, Session(L"a"), 0);
        Agentmaster::TabTrailVisit(skew, Session(L"x"), 5000);
        Agentmaster::TabTrailVisit(skew, Session(L"y"), 4000);
        CHECK(Keys(skew) == W({ L"a", L"x", L"y" }), "pass-through: a negative stay (the wall clock went back) keeps the stop");

        // The only stop passed through: the trail starts over with the next one.
        TabTrail only;
        Agentmaster::TabTrailVisit(only, Session(L"a"), 0);
        Agentmaster::TabTrailVisit(only, Session(L"b"), 300);
        CHECK(Keys(only) == W({ L"b" }) && only.cursor == 0, "pass-through: a first stop only passed through is replaced too");
    }

    void TestCap()
    {
        TabTrail trail;
        for (int i = 0; i < 60; ++i)
        {
            Agentmaster::TabTrailVisit(trail, Session(L"s" + std::to_wstring(i)), 1'000'000 + i * 10'000);
        }
        CHECK(trail.stops.size() == Agentmaster::kTabTrailMaxStops && trail.stops.front().key == L"s10" && trail.stops.back().key == L"s59",
              "cap: the trail keeps the newest kTabTrailMaxStops stops");
        CHECK(trail.cursor == static_cast<int32_t>(Agentmaster::kTabTrailMaxStops) - 1 && trail.freshIndex == trail.cursor, "cap: the cursor and the fresh mark follow the shift");
        Agentmaster::TabTrailVisit(trail, Session(L"quick"), 1'000'000 + 60 * 10'000); // s59 dwelled 10 s: stays; quick added (s10 goes at the cap)
        Agentmaster::TabTrailVisit(trail, Session(L"next"), 1'000'000 + 60 * 10'000 + 300); // quick only passed through
        CHECK(trail.stops.size() == Agentmaster::kTabTrailMaxStops && trail.stops.back().key == L"next" && trail.stops[trail.stops.size() - 2].key == L"s59",
              "cap: the pass-through rule still holds at the cap");
    }

    void TestCloseSuccessor()
    {
        // [A, B, C]: C closes, Windows Terminal shows B — the stop just behind: the trail steps back, C stays ahead.
        TabTrail trail = Built({ L"a", L"b", L"c" });
        CHECK(Agentmaster::TabTrailVisitAfterClose(trail, Session(L"b"), 9'000'000, ShowableBut({ L"c" })) == TabTrailVisitResult::Returned,
              "close: a successor that is the nearest live stop behind is a step back");
        CHECK(Keys(trail) == W({ L"a", L"b", L"c" }) && trail.cursor == 1, "close: the closed stop stays ahead (dimmed in the lists), no duplicate added");
        CHECK(!Agentmaster::TabTrailStepTarget(trail, 1, &trail.stops[1], ShowableBut({ L"c" })).has_value(), "close: Forward steps over the closed stop ahead");

        // Closed stops in between are stepped over.
        TabTrail between = Built({ L"a", L"x", L"c" });
        CHECK(Agentmaster::TabTrailVisitAfterClose(between, Session(L"a"), 9'000'000, ShowableBut({ L"x", L"c" })) == TabTrailVisitResult::Returned && between.cursor == 0,
              "close: closed stops between the closed tab and the successor are stepped over");

        // A successor that is NOT the nearest live stop behind is an ordinary visit.
        TabTrail other = Built({ L"a", L"b", L"c" });
        CHECK(Agentmaster::TabTrailVisitAfterClose(other, Session(L"a"), 9'000'000, ShowableBut({ L"c" })) == TabTrailVisitResult::Added &&
                  Keys(other) == W({ L"a", L"b", L"c", L"a" }),
              "close: a successor further back is a new stop (the closed one stays behind it)");
        TabTrail fresh = Built({ L"a", L"b" });
        CHECK(Agentmaster::TabTrailVisitAfterClose(fresh, Session(L"d"), 9'000'000, ShowableBut({ L"b" })) == TabTrailVisitResult::Added &&
                  Keys(fresh) == W({ L"a", L"b", L"d" }),
              "close: a successor never visited is a new stop");
        TabTrail same = Built({ L"a", L"b" });
        CHECK(Agentmaster::TabTrailVisitAfterClose(same, Session(L"b"), 9'000'000, ShowableBut({})) == TabTrailVisitResult::Refreshed, "close: the successor already on is a refresh");
    }

    void TestStepTarget()
    {
        using Agentmaster::TabTrailStepTarget;
        const auto all = ShowableBut({});
        TabTrail trail = Built({ L"a", L"b", L"c" });
        const auto onC = Session(L"c");
        CHECK(TabTrailStepTarget(trail, -1, &onC, all) == std::optional<size_t>{ 1 }, "step: Back from the stop on screen goes one stop back");
        CHECK(!TabTrailStepTarget(trail, 1, &onC, all).has_value(), "step: Forward at the newest stop goes nowhere");
        CHECK(TabTrailStepTarget(trail, -1, &onC, ShowableBut({ L"b" })) == std::optional<size_t>{ 0 }, "step: Back steps over a closed or gone stop");
        CHECK(!TabTrailStepTarget(trail, -1, &onC, ShowableBut({ L"a", L"b" })).has_value(), "step: nothing showable behind = nowhere to go");
        CHECK(TabTrailStepTarget(trail, -1, nullptr, all) == std::optional<size_t>{ 2 }, "step: on the Agent Manager page (no stop on screen) Back goes to where you were first");
        CHECK(!TabTrailStepTarget(trail, 1, nullptr, all).has_value(), "step: on the page, Forward still needs a stop ahead");
        Agentmaster::TabTrailArrive(trail, 1, 9'000'000);
        const auto onB = Session(L"b");
        CHECK(TabTrailStepTarget(trail, 1, &onB, all) == std::optional<size_t>{ 2 } && TabTrailStepTarget(trail, -1, &onB, all) == std::optional<size_t>{ 0 },
              "step: from the middle, Forward and Back each go one stop");
        TabTrail twice = Built({ L"a", L"b", L"a" });
        const auto onA = Session(L"a");
        CHECK(TabTrailStepTarget(twice, -1, &onA, all) == std::optional<size_t>{ 1 }, "step: an older visit of the tab on screen is not a step back");
        CHECK(!TabTrailStepTarget(twice, -1, &onA, ShowableBut({ L"b" })).has_value(), "step: ...nor when it is the only stop left behind");
        TabTrail empty;
        CHECK(!TabTrailStepTarget(empty, -1, nullptr, all).has_value() && !TabTrailStepTarget(trail, 0, &onB, all).has_value() && !TabTrailStepTarget(trail, -1, &onB, {}).has_value(),
              "step: an empty trail, direction 0 or no showable test go nowhere");
        const auto elsewhere = Session(L"zzz");
        CHECK(TabTrailStepTarget(trail, -1, &elsewhere, all) == std::optional<size_t>{ 1 }, "step: a window showing a tab that is not the cursor's: Back goes to the cursor's stop");
    }

    // Where a click on an arrow goes while the user has set the arrows to the tab beside this one (TAB_TRAIL.md "What a click on
    // ‹ › does"; the user's request of 2026-12-25): the strip's own neighbor, never past an end.
    void TestTabArrowNeighbor()
    {
        using Agentmaster::TabArrowNeighbor;
        using Index = std::optional<uint32_t>;
        CHECK(TabArrowNeighbor(5, 2, -1) == Index{ 1 } && TabArrowNeighbor(5, 2, 1) == Index{ 3 }, "arrows: the tab on the left, the tab on the right");
        CHECK(!TabArrowNeighbor(5, 0, -1).has_value() && !TabArrowNeighbor(5, 4, 1).has_value(), "arrows: nothing past either end - no jump round to the other one");
        CHECK(TabArrowNeighbor(5, 0, 1) == Index{ 1 } && TabArrowNeighbor(5, 4, -1) == Index{ 3 }, "arrows: from an end, the other way still goes");
        CHECK(!TabArrowNeighbor(1, 0, -1).has_value() && !TabArrowNeighbor(1, 0, 1).has_value(), "arrows: one tab alone has no neighbor");
        CHECK(TabArrowNeighbor(5, std::nullopt, 1) == Index{ 0 } && TabArrowNeighbor(5, std::nullopt, -1) == Index{ 4 },
              "arrows: with no tab on screen (the Agent Manager page) right goes to the first tab and left to the last");
        CHECK(!TabArrowNeighbor(0, std::nullopt, 1).has_value() && !TabArrowNeighbor(0, 0, -1).has_value(), "arrows: a window with no tab has nowhere to go");
        CHECK(!TabArrowNeighbor(5, 2, 0).has_value() && !TabArrowNeighbor(3, 7, -1).has_value(), "arrows: no direction, or an index from a longer strip, answers nothing (never a wrong tab)");
        // Every tab of a small strip: a step and its way back end where they started, and every answer is a tab of the strip.
        bool thereAndBack = true;
        constexpr uint32_t count = 7;
        for (uint32_t i = 0; i < count; ++i)
        {
            for (const int direction : { -1, 1 })
            {
                const auto to = TabArrowNeighbor(count, i, direction);
                const bool atTheEnd = direction < 0 ? i == 0 : i + 1 == count;
                thereAndBack = thereAndBack && to.has_value() == !atTheEnd && (!to || (*to < count && TabArrowNeighbor(count, *to, -direction) == Index{ i }));
            }
        }
        CHECK(thereAndBack, "arrows: a step and the step back end on the same tab, from every tab");
    }

    void TestRekeyAndConvert()
    {
        TabTrail trail = Built({ L"s1", L"x", L"s1" });
        CHECK(Agentmaster::TabTrailRekeySession(trail, L"S1", L"s9") && Keys(trail) == W({ L"s9", L"x", L"s9" }),
              "rekey: every stop of the superseded id follows the tab to the new one");
        CHECK(!Agentmaster::TabTrailRekeySession(trail, L"nope", L"s2") && !Agentmaster::TabTrailRekeySession(trail, L"s9", L"S9") && !Agentmaster::TabTrailRekeySession(trail, L"", L"a"),
              "rekey: an unknown id, the same id or an empty one changes nothing");
        TabTrail merge = Built({ L"s1", L"s2" });
        CHECK(Agentmaster::TabTrailRekeySession(merge, L"s2", L"s1") && Keys(merge) == W({ L"s1" }) && merge.cursor == 0,
              "rekey: neighbors that now name one tab merge, the cursor with them");

        TabTrail shells;
        Agentmaster::TabTrailVisit(shells, Shell(L"k1"), 0);
        Agentmaster::TabTrailVisit(shells, Session(L"a"), 10'000);
        CHECK(Agentmaster::TabTrailConvertShellToSession(shells, L"K1", L"s5") && shells.stops[0].kind == TabTrailStopKind::Session && shells.stops[0].key == L"s5",
              "convert: an adopted shell's stops become session stops");
        TabTrail adopted;
        Agentmaster::TabTrailVisit(adopted, Session(L"s5"), 0);
        Agentmaster::TabTrailVisit(adopted, Shell(L"k1"), 10'000);
        CHECK(Agentmaster::TabTrailConvertShellToSession(adopted, L"k1", L"s5") && Keys(adopted) == W({ L"s5" }), "convert: ...and merge with a neighbor that is now the same tab");
        CHECK(!Agentmaster::TabTrailConvertShellToSession(adopted, L"k1", L"") && !Agentmaster::TabTrailConvertShellToSession(adopted, L"", L"s"), "convert: empty keys change nothing");
    }

    void TestRemoveIf()
    {
        TabTrail trail = Built({ L"a", L"x", L"b" });
        Agentmaster::TabTrailArrive(trail, 1, 9'000'000); // on x
        CHECK(Agentmaster::TabTrailRemoveIf(trail, [](const TabTrailStop& s) { return s.key == L"x"; }) == 1 && Keys(trail) == W({ L"a", L"b" }) && trail.cursor == 0,
              "remove: the cursor moves to the nearest stop kept before it");
        TabTrail merge = Built({ L"a", L"x", L"a" });
        CHECK(Agentmaster::TabTrailRemoveIf(merge, [](const TabTrailStop& s) { return s.key == L"x"; }) == 1 && Keys(merge) == W({ L"a" }) && merge.cursor == 0,
              "remove: the neighbors a removal brings together merge");
        TabTrail first = Built({ L"x", L"a" });
        Agentmaster::TabTrailArrive(first, 0, 9'000'000);
        Agentmaster::TabTrailRemoveIf(first, [](const TabTrailStop& s) { return s.key == L"x"; });
        CHECK(Keys(first) == W({ L"a" }) && first.cursor == 0, "remove: with no stop kept before the cursor, the oldest kept one is it");
        TabTrail all = Built({ L"a", L"b" });
        CHECK(Agentmaster::TabTrailRemoveIf(all, [](const TabTrailStop&) { return true; }) == 2 && all.stops.empty() && all.cursor == -1 && all.freshIndex == -1,
              "remove: removing everything leaves an empty trail");
        TabTrail fresh;
        Agentmaster::TabTrailVisit(fresh, Session(L"x"), 0);
        Agentmaster::TabTrailVisit(fresh, Session(L"b"), 10'000); // b fresh at index 1
        Agentmaster::TabTrailRemoveIf(fresh, [](const TabTrailStop& s) { return s.key == L"x"; });
        CHECK(fresh.freshIndex == 0 && fresh.cursor == 0, "remove: the fresh mark follows its stop");
        CHECK(Agentmaster::TabTrailRemoveIf(fresh, {}) == 0 && Agentmaster::TabTrailRemoveIf(fresh, [](const TabTrailStop&) { return false; }) == 0, "remove: nothing picked, nothing removed");
    }

    void TestResolveRestoredShells()
    {
        TabTrail trail;
        trail.stops = { Pending(L"w1", 0), Session(L"a"), Pending(L"w1", 1), Pending(L"w2", 0), Pending(L"w1", 5) };
        trail.cursor = 4;
        CHECK(Agentmaster::TabTrailResolveRestoredShells(trail, L"W1", { L"k0", L"k1" }) == 2, "restore: the shells the window restored take their keys by place");
        CHECK(Keys(trail) == W({ L"k0", L"a", L"k1", L"@w2#0" }), "restore: a place the window did not restore is removed; another window's pending stop waits");
        CHECK(trail.stops[0].restoreShellIndex == -1 && trail.stops[0].kind == TabTrailStopKind::Shell && trail.cursor == 3, "restore: a resolved stop is live; the cursor follows the removal");
        CHECK(Agentmaster::TabTrailResolveRestoredShells(trail, L"w2", {}) == 0 && Keys(trail) == W({ L"k0", L"a", L"k1" }),
              "restore: a window that restored no shell drops its pending stops");
        TabTrail twins;
        twins.stops = { Pending(L"w1", 0), Pending(L"w1", 1) };
        twins.cursor = 1;
        Agentmaster::TabTrailResolveRestoredShells(twins, L"w1", { L"k", L"k" });
        CHECK(Keys(twins) == W({ L"k" }), "restore: neighbors resolved to one tab merge");
        CHECK(Agentmaster::TabTrailResolveRestoredShells(twins, L"", { L"k" }) == 0, "restore: no window id, nothing resolved");
    }

    void TestListIndices()
    {
        using Agentmaster::TabTrailListIndices;
        const auto all = ShowableBut({});
        TabTrail trail = Built({ L"a", L"b", L"c", L"d" });
        Agentmaster::TabTrailArrive(trail, 2, 9'000'000); // on c
        CHECK(TabTrailListIndices(trail, -1, true, 15, all) == Z({ 1, 0 }), "list: ‹'s list is the stops behind, nearest first");
        CHECK(TabTrailListIndices(trail, -1, false, 15, all) == Z({ 2, 1, 0 }), "list: ...with the cursor's own stop first while it is not on screen");
        CHECK(TabTrailListIndices(trail, 1, true, 15, all) == Z({ 3 }), "list: ›'s list is the stops ahead, nearest first");
        CHECK(TabTrailListIndices(trail, 0, true, 15, all) == Z({ 3, 2, 1, 0 }), "list: the whole trail is newest first, the cursor's stop included");
        CHECK(TabTrailListIndices(trail, 0, true, 2, all) == Z({ 3, 2 }) && TabTrailListIndices(trail, 0, true, 0, all).empty(), "list: at most maxRows rows");
        CHECK(TabTrailListIndices(trail, -1, true, 15, ShowableBut({ L"b" })) == Z({ 0 }), "list: a stop without a row (a gone shell) is left out");
        TabTrail empty;
        CHECK(TabTrailListIndices(empty, 0, true, 15, all).empty() && TabTrailListIndices(trail, 0, true, 15, {}).empty(), "list: an empty trail or no predicate lists nothing");
    }

    void TestAgoText()
    {
        using Agentmaster::TabTrailAgoText;
        CHECK(TabTrailAgoText(-5) == L"just now" && TabTrailAgoText(0) == L"just now" && TabTrailAgoText(9'999) == L"just now", "ago: under 10 s (or a clock gone back) is just now");
        CHECK(TabTrailAgoText(10'000) == L"10 s ago" && TabTrailAgoText(59'999) == L"59 s ago", "ago: seconds under a minute");
        CHECK(TabTrailAgoText(60'000) == L"1 min ago" && TabTrailAgoText(3'599'999) == L"59 min ago", "ago: minutes, cut never rounded");
        CHECK(TabTrailAgoText(3'600'000) == L"1 h ago" && TabTrailAgoText(86'399'999) == L"23 h ago", "ago: hours");
        CHECK(TabTrailAgoText(86'400'000) == L"1 d ago" && TabTrailAgoText(10LL * 86'400'000) == L"10 d ago", "ago: days");
    }

    void TestDocument()
    {
        using Agentmaster::json::Value;
        TabTrail trail;
        Agentmaster::TabTrailVisit(trail, Session(L"s1", L"w1"), 1000);
        Agentmaster::TabTrailVisit(trail, Shell(L"k-live", L"w1"), 20'000);
        Agentmaster::TabTrailVisit(trail, Shell(L"k-gone", L"w1"), 40'000);
        Agentmaster::TabTrailVisit(trail, Session(L"s2", L"w2"), 60'000);
        trail.stops.insert(trail.stops.begin(), Pending(L"w3", 4)); // a pending shell (read at a start, its window not back yet)
        trail.cursor = 3; // on k-gone, which will be left out
        const auto placeOf = [](const TabTrailStop& s) -> std::optional<std::pair<std::wstring, int32_t>> {
            if (s.key == L"k-live")
            {
                return std::pair<std::wstring, int32_t>{ L"w2", 3 }; // moved to w2 since the stop was made
            }
            return std::nullopt; // k-gone: its tab is gone
        };
        const Value doc = Agentmaster::TabTrailDocument(trail, placeOf);
        const std::wstring text = Text(doc);
        CHECK(text.find(L"k-gone") == std::wstring::npos && text.find(L"k-live") == std::wstring::npos, "document: a shell's key is never written; a gone shell is left out");
        CHECK(doc.Find(L"version") && doc.Find(L"version")->AsNum() == 1 && doc.Find(L"stops") && doc.Find(L"stops")->arr.size() == 4, "document: version 1, the four stops that can be found again");
        CHECK(doc.I64At(L"cursor", -9) == 2, "document: the cursor moves to the last stop written before the left-out one");
        const auto& written = doc.Find(L"stops")->arr;
        CHECK(written[0].StrAt(L"kind") == L"shell" && written[0].I64At(L"shellIndex", -1) == 4 && written[0].StrAt(L"window") == L"w3", "document: a pending shell keeps the place it was read with");
        CHECK(written[2].StrAt(L"kind") == L"shell" && written[2].I64At(L"shellIndex", -1) == 3 && written[2].StrAt(L"window") == L"w2", "document: a live shell is saved where its tab is now");
        CHECK(written[1].StrAt(L"kind") == L"session" && written[1].StrAt(L"key") == L"s1" && written[1].StrAt(L"title") == L"title s1" && written[1].I64At(L"arrived") == 1000 &&
                  written[1].I64At(L"left") == 20'000,
              "document: a session stop by its id, with its facts and stamps");

        const TabTrail back = Agentmaster::TabTrailFromDocument(doc);
        CHECK(Keys(back) == W({ L"@w3#4", L"s1", L"@w2#3", L"s2" }) && back.cursor == 2 && back.freshIndex == -1,
              "document: shells come back pending, sessions by id, the cursor where it was saved, no pass-through memory");
        CHECK(Text(Agentmaster::TabTrailRoundTrip(doc)) == text, "document: its round trip (TabTrailRoundTrip) of its own document is the document");
        CHECK(Text(Agentmaster::TabTrailDocument(back, {})) == text, "document: the trail read back writes the same document without asking any tab");

        Value damaged = Value::MkObj();
        damaged.Set(L"version", Value::MkNum(1));
        damaged.Set(L"cursor", Value::MkNum(99));
        Value items = Value::MkArr();
        items.Push(Value::MkStr(L"not an object"));
        Value unknownKind = Value::MkObj();
        unknownKind.Set(L"kind", Value::MkStr(L"browser"));
        unknownKind.Set(L"key", Value::MkStr(L"x"));
        items.Push(unknownKind);
        Value noKey = Value::MkObj();
        noKey.Set(L"kind", Value::MkStr(L"session"));
        items.Push(noKey);
        Value noWindow = Value::MkObj();
        noWindow.Set(L"kind", Value::MkStr(L"shell"));
        noWindow.Set(L"shellIndex", Value::MkNum(1));
        items.Push(noWindow);
        Value negative = Value::MkObj();
        negative.Set(L"kind", Value::MkStr(L"shell"));
        negative.Set(L"shellIndex", Value::MkNum(-1));
        negative.Set(L"window", Value::MkStr(L"w"));
        items.Push(negative);
        Value good = Value::MkObj();
        good.Set(L"kind", Value::MkStr(L"session"));
        good.Set(L"key", Value::MkStr(L"ok"));
        items.Push(good);
        damaged.Set(L"stops", items);
        const TabTrail cleaned = Agentmaster::TabTrailFromDocument(damaged);
        CHECK(Keys(cleaned) == W({ L"ok" }) && cleaned.cursor == 0, "document: damaged entries are skipped, a cursor past the end lands on the last stop kept");
        CHECK(Agentmaster::TabTrailFromDocument(Value::MkArr()).stops.empty() && Agentmaster::TabTrailFromDocument(Value::MkObj()).stops.empty(),
              "document: anything but an object with stops reads as an empty trail");

        Value many = Value::MkObj();
        many.Set(L"cursor", Value::MkNum(59));
        Value list = Value::MkArr();
        for (int i = 0; i < 60; ++i)
        {
            Value s = Value::MkObj();
            s.Set(L"kind", Value::MkStr(L"session"));
            s.Set(L"key", Value::MkStr(L"s" + std::to_wstring(i)));
            list.Push(s);
        }
        many.Set(L"stops", list);
        const TabTrail capped = Agentmaster::TabTrailFromDocument(many);
        CHECK(capped.stops.size() == Agentmaster::kTabTrailMaxStops && capped.stops.front().key == L"s10" && capped.cursor == static_cast<int32_t>(Agentmaster::kTabTrailMaxStops) - 1,
              "document: only the newest kTabTrailMaxStops are kept, the cursor shifted with them");
    }

    void TestFile()
    {
        // tab-trail.json itself, through the `...In` seams on a scratch profile: a direct harness run must never write the live
        // profile's trail (AgentmasterStateDir() is the harness's, resolved once per process).
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring dir = std::wstring{ tmp } + L"am-tabtrail-" + Agentmaster::NewSessionId();
        std::filesystem::create_directories(std::filesystem::path{ dir });
        CHECK(Agentmaster::LoadTabTrailIn(dir).stops.empty(), "file: a fresh profile has an empty trail");
        TabTrail trail = Built({ L"a", L"b", L"c" });
        Agentmaster::TabTrailArrive(trail, 1, 9'000'000);
        CHECK(Agentmaster::SaveTabTrailIn(dir, Agentmaster::TabTrailDocument(trail, {})), "file: the trail is saved");
        const TabTrail back = Agentmaster::LoadTabTrailIn(dir);
        CHECK(Keys(back) == W({ L"a", L"b", L"c" }) && back.cursor == 1 && back.stops[1].arrivedAtUnixMs == 9'000'000,
              "file: it reads back with its stops, its cursor and its stamps");
        std::error_code ignored;
        std::filesystem::remove_all(std::filesystem::path{ dir }, ignored);
    }
}

void TestTabTrail()
{
    TestSameStop();
    TestVisitBasics();
    TestBrowserRule();
    TestPassThrough();
    TestCap();
    TestCloseSuccessor();
    TestStepTarget();
    TestTabArrowNeighbor();
    TestRekeyAndConvert();
    TestRemoveIf();
    TestResolveRestoredShells();
    TestListIndices();
    TestAgoText();
    TestDocument();
    TestFile();
}
