
// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.
// Modifications (c) 2026 Eli Belash (Agentmaster), licensed under AGPL-3.0-or-later. See LICENSE.

#include "pch.h"
#include "TerminalPage.h"

#include <TerminalCore/ControlKeyStates.hpp>
#include <TerminalThemeHelpers.h>
#include <til/hash.h>
#include <til/unicode.h>
#include <Utils.h>

#include <filesystem> // Agentmaster: _SpawnClaudeSession derives a title from the cwd leaf

#include "../../types/inc/ColorFix.hpp"
#include "../../types/inc/utils.hpp"
#include "../TerminalSettingsAppAdapterLib/TerminalSettings.h"
#include "AgentManagerContent.h"
#include "AgentTabOverlay.h"
#include "AgentTranscriptOverlay.h" // the TerminalPage ctor (member cleanup on a throw) needs the complete com_ptr<AgentTranscriptOverlay> type
#include "AgentCopyActions.h" // CopySessionField — the shared copy-menu action (tab "Copy >" submenu routes through it, like the overlay + Manager menus)
#include "AgentMaster/ClaudeSpawn.h"
#include "AgentMaster/Engine.h"
#include "AgentMaster/HookWire.h"
#include "AgentMaster/HooksBridge.h"
#include "AgentMaster/LaunchPresetsOs.h" // PRESETS (HARNESSES.md): LaunchMenuEntries — the model menus list the visible presets after the models
#include "AgentMaster/Persistence.h"
#include "AgentMaster/ProcessInspect.h"
#include "AgentMaster/ProcessObserver.h"
#include "AgentMaster/Scheduler.h"
#include "AgentMaster/SessionRegistry.h"
#include "AgentMaster/SessionScanner.h"
#include "AgentMaster/SessionStore.h" // Agentmaster (FAVORITES.md): IsSessionFavorite for the tab context-menu Favorite item
#include "AgentMaster/SessionTitler.h" // Agentmaster (AI_TITLES.md §13): AiRetitleInProgress — the tab menu's Rename Automatically is grayed while one runs
#include "AgentMaster/StartupTiming.h" // Agentmaster: [startup] phase timing for _OnFirstLayout
#include "AgentMaster/Splash.h" // Agentmaster: dismiss the launch splash once the first window is laid out
#include "AgentCatchLog.h" // Agentmaster: AgentLogCaughtException — the fail-open per-tab guards in the settings/theme reload loops
#include "App.h"
#include "DebugTapConnection.h"
#include "MarkdownPaneContent.h"
#include "Remoting.h"
#include "ScratchpadContent.h"
#include "SettingsPaneContent.h"
#include "SnippetsPaneContent.h"
#include "TabRowControl.h"
#include "TerminalSettingsCache.h"

#include "LaunchPositionRequest.g.cpp"
#include "RenameWindowRequestedArgs.g.cpp"
#include "RequestMoveContentArgs.g.cpp"
#include "TerminalPage.g.cpp"

using namespace winrt;
using namespace winrt::Microsoft::Management::Deployment;
using namespace winrt::Microsoft::Terminal::Control;
using namespace winrt::Microsoft::Terminal::Settings::Model;
using namespace winrt::Microsoft::Terminal::TerminalConnection;
using namespace winrt::Microsoft::Terminal;
using namespace winrt::Windows::ApplicationModel::DataTransfer;
using namespace winrt::Windows::Foundation::Collections;
using namespace winrt::Windows::System;
using namespace winrt::Windows::UI;
using namespace winrt::Windows::UI::Core;
using namespace winrt::Windows::UI::Text;
using namespace winrt::Windows::UI::Xaml::Controls;
using namespace winrt::Windows::UI::Xaml;
using namespace winrt::Windows::UI::Xaml::Media;
using namespace ::TerminalApp;
using namespace ::Microsoft::Console;
using namespace ::Microsoft::Terminal::Core;
using namespace std::chrono_literals;

#define HOOKUP_ACTION(action) _actionDispatch->action({ this, &TerminalPage::_Handle##action });

namespace winrt
{
    namespace MUX = Microsoft::UI::Xaml;
    namespace WUX = Windows::UI::Xaml;
    using IInspectable = Windows::Foundation::IInspectable;
    using VirtualKeyModifiers = Windows::System::VirtualKeyModifiers;
}

namespace clipboard
{
    static SRWLOCK lock = SRWLOCK_INIT;

    struct ClipboardHandle
    {
        explicit ClipboardHandle(bool open) :
            _open{ open }
        {
        }

        ~ClipboardHandle()
        {
            if (_open)
            {
                ReleaseSRWLockExclusive(&lock);
                CloseClipboard();
            }
        }

        explicit operator bool() const noexcept
        {
            return _open;
        }

    private:
        bool _open = false;
    };

    ClipboardHandle open(HWND hwnd)
    {
        // Turns out, OpenClipboard/CloseClipboard are not thread-safe whatsoever,
        // and on CloseClipboard, the GetClipboardData handle may get freed.
        // The problem is that WinUI also uses OpenClipboard (through WinRT which uses OLE),
        // and so even with this mutex we can still crash randomly if you copy something via WinUI.
        // Makes you wonder how many Windows apps are subtly broken, huh.
        AcquireSRWLockExclusive(&lock);

        bool success = false;

        // OpenClipboard may fail to acquire the internal lock --> retry.
        for (DWORD sleep = 10;; sleep *= 2)
        {
            if (OpenClipboard(hwnd))
            {
                success = true;
                break;
            }
            // 10 iterations
            if (sleep > 10000)
            {
                break;
            }
            Sleep(sleep);
        }

        if (!success)
        {
            ReleaseSRWLockExclusive(&lock);
        }

        return ClipboardHandle{ success };
    }

    void write(wil::zwstring_view text, std::string_view html, std::string_view rtf)
    {
        static const auto regular = [](const UINT format, const void* src, const size_t bytes) {
            wil::unique_hglobal handle{ THROW_LAST_ERROR_IF_NULL(GlobalAlloc(GMEM_MOVEABLE, bytes)) };

            const auto locked = GlobalLock(handle.get());
            memcpy(locked, src, bytes);
            GlobalUnlock(handle.get());

            THROW_LAST_ERROR_IF_NULL(SetClipboardData(format, handle.get()));
            handle.release();
        };
        static const auto registered = [](const wchar_t* format, const void* src, size_t bytes) {
            const auto id = RegisterClipboardFormatW(format);
            if (!id)
            {
                LOG_LAST_ERROR();
                return;
            }
            regular(id, src, bytes);
        };

        EmptyClipboard();

        if (!text.empty())
        {
            // As per: https://learn.microsoft.com/en-us/windows/win32/dataxchg/standard-clipboard-formats
            //   CF_UNICODETEXT: [...] A null character signals the end of the data.
            // --> We add +1 to the length. This works because .c_str() is null-terminated.
            regular(CF_UNICODETEXT, text.c_str(), (text.size() + 1) * sizeof(wchar_t));
        }

        if (!html.empty())
        {
            registered(L"HTML Format", html.data(), html.size());
        }

        if (!rtf.empty())
        {
            registered(L"Rich Text Format", rtf.data(), rtf.size());
        }
    }

    winrt::hstring read()
    {
        // This handles most cases of pasting text as the OS converts most formats to CF_UNICODETEXT automatically.
        if (const auto handle = GetClipboardData(CF_UNICODETEXT))
        {
            const wil::unique_hglobal_locked lock{ handle };
            const auto str = static_cast<const wchar_t*>(lock.get());
            if (!str)
            {
                return {};
            }

            const auto maxLen = GlobalSize(handle) / sizeof(wchar_t);
            const auto len = wcsnlen(str, maxLen);
            return winrt::hstring{ str, gsl::narrow_cast<uint32_t>(len) };
        }

        // We get CF_HDROP when a user copied a file with Ctrl+C in Explorer and pastes that into the terminal (among others).
        if (const auto handle = GetClipboardData(CF_HDROP))
        {
            const wil::unique_hglobal_locked lock{ handle };
            const auto drop = static_cast<HDROP>(lock.get());
            if (!drop)
            {
                return {};
            }

            const auto cap = DragQueryFileW(drop, 0, nullptr, 0);
            if (cap == 0)
            {
                return {};
            }

            auto buffer = winrt::impl::hstring_builder{ cap };
            const auto len = DragQueryFileW(drop, 0, buffer.data(), cap + 1);
            if (len == 0)
            {
                return {};
            }

            return buffer.to_hstring();
        }

        return {};
    }
} // namespace clipboard

namespace winrt::TerminalApp::implementation
{
    TerminalPage::TerminalPage(TerminalApp::WindowProperties properties, const TerminalApp::ContentManager& manager) :
        _tabs{ winrt::single_threaded_observable_vector<TerminalApp::Tab>() },
        _mruTabs{ winrt::single_threaded_observable_vector<TerminalApp::Tab>() },
        _manager{ manager },
        _hostingHwnd{},
        _WindowProperties{ std::move(properties) }
    {
        InitializeComponent();
        _WindowProperties.PropertyChanged({ get_weak(), &TerminalPage::_windowPropertyChanged });
    }

    // Method Description:
    // - implements the IInitializeWithWindow interface from shobjidl_core.
    // - We're going to use this HWND as the owner for the ConPTY windows, via
    //   ConptyConnection::ReparentWindow. We need this for applications that
    //   call GetConsoleWindow, and attempt to open a MessageBox for the
    //   console. By marking the conpty windows as owned by the Terminal HWND,
    //   the message box will be owned by the Terminal window as well.
    //   - see GH#2988
    HRESULT TerminalPage::Initialize(HWND hwnd)
    {
        if (!_hostingHwnd.has_value())
        {
            // GH#13211 - if we haven't yet set the owning hwnd, reparent all the controls now.
            for (const auto& tab : _tabs)
            {
                if (auto tabImpl{ _GetTabImpl(tab) })
                {
                    tabImpl->GetRootPane()->WalkTree([&](auto&& pane) {
                        if (const auto& term{ pane->GetTerminalControl() })
                        {
                            term.OwningHwnd(reinterpret_cast<uint64_t>(hwnd));
                        }
                    });
                }
                // We don't need to worry about resetting the owning hwnd for the
                // SUI here. GH#13211 only repros for a defterm connection, where
                // the tab is spawned before the window is created. It's not
                // possible to make a SUI tab like that, before the window is
                // created. The SUI could be spawned as a part of a window restore,
                // but that would still work fine. The window would be created
                // before restoring previous tabs in that scenario.
            }
        }

        _hostingHwnd = hwnd;
        return S_OK;
    }

    // INVARIANT: This needs to be called on OUR UI thread!
    void TerminalPage::SetSettings(CascadiaSettings settings, bool needRefreshUI)
    {
        assert(Dispatcher().HasThreadAccess());
        if (_settings == nullptr)
        {
            // Create this only on the first time we load the settings.
            _terminalSettingsCache = std::make_shared<TerminalSettingsCache>(settings);
        }
        _settings = settings;

        // Make sure to call SetCommands before _RefreshUIForSettingsReload.
        // SetCommands will make sure the KeyChordText of Commands is updated, which needs
        // to happen before the Settings UI is reloaded and tries to re-read those values.
        if (const auto p = CommandPaletteElement())
        {
            p.SetActionMap(_settings.ActionMap());
        }

        if (needRefreshUI)
        {
            _RefreshUIForSettingsReload();
        }

        // Upon settings update we reload the system settings for scrolling as well.
        // TODO: consider reloading this value periodically.
        _systemRowsToScroll = _ReadSystemRowsToScroll();
    }

    // Agentmaster: lightweight settings apply for a keyboard-layout change.
    // Keybindings can be layout-dependent — KeyChordSerialization resolves a punctuation key's
    // vkey via VkKeyScanW at parse time, so a binding like "ctrl+," can map to a different vkey
    // after switching layout. Upstream re-resolved these by doing a FULL settings reload from the
    // LanguageProfileNotifier (GH#11522), which re-applied fonts/colors/profiles to every pane.
    // That per-control reapply, across many live Claude sessions, is what froze the window for
    // seconds on every language switch. Here we only swap in the freshly-parsed settings and
    // re-hook the keybindings — no per-pane reapply, no flyout/theme rebuild.
    // INVARIANT: must be called on OUR UI thread.
    void TerminalPage::RefreshKeybindings(CascadiaSettings settings)
    {
        assert(Dispatcher().HasThreadAccess());
        _settings = settings;

        // Mirror only the keybinding-relevant work that SetSettings + _RefreshUIForSettingsReload
        // do, and nothing else.
        if (const auto p = CommandPaletteElement())
        {
            p.SetActionMap(_settings.ActionMap());
        }

        _HookupKeyBindings(_settings.ActionMap());

        for (const auto& tab : _tabs)
        {
            auto tabImpl{ winrt::get_self<Tab>(tab) };
            tabImpl->SetActionMap(_settings.ActionMap());
        }
    }

    bool TerminalPage::IsRunningElevated() const noexcept
    {
        // GH#2455 - Make sure to try/catch calls to Application::Current,
        // because that _won't_ be an instance of TerminalApp::App in the
        // LocalTests
        try
        {
            return Application::Current().as<TerminalApp::App>().Logic().IsRunningElevated();
        }
        CATCH_LOG();
        return false;
    }
    bool TerminalPage::CanDragDrop() const noexcept
    {
        try
        {
            return Application::Current().as<TerminalApp::App>().Logic().CanDragDrop();
        }
        CATCH_LOG();
        return true;
    }

    void TerminalPage::Create()
    {
        // Hookup the key bindings
        _HookupKeyBindings(_settings.ActionMap());

        _tabContent = this->TabContent();
        _tabRow = this->TabRow();
        _tabView = _tabRow.TabView();
        _rearranging = false;

        // Agentmaster: native MUX tab drag is permanently OFF (was `CanDragDrop()` — the elevation
        // knob, so both-false is the exact configuration WT itself ships for elevated windows, a
        // supported TabView mode). MUX's TabView::FindTabViewItemFromDragItem null-derefs on the
        // first virtualized-out container on BOTH the drag-start AND the drop path (0xC0000005 at
        // Microsoft.UI.Xaml.dll+0xB605C, dump-proven x4, still unguarded upstream), and every
        // make-the-lookup-succeed candidate is disproven — see the CLAUDE.md "MUX TabView
        // drag-start null-deref" gotcha (2026-07-30 verdicts). Reorder + tear-out are re-implemented
        // as the pointer-owned gesture below (_WireTabReorderGesture — no WUX/MUX drag pipeline, no
        // OLE), so the crash class is unreachable by construction, not guarded.
        _tabView.CanReorderTabs(false);
        _tabView.CanDragTabs(false);
        // The native drag handlers stay wired: they cost nothing while no native drag can start,
        // and they'd matter again if the knobs above were ever re-enabled.
        _tabView.TabDragStarting({ get_weak(), &TerminalPage::_TabDragStarted });
        _tabView.TabDragCompleted({ get_weak(), &TerminalPage::_TabDragCompleted });
        _WireTabReorderGesture(); // Agentmaster: the replacement — pointer-owned reorder/tear-out (TerminalPage.AgentEngine.cpp)

        auto tabRowImpl = winrt::get_self<implementation::TabRowControl>(_tabRow);
        _newTabButton = tabRowImpl->NewTabButton();
        _LauncherDecorateNewTabButton(); // Agentmaster (TAB_STRIP.md "The + button: the launcher"): its id, tooltip and keys
        // Agentmaster (TAB_STRIP.md "Auto-hiding the tab row"): the ▾ menu button right of "+" — its id, tooltip and menu
        // (Auto-hide the tab row, Sessions…, Agentmaster settings, Windows Terminal ▸), filled at every open.
        _tabRowMenuButton = tabRowImpl->TabRowMenuButton();
        _TabRowMenuDecorate();

        // Agentmaster: the tab-strip Home button (TabStripHeader, immediately left of the `<` scroll arrow),
        // hidden in XAML and driven by _UpdateManagerNavButtons. It is the Agent Manager's place in the
        // strip — shown once the window's Manager page exists, it is the ONLY way to open the page (the
        // Manager is no longer a tab) — and on the page it turns into the jump-back arrow that returns to
        // the selected session's tab. The click is wired here (like the New Tab button), and so is the
        // hover refresh that keeps its tooltip naming the session under its current title (a rename while
        // the page is up raises nothing that reaches the button). Both weak: the tab row can outlive this
        // TerminalPage by a beat at teardown.
        _managerHomeButton = tabRowImpl->ManagerHomeButton();
        if (_managerHomeButton)
        {
            _managerHomeButton.Click({ get_weak(), &TerminalPage::_OnManagerHomeButtonClick });
            _managerHomeButton.PointerEntered({ get_weak(), &TerminalPage::_OnManagerHomeButtonPointerEntered });
        }
        // Agentmaster (TAB_TRAIL.md): the tab row's ‹ › left of Home — Back / Forward through the tabs visited, across every
        // window (a click steps; a right-click or a held press lists the stops that way). TerminalPage.AgentTabTrail.cpp.
        _TabTrailWireButtons();

        if (_settings.GlobalSettings().ShowTabsInTitlebar())
        {
            // Remove the TabView from the page. We'll hang on to it, we need to
            // put it in the titlebar.
            uint32_t index = 0;
            if (this->Root().Children().IndexOf(_tabRow, index))
            {
                this->Root().Children().RemoveAt(index);
            }

            // Inform the host that our titlebar content has changed.
            SetTitleBarContent.raise(*this, _tabRow);

            // GH#13143 Manually set the tab row's background to transparent here.
            //
            // We're doing it this way because ThemeResources are tricky. We
            // default in XAML to using the appropriate ThemeResource background
            // color for our TabRow. When tabs in the titlebar are _disabled_,
            // this will ensure that the tab row has the correct theme-dependent
            // value. When tabs in the titlebar are _enabled_ (the default),
            // we'll switch the BG to Transparent, to let the Titlebar Control's
            // background be used as the BG for the tab row.
            //
            // We can't do it the other way around (default to Transparent, only
            // switch to a color when disabling tabs in the titlebar), because
            // looking up the correct ThemeResource from and App dictionary is a
            // capital-H Hard problem.
            const auto transparent = Media::SolidColorBrush();
            transparent.Color(Windows::UI::Colors::Transparent());
            _tabRow.Background(transparent);
        }
        _updateThemeColors();

        // Initialize the state of the CloseButtonOverlayMode property of
        // our TabView, to match the tab.showCloseButton property in the theme.
        if (const auto theme = _settings.GlobalSettings().CurrentTheme())
        {
            const auto themeVisibility = theme.Tab() ? theme.Tab().ShowCloseButton() : Settings::Model::TabCloseButtonVisibility::Always;
            // Agentmaster: the cog's "Show close (x) button on tabs" overrides the theme — when off,
            // force every tab to Never. (_appSettings is default-constructed here, before the engine
            // loads it, so this matches prior behavior until _updateAllTabCloseButtons re-applies.)
            const auto visibility = _appSettings.showTabCloseButton ? themeVisibility : Settings::Model::TabCloseButtonVisibility::Never;

            // The manual middle-click hook runs when the X is hidden (WinUI then raises no native
            // close) AND only while the user keeps "Close tab with middle-mouse click" on.
            _tabItemMiddleClickHookEnabled = (visibility == Settings::Model::TabCloseButtonVisibility::Never) && _appSettings.closeTabOnMiddleClick;

            switch (visibility)
            {
            case Settings::Model::TabCloseButtonVisibility::Never:
                _tabView.CloseButtonOverlayMode(MUX::Controls::TabViewCloseButtonOverlayMode::Auto);
                break;
            case Settings::Model::TabCloseButtonVisibility::Hover:
                _tabView.CloseButtonOverlayMode(MUX::Controls::TabViewCloseButtonOverlayMode::OnPointerOver);
                break;
            default:
                _tabView.CloseButtonOverlayMode(MUX::Controls::TabViewCloseButtonOverlayMode::Always);
                break;
            }
        }

        // Hookup our event handlers to the ShortcutActionDispatch
        _RegisterActionCallbacks();

        //Event Bindings (Early)
        _newTabButton.Click([weakThis{ get_weak() }](auto&&, auto&&) {
            if (auto page{ weakThis.get() })
            {
                TraceLoggingWrite(
                    g_hTerminalAppProvider,
                    "NewTabMenuDefaultButtonClicked",
                    TraceLoggingDescription("Event emitted when the default button from the new tab split button is invoked"),
                    TraceLoggingValue(page->NumberOfTabs(), "TabCount", "The count of tabs currently opened in this window"),
                    TraceLoggingKeyword(MICROSOFT_KEYWORD_MEASURES),
                    TelemetryPrivacyDataTag(PDT_ProductAndServiceUsage));

                // Agentmaster (TAB_STRIP.md "The + button: the launcher" — the user's picks of 2026-11-14): a plain click opens
                // the LAUNCHER card under "+" (Claude on any model or preset, Codex, any Windows Terminal shell, in the focused
                // tab's folder); a second click closes it. Alt / Shift / Ctrl keep Windows Terminal's own click — split the
                // focused pane, a new window, an elevated window — with the default profile.
                if (!page->_LauncherNewTabModifiersHeld())
                {
                    page->_LauncherOpenFromTabStrip(L"+ click", std::wstring{}, true);
                    return;
                }
                page->_OpenNewTerminalViaDropdown(NewTerminalArgs());
            }
        });
        _newTabButton.Drop({ get_weak(), &TerminalPage::_NewTerminalByDrop });
        _tabView.SelectionChanged({ this, &TerminalPage::_OnTabSelectionChanged });
        _tabView.TabCloseRequested({ this, &TerminalPage::_OnTabCloseRequested });
        _tabView.TabItemsChanged({ this, &TerminalPage::_OnTabItemsChanged });

        _tabView.TabDragStarting({ this, &TerminalPage::_onTabDragStarting });
        _tabView.TabStripDragOver({ this, &TerminalPage::_onTabStripDragOver });
        _tabView.TabStripDrop({ this, &TerminalPage::_onTabStripDrop });
        _tabView.TabDroppedOutside({ this, &TerminalPage::_onTabDroppedOutside });

        _CreateNewTabFlyout();

        _UpdateTabWidthMode();

        // Settings AllowDependentAnimations will affect whether animations are
        // enabled application-wide, so we don't need to check it each time we
        // want to create an animation.
        WUX::Media::Animation::Timeline::AllowDependentAnimations(!_settings.GlobalSettings().DisableAnimations());

        // Once the page is actually laid out on the screen, trigger all our
        // startup actions. Things like Panes need to know at least how big the
        // window will be, so they can subdivide that space.
        //
        // _OnFirstLayout will remove this handler so it doesn't get called more than once.
        _layoutUpdatedRevoker = _tabContent.LayoutUpdated(winrt::auto_revoke, { this, &TerminalPage::_OnFirstLayout });

        _isAlwaysOnTop = _settings.GlobalSettings().AlwaysOnTop();
        _showTabsFullscreen = _settings.GlobalSettings().ShowTabsFullscreen();

        // DON'T set up Toasts/TeachingTips here. They should be loaded and
        // initialized the first time they're opened, in whatever method opens
        // them.

        _tabRow.ShowElevationShield(IsRunningElevated() && _settings.GlobalSettings().ShowAdminShield());

        _adjustProcessPriorityThrottled = std::make_shared<ThrottledFunc<>>(
            DispatcherQueue::GetForCurrentThread(),
            til::throttled_func_options{
                .delay = std::chrono::milliseconds{ 100 },
                .debounce = true,
                .trailing = true,
            },
            [=]() {
                _adjustProcessPriority();
            });
    }

    Windows::UI::Xaml::Automation::Peers::AutomationPeer TerminalPage::OnCreateAutomationPeer()
    {
        return Automation::Peers::FrameworkElementAutomationPeer(*this);
    }

    // Method Description:
    // - This is a bit of trickiness: If we're running unelevated, and the user
    //   passed in only --elevate actions, the we don't _actually_ want to
    //   restore the layouts here. We're not _actually_ about to create the
    //   window. We're simply going to toss the commandlines
    // Arguments:
    // - <none>
    // Return Value:
    // - true if we're not elevated but all relevant pane-spawning actions are elevated
    bool TerminalPage::ShouldImmediatelyHandoffToElevated(const CascadiaSettings& settings) const
    {
        if (_startupActions.empty() || _startupConnection || IsRunningElevated())
        {
            // No point in handing off if we got no startup actions, or we're already elevated.
            // Also, we shouldn't need to elevate handoff ConPTY connections.
            assert(!_startupConnection);
            return false;
        }

        // Check that there's at least one action that's not just an elevated newTab action.
        for (const auto& action : _startupActions)
        {
            // Only new terminal panes will be requesting elevation.
            NewTerminalArgs newTerminalArgs{ nullptr };

            if (action.Action() == ShortcutAction::NewTab)
            {
                const auto& args{ action.Args().try_as<NewTabArgs>() };
                if (args)
                {
                    newTerminalArgs = args.ContentArgs().try_as<NewTerminalArgs>();
                }
                else
                {
                    // This was a nt action that didn't have any args. The default
                    // profile may want to be elevated, so don't just early return.
                }
            }
            else if (action.Action() == ShortcutAction::SplitPane)
            {
                const auto& args{ action.Args().try_as<SplitPaneArgs>() };
                if (args)
                {
                    newTerminalArgs = args.ContentArgs().try_as<NewTerminalArgs>();
                }
                else
                {
                    // This was a nt action that didn't have any args. The default
                    // profile may want to be elevated, so don't just early return.
                }
            }
            else
            {
                // This was not a new tab or split pane action.
                // This doesn't affect the outcome
                continue;
            }

            // It's possible that newTerminalArgs is null here.
            // GetProfileForArgs should be resilient to that.
            const auto profile{ settings.GetProfileForArgs(newTerminalArgs) };
            if (profile.Elevate())
            {
                continue;
            }

            // The profile didn't want to be elevated, and we aren't elevated.
            // We're going to open at least one tab, so return false.
            return false;
        }
        return true;
    }

    // Method Description:
    // - Escape hatch for immediately dispatching requests to elevated windows
    //   when first launched. At this point in startup, the window doesn't exist
    //   yet, XAML hasn't been started, but we need to dispatch these actions.
    //   We can't just go through ProcessStartupActions, because that processes
    //   the actions async using the XAML dispatcher (which doesn't exist yet)
    // - DON'T CALL THIS if you haven't already checked
    //   ShouldImmediatelyHandoffToElevated. If you're thinking about calling
    //   this outside of the one place it's used, that's probably the wrong
    //   solution.
    // Arguments:
    // - settings: the settings we should use for dispatching these actions. At
    //   this point in startup, we hadn't otherwise been initialized with these,
    //   so use them now.
    // Return Value:
    // - <none>
    void TerminalPage::HandoffToElevated(const CascadiaSettings& settings)
    {
        if (_startupActions.empty())
        {
            return;
        }

        // Hookup our event handlers to the ShortcutActionDispatch
        _settings = settings;
        _HookupKeyBindings(_settings.ActionMap());
        _RegisterActionCallbacks();

        for (const auto& action : _startupActions)
        {
            // only process new tabs and split panes. They're all going to the elevated window anyways.
            if (action.Action() == ShortcutAction::NewTab || action.Action() == ShortcutAction::SplitPane)
            {
                _actionDispatch->DoAction(action);
            }
        }
    }

    safe_void_coroutine TerminalPage::_NewTerminalByDrop(const Windows::Foundation::IInspectable&, winrt::Windows::UI::Xaml::DragEventArgs e)
    try
    {
        const auto data = e.DataView();
        if (!data.Contains(StandardDataFormats::StorageItems()))
        {
            co_return;
        }

        const auto weakThis = get_weak();
        const auto items = co_await data.GetStorageItemsAsync();
        const auto strongThis = weakThis.get();
        if (!strongThis)
        {
            co_return;
        }

        TraceLoggingWrite(
            g_hTerminalAppProvider,
            "NewTabByDragDrop",
            TraceLoggingDescription("Event emitted when the user drag&drops onto the new tab button"),
            TraceLoggingKeyword(MICROSOFT_KEYWORD_MEASURES),
            TelemetryPrivacyDataTag(PDT_ProductAndServiceUsage));

        // Agentmaster (TAB_STRIP.md "The + button: the launcher"): a PLAIN drop opens the launcher card with the dropped folder
        // in its box — pick what to start there (Claude, Codex or a shell) and press Enter. The launcher shows ONE folder, so a
        // drop of several items opens it on the first and leaves the others. Alt / Shift / Ctrl keep Windows Terminal's drop
        // (a split pane, a new window, an elevated window — one per item).
        const bool launcher = !_LauncherNewTabModifiersHeld();
        bool first = true;
        for (const auto& item : items)
        {
            auto directory = item.Path();

            std::filesystem::path path(std::wstring_view{ directory });
            if (!std::filesystem::is_directory(path))
            {
                directory = winrt::hstring{ path.parent_path().native() };
            }

            if (launcher)
            {
                if (first)
                {
                    _LauncherOpenFromTabStrip(L"folder dropped", std::wstring{ directory }, false);
                }
                first = false;
                continue;
            }

            NewTerminalArgs args;
            args.StartingDirectory(directory);
            _OpenNewTerminalViaDropdown(args);
        }
    }
    CATCH_LOG()

    // Method Description:
    // - This method is called once command palette action was chosen for dispatching
    //   We'll use this event to dispatch this command.
    // Arguments:
    // - command - command to dispatch
    // Return Value:
    // - <none>
    void TerminalPage::_OnDispatchCommandRequested(const IInspectable& sender, const Microsoft::Terminal::Settings::Model::Command& command)
    {
        const auto& actionAndArgs = command.ActionAndArgs();
        _actionDispatch->DoAction(sender, actionAndArgs);
    }

    // Method Description:
    // - This method is called once command palette command line was chosen for execution
    //   We'll use this event to create a command line execution command and dispatch it.
    // Arguments:
    // - command - command to dispatch
    // Return Value:
    // - <none>
    void TerminalPage::_OnCommandLineExecutionRequested(const IInspectable& /*sender*/, const winrt::hstring& commandLine)
    {
        ExecuteCommandlineArgs args{ commandLine };
        ActionAndArgs actionAndArgs{ ShortcutAction::ExecuteCommandline, args };
        _actionDispatch->DoAction(actionAndArgs);
    }

    // Method Description:
    // - This method is called once on startup, on the first LayoutUpdated event.
    //   We'll use this event to know that we have an ActualWidth and
    //   ActualHeight, so we can now attempt to process our list of startup
    //   actions.
    // - We'll remove this event handler when the event is first handled.
    // - If there are no startup actions, we'll open a single tab with the
    //   default profile.
    // Arguments:
    // - <unused>
    // Return Value:
    // - <none>
    void TerminalPage::_OnFirstLayout(const IInspectable& /*sender*/, const IInspectable& /*eventArgs*/)
    {
        // Only let this succeed once.
        _layoutUpdatedRevoker.revoke();

        // This event fires every time the layout changes, but it is always the
        // last one to fire in any layout change chain. That gives us great
        // flexibility in finding the right point at which to initialize our
        // renderer (and our terminal). Any earlier than the last layout update
        // and we may not know the terminal's starting size.
        if (_startupState == StartupState::NotInitialized)
        {
            _startupState = StartupState::InStartup;

            // Agentmaster ([startup] timing): bracket each first-layout phase + a TOTAL so a slow
            // launch is attributable to a specific step. _swatch is reused per phase; _flStart times
            // the whole block. Every line lands in <profile>\hooks.log — grep '[startup]' for the
            // launch timeline (each line also carries +Nms-since-process-start, so the exe-side
            // WindowEmperor lines and these dll-side lines read as one timeline).
            const auto _flStart = ::GetTickCount64();
            auto _swatch = _flStart;

            // Agentmaster: stand up the session engine (registry + hooks pipe) first, so the
            // Manager page — and any session it spawns — has it available. (On the FIRST window this
            // also runs the process-once SharedEngine wiring — the ResolveClaudeExe/Codex/pwsh PATH
            // scans + file materializations, themselves [startup]-timed inside Engine.cpp.)
            _InitAgentmasterEngine();
            // Agentmaster (TAB_TRAIL.md): join the one process-wide tab trail (the first window reads tab-trail.json) — before
            // the restore below, whose selections it records and whose shells it hands their saved stops.
            _TabTrailRegisterWindow();
            // _windowId is known now — tag every later phase with it so multi-window reopens don't
            // blur together in the shared log.
            const std::wstring _wid = L" [win " + ::Agentmaster::ShortId(_windowId) + L"]";
            ::Agentmaster::Startup::Phase(L"engine-init" + _wid, ::GetTickCount64() - _swatch);

            // Agentmaster: build the Agent Manager PAGE — hidden (it is no longer a tab: the tab strip's
            // Home button shows it). Before the side panel, which delegates to its content.
            _swatch = ::GetTickCount64();
            _CreateAgentManagerPage();
            ::Agentmaster::Startup::Phase(L"manager-page" + _wid, ::GetTickCount64() - _swatch);

            // Agentmaster (SIDE PANEL): the window-chrome fleet panel beside the tab content.
            // AFTER the engine (registry + the claimed WindowRecord seed its per-window layout)
            // and AFTER the Manager page (its AgentManagerContent is the sort/menu/selection
            // delegate), BEFORE the session restore (so restored cards land in a live list).
            _swatch = ::GetTickCount64();
            _InitAgentSidePanel();
            ::Agentmaster::Startup::Phase(L"side-panel" + _wid, ::GetTickCount64() - _swatch);

            // Agentmaster: re-launch persisted sessions (claude --resume) so the app reopens
            // to the exact state it was closed in (DESIGN §13). (fire_and_forget, but its load runs
            // synchronously to co_return under the restore barrier, so this times the fleet load.)
            _swatch = ::GetTickCount64();
            _RestoreClaudeSessions();
            ::Agentmaster::Startup::Phase(L"restore-sessions" + _wid, ::GetTickCount64() - _swatch);

            // Agentmaster (M10 window-grouped restore): if THIS window was reopened from a saved record,
            // re-home its persisted tabs — resume each Claude session + replay each shell tab, in order —
            // so closing and reopening a window brings its whole workspace back, not just geometry + lens.
            // No-op for a fresh window (nothing claimed). Runs after the fleet load so the sessions exist.
            _swatch = ::GetTickCount64();
            _RestoreWindowTabs();
            ::Agentmaster::Startup::Phase(L"restore-window-tabs" + _wid, ::GetTickCount64() - _swatch);

            if (_startupConnection)
            {
                CreateTabFromConnection(std::move(_startupConnection));
            }
            else if (!_startupActions.empty() && !_windowRecordClaimed)
            {
                // Agentmaster (M10 window-grouped restore): a window restored from a claimed record gets
                // its content from _RestoreWindowTabs above — NOT the default startup action. In our
                // DefaultProfile mode ShouldUsePersistedLayout() is off, so a reopen's `wt -w new -s
                // <idx>` ignores `-s` and falls back to GetStartupActions() = a default `newTab` (pwsh).
                // Processing that here would append a spurious pwsh tab to every reopened window, which
                // then gets captured into the record and ACCUMULATES one shell per reopen cycle. A
                // record with no content tabs faithfully restores Manager-only (the Manager page, shown by
                // _CompleteInitialization's no-tab fallback). (A truly fresh window — no claimed record —
                // still opens its default tab.)
                ProcessStartupActions(std::move(_startupActions));
            }

            _swatch = ::GetTickCount64();
            _CompleteInitialization();
            ::Agentmaster::Startup::Phase(L"complete-init" + _wid, ::GetTickCount64() - _swatch);

            // Agentmaster: the tab strip is laid out now — bind the TabView's horizontal scroller and set
            // the nav buttons' initial state (Home shown, painted active if the page is up). Later
            // tab/selection/page changes keep them in sync (_OnTabItemsChanged / _OnTabSelectionChanged /
            // _ShowManagerPage / _HideManagerPage + the lens-changed push).
            _UpdateManagerNavButtons();

            // Agentmaster ([startup] timing): the whole first-layout cost for THIS window. Compare to
            // the +Nms anchor to see how much launch time is window setup vs. the exe-side prelude.
            ::Agentmaster::Startup::Phase(L"first-layout TOTAL" + _wid, ::GetTickCount64() - _flStart);
            _PowerShellAskAtStart(); // POWERSHELL7.md: a PC without PowerShell 7 can start no session, so its first start says so

            // Agentmaster (splash): do NOT dismiss the splash here. _OnFirstLayout returning only means
            // the restored tab OBJECTS were created — their TermControls + ConPTY claude.exe processes
            // initialize LAZILY over the next ~20s, so dismissing now uncovers a blank, still-building
            // window (the reported "splash gone, windows appear ~20s later" bug). Instead WATCH the
            // window and dismiss once it has actually settled (foreground terminal connected + the UI
            // thread idle again). Logs the timeline under [startup] so the dismiss point is verifiable.
            _ScheduleSplashDismiss();
        }
    }

    // Agentmaster (splash): defer the launch-splash dismiss until the window is visibly UP, not merely
    // until _OnFirstLayout's synchronous code returned. After a window-grouped restore, the foreground
    // TermControl + its claude.exe init lazily and the UI thread stays busy laying out / binding the
    // restored fleet for many seconds; dismissing at first-layout uncovers a blank window. We poll on a
    // DispatcherTimer and dismiss when BOTH (a) the foreground terminal has connected (its ConPTY
    // started => the terminal is rendering), AND (b) the UI thread has been responsive for ~1.5s straight
    // (a busy thread can't pump the timer on schedule, so punctual ticks == the restore work has drained).
    // A foreground with no terminal (the Agent Manager page) or a hard timeout also release it. Every window
    // schedules its own watcher; the first to settle dismisses the (process-wide) splash and the rest are
    // idempotent no-ops. Rich [startup] logging makes the real "window ready" moment measurable.
    void TerminalPage::_ScheduleSplashDismiss()
    {
        _splashDismissStart = ::GetTickCount64();
        _splashLastTick = _splashDismissStart;
        _splashSmoothTicks = 0;
        _splashFgConnectedLogged = false;
        ::Agentmaster::Startup::Mark(L"splash-watch begin (waiting for window to settle)" + _wid_NoThrow());

        _splashDismissTimer = winrt::Windows::UI::Xaml::DispatcherTimer{};
        _splashDismissTimer.Interval(std::chrono::milliseconds(250));
        auto weak = get_weak();
        _splashDismissTimer.Tick([weak](auto&&, auto&&) {
            if (auto self = weak.get())
            {
                self->_TickSplashDismiss();
            }
            else
            {
                ::Agentmaster::Splash::SignalReady(); // page torn down mid-launch — don't strand the splash
            }
        });
        _splashDismissTimer.Start();
    }

    void TerminalPage::_TickSplashDismiss()
    {
        const auto now = ::GetTickCount64();
        const auto elapsed = now - _splashDismissStart;
        const auto gap = now - _splashLastTick;
        _splashLastTick = now;

        // A punctual tick (~the 250ms interval) means the UI thread pumped us on time => it isn't jammed
        // with restore/layout work this slice. A late tick (thread busy or blocked) resets the streak.
        if (gap < 600)
        {
            ++_splashSmoothTicks;
        }
        else
        {
            _splashSmoothTicks = 0;
        }

        const auto ctrl = _GetActiveControl();
        const bool hasForegroundTerminal = ctrl != nullptr;
        bool foregroundConnected = false;
        if (hasForegroundTerminal)
        {
            foregroundConnected = ctrl.ConnectionState() != TerminalConnection::ConnectionState::NotConnected;
            if (foregroundConnected && !_splashFgConnectedLogged)
            {
                _splashFgConnectedLogged = true;
                ::Agentmaster::Startup::Phase(L"splash: foreground terminal connected" + _wid_NoThrow(), elapsed);
            }
        }

        std::wstring reason;
        bool ready = false;
        if (!hasForegroundTerminal)
        {
            // The foreground is the Agent Manager page (or an empty pane) — nothing heavy to wait on once the UI
            // thread is responsive. (A fresh, non-restored window lands here and dismisses promptly.)
            if (_splashSmoothTicks >= 2)
            {
                ready = true;
                reason = L"manager/empty foreground, UI idle";
            }
        }
        else if (foregroundConnected && _splashSmoothTicks >= 6)
        {
            ready = true;
            reason = L"foreground terminal up + UI idle";
        }

        if (!ready && elapsed > 45000)
        {
            ready = true;
            reason = L"timeout";
        }

        if (ready)
        {
            ::Agentmaster::Splash::SignalReady();
            ::Agentmaster::Startup::Phase(L"splash dismissed (" + reason + L", smoothTicks=" + std::to_wstring(_splashSmoothTicks) + L")" + _wid_NoThrow(), elapsed);
            if (_splashDismissTimer)
            {
                _splashDismissTimer.Stop();
                _splashDismissTimer = nullptr;
            }
        }
    }

    // Agentmaster: the per-window tag for [startup] lines, computed defensively (never throws — _windowId
    // is always set by _InitAgentmasterEngine before these run).
    std::wstring TerminalPage::_wid_NoThrow() const
    {
        return _windowId.empty() ? std::wstring{} : (L" [win " + ::Agentmaster::ShortId(_windowId) + L"]");
    }

    // Method Description:
    // - Process all the startup actions in the provided list of startup
    //   actions. We'll do this all at once here.
    // Arguments:
    // - actions: a winrt vector of actions to process. Note that this must NOT
    //   be an IVector&, because we need the collection to be accessible on the
    //   other side of the co_await.
    // - initial: if true, we're parsing these args during startup, and we
    //   should fire an Initialized event.
    // - cwd: If not empty, we should try switching to this provided directory
    //   while processing these actions. This will allow something like `wt -w 0
    //   nt -d .` from inside another directory to work as expected.
    // Return Value:
    // - <none>
    safe_void_coroutine TerminalPage::ProcessStartupActions(std::vector<ActionAndArgs> actions, const winrt::hstring cwd, const winrt::hstring env)
    {
        const auto strong = get_strong();

        // Agentmaster (the Agent Manager PAGE): consume the "show the page after this batch" latch in this
        // synchronous prologue — before the first co_await below — so exactly the batch _RestoreWindowTabs
        // started for a window that was on the Manager at exit owns it; no later batch can steal it.
        const bool agentShowManagerPageAtEnd = std::exchange(_showManagerPageAfterStartupBatch, false);
        // Agentmaster (TAB_TRAIL.md): the same rule for the tab trail's latch — the batch _RestoreWindowTabs started hands the
        // shells it re-makes to the trail's saved shell stops when it ends.
        const bool agentTabTrailShellsAtEnd = std::exchange(_tabTrailShellsAfterStartupBatch, false);
        // Agentmaster (PRESSURE_POINTS.md item 5): the SLICED restore's latch, taken here like the two above. The slices start
        // when this batch ends - normally, at the Agent Manager page's early return, or by an exception (a scope guard in the
        // coroutine frame, destroyed before `strong`) - so they never insert a tab before this batch's SwitchToTab, an index,
        // has run.
        auto agentRestoreSlices = std::exchange(_restoreSlicesAfterStartupBatch, nullptr);
        auto agentStartRestoreSlices = wil::scope_exit([this, &agentRestoreSlices]() noexcept {
            if (agentRestoreSlices)
            {
                _StartRestoreSlices(std::move(agentRestoreSlices));
            }
        });

        // If the caller provided a CWD, "switch" to that directory, then switch
        // back once we're done.
        auto originalVirtualCwd{ _WindowProperties.VirtualWorkingDirectory() };
        auto originalVirtualEnv{ _WindowProperties.VirtualEnvVars() };
        auto restoreCwd = wil::scope_exit([&]() {
            if (!cwd.empty())
            {
                // ignore errors, we'll just power on through. We'd rather do
                // something rather than fail silently if the directory doesn't
                // actually exist.
                _WindowProperties.VirtualWorkingDirectory(originalVirtualCwd);
                _WindowProperties.VirtualEnvVars(originalVirtualEnv);
            }
        });
        if (!cwd.empty())
        {
            _WindowProperties.VirtualWorkingDirectory(cwd);
            _WindowProperties.VirtualEnvVars(env);
        }

        // The current TerminalWindow & TerminalPage architecture is rather instable
        // and fails to start up if the first tab isn't created synchronously.
        //
        // While that's a fair assumption in on itself, simultaneously WinUI will
        // not assign tab contents a size if they're not shown at least once,
        // which we need however in order to initialize ControlCore with a size.
        //
        // So, we do two things here:
        // * DO NOT suspend if this is the first tab.
        // * DO suspend between the creation of panes (or tabs) in order to allow
        //   WinUI to layout the new controls and for ControlCore to get a size.
        //
        // This same logic is also applied to CreateTabFromConnection.
        //
        // See GH#13136.
        auto suspend = _tabs.Size() > 0;

        for (size_t i = 0; i < actions.size(); ++i)
        {
            if (suspend)
            {
                co_await wil::resume_foreground(Dispatcher(), CoreDispatcherPriority::Low);
            }

            _actionDispatch->DoAction(actions[i]);
            suspend = true;
        }

        // Agentmaster (TAB_TRAIL.md): every restored shell exists now — give the trail's saved shell stops their tabs (by place,
        // the order the record re-made them in). Before the Manager page's show below, which returns early.
        if (agentTabTrailShellsAtEnd)
        {
            _TabTrailNoteRestoredShells();
        }

        // Agentmaster (the Agent Manager PAGE): a reopened window that was on the Manager page at exit
        // goes back to it now that its LAST replayed shell tab exists (each created tab selected itself,
        // so an earlier show would have been undone). The page focuses itself, replacing the focus step
        // below.
        if (agentShowManagerPageAtEnd)
        {
            _ShowManagerPage(L"reopened on the Manager");
            co_return;
        }

        // GH#6586: now that we're done processing all startup commands,
        // focus the active control. This will work as expected for both
        // commandline invocations and for `wt` action invocations.
        if (const auto& tabImpl{ _GetFocusedTabImpl() })
        {
            if (const auto& content{ tabImpl->GetActiveContent() })
            {
                content.Focus(FocusState::Programmatic);
            }
        }
    }

    safe_void_coroutine TerminalPage::CreateTabFromConnection(ITerminalConnection connection)
    {
        const auto strong = get_strong();

        // This is the exact same logic as in ProcessStartupActions.
        if (_tabs.Size() > 0)
        {
            co_await wil::resume_foreground(Dispatcher(), CoreDispatcherPriority::Low);
        }

        NewTerminalArgs newTerminalArgs;

        if (const auto conpty = connection.try_as<ConptyConnection>())
        {
            newTerminalArgs.Commandline(conpty.Commandline());
            newTerminalArgs.TabTitle(conpty.StartingTitle());
        }

        // GH #12370: We absolutely cannot allow a defterm connection to
        // auto-elevate. Defterm doesn't work for elevated scenarios in the
        // first place. If we try accepting the connection, the spawning an
        // elevated version of the Terminal with that profile... that's a
        // recipe for disaster. We won't ever open up a tab in this window.
        newTerminalArgs.Elevate(false);

        const auto newPane = _MakePane(newTerminalArgs, nullptr, std::move(connection));
        newPane->WalkTree([](const auto& pane) {
            pane->FinalizeConfigurationGivenDefault();
        });
        _CreateNewTabFromPane(newPane);
    }

    // Method Description:
    // - Perform and steps that need to be done once our initial state is all
    //   set up. This includes entering fullscreen mode and firing our
    //   Initialized event.
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    safe_void_coroutine TerminalPage::_CompleteInitialization()
    {
        _startupState = StartupState::Initialized;

        // M10 (PERSISTENCE.md §13): now that startup has settled, write this window's record once
        // so its existence + geometry + lens are persisted from launch (not only after the first
        // interaction). _ScheduleWindowRecordSave gates on Initialized, just set above.
        _ScheduleWindowRecordSave();

        // Agentmaster (discard Manager-only windows): for a window REOPENED from an EMPTY record (it was
        // saved holding no tab — a legacy record, since going forward such windows are discarded),
        // schedule the debounced Manager-only check so it self-heals (self-close, or discard its record if
        // it is the last window). Such a reopen restores no tabs and runs no startup action (_OnFirstLayout
        // gates ProcessStartupActions on !_windowRecordClaimed), so it is genuinely Manager-only with
        // NOTHING pending — safe to evaluate now. A fresh/normal window is deliberately NOT scheduled here:
        // its default (or restored) tab may still be being created async at this point, so firing the
        // check now could race it; those windows schedule the check from _tabs.VectorChanged instead — once
        // their tab actually appears, the debounced check sees a settled, non-empty set.
        if (_windowRecordClaimed && _windowRecord.tabs.empty())
        {
            _ScheduleManagerOnlyCheck();
        }

        // GH#632 - It's possible that the user tried to create the terminal
        // with only one tab, with only an elevated profile. If that happens,
        // we'll create _another_ process to host the elevated version of that
        // profile. This can happen from the jumplist, or if the default profile
        // is `elevate:true`, or from the commandline.
        //
        // However, we need to make sure to close this window in that scenario.
        // Since there aren't any _tabs_ in this window, we won't ever get a
        // closed event. So do it manually.
        //
        // GH#12267: Make sure that we don't instantly close ourselves when
        // we're readying to accept a defterm connection. In that case, we don't
        // have a tab yet, but will once we're initialized.
        //
        // Agentmaster: a window WITH an Agent Manager page is never empty — with no tab it shows the page
        // (the pinned Manager tab used to keep this count above 0, so this close never fired for an
        // Agentmaster window) and then initializes like any other window; the Manager-only check above /
        // the tab-change hook own its fate. Only a page-less window (the page failed to build) takes the
        // upstream close.
        if (_tabs.Size() == 0 && !_managerPage)
        {
            CloseWindowRequested.raise(*this, nullptr);
            co_return;
        }
        else
        {
            // Agentmaster: the page must come on screen BEFORE the Initialized event below — the window
            // layer keeps the window CLOAKED until that event fires, so the no-tab window has to take this
            // branch too (skipping it would leave the window invisible for good).
            if (_tabs.Size() == 0)
            {
                _ShowManagerPage(L"window has no tab");
            }

            // GH#11561: When we start up, our window is initially just a frame
            // with a transparent content area. We're gonna do all this startup
            // init on the UI thread, so the UI won't actually paint till it's
            // all done. This results in a few frames where the frame is
            // visible, before the page paints for the first time, before any
            // tabs appears, etc.
            //
            // To mitigate this, we're gonna wait for the UI thread to finish
            // everything it's gotta do for the initial init, and _then_ fire
            // our Initialized event. By waiting for everything else to finish
            // (CoreDispatcherPriority::Low), we let all the tabs and panes
            // actually get created. In the window layer, we're gonna cloak the
            // window till this event is fired, so we don't actually see this
            // frame until we're actually all ready to go.
            //
            // This will result in the window seemingly not loading as fast, but
            // it will actually take exactly the same amount of time before it's
            // usable.
            //
            // We also experimented with drawing a solid BG color before the
            // initialization is finished. However, there are still a few frames
            // after the frame is displayed before the XAML content first draws,
            // so that didn't actually resolve any issues.
            Dispatcher().RunAsync(CoreDispatcherPriority::Low, [weak = get_weak()]() {
                if (auto self{ weak.get() })
                {
                    self->Initialized.raise(*self, nullptr);
                }
            });
        }
    }

    // Method Description:
    // - Show a dialog with "About" information. Displays the app's Display
    //   Name, version, getting started link, source code link, documentation link, release
    //   Notes link, send feedback link and privacy policy link.
    // - Agentmaster (flows TAB-K3): the dialog is built in code on the first open and kept in _aboutDialog (it was
    //   declared in TerminalPage.xaml, which kept it out of UI Automation's reach — see _ShowDialogHelper). One instance
    //   per page, like the declared element: AboutDialog's constructor runs its update check, so a new instance per open
    //   would check again each time. Fire and forget, as before: the result is not needed.
    // - Throws what activating AboutDialog throws (its XAML failing to load), as the declared dialog's FindName did.
    void TerminalPage::_ShowAboutDialog()
    {
        if (!_aboutDialog)
        {
            _aboutDialog = winrt::TerminalApp::AboutDialog{};
        }
        _ShowDialogHelper(_aboutDialog);
    }

    winrt::hstring TerminalPage::ApplicationDisplayName()
    {
        return CascadiaSettings::ApplicationDisplayName();
    }

    winrt::hstring TerminalPage::ApplicationVersion()
    {
        return CascadiaSettings::ApplicationVersion();
    }

    // Method Description:
    // - Helper to show a content dialog
    // - We only open a content dialog if there isn't one open already
    // - Agentmaster (flows TAB-K3, 2026-10-23): EVERY ContentDialog this page shows is now built in code and passed in —
    //   the close confirmations, the read-only close warning, both paste warnings, the link warning, the control notice
    //   and About. None is declared in TerminalPage.xaml any more (they used to be, as x:Load elements realized by
    //   FindName). Why: WinUI picks a ContentDialog's placement at its first ShowAsync. A dialog in the LIVE tree (a
    //   declared one, realized into Root's row 2) is shown TransplantedRootInPopup: only its LayoutRoot moves into a popup,
    //   and that popup is parented inside the dialog's own template, inside the page. A dialog outside the tree is shown
    //   EntireControlInPopup: the whole control is the child of an unparented popup of the island's popup root, named by
    //   the dialog's title (ContentDialog::SetPopupAutomationProperties). Only the second reached UI Automation: on 0.8.0
    //   the declared quit confirmation "Do you want to close all windows?" read as an empty Popup (no title, no buttons)
    //   and a hit test at its "Close all" button returned the terminal behind it, so a screen reader could neither read nor
    //   operate it — while every code-built dialog ("Close tab?", "Close this window?") exposed its title and buttons
    //   (measured by the e2e suite; the WinUI source names the two modes). A code-built dialog keeps everything else: the
    //   presenter (TerminalWindow::ShowDialog) gives it the XamlRoot and the theme exactly as it gave the declared ones.
    // Arguments:
    // - dialog: the dialog to show (by value — this coroutine suspends, so it must own its reference).
    // Return Value:
    // - the button the user chose; None when there is no presenter, or when another dialog won the presenter's race.
    // - Throws whatever ShowAsync throws (unchanged for the callers).
    winrt::Windows::Foundation::IAsyncOperation<ContentDialogResult> TerminalPage::_ShowDialogHelper(winrt::Windows::UI::Xaml::Controls::ContentDialog dialog)
    {
        if (auto presenter{ _dialogPresenter.get() })
        {
            co_return co_await presenter.ShowDialog(dialog);
        }
        co_return ContentDialogResult::None;
    }

    // Method Description:
    // - Displays the unified close confirmation dialog configured for the
    //   given scenario. (Agentmaster: the "don't ask again" checkbox was removed;
    //   close confirmations are never permanently suppressible, so this no longer
    //   writes confirmOnClose=Never — a persisted "never" is coerced to "automatic".)
    // - Only one dialog can be visible at a time. If another dialog is visible
    //   when this is called, nothing happens. See _ShowDialog for details
    // - Agentmaster (flows TAB-K3): the dialog is BUILT IN CODE per call — a fresh ContentDialog with the strings below,
    //   the Primary button the default (what the declaration had). It was declared in TerminalPage.xaml and realized
    //   with FindName, and that placement kept it out of UI Automation (see _ShowDialogHelper): the quit confirmation
    //   ("Do you want to close all windows?", ConfirmCloseDialogKind::CloseAll, shown by RequestQuit and after the
    //   window's "Close All Windows") had no title or buttons for a screen reader or the e2e suite.
    // Arguments:
    // - kind: which close is being confirmed (picks the title and the Primary button's text).
    // Return Value:
    // - Primary = close; Close (the Cancel button) or None = keep everything open.
    // - Throws what _ShowDialogHelper's ShowAsync throws.
    winrt::Windows::Foundation::IAsyncOperation<ContentDialogResult> TerminalPage::_ShowConfirmCloseDialog(ConfirmCloseDialogKind kind)
    {
        ContentDialog dialog;
        dialog.DefaultButton(ContentDialogButton::Primary);

        winrt::hstring title;
        winrt::hstring primary;
        switch (kind)
        {
        case ConfirmCloseDialogKind::CloseAll:
            title = RS_(L"ConfirmCloseDialog_CloseAllTitle");
            primary = RS_(L"ConfirmCloseDialog_CloseAllPrimary");
            break;
        case ConfirmCloseDialogKind::Window:
            title = RS_(L"ConfirmCloseDialog_WindowTitle");
            primary = RS_(L"ConfirmCloseDialog_WindowPrimary");
            break;
        case ConfirmCloseDialogKind::Tab:
            title = RS_(L"ConfirmCloseDialog_TabTitle");
            primary = RS_(L"ConfirmCloseDialog_TabPrimary");
            break;
        case ConfirmCloseDialogKind::MultiplePanes:
            title = RS_(L"ConfirmCloseDialog_MultiplePanesTitle");
            primary = RS_(L"ConfirmCloseDialog_MultiplePanesPrimary");
            break;
        case ConfirmCloseDialogKind::MultipleTabs:
            title = RS_(L"ConfirmCloseDialog_MultipleTabsTitle");
            primary = RS_(L"ConfirmCloseDialog_MultipleTabsPrimary");
            break;
        case ConfirmCloseDialogKind::Pane:
            title = RS_(L"ConfirmCloseDialog_PaneTitle");
            primary = RS_(L"ConfirmCloseDialog_PanePrimary");
            break;
        }
        dialog.Title(winrt::box_value(title));
        dialog.PrimaryButtonText(primary);
        dialog.CloseButtonText(RS_(L"ConfirmCloseDialog_Cancel"));

        // Agentmaster: the "don't ask again" checkbox has been removed from this dialog (it was the content of the
        // TerminalPage.xaml declaration, itself gone since TAB-K3 — the dialog built above has no content at all)
        // and with it the code path that set ConfirmOnClose=Never. That single escape hatch silently
        // disabled EVERY close confirmation — including the window-close decision prompt — which must never
        // be permanently suppressible. There is therefore no longer any writer of ConfirmOnClose::Never
        // here; a persisted/legacy/hand-edited "never" is coerced to "automatic" on load
        // (GlobalAppSettings::LayerJson), so this dialog can no longer be turned off.
        auto result = ContentDialogResult::None;
        if (auto presenter{ _dialogPresenter.get() })
        {
            const auto weak = get_weak();
            result = co_await presenter.ShowDialog(dialog);

            // ShowDialog blocks until the dialog is dismissed, so it is
            // possible for `this` to be torn down while we wait. Re-acquire
            // a strong reference before touching any of our state.
            const auto strong = weak.get();
            if (!strong)
            {
                co_return ContentDialogResult::None;
            }
        }

        co_return result;
    }

    // Method Description:
    // - Displays a dialog for warnings found while closing the terminal tab marked as read-only
    // - Agentmaster (flows TAB-K3): built in code per call (see _ShowDialogHelper) from the strings the declared
    //   dialog's x:Uid="CloseReadOnlyDialog" applied; the Cancel button stays the default.
    // Return Value:
    // - Primary = close anyway; Close (Cancel) or None = keep the tab. Throws what _ShowDialogHelper throws.
    winrt::Windows::Foundation::IAsyncOperation<ContentDialogResult> TerminalPage::_ShowCloseReadOnlyDialog()
    {
        ContentDialog dialog;
        dialog.Title(winrt::box_value(RS_(L"CloseReadOnlyDialog/Title")));
        dialog.Content(winrt::box_value(RS_(L"CloseReadOnlyDialog/Content")));
        dialog.PrimaryButtonText(RS_(L"CloseReadOnlyDialog/PrimaryButtonText"));
        dialog.CloseButtonText(RS_(L"CloseReadOnlyDialog/CloseButtonText"));
        dialog.DefaultButton(ContentDialogButton::Close);
        return _ShowDialogHelper(dialog);
    }

    // Method Description:
    // - Displays a dialog to warn the user about the fact that the text that
    //   they are trying to paste contains the "new line" character which can
    //   have the effect of starting commands without the user's knowledge if
    //   it is pasted on a shell where the "new line" character marks the end
    //   of a command.
    // - Only one dialog can be visible at a time. If another dialog is visible
    //   when this is called, nothing happens. See _ShowDialog for details
    // - Agentmaster (flows TAB-K3): built in code per call (see _ShowDialogHelper) — the declared dialog's layout
    //   rebuilt element for element: the warning, the "Clipboard contents (preview):" header 16 px below it, and the
    //   preview in Cascadia Mono inside a ScrollViewer at most 100 px tall, 8 px below the header. The paste handler used
    //   to fill the declared dialog's ClipboardText block before the call and empty it after; the preview now comes in as
    //   a parameter and is emptied here once the dialog has closed, so the clipboard text does not lie around in memory
    //   for as long as something (a UI Automation client, the focus manager) still holds the dialog. A fresh ScrollViewer
    //   always starts at the top (the declared one had to be scrolled back by hand).
    // Arguments:
    // - clipboardPreview: the clipboard text to show, already shortened by the caller (WinUI cannot lay out huge text).
    // Return Value:
    // - Primary = paste anyway; Close (Cancel) or None = drop the paste. Throws what _ShowDialogHelper throws.
    winrt::Windows::Foundation::IAsyncOperation<ContentDialogResult> TerminalPage::_ShowMultiLinePasteWarningDialog(winrt::hstring clipboardPreview)
    {
        ContentDialog dialog;
        dialog.Title(winrt::box_value(RS_(L"MultiLinePasteDialog/Title")));
        dialog.PrimaryButtonText(RS_(L"MultiLinePasteDialog/PrimaryButtonText"));
        dialog.CloseButtonText(RS_(L"MultiLinePasteDialog/CloseButtonText"));
        dialog.DefaultButton(ContentDialogButton::Primary);

        StackPanel panel;

        TextBlock warning;
        warning.Text(RS_(L"MultiLineWarningText/Text"));
        warning.TextWrapping(TextWrapping::Wrap);
        panel.Children().Append(warning);

        TextBlock header;
        header.Text(RS_(L"ClipboardTextHeader/Text"));
        header.Margin(ThicknessHelper::FromLengths(0, 16, 0, 0));
        panel.Children().Append(header);

        TextBlock preview;
        // Fully qualified: inside a TerminalPage member a bare FontFamily names the page's own FontFamily property.
        preview.FontFamily(winrt::Windows::UI::Xaml::Media::FontFamily{ L"Cascadia Mono" });
        preview.TextWrapping(TextWrapping::Wrap);
        preview.Text(clipboardPreview);

        ScrollViewer scroller;
        scroller.MaxHeight(100);
        scroller.Margin(ThicknessHelper::FromLengths(0, 8, 0, 0));
        scroller.Content(preview);
        panel.Children().Append(scroller);

        dialog.Content(panel);

        const auto result = co_await _ShowDialogHelper(dialog);
        // `preview` is a local reference of its own, so this is safe even when the page went away during the wait.
        preview.Text({});
        co_return result;
    }

    // Method Description:
    // - Displays a dialog to warn the user about the fact that the text that
    //   they are trying to paste is very long, in case they did not mean to
    //   paste it but pressed the paste shortcut by accident.
    // - Only one dialog can be visible at a time. If another dialog is visible
    //   when this is called, nothing happens. See _ShowDialog for details
    // - Agentmaster (flows TAB-K3): built in code per call (see _ShowDialogHelper) from the strings the declared
    //   dialog's x:Uid="LargePasteDialog" applied; Paste anyway stays the default button.
    // Return Value:
    // - Primary = paste anyway; Close (Cancel) or None = drop the paste. Throws what _ShowDialogHelper throws.
    winrt::Windows::Foundation::IAsyncOperation<ContentDialogResult> TerminalPage::_ShowLargePasteWarningDialog()
    {
        ContentDialog dialog;
        dialog.Title(winrt::box_value(RS_(L"LargePasteDialog/Title")));
        dialog.Content(winrt::box_value(RS_(L"LargePasteDialog/Content")));
        dialog.PrimaryButtonText(RS_(L"LargePasteDialog/PrimaryButtonText"));
        dialog.CloseButtonText(RS_(L"LargePasteDialog/CloseButtonText"));
        dialog.DefaultButton(ContentDialogButton::Primary);
        return _ShowDialogHelper(dialog);
    }

    // Method Description:
    // - Builds the flyout (dropdown) attached to the new tab button, and
    //   attaches it to the button. Populates the flyout with one entry per
    //   Profile, displaying the profile's name. Clicking each flyout item will
    //   open a new tab with that profile.
    //   Below the profiles are the static menu items: settings, command palette
    void TerminalPage::_CreateNewTabFlyout()
    {
        auto newTabFlyout = WUX::Controls::MenuFlyout{};
        newTabFlyout.Placement(WUX::Controls::Primitives::FlyoutPlacementMode::BottomEdgeAlignedLeft);

        // Create profile entries from the NewTabMenu configuration using a
        // recursive helper function. This returns a std::vector of FlyoutItemBases,
        // that we then add to our Flyout.
        auto entries = _settings.GlobalSettings().NewTabMenu();
        auto items = _CreateNewTabFlyoutItems(entries);
        for (const auto& item : items)
        {
            newTabFlyout.Items().Append(item);
        }

        // add menu separator
        auto separatorItem = WUX::Controls::MenuFlyoutSeparator{};
        newTabFlyout.Items().Append(separatorItem);

        // add static items
        {
            // Create the settings button.
            auto settingsItem = WUX::Controls::MenuFlyoutItem{};
            settingsItem.Text(RS_(L"SettingsMenuItem"));
            const auto settingsToolTip = RS_(L"SettingsToolTip");

            WUX::Controls::ToolTipService::SetToolTip(settingsItem, box_value(settingsToolTip));
            Automation::AutomationProperties::SetHelpText(settingsItem, settingsToolTip);

            WUX::Controls::SymbolIcon ico{};
            ico.Symbol(WUX::Controls::Symbol::Setting);
            settingsItem.Icon(ico);

            settingsItem.Click({ this, &TerminalPage::_SettingsButtonOnClick });
            newTabFlyout.Items().Append(settingsItem);

            auto actionMap = _settings.ActionMap();
            const auto settingsKeyChord{ actionMap.GetKeyBindingForAction(L"Terminal.OpenSettingsUI") };
            if (settingsKeyChord)
            {
                _SetAcceleratorForMenuItem(settingsItem, settingsKeyChord);
            }

            // Create the command palette button.
            auto commandPaletteFlyout = WUX::Controls::MenuFlyoutItem{};
            commandPaletteFlyout.Text(RS_(L"CommandPaletteMenuItem"));
            const auto commandPaletteToolTip = RS_(L"CommandPaletteToolTip");

            WUX::Controls::ToolTipService::SetToolTip(commandPaletteFlyout, box_value(commandPaletteToolTip));
            Automation::AutomationProperties::SetHelpText(commandPaletteFlyout, commandPaletteToolTip);

            WUX::Controls::FontIcon commandPaletteIcon{};
            commandPaletteIcon.Glyph(L"\xE945");
            commandPaletteIcon.FontFamily(Media::FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
            commandPaletteFlyout.Icon(commandPaletteIcon);

            commandPaletteFlyout.Click({ this, &TerminalPage::_CommandPaletteButtonOnClick });
            newTabFlyout.Items().Append(commandPaletteFlyout);

            const auto commandPaletteKeyChord{ actionMap.GetKeyBindingForAction(L"Terminal.ToggleCommandPalette") };
            if (commandPaletteKeyChord)
            {
                _SetAcceleratorForMenuItem(commandPaletteFlyout, commandPaletteKeyChord);
            }

            // Create the about button.
            auto aboutFlyout = WUX::Controls::MenuFlyoutItem{};
            aboutFlyout.Text(RS_(L"AboutMenuItem"));
            const auto aboutToolTip = RS_(L"AboutToolTip");

            WUX::Controls::ToolTipService::SetToolTip(aboutFlyout, box_value(aboutToolTip));
            Automation::AutomationProperties::SetHelpText(aboutFlyout, aboutToolTip);

            WUX::Controls::SymbolIcon aboutIcon{};
            aboutIcon.Symbol(WUX::Controls::Symbol::Help);
            aboutFlyout.Icon(aboutIcon);

            aboutFlyout.Click({ this, &TerminalPage::_AboutButtonOnClick });
            newTabFlyout.Items().Append(aboutFlyout);
        }

        // Before opening the fly-out set focus on the current tab
        // so no matter how fly-out is closed later on the focus will return to some tab.
        // We cannot do it on closing because if the window loses focus (alt+tab)
        // the closing event is not fired.
        // It is important to set the focus on the tab
        // Since the previous focus location might be discarded in the background,
        // e.g., the command palette will be dismissed by the menu,
        // and then closing the fly-out will move the focus to wrong location.
        newTabFlyout.Opening([weakThis{ get_weak() }](auto&&, auto&&) {
            if (auto page{ weakThis.get() })
            {
                page->_FocusCurrentTab(true);

                TraceLoggingWrite(
                    g_hTerminalAppProvider,
                    "NewTabMenuOpened",
                    TraceLoggingDescription("Event emitted when the new tab menu is opened"),
                    TraceLoggingValue(page->NumberOfTabs(), "TabCount", "The Count of tabs currently opened in this window"),
                    TraceLoggingKeyword(MICROSOFT_KEYWORD_MEASURES),
                    TelemetryPrivacyDataTag(PDT_ProductAndServiceUsage));
            }
        });
        // Necessary for fly-out sub items to get focus on a tab before collapsing. Related to #15049
        newTabFlyout.Closing([weakThis{ get_weak() }](auto&&, auto&&) {
            if (auto page{ weakThis.get() })
            {
                if (!page->_commandPaletteIs(Visibility::Visible))
                {
                    page->_FocusCurrentTab(true);
                }

                TraceLoggingWrite(
                    g_hTerminalAppProvider,
                    "NewTabMenuClosed",
                    TraceLoggingDescription("Event emitted when the new tab menu is closed"),
                    TraceLoggingValue(page->NumberOfTabs(), "TabCount", "The Count of tabs currently opened in this window"),
                    TraceLoggingKeyword(MICROSOFT_KEYWORD_MEASURES),
                    TelemetryPrivacyDataTag(PDT_ProductAndServiceUsage));
            }
        });
        _newTabButton.Flyout(newTabFlyout);
    }

    // Method Description:
    // - For a given list of tab menu entries, this method will create the corresponding
    //   list of flyout items. This is a recursive method that calls itself when it comes
    //   across a folder entry.
    std::vector<WUX::Controls::MenuFlyoutItemBase> TerminalPage::_CreateNewTabFlyoutItems(IVector<NewTabMenuEntry> entries)
    {
        std::vector<WUX::Controls::MenuFlyoutItemBase> items;

        if (entries == nullptr || entries.Size() == 0)
        {
            return items;
        }

        for (const auto& entry : entries)
        {
            if (entry == nullptr)
            {
                continue;
            }

            switch (entry.Type())
            {
            case NewTabMenuEntryType::Separator:
            {
                items.push_back(WUX::Controls::MenuFlyoutSeparator{});
                break;
            }
            // A folder has a custom name and icon, and has a number of entries that require
            // us to call this method recursively.
            case NewTabMenuEntryType::Folder:
            {
                const auto folderEntry = entry.as<FolderEntry>();
                const auto folderEntries = folderEntry.Entries();

                // If the folder is empty, we should skip the entry if AllowEmpty is false, or
                // when the folder should inline.
                // The IsEmpty check includes semantics for nested (empty) folders
                if (folderEntries.Size() == 0 && (!folderEntry.AllowEmpty() || folderEntry.Inlining() == FolderEntryInlining::Auto))
                {
                    break;
                }

                // Recursively generate flyout items
                auto folderEntryItems = _CreateNewTabFlyoutItems(folderEntries);

                // If the folder should auto-inline and there is only one item, do so.
                if (folderEntry.Inlining() == FolderEntryInlining::Auto && folderEntryItems.size() == 1)
                {
                    for (auto const& folderEntryItem : folderEntryItems)
                    {
                        items.push_back(folderEntryItem);
                    }

                    break;
                }

                // Otherwise, create a flyout
                auto folderItem = WUX::Controls::MenuFlyoutSubItem{};
                folderItem.Text(folderEntry.Name());

                auto icon = _CreateNewTabFlyoutIcon(folderEntry.Icon().Resolved());
                folderItem.Icon(icon);

                for (const auto& folderEntryItem : folderEntryItems)
                {
                    folderItem.Items().Append(folderEntryItem);
                }

                // If the folder is empty, and by now we know we set AllowEmpty to true,
                // create a placeholder item here
                if (folderEntries.Size() == 0)
                {
                    auto placeholder = WUX::Controls::MenuFlyoutItem{};
                    placeholder.Text(RS_(L"NewTabMenuFolderEmpty"));
                    placeholder.IsEnabled(false);

                    folderItem.Items().Append(placeholder);
                }

                items.push_back(folderItem);
                break;
            }
            // Any "collection entry" will simply make us add each profile in the collection
            // separately. This collection is stored as a map <int, Profile>, so the correct
            // profile index is already known.
            case NewTabMenuEntryType::RemainingProfiles:
            case NewTabMenuEntryType::MatchProfiles:
            {
                const auto remainingProfilesEntry = entry.as<ProfileCollectionEntry>();
                if (remainingProfilesEntry.Profiles() == nullptr)
                {
                    break;
                }

                for (auto&& [profileIndex, remainingProfile] : remainingProfilesEntry.Profiles())
                {
                    items.push_back(_CreateNewTabFlyoutProfile(remainingProfile, profileIndex, {}));
                }

                break;
            }
            // A single profile, the profile index is also given in the entry
            case NewTabMenuEntryType::Profile:
            {
                const auto profileEntry = entry.as<ProfileEntry>();
                if (profileEntry.Profile() == nullptr)
                {
                    break;
                }

                auto profileItem = _CreateNewTabFlyoutProfile(profileEntry.Profile(), profileEntry.ProfileIndex(), profileEntry.Icon().Resolved());
                items.push_back(profileItem);
                break;
            }
            case NewTabMenuEntryType::Action:
            {
                const auto actionEntry = entry.as<ActionEntry>();
                const auto actionId = actionEntry.ActionId();
                if (_settings.ActionMap().GetActionByID(actionId))
                {
                    auto actionItem = _CreateNewTabFlyoutAction(actionId, actionEntry.Icon().Resolved());
                    items.push_back(actionItem);
                }

                break;
            }
            }
        }

        return items;
    }

    // Method Description:
    // - This method creates a flyout menu item for a given profile with the given index.
    //   It makes sure to set the correct icon, keybinding, and click-action.
    WUX::Controls::MenuFlyoutItem TerminalPage::_CreateNewTabFlyoutProfile(const Profile profile, int profileIndex, const winrt::hstring& iconPathOverride)
    {
        auto profileMenuItem = WUX::Controls::MenuFlyoutItem{};

        // Add the keyboard shortcuts based on the number of profiles defined
        // Look for a keychord that is bound to the equivalent
        // NewTab(ProfileIndex=N) action
        NewTerminalArgs newTerminalArgs{ profileIndex };
        NewTabArgs newTabArgs{ newTerminalArgs };
        const auto id = fmt::format(FMT_COMPILE(L"Terminal.OpenNewTabProfile{}"), profileIndex);
        const auto profileKeyChord{ _settings.ActionMap().GetKeyBindingForAction(id) };

        // make sure we find one to display
        if (profileKeyChord)
        {
            _SetAcceleratorForMenuItem(profileMenuItem, profileKeyChord);
        }

        auto profileName = profile.Name();
        profileMenuItem.Text(profileName);

        // If a custom icon path has been specified, set it as the icon for
        // this flyout item. Otherwise, if an icon is set for this profile, set that icon
        // for this flyout item.
        const auto& iconPath = iconPathOverride.empty() ? profile.Icon().Resolved() : iconPathOverride;
        if (!iconPath.empty())
        {
            const auto icon = _CreateNewTabFlyoutIcon(iconPath);
            profileMenuItem.Icon(icon);
        }

        if (profile.Guid() == _settings.GlobalSettings().DefaultProfile())
        {
            // Contrast the default profile with others in font weight.
            profileMenuItem.FontWeight(FontWeights::Bold());
        }

        auto newTabRun = WUX::Documents::Run();
        newTabRun.Text(RS_(L"NewTabRun/Text"));
        auto newPaneRun = WUX::Documents::Run();
        newPaneRun.Text(RS_(L"NewPaneRun/Text"));
        newPaneRun.FontStyle(FontStyle::Italic);
        auto newWindowRun = WUX::Documents::Run();
        newWindowRun.Text(RS_(L"NewWindowRun/Text"));
        newWindowRun.FontStyle(FontStyle::Italic);
        auto elevatedRun = WUX::Documents::Run();
        elevatedRun.Text(RS_(L"ElevatedRun/Text"));
        elevatedRun.FontStyle(FontStyle::Italic);

        auto textBlock = WUX::Controls::TextBlock{};
        textBlock.Inlines().Append(newTabRun);
        textBlock.Inlines().Append(WUX::Documents::LineBreak{});
        textBlock.Inlines().Append(newPaneRun);
        textBlock.Inlines().Append(WUX::Documents::LineBreak{});
        textBlock.Inlines().Append(newWindowRun);
        textBlock.Inlines().Append(WUX::Documents::LineBreak{});
        textBlock.Inlines().Append(elevatedRun);

        auto toolTip = WUX::Controls::ToolTip{};
        toolTip.Content(textBlock);
        WUX::Controls::ToolTipService::SetToolTip(profileMenuItem, toolTip);

        profileMenuItem.Click([profileIndex, weakThis{ get_weak() }](auto&&, auto&&) {
            if (auto page{ weakThis.get() })
            {
                TraceLoggingWrite(
                    g_hTerminalAppProvider,
                    "NewTabMenuItemClicked",
                    TraceLoggingDescription("Event emitted when an item from the new tab menu is invoked"),
                    TraceLoggingValue(page->NumberOfTabs(), "TabCount", "The count of tabs currently opened in this window"),
                    TraceLoggingValue("Profile", "ItemType", "The type of item that was clicked in the new tab menu"),
                    TraceLoggingKeyword(MICROSOFT_KEYWORD_MEASURES),
                    TelemetryPrivacyDataTag(PDT_ProductAndServiceUsage));

                NewTerminalArgs newTerminalArgs{ profileIndex };
                page->_OpenNewTerminalViaDropdown(newTerminalArgs);
            }
        });

        // Using the static method on the base class seems to do what we want in terms of placement.
        WUX::Controls::Primitives::FlyoutBase::SetAttachedFlyout(profileMenuItem, _CreateRunAsAdminFlyout(profileIndex));

        // Since we are not setting the ContextFlyout property of the item we have to handle the ContextRequested event
        // and rely on the base class to show our menu.
        profileMenuItem.ContextRequested([profileMenuItem](auto&&, auto&&) {
            WUX::Controls::Primitives::FlyoutBase::ShowAttachedFlyout(profileMenuItem);
        });

        return profileMenuItem;
    }

    // Method Description:
    // - This method creates a flyout menu item for a given action
    //   It makes sure to set the correct icon, keybinding, and click-action.
    WUX::Controls::MenuFlyoutItem TerminalPage::_CreateNewTabFlyoutAction(const winrt::hstring& actionId, const winrt::hstring& iconPathOverride)
    {
        auto actionMenuItem = WUX::Controls::MenuFlyoutItem{};
        const auto action{ _settings.ActionMap().GetActionByID(actionId) };
        const auto actionKeyChord{ _settings.ActionMap().GetKeyBindingForAction(actionId) };

        if (actionKeyChord)
        {
            _SetAcceleratorForMenuItem(actionMenuItem, actionKeyChord);
        }

        actionMenuItem.Text(action.Name());

        // If a custom icon path has been specified, set it as the icon for
        // this flyout item. Otherwise, if an icon is set for this action, set that icon
        // for this flyout item.
        const auto& iconPath = iconPathOverride.empty() ? action.Icon().Resolved() : iconPathOverride;
        if (!iconPath.empty())
        {
            const auto icon = _CreateNewTabFlyoutIcon(iconPath);
            actionMenuItem.Icon(icon);
        }

        actionMenuItem.Click([action, weakThis{ get_weak() }](auto&&, auto&&) {
            if (auto page{ weakThis.get() })
            {
                TraceLoggingWrite(
                    g_hTerminalAppProvider,
                    "NewTabMenuItemClicked",
                    TraceLoggingDescription("Event emitted when an item from the new tab menu is invoked"),
                    TraceLoggingValue(page->NumberOfTabs(), "TabCount", "The count of tabs currently opened in this window"),
                    TraceLoggingValue("Action", "ItemType", "The type of item that was clicked in the new tab menu"),
                    TraceLoggingKeyword(MICROSOFT_KEYWORD_MEASURES),
                    TelemetryPrivacyDataTag(PDT_ProductAndServiceUsage));

                page->_actionDispatch->DoAction(action.ActionAndArgs());
            }
        });

        return actionMenuItem;
    }

    // Method Description:
    // - Helper method to create an IconElement that can be passed to MenuFlyoutItems and
    //   MenuFlyoutSubItems
    IconElement TerminalPage::_CreateNewTabFlyoutIcon(const winrt::hstring& iconSource)
    {
        if (iconSource.empty())
        {
            return nullptr;
        }

        auto icon = UI::IconPathConverter::IconWUX(iconSource);
        Automation::AutomationProperties::SetAccessibilityView(icon, Automation::Peers::AccessibilityView::Raw);

        return icon;
    }

    // Function Description:
    // Called when the openNewTabDropdown keybinding is used.
    // Shows the dropdown flyout.
    void TerminalPage::_OpenNewTabDropdown()
    {
        // Agentmaster (TAB_STRIP.md "The + button: the launcher"): the ▾ beside "+" is gone — "+" opens the launcher card,
        // and so does this action (Ctrl+Shift+Space, and Ctrl+Shift+T in Agentmaster's defaults: the user's pick "Follows the
        // new +"). It re-opens the card under "+" even when it is open elsewhere (the side panel's "+"); keys never toggle it
        // closed (Esc does). Windows Terminal's profile menu is still built and attached (_CreateNewTabFlyout), only no
        // longer opened from here.
        _LauncherOpenFromTabStrip(L"keys", std::wstring{}, false);
    }

    void TerminalPage::_OpenNewTerminalViaDropdown(const NewTerminalArgs newTerminalArgs)
    {
        // if alt is pressed, open a pane
        const auto window = CoreWindow::GetForCurrentThread();
        const auto rAltState = window.GetKeyState(VirtualKey::RightMenu);
        const auto lAltState = window.GetKeyState(VirtualKey::LeftMenu);
        const auto altPressed = WI_IsFlagSet(lAltState, CoreVirtualKeyStates::Down) ||
                                WI_IsFlagSet(rAltState, CoreVirtualKeyStates::Down);

        const auto shiftState{ window.GetKeyState(VirtualKey::Shift) };
        const auto rShiftState = window.GetKeyState(VirtualKey::RightShift);
        const auto lShiftState = window.GetKeyState(VirtualKey::LeftShift);
        const auto shiftPressed{ WI_IsFlagSet(shiftState, CoreVirtualKeyStates::Down) ||
                                 WI_IsFlagSet(lShiftState, CoreVirtualKeyStates::Down) ||
                                 WI_IsFlagSet(rShiftState, CoreVirtualKeyStates::Down) };

        const auto ctrlState{ window.GetKeyState(VirtualKey::Control) };
        const auto rCtrlState = window.GetKeyState(VirtualKey::RightControl);
        const auto lCtrlState = window.GetKeyState(VirtualKey::LeftControl);
        const auto ctrlPressed{ WI_IsFlagSet(ctrlState, CoreVirtualKeyStates::Down) ||
                                WI_IsFlagSet(rCtrlState, CoreVirtualKeyStates::Down) ||
                                WI_IsFlagSet(lCtrlState, CoreVirtualKeyStates::Down) };

        // Check for DebugTap
        auto debugTap = this->_settings.GlobalSettings().DebugFeaturesEnabled() &&
                        WI_IsFlagSet(lAltState, CoreVirtualKeyStates::Down) &&
                        WI_IsFlagSet(rAltState, CoreVirtualKeyStates::Down);

        const auto dispatchToElevatedWindow = ctrlPressed && !IsRunningElevated();

        auto sessionType = "";
        if ((shiftPressed || dispatchToElevatedWindow) && !debugTap)
        {
            // Manually fill in the evaluated profile.
            if (newTerminalArgs.ProfileIndex() != nullptr)
            {
                // We want to promote the index to a GUID because there is no "launch to profile index" command.
                const auto profile = _settings.GetProfileForArgs(newTerminalArgs);
                if (profile)
                {
                    newTerminalArgs.Profile(::Microsoft::Console::Utils::GuidToString(profile.Guid()));
                    newTerminalArgs.StartingDirectory(_evaluatePathForCwd(profile.EvaluatedStartingDirectory()));
                }
            }

            if (dispatchToElevatedWindow)
            {
                _OpenElevatedWT(newTerminalArgs);
                sessionType = "ElevatedWindow";
            }
            else
            {
                _OpenNewWindow(newTerminalArgs);
                sessionType = "Window";
            }
        }
        else
        {
            const auto newPane = _MakePane(newTerminalArgs);
            // If the newTerminalArgs caused us to open an elevated window
            // instead of creating a pane, it may have returned nullptr. Just do
            // nothing then.
            if (!newPane)
            {
                return;
            }
            if (altPressed && !debugTap)
            {
                this->_SplitPane(_GetFocusedTabImpl(),
                                 SplitDirection::Automatic,
                                 0.5f,
                                 newPane);
                sessionType = "Pane";
            }
            else
            {
                _CreateNewTabFromPane(newPane);
                sessionType = "Tab";
            }
        }

        TraceLoggingWrite(
            g_hTerminalAppProvider,
            "NewTabMenuCreatedNewTerminalSession",
            TraceLoggingDescription("Event emitted when a new terminal was created via the new tab menu"),
            TraceLoggingValue(NumberOfTabs(), "NewTabCount", "The count of tabs currently opened in this window"),
            TraceLoggingValue(sessionType, "SessionType", "The type of session that was created"),
            TraceLoggingKeyword(MICROSOFT_KEYWORD_MEASURES),
            TelemetryPrivacyDataTag(PDT_ProductAndServiceUsage));
    }

    std::wstring TerminalPage::_evaluatePathForCwd(const std::wstring_view path)
    {
        return Utils::EvaluateStartingDirectory(_WindowProperties.VirtualWorkingDirectory(), path);
    }

    // Method Description:
    // - Creates a new connection based on the profile settings
    // Arguments:
    // - the profile we want the settings from
    // - the terminal settings
    // Return value:
    // - the desired connection
    TerminalConnection::ITerminalConnection TerminalPage::_CreateConnectionFromSettings(Profile profile,
                                                                                        IControlSettings settings,
                                                                                        const bool inheritCursor)
    {
        static const auto textMeasurement = [&]() -> std::wstring_view {
            switch (_settings.GlobalSettings().TextMeasurement())
            {
            case TextMeasurement::Graphemes:
                return L"graphemes";
            case TextMeasurement::Wcswidth:
                return L"wcswidth";
            case TextMeasurement::Console:
                return L"console";
            default:
                return {};
            }
        }();
        static const auto ambiguousIsWide = [&]() -> bool {
            return _settings.GlobalSettings().AmbiguousWidth() == AmbiguousWidth::Wide;
        }();

        TerminalConnection::ITerminalConnection connection{ nullptr };

        auto connectionType = profile.ConnectionType();
        Windows::Foundation::Collections::ValueSet valueSet;

        if (connectionType == TerminalConnection::AzureConnection::ConnectionType() &&
            TerminalConnection::AzureConnection::IsAzureConnectionAvailable())
        {
            connection = TerminalConnection::AzureConnection{};
            valueSet = TerminalConnection::ConptyConnection::CreateSettings(winrt::hstring{},
                                                                            L".",
                                                                            L"Azure",
                                                                            false,
                                                                            L"",
                                                                            nullptr,
                                                                            settings.InitialRows(),
                                                                            settings.InitialCols(),
                                                                            winrt::guid(),
                                                                            profile.Guid());
        }

        else
        {
            auto settingsInternal{ winrt::get_self<Settings::TerminalSettings>(settings) };
            const auto environment = settingsInternal->EnvironmentVariables();

            // Update the path to be relative to whatever our CWD is.
            //
            // Refer to the examples in
            // https://en.cppreference.com/w/cpp/filesystem/path/append
            //
            // We need to do this here, to ensure we tell the ConptyConnection
            // the correct starting path. If we're being invoked from another
            // terminal instance (e.g. `wt -w 0 -d .`), then we have switched our
            // CWD to the provided path. We should treat the StartingDirectory
            // as relative to the current CWD.
            //
            // The connection must be informed of the current CWD on
            // construction, because the connection might not spawn the child
            // process until later, on another thread, after we've already
            // restored the CWD to its original value.
            auto newWorkingDirectory{ _evaluatePathForCwd(settings.StartingDirectory()) };
            connection = TerminalConnection::ConptyConnection{};
            valueSet = TerminalConnection::ConptyConnection::CreateSettings(settings.Commandline(),
                                                                            newWorkingDirectory,
                                                                            settings.StartingTitle(),
                                                                            settingsInternal->ReloadEnvironmentVariables(),
                                                                            _WindowProperties.VirtualEnvVars(),
                                                                            environment,
                                                                            settings.InitialRows(),
                                                                            settings.InitialCols(),
                                                                            winrt::guid(),
                                                                            profile.Guid());

            if (inheritCursor)
            {
                valueSet.Insert(L"inheritCursor", Windows::Foundation::PropertyValue::CreateBoolean(true));
            }
        }

        if (!textMeasurement.empty())
        {
            valueSet.Insert(L"textMeasurement", Windows::Foundation::PropertyValue::CreateString(textMeasurement));
        }
        if (ambiguousIsWide)
        {
            valueSet.Insert(L"ambiguousIsWide", Windows::Foundation::PropertyValue::CreateBoolean(true));
        }

        if (const auto id = settings.SessionId(); id != winrt::guid{})
        {
            valueSet.Insert(L"sessionId", Windows::Foundation::PropertyValue::CreateGuid(id));
        }

        connection.Initialize(valueSet);

        TraceLoggingWrite(
            g_hTerminalAppProvider,
            "ConnectionCreated",
            TraceLoggingDescription("Event emitted upon the creation of a connection"),
            TraceLoggingGuid(connectionType, "ConnectionTypeGuid", "The type of the connection"),
            TraceLoggingGuid(profile.Guid(), "ProfileGuid", "The profile's GUID"),
            TraceLoggingGuid(connection.SessionId(), "SessionGuid", "The WT_SESSION's GUID"),
            TraceLoggingKeyword(MICROSOFT_KEYWORD_MEASURES),
            TelemetryPrivacyDataTag(PDT_ProductAndServiceUsage));

        return connection;
    }

    TerminalConnection::ITerminalConnection TerminalPage::_duplicateConnectionForRestart(const TerminalApp::TerminalPaneContent& paneContent)
    {
        if (paneContent == nullptr)
        {
            return nullptr;
        }

        const auto& control{ paneContent.GetTermControl() };
        if (control == nullptr)
        {
            return nullptr;
        }
        const auto& connection = control.Connection();
        auto profile{ paneContent.GetProfile() };

        Settings::TerminalSettingsCreateResult controlSettings{ nullptr };

        if (profile)
        {
            // TODO GH#5047 If we cache the NewTerminalArgs, we no longer need to do this.
            profile = GetClosestProfileForDuplicationOfProfile(profile);
            controlSettings = Settings::TerminalSettings::CreateWithProfile(_settings, profile);

            // Replace the Starting directory with the CWD, if given
            const auto workingDirectory = control.WorkingDirectory();
            if (Utils::IsValidDirectory(workingDirectory.c_str()))
            {
                controlSettings.DefaultSettings()->StartingDirectory(workingDirectory);
            }

            // To facilitate restarting defterm connections: grab the original
            // commandline out of the connection and shove that back into the
            // settings.
            if (const auto& conpty{ connection.try_as<TerminalConnection::ConptyConnection>() })
            {
                controlSettings.DefaultSettings()->Commandline(conpty.Commandline());
            }
        }

        return _CreateConnectionFromSettings(profile, *controlSettings.DefaultSettings(), true);
    }

    // Method Description:
    // - Called when the settings button is clicked. Launches a background
    //   thread to open the settings file in the default JSON editor.
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    void TerminalPage::_SettingsButtonOnClick(const IInspectable&,
                                              const RoutedEventArgs&)
    {
        const auto window = CoreWindow::GetForCurrentThread();

        // check alt state
        const auto rAltState{ window.GetKeyState(VirtualKey::RightMenu) };
        const auto lAltState{ window.GetKeyState(VirtualKey::LeftMenu) };
        const auto altPressed{ WI_IsFlagSet(lAltState, CoreVirtualKeyStates::Down) ||
                               WI_IsFlagSet(rAltState, CoreVirtualKeyStates::Down) };

        // check shift state
        const auto shiftState{ window.GetKeyState(VirtualKey::Shift) };
        const auto lShiftState{ window.GetKeyState(VirtualKey::LeftShift) };
        const auto rShiftState{ window.GetKeyState(VirtualKey::RightShift) };
        const auto shiftPressed{ WI_IsFlagSet(shiftState, CoreVirtualKeyStates::Down) ||
                                 WI_IsFlagSet(lShiftState, CoreVirtualKeyStates::Down) ||
                                 WI_IsFlagSet(rShiftState, CoreVirtualKeyStates::Down) };

        auto target{ SettingsTarget::SettingsUI };
        if (shiftPressed)
        {
            target = SettingsTarget::SettingsFile;
        }
        else if (altPressed)
        {
            target = SettingsTarget::DefaultsFile;
        }

        const auto targetAsString = [&target]() {
            switch (target)
            {
            case SettingsTarget::SettingsFile:
                return "SettingsFile";
            case SettingsTarget::DefaultsFile:
                return "DefaultsFile";
            case SettingsTarget::SettingsUI:
            default:
                return "UI";
            }
        }();

        TraceLoggingWrite(
            g_hTerminalAppProvider,
            "NewTabMenuItemClicked",
            TraceLoggingDescription("Event emitted when an item from the new tab menu is invoked"),
            TraceLoggingValue(NumberOfTabs(), "TabCount", "The count of tabs currently opened in this window"),
            TraceLoggingValue("Settings", "ItemType", "The type of item that was clicked in the new tab menu"),
            TraceLoggingValue(targetAsString, "SettingsTarget", "The target settings file or UI"),
            TraceLoggingKeyword(MICROSOFT_KEYWORD_MEASURES),
            TelemetryPrivacyDataTag(PDT_ProductAndServiceUsage));

        _LaunchSettings(target);
    }

    // Method Description:
    // - Called when the command palette button is clicked. Opens the command palette.
    void TerminalPage::_CommandPaletteButtonOnClick(const IInspectable&,
                                                    const RoutedEventArgs&)
    {
        auto p = LoadCommandPalette();
        p.EnableCommandPaletteMode(CommandPaletteLaunchMode::Action);
        p.Visibility(Visibility::Visible);

        TraceLoggingWrite(
            g_hTerminalAppProvider,
            "NewTabMenuItemClicked",
            TraceLoggingDescription("Event emitted when an item from the new tab menu is invoked"),
            TraceLoggingValue(NumberOfTabs(), "TabCount", "The count of tabs currently opened in this window"),
            TraceLoggingValue("CommandPalette", "ItemType", "The type of item that was clicked in the new tab menu"),
            TraceLoggingKeyword(MICROSOFT_KEYWORD_MEASURES),
            TelemetryPrivacyDataTag(PDT_ProductAndServiceUsage));
    }

    // Method Description:
    // - Called when the about button is clicked. See _ShowAboutDialog for more info.
    // Arguments:
    // - <unused>
    // Return Value:
    // - <none>
    void TerminalPage::_AboutButtonOnClick(const IInspectable&,
                                           const RoutedEventArgs&)
    {
        _ShowAboutDialog();

        TraceLoggingWrite(
            g_hTerminalAppProvider,
            "NewTabMenuItemClicked",
            TraceLoggingDescription("Event emitted when an item from the new tab menu is invoked"),
            TraceLoggingValue(NumberOfTabs(), "TabCount", "The count of tabs currently opened in this window"),
            TraceLoggingValue("About", "ItemType", "The type of item that was clicked in the new tab menu"),
            TraceLoggingKeyword(MICROSOFT_KEYWORD_MEASURES),
            TelemetryPrivacyDataTag(PDT_ProductAndServiceUsage));
    }

    // Method Description:
    // - Called when the users pressed keyBindings while CommandPaletteElement is open.
    // - As of GH#8480, this is also bound to the TabRowControl's KeyUp event.
    //   That should only fire when focus is in the tab row, which is hard to
    //   do. Notably, that's possible:
    //   - When you have enough tabs to make the little scroll arrows appear,
    //     click one, then hit tab
    //   - When Narrator is in Scan mode (which is the a11y bug we're fixing here)
    // - This method is effectively an extract of TermControl::_KeyHandler and TermControl::_TryHandleKeyBinding.
    // Arguments:
    // - e: the KeyRoutedEventArgs containing info about the keystroke.
    // Return Value:
    // - <none>
    void TerminalPage::_KeyDownHandler(const Windows::Foundation::IInspectable& /*sender*/, const Windows::UI::Xaml::Input::KeyRoutedEventArgs& e)
    {
        const auto keyStatus = e.KeyStatus();
        const auto vkey = gsl::narrow_cast<WORD>(e.OriginalKey());
        const auto scanCode = gsl::narrow_cast<WORD>(keyStatus.ScanCode);
        const auto modifiers = _GetPressedModifierKeys();

        // GH#11076:
        // For some weird reason we sometimes receive a WM_KEYDOWN
        // message without vkey or scanCode if a user drags a tab.
        // The KeyChord constructor has a debug assertion ensuring that all KeyChord
        // either have a valid vkey/scanCode. This is important, because this prevents
        // accidental insertion of invalid KeyChords into classes like ActionMap.
        if (!vkey && !scanCode)
        {
            return;
        }

        // Alt-Numpad# input will send us a character once the user releases
        // Alt, so we should be ignoring the individual keydowns. The character
        // will be sent through the TSFInputControl. See GH#1401 for more
        // details
        if (modifiers.IsAltPressed() && (vkey >= VK_NUMPAD0 && vkey <= VK_NUMPAD9))
        {
            return;
        }

        // GH#2235: Terminal::Settings hasn't been modified to differentiate
        // between AltGr and Ctrl+Alt yet.
        // -> Don't check for key bindings if this is an AltGr key combination.
        if (modifiers.IsAltGrPressed())
        {
            return;
        }

        const auto actionMap = _settings.ActionMap();
        if (!actionMap)
        {
            return;
        }

        const auto cmd = actionMap.GetActionByKeyChord({
            modifiers.IsCtrlPressed(),
            modifiers.IsAltPressed(),
            modifiers.IsShiftPressed(),
            modifiers.IsWinPressed(),
            vkey,
            scanCode,
        });
        if (!cmd)
        {
            return;
        }

        if (!_actionDispatch->DoAction(cmd.ActionAndArgs()))
        {
            return;
        }

        if (_commandPaletteIs(Visibility::Visible) &&
            cmd.ActionAndArgs().Action() != ShortcutAction::ToggleCommandPalette)
        {
            CommandPaletteElement().Visibility(Visibility::Collapsed);
        }
        if (_suggestionsControlIs(Visibility::Visible) &&
            cmd.ActionAndArgs().Action() != ShortcutAction::ToggleCommandPalette)
        {
            SuggestionsElement().Visibility(Visibility::Collapsed);
        }

        // Let's assume the user has bound the dead key "^" to a sendInput command that sends "b".
        // If the user presses the two keys "^a" it'll produce "bâ", despite us marking the key event as handled.
        // The following is used to manually "consume" such dead keys and clear them from the keyboard state.
        _ClearKeyboardState(vkey, scanCode);
        e.Handled(true);
    }

    // Agentmaster (Manager-page tab nav): the Agent Manager page hosts custom XAML content whose text boxes
    // would eat the tab-switching chords (ctrl+tab, ctrl+alt+<n>) before the bubbling _KeyDownHandler saw
    // them, and while focus sits on a tab HEADER (outside the page) a PreviewKeyDown wired ONLY to the page
    // root would never fire. So this handler is wired to the page ROOT grid (TerminalPage.xaml,
    // x:Name="Root") — the common ancestor of BOTH the tab strip and the page content — so it tunnels
    // through whatever has focus (tab header OR page). It stays wired to the Manager page root too
    // (_CreateAgentManagerPage) for belt-and-suspenders; the e.Handled() guard below makes the second one a
    // no-op. Because Root fires for EVERY key in the window, GATE to the page being on screen
    // (_managerPageVisible, the page's one authority) and bail otherwise, so a terminal tab keeps its own
    // TermControl/ActionMap key handling 100% untouched. On the page ONLY the tab-switching actions are
    // taken (resolved through the live ActionMap, honoring user keybindings) — they LEAVE the page for a
    // tab (_SelectNextTab / _SelectTab), never cycle back onto it; every other key falls through to the
    // focused control, so typing / Enter in the boxes is untouched. Defined here (next to _KeyDownHandler)
    // so it shares the complete ControlKeyStates / KeyChord / ShortcutAction types.
    // The transcript overlay borrows this root too (TRANSCRIPT_OVERLAY.md §5, §3m, §3n): while it is up, Esc
    // steps back from its full screen or closes it, the transcript's own key (agentShowSessionTranscript, F4 by
    // default) closes it, F11 (toggleFullscreen) flips its full screen, and the auto-repeat of a held
    // transcript key is swallowed here on both sides of its toggle (_transcriptKeyRepeatLatchVk).
    void TerminalPage::_ManagerPaneNavPreviewKeyDown(const Windows::Foundation::IInspectable& /*sender*/, const Windows::UI::Xaml::Input::KeyRoutedEventArgs& e)
    {
        if (e.Handled())
        {
            return;
        }
        // Agentmaster (TRANSCRIPT_OVERLAY.md §3m): the transcript key's press just CLOSED the overlay (the latch is set after
        // the dispatch at the end of this handler), and the key may still be held down. Its auto-repeat key-downs would
        // reach the terminal under the closed view, whose key binding opens the view again, so they are swallowed HERE,
        // before any terminal sees them. Any other key-down ends the latch — a fresh press of the same key included, since
        // its first key-down is no repeat — so a real press is never eaten. One compare per key while no latch is set.
        if (_transcriptKeyRepeatLatchVk != 0)
        {
            if (e.KeyStatus().WasKeyDown && static_cast<uint16_t>(e.OriginalKey()) == _transcriptKeyRepeatLatchVk)
            {
                e.Handled(true);
                return;
            }
            _transcriptKeyRepeatLatchVk = 0;
        }
        // Agentmaster (transcript overlay): while the overlay is up it owns the keyboard, wherever focus
        // happens to sit. Esc closes it HERE, at the tunneling root, so it can never fall through to a
        // terminal behind the overlay — an Esc that reached claude would interrupt its turn. (An open
        // command palette / suggestions box keeps its own Esc: it is checked first.) The tab-switching
        // chords below then work on ANY page while the overlay is up, not only the Manager page: focus is
        // inside the overlay, which never forwards keys to the app — and a tab switch is what closes it.
        const bool transcriptOpen = _TranscriptOverlayIsOpen();
        if (transcriptOpen && e.OriginalKey() == Windows::System::VirtualKey::Escape &&
            !_commandPaletteIs(Visibility::Visible) && !_suggestionsControlIs(Visibility::Visible))
        {
            // The topmost thing first: an open level guide (the overlay's (i) panel) closes alone; then, in
            // full screen, Esc steps back to the card (TRANSCRIPT_OVERLAY.md §3n, the user's pick "Esc steps
            // back" — the window is given back, the remembered choice kept); the next Esc closes the overlay.
            if (!_DismissTranscriptLevelGuide() && !_LeaveTranscriptFullScreen())
            {
                _CloseTranscriptOverlay(L"esc");
            }
            e.Handled(true);
            return;
        }
        // Reliable "is the Agent Manager page on screen?" check. This handler is wired to the page Root and
        // so fires for EVERY key; while a tab is shown we must do nothing and let the focused control / a
        // terminal's own ActionMap handle the key. (When invoked from the page-root wiring this is always
        // true; it matters for the Root wiring, which is what makes these chords work from a tab header.)
        if (!_managerPageVisible && !transcriptOpen)
        {
            return;
        }
        // The page Root also sees keys for an open command palette / suggestions overlay (they render over
        // the content area, which may be the Manager page) — don't steal ctrl+tab etc. from their text box.
        if (_commandPaletteIs(Visibility::Visible) || _suggestionsControlIs(Visibility::Visible))
        {
            return;
        }
        const auto keyStatus = e.KeyStatus();
        const auto vkey = gsl::narrow_cast<WORD>(e.OriginalKey());
        const auto scanCode = gsl::narrow_cast<WORD>(keyStatus.ScanCode);
        if (!vkey && !scanCode)
        {
            return;
        }
        const auto modifiers = _GetPressedModifierKeys();
        if (modifiers.IsAltGrPressed())
        {
            return; // AltGr == Ctrl+Alt ambiguity — same guard as _KeyDownHandler
        }
        const auto actionMap = _settings.ActionMap();
        if (!actionMap)
        {
            return;
        }
        const auto cmd = actionMap.GetActionByKeyChord({
            modifiers.IsCtrlPressed(),
            modifiers.IsAltPressed(),
            modifiers.IsShiftPressed(),
            modifiers.IsWinPressed(),
            vkey,
            scanCode,
        });
        if (!cmd)
        {
            return;
        }
        // Only intercept TAB-SWITCHING actions at the tunneling stage; let everything else reach the
        // focused control so the Manager's text boxes keep their typing / Enter / caret keys.
        const auto action = cmd.ActionAndArgs().Action();
        switch (action)
        {
        case ShortcutAction::NextTab:
        case ShortcutAction::PrevTab:
        case ShortcutAction::SwitchToTab:
        // Agentmaster (TAB_TRAIL.md): Back / Forward and the tab history list leave the page for a tab too, so they must beat a
        // focused Manager box the same way.
        case ShortcutAction::AgentTabTrailBack:
        case ShortcutAction::AgentTabTrailForward:
        case ShortcutAction::AgentTabTrailList:
            break;
        // Agentmaster (TRANSCRIPT_OVERLAY.md §3m): the transcript's own key (F4 by default) pressed again CLOSES the view it
        // opened. While the view is up, every key lands in its card, which hands none on to the app — so this tunneling
        // root is the one place that sees the key in time, wherever focus sits inside the card. Only while the view is
        // OPEN: with it closed (here that means the Agent Manager page is on screen), the key belongs to the focused control
        // — a ComboBox opens its list on F4 — and the action would have no tab to act on anyway.
        case ShortcutAction::AgentShowSessionTranscript:
            if (!transcriptOpen)
            {
                return;
            }
            // The OPENING press may still be held: a held key sends its key-down again and again, and only its first press
            // acts. A repeat taken as a press would close the view, the next repeat would reach the terminal under it and
            // open the view again (one tick later), and so on — the view would blink for as long as the key is held. So the
            // repeats are swallowed here, and none reaches the card either. (The CLOSING press's repeats: the latch above.)
            if (keyStatus.WasKeyDown)
            {
                e.Handled(true);
                return;
            }
            break;
        // Agentmaster (TRANSCRIPT_OVERLAY.md §3n): Windows Terminal's full-screen key (F11 and alt+enter by default) flips
        // the TRANSCRIPT's full screen while it is open — its ⛶ button, remembered like it — instead of the window's alone:
        // the transcript's view and the window's full screen go together. Taken here and never dispatched, because the
        // action's own handler would make the window full screen behind a card that stays 94% × 84%. With the transcript
        // closed (here: the Agent Manager page) the key keeps its own meaning — the page's KeyDown runs the action as ever.
        // A held key's repeats are swallowed (each would flip it again), and the key never reaches the card.
        case ShortcutAction::ToggleFullscreen:
            if (!transcriptOpen)
            {
                return;
            }
            if (!keyStatus.WasKeyDown)
            {
                _ToggleTranscriptFullScreen(); // noexcept
            }
            e.Handled(true);
            return;
        default:
            return;
        }
        if (_actionDispatch->DoAction(cmd.ActionAndArgs()))
        {
            e.Handled(true);
            // Agentmaster (TRANSCRIPT_OVERLAY.md §3m): the transcript key just closed the view (that action is dispatched here only
            // while the view is open, and its handler then closes it) — latch the key, so its repeats are swallowed at the top of
            // this handler while it is still held.
            if (action == ShortcutAction::AgentShowSessionTranscript)
            {
                _transcriptKeyRepeatLatchVk = static_cast<uint16_t>(vkey);
            }
        }
    }

    bool TerminalPage::OnDirectKeyEvent(const uint32_t vkey, const uint8_t scanCode, const bool down)
    {
        const auto modifiers = _GetPressedModifierKeys();
        if (vkey == VK_SPACE && modifiers.IsAltPressed() && down)
        {
            if (const auto actionMap = _settings.ActionMap())
            {
                if (const auto cmd = actionMap.GetActionByKeyChord({
                        modifiers.IsCtrlPressed(),
                        modifiers.IsAltPressed(),
                        modifiers.IsShiftPressed(),
                        modifiers.IsWinPressed(),
                        gsl::narrow_cast<int32_t>(vkey),
                        scanCode,
                    }))
                {
                    return _actionDispatch->DoAction(cmd.ActionAndArgs());
                }
            }
        }
        return false;
    }

    // Method Description:
    // - Get the modifier keys that are currently pressed. This can be used to
    //   find out which modifiers (ctrl, alt, shift) are pressed in events that
    //   don't necessarily include that state.
    // - This is a copy of TermControl::_GetPressedModifierKeys.
    // Return Value:
    // - The Microsoft::Terminal::Core::ControlKeyStates representing the modifier key states.
    ControlKeyStates TerminalPage::_GetPressedModifierKeys() noexcept
    {
        const auto window = CoreWindow::GetForCurrentThread();
        // DONT USE
        //      != CoreVirtualKeyStates::None
        // OR
        //      == CoreVirtualKeyStates::Down
        // Sometimes with the key down, the state is Down | Locked.
        // Sometimes with the key up, the state is Locked.
        // IsFlagSet(Down) is the only correct solution.

        struct KeyModifier
        {
            VirtualKey vkey;
            ControlKeyStates flags;
        };

        constexpr std::array<KeyModifier, 7> modifiers{ {
            { VirtualKey::RightMenu, ControlKeyStates::RightAltPressed },
            { VirtualKey::LeftMenu, ControlKeyStates::LeftAltPressed },
            { VirtualKey::RightControl, ControlKeyStates::RightCtrlPressed },
            { VirtualKey::LeftControl, ControlKeyStates::LeftCtrlPressed },
            { VirtualKey::Shift, ControlKeyStates::ShiftPressed },
            { VirtualKey::RightWindows, ControlKeyStates::RightWinPressed },
            { VirtualKey::LeftWindows, ControlKeyStates::LeftWinPressed },
        } };

        ControlKeyStates flags;

        for (const auto& mod : modifiers)
        {
            const auto state = window.GetKeyState(mod.vkey);
            const auto isDown = WI_IsFlagSet(state, CoreVirtualKeyStates::Down);

            if (isDown)
            {
                flags |= mod.flags;
            }
        }

        return flags;
    }

    // Method Description:
    // - Discards currently pressed dead keys.
    // - This is a copy of TermControl::_ClearKeyboardState.
    // Arguments:
    // - vkey: The vkey of the key pressed.
    // - scanCode: The scan code of the key pressed.
    void TerminalPage::_ClearKeyboardState(const WORD vkey, const WORD scanCode) noexcept
    {
        std::array<BYTE, 256> keyState;
        if (!GetKeyboardState(keyState.data()))
        {
            return;
        }

        // As described in "Sometimes you *want* to interfere with the keyboard's state buffer":
        //   http://archives.miloush.net/michkap/archive/2006/09/10/748775.html
        // > "The key here is to keep trying to pass stuff to ToUnicode until -1 is not returned."
        std::array<wchar_t, 16> buffer;
        while (ToUnicodeEx(vkey, scanCode, keyState.data(), buffer.data(), gsl::narrow_cast<int>(buffer.size()), 0b1, nullptr) < 0)
        {
        }
    }

    // Method Description:
    // - Configure the AppKeyBindings to use our ShortcutActionDispatch and the updated ActionMap
    //    as the object to handle dispatching ShortcutAction events.
    // Arguments:
    // - bindings: An IActionMapView object to wire up with our event handlers
    void TerminalPage::_HookupKeyBindings(const IActionMapView& actionMap) noexcept
    {
        _bindings->SetDispatch(*_actionDispatch);
        _bindings->SetActionMap(actionMap);
    }

    // Method Description:
    // - Register our event handlers with our ShortcutActionDispatch. The
    //   ShortcutActionDispatch is responsible for raising the appropriate
    //   events for an ActionAndArgs. WE'll handle each possible event in our
    //   own way.
    // Arguments:
    // - <none>
    void TerminalPage::_RegisterActionCallbacks()
    {
        // Hook up the ShortcutActionDispatch object's events to our handlers.
        // They should all be hooked up here, regardless of whether or not
        // there's an actual keychord for them.
#define ON_ALL_ACTIONS(action) HOOKUP_ACTION(action);
        ALL_SHORTCUT_ACTIONS
        INTERNAL_SHORTCUT_ACTIONS
#undef ON_ALL_ACTIONS
    }

    // Method Description:
    // - Get the title of the currently focused terminal control. If this tab is
    //   the focused tab, then also bubble this title to any listeners of our
    //   TitleChanged event.
    // Arguments:
    // - tab: the Tab to update the title for.
    void TerminalPage::_UpdateTitle(const Tab& tab)
    {
        if (tab == _GetFocusedTab())
        {
            TitleChanged.raise(*this, nullptr);
        }
        // Agentmaster: a Claude session's title is one value (Explorer name == tab title ==
        // persisted record). Title changes on a Claude tab are user renames -> mirror them back
        // into the registry. No-op for non-Claude tabs and for our own pin/sync writes.
        _SyncClaudeTitleFromTab(tab);

        // Agentmaster: a title may have gained/lost embedded newlines (a multi-line rename), changing
        // the tallest tab in the strip — re-reserve a consistent row height across all tabs so it
        // doesn't snap taller/shorter as that tab scrolls in and out of view.
        _UpdateReservedTabTitleLines();
    }

    // Method Description:
    // - Connects event handlers to the TermControl for events that we want to
    //   handle. This includes:
    //    * the Copy and Paste events, for setting and retrieving clipboard data
    //      on the right thread
    // Arguments:
    // - term: The newly created TermControl to connect the events for
    void TerminalPage::_RegisterTerminalEvents(TermControl term)
    {
        term.RaiseNotice({ this, &TerminalPage::_ControlNoticeRaisedHandler });

        term.WriteToClipboard({ get_weak(), &TerminalPage::_copyToClipboard });
        term.PasteFromClipboard({ this, &TerminalPage::_PasteFromClipboardHandler });

        term.OpenHyperlink({ this, &TerminalPage::_OpenHyperlinkHandler });

        // Add an event handler for when the terminal or tab wants to set a
        // progress indicator on the taskbar
        term.SetTaskbarProgress({ get_weak(), &TerminalPage::_SetTaskbarProgressHandler });

        term.ConnectionStateChanged({ get_weak(), &TerminalPage::_ConnectionStateChangedHandler });

        term.PropertyChanged([weakThis = get_weak()](auto& /*sender*/, auto& e) {
            if (auto page{ weakThis.get() })
            {
                if (e.PropertyName() == L"BackgroundBrush")
                {
                    page->_updateThemeColors();
                }
            }
        });

        term.ShowWindowChanged({ get_weak(), &TerminalPage::_ShowWindowChangedHandler });
        term.SearchMissingCommand({ get_weak(), &TerminalPage::_SearchMissingCommandHandler });
        term.WindowSizeChanged({ get_weak(), &TerminalPage::_WindowSizeChanged });

        // Don't even register for the event if the feature is compiled off.
        if constexpr (Feature_ShellCompletions::IsEnabled())
        {
            term.CompletionsChanged({ get_weak(), &TerminalPage::_ControlCompletionsChangedHandler });
        }
        winrt::weak_ref<TermControl> weakTerm{ term };
        term.ContextMenu().Opening([weak = get_weak(), weakTerm](auto&& sender, auto&& /*args*/) {
            if (const auto& page{ weak.get() })
            {
                page->_PopulateContextMenu(weakTerm.get(), sender.try_as<MUX::Controls::CommandBarFlyout>(), false);
            }
        });
        term.SelectionContextMenu().Opening([weak = get_weak(), weakTerm](auto&& sender, auto&& /*args*/) {
            if (const auto& page{ weak.get() })
            {
                page->_PopulateContextMenu(weakTerm.get(), sender.try_as<MUX::Controls::CommandBarFlyout>(), true);
            }
        });
        if constexpr (Feature_QuickFix::IsEnabled())
        {
            term.QuickFixMenu().Opening([weak = get_weak(), weakTerm](auto&& sender, auto&& /*args*/) {
                if (const auto& page{ weak.get() })
                {
                    page->_PopulateQuickFixMenu(weakTerm.get(), sender.try_as<Controls::MenuFlyout>());
                }
            });
        }
    }

    // Method Description:
    // - Connects event handlers to the Tab for events that we want to
    //   handle. This includes:
    //    * the TitleChanged event, for changing the text of the tab
    //    * the Color{Selected,Cleared} events to change the color of a tab.
    // Arguments:
    // - hostingTab: The Tab that's hosting this TermControl instance
    void TerminalPage::_RegisterTabEvents(Tab& hostingTab)
    {
        auto weakTab{ hostingTab.get_weak() };
        auto weakThis{ get_weak() };
        // PropertyChanged is the generic mechanism by which the Tab
        // communicates changes to any of its observable properties, including
        // the Title
        hostingTab.PropertyChanged([weakTab, weakThis](auto&&, const WUX::Data::PropertyChangedEventArgs& args) {
            auto page{ weakThis.get() };
            auto tab{ weakTab.get() };
            if (page && tab)
            {
                const auto propertyName = args.PropertyName();
                if (propertyName == L"Title")
                {
                    page->_UpdateTitle(*tab);
                }
                else if (propertyName == L"Content")
                {
                    if (*tab == page->_GetFocusedTab())
                    {
                        const auto children = page->_tabContent.Children();

                        children.Clear();
                        if (auto content = tab->Content())
                        {
                            page->_tabContent.Children().Append(std::move(content));
                        }

                        tab->Focus(FocusState::Programmatic);
                    }
                }
            }
        });

        // Add an event handler for when the terminal or tab wants to set a
        // progress indicator on the taskbar
        hostingTab.TaskbarProgressChanged({ get_weak(), &TerminalPage::_SetTaskbarProgressHandler });

        hostingTab.RestartTerminalRequested({ get_weak(), &TerminalPage::_restartPaneConnection });

        // Agentmaster: a Claude tab's color is shared by every tab in its working directory. When
        // the user changes it (color picker / setTabColor action -> SetRuntimeTabColor), mirror it
        // onto the dir's other tabs and persist it per directory.
        hostingTab.TabColorChanged([weakTab, weakThis]() {
            auto page{ weakThis.get() };
            auto tab{ weakTab.get() };
            if (page && tab)
            {
                page->_OnClaudeTabColorChanged(*tab);
            }
        });

        // Agentmaster: context-menu "Move to start" / "Move to end" -> relocate the tab to the
        // first slot / the last slot.
        hostingTab.MoveTabToStartRequested([weakTab, weakThis]() {
            auto page{ weakThis.get() };
            auto tab{ weakTab.get() };
            if (page && tab)
            {
                page->_MoveTabToEdge(tab, false);
            }
        });
        hostingTab.MoveTabToEndRequested([weakTab, weakThis]() {
            auto page{ weakThis.get() };
            auto tab{ weakTab.get() };
            if (page && tab)
            {
                page->_MoveTabToEdge(tab, true);
            }
        });

        // Agentmaster: context-menu "New Session Here" -> spawn a managed agent session in THIS tab's
        // working directory (a new, independent conversation). Pick the dir: a managed Claude/Codex
        // tab uses its EFFECTIVE work dir (EffectiveWorkingDir — the inferred dir under the Inferred
        // tab-color mode, else its recorded workingDir; a claude/codex tab emits no OSC cwd, so the
        // live control cwd would be empty), matching the Manager's Open-New-Session-Here; otherwise
        // the live OSC-reported cwd of the active control (a shell tab 'cd'd somewhere). Spawn the
        // SAME agent kind the tab hosts — Codex for a managed codex tab, else Claude (the default
        // for shells / unmanaged tabs). An empty dir falls back to %USERPROFILE% inside the launch
        // seam. `model` is the launch-model picker's per-LAUNCH `--model <id>` pick from the item's
        // submenu ("" = Default; a Codex tab only ever shows the plain item, which sends "").
        hostingTab.NewSessionHereRequested([weakTab, weakThis](winrt::hstring model) {
            auto page{ weakThis.get() };
            auto tab{ weakTab.get() };
            if (!page || !tab)
            {
                return;
            }
            std::wstring dir;
            bool codex = false;
            if (const auto sid = page->_ClaudeSessionForTab(*tab); !sid.empty() && page->_sessionRegistry)
            {
                if (const auto s = page->_sessionRegistry->Get(sid))
                {
                    dir = ::Agentmaster::EffectiveWorkingDir(page->_appSettings.tabColorMode, *s);
                    codex = (s->kind == ::Agentmaster::AgentKind::Codex);
                }
            }
            if (dir.empty())
            {
                if (const auto ctrl = tab->GetActiveTerminalControl())
                {
                    if (const auto wd = ctrl.WorkingDirectory(); Utils::IsValidDirectory(wd.c_str()))
                    {
                        dir = std::wstring{ wd };
                    }
                }
            }
            // Place the new session's tab right next to the tab whose menu was used ("Here"):
            // clickedIndex+1, not the end.
            const uint32_t insertPosition = tab->TabViewIndex() + 1;
            if (codex)
            {
                // A codex spawn takes no --model (`model` is always "" here — the Codex form of the
                // menu is the plain item, which sends empty).
                page->_SpawnCodexSession(winrt::hstring{ dir }, winrt::hstring{}, insertPosition);
            }
            else
            {
                page->_SpawnClaudeSession(winrt::hstring{ dir }, winrt::hstring{}, insertPosition, model);
            }
        });

        // Agentmaster (launch-model picker): context-menu "Fork session ▸ <model>" -> fork THIS tab's
        // managed Claude session starting on that model ("" = Default). Raised ONLY by the submenu form,
        // which the flyout-Opening handler shows solely for a managed CLAUDE tab — so the session lookup
        // here always resolves; a stale menu race (the session archived between open and click) just
        // no-ops. Mirrors the plain item's path (_duplicateTabClicked -> DuplicateTab action ->
        // _DuplicateTab -> _ForkManagedSessionById) with the same clickedIndex+1 placement, plus the pick.
        hostingTab.ForkSessionRequested([weakTab, weakThis](winrt::hstring model) {
            auto page{ weakThis.get() };
            auto tab{ weakTab.get() };
            if (!page || !tab)
            {
                return;
            }
            if (const auto sid = page->_ClaudeSessionForTab(*tab); !sid.empty())
            {
                // HOOKS.md "Interrupted turns": asked first when the session is in the middle of a turn.
                ForkLaunchRequest request;
                request.sourceId = sid;
                request.managed = true;
                request.model = std::wstring{ model };
                request.insertPosition = tab->TabViewIndex() + 1;
                request.origin = L"tab-menu";
                page->_ForkAskingAboutRunningTurn(std::move(request));
            }
        });

        // Agentmaster: context-menu "Mark Unread" -> flash THIS tab's red attention ring until the user
        // visits (switches to) it. Resolve the managed session and route to _MarkSessionUnread, which
        // forces the flash even when this IS the currently-focused tab (the automatic active-tab skip is
        // bypassed); only a leave-then-return (a switch back) clears it. No-op on a non-session tab (the
        // item is hidden there anyway — see the flyout Opening handler below).
        hostingTab.MarkUnreadRequested([weakTab, weakThis]() {
            auto page{ weakThis.get() };
            auto tab{ weakTab.get() };
            if (!page || !tab)
            {
                return;
            }
            if (const auto sid = page->_ClaudeSessionForTab(*tab); !sid.empty())
            {
                page->_MarkSessionUnread(sid);
            }
        });

        // Agentmaster: context-menu "Open In Explorer" -> open THIS tab's managed session's EFFECTIVE
        // working directory (the inferred dir while it infers, else the launch cwd) in explorer.exe,
        // through the SAME shared OpenSessionFolder action the per-tab overlay's Open Path folder button
        // runs — so the tab menu and the overlay always open the same folder. No-op on a non-session tab
        // (the item is hidden there anyway — see the flyout Opening handler below).
        hostingTab.OpenInExplorerRequested([weakTab, weakThis]() {
            auto page{ weakThis.get() };
            auto tab{ weakTab.get() };
            if (!page || !tab || !page->_sessionRegistry)
            {
                return;
            }
            if (const auto sid = page->_ClaudeSessionForTab(*tab); !sid.empty())
            {
                OpenSessionFolder(*page->_sessionRegistry, sid, static_cast<int>(page->_appSettings.tabColorMode));
            }
        });

        // Agentmaster (transcript overlay): context-menu "Show Transcript" (below "Copy >") or "Copy >
        // Transcript > Show" -> open THIS tab's managed session transcript in the reading view laid over
        // the window — whichever tab or page is on screen ("wherever you are"; the right-clicked tab need
        // not be the selected one). No-op on a non-session tab (both items are hidden there anyway).
        hostingTab.ShowTranscriptRequested([weakTab, weakThis]() {
            auto page{ weakThis.get() };
            auto tab{ weakTab.get() };
            if (!page || !tab)
            {
                return;
            }
            if (const auto sid = page->_ClaudeSessionForTab(*tab); !sid.empty())
            {
                page->_ShowTranscriptOverlayForSession(sid, L"tab menu");
            }
        });

        // Agentmaster (Waiting-for-you + Error triage): context-menu "Move to Idle/Done" / "Move to
        // Waiting-for-you" -> move THIS tab's managed session between the WaitingForInput/Error and
        // Idle/Done triage states (an Error demote is the error DISMISSAL). The tab-menu twin of the
        // Manager board card's "Move to Idle/Done" plus its reverse. The page re-derives the direction
        // from the session's LIVE state (the menu label was fixed at flyout-open), so a turn that advanced
        // since then is never mis-moved. Explicitly separate from "Mark Unread" (no sticky flag, no ring
        // flash). No-op on a non-session tab (the item is hidden there — see the Opening handler below).
        hostingTab.TriageMoveRequested([weakTab, weakThis]() {
            auto page{ weakThis.get() };
            auto tab{ weakTab.get() };
            if (!page || !tab)
            {
                return;
            }
            if (const auto sid = page->_ClaudeSessionForTab(*tab); !sid.empty())
            {
                page->_MoveSessionTriageState(sid);
            }
        });

        // Agentmaster (FAVORITES.md): context-menu "Favorite"/"Unfavorite" -> toggle THIS tab's session
        // star (the SessionStore "favorite" key), the SAME durable star the Sessions page's ★ column
        // sets. No-op on a non-session tab (the item is hidden there — see the flyout Opening handler).
        hostingTab.FavoriteRequested([weakTab, weakThis]() {
            auto page{ weakThis.get() };
            auto tab{ weakTab.get() };
            if (!page || !tab)
            {
                return;
            }
            if (const auto sid = page->_ClaudeSessionForTab(*tab); !sid.empty())
            {
                page->_ToggleSessionFavorite(sid);
            }
        });

        // Agentmaster (bookmark tags): context-menu "Tag" -> open the tag panel for THIS tab's managed
        // session (name a new tag / toggle existing ones), anchored under the tab. No-op on a
        // non-session tab (the item is hidden there — see the flyout Opening handler below).
        hostingTab.TagEditorRequested([weakTab, weakThis]() {
            auto page{ weakThis.get() };
            auto tab{ weakTab.get() };
            if (!page || !tab)
            {
                return;
            }
            page->_OpenTagEditorForTab(*tab);
        });

        // Agentmaster (AI_TITLES.md §13): context-menu "Rename Automatically" -> the AI writes THIS tab's session a new title; the
        // tab's title pulses until it is in. A tab whose session went away while the menu was open does nothing. Noexcept.
        hostingTab.AutoRenameRequested([weakTab, weakThis]() {
            auto page{ weakThis.get() };
            auto tab{ weakTab.get() };
            if (!page || !tab)
            {
                return;
            }
            page->_RenameSessionAutomatically(page->_ClaudeSessionForTab(*tab), L"tab menu");
        });

        // Agentmaster (SESSION_NOTES.md §3a): context-menu "Set Note… (F3)" / "Edit Note… (F3)" -> open the note editor card for
        // THIS tab's managed session, under the tab. No-op on a non-session tab (the item is hidden there — see the flyout
        // Opening handler below). Contained (Rule #18): a failed open costs this click, never the window.
        hostingTab.NoteEditorRequested([weakTab, weakThis]() {
            auto page{ weakThis.get() };
            auto tab{ weakTab.get() };
            if (!page || !tab)
            {
                return;
            }
            try
            {
                page->_OpenNoteEditorForTab(*tab);
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"tab menu: Set Note");
            }
        });

        // Agentmaster (bookmark tags): hovering a header bookmark badge -> the rich tag hover panel
        // (every session carrying the tag, title + status dot; a live row's click jumps to its tab).
        // The page owns the popup + the hover-intent timers; the header only announces enter/leave.
        hostingTab.TagBadgeHoverBegin([weakThis](const winrt::hstring& tag, const WUX::UIElement& anchor) {
            if (auto page{ weakThis.get() })
            {
                page->_OnTagBadgeHoverBegin(tag, anchor);
            }
        });
        hostingTab.TagBadgeHoverEnd([weakThis]() {
            if (auto page{ weakThis.get() })
            {
                page->_OnTagBadgeHoverEnd();
            }
        });

        // Agentmaster (tab title fit): the tab's rename box opened or closed -> re-apply THIS tab's width
        // bounds. _ApplyTabSizingToTab reads the header's InRename() and, in an Equal-width strip, holds the
        // SELECTED tab at the maximum tab width while the box is open (RenamingTabWidth), then drops the hold
        // on close. It catches + logs its own failures (Rule #18), so nothing escapes this XAML-event path.
        // Agentmaster (tab-strip reveal): then keep the box on screen. The strip ignores bring-into-view
        // requests (_EnsureTabStripScrollViewer), so neither the box taking focus nor the hold widening the
        // tab scrolls it into view any more; _TrackRenamingTabInStrip reveals the tab now and after every size
        // change while the box stays open, and stops on close. Runs AFTER the sizing on purpose: the hold's
        // new width is then already set, and its layout pass raises the SizeChanged that is followed.
        // _TrackRenamingTabInStrip never throws either (CATCH_LOG).
        hostingTab.RenamerOpenChanged([weakTab, weakThis]() {
            auto page{ weakThis.get() };
            auto tab{ weakTab.get() };
            if (!page || !tab)
            {
                return;
            }
            if (const auto heldWidth = page->_ApplyTabSizingToTab(tab->TabViewItem()); heldWidth > 0)
            {
                // A hold is a user-visible width jump: one line per rename makes it checkable in hooks.log
                // (a rename is a deliberate gesture, so this never floods). The close logs nothing: the
                // hold simply ends, and the commit itself is already in the "[nav] rename" line.
                ::Agentmaster::AppendStateLog(L"hooks.log",
                                              L"[tab-size] rename: " + page->_DescribeTabForLog(*tab) +
                                                  L" held at " + std::to_wstring(heldWidth) +
                                                  L" px while its rename box is open (Equal width)\n");
            }
            page->_TrackRenamingTabInStrip(*tab);
        });

        // Agentmaster (eager-init): context-menu "Activate Tab" -> start this tab's DORMANT session's
        // claude IN PLACE (no focus change). _ActivateDormantSession is a no-op if it already started.
        hostingTab.ActivateSessionRequested([weakTab, weakThis]() {
            auto page{ weakThis.get() };
            auto tab{ weakTab.get() };
            if (!page || !tab)
            {
                return;
            }
            if (const auto sid = page->_ClaudeSessionForTab(*tab); !sid.empty())
            {
                page->_ActivateDormantSession(sid);
            }
        });

        // Agentmaster (deactivate): context-menu "Deactivate ▸ ..." -> park this tab / every other
        // managed tab / EVERY managed tab in this window back in the DORMANT waiting-for-focus state a
        // freshly reopened window's tabs sit in — claude shut down, the tab kept exactly where it is,
        // the conversation resuming the moment the tab is focused or activated. scope: 0 == this tab ·
        // 1 == other tabs · 2 == all tabs · 3 == tabs to the left · 4 == tabs to the right · 5 == of
        // same folder · 6 == other of same folder (Tab.h's kDeactivateScope* codes — the "Close ▸"
        // submenu's scopes; the two folder ones reach every window, see _DeactivateTabsFromMenu) ·
        // 7 == the Idle tabs ("Deactivate All Idle Tabs") · 8 == the Waiting-for-you tabs ("Deactivate All
        // Waiting-for-you", 2026-11-04). Those two STATE scopes have no Close twin and go through
        // _DeactivateStateTabsAsking: it asks "This window / All windows" first when other windows hold tabs in
        // that state too (the user's request of 2026-10-24), and parks this window's (_StateTabsToDeactivate) at
        // once otherwise. _DeactivateStateScopeFor is the one test of "a state scope", so a third one needs no
        // change here.
        hostingTab.DeactivateTabsRequested([weakTab, weakThis](int32_t scope) {
            auto page{ weakThis.get() };
            auto tab{ weakTab.get() };
            if (page && tab)
            {
                if (_DeactivateStateScopeFor(scope))
                {
                    page->_DeactivateStateTabsAsking(*tab, scope, L"tab menu");
                }
                else
                {
                    page->_DeactivateTabsFromMenu(*tab, scope);
                }
            }
        });

        // Agentmaster: context-menu "Close > Close tabs to the left" -> close every tab to the left
        // of this one. The mirror of the upstream "Close tabs to the right" (CloseTabsAfter) action,
        // routed through _CloseTabsBefore -> _RemoveTabs so it shares the aggregate confirmation, the
        // per-session archive bookkeeping, and the pinned-Manager-tab skip.
        hostingTab.CloseTabsBeforeRequested([weakTab, weakThis]() {
            auto page{ weakThis.get() };
            auto tab{ weakTab.get() };
            if (page && tab)
            {
                page->_CloseTabsBefore(*tab);
            }
        });

        // Agentmaster: context-menu "Close > Close all tabs" -> close EVERY tab in this window. Routed
        // through _CloseAllTabs -> _RemoveTabs so it shares the aggregate confirmation, the per-session
        // archive bookkeeping, and the pinned-Manager-tab skip (the Manager tab survives).
        hostingTab.CloseAllTabsRequested([weakThis]() {
            if (auto page{ weakThis.get() })
            {
                page->_CloseAllTabs(/*favoriteFirst*/ false);
            }
        });

        // Agentmaster (FAVORITES.md): context-menu "Close > ★ Favorite & close all tabs" -> star every
        // managed session, then close every tab. favoriteFirst makes _RemoveTabs pre-commit the favorite
        // disposition (a 2-button confirm) instead of re-offering "★ Favorite & Close All" in the dialog.
        hostingTab.FavoriteAndCloseAllTabsRequested([weakThis]() {
            if (auto page{ weakThis.get() })
            {
                page->_CloseAllTabs(/*favoriteFirst*/ true);
            }
        });

        // Agentmaster: context-menu "Close > Of Same Folder" -> close EVERY live managed session sharing
        // THIS tab's session's EFFECTIVE work dir (inferred -> cwd), cross-window, after one confirm
        // listing the titles. Routes through the SAME _ConfirmAndCloseClaudeSessionsInFolder the Manager
        // board/tree "Close > Of Same Folder" uses (excludeId empty = include this session). No-op on a
        // non-session tab (the items are hidden there — see the flyout Opening handler below).
        hostingTab.CloseSessionsOfSameFolderRequested([weakTab, weakThis]() {
            auto page{ weakThis.get() };
            auto tab{ weakTab.get() };
            if (!page || !tab || !page->_sessionRegistry)
            {
                return;
            }
            if (const auto sid = page->_ClaudeSessionForTab(*tab); !sid.empty())
            {
                if (const auto info = page->_sessionRegistry->Get(sid))
                {
                    const auto folder = ::Agentmaster::EffectiveWorkingDir(page->_appSettings.tabColorMode, *info);
                    page->_ConfirmAndCloseClaudeSessionsInFolder(winrt::hstring{ folder }, winrt::hstring{});
                }
            }
        });

        // Agentmaster: context-menu "Close > Other of Same Folder" -> the same folder batch MINUS this
        // tab's session (it stays open) — excludeId == this session's id.
        hostingTab.CloseOtherSessionsOfSameFolderRequested([weakTab, weakThis]() {
            auto page{ weakThis.get() };
            auto tab{ weakTab.get() };
            if (!page || !tab || !page->_sessionRegistry)
            {
                return;
            }
            if (const auto sid = page->_ClaudeSessionForTab(*tab); !sid.empty())
            {
                if (const auto info = page->_sessionRegistry->Get(sid))
                {
                    const auto folder = ::Agentmaster::EffectiveWorkingDir(page->_appSettings.tabColorMode, *info);
                    page->_ConfirmAndCloseClaudeSessionsInFolder(winrt::hstring{ folder }, winrt::hstring{ sid });
                }
            }
        });

        // Agentmaster: context-menu "Copy > <field>" -> copy that field of the managed session hosting
        // THIS tab, through the SAME shared CopySessionField action the per-tab overlay's copy button and
        // the Manager's Copy submenu use (so the three copy menus can never drift). `which` is the copy-menu
        // code (see AgentCopyActions.h). A no-op when the tab isn't a managed session (its submenu is hidden
        // there anyway — see the Opening handler below). The Summary case (6) renders with this window's
        // GLOBAL summary-panel flags so a copied Summary matches what the panels show.
        hostingTab.CopySessionFieldRequested([weakTab, weakThis](int32_t which) {
            auto page{ weakThis.get() };
            auto tab{ weakTab.get() };
            if (!page || !tab || !page->_sessionRegistry)
            {
                return;
            }
            const auto sid = page->_ClaudeSessionForTab(*tab);
            if (sid.empty())
            {
                return;
            }
            CopySessionField(*page->_sessionRegistry, sid, which, DispatcherQueue::GetForCurrentThread(),
                             page->_appSettings.summaryPanelWrapNewlines, page->_appSettings.summaryPanelTruncate,
                             static_cast<int>(page->_appSettings.tabColorMode),
                             // "Copy Current Prompt" (case 7): THIS window hosts the tab, so it can read
                             // the unsent draft out of the live buffer (wrapped — an unreadable control
                             // just yields "", and the copy falls back to the observer's recorded draft).
                             [weakThis, sid]() -> std::wstring {
                                 auto p{ weakThis.get() };
                                 return p ? p->_ReadLiveDraftForSession(sid) : std::wstring{};
                             });
        });

        // Agentmaster (tab color modes — NoColor/"Remove colors"): seed the picker state the moment
        // the tab exists, so a tab created WHILE the mode is active refuses the openTabColorPicker
        // action even before its context menu is ever opened (the Opening refresh below re-asserts
        // it; the _ReapplyManagedTabColors sweep re-asserts it on a mode change).
        hostingTab.SetColorPickerEnabled(_appSettings.tabColorMode != ::Agentmaster::TabColorMode::NoColor);

        // Agentmaster: the "Copy >" submenu is session-only — show it exactly where the per-tab overlay's
        // copy button appears (a managed Claude/Codex tab), never on a plain shell / Manager tab. A tab's
        // session binding can change after the menu is built (a '+' shell tab becomes a claude when you run
        // it), so resolve visibility at flyout-open via _ClaudeSessionForTab (a cheap _claudeTabs reverse
        // lookup), mirroring how the term-control context menu is populated on Opening.
        if (const auto flyout = hostingTab.TabViewItem().ContextFlyout())
        {
            flyout.Opening([weakTab, weakThis](auto&&, auto&&) {
                auto page{ weakThis.get() };
                auto tab{ weakTab.get() };
                if (page && tab)
                {
                    // The lines are made ready by _PrepareTabContextMenu, which the notification card's copy of this menu
                    // shares (NOTIFICATIONS.md §11.5, the card's right click), so a tab and its card show the same menu.
                    page->_PrepareTabContextMenu(*tab);
                }
            });
        }
    }

    // Agentmaster: make THIS tab's context menu ready to show: which session lines show, their labels, the launch-model
    // submenus, the Filter lines and the grays, read from the session and the settings as they are now. Two callers: the
    // tab menu's own Opening (every right click on the tab, wired in _RegisterTabEvents above), and the notification card's
    // right click, which shows a COPY of the menu made ready here (_ShowTabMenuOnNotificationCard, NOTIFICATIONS.md §11.5:
    // the tab's menu itself belongs to the tab's window for good), so both always show the same lines. UI thread.
    //   tab     - the tab whose menu is made ready (any tab of this window; a shell tab gets every session line hidden).
    //   returns - nothing.
    //   throws  - what its setters' XAML writes throw (winrt::hresult_error) and std::bad_alloc: the Opening lets that reach
    //             XAML as it always did, and the card's caller contains it.
    // PRESSURE_POINTS.md item 4 (stage 3): a tab's menu lines are built at its FIRST open, so this builds them first
    // (Tab::EnsureContextMenu, once per tab, noexcept): the tab's own Opening may run after this one, and the card's copy
    // reads the lines right after this returns. Every setter below needs the lines (each skips while they do not exist).
    void TerminalPage::_PrepareTabContextMenu(Tab& tab)
    {
        tab.EnsureContextMenu();
        const auto sid = _ClaudeSessionForTab(tab);
        const bool isSession = !sid.empty();
        // Agentmaster: resolve the session's agent so the "Copy >" submenu offers ONLY the
        // matching launch-CLI item (Codex CLI for a Codex session, Claude CLI otherwise).
        // Agentmaster (deactivate): also capture whether it is ADOPTED (external) — the
        // "Deactivate ▸" submenu below hides for those (their ConPTY is the user's shell).
        bool isCodex = false;
        bool isExternal = false;
        if (isSession && _sessionRegistry)
        {
            if (const auto info = _sessionRegistry->Get(sid))
            {
                isCodex = info->kind == ::Agentmaster::AgentKind::Codex;
                isExternal = info->external;
            }
        }
        tab.SetAgentCopyMenuVisible(isSession, isCodex);
        // Agentmaster (launch-model picker): (re)populate the "New Session Here" AND
        // "Fork session" model submenus from the LIVE settings list each open — the cog
        // edits it without a restart, and the tab's agent kind picks each form (a Codex
        // tab keeps both plain items: the models are Claude models, and neither a codex
        // spawn nor `codex fork` takes --model; a shell tab gets the New-Session submenu
        // — spawning Claude in its cwd — but keeps the plain "Fork session", which for it
        // is really WT's duplicate-tab). The Tab change-gates the rebuilds, so an
        // unchanged list costs only the one parse.
        const auto launchModels = ::Agentmaster::LaunchMenuEntries(_appSettings.launchModels);
        // The "Specify..." item's opener is the PAGE's prompt (a Tab has no visual root
        // of its own to host a modal in) — handed over here so the tab menu's submenus
        // show the very same card the Manager and Sessions surfaces do. Same for the
        // PRESETS "Add presets…" item: the page's opener, decided here at flyout-open
        // (empty while the user has any preset, so the item is left out).
        const auto addPresets = _AddPresetsOpener();
        tab.SetNewSessionModels(launchModels, isCodex, _ModelSpecifyOpener(), addPresets);
        tab.SetForkSessionModels(launchModels, isSession && !isCodex, _ModelSpecifyOpener(), addPresets);
        tab.SetAgentMarkUnreadVisible(isSession); // Agentmaster: "Mark Unread" is session-only too
        tab.SetAgentOpenInExplorerVisible(isSession); // Agentmaster: "Open In Explorer" is session-only too (opens the session's EFFECTIVE work dir — inferred → cwd — like the overlay Open Path)
        tab.SetAgentFavoriteState(isSession, isSession && ::Agentmaster::IsSessionFavorite(sid)); // Agentmaster (FAVORITES.md): session-only; label reflects the current star
        tab.SetAgentTagVisible(isSession); // Agentmaster (bookmark tags): "Tag" is session-only too
        // Agentmaster (AI_TITLES.md §13): "Rename Automatically" right under Rename — a Claude session only (a title is written
        // from a Claude Code conversation), grayed while a new title for it is on its way.
        tab.SetAgentAutoRenameState(isSession && !isCodex, isSession && !::Agentmaster::AiRetitleInProgress(sid));
        // Agentmaster (SESSION_NOTES.md §3a): "Set Note… (F3)" right under the renames — session-only; its label says
        // "Edit Note…" once the session has a note (one record-cache read per open, like the ★ above).
        tab.SetAgentNoteState(isSession, isSession && !::Agentmaster::GetSessionNote(sid).text.empty());
        // Agentmaster (SIDE_PANEL.md §2l "The tab menu's Filter"; the user's request of 2026-11-14): "Filter ▸"
        // right under Tags — the side panel card menu's Filter lines for THIS tab's session (its folder and the
        // folders above it, its state, its tags, its branch, its fork family; Pause / Resume and Clear while the
        // panel's filter row holds a chip), filled now from the session and the filter as they are, and hidden on
        // a tab with no managed session (sid empty), like Tags. Never throws (a failure hides the line, logged).
        _SidePanelFillTabFilterMenu(tab, sid);
        // Agentmaster (tab color modes — NoColor/"Remove colors"): NO tab can be
        // recolored while the mode loads no colors — shell and Manager tabs included
        // ("remove colors" is strip-wide; a color set anyway would only be parked by
        // the _OnClaudeTabColorChanged chokepoint). Refresh the gray at open — the
        // GLOBAL mode can change after the sweep/seed that last set it.
        tab.SetColorPickerEnabled(_appSettings.tabColorMode != ::Agentmaster::TabColorMode::NoColor);
        // Agentmaster (eager-init): "Activate Tab" — shown ONLY when this session is DORMANT (its
        // claude hasn't started: the control is still NotConnected). Read the live control state
        // (the authority), so a tab that started since the last reconcile stops offering it.
        bool dormant = false;
        if (isSession)
        {
            if (const auto ctrl = _ControlForSession(sid))
            {
                dormant = ctrl.ConnectionState() == winrt::Microsoft::Terminal::TerminalConnection::ConnectionState::NotConnected;
            }
        }
        tab.SetAgentActivateVisible(dormant);
        // Agentmaster (Waiting-for-you + Error triage): the status-adaptive "Move to Idle/Done" /
        // "Move to Waiting-for-you" item — shown only when this session is in a triage state.
        // Waiting-for-you -> offer the demote ("Move to Idle/Done"); Error -> offer the same
        // demote as the error DISMISSAL (error-specific tooltip); Idle/Done -> offer the plain
        // promote ("Move to Waiting-for-you"); Running / NeedsApproval -> hidden.
        bool triageVisible = false;
        bool triageToIdle = false;
        bool triageFromError = false;
        if (isSession && _sessionRegistry)
        {
            if (const auto triageInfo = _sessionRegistry->Get(sid))
            {
                switch (triageInfo->state)
                {
                case ::Agentmaster::SessionState::WaitingForInput:
                    triageVisible = true;
                    triageToIdle = true;
                    break;
                case ::Agentmaster::SessionState::Error:
                    triageVisible = true;
                    triageToIdle = true;
                    triageFromError = true;
                    break;
                case ::Agentmaster::SessionState::Idle:
                case ::Agentmaster::SessionState::Done:
                    triageVisible = true;
                    triageToIdle = false;
                    break;
                default:
                    break;
                }
            }
        }
        tab.SetAgentTriageMoveState(triageVisible, triageToIdle, triageFromError);
        // Agentmaster (FAVORITES.md): "★ Favorite & close all tabs" is a WINDOW-scope action —
        // show it whenever this window hosts >=1 managed session (not just when THIS tab is one),
        // since it stars every session in the window. Nothing to favorite otherwise -> hidden.
        tab.SetFavoriteAndCloseAllVisible(_WindowHasManagedSession());
        // Agentmaster: "Close > Of Same Folder" / "Other of Same Folder" are session-scoped
        // (they close every live session sharing THIS session's effective work dir) — shown
        // only when this tab IS a managed session.
        tab.SetAgentFolderCloseVisible(isSession);
        // Agentmaster (deactivate): the "Deactivate ▸" submenu directly above "Close ▸" —
        // shown for a managed session tab, but never an ADOPTED one (its ConPTY hosts the
        // user's own shell — not ours to swap a dormant connection into). `dormant`
        // (computed above for "Activate Tab") grays its "Deactivate Tab" item when this
        // session is already parked; the batch items stay clickable (other tabs may run).
        tab.SetAgentDeactivateState(isSession && !isExternal, dormant);
        // Agentmaster (deactivate — "Deactivate All Idle Tabs" and, since 2026-11-04, "Deactivate All
        // Waiting-for-you"): each grayed while no window holds a tab it would park — this window's list
        // (_StateTabsToDeactivate, the one the click acts on) or the other windows' (_StateSessionsElsewhere,
        // which the click offers under "All windows"; read only when this window has none), both through
        // _AnyStateTabToDeactivate with the item's state, the gate the session menu's provider uses too.
        // Counted only when the submenu shows at all, so a shell or adopted tab's menu pays nothing for
        // either.
        if (isSession && !isExternal)
        {
            tab.SetAgentDeactivateIdleEnabled(_AnyStateTabToDeactivate(::Agentmaster::SessionState::Idle));
            tab.SetAgentDeactivateWaitingEnabled(_AnyStateTabToDeactivate(::Agentmaster::SessionState::WaitingForInput));
        }
    }

    // Method Description:
    // - Helper to manually exit "zoom" when certain actions take place.
    //   Anything that modifies the state of the pane tree should probably
    //   un-zoom the focused pane first, so that the user can see the full pane
    //   tree again. These actions include:
    //   * Splitting a new pane
    //   * Closing a pane
    //   * Moving focus between panes
    //   * Resizing a pane
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    void TerminalPage::_UnZoomIfNeeded()
    {
        if (const auto activeTab{ _GetFocusedTabImpl() })
        {
            if (activeTab->IsZoomed())
            {
                // Remove the content from the tab first, so Pane::UnZoom can
                // re-attach the content to the tree w/in the pane
                _tabContent.Children().Clear();
                // In ExitZoom, we'll change the Tab's Content(), triggering the
                // content changed event, which will re-attach the tab's new content
                // root to the tree.
                activeTab->ExitZoom();
            }
        }
    }

    // Method Description:
    // - Attempt to move focus between panes, as to focus the child on
    //   the other side of the separator. See Pane::NavigateFocus for details.
    // - Moves the focus of the currently focused tab.
    // Arguments:
    // - direction: The direction to move the focus in.
    // Return Value:
    // - Whether changing the focus succeeded. This allows a keychord to propagate
    //   to the terminal when no other panes are present (GH#6219)
    bool TerminalPage::_MoveFocus(const FocusDirection& direction)
    {
        if (const auto tabImpl{ _GetFocusedTabImpl() })
        {
            return tabImpl->NavigateFocus(direction);
        }
        return false;
    }

    // Method Description:
    // - Attempt to swap the positions of the focused pane with another pane.
    //   See Pane::SwapPane for details.
    // Arguments:
    // - direction: The direction to move the focused pane in.
    // Return Value:
    // - true if panes were swapped.
    bool TerminalPage::_SwapPane(const FocusDirection& direction)
    {
        if (const auto tabImpl{ _GetFocusedTabImpl() })
        {
            _UnZoomIfNeeded();
            return tabImpl->SwapPane(direction);
        }
        return false;
    }

    TermControl TerminalPage::_GetActiveControl() const
    {
        if (const auto tabImpl{ _GetFocusedTabImpl() })
        {
            return tabImpl->GetActiveTerminalControl();
        }
        return nullptr;
    }

    CommandPalette TerminalPage::LoadCommandPalette()
    {
        if (const auto p = CommandPaletteElement())
        {
            return p;
        }

        return _loadCommandPaletteSlowPath();
    }
    bool TerminalPage::_commandPaletteIs(WUX::Visibility visibility)
    {
        const auto p = CommandPaletteElement();
        return p && p.Visibility() == visibility;
    }

    CommandPalette TerminalPage::_loadCommandPaletteSlowPath()
    {
        const auto p = FindName(L"CommandPaletteElement").as<CommandPalette>();

        p.SetActionMap(_settings.ActionMap());

        // When the visibility of the command palette changes to "collapsed",
        // the palette has been closed. Toss focus back to the currently active control.
        p.RegisterPropertyChangedCallback(UIElement::VisibilityProperty(), [this](auto&&, auto&&) {
            if (_commandPaletteIs(Visibility::Collapsed))
            {
                _FocusActiveControl(nullptr, nullptr);
                // Agentmaster (TAB_TRAIL.md): the tab switcher's previews are one stop, recorded now that it closed.
                _TabTrailNotePaletteClosed();
            }
        });
        p.DispatchCommandRequested({ this, &TerminalPage::_OnDispatchCommandRequested });
        p.CommandLineExecutionRequested({ this, &TerminalPage::_OnCommandLineExecutionRequested });
        p.SwitchToTabRequested({ this, &TerminalPage::_OnSwitchToTabRequested });
        p.PreviewAction({ this, &TerminalPage::_PreviewActionHandler });

        return p;
    }

    SuggestionsControl TerminalPage::LoadSuggestionsUI()
    {
        if (const auto p = SuggestionsElement())
        {
            return p;
        }

        return _loadSuggestionsElementSlowPath();
    }
    bool TerminalPage::_suggestionsControlIs(WUX::Visibility visibility)
    {
        const auto p = SuggestionsElement();
        return p && p.Visibility() == visibility;
    }

    SuggestionsControl TerminalPage::_loadSuggestionsElementSlowPath()
    {
        const auto p = FindName(L"SuggestionsElement").as<SuggestionsControl>();

        p.RegisterPropertyChangedCallback(UIElement::VisibilityProperty(), [this](auto&&, auto&&) {
            if (SuggestionsElement().Visibility() == Visibility::Collapsed)
            {
                _FocusActiveControl(nullptr, nullptr);
            }
        });
        p.DispatchCommandRequested({ this, &TerminalPage::_OnDispatchCommandRequested });
        p.PreviewAction({ this, &TerminalPage::_PreviewActionHandler });

        return p;
    }

    // Method Description:
    // - Warn the user that they are about to close all open windows, then
    //   signal that we want to close everything.
    safe_void_coroutine TerminalPage::RequestQuit()
    {
        // Agentmaster (re-entrancy guard): if a close/quit dialog is already modal, bail instead of
        // tearing the app down under it. The OS window frame delivers ✕ / Alt+F4 / quit keybindings while
        // a ContentDialog blocks only the XAML content, so this can re-enter; falling through would skip
        // the confirm and quit, bypassing the user's choice. (Symmetric to CloseWindow's guard. The
        // CloseWindow "Close All Windows" path resets _displayingCloseDialog to false before calling us,
        // so that legitimate escalation still proceeds.)
        if (_displayingCloseDialog)
        {
            co_return;
        }

        const auto setting = _settings.GlobalSettings().ConfirmOnClose();
        if (setting != ConfirmOnClose::Never && !_displayingCloseDialog)
        {
            _displayingCloseDialog = true;

            const auto weak = get_weak();
            auto warningResult = co_await _ShowConfirmCloseDialog(ConfirmCloseDialogKind::CloseAll);
            const auto strong = weak.get();
            if (!strong)
            {
                co_return;
            }

            _displayingCloseDialog = false;

            if (warningResult != ContentDialogResult::Primary)
            {
                ::Agentmaster::LogNav(L"quit cancelled"); // asked, declined — every window stays open
                co_return;
            }
            ::Agentmaster::LogNav(L"quit confirmed (closing all windows)");
        }

        // Agentmaster (quit-all window-record loss): flush THIS window's record at the
        // deterministic quit seam (symmetric to CloseWindow) while it is still laid out, so the
        // initiating window's final geometry / tab order / focus / lens reaches disk. The OTHER windows
        // torn down by QuitRequested persist via the ~TerminalPage catch-all. Latch so our own
        // destructor won't re-capture after the teardown-archive clears _claudeTabs (it would clobber).
        _FlushWindowRecord();
        _windowRecordTeardownFlushed = true;
        // Agentmaster (TAB_TRAIL.md): save the tab trail while every window still holds its tabs, then freeze it — the
        // teardown of the other windows in this quit (archived sessions, gone shells) must not rewrite what the next start reads.
        _TabTrailFlushForTeardown(/*quitting*/ true);

        QuitRequested.raise(nullptr, nullptr);
    }

    void TerminalPage::PersistState()
    {
        // This method may be called for a window even if it hasn't had a tab yet or lost all of them.
        // We shouldn't persist such windows.
        const auto tabCount = _tabs.Size();
        if (_startupState != StartupState::Initialized || tabCount == 0)
        {
            return;
        }

        std::vector<ActionAndArgs> actions;

        for (auto tab : _tabs)
        {
            auto t = winrt::get_self<implementation::Tab>(tab);
            auto tabActions = t->BuildStartupActions(BuildStartupKind::Persist);
            actions.insert(actions.end(), std::make_move_iterator(tabActions.begin()), std::make_move_iterator(tabActions.end()));
        }

        // Avoid persisting a window with zero tabs, because `BuildStartupActions` happened to return an empty vector.
        if (actions.empty())
        {
            return;
        }

        // if the focused tab was not the last tab, restore that
        auto idx = _GetFocusedTabIndex();
        if (idx && idx != tabCount - 1)
        {
            ActionAndArgs action;
            action.Action(ShortcutAction::SwitchToTab);
            SwitchToTabArgs switchToTabArgs{ idx.value() };
            action.Args(switchToTabArgs);

            actions.emplace_back(std::move(action));
        }

        // If the user set a custom name, save it
        if (const auto& windowName{ _WindowProperties.WindowName() }; !windowName.empty())
        {
            ActionAndArgs action;
            action.Action(ShortcutAction::RenameWindow);
            RenameWindowArgs args{ windowName };
            action.Args(args);

            actions.emplace_back(std::move(action));
        }

        WindowLayout layout;
        layout.TabLayout(winrt::single_threaded_vector<ActionAndArgs>(std::move(actions)));

        auto mode = LaunchMode::DefaultMode;
        WI_SetFlagIf(mode, LaunchMode::FullscreenMode, _isFullscreen);
        WI_SetFlagIf(mode, LaunchMode::FocusMode, _isInFocusMode);
        WI_SetFlagIf(mode, LaunchMode::MaximizedMode, _isMaximized);

        layout.LaunchMode({ mode });

        // Only save the content size because the tab size will be added on load.
        const auto contentWidth = static_cast<float>(_tabContent.ActualWidth());
        const auto contentHeight = static_cast<float>(_tabContent.ActualHeight());
        const winrt::Windows::Foundation::Size windowSize{ contentWidth, contentHeight };

        layout.InitialSize(windowSize);

        // We don't actually know our own position. So we have to ask the window
        // layer for that.
        const auto launchPosRequest{ winrt::make<LaunchPositionRequest>() };
        RequestLaunchPosition.raise(*this, launchPosRequest);
        layout.InitialPosition(launchPosRequest.Position());

        ApplicationState::SharedInstance().AppendPersistedWindowLayout(layout);
    }

    // Method Description:
    // - Determines whether a close-window action should show a confirmation
    //   dialog, based on the confirmOnClose setting and the current window state.
    // Arguments:
    // - <none>
    // Return Value:
    // - true, if a warning dialog should be shown before closing the window
    bool TerminalPage::_ShouldWarnOnClose() const
    {
        const auto setting = _settings.GlobalSettings().ConfirmOnClose();
        switch (setting)
        {
        case ConfirmOnClose::Always:
            return true;
        case ConfirmOnClose::Automatic:
        {
            // Warn if there's more than one tab, or the one tab has more than one pane.
            return _HasMultipleTabs() || _GetTabImpl(_tabs.GetAt(0))->GetLeafPaneCount() > 1;
        }
        case ConfirmOnClose::Never:
        default:
            return false;
        }
    }

    // Method Description:
    // - Determines whether closing a specific tab should show a confirmation
    //   dialog, based on the confirmOnClose setting and the tab's state.
    // Arguments:
    // - tab: The tab being closed
    // Return Value:
    // - true, if a warning dialog should be shown before closing the tab
    bool TerminalPage::_ShouldWarnOnCloseTab(const winrt::com_ptr<Tab>& tab) const
    {
        const auto setting = _settings.GlobalSettings().ConfirmOnClose();
        switch (setting)
        {
        case ConfirmOnClose::Always:
            return true;
        case ConfirmOnClose::Automatic:
            // Warn if this tab has more than one pane.
            return tab->GetLeafPaneCount() > 1;
        case ConfirmOnClose::Never:
        default:
            return false;
        }
    }

    // Method Description:
    // - Close the terminal app. If the confirmOnClose setting indicates we should
    //   warn for the current window state, show a warning dialog.
    safe_void_coroutine TerminalPage::CloseWindow()
    {
        // Agentmaster: the window ✕ (chrome close / Alt+F4 / the closeWindow action) is the PRIMARY exit
        // for a window — closing a window's last tab only falls back to its Agent Manager page (there is no
        // "last tab closes the window" path), so this is what users reach for. Replace upstream's bland
        // generic confirm ("Do you want to close all tabs?", ConfirmCloseDialogKind::Window) with a
        // PERSISTENCE-AWARE one:
        // closing a window is NON-DESTRUCTIVE — _FlushWindowRecord saves its geometry/lens/ordered tabs to
        // windows/<id>.json and _ArchiveWindowSessionsOnTeardown archives every managed session (kept
        // resumable; nothing on disk is touched) — so the dialog SAYS SO, and it adds a "Close All Windows"
        // escalation that quits the whole app via RequestQuit (which raises its OWN second confirm). This
        // decision prompt is ALWAYS shown — deliberately NOT gated on _ShouldWarnOnClose()/ConfirmOnClose,
        // because closing a window (and thereby detaching + archiving its live agent sessions) is a call
        // the user must always get to make; there is no "Never" mode that can silently suppress it (see the
        // ConfirmOnClose coercion in GlobalAppSettings::LayerJson and the removed "don't ask again"
        // checkbox). The only guard is re-entrancy (_displayingCloseDialog); with no presenter we still
        // fall through to the non-destructive close below (the record is flushed + sessions archived —
        // nothing lost).
        if (!_displayingCloseDialog)
        {
            if (_newTabButton && _newTabButton.Flyout())
            {
                _newTabButton.Flyout().Hide();
            }
            _DismissTabContextMenus();

            // No presenter to confirm with -> close anyway (non-destructive; don't strand the close).
            if (const auto presenter{ _dialogPresenter.get() })
            {
                _displayingCloseDialog = true;

                // Count THIS window's live managed (Claude/Codex) sessions for the reassurance body.
                size_t managedCount = 0;
                for (const auto& kv : _claudeTabs)
                {
                    if (kv.second.get())
                    {
                        ++managedCount;
                    }
                }

                std::wstring body;
                if (managedCount > 0)
                {
                    body = L"This window and its " + std::to_wstring(managedCount) +
                           (managedCount == 1 ? L" agent session" : L" agent sessions") +
                           L" are saved. Closing keeps every session resumable from the Sessions browser, and the "
                           L"window itself — its layout and tabs — can be brought back with “Reopen Windows.” "
                           L"Nothing is lost.";
                }
                else
                {
                    body = L"This window is saved — its layout and tabs can be brought back with "
                           L"“Reopen Windows.” Nothing is lost.";
                }
                body += L"\n\nChoose “Close All Windows” to quit Agentmaster entirely (you'll be asked to confirm).";

                TextBlock msg;
                msg.Text(winrt::hstring{ body });
                msg.TextWrapping(TextWrapping::WrapWholeWords);

                ContentDialog dialog;
                dialog.Tag(box_value(L"agentmaster-dark")); // force the Agent-Manager dark theme (TerminalWindow::ShowDialog)
                dialog.Title(box_value(L"Close this window?"));
                dialog.Content(msg);
                dialog.PrimaryButtonText(L"Close All Windows");
                dialog.SecondaryButtonText(L"Close Window");
                dialog.CloseButtonText(L"Cancel");
                dialog.DefaultButton(ContentDialogButton::Close); // safe default = Cancel

                const auto weak = get_weak();
                const auto warningResult = co_await presenter.ShowDialog(dialog);
                // Hold a strong reference to `this` after the co_await; we may
                // be the last holder if the window was already being torn down.
                const auto strong = weak.get();
                if (!strong)
                {
                    co_return;
                }

                _displayingCloseDialog = false;

                if (warningResult == ContentDialogResult::None)
                {
                    ::Agentmaster::LogNav(L"window-close cancelled"); // asked, declined — the window stays open
                    co_return; // Cancel / dismiss -> keep this window open
                }
                if (warningResult == ContentDialogResult::Primary)
                {
                    // "Close All Windows" -> quit the whole app. RequestQuit raises its OWN confirm
                    // ("Do you want to close all windows?") and then tears down every window (each flushes
                    // its record + archives its sessions). Do NOT also run this window's close below — let
                    // RequestQuit drive the app-wide, equally non-destructive teardown.
                    ::Agentmaster::LogNav(L"window-close -> close ALL windows (quit requested)");
                    RequestQuit();
                    co_return;
                }
                // Secondary ("Close Window") -> fall through to the non-destructive close below.
                ::Agentmaster::LogNav(L"window-close confirmed");
            }
        }
        else
        {
            // Agentmaster (re-entrancy guard): a "Close this window?" dialog is ALREADY modal. The OS
            // window frame keeps delivering ✕ / Alt+F4 / the closeWindow keybinding while a ContentDialog
            // blocks only the XAML content, so CloseWindow can re-enter here. Bail — do NOT fall through
            // to the teardown below, which would close the window out from under the open prompt and
            // silently bypass the user's Cancel / Close / Close-All choice. The in-flight dialog owns it.
            co_return;
        }

        // Agentmaster (M10 window-grouped restore): capture this window's record ONE LAST TIME while it
        // is still intact — the live geometry AND the ordered Claude/Other tab refs — BEFORE the archive
        // below clears _claudeTabs. _CaptureWindowRecord reads sessionId refs out of _claudeTabs (via
        // _ClaudeSessionForTab); if it ran after the teardown-archive, every Claude tab would degrade to
        // an anonymous Other ref and lose its session, so the reopened window couldn't re-home it. This
        // also pins the final move/resize past the 750ms autosave debounce (the close-flush, §13.5).
        _FlushWindowRecord();
        _windowRecordTeardownFlushed = true; // claimed the deterministic flush — the destructor must NOT re-capture (it would clobber this record after the archive below clears _claudeTabs)
        // Agentmaster (TAB_TRAIL.md): save the tab trail while this window still holds its tabs (its shells' places are read
        // now); the archive below then makes its sessions closed stops — dimmed in the lists, reopenable.
        _TabTrailFlushForTeardown(/*quitting*/ false);

        // Agentmaster (lifecycle gap #1): archive this window's live sessions NOW — before the host
        // tears us down — so they don't linger as phantom cards on other windows or orphan claude.exe.
        // (Confirm already passed above; the destructor repeats this idempotently as a backstop.)
        _ArchiveWindowSessionsOnTeardown();

        CloseWindowRequested.raise(*this, nullptr);
    }

    std::vector<IPaneContent> TerminalPage::Panes() const
    {
        std::vector<IPaneContent> panes;

        for (const auto tab : _tabs)
        {
            const auto impl = _GetTabImpl(tab);
            if (!impl)
            {
                continue;
            }

            impl->GetRootPane()->WalkTree([&](auto&& pane) {
                if (auto content = pane->GetContent())
                {
                    panes.push_back(std::move(content));
                }
            });
        }

        return panes;
    }

    // Method Description:
    // - Move the viewport of the terminal of the currently focused tab up or
    //      down a number of lines.
    // Arguments:
    // - scrollDirection: ScrollUp will move the viewport up, ScrollDown will move the viewport down
    // - rowsToScroll: a number of lines to move the viewport. If not provided we will use a system default.
    void TerminalPage::_Scroll(ScrollDirection scrollDirection, const Windows::Foundation::IReference<uint32_t>& rowsToScroll)
    {
        if (const auto tabImpl{ _GetFocusedTabImpl() })
        {
            uint32_t realRowsToScroll;
            if (rowsToScroll == nullptr)
            {
                // The magic value of WHEEL_PAGESCROLL indicates that we need to scroll the entire page
                realRowsToScroll = _systemRowsToScroll == WHEEL_PAGESCROLL ?
                                       tabImpl->GetActiveTerminalControl().ViewHeight() :
                                       _systemRowsToScroll;
            }
            else
            {
                // use the custom value specified in the command
                realRowsToScroll = rowsToScroll.Value();
            }
            auto scrollDelta = _ComputeScrollDelta(scrollDirection, realRowsToScroll);
            tabImpl->Scroll(scrollDelta);
        }
    }

    // Method Description:
    // - Moves the currently active pane on the currently active tab to the
    //   specified tab. If the tab index is greater than the number of
    //   tabs, then a new tab will be created for the pane. Similarly, if a pane
    //   is the last remaining pane on a tab, that tab will be closed upon moving.
    // - No move will occur if the tabIdx is the same as the current tab, or if
    //   the specified tab is not a host of terminals (such as the settings tab).
    // - If the Window is specified, the pane will instead be detached and moved
    //   to the window with the given name/id.
    // Return Value:
    // - true if the pane was successfully moved to the new tab.
    bool TerminalPage::_MovePane(MovePaneArgs args)
    {
        const auto tabIdx{ args.TabIndex() };
        const auto windowId{ args.Window() };

        auto focusedTab{ _GetFocusedTabImpl() };

        if (!focusedTab)
        {
            return false;
        }

        // If there was a windowId in the action, try to move it to the
        // specified window instead of moving it in our tab row.
        if (!windowId.empty())
        {
            if (const auto tabImpl{ _GetFocusedTabImpl() })
            {
                if (const auto pane{ tabImpl->GetActivePane() })
                {
                    auto startupActions = pane->BuildStartupActions(0, 1, BuildStartupKind::MovePane);
                    _DetachClaudePaneForMove(focusedTab, pane); // Agentmaster: if the moving pane is a managed session's pane, evict our binding (keep the injector) so teardown can't archive it; the destination re-homes it
                    _DetachPaneFromWindow(pane);
                    _MoveContent(std::move(startupActions.args), windowId, tabIdx);
                    focusedTab->DetachPane();

                    if (auto autoPeer = Automation::Peers::FrameworkElementAutomationPeer::FromElement(*this))
                    {
                        if (windowId == L"new")
                        {
                            autoPeer.RaiseNotificationEvent(Automation::Peers::AutomationNotificationKind::ActionCompleted,
                                                            Automation::Peers::AutomationNotificationProcessing::ImportantMostRecent,
                                                            RS_(L"TerminalPage_PaneMovedAnnouncement_NewWindow"),
                                                            L"TerminalPageMovePaneToNewWindow" /* unique name for this notification category */);
                        }
                        else
                        {
                            autoPeer.RaiseNotificationEvent(Automation::Peers::AutomationNotificationKind::ActionCompleted,
                                                            Automation::Peers::AutomationNotificationProcessing::ImportantMostRecent,
                                                            RS_fmt(L"TerminalPage_PaneMovedAnnouncement_ExistingWindow2", windowId),
                                                            L"TerminalPageMovePaneToExistingWindow" /* unique name for this notification category */);
                        }
                    }
                    return true;
                }
            }
        }

        // If we are trying to move from the current tab to the current tab do nothing.
        if (_GetFocusedTabIndex() == tabIdx)
        {
            return false;
        }

        // Moving the pane from the current tab might close it, so get the next
        // tab before its index changes.
        if (tabIdx < _tabs.Size())
        {
            auto targetTab = _GetTabImpl(_tabs.GetAt(tabIdx));
            // if the selected tab is not a host of terminals (e.g. settings)
            // don't attempt to add a pane to it.
            if (!targetTab)
            {
                return false;
            }
            auto pane = focusedTab->DetachPane();
            targetTab->AttachPane(pane);
            _SetFocusedTab(*targetTab);

            if (auto autoPeer = Automation::Peers::FrameworkElementAutomationPeer::FromElement(*this))
            {
                const auto tabTitle = targetTab->Title();
                autoPeer.RaiseNotificationEvent(Automation::Peers::AutomationNotificationKind::ActionCompleted,
                                                Automation::Peers::AutomationNotificationProcessing::ImportantMostRecent,
                                                RS_fmt(L"TerminalPage_PaneMovedAnnouncement_ExistingTab", tabTitle),
                                                L"TerminalPageMovePaneToExistingTab" /* unique name for this notification category */);
            }
        }
        else
        {
            auto pane = focusedTab->DetachPane();
            _CreateNewTabFromPane(pane);
            if (auto autoPeer = Automation::Peers::FrameworkElementAutomationPeer::FromElement(*this))
            {
                autoPeer.RaiseNotificationEvent(Automation::Peers::AutomationNotificationKind::ActionCompleted,
                                                Automation::Peers::AutomationNotificationProcessing::ImportantMostRecent,
                                                RS_(L"TerminalPage_PaneMovedAnnouncement_NewTab"),
                                                L"TerminalPageMovePaneToNewTab" /* unique name for this notification category */);
            }
        }

        return true;
    }

    // Detach a tree of panes from this terminal. Helper used for moving panes
    // and tabs to other windows.
    void TerminalPage::_DetachPaneFromWindow(std::shared_ptr<Pane> pane)
    {
        pane->WalkTree([&](auto p) {
            if (const auto& control{ p->GetTerminalControl() })
            {
                _manager.Detach(control);
            }
        });
    }

    void TerminalPage::_DetachTabFromWindow(const winrt::com_ptr<Tab>& tab)
    {
        // Detach the root pane, which will act like the whole tab got detached.
        if (const auto rootPane = tab->GetRootPane())
        {
            _DetachPaneFromWindow(rootPane);
        }
    }

    // Method Description:
    // - Serialize these actions to json, and raise them as a RequestMoveContent
    //   event. Our Window will raise that to the window manager / monarch, who
    //   will dispatch this blob of json back to the window that should handle
    //   this.
    // - `actions` will be emptied into a winrt IVector as a part of this method
    //   and should be expected to be empty after this call.
    void TerminalPage::_MoveContent(std::vector<Settings::Model::ActionAndArgs>&& actions,
                                    const winrt::hstring& windowName,
                                    const uint32_t tabIndex,
                                    const std::optional<winrt::Windows::Foundation::Point>& dragPoint)
    {
        const auto winRtActions{ winrt::single_threaded_vector<ActionAndArgs>(std::move(actions)) };
        const auto str{ ActionAndArgs::Serialize(winRtActions) };
        const auto request = winrt::make_self<RequestMoveContentArgs>(windowName,
                                                                      str,
                                                                      tabIndex);
        if (dragPoint.has_value())
        {
            request->WindowPosition(*dragPoint);
        }
        RequestMoveContent.raise(*this, *request);
    }

    bool TerminalPage::_MoveTab(winrt::com_ptr<Tab> tab, MoveTabArgs args)
    {
        if (!tab)
        {
            return false;
        }

        // If there was a windowId in the action, try to move it to the
        // specified window instead of moving it in our tab row.
        const auto windowId{ args.Window() };
        if (!windowId.empty())
        {
            // if the windowId is the same as our name, do nothing
            if (windowId == WindowProperties().WindowName() ||
                windowId == winrt::to_hstring(WindowProperties().WindowId()))
            {
                return true;
            }

            if (tab)
            {
                auto startupActions = tab->BuildStartupActions(BuildStartupKind::Content);
                _DetachClaudeTabForMove(tab); // Agentmaster: a Claude tab is moving to another window — evict our binding (keep the injector) so teardown can't archive it; the destination re-homes it
                _DetachTabFromWindow(tab);
                _MoveContent(std::move(startupActions), windowId, 0);
                _RemoveTab(*tab);
                if (auto autoPeer = Automation::Peers::FrameworkElementAutomationPeer::FromElement(*this))
                {
                    const auto tabTitle = tab->Title();
                    if (windowId == L"new")
                    {
                        autoPeer.RaiseNotificationEvent(Automation::Peers::AutomationNotificationKind::ActionCompleted,
                                                        Automation::Peers::AutomationNotificationProcessing::ImportantMostRecent,
                                                        RS_fmt(L"TerminalPage_TabMovedAnnouncement_NewWindow", tabTitle),
                                                        L"TerminalPageMoveTabToNewWindow" /* unique name for this notification category */);
                    }
                    else
                    {
                        autoPeer.RaiseNotificationEvent(Automation::Peers::AutomationNotificationKind::ActionCompleted,
                                                        Automation::Peers::AutomationNotificationProcessing::ImportantMostRecent,
                                                        RS_fmt(L"TerminalPage_TabMovedAnnouncement_Default", tabTitle, windowId),
                                                        L"TerminalPageMoveTabToExistingWindow" /* unique name for this notification category */);
                    }
                }
                return true;
            }
        }

        const auto direction = args.Direction();
        if (direction != MoveTabDirection::None)
        {
            // Use the requested tab, if provided. Otherwise, use the currently
            // focused tab.
            const auto tabIndex = til::coalesce(_GetTabIndex(*tab),
                                                _GetFocusedTabIndex());
            if (tabIndex)
            {
                const auto currentTabIndex = tabIndex.value();
                const auto delta = direction == MoveTabDirection::Forward ? 1 : -1;
                _TryMoveTab(currentTabIndex, currentTabIndex + delta);
            }
        }

        return true;
    }

    // Agentmaster: relocate a tab to the very start or end of the tab row, from the context-menu
    // "Move to start" / "Move to end" entries. _TryMoveTab clamps the target into range: "start" is
    // index 0 (no pinned tab reserves it — the Agent Manager is a page behind the Home button), and a
    // sentinel target of Size()-1 lands at the end.
    void TerminalPage::_MoveTabToEdge(winrt::com_ptr<Tab> tab, bool toEnd)
    {
        if (!tab)
        {
            return;
        }
        const auto tabIndex = _GetTabIndex(*tab);
        if (!tabIndex)
        {
            return;
        }
        const auto target = toEnd ? gsl::narrow_cast<int32_t>(_tabs.Size()) - 1 : 0;
        _TryMoveTab(tabIndex.value(), target);
    }

    // When the tab's active pane changes, we'll want to lookup a new icon
    // for it. The Title change will be propagated upwards through the tab's
    // PropertyChanged event handler.
    void TerminalPage::_activePaneChanged(winrt::TerminalApp::Tab sender,
                                          Windows::Foundation::IInspectable /*args*/)
    {
        if (const auto tab{ _GetTabImpl(sender) })
        {
            // Agentmaster (UI_THREAD.md §20e): a split, a pane closed or focused — the lanes' tab table walks this tab again at
            // the next tick (its terminal panes or their order may have changed).
            _LaneMarkTabDirty(sender);

            // Possibly update the icon of the tab.
            _UpdateTabIcon(*tab);

            _updateThemeColors();

            // Update the taskbar progress as well. We'll raise our own
            // SetTaskbarProgress event here, to get tell the hosting
            // application to re-query this value from us.
            SetTaskbarProgress.raise(*this, nullptr);

            auto profile = tab->GetFocusedProfile();
            _UpdateBackground(profile);
        }

        _adjustProcessPriorityThrottled->Run();
    }

    uint32_t TerminalPage::NumberOfTabs() const
    {
        return _tabs.Size();
    }

    // Method Description:
    // - Called when it is determined that an existing tab or pane should be
    //   attached to our window. content represents a blob of JSON describing
    //   some startup actions for rebuilding the specified panes. They will
    //   include `__content` properties with the GUID of the existing
    //   ControlInteractivity's we should use, rather than starting new ones.
    // - _MakePane is already enlightened to use the ContentId property to
    //   reattach instead of create new content, so this method simply needs to
    //   parse the JSON and pump it into our action handler. Almost the same as
    //   doing something like `wt -w 0 nt`.
    void TerminalPage::AttachContent(IVector<Settings::Model::ActionAndArgs> args, uint32_t tabIndex)
    {
        if (args == nullptr ||
            args.Size() == 0)
        {
            return;
        }

        const auto& firstAction = args.GetAt(0);
        const bool firstIsSplitPane{ firstAction.Action() == ShortcutAction::SplitPane };

        // `splitPane` allows the user to specify which tab to split. In that
        // case, split specifically the requested pane.
        //
        // If there's not enough tabs, then just turn this pane into a new tab.
        //
        // If the first action is `newTab`, the index is always going to be 0,
        // so don't do anything in that case.
        if (firstIsSplitPane && tabIndex < _tabs.Size())
        {
            _SelectTab(tabIndex);
        }

        for (const auto& action : args)
        {
            _actionDispatch->DoAction(action);
        }

        // After handling all the actions, then re-check the tabIndex. We might
        // have been called as a part of a tab drag/drop. In that case, the
        // tabIndex is actually relevant, and we need to move the tab we just
        // made into position.
        if (!firstIsSplitPane && tabIndex != -1)
        {
            // Move the currently active tab to the requested index Use the
            // currently focused tab index, because we don't know if the new tab
            // opened at the end of the list, or adjacent to the previously
            // active tab. This is affected by the user's "newTabPosition"
            // setting.
            if (const auto focusedTabIndex = _GetFocusedTabIndex())
            {
                const auto source = *focusedTabIndex;
                _TryMoveTab(source, tabIndex);
            }
            // else: This shouldn't really be possible, because the tab we _just_ opened should be active.
        }
    }

    // Method Description:
    // - Split the focused pane of the given tab, either horizontally or vertically, and place the
    //   given pane accordingly
    // Arguments:
    // - tab: The tab that is going to be split.
    // - newPane: the pane to add to our tree of panes
    // - splitDirection: one value from the TerminalApp::SplitDirection enum, indicating how the
    //   new pane should be split from its parent.
    // - splitSize: the size of the split
    void TerminalPage::_SplitPane(const winrt::com_ptr<Tab>& tab,
                                  const SplitDirection splitDirection,
                                  const float splitSize,
                                  std::shared_ptr<Pane> newPane)
    {
        // Agentmaster: [nav] — a pane split is a real workspace mutation; gated on Initialized so a
        // window-restore's replayed split actions can't spam it (the tab-focus gating idiom).
        if (_startupState == StartupState::Initialized && tab)
        {
            ::Agentmaster::LogNav(L"pane-split " + _DescribeTabForLog(*tab));
        }
        auto activeTab = tab;
        // Clever hack for a crash in startup, with multiple sub-commands. Say
        // you have the following commandline:
        //
        //   wtd nt -p "elevated cmd" ; sp -p "elevated cmd" ; sp -p "Command Prompt"
        //
        // Where "elevated cmd" is an elevated profile.
        //
        // In that scenario, we won't dump off the commandline immediately to an
        // elevated window, because it's got the final unelevated split in it.
        // However, when we get to that command, there won't be a tab yet. So
        // we'd crash right about here.
        //
        // Instead, let's just promote this first split to be a tab instead.
        // Crash avoided, and we don't need to worry about inserting a new-tab
        // command in at the start.
        if (!tab)
        {
            if (_tabs.Size() == 0)
            {
                _CreateNewTabFromPane(newPane);
                return;
            }
            else
            {
                activeTab = _GetFocusedTabImpl();
            }
        }

        // For now, prevent splitting the _settingsTab. We can always revisit this later.
        if (*activeTab == _settingsTab)
        {
            return;
        }

        // If the caller is calling us with the return value of _MakePane
        // directly, it's possible that nullptr was returned, if the connections
        // was supposed to be launched in an elevated window. In that case, do
        // nothing here. We don't have a pane with which to create the split.
        if (!newPane)
        {
            return;
        }
        const auto contentWidth = static_cast<float>(_tabContent.ActualWidth());
        const auto contentHeight = static_cast<float>(_tabContent.ActualHeight());
        const winrt::Windows::Foundation::Size availableSpace{ contentWidth, contentHeight };

        const auto realSplitType = activeTab->PreCalculateCanSplit(splitDirection, splitSize, availableSpace);
        if (!realSplitType)
        {
            return;
        }

        _UnZoomIfNeeded();
        auto [original, newGuy] = activeTab->SplitPane(*realSplitType, splitSize, newPane);

        // After GH#6586, the control will no longer focus itself
        // automatically when it's finished being laid out. Manually focus
        // the control here instead.
        if (_startupState == StartupState::Initialized)
        {
            if (const auto& content{ newGuy->GetContent() })
            {
                content.Focus(FocusState::Programmatic);
            }
        }
    }

    // Method Description:
    // - Switches the split orientation of the currently focused pane.
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    void TerminalPage::_ToggleSplitOrientation()
    {
        if (const auto tabImpl{ _GetFocusedTabImpl() })
        {
            _UnZoomIfNeeded();
            tabImpl->ToggleSplitOrientation();
        }
    }

    // Method Description:
    // - Attempt to move a separator between panes, as to resize each child on
    //   either size of the separator. See Pane::ResizePane for details.
    // - Moves a separator on the currently focused tab.
    // Arguments:
    // - direction: The direction to move the separator in.
    // Return Value:
    // - whether a pane was resized
    bool TerminalPage::_ResizePane(const ResizeDirection& direction)
    {
        if (const auto tabImpl{ _GetFocusedTabImpl() })
        {
            _UnZoomIfNeeded();
            return tabImpl->ResizePane(direction);
        }
        return false;
    }

    // Method Description:
    // - Move the viewport of the terminal of the currently focused tab up or
    //      down a page. The page length will be dependent on the terminal view height.
    // Arguments:
    // - scrollDirection: ScrollUp will move the viewport up, ScrollDown will move the viewport down
    void TerminalPage::_ScrollPage(ScrollDirection scrollDirection)
    {
        // Do nothing if for some reason, there's no terminal tab in focus. We don't want to crash.
        if (const auto tabImpl{ _GetFocusedTabImpl() })
        {
            if (const auto& control{ _GetActiveControl() })
            {
                const auto termHeight = control.ViewHeight();
                auto scrollDelta = _ComputeScrollDelta(scrollDirection, termHeight);
                tabImpl->Scroll(scrollDelta);
            }
        }
    }

    void TerminalPage::_ScrollToBufferEdge(ScrollDirection scrollDirection)
    {
        if (const auto tabImpl{ _GetFocusedTabImpl() })
        {
            auto scrollDelta = _ComputeScrollDelta(scrollDirection, INT_MAX);
            tabImpl->Scroll(scrollDelta);
        }
    }

    // Method Description:
    // - Gets the title of the currently focused terminal control. If there
    //   isn't a control selected for any reason, returns "Terminal"
    // Arguments:
    // - <none>
    // Return Value:
    // - the title of the focused control if there is one, else "Terminal"
    // Agentmaster: while the Agent Manager page is on screen no tab is focused, so the window title is the
    // page's own ("Agent Manager" / "Agent Manager Dev" — the at-a-glance which-install marker the
    // pinned Manager tab's title used to put in the title bar). Same ShowTitleInTitlebar gate as a tab's.
    // Agentmaster (THE WINDOW NAME; AGENT_MANAGER.md "The window name"): a NAMED window's title is its name and nothing
    // else — the caption its taskbar preview, its Alt+Tab entry and its taskbar label show, so windows can be told apart
    // there. Checked before the ShowTitleInTitlebar gate: that setting hides TAB titles, and a name the user gave the
    // window on purpose is shown either way. ⚠ Consequence: the tab title no longer reaches a named window's caption, so
    // anything that finds a window by its caption (a script, a window switcher) sees the name. The quake window keeps the
    // old title: its "_quake" name is WT's mode switch, not a title.
    hstring TerminalPage::Title()
    {
        if (_WindowProperties && !_WindowProperties.IsQuakeWindow())
        {
            if (auto name = _WindowProperties.WindowName(); !name.empty())
            {
                return name;
            }
        }
        if (_settings.GlobalSettings().ShowTitleInTitlebar())
        {
            if (const auto tab{ _GetFocusedTab() })
            {
                return tab.Title();
            }
            if (_managerPageVisible && _managerPage)
            {
                return _managerPage->Title();
            }
        }
        return { L"Terminal" };
    }

    // Method Description:
    // - Handles the special case of providing a text override for the UI shortcut due to VK_OEM issue.
    //      Looks at the flags from the KeyChord modifiers and provides a concatenated string value of all
    //      in the same order that XAML would put them as well.
    // Return Value:
    // - a string representation of the key modifiers for the shortcut
    //NOTE: This needs to be localized with https://github.com/microsoft/terminal/issues/794 if XAML framework issue not resolved before then
    static std::wstring _FormatOverrideShortcutText(VirtualKeyModifiers modifiers)
    {
        std::wstring buffer{ L"" };

        if (WI_IsFlagSet(modifiers, VirtualKeyModifiers::Control))
        {
            buffer += L"Ctrl+";
        }

        if (WI_IsFlagSet(modifiers, VirtualKeyModifiers::Shift))
        {
            buffer += L"Shift+";
        }

        if (WI_IsFlagSet(modifiers, VirtualKeyModifiers::Menu))
        {
            buffer += L"Alt+";
        }

        if (WI_IsFlagSet(modifiers, VirtualKeyModifiers::Windows))
        {
            buffer += L"Win+";
        }

        return buffer;
    }

    // Method Description:
    // - Takes a MenuFlyoutItem and a corresponding KeyChord value and creates the accelerator for UI display.
    //   Takes into account a special case for an error condition for a comma
    // Arguments:
    // - MenuFlyoutItem that will be displayed, and a KeyChord to map an accelerator
    void TerminalPage::_SetAcceleratorForMenuItem(WUX::Controls::MenuFlyoutItem& menuItem,
                                                  const KeyChord& keyChord)
    {
#ifdef DEP_MICROSOFT_UI_XAML_708_FIXED
        // work around https://github.com/microsoft/microsoft-ui-xaml/issues/708 in case of VK_OEM_COMMA
        if (keyChord.Vkey() != VK_OEM_COMMA)
        {
            // use the XAML shortcut to give us the automatic capabilities
            auto menuShortcut = Windows::UI::Xaml::Input::KeyboardAccelerator{};

            // TODO: Modify this when https://github.com/microsoft/terminal/issues/877 is resolved
            menuShortcut.Key(static_cast<Windows::System::VirtualKey>(keyChord.Vkey()));

            // add the modifiers to the shortcut
            menuShortcut.Modifiers(keyChord.Modifiers());

            // add to the menu
            menuItem.KeyboardAccelerators().Append(menuShortcut);
        }
        else // we've got a comma, so need to just use the alternate method
#endif
        {
            // extract the modifier and key to a nice format
            auto overrideString = _FormatOverrideShortcutText(keyChord.Modifiers());
            auto mappedCh = MapVirtualKeyW(keyChord.Vkey(), MAPVK_VK_TO_CHAR);
            if (mappedCh != 0)
            {
                menuItem.KeyboardAcceleratorTextOverride(overrideString + gsl::narrow_cast<wchar_t>(mappedCh));
            }
        }
    }

    // Method Description:
    // - Calculates the appropriate size to snap to in the given direction, for
    //   the given dimension. If the global setting `snapToGridOnResize` is set
    //   to `false`, this will just immediately return the provided dimension,
    //   effectively disabling snapping.
    // - See Pane::CalcSnappedDimension
    float TerminalPage::CalcSnappedDimension(const bool widthOrHeight, const float dimension) const
    {
        if (_settings && _settings.GlobalSettings().SnapToGridOnResize())
        {
            if (const auto tabImpl{ _GetFocusedTabImpl() })
            {
                return tabImpl->CalcSnappedDimension(widthOrHeight, dimension);
            }
        }
        return dimension;
    }

    // Function Description:
    // - This function is called when the `TermControl` requests that we send
    //   it the clipboard's content.
    // - Retrieves the data from the Windows Clipboard and converts it to text.
    // - Shows warnings if the clipboard is too big or contains multiple lines
    //   of text.
    // - Sends the text back to the TermControl through the event's
    //   `HandleClipboardData` member function.
    // - Does some of this in a background thread, as to not hang/crash the UI thread.
    // Arguments:
    // - eventArgs: the PasteFromClipboard event sent from the TermControl
    safe_void_coroutine TerminalPage::_PasteFromClipboardHandler(const IInspectable sender, const PasteFromClipboardEventArgs eventArgs)
    try
    {
        // The old Win32 clipboard API as used below is somewhere in the order of 300-1000x faster than
        // the WinRT one on average, depending on CPU load. Don't use the WinRT clipboard API if you can.
        const auto weakThis = get_weak();
        const auto dispatcher = Dispatcher();
        const auto globalSettings = _settings.GlobalSettings();
        const auto bracketedPaste = eventArgs.BracketedPasteEnabled();
        const auto sourceId = sender.try_as<ControlInteractivity>().Id();
        // Agentmaster (PENDING_INPUT.md §2c — the PASTE JOURNAL): which managed Claude session this paste
        // is going into, resolved HERE on the UI thread (the control walk is UI-affine) before the handler
        // hops to the background. Only a BRACKETED paste can become a claude "[Pasted text #N +M lines]"
        // placeholder, so only those are journaled; a shell tab / any other pane resolves to "".
        const std::wstring agentPasteSessionId = bracketedPaste ? _ClaudeSessionForContentId(sourceId) : std::wstring{};
        const auto agentPasteRegistry = _sessionRegistry; // by-value shared_ptr — safe on the background thread below

        // GetClipboardData might block for up to 30s for delay-rendered contents.
        co_await winrt::resume_background();

        winrt::hstring text;
        if (const auto clipboard = clipboard::open(nullptr))
        {
            text = clipboard::read();
        }

        if (!bracketedPaste && globalSettings.TrimPaste())
        {
            text = winrt::hstring{ Utils::TrimPaste(text) };
        }

        // LOAD BEARING: Send an empty bracketed paste even if the clipboard was empty.
        // Bracketed Paste provides an application a way to know whether the
        // user pasted, even if there was no applicable content on it. This
        // behavior is observed in GNOME Terminal, among others.
        if (!bracketedPaste && text.empty())
        {
            co_return;
        }

        bool warnMultiLine = false;
        switch (globalSettings.WarnAboutMultiLinePaste())
        {
        case WarnAboutMultiLinePaste::Automatic:
            // NOTE that this is unsafe, because a shell that doesn't support bracketed paste
            // will allow an attacker to enable the mode, not realize that, and then accept
            // the paste as if it was a series of legitimate commands. See GH#13014.
            warnMultiLine = !bracketedPaste;
            break;
        case WarnAboutMultiLinePaste::Always:
            warnMultiLine = true;
            break;
        default:
            warnMultiLine = false;
            break;
        }

        if (warnMultiLine)
        {
            const std::wstring_view view{ text };
            warnMultiLine = view.find_first_of(L"\r\n") != std::wstring_view::npos;
        }

        constexpr std::size_t minimumSizeForWarning = 1024 * 5; // 5 KiB
        const auto warnLargeText = text.size() > minimumSizeForWarning && globalSettings.WarnAboutLargePaste();

        if (warnMultiLine || warnLargeText)
        {
            co_await wil::resume_foreground(dispatcher);

            if (const auto strongThis = weakThis.get())
            {
                // Agentmaster (flows TAB-K3): the warnings are built in code now (see _ShowDialogHelper), so the
                // preview no longer has to be written into a declared dialog realized here first; it is handed to
                // _ShowMultiLinePasteWarningDialog, which shows it in a fresh ScrollViewer (always at the top — the
                // declared one had to be scrolled back) and empties it again once the dialog has closed.

                // WinUI absolutely cannot deal with large amounts of text (at least O(n), possibly O(n^2),
                // so we limit the string length here and add an ellipsis if necessary.
                auto clipboardText = text;
                if (clipboardText.size() > 1024)
                {
                    const std::wstring_view view{ text };
                    // Make sure we don't cut in the middle of a surrogate pair
                    const auto len = til::utf16_iterate_prev(view, 512);
                    clipboardText = til::hstring_format(FMT_COMPILE(L"{}\n…"), view.substr(0, len));
                }

                auto warningResult = ContentDialogResult::Primary;
                if (warnMultiLine)
                {
                    warningResult = co_await _ShowMultiLinePasteWarningDialog(std::move(clipboardText));
                }
                else if (warnLargeText)
                {
                    warningResult = co_await _ShowLargePasteWarningDialog();
                }

                if (warningResult != ContentDialogResult::Primary)
                {
                    // user rejected the paste
                    co_return;
                }
            }

            co_await winrt::resume_background();
        }

        // Agentmaster (PENDING_INPUT.md §2c): record the paste BEFORE claude can render its placeholder — the
        // one moment the content exists outside claude's process (current Claude Code writes its own
        // paste-cache only at SUBMIT). After the warning dialogs on purpose: a paste the user rejected
        // above never reached claude, so it must never back a placeholder. The registry normalizes it the
        // way WT's paste filter + claude's paste handler will, and keeps it only if claude would collapse it.
        if (!agentPasteSessionId.empty() && agentPasteRegistry)
        {
            try
            {
                agentPasteRegistry->NotePastedText(agentPasteSessionId, std::wstring{ text });
            }
            catch (...)
            {
                // Rule #18. Recovery: the paste proceeds un-journaled (a later fork/copy of this draft then
                // falls back to the paste-cache tier) — never let the journal cost the user their paste.
                ::Agentmaster::AgentLogCaughtException(L"_PasteFromClipboardHandler journal");
            }
        }

        // This will end up calling ConptyConnection::WriteInput which calls WriteFile which may block for
        // an indefinite amount of time. Avoid freezes and deadlocks by running this on a background thread.
        assert(!dispatcher.HasThreadAccess());
        eventArgs.HandleClipboardData(text);

        // GH#18821: If broadcast input is active, paste the same text into all other
        // panes on the tab. We do this here (rather than re-reading the
        // clipboard per-pane) so that only one paste warning is shown.
        co_await wil::resume_foreground(dispatcher);
        if (const auto strongThis = weakThis.get())
        {
            if (const auto& tab{ strongThis->_GetFocusedTabImpl() })
            {
                if (tab->TabStatus().IsInputBroadcastActive())
                {
                    tab->GetRootPane()->WalkTree([&](auto&& pane) {
                        if (const auto control = pane->GetTerminalControl())
                        {
                            if (control.ContentId() != sourceId && !control.ReadOnly())
                            {
                                control.RawWriteString(text);
                            }
                        }
                    });
                }
            }
        }
    }
    CATCH_LOG();

    namespace
    {
        // Agentmaster (flows TAB-K3): the selectable, copyable text body of a code-built dialog — what the declared
        // UriErrorDialog's and ControlNoticeDialog's <TextBlock IsTextSelectionEnabled="True"
        // TextWrapping="WrapWholeWords"> with a TextMenuFlyout context menu were (see TerminalPage::_ShowDialogHelper for
        // why no dialog is declared any more). The caller appends its runs to Inlines().
        // Returns the empty text block. Throws only what a XAML element constructor throws (out of memory).
        TextBlock MakeSelectableDialogText()
        {
            TextBlock text;
            text.IsTextSelectionEnabled(true);
            text.TextWrapping(TextWrapping::WrapWholeWords);
            text.ContextFlyout(winrt::Microsoft::Terminal::UI::TextMenuFlyout{});
            return text;
        }

        // Agentmaster (flows TAB-K3): the link dialog, built in code — what the declared UriErrorDialog was: the reason,
        // an empty line, the link in Cascadia Mono, a Cancel button that is the default, and (for an unsafe link only)
        // "Open anyway" as the Secondary button.
        //   reason    - the sentence above the link (why it was not opened, or why it may be unsafe).
        //   uri       - the link itself, shown verbatim.
        //   allowOpen - true for the unsafe-link question: adds "Open anyway" (Secondary); false = a plain notice.
        // Returns the dialog, not yet shown. Throws only what a XAML element constructor throws.
        ContentDialog MakeUriErrorDialog(const winrt::hstring& reason, const winrt::hstring& uri, bool allowOpen)
        {
            ContentDialog dialog;
            auto text = MakeSelectableDialogText();
            Documents::Run reasonRun;
            reasonRun.Text(reason);
            Documents::Run uriRun;
            uriRun.Text(uri);
            uriRun.FontFamily(winrt::Windows::UI::Xaml::Media::FontFamily{ L"Cascadia Mono" });
            text.Inlines().Append(reasonRun);
            text.Inlines().Append(Documents::LineBreak{});
            text.Inlines().Append(Documents::LineBreak{});
            text.Inlines().Append(uriRun);
            dialog.Content(text);
            dialog.CloseButtonText(RS_(L"UriErrorDialog/CloseButtonText"));
            if (allowOpen)
            {
                dialog.SecondaryButtonText(RS_(L"UnsafeUrlConfirmAllowAction"));
            }
            dialog.DefaultButton(ContentDialogButton::Close);
            return dialog;
        }
    }

    safe_void_coroutine TerminalPage::_OpenHyperlinkHandler(const IInspectable /*sender*/, const Microsoft::Terminal::Control::OpenHyperlinkEventArgs eventArgs)
    {
        try
        {
            auto uriString{ eventArgs.Uri() };
            auto parsed = winrt::Windows::Foundation::Uri(uriString);
            if (_IsUriSupported(parsed))
            {
                bool shouldLaunch{ _IsUriConsideredSomewhatSafe(parsed) };

                if (!shouldLaunch)
                {
                    if (auto presenter{ _dialogPresenter.get() })
                    {
                        // Agentmaster (flows TAB-K3): built in code (MakeUriErrorDialog) instead of the declared
                        // UriErrorDialog, whose placement kept it out of UI Automation (see _ShowDialogHelper).
                        auto unopenedUriDialog = MakeUriErrorDialog(RS_(L"UnsafeUrlConfirmText"), uriString, true);

                        // Show the dialog
                        auto result = co_await presenter.ShowDialog(unopenedUriDialog);
                        shouldLaunch = result == ContentDialogResult::Secondary;
                    }
                }

                if (shouldLaunch)
                {
                    ShellExecuteW(nullptr, L"open", uriString.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                }
            }
            else
            {
                _ShowCouldNotOpenDialog(RS_(L"UnsupportedSchemeText"), uriString);
            }
        }
        catch (...)
        {
            LOG_CAUGHT_EXCEPTION();
            _ShowCouldNotOpenDialog(RS_(L"InvalidUriText"), eventArgs.Uri());
        }
    }

    // Method Description:
    // - Opens up a dialog box explaining why we could not open a URI
    // - Agentmaster (flows TAB-K3): the dialog is built in code per call (MakeUriErrorDialog, no "Open anyway") instead
    //   of the declared UriErrorDialog, whose placement kept it out of UI Automation (see _ShowDialogHelper).
    // Arguments:
    // - The reason (unsupported scheme, invalid uri, potentially more in the future)
    // - The uri
    // - Throws only what building or showing a ContentDialog throws (fire and forget: the result is not awaited).
    void TerminalPage::_ShowCouldNotOpenDialog(winrt::hstring reason, winrt::hstring uri)
    {
        if (auto presenter{ _dialogPresenter.get() })
        {
            auto unopenedUriDialog = MakeUriErrorDialog(reason, uri, false);

            // Show the dialog
            presenter.ShowDialog(unopenedUriDialog);
        }
    }

    // Method Description:
    // - Determines if the given URI is currently supported
    // Arguments:
    // - The parsed URI
    // Return value:
    // - True if we support it, false otherwise
    bool TerminalPage::_IsUriSupported(const winrt::Windows::Foundation::Uri& parsedUri)
    {
        if (parsedUri.SchemeName() == L"http" || parsedUri.SchemeName() == L"https")
        {
            return true;
        }
        if (parsedUri.SchemeName() == L"file")
        {
            const auto host = parsedUri.Host();
            // If no hostname was provided or if the hostname was "localhost", Host() will return an empty string
            // and we allow it
            if (host == L"")
            {
                return true;
            }

            // GH#10188: WSL paths are okay. We'll let those through.
            if (host == L"wsl$" || host == L"wsl.localhost")
            {
                return true;
            }

            // TODO: by the OSC 8 spec, if a hostname (other than localhost) is provided, we _should_ be
            // comparing that value against what is returned by GetComputerNameExW and making sure they match.
            // However, ShellExecute does not seem to be happy with file URIs of the form
            //          file://{hostname}/path/to/file.ext
            // and so while we could do the hostname matching, we do not know how to actually open the URI
            // if its given in that form. So for now we ignore all hostnames other than localhost
            return false;
        }

        // In this case, the app manually output a URI other than file:// or
        // http(s)://. We'll trust the user knows what they're doing when
        // clicking on those sorts of links.
        // See discussion in GH#7562 for more details.
        return true;
    }

    bool TerminalPage::_IsUriConsideredSomewhatSafe(const winrt::Windows::Foundation::Uri& parsedUri) const
    {
        const auto& schemeName = parsedUri.SchemeName();

        if (schemeName == L"http" || schemeName == L"https")
        {
            return true;
        }
        if (schemeName == L"file")
        {
            static const auto pathext{ wil::TryGetEnvironmentVariableW<std::wstring>(L"PATHEXT") };
            const auto filename = parsedUri.Path();
            for (const auto& e : til::split_iterator{ std::wstring_view{ pathext }, L';' })
            {
                if (til::ends_with_insensitive_ascii(filename, e))
                {
                    return false;
                }
            }

            return true;
        }
        if (const auto& safeSchemes = _settings.GlobalSettings().SafeUriSchemes())
        {
            for (const auto& scheme : safeSchemes)
            {
                if (til::equals_insensitive_ascii(schemeName, scheme))
                {
                    return true;
                }
            }
        }

        return false;
    }

    // Important! Don't take this eventArgs by reference, we need to extend the
    // lifetime of it to the other side of the co_await!
    safe_void_coroutine TerminalPage::_ControlNoticeRaisedHandler(const IInspectable /*sender*/,
                                                                  const Microsoft::Terminal::Control::NoticeEventArgs eventArgs)
    {
        auto weakThis = get_weak();
        co_await wil::resume_foreground(Dispatcher());
        if (auto page = weakThis.get())
        {
            auto message = eventArgs.Message();

            winrt::hstring title;

            switch (eventArgs.Level())
            {
            case NoticeLevel::Debug:
                title = RS_(L"NoticeDebug"); //\xebe8
                break;
            case NoticeLevel::Info:
                title = RS_(L"NoticeInfo"); // \xe946
                break;
            case NoticeLevel::Warning:
                title = RS_(L"NoticeWarning"); //\xe7ba
                break;
            case NoticeLevel::Error:
                title = RS_(L"NoticeError"); //\xe783
                break;
            }

            page->_ShowControlNoticeDialog(title, message);
        }
    }

    // Agentmaster (flows TAB-K3): show a terminal control's notice (a renderer or connection message, by level) in a
    // dialog BUILT IN CODE per call — what the declared ControlNoticeDialog was: the level's title, the message as
    // selectable, copyable text, an OK button that is the default. Built in code because the declared dialog's placement
    // kept it out of UI Automation (see _ShowDialogHelper).
    //   title   - the level's word (Debug / Information / Warning / Error).
    //   message - the control's message.
    // Fire and forget (the result is not awaited). Throws only what building or showing a ContentDialog throws.
    void TerminalPage::_ShowControlNoticeDialog(const winrt::hstring& title, const winrt::hstring& message)
    {
        if (auto presenter{ _dialogPresenter.get() })
        {
            ContentDialog controlNoticeDialog;
            controlNoticeDialog.Title(winrt::box_value(title));

            // Insert the message
            auto text = MakeSelectableDialogText();
            Documents::Run noticeMessage;
            noticeMessage.Text(message);
            text.Inlines().Append(noticeMessage);
            controlNoticeDialog.Content(text);
            controlNoticeDialog.PrimaryButtonText(RS_(L"ControlNoticeDialog/PrimaryButtonText"));
            controlNoticeDialog.DefaultButton(ContentDialogButton::Primary);

            // Show the dialog
            presenter.ShowDialog(controlNoticeDialog);
        }
    }

    // Method Description:
    // - Copy text from the focused terminal to the Windows Clipboard
    // Arguments:
    // - dismissSelection: if not enabled, copying text doesn't dismiss the selection
    // - singleLine: if enabled, copy contents as a single line of text
    // - withControlSequences: if enabled, the copied plain text contains color/style ANSI escape codes from the selection
    // - formats: dictate which formats need to be copied
    // Return Value:
    // - true iff we we able to copy text (if a selection was active)
    bool TerminalPage::_CopyText(const bool dismissSelection, const bool singleLine, const bool withControlSequences, const CopyFormat formats)
    {
        if (const auto& control{ _GetActiveControl() })
        {
            return control.CopySelectionToClipboard(dismissSelection, singleLine, withControlSequences, formats);
        }
        return false;
    }

    // Method Description:
    // - Send an event (which will be caught by AppHost) to set the progress indicator on the taskbar
    // Arguments:
    // - sender (not used)
    // - eventArgs: the arguments specifying how to set the progress indicator
    safe_void_coroutine TerminalPage::_SetTaskbarProgressHandler(const IInspectable /*sender*/, const IInspectable /*eventArgs*/)
    {
        const auto weak = get_weak();
        co_await wil::resume_foreground(Dispatcher());
        if (const auto strong = weak.get())
        {
            SetTaskbarProgress.raise(*this, nullptr);
        }
    }

    // Method Description:
    // - Send an event (which will be caught by AppHost) to change the show window state of the entire hosting window
    // Arguments:
    // - sender (not used)
    // - args: the arguments specifying how to set the display status to ShowWindow for our window handle
    void TerminalPage::_ShowWindowChangedHandler(const IInspectable /*sender*/, const Microsoft::Terminal::Control::ShowWindowArgs args)
    {
        ShowWindowChanged.raise(*this, args);
    }

    Windows::Foundation::IAsyncOperation<IVectorView<MatchResult>> TerminalPage::_FindPackageAsync(hstring query)
    {
        const PackageManager packageManager = WindowsPackageManagerFactory::CreatePackageManager();
        PackageCatalogReference catalogRef{
            packageManager.GetPredefinedPackageCatalog(PredefinedPackageCatalog::OpenWindowsCatalog)
        };
        catalogRef.PackageCatalogBackgroundUpdateInterval(std::chrono::hours(24));

        ConnectResult connectResult{ nullptr };
        for (int retries = 0;;)
        {
            connectResult = catalogRef.Connect();
            if (connectResult.Status() == ConnectResultStatus::Ok)
            {
                break;
            }

            if (++retries == 3)
            {
                co_return nullptr;
            }
        }

        PackageCatalog catalog = connectResult.PackageCatalog();
        PackageMatchFilter filter = WindowsPackageManagerFactory::CreatePackageMatchFilter();
        filter.Value(query);
        filter.Field(PackageMatchField::Command);
        filter.Option(PackageFieldMatchOption::Equals);

        FindPackagesOptions options = WindowsPackageManagerFactory::CreateFindPackagesOptions();
        options.Filters().Append(filter);
        options.ResultLimit(20);

        const auto result = co_await catalog.FindPackagesAsync(options);
        const IVectorView<MatchResult> pkgList = result.Matches();
        co_return pkgList;
    }

    Windows::Foundation::IAsyncAction TerminalPage::_SearchMissingCommandHandler(const IInspectable /*sender*/, const Microsoft::Terminal::Control::SearchMissingCommandEventArgs args)
    {
        if (!Feature_QuickFix::IsEnabled())
        {
            co_return;
        }

        const auto weak = get_weak();
        const auto dispatcher = Dispatcher();

        // All of the code until resume_foreground is static and
        // doesn't touch `this`, so we don't need weak/strong_ref.
        co_await winrt::resume_background();

        // no packages were found, nothing to suggest
        const auto pkgList = co_await _FindPackageAsync(args.MissingCommand());
        if (!pkgList || pkgList.Size() == 0)
        {
            co_return;
        }

        std::vector<hstring> suggestions;
        suggestions.reserve(pkgList.Size());
        for (const auto& pkg : pkgList)
        {
            // --id and --source ensure we don't collide with another package catalog
            suggestions.emplace_back(fmt::format(FMT_COMPILE(L"winget install --id {} -s winget"), pkg.CatalogPackage().Id()));
        }

        co_await wil::resume_foreground(dispatcher);
        const auto strong = weak.get();
        if (!strong)
        {
            co_return;
        }

        auto term = _GetActiveControl();
        if (!term)
        {
            co_return;
        }
        term.UpdateWinGetSuggestions(single_threaded_vector<hstring>(std::move(suggestions)));
        term.RefreshQuickFixMenu();
    }

    void TerminalPage::_WindowSizeChanged(const IInspectable sender, const Microsoft::Terminal::Control::WindowSizeChangedEventArgs args)
    {
        // Raise if:
        // - Not in quake mode
        // - Not in fullscreen
        // - Only one tab exists
        // - Only one pane exists
        // else:
        // - Reset conpty to its original size back
        // Agentmaster: the one tab can exist with NO focused tab — the Agent Manager page is on screen over
        // it (the old pinned Manager tab kept NumberOfTabs() above 1 whenever a terminal tab existed, so
        // this dereference never met a null). Null-guarded: a page-covered tab resets instead of resizing
        // the window.
        const auto focusedTabImpl{ _GetFocusedTabImpl() };
        if (!WindowProperties().IsQuakeWindow() && !Fullscreen() &&
            NumberOfTabs() == 1 && focusedTabImpl && focusedTabImpl->GetLeafPaneCount() == 1)
        {
            WindowSizeChanged.raise(*this, args);
        }
        else if (const auto& control{ sender.try_as<TermControl>() })
        {
            const auto& connection = control.Connection();

            if (const auto& conpty{ connection.try_as<TerminalConnection::ConptyConnection>() })
            {
                conpty.ResetSize();
            }
        }
    }

    void TerminalPage::_copyToClipboard(const IInspectable, const WriteToClipboardEventArgs args) const
    {
        if (const auto clipboard = clipboard::open(_hostingHwnd.value_or(nullptr)))
        {
            const auto plain = args.Plain();
            const auto html = args.Html();
            const auto rtf = args.Rtf();

            clipboard::write(
                { plain.data(), plain.size() },
                { reinterpret_cast<const char*>(html.data()), html.size() },
                { reinterpret_cast<const char*>(rtf.data()), rtf.size() });
        }
    }

    // Method Description:
    // - Paste text from the Windows Clipboard to the focused terminal
    void TerminalPage::_PasteText()
    {
        if (const auto& control{ _GetActiveControl() })
        {
            control.PasteTextFromClipboard();
        }
    }

    // Function Description:
    // - Called when the settings button is clicked. ShellExecutes the settings
    //   file, as to open it in the default editor for .json files. Does this in
    //   a background thread, as to not hang/crash the UI thread.
    safe_void_coroutine TerminalPage::_LaunchSettings(const SettingsTarget target)
    {
        if (target == SettingsTarget::SettingsUI)
        {
            OpenSettingsUI();
        }
        else
        {
            // This will switch the execution of the function to a background (not
            // UI) thread. This is IMPORTANT, because the Windows.Storage API's
            // (used for retrieving the path to the file) will crash on the UI
            // thread, because the main thread is a STA.
            //
            // NOTE: All remaining code of this function doesn't touch `this`, so we don't need weak/strong_ref.
            // NOTE NOTE: Don't touch `this` when you make changes here.
            co_await winrt::resume_background();

            auto openFile = [](const auto& filePath) {
                HINSTANCE res = ShellExecute(nullptr, nullptr, filePath.c_str(), nullptr, nullptr, SW_SHOW);
                if (static_cast<int>(reinterpret_cast<uintptr_t>(res)) <= 32)
                {
                    ShellExecute(nullptr, nullptr, L"notepad", filePath.c_str(), nullptr, SW_SHOW);
                }
            };

            auto openFolder = [](const auto& filePath) {
                HINSTANCE res = ShellExecute(nullptr, nullptr, filePath.c_str(), nullptr, nullptr, SW_SHOW);
                if (static_cast<int>(reinterpret_cast<uintptr_t>(res)) <= 32)
                {
                    ShellExecute(nullptr, nullptr, L"open", filePath.c_str(), nullptr, SW_SHOW);
                }
            };

            switch (target)
            {
            case SettingsTarget::DefaultsFile:
                openFile(CascadiaSettings::DefaultSettingsPath());
                break;
            case SettingsTarget::SettingsFile:
                openFile(CascadiaSettings::SettingsPath());
                break;
            case SettingsTarget::Directory:
                openFolder(CascadiaSettings::SettingsDirectory());
                break;
            case SettingsTarget::AllFiles:
                openFile(CascadiaSettings::DefaultSettingsPath());
                openFile(CascadiaSettings::SettingsPath());
                break;
            }
        }
    }

    // Method Description:
    // - Responds to the TabView control's Tab Closing event by removing
    //      the indicated tab from the set and focusing another one.
    //      The event is cancelled so App maintains control over the
    //      items in the tabview.
    // Arguments:
    // - sender: the control that originated this event
    // - eventArgs: the event's constituent arguments
    void TerminalPage::_OnTabCloseRequested(const IInspectable& /*sender*/, const MUX::Controls::TabViewTabCloseRequestedEventArgs& eventArgs)
    {
        // Agentmaster: honor the cog's "Close tab with middle-mouse click" toggle even for tabs whose
        // X is shown — WinUI raises this same event for its native middle-click close, and
        // _OnTabPointerPressed flagged whether the in-flight close came from the middle button. Consume
        // the flag one-shot (so a later X-button close on this tab isn't mistaken for a middle click).
        const bool fromMiddleClick = _middleClickClosePending;
        _middleClickClosePending = false;
        if (fromMiddleClick && !_appSettings.closeTabOnMiddleClick)
        {
            return;
        }

        const auto tabViewItem = eventArgs.Tab();
        if (auto tab{ _GetTabByTabViewItem(tabViewItem) })
        {
            _HandleCloseTabRequested(tab);
        }
    }

    TermControl TerminalPage::_CreateNewControlAndContent(const Settings::TerminalSettingsCreateResult& settings, const ITerminalConnection& connection)
    {
        // Do any initialization that needs to apply to _every_ TermControl we
        // create here.
        const auto content = _manager.CreateCore(*settings.DefaultSettings(), settings.UnfocusedSettings().try_as<IControlAppearance>(), connection);
        const TermControl control{ content };
        return _SetupControl(control);
    }

    TermControl TerminalPage::_AttachControlToContent(const uint64_t& contentId)
    {
        if (const auto& content{ _manager.TryLookupCore(contentId) })
        {
            // We have to pass in our current keybindings, because that's an
            // object that belongs to this TerminalPage, on this thread. If we
            // don't, then when we move the content to another thread, and it
            // tries to handle a key, it'll callback on the original page's
            // stack, inevitably resulting in a wrong_thread
            return _SetupControl(TermControl::NewControlByAttachingContent(content));
        }
        return nullptr;
    }

    TermControl TerminalPage::_SetupControl(const TermControl& term)
    {
        // GH#12515: ConPTY assumes it's hidden at the start. If we're not, let it know now.
        if (_visible)
        {
            term.WindowVisibilityChanged(_visible);
        }

        // Even in the case of re-attaching content from another window, this
        // will correctly update the control's owning HWND
        if (_hostingHwnd.has_value())
        {
            term.OwningHwnd(reinterpret_cast<uint64_t>(*_hostingHwnd));
        }

        term.KeyBindings(*_bindings);

        _RegisterTerminalEvents(term);
        return term;
    }

    // Method Description:
    // - Creates a pane and returns a shared_ptr to it
    // - The caller should handle where the pane goes after creation,
    //   either to split an already existing pane or to create a new tab with it
    // Arguments:
    // - newTerminalArgs: an object that may contain a blob of parameters to
    //   control which profile is created and with possible other
    //   configurations. See CascadiaSettings::BuildSettings for more details.
    // - sourceTab: an optional tab reference that indicates that the created
    //   pane should be a duplicate of the tab's focused pane
    // - existingConnection: optionally receives a connection from the outside
    //   world instead of attempting to create one
    // Return Value:
    // - If the newTerminalArgs required us to open the pane as a new elevated
    //   connection, then we'll return nullptr. Otherwise, we'll return a new
    //   Pane for this connection.
    std::shared_ptr<Pane> TerminalPage::_MakeTerminalPane(const NewTerminalArgs& newTerminalArgs,
                                                          const winrt::TerminalApp::Tab& sourceTab,
                                                          TerminalConnection::ITerminalConnection existingConnection)
    {
        // First things first - Check for making a pane from content ID.
        if (newTerminalArgs &&
            newTerminalArgs.ContentId() != 0)
        {
            // Don't need to worry about duplicating or anything - we'll
            // serialize the actual profile's GUID along with the content guid.
            const auto& profile = _settings.GetProfileForArgs(newTerminalArgs);
            const auto control = _AttachControlToContent(newTerminalArgs.ContentId());
            auto paneContent{ winrt::make<TerminalPaneContent>(profile, _terminalSettingsCache, control) };
            return std::make_shared<Pane>(paneContent);
        }

        Settings::TerminalSettingsCreateResult controlSettings{ nullptr };
        Profile profile{ nullptr };

        if (const auto& tabImpl{ _GetTabImpl(sourceTab) })
        {
            profile = tabImpl->GetFocusedProfile();
            if (profile)
            {
                // TODO GH#5047 If we cache the NewTerminalArgs, we no longer need to do this.
                profile = GetClosestProfileForDuplicationOfProfile(profile);
                controlSettings = Settings::TerminalSettings::CreateWithProfile(_settings, profile);
                const auto workingDirectory = tabImpl->GetActiveTerminalControl().WorkingDirectory();
                if (Utils::IsValidDirectory(workingDirectory.c_str()))
                {
                    controlSettings.DefaultSettings()->StartingDirectory(workingDirectory);
                }
            }
        }
        if (!profile)
        {
            profile = _settings.GetProfileForArgs(newTerminalArgs);
            controlSettings = Settings::TerminalSettings::CreateWithNewTerminalArgs(_settings, newTerminalArgs);
        }

        // Try to handle auto-elevation
        if (_maybeElevate(newTerminalArgs, controlSettings, profile))
        {
            return nullptr;
        }

        const auto sessionId = controlSettings.DefaultSettings()->SessionId();
        const auto hasSessionId = sessionId != winrt::guid{};

        auto connection = existingConnection ? existingConnection : _CreateConnectionFromSettings(profile, *controlSettings.DefaultSettings(), hasSessionId);
        if (existingConnection)
        {
            connection.Resize(controlSettings.DefaultSettings()->InitialRows(), controlSettings.DefaultSettings()->InitialCols());
        }

        TerminalConnection::ITerminalConnection debugConnection{ nullptr };
        if (_settings.GlobalSettings().DebugFeaturesEnabled())
        {
            const auto window = CoreWindow::GetForCurrentThread();
            const auto rAltState = window.GetKeyState(VirtualKey::RightMenu);
            const auto lAltState = window.GetKeyState(VirtualKey::LeftMenu);
            const auto bothAltsPressed = WI_IsFlagSet(lAltState, CoreVirtualKeyStates::Down) &&
                                         WI_IsFlagSet(rAltState, CoreVirtualKeyStates::Down);
            if (bothAltsPressed)
            {
                std::tie(connection, debugConnection) = OpenDebugTapConnection(connection);
            }
        }

        const auto control = _CreateNewControlAndContent(controlSettings, connection);

        if (hasSessionId)
        {
            using namespace std::string_view_literals;

            const auto settingsDir = CascadiaSettings::SettingsDirectory();
            const auto admin = IsRunningElevated();
            const auto filenamePrefix = admin ? L"elevated_"sv : L"buffer_"sv;
            const auto path = fmt::format(FMT_COMPILE(L"{}\\{}{}.txt"), settingsDir, filenamePrefix, sessionId);
            control.RestoreFromPath(path);
        }

        auto paneContent{ winrt::make<TerminalPaneContent>(profile, _terminalSettingsCache, control) };

        auto resultPane = std::make_shared<Pane>(paneContent);

        if (debugConnection) // this will only be set if global debugging is on and tap is active
        {
            auto newControl = _CreateNewControlAndContent(controlSettings, debugConnection);
            // Split (auto) with the debug tap.
            auto debugContent{ winrt::make<TerminalPaneContent>(profile, _terminalSettingsCache, newControl) };
            auto debugPane = std::make_shared<Pane>(debugContent);

            // Since we're doing this split directly on the pane (instead of going through Tab,
            // we need to handle the panes 'active' states

            // Set the pane we're splitting to active (otherwise Split will not do anything)
            resultPane->SetActive();
            auto [original, _] = resultPane->Split(SplitDirection::Automatic, 0.5f, debugPane);

            // Set the non-debug pane as active
            resultPane->ClearActive();
            original->SetActive();
        }

        return resultPane;
    }

    // NOTE: callers of _MakePane should be able to accept nullptr as a return
    // value gracefully.
    std::shared_ptr<Pane> TerminalPage::_MakePane(const INewContentArgs& contentArgs,
                                                  const winrt::TerminalApp::Tab& sourceTab,
                                                  TerminalConnection::ITerminalConnection existingConnection)

    {
        const auto& newTerminalArgs{ contentArgs.try_as<NewTerminalArgs>() };
        if (contentArgs == nullptr || newTerminalArgs != nullptr || contentArgs.Type().empty())
        {
            // Terminals are of course special, and have to deal with debug taps, duplicating the tab, etc.
            return _MakeTerminalPane(newTerminalArgs, sourceTab, existingConnection);
        }

        IPaneContent content{ nullptr };

        const auto& paneType{ contentArgs.Type() };
        if (paneType == L"scratchpad")
        {
            const auto& scratchPane{ winrt::make_self<ScratchpadContent>() };

            // This is maybe a little wacky - add our key event handler to the pane
            // we made. So that we can get actions for keys that the content didn't
            // handle.
            scratchPane->GetRoot().KeyDown({ get_weak(), &TerminalPage::_KeyDownHandler });

            content = *scratchPane;
        }
        else if (paneType == L"agentManager")
        {
            // Agentmaster: the Agent Manager is a window PAGE now (behind the tab strip's Home button — the
            // one way to open it), never a tab or pane. A request for its content type — a user-authored
            // newTab/splitPane action naming it, or an old layout that captured one — must not mint a
            // second, freshly wired Manager inside a pane (it would re-point _agentManagerContent away from
            // the page). Refuse it; callers of _MakePane accept nullptr (see the NOTE above).
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[manager-page] refused an 'agentManager' pane request \x2014 the Agent Manager is a page (open it with the Home button)\n");
            return nullptr;
        }
        else if (paneType == L"settings")
        {
            content = _makeSettingsContent();
        }
        else if (paneType == L"snippets")
        {
            // Prevent the user from opening a bunch of snippets panes.
            //
            // Look at the focused tab, and if it already has one, then just focus it.
            if (const auto& focusedTab{ _GetFocusedTabImpl() })
            {
                const auto rootPane{ focusedTab->GetRootPane() };
                const bool found = rootPane == nullptr ? false : rootPane->WalkTree([](const auto& p) -> bool {
                    if (const auto& snippets{ p->GetContent().try_as<SnippetsPaneContent>() })
                    {
                        snippets->Focus(FocusState::Programmatic);
                        return true;
                    }
                    return false;
                });
                // Bail out if we already found one.
                if (found)
                {
                    return nullptr;
                }
            }

            const auto& tasksContent{ winrt::make_self<SnippetsPaneContent>() };
            tasksContent->UpdateSettings(_settings);
            tasksContent->GetRoot().KeyDown({ this, &TerminalPage::_KeyDownHandler });
            tasksContent->DispatchCommandRequested({ this, &TerminalPage::_OnDispatchCommandRequested });
            if (const auto& termControl{ _GetActiveControl() })
            {
                tasksContent->SetLastActiveControl(termControl);
            }

            content = *tasksContent;
        }
        else if (paneType == L"x-markdown")
        {
            if (Feature_MarkdownPane::IsEnabled())
            {
                const auto& markdownContent{ winrt::make_self<MarkdownPaneContent>(L"") };
                markdownContent->UpdateSettings(_settings);
                markdownContent->GetRoot().KeyDown({ this, &TerminalPage::_KeyDownHandler });

                // This one doesn't use DispatchCommand, because we don't create
                // Command's freely at runtime like we do with just plain old actions.
                markdownContent->DispatchActionRequested([weak = get_weak()](const auto& sender, const auto& actionAndArgs) {
                    if (const auto& page{ weak.get() })
                    {
                        page->_actionDispatch->DoAction(sender, actionAndArgs);
                    }
                });
                if (const auto& termControl{ _GetActiveControl() })
                {
                    markdownContent->SetLastActiveControl(termControl);
                }

                content = *markdownContent;
            }
        }

        assert(content);

        return std::make_shared<Pane>(content);
    }

    void TerminalPage::_restartPaneConnection(
        const TerminalApp::TerminalPaneContent& paneContent,
        const winrt::Windows::Foundation::IInspectable&)
    {
        // Agentmaster: GUARD — never restart a tab that was restored on relaunch but NEVER activated.
        // Such a tab's TermControl core was never initialized: TermControl::_InitializeTerminal (which
        // calls ControlCore::Initialize -> Terminal::Create, the ONLY place _stateMachine + _mainBuffer
        // are built) is gated on the SwapChainPanel's first non-zero layout, which only fires when the tab
        // is first shown — and the connection is therefore still NotConnected (Start() is deferred to that
        // same init). Restarting it would call control.HardResetWithoutErase() (Terminal::HardReset-
        // WithoutErase derefs the still-null _stateMachine) and then Start() the new connection (whose
        // first output reaches _connectionOutputHandler -> Terminal::Write on the still-null _mainBuffer)
        // => AV 0xC0000005 in Microsoft.Terminal.Control.dll. There is nothing running to restart: the
        // tab's existing connection (a --resume for a managed session) starts cleanly via the lazy-init
        // path the moment it is first shown. So skip — covering BOTH the managed-agent path
        // (_RestartManagedSession) and the upstream shell fallthrough below. (Reachable because the TAB
        // context menu's "Restart session" is enabled for any terminal tab regardless of state —
        // Tab::_UpdateMenuItemStates — unlike the in-control menu, which only offers it for >= Closed.)
        if (paneContent)
        {
            if (const auto control{ paneContent.GetTermControl() };
                control && control.ConnectionState() == ConnectionState::NotConnected)
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[restart] skipped \x2014 connection not started (tab never activated)\n");
                return;
            }
        }

        // Agentmaster: a managed Claude/Codex pane restarts by RESUMING its current conversation, NOT by
        // replaying its original launch commandline. The launch commandline is `--session-id <id>` for a
        // fresh session (which collides with the now-existing transcript after the first turn — claude
        // refuses an in-use id, so the relaunch dies immediately) or a `--fork-session` form for a fork
        // (which would re-fork from the parent). _RestartManagedSession rebuilds the connection from the
        // CURRENT conversation state (resume, transcript/rollout-gated), swaps it in, and re-points the
        // stdin injector; it returns false for a plain shell / external tab, which falls through to the
        // upstream replay below (correct there — a shell has no conversation to resume).
        //
        // Agentmaster (HOOKS.md "Interrupted turns"): a managed Claude session whose last turn the USER
        // interrupted (Esc) is asked about first — "Restart uninterrupted" continues that turn after the restart
        // (one rewind line in the transcript before the new claude starts), "Restart interrupted" keeps it
        // interrupted. A session in the middle of a turn the restarted claude would continue by itself, or whose
        // turn stopped on an API error (2026-11-06), is asked the same pair about that turn instead. The question
        // is async: it returns true while it is up, and its answer restarts this pane
        // (_RestartPaneWithTurnChoice). Every other restart goes on below exactly as before.
        // Agentmaster (FOLDER_GATE.md — THE MISSING-FOLDER GATE): a managed session whose folder is gone is asked about its folder
        // FIRST, before any question about its turn: a restart there only fails. The answer runs this restart again.
        if (paneContent && _sessionRegistry)
        {
            if (const auto control{ paneContent.GetTermControl() })
            {
                if (const auto managedId = _ManagedSessionForConnection(control.Connection()); !managedId.empty())
                {
                    if (const auto info = _sessionRegistry->GetWithoutQueue(managedId);
                        info && !_FolderGatePasses(managedId, info->workingDir, L"its restart", [weak = get_weak(), paneContent](std::wstring) {
                            if (const auto self = weak.get())
                            {
                                self->_restartPaneConnection(paneContent, nullptr);
                            }
                        }))
                    {
                        return;
                    }
                }
            }
        }
        if (_AskBeforeRestartIfInterrupted(paneContent))
        {
            return;
        }
        if (_RestartManagedSession(paneContent))
        {
            return;
        }

        // Note: callers are likely passing in `nullptr` as the args here, as
        // the TermControl.RestartTerminalRequested event doesn't actually pass
        // any args upwards itself. If we ever change this, make sure you check
        // for nulls
        if (const auto& connection{ _duplicateConnectionForRestart(paneContent) })
        {
            // Reset the terminal's VT state before attaching the new connection.
            // The previous client may have left dirty modes (e.g., bracketed
            // paste, mouse tracking, alternate buffer, kitty keyboard) that
            // would corrupt input/output for the new shell process.
            const auto& termControl = paneContent.GetTermControl();
            termControl.HardResetWithoutErase();
            termControl.Connection(connection);
            _LaneMarkAllDirty(); // Agentmaster (UI_THREAD.md §20e): the control's connection changed — the lanes' tab table walks it again
            connection.Start();
        }
    }

    // Method Description:
    // - Sets background image and applies its settings (stretch, opacity and alignment)
    // - Checks path validity
    // Arguments:
    // - newAppearance
    // Return Value:
    // - <none>
    void TerminalPage::_SetBackgroundImage(const winrt::Microsoft::Terminal::Settings::Model::IAppearanceConfig& newAppearance)
    {
        if (!_settings.GlobalSettings().UseBackgroundImageForWindow())
        {
            _tabContent.Background(nullptr);
            return;
        }

        const auto path = newAppearance.BackgroundImagePath().Resolved();
        if (path.empty())
        {
            _tabContent.Background(nullptr);
            return;
        }

        Windows::Foundation::Uri imageUri{ nullptr };
        try
        {
            imageUri = Windows::Foundation::Uri{ path };
        }
        catch (...)
        {
            LOG_CAUGHT_EXCEPTION();
            _tabContent.Background(nullptr);
            return;
        }
        // Check if the image brush is already pointing to the image
        // in the modified settings; if it isn't (or isn't there),
        // set a new image source for the brush

        auto brush = _tabContent.Background().try_as<Media::ImageBrush>();
        Media::Imaging::BitmapImage imageSource = brush == nullptr ? nullptr : brush.ImageSource().try_as<Media::Imaging::BitmapImage>();

        if (imageSource == nullptr ||
            imageSource.UriSource() == nullptr ||
            !imageSource.UriSource().Equals(imageUri))
        {
            Media::ImageBrush b{};
            // Note that BitmapImage handles the image load asynchronously,
            // which is especially important since the image
            // may well be both large and somewhere out on the
            // internet.
            Media::Imaging::BitmapImage image(imageUri);
            b.ImageSource(image);
            _tabContent.Background(b);
        }

        // Pull this into a separate block. If the image didn't change, but the
        // properties of the image did, we should still update them.
        if (const auto newBrush{ _tabContent.Background().try_as<Media::ImageBrush>() })
        {
            newBrush.Stretch(newAppearance.BackgroundImageStretchMode());
            newBrush.Opacity(newAppearance.BackgroundImageOpacity());
        }
    }

    // Method Description:
    // - Hook up keybindings, and refresh the UI of the terminal.
    //   This includes update the settings of all the tabs according
    //   to their profiles, update the title and icon of each tab, and
    //   finally create the tab flyout
    void TerminalPage::_RefreshUIForSettingsReload()
    {
        // Agentmaster: the pane walk below makes every TermControl raise
        // PropertyChanged("BackgroundBrush"), whose handler runs the O(tabs) _updateThemeColors —
        // quadratic per reload. Coalesce: suppress the re-entry for the duration and run the one
        // deliberate pass at "Begin Theme handling" below (scope_exit so an exception can't leave
        // theme updates permanently suppressed).
        _themeColorUpdatesSuppressed = true;
        const auto releaseThemeSuppression = wil::scope_exit([&]() { _themeColorUpdatesSuppressed = false; });

        // Re-wire the keybindings to their handlers, as we'll have created a
        // new AppKeyBindings object.
        _HookupKeyBindings(_settings.ActionMap());

        // Refresh UI elements

        // Recreate the TerminalSettings cache here. We'll use that as we're
        // updating terminal panes, so that we don't have to build a _new_
        // TerminalSettings for every profile we update - we can just look them
        // up the previous ones we built.
        _terminalSettingsCache->Reset(_settings);

        for (const auto& tab : _tabs)
        {
            // Agentmaster (fail-open): this loop runs under a raised settings event with no catch
            // between here and the dispatcher boundary — one tab whose refresh throws would abort
            // the reload for every LATER tab and then std::terminate the whole multi-window process.
            // Contain per tab: the broken tab keeps its old settings, everything else stays current,
            // and the throw lands in hooks.log with its VEH throw-site stack (Rule #18).
            try
            {
                if (auto tabImpl{ _GetTabImpl(tab) })
                {
                    // Let the tab know that there are new settings. It's up to each content to decide what to do with them.
                    tabImpl->UpdateSettings(_settings);

                    // Update the icon of the tab for the currently focused profile in that tab.
                    // Only do this for TerminalTabs. Other types of tabs won't have multiple panes
                    // and profiles so the Title and Icon will be set once and only once on init.
                    _UpdateTabIcon(*tabImpl);

                    // Force the TerminalTab to re-grab its currently active control's title.
                    tabImpl->UpdateTitle();
                }

                auto tabImpl{ winrt::get_self<Tab>(tab) };
                tabImpl->SetActionMap(_settings.ActionMap());
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"_RefreshUIForSettingsReload per-tab");
            }
        }

        if (const auto focusedTab{ _GetFocusedTabImpl() })
        {
            if (const auto profile{ focusedTab->GetFocusedProfile() })
            {
                _SetBackgroundImage(profile.DefaultAppearance());
            }
        }

        // repopulate the new tab button's flyout with entries for each
        // profile, which might have changed
        _UpdateTabWidthMode();
        _CreateNewTabFlyout();

        // Reload the current value of alwaysOnTop from the settings file. This
        // will let the user hot-reload this setting, but any runtime changes to
        // the alwaysOnTop setting will be lost.
        _isAlwaysOnTop = _settings.GlobalSettings().AlwaysOnTop();
        AlwaysOnTopChanged.raise(*this, nullptr);

        _showTabsFullscreen = _settings.GlobalSettings().ShowTabsFullscreen();

        // Settings AllowDependentAnimations will affect whether animations are
        // enabled application-wide, so we don't need to check it each time we
        // want to create an animation.
        WUX::Media::Animation::Timeline::AllowDependentAnimations(!_settings.GlobalSettings().DisableAnimations());

        _tabRow.ShowElevationShield(IsRunningElevated() && _settings.GlobalSettings().ShowAdminShield());

        Media::SolidColorBrush transparent{ Windows::UI::Colors::Transparent() };
        _tabView.Background(transparent);

        ////////////////////////////////////////////////////////////////////////
        // Begin Theme handling
        // Agentmaster: the ONE coalesced theme pass for this reload (see the suppression at the top).
        _themeColorUpdatesSuppressed = false;
        _updateThemeColors();

        _updateAllTabCloseButtons();

        // The user may have changed the "show title in titlebar" setting.
        TitleChanged.raise(*this, nullptr);
    }

    void TerminalPage::_updateAllTabCloseButtons()
    {
        // Update the state of the CloseButtonOverlayMode property of
        // our TabView, to match the tab.showCloseButton property in the theme.
        //
        // Also update every tab's individual IsClosable to match the same property.
        const auto theme = _settings.GlobalSettings().CurrentTheme();
        const auto themeVisibility = (theme && theme.Tab()) ?
                                         theme.Tab().ShowCloseButton() :
                                         Settings::Model::TabCloseButtonVisibility::Always;
        // Agentmaster: the cog's "Show close (x) button on tabs" overrides the theme's policy —
        // when off, every tab is forced to Never.
        const auto visibility = _appSettings.showTabCloseButton ? themeVisibility : Settings::Model::TabCloseButtonVisibility::Never;

        // The manual middle-click hook is needed only when the X is hidden (WinUI raises no native
        // close then), and is itself gated by the cog's "Close tab with middle-mouse click" toggle.
        _tabItemMiddleClickHookEnabled = (visibility == Settings::Model::TabCloseButtonVisibility::Never) && _appSettings.closeTabOnMiddleClick;

        for (const auto& tab : _tabs)
        {
            tab.CloseButtonVisibility(visibility);
        }

        switch (visibility)
        {
        case Settings::Model::TabCloseButtonVisibility::Never:
            _tabView.CloseButtonOverlayMode(MUX::Controls::TabViewCloseButtonOverlayMode::Auto);
            break;
        case Settings::Model::TabCloseButtonVisibility::Hover:
            _tabView.CloseButtonOverlayMode(MUX::Controls::TabViewCloseButtonOverlayMode::OnPointerOver);
            break;
        case Settings::Model::TabCloseButtonVisibility::ActiveOnly:
        default:
            _tabView.CloseButtonOverlayMode(MUX::Controls::TabViewCloseButtonOverlayMode::Always);
            break;
        }
    }

    // Method Description:
    // - Sets the initial actions to process on startup. We'll make a copy of
    //   this list, and process these actions when we're loaded.
    // - This function will have no effective result after Create() is called.
    // Arguments:
    // - actions: a list of Actions to process on startup.
    // Return Value:
    // - <none>
    void TerminalPage::SetStartupActions(std::vector<ActionAndArgs> actions)
    {
        _startupActions = std::move(actions);
    }

    void TerminalPage::SetStartupConnection(ITerminalConnection connection)
    {
        _startupConnection = std::move(connection);
    }

    winrt::TerminalApp::IDialogPresenter TerminalPage::DialogPresenter() const
    {
        return _dialogPresenter.get();
    }

    void TerminalPage::DialogPresenter(winrt::TerminalApp::IDialogPresenter dialogPresenter)
    {
        _dialogPresenter = dialogPresenter;
    }

    // Method Description:
    // - Get the combined taskbar state for the page. This is the combination of
    //   all the states of all the tabs, which are themselves a combination of
    //   all their panes. Taskbar states are given a priority based on the rules
    //   in:
    //   https://docs.microsoft.com/en-us/windows/win32/api/shobjidl_core/nf-shobjidl_core-itaskbarlist3-setprogressstate
    //   under "How the Taskbar Button Chooses the Progress Indicator for a Group"
    // Arguments:
    // - <none>
    // Return Value:
    // - A TaskbarState object representing the combined taskbar state and
    //   progress percentage of all our tabs.
    winrt::TerminalApp::TaskbarState TerminalPage::TaskbarState() const
    {
        auto state{ winrt::make<winrt::TerminalApp::implementation::TaskbarState>() };

        for (const auto& tab : _tabs)
        {
            if (auto tabImpl{ _GetTabImpl(tab) })
            {
                auto tabState{ tabImpl->GetCombinedTaskbarState() };
                // lowest priority wins
                if (tabState.Priority() < state.Priority())
                {
                    state = tabState;
                }
            }
        }

        return state;
    }

    // Method Description:
    // - This is the method that App will call when the titlebar
    //   has been clicked. It dismisses any open flyouts.
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    void TerminalPage::TitlebarClicked()
    {
        if (_newTabButton && _newTabButton.Flyout())
        {
            _newTabButton.Flyout().Hide();
        }
        _DismissTabContextMenus();
    }

    // Method Description:
    // - Notifies all attached console controls that the visibility of the
    //   hosting window has changed. The underlying PTYs may need to know this
    //   for the proper response to `::GetConsoleWindow()` from a Win32 console app.
    // Arguments:
    // - showOrHide: Show is true; hide is false.
    // Return Value:
    // - <none>
    void TerminalPage::WindowVisibilityChanged(const bool showOrHide)
    {
        _visible = showOrHide;
        for (const auto& tab : _tabs)
        {
            if (auto tabImpl{ _GetTabImpl(tab) })
            {
                // Manually enumerate the panes in each tab; this will let us recycle TerminalSettings
                // objects but only have to iterate one time.
                tabImpl->GetRootPane()->WalkTree([&](auto&& pane) {
                    if (auto control = pane->GetTerminalControl())
                    {
                        control.WindowVisibilityChanged(showOrHide);
                    }
                });
            }
        }
        // Agentmaster (UI_THREAD.md §20i item 6): a minimized window's summary panels sleep (no timer, no transcript reads)
        // and catch up when it is restored. noexcept, two change-gated calls.
        _SyncSummaryViews();
    }

    // Method Description:
    // - Called when the user tries to do a search using keybindings.
    //   This will tell the active terminal control of the passed tab
    //   to create a search box and enable find process.
    // Arguments:
    // - tab: the tab where the search box should be created
    // Return Value:
    // - <none>
    void TerminalPage::_Find(const Tab& tab)
    {
        if (const auto& control{ tab.GetActiveTerminalControl() })
        {
            control.CreateSearchBoxControl();
        }
    }

    // Method Description:
    // - Toggles borderless mode. Hides the tab row, and raises our
    //   FocusModeChanged event.
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    void TerminalPage::ToggleFocusMode()
    {
        SetFocusMode(!_isInFocusMode);
    }

    void TerminalPage::SetFocusMode(const bool inFocusMode)
    {
        const auto newInFocusMode = inFocusMode;
        if (newInFocusMode != FocusMode())
        {
            _isInFocusMode = newInFocusMode;
            _UpdateTabView();
            FocusModeChanged.raise(*this, nullptr);
        }
    }

    // Method Description:
    // - Toggles fullscreen mode. Hides the tab row, and raises our
    //   FullscreenChanged event.
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    void TerminalPage::ToggleFullscreen()
    {
        SetFullscreen(!_isFullscreen);
    }

    // Method Description:
    // - Toggles always on top mode. Raises our AlwaysOnTopChanged event.
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    void TerminalPage::ToggleAlwaysOnTop()
    {
        _isAlwaysOnTop = !_isAlwaysOnTop;
        AlwaysOnTopChanged.raise(*this, nullptr);
    }

    // Method Description:
    // - Sets the tab split button color when a new tab color is selected
    // Arguments:
    // - color: The color of the newly selected tab, used to properly calculate
    //          the foreground color of the split button (to match the font
    //          color of the tab)
    // - accentColor: the actual color we are going to use to paint the tab row and
    //                split button, so that there is some contrast between the tab
    //                and the non-client are behind it
    // Return Value:
    // - <none>
    void TerminalPage::_SetNewTabButtonColor(const til::color color, const til::color accentColor)
    {
        // Agentmaster: unchanged-input gate — this repaint (9 resource inserts + two animated
        // VisualStateManager transitions) runs on every _updateThemeColors pass, i.e. every
        // selection / active-pane / window-activation change. Identical inputs produce an
        // identical repaint, so skip it.
        const std::pair<til::color, til::color> newTabButtonColorKey{ color, accentColor };
        if (_lastNewTabButtonColorKey == newTabButtonColorKey)
        {
            return;
        }
        _lastNewTabButtonColorKey = newTabButtonColorKey;

        constexpr auto lightnessThreshold = 0.6f;
        // TODO GH#3327: Look at what to do with the tab button when we have XAML theming
        const auto isBrightColor = ColorFix::GetLightness(color) >= lightnessThreshold;
        const auto isLightAccentColor = ColorFix::GetLightness(accentColor) >= lightnessThreshold;
        const auto hoverColorAdjustment = isLightAccentColor ? -0.05f : 0.05f;
        const auto pressedColorAdjustment = isLightAccentColor ? -0.1f : 0.1f;

        const auto foregroundColor = isBrightColor ? Colors::Black() : Colors::White();
        const auto hoverColor = til::color{ ColorFix::AdjustLightness(accentColor, hoverColorAdjustment) };
        const auto pressedColor = til::color{ ColorFix::AdjustLightness(accentColor, pressedColorAdjustment) };

        Media::SolidColorBrush backgroundBrush{ accentColor };
        Media::SolidColorBrush backgroundHoverBrush{ hoverColor };
        Media::SolidColorBrush backgroundPressedBrush{ pressedColor };
        Media::SolidColorBrush foregroundBrush{ foregroundColor };

        _newTabButton.Resources().Insert(winrt::box_value(L"SplitButtonBackground"), backgroundBrush);
        _newTabButton.Resources().Insert(winrt::box_value(L"SplitButtonBackgroundPointerOver"), backgroundHoverBrush);
        _newTabButton.Resources().Insert(winrt::box_value(L"SplitButtonBackgroundPressed"), backgroundPressedBrush);

        // Load bearing: The SplitButton uses SplitButtonForegroundSecondary for
        // the secondary button, but {TemplateBinding Foreground} for the
        // primary button.
        _newTabButton.Resources().Insert(winrt::box_value(L"SplitButtonForeground"), foregroundBrush);
        _newTabButton.Resources().Insert(winrt::box_value(L"SplitButtonForegroundPointerOver"), foregroundBrush);
        _newTabButton.Resources().Insert(winrt::box_value(L"SplitButtonForegroundPressed"), foregroundBrush);
        _newTabButton.Resources().Insert(winrt::box_value(L"SplitButtonForegroundSecondary"), foregroundBrush);
        _newTabButton.Resources().Insert(winrt::box_value(L"SplitButtonForegroundSecondaryPressed"), foregroundBrush);

        _newTabButton.Background(backgroundBrush);
        _newTabButton.Foreground(foregroundBrush);

        // This is just like what we do in Tab::_RefreshVisualState. We need
        // to manually toggle the visual state, so the setters in the visual
        // state group will re-apply, and set our currently selected colors in
        // the resources.
        VisualStateManager::GoToState(_newTabButton, L"FlyoutOpen", true);
        VisualStateManager::GoToState(_newTabButton, L"Normal", true);

        // Agentmaster (TAB_STRIP.md "Auto-hiding the tab row"): the ▾ menu button beside "+" wears the same colors, so the
        // pair reads as one control (the old ▾ was this SplitButton's own part).
        _TabRowMenuButtonApplyColors(backgroundBrush, backgroundHoverBrush, backgroundPressedBrush, foregroundBrush);
    }

    // Method Description:
    // - Clears the tab split button color to a system color
    //   (or white if none is found) when the tab's color is cleared
    // - Clears the tab row color to a system color
    //   (or white if none is found) when the tab's color is cleared
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    void TerminalPage::_ClearNewTabButtonColor()
    {
        // TODO GH#3327: Look at what to do with the tab button when we have XAML theming
        winrt::hstring keys[] = {
            L"SplitButtonBackground",
            L"SplitButtonBackgroundPointerOver",
            L"SplitButtonBackgroundPressed",
            L"SplitButtonForeground",
            L"SplitButtonForegroundSecondary",
            L"SplitButtonForegroundPointerOver",
            L"SplitButtonForegroundPressed",
            L"SplitButtonForegroundSecondaryPressed"
        };

        // simply clear any of the colors in the split button's dict
        for (auto keyString : keys)
        {
            auto key = winrt::box_value(keyString);
            if (_newTabButton.Resources().HasKey(key))
            {
                _newTabButton.Resources().Remove(key);
            }
        }

        const auto res = Application::Current().Resources();

        const auto defaultBackgroundKey = winrt::box_value(L"TabViewItemHeaderBackground");
        const auto defaultForegroundKey = winrt::box_value(L"SystemControlForegroundBaseHighBrush");
        winrt::Windows::UI::Xaml::Media::SolidColorBrush backgroundBrush;
        winrt::Windows::UI::Xaml::Media::SolidColorBrush foregroundBrush;

        // TODO: Related to GH#3917 - I think if the system is set to "Dark"
        // theme, but the app is set to light theme, then this lookup still
        // returns to us the dark theme brushes. There's gotta be a way to get
        // the right brushes...
        // See also GH#5741
        if (res.HasKey(defaultBackgroundKey))
        {
            auto obj = res.Lookup(defaultBackgroundKey);
            backgroundBrush = obj.try_as<winrt::Windows::UI::Xaml::Media::SolidColorBrush>();
        }
        else
        {
            backgroundBrush = winrt::Windows::UI::Xaml::Media::SolidColorBrush{ winrt::Windows::UI::Colors::Black() };
        }

        if (res.HasKey(defaultForegroundKey))
        {
            auto obj = res.Lookup(defaultForegroundKey);
            foregroundBrush = obj.try_as<winrt::Windows::UI::Xaml::Media::SolidColorBrush>();
        }
        else
        {
            foregroundBrush = winrt::Windows::UI::Xaml::Media::SolidColorBrush{ winrt::Windows::UI::Colors::White() };
        }

        _newTabButton.Background(backgroundBrush);
        _newTabButton.Foreground(foregroundBrush);

        // Agentmaster (TAB_STRIP.md "Auto-hiding the tab row"): the ▾ menu button follows "+" back to the theme's colors.
        _TabRowMenuButtonClearColors(backgroundBrush, foregroundBrush);
    }

    // Function Description:
    // - This is a helper method to get the commandline out of a
    //   ExecuteCommandline action, break it into subcommands, and attempt to
    //   parse it into actions. This is used by _HandleExecuteCommandline for
    //   processing commandlines in the current WT window.
    // Arguments:
    // - args: the ExecuteCommandlineArgs to synthesize a list of startup actions for.
    // Return Value:
    // - an empty list if we failed to parse; otherwise, a list of actions to execute.
    std::vector<ActionAndArgs> TerminalPage::ConvertExecuteCommandlineToActions(const ExecuteCommandlineArgs& args)
    {
        ::TerminalApp::AppCommandlineArgs appArgs;
        if (appArgs.ParseArgs(args) == 0)
        {
            return appArgs.GetStartupActions();
        }

        return {};
    }

    void TerminalPage::_FocusActiveControl(IInspectable /*sender*/,
                                           IInspectable /*eventArgs*/)
    {
        _FocusCurrentTab(false);
    }

    bool TerminalPage::FocusMode() const
    {
        return _isInFocusMode;
    }

    bool TerminalPage::Fullscreen() const
    {
        return _isFullscreen;
    }

    // Method Description:
    // - Returns true if we're currently in "Always on top" mode. When we're in
    //   always on top mode, the window should be on top of all other windows.
    //   If multiple windows are all "always on top", they'll maintain their own
    //   z-order, with all the windows on top of all other non-topmost windows.
    // Arguments:
    // - <none>
    // Return Value:
    // - true if we should be in "always on top" mode
    bool TerminalPage::AlwaysOnTop() const
    {
        return _isAlwaysOnTop;
    }

    // Method Description:
    // - Returns true if the tab row should be visible when we're in full screen
    //   state.
    // Arguments:
    // - <none>
    // Return Value:
    // - true if the tab row should be visible in full screen state
    bool TerminalPage::ShowTabsFullscreen() const
    {
        return _showTabsFullscreen;
    }

    // Method Description:
    // - Updates the visibility of the tab row when in fullscreen state.
    void TerminalPage::SetShowTabsFullscreen(bool newShowTabsFullscreen)
    {
        if (_showTabsFullscreen == newShowTabsFullscreen)
        {
            return;
        }

        _showTabsFullscreen = newShowTabsFullscreen;

        // if we're currently in fullscreen, update tab view to make
        // sure tabs are given the correct visibility
        if (_isFullscreen)
        {
            _UpdateTabView();
        }
    }

    void TerminalPage::SetFullscreen(bool newFullscreen)
    {
        if (_isFullscreen == newFullscreen)
        {
            return;
        }
        _isFullscreen = newFullscreen;
        _UpdateTabView();
        FullscreenChanged.raise(*this, nullptr);
    }

    // Method Description:
    // - Updates the page's state for isMaximized when the window changes externally.
    void TerminalPage::Maximized(bool newMaximized)
    {
        _isMaximized = newMaximized;
    }

    // Method Description:
    // - Asks the window to change its maximized state.
    void TerminalPage::RequestSetMaximized(bool newMaximized)
    {
        if (_isMaximized == newMaximized)
        {
            return;
        }
        _isMaximized = newMaximized;
        ChangeMaximizeRequested.raise(*this, nullptr);
    }

    TerminalApp::IPaneContent TerminalPage::_makeSettingsContent()
    {
        if (auto app{ winrt::Windows::UI::Xaml::Application::Current().try_as<winrt::TerminalApp::App>() })
        {
            if (auto appPrivate{ winrt::get_self<implementation::App>(app) })
            {
                // Lazily load the Settings UI components so that we don't do it on startup.
                appPrivate->PrepareForSettingsUI();
            }
        }

        // Create the SUI pane content
        auto settingsContent{ winrt::make_self<SettingsPaneContent>(_settings) };
        auto sui = settingsContent->SettingsUI();

        if (_hostingHwnd)
        {
            sui.SetHostingWindow(reinterpret_cast<uint64_t>(*_hostingHwnd));
        }

        // GH#8767 - let unhandled keys in the SUI try to run commands too.
        sui.KeyDown({ get_weak(), &TerminalPage::_KeyDownHandler });

        sui.OpenJson([weakThis{ get_weak() }](auto&& /*s*/, winrt::Microsoft::Terminal::Settings::Model::SettingsTarget e) {
            if (auto page{ weakThis.get() })
            {
                page->_LaunchSettings(e);
            }
        });

        sui.ShowLoadWarningsDialog([weakThis{ get_weak() }](auto&& /*s*/, const Windows::Foundation::Collections::IVectorView<winrt::Microsoft::Terminal::Settings::Model::SettingsLoadWarnings>& warnings) {
            if (auto page{ weakThis.get() })
            {
                page->ShowLoadWarningsDialog.raise(*page, warnings);
            }
        });

        return *settingsContent;
    }

    // Method Description:
    // - Creates a settings UI tab and focuses it. If there's already a settings UI tab open,
    //   just focus the existing one.
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    void TerminalPage::OpenSettingsUI()
    {
        // If we're holding the settings tab's switch command, don't create a new one, switch to the existing one.
        if (!_settingsTab)
        {
            // Create the tab
            auto resultPane = std::make_shared<Pane>(_makeSettingsContent());
            _settingsTab = _CreateNewTabFromPane(resultPane);
        }
        else if (!_LeaveManagerPageOntoSelectedTab(_settingsTab)) // Agentmaster: the page-up + already-selected case raises no SelectionChanged — switch explicitly
        {
            _tabView.SelectedItem(_settingsTab.TabViewItem());
        }
    }

    // Method Description:
    // - Returns a com_ptr to the implementation type of the given tab if it's a Tab.
    //   If the tab is not a TerminalTab, returns nullptr.
    // Arguments:
    // - tab: the projected type of a Tab
    // Return Value:
    // - If the tab is a TerminalTab, a com_ptr to the implementation type.
    //   If the tab is not a TerminalTab, nullptr
    winrt::com_ptr<Tab> TerminalPage::_GetTabImpl(const TerminalApp::Tab& tab)
    {
        winrt::com_ptr<Tab> tabImpl;
        tabImpl.copy_from(winrt::get_self<Tab>(tab));
        return tabImpl;
    }

    // Method Description:
    // - Computes the delta for scrolling the tab's viewport.
    // Arguments:
    // - scrollDirection - direction (up / down) to scroll
    // - rowsToScroll - the number of rows to scroll
    // Return Value:
    // - delta - Signed delta, where a negative value means scrolling up.
    int TerminalPage::_ComputeScrollDelta(ScrollDirection scrollDirection, const uint32_t rowsToScroll)
    {
        return scrollDirection == ScrollUp ? -1 * rowsToScroll : rowsToScroll;
    }

    // Method Description:
    // - Reads system settings for scrolling (based on the step of the mouse scroll).
    // Upon failure fallbacks to default.
    // Return Value:
    // - The number of rows to scroll or a magic value of WHEEL_PAGESCROLL
    // indicating that we need to scroll an entire view height
    uint32_t TerminalPage::_ReadSystemRowsToScroll()
    {
        uint32_t systemRowsToScroll;
        if (!SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &systemRowsToScroll, 0))
        {
            LOG_LAST_ERROR();

            // If SystemParametersInfoW fails, which it shouldn't, fall back to
            // Windows' default value.
            return DefaultRowsToScroll;
        }

        return systemRowsToScroll;
    }

    // Method Description:
    // - Displays a dialog stating the "Touch Keyboard and Handwriting Panel
    //   Service" is disabled.
    void TerminalPage::ShowKeyboardServiceWarning() const
    {
        if (!_IsMessageDismissed(InfoBarMessage::KeyboardServiceWarning))
        {
            if (const auto keyboardServiceWarningInfoBar = FindName(L"KeyboardServiceWarningInfoBar").try_as<MUX::Controls::InfoBar>())
            {
                keyboardServiceWarningInfoBar.IsOpen(true);
            }
        }
    }

    // Function Description:
    // - Helper function to get the OS-localized name for the "Touch Keyboard
    //   and Handwriting Panel Service". If we can't open up the service for any
    //   reason, then we'll just return the service's key, "TabletInputService".
    // Return Value:
    // - The OS-localized name for the TabletInputService
    winrt::hstring _getTabletServiceName()
    {
        wil::unique_schandle hManager{ OpenSCManagerW(nullptr, nullptr, 0) };

        if (LOG_LAST_ERROR_IF(!hManager.is_valid()))
        {
            return winrt::hstring{ TabletInputServiceKey };
        }

        DWORD cchBuffer = 0;
        const auto ok = GetServiceDisplayNameW(hManager.get(), TabletInputServiceKey.data(), nullptr, &cchBuffer);

        // Windows 11 doesn't have a TabletInputService.
        // (It was renamed to TextInputManagementService, because people kept thinking that a
        // service called "tablet-something" is system-irrelevant on PCs and can be disabled.)
        if (ok || GetLastError() != ERROR_INSUFFICIENT_BUFFER)
        {
            return winrt::hstring{ TabletInputServiceKey };
        }

        std::wstring buffer;
        cchBuffer += 1; // Add space for a null
        buffer.resize(cchBuffer);

        if (LOG_LAST_ERROR_IF(!GetServiceDisplayNameW(hManager.get(),
                                                      TabletInputServiceKey.data(),
                                                      buffer.data(),
                                                      &cchBuffer)))
        {
            return winrt::hstring{ TabletInputServiceKey };
        }
        return winrt::hstring{ buffer };
    }

    // Method Description:
    // - Return the fully-formed warning message for the
    //   "KeyboardServiceDisabled" InfoBar. This InfoBar is used to warn the user
    //   if the keyboard service is disabled, and uses the OS localization for
    //   the service's actual name. It's bound to the bar in XAML.
    // Return Value:
    // - The warning message, including the OS-localized service name.
    winrt::hstring TerminalPage::KeyboardServiceDisabledText()
    {
        const auto serviceName{ _getTabletServiceName() };
        const auto text{ RS_fmt(L"KeyboardServiceWarningText", serviceName) };
        return winrt::hstring{ text };
    }

    // Method Description:
    // - Update the RequestedTheme of the specified FrameworkElement and all its
    //   Parent elements. We need to do this so that we can actually theme all
    //   of the elements of the TeachingTip. See GH#9717
    // Arguments:
    // - element: The TeachingTip to set the theme on.
    // Return Value:
    // - <none>
    void TerminalPage::_UpdateTeachingTipTheme(winrt::Windows::UI::Xaml::FrameworkElement element)
    {
        auto theme{ _settings.GlobalSettings().CurrentTheme() };
        auto requestedTheme{ theme.RequestedTheme() };
        while (element)
        {
            element.RequestedTheme(requestedTheme);
            element = element.Parent().try_as<winrt::Windows::UI::Xaml::FrameworkElement>();
        }
    }

    // Method Description:
    // - Display the name and ID of this window in a TeachingTip. If the window
    //   has no name, the name will be presented as "<unnamed-window>".
    // - This can be invoked by either:
    //   * An identifyWindow action, that displays the info only for the current
    //     window
    //   * An identifyWindows action, that displays the info for all windows.
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    void TerminalPage::IdentifyWindow()
    {
        // If we haven't ever loaded the TeachingTip, then do so now and
        // create the toast for it.
        if (_windowIdToast == nullptr)
        {
            if (auto tip{ FindName(L"WindowIdToast").try_as<MUX::Controls::TeachingTip>() })
            {
                _windowIdToast = std::make_shared<Toast>(tip);
                // IsLightDismissEnabled == true is bugged and poorly interacts with multi-windowing.
                // It causes the tip to be immediately dismissed when another tip is opened in another window.
                tip.IsLightDismissEnabled(false);
                // Make sure to use the weak ref when setting up this callback.
                tip.Closed({ get_weak(), &TerminalPage::_FocusActiveControl });
            }
        }
        _UpdateTeachingTipTheme(WindowIdToast().try_as<winrt::Windows::UI::Xaml::FrameworkElement>());

        if (_windowIdToast != nullptr)
        {
            _windowIdToast->Open();
        }
    }

    void TerminalPage::ShowTerminalWorkingDirectory()
    {
        // If we haven't ever loaded the TeachingTip, then do so now and
        // create the toast for it.
        if (_windowCwdToast == nullptr)
        {
            if (auto tip{ FindName(L"WindowCwdToast").try_as<MUX::Controls::TeachingTip>() })
            {
                _windowCwdToast = std::make_shared<Toast>(tip);
                // Make sure to use the weak ref when setting up this
                // callback.
                tip.Closed({ get_weak(), &TerminalPage::_FocusActiveControl });
            }
        }
        _UpdateTeachingTipTheme(WindowCwdToast().try_as<winrt::Windows::UI::Xaml::FrameworkElement>());

        if (_windowCwdToast != nullptr)
        {
            _windowCwdToast->Open();
        }
    }

    // Method Description:
    // - Called when the user hits the "Ok" button on the WindowRenamer TeachingTip.
    // - Will raise an event that will bubble up to the monarch, asking if this
    //   name is acceptable.
    //   - we'll eventually get called back in TerminalPage::WindowName(hstring).
    // Arguments:
    // - <unused>
    // Return Value:
    // - <none>
    void TerminalPage::_WindowRenamerActionClick(const IInspectable& /*sender*/,
                                                 const IInspectable& /*eventArgs*/)
    {
        auto newName = WindowRenamerTextBox().Text();
        _RequestWindowRename(newName);
    }

    void TerminalPage::_RequestWindowRename(const winrt::hstring& newName)
    {
        auto request = winrt::make<implementation::RenameWindowRequestedArgs>(newName);
        // The WindowRenamer is _not_ a Toast - we want it to stay open until
        // the user dismisses it.
        if (WindowRenamer())
        {
            WindowRenamer().IsOpen(false);
        }
        RenameWindowRequested.raise(*this, request);
        // We can't just use request.Successful here, because the handler might
        // (will) be handling this asynchronously, so when control returns to
        // us, this hasn't actually been handled yet. We'll get called back in
        // RenameFailed if this fails.
        //
        // Theoretically we could do a IAsyncOperation<RenameWindowResult> kind
        // of thing with co_return winrt::make<RenameWindowResult>(false).
    }

    // Method Description:
    // - Used to track if the user pressed enter with the renamer open. If we
    //   immediately focus it after hitting Enter on the command palette, then
    //   the Enter keydown will dismiss the command palette and open the
    //   renamer, and then the enter keyup will go to the renamer. So we need to
    //   make sure both a down and up go to the renamer.
    // Arguments:
    // - e: the KeyRoutedEventArgs describing the key that was released
    // Return Value:
    // - <none>
    void TerminalPage::_WindowRenamerKeyDown(const IInspectable& /*sender*/,
                                             const winrt::Windows::UI::Xaml::Input::KeyRoutedEventArgs& e)
    {
        const auto key = e.OriginalKey();
        if (key == Windows::System::VirtualKey::Enter)
        {
            _renamerPressedEnter = true;
        }
    }

    // Method Description:
    // - Manually handle Enter and Escape for committing and dismissing a window
    //   rename. This is highly similar to the TabHeaderControl's KeyUp handler.
    // Arguments:
    // - e: the KeyRoutedEventArgs describing the key that was released
    // Return Value:
    // - <none>
    void TerminalPage::_WindowRenamerKeyUp(const IInspectable& sender,
                                           const winrt::Windows::UI::Xaml::Input::KeyRoutedEventArgs& e)
    {
        const auto key = e.OriginalKey();
        if (key == Windows::System::VirtualKey::Enter && _renamerPressedEnter)
        {
            // User is done making changes, close the rename box
            _WindowRenamerActionClick(sender, nullptr);
        }
        else if (key == Windows::System::VirtualKey::Escape)
        {
            // User wants to discard the changes they made
            WindowRenamerTextBox().Text(_WindowProperties.WindowName());
            WindowRenamer().IsOpen(false);
            _renamerPressedEnter = false;
        }
    }

    // Method Description:
    // - This function stops people from duplicating the base profile, because
    //   it gets ~ ~ weird ~ ~ when they do. Remove when TODO GH#5047 is done.
    Profile TerminalPage::GetClosestProfileForDuplicationOfProfile(const Profile& profile) const noexcept
    {
        if (profile == _settings.ProfileDefaults())
        {
            return _settings.FindProfile(_settings.GlobalSettings().DefaultProfile());
        }
        return profile;
    }

    // Function Description:
    // - Helper to launch a new WT instance elevated. It'll do this by spawning
    //   a helper process, that will ask the shell to elevate the process for
    //   us. This might cause a UAC prompt. The elevation is performed on a
    //   background thread, as to not block the UI thread.
    // Arguments:
    // - newTerminalArgs: A NewTerminalArgs describing the terminal instance
    //   that should be spawned. The Profile should be filled in with the GUID
    //   of the profile we want to launch.
    // Return Value:
    // - <none>
    // Important: Don't take the param by reference, since we'll be doing work
    // on another thread.
    void TerminalPage::_OpenElevatedWT(NewTerminalArgs newTerminalArgs)
    {
        // BODGY
        //
        // We're going to construct the commandline we want, then toss it to a
        // helper process called `elevate-shim.exe` that happens to live next to
        // us. elevate-shim.exe will be the one to call ShellExecute with the
        // args that we want (to elevate the given profile).
        //
        // We can't be the one to call ShellExecute ourselves. ShellExecute
        // requires that the calling process stays alive until the child is
        // spawned. However, in the case of something like `wt -p
        // AlwaysElevateMe`, then the original WT will try to ShellExecute a new
        // wt.exe (elevated) and immediately exit, preventing ShellExecute from
        // successfully spawning the elevated WT.

        std::filesystem::path exePath = wil::GetModuleFileNameW<std::wstring>(nullptr);
        exePath.replace_filename(L"elevate-shim.exe");

        // Build the commandline to pass to wt for this set of NewTerminalArgs
        auto cmdline{
            fmt::format(FMT_COMPILE(L"new-tab {}"), newTerminalArgs.ToCommandline())
        };

        wil::unique_process_information pi;
        STARTUPINFOW si{};
        si.cb = sizeof(si);

        LOG_IF_WIN32_BOOL_FALSE(CreateProcessW(exePath.c_str(),
                                               cmdline.data(),
                                               nullptr,
                                               nullptr,
                                               FALSE,
                                               0,
                                               nullptr,
                                               nullptr,
                                               &si,
                                               &pi));

        // TODO: GH#8592 - It may be useful to pop a Toast here in the original
        // Terminal window informing the user that the tab was opened in a new
        // window.
    }

    // Method Description:
    // - If the requested settings want us to elevate this new terminal
    //   instance, and we're not currently elevated, then open the new terminal
    //   as an elevated instance (using _OpenElevatedWT). Does nothing if we're
    //   already elevated, or if the control settings don't want to be elevated.
    // Arguments:
    // - newTerminalArgs: The NewTerminalArgs for this terminal instance
    // - controlSettings: The constructed TerminalSettingsCreateResult for this Terminal instance
    // - profile: The Profile we're using to launch this Terminal instance
    // Return Value:
    // - true iff we tossed this request to an elevated window. Callers can use
    //   this result to early-return if needed.
    bool TerminalPage::_maybeElevate(const NewTerminalArgs& newTerminalArgs,
                                     const Settings::TerminalSettingsCreateResult& controlSettings,
                                     const Profile& profile)
    {
        // When duplicating a tab there aren't any newTerminalArgs.
        if (!newTerminalArgs)
        {
            return false;
        }

        const auto defaultSettings = controlSettings.DefaultSettings();

        // If we don't even want to elevate we can return early.
        // If we're already elevated we can also return, because it doesn't get any more elevated than that.
        if (!defaultSettings->Elevate() || IsRunningElevated())
        {
            return false;
        }

        // Manually set the Profile of the NewTerminalArgs to the guid we've
        // resolved to. If there was a profile in the NewTerminalArgs, this
        // will be that profile's GUID. If there wasn't, then we'll use
        // whatever the default profile's GUID is.
        newTerminalArgs.Profile(::Microsoft::Console::Utils::GuidToString(profile.Guid()));
        newTerminalArgs.StartingDirectory(_evaluatePathForCwd(defaultSettings->StartingDirectory()));
        _OpenElevatedWT(newTerminalArgs);
        return true;
    }

    // Method Description:
    // - Handles the change of connection state.
    // If the connection state is failure show information bar suggesting to configure termination behavior
    // (unless user asked not to show this message again)
    // Arguments:
    // - sender: the ICoreState instance containing the connection state
    // Return Value:
    // - <none>
    safe_void_coroutine TerminalPage::_ConnectionStateChangedHandler(const IInspectable& sender, const IInspectable& /*args*/)
    {
        if (const auto coreState{ sender.try_as<winrt::Microsoft::Terminal::Control::ICoreState>() })
        {
            const auto newConnectionState = coreState.ConnectionState();
            const auto weak = get_weak();
            co_await wil::resume_foreground(Dispatcher());
            const auto strong = weak.get();
            if (!strong)
            {
                co_return;
            }

            _adjustProcessPriorityThrottled->Run();

            if (newConnectionState == ConnectionState::Failed && !_IsMessageDismissed(InfoBarMessage::CloseOnExitInfo))
            {
                if (const auto infoBar = FindName(L"CloseOnExitInfoBar").try_as<MUX::Controls::InfoBar>())
                {
                    infoBar.IsOpen(true);
                }
            }
        }
    }

    // Method Description:
    // - Persists the user's choice not to show information bar guiding to configure termination behavior.
    // Then hides this information buffer.
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    void TerminalPage::_CloseOnExitInfoDismissHandler(const IInspectable& /*sender*/, const IInspectable& /*args*/) const
    {
        _DismissMessage(InfoBarMessage::CloseOnExitInfo);
        if (const auto infoBar = FindName(L"CloseOnExitInfoBar").try_as<MUX::Controls::InfoBar>())
        {
            infoBar.IsOpen(false);
        }
    }

    // Method Description:
    // - Persists the user's choice not to show information bar warning about "Touch keyboard and Handwriting Panel Service" disabled
    // Then hides this information buffer.
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    void TerminalPage::_KeyboardServiceWarningInfoDismissHandler(const IInspectable& /*sender*/, const IInspectable& /*args*/) const
    {
        _DismissMessage(InfoBarMessage::KeyboardServiceWarning);
        if (const auto infoBar = FindName(L"KeyboardServiceWarningInfoBar").try_as<MUX::Controls::InfoBar>())
        {
            infoBar.IsOpen(false);
        }
    }

    // Method Description:
    // - Checks whether information bar message was dismissed earlier (in the application state)
    // Arguments:
    // - message: message to look for in the state
    // Return Value:
    // - true, if the message was dismissed
    bool TerminalPage::_IsMessageDismissed(const InfoBarMessage& message)
    {
        if (const auto dismissedMessages{ ApplicationState::SharedInstance().DismissedMessages() })
        {
            for (const auto& dismissedMessage : dismissedMessages)
            {
                if (dismissedMessage == message)
                {
                    return true;
                }
            }
        }
        return false;
    }

    // Method Description:
    // - Persists the user's choice to dismiss information bar message (in application state)
    // Arguments:
    // - message: message to dismiss
    // Return Value:
    // - <none>
    void TerminalPage::_DismissMessage(const InfoBarMessage& message)
    {
        const auto applicationState = ApplicationState::SharedInstance();
        std::vector<InfoBarMessage> messages;

        if (const auto values = applicationState.DismissedMessages())
        {
            messages.resize(values.Size());
            values.GetMany(0, messages);
        }

        if (std::none_of(messages.begin(), messages.end(), [&](const auto& m) { return m == message; }))
        {
            messages.emplace_back(message);
        }

        applicationState.DismissedMessages(std::move(messages));
    }

    void TerminalPage::_updateThemeColors()
    {
        if (_settings == nullptr)
        {
            return;
        }

        // Agentmaster: coalesced during _RefreshUIForSettingsReload — the reload's pane walk raises
        // one BackgroundBrush PropertyChanged per pane and each used to land here (the 2026-08-14
        // RDP freeze: panes × tabs × the _RefreshVisualState triple theme flip). The reload runs
        // one trailing pass itself, so the re-entries are pure repetition.
        if (_themeColorUpdatesSuppressed)
        {
            return;
        }

        const auto theme = _settings.GlobalSettings().CurrentTheme();
        auto requestedTheme{ theme.RequestedTheme() };

        {
            _updatePaneResources(requestedTheme);

            // Agentmaster (fail-open): per-tab guard below — this runs under dispatcher-dispatched
            // event handlers with no catch above; one tab's throwing pane walk must not abort the
            // rest nor std::terminate the process.
            for (const auto& tab : _tabs)
            {
                try
                {
                    if (auto tabImpl{ _GetTabImpl(tab) })
                    {
                        // The root pane will propagate the theme change to all its children.
                        if (const auto& rootPane{ tabImpl->GetRootPane() })
                        {
                            rootPane->UpdateResources(_paneResources);
                        }
                    }
                }
                catch (...)
                {
                    ::Agentmaster::AgentLogCaughtException(L"_updateThemeColors pane resources per-tab");
                }
            }
        }

        const auto res = Application::Current().Resources();

        // Use our helper to lookup the theme-aware version of the resource.
        const auto tabViewBackgroundKey = winrt::box_value(L"TabViewBackground");
        const auto backgroundSolidBrush = ThemeLookup(res, requestedTheme, tabViewBackgroundKey).as<Media::SolidColorBrush>();

        til::color bgColor = backgroundSolidBrush.Color();

        Media::Brush terminalBrush{ nullptr };
        if (const auto tab{ _GetFocusedTabImpl() })
        {
            if (const auto& pane{ tab->GetActivePane() })
            {
                if (const auto& lastContent{ pane->GetLastFocusedContent() })
                {
                    terminalBrush = lastContent.BackgroundBrush();
                }
            }
        }
        else if (_managerPageVisible && _managerPage)
        {
            // Agentmaster: the Agent Manager page is what the tab row sits over while it is on screen (no
            // tab is focused), so its fill stands in for "the focused content's background" — exactly what
            // the old Manager tab's pane supplied here — keeping a terminalBackground-derived tab row /
            // window frame theme the same color it was.
            terminalBrush = _managerPage->BackgroundBrush();
        }

        // GH#19604: Get the theme's tabRow color to use as the acrylic tint.
        const auto tabRowBg{ theme.TabRow() ? (_activated ? theme.TabRow().Background() :
                                                            theme.TabRow().UnfocusedBackground()) :
                                              ThemeColor{ nullptr } };

        if (_settings.GlobalSettings().UseAcrylicInTabRow() && (_activated || _settings.GlobalSettings().EnableUnfocusedAcrylic()))
        {
            if (tabRowBg)
            {
                bgColor = ThemeColor::ColorFromBrush(tabRowBg.Evaluate(res, terminalBrush, true));
            }

            const auto acrylicBrush = Media::AcrylicBrush();
            acrylicBrush.BackgroundSource(Media::AcrylicBackgroundSource::HostBackdrop);
            acrylicBrush.FallbackColor(bgColor);
            acrylicBrush.TintColor(bgColor);
            acrylicBrush.TintOpacity(0.5);

            TitlebarBrush(acrylicBrush);
        }
        else if (tabRowBg)
        {
            const auto themeBrush{ tabRowBg.Evaluate(res, terminalBrush, true) };
            bgColor = ThemeColor::ColorFromBrush(themeBrush);
            // If the tab content returned nullptr for the terminalBrush, we
            // _don't_ want to use it as the tab row background. We want to just
            // use the default tab row background.
            TitlebarBrush(themeBrush ? themeBrush : backgroundSolidBrush);
        }
        else
        {
            // Nothing was set in the theme - fall back to our original `TabViewBackground` color.
            TitlebarBrush(backgroundSolidBrush);
        }

        if (!_settings.GlobalSettings().ShowTabsInTitlebar())
        {
            _tabRow.Background(TitlebarBrush());
        }

        // Second: Update the colors of our individual TabViewItems. This
        // applies tab.background to the tabs via Tab::ThemeColor.
        //
        // Do this second, so that we already know the bgColor of the titlebar.
        //
        // Agentmaster: STAGGERED. On a REAL theme change every tab pays the full apply (the
        // dictionary rewrite + _RefreshVisualState's triple theme flip — ~0.5s/tab measured at a
        // 42-tab strip during the 2026-08-14 RDP freeze), so a big fleet's pass is seconds-long.
        // Applying the first chunk inline and the rest in Low-priority dispatcher hops keeps the
        // pump alive (input + paint interleave) instead of one long synchronous grind; a small
        // window (<= one chunk) is byte-identical to the old inline loop. A newer pass supersedes
        // an in-flight trickle via the generation counter, and Tab::ThemeColor's own equality gate
        // makes any overlap re-application free.
        {
            auto batch = std::make_shared<ThemeColorApplyBatch>();
            batch->tabBackground = theme.Tab() ? theme.Tab().Background() : nullptr;
            batch->tabUnfocusedBackground = theme.Tab() ? theme.Tab().UnfocusedBackground() : nullptr;
            batch->tabRowColor = bgColor;
            batch->tabs.reserve(_tabs.Size());
            for (const auto& tab : _tabs)
            {
                batch->tabs.push_back(tab);
            }
            const auto generation = ++_themeApplyGeneration;
            _ApplyTabThemeColorsChunk(batch, generation);
        }
        // Update the new tab button to have better contrast with the new color.
        // In theory, it would be convenient to also change these for the
        // inactive tabs as well, but we're leaving that as a follow up.
        _SetNewTabButtonColor(bgColor, bgColor);

        // Third: the window frame. This is basically the same logic as the tab row background.
        // We'll set our `FrameBrush` property, for the window to later use.
        const auto windowTheme{ theme.Window() };
        if (auto windowFrame{ windowTheme ? (_activated ? windowTheme.Frame() :
                                                          windowTheme.UnfocusedFrame()) :
                                            ThemeColor{ nullptr } })
        {
            const auto themeBrush{ windowFrame.Evaluate(res, terminalBrush, true) };
            FrameBrush(themeBrush);
        }
        else
        {
            // Nothing was set in the theme - fall back to null. The window will
            // use that as an indication to use the default window frame.
            FrameBrush(nullptr);
        }
    }

    // Agentmaster: the staggered per-tab ThemeColor apply (see the batch construction in
    // _updateThemeColors). Applies up to one chunk synchronously, then reschedules itself at Low
    // dispatcher priority so a big strip's theme pass never blocks the pump in one piece. A newer
    // _updateThemeColors bumps _themeApplyGeneration, which cancels an in-flight trickle (the new
    // pass covers every tab from index 0, so nothing is left half-applied). Per-tab fail-open: one
    // throwing apply is logged and skipped, never aborting the rest or escaping to the dispatcher.
    void TerminalPage::_ApplyTabThemeColorsChunk(const std::shared_ptr<ThemeColorApplyBatch>& batch, uint64_t generation)
    {
        if (!batch || generation != _themeApplyGeneration)
        {
            return; // superseded by a newer theme pass
        }
        constexpr size_t kChunk = 8;
        const size_t end = std::min(batch->next + kChunk, batch->tabs.size());
        for (; batch->next < end; ++batch->next)
        {
            try
            {
                winrt::com_ptr<Tab> tabImpl;
                tabImpl.copy_from(winrt::get_self<Tab>(batch->tabs[batch->next]));
                tabImpl->ThemeColor(batch->tabBackground, batch->tabUnfocusedBackground, batch->tabRowColor);
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"_ApplyTabThemeColorsChunk per-tab");
            }
        }
        if (batch->next < batch->tabs.size())
        {
            Dispatcher().RunAsync(CoreDispatcherPriority::Low, [weakThis = get_weak(), batch, generation]() {
                if (auto page{ weakThis.get() })
                {
                    page->_ApplyTabThemeColorsChunk(batch, generation);
                }
            });
        }
    }

    // Function Description:
    // - Attempts to load some XAML resources that Panes will need. This includes:
    //   * The Color they'll use for active Panes's borders - SystemAccentColor
    //   * The Brush they'll use for inactive Panes - TabViewBackground (to match the
    //     color of the titlebar)
    // Arguments:
    // - requestedTheme: this should be the currently active Theme for the app
    // Return Value:
    // - <none>
    void TerminalPage::_updatePaneResources(const winrt::Windows::UI::Xaml::ElementTheme& requestedTheme)
    {
        // Agentmaster (UI_THREAD.md §20d): keep the brush object the panes already hold whenever the new one would paint the
        // same. _updateThemeColors calls this on every tab switch, window (de)activation and terminal background change, and
        // then hands _paneResources to EVERY pane of EVERY tab (Pane::UpdateResources). A new SolidColorBrush each time gave
        // ~960 tabs' pane borders a new object per tab switch (the old one's destruction a search of XAML's process-wide
        // event table) although nothing had changed; with the same objects, Pane::UpdateResources finds the brushes it
        // already holds and skips its refresh. "The same" = equal color and opacity: a brush from the resources can come
        // back as a new object for the same values, and an equal brush paints identically. A null candidate (a resource
        // that is not a SolidColorBrush) is taken as it is, exactly as before.
        //   keepIfSame(current, candidate) - returns current when both exist and paint alike, else candidate. Never throws
        //   beyond what a brush's property reads throw (none for a live SolidColorBrush).
        //   keepOrMake(current, color)     - the same for a brush made from a plain color: current when it already paints
        //   that color at full opacity, else a new SolidColorBrush (made only then).
        const auto keepIfSame = [](const SolidColorBrush& current, const SolidColorBrush& candidate) -> SolidColorBrush {
            if (current && candidate && current.Color() == candidate.Color() && current.Opacity() == candidate.Opacity())
            {
                return current;
            }
            return candidate;
        };
        const auto keepOrMake = [](const SolidColorBrush& current, const Color& color) -> SolidColorBrush {
            if (current && current.Color() == color && current.Opacity() == 1.0)
            {
                return current;
            }
            return SolidColorBrush(color);
        };

        const auto res = Application::Current().Resources();
        const auto accentColorKey = winrt::box_value(L"SystemAccentColor");
        if (res.HasKey(accentColorKey))
        {
            const auto colorFromResources = ThemeLookup(res, requestedTheme, accentColorKey);
            // If SystemAccentColor is _not_ a Color for some reason, use
            // Transparent as the color, so we don't do this process again on
            // the next pane (by leaving s_focusedBorderBrush nullptr)
            auto actualColor = winrt::unbox_value_or<Color>(colorFromResources, Colors::Black());
            _paneResources.focusedBorderBrush = keepOrMake(_paneResources.focusedBorderBrush, actualColor);
        }
        else
        {
            // DON'T use Transparent here - if it's "Transparent", then it won't
            // be able to hittest for clicks, and then clicking on the border
            // will eat focus.
            _paneResources.focusedBorderBrush = keepOrMake(_paneResources.focusedBorderBrush, Colors::Black());
        }

        const auto unfocusedBorderBrushKey = winrt::box_value(L"UnfocusedBorderBrush");
        if (res.HasKey(unfocusedBorderBrushKey))
        {
            // MAKE SURE TO USE ThemeLookup, so that we get the correct resource for
            // the requestedTheme, not just the value from the resources (which
            // might not respect the settings' requested theme)
            auto obj = ThemeLookup(res, requestedTheme, unfocusedBorderBrushKey);
            _paneResources.unfocusedBorderBrush = keepIfSame(_paneResources.unfocusedBorderBrush, obj.try_as<winrt::Windows::UI::Xaml::Media::SolidColorBrush>());
        }
        else
        {
            // DON'T use Transparent here - if it's "Transparent", then it won't
            // be able to hittest for clicks, and then clicking on the border
            // will eat focus.
            _paneResources.unfocusedBorderBrush = keepOrMake(_paneResources.unfocusedBorderBrush, Colors::Black());
        }

        const auto broadcastColorKey = winrt::box_value(L"BroadcastPaneBorderColor");
        if (res.HasKey(broadcastColorKey))
        {
            // MAKE SURE TO USE ThemeLookup
            auto obj = ThemeLookup(res, requestedTheme, broadcastColorKey);
            _paneResources.broadcastBorderBrush = keepIfSame(_paneResources.broadcastBorderBrush, obj.try_as<winrt::Windows::UI::Xaml::Media::SolidColorBrush>());
        }
        else
        {
            // DON'T use Transparent here - if it's "Transparent", then it won't
            // be able to hittest for clicks, and then clicking on the border
            // will eat focus.
            _paneResources.broadcastBorderBrush = keepOrMake(_paneResources.broadcastBorderBrush, Colors::Black());
        }
    }

    void TerminalPage::_adjustProcessPriority() const
    {
        // Windowing is single-threaded, so this will not cause a race condition.
        static uint64_t s_lastUpdateHash{ 0 };
        static bool s_supported{ true };

        if (!s_supported || !_hostingHwnd.has_value())
        {
            return;
        }

        std::array<HANDLE, 32> processes;
        auto it = processes.begin();
        const auto end = processes.end();

        auto&& appendFromControl = [&](auto&& control) {
            if (it == end)
            {
                return;
            }
            if (control)
            {
                if (const auto conn{ control.Connection() })
                {
                    if (const auto pty{ conn.try_as<winrt::Microsoft::Terminal::TerminalConnection::ConptyConnection>() })
                    {
                        if (const uint64_t process{ pty.RootProcessHandle() }; process != 0)
                        {
                            *it++ = reinterpret_cast<HANDLE>(process);
                        }
                    }
                }
            }
        };

        auto&& appendFromTab = [&](auto&& tabImpl) {
            if (const auto pane{ tabImpl->GetRootPane() })
            {
                pane->WalkTree([&](auto&& child) {
                    if (const auto& control{ child->GetTerminalControl() })
                    {
                        appendFromControl(control);
                    }
                });
            }
        };

        if (!_activated)
        {
            // When a window is out of focus, we want to attach all of the processes
            // under it to the window so they all go into the background at the same time.
            for (auto&& tab : _tabs)
            {
                if (auto tabImpl{ _GetTabImpl(tab) })
                {
                    appendFromTab(tabImpl);
                }
            }
        }
        else
        {
            // When a window is in focus, propagate our foreground boost (if we have one)
            // to current all panes in the current tab.
            if (auto tabImpl{ _GetFocusedTabImpl() })
            {
                appendFromTab(tabImpl);
            }
        }

        const auto count{ gsl::narrow_cast<DWORD>(it - processes.begin()) };
        const auto hash = til::hash((void*)processes.data(), count * sizeof(HANDLE));

        if (hash == s_lastUpdateHash)
        {
            return;
        }

        s_lastUpdateHash = hash;
        const auto hr = TerminalTrySetWindowAssociatedProcesses(_hostingHwnd.value(), count, count ? processes.data() : nullptr);

        if (S_FALSE == hr)
        {
            // Don't bother trying again or logging. The wrapper tells us it's unsupported.
            s_supported = false;
            return;
        }

        TraceLoggingWrite(
            g_hTerminalAppProvider,
            "CalledNewQoSAPI",
            TraceLoggingValue(reinterpret_cast<uintptr_t>(_hostingHwnd.value()), "hwnd"),
            TraceLoggingValue(count),
            TraceLoggingHResult(hr));
#ifdef _DEBUG
        OutputDebugStringW(fmt::format(FMT_COMPILE(L"Submitted {} processes to TerminalTrySetWindowAssociatedProcesses; return=0x{:08x}\n"), count, hr).c_str());
#endif
    }

    void TerminalPage::WindowActivated(const bool activated)
    {
        // Stash if we're activated. Use that when we reload
        // the settings, change active panes, etc.
        _activated = activated;
        _updateThemeColors();

        // Agentmaster (UI_THREAD.md §18): an Agent Manager page on screen in this window skipped its rebuilds
        // while the window was in the background (minimized, or behind another window); coming forward runs
        // its one owed catch-up, queued behind this activation's own paint. No-op for a page not on screen
        // or with nothing owed.
        if (_managerPage)
        {
            _managerPage->NoteWindowActivated(activated);
        }

        // Agentmaster (UI_THREAD.md §20i item 6): the summary panels that follow the window — the side panel's summary and the
        // selected tab's badge panel — re-analyze a growing transcript at most every 30 s in a background window and every
        // max(5 s, 4 x the last analysis) in the active one; tell them which this window is now. noexcept, two change-gated calls.
        _SyncSummaryViews();

        _adjustProcessPriorityThrottled->Run();

        if (const auto& tab{ _GetFocusedTabImpl() })
        {
            if (tab->TabStatus().IsInputBroadcastActive())
            {
                tab->GetRootPane()->WalkTree([activated](const auto& p) {
                    if (const auto& control{ p->GetTerminalControl() })
                    {
                        control.CursorVisibility(activated ?
                                                     Microsoft::Terminal::Control::CursorDisplayState::Shown :
                                                     Microsoft::Terminal::Control::CursorDisplayState::Default);
                    }
                });
            }
        }

        // Agentmaster (taskbar unread badge; NOTIFICATIONS.md section 8): coming back to the window means you now see
        // its focused tab — clear that tab's "finished while you were away" flash (and its taskbar count).
        _OnAgentWindowActivated(activated);
    }

    safe_void_coroutine TerminalPage::_ControlCompletionsChangedHandler(const IInspectable sender,
                                                                        const CompletionsChangedEventArgs args)
    {
        // This won't even get hit if the velocity flag is disabled - we gate
        // registering for the event based off of
        // Feature_ShellCompletions::IsEnabled back in _RegisterTerminalEvents

        // User must explicitly opt-in on Preview builds
        if (!_settings.GlobalSettings().EnableShellCompletionMenu())
        {
            co_return;
        }

        // Parse the json string into a collection of actions
        try
        {
            auto commandsCollection = Command::ParsePowerShellMenuComplete(args.MenuJson(),
                                                                           args.ReplacementLength());

            auto weakThis{ get_weak() };
            Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weakThis, commandsCollection, sender]() {
                // On the UI thread...
                if (const auto& page{ weakThis.get() })
                {
                    // Open the Suggestions UI with the commands from the control
                    page->_OpenSuggestions(sender.try_as<TermControl>(), commandsCollection, SuggestionsMode::Menu, L"");
                }
            });
        }
        CATCH_LOG();
    }

    void TerminalPage::_OpenSuggestions(
        const TermControl& sender,
        IVector<Command> commandsCollection,
        winrt::TerminalApp::SuggestionsMode mode,
        winrt::hstring filterText)

    {
        // ON THE UI THREAD
        assert(Dispatcher().HasThreadAccess());

        if (commandsCollection == nullptr)
        {
            return;
        }
        if (commandsCollection.Size() == 0)
        {
            if (const auto p = SuggestionsElement())
            {
                p.Visibility(Visibility::Collapsed);
            }
            return;
        }

        const auto& control{ sender ? sender : _GetActiveControl() };
        if (!control)
        {
            return;
        }

        const auto& sxnUi{ LoadSuggestionsUI() };

        const auto characterSize{ control.CharacterDimensions() };
        // This is in control-relative space. We'll need to convert it to page-relative space.
        const auto cursorPos{ control.CursorPositionInDips() };
        const auto controlTransform = control.TransformToVisual(this->Root());
        const auto realCursorPos{ controlTransform.TransformPoint({ cursorPos.X, cursorPos.Y }) }; // == controlTransform + cursorPos
        const Windows::Foundation::Size windowDimensions{ gsl::narrow_cast<float>(ActualWidth()), gsl::narrow_cast<float>(ActualHeight()) };

        sxnUi.Open(mode,
                   commandsCollection,
                   filterText,
                   realCursorPos,
                   windowDimensions,
                   characterSize.Height);
    }

    void TerminalPage::_PopulateContextMenu(const TermControl& control,
                                            const MUX::Controls::CommandBarFlyout& menu,
                                            const bool withSelection)
    {
        // withSelection can be used to add actions that only appear if there's
        // selected text, like "search the web"

        if (!control || !menu)
        {
            return;
        }

        // Helper lambda for dispatching an ActionAndArgs onto the
        // ShortcutActionDispatch. Used below to wire up each menu entry to the
        // respective action.

        auto weak = get_weak();
        auto makeCallback = [weak](const ActionAndArgs& actionAndArgs) {
            return [weak, actionAndArgs](auto&&, auto&&) {
                if (auto page{ weak.get() })
                {
                    page->_actionDispatch->DoAction(actionAndArgs);
                }
            };
        };

        auto makeItem = [&makeCallback](const winrt::hstring& label,
                                        const winrt::hstring& icon,
                                        const auto& action,
                                        auto& targetMenu) {
            AppBarButton button{};

            if (!icon.empty())
            {
                auto iconElement = UI::IconPathConverter::IconWUX(icon);
                Automation::AutomationProperties::SetAccessibilityView(iconElement, Automation::Peers::AccessibilityView::Raw);
                button.Icon(iconElement);
            }

            button.Label(label);
            button.Click(makeCallback(action));
            targetMenu.SecondaryCommands().Append(button);
        };

        auto makeMenuItem = [](const winrt::hstring& label,
                               const winrt::hstring& icon,
                               const auto& subMenu,
                               auto& targetMenu) {
            AppBarButton button{};

            if (!icon.empty())
            {
                auto iconElement = UI::IconPathConverter::IconWUX(icon);
                Automation::AutomationProperties::SetAccessibilityView(iconElement, Automation::Peers::AccessibilityView::Raw);
                button.Icon(iconElement);
            }

            button.Label(label);
            button.Flyout(subMenu);
            targetMenu.SecondaryCommands().Append(button);
        };

        auto makeContextItem = [&makeCallback](const winrt::hstring& label,
                                               const winrt::hstring& icon,
                                               const winrt::hstring& tooltip,
                                               const auto& action,
                                               const auto& subMenu,
                                               auto& targetMenu) {
            AppBarButton button{};

            if (!icon.empty())
            {
                auto iconElement = UI::IconPathConverter::IconWUX(icon);
                Automation::AutomationProperties::SetAccessibilityView(iconElement, Automation::Peers::AccessibilityView::Raw);
                button.Icon(iconElement);
            }

            button.Label(label);
            button.Click(makeCallback(action));
            WUX::Controls::ToolTipService::SetToolTip(button, box_value(tooltip));
            button.ContextFlyout(subMenu);
            targetMenu.SecondaryCommands().Append(button);
        };

        const auto focusedProfile = _GetFocusedTabImpl()->GetFocusedProfile();
        auto separatorItem = AppBarSeparator{};
        auto activeProfiles = _settings.ActiveProfiles();
        auto activeProfileCount = gsl::narrow_cast<int>(activeProfiles.Size());
        MUX::Controls::CommandBarFlyout splitPaneMenu{};

        // Wire up each item to the action that should be performed. By actually
        // connecting these to actions, we ensure the implementation is
        // consistent. This also leaves room for customizing this menu with
        // actions in the future.

        makeItem(RS_(L"DuplicateTabText"), L"\xF5ED", ActionAndArgs{ ShortcutAction::DuplicateTab, nullptr }, menu);

        const auto focusedProfileName = focusedProfile.Name();
        const auto focusedProfileIcon = focusedProfile.Icon().Resolved();
        const auto splitPaneDuplicateText = RS_(L"SplitPaneDuplicateText") + L" " + focusedProfileName; // SplitPaneDuplicateText

        const auto splitPaneRightText = RS_(L"SplitPaneRightText");
        const auto splitPaneDownText = RS_(L"SplitPaneDownText");
        const auto splitPaneUpText = RS_(L"SplitPaneUpText");
        const auto splitPaneLeftText = RS_(L"SplitPaneLeftText");
        const auto splitPaneToolTipText = RS_(L"SplitPaneToolTipText");

        MUX::Controls::CommandBarFlyout splitPaneContextMenu{};
        makeItem(splitPaneRightText, focusedProfileIcon, ActionAndArgs{ ShortcutAction::SplitPane, SplitPaneArgs{ SplitType::Duplicate, SplitDirection::Right, .5, nullptr } }, splitPaneContextMenu);
        makeItem(splitPaneDownText, focusedProfileIcon, ActionAndArgs{ ShortcutAction::SplitPane, SplitPaneArgs{ SplitType::Duplicate, SplitDirection::Down, .5, nullptr } }, splitPaneContextMenu);
        makeItem(splitPaneUpText, focusedProfileIcon, ActionAndArgs{ ShortcutAction::SplitPane, SplitPaneArgs{ SplitType::Duplicate, SplitDirection::Up, .5, nullptr } }, splitPaneContextMenu);
        makeItem(splitPaneLeftText, focusedProfileIcon, ActionAndArgs{ ShortcutAction::SplitPane, SplitPaneArgs{ SplitType::Duplicate, SplitDirection::Left, .5, nullptr } }, splitPaneContextMenu);

        makeContextItem(splitPaneDuplicateText, focusedProfileIcon, splitPaneToolTipText, ActionAndArgs{ ShortcutAction::SplitPane, SplitPaneArgs{ SplitType::Duplicate, SplitDirection::Automatic, .5, nullptr } }, splitPaneContextMenu, splitPaneMenu);

        // add menu separator
        const auto separatorAutoItem = AppBarSeparator{};

        splitPaneMenu.SecondaryCommands().Append(separatorAutoItem);

        for (auto profileIndex = 0; profileIndex < activeProfileCount; profileIndex++)
        {
            const auto profile = activeProfiles.GetAt(profileIndex);
            const auto profileName = profile.Name();
            const auto profileIcon = profile.Icon().Resolved();

            NewTerminalArgs args{};
            args.Profile(profileName);

            MUX::Controls::CommandBarFlyout splitPaneContextMenu{};
            makeItem(splitPaneRightText, profileIcon, ActionAndArgs{ ShortcutAction::SplitPane, SplitPaneArgs{ SplitType::Manual, SplitDirection::Right, .5, args } }, splitPaneContextMenu);
            makeItem(splitPaneDownText, profileIcon, ActionAndArgs{ ShortcutAction::SplitPane, SplitPaneArgs{ SplitType::Manual, SplitDirection::Down, .5, args } }, splitPaneContextMenu);
            makeItem(splitPaneUpText, profileIcon, ActionAndArgs{ ShortcutAction::SplitPane, SplitPaneArgs{ SplitType::Manual, SplitDirection::Up, .5, args } }, splitPaneContextMenu);
            makeItem(splitPaneLeftText, profileIcon, ActionAndArgs{ ShortcutAction::SplitPane, SplitPaneArgs{ SplitType::Manual, SplitDirection::Left, .5, args } }, splitPaneContextMenu);

            makeContextItem(profileName, profileIcon, splitPaneToolTipText, ActionAndArgs{ ShortcutAction::SplitPane, SplitPaneArgs{ SplitType::Manual, SplitDirection::Automatic, .5, args } }, splitPaneContextMenu, splitPaneMenu);
        }

        makeMenuItem(RS_(L"SplitPaneText"), L"\xF246", splitPaneMenu, menu);

        // Only wire up "Close Pane" if there's multiple panes.
        if (_GetFocusedTabImpl()->GetLeafPaneCount() > 1)
        {
            MUX::Controls::CommandBarFlyout swapPaneMenu{};
            const auto rootPane = _GetFocusedTabImpl()->GetRootPane();
            const auto mruPanes = _GetFocusedTabImpl()->GetMruPanes();
            auto activePane = _GetFocusedTabImpl()->GetActivePane();
            rootPane->WalkTree([&](auto p) {
                if (const auto& c{ p->GetTerminalControl() })
                {
                    if (c == control)
                    {
                        activePane = p;
                    }
                }
            });

            if (auto neighbor = rootPane->NavigateDirection(activePane, FocusDirection::Down, mruPanes))
            {
                makeItem(RS_(L"SwapPaneDownText"), neighbor->GetProfile().Icon().Resolved(), ActionAndArgs{ ShortcutAction::SwapPane, SwapPaneArgs{ FocusDirection::Down } }, swapPaneMenu);
            }

            if (auto neighbor = rootPane->NavigateDirection(activePane, FocusDirection::Right, mruPanes))
            {
                makeItem(RS_(L"SwapPaneRightText"), neighbor->GetProfile().Icon().Resolved(), ActionAndArgs{ ShortcutAction::SwapPane, SwapPaneArgs{ FocusDirection::Right } }, swapPaneMenu);
            }

            if (auto neighbor = rootPane->NavigateDirection(activePane, FocusDirection::Up, mruPanes))
            {
                makeItem(RS_(L"SwapPaneUpText"), neighbor->GetProfile().Icon().Resolved(), ActionAndArgs{ ShortcutAction::SwapPane, SwapPaneArgs{ FocusDirection::Up } }, swapPaneMenu);
            }

            if (auto neighbor = rootPane->NavigateDirection(activePane, FocusDirection::Left, mruPanes))
            {
                makeItem(RS_(L"SwapPaneLeftText"), neighbor->GetProfile().Icon().Resolved(), ActionAndArgs{ ShortcutAction::SwapPane, SwapPaneArgs{ FocusDirection::Left } }, swapPaneMenu);
            }

            makeMenuItem(RS_(L"SwapPaneText"), L"\xF1CB", swapPaneMenu, menu);

            makeItem(RS_(L"TogglePaneZoomText"), L"\xE8A3", ActionAndArgs{ ShortcutAction::TogglePaneZoom, nullptr }, menu);
            makeItem(RS_(L"CloseOtherPanesText"), L"\xE89F", ActionAndArgs{ ShortcutAction::CloseOtherPanes, nullptr }, menu);
            makeItem(RS_(L"PaneClose"), L"\xE89F", ActionAndArgs{ ShortcutAction::ClosePane, nullptr }, menu);
        }

        if (control.ConnectionState() >= ConnectionState::Closed)
        {
            makeItem(RS_(L"RestartConnectionText"), L"\xE72C", ActionAndArgs{ ShortcutAction::RestartConnection, nullptr }, menu);
        }

        if (withSelection)
        {
            makeItem(RS_(L"SearchWebText"), L"\xF6FA", ActionAndArgs{ ShortcutAction::SearchForText, nullptr }, menu);
        }

        makeItem(RS_(L"TabClose"), L"\xE711", ActionAndArgs{ ShortcutAction::CloseTab, CloseTabArgs{ _GetFocusedTabIndex().value() } }, menu);
    }

    void TerminalPage::_PopulateQuickFixMenu(const TermControl& control,
                                             const Controls::MenuFlyout& menu)
    {
        if (!control || !menu)
        {
            return;
        }

        // Helper lambda for dispatching a SendInput ActionAndArgs onto the
        // ShortcutActionDispatch. Used below to wire up each menu entry to the
        // respective action. Then clear the quick fix menu.
        auto weak = get_weak();
        auto makeCallback = [weak](const hstring& suggestion) {
            return [weak, suggestion](auto&&, auto&&) {
                if (auto page{ weak.get() })
                {
                    const auto actionAndArgs = ActionAndArgs{ ShortcutAction::SendInput, SendInputArgs{ hstring{ L"\u0003" } + suggestion } };
                    page->_actionDispatch->DoAction(actionAndArgs);
                    if (auto ctrl = page->_GetActiveControl())
                    {
                        ctrl.ClearQuickFix();
                    }

                    TraceLoggingWrite(
                        g_hTerminalAppProvider,
                        "QuickFixSuggestionUsed",
                        TraceLoggingDescription("Event emitted when a winget suggestion from is used"),
                        TraceLoggingValue("QuickFixMenu", "Source"),
                        TraceLoggingKeyword(MICROSOFT_KEYWORD_MEASURES),
                        TelemetryPrivacyDataTag(PDT_ProductAndServiceUsage));
                }
            };
        };

        // Wire up each item to the action that should be performed. By actually
        // connecting these to actions, we ensure the implementation is
        // consistent. This also leaves room for customizing this menu with
        // actions in the future.

        menu.Items().Clear();
        const auto quickFixes = control.CommandHistory().QuickFixes();
        for (const auto& qf : quickFixes)
        {
            MenuFlyoutItem item{};

            auto iconElement = UI::IconPathConverter::IconWUX(L"\ue74c");
            Automation::AutomationProperties::SetAccessibilityView(iconElement, Automation::Peers::AccessibilityView::Raw);
            item.Icon(iconElement);

            item.Text(qf);
            item.Click(makeCallback(qf));
            ToolTipService::SetToolTip(item, box_value(qf));
            menu.Items().Append(item);
        }
    }

    // Handler for our WindowProperties's PropertyChanged event. We'll use this
    // to pop the "Identify Window" toast when the user renames our window.
    void TerminalPage::_windowPropertyChanged(const IInspectable& /*sender*/, const WUX::Data::PropertyChangedEventArgs& args)
    {
        if (args.PropertyName() != L"WindowName")
        {
            return;
        }

        // Agentmaster (THE WINDOW NAME): every rename lands here, whatever made it — the window menu's and the command
        // palette's renamer, a `renameWindow` action, the Agent Manager header, the record's name at startup — so the
        // caption, the saved record and the header follow from this one place. Before the toast below: a toast that
        // throws must not leave the caption on the old name.
        _OnWindowNameChanged();

        // DON'T display the confirmation if this is the name we were
        // given on startup!
        if (_startupState == StartupState::Initialized)
        {
            IdentifyWindow();
        }
    }

    void TerminalPage::_onTabDragStarting(const winrt::Microsoft::UI::Xaml::Controls::TabView&,
                                          const winrt::Microsoft::UI::Xaml::Controls::TabViewTabDragStartingEventArgs& e)
    {
        // Get the tab impl from this event.
        const auto eventTab = e.Tab();
        const auto tabBase = _GetTabByTabViewItem(eventTab);
        winrt::com_ptr<Tab> tabImpl;
        tabImpl.copy_from(winrt::get_self<Tab>(tabBase));
        if (tabImpl)
        {
            // Agentmaster: [nav] drag forensics — the gesture BEGIN (pairs with tab-drag-end /
            // tab-send-to-window; a begin with no matching end == the app died mid-drag, the
            // v0.6.7 MUX AV class).
            ::Agentmaster::LogNav(L"tab-drag-begin " + _DescribeTabForLog(tabBase));

            // First: stash the tab we started dragging.
            // We're going to be asked for this.
            _stashed.draggedTab = tabImpl;

            // Stash the offset from where we started the drag to the
            // tab's origin. We'll use that offset in the future to help
            // position the dropped window.
            const auto inverseScale = 1.0f / static_cast<float>(eventTab.XamlRoot().RasterizationScale());
            POINT cursorPos;
            GetCursorPos(&cursorPos);
            ScreenToClient(*_hostingHwnd, &cursorPos);
            _stashed.dragOffset.X = cursorPos.x * inverseScale;
            _stashed.dragOffset.Y = cursorPos.y * inverseScale;

            // Into the DataPackage, let's stash our own window ID.
            const auto id{ _WindowProperties.WindowId() };

            // Get our PID
            const auto pid{ GetCurrentProcessId() };

            e.Data().Properties().Insert(L"windowId", winrt::box_value(id));
            e.Data().Properties().Insert(L"pid", winrt::box_value<uint32_t>(pid));
            e.Data().RequestedOperation(DataPackageOperation::Move);

            // The next thing that will happen:
            //  * Another TerminalPage will get a TabStripDragOver, then get a
            //    TabStripDrop
            //    * This will be handled by the _other_ page asking the monarch
            //      to ask us to send our content to them.
            //  * We'll get a TabDroppedOutside to indicate that this tab was
            //    dropped _not_ on a TabView.
            //    * This will be handled by _onTabDroppedOutside, which will
            //      raise a MoveContent (to a new window) event.
        }
    }

    void TerminalPage::_onTabStripDragOver(const winrt::Windows::Foundation::IInspectable& /*sender*/,
                                           const winrt::Windows::UI::Xaml::DragEventArgs& e)
    {
        // We must mark that we can accept the drag/drop. The system will never
        // call TabStripDrop on us if we don't indicate that we're willing.
        const auto& props{ e.DataView().Properties() };
        if (props.HasKey(L"windowId") &&
            props.HasKey(L"pid") &&
            (winrt::unbox_value_or<uint32_t>(props.TryLookup(L"pid"), 0u) == GetCurrentProcessId()))
        {
            e.AcceptedOperation(DataPackageOperation::Move);
        }

        // You may think to yourself, this is a great place to increase the
        // width of the TabView artificially, to make room for the new tab item.
        // However, we'll never get a message that the tab left the tab view
        // (without being dropped). So there's no good way to resize back down.
    }

    // Method Description:
    // - Called on the TARGET of a tab drag/drop. We'll unpack the DataPackage
    //   to find who the tab came from. We'll then ask the Monarch to ask the
    //   sender to move that tab to us.
    void TerminalPage::_onTabStripDrop(winrt::Windows::Foundation::IInspectable /*sender*/,
                                       winrt::Windows::UI::Xaml::DragEventArgs e)
    {
        // Get the PID and make sure it is the same as ours.
        if (const auto& pidObj{ e.DataView().Properties().TryLookup(L"pid") })
        {
            const auto pid{ winrt::unbox_value_or<uint32_t>(pidObj, 0u) };
            if (pid != GetCurrentProcessId())
            {
                // The PID doesn't match ours. We can't handle this drop.
                return;
            }
        }
        else
        {
            // No PID? We can't handle this drop. Bail.
            return;
        }

        const auto& windowIdObj{ e.DataView().Properties().TryLookup(L"windowId") };
        if (windowIdObj == nullptr)
        {
            // No windowId? Bail.
            return;
        }
        const uint64_t src{ winrt::unbox_value<uint64_t>(windowIdObj) };

        // Figure out where in the tab strip we're dropping this tab. Add that
        // index to the request. This is largely taken from the WinUI sample
        // app.

        // First we need to get the position in the List to drop to
        auto index = -1;

        // Determine which items in the list our pointer is between.
        for (auto i = 0u; i < _tabView.TabItems().Size(); i++)
        {
            if (const auto& item{ _tabView.ContainerFromIndex(i).try_as<winrt::MUX::Controls::TabViewItem>() })
            {
                const auto posX{ e.GetPosition(item).X }; // The point of the drop, relative to the tab
                const auto itemWidth{ item.ActualWidth() }; // The right of the tab
                // If the drag point is on the left half of the tab, then insert here.
                if (posX < itemWidth / 2)
                {
                    index = i;
                    break;
                }
            }
        }

        // `this` is safe to use
        const auto request = winrt::make_self<RequestReceiveContentArgs>(src, _WindowProperties.WindowId(), index);

        // This will go up to the monarch, who will then dispatch the request
        // back down to the source TerminalPage, who will then perform a
        // RequestMoveContent to move their tab to us.
        RequestReceiveContent.raise(*this, *request);
    }

    // Method Description:
    // - This is called on the drag/drop SOURCE TerminalPage, when the monarch has
    //   requested that we send our tab to another window. We'll need to
    //   serialize the tab, and send it to the monarch, who will then send it to
    //   the destination window.
    // - Fortunately, sending the tab is basically just a MoveTab action, so we
    //   can largely reuse that.
    void TerminalPage::SendContentToOther(winrt::TerminalApp::RequestReceiveContentArgs args)
    {
        // validate that we're the source window of the tab in this request
        if (args.SourceWindow() != _WindowProperties.WindowId())
        {
            return;
        }
        if (!_stashed.draggedTab)
        {
            return;
        }

        _sendDraggedTabToWindow(winrt::to_hstring(args.TargetWindow()), args.TabIndex(), std::nullopt);
    }

    void TerminalPage::_onTabDroppedOutside(winrt::IInspectable /*sender*/,
                                            winrt::MUX::Controls::TabViewTabDroppedOutsideEventArgs /*e*/)
    {
        // Get the current pointer point from the CoreWindow
        const auto& pointerPoint{ CoreWindow::GetForCurrentThread().PointerPosition() };

        // This is called when a tab FROM OUR WINDOW was dropped outside the
        // tabview. We already know which tab was being dragged. We'll just
        // invoke a moveTab action with the target window being -1. That will
        // force the creation of a new window.

        if (!_stashed.draggedTab)
        {
            return;
        }

        // We need to convert the pointer point to a point that we can use
        // to position the new window. We'll use the drag offset from before
        // so that the tab in the new window is positioned so that it's
        // basically still directly under the cursor.

        // -1 is the magic number for "new window"
        // 0 as the tab index, because we don't care. It's making a new window. It'll be the only tab.
        const winrt::Windows::Foundation::Point adjusted = {
            pointerPoint.X - _stashed.dragOffset.X,
            pointerPoint.Y - _stashed.dragOffset.Y,
        };
        _sendDraggedTabToWindow(winrt::hstring{ L"-1" }, 0, adjusted);
    }

    void TerminalPage::_sendDraggedTabToWindow(const winrt::hstring& windowId,
                                               const uint32_t tabIndex,
                                               std::optional<winrt::Windows::Foundation::Point> dragPoint)
    {
        auto startupActions = _stashed.draggedTab->BuildStartupActions(BuildStartupKind::Content);
        // Agentmaster: [nav] — the dragged tab is leaving this window: win=-1 => torn out into a NEW
        // window (_onTabDroppedOutside), else dropped into that window's strip at idx. The managed-
        // session side of the same event additionally logs [move-out] (_DetachClaudeTabForMove).
        ::Agentmaster::LogNav(L"tab-send-to-window " + _DescribeTabForLog(*_stashed.draggedTab) + L" win=" + std::wstring{ windowId } + L" idx=" + std::to_wstring(tabIndex));
        _CloseTranscriptOverlay(L"tab moved to another window"); // Agentmaster (transcript overlay): a tab leaving the window is "moving a tab" (a no-op when the drag already closed it)
        _DetachClaudeTabForMove(_stashed.draggedTab); // Agentmaster: a Claude tab is being torn out / dragged to another window — evict our binding (keep the injector) so teardown can't archive it; the destination re-homes it
        _DetachTabFromWindow(_stashed.draggedTab);

        _MoveContent(std::move(startupActions), windowId, tabIndex, dragPoint);
        // _RemoveTab will make sure to null out the _stashed.draggedTab
        _RemoveTab(*_stashed.draggedTab);
    }

    /// <summary>
    /// Creates a sub flyout menu for profile items in the split button menu that when clicked will show a menu item for
    /// Run as Administrator
    /// </summary>
    /// <param name="profileIndex">The index for the profileMenuItem</param>
    /// <returns>MenuFlyout that will show when the context is request on a profileMenuItem</returns>
    WUX::Controls::MenuFlyout TerminalPage::_CreateRunAsAdminFlyout(int profileIndex)
    {
        // Create the MenuFlyout and set its placement
        WUX::Controls::MenuFlyout profileMenuItemFlyout{};
        profileMenuItemFlyout.Placement(WUX::Controls::Primitives::FlyoutPlacementMode::BottomEdgeAlignedRight);

        // Create the menu item and an icon to use in the menu
        WUX::Controls::MenuFlyoutItem runAsAdminItem{};
        WUX::Controls::FontIcon adminShieldIcon{};

        adminShieldIcon.Glyph(L"\xEA18");
        adminShieldIcon.FontFamily(Media::FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });

        runAsAdminItem.Icon(adminShieldIcon);
        runAsAdminItem.Text(RS_(L"RunAsAdminFlyout/Text"));

        // Click handler for the flyout item
        runAsAdminItem.Click([profileIndex, weakThis{ get_weak() }](auto&&, auto&&) {
            if (auto page{ weakThis.get() })
            {
                TraceLoggingWrite(
                    g_hTerminalAppProvider,
                    "NewTabMenuItemElevateSubmenuItemClicked",
                    TraceLoggingDescription("Event emitted when the elevate submenu item from the new tab menu is invoked"),
                    TraceLoggingValue(page->NumberOfTabs(), "TabCount", "The count of tabs currently opened in this window"),
                    TraceLoggingKeyword(MICROSOFT_KEYWORD_MEASURES),
                    TelemetryPrivacyDataTag(PDT_ProductAndServiceUsage));

                NewTerminalArgs args{ profileIndex };
                args.Elevate(true);
                page->_OpenNewTerminalViaDropdown(args);
            }
        });

        profileMenuItemFlyout.Items().Append(runAsAdminItem);

        return profileMenuItemFlyout;
    }
}
