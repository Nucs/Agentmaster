// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.
// Modifications (c) 2026 Eli Belash (Agentmaster), licensed under AGPL-3.0-or-later. See LICENSE.

#include "pch.h"
#include "ColorPickupFlyout.h"
#include "Tab.h"
#include "SettingsPaneContent.h"
#include "Tab.g.cpp"
#include "TabHeaderControl.h" // Agentmaster (bookmark tags): get_self — the badge-hover til::events aren't projected
#include "AgentCopyActions.h" // Agentmaster: kTranscriptCopyMenu — the shared Copy ▸ Transcript submenu (its levels, tooltips and codes)
#include "AgentModelMenu.h" // Agentmaster (launch-model picker): AgentFillModelPickItems — the shared "New Session Here ▸ <model>" submenu recipe
#include "AgentPanelFocus.h" // Agentmaster (TCM-K2): AgentFocusInOpenPopup — the context menu's Closed hand-back stands aside for a panel a menu item opened
#include "AgentMenuHeaderClick.h" // Agentmaster (2026-11-14): AgentWireSubmenuHeaderClick — a click on the "Deactivate" line itself parks this tab, one on the "Close" line closes it (2026-12-24)
#include "AgentAutomation.h" // Agentmaster (accessibility, E2E_TESTING.md §6.3): the tab item's AutomationId + ItemStatus (SetAgentAutomationSession)
#include "AgentCatchLog.h" // Agentmaster: AgentLogCaughtException — _UpdateAgentItemStatus never lets an exception out of a XAML event handler
#include "Utils.h"
#include "AppLogic.h"
#include "../../types/inc/ColorFix.hpp"

#include <chrono> // DispatcherTimer intervals + til::throttled_func delays

using namespace winrt;
using namespace winrt::Windows::UI::Xaml;
using namespace winrt::Windows::UI::Core;
using namespace winrt::Microsoft::Terminal::Control;
using namespace winrt::Microsoft::Terminal::TerminalConnection;
using namespace winrt::Microsoft::Terminal::Settings::Model;
using namespace winrt::Microsoft::UI::Xaml::Controls;
using namespace winrt::Windows::System;

namespace winrt
{
    namespace MUX = Microsoft::UI::Xaml;
    namespace WUX = Windows::UI::Xaml;
}

#define ASSERT_UI_THREAD() assert(TabViewItem().Dispatcher().HasThreadAccess())

namespace winrt::TerminalApp::implementation
{
    Tab::Tab(std::shared_ptr<Pane> rootPane)
    {
        _rootPane = rootPane;
        _activePane = nullptr;

        if (_closePaneMenuItem) // Agentmaster (item 4, stage 3): NULL before the menu's first open; EnsureContextMenu sets it then
        {
            _closePaneMenuItem.Visibility(WUX::Visibility::Collapsed);
        }

        auto firstId = _nextPaneId;

        _rootPane->WalkTree([&](const auto& pane) {
            // update the IDs on each pane
            if (pane->_IsLeaf())
            {
                pane->Id(_nextPaneId);
                _nextPaneId++;
            }
            // Try to find the pane marked active (if it exists)
            if (pane->_lastActive)
            {
                _activePane = pane;
            }
        });

        // In case none of the panes were already marked as the focus, just
        // focus the first one.
        if (_activePane == nullptr)
        {
            const auto firstPane = _rootPane->FindPane(firstId);
            firstPane->SetActive();
            _activePane = firstPane;
        }
        // If the focused pane is a leaf, add it to the MRU panes
        if (const auto id = _activePane->Id())
        {
            _mruPanes.insert(_mruPanes.begin(), id.value());
        }

        _Setup();
    }

    // Method Description:
    // - Shared setup for the constructors. Assumed that _rootPane has been set.
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    void Tab::_Setup()
    {
        _rootClosedToken = _rootPane->Closed([=](auto&& /*s*/, auto&& /*e*/) {
            Closed.raise(nullptr, nullptr);
        });

        Content(_rootPane->GetRootElement());

        _MakeTabViewItem();
        // Agentmaster (PRESSURE_POINTS.md item 4, stage 3): only the EMPTY menu here; EnsureContextMenu fills it at the
        // first open and applies _UpdateMenuItemStates then (every tab used to build its ~70 lines right here).
        _CreateContextMenuShell();

        _headerControl.TabStatus(_tabStatus);

        // Add an event handler for the header control to tell us when they want their title to change
        _headerControl.TitleChangeRequested([weakThis = get_weak()](auto&& title) {
            if (auto tab{ weakThis.get() })
            {
                tab->SetTabText(title);
            }
        });

        // GH#9162 - when the header is done renaming, ask for focus to be
        // tossed back to the control, rather into ourselves.
        _headerControl.RenameEnded([weakThis = get_weak()](auto&&, auto&&) {
            if (auto tab{ weakThis.get() })
            {
                // Agentmaster (tab title fit): the box is already collapsed (the header raises RenameEnded
                // after hiding it), so the page now drops the rename-time width hold it put on an
                // Equal-width tab (TerminalPage::_ApplyTabSizingToTab). Raised BEFORE the focus hand-off:
                // the width change only invalidates layout, so the order is cosmetic, but the strip then
                // re-lays out once with both changes.
                tab->RenamerOpenChanged.raise();
                tab->RequestFocusActiveControl.raise();
            }
        });

        // Agentmaster (bookmark tags): forward the header's per-badge hover begin/end up to the page,
        // which owns the rich tag hover panel (the sessions carrying that tag, click == jump to its
        // tab). The header control is a leaf — it knows badges, not the registry — so it only
        // announces "the pointer is over tag T of this tab" and the page does the data + popup work.
        // Via get_self: these are impl-side til::events (not projected — same-module access, like the
        // page's own _GetTabImpl calls onto us).
        if (const auto headerImpl = winrt::get_self<TabHeaderControl>(_headerControl))
        {
            headerImpl->TagBadgeHoverBegin([weakThis = get_weak()](const winrt::hstring& tag, const WUX::UIElement& anchor) {
                if (auto tab{ weakThis.get() })
                {
                    tab->TagBadgeHoverBegin.raise(tag, anchor);
                }
            });
            headerImpl->TagBadgeHoverEnd([weakThis = get_weak()]() {
                if (auto tab{ weakThis.get() })
                {
                    tab->TagBadgeHoverEnd.raise();
                }
            });
        }

        // Agentmaster (accessibility, E2E_TESTING.md §6.3): keep the TabViewItem's ItemStatus in step with what the
        // header SHOWS — every facet it composes (_UpdateAgentItemStatus) is a TabStatus property the page sets, so one
        // subscription follows them all. Filtered by name: the brushes, the progress ring and the bell change nothing
        // a status says. A WEAK capture — _tabStatus is this tab's own member, so a strong one would be a cycle.
        _agentAutomationStatusRevoker = _tabStatus.PropertyChanged(winrt::auto_revoke, [weakThis = get_weak()](auto&&, const winrt::Windows::UI::Xaml::Data::PropertyChangedEventArgs& args) {
            if (const auto tab{ weakThis.get() })
            {
                const auto n = args.PropertyName();
                if (n.empty() || n == L"AgentStatusHalfVisible" || n == L"AgentFlashRingVisible" || n == L"AgentPendingVisible" ||
                    n == L"AgentFavoriteVisible" || n == L"AgentFavoriteStarVisible" || n == L"AgentCacheWarmVisible" ||
                    n == L"AgentSelectionVisible" || n == L"AgentTagsSpec" || n == L"AgentNoteVisible")
                {
                    tab->_UpdateAgentItemStatus();
                }
            }
        });

        _UpdateHeaderControlMaxWidth();

        // Use our header control as the TabViewItem's header
        TabViewItem().Header(_headerControl);
    }

    // Agentmaster (accessibility, E2E_TESTING.md §6.3): see Tab.h. The id first (an empty session clears it), then the
    // state word, then one recompose of the item status.
    void Tab::SetAgentAutomationSession(std::wstring_view sessionId, std::wstring_view stateWord)
    {
        const auto item = TabViewItem();
        if (!item)
        {
            return;
        }
        AgentSetAutomationId(item, sessionId.empty() ? std::wstring{} : AgentAutomationIdFor(L"am.tab.", sessionId));
        if (_agentAutomationStateWord != stateWord)
        {
            _agentAutomationStateWord.assign(stateWord);
        }
        _UpdateAgentItemStatus();
    }

    // Agentmaster (AI_TITLES.md §13): see Tab.h.
    void Tab::SetAgentTitleWriting(bool writing) noexcept
    {
        if (_agentTitleWriting == writing)
        {
            return;
        }
        _agentTitleWriting = writing;
        try
        {
            if (const auto header = winrt::get_self<TabHeaderControl>(_headerControl))
            {
                header->SetTitlePulse(writing);
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the title stands still; the words below still say what is going on.
            ::Agentmaster::AgentLogCaughtException(L"Tab::SetAgentTitleWriting");
        }
        _UpdateAgentItemStatus(); // noexcept
    }

    // Agentmaster (accessibility, E2E_TESTING.md §6.3): see Tab.h. The facets in the AgentAutomation.h order — the state
    // word, then what the header's status icon and pill show — and last the tag names read back from the spec the page
    // wrote ("name\t#AARRGGBB" lines, the badges' own input), so a status reads "running; unsent draft; selected on the
    // Agent Manager page; tags: release, hotfix".
    void Tab::_UpdateAgentItemStatus() noexcept
    {
        try
        {
            const auto item = TabViewItem();
            if (!item || !_tabStatus)
            {
                return;
            }
            AgentItemStatus status;
            if (!_agentAutomationStateWord.empty())
            {
                status.Add(_agentAutomationStateWord)
                    .Add(kAgentStatusNotStarted, _tabStatus.AgentStatusHalfVisible())
                    .Add(kAgentStatusUnread, _tabStatus.AgentFlashRingVisible())
                    .Add(kAgentStatusDraft, _tabStatus.AgentPendingVisible())
                    .Add(kAgentStatusFavorite, _tabStatus.AgentFavoriteVisible() || _tabStatus.AgentFavoriteStarVisible())
                    .Add(kAgentStatusNote, _tabStatus.AgentNoteVisible()) // SESSION_NOTES.md §4b: the note glyph after the title, in words
                    .Add(kAgentStatusBeingRenamed, _agentTitleWriting) // AI_TITLES.md §13: the title's pulse, in words
                    .Add(kAgentStatusCacheWarm, _tabStatus.AgentCacheWarmVisible())
                    .Add(kAgentStatusSelectedOnPage, _tabStatus.AgentSelectionVisible());
                const std::wstring spec{ _tabStatus.AgentTagsSpec() };
                std::wstring tags;
                size_t lineStart = 0;
                while (lineStart < spec.size())
                {
                    const size_t lineEnd = (std::min)(spec.find(L'\n', lineStart), spec.size());
                    const std::wstring_view line{ spec.data() + lineStart, lineEnd - lineStart };
                    const auto name = line.substr(0, (std::min)(line.find(L'\t'), line.size())); // the name before its color
                    if (!name.empty())
                    {
                        tags += tags.empty() ? L"tags: " : L", ";
                        tags += name;
                    }
                    lineStart = lineEnd + 1;
                }
                status.Add(tags);
            }
            AgentSetItemStatus(item, status.Text());
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"Tab::_UpdateAgentItemStatus");
        }
    }

    // Method Description:
    // - Called when the timer for the bell indicator in the tab header fires
    // - Removes the bell indicator from the tab header
    // Arguments:
    // - sender, e: not used
    void Tab::_BellIndicatorTimerTick(const Windows::Foundation::IInspectable& /*sender*/, const Windows::Foundation::IInspectable& /*e*/)
    {
        ShowBellIndicator(false);
        _bellIndicatorTimer.Stop();
    }

    // Method Description:
    // - Initializes a TabViewItem for this Tab instance.
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    void Tab::_MakeTabViewItem()
    {
        TabViewItem(::winrt::MUX::Controls::TabViewItem{});

        // GH#3609 If the tab was tapped, and no one else was around to handle
        // it, then ask our parent to toss focus into the active control.
        TabViewItem().Tapped([weakThis{ get_weak() }](auto&&, auto&&) {
            if (auto tab{ weakThis.get() })
            {
                tab->RequestFocusActiveControl.raise();
            }
        });

        // BODGY: When the tab is drag/dropped, the TabView gets a
        // TabDragStarting. However, the way it is implemented[^1], the
        // TabViewItem needs either an Item or a Content for the event to
        // include the correct TabViewItem. Otherwise, it will just return the
        // first TabViewItem in the TabView with the same Content as the dragged
        // tab (which, if the Content is null, will be the _first_ tab).
        //
        // So here, we'll stick an empty border in, just so that every tab has a
        // Content which is not equal to the others.
        //
        // [^1]: microsoft-ui-xaml/blob/92fbfcd55f05c92ac65569f5d284c5b36492091e/dev/TabView/TabView.cpp#L751-L758
        TabViewItem().Content(winrt::WUX::Controls::Border{});

        TabViewItem().DoubleTapped([weakThis = get_weak()](auto&& /*s*/, auto&& /*e*/) {
            if (auto tab{ weakThis.get() })
            {
                tab->ActivateTabRenamer();
            }
        });

        UpdateTitle();
        _RecalculateAndApplyTabColor();
    }

    void Tab::_UpdateHeaderControlMaxWidth()
    {
        try
        {
            // Make sure to try/catch this, because the LocalTests won't be
            // able to use this helper.
            const auto settings{ winrt::TerminalApp::implementation::AppLogic::CurrentAppSettings() };
            auto widthMode = settings.GlobalSettings().TabWidthMode();
            // Agentmaster (tab sizing): the cog's "Tab width" (unless left on "Windows Terminal setting")
            // is the mode the strip ACTUALLY uses (TerminalPage::_EffectiveTabWidthMode), so the rename box
            // must size by it too — else a strip forced to "Fit to title" would still cap its rename box at
            // the Equal-mode width (and a forced "Equal" would let it run unbounded).
            if (const auto overrideMode = GetTabWidthModeOverride(); overrideMode >= 0)
            {
                widthMode = static_cast<winrt::Microsoft::UI::Xaml::Controls::TabViewWidthMode>(overrideMode);
            }
            if (widthMode == winrt::Microsoft::UI::Xaml::Controls::TabViewWidthMode::SizeToContent)
            {
                _headerControl.RenamerMaxWidth(HeaderRenameBoxWidthTitleLength);
            }
            else
            {
                _headerControl.RenamerMaxWidth(HeaderRenameBoxWidthDefault);
            }
        }
        CATCH_LOG()
    }

    // Agentmaster (tab sizing): re-derive the rename box's width ceiling after the cog's "Tab width"
    // override changed (TerminalPage::_ApplyTabSizingSettings, per tab). UpdateSettings does the same on a
    // Terminal settings reload, but it also pushes the settings into every pane — far too heavy for a
    // cosmetic change — so this exposes just the header half.
    void Tab::RefreshHeaderRenamerMaxWidth()
    {
        _UpdateHeaderControlMaxWidth();
    }

    void Tab::SetDispatch(const winrt::TerminalApp::ShortcutActionDispatch& dispatch)
    {
        ASSERT_UI_THREAD();

        _dispatch = dispatch;
    }

    void Tab::SetActionMap(const Microsoft::Terminal::Settings::Model::IActionMapView& actionMap)
    {
        ASSERT_UI_THREAD();

        _actionMap = actionMap;
        _UpdateSwitchToTabKeyChord();
    }

    // Method Description:
    // - Sets the key chord resulting in switch to the current tab.
    // Updates tool tip if required
    // Arguments:
    // - keyChord - string representation of the key chord that switches to the current tab
    // Return Value:
    // - <none>
    void Tab::_UpdateSwitchToTabKeyChord()
    {
        const auto id = fmt::format(FMT_COMPILE(L"Terminal.SwitchToTab{}"), _TabViewIndex);
        const auto keyChord{ _actionMap.GetKeyBindingForAction(id) };
        const auto keyChordText = keyChord ? KeyChordSerialization::ToString(keyChord) : L"";

        if (_keyChord == keyChordText)
        {
            return;
        }

        _keyChord = keyChordText;
        _UpdateToolTip();
    }

    // Method Description:
    // - Sets tab tool tip to a concatenation of title and key chord
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    void Tab::_UpdateToolTip()
    {
        // Agentmaster (tab tooltip): when TerminalPage has pushed a rich session tooltip, render that
        // instead of the default title + key-chord (ClearAgentToolTip reverts to this default path). The
        // rich path is the shared host's Update (the old _UpdateAgentToolTip, moved to AgentSessionToolTip.cpp).
        if (_agentToolTipHost && _agentToolTipHost->Active())
        {
            _agentToolTipHost->Update();
            return;
        }

        auto titleRun = WUX::Documents::Run();
        titleRun.Text(_CreateToolTipTitle());

        auto textBlock = WUX::Controls::TextBlock{};
        textBlock.TextWrapping(WUX::TextWrapping::Wrap);
        textBlock.TextAlignment(WUX::TextAlignment::Center);
        textBlock.Inlines().Append(titleRun);

        if (!_keyChord.empty())
        {
            auto keyChordRun = WUX::Documents::Run();
            keyChordRun.Text(_keyChord);
            keyChordRun.FontStyle(winrt::Windows::UI::Text::FontStyle::Italic);
            textBlock.Inlines().Append(WUX::Documents::LineBreak{});
            textBlock.Inlines().Append(keyChordRun);
        }

        WUX::Controls::ToolTip toolTip{};
        // Agentmaster: pin the tooltip Dark, exactly as the rich-tooltip host does for managed tabs
        // (AgentSessionToolTipHost::Update). This is the DEFAULT tab-tooltip path — shell (pwsh/cmd) tabs, a
        // Settings tab, and any tab before a rich session tooltip is pushed — and it was the lone tab tooltip
        // left rendering at the popup root's (light) theme: a ToolTip lives in the popup root and does NOT
        // inherit the host theme, and ToolTipService theme propagation is unreliable under XAML Islands (see
        // AgentTipHelpers / AgentSessionToolTip.h), so a non-managed tab's title tooltip flashed light over the
        // dark strip while managed tabs' tooltips were dark. Pin it so every tab's tooltip matches.
        toolTip.RequestedTheme(WUX::ElementTheme::Dark);
        toolTip.Content(textBlock);
        WUX::Controls::ToolTipService::SetToolTip(TabViewItem(), toolTip);
    }

    // Agentmaster (tab tooltip): this tab's rich-tooltip host, created on first use. The owner is the tab's own
    // TabViewItem (made once in _MakeTabViewItem and kept for the tab's life, so the host's weak ref resolves for
    // as long as the tab exists). "item" keeps the historical "[tooltip-wheel] item:" hooks.log line and "Tab" the
    // historical "[exc] Tab agent tooltip …" context names. No placement provider: the host's default IS the tab
    // placement (the card centered BELOW the tab — PlacementRect = the TabViewItem's bounds). UI thread only.
    //   returns — the host; never null after the call.
    //   throws  — std::bad_alloc on the first call's allocation.
    const std::shared_ptr<AgentSessionToolTipHost>& Tab::AgentToolTipHost()
    {
        if (!_agentToolTipHost)
        {
            _agentToolTipHost = AgentSessionToolTipHost::Create(TabViewItem(), L"item", L"Tab");
        }
        return _agentToolTipHost;
    }

    // Agentmaster (tab tooltip): accept a rich, session-aware tooltip ELEMENT from TerminalPage (the page owns the
    // SessionInfo + the registry, so it builds the whole summary-style card; the tab only hosts it). Forwards to
    // the shared host (AgentSessionToolTipHost::SetContent — the moved body): an identical push (same signature,
    // already active, still attached) is a no-op; anything else stores the card and hosts it (Content swapped only
    // while closed, except the one-shot swapWhileOpen grant for the async summary body).
    //   content       — the freshly built card element (null is ignored).
    //   signature     — the page's content fingerprint.
    //   swapWhileOpen — the one-shot open-swap grant.
    //   throws        — whatever the host's XAML calls throw (every caller is a contained UI-thread path).
    void Tab::SetAgentToolTip(winrt::Windows::UI::Xaml::UIElement content, winrt::hstring signature, bool swapWhileOpen)
    {
        ASSERT_UI_THREAD();
        AgentToolTipHost()->SetContent(std::move(content), std::move(signature), swapWhileOpen);
    }

    // Agentmaster (tab tooltip): revert to the default title + key-chord tooltip (a session went away / was
    // archived, or the tab is no longer a managed/observed agent tab). The host forgets the card and detaches its
    // ToolTip (the framework closes an open one itself — no IsOpen write); only when a card WAS set does the tab
    // re-attach its default tooltip. No-op if none was set. UI thread only.
    //   throws — whatever building the default tooltip throws (XAML on the UI thread); the host part never throws.
    void Tab::ClearAgentToolTip()
    {
        ASSERT_UI_THREAD();
        if (!_agentToolTipHost || !_agentToolTipHost->Clear())
        {
            return;
        }
        _UpdateToolTip(); // revert to the default title + key-chord tooltip (re-attaches the default)
    }

    // Agentmaster (LAZY tab tooltip — the CPU fix): wire (once per tab) the TabViewItem's PointerEntered to the
    // page's build-now callback and its PointerWheelChanged to the page's body-scroll callback — the shared host's
    // EnsureHoverHook (the moved body; it also re-anchors a closed card to the tab's current bounds on every hover
    // and wires the recycle detach / Loaded re-attach pair). Returns true only the ONE time the hooks are wired, so
    // the caller can arm-build once (the tooltip must be hosted BEFORE the first hover for ToolTipService to open
    // it on that hover).
    //   onHoverBuild — the page's build-now callback (resolves the tab's CURRENT session at hover time).
    //   onWheel      — the page's body-scroll callback (the notch's delta + where it arrived: the tab header, or
    //                  the open card the pointer moved onto; true = it scrolled, so the notch is marked Handled).
    //   returns      — true when the hooks were wired by this call; false when already wired or no TabViewItem.
    //   throws       — std::bad_alloc / a XAML failure while wiring (the page's arm path is contained).
    bool Tab::EnsureAgentToolTipHoverHook(std::function<void()> onHoverBuild, AgentSessionToolTipHost::WheelCallback onWheel)
    {
        ASSERT_UI_THREAD();
        if (!TabViewItem())
        {
            return false; // no owner yet — a later arm attempt (bind tail / liveness tick) wires it
        }
        return AgentToolTipHost()->EnsureHoverHook(std::move(onHoverBuild), std::move(onWheel));
    }

    // Method Description:
    // - Returns nullptr if no children of this tab were the last control to be
    //   focused, the active control of the current pane, or the last active child control
    //   of the active pane if it is a parent.
    // - This control might not currently be focused, if the tab itself is not
    //   currently focused.
    // Arguments:
    // - <none>
    // Return Value:
    // - nullptr if no children were marked `_lastFocused`, else the TermControl
    //   that was last focused.
    TermControl Tab::GetActiveTerminalControl() const
    {
        ASSERT_UI_THREAD();

        if (_activePane)
        {
            return _activePane->GetLastFocusedTerminalControl();
        }
        return nullptr;
    }

    IPaneContent Tab::GetActiveContent() const
    {
        return _activePane ? _activePane->GetContent() : nullptr;
    }

    // Method Description:
    // - Called after construction of a Tab object to bind event handlers to its
    //   associated Pane and TermControl objects
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    void Tab::Initialize()
    {
        ASSERT_UI_THREAD();

        _rootPane->WalkTree([&](const auto& pane) {
            // Attach event handlers to each new pane
            _AttachEventHandlersToPane(pane);
            if (auto content = pane->GetContent())
            {
                _AttachEventHandlersToContent(pane->Id().value(), content);
            }
        });
    }

    // Method Description:
    // - Updates our focus state. If we're gaining focus, make sure to transfer
    //   focus to the last focused terminal control in our tree of controls.
    // Arguments:
    // - focused: our new focus state
    // Return Value:
    // - <none>
    void Tab::Focus(WUX::FocusState focusState)
    {
        ASSERT_UI_THREAD();

        _focusState = focusState;

        if (_focused())
        {
            auto lastFocusedControl = GetActiveTerminalControl();
            if (lastFocusedControl)
            {
                lastFocusedControl.Focus(_focusState);

                // Update our own progress state. This will fire an event signaling
                // that our taskbar progress changed.
                _UpdateProgressState();
            }
            else if (const auto content = GetActiveContent())
            {
                // Agentmaster: a non-terminal pane (an IPaneContent — the Agent Manager / Settings /
                // Scratchpad / tasks panes) has NO TermControl, so the terminal-only Focus above no-ops
                // and NOTHING in the tab gets keyboard focus on a tab switch. Focus the active pane's
                // CONTENT (-> IPaneContent::Focus) so its own key handlers work: a content pane's
                // tab-nav chords (alt+right, ctrl+tab) are routed KeyDown events that fire only from a focused
                // element, and with NO focused element the whole tab swallowed them until the user
                // clicked something. (Terminal tabs take the if-branch above and are unaffected.)
                content.Focus(_focusState);
            }
            // When we gain focus, remove the bell indicator if it is active
            if (_tabStatus.BellIndicator())
            {
                ShowBellIndicator(false);
            }
        }
    }

    // Method Description:
    // - Returns nullopt if no children of this tab were the last control to be
    //   focused, or the GUID of the profile of the last control to be focused (if
    //   there was one).
    // Arguments:
    // - <none>
    // Return Value:
    // - nullopt if no children of this tab were the last control to be
    //   focused, else the GUID of the profile of the last control to be focused
    Profile Tab::GetFocusedProfile() const noexcept
    {
        ASSERT_UI_THREAD();

        return _activePane->GetFocusedProfile();
    }

    // Method Description:
    // - Attempts to update the settings that apply to this tab.
    // - Panes are handled elsewhere, by somebody who can establish broader knowledge
    //   of the settings that apply to all tabs.
    // Return Value:
    // - <none>
    void Tab::UpdateSettings(const CascadiaSettings& settings)
    {
        ASSERT_UI_THREAD();

        // The tabWidthMode may have changed, update the header control accordingly
        _UpdateHeaderControlMaxWidth();

        // Update the settings on all our panes.
        _rootPane->WalkTree([&](const auto& pane) {
            pane->UpdateSettings(settings);
            return false;
        });
    }

    // Method Description:
    // - Set the icon on the TabViewItem for this tab.
    // Arguments:
    // - iconPath: The new path string to use as the IconPath for our TabViewItem
    // Return Value:
    // - <none>
    void Tab::UpdateIcon(const winrt::hstring& iconPath, const winrt::Microsoft::Terminal::Settings::Model::IconStyle iconStyle)
    {
        ASSERT_UI_THREAD();

        // Don't reload our icon and iconStyle hasn't changed.
        if (iconPath == _lastIconPath && iconStyle == _lastIconStyle)
        {
            return;
        }
        _lastIconPath = iconPath;
        _lastIconStyle = iconStyle;

        // If the icon is currently hidden, just return here (but only after setting _lastIconPath to the new path
        // for when we show the icon again)
        if (_iconHidden)
        {
            return;
        }

        if (iconStyle == IconStyle::Hidden)
        {
            // The TabViewItem Icon needs MUX while the IconSourceElement in the CommandPalette needs WUX...
            Icon({});
            TabViewItem().IconSource(IconSource{ nullptr });
        }
        else
        {
            Icon(_lastIconPath);
            bool isMonochrome = iconStyle == IconStyle::Monochrome;
            TabViewItem().IconSource(Microsoft::Terminal::UI::IconPathConverter::IconSourceMUX(_lastIconPath, isMonochrome));
        }
    }

    // Method Description:
    // - Hide or show the tab icon for this tab
    // - Used when we want to show the progress ring, which should replace the icon
    // Arguments:
    // - hide: if true, we hide the icon; if false, we show the icon
    void Tab::HideIcon(const bool hide)
    {
        ASSERT_UI_THREAD();

        if (_iconHidden != hide)
        {
            if (hide || _lastIconStyle == IconStyle::Hidden)
            {
                // Agentmaster: restore to HIDDEN when the icon style is Hidden — either the WT theme's
                // "tab.iconStyle":"hidden" or our "Show icons on tabs" cog toggle (off). Without this,
                // a progress ring finishing (HideIcon(false)) would re-show the profile icon on a tab
                // whose icon is meant to stay hidden, until the next _UpdateTabIcon pass.
                Icon({});
                TabViewItem().IconSource(IconSource{ nullptr });
            }
            else
            {
                Icon(_lastIconPath);
                TabViewItem().IconSource(Microsoft::Terminal::UI::IconPathConverter::IconSourceMUX(_lastIconPath, _lastIconStyle == IconStyle::Monochrome));
            }
            _iconHidden = hide;
        }
    }

    // Method Description:
    // - Hide or show the bell indicator in the tab header
    // Arguments:
    // - show: if true, we show the indicator; if false, we hide the indicator
    void Tab::ShowBellIndicator(const bool show)
    {
        ASSERT_UI_THREAD();

        _tabStatus.BellIndicator(show);
    }

    // Method Description:
    // - Activates the timer for the bell indicator in the tab
    // - Called if a bell raised when the tab already has focus
    void Tab::ActivateBellIndicatorTimer()
    {
        ASSERT_UI_THREAD();

        if (!_bellIndicatorTimer)
        {
            _bellIndicatorTimer.Interval(std::chrono::milliseconds(2000));
            _bellIndicatorTimer.Tick({ get_weak(), &Tab::_BellIndicatorTimerTick });
        }

        _bellIndicatorTimer.Start();
    }

    // Method Description:
    // - Gets the title string of the last focused terminal control in our tree.
    //   Returns the empty string if there is no such control.
    // Arguments:
    // - <none>
    // Return Value:
    // - the title string of the last focused terminal control in our tree.
    winrt::hstring Tab::_GetActiveTitle() const
    {
        if (!_runtimeTabText.empty())
        {
            return _runtimeTabText;
        }
        if (!_activePane->_IsLeaf())
        {
            return RS_(L"MultiplePanes");
        }
        const auto activeContent = GetActiveContent();
        return activeContent ? activeContent.Title() : winrt::hstring{};
    }

    // Method Description:
    // - Set the text on the TabViewItem for this tab, and bubbles the new title
    //   value up to anyone listening for changes to our title. Callers can
    //   listen for the title change with a PropertyChanged even handler.
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    void Tab::UpdateTitle()
    {
        ASSERT_UI_THREAD();

        const auto activeTitle = _GetActiveTitle();
        // Bubble our current tab text to anyone who's listening for changes.
        Title(activeTitle);

        // Update the control to reflect the changed title
        _headerControl.Title(activeTitle);
        Automation::AutomationProperties::SetName(TabViewItem(), activeTitle);
        _UpdateToolTip();
    }

    // Method Description:
    // - Move the viewport of the terminal up or down a number of lines. Negative
    //      values of `delta` will move the view up, and positive values will move
    //      the viewport down.
    // Arguments:
    // - delta: a number of lines to move the viewport relative to the current viewport.
    // Return Value:
    // - <none>
    void Tab::Scroll(const int delta)
    {
        ASSERT_UI_THREAD();

        auto control = GetActiveTerminalControl();
        const auto currentOffset = control.ScrollOffset();
        control.ScrollViewport(::base::ClampAdd(currentOffset, delta));
    }

    // Method Description:
    // - Serializes the state of this tab as a series of commands that can be
    //   executed to recreate it.
    // Arguments:
    // - <none>
    // Return Value:
    // - A vector of commands
    std::vector<ActionAndArgs> Tab::BuildStartupActions(BuildStartupKind kind) const
    {
        ASSERT_UI_THREAD();

        // Give initial ids (0 for the child created with this tab,
        // 1 for the child after the first split.
        auto state = _rootPane->BuildStartupActions(0, 1, kind);

        {
            ActionAndArgs newTabAction{};
            INewContentArgs newContentArgs{ state.firstPane->GetTerminalArgsForPane(kind) };

            // Special case here: if there was one pane (which results in no actions
            // being generated), and it was a settings pane, then promote that to an
            // open settings action. The openSettings action itself has additional machinery
            // to prevent multiple top-level settings tabs.
            const auto wasSettings = state.args.empty() &&
                                     (newContentArgs && newContentArgs.Type() == L"settings");
            if (wasSettings)
            {
                newTabAction.Action(ShortcutAction::OpenSettings);
                newTabAction.Args(OpenSettingsArgs{ SettingsTarget::SettingsUI });
                return std::vector<ActionAndArgs>{ std::move(newTabAction) };
            }

            newTabAction.Action(ShortcutAction::NewTab);
            newTabAction.Args(NewTabArgs{ newContentArgs });

            state.args.emplace(state.args.begin(), std::move(newTabAction));
        }

        // Agentmaster (tab color modes — NoColor/"Remove colors"): persist the runtime color OR the
        // suspended one — a capture/tear-out taken while the mode has the color parked must record
        // the color the tab HAD (the mode hides colors, it never voids them). In a colored mode
        // _suspendedTabColor is always empty, so this is byte-identical to the old _runtimeTabColor
        // read. A torn-out/moved tab recreated in another window replays the setColor there and the
        // destination's NoColor chokepoint immediately re-parks it — the color survives the move.
        if (const auto persistColor = _runtimeTabColor ? _runtimeTabColor : _suspendedTabColor)
        {
            ActionAndArgs setColorAction{};
            setColorAction.Action(ShortcutAction::SetTabColor);

            SetTabColorArgs setColorArgs{ persistColor.value() };
            setColorAction.Args(setColorArgs);

            state.args.emplace_back(std::move(setColorAction));
        }

        if (!_runtimeTabText.empty())
        {
            ActionAndArgs renameTabAction{};
            renameTabAction.Action(ShortcutAction::RenameTab);

            RenameTabArgs renameTabArgs{ _runtimeTabText };
            renameTabAction.Args(renameTabArgs);

            state.args.emplace_back(std::move(renameTabAction));
        }

        // If we only have one arg, we only have 1 pane so we don't need any
        // special focus logic
        if (state.args.size() > 1 && state.focusedPaneId.has_value())
        {
            ActionAndArgs focusPaneAction{};
            focusPaneAction.Action(ShortcutAction::FocusPane);
            FocusPaneArgs focusArgs{ state.focusedPaneId.value() };
            focusPaneAction.Args(focusArgs);

            state.args.emplace_back(std::move(focusPaneAction));
        }

        if (_zoomedPane)
        {
            // we start without any panes zoomed so toggle zoom will enable zoom.
            ActionAndArgs zoomPaneAction{};
            zoomPaneAction.Action(ShortcutAction::TogglePaneZoom);

            state.args.emplace_back(std::move(zoomPaneAction));
        }

        return state.args;
    }

    // Method Description:
    // - Split the focused pane in our tree of panes, and place the
    //   given pane into the tree of panes according to the split
    // Arguments:
    // - splitType: The type of split we want to create
    // - splitSize: The size of the split we want to create
    // - pane: The new pane to add to the tree of panes; note that this pane
    //         could itself be a parent pane/the root node of a tree of panes
    // Return Value:
    // - a pair of (the Pane that now holds the original content, the new Pane in the tree)
    std::pair<std::shared_ptr<Pane>, std::shared_ptr<Pane>> Tab::SplitPane(SplitDirection splitType,
                                                                           const float splitSize,
                                                                           std::shared_ptr<Pane> pane)
    {
        ASSERT_UI_THREAD();

        // Add the new event handlers to the new pane(s)
        // and update their ids.
        pane->WalkTree([&](const auto& p) {
            _AttachEventHandlersToPane(p);
            if (p->_IsLeaf())
            {
                p->Id(_nextPaneId);
                if (const auto& content{ p->GetContent() })
                {
                    _AttachEventHandlersToContent(p->Id().value(), content);
                }
                _nextPaneId++;
            }
            return false;
        });
        pane->EnableBroadcast(_tabStatus.IsInputBroadcastActive());

        // Make sure to take the ID before calling Split() - Split() will clear out the active pane's ID
        const auto activePaneId = _activePane->Id();
        // Depending on which direction will be split, the new pane can be
        // either the first or second child, but this will always return the
        // original pane first.
        auto [original, newPane] = _activePane->Split(splitType, splitSize, pane);

        // After split, Close Pane Menu Item should be visible
        if (_closePaneMenuItem) // Agentmaster (item 4, stage 3): NULL before the menu's first open; EnsureContextMenu sets it then
        {
            _closePaneMenuItem.Visibility(WUX::Visibility::Visible);
        }

        // The active pane has an id if it is a leaf
        if (activePaneId)
        {
            original->Id(activePaneId.value());
        }

        _activePane = original;

        // Add event handlers to the new panes' GotFocus event. When the pane
        // gains focus, we'll mark it as the new active pane.
        _AttachEventHandlersToPane(original);

        // Immediately update our tracker of the focused pane now. If we're
        // splitting panes during startup (from a commandline), then it's
        // possible that the focus events won't propagate immediately. Updating
        // the focus here will give the same effect though.
        _UpdateActivePane(newPane);

        return { original, newPane };
    }

    // Method Description:
    // - Removes the currently active pane from this tab. If that was the only
    //   remaining pane, then the entire tab is closed as well.
    // Arguments:
    // - <none>
    // Return Value:
    // - The removed pane, if the remove succeeded.
    std::shared_ptr<Pane> Tab::DetachPane()
    {
        ASSERT_UI_THREAD();

        // if we only have one pane, or the focused pane is the root, remove it
        // entirely and close this tab
        if (_rootPane == _activePane)
        {
            return DetachRoot();
        }

        // Attempt to remove the active pane from the tree
        if (const auto pane = _rootPane->DetachPane(_activePane))
        {
            // Just make sure that the remaining pane is marked active
            _UpdateActivePane(_rootPane->GetActivePane());

            return pane;
        }

        return nullptr;
    }

    // Method Description:
    // - Closes this tab and returns the root pane to be used elsewhere.
    // Arguments:
    // - <none>
    // Return Value:
    // - The root pane.
    std::shared_ptr<Pane> Tab::DetachRoot()
    {
        ASSERT_UI_THREAD();

        // remove the closed event handler since we are closing the tab
        // manually.
        _rootPane->Closed(_rootClosedToken);
        auto p = _rootPane;
        p->WalkTree([](const auto& pane) {
            pane->Detached.raise(pane);
        });

        // Clean up references and close the tab
        _rootPane = nullptr;
        _activePane = nullptr;
        Content(nullptr);
        Closed.raise(nullptr, nullptr);

        return p;
    }

    // Method Description:
    // - Add an arbitrary pane to this tab. This will be added as a split on the
    //   currently active pane.
    // Arguments:
    // - pane: The pane to add.
    // Return Value:
    // - <none>
    void Tab::AttachPane(std::shared_ptr<Pane> pane)
    {
        ASSERT_UI_THREAD();

        // Add the new event handlers to the new pane(s)
        // and update their ids.
        pane->WalkTree([&](const auto& p) {
            _AttachEventHandlersToPane(p);
            if (p->_IsLeaf())
            {
                p->Id(_nextPaneId);

                if (const auto& content{ p->GetContent() })
                {
                    _AttachEventHandlersToContent(p->Id().value(), content);
                }
                _nextPaneId++;
            }
        });
        pane->EnableBroadcast(_tabStatus.IsInputBroadcastActive());
        // pass the old id to the new child
        const auto previousId = _activePane->Id();

        // Add the new pane as an automatic split on the active pane.
        auto first = _activePane->AttachPane(pane, SplitDirection::Automatic);

        // This will be true if the original _activePane is a leaf pane.
        // If it is a parent pane then we don't want to set an ID on it.
        if (previousId)
        {
            first->Id(previousId.value());
        }

        // Update with event handlers on the new child.
        _activePane = first;
        _AttachEventHandlersToPane(first);

        // Make sure that we have the right pane set as the active pane
        if (const auto focus = pane->GetActivePane())
        {
            _UpdateActivePane(focus);
        }
    }

    // Agentmaster (DEACTIVATE == the window-restored state): see Tab.h.
    bool Tab::ReplacePaneContent(const std::shared_ptr<Pane>& target, const std::shared_ptr<Pane>& donor)
    {
        ASSERT_UI_THREAD();

        if (!_rootPane || !target || !donor || !target->_IsLeaf() || !donor->_IsLeaf())
        {
            return false;
        }
        // The pane id is the key the tab's content subscriptions live under (_contentEvents), so the target
        // must be one of THIS tab's identified leaves.
        const auto id = target->Id();
        if (!id || _rootPane->FindPane(id.value()) != target)
        {
            return false;
        }

        // Take the tab's handlers off the old content BEFORE it is closed: its connection-state, title and
        // read-only notifications must not run for a content that is going away.
        _DetachEventHandlersFromContent(id.value());
        if (!target->AdoptContentFrom(donor))
        {
            // Refused with nothing changed — put the subscriptions back on the content the pane still holds.
            if (const auto& kept{ target->GetContent() })
            {
                _AttachEventHandlersToContent(id.value(), kept);
            }
            return false;
        }
        if (const auto& adopted{ target->GetContent() })
        {
            _AttachEventHandlersToContent(id.value(), adopted);
        }

        // Re-derive what the tab reads from its contents — the set _UpdateActivePane refreshes, minus raising
        // ActivePaneChanged (the active pane is the same object). The tab color pair mirrors the content
        // TabColorChanged handler, so a runtime-colored managed tab keeps its color and the indicator agrees.
        UpdateTitle();
        _UpdateProgressState();
        _UpdateConnectionClosedState();
        _RecalculateAndApplyReadOnly();
        _RecalculateAndApplyTabColor();
        _tabStatus.TabColorIndicator(GetTabColor().value_or(Windows::UI::Colors::Transparent()));
        _UpdateMenuItemStates();
        return true;
    }

    // Method Description:
    // - Attaches the given color picker to ourselves
    // - Typically will be called after we have sent a request for the color picker
    // Arguments:
    // - colorPicker: The color picker that we should attach to ourselves
    // Return Value:
    // - <none>
    void Tab::AttachColorPicker(TerminalApp::ColorPickupFlyout& colorPicker)
    {
        ASSERT_UI_THREAD();

        // Agentmaster (tab color modes — NoColor/"Remove colors"): the picker is disabled for this
        // tab (SetColorPickerEnabled(false)). The context-menu item is grayed, but the
        // openTabColorPicker ACTION (keybinding / command palette) lands here directly — refuse it
        // too, so a managed tab can't be recolored while the mode loads no colors.
        if (_colorPickerDisabled)
        {
            return;
        }

        auto weakThis{ get_weak() };

        _tabColorPickup = colorPicker;

        // Agentmaster ("Use Tab Color"): hand the picker the color THIS tab currently wears, so its
        // custom picker can be seeded with it instead of opening on black / the last tab's pick.
        // This is the ONE seam every entry point funnels through (the "Change tab color..."
        // context-menu item and the openTabColorPicker action both dispatch OpenTabColorPicker ->
        // AttachColorPicker), and the flyout is a per-window SINGLETON, so it must be pushed on
        // EVERY attach — pushing a null for a colorless tab is what stops the previously-picked
        // tab's color being offered as "this tab's color".
        // GetTabColor (not GetRuntimeTabColor): a profile-/content-colored tab is worth seeding from
        // too. It stays a seed — nothing is committed until the user drags the picker or presses OK.
        if (const auto current = GetTabColor())
        {
            _tabColorPickup.SetCurrentTabColor(*current);
        }
        else
        {
            _tabColorPickup.SetCurrentTabColor(nullptr);
        }

        _colorSelectedToken = _tabColorPickup.ColorSelected([weakThis](auto newTabColor) {
            if (auto tab{ weakThis.get() })
            {
                tab->SetRuntimeTabColor(newTabColor);
            }
        });

        _colorClearedToken = _tabColorPickup.ColorCleared([weakThis]() {
            if (auto tab{ weakThis.get() })
            {
                tab->ResetRuntimeTabColor();
            }
        });

        _pickerClosedToken = _tabColorPickup.Closed([weakThis](auto&&, auto&&) {
            if (auto tab{ weakThis.get() })
            {
                tab->_tabColorPickup.ColorSelected(tab->_colorSelectedToken);
                tab->_tabColorPickup.ColorCleared(tab->_colorClearedToken);
                tab->_tabColorPickup.Closed(tab->_pickerClosedToken);
                tab->_tabColorPickup = nullptr;
            }
        });

        _tabColorPickup.ShowAt(TabViewItem());
    }

    // Method Description:
    // - Find the currently active pane, and then switch the split direction of
    //   its parent. E.g. switch from Horizontal to Vertical.
    // Return Value:
    // - <none>
    void Tab::ToggleSplitOrientation()
    {
        ASSERT_UI_THREAD();

        _rootPane->ToggleSplitOrientation();
    }

    // Method Description:
    // - See Pane::CalcSnappedDimension
    float Tab::CalcSnappedDimension(const bool widthOrHeight, const float dimension) const
    {
        ASSERT_UI_THREAD();

        return _rootPane->CalcSnappedDimension(widthOrHeight, dimension);
    }

    // Method Description:
    // - Attempt to move a separator between panes, as to resize each child on
    //   either size of the separator. See Pane::ResizePane for details.
    // Arguments:
    // - direction: The direction to move the separator in.
    // Return Value:
    // - whether a pane was resized
    bool Tab::ResizePane(const ResizeDirection& direction)
    {
        ASSERT_UI_THREAD();

        // NOTE: This _must_ be called on the root pane, so that it can propagate
        // throughout the entire tree.
        return _rootPane->ResizePane(direction);
    }

    // Method Description:
    // - Attempt to move focus between panes, as to focus the child on
    //   the other side of the separator. See Pane::NavigateFocus for details.
    // Arguments:
    // - direction: The direction to move the focus in.
    // Return Value:
    // - Whether changing the focus succeeded. This allows a keychord to propagate
    //   to the terminal when no other panes are present (GH#6219)
    bool Tab::NavigateFocus(const FocusDirection& direction)
    {
        ASSERT_UI_THREAD();

        // NOTE: This _must_ be called on the root pane, so that it can propagate
        // throughout the entire tree.
        if (const auto newFocus = _rootPane->NavigateDirection(_activePane, direction, _mruPanes))
        {
            // Mark that we want the active pane to changed
            _changingActivePane = true;
            const auto res = _rootPane->FocusPane(newFocus);
            _changingActivePane = false;

            if (_zoomedPane)
            {
                UpdateZoom(newFocus);
            }

            return res;
        }

        return false;
    }

    // Method Description:
    // - Attempts to swap the location of the focused pane with another pane
    //   according to direction. When there are multiple adjacent panes it will
    //   select the first one (top-left-most).
    // Arguments:
    // - direction: The direction to move the pane in.
    // Return Value:
    // - true if two panes were swapped.
    bool Tab::SwapPane(const FocusDirection& direction)
    {
        ASSERT_UI_THREAD();

        // You cannot swap panes with the parent/child pane because of the
        // circular reference.
        if (direction == FocusDirection::Parent || direction == FocusDirection::Child)
        {
            return false;
        }
        // NOTE: This _must_ be called on the root pane, so that it can propagate
        // throughout the entire tree.
        if (auto neighbor = _rootPane->NavigateDirection(_activePane, direction, _mruPanes))
        {
            // SwapPanes will refocus the terminal to make sure that it has focus
            // even after moving.
            _changingActivePane = true;
            const auto res = _rootPane->SwapPanes(_activePane, neighbor);
            _changingActivePane = false;
            return res;
        }

        return false;
    }

    bool Tab::FocusPane(const uint32_t id)
    {
        ASSERT_UI_THREAD();

        if (_rootPane == nullptr)
        {
            return false;
        }
        _changingActivePane = true;
        const auto res = _rootPane->FocusPane(id);
        _changingActivePane = false;
        return res;
    }

    void Tab::Close()
    {
        ASSERT_UI_THREAD();

        Closed.raise(nullptr, nullptr);
    }

    // Method Description:
    // - Prepares this tab for being removed from the UI hierarchy by shutting down all active connections.
    void Tab::Shutdown()
    {
        ASSERT_UI_THREAD();

        // Agentmaster: detach + drop the agent tooltip BEFORE the tab's visuals go away, so no stale ref
        // survives the teardown. The framework owns open/close, so there is no manually-opened popup to
        // force shut; detaching from the owner is enough. The shared host's Shutdown does exactly that and
        // also drops the lazy hover-build + wheel callbacks — they weak-capture the page, but releasing them
        // here keeps a closed tab from holding the last lambda (and a late PointerEntered or notch on a dying
        // strip invokes nothing). Never throws (the host contains its own detach failure).
        if (_agentToolTipHost)
        {
            _agentToolTipHost->Shutdown();
        }

        // NOTE: `TerminalPage::_HandleCloseTabRequested` relies on the content being null after this call.
        Content(nullptr);

        if (_rootPane)
        {
            _rootPane->Shutdown();
        }
    }

    // Method Description:
    // - Closes the currently focused pane in this tab. If it's the last pane in
    //   this tab, our Closed event will be fired (at a later time) for anyone
    //   registered as a handler of our close event.
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    void Tab::ClosePane()
    {
        ASSERT_UI_THREAD();

        _activePane->Close();
    }

    void Tab::SetTabText(winrt::hstring title)
    {
        ASSERT_UI_THREAD();

        _runtimeTabText = title;
        UpdateTitle();
    }

    winrt::hstring Tab::GetTabText() const
    {
        ASSERT_UI_THREAD();

        return _runtimeTabText;
    }

    void Tab::ResetTabText()
    {
        ASSERT_UI_THREAD();

        _runtimeTabText = L"";
        UpdateTitle();
    }

    // Method Description:
    // - Show a TextBox in the Header to allow the user to set a string
    //     to use as an override for the tab's text
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    void Tab::ActivateTabRenamer()
    {
        ASSERT_UI_THREAD();

        _headerControl.BeginRename();
        // Agentmaster (tab title fit): every way into a rename (double-click, the context menu's Rename Tab,
        // the renameTab action) comes through here, and the box is visible now — so the page can hold this
        // tab at the maximum tab width while the box is open, when the strip is in Equal width and this is
        // the selected tab (TerminalPage::_ApplyTabSizingToTab). The rename box is bounded by its tab since
        // TabHeaderControl.xaml's title row, so without the hold a crowded Equal strip would leave it only a
        // few characters of room. The header's RenameEnded handler (the constructor) raises the matching close.
        RenamerOpenChanged.raise();
    }

    // Method Description:
    // - Removes any event handlers set by the tab on the given pane's control.
    //   The pane's ID is the most stable identifier for a given control, because
    //   the control itself doesn't have a particular ID and its pointer is
    //   unstable since it is moved when panes split.
    // Arguments:
    // - paneId: The ID of the pane that contains the given content.
    // Return Value:
    // - <none>
    void Tab::_DetachEventHandlersFromContent(const uint32_t paneId)
    {
        auto it = _contentEvents.find(paneId);
        if (it != _contentEvents.end())
        {
            // revoke the event handlers by resetting the event struct
            // and remove it from the map
            _contentEvents.erase(paneId);
        }
    }

    // Method Description:
    // - Register any event handlers that we may need with the given TermControl.
    //   This should be called on each and every TermControl that we add to the tree
    //   of Panes in this tab. We'll add events too:
    //   * notify us when the control's title changed, so we can update our own
    //     title (if necessary)
    // Arguments:
    // - paneId: the ID of the pane that this control belongs to.
    // - control: the TermControl to add events to.
    // Return Value:
    // - <none>
    void Tab::_AttachEventHandlersToContent(const uint32_t paneId, const TerminalApp::IPaneContent& content)
    {
        auto weakThis{ get_weak() };
        auto dispatcher = DispatcherQueue::GetForCurrentThread();
        ContentEventTokens events{};

        auto throttledTitleChanged = std::make_shared<ThrottledFunc<>>(
            dispatcher,
            til::throttled_func_options{
                .delay = std::chrono::milliseconds{ 200 },
                .leading = true,
                .trailing = true,
            },
            [weakThis]() {
                if (const auto tab = weakThis.get())
                {
                    tab->UpdateTitle();
                }
            });

        events.TitleChanged = content.TitleChanged(
            winrt::auto_revoke,
            [func = std::move(throttledTitleChanged)](auto&&, auto&&) {
                func->Run();
            });

        auto throttledTaskbarProgressChanged = std::make_shared<ThrottledFunc<>>(
            dispatcher,
            til::throttled_func_options{
                .delay = std::chrono::milliseconds{ 200 },
                .trailing = true,
            },
            [weakThis]() {
                if (const auto tab = weakThis.get())
                {
                    tab->_UpdateProgressState();
                }
            });

        events.TaskbarProgressChanged = content.TaskbarProgressChanged(
            winrt::auto_revoke,
            [func = std::move(throttledTaskbarProgressChanged)](auto&&, auto&&) {
                func->Run();
            });

        events.TabColorChanged = content.TabColorChanged(
            winrt::auto_revoke,
            [dispatcher, weakThis](auto&&, auto&&) -> safe_void_coroutine {
                const auto weakThisCopy = weakThis;
                co_await wil::resume_foreground(dispatcher);
                if (auto tab{ weakThisCopy.get() })
                {
                    // The control's tabColor changed, but it is not necessarily the
                    // active control in this tab. We'll just recalculate the
                    // current color anyways.
                    tab->_RecalculateAndApplyTabColor();
                    tab->_tabStatus.TabColorIndicator(tab->GetTabColor().value_or(Windows::UI::Colors::Transparent()));
                }
            });

        events.ConnectionStateChanged = content.ConnectionStateChanged(
            winrt::auto_revoke,
            [dispatcher, weakThis](auto&&, auto&&) -> safe_void_coroutine {
                const auto weakThisCopy = weakThis;
                co_await wil::resume_foreground(dispatcher);
                if (auto tab{ weakThisCopy.get() })
                {
                    tab->_UpdateConnectionClosedState();
                }
            });

        events.ReadOnlyChanged = content.ReadOnlyChanged(
            winrt::auto_revoke,
            [dispatcher, weakThis](auto&&, auto&&) -> safe_void_coroutine {
                const auto weakThisCopy = weakThis;
                co_await wil::resume_foreground(dispatcher);
                if (auto tab{ weakThisCopy.get() })
                {
                    tab->_RecalculateAndApplyReadOnly();
                }
            });

        events.FocusRequested = content.FocusRequested(
            winrt::auto_revoke,
            [dispatcher, weakThis](TerminalApp::IPaneContent sender, auto) -> safe_void_coroutine {
                const auto weakThisCopy = weakThis;
                co_await wil::resume_foreground(dispatcher);
                if (const auto tab{ weakThisCopy.get() })
                {
                    if (tab->_focused())
                    {
                        sender.Focus(FocusState::Pointer);
                    }
                }
            });

        events.BellRequested = content.BellRequested(
            winrt::auto_revoke,
            [dispatcher, weakThis](TerminalApp::IPaneContent sender, auto bellArgs) -> safe_void_coroutine {
                const auto weakThisCopy = weakThis;
                co_await wil::resume_foreground(dispatcher);
                if (const auto tab{ weakThisCopy.get() })
                {
                    if (bellArgs.FlashTaskbar())
                    {
                        // If visual is set, we need to bubble this event all the way to app host to flash the taskbar
                        // In this part of the chain we bubble it from the hosting tab to the page
                        tab->TabRaiseVisualBell.raise();
                    }

                    // Send a desktop toast notification if requested, but only if
                    // the pane isn't already in the belled state. This prevents
                    // sending repeated toasts for repeated BEL characters.
                    if (bellArgs.SendNotification() && !tab->_tabStatus.BellIndicator())
                    {
                        tab->TabToastNotificationRequested.raise(tab->Title(), L"", sender);
                    }

                    // Show the bell indicator in the tab header
                    tab->ShowBellIndicator(true);

                    // If this tab is focused, activate the bell indicator timer, which will
                    // remove the bell indicator once it fires
                    // (otherwise, the indicator is removed when the tab gets focus)
                    if (tab->_focusState != WUX::FocusState::Unfocused)
                    {
                        tab->ActivateBellIndicatorTimer();
                    }
                }
            });

        if (const auto& terminal{ content.try_as<TerminalApp::TerminalPaneContent>() })
        {
            events.RestartTerminalRequested = terminal.RestartTerminalRequested(winrt::auto_revoke, { get_weak(), &Tab::_bubbleRestartTerminalRequested });
        }

        events.NotificationRequested = content.NotificationRequested(
            winrt::auto_revoke,
            [dispatcher, weakThis](TerminalApp::IPaneContent sender, auto notifArgs) -> safe_void_coroutine {
                const auto weakThisCopy = weakThis;
                co_await wil::resume_foreground(dispatcher);
                if (const auto tab{ weakThisCopy.get() })
                {
                    const auto title = notifArgs.Title().empty() ? tab->Title() : notifArgs.Title();
                    tab->TabToastNotificationRequested.raise(title, notifArgs.Body(), sender);
                }
            });

        if (_tabStatus.IsInputBroadcastActive())
        {
            if (const auto& termContent{ content.try_as<TerminalApp::TerminalPaneContent>() })
            {
                _addBroadcastHandlers(termContent.GetTermControl(), events);
            }
        }

        _contentEvents[paneId] = std::move(events);
    }

    // Method Description:
    // - Get the combined taskbar state for the tab. This is the combination of
    //   all the states of all our panes. Taskbar states are given a priority
    //   based on the rules in:
    //   https://docs.microsoft.com/en-us/windows/win32/api/shobjidl_core/nf-shobjidl_core-itaskbarlist3-setprogressstate
    //   under "How the Taskbar Button Chooses the Progress Indicator for a
    //   Group"
    // Arguments:
    // - <none>
    // Return Value:
    // - A TaskbarState object representing the combined taskbar state and
    //   progress percentage of all our panes.
    winrt::TerminalApp::TaskbarState Tab::GetCombinedTaskbarState() const
    {
        ASSERT_UI_THREAD();

        std::vector<winrt::TerminalApp::TaskbarState> states;
        if (_rootPane)
        {
            _rootPane->CollectTaskbarStates(states);
        }
        return states.empty() ? winrt::make<winrt::TerminalApp::implementation::TaskbarState>() :
                                *std::min_element(states.begin(), states.end(), TerminalApp::implementation::TaskbarState::ComparePriority);
    }

    // Method Description:
    // - This should be called on the UI thread. If you don't, then it might
    //   silently do nothing.
    // - Update our TabStatus to reflect the progress state of the currently
    //   active pane.
    // - This is called every time _any_ control's progress state changes,
    //   regardless of if that control is the active one or not. This is simpler
    //   then re-attaching this handler to the active control each time it
    //   changes.
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    void Tab::_UpdateProgressState()
    {
        const auto state{ GetCombinedTaskbarState() };

        const auto taskbarState = state.State();
        // The progress of the control changed, but not necessarily the progress of the tab.
        // Set the tab's progress ring to the active pane's progress
        if (taskbarState > 0)
        {
            if (taskbarState == 3)
            {
                // 3 is the indeterminate state, set the progress ring as such
                _tabStatus.IsProgressRingIndeterminate(true);
            }
            else
            {
                // any non-indeterminate state has a value, set the progress ring as such
                _tabStatus.IsProgressRingIndeterminate(false);

                const auto progressValue = gsl::narrow<uint32_t>(state.Progress());
                _tabStatus.ProgressValue(progressValue);
            }
            // Hide the tab icon (the progress ring is placed over it)
            HideIcon(true);
            _tabStatus.IsProgressRingActive(true);
        }
        else
        {
            // Show the tab icon
            HideIcon(false);
            _tabStatus.IsProgressRingActive(false);
        }

        // fire an event signaling that our taskbar progress changed.
        TaskbarProgressChanged.raise(nullptr, nullptr);
    }

    // Method Description:
    // - Set an indicator on the tab if any pane is in a closed connection state.
    // - Show/hide the Restart Session context menu entry depending on active pane's state.
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    void Tab::_UpdateConnectionClosedState()
    {
        ASSERT_UI_THREAD();

        if (_rootPane)
        {
            const bool isClosed = _rootPane->WalkTree([&](const auto& p) {
                return p->IsConnectionClosed();
            });

            _tabStatus.IsConnectionClosed(isClosed);
        }
    }

    void Tab::_RestartActivePaneConnection()
    {
        ActionAndArgs restartConnection{ ShortcutAction::RestartConnection, nullptr };
        _dispatch.DoAction(*this, restartConnection);
    }

    // Method Description:
    // - Mark the given pane as the active pane in this tab. All other panes
    //   will be marked as inactive. We'll also update our own UI state to
    //   reflect this newly active pane.
    // Arguments:
    // - pane: a Pane to mark as active.
    // Return Value:
    // - <none>
    void Tab::_UpdateActivePane(std::shared_ptr<Pane> pane)
    {
        // Clear the active state of the entire tree, and mark only the pane as active.
        _rootPane->ClearActive();
        _activePane = pane;
        _activePane->SetActive();

        // Update our own title text to match the newly-active pane.
        UpdateTitle();
        _UpdateProgressState();
        _UpdateConnectionClosedState();

        // We need to move the pane to the top of our mru list
        // If its already somewhere in the list, remove it first
        if (const auto paneId = pane->Id())
        {
            for (auto i = _mruPanes.begin(); i != _mruPanes.end(); ++i)
            {
                if (*i == paneId.value())
                {
                    _mruPanes.erase(i);
                    break;
                }
            }
            _mruPanes.insert(_mruPanes.begin(), paneId.value());
        }

        if (_rootPane->GetLeafPaneCount() == 1)
        {
            if (_closePaneMenuItem) // Agentmaster (item 4, stage 3): NULL before the menu's first open; EnsureContextMenu sets it then
            {
                _closePaneMenuItem.Visibility(WUX::Visibility::Collapsed);
            }
        }

        _RecalculateAndApplyReadOnly();

        // Raise our own ActivePaneChanged event.
        ActivePaneChanged.raise(*this, nullptr);

        // If the new active pane is a terminal, tell other interested panes
        // what the new active pane is.
        const auto content{ pane->GetContent() };
        if (const auto termContent{ content.try_as<winrt::TerminalApp::TerminalPaneContent>() })
        {
            const auto& termControl{ termContent.GetTermControl() };
            _rootPane->WalkTree([termControl](const auto& p) {
                if (const auto& taskPane{ p->GetContent().try_as<SnippetsPaneContent>() })
                {
                    taskPane.SetLastActiveControl(termControl);
                }
                else if (const auto& taskPane{ p->GetContent().try_as<MarkdownPaneContent>() })
                {
                    taskPane.SetLastActiveControl(termControl);
                }
            });
        }

        _UpdateMenuItemStates();
    }

    void Tab::_UpdateMenuItemStates()
    {
        // Agentmaster (PRESSURE_POINTS.md item 4, stage 3): no lines before the menu's first open; EnsureContextMenu runs
        // this right after the build.
        if (!_contextMenuBuilt)
        {
            return;
        }
        // Terminal-specific menu items
        const auto content = _activePane ? _activePane->GetContent() : nullptr;
        const auto isTerm = content && content.try_as<winrt::TerminalApp::TerminalPaneContent>() != nullptr;
        _duplicateTabMenuItem.IsEnabled(isTerm);
        _exportTabMenuItem.IsEnabled(isTerm);
        _findMenuItem.IsEnabled(isTerm);
        _restartConnectionMenuItem.IsEnabled(isTerm);
        _newSessionHereMenuItem.IsEnabled(isTerm); // Agentmaster: only meaningful for a terminal tab (a cwd to spawn in)

        // Snippets Pane can technically be split
        _splitTabMenuItem.IsEnabled(isTerm || (content && content.try_as<winrt::TerminalApp::SnippetsPaneContent>() != nullptr));
    }

    // Method Description:
    // - Add an event handler to this pane's GotFocus event. When that pane gains
    //   focus, we'll mark it as the new active pane. We'll also query the title of
    //   that pane when it's focused to set our own text, and finally, we'll trigger
    //   our own ActivePaneChanged event.
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    void Tab::_AttachEventHandlersToPane(std::shared_ptr<Pane> pane)
    {
        auto weakThis{ get_weak() };
        std::weak_ptr<Pane> weakPane{ pane };

        auto gotFocusToken = pane->GotFocus([weakThis](std::shared_ptr<Pane> sender, WUX::FocusState focus) {
            // Do nothing if the Tab's lifetime is expired or pane isn't new.
            auto tab{ weakThis.get() };

            if (tab)
            {
                if (sender != tab->_activePane)
                {
                    auto senderIsChild = tab->_activePane->_HasChild(sender);

                    // Only move focus if we the program moved focus, or the
                    // user moved with their mouse. This is a problem because a
                    // pane isn't a control itself, and if we have the parent
                    // focused we are fine if the terminal control is focused,
                    // but we don't want to update the active pane.
                    if (!senderIsChild ||
                        (focus == WUX::FocusState::Programmatic && tab->_changingActivePane) ||
                        focus == WUX::FocusState::Pointer)
                    {
                        tab->_UpdateActivePane(sender);
                        tab->_RecalculateAndApplyTabColor();
                    }
                }
                tab->_focusState = WUX::FocusState::Programmatic;
                // This tab has gained focus, remove the bell indicator if it is active
                if (tab->_tabStatus.BellIndicator())
                {
                    tab->ShowBellIndicator(false);
                }
            }
        });

        auto lostFocusToken = pane->LostFocus([weakThis](std::shared_ptr<Pane> /*sender*/) {
            // Do nothing if the Tab's lifetime is expired or pane isn't new.
            auto tab{ weakThis.get() };

            if (tab)
            {
                // update this tab's focus state
                tab->_focusState = WUX::FocusState::Unfocused;
            }
        });

        // Add a Closed event handler to the Pane. If the pane closes out from
        // underneath us, and it's zoomed, we want to be able to make sure to
        // update our state accordingly to un-zoom that pane. See GH#7252.
        auto closedToken = pane->Closed([weakThis, weakPane](auto&& /*s*/, auto&& /*e*/) {
            if (auto tab{ weakThis.get() })
            {
                if (tab->_zoomedPane)
                {
                    tab->Content(tab->_rootPane->GetRootElement());
                    tab->ExitZoom();
                }

                if (auto pane = weakPane.lock())
                {
                    // When a parent pane is selected, but one of its children
                    // close out under it we still need to update title/focus information
                    // but the GotFocus handler will rightly see that the _activePane
                    // did not actually change. Triggering
                    if (pane != tab->_activePane && !tab->_activePane->_IsLeaf())
                    {
                        tab->_UpdateActivePane(tab->_activePane);
                    }

                    for (auto i = tab->_mruPanes.begin(); i != tab->_mruPanes.end(); ++i)
                    {
                        if (*i == pane->Id())
                        {
                            tab->_mruPanes.erase(i);
                            break;
                        }
                    }
                }
            }
        });

        // box the event token so that we can give a reference to it in the
        // event handler.
        auto detachedToken = std::make_shared<winrt::event_token>();
        // Add a Detached event handler to the Pane to clean up tab state
        // and other event handlers when a pane is removed from this tab.
        *detachedToken = pane->Detached([weakThis, weakPane, gotFocusToken, lostFocusToken, closedToken, detachedToken](std::shared_ptr<Pane> /*sender*/) {
            // Make sure we do this at most once
            if (auto pane{ weakPane.lock() })
            {
                pane->Detached(*detachedToken);
                pane->GotFocus(gotFocusToken);
                pane->LostFocus(lostFocusToken);
                pane->Closed(closedToken);

                if (auto tab{ weakThis.get() })
                {
                    tab->_DetachEventHandlersFromContent(pane->Id().value());

                    for (auto i = tab->_mruPanes.begin(); i != tab->_mruPanes.end(); ++i)
                    {
                        if (*i == pane->Id())
                        {
                            tab->_mruPanes.erase(i);
                            break;
                        }
                    }
                }
            }
        });
    }

    void Tab::_AppendMoveMenuItems(winrt::Windows::UI::Xaml::Controls::MenuFlyout flyout)
    {
        auto weakThis{ get_weak() };

        // Move to new window
        {
            Controls::FontIcon moveTabToNewWindowTabSymbol;
            moveTabToNewWindowTabSymbol.FontFamily(Media::FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
            moveTabToNewWindowTabSymbol.Glyph(L"\xE8A7");

            _moveToNewWindowMenuItem.Click([weakThis](auto&&, auto&&) {
                if (auto tab{ weakThis.get() })
                {
                    MoveTabArgs args{ L"new", MoveTabDirection::Forward };
                    ActionAndArgs actionAndArgs{ ShortcutAction::MoveTab, args };
                    tab->_dispatch.DoAction(*tab, actionAndArgs);
                }
            });
            _moveToNewWindowMenuItem.Text(RS_(L"MoveTabToNewWindowText"));
            _moveToNewWindowMenuItem.Icon(moveTabToNewWindowTabSymbol);

            const auto moveTabToNewWindowToolTip = RS_(L"MoveTabToNewWindowToolTip");
            WUX::Controls::ToolTipService::SetToolTip(_moveToNewWindowMenuItem, box_value(moveTabToNewWindowToolTip));
            Automation::AutomationProperties::SetHelpText(_moveToNewWindowMenuItem, moveTabToNewWindowToolTip);
        }

        // Move left
        {
            _moveLeftMenuItem.Click([weakThis](auto&&, auto&&) {
                if (auto tab{ weakThis.get() })
                {
                    MoveTabArgs args{ hstring{}, MoveTabDirection::Backward };
                    ActionAndArgs actionAndArgs{ ShortcutAction::MoveTab, args };
                    tab->_dispatch.DoAction(*tab, actionAndArgs);
                }
            });
            _moveLeftMenuItem.Text(RS_(L"TabMoveLeft"));
        }

        // Move right
        {
            _moveRightMenuItem.Click([weakThis](auto&&, auto&&) {
                if (auto tab{ weakThis.get() })
                {
                    MoveTabArgs args{ hstring{}, MoveTabDirection::Forward };
                    ActionAndArgs actionAndArgs{ ShortcutAction::MoveTab, args };
                    tab->_dispatch.DoAction(*tab, actionAndArgs);
                }
            });
            _moveRightMenuItem.Text(RS_(L"TabMoveRight"));
        }

        // Move to start (Agentmaster). The page computes the target slot (index 0 — no tab is pinned
        // there any more), so this only raises the request.
        {
            _moveToStartMenuItem.Click([weakThis](auto&&, auto&&) {
                if (auto tab{ weakThis.get() })
                {
                    tab->MoveTabToStartRequested.raise();
                }
            });
            _moveToStartMenuItem.Text(RS_(L"TabMoveToStart"));
        }

        // Move to end (Agentmaster).
        {
            _moveToEndMenuItem.Click([weakThis](auto&&, auto&&) {
                if (auto tab{ weakThis.get() })
                {
                    tab->MoveTabToEndRequested.raise();
                }
            });
            _moveToEndMenuItem.Text(RS_(L"TabMoveToEnd"));
        }

        // Create a sub-menu for our extended move tab items.
        // Agentmaster: a member (not a local) — promoted for the old pinned Manager tab's graying,
        // which is gone with that tab (see Tab.h).
        Controls::FontIcon moveSubMenuSymbol; // Agentmaster: a glyph on the "Move tab" submenu header
        moveSubMenuSymbol.FontFamily(Media::FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
        moveSubMenuSymbol.Glyph(L"\xE7C2"); // Move
        _moveSubMenu.Text(RS_(L"TabMoveSubMenu"));
        _moveSubMenu.Icon(moveSubMenuSymbol);
        _moveSubMenu.Items().Append(_moveToNewWindowMenuItem);
        _moveSubMenu.Items().Append(_moveRightMenuItem);
        _moveSubMenu.Items().Append(_moveLeftMenuItem);
        _moveSubMenu.Items().Append(_moveToStartMenuItem); // Agentmaster
        _moveSubMenu.Items().Append(_moveToEndMenuItem); // Agentmaster
        flyout.Items().Append(_moveSubMenu);
    }

    // Agentmaster (deactivate): append the "Deactivate ▸" submenu — the inverse of "Activate Tab"
    // (eager-init) and the non-destructive sibling of "Close ▸", appended directly ABOVE it so the two
    // verb submenus read as a pair: PARK it vs END it. Deactivating returns a managed session tab to
    // the DORMANT waiting-for-focus state a freshly reopened window's tabs sit in: its claude(/codex)
    // is shut down, the tab keeps its place/title/color/queue/autorunner, and the conversation resumes
    // the moment the tab is focused or activated. Built COLLAPSED — the page shows it at flyout-open
    // only for a managed, NON-adopted session tab (SetAgentDeactivateState); each item raises
    // DeactivateTabsRequested with its scope and the page does the work (_DeactivateTabsFromMenu).
    // The items mirror the "Close ▸" submenu's scopes one for one, in the same order: this tab · tabs to
    // the left · tabs to the right · other tabs · of same folder · other of same folder · all tabs — and
    // then the two filters by session STATE that have no Close twin: "Deactivate All Idle Tabs"
    // (2026-10-24) and "Deactivate All Waiting-for-you" (2026-11-04). The scope codes are Tab.h's
    // kDeactivateScope* constants — the menu <-> page contract.
    //   flyout — the tab's context menu; the submenu is appended at its current end, so the caller's
    //            call order decides where it sits (directly above "Close ▸").
    // Returns nothing. Throws the WinRT errors of the XAML calls (winrt::hresult_error); it is called once
    // per tab, while the context menu is built. Each click handler holds the tab weakly, so a menu item
    // that outlives its tab does nothing.
    void Tab::_AppendDeactivateMenuItems(winrt::Windows::UI::Xaml::Controls::MenuFlyout flyout)
    {
        auto weakThis{ get_weak() };

        // Deactivate Tab (this one). Grayed while the session is already dormant
        // (SetAgentDeactivateState) — there is nothing running to stop; "Activate Tab" is the
        // offered verb then.
        _deactivateTabMenuItem.Click([weakThis](auto&&, auto&&) {
            if (auto tab{ weakThis.get() })
            {
                tab->DeactivateTabsRequested.raise(kDeactivateScopeThisTab);
            }
        });
        _deactivateTabMenuItem.Text(L"Deactivate Tab");
        WUX::Controls::ToolTipService::SetToolTip(_deactivateTabMenuItem, box_value(winrt::hstring{ L"Shut this session's agent down but KEEP the tab exactly where it is \x2014 blank and waiting, like a freshly reopened window's tab. Focusing or activating the tab resumes the conversation. Nothing is closed or deleted." }));

        // Tabs to the Left — every managed session tab LEFT of this one in this window (this tab and
        // the tabs to its right keep running): the deactivate twin of "Close tabs to the left". Grayed on
        // the left-most tab (_EnableMenuItems), where there is no tab to park.
        _deactivateTabsBeforeMenuItem.Click([weakThis](auto&&, auto&&) {
            if (auto tab{ weakThis.get() })
            {
                tab->DeactivateTabsRequested.raise(kDeactivateScopeTabsBefore);
            }
        });
        _deactivateTabsBeforeMenuItem.Text(L"Tabs to the Left");
        WUX::Controls::ToolTipService::SetToolTip(_deactivateTabsBeforeMenuItem, box_value(winrt::hstring{ L"Deactivate every managed session tab to the LEFT of this one in this window \x2014 this tab and the tabs to its right keep running. Each parked tab resumes its conversation when you focus or activate it." }));

        // Tabs to the Right — the mirror of the item above: every managed session tab RIGHT of this one
        // in this window (the twin of "Close tabs to the right"). Grayed on the right-most tab.
        _deactivateTabsAfterMenuItem.Click([weakThis](auto&&, auto&&) {
            if (auto tab{ weakThis.get() })
            {
                tab->DeactivateTabsRequested.raise(kDeactivateScopeTabsAfter);
            }
        });
        _deactivateTabsAfterMenuItem.Text(L"Tabs to the Right");
        WUX::Controls::ToolTipService::SetToolTip(_deactivateTabsAfterMenuItem, box_value(winrt::hstring{ L"Deactivate every managed session tab to the RIGHT of this one in this window \x2014 this tab and the tabs to its left keep running. Each parked tab resumes its conversation when you focus or activate it." }));

        // Other Tabs — every OTHER managed session tab in this window (this one keeps running): the
        // deactivate twin of "Close other tabs", for quiescing the background fleet in one gesture.
        _deactivateOtherTabsMenuItem.Click([weakThis](auto&&, auto&&) {
            if (auto tab{ weakThis.get() })
            {
                tab->DeactivateTabsRequested.raise(kDeactivateScopeOtherTabs);
            }
        });
        _deactivateOtherTabsMenuItem.Text(L"Other Tabs");
        WUX::Controls::ToolTipService::SetToolTip(_deactivateOtherTabsMenuItem, box_value(winrt::hstring{ L"Deactivate every OTHER managed session tab in this window \x2014 this one keeps running. Each parked tab resumes its conversation when you focus or activate it." }));

        // Of Same Folder / Other of Same Folder — the folder-scoped twins of "Other Tabs", keyed on the
        // SESSION's effective work dir (inferred -> cwd) and CROSS-WINDOW, exactly like "Close ▸ Of Same
        // Folder": they park every live managed session sharing this tab's session's folder (incl. / excl.
        // this one), wherever its tab lives. Unlike their Close twins they ask NOTHING first — no Deactivate
        // scope confirms, because a park ends no conversation — so the tooltip is the only warning that
        // other windows are reached. No Visibility flip of their own: the whole submenu is already shown
        // only for a managed session tab, the one place a folder exists to match.
        _deactivateSessionsOfSameFolderMenuItem.Click([weakThis](auto&&, auto&&) {
            if (auto tab{ weakThis.get() })
            {
                tab->DeactivateTabsRequested.raise(kDeactivateScopeSameFolder);
            }
        });
        _deactivateSessionsOfSameFolderMenuItem.Text(L"Of Same Folder");
        WUX::Controls::ToolTipService::SetToolTip(_deactivateSessionsOfSameFolderMenuItem, box_value(winrt::hstring{ L"Deactivate every open session whose working directory is the same as this one, this one included \x2014 in EVERY window, without asking first. Nothing is closed or deleted: each parked tab resumes its conversation when you focus or activate it." }));

        _deactivateOtherSessionsOfSameFolderMenuItem.Click([weakThis](auto&&, auto&&) {
            if (auto tab{ weakThis.get() })
            {
                tab->DeactivateTabsRequested.raise(kDeactivateScopeOtherSameFolder);
            }
        });
        _deactivateOtherSessionsOfSameFolderMenuItem.Text(L"Other of Same Folder");
        WUX::Controls::ToolTipService::SetToolTip(_deactivateOtherSessionsOfSameFolderMenuItem, box_value(winrt::hstring{ L"Deactivate every OTHER open session whose working directory is the same as this one \x2014 in EVERY window, without asking first. This session keeps running. Each parked tab resumes its conversation when you focus or activate it." }));

        // All Tabs — every managed session tab in this window, this one included: the strip then
        // reads exactly as if the app had just opened (every session dormant, waiting for a
        // focus/activate; you land on the Agent Manager page).
        _deactivateAllTabsMenuItem.Click([weakThis](auto&&, auto&&) {
            if (auto tab{ weakThis.get() })
            {
                tab->DeactivateTabsRequested.raise(kDeactivateScopeAllTabs);
            }
        });
        _deactivateAllTabsMenuItem.Text(L"All Tabs");
        WUX::Controls::ToolTipService::SetToolTip(_deactivateAllTabsMenuItem, box_value(winrt::hstring{ L"Deactivate EVERY managed session tab in this window \x2014 as if the app had just opened: all tabs parked dormant, each resuming when focused or activated. You land on the Agent Manager." }));

        // Deactivate All Idle Tabs (2026-10-24, the user's "Add to all menus 'Deactivate All Idle Tabs' under
        // Deactivate") — every tab of this window whose session is IDLE (the gray dot), wherever it sits in the
        // strip, this one included when it is idle. A Running / Waiting-for-you / Needs-approval / Error / Done
        // session keeps running, so the item parks what nobody is using without cutting a turn off, hiding an
        // answer not read yet, or dropping a question. When OTHER windows hold idle tabs too, the page first asks
        // "This window / All windows" (TerminalPage::_DeactivateStateTabsAsking, the user's request the same day) —
        // the one Deactivate scope that can ask; with idle tabs here only it parks them at once. Grayed while no
        // window holds a tab it would park (SetAgentDeactivateIdleEnabled, decided by the page at flyout-open):
        // unlike the strip items above, this gate needs session states, which only the page knows.
        _deactivateIdleTabsMenuItem.Click([weakThis](auto&&, auto&&) {
            if (auto tab{ weakThis.get() })
            {
                tab->DeactivateTabsRequested.raise(kDeactivateScopeIdleTabs);
            }
        });
        _deactivateIdleTabsMenuItem.Text(L"Deactivate All Idle Tabs");
        WUX::Controls::ToolTipService::SetToolTip(_deactivateIdleTabsMenuItem, box_value(winrt::hstring{ L"Deactivate every session tab whose session is Idle (the gray dot) \x2014 sessions that are running, waiting for you, need approval, show an error or are done keep running. When other windows hold idle tabs too, you are asked whether to park this window's or every window's. Each parked tab resumes its conversation when you focus or activate it." }));

        // Deactivate All Waiting-for-you (2026-11-04, the user's "In menu items with 'Deactivate' ->, I want Deactivate
        // All Waiting-for-you") — the idle item's twin for the sessions WAITING FOR YOU (the goldenrod dot: the turn is
        // done and the session waits for the user's next message), wherever they sit in the strip, this one included when
        // it waits. Such a session runs nothing, so the park cuts no turn off; and a parked tab KEEPS its Waiting-for-you
        // state (the park's RestoredSessionState preserves it), so its dot, its unread ring and its Telegram topic stay —
        // nothing the user has not read yet is marked read. Running / Needs-approval / Error / Idle / Done sessions keep
        // running. A prompt queued for a parked tab waits until the tab is woken (the runner never sends into a dormant
        // tab), which the tooltip says. It asks "This window / All windows" exactly like the idle item when other windows
        // hold such tabs too (TerminalPage::_DeactivateStateTabsAsking), and is grayed the same way while no window holds
        // one it would park (SetAgentDeactivateWaitingEnabled, decided by the page at flyout-open).
        _deactivateWaitingTabsMenuItem.Click([weakThis](auto&&, auto&&) {
            if (auto tab{ weakThis.get() })
            {
                tab->DeactivateTabsRequested.raise(kDeactivateScopeWaitingTabs);
            }
        });
        _deactivateWaitingTabsMenuItem.Text(L"Deactivate All Waiting-for-you");
        WUX::Controls::ToolTipService::SetToolTip(_deactivateWaitingTabsMenuItem, box_value(winrt::hstring{ L"Deactivate every session tab whose session is Waiting-for-you (the goldenrod dot: its turn is done and it waits for your next message) \x2014 sessions that are running, need approval, show an error, are idle or are done keep running. A parked tab stays Waiting-for-you (its dot and unread ring stay), a prompt queued for it waits until you wake it, and focusing or activating it resumes the conversation. When other windows hold Waiting-for-you tabs too, you are asked whether to park this window's or every window's." }));

        // The submenu header. Moon glyph (QuietHours) — "asleep, waiting": deactivation is dormancy,
        // not an ending (that is Close's X). Kept as a member so the page can show/hide it
        // (SetAgentDeactivateState).
        Controls::FontIcon deactivateSymbol;
        deactivateSymbol.FontFamily(Media::FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
        deactivateSymbol.Glyph(L"\xE708"); // QuietHours (moon)
        _deactivateSubMenu.Text(L"Deactivate");
        _deactivateSubMenu.Icon(deactivateSymbol);
        _deactivateSubMenu.Visibility(WUX::Visibility::Collapsed); // shown only for a managed, non-adopted session tab (page-driven)
        // Agentmaster (2026-11-14): the tip leads with the line's own click (wired below); a dormant tab's click does nothing,
        // like its grayed "Deactivate Tab", which the parenthesis says.
        WUX::Controls::ToolTipService::SetToolTip(_deactivateSubMenu, box_value(winrt::hstring{ L"Click: park THIS tab now (the same as Deactivate Tab; a running turn is cut off; nothing happens for a tab that is already parked). Rest on the line, or press \x2192, for the other tabs: park session tabs in the dormant waiting-for-focus state a freshly reopened window's tabs sit in \x2014 the agent process shuts down, the tab stays where it is, and focusing or activating it resumes the conversation" }));
        // The "Close ▸" submenu's order, so the two submenus read alike: this tab first, then left,
        // right, other, the two folder scopes, and the whole window last — followed by the two state
        // filters, which have no Close twin: Idle, then Waiting-for-you (the order they were added in, so
        // the idle item keeps its place for the hand that knows it).
        _deactivateSubMenu.Items().Append(_deactivateTabMenuItem);
        _deactivateSubMenu.Items().Append(_deactivateTabsBeforeMenuItem);
        _deactivateSubMenu.Items().Append(_deactivateTabsAfterMenuItem);
        _deactivateSubMenu.Items().Append(_deactivateOtherTabsMenuItem);
        _deactivateSubMenu.Items().Append(_deactivateSessionsOfSameFolderMenuItem); // folder-scoped, cross-window
        _deactivateSubMenu.Items().Append(_deactivateOtherSessionsOfSameFolderMenuItem); // the same folder batch minus this session
        _deactivateSubMenu.Items().Append(_deactivateAllTabsMenuItem);
        _deactivateSubMenu.Items().Append(_deactivateIdleTabsMenuItem); // the window's Idle sessions only (2026-10-24)
        _deactivateSubMenu.Items().Append(_deactivateWaitingTabsMenuItem); // the window's Waiting-for-you sessions only (2026-11-04)
        flyout.Items().Append(_deactivateSubMenu);

        // Agentmaster (2026-11-14 — the user's "Deactivate-> should be clickable and not only open menu. same as deactivate
        // this tab", in every menu by their pick "Everywhere, tab strip too", parking at once by their pick "Park at once"): a
        // mouse or pen CLICK on the "Deactivate" line itself parks THIS tab — the very action of its "Deactivate Tab" item
        // (kDeactivateScopeThisTab -> the page's _DeactivateTabsFromMenu), so a running turn is cut off exactly as that item
        // cuts it. ⚠ A MenuFlyoutSubItem raises no Click: AgentWireSubmenuHeaderClick (AgentMenuHeaderClick.h, shared with the
        // session menu's Deactivate ▸ and the Filter menu's Folder line) arms on the line's own left press and clicks on the
        // release over it, hiding this menu; resting on the line, the keyboard and a finger's tap still open the submenu.
        //   - canClick: "Deactivate Tab" is enabled — read at each PRESS, because the page grays it at every open while this
        //     tab's session is already dormant (SetAgentDeactivateState): then there is nothing to stop, and the line stays a
        //     plain submenu.
        //   - the raise waits one dispatcher tick: the page swaps the tab's content, which must not happen inside the release's
        //     input handler (the session menu's items defer for the same reason). Contained: an exception escaping a
        //     dispatcher callback would end the process for a menu click (Rule #18: logged, nothing parks).
        // Both functions hold the tab weakly, so a menu that outlives its tab does nothing.
        AgentWireSubmenuHeaderClick(
            _deactivateSubMenu,
            flyout,
            [weakThis]() {
                const auto tab{ weakThis.get() };
                return tab && tab->_deactivateTabMenuItem.IsEnabled();
            },
            [weakThis]() {
                const auto raise = [weakThis]() {
                    try
                    {
                        if (const auto tab{ weakThis.get() })
                        {
                            tab->DeactivateTabsRequested.raise(kDeactivateScopeThisTab);
                        }
                    }
                    catch (...)
                    {
                        ::Agentmaster::AgentLogCaughtException(L"tab menu: the Deactivate line's click");
                    }
                };
                // No dispatcher (the window is tearing down) or a refused hop: nothing parks — the tab is going away anyway.
                if (const auto dispatcher = DispatcherQueue::GetForCurrentThread(); !dispatcher || !dispatcher.TryEnqueue(raise))
                {
                    ::Agentmaster::LogNav(L"tab menu: the Deactivate line's click was dropped (no dispatcher to defer it)");
                }
            },
            L"tab menu: the Deactivate line");
    }

    // Method Description:
    // - Append the close menu items to the context menu flyout
    // Arguments:
    // - flyout - the menu flyout to which the close items must be appended
    // Return Value:
    // - the sub-item that we use for all the nested "close" entries. This
    //   enables subclasses to add their own entries to this menu.
    winrt::Windows::UI::Xaml::Controls::MenuFlyoutSubItem Tab::_AppendCloseMenuItems(winrt::Windows::UI::Xaml::Controls::MenuFlyout flyout)
    {
        auto weakThis{ get_weak() };

        // Close tabs before (Agentmaster: the left-hand twin of "Close tabs to the right").
        // Upstream only ships "close tabs after"; this adds the mirror. It raises an Agentmaster
        // event (like "New Session Here" / "Move to start") rather than dispatching a ShortcutAction,
        // because there is no CloseTabsBefore action to bind — the page closes [0, index) directly.
        // Inserted FIRST so the submenu reads left-to-right.
        _closeTabsBeforeMenuItem.Click([weakThis](auto&&, auto&&) {
            if (auto tab{ weakThis.get() })
            {
                tab->CloseTabsBeforeRequested.raise();
            }
        });
        _closeTabsBeforeMenuItem.Text(RS_(L"TabCloseBefore"));
        const auto closeTabsBeforeToolTip = RS_(L"TabCloseBeforeToolTip");

        WUX::Controls::ToolTipService::SetToolTip(_closeTabsBeforeMenuItem, box_value(closeTabsBeforeToolTip));
        Automation::AutomationProperties::SetHelpText(_closeTabsBeforeMenuItem, closeTabsBeforeToolTip);

        // Close tabs after
        _closeTabsAfterMenuItem.Click([weakThis](auto&&, auto&&) {
            if (auto tab{ weakThis.get() })
            {
                CloseTabsAfterArgs args{ tab->_TabViewIndex };
                ActionAndArgs closeTabsAfter{ ShortcutAction::CloseTabsAfter, args };
                tab->_dispatch.DoAction(*tab, closeTabsAfter);
            }
        });
        _closeTabsAfterMenuItem.Text(RS_(L"TabCloseAfter"));
        const auto closeTabsAfterToolTip = RS_(L"TabCloseAfterToolTip");

        WUX::Controls::ToolTipService::SetToolTip(_closeTabsAfterMenuItem, box_value(closeTabsAfterToolTip));
        Automation::AutomationProperties::SetHelpText(_closeTabsAfterMenuItem, closeTabsAfterToolTip);

        // Close other tabs
        _closeOtherTabsMenuItem.Click([weakThis](auto&&, auto&&) {
            if (auto tab{ weakThis.get() })
            {
                CloseOtherTabsArgs args{ tab->_TabViewIndex };
                ActionAndArgs closeOtherTabs{ ShortcutAction::CloseOtherTabs, args };
                tab->_dispatch.DoAction(*tab, closeOtherTabs);
            }
        });
        _closeOtherTabsMenuItem.Text(RS_(L"TabCloseOther"));
        const auto closeOtherTabsToolTip = RS_(L"TabCloseOtherToolTip");

        WUX::Controls::ToolTipService::SetToolTip(_closeOtherTabsMenuItem, box_value(closeOtherTabsToolTip));
        Automation::AutomationProperties::SetHelpText(_closeOtherTabsMenuItem, closeOtherTabsToolTip);

        // Close all tabs (Agentmaster) — the whole-window twin of "Close other tabs": closes EVERY tab
        // (this one included); the window then stays on its Agent Manager page. Raises an Agentmaster
        // event; the page snapshots all tabs and routes them through the SAME _RemoveTabs chokepoint as
        // "Close tabs to the left/right" (aggregate confirm + per-session archive bookkeeping).
        _closeAllTabsMenuItem.Click([weakThis](auto&&, auto&&) {
            if (auto tab{ weakThis.get() })
            {
                tab->CloseAllTabsRequested.raise();
            }
        });
        _closeAllTabsMenuItem.Text(RS_(L"TabCloseAll"));
        const auto closeAllTabsToolTip = RS_(L"TabCloseAllToolTip");

        WUX::Controls::ToolTipService::SetToolTip(_closeAllTabsMenuItem, box_value(closeAllTabsToolTip));
        Automation::AutomationProperties::SetHelpText(_closeAllTabsMenuItem, closeAllTabsToolTip);

        // ★ Favorite & close all tabs (Agentmaster, FAVORITES.md) — star every managed session in the
        // window, then close every tab: the batch twin of the single tab's "★ Favorite & Close" (a
        // one-gesture "keep all of these + close"). Built COLLAPSED; the page shows it at flyout-open only
        // when the window hosts >=1 managed session (SetFavoriteAndCloseAllVisible) — there is nothing to
        // favorite otherwise. Raises FavoriteAndCloseAllTabsRequested; the page routes through _RemoveTabs
        // with forceFavorite so the star disposition is pre-committed (a 2-button confirm, no re-offer).
        _favoriteAndCloseAllTabsMenuItem.Click([weakThis](auto&&, auto&&) {
            if (auto tab{ weakThis.get() })
            {
                tab->FavoriteAndCloseAllTabsRequested.raise();
            }
        });
        _favoriteAndCloseAllTabsMenuItem.Text(L"\x2605 Favorite & close all tabs"); // ★ (star matches the close-confirm's "★ Favorite & Close All")
        _favoriteAndCloseAllTabsMenuItem.Visibility(WUX::Visibility::Collapsed); // shown only when the window hosts a managed session (page-driven)
        WUX::Controls::ToolTipService::SetToolTip(_favoriteAndCloseAllTabsMenuItem, box_value(winrt::hstring{ L"Star every managed session (find them later in Sessions), then close all tabs" }));

        // Of Same Folder / Other of Same Folder (Agentmaster) — the folder-scoped twins of "Close other
        // tabs", but keyed on the SESSION's effective work dir (inferred -> cwd) and CROSS-WINDOW: they
        // close every live managed session sharing this tab's session's folder (incl. / excl. this one).
        // Built COLLAPSED; the page shows them at flyout-open only for a managed session tab
        // (SetAgentFolderCloseVisible). Each raises its event; the page routes through the SHARED
        // _ConfirmAndCloseClaudeSessionsInFolder (the Manager board/tree "Close > Of Same Folder" twin),
        // which shows ONE confirm listing the titles, then closes. No icon — matches the icon-less close
        // sub-items beside them.
        _closeSessionsOfSameFolderMenuItem.Click([weakThis](auto&&, auto&&) {
            if (auto tab{ weakThis.get() })
            {
                tab->CloseSessionsOfSameFolderRequested.raise();
            }
        });
        _closeSessionsOfSameFolderMenuItem.Text(L"Of Same Folder");
        _closeSessionsOfSameFolderMenuItem.Visibility(WUX::Visibility::Collapsed); // shown only for a managed session tab (page-driven)
        WUX::Controls::ToolTipService::SetToolTip(_closeSessionsOfSameFolderMenuItem, box_value(winrt::hstring{ L"Close every open session whose working directory is the same as this one \x2014 you'll see the full list first and can cancel. Each stays in Sessions, resumable anytime (nothing on disk is deleted)." }));

        _closeOtherSessionsOfSameFolderMenuItem.Click([weakThis](auto&&, auto&&) {
            if (auto tab{ weakThis.get() })
            {
                tab->CloseOtherSessionsOfSameFolderRequested.raise();
            }
        });
        _closeOtherSessionsOfSameFolderMenuItem.Text(L"Other of Same Folder");
        _closeOtherSessionsOfSameFolderMenuItem.Visibility(WUX::Visibility::Collapsed); // shown only for a managed session tab (page-driven)
        WUX::Controls::ToolTipService::SetToolTip(_closeOtherSessionsOfSameFolderMenuItem, box_value(winrt::hstring{ L"Close every OTHER open session whose working directory is the same as this one \x2014 this session stays open. You'll see the full list first and can cancel. Each stays in Sessions, resumable anytime (nothing on disk is deleted)." }));

        // Close
        // Agentmaster: a member (not a local) — promoted for the old pinned Manager tab's graying,
        // which is gone with that tab (see Tab.h).
        Controls::FontIcon closeSymbol;
        closeSymbol.FontFamily(Media::FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
        closeSymbol.Glyph(L"\xE711");

        _closeTabMenuItem.Click([weakThis](auto&&, auto&&) {
            if (auto tab{ weakThis.get() })
            {
                tab->CloseRequested.raise(nullptr, nullptr);
            }
        });
        _closeTabMenuItem.Text(RS_(L"TabClose"));
        _closeTabMenuItem.Icon(closeSymbol);
        const auto closeTabToolTip = RS_(L"TabCloseToolTip");

        WUX::Controls::ToolTipService::SetToolTip(_closeTabMenuItem, box_value(closeTabToolTip));
        Automation::AutomationProperties::SetHelpText(_closeTabMenuItem, closeTabToolTip);

        // Create a sub-menu for our extended close items.
        // Agentmaster: a member (not a local) — promoted for the old pinned Manager tab's graying,
        // which is gone with that tab (see Tab.h).
        Controls::FontIcon closeSubMenuSymbol; // Agentmaster: a glyph on the "Close" submenu header (same Cancel/X as "Close tab")
        closeSubMenuSymbol.FontFamily(Media::FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
        closeSubMenuSymbol.Glyph(L"\xE711"); // Cancel
        _closeSubMenu.Text(RS_(L"TabCloseSubMenu"));
        _closeSubMenu.Icon(closeSubMenuSymbol);
        _closeSubMenu.Items().Append(_closeTabsBeforeMenuItem); // Agentmaster: left, then right, then "other"
        _closeSubMenu.Items().Append(_closeTabsAfterMenuItem);
        _closeSubMenu.Items().Append(_closeOtherTabsMenuItem);
        _closeSubMenu.Items().Append(_closeSessionsOfSameFolderMenuItem); // Agentmaster: folder-scoped, managed-session tabs only (cross-window)
        _closeSubMenu.Items().Append(_closeOtherSessionsOfSameFolderMenuItem); // Agentmaster: the same folder batch minus this session
        _closeSubMenu.Items().Append(_closeAllTabsMenuItem); // Agentmaster: close every tab in the window
        _closeSubMenu.Items().Append(_favoriteAndCloseAllTabsMenuItem); // Agentmaster (FAVORITES.md): star all + close all (shown only when a managed session exists)
        flyout.Items().Append(_closeSubMenu);

        flyout.Items().Append(_closeTabMenuItem);

        // Agentmaster (2026-12-24 — the user's "in menu context, side menu, or really any context, if I click on right click and
        // I deactivate, by clicking on deactivate, it works and it doesn't just open a submenu. I want the same for close tab"):
        // the Deactivate line's rule for Close. A mouse or pen CLICK on the "Close" line itself closes THIS tab — the very
        // action of "Close tab" right below it (CloseRequested -> the page's _HandleCloseTabRequested) — so it asks first
        // exactly where that item asks. Resting on the line, the keyboard and a finger's tap still open the submenu
        // (AgentWireSubmenuHeaderClick, AgentMenuHeaderClick.h: a MenuFlyoutSubItem raises no Click).
        //   - canClick: "Close tab" is enabled. Nothing grays it today; should something, the line follows it.
        //   - the raise waits one dispatcher tick: the close opens a dialog or takes the tab out of the strip, neither of
        //     which may happen inside the release's input handler. Contained: an exception escaping a dispatcher callback
        //     would end the process for a menu click (Rule #18: logged, nothing closes).
        //   - the twin: "Close tab" is named, because this submenu's first line closes OTHER tabs ("Close tabs to the
        //     left"), and the notification card's copy of this menu would otherwise run that one for a click on its Close.
        // Both functions hold the tab weakly, so a menu that outlives its tab does nothing.
        AgentWireSubmenuHeaderClick(
            _closeSubMenu,
            flyout,
            [weakThis]() {
                const auto tab{ weakThis.get() };
                return tab && tab->_closeTabMenuItem.IsEnabled();
            },
            [weakThis]() {
                const auto raise = [weakThis]() {
                    try
                    {
                        if (const auto tab{ weakThis.get() })
                        {
                            // The click's own line in the trail: a cancelled confirm of a shell tab writes nothing else, and
                            // "I clicked Close and nothing happened" must be tellable from a click that never arrived.
                            ::Agentmaster::LogNav(L"tab menu: the Close line's own click");
                            tab->CloseRequested.raise(nullptr, nullptr);
                        }
                    }
                    catch (...)
                    {
                        ::Agentmaster::AgentLogCaughtException(L"tab menu: the Close line's click");
                    }
                };
                // No dispatcher (the window is tearing down) or a refused hop: nothing closes — the tab is going away anyway.
                if (const auto dispatcher = DispatcherQueue::GetForCurrentThread(); !dispatcher || !dispatcher.TryEnqueue(raise))
                {
                    ::Agentmaster::LogNav(L"tab menu: the Close line's click was dropped (no dispatcher to defer it)");
                }
            },
            L"tab menu: the Close line",
            _closeTabMenuItem);
        // The tip leads with the line's own click, like the Deactivate line's. Its words fit a session tab and a shell tab
        // alike (the folder items show on a session tab only, so they are not named).
        AgentSetTip(_closeSubMenu, winrt::hstring{ L"Click: close THIS tab (the same as Close tab). Rest on the line, or press \x2192, to close other tabs: those to its left or right, all the others, or every tab in the window." });

        return _closeSubMenu;
    }

    // Method Description:
    // - Creates a context menu attached to the tab.
    // Currently contains elements allowing to select or
    // to close the current tab
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    void Tab::_CreateContextMenu()
    {
        auto weakThis{ get_weak() };
        // Agentmaster (PRESSURE_POINTS.md item 4, stage 3): the member items are NULL until now (EnsureContextMenu runs this
        // build at the menu's first open); create them, then fill them exactly as before.
        _AllocateContextMenuMembers();

        // "Change tab color..."
        // Agentmaster: kept as a member (_chooseColorMenuItem) so the page can gray it per the
        // GLOBAL tab-color mode (SetColorPickerEnabled — NoColor/"Remove colors" disables it).
        {
            Controls::FontIcon colorPickSymbol;
            colorPickSymbol.FontFamily(Media::FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
            colorPickSymbol.Glyph(L"\xE790");

            _chooseColorMenuItem.Click({ get_weak(), &Tab::_chooseColorClicked });
            _chooseColorMenuItem.Text(RS_(L"TabColorChoose"));
            _chooseColorMenuItem.Icon(colorPickSymbol);
            _chooseColorMenuItem.IsEnabled(!_colorPickerDisabled); // survives a menu rebuild with the toggle state intact

            const auto chooseColorToolTip = RS_(L"ChooseColorToolTip");

            WUX::Controls::ToolTipService::SetToolTip(_chooseColorMenuItem, box_value(chooseColorToolTip));
            Automation::AutomationProperties::SetHelpText(_chooseColorMenuItem, chooseColorToolTip);
        }

        {
            // "Rename tab"
            // Agentmaster: a member (_renameTabMenuItem) — promoted for the old fixed-title Manager
            // tab's graying, which is gone with that tab; every tab is renameable.
            Controls::FontIcon renameTabSymbol;
            renameTabSymbol.FontFamily(Media::FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
            renameTabSymbol.Glyph(L"\xE8AC"); // Rename

            _renameTabMenuItem.Click({ get_weak(), &Tab::_renameTabClicked });
            _renameTabMenuItem.Text(RS_(L"RenameTabText"));
            _renameTabMenuItem.Icon(renameTabSymbol);

            const auto renameTabToolTip = RS_(L"RenameTabToolTip");

            WUX::Controls::ToolTipService::SetToolTip(_renameTabMenuItem, box_value(renameTabToolTip));
            Automation::AutomationProperties::SetHelpText(_renameTabMenuItem, renameTabToolTip);
        }

        {
            // "Rename Automatically" (Agentmaster, AI_TITLES.md §13 — the user's request of 2026-12-24: "In all places that allow
            // Rename (via menu context), I want below a Rename Automatically which will use the title auto-naming we have and set
            // a title for us"). Built COLLAPSED and without a tooltip, like "Set Note…" below: the page shows it at every
            // flyout-open on a managed Claude session's tab only, and gives it its tooltip then (SetAgentAutoRenameState). Raises
            // AutoRenameRequested; the page resolves THIS tab's session and asks the AI titles for a new one.
            Controls::FontIcon autoRenameSymbol;
            autoRenameSymbol.FontFamily(Media::FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
            autoRenameSymbol.Glyph(kAutoRenameMenuGlyph);

            _autoRenameMenuItem.Click([weakThis](auto&&, auto&&) {
                if (auto tab{ weakThis.get() })
                {
                    tab->AutoRenameRequested.raise();
                }
            });
            _autoRenameMenuItem.Text(kAutoRenameMenuLabel);
            _autoRenameMenuItem.Icon(autoRenameSymbol);
            _autoRenameMenuItem.Visibility(WUX::Visibility::Collapsed); // shown only on a managed Claude session's tab (page-driven)
        }

        {
            // "Copy >" (Agentmaster) — a submenu mirroring the per-tab link badge's copy button
            // (TAB_OVERLAY.md / DESIGN §9.7): Session Id / Path / Branch / the REAL Claude & Codex launch
            // CLIs / the full Summary box / the Transcript ▸ detail levels. Each item raises CopySessionFieldRequested
            // with the copy-menu code; the page resolves THIS tab's managed session and routes the copy
            // through the SAME shared CopySessionField action the overlay + Manager menus use, so the three
            // copy menus can never drift apart. Labels match the overlay verbatim. Built COLLAPSED — the
            // page shows it (SetAgentCopyMenuVisible at flyout-open) only on a managed agent-session tab, so
            // a plain shell tab never carries these session-only items.
            Controls::FontIcon copySymbol;
            copySymbol.FontFamily(Media::FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
            copySymbol.Glyph(L"\xE8C8"); // Copy

            _copySessionSubMenu.Text(L"Copy");
            _copySessionSubMenu.Icon(copySymbol);
            _copySessionSubMenu.Visibility(WUX::Visibility::Collapsed); // shown only on a managed agent-session tab (page-driven)
            WUX::Controls::ToolTipService::SetToolTip(_copySessionSubMenu, box_value(winrt::hstring{ L"Copy this session's id, path, branch, current (unsent) prompt, launch command line, transcript, or full summary" }));

            const auto addCopyItem = [this, weakThis](const wchar_t* text, const wchar_t* tip, int32_t which) {
                Controls::MenuFlyoutItem item;
                item.Text(text);
                WUX::Controls::ToolTipService::SetToolTip(item, box_value(winrt::hstring{ tip }));
                item.Click([weakThis, which](auto&&, auto&&) {
                    if (auto tab{ weakThis.get() })
                    {
                        tab->CopySessionFieldRequested.raise(which);
                    }
                });
                _copySessionSubMenu.Items().Append(item);
                return item;
            };
            // The `which` codes + labels are the per-tab overlay copy menu's, verbatim (AgentCopyActions.h):
            // 0 Session Id, 1 Path, 2 Branch, 7 Current Prompt, 3 Claude CLI, 4 Codex CLI, 6 Summary, and the
            // Transcript ▸ submenu's 9-13 (one per detail level; codes 5 / 8 are no longer offered here).
            addCopyItem(L"Session Id", L"Copy the resumable conversation id (Codex: its rollout uuid)", 0);
            addCopyItem(L"Copy Path", L"Copy the session's working-directory path", 1);
            addCopyItem(L"Copy Branch Name", L"Copy the session's current git branch name", 2);
            // Copy Current Prompt (PENDING_INPUT.md) — the UNSENT draft in the session's input box, read
            // LIVE from this tab's buffer with the observer's recorded draft as the fallback. Built here
            // but revealed by SetAgentCopyMenuVisible only for a CLAUDE session: Codex's TUI has no ❯
            // rule-wrapped input box, so no draft is ever monitored (or readable) for it.
            _copyCurrentPromptItem = addCopyItem(L"Copy Current Prompt", L"Copy what is typed into this session's input box but NOT yet sent \x2014 read live from the terminal, falling back to the last observed draft (nothing is copied when the box is empty)", 7);
            // Both launch-CLI items are built; SetAgentCopyMenuVisible (page-driven at flyout-open) reveals
            // ONLY the one matching the session's agent — a Claude tab shows "Claude Launch CLI", a Codex tab
            // "Codex Launch CLI", never both (copying the other would synthesize a command for the wrong agent).
            _copyClaudeCliItem = addCopyItem(L"Claude Launch CLI", L"Copy the full claude.exe launch command line (with --settings hooks and flags)", 3);
            _copyCodexCliItem = addCopyItem(L"Codex Launch CLI", L"Copy the full codex launch command line", 4);
            addCopyItem(L"Summary", L"Copy the FULL session summary \x2014 the complete box (id, resume CLI, dir, folder, branch, duration, tasks, messages, files)", 6);
            // Transcript ▸ Default / Max / Full / Compact / Minimal — the conversation as Markdown at a detail level
            // (codes 9-13, AgentMaster/TranscriptTurns.h). It replaced the flat "Transcript" (5) and "Transcript
            // Followup" (8) items, and is built from the ONE shared table (AgentCopyActions.h kTranscriptCopyMenu),
            // so this menu offers exactly the levels the per-tab overlay and the Manager menus do. Each item raises
            // CopySessionFieldRequested with its code, like every other Copy item; the page does the rest.
            Controls::MenuFlyoutSubItem transcriptSub;
            transcriptSub.Text(kTranscriptCopyMenuLabel);
            WUX::Controls::ToolTipService::SetToolTip(transcriptSub, box_value(winrt::hstring{ kTranscriptCopyMenuTip }));
            // Agentmaster (transcript overlay): "Show" FIRST, then a separator, then the copy levels — it
            // opens the transcript in the reading view (the same as "Show Transcript" below "Copy >").
            {
                Controls::MenuFlyoutItem showItem;
                showItem.Text(kTranscriptShowMenuLabel);
                WUX::Controls::ToolTipService::SetToolTip(showItem, box_value(winrt::hstring{ kShowTranscriptMenuTip }));
                showItem.Click([weakThis](auto&&, auto&&) {
                    if (auto tab{ weakThis.get() })
                    {
                        tab->ShowTranscriptRequested.raise();
                    }
                });
                transcriptSub.Items().Append(showItem);
                transcriptSub.Items().Append(Controls::MenuFlyoutSeparator{});
            }
            for (const auto& level : kTranscriptCopyMenu)
            {
                Controls::MenuFlyoutItem item;
                item.Text(level.label);
                WUX::Controls::ToolTipService::SetToolTip(item, box_value(winrt::hstring{ level.tip }));
                const int32_t which = level.which;
                item.Click([weakThis, which](auto&&, auto&&) {
                    if (auto tab{ weakThis.get() })
                    {
                        tab->CopySessionFieldRequested.raise(which);
                    }
                });
                transcriptSub.Items().Append(item);
            }
            _copySessionSubMenu.Items().Append(transcriptSub);
        }

        {
            // "Show Transcript" (Agentmaster — transcript overlay): directly below "Copy >", it opens this
            // tab's session transcript in the reading view laid over the window (Default level first, a tab
            // per level). Raises ShowTranscriptRequested; the page resolves THIS tab's session. Built
            // COLLAPSED and shown together with "Copy >" (SetAgentCopyMenuVisible) — session tabs only.
            // Its label names F4 (kShowTranscriptTabMenuLabel, "Show Transcript (F4)"), the key that shows the
            // FOCUSED tab's transcript (TRANSCRIPT_OVERLAY.md §3m), as "Rename tab (F2)" and "Set Note… (F3)"
            // name theirs in this menu.
            Controls::FontIcon showTranscriptSymbol;
            showTranscriptSymbol.FontFamily(Media::FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
            showTranscriptSymbol.Glyph(kShowTranscriptMenuGlyph); // ReadingMode

            _showTranscriptMenuItem.Click([weakThis](auto&&, auto&&) {
                if (auto tab{ weakThis.get() })
                {
                    tab->ShowTranscriptRequested.raise();
                }
            });
            _showTranscriptMenuItem.Text(kShowTranscriptTabMenuLabel);
            _showTranscriptMenuItem.Icon(showTranscriptSymbol);
            _showTranscriptMenuItem.Visibility(WUX::Visibility::Collapsed); // shown only on a managed agent-session tab (page-driven, with "Copy >")
            WUX::Controls::ToolTipService::SetToolTip(_showTranscriptMenuItem, box_value(winrt::hstring{ kShowTranscriptMenuTip }));
        }

        {
            // "Mark Unread" (Agentmaster) — flash this tab's red attention ring until the user VISITS
            // (switches to) the tab. Works even when this IS the focused tab (no active-tab skip): only a
            // leave-then-return clears it. Built COLLAPSED — the page shows it (SetAgentMarkUnreadVisible
            // at flyout-open) only on a managed agent-session tab, like the "Copy >" submenu. Raises
            // MarkUnreadRequested; the page resolves THIS tab's session + drives the flash machinery.
            Controls::FontIcon markUnreadSymbol;
            markUnreadSymbol.FontFamily(Media::FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
            markUnreadSymbol.Glyph(L"\xE7C1"); // Flag

            _markUnreadMenuItem.Click([weakThis](auto&&, auto&&) {
                if (auto tab{ weakThis.get() })
                {
                    tab->MarkUnreadRequested.raise();
                }
            });
            _markUnreadMenuItem.Text(L"Mark Unread");
            _markUnreadMenuItem.Icon(markUnreadSymbol);
            _markUnreadMenuItem.Visibility(WUX::Visibility::Collapsed); // shown only on a managed agent-session tab (page-driven)
            WUX::Controls::ToolTipService::SetToolTip(_markUnreadMenuItem, box_value(winrt::hstring{ L"Flash this tab's red attention ring until you switch to it" }));
        }

        {
            // "Open In Explorer" (Agentmaster) — open this session's EFFECTIVE working directory (the
            // inferred dir while it infers, else the launch cwd) in explorer.exe. Reuses the SAME shared
            // OpenSessionFolder action the per-tab overlay's folder button (Open Path) runs, so both
            // resolve the same folder. Built COLLAPSED — the page shows it (SetAgentOpenInExplorerVisible
            // at flyout-open) only on a managed agent-session tab, like "Mark Unread"; raises
            // OpenInExplorerRequested and the page resolves THIS tab's session + opens the folder.
            Controls::FontIcon openExplorerSymbol;
            openExplorerSymbol.FontFamily(Media::FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
            openExplorerSymbol.Glyph(L"\xE838"); // FolderOpen

            _openInExplorerMenuItem.Click([weakThis](auto&&, auto&&) {
                if (auto tab{ weakThis.get() })
                {
                    tab->OpenInExplorerRequested.raise();
                }
            });
            _openInExplorerMenuItem.Text(L"Open In Explorer");
            _openInExplorerMenuItem.Icon(openExplorerSymbol);
            _openInExplorerMenuItem.Visibility(WUX::Visibility::Collapsed); // shown only on a managed agent-session tab (page-driven)
            WUX::Controls::ToolTipService::SetToolTip(_openInExplorerMenuItem, box_value(winrt::hstring{ L"Open this session's working directory in File Explorer" }));
        }

        {
            // "Move to Idle/Done" / "Move to Waiting-for-you" (Agentmaster, Waiting-for-you + Error triage)
            // — a status-adaptive manual state move: the tab-menu twin of the Triage Board card's "Move to
            // Idle/Done", plus its reverse. Built COLLAPSED with a placeholder label; the page shows it and
            // sets the direction-specific text + icon at flyout-open (SetAgentTriageMoveState) only on a
            // managed agent-session tab that is currently Waiting-for-you, Error, or Idle/Done (an Error
            // demote is the error DISMISSAL). EXPLICITLY separate from "Mark Unread": the promote direction
            // is a plain column move (no sticky flag, no ring flash). Raises TriageMoveRequested; the page
            // re-derives the direction from the LIVE state.
            _triageMoveMenuItem.Click([weakThis](auto&&, auto&&) {
                if (auto tab{ weakThis.get() })
                {
                    tab->TriageMoveRequested.raise();
                }
            });
            _triageMoveMenuItem.Text(L"Move to Idle/Done"); // placeholder; the page overwrites text + icon by direction
            _triageMoveMenuItem.Visibility(WUX::Visibility::Collapsed); // shown only on a managed agent-session tab in a triage state (page-driven)
        }

        {
            // "Favorite" / "Unfavorite" (Agentmaster, FAVORITES.md) — toggle this tab's session star
            // (the SessionStore "favorite" key), the SAME durable star the Sessions page's ★ column sets.
            // Built COLLAPSED — the page shows it + sets its label (Favorite vs Unfavorite) only on a
            // managed agent-session tab (SetAgentFavoriteState at flyout-open), like "Mark Unread".
            // Raises FavoriteRequested; the page resolves THIS tab's session + flips the star.
            Controls::FontIcon favoriteSymbol;
            favoriteSymbol.FontFamily(Media::FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
            favoriteSymbol.Glyph(L"\xE734"); // FavoriteStar

            _favoriteMenuItem.Click([weakThis](auto&&, auto&&) {
                if (auto tab{ weakThis.get() })
                {
                    tab->FavoriteRequested.raise();
                }
            });
            _favoriteMenuItem.Text(L"Favorite");
            _favoriteMenuItem.Icon(favoriteSymbol);
            _favoriteMenuItem.Visibility(WUX::Visibility::Collapsed); // shown only on a managed agent-session tab (page-driven)
            WUX::Controls::ToolTipService::SetToolTip(_favoriteMenuItem, box_value(winrt::hstring{ L"Star this session so it's easy to find in Sessions (toggle)" }));
        }

        {
            // "Tag" (Agentmaster, bookmark tags) — open the TAG PANEL for this tab's session: a
            // first-row text box names a NEW tag (a "+" appears beside it once you type) over the
            // list of every existing tag, sorted by max(session activity) desc, click-toggled on
            // this session. The panel is an islands-safe raw Popup the PAGE owns — NOT a
            // MenuFlyoutSubItem hosting a TextBox, because a text box inside a Flyout gets no
            // keypresses under XAML Islands (the documented text-input trap; the Templates row and
            // the Sessions range popup learned the same lesson). Built COLLAPSED — the page shows it
            // (SetAgentTagVisible at flyout-open) only on a managed agent-session tab, like
            // "Favorite". Raises TagEditorRequested; the page resolves THIS tab's session + anchors
            // the panel under the tab.
            Controls::FontIcon tagSymbol;
            tagSymbol.FontFamily(Media::FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
            tagSymbol.Glyph(L"\xE8A4"); // Bookmarks — matches the tab-header bookmark badges

            _tagMenuItem.Click([weakThis](auto&&, auto&&) {
                if (auto tab{ weakThis.get() })
                {
                    tab->TagEditorRequested.raise();
                }
            });
            _tagMenuItem.Text(L"Tags");
            _tagMenuItem.Icon(tagSymbol);
            _tagMenuItem.Visibility(WUX::Visibility::Collapsed); // shown only on a managed agent-session tab (page-driven)
            WUX::Controls::ToolTipService::SetToolTip(_tagMenuItem, box_value(winrt::hstring{ L"Bookmark-tag this session \x2014 name a new tag or toggle existing ones; each tag shows as a small bookmark at the bottom of the tab" }));
        }

        {
            // "Set Note… (F3)" (Agentmaster, SESSION_NOTES.md §3a — the user's pick of 2026-11-16: "Under Rename", "And add F3
            // hotkey and mention F3 like we do for Rename tab") — open the NOTE EDITOR for this tab's session: a card under the
            // tab with a multi-line box, the PAGE's islands-safe Popup (a ContentDialog's or a Flyout's text box gets no
            // keypresses under XAML Islands — the Tags panel's lesson). Built COLLAPSED and without a tooltip: the page shows it
            // at every flyout-open only on a managed agent-session tab, sets its label from the session's note ("Edit Note…"
            // once one exists) and gives it its tooltip then (SetAgentNoteState), so the strip's hundreds of tabs carry no
            // ToolTip object for it. Raises NoteEditorRequested; the page resolves THIS tab's session and anchors the card.
            Controls::FontIcon noteSymbol;
            noteSymbol.FontFamily(Media::FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
            noteSymbol.Glyph(L"\xE70B"); // QuickNote — the glyph a noted tab and a noted side-panel card wear

            _noteMenuItem.Click([weakThis](auto&&, auto&&) {
                if (auto tab{ weakThis.get() })
                {
                    tab->NoteEditorRequested.raise();
                }
            });
            _noteMenuItem.Text(L"Set Note\x2026 (F3)");
            _noteMenuItem.Icon(noteSymbol);
            _noteMenuItem.Visibility(WUX::Visibility::Collapsed); // shown only on a managed agent-session tab (page-driven)
        }

        {
            // "Filter ▸" (Agentmaster, SIDE_PANEL.md §2l "The tab menu's Filter"; the user's request of 2026-11-14: "The
            // filter, support that for the top tabs bar right click menu context, place below Tags. The filter from top bar
            // works exactly like filter in card sidemenu menu items") — the side panel card menu's Filter lines for THIS
            // tab's session: its folder and the folders above it (a click on Folder itself picks the whole working folder),
            // its state, its tags, its branch, its fork family, and Pause / Resume and Clear while the panel's filter row
            // holds a chip. A pick narrows the SIDE PANEL's cards of this window and brings them on screen.
            // Built EMPTY and COLLAPSED: the page fills it and shows it at every open (TerminalPage::_SidePanelFillTabFilterMenu,
            // from the flyout's Opening — a managed agent-session tab only, like "Tags"), because each line is the session's
            // fact and the panel's filter as they are at that moment. Its tooltip and AutomationId are set by that fill too
            // (through the islands-safe AgentSetTip, never a build-time ToolTip): a tab whose menu never opens carries
            // neither, and the strip holds hundreds of tabs (per-tab XAML is multiplied by them).
            Controls::FontIcon filterSymbol;
            filterSymbol.FontFamily(Media::FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
            filterSymbol.Glyph(L"\xE71C"); // Filter — the glyph of the side panel's funnel and of its card menu's Filter line

            _filterSubMenu.Text(L"Filter");
            _filterSubMenu.Icon(filterSymbol);
            _filterSubMenu.Visibility(WUX::Visibility::Collapsed); // shown only on a managed agent-session tab (page-driven)
        }

        {
            // "Activate Tab (Shift+Click)" (Agentmaster, eager-init) — start this tab's DORMANT session's
            // claude IN PLACE (TermControl::InitializeWithSize), without switching the view. A WT background/
            // restored tab spawns its child lazily, only when first SHOWN, so a window-restored tab never
            // resumes until clicked; this wakes it where you are. Built COLLAPSED — the page shows it ONLY
            // when this tab's session is dormant (ConnectionState == NotConnected), at flyout-open
            // (SetAgentActivateVisible), and it is the FIRST menu item when present. Raises
            // ActivateSessionRequested. The label advertises the gesture twin: Shift+Left-Click the tab does
            // the same in place (TerminalPage::_OnTabPointerPressed), mirroring the Manager board/tree rows.
            Controls::FontIcon activateSymbol;
            activateSymbol.FontFamily(Media::FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
            activateSymbol.Glyph(L"\xE768"); // Play — "start it"

            _activateSessionMenuItem.Click([weakThis](auto&&, auto&&) {
                if (auto tab{ weakThis.get() })
                {
                    tab->ActivateSessionRequested.raise();
                }
            });
            _activateSessionMenuItem.Text(L"Activate Tab (Shift+Click)");
            _activateSessionMenuItem.Icon(activateSymbol);
            _activateSessionMenuItem.Visibility(WUX::Visibility::Collapsed); // shown only when this tab's session is dormant (page-driven)
            WUX::Controls::ToolTipService::SetToolTip(_activateSessionMenuItem, box_value(winrt::hstring{ L"Start this session's claude now, in place \x2014 it hasn't initialized yet (a restored tab you never opened). You can also Shift+Click the tab to do this." }));
        }

        {
            // "Duplicate tab"
            Controls::FontIcon duplicateTabSymbol;
            duplicateTabSymbol.FontFamily(Media::FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
            duplicateTabSymbol.Glyph(L"\xF5ED");

            _duplicateTabMenuItem.Click({ get_weak(), &Tab::_duplicateTabClicked });
            _duplicateTabMenuItem.Text(RS_(L"DuplicateTabText"));
            _duplicateTabMenuItem.Icon(duplicateTabSymbol);

            const auto duplicateTabToolTip = RS_(L"DuplicateTabToolTip");

            WUX::Controls::ToolTipService::SetToolTip(_duplicateTabMenuItem, box_value(duplicateTabToolTip));
            Automation::AutomationProperties::SetHelpText(_duplicateTabMenuItem, duplicateTabToolTip);

            // The SUBMENU twin (Agentmaster, launch-model picker): "Fork session" expanded into
            // Default + one item per configured model — a fork is a launch (`--resume <src>
            // --fork-session …`), so `--model <id>` picks what the FORKED session starts on. The
            // page repopulates it at flyout-open (SetForkSessionModels) and shows it ONLY for a
            // managed CLAUDE tab (a Codex fork takes no --model; a plain shell tab's "Fork
            // session" is really WT's duplicate-tab); the plain item above shows otherwise.
            // Starts collapsed — the first flyout-open decides which of the pair shows.
            Controls::FontIcon forkSubSymbol;
            forkSubSymbol.FontFamily(Media::FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
            forkSubSymbol.Glyph(L"\xF5ED"); // Duplicate (same as the plain item)

            _forkSessionSubMenu.Text(RS_(L"DuplicateTabText"));
            _forkSessionSubMenu.Icon(forkSubSymbol);
            _forkSessionSubMenu.Visibility(WUX::Visibility::Collapsed);

            const auto forkSubToolTip = winrt::hstring{ L"Fork this session \x2014 branch its conversation into a new, independent session; the original is untouched. Pick the model the fork starts on, or Default. Edit the list in the Manager's Settings (\x2699) \x2192 Sessions \x2192 Launch models." };
            WUX::Controls::ToolTipService::SetToolTip(_forkSessionSubMenu, box_value(forkSubToolTip));
            Automation::AutomationProperties::SetHelpText(_forkSessionSubMenu, forkSubToolTip);
        }

        {
            // "Split tab"
            Controls::FontIcon splitTabSymbol;
            splitTabSymbol.FontFamily(Media::FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
            splitTabSymbol.Glyph(L"\xF246"); // ViewDashboard

            _splitTabMenuItem.Click({ get_weak(), &Tab::_splitTabClicked });
            _splitTabMenuItem.Text(RS_(L"SplitTabText"));
            _splitTabMenuItem.Icon(splitTabSymbol);

            const auto splitTabToolTip = RS_(L"SplitTabToolTip");

            WUX::Controls::ToolTipService::SetToolTip(_splitTabMenuItem, box_value(splitTabToolTip));
            Automation::AutomationProperties::SetHelpText(_splitTabMenuItem, splitTabToolTip);
        }

        {
            // "Close pane"
            _closePaneMenuItem.Click({ get_weak(), &Tab::_closePaneClicked });
            _closePaneMenuItem.Text(RS_(L"ClosePaneText"));

            const auto closePaneToolTip = RS_(L"ClosePaneToolTip");

            WUX::Controls::ToolTipService::SetToolTip(_closePaneMenuItem, box_value(closePaneToolTip));
            Automation::AutomationProperties::SetHelpText(_closePaneMenuItem, closePaneToolTip);
        }

        {
            // "Export tab"
            Controls::FontIcon exportTabSymbol;
            exportTabSymbol.FontFamily(Media::FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
            exportTabSymbol.Glyph(L"\xE74E"); // Save

            _exportTabMenuItem.Click({ get_weak(), &Tab::_exportTextClicked });
            _exportTabMenuItem.Text(RS_(L"ExportTabText"));
            _exportTabMenuItem.Icon(exportTabSymbol);

            const auto exportTabToolTip = RS_(L"ExportTabToolTip");

            WUX::Controls::ToolTipService::SetToolTip(_exportTabMenuItem, box_value(exportTabToolTip));
            Automation::AutomationProperties::SetHelpText(_exportTabMenuItem, exportTabToolTip);
        }

        {
            // "Find"
            Controls::FontIcon findSymbol;
            findSymbol.FontFamily(Media::FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
            findSymbol.Glyph(L"\xF78B"); // SearchMedium

            _findMenuItem.Click({ get_weak(), &Tab::_findClicked });
            _findMenuItem.Text(RS_(L"FindText"));
            _findMenuItem.Icon(findSymbol);

            const auto findToolTip = RS_(L"FindToolTip");

            WUX::Controls::ToolTipService::SetToolTip(_findMenuItem, box_value(findToolTip));
            Automation::AutomationProperties::SetHelpText(_findMenuItem, findToolTip);
        }

        {
            // "New Session Here" (Agentmaster) — spawn a managed agent session in this tab's working
            // dir (a new, independent conversation). The page computes the dir + agent kind (Codex vs
            // Claude) and does the spawn, so this only raises the request (modelId "" = Default).
            Controls::FontIcon newSessionSymbol;
            newSessionSymbol.FontFamily(Media::FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
            newSessionSymbol.Glyph(L"\xE710"); // Add

            _newSessionHereMenuItem.Click([weakThis](auto&&, auto&&) {
                if (auto tab{ weakThis.get() })
                {
                    tab->NewSessionHereRequested.raise(winrt::hstring{});
                }
            });
            _newSessionHereMenuItem.Text(RS_(L"NewSessionHereText"));
            _newSessionHereMenuItem.Icon(newSessionSymbol);

            const auto newSessionHereToolTip = RS_(L"NewSessionHereToolTip");

            WUX::Controls::ToolTipService::SetToolTip(_newSessionHereMenuItem, box_value(newSessionHereToolTip));
            Automation::AutomationProperties::SetHelpText(_newSessionHereMenuItem, newSessionHereToolTip);

            // The SUBMENU twin (Agentmaster, launch-model picker): the same "New Session Here",
            // expanded into Default + one item per configured model. The page repopulates it at
            // flyout-open (SetNewSessionModels — the models live in AppSettings.launchModels and
            // are editable without a restart) and shows exactly ONE of the pair: the submenu for
            // a Claude/shell tab, the plain item above for a Codex tab (Claude models don't apply)
            // or an empty list. Starts collapsed — the first flyout-open decides which shows.
            Controls::FontIcon newSessionSubSymbol;
            newSessionSubSymbol.FontFamily(Media::FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
            newSessionSubSymbol.Glyph(L"\xE710"); // Add (matches the plain item)

            _newSessionHereSubMenu.Text(RS_(L"NewSessionHereText"));
            _newSessionHereSubMenu.Icon(newSessionSubSymbol);
            _newSessionHereSubMenu.Visibility(WUX::Visibility::Collapsed);

            // The tooltip carries the picker + where the model list is edited (the user asked the
            // tooltip to say so); the base sentence is the plain item's resource.
            const auto newSessionSubToolTip = newSessionHereToolTip + winrt::hstring{ L" \x2014 pick the model it starts on, or Default. Edit the list in the Manager's Settings (\x2699) \x2192 Sessions \x2192 Launch models." };
            WUX::Controls::ToolTipService::SetToolTip(_newSessionHereSubMenu, box_value(newSessionSubToolTip));
            Automation::AutomationProperties::SetHelpText(_newSessionHereSubMenu, newSessionSubToolTip);
        }

        {
            // "Restart session"
            Controls::FontIcon restartConnectionSymbol;
            restartConnectionSymbol.FontFamily(Media::FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
            restartConnectionSymbol.Glyph(L"\xE72C");

            _restartConnectionMenuItem.Click([weakThis](auto&&, auto&&) {
                if (auto tab{ weakThis.get() })
                {
                    tab->_RestartActivePaneConnection();
                }
            });
            _restartConnectionMenuItem.Text(RS_(L"RestartConnectionText"));
            _restartConnectionMenuItem.Icon(restartConnectionSymbol);

            const auto restartConnectionToolTip = RS_(L"RestartConnectionToolTip");

            WUX::Controls::ToolTipService::SetToolTip(_restartConnectionMenuItem, box_value(restartConnectionToolTip));
            Automation::AutomationProperties::SetHelpText(_restartConnectionMenuItem, restartConnectionToolTip);
        }

        // Build the menu
        // Agentmaster (PRESSURE_POINTS.md item 4, stage 3): into the tab's existing, so far EMPTY ContextFlyout, which
        // _CreateContextMenuShell made with its Opening and Closed handlers.
        auto contextMenuFlyout = _contextMenuFlyout;
        Controls::MenuFlyoutSeparator menuSeparator;
        contextMenuFlyout.Items().Append(_activateSessionMenuItem); // Agentmaster (eager-init): "Activate Tab" — FIRST item, shown only when this tab's session is dormant
        contextMenuFlyout.Items().Append(_renameTabMenuItem);
        contextMenuFlyout.Items().Append(_autoRenameMenuItem); // Agentmaster (AI_TITLES.md §13): "Rename Automatically" directly below "Rename tab (F2)" — Claude sessions only (page-driven)
        contextMenuFlyout.Items().Append(_noteMenuItem); // Agentmaster (SESSION_NOTES.md §3a): "Set Note… (F3)" right under the renames — session-only (page-driven), the user's pick "Under Rename"
        contextMenuFlyout.Items().Append(_copySessionSubMenu); // Agentmaster: "Copy >" below "Rename Tab" and its "Set Note…" (hidden unless this tab hosts a managed session)
        contextMenuFlyout.Items().Append(_showTranscriptMenuItem); // Agentmaster (transcript overlay): "Show Transcript" directly below "Copy >" (shown with it)
        contextMenuFlyout.Items().Append(_markUnreadMenuItem); // Agentmaster: "Mark Unread" — session-only, grouped under "Copy >"
        contextMenuFlyout.Items().Append(_openInExplorerMenuItem); // Agentmaster: "Open In Explorer" — session-only, beside "Mark Unread" (opens the session's working dir; the overlay Open Path twin)
        contextMenuFlyout.Items().Append(_triageMoveMenuItem); // Agentmaster (Waiting-for-you + Error triage): status-adaptive "Move to Idle/Done" / "Move to Waiting-for-you" — session-only, beside "Mark Unread"
        contextMenuFlyout.Items().Append(_favoriteMenuItem); // Agentmaster (FAVORITES.md): "Favorite"/"Unfavorite" — session-only, beside "Mark Unread"
        contextMenuFlyout.Items().Append(_tagMenuItem); // Agentmaster (bookmark tags): "Tag" — session-only, beside "Favorite"
        contextMenuFlyout.Items().Append(_filterSubMenu); // Agentmaster (SIDE_PANEL.md §2l "The tab menu's Filter"): "Filter ▸" right under "Tags" — session-only, its lines filled by the page at every open
        contextMenuFlyout.Items().Append(Controls::MenuFlyoutSeparator{}); // Agentmaster: separator above "Split tab" — sets rename/session ops apart from the layout group
        contextMenuFlyout.Items().Append(_splitTabMenuItem);
        _AppendMoveMenuItems(contextMenuFlyout);
        contextMenuFlyout.Items().Append(_chooseColorMenuItem); // Agentmaster: "Change tab color" moved below the "Move tab" submenu
        contextMenuFlyout.Items().Append(Controls::MenuFlyoutSeparator{}); // Agentmaster: separator above "Export tab" — sets the split/move layout group apart from export/find
        contextMenuFlyout.Items().Append(_exportTabMenuItem);
        contextMenuFlyout.Items().Append(_findMenuItem);
        contextMenuFlyout.Items().Append(Controls::MenuFlyoutSeparator{}); // Agentmaster: separator above "New Session Here" — sets export/find apart from the session ops (new/restart/fork)
        contextMenuFlyout.Items().Append(_newSessionHereMenuItem); // Agentmaster: "New Session Here" directly above "Restart session"
        contextMenuFlyout.Items().Append(_newSessionHereSubMenu); // Agentmaster (launch-model picker): its submenu twin — SetNewSessionModels shows exactly one of the pair, so they occupy one visual slot
        contextMenuFlyout.Items().Append(_restartConnectionMenuItem);
        // Agentmaster: place "Fork session" directly below "Restart session"
        contextMenuFlyout.Items().Append(_duplicateTabMenuItem);
        contextMenuFlyout.Items().Append(_forkSessionSubMenu); // Agentmaster (launch-model picker): its submenu twin — SetForkSessionModels shows exactly one of the pair, so they occupy one visual slot
        contextMenuFlyout.Items().Append(menuSeparator);

        _AppendDeactivateMenuItems(contextMenuFlyout); // Agentmaster (deactivate): "Deactivate ▸" directly ABOVE "Close ▸" — park it vs end it
        auto closeSubMenu = _AppendCloseMenuItems(contextMenuFlyout);
        closeSubMenu.Items().Append(_closePaneMenuItem);
    }

    // Agentmaster (PRESSURE_POINTS.md item 4, stage 3): see Tab.h. The Closed handler below is upstream's (GH#5750,
    // GH#10112) with Agentmaster's TCM-K2 popup guard, moved here unchanged from _CreateContextMenu, so it is attached
    // once, to the empty menu, whether or not the menu is ever built.
    void Tab::_CreateContextMenuShell()
    {
        auto weakThis{ get_weak() };
        Controls::MenuFlyout contextMenuFlyout;
        _contextMenuFlyout = contextMenuFlyout;
        // The first open builds the lines. The page's own Opening (TerminalPage::_PrepareTabContextMenu) builds them as its
        // first step too, so whichever of the two handlers XAML raises first, the lines exist before the page sets them.
        contextMenuFlyout.Opening([weakThis](auto&&, auto&&) {
            if (auto tab{ weakThis.get() })
            {
                tab->EnsureContextMenu();
            }
        });

        // GH#5750 - When the context menu is dismissed with ESC, toss the focus
        // back to our control.
        // Agentmaster (TCM-K2): the handler also reads `sender` (the menu itself), for its XamlRoot.
        contextMenuFlyout.Closed([weakThis](auto&& sender, auto&&) {
            if (auto tab{ weakThis.get() })
            {
                // GH#10112 - if we're opening the tab renamer, don't
                // immediately toss focus to the control. We don't want to steal
                // focus from the tab renamer.
                const auto& terminalControl{ tab->GetActiveTerminalControl() }; // maybe null
                // If we're
                // * NOT in a rename
                // * AND (the content isn't a TermControl, OR the term control doesn't have focus in the search box)
                if (!tab->_headerControl.InRename() &&
                    (terminalControl == nullptr || !terminalControl.SearchBoxEditInFocus()))
                {
                    // Agentmaster (TCM-K2, flows/23-tab-context-menu.md): ... AND the keyboard is not inside an open
                    // popup. Closed comes AFTER the menu's close animation (WinUI raises it from the presenter's
                    // Unloaded), long after the item's Click ran. A Click that opened a panel of its own (Tags, the
                    // "Specify a model" prompt, a confirm dialog) has by then focused that panel, and this hand-back
                    // used to pull the keyboard out of it into the terminal: the tag name the user typed went into
                    // Claude's input box, and Escape went to claude, where it interrupts a running turn. A dismissal
                    // with Esc (GH#5750's case) leaves the focus on the tab or the terminal, never in a popup, so it
                    // still gets the hand-back. The color picker is not affected either: its Flyout opens only after
                    // this Closed (WinUI stages a flyout that opens while another one closes). AgentPanelFocus.h has
                    // the WinUI facts.
                    winrt::Windows::UI::Xaml::XamlRoot root{ nullptr };
                    try
                    {
                        // The tab item's root; the menu's own one if the item has left the strip meanwhile (a far tab
                        // is derealized). One window has one XamlRoot, so either answers for the same window.
                        root = tab->TabViewItem().XamlRoot();
                        if (!root)
                        {
                            if (const auto menu = sender.template try_as<WUX::Controls::Primitives::FlyoutBase>())
                            {
                                root = menu.XamlRoot();
                            }
                        }
                    }
                    CATCH_LOG(); // no root: AgentFocusInOpenPopup answers false, and the hand-back runs as upstream's
                    winrt::hstring focusedClass;
                    if (AgentFocusInOpenPopup(root, &focusedClass))
                    {
                        // One line per such close (a menu action that opened a panel): the record of WHY the keyboard
                        // stayed out of the terminal, for the next "my keys went to the wrong place" report.
                        ::Agentmaster::AppendStateLog(L"hooks.log", L"[focus] tab menu closed while the keyboard is in an open popup (" + std::wstring{ focusedClass } + L"): no hand-back to the terminal\n");
                        return;
                    }
                    tab->RequestFocusActiveControl.raise();
                }
            }
        });

        TabViewItem().ContextFlyout(contextMenuFlyout);
    }

    // Agentmaster (PRESSURE_POINTS.md item 4, stage 3): see Tab.h. One fresh object per member line or submenu; the three
    // Copy items (_copyClaudeCliItem, _copyCodexCliItem, _copyCurrentPromptItem) are assigned by the builder itself.
    void Tab::_AllocateContextMenuMembers()
    {
        _duplicateTabMenuItem = Controls::MenuFlyoutItem{};
        _splitTabMenuItem = Controls::MenuFlyoutItem{};
        _moveToNewWindowMenuItem = Controls::MenuFlyoutItem{};
        _moveRightMenuItem = Controls::MenuFlyoutItem{};
        _moveLeftMenuItem = Controls::MenuFlyoutItem{};
        _moveToStartMenuItem = Controls::MenuFlyoutItem{};
        _moveToEndMenuItem = Controls::MenuFlyoutItem{};
        _exportTabMenuItem = Controls::MenuFlyoutItem{};
        _findMenuItem = Controls::MenuFlyoutItem{};
        _restartConnectionMenuItem = Controls::MenuFlyoutItem{};
        _newSessionHereMenuItem = Controls::MenuFlyoutItem{};
        _newSessionHereSubMenu = Controls::MenuFlyoutSubItem{};
        _forkSessionSubMenu = Controls::MenuFlyoutSubItem{};
        _markUnreadMenuItem = Controls::MenuFlyoutItem{};
        _openInExplorerMenuItem = Controls::MenuFlyoutItem{};
        _triageMoveMenuItem = Controls::MenuFlyoutItem{};
        _favoriteMenuItem = Controls::MenuFlyoutItem{};
        _tagMenuItem = Controls::MenuFlyoutItem{};
        _autoRenameMenuItem = Controls::MenuFlyoutItem{};
        _noteMenuItem = Controls::MenuFlyoutItem{};
        _filterSubMenu = Controls::MenuFlyoutSubItem{};
        _activateSessionMenuItem = Controls::MenuFlyoutItem{};
        _closeOtherTabsMenuItem = Controls::MenuFlyoutItem{};
        _closeTabsBeforeMenuItem = Controls::MenuFlyoutItem{};
        _closeTabsAfterMenuItem = Controls::MenuFlyoutItem{};
        _closeAllTabsMenuItem = Controls::MenuFlyoutItem{};
        _favoriteAndCloseAllTabsMenuItem = Controls::MenuFlyoutItem{};
        _closeSessionsOfSameFolderMenuItem = Controls::MenuFlyoutItem{};
        _closeOtherSessionsOfSameFolderMenuItem = Controls::MenuFlyoutItem{};
        _deactivateSubMenu = Controls::MenuFlyoutSubItem{};
        _deactivateTabMenuItem = Controls::MenuFlyoutItem{};
        _deactivateTabsBeforeMenuItem = Controls::MenuFlyoutItem{};
        _deactivateTabsAfterMenuItem = Controls::MenuFlyoutItem{};
        _deactivateOtherTabsMenuItem = Controls::MenuFlyoutItem{};
        _deactivateSessionsOfSameFolderMenuItem = Controls::MenuFlyoutItem{};
        _deactivateOtherSessionsOfSameFolderMenuItem = Controls::MenuFlyoutItem{};
        _deactivateAllTabsMenuItem = Controls::MenuFlyoutItem{};
        _deactivateIdleTabsMenuItem = Controls::MenuFlyoutItem{};
        _deactivateWaitingTabsMenuItem = Controls::MenuFlyoutItem{};
        _closePaneMenuItem = Controls::MenuFlyoutItem{};
        _moveSubMenu = Controls::MenuFlyoutSubItem{};
        _closeSubMenu = Controls::MenuFlyoutSubItem{};
        _closeTabMenuItem = Controls::MenuFlyoutItem{};
        _renameTabMenuItem = Controls::MenuFlyoutItem{};
        _chooseColorMenuItem = Controls::MenuFlyoutItem{};
        _copySessionSubMenu = Controls::MenuFlyoutSubItem{};
        _showTranscriptMenuItem = Controls::MenuFlyoutItem{};
    }

    // Agentmaster (PRESSURE_POINTS.md item 4, stage 3): see Tab.h.
    void Tab::EnsureContextMenu() noexcept
    {
        if (_contextMenuBuilt || !_contextMenuFlyout)
        {
            return;
        }
        try
        {
            // Set first: a call from inside the build (none today) must never start a second build into the same menu.
            _contextMenuBuilt = true;
            _CreateContextMenu();
            // What was recorded or skipped while the menu did not exist:
            _UpdateMenuItemStates(); // the items that depend on the active pane being a terminal
            _EnableMenuItems(); // the grays that depend on the tab's index (UpdateTabViewIndex skipped them)
            // Close Pane shows only while the tab is split (Split and the pane close keep it current from now on). The
            // color picker's gray needs nothing: the builder reads _colorPickerDisabled.
            _closePaneMenuItem.Visibility(_rootPane && _rootPane->GetLeafPaneCount() > 1 ? WUX::Visibility::Visible : WUX::Visibility::Collapsed);
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"Tab::EnsureContextMenu");
            // A half-built menu must not stay: take its lines out so the next open builds it whole (with fresh members).
            _contextMenuBuilt = false;
            try
            {
                _contextMenuFlyout.Items().Clear();
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"Tab::EnsureContextMenu clearing a failed build");
            }
        }
    }

    // Method Description:
    // - Enable menu items based on tab index and total number of tabs
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    void Tab::_EnableMenuItems()
    {
        // Agentmaster (PRESSURE_POINTS.md item 4, stage 3): no lines before the menu's first open; EnsureContextMenu runs
        // this right after the build, with the index UpdateTabViewIndex recorded.
        if (!_contextMenuBuilt)
        {
            return;
        }
        const auto tabIndex = TabViewIndex();
        const auto numOfTabs = TabViewNumTabs();

        // Agentmaster: enabled only if there is a CLOSABLE other tab — i.e. one besides this tab
        // AND besides the reserved (non-closable) leading tabs. None are reserved today
        // (_reservedLeadingTabs == 0 — the pinned Manager tab that once was one is now a page behind
        // the Home button), so this is upstream's numOfTabs > 1.
        _closeOtherTabsMenuItem.IsEnabled(numOfTabs > _reservedLeadingTabs + 1);

        // Agentmaster: "Close all tabs" / "★ Favorite & close all tabs" — enabled when there is at
        // least one CLOSABLE tab (one past the reserved leading tabs — none today). Since the menu is
        // shown on a tab, that always holds; the gate stays for robustness.
        _closeAllTabsMenuItem.IsEnabled(numOfTabs > _reservedLeadingTabs);
        _favoriteAndCloseAllTabsMenuItem.IsEnabled(numOfTabs > _reservedLeadingTabs);

        // Agentmaster: enabled only if there is a CLOSABLE tab to the left — i.e. a tab past the
        // reserved leading ones (none today, so: not the left-most tab).
        _closeTabsBeforeMenuItem.IsEnabled(tabIndex > _reservedLeadingTabs);

        // enabled if there are other tabs on the right
        _closeTabsAfterMenuItem.IsEnabled(tabIndex < numOfTabs - 1);

        // Agentmaster (deactivate): the strip-position scopes of "Deactivate ▸" follow the SAME index
        // gates as their Close twins above, so an item that could reach no tab is grayed instead of
        // being a silent no-op: "Other Tabs" needs another tab, "Tabs to the Left" a tab on the left,
        // "Tabs to the Right" a tab on the right. These gates know only tab POSITIONS: an enabled item
        // can still park nothing (every tab in its range is a shell, adopted, or already dormant), and
        // the page then logs parked=0. "Deactivate Tab" is gated by the session's own state instead
        // (SetAgentDeactivateState), and the folder + "All Tabs" items always have a candidate (this tab).
        _deactivateOtherTabsMenuItem.IsEnabled(numOfTabs > _reservedLeadingTabs + 1);
        _deactivateTabsBeforeMenuItem.IsEnabled(tabIndex > _reservedLeadingTabs);
        _deactivateTabsAfterMenuItem.IsEnabled(tabIndex < numOfTabs - 1);

        // enabled if not left-most tab
        _moveLeftMenuItem.IsEnabled(tabIndex > 0);

        // enabled if not last tab
        _moveRightMenuItem.IsEnabled(tabIndex < numOfTabs - 1);

        // Agentmaster: "Move to start" enabled unless already left-most; "Move to end" unless last.
        _moveToStartMenuItem.IsEnabled(tabIndex > 0);
        _moveToEndMenuItem.IsEnabled(tabIndex < numOfTabs - 1);
    }

    // Agentmaster (tab color modes — NoColor/"Remove colors"): enable/disable recoloring this tab.
    // Grays the context-menu "Change tab color..." entry and sets _colorPickerDisabled, which
    // AttachColorPicker() honors so the openTabColorPicker action / command-palette path is blocked
    // too. It is a TOGGLE, not a one-shot disable — the mode-aware paint seam
    // (TerminalPage::_ApplySessionTabColor) re-arms it the moment a colored mode repaints the tab,
    // and the page refreshes it at flyout-open (the SetAgentCopyMenuVisible idiom).
    void Tab::SetColorPickerEnabled(bool enabled)
    {
        ASSERT_UI_THREAD();

        _colorPickerDisabled = !enabled;
        // Agentmaster (PRESSURE_POINTS.md item 4, stage 3): before the menu's first open only the flag is kept; the builder
        // grays the line from it.
        if (_chooseColorMenuItem)
        {
            _chooseColorMenuItem.IsEnabled(enabled);
        }
    }

    // Agentmaster: show/hide the "Copy >" submenu (session id / path / branch / launch CLI / summary /
    // transcript). The page resolves whether THIS tab currently hosts a managed agent session and calls
    // this at flyout-open time (a '+' shell tab can become a claude after the menu is built), so the
    // submenu appears exactly where the per-tab overlay's copy button does — only on a linked Claude/Codex
    // tab, never on a plain shell tab.
    void Tab::SetAgentCopyMenuVisible(bool visible, bool isCodex)
    {
        ASSERT_UI_THREAD();

        // Agentmaster (PRESSURE_POINTS.md item 4, stage 3): nothing to set before the menu's first open; the page sets
        // this again at every open (TerminalPage::_PrepareTabContextMenu), right after building the menu.
        if (!_contextMenuBuilt)
        {
            return;
        }

        _copySessionSubMenu.Visibility(visible ? WUX::Visibility::Visible : WUX::Visibility::Collapsed);
        // Agentmaster (transcript overlay): "Show Transcript" sits right below "Copy >" and is session-only
        // for the same reason, so it simply follows the submenu.
        _showTranscriptMenuItem.Visibility(visible ? WUX::Visibility::Visible : WUX::Visibility::Collapsed);
        // Reveal only the launch-CLI item matching this session's agent (meaningful only when the submenu
        // is visible) — Codex CLI for a Codex session, Claude CLI otherwise; never both.
        if (visible)
        {
            if (_copyClaudeCliItem)
            {
                _copyClaudeCliItem.Visibility(isCodex ? WUX::Visibility::Collapsed : WUX::Visibility::Visible);
            }
            if (_copyCodexCliItem)
            {
                _copyCodexCliItem.Visibility(isCodex ? WUX::Visibility::Visible : WUX::Visibility::Collapsed);
            }
            // "Copy Current Prompt" is CLAUDE-only (PENDING_INPUT.md): only Claude renders the ❯
            // rule-wrapped input box the draft is read from, so a Codex tab never offers it.
            if (_copyCurrentPromptItem)
            {
                _copyCurrentPromptItem.Visibility(isCodex ? WUX::Visibility::Collapsed : WUX::Visibility::Visible);
            }
        }
    }

    // Agentmaster: show/hide the "Mark Unread" item. Like SetAgentCopyMenuVisible, the page resolves
    // whether THIS tab hosts a managed agent session and calls this at flyout-open, so the item appears
    // only on a linked Claude/Codex tab (never a plain shell tab).
    void Tab::SetAgentMarkUnreadVisible(bool visible)
    {
        ASSERT_UI_THREAD();

        // Agentmaster (PRESSURE_POINTS.md item 4, stage 3): nothing to set before the menu's first open; the page sets
        // this again at every open (TerminalPage::_PrepareTabContextMenu), right after building the menu.
        if (!_contextMenuBuilt)
        {
            return;
        }

        _markUnreadMenuItem.Visibility(visible ? WUX::Visibility::Visible : WUX::Visibility::Collapsed);
    }

    // Agentmaster: show/hide the "Open In Explorer" item. Like SetAgentMarkUnreadVisible, the page
    // resolves whether THIS tab hosts a managed agent session and calls this at flyout-open, so the item
    // appears only on a linked Claude/Codex tab (never a plain shell tab) — matching
    // where the per-tab overlay's Open Path folder button appears.
    void Tab::SetAgentOpenInExplorerVisible(bool visible)
    {
        ASSERT_UI_THREAD();

        // Agentmaster (PRESSURE_POINTS.md item 4, stage 3): nothing to set before the menu's first open; the page sets
        // this again at every open (TerminalPage::_PrepareTabContextMenu), right after building the menu.
        if (!_contextMenuBuilt)
        {
            return;
        }

        _openInExplorerMenuItem.Visibility(visible ? WUX::Visibility::Visible : WUX::Visibility::Collapsed);
    }

    // Agentmaster (Waiting-for-you + Error triage): show/hide the status-adaptive triage-move item AND set
    // its label + icon by direction. toIdle == this session is Waiting-for-you or Error (offer "Move to
    // Idle/Done", the demote — fromError picks the error-dismissal tooltip); else it is Idle/Done (offer
    // "Move to Waiting-for-you", the plain promote). Page-driven at flyout-open — the page owns the
    // registry state lookup and re-derives the direction from the LIVE state on click. Hidden for the
    // remaining non-triage states (Running / NeedsApproval).
    void Tab::SetAgentTriageMoveState(bool visible, bool toIdle, bool fromError)
    {
        ASSERT_UI_THREAD();

        // Agentmaster (PRESSURE_POINTS.md item 4, stage 3): nothing to set before the menu's first open; the page sets
        // this again at every open (TerminalPage::_PrepareTabContextMenu), right after building the menu.
        if (!_contextMenuBuilt)
        {
            return;
        }

        _triageMoveMenuItem.Visibility(visible ? WUX::Visibility::Visible : WUX::Visibility::Collapsed);
        if (!visible)
        {
            return;
        }
        Controls::FontIcon icon;
        icon.FontFamily(Media::FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
        if (toIdle)
        {
            _triageMoveMenuItem.Text(L"Move to Idle/Done");
            icon.Glyph(L"\xE73E"); // CheckMark — "I've handled this; stop waiting on me / stop flagging this error" (matches the board card)
            if (fromError)
            {
                WUX::Controls::ToolTipService::SetToolTip(_triageMoveMenuItem, box_value(winrt::hstring{ L"Dismiss this errored session to Idle / Done \x2014 acknowledges the error: an API failure, or a turn that a shutdown cut off (it returns to Error if a new one lands)" }));
            }
            else
            {
                WUX::Controls::ToolTipService::SetToolTip(_triageMoveMenuItem, box_value(winrt::hstring{ L"Dismiss this \x201CWaiting-for-you\x201D session to Idle / Done (it returns to Waiting-for-you on its next turn)" }));
            }
        }
        else
        {
            _triageMoveMenuItem.Text(L"Move to Waiting-for-you");
            icon.Glyph(L"\xE823"); // Clock — put it back in the Waiting-for-you column (a plain move)
            WUX::Controls::ToolTipService::SetToolTip(_triageMoveMenuItem, box_value(winrt::hstring{ L"Move this session into the \x201CWaiting-for-you\x201D column \x2014 a plain move (no red-ring flash; unlike \x201CMark Unread\x201D it decays normally)" }));
        }
        _triageMoveMenuItem.Icon(icon);
    }

    // Agentmaster (FAVORITES.md): show/hide the "Favorite" item AND set its label to match the
    // session's current star (Favorite when not starred, Unfavorite when starred). Page-driven at
    // flyout-open — the page owns the SessionStore lookup (IsSessionFavorite) and the toggle.
    void Tab::SetAgentFavoriteState(bool visible, bool isFavorite)
    {
        ASSERT_UI_THREAD();

        // Agentmaster (PRESSURE_POINTS.md item 4, stage 3): nothing to set before the menu's first open; the page sets
        // this again at every open (TerminalPage::_PrepareTabContextMenu), right after building the menu.
        if (!_contextMenuBuilt)
        {
            return;
        }

        _favoriteMenuItem.Visibility(visible ? WUX::Visibility::Visible : WUX::Visibility::Collapsed);
        _favoriteMenuItem.Text(isFavorite ? L"Unfavorite" : L"Favorite");
    }

    // Agentmaster (bookmark tags): show/hide the "Tag" item. Like SetAgentFavoriteState, the page
    // resolves whether THIS tab hosts a managed agent session and calls this at flyout-open, so the
    // item appears only on a linked Claude/Codex tab (never a plain shell tab).
    void Tab::SetAgentTagVisible(bool visible)
    {
        ASSERT_UI_THREAD();

        // Agentmaster (PRESSURE_POINTS.md item 4, stage 3): nothing to set before the menu's first open; the page sets
        // this again at every open (TerminalPage::_PrepareTabContextMenu), right after building the menu.
        if (!_contextMenuBuilt)
        {
            return;
        }

        _tagMenuItem.Visibility(visible ? WUX::Visibility::Visible : WUX::Visibility::Collapsed);
    }

    // Agentmaster (AI_TITLES.md §13): see Tab.h. The tooltip and the AutomationId are written at the first open that shows the
    // item, through the islands-safe helpers, never as a build-time ToolTip per tab (SetAgentNoteState's rule).
    void Tab::SetAgentAutoRenameState(bool visible, bool enabled)
    {
        ASSERT_UI_THREAD();

        // Agentmaster (PRESSURE_POINTS.md item 4, stage 3): nothing to set before the menu's first open; the page sets
        // this again at every open (TerminalPage::_PrepareTabContextMenu), right after building the menu.
        if (!_contextMenuBuilt)
        {
            return;
        }

        _autoRenameMenuItem.Visibility(visible ? WUX::Visibility::Visible : WUX::Visibility::Collapsed);
        if (!visible)
        {
            return; // a shell tab, a Codex session: no tooltip, id or gray to keep current
        }
        _autoRenameMenuItem.IsEnabled(enabled);
        AgentSetTip(_autoRenameMenuItem, kAutoRenameMenuTip);
        AgentSetAutomationId(_autoRenameMenuItem, L"am.tabmenu.autorename");
    }

    // Agentmaster (SESSION_NOTES.md §3a): see Tab.h. The label names the F3 hotkey the way "Rename tab (F2)" names F2 (the
    // user's "mention F3 like we do for Rename tab"), and it says what a click will do: set a first note, or edit the one
    // there. The tooltip and the AutomationId are written here, at the first open that shows the item, through the
    // islands-safe helpers (AgentSetTip keeps its state in one host per thread) — never a build-time ToolTip per tab.
    void Tab::SetAgentNoteState(bool visible, bool hasNote)
    {
        ASSERT_UI_THREAD();

        // Agentmaster (PRESSURE_POINTS.md item 4, stage 3): nothing to set before the menu's first open; the page sets
        // this again at every open (TerminalPage::_PrepareTabContextMenu), right after building the menu.
        if (!_contextMenuBuilt)
        {
            return;
        }

        _noteMenuItem.Visibility(visible ? WUX::Visibility::Visible : WUX::Visibility::Collapsed);
        if (!visible)
        {
            return; // a shell tab: no label, tooltip or id to keep current
        }
        _noteMenuItem.Text(hasNote ? L"Edit Note\x2026 (F3)" : L"Set Note\x2026 (F3)");
        AgentSetTip(_noteMenuItem,
                    hasNote ? L"Edit or remove this session's note \x2014 it shows under the title when you hover the tab or the side panel card's note glyph. F3 opens it on the focused tab."
                            : L"Write a note about this session \x2014 why the tab exists, what it waits for, what comes next. It shows under the title when you hover the tab, and the tab wears a small note glyph. F3 opens it on the focused tab.");
        AgentSetAutomationId(_noteMenuItem, L"am.tabmenu.note");
    }

    // Agentmaster (SIDE_PANEL.md §2l "The tab menu's Filter"): the "Filter ▸" line right under "Tags", handed to the page,
    // which fills its lines, its tooltip and its AutomationId and shows or hides it at every flyout-open
    // (TerminalPage::_SidePanelFillTabFilterMenu) — the lines are the side panel's, built by the page's one Filter-menu
    // builder, so a tab's Filter and a side panel card's can never drift apart. No UI-thread assert: handing out the
    // reference touches no XAML property (the page's fill, on the UI thread, does).
    winrt::Windows::UI::Xaml::Controls::MenuFlyoutSubItem Tab::AgentFilterSubMenu() const noexcept
    {
        return _filterSubMenu;
    }

    // Agentmaster (eager-init): show/hide the "Activate Tab" item — shown ONLY when this tab's managed
    // session is DORMANT (its claude hasn't started: ConnectionState == NotConnected). Page-driven at
    // flyout-open (the page reads the live control state), so a tab that starts mid-session stops offering it.
    void Tab::SetAgentActivateVisible(bool visible)
    {
        ASSERT_UI_THREAD();

        // Agentmaster (PRESSURE_POINTS.md item 4, stage 3): nothing to set before the menu's first open; the page sets
        // this again at every open (TerminalPage::_PrepareTabContextMenu), right after building the menu.
        if (!_contextMenuBuilt)
        {
            return;
        }

        _activateSessionMenuItem.Visibility(visible ? WUX::Visibility::Visible : WUX::Visibility::Collapsed);
    }

    // Agentmaster (deactivate): show/hide the "Deactivate ▸" submenu + gray its "Deactivate Tab" item
    // while THIS session is already dormant (nothing running to stop — "Activate Tab" is the offered
    // verb then; the batch items do not follow this flag since OTHER tabs may be running — the three
    // strip-position ones are gated by tab index in _EnableMenuItems instead). Page-driven at
    // flyout-open beside SetAgentActivateVisible — the two are complementary halves of one toggle: a
    // dormant session offers Activate, a running one offers Deactivate. Hidden for a plain shell
    // tab AND for an ADOPTED session (its ConPTY hosts the user's own shell — not
    // ours to swap a dormant connection into).
    //   visible        — show the whole submenu (true only for a managed, non-adopted session tab).
    //   thisTabDormant — this tab's session has not started; grays "Deactivate Tab" alone.
    // Returns nothing. Throws the WinRT errors of the two property writes; UI thread only (asserted).
    void Tab::SetAgentDeactivateState(bool visible, bool thisTabDormant)
    {
        ASSERT_UI_THREAD();

        // Agentmaster (PRESSURE_POINTS.md item 4, stage 3): nothing to set before the menu's first open; the page sets
        // this again at every open (TerminalPage::_PrepareTabContextMenu), right after building the menu.
        if (!_contextMenuBuilt)
        {
            return;
        }

        _deactivateSubMenu.Visibility(visible ? WUX::Visibility::Visible : WUX::Visibility::Collapsed);
        _deactivateTabMenuItem.IsEnabled(!thisTabDormant);
    }

    // Agentmaster (deactivate — "Deactivate All Idle Tabs"): gray that item while no window holds a tab it would
    // park — see Tab.h. Page-driven at flyout-open right after SetAgentDeactivateState (the page counts the tabs
    // it would park now: this window's, TerminalPage::_StateTabsToDeactivate(Idle), else the other windows',
    // _StateSessionsElsewhere(Idle), which the click's "All windows" answer reaches). Kept apart from that setter
    // so its two callers' contract stays as it was. The page re-checks the states at the click, so a session that
    // changed between the open and the click is judged by its state THEN.
    //   enabled — true when at least one tab of this window or another one would park now.
    // Returns nothing. Throws the WinRT error of the property write; UI thread only (asserted).
    void Tab::SetAgentDeactivateIdleEnabled(bool enabled)
    {
        ASSERT_UI_THREAD();

        // Agentmaster (PRESSURE_POINTS.md item 4, stage 3): nothing to set before the menu's first open; the page sets
        // this again at every open (TerminalPage::_PrepareTabContextMenu), right after building the menu.
        if (!_contextMenuBuilt)
        {
            return;
        }

        _deactivateIdleTabsMenuItem.IsEnabled(enabled);
    }

    // Agentmaster (deactivate — "Deactivate All Waiting-for-you", 2026-11-04): the same gate for the Waiting-for-you
    // item — see Tab.h. Page-driven at flyout-open right after SetAgentDeactivateIdleEnabled, from the same two lists
    // read for SessionState::WaitingForInput (TerminalPage::_AnyStateTabToDeactivate). The click reads them again, so
    // a session that answered or started a turn between the open and the click is judged by its state then.
    //   enabled — true when at least one tab of this window or another one would park now.
    // Returns nothing. Throws the WinRT error of the property write; UI thread only (asserted).
    void Tab::SetAgentDeactivateWaitingEnabled(bool enabled)
    {
        ASSERT_UI_THREAD();

        // Agentmaster (PRESSURE_POINTS.md item 4, stage 3): nothing to set before the menu's first open; the page sets
        // this again at every open (TerminalPage::_PrepareTabContextMenu), right after building the menu.
        if (!_contextMenuBuilt)
        {
            return;
        }

        _deactivateWaitingTabsMenuItem.IsEnabled(enabled);
    }

    // Agentmaster (launch-model picker): choose which "New Session Here" form this tab's context menu
    // shows and (re)populate the submenu form. Page-driven at flyout-open — the page parses the LIVE
    // AppSettings.launchModels (editable in the cog without a restart) and resolves the tab's agent
    // kind. A Codex tab (the models are Claude models — a codex spawn takes no --model) or an EMPTY
    // list keeps the PLAIN item; otherwise the submenu shows: Default + one item per model, every
    // click raising NewSessionHereRequested with its model id ("" for Default) — the page spawns.
    // The rebuild is change-gated on the joined list (_newSessionModelsKey) so the usual flyout-open
    // with an unchanged settings list touches nothing. PRESETS: `addPresets` is the page's "Add
    // presets…" opener, passed only while the user has no preset at all; the submenu then ends with
    // that item. An EMPTY list keeps the plain item even then (a user who cleared the launch models
    // asked for the one-click Default; the other surfaces still offer "Add presets…").
    void Tab::SetNewSessionModels(const std::vector<std::pair<std::wstring, std::wstring>>& models, bool isCodex, std::function<void(std::function<void(winrt::hstring)>)> specify, std::function<void()> addPresets)
    {
        ASSERT_UI_THREAD();

        // Agentmaster (PRESSURE_POINTS.md item 4, stage 3): nothing to set before the menu's first open; the page sets
        // this again at every open (TerminalPage::_PrepareTabContextMenu), right after building the menu.
        if (!_contextMenuBuilt)
        {
            return;
        }

        const bool plain = isCodex || models.empty();
        _newSessionHereMenuItem.Visibility(plain ? WUX::Visibility::Visible : WUX::Visibility::Collapsed);
        _newSessionHereSubMenu.Visibility(plain ? WUX::Visibility::Collapsed : WUX::Visibility::Visible);
        if (plain)
        {
            return; // keep the last-built submenu items around — the key gate makes a flip back free
        }
        std::wstring key;
        for (const auto& [name, id] : models)
        {
            key += name;
            key += L'\x1F'; // unit separator — can't appear in a settings-typed name/id line
            key += id;
            key += L'\x1E';
        }
        // The "Add presets…" item comes and goes with the opener (the user adds or deletes the last preset), and a
        // HIDDEN preset leaves `models` unchanged while taking the item away — so its presence is part of the key.
        key += addPresets ? L"\x1D+add-presets" : L"\x1D";
        if (key == _newSessionModelsKey && _newSessionHereSubMenu.Items().Size() > 0)
        {
            return; // unchanged list — skip the item churn
        }
        _newSessionModelsKey = key;
        _newSessionHereSubMenu.Items().Clear();
        auto weakThis{ get_weak() };
        AgentFillModelPickItems(
            _newSessionHereSubMenu.Items(), models, [weakThis](winrt::hstring model) {
                if (auto tab{ weakThis.get() })
                {
                    tab->NewSessionHereRequested.raise(model);
                }
            },
            specify,
            addPresets);
    }

    // Agentmaster (launch-model picker): the "Fork session" twin of SetNewSessionModels — swap the
    // plain item (WT's repurposed duplicate-tab, whose click dispatches the DuplicateTab action) for
    // the submenu form and (re)populate it. Shown ONLY for a managed CLAUDE tab with a non-empty
    // list: a fork is a launch, so the pick rides `--model <id>` onto the forked session's
    // commandline; a Codex fork takes no --model, and a shell tab's "Fork session" is really a
    // duplicate — both keep the plain item. Submenu picks raise ForkSessionRequested (the page
    // routes to _ForkManagedSessionById with the clicked tab's placement); the plain item keeps its
    // action dispatch, which reaches the same fork seam with model = Default. Change-gated like
    // SetNewSessionModels so an unchanged settings list costs nothing at flyout-open; `addPresets`
    // works as there (the "Add presets…" item while the user has no preset; part of the key).
    void Tab::SetForkSessionModels(const std::vector<std::pair<std::wstring, std::wstring>>& models, bool isManagedClaude, std::function<void(std::function<void(winrt::hstring)>)> specify, std::function<void()> addPresets)
    {
        ASSERT_UI_THREAD();

        // Agentmaster (PRESSURE_POINTS.md item 4, stage 3): nothing to set before the menu's first open; the page sets
        // this again at every open (TerminalPage::_PrepareTabContextMenu), right after building the menu.
        if (!_contextMenuBuilt)
        {
            return;
        }

        const bool plain = !isManagedClaude || models.empty();
        _duplicateTabMenuItem.Visibility(plain ? WUX::Visibility::Visible : WUX::Visibility::Collapsed);
        _forkSessionSubMenu.Visibility(plain ? WUX::Visibility::Collapsed : WUX::Visibility::Visible);
        if (plain)
        {
            return; // keep the last-built submenu items around — the key gate makes a flip back free
        }
        std::wstring key;
        for (const auto& [name, id] : models)
        {
            key += name;
            key += L'\x1F'; // unit separator — can't appear in a settings-typed name/id line
            key += id;
            key += L'\x1E';
        }
        key += addPresets ? L"\x1D+add-presets" : L"\x1D"; // the "Add presets…" item's presence (see SetNewSessionModels)
        if (key == _forkModelsKey && _forkSessionSubMenu.Items().Size() > 0)
        {
            return; // unchanged list — skip the item churn
        }
        _forkModelsKey = key;
        _forkSessionSubMenu.Items().Clear();
        auto weakThis{ get_weak() };
        AgentFillModelPickItems(
            _forkSessionSubMenu.Items(), models, [weakThis](winrt::hstring model) {
                if (auto tab{ weakThis.get() })
                {
                    tab->ForkSessionRequested.raise(model);
                }
            },
            specify,
            addPresets);
    }

    // Agentmaster (FAVORITES.md): show/hide the "★ Favorite & close all tabs" close-submenu item. Unlike
    // the per-tab favorite (gated on THIS tab being a session), this is a WINDOW-scope action, so the page
    // shows it when the window hosts >=1 managed session — there is nothing to favorite otherwise. Built
    // collapsed in _AppendCloseMenuItems; the page calls this at flyout-open (alongside SetAgentFavoriteState).
    void Tab::SetFavoriteAndCloseAllVisible(bool visible)
    {
        ASSERT_UI_THREAD();

        // Agentmaster (PRESSURE_POINTS.md item 4, stage 3): nothing to set before the menu's first open; the page sets
        // this again at every open (TerminalPage::_PrepareTabContextMenu), right after building the menu.
        if (!_contextMenuBuilt)
        {
            return;
        }

        _favoriteAndCloseAllTabsMenuItem.Visibility(visible ? WUX::Visibility::Visible : WUX::Visibility::Collapsed);
    }

    // Agentmaster: show/hide the "Close ▸ Of Same Folder" + "Other of Same Folder" close-submenu items.
    // Managed agent-session tabs only (they close every live session sharing THIS session's effective
    // work dir — a shell tab has no session/folder). Built collapsed in _AppendCloseMenuItems;
    // the page calls this at flyout-open (alongside SetAgentOpenInExplorerVisible etc.).
    void Tab::SetAgentFolderCloseVisible(bool visible)
    {
        ASSERT_UI_THREAD();

        // Agentmaster (PRESSURE_POINTS.md item 4, stage 3): nothing to set before the menu's first open; the page sets
        // this again at every open (TerminalPage::_PrepareTabContextMenu), right after building the menu.
        if (!_contextMenuBuilt)
        {
            return;
        }

        const auto vis = visible ? WUX::Visibility::Visible : WUX::Visibility::Collapsed;
        _closeSessionsOfSameFolderMenuItem.Visibility(vis);
        _closeOtherSessionsOfSameFolderMenuItem.Visibility(vis);
    }

    void Tab::UpdateTabViewIndex(const uint32_t idx, const uint32_t numTabs, const uint32_t reservedLeading)
    {
        ASSERT_UI_THREAD();

        TabViewIndex(idx);
        TabViewNumTabs(numTabs);
        _reservedLeadingTabs = reservedLeading; // Agentmaster
        _EnableMenuItems();
        _UpdateSwitchToTabKeyChord();
    }

    // Method Description:
    // Returns the tab color, if any
    // Arguments:
    // - <none>
    // Return Value:
    // - The tab's color, if any
    std::optional<winrt::Windows::UI::Color> Tab::GetTabColor()
    {
        ASSERT_UI_THREAD();

        std::optional<winrt::Windows::UI::Color> contentTabColor;
        if (const auto& content{ GetActiveContent() })
        {
            if (const auto color = content.TabColor())
            {
                contentTabColor = color.Value();
            }
        }

        // A Tab's color will be the result of layering a variety of sources,
        // from the bottom up:
        //
        // Color                |             | Set by
        // -------------------- | --          | --
        // Runtime Color        | _optional_  | Color Picker / `setTabColor` action
        // Content Tab Color    | _optional_  | Profile's `tabColor`, or a color set by VT (whatever the tab's content wants)
        // Theme Tab Background | _optional_  | `tab.backgroundColor` in the theme (handled in _RecalculateAndApplyTabColor)
        // Tab Default Color    | **default** | TabView in XAML
        //
        // coalesce will get us the first of these values that's
        // actually set, with nullopt being our sentinel for "use the default
        // tabview color" (and clear out any colors we've set).

        return til::coalesce(_runtimeTabColor,
                             contentTabColor,
                             std::optional<Windows::UI::Color>(std::nullopt));
    }

    // Method Description:
    // - Sets the runtime tab background color to the color chosen by the user
    // - Sets the tab foreground color depending on the luminance of
    // the background color
    // Arguments:
    // - color: the color the user picked for their tab
    // Return Value:
    // - <none>
    void Tab::SetRuntimeTabColor(const winrt::Windows::UI::Color& color)
    {
        ASSERT_UI_THREAD();

        _runtimeTabColor.emplace(color);
        _RecalculateAndApplyTabColor();
        _tabStatus.TabColorIndicator(color);
        TabColorChanged.raise(); // Agentmaster: propagate to same-dir tabs + persist (per-dir color)
    }

    // Method Description:
    // - Clear the custom runtime color of the tab, if any color is set. This
    //   will re-apply whatever the tab's base color should be (either the color
    //   from the control, the theme, or the default tab color.)
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    void Tab::ResetRuntimeTabColor()
    {
        ASSERT_UI_THREAD();

        _runtimeTabColor.reset();
        _RecalculateAndApplyTabColor();
        _tabStatus.TabColorIndicator(GetTabColor().value_or(Windows::UI::Colors::Transparent()));
        TabColorChanged.raise(); // Agentmaster: propagate the reset to same-dir tabs + drop the persisted color
    }

    // Agentmaster (tab color modes — NoColor/"Remove colors"): park (suspended=true) or restore
    // (false) this tab's runtime color. Parking sheds the VISUAL exactly like ResetRuntimeTabColor
    // but keeps the value in _suspendedTabColor, so persistence (GetPersistableTabColor /
    // BuildStartupActions' setColor fold) still records the color the tab HAD — the mode never
    // voids anything — and leaving the mode brings it back. Deliberately raises NO TabColorChanged
    // in either direction: nothing conceptually changed (the color is parked, not removed), the
    // page's color-changed handler is what CALLS this (re-entrancy would loop), and the restore is
    // immediately followed by the mode repaint for managed tabs anyway. Both directions are no-ops
    // when there's nothing to park/restore, so strip-wide sweeps are idempotent. A color set while
    // parked (runtime non-empty on resume) wins over the parked one — latest intent rules.
    void Tab::SetTabColorSuspended(bool suspended)
    {
        ASSERT_UI_THREAD();

        if (suspended)
        {
            if (_runtimeTabColor)
            {
                _suspendedTabColor = _runtimeTabColor;
                _runtimeTabColor.reset();
                _RecalculateAndApplyTabColor();
                _tabStatus.TabColorIndicator(GetTabColor().value_or(Windows::UI::Colors::Transparent()));
            }
        }
        else if (_suspendedTabColor)
        {
            if (!_runtimeTabColor)
            {
                _runtimeTabColor = _suspendedTabColor;
                _RecalculateAndApplyTabColor();
                _tabStatus.TabColorIndicator(GetTabColor().value_or(Windows::UI::Colors::Transparent()));
            }
            _suspendedTabColor.reset();
        }
    }

    winrt::Windows::UI::Xaml::Media::Brush Tab::_BackgroundBrush()
    {
        Media::Brush terminalBrush{ nullptr };
        if (const auto& c{ GetActiveContent() })
        {
            terminalBrush = c.BackgroundBrush();
        }
        return terminalBrush;
    }

    // - Get the total number of leaf panes in this tab. This will be the number
    //   of actual controls hosted by this tab.
    // Arguments:
    // - <none>
    // Return Value:
    // - The total number of leaf panes hosted by this tab.
    int Tab::GetLeafPaneCount() const noexcept
    {
        ASSERT_UI_THREAD();

        return _rootPane->GetLeafPaneCount();
    }

    // Method Description:
    // - Calculate if a split is possible with the given direction and size.
    // - Converts Automatic splits to an appropriate direction depending on space.
    // Arguments:
    // - splitType: what direction to split.
    // - splitSize: how big the new split should be.
    // - availableSpace: how much space there is to work with.
    // Return value:
    // - This will return nullopt if a split of the given size/direction was not possible,
    //   or it will return the split direction with automatic converted to a cardinal direction.
    std::optional<SplitDirection> Tab::PreCalculateCanSplit(SplitDirection splitType,
                                                            const float splitSize,
                                                            winrt::Windows::Foundation::Size availableSpace) const
    {
        ASSERT_UI_THREAD();

        return _rootPane->PreCalculateCanSplit(_activePane, splitType, splitSize, availableSpace).value_or(std::nullopt);
    }

    // Method Description:
    // - Updates the zoomed pane when the focus changes
    // Arguments:
    // - newFocus: the new pane to be zoomed
    // Return Value:
    // - <none>
    void Tab::UpdateZoom(std::shared_ptr<Pane> newFocus)
    {
        ASSERT_UI_THREAD();

        // clear the existing content so the old zoomed pane can be added back to the root tree
        Content(nullptr);
        _rootPane->Restore(_zoomedPane);
        _zoomedPane = newFocus;
        _rootPane->Maximize(_zoomedPane);
        Content(_zoomedPane->GetRootElement());
    }

    // Method Description:
    // - Toggle our zoom state.
    //   * If we're not zoomed, then zoom the active pane, making it take the
    //     full size of the tab. We'll achieve this by changing our response to
    //     Tab::GetTabContent, so that it'll return the zoomed pane only.
    //   *  If we're currently zoomed on a pane, un-zoom that pane.
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    void Tab::ToggleZoom()
    {
        ASSERT_UI_THREAD();

        if (_zoomedPane)
        {
            ExitZoom();
        }
        else
        {
            EnterZoom();
        }
    }

    void Tab::EnterZoom()
    {
        ASSERT_UI_THREAD();

        // Clear the content first, because with parent focusing it is possible
        // to zoom the root pane, but setting the content will not trigger the
        // property changed event since it is the same and you would end up with
        // an empty tab.
        Content(nullptr);
        _zoomedPane = _activePane;
        _rootPane->Maximize(_zoomedPane);
        // Update the tab header to show the magnifying glass
        _tabStatus.IsPaneZoomed(true);
        Content(_zoomedPane->GetRootElement());
    }
    void Tab::ExitZoom()
    {
        ASSERT_UI_THREAD();

        Content(nullptr);
        _rootPane->Restore(_zoomedPane);
        _zoomedPane = nullptr;
        // Update the tab header to hide the magnifying glass
        _tabStatus.IsPaneZoomed(false);
        Content(_rootPane->GetRootElement());
    }

    bool Tab::IsZoomed()
    {
        ASSERT_UI_THREAD();

        return _zoomedPane != nullptr;
    }

    TermControl _termControlFromPane(const auto& pane)
    {
        if (const auto content{ pane->GetContent() })
        {
            if (const auto termContent{ content.try_as<winrt::TerminalApp::TerminalPaneContent>() })
            {
                return termContent.GetTermControl();
            }
        }
        return nullptr;
    }

    // Method Description:
    // - Toggle read-only mode on the active pane
    // - If a parent pane is selected, this will ensure that all children have
    //   the same read-only status.
    void Tab::TogglePaneReadOnly()
    {
        ASSERT_UI_THREAD();

        auto hasReadOnly = false;
        auto allReadOnly = true;
        _activePane->WalkTree([&](const auto& p) {
            if (const auto& control{ _termControlFromPane(p) })
            {
                hasReadOnly |= control.ReadOnly();
                allReadOnly &= control.ReadOnly();
            }
        });
        _activePane->WalkTree([&](const auto& p) {
            if (const auto& control{ _termControlFromPane(p) })
            {
                // If all controls have the same read only state then just toggle
                if (allReadOnly || !hasReadOnly)
                {
                    control.ToggleReadOnly();
                }
                // otherwise set to all read only.
                else if (!control.ReadOnly())
                {
                    control.ToggleReadOnly();
                }
            }
        });
    }

    // Method Description:
    // - Set read-only mode on the active pane
    // - If a parent pane is selected, this will ensure that all children have
    //   the same read-only status.
    void Tab::SetPaneReadOnly(const bool readOnlyState)
    {
        auto hasReadOnly = false;
        auto allReadOnly = true;
        _activePane->WalkTree([&](const auto& p) {
            if (const auto& control{ _termControlFromPane(p) })
            {
                hasReadOnly |= control.ReadOnly();
                allReadOnly &= control.ReadOnly();
            }
        });
        _activePane->WalkTree([&](const auto& p) {
            if (const auto& control{ _termControlFromPane(p) })
            {
                // If all controls have the same read only state then just disable
                if (allReadOnly || !hasReadOnly)
                {
                    control.SetReadOnly(readOnlyState);
                }
                // otherwise set to all read only.
                else if (!control.ReadOnly())
                {
                    control.SetReadOnly(readOnlyState);
                }
            }
        });
    }

    // Method Description:
    // - Calculates if the tab is read-only.
    // The tab is considered read-only if one of the panes is read-only.
    // If, after the calculation, the tab is read-only we hide the close button on the tab view item
    void Tab::_RecalculateAndApplyReadOnly()
    {
        const auto control = GetActiveTerminalControl();
        if (control)
        {
            const auto isReadOnlyActive = control.ReadOnly();
            _tabStatus.IsReadOnlyActive(isReadOnlyActive);
        }

        ReadOnly(_rootPane->ContainsReadOnly());
        _updateIsClosable();

        // Update all the visuals on all our panes, so they can update their
        // border colors accordingly.
        _rootPane->WalkTree([](const auto& p) { p->UpdateVisuals(); });
    }

    std::shared_ptr<Pane> Tab::GetActivePane() const
    {
        ASSERT_UI_THREAD();

        return _activePane;
    }

    // Method Description:
    // - Creates a text for the title run in the tool tip by returning tab title
    // or <profile name>: <tab title> if the profile name differs from the title
    // Arguments:
    // - <none>
    // Return Value:
    // - The value to populate in the title run of the tool tip
    winrt::hstring Tab::_CreateToolTipTitle()
    {
        if (const auto profile{ GetFocusedProfile() })
        {
            const auto profileName{ profile.Name() };
            if (profileName != Title())
            {
                return til::hstring_format(FMT_COMPILE(L"{}: {}"), profileName, Title());
            }
        }

        return Title();
    }

    // Method Description:
    // - Toggle broadcasting input to all the panes in this tab.
    void Tab::ToggleBroadcastInput()
    {
        const bool newIsBroadcasting = !_tabStatus.IsInputBroadcastActive();
        _tabStatus.IsInputBroadcastActive(newIsBroadcasting);
        _rootPane->EnableBroadcast(newIsBroadcasting);

        auto weakThis{ get_weak() };

        // When we change the state of broadcasting, add or remove event
        // handlers appropriately, so that controls won't be propagating events
        // needlessly if no one is listening.

        _rootPane->WalkTree([&](const auto& p) {
            const auto paneId = p->Id();
            if (!paneId.has_value())
            {
                return;
            }
            if (const auto& control{ _termControlFromPane(p) })
            {
                auto it = _contentEvents.find(*paneId);
                if (it != _contentEvents.end())
                {
                    auto& events = it->second;

                    // Always clear out old ones, just in case.
                    events.KeySent.revoke();
                    events.CharSent.revoke();
                    events.StringSent.revoke();

                    // Agentmaster: a managed Claude pane is neither a broadcast SINK (skipped in
                    // Pane::Broadcast*) nor a SOURCE — don't wire its KeySent/CharSent/StringSent, so its
                    // input is never echoed into sibling shells. Its stdin is the orchestrator's alone.
                    if (newIsBroadcasting && !p->IsAgentManaged())
                    {
                        _addBroadcastHandlers(control, events);
                    }
                }
            }
        });
    }

    void Tab::_addBroadcastHandlers(const TermControl& termControl, ContentEventTokens& events)
    {
        auto weakThis{ get_weak() };
        // ADD EVENT HANDLERS HERE
        events.KeySent = termControl.KeySent(winrt::auto_revoke, [weakThis](auto&& sender, auto&& e) {
            if (const auto tab{ weakThis.get() })
            {
                if (tab->_tabStatus.IsInputBroadcastActive())
                {
                    tab->_rootPane->BroadcastKey(sender.try_as<TermControl>(),
                                                 e.VKey(),
                                                 e.ScanCode(),
                                                 e.Modifiers(),
                                                 e.KeyDown());
                }
            }
        });

        events.CharSent = termControl.CharSent(winrt::auto_revoke, [weakThis](auto&& sender, auto&& e) {
            if (const auto tab{ weakThis.get() })
            {
                if (tab->_tabStatus.IsInputBroadcastActive())
                {
                    tab->_rootPane->BroadcastChar(sender.try_as<TermControl>(),
                                                  e.Character(),
                                                  e.ScanCode(),
                                                  e.Modifiers());
                }
            }
        });

        events.StringSent = termControl.StringSent(winrt::auto_revoke, [weakThis](auto&& sender, auto&& e) {
            if (const auto tab{ weakThis.get() })
            {
                if (tab->_tabStatus.IsInputBroadcastActive())
                {
                    tab->_rootPane->BroadcastString(sender.try_as<TermControl>(),
                                                    e.Text());
                }
            }
        });
    }

    void Tab::ThemeColor(const winrt::Microsoft::Terminal::Settings::Model::ThemeColor& focused,
                         const winrt::Microsoft::Terminal::Settings::Model::ThemeColor& unfocused,
                         const til::color& tabRowColor)
    {
        ASSERT_UI_THREAD();

        // Agentmaster: input-equality gate. TerminalPage::_updateThemeColors calls this for EVERY
        // tab on every BackgroundBrush raise / selection change / window (de)activation, and the
        // recalc's tail (the resource-dictionary rewrite + _RefreshVisualState's triple theme flip)
        // made those passes tabs-quadratic at fleet scale (the 2026-08-14 RDP freeze). The
        // ThemeColor objects are stable for a loaded Theme — a settings reload mints new instances —
        // so pointer equality on them plus the tab-row color is exactly "nothing changed".
        // ⚠ A theme color of type TerminalBackground evaluates against the tab's OWN control brush,
        // which can change while these three inputs don't — never skip that shape (a runtime/profile
        // tab color pins the render and re-enables the skip; the recalc it falls through to is then
        // still bounded by _ApplyTabColorOnUIThread's output-equality gate).
        if (_themeColorSeeded && _themeColor == focused && _unfocusedThemeColor == unfocused && _tabRowColor == tabRowColor)
        {
            using winrt::Microsoft::Terminal::Settings::Model::ThemeColorType;
            const bool followsTerminalBrush = !GetTabColor().has_value() &&
                                              ((focused && focused.ColorType() == ThemeColorType::TerminalBackground) ||
                                               (unfocused && unfocused.ColorType() == ThemeColorType::TerminalBackground));
            if (!followsTerminalBrush)
            {
                return;
            }
        }
        _themeColorSeeded = true;

        _themeColor = focused;
        _unfocusedThemeColor = unfocused;
        _tabRowColor = tabRowColor;
        _RecalculateAndApplyTabColor();
    }

    // Method Description:
    // - This function dispatches a function to the UI thread to recalculate
    //   what this tab's current background color should be. If a color is set,
    //   it will apply the given color to the tab's background. Otherwise, it
    //   will clear the tab's background color.
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    void Tab::_RecalculateAndApplyTabColor()
    {
        // GetTabColor will return the color set by the color picker, or the
        // color specified in the profile. If neither of those were set,
        // then look to _themeColor to see if there's a value there.
        // Otherwise, clear our color, falling back to the TabView defaults.
        const auto currentColor = GetTabColor();
        if (currentColor.has_value())
        {
            _ApplyTabColorOnUIThread(currentColor.value());
        }
        else if (_themeColor != nullptr)
        {
            // Safely get the active control's brush.
            const Media::Brush terminalBrush{ _BackgroundBrush() };

            if (const auto themeBrush{ _themeColor.Evaluate(Application::Current().Resources(), terminalBrush, false) })
            {
                // ThemeColor.Evaluate will get us a Brush (because the
                // TermControl could have an acrylic BG, for example). Take
                // that brush, and get the color out of it. We don't really
                // want to have the tab items themselves be acrylic.
                _ApplyTabColorOnUIThread(til::color{ ThemeColor::ColorFromBrush(themeBrush) });
            }
            else
            {
                _ClearTabBackgroundColor();
            }
        }
        else
        {
            _ClearTabBackgroundColor();
        }
    }

    // Agentmaster (PENDING_INPUT.md): the tab's CURRENT effective header background. WT renders a colored
    // tab very differently by state (_ApplyTabColorOnUIThread): a SELECTED tab uses the full color, a
    // DESELECTED tab uses it at 30% opacity layered over the tab-row color (much darker), and it picks a
    // contrasting text color for each. The pending-dots indicator reads THIS so its light/dark pick follows
    // the same selected/unselected light/dark shift the tab itself has — otherwise the dots, always
    // contrasted against the full color, wash out on an unfocused (deselected) colored tab.
    winrt::Windows::UI::Color Tab::CurrentEffectiveTabBackground(const winrt::Windows::UI::Color& fallbackSource)
    {
        ASSERT_UI_THREAD();

        const auto tabColor = GetTabColor();
        const til::color source{ tabColor.has_value() ? til::color{ tabColor.value() } : til::color{ fallbackSource } };

        const auto item = TabViewItem();
        const bool selected = item && item.IsSelected();

        // Mirror _ApplyTabColorOnUIThread: selected => the full color; deselected => the color at 30%
        // (alpha 77) opacity. Both layered over the tab-row color, so the result is the actual lightness
        // drawn behind the header (a transparent deselected tint reveals the darker row beneath).
        const til::color effective = selected ? source.layer_over(_tabRowColor) :
                                                source.with_alpha(77).layer_over(_tabRowColor);
        return effective;
    }

    // Method Description:
    // - Applies the given color to the background of this tab's TabViewItem.
    // - Sets the tab foreground color depending on the luminance of
    // the background color
    // - This method should only be called on the UI thread.
    // Arguments:
    // - uiColor: the color the user picked for their tab
    // Return Value:
    // - <none>
    void Tab::_ApplyTabColorOnUIThread(const winrt::Windows::UI::Color& uiColor)
    {
        constexpr auto lightnessThreshold = 0.6f;
        const til::color color{ uiColor };
        // Agentmaster (UI_THREAD.md §20d): up to the output-equality gate below this function works on plain COLOR
        // VALUES only; its eight brushes are made after the gate. `Media::SolidColorBrush b{}` creates a XAML object, and
        // every window (de)activation changes the tab-row color and so reaches this for every tab of the window (~960 in
        // production's big window): made up front, eight brushes per tab were created and — the gate finding nothing changed
        // — destroyed again, each destruction a linear search of XAML's process-wide event table (CEventManager::RemoveObject,
        // 69 % of the re-theme's samples; ~7,700 brushes and 50-100 ms of the UI thread per window per Alt+Tab, measured on
        // 0.8.0.21). A change of key still builds and inserts exactly the brushes it did before.

        // calculate the luminance of the current color and select a font
        // color based on that
        // see https://www.w3.org/TR/WCAG20/#relativeluminancedef
        const bool tabColorIsLight = ColorFix::GetLightness(color) >= lightnessThreshold;
        auto subtleFillColorSecondary = tabColorIsLight ? winrt::Windows::UI::Colors::Black() : winrt::Windows::UI::Colors::White();
        subtleFillColorSecondary.A = tabColorIsLight ? 0x09 : 0x0F;
        auto subtleFillColorTertiary = tabColorIsLight ? winrt::Windows::UI::Colors::Black() : winrt::Windows::UI::Colors::White();
        subtleFillColorTertiary.A = tabColorIsLight ? 0x06 : 0x0A;

        // The tab font should be based on the evaluated appearance of the tab color layered on tab row.
        const auto layeredTabColor = color.layer_over(_tabRowColor);
        // Agentmaster: the first of the only two ways the tab-row color reaches this tab's brushes (a black or
        // white selected font); kept as a bool for the output-equality key below.
        const bool fontIsDark = ColorFix::GetLightness(layeredTabColor) >= lightnessThreshold;
        const auto fontColor = fontIsDark ? winrt::Windows::UI::Colors::Black() : winrt::Windows::UI::Colors::White();
        auto secondaryFontColor = fontColor;
        // For the alpha values see: https://github.com/microsoft/microsoft-ui-xaml/blob/7a33ad772d77d908aa6b316ec24e6d2eb3ebf571/dev/CommonStyles/Common_themeresources_any.xaml#L269
        // (dark text, 0x9E) and #L14 (light text, 0xC5).
        secondaryFontColor.A = fontIsDark ? 0x9E : 0xC5;

        // Start with the current tab color, set to Opacity=.3
        auto deselectedTabColor = color.with_alpha(77); // 255 * .3 = 77

        // If we DON'T have a color set from the color picker, or the profile's
        // tabColor, but if we have an unfocused color in the theme, use the
        // unfocused theme color here instead.
        if (!GetTabColor().has_value() &&
            _unfocusedThemeColor != nullptr)
        {
            // Safely get the active control's brush.
            const Media::Brush terminalBrush{ _BackgroundBrush() };

            // Get the color of the brush.
            if (const auto themeBrush{ _unfocusedThemeColor.Evaluate(Application::Current().Resources(), terminalBrush, false) })
            {
                // We did figure out the brush. Get the color out of it. If it
                // was "accent" or "terminalBackground", then we're gonna set
                // the alpha to .3 manually here.
                // (ThemeColor::UnfocusedTabOpacity will do this for us). If the
                // user sets both unfocused and focused tab.background to
                // terminalBackground, this will allow for some differentiation
                // (and is generally just sensible).
                deselectedTabColor = til::color{ ThemeColor::ColorFromBrush(themeBrush) }.with_alpha(_unfocusedThemeColor.UnfocusedTabOpacity());
            }
        }

        // Agentmaster: the second way the tab-row color reaches the brushes (a black or white font on a
        // DESELECTED tab, whose translucent color shows the row through it); computed here, ahead of the
        // gate, for the key. The upstream comment where it is used below says why the row matters.
        const auto deselectedActualColor = deselectedTabColor.layer_over(_tabRowColor);
        const bool deselectedFontIsDark = ColorFix::GetLightness(deselectedActualColor) >= lightnessThreshold;

        // Agentmaster: output-equality gate. Everything inserted below derives from exactly
        // (color, deselectedTabColor, fontIsDark, deselectedFontIsDark) — deselectedTabColor already folds
        // in the unfocused-theme evaluation over the control's brush, so a control-background change
        // lands in the key. An identical key would re-insert ~20 identical brushes and run
        // _RefreshVisualState's RequestedTheme Light→Dark→restore flip + two animated
        // VisualStateManager transitions — the per-tab constant that made settings-reload ×
        // tabs quadratic work freeze the app at fleet scale (the 2026-08-14 RDP freeze).
        // The key holds the two font picks, NOT the raw tab-row color: the default "dark" theme gives the
        // row a different color unfocused (#333333) than focused (TabViewBackground), so a key holding the
        // row color changed for EVERY tab at every window (de)activation, and each of a 600-tab window's tabs
        // paid the whole apply twice per window switch (2026-11-13, production at 926 sessions: half of the UI
        // thread's busy time in _ApplyTabThemeColorsChunk → _RefreshVisualState → RequestedTheme, tab
        // switches and new tabs waiting seconds behind it). A row change that flips no font pick leaves every
        // brush identical, so it now costs this comparison. The picks ride in a til::color's red and green
        // bytes (1 = a dark font) so _lastAppliedTabColorKey keeps its type (no Tab layout change).
        const std::array<til::color, 3> applyKey{ color, deselectedTabColor,
                                                  til::color{ static_cast<uint8_t>(fontIsDark ? 1 : 0), static_cast<uint8_t>(deselectedFontIsDark ? 1 : 0), 0, 0 } };
        if (_lastAppliedTabColorKey == applyKey)
        {
            return;
        }
        _lastAppliedTabColorKey = applyKey;
        _tabColorCleared = false;

        // Agentmaster (UI_THREAD.md §20d): the brushes, made only now that the key changed (see the top of this function).
        Media::SolidColorBrush selectedTabBrush{};
        selectedTabBrush.Color(color);
        Media::SolidColorBrush fontBrush{};
        fontBrush.Color(fontColor);
        Media::SolidColorBrush secondaryFontBrush{};
        secondaryFontBrush.Color(secondaryFontColor);
        Media::SolidColorBrush subtleFillColorSecondaryBrush{};
        subtleFillColorSecondaryBrush.Color(subtleFillColorSecondary);
        Media::SolidColorBrush subtleFillColorTertiaryBrush{};
        subtleFillColorTertiaryBrush.Color(subtleFillColorTertiary);

        // currently if a tab has a custom color, a deselected state is
        // signified by using the same color with a bit of transparency
        Media::SolidColorBrush deselectedTabBrush{};
        deselectedTabBrush.Color(deselectedTabColor.with_alpha(255));
        deselectedTabBrush.Opacity(deselectedTabColor.a / 255.f);

        Media::SolidColorBrush hoverTabBrush{};
        hoverTabBrush.Color(color);
        hoverTabBrush.Opacity(0.6);

        // Account for the color of the tab row when setting the color of text
        // on inactive tabs. Consider:
        // * black active tabs
        // * on a white tab row
        // * with a transparent inactive tab color
        //
        // We don't want that to result in white text on a white tab row for
        // inactive tabs.
        // Agentmaster: decided above the output-equality gate (deselectedFontIsDark), from the same
        // deselectedActualColor, because the pick is part of the gate's key.
        Media::SolidColorBrush deselectedFontBrush{};
        deselectedFontBrush.Color(deselectedFontIsDark ? winrt::Windows::UI::Colors::Black() : winrt::Windows::UI::Colors::White());

        // Add the empty theme dictionaries
        const auto& tabItemThemeResources{ TabViewItem().Resources().ThemeDictionaries() };
        ResourceDictionary lightThemeDictionary;
        ResourceDictionary darkThemeDictionary;
        ResourceDictionary highContrastThemeDictionary;
        tabItemThemeResources.Insert(winrt::box_value(L"Light"), lightThemeDictionary);
        tabItemThemeResources.Insert(winrt::box_value(L"Dark"), darkThemeDictionary);
        tabItemThemeResources.Insert(winrt::box_value(L"HighContrast"), highContrastThemeDictionary);

        // Apply the color to the tab
        TabViewItem().Background(deselectedTabBrush);

        // Now actually set the resources we want in them.
        // Before, we used to put these on the ResourceDictionary directly.
        // However, HighContrast mode may require some adjustments. So let's just add
        //   all three so we can make those adjustments on the HighContrast version.
        for (const auto& [k, v] : tabItemThemeResources)
        {
            const bool isHighContrast = winrt::unbox_value<hstring>(k) == L"HighContrast";
            const auto& currentDictionary = v.as<ResourceDictionary>();

            // TabViewItem.Background
            currentDictionary.Insert(winrt::box_value(L"TabViewItemHeaderBackground"), selectedTabBrush);
            currentDictionary.Insert(winrt::box_value(L"TabViewItemHeaderBackgroundSelected"), selectedTabBrush);
            currentDictionary.Insert(winrt::box_value(L"TabViewItemHeaderBackgroundPointerOver"), isHighContrast ? fontBrush : hoverTabBrush);
            currentDictionary.Insert(winrt::box_value(L"TabViewItemHeaderBackgroundPressed"), selectedTabBrush);

            // TabViewItem.Foreground (aka text)
            currentDictionary.Insert(winrt::box_value(L"TabViewItemHeaderForeground"), deselectedFontBrush);
            currentDictionary.Insert(winrt::box_value(L"TabViewItemHeaderForegroundSelected"), fontBrush);
            currentDictionary.Insert(winrt::box_value(L"TabViewItemHeaderForegroundPointerOver"), isHighContrast ? selectedTabBrush : fontBrush);
            currentDictionary.Insert(winrt::box_value(L"TabViewItemHeaderForegroundPressed"), fontBrush);

            // TabViewItem.CloseButton.Foreground (aka X)
            currentDictionary.Insert(winrt::box_value(L"TabViewItemHeaderCloseButtonForeground"), deselectedFontBrush);
            currentDictionary.Insert(winrt::box_value(L"TabViewItemHeaderCloseButtonForegroundPressed"), isHighContrast ? deselectedFontBrush : secondaryFontBrush);
            currentDictionary.Insert(winrt::box_value(L"TabViewItemHeaderCloseButtonForegroundPointerOver"), isHighContrast ? deselectedFontBrush : fontBrush);

            // TabViewItem.CloseButton.Foreground _when_ interacting with the tab
            currentDictionary.Insert(winrt::box_value(L"TabViewItemHeaderPressedCloseButtonForeground"), fontBrush);
            currentDictionary.Insert(winrt::box_value(L"TabViewItemHeaderPointerOverCloseButtonForeground"), isHighContrast ? selectedTabBrush : fontBrush);
            currentDictionary.Insert(winrt::box_value(L"TabViewItemHeaderSelectedCloseButtonForeground"), fontBrush);

            // TabViewItem.CloseButton.Background (aka X button)
            currentDictionary.Insert(winrt::box_value(L"TabViewItemHeaderCloseButtonBackgroundPressed"), isHighContrast ? selectedTabBrush : subtleFillColorTertiaryBrush);
            currentDictionary.Insert(winrt::box_value(L"TabViewItemHeaderCloseButtonBackgroundPointerOver"), isHighContrast ? selectedTabBrush : subtleFillColorSecondaryBrush);

            // A few miscellaneous resources that WinUI said may be removed in the future
            currentDictionary.Insert(winrt::box_value(L"TabViewButtonForegroundActiveTab"), fontBrush);
            currentDictionary.Insert(winrt::box_value(L"TabViewButtonForegroundPressed"), fontBrush);
            currentDictionary.Insert(winrt::box_value(L"TabViewButtonForegroundPointerOver"), fontBrush);

            // Add a few extra ones for high contrast mode
            // BODGY: contrary to the docs, Insert() seems to throw if the value already exists
            //   Make sure you don't touch any that already exist here!
            if (isHighContrast)
            {
                // TabViewItem.CloseButton.Border: in HC mode, the border makes the button more clearly visible
                currentDictionary.Insert(winrt::box_value(L"TabViewItemHeaderCloseButtonBorderBrushPressed"), fontBrush);
                currentDictionary.Insert(winrt::box_value(L"TabViewItemHeaderCloseButtonBorderBrushPointerOver"), fontBrush);
                currentDictionary.Insert(winrt::box_value(L"TabViewItemHeaderCloseButtonBorderBrushSelected"), fontBrush);
            }
        }

        _RefreshVisualState();
    }

    // Method Description:
    // - Clear out any color we've set for the TabViewItem.
    // - This method should only be called on the UI thread.
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    void Tab::_ClearTabBackgroundColor()
    {
        // Agentmaster: already-cleared gate (pairs with _ApplyTabColorOnUIThread's output gate) —
        // a redundant clear would only re-remove absent keys and run the _RefreshVisualState
        // triple theme flip. The FIRST clear on a never-colored tab still runs: GH#11382 below
        // wants the Transparent hit-test background applied even then.
        if (_tabColorCleared && !_lastAppliedTabColorKey.has_value())
        {
            return;
        }

        static const winrt::hstring keys[] = {
            // TabViewItem.Background
            L"TabViewItemHeaderBackground",
            L"TabViewItemHeaderBackgroundSelected",
            L"TabViewItemHeaderBackgroundPointerOver",
            L"TabViewItemHeaderBackgroundPressed",

            // TabViewItem.Foreground (aka text)
            L"TabViewItemHeaderForeground",
            L"TabViewItemHeaderForegroundSelected",
            L"TabViewItemHeaderForegroundPointerOver",
            L"TabViewItemHeaderForegroundPressed",

            // TabViewItem.CloseButton.Foreground (aka X)
            L"TabViewItemHeaderCloseButtonForeground",
            L"TabViewItemHeaderForegroundSelected",
            L"TabViewItemHeaderCloseButtonForegroundPointerOver",
            L"TabViewItemHeaderCloseButtonForegroundPressed",

            // TabViewItem.CloseButton.Foreground _when_ interacting with the tab
            L"TabViewItemHeaderPressedCloseButtonForeground",
            L"TabViewItemHeaderPointerOverCloseButtonForeground",
            L"TabViewItemHeaderSelectedCloseButtonForeground",

            // TabViewItem.CloseButton.Background (aka X button)
            L"TabViewItemHeaderCloseButtonBackground",
            L"TabViewItemHeaderCloseButtonBackgroundPressed",
            L"TabViewItemHeaderCloseButtonBackgroundPointerOver",

            // A few miscellaneous resources that WinUI said may be removed in the future
            L"TabViewButtonForegroundActiveTab",
            L"TabViewButtonForegroundPressed",
            L"TabViewButtonForegroundPointerOver",

            // TabViewItem.CloseButton.Border: in HC mode, the border makes the button more clearly visible
            L"TabViewItemHeaderCloseButtonBorderBrushPressed",
            L"TabViewItemHeaderCloseButtonBorderBrushPointerOver",
            L"TabViewItemHeaderCloseButtonBorderBrushSelected"
        };

        const auto& tabItemThemeResources{ TabViewItem().Resources().ThemeDictionaries() };

        // simply clear any of the colors in the tab's dict
        for (const auto& keyString : keys)
        {
            const auto key = winrt::box_value(keyString);
            for (const auto& [_, v] : tabItemThemeResources)
            {
                const auto& themeDictionary = v.as<ResourceDictionary>();
                themeDictionary.Remove(key);
            }
        }

        // GH#11382 DON'T set the background to null. If you do that, then the
        // tab won't be hit testable at all. Transparent, however, is a totally
        // valid hit test target. That makes sense.
        TabViewItem().Background(WUX::Media::SolidColorBrush{ Windows::UI::Colors::Transparent() });

        _lastAppliedTabColorKey.reset();
        _tabColorCleared = true;

        _RefreshVisualState();
    }

    // Method Description:
    // BODGY
    // - Toggles the requested theme of the tab view item,
    //   so that changes to the tab color are reflected immediately
    // - Prior to MUX 2.8, we only toggled the visual state here, but that seemingly
    //   doesn't work in 2.8.
    // - Just changing the Theme also doesn't seem to work by itself - there
    //   seems to be a way for the tab to set the deselected foreground onto
    //   itself as it becomes selected. If the mouse isn't over the tab, that
    //   can result in mismatched fg/bg's (see GH#15184). So that's right, we
    //   need to do both.
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    void Tab::_RefreshVisualState()
    {
        const auto& item{ TabViewItem() };

        const auto& reqTheme = TabViewItem().RequestedTheme();
        item.RequestedTheme(ElementTheme::Light);
        item.RequestedTheme(ElementTheme::Dark);
        item.RequestedTheme(reqTheme);

        if (TabViewItem().IsSelected())
        {
            VisualStateManager::GoToState(item, L"Normal", true);
            VisualStateManager::GoToState(item, L"Selected", true);
        }
        else
        {
            VisualStateManager::GoToState(item, L"Selected", true);
            VisualStateManager::GoToState(item, L"Normal", true);
        }
    }

    TabCloseButtonVisibility Tab::CloseButtonVisibility()
    {
        return _closeButtonVisibility;
    }

    // Method Description:
    // - set our internal state to track if we were requested to have a visible
    //   tab close button or not.
    // - This is called every time the active tab changes. That way, the changes
    //   in focused tab can be reflected for the "ActiveOnly" state.
    void Tab::CloseButtonVisibility(TabCloseButtonVisibility visibility)
    {
        _closeButtonVisibility = visibility;
        _updateIsClosable();
    }

    // Method Description:
    // - Update our close button's visibility, to reflect both the ReadOnly
    //   state of the tab content, and also if if we were told to have a visible
    //   close button at all.
    //   - the tab being read-only takes precedence. That will always suppress
    //     the close button.
    //   - Otherwise we'll use the state set in CloseButtonVisibility to control
    //     the tab's visibility.
    void Tab::_updateIsClosable()
    {
        bool isClosable = true;

        if (ReadOnly())
        {
            isClosable = false;
        }
        else
        {
            switch (_closeButtonVisibility)
            {
            case TabCloseButtonVisibility::Never:
                isClosable = false;
                break;
            case TabCloseButtonVisibility::Hover:
                isClosable = true;
                break;
            case TabCloseButtonVisibility::ActiveOnly:
                isClosable = _focused();
                break;
            default:
                isClosable = true;
                break;
            }
        }
        TabViewItem().IsClosable(isClosable);
    }

    bool Tab::_focused() const noexcept
    {
        return _focusState != FocusState::Unfocused;
    }

    void Tab::_chooseColorClicked(const winrt::Windows::Foundation::IInspectable& /* sender */,
                                  const winrt::Windows::UI::Xaml::RoutedEventArgs& /* args */)
    {
        _dispatch.DoAction(*this, { ShortcutAction::OpenTabColorPicker, nullptr });
    }
    void Tab::_renameTabClicked(const winrt::Windows::Foundation::IInspectable& /* sender */,
                                const winrt::Windows::UI::Xaml::RoutedEventArgs& /* args */)
    {
        ActivateTabRenamer();
    }
    void Tab::_duplicateTabClicked(const winrt::Windows::Foundation::IInspectable& /* sender */,
                                   const winrt::Windows::UI::Xaml::RoutedEventArgs& /* args */)
    {
        ActionAndArgs actionAndArgs{ ShortcutAction::DuplicateTab, nullptr };
        _dispatch.DoAction(*this, actionAndArgs);
    }
    void Tab::_splitTabClicked(const winrt::Windows::Foundation::IInspectable& /* sender */,
                               const winrt::Windows::UI::Xaml::RoutedEventArgs& /* args */)
    {
        ActionAndArgs actionAndArgs{ ShortcutAction::SplitPane, SplitPaneArgs{ SplitType::Duplicate } };
        _dispatch.DoAction(*this, actionAndArgs);
    }
    void Tab::_closePaneClicked(const winrt::Windows::Foundation::IInspectable& /* sender */,
                                const winrt::Windows::UI::Xaml::RoutedEventArgs& /* args */)
    {
        ClosePane();
    }
    void Tab::_exportTextClicked(const winrt::Windows::Foundation::IInspectable& /* sender */,
                                 const winrt::Windows::UI::Xaml::RoutedEventArgs& /* args */)
    {
        ActionAndArgs actionAndArgs{};
        actionAndArgs.Action(ShortcutAction::ExportBuffer);
        _dispatch.DoAction(*this, actionAndArgs);
    }
    void Tab::_findClicked(const winrt::Windows::Foundation::IInspectable& /* sender */,
                           const winrt::Windows::UI::Xaml::RoutedEventArgs& /* args */)
    {
        ActionAndArgs actionAndArgs{ ShortcutAction::Find, nullptr };
        _dispatch.DoAction(*this, actionAndArgs);
    }
    void Tab::_bubbleRestartTerminalRequested(TerminalApp::TerminalPaneContent sender,
                                              const winrt::Windows::Foundation::IInspectable& args)
    {
        RestartTerminalRequested.raise(sender, args);
    }
}
