// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// ======================================================================================
// Agentmaster Manager tab content -- C1 'Linked Lenses' (7 partial files)
// The pinned leftmost tab's UI (DESIGN section 9): a Triage Board + Explorer Tree + Auto Testing over
// ONE shared SessionRegistry, built imperatively. ONE class (AgentManagerContent) split from the
// former 10864-line .cpp into by-area TUs that share AgentManagerContent.Internal.h.
//
// Partial files in this group (★ marks THIS file):
//   AgentManagerContent.cpp             - CORE: ctor/dtor, the Set* wiring, IPaneContent, the per-window lens, _BuildLayout, _Refresh
//   AgentManagerContent.Internal.h      - the ~48 shared file-local helpers: StateColor/Pill/StateDot/Text/Fill + path/sort utils (anonymous namespace, a per-TU copy)
//   AgentManagerContent.Board.cpp       - the Triage Board: cards, columns, splitters, _RebuildBoard
//   AgentManagerContent.Tree.cpp        - the Explorer Tree: managed/external trees, context menus, scope/sort toggles, rename, confirm dialogs
// ★ AgentManagerContent.Settings.cpp    - keep-awake/reopen/activate buttons + the Settings cog overlay (tabs, save, env editor, UPDATES, claude-missing)
//   AgentManagerContent.AutoTesting.cpp  - the Auto Testing: plan + selection sync, prompt compose/history, Autorunner, the Summary tab, templates
//   AgentManagerContent.Launch.cpp      - the Launch bar's HOST half: _MakeLaunchBarHost, the forwarders, LaunchBoxText / SetLaunchBoxText (the bar itself: AgentLaunchBar.{h,cpp})
// ======================================================================================
//
// Agentmaster Manager tab: the toolbar buttons (keep-awake / reopen-windows / activate-all) and the Settings cog overlay (its tab strip, save/show/hide, the env-vars editor, the UPDATES section, and the "Claude not detected" overlay). Partial TU of AgentManagerContent.cpp.
#include "pch.h"
#include "AgentManagerContent.h"

#include "AgentTipHelpers.h" // AgentSetTip — hover tooltips with working dismissal (XAML Islands)
#include "AgentAutomation.h" // AgentSetAutomationId — the "Auto-hide the tab row" switch's am.settings.autoHideTabRow (E2E_TESTING.md §6.3)
#include "AgentCopyActions.h" // CopySessionField — the shared copy-menu action (same path as the per-tab overlay's copy button)
#include "AgentStatusColors.h" // ParseArgbHexColor / FormatArgbHexColor — the cog's "status flashing color" picker <-> AppSettings::flashRingColor
#include "AgentModelPrompt.h" // AgentBuildSpecifyModelCard — the shared "Specify a model..." prompt this content hosts
#include "AgentPanelFocus.h" // AgentPanelHoldsKeyboard — the cog shown over the window's tab hands the keyboard back as it closes (SIDE_PANEL.md §2i)
#include "AgentLeatherCard.h" // AgentBuildLeatherCardPreview — the Tabs & Overlay SIDE PANEL row's picture of the collapsed card (SIDE_PANEL.md §2q)

// Agentmaster (launch-model picker -> "Specify..."): the successor-model combos' sentinel id for
// their "Specify..." row. A control character prefix keeps it disjoint from every real model id
// (settings-typed ids are printable), so it can never collide with something a user configured.
static constexpr std::wstring_view kSpecifyModelSentinel = L"" "specify-model";
#include "AgentMaster/AiSessionTitle.h" // AI_TITLES.md — the TAB TITLES section's AI title model (its default and the "" / "off" reading)
#include "AgentMaster/NotificationCard.h" // NOTIFICATIONS.md §11 — the Notifications tab's STYLE choice (ParseNotificationStyle / NotificationStyleToken)
#include "AgentMaster/NotificationSummary.h" // NOTIFICATIONS.md §11.4 — the AI summary model's default and its "" / "off" reading
#include "AgentMaster/ClaudeSpawn.h" // NewSessionId (prompt ids)
#include "AgentMaster/BundledMods.h" // BUNDLED_MODS.md — the Claude tab's MODS IN CLAUDE TABS switches and their status line
#include "AgentMaster/LaunchPresetsOs.h" // PRESETS (HARNESSES.md): the Presets tab (config, keys, placeholders) + the successor combos' preset entries
#include "AgentMaster/Persistence.h" // templates: load/save/apply
#include "AgentMaster/RegexUtil.h" // COMMANDS.md §6b — live validation of the Commands tab's regex boxes
#include "AgentMaster/ProfileBootstrap.h" // the cog's Profile row (active dir + Change… picker)
#include "AgentMaster/SessionRegistry.h"
#include "AgentMaster/Engine.h" // RecoverableWindows (the "Reopen Windows (N)" recover button)
#include "AgentMaster/SessionDbRefresher.h" // SESSIONS_DB.md — the cog's SESSION DATABASE status line
#include "AgentMaster/Messaging.h" // MESSAGING.md — the cog's MESSAGING tab: the token (Credential Manager), Check bot, the status line
#include "AgentMaster/MessagingFileLinksGuide.h" // MESSAGING.md §21.32.5 — FILE LINKS' "Copy AI Impl Instructions" brief
#include "AgentClipboard.h" // RobustCopyTextToClipboard — the retry-looped clipboard writer the brief's copy goes through
#include "AgentMaster/TelegramApi.h" // MaskToken — the token box's "stored: 7221…bZ8" placeholder
#include "AgentMaster/TeamsService.h" // TEAMS_CHANNEL.md §10 — the TEAMS CHANNEL section: Sign in / Sign out and the status line
#include "AgentMaster/VoiceHttp.h" // MESSAGING.md §21.43 — the VOICE NOTES endpoint's API key in Credential Manager (read, store, forget)
#include "AgentMaster/ProcessInspect.h" // ReadTranscriptInfo (read-only Auto Testing of an external) + BringClaudeWindowToFront (EXTERNAL menu)
#include "AgentMaster/TranscriptStore.h" // ReadTranscriptQuickFacts — resolve a launch-box session id's cwd
#include "AgentMaster/Updater.h" // the in-app updater: the cog's "Check for updates" + the "vX available!" label
#include "AgentMaster/PortableInstall.h" // an INSTALLED portable copy's Uninstall (the cog's Uninstall button routes there for unpackaged installs)

// Agentmaster: the build-stamped git commit + branch (the Settings page header). Generated into
// $(GeneratedFilesDir) by TerminalAppLib.vcxproj's AgentmasterGenerateBuildInfo target, which is
// on the include path. The __has_include guard + fallback defines keep this file compilable if
// the generator hasn't run yet (e.g. opened in an IDE before any build); a real build always
// regenerates the header first (BeforeTargets ClCompile).
#if __has_include("AgentmasterBuildInfo.g.h")
#include "AgentmasterBuildInfo.g.h"
#endif
#ifndef AGENTMASTER_COMMIT_HASH
#define AGENTMASTER_COMMIT_HASH L"unknown"
#endif
#ifndef AGENTMASTER_COMMIT_BRANCH
#define AGENTMASTER_COMMIT_BRANCH L"unknown"
#endif

#include <algorithm>
#include <chrono>
#include <cmath> // std::pow — relative-luminance black/white contrast pick for the card title band
#include <filesystem> // create_directories — the "Create & Launch" affordance for a not-yet-existing dir
#include <system_error> // std::error_code — non-throwing create_directories
#include <thread> // background transcript read for an external's read-only plan
#include <shobjidl.h> // IFileOpenDialog — Browse for claude.exe (native-exe-only policy)

using namespace winrt::Windows::Foundation;
// Using-DECLARATIONS (not a directive) for the color helpers: a `using namespace
// winrt::Windows::UI;` would also pull the nested `Text` namespace into scope and collide
// with our Text() TextBlock helper below.
using winrt::Windows::UI::Color;
using winrt::Windows::UI::ColorHelper;
using winrt::Windows::UI::Colors;
using winrt::Windows::UI::Core::CoreCursor;
using winrt::Windows::UI::Core::CoreCursorType;
using winrt::Windows::UI::Core::CoreWindow;
using namespace winrt::Windows::UI::Text; // FontWeights
using namespace winrt::Windows::UI::Xaml;
using namespace winrt::Windows::UI::Xaml::Controls;
using namespace winrt::Windows::UI::Xaml::Input; // KeyRoutedEventArgs
using namespace winrt::Windows::UI::Xaml::Media; // brushes
using namespace winrt::Windows::System; // DispatcherQueue, VirtualKey
using namespace winrt::Microsoft::Terminal::Settings::Model;
using namespace Agentmaster;
// The shared tooltip recipe (AgentTipHelpers.h) — a using-DECLARATION so the file-scope
// helpers below (e.g. TimingText) can call it unqualified too.
using winrt::TerminalApp::implementation::AgentSetTip;
using winrt::TerminalApp::implementation::AgentSetTitledTip;
#include "AgentManagerContent.Internal.h" // the shared file-local helpers (StateColor/Pill/Text/...)

namespace
{
    // Agentmaster (Settings cog): a styled SECTION SEPARATOR — an optional uppercase title on the left
    // followed by a thin horizontal hairline that fills the rest of the row. It replaces the bare
    // Text(L"HEADER", 11, true, 0.6) section labels (same 11pt SemiBold 60%-opacity type, now carrying the
    // dividing rule the flat stacks lacked) AND subdivides the crowded tabs (e.g. Tabs & Overlay) into
    // labeled groups, so related settings read as one block instead of one long stack. Built as a 2-column
    // Grid (Auto title | Star rule) so the rule always stretches to the panel's right edge regardless of
    // title length or window width. A blank / nullptr title yields a plain full-width rule — an UNLABELED
    // divider within a group. `leading` (the FIRST separator in a panel) drops the extra top margin so the
    // opening group isn't pushed down from the card's top; every later separator gets it, so a group break
    // reads ~20px (the panel's own 10px item spacing + this 10px) against the 10px between in-group rows.
    winrt::Windows::UI::Xaml::UIElement SettingsSeparator(const wchar_t* title, bool leading = false)
    {
        auto grid = Grid{};
        grid.Margin(Thickness{ 0, leading ? 0.0 : 10.0, 0, 0 });

        ColumnDefinition cLabel;
        cLabel.Width(GridLengthHelper::FromValueAndType(0, GridUnitType::Auto)); // the title hugs its text
        ColumnDefinition cRule;
        cRule.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star)); // the rule fills the rest
        grid.ColumnDefinitions().Append(cLabel);
        grid.ColumnDefinitions().Append(cRule);

        if (title && *title)
        {
            auto label = Text(winrt::hstring{ title }, 11, true, 0.6); // the prior section-header type look
            label.Margin(Thickness{ 0, 0, 8, 0 }); // gap between the title and the rule
            Grid::SetColumn(label, 0);
            grid.Children().Append(label);
        }

        auto rule = Border{};
        rule.Height(1);
        rule.VerticalAlignment(VerticalAlignment::Center); // centered on the title's row
        rule.Background(Fill(0x24, 0xFF, 0xFF, 0xFF)); // a subtle white hairline (the tab-strip divider tone)
        Grid::SetColumn(rule, 1);
        grid.Children().Append(rule);

        return grid;
    }

    // Agentmaster (COMMANDS.md §6b): read the Commands tab's "wait this many minutes for the
    // successor to start" box. ONE rule, because TWO readers consume it — the cog's Save and the
    // live status line — and a drift between them would show the user a sentence the Save doesn't
    // honor. Digit-scrape (the ClampMaxTags idiom) with a wider accumulator guard so the 30-day
    // ceiling fits, then clamped. A BLANK box means "the default"; a typed 0 is a REAL value
    // ("don't wait for the successor at all"), so the two must never collapse onto one meaning —
    // hence the anyDigit flag rather than leaning on the accumulator's 0.
    uint32_t ReadDeleteDeadlineMinutesBox(const winrt::Windows::UI::Xaml::Controls::TextBox& box)
    {
        if (!box)
        {
            return 1440;
        }
        const std::wstring t{ box.Text() };
        bool anyDigit = false;
        uint32_t v = 0;
        for (const wchar_t c : t)
        {
            if (c >= L'0' && c <= L'9')
            {
                anyDigit = true;
                if (v < 10000000)
                {
                    v = v * 10 + static_cast<uint32_t>(c - L'0');
                }
            }
        }
        return anyDigit ? ::Agentmaster::ClampCommandHandoverDeleteDeadlineMinutes(v) : 1440;
    }

    // Agentmaster (RENDERING.md §4c): read the Behavior tab's "release a hidden tab's GPU memory after
    // this many seconds" box. The ReadDeleteDeadlineMinutesBox rule: a BLANK box means the default (60),
    // a typed 0 is a REAL value (release as soon as the tab is hidden), so the two must never collapse
    // onto one meaning — hence the anyDigit flag. Digits are scraped (anything else is ignored), the
    // accumulator stops growing past 8 digits, and the result is clamped to one day.
    // Parameters: box — the seconds TextBox; null reads as the default.
    // Returns: the seconds to store (0..86400).
    uint32_t ReadHiddenReleaseSecondsBox(const winrt::Windows::UI::Xaml::Controls::TextBox& box)
    {
        if (!box)
        {
            return 60;
        }
        const std::wstring t{ box.Text() };
        bool anyDigit = false;
        uint32_t v = 0;
        for (const wchar_t c : t)
        {
            if (c >= L'0' && c <= L'9')
            {
                anyDigit = true;
                if (v < 10000000)
                {
                    v = v * 10 + static_cast<uint32_t>(c - L'0');
                }
            }
        }
        return anyDigit ? ::Agentmaster::ClampHiddenTerminalReleaseSeconds(v) : 60;
    }

    /// <summary>
    /// The FILE LINKS port box, read the way the Save reads it: digits only, 1-65535; anything else (an empty box included)
    /// is nullopt and means "the install's default".
    /// </summary>
    /// <param name="text">The box's text.</param>
    /// <returns>The port, or nullopt.</returns>
    std::optional<uint16_t> ParseFileLinkPortBox(std::wstring_view text)
    {
        const size_t a = text.find_first_not_of(L" \t");
        if (a == std::wstring_view::npos)
        {
            return std::nullopt;
        }
        const size_t b = text.find_last_not_of(L" \t");
        uint32_t port = 0;
        for (const wchar_t c : text.substr(a, b - a + 1))
        {
            if (c < L'0' || c > L'9' || port > 65535)
            {
                return std::nullopt;
            }
            port = port * 10 + static_cast<uint32_t>(c - L'0');
        }
        if (port == 0 || port > 65535)
        {
            return std::nullopt;
        }
        return static_cast<uint16_t>(port);
    }

    /// <summary>A URL's host, lowercased ("http://192.168.1.17:32594/x" -> "192.168.1.17"): the dropdown keeps an address
    /// across a port change by it.</summary>
    /// <param name="url">The URL.</param>
    /// <returns>The host ("" when there is none).</returns>
    /// <exception cref="std::bad_alloc">If the string cannot be allocated.</exception>
    std::wstring FileLinkUrlHost(std::wstring_view url)
    {
        const size_t scheme = url.find(L"://");
        std::wstring_view rest = scheme == std::wstring_view::npos ? url : url.substr(scheme + 3);
        rest = rest.substr(0, rest.find_first_of(L":/"));
        std::wstring host{ rest };
        for (auto& c : host)
        {
            if (c >= L'A' && c <= L'Z')
            {
                c = static_cast<wchar_t>(c - L'A' + L'a');
            }
        }
        return host;
    }

    /// <summary>A box's text without its first and last whitespace.</summary>
    /// <param name="s">The text.</param>
    /// <returns>The trimmed text.</returns>
    /// <exception cref="std::bad_alloc">If the string cannot be allocated.</exception>
    std::wstring TrimFileLinkBox(std::wstring_view s)
    {
        const size_t a = s.find_first_not_of(L" \t\r\n");
        if (a == std::wstring_view::npos)
        {
            return {};
        }
        const size_t b = s.find_last_not_of(L" \t\r\n");
        return std::wstring{ s.substr(a, b - a + 1) };
    }
}

namespace winrt::TerminalApp::implementation
{
    // Agentmaster (RENDERING.md §4c): see AgentManagerContent.h. The release switch needs the pause (a
    // terminal that keeps drawing keeps its device), and the seconds box needs both, so greying them
    // out makes "this does nothing now" legible at a glance (the notifications master-toggle idiom).
    void AgentManagerContent::_SyncHiddenRenderingControls()
    {
        // Inside a try: the two switches' Toggled handlers call this, and an exception that escapes a
        // XAML event handler ends the process. A failed property call only leaves a control's enabled
        // state stale until the next toggle or cog open (Rule #18: logged, never silent).
        try
        {
            const bool pauseOn = _setPauseHiddenTerminals && _setPauseHiddenTerminals.IsOn();
            if (_setReleaseHiddenDevices)
            {
                _setReleaseHiddenDevices.IsEnabled(pauseOn);
            }
            if (_setReleaseHiddenSeconds)
            {
                _setReleaseHiddenSeconds.IsEnabled(pauseOn && _setReleaseHiddenDevices && _setReleaseHiddenDevices.IsOn());
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_SyncHiddenRenderingControls");
        }
    }

    void AgentManagerContent::_CycleKeepAwake() noexcept
    {
        try
        {
            // Step from the mode this button SHOWS — the app's mode as this window last heard it (SetKeepAwakeShown) — and
            // ask the ONE hub (AGENT_MANAGER.md "Keep Awake"): it sets the mode, re-judges the hold at once (While running reads
            // the fleet in this click), logs the change and tells every window, this one included (its hop repaints later).
            auto& hub = ::Agentmaster::SharedKeepAwake();
            hub.SetMode(::Agentmaster::KeepAwakeNextMode(_keepAwakeMode), L"the Agent Manager button");
            // Repainted now from the hub, so the click's own button never waits for the listener's dispatcher hop.
            SetKeepAwakeShown(hub.Mode(), hub.Held());
        }
        catch (...)
        {
            // Only the repaint can throw (XAML content and brushes; SetMode never throws): the mode is set, and the next hub
            // notification repaints the button (Rule #18).
            ::Agentmaster::AgentLogCaughtException(L"_CycleKeepAwake");
        }
    }

    void AgentManagerContent::_UpdateKeepAwakeButton()
    {
        if (!_keepAwakeBtn)
        {
            return;
        }
        // Repaint only on an actual (mode, held) transition — SetKeepAwakeShown runs after every hub change in every window,
        // and rebuilding the content + resource overrides each time would churn (and flicker).
        if (_keepAwakeRendered && _keepAwakeRenderedMode == _keepAwakeMode && _keepAwakeRenderedHeld == _keepAwakeHeld)
        {
            return;
        }
        _keepAwakeRendered = true;
        _keepAwakeRenderedMode = _keepAwakeMode;
        _keepAwakeRenderedHeld = _keepAwakeHeld;

        // The icon is the one every Keep Awake surface draws for the mode (the menus' rows too): moon, power button, play.
        // Always's power button replaced U+EC46, a second, smaller moon that read as "asleep" (KeepAwakeModeGlyph).
        const wchar_t* glyph = ::Agentmaster::KeepAwakeModeGlyph(_keepAwakeMode);
        const wchar_t* label = L"Keep Awake";
        switch (_keepAwakeMode)
        {
        case ::Agentmaster::KeepAwakeMode::Off:
            label = L"Keep Awake";
            break;
        case ::Agentmaster::KeepAwakeMode::Always:
            label = L"Awake On";
            break;
        case ::Agentmaster::KeepAwakeMode::WhileRunning:
            label = L"Running Awake";
            break;
        }

        auto content = StackPanel{};
        content.Orientation(Orientation::Horizontal);
        content.Spacing(5);
        FontIcon icon;
        icon.FontFamily(FontFamily{ L"Segoe Fluent Icons" });
        icon.Glyph(glyph);
        icon.FontSize(12); // compact, matching the thinner actions-row buttons
        content.Children().Append(icon);
        content.Children().Append(Text(label, 11, false, 1.0));
        _keepAwakeBtn.Content(content);

        // Color: Off -> theme default; actively holding -> green; asked but not holding -> amber (While running with
        // no session running, or a hold Windows refused — KeepAwakeToneOf), so the user can tell at a glance whether
        // the machine is being kept awake right now. The colored states use PaintHoldButton so the fill (and white
        // text) hold through hover/press instead of reverting to the subtle theme hover brush — base/hover(lighter)/
        // pressed(darker) per state. The menus' Keep awake rows paint their selected segment with the same three colors.
        if (_keepAwakeMode == ::Agentmaster::KeepAwakeMode::Off)
        {
            ClearHoldButton(_keepAwakeBtn);
        }
        else if (_keepAwakeHeld)
        {
            PaintHoldButton(_keepAwakeBtn, 0xFF2E7D32, 0xFF3C9A42, 0xFF21601F); // green = holding now
        }
        else
        {
            PaintHoldButton(_keepAwakeBtn, 0xFF8A6D1B, 0xFFA8851F, 0xFF6B5414); // amber = armed (WhileRunning), nothing running
        }
    }

    std::pair<int, int> AgentManagerContent::_DormantCounts() const
    {
        int thisWindow = 0, fleet = 0;
        if (!_registry)
        {
            return { 0, 0 };
        }
        std::unordered_set<std::wstring> localIds;
        const bool haveLocal = static_cast<bool>(_localScopeProvider);
        if (haveLocal)
        {
            localIds = _localScopeProvider();
        }
        for (const auto& s : _registry->SnapshotLive()) // dormant == live && !started: the live subset suffices (perf — no archived deep copy)
        {
            if (!IsSessionDormant(s))
            {
                continue;
            }
            ++fleet;
            if (!haveLocal || localIds.find(s.id) != localIds.end())
            {
                ++thisWindow;
            }
        }
        return { thisWindow, fleet };
    }

    // Agentmaster (responsive launch bar): stage-collapse the toolbar's top row to the live pane width.
    // Measures each piece's natural width (DesiredSize — DPI/theme-proof) and picks the LEAST-collapsed
    // stage that fits: (A) full label + comfortable box -> (B) drop "launch a"/"session in" -> (C) shrink
    // the cwd box toward its floor (buttons stay inline) -> (D) wrap the launch buttons onto their own line
    // (the box reclaims the freed width). Idempotent + cheap; safe to call on every resize and whenever a
    // button's content/visibility changes. No layout loop — nothing here resizes _root (the pane owns it).
    void AgentManagerContent::_ReflowLaunchBar()
    {
        if (!_launchBar || !_launchBtns || !_cwdBox || !_toolbarCol)
        {
            return;
        }
        const double W = _lastRootWidth > 0.0 ? _lastRootWidth : (_root ? _root.ActualWidth() : 0.0);
        if (W <= 1.0)
        {
            return; // not laid out yet — SizeChanged drives the first real reflow
        }

        // Natural width of an element (0 when collapsed). Measure with a large finite bound (NoWrap text /
        // non-wrapping buttons treat it like infinity), so DesiredSize is the content width regardless of
        // how the element is currently arranged (e.g. _launchBtns while it sits on the wrapped 2nd line).
        const auto desired = [](const FrameworkElement& el) -> double {
            if (!el || el.Visibility() == Visibility::Collapsed)
            {
                return 0.0;
            }
            el.Measure(winrt::Windows::Foundation::Size{ 100000.0f, 100000.0f });
            return el.DesiredSize().Width;
        };

        // The two collapsible words read 0 once hidden, so cache their last visible width — we need it to
        // decide when there's room to UN-collapse them again.
        double laW = desired(_launchAText);
        if (laW > 0.0) { _measLaunchA = laW; } else { laW = _measLaunchA; }
        double siW = desired(_sessionInText);
        if (siW > 0.0) { _measSessionIn = siW; } else { siW = _measSessionIn; }

        const double amW = desired(_agentmasterText);
        const double dashW = desired(_dashText);
        const double togW = desired(_launchAgentBtn);
        const double btnsW = desired(_launchBtns); // Launch + visible Fork/Reopen/Activate + their inner spacing

        constexpr double kGap = 8.0; // _launchBar.Spacing
        constexpr double kMargin = 24.0; // _toolbarCol Margin L(12)+R(12)
        constexpr double kSlack = 12.0; // right-edge breathing room (+ a touch of hysteresis)
        constexpr double kWrapRightReserve = 17.0; // wrapped fill: the box ends this far from the window edge (12px _toolbarCol margin + a 5px gap)
        constexpr double kBoxPref = 504.0; // comfortable box width when there's room
        constexpr double kBoxFloor = 240.0; // smallest inline box (still shows the placeholder / a path tail)
        constexpr double kBoxHardMin = 160.0; // smallest box once the buttons have wrapped away

        const double avail = W - kMargin;

        // Row total = sum(child widths) + (childCount-1)*Spacing. Fixed (non-box) parts per config:
        //   Full inline    : [AM][dash][launchA][toggle][sessionIn] <box> [btns]  -> 6 gaps
        //   Collapsed inline: [AM][dash][toggle] <box> [btns]                     -> 4 gaps
        //   Wrapped (row 1): [AM][dash][toggle] <box FILLS ->|                     -> 3 gaps (btns on row 2)
        const double fullFixed = amW + dashW + laW + togW + siW + btnsW + 6.0 * kGap + kSlack;
        const double collapsedFixed = amW + dashW + togW + btnsW + 4.0 * kGap + kSlack;

        bool labelCollapsed = true;
        bool wrap = false;
        double boxMin = kBoxFloor; // non-wrap: content-grow bounds (the box sizes to its text between these)
        double boxMax = kBoxFloor;
        double fillW = 0.0; // wrap only: the explicit width that fills row 1 to the padded end

        if (avail - fullFixed >= kBoxPref)
        {
            // (A) Full label, comfortable box, buttons inline.
            labelCollapsed = false;
            boxMin = kBoxPref;
            boxMax = avail - fullFixed;
        }
        else if (avail - collapsedFixed >= kBoxPref)
        {
            // (B) Collapse the words; box still comfortable.
            boxMin = kBoxPref;
            boxMax = avail - collapsedFixed;
        }
        else if (avail - collapsedFixed >= kBoxFloor)
        {
            // (C) Shrink the box (floor..pref) but keep the buttons inline & visible.
            boxMin = kBoxFloor;
            boxMax = avail - collapsedFixed;
        }
        else
        {
            // (D) Wrap the buttons onto their own line. Nothing follows the box on row 1 now, so it FILLS
            // the row to the padded end (an explicit width — a horizontal StackPanel won't stretch a child
            // along its axis, so the apply below pins Min==Max==fillW) rather than sit content-sized with a gap.
            // Base the fill on the box's ACTUAL left edge (post-arrange transform, exact) instead of the
            // summed measurements — a small prefix-measurement undershoot was letting the filled box exceed
            // the window. When the words are still visible THIS pass (a direct A->D jump) subtract the width
            // they're about to lose, so the fill is correct immediately (no one-frame over/undershoot).
            wrap = true;
            double boxLeft = kMargin / 2.0 + amW + dashW + togW + 3.0 * kGap; // fallback if the transform fails
            try
            {
                boxLeft = _cwdBox.TransformToVisual(_root).TransformPoint(winrt::Windows::Foundation::Point{ 0.0f, 0.0f }).X;
                if (_launchAText && _launchAText.Visibility() == Visibility::Visible)
                {
                    boxLeft -= laW + siW + 2.0 * kGap; // the two words collapse this pass -> the box shifts left by that much
                }
            }
            catch (...)
            {
            }
            fillW = W - boxLeft - kWrapRightReserve; // box right edge lands at (W - 17): 5px inside the 12px right margin
            if (fillW < kBoxHardMin)
            {
                fillW = kBoxHardMin; // pathologically narrow pane: floor it (may clip) rather than go invisible
            }
        }

        if (boxMax < boxMin)
        {
            boxMax = boxMin;
        }

        // Apply: label visibility (B+ hides the two words), the box width, then the wrap state (move
        // _launchBtns to / from its own line). Inline (A/B/C) the box is content-sized between Min/Max;
        // wrapped (D) it's PINNED (Min==Max==fillW) so it stretches to fill row 1 to the padded end.
        const auto vis = labelCollapsed ? Visibility::Collapsed : Visibility::Visible;
        if (_launchAText && _launchAText.Visibility() != vis) { _launchAText.Visibility(vis); }
        if (_sessionInText && _sessionInText.Visibility() != vis) { _sessionInText.Visibility(vis); }
        if (wrap)
        {
            _cwdBox.MinWidth(fillW);
            _cwdBox.MaxWidth(fillW);
        }
        else
        {
            _cwdBox.MinWidth(boxMin);
            _cwdBox.MaxWidth(boxMax);
        }

        if (wrap != _launchBtnsWrapped)
        {
            if (wrap)
            {
                uint32_t idx = 0;
                if (_launchBar.Children().IndexOf(_launchBtns, idx))
                {
                    _launchBar.Children().RemoveAt(idx);
                }
                _launchBtns.HorizontalAlignment(HorizontalAlignment::Left);
                _launchBtns.VerticalAlignment(VerticalAlignment::Center);
                // -2 top margin tightens _toolbarCol's 6px row Spacing to a 4px gap below the title row
                // (without changing the shared Spacing, which also sets the gap above the actions row).
                _launchBtns.Margin(Thickness{ 0, -2, 0, 0 });
                _toolbarCol.Children().InsertAt(1, _launchBtns); // directly below the title row, above the actions row
            }
            else
            {
                uint32_t idx = 0;
                if (_toolbarCol.Children().IndexOf(_launchBtns, idx))
                {
                    _toolbarCol.Children().RemoveAt(idx);
                }
                _launchBtns.Margin(Thickness{ 0, 0, 0, 0 });
                _launchBtns.HorizontalAlignment(HorizontalAlignment::Left);
                _launchBtns.VerticalAlignment(VerticalAlignment::Center);
                _launchBar.Children().Append(_launchBtns); // back inline at the end of the title row
            }
            _launchBtnsWrapped = wrap;
        }
    }

    void AgentManagerContent::_UpdateActivateAllButton()
    {
        if (!_activateAllBtn)
        {
            return;
        }
        // Headline = THIS window's dormant count (the default, no-prompt action scope). The button hides
        // at 0; cross-window escalation is offered by the click prompt only when other windows also have
        // dormant tabs. Reads SessionInfo::started (maintained by the page from ConnectionState()).
        const auto [thisWindow, fleet] = _DormantCounts();
        (void)fleet;
        if (_activateAllBusy)
        {
            // The page's drip is running (500ms apart, 4 per 10s) — the operation takes many seconds, so
            // make it unmistakably "in progress": relabel + DISABLE the button (it stays put, showing the
            // remaining count ticking down as each tab wakes — a live progress readout), and keep it
            // visible even at 0 (SetActivateAllBusy(false) reverts to the normal hide-when-idle rule).
            _activateAllBtn.Content(winrt::box_value(winrt::hstring{ L"Activating " } + winrt::to_hstring(thisWindow) + L" tab" + (thisWindow == 1 ? L"" : L"s") + L"\x2026"));
            _activateAllBtn.IsEnabled(false);
            _activateAllBtn.Visibility(Visibility::Visible);
            _ReflowLaunchBar();
            return;
        }
        _activateAllBtn.IsEnabled(true);
        _activateAllBtn.Content(winrt::box_value(winrt::hstring{ L"Activate All Tabs (" } + winrt::to_hstring(thisWindow) + L")"));
        _activateAllBtn.Visibility(thisWindow > 0 ? Visibility::Visible : Visibility::Collapsed);
        _ReflowLaunchBar(); // the button just appeared/vanished/relabeled -> re-fit the row
    }

    // Agentmaster (eager-init / "Activate All Tabs" PACING): the page toggles this around its drip so the
    // Manager shows the operation is running. Disable the launch/cwd box (the user's "hands off, busy"
    // cue — the path picker is closed first so it can't linger over a disabled box), and refresh the
    // button into / out of its "Activating N tabs…" disabled state. Idempotent; UI thread only.
    void AgentManagerContent::SetActivateAllBusy(bool busy)
    {
        if (_activateAllBusy == busy)
        {
            return;
        }
        _activateAllBusy = busy;
        if (_cwdBox)
        {
            if (busy)
            {
                _ClosePathPicker(); // don't leave the dropdown hanging over a greyed-out box
            }
            _cwdBox.IsEnabled(!busy);
        }
        _UpdateActivateAllButton();
    }

    void AgentManagerContent::_OnActivateAllTabs()
    {
        const auto [thisWindow, fleet] = _DormantCounts();
        if (thisWindow <= 0 && fleet <= 0)
        {
            return; // nothing dormant anywhere
        }
        const int other = fleet - thisWindow;
        if (other <= 0)
        {
            // Only this window has dormant tabs (or it's the only window) -> just wake them, no prompt.
            if (_activateAllHandler)
            {
                _activateAllHandler(false);
            }
            return;
        }
        // Other windows ALSO have dormant tabs -> let the user choose the scope (the user's design:
        // "prompt for choice; if 1 window then automatically just that window").
        _ConfirmChoice(
            L"Activate dormant tabs",
            winrt::hstring{ std::wstring{ L"Start the Claude sessions that haven't initialized yet (restored tabs you haven't opened).\n\nThis window: " } + std::to_wstring(thisWindow) + L"   \x2022   All windows: " + std::to_wstring(fleet) + L"." },
            winrt::hstring{ std::wstring{ L"This window (" } + std::to_wstring(thisWindow) + L")" },
            winrt::hstring{ std::wstring{ L"All windows (" } + std::to_wstring(fleet) + L")" },
            [weak = get_weak()]() { if (auto self = weak.get()) { if (self->_activateAllHandler) { self->_activateAllHandler(false); } } },
            [weak = get_weak()]() { if (auto self = weak.get()) { if (self->_activateAllHandler) { self->_activateAllHandler(true); } } });
    }

    void AgentManagerContent::_UpdateReopenButton()
    {
        if (!_reopenBtn)
        {
            return;
        }
        // Recoverable == saved window records NOT currently open in this process (Engine-tracked).
        // Reads windows/*.json off disk, so keep this on the _Refresh cadence (registry changes), not
        // a hot path. Show the button only when there is something to recover.
        // Agentmaster (perf): RecoverableWindows() enumerates + parses every windows\<id>.json on disk,
        // and this runs on EVERY _Refresh (every registry notify). Cache the count for a few seconds —
        // a number on a button that is a few seconds stale is invisible, a disk directory walk per
        // notify on the UI thread is not (NtCreateFile leaves in the 2026-09-04 release profile).
        constexpr int64_t kReopenCountTtlMs = 5000;
        const int64_t nowTick = static_cast<int64_t>(::GetTickCount64());
        if (_reopenCountCheckedMs == 0 || nowTick - _reopenCountCheckedMs >= kReopenCountTtlMs)
        {
            _reopenCountCached = static_cast<int>(::Agentmaster::RecoverableWindows().size());
            _reopenCountCheckedMs = nowTick;
        }
        const auto n = _reopenCountCached;
        _reopenBtn.Content(winrt::box_value(winrt::hstring{ L"Reopen Windows (" } + winrt::to_hstring(n) + L")"));
        _reopenBtn.Visibility(n > 0 ? Visibility::Visible : Visibility::Collapsed);
        _ReflowLaunchBar(); // the button just appeared/vanished/relabeled -> re-fit the row
    }

    void AgentManagerContent::_OnReopenWindows()
    {
        ::Agentmaster::AppendStateLog(L"hooks.log", L"[reopen] button clicked\n");
        if (!_reopenWindowsHandler)
        {
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[reopen] no handler bound\n");
            return;
        }
        int n = 0;
        try
        {
            n = static_cast<int>(::Agentmaster::RecoverableWindows().size());
        }
        CATCH_LOG();
        ::Agentmaster::AppendStateLog(L"hooks.log", L"[reopen] recoverable N=" + std::to_wstring(n) + L"\n");
        if (n <= 0)
        {
            return;
        }
        const auto reopen = _reopenWindowsHandler;
        _Confirm(L"Reopen saved windows?",
                 winrt::hstring{ L"This reopens " } + winrt::to_hstring(n) + L" previously-saved window(s) at their saved position and layout. Their sessions stay archived until you restore them.",
                 L"Reopen",
                 [reopen]() {
                     ::Agentmaster::AppendStateLog(L"hooks.log", L"[reopen] confirm accepted -> handler\n");
                     if (reopen)
                     {
                         reopen();
                     }
                 });
    }

    void AgentManagerContent::_BuildSettingsOverlay()
    {
        // A dimmed, full-bleed modal layer over the whole Manager. Deliberately NOT a
        // ContentDialog: a text box inside a ContentDialog gets no keypresses in XAML Islands
        // (see the _renameBox note), and this surface has free-text fields (model, dir, count).
        // Living in the main visual tree, its TextBoxes behave normally.
        _settingsOverlay = Grid{};
        _settingsOverlay.Visibility(Visibility::Collapsed);
        _settingsOverlay.Background(SolidColorBrush{ ColorHelper::FromArgb(0xA0, 0x00, 0x00, 0x00) });
        Grid::SetRow(_settingsOverlay, 0);
        Grid::SetRowSpan(_settingsOverlay, 99); // cover every row of _root regardless of count
        Grid::SetColumnSpan(_settingsOverlay, 99);
        // Click on the backdrop = Cancel; the card swallows taps so inside-clicks don't close.
        _settingsOverlay.Tapped([this](const IInspectable&, const winrt::Windows::UI::Xaml::Input::TappedRoutedEventArgs&) {
            _HideSettings();
        });

        auto card = Border{};
        card.Background(SolidColorBrush{ ColorHelper::FromArgb(0xFF, 0x25, 0x25, 0x25) });
        card.BorderBrush(SolidColorBrush{ ColorHelper::FromArgb(0x90, 0x80, 0x80, 0x80) });
        card.BorderThickness(Thickness{ 1, 1, 1, 1 });
        card.CornerRadius(CornerRadius{ 8, 8, 8, 8 });
        card.Padding(Thickness{ 20, 16, 20, 16 });
        // Agentmaster: 920 DIP (800 + 15%) so the ten top-tab buttons fit on one row (730 held eight, 800
        // nine; then Messaging made ten, and the runner tab's label grew from "Tests Autorunner" to
        // "Prompt Queue Runner"). At 12 px Segoe UI plus each button's 12 + 12 padding the strip needs
        // ~826 DIP; 920 minus the 20 + 20 padding and the 1 + 1 border leaves 878 (800 left 758, which
        // cut "Claude" short and hid "About" past the card's right edge).
        // ⚠ The strip is a plain horizontal StackPanel: a button that does not fit is CLIPPED with no
        // scroll or overflow cue, so re-measure the labels and widen this again whenever a tab is added
        // or renamed.
        // Tradeoffs of the fixed width: a Manager page narrower than the card clips BOTH card edges
        // (Center alignment of an oversized child), and the description panel left of the card
        // (_settingsLocalTip, AnchorTopLeftOutside) needs 140 DIP of room plus its gaps there, so it
        // falls back to floating tooltips on a page narrower than ~1240 DIP (~1120 at 800).
        card.Width(920);
        card.HorizontalAlignment(HorizontalAlignment::Center);
        card.VerticalAlignment(VerticalAlignment::Center);
        card.RequestedTheme(ElementTheme::Dark);
        card.Tapped([](const IInspectable&, const winrt::Windows::UI::Xaml::Input::TappedRoutedEventArgs& e) {
            e.Handled(true);
        });
        // Agentmaster (SIDE_PANEL.md §2i "Settings over the tab"): Tab and Shift+Tab CYCLE inside the card — past Save they
        // come back to the first top tab — instead of walking out of the modal into whatever its dim covers: the Agent
        // Manager page's controls here, and over the window's tab (ShowSettingsOverlayIn) the side panel's filter box and the
        // tab strip, where the keyboard would vanish from sight (the terminal itself is kept out by the column's focus guard).
        card.TabFocusNavigation(KeyboardNavigationMode::Cycle);

        // Agentmaster: the cog is organized into TOP TABS — a horizontal button-tab strip swapping one
        // scrollable panel per settings group (the _SwitchEnvTab idiom; deliberately NOT a Pivot, which
        // themes unreliably under XAML Islands). Save/Cancel is a fixed footer OUTSIDE the tabs (always
        // reachable). Each section below appends into one of the eight group panels; the `panel` variable is
        // RESEATED at every group boundary (a StackPanel is a ref-counted handle, so `panel = claudePanel`
        // just re-points it) so the per-control creation code stays byte-for-byte identical to before.
        auto outer = StackPanel{};
        outer.Spacing(8);
        outer.Children().Append(Text(L"Agentmaster Settings", 18, true, 1.0));

        // The eight group panels (built empty; filled by the sections below, in this label order).
        auto sessionsPanel = StackPanel{};
        sessionsPanel.Spacing(10);
        auto presetsPanel = StackPanel{}; // PRESETS (HARNESSES.md §8.1): providers + named launch configurations
        presetsPanel.Spacing(10);
        auto autorunnerPanel = StackPanel{};
        autorunnerPanel.Spacing(10);
        auto behaviorPanel = StackPanel{};
        behaviorPanel.Spacing(10);
        auto commandsPanel = StackPanel{}; // COMMANDS.md §6a — the /handover family customization
        commandsPanel.Spacing(10);
        auto notificationsPanel = StackPanel{};
        notificationsPanel.Spacing(10);
        auto messagingPanel = StackPanel{}; // MESSAGING.md — the Telegram bot
        messagingPanel.Spacing(10);
        auto tabsPanel = StackPanel{};
        tabsPanel.Spacing(10);
        auto claudePanel = StackPanel{};
        claudePanel.Spacing(10);
        auto aboutPanel = StackPanel{};
        aboutPanel.Spacing(10);

        // The tab strip + the single content scroller. _settingsTabButtons / _settingsTabPanels are
        // parallel-indexed for _SwitchSettingsTab, which swaps panel i into _settingsScroll.
        _settingsTabButtons.clear();
        _settingsTabPanels.clear();
        _settingsTabResets.clear();
        auto tabStrip = StackPanel{};
        tabStrip.Orientation(Orientation::Horizontal);
        tabStrip.Spacing(0);
        tabStrip.Margin(Thickness{ 0, 2, 0, 0 });
        // ONE scroller whose Content is SWAPPED to the selected tab's panel (the ContentPresenter-swap
        // idiom the user asked for — not six overlapping ScrollViewers). _SwitchSettingsTab sets
        // _settingsScroll.Content(panel), which cleanly detaches the previous panel (single parent) and
        // re-projects the new one — so a panel is never double-parented and never renders as an empty
        // ContentPresenter. Content is only ever set in _SwitchSettingsTab, AFTER the panels are populated.
        _settingsScroll = ScrollViewer{};
        _settingsScroll.VerticalScrollBarVisibility(ScrollBarVisibility::Auto);
        _settingsScroll.HorizontalScrollBarVisibility(ScrollBarVisibility::Disabled);
        _settingsScroll.MaxHeight(470);
        // `reset` (optional): this tab's "Reset" handler — see _settingsTabResets. Pass nullptr
        // (the default, what every tab but Commands does today) and the footer button simply
        // isn't offered while that tab is showing.
        const auto addSettingsTab = [&](const wchar_t* label, const wchar_t* tip, const StackPanel& body, std::function<void()> reset = nullptr) {
            const int index = static_cast<int>(_settingsTabButtons.size());
            auto btn = Button{};
            btn.Content(winrt::box_value(winrt::hstring{ label }));
            btn.FontSize(12);
            btn.Padding(Thickness{ 12, 3, 12, 3 });
            btn.BorderThickness(Thickness{ 0, 0, 0, 0 });
            AgentSetTip(btn, winrt::hstring{ tip });
            btn.Click([this, index](const IInspectable&, const RoutedEventArgs&) { _SwitchSettingsTab(index); });
            tabStrip.Children().Append(btn);
            _settingsTabButtons.push_back(btn);
            _settingsTabPanels.push_back(body); // _SwitchSettingsTab swaps the selected panel into _settingsScroll
            _settingsTabResets.push_back(std::move(reset)); // parallel-indexed; empty => no Reset button on this tab
        };

        // The sections below run top-to-bottom; `panel` starts on About (the version + updates block leads
        // it) and is reseated at each group boundary. The tab strip + scroller are assembled below, after
        // the panels are filled (so the first _SwitchSettingsTab swaps in a populated panel).
        auto panel = aboutPanel;

        // Agentmaster: build identity line at the very top — the release VERSION (read live from the
        // package manifest; the release pipeline stamps Package-Rel.appxmanifest, a dev loose layout
        // shows its own manifest version), the git COMMIT this build was made from (build-stamped via
        // AgentmasterBuildInfo.g.h), and whether this is the RELEASE or DEV install (package family:
        // Agentmaster vs AgentmasterDev) plus the compile CONFIGURATION (Debug/Release). Full detail
        // (branch, package family name) rides a hover tooltip.
        {
            std::wstring version{ L"?" };
            try
            {
                version = std::wstring{ CascadiaSettings::ApplicationVersion() };
            }
            CATCH_LOG();
            // A PORTABLE copy's release version is the exe-side .am-version stamp (the zip ships
            // it; the in-place update rewrites it) — the module file version above is upstream's
            // build number, which would contradict the updater's own "You're on vX.Y.Z".
            const bool portable = ::Agentmaster::Updater::IsPortableUpdateTarget();
            if (portable)
            {
                try
                {
                    const auto stamp = ::Agentmaster::Updater::PortableVersionFromDir(::Agentmaster::Profiles::detail::ExeDirPath());
                    if (stamp.major != 0 || stamp.minor != 0 || stamp.patch != 0)
                    {
                        version = ::Agentmaster::Updater::VersionToString(stamp);
                    }
                }
                CATCH_LOG();
            }

            const std::wstring pfn = ::Agentmaster::Profiles::PackageFamilyName();
            const std::wstring channel = portable                                    ? std::wstring{ L"Portable" } :
                                         pfn.empty()                                 ? std::wstring{ L"Unpackaged" } :
                                         ::Agentmaster::Profiles::IsDevPackage()     ? std::wstring{ L"Dev" } :
                                                                                       std::wstring{ L"Release" };
#if defined(_DEBUG)
            const std::wstring config{ L"Debug" };
#else
            const std::wstring config{ L"Release" };
#endif
            const std::wstring commit{ AGENTMASTER_COMMIT_HASH };
            const std::wstring branch{ AGENTMASTER_COMMIT_BRANCH };

            // e.g. "v0.0.1.0  ·  3c4e2a942  ·  Dev · Debug"  (· = U+00B7, always trailed by a space
            // so the \x00B7 hex escape can't swallow a following hex digit).
            const std::wstring line = L"v" + version + L"  \x00B7  " + commit + L"  \x00B7  " + channel + L" \x00B7 " + config;
            auto sub = Text(winrt::hstring{ line }, 12, false, 0.6);

            std::wstring tip = L"Version " + version + L"\nCommit " + commit + L" (" + branch + L")\nChannel " + channel;
            if (!pfn.empty())
            {
                tip += L" (" + pfn + L")";
            }
            tip += L"\nConfiguration " + config;
            tip += L"\n\nExactly which build this is \x2014 quote it in a bug report. Release and Dev install side by side, so the channel says which of the two you are looking at.";
            AgentSetTitledTip(sub, L"This build", winrt::hstring{ tip });
            panel.Children().Append(sub);
        }

        // UPDATES (Agentmaster updater; Updater.h) — check GitHub Releases for a newer version
        // (the same prompt the startup check shows) + the pre-release opt-in. The status label
        // beside the button shows "vX.Y.Z available!" in dark green when a newer release exists
        // (filled by a silent check kicked when the cog opens — see _ShowSettings/_CheckForUpdates).
        panel.Children().Append(SettingsSeparator(L"UPDATES"));
        {
            auto row = StackPanel{};
            row.Orientation(Orientation::Horizontal);
            row.Spacing(8);
            row.VerticalAlignment(VerticalAlignment::Center);
            _setCheckUpdates = Button{};
            _setCheckUpdates.Content(winrt::box_value(L"Check for updates"));
            AgentSetTip(_setCheckUpdates, L"Check GitHub for a newer Agentmaster release, then choose to update now, postpone (3 / 7 / 30 days), or skip this version.");
            _setCheckUpdates.Click([this](const IInspectable&, const RoutedEventArgs&) { _CheckForUpdates(true); });
            row.Children().Append(_setCheckUpdates);

            // "Current version changelog" — opens THIS build's GitHub release page (the changelog fixated
            // on the installed version). Always shown; the URL is fixed for the process lifetime. Opened
            // off-thread (a browser launch can stall) like the per-tab overlay's Open-Path.
            const std::wstring curChangelogUrl =
                ::Agentmaster::Updater::ReleasePageForTag(::Agentmaster::Updater::VersionToString(::Agentmaster::Updater::CurrentInstallVersion()));
            _setCurrentChangelog = HyperlinkButton{};
            _setCurrentChangelog.Content(winrt::box_value(L"Current version changelog"));
            _setCurrentChangelog.Padding(Thickness{ 4, 2, 4, 2 });
            _setCurrentChangelog.FontSize(12);
            AgentSetTip(_setCurrentChangelog, L"Open the GitHub release notes for the version you're running");
            _setCurrentChangelog.Click([curChangelogUrl](const IInspectable&, const RoutedEventArgs&) {
                if (!curChangelogUrl.empty())
                {
                    std::thread([curChangelogUrl]() { ::ShellExecuteW(nullptr, L"open", curChangelogUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL); }).detach();
                }
            });
            row.Children().Append(_setCurrentChangelog);

            // "Update's changelog" — opens the AVAILABLE update's release page; revealed only after a
            // check finds one (_lastUpdateChangelogUrl + Visibility set in _CheckForUpdates' completion).
            _setUpdateChangelog = HyperlinkButton{};
            _setUpdateChangelog.Content(winrt::box_value(L"Update's changelog"));
            _setUpdateChangelog.Padding(Thickness{ 4, 2, 4, 2 });
            _setUpdateChangelog.FontSize(12);
            _setUpdateChangelog.Visibility(Visibility::Collapsed);
            AgentSetTip(_setUpdateChangelog, L"Open the GitHub release notes for the available update");
            _setUpdateChangelog.Click([this](const IInspectable&, const RoutedEventArgs&) {
                const std::wstring u = _lastUpdateChangelogUrl;
                if (!u.empty())
                {
                    std::thread([u]() { ::ShellExecuteW(nullptr, L"open", u.c_str(), nullptr, nullptr, SW_SHOWNORMAL); }).detach();
                }
            });
            row.Children().Append(_setUpdateChangelog);
            panel.Children().Append(row);
        }
        // Status label ("vX.Y.Z available!" dark green / "up to date" / "Checking…") on its OWN row
        // beneath the action row — kept off the action row so the button + the two changelog links fit
        // the 460-wide card without clipping (the cog's ScrollViewer scrolls vertically only).
        _setUpdateStatus = TextBlock{};
        _setUpdateStatus.Opacity(0.9);
        _setUpdateStatus.FontSize(12);
        _setUpdateStatus.TextWrapping(TextWrapping::Wrap);
        panel.Children().Append(_setUpdateStatus);

        _setAllowPrerelease = ToggleSwitch{};
        _setAllowPrerelease.Header(winrt::box_value(L"Allow updating to pre-release versions"));
        AgentSetTip(_setAllowPrerelease, L"When on, update checks also consider GitHub pre-releases (beta builds), not just stable releases. Off by default. Applies immediately \x2014 no Save needed.");
        // INSTANT-APPLY (no Save gate): flipping the switch persists immediately via a freshest-disk
        // RMW of just this field (the showSummaryPanel idiom) — a flip followed by a backdrop-tap
        // close used to be silently discarded, reading as "the checkbox doesn't persist". The form no
        // longer owns the field: the Save path preserves it from disk, the switch re-seeds from disk
        // at every cog open (behind _seedingAllowPrerelease so the programmatic IsOn can't re-fire
        // this), and the startup/hourly checks read settings.json fresh each pass (Updater::ReadPrefs)
        // — so no broadcast is needed for correctness anywhere.
        _setAllowPrerelease.Toggled([this](const IInspectable&, const RoutedEventArgs&) {
            if (_seedingAllowPrerelease)
            {
                return; // a cog-open seed, not a user flip
            }
            // Guarded: this runs straight off a XAML event — an escape would fail-fast the app over
            // a settings write. A failed flip is logged and harmless (the switch re-seeds from disk
            // at the next cog open, so UI and truth re-converge).
            try
            {
                const bool on = _setAllowPrerelease.IsOn();
                _appSettings.allowUpdatePrerelease = on;
                auto disk = ::Agentmaster::LoadAppSettings();
                disk.allowUpdatePrerelease = on;
                ::Agentmaster::SaveAppSettings(disk);
                ::Agentmaster::LogNav(std::wstring{ L"update-prerelease -> " } + (on ? L"on" : L"off"));
                // Re-run the silent check so the "vX.Y.Z available!" label + changelog link reflect the
                // new channel right away (release channel only — _CheckForUpdates gates itself).
                _CheckForUpdates(false);
            }
            catch (...)
            {
                try
                {
                    ::Agentmaster::LogNav(L"update-prerelease toggle FAILED (exception swallowed)");
                }
                catch (...)
                {
                    // logger-failed: nothing left to report through
                }
            }
        });
        panel.Children().Append(_setAllowPrerelease);

        // NIGHTLY opt-in — a tier BELOW pre-release (Updater.h IsNightlyTag/ReleaseAllowedOnChannel):
        // a nightly is an unstable DEVELOPMENT build whose tag contains "nightly" (e.g.
        // v0.6.10-prerelease-nightly, published as a GitHub prerelease). It is ALWAYS skipped — by
        // the startup/hourly checks AND "Check for updates", even with pre-releases allowed — unless
        // this switch is on. Turning it ON is gated behind an explicit warning confirm: the Toggled
        // handler REVERTS the switch first (behind the seeding latch — it must never show ON while
        // nothing is accepted/persisted), asks, and re-applies programmatically only on "I
        // understand" — so EVERY attempt to enable re-asks, and a Cancel/backdrop dismiss leaves the
        // switch honestly OFF with no state written. OFF needs no warning. Same INSTANT-APPLY
        // freshest-disk RMW as the pre-release switch above (_ApplyAllowNightly).
        _setAllowNightly = ToggleSwitch{};
        _setAllowNightly.Header(winrt::box_value(L"Allow updating to nightly builds (unstable)"));
        AgentSetTip(_setAllowNightly, L"When on, update checks also consider NIGHTLY builds \x2014 unstable development versions (release tags containing \x201Cnightly\x201D) that may have memory leaks, CPU issues, and crashes. Nightlies are otherwise ALWAYS skipped, even with pre-releases allowed. Turning this on asks for confirmation first. Applies immediately \x2014 no Save needed.");
        _setAllowNightly.Toggled([this](const IInspectable&, const RoutedEventArgs&) {
            if (_seedingAllowNightly)
            {
                return; // a cog-open seed / our own revert-then-ask + confirm-apply writes, not a user flip
            }
            // Guarded like the pre-release switch: this runs straight off a XAML event — an escape
            // would fail-fast the app. A failed flip is logged and harmless (the switch re-seeds
            // from disk at the next cog open, so UI and truth re-converge).
            try
            {
                if (_setAllowNightly.IsOn())
                {
                    // Revert FIRST, then warn — the requested opt-in gate: nightly may cost the
                    // user their work, so it lands only on an explicit, informed accept.
                    _seedingAllowNightly = true;
                    _setAllowNightly.IsOn(false);
                    _seedingAllowNightly = false;
                    _Confirm(L"Enable nightly updates?",
                             L"Nightly builds are unstable development versions. They may have memory leaks, CPU issues, and crashes.\n\nUse them if you wish to contribute and help testing \x2014 but be willing to have your work suddenly interrupted.",
                             L"I understand \x2014 enable nightly",
                             [this]() {
                                 _seedingAllowNightly = true;
                                 _setAllowNightly.IsOn(true);
                                 _seedingAllowNightly = false;
                                 _ApplyAllowNightly(true);
                             });
                    return;
                }
                _ApplyAllowNightly(false); // turning OFF needs no warning
            }
            catch (...)
            {
                try
                {
                    ::Agentmaster::LogNav(L"update-nightly toggle FAILED (exception swallowed)");
                }
                catch (...)
                {
                    // logger-failed: nothing left to report through
                }
            }
        });
        panel.Children().Append(_setAllowNightly);

        // (The "Uninstall Agentmaster…" button is built at the END of the About tab, after the Profile row.)

        // === SESSIONS tab ===
        panel = sessionsPanel;
        panel.Children().Append(SettingsSeparator(L"CLAUDE SESSIONS", true)); // leading section
        _setSkipPermissions = ToggleSwitch{};
        _setSkipPermissions.Header(winrt::box_value(L"Skip permission prompts (bypass)"));
        AgentSetTip(_setSkipPermissions, L"Launch new sessions with --dangerously-skip-permissions \x2014 auto-accepts tool prompts so an unattended session never wedges on one. Off pins normal prompts instead. (It does NOT skip Claude's workspace-trust dialog \x2014 that is the setting below.)");
        panel.Children().Append(_setSkipPermissions);
        _setShimSkipPermissions = ToggleSwitch{};
        _setShimSkipPermissions.Header(winrt::box_value(L"Skip them for a claude you type in a tab too"));
        AgentSetTip(_setShimSkipPermissions, L"When you type claude yourself in one of Agentmaster's tabs, start it with --dangerously-skip-permissions as well. Off: it starts in Claude Code's own permission mode, like in any other terminal. Applies to the next claude you type; one that is running keeps its mode. The switch above is for the sessions Agentmaster starts.");
        panel.Children().Append(_setShimSkipPermissions);
        // Agentmaster: pre-trust the working directory so Claude's startup "Is this a project you
        // trust?" modal can never park an unattended tab (SessionModels.h / ClaudeSpawn.h).
        _setTrustWorkspace = ToggleSwitch{};
        _setTrustWorkspace.Header(winrt::box_value(L"Trust the working directory automatically"));
        AgentSetTip(_setTrustWorkspace, L"Before launching, mark the session's folder (its git repo, if any) as trusted in ~/.claude.json \x2014 the fix Claude Code itself suggests. Without it every session in a new folder stops on Claude's \"Is this a project you trust?\" prompt, which an unattended tab cannot answer: no prompt is ever submitted, the Tests Autorunner can't drive it, and a /handover briefing is eaten by the menu. Worst in your home folder, which Claude refuses to remember \x2014 it asks again every single launch. Off = never touch ~/.claude.json and answer the prompt yourself.");
        panel.Children().Append(_setTrustWorkspace);
        _setModel = TextBox{};
        _setModel.Header(winrt::box_value(L"Model"));
        _setModel.PlaceholderText(L"As Is \x2014 blank keeps Claude's default (e.g. opus / sonnet)");
        AgentSetTip(_setModel, L"Model new sessions launch with (like /model) \x2014 e.g. opus or sonnet. Blank keeps Claude's own default.");
        panel.Children().Append(_setModel);
        // Launch-model picker: the models every "Open New Session Here" / "Fork session" submenu
        // offers (the Manager board/tree + External row menus, the Sessions page, the WT tab menu).
        // Multi-line like the env editor — one "Display name | model-id" per line; ParseLaunchModels
        // is lenient (';' separates too, '#' comments, a bare model id is its own label) — and LIVE-
        // LEXED exactly like the env editors: the box's own border is suppressed so the wrapping
        // Border (recolored green/amber/red by LexLaunchModelsText) is the status indicator, with a
        // counts + first-issue status line beneath (_RefreshLaunchModelsLex).
        _setLaunchModels = TextBox{};
        _setLaunchModels.Header(winrt::box_value(L"Launch models (the \x201COpen New Session Here\x201D / \x201C" L"Fork session\x201D picker)"));
        _setLaunchModels.AcceptsReturn(true);
        _setLaunchModels.TextWrapping(TextWrapping::NoWrap);
        _setLaunchModels.FontFamily(FontFamily{ L"Consolas" });
        _setLaunchModels.FontSize(12);
        _setLaunchModels.MinHeight(64);
        _setLaunchModels.MaxHeight(140);
        _setLaunchModels.BorderThickness(Thickness{ 0, 0, 0, 0 });
        ScrollViewer::SetVerticalScrollBarVisibility(_setLaunchModels, ScrollBarVisibility::Auto);
        _setLaunchModels.PlaceholderText(L"Display name | model-id \x2014 one per line (e.g. Opus | opus)");
        AgentSetTip(_setLaunchModels, L"The models every \x201COpen New Session Here\x201D and \x201C" L"Fork session\x201D submenu offers \x2014 on the Manager's board/tree and External menus, the Sessions page, and a tab's right-click menu. One \x201C" L"Display name | model-id\x201D per line: the left side is the menu label, the right is launched as --model <id> (that session only \x2014 \x201C" L"Default\x201D keeps the Model box above). An ALIAS (opus / sonnet / fable) always launches the LATEST model of that family; a full id (claude-opus-4-8) pins that exact version. '#' comments a line; clear the box to offer just Default.");
        _setLaunchModels.TextChanged([this](const IInspectable&, const TextChangedEventArgs&) { _RefreshLaunchModelsLex(); });
        _setLaunchModelsBorder = Border{};
        _setLaunchModelsBorder.BorderThickness(Thickness{ 1, 1, 1, 1 });
        _setLaunchModelsBorder.CornerRadius(CornerRadius{ 2, 2, 2, 2 });
        _setLaunchModelsBorder.BorderBrush(Fill(0x60, 0x80, 0x80, 0x80)); // subtle neutral until the lexer paints it
        _setLaunchModelsBorder.Child(_setLaunchModels);
        panel.Children().Append(_setLaunchModelsBorder);
        _setLaunchModelsStatus = Text(L"", 11, false, 0.7);
        _setLaunchModelsStatus.TextWrapping(TextWrapping::Wrap);
        panel.Children().Append(_setLaunchModelsStatus);
        // Agentmaster (current-model adornment): the Anthropic model-FAMILY words the model shortener
        // recognizes (ShortModelName — the "fable-5" / "opus-4.6" text on the board card, the per-tab
        // overlay, and the tab tooltip). Only a BARE --model alias consults it (a full "claude-…" id —
        // the transcript's usual shape — shortens regardless), so this needs editing exactly once per
        // NEW family Anthropic ships. Plain comma-separated words; REPLACES the built-in list.
        _setModelFamilies = TextBox{};
        _setModelFamilies.Header(winrt::box_value(L"Model families (short model display)"));
        _setModelFamilies.PlaceholderText(winrt::hstring{ std::wstring{ L"blank = built-ins: " } + std::wstring{ ::Agentmaster::kDefaultModelFamilies } });
        AgentSetTip(_setModelFamilies, L"The Anthropic model-family words the short model display recognizes (comma-separated, case-insensitive) \x2014 shown as e.g. \x201C" L"fable-5\x201D on the board card, the tab tooltip, and the per-tab overlay. Add a word here when a new Claude family ships. Only a bare --model alias needs this; a full \x201C" L"claude-\x2026\x201D id always shortens. Blank falls back to the built-in list.");
        panel.Children().Append(_setModelFamilies);
        _setIncludeCoAuthored = ToggleSwitch{};
        _setIncludeCoAuthored.Header(winrt::box_value(L"Include co-authored-by in commits"));
        AgentSetTip(_setIncludeCoAuthored, L"When off, commits Claude makes omit the \x201C" L"Co-authored-by\x201D trailer. Applies to new sessions.");
        panel.Children().Append(_setIncludeCoAuthored);
        // Agentmaster (PENDING_INPUT.md §11 — the FORK CARRY). Lives here, not beside the §10 re-fill on the
        // Prompt Queue Runner tab: when it was placed, that tab (then "Tests Autorunner") was dev-or-debug
        // only, and forking (with its draft) is a release feature. The tab is in every build since
        // 2026-10-09, but the toggle stays here: forking is a session action, not a queue one.
        // Read live by the fork seams + the fill pump (_appSettings), so a Save applies to the next fork.
        _setCarryDraftOnFork = ToggleSwitch{};
        _setCarryDraftOnFork.Header(winrt::box_value(L"Copy my unsent prompt into a forked session"));
        AgentSetTip(_setCarryDraftOnFork, L"When you fork a session \x2014 a tab's \x201C" L"Fork session\x201D (or Ctrl+Shift+D), the Manager's Fork, or the Sessions page's Fork here \x2014 the message sitting UNSENT in the source's input box is typed into the new fork's box as well, WITHOUT pressing Enter, so the fork starts one Enter away from the same prompt. The source keeps its copy.\n\nPasted blocks come across as the real pasted text: each [Pasted text #N +M lines] is rebuilt from what you actually pasted (Agentmaster records every paste it passes to Claude), so the fork's box shows the same placeholder backed by the same content \x2014 never the bare label, which Claude would send as literal text. A draft whose pasted block can't be matched for certain (or that holds an image) is not copied at all.\n\nNever fights you: if you start typing into the fork before it lands, your text wins. Off: forks start with an empty input box.");
        panel.Children().Append(_setCarryDraftOnFork);
        // HOOKS.md "API-error turns": the API-ERROR REWIND before a resume (AppSettings::resumeApiErrorTurns). Every
        // resume seam reads it fresh from settings.json, so Save applies it to the next resume with no live push.
        _setResumeApiErrorTurns = ToggleSwitch{};
        _setResumeApiErrorTurns.Header(winrt::box_value(L"Continue a turn that ended in an API error when its session is resumed"));
        AgentSetTip(_setResumeApiErrorTurns, L"A turn can die on an API error \x2014 \x201C" L"Connection lost mid-response\x201D, an overloaded or rate-limited API, a server error. Resuming such a session (Restart session, entering a Deactivated or restored tab, Resume here on the Sessions page) normally leaves Claude sitting at the error.\n\nWith this on, Agentmaster first adds ONE line to the session's transcript \x2014 the same line Claude Code writes when you rewind with Esc Esc \x2014 that steps the conversation back to just before the failed response. The resumed Claude then sees an interrupted turn and continues it by itself (Claude Code's CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1, which Agentmaster puts in the Global environment variables; a Restart or a Fork asks first: interrupted or uninterrupted). Nothing is deleted: the error and the half-written reply stay in the file on an abandoned branch.\n\nA refusal or a safety block is never retried. Restart waits (up to 15 s) for the old Claude to exit before it writes the line, because that Claude would otherwise put the error back on exit. Off: a resumed errored session waits at the error for you to type.");
        panel.Children().Append(_setResumeApiErrorTurns);
        // HOOKS.md "Connection lost mid-response — the automatic restart" (AppSettings::autoRestartOnConnectionLost; the user's
        // request of 2026-11-08, widened to every cut-off response and to every temporary API failure on 2026-11-10, one series of
        // restarts per stretch of trouble on 2026-11-25, and failed sign-ins on 2026-11-26). Sits under the take-back switch
        // because it NEEDS it: the restart heals only by taking the error back. Each window reads it from its own settings copy,
        // which this Save and the broadcast keep current, so it applies to the next such error with no restart of the app.
        // ⚠ flows/06-interrupted-work.md INT-12 names the header: change both together.
        _setAutoRestartConnectionLost = ToggleSwitch{};
        _setAutoRestartConnectionLost.Header(winrt::box_value(L"Restart a session by itself after a cut-off response, a temporary API failure or a failed sign-in"));
        AgentSetTip(_setAutoRestartConnectionLost, L"When a turn dies because Claude's response was cut off \x2014 \x201C" L"API Error: Connection lost mid-response\x201D, \x201CThe response stopped arriving\x201D, \x201CServer error mid-response\x201D or any other error that ends \x201CThe response above may be incomplete.\x201D, and the \x201C\x2026 before a response was produced. Try again.\x201D ones \x2014 Agentmaster restarts that session by itself as \x201CRestart uninterrupted\x201D: the error is taken back (the switch above) and the restarted Claude continues the turn. No question is asked and the tab is not brought to the front; the restart happens in the window that holds the tab.\n\nA temporary API failure that Claude Code's own retries could not get past \x2014 an overloaded or failing server (\x201C" L"500 Internal server error\x201D, \x201C" L"529 Overloaded\x201D, any 5xx), \x201CServer is temporarily limiting requests (not your usage limit)\x201D, \x201C" L"Connection error.\x201D, \x201CRequest timed out\x201D and the like \x2014 is restarted the same way. These errors are recognized by their words and by their HTTP status, not by one exact message. A cut-off response restarts at once; every later try of a stretch of trouble waits longer: 30 s, 1, 2, 4, 8, then every 10 minutes (up to 10 % sooner per session, so one outage does not restart them all at once), for 6 hours. The first session the API answers again wakes the others, 10 s apart.\n\nA failed sign-in \x2014 \x201CNot logged in \x00B7 Please run /login\x201D, \x201CPlease run /login \x00B7 API Error: 401\x2026\x201D, \x201CLogin expired\x201D, \x201COAuth token revoked\x201D \x2014 is restarted once the Claude login that every claude.exe shares changes: your /login in any tab, or another Claude Code refreshing it. Agentmaster watches only the time of Claude's login file, never its contents. While the login has not changed it waits for a sign-in instead of restarting; its tries are spaced 30 s, 1, 2, 4, 8, 16, then 30 minutes apart at least, for 6 hours.\n\nNever restarted: anything else that needs you \x2014 a usage or session limit, usage credits, billing, an API key, a cloud provider's credentials, \x201Cuse /model to switch\x201D, a refusal, a prompt that is too long, a certificate problem \x2014 nor an error it does not recognize.\n\nAn unsent message in that session's input box is carried across the restart and typed back. The restart waits while you are typing in that box, while a prompt is being delivered, and while Claude still runs background work (a shell or an agent) that a restart would end. It never restarts twice for the same error. The tab's badge counts down to the next try, with Restart now and Stop (so does the Telegram card). A session you chose to keep stopped (\x201C" L"Fork interrupted\x201D / \x201CRestart interrupted\x201D) is never restarted by it.\n\nThe Error notification waits: one toast only if the automatic restart gives up (at most one per kind of error every 5 minutes). A Prompt Queue Runner that the error paused (stop on error) is set back to Auto once the API answers again.\n\nNeeds \x201C" L"Continue a turn that ended in an API error\x201D: without it a restart cannot continue the turn. Off: the session waits at the error for you, as before.");
        panel.Children().Append(_setAutoRestartConnectionLost);
        // HOOKS.md "Background work a restart stopped — the wake" (AppSettings::wakeAfterStoppedBackgroundWork; the user's request
        // of 2026-12-04 and their picks: wake with a prompt, only for work the LAST turn waited on, "Resume" with what stopped as a
        // system-reminder, today's restart question mapped). Sits with the two switches above: all three get a restarted session
        // going again. Each window reads it from its own settings copy (this Save and the broadcast keep it current) when it arms
        // a watch and again when it sends, so it applies to the next restart with no restart of the app.
        _setWakeStoppedBackgroundWork = ToggleSwitch{};
        _setWakeStoppedBackgroundWork.Header(winrt::box_value(L"Wake a session whose background work a restart stopped"));
        AgentSetTip(_setWakeStoppedBackgroundWork, L"A turn can end while background work it started still runs \x2014 a run_in_background shell, a Monitor watch, a background agent \x2014 and Claude waits for that work to finish and wake it. A restart ends that work with its Claude: Agentmaster's own restart (an update, a crash), Restart session, a deactivated tab entered again. The resumed Claude then only notes \x201C" L"Background shell command didn't finish before the previous session ended\x201D and waits for you, often for hours.\n\nWith this on, when Claude Code reports such stopped work that the session's LAST turn started, and the resumed Claude goes on with nothing by itself, Agentmaster sends it \x201CResume\x201D through its bundled agentmaster-link mod (shown as a prompt from that plugin, not as yours), with what stopped \x2014 each command, its description and its output file \x2014 handed to the model as a system-reminder you do not see. Claude then checks what got done, starts again what it still waits on, and carries on.\n\nNever for a fork (its source still runs the work), never for work older than the last turn (a server started turns ago), never after you interrupted that turn, and never when you answered a restart \x201CRestart interrupted\x201D (\x201CRestart uninterrupted\x201D lets it wake). Needs the agentmaster-link mod (Claude Code 2.1.322+, bundled mods on). Logged as [bg-wake] in hooks.log. Off: such a session waits for your next message, as before.");
        panel.Children().Append(_setWakeStoppedBackgroundWork);
        // SESSIONS.md §9.6 / SIDE_PANEL.md §2h: the AI search's PARK delay — how long its idle claude.exe lives after the
        // last use, on both surfaces (the Sessions page's AI toggle and the side panel's). One number: a park ends only the
        // process, so the trade-off is memory (~400 MB of commit while it lives) against the model's full context (a
        // parked conversation continues from a digest). Read by the next park armed; a park already armed keeps its time.
        panel.Children().Append(SettingsSeparator(L"AI SEARCH"));
        _setSessionsAiPark = TextBox{};
        _setSessionsAiPark.Header(winrt::box_value(L"Keep the AI search's process after its last use (minutes)"));
        _setSessionsAiPark.PlaceholderText(L"120 (1\x2013" L"1440)");
        AgentSetTip(_setSessionsAiPark, L"The AI search (the Sessions page's AI toggle and the side panel's) runs one hidden claude.exe of about 400 MB. It starts when you use the search and ends this many minutes after its last use: after a request ends, or when no Sessions page shows the search any more. A follow-up within this time keeps the model's full context; after it, the next request starts a new process that continues from a digest of the conversation. Blank resets to 120 (2 hours); the range is 1\x2013" L"1440 (a day). Applies to the next time the process is left idle.");
        panel.Children().Append(_setSessionsAiPark);
        // SESSIONS_DB.md: the session database. Off by default: nothing changes until the user picks Shadow (it
        // runs beside today's search and logs where the two differ) or On (the Sessions page and the AI search
        // read it). Save applies the mode and the interval at once (the refresh tick starts or stops); the threads
        // and the memory limit apply when the service next starts (it exits 10 minutes after its last client).
        panel.Children().Append(SettingsSeparator(L"SESSION DATABASE (preview)"));
        _setSessionDbMode = ComboBox{};
        _setSessionDbMode.Header(winrt::box_value(L"Session database"));
        _setSessionDbMode.Items().Append(winrt::box_value(L"Off")); // 0 == SessionDbMode::Off
        _setSessionDbMode.Items().Append(winrt::box_value(L"Shadow (run beside today's search, log differences)")); // 1 == Shadow
        _setSessionDbMode.Items().Append(winrt::box_value(L"On")); // 2 == On
        AgentSetTip(_setSessionDbMode, L"A database of every Claude Code session on this computer (every line kept, a full-text index), served by a small background process per profile. Off: nothing runs. Shadow: it is built and kept current, and the Sessions page searches it BESIDE today's search and logs where the two differ ([sessdb-diff] in hooks.log) \x2014 nothing on screen changes. On: the Sessions page searches it, and the AI search gets its tools (from the next start of Agentmaster). The first build reads every transcript once (minutes, in the background, at low priority).");
        panel.Children().Append(_setSessionDbMode);
        _setSessionDbRefresh = TextBox{};
        _setSessionDbRefresh.Header(winrt::box_value(L"Refresh every (seconds)"));
        _setSessionDbRefresh.PlaceholderText(L"5 (1\x2013" L"60)");
        AgentSetTip(_setSessionDbRefresh, L"How often the sessions that changed are written into the database. Agentmaster counts the changes it already watches for; a tick with nothing changed costs nothing. Blank resets to 5; the range is 1\x2013" L"60.");
        panel.Children().Append(_setSessionDbRefresh);
        _setSessionDbThreads = TextBox{};
        _setSessionDbThreads.Header(winrt::box_value(L"Database threads"));
        _setSessionDbThreads.PlaceholderText(L"4 (1\x2013" L"16)");
        AgentSetTip(_setSessionDbThreads, L"How many threads the database may use for one query or for the first build. Applies when the database process next starts. Blank resets to 4.");
        panel.Children().Append(_setSessionDbThreads);
        _setSessionDbMemory = TextBox{};
        _setSessionDbMemory.Header(winrt::box_value(L"Database memory limit (MB)"));
        _setSessionDbMemory.PlaceholderText(L"1024 (256\x2013" L"16384)");
        AgentSetTip(_setSessionDbMemory, L"The most memory the database process may use (DuckDB's memory_limit); above it, large work spills to disk. Applies when the database process next starts. Blank resets to 1024.");
        panel.Children().Append(_setSessionDbMemory);
        _setSessionDbStatus = Text(L"", 11, false, 0.7);
        _setSessionDbStatus.TextWrapping(TextWrapping::Wrap);
        panel.Children().Append(_setSessionDbStatus);
        // ENV_VARS.md: the two-tab "Environment variables" area (Global / Per-directory) replaces the old
        // single ;-delimited box. Built in its own method to keep this builder readable + the diff local.
        _BuildEnvVarsArea(panel);
        // PRESETS (HARNESSES.md §8.1): its own tab, built here so it sits beside the Sessions code it extends.
        _BuildPresetsArea(presetsPanel);

        // === MESSAGING tab (MESSAGING.md — the fleet in Telegram) ===
        // The bot runs inside this process (D1). Everything here is a plain setting except the TOKEN, which goes to
        // Windows Credential Manager on Save (MessagingService::StoreToken) and is never written to settings.json;
        // the box shows a masked "stored" placeholder and stays empty, so a Save with nothing typed keeps the token.
        panel = messagingPanel;
        panel.Children().Append(SettingsSeparator(L"TELEGRAM BOT", true)); // leading section
        _setMsgEnabled = ToggleSwitch{};
        _setMsgEnabled.Header(winrt::box_value(L"Run the Telegram bot"));
        AgentSetTip(_setMsgEnabled, L"One Telegram topic per Claude Code tab of every window whose session is not Idle, each showing the session as it happens (the prompts, one work-log message per turn, the final reply with sound). A message typed in a topic is queued as the session's next prompt \x2014 never typed into a running turn. The pinned \x201C\U0001F50E Search\x201D topic finds old sessions and brings them back into tabs. Needs the token and your user id below; the bot is offline while Agentmaster is closed (Telegram keeps your messages 24 h). Default off.");
        panel.Children().Append(_setMsgEnabled);
        {
            auto steps = Text(L"Setup: @BotFather \x2192 /newbot (or an existing bot of yours) \x2192 copy its token here. Then the BotFather MINI APP (search botfather, tap Open \x2014 the classic /mybots chat menu has no such setting) \x2192 My bots \x2192 the bot \x2192 Bot Settings \x2192 Threads Settings \x2192 Threaded Mode \x2192 Turn on (topics). Your numeric user id: message @userinfobot. Save, then open the bot in Telegram and send /start.", 11, false, 0.75);
            steps.TextWrapping(TextWrapping::Wrap);
            panel.Children().Append(steps);
        }
        _setMsgToken = PasswordBox{};
        _setMsgToken.Header(winrt::box_value(L"Bot token (from @BotFather)"));
        AgentSetTip(_setMsgToken, L"Stored in Windows Credential Manager on Save, under a name that includes this profile's folder (two Agentmaster installs must never poll one bot: Telegram allows one reader per token). Never written to settings.json, the logs, or a commit. Leave it empty to keep the stored token; \x201C" L"Forget token\x201D removes it.");
        panel.Children().Append(_setMsgToken);
        _setMsgOwner = TextBox{};
        _setMsgOwner.Header(winrt::box_value(L"Your Telegram user id (numeric)"));
        _setMsgOwner.PlaceholderText(L"e.g. 123456789 \x2014 ask @userinfobot");
        AgentSetTip(_setMsgOwner, L"The ONE Telegram account the bot acts for. Every message from anyone else is dropped after reading only the sender (the bot answers \x201Cthis bot is private\x201D). Digits only.");
        panel.Children().Append(_setMsgOwner);
        {
            auto row = StackPanel{};
            row.Orientation(Orientation::Horizontal);
            row.Spacing(8);
            _setMsgCheck = Button{};
            _setMsgCheck.Content(winrt::box_value(L"Check bot"));
            AgentSetTip(_setMsgCheck, L"Ask Telegram (getMe) about the typed token, or the stored one when the box is empty: the bot's name, and whether Threaded Mode (topics) is on.");
            _setMsgCheck.Click([this](const IInspectable&, const RoutedEventArgs&) { _CheckTelegramBot(); });
            row.Children().Append(_setMsgCheck);
            _setMsgForget = Button{};
            _setMsgForget.Content(winrt::box_value(L"Forget token"));
            AgentSetTip(_setMsgForget, L"Remove the stored token from Credential Manager on Save (the bot stops). Type a new token to replace it instead.");
            _setMsgForget.Click([this](const IInspectable&, const RoutedEventArgs&) {
                _msgForgetToken = true;
                if (_setMsgToken)
                {
                    _setMsgToken.Password(L"");
                    _setMsgToken.PlaceholderText(L"the stored token is removed on Save");
                }
            });
            row.Children().Append(_setMsgForget);
            panel.Children().Append(row);
        }
        _setMsgStatus = Text(L"", 11, false, 0.75);
        _setMsgStatus.TextWrapping(TextWrapping::Wrap);
        panel.Children().Append(_setMsgStatus);
        panel.Children().Append(SettingsSeparator(L"TOPICS"));
        _setMsgGrace = TextBox{};
        _setMsgGrace.Header(winrt::box_value(L"Idle grace (minutes) before a topic is deleted"));
        _setMsgGrace.PlaceholderText(L"10 (0\x2013" L"1440)");
        AgentSetTip(_setMsgGrace, L"When a session goes Idle its topic shows an Idle card with Pin and Wake for this long, then the topic is DELETED with its messages (Telegram cannot hide or close a private-chat topic; a woken session gets a new topic). A pinned session never goes idle. 0 deletes at once; blank resets to 10.");
        panel.Children().Append(_setMsgGrace);
        _setMsgThinking = ComboBox{};
        _setMsgThinking.Header(winrt::box_value(L"Search topic thinking level"));
        // No "off": every request at off fails on Claude Code 2.1.310 (AgentHarnessCore.h, the thinking policy). The items'
        // order is the one the load and the save below index by.
        for (const auto* w : { L"low", L"medium", L"high", L"xhigh", L"max" })
        {
            _setMsgThinking.Items().Append(winrt::box_value(w));
        }
        AgentSetTip(_setMsgThinking, L"How much the Search topic's agent (the Sessions page's search agent, Sonnet 5.5, in a conversation of its own) thinks before it answers. High by default; low is the fastest. There is no off: with thinking off, every request fails. Applies to the next Search process.");
        panel.Children().Append(_setMsgThinking);
        // §21.11: what a topic shows by default (/verbose in a topic sets its own), and how Claude's Markdown goes.
        _setMsgVerbose = ToggleSwitch{};
        _setMsgVerbose.Header(winrt::box_value(L"Topics show the work (verbose)"));
        AgentSetTip(_setMsgVerbose, L"On: a topic shows the whole session as it runs \x2014 what Claude says before each tool, a work log of the tool calls (Bash commands and more), compactions. Off (the default): your messages and each turn's last answer only \x2014 you, Claude, you, Claude \x2014 plus questions, plans, interrupts and API errors. The default for every topic; /verbose in a topic sets that topic's own. It applies to the next message; /recreate redoes the history in a mode.");
        panel.Children().Append(_setMsgVerbose);
        _setMsgRich = ToggleSwitch{};
        _setMsgRich.Header(winrt::box_value(L"Send Claude's Markdown as rich messages (tables, headings)"));
        AgentSetTip(_setMsgRich, L"On (the default): Claude's replies, remarks and plans go as Telegram rich messages, which show its tables, headings, lists and code blocks as Claude wrote them. Off: the older HTML conversion, which shows a table as plain text \x2014 for a Telegram app too old to show rich messages. A rich message Telegram refuses goes as HTML anyway.");
        panel.Children().Append(_setMsgRich);
        // §21.42: the card's screenshot. Under the rich switch because it needs it: the picture is a block of the rich card. §21.55:
        // the same switch covers the pictures a card takes by itself after a turn's end, an error or an approval request.
        _setMsgCardScreens = ToggleSwitch{};
        _setMsgCardScreens.Header(winrt::box_value(L"Show the screen in each session's card"));
        AgentSetTip(_setMsgCardScreens, L"On (the default): every session's status card in Telegram shows a picture of its terminal. The card takes one by itself a few seconds after a turn ends, an error stops it or it asks for approval (a card that rings for an approval or an error waits for its picture, so the notification opens on that screen), and a tap on its \U0001F5BC\xFE0F button beside \x2699\xFE0F Session takes one at any moment. A screen that changed is uploaded with the card's next edit or re-post (no extra message), an unchanged one reuses the picture Telegram already has; the picture stays until the next one. About half a megabyte per new picture. Needs rich messages (above). Off: text-only cards, no \U0001F5BC\xFE0F. Applies at once.");
        panel.Children().Append(_setMsgCardScreens);
        // §21.39: 📜 All Screen's default level. One item per Msg::kAllScreenLevels entry, in its order, so an item's index is the
        // table's row on load and on Save; the built-in default (Full) says so, as the other boxes' placeholders do.
        _setMsgAllScreenLevel = ComboBox{};
        _setMsgAllScreenLevel.Header(winrt::box_value(L"All Screen's default transcript level"));
        for (const auto& choice : ::Agentmaster::Msg::kAllScreenLevels)
        {
            std::wstring item{ choice.label };
            item += L" \x2014 ";
            item += choice.hint;
            if (choice.level == ::Agentmaster::Msg::kAllScreenDefaultLevel)
            {
                item += L" (the default)";
            }
            _setMsgAllScreenLevel.Items().Append(winrt::box_value(winrt::hstring{ item }));
        }
        AgentSetTip(_setMsgAllScreenLevel, L"The level \U0001F4DC All Screen draws when none is picked \x2014 a bare /allscreen in a topic \x2014 and the one the card's level picker (\x2699 Session \x2192 \U0001F4DC All Screen \x25B8) marks with \x2B50. Minimal: your messages and each turn's final reply. Compact: + compactions, your answers, the slash commands you ran, each agent's brief and report. Default: + every tool call on one line, and Claude's remarks between calls. Full (the default): + each Bash call's exact command, the first line each call returned, how long each took. Max: + every written file's content and a stats line per turn. More detail draws taller pictures: a conversation longer than 10 pictures keeps its latest part. Applies at once.");
        panel.Children().Append(_setMsgAllScreenLevel);
        // §21.32.4: FILE LINKS — Claude's links to files on this PC made openable from the phone. Every box is a plain setting
        // (nothing secret: the session keys' secret lives in Credential Manager and is made by the service on first use).
        panel.Children().Append(SettingsSeparator(L"FILE LINKS"));
        {
            auto intro = Text(L"Claude links files as file:///K:/\x2026, which a phone cannot open. With file links on, each such link to a file that exists (and does not look like a key or a credentials file) becomes a download link, and /download <path> in a topic links any file of the session, with a \U0001F4E4 Send as file button. On the home network: the links point at this PC. Through your hosted address: the links work anywhere \x2014 a public HTTPS address of yours (a tunnel or a reverse proxy) forwards only links of this exact shape, each with a session's key, to this install's server. Copy AI Impl Instructions (below) copies a brief an AI agent on this PC follows to set that address up.", 11, false, 0.75);
            intro.TextWrapping(TextWrapping::Wrap);
            panel.Children().Append(intro);
        }
        _setMsgFilesMode = ComboBox{};
        _setMsgFilesMode.Header(winrt::box_value(L"File links"));
        _setMsgFilesMode.Items().Append(winrt::box_value(L"Off"));
        _setMsgFilesMode.Items().Append(winrt::box_value(L"On the home network (a LAN address of this PC)"));
        _setMsgFilesMode.Items().Append(winrt::box_value(L"Through your hosted address (anywhere)"));
        AgentSetTip(_setMsgFilesMode, L"Off (the default): links stay as Claude wrote them. On the home network: a small server of this install answers on the port below, and the links point at the address you pick \x2014 they open on the home Wi-Fi (or a VPN into it). Through your hosted address: the same server, reached from anywhere through a public address of yours that forwards only /station-<station>/<a session's 64-character key>/<path> (Copy AI Impl Instructions below sets one up). Either way a link opens only a file Claude linked in that session's messages (or /download linked), for 30 days after its last mention.");
        _setMsgFilesMode.SelectionChanged([this](const IInspectable&, const SelectionChangedEventArgs&) { _RefreshFileLinksPreview(); });
        panel.Children().Append(_setMsgFilesMode);
        _setMsgFilesStation = TextBox{};
        _setMsgFilesStation.Header(winrt::box_value(L"Station (this install's name in the links)"));
        AgentSetTip(_setMsgFilesStation, L"The name the links carry for this install: 1\x2013" L"32 of a\x2013z, 0\x2013" L"9 and \x2018-\x2019. The release install is homepc and the dev install homepc-dev by default. A public route forwards one station's links, so it must name this one (with several installs, one route rule per station). A new station voids every link posted before.");
        _setMsgFilesStation.TextChanged([this](const IInspectable&, const TextChangedEventArgs&) { _RefreshFileLinksPreview(); });
        panel.Children().Append(_setMsgFilesStation);
        _setMsgFilesPort = TextBox{};
        _setMsgFilesPort.Header(winrt::box_value(L"Port of this install's file server"));
        AgentSetTip(_setMsgFilesPort, L"The TCP port the server listens on, for the home network and for a public route's forwarder: 32594 for the release install and 32595 for the dev install by default. It answers only loopback and private addresses (this PC, the home network, a tunnel or a proxy on it); a forwarder on another machine needs a firewall rule for this port.");
        _setMsgFilesPort.TextChanged([this](const IInspectable&, const TextChangedEventArgs&) {
            // The dropdown's URLs carry the port: refill it, keeping the picked address.
            const int32_t sel = _setMsgFilesLanBase ? _setMsgFilesLanBase.SelectedIndex() : -1;
            _RebuildFileLinkLanChoices(sel >= 0 && static_cast<size_t>(sel) < _msgFilesLanUrls.size() ? _msgFilesLanUrls[static_cast<size_t>(sel)] : std::wstring{});
            _RefreshFileLinksPreview();
        });
        panel.Children().Append(_setMsgFilesPort);
        _setMsgFilesLanBase = ComboBox{};
        _setMsgFilesLanBase.Header(winrt::box_value(L"Links point to (home network)"));
        AgentSetTip(_setMsgFilesLanBase, L"The address of this PC the home-network links use: one of its private IPv4 addresses (physical adapters first), or its name (which the home network's DNS must know). Automatic takes the first address. Used in the home-network mode only.");
        _setMsgFilesLanBase.SelectionChanged([this](const IInspectable&, const SelectionChangedEventArgs&) { _RefreshFileLinksPreview(); });
        panel.Children().Append(_setMsgFilesLanBase);
        _setMsgFilesHostedBase = TextBox{};
        _setMsgFilesHostedBase.Header(winrt::box_value(L"Hosted address"));
        _setMsgFilesHostedBase.PlaceholderText(L"https://files.example.com \x2014 your public address");
        AgentSetTip(_setMsgFilesHostedBase, L"The public address the hosted links start with, scheme and host (https://files.example.com): it must forward /station-<station>/\x2026 to this install's server \x2014 Copy AI Impl Instructions below has an AI agent set one up. Empty = https://example.com, a placeholder that reaches nothing. Used in the hosted mode only.");
        _setMsgFilesHostedBase.TextChanged([this](const IInspectable&, const TextChangedEventArgs&) { _RefreshFileLinksPreview(); });
        panel.Children().Append(_setMsgFilesHostedBase);
        {
            // §21.32.5: one click copies the Markdown brief an AI agent on this PC follows to give these links a public HTTPS
            // address (MessagingFileLinksGuide.h), this install's facts written in from the boxes as they are now (saved or
            // not). The button reaches itself through the sender, never a capture (a handler that captures its own element is
            // never freed: Gotcha "A handler that captures its own element").
            auto copyGuide = Button{};
            copyGuide.Content(winrt::box_value(L"Copy AI Impl Instructions"));
            AgentSetTip(copyGuide, L"Copies a Markdown brief for an AI agent with a shell on this PC (Claude Code, Codex, \x2026): how to give these links a public HTTPS address of yours \x2014 a Cloudflare Tunnel on your domain (how Agentmaster's author runs it), Tailscale Funnel or a reverse proxy you run \x2014 that forwards only the download links to this install's server, and the checks that prove it works. This install's station, port, addresses and paths are written in. Paste it into a session on this PC: the agent shows its plan and asks before it changes anything.");
            copyGuide.Click([this](const IInspectable& sender, const RoutedEventArgs&) { _CopyFileLinksAiGuide(sender.try_as<Button>()); });
            panel.Children().Append(copyGuide);
        }
        _setMsgFilesExclude = TextBox{};
        _setMsgFilesExclude.Header(winrt::box_value(L"Never link files under these folders (one per line)"));
        _setMsgFilesExclude.PlaceholderText(L"K:\\private\n# a line starting with # is a note");
        _setMsgFilesExclude.AcceptsReturn(true);
        _setMsgFilesExclude.TextWrapping(TextWrapping::Wrap);
        _setMsgFilesExclude.MinHeight(64);
        AgentSetTip(_setMsgFilesExclude, L"Folders whose files must never leave this PC although their names look harmless (a repository whose notes hold passwords). Their links stay as Claude wrote them, /download refuses them, and the server refuses them \x2014 also through a link that resolves into one. Keys, tokens, .env files and the like are never linked anyway.");
        panel.Children().Append(_setMsgFilesExclude);
        _setMsgFilesPreview = Text(L"", 11, false, 0.75);
        _setMsgFilesPreview.TextWrapping(TextWrapping::Wrap);
        panel.Children().Append(_setMsgFilesPreview);
        _setMsgFilesStatus = Text(L"", 11, false, 0.75);
        _setMsgFilesStatus.TextWrapping(TextWrapping::Wrap);
        panel.Children().Append(_setMsgFilesStatus);
        // §21.43 (VOICE.md §6): VOICE NOTES — a voice note in a session's topic is transcribed and read like the text it says. Every
        // box is a plain setting except the endpoint's API key, which goes to Credential Manager on Save (Voice::StoreVoiceApiKey).
        panel.Children().Append(SettingsSeparator(L"VOICE NOTES"));
        {
            auto intro = Text(L"Hold the mic in a session's topic and talk: the voice note is transcribed, its technical words corrected by the session's vocabulary \x2014 its folder's name and CLAUDE.md, a developer glossary and your dictionary below (\x201C" L"Con PTY\x201D becomes ConPTY) \x2014 then posted under the note (\U0001F3A4) and queued like a typed message (or taken as the answer to an open question). A message you send right after a note waits behind it, so the order is kept.", 11, false, 0.75);
            intro.TextWrapping(TextWrapping::Wrap);
            panel.Children().Append(intro);
        }
        _setMsgVoiceEnabled = ToggleSwitch{};
        _setMsgVoiceEnabled.Header(winrt::box_value(L"Read voice notes"));
        AgentSetTip(_setMsgVoiceEnabled, L"On (the default): voice notes, audio files and round video notes in a session's topic are transcribed and read. Off: each one is answered \x201Cvoice notes are off\x201D and nothing is queued.");
        panel.Children().Append(_setMsgVoiceEnabled);
        _setMsgVoiceEngine = ComboBox{};
        _setMsgVoiceEngine.Header(winrt::box_value(L"Speech engine"));
        _setMsgVoiceEngine.Items().Append(winrt::box_value(L"A local voice worker (the audio stays on this PC)"));
        _setMsgVoiceEngine.Items().Append(winrt::box_value(L"An OpenAI-compatible endpoint (the audio is sent to it)"));
        _setMsgVoiceEngine.Items().Append(winrt::box_value(L"Off"));
        AgentSetTip(_setMsgVoiceEngine, L"A local voice worker (the default): a program on this PC that speaks Agentmaster's voice protocol (VOICE.md section 6.2) \x2014 the bundled agentmaster-voice.exe when the install carries it, or the command below (the voice POC's Python worker runs Whisper on the GPU or Parakeet on the CPU, and with --fuse both, so the AI correction gets two hearings of each note). It starts with the first note and ends after the idle minutes below. An endpoint: one upload per note to an OpenAI-compatible /v1/audio/transcriptions URL \x2014 OpenAI, Groq, or a speech server of your own; a cloud endpoint receives your voice.");
        panel.Children().Append(_setMsgVoiceEngine);
        _setMsgVoiceCommand = TextBox{};
        _setMsgVoiceCommand.Header(winrt::box_value(L"Voice worker command (local worker)"));
        _setMsgVoiceCommand.PlaceholderText(L"empty = the bundled agentmaster-voice.exe; e.g. \"Q:\\agentmaster-voice\\venv\\Scripts\\python.exe\" \"K:\\source\\Agentmaster\\tools\\voice-poc\\voice_worker.py\" --engine whisper-large-v3-turbo+prompt --fuse parakeet-v2-beam+hotwords");
        AgentSetTip(_setMsgVoiceCommand, L"The whole command line of the voice worker, quoted as you would type it in a console. Agentmaster starts it hidden, in a job that ends with Agentmaster, and talks to it over its standard input and output; its error output goes to voice.log in the profile. A changed command takes effect at the next note.");
        panel.Children().Append(_setMsgVoiceCommand);
        _setMsgVoiceEndpoint = TextBox{};
        _setMsgVoiceEndpoint.Header(winrt::box_value(L"Endpoint URL (endpoint engine)"));
        _setMsgVoiceEndpoint.PlaceholderText(L"https://api.openai.com/v1/audio/transcriptions");
        AgentSetTip(_setMsgVoiceEndpoint, L"The transcription URL. Empty = OpenAI's. Groq: https://api.groq.com/openai/v1/audio/transcriptions. A local server may use http://127.0.0.1:<port>/v1/audio/transcriptions.");
        panel.Children().Append(_setMsgVoiceEndpoint);
        _setMsgVoiceModel = TextBox{};
        _setMsgVoiceModel.Header(winrt::box_value(L"Model (endpoint engine)"));
        _setMsgVoiceModel.PlaceholderText(L"whisper-1");
        AgentSetTip(_setMsgVoiceModel, L"The model field of the request: whisper-1 or gpt-4o-transcribe at OpenAI, whisper-large-v3-turbo at Groq. Empty = whisper-1.");
        panel.Children().Append(_setMsgVoiceModel);
        _setMsgVoiceKey = PasswordBox{};
        _setMsgVoiceKey.Header(winrt::box_value(L"Endpoint API key"));
        AgentSetTip(_setMsgVoiceKey, L"Stored in Windows Credential Manager on Save (per profile), never in settings.json or a log. Leave it empty to keep the stored key; a local server needs none.");
        panel.Children().Append(_setMsgVoiceKey);
        {
            auto forget = Button{};
            forget.Content(winrt::box_value(L"Forget API key"));
            AgentSetTip(forget, L"Remove the stored endpoint API key from Credential Manager on Save.");
            forget.Click([this](const IInspectable&, const RoutedEventArgs&) {
                _msgForgetVoiceKey = true;
                if (_setMsgVoiceKey)
                {
                    _setMsgVoiceKey.Password(L"");
                    _setMsgVoiceKey.PlaceholderText(L"the stored key is removed on Save");
                }
            });
            panel.Children().Append(forget);
        }
        _setMsgVoiceLanguage = TextBox{};
        _setMsgVoiceLanguage.Header(winrt::box_value(L"Spoken language"));
        _setMsgVoiceLanguage.PlaceholderText(L"en (empty = the engine detects it)");
        AgentSetTip(_setMsgVoiceLanguage, L"A language code (en, he, de, \x2026) the engine is told; empty lets it detect the language per note. Technical English is recognized best with en: detection can mistake a short note's language.");
        panel.Children().Append(_setMsgVoiceLanguage);
        _setMsgVoiceContext = ToggleSwitch{};
        _setMsgVoiceContext.Header(winrt::box_value(L"Use the session's folder as vocabulary"));
        AgentSetTip(_setMsgVoiceContext, L"On (the default): the session's folder name and the hard names of its CLAUDE.md (ConPTY, DuckDB, MSIX \x2014 never everyday words) bias the engine and correct the transcript. Off: the built-in developer glossary and your dictionary only.");
        panel.Children().Append(_setMsgVoiceContext);
        _setMsgVoiceDictionary = TextBox{};
        _setMsgVoiceDictionary.Header(winrt::box_value(L"Your dictionary (one entry per line)"));
        _setMsgVoiceDictionary.PlaceholderText(L"FluidVoice\nfluid voice, fluid boys => FluidVoice\n# a line starting with # is a note");
        _setMsgVoiceDictionary.AcceptsReturn(true);
        _setMsgVoiceDictionary.TextWrapping(TextWrapping::Wrap);
        _setMsgVoiceDictionary.MinHeight(64);
        AgentSetTip(_setMsgVoiceDictionary, L"A line with a word boosts it (the engine leans toward that spelling, and a split or mis-cased form of it is corrected). \x201Cspoken form, other form => Word\x201D also rewrites exactly those forms into the word, everyday words included \x2014 use it for what the engine keeps getting wrong.");
        panel.Children().Append(_setMsgVoiceDictionary);
        _setMsgVoiceCorrection = ComboBox{};
        _setMsgVoiceCorrection.Header(winrt::box_value(L"AI correction"));
        _setMsgVoiceCorrection.Items().Append(winrt::box_value(L"Claude Sonnet 5.5 (the most exact)"));
        _setMsgVoiceCorrection.Items().Append(winrt::box_value(L"Claude Haiku 5.5 (faster, a little less exact)"));
        _setMsgVoiceCorrection.Items().Append(winrt::box_value(L"Off (the engine\x2019s words, after your dictionary)"));
        AgentSetTip(_setMsgVoiceCorrection, L"After the engine, one hidden Claude Code call fixes what it misheard: it gets the transcript, the vocabulary above and, from a worker that runs two engines, the second engine\x2019s hearing, and returns the same words corrected. Sonnet 5.5 (the default) transcribed the test recordings word for word; Haiku 5.5 is faster and a little less exact. Each note is one model call on this PC\x2019s Claude Code login, and its text (never the audio) goes to Anthropic, as the prompt it becomes does anyway. When the call fails (no Claude Code, no answer within 60 s), the engine\x2019s words go on and the posted transcript says why.");
        panel.Children().Append(_setMsgVoiceCorrection);
        _setMsgVoiceEcho = ToggleSwitch{};
        _setMsgVoiceEcho.Header(winrt::box_value(L"Post the transcript under the voice note"));
        AgentSetTip(_setMsgVoiceEcho, L"On (the default): the transcript is posted silently under the note (\U0001F3A4 \x2026) before it is queued, so you see what the session gets. Editing that line changes nothing: send a correction as text.");
        panel.Children().Append(_setMsgVoiceEcho);
        _setMsgVoiceIdle = TextBox{};
        _setMsgVoiceIdle.Header(winrt::box_value(L"End the local worker after (idle minutes)"));
        _setMsgVoiceIdle.PlaceholderText(L"10 (0\x2013" L"1440)");
        AgentSetTip(_setMsgVoiceIdle, L"The worker keeps its model in memory while notes keep coming; after this many minutes without one it ends, and the next note starts it again (paying the model's load: seconds for Parakeet, longer for Whisper on a GPU). 0 ends it after every note; blank resets to 10.");
        panel.Children().Append(_setMsgVoiceIdle);
        _setMsgVoiceStatus = Text(L"", 11, false, 0.75);
        _setMsgVoiceStatus.TextWrapping(TextWrapping::Wrap);
        panel.Children().Append(_setMsgVoiceStatus);
        panel.Children().Append(SettingsSeparator(L"SECRETARY (OPTIONAL)"));
        {
            auto steps = Text(L"Your prompts typed at the PC \x2014 and your turns in a recreated topic's history \x2014 can appear in the topics as YOUR OWN messages, sent on your behalf. Telegram lets a bot connected to your account (Telegram \x2192 Settings \x2192 Chat Automation) send to your chats with OTHER bots, so this takes a SECOND bot: @BotFather \x2192 /newbot \x2192 paste its token below; in @BotFather, in that bot's Bot Settings, turn on Secretary Mode and Bot-to-Bot Communication. Save, then in Telegram \x2192 Settings \x2192 Chat Automation add the second bot, let it reply to messages, and let it reach your chat with the topics bot. Agentmaster checks with one message in the \U0001F50E Search topic; the status above says how it went. Without a second bot, connecting the topics bot itself there is tried the same way.", 11, false, 0.75);
            steps.TextWrapping(TextWrapping::Wrap);
            panel.Children().Append(steps);
        }
        _setMsgSecretaryToken = PasswordBox{};
        _setMsgSecretaryToken.Header(winrt::box_value(L"Secretary bot token (a second bot)"));
        AgentSetTip(_setMsgSecretaryToken, L"Stored in Windows Credential Manager on Save, like the topics bot's token; never in settings.json or a log. Leave it empty to keep the stored token. Saving a new one restarts the bot.");
        panel.Children().Append(_setMsgSecretaryToken);
        _setMsgSecretaryForget = Button{};
        _setMsgSecretaryForget.Content(winrt::box_value(L"Forget secretary token"));
        AgentSetTip(_setMsgSecretaryForget, L"Remove the stored secretary bot token on Save: your prompts show as the bot's \x2328 lines again (unless the topics bot itself is connected as your secretary).");
        _setMsgSecretaryForget.Click([this](const IInspectable&, const RoutedEventArgs&) {
            _msgForgetSecretaryToken = true;
            if (_setMsgSecretaryToken)
            {
                _setMsgSecretaryToken.Password(L"");
                _setMsgSecretaryToken.PlaceholderText(L"the stored secretary token is removed on Save");
            }
        });
        panel.Children().Append(_setMsgSecretaryForget);

        // TEAMS_CHANNEL.md §15.3, §15.4, §15.6 (M16) added to this section: the channel list (Find my channels), the owner's
        // word that the channel is theirs alone, the switch for a channel that is not private, how much Teams may do on
        // this PC, and Take over. Eleven settings in all now; the two lists and Take over act at once, the rest on Save.
        // TEAMS_CHANNEL.md §10 (M7): the bot-less Teams connector, in the Messaging tab beside the Telegram bot. Eight plain
        // settings (nothing secret: the app's sign-in is the service's device-code flow, kept in Credential Manager) applied
        // by a Save like the bot's (TerminalPage's settings sink calls TeamsService::Apply); the two sign-in buttons act on the
        // RUNNING service at once.
        panel.Children().Append(SettingsSeparator(L"TEAMS CHANNEL (NO BOT)"));
        {
            auto steps = Text(L"Mirrors the fleet into ONE Teams channel, posted as you through Microsoft Graph: no bot and no administrator. Each session gets a thread whose first post is its card; your replies in a thread are queued prompts; emoji on a card are its buttons (a legend post lists them: pin it); a NEW post opens a session; the \U0001F50E Search thread finds old ones. Use a private channel whose only member is you: every post reads as your own words. Setup: in Teams, the channel's \x22\x2026\x22 \x2192 Get link to channel: groupId= is the team id, the 19:\x2026@thread.tacv2 part is the channel id \x2014 or press Find my channels and pick it. Tick the box that says you are the channel's only member: the connector does not start without it. Sign in to the Azure CLI (az login) for the edits; to read your replies, give the app id of an app your tenant already allows. Save, then Sign in and enter the code the line below shows at the page it names.", 11, false, 0.75);
            steps.TextWrapping(TextWrapping::Wrap);
            panel.Children().Append(steps);
        }
        _setTeamsEnabled = ToggleSwitch{};
        _setTeamsEnabled.Header(winrt::box_value(L"Mirror the fleet into a Teams channel"));
        AgentSetTip(_setTeamsEnabled, L"The master switch (default off): nothing connects, posts or reads while it is off. It runs beside the Telegram bot, each with its own state; Telegram's idle grace (above) decides which sessions get a thread in both.");
        panel.Children().Append(_setTeamsEnabled);
        _setTeamsTeamId = TextBox{};
        _setTeamsTeamId.Header(winrt::box_value(L"Team id"));
        _setTeamsTeamId.PlaceholderText(L"the groupId= of the channel's link (a GUID)");
        AgentSetTip(_setTeamsTeamId, L"The team that holds the channel. Spaces and line breaks around it are dropped. With the team or the channel empty, the connector does not start. Another team or channel starts it again with that channel's own state.");
        panel.Children().Append(_setTeamsTeamId);
        _setTeamsChannelId = TextBox{};
        _setTeamsChannelId.Header(winrt::box_value(L"Channel id"));
        _setTeamsChannelId.PlaceholderText(L"19:\x2026@thread.tacv2");
        AgentSetTip(_setTeamsChannelId, L"The channel Agentmaster writes into: a PRIVATE channel whose only member is you, since every post reads as yours. Copy it from the channel's link (Get link to channel), decoded or not.");
        panel.Children().Append(_setTeamsChannelId);
        // TEAMS_CHANNEL.md §15.4 (M16): the channel list — the owner's teams and channels with their kinds, so the two ids
        // above need no typing. The read is the service's (TeamsService::ListChannels: one request per team, and a wait
        // for the Azure CLI's token), so it runs on a worker thread and comes back through the dispatcher.
        {
            auto row = StackPanel{};
            row.Orientation(Orientation::Horizontal);
            row.Spacing(8);
            _setTeamsFindChannels = Button{};
            _setTeamsFindChannels.Content(winrt::box_value(L"Find my channels"));
            AgentSetTip(_setTeamsFindChannels, L"Lists your teams and their channels with each channel's kind, read with the sign-ins the SAVED settings name (the Azure CLI's does it: az login). It only reads the lists: nothing is posted, and no message is read. The first answer can take half a minute while the Azure CLI gives its token. Pick a channel from the list beside it and its two ids go into the boxes above.");
            _setTeamsFindChannels.Click([this](const IInspectable&, const RoutedEventArgs&) { _FindTeamsChannels(); });
            row.Children().Append(_setTeamsFindChannels);
            _setTeamsChannelPick = ComboBox{};
            _teamsChannelIds.clear(); // a new picker has no items: no ids of a list an earlier picker showed
            _setTeamsChannelPick.PlaceholderText(L"Pick a channel from the list");
            _setTeamsChannelPick.MinWidth(280);
            _setTeamsChannelPick.IsEnabled(false); // nothing to pick until a list was read
            AgentSetTip(_setTeamsChannelPick, L"The channels Find my channels read: the private ones first. A pick writes the team id and the channel id into the boxes above; Save applies them. Only a private channel whose only member is you fits: every post there reads as your own words.");
            _setTeamsChannelPick.SelectionChanged([this](const IInspectable&, const SelectionChangedEventArgs&) {
                // A refill clears the list first, which raises this with no selection: only a real pick writes the boxes.
                const int32_t sel = _setTeamsChannelPick ? _setTeamsChannelPick.SelectedIndex() : -1;
                if (sel < 0 || static_cast<size_t>(sel) >= _teamsChannelIds.size())
                {
                    return;
                }
                const auto& picked = _teamsChannelIds[static_cast<size_t>(sel)];
                if (_setTeamsTeamId)
                {
                    _setTeamsTeamId.Text(winrt::hstring{ picked.first });
                }
                if (_setTeamsChannelId)
                {
                    _setTeamsChannelId.Text(winrt::hstring{ picked.second });
                }
            });
            row.Children().Append(_setTeamsChannelPick);
            panel.Children().Append(row);
        }
        _setTeamsChannelNote = Text(L"", 11, false, 0.75);
        _setTeamsChannelNote.TextWrapping(TextWrapping::Wrap);
        panel.Children().Append(_setTeamsChannelNote);
        // §15.4: the owner's word that the channel is theirs alone. The connector does not start without it: every post
        // reads as the owner's own words, and Graph does not let these sign-ins read the member list, so nobody else can know.
        _setTeamsSoleMember = CheckBox{};
        _setTeamsSoleMember.Content(winrt::box_value(L"I am the only member of this channel"));
        _setTeamsSoleMember.MinWidth(0);
        AgentSetTip(_setTeamsSoleMember, L"Your word that nobody else is a member of the channel. The connector does not start without it: everything Agentmaster posts there \x2014 your prompts, Claude's replies, the terminal's screen \x2014 reads as written by you, and whoever is a member reads it. Agentmaster cannot check it for you (the sign-ins it uses may not read the member list).");
        panel.Children().Append(_setTeamsSoleMember);
        _setTeamsAllowShared = ToggleSwitch{};
        _setTeamsAllowShared.Header(winrt::box_value(L"Allow a channel that is not private"));
        AgentSetTip(_setTeamsAllowShared, L"Off (the default): the connector reads the channel's kind at its start and refuses a standard channel (its whole team reads it) and a shared one (people of other teams read it). On: it runs there too, and the status line says which kind the channel is. A kind that no sign-in could read is never refused; the status line then says that it is not known.");
        panel.Children().Append(_setTeamsAllowShared);
        _setTeamsClientId = TextBox{};
        _setTeamsClientId.Header(winrt::box_value(L"App id for reading (optional)"));
        _setTeamsClientId.PlaceholderText(L"the application (client) id of an app your tenant already allows");
        AgentSetTip(_setTeamsClientId, L"An app your tenant ALREADY allows, signed in with a device code (Sign in, below): its token reads the channel (your replies, your emoji), reacts and posts. Empty: the Azure CLI alone posts and edits, and nothing is read back. Its refresh token is kept in Windows Credential Manager, never in a file.");
        panel.Children().Append(_setTeamsClientId);
        _setTeamsTenantId = TextBox{};
        _setTeamsTenantId.Header(winrt::box_value(L"Tenant (optional)"));
        _setTeamsTenantId.PlaceholderText(L"organizations (the default)");
        AgentSetTip(_setTeamsTenantId, L"The app's tenant: its id or domain. Empty: organizations, which finds your tenant from your sign-in.");
        panel.Children().Append(_setTeamsTenantId);
        _setTeamsUseAzureCli = ToggleSwitch{};
        _setTeamsUseAzureCli.Header(winrt::box_value(L"Use the Azure CLI's sign-in too (az login)"));
        AgentSetTip(_setTeamsUseAzureCli, L"On (the default): the Azure CLI's token is used as well \x2014 the only one of the two that can EDIT a post, so the cards and the legend follow the sessions. Off: no edit; a card's change is told as a short reply. A CLI signed in to another account than the app's is never used.");
        panel.Children().Append(_setTeamsUseAzureCli);
        _setTeamsVerbose = ToggleSwitch{};
        _setTeamsVerbose.Header(winrt::box_value(L"Threads show the work (verbose)"));
        AgentSetTip(_setTeamsVerbose, L"On: Claude's remarks and its tool lines are mirrored too, in one narrative post per stop. Off (the default): your prompts, the final replies, questions, plans and errors. Applies at once.");
        panel.Children().Append(_setTeamsVerbose);
        _setTeamsMarkers = TextBox{};
        _setTeamsMarkers.Header(winrt::box_value(L"Other tools' markers"));
        _setTeamsMarkers.PlaceholderText(L"\U0001F916 (space-separated)");
        AgentSetTip(_setTeamsMarkers, L"Space-separated prefixes of OTHER tools' posts in the same channel: a new post that starts with one never opens a session. Applies at once.");
        panel.Children().Append(_setTeamsMarkers);
        // TEAMS_CHANNEL.md §15.6 (M16): how much the owner's Teams account may do on this PC. The items' order is the
        // setting's three words (all, actions, none): an item's index is read back on Save.
        _setTeamsInbound = ComboBox{};
        _setTeamsInbound.Header(winrt::box_value(L"What Teams may do on this PC"));
        _setTeamsInbound.Items().Append(winrt::box_value(L"Prompts, commands and emoji (the default)")); // index 0 == "all"
        _setTeamsInbound.Items().Append(winrt::box_value(L"Emoji only: no words from Teams reach Claude")); // index 1 == "actions"
        _setTeamsInbound.Items().Append(winrt::box_value(L"Nothing: a mirror with alerts")); // index 2 == "none"
        AgentSetTip(_setTeamsInbound, L"Whoever holds your Teams sign-in can write a reply, and a reply runs on this PC. Prompts, commands and emoji: everything works. Emoji only: the emoji on a card still act (the screen, the status, Esc, Enter, park, wake, a fork), and nothing you WRITE in Teams is sent \x2014 a reply is answered with one line that says so, and a new post opens no session. Nothing: the channel is not read at all; Agentmaster only posts and alerts. Applies at Save (a change to or from Nothing restarts the connector).");
        panel.Children().Append(_setTeamsInbound);
        {
            auto row = StackPanel{};
            row.Orientation(Orientation::Horizontal);
            row.Spacing(8);
            _setTeamsSignIn = Button{};
            _setTeamsSignIn.Content(winrt::box_value(L"Sign in"));
            AgentSetTip(_setTeamsSignIn, L"Starts the app's device-code sign-in on the RUNNING connector (Save first): the line below shows the code and the page to enter it at, within a few seconds. Needs the app id above.");
            _setTeamsSignIn.Click([this](const IInspectable&, const RoutedEventArgs&) {
                if (const auto& svc = ::Agentmaster::SharedEngine().teams)
                {
                    svc->RequestSignIn();
                }
                ::Agentmaster::LogNav(L"teams-sign-in (cog)");
                _RefreshTeamsStatus();
                // The code comes from the token endpoint on the service's own thread a moment later: the line is read again
                // twice (2.5 s, then 8 s) on this window's dispatcher, through a weak reference (the cog may close first).
                auto weak = get_weak();
                auto disp = _dispatcher;
                if (!disp)
                {
                    return;
                }
                try
                {
                    std::thread([weak, disp]() noexcept {
                        try
                        {
                            for (const int waitMs : { 2500, 5500 })
                            {
                                std::this_thread::sleep_for(std::chrono::milliseconds(waitMs));
                                disp.TryEnqueue([weak]() {
                                    if (auto self = weak.get())
                                    {
                                        self->_RefreshTeamsStatus();
                                    }
                                });
                            }
                        }
                        catch (...)
                        {
                            // Rule #18: an exception escaping a std::thread would end the process. Recovery: no later refresh.
                            ::Agentmaster::AgentLogCaughtException(L"teams sign-in (refresh)");
                        }
                    }).detach();
                }
                catch (...)
                {
                    // Rule #18: no later refresh (the thread did not start); the line shows the code when the cog opens again.
                    ::Agentmaster::AgentLogCaughtException(L"teams sign-in (refresh thread)");
                }
            });
            row.Children().Append(_setTeamsSignIn);
            _setTeamsSignOut = Button{};
            _setTeamsSignOut.Content(winrt::box_value(L"Sign out"));
            AgentSetTip(_setTeamsSignOut, L"Forgets the app's sign-in at once: its refresh token leaves Credential Manager, and the connector reads nothing until you sign in again. The Azure CLI's own sign-in is not touched (az logout).");
            _setTeamsSignOut.Click([this](const IInspectable&, const RoutedEventArgs&) {
                if (const auto& svc = ::Agentmaster::SharedEngine().teams)
                {
                    svc->SignOut();
                }
                ::Agentmaster::LogNav(L"teams-sign-out (cog)");
                _RefreshTeamsStatus();
            });
            row.Children().Append(_setTeamsSignOut);
            // TEAMS_CHANNEL.md §15.3 (M16): Take over — the owner's click moves the channel to this install when another
            // one holds it. Enabled only while the service offers it (_RefreshTeamsStatus): in every other state there is
            // nothing to take. The lease is posted by the service's own threads, so the line is read again a moment later.
            _setTeamsTakeOver = Button{};
            _setTeamsTakeOver.Content(winrt::box_value(L"Take over"));
            _setTeamsTakeOver.IsEnabled(false);
            AgentSetTip(_setTeamsTakeOver, L"One install works in a channel at a time. When the line below says that another install holds this channel, Take over posts this install's lease under the legend: this install then works here, and the other one reads the newer lease at its next poll (a minute at most) and goes silent. Greyed while there is nothing to take.");
            _setTeamsTakeOver.Click([this](const IInspectable&, const RoutedEventArgs&) {
                if (const auto& svc = ::Agentmaster::SharedEngine().teams)
                {
                    svc->RequestTakeOver();
                }
                ::Agentmaster::LogNav(L"teams-take-over (cog)");
                _RefreshTeamsStatus();
                _RefreshTeamsStatusLater();
            });
            row.Children().Append(_setTeamsTakeOver);
            panel.Children().Append(row);
        }
        _setTeamsStatus = Text(L"", 11, false, 0.75);
        _setTeamsStatus.TextWrapping(TextWrapping::Wrap);
        panel.Children().Append(_setTeamsStatus);

        // === CLAUDE tab ===
        panel = claudePanel;
        // CLAUDE HISTORY (ENV_VARS.md §8): cleanupPeriodDays lives in the user's GLOBAL ~/.claude/settings.json
        // (NOT an Agentmaster setting, NOT an env var). Read on open / written on save through the
        // ClaudeUserSettings repository (a managed layer that preserves every other key in that file). 36500
        // (~100y) ships by default so Claude never purges global history; blank removes our key (Claude's
        // 30-day default). A separate field from the env area on purpose — it's a Claude settings key, not env.
        panel.Children().Append(SettingsSeparator(L"CLAUDE HISTORY", true)); // leading section
        _setCleanupDays = TextBox{};
        _setCleanupDays.Header(winrt::box_value(L"Keep Claude history (days)"));
        _setCleanupDays.PlaceholderText(L"e.g. 36500 (~never) \x2014 blank = Claude default (30 days)");
        AgentSetTip(_setCleanupDays, L"Sets cleanupPeriodDays in your global ~/.claude/settings.json \x2014 how many days Claude keeps session transcripts before deleting them at startup (your GLOBAL Claude history, used by Resume + the Sessions browser). 36500 \x2248 never. Blank removes the key (Claude's 30-day default). Avoid 0: in Claude it DISABLES history entirely.");
        panel.Children().Append(_setCleanupDays);

        // CLAUDE BINARY (native-exe-only policy): the auto-detected native claude.exe + an optional
        // explicit override. The whole app gates launch/fork/resume on resolving one (ResolveClaudeExe);
        // the override must be a real *.exe (a .cmd/.bat or the Node CLI is rejected).
        panel.Children().Append(SettingsSeparator(L"CLAUDE BINARY (native build required)"));
        _setClaudeDetected = TextBlock{};
        _setClaudeDetected.TextWrapping(TextWrapping::Wrap);
        _setClaudeDetected.Opacity(0.85);
        _setClaudeDetected.FontSize(12);
        AgentSetTitledTip(_setClaudeDetected, L"Detected claude.exe", L"The native claude.exe Agentmaster found, looking on your PATH, then in %USERPROFILE%\\.local\\bin, then behind an npm claude.cmd. Everything here drives that binary directly \x2014 a Claude that is only the Node CLI can't be tracked, so launch / resume / fork stay disabled until a real .exe turns up. Set one explicitly below if the wrong one was picked.");
        panel.Children().Append(_setClaudeDetected);
        _setClaudeExePath = TextBox{};
        _setClaudeExePath.Header(winrt::box_value(L"Override claude.exe path"));
        _setClaudeExePath.PlaceholderText(L"blank \x2014 auto-detect; or a full path to claude.exe");
        AgentSetTip(_setClaudeExePath, L"Force a specific claude.exe instead of auto-detecting \x2014 must be a real *.exe (a .cmd / .bat or the Node CLI is rejected). Blank auto-detects.");
        panel.Children().Append(_setClaudeExePath);
        {
            auto browse = Button{};
            browse.Content(winrt::box_value(L"Browse for claude.exe\x2026"));
            AgentSetTip(browse, L"Pick claude.exe with a file dialog \x2014 sets the override above and re-resolves the binary immediately, no restart.");
            browse.Click([this](const IInspectable&, const RoutedEventArgs&) { _BrowseForClaudeExe(true); });
            panel.Children().Append(browse);
        }
        // One-click install/migrate — shown only when NO native claude.exe is detected (label + visibility
        // set in _RefreshSettingsForm from ClaudeInstallKind()). Opens a visible PowerShell window running
        // `claude install` (npm-legacy) or the official claude.ai bootstrap (none); the app re-resolves on
        // the next launch attempt / cog reopen, so no restart is needed.
        _setClaudeInstallBtn = Button{};
        _setClaudeInstallBtn.Content(winrt::box_value(L"Install Claude Code"));
        _setClaudeInstallBtn.Margin(Thickness{ 0, 6, 0, 0 });
        _setClaudeInstallBtn.Visibility(Visibility::Collapsed);
        AgentSetTip(_setClaudeInstallBtn, L"Install or migrate to the native claude.exe in a PowerShell window \x2014 the app re-checks automatically on your next launch.");
        _setClaudeInstallBtn.Click([this](const IInspectable&, const RoutedEventArgs&) {
            const auto kind = ::Agentmaster::ClaudeInstallKind();
            if (kind != ::Agentmaster::ClaudeInstallState::Native)
            {
                ::Agentmaster::LaunchClaudeInstall(kind);
            }
        });
        panel.Children().Append(_setClaudeInstallBtn);

        // POWERSHELL 7 (POWERSHELL7.md §4): the PowerShell every session runs in. The button is the same question a start without one
        // asks; the path is the way out on a PC where nothing may be installed.
        panel.Children().Append(SettingsSeparator(L"POWERSHELL 7 (every session runs in it)"));
        _setPowerShell7Status = Text(L"", 12, false, 0.85);
        _setPowerShell7Status.TextWrapping(TextWrapping::Wrap);
        AgentSetTitledTip(_setPowerShell7Status, L"The PowerShell 7 sessions run in", L"Found on your PATH, in Program Files, from the Microsoft Store, scoop or a .NET tool, or named below. Its program is pwsh.exe; powershell.exe is the old Windows PowerShell 5.1, which sessions never use.");
        panel.Children().Append(_setPowerShell7Status);
        _setPowerShell7Path = TextBox{};
        _setPowerShell7Path.Header(winrt::box_value(L"Use this pwsh.exe"));
        _setPowerShell7Path.PlaceholderText(L"blank \x2014 find it by itself; or a full path to pwsh.exe");
        AgentSetTip(_setPowerShell7Path, L"Name a pwsh.exe instead of letting Agentmaster find one, for example from Microsoft's ZIP, which needs no administrator rights. A path that is gone, or is no PowerShell 7, is passed over. Applies to sessions started from now on.");
        AgentSetAutomationId(_setPowerShell7Path, L"am.settings.powerShell7Path");
        panel.Children().Append(_setPowerShell7Path);
        {
            auto browse = Button{};
            browse.Content(winrt::box_value(L"Browse for pwsh.exe\x2026"));
            AgentSetTip(browse, L"Pick pwsh.exe with a file dialog. Save applies it.");
            browse.Click([weak = get_weak()](const IInspectable&, const RoutedEventArgs&) {
                if (const auto self = weak.get())
                {
                    self->_BrowseForPwsh();
                }
            });
            panel.Children().Append(browse);
        }
        _setPowerShell7Install = Button{};
        _setPowerShell7Install.Content(winrt::box_value(L"Install PowerShell 7\x2026"));
        _setPowerShell7Install.Margin(Thickness{ 0, 6, 0, 0 });
        _setPowerShell7Install.Visibility(Visibility::Collapsed);
        AgentSetTip(_setPowerShell7Install, L"Download Microsoft's own installer and run it. Windows asks for administrator rights.");
        AgentSetAutomationId(_setPowerShell7Install, L"am.settings.powerShell7Install");
        _setPowerShell7Install.Click([weak = get_weak()](const IInspectable&, const RoutedEventArgs&) {
            if (const auto self = weak.get(); self && self->_powerShell7InstallHandler)
            {
                self->_powerShell7InstallHandler();
            }
        });
        panel.Children().Append(_setPowerShell7Install);

        // MODS IN CLAUDE TABS (BUNDLED_MODS.md): a switch per Claude Code mod this build ships, ON by default; each one
        // that is on loads into every Claude tab Agentmaster starts (--plugin-dir). The status line below says what the
        // next launch does with each, from the switches' CURRENT positions (each flip recomputes it), before Save.
        panel.Children().Append(SettingsSeparator(L"MODS IN CLAUDE TABS"));
        {
            auto intro = Text(L"Claude Code mods that ship with Agentmaster and load into every Claude tab it starts: a new tab, a resume, a restart. A tab already open keeps what it started with. A mod of the same name that you installed in Claude Code yourself loads instead.", 11, false, 0.75);
            intro.TextWrapping(TextWrapping::Wrap);
            panel.Children().Append(intro);
        }
        _setBundledMods.clear();
        for (const auto& mod : ::Agentmaster::BundledModCatalog())
        {
            ToggleSwitch modSwitch;
            modSwitch.Header(winrt::box_value(winrt::hstring{ mod.name + L" " + mod.version }));
            AgentSetTip(modSwitch, winrt::hstring{ mod.summary + L"\n\nNeeds Claude Code " + mod.minClaudeCode + L" or later. Off: Claude tabs started from now on run without it." });
            // The status line follows the switch at once (through the page's weak reference: the switch lives in the
            // overlay this page owns, and a handler holding the page strongly would keep it alive).
            modSwitch.Toggled([weak = get_weak()](const IInspectable&, const RoutedEventArgs&) {
                if (auto self = weak.get())
                {
                    self->_RefreshBundledModsStatus();
                }
            });
            panel.Children().Append(modSwitch);
            _setBundledMods.emplace_back(mod.name, modSwitch);
        }
        _setBundledModsStatus = Text(L"", 11, false, 0.75);
        _setBundledModsStatus.TextWrapping(TextWrapping::Wrap);
        AgentSetTitledTip(_setBundledModsStatus, L"What the next Claude tab does with each mod", L"Read from the switches above, the detected claude.exe and your own Claude Code settings (~/.claude/settings.json and the managed settings). Each launch also reads the project's own .claude\\settings.json and .claude\\settings.local.json: a project that enables its own copy of a mod gets that copy instead. hooks.log has a [mods] line for every launch.");
        panel.Children().Append(_setBundledModsStatus);

        // QUESTION TOOLS (HOOKS.md "Question tools"; QuestionTools.h): the tools that, like AskUserQuestion, ask the user
        // something and wait for the answer. While a session's newest tool call is one of them and has no answer yet, the
        // scanner reads the session from its transcript as Needs approval. The box is AppSettings::questionTools as text,
        // checked as typed (_RefreshQuestionToolsLex, the same rules the engine applies); Save installs it at once
        // (ApplyQuestionToolsSetting in the settings sink): no restart and no hook, a question already open included.
        panel.Children().Append(SettingsSeparator(L"QUESTION TOOLS"));
        {
            auto intro = Text(L"Tools that ask you something and wait for your answer, like Claude Code's own AskUserQuestion (always a question, built in). While one of them waits in a session, that session shows Needs approval: its tab and card say so, the toast and the flash ring tell you, and the Prompt Queue Runner sends nothing into it until you answer. One tool per line; * stands for any characters (mcp__my-server__* is every tool of that server); # starts a note.", 11, false, 0.75);
            intro.TextWrapping(TextWrapping::Wrap);
            panel.Children().Append(intro);
        }
        _setQuestionTools = TextBox{};
        _setQuestionTools.Header(winrt::box_value(L"Question tools (one per line)"));
        _setQuestionTools.AcceptsReturn(true);
        _setQuestionTools.TextWrapping(TextWrapping::NoWrap); // a tool name never wraps: a wrapped one would read as two lines
        _setQuestionTools.FontFamily(FontFamily{ L"Consolas" });
        _setQuestionTools.FontSize(12);
        _setQuestionTools.MinHeight(64);
        _setQuestionTools.MaxHeight(140);
        _setQuestionTools.BorderThickness(Thickness{ 0, 0, 0, 0 }); // the lexer's colored Border below is the frame
        ScrollViewer::SetVerticalScrollBarVisibility(_setQuestionTools, ScrollBarVisibility::Auto);
        _setQuestionTools.PlaceholderText(L"mcp__server__tool \x2014 one per line, * for any characters (empty: AskUserQuestion only)");
        AgentSetTip(_setQuestionTools, L"A line is a tool's full name as Claude Code calls it \x2014 an MCP tool is mcp__<server>__<tool>, e.g. mcp__ask-user-html-question__AskUserHtmlQuestion \x2014 or a name with * for any characters. Letters, digits, _ and - only, matched case-sensitively against the whole name.\n\nWhile a listed tool's call has no answer yet, Agentmaster reads the session from its transcript as Needs approval, about two seconds after the question opens, and back to Running once the answer arrives (an Esc ends the turn as usual). Save applies the list at once, to questions already open too; no tab restarts.\n\nAskUserQuestion needs no line. List only tools that wait for you: a working tool listed here would read Needs approval whenever it runs quietly for two seconds.");
        // Through the page's weak reference, the mods switches' idiom: the box lives in the overlay this page owns, and a
        // handler holding the page strongly would keep it alive.
        _setQuestionTools.TextChanged([weak = get_weak()](const IInspectable&, const TextChangedEventArgs&) {
            if (auto self = weak.get())
            {
                self->_RefreshQuestionToolsLex();
            }
        });
        _setQuestionToolsBorder = Border{};
        _setQuestionToolsBorder.BorderThickness(Thickness{ 1, 1, 1, 1 });
        _setQuestionToolsBorder.CornerRadius(CornerRadius{ 2, 2, 2, 2 });
        _setQuestionToolsBorder.BorderBrush(Fill(0x60, 0x80, 0x80, 0x80)); // subtle neutral until the lexer paints it
        _setQuestionToolsBorder.Child(_setQuestionTools);
        panel.Children().Append(_setQuestionToolsBorder);
        _setQuestionToolsStatus = Text(L"", 11, false, 0.7);
        _setQuestionToolsStatus.TextWrapping(TextWrapping::Wrap);
        panel.Children().Append(_setQuestionToolsStatus);

        // === PROMPT QUEUE RUNNER tab === (named "Tests Autorunner" until 2026-10-09; the panel variable and
        // the settings keys keep the old "autorunner" word)
        panel = autorunnerPanel;
        panel.Children().Append(SettingsSeparator(L"PROMPT QUEUE RUNNER (defaults for new sessions)", true)); // leading section
        // Two modes only (the SemiAuto "confirm each send" mode was removed on 2026-10-09). The item
        // ORDER is the contract the load + save code below read: index 0 == Off, index 1 == Full. The
        // labels are the UI words (AutorunnerModeDisplayName); settings.json keeps "Off" / "Full".
        _setDefaultMode = ComboBox{};
        _setDefaultMode.Header(winrt::box_value(L"New-session mode"));
        _setDefaultMode.Items().Append(winrt::box_value(winrt::hstring{ ::Agentmaster::AutorunnerModeDisplayName(AutorunnerMode::Off) })); // 0: "Paused"
        _setDefaultMode.Items().Append(winrt::box_value(winrt::hstring{ ::Agentmaster::AutorunnerModeDisplayName(AutorunnerMode::Full) })); // 1: "Auto"
        AgentSetTip(_setDefaultMode, L"Prompt Queue Runner mode each new session starts in \x2014 Paused (nothing is sent on its own; you use Send now) \xB7 Auto (the next queued prompt goes out by itself once the session has been ready for a short while). A reopened session keeps the mode it had. Per-session, changeable from the Prompt Queue pane or the tab's badge.");
        panel.Children().Append(_setDefaultMode);
        _setMaxAutoSends = TextBox{};
        _setMaxAutoSends.Header(winrt::box_value(L"Max auto-sends per run"));
        _setMaxAutoSends.PlaceholderText(L"100");
        AgentSetTip(_setMaxAutoSends, L"Backstop cap on how many prompts the Prompt Queue Runner may auto-send in one run before stopping. Blank or 0 resets to 100.");
        panel.Children().Append(_setMaxAutoSends);
        _setStopOnError = ToggleSwitch{};
        _setStopOnError.Header(winrt::box_value(L"Stop on error"));
        AgentSetTip(_setStopOnError, L"When on, the Prompt Queue Runner halts a session's queue as soon as it enters the Error state instead of sending the next prompt.");
        panel.Children().Append(_setStopOnError);
        _setPauseOnHuman = ToggleSwitch{};
        _setPauseOnHuman.Header(winrt::box_value(L"Pause on human input (not wired up yet)"));
        // HONESTY (reviewed 2026-07-17): this toggle currently does NOTHING. Scheduler.h's DecideAdvance
        // gates on `lastHumanInputUnixMs != 0`, fed by SessionRegistry::NoteHumanInput — which has ZERO
        // call sites in the tree, so LastHumanInputUnixMs is always 0 and the gate can never fire. It is
        // the "feed pauseOnHumanInput from a TermControl input tap" follow-up (CLAUDE.md; PENDING_INPUT.md
        // §4/§6) — the setting round-trips and the scheduler is ready, only the keystroke tap is missing.
        // Say so rather than describe a behavior that doesn't happen; drop this caveat when it lands.
        AgentSetTip(_setPauseOnHuman, L"Meant to hold a session's queue while you are typing into its terminal yourself, so an auto-send can't land mid-sentence.\n\nNot wired up yet: nothing reports your keystrokes to the Prompt Queue Runner, so this toggle has no effect today. Your choice is saved and takes effect once it is connected.\n\nA prompt you actually SEND does stop the queue \x2014 the session goes Running, and nothing is ever auto-sent mid-turn.");
        panel.Children().Append(_setPauseOnHuman);
        // Agentmaster (PENDING_INPUT.md §9 — the DRAFT SWAP). Unlike the toggle above, this one is
        // live: it governs every prompt-submit path at once (auto-send, Send-now,
        // the /handover paste pump), which all share SessionRegistry::SubmitPrompt.
        _setPreserveDraft = ToggleSwitch{};
        _setPreserveDraft.Header(winrt::box_value(L"Preserve my unsent draft when a prompt is sent"));
        AgentSetTip(_setPreserveDraft, L"When a prompt is sent to a session whose input box already holds text you typed but have NOT sent, take your draft out of the way first and put it straight back afterwards \x2014 instead of pasting the prompt on top of it, which submitted your words and the prompt together as one message you never wrote.\n\nWhile it works (about a second) that tab's keyboard is locked so your typing cannot land mid-swap; you still see everything happening. Your draft is put back with the terminal's own undo buffer, so it comes back exactly as you typed it \x2014 unsent, one Enter away.\n\nIf the box cannot be cleared, NOTHING is sent: the prompt stays queued and your draft is left alone. Off restores the old behavior (the prompt is pasted into your draft).");
        panel.Children().Append(_setPreserveDraft);
        _setDraftSwapCtrlS = ToggleSwitch{};
        _setDraftSwapCtrlS.Header(winrt::box_value(L"Use Ctrl+S to stash my draft aside while it sends"));
        AgentSetTip(_setDraftSwapCtrlS, L"How the setting above moves your draft out of the way: with Claude's own stash (Ctrl+S), which lifts the WHOLE input box aside in one keystroke and puts it back exactly as it was \x2014 wherever your cursor happened to be.\n\nRecommended, and on by default. Turn it off only if Ctrl+S misbehaves in your build: the swap then falls back to the terminal's line-editor undo, which works a line at a time and can restore poorly when the cursor sits mid-text.\n\nNote Claude keeps ONE stash slot, so a swap replaces anything you had stashed yourself earlier. Your live draft is never at risk either way \x2014 if the box cannot be cleared, nothing is sent.");
        panel.Children().Append(_setDraftSwapCtrlS);
        _setVerifySend = ToggleSwitch{};
        _setVerifySend.Header(winrt::box_value(L"Verify the input box before submitting a sent prompt"));
        AgentSetTip(_setVerifySend, L"After a prompt is pasted into a session's input box, READ THE BOX BACK and press Enter only when it shows exactly that prompt (or Claude's own collapsed [Pasted text #N] placeholder for it). If anything else is in the box \x2014 content no read had seen, a menu that opened over the box \x2014 nothing is submitted: the paste is undone, the prompt goes back to the queue, and the box's real content shows on the pending-draft dots.\n\nThis is what prevents a queued prompt from being merged into text that appeared in the box between the read and the send (a stash popping back, a menu swallowing the paste). Recommended, and on by default.\n\nTurn it off only if sends start being refused after a Claude update changes how the input box renders \x2014 that restores the old blind send while a fix ships.");
        panel.Children().Append(_setVerifySend);
        // Agentmaster (PENDING_INPUT.md §10 — the restore RE-FILL). Claude never restores its own
        // input box, so a remembered unsent draft is typed back by us when the session reopens.
        _setRestoreDraft = ToggleSwitch{};
        _setRestoreDraft.Header(winrt::box_value(L"Re-type a remembered unsent draft when a session reopens"));
        AgentSetTip(_setRestoreDraft, L"A message you typed into a session's input box but never sent (its \"3 dots\" are pulsing) is remembered across an app restart or a close. When that session is resumed, this types the remembered draft back into the fresh input box \x2014 pasted WITHOUT pressing Enter, so it sits there exactly as you left it, one Enter away \x2014 and verifies it actually landed by reading the box back. Claude itself never restores its input box, so without this the memory only shows on the dots until the empty box clears it a few seconds after the tab starts.\n\nNever fights you: a session you (or the Prompt Queue Runner) already sent a prompt to is left alone, a box you started typing into keeps YOUR text, and a draft whose [Pasted text #N] placeholder cannot be matched to its cached content is not re-typed at all (a literal label would silently lose the pasted content when sent).");
        panel.Children().Append(_setRestoreDraft);

        // === BEHAVIOR tab ===
        panel = behaviorPanel;
        panel.Children().Append(SettingsSeparator(L"GENERAL", true)); // leading section (the tab itself is "Behavior")
        _setConfirmKill = ToggleSwitch{};
        _setConfirmKill.Header(winrt::box_value(L"Confirm before closing a session"));
        AgentSetTip(_setConfirmKill, L"When on, closing a session (tab X, the tree's Del, or the Close menu) first asks to confirm. Off closes without the prompt. Closing always keeps the session in Sessions, resumable \x2014 nothing on disk is deleted either way.");
        panel.Children().Append(_setConfirmKill);
        // Agentmaster (OBSERVER.md §13a — orphaned CONSOLE groups). Live: the cog's Save pushes it to the
        // process-wide Fleet Observer, which does the terminating on its survey thread.
        _setReapOrphans = ToggleSwitch{};
        _setReapOrphans.Header(winrt::box_value(L"Shut down sessions whose terminal host has died"));
        AgentSetTip(_setReapOrphans, L"A session Agentmaster launched runs inside a hidden console host (OpenConsole.exe). If that host is killed outright \x2014 a force-kill of the app that also killed its console hosts, a crashed host \x2014 the session's pwsh + claude.exe never get the close signal a normal exit sends them, and they keep running with a DEAD console: no terminal can ever reach them again, they hold memory and their MCP servers, and their hooks can feed a newer instance phantom events for a conversation it has since resumed itself.\n\nWhen on (the default), the Fleet Observer ends such a session \x2014 only a process Agentmaster itself launched (its AM_SESSION stamp) whose console host is provably gone, after a 5-second grace \x2014 exactly what the missed close signal would have done. A hand-typed claude, a real Windows Terminal tab or any other program is never touched; a normal window close or app quit never trips this (the host exits AFTER its clients did).\n\nOff: such a session is still recognized as an orphan (it is not shown as an external) but is left running for you to end by hand. Logged as [orphan] / [orphan-reap] in hooks.log.");
        panel.Children().Append(_setReapOrphans);
        // Agentmaster (AGENT_MANAGER.md "The low-RAM park", PRESSURE_POINTS.md item 2): park long-quiet sessions only while
        // the PC is short of RAM. Two boxes, read on Save through the engine's clamps (LowRamPark.h decides which tab).
        panel.Children().Append(SettingsSeparator(L"MEMORY"));
        // Agentmaster (the "Always" mode, the owner's pick of 2026-12-21 "Always, after 24 quiet hours"): first in the section,
        // because with it on the RAM line below no longer gates the park; the quiet-time box below applies to both modes.
        _setIdleParkAlways = ToggleSwitch{};
        _setIdleParkAlways.Header(winrt::box_value(L"Park long-quiet sessions always, not only when RAM is low"));
        AgentSetTip(_setIdleParkAlways, L"When on, Agentmaster parks a session tab once it has been quiet for the hours below \x2014 whatever the free RAM \x2014 one tab a minute across all windows. Parking is what Deactivate does: claude.exe and its MCP servers end (about 1 GB of commit back per session), and the tab keeps its place, title, unsent draft, queue and runner mode; entering the tab resumes the conversation in a few seconds.\n\nThe same rules as the low-RAM park decide which tab may go: only a session at rest (Idle or Waiting-for-you) whose claude reports itself idle, with nothing queued or being sent, that you are not looking at and that is not pinned in Telegram.\n\nWhy: every dormant tab you open starts its claude, and nothing stops it again \x2014 in five days of production, 41 sessions were running, 34 of them untouched for over a day.\n\nOff (the default): the park acts only while the free RAM is below the line below. Logged as [idle park] in hooks.log.");
        panel.Children().Append(_setIdleParkAlways);
        _setLowRamParkBelowMb = TextBox{};
        _setLowRamParkBelowMb.Header(winrt::box_value(L"Park long-quiet sessions when free RAM is below (MB)"));
        _setLowRamParkBelowMb.PlaceholderText(L"0 = never (e.g. 4096)");
        AgentSetTip(_setLowRamParkBelowMb, L"When the PC's free RAM falls below this many MB, Agentmaster parks the session tab that has been quiet the longest \x2014 one tab a minute, across all windows, until the free RAM is back above the line. Parking is what Deactivate does: claude.exe and its MCP servers end (about 1 GB back per session), and the tab keeps its place, title, unsent draft, queue and runner mode; entering the tab resumes the conversation in a few seconds.\n\nOnly a session at rest (Idle or Waiting-for-you) whose claude reports itself idle, with nothing queued or being sent, that you are not looking at, that is not pinned in Telegram, and that has been quiet for the hours below \x2014 since it became idle, or since you last visited it or sent it a prompt, whichever is later.\n\nBlank or 0 = never (the default); otherwise 256\x2013" L"262144. Logged as [low-ram park] in hooks.log.");
        panel.Children().Append(_setLowRamParkBelowMb);
        _setLowRamParkIdleHours = TextBox{};
        _setLowRamParkIdleHours.Header(winrt::box_value(L"\x2026only sessions quiet for at least (hours)"));
        _setLowRamParkIdleHours.PlaceholderText(L"24 (1\x2013" L"720)");
        AgentSetTip(_setLowRamParkIdleHours, L"How long a session must have been quiet before the low-RAM park may take it: no activity of its own and no visit or prompt from you for this many hours. Blank resets to 24; the range is 1\x2013" L"720 (30 days).");
        panel.Children().Append(_setLowRamParkIdleHours);
        // Agentmaster (PERSISTENCE.md §18): what a start does with SEVERAL windows that were open at the last exit. The
        // same setting the startup question's "Remember my choice" writes (the app exe, before any window exists), so this
        // box is also where a remembered answer is seen and undone. Read only at the next start: nothing to apply live.
        panel.Children().Append(SettingsSeparator(L"STARTUP"));
        _setReopenWindows = ComboBox{};
        _setReopenWindows.Header(winrt::box_value(L"When several windows were open at the last exit"));
        _setReopenWindows.Items().Append(winrt::box_value(L"Ask every time")); // index 0 == ReopenWindowsAtStart::Ask (default)
        _setReopenWindows.Items().Append(winrt::box_value(L"Reopen them all")); // index 1 == ReopenWindowsAtStart::ReopenAll
        _setReopenWindows.Items().Append(winrt::box_value(L"Start with a single window")); // index 2 == ReopenWindowsAtStart::OneWindow
        AgentSetTip(_setReopenWindows, L"What Agentmaster does when it starts and MORE THAN ONE window was open the last time it exited. A single window always comes back by itself.\n\nAsk every time (the default): the question \x201CReopen your N previous Agentmaster windows?\x201D. Tick \x201CRemember my choice\x201D in it and your answer is saved here.\n\nReopen them all: every window comes back with its tabs, without asking.\n\nStart with a single window: one window opens without asking, as the question's No does; the other previous windows are kept, one click away behind the Manager's \x201CReopen Windows (N)\x201D button.\n\nApplies at the next start.");
        panel.Children().Append(_setReopenWindows);
        // (The "Tab rename: commit with" combo that sat here moved to the Tabs & Overlay tab's TAB TITLES
        // section — renaming is a tab-strip interaction, and that tab is where users look for it.)
        // Agentmaster (Waiting-for-you "unread" model): the Waiting-for-you -> Idle timeout. A "Never"
        // toggle (stay Waiting until read), else a slider 1m .. 3d (default 1h). This is the "unread
        // inbox" lifetime; it was split from Claude's ~5-min server cache, which is now the separate
        // "Server-side cache lifetime" below (driving only the card's ⚡ hint).
        panel.Children().Append(SettingsSeparator(L"SESSION STATE"));
        _setWaitingNever = ToggleSwitch{};
        _setWaitingNever.Header(winrt::box_value(L"Never decay Waiting-for-you (keep until read)"));
        AgentSetTip(_setWaitingNever, L"When on, a Waiting-for-you session never auto-demotes to Idle by time \x2014 it stays until you read (visit) its tab. When off, it decays after the timeout below (and only once you've read it).");
        _setWaitingNever.Toggled([this](const IInspectable&, const RoutedEventArgs&) {
            if (_setWaitingNever)
            {
                const bool never = _setWaitingNever.IsOn();
                if (_setWaitingDecaySlider)
                {
                    _setWaitingDecaySlider.IsEnabled(!never);
                }
                if (_setWaitingDecayText) // the box mirrors the slider's enabled state
                {
                    _setWaitingDecayText.IsEnabled(!never);
                }
            }
        });
        panel.Children().Append(_setWaitingNever);

        // Agentmaster: the timeout as a compact "12h5m" free-text BOX to the LEFT of a slider. The box is
        // the source of truth (parsed on Save) and may exceed the slider's 7d max — the slider then sits
        // maxed. The two stay in lockstep via _waitingDecaySyncing (suppresses the TextChanged/ValueChanged
        // echo). A normally-transparent ring around the box turns red when the text can't be parsed; the
        // box's tooltip lists the accepted syntax with examples.
        {
            auto waitWrap = StackPanel{};
            auto waitHeader = Text(L"Waiting-for-you \x2192 Idle after", 13, false, 0.9);
            waitHeader.Margin(Thickness{ 0, 0, 0, 6 });
            waitWrap.Children().Append(waitHeader);

            auto waitRow = Grid{};
            {
                ColumnDefinition cBox;
                cBox.Width(GridLengthHelper::FromValueAndType(0, GridUnitType::Auto)); // the box hugs its content
                ColumnDefinition cSlider;
                cSlider.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star)); // the slider fills the rest
                waitRow.ColumnDefinitions().Append(cBox);
                waitRow.ColumnDefinitions().Append(cSlider);
            }

            // The red-on-error ring: an outer Border (transparent at rest) around the textbox, so the
            // indicator survives the TextBox's own PointerOver/Focused visual states (which would override a
            // BorderBrush set directly on the box while the user is typing in it).
            _setWaitingDecayBorder = Border{};
            _setWaitingDecayBorder.BorderThickness(Thickness{ 1, 1, 1, 1 });
            _setWaitingDecayBorder.CornerRadius(CornerRadius{ 4, 4, 4, 4 });
            _setWaitingDecayBorder.BorderBrush(SolidColorBrush{ Colors::Transparent() });
            _setWaitingDecayBorder.VerticalAlignment(VerticalAlignment::Center);
            _setWaitingDecayBorder.Margin(Thickness{ 0, 0, 12, 0 });

            _setWaitingDecayText = TextBox{};
            _setWaitingDecayText.Width(96);
            // No Header on the box/slider (the row shares one label above them), so both name themselves.
            AgentSetTitledTip(_setWaitingDecayText, L"Waiting-for-you \x2192 Idle after", L"How long a session you have READ sits in Waiting-for-you before it may drop to Idle. Type a duration, combining days / hours / minutes:  d = days, h = hours, m = minutes  (a bare number means minutes).\n\nExamples:   3d   \x00B7   12h5m   \x00B7   2d4h30m   \x00B7   90m   \x00B7   45m   \x00B7   120 (= 2h)\n\nThis box is the real value \x2014 the slider beside it only reaches 7d, so anything longer typed here leaves it sitting at its maximum. The border turns red while the text can't be read. Nothing decays until you have actually visited the tab, and the \x201CNever\x201D toggle above stops it decaying at all.");
            _setWaitingDecayText.TextChanged([this](const IInspectable&, const TextChangedEventArgs&) {
                if (_waitingDecaySyncing || !_setWaitingDecayText)
                {
                    return;
                }
                uint32_t mins = 0;
                if (!ParseDurationToMinutes(std::wstring{ _setWaitingDecayText.Text() }, mins))
                {
                    if (_setWaitingDecayBorder) // unparsable -> red ring; leave the slider where it was
                    {
                        _setWaitingDecayBorder.BorderBrush(Fill(0xFF, 0xE5, 0x39, 0x35));
                    }
                    return;
                }
                if (_setWaitingDecayBorder) // valid -> clear the red ring
                {
                    _setWaitingDecayBorder.BorderBrush(SolidColorBrush{ Colors::Transparent() });
                }
                if (_setWaitingDecaySlider)
                {
                    // Mirror into the slider, clamped to its 1..7d range; a bigger value sits maxed.
                    double sv = static_cast<double>(std::min<uint32_t>(mins, 10080));
                    if (sv < 1)
                    {
                        sv = 1;
                    }
                    _waitingDecaySyncing = true;
                    _setWaitingDecaySlider.Value(sv);
                    _waitingDecaySyncing = false;
                }
            });
            _setWaitingDecayBorder.Child(_setWaitingDecayText);
            Grid::SetColumn(_setWaitingDecayBorder, 0);
            waitRow.Children().Append(_setWaitingDecayBorder);

            _setWaitingDecaySlider = Slider{};
            _setWaitingDecaySlider.Minimum(1); // 1 minute
            _setWaitingDecaySlider.Maximum(10080); // 7 days
            _setWaitingDecaySlider.StepFrequency(1);
            _setWaitingDecaySlider.VerticalAlignment(VerticalAlignment::Center);
            AgentSetTitledTip(_setWaitingDecaySlider, L"Waiting-for-you \x2192 Idle after", L"How long a session sits in Waiting-for-you before it may drop to Idle \x2014 1 minute to 7 days. It only ever drops once you have READ it: an unread session keeps waiting however long the timeout says. The box on the left mirrors this and accepts more than 7 days; the \x201CNever\x201D toggle above stops it decaying at all.");
            _setWaitingDecaySlider.ValueChanged([this](const IInspectable&, const Primitives::RangeBaseValueChangedEventArgs&) {
                if (_waitingDecaySyncing || !_setWaitingDecaySlider || !_setWaitingDecayText)
                {
                    return;
                }
                // Dragging the slider is always a valid value -> mirror it into the box + clear any red ring.
                _waitingDecaySyncing = true;
                _setWaitingDecayText.Text(winrt::hstring{ FormatMinutesCompact(static_cast<uint32_t>(_setWaitingDecaySlider.Value())) });
                if (_setWaitingDecayBorder)
                {
                    _setWaitingDecayBorder.BorderBrush(SolidColorBrush{ Colors::Transparent() });
                }
                _waitingDecaySyncing = false;
            });
            Grid::SetColumn(_setWaitingDecaySlider, 1);
            waitRow.Children().Append(_setWaitingDecaySlider);

            waitWrap.Children().Append(waitRow);
            panel.Children().Append(waitWrap);
        }

        _setServerCache = TextBox{};
        _setServerCache.Header(winrt::box_value(L"Server-side cache lifetime (minutes)"));
        _setServerCache.PlaceholderText(L"5");
        AgentSetTip(_setServerCache, L"How long after a turn Claude's server-side prompt cache stays warm \x2014 drives the card's \x26A1 \x201Cstill cached\x201D hint (a follow-up within the window is cheaper & faster). Default 5.");
        panel.Children().Append(_setServerCache);

        // The Launch box's directory settings belong with SESSIONS (they shape launching), so append them
        // there even though they sit inside the BEHAVIOR section in source.
        panel = sessionsPanel;
        panel.Children().Append(SettingsSeparator(L"LAUNCH DIRECTORY"));
        _setLaunchDir = TextBox{};
        _setLaunchDir.Header(winrt::box_value(L"Default Launch directory"));
        _setLaunchDir.PlaceholderText(L"blank \x2014 defaults to %USERPROFILE%");
        AgentSetTip(_setLaunchDir, L"Directory the Launch box is pre-filled with. Blank defaults to %USERPROFILE%.");
        panel.Children().Append(_setLaunchDir);
        _setRecentDirsLimit = TextBox{};
        _setRecentDirsLimit.Header(winrt::box_value(L"Recent Launch directories to remember"));
        _setRecentDirsLimit.PlaceholderText(L"10");
        AgentSetTip(_setRecentDirsLimit, L"How many recently-used directories the Launch box's path-picker keeps in its history. Blank or 0 resets to 10.");
        panel.Children().Append(_setRecentDirsLimit);

        // (back to the BEHAVIOR tab)
        panel = behaviorPanel;
        // Sessions browser: un-hide every session removed via the Sessions page's right-click
        // "Hide from list". The list lives in AppSettings.hiddenSessionIds, owned by the page
        // (TerminalPage), so this fires the handler there rather than reading a count the cog
        // doesn't track; the button gives inline confirmation. Re-enabled/relabeled per _ShowSettings.
        panel.Children().Append(SettingsSeparator(L"SESSIONS BROWSER"));
        _setResetHidden = Button{};
        _setResetHidden.Content(winrt::box_value(L"Reset hidden sessions"));
        AgentSetTip(_setResetHidden, L"Un-hide every session you removed from the Sessions browser with \x201CHide from list\x201D");
        _setResetHidden.Click([this](const IInspectable& sender, const RoutedEventArgs&) {
            ::Agentmaster::LogNav(L"reset-hidden-sessions (un-hide every Sessions-browser row)"); // Nav audit: the cog "Reset hidden sessions"
            if (_resetHiddenSessionsHandler)
            {
                _resetHiddenSessionsHandler();
            }
            // The list lives in TerminalPage; confirm locally (the cog doesn't track the count).
            if (const auto b = sender.try_as<Button>())
            {
                b.Content(winrt::box_value(L"Hidden sessions cleared"));
                b.IsEnabled(false);
            }
        });
        panel.Children().Append(_setResetHidden);

        // Agentmaster (RENDERING.md): GPU vs CPU drawing for every terminal. Live: the cog's Save hands
        // the value to the page, which sets the process-wide override and re-points each window's
        // already-shown terminals (TerminalPage::_ApplySoftwareRenderingSetting).
        panel.Children().Append(SettingsSeparator(L"RENDERING"));
        _setSoftwareRendering = ToggleSwitch{};
        _setSoftwareRendering.Header(winrt::box_value(L"Software rendering (draw terminals on the CPU instead of the GPU)"));
        AgentSetTip(_setSoftwareRendering, L"Off (the default): every terminal draws on the graphics card. Each tab you have opened or looked at keeps its own GPU device until the tab is closed, and once Agentmaster holds about 60 of them the NVIDIA driver starts failing to create new ones (\x201C" L"Error occurred on GPUID: 100\x201D in the System event log). From then on a new or newly-focused tab can stay black even though its claude is running. Restarting the app clears it.\n\nOn: every terminal in every window draws on the CPU (Windows' WARP renderer), so no GPU device is created per tab and that limit can't be reached. Applies immediately; terminals already on screen switch over (and a black one gets a fresh surface).\n\nThe cost: a frame takes about 1\x2013" L"6 ms of CPU instead of ~0.3 ms, but only tabs that are repainting pay \x2014 a working claude repaints ~10 times a second (roughly 1\x2013" L"8% of one core per such tab), an idle tab costs nothing. If other work saturates the CPU, software-drawn tabs repaint late. Each opened terminal also uses ~19 MB of RAM for its screen buffers (graphics memory when off).\n\nTerminal's own \x201Crendering.software\x201D setting still applies on its own: if that is on, terminals draw on the CPU even with this switch off.");
        panel.Children().Append(_setSoftwareRendering);

        // Agentmaster (RENDERING.md §4c, "Hidden tabs"): what an OFF-SCREEN terminal costs. Live: the
        // cog's Save hands the values to the page, which publishes the policy to the Control DLL and
        // re-applies it to every terminal of every window (TerminalPage::_ApplyHiddenRenderingSetting).
        // The release switch and its seconds box only matter while the pause is on (a terminal that
        // keeps drawing keeps its device), so they grey out with it (_SyncHiddenRenderingControls).
        _setPauseHiddenTerminals = ToggleSwitch{};
        _setPauseHiddenTerminals.Header(winrt::box_value(L"Stop drawing tabs you can't see"));
        AgentSetTip(_setPauseHiddenTerminals, L"On (the default): a terminal that is not on screen \x2014 a tab you are not looking at, a pane hidden by zoom, every tab of a minimized window \x2014 draws no frames. Its program keeps running and its text keeps arriving. The screen is drawn again, in one frame, when you look at it.\n\nWhy: a working claude redraws its screen about 3-11 times a second (spinner, timer, streamed text). Without this, every working claude in every hidden tab does that for nobody (measured: 5 of 6 working tabs were hidden).\n\nOff: the Windows Terminal behavior, hidden tabs keep drawing. The two settings below then do nothing.");
        _setPauseHiddenTerminals.Toggled([this](const IInspectable&, const RoutedEventArgs&) { _SyncHiddenRenderingControls(); });
        panel.Children().Append(_setPauseHiddenTerminals);

        _setReleaseHiddenDevices = ToggleSwitch{};
        _setReleaseHiddenDevices.Header(winrt::box_value(L"Give back the GPU memory of a hidden tab"));
        AgentSetTip(_setReleaseHiddenDevices, L"On (the default): a tab that stays hidden for the time below gives back its GPU device, its screen buffers and its glyph cache. It gets them back the next time you look at it, which shows a blank terminal for about 0.1 s.\n\nWhy: otherwise each tab you have looked at keeps its own GPU device until you close it \x2014 about 20-27 MB of graphics memory, 20 NVIDIA driver threads (2 of them wake about 68 times a second, even when the tab is idle), and one of the ~60 devices one app can hold before the NVIDIA driver starts failing (new tabs that stay black). With this on, only the tabs on screen and the ones you looked at recently hold a device.\n\nNeeds \x201CStop drawing tabs you can't see\x201D.");
        _setReleaseHiddenDevices.Toggled([this](const IInspectable&, const RoutedEventArgs&) { _SyncHiddenRenderingControls(); });
        panel.Children().Append(_setReleaseHiddenDevices);

        _setReleaseHiddenSeconds = TextBox{};
        _setReleaseHiddenSeconds.Header(winrt::box_value(L"\x2026 after the tab has been hidden this many seconds"));
        _setReleaseHiddenSeconds.PlaceholderText(L"60");
        AgentSetTip(_setReleaseHiddenSeconds, L"How long a tab must stay hidden before it gives back its GPU memory. The default 60 seconds keeps quick back-and-forth switching instant. 0 = as soon as you switch away (then every switch back shows the ~0.1 s blank). A blank box restores 60; the most is 86400 (one day). Applies at once, also to tabs that are already hidden.");
        panel.Children().Append(_setReleaseHiddenSeconds);

        // === NOTIFICATIONS tab (System notifications) ===
        // A Windows TOAST when a managed session's status leaves Running — the "your agent finished /
        // needs you" cue for tabs (and windows) you're not looking at:
        //     <session title>
        //     Has completed after <2h30m> and is <status>
        //     "<the truncated prompt whose turn just finished>"   (omitted when there is none)
        // The DEFAULT rule is "Running -> anything else" (master ON + every target state checked); the
        // checkboxes mute individual target states. Fired by the window hosting the session's tab on the
        // registry-observer push (TerminalPage::_EvaluateAgentNotification), so exactly one toast per
        // transition; clicking the toast jumps to the session's tab while the app is running.
        panel = notificationsPanel;
        panel.Children().Append(SettingsSeparator(L"SYSTEM NOTIFICATIONS", true)); // leading section
        _setNotifyEnabled = ToggleSwitch{};
        _setNotifyEnabled.Header(winrt::box_value(L"Show Windows notifications"));
        AgentSetTip(_setNotifyEnabled, L"Raise a Windows notification when a session's status changes from Running to another state \x2014 \x201C<title>: Has completed after 2h30m and is waiting for you\x201D, plus a third line quoting the prompt that just finished (so you can tell WHICH request came back). The checkboxes below pick which states notify. Default on.");
        // The master gates the rest: greying the dependents while OFF makes "nothing will fire" legible
        // at a glance (the _setWaitingNever slider-enable idiom).
        _setNotifyEnabled.Toggled([this](const IInspectable&, const RoutedEventArgs&) {
            if (!_setNotifyEnabled)
            {
                return;
            }
            const bool on = _setNotifyEnabled.IsOn();
            for (const auto& dep : { _setNotifyWaiting, _setNotifyNeedsApproval, _setNotifyIdle, _setNotifyDone, _setNotifyError })
            {
                if (dep)
                {
                    dep.IsEnabled(on);
                }
            }
            if (_setNotifySuppressFocused)
            {
                _setNotifySuppressFocused.IsEnabled(on);
            }
            if (_setNotifySound)
            {
                _setNotifySound.IsEnabled(on);
            }
            // NOTIFICATIONS.md §11: the style and the summary belong to the notifications too.
            if (_setNotifyStyle)
            {
                _setNotifyStyle.IsEnabled(on);
            }
            if (_setNotifySummary)
            {
                _setNotifySummary.IsEnabled(on);
            }
            if (_setNotifySummaryModel)
            {
                _setNotifySummaryModel.IsEnabled(on && _setNotifySummary && _setNotifySummary.IsOn());
            }
        });
        panel.Children().Append(_setNotifyEnabled);
        {
            auto cap = Text(L"Notify when a running session becomes:", 13, false, 0.9);
            cap.Margin(Thickness{ 0, 2, 0, 0 });
            panel.Children().Append(cap);

            // The five target-state checkboxes, in the Triage-Board column order. All checked == the
            // default "Running to anything else" rule; unchecking one mutes just that transition.
            const auto mkStateBox = [&](CheckBox& slot, const wchar_t* label, const wchar_t* tip) {
                slot = CheckBox{};
                slot.Content(winrt::box_value(winrt::hstring{ label }));
                slot.MinWidth(0);
                slot.Margin(Thickness{ 8, 0, 0, 0 }); // indented under the caption
                AgentSetTip(slot, winrt::hstring{ tip });
                panel.Children().Append(slot);
            };
            mkStateBox(_setNotifyWaiting, L"Waiting for you", L"Notify on Running \x2192 Waiting-for-you \x2014 the turn completed and the session waits for your next prompt (or asked a question).");
            mkStateBox(_setNotifyNeedsApproval, L"Needs approval", L"Notify on Running \x2192 Needs-approval \x2014 the session is blocked on a permission prompt or a question you must answer.");
            mkStateBox(_setNotifyIdle, L"Idle", L"Notify on Running \x2192 Idle \x2014 the session settled back to idle.");
            mkStateBox(_setNotifyDone, L"Done", L"Notify on Running \x2192 Done \x2014 the session ended and claude exited.");
            mkStateBox(_setNotifyError, L"Error", L"Notify on Running \x2192 Error \x2014 the turn died on an API failure (rate limit, overloaded, prompt too long, \x2026).");
        }
        // NOTIFICATIONS.md §11 (the user's picks of 2026-11-27): HOW a notification looks, and its AI summary. Greyed with the
        // master like the rest of the notification's settings.
        panel.Children().Append(SettingsSeparator(L"STYLE"));
        _setNotifyStyle = ComboBox{};
        _setNotifyStyle.Header(winrt::box_value(L"Notification style"));
        _setNotifyStyle.Items().Append(winrt::box_value(L"Agentmaster's card (default)")); // index 0 == "card"
        _setNotifyStyle.Items().Append(winrt::box_value(L"Windows notification, with the card's animated icon")); // index 1 == "windows"
        // Index 2 == "original" (the user's "return back to the original notification using windows builtin", 2026-11-28):
        // Windows' notification as it was before the card, with no picture. The AI summary switch below still applies (their
        // note: "write an ai summary should be true by default"), so it stays enabled for this style too.
        _setNotifyStyle.Items().Append(winrt::box_value(L"Windows notification (original)"));
        AgentSetTip(_setNotifyStyle, L"Agentmaster's card: the session's side panel card pops up in the main screen's bottom-right corner \x2014 its animated status icon, the state in its color, the AI summary, the prompt, Claude's reply, the queue \x2014 and the Windows notification goes quietly into the notification center (a click there brings the card back). A click on the card jumps to the tab; a right click opens the tab's own menu. With Do not disturb, Focus or a full-screen app, Windows' own notification is shown instead.\n\nWindows notification, with the card's animated icon: Windows' own notification, with the card's animated status icon beside the title.\n\nWindows notification (original): Windows' own notification as it was before the card: the session's title, \x201CHas completed after \x2026 and is \x2026\x201D and your prompt, with no picture. With the AI summary on, the summary takes the prompt's line. Like the others, it leaves the notification center once you read the session.");
        panel.Children().Append(_setNotifyStyle);
        _setNotifySummary = ToggleSwitch{};
        _setNotifySummary.Header(winrt::box_value(L"Write an AI summary on each notification"));
        AgentSetTip(_setNotifySummary, L"When a turn ends, a small model reads it and writes one or two lines of fast context \x2014 what was done and what the session needs from you now \x2014 for the notification. The notification waits for it (at most 20 seconds) and goes out without it after that. Each summary is one hidden Claude Code call on this PC's login: the turn that just ended is sent, as the turn itself already was. Default on.");
        _setNotifySummary.Toggled([this](const IInspectable&, const RoutedEventArgs&) {
            // The model only matters while summaries are written (and while notifications are on at all).
            if (_setNotifySummaryModel && _setNotifySummary && _setNotifyEnabled)
            {
                _setNotifySummaryModel.IsEnabled(_setNotifyEnabled.IsOn() && _setNotifySummary.IsOn());
            }
        });
        panel.Children().Append(_setNotifySummary);
        _setNotifySummaryModel = ComboBox{};
        _setNotifySummaryModel.Header(winrt::box_value(L"AI summary model"));
        _setNotifySummaryModel.Items().Append(winrt::box_value(L"Haiku 5.5 (default, fastest)")); // index 0 == claude-haiku-5-5
        _setNotifySummaryModel.Items().Append(winrt::box_value(L"Sonnet 5.5")); // index 1 == claude-sonnet-5-5
        AgentSetTip(_setNotifySummaryModel, L"The model that writes the summary. The notification waits for it, so the fastest is the default.");
        panel.Children().Append(_setNotifySummaryModel);
        panel.Children().Append(SettingsSeparator(L"DELIVERY"));
        _setNotifySuppressFocused = ToggleSwitch{};
        _setNotifySuppressFocused.Header(winrt::box_value(L"Skip when the tab is focused"));
        AgentSetTip(_setNotifySuppressFocused, L"Don't notify when the session's tab is the one you're looking at (the focused tab of the active window) \x2014 you already saw it finish. Off notifies regardless. Default on.");
        panel.Children().Append(_setNotifySuppressFocused);
        _setNotifySound = ToggleSwitch{};
        _setNotifySound.Header(winrt::box_value(L"Play the notification sound"));
        AgentSetTip(_setNotifySound, L"Play the Windows notification sound with the toast. Off shows the toast silently. Default on.");
        panel.Children().Append(_setNotifySound);
        // TASKBAR — the unread COUNT on Agentmaster's taskbar button (NOTIFICATIONS.md section 8). Its own section,
        // and deliberately NOT one of the master's greyed dependents: the count and the toasts are separate cues, and
        // "a number on the icon but no popups" is a legitimate setup (the reverse too).
        panel.Children().Append(SettingsSeparator(L"TASKBAR"));
        _setTaskbarUnreadBadge = ToggleSwitch{};
        _setTaskbarUnreadBadge.Header(winrt::box_value(L"Show the unread count on the taskbar icon"));
        AgentSetTip(_setTaskbarUnreadBadge, L"Put a red number on Agentmaster's taskbar button: how many sessions finished while you weren't looking and are still unread \x2014 the tabs whose status dot is flashing, plus any you chose Mark Unread on, across every window. Each newly unread session adds one; visiting its tab (or switching back to the window it finished in) takes it off. Windows' own \x201CShow badges on taskbar apps\x201D (Settings \x203A Personalization \x203A Taskbar \x203A Taskbar behaviors) must be on too, and small taskbar buttons can't show it. Default on.");
        panel.Children().Append(_setTaskbarUnreadBadge);
        // NOTIFICATIONS.md section 9: the PER-WINDOW twin of the count. The count says how many; the frame says WHICH
        // window, on the window previews shown when you hover the taskbar button (and in Alt+Tab). Independent of
        // the count and of the toasts, like the count is of the toasts.
        _setTaskbarUnreadFrame = ToggleSwitch{};
        _setTaskbarUnreadFrame.Header(winrt::box_value(L"Frame windows with unread tabs in their taskbar preview"));
        AgentSetTip(_setTaskbarUnreadFrame, L"When you hover Agentmaster's taskbar button, each window shows a small preview. With this on, the preview of every window that still has an unread tab \x2014 a status dot flashing, or a tab you chose Mark Unread on \x2014 gets a frame in the status flashing color (red by default), so you can see which window needs you. Alt+Tab shows the same frame. The frame goes away when you have visited every unread tab in that window.\n\nWhile a window is framed, Agentmaster draws its preview itself: a picture of the window, refreshed when you leave it, when you resize it and every 20 seconds. A minimized window keeps its last picture. Default on.");
        panel.Children().Append(_setTaskbarUnreadFrame);

        // === COMMANDS tab (COMMANDS.md §6a) ===
        // The /handover slash-command family: rename + enable/disable each command. Everything
        // here applies at the NEXT START only — the definition files under <claude-config>\commands
        // and the CommandWatch bindings are set up once at engine init (deliberately never re-bound
        // mid-run), so the status lines under the boxes read the LIVE state (the engine's
        // materialized-name markers, read fresh from disk at cog open) against the CONFIGURED one
        // and show the "after restart" staging explicitly (the PROFILE row's idiom).
        panel = commandsPanel;
        panel.Children().Append(SettingsSeparator(L"SLASH COMMANDS (the /handover family)", true)); // leading section
        {
            auto intro = Text(L"Agentmaster ships three slash commands into your global Claude commands folder (~\\.claude\\commands, or CLAUDE_CONFIG_DIR). Typed into a managed Claude session, they write a HANDOVER-*.md briefing \x2014 by default into the session's temp scratchpad, since its CONTENT is what gets injected \x2014 that Agentmaster turns into fresh successor session(s). Rename or disable them here \x2014 names, enables, and the file-match pattern apply AFTER RESTART; the successor shaping below (model \x00B7 title rewrite \x00B7 file location \x00B7 delete-after) applies to the NEXT handover right after Save. A rename/disable deletes the old definition file only when it is byte-identical to a version Agentmaster shipped; a file you edited yourself is never touched (and a disabled command's edited file keeps working as YOUR command, just unwatched).", 11, false, 0.6);
            intro.TextWrapping(TextWrapping::Wrap);
            panel.Children().Append(intro);
        }
        panel.Children().Append(SettingsSeparator(L"HAND OVER \x2192 NEW TAB(S)"));
        _setCmdHandoverEnabled = ToggleSwitch{};
        _setCmdHandoverEnabled.Header(winrt::box_value(L"Enable (successors open in new tabs)"));
        AgentSetTip(_setCmdHandoverEnabled, L"The classic handover: the command's HANDOVER-*.md file(s) each open a fresh successor session in a NEW TAB beside this one, the document injected as its first user message. Off = the command is not offered and Agentmaster ignores it. Applies after restart.");
        _setCmdHandoverEnabled.Toggled([this](const IInspectable&, const RoutedEventArgs&) { _UpdateCommandsTabStatus(); });
        panel.Children().Append(_setCmdHandoverEnabled);
        _setCmdHandoverName = TextBox{};
        _setCmdHandoverName.Header(winrt::box_value(L"Command name"));
        _setCmdHandoverName.PlaceholderText(L"handover \x2014 typed as /handover");
        AgentSetTip(_setCmdHandoverName, L"The word you type after '/' to run the new-tab handover (also the definition's file name, <name>.md). Lowercase letters, digits, '-' and '_' only \x2014 anything else is dropped. Blank falls back to \x201Chandover\x201D. Applies after restart; the old name's pristine definition file is deleted, a hand-edited one is left alone.");
        _setCmdHandoverName.TextChanged([this](const IInspectable&, const TextChangedEventArgs&) { _UpdateCommandsTabStatus(); });
        panel.Children().Append(_setCmdHandoverName);
        _setCmdHandoverStatus = Text(L"", 11, false, 0.7);
        _setCmdHandoverStatus.TextWrapping(TextWrapping::Wrap);
        panel.Children().Append(_setCmdHandoverStatus);
        // §6b: the command's SUCCESSOR MODEL — "Default" (the settings model, index 0) + the
        // launch-model picker's list. Items are (re)seeded at every _ShowSettings (the launchModels
        // box may have changed since the overlay was built); the parallel _cmdModelIds* vector maps
        // SelectedIndex -> the stored model id. Applies to the NEXT handover right after Save.
        _setCmdModelHandover = ComboBox{};
        _setCmdModelHandover.Header(winrt::box_value(L"Successor model"));
        AgentSetTip(_setCmdModelHandover, L"The model this command's successor session(s) launch with. Default keeps the Sessions tab's Model box (the shipped behavior); the other entries come from the Launch models list and add --model <id> to just the successor's launch. You can also pick per MESSAGE \x2014 start the command with a model word, \x201C/handover [fable] do a b c\x201D or \x201C/handover fable 5: \x2026\x201D (partial, case-blind, matches either the display name or the model id) \x2014 which overrides this for that one handover. Applies to the next handover \x2014 no restart needed.");
        _WireSuccessorModelCombo(_setCmdModelHandover, &_cmdModelIdsHandover);
        panel.Children().Append(_setCmdModelHandover);
        panel.Children().Append(SettingsSeparator(L"HAND OVER IN PLACE (REPLACE THIS TAB)"));
        _setCmdHandoverHereEnabled = ToggleSwitch{};
        _setCmdHandoverHereEnabled.Header(winrt::box_value(L"Enable (first successor replaces the tab)"));
        AgentSetTip(_setCmdHandoverHereEnabled, L"The in-place twin: the FIRST HANDOVER-*.md's successor RESTARTS this very tab into a fresh session (the origin conversation is archived, resumable from Sessions); additional files open beside it. Off = the command is not offered and Agentmaster ignores it. Applies after restart.");
        _setCmdHandoverHereEnabled.Toggled([this](const IInspectable&, const RoutedEventArgs&) { _UpdateCommandsTabStatus(); });
        panel.Children().Append(_setCmdHandoverHereEnabled);
        _setCmdHandoverHereName = TextBox{};
        _setCmdHandoverHereName.Header(winrt::box_value(L"Command name"));
        _setCmdHandoverHereName.PlaceholderText(L"handover-here \x2014 typed as /handover-here");
        AgentSetTip(_setCmdHandoverHereName, L"The word you type after '/' to run the in-place handover (also the definition's file name, <name>.md). Lowercase letters, digits, '-' and '_' only. Blank falls back to \x201Chandover-here\x201D; a name equal to the other command's falls back too (the two must differ). Applies after restart.");
        _setCmdHandoverHereName.TextChanged([this](const IInspectable&, const TextChangedEventArgs&) { _UpdateCommandsTabStatus(); });
        panel.Children().Append(_setCmdHandoverHereName);
        _setCmdHandoverHereStatus = Text(L"", 11, false, 0.7);
        _setCmdHandoverHereStatus.TextWrapping(TextWrapping::Wrap);
        panel.Children().Append(_setCmdHandoverHereStatus);
        _setCmdModelHandoverHere = ComboBox{};
        _setCmdModelHandoverHere.Header(winrt::box_value(L"Successor model"));
        AgentSetTip(_setCmdModelHandoverHere, L"The model the in-place successor (and any additional-file tabs) launches with. Default keeps the Sessions tab's Model box; the other entries come from the Launch models list and add --model <id> to just the successor's launch. A model word at the START of the typed command (\x201C/handover-here [fable] \x2026\x201D \x2014 partial, case-blind, display name or id) overrides this for that one handover. Applies to the next handover \x2014 no restart needed.");
        _WireSuccessorModelCombo(_setCmdModelHandoverHere, &_cmdModelIdsHandoverHere);
        panel.Children().Append(_setCmdModelHandoverHere);
        // §5b — the STANDBY member: successors open like /handover, but the briefing is TYPED
        // into each session's input box WITHOUT being submitted (one Enter away).
        panel.Children().Append(SettingsSeparator(L"HAND OVER \x2192 STANDBY (fill, don't send)"));
        _setCmdStandbyEnabled = ToggleSwitch{};
        _setCmdStandbyEnabled.Header(winrt::box_value(L"Enable (briefing pre-typed, never sent)"));
        AgentSetTip(_setCmdStandbyEnabled, L"The standby handover: each HANDOVER-*.md still opens a fresh successor session in a NEW TAB, but its document is TYPED into that session's input box WITHOUT being submitted \x2014 you review the pre-filled message and press Enter yourself. Nothing runs until you do. Off = the command is not offered and Agentmaster ignores it. Applies after restart.");
        _setCmdStandbyEnabled.Toggled([this](const IInspectable&, const RoutedEventArgs&) { _UpdateCommandsTabStatus(); });
        panel.Children().Append(_setCmdStandbyEnabled);
        _setCmdStandbyName = TextBox{};
        _setCmdStandbyName.Header(winrt::box_value(L"Command name"));
        _setCmdStandbyName.PlaceholderText(L"handover-standby \x2014 typed as /handover-standby");
        AgentSetTip(_setCmdStandbyName, L"The word you type after '/' to run the standby handover (also the definition's file name, <name>.md). Lowercase letters, digits, '-' and '_' only. Blank falls back to \x201Chandover-standby\x201D; a name equal to another command's falls back too (the three must differ). Applies after restart.");
        _setCmdStandbyName.TextChanged([this](const IInspectable&, const TextChangedEventArgs&) { _UpdateCommandsTabStatus(); });
        panel.Children().Append(_setCmdStandbyName);
        _setCmdStandbyStatus = Text(L"", 11, false, 0.7);
        _setCmdStandbyStatus.TextWrapping(TextWrapping::Wrap);
        panel.Children().Append(_setCmdStandbyStatus);
        _setCmdModelStandby = ComboBox{};
        _setCmdModelStandby.Header(winrt::box_value(L"Successor model"));
        AgentSetTip(_setCmdModelStandby, L"The model this command's standby successor session(s) launch with. Default keeps the Sessions tab's Model box; the other entries come from the Launch models list and add --model <id> to just the successor's launch. A model word at the START of the typed command (\x201C/handover-standby [fable] \x2026\x201D \x2014 partial, case-blind, display name or id) overrides this for that one handover. Applies to the next handover \x2014 no restart needed.");
        _WireSuccessorModelCombo(_setCmdModelStandby, &_cmdModelIdsStandby);
        panel.Children().Append(_setCmdModelStandby);

        // §6b SUCCESSOR SHAPING — family-wide (all three commands), built on the ONE reusable regex
        // component (RegexUtil.h): the successor-TITLE find/replace pair, the HANDOVER file-match
        // pattern, and the delete-after-hand-off toggle. The status line below the boxes calls out
        // an invalid pattern live (an invalid regex never breaks a handover — the consumers fall
        // back to the shipped behavior; the line is the honesty channel).
        panel.Children().Append(SettingsSeparator(L"SUCCESSOR SHAPING (all commands)"));
        {
            // The title rewrite: [ find (regex) | replace ] side by side (a Grid, so the pair reads
            // as one rule: successorTitle = regex_replace(originTitle, find, replace)).
            auto titleRow = Grid{};
            {
                ColumnDefinition cFind;
                cFind.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
                ColumnDefinition cGap;
                cGap.Width(GridLengthHelper::FromValueAndType(8, GridUnitType::Pixel));
                ColumnDefinition cRepl;
                cRepl.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
                titleRow.ColumnDefinitions().Append(cFind);
                titleRow.ColumnDefinitions().Append(cGap);
                titleRow.ColumnDefinitions().Append(cRepl);
            }
            _setCmdTitleFind = TextBox{};
            _setCmdTitleFind.Header(winrt::box_value(L"Successor title: find (regex)"));
            _setCmdTitleFind.PlaceholderText(L"cleared \x2014 falls back to built-in \x201C(handover)\x201D naming");
            AgentSetTip(_setCmdTitleFind, L"Rewrite successor titles with a regex applied to the ORIGIN tab's title: every match of this pattern is replaced by the text on the right ($1 backrefs work; anchor with ^/$ to match the whole title).\n\nThe box ships with Agentmaster's ACTUAL default rule, so you can see and edit it rather than guess: it optionally eats an existing \x201C (handover)\x201D / \x201C (handover 2)\x201D ending and re-adds \x201C (handover)\x201D \x2014 which is why handing over repeatedly gives (handover 2), (handover 3) instead of stacking \x201C(handover) (handover)\x201D.\n\nClearing the box, an invalid pattern, one that doesn't match a title, or a result that would be blank all fall back to the built-in naming. Titles are still made unique afterwards. Applies to the next handover.");
            _setCmdTitleFind.TextChanged([this](const IInspectable&, const TextChangedEventArgs&) { _UpdateCommandsTabStatus(); });
            Grid::SetColumn(_setCmdTitleFind, 0);
            titleRow.Children().Append(_setCmdTitleFind);
            _setCmdTitleReplace = TextBox{};
            _setCmdTitleReplace.Header(winrt::box_value(L"replace with"));
            _setCmdTitleReplace.PlaceholderText(L"e.g. $1 (next)");
            AgentSetTip(_setCmdTitleReplace, L"The replacement for every match of the find pattern \x2014 $1, $2 \x2026 insert the pattern's capture groups; an empty replacement deletes the matched part. A rewrite that would leave the title blank falls back to the default naming (a title never goes empty).");
            _setCmdTitleReplace.TextChanged([this](const IInspectable&, const TextChangedEventArgs&) { _UpdateCommandsTabStatus(); });
            Grid::SetColumn(_setCmdTitleReplace, 2);
            titleRow.Children().Append(_setCmdTitleReplace);
            panel.Children().Append(titleRow);
        }
        // §6c WHERE the briefings are written — a free-typed FOLDER with a preset drop-down beside
        // it. FOLDER-ONLY by design: the file NAME stays the HANDOVER-<topic>.md contract the rest
        // of the pipeline keys on (the match regex below, the one-successor-per-file fan-out,
        // delete-after) — only the directory moves. The value is rendered into BOTH definition
        // files on Save, so it applies to the next handover with no restart.
        {
            auto locRow = Grid{};
            {
                ColumnDefinition cBox;
                cBox.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
                ColumnDefinition cGap;
                cGap.Width(GridLengthHelper::FromValueAndType(6, GridUnitType::Pixel));
                ColumnDefinition cBtn;
                cBtn.Width(GridLengthHelper::FromValueAndType(0, GridUnitType::Auto));
                locRow.ColumnDefinitions().Append(cBox);
                locRow.ColumnDefinitions().Append(cGap);
                locRow.ColumnDefinitions().Append(cBtn);
            }
            _setCmdWritePath = TextBox{};
            _setCmdWritePath.Header(winrt::box_value(L"Handover file location (folder)"));
            _setCmdWritePath.PlaceholderText(L"scratchpad \x2014 the session's temp folder");
            AgentSetTip(_setCmdWritePath, L"The FOLDER a handover briefing is written to. The file is always named HANDOVER-<topic>.md \x2014 only the folder changes, so everything else (the file match below, one successor per file, delete-after) keeps working.\n\n\x2022 scratchpad (the default, also what a blank box means): the session's own temp scratchpad. A briefing is a transient hand-off whose CONTENT is injected into the successor anyway, so nothing lands in your repo.\n\x2022 ./ : the session's working directory (how it always used to work).\n\x2022 ./docs, ./handovers, \x2026 : a folder relative to the working directory \x2014 created if missing.\n\x2022 An absolute path (D:\\briefings) works too.\n\nSaved changes are written straight into the command definition files, so the next /handover uses the new folder \x2014 no restart. A definition file you edited by hand is never rewritten (see the line below).");
            _setCmdWritePath.TextChanged([this](const IInspectable&, const TextChangedEventArgs&) { _UpdateCommandsTabStatus(); });
            Grid::SetColumn(_setCmdWritePath, 0);
            locRow.Children().Append(_setCmdWritePath);
            _setCmdWritePathPresets = Button{};
            _setCmdWritePathPresets.Content(winrt::box_value(L"Presets \x25BE"));
            _setCmdWritePathPresets.VerticalAlignment(VerticalAlignment::Bottom);
            AgentSetTip(_setCmdWritePathPresets, L"Common locations. While \x201CScratchpad\x201D is picked, \x201C" L"Delete the handover file after a successful hand-off\x201D is DISABLED and off \x2014 a briefing in a temp folder is already out of your repo, so there is nothing to clean up, and keeping it means you can still go back and read it. Pick a real folder (./ , ./docs, \x2026) to enable deletion.");
            {
                auto flyout = MenuFlyout{};
                // { label, value } — the write-path presets. Whether a value disables delete-after
                // is resolved by CommandWritePathIsScratchpad in _UpdateCommandsTabStatus, so the
                // table doesn't need to carry an is-scratchpad flag.
                const struct
                {
                    const wchar_t* label;
                    const wchar_t* value;
                } presets[] = {
                    { L"Scratchpad (temp \x2014 recommended)", L"scratchpad" },
                    { L"Working directory (./)", L"./" },
                    { L"./docs", L"./docs" },
                    { L"./docs/handovers", L"./docs/handovers" },
                    { L"./handovers", L"./handovers" },
                };
                for (const auto& p : presets)
                {
                    auto item = MenuFlyoutItem{};
                    item.Text(p.label);
                    const std::wstring value{ p.value };
                    item.Click([this, value](const IInspectable&, const RoutedEventArgs&) {
                        if (_setCmdWritePath)
                        {
                            _setCmdWritePath.Text(winrt::hstring{ value });
                        }
                        // The delete-after toggle's enabled/off state follows the location: picking
                        // Scratchpad disables + un-checks it (a temp briefing is already outside the
                        // repo — nothing to clean up), picking a real folder re-enables it. Owned by
                        // ONE place (the sync at the top of _UpdateCommandsTabStatus), so the preset,
                        // a typed path, and the populate seeds all behave identically.
                        _UpdateCommandsTabStatus();
                    });
                    flyout.Items().Append(item);
                }
                _setCmdWritePathPresets.Flyout(flyout);
            }
            Grid::SetColumn(_setCmdWritePathPresets, 2);
            locRow.Children().Append(_setCmdWritePathPresets);
            panel.Children().Append(locRow);
        }
        _setCmdFileMatch = TextBox{};
        _setCmdFileMatch.Header(winrt::box_value(L"Handover file match (regex \x2014 applies after restart)"));
        _setCmdFileMatch.PlaceholderText(L"cleared \x2014 falls back to the built-in \x201Cname contains handover\x201D rule");
        AgentSetTip(_setCmdFileMatch, L"Which markdown files a handover COLLECTS, matched against the written file's NAME (case-insensitive regex search; anchor with ^/$ for a whole-name match, e.g. ^BRIEF-.*\\.md$).\n\nThe box ships with the ACTUAL default rule \x2014 HANDOVER\\- , i.e. the name contains \x201CHANDOVER-\x201D (the HANDOVER-<topic>.md contract the shipped definitions instruct) \x2014 so it is visible and editable. Clearing it or an invalid pattern falls back to the LOOSER built-in rule: the name merely contains \x201Chandover\x201D.\n\nCHANGING it away from the default also makes the match STRICT: the tolerance that would otherwise adopt the turn's first markdown when nothing matched is switched off, so an unrelated notes.md can't become the briefing. Applies after restart. The shipped command definitions still tell Claude to write HANDOVER-<topic>.md \x2014 pair a custom pattern with an edited definition that names files to match it.");
        _setCmdFileMatch.TextChanged([this](const IInspectable&, const TextChangedEventArgs&) { _UpdateCommandsTabStatus(); });
        panel.Children().Append(_setCmdFileMatch);
        _setCmdDeleteAfter = ToggleSwitch{};
        _setCmdDeleteAfter.Header(winrt::box_value(L"Delete the handover file after a successful hand-off"));
        AgentSetTip(_setCmdDeleteAfter, L"OFF by default \x2014 a briefing is never deleted unless you ask for it here, because it is a document you may still want to read and deleting it cannot be undone.\n\nDISABLED while the handover file location above is the Scratchpad (the default): a briefing written to a temp folder is already outside your repo and the OS reclaims it, so there is nothing to clean up. Pick a real folder to enable this.\n\nTurned ON (for a real folder): once a HANDOVER-*.md's successor session is created AND has actually started, and its briefing is secured (delivered on the launch commandline, or parked durably on the successor's queue for the paste injection), the file itself is deleted \x2014 no more HANDOVER-*.md litter in your repos. A file whose successor got only a POINTER to it is never deleted (the successor must read it), a failed spawn leaves its file, and a successor that dies before starting leaves its file. Applies to the next handover.");
        _setCmdDeleteAfter.Toggled([this](const IInspectable&, const RoutedEventArgs&) { _UpdateCommandsTabStatus(); });
        panel.Children().Append(_setCmdDeleteAfter);
        _setCmdDeleteDeadline = TextBox{};
        _setCmdDeleteDeadline.Header(winrt::box_value(L"\x2026 waiting up to this many minutes for the successor to start"));
        _setCmdDeleteDeadline.PlaceholderText(L"1440 \x2014 24 hours");
        AgentSetTip(_setCmdDeleteDeadline, L"How long the delete WAITS for the successor session to actually start before giving up and KEEPING the file. It does not delay anything: a successor that comes straight up has its briefing deleted immediately.\n\nIt matters because a successor opened in a background tab starts LAZILY \x2014 its claude.exe only launches when you first visit the tab, which can be hours later. The default 1440 minutes (24 hours) means the briefing is cleaned up whenever you get around to opening it; a successor you never open keeps its file forever.\n\nA typed 0 = don't wait at all (delete only if the successor is already up); a BLANK box restores the 1440 default. Capped at 30 days.\n\nThe wait spans a single run: if Agentmaster is closed while a successor is still un-started, its briefing is KEPT (never swept on the next launch).");
        _setCmdDeleteDeadline.TextChanged([this](const IInspectable&, const TextChangedEventArgs&) { _UpdateCommandsTabStatus(); });
        panel.Children().Append(_setCmdDeleteDeadline);
        _setCmdShapingStatus = Text(L"", 11, false, 0.7);
        _setCmdShapingStatus.TextWrapping(TextWrapping::Wrap);
        panel.Children().Append(_setCmdShapingStatus);

        // §6c THE DEFINITION FILES themselves — the honesty line + the escape hatch. Everything on
        // this tab is delivered by writing <claude-config>\commands\<name>.md, and Agentmaster
        // NEVER overwrites a definition it doesn't recognize (a hand edit sticks forever). That is
        // right, but it means an edited file silently ignores the settings above — so we SAY what
        // each file is, and offer one confirmed overwrite back to the shipped text.
        panel.Children().Append(SettingsSeparator(L"COMMAND DEFINITION FILES"));
        _setCmdDefState = Text(L"", 11, false, 0.7);
        _setCmdDefState.TextWrapping(TextWrapping::Wrap);
        panel.Children().Append(_setCmdDefState);
        _setCmdReinstallBtn = Button{};
        _setCmdReinstallBtn.Content(winrt::box_value(L"Reinstall definition files\x2026"));
        _setCmdReinstallBtn.Margin(Thickness{ 0, 6, 0, 0 });
        AgentSetTip(_setCmdReinstallBtn, L"Overwrite handover.md, handover-here.md and handover-standby.md in your Claude commands folder with Agentmaster's shipped text, rendered with the names and file location configured here \x2014 whatever is in them now. This is the only action that overwrites a definition you edited yourself; normally an edited file is left alone forever (which is why an edited one stops following these settings). Your edits are NOT recoverable afterwards.");
        _setCmdReinstallBtn.Click([this](const IInspectable&, const RoutedEventArgs&) {
            _Confirm(L"Reinstall the handover command definitions?",
                     L"handover.md, handover-here.md and handover-standby.md in your Claude commands folder will be REPLACED with Agentmaster's shipped instructions, using the command names and handover file location configured here. Any edits you made to those files are lost.",
                     L"Reinstall",
                     [this]() {
                         try
                         {
                             // Freshest disk (the engine owns the materialized-name markers this
                             // acts on), with the location as currently TYPED — so a Reinstall
                             // right after changing the box writes the folder the user can see.
                             auto s = ::Agentmaster::LoadAppSettings();
                             if (_setCmdWritePath)
                             {
                                 s.commandHandoverWritePath = ::Agentmaster::NormalizeCommandWritePath(std::wstring{ _setCmdWritePath.Text() });
                             }
                             const auto [ho, hh, hs] = ::Agentmaster::ReinstallHandoverCommandFiles(s);
                             ::Agentmaster::LogNav(L"commands reinstall-definitions handover=" + std::wstring{ ho.empty() ? L"(none)" : L"ok" } +
                                                   L" here=" + std::wstring{ hh.empty() ? L"(none)" : L"ok" } +
                                                   L" standby=" + std::wstring{ hs.empty() ? L"(none)" : L"ok" });
                             _RefreshCommandDefinitionState();
                             _UpdateCommandsTabStatus();
                         }
                         catch (...)
                         {
                             ::Agentmaster::AgentLogCaughtException(L"_ReinstallHandoverDefinitions");
                         }
                     });
        });
        panel.Children().Append(_setCmdReinstallBtn);

        // === TABS & OVERLAY tab ===
        panel = tabsPanel;
        // TABS — close affordances on the terminal tab strip (GLOBAL across windows, applied live
        // on Save via TerminalPage::_updateAllTabCloseButtons + the cross-window broadcast).
        panel.Children().Append(SettingsSeparator(L"TAB STRIP", true)); // leading section (the tab itself is "Tabs & Overlay")
        _setShowTabCloseButton = ToggleSwitch{};
        _setShowTabCloseButton.Header(winrt::box_value(L"Show close (\x00D7) button on tabs"));
        AgentSetTip(_setShowTabCloseButton, L"When off, the close (\x00D7) button is hidden on every tab (you can still close with the tab's right-click menu, the middle-mouse button below, or Ctrl+Shift+W). Default on.");
        panel.Children().Append(_setShowTabCloseButton);
        _setCloseTabOnMiddleClick = ToggleSwitch{};
        _setCloseTabOnMiddleClick.Header(winrt::box_value(L"Close tab with middle-mouse click"));
        AgentSetTip(_setCloseTabOnMiddleClick, L"When off, middle-clicking a tab no longer closes it \x2014 handy if you keep closing tabs by accident. Default on.");
        panel.Children().Append(_setCloseTabOnMiddleClick);
        // (The "Always display Home button" toggle that sat here is retired: the Agent Manager is no longer
        // a tab — the tab strip's Home button is the only way to open it, so it is always shown. Its
        // AppSettings key still round-trips through settings.json; nothing reads it.)
        // TABS: show the profile ICON on tabs (the leftmost glyph, before the status dot + title).
        // GLOBAL (AppSettings::showTabIcon); applied live on Save via TerminalPage::_UpdateAllTabIcons +
        // the cross-window broadcast. DEFAULT OFF — this app hides tab icons by default so the strip
        // reads on the status dot + title; off forces IconStyle::Hidden so the icon takes no space.
        _setShowTabIcon = ToggleSwitch{};
        _setShowTabIcon.Header(winrt::box_value(L"Show icons on tabs"));
        AgentSetTip(_setShowTabIcon, L"Show the profile icon at the left of each tab (before the status dot and title). When off (the default), the icon is hidden entirely and takes no space \x2014 the tab reads on its status dot + title. Default off.");
        panel.Children().Append(_setShowTabIcon);
        // TAB STRIP: AUTO-HIDE the tab row (TAB_STRIP.md "Auto-hiding the tab row"; AppSettings::autoHideTabRow, GLOBAL, default
        // OFF). The user's request of 2026-11-15: "Add a new configuration in settings too, default false. synced to the V menu
        // item". INSTANT-APPLY like the update opt-ins: a flip goes straight to the page's one writer (_tabRowAutoHideHandler ->
        // TerminalPage::_SetTabRowAutoHide), which saves, applies and broadcasts it — the strip's ▾ menu item calls the same
        // writer, so the two can never disagree, and this form's Save never writes the field (both Save preserve blocks keep
        // it from disk). The switch re-seeds from DISK at every cog open, and SyncTabRowAutoHideSwitch moves it while the cog
        // is open (a flip from the ▾ menu, a broadcast), each behind _seedingAutoHideTabRow so a programmatic IsOn never
        // re-fires the handler.
        _setAutoHideTabRow = ToggleSwitch{};
        _setAutoHideTabRow.Header(winrt::box_value(L"Auto-hide the tab row"));
        AgentSetAutomationId(_setAutoHideTabRow, L"am.settings.autoHideTabRow");
        AgentSetTip(_setAutoHideTabRow, L"Hide the window's top row \x2014 the tabs, Home, + and \x25BE, and the minimize / maximize / close buttons \x2014 like the Windows taskbar's auto-hide. Rest the pointer at the window's top edge and it slides out over the terminal, which never resizes; it slides away 0.6 s after the pointer leaves it. Above the open side panel the edge does nothing, so the panel's header stays reachable. It stays while a menu from it is open and while the Agent Manager page is shown; Ctrl+Tab, Ctrl+Shift+Tab and Ctrl+Alt+1\x2026" L"9 show it for a moment. The same switch as the \x25BE menu's \x201C" L"Auto-hide the tab row\x201D. Needs Windows Terminal's tabs in the title bar (its default). Applies at once in every window \x2014 no Save needed. Default off.");
        _setAutoHideTabRow.Toggled([this](const IInspectable&, const RoutedEventArgs&) {
            if (_seedingAutoHideTabRow)
            {
                return; // a seed or a sync, not a user flip
            }
            // Guarded: this runs straight off a XAML event, where an escape would fail-fast the app over a settings write. A
            // failed flip is logged and harmless: the switch re-seeds from disk at the next cog open.
            try
            {
                const bool on = _setAutoHideTabRow.IsOn();
                _appSettings.autoHideTabRow = on;
                if (_tabRowAutoHideHandler)
                {
                    _tabRowAutoHideHandler(on);
                }
                else
                {
                    ::Agentmaster::LogNav(L"tab row auto-hide switch flipped with no handler wired (nothing saved)");
                }
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"cog: the Auto-hide the tab row switch");
            }
        });
        panel.Children().Append(_setAutoHideTabRow);

        // Agentmaster (tab sizing): the TAB SIZE section — how wide and tall every tab is and how its title
        // reads (AppSettings::tabWidthMode / tabMinWidth / tabMaxWidth / tabTitleFontSize /
        // tabTitleFontWeight / tabMinHeight). GLOBAL across windows; Save applies it live in every window
        // (TerminalPage::_ApplyTabSizingSettings). Sliders rather than number boxes so the allowed range is
        // visible at a glance; each slider's Header carries its live value (_UpdateTabSizeHeaders, the
        // Tag-opacity slider's idiom). The defaults reproduce the strip as it was before these settings
        // existed: Terminal's own width mode, 130..240 px wide, a 12 / Normal title, 32 px tall.
        panel.Children().Append(SettingsSeparator(L"TAB SIZE"));
        _setTabWidthMode = ComboBox{};
        _setTabWidthMode.Header(winrt::box_value(L"Tab width"));
        _setTabWidthMode.Items().Append(winrt::box_value(L"Windows Terminal setting (default)")); // index 0 == TabStripWidthMode::Terminal
        _setTabWidthMode.Items().Append(winrt::box_value(L"Equal width")); // index 1 == TabStripWidthMode::Equal
        _setTabWidthMode.Items().Append(winrt::box_value(L"Fit to title")); // index 2 == TabStripWidthMode::TitleLength
        _setTabWidthMode.Items().Append(winrt::box_value(L"Compact")); // index 3 == TabStripWidthMode::Compact
        AgentSetTip(_setTabWidthMode, L"How the tab strip sizes its tabs.\n\x2022 Windows Terminal setting (default): whatever Terminal's own \x201CTab width mode\x201D says (its Settings \x2192 Appearance page, or tabWidthMode in Terminal's settings.json) \x2014 Equal width unless you changed it there.\n\x2022 Equal width: every tab the same width. Tabs share the strip, shrinking toward the minimum below as you open more; past that the strip scrolls instead. A strip with only a few tabs stops widening them at the maximum. A long title does not make its tab wider \x2014 it ends in \x201C\x2026\x201D; while you rename the selected tab, it widens to the maximum.\n\x2022 Fit to title: each tab as wide as its title, kept between the minimum and the maximum (a longer title ends in \x201C\x2026\x201D \x2014 hover the tab for all of it). Pick this to let a long title widen its tab.\n\x2022 Compact: the tabs you are not on shrink to just their icon (turn on \x201CShow icons on tabs\x201D, or they show only their color); the selected tab shows its title, up to the maximum.\nApplies to every window when you press Save.");
        // Compact ignores the minimum (it would stop unselected tabs shrinking), so grey that slider out
        // while Compact is picked — the _setInferGitRoot enable-by-mode idiom.
        _setTabWidthMode.SelectionChanged([this](const IInspectable&, const SelectionChangedEventArgs&) { _SyncTabMinWidthEnabled(); });
        panel.Children().Append(_setTabWidthMode);

        // The four sliders share one shape: integer steps over a fixed band (the same ::Agentmaster::kTab*
        // bands the Persistence load and the Save clamp to, so the slider can't offer a value the load would
        // rewrite), seeded with the shipped default until _ShowSettings seeds the real value.
        const auto makeTabSizeSlider = [&panel](Slider& slot, uint32_t minimum, uint32_t maximum, uint32_t initial, const wchar_t* tip) {
            slot = Slider{};
            slot.Minimum(static_cast<double>(minimum));
            slot.Maximum(static_cast<double>(maximum));
            slot.StepFrequency(1);
            slot.Value(static_cast<double>(initial));
            AgentSetTip(slot, winrt::hstring{ tip });
            panel.Children().Append(slot);
        };
        makeTabSizeSlider(_setTabMinWidth, ::Agentmaster::kTabWidthBandMin, ::Agentmaster::kTabWidthBandMax, ::Agentmaster::kDefaultTabMinWidth, L"The narrowest a tab may get. In Equal width, tabs shrink toward this as you open more, then the strip scrolls instead of squeezing them further. In Fit to title, a short title still gets at least this much room. Not used in Compact. Default 130 px.\n\nIt can never pass the maximum \x2014 dragging it past pushes the maximum along.");
        makeTabSizeSlider(_setTabMaxWidth, ::Agentmaster::kTabWidthBandMin, ::Agentmaster::kTabWidthBandMax, ::Agentmaster::kDefaultTabMaxWidth, L"The widest a tab may get. In Equal width, a strip with only a few tabs stops widening them at this size instead of stretching them across the window, and the selected tab widens to it while you rename it. In Fit to title and Compact, a tab grows with its title up to this width, and a longer title ends in \x201C\x2026\x201D (hover the tab for the whole title). Default 240 px.\n\nIt can never drop below the minimum \x2014 dragging it under pushes the minimum along.");
        // Tab title fit: one dim line, right under the two width sliders, that says what they do in the mode the
        // combo shows NOW — Equal width's "every tab the same share; a long title ends in an ellipsis" read as a
        // bug ("the tab stays at the minimum") when it lived only in the tooltips. Re-rendered by
        // _UpdateTabWidthHint (via _SyncTabMinWidthEnabled) on every combo change, the seed and the Reset link.
        _setTabWidthHint = Text(L"", 11, false, 0.7);
        _setTabWidthHint.TextWrapping(TextWrapping::Wrap);
        _setTabWidthHint.Margin(Thickness{ 0, -2, 0, 4 });
        panel.Children().Append(_setTabWidthHint);
        makeTabSizeSlider(_setTabTitleFontSize, ::Agentmaster::kTabTitleFontSizeBandMin, ::Agentmaster::kTabTitleFontSizeBandMax, ::Agentmaster::kDefaultTabTitleFontSize, L"How big the tab titles are, 8 to 28. Default 12. The rename box uses the same size, so what you type reads the way it will look. A bigger title makes the tabs taller; the status dot and the other tab icons keep their size.");
        _setTabTitleFontWeight = ComboBox{};
        _setTabTitleFontWeight.Header(winrt::box_value(L"Title font weight"));
        _setTabTitleFontWeight.Items().Append(winrt::box_value(L"Normal (default)")); // index 0 == TabTitleFontWeight::Normal
        _setTabTitleFontWeight.Items().Append(winrt::box_value(L"SemiBold")); // index 1 == TabTitleFontWeight::SemiBold
        _setTabTitleFontWeight.Items().Append(winrt::box_value(L"Bold")); // index 2 == TabTitleFontWeight::Bold
        AgentSetTip(_setTabTitleFontWeight, L"How heavy the tab titles are: Normal (the default), SemiBold, or Bold. The rename box keeps a normal weight, so the caret stays easy to place.");
        panel.Children().Append(_setTabTitleFontWeight);
        makeTabSizeSlider(_setTabMinHeight, ::Agentmaster::kTabMinHeightBandMin, ::Agentmaster::kTabMinHeightBandMax, ::Agentmaster::kDefaultTabMinHeight, L"The shortest a tab may get, 20 to 120 px \x2014 raise it for a taller, roomier tab strip. Default 32 px. A tab is never shorter than what it holds (the status dot, the title, the close button), so values below about 30 px change nothing; a bigger title font grows the tabs on its own.");
        // The width pair can't cross: a slider dragged past its twin pushes the twin along (the guard keeps
        // that push from bouncing back through the twin's own handler). Every slider refreshes the Headers.
        _setTabMinWidth.ValueChanged([this](const IInspectable&, const Primitives::RangeBaseValueChangedEventArgs&) {
            _UpdateTabSizeHeaders();
            if (_tabSizeSyncing || !_setTabMinWidth || !_setTabMaxWidth)
            {
                return;
            }
            if (_setTabMinWidth.Value() > _setTabMaxWidth.Value())
            {
                _tabSizeSyncing = true;
                _setTabMaxWidth.Value(_setTabMinWidth.Value());
                _tabSizeSyncing = false;
            }
        });
        _setTabMaxWidth.ValueChanged([this](const IInspectable&, const Primitives::RangeBaseValueChangedEventArgs&) {
            _UpdateTabSizeHeaders();
            if (_tabSizeSyncing || !_setTabMinWidth || !_setTabMaxWidth)
            {
                return;
            }
            if (_setTabMaxWidth.Value() < _setTabMinWidth.Value())
            {
                _tabSizeSyncing = true;
                _setTabMinWidth.Value(_setTabMaxWidth.Value());
                _tabSizeSyncing = false;
            }
        });
        _setTabTitleFontSize.ValueChanged([this](const IInspectable&, const Primitives::RangeBaseValueChangedEventArgs&) { _UpdateTabSizeHeaders(); });
        _setTabMinHeight.ValueChanged([this](const IInspectable&, const Primitives::RangeBaseValueChangedEventArgs&) { _UpdateTabSizeHeaders(); });
        {
            // Back to the shipped defaults — the six TAB SIZE controls only (the footer's per-tab Reset would
            // reset the whole Tabs & Overlay tab). Read from a default-constructed AppSettings so there is ONE
            // source of truth. Form only: Save commits it, Cancel discards it — hence no confirm.
            auto reset = HyperlinkButton{};
            reset.Content(winrt::box_value(L"Reset tab size to defaults"));
            reset.Padding(Thickness{ 4, 2, 4, 2 });
            reset.FontSize(12);
            AgentSetTip(reset, L"Put the six TAB SIZE settings above back to their defaults \x2014 Windows Terminal setting, 130\x2013" L"240 px wide, a 12 / Normal title, 32 px tall. Nothing is written until you press Save; Cancel discards it.");
            reset.Click([this](const IInspectable&, const RoutedEventArgs&) {
                const ::Agentmaster::AppSettings d{};
                if (_setTabWidthMode)
                {
                    _setTabWidthMode.SelectedIndex(0); // TabStripWidthMode::Terminal (the default)
                }
                // Both widths under the guard: the defaults are already ordered, and a push-along on the
                // FIRST write (e.g. min back to 130 while max still reads 100) would just be overwritten.
                _tabSizeSyncing = true;
                if (_setTabMinWidth)
                {
                    _setTabMinWidth.Value(static_cast<double>(d.tabMinWidth));
                }
                if (_setTabMaxWidth)
                {
                    _setTabMaxWidth.Value(static_cast<double>(d.tabMaxWidth));
                }
                _tabSizeSyncing = false;
                if (_setTabTitleFontSize)
                {
                    _setTabTitleFontSize.Value(static_cast<double>(d.tabTitleFontSize));
                }
                if (_setTabTitleFontWeight)
                {
                    _setTabTitleFontWeight.SelectedIndex(0); // TabTitleFontWeight::Normal
                }
                if (_setTabMinHeight)
                {
                    _setTabMinHeight.Value(static_cast<double>(d.tabMinHeight));
                }
                // Explicit: never depend on a programmatic write raising the change events.
                _UpdateTabSizeHeaders();
                _SyncTabMinWidthEnabled();
                ::Agentmaster::LogNav(L"settings-reset tab-size (form only \x2014 Save commits, Cancel discards)");
            });
            panel.Children().Append(reset);
        }
        _UpdateTabSizeHeaders(); // initial Headers (the shipped defaults until _ShowSettings seeds the real values)
        _SyncTabMinWidthEnabled();
        // Tab title naming (Agentmaster): HOW an untitled session's default tab title derives from
        // its working directory — the technique dropdown + a case dropdown + a whitespace->'_'
        // toggle, with a LIVE example preview beneath (made-up paths run through the REAL
        // DeriveSessionTitle with the CURRENT control state, re-rendered on every change). GLOBAL
        // (AppSettings::tabTitleNaming / tabTitleCase / tabTitleSpacesToUnderscores); applied at the
        // NEXT launch/adopt of an untitled session — existing and renamed titles never re-derive
        // (Rule #11).
        panel.Children().Append(SettingsSeparator(L"TAB TITLES"));
        // How the tab/session rename box commits via the keyboard (moved here from the Behavior tab —
        // renaming is a tab interaction, so this is where it is looked for). Clicking away (focus loss)
        // ALWAYS commits; this only governs the Enter / Shift+Enter shortcut. The box is multi-line, so
        // the key that ISN'T the commit key inserts a newline. GLOBAL across windows (TabRenameCommitMode);
        // applied live on Save through the process-wide SetTabRenameCommitMode the headers read per keypress.
        _setRenameCommit = ComboBox{};
        _setRenameCommit.Header(winrt::box_value(L"Tab rename: commit with"));
        _setRenameCommit.Items().Append(winrt::box_value(L"Click away only")); // index 0 == TabRenameCommitMode::ClickAwayOnly
        _setRenameCommit.Items().Append(winrt::box_value(L"Click away + Shift+Enter")); // index 1 == ClickAwayOrShiftEnter (default)
        _setRenameCommit.Items().Append(winrt::box_value(L"Click away + Enter")); // index 2 == ClickAwayOrEnter
        AgentSetTip(_setRenameCommit, L"Which key commits a tab rename (double-click a tab, or its right-click \x2192 Rename Tab): Shift+Enter (default) or Enter. The other key inserts a line break (titles can be multi-line); clicking away always commits, and Esc cancels.");
        panel.Children().Append(_setRenameCommit);
        _setTitleNaming = ComboBox{};
        _setTitleNaming.Header(winrt::box_value(L"Tab title naming"));
        _setTitleNaming.Items().Append(winrt::box_value(L"Last word in folder name")); // index 0 == TabTitleNaming::LastWord (default)
        _setTitleNaming.Items().Append(winrt::box_value(L"Folder name as is")); // index 1 == TabTitleNaming::FolderName
        _setTitleNaming.Items().Append(winrt::box_value(L"Two folder names")); // index 2 == TabTitleNaming::TwoFolders
        _setTitleNaming.Items().Append(winrt::box_value(L"Folder name capital letters")); // index 3 == TabTitleNaming::Capitals
        _setTitleNaming.Items().Append(winrt::box_value(L"Branch name")); // index 4 == TabTitleNaming::Branch
        _setTitleNaming.Items().Append(winrt::box_value(L"Branch name / folder name")); // index 5 == TabTitleNaming::BranchFolder
        _setTitleNaming.Items().Append(winrt::box_value(L"Branch name / two folder names")); // index 6 == TabTitleNaming::BranchTwoFolders
        AgentSetTip(_setTitleNaming, L"How a new session's tab is named from its working directory (generic bin/obj/Debug/\x2026 segments are skipped first).\n\x2022 Last word in folder name (default): \x201CPotato.Tomato.SlangGang\x201D \x2192 \x201CSlangGang\x201D; a name without separators stays whole (\x201CPotatoTomato\x201D).\n\x2022 Folder name as is: the folder name unchanged.\n\x2022 Two folder names: parent/folder \x2014 \x201C" L"C:\\repos\\Potato.Tomato.SlangGang\x201D \x2192 \x201Crepos/Potato.Tomato.SlangGang\x201D.\n\x2022 Folder name capital letters: the capitals only \x2014 \x201CPotaTo.Tomato.Slang\x201D \x2192 \x201CPTTS\x201D (an all-lowercase name falls back to its word initials).\n\x2022 Branch name: the working directory's current git branch (\x201C" L"feature/issue123\x201D; a detached HEAD reads as the short commit id) \x2014 a non-git folder falls back to the folder name.\n\x2022 Branch name / folder name: \x201C" L"feature/issue123/Agentmaster\x201D.\n\x2022 Branch name / two folder names: \x201C" L"feature/issue123/source/Agentmaster\x201D.\nAny '\\' in the title is normalized to '/'. Applies when a session is launched or adopted; existing and renamed titles are kept.");
        _setTitleNaming.SelectionChanged([this](const IInspectable&, const SelectionChangedEventArgs&) { _UpdateTitleNamingPreview(); });
        panel.Children().Append(_setTitleNaming);
        _setTitleCase = ComboBox{};
        _setTitleCase.Header(winrt::box_value(L"Title case"));
        _setTitleCase.Items().Append(winrt::box_value(L"Default")); // index 0 == TabTitleCase::Default
        _setTitleCase.Items().Append(winrt::box_value(L"Lowercase")); // index 1 == TabTitleCase::Lower
        _setTitleCase.Items().Append(winrt::box_value(L"Uppercase")); // index 2 == TabTitleCase::Upper
        AgentSetTip(_setTitleCase, L"The case applied to the derived tab title \x2014 Default keeps it as derived; Lowercase / Uppercase transform the whole title.");
        _setTitleCase.SelectionChanged([this](const IInspectable&, const SelectionChangedEventArgs&) { _UpdateTitleNamingPreview(); });
        panel.Children().Append(_setTitleCase);
        _setTitleUnderscores = ToggleSwitch{};
        _setTitleUnderscores.Header(winrt::box_value(L"Spaces to underscores"));
        AgentSetTip(_setTitleUnderscores, L"Convert any whitespace in the derived tab title to '_' (\x201CPotato Tomato Slang\x201D \x2192 \x201CPotato_Tomato_Slang\x201D). Default off.");
        _setTitleUnderscores.Toggled([this](const IInspectable&, const RoutedEventArgs&) { _UpdateTitleNamingPreview(); });
        panel.Children().Append(_setTitleUnderscores);
        _titleNamingPreview = TextBlock{};
        _titleNamingPreview.FontFamily(FontFamily{ L"Consolas" });
        _titleNamingPreview.FontSize(11);
        _titleNamingPreview.Opacity(0.65);
        _titleNamingPreview.TextWrapping(TextWrapping::NoWrap);
        _titleNamingPreview.Margin(Thickness{ 0, -2, 0, 4 });
        AgentSetTitledTip(_titleNamingPreview, L"Preview", L"What these made-up working directories would name their tabs under the settings above \x2014 re-derived through the real naming code as you change them, so what you see here is what a new session gets.");
        panel.Children().Append(_titleNamingPreview);
        _UpdateTitleNamingPreview(); // initial render (nothing selected yet -> the defaults)
        // AI_TITLES.md — AI SESSION TITLES: the folder-derived name above is what a new tab opens with; with a switch on, a small
        // model renames it at the session's first real prompt, in the style of the titles the folder's other tabs carry. Two
        // switches by ORIGIN (the user's rule: on by default for Telegram, off by default for everything else) and the model.
        _setAiTitleTelegram = ToggleSwitch{};
        _setAiTitleTelegram.Header(winrt::box_value(L"AI titles for sessions started from Telegram"));
        AgentSetTip(_setAiTitleTelegram, L"A new session started from the phone (the Telegram new-thread wizard, /newsession) is named by a small model at its first real prompt: it reads that prompt and the titles of the other tabs in the same folder (the open ones first, topped up to ten with closed sessions), and names the tab in your style. A thread you named keeps your name, and a rename made before the model answers always wins. Default on.");
        panel.Children().Append(_setAiTitleTelegram);
        _setAiTitleOther = ToggleSwitch{};
        _setAiTitleOther.Header(winrt::box_value(L"AI titles for every other new session"));
        AgentSetTip(_setAiTitleOther, L"The same AI naming for sessions started at the PC (the launch bar, the + launcher, Open New Session Here, the Sessions page). Forks, resumes, handovers and any session you named are never renamed. Default off.");
        panel.Children().Append(_setAiTitleOther);
        _setAiTitleModel = ComboBox{};
        _setAiTitleModel.Header(winrt::box_value(L"AI title model"));
        _setAiTitleModel.Items().Append(winrt::box_value(L"Sonnet 5.5 (default)")); // index 0 == claude-sonnet-5-5
        _setAiTitleModel.Items().Append(winrt::box_value(L"Haiku 5.5 (faster)")); // index 1 == claude-haiku-5-5
        AgentSetTip(_setAiTitleModel, L"The model that names a new session (and answers Telegram's /retitle). Each title is one hidden Claude Code call on this PC's login (a few seconds, a few hundred tokens); the session's first prompt (its first 2,000 characters) and up to 20 titles of your other tabs are sent, as the prompt itself is anyway.");
        panel.Children().Append(_setAiTitleModel);
        // AI_TITLES.md §7a — THE INSTRUCTIONS (the user's request of 2026-12-02): each naming call's system prompt in a box of
        // its own, always shown and scrolling inside, starting on today's built-in prompt — the user's picks that day: "Two
        // boxes", "Shown, scrolls", "you must maintain today's prompts". The first-prompt naming's box first (the switches
        // above are its), then /retitle's.
        _BuildAiTitleInstructionsBox(panel, false, _setAiTitleInstructions, _setAiTitleInstructionsStatus);
        _BuildAiTitleInstructionsBox(panel, true, _setAiRetitleInstructions, _setAiRetitleInstructionsStatus);
        // FAVORITES.md §5a: which glyph marks a FAVORITE (starred) session on its live tab — Crown
        // (default, a gold crown at the status dot's NW) or Star (the status dot foregrounded on a white,
        // golden-tipped star). GLOBAL across windows; applied live on Save + cross-window broadcast.
        panel.Children().Append(SettingsSeparator(L"FAVORITES & TAGS"));
        _setFavoriteIcon = ComboBox{};
        _setFavoriteIcon.Header(winrt::box_value(L"Favorite marker"));
        _setFavoriteIcon.Items().Append(winrt::box_value(L"Crown")); // index 0 == FavoriteIcon::Crown (default)
        _setFavoriteIcon.Items().Append(winrt::box_value(L"Star")); // index 1 == FavoriteIcon::Star
        AgentSetTip(_setFavoriteIcon, L"The marker shown on a favorited (\x2605) session's live tab, over its status dot \x2014 Crown (default, a small gold crown at the dot's corner) or Star (the status dot becomes the centre of a white, golden-tipped star).");
        panel.Children().Append(_setFavoriteIcon);
        // TABS (bookmark tags): the GLOBAL cap on distinct tags (the tab context menu's "Tag" panel
        // refuses to create a NEW name past it; existing tags are never dropped by lowering it).
        // Default 20, hard ceiling 40 — ClampMaxTags is shared with the Persistence load, so a
        // hand-edited settings.json self-heals identically.
        _setMaxTags = TextBox{};
        _setMaxTags.Header(winrt::box_value(L"Max bookmark tags (global)"));
        _setMaxTags.PlaceholderText(L"20");
        AgentSetTip(_setMaxTags, L"How many distinct bookmark tags may exist across all sessions (the tab right-click \x2192 Tag panel). Blank or 0 resets to 20; capped at 40. Tags already applied are never removed by lowering this.");
        panel.Children().Append(_setMaxTags);

        // TABS (bookmark tags): the OPACITY of the tag chips in the rich tab TOOLTIP (each tag's name
        // over its colored underscore), 10..100%. GLOBAL (AppSettings::tooltipTagsOpacity); default
        // 90% (0.9). Only the tooltip's tag row honors it — the tab-strip badge ribbons + the
        // Sessions Tags column stay fully solid (they're the primary affordance). The header shows
        // the live percent; the value is read back on Save (÷100 -> 0..1, ClampTooltipTagsOpacity).
        _setTooltipTagsOpacity = Slider{};
        _setTooltipTagsOpacity.Minimum(10);
        _setTooltipTagsOpacity.Maximum(100);
        _setTooltipTagsOpacity.StepFrequency(1);
        _setTooltipTagsOpacity.Header(winrt::box_value(L"Tag opacity in tooltip \x2014 90%"));
        AgentSetTip(_setTooltipTagsOpacity, L"How solid the bookmark-tag chips look in a tab's hover tooltip \x2014 10% (faint) to 100% (fully solid). Default 90%. Affects the tooltip only; the tab's bookmark ribbons and the Sessions Tags column stay solid.");
        _setTooltipTagsOpacity.ValueChanged([this](const IInspectable&, const Primitives::RangeBaseValueChangedEventArgs&) {
            if (_setTooltipTagsOpacity)
            {
                const int pct = static_cast<int>(_setTooltipTagsOpacity.Value() + 0.5);
                _setTooltipTagsOpacity.Header(winrt::box_value(winrt::hstring{ L"Tag opacity in tooltip \x2014 " + std::to_wstring(pct) + L"%" }));
            }
        });
        panel.Children().Append(_setTooltipTagsOpacity);

        // Tab color modes: HOW managed tabs get their color — shared per working dir (the classic
        // Rule-#12 behavior, default), individual per tab, shared per the INFERRED working dir
        // (detected from the files the session reads/edits/creates), or "Remove colors" (STRIP-WIDE:
        // no tab is colored — shell tabs' colors are SUSPENDED, not voided — and "Change
        // tab color" is disabled on every tab; saved colors are kept, just not loaded). GLOBAL
        // (AppSettings::tabColorMode);
        // applied live on Save + cross-window broadcast (TerminalPage::_ReapplyManagedTabColors).
        panel.Children().Append(SettingsSeparator(L"TAB COLORS"));
        _setTabColorMode = ComboBox{};
        _setTabColorMode.Header(winrt::box_value(L"Tab coloring"));
        _setTabColorMode.Items().Append(winrt::box_value(L"Shared per working directory")); // index 0 == TabColorMode::WorkingDirectory (default)
        _setTabColorMode.Items().Append(winrt::box_value(L"Individual per tab")); // index 1 == TabColorMode::Individual
        _setTabColorMode.Items().Append(winrt::box_value(L"Inferred working directory")); // index 2 == TabColorMode::InferredWorkingDirectory
        _setTabColorMode.Items().Append(winrt::box_value(L"Remove colors")); // index 3 == TabColorMode::NoColor
        AgentSetTip(_setTabColorMode, L"How session tabs are colored.\n\x2022 Shared per working directory (default): every tab launched in a folder wears that folder's permanent color; picking a color recolors the whole folder.\n\x2022 Individual per tab: each session gets its own color (kept across close/reopen); picking a color changes only that tab.\n\x2022 Inferred working directory: like shared-per-directory, but keyed by where the session ACTUALLY works rather than where it was started. Every file it touches votes; the votes group into work areas \x2014 a git repository, or a top-level folder outside one \x2014 and the area with the most votes wins (a repo answers as the repo root, never deeper). Re-checked as the session works, so one that settles into another tree takes that tree's color. Scratch files under your temp folder never vote.\n\x2022 Remove colors: NO tab is colored \x2014 session tabs and shell tabs (e.g. a PowerShell tab that kept a color) alike \x2014 and \x201C" L"Change tab color\x201D is disabled on every tab. Nothing is deleted: folder/session colors and a shell tab's own color are kept (just not shown) \x2014 switch back to any other mode and they return exactly as they were.\n\nOne exception, in every mode: a session launched straight in your home folder infers anyway \x2014 a bare \x201C" L"claude\x201D with no cd almost never works there, so its color follows the files it touches instead.");
        panel.Children().Append(_setTabColorMode);
        // Tab color modes — "Use .git folder to infer" (AppSettings::inferGitRoot, default ON): the
        // inferred working dir SNAPS to the enclosing git repository root (the folder holding .git —
        // a worktree's .git FILE counts, nearest wins), so an in-repo session infers the repo — which
        // normally equals its launch cwd, keeping the inferred mode's colors in step with
        // shared-per-directory. Off: the plain deepest-majority folder of the touched files. Only
        // meaningful in the Inferred mode, so it's enabled only while that mode is selected.
        _setInferGitRoot = ToggleSwitch{};
        _setInferGitRoot.Header(winrt::box_value(L"Use .git folder to infer"));
        AgentSetTip(_setInferGitRoot, L"When inferring the working directory, let a git repository be the answer: files are grouped by the repo enclosing them (the nearest folder holding .git \x2014 a worktree counts as its own), and if that repo is where most of a session's work lands, its ROOT is the inferred directory \x2014 never a folder inside it, since the repo is one working area. That is what keeps an in-repo session the same color it has under \x201Cshared per working directory\x201D, so the two modes only ever disagree when a session genuinely works outside its own repo.\n\nWhen off, files group by their top-level folder instead, and the pick walks down only as long as one child holds more than half of its parent's files \x2014 so a 60/40 split between two subfolders stays on the folder above them.\n\nDefault on; only applies while \x201CTab coloring\x201D is \x201CInferred working directory\x201D.");
        _setInferGitRoot.IsEnabled(false); // enabled by the combo handler / the seed when Inferred is selected
        _setTabColorMode.SelectionChanged([this](const IInspectable&, const SelectionChangedEventArgs&) {
            if (_setInferGitRoot && _setTabColorMode)
            {
                _setInferGitRoot.IsEnabled(_setTabColorMode.SelectedIndex() == 2); // 2 == InferredWorkingDirectory
            }
        });
        panel.Children().Append(_setInferGitRoot);

        // TABS: the "status flashing color" — color (and OPACITY) of the unread FLASH RING that pulses
        // around a managed session's tab status dot when it leaves Running for a needs-you state on an
        // unvisited tab (and the manual "Mark Unread" ring). To keep the cog SHORT, this is a COMPACT
        // swatch button (a preview of the current color) that opens the muxc::ColorPicker in a FLYOUT —
        // the full picker is huge inline, so it only appears on demand (the Windows Terminal tab-color
        // idiom). The picker's ALPHA slider IS the OPACITY control (one control sets hue + opacity).
        // GLOBAL (AppSettings::flashRingColor, "#AARRGGBB"); applied live on Save + cross-window
        // broadcast (TerminalPage::_RefreshFlashRingBrush). Default red at 80% opacity (#CCFF0000).
        panel.Children().Append(SettingsSeparator(L"STATUS & OVERLAY"));
        {
            auto row = StackPanel{};
            row.Orientation(Orientation::Horizontal);
            row.Spacing(10);
            row.VerticalAlignment(VerticalAlignment::Center);

            auto label = Text(L"Status flashing color", 13, false, 0.9);
            label.VerticalAlignment(VerticalAlignment::Center);
            row.Children().Append(label);

            // The swatch preview — shows the current color (its opacity blends over the dark card); a
            // thin light border keeps a fully-transparent pick visible as an outlined box.
            _flashRingSwatch = Border{};
            _flashRingSwatch.Width(36);
            _flashRingSwatch.Height(18);
            _flashRingSwatch.CornerRadius(CornerRadius{ 3, 3, 3, 3 });
            _flashRingSwatch.BorderThickness(Thickness{ 1, 1, 1, 1 });
            _flashRingSwatch.BorderBrush(SolidColorBrush{ ColorHelper::FromArgb(0x90, 0xFF, 0xFF, 0xFF) });
            _flashRingSwatch.Background(SolidColorBrush{ ColorHelper::FromArgb(0xCC, 0xFF, 0x00, 0x00) });

            // The picker lives INSIDE the flyout (built once, opened on demand). Reading its Color() at
            // Save works whether or not the flyout was ever opened.
            _setFlashRingPicker = winrt::Microsoft::UI::Xaml::Controls::ColorPicker{};
            _setFlashRingPicker.IsAlphaEnabled(true); // the OPACITY slider + alpha in the chosen Color (the "add opacity" ask)
            _setFlashRingPicker.IsMoreButtonVisible(true); // tuck the RGB / HSV / Hex / Alpha text inputs behind a "More" expander
            _setFlashRingPicker.IsHexInputVisible(true);
            _setFlashRingPicker.IsAlphaTextInputVisible(true);
            _setFlashRingPicker.IsColorChannelTextInputVisible(true);
            _setFlashRingPicker.Color(ColorHelper::FromArgb(0xCC, 0xFF, 0x00, 0x00)); // seed pass (_ShowSettings) sets the real saved color
            // Live-preview the swatch as the user drags the picker.
            _setFlashRingPicker.ColorChanged([this](auto&&, const winrt::Microsoft::UI::Xaml::Controls::ColorChangedEventArgs& e) {
                if (_flashRingSwatch)
                {
                    _flashRingSwatch.Background(SolidColorBrush{ e.NewColor() });
                }
            });

            auto pickerPanel = StackPanel{};
            pickerPanel.Spacing(8);
            pickerPanel.RequestedTheme(ElementTheme::Dark); // Agentmaster surfaces are always dark; the flyout renders in the popup root
            pickerPanel.Children().Append(_setFlashRingPicker);
            {
                // A clear way back to the default (the picker has no built-in "default") — sets the
                // picker to red at 80% opacity; Save then writes "#CCFF0000".
                auto reset = HyperlinkButton{};
                reset.Content(winrt::box_value(L"Reset to default (red)"));
                reset.Padding(Thickness{ 4, 2, 4, 2 });
                reset.FontSize(12);
                reset.Click([this](const IInspectable&, const RoutedEventArgs&) {
                    if (_setFlashRingPicker)
                    {
                        _setFlashRingPicker.Color(ColorHelper::FromArgb(0xCC, 0xFF, 0x00, 0x00));
                    }
                });
                pickerPanel.Children().Append(reset);
            }

            auto flyout = Flyout{};
            flyout.Content(pickerPanel);

            auto swatchBtn = Button{};
            swatchBtn.Padding(Thickness{ 4, 3, 4, 3 });
            swatchBtn.Content(_flashRingSwatch);
            swatchBtn.Flyout(flyout);
            // The swatch button's content is the color preview itself — nothing to derive a heading from.
            AgentSetTitledTip(swatchBtn, L"Status flashing color", L"The color of the ring that pulses around a tab's status dot when a session you weren't looking at stops running and wants you \x2014 it clears the moment you visit the tab. The picker's alpha slider is its opacity, so one control sets both. Default: red at 80%.");
            row.Children().Append(swatchBtn);

            panel.Children().Append(row);
        }

        // TABS: the unsent-draft "3 dots" color (PENDING_INPUT.md) — a LIGHT/DARK contrast PAIR. The dots
        // (shown on a tab / board card when the user has typed but not sent a message) are painted the
        // LIGHT color on a DARK tab background and the DARK color on a LIGHT one, auto-picked from the
        // session's per-directory color, so they're never invisible. Same compact swatch-button-opens-a-
        // ColorPicker-flyout idiom as the flash-ring row above (alpha slider enabled). GLOBAL
        // (AppSettings::pendingDotsLightColor / pendingDotsDarkColor); applied live (the tab dots re-read on
        // the next scan tick, board cards on the next rebuild). A local lambda builds both identical rows.
        {
            auto makeDotsColorRow = [&panel](const wchar_t* labelText,
                                             const wchar_t* tipTitle,
                                             const wchar_t* tipText,
                                             const wchar_t* resetText,
                                             Color defColor,
                                             winrt::Microsoft::UI::Xaml::Controls::ColorPicker& pickerOut,
                                             Border& swatchOut) {
                auto row = StackPanel{};
                row.Orientation(Orientation::Horizontal);
                row.Spacing(10);
                row.VerticalAlignment(VerticalAlignment::Center);

                auto label = Text(labelText, 13, false, 0.9);
                label.VerticalAlignment(VerticalAlignment::Center);
                row.Children().Append(label);

                // The swatch preview (a thin light border keeps a transparent pick visible as an outline).
                Border swatch{};
                swatch.Width(36);
                swatch.Height(18);
                swatch.CornerRadius(CornerRadius{ 3, 3, 3, 3 });
                swatch.BorderThickness(Thickness{ 1, 1, 1, 1 });
                swatch.BorderBrush(SolidColorBrush{ ColorHelper::FromArgb(0x90, 0xFF, 0xFF, 0xFF) });
                swatch.Background(SolidColorBrush{ defColor });
                swatchOut = swatch;

                // The picker lives INSIDE the flyout (built once, opened on demand); reading its Color() at
                // Save works whether or not the flyout was ever opened.
                winrt::Microsoft::UI::Xaml::Controls::ColorPicker picker{};
                picker.IsAlphaEnabled(true);
                picker.IsMoreButtonVisible(true);
                picker.IsHexInputVisible(true);
                picker.IsAlphaTextInputVisible(true);
                picker.IsColorChannelTextInputVisible(true);
                picker.Color(defColor); // the seed pass (_ShowSettings) sets the real saved color
                picker.ColorChanged([swatch](auto&&, const winrt::Microsoft::UI::Xaml::Controls::ColorChangedEventArgs& e) {
                    swatch.Background(SolidColorBrush{ e.NewColor() }); // live-preview the swatch as the user drags
                });
                pickerOut = picker;

                auto pickerPanel = StackPanel{};
                pickerPanel.Spacing(8);
                pickerPanel.RequestedTheme(ElementTheme::Dark); // Agentmaster surfaces are always dark; the flyout renders in the popup root
                pickerPanel.Children().Append(picker);
                {
                    auto reset = HyperlinkButton{};
                    reset.Content(winrt::box_value(winrt::hstring{ resetText }));
                    reset.Padding(Thickness{ 4, 2, 4, 2 });
                    reset.FontSize(12);
                    reset.Click([picker, defColor](const IInspectable&, const RoutedEventArgs&) {
                        picker.Color(defColor);
                    });
                    pickerPanel.Children().Append(reset);
                }

                auto flyout = Flyout{};
                flyout.Content(pickerPanel);

                auto swatchBtn = Button{};
                swatchBtn.Padding(Thickness{ 4, 3, 4, 3 });
                swatchBtn.Content(swatch);
                swatchBtn.Flyout(flyout);
                AgentSetTitledTip(swatchBtn, tipTitle, tipText); // the content is the color preview — nothing derives a heading
                row.Children().Append(swatchBtn);

                panel.Children().Append(row);
            };

            makeDotsColorRow(L"Pending dots (on dark tabs)",
                             L"Pending dots (on dark tabs)",
                             L"The three dots that pulse on a tab and its card when you have typed a message into a session but not sent it. This is the color used against a DARK tab background \x2014 the light half of the pair, picked automatically so the dots are never invisible. The picker's alpha slider is its opacity. Default: gold.",
                             L"Reset to default (gold)",
                             ColorHelper::FromArgb(0xFF, 0xE0, 0xA9, 0x2B),
                             _setPendingLightPicker, _pendingLightSwatch);
            makeDotsColorRow(L"Pending dots (on light tabs)",
                             L"Pending dots (on light tabs)",
                             L"The same unsent-draft dots, in the color used against a LIGHT tab background \x2014 the dark half of the pair. Which of the two a tab gets is decided by how light its own color is, so neither can vanish into it. The picker's alpha slider is its opacity. Default: deep amber.",
                             L"Reset to default (amber)",
                             ColorHelper::FromArgb(0xFF, 0x5A, 0x3E, 0x00),
                             _setPendingDarkPicker, _pendingDarkSwatch);
        }

        // TABS: "Overlay opacity" — the per-tab overlay's REST (dim, idle) and HOVER (bright, on
        // pointer-over) opacities on ONE track with TWO dots. The rail is a transparent->solid gradient
        // (left = transparent, right = solid — the requested visual); the LEFT dot is rest, the RIGHT is
        // hover, and they CAN'T CROSS (rest <= hover, enforced in the drag). Dragged with the splitter
        // idiom (CapturePointer + root-relative delta — Islands-safe). GLOBAL (AppSettings::
        // tabOverlayRestOpacity / tabOverlayHoverOpacity); applied live on Save + cross-window broadcast.
        {
            auto headerRow = StackPanel{};
            headerRow.Orientation(Orientation::Horizontal);
            headerRow.Spacing(10);
            auto oLabel = Text(L"Overlay opacity", 13, false, 0.9);
            oLabel.VerticalAlignment(VerticalAlignment::Center);
            headerRow.Children().Append(oLabel);
            _overlayOpacityLabel = Text(L"Rest 50%   \x00B7   Hover 100%", 12, false, 0.6);
            _overlayOpacityLabel.VerticalAlignment(VerticalAlignment::Center);
            headerRow.Children().Append(_overlayOpacityLabel);
            panel.Children().Append(headerRow);

            _overlayOpacityTrack = Canvas{};
            _overlayOpacityTrack.Width(kOverlayTrackW);
            _overlayOpacityTrack.Height(kOverlayTrackH);
            _overlayOpacityTrack.Margin(Thickness{ 0, 4, 0, 4 });
            _overlayOpacityTrack.HorizontalAlignment(HorizontalAlignment::Left);
            AgentSetTitledTip(_overlayOpacityTrack, L"Overlay opacity", L"How visible the badge in a terminal tab's top-right corner is. Drag the two dots: the LEFT one sets how it looks at rest (the transparent end of the rail), the RIGHT one how bright it gets when you point at it (the solid end). They can't cross, so hover is never dimmer than rest.");

            // The gradient rail (transparent left -> solid white right). Non-hit-test so only the dots
            // capture the pointer; a faint outline keeps the transparent end visible on the dark card.
            auto rail = Border{};
            rail.Width(kOverlayTrackW);
            rail.Height(8);
            rail.CornerRadius(CornerRadius{ 4, 4, 4, 4 });
            rail.IsHitTestVisible(false);
            rail.BorderThickness(Thickness{ 1, 1, 1, 1 });
            rail.BorderBrush(SolidColorBrush{ ColorHelper::FromArgb(0x30, 0xFF, 0xFF, 0xFF) });
            {
                auto grad = winrt::Windows::UI::Xaml::Media::LinearGradientBrush{};
                grad.StartPoint(winrt::Windows::Foundation::Point{ 0.0f, 0.5f });
                grad.EndPoint(winrt::Windows::Foundation::Point{ 1.0f, 0.5f });
                auto s0 = winrt::Windows::UI::Xaml::Media::GradientStop{};
                s0.Color(ColorHelper::FromArgb(0x00, 0xFF, 0xFF, 0xFF)); // transparent (left = low opacity)
                s0.Offset(0.0);
                auto s1 = winrt::Windows::UI::Xaml::Media::GradientStop{};
                s1.Color(ColorHelper::FromArgb(0xFF, 0xFF, 0xFF, 0xFF)); // solid (right = full opacity)
                s1.Offset(1.0);
                grad.GradientStops().Append(s0);
                grad.GradientStops().Append(s1);
                rail.Background(grad);
            }
            Canvas::SetLeft(rail, 0.0);
            Canvas::SetTop(rail, (kOverlayTrackH - 8.0) / 2.0);
            _overlayOpacityTrack.Children().Append(rail);

            // Build one dot. isRest picks which value it drives + the cross-constraint direction.
            const auto makeDot = [this](bool isRest) {
                winrt::Windows::UI::Xaml::Shapes::Ellipse dot{};
                dot.Width(kOverlayThumb);
                dot.Height(kOverlayThumb);
                dot.Fill(SolidColorBrush{ ColorHelper::FromArgb(0xFF, 0xFF, 0xFF, 0xFF) });
                dot.Stroke(SolidColorBrush{ ColorHelper::FromArgb(0xFF, 0x20, 0x20, 0x20) }); // dark ring -> visible on any part of the gradient
                dot.StrokeThickness(1.5);
                Canvas::SetTop(dot, (kOverlayTrackH - kOverlayThumb) / 2.0);
                // Drag (the splitter idiom): pin the track-relative X + this dot's value at press, derive
                // the new value from the delta on move, clamp to [0,1] AND to the other dot (no crossing).
                // Agentmaster (SIDE_PANEL.md §2i): measured against the dot's own TRACK, not _root — the cog
                // can be shown over the window's tab, where _root (the hidden Agent Manager page) is out of
                // the live tree, and a point relative to an element outside the pointer's tree is not one
                // the drag can trust. The track never moves during a drag, so the delta is the same.
                dot.PointerPressed([this, isRest](const IInspectable& s, const PointerRoutedEventArgs& e) {
                    if (!_overlayOpacityTrack)
                    {
                        return;
                    }
                    if (isRest)
                    {
                        _overlayDragRest = true;
                    }
                    else
                    {
                        _overlayDragHover = true;
                    }
                    _overlayDragStartX = e.GetCurrentPoint(_overlayOpacityTrack).Position().X;
                    _overlayDragStartVal = isRest ? _overlayRestVal : _overlayHoverVal;
                    if (const auto el = s.try_as<UIElement>())
                    {
                        el.CapturePointer(e.Pointer());
                    }
                    e.Handled(true);
                });
                dot.PointerMoved([this, isRest](const IInspectable&, const PointerRoutedEventArgs& e) {
                    if ((isRest && !_overlayDragRest) || (!isRest && !_overlayDragHover) || !_overlayOpacityTrack)
                    {
                        return;
                    }
                    const double cur = e.GetCurrentPoint(_overlayOpacityTrack).Position().X; // the press's reference element (above)
                    double v = _overlayDragStartVal + (cur - _overlayDragStartX) / (kOverlayTrackW - kOverlayThumb);
                    v = std::clamp(v, 0.0, 1.0);
                    if (isRest)
                    {
                        _overlayRestVal = std::min(v, _overlayHoverVal); // rest can't pass hover
                    }
                    else
                    {
                        _overlayHoverVal = std::max(v, _overlayRestVal); // hover can't drop below rest
                    }
                    _LayoutOverlayOpacitySlider();
                    e.Handled(true);
                });
                const auto endDrag = [this, isRest](const IInspectable& s, const PointerRoutedEventArgs& e) {
                    if (isRest)
                    {
                        _overlayDragRest = false;
                    }
                    else
                    {
                        _overlayDragHover = false;
                    }
                    if (const auto el = s.try_as<UIElement>())
                    {
                        el.ReleasePointerCaptures();
                    }
                    e.Handled(true);
                };
                dot.PointerReleased(endDrag);
                dot.PointerCaptureLost(endDrag);
                return dot;
            };
            _overlayRestThumb = makeDot(true);
            _overlayHoverThumb = makeDot(false);
            AgentSetTitledTip(_overlayRestThumb, L"Rest opacity", L"How visible the overlay badge is while you are not pointing at it \x2014 drag left to fade it further into the terminal. It stops at the hover dot; it can never be brighter than hover.");
            AgentSetTitledTip(_overlayHoverThumb, L"Hover opacity", L"How bright the overlay badge becomes when you point at it \x2014 drag right for more solid. It stops at the rest dot; it can never be dimmer than rest.");
            // Hover dot LAST so it sits on top + stays grabbable when the two dots coincide.
            _overlayOpacityTrack.Children().Append(_overlayRestThumb);
            _overlayOpacityTrack.Children().Append(_overlayHoverThumb);
            panel.Children().Append(_overlayOpacityTrack);
            _LayoutOverlayOpacitySlider(); // seed positions from the defaults; _ShowSettings re-seeds from AppSettings
        }

        // SIDE PANEL (SIDE_PANEL.md §2q; the user's picks of 2026-11-20 — "Both, switchable" / "Switchable in settings"): the
        // leather of the collapsed side panel's card, Cognac & Cream (the default) or Charcoal & Silver, with the card itself
        // beside the box at twice its size (the real face, repainted at every pick, so the choice is made by looking).
        // GLOBAL (AppSettings::sidePanelCardLeather); the Save sink and the cross-window broadcast re-skin every window's card
        // (TerminalPage::_SidePanelApplySettings -> its layout apply -> _SidePanelStripSkin).
        panel.Children().Append(SettingsSeparator(L"SIDE PANEL"));
        {
            auto row = StackPanel{};
            row.Orientation(Orientation::Horizontal);
            row.Spacing(16);
            _setSidePanelCard = ComboBox{};
            _setSidePanelCard.Header(winrt::box_value(L"Collapsed card"));
            _setSidePanelCard.Items().Append(winrt::box_value(L"Cognac & Cream")); // index 0 == SidePanelCardLeather::Cognac (default)
            _setSidePanelCard.Items().Append(winrt::box_value(L"Charcoal & Silver")); // index 1 == SidePanelCardLeather::Charcoal
            _setSidePanelCard.VerticalAlignment(VerticalAlignment::Center);
            AgentSetTip(_setSidePanelCard, L"The leather of the small card a collapsed side panel leaves on the terminal's edge (\x22ef \x2192 Collapse the side panel): Cognac & Cream (default, cream stitches on saddle leather) or Charcoal & Silver (silver stitches on pebbled gray, the app's own color). The card hides itself until the pointer comes near the edge (once a window's panel goes unopened for more than 5 days of use, near the card itself); a click on it expands the panel. Every window's card follows on Save.");
            // The preview follows the box at once (a pick before Save shows what Save will give).
            _setSidePanelCard.SelectionChanged([this](const IInspectable&, const SelectionChangedEventArgs&) { _UpdateSidePanelCardPreview(); });
            row.Children().Append(_setSidePanelCard);
            _setSidePanelCardPreview = Border{};
            _setSidePanelCardPreview.Width(::Agentmaster::kSidePanelCardWidth * 2.0);
            _setSidePanelCardPreview.Height(::Agentmaster::kSidePanelCardHeight * 2.0);
            _setSidePanelCardPreview.VerticalAlignment(VerticalAlignment::Center);
            row.Children().Append(_setSidePanelCardPreview);
            panel.Children().Append(row);
            _setSidePanelCard.SelectedIndex(0); // the default until _ShowSettings seeds the saved leather; its SelectionChanged paints the preview
        }

        // === ABOUT tab (continued) === — the version + UPDATES block led the About panel at the top of
        // this builder; the PROFILE row + the Uninstall button finish it here.
        panel = aboutPanel;
        // PROFILE — the per-install state folder (NOT an AppSettings field: it is the pointer
        // TO settings.json, resolved by ProfileBootstrap BEFORE any state loads, so it lives in
        // the choice file / env, never inside the profile it selects). Read-only display +
        // "Change…", which re-runs the same picker the first launch shows and applies on the
        // NEXT start (the running engine cannot re-home its state mid-run).
        panel.Children().Append(SettingsSeparator(L"PROFILE"));
        _setProfileDir = TextBlock{};
        _setProfileDir.TextWrapping(TextWrapping::Wrap);
        _setProfileDir.Opacity(0.85);
        _setProfileDir.FontSize(12);
        AgentSetTitledTip(_setProfileDir, L"Active profile folder", L"Where this install keeps everything it remembers \x2014 your sessions, these settings, the hooks, the window layouts, the logs. Release and Dev each get their own by default, which is how they coexist without touching each other's state. A change you have staged reads as current \x2192 new (after restart).");
        panel.Children().Append(_setProfileDir);
        auto changeProfile = Button{};
        changeProfile.Content(winrt::box_value(L"Change profile folder\x2026"));
        AgentSetTip(changeProfile, L"Point this install at a different profile folder \x2014 applies on the next start (the running app can't re-home its state mid-run).");
        changeProfile.Click([this](const IInspectable&, const RoutedEventArgs&) {
            // Defer off the click tick (the XAML-Islands pointer-handler rule), then run the
            // pure-Win32 picker — a Win32 modal gets its keyboard input directly in islands.
            if (_dispatcher)
            {
                _dispatcher.TryEnqueue([this]() {
                    const std::wstring active = ::Agentmaster::Profiles::ResolveProfileDir();
                    const auto pick = ::Agentmaster::Profiles::ShowProfilePicker(::GetActiveWindow(), false, active);
                    if (!pick.chosen)
                    {
                        return;
                    }
                    // Persist WHERE THIS INSTALL'S RESOLUTION READS IT BACK: a PORTABLE copy (or
                    // one steered by an exe-side profile.path pointer, which outranks the home
                    // map) writes the pointer next to the exe — the home map's shared
                    // "Unpackaged" slot was a DEAD write for portables (resolution never read
                    // it) — everything else writes its ~/.agentmaster.profiles slot. A refused
                    // write (read-only exe dir) is surfaced instead of pretending the change
                    // took: nothing durable recorded it, so nothing would apply on restart.
                    if (!::Agentmaster::Profiles::PersistProfileChoice(pick.dir))
                    {
                        const std::wstring store = ::Agentmaster::Profiles::ProfileChoiceStorePath();
                        ::Agentmaster::LogNav(L"profile-change " + active + L" -> " + pick.dir + L" FAILED to persist (store: " + store + L")");
                        // Through DialogEcho (CLI.md §2b) like every dialog we open; in the running app no caller is attached
                        // any more, so this is the plain box.
                        ::Agentmaster::DialogEcho::ShowMessageBox(::GetActiveWindow(),
                                                                  (L"The profile choice could not be saved.\n\nThis copy stores its choice at:\n\n    " + store +
                                                                   L"\n\nMake that location writable and try again.")
                                                                      .c_str(),
                                                                  L"Agentmaster",
                                                                  MB_OK | MB_ICONWARNING);
                        return;
                    }
                    // Nav audit: the user re-pointed this install at a different profile folder (the cog's
                    // "Change profile folder…"). It re-homes ALL persisted state and applies on the NEXT
                    // start (never mid-run), so the trail records the staged from -> to.
                    ::Agentmaster::LogNav(L"profile-change " + active + L" -> " + pick.dir + (pick.migrate ? std::wstring{ L" (migrate data)" } : std::wstring{}) + L" (applies on restart)");
                    if (pick.migrate)
                    {
                        ::Agentmaster::Profiles::MigrateProfileData(active, pick.dir);
                    }
                    ::Agentmaster::Profiles::SeedTerminalSettings(pick.dir);
                    if (_setProfileDir)
                    {
                        _setProfileDir.Text(winrt::hstring{ active + L"  \x2192  " + pick.dir + L" (after restart)" });
                    }
                    // Through DialogEcho (CLI.md §2b) like every dialog we open (the plain box: no caller is attached here).
                    ::Agentmaster::DialogEcho::ShowMessageBox(::GetActiveWindow(),
                                                              (L"Profile saved:\n\n    " + pick.dir + L"\n\nIt applies the next time Agentmaster starts.").c_str(),
                                                              L"Agentmaster",
                                                              MB_OK | MB_ICONINFORMATION);
                });
            }
        });
        panel.Children().Append(changeProfile);

        // DEVELOPER — the debug escape hatch (ProfileBootstrap.h IsDebugPackage). "Enable Debug Mode" is the
        // durable, in-UI twin of the --debug / AGENTMASTER_DEBUG launch flag: it makes a RELEASE install
        // answer Profiles::IsDevOrDebugPackage() true, the gate for DEBUG-ONLY features.
        // ⚠ ONE feature reads that gate: the AI search's conversation log (SESSIONS.md §9.17, since
        // 2026-11-05). Until 2026-10-09 it unlocked the whole Auto Testing / Tests Autorunner subsystem (now
        // the Prompt Queue + Prompt Queue Runner, shown and running in every build). The toggle, the flag and
        // the persisted `debugMode` key are KEPT on purpose (the user's decision): a feature that must stay
        // developer-only gates on IsDevOrDebugPackage() and is switched on from here with no new plumbing. The verdict is latched ONCE at startup
        // (Profiles::ApplyPersistedDebugMode, run by the EXE prelude and again by Engine.cpp), so a
        // change applies on the NEXT start — matching the flag's own "relaunch to persist" behaviour. On a
        // Dev build the gate is always true: _ShowSettings shows the toggle ON + disabled with a note, and
        // OnSave skips writing it (so the forced display can't persist).
        panel.Children().Append(SettingsSeparator(L"DEVELOPER"));
        _setDebugMode = ToggleSwitch{};
        _setDebugMode.Header(winrt::box_value(L"Enable Debug Mode"));
        AgentSetTip(_setDebugMode, L"Turn on features that are for developers only. Today that is the AI search's conversation log: every request of the AI search (the Sessions page, the side panel, the Telegram Search topic), the model's plan, every tool call with its whole result, the sessions it showed and its reply, written to the profile's harness\\logs folder for review (tools\\ai-search-eval\\review_log.py reads it). The lines hold your own words, so it stays off outside Debug Mode; a conversation's files older than 30 days are deleted. The Prompt Queue and the Prompt Queue Runner, which this switch used to unlock, are always available. The durable equivalent of launching with --debug (or setting the AGENTMASTER_DEBUG environment variable). Applies after you restart Agentmaster.");
        panel.Children().Append(_setDebugMode);
        _setDebugModeNote = Text(L"Applies after restart.", 11, false, 0.6);
        _setDebugModeNote.TextWrapping(TextWrapping::Wrap);
        panel.Children().Append(_setDebugModeNote);

        // "Uninstall Agentmaster…" — removes THIS install via the same embedded am-update.ps1: a
        // PACKAGED install through -Uninstall (the current package family), an INSTALLED PORTABLE copy
        // (PortableInstall.h — the per-user MSI-like install a portable's first launch makes) through
        // -UninstallPortable (files + shortcuts + right-click menu + Apps & Features + PATH). Shown for
        // either (gated in _ShowSettings); per-user, no admin, and the profile data (~/.agentmaster)
        // is kept. Confirms, then quits so the package/binaries aren't in use while removed. LAST item
        // in About — a destructive action at the foot.
        _setUninstallBtn = Button{};
        _setUninstallBtn.Content(winrt::box_value(L"Uninstall Agentmaster\x2026"));
        _setUninstallBtn.Margin(Thickness{ 0, 10, 0, 0 });
        AgentSetTip(_setUninstallBtn, L"Remove this Agentmaster install. Your data (sessions, settings, e.g. %USERPROFILE%\\.agentmaster) is kept. Agentmaster closes to finish.");
        _setUninstallBtn.Click([this](const IInspectable&, const RoutedEventArgs&) {
            const bool portableInstall = !::Agentmaster::Updater::IsPackaged() && ::Agentmaster::PortableInstall::IsInstalledPortable();
            // The all-users install (or a portable folder this account cannot write): its uninstall needs
            // administrator rights, so the elevated uninstaller runs it (a UAC prompt) and every user's
            // own profile data stays (PortableInstall.h LaunchMachineUninstaller).
            const bool machineInstall = !::Agentmaster::Updater::IsPackaged() && !portableInstall && ::Agentmaster::PortableInstall::IsMachineInstall();
            _Confirm(L"Uninstall Agentmaster?",
                     machineInstall ?
                         L"This removes Agentmaster for ALL users of this PC: its files, the shortcuts, the \x201COpen in Agentmaster\x201D right-click entry, the Apps & Features entry and the PATH entry. It needs administrator rights (a Windows prompt appears). Every user's own data (sessions, settings, e.g. %USERPROFILE%\\.agentmaster) is kept. Agentmaster will close to finish uninstalling." :
                     portableInstall ?
                         L"This removes the installed Agentmaster files, its desktop and Start-menu shortcuts, the \x201COpen in Agentmaster\x201D right-click entry, the Apps & Features entry and the PATH entry. Your data (sessions, settings, e.g. %USERPROFILE%\\.agentmaster) is kept. Agentmaster will close to finish uninstalling." :
                         L"This removes the installed Agentmaster package. Your data (sessions, settings, e.g. %USERPROFILE%\\.agentmaster) is kept. Agentmaster will close to finish uninstalling.",
                     L"Uninstall",
                     [this, portableInstall, machineInstall]() {
                         // Guarded: quits ONLY when the uninstaller actually launched (every launcher is
                         // no-throw and false on any failure, a declined UAC prompt included) — never close
                         // the app with nothing uninstalling, and never let a resolution hiccup crash the
                         // confirm callback.
                         try
                         {
                             const std::wstring stateDir = ::Agentmaster::Profiles::ResolveProfileDir();
                             ::Agentmaster::PortableInstall::ScriptRun machineRun;
                             const bool launched = machineInstall  ? ::Agentmaster::PortableInstall::LaunchMachineUninstaller(::Agentmaster::Profiles::detail::ExeDirPath(), &machineRun) :
                                                   portableInstall ? ::Agentmaster::PortableInstall::LaunchPortableUninstaller(::Agentmaster::Profiles::detail::ExeDirPath()) :
                                                                     ::Agentmaster::Updater::LaunchUninstaller(stateDir);
                             if (launched && _quitForUpdateHandler)
                             {
                                 _quitForUpdateHandler();
                             }
                             else if (machineInstall && !launched && !machineRun.cancelled)
                             {
                                 // Refused rights (a standard user on a PC that denies elevation) or a missing
                                 // PowerShell: say why instead of a click that seems to do nothing. A Win32
                                 // TaskDialog on its own thread - this runs inside a ContentDialog's button
                                 // handler, and XAML allows only one ContentDialog open at a time.
                                 std::wstring text = L"The uninstaller did not start. " + ::Agentmaster::PortableInstall::ScriptStartFailureText(machineRun, true) +
                                                     L"\n\nAsk an administrator to remove Agentmaster for all users.";
                                 std::thread([text = std::move(text)]() noexcept {
                                     // Through DialogEcho (CLI.md §2b) like every dialog we open (the plain box here).
                                     ::Agentmaster::DialogEcho::ShowTaskDialog(nullptr, nullptr, L"Agentmaster", L"Agentmaster was not uninstalled", text.c_str(), TDCBF_OK_BUTTON, TD_ERROR_ICON, nullptr);
                                 }).detach();
                             }
                         }
                         catch (...)
                         {
                             try
                             {
                                 ::Agentmaster::LogNav(L"uninstall launch FAILED (exception \x2014 app stays open)");
                             }
                             catch (...)
                             {
                                 // logger-failed: nothing left to report through
                             }
                         }
                     });
        });
        panel.Children().Append(_setUninstallBtn);

        // Every panel is now POPULATED — register the tabs (button + panel pairs) and slot the strip +
        // the single content scroller into `outer` between the title and the footer
        // (title -> tabs -> divider -> content -> Save/Cancel). _SwitchSettingsTab(0) below swaps the
        // Sessions panel into the scroller.
        addSettingsTab(L"Sessions", L"How new Claude sessions launch \x2014 permissions, model, environment variables, and the Launch box's directory history.", sessionsPanel);
        _presetsTabIndex = static_cast<int>(_settingsTabButtons.size());
        addSettingsTab(L"Presets", L"Named ways to start a Claude session \x2014 another provider (OpenRouter, NanoGPT, Xiaomi MiMo, RunPod, your own), its models, limits and arguments. Listed at the bottom of every Open New Session Here / Fork session menu.", presetsPanel);
        // The Prompt Queue Runner defaults tab ("Tests Autorunner" until 2026-10-09) — in EVERY build now.
        // While the runner was a dev-or-debug feature the tab was added only under the AgentmasterDev
        // package or Debug Mode, which also hid the four send-safety toggles that live on it and that
        // govern EVERY send path (draft swap, Ctrl+S stash, verified placement, restore re-fill): an
        // ordinary release ran them at their defaults with no way to change them.
        addSettingsTab(L"Prompt Queue Runner", L"Prompt Queue Runner defaults stamped onto every new session \x2014 the starting mode and its backstops \x2014 and how a sent prompt treats a draft that is already in the input box.", autorunnerPanel);
        addSettingsTab(L"Behavior", L"Interaction + session-state behavior \x2014 close confirms, cleaning up orphaned sessions, reopening several windows at start, the Waiting-for-you \x201Cunread\x201D timeout, and GPU or CPU rendering.", behaviorPanel);
        // COMMANDS is the first tab to offer a per-tab RESET: put every control back to the
        // SHIPPED DEFAULTS, read from a default-constructed AppSettings so there is ONE source of
        // truth (no hand-copied literals to drift). It touches the FORM only — Save commits it,
        // Cancel discards it — so no confirm dialog is needed. The engine-owned materialized-name
        // markers are deliberately untouched (they are disk reality, not a preference).
        addSettingsTab(L"Commands", L"The /handover slash-command family \x2014 rename or disable each command, pick the successor model, and shape the successor (title rewrite, where the briefing file is written, file match, delete-after). \x201C" L"Reset\x201D restores this tab's shipped defaults.", commandsPanel, [this]() {
            const ::Agentmaster::AppSettings d{}; // the shipped defaults, verbatim
            if (_setCmdHandoverEnabled)
            {
                _setCmdHandoverEnabled.IsOn(d.commandHandoverEnabled);
            }
            if (_setCmdHandoverName)
            {
                _setCmdHandoverName.Text(winrt::hstring{ d.commandHandoverName });
            }
            if (_setCmdHandoverHereEnabled)
            {
                _setCmdHandoverHereEnabled.IsOn(d.commandHandoverHereEnabled);
            }
            if (_setCmdHandoverHereName)
            {
                _setCmdHandoverHereName.Text(winrt::hstring{ d.commandHandoverHereName });
            }
            if (_setCmdStandbyEnabled)
            {
                _setCmdStandbyEnabled.IsOn(d.commandHandoverStandbyEnabled);
            }
            if (_setCmdStandbyName)
            {
                _setCmdStandbyName.Text(winrt::hstring{ d.commandHandoverStandbyName });
            }
            // Successor models -> "Default" (index 0 of every combo, by construction).
            if (_setCmdModelHandover && !_cmdModelIdsHandover.empty())
            {
                _setCmdModelHandover.SelectedIndex(0);
            }
            if (_setCmdModelHandoverHere && !_cmdModelIdsHandoverHere.empty())
            {
                _setCmdModelHandoverHere.SelectedIndex(0);
            }
            if (_setCmdModelStandby && !_cmdModelIdsStandby.empty())
            {
                _setCmdModelStandby.SelectedIndex(0);
            }
            if (_setCmdTitleFind)
            {
                _setCmdTitleFind.Text(winrt::hstring{ d.commandHandoverTitleFindRegex });
            }
            if (_setCmdTitleReplace)
            {
                _setCmdTitleReplace.Text(winrt::hstring{ d.commandHandoverTitleReplace });
            }
            if (_setCmdFileMatch)
            {
                _setCmdFileMatch.Text(winrt::hstring{ d.commandHandoverFileMatchRegex });
            }
            if (_setCmdDeleteAfter)
            {
                _setCmdDeleteAfter.IsOn(d.commandHandoverDeleteFileAfterLaunch);
            }
            if (_setCmdDeleteDeadline)
            {
                _setCmdDeleteDeadline.Text(winrt::hstring{ std::to_wstring(d.commandHandoverDeleteDeadlineMinutes) });
            }
            if (_setCmdWritePath)
            {
                _setCmdWritePath.Text(winrt::hstring{ d.commandHandoverWritePath }); // §6c — back to the scratchpad
            }
            _UpdateCommandsTabStatus(); // explicit: never depend on a programmatic set raising the change events
            ::Agentmaster::LogNav(L"settings-reset tab=Commands (form only \x2014 Save commits, Cancel discards)");
        });
        addSettingsTab(L"Notifications", L"Windows notifications when a session's status changes from Running to another state \x2014 which states notify, the focused-tab skip, and the sound.", notificationsPanel);
        addSettingsTab(L"Messaging", L"The fleet in Telegram \x2014 one topic per working session, the whole session in it, messages as queued prompts, a Search topic that revives old sessions. The bot token, your user id, the idle grace.", messagingPanel);
        addSettingsTab(L"Tabs & Overlay", L"The terminal tab strip + the per-tab overlay badge \x2014 close affordances, tab size (width, height, title font), the rename key and title naming, the favorite marker, tab colors, the status-flash color, overlay opacity, and the collapsed side panel's card.", tabsPanel);
        addSettingsTab(L"Claude", L"The Claude install Agentmaster drives \x2014 which native claude.exe, how long Claude keeps session history, the mods it loads into Claude tabs, and which tools count as questions.", claudePanel);
        addSettingsTab(L"About", L"Version + build, updates, the active profile folder, and uninstall.", aboutPanel);

        outer.Children().Append(tabStrip);
        // A thin divider under the strip so the active tab reads as connected to its content below.
        {
            auto sep = Border{};
            sep.Height(1);
            sep.Background(Fill(0x30, 0xFF, 0xFF, 0xFF));
            sep.Margin(Thickness{ 0, 0, 0, 2 });
            outer.Children().Append(sep);
        }
        outer.Children().Append(_settingsScroll);

        // Cancel / Save — a FIXED footer OUTSIDE the tabs (always reachable regardless of the active tab;
        // each tab scrolls on its own, so the footer never scrolls away).
        auto buttons = StackPanel{};
        buttons.Orientation(Orientation::Horizontal);
        buttons.HorizontalAlignment(HorizontalAlignment::Right);
        buttons.Spacing(8);
        buttons.Margin(Thickness{ 0, 8, 0, 0 });
        // Per-tab RESET — LEFT of Cancel, and shown ONLY while the active tab supplies a handler
        // (_settingsTabResets; today just Commands). It restores that tab's controls to the
        // shipped defaults WITHOUT touching disk: Save commits the reset, Cancel discards it —
        // which is also why it needs no confirm (and a ContentDialog over this in-content modal
        // is the XAML-Islands keypress trap anyway). _SwitchSettingsTab re-evaluates visibility.
        _settingsResetBtn = Button{};
        _settingsResetBtn.Content(winrt::box_value(L"Reset"));
        _settingsResetBtn.Visibility(Visibility::Collapsed); // _SwitchSettingsTab(0) decides on open
        AgentSetTip(_settingsResetBtn, L"Put THIS tab's settings back to Agentmaster's defaults. Nothing is written yet \x2014 press Save to keep the reset, or Cancel to discard it. Other tabs are unaffected.");
        _settingsResetBtn.Click([this](const IInspectable&, const RoutedEventArgs&) {
            // Guarded: this runs straight off a XAML event, and a reset handler touches many
            // controls — an escape here would fail-fast the app over a cosmetic action.
            try
            {
                if (_settingsActiveTab >= 0 && _settingsActiveTab < static_cast<int>(_settingsTabResets.size()))
                {
                    if (const auto& reset = _settingsTabResets[static_cast<size_t>(_settingsActiveTab)])
                    {
                        reset();
                    }
                }
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"settings tab reset");
            }
        });
        auto cancel = Button{};
        cancel.Content(winrt::box_value(L"Cancel"));
        AgentSetTip(cancel, L"Close without saving \x2014 discard any changes made here.");
        cancel.Click([this](const IInspectable&, const RoutedEventArgs&) { _HideSettings(); });
        auto save = Button{};
        save.Content(winrt::box_value(L"Save"));
        AgentSetTip(save, L"Save these settings and apply them \x2014 they persist to disk and govern future sessions (and live-apply where possible, e.g. the Claude binary and tab options).");
        save.Click([this](const IInspectable&, const RoutedEventArgs&) { _SaveSettings(); });
        buttons.Children().Append(_settingsResetBtn); // leftmost — Reset · Cancel · Save
        buttons.Children().Append(cancel);
        buttons.Children().Append(save);
        outer.Children().Append(buttons);

        card.Child(outer);

        _settingsOverlay.Children().Append(card);

        // Agentmaster (LocalTooltip, AgentLocalTooltip.h): the cog's tooltips are LOCAL — hovering
        // any control renders its description in a fixed panel OUTSIDE the card (top-left side,
        // sharing the card's top edge, growing only to the left) instead of a floating ToolTip
        // popping over the very control you're about to click. AttachScope(card) routes every
        // AgentSetTip text inside the card there (the 60+ per-control tips above are untouched)
        // and suppresses their floating twin; the anchor keeps the panel's right edge glued to
        // the card's left edge across window resizes and per-tab card-height changes. A window
        // too narrow to host the panel falls back to the classic floating tips automatically.
        _settingsLocalTip.Initialize();
        _settingsLocalTip.AttachScope(card);
        _settingsLocalTip.AnchorTopLeftOutside(_settingsOverlay, card, 12.0);

        _root.Children().Append(_settingsOverlay);

        _SwitchSettingsTab(0); // seed the strip styling + show the first tab
    }

    // Agentmaster: swap the selected tab's (already-populated) panel into the single scroller + restyle the
    // strip (the _SwitchEnvTab idiom — active = blue fill + white text, inactive = transparent + gray).
    // Setting Content detaches the previous panel cleanly (a UIElement has one parent), so nothing is ever
    // double-parented and no panel renders as an empty ContentPresenter. Index out of range is a no-op.
    void AgentManagerContent::_SwitchSettingsTab(int index)
    {
        if (index < 0 || index >= static_cast<int>(_settingsTabPanels.size()) || !_settingsScroll)
        {
            return;
        }
        _settingsActiveTab = index;
        if (index == _presetsTabIndex)
        {
            // The Global env editor (Sessions tab) may have changed since the last look: the gray text follows it.
            _RebuildPresetProviders();
            _RefreshPresetEditor();
        }
        if (_settingsTabPanels[index])
        {
            _settingsScroll.Content(_settingsTabPanels[index]); // the ContentPresenter swap
        }
        for (size_t i = 0; i < _settingsTabButtons.size(); ++i)
        {
            const auto& b = _settingsTabButtons[i];
            if (!b)
            {
                continue;
            }
            const bool active = static_cast<int>(i) == index;
            b.Background(active ? Fill(0xFF, 0x0E, 0x63, 0x9C) : Fill(0x00, 0x00, 0x00, 0x00));
            b.Foreground(active ? Fill(0xFF, 0xFF, 0xFF, 0xFF) : Fill(0xFF, 0xB0, 0xB0, 0xB0));
        }
        // The footer's per-tab "Reset" follows the ACTIVE tab: shown only where a handler was
        // registered (today Commands; every other tab passes nullptr and simply doesn't offer it).
        if (_settingsResetBtn)
        {
            const bool hasReset = index < static_cast<int>(_settingsTabResets.size()) &&
                                  static_cast<bool>(_settingsTabResets[static_cast<size_t>(index)]);
            _settingsResetBtn.Visibility(hasReset ? Visibility::Visible : Visibility::Collapsed);
        }
    }

    void AgentManagerContent::_ShowSettings()
    {
        if (!_settingsOverlay)
        {
            return;
        }
        // Agentmaster (SIDE_PANEL.md §2i "Settings over the tab"): an open on THIS page (its ⚙, ShowSettingsOverlay) shows the
        // cog here, but a cog last shown over the window's tab may still sit in the window's panel, closed: its close leaves
        // it there, because moving it out of the tree inside its own Save / Cancel Click or its dim's Tapped is the
        // tree-change-in-a-pointer-handler this code avoids. ShowSettingsOverlayIn sets the window's panel BEFORE it calls
        // here, so its own open is never pulled back. A layer already home stays where it is (no tree change at all).
        if (!_SettingsForeignHost())
        {
            try
            {
                _ReturnSettingsLayersHome();
            }
            catch (...)
            {
                // Contained: this runs straight off the ⚙ Click, where an escaped exception ends the process. The cog then
                // opens where it sits (over the window's content area: still usable, Save / Cancel close it). Rule #18.
                AgentLogCaughtException(L"_ShowSettings: bringing the cog back onto the Agent Manager page");
            }
        }
        // Populate every control from the current settings before revealing.
        if (_setSkipPermissions)
        {
            _setSkipPermissions.IsOn(_appSettings.skipPermissions);
        }
        if (_setShimSkipPermissions)
        {
            _setShimSkipPermissions.IsOn(_appSettings.shimSkipPermissions);
        }
        if (_setTrustWorkspace)
        {
            _setTrustWorkspace.IsOn(_appSettings.trustWorkspaceOnLaunch);
        }
        if (_setModel)
        {
            _setModel.Text(winrt::hstring{ _appSettings.model });
        }
        if (_setLaunchModels)
        {
            _setLaunchModels.Text(winrt::hstring{ _appSettings.launchModels });
            _RefreshLaunchModelsLex(); // explicit: a re-seed of IDENTICAL text fires no TextChanged, and the border/status must reflect THIS open's value
        }
        if (_setModelFamilies)
        {
            _setModelFamilies.Text(winrt::hstring{ _appSettings.modelFamilies });
        }
        if (_setIncludeCoAuthored)
        {
            _setIncludeCoAuthored.IsOn(_appSettings.includeCoAuthoredBy);
        }
        // ENV_VARS.md: seed both env tabs (global text + the per-directory draft from dir-env.json).
        _LoadEnvVarsArea();
        _LoadPresetsArea(); // PRESETS: a fresh draft from launch-presets.json (Cancel discards edits)
        if (_setClaudeExePath)
        {
            _setClaudeExePath.Text(winrt::hstring{ _appSettings.claudeExePath });
        }
        if (_setCleanupDays)
        {
            // ENV_VARS.md §8: reflect the LIVE value from the user's global ~/.claude/settings.json (blank if unset).
            const auto days = ::Agentmaster::GetClaudeCleanupPeriodDays();
            _setCleanupDays.Text(winrt::hstring{ days ? std::to_wstring(*days) : std::wstring{} });
        }
        if (_setClaudeDetected)
        {
            const auto& exe = ::Agentmaster::SharedEngine().claudeExePath;
            _setClaudeDetected.Text(winrt::hstring{ exe.empty() ? std::wstring{ L"Detected: none \x2014 Claude launch/fork/resume is disabled until a native claude.exe is found" } : (L"Detected: " + exe) });
        }
        if (_setPowerShell7Path)
        {
            _setPowerShell7Path.Text(winrt::hstring{ _appSettings.powerShell7Path });
        }
        RefreshPowerShell7Row();
        if (_setClaudeInstallBtn)
        {
            // Offer the one-click fix only when a native claude.exe is missing; label it for the situation.
            switch (::Agentmaster::ClaudeInstallKind())
            {
            case ::Agentmaster::ClaudeInstallState::LegacyNpm:
                _setClaudeInstallBtn.Content(winrt::box_value(L"Run claude install (migrate to native)"));
                _setClaudeInstallBtn.Visibility(Visibility::Visible);
                break;
            case ::Agentmaster::ClaudeInstallState::None:
                _setClaudeInstallBtn.Content(winrt::box_value(L"Install native (PowerShell)"));
                _setClaudeInstallBtn.Visibility(Visibility::Visible);
                break;
            default:
                _setClaudeInstallBtn.Visibility(Visibility::Collapsed);
                break;
            }
        }
        // BUNDLED_MODS.md: each switch is on unless the stored off list names its mod (without case, as the launch reads it).
        for (auto& [modName, modSwitch] : _setBundledMods)
        {
            bool off = false;
            for (const auto& name : _appSettings.bundledModsOff)
            {
                off = off || ::CompareStringOrdinal(name.c_str(), -1, modName.c_str(), -1, TRUE) == CSTR_EQUAL;
            }
            modSwitch.IsOn(!off);
        }
        _RefreshBundledModsStatus();
        if (_setQuestionTools)
        {
            // HOOKS.md "Question tools": the stored text, verbatim (the shipped default for a settings.json without the key).
            _setQuestionTools.Text(winrt::hstring{ _appSettings.questionTools });
            _RefreshQuestionToolsLex(); // explicit: a re-seed of IDENTICAL text fires no TextChanged, and the border/status must reflect THIS open's value
        }
        if (_setDefaultMode)
        {
            // Index contract (see where the combo is built): 0 == Off ("Paused"), 1 == Full ("Auto").
            _setDefaultMode.SelectedIndex(_appSettings.defaultAutorunnerMode == AutorunnerMode::Full ? 1 : 0);
        }
        if (_setMaxAutoSends)
        {
            _setMaxAutoSends.Text(winrt::hstring{ std::to_wstring(_appSettings.maxAutoSends) });
        }
        if (_setStopOnError)
        {
            _setStopOnError.IsOn(_appSettings.stopOnError);
        }
        if (_setPauseOnHuman)
        {
            _setPauseOnHuman.IsOn(_appSettings.pauseOnHumanInput);
        }
        if (_setPreserveDraft)
        {
            _setPreserveDraft.IsOn(_appSettings.preserveDraftOnSend);
        }
        if (_setDraftSwapCtrlS)
        {
            _setDraftSwapCtrlS.IsOn(_appSettings.draftSwapUseCtrlS);
        }
        if (_setVerifySend)
        {
            _setVerifySend.IsOn(_appSettings.verifySendBeforeSubmit);
        }
        if (_setRestoreDraft)
        {
            _setRestoreDraft.IsOn(_appSettings.restoreDraftOnResume);
        }
        if (_setCarryDraftOnFork)
        {
            _setCarryDraftOnFork.IsOn(_appSettings.carryDraftOnFork); // PENDING_INPUT.md §11
        }
        if (_setResumeApiErrorTurns)
        {
            _setResumeApiErrorTurns.IsOn(_appSettings.resumeApiErrorTurns); // HOOKS.md "API-error turns"
        }
        if (_setAutoRestartConnectionLost)
        {
            _setAutoRestartConnectionLost.IsOn(_appSettings.autoRestartOnConnectionLost); // HOOKS.md "Connection lost mid-response — the automatic restart"
        }
        if (_setWakeStoppedBackgroundWork)
        {
            _setWakeStoppedBackgroundWork.IsOn(_appSettings.wakeAfterStoppedBackgroundWork); // HOOKS.md "Background work a restart stopped — the wake"
        }
        if (_setSessionsAiPark)
        {
            // Shown clamped, the way every surface that arms the park reads it (a hand-edited 0 shows the 120 it means).
            _setSessionsAiPark.Text(winrt::hstring{ std::to_wstring(::Agentmaster::ClampSessionsAiParkMinutes(_appSettings.sessionsAiParkMinutes)) });
        }
        if (_setSessionDbMode)
        {
            // SESSIONS_DB.md: the four settings, clamped the way the engine reads them, and what the refresh tick
            // last did (read once, at open).
            _setSessionDbMode.SelectedIndex(static_cast<int32_t>(_appSettings.sessionDbMode));
            _setSessionDbRefresh.Text(winrt::hstring{ std::to_wstring(::Agentmaster::ClampSessionDbRefreshSeconds(_appSettings.sessionDbRefreshSeconds)) });
            _setSessionDbThreads.Text(winrt::hstring{ std::to_wstring(::Agentmaster::ClampSessionDbThreads(_appSettings.sessionDbThreads)) });
            _setSessionDbMemory.Text(winrt::hstring{ std::to_wstring(::Agentmaster::ClampSessionDbMemoryMb(_appSettings.sessionDbMemoryMb)) });
            std::wstring status = L"Off: the Sessions page reads the transcripts as before.";
            if (const auto& db = ::Agentmaster::SharedEngine().sessionDb; db && db->Mode() != ::Agentmaster::SessionDbMode::Off)
            {
                const std::wstring line = db->StatusText();
                status = std::wstring{ db->Ready() ? L"Running; it covers every session. " : L"Running; the first build is still under way. " } +
                         (line.empty() ? std::wstring{} : line);
            }
            _setSessionDbStatus.Text(winrt::hstring{ status });
        }
        if (_setConfirmKill)
        {
            _setConfirmKill.IsOn(_appSettings.confirmBeforeKill);
        }
        if (_setReapOrphans)
        {
            _setReapOrphans.IsOn(_appSettings.reapOrphanedSessions);
        }
        if (_setLowRamParkBelowMb)
        {
            // AGENT_MANAGER.md "The low-RAM park": shown clamped, as the window's check reads it; 0 (off) shows blank so the
            // placeholder explains it.
            const uint32_t below = ::Agentmaster::ClampLowRamParkBelowMb(_appSettings.lowRamParkBelowMb);
            _setLowRamParkBelowMb.Text(below == 0 ? winrt::hstring{} : winrt::hstring{ std::to_wstring(below) });
        }
        if (_setLowRamParkIdleHours)
        {
            _setLowRamParkIdleHours.Text(winrt::hstring{ std::to_wstring(::Agentmaster::ClampLowRamParkIdleHours(_appSettings.lowRamParkIdleHours)) });
        }
        if (_setIdleParkAlways)
        {
            _setIdleParkAlways.IsOn(_appSettings.idleParkAlways); // the park's "Always" mode (AGENT_MANAGER.md "The low-RAM park")
        }
        if (_setReopenWindows)
        {
            // PERSISTENCE.md §18: the items are in ReopenWindowsAtStart's order (0 ask / 1 reopen / 2 one window). A value
            // outside it (only a cast could make one: the loader maps every unknown word to Ask) shows Ask, the default.
            const auto reopen = static_cast<int32_t>(_appSettings.reopenWindowsAtStart);
            _setReopenWindows.SelectedIndex(reopen >= 0 && reopen <= 2 ? reopen : 0);
        }
        if (_setSoftwareRendering)
        {
            _setSoftwareRendering.IsOn(_appSettings.softwareRendering); // RENDERING.md
        }
        // RENDERING.md §4c ("Hidden tabs"): seed, then sync the dependents' enabled state explicitly —
        // a programmatic IsOn does not reliably raise Toggled (the _setInferGitRoot seeding rule).
        if (_setPauseHiddenTerminals)
        {
            _setPauseHiddenTerminals.IsOn(_appSettings.pauseHiddenTerminals);
        }
        if (_setReleaseHiddenDevices)
        {
            _setReleaseHiddenDevices.IsOn(_appSettings.releaseHiddenTerminalDevices);
        }
        if (_setReleaseHiddenSeconds)
        {
            _setReleaseHiddenSeconds.Text(winrt::hstring{ std::to_wstring(_appSettings.releaseHiddenTerminalDevicesAfterSeconds) });
        }
        _SyncHiddenRenderingControls();
        // NOTIFICATIONS tab: seed the master + the five target-state checkboxes + the two behavior
        // toggles, then sync the dependents' enabled state explicitly (don't rely on the programmatic
        // IsOn firing Toggled — the _setInferGitRoot seeding rule).
        if (_setNotifyEnabled)
        {
            _setNotifyEnabled.IsOn(_appSettings.notificationsEnabled);
            const bool on = _appSettings.notificationsEnabled;
            for (const auto& dep : { _setNotifyWaiting, _setNotifyNeedsApproval, _setNotifyIdle, _setNotifyDone, _setNotifyError })
            {
                if (dep)
                {
                    dep.IsEnabled(on);
                }
            }
            if (_setNotifySuppressFocused)
            {
                _setNotifySuppressFocused.IsEnabled(on);
            }
            if (_setNotifySound)
            {
                _setNotifySound.IsEnabled(on);
            }
        }
        if (_setNotifyWaiting)
        {
            _setNotifyWaiting.IsChecked(_appSettings.notifyOnWaiting);
        }
        if (_setNotifyNeedsApproval)
        {
            _setNotifyNeedsApproval.IsChecked(_appSettings.notifyOnNeedsApproval);
        }
        if (_setNotifyIdle)
        {
            _setNotifyIdle.IsChecked(_appSettings.notifyOnIdle);
        }
        if (_setNotifyDone)
        {
            _setNotifyDone.IsChecked(_appSettings.notifyOnDone);
        }
        if (_setNotifyError)
        {
            _setNotifyError.IsChecked(_appSettings.notifyOnError);
        }
        if (_setNotifySuppressFocused)
        {
            _setNotifySuppressFocused.IsOn(_appSettings.notifySuppressFocused);
        }
        if (_setNotifySound)
        {
            _setNotifySound.IsOn(_appSettings.notifySound);
        }
        // NOTIFICATIONS.md §11: the style (anything but "windows" or "original" is the card, ParseNotificationStyle), the summary
        // switch and its model, and their enabled state against the master (seeded explicitly, like the rest of this tab).
        if (_setNotifyStyle)
        {
            const auto style = ::Agentmaster::ParseNotificationStyle(_appSettings.notificationStyle);
            _setNotifyStyle.SelectedIndex(style == ::Agentmaster::NotificationStyle::Windows         ? 1 :
                                          style == ::Agentmaster::NotificationStyle::WindowsOriginal ? 2 :
                                                                                                       0);
            _setNotifyStyle.IsEnabled(_appSettings.notificationsEnabled);
        }
        if (_setNotifySummary)
        {
            _setNotifySummary.IsOn(_appSettings.notifySummary);
            _setNotifySummary.IsEnabled(_appSettings.notificationsEnabled);
        }
        if (_setNotifySummaryModel)
        {
            // Items: 0 Haiku 5.5 (the default, also for "" and "off"), 1 Sonnet 5.5, and a third one for any other id the file
            // names — shown as it is and written back by the Save (the AI title model's rule). A third item an earlier open added
            // goes first: the cog seeds again on every open.
            while (_setNotifySummaryModel.Items().Size() > 2)
            {
                _setNotifySummaryModel.Items().RemoveAtEnd();
            }
            _notifySummaryModelCustom.clear();
            const std::wstring model = ::Agentmaster::NotifySummaryModelOrDefault(_appSettings.notifySummaryModel);
            if (model == ::Agentmaster::kNotifySummaryDefaultModel)
            {
                _setNotifySummaryModel.SelectedIndex(0);
            }
            else if (model == L"claude-sonnet-5-5")
            {
                _setNotifySummaryModel.SelectedIndex(1);
            }
            else
            {
                _notifySummaryModelCustom = model;
                _setNotifySummaryModel.Items().Append(winrt::box_value(winrt::hstring{ model }));
                _setNotifySummaryModel.SelectedIndex(2);
            }
            _setNotifySummaryModel.IsEnabled(_appSettings.notificationsEnabled && _appSettings.notifySummary);
        }
        if (_setMsgEnabled)
        {
            // MESSAGING.md: the form's copy, plus what the engine's service says it is doing right now; the token box
            // only ever shows a masked placeholder (the stored token is never put into a control).
            _msgForgetToken = false;
            _setMsgEnabled.IsOn(_appSettings.messagingEnabled);
            _setMsgOwner.Text(winrt::hstring{ _appSettings.messagingTelegramOwnerId });
            _setMsgGrace.Text(winrt::hstring{ std::to_wstring(::Agentmaster::ClampMessagingIdleGraceMinutes(_appSettings.messagingIdleGraceMinutes)) });
            {
                // The combo's items, in order (the build above). An unknown word shows "high", the level the agent reads it
                // as (ThinkingLevelFromWord); a stored "off" shows "low", the level the agent runs it at
                // (OfferedHarnessThinkingLevel), so the form shows what runs and a Save writes a level that works.
                const std::wstring words[] = { L"low", L"medium", L"high", L"xhigh", L"max" };
                const int32_t thinkingCount = static_cast<int32_t>(std::size(words));
                int32_t idx = 2; // high
                for (int32_t i = 0; i < thinkingCount; ++i)
                {
                    if (words[i] == _appSettings.messagingSearchThinking)
                    {
                        idx = i;
                    }
                }
                if (_appSettings.messagingSearchThinking == L"off")
                {
                    idx = 0; // low
                }
                _setMsgThinking.SelectedIndex(idx);
            }
            _setMsgToken.Password(L"");
            const std::wstring stored = ::Agentmaster::Msg::MessagingService::ReadStoredToken(::Agentmaster::AgentmasterStateDir());
            _setMsgToken.PlaceholderText(stored.empty() ? winrt::hstring{ L"paste the token \x2014 123456789:AA\x2026" } : winrt::hstring{ L"stored: " + ::Agentmaster::Msg::TelegramApi::MaskToken(stored) + L" (leave empty to keep it)" });
            // §21.11: the topics' default mode, the rich switch, the secretary bot's token (masked placeholder only).
            _setMsgVerbose.IsOn(_appSettings.messagingVerbose);
            _setMsgRich.IsOn(_appSettings.messagingRichMessages);
            if (_setMsgCardScreens)
            {
                _setMsgCardScreens.IsOn(_appSettings.messagingCardScreenshots); // §21.42
            }
            if (_setMsgAllScreenLevel)
            {
                // §21.39: the stored word's row (an empty or unknown word shows the built-in default, Full, as the service reads it).
                const auto level = ::Agentmaster::Msg::AllScreenLevelSetting(_appSettings.messagingAllScreenLevel);
                int32_t row = 0;
                for (int32_t i = 0; i < static_cast<int32_t>(std::size(::Agentmaster::Msg::kAllScreenLevels)); ++i)
                {
                    if (::Agentmaster::Msg::kAllScreenLevels[i].level == level)
                    {
                        row = i;
                    }
                }
                _setMsgAllScreenLevel.SelectedIndex(row);
            }
            _msgForgetSecretaryToken = false;
            _setMsgSecretaryToken.Password(L"");
            const std::wstring storedSecretary = ::Agentmaster::Msg::MessagingService::ReadStoredSecretaryToken(::Agentmaster::AgentmasterStateDir());
            _setMsgSecretaryToken.PlaceholderText(storedSecretary.empty() ? winrt::hstring{ L"optional \x2014 a second bot's token" } :
                                                                           winrt::hstring{ L"stored: " + ::Agentmaster::Msg::TelegramApi::MaskToken(storedSecretary) + L" (leave empty to keep it)" });
            std::wstring status;
            if (const auto& svc = ::Agentmaster::SharedEngine().messaging)
            {
                status = svc->StatusText();
            }
            _setMsgStatus.Text(winrt::hstring{ status });
        }
        if (_setTeamsEnabled)
        {
            // TEAMS_CHANNEL.md §10: the form's copy of the eight settings, and the running service's status line (no secret is
            // ever put into a control: the app's sign-in lives in Credential Manager).
            _setTeamsEnabled.IsOn(_appSettings.teamsEnabled);
            _setTeamsTeamId.Text(winrt::hstring{ _appSettings.teamsTeamId });
            _setTeamsChannelId.Text(winrt::hstring{ _appSettings.teamsChannelId });
            _setTeamsClientId.Text(winrt::hstring{ _appSettings.teamsClientId });
            // The default tenant is the box's placeholder: an empty box saves it again.
            _setTeamsTenantId.Text(_appSettings.teamsTenantId == L"organizations" ? winrt::hstring{} : winrt::hstring{ _appSettings.teamsTenantId });
            _setTeamsUseAzureCli.IsOn(_appSettings.teamsUseAzureCli);
            _setTeamsVerbose.IsOn(_appSettings.teamsVerbose);
            _setTeamsMarkers.Text(winrt::hstring{ _appSettings.teamsForeignMarkers });
            // §15.4, §15.6 (M16): the owner's word about the channel, the switch for a channel that is not private, and how
            // much Teams may do — a word the setting does not know reads as "all", as the service reads it.
            if (_setTeamsSoleMember)
            {
                _setTeamsSoleMember.IsChecked(_appSettings.teamsSoleMemberConfirmed);
            }
            if (_setTeamsAllowShared)
            {
                _setTeamsAllowShared.IsOn(_appSettings.teamsAllowSharedChannel);
            }
            if (_setTeamsInbound)
            {
                const auto mode = ::Agentmaster::Teams::InboundModeFromWord(_appSettings.teamsInbound);
                _setTeamsInbound.SelectedIndex(mode == ::Agentmaster::Teams::InboundMode::Actions ? 1 : (mode == ::Agentmaster::Teams::InboundMode::None ? 2 : 0));
            }
            _RefreshTeamsStatus();
        }
        if (_setMsgFilesMode)
        {
            // §21.32.4: the FILE LINKS boxes as stored (an empty station or port box shows the install's default as its
            // placeholder), this PC's LAN addresses read now for the dropdown, and the service's status line.
            namespace M = ::Agentmaster::Msg;
            const bool dev = ::Agentmaster::Profiles::IsDevPackage();
            const M::FileLinkMode mode = M::ParseFileLinkMode(_appSettings.messagingFileLinksMode);
            _setMsgFilesMode.SelectedIndex(mode == M::FileLinkMode::Lan ? 1 : (mode == M::FileLinkMode::Hosted ? 2 : 0));
            _setMsgFilesStation.Text(winrt::hstring{ _appSettings.messagingFileLinkStation });
            _setMsgFilesStation.PlaceholderText(winrt::hstring{ M::DefaultFileLinkStation(dev) + L" (the default)" });
            _setMsgFilesPort.Text(_appSettings.messagingFileLinkPort == 0 ? winrt::hstring{} : winrt::hstring{ std::to_wstring(_appSettings.messagingFileLinkPort) });
            _setMsgFilesPort.PlaceholderText(winrt::hstring{ std::to_wstring(M::DefaultFileLinkPort(dev)) + L" (the default)" });
            _setMsgFilesHostedBase.Text(winrt::hstring{ _appSettings.messagingFileLinkHostedBase });
            _setMsgFilesExclude.Text(winrt::hstring{ _appSettings.messagingFileLinksExclude });
            _msgFilesLanAddresses = M::EnumerateFileLinkLanAddresses();
            _msgFilesHostName = M::FileLinkHostName();
            _RebuildFileLinkLanChoices(_appSettings.messagingFileLinkLanBase);
            _RefreshFileLinksPreview();
            std::wstring status;
            if (const auto& svc = ::Agentmaster::SharedEngine().messaging)
            {
                status = svc->FileLinksStatusText();
            }
            _setMsgFilesStatus.Text(winrt::hstring{ status });
        }
        if (_setMsgVoiceEnabled)
        {
            // §21.43: the VOICE NOTES boxes as stored; the API key box stays empty (the key is in Credential Manager), its
            // placeholder saying whether one is stored; the status line is the service's.
            _setMsgVoiceEnabled.IsOn(_appSettings.messagingVoiceEnabled);
            _setMsgVoiceEngine.SelectedIndex(_appSettings.voiceEngine == L"openai" ? 1 : (_appSettings.voiceEngine == L"worker" ? 0 : 2));
            _setMsgVoiceCommand.Text(winrt::hstring{ _appSettings.voiceWorkerCommand });
            _setMsgVoiceEndpoint.Text(winrt::hstring{ _appSettings.voiceEndpoint });
            _setMsgVoiceModel.Text(winrt::hstring{ _appSettings.voiceModel });
            _msgForgetVoiceKey = false;
            _setMsgVoiceKey.Password(L"");
            _setMsgVoiceKey.PlaceholderText(::Agentmaster::Voice::ReadVoiceApiKey(::Agentmaster::AgentmasterStateDir()).empty() ? L"none stored" :
                                                                                                                                   L"a key is stored (type to replace it)");
            _setMsgVoiceLanguage.Text(winrt::hstring{ _appSettings.voiceLanguage });
            _setMsgVoiceContext.IsOn(_appSettings.voiceUseSessionContext);
            _setMsgVoiceDictionary.Text(winrt::hstring{ _appSettings.voiceDictionary });
            _setMsgVoiceEcho.IsOn(_appSettings.voiceEchoTranscript);
            _setMsgVoiceIdle.Text(winrt::hstring{ std::to_wstring(_appSettings.voiceWorkerIdleMinutes) });
            {
                // The correction's model: a known id selects its item; another id (typed into settings.json) gets a fourth item
                // of its own, so a Save keeps it. A fourth item an earlier load added goes first: the cog loads again on reopen.
                while (_setMsgVoiceCorrection.Items().Size() > 3)
                {
                    _setMsgVoiceCorrection.Items().RemoveAtEnd();
                }
                _msgVoiceCorrectionCustom.clear();
                const std::wstring& model = _appSettings.voiceCorrectionModel;
                if (model == L"claude-sonnet-5-5")
                {
                    _setMsgVoiceCorrection.SelectedIndex(0);
                }
                else if (model == L"claude-haiku-5-5")
                {
                    _setMsgVoiceCorrection.SelectedIndex(1);
                }
                else if (model.empty() || model == L"off")
                {
                    _setMsgVoiceCorrection.SelectedIndex(2);
                }
                else
                {
                    _msgVoiceCorrectionCustom = model;
                    _setMsgVoiceCorrection.Items().Append(winrt::box_value(winrt::hstring{ L"Another model: " + model }));
                    _setMsgVoiceCorrection.SelectedIndex(3);
                }
            }
            std::wstring status;
            if (const auto& svc = ::Agentmaster::SharedEngine().messaging)
            {
                status = svc->VoiceStatusLine();
            }
            _setMsgVoiceStatus.Text(winrt::hstring{ status });
        }
        if (_setTaskbarUnreadBadge)
        {
            _setTaskbarUnreadBadge.IsOn(_appSettings.taskbarUnreadBadge);
        }
        if (_setTaskbarUnreadFrame)
        {
            _setTaskbarUnreadFrame.IsOn(_appSettings.taskbarUnreadThumbnailFrame);
        }
        // COMMANDS tab (COMMANDS.md §6a): seed the /handover-family controls, and capture the LIVE
        // names from DISK — the engine-owned materialized-name markers, RMW'd at engine init, are
        // what is actually bound/on-disk THIS RUN ("" == disabled) — so the status lines can stage
        // a pending change as "… after restart" (the PROFILE row's current -> new idiom).
        if (_setCmdHandoverEnabled)
        {
            _setCmdHandoverEnabled.IsOn(_appSettings.commandHandoverEnabled);
        }
        if (_setCmdHandoverName)
        {
            _setCmdHandoverName.Text(winrt::hstring{ _appSettings.commandHandoverName });
        }
        if (_setCmdHandoverHereEnabled)
        {
            _setCmdHandoverHereEnabled.IsOn(_appSettings.commandHandoverHereEnabled);
        }
        if (_setCmdHandoverHereName)
        {
            _setCmdHandoverHereName.Text(winrt::hstring{ _appSettings.commandHandoverHereName });
        }
        if (_setCmdStandbyEnabled)
        {
            _setCmdStandbyEnabled.IsOn(_appSettings.commandHandoverStandbyEnabled);
        }
        if (_setCmdStandbyName)
        {
            _setCmdStandbyName.Text(winrt::hstring{ _appSettings.commandHandoverStandbyName });
        }
        {
            const auto disk = ::Agentmaster::LoadAppSettings();
            _cmdLiveHandoverName = disk.commandHandoverMaterializedName;
            _cmdLiveHandoverHereName = disk.commandHandoverHereMaterializedName;
            _cmdLiveStandbyName = disk.commandHandoverStandbyMaterializedName;
        }
        // §6b successor shaping: (re)seed the two model combos from the CURRENT launchModels list
        // — rebuilt at every open, so an edit to the Launch models box shows here next open. The
        // parallel id vectors map SelectedIndex -> stored id ([0] == "" Default); a stored id no
        // longer in the list is appended as "(custom) <id>" so it round-trips instead of silently
        // resetting to Default.
        if (_setCmdModelHandover && _setCmdModelHandoverHere && _setCmdModelStandby)
        {
            // PRESETS: the combos list the visible presets too ("@<id>"), so a /handover successor can start on one.
            const auto models = ::Agentmaster::LaunchMenuEntries(_appSettings.launchModels);
            const auto seedModelCombo = [&models](const winrt::Windows::UI::Xaml::Controls::ComboBox& combo, std::vector<std::wstring>& ids, const std::wstring& stored) {
                combo.Items().Clear();
                ids.clear();
                combo.Items().Append(winrt::box_value(L"Default"));
                ids.push_back(L"");
                // "Specify..." — the same escape hatch the launch submenus grew: pick any model id,
                // including one no list mentions. Selecting it opens the shared prompt and lands the
                // typed id as a "(custom) <id>" row (_WireSuccessorModelCombo); the sentinel itself
                // is never a storable value (comboPick maps it to "" == Default).
                combo.Items().Append(winrt::box_value(L"Specify\x2026"));
                ids.push_back(std::wstring{ kSpecifyModelSentinel });
                int sel = 0;
                for (const auto& [display, id] : models)
                {
                    combo.Items().Append(winrt::box_value(winrt::hstring{ display }));
                    ids.push_back(id);
                    if (sel == 0 && !stored.empty() && id == stored)
                    {
                        sel = static_cast<int>(ids.size()) - 1;
                    }
                }
                if (!stored.empty() && sel == 0)
                {
                    combo.Items().Append(winrt::box_value(winrt::hstring{ L"(custom) " + stored }));
                    ids.push_back(stored);
                    sel = static_cast<int>(ids.size()) - 1;
                }
                combo.SelectedIndex(sel);
            };
            seedModelCombo(_setCmdModelHandover, _cmdModelIdsHandover, _appSettings.commandHandoverSuccessorModel);
            seedModelCombo(_setCmdModelHandoverHere, _cmdModelIdsHandoverHere, _appSettings.commandHandoverHereSuccessorModel);
            seedModelCombo(_setCmdModelStandby, _cmdModelIdsStandby, _appSettings.commandHandoverStandbySuccessorModel);
        }
        if (_setCmdTitleFind)
        {
            _setCmdTitleFind.Text(winrt::hstring{ _appSettings.commandHandoverTitleFindRegex });
        }
        if (_setCmdTitleReplace)
        {
            _setCmdTitleReplace.Text(winrt::hstring{ _appSettings.commandHandoverTitleReplace });
        }
        if (_setCmdFileMatch)
        {
            _setCmdFileMatch.Text(winrt::hstring{ _appSettings.commandHandoverFileMatchRegex });
        }
        if (_setCmdDeleteAfter)
        {
            _setCmdDeleteAfter.IsOn(_appSettings.commandHandoverDeleteFileAfterLaunch);
        }
        if (_setCmdDeleteDeadline)
        {
            _setCmdDeleteDeadline.Text(winrt::hstring{ std::to_wstring(_appSettings.commandHandoverDeleteDeadlineMinutes) });
        }
        if (_setCmdWritePath)
        {
            // §6c: shown VERBATIM (blank == the scratchpad default, which the placeholder says).
            _setCmdWritePath.Text(winrt::hstring{ _appSettings.commandHandoverWritePath });
        }
        // §6c: sample what the definition files on disk currently ARE — once per cog open (the
        // status pass below runs per keystroke and this reads + hashes three files).
        _RefreshCommandDefinitionState();
        // The seeds above re-fire TextChanged/Toggled, but be explicit so the status lines never
        // depend on a programmatic set actually raising them (the _UpdateTitleNamingPreview rule).
        _UpdateCommandsTabStatus();
        if (_setRenameCommit)
        {
            // Items are ordered to match TabRenameCommitMode (0 click-away / 1 +Shift+Enter / 2 +Enter).
            _setRenameCommit.SelectedIndex(_appSettings.tabRenameCommitMode == TabRenameCommitMode::ClickAwayOrEnter      ? 2 :
                                           _appSettings.tabRenameCommitMode == TabRenameCommitMode::ClickAwayOrShiftEnter ? 1 :
                                                                                                                            0);
        }
        if (_setWaitingDecaySlider && _setWaitingNever && _setWaitingDecayText)
        {
            const bool never = (_appSettings.waitingForYouTimeoutMinutes == 0);
            _setWaitingNever.IsOn(never);
            uint32_t m = _appSettings.waitingForYouTimeoutMinutes;
            if (m < 1)
            {
                m = 4320; // a sane value when "never" is on (toggling off then lands on 3d)
            }
            // The textbox carries the TRUE value (may exceed the slider's 7d max); the slider is clamped.
            uint32_t sliderM = m > 10080 ? 10080 : m;
            if (sliderM < 1)
            {
                sliderM = 1;
            }
            _waitingDecaySyncing = true; // seed both without echoing through ValueChanged/TextChanged
            _setWaitingDecaySlider.Value(static_cast<double>(sliderM));
            _setWaitingDecayText.Text(winrt::hstring{ FormatMinutesCompact(m) });
            if (_setWaitingDecayBorder)
            {
                _setWaitingDecayBorder.BorderBrush(SolidColorBrush{ Colors::Transparent() });
            }
            _waitingDecaySyncing = false;
            _setWaitingDecaySlider.IsEnabled(!never);
            _setWaitingDecayText.IsEnabled(!never);
        }
        if (_setServerCache)
        {
            _setServerCache.Text(winrt::hstring{ std::to_wstring(_appSettings.serverCacheMinutes) });
        }
        if (_setLaunchDir)
        {
            _setLaunchDir.Text(winrt::hstring{ _appSettings.defaultLaunchDir });
        }
        if (_setRecentDirsLimit)
        {
            _setRecentDirsLimit.Text(winrt::hstring{ std::to_wstring(_appSettings.recentDirsLimit) });
        }
        if (_setShowTabCloseButton)
        {
            _setShowTabCloseButton.IsOn(_appSettings.showTabCloseButton);
        }
        if (_setCloseTabOnMiddleClick)
        {
            _setCloseTabOnMiddleClick.IsOn(_appSettings.closeTabOnMiddleClick);
        }
        if (_setShowTabIcon)
        {
            _setShowTabIcon.IsOn(_appSettings.showTabIcon);
        }
        // The auto-hiding tab row's switch (TAB_STRIP.md "Auto-hiding the tab row"): seeded from DISK, not the in-memory copy —
        // it is INSTANT-APPLY, and the strip's ▾ menu (in this or another window) may have flipped it since this copy was
        // made. Behind the latch, cleared on every path (SyncTabRowAutoHideSwitch's contract); a failed read keeps the copy.
        if (_setAutoHideTabRow)
        {
            bool diskOn = _appSettings.autoHideTabRow;
            try
            {
                diskOn = ::Agentmaster::LoadAppSettings().autoHideTabRow;
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"cog open: reading the tab row auto-hide setting");
            }
            SyncTabRowAutoHideSwitch(diskOn);
        }
        // TAB SIZE: seed the two combos + the four sliders from the saved values — clamped / normalized the
        // way the page applies them (TerminalPage::_ApplyTabSizingSettings), so the form never shows a value
        // the strip isn't actually using (e.g. a hand-edited crossed width pair).
        if (_setTabWidthMode)
        {
            // Items: 0 == Terminal (default), 1 == Equal, 2 == TitleLength, 3 == Compact.
            _setTabWidthMode.SelectedIndex(_appSettings.tabWidthMode == TabStripWidthMode::Equal       ? 1 :
                                           _appSettings.tabWidthMode == TabStripWidthMode::TitleLength ? 2 :
                                           _appSettings.tabWidthMode == TabStripWidthMode::Compact     ? 3 :
                                                                                                         0);
        }
        {
            uint32_t minWidth = _appSettings.tabMinWidth;
            uint32_t maxWidth = _appSettings.tabMaxWidth;
            ::Agentmaster::NormalizeTabWidthRange(minWidth, maxWidth);
            // Both widths under the guard: they are already ordered, so a push-along between the two writes
            // (the new min landing while the OLD max is still shown) would only fight the second write.
            _tabSizeSyncing = true;
            if (_setTabMinWidth)
            {
                _setTabMinWidth.Value(static_cast<double>(minWidth));
            }
            if (_setTabMaxWidth)
            {
                _setTabMaxWidth.Value(static_cast<double>(maxWidth));
            }
            _tabSizeSyncing = false;
        }
        if (_setTabTitleFontSize)
        {
            _setTabTitleFontSize.Value(static_cast<double>(::Agentmaster::ClampTabTitleFontSize(_appSettings.tabTitleFontSize)));
        }
        if (_setTabTitleFontWeight)
        {
            // Items: 0 == Normal (default), 1 == SemiBold, 2 == Bold.
            _setTabTitleFontWeight.SelectedIndex(_appSettings.tabTitleFontWeight == TabTitleFontWeight::SemiBold ? 1 :
                                                 _appSettings.tabTitleFontWeight == TabTitleFontWeight::Bold     ? 2 :
                                                                                                                   0);
        }
        if (_setTabMinHeight)
        {
            _setTabMinHeight.Value(static_cast<double>(::Agentmaster::ClampTabMinHeight(_appSettings.tabMinHeight)));
        }
        // Explicit: a re-seed of the SAME value raises no ValueChanged / SelectionChanged, and the Headers +
        // the min-width enable must still reflect THIS open's values.
        _UpdateTabSizeHeaders();
        _SyncTabMinWidthEnabled();
        if (_setTitleNaming)
        {
            // Items: 0 == LastWord (default), 1 == FolderName, 2 == TwoFolders, 3 == Capitals,
            // 4 == Branch, 5 == BranchFolder, 6 == BranchTwoFolders.
            _setTitleNaming.SelectedIndex(_appSettings.tabTitleNaming == TabTitleNaming::FolderName ? 1 :
                                              _appSettings.tabTitleNaming == TabTitleNaming::TwoFolders       ? 2 :
                                              _appSettings.tabTitleNaming == TabTitleNaming::Capitals         ? 3 :
                                              _appSettings.tabTitleNaming == TabTitleNaming::Branch           ? 4 :
                                              _appSettings.tabTitleNaming == TabTitleNaming::BranchFolder     ? 5 :
                                              _appSettings.tabTitleNaming == TabTitleNaming::BranchTwoFolders ? 6 :
                                                                                                                0);
        }
        if (_setTitleCase)
        {
            // Items: 0 == Default, 1 == Lowercase, 2 == Uppercase.
            _setTitleCase.SelectedIndex(_appSettings.tabTitleCase == TabTitleCase::Lower ? 1 :
                                            _appSettings.tabTitleCase == TabTitleCase::Upper ? 2 :
                                                                                               0);
        }
        if (_setTitleUnderscores)
        {
            _setTitleUnderscores.IsOn(_appSettings.tabTitleSpacesToUnderscores);
        }
        // The seeded values above re-fire the controls' change handlers, but be explicit so the
        // preview never depends on a programmatic set actually raising them.
        _UpdateTitleNamingPreview();
        // AI_TITLES.md: the AI titles' two switches and their model.
        if (_setAiTitleTelegram)
        {
            _setAiTitleTelegram.IsOn(_appSettings.aiTitleTelegramSessions);
        }
        if (_setAiTitleOther)
        {
            _setAiTitleOther.IsOn(_appSettings.aiTitleOtherSessions);
        }
        if (_setAiTitleModel)
        {
            // Items: 0 Sonnet 5.5 (the default, also for "" and "off"), 1 Haiku 5.5, and a third one for any other id the file
            // names — shown as it is and written back by the Save, so a hand-chosen model survives the cog. A third item an
            // earlier open added goes first: the cog seeds again on every open.
            while (_setAiTitleModel.Items().Size() > 2)
            {
                _setAiTitleModel.Items().RemoveAtEnd();
            }
            _aiTitleModelCustom.clear();
            const std::wstring model = ::Agentmaster::AiTitle::AiTitleModelOrDefault(_appSettings.aiTitleModel);
            if (model == ::Agentmaster::AiTitle::kAiTitleDefaultModel)
            {
                _setAiTitleModel.SelectedIndex(0);
            }
            else if (model == L"claude-haiku-5-5")
            {
                _setAiTitleModel.SelectedIndex(1);
            }
            else
            {
                _aiTitleModelCustom = model;
                _setAiTitleModel.Items().Append(winrt::box_value(winrt::hstring{ model + L" (from settings.json)" }));
                _setAiTitleModel.SelectedIndex(2);
            }
        }
        // AI_TITLES.md §7a: each instructions box opens on exactly what its call sends — the stored text (normalized: LF line
        // breaks, the length cap), else the built-in prompt (AiTitleInstructionsOrDefault) — so the box never shows one thing
        // while the model is told another. Every open re-seeds it: a Cancel's edits are gone on the next open.
        if (_setAiTitleInstructions)
        {
            _setAiTitleInstructions.Text(winrt::hstring{ ::Agentmaster::AiTitle::AiTitleInstructionsOrDefault(_appSettings.aiTitleInstructions,
                                                                                                             ::Agentmaster::AiTitle::AiTitleSystemPrompt()) });
        }
        if (_setAiRetitleInstructions)
        {
            _setAiRetitleInstructions.Text(winrt::hstring{ ::Agentmaster::AiTitle::AiTitleInstructionsOrDefault(_appSettings.aiRetitleInstructions,
                                                                                                               ::Agentmaster::AiTitle::AiRetitleSystemPrompt()) });
        }
        // Explicit: a re-seed of the same text raises no TextChanged, and the lines must say what THIS open shows.
        _RefreshAiTitleInstructionsStatus();
        if (_setFavoriteIcon)
        {
            // Items: 0 == Crown (default), 1 == Star.
            _setFavoriteIcon.SelectedIndex(_appSettings.favoriteIcon == FavoriteIcon::Star ? 1 : 0);
        }
        if (_setSidePanelCard)
        {
            // Items: 0 == Cognac & Cream (default), 1 == Charcoal & Silver (SIDE_PANEL.md §2q).
            _setSidePanelCard.SelectedIndex(_appSettings.sidePanelCardLeather == SidePanelCardLeather::Charcoal ? 1 : 0);
            // Painted again even when the index did not move (no SelectionChanged then): the build painted the preview before
            // the page had a XamlRoot, so its grain was written for a scale of 1; now the page's real scale is known.
            _UpdateSidePanelCardPreview();
        }
        if (_setMaxTags)
        {
            _setMaxTags.Text(winrt::hstring{ std::to_wstring(_appSettings.maxTags) });
        }
        if (_setTooltipTagsOpacity)
        {
            // 0..1 -> the slider's 10..100% band; setting Value fires ValueChanged, which refreshes
            // the "\x2026 N%" header.
            const int pct = static_cast<int>(::Agentmaster::ClampTooltipTagsOpacity(_appSettings.tooltipTagsOpacity) * 100.0 + 0.5);
            _setTooltipTagsOpacity.Value(static_cast<double>(pct));
        }
        if (_setTabColorMode)
        {
            // Items: 0 == WorkingDirectory (default), 1 == Individual, 2 == InferredWorkingDirectory, 3 == NoColor.
            _setTabColorMode.SelectedIndex(_appSettings.tabColorMode == TabColorMode::Individual ? 1 :
                                               _appSettings.tabColorMode == TabColorMode::InferredWorkingDirectory ? 2 :
                                               _appSettings.tabColorMode == TabColorMode::NoColor                  ? 3 :
                                                                                                                     0);
        }
        if (_setInferGitRoot)
        {
            _setInferGitRoot.IsOn(_appSettings.inferGitRoot);
            // Meaningful only in the Inferred mode (the combo's SelectionChanged keeps this in step
            // with later user picks; set explicitly here so the seed never depends on the handler
            // having fired for the programmatic SelectedIndex above).
            _setInferGitRoot.IsEnabled(_appSettings.tabColorMode == TabColorMode::InferredWorkingDirectory);
        }
        if (_setFlashRingPicker)
        {
            // The status flashing color (with opacity in the alpha byte). Malformed/empty -> default (80% red).
            const auto c = ParseArgbHexColor(_appSettings.flashRingColor, ColorHelper::FromArgb(0xCC, 0xFF, 0x00, 0x00));
            _setFlashRingPicker.Color(c); // also raises ColorChanged -> updates the swatch preview
            if (_flashRingSwatch)
            {
                _flashRingSwatch.Background(SolidColorBrush{ c }); // set directly too (don't rely on a programmatic ColorChanged firing)
            }
        }
        if (_setPendingLightPicker)
        {
            // Pending "3 dots" color on a DARK background (PENDING_INPUT.md). Malformed/empty -> gold default.
            const auto c = ParseArgbHexColor(_appSettings.pendingDotsLightColor, ColorHelper::FromArgb(0xFF, 0xE0, 0xA9, 0x2B));
            _setPendingLightPicker.Color(c);
            if (_pendingLightSwatch)
            {
                _pendingLightSwatch.Background(SolidColorBrush{ c });
            }
        }
        if (_setPendingDarkPicker)
        {
            // Pending "3 dots" color on a LIGHT background (PENDING_INPUT.md). Malformed/empty -> amber default.
            const auto c = ParseArgbHexColor(_appSettings.pendingDotsDarkColor, ColorHelper::FromArgb(0xFF, 0x5A, 0x3E, 0x00));
            _setPendingDarkPicker.Color(c);
            if (_pendingDarkSwatch)
            {
                _pendingDarkSwatch.Background(SolidColorBrush{ c });
            }
        }
        if (_overlayOpacityTrack)
        {
            // Seed the overlay-opacity dots from the saved rest/hover (clamped + ordered, so a hand-edited
            // settings.json can't place a dot off-track or crossed).
            double rest = _appSettings.tabOverlayRestOpacity;
            double hover = _appSettings.tabOverlayHoverOpacity;
            if (!(rest > 0.0 && rest <= 1.0))
            {
                rest = 0.50;
            }
            if (!(hover > 0.0 && hover <= 1.0))
            {
                hover = 1.0;
            }
            if (rest > hover)
            {
                rest = hover;
            }
            _overlayRestVal = rest;
            _overlayHoverVal = hover;
            _LayoutOverlayOpacitySlider();
        }
        if (_setResetHidden)
        {
            // The "cleared" state is per-click feedback; restore the actionable label each open.
            _setResetHidden.Content(winrt::box_value(L"Reset hidden sessions"));
            _setResetHidden.IsEnabled(true);
        }
        if (_setProfileDir)
        {
            // The ACTIVE profile (this run) — a pending Change… is re-shown as pending until restart.
            const std::wstring active = ::Agentmaster::Profiles::ResolveProfileDir();
            const std::wstring saved = ::Agentmaster::Profiles::ReadSavedChoice();
            if (!saved.empty() && !::Agentmaster::Profiles::detail::SamePath(saved, active))
            {
                _setProfileDir.Text(winrt::hstring{ active + L"  \x2192  " + saved + L" (after restart)" });
            }
            else
            {
                _setProfileDir.Text(winrt::hstring{ active });
            }
        }
        if (_setAllowPrerelease)
        {
            // Seed from DISK, not the in-memory copy: the toggle INSTANT-APPLIES via a freshest-disk
            // RMW (possibly flipped from another window since this window's copy was seeded), so disk
            // is the one truth. The latch keeps the programmatic IsOn from re-firing the Toggled RMW —
            // and MUST clear on every path: a latch stuck true would silently ignore every future
            // flip (the toggle would look alive but persist nothing — the exact bug class this
            // instant-apply replaced), so the IsOn is guarded and the clear is unconditional.
            try
            {
                const bool diskOn = ::Agentmaster::LoadAppSettings().allowUpdatePrerelease;
                _appSettings.allowUpdatePrerelease = diskOn;
                _seedingAllowPrerelease = true;
                _setAllowPrerelease.IsOn(diskOn);
            }
            catch (...)
            {
                try
                {
                    ::Agentmaster::LogNav(L"update-prerelease seed FAILED (exception \x2014 switch shows a stale state until reopen)");
                }
                catch (...)
                {
                    // logger-failed: nothing left to report through
                }
            }
            _seedingAllowPrerelease = false;
        }
        if (_setAllowNightly)
        {
            // Same disk-truth seed as the pre-release switch above (the nightly switch instant-applies
            // via its own freshest-disk RMW, possibly flipped from another window). The latch keeps the
            // programmatic IsOn from re-firing the Toggled handler — which for THIS switch would raise
            // the warning confirm out of nowhere on every cog open; the clear is unconditional so a
            // stuck latch can never silently eat every future flip.
            try
            {
                const bool diskOn = ::Agentmaster::LoadAppSettings().allowUpdateNightly;
                _appSettings.allowUpdateNightly = diskOn;
                _seedingAllowNightly = true;
                _setAllowNightly.IsOn(diskOn);
            }
            catch (...)
            {
                try
                {
                    ::Agentmaster::LogNav(L"update-nightly seed FAILED (exception \x2014 switch shows a stale state until reopen)");
                }
                catch (...)
                {
                    // logger-failed: nothing left to report through
                }
            }
            _seedingAllowNightly = false;
        }
        if (_setDebugMode)
        {
            // DEVELOPER (debug escape hatch): reflect the persisted setting, EXCEPT on a Dev build where
            // Debug Mode is always on (IsDevPackage) and can't be turned off — show ON + disabled with a
            // note. Otherwise it is user-controllable, and the caption reflects whether debug is ALREADY active
            // this session (persisted-on + applied at startup, or --debug / AGENTMASTER_DEBUG) so a live vs
            // pending change reads unambiguously. (The note says "Debug Mode", not "developer tools": the one
            // thing on the gate is the AI search's conversation log, since 2026-11-05.)
            if (::Agentmaster::Profiles::IsDevPackage())
            {
                _setDebugMode.IsOn(true);
                _setDebugMode.IsEnabled(false);
                if (_setDebugModeNote)
                {
                    _setDebugModeNote.Text(L"Dev build \x2014 Debug Mode is always on.");
                }
            }
            else
            {
                _setDebugMode.IsEnabled(true);
                _setDebugMode.IsOn(_appSettings.debugMode);
                if (_setDebugModeNote)
                {
                    _setDebugModeNote.Text(::Agentmaster::Profiles::IsDebugPackage()
                                               ? winrt::hstring{ L"Active now. A change applies after restart." }
                                               : winrt::hstring{ L"Applies after restart." });
                }
            }
        }
        if (_setUpdateChangelog)
        {
            // Hide "Update's changelog" until THIS open's check confirms an update is available
            // (the silent check below, or the explicit button, reveals it).
            _setUpdateChangelog.Visibility(Visibility::Collapsed);
        }
        // Updater is gated to the channels the releases target (Updater::IsUpdaterChannel): the
        // RELEASE package + a PORTABLE copy (which self-updates in place via the release's zip
        // asset). On a dev / plain-unpackaged build the GitHub release is NOT a self-update
        // (different package + always-"behind" the 0.0.1.0 placeholder), and neither is it for a
        // release package registered from a layout folder (a swap or `amb install` updates that one),
        // so don't check or offer it: disable the button, hide the changelog links, and explain
        // (Updater::CurrentUpdaterChannelOffNote says which of the two applies). The eligible installs
        // check (silently on open) + show "vX.Y.Z available!".
        const bool updaterChannel = ::Agentmaster::Updater::IsUpdaterChannel();
        // Wedge-proofing: the in-flight flag + "Checking…" label are normally restored by the check's
        // completion — but if a worker/completion ever died mid-flight, they'd stay latched and every
        // future interactive check would silently no-op FOREVER. A fresh cog open is a fresh state.
        _interactiveUpdateInFlight = false;
        if (_setCheckUpdates)
        {
            _setCheckUpdates.IsEnabled(updaterChannel);
            _setCheckUpdates.Content(winrt::box_value(L"Check for updates"));
        }
        if (_setUninstallBtn)
        {
            // Uninstall removes the CURRENT package family (release OR dev), so it's offered for any
            // packaged install — independent of the release-only updater channel — AND for an INSTALLED
            // PORTABLE copy (PortableInstall.h: registered shortcuts / menu / Apps & Features to remove),
            // per-user or for all users (the latter elevates). A plain unpackaged / stay-portable run has
            // nothing registered to remove, so hide it there.
            const bool uninstallable = ::Agentmaster::Updater::IsPackaged() || ::Agentmaster::PortableInstall::IsInstalledPortable() ||
                                       ::Agentmaster::PortableInstall::IsMachineInstall();
            _setUninstallBtn.Visibility(uninstallable ? Visibility::Visible : Visibility::Collapsed);
        }
        if (_setCurrentChangelog)
        {
            // The current build's release page only exists for a published version; hide it on dev.
            _setCurrentChangelog.Visibility(updaterChannel ? Visibility::Visible : Visibility::Collapsed);
        }
        if (_setUpdateStatus)
        {
            if (updaterChannel)
            {
                _setUpdateStatus.Text(L""); // cleared until the silent check (below) finds an update
            }
            else
            {
                // Why nothing is offered (Updater::UpdaterChannelOffNote): a dev build is updated by rebuilding; a release
                // package registered from a layout folder (a swap, `amb install`) by a layout swap, never by a GitHub
                // release (2026-12-03: one older than the running build was offered to production).
                _setUpdateStatus.Text(winrt::hstring{ ::Agentmaster::Updater::CurrentUpdaterChannelOffNote() });
                _setUpdateStatus.Foreground(SolidColorBrush{ ColorHelper::FromArgb(0xFF, 0x99, 0x99, 0x99) });
            }
        }
        _SwitchSettingsTab(0); // always reopen on the first tab (Sessions)
        _settingsLocalTip.Hide(); // fresh open: the description panel stays hidden until the first hover
        _settingsOverlay.Visibility(Visibility::Visible);
        // Updater: a silent check on open — if a newer release exists, the label next to "Check for
        // updates" reads "vX.Y.Z available!" in dark green. Quiet on no-update / no-network (the
        // explicit button gives that feedback). Runs off the UI thread (Updater.h uses WinHTTP).
        // RELEASE channel only — a dev build neither auto-checks nor is offered the release as an update.
        if (updaterChannel)
        {
            _CheckForUpdates(false);
        }
    }

    void AgentManagerContent::_HideSettings()
    {
        // Agentmaster (SIDE_PANEL.md §2i "Settings over the tab"): a close of the cog shown over the window's tab ends that
        // stay. Two things must be read and done BEFORE the collapse:
        //   - whether the cog holds the keyboard: the collapse moves the focus at once, to whatever the focus manager finds
        //     next in the window (AgentPanelFocus.h, fact 3), and the answer is lost after it;
        //   - forget the window's panel: the terminal column's focus guard reads it (SettingsOverWindowFocusTarget), and the
        //     keyboard is about to go back to that column — a guard still up would send it into a collapsed card.
        // The layer itself stays in the window's panel, collapsed: moving it now would take it out of the tree inside its
        // own Save / Cancel Click or its dim's Tapped. The next open moves it (_ShowSettings, ShowSettingsOverlayIn).
        std::function<void(bool)> closedOverWindow;
        bool heldKeyboard = false;
        if (_SettingsForeignHost())
        {
            try
            {
                heldKeyboard = _settingsOverlay && AgentPanelHoldsKeyboard(_settingsOverlay.XamlRoot(), _settingsOverlay);
            }
            catch (...)
            {
                // The XamlRoot read failed (never in practice): the keyboard is then left where the collapse puts it, the
                // behavior before the keyboard was handed back at all. Rule #18.
                AgentLogCaughtException(L"_HideSettings: does the cog over the window hold the keyboard");
            }
            closedOverWindow = std::exchange(_settingsForeignClosed, nullptr);
            _settingsForeignHost = nullptr;
        }
        if (_settingsOverlay)
        {
            _settingsOverlay.Visibility(Visibility::Collapsed);
        }
        // Drop the sticky description (and its hover throttle) with the card — the next open
        // starts hidden-until-hover and re-hovering the same control re-renders.
        _settingsLocalTip.Hide();
        if (closedOverWindow)
        {
            try
            {
                // The window gives the keyboard back to where it was before the cog took it (the terminal), when the cog
                // still held it — a Save, a Cancel, a click on the dim.
                closedOverWindow(heldKeyboard);
            }
            catch (...)
            {
                // The close already happened; only the keyboard's way back is lost (a click puts it anywhere). Rule #18.
                AgentLogCaughtException(L"_HideSettings: the window's callback after the cog over its tab closed");
            }
        }
    }

    // ---- The cog shown over the WINDOW (SIDE_PANEL.md §2i "Settings over the tab") ----------------------------------------
    // Every way to Agentmaster's settings outside this page's own ⚙ — the side panel's ⋯ ▸ Settings, the tab row ▾ menu's and
    // the "+" launcher footer's "Agentmaster settings" (all through TerminalPage::_OpenAgentmasterSettingsInPlace) — shows
    // THIS cog over the tab on screen: its layer moves out of _root into the window's content area for the stay, and comes
    // back to _root when it is shown on this page again (_ShowSettings) or parked (ParkSettingsOverlay). Every move goes
    // through _MoveSettingsLayer, which finds the layer in _root by its Children (the visual tree cannot name a parent that
    // is off the live tree). AgentManagerContent.h has each member's contract.

    void AgentManagerContent::ShowSettingsOverlayIn(const Panel& host, std::function<void(bool)> closed)
    {
        if (!_settingsOverlay || !host || !_root)
        {
            return; // nothing built yet, or nowhere to show it: the click does nothing
        }
        if (_SettingsForeignHost() && IsSettingsOverlayOpen())
        {
            // Already over the window. A pointer cannot ask twice (the dim covers ⋯), but UI Automation's Invoke can: the
            // keyboard goes back into the card, and the first open's `closed` — which knows where the keyboard came from
            // before the cog took it — keeps owning the close; this call's would only know the cog itself.
            _QueueSettingsKeyboardIn();
            return;
        }
        // Open already = left open on this page (the user left the page with it open, or a tab switch parked it): it moves
        // over with its unsaved edits and is NOT refilled — a refill would drop them.
        const bool wasOpen = IsSettingsOverlayOpen();
        try
        {
            // LAST child of the window's panel: over the terminal, the splitter, the side panel and its floating strip.
            _MoveSettingsLayer(_settingsOverlay, host, -1);
            // Set BEFORE _ShowSettings: an open with no window panel would pull the cog straight back onto this page.
            _settingsForeignHost = winrt::make_weak(host);
            _settingsForeignClosed = std::move(closed);
            if (!wasOpen)
            {
                _ShowSettings(); // every control filled from the settings, the first top tab, then shown
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: no stay over the window — the column's focus guard must never point at a cog that is not on
            // screen — and the cog back in _root (open on this page if it got that far, where its buttons still close it).
            AgentLogCaughtException(L"ShowSettingsOverlayIn: the cog could not be shown over the window");
            _settingsForeignHost = nullptr;
            _settingsForeignClosed = nullptr;
            try
            {
                _ReturnSettingsLayersHome();
            }
            catch (...)
            {
                AgentLogCaughtException(L"ShowSettingsOverlayIn: putting the cog back on its page after the failed open");
            }
            return;
        }
        _QueueSettingsKeyboardIn();
    }

    bool AgentManagerContent::IsSettingsOverlayOpen() const noexcept
    {
        try
        {
            return _settingsOverlay && _settingsOverlay.Visibility() == Visibility::Visible;
        }
        catch (...)
        {
            AgentLogCaughtException(L"IsSettingsOverlayOpen"); // a property read on the UI thread: never in practice. Rule #18.
            return false;
        }
    }

    Control AgentManagerContent::SettingsOverWindowFocusTarget() const noexcept
    {
        try
        {
            // Both conditions, so the guard can never send the keyboard to a card that is not on screen: a stay whose layer
            // was collapsed by a path that did not end the stay (none today) answers null too.
            if (!_SettingsForeignHost() || !IsSettingsOverlayOpen())
            {
                return nullptr;
            }
            return _SettingsKeyboardTarget();
        }
        catch (...)
        {
            AgentLogCaughtException(L"SettingsOverWindowFocusTarget"); // the guard then lets the column take the keyboard. Rule #18.
            return nullptr;
        }
    }

    bool AgentManagerContent::ParkSettingsOverlay(bool& heldKeyboard) noexcept
    {
        heldKeyboard = false;
        if (!_SettingsForeignHost())
        {
            return false; // not over the window: the cost of every tab switch is this one weak-reference read
        }
        try
        {
            // Asked BEFORE the move: moving the layer that holds the focus out of the window's panel moves the focus at once.
            // The cog, or the "Specify a model" prompt it opened over itself (a sibling layer in the same panel, moving home
            // with it): either one holding the keyboard means the keyboard leaves with them.
            if (_settingsOverlay)
            {
                const auto root = _settingsOverlay.XamlRoot();
                heldKeyboard = AgentPanelHoldsKeyboard(root, _settingsOverlay) ||
                               (_specifyModelOverlay && AgentPanelHoldsKeyboard(root, _specifyModelOverlay));
            }
        }
        catch (...)
        {
            AgentLogCaughtException(L"ParkSettingsOverlay: does the cog hold the keyboard"); // answered "no". Rule #18.
        }
        // The stay ends first: the column's focus guard stands down (the caller hands the keyboard to what is on screen now),
        // and `closed` is dropped uncalled — the cog did not close, it waits on this page with its edits.
        _settingsForeignHost = nullptr;
        _settingsForeignClosed = nullptr;
        try
        {
            _ReturnSettingsLayersHome();
        }
        catch (...)
        {
            // The cog stays over the window, still open and closable by its own buttons; only the guard is gone. Rule #18.
            AgentLogCaughtException(L"ParkSettingsOverlay: moving the cog back onto the Agent Manager page");
        }
        return true;
    }

    Panel AgentManagerContent::_SettingsForeignHost() const noexcept
    {
        return _settingsForeignHost.get(); // empty, or the panel gone with its window: null — "this page"
    }

    void AgentManagerContent::_MoveSettingsLayer(const UIElement& layer, const Panel& target, int32_t index)
    {
        if (!layer || !target)
        {
            return;
        }
        const auto children = target.Children();
        uint32_t at = 0;
        if (children.IndexOf(layer, at))
        {
            // Already there. Done, unless it must be on top and something was appended after it since (the "Specify a model"
            // prompt it opened over itself on an earlier stay, still sitting there collapsed).
            if (index >= 0 || at + 1 == children.Size())
            {
                return;
            }
            children.RemoveAt(at);
            children.Append(layer);
            return;
        }
        // In another panel (_root, or the window's): out of it first — XAML gives an element one parent, and Append of a
        // parented element throws ("Element is already the child of another element", 0x800F1000).
        // 1. _root, the layers' home, asked through its Children. Never through the visual tree alone: off the live tree,
        //    VisualTreeHelper::GetParent answers NULL although the layer is still in _root's Children (the 2026-11-26 probe,
        //    tools/xaml-offtree-parent-probe), and _root IS off the live tree whenever a tab is on screen — the very moment
        //    a stay over the window's tab begins. Asking the tree alone, that first move appended a still-parented layer and
        //    threw, so the side panel's ⋯ ▸ Settings never once opened over a tab (production 0.8.0.18's hooks.log:
        //    "[exc] ShowSettingsOverlayIn: … Element is already the child of another element."), and the cog's "Specify a
        //    model" prompt failed the same way over a tab. When target IS _root, this finds nothing (target's own Children
        //    were asked above) and the layer is in the window's panel: step 2.
        bool removed = false;
        if (_root)
        {
            const auto home = _root.Children();
            uint32_t from = 0;
            if (home.IndexOf(layer, from))
            {
                home.RemoveAt(from);
                removed = true;
            }
        }
        // 2. Anywhere else — the window's panel of a stay over the window, on the way home — through the visual tree. That
        //    panel is the window's own content area, always in the live tree, where GetParent names it.
        if (!removed)
        {
            if (const auto parent = VisualTreeHelper::GetParent(layer))
            {
                const auto panel = parent.try_as<Panel>();
                if (!panel)
                {
                    // Never built that way (both layers are only ever Panel children); refuse rather than orphan the layer.
                    throw winrt::hresult_error(E_UNEXPECTED, L"a settings layer's parent is not a Panel");
                }
                uint32_t from = 0;
                if (panel.Children().IndexOf(layer, from))
                {
                    panel.Children().RemoveAt(from);
                }
            }
        }
        if (index >= 0 && static_cast<uint32_t>(index) < children.Size())
        {
            children.InsertAt(static_cast<uint32_t>(index), layer);
        }
        else
        {
            children.Append(layer);
        }
    }

    void AgentManagerContent::_ReturnSettingsLayersHome()
    {
        if (!_root)
        {
            return;
        }
        const auto children = _root.Children();
        uint32_t at = 0;
        if (_settingsOverlay && !children.IndexOf(_settingsOverlay, at))
        {
            // Its place since _BuildLayout: BELOW the two modals that open over it — the "Claude not detected" gate (built
            // right after it) and the "Specify a model" prompt (appended at its first use) — so either still draws on top.
            // Appended last, it would cover them: the cog's Commands tab's "Specify…" would open UNDER the cog.
            int32_t below = static_cast<int32_t>(children.Size()); // neither in _root: the end
            for (const auto& over : { _claudeMissingOverlay, _specifyModelOverlay })
            {
                uint32_t overAt = 0;
                if (over && children.IndexOf(over, overAt) && static_cast<int32_t>(overAt) < below)
                {
                    below = static_cast<int32_t>(overAt);
                }
            }
            _MoveSettingsLayer(_settingsOverlay, _root, below);
        }
        if (_specifyModelOverlay && !children.IndexOf(_specifyModelOverlay, at))
        {
            // The prompt the cog opened over itself while it was over the window: back to its usual place, the end.
            _MoveSettingsLayer(_specifyModelOverlay, _root, static_cast<int32_t>(children.Size()));
        }
    }

    winrt::Windows::UI::Xaml::XamlRoot AgentManagerContent::_DialogXamlRoot() const
    {
        if (_settingsOverlay && _SettingsForeignHost())
        {
            if (const auto root = _settingsOverlay.XamlRoot())
            {
                return root; // the cog over the window is in the live tree; _root usually is not (the page is hidden)
            }
        }
        return _root ? _root.XamlRoot() : nullptr;
    }

    void AgentManagerContent::_PlaceSpecifyModelLayer()
    {
        if (!_specifyModelOverlay)
        {
            return;
        }
        if (const auto host = _SettingsForeignHost())
        {
            _MoveSettingsLayer(_specifyModelOverlay, host, -1); // over the cog, in the window's panel
            return;
        }
        if (_root)
        {
            uint32_t at = 0;
            if (!_root.Children().IndexOf(_specifyModelOverlay, at))
            {
                // Left in the window's panel by an earlier stay over the window: home, at the end (over the page and the cog).
                _MoveSettingsLayer(_specifyModelOverlay, _root, -1);
            }
        }
    }

    Control AgentManagerContent::_SettingsKeyboardTarget() const
    {
        const auto count = static_cast<int>(_settingsTabButtons.size());
        if (_settingsActiveTab >= 0 && _settingsActiveTab < count && _settingsTabButtons[static_cast<size_t>(_settingsActiveTab)])
        {
            return _settingsTabButtons[static_cast<size_t>(_settingsActiveTab)];
        }
        for (const auto& button : _settingsTabButtons)
        {
            if (button)
            {
                return button;
            }
        }
        return nullptr;
    }

    void AgentManagerContent::_QueueSettingsKeyboardIn()
    {
        if (!_dispatcher)
        {
            return;
        }
        // Weak: the tick may run after the window closed. TryEnqueue's refusal (a queue shutting down) just drops the focus move.
        _dispatcher.TryEnqueue([weak = get_weak()]() {
            const auto self = weak.get();
            if (!self)
            {
                return;
            }
            try
            {
                // Asked again at the tick: a close or a park since the open ends the stay, and the keyboard then stays where
                // those put it.
                if (const auto target = self->SettingsOverWindowFocusTarget())
                {
                    if (!target.Focus(FocusState::Programmatic))
                    {
                        AppendStateLog(L"hooks.log", L"[focus] Agentmaster settings over the tab: its top tab refused the keyboard (the terminal column's guard still keeps it from the terminal)\n");
                    }
                }
            }
            catch (...)
            {
                // A throw escaping a dispatcher item is a crash: contained. The guard still keeps the terminal from taking
                // the keyboard. Rule #18.
                AgentLogCaughtException(L"_QueueSettingsKeyboardIn: the keyboard into the cog over the tab");
            }
        });
    }

    std::vector<std::wstring> AgentManagerContent::_BundledModsOffFromSwitches() const
    {
        std::vector<std::wstring> off;
        // Keep the stored names this build does not ship (no switch here stands for them): a mod a newer build ships and
        // the user turned off there stays off when an older build's cog is saved (PERSISTENCE.md §17's rule for state).
        for (const auto& name : _appSettings.bundledModsOff)
        {
            bool shipped = false;
            for (const auto& [modName, modSwitch] : _setBundledMods)
            {
                shipped = shipped || ::CompareStringOrdinal(name.c_str(), -1, modName.c_str(), -1, TRUE) == CSTR_EQUAL;
            }
            if (!shipped)
            {
                off.push_back(name);
            }
        }
        for (const auto& [modName, modSwitch] : _setBundledMods)
        {
            if (!modSwitch.IsOn())
            {
                off.push_back(modName);
            }
        }
        return off;
    }

    void AgentManagerContent::_RefreshBundledModsStatus()
    {
        if (!_setBundledModsStatus)
        {
            return;
        }
        try
        {
            // A preview, not a launch: the switches' positions over a copy of the settings, the user and managed scopes
            // only (no folder), and nothing written (the mods' folders are made by the first launch that loads them).
            auto preview = _appSettings;
            preview.bundledModsOff = _BundledModsOffFromSwitches();
            const auto choices = ::Agentmaster::ChooseBundledMods(::Agentmaster::AgentmasterStateDir(), preview, ::Agentmaster::SharedEngine().claudeExePath, {}, false);
            std::wstring text;
            for (const auto& choice : choices)
            {
                text += (text.empty() ? L"" : L"\n") + ::Agentmaster::DescribeBundledModChoice(choice);
            }
            _setBundledModsStatus.Text(winrt::hstring{ text });
        }
        catch (...)
        {
            // The status line is only a description: the switches still save, and every launch decides for itself.
            AgentLogCaughtException(L"cog: the bundled mods' status line");
        }
    }

    void AgentManagerContent::_SaveSettings()
    {
        if (_setSkipPermissions)
        {
            _appSettings.skipPermissions = _setSkipPermissions.IsOn();
        }
        if (_setShimSkipPermissions)
        {
            _appSettings.shimSkipPermissions = _setShimSkipPermissions.IsOn();
        }
        if (_setTrustWorkspace)
        {
            _appSettings.trustWorkspaceOnLaunch = _setTrustWorkspace.IsOn();
        }
        if (_setModel)
        {
            std::wstring m{ _setModel.Text() };
            const auto a = m.find_first_not_of(L" \t");
            const auto b = m.find_last_not_of(L" \t");
            _appSettings.model = (a == std::wstring::npos) ? std::wstring{} : m.substr(a, b - a + 1);
        }
        if (_setLaunchModels)
        {
            // Stored verbatim (the env-editor idiom — ParseLaunchModels handles the TextBox's
            // \r-normalized newlines). A cleared box deliberately stores "" — the submenus then
            // offer just "Default" (Persistence keeps a present-but-empty key, never re-seeds).
            _appSettings.launchModels = std::wstring{ _setLaunchModels.Text() };
        }
        if (_setModelFamilies)
        {
            // Stored verbatim (ParseModelFamilies trims/lowercases at every consumer); a cleared
            // box stores "" — the display sites then fall back to the built-in family list.
            _appSettings.modelFamilies = std::wstring{ _setModelFamilies.Text() };
        }
        if (_setIncludeCoAuthored)
        {
            _appSettings.includeCoAuthoredBy = _setIncludeCoAuthored.IsOn();
        }
        // ENV_VARS.md: global editor -> _appSettings.env; flush the per-directory draft -> dir-env.json.
        _SaveEnvVarsArea();
        _SavePresetsArea(); // PRESETS: launch-presets.json + typed keys into Windows Credential Manager
        if (_setPowerShell7Path)
        {
            // Explorer's "Copy as path" puts quotes around it.
            std::wstring p{ _setPowerShell7Path.Text() };
            const auto first = p.find_first_not_of(L" \t\"");
            const auto last = p.find_last_not_of(L" \t\"");
            _appSettings.powerShell7Path = first == std::wstring::npos ? std::wstring{} : p.substr(first, last - first + 1);
        }
        if (_setClaudeExePath)
        {
            std::wstring p{ _setClaudeExePath.Text() };
            const auto a = p.find_first_not_of(L" \t");
            const auto b = p.find_last_not_of(L" \t");
            _appSettings.claudeExePath = (a == std::wstring::npos) ? std::wstring{} : p.substr(a, b - a + 1);
        }
        // BUNDLED_MODS.md: the switches' off list (unknown names from a newer build kept); the next launch reads it.
        if (!_setBundledMods.empty())
        {
            _appSettings.bundledModsOff = _BundledModsOffFromSwitches();
        }
        if (_setQuestionTools)
        {
            // HOOKS.md "Question tools": stored VERBATIM (the launchModels idiom: blank lines, notes and even refused lines
            // stay, so the box reopens exactly as typed; LexQuestionToolsText decides what applies). A cleared box stores
            // "" (no tool beyond AskUserQuestion), which Persistence keeps and never re-seeds. The settings sink installs
            // it right after this (ApplyQuestionToolsSetting).
            _appSettings.questionTools = std::wstring{ _setQuestionTools.Text() };
        }
        if (_setCleanupDays)
        {
            // ENV_VARS.md §8: write cleanupPeriodDays back to the user's global ~/.claude/settings.json.
            // Blank => remove our key (revert to Claude's 30-day default); a pure non-negative integer => set
            // it; any other text => leave the file untouched. (0 is accepted but is a Claude footgun — the
            // tooltip warns; we don't second-guess a deliberate entry.)
            std::wstring t{ _setCleanupDays.Text() };
            const auto a = t.find_first_not_of(L" \t\r\n");
            const auto b = t.find_last_not_of(L" \t\r\n");
            const std::wstring s = (a == std::wstring::npos) ? std::wstring{} : t.substr(a, b - a + 1);
            if (s.empty())
            {
                ::Agentmaster::SetClaudeCleanupPeriodDays(std::nullopt);
            }
            else
            {
                bool pure = true;
                for (const wchar_t c : s)
                {
                    if (c < L'0' || c > L'9')
                    {
                        pure = false;
                        break;
                    }
                }
                if (pure)
                {
                    int64_t v = 0;
                    for (const wchar_t c : s)
                    {
                        v = v * 10 + static_cast<int64_t>(c - L'0');
                        if (v > 100000000)
                        {
                            v = 100000000; // clamp; cleanupPeriodDays far past ~100y is meaningless
                        }
                    }
                    ::Agentmaster::SetClaudeCleanupPeriodDays(v);
                }
            }
        }
        if (_setDefaultMode)
        {
            // Index contract (see where the combo is built): 1 == Full ("Auto"); 0 — and a combo with
            // nothing selected (-1) — reads Off ("Paused"), the direction in which nothing is sent.
            _appSettings.defaultAutorunnerMode = _setDefaultMode.SelectedIndex() == 1 ? AutorunnerMode::Full : AutorunnerMode::Off;
        }
        if (_setMaxAutoSends)
        {
            const std::wstring t{ _setMaxAutoSends.Text() };
            uint32_t v = 0;
            bool any = false;
            for (const wchar_t c : t)
            {
                if (c >= L'0' && c <= L'9')
                {
                    v = v * 10 + static_cast<uint32_t>(c - L'0');
                    any = true;
                }
            }
            _appSettings.maxAutoSends = (any && v > 0) ? v : 100; // empty/zero/garbage -> default backstop
        }
        if (_setStopOnError)
        {
            _appSettings.stopOnError = _setStopOnError.IsOn();
        }
        if (_setPauseOnHuman)
        {
            _appSettings.pauseOnHumanInput = _setPauseOnHuman.IsOn();
        }
        if (_setPreserveDraft)
        {
            _appSettings.preserveDraftOnSend = _setPreserveDraft.IsOn();
        }
        if (_setDraftSwapCtrlS)
        {
            _appSettings.draftSwapUseCtrlS = _setDraftSwapCtrlS.IsOn();
        }
        if (_setVerifySend)
        {
            _appSettings.verifySendBeforeSubmit = _setVerifySend.IsOn();
        }
        if (_setRestoreDraft)
        {
            _appSettings.restoreDraftOnResume = _setRestoreDraft.IsOn();
        }
        if (_setCarryDraftOnFork)
        {
            _appSettings.carryDraftOnFork = _setCarryDraftOnFork.IsOn(); // PENDING_INPUT.md §11
        }
        if (_setResumeApiErrorTurns)
        {
            _appSettings.resumeApiErrorTurns = _setResumeApiErrorTurns.IsOn(); // HOOKS.md "API-error turns"
        }
        if (_setAutoRestartConnectionLost)
        {
            _appSettings.autoRestartOnConnectionLost = _setAutoRestartConnectionLost.IsOn(); // HOOKS.md "Connection lost mid-response — the automatic restart"
        }
        if (_setWakeStoppedBackgroundWork)
        {
            _appSettings.wakeAfterStoppedBackgroundWork = _setWakeStoppedBackgroundWork.IsOn(); // HOOKS.md "Background work a restart stopped — the wake"
        }
        if (_setSessionsAiPark)
        {
            // SESSIONS.md §9.6: the digits of the box (a blank, a "0" or garbage reads 0, which the clamp turns into the
            // 120-minute default; a value past a day is held at 1440). The same digit reader as the session database's boxes:
            // a number is read up to six digits, so an absurd entry cannot overflow before the clamp sees it.
            uint32_t minutes = 0;
            // Held in a local first: a range-for over a view of the temporary Text() would read a destroyed string (a
            // temporary inside the range expression is not lifetime-extended before C++23).
            const winrt::hstring typed = _setSessionsAiPark.Text();
            for (const wchar_t c : std::wstring_view{ typed })
            {
                if (c >= L'0' && c <= L'9' && minutes < 1000000)
                {
                    minutes = minutes * 10 + static_cast<uint32_t>(c - L'0');
                }
            }
            _appSettings.sessionsAiParkMinutes = ::Agentmaster::ClampSessionsAiParkMinutes(minutes);
        }
        if (_setSessionDbMode)
        {
            // SESSIONS_DB.md: blank / garbage / 0 fall back to each setting's default through the engine's clamps.
            const auto digits = [](const winrt::hstring& text) -> uint32_t {
                uint32_t v = 0;
                for (const wchar_t c : std::wstring_view{ text })
                {
                    if (c >= L'0' && c <= L'9' && v < 1000000)
                    {
                        v = v * 10 + static_cast<uint32_t>(c - L'0');
                    }
                }
                return v;
            };
            const int32_t mode = _setSessionDbMode.SelectedIndex();
            _appSettings.sessionDbMode = mode == 2 ? ::Agentmaster::SessionDbMode::On : mode == 1 ? ::Agentmaster::SessionDbMode::Shadow : ::Agentmaster::SessionDbMode::Off;
            _appSettings.sessionDbRefreshSeconds = ::Agentmaster::ClampSessionDbRefreshSeconds(digits(_setSessionDbRefresh.Text()));
            _appSettings.sessionDbThreads = ::Agentmaster::ClampSessionDbThreads(digits(_setSessionDbThreads.Text()));
            _appSettings.sessionDbMemoryMb = ::Agentmaster::ClampSessionDbMemoryMb(digits(_setSessionDbMemory.Text()));
        }
        if (_setConfirmKill)
        {
            _appSettings.confirmBeforeKill = _setConfirmKill.IsOn();
        }
        if (_setReapOrphans)
        {
            _appSettings.reapOrphanedSessions = _setReapOrphans.IsOn();
        }
        // AGENT_MANAGER.md "The low-RAM park": the digits of each box, at most seven of them so an absurd entry cannot
        // overflow before its clamp sees it (blank / garbage reads 0: the line's "never", the quiet time's 24 hours).
        // Held in a local first: a range-for over a view of the temporary Text() would read a destroyed string.
        const auto lowRamDigits = [](const winrt::hstring& text) -> uint32_t {
            uint32_t v = 0;
            for (const wchar_t c : std::wstring_view{ text })
            {
                if (c >= L'0' && c <= L'9' && v < 1000000)
                {
                    v = v * 10 + static_cast<uint32_t>(c - L'0');
                }
            }
            return v;
        };
        if (_setLowRamParkBelowMb)
        {
            const winrt::hstring typed = _setLowRamParkBelowMb.Text();
            _appSettings.lowRamParkBelowMb = ::Agentmaster::ClampLowRamParkBelowMb(lowRamDigits(typed));
        }
        if (_setLowRamParkIdleHours)
        {
            const winrt::hstring typed = _setLowRamParkIdleHours.Text();
            _appSettings.lowRamParkIdleHours = ::Agentmaster::ClampLowRamParkIdleHours(lowRamDigits(typed));
        }
        if (_setIdleParkAlways)
        {
            _appSettings.idleParkAlways = _setIdleParkAlways.IsOn(); // read live by every window's next check
        }
        if (_setReopenWindows)
        {
            // PERSISTENCE.md §18: the cog owns the setting from engine init on (the startup question wrote it, if at all,
            // before the engine loaded), so the form's value is saved as picked. Index -1 (nothing selected) saves Ask.
            const int32_t reopen = _setReopenWindows.SelectedIndex();
            _appSettings.reopenWindowsAtStart = reopen == 1 ? ::Agentmaster::ReopenWindowsAtStart::ReopenAll :
                                                reopen == 2 ? ::Agentmaster::ReopenWindowsAtStart::OneWindow :
                                                              ::Agentmaster::ReopenWindowsAtStart::Ask;
        }
        if (_setSoftwareRendering)
        {
            _appSettings.softwareRendering = _setSoftwareRendering.IsOn(); // RENDERING.md — applied live by the page's settings sink
        }
        // RENDERING.md §4c ("Hidden tabs"): read even while disabled (pause off) — the controls still
        // hold the user's stored preference, which must survive a Save (the _setInferGitRoot rule).
        // Applied live by the page's settings sink (_ApplyHiddenRenderingSetting).
        if (_setPauseHiddenTerminals)
        {
            _appSettings.pauseHiddenTerminals = _setPauseHiddenTerminals.IsOn();
        }
        if (_setReleaseHiddenDevices)
        {
            _appSettings.releaseHiddenTerminalDevices = _setReleaseHiddenDevices.IsOn();
        }
        if (_setReleaseHiddenSeconds)
        {
            _appSettings.releaseHiddenTerminalDevicesAfterSeconds = ReadHiddenReleaseSecondsBox(_setReleaseHiddenSeconds);
        }
        // NOTIFICATIONS tab. The checkboxes are read even while disabled (master off) — like
        // _setInferGitRoot, they still hold the user's stored preference, and dropping them here
        // would silently reset a mute to the default. IsChecked is an IReference<bool>; a null
        // (indeterminate — not reachable from the UI, two-state boxes) reads as unchecked.
        if (_setNotifyEnabled)
        {
            _appSettings.notificationsEnabled = _setNotifyEnabled.IsOn();
        }
        if (_setNotifyWaiting)
        {
            _appSettings.notifyOnWaiting = _setNotifyWaiting.IsChecked() && _setNotifyWaiting.IsChecked().Value();
        }
        if (_setNotifyNeedsApproval)
        {
            _appSettings.notifyOnNeedsApproval = _setNotifyNeedsApproval.IsChecked() && _setNotifyNeedsApproval.IsChecked().Value();
        }
        if (_setNotifyIdle)
        {
            _appSettings.notifyOnIdle = _setNotifyIdle.IsChecked() && _setNotifyIdle.IsChecked().Value();
        }
        if (_setNotifyDone)
        {
            _appSettings.notifyOnDone = _setNotifyDone.IsChecked() && _setNotifyDone.IsChecked().Value();
        }
        if (_setNotifyError)
        {
            _appSettings.notifyOnError = _setNotifyError.IsChecked() && _setNotifyError.IsChecked().Value();
        }
        if (_setNotifySuppressFocused)
        {
            _appSettings.notifySuppressFocused = _setNotifySuppressFocused.IsOn();
        }
        if (_setNotifySound)
        {
            _appSettings.notifySound = _setNotifySound.IsOn();
        }
        // NOTIFICATIONS.md §11: the style, the summary and its model — read back even while greyed (they still hold the user's
        // stored choice, the checkboxes' rule above).
        if (_setNotifyStyle)
        {
            // The list's order is the style's: 0 card, 1 Windows with the icon, 2 the original Windows notification (anything
            // else, e.g. no selection, saves the default card).
            const auto index = _setNotifyStyle.SelectedIndex();
            _appSettings.notificationStyle = std::wstring{ ::Agentmaster::NotificationStyleToken(index == 1 ? ::Agentmaster::NotificationStyle::Windows :
                                                                                                 index == 2 ? ::Agentmaster::NotificationStyle::WindowsOriginal :
                                                                                                              ::Agentmaster::NotificationStyle::Card) };
        }
        if (_setNotifySummary)
        {
            _appSettings.notifySummary = _setNotifySummary.IsOn();
        }
        if (_setNotifySummaryModel)
        {
            // No selection (-1) reads as the default, like a missing field; the third item writes back the id it shows.
            const int32_t pick = _setNotifySummaryModel.SelectedIndex();
            _appSettings.notifySummaryModel = pick == 1                                         ? std::wstring{ L"claude-sonnet-5-5" } :
                                              (pick == 2 && !_notifySummaryModelCustom.empty()) ? _notifySummaryModelCustom :
                                                                                                  std::wstring{ ::Agentmaster::kNotifySummaryDefaultModel };
        }
        if (_setMsgEnabled)
        {
            // MESSAGING.md: the form's fields. The TOKEN is committed by _SaveSettings (Credential Manager, before the
            // settings sink runs, so the service's Apply finds it).
            _appSettings.messagingEnabled = _setMsgEnabled.IsOn();
            std::wstring owner;
            for (const wchar_t c : std::wstring_view{ _setMsgOwner.Text() })
            {
                if (c >= L'0' && c <= L'9' && owner.size() < 20)
                {
                    owner += c;
                }
            }
            _appSettings.messagingTelegramOwnerId = owner;
            uint32_t grace = 0;
            bool any = false;
            for (const wchar_t c : std::wstring_view{ _setMsgGrace.Text() })
            {
                if (c >= L'0' && c <= L'9' && grace < 100000)
                {
                    grace = grace * 10 + static_cast<uint32_t>(c - L'0');
                    any = true;
                }
            }
            _appSettings.messagingIdleGraceMinutes = any ? ::Agentmaster::ClampMessagingIdleGraceMinutes(grace) : 10u;
            // The combo's items, in order (no "off": it fails every request on Claude Code 2.1.310); no selection saves "high".
            const std::wstring words[] = { L"low", L"medium", L"high", L"xhigh", L"max" };
            const int32_t thinkingCount = static_cast<int32_t>(std::size(words));
            const int32_t idx = _setMsgThinking.SelectedIndex();
            _appSettings.messagingSearchThinking = (idx >= 0 && idx < thinkingCount) ? words[idx] : L"high";
            _appSettings.messagingVerbose = _setMsgVerbose.IsOn(); // §21.11
            _appSettings.messagingRichMessages = _setMsgRich.IsOn();
            if (_setMsgCardScreens)
            {
                _appSettings.messagingCardScreenshots = _setMsgCardScreens.IsOn(); // §21.42
            }
            if (_setMsgAllScreenLevel)
            {
                // §21.39: the picked row's word; no pick (an empty box) keeps the built-in default's word, never "".
                const int32_t row = _setMsgAllScreenLevel.SelectedIndex();
                _appSettings.messagingAllScreenLevel = row >= 0 && row < static_cast<int32_t>(std::size(::Agentmaster::Msg::kAllScreenLevels)) ?
                                                           std::wstring{ ::Agentmaster::Msg::kAllScreenLevels[row].word } :
                                                           std::wstring{ ::Agentmaster::Msg::AllScreenLevelWord(::Agentmaster::Msg::kAllScreenDefaultLevel) };
            }
        }
        if (_setTeamsEnabled)
        {
            // TEAMS_CHANNEL.md §10: the fields as typed; the service trims the ids and decodes a channel id copied from a link
            // (TeamsConfigFrom), so a hand-written settings.json is read the same way. A Save restarts the connector only when
            // the channel, the app, the tenant or the Azure CLI switch changed (RestartNeeded).
            _appSettings.teamsEnabled = _setTeamsEnabled.IsOn();
            _appSettings.teamsTeamId = std::wstring{ _setTeamsTeamId.Text() };
            _appSettings.teamsChannelId = std::wstring{ _setTeamsChannelId.Text() };
            _appSettings.teamsClientId = std::wstring{ _setTeamsClientId.Text() };
            // An empty tenant box saves the default, so the file always names one.
            std::wstring tenant{ _setTeamsTenantId.Text() };
            if (tenant.find_first_not_of(L" \t\r\n") == std::wstring::npos)
            {
                tenant = L"organizations";
            }
            _appSettings.teamsTenantId = tenant;
            _appSettings.teamsUseAzureCli = _setTeamsUseAzureCli.IsOn();
            _appSettings.teamsVerbose = _setTeamsVerbose.IsOn();
            _appSettings.teamsForeignMarkers = std::wstring{ _setTeamsMarkers.Text() };
            // §15.4, §15.6 (M16). A control that was not built leaves its setting as it is (a hand-written value stays).
            if (_setTeamsSoleMember)
            {
                _appSettings.teamsSoleMemberConfirmed = _setTeamsSoleMember.IsChecked() && _setTeamsSoleMember.IsChecked().Value();
            }
            if (_setTeamsAllowShared)
            {
                _appSettings.teamsAllowSharedChannel = _setTeamsAllowShared.IsOn();
            }
            if (_setTeamsInbound)
            {
                // The items' order is the setting's three words; no selection (it cannot happen once the cog loaded) keeps "all".
                const int32_t picked = _setTeamsInbound.SelectedIndex();
                _appSettings.teamsInbound = ::Agentmaster::Teams::InboundModeWord(picked == 1 ? ::Agentmaster::Teams::InboundMode::Actions :
                                                                                 picked == 2 ? ::Agentmaster::Teams::InboundMode::None :
                                                                                               ::Agentmaster::Teams::InboundMode::All);
            }
        }
        if (_setMsgFilesMode)
        {
            // §21.32.4: the FILE LINKS settings as typed (trimmed); the service normalizes them and falls back to the defaults
            // for what is not valid, as the preview line said. Applied live by the service's Apply.
            const int32_t m = _setMsgFilesMode.SelectedIndex();
            _appSettings.messagingFileLinksMode = m == 1 ? L"lan" : (m == 2 ? L"hosted" : L"off");
            _appSettings.messagingFileLinkStation = TrimFileLinkBox(std::wstring_view{ _setMsgFilesStation.Text() });
            _appSettings.messagingFileLinkPort = ParseFileLinkPortBox(std::wstring_view{ _setMsgFilesPort.Text() }).value_or(uint16_t{ 0 });
            const int32_t li = _setMsgFilesLanBase ? _setMsgFilesLanBase.SelectedIndex() : -1;
            _appSettings.messagingFileLinkLanBase = li > 0 && static_cast<size_t>(li) < _msgFilesLanUrls.size() ? _msgFilesLanUrls[static_cast<size_t>(li)] : std::wstring{};
            _appSettings.messagingFileLinkHostedBase = TrimFileLinkBox(std::wstring_view{ _setMsgFilesHostedBase.Text() });
            // The box hands back its line breaks as CR; settings.json keeps LF lines.
            std::wstring excluded;
            for (const wchar_t c : std::wstring_view{ _setMsgFilesExclude.Text() })
            {
                if (c == L'\r')
                {
                    excluded += L'\n';
                }
                else if (c != L'\n' || excluded.empty() || excluded.back() != L'\n')
                {
                    excluded += c;
                }
            }
            _appSettings.messagingFileLinksExclude = TrimFileLinkBox(excluded);
        }
        if (_setMsgVoiceEnabled)
        {
            // §21.43: the VOICE NOTES settings as typed (trimmed; the dictionary keeps its lines). The API key goes to Credential
            // Manager only when typed (or removed by "Forget API key"): an empty box keeps the stored key.
            const auto trim = [](std::wstring s) {
                const size_t a = s.find_first_not_of(L" \t\r\n");
                if (a == std::wstring::npos)
                {
                    return std::wstring{};
                }
                return s.substr(a, s.find_last_not_of(L" \t\r\n") - a + 1);
            };
            _appSettings.messagingVoiceEnabled = _setMsgVoiceEnabled.IsOn();
            const int32_t engine = _setMsgVoiceEngine.SelectedIndex();
            _appSettings.voiceEngine = engine == 1 ? L"openai" : (engine == 2 ? L"off" : L"worker");
            _appSettings.voiceWorkerCommand = trim(std::wstring{ _setMsgVoiceCommand.Text() });
            _appSettings.voiceEndpoint = trim(std::wstring{ _setMsgVoiceEndpoint.Text() });
            _appSettings.voiceModel = trim(std::wstring{ _setMsgVoiceModel.Text() });
            _appSettings.voiceLanguage = trim(std::wstring{ _setMsgVoiceLanguage.Text() });
            _appSettings.voiceUseSessionContext = _setMsgVoiceContext.IsOn();
            _appSettings.voiceDictionary = trim(std::wstring{ _setMsgVoiceDictionary.Text() });
            _appSettings.voiceEchoTranscript = _setMsgVoiceEcho.IsOn();
            {
                const std::wstring idle = trim(std::wstring{ _setMsgVoiceIdle.Text() });
                uint32_t minutes = 10; // blank or garbage: the default
                if (!idle.empty() && std::all_of(idle.begin(), idle.end(), [](wchar_t c) { return c >= L'0' && c <= L'9'; }) && idle.size() <= 6)
                {
                    minutes = static_cast<uint32_t>(std::stoul(idle));
                }
                _appSettings.voiceWorkerIdleMinutes = ::Agentmaster::ClampVoiceWorkerIdleMinutes(minutes);
            }
            {
                // No selection (-1) reads as the default, like a missing field; the fourth item writes back the id it shows.
                const int32_t correction = _setMsgVoiceCorrection.SelectedIndex();
                _appSettings.voiceCorrectionModel = correction == 1                                         ? L"claude-haiku-5-5" :
                                                    correction == 2                                         ? L"off" :
                                                    (correction == 3 && !_msgVoiceCorrectionCustom.empty()) ? _msgVoiceCorrectionCustom :
                                                                                                              L"claude-sonnet-5-5";
            }
            const std::wstring typedKey{ _setMsgVoiceKey.Password() };
            if (!typedKey.empty())
            {
                ::Agentmaster::Voice::StoreVoiceApiKey(::Agentmaster::AgentmasterStateDir(), typedKey);
                _setMsgVoiceKey.Password(L"");
            }
            else if (_msgForgetVoiceKey)
            {
                ::Agentmaster::Voice::StoreVoiceApiKey(::Agentmaster::AgentmasterStateDir(), L"");
            }
            _msgForgetVoiceKey = false;
        }
        if (_setTaskbarUnreadBadge)
        {
            _appSettings.taskbarUnreadBadge = _setTaskbarUnreadBadge.IsOn();
        }
        if (_setTaskbarUnreadFrame)
        {
            _appSettings.taskbarUnreadThumbnailFrame = _setTaskbarUnreadFrame.IsOn();
        }
        // COMMANDS tab (COMMANDS.md §6a): store the /handover-family names NORMALIZED +
        // COLLISION-HEALED (the same ResolveCommandNameTriple the Persistence load applies, so the
        // stored names are always distinct slugs — exactly what the status lines previewed).
        // Applies at the NEXT START (engine init binds + reconciles the definition files then);
        // the engine-owned materialized-name markers are preserved from disk below.
        if (_setCmdHandoverEnabled)
        {
            _appSettings.commandHandoverEnabled = _setCmdHandoverEnabled.IsOn();
        }
        if (_setCmdHandoverHereEnabled)
        {
            _appSettings.commandHandoverHereEnabled = _setCmdHandoverHereEnabled.IsOn();
        }
        if (_setCmdStandbyEnabled)
        {
            _appSettings.commandHandoverStandbyEnabled = _setCmdStandbyEnabled.IsOn();
        }
        if (_setCmdHandoverName && _setCmdHandoverHereName && _setCmdStandbyName)
        {
            std::wstring ho{ _setCmdHandoverName.Text() };
            std::wstring hh{ _setCmdHandoverHereName.Text() };
            std::wstring hs{ _setCmdStandbyName.Text() };
            ::Agentmaster::ResolveCommandNameTriple(ho, hh, hs);
            _appSettings.commandHandoverName = ho;
            _appSettings.commandHandoverHereName = hh;
            _appSettings.commandHandoverStandbyName = hs;
        }
        // §6b successor shaping. The model combos map SelectedIndex -> the parallel id vector
        // ([0]/none == "" Default); the regexes store VERBATIM (freeform patterns — RegexUtil
        // guards every use, the status line already warned on invalid), the toggle as-is.
        {
            const auto comboPick = [](const winrt::Windows::UI::Xaml::Controls::ComboBox& combo, const std::vector<std::wstring>& ids) -> std::wstring {
                const int idx = combo ? combo.SelectedIndex() : -1;
                if (idx <= 0 || idx >= static_cast<int>(ids.size()))
                {
                    return {};
                }
                const auto& picked = ids[static_cast<size_t>(idx)];
                // The "Specify..." row is a VERB, not a value — if it is somehow still selected (a
                // prompt dismissed at just the wrong moment), that means "no pick", i.e. Default.
                return picked == kSpecifyModelSentinel ? std::wstring{} : picked;
            };
            if (_setCmdModelHandover)
            {
                _appSettings.commandHandoverSuccessorModel = comboPick(_setCmdModelHandover, _cmdModelIdsHandover);
            }
            if (_setCmdModelHandoverHere)
            {
                _appSettings.commandHandoverHereSuccessorModel = comboPick(_setCmdModelHandoverHere, _cmdModelIdsHandoverHere);
            }
            if (_setCmdModelStandby)
            {
                _appSettings.commandHandoverStandbySuccessorModel = comboPick(_setCmdModelStandby, _cmdModelIdsStandby);
            }
        }
        if (_setCmdTitleFind)
        {
            _appSettings.commandHandoverTitleFindRegex = std::wstring{ _setCmdTitleFind.Text() };
        }
        if (_setCmdTitleReplace)
        {
            _appSettings.commandHandoverTitleReplace = std::wstring{ _setCmdTitleReplace.Text() };
        }
        if (_setCmdFileMatch)
        {
            _appSettings.commandHandoverFileMatchRegex = std::wstring{ _setCmdFileMatch.Text() };
        }
        if (_setCmdDeleteAfter)
        {
            _appSettings.commandHandoverDeleteFileAfterLaunch = _setCmdDeleteAfter.IsOn();
        }
        if (_setCmdDeleteDeadline)
        {
            // The SAME parse the status line shows (blank -> the 24 h default, a typed 0 -> "don't wait").
            _appSettings.commandHandoverDeleteDeadlineMinutes = ReadDeleteDeadlineMinutesBox(_setCmdDeleteDeadline);
        }
        if (_setCmdWritePath)
        {
            // §6c: normalized on the way in (the value is rendered into a one-line markdown
            // instruction), then pushed into the LIVE definition files further below — after the
            // settings sink has persisted them, so a crash between the two can't leave the files
            // describing a location settings.json doesn't hold.
            _appSettings.commandHandoverWritePath = ::Agentmaster::NormalizeCommandWritePath(std::wstring{ _setCmdWritePath.Text() });
        }
        if (_setRenameCommit)
        {
            const int idx = _setRenameCommit.SelectedIndex();
            _appSettings.tabRenameCommitMode = idx == 2 ? TabRenameCommitMode::ClickAwayOrEnter :
                                               idx == 0 ? TabRenameCommitMode::ClickAwayOnly :
                                                          TabRenameCommitMode::ClickAwayOrShiftEnter;
        }
        if (_setWaitingDecayText && _setWaitingNever)
        {
            // "Never" => 0 (never time-decay; stay Waiting until read). Else the TEXTBOX's parsed minutes —
            // the source of truth, which may exceed the slider's 7d max. An unparsable/blank box keeps the
            // prior value rather than corrupting it. Clamp to a generous 365d ceiling, well past the slider.
            if (_setWaitingNever.IsOn())
            {
                _appSettings.waitingForYouTimeoutMinutes = 0;
            }
            else
            {
                uint32_t v = 0;
                if (ParseDurationToMinutes(std::wstring{ _setWaitingDecayText.Text() }, v))
                {
                    if (v < 1)
                    {
                        v = 1;
                    }
                    constexpr uint32_t kMaxWaitingMinutes = 525600; // 365 days
                    if (v > kMaxWaitingMinutes)
                    {
                        v = kMaxWaitingMinutes;
                    }
                    _appSettings.waitingForYouTimeoutMinutes = v;
                }
                // else: unparsable/blank box -> leave _appSettings.waitingForYouTimeoutMinutes untouched.
            }
        }
        if (_setServerCache)
        {
            const std::wstring t{ _setServerCache.Text() };
            uint32_t v = 0;
            bool any = false;
            for (const wchar_t c : t)
            {
                if (c >= L'0' && c <= L'9')
                {
                    v = v * 10 + static_cast<uint32_t>(c - L'0');
                    any = true;
                }
            }
            _appSettings.serverCacheMinutes = (any && v > 0) ? v : 5; // blank/0 -> 5 (the cosmetic default)
        }
        if (_setLaunchDir)
        {
            _appSettings.defaultLaunchDir = std::wstring{ _setLaunchDir.Text() };
        }
        if (_setRecentDirsLimit)
        {
            const std::wstring t{ _setRecentDirsLimit.Text() };
            uint32_t v = 0;
            bool any = false;
            for (const wchar_t c : t)
            {
                if (c >= L'0' && c <= L'9')
                {
                    v = v * 10 + static_cast<uint32_t>(c - L'0');
                    any = true;
                }
            }
            _appSettings.recentDirsLimit = (any && v > 0) ? v : 10; // empty/zero/garbage -> default
        }
        if (_setShowTabCloseButton)
        {
            _appSettings.showTabCloseButton = _setShowTabCloseButton.IsOn();
        }
        if (_setCloseTabOnMiddleClick)
        {
            _appSettings.closeTabOnMiddleClick = _setCloseTabOnMiddleClick.IsOn();
        }
        if (_setShowTabIcon)
        {
            _appSettings.showTabIcon = _setShowTabIcon.IsOn();
        }
        // TAB SIZE: the combos map index -> enum; the sliders already hold in-band integers, but they are
        // clamped + normalized again with the Persistence load's own rules, so what is saved is exactly what
        // the page will apply. The min-width slider is read back even while disabled (Compact): it still
        // holds the user's preference, and dropping it would silently reset it to the default.
        if (_setTabWidthMode)
        {
            const int idx = _setTabWidthMode.SelectedIndex();
            _appSettings.tabWidthMode = idx == 1 ? TabStripWidthMode::Equal :
                                        idx == 2 ? TabStripWidthMode::TitleLength :
                                        idx == 3 ? TabStripWidthMode::Compact :
                                                   TabStripWidthMode::Terminal;
        }
        if (_setTabMinWidth && _setTabMaxWidth)
        {
            uint32_t minWidth = static_cast<uint32_t>(_setTabMinWidth.Value() + 0.5);
            uint32_t maxWidth = static_cast<uint32_t>(_setTabMaxWidth.Value() + 0.5);
            ::Agentmaster::NormalizeTabWidthRange(minWidth, maxWidth);
            _appSettings.tabMinWidth = minWidth;
            _appSettings.tabMaxWidth = maxWidth;
        }
        if (_setTabTitleFontSize)
        {
            _appSettings.tabTitleFontSize = ::Agentmaster::ClampTabTitleFontSize(static_cast<uint32_t>(_setTabTitleFontSize.Value() + 0.5));
        }
        if (_setTabTitleFontWeight)
        {
            const int idx = _setTabTitleFontWeight.SelectedIndex();
            _appSettings.tabTitleFontWeight = idx == 1 ? TabTitleFontWeight::SemiBold :
                                              idx == 2 ? TabTitleFontWeight::Bold :
                                                         TabTitleFontWeight::Normal;
        }
        if (_setTabMinHeight)
        {
            _appSettings.tabMinHeight = ::Agentmaster::ClampTabMinHeight(static_cast<uint32_t>(_setTabMinHeight.Value() + 0.5));
        }
        if (_setTitleNaming)
        {
            // Items: 0 == LastWord (default), 1 == FolderName, 2 == TwoFolders, 3 == Capitals,
            // 4 == Branch, 5 == BranchFolder, 6 == BranchTwoFolders.
            _appSettings.tabTitleNaming = _setTitleNaming.SelectedIndex() == 1 ? TabTitleNaming::FolderName :
                                          _setTitleNaming.SelectedIndex() == 2 ? TabTitleNaming::TwoFolders :
                                          _setTitleNaming.SelectedIndex() == 3 ? TabTitleNaming::Capitals :
                                          _setTitleNaming.SelectedIndex() == 4 ? TabTitleNaming::Branch :
                                          _setTitleNaming.SelectedIndex() == 5 ? TabTitleNaming::BranchFolder :
                                          _setTitleNaming.SelectedIndex() == 6 ? TabTitleNaming::BranchTwoFolders :
                                                                                 TabTitleNaming::LastWord;
        }
        if (_setTitleCase)
        {
            // Items: 0 == Default, 1 == Lowercase, 2 == Uppercase.
            _appSettings.tabTitleCase = _setTitleCase.SelectedIndex() == 1 ? TabTitleCase::Lower :
                                        _setTitleCase.SelectedIndex() == 2 ? TabTitleCase::Upper :
                                                                             TabTitleCase::Default;
        }
        if (_setTitleUnderscores)
        {
            _appSettings.tabTitleSpacesToUnderscores = _setTitleUnderscores.IsOn();
        }
        // AI_TITLES.md: the AI titles' switches and model (read by each launch and each naming call — no live re-apply needed).
        if (_setAiTitleTelegram)
        {
            _appSettings.aiTitleTelegramSessions = _setAiTitleTelegram.IsOn();
        }
        if (_setAiTitleOther)
        {
            _appSettings.aiTitleOtherSessions = _setAiTitleOther.IsOn();
        }
        if (_setAiTitleModel)
        {
            // No selection (-1) reads as the default, like a missing field; the third item writes back the id it shows.
            const int32_t pick = _setAiTitleModel.SelectedIndex();
            _appSettings.aiTitleModel = pick == 1                                   ? std::wstring{ L"claude-haiku-5-5" } :
                                        (pick == 2 && !_aiTitleModelCustom.empty()) ? _aiTitleModelCustom :
                                                                                      std::wstring{ ::Agentmaster::AiTitle::kAiTitleDefaultModel };
        }
        // AI_TITLES.md §7a: the two instructions boxes. A box that still holds the built-in prompt (line breaks and trailing
        // blanks aside) or nothing stores "" — the setting keeps following the built-in prompt, a later build's better wording
        // included; anything else is the user's own system prompt, stored with LF line breaks (AiTitleInstructionsToSave). Read
        // by every naming call fresh: no live re-apply.
        if (_setAiTitleInstructions)
        {
            _appSettings.aiTitleInstructions =
                ::Agentmaster::AiTitle::AiTitleInstructionsToSave(std::wstring_view{ _setAiTitleInstructions.Text() }, ::Agentmaster::AiTitle::AiTitleSystemPrompt());
        }
        if (_setAiRetitleInstructions)
        {
            _appSettings.aiRetitleInstructions =
                ::Agentmaster::AiTitle::AiTitleInstructionsToSave(std::wstring_view{ _setAiRetitleInstructions.Text() }, ::Agentmaster::AiTitle::AiRetitleSystemPrompt());
        }
        if (_setFavoriteIcon)
        {
            // Items: 0 == Crown (default), 1 == Star.
            _appSettings.favoriteIcon = _setFavoriteIcon.SelectedIndex() == 1 ? FavoriteIcon::Star : FavoriteIcon::Crown;
        }
        if (_setSidePanelCard)
        {
            // Items: 0 == Cognac & Cream (default), 1 == Charcoal & Silver; no selection (-1) reads as the default.
            _appSettings.sidePanelCardLeather = _setSidePanelCard.SelectedIndex() == 1 ? SidePanelCardLeather::Charcoal : SidePanelCardLeather::Cognac;
        }
        if (_setMaxTags)
        {
            const std::wstring t{ _setMaxTags.Text() };
            uint32_t v = 0;
            for (const wchar_t c : t)
            {
                if (c >= L'0' && c <= L'9' && v < 1000)
                {
                    v = v * 10 + static_cast<uint32_t>(c - L'0');
                }
            }
            _appSettings.maxTags = ClampMaxTags(v); // blank/0 -> 20 (default), >40 -> 40
        }
        if (_setTooltipTagsOpacity)
        {
            // The slider is 10..100(%); store 0..1, clamped (shared with the Persistence load).
            _appSettings.tooltipTagsOpacity = ClampTooltipTagsOpacity(_setTooltipTagsOpacity.Value() / 100.0);
        }
        if (_setTabColorMode)
        {
            // Items: 0 == WorkingDirectory (default), 1 == Individual, 2 == InferredWorkingDirectory, 3 == NoColor.
            _appSettings.tabColorMode = _setTabColorMode.SelectedIndex() == 1 ? TabColorMode::Individual :
                                        _setTabColorMode.SelectedIndex() == 2 ? TabColorMode::InferredWorkingDirectory :
                                        _setTabColorMode.SelectedIndex() == 3 ? TabColorMode::NoColor :
                                                                                TabColorMode::WorkingDirectory;
        }
        if (_setInferGitRoot)
        {
            // Read back even while disabled (mode != Inferred): the toggle still holds the user's
            // stored preference, and dropping it here would silently reset it to the default.
            _appSettings.inferGitRoot = _setInferGitRoot.IsOn();
        }
        if (_setFlashRingPicker)
        {
            // The picker always yields a valid Color; store it as "#AARRGGBB" (opacity in the alpha byte).
            _appSettings.flashRingColor = FormatArgbHexColor(_setFlashRingPicker.Color());
        }
        if (_setPendingLightPicker)
        {
            _appSettings.pendingDotsLightColor = FormatArgbHexColor(_setPendingLightPicker.Color()); // pending dots on a DARK bg
        }
        if (_setPendingDarkPicker)
        {
            _appSettings.pendingDotsDarkColor = FormatArgbHexColor(_setPendingDarkPicker.Color()); // pending dots on a LIGHT bg
        }
        if (_overlayOpacityTrack)
        {
            // The dual-thumb slider already keeps rest <= hover (drag clamps); store both verbatim.
            _appSettings.tabOverlayRestOpacity = _overlayRestVal;
            _appSettings.tabOverlayHoverOpacity = _overlayHoverVal;
        }
        if (_setDebugMode && !::Agentmaster::Profiles::IsDevPackage())
        {
            // DEVELOPER: the form owns debugMode — but only when it is user-controllable. On a Dev build the
            // toggle is a disabled always-on indicator (see _ShowSettings), so never write its forced value
            // back (that would spuriously persist debugMode=true). The durable --debug twin; applies next start.
            _appSettings.debugMode = _setDebugMode.IsOn();
        }
        // Preserve fields owned by out-of-cog UI actions, freshest from disk (the page's settings handler
        // does the same for hiddenSessionIds/showSummaryPanel): the summary panel SIZE (width/height
        // fractions, TAB_OVERLAY.md) is written by the panel's resize grips, not this form, so a form Save
        // must not regress a resize done since the modal was seeded (incl. from another window). The
        // updater's state (Updater.h) is likewise written outside this form — skip/postpone by the
        // prompt's JSON RMW, allowUpdatePrerelease by the switch's own INSTANT-APPLY RMW — so preserve
        // all three (a stale form copy must never overwrite a flip made since the modal was seeded).
        {
            const auto disk = ::Agentmaster::LoadAppSettings();
            _appSettings.summaryPanelWidthFraction = disk.summaryPanelWidthFraction;
            _appSettings.summaryPanelHeightFraction = disk.summaryPanelHeightFraction;
            _appSettings.summaryPanelWrapNewlines = disk.summaryPanelWrapNewlines; // wrap-line toggle (panel times bar), out-of-cog UI action
            _appSettings.summaryPanelShowHistory = disk.summaryPanelShowHistory; // ⏮ whole-conversation toggle (panel times bar), out-of-cog UI action
            _appSettings.tabColorPickerCustomOpen = disk.tabColorPickerCustomOpen; // tab color picker Custom-panel expansion, written by the flyout's own RMW
            _appSettings.tabColorPickerAdvancedOpen = disk.tabColorPickerAdvancedOpen; // ditto for the picker's More/Less "advanced" inputs
            _appSettings.transcriptOverlayLevel = disk.transcriptOverlayLevel; // the transcript overlay's last-picked level, written by the overlay's own RMW
            _appSettings.transcriptOverlayWrapLines = disk.transcriptOverlayWrapLines; // the transcript overlay's ↵ line-wrap toggle, written by the overlay's own RMW
            _appSettings.transcriptOverlayShowChain = disk.transcriptOverlayShowChain; // the transcript overlay's chain toggle, written by the overlay's own RMW (TRANSCRIPT_OVERLAY.md §3p)
            _appSettings.transcriptOverlayFullScreen = disk.transcriptOverlayFullScreen; // the transcript overlay's ⛶ full-screen toggle, written by the overlay's own RMW (TRANSCRIPT_OVERLAY.md §3n)
            _appSettings.transcriptOverlayDiffShowTemp = disk.transcriptOverlayDiffShowTemp; // the Diff tab's temp button, written by the overlay's own RMW (TRANSCRIPT_OVERLAY.md §3l "Temp files")
            _appSettings.transcriptOverlayDiffSyncOutline = disk.transcriptOverlayDiffSyncOutline; // the Diff tab's sync button, the overlay's own RMW (TRANSCRIPT_OVERLAY.md §3l "Scroll sync")
            _appSettings.transcriptOverlayDiffOutlineWidth = disk.transcriptOverlayDiffOutlineWidth; // the Diff outline's dragged width, the overlay's own RMW
            _appSettings.transcriptOverlayCodeTheme = disk.transcriptOverlayCodeTheme; // the code highlighting theme, the overlay's own RMW (TRANSCRIPT_OVERLAY.md §3o)
            // The transcript overlay's three box tabs' ticked boxes (TRANSCRIPT_OVERLAY.md §3j), written by the overlay's own RMW on every click.
            _appSettings.transcriptOverlayCustomBoxes = disk.transcriptOverlayCustomBoxes;
            _appSettings.transcriptOverlayUserOnlyBoxes = disk.transcriptOverlayUserOnlyBoxes;
            _appSettings.transcriptOverlayAssistantOnlyBoxes = disk.transcriptOverlayAssistantOnlyBoxes;
            _appSettings.launcherKind = disk.launcherKind; // the kind the launcher card opens on, written by the card's own RMW (TAB_STRIP.md "The + button: the launcher")
            _appSettings.sessionsAiThinkingLevel = disk.sessionsAiThinkingLevel; // the Sessions AI search's thinking level, written by the page's own RMW
            _appSettings.allowUpdatePrerelease = disk.allowUpdatePrerelease; // updater pre-release opt-in (instant-applied by the switch itself)
            _appSettings.allowUpdateNightly = disk.allowUpdateNightly; // updater NIGHTLY opt-in (instant-applied by its warning-gated switch)
            _appSettings.updateSkippedVersion = disk.updateSkippedVersion; // updater "Skip this version" (out-of-cog JSON RMW)
            _appSettings.updatePostponedUntilUnixMs = disk.updatePostponedUntilUnixMs; // updater "Postpone N days" (out-of-cog JSON RMW)
            _appSettings.envDefaultsVersion = disk.envDefaultsVersion; // shipped-default seed marker (engine-init, out-of-cog) — a Save must never reset it (would re-add a deleted default)
            _appSettings.claudeCleanupDaysSeeded = disk.claudeCleanupDaysSeeded; // shipped-default seed marker (engine-init, out-of-cog)
            _appSettings.commandHandoverMaterializedName = disk.commandHandoverMaterializedName; // engine-owned reality: which name's definition file the last init wrote (COMMANDS.md §6a) — a Save must never rewrite history
            _appSettings.commandHandoverHereMaterializedName = disk.commandHandoverHereMaterializedName; // ditto for the in-place twin
            _appSettings.commandHandoverStandbyMaterializedName = disk.commandHandoverStandbyMaterializedName; // ditto for the §5b standby member
            // Side panel: written by the panel's own splitter/collapse/"Sum"/dock RMWs, never this form —
            // preserve every one so a Save can't regress an adjustment made since the modal opened.
            _appSettings.sidePanelOnLeft = disk.sidePanelOnLeft;
            _appSettings.sidePanelWidthFraction = disk.sidePanelWidthFraction;
            _appSettings.sidePanelSplitFraction = disk.sidePanelSplitFraction;
            _appSettings.sidePanelCollapsed = disk.sidePanelCollapsed;
            _appSettings.sidePanelSummaryHidden = disk.sidePanelSummaryHidden; // the header "Sum" toggle's own RMW — this form never edits it
            _appSettings.sidePanelAiMode = disk.sidePanelAiMode; // the filter box's "AI" toggle's own RMW (SIDE_PANEL.md §2h) — this form never edits it
            _appSettings.sidePanelHistory = disk.sidePanelHistory; // the header "Sess" toggle's own RMW (SIDE_PANEL.md §2r) — this form never edits it
            _appSettings.sidePanelHistoryScopes = disk.sidePanelHistoryScopes; // the Sess hover panel's scopes — written by their own RMW, never this form
            _appSettings.sidePanelScrollToSelectedTab = disk.sidePanelScrollToSelectedTab; // the header ⌖ toggle's own RMW — this form never edits it
            _appSettings.sidePanelFilterSections = disk.sidePanelFilterSections; // the funnel panel's expanded sections: a section header's own RMW (SIDE_PANEL.md §2l) — this form never edits it
            _appSettings.powerShell7AskAtStart = disk.powerShell7AskAtStart; // the PowerShell 7 question's own "Not now" (POWERSHELL7.md)
            _appSettings.autoHideTabRow = disk.autoHideTabRow; // the auto-hiding tab row: its switch here and the strip's ▾ menu item are instant-apply writers (TerminalPage::_SetTabRowAutoHide) — this form's Save never writes it
        }
        // MESSAGING.md: commit the bot token to Windows Credential Manager BEFORE the sink runs, so the engine
        // service's Apply (called by the page's settings handler) finds the new token. A typed token replaces the
        // stored one; "Forget token" removes it; an empty box with no forget keeps it. Never logged, never in a file.
        if (_setMsgToken)
        {
            const std::wstring typed{ _setMsgToken.Password() };
            const std::wstring profile = ::Agentmaster::AgentmasterStateDir();
            if (!typed.empty() && typed.find_first_not_of(L" \t\r\n") != std::wstring::npos)
            {
                if (!::Agentmaster::Msg::MessagingService::StoreToken(profile, typed))
                {
                    ::Agentmaster::LogNav(L"messaging token store FAILED (Credential Manager refused)");
                }
                else
                {
                    ::Agentmaster::LogNav(L"messaging token stored");
                }
                _setMsgToken.Password(L"");
            }
            else if (_msgForgetToken)
            {
                ::Agentmaster::Msg::MessagingService::ClearToken(profile);
                ::Agentmaster::LogNav(L"messaging token forgotten");
            }
            _msgForgetToken = false;
        }
        if (_setMsgSecretaryToken)
        {
            // §21.11: the SECRETARY bot's token, the same way: a typed token replaces the stored one, "Forget" removes it. The
            // service's Apply compares it with the token it started with and restarts the bot when it changed.
            const std::wstring typed{ _setMsgSecretaryToken.Password() };
            const std::wstring profile = ::Agentmaster::AgentmasterStateDir();
            if (!typed.empty() && typed.find_first_not_of(L" \t\r\n") != std::wstring::npos)
            {
                ::Agentmaster::LogNav(::Agentmaster::Msg::MessagingService::StoreSecretaryToken(profile, typed) ? L"messaging secretary token stored" :
                                                                                                                   L"messaging secretary token store FAILED (Credential Manager refused)");
                _setMsgSecretaryToken.Password(L"");
            }
            else if (_msgForgetSecretaryToken)
            {
                ::Agentmaster::Msg::MessagingService::ClearSecretaryToken(profile);
                ::Agentmaster::LogNav(L"messaging secretary token forgotten");
            }
            _msgForgetSecretaryToken = false;
        }
        if (_settingsSink)
        {
            // Nav audit: the user saved the global Settings (cog) — the one consequential cog action; it
            // governs every future session. Record the most behavior-impacting fields (the rest persist to
            // settings.json, the durable record).
            ::Agentmaster::LogNav(std::wstring{ L"settings-save skipPerms=" } + (_appSettings.skipPermissions ? L"1" : L"0") +
                                  L" shimSkipPerms=" + (_appSettings.shimSkipPermissions ? L"1" : L"0") +
                                  L" pwsh7=" + (_appSettings.powerShell7Path.empty() ? std::wstring{ L"(auto)" } : _appSettings.powerShell7Path) +
                                  L" trustWorkspace=" + (_appSettings.trustWorkspaceOnLaunch ? L"1" : L"0") +
                                  L" model=" + (_appSettings.model.empty() ? std::wstring{ L"(default)" } : _appSettings.model) +
                                  L" autorunner=" + ::Agentmaster::AutorunnerModeLabel(_appSettings.defaultAutorunnerMode) + /* the machine word: Off / Full */
                                  L" claudeExe=" + (_appSettings.claudeExePath.empty() ? std::wstring{ L"(auto)" } : _appSettings.claudeExePath) +
                                  L" softwareRendering=" + (_appSettings.softwareRendering ? L"1" : L"0") + /* RENDERING.md — the whole fleet's renderer */
                                  L" pauseHidden=" + (_appSettings.pauseHiddenTerminals ? L"1" : L"0") + /* RENDERING.md §4c */
                                  L" releaseHidden=" + (_appSettings.releaseHiddenTerminalDevices ? std::to_wstring(_appSettings.releaseHiddenTerminalDevicesAfterSeconds) + L"s" : std::wstring{ L"off" }) +
                                  L" handover=" + (_appSettings.commandHandoverEnabled ? (L"/" + _appSettings.commandHandoverName) : std::wstring{ L"off" }) +
                                  L" here=" + (_appSettings.commandHandoverHereEnabled ? (L"/" + _appSettings.commandHandoverHereName) : std::wstring{ L"off" }) /* both apply at next start (COMMANDS.md §6a) */ +
                                  L" modsOff=" + [this] {
                                      // BUNDLED_MODS.md: which bundled mods new Claude tabs start without ("none" = all load).
                                      std::wstring names;
                                      for (const auto& name : _appSettings.bundledModsOff)
                                      {
                                          names += (names.empty() ? L"" : L",") + name;
                                      }
                                      return names.empty() ? std::wstring{ L"none" } : names;
                                  }());
            _settingsSink(_appSettings); // page persists + applies to future spawns
        }
        // Native-exe-only policy: re-resolve the claude.exe now, so a changed/cleared override (or a
        // freshly-installed binary) takes effect this run — no restart needed (RefreshClaudeExe updates
        // the shared engine's cached path; ClaudeAvailable() flips accordingly).
        ::Agentmaster::RefreshClaudeExe(_appSettings.claudeExePath);
        // COMMANDS.md §6c: push the handover WRITE LOCATION into the live definition files, so the
        // next /handover writes where the box says — no restart. Runs AFTER the sink persisted
        // settings.json (the files must never describe a location the settings don't hold) and only
        // rewrites definitions we RECOGNIZE: a hand-edited one stays frozen (the tab's state line
        // says so, and its Reinstall button is the explicit way out). Names/enables are NOT applied
        // here — a rename stays restart-applied so the file and its CommandWatch binding can never
        // disagree mid-run (§6a). Best-effort: a failed write is logged by the writer itself.
        ::Agentmaster::RefreshHandoverCommandWritePath(_appSettings);
        _HideSettings();
    }

    // === ENV_VARS.md: the "Environment variables" area (Global / Per-directory two-tab editor) ===========
    // The plumbing already merges global + per-dir at spawn (ResolveSessionEnv); this is the editor.

    void AgentManagerContent::_BuildEnvVarsArea(const StackPanel& panel)
    {
        // Section header (a styled separator, matching the other sections in the tab).
        panel.Children().Append(SettingsSeparator(L"ENVIRONMENT VARIABLES"));

        // Tab toggle: [ Global ][ Per-directory ] — two Buttons swapping the two panels (the LOCAL/GLOBAL
        // scope-toggle idiom; not a Pivot, which themes unreliably under XAML Islands).
        auto tabs = StackPanel{};
        tabs.Orientation(Orientation::Horizontal);
        tabs.Spacing(0);
        tabs.Margin(Thickness{ 0, 2, 0, 4 });
        _setEnvTabGlobal = Button{};
        _setEnvTabGlobal.Content(box_value(L"Global"));
        _setEnvTabGlobal.FontSize(12);
        _setEnvTabGlobal.Padding(Thickness{ 12, 2, 12, 2 });
        _setEnvTabGlobal.BorderThickness(Thickness{ 0, 0, 0, 0 });
        AgentSetTip(_setEnvTabGlobal, L"Variables applied to EVERY session (Claude and Codex), in every directory.");
        _setEnvTabGlobal.Click([this](const IInspectable&, const RoutedEventArgs&) { _SwitchEnvTab(false); });
        _setEnvTabDir = Button{};
        _setEnvTabDir.Content(box_value(L"Per-directory"));
        _setEnvTabDir.FontSize(12);
        _setEnvTabDir.Padding(Thickness{ 12, 2, 12, 2 });
        _setEnvTabDir.BorderThickness(Thickness{ 0, 0, 0, 0 });
        AgentSetTip(_setEnvTabDir, L"Variables added only for sessions launched in a chosen working directory \x2014 they OVERRIDE a Global variable of the same name.");
        _setEnvTabDir.Click([this](const IInspectable&, const RoutedEventArgs&) { _SwitchEnvTab(true); });
        tabs.Children().Append(_setEnvTabGlobal);
        tabs.Children().Append(_setEnvTabDir);
        panel.Children().Append(tabs);

        // A multi-line NAME=VALUE editor, monospaced; its OWN border is suppressed so the wrapping Border
        // (recolored by the live lexer) is the status indicator.
        const auto makeEditor = [](TextBox& box) {
            box = TextBox{};
            box.AcceptsReturn(true);
            box.TextWrapping(TextWrapping::Wrap);
            box.FontFamily(FontFamily{ L"Consolas" });
            box.FontSize(12);
            box.MinHeight(84);
            box.MaxHeight(168);
            box.BorderThickness(Thickness{ 0, 0, 0, 0 });
            ScrollViewer::SetVerticalScrollBarVisibility(box, ScrollBarVisibility::Auto);
        };
        const auto wrapInBorder = [](const TextBox& box, Border& border) {
            border = Border{};
            border.BorderThickness(Thickness{ 1, 1, 1, 1 });
            border.CornerRadius(CornerRadius{ 2, 2, 2, 2 });
            border.BorderBrush(Fill(0x60, 0x80, 0x80, 0x80)); // subtle neutral until the lexer paints it
            border.Child(box);
        };

        // --- Global panel ---
        _envGlobalPanel = StackPanel{};
        _envGlobalPanel.Spacing(2);
        {
            auto hint = Text(L"One NAME=VALUE per line (e.g. HTTPS_PROXY=http://h:8080). Applied to every session.", 11, false, 0.55);
            hint.TextWrapping(TextWrapping::Wrap);
            _envGlobalPanel.Children().Append(hint);
        }
        makeEditor(_setEnv);
        _setEnv.PlaceholderText(L"NAME=VALUE\nNAME=VALUE");
        // The editor has no Header (the tab strip above it is the label), so it names itself.
        AgentSetTitledTip(_setEnv, L"Global environment variables", L"Variables handed to every session Agentmaster launches, Claude and Codex alike, whatever directory it starts in. One NAME=VALUE per line; '#' starts a comment. The border turns green / amber / red as you type, and the line beneath it says what it made of the text.");
        _setEnv.TextChanged([this](const IInspectable&, const TextChangedEventArgs&) { _RefreshEnvLex(false); });
        wrapInBorder(_setEnv, _setEnvBorder);
        _envGlobalPanel.Children().Append(_setEnvBorder);
        _setEnvStatus = Text(L"", 11, false, 0.7);
        _envGlobalPanel.Children().Append(_setEnvStatus);
        panel.Children().Append(_envGlobalPanel);

        // --- Per-directory panel (hidden until its tab is picked) ---
        _envDirPanel = StackPanel{};
        _envDirPanel.Spacing(2);
        _envDirPanel.Visibility(Visibility::Collapsed);
        {
            auto hint = Text(L"Pick a working directory, then add variables for sessions launched there \x2014 they override the Global ones of the same name.  \x25CF = already has variables.", 11, false, 0.55);
            hint.TextWrapping(TextWrapping::Wrap);
            _envDirPanel.Children().Append(hint);
        }
        _setEnvDirFilter = TextBox{};
        _setEnvDirFilter.PlaceholderText(L"type to filter directories\x2026");
        _setEnvDirFilter.FontSize(12);
        _setEnvDirFilter.TextChanged([this](const IInspectable&, const TextChangedEventArgs&) { _RebuildEnvDirList(); });
        _envDirPanel.Children().Append(_setEnvDirFilter);
        _setEnvDirList = ListBox{};
        _setEnvDirList.MaxHeight(120);
        _setEnvDirList.SelectionChanged([this](const IInspectable&, const SelectionChangedEventArgs&) {
            if (!_setEnvDirList)
            {
                return;
            }
            const auto sel = _setEnvDirList.SelectedItem().try_as<ListBoxItem>();
            if (!sel)
            {
                return; // a Clear() during rebuild fires SelectionChanged with no item — keep editing the current dir
            }
            const std::wstring composite{ winrt::unbox_value_or<winrt::hstring>(sel.Tag(), L"") };
            const auto sepPos = composite.find(L'\x1f');
            if (sepPos == std::wstring::npos)
            {
                return;
            }
            _SelectEnvDir(composite.substr(0, sepPos), composite.substr(sepPos + 1));
        });
        _envDirPanel.Children().Append(_setEnvDirList);
        makeEditor(_setEnvDir);
        _setEnvDir.IsEnabled(false);
        _setEnvDir.PlaceholderText(L"select a directory above");
        _setEnvDir.Header(box_value(L"Variables for the selected directory"));
        _setEnvDir.TextChanged([this](const IInspectable&, const TextChangedEventArgs&) { _RefreshEnvLex(true); });
        wrapInBorder(_setEnvDir, _setEnvDirBorder);
        _envDirPanel.Children().Append(_setEnvDirBorder);
        _setEnvDirStatus = Text(L"", 11, false, 0.7);
        _envDirPanel.Children().Append(_setEnvDirStatus);
        panel.Children().Append(_envDirPanel);

        _SwitchEnvTab(false); // start on Global (also styles the tab buttons)
    }

    void AgentManagerContent::_SwitchEnvTab(bool perDir)
    {
        _envTabIsDir = perDir;
        if (_envGlobalPanel)
        {
            _envGlobalPanel.Visibility(perDir ? Visibility::Collapsed : Visibility::Visible);
        }
        if (_envDirPanel)
        {
            _envDirPanel.Visibility(perDir ? Visibility::Visible : Visibility::Collapsed);
        }
        const auto style = [](const Button& b, bool active) {
            if (!b)
            {
                return;
            }
            b.Background(active ? Fill(0xFF, 0x0E, 0x63, 0x9C) : Fill(0x00, 0x00, 0x00, 0x00));
            b.Foreground(active ? Fill(0xFF, 0xFF, 0xFF, 0xFF) : Fill(0xFF, 0xB0, 0xB0, 0xB0));
        };
        style(_setEnvTabGlobal, !perDir);
        style(_setEnvTabDir, perDir);
        if (perDir)
        {
            _RebuildEnvDirList();
        }
    }

    void AgentManagerContent::_RebuildEnvDirList()
    {
        if (!_setEnvDirList)
        {
            return;
        }
        const auto lc = [](std::wstring s) {
            for (auto& c : s)
            {
                if (c >= L'A' && c <= L'Z')
                {
                    c = static_cast<wchar_t>(c - L'A' + L'a');
                }
            }
            return s;
        };
        const auto isBlank = [](const std::wstring& v) {
            for (const wchar_t c : v)
            {
                if (c != L' ' && c != L'\t' && c != L'\r' && c != L'\n')
                {
                    return false;
                }
            }
            return true;
        };

        // Candidates: every live session's working dir UNION every dir already holding env in the draft.
        std::vector<std::pair<std::wstring, std::wstring>> cands; // (NormDirKey, displayPath)
        std::unordered_set<std::wstring> seen;
        if (_registry)
        {
            for (const auto& s : _registry->Snapshot())
            {
                if (s.workingDir.empty())
                {
                    continue;
                }
                const std::wstring key = ::Agentmaster::NormDirKey(s.workingDir);
                if (seen.insert(key).second)
                {
                    cands.emplace_back(key, s.workingDir);
                }
            }
        }
        std::unordered_set<std::wstring> withEnv;
        for (const auto& [k, env] : _dirEnvDraft)
        {
            if (!isBlank(env))
            {
                withEnv.insert(k);
            }
            if (seen.insert(k).second)
            {
                cands.emplace_back(k, k); // no live session in this dir — show the key itself
            }
        }

        const std::wstring filt = lc(std::wstring{ _setEnvDirFilter ? _setEnvDirFilter.Text() : winrt::hstring{} });
        std::vector<std::pair<std::wstring, std::wstring>> shown;
        for (const auto& c : cands)
        {
            if (filt.empty() || lc(c.second).find(filt) != std::wstring::npos)
            {
                shown.push_back(c);
            }
        }
        std::sort(shown.begin(), shown.end(), [&](const auto& a, const auto& b) {
            const bool ea = withEnv.count(a.first) != 0;
            const bool eb = withEnv.count(b.first) != 0;
            if (ea != eb)
            {
                return ea; // dirs that already have env sort first
            }
            return lc(a.second) < lc(b.second);
        });

        _setEnvDirList.Items().Clear();
        for (const auto& [key, disp] : shown)
        {
            ListBoxItem item{};
            const bool has = withEnv.count(key) != 0;
            item.Content(box_value(winrt::hstring{ (has ? std::wstring{ L"\x25CF  " } : std::wstring{ L"     " }) + disp }));
            item.Tag(box_value(winrt::hstring{ key + L"\x1f" + disp })); // (NormDirKey, displayPath) for SelectionChanged
            item.FontSize(12);
            _setEnvDirList.Items().Append(item);
        }
    }

    void AgentManagerContent::_SelectEnvDir(const std::wstring& normKey, const std::wstring& displayPath)
    {
        if (!_setEnvDir)
        {
            return;
        }
        // The previously-edited dir's text is already mirrored into _dirEnvDraft by _RefreshEnvLex(true)
        // (fired on every keystroke), so switching keys loses nothing.
        _envEditingDirKey = normKey;
        std::wstring text;
        for (const auto& [k, env] : _dirEnvDraft)
        {
            if (k == normKey)
            {
                text = env;
                break;
            }
        }
        _setEnvDir.IsEnabled(true);
        _setEnvDir.Header(box_value(winrt::hstring{ L"Variables for: " + displayPath }));
        _setEnvDir.Text(winrt::hstring{ text }); // fires _RefreshEnvLex(true) -> lex + (idempotent) draft upsert under normKey
    }

    void AgentManagerContent::_RefreshEnvLex(bool perDir)
    {
        const auto box = perDir ? _setEnvDir : _setEnv;
        const auto border = perDir ? _setEnvDirBorder : _setEnvBorder;
        const auto status = perDir ? _setEnvDirStatus : _setEnvStatus;
        if (!box)
        {
            return;
        }
        const std::wstring text{ box.Text() };

        // Keep the per-dir draft current as the user types (the global side writes _appSettings only on Save).
        if (perDir && !_envEditingDirKey.empty())
        {
            bool found = false;
            for (auto& [k, env] : _dirEnvDraft)
            {
                if (k == _envEditingDirKey)
                {
                    env = text;
                    found = true;
                    break;
                }
            }
            if (!found)
            {
                _dirEnvDraft.emplace_back(_envEditingDirKey, text);
            }
        }

        const auto res = ::Agentmaster::LexEnvText(text);

        // Same palette as _ValidateLaunchBox: green ok / amber warn / red error; a subtle gray at rest.
        const SolidColorBrush green = Fill(0xFF, 0x4C, 0xAF, 0x50);
        const SolidColorBrush red = Fill(0xFF, 0xE5, 0x39, 0x35);
        const SolidColorBrush amber = Fill(0xFF, 0xDA, 0xA5, 0x20);
        const SolidColorBrush neutral = Fill(0x60, 0x80, 0x80, 0x80);
        const SolidColorBrush dim = Fill(0xFF, 0x99, 0x99, 0x99);

        const bool empty = (res.ok == 0 && res.warn == 0 && res.error == 0);
        if (border)
        {
            const SolidColorBrush bc = empty ? neutral :
                                       res.worst == ::Agentmaster::EnvLineKind::Error ? red :
                                       res.worst == ::Agentmaster::EnvLineKind::Warn  ? amber :
                                                                                        green;
            border.BorderBrush(bc);
        }
        if (status)
        {
            std::wstring msg;
            SolidColorBrush fg = dim;
            if (empty)
            {
                msg = (perDir && _envEditingDirKey.empty()) ? L"Select a directory to edit its variables." : L"No variables.";
            }
            else if (res.error > 0)
            {
                msg = L"\x2715 " + res.firstIssue + L" (line " + std::to_wstring(res.firstIssueLine) + L")";
                fg = red;
            }
            else if (res.warn > 0)
            {
                msg = L"\x26A0 " + std::to_wstring(res.ok) + (res.ok == 1 ? L" variable \x00B7 " : L" variables \x00B7 ") + res.firstIssue + L" (line " + std::to_wstring(res.firstIssueLine) + L")";
                fg = amber;
            }
            else
            {
                msg = L"\x2713 " + std::to_wstring(res.ok) + (res.ok == 1 ? L" variable" : L" variables");
                fg = green;
            }
            status.Text(winrt::hstring{ msg });
            status.Foreground(fg);
        }
    }

    // Agentmaster (tab title naming): re-render the cog's example preview from the CURRENT
    // (unsaved) naming controls — every change of technique / case / underscores re-derives a set
    // of made-up example paths through the REAL 2-arg DeriveSessionTitle, so the preview is exactly
    // what a launch under these picks would name. The examples are chosen so every technique reads
    // visibly different (dotted, one-word camel, spaced, mixed-caps).
    // COMMANDS tab (COMMANDS.md §6a): re-render both /handover-family status lines from the
    // CURRENT (unsaved) control state — the effective (normalized + collision-healed) name each
    // box resolves to, staged against the LIVE state captured at cog open (_cmdLive*, the engine's
    // materialized-name markers; "" == disabled this run). Runs on every keystroke/toggle, so the
    // user sees "what Save will make of this" before saving — including a junk name falling back
    // and a colliding here-name healing to its default.
    void AgentManagerContent::_UpdateCommandsTabStatus()
    {
        // §6c: keep the delete-after controls in step with the write LOCATION. Delete-after is
        // meaningful only for a real folder — a briefing written to the SCRATCHPAD (the default) is
        // already outside the repo and the OS reclaims it — so while the location is the scratchpad
        // the toggle is forced OFF + disabled (and its wait box with it). This is the UI half of the
        // hard invariant; CommandHandoverDeleteEffective enforces the same at the arm site, so even a
        // hand-edited settings.json with the toggle on + scratchpad never deletes. Runs on EVERY
        // refresh — the preset click, a typed path, and the populate seeds all route through here —
        // and BEFORE the early-return so it applies even when the status blocks aren't built.
        if (_setCmdDeleteAfter)
        {
            const bool scratch = !_setCmdWritePath || // an absent box reads as the default (scratchpad)
                ::Agentmaster::CommandWritePathIsScratchpad(std::wstring{ _setCmdWritePath.Text() });
            _setCmdDeleteAfter.IsEnabled(!scratch);
            if (scratch && _setCmdDeleteAfter.IsOn())
            {
                // Re-enters via Toggled -> _UpdateCommandsTabStatus, but IsOn is now false so the
                // set is a no-op there (Toggled fires only on a real change) — no loop.
                _setCmdDeleteAfter.IsOn(false);
            }
            if (_setCmdDeleteDeadline)
            {
                // The wait only matters if a delete can actually happen (a real folder + toggle on).
                _setCmdDeleteDeadline.IsEnabled(!scratch && _setCmdDeleteAfter.IsOn());
            }
        }
        if (!_setCmdHandoverStatus && !_setCmdHandoverHereStatus && !_setCmdStandbyStatus)
        {
            return;
        }
        std::wstring ho = _setCmdHandoverName ? std::wstring{ _setCmdHandoverName.Text() } : std::wstring{ ::Agentmaster::kDefaultHandoverCommandName };
        std::wstring hh = _setCmdHandoverHereName ? std::wstring{ _setCmdHandoverHereName.Text() } : std::wstring{ ::Agentmaster::kDefaultHandoverHereCommandName };
        std::wstring hs = _setCmdStandbyName ? std::wstring{ _setCmdStandbyName.Text() } : std::wstring{ ::Agentmaster::kDefaultHandoverStandbyCommandName };
        // What each box normalizes to ALONE (to tell "fell back because invalid/blank" apart from
        // "fell back because it collides with another command").
        const std::wstring hoAlone = ::Agentmaster::NormalizeCommandName(ho);
        const std::wstring hhAlone = ::Agentmaster::NormalizeCommandName(hh);
        const std::wstring hsAlone = ::Agentmaster::NormalizeCommandName(hs);
        ::Agentmaster::ResolveCommandNameTriple(ho, hh, hs); // the names Save will store
        const bool hoOn = _setCmdHandoverEnabled && _setCmdHandoverEnabled.IsOn();
        const bool hhOn = _setCmdHandoverHereEnabled && _setCmdHandoverHereEnabled.IsOn();
        const bool hsOn = _setCmdStandbyEnabled && _setCmdStandbyEnabled.IsOn();
        const auto lineFor = [](bool enabled, const std::wstring& live, const std::wstring& want, const std::wstring& alone) {
            std::wstring s;
            if (!enabled)
            {
                s = live.empty() ? std::wstring{ L"Disabled." } :
                                   (L"Active as /" + live + L" \x2014 DISABLED after restart.");
            }
            else if (want == live)
            {
                s = L"Active as /" + want + L".";
            }
            else if (live.empty())
            {
                s = L"Disabled this run \x2014 enabled as /" + want + L" after restart.";
            }
            else
            {
                s = L"Active as /" + live + L" \x2192 becomes /" + want + L" after restart.";
            }
            if (enabled && alone != want)
            {
                s += alone.empty() ? L" (blank/invalid name \x2014 falls back to the default)" :
                                     L" (name collides with another command \x2014 falls back)";
            }
            return s;
        };
        if (_setCmdHandoverStatus)
        {
            _setCmdHandoverStatus.Text(winrt::hstring{ lineFor(hoOn, _cmdLiveHandoverName, ho, hoAlone) });
        }
        if (_setCmdHandoverHereStatus)
        {
            _setCmdHandoverHereStatus.Text(winrt::hstring{ lineFor(hhOn, _cmdLiveHandoverHereName, hh, hhAlone) });
        }
        if (_setCmdStandbyStatus)
        {
            _setCmdStandbyStatus.Text(winrt::hstring{ lineFor(hsOn, _cmdLiveStandbyName, hs, hsAlone) });
        }
        // §6b shaping summary — the honesty line under the regex boxes: what the CURRENT (unsaved)
        // patterns will actually do, an INVALID one called out explicitly (the consumers fall back
        // to the shipped behavior rather than break, so the only way the user learns is here).
        if (_setCmdShapingStatus)
        {
            const std::wstring find = _setCmdTitleFind ? std::wstring{ _setCmdTitleFind.Text() } : std::wstring{};
            const std::wstring replace = _setCmdTitleReplace ? std::wstring{ _setCmdTitleReplace.Text() } : std::wstring{};
            const std::wstring fileRe = _setCmdFileMatch ? std::wstring{ _setCmdFileMatch.Text() } : std::wstring{};
            std::wstring t = L"Titles: ";
            if (find.empty())
            {
                t += L"cleared \x2014 built-in \x201C(handover)\x201D naming.";
            }
            else if (!::Agentmaster::RegexIsValid(find))
            {
                t += L"find regex INVALID \x2014 built-in naming applies.";
            }
            else if (find == ::Agentmaster::kDefaultCommandTitleFindRegex && replace == ::Agentmaster::kDefaultCommandTitleReplace)
            {
                t += L"default rule \x2014 \x201C<origin> (handover)\x201D, bumping to (handover 2) on a repeat.";
            }
            else
            {
                t += L"CUSTOM rewrite (a title the pattern doesn't match keeps the built-in naming).";
            }
            t += L"  Files: ";
            if (fileRe.empty())
            {
                t += L"cleared \x2014 built-in \x201Cname contains handover\x201D rule.";
            }
            else if (!::Agentmaster::RegexIsValid(fileRe))
            {
                t += L"match regex INVALID \x2014 the built-in rule applies (re-checked at next start).";
            }
            else if (fileRe == ::Agentmaster::kDefaultCommandFileMatchRegex)
            {
                t += L"default rule \x2014 name contains \x201CHANDOVER-\x201D.";
            }
            else
            {
                t += L"CUSTOM match, strict (no first-markdown fallback) \x2014 applies after restart.";
            }
            // §6c: WHERE the briefings land, spelled out from the SAME renderer the definition file
            // gets — so the line is literally the instruction Claude will read, not a paraphrase.
            const std::wstring loc = _setCmdWritePath ? std::wstring{ _setCmdWritePath.Text() } : std::wstring{};
            t += L"  Location: ";
            t += ::Agentmaster::CommandWritePathIsScratchpad(loc) ?
                     std::wstring{ L"the session scratchpad (temp) \x2014 the default." } :
                     (L"written to " + ::Agentmaster::CommandWritePathPhrase(loc) + L".");
            // §6b delete-after, said out loud: deleting a briefing is the one irreversible thing on
            // this tab, so the effective rule (and the wait budget behind it) is spelled out rather
            // than left to a toggle label + a number box the user has to compose in their head.
            t += L"  Briefings: ";
            if (::Agentmaster::CommandWritePathIsScratchpad(loc))
            {
                // The scratchpad forces delete-after off (the toggle is disabled above) — say why.
                t += L"KEPT \x2014 not deleted (the scratchpad is already outside your repo).";
            }
            else if (!_setCmdDeleteAfter || !_setCmdDeleteAfter.IsOn())
            {
                t += L"KEPT \x2014 never deleted (the default).";
            }
            else
            {
                const uint32_t mins = ReadDeleteDeadlineMinutesBox(_setCmdDeleteDeadline); // the SAME parse the Save applies
                if (mins == 0)
                {
                    t += L"deleted only if the successor is already up (0 min wait) \x2014 otherwise kept.";
                }
                else
                {
                    // Minutes are what the box takes; hours/days are what 1440 actually MEANS.
                    std::wstring human = std::to_wstring(mins) + L" min";
                    if (mins % (24 * 60) == 0)
                    {
                        const uint32_t d = mins / (24 * 60);
                        human += L" = " + std::to_wstring(d) + (d == 1 ? L" day" : L" days");
                    }
                    else if (mins % 60 == 0)
                    {
                        const uint32_t h = mins / 60;
                        human += L" = " + std::to_wstring(h) + (h == 1 ? L" hour" : L" hours");
                    }
                    t += L"deleted once the successor starts, waiting up to " + human + L" for it \x2014 otherwise kept.";
                }
            }
            _setCmdShapingStatus.Text(winrt::hstring{ t });
        }
        // §6c: what the definition FILES on disk are (sampled at cog open / after a Reinstall).
        // A user-owned file is frozen — it keeps whatever instructions it holds, so the settings on
        // this tab that are delivered THROUGH the definition (the location above, and the command's
        // own name) stop applying to it. That must be said out loud, not discovered.
        if (_setCmdDefState)
        {
            const auto label = [](::Agentmaster::ShippedCommandFileState st) -> const wchar_t* {
                switch (st)
                {
                case ::Agentmaster::ShippedCommandFileState::UpToDate:
                    return L"up to date";
                case ::Agentmaster::ShippedCommandFileState::OursStale:
                    return L"managed \x2014 updates on Save";
                case ::Agentmaster::ShippedCommandFileState::UserOwned:
                    return L"EDITED BY YOU \x2014 left alone";
                default:
                    return L"not installed yet";
                }
            };
            std::wstring t = L"handover.md: ";
            t += label(_cmdDefStateHandover);
            t += L"   \x00B7   handover-here.md: ";
            t += label(_cmdDefStateHere);
            t += L"   \x00B7   handover-standby.md: ";
            t += label(_cmdDefStateStandby);
            const bool anyUserOwned = _cmdDefStateHandover == ::Agentmaster::ShippedCommandFileState::UserOwned ||
                                      _cmdDefStateHere == ::Agentmaster::ShippedCommandFileState::UserOwned ||
                                      _cmdDefStateStandby == ::Agentmaster::ShippedCommandFileState::UserOwned;
            t += anyUserOwned ?
                     L"\nAgentmaster never overwrites a definition you edited \x2014 so that file keeps its own instructions and ignores the settings above. Reinstall to take it back." :
                     L"\nAgentmaster keeps these in step with the settings above; a file you edit yourself is never overwritten.";
            _setCmdDefState.Text(winrt::hstring{ t });
        }
    }

    // COMMANDS.md §6c: re-sample the /handover-family definition files from disk. Called at cog
    // OPEN and after a Reinstall — never from the per-keystroke status pass (three file reads +
    // three SHA-256s). Uses the freshest disk settings for the engine-owned materialized NAMES (which
    // file is live) with the location as currently TYPED, so the state answers "what would Save do
    // to the file I'm looking at".
    void AgentManagerContent::_RefreshCommandDefinitionState()
    try
    {
        auto s = ::Agentmaster::LoadAppSettings();
        if (_setCmdWritePath)
        {
            s.commandHandoverWritePath = ::Agentmaster::NormalizeCommandWritePath(std::wstring{ _setCmdWritePath.Text() });
        }
        const auto [ho, hh, hs] = ::Agentmaster::InspectHandoverCommandFiles(s);
        _cmdDefStateHandover = ho;
        _cmdDefStateHere = hh;
        _cmdDefStateStandby = hs;
    }
    catch (...)
    {
        // Never let a disk hiccup take the cog down; the states keep their previous value (the
        // status line then simply shows what the last successful sample said).
        ::Agentmaster::AgentLogCaughtException(L"_RefreshCommandDefinitionState");
    }

    // The SIDE PANEL row's picture of the collapsed card (SIDE_PANEL.md §2q): AgentManagerContent.h has the contract.
    void AgentManagerContent::_UpdateSidePanelCardPreview() noexcept
    {
        if (!_setSidePanelCard || !_setSidePanelCardPreview)
        {
            return;
        }
        try
        {
            // The box's pick, read the way Save reads it (-1, nothing picked yet, is the default).
            const auto leather = _setSidePanelCard.SelectedIndex() == 1 ? SidePanelCardLeather::Charcoal : SidePanelCardLeather::Cognac;
            // The page's display scale, for the grain (one noise value per device pixel of the 2x picture). None before the
            // page is in the tree (the build's own seed): 1, and _ShowSettings paints it again with the real one.
            double scale = 1.0;
            if (const auto root = _setSidePanelCardPreview.XamlRoot())
            {
                const double s = root.RasterizationScale();
                if (s > 0.0 && s < 16.0) // a sane scale only: a broken value must not size the grain bitmap
                {
                    scale = s;
                }
            }
            _setSidePanelCardPreview.Child(AgentBuildLeatherCardPreview(::Agentmaster::SidePanelLeatherSpecFor(leather), 2.0, scale));
        }
        catch (...)
        {
            // The previous picture stays (or none, on the first paint); the pick itself is unaffected — Save reads the box.
            ::Agentmaster::AgentLogCaughtException(L"cog: the collapsed card's preview");
        }
    }

    void AgentManagerContent::_UpdateTitleNamingPreview()
    {
        if (!_titleNamingPreview)
        {
            return;
        }
        ::Agentmaster::TitleNamingOptions opts;
        if (_setTitleNaming)
        {
            // Items: 0 == LastWord (default; also the -1 no-selection build-time state), 1 ==
            // FolderName, 2 == TwoFolders, 3 == Capitals, 4 == Branch, 5 == BranchFolder,
            // 6 == BranchTwoFolders — the same map the seed + Save use.
            opts.naming = _setTitleNaming.SelectedIndex() == 1 ? TabTitleNaming::FolderName :
                          _setTitleNaming.SelectedIndex() == 2 ? TabTitleNaming::TwoFolders :
                          _setTitleNaming.SelectedIndex() == 3 ? TabTitleNaming::Capitals :
                          _setTitleNaming.SelectedIndex() == 4 ? TabTitleNaming::Branch :
                          _setTitleNaming.SelectedIndex() == 5 ? TabTitleNaming::BranchFolder :
                          _setTitleNaming.SelectedIndex() == 6 ? TabTitleNaming::BranchTwoFolders :
                                                                 TabTitleNaming::LastWord;
        }
        if (_setTitleCase)
        {
            opts.caseMode = _setTitleCase.SelectedIndex() == 1 ? TabTitleCase::Lower :
                            _setTitleCase.SelectedIndex() == 2 ? TabTitleCase::Upper :
                                                                 TabTitleCase::Default;
        }
        if (_setTitleUnderscores)
        {
            opts.spacesToUnderscores = _setTitleUnderscores.IsOn();
        }
        // The Branch* techniques consume a branch the CALLER resolves (a real launch reads the
        // dir's .git); these example paths are made-up, so preview with a made-up branch and say
        // so in the block's first line (only when the picked technique actually uses it).
        opts.branch = L"feature/ui";
        static const wchar_t* kExamples[] = {
            L"C:\\repos\\Potato.Tomato.SlangGang",
            L"C:\\work\\PotatoTomato",
            L"D:\\projects\\Potato Tomato Slang",
            L"K:\\source\\PotaTo.Tomato.Slang",
        };
        size_t widest = 0;
        for (const auto* p : kExamples)
        {
            widest = std::max(widest, std::wcslen(p));
        }
        std::wstring text;
        if (::Agentmaster::TitleNamingUsesBranch(opts.naming))
        {
            text = L"(example git branch: feature/ui)";
        }
        for (const auto* p : kExamples)
        {
            std::wstring line{ p };
            line.append(widest - line.size(), L' '); // monospace column so the arrows align
            line += L"  \x2192  ";
            line += ::Agentmaster::DeriveSessionTitle(p, opts);
            if (!text.empty())
            {
                text += L'\n';
            }
            text += line;
        }
        _titleNamingPreview.Text(winrt::hstring{ text });
    }

    void AgentManagerContent::_BuildAiTitleInstructionsBox(const StackPanel& panel, bool retitle, TextBox& box, TextBlock& status)
    {
        box = TextBox{};
        box.Header(winrt::box_value(retitle ? L"AI title instructions \x2014 Telegram's /retitle" : L"AI title instructions \x2014 a new session's first prompt"));
        box.AcceptsReturn(true);
        box.TextWrapping(TextWrapping::Wrap);
        // Prose full of technical words: red squiggles under "emoji" or "Agentmaster" would only pull the eye off the rules.
        box.IsSpellCheckEnabled(false);
        box.FontSize(13);
        // FIXED height (the user's pick "Shown, scrolls"): the header plus ~9 lines of 13-px text; longer text scrolls INSIDE the
        // box, so the tab's own scroller keeps its length whatever the user writes. The Height covers the header too (the
        // TextBox template stacks it above the text area).
        box.Height(220);
        box.MaxLength(static_cast<int32_t>(::Agentmaster::AiTitle::kAiTitleInstructionsMaxChars));
        ScrollViewer::SetVerticalScrollBarVisibility(box, ScrollBarVisibility::Auto);
        AgentSetTip(box, retitle ?
                             L"The whole system prompt of Telegram's /retitle: what the model is told when you ask a running session for a new title. It starts on Agentmaster's own instructions; add your own rules on how to title, or rewrite it. The model also gets the conversation, the folder, the title the tab has now, the default titles, up to 20 titles of your other tabs and your wish \x2014 those are added by Agentmaster and cannot be edited away here.\n\nSaved as your own only when it differs from the default; an emptied box goes back to the default. Applies to the next /retitle." :
                             L"The whole system prompt of the AI title a new session gets at its first prompt: what the model is told. It starts on Agentmaster's own instructions; add your own rules on how to title (a prefix, a language, a length), or rewrite it. The model also gets the folder, the default titles, up to 20 titles of your other tabs as a reference for your style, and the first message \x2014 those are added by Agentmaster and cannot be edited away here.\n\nSaved as your own only when it differs from the default; an emptied box goes back to the default. Applies to the next session named.");
        // Through the page's weak reference, the mods switches' idiom: the box lives in the overlay this page owns, and a handler
        // holding the page strongly would keep it alive.
        box.TextChanged([weak = get_weak()](const IInspectable&, const TextChangedEventArgs&) {
            if (auto self = weak.get())
            {
                self->_RefreshAiTitleInstructionsStatus();
            }
        });
        panel.Children().Append(box);

        // The row under the box: the status line (left, wrapping) and the Reset link (right).
        auto row = Grid{};
        ColumnDefinition cStatus;
        cStatus.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
        ColumnDefinition cReset;
        cReset.Width(GridLengthHelper::FromValueAndType(0, GridUnitType::Auto));
        row.ColumnDefinitions().Append(cStatus);
        row.ColumnDefinitions().Append(cReset);
        // Tucked up under its box: at the panel's 10-DIP spacing the row would read as the next setting's.
        row.Margin(Thickness{ 0, -6, 0, 0 });
        status = Text(L"", 11, false, 0.9);
        status.TextWrapping(TextWrapping::Wrap);
        status.TextTrimming(TextTrimming::None); // Text() trims to one line; this line wraps instead
        Grid::SetColumn(status, 0);
        row.Children().Append(status);
        auto reset = HyperlinkButton{};
        reset.Content(winrt::box_value(L"Reset to the default instructions"));
        reset.Padding(Thickness{ 4, 2, 4, 2 });
        reset.FontSize(12);
        reset.VerticalAlignment(VerticalAlignment::Center);
        AgentSetTip(reset, L"Put Agentmaster's own instructions back in the box above. Nothing is written until you press Save; Cancel discards it.");
        reset.Click([weak = get_weak(), retitle](const IInspectable&, const RoutedEventArgs&) {
            auto self = weak.get();
            if (!self)
            {
                return;
            }
            const TextBox& target = retitle ? self->_setAiRetitleInstructions : self->_setAiTitleInstructions;
            if (!target)
            {
                return;
            }
            target.Text(winrt::hstring{ retitle ? ::Agentmaster::AiTitle::AiRetitleSystemPrompt() : ::Agentmaster::AiTitle::AiTitleSystemPrompt() });
            // Explicit: a box that already held the default raises no TextChanged, and its line must still be right.
            self->_RefreshAiTitleInstructionsStatus();
            ::Agentmaster::LogNav(retitle ? L"settings-reset ai-retitle-instructions (form only \x2014 Save commits, Cancel discards)" :
                                            L"settings-reset ai-title-instructions (form only \x2014 Save commits, Cancel discards)");
        });
        Grid::SetColumn(reset, 1);
        row.Children().Append(reset);
        panel.Children().Append(row);
    }

    void AgentManagerContent::_RefreshAiTitleInstructionsStatus()
    {
        // The question tools' palette (_RefreshQuestionToolsLex): dim for Agentmaster's own text, amber for the user's own — it
        // changes what every naming call of that kind is told, so it should catch the eye.
        const SolidColorBrush dim = Fill(0xFF, 0x99, 0x99, 0x99);
        const SolidColorBrush amber = Fill(0xFF, 0xDA, 0xA5, 0x20);
        const auto render = [&](const TextBox& box, const TextBlock& status, const std::wstring& builtIn) {
            if (!box || !status)
            {
                return; // the build calls in before the second box exists
            }
            const winrt::hstring text = box.Text();
            const auto kind = ::Agentmaster::AiTitle::JudgeAiTitleInstructions(std::wstring_view{ text }, builtIn);
            std::wstring line = kind == ::Agentmaster::AiTitle::AiTitleInstructionsKind::Own   ? L"Your own instructions \x2014 Save keeps them; Reset puts the default back." :
                                kind == ::Agentmaster::AiTitle::AiTitleInstructionsKind::Empty ? L"Empty: Save keeps the default instructions." :
                                                                                                L"The default instructions.";
            // The box stops typing at its MaxLength without a word: say so, or a paste cut short would look complete.
            if (text.size() >= ::Agentmaster::AiTitle::kAiTitleInstructionsMaxChars)
            {
                line += L" The box is full (" + std::to_wstring(::Agentmaster::AiTitle::kAiTitleInstructionsMaxChars) + L" characters at the most).";
            }
            status.Text(winrt::hstring{ line });
            status.Foreground(kind == ::Agentmaster::AiTitle::AiTitleInstructionsKind::Own ? amber : dim);
        };
        render(_setAiTitleInstructions, _setAiTitleInstructionsStatus, ::Agentmaster::AiTitle::AiTitleSystemPrompt());
        render(_setAiRetitleInstructions, _setAiRetitleInstructionsStatus, ::Agentmaster::AiTitle::AiRetitleSystemPrompt());
    }

    // Agentmaster (tab sizing): put each TAB SIZE slider's live value into its Header ("Minimum width — 130
    // px") — the Tag-opacity slider's idiom, so the exact number reads without a separate box. Rendered from
    // the sliders' CURRENT values, so it is right after a drag, a push-along from the twin slider, the cog-
    // open seed and the Reset link alike. Null-safe per slider: the build calls it before the later sliders
    // exist. UI thread. Throws only what a XAML property write throws (winrt::hresult_error) — every caller
    // runs inside the cog's own UI-thread handlers.
    void AgentManagerContent::_UpdateTabSizeHeaders()
    {
        const auto setHeader = [](const Slider& slider, const wchar_t* label, const wchar_t* unit) {
            if (!slider)
            {
                return;
            }
            const auto value = static_cast<int>(slider.Value() + 0.5); // integer steps; round off float drift
            slider.Header(winrt::box_value(winrt::hstring{ std::wstring{ label } + L" \x2014 " + std::to_wstring(value) + unit }));
        };
        setHeader(_setTabMinWidth, L"Minimum width", L" px");
        setHeader(_setTabMaxWidth, L"Maximum width", L" px");
        setHeader(_setTabTitleFontSize, L"Title font size", L"");
        setHeader(_setTabMinHeight, L"Minimum height", L" px");
    }

    // Agentmaster (tab sizing): the minimum width has no effect in Compact mode (a minimum would stop the
    // unselected tabs from shrinking to their icon — TerminalPage::_ApplyTabSizingToTab clears it there), so
    // grey its slider out while the "Tab width" combo says Compact — the _setInferGitRoot enable-by-mode
    // idiom. The value is kept (and still saved), so switching back restores it. Under the default
    // "Windows Terminal setting" the slider stays enabled: Terminal's own mode isn't known here, and it is
    // Equal unless the user changed it. UI thread; never throws in practice (two property reads + one write).
    // Tab title fit: it also re-renders the mode hint under the width sliders (_UpdateTabWidthHint) — every
    // caller (the combo's SelectionChanged, the build, the _ShowSettings seed, the Reset link) is exactly a
    // moment the combo's mode may have changed, so the hint can never show another mode's text.
    void AgentManagerContent::_SyncTabMinWidthEnabled()
    {
        if (_setTabMinWidth && _setTabWidthMode)
        {
            _setTabMinWidth.IsEnabled(_setTabWidthMode.SelectedIndex() != 3); // 3 == TabStripWidthMode::Compact
        }
        _UpdateTabWidthHint();
    }

    // Agentmaster (tab title fit): say, under the two width sliders, what they do in the mode the "Tab width"
    // combo shows NOW (its unsaved selection, so the line answers "what will Save give me?"). The reason it
    // exists: in Equal width the minimum / maximum only clamp the SHARE every tab gets, so a strip of many tabs
    // keeps every tab at the minimum however long its title is — which reads as "the tab won't stretch to the
    // maximum" unless it is said where the sliders are. Fit to title is the mode where the title drives the
    // width, so the Equal texts name it. Under "Windows Terminal setting" the effective mode isn't known here
    // (Terminal's own setting), so the text describes Equal width — Terminal's default — and says so.
    // The texts follow TerminalPage::_ApplyTabSizingToTab: an ellipsis inside the tab in every mode, the
    // selected tab held at the maximum while it is renamed in Equal width, the box growing with the text
    // elsewhere. Null-safe (the build calls it before the hint exists). UI thread. Throws only what a XAML
    // property write throws (winrt::hresult_error) — every caller runs inside the cog's own UI-thread handlers.
    void AgentManagerContent::_UpdateTabWidthHint()
    {
        if (!_setTabWidthHint || !_setTabWidthMode)
        {
            return;
        }
        // Index order == TabStripWidthMode (the combo's items): 0 Terminal, 1 Equal, 2 Fit to title, 3 Compact.
        // Each escape sequence is followed by a non-hex character (or a literal split), so none of them
        // swallows the next letter.
        const wchar_t* text = nullptr;
        switch (_setTabWidthMode.SelectedIndex())
        {
        case 1:
            text = L"Equal width: every tab gets the same share of the strip, kept between the minimum and the maximum. "
                   L"With many tabs, every tab is at the minimum. A long title does not make its tab wider; it ends in \x201C\x2026\x201D. "
                   L"While you rename the selected tab, it widens to the maximum. To let a long title widen its tab, up to the maximum, select Fit to title.";
            break;
        case 2:
            text = L"Fit to title: each tab is as wide as its title \x2014 never narrower than the minimum, never wider than the maximum. "
                   L"A longer title ends in \x201C\x2026\x201D. While you rename a tab, it grows with the text, up to the maximum.";
            break;
        case 3:
            text = L"Compact: the tabs you are not on show only their icon, so the minimum does not apply. "
                   L"The selected tab is as wide as its title, up to the maximum; a longer title ends in \x201C\x2026\x201D.";
            break;
        default:
            text = L"Windows Terminal setting \x2014 Equal width, unless you changed Terminal's own tab width mode: every tab gets the same share "
                   L"of the strip, kept between the minimum and the maximum. With many tabs, every tab is at the minimum. A long title does not "
                   L"make its tab wider; it ends in \x201C\x2026\x201D. To let a long title widen its tab, up to the maximum, select Fit to title.";
            break;
        }
        if (_setTabWidthHint.Text() != text)
        {
            _setTabWidthHint.Text(winrt::hstring{ text });
        }
    }

    // Agentmaster (launch-model picker): the "Launch models" editor's live validation — the
    // _RefreshEnvLex twin over LexLaunchModelsText. Runs on every keystroke (TextChanged) + once on
    // _ShowSettings (a programmatic re-seed of IDENTICAL text fires no TextChanged, so the explicit
    // call keeps the border/status from going stale). Same palette + status shape as the env
    // editors: green = every entry lists, amber = lists with warnings (duplicate name / spaced id /
    // past the cap), red = a skipped entry (missing name or id side), neutral+hint when empty —
    // `ok` is the true offered-model count, so "N models" is exactly every picker submenu's size.
    void AgentManagerContent::_RefreshLaunchModelsLex()
    {
        if (!_setLaunchModels)
        {
            return;
        }
        const auto res = ::Agentmaster::LexLaunchModelsText(std::wstring{ _setLaunchModels.Text() });

        // Same palette as _RefreshEnvLex / _ValidateLaunchBox: green ok / amber warn / red error.
        const SolidColorBrush green = Fill(0xFF, 0x4C, 0xAF, 0x50);
        const SolidColorBrush red = Fill(0xFF, 0xE5, 0x39, 0x35);
        const SolidColorBrush amber = Fill(0xFF, 0xDA, 0xA5, 0x20);
        const SolidColorBrush neutral = Fill(0x60, 0x80, 0x80, 0x80);
        const SolidColorBrush dim = Fill(0xFF, 0x99, 0x99, 0x99);

        const bool empty = (res.ok == 0 && res.warn == 0 && res.error == 0);
        if (_setLaunchModelsBorder)
        {
            const SolidColorBrush bc = empty ? neutral :
                                       res.worst == ::Agentmaster::EnvLineKind::Error ? red :
                                       res.worst == ::Agentmaster::EnvLineKind::Warn  ? amber :
                                                                                        green;
            _setLaunchModelsBorder.BorderBrush(bc);
        }
        if (_setLaunchModelsStatus)
        {
            std::wstring msg;
            SolidColorBrush fg = dim;
            if (empty)
            {
                msg = L"No models \x2014 the pickers offer just Default.";
            }
            else if (res.error > 0)
            {
                msg = L"\x2715 " + res.firstIssue + L" (line " + std::to_wstring(res.firstIssueLine) + L")";
                fg = red;
            }
            else if (res.warn > 0)
            {
                msg = L"\x26A0 " + std::to_wstring(res.ok) + (res.ok == 1 ? L" model \x00B7 " : L" models \x00B7 ") + res.firstIssue + L" (line " + std::to_wstring(res.firstIssueLine) + L")";
                fg = amber;
            }
            else
            {
                msg = L"\x2713 " + std::to_wstring(res.ok) + (res.ok == 1 ? L" model in the pickers" : L" models in the pickers");
                fg = green;
            }
            _setLaunchModelsStatus.Text(winrt::hstring{ msg });
            _setLaunchModelsStatus.Foreground(fg);
        }
    }

    // HOOKS.md "Question tools": the QUESTION TOOLS box's live check — the _RefreshLaunchModelsLex twin over
    // LexQuestionToolsText, the very rules ApplyQuestionToolsSetting applies on Save, so the box's green is exactly what
    // will count. Border: neutral when nothing is listed, green when every line applies, amber when a line carries a
    // remark (AskUserQuestion listed, a repeat, past the cap, a pattern that also matches a working tool), red when a
    // line is refused. The status line counts what applies, or names the most severe problem and its line.
    void AgentManagerContent::_RefreshQuestionToolsLex()
    {
        if (!_setQuestionTools)
        {
            return;
        }
        const auto res = ::Agentmaster::LexQuestionToolsText(std::wstring{ _setQuestionTools.Text() });

        // Same palette as _RefreshLaunchModelsLex / _RefreshEnvLex: green ok / amber warn / red error.
        const SolidColorBrush green = Fill(0xFF, 0x4C, 0xAF, 0x50);
        const SolidColorBrush red = Fill(0xFF, 0xE5, 0x39, 0x35);
        const SolidColorBrush amber = Fill(0xFF, 0xDA, 0xA5, 0x20);
        const SolidColorBrush neutral = Fill(0x60, 0x80, 0x80, 0x80);
        const SolidColorBrush dim = Fill(0xFF, 0x99, 0x99, 0x99);

        const bool empty = (res.ok == 0 && res.warn == 0 && res.error == 0);
        if (_setQuestionToolsBorder)
        {
            const SolidColorBrush bc = empty ? neutral :
                                       res.worst == ::Agentmaster::QuestionToolLineKind::Error ? red :
                                       res.worst == ::Agentmaster::QuestionToolLineKind::Warn  ? amber :
                                                                                                  green;
            _setQuestionToolsBorder.BorderBrush(bc);
        }
        if (_setQuestionToolsStatus)
        {
            // The line to quote: the FIRST line of the worst kind present, so a refused line is never hidden behind an
            // earlier remark (the lexer's firstIssue is merely the first Warn-or-Error).
            const ::Agentmaster::QuestionToolLineDiag* worstLine = nullptr;
            for (const auto& diag : res.lines)
            {
                if (diag.kind == res.worst && (diag.kind == ::Agentmaster::QuestionToolLineKind::Warn || diag.kind == ::Agentmaster::QuestionToolLineKind::Error))
                {
                    worstLine = &diag;
                    break;
                }
            }
            const std::wstring counted = std::to_wstring(res.ok) + (res.ok == 1 ? L" tool counts as a question" : L" tools count as questions");
            std::wstring msg;
            SolidColorBrush fg = dim;
            if (empty)
            {
                msg = L"No tools listed \x2014 only Claude Code's own AskUserQuestion reads Needs approval.";
            }
            else if (res.worst == ::Agentmaster::QuestionToolLineKind::Error && worstLine)
            {
                msg = L"\x2715 Line " + std::to_wstring(worstLine->line) + L": " + worstLine->message + L" \x2014 that line does not count \x00B7 " + counted + L".";
                fg = red;
            }
            else if (res.worst == ::Agentmaster::QuestionToolLineKind::Warn && worstLine)
            {
                msg = L"\x26A0 " + counted + L" \x00B7 line " + std::to_wstring(worstLine->line) + L": " + worstLine->message + L".";
                fg = amber;
            }
            else
            {
                msg = L"\x2713 " + counted + L", besides the built-in AskUserQuestion.";
                fg = green;
            }
            _setQuestionToolsStatus.Text(winrt::hstring{ msg });
            _setQuestionToolsStatus.Foreground(fg);
        }
    }

    void AgentManagerContent::_LoadEnvVarsArea()
    {
        // Global: show the stored env one-per-line. A legacy ';'-delimited value reads as multi-line ('; '
        // is only ever a separator — values can't contain it — so this is lossless), then saves back
        // newline-delimited (ParseEnvAssignments accepts both).
        if (_setEnv)
        {
            std::wstring disp = _appSettings.env;
            for (auto& c : disp)
            {
                if (c == L';')
                {
                    c = L'\n';
                }
            }
            _setEnv.Text(winrt::hstring{ disp });
        }
        // Per-directory: load the on-disk map into the editable draft; reset the selector + editor (the
        // draft is the working copy until Save, so Cancel discards any per-dir edits made in the modal).
        _dirEnvDraft = ::Agentmaster::LoadDirEnv();
        _envEditingDirKey.clear();
        if (_setEnvDirFilter)
        {
            _setEnvDirFilter.Text(L"");
        }
        if (_setEnvDir)
        {
            _setEnvDir.Text(L"");
            _setEnvDir.IsEnabled(false);
            _setEnvDir.Header(box_value(L"Variables for the selected directory"));
        }
        _RebuildEnvDirList();
        _RefreshEnvLex(false);
        _RefreshEnvLex(true);
        _SwitchEnvTab(false); // always open on the Global tab
    }

    void AgentManagerContent::_SaveEnvVarsArea()
    {
        if (_setEnv)
        {
            _appSettings.env = std::wstring{ _setEnv.Text() }; // newline-delimited; ParseEnvAssignments handles it
        }
        // Flush the per-directory draft (the active editor is already mirrored in by _RefreshEnvLex). Drop
        // blank entries so a cleared editor removes a dir (matches SetDirEnv / DeserializeDirEnv semantics).
        std::vector<std::pair<std::wstring, std::wstring>> clean;
        clean.reserve(_dirEnvDraft.size());
        for (const auto& [k, env] : _dirEnvDraft)
        {
            bool blank = true;
            for (const wchar_t c : env)
            {
                if (c != L' ' && c != L'\t' && c != L'\r' && c != L'\n')
                {
                    blank = false;
                    break;
                }
            }
            if (!k.empty() && !blank)
            {
                clean.emplace_back(k, env);
            }
        }
        ::Agentmaster::SaveDirEnv(clean);
    }

    // ===== PRESETS tab (doc/agentmaster/HARNESSES.md §8.1) =====================================

    namespace
    {
        // The first line of `s`, capped at 140 characters — a placeholder is one gray line, and the identity
        // note's template text would otherwise fill a single-line box with an unreadable run.
        //   s - any text.
        // Returns the line ("…" appended when cut).
        std::wstring PresetPlaceholderLine(const std::wstring& s)
        {
            std::wstring line = s.substr(0, s.find_first_of(L"\r\n"));
            if (line.size() > 140)
            {
                line.resize(140);
                line += L"\x2026";
            }
            return line;
        }
    }

    ::Agentmaster::LaunchPreset* AgentManagerContent::_DraftPreset()
    {
        for (auto& p : _presetsDraft.presets)
        {
            if (p.id == _presetsSelectedId)
            {
                return &p;
            }
        }
        return nullptr;
    }

    ::Agentmaster::LaunchProviderEntry* AgentManagerContent::_DraftProviderEntry(const std::wstring& id, bool create)
    {
        for (auto& e : _presetsDraft.providers)
        {
            if (e.id == id)
            {
                return &e;
            }
        }
        if (!create || id.empty())
        {
            return nullptr;
        }
        ::Agentmaster::LaunchProviderEntry e;
        e.id = id;
        _presetsDraft.providers.push_back(std::move(e));
        return &_presetsDraft.providers.back();
    }

    ::Agentmaster::PresetEnvLookup AgentManagerContent::_PresetsAgentmasterEnv()
    {
        // The env editor's CURRENT text (it may hold unsaved edits made in this same Settings session), so the
        // gray text follows what the user is typing over on the Sessions tab. Global only: the cog has no
        // folder, and a Per-directory value applies at launch on top of this.
        const std::wstring text = _setEnv ? std::wstring{ _setEnv.Text() } : _appSettings.env;
        auto vars = ::Agentmaster::MergeSessionEnv(text, L"");
        return [vars = std::move(vars)](std::wstring_view name) -> std::wstring {
            std::wstring found;
            for (const auto& [k, v] : vars)
            {
                if (::Agentmaster::detail::PresetEqualsCi(k, name))
                {
                    found = v;
                }
            }
            return found;
        };
    }

    std::wstring AgentManagerContent::_PresetsKeyFor(const std::wstring& providerId, std::wstring* source)
    {
        const auto setSource = [&](const std::wstring& s) {
            if (source)
            {
                *source = s;
            }
        };
        setSource({});
        if (const auto it = _presetKeyDraft.find(providerId); it != _presetKeyDraft.end() && !::Agentmaster::detail::PresetTrim(it->second).empty())
        {
            setSource(L"typed here, saved on Save");
            return ::Agentmaster::detail::PresetTrim(it->second);
        }
        if (_presetKeyDelete.find(providerId) == _presetKeyDelete.end())
        {
            if (auto k = ::Agentmaster::ReadPresetProviderKey(providerId); !k.empty())
            {
                setSource(L"Windows Credential Manager");
                return k;
            }
        }
        const auto provider = ::Agentmaster::ResolveLaunchProvider(_presetsDraft, providerId);
        if (provider.envPrefix.empty())
        {
            return {};
        }
        const std::wstring name = provider.envPrefix + L"_API_KEY";
        if (auto k = ::Agentmaster::detail::PresetTrim(_PresetsAgentmasterEnv()(name)); !k.empty())
        {
            setSource(name + L" (Agentmaster env)");
            return k;
        }
        if (auto k = ::Agentmaster::detail::PresetTrim(::Agentmaster::ReadWindowsEnvVar(name)); !k.empty())
        {
            setSource(name + L" (Windows)");
            return k;
        }
        return {};
    }

    void AgentManagerContent::_BuildPresetsArea(const StackPanel& panel)
    {
        // TEMPLATES first: the one-click way to the tested configurations. The preset list starts EMPTY (the user's
        // rule, 2026-10-06: no template is added by itself), and the "Add presets…" item of every launch menu sends
        // the user to this tab, so the adds sit at its top, before anything scrolls.
        panel.Children().Append(SettingsSeparator(L"TEMPLATES", true));
        {
            auto intro = Text(L"Tested configurations that ship with Agentmaster. Add one to your presets with one click: its empty boxes keep following the template, so a release that retunes it reaches your preset too. Click Save to keep what you add.", 11, false, 0.7);
            intro.TextWrapping(TextWrapping::Wrap);
            panel.Children().Append(intro);
        }
        _presetsAddAllBtn = Button{};
        _presetsAddAllBtn.Content(winrt::box_value(L"Add all tested templates"));
        AgentSetTip(_presetsAddAllBtn, L"Add every tested template that is not in your presets yet, in the order listed below. An untested template is added only by its own Add.");
        _presetsAddAllBtn.Click([this](const IInspectable&, const RoutedEventArgs&) {
            _AddPresetsFromTemplates(::Agentmaster::LaunchPresetTemplatesNotInList(_presetsDraft, true));
        });
        panel.Children().Append(_presetsAddAllBtn);
        _presetTemplateRows.clear();
        for (const auto& t : ::Agentmaster::LaunchPresetTemplates())
        {
            // [Add]  Name
            //        model id · tested … (· in your presets)
            auto row = Grid{};
            ColumnDefinition cButton;
            cButton.Width(GridLengthHelper::FromValueAndType(0, GridUnitType::Auto));
            ColumnDefinition cText;
            cText.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
            row.ColumnDefinitions().Append(cButton);
            row.ColumnDefinitions().Append(cText);

            const auto nameIt = t.fields.find(::Agentmaster::kPresetFieldName);
            const std::wstring name = nameIt == t.fields.end() ? t.id : nameIt->second;
            auto add = Button{};
            add.Content(winrt::box_value(L"Add"));
            add.MinWidth(76);
            add.VerticalAlignment(VerticalAlignment::Center);
            add.Margin(Thickness{ 0, 0, 10, 0 });
            AgentSetTip(add, winrt::hstring{ L"Add \x201C" + name + L"\x201D to your presets, linked to this template. " +
                                             (t.tested.empty() ? std::wstring{ L"Not tested yet: it may not start." } : (L"Tested " + t.tested + L".")) });
            // The id is captured, never the button: a control captured in its own handler is a reference cycle.
            add.Click([this, id = t.id](const IInspectable&, const RoutedEventArgs&) { _AddPresetsFromTemplates({ id }); });
            Grid::SetColumn(add, 0);
            row.Children().Append(add);

            auto text = StackPanel{};
            text.Spacing(1);
            text.VerticalAlignment(VerticalAlignment::Center);
            text.Children().Append(Text(winrt::hstring{ name }, 12, true, 0.95));
            auto detail = Text(L"", 11, false, 0.7); // filled by _RefreshPresetTemplateRows (it follows the draft)
            detail.TextWrapping(TextWrapping::Wrap);
            text.Children().Append(detail);
            Grid::SetColumn(text, 1);
            row.Children().Append(text);
            panel.Children().Append(row);
            _presetTemplateRows.push_back({ t.id, add, detail });
        }

        panel.Children().Append(SettingsSeparator(L"PROVIDERS"));
        {
            auto intro = Text(L"Where a preset's requests go. Leave a box empty to use the value shown in gray, and where it comes from. A key you type here is stored in Windows Credential Manager, never in a file.", 11, false, 0.7);
            intro.TextWrapping(TextWrapping::Wrap);
            panel.Children().Append(intro);
        }
        _presetsProvidersHost = StackPanel{};
        _presetsProvidersHost.Spacing(12);
        panel.Children().Append(_presetsProvidersHost);
        {
            auto addProvider = Button{};
            addProvider.Content(winrt::box_value(L"Add a custom provider"));
            AgentSetTip(addProvider, L"Another Anthropic-compatible endpoint (GLM, Kimi, DeepSeek, a local proxy, ...): its name, the prefix of its env variables (<PREFIX>_API_KEY, <PREFIX>_BASE_URL, ...) and its Base URL.");
            addProvider.Click([this](const IInspectable&, const RoutedEventArgs&) { _AddCustomProvider(); });
            panel.Children().Append(addProvider);
        }

        panel.Children().Append(SettingsSeparator(L"PRESETS"));
        {
            auto intro = Text(L"A preset is a named way to start a Claude session: provider, models, limits and arguments. Visible presets are listed at the bottom of every \x201COpen New Session Here\x201D and \x201C" L"Fork session\x201D menu, and in the Launch button's hover menu. A session keeps the values it started with; editing a preset later never changes it.", 11, false, 0.7);
            intro.TextWrapping(TextWrapping::Wrap);
            panel.Children().Append(intro);
        }
        auto row = StackPanel{};
        row.Orientation(Orientation::Horizontal);
        row.Spacing(8);
        _presetsPicker = ComboBox{};
        _presetsPicker.MinWidth(300);
        AgentSetTip(_presetsPicker, L"The preset to edit. (hidden) = not listed in the launch menus.");
        _presetsPicker.SelectionChanged([this](const IInspectable&, const SelectionChangedEventArgs&) {
            if (_presetsLoading || !_presetsPicker)
            {
                return;
            }
            const int idx = _presetsPicker.SelectedIndex();
            if (idx >= 0 && idx < static_cast<int>(_presetsPickerIds.size()))
            {
                _SelectPresetForEdit(_presetsPickerIds[static_cast<size_t>(idx)]);
            }
        });
        row.Children().Append(_presetsPicker);

        _presetsNewBtn = Button{};
        _presetsNewBtn.Content(winrt::box_value(L"New \x25BE"));
        AgentSetTip(_presetsNewBtn, L"A blank preset (named \x201CPreset N\x201D, on your Claude login until you pick a provider), or one made from a tested template: its empty boxes keep following the template.");
        {
            MenuFlyout newMenu;
            MenuFlyoutItem blank;
            blank.Text(L"Blank preset");
            blank.Click([this](const IInspectable&, const RoutedEventArgs&) { _AddPreset({}); });
            newMenu.Items().Append(blank);
            newMenu.Items().Append(MenuFlyoutSeparator{});
            for (const auto& t : ::Agentmaster::LaunchPresetTemplates())
            {
                MenuFlyoutItem it;
                const auto nameIt = t.fields.find(::Agentmaster::kPresetFieldName);
                const std::wstring name = nameIt == t.fields.end() ? t.id : nameIt->second;
                it.Text(winrt::hstring{ L"From template: " + name });
                AgentSetTip(it, winrt::hstring{ t.tested.empty() ? std::wstring{ L"Not tested yet." } : (L"Tested " + t.tested + L".") });
                it.Click([this, id = t.id](const IInspectable&, const RoutedEventArgs&) { _AddPreset(id); });
                newMenu.Items().Append(it);
            }
            _presetsNewBtn.Flyout(newMenu);
        }
        row.Children().Append(_presetsNewBtn);
        auto dup = Button{};
        dup.Content(winrt::box_value(L"Duplicate"));
        AgentSetTip(dup, L"Copy the selected preset, with its template link and every value typed in it.");
        dup.Click([this](const IInspectable&, const RoutedEventArgs&) { _DuplicatePreset(); });
        row.Children().Append(dup);
        auto del = Button{};
        del.Content(winrt::box_value(L"Delete"));
        AgentSetTip(del, L"Remove the selected preset (on Save). Nothing comes back by itself: a template's preset can be added again under TEMPLATES above. Sessions that already use it keep their values.");
        del.Click([this](const IInspectable&, const RoutedEventArgs&) { _DeletePreset(); });
        row.Children().Append(del);
        panel.Children().Append(row);
        // The empty state (the initial one): the picker is blank and the editor hidden, so say what to do.
        _presetsEmptyLine = Text(L"No presets yet. Add a template under TEMPLATES above, or start one with New \x25B8 Blank preset.", 11, false, 0.7);
        _presetsEmptyLine.TextWrapping(TextWrapping::Wrap);
        _presetsEmptyLine.Visibility(Visibility::Collapsed); // _RefreshPresetTemplateRows shows it while the list is empty
        panel.Children().Append(_presetsEmptyLine);

        _presetEditor = StackPanel{};
        _presetEditor.Spacing(8);
        _presetTestedLine = Text(L"", 11, false, 0.7);
        _presetTestedLine.TextWrapping(TextWrapping::Wrap);
        _presetEditor.Children().Append(_presetTestedLine);

        _presetShowInMenus = ToggleSwitch{};
        _presetShowInMenus.Header(winrt::box_value(L"Show in the launch menus"));
        AgentSetTip(_presetShowInMenus, L"Off = the preset stays here but is not offered in the menus.");
        _presetShowInMenus.Toggled([this](const IInspectable&, const RoutedEventArgs&) {
            if (_presetsLoading)
            {
                return;
            }
            if (auto* p = _DraftPreset())
            {
                p->hidden = !_presetShowInMenus.IsOn();
                _RebuildPresetPicker(); // the "(hidden)" mark
            }
        });
        _presetEditor.Children().Append(_presetShowInMenus);

        _presetProviderCombo = ComboBox{};
        _presetProviderCombo.Header(winrt::box_value(L"Provider"));
        _presetProviderCombo.MinWidth(300);
        if (const auto* spec = ::Agentmaster::FindPresetFieldSpec(::Agentmaster::kPresetFieldProvider))
        {
            AgentSetTip(_presetProviderCombo, winrt::hstring{ spec->tip });
        }
        _presetProviderCombo.SelectionChanged([this](const IInspectable&, const SelectionChangedEventArgs&) {
            if (_presetsLoading || !_presetProviderCombo)
            {
                return;
            }
            auto* p = _DraftPreset();
            const int idx = _presetProviderCombo.SelectedIndex();
            if (!p || idx < 0 || idx >= static_cast<int>(_presetProviderIds.size()))
            {
                return;
            }
            const auto& id = _presetProviderIds[static_cast<size_t>(idx)];
            if (id.empty())
            {
                p->fields.erase(::Agentmaster::kPresetFieldProvider); // "as the template"
            }
            else
            {
                p->fields[::Agentmaster::kPresetFieldProvider] = id;
            }
            _RefreshPresetEditor(); // the env prefix and the visible fields depend on the provider
        });
        _presetEditor.Children().Append(_presetProviderCombo);

        // One box per launch field, in the field table's order (the table also drives the snapshot and the
        // compile, so a field shown here is exactly a field that launches).
        _presetFieldBoxes.clear();
        for (const auto& spec : ::Agentmaster::kPresetFieldSpecs)
        {
            if (spec.kind == ::Agentmaster::PresetFieldKind::Provider)
            {
                continue; // the combo above
            }
            auto box = TextBox{};
            box.Header(winrt::box_value(winrt::hstring{ spec.label }));
            const bool multi = spec.kind == ::Agentmaster::PresetFieldKind::Json || spec.kind == ::Agentmaster::PresetFieldKind::EnvLines ||
                               spec.kind == ::Agentmaster::PresetFieldKind::Multiline;
            if (multi)
            {
                box.AcceptsReturn(true);
                box.TextWrapping(TextWrapping::Wrap);
                box.MinHeight(56);
                box.MaxHeight(140);
                ScrollViewer::SetVerticalScrollBarVisibility(box, ScrollBarVisibility::Auto);
            }
            if (spec.kind == ::Agentmaster::PresetFieldKind::Json || spec.kind == ::Agentmaster::PresetFieldKind::EnvLines)
            {
                box.FontFamily(FontFamily{ L"Consolas" });
                box.FontSize(12);
            }
            std::wstring tip{ spec.tip };
            if (spec.envSuffix)
            {
                tip += std::wstring{ L"\n\nEmpty = the provider's <PREFIX>_" } + spec.envSuffix + L" variable (Agentmaster's env list first, then Windows), else the template.";
            }
            AgentSetTip(box, winrt::hstring{ tip });
            const std::wstring key{ spec.key };
            box.TextChanged([this, key](const IInspectable&, const TextChangedEventArgs&) {
                if (_presetsLoading)
                {
                    return;
                }
                auto* p = _DraftPreset();
                const auto it = _presetFieldBoxes.find(key);
                if (!p || it == _presetFieldBoxes.end())
                {
                    return;
                }
                const std::wstring value{ it->second.Text() };
                // Kept as typed (only an all-blank box is "not set"), so what the user sees is what is stored.
                if (::Agentmaster::detail::PresetTrim(value).empty())
                {
                    p->fields.erase(key);
                }
                else
                {
                    p->fields[key] = value;
                }
                if (key == ::Agentmaster::kPresetFieldName)
                {
                    _RebuildPresetPicker(); // the picker shows the new name (selection kept, editor untouched)
                }
                _RefreshPresetEditor();
            });
            _presetFieldBoxes.emplace(key, box);
            _presetEditor.Children().Append(box);
        }

        _presetEditor.Children().Append(SettingsSeparator(L"LAUNCH PREVIEW"));
        _presetPreview = Text(L"", 11, false, 0.8);
        _presetPreview.TextWrapping(TextWrapping::Wrap);
        _presetPreview.FontFamily(FontFamily{ L"Consolas" });
        _presetPreview.IsTextSelectionEnabled(true);
        AgentSetTip(_presetPreview, L"What a session started with this preset NOW would get: its settings file's env block and the command line's additions. The key is masked. A warning line names a value that would be dropped.");
        _presetEditor.Children().Append(_presetPreview);
        panel.Children().Append(_presetEditor);
    }

    void AgentManagerContent::_RebuildPresetProviders()
    {
        if (!_presetsProvidersHost)
        {
            return;
        }
        _presetsProvidersHost.Children().Clear();
        const auto amEnv = _PresetsAgentmasterEnv();
        const auto winEnv = ::Agentmaster::WindowsEnvLookup();
        std::vector<std::wstring> ids;
        for (const auto& d : ::Agentmaster::kBuiltInLaunchProviders)
        {
            ids.emplace_back(d.id);
        }
        for (const auto& e : _presetsDraft.providers)
        {
            if (e.custom)
            {
                ids.push_back(e.id);
            }
        }
        for (const auto& id : ids)
        {
            const auto provider = ::Agentmaster::ResolveLaunchProvider(_presetsDraft, id);
            if (!provider.found)
            {
                continue;
            }
            auto block = StackPanel{};
            block.Spacing(4);
            block.Children().Append(Text(winrt::hstring{ provider.name + (provider.envPrefix.empty() ? std::wstring{} : (L"   \x00B7   " + provider.envPrefix + L"_*")) }, 13, true, 0.95));

            if (provider.custom)
            {
                auto nameBox = TextBox{};
                nameBox.Header(winrt::box_value(L"Name"));
                nameBox.Text(winrt::hstring{ provider.name });
                AgentSetTip(nameBox, L"The provider's display name (the Provider list and the /model display names).");
                // `sender`, never a captured box: a box captured in its own handler is a reference cycle, and these
                // blocks are rebuilt on every structural change — each rebuild would leak the old boxes.
                nameBox.TextChanged([this, id](const IInspectable& sender, const TextChangedEventArgs&) {
                    if (auto* e = _DraftProviderEntry(id, false))
                    {
                        e->name = ::Agentmaster::detail::PresetTrim(std::wstring{ sender.as<TextBox>().Text() });
                        _RefreshPresetEditor();
                    }
                });
                block.Children().Append(nameBox);
                auto prefixBox = TextBox{};
                prefixBox.Header(winrt::box_value(L"Env variable prefix"));
                prefixBox.Text(winrt::hstring{ provider.envPrefix });
                AgentSetTip(prefixBox, L"<PREFIX>_API_KEY, <PREFIX>_BASE_URL, <PREFIX>_SMALL_MODEL ... are this provider's variables. Letters, digits and _ only (others become _).");
                prefixBox.TextChanged([this, id](const IInspectable& sender, const TextChangedEventArgs&) {
                    if (auto* e = _DraftProviderEntry(id, false))
                    {
                        e->envPrefix = ::Agentmaster::SanitizeLaunchEnvPrefix(std::wstring{ sender.as<TextBox>().Text() });
                        _RefreshPresetEditor();
                    }
                });
                block.Children().Append(prefixBox);
            }

            auto urlBox = TextBox{};
            urlBox.Header(winrt::box_value(L"Base URL (Anthropic-compatible)"));
            urlBox.Text(winrt::hstring{ provider.baseUrlBox });
            {
                const auto v = ::Agentmaster::ResolveProviderBaseUrl(provider, amEnv, winEnv, false);
                // With nothing set, a provider that has no default URL (RunPod) shows the SHAPE of the user's own
                // endpoint instead of a bare "type the endpoint": nobody can guess RunPod's two URL forms.
                const std::wstring empty = provider.baseUrlExample.empty() ? std::wstring{ L"type the endpoint" } : (L"e.g. " + provider.baseUrlExample);
                urlBox.PlaceholderText(winrt::hstring{ v.value.empty() ? (empty + (v.envName.empty() ? std::wstring{} : (L", or set " + v.envName))) : (v.value + L"  \x2190 " + ::Agentmaster::PresetValueSourceLabel(v)) });
            }
            AgentSetTip(urlBox, winrt::hstring{ L"Claude Code appends /v1/messages to it. Xiaomi's Token Plan uses its own URL (https://token-plan-cn.xiaomimimo.com/anthropic or your region's) with tp- keys. "
                                                L"RunPod: https://<ENDPOINT_ID>.api.runpod.ai for a load-balancing Serverless endpoint (key: your RunPod API key), or https://<POD_ID>-8000.proxy.runpod.net for a Pod (key: the --api-key its vLLM runs with); "
                                                L"the server must serve Claude's /v1/messages (vLLM or SGLang), and a queue-based endpoint cannot. A running session keeps the URL it started with." });
            urlBox.TextChanged([this, id](const IInspectable& sender, const TextChangedEventArgs&) {
                if (auto* e = _DraftProviderEntry(id, true))
                {
                    e->anthropicBaseUrl = ::Agentmaster::detail::PresetTrim(std::wstring{ sender.as<TextBox>().Text() });
                    _RefreshPresetEditor();
                }
            });
            block.Children().Append(urlBox);

            auto keyBox = PasswordBox{};
            keyBox.Header(winrt::box_value(L"API key"));
            if (const auto it = _presetKeyDraft.find(id); it != _presetKeyDraft.end())
            {
                keyBox.Password(winrt::hstring{ it->second });
            }
            {
                std::wstring source;
                const auto key = _PresetsKeyFor(id, &source);
                std::wstring placeholder;
                if (!key.empty() && source != L"typed here, saved on Save")
                {
                    placeholder = ::Agentmaster::MaskSecret(key) + L"  \x2190 " + source;
                }
                else
                {
                    placeholder = L"none: type a key, or set " + provider.envPrefix + L"_API_KEY" + (provider.keyHint.empty() ? std::wstring{} : (L" (" + provider.keyHint + L")"));
                }
                keyBox.PlaceholderText(winrt::hstring{ placeholder });
            }
            AgentSetTip(keyBox, winrt::hstring{ L"Stored in Windows Credential Manager on Save (target Agentmaster:provider:" + id + L"), shared by every Agentmaster install of this Windows user. Empty = " + provider.envPrefix + L"_API_KEY from Agentmaster's env list, then from Windows. Every launch reads the key again; it is never written into a session's files." });
            keyBox.PasswordChanged([this, id](const IInspectable& sender, const RoutedEventArgs&) {
                const std::wstring typed{ sender.as<PasswordBox>().Password() };
                if (::Agentmaster::detail::PresetTrim(typed).empty())
                {
                    _presetKeyDraft.erase(id);
                }
                else
                {
                    _presetKeyDraft[id] = typed;
                    _presetKeyDelete.erase(id); // typing a new key supersedes a pending removal
                }
                _RefreshPresetEditor();
            });
            block.Children().Append(keyBox);

            const bool stored = _presetKeyDelete.find(id) == _presetKeyDelete.end() && ::Agentmaster::HasPresetProviderKey(id);
            auto keyRow = StackPanel{};
            keyRow.Orientation(Orientation::Horizontal);
            keyRow.Spacing(8);
            keyRow.Children().Append(Text(winrt::hstring{ stored ? std::wstring{ L"A key is stored in Windows Credential Manager." } :
                                                                   (_presetKeyDelete.count(id) ? std::wstring{ L"The stored key is removed on Save." } : std::wstring{ L"No key is stored." }) },
                                          11, false, 0.7));
            if (stored)
            {
                auto remove = Button{};
                remove.Content(winrt::box_value(L"Remove stored key"));
                remove.FontSize(11);
                AgentSetTip(remove, L"Delete this provider's key from Windows Credential Manager on Save (Cancel keeps it). The env variable, if set, applies again.");
                remove.Click([this, id](const IInspectable&, const RoutedEventArgs&) {
                    _presetKeyDelete.insert(id);
                    _presetKeyDraft.erase(id);
                    _RebuildPresetProviders();
                    _RefreshPresetEditor();
                });
                keyRow.Children().Append(remove);
            }
            if (provider.custom)
            {
                auto drop = Button{};
                drop.Content(winrt::box_value(L"Delete provider"));
                drop.FontSize(11);
                AgentSetTip(drop, L"Remove this custom provider (on Save). A preset still pointing at it refuses to launch until you pick another provider.");
                drop.Click([this, id](const IInspectable&, const RoutedEventArgs&) {
                    auto& v = _presetsDraft.providers;
                    v.erase(std::remove_if(v.begin(), v.end(), [&](const auto& e) { return e.id == id; }), v.end());
                    _presetKeyDraft.erase(id);
                    _presetKeyDelete.insert(id); // a deleted provider's stored key goes with it
                    _RebuildPresetProviders();
                    _SelectPresetForEdit(_presetsSelectedId); // the Provider list changed
                });
                keyRow.Children().Append(drop);
            }
            block.Children().Append(keyRow);
            _presetsProvidersHost.Children().Append(block);
        }
    }

    void AgentManagerContent::_RebuildPresetPicker()
    {
        if (!_presetsPicker)
        {
            return;
        }
        _presetsLoading = true;
        auto done = wil::scope_exit([&] { _presetsLoading = false; });
        _presetsPicker.Items().Clear();
        _presetsPickerIds.clear();
        int sel = -1;
        for (const auto& p : _presetsDraft.presets)
        {
            std::wstring label = ::Agentmaster::PresetDisplayName(p);
            if (p.hidden)
            {
                label += L"   (hidden)";
            }
            _presetsPicker.Items().Append(winrt::box_value(winrt::hstring{ label }));
            _presetsPickerIds.push_back(p.id);
            if (p.id == _presetsSelectedId)
            {
                sel = static_cast<int>(_presetsPickerIds.size()) - 1;
            }
        }
        _presetsPicker.SelectedIndex(sel);
        // Every list change (add, duplicate, delete, load, a rename) passes here, so the TEMPLATES rows and the
        // empty-list line follow the draft from this one place.
        _RefreshPresetTemplateRows();
    }

    void AgentManagerContent::_RefreshPresetTemplateRows()
    {
        for (auto& row : _presetTemplateRows)
        {
            const auto* t = ::Agentmaster::FindLaunchPresetTemplate(row.templateId);
            if (!t || !row.add || !row.detail)
            {
                continue;
            }
            // "Added" while ANY preset links to the template (one the user added, or one release 0.6.8.18 added by
            // itself and the user changed): a second copy is one Duplicate away, and a disabled Add can't make one
            // by accident. Deleting that preset brings the Add back.
            const bool inList = ::Agentmaster::LaunchPresetListHasTemplate(_presetsDraft, row.templateId);
            row.add.IsEnabled(!inList);
            row.add.Content(winrt::box_value(winrt::hstring{ inList ? L"Added" : L"Add" }));
            const auto model = t->fields.find(::Agentmaster::kPresetFieldModel);
            std::wstring line = model == t->fields.end() ? std::wstring{} : (model->second + L"  \x00B7  ");
            line += t->tested.empty() ? std::wstring{ L"not tested yet" } : (L"tested " + t->tested);
            if (inList)
            {
                line += L"  \x00B7  in your presets";
            }
            row.detail.Text(winrt::hstring{ line });
        }
        if (_presetsAddAllBtn)
        {
            const auto missing = ::Agentmaster::LaunchPresetTemplatesNotInList(_presetsDraft, true);
            _presetsAddAllBtn.IsEnabled(!missing.empty());
            _presetsAddAllBtn.Content(winrt::box_value(winrt::hstring{ missing.empty() ? std::wstring{ L"All tested templates are in your presets" } :
                                                                                         (L"Add all tested templates (" + std::to_wstring(missing.size()) + L")") }));
        }
        if (_presetsEmptyLine)
        {
            _presetsEmptyLine.Visibility(_presetsDraft.presets.empty() ? Visibility::Visible : Visibility::Collapsed);
        }
    }

    void AgentManagerContent::_AddPresetsFromTemplates(const std::vector<std::wstring>& templateIds)
    {
        const auto added = ::Agentmaster::AddLaunchPresetsFromTemplates(_presetsDraft, templateIds, ::Agentmaster::NewPresetEntropy());
        if (added.empty())
        {
            return; // nothing to add (every template asked for is unknown): leave the editor where it is
        }
        // Show the first new preset, so the user sees its values (and its provider's key line) at once.
        _presetsSelectedId = added.front();
        _RebuildPresetPicker();
        _SelectPresetForEdit(_presetsSelectedId);
    }

    void AgentManagerContent::_SelectPresetForEdit(const std::wstring& id)
    {
        _presetsSelectedId = id;
        const auto* p = _DraftPreset();
        {
            _presetsLoading = true;
            auto done = wil::scope_exit([&] { _presetsLoading = false; });
            if (p)
            {
                for (auto& [key, box] : _presetFieldBoxes)
                {
                    const auto it = p->fields.find(key);
                    box.Text(winrt::hstring{ it == p->fields.end() ? std::wstring{} : it->second });
                }
                if (_presetShowInMenus)
                {
                    _presetShowInMenus.IsOn(!p->hidden);
                }
                if (_presetProviderCombo)
                {
                    _presetProviderCombo.Items().Clear();
                    _presetProviderIds.clear();
                    const auto* t = ::Agentmaster::FindLaunchPresetTemplate(p->templateId);
                    if (t)
                    {
                        const auto tp = t->fields.find(::Agentmaster::kPresetFieldProvider);
                        const auto tProvider = ::Agentmaster::ResolveLaunchProvider(_presetsDraft, tp == t->fields.end() ? std::wstring{} : tp->second);
                        _presetProviderCombo.Items().Append(winrt::box_value(winrt::hstring{ L"As the template (" + (tProvider.found ? tProvider.name : std::wstring{ L"Claude login" }) + L")" }));
                        _presetProviderIds.emplace_back();
                    }
                    _presetProviderCombo.Items().Append(winrt::box_value(L"Claude login (your own account)"));
                    _presetProviderIds.emplace_back(::Agentmaster::kAnthropicProviderId);
                    for (const auto& d : ::Agentmaster::kBuiltInLaunchProviders)
                    {
                        _presetProviderCombo.Items().Append(winrt::box_value(winrt::hstring{ d.name }));
                        _presetProviderIds.emplace_back(d.id);
                    }
                    for (const auto& e : _presetsDraft.providers)
                    {
                        if (e.custom)
                        {
                            _presetProviderCombo.Items().Append(winrt::box_value(winrt::hstring{ e.name.empty() ? e.id : e.name }));
                            _presetProviderIds.push_back(e.id);
                        }
                    }
                    const auto boxIt = p->fields.find(::Agentmaster::kPresetFieldProvider);
                    std::wstring want = boxIt == p->fields.end() ? std::wstring{} : ::Agentmaster::detail::PresetTrim(boxIt->second);
                    if (want.empty() && !t)
                    {
                        want = ::Agentmaster::kAnthropicProviderId; // a blank preset with no box runs on the Claude login
                    }
                    int sel = -1;
                    for (size_t i = 0; i < _presetProviderIds.size(); ++i)
                    {
                        if (_presetProviderIds[i] == want)
                        {
                            sel = static_cast<int>(i);
                            break;
                        }
                    }
                    if (sel < 0 && !want.empty())
                    {
                        // A provider that no longer exists (a deleted custom one): show it, so the user sees why
                        // the preset refuses to launch and can pick another.
                        _presetProviderCombo.Items().Append(winrt::box_value(winrt::hstring{ want + L" (missing)" }));
                        _presetProviderIds.push_back(want);
                        sel = static_cast<int>(_presetProviderIds.size()) - 1;
                    }
                    _presetProviderCombo.SelectedIndex(sel < 0 ? 0 : sel);
                }
            }
        }
        _RefreshPresetEditor();
    }

    void AgentManagerContent::_RefreshPresetEditor()
    {
        const auto* p = _DraftPreset();
        if (_presetEditor)
        {
            _presetEditor.Visibility(p ? Visibility::Visible : Visibility::Collapsed);
        }
        if (!p)
        {
            return;
        }
        const auto amEnv = _PresetsAgentmasterEnv();
        const auto winEnv = ::Agentmaster::WindowsEnvLookup();
        const auto providerId = ::Agentmaster::PresetProviderId(*p);
        const auto provider = ::Agentmaster::ResolveLaunchProvider(_presetsDraft, providerId);
        for (const auto& spec : ::Agentmaster::kPresetFieldSpecs)
        {
            const auto it = _presetFieldBoxes.find(spec.key);
            if (it == _presetFieldBoxes.end())
            {
                continue;
            }
            const bool inScope = ::Agentmaster::PresetFieldInScope(spec.scope, provider);
            it->second.Visibility(inScope ? Visibility::Visible : Visibility::Collapsed);
            if (!inScope)
            {
                continue;
            }
            const auto v = ::Agentmaster::ResolvePresetField(spec.key, *p, _presetsDraft, amEnv, winEnv, false);
            std::wstring placeholder;
            if (v.value.empty())
            {
                placeholder = v.envName.empty() ? std::wstring{ L"(not set)" } : (L"(not set \x2014 or set " + v.envName + L")");
            }
            else
            {
                placeholder = PresetPlaceholderLine(v.value) + L"  \x2190 " + ::Agentmaster::PresetValueSourceLabel(v);
            }
            it->second.PlaceholderText(winrt::hstring{ placeholder });
        }
        if (_presetTestedLine)
        {
            std::wstring line;
            if (const auto* t = ::Agentmaster::FindLaunchPresetTemplate(p->templateId))
            {
                const auto n = t->fields.find(::Agentmaster::kPresetFieldName);
                line = L"From the template \x201C" + (n == t->fields.end() ? t->id : n->second) + L"\x201D \x2014 " +
                       (t->tested.empty() ? std::wstring{ L"not tested yet." } : (L"tested " + t->tested + L".")) + L" Empty boxes follow the template.";
            }
            else
            {
                line = L"Your own preset (no template).";
            }
            if (!providerId.empty() && !provider.found)
            {
                line += L"  \x26A0 Its provider \x201C" + providerId + L"\x201D no longer exists: it refuses to launch until you pick another.";
            }
            _presetTestedLine.Text(winrt::hstring{ line });
        }
        if (_presetPreview)
        {
            std::wstring preview;
            if (!providerId.empty() && !provider.found)
            {
                preview = L"Cannot launch: the provider \x201C" + providerId + L"\x201D no longer exists.";
            }
            else
            {
                const auto snap = ::Agentmaster::SnapshotPresetLaunch(*p, _presetsDraft, amEnv);
                const auto key = provider.found ? _PresetsKeyFor(provider.id, nullptr) : std::wstring{};
                const auto compiled = ::Agentmaster::CompileClaudeLaunch(snap, ::Agentmaster::EffectiveLaunchValues(snap, winEnv), key);
                preview = ::Agentmaster::RenderPresetLaunchPreview(compiled, ::Agentmaster::MaskSecret(key));
                if (preview.empty())
                {
                    preview = L"Nothing to add: this preset launches exactly like Default.";
                }
            }
            _presetPreview.Text(winrt::hstring{ preview });
        }
    }

    void AgentManagerContent::_AddPreset(const std::wstring& templateId)
    {
        ::Agentmaster::LaunchPreset p;
        p.id = ::Agentmaster::MakeLaunchPresetId(L'p', ::Agentmaster::NewPresetEntropy(), [this](const std::wstring& id) {
            return ::Agentmaster::FindLaunchPreset(_presetsDraft, id) != nullptr;
        });
        p.templateId = templateId;
        if (templateId.empty())
        {
            // "Preset 1", "Preset 2", ... — the first free number, the user's own naming; rename freely.
            for (int n = 1;; ++n)
            {
                const std::wstring name = L"Preset " + std::to_wstring(n);
                const bool taken = std::any_of(_presetsDraft.presets.begin(), _presetsDraft.presets.end(), [&](const auto& x) {
                    return ::Agentmaster::PresetDisplayName(x) == name;
                });
                if (!taken)
                {
                    p.fields[::Agentmaster::kPresetFieldName] = name;
                    break;
                }
            }
        }
        _presetsDraft.presets.push_back(p);
        _presetsSelectedId = p.id;
        _RebuildPresetPicker();
        _SelectPresetForEdit(p.id);
    }

    void AgentManagerContent::_DuplicatePreset()
    {
        const auto* src = _DraftPreset();
        if (!src)
        {
            return;
        }
        ::Agentmaster::LaunchPreset copy = *src;
        copy.id = ::Agentmaster::MakeLaunchPresetId(L'p', ::Agentmaster::NewPresetEntropy(), [this](const std::wstring& id) {
            return ::Agentmaster::FindLaunchPreset(_presetsDraft, id) != nullptr;
        });
        copy.fields[::Agentmaster::kPresetFieldName] = ::Agentmaster::PresetDisplayName(*src) + L" (copy)";
        _presetsDraft.presets.push_back(copy);
        _presetsSelectedId = copy.id;
        _RebuildPresetPicker();
        _SelectPresetForEdit(copy.id);
    }

    void AgentManagerContent::_DeletePreset()
    {
        auto& v = _presetsDraft.presets;
        const auto it = std::find_if(v.begin(), v.end(), [&](const auto& p) { return p.id == _presetsSelectedId; });
        if (it == v.end())
        {
            return;
        }
        // Nothing adds a template preset back by itself (the list starts empty and only the user adds), so a deleted
        // one stays deleted after Save; its TEMPLATES row offers Add again (_RebuildPresetPicker refreshes the rows).
        const size_t index = static_cast<size_t>(it - v.begin());
        v.erase(it);
        _presetsSelectedId = v.empty() ? std::wstring{} : v[std::min(index, v.size() - 1)].id;
        _RebuildPresetPicker();
        _SelectPresetForEdit(_presetsSelectedId);
    }

    void AgentManagerContent::_AddCustomProvider()
    {
        ::Agentmaster::LaunchProviderEntry e;
        e.id = ::Agentmaster::MakeLaunchPresetId(L'c', ::Agentmaster::NewPresetEntropy(), [this](const std::wstring& id) {
            return _DraftProviderEntry(id, false) != nullptr;
        });
        e.custom = true;
        e.name = L"Custom provider";
        e.envPrefix = L"CUSTOM";
        _presetsDraft.providers.push_back(e);
        _RebuildPresetProviders();
        _SelectPresetForEdit(_presetsSelectedId); // the Provider list gains it
    }

    void AgentManagerContent::_LoadPresetsArea()
    {
        _presetsDraft = ::Agentmaster::LoadLaunchPresetsConfig(); // as the file holds it: nothing is added by itself, so a first open shows an empty list and the TEMPLATES adds
        _presetKeyDraft.clear();
        _presetKeyDelete.clear();
        if (!::Agentmaster::FindLaunchPreset(_presetsDraft, _presetsSelectedId))
        {
            _presetsSelectedId = _presetsDraft.presets.empty() ? std::wstring{} : _presetsDraft.presets.front().id;
        }
        _RebuildPresetProviders();
        _RebuildPresetPicker();
        _SelectPresetForEdit(_presetsSelectedId);
    }

    void AgentManagerContent::_SavePresetsArea()
    {
        auto& providers = _presetsDraft.providers;
        // A built-in provider with nothing overridden needs no entry; a custom one is all user data.
        providers.erase(std::remove_if(providers.begin(), providers.end(), [](const auto& e) {
                            return !e.custom && ::Agentmaster::detail::PresetTrim(e.anthropicBaseUrl).empty() && ::Agentmaster::detail::PresetTrim(e.openaiBaseUrl).empty();
                        }),
                        providers.end());
        for (auto& e : providers)
        {
            if (e.custom)
            {
                e.envPrefix = ::Agentmaster::SanitizeLaunchEnvPrefix(e.envPrefix);
            }
        }
        ::Agentmaster::SaveLaunchPresetsConfig(_presetsDraft);
        size_t removed = 0;
        size_t stored = 0;
        for (const auto& id : _presetKeyDelete)
        {
            if (::Agentmaster::DeletePresetProviderKey(id))
            {
                ++removed;
            }
        }
        for (auto& [id, key] : _presetKeyDraft)
        {
            if (!::Agentmaster::detail::PresetTrim(key).empty() && ::Agentmaster::WritePresetProviderKey(id, key))
            {
                ++stored;
            }
            ::SecureZeroMemory(key.data(), key.size() * sizeof(wchar_t)); // the typed key leaves memory with the draft
        }
        _presetKeyDraft.clear();
        _presetKeyDelete.clear();
        // Counts only — never a key, never a value.
        ::Agentmaster::LogNav(L"presets-save presets=" + std::to_wstring(_presetsDraft.presets.size()) + L" keys-stored=" + std::to_wstring(stored) + L" keys-removed=" + std::to_wstring(removed));
    }

    void AgentManagerContent::SetQuitForUpdateHandler(std::function<void()> handler)
    {
        _quitForUpdateHandler = std::move(handler);
    }

    // The nightly switch's INSTANT-APPLY commit — the pre-release switch's recipe verbatim: a
    // freshest-disk RMW of just this field (a form Save preserves it from disk), then re-run the
    // silent check so the "vX.Y.Z available!" label + changelog link reflect the new channel right
    // away. Reached only through accepted paths: the warning confirm's "I understand" (ON) and a
    // plain OFF flip — never straight from an ON click. Callers guard (the Toggled try / _Confirm's
    // CATCH_LOG), so this stays plain.
    void AgentManagerContent::_ApplyAllowNightly(bool on)
    {
        _appSettings.allowUpdateNightly = on;
        auto disk = ::Agentmaster::LoadAppSettings();
        disk.allowUpdateNightly = on;
        ::Agentmaster::SaveAppSettings(disk);
        ::Agentmaster::LogNav(std::wstring{ L"update-nightly -> " } + (on ? L"on (warning accepted)" : L"off"));
        _CheckForUpdates(false);
    }

    void AgentManagerContent::_RebuildFileLinkLanChoices(const std::wstring& keepUrl)
    {
        if (!_setMsgFilesLanBase)
        {
            return;
        }
        try
        {
            const bool dev = ::Agentmaster::Profiles::IsDevPackage();
            const uint16_t port = ParseFileLinkPortBox(_setMsgFilesPort ? std::wstring_view{ _setMsgFilesPort.Text() } : std::wstring_view{})
                                      .value_or(::Agentmaster::Msg::DefaultFileLinkPort(dev));
            const auto choices = ::Agentmaster::Msg::ComposeFileLinkLanChoices(_msgFilesLanAddresses, _msgFilesHostName, port);
            auto items = _setMsgFilesLanBase.Items();
            items.Clear();
            _msgFilesLanUrls.clear();
            items.Append(winrt::box_value(L"Automatic \x2014 the first address below"));
            _msgFilesLanUrls.emplace_back();
            for (const auto& c : choices)
            {
                items.Append(winrt::box_value(winrt::hstring{ c.label }));
                _msgFilesLanUrls.push_back(c.url);
            }
            int32_t sel = 0;
            if (!keepUrl.empty())
            {
                // The same ADDRESS, whatever its port (a port change rebuilds the list with the new port in every URL).
                const std::wstring keepHost = FileLinkUrlHost(keepUrl);
                for (size_t i = 1; i < _msgFilesLanUrls.size(); ++i)
                {
                    if (FileLinkUrlHost(_msgFilesLanUrls[i]) == keepHost)
                    {
                        sel = static_cast<int32_t>(i);
                        break;
                    }
                }
                if (sel == 0)
                {
                    // Not an address of this PC now (a Wi-Fi address of another network, a name typed into settings.json): kept,
                    // and said so, rather than silently replaced by another address.
                    items.Append(winrt::box_value(winrt::hstring{ keepUrl + L"  \x2014  not an address of this PC now" }));
                    _msgFilesLanUrls.push_back(keepUrl);
                    sel = static_cast<int32_t>(_msgFilesLanUrls.size() - 1);
                }
            }
            _setMsgFilesLanBase.SelectedIndex(sel);
        }
        catch (...)
        {
            // Rule #18. Recovery: the dropdown keeps what it showed (a Save then stores its current pick).
            ::Agentmaster::AgentLogCaughtException(L"AgentManagerContent::_RebuildFileLinkLanChoices");
        }
    }

    void AgentManagerContent::_RefreshFileLinksPreview()
    {
        if (!_setMsgFilesPreview || !_setMsgFilesMode)
        {
            return;
        }
        try
        {
            namespace M = ::Agentmaster::Msg;
            const int32_t modeIdx = _setMsgFilesMode.SelectedIndex();
            const bool lan = modeIdx == 1;
            const bool hosted = modeIdx == 2;
            if (_setMsgFilesLanBase)
            {
                _setMsgFilesLanBase.IsEnabled(lan);
            }
            if (_setMsgFilesHostedBase)
            {
                _setMsgFilesHostedBase.IsEnabled(hosted);
            }
            if (!lan && !hosted)
            {
                _setMsgFilesPreview.Text(L"Off: no server, no links.");
                return;
            }
            const bool dev = ::Agentmaster::Profiles::IsDevPackage();
            std::wstring problems;
            const std::wstring stationText = TrimFileLinkBox(_setMsgFilesStation ? std::wstring_view{ _setMsgFilesStation.Text() } : std::wstring_view{});
            std::wstring station = M::NormalizeFileLinkStation(stationText);
            if (!stationText.empty() && station.empty())
            {
                problems += L"\x26A0 The station must be 1\x2013" L"32 of a\x2013z, 0\x2013" L"9 and \x2018-\x2019 (not first or last): the default is used.\n";
            }
            if (station.empty())
            {
                station = M::DefaultFileLinkStation(dev);
            }
            const std::wstring portText = TrimFileLinkBox(_setMsgFilesPort ? std::wstring_view{ _setMsgFilesPort.Text() } : std::wstring_view{});
            if (!portText.empty() && !ParseFileLinkPortBox(portText))
            {
                problems += L"\x26A0 The port must be a number from 1 to 65535: the default is used.\n";
            }
            std::wstring base;
            if (lan)
            {
                const int32_t sel = _setMsgFilesLanBase ? _setMsgFilesLanBase.SelectedIndex() : -1;
                base = sel > 0 && static_cast<size_t>(sel) < _msgFilesLanUrls.size() ? _msgFilesLanUrls[static_cast<size_t>(sel)] :
                                                                                         (_msgFilesLanUrls.size() > 1 ? _msgFilesLanUrls[1] : std::wstring{});
                if (base.empty())
                {
                    problems += L"\x26A0 No LAN address of this PC was found: the links have nowhere to point.\n";
                }
            }
            else
            {
                const std::wstring typed = TrimFileLinkBox(_setMsgFilesHostedBase ? std::wstring_view{ _setMsgFilesHostedBase.Text() } : std::wstring_view{});
                base = M::NormalizeFileLinkBase(typed);
                if (!typed.empty() && base.empty())
                {
                    problems += L"\x26A0 The hosted address must be http:// or https:// and a host, with no space or quote: the default is used.\n";
                }
                if (base.empty())
                {
                    base = std::wstring{ M::kDefaultFileLinkHostedBase };
                }
                if (std::wstring_view{ base } == M::kDefaultFileLinkHostedBase)
                {
                    // The default is only a placeholder (example.com reaches no file server): links built on it go nowhere, and
                    // nothing else in the cog would say so before a phone tries one.
                    problems += L"\x26A0 https://example.com is a placeholder that reaches nothing: enter your public address (Copy AI Impl Instructions has an AI agent set one up).\n";
                }
            }
            _setMsgFilesPreview.Text(winrt::hstring{ problems + L"A link will look like: " + (base.empty() ? std::wstring{ L"(nowhere)" } : base) +
                                                     L"/station-" + station + L"/<the session's 64-character key>/K/source/project/notes.md" });
        }
        catch (...)
        {
            // Rule #18. Recovery: the preview line keeps its last text.
            ::Agentmaster::AgentLogCaughtException(L"AgentManagerContent::_RefreshFileLinksPreview");
        }
    }

    // MESSAGING.md §21.32.5: the FILE LINKS' "Copy AI Impl Instructions". The facts come from the boxes as they are now (what
    // the user sees, saved or not), exactly as the preview line reads them, so the brief and the preview never disagree about
    // the station, the port or the address; the text itself is the pure MessagingFileLinksGuide.h.
    void AgentManagerContent::_CopyFileLinksAiGuide(const winrt::Windows::UI::Xaml::Controls::Button& button)
    {
        try
        {
            namespace M = ::Agentmaster::Msg;
            M::FileLinksGuideFacts facts;
            facts.devInstall = ::Agentmaster::Profiles::IsDevPackage();
            // An invalid station or port box reads as the default, as the service itself would run it (the preview warns).
            facts.station = M::NormalizeFileLinkStation(TrimFileLinkBox(_setMsgFilesStation ? std::wstring_view{ _setMsgFilesStation.Text() } : std::wstring_view{}));
            facts.port = ParseFileLinkPortBox(_setMsgFilesPort ? std::wstring_view{ _setMsgFilesPort.Text() } : std::wstring_view{})
                             .value_or(M::DefaultFileLinkPort(facts.devInstall));
            const int32_t modeIdx = _setMsgFilesMode ? _setMsgFilesMode.SelectedIndex() : 0;
            facts.mode = modeIdx == 1 ? M::FileLinkMode::Lan : (modeIdx == 2 ? M::FileLinkMode::Hosted : M::FileLinkMode::Off);
            facts.hostedBase = M::NormalizeFileLinkBase(TrimFileLinkBox(_setMsgFilesHostedBase ? std::wstring_view{ _setMsgFilesHostedBase.Text() } : std::wstring_view{}));
            // The dropdown's own wording (address and adapter) on the port the brief names. The first choice is the target a LAN
            // forwarder points at: the first private address (physical adapters first) -- the PC's DNS name comes last, so it is
            // the target only when the PC has no private address at all.
            const auto choices = M::ComposeFileLinkLanChoices(_msgFilesLanAddresses, _msgFilesHostName, facts.port);
            for (const auto& choice : choices)
            {
                facts.lanChoices.push_back(choice.label);
            }
            if (!choices.empty())
            {
                facts.lanUrl = choices.front().url;
            }
            facts.exePath = ::Agentmaster::PortableInstall::detail::SelfExePath();
            facts.profileDir = ::Agentmaster::AgentmasterStateDir();
            facts.secretTarget = M::MessagingService::FileLinksCredentialTarget(facts.profileDir);
            facts.serverStatus = _setMsgFilesStatus ? std::wstring{ _setMsgFilesStatus.Text() } : std::wstring{};
            const std::wstring guide = M::BuildFileLinksAiGuide(facts);
            const bool copied = RobustCopyTextToClipboard(guide);
            ::Agentmaster::LogNav(L"file-links copy-ai-guide " + std::wstring{ copied ? L"copied " : L"REFUSED by the clipboard, " } + std::to_wstring(guide.size()) + L" chars");
            if (button)
            {
                // The button says what happened: a refused clipboard (another program holding it past the retries) is retried
                // by a second click, and a success tells where the text goes.
                button.Content(winrt::box_value(copied ? L"Copied \x2713 Paste it into an AI agent's session on this PC" : L"The clipboard is busy \x2014 click again"));
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: nothing is copied and the button keeps its text; a second click tries again.
            ::Agentmaster::AgentLogCaughtException(L"AgentManagerContent::_CopyFileLinksAiGuide");
        }
    }

    // MESSAGING.md: the cog's "Check bot" — one getMe round trip with the typed token (else the stored one), on a
    // worker thread (a bounded WinHTTP call must never run on the UI thread), the answer hopped back through the
    // dispatcher into the status line. The token itself is never logged or shown.
    void AgentManagerContent::_RefreshTeamsStatus() noexcept
    {
        try
        {
            if (!_setTeamsStatus)
            {
                return;
            }
            std::wstring status = L"Teams: not part of this build.";
            bool takeOverOffered = false;
            if (const auto& svc = ::Agentmaster::SharedEngine().teams)
            {
                status = svc->StatusText(); // the service's short lock only: never a network call
                takeOverOffered = svc->TakeOverOffered(); // §15.3: another install holds the channel (the same short lock)
            }
            _setTeamsStatus.Text(winrt::hstring{ status });
            if (_setTeamsTakeOver)
            {
                // Greyed while there is nothing to take: the click would post a lease the owner did not mean.
                _setTeamsTakeOver.IsEnabled(takeOverOffered);
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the line keeps its last text.
            ::Agentmaster::AgentLogCaughtException(L"_RefreshTeamsStatus");
        }
    }

    void AgentManagerContent::_RefreshTeamsStatusLater() noexcept
    {
        try
        {
            auto weak = get_weak();
            auto disp = _dispatcher;
            if (!disp)
            {
                return;
            }
            // The service acts on its own threads a moment after the button: the line is read again twice (2.5 s, then 8 s
            // after the call) on this window's dispatcher, through a weak reference (the cog may close first).
            std::thread([weak, disp]() noexcept {
                try
                {
                    for (const int waitMs : { 2500, 5500 })
                    {
                        std::this_thread::sleep_for(std::chrono::milliseconds(waitMs));
                        disp.TryEnqueue([weak]() {
                            if (auto self = weak.get())
                            {
                                self->_RefreshTeamsStatus();
                            }
                        });
                    }
                }
                catch (...)
                {
                    // Rule #18: an exception escaping a std::thread would end the process. Recovery: no later refresh.
                    ::Agentmaster::AgentLogCaughtException(L"teams status (later refresh)");
                }
            }).detach();
        }
        catch (...)
        {
            // Rule #18: no later refresh (the thread did not start); the line is read again when the cog opens.
            ::Agentmaster::AgentLogCaughtException(L"teams status (later refresh thread)");
        }
    }

    void AgentManagerContent::_FindTeamsChannels() noexcept
    {
        try
        {
            if (_teamsChannelListRunning)
            {
                return; // one read at a time: the button is greyed, and a key press on it lands here too
            }
            const std::shared_ptr<::Agentmaster::Teams::TeamsService> svc = ::Agentmaster::SharedEngine().teams;
            if (!svc)
            {
                if (_setTeamsChannelNote)
                {
                    _setTeamsChannelNote.Text(L"Teams: not part of this build.");
                }
                return;
            }
            auto disp = _dispatcher;
            if (!disp)
            {
                return; // no way back to this thread for the answer
            }
            _teamsChannelListRunning = true;
            if (_setTeamsFindChannels)
            {
                _setTeamsFindChannels.IsEnabled(false);
            }
            if (_setTeamsChannelNote)
            {
                _setTeamsChannelNote.Text(L"Reading your teams and their channels\x2026 The first answer can take half a minute while the Azure CLI gives its token.");
            }
            ::Agentmaster::LogNav(L"teams-find-channels (cog)");
            auto weak = get_weak();
            // The read BLOCKS (one request per team, and a wait for the Azure CLI's token): a worker thread makes it, and
            // hands plain values back to this window's dispatcher — the lines, the ids behind them, the line under the list.
            std::thread([weak, disp, svc]() noexcept {
                std::vector<std::wstring> labels;
                std::vector<std::pair<std::wstring, std::wstring>> ids;
                std::wstring note;
                try
                {
                    const ::Agentmaster::Teams::ChannelListResult result = svc->ListChannels();
                    labels.reserve(result.choices.size());
                    ids.reserve(result.choices.size());
                    for (const ::Agentmaster::Teams::ChannelChoice& choice : result.choices)
                    {
                        labels.push_back(::Agentmaster::Teams::ChannelChoiceLabel(choice));
                        ids.emplace_back(choice.teamId, choice.channelId);
                    }
                    note = ::Agentmaster::Teams::ChannelListSummary(result);
                }
                catch (...)
                {
                    // Rule #18: an exception escaping a std::thread would end the process. Recovery: an empty list, and the
                    // button comes back below.
                    ::Agentmaster::AgentLogCaughtException(L"teams find channels (worker)");
                    labels.clear();
                    ids.clear();
                }
                try
                {
                    disp.TryEnqueue([weak, labels, ids, note]() {
                        if (auto self = weak.get())
                        {
                            self->_ShowTeamsChannelList(labels, ids, note);
                        }
                    });
                }
                catch (...)
                {
                    // Rule #18. Recovery: the answer is lost, and the button stays greyed in this window (its dispatcher took
                    // nothing: the window is closing). The two ids can still be typed.
                    ::Agentmaster::AgentLogCaughtException(L"teams find channels (hand back)");
                }
            }).detach();
        }
        catch (...)
        {
            // Rule #18. Recovery: no read was started (the thread could not start): the button works again.
            ::Agentmaster::AgentLogCaughtException(L"_FindTeamsChannels");
            _teamsChannelListRunning = false;
            try
            {
                if (_setTeamsFindChannels)
                {
                    _setTeamsFindChannels.IsEnabled(true);
                }
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"_FindTeamsChannels (the button)");
            }
        }
    }

    void AgentManagerContent::_ShowTeamsChannelList(const std::vector<std::wstring>& labels, const std::vector<std::pair<std::wstring, std::wstring>>& ids, const std::wstring& note) noexcept
    {
        try
        {
            _teamsChannelListRunning = false;
            if (_setTeamsFindChannels)
            {
                _setTeamsFindChannels.IsEnabled(true);
            }
            if (_setTeamsChannelNote)
            {
                _setTeamsChannelNote.Text(winrt::hstring{ note.empty() ? std::wstring{ L"The list could not be read (hooks.log says why)." } : note });
            }
            if (!_setTeamsChannelPick)
            {
                return;
            }
            // The ids first: clearing and filling the items raises SelectionChanged, whose handler reads them by index. A
            // list whose two halves differ in length (it cannot happen: one loop made both) is shown as no list.
            const bool whole = labels.size() == ids.size();
            _teamsChannelIds.clear();
            _setTeamsChannelPick.Items().Clear();
            if (whole)
            {
                _teamsChannelIds = ids;
                for (const std::wstring& label : labels)
                {
                    _setTeamsChannelPick.Items().Append(winrt::box_value(winrt::hstring{ label }));
                }
            }
            _setTeamsChannelPick.IsEnabled(!_teamsChannelIds.empty());
            // The channel the two boxes name already is shown as picked, so the owner sees where the connector points. The
            // boxes are compared as typed (a channel id copied from a link in its encoded form matches nothing: no pick).
            const std::wstring team = _setTeamsTeamId ? std::wstring{ _setTeamsTeamId.Text() } : std::wstring{};
            const std::wstring channel = _setTeamsChannelId ? std::wstring{ _setTeamsChannelId.Text() } : std::wstring{};
            for (size_t k = 0; k < _teamsChannelIds.size(); ++k)
            {
                if (_teamsChannelIds[k].first == team && _teamsChannelIds[k].second == channel)
                {
                    _setTeamsChannelPick.SelectedIndex(static_cast<int32_t>(k));
                    break;
                }
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the picker may show a part of the list; the two ids can still be typed.
            ::Agentmaster::AgentLogCaughtException(L"_ShowTeamsChannelList");
        }
    }

    void AgentManagerContent::_CheckTelegramBot()
    {
        if (!_setMsgStatus || !_dispatcher)
        {
            return;
        }
        std::wstring token = _setMsgToken ? std::wstring{ _setMsgToken.Password() } : std::wstring{};
        if (token.find_first_not_of(L" \t\r\n") == std::wstring::npos)
        {
            token = ::Agentmaster::Msg::MessagingService::ReadStoredToken(::Agentmaster::AgentmasterStateDir());
        }
        if (token.empty())
        {
            _setMsgStatus.Text(L"No token: paste the token from @BotFather first.");
            return;
        }
        ::Agentmaster::LogNav(L"check-telegram-bot");
        _setMsgStatus.Text(L"Asking Telegram\x2026");
        if (_setMsgCheck)
        {
            _setMsgCheck.IsEnabled(false);
        }
        auto weak = get_weak();
        auto disp = _dispatcher;
        try
        {
            std::thread([weak, disp, token]() noexcept {
                const auto check = ::Agentmaster::Msg::MessagingService::CheckBot(token);
                disp.TryEnqueue([weak, check]() {
                    if (auto self = weak.get())
                    {
                        try
                        {
                            if (self->_setMsgCheck)
                            {
                                self->_setMsgCheck.IsEnabled(true);
                            }
                            if (!self->_setMsgStatus)
                            {
                                return;
                            }
                            if (!check.ok)
                            {
                                self->_setMsgStatus.Text(winrt::hstring{ L"Telegram: " + check.error });
                                return;
                            }
                            std::wstring text = L"Bot " + check.username + L": ";
                            text += check.topicsEnabled ? L"topics are ON \x2014 ready." : L"topics are OFF \x2014 in the BotFather MINI APP (tap Open on @BotFather; the classic /mybots menu has no such setting): My bots \x2192 " + check.username + L" \x2192 Bot Settings \x2192 Threads Settings \x2192 Threaded Mode \x2192 Turn on, then Save here.";
                            self->_setMsgStatus.Text(winrt::hstring{ text });
                        }
                        catch (...)
                        {
                            ::Agentmaster::AgentLogCaughtException(L"_CheckTelegramBot (apply)");
                        }
                    }
                });
            }).detach();
        }
        catch (...)
        {
            // Rule #18: a thread that could not start is logged, and the button comes back.
            ::Agentmaster::AgentLogCaughtException(L"_CheckTelegramBot (thread start)");
            if (_setMsgCheck)
            {
                _setMsgCheck.IsEnabled(true);
            }
            _setMsgStatus.Text(L"Could not start the check (see hooks.log).");
        }
    }

    void AgentManagerContent::_CheckForUpdates(bool interactive)
    {
        // A double-click of the button must not stack two prompts; a silent on-open check is allowed
        // to overlap (both are idempotent GitHub reads — the later result just wins the label).
        if (interactive && _interactiveUpdateInFlight)
        {
            return;
        }
        // The worker marshals its result back via the dispatcher; with no dispatcher it could never
        // re-enable the button / clear the in-flight flag, so bail before we touch either.
        if (!_dispatcher)
        {
            return;
        }
        // Updater-channel only (Updater::IsUpdaterChannel — the release package OR a portable copy,
        // which self-updates in place via the zip asset): a dev / plain-unpackaged build must NOT
        // present a GitHub release as a self-update — it's a different package and always-"behind"
        // the 0.0.1.0 placeholder. _ShowSettings already disables the button + shows the explanatory
        // note there; this is the backstop so a stray call never runs the misleading check.
        if (!::Agentmaster::Updater::IsUpdaterChannel())
        {
            return;
        }
        if (interactive)
        {
            _interactiveUpdateInFlight = true;
            if (_setCheckUpdates)
            {
                _setCheckUpdates.IsEnabled(false);
                _setCheckUpdates.Content(winrt::box_value(L"Checking\x2026"));
            }
            if (_setUpdateStatus)
            {
                _setUpdateStatus.Text(L"Checking GitHub\x2026");
                _setUpdateStatus.Foreground(SolidColorBrush{ ColorHelper::FromArgb(0xFF, 0xB0, 0xB0, 0xB0) });
            }
        }

        // Prefer the LIVE toggles (so flipping one, then clicking Check, uses the new value before a
        // Save) over the saved settings. The nightly switch can only BE on through the accepted
        // warning path, so reading it live never smuggles an unaccepted opt-in into the check.
        bool prerelease = _appSettings.allowUpdatePrerelease;
        if (_setAllowPrerelease)
        {
            prerelease = _setAllowPrerelease.IsOn();
        }
        bool nightly = _appSettings.allowUpdateNightly;
        if (_setAllowNightly)
        {
            nightly = _setAllowNightly.IsOn();
        }
        // Nav audit: the user clicked "Check for updates" (interactive only — the silent on-cog-open check
        // is automatic, never logged). The result lands in the cog label, not the trail.
        if (interactive)
        {
            ::Agentmaster::LogNav(std::wstring{ L"check-for-updates (allowPrerelease=" } + (prerelease ? L"1" : L"0") + L" allowNightly=" + (nightly ? L"1" : L"0") + L")");
        }

        const std::wstring stateDir = ::Agentmaster::Profiles::ResolveProfileDir();
        const auto cur = ::Agentmaster::Updater::CurrentInstallVersion(); // packaged → package version; portable → the exe-side .am-version stamp

        auto weak = get_weak();
        auto disp = _dispatcher;
        // The worker body is FULLY guarded: an exception escaping a DETACHED thread is
        // std::terminate — instant process death over a background version check. The catch also
        // marshals a UI reset so the button/flag never stay latched ("Checking…" forever).
        const auto worker = [weak, disp, interactive, prerelease, nightly, stateDir, cur]() {
            try
            {
                // The network round-trip (Updater.h uses WinHTTP) — bounded; a longer budget for the
                // explicit button than the silent on-open check.
                const ::Agentmaster::Updater::UpdateInfo info =
                    ::Agentmaster::Updater::CheckForUpdate(cur, prerelease, nightly, interactive ? 8000 : 5000);
                // The cog leg of the [update] observability trail (the startup/hourly legs log inside
                // RunUpdateCheckAndPrompt; this path calls CheckForUpdate directly, so log here).
                {
                    const std::wstring tag = interactive ? L"check (cog)" : L"check (cog-silent)";
                    std::wstring line;
                    if (!info.checked)
                    {
                        line = tag + L" failed: " + (info.error.empty() ? std::wstring{ L"unknown" } : info.error);
                    }
                    else if (info.available)
                    {
                        line = tag + L" done: " + ::Agentmaster::Updater::DisplayVersion(info) + L" available (" + (info.isNightly ? L"NIGHTLY" : info.isPrerelease ? L"pre-release" : L"stable") + (::Agentmaster::Updater::InstallableForThisInstall(info) ? L", installable)" : L", NO installable assets)");
                    }
                    else
                    {
                        line = tag + L" done: up to date (latest=" + (info.latestTag.empty() ? std::wstring{ L"none" } : info.latestTag) + L")";
                    }
                    ::Agentmaster::Updater::LogUpdate(stateDir, line + L" cur=" + info.currentVersionStr + L" prerelease=" + (prerelease ? L"on" : L"off") + L" nightly=" + (nightly ? L"on" : L"off"));
                }
                if (!disp)
                {
                    return;
                }
                disp.TryEnqueue([weak, interactive, stateDir, info]() {
                    auto self = weak.get();
                    if (!self)
                    {
                        return;
                    }
                    try
                    {
                        self->_ApplyUpdateCheckResult(interactive, stateDir, info);
                    }
                    catch (...)
                    {
                        // Recovery: never leave the button dead / the flag latched over a UI hiccup —
                        // the next click must still work.
                        try
                        {
                            self->_interactiveUpdateInFlight = false;
                            if (self->_setCheckUpdates)
                            {
                                self->_setCheckUpdates.IsEnabled(true);
                                self->_setCheckUpdates.Content(winrt::box_value(L"Check for updates"));
                            }
                            ::Agentmaster::Updater::LogUpdate(stateDir, L"check (cog) UI completion CRASHED (recovered \x2014 button restored)");
                        }
                        catch (...)
                        {
                            // recovery-of-recovery: the crash above IS logged (or the logger itself
                            // failed) — _ShowSettings' fresh-open reset is the final backstop
                        }
                    }
                });
            }
            catch (...)
            {
                try
                {
                    ::Agentmaster::Updater::LogUpdate(stateDir, L"check (cog) worker CRASHED (exception swallowed)");
                    if (disp)
                    {
                        disp.TryEnqueue([weak, interactive]() {
                            try
                            {
                                if (auto self = weak.get(); self && interactive)
                                {
                                    self->_interactiveUpdateInFlight = false;
                                    if (self->_setCheckUpdates)
                                    {
                                        self->_setCheckUpdates.IsEnabled(true);
                                        self->_setCheckUpdates.Content(winrt::box_value(L"Check for updates"));
                                    }
                                    if (self->_setUpdateStatus)
                                    {
                                        self->_setUpdateStatus.Text(L"Check failed");
                                    }
                                }
                            }
                            catch (...)
                            {
                                // recovery-of-recovery: the worker crash was already logged above —
                                // _ShowSettings' fresh-open reset is the final backstop
                            }
                        });
                    }
                }
                catch (...)
                {
                    // logger-failed (the crash log or the reset enqueue threw): a detached thread
                    // must swallow terminally — nothing left to report through
                }
            }
        };
        try
        {
            std::thread(worker).detach();
        }
        catch (...)
        {
            // std::thread construction can throw (resource limits) — restore the interactive UI so
            // the button isn't left disabled at "Checking…" with the flag latched.
            _interactiveUpdateInFlight = false;
            if (_setCheckUpdates)
            {
                _setCheckUpdates.IsEnabled(true);
                _setCheckUpdates.Content(winrt::box_value(L"Check for updates"));
            }
            if (_setUpdateStatus)
            {
                _setUpdateStatus.Text(L"Check failed");
            }
            try
            {
                ::Agentmaster::Updater::LogUpdate(stateDir, L"check (cog) worker spawn FAILED (thread \x2014 UI restored)");
            }
            catch (...)
            {
                // logger-failed: nothing left to report through
            }
        }
    }

    // The check's UI completion — label/changelog updates + (interactive only) the prompt + apply.
    // Split out of the worker lambda so the recovery catch above stays small; runs on the UI thread.
    void AgentManagerContent::_ApplyUpdateCheckResult(bool interactive, const std::wstring& stateDir, const ::Agentmaster::Updater::UpdateInfo& info)
    {
        if (interactive)
        {
            _interactiveUpdateInFlight = false;
            if (_setCheckUpdates)
            {
                _setCheckUpdates.IsEnabled(true);
                _setCheckUpdates.Content(winrt::box_value(L"Check for updates"));
            }
        }
        if (_setUpdateStatus)
        {
            if (info.available)
            {
                // "v0.4.3 available!" — dark green, legible on the dark settings card.
                _setUpdateStatus.Text(winrt::hstring{ ::Agentmaster::Updater::DisplayVersion(info) + L" available!" });
                _setUpdateStatus.Foreground(SolidColorBrush{ ColorHelper::FromArgb(0xFF, 0x2E, 0xA0, 0x43) });
            }
            else if (interactive)
            {
                _setUpdateStatus.Text(info.checked ? winrt::hstring{ L"You're on the latest version" } : winrt::hstring{ L"Couldn't reach GitHub" });
                _setUpdateStatus.Foreground(SolidColorBrush{ ColorHelper::FromArgb(0xFF, 0x99, 0x99, 0x99) });
            }
            else
            {
                _setUpdateStatus.Text(L""); // silent check: stay quiet unless there IS an update
            }
        }
        // "Update's changelog" link: reveal it (and remember its release page) when an update is
        // available — from EITHER the silent on-open check or the explicit button — else hide it.
        if (info.available)
        {
            _lastUpdateChangelogUrl = ::Agentmaster::Updater::ChangelogUrl(info);
            if (_setUpdateChangelog)
            {
                _setUpdateChangelog.Visibility(Visibility::Visible);
            }
        }
        else
        {
            _lastUpdateChangelogUrl.clear();
            if (_setUpdateChangelog)
            {
                _setUpdateChangelog.Visibility(Visibility::Collapsed);
            }
        }
        // Interactive only: prompt + apply on a found update (the silent on-open check just labels).
        // ShowUpdatePrompt/ApplyDecision are themselves no-throw (Updater.h) — a broken prompt reads
        // as remind-next-restart, a failed decision-apply never quits the app with no installer running.
        if (interactive && info.available)
        {
            const HWND owner = ::GetActiveWindow();
            const auto d = ::Agentmaster::Updater::ShowUpdatePrompt(owner, info);
            if (::Agentmaster::Updater::ApplyDecision(stateDir, info, d, owner))
            {
                // The installer was launched detached; close the app gracefully so the package
                // isn't in use while it upgrades + relaunches (the page's RequestQuit).
                if (_quitForUpdateHandler)
                {
                    _quitForUpdateHandler();
                }
            }
        }
    }

    // ---- "Claude not detected" overlay (native-exe-only policy gate) --------

    void AgentManagerContent::_BuildClaudeMissingOverlay()
    {
        // Mirrors the settings overlay: a dimmed modal in the main tree (NOT a ContentDialog, so its
        // buttons + text behave in XAML Islands). Shown when a launch/fork is attempted with no native
        // claude.exe resolved (ClaudeAvailable() false).
        _claudeMissingOverlay = Grid{};
        _claudeMissingOverlay.Visibility(Visibility::Collapsed);
        _claudeMissingOverlay.Background(SolidColorBrush{ ColorHelper::FromArgb(0xA0, 0x00, 0x00, 0x00) });
        Grid::SetRow(_claudeMissingOverlay, 0);
        Grid::SetRowSpan(_claudeMissingOverlay, 99);
        Grid::SetColumnSpan(_claudeMissingOverlay, 99);
        _claudeMissingOverlay.Tapped([this](const IInspectable&, const winrt::Windows::UI::Xaml::Input::TappedRoutedEventArgs&) {
            _HideClaudeMissing();
        });

        auto card = Border{};
        card.Background(SolidColorBrush{ ColorHelper::FromArgb(0xFF, 0x25, 0x25, 0x25) });
        card.BorderBrush(SolidColorBrush{ ColorHelper::FromArgb(0x90, 0x80, 0x80, 0x80) });
        card.BorderThickness(Thickness{ 1, 1, 1, 1 });
        card.CornerRadius(CornerRadius{ 8, 8, 8, 8 });
        card.Padding(Thickness{ 20, 16, 20, 16 });
        card.Width(500);
        card.HorizontalAlignment(HorizontalAlignment::Center);
        card.VerticalAlignment(VerticalAlignment::Center);
        card.RequestedTheme(ElementTheme::Dark);
        card.Tapped([](const IInspectable&, const winrt::Windows::UI::Xaml::Input::TappedRoutedEventArgs& e) {
            e.Handled(true);
        });

        auto panel = StackPanel{};
        panel.Spacing(10);
        panel.Children().Append(Text(L"\x26A0 Claude Code (native) not found", 18, true, 1.0));
        {
            auto body = TextBlock{};
            body.TextWrapping(TextWrapping::Wrap);
            body.Opacity(0.9);
            body.FontSize(13);
            body.Text(L"Agentmaster drives the native claude.exe. None was found on PATH, in "
                      L"%USERPROFILE%\\.local\\bin, or behind an npm claude.cmd. Launching, resuming, and "
                      L"forking are disabled until one is available \x2014 a pure-Node `claude` is not "
                      L"supported (the fleet view, adoption, and process insight all need the native binary).");
            panel.Children().Append(body);
        }
        {
            auto how = TextBlock{};
            how.TextWrapping(TextWrapping::Wrap);
            how.Opacity(0.9);
            how.FontSize(13);
            how.Text(L"Install it: open a terminal and run   claude install   (migrates an existing "
                     L"Claude Code to the native build), then click Re-check. Or get Claude Code below, "
                     L"or Browse\x2026 to a claude.exe you already have.");
            panel.Children().Append(how);
        }
        _claudeMissingStatus = TextBlock{};
        _claudeMissingStatus.TextWrapping(TextWrapping::Wrap);
        _claudeMissingStatus.Opacity(0.7);
        _claudeMissingStatus.FontSize(12);
        panel.Children().Append(_claudeMissingStatus);

        auto buttons = StackPanel{};
        buttons.Orientation(Orientation::Horizontal);
        buttons.HorizontalAlignment(HorizontalAlignment::Right);
        buttons.Spacing(8);
        buttons.Margin(Thickness{ 0, 8, 0, 0 });
        // One-click install/migrate — the primary fix. Its label + tooltip are set in _ShowClaudeMissing
        // from ClaudeInstallKind() (LegacyNpm => "Run claude install"; None => "Install native (PowerShell)");
        // hidden when a native claude is somehow already present. Opens a VISIBLE PowerShell window running
        // the official command so the user can watch it, then click Re-check (the gate also auto-recovers).
        _claudeMissingInstallBtn = Button{};
        _claudeMissingInstallBtn.Content(winrt::box_value(L"Install Claude Code"));
        _claudeMissingInstallBtn.Click([this](const IInspectable&, const RoutedEventArgs&) {
            const auto kind = ::Agentmaster::ClaudeInstallKind();
            if (kind == ::Agentmaster::ClaudeInstallState::Native)
            {
                _HideClaudeMissing(); // installed via another path while the modal was open — clear the gate
                _ValidateLaunchBox();
                return;
            }
            if (::Agentmaster::LaunchClaudeInstall(kind))
            {
                if (_claudeMissingStatus)
                {
                    _claudeMissingStatus.Text(L"Installing in a PowerShell window\x2026 when it finishes, click Re-check.");
                }
            }
            else if (_claudeMissingStatus)
            {
                _claudeMissingStatus.Text(L"Couldn't open PowerShell \x2014 use Get Claude Code, or install manually.");
            }
        });
        auto getClaude = Button{};
        getClaude.Content(winrt::box_value(L"Get Claude Code"));
        AgentSetTip(getClaude, L"Open the Claude Code setup docs in your browser.");
        getClaude.Click([](const IInspectable&, const RoutedEventArgs&) {
            try
            {
                winrt::Windows::System::Launcher::LaunchUriAsync(Uri{ L"https://code.claude.com/docs/en/setup" });
            }
            CATCH_LOG();
        });
        auto browse = Button{};
        browse.Content(winrt::box_value(L"Browse for claude.exe\x2026"));
        AgentSetTip(browse, L"Pick an existing claude.exe with a file dialog \x2014 sets it as the override and re-resolves.");
        browse.Click([this](const IInspectable&, const RoutedEventArgs&) { _BrowseForClaudeExe(false); });
        auto recheck = Button{};
        recheck.Content(winrt::box_value(L"Re-check"));
        AgentSetTip(recheck, L"Look for claude.exe again \x2014 click after running claude install or installing the native build.");
        recheck.Click([this](const IInspectable&, const RoutedEventArgs&) {
            const auto exe = ::Agentmaster::RefreshClaudeExe(_appSettings.claudeExePath);
            if (!exe.empty())
            {
                _HideClaudeMissing();
                _ValidateLaunchBox();
            }
            else if (_claudeMissingStatus)
            {
                _claudeMissingStatus.Text(L"Still not found. Run `claude install`, or Browse to a claude.exe.");
            }
        });
        auto close = Button{};
        close.Content(winrt::box_value(L"Close"));
        AgentSetTip(close, L"Dismiss this notice \x2014 Claude launch / resume / fork stay disabled until a native claude.exe is found.");
        close.Click([this](const IInspectable&, const RoutedEventArgs&) { _HideClaudeMissing(); });
        buttons.Children().Append(_claudeMissingInstallBtn); // leftmost = the primary one-click fix
        buttons.Children().Append(getClaude);
        buttons.Children().Append(browse);
        buttons.Children().Append(recheck);
        buttons.Children().Append(close);
        panel.Children().Append(buttons);

        card.Child(panel);
        _claudeMissingOverlay.Children().Append(card);
        _root.Children().Append(_claudeMissingOverlay);
    }

    void AgentManagerContent::_ShowClaudeMissing()
    {
        if (!_claudeMissingOverlay)
        {
            return;
        }
        if (_claudeMissingStatus)
        {
            const auto& exe = ::Agentmaster::SharedEngine().claudeExePath;
            _claudeMissingStatus.Text(winrt::hstring{ exe.empty() ? std::wstring{ L"Status: no native claude.exe detected." } : (L"Status: using " + exe) });
        }
        // Point the one-click install button at the RIGHT fix for the user's situation (recomputed each
        // show — a claude may have appeared/vanished since the modal was built).
        if (_claudeMissingInstallBtn)
        {
            switch (::Agentmaster::ClaudeInstallKind())
            {
            case ::Agentmaster::ClaudeInstallState::LegacyNpm:
                _claudeMissingInstallBtn.Content(winrt::box_value(L"Run claude install"));
                AgentSetTip(_claudeMissingInstallBtn, L"An npm/Node `claude` is installed but not the native build. Opens a PowerShell window and runs  claude install  to migrate it to native \x2014 then click Re-check.");
                _claudeMissingInstallBtn.Visibility(Visibility::Visible);
                break;
            case ::Agentmaster::ClaudeInstallState::None:
                _claudeMissingInstallBtn.Content(winrt::box_value(L"Install native (PowerShell)"));
                AgentSetTip(_claudeMissingInstallBtn, L"Opens a PowerShell window and runs the official installer  irm https://claude.ai/install.ps1 | iex  (from claude.ai) \x2014 then click Re-check.");
                _claudeMissingInstallBtn.Visibility(Visibility::Visible);
                break;
            default: // Native — already resolved; nothing to install
                _claudeMissingInstallBtn.Visibility(Visibility::Collapsed);
                break;
            }
        }
        _claudeMissingOverlay.Visibility(Visibility::Visible);
    }

    void AgentManagerContent::_HideClaudeMissing()
    {
        if (_claudeMissingOverlay)
        {
            _claudeMissingOverlay.Visibility(Visibility::Collapsed);
        }
    }

    // Agentmaster (launch-model picker -> "Specify..."): show the type-any-model-id prompt over the
    // Manager. The dimmed LAYER is built once and reused (the claude-missing/settings idiom); the
    // CARD inside is rebuilt per open because it carries this invocation's callback and re-reads the
    // durable model list — a prompt opened after another window specified a model must list it.
    void AgentManagerContent::_PromptForModel(std::function<void(winrt::hstring)> onPicked, const std::wstring& seed)
    {
        if (!_root || !_dispatcher)
        {
            return;
        }
        // Defer off the invoking flyout's click: a MenuFlyout closes asynchronously and its close
        // restores focus, which would fight the prompt's text box for it (the tag editor's rule).
        _dispatcher.TryEnqueue([this, onPicked, seed]() {
            try
            {
                if (!_specifyModelOverlay)
                {
                    _specifyModelOverlay = Grid{};
                    _specifyModelOverlay.Background(SolidColorBrush{ ColorHelper::FromArgb(0xA0, 0x00, 0x00, 0x00) });
                    Grid::SetRow(_specifyModelOverlay, 0);
                    Grid::SetRowSpan(_specifyModelOverlay, 99);
                    Grid::SetColumnSpan(_specifyModelOverlay, 99);
                    // Backdrop press == cancel: hide, and deliberately DON'T call onPicked (nothing
                    // launches unless the user committed a model).
                    _specifyModelOverlay.Tapped([this](const IInspectable&, const winrt::Windows::UI::Xaml::Input::TappedRoutedEventArgs&) {
                        _HideSpecifyModel();
                    });
                    _root.Children().Append(_specifyModelOverlay);
                }
                // Agentmaster (SIDE_PANEL.md §2i "Settings over the tab"): opened by the cog's Commands tab while the cog is
                // shown over the window's tab, the prompt must show OVER the cog — in the window's panel; in _root it would
                // open on the hidden Agent Manager page, and the click on "Specify…" would seem to do nothing. Opened from
                // this page, it goes (back) into _root.
                _PlaceSpecifyModelLayer();
                auto built = AgentBuildSpecifyModelCard(seed, ::Agentmaster::ParseLaunchModels(_appSettings.launchModels), [this, onPicked](winrt::hstring id) {
                    _HideSpecifyModel();
                    if (!id.empty())
                    {
                        onPicked(id);
                    }
                });
                _specifyModelOverlay.Children().Clear();
                _specifyModelOverlay.Children().Append(built.card);
                _specifyModelOverlay.Visibility(Visibility::Visible);
                // Focus the box one tick AFTER the show — a same-tick Focus on a not-yet-laid-out
                // control no-ops (the tag editor learned this on its first open).
                auto box = built.box;
                _dispatcher.TryEnqueue([box]() {
                    if (box)
                    {
                        box.Focus(FocusState::Programmatic);
                    }
                });
            }
            catch (...)
            {
                ::Agentmaster::LogSwallowedException(L"AgentManagerContent::_PromptForModel");
            }
        });
    }

    void AgentManagerContent::_HideSpecifyModel()
    {
        if (_specifyModelOverlay)
        {
            // Agentmaster (SIDE_PANEL.md §2i "Settings over the tab"): over the window's tab, the prompt sits on the cog, and
            // the cog on a terminal. Closing the prompt with the keyboard in it drops the focus wherever the focus manager
            // finds a next element (AgentPanelFocus.h, fact 3) — the side panel under the dim, the tab strip. So, asked
            // BEFORE the collapse: when the prompt holds the keyboard, it goes back into the cog. On this page the focus
            // manager's pick stays as it was (no terminal lies under the page).
            bool keyboardBackToCog = false;
            if (_SettingsForeignHost())
            {
                try
                {
                    keyboardBackToCog = AgentPanelHoldsKeyboard(_specifyModelOverlay.XamlRoot(), _specifyModelOverlay);
                }
                catch (...)
                {
                    AgentLogCaughtException(L"_HideSpecifyModel: does the prompt over the cog hold the keyboard"); // answered "no". Rule #18.
                }
            }
            _specifyModelOverlay.Visibility(Visibility::Collapsed);
            _specifyModelOverlay.Children().Clear(); // release the card (and its captured callback)
            if (keyboardBackToCog)
            {
                try
                {
                    if (const auto target = SettingsOverWindowFocusTarget()) // null when the cog is gone meanwhile
                    {
                        target.Focus(FocusState::Programmatic);
                    }
                }
                catch (...)
                {
                    // The keyboard stays where the collapse put it; the terminal column's guard still keeps it from the
                    // terminal under the cog. Rule #18.
                    AgentLogCaughtException(L"_HideSpecifyModel: the keyboard back into the cog over the tab");
                }
            }
        }
    }

    // Wire a successor-model combo's "Specify..." row (seeded at index 1 by seedModelCombo). Chosen
    // once at BUILD time — seedModelCombo only refills Items(), so the handler survives every reseed.
    // Picking the row opens the shared "Specify a model" prompt; a typed id is selected when the combo
    // already lists it, else appended as "(custom) <id>". Cancelling puts the last real pick back.
    //   combo — the successor-model combo; a null combo wires nothing.
    //   ids   — the model ids parallel to combo.Items() (the settings member the cog owns for the card's
    //           life); a typed custom id is appended to it. A null vector wires nothing.
    //   returns — nothing. Never throws for a null argument; the handlers run on the UI thread.
    // ⚠ The handlers must never capture `combo` by value: a control held by its own delegate is a
    //   reference cycle that keeps it (and its card) alive forever (see the leak note below).
    void AgentManagerContent::_WireSuccessorModelCombo(const winrt::Windows::UI::Xaml::Controls::ComboBox& combo, std::vector<std::wstring>* ids)
    {
        if (!combo || !ids)
        {
            return;
        }
        // The last REAL pick, so a dismissed prompt can put the selection back exactly where it was
        // (a combo whose "Specify..." row stayed selected would read as a model nobody chose).
        auto prev = std::make_shared<int>(0);
        // Agentmaster (leak fix, 2026-10-14): the handler reaches the combo through `sender` and hands the
        // prompt's callback a WEAK reference. A combo captured by value in its own SelectionChanged
        // delegate is a reference cycle nothing breaks, so the combo (and the settings card around it)
        // could never be freed.
        combo.SelectionChanged([this, ids, prev](const IInspectable& sender, const winrt::Windows::UI::Xaml::Controls::SelectionChangedEventArgs&) {
            const auto combo = sender.try_as<winrt::Windows::UI::Xaml::Controls::ComboBox>();
            if (!combo)
            {
                return;
            }
            const int idx = combo.SelectedIndex();
            const bool isSentinel = idx > 0 && idx < static_cast<int>(ids->size()) && (*ids)[static_cast<size_t>(idx)] == kSpecifyModelSentinel;
            if (!isSentinel)
            {
                *prev = idx < 0 ? 0 : idx;
                return;
            }
            // Restore the previous pick FIRST (this re-enters this handler, harmlessly — `back` is
            // never the sentinel), so cancelling the prompt simply leaves the combo as it was.
            const int back = *prev;
            combo.SelectedIndex(back);
            _PromptForModel([weakCombo = winrt::make_weak(combo), ids](winrt::hstring picked) {
                const std::wstring id{ picked };
                const auto combo = weakCombo.get();
                if (id.empty() || !combo)
                {
                    return; // cancelled, or the settings card closed while the prompt was up
                }
                // Already offered (a configured model typed by hand, or a second visit to the same
                // custom id)? Select that row rather than growing a duplicate.
                for (size_t k = 0; k < ids->size(); ++k)
                {
                    const auto& have = (*ids)[k];
                    if (have.size() == id.size() && std::equal(have.begin(), have.end(), id.begin(), [](wchar_t x, wchar_t y) { return std::towlower(x) == std::towlower(y); }))
                    {
                        combo.SelectedIndex(static_cast<int>(k));
                        return;
                    }
                }
                combo.Items().Append(winrt::box_value(winrt::hstring{ L"(custom) " + id }));
                ids->push_back(id);
                combo.SelectedIndex(static_cast<int>(ids->size()) - 1);
            });
        });
    }

    std::function<void(std::function<void(winrt::hstring)>)> AgentManagerContent::_ModelSpecifyOpener()
    {
        auto weak = get_weak();
        return [weak](std::function<void(winrt::hstring)> pick) {
            if (auto self = weak.get())
            {
                self->_PromptForModel(pick);
            }
        };
    }

    std::function<void()> AgentManagerContent::_AddPresetsOpener()
    {
        // The one shared question (the cached config): with any preset in the list — even hidden ones — the menus
        // offer no "Add presets…" item.
        if (!::Agentmaster::ShouldOfferAddPresets())
        {
            return {};
        }
        auto weak = get_weak();
        return [weak]() {
            if (auto self = weak.get())
            {
                self->_ShowAddPresetsHelp();
            }
        };
    }

    void AgentManagerContent::_ShowAddPresetsHelp()
    {
        if (!_dispatcher)
        {
            return; // a content with no dispatcher yet has no window to show a dialog in
        }
        // Defer off the invoking flyout's click (the _PromptForModel discipline): the MenuFlyout closes asynchronously,
        // and the dialog should open after it is gone.
        auto weak = get_weak();
        _dispatcher.TryEnqueue([weak]() {
            const auto self = weak.get();
            if (!self || !self->_root)
            {
                return;
            }
            try
            {
                // Buttons-only (a ContentDialog's text box would take no keypresses under XAML Islands — this one has
                // none), one OK, as the user asked: the text says where presets are added.
                ContentDialog dialog;
                dialog.Title(winrt::box_value(winrt::hstring{ ::Agentmaster::kAddPresetsHelpTitle }));
                dialog.Content(winrt::box_value(winrt::hstring{ ::Agentmaster::AddPresetsHelpText(/*inAgentManager*/ true) }));
                dialog.CloseButtonText(L"OK");
                dialog.DefaultButton(ContentDialogButton::Close);
                dialog.XamlRoot(self->_root.XamlRoot());
                dialog.RequestedTheme(ElementTheme::Dark); // the Agent Manager UI is always dark (Conventions)
                // Not awaited: there is nothing to do after OK. A refusal (another ContentDialog is already open) either
                // throws here, into the catch, or fails the operation nobody observes; either way nothing else happens.
                dialog.ShowAsync();
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"AgentManagerContent::_ShowAddPresetsHelp");
            }
        });
    }

    void AgentManagerContent::RefreshPowerShell7Row()
    {
        if (!_setPowerShell7Status || !_setPowerShell7Install)
        {
            return; // the cog was never opened in this window
        }
        const auto found = ::Agentmaster::FindPowerShell7(_appSettings.powerShell7Path);
        std::wstring text;
        if (found.exe.empty())
        {
            text = L"Not installed \x2014 no session can start without it.";
        }
        else
        {
            text = L"Sessions run in " + found.exe + L" (" + found.where;
            if (found.version)
            {
                text += L", version " + std::to_wstring(found.version->major) + L"." + std::to_wstring(found.version->minor) + L"." + std::to_wstring(found.version->build);
            }
            text += L").";
            if (!_appSettings.powerShell7Path.empty() && found.where != L"set in Settings")
            {
                text += L" The path below names no PowerShell 7, so it is not used.";
            }
        }
        _setPowerShell7Status.Text(winrt::hstring{ text });
        _setPowerShell7Install.Visibility(found.exe.empty() ? Visibility::Visible : Visibility::Collapsed);
    }

    void AgentManagerContent::_BrowseForPwsh()
    {
        if (!_dispatcher)
        {
            return;
        }
        // Off the click's tick, because a COM modal needs the message pump; and through a weak reference, because the window may be
        // closed while the dialog is up.
        _dispatcher.TryEnqueue([weak = get_weak()]() {
            try
            {
                const auto picked = PickProgram(::GetActiveWindow(), L"pwsh.exe", L"Locate PowerShell 7's pwsh.exe");
                const auto self = weak.get();
                if (self && self->_setPowerShell7Path && picked && !picked->empty())
                {
                    self->_setPowerShell7Path.Text(winrt::hstring{ *picked });
                }
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"AgentManagerContent::_BrowseForPwsh"); // Rule #18. Recovery: the box stays as it was
            }
        });
    }

    void AgentManagerContent::_BrowseForClaudeExe(bool fromSettings)
    {
        if (!_dispatcher)
        {
            return;
        }
        // Defer off the click tick, then run the COM modal (it needs the message pump — the XAML-Islands
        // rule the profile picker follows). A picked .exe becomes the persisted override + re-resolves.
        _dispatcher.TryEnqueue([this, fromSettings]() {
            const auto picked = PickProgram(::GetActiveWindow(), L"claude.exe", L"Locate claude.exe (the native build)");
            if (!picked || picked->empty())
            {
                return;
            }
            _appSettings.claudeExePath = *picked;
            if (_settingsSink)
            {
                _settingsSink(_appSettings); // persist the override
            }
            const auto exe = ::Agentmaster::RefreshClaudeExe(_appSettings.claudeExePath);
            if (fromSettings && _setClaudeExePath)
            {
                _setClaudeExePath.Text(winrt::hstring{ _appSettings.claudeExePath });
            }
            if (fromSettings && _setClaudeDetected)
            {
                _setClaudeDetected.Text(winrt::hstring{ exe.empty() ? std::wstring{ L"Detected: none" } : (L"Detected: " + exe) });
            }
            if (!exe.empty())
            {
                _HideClaudeMissing();
                _ValidateLaunchBox();
            }
            else if (_claudeMissingStatus)
            {
                _claudeMissingStatus.Text(L"That file isn't a usable claude.exe \x2014 pick the native claude.exe.");
            }
        });
    }

}
