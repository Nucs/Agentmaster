// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — THE LAUNCH DIALOGS: TerminalPage's half (doc/agentmaster/AI_TITLES.md §14; HOOKS.md "Interrupted turns";
// SIDE_PANEL.md §2e, §2k).
//
// The user's request of 2026-12-25: "I want the fork session and new session dialogs to have the title user can input + a new
// automated title suggested in them + refresh title button" — and, on mockups the same day: the "+" card grows a message and a title
// row ("Message + title"), the fork question grows the same rows ("Today's dialog + title", its heading right above its
// explanation), the best title stands dim in the box with two more below, and "no >": every menu's "Open New Session Here" and
// "Fork session" is one line that opens its dialog.
//
// What lives here:
//   1. WHERE A LAUNCH GOES (LaunchPlace): beside the tab whose menu was used, in whichever window hosts it. The place is read when
//      the user launches, never when the menu was clicked: a dialog can stand open while tabs move.
//   2. WHAT IS LEFT ONCE THE SESSION EXISTS (_FinishSessionOpening): the first message, when the command line could not carry it,
//      through the session's queue; the titles still being written; a tab opened behind the screen started when it has work.
//   3. THE FORK DIALOG. In the page, not a ContentDialog: a text box inside a ContentDialog gets no keypresses under XAML Islands
//      (CLAUDE.md, Gotchas). It is modal all the same: the window is dimmed and takes no press, the keyboard stays inside, and only
//      an answer, Escape or Cancel closes it.
// Elsewhere: the rows both dialogs share are AgentLaunchRows.{h,cpp}; the new-session card is TerminalPage.AgentSidePanel.cpp's;
// what a fork asks about its source's turn, and the fork stop watch, are TerminalPage.AgentTurns.cpp's; the fork seams are
// TerminalPage.AgentSessions.cpp's and TerminalPage.AgentSessionsPageActions.cpp's.

#include "pch.h"
#include "TerminalPage.h"

#include "AgentAutomation.h" // the dialog's AutomationIds (E2E_TESTING.md §6.3)
#include "AgentCatchLog.h" // AgentLogCaughtException (Rule #18)
#include "AgentLaunchRows.h" // AgentOpeningFields / AgentFillTargetPills — the rows the new-session card has too
#include "AgentPanelFocus.h" // AgentCaptureFocusReturn / AgentPanelHoldsKeyboard / AgentIsUnderElement — the keyboard stays inside, then goes back
#include "AgentTipHelpers.h" // AgentCloseTipsIn — no tooltip outlives the dialog
#include "AgentMaster/ClaudeSpawn.h" // AppendStateLog, LogNav, ShortId, NewSessionId, PsEscapedCost, ResolveClaudeTranscriptPath
#include "AgentMaster/Engine.h" // RequestSessionActionInWindows — a launch handed to the window that hosts the tab it belongs beside
#include "AgentMaster/Persistence.h" // DeriveForkTitle, DeriveSessionTitle, EffectiveWorkingDir
#include "AgentMaster/SessionRegistry.h" // GetWithoutQueue, Update, HasInjector
#include "AgentMaster/SessionTitler.h" // LandTitleSuggestionsOn / CancelTitleSuggestions

#include <algorithm>
#include <cmath>

using namespace winrt::Windows::UI::Core; // CoreDispatcherPriority
using namespace winrt::Windows::UI::Xaml;
using namespace winrt::Windows::UI::Xaml::Controls;
using namespace winrt::Windows::UI::Xaml::Input;
using namespace winrt::Windows::UI::Xaml::Media;
using winrt::Windows::System::VirtualKey;

namespace
{
    // The fork dialog's card: the user's mock-up of 2026-12-25 (600 DIPs), narrower only in a window that has no room for it.
    constexpr double kForkCardWidthPx = 600.0;
    constexpr double kForkCardMinWidthPx = 320.0;
    // The air kept between the card and the window's edges.
    constexpr double kForkCardEdgePx = 24.0;
    // The gap between two rows, the launcher card's own (kLauncherRowGapPx).
    constexpr double kForkRowGapPx = 8.0;
    // The text of the question's explanation, and the gap above each paragraph.
    constexpr double kForkBodyFontPx = 13.5;
    constexpr double kForkBodyLineHeightPx = 19.0;
    constexpr double kForkParagraphGapPx = 9.0;

    // A solid brush. Every Agentmaster surface names its colors: a brush looked up in the app's theme is light in light mode.
    //   a, r, g, b - the color.
    //   throws     - what the element creation throws (every builder's caller contains it).
    SolidColorBrush DialogPaint(uint8_t a, uint8_t r, uint8_t g, uint8_t b)
    {
        return SolidColorBrush{ winrt::Windows::UI::Color{ a, r, g, b } };
    }

    // One of the dialog's answers, dressed by hand: on a forced-dark surface outside the seeded subtrees the default
    // ButtonBackground* brushes resolve to nothing, and a button without a background takes clicks only on its text.
    //   accent  - the default answer (Enter): filled in the accent color, as a ContentDialog's default button is.
    //   returns - the button, without words.
    //   throws  - what the element creation throws.
    Button MakeAnswerButton(bool accent)
    {
        Button button{};
        button.HorizontalAlignment(HorizontalAlignment::Stretch);
        button.Height(32);
        button.FontSize(14);
        button.Padding(ThicknessHelper::FromLengths(8, 0, 8, 0));
        button.CornerRadius(CornerRadiusHelper::FromUniformRadius(4));
        button.BorderThickness(ThicknessHelper::FromUniformLength(1));
        const auto rest = accent ? DialogPaint(0xFF, 0x4C, 0xC2, 0xFF) : DialogPaint(0x14, 0xFF, 0xFF, 0xFF);
        const auto over = accent ? DialogPaint(0xFF, 0x47, 0xB1, 0xE8) : DialogPaint(0x24, 0xFF, 0xFF, 0xFF);
        const auto down = accent ? DialogPaint(0xFF, 0x42, 0xA1, 0xD2) : DialogPaint(0x0D, 0xFF, 0xFF, 0xFF);
        const auto edge = accent ? DialogPaint(0xFF, 0x62, 0xCA, 0xFF) : DialogPaint(0x1F, 0xFF, 0xFF, 0xFF);
        const auto ink = accent ? DialogPaint(0xFF, 0x06, 0x13, 0x1B) : DialogPaint(0xFF, 0xFF, 0xFF, 0xFF);
        button.Background(rest);
        button.BorderBrush(edge);
        button.Foreground(ink);
        const auto res = button.Resources();
        res.Insert(winrt::box_value(L"ButtonBackground"), rest);
        res.Insert(winrt::box_value(L"ButtonBackgroundPointerOver"), over);
        res.Insert(winrt::box_value(L"ButtonBackgroundPressed"), down);
        res.Insert(winrt::box_value(L"ButtonBorderBrush"), edge);
        res.Insert(winrt::box_value(L"ButtonBorderBrushPointerOver"), edge);
        res.Insert(winrt::box_value(L"ButtonBorderBrushPressed"), edge);
        res.Insert(winrt::box_value(L"ButtonForeground"), ink);
        res.Insert(winrt::box_value(L"ButtonForegroundPointerOver"), ink);
        res.Insert(winrt::box_value(L"ButtonForegroundPressed"), ink);
        return button;
    }

    // Is `element` inside an open popup other than `own` — the "Specify a model" prompt, a dialog, a box's own right-click menu?
    // The keyboard may go there while the fork dialog is up; those came from it. The children are collected once: a window holds
    // one open popup per tagged tab.
    //   element - where the keyboard is about to go.
    //   root    - the window's XamlRoot.
    //   own     - the fork dialog's popup.
    //   returns - true when it is.
    //   throws  - what the visual tree reads throw (the caller contains it).
    bool InAnotherOpenPopup(const DependencyObject& element, const XamlRoot& root, const Primitives::Popup& own)
    {
        if (!element || !root)
        {
            return false;
        }
        const void* const ownId = AgentPanelFocusDetail::Identity(own);
        std::vector<const void*> children;
        for (const auto& popup : VisualTreeHelper::GetOpenPopupsForXamlRoot(root))
        {
            if (popup && popup.Child() && AgentPanelFocusDetail::Identity(popup) != ownId)
            {
                children.push_back(AgentPanelFocusDetail::Identity(popup.Child()));
            }
        }
        auto current = AgentPanelFocusDetail::VisualStart(element);
        for (int guard = 0; current && guard < 1024; ++guard)
        {
            if (std::find(children.begin(), children.end(), AgentPanelFocusDetail::Identity(current)) != children.end())
            {
                return true;
            }
            current = VisualTreeHelper::GetParent(current);
        }
        return false;
    }

    // What the question about a source's turn was judged from, as one string: its state and its transcript's size and time. While
    // it stays the same the judgment holds, and an answer needs no second read of the transcript.
    //   registry - the session registry (may be null).
    //   sourceId - the session forked.
    //   returns  - the stamp.
    //   throws   - std::bad_alloc.
    std::wstring ForkSourceStamp(const std::shared_ptr<::Agentmaster::SessionRegistry>& registry, const std::wstring& sourceId)
    {
        const auto source = registry ? registry->GetWithoutQueue(sourceId) : std::nullopt;
        std::wstring stamp = source ? std::to_wstring(static_cast<int>(source->state)) + (source->live ? L"+" : L"-") : std::wstring{ L"?" };
        const std::wstring path = ::Agentmaster::ResolveClaudeTranscriptPath(sourceId);
        WIN32_FILE_ATTRIBUTE_DATA file{};
        if (!path.empty() && ::GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &file))
        {
            stamp += L"|" + std::to_wstring(file.nFileSizeHigh) + L":" + std::to_wstring(file.nFileSizeLow) +
                     L"|" + std::to_wstring(file.ftLastWriteTime.dwHighDateTime) + L":" + std::to_wstring(file.ftLastWriteTime.dwLowDateTime);
        }
        return stamp;
    }

    // The label of a prompt in the queue: its first words on one line, as the /handover document's row has it.
    //   text    - the prompt.
    //   returns - at most 56 characters.
    //   throws  - std::bad_alloc.
    std::wstring QueueLabelOf(const std::wstring& text)
    {
        std::wstring label = text.substr(0, 56);
        std::replace(label.begin(), label.end(), L'\n', L' ');
        std::replace(label.begin(), label.end(), L'\r', L' ');
        return label;
    }
}

namespace winrt::TerminalApp::implementation
{
    // The fork dialog: its elements (built once) and the fork it is open for. See TerminalPage.h (_forkDialog).
    struct TerminalPage::ForkDialog
    {
        Primitives::Popup popup{ nullptr }; // Root()-parented; its child covers the whole window
        Grid layer{ nullptr }; // the dimmed window: it takes every press outside the card
        Border card{ nullptr };
        TextBlock heading{ nullptr }; // Fork “<title>”
        std::shared_ptr<AgentOpeningFields> fields; // MESSAGE and TITLE
        Grid modelRow{ nullptr };
        Panel modelPills{ nullptr };
        Grid presetRow{ nullptr };
        Panel presetPills{ nullptr };
        StackPanel questionPart{ nullptr }; // the question and its explanation; collapsed in the short form
        TextBlock question{ nullptr };
        StackPanel paragraphs{ nullptr }; // the explanation, one TextBlock per paragraph
        Grid answers{ nullptr }; // the button bar
        Button go{ nullptr }; // "Fork interrupted", or the short form's "Fork": the default (Enter)
        Button uninterrupted{ nullptr };
        Button cancel{ nullptr };

        ForkLaunchRequest request; // the fork it is open for; `model` is the lit pill
        std::optional<ForkTurnQuestion> asks; // the question about the source's turn; nullopt = the short form
        std::wstring stamp; // what `asks` was judged from (ForkSourceStamp)
        std::wstring folder; // where the fork will work
        std::wstring sourceTitle; // the source's title ("" = it has none)
        std::wstring automaticTitle; // the name the fork gets by itself
        std::wstring customModel; // the model typed into "Specify…"
        std::wstring pillsSignature; // the pills as last built
        winrt::weak_ref<Control> returnFocus{ nullptr }; // who had the keyboard before the dialog
        uint32_t opened{ 0 }; // counts the opens: a tick queued by an older one does nothing
        bool open{ false }; // between show and close; the keyboard guard reads it
        VirtualKey armedKey{ VirtualKey::None }; // the key that went down inside the dialog; its release answers
        ForkDialogAnswer armedAnswer{ ForkDialogAnswer::None };
    };

    // ===== where a launch goes ========================================================================================

    // See TerminalPage.h.
    std::optional<uint32_t> TerminalPage::_LaunchSlotFor(const LaunchPlace& place)
    {
        constexpr uint32_t kEnd = static_cast<uint32_t>(-1);
        uint32_t index = 0;
        if (const auto tab = place.besideTab.get(); tab && _tabs.IndexOf(tab, index))
        {
            return index + 1;
        }
        if (place.besideSession.empty())
        {
            return kEnd;
        }
        if (const auto it = _claudeTabs.find(place.besideSession); it != _claudeTabs.end())
        {
            if (const auto tab = it->second.get())
            {
                // Mapped, but not in the strip this very moment (being torn out): the user's launch must not be lost for it.
                return _tabs.IndexOf(tab, index) ? index + 1 : kEnd;
            }
        }
        // Not hosted here. Does ANY window host a tab of it? A live MANAGED session always has one: a launch makes it, a Close
        // archives the record (live = false), and a closing window archives its sessions — so it is another window's. A live ADOPTED
        // session (external) has a tab only once a window bound it to that window's own ConPTY, which gave it a stdin injector; one
        // that no window bound (a claude running outside Agentmaster) has none, and no window would answer. Nor does a Claude Code
        // background session that no tab shows (bgDetached).
        const auto info = _sessionRegistry ? _sessionRegistry->GetWithoutQueue(place.besideSession) : std::nullopt;
        if (info && info->live && !info->bgDetached && (!info->external || _sessionRegistry->HasInjector(place.besideSession)))
        {
            return std::nullopt;
        }
        return kEnd;
    }

    // See TerminalPage.h.
    void TerminalPage::_HandLaunchToHostingWindow(const LaunchPlace& place, const bool fork, const ::Agentmaster::DialogLaunch& launch)
    {
        ::Agentmaster::LogNav(std::wstring{ fork ? L"fork" : L"new-session" } + L" next to " + ::Agentmaster::ShortId(place.besideSession) + L" (" + place.origin + L") -> handed to the window that hosts its tab");
        // Every window gets it on its own UI thread and only the host acts (_RemoteSessionAction -> _SidePanelLaunchNextToTabHere).
        ::Agentmaster::RequestSessionActionInWindows(place.besideSession, fork ? kSidePanelForkNextAction : kSidePanelNewSessionNextAction, ::Agentmaster::EncodeDialogLaunch(launch), {});
    }

    // See TerminalPage.h.
    std::wstring TerminalPage::_LaunchNewSessionAt(const LaunchPlace& place, const ::Agentmaster::DialogLaunch& launch)
    {
        const auto slot = _LaunchSlotFor(place);
        if (!slot)
        {
            _HandLaunchToHostingWindow(place, /*fork*/ false, launch);
            return {};
        }
        const auto kind = ::Agentmaster::ParseLaunchKindToken(launch.kind);
        if (kind.kind == ::Agentmaster::LaunchKind::Shell)
        {
            // Over the Agent Manager page a shell shows: it has no card there to be selected by.
            _LauncherSpawnShell(launch.dir, kind.profileGuid, launch.shellName, place.origin, *slot); // never throws
            return {};
        }
        const auto run = [&]() -> std::wstring {
            // Restored to what it was, not cleared: a page launch (below) set it already.
            const bool previousBackground = _openClaudeTabInBackground;
            _openClaudeTabInBackground = previousBackground || place.background;
            auto restore = wil::scope_exit([this, previousBackground]() { _openClaudeTabInBackground = previousBackground; });
            if (kind.kind == ::Agentmaster::LaunchKind::Codex)
            {
                _SpawnCodexSession(winrt::hstring{ launch.dir }, winrt::hstring{}, *slot);
                return {}; // the seam returns no id: the launch records the tab itself (_NoteLaunchedSessionTab)
            }
            return _SpawnClaudeSession(winrt::hstring{ launch.dir }, winrt::hstring{}, *slot, winrt::hstring{ launch.model }, {}, launch.opening);
        };
        if (place.fromManagerPage)
        {
            return _LaunchFromManagerPage(place.origin + (kind.kind == ::Agentmaster::LaunchKind::Codex ? L" codex" : L""), run);
        }
        return run();
    }

    // See TerminalPage.h.
    void TerminalPage::_OpenNewSessionHere(const std::wstring& sessionId, LaunchPlace place) noexcept
    {
        try
        {
            // The folder the line's "Here" names — the session's EFFECTIVE working folder — and its kind, read now. An empty folder
            // goes through: the launch falls back to its default one.
            std::wstring dir;
            bool codex = false;
            if (const auto s = _sessionRegistry ? _sessionRegistry->GetWithoutQueue(sessionId) : std::nullopt)
            {
                dir = ::Agentmaster::EffectiveWorkingDir(_appSettings.tabColorMode, *s);
                codex = s->kind == ::Agentmaster::AgentKind::Codex;
            }
            if (codex)
            {
                // A Codex session starts another at once, as its line always did: it takes no model, no title and no first message.
                ::Agentmaster::DialogLaunch launch;
                launch.kind = ::Agentmaster::FormatLaunchKindToken({ ::Agentmaster::LaunchKind::Codex, {} });
                launch.dir = std::move(dir);
                _LaunchNewSessionAt(place, launch);
                return;
            }
            _LauncherOpenForMenu(dir, sessionId, std::move(place)); // never throws
        }
        catch (...)
        {
            // Rule #18. Recovery: nothing opened; the user can pick the line again.
            ::Agentmaster::AgentLogCaughtException(L"_OpenNewSessionHere");
        }
    }

    // ===== what is left once the session exists =======================================================================

    // See TerminalPage.h.
    std::wstring TerminalPage::_OpeningLaunchPrompt(const ::Agentmaster::SessionOpening& opening)
    {
        const bool rides = !opening.messageAfterTurn &&
                           ::Agentmaster::OpeningMessageRidesCommandLine(opening.message, ::Agentmaster::PsEscapedCost(opening.message), ::Agentmaster::kHandoverPromptEscapedBudget);
        return rides ? opening.message : std::wstring{};
    }

    // See TerminalPage.h.
    void TerminalPage::_FinishSessionOpening(const std::wstring& sessionId, const ::Agentmaster::SessionOpening& opening, const bool sent, const std::wstring& forkOf) noexcept
    {
        try
        {
            if (opening.Empty())
            {
                return; // a launch without a dialog
            }
            if (sessionId.empty())
            {
                // Refused (its own notice says why: no Claude Code, a preset without its key) or failed. The titles have nothing to
                // land on, and a typed message must not be lost: it stands in the dialog again at its next open.
                ::Agentmaster::CancelTitleSuggestions(opening.titleTicket); // noexcept
                const std::shared_ptr<AgentOpeningFields> fields = forkOf.empty() ? _launcherFields : (_forkDialog ? _forkDialog->fields : nullptr);
                if (fields)
                {
                    fields->PutBack(opening, forkOf);
                }
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[launch-rows] no tab opened: what was typed waits in the dialog (message " + std::to_wstring(opening.message.size()) + L" characters)\n");
                return;
            }
            if (!opening.message.empty() && !sent && _sessionRegistry)
            {
                // The /handover document's way (COMMANDS.md §5): a waiting prompt at the front of the session's queue — visible
                // there, saved with it, and sendable by hand — that the paste pump types in once the session is up.
                ::Agentmaster::QueuedPrompt prompt;
                prompt.id = ::Agentmaster::NewSessionId();
                prompt.label = QueueLabelOf(opening.message);
                prompt.text = opening.message;
                prompt.status = ::Agentmaster::PromptStatus::Pending;
                _sessionRegistry->Update(sessionId, [&](::Agentmaster::SessionInfo& s) { s.queue.insert(s.queue.begin(), prompt); });
                PendingHandoverInjection entry;
                entry.promptId = prompt.id;
                entry.armedMs = static_cast<int64_t>(::GetTickCount64());
                entry.firstMessage = true;
                entry.afterTurn = opening.messageAfterTurn;
                _pendingHandoverInjections[sessionId] = std::move(entry);
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[first-message] " + ::Agentmaster::ShortId(sessionId) + L" queued: " + std::to_wstring(opening.message.size()) + L" characters, typed in " +
                                                                (opening.messageAfterTurn ? L"after the turn it goes on with\n" : L"once the session is up\n"));
            }
            if (opening.titleTicket != 0)
            {
                // "Launch never waits for the AI": the titles come a moment later, and the best one lands on the tab, which pulses
                // until then. `from` is the title the record has now: any rename from here on wins.
                const auto s = _sessionRegistry ? _sessionRegistry->GetWithoutQueue(sessionId) : std::nullopt;
                ::Agentmaster::LandTitleSuggestionsOn(opening.titleTicket, sessionId, s ? s->title : opening.title, opening.titleTicketIsGuess); // noexcept
            }
            if (!opening.message.empty())
            {
                // The user sent something, so the session must run, also in a tab opened behind what is on screen (the Sessions page's
                // row menu): started in place one Low-priority tick later, after the launch's own work. A tab in front starts with its
                // first layout, and this finds it started.
                Dispatcher().RunAsync(CoreDispatcherPriority::Low, [weakThis = get_weak(), sessionId]() {
                    const auto self = weakThis.get();
                    if (!self)
                    {
                        return; // the window closed in between
                    }
                    try
                    {
                        if (self->_ActivateDormantSession(sessionId))
                        {
                            ::Agentmaster::LogNav(L"first-message " + ::Agentmaster::ShortId(sessionId) + L" started in place (its tab is not on screen)");
                        }
                    }
                    catch (...)
                    {
                        // The message waits in the session and goes when the user enters the tab.
                        ::Agentmaster::AgentLogCaughtException(L"_FinishSessionOpening (start in place)");
                    }
                });
            }
        }
        catch (...)
        {
            // Rule #18. The session runs either way; at worst its message or its title did not follow it, and the log says so.
            ::Agentmaster::AgentLogCaughtException(L"_FinishSessionOpening");
        }
    }

    // ===== the fork dialog ============================================================================================

    // See TerminalPage.h.
    bool TerminalPage::_ForkDialogIsOpen() const noexcept
    {
        return _forkDialog && _forkDialog->open;
    }

    // See TerminalPage.h.
    void TerminalPage::_OpenForkDialog(ForkLaunchRequest request)
    {
        // A tick later: the menu that asked hands the keyboard back to its target as it closes, and that must land before the dialog
        // takes it.
        Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weakThis = get_weak(), request = std::move(request)]() {
            if (const auto self = weakThis.get())
            {
                self->_ShowForkDialog(request); // never throws
            }
        });
    }

    // See TerminalPage.h.
    void TerminalPage::_ShowForkDialog(ForkLaunchRequest request) noexcept
    {
        try
        {
            if (_ForkDialogIsOpen())
            {
                _CloseForkDialog(L"another fork was asked for");
            }
            if (_SidePanelLaunchCardOpen())
            {
                _SidePanelCloseLaunchCard(L"fork dialog"); // the card must not stand over the dimmed window
            }
            _EnsureForkDialog();
            auto& d = *_forkDialog;
            d.request = std::move(request);
            d.stamp = ForkSourceStamp(_sessionRegistry, d.request.sourceId); // before the judgment: what moves while it reads is judged again at the answer
            d.asks = _ForkTurnQuestionFor(d.request.sourceId, d.request.dir, d.request.title); // never throws
            d.customModel.clear();
            d.armedKey = VirtualKey::None; // a key that went down before the open must not answer with its release
            d.armedAnswer = ForkDialogAnswer::None;

            // The fork's folder and names, exactly as its seam derives them (_ForkManagedSessionById, _ForkSessionFromDisk).
            const auto source = _sessionRegistry ? _sessionRegistry->GetWithoutQueue(d.request.sourceId) : std::nullopt;
            d.folder = (d.request.managed || d.request.dir.empty()) && source ? source->workingDir : d.request.dir;
            d.sourceTitle = !d.request.title.empty() ? d.request.title : (source ? source->title : std::wstring{});
            const std::wstring& named = d.request.managed ? d.sourceTitle : d.request.title;
            d.automaticTitle = ::Agentmaster::DeriveForkTitle(!named.empty() ? named : ::Agentmaster::DeriveSessionTitle(d.folder));

            const bool typedBack = d.fields->Open(d.automaticTitle, d.request.sourceId);
            _RenderForkDialogPills();
            _RenderForkDialog();
            _PlaceForkDialog(); // never throws
            d.returnFocus = AgentCaptureFocusReturn(Root().XamlRoot(), d.card, _tabView); // noexcept
            d.popup.IsOpen(true);
            d.open = true;
            const uint32_t opened = ++d.opened;
            const std::wstring id8 = ::Agentmaster::ShortId(d.request.sourceId);
            if (d.asks)
            {
                const auto& q = *d.asks;
                ::Agentmaster::LogNav(L"fork-question " + id8 + L" (" + d.request.place.origin + L"; " +
                                      (q.apiError ? (L"an API error: " + (q.errorKind.empty() ? std::wstring{ L"no kind" } : q.errorKind)) :
                                                    (q.userInterrupt ? std::wstring{ L"the user's interrupt" } : (q.sourceRunning ? std::wstring{ L"running" } : q.tailKind))) +
                                      (q.rerunTool.empty() ? std::wstring{} : (L"; re-runs " + q.rerunTool)) + L")");
            }
            else
            {
                ::Agentmaster::LogNav(L"fork-dialog " + id8 + L" (" + d.request.place.origin + L")" + (typedBack ? L" with the text typed before" : L""));
            }
            // The caret into the message box, one tick after the open. The rows stand in a ScrollViewer, and what stands in one
            // joins the live tree only at the ScrollViewer's first layout (its template is applied there). Before it the box refuses
            // the focus: Focus answers false and throws nothing, so the keyboard stayed with the terminal behind the dimmed window,
            // which went on taking what was typed, and an Escape meant for the dialog stopped that claude's turn. So the dialog is
            // laid out first: safe on a tick of its own, outside any layout pass (the launcher card's rule,
            // _SidePanelFinishLaunchCardOpen).
            Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weakThis = get_weak(), opened]() {
                const auto self = weakThis.get();
                const auto stillOpen = [&self, opened]() { return self && self->_ForkDialogIsOpen() && self->_forkDialog->opened == opened; };
                if (!stillOpen())
                {
                    return; // answered or replaced meanwhile
                }
                const auto dialog = self->_forkDialog; // held: a handler the layout runs could replace the member
                try
                {
                    dialog->layer.UpdateLayout();
                }
                catch (...)
                {
                    ::Agentmaster::AgentLogCaughtException(L"fork dialog: lay it out before the caret"); // Rule #18. The box may refuse then: the button below takes the keyboard
                }
                if (!stillOpen())
                {
                    return;
                }
                try
                {
                    const auto box = dialog->fields->MessageInput();
                    box.SelectionStart(static_cast<int32_t>(box.Text().size())); // behind text that came back
                    if (!box.Focus(FocusState::Programmatic))
                    {
                        // The keyboard must not stay with the terminal. The default answer stands outside the ScrollViewer, so it is
                        // in the tree whatever became of the rows: with the keyboard there, Enter and Escape still mean the dialog,
                        // and a letter goes nowhere instead of into a claude's input box.
                        const bool button = dialog->go.Focus(FocusState::Programmatic);
                        ::Agentmaster::AppendStateLog(L"hooks.log",
                                                      std::wstring{ L"[fork-dialog] the message box did not take the keyboard; " } +
                                                          (button ? L"the default answer has it" : L"nothing in the dialog has it") +
                                                          L" (window " + ::Agentmaster::ShortId(self->_windowId) + L")\n");
                    }
                }
                catch (...)
                {
                    ::Agentmaster::AgentLogCaughtException(L"fork dialog: focus the message"); // a click in the box focuses it
                }
            });
        }
        catch (...)
        {
            // Rule #18. A half-opened dialog would dim the window with nothing in it: close it. Recovery: no fork; the menu can be
            // used again.
            ::Agentmaster::AgentLogCaughtException(L"_ShowForkDialog");
            _CloseForkDialog(L"it could not be shown"); // never throws
            try
            {
                if (_forkDialog && _forkDialog->popup)
                {
                    _forkDialog->popup.IsOpen(false); // the throw may have come between the open and the flag
                }
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"_ShowForkDialog rollback");
            }
        }
    }

    // See TerminalPage.h.
    void TerminalPage::_EnsureForkDialog()
    {
        if (_forkDialog)
        {
            return;
        }
        const auto root = Root();
        const auto weakThis = get_weak();
        auto d = std::make_shared<ForkDialog>();

        // --- the rows (AgentLaunchRows.h) ---
        AgentOpeningFieldsHost host;
        host.fork = true;
        host.idStem = L"am.fork";
        host.dispatcher = winrt::Windows::System::DispatcherQueue::GetForCurrentThread();
        host.facts = [weakThis]() -> ::Agentmaster::TitleSuggestRequest {
            ::Agentmaster::TitleSuggestRequest facts;
            if (const auto self = weakThis.get(); self && self->_forkDialog)
            {
                const auto& dialog = *self->_forkDialog;
                facts.folder = dialog.folder;
                facts.automaticTitle = dialog.automaticTitle;
                facts.sourceId = dialog.request.sourceId;
                facts.sourceTitle = dialog.sourceTitle;
            }
            return facts;
        };
        host.autoTitles = [weakThis]() -> bool {
            const auto self = weakThis.get();
            return self && self->_appSettings.aiTitleOtherSessions; // read at call time, as the new-session card does
        };
        host.messageChanged = [weakThis]() {
            if (const auto self = weakThis.get(); self && self->_ForkDialogIsOpen())
            {
                self->_RenderForkDialog(); // each answer says what becomes of the message; the rows contain a throw
            }
        };
        d->fields = AgentOpeningFields::Create(std::move(host));

        const auto pillRow = [](const wchar_t* caption, Panel& pills, const wchar_t* automationId) {
            pills = AgentMakeWrapPanel();
            pills.HorizontalAlignment(HorizontalAlignment::Left);
            return AgentMakeLaunchRow(caption, 5, pills, automationId); // 5: level with the first pill line's text
        };
        d->modelRow = pillRow(L"MODEL", d->modelPills, L"am.fork.models");
        d->presetRow = pillRow(L"PRESET", d->presetPills, L"am.fork.presets");

        StackPanel rows{};
        rows.Spacing(kForkRowGapPx);
        rows.Margin(ThicknessHelper::FromLengths(0, 14, 0, 0));
        rows.Children().Append(d->fields->MessageRow());
        rows.Children().Append(d->fields->TitleRow());
        rows.Children().Append(d->modelRow);
        rows.Children().Append(d->presetRow);

        // --- the words ---
        d->heading = TextBlock{};
        d->heading.FontSize(20);
        d->heading.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
        d->heading.TextWrapping(TextWrapping::Wrap);
        d->heading.MaxLines(2);
        d->heading.TextTrimming(TextTrimming::CharacterEllipsis);
        AgentSetAutomationId(d->heading, L"am.fork.heading");
        // The question stands right above its explanation, under the rows (the user, 2026-12-25: "move Fork a session... to be above
        // the 'httpasm quic http/3' is in the middle o").
        d->question = TextBlock{};
        d->question.FontSize(17);
        d->question.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
        d->question.TextWrapping(TextWrapping::Wrap);
        AgentSetAutomationId(d->question, L"am.fork.question");
        d->paragraphs = StackPanel{};
        d->questionPart = StackPanel{};
        d->questionPart.Margin(ThicknessHelper::FromLengths(0, 18, 0, 0));
        d->questionPart.Children().Append(d->question);
        d->questionPart.Children().Append(d->paragraphs);

        StackPanel content{};
        content.Padding(ThicknessHelper::FromLengths(22, 18, 22, 18));
        content.Children().Append(d->heading);
        content.Children().Append(rows);
        content.Children().Append(d->questionPart);
        ScrollViewer scroll{}; // a window lower than the dialog scrolls the words and keeps the answers in sight
        scroll.HorizontalScrollMode(ScrollMode::Disabled);
        scroll.HorizontalScrollBarVisibility(ScrollBarVisibility::Disabled);
        scroll.VerticalScrollBarVisibility(ScrollBarVisibility::Auto);
        scroll.IsTabStop(false);
        scroll.Content(content);
        Border top{};
        top.Background(DialogPaint(0xFF, 0x2B, 0x2B, 0x2B));
        top.BorderBrush(DialogPaint(0xFF, 0x19, 0x19, 0x19));
        top.BorderThickness(ThicknessHelper::FromLengths(0, 0, 0, 1));
        top.Child(scroll);

        // --- the answers ---
        d->go = MakeAnswerButton(/*accent*/ true);
        d->uninterrupted = MakeAnswerButton(/*accent*/ false);
        d->uninterrupted.Content(winrt::box_value(L"Fork uninterrupted"));
        d->cancel = MakeAnswerButton(/*accent*/ false);
        d->cancel.Content(winrt::box_value(L"Cancel"));
        AgentSetAutomationId(d->go, L"am.fork.go");
        AgentSetAutomationId(d->uninterrupted, L"am.fork.uninterrupted");
        AgentSetAutomationId(d->cancel, L"am.fork.cancel");
        // A tick later in every case: a launch makes a tab, which must not happen inside a pointer or key handler.
        const auto answerSoon = [weakThis](ForkDialogAnswer answer) {
            if (const auto self = weakThis.get())
            {
                self->Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weakThis, answer]() {
                    if (const auto page = weakThis.get())
                    {
                        page->_AnswerForkDialog(answer); // never throws
                    }
                });
            }
        };
        const auto onClick = [answerSoon](const Button& button, ForkDialogAnswer answer) {
            button.Click([answerSoon, answer](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) { answerSoon(answer); });
        };
        onClick(d->go, ForkDialogAnswer::Interrupted);
        onClick(d->uninterrupted, ForkDialogAnswer::Uninterrupted);
        onClick(d->cancel, ForkDialogAnswer::Cancel);
        d->answers = Grid{};
        d->answers.Padding(ThicknessHelper::FromLengths(22, 16, 22, 16));
        d->answers.ColumnSpacing(8);
        d->answers.Children().Append(d->go);
        d->answers.Children().Append(d->uninterrupted);
        d->answers.Children().Append(d->cancel);

        Grid frame{};
        RowDefinition contentRow{};
        contentRow.Height(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
        RowDefinition answersRow{};
        answersRow.Height(GridLengthHelper::FromValueAndType(0, GridUnitType::Auto));
        frame.RowDefinitions().Append(contentRow);
        frame.RowDefinitions().Append(answersRow);
        frame.Children().Append(top);
        Grid::SetRow(d->answers, 1);
        frame.Children().Append(d->answers);

        // --- the card on the dimmed window ---
        d->card = Border{};
        d->card.Background(DialogPaint(0xFF, 0x20, 0x20, 0x20));
        d->card.BorderBrush(DialogPaint(0x73, 0x75, 0x75, 0x75));
        d->card.BorderThickness(ThicknessHelper::FromUniformLength(1));
        d->card.CornerRadius(CornerRadiusHelper::FromUniformRadius(8));
        d->card.HorizontalAlignment(HorizontalAlignment::Center);
        d->card.VerticalAlignment(VerticalAlignment::Center);
        d->card.TabFocusNavigation(KeyboardNavigationMode::Cycle); // Tab goes round inside it
        d->card.Child(frame);
        // No id on the card: a Border has no automation peer, so the dialog is found by its heading and its answers (am.fork.…).
        d->layer = Grid{};
        d->layer.RequestedTheme(ElementTheme::Dark);
        d->layer.Background(DialogPaint(0x6B, 0x00, 0x00, 0x00)); // 42 %, as today's dialog dims the window; painted, so it takes the presses
        d->layer.Children().Append(d->card);

        // Presses and the wheel end here: the window behind is not part of the question.
        d->layer.PointerPressed([](const winrt::Windows::Foundation::IInspectable&, const PointerRoutedEventArgs& e) { e.Handled(true); });
        d->layer.PointerWheelChanged([](const winrt::Windows::Foundation::IInspectable&, const PointerRoutedEventArgs& e) { e.Handled(true); });

        // THE KEYS, acted on at the key-UP (the AgentModelPrompt.h rule): closing the dialog gives the keyboard to a terminal, and
        // the rest of the keystroke — the CR of an Enter, the ESC of an Escape — must have gone to the dialog by then: claude would
        // submit its draft, or stop its turn. Enter is the default answer, from the boxes too (Shift+Enter there: a new line), or the
        // focused button's; Escape is Cancel. In the tunneling events, so the boxes and buttons never act on them first.
        d->layer.PreviewKeyDown([weakThis](const winrt::Windows::Foundation::IInspectable&, const KeyRoutedEventArgs& e) {
            const auto self = weakThis.get();
            if (!self || !self->_ForkDialogIsOpen())
            {
                return;
            }
            try
            {
                auto& dialog = *self->_forkDialog;
                dialog.armedKey = VirtualKey::None; // the next key-up must belong to the key that went down last
                dialog.armedAnswer = ForkDialogAnswer::None;
                const auto key = e.Key();
                if ((key != VirtualKey::Enter && key != VirtualKey::Escape) || (::GetKeyState(VK_CONTROL) & 0x8000) || (::GetKeyState(VK_MENU) & 0x8000))
                {
                    return;
                }
                auto answer = ForkDialogAnswer::Cancel;
                if (key == VirtualKey::Enter)
                {
                    const auto source = e.OriginalSource();
                    if (dialog.fields->IsInput(source) && (::GetKeyState(VK_SHIFT) & 0x8000))
                    {
                        return; // the box starts a new line
                    }
                    const void* const id = AgentPanelFocusDetail::Identity(source);
                    answer = id == AgentPanelFocusDetail::Identity(dialog.uninterrupted) ? ForkDialogAnswer::Uninterrupted :
                             id == AgentPanelFocusDetail::Identity(dialog.cancel)        ? ForkDialogAnswer::Cancel :
                                                                                           ForkDialogAnswer::Interrupted;
                }
                dialog.armedKey = key;
                dialog.armedAnswer = answer;
                e.Handled(true);
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"fork dialog: key-down"); // Rule #18. Recovery: the key does what the focused control does with it
            }
        });
        d->layer.PreviewKeyUp([weakThis, answerSoon](const winrt::Windows::Foundation::IInspectable&, const KeyRoutedEventArgs& e) {
            const auto self = weakThis.get();
            if (!self || !self->_ForkDialogIsOpen())
            {
                return;
            }
            try
            {
                auto& dialog = *self->_forkDialog;
                if (dialog.armedKey == VirtualKey::None || e.Key() != dialog.armedKey)
                {
                    return; // its key-down was not seen here: the Enter that picked the menu line, say
                }
                const auto answer = dialog.armedAnswer;
                dialog.armedKey = VirtualKey::None;
                dialog.armedAnswer = ForkDialogAnswer::None;
                e.Handled(true);
                answerSoon(answer);
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"fork dialog: key-up"); // Rule #18. Recovery: the dialog stays; the buttons work
            }
        });

        // THE KEYBOARD STAYS INSIDE while the dialog is up: a tab switch, a page refresh or a finished launch focuses a terminal, and
        // the next words of the message would be typed into that claude. Leaving the window, and the popups the dialog itself opens
        // (the model prompt, a box's right-click menu), are allowed.
        d->layer.LosingFocus([weakThis](const UIElement&, const LosingFocusEventArgs& e) {
            const auto self = weakThis.get();
            if (!self || !self->_ForkDialogIsOpen())
            {
                return;
            }
            try
            {
                const auto& dialog = *self->_forkDialog;
                const auto next = e.NewFocusedElement();
                if (!next || AgentIsUnderElement(next, dialog.layer) || InAnotherOpenPopup(next, self->Root().XamlRoot(), dialog.popup))
                {
                    return;
                }
                e.TryCancel();
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"fork dialog: keep the keyboard"); // Rule #18. Recovery: the focus moves on; a click brings it back
            }
        });

        // --- the popup ---
        d->popup = Primitives::Popup{};
        d->popup.Child(d->layer);
        d->popup.HorizontalAlignment(HorizontalAlignment::Left); // the offsets count from Root()'s corner
        d->popup.VerticalAlignment(VerticalAlignment::Top);
        Grid::SetRow(d->popup, 0);
        Grid::SetRowSpan(d->popup, 3);
        root.Children().Append(d->popup);
        root.SizeChanged([weakThis](const winrt::Windows::Foundation::IInspectable&, const SizeChangedEventArgs&) {
            const auto self = weakThis.get();
            if (!self || !self->_ForkDialogIsOpen())
            {
                return; // every open places it afresh
            }
            try
            {
                // On a tick of its own: SizeChanged is a layout pass, and moving a parented Popup inside one is the E_LAYOUTCYCLE
                // fail-fast.
                self->Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weakThis]() {
                    if (const auto page = weakThis.get(); page && page->_ForkDialogIsOpen())
                    {
                        page->_PlaceForkDialog(); // never throws
                    }
                });
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"fork dialog: follow the window"); // the window is closing
            }
        });
        _forkDialog = std::move(d);
    }

    // See TerminalPage.h.
    void TerminalPage::_PlaceForkDialog() noexcept
    {
        try
        {
            if (!_forkDialog)
            {
                return;
            }
            const auto& d = *_forkDialog;
            const auto root = Root();
            const auto xamlRoot = root.XamlRoot();
            if (!xamlRoot)
            {
                return; // out of the live tree: the window is going away
            }
            // The whole island, the title bar with the tabs included, as a ContentDialog dims it: Root() starts below that bar.
            const auto size = xamlRoot.Size();
            const auto origin = root.TransformToVisual(nullptr).TransformPoint({ 0.0f, 0.0f });
            // Written on a change only: every write of an offset or a size costs a layout pass.
            const auto set = [](double now, double wanted) { return !(std::abs(now - wanted) < 0.25); }; // true for an unset (NaN) size too
            if (set(d.popup.HorizontalOffset(), -origin.X))
            {
                d.popup.HorizontalOffset(-origin.X);
            }
            if (set(d.popup.VerticalOffset(), -origin.Y))
            {
                d.popup.VerticalOffset(-origin.Y);
            }
            if (set(d.layer.Width(), size.Width))
            {
                d.layer.Width(size.Width);
            }
            if (set(d.layer.Height(), size.Height))
            {
                d.layer.Height(size.Height);
            }
            const double width = std::max(kForkCardMinWidthPx, std::min(kForkCardWidthPx, size.Width - 2 * kForkCardEdgePx));
            if (set(d.card.Width(), width))
            {
                d.card.Width(width);
            }
            const double height = std::max(200.0, size.Height - 2 * kForkCardEdgePx);
            if (set(d.card.MaxHeight(), height))
            {
                d.card.MaxHeight(height);
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"fork dialog: place"); // Rule #18. Recovery: it keeps its place and size
        }
    }

    // See TerminalPage.h.
    void TerminalPage::_RenderForkDialog()
    {
        auto& d = *_forkDialog;
        d.heading.Text(winrt::hstring{ d.sourceTitle.empty() ? std::wstring{ L"Fork this session" } : L"Fork \x201C" + ::Agentmaster::AiTitle::TitleWithSlashBreaks(d.sourceTitle) + L"\x201D" });

        // The question's words, by its situation (HOOKS.md "Interrupted turns": A and D a turn that goes on, B an API error, C the
        // user's own interrupt), and by whether a first message is typed.
        std::wstring question;
        std::wstring body;
        if (d.asks)
        {
            const auto& q = *d.asks;
            const bool message = d.fields->HasMessage();
            const std::wstring title = ::Agentmaster::AiTitle::TitleWithSlashBreaks(q.title);
            if (q.apiError)
            {
                question = L"Fork a session whose turn stopped on an API error?";
                body = ::Agentmaster::ApiErrorTurnQuestionBody(true, title, q.errorText, q.resendsPrompt, q.autoContinue, q.autoContinueSource, q.asides, message);
            }
            else if (q.userInterrupt)
            {
                question = L"Fork a session you interrupted?";
                body = ::Agentmaster::ForkInterruptQuestionBody(title, q.duringToolUse, q.resendsPrompt, q.promptText, q.autoContinue, q.autoContinueSource, q.asides, message);
            }
            else
            {
                question = L"Fork a session in the middle of a turn?";
                body = ::Agentmaster::ForkTurnQuestionBody(title, q.resendsPrompt, q.rerunTool, q.sourceRunning, q.asides, message);
            }
        }
        d.questionPart.Visibility(d.asks ? Visibility::Visible : Visibility::Collapsed);
        d.question.Text(winrt::hstring{ question });

        // One TextBlock per paragraph, kept while their number stays the same: only the words follow what is typed.
        std::vector<std::wstring> paragraphs;
        for (size_t at = 0; at < body.size();)
        {
            const size_t end = std::min(body.find(L"\n\n", at), body.size());
            paragraphs.push_back(body.substr(at, end - at));
            at = end + 2;
        }
        const auto blocks = d.paragraphs.Children();
        while (blocks.Size() > paragraphs.size())
        {
            blocks.RemoveAtEnd();
        }
        while (blocks.Size() < paragraphs.size())
        {
            TextBlock block{};
            block.FontSize(kForkBodyFontPx);
            block.LineHeight(kForkBodyLineHeightPx);
            block.TextWrapping(TextWrapping::Wrap);
            block.Foreground(DialogPaint(0xFF, 0xF0, 0xF0, 0xF0));
            block.Margin(ThicknessHelper::FromLengths(0, kForkParagraphGapPx, 0, 0));
            blocks.Append(block);
        }
        for (uint32_t i = 0; i < blocks.Size(); ++i)
        {
            if (const auto block = blocks.GetAt(i).try_as<TextBlock>())
            {
                block.Text(winrt::hstring{ paragraphs[i] });
            }
        }

        // The answers: three with a question, two without, each as wide as the next.
        const uint32_t columns = d.asks ? 3 : 2;
        const auto definitions = d.answers.ColumnDefinitions();
        if (definitions.Size() != columns)
        {
            definitions.Clear();
            for (uint32_t i = 0; i < columns; ++i)
            {
                ColumnDefinition column{};
                column.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
                definitions.Append(column);
            }
            Grid::SetColumn(d.uninterrupted, d.asks ? 1 : 0);
            Grid::SetColumn(d.cancel, static_cast<int32_t>(columns) - 1);
        }
        d.go.Content(winrt::box_value(winrt::hstring{ d.asks ? L"Fork interrupted" : L"Fork" }));
        d.uninterrupted.Visibility(d.asks ? Visibility::Visible : Visibility::Collapsed);
    }

    // See TerminalPage.h.
    void TerminalPage::_RenderForkDialogPills()
    {
        auto& d = *_forkDialog;
        const auto weakThis = get_weak();
        // A pick counts at once (an Enter right after the click forks with it); the pills re-light a tick later, because the rebuild
        // replaces the very pill whose click is running.
        const auto pick = [weakThis](const std::wstring& target) {
            const auto self = weakThis.get();
            if (!self || !self->_ForkDialogIsOpen())
            {
                return;
            }
            try
            {
                self->_forkDialog->request.model = target;
                self->Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weakThis]() {
                    const auto page = weakThis.get();
                    if (!page || !page->_ForkDialogIsOpen())
                    {
                        return;
                    }
                    try
                    {
                        page->_RenderForkDialogPills();
                    }
                    catch (...)
                    {
                        page->_forkDialog->pillsSignature.clear(); // the next open builds them again
                        ::Agentmaster::AgentLogCaughtException(L"fork dialog: light the picked model");
                    }
                });
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"fork dialog: pick a model"); // Rule #18. Recovery: the fork keeps the model picked before
            }
        };
        AgentTargetPillsSpec spec;
        spec.idStem = L"am.fork";
        spec.launchModels = _appSettings.launchModels;
        spec.target = d.request.model;
        spec.customModel = d.customModel;
        spec.defaultTip = L"No model or preset pick: the fork runs on what its source runs on.";
        spec.pick = pick;
        spec.specify = [weakThis, pick]() {
            const auto self = weakThis.get();
            if (!self)
            {
                return;
            }
            try
            {
                if (const auto opener = self->_ModelSpecifyOpener())
                {
                    opener([weakThis, pick](winrt::hstring model) {
                        const auto page = weakThis.get();
                        if (page && page->_ForkDialogIsOpen() && !model.empty())
                        {
                            page->_forkDialog->customModel = std::wstring{ model };
                            pick(std::wstring{ model });
                        }
                    });
                }
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"fork dialog: Specify\x2026"); // Rule #18. Recovery: nothing picked
            }
        };
        spec.addPresets = [weakThis]() {
            if (const auto self = weakThis.get())
            {
                self->_PromptAddPresets(); // contains its own failures
            }
        };
        std::wstring signature = AgentTargetPillsSignature(spec);
        if (signature == d.pillsSignature)
        {
            return;
        }
        AgentFillTargetPills(d.modelPills, d.presetPills, spec);
        d.presetRow.Visibility(d.presetPills.Children().Size() > 0 ? Visibility::Visible : Visibility::Collapsed);
        d.pillsSignature = std::move(signature); // last: a build that threw is made again
    }

    // See TerminalPage.h.
    void TerminalPage::_AnswerForkDialog(ForkDialogAnswer answer) noexcept
    {
        try
        {
            if (!_ForkDialogIsOpen() || answer == ForkDialogAnswer::None)
            {
                return; // a second click on an answer that ran already
            }
            auto& d = *_forkDialog;
            const std::wstring id8 = ::Agentmaster::ShortId(d.request.sourceId);
            if (answer == ForkDialogAnswer::Cancel)
            {
                ::Agentmaster::LogNav(L"fork-answer " + id8 + L" -> cancelled (no fork)");
                _CloseForkDialog(L"cancelled");
                return;
            }

            // The source may have moved on while the dialog stood open: a finished turn leaves nothing to interrupt, and a new one must
            // be asked about before two sessions run it side by side.
            if (std::wstring stamp = ForkSourceStamp(_sessionRegistry, d.request.sourceId); stamp != d.stamp)
            {
                const bool asked = d.asks.has_value();
                d.asks = _ForkTurnQuestionFor(d.request.sourceId, d.request.dir, d.request.title);
                d.stamp = std::move(stamp);
                if (d.asks && !asked)
                {
                    ::Agentmaster::LogNav(L"fork-question " + id8 + L" (it came up while the dialog was open)");
                    _RenderForkDialog();
                    return;
                }
            }

            // The answers, per situation:
            //   A (the fork would continue by itself): interrupted = the stop watch (Interrupted); uninterrupted = nothing.
            //   B (an API error): both take the error back in the source's file; interrupted adds the stop watch, so the fork's
            //     branch ends in a regular interrupt instead of the error (TakeBackAndInterrupt); uninterrupted lets it run.
            //   C (the user's interrupt): interrupted = a plain fork (the interrupt is regular already); uninterrupted = the
            //     interrupt taken back (TakeBackAndContinue).
            //   D (a hidden cut-off turn, asked in A's words): both take back what hides it in the source's file, as B, because
            //     the fork reads that file once, at its start.
            const bool interrupted = answer == ForkDialogAnswer::Interrupted;
            auto choice = ::Agentmaster::ForkTurnChoice::Uninterrupted; // also: nothing to ask about
            if (d.asks && (d.asks->apiError || d.asks->buriedTurn))
            {
                choice = interrupted ? ::Agentmaster::ForkTurnChoice::TakeBackAndInterrupt : ::Agentmaster::ForkTurnChoice::TakeBackAndContinue;
            }
            else if (d.asks && d.asks->userInterrupt)
            {
                choice = interrupted ? ::Agentmaster::ForkTurnChoice::Uninterrupted : ::Agentmaster::ForkTurnChoice::TakeBackAndContinue;
            }
            else if (d.asks)
            {
                choice = interrupted ? ::Agentmaster::ForkTurnChoice::Interrupted : ::Agentmaster::ForkTurnChoice::Uninterrupted;
            }
            ::Agentmaster::LogNav(L"fork-answer " + id8 + L" -> " + (!d.asks ? L"fork (" : interrupted ? L"fork interrupted (" : L"fork uninterrupted (") + ::Agentmaster::ForkTurnChoiceName(choice) + L")");
            ForkLaunchRequest request = d.request;
            request.opening = d.fields->Take(); // the title and the message, BEFORE the close drops them
            request.opening.messageAfterTurn = !request.opening.message.empty() &&
                                               ::Agentmaster::ForkMessageWaitsForTurn(d.asks.has_value(), d.asks && d.asks->userInterrupt, d.asks ? d.asks->autoContinue : ::Agentmaster::AutoContinueAtRestart::On, choice);
            _CloseForkDialog(L"forked"); // first: a fork that opens in front takes the keyboard after it
            _LaunchForkRequest(request, choice);
        }
        catch (...)
        {
            // Rule #18. Recovery: before the close the dialog stays and can be answered again; after it the fork's own seams logged how
            // far they came.
            ::Agentmaster::AgentLogCaughtException(L"_AnswerForkDialog");
        }
    }

    // See TerminalPage.h.
    void TerminalPage::_CloseForkDialog(std::wstring_view reason) noexcept
    {
        if (!_ForkDialogIsOpen())
        {
            return;
        }
        auto& d = *_forkDialog;
        d.open = false; // FIRST: the keyboard may leave from here on, and the close moves it at once
        d.armedKey = VirtualKey::None;
        d.armedAnswer = ForkDialogAnswer::None;
        // Escape, Cancel and an answer are the user's word that what was typed is done with; any other close is not, and the next
        // fork of the same session shows it again.
        d.fields->Close(/*keepTyped*/ reason != L"cancelled" && reason != L"forked"); // noexcept
        bool heldKeyboard = false;
        try
        {
            AgentCloseTipsIn(d.card); // a tooltip still waiting would open over whatever comes next
            heldKeyboard = AgentPanelHoldsKeyboard(Root().XamlRoot(), d.layer); // asked before the close: the answer is lost after it
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_CloseForkDialog: tooltips and keyboard"); // the close goes on
        }
        try
        {
            d.popup.IsOpen(false);
            ::Agentmaster::LogNav(L"fork-dialog close (" + std::wstring{ reason } + L") " + ::Agentmaster::ShortId(d.request.sourceId));
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_CloseForkDialog"); // Rule #18. A popup that refuses to close is a window going away
        }
        if (heldKeyboard)
        {
            _ReturnKeyboardAfterPanel(d.returnFocus, L"the fork dialog"); // noexcept
        }
        d.returnFocus = nullptr; // the next open captures its own
    }

    // See TerminalPage.h.
    void TerminalPage::_ShutdownForkDialog() noexcept
    {
        if (_forkDialog)
        {
            _forkDialog->open = false; // its handlers are inert from here on
            if (_forkDialog->fields)
            {
                _forkDialog->fields->Shutdown(); // noexcept
            }
        }
    }
}
