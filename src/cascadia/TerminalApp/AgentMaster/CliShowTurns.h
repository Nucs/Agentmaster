// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the pure rules of `agentmaster show <ref> --last [N] | --turn K [--wait [SECONDS]]` (CLI.md §5, the user's
// request of 2026-11-27: "I need am cli to be able to return last turn"). The CLI (cli/agentcli.cpp) prints a session's newest
// turns or one turn by its number through the app's own transcript renderer (TranscriptTurns.h, TurnsSelection), and `--wait`
// polls the session until a STATUS EVENT ends the wait — the turn ended, the turn died on an error, the session waits on the user,
// or no claude runs it — or the time runs out, each with its own exit code.
//
// What lives here and why: the parts a script relies on (which tokens are a count, which state ends a wait, which exit code
// each outcome gets, the words the human view heads the turns with) — pure and header-only, so the m5 harness pins them
// (TestCliShowTurns) without a process, a profile or a transcript. The polling itself (process liveness, claude's heartbeat
// file, the transcript probe) is OS work and stays in agentcli.cpp.
//
// Plain C++ (no Win32, no WinRT), never-throw except where a std::wstring is built (std::bad_alloc only).

#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace Agentmaster::CliShowTurns
{
    // ===== exit codes (CLI.md §5) =============================================================================================
    // 0-2 are every verb's; 3-6 only `show --wait`'s, so a script can tell WHY the wait ended without parsing the output.

    // The session (and the asked turn) was printed; with --wait: the awaited turn ended (or, without a turn asked, the session
    // rests: WaitingForInput / Idle).
    inline constexpr int kExitOk = 0;
    // No session matches the ref, the ref is ambiguous, --self found no claude in its tab, or — WITHOUT --wait — the asked turn
    // does not exist (`--turn K` beyond the conversation, or `--last` on a conversation with no turn yet).
    inline constexpr int kExitNotFound = 1;
    // A usage error: an unknown flag, --turn without a number, --last with --turn, two levels, --wait with --self, ...
    inline constexpr int kExitUsage = 2;
    // --wait: the time ran out before a status event; what exists then is still printed.
    inline constexpr int kExitTimedOut = 3;
    // --wait: the session waits on the user — a question or a permission (NeedsApproval). The turn is printed as far as it got.
    inline constexpr int kExitNeedsYou = 4;
    // --wait: no claude runs the session (closed, a dormant tab, or its claude exited). The turn is printed as far as it got.
    inline constexpr int kExitNoClaude = 5;
    // --wait: the turn died on an API error (a limit, a failed sign-in, a lost connection), so it did not end by itself and has
    // no reply. It read as 0 until 2026-12-25, and a script then took the half turn for the answer. Agentmaster may restart
    // such a turn by itself (HOOKS.md): waiting again is fine.
    inline constexpr int kExitTurnFailed = 6;

    // ===== limits and defaults ================================================================================================

    // How long `--wait` with no number waits, in seconds. Ten minutes: about what a turn of the user's sessions takes, and the
    // Bash tool's own ceiling (600,000 ms) — a caller that wants longer says so (or 0, no limit) and runs it in the background.
    inline constexpr int kDefaultWaitSeconds = 600;
    // The largest `--wait` the parser takes: a week. Larger is surely a typo (milliseconds?) and is refused as a usage error.
    inline constexpr int kMaxWaitSeconds = 7 * 24 * 3600;
    // The largest `--last N` / `--turn K` the parser takes. No conversation comes near it; a larger number is a typo.
    inline constexpr int kMaxTurnNumber = 1000000;

    // ===== parsing ============================================================================================================

    // PURE: reads a decimal count in [1, max] — the N of `--last N`, the K of `--turn K`.
    //   token — the command-line token after the flag (possibly the session ref instead: `show --last kvnode`).
    //   max   — the largest value accepted (kMaxTurnNumber).
    // Returns the count, or nullopt for anything else: an empty token, a sign, a letter, a space, zero, a value above `max`.
    // ⚠ Why so strict: `--last` takes its count OPTIONALLY, so the parser uses this to tell `--last 3` (a count) from
    // `--last 3f2a` (no count; "3f2a" is the session ref, an id prefix) — only an all-digit token is ever eaten. An id prefix
    // made of digits alone ("1234") after `--last` IS eaten as a count: put the ref right after `show` (CLI.md §5).
    // Never throws.
    inline std::optional<int> ParsePositiveCount(std::wstring_view token, int max) noexcept
    {
        if (token.empty() || token.size() > 10)
        {
            return std::nullopt; // empty, or more digits than any int: never a count
        }
        long long value = 0;
        for (const wchar_t c : token)
        {
            if (c < L'0' || c > L'9')
            {
                return std::nullopt; // a sign, a letter, a space, a hex digit: not a plain count
            }
            value = value * 10 + (c - L'0');
        }
        if (value < 1 || value > max)
        {
            return std::nullopt;
        }
        return static_cast<int>(value);
    }

    // PURE: reads the SECONDS of `--wait SECONDS`: a decimal number in [0, kMaxWaitSeconds]; 0 = no limit.
    //   token — the command-line token after `--wait` (possibly the session ref instead: `show --wait kvnode`).
    // Returns the seconds, or nullopt for anything else (the token is then not eaten, and `--wait` waits kDefaultWaitSeconds).
    // The same all-digits rule as ParsePositiveCount, for the same reason. Never throws.
    inline std::optional<int> ParseWaitSeconds(std::wstring_view token) noexcept
    {
        if (token == L"0")
        {
            return 0; // no limit: wait until a status event, however long
        }
        return ParsePositiveCount(token, kMaxWaitSeconds);
    }

    // ===== the wait ===========================================================================================================

    // Why a `--wait` ended. TimedOut is the polling loop's own verdict (DecideWait never answers it).
    enum class WaitOutcome
    {
        TurnEnded, // the awaited turn ended, or (no turn asked) the session rests: exit 0
        NeedsYou, // the session waits on the user (NeedsApproval): exit 4
        NoClaude, // no claude runs the session (Archived): exit 5
        TurnFailed, // the turn died on an API error (Error): exit 6
        TimedOut, // the time ran out first: exit 3
    };

    // One poll's verdict: done = stop waiting now, with `outcome`; not done = poll again (outcome unused).
    struct WaitVerdict
    {
        bool done = false;
        WaitOutcome outcome = WaitOutcome::TurnEnded;
    };

    // PURE: does this poll end the wait? The CLI's derived state (agentcli.cpp DeriveState: Running / WaitingForInput /
    // NeedsApproval / Idle / Error / Archived) and, when a turn was asked (`--turn K`), whether turn K exists and whether a LATER turn
    // does (then K is over even while the session runs that later one).
    //   derivedState    — the session's state this poll, as DeriveState spells it.
    //   turnAsked       — `--turn K` was given (`--last` and a bare `show --wait` wait for the session to stop running).
    //   turnExists      — turn K is in the conversation (only read when turnAsked).
    //   laterTurnExists — a turn after K is in the conversation (only read when turnAsked).
    // Returns the verdict:
    //   NeedsApproval            -> done, NeedsYou: the session cannot go on without the user, so waiting longer is pointless
    //                               — also when turn K has not started (the prompt that would start it cannot be sent then).
    //   Error                    -> done, TurnFailed: the turn is over without having ended. Also when turn K has not started: the
    //                               Prompt Queue Runner stops on an error, so the prompt that would start it stays where it is.
    //   Running                  -> done (TurnEnded) only when turn K exists AND a later turn does; else keep waiting.
    //   WaitingForInput / Idle   -> done (TurnEnded) unless a turn was asked that does not exist yet: a prompt that was just
    //                               queued starts it later (the Prompt Queue Runner waits 40 s at rest before it sends).
    //   Archived                 -> done (NoClaude) unless a turn was asked that does not exist yet: the session may be
    //                               resumed (a dormant tab wakes when it is shown), so that wait goes on until its time.
    //   anything else            -> keep waiting (a state this rule does not know is never read as an ending).
    // Never throws.
    inline WaitVerdict DecideWait(std::wstring_view derivedState, bool turnAsked, bool turnExists, bool laterTurnExists) noexcept
    {
        const bool turnReady = !turnAsked || turnExists;
        if (derivedState == L"NeedsApproval")
        {
            return { true, WaitOutcome::NeedsYou };
        }
        if (derivedState == L"Error")
        {
            return { true, WaitOutcome::TurnFailed };
        }
        if (derivedState == L"Running")
        {
            if (turnAsked && turnExists && laterTurnExists)
            {
                return { true, WaitOutcome::TurnEnded };
            }
            return {};
        }
        if (derivedState == L"WaitingForInput" || derivedState == L"Idle")
        {
            if (turnReady)
            {
                return { true, WaitOutcome::TurnEnded };
            }
            return {};
        }
        if (derivedState == L"Archived")
        {
            if (turnReady)
            {
                return { true, WaitOutcome::NoClaude };
            }
            return {};
        }
        return {};
    }

    // PURE: the exit code a wait's outcome gets (kExitOk, kExitNeedsYou, kExitNoClaude, kExitTurnFailed, kExitTimedOut). An out-of-range value
    // reads as TimedOut's code: a caller must never read "ok" from a value it did not set. Never throws.
    inline int ExitCodeFor(WaitOutcome outcome) noexcept
    {
        switch (outcome)
        {
        case WaitOutcome::TurnEnded:
            return kExitOk;
        case WaitOutcome::NeedsYou:
            return kExitNeedsYou;
        case WaitOutcome::NoClaude:
            return kExitNoClaude;
        case WaitOutcome::TurnFailed:
            return kExitTurnFailed;
        case WaitOutcome::TimedOut:
        default:
            return kExitTimedOut;
        }
    }

    // PURE: the outcome's name in `--json` (`wait.outcome`): "turn-ended", "needs-you", "no-claude", "turn-failed",
    // "timed-out" (an out-of-range value reads "timed-out", as ExitCodeFor reads it). Never null, never throws.
    inline const wchar_t* OutcomeName(WaitOutcome outcome) noexcept
    {
        switch (outcome)
        {
        case WaitOutcome::TurnEnded:
            return L"turn-ended";
        case WaitOutcome::NeedsYou:
            return L"needs-you";
        case WaitOutcome::NoClaude:
            return L"no-claude";
        case WaitOutcome::TurnFailed:
            return L"turn-failed";
        case WaitOutcome::TimedOut:
        default:
            return L"timed-out";
        }
    }

    // ===== the human view =====================================================================================================

    // PURE: the heading `show` prints above the rendered turns, in the words of its other section headings (upper case):
    // "TURN 12" (`--turn 12`), "LAST TURN" (`--last`, `--last 1`, `--last-turn`), "LAST 3 TURNS" (`--last 3`).
    //   lastTurns  — the N of `--last N` (0 = not given).
    //   turnNumber — the K of `--turn K` (0 = not given; wins, as TurnsSelection::turnNumber does).
    // Returns the heading; "TURNS" when neither is set (no caller prints it then). Throws std::bad_alloc only.
    inline std::wstring SectionTitle(int lastTurns, int turnNumber)
    {
        if (turnNumber > 0)
        {
            return L"TURN " + std::to_wstring(turnNumber);
        }
        if (lastTurns == 1)
        {
            return L"LAST TURN";
        }
        if (lastTurns > 1)
        {
            return L"LAST " + std::to_wstring(lastTurns) + L" TURNS";
        }
        return L"TURNS";
    }
}
