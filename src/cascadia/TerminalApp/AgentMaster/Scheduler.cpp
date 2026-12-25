// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later

// Plain C++ engine TU — no WinRT, no precompiled header (vcxproj marks it NotUsing).
#include "Scheduler.h"

#include "ClaudeSpawn.h" // AppendStateLog, NewSessionId-not-needed here
#include "FleetDb.h" // PersistFleetNowDurable — Rule #4: the Sent mark is on the disk before the prompt is typed (SESSIONS_STORE.md §4.4)
#include "SessionRegistry.h"

#include <chrono>

namespace
{
    int64_t NowMs()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::system_clock::now().time_since_epoch())
            .count();
    }
}

namespace Agentmaster
{
    Scheduler::Scheduler(std::shared_ptr<SessionRegistry> registry) :
        _registry{ std::move(registry) }
    {
    }

    Scheduler::~Scheduler()
    {
        Stop();
    }

    void Scheduler::Start()
    {
        bool expected = false;
        if (!_running.compare_exchange_strong(expected, true))
        {
            return;
        }
        _thread = std::thread([this]() noexcept { _worker(); });
    }

    void Scheduler::Stop() noexcept
    {
        if (_running.exchange(false))
        {
            _cv.notify_all();
            if (_thread.joinable())
            {
                _thread.join();
            }
        }
    }

    void Scheduler::RequestAdvance(const std::wstring& sessionId)
    {
        // DELIVERY.md §17: an engine whose auto-advance is off runs the pickup watch only. Dropping the
        // request HERE keeps the queue, the worker's wake-ups and the [advance-skip] trail empty there,
        // instead of deciding and logging for a job that is switched off. (No build switches it off
        // since 2026-10-09 — until then an ordinary release did; the switch stays for the test harness
        // and as the place a kill switch would go.)
        if (!_autoAdvance.load())
        {
            return;
        }
        {
            std::lock_guard lk{ _mtx };
            // Dedup: one pending advance per session is enough — _process always re-reads the
            // latest state, so collapsing a burst of observed changes (the idle-plan trigger
            // can fire on every mutation) loses nothing and keeps the queue from piling up.
            for (const auto& q : _queue)
            {
                if (q == sessionId)
                {
                    return;
                }
            }
            _queue.push_back(sessionId);
        }
        _cv.notify_one();
    }

    void Scheduler::_worker() noexcept
    {
        for (;;)
        {
            std::wstring id;
            bool haveAdvance = false;
            {
                std::unique_lock lk{ _mtx };
                const auto ready = [this] { return !_running.load() || !_queue.empty(); };
                // Agentmaster (send spacing): promote DUE deferred re-advances into the queue (a
                // spacing hold's timed self-release — _scheduleDeferredAdvance), and remember the
                // earliest still-future due so the wait below wakes for it. One-shot: promoted
                // entries are erased here; RequestAdvance's dedup shape is mirrored inline.
                const int64_t dnow = NowMs();
                int64_t nextDueMs = 0;
                for (auto it = _deferred.begin(); it != _deferred.end();)
                {
                    if (it->second <= dnow)
                    {
                        bool queued = false;
                        for (const auto& q : _queue)
                        {
                            if (q == it->first)
                            {
                                queued = true;
                                break;
                            }
                        }
                        if (!queued)
                        {
                            _queue.push_back(it->first);
                        }
                        it = _deferred.erase(it);
                    }
                    else
                    {
                        if (nextDueMs == 0 || it->second < nextDueMs)
                        {
                            nextDueMs = it->second;
                        }
                        ++it;
                    }
                }
                if (_queue.empty())
                {
                    if (_pending.empty() && nextDueMs == 0)
                    {
                        // IDLE: nothing queued, nothing watched, nothing deferred. Sleep until there is
                        // work of ANY of the three kinds — not only a queued advance (DELIVERY.md §17).
                        // OnObserved arms the pickup watch from whichever thread notified (a window's
                        // UI thread for a Send-now or the /handover pump) and signals this condition
                        // variable; with the advance-only predicate `ready` that signal was re-checked,
                        // found false and slept through, so the Enter-retry sweep did not start until
                        // some later advance request (another session's turn-complete) happened to wake
                        // the worker — and in an engine whose auto-advance is off, where no advance is
                        // ever requested (an ordinary release until 2026-10-09), it would never have
                        // started at all. The timed wait below keeps `ready`: once
                        // a watch exists it must sleep its whole poll interval, not spin.
                        _cv.wait(lk, [this] { return !_running.load() || !_queue.empty() || !_pending.empty() || !_deferred.empty(); });
                    }
                    else
                    {
                        // A Flight send is awaiting pickup (poll cadence, so the Enter-retry sweep
                        // keeps running) and/or a deferred re-advance is scheduled (wake at its due
                        // time, whichever is sooner). Spurious early wakes just run an extra cheap
                        // pass; the predicate still gates real work. A timed-out wake falls through
                        // with no advance — the NEXT iteration's promote pass picks up the due entry.
                        int64_t waitMs = _pending.empty() ? (nextDueMs - dnow) : kEnterRetryPollMs;
                        if (!_pending.empty() && nextDueMs != 0 && (nextDueMs - dnow) < waitMs)
                        {
                            waitMs = nextDueMs - dnow;
                        }
                        if (waitMs < 1)
                        {
                            waitMs = 1;
                        }
                        _cv.wait_for(lk, std::chrono::milliseconds(waitMs), ready);
                    }
                }
                if (!_running.load() && _queue.empty())
                {
                    return;
                }
                if (!_queue.empty())
                {
                    id = std::move(_queue.front());
                    _queue.pop_front();
                    haveAdvance = true;
                }
            }
            if (haveAdvance)
            {
                try
                {
                    _process(id);
                }
                catch (...)
                {
                    // Forensics: the autorunner's advance. A throw drops THIS advance — the queue
                    // just never moves for that session and no backstop reports why.
                    LogSwallowedException(L"Scheduler::_worker (_process)");
                }
            }
            // Always sweep the Enter-retry watch list (cheap no-op when empty); a _process above may
            // have just armed a fresh send, and a timed wake lands here with no advance to process.
            try
            {
                _sweepPendingPickups();
            }
            catch (...)
            {
                // Forensics: the Enter-retry sweep (the "TUI ate my submit Enter" backstop). A throw
                // here disables the rescue, so an eaten CR strands the prompt typed-but-unsubmitted.
                LogSwallowedException(L"Scheduler::_sweepPendingPickups");
            }
        }
    }

    void Scheduler::_sweepPendingPickups()
    {
        // Snapshot the watch list (cheap id copy), then do all registry I/O OUTSIDE _mtx — Inject /
        // Update reach the ConPTY + fire observers (re-entering OnObserved on this very thread), which
        // must not happen under our lock.
        std::vector<std::wstring> ids;
        {
            std::lock_guard lk{ _mtx };
            ids.assign(_pending.begin(), _pending.end());
        }
        if (ids.empty())
        {
            return;
        }
        const int64_t now = NowMs();
        std::vector<std::wstring> done; // ids to drop from the watch (turn started / gave up / gone)
        for (const auto& id : ids)
        {
            const auto s = _registry->Get(id);
            if (!s)
            {
                done.push_back(id);
                continue;
            }
            const auto plan = DecideEnterRetry(*s, now, _registry->HasInjector(id));
            if (plan.action == EnterRetryAction::None)
            {
                done.push_back(id); // the turn started (or nothing awaits pickup) — stop watching
            }
            else if (plan.action == EnterRetryAction::GiveUp)
            {
                done.push_back(id);
                // Agentmaster (#4): the submit never landed after kEnterRetryMax presses. Don't leave a
                // phantom Sent (it reads as delivered but isn't) and don't let autorunner advance past a
                // broken step: mark the prompt Failed and PAUSE this session's autorunner (mirrors the
                // stopOnError backstop). The user fixes the cause, then Send-now / re-arms autorunner.
                // (Rolling back to Pending would just re-send and be re-eaten — an infinite loop.)
                // The pause belongs to the verdict (DELIVERY.md §22): an echo that lands between the decision above
                // and this update leaves the prompt delivered, and then nothing may be paused. Until 2026-12-25 the
                // runner was paused whether or not a prompt was still there to fail.
                bool failed = false;
                _registry->Update(id, [&](SessionInfo& ss) {
                    for (auto& p : ss.queue)
                    {
                        if (p.id == plan.promptId && p.status == PromptStatus::Sent && !p.echoed)
                        {
                            p.status = PromptStatus::Failed;
                            PauseForUndeliveredPrompt(ss.autorunner, p.id); // §14, §22: sticky (no resume on the next message), and on record
                            failed = true;
                            break;
                        }
                    }
                });
                if (failed)
                {
                    AppendStateLog(L"autorunner.log",
                                   L"[enter-retry-giveup] " + id + L" (turn never started after " +
                                       std::to_wstring(kEnterRetryMax) + L" Enter retries; marked Failed, autorunner paused)\n");
                }
            }
            else if (plan.action == EnterRetryAction::Retry)
            {
                // Re-press a LONE Enter — never the prompt text (it is already typed in Claude's box;
                // resending it would duplicate the message).
                //
                // Agentmaster (DELIVERY_PLAN.md R8 — the VERIFIED PRESSER): with a hosting-window
                // presser bound, the press routes through a LIVE box read at press time — pressed
                // only into a verified-Empty box or one holding the watched prompt; a Foreign /
                // NoBox / MenuOpen read REFUSES (an Enter into a menu SELECTS the highlighted
                // option) and refreshes the registry facts so the next DecideEnterRetry waits. The
                // attempt is spent either way (below) — a refused press must surface through the
                // give-up ladder, never retry silently forever. No presser bound (tests/CLI) keeps
                // the historical raw inject.
                std::wstring watchedText;
                for (const auto& p : s->queue)
                {
                    if (p.id == plan.promptId)
                    {
                        watchedText = p.text;
                        break;
                    }
                }
                if (!_registry->PressEnterVerified(id, plan.promptId, watchedText))
                {
                    const bool delivered = _registry->Inject(id, L"\r");
                    if (!delivered)
                    {
                        done.push_back(id); // injector vanished (tab closing) — stop watching
                        continue;
                    }
                }
                // Bump the counter + RESTART the echo/pickup window from this Enter: when a late press
                // finally submits, its UserPromptSubmit echo must land within kEchoWindowMs of the
                // (refreshed) sentAt or the registry would mis-record it as a fresh Typed prompt. The
                // still-Sent-and-unechoed guard avoids clobbering a prompt that got picked up between
                // the DecideEnterRetry read above and this Update.
                uint32_t attempt = 0;
                _registry->Update(id, [&](SessionInfo& ss) {
                    for (auto& p : ss.queue)
                    {
                        if (p.id == plan.promptId && p.status == PromptStatus::Sent && !p.echoed)
                        {
                            p.enterRetries += 1;
                            p.sentAtUnixMs = now;
                            attempt = p.enterRetries;
                            break;
                        }
                    }
                });
                AppendStateLog(L"autorunner.log",
                               L"[enter-retry] " + id + L" press " + std::to_wstring(attempt) + L"/" +
                                   std::to_wstring(kEnterRetryMax) + L"\n");
            }
            // EnterRetryAction::Waiting -> keep watching (not yet due)
        }
        if (!done.empty())
        {
            std::lock_guard lk{ _mtx };
            for (const auto& id : done)
            {
                _pending.erase(id);
            }
        }
    }

    void Scheduler::_noteAdvanceSkip(const std::wstring& id, const std::wstring& reason)
    {
        {
            std::lock_guard lk{ _mtx };
            // Bounded like the [Unknown]-dedup precedent (Engine.cpp): past a generous cap, reset
            // wholesale before admitting a NEW id — the cost is one repeat [advance-skip] line per
            // still-stuck session while the dedup re-primes, nothing next to unbounded growth.
            if (_lastSkipReason.size() > 256 && _lastSkipReason.find(id) == _lastSkipReason.end())
            {
                _lastSkipReason.clear();
            }
            auto& prev = _lastSkipReason[id];
            if (prev == reason)
            {
                return; // same stall as last time — already on record
            }
            prev = reason;
        }
        AppendStateLog(L"autorunner.log", L"[advance-skip] " + id + L" (" + reason + L")\n");
    }

    void Scheduler::_clearAdvanceSkip(const std::wstring& id)
    {
        std::lock_guard lk{ _mtx };
        _lastSkipReason.erase(id);
    }

    void Scheduler::_scheduleDeferredAdvance(const std::wstring& id, int64_t delayMs)
    {
        if (delayMs < 1)
        {
            delayMs = 1;
        }
        const int64_t due = NowMs() + delayMs;
        {
            std::lock_guard lk{ _mtx };
            const auto it = _deferred.find(id);
            if (it != _deferred.end() && it->second <= due)
            {
                return; // an earlier (or equal) re-check is already scheduled — keep it
            }
            _deferred[id] = due;
        }
        _cv.notify_one(); // re-aim the worker's wait at the new (earlier) due time
    }

    void Scheduler::_process(const std::wstring& id)
    {
        // The belt behind RequestAdvance's gate (DELIVERY.md §17): an advance queued just before the
        // auto-advance was disabled, or a deferred re-check promoted by the worker, must not send.
        if (!_autoAdvance.load())
        {
            return;
        }
        auto s = _registry->Get(id);
        if (!s)
        {
            return;
        }

        // The question-guard is transient: once a turn ends WITHOUT a trailing question,
        // un-hold anything the guard parked so the plan resumes.
        //
        // ⚠ Change-gated on the SNAPSHOT (the notify-loop guard, 2026-07-25 release freeze):
        // SessionRegistry::Update _notify's UNCONDITIONALLY — it cannot diff an opaque mutate — so
        // calling it here with a no-op lambda (no Held prompt exists, the overwhelming steady state)
        // re-notified every observer on EVERY _process pass. OnObserved re-requests an advance for
        // any idle session with Pending work, so that no-op notify alone closed a
        // notify -> OnObserved -> RequestAdvance -> _process cycle (it even ignores the global
        // pause, whose DecideAdvance early-return sits AFTER this block). Only touch the registry
        // when a Held prompt is actually there to rehabilitate — the codebase's callers-gate-on-
        // change discipline (SetStarted / SetPendingInput / ObserveClaude).
        if (!s->lastMessageWasQuestion)
        {
            bool anyHeld = false;
            for (const auto& p : s->queue)
            {
                if (p.status == PromptStatus::Held)
                {
                    anyHeld = true;
                    break;
                }
            }
            if (anyHeld)
            {
                _registry->Update(id, [&](SessionInfo& ss) {
                    for (auto& p : ss.queue)
                    {
                        if (p.status == PromptStatus::Held)
                        {
                            p.status = PromptStatus::Pending;
                        }
                    }
                });
                s = _registry->Get(id);
                if (!s)
                {
                    return;
                }
            }
        }

        // The configured STATE SETTLE window rides along (DELIVERY.md §16) — read per decision, so a
        // SetStateSettleMs change applies at the next advance without touching any queued state.
        auto plan = DecideAdvance(*s, NowMs(), _registry->LastHumanInputUnixMs(id), _globalPause.load(), _stateSettleMs.load());

        if (plan.action == AdvanceAction::Send)
        {
            // Throttle off the bridge: this runs on the scheduler thread, so sleeping is
            // fine. Re-decide afterwards in case state changed (human typed, paused, etc.).
            const auto throttle = s->autorunner.throttleMs;
            if (throttle > 0)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(throttle));
            }
            auto s2 = _registry->Get(id);
            if (!s2)
            {
                return;
            }
            // Re-decided under the SAME rules after the throttle sleep — the settle window included, so a
            // status change that landed during the sleep re-arms the hold instead of sending through it.
            auto plan2 = DecideAdvance(*s2, NowMs(), _registry->LastHumanInputUnixMs(id), _globalPause.load(), _stateSettleMs.load());
            // Agentmaster (MESSAGING.md §21.57.6 — a message deleted in Telegram is left out): a REMOTE prompt passes the
            // Telegram service's check before it is marked Sent. The check may take seconds (one paced Telegram call) and may
            // remove the prompt (or a deleted part of a merged one), so the plan is decided AGAIN after every check — the state
            // may have moved meanwhile — and a plan that now names ANOTHER remote prompt is checked in turn. Bounded: a prompt is
            // checked once per pass, and after kMaxRemotePreSendChecks rounds the plan goes as decided (a stray send costs less
            // than a stalled queue). The check is copied under the lock and called outside it (it may call into the registry).
            {
                std::shared_ptr<const RemotePreSendCheck> check;
                {
                    std::lock_guard lk{ _mtx };
                    check = _remotePreSendCheck;
                }
                constexpr int kMaxRemotePreSendChecks = 4;
                std::unordered_set<std::wstring> checkedIds;
                for (int round = 0; check && *check && round < kMaxRemotePreSendChecks; ++round)
                {
                    if (plan2.action != AdvanceAction::Send || plan2.promptIndex >= s2->queue.size())
                    {
                        break;
                    }
                    const QueuedPrompt candidate = s2->queue[plan2.promptIndex]; // a COPY: s2 is replaced below
                    if (candidate.remoteSource.empty() || !checkedIds.insert(candidate.id).second)
                    {
                        break; // not a remote prompt, or this pass checked it already (it was kept): send it
                    }
                    bool keep = true;
                    try
                    {
                        keep = (*check)(id, candidate);
                    }
                    catch (...)
                    {
                        // Rule #18. Recovery: the prompt goes as planned — the check could not tell, and a lost prompt costs
                        // more than a stray one.
                        LogSwallowedException(L"Scheduler::_process (the remote prompt's pre-send check)");
                        keep = true;
                    }
                    s2 = _registry->Get(id);
                    if (!s2)
                    {
                        return;
                    }
                    plan2 = DecideAdvance(*s2, NowMs(), _registry->LastHumanInputUnixMs(id), _globalPause.load(), _stateSettleMs.load());
                    if (!keep)
                    {
                        AppendStateLog(L"autorunner.log", L"[pre-send] " + id + L" a remote prompt's message was deleted in Telegram: left out, the plan decided again\n");
                    }
                }
            }
            if (plan2.action == AdvanceAction::Send)
            {
                std::wstring text;
                std::wstring promptId; // PENDING_INPUT.md §9: what an aborted draft swap rolls back
                // Agentmaster (DELIVERY.md): resolve the target BY ID from the snapshot the plan was
                // decided on, then mutate by id — a bare index could be redirected onto a DIFFERENT
                // Pending prompt by a concurrent queue reorder/delete during the throttle sleep
                // above (the status re-check alone can't tell "the same slot, another prompt").
                if (plan2.promptIndex < s2->queue.size())
                {
                    promptId = s2->queue[plan2.promptIndex].id;
                }
                _registry->Update(id, [&](SessionInfo& ss) {
                    for (auto& p : ss.queue)
                    {
                        if (p.id == promptId && p.status == PromptStatus::Pending)
                        {
                            text = p.text;
                            p.status = PromptStatus::Sent;
                            p.sentAtUnixMs = NowMs();
                            p.attempts += 1;
                            p.echoed = false; // await this injection's UserPromptSubmit echo
                            p.enterRetries = 0; // fresh send -> reset the Enter-retry watch (Scheduler.h)
                            p.injectedAtUnixMs = 0; // fresh send -> injection evidence pending (DELIVERY.md §12)
                            ss.autorunner.autoSendsThisRun += 1;
                            break;
                        }
                    }
                });
                // The plan progressed (a send is being attempted): drop the change-dedup state so a
                // LATER stall on this session logs its [advance-skip] afresh.
                _clearAdvanceSkip(id);
                if (!text.empty())
                {
                    // Inject + submit via a bracketed paste so a multi-line body lands as ONE message
                    // (BuildPromptSubmission, #6) instead of submitting on the first embedded line break.
                    // Idempotent: the prompt is already marked Sent above, so a duplicate advance won't resend.
                    // Agentmaster (PENDING_INPUT.md §9): through SubmitPrompt, the ONE send seam — with a
                    // hosting window bound it performs the DRAFT SWAP first (take the user's unsent draft
                    // out of the box, send, put it back) instead of pasting this prompt on top of it; with
                    // none bound it IS the Inject(BuildPromptSubmission(...)) call this replaced. `true`
                    // here means "accepted": an asynchronous swap that later aborts rolls the prompt back
                    // itself (RollbackPromptToPending), so the queue stays honest either way.
                    // Agentmaster (Rule #4 — SESSIONS_STORE.md §4.4): the Sent mark above is ON THE DISK before
                    // anything is typed (synchronous=FULL, this worker thread, ~3 ms), so a crash between the two
                    // can never restore the prompt as Pending and send it a second time. A commit that failed types
                    // nothing: the prompt takes the undelivered path below, back to Pending.
                    const bool saved = PersistFleetNowDurable();
                    const bool delivered = saved && _registry->SubmitPrompt({ id, promptId, text, true });
                    if (delivered)
                    {
                        AppendStateLog(L"autorunner.log", L"[send] " + id + L" #" + std::to_wstring(plan2.promptIndex) + L"\n");
                    }
                    else
                    {
                        // No stdin injector bound yet (a restored session's plan bootstrapping from
                        // Idle before its ConPTY is wired), OR the delivery gate declined a racing
                        // second submit (DELIVERY.md — a Send-now landed between our decide and the
                        // seam), OR the Sent mark could not be saved. Roll the prompt back to Pending
                        // (Rule #4: never strand a phantom Sent) so it re-fires on the injector bind /
                        // the gate's close notify / the next advance — BY ID, matching the mark above.
                        _registry->Update(id, [&](SessionInfo& ss) {
                            for (auto& p : ss.queue)
                            {
                                if (p.id == promptId && p.status == PromptStatus::Sent)
                                {
                                    p.status = PromptStatus::Pending;
                                    p.echoed = false;
                                    p.injectedAtUnixMs = 0; // DELIVERY.md §12
                                    if (p.attempts > 0)
                                    {
                                        p.attempts -= 1;
                                    }
                                    if (ss.autorunner.autoSendsThisRun > 0)
                                    {
                                        ss.autorunner.autoSendsThisRun -= 1;
                                    }
                                    break;
                                }
                            }
                        });
                        AppendStateLog(L"autorunner.log", L"[send-deferred] " + id +
                                                              (saved ? std::wstring{ L" (not delivered: no injector, or the box is owned - rolled back to Pending)\n" } :
                                                                       std::wstring{ L" (the Sent mark could not be saved to the fleet store - nothing typed, rolled back to Pending)\n" }));
                    }
                }
                return;
            }
            // Fall through to handle the re-decided plan: the state changed during the throttle sleep
            // (a status change re-armed the settle hold, the session was paused, the tab was parked),
            // so the switch below records why the send did not happen and schedules a timed re-check.
            plan = plan2;
        }

        switch (plan.action)
        {
        case AdvanceAction::Hold:
            // LEGACY / unreached: DecideAdvance no longer returns Hold — a pending question now
            // leaves the prompt Pending (it stays queued and waits, like a Running mid-turn).
            // Retained defensively so the switch stays exhaustive; if it ever fired again it would
            // re-create the strand bug this case once caused.
            _registry->Update(id, [&](SessionInfo& ss) {
                if (plan.promptIndex < ss.queue.size() && ss.queue[plan.promptIndex].status == PromptStatus::Pending)
                {
                    ss.queue[plan.promptIndex].status = PromptStatus::Held;
                }
            });
            AppendStateLog(L"autorunner.log", L"[hold] " + id + L" (" + plan.reason + L")\n");
            break;
        // (The AwaitConfirm case — arm a SemiAuto one-click confirm — went away with that mode. Its
        // lesson stays valid for every case here: SessionRegistry::Update notifies UNCONDITIONALLY and
        // OnObserved answers a notify with another advance request, so a case that writes the registry
        // on a pass that changes nothing closes a notify -> advance -> write loop. That loop was the
        // 2026-07-25 release freeze: 137k+ [await-confirm] lines in 5 minutes.)
        case AdvanceAction::PlanDone:
            AppendStateLog(L"autorunner.log", L"[plan-done] " + id + L"\n");
            _clearAdvanceSkip(id); // progress: the queue drained
            break;
        case AdvanceAction::None:
            // Agentmaster (no-silent-stall): record WHY the queue did not move — the question-guard,
            // global pause, maxAutoSends, a manual gate, not-ready, the pickup guard. Change-deduped
            // per session (_noteAdvanceSkip), so a held queue costs one line per distinct stall, not
            // one per advance request — and "stuck Pending forever" is finally diagnosable from
            // autorunner.log alone.
            if (!plan.reason.empty())
            {
                _noteAdvanceSkip(id, plan.reason);
            }
            // Agentmaster (send spacing / state settle): a TIMED hold (retryAfterMs — the minimum send
            // spacing, and the STATE SETTLE window, DELIVERY.md §16) self-releases: schedule the
            // re-decide for its expiry. Every OTHER None reason has an external re-trigger (a hook, a
            // notify, the gate's close, the box-state release, a dormant tab's start — SetStarted
            // notifies — and the global pause's resume, which re-requests every held plan itself:
            // SetGlobalPause, DELIVERY.md §17); a timed window on a quiet session has
            // none — without this the plan would stall until some unrelated registry mutation happened
            // along. A status change during a settle window needs nothing special here: the re-decide at
            // the old expiry reads the moved anchor and schedules the new one (the deferred map keeps the
            // EARLIEST due, so an early wake costs one cheap re-decide, never a late send).
            if (plan.retryAfterMs > 0)
            {
                _scheduleDeferredAdvance(id, plan.retryAfterMs);
            }
            break;
        case AdvanceAction::Send: // (already handled / state changed away from Send)
        default:
            break;
        }
    }

    void Scheduler::OnObserved(const SessionInfo& s)
    {
        // Enter-retry watch (DecideEnterRetry): arm the watch whenever a session has a Flight send
        // awaiting pickup. EVERY send path — the auto-send below, the Manager's manual Send-now AND
        // the /handover paste pump — marks the prompt Sent through the registry, which notifies this
        // observer, so no send path needs to know about the retry mechanism. Independent of autorunner
        // mode (a manual Send-now with autorunner Off must still submit reliably), of the auto-advance
        // switch (an engine with the auto-advance off still sends: a /handover paste and a Send-now
        // need the rescue just the same — DELIVERY.md §17) and of the early returns below, so it sits
        // first. The worker sweep drains the watch as turns start / give up.
        {
            const auto rp = DecideEnterRetry(s, NowMs(), _registry->HasInjector(s.id));
            if (rp.action == EnterRetryAction::Waiting || rp.action == EnterRetryAction::Retry)
            {
                bool added = false;
                {
                    std::lock_guard lk{ _mtx };
                    added = _pending.insert(s.id).second;
                }
                if (added)
                {
                    _cv.notify_one(); // wake the worker to begin polling this send for pickup
                }
            }
        }

        // DELIVERY.md §17: everything below DRIVES a session's queue — the Prompt Queue Runner's
        // auto-advance. An engine whose auto-advance is off stops here: it must neither change a
        // session's mode (stopOnError) nor request an advance, since nothing there ever auto-sends.
        // (The app's engine always has it on since 2026-10-09; see SetAutoAdvanceEnabled.)
        if (!_autoAdvance.load())
        {
            return;
        }

        // The ERROR HOLD ends (DELIVERY.md §22): the session whose error made the backstop below pause its runner
        // works again, so the runner takes its mode back. Every change of a session passes here, so whatever
        // healed it — a message the user typed, a Restart, the restore wake, the automatic restart — needs no
        // call of its own. Decided again inside the update, because this snapshot can be older than the record:
        // the user may have picked a mode since, or the session failed once more.
        if (ErrorHoldEnds(s))
        {
            AutorunnerMode resumed = AutorunnerMode::Off;
            _registry->Update(s.id, [&resumed](SessionInfo& ss) {
                if (ErrorHoldEnds(ss))
                {
                    resumed = ResumeErrorHold(ss.autorunner);
                }
            });
            if (resumed != AutorunnerMode::Off)
            {
                AppendStateLog(L"autorunner.log",
                               L"[stop-on-error] resumed " + s.id + L" (Off -> " + AutorunnerModeLabel(resumed) + L": the session is out of Error)\n");
            }
            return; // the update notified, and that pass — with the mode back — is the one that asks for the advance
        }

        // stopOnError backstop: a turn that ended in Error pauses the plan. A runner that is Off already has
        // nothing to pause, an INTERRUPT-HELD one (DELIVERY.md §14 — its resume waits for the user's next message)
        // included: that message starts a turn, and a turn that fails too pauses the runner then. ⚠ Until 2026-12-25
        // an error turned the hold into a plain Off, which nothing ended and no surface could explain.
        if (s.state == SessionState::Error && s.autorunner.stopOnError && s.autorunner.mode != AutorunnerMode::Off)
        {
            bool paused = false;
            _registry->Update(s.id, [&paused](SessionInfo& ss) {
                if (ss.state != SessionState::Error || ss.autorunner.mode == AutorunnerMode::Off)
                {
                    return; // since this snapshot was taken it went on (the error is over), or something else paused the runner
                }
                // Agentmaster (the ERROR HOLD — DELIVERY.md §22): remember what this pause takes away, and in which Error
                // episode, so the runner gets it back once the session works again (ErrorHoldEnds, above; the automatic
                // restart's own give-back, ShouldGiveRunnerBackAfterSeries, reads it too). Written AFTER
                // ClearInterruptHold, which forgets it: every later mode decision goes through that function and cancels
                // the give-back.
                const AutorunnerMode pausedFrom = ss.autorunner.mode;
                ss.autorunner.mode = AutorunnerMode::Off;
                ClearInterruptHold(ss.autorunner);
                ss.autorunner.stopOnErrorPausedMode = pausedFrom;
                ss.autorunner.stopOnErrorPausedEpisodeMs = ss.stateChangedAtUnixMs;
                paused = true;
            });
            if (paused)
            {
                AppendStateLog(L"autorunner.log", L"[stop-on-error] paused " + s.id + L"\n");
            }
            return;
        }

        // Drive the plan from observed changes, not only the Stop hook: a managed session
        // sitting Idle/WaitingForInput with autorunner on and something Pending (just resumed,
        // or you just enabled autorunner / added a prompt) should START consuming. Without this
        // a resumed-Idle session would wait forever — it never emits a Stop to trigger an
        // advance. DecideAdvance + the pickup guard keep it to one prompt per turn, and
        // RequestAdvance dedups the burst. The rule itself is _wantsIdleStart (shared with the
        // global-pause resume, which needs exactly the same test for every live session at once).
        if (_wantsIdleStart(s))
        {
            RequestAdvance(s.id);
        }
    }

    bool Scheduler::_wantsIdleStart(const SessionInfo& s) const
    {
        // The gate is CONTROLLABILITY (HasInjector — do we hold this session's stdin?), NOT
        // provenance (s.external — did we launch it?). The two diverge for an ADOPTED session:
        // a claude typed into a `+` tab is external=true yet, once adopted, is bound an injector
        // and is fully drivable. Gating on !s.external used to skip every adopted session here,
        // so toggling Autorunner Off→back (a UI Update that fires no hook, hence no Stop-seam
        // advance) never started consuming its queue — the "switching autorunner off and back,
        // pending messages are not sent" bug. An observe-only external (no injector) and an
        // ARCHIVED session (!live, loads from disk Idle possibly with mode=Full + Pending) both
        // lack an injector, so HasInjector is false and they are still correctly skipped — no
        // churn on the deferred-send path until the user restores/adopts them.
        //
        // Agentmaster (dormant re-homed tab): ALSO require the session to have STARTED (its ConPTY/claude
        // has actually launched) OR be external. A window-restored BACKGROUND tab is live=true +
        // injector-bound but DORMANT — WT starts a background tab's child LAZILY (only on its first
        // layout, i.e. when the tab is first shown) — so injecting a queued prompt now writes into a
        // connection whose claude has NOT launched: the submit is lost, the Enter-retry watchdog then
        // gives up and marks the prompt Failed + PAUSES the plan (a phantom failure on every reopen).
        // Defer until the tab actually starts: SetStarted(true) (fired the instant the control
        // initializes — on focus, or an in-place Activate) _notify's this observer, so the plan resumes
        // exactly then with nothing lost. `started` is MEANINGLESS for an external session (we track no
        // control for it — left false though the adopted claude IS running), so the `|| s.external`
        // carve-out keeps adopted sessions drivable (mirrors the `!started && !external` "dormant"
        // definition the tab-strip status dot uses). DecideAdvance repeats the open + started test
        // (DELIVERY.md §17), because a timed re-check reaches it without passing through here.
        // MESSAGING.md D30: a remote prompt (typed in the session's Telegram topic) starts a Paused session's
        // queue too — DecideAdvance lets it through the mode gate, so the idle-start trigger must as well.
        if (!(s.live && (s.started || s.external) && (s.autorunner.mode != AutorunnerMode::Off || NextPromptIsRemote(s)) &&
              (s.state == SessionState::Idle || s.state == SessionState::WaitingForInput) &&
              _registry->HasInjector(s.id)))
        {
            return false;
        }
        for (const auto& p : s.queue)
        {
            // Pending = ready to (re)consider. Held = a question-guard hold persisted by an
            // older build (current builds never park a prompt in Held — the guard keeps it
            // Pending instead): include it so _process's un-hold recovery is reachable and a
            // stranded Held prompt rehabilitates to Pending once the question clears, rather
            // than sitting dead forever (OnObserved is the only re-trigger for an idle session).
            if (p.status == PromptStatus::Pending || p.status == PromptStatus::Held)
            {
                return true;
            }
        }
        return false;
    }

    size_t Scheduler::_requestHeldAdvances()
    {
        // ONE lean copy of the live sessions (the queue's open prompts, no transcript texts) is all
        // _wantsIdleStart reads; the worker re-reads each requested session in full before it decides.
        // Agentmaster (PRESSURE_POINTS.md §6): the SHARED lean records — the scanner's own per-pass copies, so a record
        // nobody wrote since is not copied again here.
        size_t requested = 0;
        for (const auto& sp : _registry->SharedLiveForScan())
        {
            const SessionInfo& s = *sp;
            if (_wantsIdleStart(s))
            {
                RequestAdvance(s.id);
                ++requested;
            }
        }
        return requested;
    }

    void Scheduler::SetGlobalPause(bool paused)
    {
        // Change-gated on the atomic itself: two windows clicking at once produce exactly one real
        // change each way, and a repeated "pause" neither logs nor notifies.
        if (_globalPause.exchange(paused) == paused)
        {
            return;
        }
        // The observers first, so every window's button repaints before the advances start to move.
        // Copied under the lock and called outside it: a listener may add or remove observers.
        std::vector<GlobalPauseObserver> observers;
        {
            std::lock_guard lk{ _mtx };
            observers.reserve(_pauseObservers.size());
            for (const auto& o : _pauseObservers)
            {
                observers.push_back(o.second);
            }
        }
        for (const auto& observer : observers)
        {
            try
            {
                observer(paused);
            }
            catch (...)
            {
                // Rule #18: one window's failing listener (a dispatcher that is going away) must not
                // cost the other windows their repaint, nor the resume its re-request below.
                LogSwallowedException(L"Scheduler::SetGlobalPause observer");
            }
        }
        if (paused)
        {
            AppendStateLog(L"autorunner.log", L"[pause-all] on (every session's automatic send is held; per-session modes are unchanged)\n");
            return;
        }
        // RESUME: a plan the pause held answered "global pause" with no timed re-check, so nothing
        // would ask again on a quiet session. Ask now for every session that is ready with queued work.
        const size_t requested = _requestHeldAdvances();
        AppendStateLog(L"autorunner.log", L"[pause-all] off (re-requested an advance for " + std::to_wstring(requested) + L" session(s) with queued work)\n");
    }

    uint64_t Scheduler::AddGlobalPauseObserver(GlobalPauseObserver observer)
    {
        if (!observer)
        {
            return 0; // nothing to call — and 0 is the "no token" value RemoveGlobalPauseObserver ignores
        }
        std::lock_guard lk{ _mtx };
        const uint64_t token = _nextPauseObserverId++;
        _pauseObservers.emplace_back(token, std::move(observer));
        return token;
    }

    void Scheduler::RemoveGlobalPauseObserver(uint64_t token)
    {
        if (token == 0)
        {
            return;
        }
        std::lock_guard lk{ _mtx };
        for (auto it = _pauseObservers.begin(); it != _pauseObservers.end(); ++it)
        {
            if (it->first == token)
            {
                _pauseObservers.erase(it);
                return;
            }
        }
    }

    void Scheduler::SetRemotePreSendCheck(RemotePreSendCheck check)
    {
        // The new copy is made BEFORE the lock (an allocation failure throws and leaves the installed check as it was); the swap
        // under the lock is all the worker can race with — it copies the pointer under the same lock and calls its own copy.
        std::shared_ptr<const RemotePreSendCheck> next = check ? std::make_shared<const RemotePreSendCheck>(std::move(check)) : nullptr;
        std::lock_guard lk{ _mtx };
        _remotePreSendCheck = std::move(next);
    }
}
