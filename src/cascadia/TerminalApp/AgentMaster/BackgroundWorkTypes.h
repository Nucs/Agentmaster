// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the TYPES of "background work at the error" (HOOKS.md "Connection lost mid-response — the automatic restart" →
// "Background work at the error — continue in place"; the user's picks of 2026-12-21): what the judge finds about the work a
// session's claude.exe still runs when its turn died on an API error, and how the automatic restart heals the session because of
// it. A header of its own, std-only but for StoppedWorkKind, because three places hold these by value: the registry gate's facts
// (ConnectionLostRestart.h), the judge (BackgroundWorkJudge.h) and the window's per-session track (TerminalPage.h — which must not
// pull the whole gate or the judge into every page unit).

#pragma once

#include <cstdint>
#include <string>

#include "BackgroundWorkWake.h" // StoppedWorkKind — a background launch's kind (Shell, Monitor, Agent, Other)

namespace Agentmaster
{
    // What the window knows about the background work a session's claude still runs when its turn died on an API error the
    // automatic restart heals (BackgroundWorkJudge.h decides it, on a worker, once per Error episode: a background agent is always
    // work; each background shell is judged by a hidden Sonnet 5.5 call that reads the session's last turns and the shell's full
    // command — the user's "we don't want to interrupt nothing"). The registry gate reads it only while
    // ConnectionLostRestartFacts::backgroundWork is set.
    enum class BackgroundWorkVerdict : uint8_t
    {
        // Not judged yet for this Error episode (the judge's read or its call is out): the gate HOLDS — neither a restart, which
        // could end work, nor a continuation, whose words name the work, goes before the verdict.
        Unknown,
        // Nothing a restart would interrupt: every live background shell runs until it is stopped and can simply be started again
        // later (a dev server, a file watcher, a log tail), or no live work was found while claude's heartbeat reads idle (side
        // files that were only the dying turn's own). The session is restarted like any other ("Restart uninterrupted"): the
        // resumed claude's own notice ("… didn't finish before the previous session ended") tells the model what stopped.
        Restartable,
        // A restart WOULD interrupt work: a background agent, teammate or workflow (always work), a shell judged to end soon or
        // to be a long job, a shell the judge could not judge (no answer, a timeout), or work claude reports that the transcript
        // cannot name. The session is continued IN PLACE (ConnectionLostRestartMethod::ContinueInPlace) when its session link
        // runs, else held until the work ends.
        MustNotInterrupt,
    };

    // The log word of a verdict ("unknown", "restartable", "must not be interrupted"). Pure.
    //   v — the verdict.
    // Returns a static string ("unknown" for a value outside the enum). Never throws.
    inline const wchar_t* BackgroundWorkVerdictWord(BackgroundWorkVerdict v) noexcept
    {
        switch (v)
        {
        case BackgroundWorkVerdict::Restartable:
            return L"restartable";
        case BackgroundWorkVerdict::MustNotInterrupt:
            return L"must not be interrupted";
        case BackgroundWorkVerdict::Unknown:
        default:
            return L"unknown";
        }
    }

    // HOW the window heals a session the registry gate lets go (ConnectionLostRestartRuling::method).
    enum class ConnectionLostRestartMethod : uint8_t
    {
        // "Restart uninterrupted" (RestartTurnChoice::LetTurnContinue): the take-back line, a NEW claude.exe with
        // CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1 — it ends whatever the old claude still ran. Every session without background work,
        // and one whose work the judge found Restartable.
        Restart,
        // The SAME claude.exe gets "Continue" through the session link (agentmaster-link's `submit`, BackgroundWorkJudge.h
        // ContinueInPlaceContext for its system-reminder): a fresh request that goes on with the turn while its background work
        // keeps running — no take-back (a cut-off response's partial reply stays in the conversation, as when the user types
        // "continue"), no restart, no draft to carry (the box is never touched).
        ContinueInPlace,
    };

    // One piece of background work the session's running claude still runs, as its transcript names it (BackgroundWorkJudge.h
    // ReadLiveBackgroundWork).
    struct LiveBackgroundTask
    {
        // Claude Code's task id (a launch's backgroundTaskId / taskId / agentId).
        std::wstring taskId;
        // The kind, from the launch's result and its call's name (Shell, Monitor, Agent, Other).
        StoppedWorkKind kind{ StoppedWorkKind::Unknown };
        // The launching tool's name ("Bash", "Monitor", "Agent", …); "" when its call was not read.
        std::wstring tool;
        // The call's own `description` (its first line, capped at kBackgroundWakeFieldCap); "" when it gave none.
        std::wstring description;
        // Bash / Monitor: the FULL command (every line — the user's "the full bash it is judging"), capped at
        // kBackgroundWorkJudgeCommandChars with a marker; "" for an agent or when its call was not read.
        std::wstring command;
        // Where its output goes (the launch's "Output is being written to: …", or its result's outputFile); "" when unknown.
        std::wstring outputFile;
        // The launch's own stamp (its tool result's timestamp, Unix ms); 0 when unreadable.
        int64_t launchedUnixMs{ 0 };
    };

    // Whether a live task is a SHELL the judge rules on: a background Bash call, or a Monitor watch (Claude Code counts one as a
    // shell — its `local_bash` task). Every other kind is work the judge never ends. Pure.
    //   t — the task.
    // Returns true for Shell and Monitor. Never throws.
    inline bool LiveTaskIsShell(const LiveBackgroundTask& t) noexcept
    {
        return t.kind == StoppedWorkKind::Shell || t.kind == StoppedWorkKind::Monitor;
    }
}
