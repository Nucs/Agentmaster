// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.
//
// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — TerminalPage, THE TAB TRAIL partial (doc/agentmaster/TAB_TRAIL.md).
//
// The user's request of 2026-11-25: "I want moving between tabs history to be recorded so we can go back or forward like in
// browser. can you please suggest me where/how user can use the history to navigate". Their picks the same day (live
// mockups, AskUserHtmlQuestion):
//   - WHERE: "‹ › in the tab row" — Back / Forward left of Home, as in a browser's toolbar, with the browser's right-click
//     (or press-and-hold) list of the stops in that direction — and "History list": the whole trail with "you are here",
//     from the tab row's ▾ menu (Tab history…) and the command palette;
//   - KEYS: "Alt+[ / Alt+]" — keys Windows Terminal does not bind (defaults.json binds the [ and ] keys themselves);
//   - SCOPE: "Across windows" — ONE trail for the whole app: Back can bring another window to the front;
//   - RULES: "Skip pass-through tabs" (a tab left within 1 s is not a stop), "Closed sessions stay listed" with their note
//     "there will be a dialog where user needs to click open with info of what it is", and "Remember across restarts".
//     NOT picked: "Manager page is a stop" — the Agent Manager page is never a stop (Back from it goes to where you were).
//
// Who does what:
//   - THE TRAIL is TabTrail.h's pure model (harness-tested: tests_tabtrail.cpp). ONE per process: the file-local hub below
//     owns it, reads tab-trail.json at the first window's registration and writes it (debounced; at a window's close; once
//     at a quit, after which it is frozen). The trail needs no lock: every window runs on the Emperor's ONE UI thread
//     (UI_THREAD.md); only the hub's window list has one, because ~TerminalPage can run on a pool thread.
//   - EACH WINDOW registers functions that hold its page weakly — does it hold a stop's tab, that tab's live facts, show it
//     (and come to the front), repaint ‹ ›, its shell tabs' places — and records what comes on screen while it is the
//     ACTIVE window (_ApplyAgentTabSelection, the window's activation, the tab switcher's close).
//   - A JUMP (Back, Forward, a list pick) moves the trail's cursor first and expects its arrival, so the selection it
//     causes in whichever window is absorbed instead of recorded as a new visit.
//   - TWO PAIRS of ‹ › per window: the tab row's, and the side panel header's (SIDE_PANEL.md §2w; the user's "lets add the
//     < > buttons to the sidemenu", 2026-12-25) — one wiring (_TabTrailWireButton) and one repaint (_TabTrailRefreshButtons).
//     A CLICK steps along the trail, or — the user's setting, AppSettings::tabArrowsNeighbor — goes to the tab right beside
//     this one in the tab row (_TabArrowClicked); the keys and the lists are the trail's either way.

#include "pch.h"
#include "TerminalPage.h"
#include "TabRowControl.h" // get_self<TabRowControl> -> TabTrailBackButton() / TabTrailForwardButton(), the XAML's named buttons

#include "../../types/inc/utils.hpp" // IsValidDirectory + GuidToPlainString — a shell tab's key and folder
#include "AgentAutomation.h" // AgentSetAutomationId / AgentSetItemStatus — am.strip.back / .forward and the list rows (E2E_TESTING.md §6.3)
#include "AgentCatchLog.h" // AgentLogCaughtException (Rule #18)
#include "AgentClaudeTabIndex.h" // one pass over _claudeTabs for the shell places (UI_THREAD.md §19)
#include "AgentManagerContent.h" // SyncTabArrowsChoice — the cog's matching choice box (TAB_TRAIL.md "What a click on ‹ › does")
#include "AgentStatusColors.h" // AgentStatusColorFor — a list row's state dot, the tab strip's colors
#include "AgentTipHelpers.h" // AgentSetTip — the buttons' and rows' tooltips through the one islands-safe host
#include "AgentMaster/ClaudeSpawn.h" // AppendStateLog, LogNav, ShortId
#include "AgentMaster/Engine.h" // BroadcastSettingsChanged — what a click on ‹ › does is one choice for every window
#include "AgentMaster/Persistence.h" // LoadTabTrail / SaveTabTrail, EffectiveWorkingDir; Load / SaveAppSettings
#include "AgentMaster/SessionRegistry.h" // a session's facts for the rows and the reopen dialog
#include "AgentMaster/SessionStore.h" // GetSessionNote — the reopen dialog shows the session's note
#include "AgentMaster/TabRowAutoHide.h" // kTabRowPeekMs — a keyboard step peeks an auto-hidden tab row
#include "AgentMaster/TabTrail.h" // the trail; TabArrowNeighbor — the tab right beside this one
#include "AgentMaster/WindowName.h" // kQuakeWindowName — the quake window's name is a switch, never a name to show

#include <chrono>
#include <mmsystem.h> // PlaySoundW — the boundary sound when there is nowhere to go (the prompt steps' sound)
#include <mutex>

using namespace winrt::Windows::UI::Core;
using namespace winrt::Windows::UI::Xaml;
using namespace winrt::Windows::UI::Xaml::Controls;
using namespace winrt::Windows::UI::Xaml::Media;

namespace
{
    using ::Agentmaster::TabTrail;
    using ::Agentmaster::TabTrailStop;
    using ::Agentmaster::TabTrailStopFacts;
    using ::Agentmaster::TabTrailStopKind;

    // How long a mouse press on ‹ / › must be held before it opens that button's list instead of stepping (a mouse raises
    // no Holding event; a finger's hold arrives as ContextRequested).
    constexpr std::chrono::milliseconds kTabTrailHoldMs{ 500 };
    // How long after the latest change tab-trail.json is written: a run of tab switches writes it once.
    constexpr std::chrono::milliseconds kTabTrailSaveDelayMs{ 1500 };
    // How long a jump waits to see its arrival (the selection, or the target window's activation, it causes). Generous: a
    // dormant tab's selection and a window brought from behind others arrive within a tick or two.
    constexpr int64_t kTabTrailArrivalWindowMs = 4000;

    // The wall clock in ms — what the trail stamps arrivals and departures with (shown as "3 min ago", saved in the file).
    //   returns - milliseconds since the Unix epoch.
    int64_t TabTrailNowUnixMs() noexcept
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }

    // One window's half of the trail, as the hub calls it. Every function is made inside a TerminalPage member and holds the
    // page WEAKLY, so a slot that outlives its window (an unregistration that failed) answers "not here" and does nothing.
    struct TabTrailWindowHooks
    {
        std::function<bool(const TabTrailStop&)> holds; // does this window hold the stop's tab?
        std::function<std::optional<TabTrailStopFacts>(const TabTrailStop&, bool)> facts; // that tab's live facts (full or title only)
        std::function<bool(const TabTrailStop&)> show; // select it here and bring the window to the front
        std::function<void()> changed; // the trail changed: repaint ‹ ›
        std::function<std::unordered_map<std::wstring, int32_t>()> shellPlaces; // this window's shells: key -> place
    };

    // A registered window.
    struct TabTrailWindowSlot
    {
        uint64_t token{ 0 }; // monotonic, never reused, so a stale token can never remove a younger window's slot
        std::wstring windowId; // WindowRecord::windowId
        TabTrailWindowHooks hooks;
    };

    // THE PROCESS-WIDE TRAIL. Function-local static (built on first use, thread-safe in C++11): never destroyed while a
    // window lives, and a quit ends the process without running static destructors (the functions it holds release only
    // weak references if they ever do run).
    struct TabTrailHub
    {
        // The window list — the only member another thread touches (~TerminalPage's unregistration can run on a pool thread).
        std::mutex windowsMutex;
        std::vector<TabTrailWindowSlot> windows;
        uint64_t nextToken{ 1 };
        // Everything below: the UI thread only (every window runs on the Emperor's one UI thread).
        TabTrail trail;
        bool loaded{ false }; // tab-trail.json was read (once per process)
        bool dirty{ false }; // the trail changed since the last save
        bool frozen{ false }; // a quit began and the trail was saved: nothing changes it any more in this run
        std::optional<TabTrailStop> pendingArrival; // the stop a jump moved to, until its arrival is seen
        int64_t pendingArrivalUntilMs{ 0 };
    };

    // The hub.
    //   returns - the one instance.
    TabTrailHub& TrailHub() noexcept
    {
        static TabTrailHub hub;
        return hub;
    }

    // A copy of the window list, taken under its lock, so the hooks run with no lock held (a hook re-enters the hub: a show
    // selects a tab, whose visit is recorded).
    //   returns - the slots, in registration order.
    // Throws std::bad_alloc (and std::system_error from the lock, never seen); callers contain it.
    std::vector<TabTrailWindowSlot> HubWindows()
    {
        auto& hub = TrailHub();
        const std::lock_guard<std::mutex> hold{ hub.windowsMutex };
        return hub.windows;
    }

    // The window that holds `stop`'s tab, if any.
    //   windows - HubWindows().
    //   stop    - the stop.
    //   returns - that window's slot (a copy), or nothing.
    // Throws what a window's `holds` throws (each catches its own: never in practice).
    std::optional<TabTrailWindowSlot> HubHolder(const std::vector<TabTrailWindowSlot>& windows, const TabTrailStop& stop)
    {
        for (const auto& slot : windows)
        {
            if (slot.hooks.holds && slot.hooks.holds(stop))
            {
                return slot;
            }
        }
        return std::nullopt;
    }

    // Whether some window holds `stop`'s tab — the trail's "showable": Back and Forward step over a stop no window holds.
    //   windows - HubWindows().
    //   stop    - the stop.
    //   returns - true when a window holds it.
    bool HubHolds(const std::vector<TabTrailWindowSlot>& windows, const TabTrailStop& stop)
    {
        for (const auto& slot : windows)
        {
            if (slot.hooks.holds && slot.hooks.holds(stop))
            {
                return true;
            }
        }
        return false;
    }

    // The live facts of `stop` from the window that holds it.
    //   windows - HubWindows().
    //   stop    - the stop.
    //   full    - the folder, dot and dormancy too (a registry read), or the title and window only.
    //   returns - the facts, or nothing when no window holds it.
    std::optional<TabTrailStopFacts> HubFacts(const std::vector<TabTrailWindowSlot>& windows, const TabTrailStop& stop, bool full)
    {
        for (const auto& slot : windows)
        {
            if (slot.hooks.facts)
            {
                if (auto facts = slot.hooks.facts(stop, full))
                {
                    return facts;
                }
            }
        }
        return std::nullopt;
    }

    // Every window repaints its ‹ › (the trail, or what some window shows, changed).
    //   windows - HubWindows().
    // Never throws: one window's failure must not cost the others their repaint (each logged, Rule #18).
    void HubBroadcastChanged(const std::vector<TabTrailWindowSlot>& windows) noexcept
    {
        for (const auto& slot : windows)
        {
            try
            {
                if (slot.hooks.changed)
                {
                    slot.hooks.changed();
                }
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"tab trail: a window's repaint");
            }
        }
    }

    // Write tab-trail.json now when the trail changed since the last write: the document is built with every LIVE shell's
    // current window and place (only the windows can tell), and gone shells are pruned from the trail first (a shell tab
    // that no window holds any more can never be shown again; a closed SESSION stays).
    //   why - the cause, for the log line.
    //   returns - true when nothing was owed or the file now holds the trail.
    // Never throws (logged; the trail stays dirty, so the next change or flush tries again).
    bool HubSaveIfDirty(std::wstring_view why) noexcept
    {
        auto& hub = TrailHub();
        if (!hub.dirty || !hub.loaded)
        {
            return true;
        }
        try
        {
            const auto windows = HubWindows();
            // A shell's place in its window NOW: the window that holds it answers. Built once per save (one pass per window).
            std::unordered_map<std::wstring, std::pair<std::wstring, int32_t>> placeByKey;
            for (const auto& slot : windows)
            {
                if (!slot.hooks.shellPlaces)
                {
                    continue;
                }
                for (auto& [key, place] : slot.hooks.shellPlaces())
                {
                    placeByKey.insert_or_assign(key, std::pair<std::wstring, int32_t>{ slot.windowId, place });
                }
            }
            // Gone shells leave the trail (live keys only: a PENDING shell waits for its window, which may reopen later).
            ::Agentmaster::TabTrailRemoveIf(hub.trail, [&placeByKey](const TabTrailStop& s) {
                return s.kind == TabTrailStopKind::Shell && !s.key.empty() && placeByKey.find(s.key) == placeByKey.end();
            });
            auto document = ::Agentmaster::TabTrailDocument(hub.trail, [&placeByKey](const TabTrailStop& s) -> std::optional<std::pair<std::wstring, int32_t>> {
                const auto it = placeByKey.find(s.key);
                if (it == placeByKey.end())
                {
                    return std::nullopt;
                }
                return it->second;
            });
            if (!::Agentmaster::SaveTabTrail(std::move(document)))
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[tab-trail] save (" + std::wstring{ why } + L") refused or failed - see the line above; the next change tries again\n");
                return false;
            }
            hub.dirty = false;
            return true;
        }
        catch (...)
        {
            // Rule #18. Recovery: the trail stays dirty; the next change, timer or teardown flush writes it.
            ::Agentmaster::AgentLogCaughtException(L"tab trail: save");
            return false;
        }
    }

    // A tab's key and folder when it is a SHELL tab: its FIRST terminal's WT_SESSION (lowercased) — stable for the tab's
    // life, and carried with the tab's content when it moves to another window — and the cwd that terminal reports (OSC 9;9).
    struct TabTrailShellIdent
    {
        std::wstring key; // "" when the tab has no terminal (then it is no stop)
        std::wstring cwd; // "" when the shell reports none
    };

    // Read a shell tab's key and folder (see TabTrailShellIdent).
    //   tabImpl - the tab.
    //   returns - its key and folder; empty when it has no terminal.
    // Throws what the pane walk or the control's reads throw (callers contain it).
    TabTrailShellIdent ReadShellIdent(const winrt::com_ptr<winrt::TerminalApp::implementation::Tab>& tabImpl)
    {
        TabTrailShellIdent out;
        if (!tabImpl)
        {
            return out;
        }
        const auto root = tabImpl->GetRootPane();
        if (!root)
        {
            return out;
        }
        winrt::Microsoft::Terminal::Control::TermControl ctrl{ nullptr };
        // The FIRST terminal of the tree, never the active pane: focusing another pane of a split must not rename the stop.
        root->WalkTree([&](auto&& pane) {
            if (ctrl)
            {
                return;
            }
            const auto content = pane->GetContent();
            if (!content)
            {
                return;
            }
            if (const auto term = content.template try_as<winrt::TerminalApp::TerminalPaneContent>())
            {
                if (const auto c = term.GetTermControl())
                {
                    ctrl = c;
                }
            }
        });
        if (!ctrl)
        {
            return out;
        }
        if (const auto conn = ctrl.Connection())
        {
            out.key = ::Microsoft::Console::Utils::GuidToPlainString(conn.SessionId());
            // Lowercase, as the Fleet Observer keys WT_SESSION (and the trail compares keys case-insensitively anyway).
            for (auto& c : out.key)
            {
                if (c >= L'A' && c <= L'Z')
                {
                    c = static_cast<wchar_t>(c + 32);
                }
            }
        }
        if (const auto wd = ctrl.WorkingDirectory(); ::Microsoft::Console::Utils::IsValidDirectory(wd.c_str()))
        {
            out.cwd = std::wstring{ wd };
        }
        return out;
    }

    // A key binding as a person reads it: "alt+[" → "Alt+[" (each modifier capitalized, the key as Windows Terminal names it).
    //   actionMap - the window's action map.
    //   id        - the command's id ("Agentmaster.TabTrailBack").
    //   returns   - the words, or "" when nothing is bound.
    // Never throws (an unreadable binding reads as unbound).
    std::wstring TabTrailKeyText(const winrt::Microsoft::Terminal::Settings::Model::IActionMapView& actionMap, std::wstring_view id) noexcept
    {
        try
        {
            if (!actionMap)
            {
                return {};
            }
            const auto chord = actionMap.GetKeyBindingForAction(winrt::hstring{ id });
            if (!chord)
            {
                return {};
            }
            std::wstring text{ winrt::Microsoft::Terminal::Settings::Model::KeyChordSerialization::ToString(chord) };
            // Capitalize the first letter of each "+"-separated part ("alt" -> "Alt"; a one-character key stays itself).
            bool start = true;
            for (auto& c : text)
            {
                if (start && c >= L'a' && c <= L'z')
                {
                    c = static_cast<wchar_t>(c - 32);
                }
                start = (c == L'+');
            }
            return text;
        }
        catch (...)
        {
            return {}; // expected for a map without the command (a settings file that removed it): no key named
        }
    }

    // The words a session state reads as in the reopen dialog (the board's column names).
    //   s       - the state.
    //   returns - the words.
    std::wstring_view TabTrailStateWords(::Agentmaster::SessionState s) noexcept
    {
        using ::Agentmaster::SessionState;
        switch (s)
        {
        case SessionState::Running:
            return L"Running";
        case SessionState::WaitingForInput:
            return L"Waiting for you";
        case SessionState::NeedsApproval:
            return L"Needs approval";
        case SessionState::Error:
            return L"Error";
        case SessionState::Done:
            return L"Done";
        case SessionState::Idle:
        default:
            return L"Idle";
        }
    }

    // A wall-clock time as local "yyyy-MM-dd HH:mm" plus how long ago ("2026-11-25 14:03 (3 h ago)").
    //   unixMs  - the time; 0 or less = unknown.
    //   nowMs   - the wall clock now.
    //   returns - the words, or "unknown".
    std::wstring TabTrailWhenText(int64_t unixMs, int64_t nowMs)
    {
        if (unixMs <= 0)
        {
            return L"unknown";
        }
        // FILETIME counts 100 ns since 1601: 11644473600 s lie between that and the Unix epoch.
        const uint64_t ticks = (static_cast<uint64_t>(unixMs) + 11644473600000ULL) * 10000ULL;
        FILETIME utc{ static_cast<DWORD>(ticks & 0xFFFFFFFFULL), static_cast<DWORD>(ticks >> 32) };
        FILETIME local{};
        SYSTEMTIME st{};
        if (!::FileTimeToLocalFileTime(&utc, &local) || !::FileTimeToSystemTime(&local, &st))
        {
            return ::Agentmaster::TabTrailAgoText(nowMs - unixMs);
        }
        wchar_t buf[32]{};
        ::swprintf_s(buf, L"%04u-%02u-%02u %02u:%02u", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
        return std::wstring{ buf } + L" (" + ::Agentmaster::TabTrailAgoText(nowMs - unixMs) + L")";
    }

    // A list row's dot: the state color of a live session, a dim gray for a closed one, none for a shell — a FontIcon with
    // the BLACK CIRCLE character in Segoe UI, so the menu's 16-DIP icon box holds it.
    //   argb    - 0xAARRGGBB, or 0 for no dot.
    //   returns - the icon, or null for no dot.
    // Throws what creating the element throws (the list builder contains it).
    FontIcon TabTrailDotIcon(uint32_t argb)
    {
        if (argb == 0)
        {
            return nullptr;
        }
        FontIcon icon{};
        icon.FontFamily(winrt::Windows::UI::Xaml::Media::FontFamily{ L"Segoe UI" });
        icon.Glyph(L"\x25CF");
        icon.Foreground(SolidColorBrush{ winrt::Windows::UI::ColorHelper::FromArgb(static_cast<uint8_t>(argb >> 24),
                                                                                    static_cast<uint8_t>(argb >> 16),
                                                                                    static_cast<uint8_t>(argb >> 8),
                                                                                    static_cast<uint8_t>(argb)) });
        return icon;
    }

    // A glyph icon in the strip's icon font (Segoe Fluent Icons) — the list's shell rows and its footer.
    //   glyph   - the code point.
    //   returns - the icon.
    FontIcon TabTrailGlyphIcon(const wchar_t* glyph)
    {
        FontIcon icon{};
        icon.Glyph(glyph);
        return icon;
    }

    // 0xAARRGGBB of a XAML color.
    //   c       - the color.
    //   returns - the packed value.
    uint32_t TabTrailArgb(const winrt::Windows::UI::Color& c) noexcept
    {
        return (static_cast<uint32_t>(c.A) << 24) | (static_cast<uint32_t>(c.R) << 16) | (static_cast<uint32_t>(c.G) << 8) | static_cast<uint32_t>(c.B);
    }

    // The closed rows' dot: the Idle gray dimmed, so a closed session reads as "not here" beside the live ones.
    constexpr uint32_t kTabTrailClosedDotArgb = 0x80808080;
}

namespace winrt::TerminalApp::implementation
{
    // ===== registration ========================================================================================================

    void TerminalPage::_TabTrailRegisterWindow() noexcept
    {
        if (_tabTrailToken != 0)
        {
            return;
        }
        try
        {
            auto& hub = TrailHub();
            if (!hub.loaded)
            {
                // Before the read: a read that throws must not make every later window read the file again over a trail
                // the first window's visits may have started.
                hub.loaded = true;
                hub.trail = ::Agentmaster::LoadTabTrail();
                ::Agentmaster::AppendStateLog(L"hooks.log",
                                              L"[tab-trail] read " + std::to_wstring(hub.trail.stops.size()) + L" stops from tab-trail.json (cursor " +
                                                  std::to_wstring(hub.trail.cursor) + L")\n");
            }
            const auto weak = get_weak();
            TabTrailWindowHooks hooks;
            hooks.holds = [weak](const TabTrailStop& s) {
                const auto self = weak.get();
                return self && static_cast<bool>(self->_TabTrailTabHere(s));
            };
            hooks.facts = [weak](const TabTrailStop& s, bool full) -> std::optional<TabTrailStopFacts> {
                const auto self = weak.get();
                return self ? self->_TabTrailFactsHere(s, full) : std::nullopt;
            };
            hooks.show = [weak](const TabTrailStop& s) {
                const auto self = weak.get();
                return self && self->_TabTrailShowHere(s);
            };
            hooks.changed = [weak]() {
                if (const auto self = weak.get())
                {
                    self->_TabTrailRefreshButtons();
                }
            };
            hooks.shellPlaces = [weak]() {
                const auto self = weak.get();
                return self ? self->_TabTrailShellPlaces() : std::unordered_map<std::wstring, int32_t>{};
            };
            const std::lock_guard<std::mutex> hold{ hub.windowsMutex };
            _tabTrailToken = hub.nextToken++;
            hub.windows.push_back(TabTrailWindowSlot{ _tabTrailToken, _windowId, std::move(hooks) });
        }
        catch (...)
        {
            // Rule #18. Recovery: this window takes no part in the trail (its ‹ › stay disabled); the others are unaffected.
            ::Agentmaster::AgentLogCaughtException(L"_TabTrailRegisterWindow");
        }
    }

    void TerminalPage::_TabTrailUnregisterWindow() noexcept
    {
        const auto token = std::exchange(_tabTrailToken, uint64_t{ 0 });
        if (token == 0)
        {
            return;
        }
        try
        {
            auto& hub = TrailHub();
            const std::lock_guard<std::mutex> hold{ hub.windowsMutex };
            std::erase_if(hub.windows, [token](const TabTrailWindowSlot& slot) { return slot.token == token; });
        }
        catch (...)
        {
            // Rule #18. Recovery: the slot stays; its functions hold the page weakly, so they answer "not here" from now on.
            ::Agentmaster::AgentLogCaughtException(L"_TabTrailUnregisterWindow");
        }
    }

    // ===== the buttons =========================================================================================================

    void TerminalPage::_TabTrailWireButtons() noexcept
    {
        try
        {
            if (!_tabRow)
            {
                return;
            }
            auto tabRowImpl = winrt::get_self<implementation::TabRowControl>(_tabRow);
            _tabTrailBackButton = tabRowImpl->TabTrailBackButton();
            _tabTrailForwardButton = tabRowImpl->TabTrailForwardButton();
            _TabTrailWireButton(_tabTrailBackButton, -1, L"am.strip.back", L"button");
            _TabTrailWireButton(_tabTrailForwardButton, 1, L"am.strip.forward", L"button");
        }
        catch (...)
        {
            // Rule #18. Recovery: the buttons stay disabled (their XAML state); the keys and the list still work.
            ::Agentmaster::AgentLogCaughtException(L"_TabTrailWireButtons");
        }
        _TabTrailRefreshButtons();
    }

    // One ‹ or ›, of either pair: the tab row's (_TabTrailWireButtons) or the side panel header's (_InitAgentSidePanel,
    // SIDE_PANEL.md §2w). One body for the two, so they can never behave differently.
    void TerminalPage::_TabTrailWireButton(const Button& button, int direction, std::wstring_view automationId, std::wstring_view source)
    {
        if (!button)
        {
            return;
        }
        const auto weak = get_weak();
        if (!_tabTrailHoldTimer)
        {
            // One hold timer for every ‹ and › of the window (only one can be pressed at a time), made with the first one wired.
            // Its Tick reaches the page weakly and the button through the page's weak reference to the one that was pressed (a
            // handler that captured its own element would keep it alive: CLAUDE.md Gotchas).
            _tabTrailHoldTimer = DispatcherTimer{};
            _tabTrailHoldTimer.Interval(kTabTrailHoldMs);
            _tabTrailHoldTimer.Tick([weak](const IInspectable&, const IInspectable&) {
                const auto self = weak.get();
                if (!self)
                {
                    return;
                }
                try
                {
                    self->_tabTrailHoldTimer.Stop();
                    const int held = std::exchange(self->_tabTrailHoldDirection, 0);
                    const auto pressed = self->_tabTrailHoldButton.get();
                    self->_tabTrailHoldButton = nullptr;
                    if (held == 0 || !pressed || !pressed.IsEnabled())
                    {
                        return;
                    }
                    // The release that follows must not step as well (the Click fires on the release over the button).
                    self->_tabTrailHoldOpened = true;
                    self->_TabTrailOpenList(held, pressed, L"press and hold");
                }
                catch (...)
                {
                    ::Agentmaster::AgentLogCaughtException(L"tab trail: the hold timer");
                }
            });
        }
        AgentSetAutomationId(button, automationId);
        button.Click([weak, direction, source](const IInspectable&, const RoutedEventArgs&) {
            const auto self = weak.get();
            if (!self)
            {
                return;
            }
            try
            {
                self->_tabTrailHoldTimer.Stop();
                self->_tabTrailHoldDirection = 0;
                self->_tabTrailHoldButton = nullptr;
                if (std::exchange(self->_tabTrailHoldOpened, false))
                {
                    return; // the hold opened the list: this release is not a step
                }
                // On a clean tick: the step selects a tab (maybe in another window), and the tree must not change
                // inside the pointer event that is still routing.
                self->_TabRowRunMenuCommand(direction < 0 ? L"tab history: back button" : L"tab history: forward button",
                                            [direction, source](TerminalPage& page) { page._TabArrowClicked(direction, source); });
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"tab trail: a button's click");
            }
        });
        // Right-click, Shift+F10, the Menu key and a finger's hold: the list of that direction (the browser's menu).
        button.ContextRequested([weak, direction](const IInspectable& sender, const Input::ContextRequestedEventArgs& args) {
            args.Handled(true);
            const auto self = weak.get();
            const auto anchor = sender.try_as<FrameworkElement>();
            if (self && anchor)
            {
                self->_TabTrailOpenList(direction, anchor, L"right-click");
            }
        });
        // A mouse press held kTabTrailHoldMs opens the list too. handledEventsToo: the Button marks its own press
        // handled. A press re-arms the hold flag, so a hold whose release never reached the button (the release fell
        // on the open list) cannot swallow the next real click.
        button.AddHandler(UIElement::PointerPressedEvent(),
                          winrt::box_value(Input::PointerEventHandler([weak, direction](const IInspectable& sender, const Input::PointerRoutedEventArgs& args) {
                              const auto self = weak.get();
                              const auto element = sender.try_as<Button>();
                              if (!self || !element)
                              {
                                  return;
                              }
                              try
                              {
                                  self->_tabTrailHoldOpened = false;
                                  const auto point = args.GetCurrentPoint(element);
                                  if (!point.Properties().IsLeftButtonPressed())
                                  {
                                      return; // a right press is the context menu's; other buttons do nothing here
                                  }
                                  self->_tabTrailHoldDirection = direction;
                                  self->_tabTrailHoldButton = winrt::make_weak(element); // which of the two pairs the list opens under
                                  self->_tabTrailHoldTimer.Start();
                              }
                              catch (...)
                              {
                                  ::Agentmaster::AgentLogCaughtException(L"tab trail: a button's press");
                              }
                          })),
                          true);
        const auto disarm = Input::PointerEventHandler([weak](const IInspectable&, const Input::PointerRoutedEventArgs&) {
            if (const auto self = weak.get())
            {
                try
                {
                    self->_tabTrailHoldTimer.Stop();
                    self->_tabTrailHoldDirection = 0;
                    self->_tabTrailHoldButton = nullptr;
                }
                catch (...)
                {
                    ::Agentmaster::AgentLogCaughtException(L"tab trail: a button's release");
                }
            }
        });
        button.AddHandler(UIElement::PointerReleasedEvent(), winrt::box_value(disarm), true);
        button.AddHandler(UIElement::PointerExitedEvent(), winrt::box_value(disarm), true);
        button.AddHandler(UIElement::PointerCanceledEvent(), winrt::box_value(disarm), true);
    }

    void TerminalPage::_TabTrailRefreshButtons() noexcept
    {
        try
        {
            if (!_tabTrailBackButton && !_tabTrailForwardButton && !_sidePanelBackBtn && !_sidePanelForwardBtn)
            {
                return;
            }
            auto& hub = TrailHub();
            const auto windows = HubWindows();
            const auto showable = [&windows](const TabTrailStop& s) { return HubHolds(windows, s); };
            const TabTrailStop* onScreen = _tabTrailOnScreen ? &*_tabTrailOnScreen : nullptr;
            const auto cursor = hub.trail.cursor;
            const bool cursorOnScreen = onScreen && cursor >= 0 && static_cast<size_t>(cursor) < hub.trail.stops.size() &&
                                        ::Agentmaster::TabTrailSameStop(hub.trail.stops[static_cast<size_t>(cursor)], *onScreen);
            // A row exists for a stop some window holds, or for a session the registry still knows (a closed one: reopenable).
            const auto listed = [this, &windows](const TabTrailStop& s) {
                if (HubHolds(windows, s))
                {
                    return true;
                }
                return s.kind == TabTrailStopKind::Session && _sessionRegistry && _sessionRegistry->GetForCards(s.key).has_value();
            };
            const auto actionMap = _settings ? _settings.ActionMap() : nullptr;
            // What a CLICK does (TAB_TRAIL.md "What a click on ‹ › does"): a step along the trail, or the tab right beside the one
            // on screen. The lists behind the arrows are the trail's either way.
            const bool toNeighbor = _appSettings.tabArrowsNeighbor;
            const std::optional<uint32_t> tabOnScreen = toNeighbor ? _GetFocusedTabIndex() : std::nullopt;
            for (const int direction : { -1, 1 })
            {
                const auto target = ::Agentmaster::TabTrailStepTarget(hub.trail, direction, onScreen, showable);
                const bool hasRows = target.has_value() || !::Agentmaster::TabTrailListIndices(hub.trail, direction, cursorOnScreen, 1, listed).empty();
                const auto key = TabTrailKeyText(actionMap, direction < 0 ? L"Agentmaster.TabTrailBack" : L"Agentmaster.TabTrailForward");
                const std::wstring word = direction < 0 ? L"Back" : L"Forward";
                bool goes = target.has_value(); // a click has somewhere to go
                std::wstring tip;
                if (toNeighbor)
                {
                    const auto beside = ::Agentmaster::TabArrowNeighbor(_tabs.Size(), tabOnScreen, direction);
                    goes = beside.has_value();
                    if (beside)
                    {
                        // From the Agent Manager page there is no tab to be beside: › goes to the first tab, ‹ to the last.
                        const std::wstring which = tabOnScreen ? (direction < 0 ? L"The tab on the left" : L"The tab on the right") : (direction < 0 ? L"The last tab" : L"The first tab");
                        tip = which + L": \x201C" + std::wstring{ _tabs.GetAt(*beside).Title() } + L"\x201D";
                    }
                    else
                    {
                        tip = direction < 0 ? L"There is no tab on the left." : L"There is no tab on the right.";
                    }
                    if (hasRows)
                    {
                        // The keys stay the trail's, so they are named with the list, never with the click.
                        tip += L"\nRight-click or hold for the tabs you were at" + (key.empty() ? std::wstring{ L"." } : L"; " + key + L" goes " + (direction < 0 ? L"back" : L"forward") + L" through them.");
                    }
                }
                else if (target)
                {
                    const auto& stop = hub.trail.stops[*target];
                    const auto facts = HubFacts(windows, stop, /*full*/ false);
                    const std::wstring title = facts && !facts->title.empty() ? facts->title : stop.title;
                    tip = word + L" to \x201C" + title + L"\x201D";
                    if (facts && facts->windowId != _windowId)
                    {
                        tip += facts->windowName.empty() ? std::wstring{ L" in another window" } : (L" in window \x201C" + facts->windowName + L"\x201D");
                    }
                    if (!key.empty())
                    {
                        tip += L"  (" + key + L")";
                    }
                    tip += L"\nRight-click or hold for the list.";
                }
                else if (hasRows)
                {
                    tip = word + L": only closed sessions lie that way. Right-click or hold for the list, to reopen one.";
                }
                else
                {
                    tip = direction < 0 ? std::wstring{ L"Back: nothing to go back to yet." } : std::wstring{ L"Forward: nothing ahead." };
                }
                const bool enabled = goes || hasRows;
                // Enabled for its list but nowhere to step: drawn dimmed, so it reads like the browser's grayed arrow.
                const bool dimmed = enabled && !goes;
                const wchar_t* const status = goes ? L"" : (hasRows ? (toNeighbor ? L"no tab there" : L"closed sessions only") : L"nothing");
                // The face = the tip + the state, compared with what each button shows already: an unchanged face writes nothing
                // (this runs in every window at every trail change).
                const std::wstring face = tip + (goes ? L"|step" : (hasRows ? L"|rows" : L"|none")) + (toNeighbor ? L"|beside" : L"");
                const auto button = direction < 0 ? _tabTrailBackButton : _tabTrailForwardButton;
                auto& gate = direction < 0 ? _tabTrailBackFace : _tabTrailForwardFace;
                if (button && gate != face)
                {
                    button.IsEnabled(enabled);
                    button.Opacity(dimmed ? 0.45 : 1.0);
                    AgentSetTip(button, winrt::hstring{ tip });
                    AgentSetItemStatus(button, status);
                    gate = face; // last, so a throw above leaves the gate on the old face and the next refresh writes again
                }
                // The side panel header's own pair (SIDE_PANEL.md §2w), when it is built: the same words and state, its own gate.
                _SidePanelShowTrailButton(direction, enabled, dimmed, tip, status, face);
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the buttons keep their previous face until the next trail change repaints them.
            ::Agentmaster::AgentLogCaughtException(L"_TabTrailRefreshButtons");
        }
    }

    // ===== what a click on ‹ › does (TAB_TRAIL.md "What a click on ‹ › does") ===================================================
    // The user's request of 2026-12-25: "have a configuration if left and right actually on click moves to previous tab you were
    // at or moves literally the left tab or right tab. where the default is previous approach and not left right." One setting
    // for both pairs of arrows and every window (AppSettings::tabArrowsNeighbor); TerminalPage.h has the contracts.

    void TerminalPage::_TabArrowClicked(int direction, std::wstring_view source) noexcept
    {
        // Read at the click, not at the wiring: the setting can change while the button stands.
        if (_appSettings.tabArrowsNeighbor)
        {
            _TabArrowStepNeighbor(direction, source);
        }
        else
        {
            _TabTrailStep(direction, source);
        }
    }

    void TerminalPage::_TabArrowStepNeighbor(int direction, std::wstring_view source) noexcept
    {
        try
        {
            const std::wstring what = std::wstring{ direction < 0 ? L"tab-arrows left (" : L"tab-arrows right (" } + std::wstring{ source } + L")";
            const auto target = ::Agentmaster::TabArrowNeighbor(_tabs.Size(), _GetFocusedTabIndex(), direction);
            // An ordinary tab switch from here on: _SelectTab leaves the Agent Manager page, a dormant tab starts, and the trail
            // records the visit — so Alt+[ comes back from it.
            if (!target || !_SelectTab(*target))
            {
                // The end of the tab row: the boundary sound a step along the trail makes at its ends.
                ::PlaySoundW(L"SystemExclamation", nullptr, SND_ALIAS | SND_ASYNC);
                ::Agentmaster::LogNav(what + L" -> no tab on that side");
                return;
            }
            ::Agentmaster::LogNav(what + L" -> tab " + std::to_wstring(*target + 1) + L" of " + std::to_wstring(_tabs.Size()));
        }
        catch (...)
        {
            // Rule #18. Recovery: the tab on screen stays (or the switch stopped part-way, logged); the next click tries again.
            ::Agentmaster::AgentLogCaughtException(L"_TabArrowStepNeighbor");
        }
    }

    void TerminalPage::_SetTabArrowsNeighbor(bool neighbor, std::wstring_view source) noexcept
    {
        try
        {
            if (_appSettings.tabArrowsNeighbor != neighbor)
            {
                // The auto-hide switch's recipe (_SetTabRowAutoHide): the freshest disk, this ONE field, adopted here, then the
                // struct just read from disk to every other window.
                auto s = ::Agentmaster::LoadAppSettings();
                s.tabArrowsNeighbor = neighbor;
                ::Agentmaster::SaveAppSettings(s);
                _appSettings.tabArrowsNeighbor = neighbor;
                ::Agentmaster::LogNav(std::wstring{ L"tab arrows go to -> " } + (neighbor ? L"the tab beside" : L"the tab you were at") + L" (" + std::wstring{ source } + L")");
                try
                {
                    ::Agentmaster::BroadcastSettingsChanged(s, _windowId);
                }
                catch (...)
                {
                    // Saved and applied here; another window adopts it at its next broadcast or launch (Rule #18: logged).
                    ::Agentmaster::AgentLogCaughtException(L"_SetTabArrowsNeighbor broadcast");
                }
            }
            _TabTrailRefreshButtons(); // both pairs' tips and dimming say what a click does now; noexcept
            // This window's cog, if it is open, shows the value now (its choice box is the other writer).
            if (const auto ipc = _agentManagerContent.get())
            {
                if (auto* const mgr = winrt::get_self<implementation::AgentManagerContent>(ipc))
                {
                    mgr->SyncTabArrowsChoice(neighbor);
                }
            }
        }
        catch (...)
        {
            // The change stopped part-way: what was saved stays saved, and the next apply / cog open re-reads it (Rule #18).
            ::Agentmaster::AgentLogCaughtException(L"_SetTabArrowsNeighbor");
        }
    }

    void TerminalPage::_TabArrowsQueueRefresh() noexcept
    {
        if (!_appSettings.tabArrowsNeighbor || _tabArrowsRefreshQueued)
        {
            return; // the arrows follow the trail (its own changes repaint them), or a tick is on its way
        }
        _tabArrowsRefreshQueued = true;
        try
        {
            Dispatcher().RunAsync(winrt::Windows::UI::Core::CoreDispatcherPriority::Low, [weak = get_weak()]() {
                if (const auto self = weak.get())
                {
                    self->_tabArrowsRefreshQueued = false; // re-armed BEFORE the work, so no outcome can leave the latch shut
                    self->_TabTrailRefreshButtons(); // noexcept
                }
            });
        }
        catch (...)
        {
            // The dispatcher refused the hop (the window is tearing down). Recovery: the next change asks again. Rule #18.
            _tabArrowsRefreshQueued = false;
            ::Agentmaster::AgentLogCaughtException(L"_TabArrowsQueueRefresh");
        }
    }

    // ===== what a window holds ================================================================================================

    std::optional<::Agentmaster::TabTrailStop> TerminalPage::_TabTrailStopForTab(const winrt::TerminalApp::Tab& tab, bool withFacts)
    {
        if (!tab || (_settingsTab && tab == _settingsTab))
        {
            return std::nullopt; // the Settings tab is transient: never a stop (the window record skips it too)
        }
        TabTrailStop stop;
        stop.windowId = _windowId;
        if (withFacts)
        {
            stop.title = std::wstring{ tab.Title() };
        }
        if (auto sessionId = _ClaudeSessionForTab(tab); !sessionId.empty())
        {
            stop.kind = TabTrailStopKind::Session;
            stop.key = std::move(sessionId);
            if (withFacts && _sessionRegistry)
            {
                if (const auto lean = _sessionRegistry->GetForCards(stop.key))
                {
                    stop.folder = ::Agentmaster::EffectiveWorkingDir(_appSettings.tabColorMode, *lean);
                }
            }
            return stop;
        }
        auto ident = ReadShellIdent(_GetTabImpl(tab));
        if (ident.key.empty())
        {
            return std::nullopt; // no terminal in it: nothing the trail could find again
        }
        stop.kind = TabTrailStopKind::Shell;
        stop.key = ident.key;
        stop.folder = std::move(ident.cwd);
        // From now on "does this window hold that shell?" is one lookup (_TabTrailTabHere).
        _tabTrailShellTabs.insert_or_assign(std::move(ident.key), winrt::make_weak(tab));
        return stop;
    }

    winrt::TerminalApp::Tab TerminalPage::_TabTrailTabHere(const ::Agentmaster::TabTrailStop& stop) noexcept
    {
        try
        {
            if (stop.key.empty())
            {
                return nullptr; // a pending shell has no tab yet
            }
            if (stop.kind == TabTrailStopKind::Session)
            {
                const auto it = _claudeTabs.find(stop.key);
                return it != _claudeTabs.end() ? it->second.get() : nullptr;
            }
            const auto it = _tabTrailShellTabs.find(stop.key);
            if (it == _tabTrailShellTabs.end())
            {
                return nullptr;
            }
            auto tab = it->second.get();
            uint32_t index{};
            // A removed tab can outlive its removal for a beat (a pending coroutine holds it): only a tab still in the strip counts.
            if (!tab || !_tabs.IndexOf(tab, index))
            {
                _tabTrailShellTabs.erase(it);
                return nullptr;
            }
            return tab;
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_TabTrailTabHere");
            return nullptr;
        }
    }

    std::optional<::Agentmaster::TabTrailStopFacts> TerminalPage::_TabTrailFactsHere(const ::Agentmaster::TabTrailStop& stop, bool full) noexcept
    {
        try
        {
            const auto tab = _TabTrailTabHere(stop);
            if (!tab)
            {
                return std::nullopt;
            }
            TabTrailStopFacts facts;
            facts.title = std::wstring{ tab.Title() };
            facts.windowId = _windowId;
            std::wstring name{ _WindowProperties.WindowName() };
            if (name != ::Agentmaster::kQuakeWindowName)
            {
                facts.windowName = std::move(name); // "_quake" is Windows Terminal's quake switch, never a name to show
            }
            if (!full)
            {
                return facts;
            }
            if (stop.kind == TabTrailStopKind::Session)
            {
                if (const auto lean = _sessionRegistry ? _sessionRegistry->GetForCards(stop.key) : std::nullopt)
                {
                    facts.folder = ::Agentmaster::EffectiveWorkingDir(_appSettings.tabColorMode, *lean);
                    facts.dotArgb = TabTrailArgb(AgentStatusColorFor(lean->state));
                    facts.dormant = !lean->started;
                }
            }
            else
            {
                facts.folder = ReadShellIdent(_GetTabImpl(tab)).cwd;
            }
            return facts;
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_TabTrailFactsHere");
            return std::nullopt;
        }
    }

    bool TerminalPage::_TabTrailShowHere(const ::Agentmaster::TabTrailStop& stop) noexcept
    {
        try
        {
            const auto tab = _TabTrailTabHere(stop);
            if (!tab)
            {
                return false;
            }
            // _FocusClaudeSessionTab's recipe, for any tab: selecting the tab that is ALREADY selected raises no
            // SelectionChanged, so the page is left and the tab revealed explicitly then.
            if (const auto item = tab.TabViewItem())
            {
                const bool alreadySelected = (_tabView.SelectedItem() == item);
                if (alreadySelected)
                {
                    _LeaveManagerPageOntoSelectedTab(tab);
                }
                _tabView.SelectedItem(item);
                if (alreadySelected)
                {
                    _RevealTabInStrip(tab, /*leaveFullyVisibleInPlace*/ true);
                }
            }
            if (_hostingHwnd)
            {
                // The trail spans every window: a stop in this window that is behind another one comes to the front. The click
                // or key happened in a window of this process, so the process holds the foreground and may hand it over.
                const HWND hwnd = *_hostingHwnd;
                if (::IsIconic(hwnd))
                {
                    ::ShowWindow(hwnd, SW_RESTORE);
                }
                if (::GetForegroundWindow() != hwnd)
                {
                    ::SetForegroundWindow(hwnd);
                    if (::GetForegroundWindow() != hwnd)
                    {
                        ::SwitchToThisWindow(hwnd, TRUE); // belt-and-braces when the shell denies the hand-off
                    }
                }
            }
            return true;
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_TabTrailShowHere");
            return false;
        }
    }

    std::unordered_map<std::wstring, int32_t> TerminalPage::_TabTrailShellPlaces() noexcept
    {
        std::unordered_map<std::wstring, int32_t> places;
        try
        {
            // The window record saves every tab that is neither managed nor the Settings tab as a shell, in strip order, and a
            // restore re-makes them in that order: a shell's place counts every such tab (a key-less one too, to stay aligned).
            const AgentClaudeTabIndex bound{ _claudeTabs };
            int32_t place = 0;
            for (const auto& tab : _tabs)
            {
                if ((_settingsTab && tab == _settingsTab) || bound.Find(tab))
                {
                    continue;
                }
                auto ident = ReadShellIdent(_GetTabImpl(tab));
                if (!ident.key.empty())
                {
                    places.insert_or_assign(std::move(ident.key), place);
                }
                ++place;
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: this window's shells are left out of this save (each answers as gone to the writer).
            ::Agentmaster::AgentLogCaughtException(L"_TabTrailShellPlaces");
            places.clear();
        }
        return places;
    }

    // ===== recording ===========================================================================================================

    void TerminalPage::_TabTrailNoteSelection(const winrt::TerminalApp::Tab& tab) noexcept
    {
        // Arrows set to the neighbors go stale at EVERY selection, a selection the trail does not note included (the Settings
        // tab is no stop, a visit passed through records nothing): repaint them on their own tick. A flag test otherwise.
        _TabArrowsQueueRefresh();
        try
        {
            if (!_tabTrailToken || _windowRecordTeardownFlushed)
            {
                return;
            }
            if (!tab)
            {
                // The Agent Manager page came on screen: no stop (the user's pick), but Back from here goes to where you were.
                _tabTrailOnScreen.reset();
                _TabTrailRefreshButtons();
                return;
            }
            _tabTrailOnScreen = _TabTrailStopForTab(tab, /*withFacts*/ false);
            if (!_activated)
            {
                // A background window's selection is not where the user looks: its activation records it when they come here.
                _TabTrailRefreshButtons();
                return;
            }
            if (_commandPaletteIs(Visibility::Visible))
            {
                _tabTrailVisitOwedAfterPalette = true; // the tab switcher previews: one stop, at its close
                _TabTrailRefreshButtons();
                return;
            }
            _TabTrailRecordVisit(tab, /*afterClose*/ _removing, L"tab switch");
        }
        catch (...)
        {
            // Rule #18. Recovery: this visit is not recorded; the next one is.
            ::Agentmaster::AgentLogCaughtException(L"_TabTrailNoteSelection");
        }
    }

    void TerminalPage::_TabTrailRecordVisit(const winrt::TerminalApp::Tab& tab, bool afterClose, std::wstring_view why)
    {
        auto& hub = TrailHub();
        if (hub.frozen || !hub.loaded)
        {
            return;
        }
        const auto stop = _TabTrailStopForTab(tab, /*withFacts*/ true);
        if (!stop)
        {
            return;
        }
        const int64_t now = TabTrailNowUnixMs();
        const auto windows = HubWindows();
        if (hub.pendingArrival)
        {
            // A jump moved the trail here already: its arrival only refreshes the stop's facts. Anything else (a different
            // tab, a late arrival) ends the expectation and is an ordinary visit.
            const bool arrival = now <= hub.pendingArrivalUntilMs && ::Agentmaster::TabTrailSameStop(*hub.pendingArrival, *stop);
            hub.pendingArrival.reset();
            if (arrival)
            {
                const auto cursor = hub.trail.cursor;
                if (cursor >= 0 && static_cast<size_t>(cursor) < hub.trail.stops.size() && ::Agentmaster::TabTrailSameStop(hub.trail.stops[static_cast<size_t>(cursor)], *stop))
                {
                    ::Agentmaster::detail::TabTrailRefreshFacts(hub.trail.stops[static_cast<size_t>(cursor)], *stop);
                }
                hub.dirty = true;
                _TabTrailScheduleSave();
                HubBroadcastChanged(windows);
                return;
            }
        }
        const auto showable = [&windows](const TabTrailStop& s) { return HubHolds(windows, s); };
        const auto result = afterClose ? ::Agentmaster::TabTrailVisitAfterClose(hub.trail, *stop, now, showable) : ::Agentmaster::TabTrailVisit(hub.trail, *stop, now);
        if (result == ::Agentmaster::TabTrailVisitResult::Ignored)
        {
            return;
        }
        hub.dirty = true;
        _TabTrailScheduleSave();
        HubBroadcastChanged(windows);
        (void)why; // named for the callers' failure lines (their catch); an ordinary visit is not logged (one per tab switch)
    }

    void TerminalPage::_TabTrailNoteWindowActivated() noexcept
    {
        try
        {
            if (!_tabTrailToken || _windowRecordTeardownFlushed || _managerPageVisible)
            {
                return; // the page is no stop
            }
            if (_commandPaletteIs(Visibility::Visible))
            {
                _tabTrailVisitOwedAfterPalette = true;
                return;
            }
            if (const auto tab = _GetFocusedTab())
            {
                // One trail across windows: coming to this window is arriving at the tab it shows (a quick Alt+Tab through
                // windows only passes through, the same rule as a quick tab step).
                _TabTrailRecordVisit(tab, /*afterClose*/ false, L"window activated");
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_TabTrailNoteWindowActivated");
        }
    }

    void TerminalPage::_TabTrailNotePaletteClosed() noexcept
    {
        if (!std::exchange(_tabTrailVisitOwedAfterPalette, false))
        {
            return;
        }
        try
        {
            if (_activated && !_managerPageVisible && !_windowRecordTeardownFlushed)
            {
                if (const auto tab = _GetFocusedTab())
                {
                    _tabTrailOnScreen = _TabTrailStopForTab(tab, /*withFacts*/ false);
                    _TabTrailRecordVisit(tab, /*afterClose*/ false, L"tab switcher closed");
                }
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_TabTrailNotePaletteClosed");
        }
    }

    void TerminalPage::_TabTrailNoteSessionRekey(const std::wstring& oldId, const std::wstring& newId) noexcept
    {
        try
        {
            // What this window shows follows the tab too (a /clear in the focused tab).
            if (_tabTrailOnScreen && _tabTrailOnScreen->kind == TabTrailStopKind::Session && _tabTrailOnScreen->key == oldId)
            {
                _tabTrailOnScreen->key = newId;
            }
            auto& hub = TrailHub();
            if (hub.frozen || !hub.loaded || !::Agentmaster::TabTrailRekeySession(hub.trail, oldId, newId))
            {
                return;
            }
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[tab-trail] the stops of " + ::Agentmaster::ShortId(oldId) + L" follow their tab to " + ::Agentmaster::ShortId(newId) + L"\n");
            hub.dirty = true;
            _TabTrailScheduleSave();
            HubBroadcastChanged(HubWindows());
        }
        catch (...)
        {
            // Rule #18. Recovery: the old id's stops read as a closed session (dimmed, reopenable) instead of the tab.
            ::Agentmaster::AgentLogCaughtException(L"_TabTrailNoteSessionRekey");
        }
    }

    void TerminalPage::_TabTrailNoteShellAdopted(const winrt::TerminalApp::Tab& tab, const std::wstring& sessionId) noexcept
    {
        try
        {
            if (!tab || sessionId.empty())
            {
                return;
            }
            const auto ident = ReadShellIdent(_GetTabImpl(tab));
            if (ident.key.empty())
            {
                return;
            }
            if (_tabTrailOnScreen && _tabTrailOnScreen->kind == TabTrailStopKind::Shell && ::Agentmaster::TabTrailSameStop(*_tabTrailOnScreen, TabTrailStop{ TabTrailStopKind::Shell, ident.key }))
            {
                _tabTrailOnScreen->kind = TabTrailStopKind::Session;
                _tabTrailOnScreen->key = sessionId;
            }
            auto& hub = TrailHub();
            if (hub.frozen || !hub.loaded || !::Agentmaster::TabTrailConvertShellToSession(hub.trail, ident.key, sessionId))
            {
                return;
            }
            hub.dirty = true;
            _TabTrailScheduleSave();
            HubBroadcastChanged(HubWindows());
        }
        catch (...)
        {
            // Rule #18. Recovery: the tab's old shell stops read as gone (pruned at the next save); its next visit is a session stop.
            ::Agentmaster::AgentLogCaughtException(L"_TabTrailNoteShellAdopted");
        }
    }

    void TerminalPage::_TabTrailNoteTabRemoved(const winrt::TerminalApp::Tab& tab) noexcept
    {
        try
        {
            if (!_tabTrailToken || !tab)
            {
                return;
            }
            for (auto it = _tabTrailShellTabs.begin(); it != _tabTrailShellTabs.end();)
            {
                const auto held = it->second.get();
                it = (!held || held == tab) ? _tabTrailShellTabs.erase(it) : std::next(it);
            }
            if (_windowRecordTeardownFlushed || TrailHub().frozen)
            {
                return; // the window is going away: its teardown flush already saved the trail as it stood
            }
            // A closed session's stop is stepped over from now on (it stays in the lists), and a gone shell is pruned at the
            // next save: every window's ‹ › may change.
            TrailHub().dirty = true;
            _TabTrailScheduleSave();
            HubBroadcastChanged(HubWindows());
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_TabTrailNoteTabRemoved");
        }
    }

    void TerminalPage::_TabTrailNoteRestoredShells() noexcept
    {
        try
        {
            if (!_tabTrailToken)
            {
                return;
            }
            // The window's shells in strip order — the order the record re-made them in — each remembered for the lookups.
            const AgentClaudeTabIndex bound{ _claudeTabs };
            std::vector<std::wstring> keys;
            for (const auto& tab : _tabs)
            {
                if ((_settingsTab && tab == _settingsTab) || bound.Find(tab))
                {
                    continue;
                }
                auto ident = ReadShellIdent(_GetTabImpl(tab));
                if (!ident.key.empty())
                {
                    _tabTrailShellTabs.insert_or_assign(ident.key, winrt::make_weak(tab));
                }
                keys.push_back(std::move(ident.key)); // a key-less shell keeps its place (the saved places count it)
            }
            auto& hub = TrailHub();
            if (hub.frozen || !hub.loaded)
            {
                return;
            }
            const auto before = hub.trail.stops.size();
            const auto resolved = ::Agentmaster::TabTrailResolveRestoredShells(hub.trail, _windowId, keys);
            if (resolved == 0 && hub.trail.stops.size() == before)
            {
                return; // this window had no pending shell stops
            }
            // The resolve only removes (places this window did not restore, neighbors merged), so the trail never grows here.
            const auto removed = before >= hub.trail.stops.size() ? before - hub.trail.stops.size() : size_t{ 0 };
            ::Agentmaster::AppendStateLog(L"hooks.log",
                                          L"[tab-trail] window " + ::Agentmaster::ShortId(_windowId) + L": " + std::to_wstring(resolved) + L" saved shell stops found their tabs, " +
                                              std::to_wstring(removed) + L" left the trail (their tab did not come back, or merged)\n");
            hub.dirty = true;
            _TabTrailScheduleSave();
            HubBroadcastChanged(HubWindows());
        }
        catch (...)
        {
            // Rule #18. Recovery: this window's saved shell stops stay pending (hidden, never stepped to) until the cap drops them.
            ::Agentmaster::AgentLogCaughtException(L"_TabTrailNoteRestoredShells");
        }
    }

    // ===== saving ==============================================================================================================

    void TerminalPage::_TabTrailScheduleSave() noexcept
    {
        try
        {
            if (!_tabTrailSaveTimer)
            {
                _tabTrailSaveTimer = DispatcherTimer{};
                _tabTrailSaveTimer.Interval(kTabTrailSaveDelayMs);
                _tabTrailSaveTimer.Tick([weak = get_weak()](const IInspectable&, const IInspectable&) {
                    if (const auto self = weak.get())
                    {
                        try
                        {
                            self->_tabTrailSaveTimer.Stop();
                        }
                        catch (...)
                        {
                            ::Agentmaster::AgentLogCaughtException(L"tab trail: the save timer");
                        }
                    }
                    HubSaveIfDirty(L"debounced");
                });
            }
            // Restart: a run of tab switches writes once, kTabTrailSaveDelayMs after the last one.
            _tabTrailSaveTimer.Stop();
            _tabTrailSaveTimer.Start();
        }
        catch (...)
        {
            // Rule #18. Recovery: the trail stays dirty; the next change, another window's timer or the teardown flush saves it.
            ::Agentmaster::AgentLogCaughtException(L"_TabTrailScheduleSave");
        }
    }

    void TerminalPage::_TabTrailFlushForTeardown(bool quitting) noexcept
    {
        try
        {
            auto& hub = TrailHub();
            if (hub.frozen)
            {
                return; // an earlier window of this quit saved it already
            }
            // Saved NOW, while this window still holds its tabs: the archive that follows makes its sessions "closed" and its
            // shells gone, which is not what the next start should read back.
            hub.dirty = hub.dirty || hub.loaded;
            HubSaveIfDirty(quitting ? L"quit" : L"window close");
            if (quitting)
            {
                hub.frozen = true;
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[tab-trail] saved at the quit (" + std::to_wstring(hub.trail.stops.size()) + L" stops); frozen for the rest of this run\n");
            }
            if (_tabTrailSaveTimer)
            {
                _tabTrailSaveTimer.Stop();
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_TabTrailFlushForTeardown");
        }
    }

    // ===== going places ========================================================================================================

    bool TerminalPage::_TabTrailJump(size_t index, ::Agentmaster::TabTrailStop stop, std::wstring_view source)
    {
        auto& hub = TrailHub();
        if (hub.frozen || index >= hub.trail.stops.size())
        {
            return false;
        }
        const auto windows = HubWindows();
        const auto holder = HubHolder(windows, stop);
        if (!holder)
        {
            return false;
        }
        const int64_t now = TabTrailNowUnixMs();
        // The cursor moves FIRST, and the arrival is expected, so the selection the show causes (here, or in the window that
        // holds the tab, at its activation) is absorbed instead of recorded as a new visit.
        ::Agentmaster::TabTrailArrive(hub.trail, index, now);
        hub.pendingArrival = hub.trail.stops[index];
        hub.pendingArrivalUntilMs = now + kTabTrailArrivalWindowMs;
        hub.dirty = true;
        ::Agentmaster::LogNav(L"tab-history " + std::wstring{ source } + L" -> " + (stop.kind == TabTrailStopKind::Session ? L"session " : L"shell ") + ::Agentmaster::ShortId(stop.key) +
                              (holder->windowId == _windowId ? std::wstring{} : (L" (window " + ::Agentmaster::ShortId(holder->windowId) + L")")) +
                              L" [stop " + std::to_wstring(index + 1) + L" of " + std::to_wstring(hub.trail.stops.size()) + L"]");
        const bool shown = holder->hooks.show && holder->hooks.show(stop);
        if (!shown)
        {
            hub.pendingArrival.reset();
            ::Agentmaster::LogNav(L"tab-history " + std::wstring{ source } + L" -> the window that holds it could not show it");
        }
        _TabTrailScheduleSave();
        HubBroadcastChanged(windows);
        return shown;
    }

    void TerminalPage::_TabTrailStep(int direction, std::wstring_view source) noexcept
    {
        try
        {
            auto& hub = TrailHub();
            const auto windows = HubWindows();
            const auto showable = [&windows](const TabTrailStop& s) { return HubHolds(windows, s); };
            const TabTrailStop* onScreen = (_managerPageVisible || !_tabTrailOnScreen) ? nullptr : &*_tabTrailOnScreen;
            const auto target = ::Agentmaster::TabTrailStepTarget(hub.trail, direction, onScreen, showable);
            const std::wstring what = direction < 0 ? L"back" : L"forward";
            if (!target || !_TabTrailJump(*target, hub.trail.stops[*target], what + L" (" + std::wstring{ source } + L")"))
            {
                // Nowhere to go: the boundary sound the prompt steps (Alt+Up / Alt+Down) make at their ends.
                ::PlaySoundW(L"SystemExclamation", nullptr, SND_ALIAS | SND_ASYNC);
                ::Agentmaster::LogNav(L"tab-history " + what + L" (" + std::wstring{ source } + L") -> nowhere to go");
            }
            // A keyboard step on an auto-hidden tab row peeks it, as Ctrl+Tab does, so the user sees where they landed.
            if (source == L"key")
            {
                _PeekTabRow(static_cast<uint32_t>(::Agentmaster::kTabRowPeekMs), false);
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: nothing moved (or the move stopped part-way, logged); the next press tries again.
            ::Agentmaster::AgentLogCaughtException(L"_TabTrailStep");
        }
    }

    void TerminalPage::_TabTrailGoToStop(::Agentmaster::TabTrailStop stop, size_t indexWhenListed, std::wstring_view source) noexcept
    {
        try
        {
            auto& hub = TrailHub();
            // The trail may have changed between the list's build and the click: re-find the stop, nearest to where it was.
            std::optional<size_t> index;
            if (indexWhenListed < hub.trail.stops.size() && ::Agentmaster::TabTrailSameStop(hub.trail.stops[indexWhenListed], stop))
            {
                index = indexWhenListed;
            }
            else
            {
                size_t best = SIZE_MAX;
                for (size_t i = 0; i < hub.trail.stops.size(); ++i)
                {
                    if (!::Agentmaster::TabTrailSameStop(hub.trail.stops[i], stop))
                    {
                        continue;
                    }
                    const size_t distance = i > indexWhenListed ? i - indexWhenListed : indexWhenListed - i;
                    if (!index || distance < best)
                    {
                        index = i;
                        best = distance;
                    }
                }
            }
            const auto windows = HubWindows();
            if (index && HubHolds(windows, stop))
            {
                _TabTrailJump(*index, std::move(stop), source);
                return;
            }
            if (stop.kind == TabTrailStopKind::Session && _sessionRegistry)
            {
                if (const auto lean = _sessionRegistry->GetForCards(stop.key))
                {
                    if (lean->live)
                    {
                        // Open, but in no window's strip (a background session's card): the Activate path opens it.
                        ::Agentmaster::LogNav(L"tab-history " + std::wstring{ source } + L" -> activate " + ::Agentmaster::ShortId(stop.key) + L" (open, no tab)");
                        _ActivateClaudeSession(winrt::hstring{ stop.key });
                        return;
                    }
                    // A CLOSED session: the user's note — "a dialog where user needs to click open with info of what it is".
                    _TabTrailAskReopenSession(stop.key, stop);
                    return;
                }
            }
            ::PlaySoundW(L"SystemExclamation", nullptr, SND_ALIAS | SND_ASYNC);
            ::Agentmaster::LogNav(L"tab-history " + std::wstring{ source } + L" -> its tab is gone");
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_TabTrailGoToStop");
        }
    }

    // ===== the lists ===========================================================================================================

    void TerminalPage::_TabTrailOpenList(int direction, const winrt::Windows::UI::Xaml::FrameworkElement& anchor, std::wstring_view source) noexcept
    {
        try
        {
            auto& hub = TrailHub();
            const auto windows = HubWindows();
            const TabTrailStop* onScreen = (_managerPageVisible || !_tabTrailOnScreen) ? nullptr : &*_tabTrailOnScreen;
            const auto cursor = hub.trail.cursor;
            const bool cursorOnScreen = onScreen && cursor >= 0 && static_cast<size_t>(cursor) < hub.trail.stops.size() &&
                                        ::Agentmaster::TabTrailSameStop(hub.trail.stops[static_cast<size_t>(cursor)], *onScreen);
            // Each listed stop's row, decided once: its live facts from the window that holds it, else a closed session's.
            struct Row
            {
                size_t index{};
                TabTrailStop stop;
                std::optional<TabTrailStopFacts> facts; // set = a tab some window holds
                bool closed{ false }; // a session the registry knows, open in no window
            };
            const auto listed = [this, &windows](const TabTrailStop& s) {
                if (HubHolds(windows, s))
                {
                    return true;
                }
                return s.kind == TabTrailStopKind::Session && _sessionRegistry && _sessionRegistry->GetForCards(s.key).has_value();
            };
            const auto indices = ::Agentmaster::TabTrailListIndices(hub.trail, direction, cursorOnScreen,
                                                                    direction == 0 ? ::Agentmaster::kTabTrailMaxStops : ::Agentmaster::kTabTrailMenuRows, listed);
            std::vector<Row> rows;
            rows.reserve(indices.size());
            for (const auto i : indices)
            {
                Row row;
                row.index = i;
                row.stop = hub.trail.stops[i];
                row.facts = HubFacts(windows, row.stop, /*full*/ true);
                row.closed = !row.facts;
                rows.push_back(std::move(row));
            }

            MenuFlyout menu{};
            menu.Placement(Primitives::FlyoutPlacementMode::BottomEdgeAlignedLeft);
            const auto weak = get_weak();
            const int64_t now = TabTrailNowUnixMs();
            const auto addHeader = [&menu](const wchar_t* words) {
                MenuFlyoutItem header{};
                header.Text(words);
                header.IsEnabled(false);
                menu.Items().Append(header);
            };
            const auto addRow = [&](const Row& row) {
                const bool here = row.index == static_cast<size_t>(std::max<int32_t>(cursor, 0)) && cursorOnScreen;
                const std::wstring title = row.facts && !row.facts->title.empty() ? row.facts->title : (row.stop.title.empty() ? std::wstring{ L"(untitled)" } : row.stop.title);
                const std::wstring folder = row.facts && !row.facts->folder.empty() ? row.facts->folder : row.stop.folder;
                // The right-hand dim column: where you are, closed, another window, and how long ago you left it.
                std::wstring hint;
                if (here)
                {
                    hint = L"you are here";
                }
                else
                {
                    if (row.closed)
                    {
                        hint = L"closed \x00B7 ";
                    }
                    else if (row.facts->windowId != _windowId)
                    {
                        hint = row.facts->windowName.empty() ? std::wstring{ L"other window \x00B7 " } : (row.facts->windowName + L" \x00B7 ");
                    }
                    const int64_t left = row.stop.leftAtUnixMs > 0 ? row.stop.leftAtUnixMs : row.stop.arrivedAtUnixMs;
                    hint += left > 0 ? ::Agentmaster::TabTrailAgoText(now - left) : std::wstring{ L"earlier" };
                }
                MenuFlyoutItem item{};
                item.Text(winrt::hstring{ title });
                item.KeyboardAcceleratorTextOverride(winrt::hstring{ hint });
                if (row.stop.kind == TabTrailStopKind::Shell)
                {
                    item.Icon(TabTrailGlyphIcon(L"\xE756")); // CommandPrompt: a shell tab
                }
                else if (const auto dot = TabTrailDotIcon(row.closed ? kTabTrailClosedDotArgb : (row.facts ? row.facts->dotArgb : 0)))
                {
                    item.Icon(dot);
                }
                if (row.closed)
                {
                    item.Opacity(0.6); // dimmed: not open anywhere — a click asks first (the reopen dialog)
                }
                std::wstring tip = title;
                if (!folder.empty())
                {
                    tip += L"\n" + folder;
                }
                if (row.closed)
                {
                    tip += L"\nClosed. Click to see what it is and reopen it.";
                }
                else if (row.facts && row.facts->dormant)
                {
                    tip += L"\nNot started yet: going there starts it, as a click on its tab does.";
                }
                AgentSetTip(item, winrt::hstring{ tip });
                AgentSetAutomationId(item, L"am.strip.history.row." + std::to_wstring(row.index));
                AgentSetItemStatus(item, here ? L"current" : (row.closed ? L"closed" : L""));
                if (here)
                {
                    item.IsEnabled(false); // you are there already
                }
                item.Click([weak, stop = row.stop, index = row.index](const IInspectable&, const RoutedEventArgs&) {
                    if (const auto self = weak.get())
                    {
                        // One tick later: the menu is still closing, and the jump selects a tab (maybe in another window).
                        self->_TabRowRunMenuCommand(L"tab history: a row", [stop, index](TerminalPage& page) { page._TabTrailGoToStop(stop, index, L"list"); });
                    }
                });
                menu.Items().Append(item);
            };

            if (rows.empty())
            {
                addHeader(direction < 0 ? L"Nothing to go back to yet" : (direction > 0 ? L"Nothing ahead" : L"No tabs visited yet"));
            }
            else if (direction != 0)
            {
                addHeader(direction < 0 ? L"BACK TO" : L"FORWARD TO");
                for (const auto& row : rows)
                {
                    addRow(row);
                }
            }
            else
            {
                // The whole trail, newest at the top: the stops ahead, where you are, the stops behind.
                const auto at = static_cast<size_t>(std::max<int32_t>(cursor, 0));
                bool aheadHeader = false;
                bool behindHeader = false;
                for (const auto& row : rows)
                {
                    if (row.index > at && !aheadHeader)
                    {
                        addHeader(L"AHEAD \x2014 FORWARD");
                        aheadHeader = true;
                    }
                    if (row.index == at)
                    {
                        if (aheadHeader)
                        {
                            menu.Items().Append(MenuFlyoutSeparator{});
                        }
                        addRow(row);
                        continue;
                    }
                    if (row.index < at && !behindHeader)
                    {
                        if (menu.Items().Size() > 0)
                        {
                            menu.Items().Append(MenuFlyoutSeparator{});
                        }
                        addHeader(L"BEHIND \x2014 BACK");
                        behindHeader = true;
                    }
                    addRow(row);
                }
            }
            if (direction != 0)
            {
                // The browser's "Show full history": the whole trail. From the side panel's arrows (SIDE_PANEL.md §2w) it opens
                // where this list stands; from the tab row's, under the ▾ button, whose menu lists it too.
                const bool fromPanel = anchor && (anchor == _sidePanelBackBtn || anchor == _sidePanelForwardBtn);
                const auto wholeAt = winrt::make_weak(fromPanel ? anchor : FrameworkElement{ _tabRowMenuButton });
                menu.Items().Append(MenuFlyoutSeparator{});
                MenuFlyoutItem all{};
                all.Text(L"Tab history\x2026");
                all.Icon(TabTrailGlyphIcon(L"\xE823")); // Recent
                AgentSetAutomationId(all, L"am.strip.history.all");
                AgentSetTip(all, L"Every tab you visited, in every window, newest first: where you are, what lies ahead and behind, and closed sessions to reopen.");
                all.Click([weak, wholeAt](const IInspectable&, const RoutedEventArgs&) {
                    if (const auto self = weak.get())
                    {
                        self->_TabRowRunMenuCommand(L"tab history: the whole list", [wholeAt](TerminalPage& page) {
                            page._TabTrailOpenList(0, wholeAt.get(), L"half list");
                        });
                    }
                });
                menu.Items().Append(all);
            }
            ::Agentmaster::LogNav(L"tab-history list (" + std::wstring{ source } + L", " + (direction < 0 ? L"back" : (direction > 0 ? L"forward" : L"all")) + L"): " +
                                  std::to_wstring(rows.size()) + L" rows");
            if (anchor)
            {
                menu.ShowAt(anchor);
            }
            else if (_tabContent)
            {
                // Opened by a key or the palette: at the top-left of the content, where the eye already is.
                menu.ShowAt(_tabContent, winrt::Windows::Foundation::Point{ 16.0f, 8.0f });
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: no list opens; the buttons and keys still step.
            ::Agentmaster::AgentLogCaughtException(L"_TabTrailOpenList");
        }
    }

    // ===== the reopen dialog ===================================================================================================

    winrt::fire_and_forget TerminalPage::_TabTrailAskReopenSession(std::wstring sessionId, ::Agentmaster::TabTrailStop stop)
    {
        if (_tabTrailReopenPromptShowing)
        {
            co_return; // one at a time: a second click while it shows does nothing
        }
        const auto presenter{ _dialogPresenter.get() };
        if (!presenter)
        {
            co_return; // a window still starting has nowhere to show it: the click does nothing
        }
        _tabTrailReopenPromptShowing = true; // set BEFORE the first co_await, so a second click in the same tick dedupes
        const auto weak = get_weak();
        // Terminate-net: an exception escaping a fire_and_forget is std::terminate (every window). Contain it, and re-arm the
        // dedupe flag in the catch, or the dialog could never show again in this window.
        try
        {
            const int64_t now = TabTrailNowUnixMs();
            // The full record (Get): the waiting prompts are counted from its queue.
            const auto info = _sessionRegistry ? _sessionRegistry->Get(sessionId) : std::nullopt;
            const std::wstring title = info && !info->title.empty() ? info->title : (stop.title.empty() ? std::wstring{ L"(untitled)" } : stop.title);
            const std::wstring folder = info ? ::Agentmaster::EffectiveWorkingDir(_appSettings.tabColorMode, *info) : stop.folder;
            const std::wstring launchDir = info ? info->workingDir : stop.folder;

            StackPanel body{};
            body.Spacing(6);
            TextBlock heading{};
            heading.Text(winrt::hstring{ title });
            heading.FontSize(16);
            heading.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
            heading.TextWrapping(TextWrapping::Wrap);
            body.Children().Append(heading);
            // One "label: value" line per fact the session has (a fact it lacks is left out, never shown as empty).
            const auto addLine = [&body](const wchar_t* label, const std::wstring& value) {
                if (value.empty())
                {
                    return;
                }
                TextBlock line{};
                line.TextWrapping(TextWrapping::Wrap);
                line.IsTextSelectionEnabled(true);
                winrt::Windows::UI::Xaml::Documents::Run name{};
                name.Text(winrt::hstring{ std::wstring{ label } + L":  " });
                name.Foreground(SolidColorBrush{ winrt::Windows::UI::ColorHelper::FromArgb(0xFF, 0x9A, 0x9A, 0x9A) });
                winrt::Windows::UI::Xaml::Documents::Run text{};
                text.Text(winrt::hstring{ value });
                line.Inlines().Append(name);
                line.Inlines().Append(text);
                body.Children().Append(line);
            };
            addLine(L"Folder", folder);
            if (info)
            {
                addLine(L"Branch", info->branch);
                addLine(L"Agent", info->kind == ::Agentmaster::AgentKind::Codex ? std::wstring{ L"Codex" } : std::wstring{ L"Claude Code" });
                addLine(L"State when it closed", std::wstring{ TabTrailStateWords(info->state) });
                addLine(L"Created", info->createdUnixMs > 0 ? TabTrailWhenText(info->createdUnixMs, now) : std::wstring{});
                addLine(L"Last active", info->lastActivityUnixMs > 0 ? TabTrailWhenText(info->lastActivityUnixMs, now) : std::wstring{});
                size_t waiting = 0;
                for (const auto& prompt : info->queue)
                {
                    if (prompt.status == ::Agentmaster::PromptStatus::Pending)
                    {
                        ++waiting;
                    }
                }
                addLine(L"Waiting prompts", waiting > 0 ? std::to_wstring(waiting) + L" in its Prompt Queue" : std::wstring{});
            }
            addLine(L"You left it", stop.leftAtUnixMs > 0 ? TabTrailWhenText(stop.leftAtUnixMs, now) : std::wstring{});
            try
            {
                auto note = ::Agentmaster::GetSessionNote(sessionId).text;
                if (note.size() > 400)
                {
                    note = note.substr(0, 400) + L"\x2026"; // the dialog shows the start; the note editor shows it whole
                }
                addLine(L"Note", note);
            }
            catch (...)
            {
                // Rule #18. Recovery: the dialog shows no note line (the store could not be read now).
                ::Agentmaster::AgentLogCaughtException(L"tab trail: the reopen dialog's note");
            }
            addLine(L"Session", sessionId);

            ContentDialog dialog;
            dialog.Tag(winrt::box_value(L"agentmaster-dark")); // Agentmaster: force dark (Agent Manager UI) — see TerminalWindow::ShowDialog
            dialog.Title(winrt::box_value(L"Reopen this closed session?"));
            dialog.Content(body);
            dialog.PrimaryButtonText(L"Open");
            dialog.SecondaryButtonText(L"Transcript");
            dialog.CloseButtonText(L"Cancel");
            dialog.DefaultButton(ContentDialogButton::Primary);
            ::Agentmaster::LogNav(L"tab-history reopen-ask " + ::Agentmaster::ShortId(sessionId));
            const auto result = co_await presenter.ShowDialog(dialog);
            const auto strong = weak.get(); // ShowDialog awaits; re-acquire before touching state
            if (!strong)
            {
                co_return;
            }
            strong->_tabTrailReopenPromptShowing = false;
            if (result == ContentDialogResult::Primary)
            {
                // Read again NOW: the session may have been opened elsewhere while the dialog was up.
                const auto lean = strong->_sessionRegistry ? strong->_sessionRegistry->GetForCards(sessionId) : std::nullopt;
                if (lean && lean->live)
                {
                    ::Agentmaster::LogNav(L"tab-history reopen " + ::Agentmaster::ShortId(sessionId) + L" -> jump (it opened meanwhile)");
                    strong->_ActivateClaudeSession(winrt::hstring{ sessionId });
                }
                else if (!launchDir.empty())
                {
                    ::Agentmaster::LogNav(L"tab-history reopen " + ::Agentmaster::ShortId(sessionId) + L" -> resume here");
                    // The Sessions page's resume seam: transcript-gated (claude --resume, else a fresh conversation under the
                    // same id), the "Claude not detected" gate and its notice.
                    strong->_ResumeSessionFromDisk(sessionId, launchDir, title);
                }
                else
                {
                    ::Agentmaster::LogNav(L"tab-history reopen " + ::Agentmaster::ShortId(sessionId) + L" -> transcript (its folder is not known)");
                    strong->_ShowTranscriptOverlayForSession(sessionId, L"tab history");
                }
            }
            else if (result == ContentDialogResult::Secondary)
            {
                strong->_ShowTranscriptOverlayForSession(sessionId, L"tab history");
            }
        }
        catch (...)
        {
            if (const auto strong = weak.get())
            {
                strong->_tabTrailReopenPromptShowing = false; // re-arm (see the note above)
            }
            ::Agentmaster::AgentLogCaughtException(L"_TabTrailAskReopenSession");
        }
    }

    // ===== the actions =========================================================================================================

    // agentTabTrailBack (Alt+[ by default — the [ key itself, whatever the keyboard layout): Back. Always handled, even with
    // nowhere to go (the boundary sound plays): the key must never reach claude or the shell as ESC [.
    void TerminalPage::_HandleAgentTabTrailBack(const IInspectable& /*sender*/, const winrt::Microsoft::Terminal::Settings::Model::ActionEventArgs& args)
    {
        args.Handled(true);
        _TabTrailStep(-1, L"key");
    }

    // agentTabTrailForward (Alt+] by default): Forward. Always handled (see Back).
    void TerminalPage::_HandleAgentTabTrailForward(const IInspectable& /*sender*/, const winrt::Microsoft::Terminal::Settings::Model::ActionEventArgs& args)
    {
        args.Handled(true);
        _TabTrailStep(1, L"key");
    }

    // agentTabTrailList (no key by default; the command palette's "Tab history…"): the whole trail as a list, at the top-left
    // of the content. One tick later: the palette that ran it is still closing and would take the keyboard back from the menu.
    void TerminalPage::_HandleAgentTabTrailList(const IInspectable& /*sender*/, const winrt::Microsoft::Terminal::Settings::Model::ActionEventArgs& args)
    {
        args.Handled(true);
        _TabRowRunMenuCommand(L"tab history: the action", [](TerminalPage& page) { page._TabTrailOpenList(0, nullptr, L"action"); });
    }
}
