// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster (AGENT_MANAGER.md "The low-RAM park", PRESSURE_POINTS.md item 2): WHICH session tab the low-RAM park may
// deactivate, and WHEN the PC counts as short of RAM. The owner's rule of 2026-12-04: park only "when RAM runs low",
// "and only if session is idle and uninteracted for 24h since becoming idle (or since last interacted +24h)". The owner's
// pick of 2026-12-21 added the "Always" mode (AppSettings::idleParkAlways, IdleParkWanted): the same rule without the RAM
// condition, after production piled up 41 running sessions in five days, 34 of them untouched for over a day.
//
// A parked tab is exactly what Deactivate makes of it (TerminalPage::_DeactivateManagedTab): claude.exe and its MCP
// servers end (~1.1 GB of commit back per session), the tab keeps its place, title, draft, queue and runner mode, and
// entering it resumes the conversation. So the only question this header answers is "may THIS tab be parked NOW" - and
// every answer leans to "no": an unknown fact, a busy heartbeat, a queued prompt or a recent touch keeps the tab running.
//
// PURE: no Win32, no registry, no clock reads - the caller passes "now" and the facts (TerminalPage fills them from one
// lean registry copy per tab, GlobalMemoryStatusEx for the RAM). Harness-tested by tests_lowrampark.cpp.

#pragma once

#include <cstdint>
#include <limits>
#include <string>

#include "SessionModels.h"

namespace Agentmaster
{
    // How often ONE window looks at the free RAM (ms). The check is cheap (one GlobalMemoryStatusEx), but it rides the
    // ~2.5-s liveness sweep: this throttle keeps the sweep itself unchanged in the common case (plenty of RAM).
    inline constexpr int64_t kLowRamParkCheckMs = 30'000;

    // The least time between two parks ANYWHERE in the process (ms): every window checks on its own, and without one
    // shared clock four windows would park four tabs at once. One park frees ~1.1 GB; a minute lets the RAM reading
    // settle (the parked claude's pages are freed over a few seconds) before the next tab is judged.
    inline constexpr int64_t kLowRamParkGapMs = 60'000;

    // What the judge needs to know about one tab's session. Filled by LowRamParkFactsOf from a lean registry copy
    // (SessionRegistry::GetForCards, which does NOT copy the queue: `queuedPrompt` is filled separately from a full Get,
    // and only for the tab about to be parked) plus two facts only the window knows (`onScreen`).
    struct LowRamParkFacts
    {
        AgentKind kind{ AgentKind::Claude }; // only Claude Code tabs are parked (a managed Codex has no resume heartbeat to trust)
        bool live{ false }; // an open (not archived) session
        bool started{ false }; // its claude runs (a dormant tab has nothing to free)
        bool external{ false }; // adopted: its ConPTY is the user's own shell, which Deactivate refuses anyway
        bool pinned{ false }; // Telegram's /pin: the owner asked to keep it awake (MESSAGING.md §5.3)
        SessionState state{ SessionState::Idle }; // must be at rest: Idle or Waiting-for-you
        std::wstring presenceStatus; // claude's own heartbeat (~/.claude/sessions/<pid>.json): only "idle" passes
        bool deliveryOpen{ false }; // a send owns its input box right now (DeliveryGateOpen)
        bool queuedPrompt{ false }; // a Pending or not-yet-echoed Sent prompt waits in its queue
        bool onScreen{ false }; // the tab its window shows right now
        int64_t lastActivityUnixMs{ 0 }; // the last hook / triage move: when it last did anything, i.e. became idle
        int64_t readUnixMs{ 0 }; // the owner's last visit to the tab (transient: 0 after a restart until visited)
        int64_t lastPromptUnixMs{ 0 }; // the owner's last prompt (transient, like readUnixMs)
    };

    // Why a tab may or may not be parked. Every value but Park keeps the tab running; the name is logged.
    enum class LowRamParkVerdict
    {
        Park, // all clear: idle, untouched for the whole quiet time, nothing pending
        NotClaude, // a Codex (or other) tab
        NotLive, // archived
        Dormant, // already parked / never started: nothing to free
        Adopted, // an adopted session (its tab is the user's own shell)
        NotAtRest, // Running, NeedsApproval, Error or Done
        Pinned, // Telegram-pinned: kept awake on purpose
        ClaudeBusy, // claude's heartbeat is not "idle" (a background shell or subagent may run, or it is unknown)
        DeliveryOpen, // a prompt is being typed into it now
        QueuedPrompt, // a prompt waits in its queue (parking would hold it until the tab is woken)
        OnScreen, // the owner is looking at it
        NoTimestamps, // no activity, visit or prompt stamp at all: its quiet time is unknown
        TooRecent, // touched or active within the quiet time
    };

    // The verdict's name for the log line ("[low-ram park] … skipped (busy)" style).
    //   v       — the verdict.
    //   returns — a short lower-case word, never null. Never throws.
    inline const wchar_t* LowRamParkVerdictName(LowRamParkVerdict v) noexcept
    {
        switch (v)
        {
        case LowRamParkVerdict::Park:
            return L"park";
        case LowRamParkVerdict::NotClaude:
            return L"not claude";
        case LowRamParkVerdict::NotLive:
            return L"archived";
        case LowRamParkVerdict::Dormant:
            return L"dormant";
        case LowRamParkVerdict::Adopted:
            return L"adopted";
        case LowRamParkVerdict::NotAtRest:
            return L"not at rest";
        case LowRamParkVerdict::Pinned:
            return L"pinned";
        case LowRamParkVerdict::ClaudeBusy:
            return L"claude busy";
        case LowRamParkVerdict::DeliveryOpen:
            return L"delivery open";
        case LowRamParkVerdict::QueuedPrompt:
            return L"queued prompt";
        case LowRamParkVerdict::OnScreen:
            return L"on screen";
        case LowRamParkVerdict::NoTimestamps:
            return L"no timestamps";
        case LowRamParkVerdict::TooRecent:
            return L"too recent";
        }
        return L"?";
    }

    // The moment the tab went quiet: the LATEST of becoming idle (its last activity), the owner's last visit and the
    // owner's last prompt - "since becoming idle (or since last interacted)", whichever is later.
    //   f       — the tab's facts.
    //   returns — unix ms, 0 when none of the three is known. Never throws.
    inline int64_t LowRamParkQuietSinceUnixMs(const LowRamParkFacts& f) noexcept
    {
        int64_t q = f.lastActivityUnixMs;
        if (f.readUnixMs > q)
        {
            q = f.readUnixMs;
        }
        if (f.lastPromptUnixMs > q)
        {
            q = f.lastPromptUnixMs;
        }
        return q;
    }

    // May this tab be parked now? Checked in the order that names the most telling reason first; the quiet time last, so
    // a busy or pinned tab never reads "too recent".
    //   f          — the tab's facts.
    //   nowUnixMs  — the wall clock now.
    //   idleHours  — the quiet time the owner set (ClampLowRamParkIdleHours; 0 is treated as 1 hour, never "at once").
    //   returns    — Park, or the first reason not to. Never throws.
    // ⚠ A quiet-since stamp in the FUTURE (a clock that jumped back) reads as "too recent": a park is never forced by a
    //   clock change.
    inline LowRamParkVerdict JudgeLowRamPark(const LowRamParkFacts& f, int64_t nowUnixMs, uint32_t idleHours) noexcept
    {
        if (f.kind != AgentKind::Claude)
        {
            return LowRamParkVerdict::NotClaude;
        }
        if (!f.live)
        {
            return LowRamParkVerdict::NotLive;
        }
        if (!f.started)
        {
            return LowRamParkVerdict::Dormant;
        }
        if (f.external)
        {
            return LowRamParkVerdict::Adopted;
        }
        if (f.state != SessionState::Idle && f.state != SessionState::WaitingForInput)
        {
            return LowRamParkVerdict::NotAtRest;
        }
        if (f.pinned)
        {
            return LowRamParkVerdict::Pinned;
        }
        if (f.presenceStatus != L"idle")
        {
            return LowRamParkVerdict::ClaudeBusy;
        }
        if (f.deliveryOpen)
        {
            return LowRamParkVerdict::DeliveryOpen;
        }
        if (f.queuedPrompt)
        {
            return LowRamParkVerdict::QueuedPrompt;
        }
        if (f.onScreen)
        {
            return LowRamParkVerdict::OnScreen;
        }
        const int64_t quietSince = LowRamParkQuietSinceUnixMs(f);
        if (quietSince <= 0)
        {
            return LowRamParkVerdict::NoTimestamps;
        }
        const int64_t quietMs = static_cast<int64_t>(idleHours < 1 ? 1 : idleHours) * 3'600'000;
        if (nowUnixMs - quietSince < quietMs)
        {
            return LowRamParkVerdict::TooRecent;
        }
        return LowRamParkVerdict::Park;
    }

    // Is the PC short of RAM by the owner's line?
    //   availMb  — GlobalMemoryStatusEx's ullAvailPhys, in MB.
    //   belowMb  — the line (ClampLowRamParkBelowMb); 0 = the park is off.
    //   returns  — true when the park is on and the free RAM is under the line. Never throws.
    inline bool LowRamPressure(uint64_t availMb, uint32_t belowMb) noexcept
    {
        return belowMb != 0 && availMb < belowMb;
    }

    // Should the park look for a quiet tab NOW? Always when the owner turned on the "Always" mode (AppSettings::idleParkAlways,
    // their pick of 2026-12-21: "Always, after 24 quiet hours" - production had piled up 41 running sessions in five days,
    // 34 of them untouched for over a day); otherwise only while the PC is short of RAM by the owner's line. Which tab may go
    // is JudgeLowRamPark's question either way: the mode changes WHEN the park looks, never what it may take.
    //   availMb  — GlobalMemoryStatusEx's ullAvailPhys, in MB (unread when `always` is set).
    //   belowMb  — the RAM line (ClampLowRamParkBelowMb); 0 = no line.
    //   always   — the "Always" mode.
    //   returns  — true when the park should judge this window's tabs now. Never throws.
    inline bool IdleParkWanted(uint64_t availMb, uint32_t belowMb, bool always) noexcept
    {
        return always || LowRamPressure(availMb, belowMb);
    }

    // Which of the two park modes acted, for the log line and the [nav] trail: the RAM line when it is crossed (the original
    // reason, also when "Always" is on), else the "Always" mode.
    //   availMb / belowMb — as IdleParkWanted.
    //   returns           — true when the RAM line is crossed (the "[low-ram park]" wording), false for "[idle park]".
    //   Never throws.
    inline bool IdleParkIsForLowRam(uint64_t availMb, uint32_t belowMb) noexcept
    {
        return LowRamPressure(availMb, belowMb);
    }

    // Does a full record's queue hold a prompt the park must not strand? A Pending prompt (it waits for the runner or
    // the owner) or a Sent one whose echo has not come back (a delivery in its last step).
    //   s       — a record copied WITH its queue (SessionRegistry::Get; the lean copies leave the queue empty).
    //   returns — true when such a prompt exists. Never throws.
    inline bool LowRamParkQueueHolds(const SessionInfo& s) noexcept
    {
        for (const auto& q : s.queue)
        {
            if (q.status == PromptStatus::Pending || (q.status == PromptStatus::Sent && !q.echoed))
            {
                return true;
            }
        }
        return false;
    }

    // The facts of one record, as far as a lean copy can tell them. `queuedPrompt` and `onScreen` are left false: the
    // caller fills them (the queue from a full Get of the one candidate, the screen from its window).
    //   s          — the record (SessionRegistry::GetForCards).
    //   nowUnixMs  — the wall clock now (for the delivery gate's expiry).
    //   returns    — the facts.
    //   throws     — std::bad_alloc when copying the heartbeat word fails; nothing else.
    inline LowRamParkFacts LowRamParkFactsOf(const SessionInfo& s, int64_t nowUnixMs)
    {
        LowRamParkFacts f;
        f.kind = s.kind;
        f.live = s.live;
        f.started = s.started;
        f.external = s.external;
        f.pinned = s.pinned;
        f.state = s.state;
        f.presenceStatus = s.presenceStatus;
        f.deliveryOpen = DeliveryGateOpen(s, nowUnixMs);
        f.lastActivityUnixMs = s.lastActivityUnixMs;
        f.readUnixMs = s.readUnixMs;
        f.lastPromptUnixMs = s.turns.lastPromptUnixMs;
        return f;
    }

    // Of two parkable tabs, should `a` go before `b`? The one quiet the LONGEST goes first; equal times fall back to the
    // id so the choice is stable from one check to the next.
    //   aQuietSince / aId — the first tab's quiet-since stamp and session id.
    //   bQuietSince / bId — the second's.
    //   returns           — true when `a` is parked first. Never throws.
    inline bool LowRamParkGoesFirst(int64_t aQuietSince, const std::wstring& aId, int64_t bQuietSince, const std::wstring& bId) noexcept
    {
        if (aQuietSince != bQuietSince)
        {
            return aQuietSince < bQuietSince;
        }
        return aId < bId;
    }
}
