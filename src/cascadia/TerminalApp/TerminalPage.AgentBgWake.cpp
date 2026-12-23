// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the BACKGROUND-WORK WAKE, the window's half (HOOKS.md "Background work a restart stopped — the wake"; the
// reading is AgentMaster/BackgroundWorkWake.h, the send is the agentmaster-link mod's `submit` over the session link).
//
// A turn can end while background work it started still runs (a run_in_background shell, a Monitor watch, a background
// agent), with the model waiting for that work's completion to wake it. A restart ends the work with its claude.exe, and the
// resumed claude's notice ("… didn't finish before the previous session ended", shouldQuery: false) wakes nothing: on the
// user's 12-04 fleet such sessions sat idle for hours until the user typed "Keep preparing" or "Kindly complete".
//
// The window that starts a claude again on its session's OWN conversation ARMS a watch (_ArmBackgroundWorkWake, from the
// resume, restart and park seams; never a fork). A tab whose claude starts later (a reopened window's dormant tabs) keeps its
// watch DORMANT, apart from the swept ones, so hundreds of them cost the liveness tick nothing. Once the tab's connection
// started, the liveness tick reads the transcript on a worker — only when the file grew — until Claude Code's own notice is
// there, and decides with PlanBackgroundWake: the
// stopped work was started by the LAST turn (the user's pick), the turn ended (not the user's Esc, not cut mid-step), and
// nothing went on after the notice (no continued turn, no prompt). Then, once the session RESTS (Idle / Waiting-for-you for a
// few seconds, no delivery holding its box, its link live), a final read confirms nothing moved and the worker sends the
// session link command `submit` {text: "Resume", context: [what stopped]}: the mod submits "Resume" as its own prompt (the
// model reads it framed as the plugin's message) and attaches the context as UserPromptSubmit additionalContext (a
// system-reminder the user never sees). Every outcome is one [bg-wake] line in hooks.log; a session that is not woken says
// why (older work, a turn ran, your Esc, …) — except the silent common case, a resume that stopped nothing.

#include "pch.h"
#include "TerminalPage.h"

#include "AgentAutomation.h" // AgentStateWord — the log's word for the state a session did not rest from
#include "AgentCatchLog.h" // AgentLogCaughtException (Rule #18)
#include "AgentMaster/BackgroundWorkWake.h" // PlanBackgroundWakeForTranscript, BackgroundWakeContext, BackgroundWakeLinkCommand, …
#include "AgentMaster/ClaudeSpawn.h" // AppendStateLog, ShortId, LookupClaudeTranscriptPath
#include "AgentMaster/SessionLink.h" // Link::SharedSessionLink — the agentmaster-link mod's end of the session link
#include "AgentMaster/SessionRegistry.h"

namespace
{
    // After the tab's connection started, how long the watch waits for Claude Code's notice. The new claude writes it while it
    // loads the conversation, seconds after its start; the margin covers a slow start (pwsh, the conversation hold's 3-s grace,
    // a busy PC). A resume that stopped nothing ends here, silently — the common case.
    constexpr int64_t kBgWakeNoticeWaitMs = 3 * 60 * 1000;
    // After the Wake verdict, how long the watch waits for the session to rest with its link live before it gives up (logged).
    constexpr int64_t kBgWakeRestWaitMs = 15 * 60 * 1000;
    // How long the session must have held a resting state (Idle / Waiting-for-you) before the wake goes: a resumed claude
    // flaps through its start-up states, and Claude Code itself delivers its notice to the transcript ~4 s after the start.
    constexpr int64_t kBgWakeRestSettleMs = 3000;
    // How long the worker waits for the mod's answer to the submit (it answers once the prompt ENTERED the session: at once for
    // an idle session, after the running turn otherwise).
    constexpr uint32_t kBgWakeSubmitTimeoutMs = 120'000;

    // The tick clock the watch's waits count in (monotonic).
    int64_t BgWakeTickMs() noexcept
    {
        return static_cast<int64_t>(::GetTickCount64());
    }

    // Unix ms: the transcript's stamps and the registry's clock.
    int64_t BgWakeUnixMs() noexcept
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }

    // The ids a plan's notices named, for a log line ("" when none).
    std::wstring JoinIds(const std::vector<std::wstring>& ids)
    {
        std::wstring s;
        for (const auto& id : ids)
        {
            if (!s.empty())
            {
                s += L", ";
            }
            s += id;
        }
        return s;
    }
}

namespace winrt::TerminalApp::implementation
{
    // See TerminalPage.h.
    void TerminalPage::_ArmBackgroundWorkWake(const std::wstring& sessionId, std::wstring_view seam, bool startsNow) noexcept
    {
        try
        {
            // Read from the window's settings copy, which the cog's Save and its broadcast keep current: a switch turned off
            // arms nothing, and the sweep drops what an earlier arm left.
            if (sessionId.empty() || !_appSettings.wakeAfterStoppedBackgroundWork)
            {
                return;
            }
            BackgroundWakeWatch watch;
            watch.seam = std::wstring{ seam };
            watch.generation = ++_bgWakeLastGeneration;
            watch.armedUnixMs = BgWakeUnixMs();
            // A second arm replaces the first, wherever it waits: the newer start is the one whose notices matter, and the old
            // watch's read (if one is in flight) finds no watch of its generation — _FinishBackgroundWakeRead's guard drops it.
            _bgWakeDormant.erase(sessionId);
            _bgWakeWatches.erase(sessionId);
            if (startsNow)
            {
                watch.startedUnixMs = watch.armedUnixMs;
                watch.startedTickMs = BgWakeTickMs();
                _bgWakeWatches[sessionId] = std::move(watch);
            }
            else
            {
                // A tab whose claude starts later (a reopened window's dormant tab — hundreds of them at an app start — or a
                // parked tab until its next visit): it waits apart, where the liveness tick never walks it, until its start.
                _bgWakeDormant[sessionId] = std::move(watch);
            }
            _bgWakeWatchCount.store(_bgWakeWatches.size(), std::memory_order_relaxed);
        }
        catch (...)
        {
            // Rule #18. Recovery: no watch — the session is never woken, exactly as before the feature.
            ::Agentmaster::AgentLogCaughtException(L"_ArmBackgroundWorkWake");
        }
    }

    // See TerminalPage.h.
    void TerminalPage::_BgWakeNoteStarted(const std::wstring& sessionId) noexcept
    {
        try
        {
            const auto it = _bgWakeDormant.find(sessionId);
            if (it == _bgWakeDormant.end())
            {
                return; // no dormant watch: none armed (a fresh spawn, a fork), or its clocks already run (a Restart's starts at its arm)
            }
            auto watch = std::move(it->second);
            _bgWakeDormant.erase(it);
            watch.startedUnixMs = BgWakeUnixMs();
            watch.startedTickMs = BgWakeTickMs();
            // From now on the sweep reads for it (the arm took the session out of this map, so this is an insert).
            _bgWakeWatches[sessionId] = std::move(watch);
            _bgWakeWatchCount.store(_bgWakeWatches.size(), std::memory_order_relaxed);
        }
        catch (...)
        {
            // Rule #18. Recovery: none needed — a watch lost here (an allocation failure mid-move) only means this start is not
            // woken, exactly as before the feature.
            ::Agentmaster::AgentLogCaughtException(L"_BgWakeNoteStarted");
        }
    }

    // See TerminalPage.h. Terminate-net + the self-marshal of every liveness-tick pass (_SweepConnectionLostRestarts' shape).
    winrt::fire_and_forget TerminalPage::_SweepBackgroundWorkWakes()
    {
        // The common case costs one atomic load on the scanner's thread: no watch, no hop to the UI thread.
        if (_bgWakeWatchCount.load(std::memory_order_relaxed) == 0)
        {
            co_return;
        }
        auto strongThis{ get_strong() };
        try
        {
            co_await wil::resume_foreground(Dispatcher());
            if (_bgWakeWatches.empty() || !_sessionRegistry)
            {
                co_return;
            }
            const bool on = _appSettings.wakeAfterStoppedBackgroundWork;
            const int64_t tick = BgWakeTickMs();
            const int64_t now = BgWakeUnixMs();
            std::vector<std::wstring> ids;
            ids.reserve(_bgWakeWatches.size());
            for (const auto& entry : _bgWakeWatches)
            {
                ids.push_back(entry.first); // copied first: the pass erases watches
            }
            for (const auto& id : ids)
            {
                const auto it = _bgWakeWatches.find(id);
                if (it == _bgWakeWatches.end())
                {
                    continue;
                }
                auto& watch = it->second;
                if (watch.reading || watch.sending)
                {
                    continue; // a worker owns it now; its finish decides
                }
                if (!on || _claudeTabs.find(id) == _claudeTabs.end())
                {
                    // The switch went off, or the tab left this window (closed, archived, moved): nothing to wake from here.
                    _bgWakeWatches.erase(it);
                    continue;
                }
                // Every watch here has started (a dormant tab's waits in _bgWakeDormant until its claude starts).
                const auto info = _sessionRegistry->GetForCards(id);
                if (!info || !info->live || info->kind != ::Agentmaster::AgentKind::Claude)
                {
                    _bgWakeWatches.erase(it);
                    continue;
                }
                const auto sid8 = ::Agentmaster::ShortId(id);
                if (watch.tasks.empty())
                {
                    // Waiting for Claude Code's notice: one read per tick at most, and only when the file grew.
                    if (tick - watch.startedTickMs > kBgWakeNoticeWaitMs)
                    {
                        _bgWakeWatches.erase(it); // the resume stopped nothing (the common case: no line)
                        continue;
                    }
                    watch.reading = true;
                    _ReadBackgroundWorkWake(id, watch.generation, watch.startedUnixMs, watch.firstReadSize, watch.lastReadSize, false);
                    continue;
                }
                // The Wake verdict is in: wait for the session to rest.
                if (tick - watch.wakeTickMs > kBgWakeRestWaitMs)
                {
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[bg-wake] " + sid8 + L" not woken: the session did not rest with its session link live within " +
                                                                    std::to_wstring(kBgWakeRestWaitMs / 60000) + L" min of the restart's notice (" +
                                                                    std::wstring{ AgentStateWord(info->state) } + L"; stopped: " + ::Agentmaster::DescribeStoppedTasks(watch.tasks) + L")\n");
                    _bgWakeWatches.erase(it);
                    continue;
                }
                if (info->stopForkedTurn)
                {
                    // A "Restart interrupted" / "Fork interrupted" intent recorded since the arm: the user wants it to wait.
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[bg-wake] " + sid8 + L" not woken: you chose to keep this session's turn stopped (stopped: " +
                                                                    ::Agentmaster::DescribeStoppedTasks(watch.tasks) + L")\n");
                    _bgWakeWatches.erase(it);
                    continue;
                }
                using ::Agentmaster::SessionState;
                if (info->state == SessionState::Running || info->state == SessionState::NeedsApproval)
                {
                    // Something runs (a prompt the user typed, a queued prompt, a continuation the first read missed): read again
                    // (only when the file grew), and the plan says why — a turn ran, a prompt came — and ends the watch. The Wake
                    // verdict stays while the transcript says nothing moved (a Running read off a heartbeat): the rest check waits.
                    watch.reading = true;
                    _ReadBackgroundWorkWake(id, watch.generation, watch.startedUnixMs, watch.firstReadSize, watch.lastReadSize, false);
                    continue;
                }
                const bool rests = (info->state == SessionState::Idle || info->state == SessionState::WaitingForInput) &&
                                   now - info->stateChangedAtUnixMs >= kBgWakeRestSettleMs && !_sessionRegistry->DeliveryGateHeld(id);
                if (!rests || !::Agentmaster::Link::SharedSessionLink().HasLiveLink(id))
                {
                    continue; // the next tick looks again (until the rest wait runs out)
                }
                // The final read and the send run on a worker (the link's Run blocks until the mod answers).
                watch.reading = true;
                watch.sending = true;
                _ReadBackgroundWorkWake(id, watch.generation, watch.startedUnixMs, watch.firstReadSize, -2, true);
            }
            _bgWakeWatchCount.store(_bgWakeWatches.size(), std::memory_order_relaxed);
        }
        catch (...)
        {
            // Rule #18. Recovery: the watches stay as they are; the next tick passes over them again.
            ::Agentmaster::AgentLogCaughtException(L"_SweepBackgroundWorkWakes");
        }
    }

    // See TerminalPage.h. Terminate-net: an exception escaping a fire_and_forget is std::terminate (Rule #18).
    winrt::fire_and_forget TerminalPage::_ReadBackgroundWorkWake(std::wstring sessionId, uint64_t generation, int64_t startedUnixMs, int64_t firstReadSize, int64_t lastReadSize, bool forSend)
    {
        // Taken BEFORE the first suspension: after it `this` may be gone (the window closed while the file was read), so the
        // finish reaches the page only through the weak reference.
        const auto weak = get_weak();
        const auto dispatcher{ Dispatcher() };
        std::wstring seam;
        if (const auto it = _bgWakeWatches.find(sessionId); it != _bgWakeWatches.end())
        {
            seam = it->second.seam;
        }
        bool failed = false;
        try
        {
            co_await winrt::resume_background();
            // The fast lookup: a session with no transcript yet costs no folder walk (the watch asks again at the next tick).
            const std::wstring path = ::Agentmaster::LookupClaudeTranscriptPath(sessionId);
            const int64_t size = ::Agentmaster::BackgroundWakeTranscriptSize(path);
            ::Agentmaster::BackgroundWakePlan plan;
            std::wstring sendNote;
            if (!forSend && size >= 0 && size == lastReadSize)
            {
                // Nothing written since the last read: the verdict cannot have changed (the file only grows).
                plan.verdict = ::Agentmaster::BackgroundWakeVerdict::WaitForNotice;
                plan.reason = L"the transcript did not change";
            }
            else
            {
                // Reach back past everything the file grew since the watch's first read: the new claude wrote its notice within
                // seconds of the start, and whatever it wrote after (a continued turn's request copies run to megabytes) must not
                // push the notice out of the window (the first read itself takes the notice window).
                uint64_t window = ::Agentmaster::kBackgroundWakeNoticeWindowBytes;
                if (firstReadSize >= 0 && size > firstReadSize)
                {
                    window += static_cast<uint64_t>(size - firstReadSize);
                }
                plan = ::Agentmaster::PlanBackgroundWakeForTranscript(path, startedUnixMs, window);
                if (forSend && plan.verdict == ::Agentmaster::BackgroundWakeVerdict::Wake)
                {
                    // The final read still says Wake: send it from here (Run blocks until the mod answers, never on the UI
                    // thread). The context is built from THIS read, so it names what stopped as the file says now.
                    const std::wstring context = ::Agentmaster::BackgroundWakeContext(plan.tasks, seam);
                    auto command = ::Agentmaster::BackgroundWakeLinkCommand(::Agentmaster::kBackgroundWakePromptText, context);
                    const auto run = ::Agentmaster::Link::SharedSessionLink().Run(sessionId, std::move(command), kBgWakeSubmitTimeoutMs);
                    const std::wstring stopped = ::Agentmaster::DescribeStoppedTasks(plan.tasks);
                    if (run.outcome == ::Agentmaster::Link::LinkRunOutcome::Answered)
                    {
                        const auto answer = ::Agentmaster::ReadBackgroundWakeSubmitResult(run.result);
                        if (answer.submitted)
                        {
                            sendNote = L"woke it: \"" + std::wstring{ ::Agentmaster::kBackgroundWakePromptText } + L"\" sent through its session link with what stopped as a system-reminder (" +
                                       stopped + L"; " + std::to_wstring(run.tookMs) + L" ms)";
                        }
                        else if (answer.reason == L"unknown-command")
                        {
                            sendNote = L"not woken: its agentmaster-link mod is older than 0.2.0 and knows no submit (stopped: " + stopped + L")";
                        }
                        else
                        {
                            sendNote = L"not woken: its agentmaster-link mod did not submit the prompt (" + answer.reason + (answer.error.empty() ? std::wstring{} : (L": " + answer.error)) +
                                       L"; stopped: " + stopped + L")";
                        }
                    }
                    else
                    {
                        sendNote = L"not woken: the session link " + std::wstring{ ::Agentmaster::Link::LinkRunOutcomeWord(run.outcome) } +
                                   (run.outcome == ::Agentmaster::Link::LinkRunOutcome::NoLink ? std::wstring{ L" (its claude runs without the agentmaster-link mod: bundled mods off, or Claude Code older than 2.1.322)" } : std::wstring{}) +
                                   L" (stopped: " + stopped + L")";
                    }
                }
            }
            co_await wil::resume_foreground(dispatcher);
            if (const auto self = weak.get())
            {
                self->_FinishBackgroundWakeRead(sessionId, generation, plan, size, forSend, sendNote);
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_ReadBackgroundWorkWake");
            failed = true;
        }
        if (failed)
        {
            // The watch must not stay marked as read forever (the sweep skips such a watch): hand it back as unreadable.
            try
            {
                co_await wil::resume_foreground(dispatcher);
                if (const auto self = weak.get())
                {
                    ::Agentmaster::BackgroundWakePlan none;
                    none.verdict = ::Agentmaster::BackgroundWakeVerdict::NoTranscript;
                    none.reason = L"the read failed";
                    self->_FinishBackgroundWakeRead(sessionId, generation, none, -1, forSend, std::wstring{});
                }
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"_ReadBackgroundWorkWake hand-back");
            }
        }
    }

    // See TerminalPage.h.
    void TerminalPage::_FinishBackgroundWakeRead(const std::wstring& sessionId, uint64_t generation, const ::Agentmaster::BackgroundWakePlan& plan, int64_t size, bool forSend, const std::wstring& sendNote) noexcept
    {
        using ::Agentmaster::BackgroundWakeVerdict;
        try
        {
            const auto it = _bgWakeWatches.find(sessionId);
            if (it == _bgWakeWatches.end() || it->second.generation != generation)
            {
                // Dropped meanwhile (the tab closed, the switch went off), or re-armed while the file was read (a second
                // restart, a resume of the same session — its watch then is of a newer generation, or still dormant): this
                // verdict was about the OLDER start, so nothing is applied, and the new watch reads for itself (none of its
                // flags are touched). A send that went out still gets its line: the prompt reached the session either way.
                if (forSend && !sendNote.empty())
                {
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[bg-wake] " + ::Agentmaster::ShortId(sessionId) + L" " + sendNote + L" (its watch ended meanwhile)\n");
                }
                return;
            }
            auto& watch = it->second;
            watch.reading = false;
            watch.sending = false;
            if (size >= 0)
            {
                watch.lastReadSize = size;
                if (watch.firstReadSize < 0)
                {
                    watch.firstReadSize = size; // the baseline the later reads reach back from
                }
            }
            const auto sid8 = ::Agentmaster::ShortId(sessionId);
            switch (plan.verdict)
            {
            case BackgroundWakeVerdict::WaitForNotice:
            case BackgroundWakeVerdict::NoTranscript:
                if (forSend)
                {
                    // The final read could not confirm the verdict (the file unreadable now): no prompt on a guess.
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[bg-wake] " + sid8 + L" not woken: the final read did not confirm it (" + plan.reason + L"; stopped: " +
                                                                    ::Agentmaster::DescribeStoppedTasks(watch.tasks) + L")\n");
                    _bgWakeWatches.erase(it);
                }
                break; // otherwise: keep waiting for the notice (the sweep's notice wait ends a resume that stopped nothing)
            case BackgroundWakeVerdict::Wake:
                if (forSend)
                {
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[bg-wake] " + sid8 + L" " + sendNote + L" [" + watch.seam + L"]\n");
                    _bgWakeWatches.erase(it);
                }
                else if (watch.tasks.empty())
                {
                    watch.tasks = plan.tasks;
                    watch.wakeTickMs = BgWakeTickMs();
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[bg-wake] " + sid8 + L" the restart stopped background work its last turn waited on (" +
                                                                    ::Agentmaster::DescribeStoppedTasks(plan.tasks) + L") [" + watch.seam + L"]: \"" +
                                                                    std::wstring{ ::Agentmaster::kBackgroundWakePromptText } + L"\" goes once the session rests\n");
                }
                break;
            default:
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[bg-wake] " + sid8 + L" not woken (" + ::Agentmaster::BackgroundWakeVerdictWord(plan.verdict) + L"): " + plan.reason +
                                                                (plan.noticeTaskIds.empty() ? std::wstring{} : (L" (stopped: " + JoinIds(plan.noticeTaskIds) + L")")) + L" [" + watch.seam + L"]\n");
                _bgWakeWatches.erase(it);
                break;
            }
            _bgWakeWatchCount.store(_bgWakeWatches.size(), std::memory_order_relaxed);
        }
        catch (...)
        {
            // Rule #18. Recovery: the watch stays (its flags cleared above when the throw came later); its timeouts end it.
            ::Agentmaster::AgentLogCaughtException(L"_FinishBackgroundWakeRead");
        }
    }
}
