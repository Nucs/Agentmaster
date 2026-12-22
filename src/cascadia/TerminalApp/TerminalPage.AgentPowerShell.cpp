// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — THE POWERSHELL 7 GATE (doc/agentmaster/POWERSHELL7.md §2): TerminalPage's half.
//
// Every managed session runs inside PowerShell 7 (BuildPwshHostedCommandline), and no session starts without one. The owner's
// picks (POWERSHELL7.md §0):
//   * THE FIRST START WITHOUT IT ASKS ONCE, with an Install button that downloads Microsoft's own installer and runs it silently
//     while the dialog shows how far it is. "Not now" is not asked again at a start; Settings keeps the install.
//   * NO SESSION STARTS UNTIL IT IS THERE. A start made by hand asks (every time: it cannot happen otherwise) and goes on by
//     itself when the install is done. What would start by itself waits: a reopened window's focused tab (the Agent Manager page
//     shows meanwhile) and the restore wake's busy tabs. The phone and the automatic restart are refused with the reason.
//
// The gate sits in front of the missing-folder gate (_FolderGatePasses asks it first), which every start already passes.
//
// Its state is TU-local: every window shares the one UI thread, one install serves them all, and a question is asked once.

#include "pch.h"
#include "TerminalPage.h"

#include "AgentCatchLog.h" // AgentLogCaughtException (Rule #18)
#include "AgentManagerContent.h" // RefreshPowerShell7Row: this window's Settings, when they are open
#include "AgentMaster/ClaudeSpawn.h" // AppendStateLog, LogNav, ShortId, PowerShell7Found
#include "AgentMaster/Engine.h" // EnsurePowerShell7Available, PowerShell7Available, RefreshPowerShell7, PowerShell7MissingText
#include "AgentMaster/Persistence.h" // LoadAppSettings / SaveAppSettings: "Not now" is remembered
#include "AgentMaster/PowerShell7Install.h" // the installer this file is the face of

#include <algorithm>
#include <map>

using namespace winrt;
using namespace winrt::Windows::UI::Core; // CoreDispatcher, CoreDispatcherPriority
using namespace winrt::Windows::UI::Xaml;
using namespace winrt::Windows::UI::Xaml::Controls;
using namespace winrt::Windows::UI::Xaml::Media;

using ::Agentmaster::PowerShell7InstallStep;

namespace
{
    /// <summary>What waits for PowerShell 7, run once when it is there. The key keeps ONE of a kind: "start" is the last session the
    /// user tried to start (they want that one, not every try before it), the others name a window. UI thread.</summary>
    std::map<std::wstring, std::function<void()>> g_powerShellWaiters;

    /// <summary>The key of the last start made by hand. Runs after every other waiter, so its tab ends up in front.</summary>
    constexpr const wchar_t* kHeldStartKey = L"~start"; // '~' sorts behind every letter

    /// <summary>Repaints the open question, or closes it when `close` is true; empty while none is open. UI thread.</summary>
    std::function<void(bool close)> g_refreshPowerShellDialog;

    /// <summary>The window whose dialog was hidden over a running install: a failure is shown there, or the user, who was told it goes
    /// on, would never hear of it. UI thread.</summary>
    winrt::weak_ref<winrt::TerminalApp::implementation::TerminalPage> g_powerShellHiddenIn;

    /// <summary>Whether the question is open in some window. UI thread.</summary>
    bool g_powerShellDialogUp = false;

    /// <summary>The window it is open in: it comes to the front when a start in another window needs the same answer. UI thread.</summary>
    winrt::weak_ref<winrt::TerminalApp::implementation::TerminalPage> g_powerShellDialogIn;

    /// <summary>Whether this run asked at its start already (one window asks for all). UI thread.</summary>
    bool g_powerShellAskedAtStart = false;

    /// <summary>
    /// Runs everything that waited, on the next tick: the caller may stand inside a selection change or a menu's click. Each
    /// waiter is contained, so a tab that cannot start does not hold up the others.
    /// </summary>
    /// <param name="dispatcher">Any window's dispatcher (they share one thread).</param>
    /// <exception cref="winrt::hresult_error">If the tick cannot be queued.</exception>
    void RunPowerShellWaiters(const CoreDispatcher& dispatcher)
    {
        if (g_powerShellWaiters.empty())
        {
            return;
        }
        dispatcher.RunAsync(CoreDispatcherPriority::Normal, []() {
            auto waiters = std::exchange(g_powerShellWaiters, {}); // a waiter may be held again, and then it registers anew
            for (const auto& [key, go] : waiters)
            {
                try
                {
                    go();
                }
                catch (...)
                {
                    ::Agentmaster::AgentLogCaughtException(L"a start that waited for PowerShell 7"); // Rule #18: the next one still runs
                }
            }
        });
    }

    /// <summary>One wrapping text line of the dialog.</summary>
    /// <param name="size">The font size.</param>
    /// <param name="opacity">1 for the message, less for the small print.</param>
    /// <returns>The empty line.</returns>
    TextBlock DialogLine(double size, double opacity)
    {
        TextBlock line{};
        line.TextWrapping(TextWrapping::Wrap);
        line.FontSize(size);
        line.Opacity(opacity);
        return line;
    }
}

namespace winrt::TerminalApp::implementation
{
    bool TerminalPage::_PowerShellReady()
    {
        const bool before = ::Agentmaster::PowerShell7Available();
        const bool now = ::Agentmaster::EnsurePowerShell7Available();
        if (now && !before)
        {
            _PowerShellArrived();
        }
        return now;
    }

    void TerminalPage::_PowerShellArrived() noexcept
    {
        try
        {
            RunPowerShellWaiters(Dispatcher());
            if (const auto content = _agentManagerContent.get())
            {
                winrt::get_self<AgentManagerContent>(content)->RefreshPowerShell7Row();
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: what waited starts at the user's next click; the gate lets it pass now.
            ::Agentmaster::AgentLogCaughtException(L"_PowerShellArrived");
        }
    }

    void TerminalPage::_PowerShellPathChanged(const std::wstring& path) noexcept
    {
        try
        {
            const bool before = ::Agentmaster::PowerShell7Available();
            if (!::Agentmaster::RefreshPowerShell7(path).exe.empty() && !before)
            {
                _PowerShellArrived();
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_PowerShellPathChanged"); // Rule #18. Recovery: the gate looks again at the next start
        }
    }

    bool TerminalPage::_PowerShellGatePasses(const std::wstring& what, std::function<void()> go, const std::wstring& key)
    {
        try
        {
            if (_PowerShellReady())
            {
                return true;
            }
            // A start nobody at the PC asked for never opens a dialog there (the missing-folder gate's rule).
            if (_remoteLaunchInFlight)
            {
                _NoteRemoteLaunchRefusal(::Agentmaster::RemoteLaunchResult::Failed, ::Agentmaster::PowerShell7MissingText());
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[pwsh7] " + what + L" from Telegram refused: no PowerShell 7\n");
                return false;
            }
            if (_connectionLostRestartInFlight)
            {
                _connectionLostRestartRefusal = L"PowerShell 7 isn't installed on this PC";
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[pwsh7] automatic restart refused: no PowerShell 7\n");
                return false;
            }
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[pwsh7] " + what + L" held: no PowerShell 7 - asking\n");
            g_powerShellWaiters[key.empty() ? std::wstring{ kHeldStartKey } : key] = std::move(go);
            // On the next tick, never from inside the start's own call: the doors sit in event handlers, where a dialog's wait must
            // not begin.
            Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak()]() {
                if (const auto self = weak.get())
                {
                    self->_PowerShellAsk(false);
                }
            });
            return false;
        }
        catch (...)
        {
            // Rule #18. Recovery: the start goes on, and without PowerShell its tab says that pwsh.exe was not found.
            ::Agentmaster::AgentLogCaughtException(L"_PowerShellGatePasses");
            return true;
        }
    }

    bool TerminalPage::_PowerShellRestoreFocusWaits(const winrt::TerminalApp::Tab& tab)
    {
        try
        {
            if (!tab || _PowerShellReady())
            {
                return false;
            }
            const auto sessionId = _ClaudeSessionForTab(tab);
            if (sessionId.empty())
            {
                return false; // a shell of the user's own: it starts what its profile says
            }
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[pwsh7] " + ::Agentmaster::ShortId(sessionId) + L" (the focused tab of a reopened window) waits for PowerShell 7\n");
            g_powerShellWaiters[L"focus " + std::wstring{ _windowId }] = [weak = get_weak(), sessionId]() {
                const auto self = weak.get();
                if (!self || !self->_managerPageVisible)
                {
                    return; // the window is gone, or the user went to another tab in the meantime
                }
                const auto it = self->_claudeTabs.find(sessionId);
                const auto waiting = it == self->_claudeTabs.end() ? nullptr : it->second.get();
                if (const auto item = waiting ? waiting.TabViewItem() : nullptr)
                {
                    self->_tabView.SelectedItem(item); // entering it starts it
                }
            };
            return true;
        }
        catch (...)
        {
            // Rule #18. Recovery: the reopen selects its focused tab as it always did.
            ::Agentmaster::AgentLogCaughtException(L"_PowerShellRestoreFocusWaits");
            return false;
        }
    }

    winrt::fire_and_forget TerminalPage::_PowerShellAskAtStart()
    {
        // Terminate-net: an exception escaping a fire_and_forget is std::terminate, for every window.
        try
        {
            if (g_powerShellAskedAtStart || ::Agentmaster::PowerShell7Available() || !_appSettings.powerShell7AskAtStart)
            {
                co_return;
            }
            const auto weak = get_weak();
            const auto dispatcher = Dispatcher();
            // Each reopened window comes here. The one the user looks at asks; when none is in front (Agentmaster started behind
            // another program), one asks anyway after nine seconds. The first wait also lets the window finish drawing.
            for (int round = 0; round < 6; ++round)
            {
                co_await winrt::resume_after(std::chrono::milliseconds{ 1500 });
                co_await wil::resume_foreground(dispatcher);
                const auto self = weak.get();
                if (!self || g_powerShellAskedAtStart || g_powerShellDialogUp || self->_PowerShellReady()) // its installer may have been at work at the start
                {
                    co_return;
                }
                if (round == 5 || (self->_hostingHwnd && ::GetForegroundWindow() == *self->_hostingHwnd))
                {
                    g_powerShellAskedAtStart = true;
                    self->_PowerShellAsk(true);
                    co_return;
                }
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_PowerShellAskAtStart"); // Rule #18. Recovery: the first start asks
        }
    }

    winrt::fire_and_forget TerminalPage::_PowerShellAsk(bool atStart)
    {
        if (g_powerShellDialogUp)
        {
            // Open already, and a start held meanwhile waits for the same answer: its words name that start now. In another window
            // it comes to the front, or the click made here would seem to do nothing.
            if (g_refreshPowerShellDialog)
            {
                g_refreshPowerShellDialog(false);
            }
            if (const auto shown = g_powerShellDialogIn.get(); shown && shown->_hostingHwnd && ::GetForegroundWindow() != *shown->_hostingHwnd)
            {
                shown->SummonWindowRequested.raise(*shown, nullptr);
            }
            co_return;
        }
        if (::Agentmaster::PowerShell7Available())
        {
            co_return; // answered by now
        }
        const auto presenter{ _dialogPresenter.get() };
        if (!presenter)
        {
            co_return; // a window still starting has nowhere to show it; the next start asks
        }
        const auto weak = get_weak();
        g_powerShellDialogUp = true;
        g_powerShellDialogIn = weak;
        // Every way out: without this no window could ever ask again.
        const auto closed = wil::scope_exit([]() noexcept {
            g_powerShellDialogUp = false;
            g_refreshPowerShellDialog = nullptr;
        });
        // Terminate-net: an exception escaping a fire_and_forget is std::terminate, for every window.
        try
        {
            auto& installer = ::Agentmaster::SharedPowerShell7Installer();
            _PowerShellListenToInstaller();
            if (installer.State().step == PowerShell7InstallStep::Done)
            {
                installer.Forget(); // an install of earlier in this run, whose PowerShell is gone again: ask anew
            }

            StackPanel body{};
            body.Spacing(10);
            // One width for all four faces: a dialog is as wide as its content, and would jump with every line of progress. 490 is
            // what it has room for at most (548 with its padding); a narrow window leaves less.
            const auto island = XamlRoot();
            body.Width(std::clamp(island ? island.Size().Width - 80.0 : 490.0, 200.0, 490.0));
            const auto lead = DialogLine(14, 1.0);
            // The app's only indeterminate bar, up for half a minute at most. A looping XAML animation costs every window a frame
            // walk (RENDERING.md), which is why nothing that stays may use one.
            ProgressBar bar{};
            bar.Maximum(100);
            const auto detail = DialogLine(12, 0.75);
            const auto noRights = DialogLine(12, 0.75);
            noRights.Text(L"No administrator rights on this PC? Microsoft's ZIP works without them: unpack it, then name its pwsh.exe in Settings \x25B8 Claude \x25B8 PowerShell 7.");
            body.Children().Append(lead);
            body.Children().Append(bar);
            body.Children().Append(detail);
            body.Children().Append(noRights);

            ContentDialog dialog;
            dialog.Tag(winrt::box_value(L"agentmaster-dark")); // Agentmaster: force dark (Agent Manager UI) — see TerminalWindow::ShowDialog
            if (atStart)
            {
                // This one opens by itself, so an Enter or a Space meant for something else must not begin a download. A dialog gives
                // the keyboard to the first thing in its content that takes it, and else to its first button: so the text takes it.
                UserControl text{};
                text.IsTabStop(true);
                text.Content(body);
                dialog.Content(text);
            }
            else
            {
                dialog.Content(body);
            }

            // One dialog, four faces: the question, the running install, a failure, the good end. It holds the dialog weakly: a
            // dialog that owns a function that owns the dialog is never freed.
            g_refreshPowerShellDialog = [weakDialog = winrt::make_weak(dialog), lead, bar, detail, noRights, atStart](bool close) {
                const auto open = weakDialog.get();
                if (!open)
                {
                    return;
                }
                if (close)
                {
                    open.Hide(); // the session that waited starts now, and the dialog would stand in front of it
                    return;
                }
                const auto state = ::Agentmaster::SharedPowerShell7Installer().State();
                const auto show = [](const UIElement& element, bool visible) { element.Visibility(visible ? Visibility::Visible : Visibility::Collapsed); };
                const auto face = [&open](std::wstring_view title, std::wstring_view primary, std::wstring_view secondary, std::wstring_view last) {
                    open.Title(winrt::box_value(winrt::hstring{ title }));
                    open.PrimaryButtonText(winrt::hstring{ primary });
                    open.SecondaryButtonText(winrt::hstring{ secondary });
                    open.CloseButtonText(winrt::hstring{ last });
                };
                show(bar, state.Running());
                show(noRights, !state.Running() && state.step != PowerShell7InstallStep::Done);
                show(detail, true);
                if (state.Running())
                {
                    const bool cancellable = state.step == PowerShell7InstallStep::LookingUp || state.step == PowerShell7InstallStep::Downloading;
                    face(L"Installing PowerShell 7", L"", cancellable ? L"Cancel" : L"", L"Hide");
                    lead.Text(winrt::hstring{ ::Agentmaster::PowerShell7ProgressText(state) });
                    const double percent = ::Agentmaster::PowerShell7ProgressPercent(state);
                    bar.IsIndeterminate(percent < 0 && state.step != PowerShell7InstallStep::Approval); // nothing moves while the user is asked
                    bar.Value(percent < 0 ? 0 : percent);
                    detail.Text(L"Hide closes this dialog; the installation goes on.");
                }
                else if (state.step == PowerShell7InstallStep::Failed)
                {
                    face(L"PowerShell 7 wasn't installed", L"Try again", L"Microsoft's guide", L"Close");
                    lead.Text(winrt::hstring{ state.problem });
                    detail.Text(L"No session can start without it.");
                }
                else if (state.step == PowerShell7InstallStep::Done)
                {
                    face(L"PowerShell 7 is ready", L"", L"", L"OK");
                    lead.Text(winrt::hstring{ ::Agentmaster::PowerShell7ProgressText(state) + L" Sessions can start now." });
                    detail.Text(winrt::hstring{ state.exe });
                }
                else
                {
                    // Opened by a start, that start is what the user waits for; at the app's start and from Settings there is none.
                    const bool held = g_powerShellWaiters.count(kHeldStartKey) != 0;
                    face(held ? L"PowerShell 7 is needed to start a session" : L"PowerShell 7 isn't installed", L"Install PowerShell 7", L"", atStart ? L"Not now" : L"Cancel");
                    lead.Text(held ? L"Sessions run inside PowerShell 7, and this PC doesn't have it. The one you started goes on by itself when it is installed." :
                                     L"Agentmaster runs every session inside PowerShell 7, and this PC doesn't have it. Until it is installed, no session can start.");
                    detail.Text(L"Install downloads Microsoft's own installer (about 115 MB) from Microsoft's GitHub, checks Microsoft's signature and installs it without further questions. Windows asks once for administrator rights.");
                }
            };
            g_refreshPowerShellDialog(false);
            dialog.DefaultButton(atStart ? ContentDialogButton::None : ContentDialogButton::Primary); // a default button answers Enter wherever the keyboard is

            // The two left buttons work inside the dialog, which stays: Cancel(true) keeps ContentDialog from closing on a click.
            const HWND owner = _hostingHwnd.value_or(nullptr);
            dialog.PrimaryButtonClick([owner](const ContentDialog&, const ContentDialogButtonClickEventArgs& args) {
                args.Cancel(true);
                ::Agentmaster::LogNav(L"pwsh7 install clicked");
                ::Agentmaster::SharedPowerShell7Installer().Start(owner);
            });
            dialog.SecondaryButtonClick([](const ContentDialog&, const ContentDialogButtonClickEventArgs& args) {
                args.Cancel(true);
                auto& shared = ::Agentmaster::SharedPowerShell7Installer();
                if (shared.State().Running())
                {
                    ::Agentmaster::LogNav(L"pwsh7 install cancel clicked");
                    shared.Cancel();
                    return;
                }
                try
                {
                    winrt::Windows::System::Launcher::LaunchUriAsync(winrt::Windows::Foundation::Uri{ winrt::hstring{ ::Agentmaster::kPowerShell7HelpUrl } });
                }
                catch (...)
                {
                    ::Agentmaster::AgentLogCaughtException(L"_PowerShellAsk: opening Microsoft's guide"); // Rule #18: the dialog stays
                }
            });

            // A PowerShell installed by other means while the question is open (winget in another window) answers it.
            DispatcherTimer look{};
            look.Interval(std::chrono::seconds{ 2 });
            look.Tick([weak, weakDialog = winrt::make_weak(dialog)](const auto&, const auto&) {
                try
                {
                    const auto self = weak.get();
                    const auto open = weakDialog.get();
                    // Idle or failed only: a running install reports by itself, and the good end is the user's to close.
                    const auto step = ::Agentmaster::SharedPowerShell7Installer().State().step;
                    if (self && open && (step == PowerShell7InstallStep::Idle || step == PowerShell7InstallStep::Failed) && self->_PowerShellReady())
                    {
                        open.Hide();
                    }
                }
                catch (...)
                {
                    ::Agentmaster::AgentLogCaughtException(L"_PowerShellAsk: looking for PowerShell 7"); // Rule #18. Recovery: the next tick looks again
                }
            });
            const auto stopLooking = wil::scope_exit([look]() noexcept {
                try
                {
                    look.Stop();
                }
                catch (...)
                {
                    ::Agentmaster::AgentLogCaughtException(L"_PowerShellAsk: stopping its timer"); // Rule #18: a tick without a dialog does nothing
                }
            });
            look.Start();

            ::Agentmaster::LogNav(std::wstring{ L"pwsh7 ask" } + (atStart ? L" (at start)" : L" (a start)"));
            const auto notNow = std::make_shared<bool>(false);
            dialog.CloseButtonClick([notNow](const ContentDialog&, const ContentDialogButtonClickEventArgs&) {
                // Only the question's own answer counts: Hide, Close after a failure and OK leave a state that is not Idle, and
                // another dialog that takes this one's place clicks nothing.
                *notNow = ::Agentmaster::SharedPowerShell7Installer().State().step == PowerShell7InstallStep::Idle;
            });
            co_await presenter.ShowDialog(dialog);

            const auto self = weak.get(); // ShowDialog awaited: the window may be gone
            const auto state = installer.State();
            if (state.Running())
            {
                ::Agentmaster::LogNav(L"pwsh7 ask hidden (the install goes on)");
                g_powerShellHiddenIn = weak;
                co_return; // what waits keeps waiting, and starts when it is done
            }
            if (::Agentmaster::PowerShell7Available())
            {
                if (const auto content = self ? self->_agentManagerContent.get() : nullptr)
                {
                    winrt::get_self<AgentManagerContent>(content)->RefreshPowerShell7Row(); // the Settings it may have been opened from
                }
            }
            else
            {
                // Turned down, or failed: the start asked for is dropped, like any cancelled one. A reopened window's focused tab
                // and the busy tabs keep waiting: nobody turned those down.
                g_powerShellWaiters.erase(kHeldStartKey);
                ::Agentmaster::LogNav(std::wstring{ L"pwsh7 ask closed (" } + (*notNow ? L"not now" : L"no answer") + L")");
                if (*notNow && atStart && self)
                {
                    self->_PowerShellRememberNotNow();
                }
            }
            installer.Forget(); // a failure's words and its 113 MB file go with the dialog
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_PowerShellAsk"); // Rule #18. Recovery: the next start asks again
        }
    }

    void TerminalPage::_PowerShellListenToInstaller()
    {
        // Once per process, for good: the install outlives the dialog, and the window it was started from may close.
        static const uint64_t token = [this]() {
            const auto dispatcher = Dispatcher(); // the one UI thread every window shares
            return ::Agentmaster::SharedPowerShell7Installer().AddListener([dispatcher]() {
                // On the installer's thread: only hop over.
                dispatcher.RunAsync(CoreDispatcherPriority::Normal, [dispatcher]() {
                    try
                    {
                        const auto step = ::Agentmaster::SharedPowerShell7Installer().State().step;
                        bool starts = false;
                        if (step == PowerShell7InstallStep::Done && ::Agentmaster::EnsurePowerShell7Available(true))
                        {
                            starts = g_powerShellWaiters.count(kHeldStartKey) != 0;
                            RunPowerShellWaiters(dispatcher);
                        }
                        if (g_refreshPowerShellDialog)
                        {
                            g_refreshPowerShellDialog(starts);
                        }
                        else if (step == PowerShell7InstallStep::Failed)
                        {
                            if (const auto page = std::exchange(g_powerShellHiddenIn, {}).get())
                            {
                                page->_PowerShellAsk(false); // opens on the failure, with "Try again"
                            }
                        }
                    }
                    catch (...)
                    {
                        ::Agentmaster::AgentLogCaughtException(L"a change of the PowerShell 7 install"); // Rule #18. Recovery: the next change repaints
                    }
                });
            });
        }();
        (void)token;
    }

    void TerminalPage::_PowerShellRememberNotNow() noexcept
    {
        try
        {
            // The one-key write every setting outside the cog uses: the freshest file, this one field, then every window's copy.
            auto s = ::Agentmaster::LoadAppSettings();
            s.powerShell7AskAtStart = false;
            ::Agentmaster::SaveAppSettings(s);
            _appSettings.powerShell7AskAtStart = false;
            ::Agentmaster::BroadcastSettingsChanged(s, _windowId);
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_PowerShellRememberNotNow"); // Rule #18. Recovery: the next start of the app asks once more
        }
    }
}
