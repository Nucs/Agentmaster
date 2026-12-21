// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the sticky card's ⎋ Esc and 🌙 Deactivate (MESSAGING.md §21.41), and ⏎ Enter beside ⎋ Esc (§21.61). The user's
// request (2026-10-27): "Telegram bot needs to be able to also per session: a. interrupt via sending esc onto the screen via esc
// button b. deactivate tab (and by that also claude stops running)". And (2026-11-25): "we have Esc integration that clicking
// sends Esc to the terminal window. Can we also have Enter next to Esc that does same but for enter" - with the user's picks of
// that day: "The raw key, exactly like Esc" (of four ways it could behave) and "Esc + Enter, Deactivate below" (the layout).
//
// What each one does:
//   ⎋ Esc          ONE Esc key written into the session's terminal, exactly as the user would press it at the PC. A running turn
//                  stops (Claude Code writes "[Request interrupted by user]" and waits; the runner's interrupt hold parks an Auto
//                  queue until the user's next message, DELIVERY.md §14), a permission or question dialog is turned down, an open
//                  menu closes, and at rest with an empty box nothing happens. It asks nothing first: the button IS the key, and
//                  what it does is undone by the next message ("go on"). Only the card's Session page shows it (⚙ Session, the
//                  row above ◀ Back), whenever the session's claude reads keys — the user's rule of 2026-10-28, "The ESC button
//                  should be only inside Sessions menu": it no longer sits beside ⚙ Session on Main while a turn runs.
//   ⏎ Enter        ONE Enter key ("\r") written into the session's terminal, exactly as the user would press it at the PC - the RAW
//                  key, with ⎋ Esc's rules: a prompt sitting in the input box is submitted (while a turn runs, Claude Code takes it
//                  in at its next step), an open menu or dialog - a permission prompt, a plan, a question, a picker - gets its
//                  HIGHLIGHTED option picked, and an empty box gets whatever Claude Code's own Enter does there. It asks nothing
//                  first. Beside ⎋ Esc on the Session page, on a row of their own (🌙 Deactivate moved to the row under them).
//                  ⚠ Not /enter (MessagingEnter.h, §21.47), which reads the box first and presses ONLY on a prompt in it: the two
//                  are separate window actions with separate rules. The window reads the box right before the key goes, but only
//                  so the toast can say what the key met (the user cannot see the PC's screen when tapping) - never to decide.
//                  One refusal of its own: while the tab waits at the conversation hold's gate (OBSERVER.md §22) an Enter there
//                  would start a second claude on the conversation, so the service refuses and points at ▶ Start anyway.
//   🌙 Deactivate   the tab menu's "Deactivate ▸ Deactivate Tab": claude stops (its ConPTY closes with a graceful CTRL_CLOSE), the
//                  tab keeps its place, title, color, tags, queue and runner mode, and the conversation resumes when the tab is
//                  entered or activated, or when a message arrives in its topic. At rest it goes at once; while a turn is in
//                  flight the service first asks in the topic (/deactivate's own question): the cut-off turn would read Error on
//                  its resume (HOOKS.md "Cut-off turns").
//
// All three are carried out by the window that HOSTS the session's tab, on its UI thread (the session-action sink, Engine.h
// RequestSessionActionInWindows; TerminalPage::_RemoteSessionAction). That thread is the one every keystroke of the tab goes
// through, the one that owns the draft swap's box lock (_draftSwapsInFlight), and the only one that may swap the pane's control
// for a park. The window judges the request AGAIN there, with what it sees at that moment (DecideRemoteEsc / DecideRemoteEnterKey
// / DecideRemotePark), and answers with a word; the service turns the word into the tapped button's toast (a card button) or
// into a line in the topic (a typed /interrupt or /deactivate, which share these paths so the button and the command can never
// differ). ⏎ Enter has no typed twin: /enter is the guarded press, and the raw key is the card's alone.
//
// This header is the pure half (no window, no Telegram call, no service): the three action words, who may get which button, the
// window's decisions, the answer's words and the texts that report them. The m5 suite pins every rule (tests_messaging_card.cpp,
// sections 1c and 1e).

#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "SessionModels.h" // SessionInfo, SessionState, AgentKind; InputBoxState (PendingInput.h: what ⏎ Enter's toast says it met)
#include "TelegramFormat.h" // TgFirstLine, detail::TgPrefixUnits: the prompt or option a ⏎ Enter toast quotes

namespace Agentmaster::Msg
{
    // ===== the window actions (ServiceHooks::sessionAction) ==========================================================

    /// <summary>
    /// The session action that writes ONE Esc into the session's terminal (no argument; the answer is a RemoteEscResultWord). Only
    /// the window that hosts the session's tab acts; every other window ignores it. Distinct from every other action word (the
    /// bot's "start" / "screen" / "menu-answer" …, the session menu's "session-menu-*"), so nothing else can send it by accident.
    /// </summary>
    inline constexpr std::wstring_view kPressEscAction = L"press-esc";

    /// <summary>
    /// The session action that parks the session's tab as the tab menu's "Deactivate ▸ Deactivate Tab" does (the argument: "" =
    /// only while no turn is in flight, kDeactivateCutOffTurnArg = a turn in flight may be cut off; the answer is a
    /// RemoteParkResultWord).
    /// </summary>
    /// <remarks>
    /// ⚠ Any argument other than kDeactivateCutOffTurnArg, a typo included, reads as "at rest only" (DecideRemotePark's
    /// cutOffTurn false): a malformed request must never be read as the user's consent to cut a running turn off.
    /// </remarks>
    inline constexpr std::wstring_view kDeactivateAction = L"deactivate";

    /// <summary>
    /// The one argument of kDeactivateAction that lets the park cut a turn in flight off. The service sends it only after the user
    /// answered "Park now" to /deactivate's question (the token confirm-deactivate); the card's 🌙 Deactivate never sends it.
    /// </summary>
    inline constexpr std::wstring_view kDeactivateCutOffTurnArg = L"cut-off-turn";

    /// <summary>
    /// One Esc per session per this many ms (monotonic). A second Esc within it is refused before anything is written, because
    /// two Esc presses close together on an EMPTY input box open Claude Code's Rewind menu (the e2e suite keeps its two Esc
    /// presses 2 s apart for that reason, test_prompt_queue_runner.py) - and a phone's double tap, or a tap right after a
    /// confirmed /interrupt, is exactly that. 3 s is longer than a double tap and than the window's answer, short enough that a
    /// deliberate second Esc still goes.
    /// </summary>
    inline constexpr int64_t kRemoteEscGapMs = 3 * 1000;

    /// <summary>Whether a session's Esc request at `nowMs` is too soon after the one at `lastPressMs` (kRemoteEscGapMs).</summary>
    /// <param name="lastPressMs">When the session's previous Esc was asked for (monotonic ms); 0 = never.</param>
    /// <param name="nowMs">Now, on the same clock.</param>
    /// <returns>True when the request must be refused (it would land inside the previous one's window).</returns>
    inline bool RemoteEscTooSoon(int64_t lastPressMs, int64_t nowMs) noexcept
    {
        // A clock that went backwards (nowMs < lastPressMs) reads as "too soon" too: the monotonic clock never does, and a
        // refusal costs one retry, where a second Esc can open the Rewind menu.
        return lastPressMs > 0 && nowMs - lastPressMs < kRemoteEscGapMs;
    }

    // ===== who gets which button =======================================================================================

    /// <summary>
    /// Whether a session state is a turn in flight: Running, or Needs approval (a permission or question dialog the turn waits on).
    /// Both are cut off by a park or a restart and stopped by an Esc; every other state is at rest.
    /// </summary>
    /// <param name="state">The state.</param>
    /// <returns>True for Running and NeedsApproval.</returns>
    inline bool TurnInFlightState(SessionState state) noexcept
    {
        return state == SessionState::Running || state == SessionState::NeedsApproval;
    }

    /// <summary>
    /// Whether a session has a turn in flight in an open tab: what makes 🌙 Deactivate and /deactivate ask before they park (the
    /// turn would be cut off), and what /interrupt's question reads. (It no longer places ⎋ Esc on the card's Main page: the user's
    /// rule of 2026-10-28 keeps Esc on the Session page only.)
    /// </summary>
    /// <param name="s">The session (a lean record is enough).</param>
    /// <returns>True for a live session in Running or NeedsApproval.</returns>
    inline bool SessionTurnInFlight(const SessionInfo& s) noexcept
    {
        return s.live && TurnInFlightState(s.state);
    }

    /// <summary>
    /// Whether an Esc written into the session's terminal reaches a claude that reads it: an open Claude Code session whose claude
    /// runs. False for a parked tab (its connection never started: nothing reads the key), a claude that exited (Done), a closed
    /// session, and a Codex session (Agentmaster binds no stdin injector to Codex: lifecycle and state only).
    /// </summary>
    /// <remarks>
    /// An ADOPTED session (`external`: a claude the user typed into a shell tab) counts as running although its `started` flag is
    /// false - that flag is meaningless for it (SessionInfo::started) - because the injector bound at the adoption writes into
    /// that very tab, so the Esc reaches its claude the way a key pressed in the tab would.
    /// §21.61: ⏎ Enter is offered by this same rule (BuildCardButtonRows puts it beside ⎋ Esc whenever Esc shows), because both are
    /// raw keys that need a claude reading them; DecideRemoteEnterKey repeats DecideRemoteEsc's checks, and the m5 suite pins that
    /// the two agree on every kind of session.
    /// </remarks>
    /// <param name="s">The session (a lean record is enough).</param>
    /// <returns>True when ⎋ Esc (and ⏎ Enter beside it) may be offered for it.</returns>
    inline bool SessionTakesEsc(const SessionInfo& s) noexcept
    {
        return s.live && s.kind == AgentKind::Claude && (s.started || s.external) && s.state != SessionState::Done;
    }

    /// <summary>
    /// Whether 🌙 Deactivate has a tab to park: an open session whose agent process was started in a tab Agentmaster launched
    /// (Claude or Codex - the park handles both). False for a parked tab (it is in that state already), an adopted session (its
    /// ConPTY is the user's own shell, which a park would end - TerminalPage::_ResolveDeactivateTarget refuses it) and a closed one.
    /// </summary>
    /// <param name="s">The session (a lean record is enough).</param>
    /// <returns>True when 🌙 Deactivate may be offered for it.</returns>
    inline bool SessionIsDeactivatable(const SessionInfo& s) noexcept
    {
        return s.live && s.started && !s.external;
    }

    // ===== §21.62: the automatic restart's 🔁 Restart now and ✋ Stop (the user's pick of 2026-11-25, "Telegram card") ==========

    /// <summary>
    /// Whether the session's hosting window has an automatic restart PLANNED for it (HOOKS.md "Connection lost mid-response — the
    /// automatic restart", the 2026-11-25 KEEP HEALING design): an open session in Error whose window published a due time or a
    /// hold (SessionInfo::autoRestartDueUnixMs / autoRestartHold). The card then shows the plan's line and 🔁 Restart now · ✋ Stop.
    /// </summary>
    /// <param name="s">The session (a lean record is enough).</param>
    /// <returns>True while an automatic restart waits for its time or a hold.</returns>
    inline bool SessionHasAutoRestartPlan(const SessionInfo& s) noexcept
    {
        return s.live && s.state == SessionState::Error && (s.autoRestartDueUnixMs > 0 || !s.autoRestartHold.empty());
    }

    /// <summary>
    /// The session action that runs the session's planned automatic restart NOW, skipping the rest of its wait (no argument; the
    /// answer is an AutoRestartControlResultWord). The hosting window acts (TerminalPage::_AutoRestartNow): the gate's other
    /// checks and the transcript gate still apply, a hold still holds. Distinct from every other action word.
    /// </summary>
    inline constexpr std::wstring_view kAutoRestartNowAction = L"auto-restart-now";

    /// <summary>
    /// The session action that STOPS the session's automatic restart for its current error (no argument; the answer is an
    /// AutoRestartControlResultWord): the window declines the Error episode ("you stopped the automatic restart of this error"),
    /// forgets the series and shows no toast; the session waits for the user (TerminalPage::_AutoRestartStop).
    /// </summary>
    inline constexpr std::wstring_view kAutoRestartStopAction = L"auto-restart-stop";

    /// <summary>The hosting window's answer to kAutoRestartNowAction / kAutoRestartStopAction.</summary>
    enum class AutoRestartControlResult
    {
        Restarting, // Restart now: the restart is under way (the transcript gate reads the tail, then the session restarts)
        Held, // Restart now: a hold keeps it (the user typing at the PC, a delivery owning the box, the judge of its background work) - nothing ran
        Stopped, // Stop: this error is the user's now; no automatic restart, no toast
        NothingPlanned, // no automatic restart is planned for the session in this window now (it ran, healed, or was never planned)
        Failed, // the answer was not understood (an older window, an exception) - nothing is claimed
        // Continue now (2026-12-21, HOOKS.md "Background work at the error — continue in place"): the try under way CONTINUES the
        // session in place - its claude still runs background work a restart would interrupt, so it gets "Continue" through the
        // session link; nothing is restarted. Added LAST: every older word keeps its value.
        Continuing,
    };

    /// <summary>The word of an automatic-restart control result, as the window replies it and the log prints it.</summary>
    /// <param name="r">The result.</param>
    /// <returns>restarting / held / stopped / nothing-planned / continuing / failed (an unknown value reads as failed).</returns>
    inline std::wstring_view AutoRestartControlResultWord(AutoRestartControlResult r) noexcept
    {
        switch (r)
        {
        case AutoRestartControlResult::Continuing:
            return L"continuing";
        case AutoRestartControlResult::Restarting:
            return L"restarting";
        case AutoRestartControlResult::Held:
            return L"held";
        case AutoRestartControlResult::Stopped:
            return L"stopped";
        case AutoRestartControlResult::NothingPlanned:
            return L"nothing-planned";
        case AutoRestartControlResult::Failed:
        default:
            return L"failed";
        }
    }

    /// <summary>
    /// Reads a window's answer (AutoRestartControlResultWord's words). Anything else - an empty reply, a window of an older build
    /// that does not know the action - reads as Failed, never as a success the window did not confirm.
    /// </summary>
    /// <param name="word">The reply.</param>
    /// <returns>The result.</returns>
    inline AutoRestartControlResult ParseAutoRestartControlResult(std::wstring_view word) noexcept
    {
        for (const AutoRestartControlResult r : { AutoRestartControlResult::Restarting, AutoRestartControlResult::Held, AutoRestartControlResult::Stopped, AutoRestartControlResult::NothingPlanned,
                                                  AutoRestartControlResult::Continuing })
        {
            if (word == AutoRestartControlResultWord(r))
            {
                return r;
            }
        }
        return AutoRestartControlResult::Failed;
    }

    /// <summary>The toast a tapped 🔁 Restart now / ✋ Stop shows for the window's answer (Telegram caps a toast at 200 characters).</summary>
    /// <param name="r">The window's answer (ParseAutoRestartControlResult).</param>
    /// <returns>The toast text.</returns>
    inline std::wstring_view AutoRestartControlToast(AutoRestartControlResult r) noexcept
    {
        switch (r)
        {
        case AutoRestartControlResult::Restarting:
            return L"\U0001F501 Restarting it now, uninterrupted - the card shows how it goes.";
        case AutoRestartControlResult::Continuing:
            return L"\U0001F501 Continuing it now, in place - its background work keeps running.";
        case AutoRestartControlResult::Held:
            return L"\x23F8 Not yet: something at the PC holds the restart (the card says what). It runs once that passes.";
        case AutoRestartControlResult::Stopped:
            return L"\x270B Stopped: the automatic restart leaves this error to you.";
        case AutoRestartControlResult::NothingPlanned:
            return L"Nothing to do: no automatic restart is planned for it now.";
        case AutoRestartControlResult::Failed:
        default:
            return L"\x26A0 The PC did not answer - try again in a moment.";
        }
    }

    // ===== ⎋ Esc: the window's decision and its answer =================================================================

    /// <summary>The hosting window's answer to kPressEscAction (and the service's own early verdict on a tap it can refuse alone).</summary>
    enum class RemoteEscResult
    {
        Pressed, // one Esc was written into the session's terminal (as DecideRemoteEsc's verdict: it may be written now)
        NotRunning, // nothing reads the key: the tab is parked, its claude exited, or the session is closed - nothing was written
        NotClaude, // a Codex session: Agentmaster types nothing into Codex - nothing was written
        Busy, // a delivery or a draft operation owns the input box right now - nothing was written (ask again in a moment)
        Failed, // the write itself failed (no injector bound: the tab is closing or parking) or the answer was not understood
    };

    /// <summary>The word of an Esc result, as the window replies it and the log prints it.</summary>
    /// <param name="r">The result.</param>
    /// <returns>pressed / not-running / not-claude / busy / failed (an unknown value reads as failed).</returns>
    inline std::wstring_view RemoteEscResultWord(RemoteEscResult r) noexcept
    {
        switch (r)
        {
        case RemoteEscResult::Pressed:
            return L"pressed";
        case RemoteEscResult::NotRunning:
            return L"not-running";
        case RemoteEscResult::NotClaude:
            return L"not-claude";
        case RemoteEscResult::Busy:
            return L"busy";
        case RemoteEscResult::Failed:
        default:
            return L"failed";
        }
    }

    /// <summary>
    /// Reads a window's answer to kPressEscAction (RemoteEscResultWord's words). Anything else - an empty reply, a window of an
    /// older build that does not know the action and answers "" - reads as Failed, never as Pressed: the toast must not claim a
    /// key went that nobody confirmed.
    /// </summary>
    /// <param name="word">The reply.</param>
    /// <returns>The result.</returns>
    inline RemoteEscResult ParseRemoteEscResult(std::wstring_view word) noexcept
    {
        for (const RemoteEscResult r : { RemoteEscResult::Pressed, RemoteEscResult::NotRunning, RemoteEscResult::NotClaude, RemoteEscResult::Busy })
        {
            if (word == RemoteEscResultWord(r))
            {
                return r;
            }
        }
        return RemoteEscResult::Failed;
    }

    /// <summary>
    /// The hosting window's decision before it writes the Esc (TerminalPage::_RemoteSessionAction, kPressEscAction), made on its
    /// UI thread at the moment of the write - and the service's early verdict on a tap (with `boxHeld` false: only the window can
    /// see the box). Pressed means "write it now"; anything else says why not, and nothing is written.
    /// </summary>
    /// <remarks>
    /// The box test is the one the /add-dir menu press uses (DecideMenuAnswer): while a delivery types a prompt into the box (the
    /// delivery gate) or a draft swap / mail move owns it (_draftSwapsInFlight), an Esc would land between its keystrokes. Right
    /// after a delivery's Enter it would also put the prompt back into the box (an Esc before any output writes no row, HOOKS.md
    /// "Interrupted turns"), and the Enter-retry watch would then press Enter again - sending the very prompt the user stopped.
    /// So the Esc waits until the delivery is done; the turn it started can then be stopped like any other.
    /// </remarks>
    /// <param name="s">The session as the registry has it now (a lean record is enough).</param>
    /// <param name="boxHeld">True while the session's delivery gate is held or a draft swap owns its input box.</param>
    /// <returns>Pressed when one Esc may be written now; else why not.</returns>
    inline RemoteEscResult DecideRemoteEsc(const SessionInfo& s, bool boxHeld) noexcept
    {
        // "Nothing reads the key" first: a parked Codex tab is better told it is parked than that it is Codex.
        if (!s.live || (!s.started && !s.external) || s.state == SessionState::Done)
        {
            return RemoteEscResult::NotRunning;
        }
        if (s.kind != AgentKind::Claude)
        {
            return RemoteEscResult::NotClaude;
        }
        return boxHeld ? RemoteEscResult::Busy : RemoteEscResult::Pressed;
    }

    /// <summary>
    /// What the user is told about an Esc: the tapped button's toast (a card's ⎋ Esc) or the line in the topic (a confirmed
    /// /interrupt). One plain sentence, within Telegram's 200-character toast (MessagingTaps.h kTapToastMaxChars, 190), no HTML
    /// (a caller that posts it as a line escapes it).
    /// </summary>
    /// <param name="r">The result.</param>
    /// <param name="stateAtTap">The session's state when the user asked (what a pressed Esc did depends on it: a turn stops, a
    /// dialog is turned down, or nothing ran).</param>
    /// <returns>The text.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring RemoteEscOutcomeText(RemoteEscResult r, SessionState stateAtTap)
    {
        switch (r)
        {
        case RemoteEscResult::Pressed:
            if (stateAtTap == SessionState::Running)
            {
                return L"\x238B Esc pressed \x2014 the turn stops and the session waits for you. A message here goes on from where it stopped.";
            }
            if (stateAtTap == SessionState::NeedsApproval)
            {
                return L"\x238B Esc pressed \x2014 as at the PC, the permission or question it waited on is turned down, and the turn stops.";
            }
            return L"\x238B Esc pressed. No turn was running, so it only closes a menu or dialog, if the screen shows one.";
        case RemoteEscResult::NotRunning:
            return L"Its claude is not running (a parked tab, or claude exited), so there is nothing to press Esc into.";
        case RemoteEscResult::NotClaude:
            return L"Esc goes to Claude Code sessions only \x2014 Agentmaster types nothing into a Codex session.";
        case RemoteEscResult::Busy:
            return L"A prompt is being typed into its input box right now \x2014 tap \x238B Esc again in a few seconds.";
        case RemoteEscResult::Failed:
        default:
            return L"The Esc could not be written (no input is bound to the session) \x2014 hooks.log says why.";
        }
    }

    /// <summary>
    /// The toast (or line) of an Esc refused because the session's previous one went less than kRemoteEscGapMs ago (RemoteEscTooSoon).
    /// It names the reason, so a user whose first tap seemed to do nothing knows a second one in a moment will go.
    /// </summary>
    inline constexpr std::wstring_view kRemoteEscRepeatedText =
        L"\x238B Esc went a moment ago \x2014 one per 3 s, since two quick ones open Claude Code's Rewind menu. Tap again in a moment if the turn still runs.";

    /// <summary>
    /// The toast (or line) when NO window answered an Esc request: no window hosts the session's tab (it closed, or a claude outside
    /// Agentmaster's tabs), or the hosting window's UI thread did not get to it. Worded so it is true either way - the key may or
    /// may not have gone.
    /// </summary>
    inline constexpr std::wstring_view kRemoteEscUnansweredText =
        L"\x238B No window answered for its tab (it is closing, or the PC is busy) \x2014 the Esc may not have been pressed.";

    // ===== ⏎ Enter: the card's RAW Enter key (§21.61; the user's picks of 2026-11-25) =================================

    /// <summary>
    /// The session action that writes ONE Enter ("\r", the key Claude Code submits on) into the session's terminal - the RAW key, as
    /// the user would press it at the PC: the card's ⏎ Enter, beside ⎋ Esc on the Session page. No argument; the answer is in
    /// BuildRemoteEnterKeyReply's format. Only the window that hosts the session's tab acts; every other window ignores it.
    /// </summary>
    /// <remarks>
    /// ⚠ NOT /enter's kPressEnterAction ("press-enter", MessagingEnter.h). That one reads the box first and presses ONLY on a prompt
    /// in it - never into a menu, a dialog or an empty box. This one presses whatever the screen shows, so on an open permission
    /// prompt, plan or question it PICKS the highlighted option, exactly as the key does at the PC (the user's pick of 2026-11-25:
    /// "The raw key, exactly like Esc" - over a guarded button, a guarded one shown only with a prompt, and one that confirmed a
    /// dialog's option on a second tap). The two words stay distinct so neither path can ever run the other's rules, and a window
    /// that did not know this word answers "", which reads as Failed, never as a press.
    /// </remarks>
    inline constexpr std::wstring_view kPressEnterKeyAction = L"press-enter-key";

    /// <summary>
    /// One ⏎ Enter per session per this many ms (monotonic), as ⎋ Esc's kRemoteEscGapMs: a second tap within it is refused before
    /// anything is written. A phone's double tap must stay ONE key - the first Enter submits the prompt or picks a dialog's option,
    /// and a second one right behind it would press into whatever that opened (the next step of a multi-step dialog would take its
    /// highlighted option too). 3 s is longer than a double tap and than the window's answer, short enough that a deliberate second
    /// Enter still goes. Kept apart from Esc's stamp: an Esc then an Enter are two different keys the user chose, not a double tap.
    /// </summary>
    inline constexpr int64_t kRemoteEnterKeyGapMs = 3 * 1000;

    /// <summary>Whether a session's ⏎ Enter request at `nowMs` is too soon after the one at `lastPressMs` (kRemoteEnterKeyGapMs).</summary>
    /// <param name="lastPressMs">When the session's previous ⏎ Enter was asked for (monotonic ms); 0 = never.</param>
    /// <param name="nowMs">Now, on the same clock.</param>
    /// <returns>True when the request must be refused (it would land inside the previous one's window).</returns>
    inline bool RemoteEnterKeyTooSoon(int64_t lastPressMs, int64_t nowMs) noexcept
    {
        // A clock that went backwards (nowMs < lastPressMs) reads as "too soon" too, RemoteEscTooSoon's safe side: the monotonic
        // clock never does, and a refusal costs one retry, where a second Enter would press into whatever the first one opened.
        return lastPressMs > 0 && nowMs - lastPressMs < kRemoteEnterKeyGapMs;
    }

    /// <summary>
    /// How many UTF-16 units of the prompt or the option a ⏎ Enter toast quotes (its first line, RemoteEnterKeyQuote): enough to
    /// recognize a prompt or an option by, and short enough that the longest toast with a quote stays within Telegram's toast
    /// (kTapToastMaxChars, 190; the m5 suite checks the longest).
    /// </summary>
    inline constexpr size_t kRemoteEnterKeyQuoteChars = 60;

    /// <summary>The hosting window's answer to kPressEnterKeyAction, and the service's own early verdicts on a tap it can refuse alone.</summary>
    enum class RemoteEnterKeyResult
    {
        Pressed, // one Enter was written into the session's terminal (as DecideRemoteEnterKey's verdict: it may be written now)
        NotRunning, // nothing reads the key: the tab is parked, its claude exited, or the session is closed - nothing was written
        NotClaude, // a Codex session: Agentmaster types nothing into Codex - nothing was written
        Busy, // a delivery or a draft operation owns the input box right now - nothing was written (ask again in a moment)
        Held, // the SERVICE's verdict alone (no window answers it): the tab's resume waits at the conversation hold's gate (OBSERVER.md
              // §22), where an Enter means "start a second claude on the conversation anyway" - nothing was written
        Failed, // the write itself failed (no injector bound: the tab is closing or parking) or the answer was not understood
    };

    /// <summary>
    /// What the session's screen showed right BEFORE a pressed ⏎ Enter (the window's read of the input box, ReadInputBoxProbe) - ONLY
    /// what the toast tells the user the key met. It never decides whether the key goes: that is DecideRemoteEnterKey's, which reads
    /// no screen (the raw key presses whatever is there). The user cannot see the PC's screen when tapping, and a card can be
    /// seconds old, so the toast says what the key met: a prompt it submitted, a menu whose highlighted option it picked, an empty box.
    /// </summary>
    enum class RemoteEnterKeyScreen
    {
        Unknown, // the screen could not be read (a terminal not up yet, a window mid-teardown): what the key met is not known
        Prompt, // a prompt (an unsent draft) sat in the input box: the Enter submits it, as at the PC
        Empty, // the input box held no typed text (a dim suggestion reads as empty, PENDING_INPUT.md §2d)
        Menu, // a menu or dialog was drawn in the box's place (a permission prompt, a plan, a question, a picker): Enter picks its highlighted option
        NoBox, // no input box on the screen (a modal over it, claude still drawing, a box taller than the read window)
    };

    /// <summary>The word of a ⏎ Enter result, as the window replies it and the logs print it.</summary>
    /// <param name="r">The result.</param>
    /// <returns>pressed / not-running / not-claude / busy / held / failed (an unknown value reads as failed).</returns>
    inline std::wstring_view RemoteEnterKeyResultWord(RemoteEnterKeyResult r) noexcept
    {
        switch (r)
        {
        case RemoteEnterKeyResult::Pressed:
            return L"pressed";
        case RemoteEnterKeyResult::NotRunning:
            return L"not-running";
        case RemoteEnterKeyResult::NotClaude:
            return L"not-claude";
        case RemoteEnterKeyResult::Busy:
            return L"busy";
        case RemoteEnterKeyResult::Held:
            return L"held";
        case RemoteEnterKeyResult::Failed:
        default:
            return L"failed";
        }
    }

    /// <summary>The word of what a pressed ⏎ Enter met, as the window replies it (the second line of a "pressed" reply) and the logs print it.</summary>
    /// <param name="s">What the screen showed.</param>
    /// <returns>prompt / empty / menu / no-box / unknown (an unknown value reads as unknown).</returns>
    inline std::wstring_view RemoteEnterKeyScreenWord(RemoteEnterKeyScreen s) noexcept
    {
        switch (s)
        {
        case RemoteEnterKeyScreen::Prompt:
            return L"prompt";
        case RemoteEnterKeyScreen::Empty:
            return L"empty";
        case RemoteEnterKeyScreen::Menu:
            return L"menu";
        case RemoteEnterKeyScreen::NoBox:
            return L"no-box";
        case RemoteEnterKeyScreen::Unknown:
        default:
            return L"unknown";
        }
    }

    /// <summary>
    /// What a box read says the ⏎ Enter meets (the window calls it on the read it makes right before the key goes). A Draft of blanks
    /// alone is Empty - DecideRemoteEnter's rule for /enter, so the two features never call the same box two different things.
    /// </summary>
    /// <param name="box">The tri-state read (TermControl::ReadInputBoxProbe).</param>
    /// <param name="boxText">The prompt that read found (a Draft's text; ignored otherwise).</param>
    /// <returns>What the toast will say the key met.</returns>
    inline RemoteEnterKeyScreen RemoteEnterKeyScreenOf(InputBoxState box, std::wstring_view boxText) noexcept
    {
        switch (box)
        {
        case InputBoxState::Draft:
            return boxText.find_first_not_of(L" \t\r\n") != std::wstring_view::npos ? RemoteEnterKeyScreen::Prompt : RemoteEnterKeyScreen::Empty;
        case InputBoxState::Empty:
            return RemoteEnterKeyScreen::Empty;
        case InputBoxState::MenuOpen:
            return RemoteEnterKeyScreen::Menu;
        case InputBoxState::NoBox:
            return RemoteEnterKeyScreen::NoBox;
        case InputBoxState::Unknown:
        default:
            return RemoteEnterKeyScreen::Unknown;
        }
    }

    /// <summary>
    /// One ⏎ Enter answer: the result, what the key met (Pressed only), and the text it met - the prompt in the box (Prompt) or the
    /// option a menu highlights (Menu; "" when none could be read). "" and Unknown for every result but Pressed.
    /// </summary>
    struct RemoteEnterKeyAnswer
    {
        RemoteEnterKeyResult result{ RemoteEnterKeyResult::Failed }; // Failed until a decision says otherwise: nothing claims a press unasked
        RemoteEnterKeyScreen screen{ RemoteEnterKeyScreen::Unknown }; // what the key met (Pressed only); Unknown claims nothing about the screen
        std::wstring detail; // the prompt (Prompt) or the highlighted option (Menu); never sent anywhere but a plain-text toast, cut by RemoteEnterKeyQuote
    };

    /// <summary>
    /// The window's reply for kPressEnterKeyAction: the result's word; for Pressed, one LF and the screen's word; and for a Prompt or
    /// a Menu with a detail, one more LF and the detail exactly as it is (it may hold line breaks of its own: a multi-line prompt).
    /// Neither word holds an LF, so the first two LFs always end them. A refusal is its word alone: it pressed nothing, so it says
    /// nothing about a screen.
    /// </summary>
    /// <param name="a">The answer.</param>
    /// <returns>"&lt;word&gt;", "pressed\n&lt;screen&gt;" or "pressed\n&lt;screen&gt;\n&lt;detail&gt;".</returns>
    /// <exception cref="std::bad_alloc">If the reply cannot be allocated.</exception>
    inline std::wstring BuildRemoteEnterKeyReply(const RemoteEnterKeyAnswer& a)
    {
        std::wstring out{ RemoteEnterKeyResultWord(a.result) };
        if (a.result != RemoteEnterKeyResult::Pressed)
        {
            return out;
        }
        out += L'\n';
        out += RemoteEnterKeyScreenWord(a.screen);
        // Only the two screens whose toast quotes something carry a detail: a stray detail beside "empty" would be text the reply
        // carries for nobody (and a prompt's text has no business in a reply that does not quote it).
        if (!a.detail.empty() && (a.screen == RemoteEnterKeyScreen::Prompt || a.screen == RemoteEnterKeyScreen::Menu))
        {
            out += L'\n';
            out += a.detail;
        }
        return out;
    }

    /// <summary>
    /// Reads a window's reply to kPressEnterKeyAction (BuildRemoteEnterKeyReply's format). A first word that is not one a WINDOW
    /// answers - an empty reply, a window that does not know the action, a garbled word, and "held" (the service's verdict, never a
    /// window's) - reads as Failed with nothing else, never as a press: the toast must not claim a key went that nobody confirmed.
    /// A "pressed" whose screen word is missing or unknown stays Pressed with an Unknown screen: the window DID write the key, and
    /// only what it met is not known.
    /// </summary>
    /// <param name="reply">The window's reply.</param>
    /// <returns>The answer.</returns>
    /// <exception cref="std::bad_alloc">If the detail cannot be allocated.</exception>
    inline RemoteEnterKeyAnswer ParseRemoteEnterKeyReply(std::wstring_view reply)
    {
        RemoteEnterKeyAnswer a;
        const size_t nl = reply.find(L'\n');
        const std::wstring_view word = reply.substr(0, nl);
        for (const RemoteEnterKeyResult r : { RemoteEnterKeyResult::Pressed, RemoteEnterKeyResult::NotRunning, RemoteEnterKeyResult::NotClaude, RemoteEnterKeyResult::Busy })
        {
            if (word != RemoteEnterKeyResultWord(r))
            {
                continue;
            }
            a.result = r;
            if (r != RemoteEnterKeyResult::Pressed || nl == std::wstring_view::npos)
            {
                return a; // a refusal carries nothing; a bare "pressed" met a screen nobody read (Unknown)
            }
            const std::wstring_view rest = reply.substr(nl + 1);
            const size_t nl2 = rest.find(L'\n');
            const std::wstring_view screenWord = rest.substr(0, nl2);
            for (const RemoteEnterKeyScreen s : { RemoteEnterKeyScreen::Prompt, RemoteEnterKeyScreen::Empty, RemoteEnterKeyScreen::Menu, RemoteEnterKeyScreen::NoBox,
                                                  RemoteEnterKeyScreen::Unknown })
            {
                if (screenWord == RemoteEnterKeyScreenWord(s))
                {
                    a.screen = s;
                    break;
                }
            }
            // The detail only where the toast quotes one: whatever follows another screen's word is dropped, as the builder never
            // writes it.
            if (nl2 != std::wstring_view::npos && (a.screen == RemoteEnterKeyScreen::Prompt || a.screen == RemoteEnterKeyScreen::Menu))
            {
                a.detail.assign(rest.substr(nl2 + 1));
            }
            return a;
        }
        return a; // Failed, and a detail it might carry is dropped: a failure quotes nothing
    }

    /// <summary>
    /// The hosting window's decision before it writes the ⏎ Enter (TerminalPage::_RemoteSessionAction, kPressEnterKeyAction), made on
    /// its UI thread at the moment of the write - and the service's early verdict on a tap (with `boxHeld` false: only the window can
    /// see the box). Pressed means "write it now"; anything else says why not, and nothing is written. It reads NO screen: the raw
    /// key goes whatever the screen shows (the window's box read only words the toast).
    /// </summary>
    /// <remarks>
    /// The checks are DecideRemoteEsc's, on purpose (the user's pick: "exactly like Esc"); the m5 suite pins that the two agree on
    /// every kind of session, so a change to one without the other fails there. Two of them matter more for Enter than for Esc:
    /// - an exited claude (Done) reads NotRunning: its tab may hold the shell that hosted claude, where an Enter would RUN whatever
    ///   the shell's line holds;
    /// - a held box reads Busy: while a delivery types a prompt into the box (the delivery gate) or a draft swap / mail move owns it
    ///   (_draftSwapsInFlight), an Enter would submit a half-typed prompt, or the prompt before the delivery's own Enter - which the
    ///   delivery's read-back and its Enter-retry watch would then take for their own work.
    /// The conversation hold's gate is NOT judged here: the window cannot see it from the record. The service reads the gate's HELD
    /// file right before it asks the window (MessagingService::_conversationHoldWaiting) and answers Held itself.
    /// </remarks>
    /// <param name="s">The session as the registry has it now (a lean record is enough).</param>
    /// <param name="boxHeld">True while the session's delivery gate is held or a draft swap owns its input box.</param>
    /// <returns>Pressed when one Enter may be written now; else why not.</returns>
    inline RemoteEnterKeyResult DecideRemoteEnterKey(const SessionInfo& s, bool boxHeld) noexcept
    {
        // "Nothing reads the key" first: a parked Codex tab is better told it is parked than that it is Codex.
        if (!s.live || (!s.started && !s.external) || s.state == SessionState::Done)
        {
            return RemoteEnterKeyResult::NotRunning;
        }
        if (s.kind != AgentKind::Claude)
        {
            return RemoteEnterKeyResult::NotClaude; // no stdin injector is bound to Codex: lifecycle and state only
        }
        return boxHeld ? RemoteEnterKeyResult::Busy : RemoteEnterKeyResult::Pressed;
    }

    /// <summary>
    /// The prompt or the option a ⏎ Enter toast quotes: «its first non-blank line», trimmed, cut to kRemoteEnterKeyQuoteChars units
    /// with an ellipsis and never between the two halves of a surrogate pair (a lone half makes the toast invalid UTF-16, which
    /// Telegram refuses). Plain text: a toast shows no markup, so nothing is escaped.
    /// </summary>
    /// <param name="text">The prompt or the option (any line breaks).</param>
    /// <returns>The quote with its guillemets; "" for a blank text (the caller then names the thing instead of quoting it).</returns>
    /// <exception cref="std::bad_alloc">If the quote cannot be allocated.</exception>
    inline std::wstring RemoteEnterKeyQuote(std::wstring_view text)
    {
        const std::wstring line = TgFirstLine(text, 0); // 0 = uncut: the cut below is the surrogate-safe one
        if (line.empty())
        {
            return {};
        }
        std::wstring out{ L"\x00AB" };
        if (line.size() > kRemoteEnterKeyQuoteChars)
        {
            // One unit short of the cap (two when the cut would split a pair), so the ellipsis keeps the quote within it.
            out += detail::TgPrefixUnits(line, kRemoteEnterKeyQuoteChars - 1);
            out += L'\x2026';
        }
        else
        {
            out += line;
        }
        out += L'\x00BB';
        return out;
    }

    /// <summary>
    /// What the user is told about a ⏎ Enter: the tapped button's toast. A pressed key says what it MET (the window's read right
    /// before it) - the user cannot see the PC's screen when tapping, and a card can be seconds old, so the toast is how a tap that
    /// picked a dialog's option is noticed at all. One plain sentence within Telegram's toast (MessagingTaps.h kTapToastMaxChars,
    /// 190), no HTML (a toast shows none).
    /// </summary>
    /// <remarks>
    /// The wording claims only what is known. A pressed key never claims what Claude Code did with it beyond what the key does at the
    /// PC: a prompt's Enter submits it (or, in a running turn, Claude Code takes it in at its next step), a menu's Enter picks the
    /// highlighted option. An empty box says only that no typed prompt was in it (what Claude Code's own Enter does to a dim
    /// suggestion is not this toast's claim). A refusal claims no press.
    /// </remarks>
    /// <param name="a">The answer (ParseRemoteEnterKeyReply of the window's reply, or the service's own verdict).</param>
    /// <param name="stateAtTap">The session's state when the user tapped: a prompt submitted into a RUNNING turn is taken in at the
    /// turn's next step, and the toast says so.</param>
    /// <returns>The text.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring RemoteEnterKeyOutcomeText(const RemoteEnterKeyAnswer& a, SessionState stateAtTap)
    {
        switch (a.result)
        {
        case RemoteEnterKeyResult::Pressed:
        {
            const std::wstring quoted = RemoteEnterKeyQuote(a.detail);
            switch (a.screen)
            {
            case RemoteEnterKeyScreen::Prompt:
                return L"\x23CE Enter pressed on the prompt in its box" + (quoted.empty() ? std::wstring{} : L": " + quoted) +
                       (stateAtTap == SessionState::Running ? std::wstring{ L" \x2014 a turn was running, so Claude Code takes it in at its next step." } : std::wstring{ L"." });
            case RemoteEnterKeyScreen::Menu:
                return L"\x23CE Enter pressed into the menu or dialog on its screen: as at the PC, it picks " +
                       (quoted.empty() ? std::wstring{ L"the option it highlights." } : L"the highlighted option " + quoted + L".");
            case RemoteEnterKeyScreen::Empty:
                return L"\x23CE Enter pressed. Its input box held no typed prompt.";
            case RemoteEnterKeyScreen::NoBox:
                return L"\x23CE Enter pressed. Its screen showed no input box (a dialog over it, or claude still drawing), so the key went to whatever was there.";
            case RemoteEnterKeyScreen::Unknown:
            default:
                return L"\x23CE Enter pressed. Its screen could not be read first, so what the key met is not known \x2014 \U0001F5BC Screen Image shows the screen now.";
            }
        }
        case RemoteEnterKeyResult::NotRunning:
            return L"Its claude is not running (a parked tab, or claude exited), so there is nothing to press Enter into.";
        case RemoteEnterKeyResult::NotClaude:
            return L"Enter goes to Claude Code sessions only \x2014 Agentmaster types nothing into a Codex session.";
        case RemoteEnterKeyResult::Busy:
            return L"A prompt is being typed into its input box right now \x2014 tap \x23CE Enter again in a few seconds.";
        case RemoteEnterKeyResult::Held:
            return L"Its tab waits while another claude runs this conversation, and Enter there would start a second claude anyway: \x25B6 Start anyway on the hold notice does that.";
        case RemoteEnterKeyResult::Failed:
        default:
            return L"The Enter could not be written (no input is bound to the session) \x2014 hooks.log says why.";
        }
    }

    /// <summary>
    /// Whether the tapped ⏎ Enter's button stays busy until the card changes (§21.28, MessagingService::_awaitCardChange): only when
    /// the key met something whose outcome the card shows - a prompt (the turn starts, or the card's "unsent at the PC" line goes)
    /// or the dialog of a session that Needs approval (answering it moves the session out of that state). An Enter on an empty box,
    /// a picker at rest or a screen nobody read changes nothing the card shows, and its button would only spin until the hold's
    /// limit (MessagingTaps.h kTapAnswerHoldMaxMs, 9 s) before its toast showed.
    /// </summary>
    /// <param name="a">The window's answer.</param>
    /// <param name="stateAtTap">The session's state when the user tapped.</param>
    /// <returns>True when the card is awaited.</returns>
    inline bool RemoteEnterKeyAwaitsCard(const RemoteEnterKeyAnswer& a, SessionState stateAtTap) noexcept
    {
        if (a.result != RemoteEnterKeyResult::Pressed)
        {
            return false;
        }
        return a.screen == RemoteEnterKeyScreen::Prompt || (a.screen == RemoteEnterKeyScreen::Menu && stateAtTap == SessionState::NeedsApproval);
    }

    /// <summary>
    /// The toast of a ⏎ Enter refused because the session's previous one went less than kRemoteEnterKeyGapMs ago
    /// (RemoteEnterKeyTooSoon). It names the reason, so a user whose first tap seemed to do nothing knows a second one in a moment
    /// will go.
    /// </summary>
    inline constexpr std::wstring_view kRemoteEnterKeyRepeatedText =
        L"\x23CE Enter went a moment ago \x2014 one per 3 s, so a double tap never presses twice. Tap again in a moment if you meant a second one.";

    /// <summary>
    /// The toast when NO window answered a ⏎ Enter request: no window hosts the session's tab (it closed, or a claude outside
    /// Agentmaster's tabs), or the hosting window's UI thread did not get to it. Worded so it is true either way - the key may or
    /// may not have gone.
    /// </summary>
    inline constexpr std::wstring_view kRemoteEnterKeyUnansweredText =
        L"\x23CE No window answered for its tab (it is closing, or the PC is busy) \x2014 the Enter may not have been pressed.";

    // ===== 🌙 Deactivate: the window's decision and its answer =========================================================

    /// <summary>The hosting window's answer to kDeactivateAction (and the service's own early verdict on a tap it can refuse alone).</summary>
    enum class RemoteParkResult
    {
        Parked, // the tab is parked: its claude stopped (as DecideRemotePark's verdict: it may be parked now)
        AlreadyParked, // the tab was parked already (restored and never entered, or deactivated before) - nothing changed
        Adopted, // an adopted session: its ConPTY is the user's own shell, which a park would end - nothing changed
        TurnRunning, // a turn is in flight and the request did not allow cutting it off - nothing changed (the service asks first)
        Busy, // a delivery or a draft operation owns the input box right now - nothing changed (ask again in a moment)
        Closed, // the session is not open in a tab any more - nothing changed
        Failed, // the park was refused by its own checks (no claude.exe, a preset that cannot launch, a pane that did not build -
                // hooks.log's [deactivate] line says which) or the answer was not understood
    };

    /// <summary>The word of a park result, as the window replies it and the log prints it.</summary>
    /// <param name="r">The result.</param>
    /// <returns>parked / already-parked / adopted / turn-running / busy / closed / failed (an unknown value reads as failed).</returns>
    inline std::wstring_view RemoteParkResultWord(RemoteParkResult r) noexcept
    {
        switch (r)
        {
        case RemoteParkResult::Parked:
            return L"parked";
        case RemoteParkResult::AlreadyParked:
            return L"already-parked";
        case RemoteParkResult::Adopted:
            return L"adopted";
        case RemoteParkResult::TurnRunning:
            return L"turn-running";
        case RemoteParkResult::Busy:
            return L"busy";
        case RemoteParkResult::Closed:
            return L"closed";
        case RemoteParkResult::Failed:
        default:
            return L"failed";
        }
    }

    /// <summary>
    /// Reads a window's answer to kDeactivateAction (RemoteParkResultWord's words). Anything else - an empty reply, a window of an
    /// older build - reads as Failed, never as Parked: the toast must not claim a park nobody confirmed.
    /// </summary>
    /// <param name="word">The reply.</param>
    /// <returns>The result.</returns>
    inline RemoteParkResult ParseRemoteParkResult(std::wstring_view word) noexcept
    {
        for (const RemoteParkResult r : { RemoteParkResult::Parked, RemoteParkResult::AlreadyParked, RemoteParkResult::Adopted, RemoteParkResult::TurnRunning,
                                          RemoteParkResult::Busy, RemoteParkResult::Closed })
        {
            if (word == RemoteParkResultWord(r))
            {
                return r;
            }
        }
        return RemoteParkResult::Failed;
    }

    /// <summary>
    /// The hosting window's decision before it parks the tab (TerminalPage::_RemoteSessionAction, kDeactivateAction), made on its
    /// UI thread right before the park - and the service's early verdict on a tap (with `boxHeld` false: only the window can see
    /// the box). Parked means "park it now" (the park's own checks still apply and may still refuse: no claude.exe, a preset that
    /// cannot launch); anything else says why not, and nothing is touched.
    /// </summary>
    /// <remarks>
    /// The turn check is made AGAIN here because the service's check and the park are a dispatcher hop apart: a turn that started
    /// in between (the user typed at the PC, the runner sent a queued prompt) must not be cut off by a request that the user made
    /// for a session at rest. It comes before the box check: whether to cut a turn off is the user's decision, and a held box
    /// only says "in a moment". The adopted check comes before the parked one because an adopted session's `started` flag is
    /// always false (meaningless for it), which would otherwise read as "parked already".
    /// </remarks>
    /// <param name="s">The session as the registry has it now (a lean record is enough).</param>
    /// <param name="boxHeld">True while the session's delivery gate is held or a draft swap owns its input box (the park closes
    /// the very control such an operation is verifying, so it refuses).</param>
    /// <param name="cutOffTurn">True when the user confirmed that a turn in flight may be cut off (kDeactivateCutOffTurnArg).</param>
    /// <returns>Parked when the tab may be parked now; else why not.</returns>
    inline RemoteParkResult DecideRemotePark(const SessionInfo& s, bool boxHeld, bool cutOffTurn) noexcept
    {
        if (!s.live)
        {
            return RemoteParkResult::Closed;
        }
        if (s.external)
        {
            return RemoteParkResult::Adopted;
        }
        if (!s.started)
        {
            return RemoteParkResult::AlreadyParked;
        }
        if (TurnInFlightState(s.state) && !cutOffTurn)
        {
            return RemoteParkResult::TurnRunning;
        }
        return boxHeld ? RemoteParkResult::Busy : RemoteParkResult::Parked;
    }

    /// <summary>
    /// What the user is told about a park: the tapped button's toast (the card's 🌙 Deactivate) or the line in the topic (/deactivate,
    /// typed or confirmed). One plain sentence within Telegram's toast limit (190 characters here), no HTML.
    /// </summary>
    /// <remarks>
    /// TurnRunning has a text for completeness (a caller that cannot ask), but the service answers it with /deactivate's
    /// question instead: the user decides whether the turn may be cut off.
    /// </remarks>
    /// <param name="r">The result.</param>
    /// <returns>The text.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring RemoteParkOutcomeText(RemoteParkResult r)
    {
        switch (r)
        {
        case RemoteParkResult::Parked:
            return L"\U0001F319 Deactivated \x2014 its claude is stopped and the tab keeps its place. A message here or \x25B6 Reactivate resumes it.";
        case RemoteParkResult::AlreadyParked:
            return L"\U0001F319 It is parked already \x2014 a message here or \x25B6 Reactivate resumes it.";
        case RemoteParkResult::Adopted:
            return L"This tab runs a claude you started by hand in a shell; Deactivate never parks it (that would end your shell).";
        case RemoteParkResult::TurnRunning:
            return L"A turn is running \x2014 deactivating would cut it off; confirm below.";
        case RemoteParkResult::Busy:
            return L"A prompt is being typed into its input box right now \x2014 tap \U0001F319 Deactivate again in a few seconds.";
        case RemoteParkResult::Closed:
            return L"This session is closed. Resume it from the \U0001F50E Search topic.";
        case RemoteParkResult::Failed:
        default:
            return L"It was not deactivated \x2014 hooks.log's [deactivate] and [nav] deactivate-done lines say why.";
        }
    }

    /// <summary>
    /// The toast (or line) when NO window answered a park request (no window hosts the session's tab, or the hosting window's UI
    /// thread did not get to it). Worded so it is true either way - the park may or may not have happened.
    /// </summary>
    inline constexpr std::wstring_view kRemoteParkUnansweredText =
        L"\U0001F319 No window answered for its tab (it is closing, or the PC is busy) \x2014 it may not have been deactivated.";
}
