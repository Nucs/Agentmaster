// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.
//
// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — TerminalPage, the AUTO-HIDING TAB ROW partial (TAB_STRIP.md "Auto-hiding the tab row").
//
// The user's request of 2026-11-15: "I want to add a autohide of the top row with tabs row and home button and + and V and
// minimize, maximize, close buttons. This row needs to be autohiding and functioning similar to windows taskbar autohide.
// Add a new configuration in settings too, default false. synced to the V menu item. It should bo toggleable via the V
// icon". Their picks the same day (AskUserHtmlQuestion, live mockups):
//   - the toggle: "▾ beside + again" — a small ▾ MENU BUTTON right of + (the launcher commit 777ce6b25 had removed the
//     SplitButton's ▾ on their earlier pick, "One + panel, no ▾"); its menu holds the toggle, then Sessions…, Agentmaster
//     settings and Windows Terminal ▸ (Settings, Command palette, About);
//   - the behavior: "Like the taskbar" — "but no 2px line stays, 0": rest 0.15 s in the top 4 pixels and the row slides out
//     over the terminal in 0.15 s; 0.6 s after the pointer leaves it slides away (AgentMaster/TabRowAutoHide.h);
//   - both extras: "Peek on keyboard tab switch" (Ctrl+Tab, Ctrl+Shift+Tab, Ctrl+Alt+1…9 bring it out for 1.5 s) and
//     "Stay out on the Manager page" (the row stays while the window shows its Agent Manager page).
//
// Who does what:
//   - THE WINDOW HOST (WindowsTerminal.exe's NonClientIslandWindow) owns the title bar — the tab row, the drag bar and the
//     caption buttons — so it floats it over the content, slides it, keeps its drag-bar input window and hit test in step,
//     and runs the rule on the pointer, the buttons, the keyboard focus and the open popups.
//   - THIS PAGE owns the setting (AppSettings::autoHideTabRow — written only by _SetTabRowAutoHide: the ▾ menu item and the
//     cog's switch, both instant), the HOLD (the Agent Manager page on screen) and the PEEKS (a keyboard tab switch, the
//     launcher opened by its keys, a tab dragged in from another window). It tells the window host through two events the
//     AppHost relays: TabRowAutoHideChanged (re-read TabRowAutoHide + TabRowAutoHideHold) and TabRowPeekRequested (re-read
//     TabRowPeekMs + TabRowPeekInstant).
//   - The setting needs tabs in the title bar (Windows Terminal's showTabsInTitlebar, its default): with the system title
//     bar there is no row the window could slide, so this page tells the host "off" and the ▾ item is disabled with why.
//   - THE TAG RIBBONS (the user's report of 2026-11-23: "When we hide and a tab has tags then the tag shows at the top"):
//     each tagged tab's ribbons are a parented popup drawn in the island's popup root, which does not follow its tab when
//     the window host slides the bar away by a render transform — it stayed open at the tab's old bottom edge, over the
//     terminal. The window host now reports the row's away state (NonClientIslandWindow::TitlebarAwayChanged → AppHost →
//     TerminalWindow → TabRowAwayChanged), and every tab header keeps its ribbons closed while away and re-places them
//     once the row is fully back (TabHeaderControl::SetTagRibbonsAway).
//   - NEVER FROM ABOVE THE OPEN SIDE PANEL (the user's request of 2026-11-28: "When sidemenu is open but top bar is
//     auto-collapsed, dont let top bar open if its above side menu"): the panel's header sits right under the window's top
//     edge, so this page names the edge's NO-REVEAL ENDS — the expanded panel's column and splitter, at the edge it is
//     docked to (_TabRowNoRevealEnds) — and sends them with the setting and the hold (TabRowAutoHideChanged →
//     TabRowNoRevealLeftDip / TabRowNoRevealRightDip). The window host narrows its edge band by them; a row that is out
//     still stays while the pointer is anywhere in it.
//   - A TAB DRAGGED IN FROM ANOTHER WINDOW (the user's report of 2026-12-25: "With two windows and the tabs row auto-hidden,
//     we can't drag from window 2 to window 1 while window 1's tabs bar is hidden. during drag and drop it does not show"):
//     the dragging window holds the pointer until the release, so this window's host never sees a move and never looks. The
//     dragging window's own question — where would the tab land here? (_DockProbeHit) — therefore also brings this window's
//     row out, by a peek renewed while the tab is over the window (_TabRowTabDragOver).

#include "pch.h"
#include "TerminalPage.h"

#include "AgentAutomation.h" // AgentSetAutomationId — am.strip.menu, am.strip.menu.autoHide (E2E_TESTING.md §6.3)
#include "AgentCatchLog.h" // AgentLogCaughtException (Rule #18)
#include "AgentManagerContent.h" // ShowSettingsOverlay, SyncTabRowAutoHideSwitch — the cog's matching switch
#include "TabHeaderControl.h" // get_self -> SetTagRibbonsAway: the tabs' tag ribbons stay closed while the row is away
#include "AgentTipHelpers.h" // AgentSetTip / AgentSetTitledTip — the shared tooltip host (never a per-element ToolTip)
#include "AgentMaster/ClaudeSpawn.h" // LogNav
#include "AgentMaster/Engine.h" // BroadcastSettingsChanged
#include "AgentMaster/Persistence.h" // LoadAppSettings / SaveAppSettings — the freshest-disk read-modify-write
#include "AgentMaster/TabRowAutoHide.h" // the tab drag's peek: TabRowTabDragPeekDue, kTabRowTabDragPeekMs

#include <array> // kTabRowMenuColorKeys
#include <cmath> // std::abs — the no-reveal ends' half-DIP change gate (_ApplyTabRowAutoHide)
#include <utility> // std::pair — the no-reveal ends (_TabRowNoRevealEnds)

using namespace winrt::Windows::UI::Xaml;
using namespace winrt::Windows::UI::Xaml::Controls;

namespace
{
    // The ▾ menu's glyphs, Segoe Fluent Icons (the strip's own icon font: SymbolThemeFontFamily).
    constexpr const wchar_t* kTabRowMenuAutoHideGlyph = L"\xE70E"; // ChevronUp: the row slides up out of the way
    constexpr const wchar_t* kTabRowMenuSessionsGlyph = L"\xE81C"; // History — the launcher footer's Sessions… glyph
    constexpr const wchar_t* kTabRowMenuSettingsGlyph = L"\xE713"; // Setting — the launcher footer's Agentmaster settings glyph
    constexpr const wchar_t* kTabRowMenuTerminalGlyph = L"\xE756"; // CommandPrompt — the launcher footer's Windows Terminal glyph
    constexpr const wchar_t* kTabRowMenuTabHistoryGlyph = L"\xE823"; // Recent — Tab history… (TAB_TRAIL.md), apart from Sessions…'s History

    // A ▾ menu item's icon: `glyph` in the strip's icon font.
    //   glyph   - one of the kTabRowMenu*Glyph code points.
    //   returns - a new FontIcon for MenuFlyoutItem::Icon (the item's 16 DIP icon box sizes it).
    //   throws  - hresult_error / bad_alloc from creating the element; the menu's Opening handler contains it.
    FontIcon TabRowMenuGlyph(const wchar_t* glyph)
    {
        FontIcon icon{};
        icon.Glyph(glyph);
        return icon;
    }
}

namespace winrt::TerminalApp::implementation
{
    // ---- What the AppHost reads (member loads, cached by _ApplyTabRowAutoHide / _PeekTabRow) ---------------------------

    // Returns: whether THIS window auto-hides its title bar, as last told to the AppHost. Never throws.
    bool TerminalPage::TabRowAutoHide() const noexcept
    {
        return _tabRowAutoHideApplied;
    }

    // Returns: whether the auto-hidden row is held out (the Agent Manager page is on screen), as last told. Never throws.
    bool TerminalPage::TabRowAutoHideHold() const noexcept
    {
        return _tabRowAutoHideHoldApplied;
    }

    // Returns: the last peek's length in ms (0 before any peek). Never throws.
    uint32_t TerminalPage::TabRowPeekMs() const noexcept
    {
        return _tabRowPeekMs;
    }

    // Returns: whether the last peek places the row at once, without the slide. Never throws.
    bool TerminalPage::TabRowPeekInstant() const noexcept
    {
        return _tabRowPeekInstant;
    }

    // Returns: how many DIPs from the window's left edge the top edge must not bring the row out (the open side panel docked
    // left), as last told; 0 = none. Never throws.
    double TerminalPage::TabRowNoRevealLeftDip() const noexcept
    {
        return _tabRowNoRevealLeftApplied;
    }

    // Returns: the same from the window's right edge (the open side panel docked right), as last told; 0 = none. Never throws.
    double TerminalPage::TabRowNoRevealRightDip() const noexcept
    {
        return _tabRowNoRevealRightApplied;
    }

    // ---- The setting, the hold, the peeks --------------------------------------------------------------------------

    // See TerminalPage.h. On = the setting AND tabs in the title bar (the only window that has a row to slide); held = on AND
    // the Agent Manager page on screen; the no-reveal ends = the open side panel's span (_TabRowNoRevealEnds), measured only
    // while on — off, the window host never reads them, and a window without auto-hide pays no XAML read per layout apply.
    // The raise reaches the AppHost synchronously, which reads all four back and calls NonClientIslandWindow::
    // SetTitlebarAutoHide — XAML and Win32 calls on this window only, never back into this page.
    void TerminalPage::_ApplyTabRowAutoHide() noexcept
    {
        try
        {
            const bool inTitlebar = _settings && _settings.GlobalSettings().ShowTabsInTitlebar();
            const bool on = _appSettings.autoHideTabRow && inTitlebar;
            const bool hold = on && _managerPageVisible;
            const auto [noRevealLeft, noRevealRight] = on ? _TabRowNoRevealEnds() : std::pair<double, double>{ 0.0, 0.0 };
            // An end that moved by less than half a DIP is no change: the window host's band rounds to whole pixels anyway,
            // and a raise costs it a look. Compared against the value last RAISED, so small steps cannot drift past it.
            const bool endsMoved = std::abs(noRevealLeft - _tabRowNoRevealLeftApplied) >= 0.5 ||
                                   std::abs(noRevealRight - _tabRowNoRevealRightApplied) >= 0.5;
            if (on == _tabRowAutoHideApplied && hold == _tabRowAutoHideHoldApplied && !endsMoved)
            {
                return; // nothing changed for the window host
            }
            _tabRowAutoHideApplied = on;
            _tabRowAutoHideHoldApplied = hold;
            _tabRowNoRevealLeftApplied = noRevealLeft;
            _tabRowNoRevealRightApplied = noRevealRight;
            TabRowAutoHideChanged.raise(*this, nullptr);
        }
        catch (...)
        {
            // The window host keeps what it had (the row as it was); the next apply retries (Rule #18: logged).
            ::Agentmaster::AgentLogCaughtException(L"_ApplyTabRowAutoHide");
        }
    }

    // See TerminalPage.h. The panel's column is column 0 docked left and column 2 docked right, the splitter column 1
    // (_SidePanelApplyDock); _SidePanelApplyLayout gives both pixel widths while the panel is expanded and 0 while it is
    // collapsed, so only a PIXEL width counts here — a star or Auto column (the XAML's seed, before the first apply) is not
    // the panel's measured column and counts as none.
    std::pair<double, double> TerminalPage::_TabRowNoRevealEnds() noexcept
    {
        // The cheap gates first: no XAML read for a window whose panel is not open, or is under the Sessions page.
        if (!_sidePanelBuilt || _sidePanelCollapsed || _sessionsPageVisible.load(std::memory_order_relaxed))
        {
            return { 0.0, 0.0 };
        }
        try
        {
            const auto area = ContentArea();
            if (!area)
            {
                return { 0.0, 0.0 };
            }
            const auto cols = area.ColumnDefinitions();
            if (cols.Size() < 3)
            {
                return { 0.0, 0.0 }; // the XAML's three-column contract broken: no column to measure
            }
            const auto pixels = [](const ColumnDefinition& col) {
                const auto width = col.Width();
                return (width.GridUnitType == GridUnitType::Pixel && width.Value > 0.0) ? width.Value : 0.0;
            };
            const bool left = _appSettings.sidePanelOnLeft;
            const double span = pixels(cols.GetAt(left ? 0u : 2u)) + pixels(cols.GetAt(1u));
            return left ? std::pair<double, double>{ span, 0.0 } : std::pair<double, double>{ 0.0, span };
        }
        catch (...)
        {
            // Answer "none": the row then reveals above the panel too (the behavior without this rule) until the next apply
            // measures again. Recorded (Rule #18).
            ::Agentmaster::AgentLogCaughtException(L"_TabRowNoRevealEnds");
            return { 0.0, 0.0 };
        }
    }

    // See TerminalPage.h. The recipe of the side panel's ⌖ toggle (_SidePanelToggleScrollToTab): a freshest-disk RMW of the
    // ONE field — another window may have saved other settings since this one loaded, and writing this window's whole copy
    // back would regress them — then adopted here and BROADCAST live (the struct just read from disk, never this window's
    // copy, which can be stale on other out-of-cog fields). The broadcast reaches every OTHER window, which adopts it in
    // _ApplyBroadcastSettings (its row floats or comes back, its cog's switch follows).
    //   on     - the new value.
    //   source - who flipped it ("strip menu", "cog"), for the [nav] line.
    void TerminalPage::_SetTabRowAutoHide(const bool on, const std::wstring_view source) noexcept
    {
        try
        {
            if (_appSettings.autoHideTabRow != on)
            {
                auto s = ::Agentmaster::LoadAppSettings();
                s.autoHideTabRow = on;
                ::Agentmaster::SaveAppSettings(s);
                _appSettings.autoHideTabRow = on;
                ::Agentmaster::LogNav(std::wstring{ L"tab row auto-hide -> " } + (on ? L"on" : L"off") + L" (" + std::wstring{ source } + L")");
                try
                {
                    ::Agentmaster::BroadcastSettingsChanged(s, _windowId);
                }
                catch (...)
                {
                    // Saved and applied here; another window adopts it at its next broadcast or launch (Rule #18: logged).
                    ::Agentmaster::AgentLogCaughtException(L"_SetTabRowAutoHide broadcast");
                }
            }
            _ApplyTabRowAutoHide();
            // This window's cog, if it is open, shows the value now (its switch is the other writer).
            if (const auto ipc = _agentManagerContent.get())
            {
                if (auto* const mgr = winrt::get_self<implementation::AgentManagerContent>(ipc))
                {
                    mgr->SyncTabRowAutoHideSwitch(on);
                }
            }
        }
        catch (...)
        {
            // The flip stopped part-way: what was saved stays saved, and the next apply / cog open re-reads it (Rule #18).
            ::Agentmaster::AgentLogCaughtException(L"_SetTabRowAutoHide");
        }
    }

    // See TerminalPage.h. The values ride two members because the event carries none (the AppHost re-reads them, the
    // TaskbarUnreadFrame idiom).
    //   durationMs - how long the peek keeps the row out.
    //   instant    - place it without the slide.
    void TerminalPage::_PeekTabRow(const uint32_t durationMs, const bool instant) noexcept
    {
        if (!_tabRowAutoHideApplied)
        {
            return; // the row is always out (or there is none to slide): nothing to peek
        }
        try
        {
            _tabRowPeekMs = durationMs;
            _tabRowPeekInstant = instant;
            TabRowPeekRequested.raise(*this, nullptr);
        }
        catch (...)
        {
            // The row simply does not peek this time (Rule #18: logged).
            ::Agentmaster::AgentLogCaughtException(L"_PeekTabRow");
        }
    }

    // ---- A tab dragged in from another window -------------------------------------------------------------------------

    // See TerminalPage.h. The row is held by a peek that every due call renews, never by a flag the drag would have to take
    // back: the drag belongs to another window, which can drop, cancel, close or fail without a word to this one. The host
    // slides the row out like for a keyboard peek and hides it when the last peek ends; while the pointer is on the row (the
    // tab was just dropped there) the rule keeps it for the pointer's own sake.
    void TerminalPage::_TabRowTabDragOver() noexcept
    {
        if (!_tabRowAutoHideApplied || _tabRowAutoHideHoldApplied)
        {
            return; // the row is out anyway: nothing hides it here, or it is docked above the Agent Manager page
        }
        const uint64_t nowMs = ::GetTickCount64();
        if (!::Agentmaster::TabRowTabDragPeekDue(_tabRowTabDragAskedMs, nowMs))
        {
            return; // the peek asked for a moment ago still runs, with time to spare
        }
        // A visit starts when no earlier ask still holds the row. One log line per visit, between the drag's own begin and end
        // lines, so a reader sees which window was asked and whether its host answered with a "[tabrow] reveal (peek)".
        const bool visitStarts = _tabRowTabDragAskedMs == 0 || nowMs - _tabRowTabDragAskedMs >= ::Agentmaster::kTabRowTabDragPeekMs;
        _tabRowTabDragAskedMs = nowMs;
        if (visitStarts)
        {
            try
            {
                ::Agentmaster::LogNav(L"tab-drag-over window " + std::to_wstring(static_cast<unsigned long long>(_WindowProperties.WindowId())) + L" (its auto-hidden tab row comes out)");
            }
            catch (...)
            {
                // Only the line is lost; the row comes out below all the same (Rule #18: logged).
                ::Agentmaster::AgentLogCaughtException(L"_TabRowTabDragOver: the log line");
            }
        }
        _PeekTabRow(static_cast<uint32_t>(::Agentmaster::kTabRowTabDragPeekMs), false);
    }

    // ---- The tag ribbons while the row is away ------------------------------------------------------------------------

    // See TerminalPage.h. Every tab, not only the tagged ones: an untagged header must know the state too, so a tag added
    // while the row is away does not open its ribbons over the terminal. A header acts only on a change and only when tagged
    // (SetTagRibbonsAway), so a hide / reveal costs one flag write per tab.
    //   away - true when the row left, false once it is fully back.
    void TerminalPage::TabRowAwayChanged(const bool away) noexcept
    {
        if (_tabRowAway == away)
        {
            return;
        }
        _tabRowAway = away;
        try
        {
            for (const auto& tab : _tabs)
            {
                if (tab)
                {
                    _ApplyTabRowAwayToHeader(tab.TabViewItem());
                }
            }
        }
        catch (...)
        {
            // A tab whose header the walk did not reach keeps its ribbons as they were until the next change (Rule #18).
            ::Agentmaster::AgentLogCaughtException(L"TabRowAwayChanged");
        }
    }

    // See TerminalPage.h.
    //   tabViewItem - the tab's item; its Header is the tab's TabHeaderControl.
    void TerminalPage::_ApplyTabRowAwayToHeader(const winrt::Microsoft::UI::Xaml::Controls::TabViewItem& tabViewItem) noexcept
    {
        if (!tabViewItem)
        {
            return;
        }
        try
        {
            if (const auto header = tabViewItem.Header().try_as<winrt::TerminalApp::TabHeaderControl>())
            {
                if (const auto impl = winrt::get_self<implementation::TabHeaderControl>(header))
                {
                    impl->SetTagRibbonsAway(_tabRowAway);
                }
            }
        }
        catch (...)
        {
            // This tab's ribbons keep their state until the next change (Rule #18: logged).
            ::Agentmaster::AgentLogCaughtException(L"_ApplyTabRowAwayToHeader");
        }
    }

    // ---- The ▾ menu button --------------------------------------------------------------------------------------------

    // The Button resource keys the ▾ wears "+"'s colors through (the SplitButton* keys "+" itself uses, for a plain Button).
    constexpr std::array<const wchar_t*, 6> kTabRowMenuColorKeys{
        L"ButtonBackground",
        L"ButtonBackgroundPointerOver",
        L"ButtonBackgroundPressed",
        L"ButtonForeground",
        L"ButtonForegroundPointerOver",
        L"ButtonForegroundPressed",
    };

    // See TerminalPage.h. The keys go into the Button's own Resources (they win over its XAML theme dictionaries, the way
    // _SetNewTabButtonColor's keys win over the SplitButton's), then a PointerOver -> Normal toggle makes the template's
    // visual state setters re-read them (Tab::_RefreshVisualState's trick; without transitions: a theme pass is no gesture).
    //   background, hover, pressed - the button's background at rest, under the pointer, pressed.
    //   foreground                 - its glyph's color in every state.
    void TerminalPage::_TabRowMenuButtonApplyColors(const winrt::Windows::UI::Xaml::Media::SolidColorBrush& background,
                                                    const winrt::Windows::UI::Xaml::Media::SolidColorBrush& hover,
                                                    const winrt::Windows::UI::Xaml::Media::SolidColorBrush& pressed,
                                                    const winrt::Windows::UI::Xaml::Media::SolidColorBrush& foreground) noexcept
    {
        if (!_tabRowMenuButton)
        {
            return;
        }
        try
        {
            const auto resources = _tabRowMenuButton.Resources();
            const winrt::Windows::UI::Xaml::Media::SolidColorBrush values[]{ background, hover, pressed, foreground, foreground, foreground };
            for (size_t i = 0; i < kTabRowMenuColorKeys.size(); ++i)
            {
                resources.Insert(winrt::box_value(kTabRowMenuColorKeys[i]), values[i]);
            }
            _tabRowMenuButton.Background(background);
            _tabRowMenuButton.Foreground(foreground);
            VisualStateManager::GoToState(_tabRowMenuButton, L"PointerOver", false);
            VisualStateManager::GoToState(_tabRowMenuButton, L"Normal", false);
        }
        catch (...)
        {
            // The ▾ keeps its previous colors until the next theme pass (Rule #18: logged).
            ::Agentmaster::AgentLogCaughtException(L"_TabRowMenuButtonApplyColors");
        }
    }

    // See TerminalPage.h.
    //   background, foreground - what "+" was just given back (either may be null).
    void TerminalPage::_TabRowMenuButtonClearColors(const winrt::Windows::UI::Xaml::Media::SolidColorBrush& background,
                                                    const winrt::Windows::UI::Xaml::Media::SolidColorBrush& foreground) noexcept
    {
        if (!_tabRowMenuButton)
        {
            return;
        }
        try
        {
            const auto resources = _tabRowMenuButton.Resources();
            for (const auto key : kTabRowMenuColorKeys)
            {
                const auto boxed = winrt::box_value(key);
                if (resources.HasKey(boxed))
                {
                    resources.Remove(boxed);
                }
            }
            _tabRowMenuButton.Background(background);
            _tabRowMenuButton.Foreground(foreground);
        }
        catch (...)
        {
            // The ▾ keeps the last colors until the next theme pass (Rule #18: logged).
            ::Agentmaster::AgentLogCaughtException(L"_TabRowMenuButtonClearColors");
        }
    }

    // See TerminalPage.h. The side panel ⋯ menu's recipe (_SidePanelRunMenuCommand), with this menu's name in its log lines.
    //   what    - the command's name, for the [exc] line of a failure.
    //   command - the work, run on the UI thread one tick later with the page (if it still exists).
    void TerminalPage::_TabRowRunMenuCommand(const std::wstring_view what, std::function<void(TerminalPage&)> command) noexcept
    {
        try
        {
            Dispatcher().RunAsync(winrt::Windows::UI::Core::CoreDispatcherPriority::Normal, [weakThis = get_weak(), whatText = std::wstring(what), run = std::move(command)]() {
                const auto page = weakThis.get();
                if (!page)
                {
                    return; // the window closed before the tick: nothing left to change
                }
                try
                {
                    run(*page);
                }
                catch (...)
                {
                    // The command stopped part-way; what it changed before the throw stays (the toggle saves first).
                    // Recorded with the command's name (Rule #18).
                    ::Agentmaster::AgentLogCaughtException((L"tab row menu command: " + whatText).c_str());
                }
            });
        }
        catch (...)
        {
            // The dispatcher refused the hop (the window is tearing down): the click is lost (Rule #18: logged).
            ::Agentmaster::AgentLogCaughtException(L"tab row menu: queue a command");
        }
    }

    // See TerminalPage.h. The menu is filled at EVERY open, so its check can never be stale (another window, or the cog, may
    // have flipped the setting since the last open). The Opening handler reaches the page weakly and the menu through
    // `sender` — never by capture: a handler that captured its own element would keep it alive forever (CLAUDE.md, Gotchas
    // "A handler that captures its own element is never freed").
    void TerminalPage::_TabRowMenuDecorate() noexcept
    {
        if (!_tabRowMenuButton)
        {
            return;
        }
        try
        {
            AgentSetAutomationId(_tabRowMenuButton, L"am.strip.menu");
            AgentSetTitledTip(_tabRowMenuButton,
                              L"Tab row menu",
                              L"Auto-hide the tab row (the tabs, Home, + and \x25BE and the window buttons), Tab history, Keep awake (Off, Always or While running: keeps this PC from sleeping), the Sessions browser, Agentmaster's settings, and Windows Terminal's own Settings, Command palette and About.");
            MenuFlyout menu{};
            menu.Placement(winrt::Windows::UI::Xaml::Controls::Primitives::FlyoutPlacementMode::BottomEdgeAlignedLeft);
            menu.Opening([weakThis = get_weak()](const IInspectable& sender, const IInspectable&) {
                const auto self = weakThis.get();
                const auto opened = sender.try_as<MenuFlyout>();
                if (!self || !opened)
                {
                    return;
                }
                try
                {
                    opened.Items().Clear();
                    self->_TabRowMenuFill(opened);
                }
                catch (...)
                {
                    // The menu opens with the items built so far (Rule #18: logged).
                    ::Agentmaster::AgentLogCaughtException(L"tab row menu: filling");
                }
            });
            _tabRowMenuButton.Flyout(menu);
        }
        catch (...)
        {
            // The button then opens nothing; the cog's switch still reaches the setting (Rule #18: logged).
            ::Agentmaster::AgentLogCaughtException(L"_TabRowMenuDecorate");
        }
    }

    // See TerminalPage.h. Each command runs one dispatcher tick after its click (_TabRowRunMenuCommand: the menu is
    // closing, and a command that moves focus or opens a page must not run inside the click), and the toggle first
    // re-checks the state its item showed, so a menu left open while another window flipped the setting acts on what it
    // showed and never inverts it. Windows Terminal's Settings runs AT the click instead: it reads the click's Alt / Shift.
    //   menu - the ▾ button's MenuFlyout, emptied by the Opening handler.
    void TerminalPage::_TabRowMenuFill(const MenuFlyout& menu)
    {
        auto weakThis = get_weak();
        const bool inTitlebar = _settings && _settings.GlobalSettings().ShowTabsInTitlebar();
        const bool autoHideOn = _appSettings.autoHideTabRow;

        // ✓ Auto-hide the tab row — the setting, a check item.
        ToggleMenuFlyoutItem autoHide{};
        autoHide.Text(L"Auto-hide the tab row");
        autoHide.IsChecked(autoHideOn);
        autoHide.Icon(TabRowMenuGlyph(kTabRowMenuAutoHideGlyph));
        AgentSetAutomationId(autoHide, L"am.strip.menu.autoHide");
        // The words name the one place the edge does not work (TAB_STRIP.md "Never from above the open side panel"), so a
        // rest there that brings nothing is not read as a broken setting.
        std::wstring tip{ L"Hide this row \x2014 the tabs, Home, + and \x25BE, and the minimize / maximize / close buttons \x2014 like the Windows taskbar's auto-hide: rest the pointer at the window's top edge and it slides out over the terminal (which never resizes); it slides away 0.6 s after the pointer leaves it. Above the open side panel the edge does nothing, so the panel's header stays reachable. It stays while a menu from it is open, and while the Agent Manager page is shown; Ctrl+Tab, Ctrl+Shift+Tab and Ctrl+Alt+1\x2026" L"9 show it for a moment.\nThe same switch as Agentmaster settings \x203A Tabs & Overlay \x203A TAB STRIP. Saved globally \x2014 every window follows it at once." };
        if (!inTitlebar)
        {
            // Without tabs in the title bar the window wears the system title bar, which cannot slide away.
            autoHide.IsEnabled(false);
            tip += L"\nUnavailable: Windows Terminal shows the system title bar in this window (its \x201CHide the title bar\x201D setting, showTabsInTitlebar, is off). Turn it on and restart.";
        }
        AgentSetTitledTip(autoHide, L"Auto-hide the tab row", winrt::hstring{ tip });
        autoHide.Click([weakThis, autoHideOn](const IInspectable&, const RoutedEventArgs&) {
            if (const auto self = weakThis.get())
            {
                self->_TabRowRunMenuCommand(L"tab row auto-hide", [autoHideOn](TerminalPage& page) {
                    // The item flipped its own check before Click; the setting is the truth. Flip only from the state the
                    // check showed, so a change made elsewhere while the menu was open is not undone.
                    if (page._appSettings.autoHideTabRow == autoHideOn)
                    {
                        page._SetTabRowAutoHide(!autoHideOn, L"strip menu");
                    }
                });
            }
        });
        menu.Items().Append(autoHide);
        menu.Items().Append(MenuFlyoutSeparator{});

        // Tab history… (TAB_TRAIL.md, the user's pick of 2026-11-25 "History list"): every tab visited in every window, newest
        // first, with "you are here", what lies ahead and behind, and closed sessions to reopen — opened under this ▾ button.
        // Its key (none by default) shows on the right when the user binds one (agentTabTrailList).
        MenuFlyoutItem tabHistory{};
        tabHistory.Text(L"Tab history\x2026");
        tabHistory.Icon(TabRowMenuGlyph(kTabRowMenuTabHistoryGlyph));
        AgentSetAutomationId(tabHistory, L"am.strip.menu.tabHistory");
        AgentSetTip(tabHistory, L"Every tab you visited, in every window, newest first: where you are, what lies ahead and behind (Back and Forward walk it), and closed sessions to reopen.");
        if (_settings)
        {
            if (const auto chord = _settings.ActionMap().GetKeyBindingForAction(L"Agentmaster.TabTrailList"))
            {
                _SetAcceleratorForMenuItem(tabHistory, chord);
            }
        }
        tabHistory.Click([weakThis](const IInspectable&, const RoutedEventArgs&) {
            if (const auto self = weakThis.get())
            {
                self->_TabRowRunMenuCommand(L"tab row menu: tab history", [](TerminalPage& page) { page._TabTrailOpenList(0, page._tabRowMenuButton, L"tab row menu"); });
            }
        });
        menu.Items().Append(tabHistory);

        // Keep awake — the app-wide Keep Awake as a segmented row, Off · Always · While running (AGENT_MANAGER.md "Keep Awake"; the
        // user's request of 2026-12-04, "In sidemenu 3 dots icon and top bar V button, add a tristate Keep Awake we have in agent
        // manager tab", and their picks the same day: a SEGMENTED row, right ABOVE Sessions…). The side panel's ⋯ menu carries the
        // same row above its own Sessions… (_MakeKeepAwakeMenuItem builds both). AutomationId am.strip.menu.keepAwake, each
        // segment's am.strip.menu.keepAwake.<off|always|whileRunning>. A pick runs AT the click, not a tick later like the commands
        // here, and the menu stays open: it changes only colors, and the user watches the row change.
        menu.Items().Append(_MakeKeepAwakeMenuItem(L"the tab row menu", L"am.strip.menu.keepAwake", std::nullopt));

        // Sessions… — the Sessions browser (the launcher footer's first link). ⚠ The side panel's ⋯ menu carries a COPY of
        // this item right above its Settings (_SidePanelFillMoreMenu, am.side.sessions; SIDE_PANEL.md §2i "Sessions…"): the same
        // words, glyph, tip sentence and action — change both together.
        MenuFlyoutItem sessions{};
        sessions.Text(L"Sessions\x2026");
        sessions.Icon(TabRowMenuGlyph(kTabRowMenuSessionsGlyph));
        AgentSetAutomationId(sessions, L"am.strip.menu.sessions");
        AgentSetTip(sessions, L"Open the Sessions browser: every Claude Code session on disk, to resume or fork a closed one.");
        sessions.Click([weakThis](const IInspectable&, const RoutedEventArgs&) {
            if (const auto self = weakThis.get())
            {
                self->_TabRowRunMenuCommand(L"tab row menu: sessions", [](TerminalPage& page) { page._ShowSessionsPage(); });
            }
        });
        menu.Items().Append(sessions);

        // Agentmaster settings — the Agent Manager's cog IN PLACE (SIDE_PANEL.md §2i "Settings over the tab"; the user's request
        // of 2026-11-26: "the V at the top bar (next to +) settings sends user to the agent manager page and it should not. In
        // both cases have settings open in-place page like it does in agent manager page"): over the tab on screen, the tab
        // staying selected, or the page's own cog while the Agent Manager page is on screen — never a switch to the page. The
        // one seam the side panel's ⋯ ▸ Settings and the launcher footer's link share (_OpenAgentmasterSettingsInPlace), one
        // tick after the click like every command here. The menu hands the focus back to this ▾ as it closes, and the ▾ lies
        // inside the tab strip, so the cog's close gives the keyboard to the current tab (AgentCaptureFocusReturn's rule).
        MenuFlyoutItem settings{};
        settings.Text(L"Agentmaster settings");
        settings.Icon(TabRowMenuGlyph(kTabRowMenuSettingsGlyph));
        AgentSetAutomationId(settings, L"am.strip.menu.settings");
        AgentSetTip(settings, L"Open Agentmaster's settings (the \x2699 of the Agent Manager page) right here, over the tab on screen: sessions, presets, the Prompt Queue Runner, tabs, messaging\x2026 Save, Cancel or a click outside the card brings you back to the tab, the keyboard in its terminal. On the Agent Manager page they open over the page.");
        settings.Click([weakThis](const IInspectable&, const RoutedEventArgs&) {
            if (const auto self = weakThis.get())
            {
                self->_TabRowRunMenuCommand(L"tab row menu: agentmaster settings", [](TerminalPage& page) { page._OpenAgentmasterSettingsInPlace(L"tab row menu"); });
            }
        });
        menu.Items().Append(settings);

        // Windows Terminal ▸ — its Settings, Command palette and About (what the old ▾ held; the launcher footer has them too).
        MenuFlyoutSubItem terminal{};
        terminal.Text(L"Windows Terminal");
        terminal.Icon(TabRowMenuGlyph(kTabRowMenuTerminalGlyph));
        AgentSetAutomationId(terminal, L"am.strip.menu.terminal");
        AgentSetTip(terminal, L"Windows Terminal's own settings (profiles, color schemes, keys), its command palette and About.");
        MenuFlyoutItem openSettings{};
        openSettings.Text(L"Settings");
        AgentSetAutomationId(openSettings, L"am.strip.menu.terminal.settings");
        openSettings.Click([weakThis](const IInspectable&, const RoutedEventArgs&) {
            if (const auto self = weakThis.get())
            {
                // Windows Terminal's settings UI (Alt / Shift: its JSON files), read at the click: the modifiers are the click's.
                self->_SettingsButtonOnClick(nullptr, nullptr);
            }
        });
        terminal.Items().Append(openSettings);
        MenuFlyoutItem palette{};
        palette.Text(L"Command palette");
        AgentSetAutomationId(palette, L"am.strip.menu.terminal.palette");
        palette.Click([weakThis](const IInspectable&, const RoutedEventArgs&) {
            if (const auto self = weakThis.get())
            {
                self->_TabRowRunMenuCommand(L"tab row menu: command palette", [](TerminalPage& page) { page._CommandPaletteButtonOnClick(nullptr, nullptr); });
            }
        });
        terminal.Items().Append(palette);
        MenuFlyoutItem about{};
        about.Text(L"About");
        AgentSetAutomationId(about, L"am.strip.menu.terminal.about");
        about.Click([weakThis](const IInspectable&, const RoutedEventArgs&) {
            if (const auto self = weakThis.get())
            {
                self->_TabRowRunMenuCommand(L"tab row menu: about", [](TerminalPage& page) { page._AboutButtonOnClick(nullptr, nullptr); });
            }
        });
        terminal.Items().Append(about);
        menu.Items().Append(terminal);
    }
}
