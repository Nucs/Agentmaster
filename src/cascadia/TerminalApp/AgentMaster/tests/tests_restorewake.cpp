// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster M5 harness — the RESTORE WAKE (doc/agentmaster/PERSISTENCE.md §14, AgentMaster/RestoreWake.h).
//
// After a restart only the tab each window opens to starts; the restore wake starts by itself every restored tab whose
// session was in the middle of something when Agentmaster went down, once the tab EVERY reopened window opens to has
// finished launching. What is pinned here (all of RestoreWake.h is pure, so no window and no clock is needed):
//   * RestoreWakeWantsSession — the user's rule "anything but idle / waiting-for-you / done": its truth table over every
//     state and flag, and END TO END through the registry the way the restore seams feed it (the sessions.json load and
//     the restored launch normalize Running / Error to Idle and keep the fact in midTurnAtRestore; a PINNED record's
//     Idle becomes the pin hold's Waiting; the scanner's cut-off synth keeps the flag; a started tab or a real turn ends
//     the want);
//   * the per-window FOREGROUND gate (RestoreWakeForegroundStep): no terminal → launched at once; a started terminal
//     without a Claude session → launched; a Claude terminal → launched only by a hook NEWER than the restore, or the
//     hookless settle; the 90 s cap; the latch (the barrier is told exactly once);
//   * the punctuality streak and the wake decision (RestoreWakeNoteTick / RestoreWakeDecideWake): never before the own
//     foreground launched or the barrier released, then the idle UI or the idle wait's cap;
//   * the barrier (RestoreWakeReleaseVerdict / RestoreWakeBarrier): announced-but-not-restored windows hold the others,
//     the release of every waiting window at once, Leave unblocking, the 5-minute cap (stragglers released too), rounds,
//     an unknown key never waits, idempotent Announce, Join without Announce, the counts and the last release's reason;
//   * the pacer (RestoreWakePacerAllows / RestoreWakePacer): the spacing, the batch per period, the drip's exact timeline
//     on 250 ms ticks, and four windows released together sharing ONE pace (4 wakes in the first 1.6 s, not 16).

#include "m5_tests.h"

#include "../HeldTabRefs.h" // TestHeldTabRefs: PERSISTENCE.md §16 — the saved tabs a restore could not bring back
#include "../LaunchPresets.h" // CompiledClaudeLaunch: the plain launch a re-homed busy tab's start compiles (TestRestoreWakeResumeAgeBound)
// (Engine.h stays out of this unit: its `Agentmaster::Msg` namespace collides with the harness's `Msg` hook-message builder
// used above. The engine's held-session set is tested beside the other engine seams: tests_persistence.cpp,
// TestEngineHeldSessions.)
#include "../RestoreWake.h"

namespace
{
    /// <summary>A restored tab's record as the restore leaves it: live, dormant, ours, and flagged mid-turn.</summary>
    /// <param name="state">The state the record holds now.</param>
    /// <returns>The record (id "rw").</returns>
    SessionInfo RestoredDormant(SessionState state)
    {
        SessionInfo s = MakeSession(L"rw", state);
        s.live = true;
        s.started = false;
        s.external = false;
        s.midTurnAtRestore = true;
        return s;
    }

    /// <summary>
    /// Feed a PERSISTED record through the two restore seams the app applies to it — the sessions.json load (archived)
    /// and the restored launch (live, dormant) — exactly as TerminalPage does (RestoredMidTurnFlag BEFORE
    /// RestoredSessionState), then return the registry's record.
    /// </summary>
    /// <param name="reg">The registry to load into.</param>
    /// <param name="id">The session id.</param>
    /// <param name="persisted">The state sessions.json holds.</param>
    /// <param name="pinned">Whether the session is pinned (MESSAGING.md §5.3: the pin hold applies to a live Idle).</param>
    /// <returns>The record after the restored launch's Upsert.</returns>
    SessionInfo ThroughTheRestoreSeams(SessionRegistry& reg, const std::wstring& id, SessionState persisted, bool pinned)
    {
        SessionInfo s = MakeSession(id, persisted);
        s.pinned = pinned;
        // The sessions.json load (_RestoreClaudeSessions): archived, flag first, then the normalization.
        s.live = false;
        s.midTurnAtRestore = RestoredMidTurnFlag(s.state, s.midTurnAtRestore);
        s.state = RestoredSessionState(s.state);
        reg.Upsert(s);
        // The restored launch (_LaunchClaudeSession with `restored`): the same two calls on the loaded copy, then live.
        SessionInfo r = *reg.Get(id);
        r.midTurnAtRestore = RestoredMidTurnFlag(r.state, r.midTurnAtRestore);
        r.state = RestoredSessionState(r.state);
        r.live = true;
        r.started = false;
        reg.Upsert(r);
        return *reg.GetWithoutQueue(id);
    }

    void TestRestoreWakeWantsSession()
    {
        // ---- the truth table ----
        CHECK(RestoreWakeWantsSession(RestoredDormant(SessionState::Idle)), "wants: a dormant Idle that was mid-turn (a normalized Running / Error) is woken");
        CHECK(RestoreWakeWantsSession(RestoredDormant(SessionState::NeedsApproval)), "wants: a dormant NeedsApproval that was mid-turn is woken (its question died with its process)");
        CHECK(RestoreWakeWantsSession(RestoredDormant(SessionState::Error)), "wants: a dormant Error (the scanner's cut-off / API-error verdict) is woken");
        CHECK(!RestoreWakeWantsSession(RestoredDormant(SessionState::WaitingForInput)), "wants: an unpinned Waiting-for-you is a proved turn end - not woken");
        {
            auto s = RestoredDormant(SessionState::WaitingForInput);
            s.pinned = true;
            CHECK(RestoreWakeWantsSession(s), "wants: a PINNED Waiting-for-you with the flag is the pin hold's normalized Idle - woken");
        }
        CHECK(!RestoreWakeWantsSession(RestoredDormant(SessionState::Done)), "wants: Done is never woken");
        CHECK(!RestoreWakeWantsSession(RestoredDormant(SessionState::Running)), "wants: Running means a live process runs the turn somewhere - starting this tab would add a second writer");
        {
            auto s = RestoredDormant(SessionState::Idle);
            s.midTurnAtRestore = false;
            CHECK(!RestoreWakeWantsSession(s), "wants: an Idle that was at rest at the restart is not woken (the user's rule is the state AT THE RESTART)");
            s.state = SessionState::Error;
            CHECK(!RestoreWakeWantsSession(s), "wants: an Error that was NOT busy at the restart (a dismissed error the scanner re-derived) is not woken");
        }
        {
            auto s = RestoredDormant(SessionState::Idle);
            s.started = true;
            CHECK(!RestoreWakeWantsSession(s), "wants: a started tab (the focused one, or one the user opened) is running already");
        }
        {
            auto s = RestoredDormant(SessionState::Idle);
            s.live = false;
            CHECK(!RestoreWakeWantsSession(s), "wants: a closed (archived) session has no tab to wake");
        }
        {
            auto s = RestoredDormant(SessionState::Idle);
            s.external = true;
            CHECK(!RestoreWakeWantsSession(s), "wants: an external (adopted) session is not ours to start");
        }

        // ---- END TO END: the restore seams + the registry ----
        SessionRegistry reg;
        CHECK(RestoreWakeWantsSession(ThroughTheRestoreSeams(reg, L"rw-run", SessionState::Running, false)), "e2e: persisted Running -> Idle + the flag -> woken");
        CHECK(RestoreWakeWantsSession(ThroughTheRestoreSeams(reg, L"rw-na", SessionState::NeedsApproval, false)), "e2e: persisted NeedsApproval -> kept + the flag -> woken");
        CHECK(RestoreWakeWantsSession(ThroughTheRestoreSeams(reg, L"rw-err", SessionState::Error, false)), "e2e: persisted Error -> Idle + the flag -> woken");
        CHECK(!RestoreWakeWantsSession(ThroughTheRestoreSeams(reg, L"rw-idle", SessionState::Idle, false)), "e2e: persisted Idle -> not woken");
        CHECK(!RestoreWakeWantsSession(ThroughTheRestoreSeams(reg, L"rw-wait", SessionState::WaitingForInput, false)), "e2e: persisted Waiting-for-you -> not woken");
        CHECK(!RestoreWakeWantsSession(ThroughTheRestoreSeams(reg, L"rw-done", SessionState::Done, false)), "e2e: persisted Done -> not woken");
        {
            const auto pinnedRun = ThroughTheRestoreSeams(reg, L"rw-pin-run", SessionState::Running, true);
            CHECK(pinnedRun.state == SessionState::WaitingForInput, "e2e: (the pin hold turned the pinned record's normalized Idle into Waiting)");
            CHECK(RestoreWakeWantsSession(pinnedRun), "e2e: a PINNED persisted Running is still woken through the pin hold's Waiting");
            CHECK(!RestoreWakeWantsSession(ThroughTheRestoreSeams(reg, L"rw-pin-wait", SessionState::WaitingForInput, true)), "e2e: a pinned persisted Waiting-for-you (no flag) is not woken");
        }

        // The scanner's cut-off verdict keeps the want; a started tab and a real turn end it.
        HookMessage cut = Msg(L"rw-run", HookEvent::Notification);
        cut.turnCutOff = true;
        cut.ts = NowMsTest();
        cut.errorMessage = std::wstring{ kTurnCutOffErrorMessage };
        reg.OnHookEvent(cut);
        auto r = reg.GetWithoutQueue(L"rw-run");
        CHECK(r && r->state == SessionState::Error && RestoreWakeWantsSession(*r), "e2e: the scanner's cut-off synth (Error) keeps the flag - still woken");
        reg.SetStarted(L"rw-run", true);
        r = reg.GetWithoutQueue(L"rw-run");
        CHECK(r && !RestoreWakeWantsSession(*r), "e2e: once its tab started (opened by the user, or the wake itself) it is not woken again");
        reg.OnHookEvent(UPS(L"rw-err", L"continue"));
        r = reg.GetWithoutQueue(L"rw-err");
        CHECK(r && r->state == SessionState::Running && !r->midTurnAtRestore && !RestoreWakeWantsSession(*r), "e2e: a real turn (Running) spends the flag - no wake");
    }

    void TestRestoreWakeForegroundGate()
    {
        const int64_t restoredUnix = 1'700'000'000'000;
        const uint64_t restoredTick = 50'000;
        const auto fresh = [&]() {
            RestoreWakeWindowState st;
            st.restoredAtUnixMs = restoredUnix;
            st.restoredAtTickMs = restoredTick;
            st.lastTickMs = restoredTick;
            return st;
        };

        {
            auto st = fresh();
            const RestoreWakeForeground none{};
            const auto why = RestoreWakeForegroundStep(st, none, restoredTick + 250);
            CHECK(why && *why == RestoreWakeForegroundReason::NoTerminal && st.foregroundLaunched, "gate: no terminal (the Agent Manager page) -> launched at once");
            CHECK(!RestoreWakeForegroundStep(st, none, restoredTick + 500), "gate: the latch answers once - the barrier is told exactly once");
        }
        {
            auto st = fresh();
            RestoreWakeForeground shell{};
            shell.terminal = true;
            CHECK(!RestoreWakeForegroundStep(st, shell, restoredTick + 250), "gate: a terminal not started yet -> still launching");
            shell.started = true;
            const auto why = RestoreWakeForegroundStep(st, shell, restoredTick + 500);
            CHECK(why && *why == RestoreWakeForegroundReason::TerminalStarted, "gate: a started terminal without a Claude session (a shell, a Codex) -> launched");
        }
        {
            auto st = fresh();
            RestoreWakeForeground claude{};
            claude.terminal = true;
            claude.claudeSession = true;
            claude.started = true;
            claude.lastHookUnixMs = restoredUnix - 60'000; // its earlier life in this run (a window closed and reopened)
            CHECK(!RestoreWakeForegroundStep(st, claude, restoredTick + 1'000), "gate: a hook OLDER than the restore proves nothing about the claude this restore started");
            CHECK(st.startedSeenTickMs == restoredTick + 1'000, "gate: the first tick that saw it started is remembered (the hookless settle counts from it)");
            claude.lastHookUnixMs = restoredUnix + 2'500; // its SessionStart
            const auto why = RestoreWakeForegroundStep(st, claude, restoredTick + 3'000);
            CHECK(why && *why == RestoreWakeForegroundReason::ClaudeUp, "gate: a hook newer than the restore -> the claude is up");
        }
        {
            auto st = fresh();
            RestoreWakeForeground claude{};
            claude.terminal = true;
            claude.claudeSession = true;
            claude.started = true; // no hook ever (a re-forked fork's echo is dropped; a broken forwarder)
            CHECK(!RestoreWakeForegroundStep(st, claude, restoredTick + 2'000), "gate: a silent claude just started -> still launching");
            CHECK(!RestoreWakeForegroundStep(st, claude, restoredTick + 2'000 + kRestoreWakeHooklessSettleMs - 1), "gate: one ms short of the hookless settle -> still launching");
            const auto why = RestoreWakeForegroundStep(st, claude, restoredTick + 2'000 + kRestoreWakeHooklessSettleMs);
            CHECK(why && *why == RestoreWakeForegroundReason::ClaudeSilent, "gate: the hookless settle passed -> launched anyway");
        }
        {
            auto st = fresh();
            RestoreWakeForeground claude{};
            claude.terminal = true;
            claude.claudeSession = true; // never starts (the user switched away before its first layout)
            CHECK(!RestoreWakeForegroundStep(st, claude, restoredTick + kRestoreWakeForegroundCapMs - 1), "gate: a foreground that never starts holds until the cap");
            const auto why = RestoreWakeForegroundStep(st, claude, restoredTick + kRestoreWakeForegroundCapMs);
            CHECK(why && *why == RestoreWakeForegroundReason::TimedOut, "gate: the 90 s cap -> launched, so it cannot hold every window forever");
        }
        {
            auto st = fresh();
            RestoreWakeForeground claude{};
            claude.terminal = true;
            claude.claudeSession = true;
            claude.started = true;
            claude.lastHookUnixMs = restoredUnix; // a hook at the very instant of the restore counts
            const auto why = RestoreWakeForegroundStep(st, claude, restoredTick + 10);
            CHECK(why && *why == RestoreWakeForegroundReason::ClaudeUp, "gate: a hook stamped AT the restore instant counts (>=)");
        }
        // The texts never name a number, so a changed cap cannot leave a lying log line.
        for (const auto reason : { RestoreWakeForegroundReason::NoTerminal, RestoreWakeForegroundReason::TerminalStarted, RestoreWakeForegroundReason::ClaudeUp,
                                   RestoreWakeForegroundReason::ClaudeSilent, RestoreWakeForegroundReason::TimedOut })
        {
            const std::wstring text{ RestoreWakeForegroundReasonText(reason) };
            CHECK(!text.empty() && text.find_first_of(L"0123456789") == std::wstring::npos, "gate: each reason has a number-free text");
        }
    }

    void TestRestoreWakeWakeDecision()
    {
        RestoreWakeWindowState st;
        st.restoredAtTickMs = 10'000;
        st.lastTickMs = 10'000;
        uint64_t now = 10'000;
        // Punctual ticks build the streak; a late one resets it.
        for (int i = 0; i < 3; ++i)
        {
            now += kRestoreWakeTickMs;
            RestoreWakeNoteTick(st, now);
        }
        CHECK(st.punctualTicks == 3, "idle: three on-time ticks -> a streak of 3");
        now += kRestoreWakePunctualGapMs;
        RestoreWakeNoteTick(st, now);
        CHECK(st.punctualTicks == 0, "idle: a tick at the punctuality gap or later resets the streak (the UI thread was busy)");
        RestoreWakeNoteTick(st, now - 1);
        CHECK(st.punctualTicks == 0, "idle: a clock that went backwards counts as late");

        // Never before the own foreground launched, nor before the barrier released.
        for (int i = 0; i < kRestoreWakeIdleTicks; ++i)
        {
            now += kRestoreWakeTickMs;
            RestoreWakeNoteTick(st, now);
        }
        CHECK(!RestoreWakeDecideWake(st, now, true), "wake: never before this window's own foreground launched (even when released)");
        st.foregroundLaunched = true;
        CHECK(!RestoreWakeDecideWake(st, now, false), "wake: never before the barrier released (another window still launches its focused tab)");
        CHECK(st.releasedSeenTickMs == 0, "wake: the idle wait does not start before the release");
        const auto idle = RestoreWakeDecideWake(st, now, true);
        CHECK(idle && *idle == RestoreWakeWakeReason::UiIdle, "wake: released + an idle UI -> wake now");

        // A busy UI holds it, but only up to the idle wait's cap after the release was first seen.
        RestoreWakeWindowState busy;
        busy.foregroundLaunched = true;
        busy.lastTickMs = 0;
        uint64_t t = 100'000;
        RestoreWakeNoteTick(busy, t); // late (gap from 0): streak 0
        CHECK(!RestoreWakeDecideWake(busy, t, true) && busy.releasedSeenTickMs == t, "wake: released but busy -> wait; the release instant is stamped");
        CHECK(!RestoreWakeDecideWake(busy, t + kRestoreWakeIdleWaitCapMs - 1, true), "wake: busy, one ms short of the idle wait's cap -> wait");
        const auto forced = RestoreWakeDecideWake(busy, t + kRestoreWakeIdleWaitCapMs, true);
        CHECK(forced && *forced == RestoreWakeWakeReason::UiBusyTimedOut, "wake: the idle wait's cap -> wake anyway (the drip still paces it)");
        const std::wstring busyText{ RestoreWakeWakeReasonText(RestoreWakeWakeReason::UiBusyTimedOut) };
        CHECK(busyText.find_first_of(L"0123456789") == std::wstring::npos, "wake: the reason texts are number-free");
    }

    void TestRestoreWakeBarrier()
    {
        // ---- the pure verdict ----
        {
            std::vector<RestoreWakeEntry> none;
            CHECK(RestoreWakeReleaseVerdict(none, 1'000) == RestoreWakeRelease::None, "verdict: nothing waits -> None");
            std::vector<RestoreWakeEntry> one{ RestoreWakeEntry{ L"a", 1'000, true, true, false } };
            CHECK(RestoreWakeReleaseVerdict(one, 1'000) == RestoreWakeRelease::AllLaunched, "verdict: one ready window -> released");
            one[0].foregroundLaunched = false;
            CHECK(RestoreWakeReleaseVerdict(one, 1'000) == RestoreWakeRelease::None, "verdict: its foreground still launching -> wait");
            CHECK(RestoreWakeReleaseVerdict(one, 1'000 + kRestoreWakeBarrierCapMs) == RestoreWakeRelease::CapExpired, "verdict: the oldest waited the cap -> released anyway");
            one[0].released = true;
            CHECK(RestoreWakeReleaseVerdict(one, 1'000 + kRestoreWakeBarrierCapMs) == RestoreWakeRelease::None, "verdict: released entries no longer count");
            CHECK(RestoreWakeReleaseVerdict(one, 0) == RestoreWakeRelease::None, "verdict: (a clock before the entry is no cap)");
        }

        // ---- two windows reopened together ----
        {
            RestoreWakeBarrier b;
            b.Announce(L"A", 1'000);
            b.Announce(L"B", 1'000);
            b.Announce(L"A", 1'500); // idempotent
            CHECK(b.Counts().waiting == 2, "barrier: two announced windows wait (one entry each, Announce is idempotent)");
            b.Join(L"A", 2'000);
            b.NoteForegroundLaunched(L"A", 3'000);
            CHECK(!b.IsReleased(L"A", 3'000), "barrier: A is ready but B has not even restored -> A waits (B's focused tab comes first)");
            b.Join(L"B", 4'000);
            CHECK(!b.IsReleased(L"A", 4'000) && !b.IsReleased(L"B", 4'000), "barrier: B restored, its focused tab still launching -> both wait");
            const auto c = b.Counts();
            CHECK(c.waiting == 2 && c.joined == 2 && c.launched == 1, "barrier: the counts say 2 waiting, 2 restored, 1 launched");
            b.NoteForegroundLaunched(L"B", 5'000);
            CHECK(b.IsReleased(L"A", 5'000) && b.IsReleased(L"B", 5'000), "barrier: the last foreground launched -> EVERY window released at once");
            CHECK(b.LastRelease() == RestoreWakeRelease::AllLaunched, "barrier: the release names its reason (all launched)");
            CHECK(b.Counts().waiting == 0, "barrier: nothing waits after the release");
            b.Leave(L"A", 6'000);
            b.Leave(L"B", 6'000);
            b.Leave(L"B", 6'000); // a second leave is a no-op
            CHECK(b.IsReleased(L"A", 6'000), "barrier: an unknown key (it left) never waits");
        }

        // ---- a window that turns out to restore nothing leaves, and unblocks the rest ----
        {
            RestoreWakeBarrier b;
            b.Announce(L"A", 0);
            b.Announce(L"Gone", 0);
            b.Join(L"A", 100);
            b.NoteForegroundLaunched(L"A", 200);
            CHECK(!b.IsReleased(L"A", 200), "barrier: an announced window that has not restored holds the others");
            b.Leave(L"Gone", 300);
            CHECK(b.IsReleased(L"A", 300), "barrier: once it leaves (it restored nothing / closed), A is released");
        }

        // ---- the cap: a straggler that never restores ----
        {
            RestoreWakeBarrier b;
            b.Announce(L"A", 1'000);
            b.Announce(L"Stuck", 1'000);
            b.Join(L"A", 1'200);
            b.NoteForegroundLaunched(L"A", 1'300);
            CHECK(!b.IsReleased(L"A", 1'000 + kRestoreWakeBarrierCapMs - 1), "cap: one ms short of the cap -> A still waits for the straggler");
            CHECK(b.IsReleased(L"A", 1'000 + kRestoreWakeBarrierCapMs), "cap: the cap after the OLDEST waiting entry -> A released");
            CHECK(b.LastRelease() == RestoreWakeRelease::CapExpired, "cap: the release names its reason (the cap)");
            b.Join(L"Stuck", 1'000 + kRestoreWakeBarrierCapMs + 50);
            CHECK(b.IsReleased(L"Stuck", 1'000 + kRestoreWakeBarrierCapMs + 50), "cap: the straggler was released too - when it restores at last it waits only for its own focused tab");
        }

        // ---- rounds: a window reopened later does not wait for the earlier round, nor the earlier round for it ----
        {
            RestoreWakeBarrier b;
            b.Join(L"A", 0); // the one default window that front-pops a record: Join without Announce
            CHECK(b.Counts().waiting == 1 && b.Counts().joined == 1, "rounds: Join without Announce enters the barrier");
            b.NoteForegroundLaunched(L"A", 10);
            CHECK(b.IsReleased(L"A", 10), "rounds: a lone window is released once its own foreground launched");
            b.Announce(L"C", 20'000); // the "Reopen Windows (N)" button, much later; A has not left yet (waiting for an idle UI)
            CHECK(b.IsReleased(L"A", 20'000), "rounds: A stays released while the new round waits");
            CHECK(!b.IsReleased(L"C", 20'000), "rounds: C waits for its own restore");
            b.Join(L"C", 21'000);
            b.NoteForegroundLaunched(L"C", 22'000);
            CHECK(b.IsReleased(L"C", 22'000), "rounds: C is released by its own round");
        }

        // ---- empty keys are ignored ----
        {
            RestoreWakeBarrier b;
            b.Announce(L"", 0);
            b.Join(L"", 0);
            CHECK(b.Counts().waiting == 0, "barrier: an empty key never enters");
            CHECK(std::wstring{ RestoreWakeReleaseText(RestoreWakeRelease::CapExpired) }.find_first_of(L"0123456789") == std::wstring::npos, "barrier: the release texts are number-free");
        }

        // The process-wide instance is one object (the app's every window shares it).
        CHECK(&SharedRestoreWakeBarrier() == &SharedRestoreWakeBarrier(), "barrier: SharedRestoreWakeBarrier is one instance");
    }

    void TestRestoreWakePacer()
    {
        // ---- the pure rule ----
        CHECK(RestoreWakePacerAllows({}, 1'000), "pacer: no wake yet -> allowed");
        CHECK(!RestoreWakePacerAllows({ 1'000 }, 1'000 + kRestoreWakeSpacingMs - 1), "pacer: closer than the spacing to the previous wake -> not yet");
        CHECK(RestoreWakePacerAllows({ 1'000 }, 1'000 + kRestoreWakeSpacingMs), "pacer: the spacing passed -> allowed");
        const std::vector<uint64_t> fullBatch{ 0, 500, 1'000, 1'500 };
        CHECK(!RestoreWakePacerAllows(fullBatch, 2'000), "pacer: a full batch in the period -> not yet");
        CHECK(!RestoreWakePacerAllows(fullBatch, kRestoreWakeBatchPeriodMs - 1), "pacer: one ms before the first slot leaves the period -> not yet");
        CHECK(RestoreWakePacerAllows(fullBatch, kRestoreWakeBatchPeriodMs), "pacer: the first slot left the period -> allowed");
        CHECK(!RestoreWakePacerAllows({ 5'000 }, 4'000), "pacer: a slot stamped in the future is treated conservatively");

        // ---- the process-wide pacer reproduces the drip's timeline when slots are taken as soon as they open ----
        {
            RestoreWakePacer pacer;
            std::vector<uint64_t> taken;
            for (uint64_t t = 0; t <= 25'000 && taken.size() < 10; t += kRestoreWakeTickMs)
            {
                if (pacer.TryTake(t))
                {
                    taken.push_back(t);
                }
            }
            const std::vector<uint64_t> expected{ 0, 500, 1'000, 1'500, 10'000, 10'500, 11'000, 11'500, 20'000, 20'500 };
            CHECK(taken == expected, "pacer: 0 / 0.5 / 1 / 1.5 s, then 10 s ... - the Activate All drip's batches, on 250 ms ticks");
        }

        // ---- several windows ticking at once share ONE pace ----
        {
            RestoreWakePacer pacer;
            int granted = 0;
            for (uint64_t t = 0; t < 1'600; t += kRestoreWakeTickMs)
            {
                for (int window = 0; window < 4; ++window) // four windows released together, each ticking every 250 ms
                {
                    if (pacer.TryTake(t))
                    {
                        ++granted;
                    }
                }
            }
            CHECK(granted == static_cast<int>(kRestoreWakeBatchSize), "pacer: four windows released together still start only 4 claudes in the first 1.6 s, not 16");
        }
        CHECK(&SharedRestoreWakePacer() == &SharedRestoreWakePacer(), "pacer: SharedRestoreWakePacer is one instance");
    }

    /// <summary>
    /// The app start's fleet load as _RestoreClaudeSessions applies it to one saved record (TerminalPage.AgentSessions.cpp):
    /// archived, the "busy when Agentmaster went down" mark from the saved state OR the saved mark, folded into the cut-off flag,
    /// then the normalization. Mirrors the app's lines in their order, so a change there must change this too.
    /// </summary>
    /// <param name="saved">The record as the fleet store / sessions.json hands it to the load (SessionFromJson).</param>
    /// <returns>The record as the load Upserts it.</returns>
    SessionInfo AppStartLoad(SessionInfo saved)
    {
        saved.live = false;
        saved.external = false;
        saved.busyAtAppRestart = RestoredMidTurnFlag(saved.state, saved.busyAtAppRestart);
        saved.midTurnAtRestore = RestoredMidTurnFlag(saved.state, saved.midTurnAtRestore || saved.busyAtAppRestart);
        saved.state = RestoredSessionState(saved.state);
        return saved;
    }

    /// <summary>
    /// A reopened window's re-home of one loaded record: the load's Upsert, then the restored launch's two calls on the
    /// registry's copy (as ThroughTheRestoreSeams does), live and dormant.
    /// </summary>
    /// <param name="reg">The registry of this start.</param>
    /// <param name="loaded">The record AppStartLoad returned.</param>
    /// <returns>The registry's record after the restored launch's Upsert.</returns>
    SessionInfo RehomeDormant(SessionRegistry& reg, const SessionInfo& loaded)
    {
        reg.Upsert(loaded);
        SessionInfo r = *reg.Get(loaded.id);
        r.midTurnAtRestore = RestoredMidTurnFlag(r.state, r.midTurnAtRestore);
        r.state = RestoredSessionState(r.state);
        r.live = true;
        r.started = false;
        reg.Upsert(r);
        return *reg.GetWithoutQueue(loaded.id);
    }

    // PERSISTENCE.md §14 "A busy session no run started": a session busy when Agentmaster went down is still started by the
    // NEXT start's restore wake when the run in between never started it. The 2026-12-04 incident end to end: busy at the
    // 12:58 swap, 0.8.0.20's restore of its window never finished, and the 13:16 swap found it saved as Idle and left it dormant.
    void TestRestoreWakeAcrossRestarts()
    {
        // Start 1: the record was saved Running (a turn waiting on a background shell; recon-subagent held it Running).
        SessionRegistry reg1;
        const SessionInfo savedAtStop1 = SessionFromJson(ToJson(MakeSession(L"bw-a", SessionState::Running)));
        const auto r1 = RehomeDormant(reg1, AppStartLoad(savedAtStop1));
        CHECK(r1.state == SessionState::Idle && r1.busyAtAppRestart && r1.midTurnAtRestore && RestoreWakeWantsSession(r1),
              "across restarts: start 1 reads the saved Running as busy - marked, and the restore wake wants it");
        // The run never starts it. Whatever writes the record next saves it as the normalized Idle - and the mark.
        const json::Value doc1 = ToJson(r1);
        CHECK(doc1.StrAt(L"state") == ToString(SessionState::Idle), "across restarts: (the busy state saves as Idle: the fact the mark keeps)");
        CHECK(doc1.Find(L"busyAtAppRestart") != nullptr && doc1.BoolAt(L"busyAtAppRestart"), "across restarts: a busy session no run started saves the mark");
        CHECK(doc1.Find(L"midTurnAtRestore") == nullptr, "across restarts: the cut-off flag itself is still never saved");
        // Start 2 (12-04's 13:16 swap): still busy, so still woken - the incident.
        SessionRegistry reg2;
        const auto r2 = RehomeDormant(reg2, AppStartLoad(SessionFromJson(doc1)));
        CHECK(r2.state == SessionState::Idle && r2.busyAtAppRestart && r2.midTurnAtRestore && RestoreWakeWantsSession(r2),
              "across restarts: start 2 still wakes it although its record reads Idle");
        // A third start without a run in between keeps it too (the mark never decays by itself).
        {
            SessionRegistry reg2b;
            const auto r2b = RehomeDormant(reg2b, AppStartLoad(SessionFromJson(ToJson(r2))));
            CHECK(RestoreWakeWantsSession(r2b), "across restarts: a third start that also never ran it still wakes it");
        }
        // Its claude starts (the restore wake, or the user's visit): the mark is spent, the cut-off flag stays for the scanner.
        reg2.SetStarted(L"bw-a", true);
        const auto started = *reg2.GetWithoutQueue(L"bw-a");
        CHECK(!started.busyAtAppRestart, "across restarts: SetStarted(true) spends the mark");
        CHECK(started.midTurnAtRestore, "across restarts: (the cut-off flag stays until a turn runs - the scanner still needs it)");
        const json::Value doc2 = ToJson(started);
        CHECK(doc2.Find(L"busyAtAppRestart") == nullptr, "across restarts: a started session saves no mark");
        // Start 3: its claude ran and it was saved at rest (Idle, no mark): not woken again.
        SessionRegistry reg3;
        CHECK(!RestoreWakeWantsSession(RehomeDormant(reg3, AppStartLoad(SessionFromJson(doc2)))),
              "across restarts: once its claude came back, a saved Idle is not woken again");

        // The writer's own guard: a mark on a STARTED record (a start the registry did not see) is never saved.
        {
            auto s = r2;
            s.started = true;
            CHECK(ToJson(s).Find(L"busyAtAppRestart") == nullptr, "across restarts: a started record never saves the mark, even with it set");
        }
        // A PARK (Deactivate) is the user's: it neither sets nor brings back a mark, so the next start does not wake the tab.
        {
            SessionRegistry reg;
            SessionInfo s = MakeSession(L"bw-park", SessionState::Running);
            s.live = true;
            reg.Upsert(s);
            reg.SetStarted(L"bw-park", true);
            // The deactivate seam's normalization (TerminalPage.AgentSessions.cpp, _DeactivateManagedTab), mid-turn.
            reg.Update(L"bw-park", [](SessionInfo& p) {
                p.started = false;
                p.midTurnAtRestore = RestoredMidTurnFlag(p.state, p.midTurnAtRestore);
                p.state = RestoredSessionState(p.state);
            });
            const auto parked = *reg.GetWithoutQueue(L"bw-park");
            CHECK(parked.midTurnAtRestore && !parked.busyAtAppRestart, "across restarts: a mid-turn park sets the cut-off flag, never the mark");
            const json::Value doc = ToJson(parked);
            CHECK(doc.Find(L"busyAtAppRestart") == nullptr, "across restarts: a parked tab saves no mark");
            SessionRegistry next;
            CHECK(!RestoreWakeWantsSession(RehomeDormant(next, AppStartLoad(SessionFromJson(doc)))),
                  "across restarts: a tab parked mid-turn stays parked at the next app start");
        }
        // A session at rest at the stop is never marked: the saved record stays byte-unchanged.
        {
            const auto rest = AppStartLoad(SessionFromJson(ToJson(MakeSession(L"bw-rest", SessionState::WaitingForInput))));
            CHECK(!rest.busyAtAppRestart && ToJson(rest).Find(L"busyAtAppRestart") == nullptr, "across restarts: a session at rest at the stop carries no mark");
        }
        // Every busy state the restore wake counts marks it (Error and NeedsApproval too).
        CHECK(AppStartLoad(MakeSession(L"bw-err", SessionState::Error)).busyAtAppRestart, "across restarts: an Error at the stop is marked");
        CHECK(AppStartLoad(MakeSession(L"bw-na", SessionState::NeedsApproval)).busyAtAppRestart, "across restarts: a NeedsApproval at the stop is marked");
        CHECK(!AppStartLoad(MakeSession(L"bw-done", SessionState::Done)).busyAtAppRestart, "across restarts: a Done at the stop is not");
    }

    // PERSISTENCE.md §14 "Claude Code's age bound": a reopened window's tab busy when Agentmaster went down lifts Claude Code's
    // interrupted-turn age bound for its start (the owner's 5 days are counted from the LAST MESSAGE: d8fab464 asked its
    // questions 5.5 days before the restart that cut it, and no start since continued it) - and nothing else does.
    void TestRestoreWakeResumeAgeBound()
    {
        // The record a reopened window re-homes, busy at the stop (the app start's load marked it).
        const SessionInfo busy = AppStartLoad(MakeSession(L"age-busy", SessionState::Error));
        CHECK(busy.busyAtAppRestart, "age bound: (the app start's load marked the busy record)");
        CHECK(RestoreWakeLiftsResumeAgeBound(true, true, busy), "age bound: a re-homed busy tab resuming its own conversation lifts it");
        CHECK(!RestoreWakeLiftsResumeAgeBound(false, true, busy), "age bound: a resume the user asks for from the history (Sessions page, AI search, Telegram) keeps the owner's bound");
        CHECK(!RestoreWakeLiftsResumeAgeBound(true, false, busy), "age bound: a fork, a re-fork or an attach (not its own conversation resumed) keeps it");
        {
            auto ext = busy;
            ext.external = true;
            CHECK(!RestoreWakeLiftsResumeAgeBound(true, true, ext), "age bound: an external (adopted) session is not ours to continue");
        }
        // At rest at the stop: no mark, no lift.
        CHECK(!RestoreWakeLiftsResumeAgeBound(true, true, AppStartLoad(MakeSession(L"age-rest", SessionState::WaitingForInput))),
              "age bound: a tab at rest when Agentmaster went down keeps the bound");
        // Once its claude started, the mark is spent: a later re-home (Reopen Windows of that window) keeps the bound.
        {
            SessionRegistry reg;
            const auto rehomed = RehomeDormant(reg, busy);
            CHECK(RestoreWakeLiftsResumeAgeBound(true, true, rehomed), "age bound: (the re-homed dormant record still carries the mark)");
            reg.SetStarted(L"age-busy", true);
            CHECK(!RestoreWakeLiftsResumeAgeBound(true, true, *reg.GetWithoutQueue(L"age-busy")), "age bound: a session whose claude started since keeps the bound");
        }
        // A tab parked mid-turn (Deactivate) never carries the mark: its turn does not continue by itself at the next start.
        {
            SessionInfo parked = MakeSession(L"age-park", SessionState::Running);
            parked.midTurnAtRestore = RestoredMidTurnFlag(parked.state, parked.midTurnAtRestore);
            parked.state = RestoredSessionState(parked.state);
            CHECK(parked.midTurnAtRestore && !RestoreWakeLiftsResumeAgeBound(true, true, AppStartLoad(SessionFromJson(ToJson(parked)))),
                  "age bound: a tab parked mid-turn keeps the bound at the next start");
        }

        // The value: no practical bound for both of the variable's uses, well past the owner's 5 days and Claude Code's 30-day flag ceiling.
        const long long lifted = std::stoll(std::wstring{ kRestoreWakeResumeMaxAgeMs });
        CHECK(lifted == 315'360'000'000LL, "age bound: the lifted value is ten years in ms");
        CHECK(lifted > 432'000'000LL && lifted > 2'592'000'000LL, "age bound: it is past the owner's 5 days and Claude Code's 30-day flag ceiling");
        CHECK(kResumeInterruptedTurnMaxAgeEnv == std::wstring_view{ L"CLAUDE_CODE_RESUME_INTERRUPTED_TURN_MAX_AGE_MS" }, "age bound: Claude Code's variable, spelled exactly");

        // What the launch carries: a PLAIN compiled launch adds no argument (so only the settings file changes), and the
        // settings document holds the hooks object plus the env block with the variable.
        CompiledClaudeLaunch plain;
        CHECK(RenderLaunchExtraArgs(plain).empty(), "age bound: a plain compiled launch renders no extra arguments");
        plain.settingsEnv.emplace_back(std::wstring{ kResumeInterruptedTurnMaxAgeEnv }, std::wstring{ kRestoreWakeResumeMaxAgeMs });
        const std::wstring doc = BuildLaunchSettingsJson(L"{\n  \"hooks\": {}\n}\n", plain.settingsEnv);
        CHECK(doc.find(L"\"hooks\": {}") != std::wstring::npos && doc.find(L"\"env\": {") != std::wstring::npos &&
                  doc.find(L"\"CLAUDE_CODE_RESUME_INTERRUPTED_TURN_MAX_AGE_MS\": \"315360000000\"") != std::wstring::npos,
              "age bound: the launch settings file carries the hooks and the lifted bound in its env");
        const auto parsed = json::Parse(doc);
        CHECK(parsed.has_value() && parsed->Find(L"env") != nullptr && parsed->Find(L"env")->StrAt(L"CLAUDE_CODE_RESUME_INTERRUPTED_TURN_MAX_AGE_MS") == L"315360000000",
              "age bound: and it is valid JSON Claude Code reads the value from");
    }
}

void TestRestoreWake()
{
    TestRestoreWakeWantsSession();
    TestRestoreWakeForegroundGate();
    TestRestoreWakeWakeDecision();
    TestRestoreWakeBarrier();
    TestRestoreWakePacer();
    TestRestoreWakeAcrossRestarts(); // PERSISTENCE.md §14 "A busy session no run started"
    TestRestoreWakeResumeAgeBound(); // PERSISTENCE.md §14 "Claude Code's age bound"
}

// ===== HELD TAB REFS (PERSISTENCE.md §16) ===============================================================================
//
// The owner's question of 2026-10-28 ("is there ANY other chance we will EVER override accidentally those files") found that
// a window record is rebuilt from the live strip at every save, so a saved tab a reopened window could not bring back —
// Claude Code not found at that start, a preset whose key is missing, a pane that failed — vanished from the workspace at the
// next save, a window that brought back nothing deleted its record as "Manager-only", and the Telegram bot deleted those
// sessions' topics. These checks pin the pure half (HeldTabRefs.h) and the engine's held set the bot reads.

void TestHeldTabRefs()
{
    std::wprintf(L"Held tab refs (PERSISTENCE.md 16: a saved tab a restore could not bring back stays in the record):\n");
    using Agentmaster::HeldTabRef;
    using Agentmaster::RestoreRefOutcome;
    using Agentmaster::TabEntry;
    using Agentmaster::TabKind;

    // ---- which refs a restore holds ----
    {
        using Agentmaster::ShouldHoldRestoreRef;
        CHECK(ShouldHoldRestoreRef(RestoreRefOutcome::LaunchRefused, true) && ShouldHoldRestoreRef(RestoreRefOutcome::LaunchRefused, false),
              "hold: a launch that made no tab (Claude Code not found, a preset that cannot launch, a pane failure) is held, fleet loaded or not");
        CHECK(ShouldHoldRestoreRef(RestoreRefOutcome::ShellUnreadable, true), "hold: a shell tab whose saved actions do not parse is held");
        CHECK(ShouldHoldRestoreRef(RestoreRefOutcome::UnknownSession, false), "hold: an unknown session is held when sessions.json could not be used at this start");
        CHECK(!ShouldHoldRestoreRef(RestoreRefOutcome::UnknownSession, true), "hold: ...and let go when it could (then the session is really gone)");
        CHECK(!ShouldHoldRestoreRef(RestoreRefOutcome::Restored, false) && !ShouldHoldRestoreRef(RestoreRefOutcome::HostedHere, false) &&
                  !ShouldHoldRestoreRef(RestoreRefOutcome::LiveElsewhere, false) && !ShouldHoldRestoreRef(RestoreRefOutcome::ShellEmpty, false),
              "hold: a restored tab, a duplicate ref, a session another window hosts and an empty shell ref are never held");
        bool words = true;
        // PRESSURE_POINTS.md item 5: a ref the sliced restore has not made yet is held whatever the fleet load said.
        CHECK(ShouldHoldRestoreRef(RestoreRefOutcome::Pending, true) && ShouldHoldRestoreRef(RestoreRefOutcome::Pending, false),
              "hold: a managed tab the sliced restore has not made yet is held (a save mid-restore keeps it)");
        for (const auto o : { RestoreRefOutcome::Restored, RestoreRefOutcome::HostedHere, RestoreRefOutcome::LiveElsewhere, RestoreRefOutcome::UnknownSession,
                              RestoreRefOutcome::LaunchRefused, RestoreRefOutcome::ShellUnreadable, RestoreRefOutcome::ShellEmpty, RestoreRefOutcome::Pending })
        {
            const wchar_t* w = Agentmaster::RestoreRefOutcomeWord(o);
            words = words && w && *w;
        }
        CHECK(words, "hold: every outcome has a log word");
    }

    // ---- PRESSURE_POINTS.md item 5: where the sliced restore inserts each tab ----
    {
        using Made = std::vector<std::optional<uint32_t>>;
        // The page passes a lazy lookup; the test reads a vector through the same shape (out of range = not made).
        const auto RestoreInsertIndex = [](const Made& made, size_t recordIndex) {
            return Agentmaster::RestoreInsertIndex(recordIndex, [&made](size_t j) { return j < made.size() ? made[j] : std::nullopt; });
        };
        // Simulate a whole restore: record [A B F C D] with F focused (made first), shells S1 S2 appended at batch time,
        // the rest made in record order. Each step reads the strip as it is, as the page does.
        std::vector<std::wstring> strip{ L"F", L"S1", L"S2" };
        const std::vector<std::wstring> record{ L"A", L"B", L"F", L"C", L"D" };
        const auto indexesOf = [&](void) {
            Made made(record.size());
            for (size_t r = 0; r < record.size(); ++r)
            {
                const auto it = std::find(strip.begin(), strip.end(), record[r]);
                if (it != strip.end())
                {
                    made[r] = static_cast<uint32_t>(it - strip.begin());
                }
            }
            return made;
        };
        for (const size_t r : { size_t{ 0 }, size_t{ 1 }, size_t{ 3 }, size_t{ 4 } })
        {
            const auto at = RestoreInsertIndex(indexesOf(), r);
            strip.insert(strip.begin() + at, record[r]);
        }
        CHECK((strip == std::vector<std::wstring>{ L"A", L"B", L"F", L"C", L"D", L"S1", L"S2" }),
              "restore order: the focused tab made first, the rest inserted one by one, rebuilds the record's order ahead of the shells");
        CHECK(RestoreInsertIndex(Made(3), 2) == 0, "restore order: no earlier tab made yet -> the front of the strip");
        CHECK(RestoreInsertIndex(Made{ 4, std::nullopt, std::nullopt }, 2) == 5, "restore order: after the nearest earlier made tab, wherever it is now");
        CHECK(RestoreInsertIndex(Made{ 1, 7 }, 9) == 8, "restore order: an index past the vector reads only what exists");
        CHECK(RestoreInsertIndex(Made{}, 0) == 0, "restore order: an empty record");
    }

    // The tab refs the cases below build: a Claude tab, a Codex tab, a shell tab (its actions stand for its blob).
    const auto claude = [](const wchar_t* id) {
        TabEntry t;
        t.kind = TabKind::Claude;
        t.sessionId = id;
        return t;
    };
    const auto codex = [](const wchar_t* id) {
        TabEntry t;
        t.kind = TabKind::Codex;
        t.sessionId = id;
        return t;
    };
    const auto shell = [](const wchar_t* actions) {
        TabEntry t;
        t.kind = TabKind::Other;
        t.actionsJson = actions;
        return t;
    };
    // A record's tabs as one line: "A,B,sh:S1," — the order the next start re-homes them in.
    const auto line = [](const std::vector<TabEntry>& tabs) {
        std::wstring s;
        for (const auto& t : tabs)
        {
            s += (t.kind == TabKind::Other ? (L"sh:" + t.actionsJson) : t.sessionId) + L",";
        }
        return s;
    };

    // ---- a save puts the held refs back ----
    {
        // The record was [A, B, S1, C, D]. The restore made A and C, replayed S1 (shells land after the managed tabs) and held
        // B (record index 1) and D (index 4).
        std::vector<HeldTabRef> held{ HeldTabRef{ 1, claude(L"B"), RestoreRefOutcome::LaunchRefused }, HeldTabRef{ 4, codex(L"D"), RestoreRefOutcome::LaunchRefused } };
        std::vector<TabEntry> captured{ claude(L"A"), claude(L"C"), shell(L"S1") };
        int selected = 2; // the focused shell, S1
        const bool changed = Agentmaster::MergeHeldTabRefs(captured, held, {}, selected);
        CHECK(!changed && held.size() == 2, "merge: nothing resolved -> the held set is unchanged (nothing to re-publish)");
        CHECK(line(captured) == L"A,B,C,sh:S1,D,", "merge: each held ref goes back at its old index, clamped to the strip's end");
        CHECK(selected == 3 && captured[3].actionsJson == L"S1", "merge: the focused shell's index follows the refs inserted before it");
        // The next save rebuilds the capture from the strip again: the held refs ride EVERY save, not just the first.
        std::vector<TabEntry> next{ claude(L"A"), claude(L"C"), shell(L"S1") };
        int unset = -1;
        Agentmaster::MergeHeldTabRefs(next, held, {}, unset);
        CHECK(line(next) == L"A,B,C,sh:S1,D," && unset == -1, "merge: every save puts them back; an unset focus stays unset");
    }
    {
        // B came back (resumed here, or another window hosts it now): it is let go for good; D and the unreadable shell stay.
        std::vector<HeldTabRef> held{ HeldTabRef{ 1, claude(L"B"), RestoreRefOutcome::LaunchRefused }, HeldTabRef{ 4, codex(L"D"), RestoreRefOutcome::LaunchRefused },
                                      HeldTabRef{ 5, shell(L"S2"), RestoreRefOutcome::ShellUnreadable } };
        std::vector<TabEntry> captured{ claude(L"A"), claude(L"B"), claude(L"C") };
        int selected = -1;
        const bool changed = Agentmaster::MergeHeldTabRefs(captured, held, [](const TabEntry& t) { return t.sessionId == L"B"; }, selected);
        CHECK(changed && held.size() == 2 && held[0].entry.sessionId == L"D" && held[1].entry.actionsJson == L"S2",
              "merge: a held ref whose tab exists again leaves the held set (reported, so the engine is told)");
        CHECK(line(captured) == L"A,B,C,D,sh:S2,", "merge: ...and is not inserted a second time beside its live tab; the others still are");
    }
    {
        // A start without Claude Code: no Claude tab could be made, so the strip is empty and the record IS the held refs.
        std::vector<HeldTabRef> held{ HeldTabRef{ 0, claude(L"A"), RestoreRefOutcome::LaunchRefused }, HeldTabRef{ 1, claude(L"B"), RestoreRefOutcome::LaunchRefused },
                                      HeldTabRef{ 2, codex(L"C"), RestoreRefOutcome::LaunchRefused } };
        std::vector<TabEntry> captured;
        int selected = -1;
        Agentmaster::MergeHeldTabRefs(captured, held, {}, selected);
        CHECK(line(captured) == L"A,B,C,", "merge: a window whose restore made no tab saves every held ref, in record order - never an empty record");
    }

    // ---- the session ids the engine publishes for the bot ----
    {
        const std::vector<HeldTabRef> held{ HeldTabRef{ 0, claude(L"A"), RestoreRefOutcome::LaunchRefused }, HeldTabRef{ 1, shell(L"S"), RestoreRefOutcome::ShellUnreadable },
                                            HeldTabRef{ 2, codex(L"D"), RestoreRefOutcome::LaunchRefused }, HeldTabRef{ 3, claude(L"A"), RestoreRefOutcome::LaunchRefused },
                                            HeldTabRef{ 4, claude(L""), RestoreRefOutcome::LaunchRefused } };
        CHECK((Agentmaster::HeldSessionIds(held) == std::vector<std::wstring>{ L"A", L"D" }),
              "ids: the Claude and Codex sessions, each once, in hold order; shells and empty ids left out");
    }
}
