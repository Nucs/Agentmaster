// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — INTERRUPTED TURNS (HOOKS.md "Interrupted turns"): what the user chooses when a Restart meets a
// turn they interrupted, a Fork meets a turn that is still running, or a Restart meets a turn the restarted claude
// would continue by itself — and the pure rules that carry the choice out. Header-only and pure (no Windows, no WinRT): the engine (Engine.h, Messaging.h, RemoteLaunch.h), the
// TerminalPage glue and the m5 harness (TestInterruptedTurns) include it.
//
// THE TWO QUESTIONS (the user's request of 2026-10-22):
//   * RESTART — "When restarting a session and user has interrupted the session, ask user if he/she would like
//     to uninterrupt (we edit the session transcripts on disk before restart)." A turn the user stopped with Esc
//     ends in Claude Code's interrupt row ("[Request interrupted by user]" / "... for tool use"), which Claude
//     Code's resume counts as a FINISHED turn: a restarted claude just waits. Uninterrupting appends ONE
//     last-prompt line before the new claude starts (ApiErrorRewind.h, PlanInterruptRewind): the active leaf
//     moves to the user row below the interrupted reply, the restarted claude sees an unfinished turn and
//     continues it by itself. Nothing is deleted.
//   * FORK — "A fork that is in the middle of a run should be prompted if to fork as interrupted or
//     uninterrupted and thus user chooses if agentmaster should lock the tab and press esc once the tab starts
//     running as its supposed to be stopped from the auto resume." A fork is `claude --resume <source>
//     --fork-session`; Claude Code's resume continues an unfinished turn by itself (measured on 2.1.291: the
//     fork's heartbeat went busy ~5 s after launch and its first request followed ~1 s later). "Fork
//     interrupted" = Agentmaster locks the fork's tab (read-only) and presses ONE Esc the moment the fork's own
//     heartbeat says its turn runs (DecideForkTurnStop below); "Fork uninterrupted" = the fork runs on.
//
// THE THIRD QUESTION (the user's request of 2026-11-06: "When we fork or restart a session, we have (in one of those) a
// dialog asking if we want interrupted or uninterrupted — make sure its for restart session asks too"):
//   * RESTART OF A TURN THAT WOULD GO ON — a Restart ends the session's claude and resumes the conversation in a new
//     one, and Claude Code's resume continues an unfinished turn by itself: a turn the restart's own shutdown cut
//     (Claude Code writes that interrupt with interruptedByShutdown, which it continues), a tool call in flight, a
//     turn a crash cut off. So a Restart of a session that is in the middle of a turn (running now, or a tail a
//     resume continues) asks the fork's question for the restart: "Restart interrupted" = the same FORK STOP WATCH
//     on the restarted claude (the tab locked, ONE Esc the moment it runs — RestartTurnChoice::StopContinuedTurn);
//     "Restart uninterrupted" = it runs on (RestartTurnChoice::LetTurnContinue). It is asked only where the user
//     interrupted nothing: a tail that ends in the USER's interrupt gets the first question instead.
//   * SITUATION B — A TURN THAT DIED ON AN API ERROR (the user's request of 2026-11-06, on a session stuck at "API Error:
//     Server error mid-response. The response above may be incomplete.": "I want restart/fork to also be able to tackle
//     this error as part of interrupted/uninterrupted choice. removing this error on a starting tab should auto-continue").
//     A half-response above the error reads as a FINISHED turn to Claude Code's resume, so a restarted claude and a fork
//     wait at the error; only Agentmaster's take-back (the API-error rewind line, ApiErrorRewind.h) lets them continue.
//     The restart's third question and the fork question are asked for it too, with the error quoted
//     (ApiErrorTurnQuestionBody): "uninterrupted" = take the error back AND set CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1 for
//     that one start, so it continues by itself (RestartTurnChoice::LetTurnContinue, ForkTurnChoice::TakeBackAndContinue);
//     "interrupted" = the user's rule "interrupted keeps but replaces error with regular interrupt": the same take-back and
//     switch, then the stop watch's ONE Esc, so the new claude waits with Claude Code's own interrupt in place of the error
//     (StopContinuedTurn, ForkTurnChoice::TakeBackAndInterrupt). A fork's take-back goes into the SOURCE's transcript,
//     beside a live source claude.
//   * SITUATION C — A FORK OF A TURN THE USER INTERRUPTED ("a restart session (and fork session) that picks uninterrupted
//     removes error and interrupt so auto-resume works"): the restart of such a turn is the first question; a fork of it
//     now asks too (ForkInterruptQuestionBody): "Fork uninterrupted" takes the interrupt back in the source's file
//     (TakeBackAndContinue), "Fork interrupted" is a plain fork (the interrupt is a regular one already).
//   * SITUATION D — A CUT-OFF TURN CLAUDE CODE NO LONGER SEES (2026-12-24, the user's report "The resume here via restart
//     session did not work", session 6c43a7ab): the turn was cut off, but the conversation ends in rows a resume waits at, most
//     often Claude Code's own "Continue from where you left off." that a second stop cut before its reply (ApiErrorRewind.h,
//     THE BURIED TURN). It is the third question's and the fork question's plain case (a turn that would go on by itself), only
//     hidden, so it is asked in the same words, and Agentmaster takes back what hides it: every restart of such a conversation
//     does, for both answers (StopContinuedTurn, LetTurnContinue); a fork's two answers are TakeBackAndInterrupt and
//     TakeBackAndContinue, because the lines go into the SOURCE's file before the fork reads it.
//
// Every value-initialized choice (0) is today's behavior: KeepInterrupted (no transcript edit, no question) and
// Uninterrupted (no Esc). A caller that never heard of this feature therefore behaves exactly as before.
//
// THE ASIDES (2026-12-15, ApiErrorRewind.h): the take-backs now look through what the user ran beside the conversation
// after the stop (a local slash command such as /login or /model, a `!` shell line) and move it onto the dead branch with
// the stop (situation D: with the other rows that hide the turn), so the continued turn never sees it. The user's pick for
// `!` lines was "Drop it, named": every question that takes something back NAMES what goes with it
// (DescribeAsidesForQuestion, the bodies' `asides` parameter).

#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility> // std::pair (DescribeAsidesForQuestion's distinct entries)
#include <vector>

namespace Agentmaster
{
    // What a Restart does about the turn it meets (HOOKS.md "Interrupted turns"): a turn the USER interrupted (the
    // first question: KeepInterrupted / Uninterrupt) or a turn the restarted claude would continue by itself (the
    // third question: StopContinuedTurn / LetTurnContinue). The two pairs never meet in one restart: a tail that ends
    // in the user's interrupt is a FINISHED turn to Claude Code's resume, so nothing continues it by itself.
    enum class RestartTurnChoice : int32_t
    {
        // Restart as before: the transcript is not touched, the restarted claude waits at a user's interrupt and
        // continues an unfinished turn by itself (Claude Code's own resume), and no stop watch is armed — except
        // the one a fork's persisted "Fork interrupted" intent re-arms (SessionInfo::stopForkedTurn). Also the
        // answer for every non-interactive restart (a Telegram restart with nothing to ask, the ▶ Reactivate of
        // an errored or exited session, a restart whose question could not be shown) and for the first question's
        // "Restart interrupted" (the user's interrupt stays as it is).
        KeepInterrupted = 0,
        // Take the interrupt back before the restarted claude starts (the user said so — the first question's "Restart
        // uninterrupted"): the restart plans the
        // rewind line, holds the new connection's Start until the old claude has exited (it would re-stamp its
        // leaf at exit — ApiErrorRewind.h, TIMING), appends the line, and starts the claude with
        // CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1 in its environment so it continues by itself. Clears a fork's
        // persisted stop intent (the user lets the turn run).
        Uninterrupt = 1,
        // Interactive: plan first and ASK what the restart meets (the PC's dialog in the window the user clicked
        // in; Telegram asks with its own buttons and passes one of the answers) — the first question when the
        // active branch ends in a user interrupt that Claude Code would continue after a rewind, else the third
        // when the restarted claude would continue a turn by itself. Nothing to ask about == KeepInterrupted.
        Ask = 2,
        // "Restart interrupted" (the third question): the restarted claude would continue a turn by itself (its
        // shutdown cut it, a tool call was in flight, a crash cut it), and the user wants it to WAIT. The restart
        // goes as KeepInterrupted, then records the stop intent on the session (SessionInfo::stopForkedTurn, the
        // fork's persisted flag — it means "stop the turn the next start continues", whatever made the session)
        // and arms the FORK STOP WATCH on its tab: the tab is locked read-only and ONE Esc is pressed the moment
        // the restarted claude's heartbeat reports the continued turn running (DecideForkTurnStop below).
        // ⚠ Appended after Ask on purpose: the values are compared and passed across windows, never persisted,
        // but a 0 / 1 / 2 a caller already uses must keep meaning what it meant.
        // Situation B (2026-11-06: the turn died on an API error after output began — the user's rule: "interrupted
        // keeps but replaces error with regular interrupt"): the error is taken back ALL THE SAME (the restart's own
        // rewind for a resume, the fork-source take-back for a never-messaged fork's re-fork) and the restarted claude
        // gets CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1 — then the stop watch above presses ONE Esc the moment it runs the
        // continuation, so the turn waits with Claude Code's own "[Request interrupted by user]" in place of the error
        // (a later restart then gets the first question, and its "uninterrupted" continues it).
        StopContinuedTurn = 3,
        // "Restart uninterrupted" (the third question): the restarted claude continues the turn on its own, as a
        // restart always let it. Mechanically KeepInterrupted, except that a fork's persisted stop intent is
        // CLEARED instead of re-armed — the user just chose to let the turn run. Situation B: the API-error take-back
        // (the restart's own rewind for a resume; the fork-source take-back for a never-messaged fork's re-fork) plus
        // CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1 for this one start (a settings file that sets the switch still wins),
        // so the restarted claude continues the turn by itself.
        // Situation D (a cut-off turn hidden under rows a resume waits at): the restart takes back what hides the turn, as every
        // restart of such a conversation does (KeepInterrupted and StopContinuedTurn included: nothing here depends on the
        // answer), and the restarted claude continues it.
        LetTurnContinue = 4,
    };

    // What a Fork does about the source's turn it would continue by itself (HOOKS.md "Interrupted turns").
    enum class ForkTurnChoice : int32_t
    {
        // Fork as before: the fork continues the source's unfinished turn on its own (Claude Code's resume).
        // Also the answer for every programmatic fork (the AI search's fork tool) and for a source at rest.
        Uninterrupted = 0,
        // Stop the fork's continued turn: Agentmaster arms the FORK STOP WATCH on the new session — the fork's
        // tab is locked read-only, and ONE Esc is pressed the moment the fork's claude reports a running turn;
        // the tab is unlocked once the turn stopped (or nothing ran). The intent is persisted on the fork's
        // record (SessionInfo::stopForkedTurn) until a resume of the fork would no longer continue anything.
        Interrupted = 1,
        // Interactive: decide whether a fork of the source would continue a turn (the source's transcript tail
        // + CLAUDE_CODE_RESUME_INTERRUPTED_TURN + the source's live state) and, when it would, ASK. Nothing to
        // ask about == Uninterrupted.
        Ask = 2,
        // "Fork uninterrupted" when the source's turn was STOPPED — by an API error after output began (situation B)
        // or by the user's own interrupt (situation C) — which a fork would wait at (the user's requests of
        // 2026-11-06: "removing this error on a starting tab should auto-continue"; "a fork session that picks
        // uninterrupted removes error and interrupt so auto-resume works"). Agentmaster takes the stop back for the
        // fork — the rewind line (the API-error one, else the interrupt one) is appended to the SOURCE's transcript
        // right before the launch (ApiErrorRewind.h RewindApiErrorTailForForkSource / RewindInterruptTailForForkSource:
        // the fork reads the file once, at its start, and a live source claude is allowed) — gives the fork's launch
        // CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1 (a settings file that sets the switch still wins), and starts the fork
        // at once, so it continues the turn by itself. Also "Fork uninterrupted" of a source whose cut-off turn is hidden
        // (situation D): what hides it is taken back the same way (TakeBackBuriedTurnForForkSource).
        TakeBackAndContinue = 3,
        // "Fork interrupted" when the source's turn died on an API error (situation B — the user's rule of 2026-11-06:
        // "interrupted keeps but replaces error with regular interrupt"). The same take-back, switch and start as
        // TakeBackAndContinue, PLUS the fork stop watch (the persisted intent, the tab locked, ONE Esc the moment the
        // fork's claude runs the turn it continues) — so the fork waits, and its branch ends in Claude Code's own
        // "[Request interrupted by user]" instead of the error. Situation C's "Fork interrupted" is plain Uninterrupted
        // (the source's interrupt is a regular one already: the fork waits at it). Situation D's is this one: the fork must
        // run the turn for the Esc to leave it interrupted, not hidden.
        TakeBackAndInterrupt = 4,
    };

    // The log word of a restart choice ("keep-interrupted" / "uninterrupt" / "ask" / "stop-continued-turn" /
    // "let-turn-continue"). Pure; never throws.
    //   c — the choice.
    // Returns a static string ("unknown" for a value outside the enum — a choice cast from a stray integer).
    inline const wchar_t* RestartTurnChoiceName(RestartTurnChoice c) noexcept
    {
        switch (c)
        {
        case RestartTurnChoice::KeepInterrupted:
            return L"keep-interrupted";
        case RestartTurnChoice::Uninterrupt:
            return L"uninterrupt";
        case RestartTurnChoice::Ask:
            return L"ask";
        case RestartTurnChoice::StopContinuedTurn:
            return L"stop-continued-turn";
        case RestartTurnChoice::LetTurnContinue:
            return L"let-turn-continue";
        }
        return L"unknown";
    }

    // The log word of a fork choice ("uninterrupted" / "interrupted" / "ask" / "take-back-and-continue" /
    // "take-back-and-interrupt"). Pure; never throws.
    //   c — the choice.
    // Returns a static string ("unknown" for a value outside the enum).
    inline const wchar_t* ForkTurnChoiceName(ForkTurnChoice c) noexcept
    {
        switch (c)
        {
        case ForkTurnChoice::Uninterrupted:
            return L"uninterrupted";
        case ForkTurnChoice::Interrupted:
            return L"interrupted";
        case ForkTurnChoice::Ask:
            return L"ask";
        case ForkTurnChoice::TakeBackAndContinue:
            return L"take-back-and-continue";
        case ForkTurnChoice::TakeBackAndInterrupt:
            return L"take-back-and-interrupt";
        }
        return L"unknown";
    }

    // Does this fork choice take the source's stop back (an API error, a user interrupt, the rows that hide a cut-off turn)
    // before the launch — the line in the source's file, the switch for the fork, the in-place start? Pure; never throws.
    //   c — the choice.
    // Returns true for TakeBackAndContinue and TakeBackAndInterrupt.
    inline bool ForkTurnTakesBack(ForkTurnChoice c) noexcept
    {
        return c == ForkTurnChoice::TakeBackAndContinue || c == ForkTurnChoice::TakeBackAndInterrupt;
    }

    // Does this fork choice arm the fork stop watch on the new fork (the persisted intent, the lock, ONE Esc)? Pure; never
    // throws.
    //   c — the choice.
    // Returns true for Interrupted and TakeBackAndInterrupt.
    inline bool ForkTurnArmsStopWatch(ForkTurnChoice c) noexcept
    {
        return c == ForkTurnChoice::Interrupted || c == ForkTurnChoice::TakeBackAndInterrupt;
    }

    // The words a fork's [nav] done line (`fork-managed-done`, `sessions fork-done`; LOGGING.md) ends with for the user's turn
    // choice: " (fork interrupted)" — the words that line always carried for the stop watch, kept so a grep of an older log
    // still matches — and the take-backs' own. The take-back's OUTCOME (appended, skipped, failed) is its own line
    // (`[api-error-rewind]` / `[interrupt-rewind]` / `[buried-turn]`, written by the seam); this one records only what the user picked. Pure; never throws
    // beyond allocation.
    //   c        — the choice the fork was launched with.
    //   tookBack — whether the seam ran the take-back: false for a take-back choice on a fork with no source transcript (it
    //              starts fresh, with no stop to take back).
    // Returns the suffix with its leading space; empty for Uninterrupted and Ask (a plain fork).
    inline std::wstring ForkTurnNavSuffix(ForkTurnChoice c, bool tookBack)
    {
        switch (c)
        {
        case ForkTurnChoice::Interrupted:
            return L" (fork interrupted)";
        case ForkTurnChoice::TakeBackAndContinue:
            return tookBack ? L" (fork uninterrupted, after the take-back of the source's stop)" : L" (fork uninterrupted; a fresh fork: nothing to take back)";
        case ForkTurnChoice::TakeBackAndInterrupt:
            return tookBack ? L" (fork interrupted, after the take-back of the source's stop: a regular interrupt replaces it)" :
                              L" (fork interrupted; a fresh fork: nothing to take back)";
        default:
            return {};
        }
    }

    // The choice a fork seam carries out for a choice that came from ELSEWHERE — another window's request (the AI search's fork
    // tool), the Telegram bot's remote launch: every decided answer as it is; Ask — which a caller that asked already never
    // sends — and a value outside the enum (a choice cast from a stray integer) fork as before (Uninterrupted), because the
    // seam cannot ask on a requester's behalf. The ONE rule of every pass-through, so a new answer reaches all of them. Pure.
    //   c — the choice received.
    // Returns the choice to launch with. Never throws.
    inline ForkTurnChoice ForkTurnChoiceForLaunch(ForkTurnChoice c) noexcept
    {
        switch (c)
        {
        case ForkTurnChoice::Interrupted:
        case ForkTurnChoice::TakeBackAndContinue:
        case ForkTurnChoice::TakeBackAndInterrupt:
            return c;
        default:
            return ForkTurnChoice::Uninterrupted;
        }
    }

    // Claude Code's truthiness rule for its environment switches (2.1.291: `["1","true","yes","on"]
    // .includes(v.toLowerCase().trim())`), so "On", " yes " and "1" count and "0", "false", "" do not. ASCII
    // case folding and trimming only — the accepted words are ASCII. Pure; never throws.
    //   value — the variable's raw value.
    // Returns true when Claude Code would read the switch as ON.
    inline bool IsClaudeEnvTruthy(std::wstring_view value) noexcept
    {
        // JavaScript's trim() also removes Unicode spaces; a value written with one is not worth a table — an
        // ASCII space, tab, CR or LF is what a settings file or a `set` line realistically carries.
        while (!value.empty() && (value.front() == L' ' || value.front() == L'\t' || value.front() == L'\r' || value.front() == L'\n'))
        {
            value.remove_prefix(1);
        }
        while (!value.empty() && (value.back() == L' ' || value.back() == L'\t' || value.back() == L'\r' || value.back() == L'\n'))
        {
            value.remove_suffix(1);
        }
        if (value.size() > 4)
        {
            return false; // longer than "true": none of the four words
        }
        wchar_t lower[5]{};
        for (size_t i = 0; i < value.size(); ++i)
        {
            const wchar_t c = value[i];
            lower[i] = (c >= L'A' && c <= L'Z') ? static_cast<wchar_t>(c - L'A' + L'a') : c;
        }
        const std::wstring_view v{ lower, value.size() };
        return v == L"1" || v == L"true" || v == L"yes" || v == L"on";
    }

    // ===== the FORK STOP WATCH — the pure decision (TerminalPage::_ForkTurnStopTick runs it) =================
    // A fork whose user chose "Fork interrupted" is watched from its launch until its continued turn is stopped,
    // or until it is clear that nothing will run. The tab is read-only (locked) meanwhile. A restarted session whose
    // user chose "Restart interrupted" (RestartTurnChoice::StopContinuedTurn) gets the very same watch: everything
    // below speaks of "the fork", and holds word for word for the restarted claude of that tab. The signal is the
    // fork's OWN heartbeat (~/.claude/sessions/<pid>.json of the claude.exe under the fork's ConPTY): Claude Code
    // rewrites it at every status change, and its "busy" was the first sign of the auto-continue in every probe
    // (~5 s after launch; the request followed ~0.4–1.1 s later). A turn that re-runs a TOOL starts executing
    // it almost at once, so the watch polls fast (kForkTurnStopFastTickMs) as soon as the fork's claude exists.

    // The watch's tick while some watched fork has STARTED (its claude runs): the Esc must land within the first
    // ~100 ms of the turn, before a re-issued tool call can do anything.
    inline constexpr int64_t kForkTurnStopFastTickMs = 100;
    // The tick while every watched fork is still dormant (a background tab starts on a human's first visit, which
    // can be hours away): cheap, and still well inside the ~4 s between a claude's start and its auto-continue.
    inline constexpr int64_t kForkTurnStopSlowTickMs = 1000;
    // How long the fork may sit idle with its input box on screen before the watch concludes that the fork did
    // NOT continue a turn (the source had finished by the time the fork started, or the switch was off) and
    // unlocks the tab. Claude Code submits the continuation as the REPL mounts, so a few seconds of idle with
    // the box up is conclusive.
    inline constexpr int64_t kForkTurnStopIdleSettleMs = 6000;
    // The belt behind the idle settle (a heartbeat or a box that cannot be read): this long after the fork's
    // claude started with no turn seen, the watch gives the tab back. Generous next to the ~5 s a start took in the
    // probe (a start that loads many MCP servers takes longer), short enough that a startup dialog the lock keeps the
    // user from answering is not held for long.
    inline constexpr int64_t kForkTurnStopStartCapMs = 45000;
    // How often the watch reads the fork's input box while the heartbeat says idle (a scan of the terminal buffer,
    // not needed at the 100 ms tick).
    inline constexpr int64_t kForkTurnStopBoxProbeMs = 500;
    // After an Esc: the turn must stop within this, else the next Esc goes (an Esc can be swallowed while the
    // TUI is busy). Generous on purpose: two Esc presses within Claude Code's double-press window on an idle,
    // empty box would open its rewind menu.
    inline constexpr int64_t kForkTurnStopVerifyMs = 1500;
    // Esc presses before the watch gives up (unlocks and logs; the user stops it by hand).
    inline constexpr int32_t kForkTurnStopMaxPresses = 3;
    // How often the watch may look for the fork's claude.exe in its ConPTY's process tree (a Toolhelp snapshot,
    // ~10 ms) while it is not found yet.
    inline constexpr int64_t kForkTurnStopPidLookupMs = 400;

    // What one tick knows about a watched fork. Built by the page from its control, the fork's heartbeat and the
    // registry; every time is a tick-clock value (GetTickCount64) except where a field says otherwise.
    struct ForkTurnStopFacts
    {
        // The fork's tab, control or connection is gone, or the connection CLOSED (the claude exited): the watch
        // ends without pressing anything.
        bool connectionGone{ false };
        // The fork's connection is Connected: its claude was spawned (a background tab stays NotConnected until
        // its first visit).
        bool started{ false };
        // The tick at which the watch first saw `started` (0 while not started).
        int64_t startedAtMs{ 0 };
        // The fork's claude heartbeat was read THIS tick (its pid known and its file parsed for that process).
        bool heartbeatKnown{ false };
        // The heartbeat's status is "busy" or "waiting": a turn runs (or waits on a question it re-asked).
        bool turnRunning{ false };
        // The registry's derived state is Running or NeedsApproval — the scanner's belt for a heartbeat that
        // cannot be read (seconds late, so it only matters when the heartbeat never answers).
        bool registryRunning{ false };
        // The first tick of the current stretch in which the heartbeat said "idle" AND the fork's input box was
        // on screen (0 = not in such a stretch). Reset whenever either stops holding.
        int64_t idleBoxSinceMs{ 0 };
        // Esc presses made so far for this connection, and the tick of the last one.
        int32_t presses{ 0 };
        int64_t lastPressMs{ 0 };
    };

    // What the watch does after a tick.
    enum class ForkTurnStopAction
    {
        Wait, // nothing yet: keep watching (and keep the tab locked once it started)
        PressEsc, // press ONE Esc into the fork's input (a turn runs, or the last press did not stop it yet)
        Stopped, // a press stopped the turn: unlock, done
        NothingToStop, // the fork started and ran no turn: unlock, done
        GaveUp, // presses ran out and the turn still runs: unlock, log — the user must stop it by hand
        Gone, // the tab / connection went away: drop the watch (the persisted intent stays for the next launch)
    };

    // The decision for one tick. Pure and total; never throws.
    //   f     — what this tick knows (see ForkTurnStopFacts).
    //   nowMs — the tick clock now (the same clock as every time in `f`).
    // Returns the action. The rules, in order: a gone connection ends the watch; a dormant one waits (unbounded —
    // a background tab may be visited hours later); before any press a running turn is pressed at once, and an
    // idle fork with its box up for kForkTurnStopIdleSettleMs (or any fork kForkTurnStopStartCapMs after its
    // start) had nothing to stop; after a press a heartbeat that no longer says busy/waiting means stopped (with
    // no heartbeat: the registry not Running once the verify window passed), a turn that still runs after
    // kForkTurnStopVerifyMs is pressed again, and after kForkTurnStopMaxPresses the watch gives up.
    inline ForkTurnStopAction DecideForkTurnStop(const ForkTurnStopFacts& f, int64_t nowMs) noexcept
    {
        if (f.connectionGone)
        {
            return ForkTurnStopAction::Gone;
        }
        if (!f.started)
        {
            return ForkTurnStopAction::Wait;
        }
        // The heartbeat is the authority whenever it answers; the registry only stands in for a heartbeat that
        // cannot be read (an older claude without the file, a denied read).
        const bool running = f.heartbeatKnown ? f.turnRunning : f.registryRunning;
        if (f.presses == 0)
        {
            if (running)
            {
                return ForkTurnStopAction::PressEsc;
            }
            if (f.idleBoxSinceMs != 0 && nowMs - f.idleBoxSinceMs >= kForkTurnStopIdleSettleMs)
            {
                return ForkTurnStopAction::NothingToStop;
            }
            if (f.startedAtMs != 0 && nowMs - f.startedAtMs >= kForkTurnStopStartCapMs)
            {
                return ForkTurnStopAction::NothingToStop;
            }
            return ForkTurnStopAction::Wait;
        }
        if (f.heartbeatKnown)
        {
            if (!f.turnRunning)
            {
                return ForkTurnStopAction::Stopped;
            }
        }
        else if (!f.registryRunning && nowMs - f.lastPressMs >= kForkTurnStopVerifyMs)
        {
            // No heartbeat to ask: the registry is seconds late, so it is believed only after the verify window.
            return ForkTurnStopAction::Stopped;
        }
        if (nowMs - f.lastPressMs < kForkTurnStopVerifyMs)
        {
            return ForkTurnStopAction::Wait; // the TUI needs a moment to stop and rewrite its heartbeat
        }
        return f.presses < kForkTurnStopMaxPresses ? ForkTurnStopAction::PressEsc : ForkTurnStopAction::GaveUp;
    }

    // The log word of an action ("wait" / "press-esc" / "stopped" / "nothing-to-stop" / "gave-up" / "gone").
    // Pure; never throws.
    //   a — the action.
    // Returns a static string.
    inline const wchar_t* ForkTurnStopActionName(ForkTurnStopAction a) noexcept
    {
        switch (a)
        {
        case ForkTurnStopAction::Wait:
            return L"wait";
        case ForkTurnStopAction::PressEsc:
            return L"press-esc";
        case ForkTurnStopAction::Stopped:
            return L"stopped";
        case ForkTurnStopAction::NothingToStop:
            return L"nothing-to-stop";
        case ForkTurnStopAction::GaveUp:
            return L"gave-up";
        case ForkTurnStopAction::Gone:
            return L"gone";
        }
        return L"unknown";
    }

    // ===== the questions' words (the PC's dialogs; Telegram builds its own HTML from the same facts) ========

    // How Claude Code's CLAUDE_CODE_RESUME_INTERRUPTED_TURN stands for the claude a restart starts — the switch that
    // makes a resumed claude SEND the continuation by itself instead of only preparing it.
    enum class AutoContinueAtRestart : int32_t
    {
        // On where the session runs (a settings file's env, or the environment): the restarted claude continues.
        On = 0,
        // Set nowhere: the restart adds it to its one claude's environment (ClaudeSpawnSpec env), so it continues.
        TurnedOnForThisRestart = 1,
        // A settings file sets it OFF, and a settings file's env overrides a process environment: the restart cannot
        // turn it on. The interrupt is still taken back; the restarted claude then waits, and the user's next
        // message continues the turn.
        OffInSettings = 2,
    };

    // The value of AutoContinueAtRestart for a switch resolved by ResolveClaudeAutoContinue (ApiErrorRewind.h).
    // Pure; never throws.
    //   on             — the switch resolved truthy.
    //   fromSettings   — the deciding value came from a settings file (not the spawn / process environment, and
    //                    not "nowhere").
    // Returns On, TurnedOnForThisRestart (off and not decided by a settings file — the spawn env wins) or
    // OffInSettings.
    inline AutoContinueAtRestart ClassifyAutoContinueAtRestart(bool on, bool fromSettings) noexcept
    {
        if (on)
        {
            return AutoContinueAtRestart::On;
        }
        return fromSettings ? AutoContinueAtRestart::OffInSettings : AutoContinueAtRestart::TurnedOnForThisRestart;
    }

    // How many distinct asides a question lists before it says "and N more" — a long run of retried /login commands must not
    // turn a dialog into a list.
    inline constexpr size_t kAsidesListedInQuestion = 5;

    // The questions' words for what the user ran after a stop (ApiErrorRewindPlan::asides / InterruptRewindPlan::asides —
    // "/login", "!git status"): each distinct entry once, in the order first run, with "×N" when it was run N times, joined
    // as English joins a list ("/login", "/login and /model", "/login, /model and !git status"); past
    // kAsidesListedInQuestion distinct entries the rest are counted ("…, and 2 more"). The questions name them because a
    // take-back moves them onto the dead branch with the stop — the continued turn does not see them (the user's pick of
    // 2026-12-15 for `!` lines: "Drop it, named"). Pure.
    //   asides — the labels, oldest first (empty = nothing was run after the stop).
    // Returns the phrase; "" for no asides (the bodies then say nothing about them).
    // Throws std::bad_alloc only.
    inline std::wstring DescribeAsidesForQuestion(const std::vector<std::wstring>& asides)
    {
        // Distinct entries in first-run order with their counts (a handful at most: a linear scan beats a map here).
        std::vector<std::pair<std::wstring, size_t>> distinct;
        for (const auto& a : asides)
        {
            bool found = false;
            for (auto& d : distinct)
            {
                if (d.first == a)
                {
                    ++d.second;
                    found = true;
                    break;
                }
            }
            if (!found)
            {
                distinct.emplace_back(a, size_t{ 1 }); // a size_t, not an int: no signed-to-unsigned conversion inside the pair's constructor
            }
        }
        if (distinct.empty())
        {
            return {};
        }
        const size_t listed = distinct.size() < kAsidesListedInQuestion ? distinct.size() : kAsidesListedInQuestion;
        const size_t more = distinct.size() - listed;
        std::wstring s;
        for (size_t i = 0; i < listed; ++i)
        {
            if (i > 0)
            {
                // The last listed entry takes "and" — unless an "and N more" follows, which then carries it.
                s += (i + 1 == listed && more == 0) ? L" and " : L", ";
            }
            s += distinct[i].first;
            if (distinct[i].second > 1)
            {
                s += L" \x00D7" + std::to_wstring(distinct[i].second);
            }
        }
        if (more > 0)
        {
            s += L", and " + std::to_wstring(more) + L" more";
        }
        return s;
    }

    // The body of the RESTART question ("Restart a session you interrupted?" — the first question; its buttons are "Restart
    // interrupted" = KeepInterrupted and "Restart uninterrupted" = Uninterrupt, the words of every restart and fork question).
    // Pure.
    //   title         — the session's title ("" = say "this session").
    //   duringToolUse — the interrupt came during a tool call ("[Request interrupted by user for tool use]").
    //   resendsPrompt — the rewind lands on the user's own prompt (Claude Code sends it again), else on a finished
    //                   tool result (it carries on from there).
    //   promptText    — resendsPrompt: the prompt's first line (capped by the caller; "" = not shown).
    //   autoContinue  — how CLAUDE_CODE_RESUME_INTERRUPTED_TURN stands for the restarted claude (the text says what
    //                   that means when it is not simply on).
    //   offSource     — OffInSettings: the settings file that turns it off ("" = not named).
    //   asides        — what the user ran after the interrupt (DescribeAsidesForQuestion; "" = nothing): the uninterrupted
    //                   answer moves it onto the dead branch too, and the text says so. Defaulted so a caller that never
    //                   heard of the asides reads as before.
    // Returns the text (paragraphs separated by a blank line).
    // Throws std::bad_alloc only.
    inline std::wstring UninterruptQuestionBody(std::wstring_view title, bool duringToolUse, bool resendsPrompt, std::wstring_view promptText, AutoContinueAtRestart autoContinue, std::wstring_view offSource, std::wstring_view asides = {})
    {
        std::wstring s = L"You interrupted ";
        s += title.empty() ? std::wstring{ L"this session" } : (L"\x201C" + std::wstring{ title } + L"\x201D");
        s += duringToolUse ? L" during a tool call." : L" in the middle of a reply.";
        // The answers are named as the dialog's buttons are (2026-11-06: "Restart uninterrupted" / "Restart interrupted", the
        // words of every restart and fork question).
        s += L"\n\nRestart uninterrupted: before the restart, Agentmaster adds one line to the session's transcript that takes the interruption back. ";
        if (autoContinue == AutoContinueAtRestart::OffInSettings)
        {
            // The switch is off in a settings file, which outranks the environment the restart could set: say what
            // happens instead of promising an automatic continuation.
            s += L"Claude Code's CLAUDE_CODE_RESUME_INTERRUPTED_TURN is off";
            if (!offSource.empty())
            {
                s += L" (in " + std::wstring{ offSource } + L")";
            }
            s += L", so the restarted Claude waits with the turn unfinished, and your next message continues it \x2014 ";
        }
        else
        {
            s += L"The restarted Claude then continues the turn by itself \x2014 ";
        }
        if (resendsPrompt)
        {
            s += promptText.empty() ? std::wstring{ L"from your prompt, sent again." } : (L"from your prompt \x201C" + std::wstring{ promptText } + L"\x201D, sent again.");
        }
        else
        {
            s += L"from the last step that finished.";
        }
        s += L" Nothing is deleted: the interrupted reply stays in the file, on a branch the conversation no longer follows.";
        if (!asides.empty())
        {
            // The user's pick of 2026-12-15 ("Drop it, named"): say what the take-back moves aside besides the reply, because
            // the continued turn will not see it (a /login is harmless; a `!` line's output may have been meant for Claude).
            s += L" What you ran after the interrupt (" + std::wstring{ asides } + L") goes onto that branch too, so the continued turn does not see it.";
        }
        if (autoContinue == AutoContinueAtRestart::TurnedOnForThisRestart)
        {
            s += L" (Claude Code's CLAUDE_CODE_RESUME_INTERRUPTED_TURN is not set here; this one restart sets it.)";
        }
        s += L"\n\nRestart interrupted: the restarted session waits for you, interrupted as it is now.";
        return s;
    }

    // The body of the FORK question ("Fork a session in the middle of a turn?"). Pure.
    //   title       — the source's title ("" = say "this session").
    //   resendsPrompt — the fork would send the source's last prompt again (the turn had produced no step yet),
    //                 else it continues from the last finished step.
    //   rerunTool   — the source was in this tool call (its name), which the fork re-runs ("" = none known).
    //   sourceRunning — the source is running right now (vs. a turn left unfinished on disk — a crash, an error).
    //   asides      — situation D: what the user ran over the cut-off turn (DescribeAsidesForQuestion; "" = nothing). Both
    //                 answers take it back for the fork, so it is said once, before them. Defaulted: a plain unfinished turn
    //                 has nothing over it.
    //   message     — the fork dialog holds a first message (AI_TITLES.md §14): each answer then says when it is sent instead of
    //                 "waits for you". Defaulted: without one the text is what it always was.
    // Returns the text (paragraphs separated by a blank line).
    // Throws std::bad_alloc only.
    inline std::wstring ForkTurnQuestionBody(std::wstring_view title, bool resendsPrompt, std::wstring_view rerunTool, bool sourceRunning, std::wstring_view asides = {}, bool message = false)
    {
        std::wstring s = title.empty() ? std::wstring{ L"This session" } : (L"\x201C" + std::wstring{ title } + L"\x201D");
        s += sourceRunning ? L" is in the middle of a turn." : L" stopped in the middle of a turn.";
        s += L" A fork starts from the same conversation, and Claude Code continues that turn in the fork by itself as soon as the fork's Claude starts";
        if (!rerunTool.empty())
        {
            s += L" \x2014 the " + std::wstring{ rerunTool } + L" call it was running runs again in the fork";
        }
        else if (resendsPrompt)
        {
            s += L" \x2014 the last prompt is sent again";
        }
        s += L".";
        if (!asides.empty())
        {
            s += L" What you ran after it stopped (" + std::wstring{ asides } + L") stays out of the fork either way; the source keeps it.";
        }
        s += message ? L"\n\nFork interrupted: Agentmaster locks the fork's tab and presses Esc the moment the fork starts running, then sends your message." :
                       L"\n\nFork interrupted: Agentmaster locks the fork's tab and presses Esc the moment the fork starts running, so the fork waits for you.";
        s += L"\n\nFork uninterrupted: the fork runs the turn on its own";
        s += sourceRunning ? L", beside the original" : L"";
        s += message ? L", then gets your message." : L".";
        return s;
    }

    // The body of the third question, the RESTART of a turn that would go on ("Restart a session in the middle of a
    // turn?" — the fork question's words for a restart). Pure.
    //   title         — the session's title ("" = say "this session").
    //   resendsPrompt — the restarted claude would send the last prompt again (the turn had produced no step yet), else
    //                   it continues from the last finished step.
    //   rerunTool     — a tool call in flight at the tail (its name), which the restarted claude runs again ("" = none
    //                   known). Claude Code's loader drops a call with no result and goes on from the row before it.
    //   turnRunning   — the turn runs right now (Running / Needs approval: the restart's own shutdown cuts it), vs. a
    //                   turn left unfinished on disk (a crash, an exit, an error before any output).
    //   asides        — situation D: what the user ran over the cut-off turn (DescribeAsidesForQuestion; "" = nothing). The
    //                   restart takes it back with whatever else hides the turn, whichever answer is picked, so it is said
    //                   once, before them. Defaulted: a plain unfinished turn has nothing over it.
    // Returns the text (paragraphs separated by a blank line); the two answers are named as the dialog's buttons are
    // ("Restart interrupted" / "Restart uninterrupted").
    // Throws std::bad_alloc only.
    inline std::wstring RestartTurnQuestionBody(std::wstring_view title, bool resendsPrompt, std::wstring_view rerunTool, bool turnRunning, std::wstring_view asides = {})
    {
        std::wstring s = title.empty() ? std::wstring{ L"This session" } : (L"\x201C" + std::wstring{ title } + L"\x201D");
        s += turnRunning ? L" is in the middle of a turn." : L" stopped in the middle of a turn.";
        // The restart's mechanism in one clause: the old claude ends, the conversation resumes in a new one, and Claude
        // Code's resume — not Agentmaster — is what continues the turn (so the user knows what "uninterrupted" leaves to it).
        s += L" A restart resumes the conversation in a new Claude, and Claude Code continues that turn by itself as soon as it starts";
        if (!rerunTool.empty())
        {
            s += L" \x2014 the " + std::wstring{ rerunTool } + L" call it was running runs again";
        }
        else if (resendsPrompt)
        {
            s += L" \x2014 the last prompt is sent again";
        }
        s += L".";
        if (!asides.empty())
        {
            s += L" What you ran after it stopped (" + std::wstring{ asides } + L") goes out of the conversation either way, so the restarted Claude does not see it.";
        }
        s += L"\n\nRestart interrupted: Agentmaster locks the tab and presses Esc the moment the restarted Claude starts running, so it waits for you.";
        s += L"\n\nRestart uninterrupted: the restarted Claude carries on with the turn on its own.";
        return s;
    }

    // The body of the restart AND fork questions in SITUATION B — a turn that died on an API error after output began, which
    // a restarted claude (or a fork) would wait at unless Agentmaster takes the error back (the user's request of
    // 2026-11-06: "I want restart/fork to also be able to tackle this error as part of interrupted/uninterrupted choice.
    // removing this error on a starting tab should auto-continue"). Pure.
    //   fork          — the fork question's words (the take-back goes into the SOURCE's transcript), else the restart's.
    //   title         — the session's (a fork: the source's) title ("" = say "this session").
    //   errorText     — the error's text as Claude Code wrote it (its first line, capped by the planner; "" = not quoted).
    //   resendsPrompt — the take-back lands on the user's prompt (Claude Code sends it again), else on a finished tool
    //                   result (it carries on from there).
    //   autoContinue  — how CLAUDE_CODE_RESUME_INTERRUPTED_TURN stands for the claude that starts: On, set for this one start
    //                   (TurnedOnForThisRestart), or off in a settings file (OffInSettings: the take-back still happens, and
    //                   the user's next message continues the turn — the text says so instead of promising it).
    //   offSource     — OffInSettings: the settings file that turns it off ("" = not named).
    //   asides        — what the user ran after the error (DescribeAsidesForQuestion; "" = nothing — say a /login after
    //                   "Please run /login"): BOTH answers take the error back, so both move it onto the dead branch, and the
    //                   first paragraph says so (a fork's source keeps it). Defaulted so an older caller reads as before.
    //   message       — the fork dialog holds a first message (AI_TITLES.md §14): each answer then says when it is sent. A fork's
    //                   only; ignored for a restart, whose question has no message box. Defaulted: the text is what it was.
    // Returns the text (paragraphs separated by a blank line); the answers are named as the dialogs' buttons are.
    // Throws std::bad_alloc only.
    inline std::wstring ApiErrorTurnQuestionBody(bool fork, std::wstring_view title, std::wstring_view errorText, bool resendsPrompt, AutoContinueAtRestart autoContinue, std::wstring_view offSource, std::wstring_view asides = {}, bool message = false)
    {
        const bool sends = fork && message;
        std::wstring s = L"The last turn of ";
        s += title.empty() ? std::wstring{ L"this session" } : (L"\x201C" + std::wstring{ title } + L"\x201D");
        s += L" stopped on an API error";
        if (!errorText.empty())
        {
            s += L": \x201C" + std::wstring{ errorText } + L"\x201D";
        }
        s += fork ? L". A fork starts from the same conversation, so it would wait at that error too." : L". A restarted Claude would wait at that error.";
        if (!asides.empty())
        {
            // Both answers below take the error back (the user's rule of 2026-11-06), so both move what was run after it off
            // the branch — said once, here, instead of in each answer (the pick of 2026-12-15: "Drop it, named").
            s += fork ? (L" What you ran after the error (" + std::wstring{ asides } + L") stays out of the fork either way; the source keeps it.") :
                        (L" What you ran after the error (" + std::wstring{ asides } + L") goes with it either way, so the restarted Claude does not see it.");
        }
        s += fork ? L"\n\nFork uninterrupted: Agentmaster takes the error back for the fork (one line added to the end of the source's transcript; nothing is deleted, and the source stays where it is), " :
                    L"\n\nRestart uninterrupted: Agentmaster takes the error back (one line added to the end of the transcript; nothing is deleted), ";
        if (autoContinue == AutoContinueAtRestart::OffInSettings)
        {
            // A settings file outranks the environment the start could set: say what happens instead of promising it.
            s += L"but Claude Code's CLAUDE_CODE_RESUME_INTERRUPTED_TURN is off";
            if (!offSource.empty())
            {
                s += L" (in " + std::wstring{ offSource } + L")";
            }
            s += sends ? L", so nothing continues by itself: your message continues the turn." :
                 fork  ? L", so the fork waits with the turn unfinished, and your next message there continues it." :
                         L", so the restarted Claude waits with the turn unfinished, and your next message continues it.";
        }
        else
        {
            s += fork ? L"and the fork continues the turn by itself as soon as it starts \x2014 " : L"and the restarted Claude continues the turn by itself \x2014 ";
            s += resendsPrompt ? L"your prompt is sent again." : L"from the last step that finished.";
            if (autoContinue == AutoContinueAtRestart::TurnedOnForThisRestart)
            {
                s += fork ? L" (Claude Code's CLAUDE_CODE_RESUME_INTERRUPTED_TURN is not set here; this one fork sets it.)" :
                            L" (Claude Code's CLAUDE_CODE_RESUME_INTERRUPTED_TURN is not set here; this one restart sets it.)";
            }
            s += sends ? L" It gets your message when that turn is done." : L"";
        }
        // "Interrupted" takes the error back too (the user's rule of 2026-11-06: "interrupted keeps but replaces error with
        // regular interrupt"): the continuation the take-back lets start is stopped by ONE Esc, so the turn waits with Claude
        // Code's own interrupt in place of the error. With the switch off in a settings file nothing starts to stop: the error
        // is gone and the turn simply waits.
        if (autoContinue == AutoContinueAtRestart::OffInSettings)
        {
            s += sends ? L"\n\nFork interrupted: Agentmaster takes the error back for the fork too, then sends your message." :
                 fork  ? L"\n\nFork interrupted: Agentmaster takes the error back for the fork too, and the fork waits for you." :
                         L"\n\nRestart interrupted: Agentmaster takes the error back too, and the restarted Claude waits for you.";
        }
        else
        {
            s += sends ? L"\n\nFork interrupted: Agentmaster takes the error back for the fork too, then locks the fork's tab and presses Esc the moment the fork starts the turn, which leaves a regular interrupt in place of the error, then sends your message." :
                 fork  ? L"\n\nFork interrupted: Agentmaster takes the error back for the fork too, then locks the fork's tab and presses Esc the moment the fork starts the turn, so it waits for you with a regular interrupt in place of the error." :
                         L"\n\nRestart interrupted: Agentmaster takes the error back too, then presses Esc the moment the restarted Claude starts the turn, so it waits for you with a regular interrupt in place of the error.";
        }
        return s;
    }

    // The body of the fork question in SITUATION C — a source whose last turn the USER interrupted (Esc), which a fork would
    // wait at unless Agentmaster takes the interrupt back for it (the user's request of 2026-11-06: "a restart session (and
    // fork session) that picks uninterrupted removes error and interrupt so auto-resume works"). The restart of such a turn is
    // the first question (UninterruptQuestionBody). Pure.
    //   title         — the source's title ("" = say "this session").
    //   duringToolUse — the interrupt came during a tool call ("[Request interrupted by user for tool use]").
    //   resendsPrompt — the take-back lands on the user's prompt (Claude Code sends it again), else on a finished tool result.
    //   promptText    — resendsPrompt: the prompt's first line ("" = not quoted).
    //   autoContinue  — how CLAUDE_CODE_RESUME_INTERRUPTED_TURN stands for the fork (OffInSettings: the take-back happens,
    //                   and the user's next message in the fork continues the turn — said instead of promised).
    //   offSource     — OffInSettings: the settings file that turns it off ("" = not named).
    //   asides        — what the user ran after the interrupt (DescribeAsidesForQuestion; "" = nothing): "Fork uninterrupted"
    //                   leaves it out of the fork (the take-back moves it onto the dead branch of the fork's reading; the source
    //                   keeps it), and that answer says so. Defaulted so an older caller reads as before.
    //   message       — the fork dialog holds a first message (AI_TITLES.md §14): each answer then says when it is sent.
    //                   Defaulted: without one the text is what it always was.
    // Returns the text (paragraphs separated by a blank line); the answers are named as the dialog's buttons are.
    // Throws std::bad_alloc only.
    inline std::wstring ForkInterruptQuestionBody(std::wstring_view title, bool duringToolUse, bool resendsPrompt, std::wstring_view promptText, AutoContinueAtRestart autoContinue, std::wstring_view offSource, std::wstring_view asides = {}, bool message = false)
    {
        std::wstring s = L"You interrupted ";
        s += title.empty() ? std::wstring{ L"this session" } : (L"\x201C" + std::wstring{ title } + L"\x201D");
        s += duringToolUse ? L" during a tool call." : L" in the middle of a reply.";
        s += L" A fork starts from the same conversation, so it would wait at your interrupt too.";
        s += L"\n\nFork uninterrupted: Agentmaster takes the interrupt back for the fork (one line added to the end of the source's transcript; nothing is deleted, and the source stays where it is), ";
        if (autoContinue == AutoContinueAtRestart::OffInSettings)
        {
            s += L"but Claude Code's CLAUDE_CODE_RESUME_INTERRUPTED_TURN is off";
            if (!offSource.empty())
            {
                s += L" (in " + std::wstring{ offSource } + L")";
            }
            s += message ? L", so nothing continues by itself: your message continues the turn." : L", so the fork waits with the turn unfinished, and your next message there continues it.";
        }
        else
        {
            s += L"and the fork continues the turn by itself as soon as it starts \x2014 ";
            if (resendsPrompt)
            {
                s += promptText.empty() ? std::wstring{ L"your prompt is sent again." } : (L"your prompt \x201C" + std::wstring{ promptText } + L"\x201D is sent again.");
            }
            else
            {
                s += L"from the last step that finished.";
            }
            if (autoContinue == AutoContinueAtRestart::TurnedOnForThisRestart)
            {
                s += L" (Claude Code's CLAUDE_CODE_RESUME_INTERRUPTED_TURN is not set here; this one fork sets it.)";
            }
            s += message ? L" It gets your message when that turn is done." : L"";
        }
        if (!asides.empty())
        {
            // Only this answer takes the interrupt back ("Fork interrupted" is a plain fork that keeps everything), so only it
            // names what stays out (the pick of 2026-12-15: "Drop it, named").
            s += L" What you ran after the interrupt (" + std::wstring{ asides } + L") stays out of the fork; the source keeps it.";
        }
        s += message ? L"\n\nFork interrupted: the fork starts interrupted like its source, and gets your message at once." :
                       L"\n\nFork interrupted: the fork waits for you, interrupted like its source.";
        return s;
    }

    // Does a fork's first message (the fork dialog's, AI_TITLES.md §14) wait for a turn of the source that the fork goes on
    // with? Pure; never throws.
    //   asked        — there was a question about the source's turn (without one nothing goes on).
    //   userInterrupt — situation C: the source stopped at the user's own Esc.
    //   autoContinue — how CLAUDE_CODE_RESUME_INTERRUPTED_TURN stands where the fork runs.
    //   choice       — the answer.
    // Returns true when the message must wait: always with the fork stop watch (its Esc would cut the message's own turn off
    // otherwise), and when the fork continues the turn by itself. False for a fork that starts at rest: no question, situation C's
    // "Fork interrupted" (a plain fork of an interrupted source), or the switch turned off in a settings file, where nothing
    // starts by itself.
    inline bool ForkMessageWaitsForTurn(bool asked, bool userInterrupt, AutoContinueAtRestart autoContinue, ForkTurnChoice choice) noexcept
    {
        if (ForkTurnArmsStopWatch(choice))
        {
            return true;
        }
        if (!asked || autoContinue == AutoContinueAtRestart::OffInSettings)
        {
            return false;
        }
        return ForkTurnTakesBack(choice) || !userInterrupt;
    }
}
