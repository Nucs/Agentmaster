// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.
//
// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — TerminalPage, the MESSAGING partial (MESSAGING.md §8.2): the window-hosted half of the
// Telegram bot. The bot runs on engine threads; what needs a window — starting a dormant tab's claude,
// reading its screen, the unread ring, a rename that pins the tab title, the tag badges, answering a local
// command's dialog (§21.34: /add-dir's menu, pressed only after the screen shows it), pressing ONE Esc into
// its terminal and parking its tab (§21.41: the card's ⎋ Esc and 🌙 Deactivate, each judged again here and
// answered with a word), pressing ONE Enter on the prompt that sits in its input box (§21.47: /enter, pressed
// only on a prompt and read back), pressing ONE raw Enter whatever the screen shows (§21.61: the card's ⏎ Enter,
// judged by Esc's rules, answered with what the key met), and opening a
// session as a background tab — arrives here through the two sinks TerminalPage.AgentEngine.cpp registers
// (session actions fanned out to every window, launches aimed at the most recently activated one).

#include "pch.h"
#include "TerminalPage.h"

#include "AgentCatchLog.h" // AgentLogCaughtException (Rule #18)
#include "AgentMaster/ClaudeSpawn.h" // LogNav, ShortId
#include "AgentMaster/MessagingEnter.h" // MESSAGING.md §21.47: /enter (kPressEnterAction, DecideRemoteEnter, RemoteEnterVerify, kDeliveryGateEnterTag)
#include "AgentMaster/MessagingSessionControl.h" // MESSAGING.md §21.41 + §21.61: the card's ⎋ Esc, ⏎ Enter and 🌙 Deactivate (kPressEscAction / kPressEnterKeyAction / kDeactivateAction, DecideRemoteEsc / DecideRemoteEnterKey / DecideRemotePark)
#include "AgentMaster/SessionRegistry.h"
#include "AgentMaster/TuiMenus.h" // MESSAGING.md §21.34: the menu actions (kMenuScreenAction / kMenuAnswerAction, DecideMenuAnswer)

using namespace winrt::Microsoft::Terminal::Control;

namespace winrt::TerminalApp::implementation
{
    bool TerminalPage::_RemoteSessionAction(const std::wstring& sessionId, const std::wstring& action, const std::wstring& arg, const std::function<void(std::wstring)>& reply)
    {
        try
        {
            if (sessionId.empty() || _claudeTabs.find(sessionId) == _claudeTabs.end())
            {
                return false; // not hosted here: another window's sink acts
            }
            ::Agentmaster::LogNav(L"remote session-action " + action + L" " + ::Agentmaster::ShortId(sessionId));
            std::wstring answer;
            // True when an action answers LATER, from a coroutine that owns its own copy of `reply` (§21.47's read-back after an
            // Enter): the tail below must not reply for it, or the bot would get two answers - the first one an empty word.
            bool replyLater = false;
            if (action == L"start")
            {
                // A dormant tab (window-restored, revived, parked): start its claude in place, no focus change, so a
                // queued remote prompt can be delivered (the queue resumes by itself on SetStarted).
                // Agentmaster (FOLDER_GATE.md): never in a folder that is gone — a phone start opens no dialog at the PC; the bot
                // checks the folder itself and tells the topic (MessagingService::_startDormantTab), this is the PC's belt.
                if (!_PowerShellReady())
                {
                    answer = L"powershell-missing"; // POWERSHELL7.md: the bot asked before it came here; this is the PC's belt
                }
                else if (_FolderGateSkipsAutomaticStart(sessionId, L"Telegram", false))
                {
                    answer = L"folder-missing";
                }
                else
                {
                    _ActivateDormantSession(sessionId);
                }
            }
            else if (action == L"screen")
            {
                answer = _ReadScreenTextForSession(sessionId, 60);
            }
            else if (action == L"screen-snapshot")
            {
                // MESSAGING.md §21.24 (the card's 🖼 Screen Image): the live screen with every cell's colors, for the bot to draw
                // as a picture off this UI thread. The read itself is one pass over the viewport's cells under the terminal's read lock.
                answer = _ReadScreenSnapshotForSession(sessionId);
            }
            else if (action == L"markunread")
            {
                _MarkSessionUnread(sessionId);
            }
            else if (action == L"rename")
            {
                if (!arg.empty())
                {
                    _RenameClaudeSession(winrt::hstring{ sessionId }, winrt::hstring{ arg }); // registry + the pinned tab title (Rule #11)
                }
            }
            else if (action == L"refresh-tags")
            {
                _RefreshTabTags(sessionId);
            }
            else if (action == L"refresh-favorite")
            {
                _RefreshTabFavoriteCrown(sessionId);
            }
            else if (action == L"notify-card")
            {
                // NOTIFICATIONS.md §11: the session's silent notification was clicked in Windows' notification center — its card
                // comes back on screen like a new notification (the hosting window builds it: it owns the tab and its menu).
                _ShowAgentNotificationCardAgain(sessionId);
            }
            else if (action == ::Agentmaster::Msg::kMenuScreenAction)
            {
                // MESSAGING.md §21.34: the menu watch reads the terminal's last rows to find the dialog a delivered /add-dir opened
                // (ParseAddDirMenuScreen runs on the bot's side). "" for a dormant tab, whose claude shows nothing.
                answer = _ReadScreenTextForSession(sessionId, ::Agentmaster::Msg::kMenuScreenRows);
            }
            else if (action == ::Agentmaster::Msg::kMenuAnswerAction)
            {
                // MESSAGING.md §21.34: press a dialog's option for the bot (a tap on its card, or its default after a minute). A digit
                // typed anywhere but the dialog lands in the input box as text, so the screen is read again AT the press, on this UI
                // thread — the one every keystroke of this tab goes through, so nothing of ours runs between the read and the write —
                // and the digit is typed only into the very dialog the card shows (DecideMenuAnswer: the dialog still open, its path
                // the card's, and no delivery or draft swap holding the box, whose own keystrokes it would interleave with).
                ::Agentmaster::Msg::MenuAnswerResult result = ::Agentmaster::Msg::MenuAnswerResult::Failed;
                std::wstring detail;
                if (const auto request = ::Agentmaster::Msg::ParseMenuAnswerArg(arg))
                {
                    const std::wstring screen = _ReadScreenTextForSession(sessionId, ::Agentmaster::Msg::kMenuScreenRows);
                    const bool boxHeld = _draftSwapsInFlight.count(sessionId) != 0 || (_sessionRegistry && _sessionRegistry->DeliveryGateHeld(sessionId));
                    result = ::Agentmaster::Msg::DecideMenuAnswer(*request, screen, boxHeld);
                    if (result == ::Agentmaster::Msg::MenuAnswerResult::Pressed)
                    {
                        // The digit alone: the dialog picks its option on the key (no Enter — an Enter after it would reach the
                        // input box the dialog gives back).
                        if (!_sessionRegistry || !_sessionRegistry->Inject(sessionId, std::wstring(1, static_cast<wchar_t>(L'0' + request->digit))))
                        {
                            result = ::Agentmaster::Msg::MenuAnswerResult::Failed;
                            detail = L" (no injector is bound to the session)";
                        }
                    }
                    const auto* option = ::Agentmaster::Msg::AddDirOptionFor(request->digit);
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[menu] " + ::Agentmaster::ShortId(sessionId) + L" /" + request->command + L" dialog: option " +
                                                                    std::to_wstring(request->digit) + (option ? L" (" + std::wstring{ option->value } + L")" : std::wstring{}) +
                                                                    L" -> " + std::wstring{ ::Agentmaster::Msg::MenuAnswerResultWord(result) } + detail + L"\n");
                }
                else
                {
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[menu] " + ::Agentmaster::ShortId(sessionId) + L" a malformed menu answer was refused: nothing typed\n");
                }
                answer = std::wstring{ ::Agentmaster::Msg::MenuAnswerResultWord(result) };
            }
            else if (action == ::Agentmaster::Msg::kAutoRestartNowAction || action == ::Agentmaster::Msg::kAutoRestartStopAction)
            {
                // MESSAGING.md §21.62 (the card's 🔁 Restart now / ✋ Stop; the user's pick of 2026-11-25): the automatic restart's plan
                // lives in THIS window's track (it hosts the tab), so this window runs it now or stops it — the same entry points as
                // the tab badge's ⟳ Restart now and ✕ Stop. No argument; the answer is an AutoRestartControlResultWord.
                answer = action == ::Agentmaster::Msg::kAutoRestartNowAction ? _AutoRestartNow(sessionId) : _AutoRestartStop(sessionId);
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[auto-restart] " + ::Agentmaster::ShortId(sessionId) + L" Telegram's " +
                                                                (action == ::Agentmaster::Msg::kAutoRestartNowAction ? L"Restart now" : L"Stop") + L" -> " + answer + L"\n");
            }
            else if (action == ::Agentmaster::Msg::kPressEscAction)
            {
                // MESSAGING.md §21.41 (the card's ⎋ Esc, a confirmed /interrupt): ONE Esc into the session's terminal, judged HERE, at
                // the moment of the write, on the UI thread every keystroke of this tab goes through (DecideRemoteEsc): its claude
                // must read keys (started or adopted, not exited; Claude - no injector is bound to Codex), and no delivery or draft
                // swap may hold the box - the same box test as the menu press above. An Esc between a delivery's keystrokes, or right
                // after its Enter, would put the prompt back into the box, and the Enter-retry watch would send the very prompt the
                // user stopped. No argument; the answer is RemoteEscResultWord.
                using ::Agentmaster::Msg::RemoteEscResult;
                const auto info = _sessionRegistry ? _sessionRegistry->GetWithoutQueue(sessionId) : std::nullopt;
                const bool boxHeld = _draftSwapsInFlight.count(sessionId) != 0 || (_sessionRegistry && _sessionRegistry->DeliveryGateHeld(sessionId));
                RemoteEscResult result = info ? ::Agentmaster::Msg::DecideRemoteEsc(*info, boxHeld) : RemoteEscResult::NotRunning;
                // `info` is set only with a registry, so a Pressed verdict always has one to write through. The write goes through the
                // session's injector - its OWN connection, never "the active pane" of a split - like the menu press above; Claude Code
                // reads a lone ESC as the Escape key (the fork stop watch's press, the interrupt probes).
                if (result == RemoteEscResult::Pressed && !_sessionRegistry->Inject(sessionId, std::wstring(1, L'\x1b')))
                {
                    result = RemoteEscResult::Failed; // no injector bound any more: the tab closes or parks right now
                }
                answer = std::wstring{ ::Agentmaster::Msg::RemoteEscResultWord(result) };
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[esc] " + ::Agentmaster::ShortId(sessionId) + L" Telegram's Esc -> " + answer +
                                                                (result == RemoteEscResult::Busy ? std::wstring{ L" (a delivery or a draft swap holds the input box: nothing typed)" } : std::wstring{}) + L"\n");
            }
            else if (action == ::Agentmaster::Msg::kPressEnterKeyAction)
            {
                // MESSAGING.md §21.61 (the card's ⏎ Enter; the user's pick of 2026-11-25, "The raw key, exactly like Esc"): ONE Enter
                // into the session's terminal, judged HERE at the moment of the write by ⎋ Esc's rules (DecideRemoteEnterKey): its
                // claude must read keys - started or adopted, not exited (an exited claude's tab may hold the shell that hosted it,
                // where an Enter would RUN the shell's line), Claude (no injector is bound to Codex) - and no delivery or draft swap
                // may hold the box (an Enter would submit a half-typed prompt, or one before its delivery's own Enter, which the
                // delivery's read-back would then take for its own). It is the RAW key: unlike /enter's branch below, no box read
                // decides it - a prompt is submitted, a menu or dialog gets its highlighted option picked, exactly as at the PC. The
                // box IS read first, but only so the toast can say what the key met (the phone shows no screen). No argument; the
                // answer is BuildRemoteEnterKeyReply's.
                using ::Agentmaster::Msg::RemoteEnterKeyAnswer;
                using ::Agentmaster::Msg::RemoteEnterKeyResult;
                using ::Agentmaster::Msg::RemoteEnterKeyScreen;
                const auto info = _sessionRegistry ? _sessionRegistry->GetWithoutQueue(sessionId) : std::nullopt;
                const bool boxHeld = _draftSwapsInFlight.count(sessionId) != 0 || (_sessionRegistry && _sessionRegistry->DeliveryGateHeld(sessionId));
                RemoteEnterKeyAnswer verdict{ info ? ::Agentmaster::Msg::DecideRemoteEnterKey(*info, boxHeld) : RemoteEnterKeyResult::NotRunning, RemoteEnterKeyScreen::Unknown, {} };
                std::wstring why; // what the [enter-key] line adds to the result's word
                // `info` is set only with a registry, so a Pressed verdict always has one to write through.
                if (verdict.result == RemoteEnterKeyResult::Pressed)
                {
                    // What the key meets, read on this UI thread right before the write - nothing of ours runs between the two, so it is
                    // the screen the key lands on, as far as claude has drawn it. The delivery's own tri-state read with /enter's raised
                    // window (a tall prompt still reads as a prompt); a menu's highlighted option is named from the screen's text by
                    // /enter's reader (FocusedMenuOption: the bottom-most caret row, so a sent prompt's echo above a menu is not taken
                    // for it). Neither read can change what is written.
                    auto [boxState, boxText] = _ReadInputBoxProbeForSession(sessionId, ::Agentmaster::Msg::kRemoteEnterProbeRows);
                    verdict.screen = ::Agentmaster::Msg::RemoteEnterKeyScreenOf(static_cast<::Agentmaster::InputBoxState>(boxState), boxText);
                    if (verdict.screen == RemoteEnterKeyScreen::Prompt)
                    {
                        verdict.detail = std::move(boxText);
                    }
                    else if (verdict.screen == RemoteEnterKeyScreen::Menu)
                    {
                        verdict.detail = ::Agentmaster::Msg::FocusedMenuOption(_ReadScreenTextForSession(sessionId, ::Agentmaster::Msg::kMenuScreenRows));
                    }
                    // "\r" is the key Claude Code submits on, and picks a menu's highlighted option on (a lone "\n" would only break
                    // the line). Through the session's own injector - its OWN connection, never "the active pane" of a split - like
                    // the Esc above.
                    if (!_sessionRegistry->Inject(sessionId, std::wstring(1, L'\r')))
                    {
                        verdict = RemoteEnterKeyAnswer{ RemoteEnterKeyResult::Failed, RemoteEnterKeyScreen::Unknown, {} }; // nothing written: claim no screen
                        why = L" (no injector is bound to the session: nothing typed)";
                    }
                    else
                    {
                        // The prompt's length only, never its words (hooks.log is no transcript); a menu's option is named, as /enter's
                        // refusal names it, because it says which answer the key gave.
                        switch (verdict.screen)
                        {
                        case RemoteEnterKeyScreen::Prompt:
                            why = L" (it met a prompt in the input box, chars=" + std::to_wstring(verdict.detail.size()) + L": submitted as at the PC)";
                            break;
                        case RemoteEnterKeyScreen::Menu:
                            why = L" (it met a menu or dialog: it picks the highlighted option" + (verdict.detail.empty() ? std::wstring{} : L" \"" + verdict.detail + L"\"") + L")";
                            break;
                        case RemoteEnterKeyScreen::Empty:
                            why = L" (it met an input box with no typed prompt)";
                            break;
                        case RemoteEnterKeyScreen::NoBox:
                            why = L" (it met no input box on the screen)";
                            break;
                        case RemoteEnterKeyScreen::Unknown:
                        default:
                            why = L" (the screen could not be read first)";
                            break;
                        }
                    }
                }
                else if (verdict.result == RemoteEnterKeyResult::Busy)
                {
                    why = L" (a delivery or a draft swap holds the input box: nothing typed)";
                }
                answer = ::Agentmaster::Msg::BuildRemoteEnterKeyReply(verdict);
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[enter-key] " + ::Agentmaster::ShortId(sessionId) + L" Telegram's Enter key -> " +
                                                                std::wstring{ ::Agentmaster::Msg::RemoteEnterKeyResultWord(verdict.result) } + why + L"\n");
            }
            else if (action == ::Agentmaster::Msg::kPressEnterAction)
            {
                // MESSAGING.md §21.47 (/enter): ONE Enter in the session's terminal, so the prompt that sits unsent in its input box is
                // submitted - judged HERE, on the UI thread every keystroke of this tab goes through, from the box as it reads at this
                // moment (DecideRemoteEnter). Only a PROMPT in the box is pressed on: into an empty box there is nothing to submit,
                // and into a menu or a dialog an Enter would PICK the option it highlights (an answer nobody chose; the Enter rescue's
                // rule too: "never press into a menu"). The box test is Esc's (a delivery's or a draft swap's keystrokes must not
                // interleave), and the key goes through the session's own injector, never "the active pane" of a split. No argument.
                using ::Agentmaster::Msg::RemoteEnterAnswer;
                using ::Agentmaster::Msg::RemoteEnterResult;
                const auto info = _sessionRegistry ? _sessionRegistry->GetWithoutQueue(sessionId) : std::nullopt;
                const bool boxHeld = _draftSwapsInFlight.count(sessionId) != 0 || (_sessionRegistry && _sessionRegistry->DeliveryGateHeld(sessionId));
                // The tri-state read (a prompt / an empty box / a menu in its place / no box), with the delivery's raised window so a
                // tall prompt is still found as a box. It is the same read the delivery trusts before it types anything.
                auto [boxState, boxText] = _ReadInputBoxProbeForSession(sessionId, ::Agentmaster::Msg::kRemoteEnterProbeRows);
                const auto box = static_cast<::Agentmaster::InputBoxState>(boxState);
                // The screen's text is read only to NAME the option a menu highlights in the refusal; it never decides a press.
                const std::wstring focused = box == ::Agentmaster::InputBoxState::MenuOpen ?
                                                 ::Agentmaster::Msg::FocusedMenuOption(_ReadScreenTextForSession(sessionId, ::Agentmaster::Msg::kMenuScreenRows)) :
                                                 std::wstring{};
                // `info` is set only with a registry, so a Pressed verdict always has one to write through.
                RemoteEnterAnswer verdict = info ? ::Agentmaster::Msg::DecideRemoteEnter(*info, boxHeld, box, boxText, focused) : RemoteEnterAnswer{ RemoteEnterResult::NotRunning, {} };
                std::wstring why; // what the [enter] line adds for a verdict that pressed nothing
                if (verdict.result == RemoteEnterResult::Pressed)
                {
                    // The delivery gate FIRST (one owner of the box at a time): while it is held no runner send, Send now, /steer,
                    // swap or fill types into the box, so the read-back below judges this Enter alone. The claim is atomic against the
                    // scheduler's thread, which may have opened the gate since the look above: then the box is that delivery's.
                    const std::wstring gateTag{ ::Agentmaster::Msg::kDeliveryGateEnterTag };
                    if (!_sessionRegistry->TryOpenDeliveryGate(sessionId, gateTag))
                    {
                        verdict = RemoteEnterAnswer{ RemoteEnterResult::Busy, {} };
                        why = L" (a delivery claimed the input box a moment ago: nothing typed)";
                    }
                    else if (!_sessionRegistry->Inject(sessionId, std::wstring(1, L'\r')))
                    {
                        // No injector any more (the tab closes or parks right now): nothing was written, so the gate goes at once.
                        _sessionRegistry->CloseDeliveryGate(sessionId, gateTag);
                        verdict = RemoteEnterAnswer{ RemoteEnterResult::Failed, {} };
                        why = L" (no injector is bound to the session: nothing typed)";
                    }
                    else
                    {
                        // "\r" is Claude Code's submit (a lone "\n" would only break the line). The coroutine reads the box back,
                        // closes the gate and replies with the verdict; this function must not reply for it (replyLater). It starts
                        // BEFORE the log line, so a throw while that line is built can no longer strand the gate or the reply: both
                        // are the coroutine's from here on. (It suspends at its first wait inside this call, and its first read of
                        // the box runs on this UI thread only after this dispatcher item has returned.)
                        _AwaitRemoteEnterSubmit(sessionId, verdict.detail, reply);
                        replyLater = true;
                        ::Agentmaster::AppendStateLog(L"hooks.log", L"[enter] " + ::Agentmaster::ShortId(sessionId) + L" Telegram's Enter -> pressed on the prompt in the box (chars=" +
                                                                        std::to_wstring(verdict.detail.size()) + L"), reading the box back\n");
                    }
                }
                else if (verdict.result == RemoteEnterResult::Busy)
                {
                    why = L" (a delivery or a draft swap holds the input box: nothing typed)";
                }
                else if (verdict.result == RemoteEnterResult::MenuOpen)
                {
                    why = L" (an Enter would pick the highlighted option" + (verdict.detail.empty() ? std::wstring{} : L" \"" + verdict.detail + L"\"") + L": nothing typed)";
                }
                if (!replyLater)
                {
                    answer = ::Agentmaster::Msg::BuildRemoteEnterReply(verdict);
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[enter] " + ::Agentmaster::ShortId(sessionId) + L" Telegram's Enter -> " +
                                                                    std::wstring{ ::Agentmaster::Msg::RemoteEnterResultWord(verdict.result) } + why + L"\n");
                }
            }
            else if (action == ::Agentmaster::Msg::kDeactivateAction)
            {
                // MESSAGING.md §21.41 (the card's 🌙 Deactivate, /deactivate): park this tab exactly as the tab menu's "Deactivate ▸
                // Deactivate Tab" does, judged here first (DecideRemotePark): an adopted shell tab is never parked (its ConPTY is the
                // user's shell), a parked one is parked already, a held input box waits (the park would close the control that
                // operation is verifying), and a turn in flight is cut off only when the argument is kDeactivateCutOffTurnArg - sent
                // after the user's "Park now". Any other argument means "at rest only", so a turn that started between the tap and this
                // moment is never cut off by a request made for a session at rest. The answer is RemoteParkResultWord.
                using ::Agentmaster::Msg::RemoteParkResult;
                const auto it = _claudeTabs.find(sessionId);
                const auto tab = it != _claudeTabs.end() ? it->second.get() : nullptr;
                const auto info = _sessionRegistry ? _sessionRegistry->GetWithoutQueue(sessionId) : std::nullopt;
                const bool boxHeld = _draftSwapsInFlight.count(sessionId) != 0 || (_sessionRegistry && _sessionRegistry->DeliveryGateHeld(sessionId));
                const bool cutOffTurn = arg == ::Agentmaster::Msg::kDeactivateCutOffTurnArg;
                // A tab whose weak reference expired is closing: nothing is left to park.
                RemoteParkResult result = info && tab ? ::Agentmaster::Msg::DecideRemotePark(*info, boxHeld, cutOffTurn) : RemoteParkResult::Closed;
                if (result == RemoteParkResult::Parked)
                {
                    // The tab menu's own single-tab path (the AI search's deactivate tool runs it too): the focused-tab rule - a session
                    // on screen here sends this window to its Agent Manager page first, so the fresh control is not laid out and its
                    // claude restarted at once -, the park's own checks (no claude.exe, a preset that cannot launch: each logged as a
                    // [deactivate] line) and the strip keeper. Its [nav] deactivate-begin / -done pair lands between this action's two
                    // [nav] lines: the request's, at the top of this function, and the outcome's, below. A throw in it skips the reply
                    // (the catch below), and the bot's guard then says that no window answered.
                    _DeactivateTabsFromMenu(tab, implementation::Tab::kDeactivateScopeThisTab);
                    // The park is synchronous, and started == false is its dormancy contract: the record says whether it went.
                    const auto after = _sessionRegistry->GetWithoutQueue(sessionId);
                    if (!after || after->started)
                    {
                        result = RemoteParkResult::Failed;
                    }
                }
                answer = std::wstring{ ::Agentmaster::Msg::RemoteParkResultWord(result) };
                ::Agentmaster::LogNav(L"remote session-action deactivate " + ::Agentmaster::ShortId(sessionId) + L" -> " + answer +
                                      (cutOffTurn ? std::wstring{ L" (the user allowed cutting a turn off)" } : std::wstring{}));
            }
            else if (action == kDeactivateIdleSessionAction || action == kDeactivateWaitingSessionAction)
            {
                // Agentmaster ("Deactivate All Idle Tabs" / "Deactivate All Waiting-for-you" answered "All windows" — not the
                // bot): another window handed out one of its sessions in that state, and this window hosts its tab. The WORD
                // names the scope (no argument is read, so a malformed one cannot turn one item into the other). Judged again
                // here (still in that state? a turn that started since is never cut off) and parked through the single-tab
                // path (_DeactivateStateSessionLocal), so this window's focused-tab rule applies. No answer.
                _DeactivateStateSessionLocal(sessionId, action == kDeactivateIdleSessionAction ? implementation::Tab::kDeactivateScopeIdleTabs : implementation::Tab::kDeactivateScopeWaitingTabs);
            }
            else if (action == kSessionMenuDeactivateAction || action == kSessionMenuCloseAction)
            {
                // Agentmaster (session menu "Deactivate ▸" / "Close ▸" — not the bot): another window's board card, tree row
                // or side-panel card menu picked one of those items for a session whose tab lives HERE, and every scope is
                // counted from that tab, in this window (TerminalPage::_RunSessionMenuScope). Run it as this tab's own
                // menu would. The argument is the scope code in decimal — 1 to 9 digits and nothing else; anything else is
                // refused, so a malformed request can never be read as "this tab" (scope 0).
                bool digitsOnly = !arg.empty() && arg.size() <= 9;
                int32_t scope = 0;
                // The length test comes FIRST (the loop runs only while digitsOnly holds), so the sum never sees a 10th
                // digit: 9 digits stay below INT32_MAX, and a longer argument is refused before any arithmetic.
                for (size_t i = 0; digitsOnly && i < arg.size(); ++i)
                {
                    const wchar_t c = arg[i];
                    if (c < L'0' || c > L'9')
                    {
                        digitsOnly = false;
                        break;
                    }
                    scope = scope * 10 + static_cast<int32_t>(c - L'0');
                }
                if (digitsOnly)
                {
                    _RunSessionMenuScopeHere(sessionId, action == kSessionMenuCloseAction, scope, /*fromOtherWindow*/ true);
                }
                else
                {
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[session-menu] " + ::Agentmaster::ShortId(sessionId) + L" " + action + L" refused - the scope argument \"" + arg + L"\" is not a number (nothing done)\n");
                }
            }
            else if (action == kSidePanelNewSessionNextAction || action == kSidePanelForkNextAction)
            {
                // Agentmaster (SIDE_PANEL.md §2k — not the bot): another window's side panel card asked for "Open New Session Here"
                // or "Fork session" of a session whose tab lives HERE, and the new tab belongs right after that tab, in this window
                // (TerminalPage::_SidePanelLaunchNextToTab). The argument is the launch-model pick ("" = Default), passed through
                // untouched: the spawn and fork seams validate it as they do for every other caller. This window comes to the
                // front first (the Here half).
                _SidePanelLaunchNextToTabHere(sessionId, action == kSidePanelForkNextAction, arg, /*fromOtherWindow*/ true);
            }
            else
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[msg] unknown remote session action: " + action + L"\n");
            }
            if (reply && !replyLater)
            {
                reply(std::move(answer));
            }
            return true;
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_RemoteSessionAction");
            return false;
        }
    }

    winrt::fire_and_forget TerminalPage::_AwaitRemoteEnterSubmit(std::wstring sessionId, std::wstring pressedPrompt, std::function<void(std::wstring)> reply)
    {
        using ::Agentmaster::Msg::RemoteEnterAnswer;
        using ::Agentmaster::Msg::RemoteEnterResult;
        // A WEAK page across the waits, held strongly only on this UI thread inside one read: a window closed during the watch is then
        // never destroyed by this coroutine on a pool thread (Gotcha "A fire_and_forget coroutine can drop the LAST page reference on a
        // pool thread"). The dispatcher is agile, and the registry is the engine's - it outlives every window - so both are kept.
        const auto weakThis = get_weak();
        const auto dispatcher = Dispatcher();
        const auto registry = _sessionRegistry;
        // The verdict until a read says otherwise: the key went, unverified - what a watch cut short (a closed window, a throw) reports.
        RemoteEnterAnswer verdict{ RemoteEnterResult::Pressed, pressedPrompt };
        const uint64_t pressedAtMs = ::GetTickCount64(); // monotonic: a wall-clock step must not stretch or cut the watch
        try
        {
            ::Agentmaster::Msg::RemoteEnterVerify verify{ pressedPrompt };
            while (true)
            {
                co_await winrt::resume_after(std::chrono::milliseconds(::Agentmaster::Msg::kRemoteEnterPollMs));
                co_await wil::resume_foreground(dispatcher);
                std::optional<RemoteEnterAnswer> done;
                {
                    const auto self = weakThis.get();
                    if (!self)
                    {
                        break; // the window closed: nothing can read the box any more, and the verdict stays "pressed, unverified"
                    }
                    const auto [state, box] = self->_ReadInputBoxProbeForSession(sessionId, ::Agentmaster::Msg::kRemoteEnterProbeRows);
                    done = verify.Observe(static_cast<::Agentmaster::InputBoxState>(state), box);
                } // the strong page reference goes here, on this UI thread, before the next wait
                if (done)
                {
                    verdict = std::move(*done);
                    break;
                }
                if (static_cast<int64_t>(::GetTickCount64() - pressedAtMs) >= ::Agentmaster::Msg::kRemoteEnterVerifyMs)
                {
                    verdict = verify.Expire(); // the prompt never left (or left at the last read): Kept, or Submitted
                    break;
                }
            }
        }
        catch (...)
        {
            // Rule #18 (and a fire_and_forget must let nothing escape: that would be winrt::terminate). Recovery: the answer says the
            // Enter went unverified (it did go), and the gate and the reply below still run.
            ::Agentmaster::AgentLogCaughtException(L"_AwaitRemoteEnterSubmit");
        }
        // The box is free again BEFORE the answer goes: the retry an answer invites ("send /enter again") must not meet this gate.
        try
        {
            if (registry)
            {
                registry->CloseDeliveryGate(sessionId, std::wstring{ ::Agentmaster::Msg::kDeliveryGateEnterTag });
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the gate expires by itself (kDeliveryGateTimeoutMs, 75 s); until then the box reads held, and an Esc,
            // a park, a delivery or another /enter for this session answers "busy".
            ::Agentmaster::AgentLogCaughtException(L"_AwaitRemoteEnterSubmit gate close");
        }
        // The verdict's log line, then the answer - in two containments, so a line that fails to build never costs the user the answer.
        try
        {
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[enter] " + ::Agentmaster::ShortId(sessionId) + L" Telegram's Enter -> " +
                                                            std::wstring{ ::Agentmaster::Msg::RemoteEnterResultWord(verdict.result) } + L" (" +
                                                            std::to_wstring(::GetTickCount64() - pressedAtMs) + L" ms after the press" +
                                                            (verdict.result == RemoteEnterResult::Kept ? L", the box still holds chars=" + std::to_wstring(verdict.detail.size()) : std::wstring{}) +
                                                            L")\n");
        }
        catch (...)
        {
            // Rule #18. Recovery: hooks.log misses this one verdict line; the answer below still goes.
            ::Agentmaster::AgentLogCaughtException(L"_AwaitRemoteEnterSubmit log");
        }
        try
        {
            if (reply)
            {
                reply(::Agentmaster::Msg::BuildRemoteEnterReply(verdict));
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the topic gets no line for this /enter (the bot's guard stays silent once its reply claimed the
            // answer, and fires "no window answered" when the reply never ran). The Enter stands; the card shows what came of it.
            ::Agentmaster::AgentLogCaughtException(L"_AwaitRemoteEnterSubmit reply");
        }
    }

    std::wstring TerminalPage::_ReadScreenSnapshotForSession(const std::wstring& sessionId)
    {
        try
        {
            // The same gate as the text read below: a session another window hosts has no control here, and a dormant tab
            // (a restored or parked one, its claude not started) has nothing on its screen yet.
            const auto control = _ControlForSession(sessionId);
            if (!control || control.ConnectionState() == winrt::Microsoft::Terminal::TerminalConnection::ConnectionState::NotConnected)
            {
                return {};
            }
            const auto snapshot = control.ReadScreenSnapshot();
            return std::wstring{ snapshot.c_str(), snapshot.size() };
        }
        catch (...)
        {
            // Rule #18. Recovery: "" - the bot answers that the screen could not be read.
            ::Agentmaster::AgentLogCaughtException(L"_ReadScreenSnapshotForSession");
            return {};
        }
    }

    std::wstring TerminalPage::_ReadScreenTextForSession(const std::wstring& sessionId, size_t maxLines)
    {
        try
        {
            const auto control = _ControlForSession(sessionId);
            if (!control || control.ConnectionState() == winrt::Microsoft::Terminal::TerminalConnection::ConnectionState::NotConnected)
            {
                return {};
            }
            const auto h = control.ReadEntireBuffer();
            std::wstring all{ h.c_str(), h.size() };
            // The screen is the END of the buffer: keep the last `maxLines` non-blank-tail lines.
            while (!all.empty() && (all.back() == L'\n' || all.back() == L'\r' || all.back() == L' '))
            {
                all.pop_back();
            }
            size_t pos = all.size();
            size_t lines = 0;
            while (pos > 0 && lines < maxLines)
            {
                const size_t nl = all.rfind(L'\n', pos - 1);
                if (nl == std::wstring::npos)
                {
                    pos = 0;
                    break;
                }
                pos = nl;
                ++lines;
            }
            std::wstring tail = all.substr(pos == 0 ? 0 : pos + 1);
            // Trailing spaces on every line (the buffer pads rows to the width) are noise in a <pre>.
            std::wstring out;
            out.reserve(tail.size());
            size_t start = 0;
            while (start <= tail.size())
            {
                const size_t nl = tail.find(L'\n', start);
                std::wstring line = tail.substr(start, nl == std::wstring::npos ? std::wstring::npos : nl - start);
                while (!line.empty() && (line.back() == L' ' || line.back() == L'\r'))
                {
                    line.pop_back();
                }
                out += line;
                if (nl == std::wstring::npos)
                {
                    break;
                }
                out += L'\n';
                start = nl + 1;
            }
            return out;
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_ReadScreenTextForSession");
            return {};
        }
    }

    ::Agentmaster::RemoteLaunchOutcome TerminalPage::_RemoteLaunch(const ::Agentmaster::RemoteLaunchRequest& request) noexcept
    {
        using Kind = ::Agentmaster::RemoteLaunchRequest::Kind;
        using Result = ::Agentmaster::RemoteLaunchResult;
        // Failed until the seams say otherwise: an answer this function could not finish never passes for a success.
        ::Agentmaster::RemoteLaunchOutcome outcome;
        try
        {
            outcome.windowId = _windowId;
            const wchar_t* what = request.kind == Kind::Fork ? L"fork" : (request.kind == Kind::Resume ? L"resume" : L"new");
            ::Agentmaster::LogNav(std::wstring{ L"remote launch " } + what + L" " + ::Agentmaster::ShortId(request.sessionId) + L" dir=" + request.dir + (request.model.empty() ? std::wstring{} : L" model=" + request.model) +
                                  (request.newSessionId.empty() ? std::wstring{} : L" id=" + ::Agentmaster::ShortId(request.newSessionId)));
            if (request.kind != Kind::NewSession && request.dir.empty())
            {
                outcome.result = Result::NoFolder;
                ::Agentmaster::LogNav(L"remote launch done no-folder (dropped: no folder for the session)");
                return outcome;
            }
            // The phone's launches never take focus: the Sessions page's bulk-open latch keeps the new tab in the background and
            // skips the page hide / activation. MESSAGING.md §21.23: and they never show a dialog on the PC — the seams record a
            // refusal they would have shown (_NoteRemoteLaunchRefusal), and it becomes this launch's answer. Both latches cover
            // exactly this one synchronous launch; the guard restores them on every path out, a throw included.
            const bool previousBackground = _openClaudeTabInBackground;
            const bool previousInFlight = _remoteLaunchInFlight;
            _openClaudeTabInBackground = true;
            _remoteLaunchInFlight = true;
            _remoteLaunchRefusal.reset();
            auto restore = wil::scope_exit([this, previousBackground, previousInFlight] {
                _openClaudeTabInBackground = previousBackground;
                _remoteLaunchInFlight = previousInFlight;
                _remoteLaunchRefusal.reset(); // a refusal belongs to the launch that recorded it, never to the next one
            });
            std::wstring openedId;
            bool wasOpen = false; // a resume of a session that is live already: its tab stands, nothing new opens
            bool fresh = false; // a new conversation opens in place of the one asked for
            switch (request.kind)
            {
            case Kind::NewSession:
            {
                // MESSAGING.md §21.25: right after the anchor tab (the newest tab working in the same folder, the wizard's
                // default) when THIS window hosts it — _claudeTabs is the window's own binding map, so a session another window
                // hosts, or one that closed since the census, leaves the tab at the strip's end (-1, the NewTabPosition default).
                uint32_t insertAt = static_cast<uint32_t>(-1);
                if (!request.afterSessionId.empty())
                {
                    const auto it = _claudeTabs.find(request.afterSessionId);
                    const auto anchor = it != _claudeTabs.end() ? it->second.get() : nullptr;
                    uint32_t anchorIndex = 0;
                    if (anchor && _tabs.IndexOf(anchor, anchorIndex))
                    {
                        insertAt = anchorIndex + 1;
                    }
                    ::Agentmaster::LogNav(L"remote launch after " + ::Agentmaster::ShortId(request.afterSessionId) +
                                          (insertAt == static_cast<uint32_t>(-1) ? std::wstring{ L" -> not in this window: at the end" } : L" -> slot " + std::to_wstring(insertAt)));
                }
                // MESSAGING.md §21.17: the id the requester chose, when it chose one (the bot's new-thread picker binds the user's
                // thread to it), else a minted one.
                openedId = _SpawnClaudeSession(winrt::hstring{ request.dir }, winrt::hstring{ request.title }, insertAt, winrt::hstring{ request.model }, request.newSessionId);
                break;
            }
            case Kind::Resume:
            {
                const auto before = _sessionRegistry ? _sessionRegistry->GetWithoutQueue(request.sessionId) : std::nullopt;
                wasOpen = before && before->live;
                openedId = _ResumeSessionFromDisk(request.sessionId, request.dir, request.title);
                // A resume whose transcript was gone opens a FRESH conversation in the same folder (Rule #6) — under the
                // SAME id since PERSISTENCE.md §16 (a restore never re-keys a session), so the id no longer tells it: the
                // transcript does. Read after the launch: a resumed conversation's transcript exists, and a fresh one has
                // none until its first turn. An id change still counts too (the belt for any path that re-keys).
                fresh = !wasOpen && !openedId.empty() && (openedId != request.sessionId || !::Agentmaster::ClaudeConversationExists(openedId));
                break;
            }
            case Kind::Fork:
                // A source with no transcript forks into a FRESH session (_ForkSessionFromDisk's own gate, read the same way
                // before the call, since the fork's new id is always new and cannot tell it).
                fresh = !::Agentmaster::ClaudeConversationExists(request.sessionId);
                // HOOKS.md "Interrupted turns": the topic asked "Fork interrupted or uninterrupted?" and this is the answer (the
                // bot resolves Ask before the request leaves it; a stray Ask forks as before — ForkTurnChoiceForLaunch).
                // TakeBackAndContinue is the "Fork uninterrupted" of a source whose turn was stopped (an API error, the user's
                // interrupt): the seam takes the stop back, launches with the switch and starts the fork; TakeBackAndInterrupt —
                // "Fork interrupted" of an API-errored source — does that and arms the stop watch.
                openedId = _ForkSessionFromDisk(request.sessionId, request.dir, request.title, request.model, static_cast<uint32_t>(-1), ::Agentmaster::ForkTurnChoiceForLaunch(request.forkTurn));
                break;
            }
            if (!openedId.empty())
            {
                // The id first, the result last: a throw in between leaves the answer Failed, never a success without its id.
                outcome.sessionId = openedId;
                outcome.fresh = fresh;
                outcome.result = wasOpen ? Result::AlreadyOpen : Result::Opened;
            }
            else if (_remoteLaunchRefusal)
            {
                outcome.detail = _remoteLaunchRefusal->detail;
                outcome.result = _remoteLaunchRefusal->result;
            }
            // else: Failed with no detail — nothing opened and no seam said why (its own log line in hooks.log does).
            ::Agentmaster::LogNav(L"remote launch done " + std::wstring{ ::Agentmaster::RemoteLaunchResultName(outcome.result) } +
                                  (openedId.empty() ? std::wstring{} : L" new=" + ::Agentmaster::ShortId(openedId)) + (outcome.fresh ? L" (fresh: no transcript to continue)" : L"") +
                                  (outcome.detail.empty() ? std::wstring{} : L": " + outcome.detail));
        }
        catch (...)
        {
            // Rule #18. Recovery: the answer stands as far as it got — Failed (the default) unless the seams had opened the tab
            // already, whose id and result were set last and in that order. The bot is told; nothing else is retried.
            ::Agentmaster::AgentLogCaughtException(L"_RemoteLaunch");
        }
        return outcome; // a move (no allocation): safe in a noexcept function
    }

    bool TerminalPage::_NoteRemoteLaunchRefusal(::Agentmaster::RemoteLaunchResult result, const std::wstring& detail) noexcept
    {
        if (!_remoteLaunchInFlight)
        {
            return false; // a launch the user started at the PC: the caller shows its dialog, as before MESSAGING.md §21.23
        }
        try
        {
            if (!_remoteLaunchRefusal)
            {
                ::Agentmaster::RemoteLaunchOutcome refusal;
                refusal.result = result;
                refusal.detail = detail;
                refusal.windowId = _windowId;
                _remoteLaunchRefusal = std::move(refusal);
            }
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[remote-launch] refused (" + std::wstring{ ::Agentmaster::RemoteLaunchResultName(result) } + L")" + (detail.empty() ? std::wstring{} : L": " + detail) +
                                                            L" \x2014 no dialog on the PC; the reason goes back to the phone\n");
        }
        catch (...)
        {
            // Rule #18. Recovery: the dialog stays suppressed (nobody may be at the PC) and the answer falls back to Failed with
            // no detail; the refusal's own [launch-blocked] / [launch-fail] line in hooks.log still names it.
            ::Agentmaster::AgentLogCaughtException(L"_NoteRemoteLaunchRefusal");
        }
        return true;
    }
}
