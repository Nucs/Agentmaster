// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster M5 — AGENT_MANAGER.md "The low-RAM park" (PRESSURE_POINTS.md item 2), the pure half (LowRamPark.h):
//   1. the verdict for one tab: a parkable tab, then every fact that keeps it running, each on its own (the order of the
//      checks names the most telling reason first, and the quiet time is judged last);
//   2. the quiet time: the latest of becoming idle, the owner's last visit and last prompt; the hours threshold, a clock in
//      the future, 0 hours read as 1, no stamps at all;
//   3. the RAM line (LowRamPressure), the "Always" mode that removes it (IdleParkWanted, IdleParkIsForLowRam: the owner's
//      pick of 2026-12-21) and the two settings' clamps;
//   4. the queue rule (a Pending prompt or a Sent one not yet echoed keeps the tab) and the facts copied from a record
//      (the delivery gate included);
//   5. the order between two parkable tabs, and the three settings' round trip through settings.json ("Always" absent =
//      off).
// TerminalPage::_MaybeParkIdleTabForLowRam (the throttle, the RAM read, the pacing clock, the park) is the live check.

#include "m5_tests.h"

#include <string>

#include "../LowRamPark.h"

namespace
{
    /// <summary>The facts of a tab the park may take: a live, started, own Claude session, Idle, its claude idle, nothing
    /// pending, off screen, quiet for 30 hours (its last activity), never visited or prompted since the restart.</summary>
    /// <param name="now">The wall clock the test judges at.</param>
    /// <returns>The facts; JudgeLowRamPark(…, now, 24) == Park.</returns>
    LowRamParkFacts Parkable(int64_t now)
    {
        LowRamParkFacts f;
        f.kind = AgentKind::Claude;
        f.live = true;
        f.started = true;
        f.state = SessionState::Idle;
        f.presenceStatus = L"idle";
        f.lastActivityUnixMs = now - 30ll * 3'600'000;
        return f;
    }

    constexpr int64_t kNow = 1'800'000'000'000; // a fixed "now" (2027), far from 0 so every subtraction stays positive
    constexpr int64_t kHour = 3'600'000;
}

void TestLowRamPark()
{
    std::wprintf(L"Low-RAM park (LowRamPark.h, AGENT_MANAGER.md \"The low-RAM park\"):\n");

    // ---- 1. the verdict ------------------------------------------------------------------------------------------------
    {
        CHECK(JudgeLowRamPark(Parkable(kNow), kNow, 24) == LowRamParkVerdict::Park, "lowram: an idle, untouched, idle-heartbeat tab quiet 30 h parks at a 24-h line");
        auto f = Parkable(kNow);
        f.state = SessionState::WaitingForInput;
        CHECK(JudgeLowRamPark(f, kNow, 24) == LowRamParkVerdict::Park, "lowram: Waiting-for-you parks too (Deactivate keeps its state and ring)");

        f = Parkable(kNow);
        f.kind = AgentKind::Codex;
        CHECK(JudgeLowRamPark(f, kNow, 24) == LowRamParkVerdict::NotClaude, "lowram: a Codex tab is never parked");
        f = Parkable(kNow);
        f.live = false;
        CHECK(JudgeLowRamPark(f, kNow, 24) == LowRamParkVerdict::NotLive, "lowram: an archived record is never parked");
        f = Parkable(kNow);
        f.started = false;
        CHECK(JudgeLowRamPark(f, kNow, 24) == LowRamParkVerdict::Dormant, "lowram: a dormant tab has nothing to free");
        f = Parkable(kNow);
        f.external = true;
        CHECK(JudgeLowRamPark(f, kNow, 24) == LowRamParkVerdict::Adopted, "lowram: an adopted session (the user's own shell) is never parked");
        for (const auto st : { SessionState::Running, SessionState::NeedsApproval, SessionState::Error, SessionState::Done })
        {
            f = Parkable(kNow);
            f.state = st;
            CHECK(JudgeLowRamPark(f, kNow, 24) == LowRamParkVerdict::NotAtRest, "lowram: Running / NeedsApproval / Error / Done are never parked");
        }
        f = Parkable(kNow);
        f.pinned = true;
        CHECK(JudgeLowRamPark(f, kNow, 24) == LowRamParkVerdict::Pinned, "lowram: a Telegram-pinned session stays awake");
        for (const auto* word : { L"busy", L"shell", L"waiting", L"" })
        {
            f = Parkable(kNow);
            f.presenceStatus = word;
            CHECK(JudgeLowRamPark(f, kNow, 24) == LowRamParkVerdict::ClaudeBusy, "lowram: only claude's own \"idle\" heartbeat passes (busy, a background shell, waiting, unknown keep it)");
        }
        f = Parkable(kNow);
        f.deliveryOpen = true;
        CHECK(JudgeLowRamPark(f, kNow, 24) == LowRamParkVerdict::DeliveryOpen, "lowram: a send in progress keeps the tab");
        f = Parkable(kNow);
        f.queuedPrompt = true;
        CHECK(JudgeLowRamPark(f, kNow, 24) == LowRamParkVerdict::QueuedPrompt, "lowram: a queued prompt keeps the tab");
        f = Parkable(kNow);
        f.onScreen = true;
        CHECK(JudgeLowRamPark(f, kNow, 24) == LowRamParkVerdict::OnScreen, "lowram: the tab its window shows stays");

        // A busy or pinned tab names that, never "too recent", even when it is also recent: the quiet time comes last.
        f = Parkable(kNow);
        f.pinned = true;
        f.lastActivityUnixMs = kNow - kHour;
        CHECK(JudgeLowRamPark(f, kNow, 24) == LowRamParkVerdict::Pinned, "lowram: the quiet time is judged last (a pinned, recent tab reads pinned)");
        CHECK(std::wstring{ LowRamParkVerdictName(LowRamParkVerdict::ClaudeBusy) } == L"claude busy" &&
                  std::wstring{ LowRamParkVerdictName(LowRamParkVerdict::Park) } == L"park",
              "lowram: the verdicts' log names");
    }

    // ---- 2. the quiet time ---------------------------------------------------------------------------------------------
    {
        auto f = Parkable(kNow);
        f.lastActivityUnixMs = kNow - 30 * kHour;
        f.readUnixMs = kNow - 5 * kHour; // visited 5 h ago: the visit restarts the quiet time
        CHECK(LowRamParkQuietSinceUnixMs(f) == kNow - 5 * kHour, "lowram: quiet since = the LATEST of idle, visit and prompt (a visit)");
        CHECK(JudgeLowRamPark(f, kNow, 24) == LowRamParkVerdict::TooRecent, "lowram: a visit 5 h ago keeps the tab at a 24-h line");
        f.readUnixMs = 0;
        f.lastPromptUnixMs = kNow - 2 * kHour; // a prompt 2 h ago
        CHECK(LowRamParkQuietSinceUnixMs(f) == kNow - 2 * kHour && JudgeLowRamPark(f, kNow, 24) == LowRamParkVerdict::TooRecent,
              "lowram: a prompt restarts the quiet time too");
        f.lastPromptUnixMs = kNow - 25 * kHour;
        f.readUnixMs = kNow - 26 * kHour;
        CHECK(JudgeLowRamPark(f, kNow, 24) == LowRamParkVerdict::Park, "lowram: every stamp older than the line: parks");

        f = Parkable(kNow);
        f.lastActivityUnixMs = kNow - 24 * kHour; // exactly on the line
        CHECK(JudgeLowRamPark(f, kNow, 24) == LowRamParkVerdict::Park, "lowram: quiet for exactly the hours parks (>=)");
        f.lastActivityUnixMs = kNow - 24 * kHour + 1;
        CHECK(JudgeLowRamPark(f, kNow, 24) == LowRamParkVerdict::TooRecent, "lowram: a millisecond short of the hours keeps it");
        f.lastActivityUnixMs = kNow + kHour; // a stamp from the future (the clock jumped back)
        CHECK(JudgeLowRamPark(f, kNow, 24) == LowRamParkVerdict::TooRecent, "lowram: a future stamp never forces a park");
        f.lastActivityUnixMs = kNow - 2 * kHour;
        CHECK(JudgeLowRamPark(f, kNow, 0) == LowRamParkVerdict::Park && JudgeLowRamPark(f, kNow, 3) == LowRamParkVerdict::TooRecent,
              "lowram: 0 hours reads as 1 (never \"at once\"); the hours scale the line");
        f.lastActivityUnixMs = 0;
        CHECK(JudgeLowRamPark(f, kNow, 24) == LowRamParkVerdict::NoTimestamps, "lowram: no stamp at all = unknown quiet time: kept");
    }

    // ---- 3. the RAM line and the clamps --------------------------------------------------------------------------------
    {
        CHECK(!LowRamPressure(100, 0) && !LowRamPressure(0, 0), "lowram: a line of 0 = the park is off, whatever the RAM");
        CHECK(LowRamPressure(4095, 4096) && !LowRamPressure(4096, 4096) && !LowRamPressure(20000, 4096),
              "lowram: pressure is strictly below the line");
        // The "Always" mode (the owner's pick of 2026-12-21): it removes the RAM gate, and only the gate.
        CHECK(IdleParkWanted(60000, 0, true) && IdleParkWanted(60000, 4096, true) && IdleParkWanted(0, 0, true),
              "idle park: \"Always\" looks whatever the free RAM, with or without a line (a failed RAM read passes 0 MB)");
        CHECK(!IdleParkWanted(60000, 0, false) && !IdleParkWanted(60000, 4096, false) && IdleParkWanted(4095, 4096, false),
              "idle park: without \"Always\" the RAM line alone decides, exactly as LowRamPressure");
        CHECK(IdleParkIsForLowRam(4095, 4096) && !IdleParkIsForLowRam(60000, 4096) && !IdleParkIsForLowRam(100, 0),
              "idle park: the log names the RAM line only when it is crossed (\"[low-ram park]\"), else \"[idle park]\"");
        CHECK(ClampLowRamParkBelowMb(0) == 0 && ClampLowRamParkBelowMb(1) == 256 && ClampLowRamParkBelowMb(255) == 256 &&
                  ClampLowRamParkBelowMb(4096) == 4096 && ClampLowRamParkBelowMb(262144) == 262144 && ClampLowRamParkBelowMb(999999) == 262144,
              "lowram: the line's clamp: 0 off, 256..262144");
        CHECK(ClampLowRamParkIdleHours(0) == 24 && ClampLowRamParkIdleHours(1) == 1 && ClampLowRamParkIdleHours(24) == 24 &&
                  ClampLowRamParkIdleHours(720) == 720 && ClampLowRamParkIdleHours(721) == 720,
              "lowram: the hours' clamp: 0 -> 24, 1..720");
    }

    // ---- 4. the queue rule and the facts of a record -------------------------------------------------------------------
    {
        SessionInfo s = MakeSession(L"lr", SessionState::Idle);
        CHECK(!LowRamParkQueueHolds(s), "lowram: an empty queue holds nothing");
        QueuedPrompt p;
        p.status = PromptStatus::Pending;
        s.queue.push_back(p);
        CHECK(LowRamParkQueueHolds(s), "lowram: a Pending prompt holds the tab");
        s.queue.back().status = PromptStatus::Sent;
        s.queue.back().echoed = false;
        CHECK(LowRamParkQueueHolds(s), "lowram: a Sent prompt whose echo has not come back holds the tab");
        s.queue.back().echoed = true;
        CHECK(!LowRamParkQueueHolds(s), "lowram: an echoed Sent prompt is history");
        s.queue.back().status = PromptStatus::Failed;
        CHECK(!LowRamParkQueueHolds(s), "lowram: a Failed prompt is history");

        SessionInfo r = MakeSession(L"lr2", SessionState::WaitingForInput);
        r.live = true;
        r.started = true;
        r.pinned = true;
        r.presenceStatus = L"idle";
        r.lastActivityUnixMs = kNow - 3 * kHour;
        r.readUnixMs = kNow - 2 * kHour;
        r.turns.lastPromptUnixMs = kNow - 4 * kHour;
        r.deliveryPromptId = L"q1";
        r.deliveryOpenedUnixMs = kNow - 1000;
        const auto f = LowRamParkFactsOf(r, kNow);
        CHECK(f.state == SessionState::WaitingForInput && f.live && f.started && f.pinned && f.presenceStatus == L"idle" &&
                  f.lastActivityUnixMs == kNow - 3 * kHour && f.readUnixMs == kNow - 2 * kHour && f.lastPromptUnixMs == kNow - 4 * kHour &&
                  f.deliveryOpen && !f.queuedPrompt && !f.onScreen,
              "lowram: the facts copy the record (the delivery gate read at \"now\"; the queue and the screen left to the caller)");
        r.deliveryOpenedUnixMs = kNow - 10ll * 60'000; // a gate opened 10 minutes ago has expired (kDeliveryGateTimeoutMs)
        CHECK(!LowRamParkFactsOf(r, kNow).deliveryOpen, "lowram: an expired delivery gate reads closed");
    }

    // ---- 5. the order, and the settings' round trip -------------------------------------------------------------------
    {
        CHECK(LowRamParkGoesFirst(kNow - 40 * kHour, L"b", kNow - 30 * kHour, L"a"), "lowram: the tab quiet the longest goes first");
        CHECK(LowRamParkGoesFirst(kNow - 30 * kHour, L"a", kNow - 30 * kHour, L"b") && !LowRamParkGoesFirst(kNow - 30 * kHour, L"b", kNow - 30 * kHour, L"a"),
              "lowram: equal quiet times fall back to the id (a stable choice)");

        AppSettings set;
        set.lowRamParkBelowMb = 4096;
        set.lowRamParkIdleHours = 36;
        const AppSettings back = AppSettingsFromJson(ToJson(set));
        CHECK(back.lowRamParkBelowMb == 4096 && back.lowRamParkIdleHours == 36, "lowram: both settings round-trip through settings.json");
        const AppSettings absent = AppSettingsFromJson(json::Value::MkObj());
        CHECK(absent.lowRamParkBelowMb == 0 && absent.lowRamParkIdleHours == 24, "lowram: absent keys = off and 24 hours (the defaults)");
        AppSettings odd;
        odd.lowRamParkBelowMb = 10;
        odd.lowRamParkIdleHours = 0;
        const AppSettings clamped = AppSettingsFromJson(ToJson(odd));
        CHECK(clamped.lowRamParkBelowMb == 256 && clamped.lowRamParkIdleHours == 24, "lowram: the save and the load clamp a hand-set value");

        // The "Always" switch round-trips, and a settings.json written before it (no key) keeps the RAM line alone.
        AppSettings always;
        always.idleParkAlways = true;
        CHECK(AppSettingsFromJson(ToJson(always)).idleParkAlways, "idle park: the \"Always\" switch round-trips through settings.json");
        CHECK(!absent.idleParkAlways && !AppSettingsFromJson(ToJson(AppSettings{})).idleParkAlways,
              "idle park: absent = off (a settings.json from before 2026-12-21 changes nothing)");
    }
}
