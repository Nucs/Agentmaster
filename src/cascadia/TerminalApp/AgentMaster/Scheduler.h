// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the Autorunner scheduler (DESIGN §10, HOOKS.md tryAdvance). It advances a
// session's Auto Testing when the session reaches turn-complete (a clean Stop ->
// WaitingForInput, surfaced via SessionRegistry's advance seam), honoring the correctness
// rules and backstops.
//
// The decision is a PURE function (DecideAdvance) so every branch is unit-testable without
// threads or wall-clock. The Scheduler wraps it with its own worker thread (so throttle
// sleeps never block the hooks bridge), the inject, and the global pause/backstops.

#pragma once

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional> // GlobalPauseObserver
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "SessionModels.h"

namespace Agentmaster
{
    class SessionRegistry;

    // Per-item opt-out of the question-guard: a queued prompt whose guardPattern equals this
    // is allowed to fire even when the agent's last message was a question.
    inline constexpr std::wstring_view kAnswersQuestionOk = L"answers-a-question:ok";

    // After injecting a prompt the session lingers Idle/WaitingForInput for a beat until
    // Claude's UserPromptSubmit moves it to Running. DecideAdvance refuses to fire another
    // prompt while a Flight prompt is Sent-but-not-yet-acknowledged — so a change-driven
    // advance (the observer trigger that lets idle plans START) can't drain the whole queue.
    //
    // Agentmaster (DELIVERY.md §9): the guard is EVIDENCE-released, no longer a naked 4s window.
    // The old expiry meant "a lost echo shouldn't stall the plan", but 4s is routinely beaten by
    // real forwarder latency — the 07:27 incident's #6 fired 9s after #5 exactly because the
    // guard had lapsed while the delivery was still being accepted, stacking the next prompt on
    // top. Now the guard holds until the TURN visibly started — the echo consumed (`echoed`, fed
    // by the push hook OR the scanner's pull consume, DELIVERY_PLAN.md R1/R2), or a newer
    // prompt-carrying UserPromptSubmit stamped turns.lastPromptUnixMs past the send (an echo the
    // fold couldn't match still proves the pickup; an EMPTY phantom twin no longer stamps — R3).
    // The former raw transcript-advance release is GONE (R2): a still-running PREVIOUS turn also
    // writes the transcript, so "the file grew past sentAt" never proved OUR prompt started — it
    // is exactly how the watchdog drained instead of rescuing the lost `#6`. This cap is only the
    // lost-evidence belt: it sits ABOVE the Enter-retry watchdog's give-up horizon (20 s after its
    // last press at the latest — kEnterRetryLateReportMs —, and each press restarts this cap, which
    // runs from the send stamp), which resolves a truly-dead send to Failed (and pauses the
    // autorunner) before the cap — so in practice the cap only ever releases a session whose
    // watchdog could not run (no injector mid-rebind, or draft-guarded presses; the lost-send
    // verdict below then owns the terminal resolution).
    inline constexpr int64_t kPickupGuardMaxMs = 30000;

    // Agentmaster (the ea1dc3dd double-send, 2026-08-15 — MINIMUM SEND SPACING): never two AUTOMATIC
    // injections into one session closer than this, measured from OUR OWN registry-clock stamps
    // (QueuedPrompt::sentAtUnixMs / injectedAtUnixMs, stamped NowMs at the mark/deliver seams) —
    // deliberately NEVER from any wire-derived time. The incident this closes: prompt #1 delivered
    // 11:12:04.159 + its UserPromptSubmit echo consumed 04.692 (pickup guard legitimately released —
    // the turn HAD started), then a DUPLICATE delivery of the ALREADY-PROCESSED previous Stop arrived
    // 04.729 with its trailing wire ts lost to truncation — and ts==0 DISABLES both of
    // NextSessionStateOrdered's ordering defenses (the stale check AND the kMinRealTurnSpanMs floor,
    // HookEvents.h — both are gated on `ts != 0 && lastPromptUnixMs != 0`), so a 37ms "turn-complete"
    // flipped the state WaitingForInput and the advance delivered prompt #2 into the RUNNING turn
    // 2.6s after #1 (claude queued it as type-ahead, the user's box-clear then orphaned it,
    // enter-retry gave up, the plan derailed). The HooksBridge now stamps ARRIVAL time on a ts==0
    // parse (the root fix), and THIS spacing is the wire-independent belt: every status-correction
    // lane that would catch a bogus at-rest state (the scanner's recon-run pass ~2.5s cadence, the
    // presence heartbeat ~2s, the push/pull echo consume) needs only seconds, so 20s of spacing
    // outlasts them all — a status race can cost a DELAYED send now, never a DOUBLE send. The hold
    // is TIMED (AdvancePlan::retryAfterMs → the scheduler's deferred re-advance), so a spaced plan
    // self-resumes with no external notify needed.
    inline constexpr int64_t kMinSendSpacingMs = 20000;

    // Agentmaster (the STATE SETTLE hold — DELIVERY.md §16): an automatic send waits until the session
    // has HELD a sendable status (Idle / WaitingForInput, open, launched) for this long. The window is
    // counted from the LATER of the session's last status change (SessionInfo::stateChangedAtUnixMs —
    // the status itself, or the session going open/archived or launched/dormant) and the moment the
    // prompt was queued (QueuedPrompt::queuedAtUnixMs), and ANY further status change restarts it — so
    // the hold postpones itself until the status stabilizes. Why: a session's status flaps for reasons
    // the push hooks and the pull reconcilers each see only half of — a subagent or teammate that
    // outlives the turn, an auto-compaction (PreCompact/PostCompact), a retried API call, the scanner's
    // recon-stop landing a beat before recon-run/recon-subagent re-light Running, a resumed tab's first
    // seconds — and every one of those "ready" moments used to be an instant auto-send into a session
    // that was about to be busy again (the turn-complete seam fires the advance the moment Waiting
    // lands). Measured from the registry's OWN clock (never a wire ts — the kMinSendSpacingMs lesson).
    // TIMED: DecideAdvance returns the remaining time as AdvancePlan::retryAfterMs, so a held plan
    // re-decides on its own when the window ends (no other notify needed) and simply re-schedules if a
    // change moved the anchor meanwhile. Applies to the automatic path only — Send-now is the human's
    // explicit send and bypasses DecideAdvance. The Scheduler's configured value
    // (Scheduler::SetStateSettleMs) is what DecideAdvance is handed; this constant is its default.
    inline constexpr int64_t kStateSettleMs = 40000;

    // Agentmaster (MESSAGING.md §21.6): the settle window of a REMOTE prompt — a message the user typed in the
    // session's Telegram topic (QueuedPrompt::remoteSource). It is the user's own message, like a Send now, so the
    // 40 s that protects the runner's PLANNED prompts from a momentary "ready" would only make the phone wait: a
    // message into a parked tab waited 40 s after its claude started, and 40 s after it was queued into a session
    // that sat waiting anyway. 5 s still rides out a resumed tab's start-up flaps; the input-box gate (a NoBox read
    // while claude draws its UI) and the ready-state gate hold the rest.
    inline constexpr int64_t kRemotePromptSettleMs = 5000;

    // Agentmaster (the STATE SETTLE hold — DELIVERY.md §16): how much longer the settle hold keeps
    // `prompt` from being typed into `s`; 0 == it may go now. The anchor is the LATER of the session's
    // last status change and the prompt's queue time (both registry-stamped); an unstamped anchor (0 on
    // both — a hand-built record, an old test) holds nothing, and a FUTURE anchor (the system clock
    // stepped backwards) reads as settled rather than holding until the clock catches up — fail-open,
    // the send-spacing idiom, because a backward clock step must never park a plan for its whole size.
    // A REMOTE prompt's window is at most kRemotePromptSettleMs. Shared by DecideAdvance and the
    // per-tab overlay's "settling" cue, so the two can never disagree about whether the queue is
    // settling. PURE.
    //   s         — the session snapshot.
    //   prompt    — the prompt DecideAdvance would fire next (the first Pending one).
    //   nowUnixMs — the current time (system-clock ms).
    //   settleMs  — the window (kStateSettleMs by default; <= 0 disables the hold).
    //   returns   — milliseconds left in the window, or 0.
    inline int64_t StateSettleRemainingMs(const SessionInfo& s, const QueuedPrompt& prompt, int64_t nowUnixMs, int64_t settleMs = kStateSettleMs) noexcept
    {
        if (settleMs <= 0)
        {
            return 0; // hold disabled
        }
        // MESSAGING.md §21.57.8: only a FRESH remote prompt has the short window — a LEFT-OVER one (its session was closed or
        // deactivated while it waited) is a runner prompt now and waits out the full settle like the runner's own.
        if (IsFreshRemotePrompt(prompt) && settleMs > kRemotePromptSettleMs)
        {
            settleMs = kRemotePromptSettleMs; // the user's own message from the phone (see kRemotePromptSettleMs)
        }
        const int64_t anchor = s.stateChangedAtUnixMs > prompt.queuedAtUnixMs ? s.stateChangedAtUnixMs : prompt.queuedAtUnixMs;
        if (anchor == 0)
        {
            return 0; // nothing stamped — nothing to settle against
        }
        const int64_t since = nowUnixMs - anchor;
        if (since < 0)
        {
            return 0; // a future anchor (backward clock step): fail open, never a hold the size of the step
        }
        return since < settleMs ? settleMs - since : 0;
    }

    // Enter-retry (the "the TUI ate my Enter" backstop). The ConPTY can deliver an injected
    // `prompt + CR` faster than Claude's Ink UI initializes its input handler, so the submit Enter
    // is absorbed as a NEWLINE instead of sending — the prompt sits typed-but-not-submitted and the
    // turn never starts (no UserPromptSubmit, no transcript write, state stuck Idle/WaitingForInput).
    // The scheduler watches every just-sent Flight prompt; if the turn has not started within
    // kEnterRetryFirstMs (then kEnterRetryIntervalMs for later presses) it re-presses a LONE Enter
    // (never the text again — that would duplicate it), up to kEnterRetryMax extra presses, then gives
    // up: the prompt is marked Failed and the session's autorunner is PAUSED (it never landed — don't
    // strand a phantom Sent nor advance past a broken step; the user Send-nows / re-arms). kEnterRetry-
    // PollMs is how often the worker re-checks while a send awaits pickup. (The former
    // kEnterRetryActivityMarginMs transcript-advance "it started" signal is GONE — DELIVERY_PLAN.md
    // R2: a still-running PREVIOUS turn also advances the transcript, so it drained the watch in
    // exactly the shape that needed rescuing; started-ness now keys on `echoed` — push or pull —
    // and on the state leaving the ready set.)
    inline constexpr int64_t kEnterRetryFirstMs = 3000; // first re-press fires fast — rescue the common eaten-CR case without a long stall
    inline constexpr int64_t kEnterRetryIntervalMs = 6000; // subsequent re-presses: slower (the turn may be genuinely starting)
    inline constexpr uint32_t kEnterRetryMax = 3; // never re-press Enter more than this many times
    // DELIVERY.md §22: how long after the LAST press the watch still waits for the report of a prompt the box no longer shows,
    // before it gives the prompt up: 35 s after the send in all, where the slowest hook measured came after 17 s. ⚠ Shorter, a
    // slow PC turns a delivered prompt into a Failed one and the runner goes to Paused; as long as the pickup guard
    // (kPickupGuardMaxMs, above) or longer, the next queued prompt could be sent before this one is judged.
    inline constexpr int64_t kEnterRetryLateReportMs = 20000;
    inline constexpr int64_t kEnterRetryPollMs = 1000; // worker re-check cadence while a send awaits pickup
    static_assert(kEnterRetryLateReportMs + kEnterRetryPollMs < kPickupGuardMaxMs, "the watch must judge a lost prompt before the pickup guard lets the next one go");

    // Agentmaster (DELIVERY_PLAN.md R1 — the LOST-SEND verdict's settle): a Sent Autorun prompt with
    // NO echo (push hook or the scanner's pull consume) this long after its send, on a session AT
    // REST with the delivery gate closed, provably never became a message — the transcript would
    // have shown its user line by now and the pull consume would have marked it. >= the push echo
    // window (SessionRegistry's kEchoWindowMs, 15s), so a slow hook echo can never be beaten to the
    // verdict; and because every Enter-retry press REFRESHES sentAtUnixMs, the verdict structurally
    // waits out an active watchdog ladder (it can only fire once the presses stopped — gave up
    // [already Failed, verdict moot], draft-blocked, or uncontrollable). The recorded gap this
    // closes (DELIVERY.md §9/§10): prompt `#6` pasted into a running turn was consumed by an
    // AskUserQuestion dialog's rendering, never became a message, and sat terminally `Sent` —
    // indistinguishable from a success until a human diffed the transcript.
    inline constexpr int64_t kLostSendSettleMs = 15000;

    // What DecideAdvance tells the scheduler to do for one session. (A fourth action, AwaitConfirm —
    // "arm the next prompt for a one-click confirm" — went away with the SemiAuto mode on 2026-10-09:
    // a session is now either paused or automatic, see AutorunnerMode.)
    enum class AdvanceAction
    {
        None, // nothing to do (see reason)
        Send, // auto-send queue[promptIndex] (the Auto mode — AutorunnerMode::Full)
        Hold, // LEGACY — no longer produced. A pending question / "needs you" state now leaves the
              // prompt Pending (treated like a Running mid-turn: stay queued, wait for a status
              // change), NOT parked in a separate Held status. Kept only so _process can still
              // rehabilitate Held prompts persisted by older builds. See the question-guard below.
        PlanDone, // no Pending prompts remain
    };

    struct AdvancePlan
    {
        AdvanceAction action{ AdvanceAction::None };
        size_t promptIndex{ 0 };
        std::wstring reason;
        // Non-zero ONLY when action==None is a TIMED hold (the STATE SETTLE window or the minimum send
        // spacing) — how long until the hold self-releases. The scheduler schedules a deferred
        // re-advance for it: unlike every other None reason, a timed hold has NO external re-trigger of
        // its own (a quiet session may see no registry notify for minutes — OnObserved fires on changes
        // only).
        int64_t retryAfterMs{ 0 };
    };

    // PURE decision (DESIGN §10 "the loop" + the three-states table): may the Tests Autorunner type the
    // next queued prompt into this session RIGHT NOW? This is the ONE rule every advance trigger goes
    // through — the Stop seam, an observed change (Scheduler::OnObserved) and a timed re-check — so a
    // gate that lives only in a trigger is a hole (the dormant-tab send below was exactly that).
    // Inputs are explicit so tests pass deterministic values:
    //   s                    — the session snapshot the decision is made from (never mutated).
    //   nowUnixMs            — current time (system-clock ms).
    //   lastHumanInputUnixMs — when the human last typed into this session (0 if never; no code
    //                          feeds it today, so the pause-on-human-input gate never fires).
    //   globalPause          — the scheduler's global Pause-all backstop.
    //   stateSettleMs        — the STATE SETTLE window (kStateSettleMs by default — the Scheduler
    //                          passes its configured value; <= 0 disables the hold).
    //   returns              — the plan: Send (with promptIndex), PlanDone, or None with the reason
    //                          the queue did not move (a FIXED literal, so the [advance-skip]
    //                          change-dedup can compare it); retryAfterMs is set for a timed hold.
    //   throws               — std::bad_alloc only (the reason strings are literals).
    // Encodes, in order: global pause; mode Off (the session is paused); the session is not open, or
    // its tab is DORMANT (its claude never started); not-ready (only Idle or WaitingForInput are
    // ready — see below); pause-on-human-input; maxAutoSends; the delivery gate; the box state;
    // awaiting-injection-pickup guard; (no Pending => PlanDone); a first waiting prompt that is a voice
    // note still being transcribed (MESSAGING.md §21.65: hold, nothing behind it goes first); Manual-gate skip; question-guard
    // (None — the prompt stays queued and waits, exactly like a Running mid-turn); the STATE
    // SETTLE hold (kStateSettleMs — a TIMED hold, retryAfterMs set); minimum SEND SPACING
    // (kMinSendSpacingMs — a TIMED hold, retryAfterMs set); otherwise Send.
    // Agentmaster (MESSAGING.md §7.1 / D30): is the NEXT prompt the queue would send a REMOTE one — a message
    // the user typed in the session's Telegram topic (QueuedPrompt::remoteSource)? Such a prompt is the user's
    // own message, like a Send now: it goes out whatever the runner's mode, past Pause all and past the
    // maxAutoSends budget. The other gates (the open + started test, the ready states, the delivery gate, the
    // box state, the pickup guard, the settle hold — shortened to kRemotePromptSettleMs for it — and the
    // spacing) still apply — they protect the session, not the runner's budget. PURE; shared by DecideAdvance
    // and the scheduler's idle-start trigger.
    // MESSAGING.md §21.57.8: a LEFT-OVER remote prompt (QueuedPrompt::remoteLeftOver — its session was closed or deactivated while
    // it waited) answers false: it lost the pass and goes by the runner's rules, like every prompt the PC queued.
    //   s       — the session (its queue read).
    //   returns — true when the first Pending prompt is a FRESH remote one (IsFreshRemotePrompt).
    inline bool NextPromptIsRemote(const SessionInfo& s) noexcept
    {
        for (const auto& q : s.queue)
        {
            if (q.status == PromptStatus::Pending)
            {
                return IsFreshRemotePrompt(q);
            }
        }
        return false;
    }

    // Agentmaster (the ERROR HOLD — DELIVERY.md §22): is a stop-on-error pause over? It protects the queue from a session in
    // trouble, so it ends once the session is out of Error with its claude running: the user's message, a Restart, the
    // restore wake or the automatic restart got it going again, or the error turned out to be gone. Giving the mode back
    // sends nothing by itself — DecideAdvance still waits for the session to be at rest and settled (kStateSettleMs) — and
    // a session that fails again is paused again, so a lasting outage still stops the queue at the first prompt that meets it.
    // ⚠ `started` is part of the rule: a closed or parked session's Error is normalized to Idle when its tab comes back
    // (RestoredSessionState), which proves nothing before its claude runs.
    //   s       — the session as it is now (state, live, started, autorunner).
    //   returns — true when the runner should take its mode back now (ResumeErrorHold). Never throws.
    inline bool ErrorHoldEnds(const SessionInfo& s) noexcept
    {
        return ErrorHoldActive(s.autorunner) && s.live && (s.started || s.external) &&
               s.state != SessionState::Error && s.state != SessionState::Done;
    }

    // ⚠ TWIN: WhyQueueHolds (QueueGlance.h, SIDE_PANEL.md §2l "By Queue") reads these gates, in this order, to tell the user whether a
    // waiting queue goes by itself or stands still, and why. A gate added, dropped or moved here changes there too, or the side
    // panel says "on its way" about a queue nobody sends; TestSidePanelQueue compares the two over a grid of sessions.
    inline AdvancePlan DecideAdvance(const SessionInfo& s,
                                     int64_t nowUnixMs,
                                     int64_t lastHumanInputUnixMs,
                                     bool globalPause,
                                     int64_t stateSettleMs = kStateSettleMs)
    {
        AdvancePlan plan;

        // MESSAGING.md D30: a remote prompt (typed in the session's Telegram topic) is the user's own message —
        // the three RUNNER gates below (Pause all, the session's Paused mode, the send budget) do not hold it.
        const bool remoteNext = NextPromptIsRemote(s);

        if (globalPause && !remoteNext)
        {
            plan.reason = L"global pause";
            return plan;
        }
        if (s.autorunner.mode == AutorunnerMode::Off && !remoteNext)
        {
            // DELIVERY.md §14, §22: name what paused it, so the [advance-skip] trail says WHY it is Off and what ends it.
            // Fixed literals, one per cause: the trail's change-dedup and DescribeQueueWait (SessionSearchTools.cpp)
            // compare them.
            switch (WhyRunnerPaused(s.autorunner))
            {
            case RunnerPauseCause::Interrupted:
                plan.reason = L"autorunner off (interrupt hold - resumes on your next message)";
                break;
            case RunnerPauseCause::Error:
                plan.reason = L"autorunner off (error hold - resumes once the session works again)";
                break;
            case RunnerPauseCause::Undelivered:
                plan.reason = L"autorunner off (a prompt was not delivered - stays off until you switch it back on)";
                break;
            case RunnerPauseCause::None:
            default:
                plan.reason = L"autorunner off";
                break;
            }
            return plan;
        }
        // Agentmaster (the DORMANT-TAB gate — DELIVERY.md §17): the session must be OPEN and its claude
        // must have STARTED. A window-restored background tab and a Deactivated ("parked") tab are live
        // and injector-bound, but their ConPTY child is not launched: a write into that connection is
        // silently dropped, so a send there loses the prompt (it then reads `Sent`, the lost-send
        // verdict fails it 15 s later and pauses the session's autorunner — recorded live on
        // 2026-10-09, dev 11:04:58). Scheduler::OnObserved always had this test for its idle-start
        // trigger, but a TIMED re-check scheduled before the park (a settle or spacing hold's
        // deferred re-advance) reached this decision without it and sent about 40 s after the park.
        // The rule therefore lives HERE, where no trigger can skip it. `started` is meaningless for
        // an adopted (`external`) session — the app tracks no control state for it and its claude IS
        // running — hence the carve-out (the same one DecideEnterRetry and OnObserved use).
        // Nothing re-polls this hold: SessionRegistry::SetStarted notifies the moment the tab's
        // control starts, and OnObserved then requests the advance again.
        if (!s.live)
        {
            plan.reason = L"session closed (no open tab)";
            return plan;
        }
        if (!s.started && !s.external)
        {
            plan.reason = L"tab dormant (its claude is not started - the queue resumes when the tab is entered or activated)";
            return plan;
        }
        // Ready for a prompt = turn-complete (a clean Stop -> WaitingForInput) OR sitting Idle
        // with no turn in progress (freshly launched / just resumed). An Idle session never
        // emits a Stop, so gating on WaitingForInput alone would leave a queued plan + autorunner
        // waiting forever; allowing Idle lets the plan START. Running / NeedsApproval / Error /
        // Done are NOT ready (mid-turn, awaiting you, or ended).
        // MESSAGING.md §21.5: a REMOTE prompt is also sent into a session in Error — the user's message from the
        // phone IS the retry of a failed turn (an API error leaves claude at its input box; a cut-off turn's tab
        // is dormant and the gate above holds until it is started again). Never an automatic prompt: Error means
        // "stop and tell the user" for the runner's own plan (stopOnError).
        const bool remoteRetry = remoteNext && s.state == SessionState::Error;
        if (s.state != SessionState::WaitingForInput && s.state != SessionState::Idle && !remoteRetry)
        {
            plan.reason = L"not ready (mid-turn / needs-approval / ended)";
            return plan;
        }
        if (s.autorunner.pauseOnHumanInput &&
            lastHumanInputUnixMs != 0 &&
            (nowUnixMs - lastHumanInputUnixMs) >= 0 &&
            (nowUnixMs - lastHumanInputUnixMs) < 1500)
        {
            plan.reason = L"human typing";
            return plan;
        }
        if (s.autorunner.autoSendsThisRun >= s.autorunner.maxAutoSends && !remoteNext)
        {
            plan.reason = L"maxAutoSends reached";
            return plan;
        }

        // Agentmaster (DELIVERY.md): a delivery (or the mail-button box-clear) currently OWNS this
        // session's input box — the hosting window is mid draft-swap. Advancing now could only mark
        // a prompt Sent to be synchronously declined and rolled back (the recorded 07:27 livelock:
        // 8 mark/decline/rollback cycles at ~750ms while ONE swap legitimately held the box for
        // 24s — the echo-keyed pickup guard below cannot see a delivery, only its echo). HOLD; the
        // gate's CLOSE notifies, which re-requests this advance, so nothing polls. The expiry belt
        // (kDeliveryGateTimeoutMs, checked inside DeliveryGateOpen) bounds a leaked gate, so this
        // can never stall a plan permanently.
        if (DeliveryGateOpen(s, nowUnixMs))
        {
            plan.reason = L"delivery in flight";
            return plan;
        }

        // Agentmaster (DELIVERY_PLAN.md R5 — the tri-state box read): the scan lane (or a send's
        // pre-flight decline) last saw NO parseable input box on this session's screen. A MENU means
        // a paste now would feed the MENU (the §9 dialog that silently consumed a delivered prompt);
        // a bare NoBox means an unreadable/replaced box (the §11 invisible-content merge lived
        // exactly there). HOLD — the scan re-reads every liveness tick and SetPendingBoxState
        // notifies on the blocked→unblocked release, so the held advance re-fires the moment a box
        // is visible again; a NoBox that persists with queued work escalates loudly instead
        // (ShouldWarnOnBoxNotVisible below — a warning since §12, never a mode change). Unknown (no read yet — a dormant tab) never holds.
        if (s.pendingBoxState == InputBoxState::MenuOpen)
        {
            plan.reason = L"input box not visible (a menu/dialog is open)";
            return plan;
        }
        if (s.pendingBoxState == InputBoxState::NoBox)
        {
            plan.reason = L"input box not visible";
            return plan;
        }

        // Awaiting-injection-pickup guard: if a Flight prompt we just injected is Sent but the
        // turn it should start has not visibly begun, hold off — otherwise an advance driven by
        // an observed change in that window would send the NEXT prompt on top of it (stacking two
        // messages into one box). EVIDENCE-released (DELIVERY.md §9), not time-expired: the turn
        // started when the echo was consumed (`echoed` — the push hook OR the scanner's pull
        // consume, DELIVERY_PLAN.md R1), or a newer prompt-carrying UserPromptSubmit stamped
        // turns.lastPromptUnixMs past the send (an echo the fold couldn't match still proves the
        // pickup; empty phantom twins no longer stamp — R3). The former transcript-advance release
        // is GONE (R2): a still-running PREVIOUS turn also writes the file, so raw growth past
        // sentAt proved nothing about OUR prompt — it is the clause that released the guard while
        // `#6` was being consumed by a dialog. kPickupGuardMaxMs is the lost-evidence belt only;
        // the Enter-retry watchdog resolves a truly-dead send to Failed well before it, and the
        // lost-send verdict (DecideLostSend) owns the case the watchdog can't reach. Ignores
        // un-timestamped Sent prompts (a restored plan) via sentAtUnixMs != 0; a restored Sent
        // prompt also loads echoed=true (Persistence), so it can never re-arm this guard.
        for (const auto& q : s.queue)
        {
            if (q.origin != PromptOrigin::Autorun || q.status != PromptStatus::Sent || q.echoed || q.sentAtUnixMs == 0)
            {
                continue;
            }
            const int64_t sentAge = nowUnixMs - q.sentAtUnixMs;
            if (sentAge < 0 || sentAge >= kPickupGuardMaxMs)
            {
                continue;
            }
            const bool turnStarted = s.turns.lastPromptUnixMs > q.sentAtUnixMs;
            if (!turnStarted)
            {
                plan.reason = L"awaiting injection pickup";
                return plan;
            }
        }

        // First Pending prompt, by queue order. (`dependsOn` / `delayMs` / `maxAttempts` are
        // data-model-only today — carried, persisted, but NOT evaluated here; the Auto-Testing UI
        // queues everything at the OnTurnComplete default. Do not describe them as enforced.)
        bool found = false;
        size_t idx = 0;
        for (size_t i = 0; i < s.queue.size(); ++i)
        {
            if (s.queue[i].status == PromptStatus::Pending)
            {
                idx = i;
                found = true;
                break;
            }
        }
        if (!found)
        {
            plan.action = AdvanceAction::PlanDone;
            plan.reason = L"queue drained";
            return plan;
        }

        const auto& item = s.queue[idx];
        plan.promptIndex = idx;

        // MESSAGING.md §21.65: the first waiting prompt is a VOICE NOTE whose words are still being transcribed (it holds the
        // note's place from its arrival). There is nothing to type yet, and nothing behind it may overtake it — the order the
        // user sent their messages in is the queue's order. HOLD; no timer: the transcript's fill (or the note's removal) is a
        // registry Update the Telegram service follows with RequestAdvance, and a removal by any other way notifies as well.
        // Before the Manual gate: a held note must say WHY the queue waits ("manual gate" would send the reader looking for a
        // gate nobody set).
        if (item.remoteTranscribing)
        {
            plan.reason = L"voice note transcribing (its words are not in yet - nothing queued behind it goes first)";
            return plan;
        }

        if (item.gate == PromptGate::Manual)
        {
            plan.reason = L"manual gate";
            return plan; // None: only "Send now" fires a Manual item
        }

        // Question-guard: the agent ended its turn asking the user something (a clarifying
        // question / a "needs you" state). Treat it EXACTLY like a mid-turn Running state for the
        // queue — leave the next prompt PENDING and wait for the next status change (a later,
        // non-question turn-complete) to fire it. We deliberately do NOT react by parking it in a
        // separate Held status: a "needs you" status must not be reacted to beyond how Running is
        // (the message just stays queued), and a Held prompt could otherwise strand — OnObserved's
        // idle-start re-trigger only watches Pending prompts. A per-prompt opt-out (guardPattern
        // == kAnswersQuestionOk) marks a prompt that is itself the answer, so it still fires through.
        // MESSAGING.md §21.57.8: a LEFT-OVER remote prompt keeps its guardPattern (no seam rewrites a prompt's own fields), but
        // it no longer answers a question by itself — written before its session was closed or parked, its words were never the
        // answer to a question that session asks now; the runner's question guard holds it like the runner's own prompts.
        const bool overridesQuestionGuard = (item.guardPattern == kAnswersQuestionOk) && !item.remoteLeftOver;
        if (s.lastMessageWasQuestion && !overridesQuestionGuard)
        {
            plan.reason = L"question pending — stay queued and wait (treated like running)";
            return plan; // None: the prompt stays Pending; a later non-question turn-complete fires it
        }

        // STATE SETTLE (kStateSettleMs above — DELIVERY.md §16): the session must have HELD this
        // sendable status for the whole window, counted from the later of its last status change and
        // this prompt's queue time — so a momentary "ready" between two busy spells (a subagent or
        // teammate outliving the turn, an auto-compaction, a recon-stop the next pass reverses, a
        // resumed tab's startup) never gets a prompt typed into it. TIMED: retryAfterMs is the time
        // left, so the plan re-decides on its own when the window ends; a status change in between
        // moves the anchor and the re-decide simply holds again — the hold postpones itself until the
        // status is stable. Sits AFTER the question-guard (a question-parked plan schedules no timed
        // re-checks) and BEFORE the send spacing (the spacing is the narrower, send-anchored belt; when
        // both apply, this one answers first and the spacing re-checks at its expiry). The two
        // anchors get distinct FIXED literals (the [advance-skip] change-dedup compares reasons
        // exactly), so the log says which clock is holding the queue.
        if (const int64_t settleLeftMs = StateSettleRemainingMs(s, item, nowUnixMs, stateSettleMs); settleLeftMs > 0)
        {
            plan.reason = item.queuedAtUnixMs > s.stateChangedAtUnixMs ?
                              L"queue settle (the prompt was queued moments ago - it waits out the settle window first)" :
                              L"status settle (the status changed moments ago - waiting for it to hold steady)";
            plan.retryAfterMs = settleLeftMs;
            return plan;
        }

        // MINIMUM SEND SPACING (kMinSendSpacingMs above — the ea1dc3dd double-send): never fire the
        // next automatic injection within the spacing window of the previous one, measured from OUR
        // OWN stamps so no wire-ts corruption can defeat it. What counts as "the previous send":
        //   * injectedAtUnixMs on ANY Autorun row — real keystrokes demonstrably reached the ConPTY
        //     then (a wedged dispatcher can inject long after the mark — DELIVERY.md §12 measured
        //     83s — so the LATEST evidence wins);
        //   * sentAtUnixMs on a Sent or Failed Autorun row — an accepted send whose injection may
        //     still be materializing (Sent), or one that failed AFTER real Enter presses went in
        //     (Failed: the enter-retry ladder refreshes sentAtUnixMs per press).
        // Deliberately NOT counted: a Typed row (the human's own prompt never spaces OUR queue — its
        // running turn already holds the advance via state), and a rolled-back Pending row (the
        // send-deferred / undelivered-reclaim paths keep the stale stamp but provably typed NOTHING —
        // spacing it would just slow the legitimate retry). A negative gap (clock skew / a future
        // stamp) reads as expired, the pickup guard's idiom — never a permanent hold. Sits AFTER the
        // question-guard so a question-parked plan doesn't schedule pointless timed re-checks, and
        // AFTER the Pending scan so a drained plan still answers PlanDone immediately. The human's
        // explicit path (Send-now) bypasses DecideAdvance entirely and is deliberately NOT spaced.
        int64_t lastSendMs = 0;
        for (const auto& q : s.queue)
        {
            if (q.origin != PromptOrigin::Autorun)
            {
                continue;
            }
            if (q.injectedAtUnixMs > lastSendMs)
            {
                lastSendMs = q.injectedAtUnixMs;
            }
            if ((q.status == PromptStatus::Sent || q.status == PromptStatus::Failed) && q.sentAtUnixMs > lastSendMs)
            {
                lastSendMs = q.sentAtUnixMs;
            }
        }
        if (lastSendMs != 0)
        {
            const int64_t sinceSend = nowUnixMs - lastSendMs;
            if (sinceSend >= 0 && sinceSend < kMinSendSpacingMs)
            {
                // Fixed literal (no countdown in the text) so _noteAdvanceSkip's change-dedup works.
                plan.reason = L"send spacing (a prompt was sent/injected moments ago)";
                plan.retryAfterMs = kMinSendSpacingMs - sinceSend;
                return plan;
            }
        }

        // Every gate passed and the mode is not Off, so it is the Auto mode (AutorunnerMode::Full — the
        // only other mode since SemiAuto and its one-click confirm were removed): send.
        plan.action = AdvanceAction::Send;
        plan.reason = L"full: auto-send";
        return plan;
    }

    enum class EnterRetryAction
    {
        None, // nothing to watch — the turn started, or no Flight prompt awaits pickup (stop watching)
        Waiting, // a send awaits pickup but the retry interval hasn't elapsed yet (keep watching)
        Retry, // re-press Enter now (the turn still hasn't started after kEnterRetryIntervalMs)
        GiveUp, // exhausted kEnterRetryMax presses and the wait after the last one — stop watching (and log)
    };

    struct EnterRetryPlan
    {
        EnterRetryAction action{ EnterRetryAction::None };
        std::wstring promptId; // the watched prompt (valid for Waiting / Retry / GiveUp)
        uint32_t attempt{ 0 }; // how many Enter re-presses have already been made for it
    };

    // PURE decision (the DecideAdvance pattern): given a session snapshot + now, should the scheduler
    // re-press Enter for a Flight prompt whose submit Enter the TUI may have eaten? See the
    // kEnterRetry* constants above. The turn is considered STARTED — so no retry, stop watching — when
    // ANY of: the prompt's UserPromptSubmit echo arrived (`echoed` — the push hook, OR the scanner's
    // PULL consume when the transcript shows the message, DELIVERY_PLAN.md R1); or the session left
    // the ready set (state advanced past Idle/WaitingForInput, e.g. Running — covers a hook-less
    // adopted session driven by the transcript tail, and doubles as the mid-turn SAFETY gate: never
    // press into a running turn). The former transcript-advance drain is GONE (R2): a still-running
    // PREVIOUS turn also advances `convLastActivityUnixMs`, so it drained the watch in exactly the
    // shape that needed the watchdog — a prompt delivered into (and consumed by) another turn.
    // Otherwise the most-recently-sent un-acknowledged Flight prompt is watched: Waiting until
    // kEnterRetryIntervalMs elapses, then Retry (until kEnterRetryMax presses), then GiveUp — one more
    // interval after the last press while the box still shows the prompt, kEnterRetryLateReportMs after it
    // once the box does not (DELIVERY.md §22: the prompt was taken, and its report may be slow).
    //
    // DRAFT GUARD (R2 — mandatory, proven on the live log): before pressing, the box's observed
    // unsent draft (s.pendingInput, the PENDING_INPUT.md monitor) is compared to the watched
    // prompt's text. A box holding OUR prompt (fold-matched — or, DELIVERY.md §20, the placeholder
    // our verified fill committed as, BoxHoldsCommittedFill) is the eaten-CR shape — press, that IS
    // the rescue. A box holding ANYTHING ELSE is (or may be) the human's draft — a lone Enter would
    // SUBMIT it, the exact RC3 merge: in the recorded incident the box held the user's 17-char
    // draft at 08:50:07 while the lost `#6` sat Sent-unechoed, and without this guard the re-armed
    // watch would have pressed right there. Answer Waiting (keep watching, never press); the
    // draft-blocked prompt is then resolved by the lost-send verdict (DecideLostSend below) once
    // settled. An EMPTY pendingInput allows the press: the pending scan's eager-show records a
    // draft within ~one tick, and a press into a truly empty box is a no-op for claude — the
    // narrow race (a draft begun sub-tick before the press) is bounded by that no-op window.
    //
    // `controllable` == "we hold a bound stdin injector for this session, so a re-pressed Enter can
    // actually reach it". The caller passes SessionRegistry::HasInjector(s.id). This is CONTROLLABILITY
    // (do we have stdin?), NOT provenance (s.external = did we launch it): an ADOPTED session — typed
    // into a `+` tab, external=true — is bound an injector on adoption and IS drivable, so it must NOT
    // be excluded the way an observe-only external (no injector) is. Gating on s.external here used to
    // wrongly skip adopted sessions (Agentmaster: the autorunner-on-adopted bug).
    inline EnterRetryPlan DecideEnterRetry(const SessionInfo& s, int64_t nowUnixMs, bool controllable = true)
    {
        EnterRetryPlan plan;
        if (!s.live || !controllable)
        {
            return plan; // observe-only (no injector) / archived — no bound stdin to re-press Enter on
        }
        if (s.state != SessionState::WaitingForInput && s.state != SessionState::Idle)
        {
            return plan; // the turn started (Running / NeedsApproval / Error / Done) — nothing to retry
        }
        // Agentmaster (DELIVERY.md RC3): never press into a DORMANT session — a window-restored
        // background tab is live + injector-bound but its claude has not launched (WT starts the
        // child lazily on first show), so a pre-Connected WriteInput silently drops: the presses
        // could only burn the retry budget and end in a spurious Failed + autorunner-paused ~15s
        // after reopen (the recorded restart press-storms). `started` is meaningless for an
        // external (adopted) session — the same carve-out OnObserved's idle-start trigger uses.
        if (!s.started && !s.external)
        {
            return plan;
        }
        // Agentmaster (DELIVERY.md RC3): a delivery/clear OWNS the box right now — a lone Enter
        // injected mid-swap would submit whatever the box holds (the user's partially-cleared
        // draft on the ladder, or the just-restored draft), the exact merge the swap exists to
        // prevent. Drop the watch; the gate's close notifies OnObserved, which re-arms it if the
        // send is still unacknowledged then.
        if (DeliveryGateOpen(s, nowUnixMs))
        {
            return plan;
        }
        // The most-recently-sent Flight prompt still awaiting its pickup (Sent, not echoed — push
        // OR pull evidence both mark `echoed` now, DELIVERY_PLAN.md R1/R2). A later send supersedes
        // an earlier one. (The raw transcript-advance drain that used to sit here is gone — R2.)
        const QueuedPrompt* best = nullptr;
        for (const auto& p : s.queue)
        {
            if (p.origin != PromptOrigin::Autorun || p.status != PromptStatus::Sent || p.echoed || p.sentAtUnixMs == 0)
            {
                continue;
            }
            if (!best || p.sentAtUnixMs > best->sentAtUnixMs)
            {
                best = &p;
            }
        }
        if (!best)
        {
            return plan; // no un-acknowledged Flight send — stop watching
        }
        plan.promptId = best->id;
        plan.attempt = best->enterRetries;
        if (best->enterRetries >= kEnterRetryMax)
        {
            // DELIVERY.md §22: every press is made. What is left to judge is whether the prompt went anywhere, and the box
            // answers half of that. Still showing the prompt, it says no: give up once the last press had its interval like
            // the ones before it. Not showing it, the prompt was taken — its report is on its way or it vanished —, and the
            // watch waits longer before it says the latter: on 2026-11-25 a hook came 17 s after the send, one second after
            // three presses into an EMPTY box had already marked the prompt Failed and paused the runner. The lost-send
            // verdict (which reads the transcript) usually answers first; this one is for a session that has none yet.
            const bool stillInBox = !s.pendingInput.empty() && BoxHoldsCommittedFill(s.pendingInput, best->text, TrustedCommittedRender(*best, nowUnixMs));
            const int64_t patience = stillInBox ? kEnterRetryIntervalMs : kEnterRetryLateReportMs;
            plan.action = (nowUnixMs - best->sentAtUnixMs) >= patience ? EnterRetryAction::GiveUp : EnterRetryAction::Waiting;
            return plan;
        }
        // DRAFT GUARD (R2, see the contract above): a box observed holding text that is NOT our
        // watched prompt is never pressed into — a lone Enter would submit the human's draft (the
        // RC3 merge). Keep watching instead; the lost-send verdict owns the terminal resolution.
        // DELIVERY.md §20: "our watched prompt" includes the PLACEHOLDER claude drew for it — a long
        // or many-line fill sits in the box as "[Pasted text #N ...]", never as its text, so the text
        // compare alone refused every rescue of a collapsed fill whose Enter claude ate. The placeholder
        // the verified fill committed as (QueuedPrompt::committedRender) counts while it is trusted
        // (TrustedCommittedRender: recorded at this injection, at most a minute old); its paste number
        // keeps a same-sized paste of the user's from passing for ours.
        if (!s.pendingInput.empty() && !BoxHoldsCommittedFill(s.pendingInput, best->text, TrustedCommittedRender(*best, nowUnixMs)))
        {
            plan.action = EnterRetryAction::Waiting;
            return plan;
        }
        // BOX-STATE GUARD (DELIVERY_PLAN.md R5/R8): the scan last saw NO parseable input box — a
        // MENU (an AskUserQuestion / permission list, where a lone Enter SELECTS the highlighted
        // option: an answer fabricated by the rescue mechanism) or a bare NoBox (nothing readable
        // to press into). Never press; keep watching — the lost-send verdict / the give-up ladder
        // own the terminal resolution, and the scan clears the state the moment a box re-renders.
        // Unknown (no read yet) deliberately passes: a dormant tab is already excluded above, and
        // an un-scanned live box must not strand the eaten-CR rescue.
        if (s.pendingBoxState == InputBoxState::NoBox || s.pendingBoxState == InputBoxState::MenuOpen)
        {
            plan.action = EnterRetryAction::Waiting;
            return plan;
        }
        // First re-press fires after kEnterRetryFirstMs (snappy rescue); later presses space out by
        // kEnterRetryIntervalMs. sentAtUnixMs is refreshed on each press, so this is "since last press".
        const int64_t due = (best->enterRetries == 0) ? kEnterRetryFirstMs : kEnterRetryIntervalMs;
        if ((nowUnixMs - best->sentAtUnixMs) >= due)
        {
            plan.action = EnterRetryAction::Retry;
            return plan;
        }
        plan.action = EnterRetryAction::Waiting;
        return plan;
    }

    // Agentmaster (DELIVERY_PLAN.md R1 — the LOST-SEND verdict; tightened by DELIVERY.md §12). PURE
    // (the DecideAdvance pattern): which of this session's Sent Autorun prompts are provably LOST —
    // delivered to the terminal yet never became a message? The recorded gap (DELIVERY.md §9/§10): a
    // prompt pasted into a running turn was consumed by an AskUserQuestion dialog's rendering; its
    // queue row read `Sent`, indistinguishable from a success, forever. A prompt is LOST when ALL hold:
    //   * Sent + UNECHOED (`echoed` is THE became-a-message fact, fed by the push hook echo OR the
    //     scanner's pull consume — NoteExternalPrompt marking a fold-matched transcript user line)
    //     with a real send stamp (sentAtUnixMs != 0; a restored plan's Sent rows load echoed=true);
    //   * INJECTED (injectedAtUnixMs != 0 — the §12 conjunct): the prompt's bytes demonstrably
    //     reached the ConPTY (the [delivered] seams stamp it). WITHOUT this the verdict fired on a
    //     delivery still QUEUED behind a backlogged UI dispatcher — measured live: mark-Sent
    //     20:40:45, gate expired at 75s, the verdict fired at 76s, and the SAME prompt then
    //     delivered `verified=exact` at 83s and became a real message (recorded as a duplicate
    //     Typed row, the flight row stranded Failed, the autorunner robbed to Off). A Sent-but-
    //     never-injected prompt is DecideUndeliveredReclaim's case below (retry, not a fault);
    //   * the session is AT REST (Idle / WaitingForInput) — never judged mid-turn: while a turn is
    //     in flight our text may still be queued type-ahead the next turn will consume;
    //   * kLostSendSettleMs elapsed since BOTH the send and the injection — past the push echo
    //     window, past multiple scanner passes (so the pull consume had every chance), and —
    //     because each Enter-retry press REFRESHES sentAtUnixMs — structurally AFTER the watchdog's
    //     ladder went quiet (an actively-pressing watchdog resets this clock, so the two recoveries
    //     never race: the rescue always gets to finish; a rescued prompt echoes and leaves this set);
    //   * the delivery gate is CLOSED (never race an in-flight swap, whose box hold is legitimate).
    // NO "a turn ran past the send" conjunct, deliberately (a deviation from the first plan draft):
    // (a) a watchdog press refreshing sentAtUnixMs made `lastPromptUnixMs > sentAt` PERMANENTLY
    // false afterward, stranding the draft-blocked corner Sent forever — the very gap R1 closes;
    // (b) it never guarded the false-positive it appeared to (a fold-miss echo produces turn
    // evidence too — the echo conjunct is the real protection); (c) eaten-vs-lost disambiguation is
    // already serialized by the press refresh above. The caller (the SessionScanner's reconcile
    // pass — the transcript-truth lane, its cursor caught up by construction) marks each returned
    // prompt Failed and PAUSES the session's autorunner (mode -> Off), mirroring the Enter-retry
    // give-up: an INJECTED prompt that vanished is a real unaccounted-for transmission — the queue
    // past it is suspect, and silently continuing is how the loss went unnoticed until a human
    // diffed the transcript. NEVER auto-resend — the text may sit in the TUI's type-ahead or box,
    // and a resend can double it; the user Send-nows / re-arms.
    inline std::vector<std::wstring> DecideLostSend(const SessionInfo& s, int64_t nowUnixMs)
    {
        std::vector<std::wstring> lost;
        if (!s.live)
        {
            return lost; // an archived record has no live terminal to have lost a send into
        }
        if (s.state != SessionState::WaitingForInput && s.state != SessionState::Idle)
        {
            return lost; // mid-turn / needs-you / ended — never judge while a turn may yet consume it
        }
        if (DeliveryGateOpen(s, nowUnixMs))
        {
            return lost; // a delivery/clear owns the box right now — judge after it resolves
        }
        // Agentmaster (MESSAGING.md §21.34): a MENU is open on the terminal. A local command's dialog (/add-dir's "Add directory
        // to workspace") holds the command's whole record back: Claude Code writes its echo only once the dialog is answered, so
        // the delivered command reads unechoed for as long as the dialog stays up (the Telegram card answers it by itself after a
        // minute; at the PC it may stay longer). Judging it now would fail a command that is waiting for its answer. The hold
        // only DELAYS a verdict — a prompt a menu really ate is still judged once the menu closes (its ages are long past the
        // settle by then) — and nothing is lost meanwhile: DecideAdvance holds the queue on the same box state.
        if (s.pendingBoxState == InputBoxState::MenuOpen)
        {
            return lost;
        }
        for (const auto& p : s.queue)
        {
            if (p.origin != PromptOrigin::Autorun || p.status != PromptStatus::Sent || p.echoed || p.sentAtUnixMs == 0)
            {
                continue;
            }
            if (p.injectedAtUnixMs == 0)
            {
                continue; // never injected — DecideUndeliveredReclaim's case, not a loss
            }
            const int64_t sentAge = nowUnixMs - p.sentAtUnixMs;
            const int64_t injectedAge = nowUnixMs - p.injectedAtUnixMs;
            if (sentAge >= kLostSendSettleMs && injectedAge >= kLostSendSettleMs)
            {
                lost.push_back(p.id);
            }
        }
        return lost;
    }

    // Agentmaster (MESSAGING.md §21.34 — a LOCAL command's delivery evidence): how far a command echo's own transcript timestamp
    // may sit BEFORE the delivery it vouches for (the prompt's injection stamp, else its send stamp). Claude Code writes the echo
    // after it read the CR, so a real echo is never older than the delivery; the margin absorbs the moment between the CR's write
    // and the stamp the window takes right after it, and an Enter-retry press that re-stamped the send. An echo older than that is
    // an earlier run of the same command (a re-read transcript), which must never vouch for this one.
    inline constexpr int64_t kCommandEchoSkewMs = 2000;

    // Agentmaster (MESSAGING.md §21.34). PURE: does a transcript command ECHO (ParseCommandEcho's lowercase name without the '/',
    // and its trimmed arguments) read as the queued prompt `promptText` — "/<name> <args>" as it was typed into the box? The
    // prompt is read through the prompt compare key (NormalizePromptTextForCompare: line breaks folded, invisible characters
    // dropped, NFC — what claude's submit made of our paste), its command word compared in ASCII lowercase, and both argument
    // texts with every run of whitespace folded to one space and trimmed (the echo keeps the arguments as claude parsed them).
    //   echoName   — the echo's command word (ParseCommandEcho: lowercase, no '/').
    //   echoArgs   — the echo's arguments.
    //   promptText — a delivered prompt's text.
    //   returns    — true when the prompt is that command with those arguments.
    //   throws     — std::bad_alloc on allocation failure only.
    inline bool CommandEchoMatchesPromptText(std::wstring_view echoName, std::wstring_view echoArgs, std::wstring_view promptText)
    {
        const auto isWs = [](wchar_t c) noexcept { return c == L' ' || c == L'\t' || c == L'\n' || c == L'\r' || c == L'\f' || c == L'\v' || c == 0x00A0; };
        const auto lower = [](wchar_t c) noexcept { return (c >= L'A' && c <= L'Z') ? static_cast<wchar_t>(c - L'A' + L'a') : c; };
        // Every run of whitespace as one space, no leading or trailing whitespace.
        const auto foldWs = [&isWs](std::wstring_view v) {
            std::wstring out;
            out.reserve(v.size());
            bool pending = false;
            for (const wchar_t c : v)
            {
                if (isWs(c))
                {
                    pending = !out.empty();
                    continue;
                }
                if (pending)
                {
                    out.push_back(L' ');
                    pending = false;
                }
                out.push_back(c);
            }
            return out;
        };
        const std::wstring p = NormalizePromptTextForCompare(promptText);
        size_t i = 0;
        while (i < p.size() && isWs(p[i]))
        {
            ++i;
        }
        if (i >= p.size() || p[i] != L'/')
        {
            return false;
        }
        ++i;
        size_t end = i;
        while (end < p.size() && !isWs(p[end]))
        {
            ++end;
        }
        std::wstring_view name = echoName;
        while (!name.empty() && name.front() == L'/')
        {
            name.remove_prefix(1);
        }
        if (name.empty() || end - i != name.size())
        {
            return false;
        }
        for (size_t k = 0; k < name.size(); ++k)
        {
            if (lower(p[i + k]) != lower(name[k]))
            {
                return false;
            }
        }
        return foldWs(std::wstring_view{ p }.substr(end)) == foldWs(NormalizePromptTextForCompare(echoArgs));
    }

    // Agentmaster (MESSAGING.md §21.34). PURE: which of this session's delivered prompts does a command ECHO in its transcript
    // vouch for? A LOCAL command (one Claude Code runs itself: /add-dir, /model <id>, …) fires no UserPromptSubmit hook and
    // writes no prompt line — its echo (<command-name> + <command-args>) is the ONLY sign that the delivered command became
    // something, and it is written only once the command RAN (after its dialog was answered, for /add-dir). Before this, such a
    // prompt stayed Sent and unechoed forever, so the lost-send verdict failed it 15 s later and paused the runner — every
    // /add-dir or /model sent from a Telegram topic got a 👎. The scanner consumes the echo as the prompt's PULL echo, exactly
    // like NoteExternalPrompt's consume of a prompt line. Candidates: an Autorun prompt that is Sent, unechoed and stamped, whose
    // text is this command (CommandEchoMatchesPromptText), and whose delivery is not newer than the echo (kCommandEchoSkewMs —
    // an older echo is an earlier run of the same command). The OLDEST such delivery is picked: echoes come in delivery order.
    //   s         — the session (the scanner's lean snapshot keeps every open prompt, which is all this reads).
    //   echoName  — the echo's command word (lowercase, no '/').
    //   echoArgs  — its arguments.
    //   lineTsMs  — the echo line's own timestamp (0 when it carries none: then any candidate qualifies, as for a prompt line).
    //   returns   — the prompt's id, or "" when the echo vouches for none of them.
    //   throws    — std::bad_alloc on allocation failure only.
    inline std::wstring PickCommandEchoPrompt(const SessionInfo& s, std::wstring_view echoName, std::wstring_view echoArgs, int64_t lineTsMs)
    {
        const QueuedPrompt* best = nullptr;
        for (const auto& p : s.queue)
        {
            if (p.origin != PromptOrigin::Autorun || p.status != PromptStatus::Sent || p.echoed || p.sentAtUnixMs == 0)
            {
                continue;
            }
            const int64_t deliveredAt = p.injectedAtUnixMs != 0 ? p.injectedAtUnixMs : p.sentAtUnixMs;
            if (lineTsMs != 0 && lineTsMs + kCommandEchoSkewMs < deliveredAt)
            {
                continue; // an echo older than this delivery: an earlier run of the same command, never this one's
            }
            if (!CommandEchoMatchesPromptText(echoName, echoArgs, p.text))
            {
                continue;
            }
            if (!best || p.sentAtUnixMs < best->sentAtUnixMs)
            {
                best = &p;
            }
        }
        return best ? best->id : std::wstring{};
    }

    // Agentmaster (DELIVERY.md §12 — the UNDELIVERED-SEND reclaim, DecideLostSend's retryable
    // sibling). PURE: which of this session's Sent Autorun prompts were ACCEPTED for delivery but
    // provably NEVER INJECTED (injectedAtUnixMs == 0) and whose delivery claim has lapsed (the gate
    // is closed — resolved, expired, or reclaimed)? Nothing was ever typed into the terminal for
    // these, so rolling them back to Pending and letting the advance RE-SEND is unconditionally
    // safe — no text exists that a resend could double, which is exactly the hazard that makes the
    // LOST verdict terminal. This is the confirm-and-retry half the live incident demanded: a
    // delivery that sat queued behind a wedged dispatcher past the gate expiry used to be judged
    // LOST (Failed + autorunner paused) one second after the expiry; now it is reclaimed and
    // retried, and the stale delivery itself aborts at its top guard (the submitNonce gate tag).
    // Same settle as the lost verdict (kLostSendSettleMs since the send) so an in-flight-but-slow
    // accept is never snatched back mid-marshal, and the gate-closed conjunct keeps it ordered
    // AFTER the expiry belt (a live delivery refreshes/holds its gate; only a lapsed one reclaims).
    // Deliberately NO at-rest conjunct: with nothing ever typed, the rollback is state-independent
    // — and reclaiming promptly is what disarms a zombie delivery before it can fire mid-turn.
    // The caller logs [send-reclaim] and rolls back via RollbackPromptToPending (refund=false: the
    // retry legitimately spends a fresh auto-send slot).
    inline std::vector<std::wstring> DecideUndeliveredReclaim(const SessionInfo& s, int64_t nowUnixMs)
    {
        std::vector<std::wstring> undelivered;
        if (!s.live)
        {
            return undelivered;
        }
        if (DeliveryGateOpen(s, nowUnixMs))
        {
            return undelivered; // the delivery still owns its claim — it is alive; judge after it lapses
        }
        for (const auto& p : s.queue)
        {
            if (p.origin != PromptOrigin::Autorun || p.status != PromptStatus::Sent || p.echoed ||
                p.sentAtUnixMs == 0 || p.injectedAtUnixMs != 0)
            {
                continue;
            }
            const int64_t sentAge = nowUnixMs - p.sentAtUnixMs;
            if (sentAge >= kLostSendSettleMs)
            {
                undelivered.push_back(p.id);
            }
        }
        return undelivered;
    }

    // Agentmaster (DELIVERY_PLAN.md R5 — the box-not-visible escalation; DEFANGED by DELIVERY.md
    // §12 into a WARNING): a NoBox that persists is either a detector/render drift or a modal
    // parked over the box, and DecideAdvance's hold on it would otherwise park a queued plan
    // silently forever (the §8 question-guard lesson: an invisible park is a bug report). Once
    // NoBox has stood this long on a LIVE, at-rest session with an ACTIVE autorunner and QUEUED
    // work, the scanner WARNS loudly (once per NoBox episode — ScanState-deduped) — it no longer
    // pauses the autorunner. The R5 cut flipped mode → Off here, and the live incident showed why
    // that is wrong: the NoBox clock had been running from BEFORE the user's explicit Off→Full
    // re-arm, so 48s after a human said GO the escalation overrode them — and a NoBox verdict is
    // not always a fault (a parked non-numbered menu reads NoBox too: the detector's MenuOpen
    // verdict keys on the numbered-option row shape, so the rewind/slash-style menus fall through
    // to NoBox — the same "legitimately parks for hours" class MenuOpen was always exempt for).
    // The HOLD (DecideAdvance) already stops any send while NoBox stands, and SetPendingBoxState's
    // blocked→unblocked release notifies, so the plan self-resumes the moment a box renders — the
    // user's mode setting is never robbed for a state that heals itself. MenuOpen deliberately
    // never even warns: a menu legitimately parks for hours (an unanswered AskUserQuestion is the
    // question-guard's domain, not a fault). PURE.
    inline constexpr int64_t kBoxNotVisibleEscalateMs = 60'000;
    inline bool ShouldWarnOnBoxNotVisible(const SessionInfo& s, int64_t nowUnixMs)
    {
        if (!s.live || s.autorunner.mode == AutorunnerMode::Off)
        {
            return false;
        }
        if (s.state != SessionState::WaitingForInput && s.state != SessionState::Idle)
        {
            return false; // only an at-rest session consults the box state (the advisory contract)
        }
        if (s.pendingBoxState != InputBoxState::NoBox || s.pendingBoxStateUnixMs == 0)
        {
            return false;
        }
        if ((nowUnixMs - s.pendingBoxStateUnixMs) < kBoxNotVisibleEscalateMs)
        {
            return false;
        }
        for (const auto& p : s.queue)
        {
            if (p.status == PromptStatus::Pending)
            {
                return true; // queued work is being silently held — surface it
            }
        }
        return false;
    }

    // Agentmaster (the GLOBAL PAUSE — DELIVERY.md §17): a listener for the process-wide "Pause Prompt
    // Queue Runner" state (Scheduler::AddGlobalPauseObserver). Called with the NEW state each time it
    // really changes, on the thread that called SetGlobalPause and outside the scheduler's lock — so a
    // window's listener must hop to its own UI thread before it touches a control.
    //   paused — true == every session's automatic send is held; false == resumed.
    using GlobalPauseObserver = std::function<void(bool paused)>;

    // Agentmaster (MESSAGING.md §21.57.6 — a message deleted in Telegram is left out): the check a REMOTE prompt (one with a
    // remoteSource, fresh or left over) passes right before the auto-advance marks it Sent. Telegram tells a bot nothing when the
    // user deletes a message, but a reaction call on a deleted one answers "message to react not found", so the Telegram
    // service (the only setter) asks that — and when the user's message (or every part of a merged prompt) is gone, it removes
    // the prompt from the queue itself, through the registry. Called on the scheduler's worker thread, OUTSIDE every lock; it
    // may block for up to a few seconds (one paced Telegram call), and it must answer "keep" whenever it cannot tell: a lost
    // prompt costs more than a stray one.
    //   sessionId — the session whose queue holds the prompt.
    //   prompt    — a COPY of the prompt the plan would send.
    //   returns   — true = send as planned (or the answer was unknown); false = the check changed the queue (the prompt or a part
    //               of it is gone), so the plan must be decided again.
    //   throws    — anything the setter's code throws; the scheduler logs it (Rule #18) and sends as planned.
    using RemotePreSendCheck = std::function<bool(const std::wstring& sessionId, const QueuedPrompt& prompt)>;

    // The engine half of the PROMPT QUEUE RUNNER (its UI name since 2026-10-09; "Tests Autorunner"
    // before, and still "autorunner" in every identifier, persisted key and log line) — ONE per process
    // (Engine.cpp), shared by every window. It has two jobs that are deliberately separable:
    //   1. the PICKUP WATCH — re-press a lone Enter for a just-sent prompt whose submit Enter the TUI
    //      ate (DecideEnterRetry). It serves EVERY send path (the auto-send, the Manager's Send-now and
    //      the /handover paste pump);
    //   2. the AUTO-ADVANCE — type the next queued prompt when a session is ready (DecideAdvance).
    //      SetAutoAdvanceEnabled(false) turns only this job off.
    // Both jobs run in EVERY build since 2026-10-09. Until then the runner was a dev-or-debug feature
    // and an ordinary release ran job 1 only (and, before DELIVERY.md §17, neither).
    class Scheduler
    {
    public:
        // Bind the scheduler to the registry it drives. Starts nothing — call Start().
        //   registry — the process-wide session registry; held for the scheduler's life (never null).
        explicit Scheduler(std::shared_ptr<SessionRegistry> registry);
        // Stops and joins the worker thread (Stop). Never throws.
        ~Scheduler();

        Scheduler(const Scheduler&) = delete;
        Scheduler& operator=(const Scheduler&) = delete;

        // Start the worker thread that runs the advances and the pickup watch. Idempotent (a second call
        // is a no-op). Until it runs, a requested advance only queues and no Enter is ever re-pressed.
        //   throws — std::system_error when the thread cannot be created (the scheduler stays stopped).
        void Start();
        // Stop the worker and join it. Idempotent; safe to call from the destructor. Queued advances and
        // watched sends are dropped (the prompts keep their status in the registry).
        void Stop() noexcept;

        // Enqueue an advance for one session (wired to SessionRegistry::SetAdvanceHandler for the Stop
        // seam; also the idle-start trigger and a timed hold's self-release). Returns immediately; the
        // decision and any send run on the worker thread. Deduplicated: one pending advance per session.
        // A NO-OP while the auto-advance is disabled (SetAutoAdvanceEnabled(false)).
        //   sessionId — the session to decide for (an unknown id is dropped when the worker reads it).
        //   throws    — std::bad_alloc when the queue cannot grow (nothing is queued then).
        void RequestAdvance(const std::wstring& sessionId);

        // Registry observer (wired via SessionRegistry::AddObserver; called on whichever thread
        // notified). It always arms the pickup watch for a session with a send awaiting pickup, in every
        // build and every mode. Only while the auto-advance is enabled it also applies the stopOnError
        // backstop (a turn that ended in Error pauses the session's plan), takes that pause back once the
        // session works again (ErrorHoldEnds, DELIVERY.md §22), and requests an idle-start advance for a
        // ready session with queued work.
        //   s      — the post-change snapshot of the session.
        //   throws — std::bad_alloc on allocation failure; a throw here reaches the registry's notify
        //            loop, which the caller owns.
        void OnObserved(const SessionInfo& s);

        // Agentmaster (the GLOBAL PAUSE — DELIVERY.md §17): pause or resume the automatic send of EVERY
        // session at once (the Manager toolbar's "Pause Prompt Queue Runner"). Per-session modes are not
        // touched, and Send-now keeps working. CHANGE-GATED: setting the state it already has does
        // nothing. A real change (a) logs `[pause-all]` to autorunner.log, (b) calls every
        // GlobalPauseObserver, so each window's button shows the one process-wide state, and (c) on a
        // RESUME re-requests an advance for every ready session with queued work. Without (c) a plan
        // held by the pause on a quiet session stayed held until some unrelated registry change
        // happened along (DecideAdvance answered "global pause" with no timed re-check).
        // Not persisted: a restart starts resumed. Thread-safe; the caller's thread runs the observers
        // and the re-request scan (one lean copy of the live sessions).
        //   paused — true == hold every automatic send; false == resume.
        //   throws — std::bad_alloc on allocation failure. An observer that throws is logged
        //            (LogSwallowedException) and the remaining observers still run.
        void SetGlobalPause(bool paused);
        // The current process-wide pause state (see SetGlobalPause). Thread-safe; never throws.
        //   returns — true while every automatic send is held.
        bool GlobalPaused() const noexcept { return _globalPause.load(); }
        // Register a listener for global-pause CHANGES (see GlobalPauseObserver). The scheduler is shared
        // by every window, so each window registers one and MUST remove it on teardown (Rule #10) — an
        // observer that outlives its window would be called with a dead capture.
        //   observer — the listener; an empty function is ignored (the token returned is 0).
        //   returns  — a token for RemoveGlobalPauseObserver (never reused), or 0 when nothing was added.
        //   throws   — std::bad_alloc when the list cannot grow (nothing is registered then).
        uint64_t AddGlobalPauseObserver(GlobalPauseObserver observer);
        // Detach a listener added by AddGlobalPauseObserver. Thread-safe; an unknown or zero token is a
        // quiet no-op, so a double remove is harmless. An observer call already in flight on another
        // thread may still complete after this returns (the list is copied before it is called).
        //   token  — the value AddGlobalPauseObserver returned.
        //   throws — nothing beyond std::mutex::lock's std::system_error.
        void RemoveGlobalPauseObserver(uint64_t token);

        // Agentmaster (DELIVERY.md §17): enable or disable the AUTO-ADVANCE job — and only that one. The
        // pickup watch keeps running either way, because a /handover paste and a Send-now need the
        // eaten-Enter rescue even where nothing is auto-sent. The default is ENABLED, and since
        // 2026-10-09 NO build disables it: Engine.cpp sets it to true for every package (until then it
        // passed false for an ordinary release, while the runner was a dev-or-debug feature). The
        // switch is kept because the harness tests the watch-only engine through it, and because it is
        // the one place a kill switch for the auto-advance would go. While disabled: RequestAdvance is
        // a no-op, OnObserved neither applies stopOnError nor requests an idle-start, and a session's
        // queue never moves by itself.
        // Thread-safe (atomic); call it before Start() so no advance can slip through.
        //   enabled — false == the scheduler runs its pickup watch only.
        void SetAutoAdvanceEnabled(bool enabled) noexcept { _autoAdvance.store(enabled); }
        // Whether the auto-advance job is enabled (see SetAutoAdvanceEnabled). Thread-safe.
        //   returns — true in the app's engine (every build); false only where a caller disabled it
        //             (today: the harness's watch-only test engine).
        bool AutoAdvanceEnabled() const noexcept { return _autoAdvance.load(); }

        // Agentmaster (the STATE SETTLE hold — DELIVERY.md §16): the settle window this scheduler hands
        // DecideAdvance (kStateSettleMs unless changed). Thread-safe (atomic); takes effect at the next
        // decision — a plan already waiting on a timed re-check simply re-decides under the new value
        // when that check fires. Today only the test harness changes it (0 == the hold disabled, which
        // keeps the integration tests that exercise OTHER gates on their short polls); a negative value
        // is clamped to 0.
        //   ms — the window in milliseconds.
        void SetStateSettleMs(int64_t ms) noexcept { _stateSettleMs.store(ms < 0 ? 0 : ms); }
        // The settle window currently applied (see SetStateSettleMs). Thread-safe.
        //   returns — the window in milliseconds (0 == disabled).
        int64_t StateSettleMs() const noexcept { return _stateSettleMs.load(); }

        // Agentmaster (MESSAGING.md §21.57.6): install or clear the check a remote prompt passes right before the auto-advance
        // marks it Sent (RemotePreSendCheck). The Telegram service installs it when the bot starts and clears it FIRST when the
        // bot stops; a check already running on the worker finishes with the copy it took (the service waits for it before it
        // frees what the check uses). Only the auto-advance asks it: Send now and the /handover pump are the user's own sends.
        // Thread-safe (the copy is taken under the scheduler's lock and called outside it).
        //   check  — the check; an empty function (or none) clears it.
        //   throws — std::bad_alloc when the copy cannot be allocated (the previous check then stays installed).
        void SetRemotePreSendCheck(RemotePreSendCheck check);

    private:
        void _worker() noexcept;
        void _process(const std::wstring& id);
        // Re-press Enter for any watched session whose just-sent prompt the TUI never submitted
        // (DecideEnterRetry). Runs on the worker thread each poll tick; drains _pending as sessions
        // start their turn / give up. Does its registry I/O OUTSIDE _mtx.
        void _sweepPendingPickups();
        // Agentmaster (DELIVERY.md §17): is this session one whose plan an observed change should START
        // — open, launched (or adopted), not paused, at rest, driven by a bound stdin injector, and
        // holding queued work? The ONE idle-start rule, shared by OnObserved (a session's own change)
        // and _requestHeldAdvances (the global pause was lifted), so the two triggers cannot disagree.
        // It is only a cheap pre-filter: DecideAdvance still makes the real decision on the worker.
        // Reads state / live / started / external / the mode and the queue's OPEN prompts — nothing a
        // SessionRegistry::SnapshotLiveForScan copy leaves out. Takes the registry lock (HasInjector),
        // so never call it under _mtx.
        //   s       — a session snapshot (a lean scan snapshot is enough).
        //   returns — true when an advance should be requested for it.
        //   throws  — nothing beyond std::mutex::lock's std::system_error.
        bool _wantsIdleStart(const SessionInfo& s) const;
        // Agentmaster (the GLOBAL PAUSE — DELIVERY.md §17): request an advance for every live session
        // that _wantsIdleStart, and return how many were requested. Called when the global pause is
        // lifted: every plan the pause held answered "global pause" with nothing scheduled to ask again.
        // Runs on the caller's thread over ONE lean copy of the live sessions (SnapshotLiveForScan — the
        // queue's open prompts only, no transcript texts), then only queues ids; the worker decides.
        //   returns — the number of sessions an advance was requested for.
        //   throws  — std::bad_alloc on allocation failure (the remaining sessions are not requested).
        size_t _requestHeldAdvances();
        // Agentmaster (no-silent-stall): a DecideAdvance that answers None used to leave NO trace, so
        // a queue held by the question-guard / global pause / maxAutoSends / a manual gate was
        // indistinguishable in autorunner.log from a dead scheduler (the "stuck in Pending, log shows
        // nothing" report). _noteAdvanceSkip logs `[advance-skip] <id> (<reason>)` change-deduped per
        // session (the reasons are fixed literals, so equality is exact); _clearAdvanceSkip forgets
        // the session's last reason whenever its plan makes progress (a send / plan-done), so the NEXT
        // stall logs again instead of being swallowed by the dedup.
        void _noteAdvanceSkip(const std::wstring& id, const std::wstring& reason);
        void _clearAdvanceSkip(const std::wstring& id);
        // Agentmaster (send spacing): re-run a session's advance once a TIMED hold expires
        // (AdvancePlan::retryAfterMs). Keeps the EARLIEST scheduled due per session; the worker's
        // wait wakes for it and promotes it into _queue. Without this a spacing-held plan on a
        // quiet session would stall until some unrelated registry notify happened along.
        void _scheduleDeferredAdvance(const std::wstring& id, int64_t delayMs);

        std::shared_ptr<SessionRegistry> _registry;
        std::thread _thread;
        std::mutex _mtx;
        std::condition_variable _cv;
        std::deque<std::wstring> _queue;
        // Session ids whose latest Flight send is awaiting pickup — the Enter-retry watch list.
        // Armed in OnObserved (every send path marks the prompt Sent via the registry, which
        // notifies this observer), drained in _sweepPendingPickups. Guarded by _mtx.
        std::unordered_set<std::wstring> _pending;
        // sessionId -> the last [advance-skip] reason logged for it (the change-dedup state; see
        // _noteAdvanceSkip). Guarded by _mtx; erased on plan progress; wholesale-reset past a
        // generous cap (the Engine.cpp [Unknown]-dedup precedent) so a long run can't grow it.
        std::unordered_map<std::wstring, std::wstring> _lastSkipReason;
        // sessionId -> due NowMs for a deferred re-advance (the send-spacing hold's self-release;
        // _scheduleDeferredAdvance). Guarded by _mtx; one-shot — an entry is erased the moment the
        // worker promotes it into _queue, so it is bounded by the sessions currently spacing-held.
        std::unordered_map<std::wstring, int64_t> _deferred;
        std::atomic<bool> _running{ false };
        // The process-wide Pause-all state (SetGlobalPause). Atomic: DecideAdvance's input is read on the
        // worker while a window's UI thread writes it.
        std::atomic<bool> _globalPause{ false };
        // The listeners SetGlobalPause calls on a real change, with their tokens (AddGlobalPauseObserver).
        // Guarded by _mtx; copied under the lock and called OUTSIDE it, so a listener may call back in.
        std::vector<std::pair<uint64_t, GlobalPauseObserver>> _pauseObservers;
        // The next GlobalPauseObserver token (monotonic, never reused, 0 is "none"). Guarded by _mtx.
        uint64_t _nextPauseObserverId{ 1 };
        // Whether the AUTO-ADVANCE job runs (SetAutoAdvanceEnabled). Enabled by default, and no build
        // disables it since 2026-10-09 (an ordinary release did until then, keeping only the pickup watch).
        std::atomic<bool> _autoAdvance{ true };
        // The STATE SETTLE window handed to DecideAdvance (SetStateSettleMs; DELIVERY.md §16).
        std::atomic<int64_t> _stateSettleMs{ kStateSettleMs };
        // MESSAGING.md §21.57.6: the remote prompt's check before the send (SetRemotePreSendCheck). Guarded by _mtx; held as a
        // shared pointer so the worker can copy it under the lock and call it outside, while the service may clear it at any time.
        std::shared_ptr<const RemotePreSendCheck> _remotePreSendCheck;
    };
}
