// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster - M5 standalone test harness: KEEP AWAKE (AgentMaster/KeepAwake.h + KeepAwake.cpp; AGENT_MANAGER.md "Keep Awake"; the
// user's request of 2026-12-04, "add a tristate Keep Awake we have in agent manager tab" to the side panel's ... menu and the tab
// row's v menu, and their picks: ONE app-wide mode, Off at every start, a segmented row in both menus). Pinned here: the pure rule
// (what each mode holds, the button's cycle, the row's arrow steps, the tones, the words, tokens and icons - Always's icon is the
// power button, never the second moon U+EC46 - the power request's reason, the fleet question) and the HUB with a FAKE power
// backend (no test keeps this machine awake) over a real SessionRegistry: the picks and their change gate, While running
// following the fleet through the coalescing timer (a running session, one at rest, one closed), a change of words that never
// releases in between, a refused hold shown as not held and not asked again until the hub stops wanting one, a hub with no
// backend, a pick made before Attach, Attach's once-only rule, the listeners (added, told once per change, removed), and the
// hub's end releasing its hold and leaving no observer behind. Shared CHECK/decls: m5_tests.h.

#include "m5_tests.h"

#include "../KeepAwake.h"
#include "../SessionRegistry.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace
{
    // A fake power backend's shared state: what the hub asked for, and whether it should refuse. Atomics, because the hub calls
    // it from its coalescing timer's pool thread as well as from the test's own thread.
    struct FakePower
    {
        std::atomic<int> holds{ 0 }; // hold() calls, refused ones included
        std::atomic<int> releases{ 0 }; // release() calls
        std::atomic<bool> refuse{ false }; // the next hold() calls answer false
        std::atomic<bool> holding{ false }; // what the "system" holds now
        std::mutex mtx; // guards reasons
        std::vector<std::wstring> reasons; // every reason hold() was given, in order

        // The last reason hold() was given ("" before any).
        //   returns - a copy, read under the lock.
        std::wstring LastReason()
        {
            std::lock_guard lock{ mtx };
            return reasons.empty() ? std::wstring{} : reasons.back();
        }
    };

    // A backend that records into `fake` and holds unless told to refuse.
    //   fake    - the shared record; kept alive by the two functions.
    //   returns - the backend for a KeepAwakeHub.
    KeepAwakePower MakeFakePower(const std::shared_ptr<FakePower>& fake)
    {
        KeepAwakePower power;
        power.hold = [fake](const std::wstring& reason) -> bool {
            ++fake->holds;
            {
                std::lock_guard lock{ fake->mtx };
                fake->reasons.push_back(reason);
            }
            if (fake->refuse.load())
            {
                return false;
            }
            fake->holding = true;
            return true;
        };
        power.release = [fake]() {
            ++fake->releases;
            fake->holding = false;
        };
        return power;
    }

    // Wait until `pred` holds, polling: While running's re-judgment arrives on a pool thread ~kKeepAwakeCoalesceMs after a
    // registry change.
    //   pred    - the condition.
    //   limitMs - how long to wait at most (generous: a loaded machine delays the pool).
    //   returns - whether it held within the limit.
    template<typename Pred>
    bool WaitFor(Pred pred, int limitMs = 6000)
    {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(limitMs);
        while (std::chrono::steady_clock::now() < end)
        {
            if (pred())
            {
                return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        return pred();
    }

    // An OPEN session in `state` (MakeSession leaves `live` at its default).
    //   id      - the session id.
    //   state   - its state.
    //   returns - the record.
    SessionInfo OpenSession(const std::wstring& id, SessionState state)
    {
        SessionInfo s = MakeSession(id, state);
        s.live = true;
        return s;
    }

    // The pure rule, header-only.
    void TestKeepAwakeRule()
    {
        using M = KeepAwakeMode;

        // What each mode holds.
        CHECK(!KeepAwakeWantsHold(M::Off, false) && !KeepAwakeWantsHold(M::Off, true), "keep awake: Off never holds, sessions running or not");
        CHECK(KeepAwakeWantsHold(M::Always, false) && KeepAwakeWantsHold(M::Always, true), "keep awake: Always holds whatever runs");
        CHECK(!KeepAwakeWantsHold(M::WhileRunning, false), "keep awake: While running holds nothing while no session runs");
        CHECK(KeepAwakeWantsHold(M::WhileRunning, true), "keep awake: While running holds while a session runs");

        // The order every surface uses, and the button's cycle through it.
        CHECK(std::size(kKeepAwakeModes) == 3 && kKeepAwakeModes[0] == M::Off && kKeepAwakeModes[1] == M::Always && kKeepAwakeModes[2] == M::WhileRunning,
              "keep awake: the modes in the button's and the row's order: Off, Always, While running");
        CHECK(KeepAwakeNextMode(M::Off) == M::Always && KeepAwakeNextMode(M::Always) == M::WhileRunning && KeepAwakeNextMode(M::WhileRunning) == M::Off,
              "keep awake: the button cycles Off -> Always -> While running -> Off");
        CHECK(KeepAwakeNextMode(static_cast<M>(7)) == M::Off, "keep awake: an out-of-range mode steps to Off, the safe end");

        // The row's arrows: one segment each way, the ends stay put (no wrap, unlike the button).
        CHECK(KeepAwakeStepMode(M::Off, -1) == M::Off, "keep awake: <- on Off stays on Off");
        CHECK(KeepAwakeStepMode(M::Off, 1) == M::Always && KeepAwakeStepMode(M::Always, 1) == M::WhileRunning, "keep awake: -> moves one segment right");
        CHECK(KeepAwakeStepMode(M::WhileRunning, 1) == M::WhileRunning, "keep awake: -> on While running stays (never wraps to Off)");
        CHECK(KeepAwakeStepMode(M::WhileRunning, -1) == M::Always && KeepAwakeStepMode(M::Always, -1) == M::Off, "keep awake: <- moves one segment left");
        CHECK(KeepAwakeStepMode(M::Always, 0) == M::Always, "keep awake: no direction, no move");
        CHECK(KeepAwakeStepMode(M::Off, 5) == M::Always && KeepAwakeStepMode(M::WhileRunning, -9) == M::Always, "keep awake: any positive / negative direction is one step");
        CHECK(KeepAwakeStepMode(static_cast<M>(7), -1) == M::Off, "keep awake: an out-of-range mode reads as Off for the arrows");

        // The looks.
        CHECK(KeepAwakeToneOf(M::Off, false) == KeepAwakeTone::Off && KeepAwakeToneOf(M::Off, true) == KeepAwakeTone::Off, "keep awake: Off always has the default look");
        CHECK(KeepAwakeToneOf(M::Always, true) == KeepAwakeTone::Holding && KeepAwakeToneOf(M::WhileRunning, true) == KeepAwakeTone::Holding, "keep awake: held = green");
        CHECK(KeepAwakeToneOf(M::Always, false) == KeepAwakeTone::Armed && KeepAwakeToneOf(M::WhileRunning, false) == KeepAwakeTone::Armed,
              "keep awake: asked but not held = amber (While running waiting, or a refused hold)");

        // The words, tokens and icons.
        CHECK(std::wstring{ KeepAwakeModeLabel(M::Off) } == L"Off" && std::wstring{ KeepAwakeModeLabel(M::Always) } == L"Always" &&
                  std::wstring{ KeepAwakeModeLabel(M::WhileRunning) } == L"While running",
              "keep awake: the segments' words");
        CHECK(std::wstring{ KeepAwakeModeToken(M::Off) } == L"off" && std::wstring{ KeepAwakeModeToken(M::Always) } == L"always" &&
                  std::wstring{ KeepAwakeModeToken(M::WhileRunning) } == L"whileRunning",
              "keep awake: the AutomationId / log tokens (never renamed once shipped)");
        CHECK(std::wstring{ KeepAwakeModeGlyph(M::Off) } == L"\xE708" && std::wstring{ KeepAwakeModeGlyph(M::Always) } == L"\xE7E8" &&
                  std::wstring{ KeepAwakeModeGlyph(M::WhileRunning) } == L"\xE768",
              "keep awake: the icons - moon, power button, play");
        CHECK(std::wstring{ KeepAwakeModeGlyph(M::Always) } != L"\xEC46", "keep awake: Always is never U+EC46, a second moon that read as asleep");
        CHECK(std::wstring{ KeepAwakeModeLabel(static_cast<M>(7)) } == L"Off" && std::wstring{ KeepAwakeModeToken(static_cast<M>(7)) } == L"off",
              "keep awake: an out-of-range mode reads as Off in words");

        // The power request's reason: names Agentmaster and the mode, plain ASCII (powercfg prints it in the console code page).
        const std::wstring always = KeepAwakePowerReason(M::Always);
        const std::wstring running = KeepAwakePowerReason(M::WhileRunning);
        CHECK(always != running, "keep awake: the two holding modes give different reasons");
        CHECK(always.rfind(L"Agentmaster Keep Awake", 0) == 0 && running.rfind(L"Agentmaster Keep Awake", 0) == 0, "keep awake: the reason names Agentmaster's Keep Awake");
        bool ascii = true;
        for (const wchar_t c : always + running)
        {
            ascii = ascii && c >= 0x20 && c < 0x7F;
        }
        CHECK(ascii, "keep awake: the reason is plain ASCII");

        // The fleet question: an OPEN Running session, nothing else.
        auto make = [](const std::wstring& id, SessionState state, bool live) {
            SessionInfo s = MakeSession(id, state);
            s.live = live;
            return std::make_shared<const SessionInfo>(std::move(s));
        };
        CHECK(!KeepAwakeAnyLiveRunning({}), "keep awake: no session, nothing runs");
        CHECK(!KeepAwakeAnyLiveRunning({ make(L"a", SessionState::Idle, true), make(L"b", SessionState::WaitingForInput, true), make(L"c", SessionState::NeedsApproval, true) }),
              "keep awake: open sessions at rest or asking do not count as running");
        CHECK(!KeepAwakeAnyLiveRunning({ make(L"d", SessionState::Running, false) }), "keep awake: a CLOSED session's Running does not count");
        CHECK(KeepAwakeAnyLiveRunning({ nullptr, make(L"e", SessionState::Idle, true), make(L"f", SessionState::Running, true) }),
              "keep awake: one open Running session counts (a null record is skipped)");
    }

    // The hub with a fake backend over a real registry.
    void TestKeepAwakeHub()
    {
        using M = KeepAwakeMode;
        auto fake = std::make_shared<FakePower>();
        auto registry = std::make_shared<SessionRegistry>();
        int releasesBeforeEnd = 0;
        {
            KeepAwakeHub hub{ MakeFakePower(fake) };
            std::atomic<int> told{ 0 };
            const uint64_t token = hub.AddListener([&told]() { ++told; });
            CHECK(token != 0, "keep awake hub: a listener gets a token");
            CHECK(hub.AddListener(KeepAwakeHub::Listener{}) == 0, "keep awake hub: an empty listener is ignored (token 0)");
            CHECK(hub.Mode() == M::Off && !hub.Held(), "keep awake hub: starts Off, holding nothing (every start begins Off)");

            hub.Attach(registry);
            CHECK(fake->holds == 0 && told == 0, "keep awake hub: attaching while Off asks nothing and tells nobody");

            // Always: held at once, in the picking call.
            hub.SetMode(M::Always, L"a test");
            CHECK(hub.Mode() == M::Always && hub.Held() && fake->holding, "keep awake hub: Always holds in the same call");
            CHECK(fake->holds == 1 && fake->LastReason() == KeepAwakePowerReason(M::Always), "keep awake hub: one hold, with Always's words");
            CHECK(told == 1, "keep awake hub: the listeners are told once");
            hub.SetMode(M::Always, L"a test");
            CHECK(fake->holds == 1 && told == 1, "keep awake hub: the same pick again asks nothing and tells nobody");

            // While running with nothing running: the hold ends at once (amber).
            hub.SetMode(M::WhileRunning, L"a test");
            CHECK(!hub.Held() && !fake->holding && fake->releases == 1, "keep awake hub: While running with nothing running ends the hold");
            CHECK(told == 2, "keep awake hub: the change of mode and hold is told once");

            // A session starts running: the coalescing timer re-judges from the registry.
            registry->Upsert(OpenSession(L"ka-1", SessionState::Running));
            CHECK(WaitFor([&] { return hub.Held(); }), "keep awake hub: a running session brings the hold within the coalescing window");
            CHECK(fake->LastReason() == KeepAwakePowerReason(M::WhileRunning), "keep awake hub: the hold carries While running's words");
            CHECK(WaitFor([&] { return told == 3; }), "keep awake hub: the hold's start is told (from the timer's thread)");

            // The running session is closed: an archived record never holds the PC awake.
            {
                SessionInfo closed = OpenSession(L"ka-1", SessionState::Running);
                closed.live = false;
                registry->Upsert(closed);
            }
            CHECK(WaitFor([&] { return !hub.Held(); }), "keep awake hub: closing the running session ends the hold");

            // Another session runs, then rests.
            registry->Upsert(OpenSession(L"ka-2", SessionState::Running));
            CHECK(WaitFor([&] { return hub.Held(); }), "keep awake hub: a second running session holds again");
            registry->Upsert(OpenSession(L"ka-2", SessionState::WaitingForInput));
            CHECK(WaitFor([&] { return !hub.Held(); }), "keep awake hub: the session at rest ends the hold");

            // While running holding -> Always: new words, never a release in between (the PC never gets a gap to sleep in).
            registry->Upsert(OpenSession(L"ka-3", SessionState::Running));
            CHECK(WaitFor([&] { return hub.Held(); }), "keep awake hub: held again before the change of words");
            const int releasesBeforeReword = fake->releases;
            const int holdsBeforeReword = fake->holds;
            hub.SetMode(M::Always, L"a test");
            CHECK(hub.Held() && fake->holds == holdsBeforeReword + 1 && fake->releases == releasesBeforeReword,
                  "keep awake hub: a change of words asks again without releasing in between");
            CHECK(fake->LastReason() == KeepAwakePowerReason(M::Always), "keep awake hub: the new words are Always's");

            // Off ends it.
            hub.SetMode(M::Off, L"a test");
            CHECK(!hub.Held() && !fake->holding, "keep awake hub: Off ends the hold at once");
            registry->Upsert(OpenSession(L"ka-3", SessionState::Idle)); // the fleet at rest for the checks below

            // A refused hold: shown as not held (amber), asked once, and not again while nothing changes.
            fake->refuse = true;
            const int holdsAtRefusal = fake->holds;
            hub.SetMode(M::Always, L"a test");
            CHECK(!hub.Held() && fake->holds == holdsAtRefusal + 1, "keep awake hub: a refused hold shows as not held");
            CHECK(KeepAwakeToneOf(hub.Mode(), hub.Held()) == KeepAwakeTone::Armed, "keep awake hub: a refused hold looks amber, never green");
            hub.Reevaluate();
            hub.Reevaluate();
            CHECK(fake->holds == holdsAtRefusal + 1, "keep awake hub: a refusal is not asked again while nothing changed");
            fake->refuse = false;
            hub.SetMode(M::Off, L"a test");
            hub.SetMode(M::Always, L"a test");
            CHECK(hub.Held() && fake->holds == holdsAtRefusal + 2, "keep awake hub: once the hub stopped wanting a hold, Always asks again and holds");

            // A removed listener hears nothing; a double or zero remove is quiet.
            const int toldBefore = told;
            hub.RemoveListener(token);
            hub.RemoveListener(token);
            hub.RemoveListener(0);
            hub.SetMode(M::Off, L"a test");
            CHECK(told == toldBefore, "keep awake hub: a removed listener is told nothing");

            // Attach is once only: another registry's running session holds nothing.
            auto other = std::make_shared<SessionRegistry>();
            hub.Attach(other);
            hub.SetMode(M::WhileRunning, L"a test");
            other->Upsert(OpenSession(L"ka-other", SessionState::Running));
            std::this_thread::sleep_for(std::chrono::milliseconds(kKeepAwakeCoalesceMs + 400));
            CHECK(!hub.Held(), "keep awake hub: a second Attach is ignored (only the first registry is watched)");

            // The hub's end releases a hold still held.
            hub.SetMode(M::Always, L"a test");
            CHECK(hub.Held(), "keep awake hub: held before its end");
            releasesBeforeEnd = fake->releases;
        }
        CHECK(!fake->holding && fake->releases == releasesBeforeEnd + 1, "keep awake hub: its end releases the hold it held");
        // The hub removed its registry observer at its end: a later change reaches no destroyed hub.
        registry->Upsert(OpenSession(L"ka-after", SessionState::Running));
        CHECK(registry->Contains(L"ka-after"), "keep awake hub: the registry works on after the hub's end");

        // A pick made before Attach: While running reads the fleet as soon as there is one.
        {
            auto fake2 = std::make_shared<FakePower>();
            KeepAwakeHub hub{ MakeFakePower(fake2) };
            hub.SetMode(M::WhileRunning, L"a test");
            CHECK(!hub.Held() && fake2->holds == 0, "keep awake hub: While running with no fleet yet holds nothing");
            hub.Attach(registry); // ka-after runs in it
            CHECK(hub.Held() && fake2->holds == 1, "keep awake hub: Attach judges a While running picked before it");
            hub.Attach(nullptr); // a null registry does nothing
            CHECK(hub.Held(), "keep awake hub: a null Attach changes nothing");
        }

        // A hub without a backend: every hold is a refusal, shown as not held.
        {
            KeepAwakeHub hub{ KeepAwakePower{} };
            hub.SetMode(M::Always, L"a test");
            CHECK(hub.Mode() == M::Always && !hub.Held(), "keep awake hub: with no backend, Always is set but nothing is held");
            hub.SetMode(M::Off, L"a test");
            CHECK(hub.Mode() == M::Off && !hub.Held(), "keep awake hub: and Off ends nothing that never held");
        }
    }
}

void TestKeepAwake()
{
    TestKeepAwakeRule();
    TestKeepAwakeHub();
}
