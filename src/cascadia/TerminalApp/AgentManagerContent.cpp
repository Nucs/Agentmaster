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
// ★ AgentManagerContent.cpp             - CORE: ctor/dtor, the Set* wiring, IPaneContent, the per-window lens, _BuildLayout, _Refresh
//   AgentManagerContent.Internal.h      - the ~48 shared file-local helpers: StateColor/Pill/StateDot/Text/Fill + path/sort utils (anonymous namespace, a per-TU copy)
//   AgentManagerContent.Board.cpp       - the Triage Board: cards, columns, splitters, _RebuildBoard
//   AgentManagerContent.Tree.cpp        - the Explorer Tree: managed/external trees, context menus, scope/sort toggles, rename, confirm dialogs
//   AgentManagerContent.Settings.cpp    - keep-awake/reopen/activate buttons + the Settings cog overlay (tabs, save, env editor, UPDATES, claude-missing)
//   AgentManagerContent.AutoTesting.cpp  - the Auto Testing: plan + selection sync, prompt compose/history, Autorunner, the Summary tab, templates
//   AgentManagerContent.Launch.cpp      - the Launch bar's HOST half: _MakeLaunchBarHost, the forwarders, LaunchBoxText / SetLaunchBoxText (the bar itself: AgentLaunchBar.{h,cpp})
// ======================================================================================
//
// Agentmaster Manager tab content (C1 "Linked Lenses"). CORE: ctor/dtor, the Set* wiring, IPaneContent, the per-window lens, _BuildLayout, _Refresh. The board/tree/auto-testing/settings/launch live in sibling AgentManagerContent.*.cpp TUs (the TerminalPage.Agent*.cpp pattern).
#include "pch.h"
#include "AgentManagerContent.h"

#include "AgentLaunchBar.h" // the shared LAUNCH BAR — the toolbar's launch row (built in _BuildLayout, shut down in the destructor)
#include "AgentTipHelpers.h" // AgentSetTip — hover tooltips with working dismissal (XAML Islands)
#include "AgentAutomation.h" // the page's AutomationIds + the names of its glyph-only buttons (E2E_TESTING.md §6.3)
#include "AgentCopyActions.h" // CopySessionField — the shared copy-menu action (same path as the per-tab overlay's copy button)
#include "AgentStatusColors.h" // ParseArgbHexColor / FormatArgbHexColor — the cog's "status flashing color" picker <-> AppSettings::flashRingColor
#include "AgentMaster/ClaudeSpawn.h" // NewSessionId (prompt ids)
#include "AgentMaster/Persistence.h" // templates: load/save/apply
#include "AgentMaster/ProfileBootstrap.h" // the cog's Profile row (active dir + Change… picker)
#include "AgentMaster/RefreshPacing.h" // ManagerRefreshGapMs / ShouldLogSlowManagerRebuild — the registry-driven rebuild pacing (UI_THREAD.md §12)
#include "AgentMaster/SessionRegistry.h"
#include "AgentMaster/Engine.h" // RecoverableWindows (the "Reopen Windows (N)" recover button)
#include "AgentMaster/ProcessInspect.h" // ReadTranscriptInfo (read-only Auto Testing of an external) + BringClaudeWindowToFront (EXTERNAL menu)
#include "AgentMaster/TranscriptStore.h" // ReadTranscriptQuickFacts — resolve a launch-box session id's cwd
#include "AgentMaster/Updater.h" // the in-app updater: the cog's "Check for updates" + the "vX available!" label
#include "AgentMaster/WindowName.h" // THE WINDOW NAME: kMaxWindowNameLength (the header editor's MaxLength)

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

namespace winrt::TerminalApp::implementation
{
    AgentManagerContent::AgentManagerContent()
    {
        _root = Grid{};
        // Agentmaster: the Manager pane is ALWAYS dark, regardless of the Windows / Windows Terminal
        // theme (a hard product requirement). RequestedTheme(Dark) forces every built-in control in
        // this subtree (buttons, text boxes, scrollbars, combo lists, …) to render dark. Surfaces that
        // render OUTSIDE this subtree's visual root — the Popup-hosted path picker and the modal
        // overlay cards — re-assert Dark on themselves, and the confirm ContentDialogs follow
        // _root.ActualTheme() (now Dark). WT's theme passes only push brush *resources* into panes
        // (rootPane->UpdateResources) and never set RequestedTheme on pane content, so this sticks
        // across light/dark theme switches.
        _root.RequestedTheme(ElementTheme::Dark);
        _dispatcher = DispatcherQueue::GetForCurrentThread();
        _templates = ::Agentmaster::LoadTemplates(); // persisted plan templates (M8)
        // MRU for the Launch path-picker — loaded BEFORE _BuildLayout builds the launch bar (it reads the list on its
        // first open), and shared with the side panel's "+" launcher card (LaunchRecentDirs), so the window's two
        // launch bars push into ONE list.
        _launchRecentDirs = std::make_shared<AgentLaunchRecentDirs>();
        _launchRecentDirs->dirs = ::Agentmaster::LoadRecentDirs();
        _layout = ::Agentmaster::LoadLayout(); // persisted splitter geometry (pane sizes)

        // Agentmaster: paint the Manager pane an OPAQUE background. This is LOAD-BEARING for input,
        // not cosmetics. IPaneContent::BackgroundBrush() returns _root.Background(), and the WT pane
        // root is left transparent on purpose (Pane.cpp — so vintage/acrylic opacity shows through),
        // so the CONTENT must paint its own fill. A Grid with a NULL Background is not hit-test-visible,
        // so a click on the gaps between widgets (the tip of a text run, a thin border, any empty spot)
        // falls THROUGH the transparent pane -> the XAML island -> NonClientIslandWindow::_OnNcHitTest,
        // which returns HTCAPTION for any client point the island doesn't consume: the window then DRAGS
        // on left-drag and pops the system/caption menu on right-click, exactly as if you'd grabbed the
        // title bar (the user-reported "the tabs bar moves / its context menu opens" bug).
        //
        // The fill is the DARK TabViewBackground (#2e2e2e) UNCONDITIONALLY. We force this pane to dark
        // (RequestedTheme above), so the gaps must be dark too. This used to look the brush up via
        // Application.Resources().Lookup(L"UnfocusedBorderBrush"), but that resolves the resource
        // against the *application* theme — which returns the LIGHT value (#e8e8e8) whenever Windows /
        // Windows Terminal is in light mode, bleeding a light-gray rectangle through the widget gaps.
        // App.xaml defines the dark UnfocusedBorderBrush == TabViewBackground == #2e2e2e, so hardcoding
        // it here is exactly the theme-correct dark value with no light-mode bleed. (Must stay non-null /
        // opaque for the hit-testing reason above.)
        _root.Background(Fill(0xFF, 0x2E, 0x2E, 0x2E)); // opaque #2e2e2e == TabViewBackground (dark)

        // Agentmaster: explicit Button STATE brushes for the WHOLE Manager subtree. SAME root cause as the
        // opaque _root fill above — a NULL background brush is NOT hit-test-visible. Under the forced-Dark
        // island theme (RequestedTheme above), the default {ThemeResource ButtonBackground} / *PointerOver /
        // *Pressed brushes do NOT resolve here (they come back null), so a plain Button's BODY isn't
        // hit-testable: hover + clicks only land on its text CONTENT, never the button's padding — the
        // "buttons don't click or hover; it hits the label/text instead" report. The board CARDS dodge this
        // only because each sets an explicit Fill() Background (and the keep-awake/scope buttons because
        // PaintHoldButton seeds these very keys per-button). Seed them ONCE at _root scope so every default
        // Button under the Manager (the toolbar cog / Pause / Sessions / Keep-Awake, the launch + header
        // toggles, the Auto-Testing compose buttons, the settings-overlay buttons, …) is hit-testable across
        // its whole body and shows a real hover/press. A near-invisible rest fill (alpha 0x01 — the
        // "~invisible yet hit-testable" value used elsewhere here) keeps the flat look; hover/press lift.
        // A button with its OWN Background/Resources (cards, PaintHoldButton) overrides these locally. This
        // is the global twin of PaintHoldButton (which proved per-button Resources resolve in this subtree).
        // Inserted BEFORE _BuildLayout so the buttons it creates resolve these on first style-apply.
        {
            auto br = _root.Resources();
            br.Insert(winrt::box_value(L"ButtonBackground"), Fill(0x01, 0xFF, 0xFF, 0xFF)); // flat rest, hit-testable
            br.Insert(winrt::box_value(L"ButtonBackgroundPointerOver"), Fill(0x22, 0xFF, 0xFF, 0xFF)); // subtle hover lift
            br.Insert(winrt::box_value(L"ButtonBackgroundPressed"), Fill(0x33, 0xFF, 0xFF, 0xFF)); // a touch more on press
            br.Insert(winrt::box_value(L"ButtonForeground"), Fill(0xFF, 0xE6, 0xE6, 0xE6)); // light text on the dark UI
            br.Insert(winrt::box_value(L"ButtonForegroundPointerOver"), Fill(0xFF, 0xFF, 0xFF, 0xFF));
            br.Insert(winrt::box_value(L"ButtonForegroundPressed"), Fill(0xFF, 0xFF, 0xFF, 0xFF));
        }

        _BuildLayout();

        // Agentmaster: an INVISIBLE, caret-less keyboard-focus SINK, parked-on by Focus() when this pane
        // is activated. The Manager pane's key handlers (_KeyDownHandler / _ManagerPaneNavPreviewKeyDown —
        // alt+right, ctrl+tab, ctrl+alt+<n>) are routed events on the pane ROOT and only fire when
        // keyboard focus is INSIDE the pane subtree; Focus() used to leave focus untouched (to avoid a
        // blinking caret in the cwd box), which left focus on the tab HEADER after a tab switch, so those
        // chords did nothing until you clicked an element in the pane. A 1x1, opacity-0, no-focus-visual
        // Button gives the pane keyboard focus with NO visible caret and NO path-picker popup (the popup
        // keys off the cwd box's OWN focus, not this). Appended AFTER _BuildLayout so it is not cleared.
        _focusSink = winrt::Windows::UI::Xaml::Controls::Button{};
        _focusSink.Width(1.0);
        _focusSink.Height(1.0);
        _focusSink.MinWidth(0.0);
        _focusSink.MinHeight(0.0);
        _focusSink.Opacity(0.0);
        _focusSink.IsTabStop(true);
        _focusSink.UseSystemFocusVisuals(false);
        _focusSink.HorizontalAlignment(winrt::Windows::UI::Xaml::HorizontalAlignment::Left);
        _focusSink.VerticalAlignment(winrt::Windows::UI::Xaml::VerticalAlignment::Top);
        _root.Children().Append(_focusSink);

        // Agentmaster (Waiting-for-you "unread" model): a low-frequency board refresh so TIME-derived
        // adornments stay current without a hook event — the card's ⚡ "still cached" hint (a few-minute
        // window) and the "created …, active … ago" timing text. _Refresh() recomputes them from the live snapshot; it is
        // idempotent and already runs on every registry event, so this only covers quiet periods. Weak
        // self so a closed window never leaks a ticking timer.
        // Agentmaster (perf): the tick no longer runs a FULL _Refresh (a whole board+tree+plan teardown
        // + recreate — ~1-6s of UI-thread work at fleet scale, every 30s, forever). It rewrites the
        // timing TextBlocks IN PLACE and only falls back to a rebuild when a ⚡ glyph has to appear or
        // vanish (_RefreshTimingTexts). A hidden lens skips it entirely (the show-time rebuild recomputes).
        _cardRefreshTimer = DispatcherTimer{};
        _cardRefreshTimer.Interval(std::chrono::seconds(30));
        _cardRefreshTimer.Tick([weak = get_weak()](const IInspectable& sender, const IInspectable&) {
            if (auto self = weak.get())
            {
                self->_RefreshTimingTexts();
            }
            else if (const auto t = sender.try_as<DispatcherTimer>())
            {
                t.Stop();
            }
        });
        _cardRefreshTimer.Start();
    }

    // Agentmaster (M9): the registry is a process singleton shared by every window. Detach this
    // lens's observer on teardown so the shared registry stops invoking a dead window's refresh
    // (and stops pinning its DispatcherQueue alive). The observer captures get_weak(), so a stray
    // late call is already a no-op; this also keeps the observer list bounded across many window
    // open/close cycles. _registry (held by SharedEngine) outlives us, so the call stays valid.
    // Agentmaster (terminate-net — teardown can run on a BACKGROUND thread): when a window closes
    // mid-tick, a scanner-lane fire_and_forget (e.g. _ObserverProbe) can hold the LAST get_strong()
    // ref to the whole TerminalPage; its coroutine-frame destruction on the thread pool then runs
    // ~TerminalPage -> ~Tab -> ~Pane -> THIS destructor there. DispatcherTimer is UI-thread-affine,
    // so each Stop() below throws RPC_E_WRONG_THREAD on that path — and a throw escaping a destructor
    // => std::terminate (0xC0000409 FAST_FAIL_FATAL_APP_EXIT; hit live in 0.6.7.6: close a
    // seconds-old window and the probe's last-ref release tore the page down on the pool thread, the
    // FIRST unguarded Stop() killed the whole process — ~TerminalPage was already guarded, this
    // destructor in its cascade was not). Guard each Stop individually (the ~TerminalPage idiom);
    // the engine detach stays bare — thread-safe, and it must never be skipped by a guarded throw.
    // Unstopped is harmless: the timer dies with the page and every Tick captures get_weak().
    AgentManagerContent::~AgentManagerContent()
    {
        if (_registry && _observerToken)
        {
            _registry->RemoveObserver(_observerToken);
        }
        if (_cardRefreshTimer)
        {
            try
            {
                _cardRefreshTimer.Stop(); // UI thread; stop the periodic ⚡/timing refresh
            }
            CATCH_LOG();
        }
        if (_progressTimer)
        {
            try
            {
                _progressTimer.Stop(); // UI thread; stop the Waiting-for-you countdown-bar drainer
            }
            CATCH_LOG();
        }
        if (_refreshDelayTimer)
        {
            try
            {
                _refreshDelayTimer.Stop(); // UI thread; stop the trailing-throttle one-shot (perf coalescing)
            }
            CATCH_LOG();
        }
        if (_launch)
        {
            // The launch bar's Shutdown stops its PRESETS hover-intent timer and closes an open hover menu and
            // drop-down — each step guarded inside (noexcept): a teardown off the UI thread throws RPC_E_WRONG_THREAD
            // there, and nothing may escape a destructor. Called here, not left to the bar's own destructor, so it runs
            // at this point of the teardown whatever else still holds the bar.
            _launch->Shutdown();
        }
    }

    std::wstring AgentManagerContent::_WorkDirOf(const ::Agentmaster::SessionInfo& s) const
    {
        // Agentmaster (inferred working dir): the ONE dir this Manager groups/scopes/displays a
        // session by — the effective work dir under the CURRENT tab-color mode (Persistence.h:
        // the inferred dir when the Inferred mode knows one, else the launch cwd). Every tree/
        // board/Auto-Testing dir read routes here so a card can never sit in a different group
        // than its tab color says. Launch/resume/fork keep reading s.workingDir directly.
        return ::Agentmaster::EffectiveWorkingDir(_appSettings.tabColorMode, s);
    }

    void AgentManagerContent::SetRegistry(std::shared_ptr<::Agentmaster::SessionRegistry> registry)
    {
        // Detach any previous observer (defensive — SetRegistry is normally called exactly once).
        if (_registry && _observerToken)
        {
            _registry->RemoveObserver(_observerToken);
            _observerToken = 0;
        }
        _registry = std::move(registry);
        if (_registry)
        {
            auto weak = get_weak();
            auto disp = _dispatcher;
            // Agentmaster (perf — the CPU-hotspot fix): COALESCED. One dispatcher hop in flight at a
            // time — a notify burst (19 active sessions × presence flips / hook events / recon synths,
            // each an observer fan-out) folds into the single queued refresh instead of enqueuing one
            // FULL board+tree+plan rebuild EACH. The flag clears BEFORE the refresh runs, so a notify
            // that lands DURING a rebuild schedules the next one — the trailing state is never lost.
            // The hop lands in _RefreshFromRegistryEvent (trailing-throttled), not _Refresh directly.
            auto queued = _refreshQueued;
            _observerToken = _registry->AddObserver([weak, disp, queued](const SessionInfo&, HookEvent) {
                if (!disp)
                {
                    return;
                }
                if (queued->exchange(true))
                {
                    return; // a refresh hop is already queued — this notify folds into it
                }
                const bool enqueued = disp.TryEnqueue([weak, queued]() {
                    queued->store(false); // clear FIRST: a notify during the rebuild below must re-queue
                    if (auto self = weak.get())
                    {
                        self->_RefreshFromRegistryEvent();
                    }
                });
                if (!enqueued)
                {
                    queued->store(false); // dispatcher shutting down (window closing) — never latch refreshes off
                }
            });
        }
        _Refresh();
    }

    void AgentManagerContent::SetSpawnHandler(std::function<void(winrt::hstring, winrt::hstring, winrt::hstring)> handler)
    {
        _spawnHandler = std::move(handler);
    }
    // Agentmaster (AI_TITLES.md §14): store what a menu's "Open New Session Here…" does (see the header). A menu reads it when the
    // item is CLICKED, so a handler installed after the menu opened still serves it.
    // handler: (sessionId, dir); replaces any previous one. Returns nothing; throws nothing.
    void AgentManagerContent::SetOpenNewSessionHandler(std::function<void(winrt::hstring, winrt::hstring)> handler)
    {
        _openNewSessionHandler = std::move(handler);
    }
    void AgentManagerContent::SetActivateHandler(std::function<void(winrt::hstring)> handler)
    {
        _activateHandler = std::move(handler);
    }
    void AgentManagerContent::SetActivateDormantHandler(std::function<void(winrt::hstring)> handler)
    {
        _activateDormantHandler = std::move(handler);
    }
    void AgentManagerContent::SetActivateAllHandler(std::function<void(bool)> handler)
    {
        _activateAllHandler = std::move(handler);
    }
    void AgentManagerContent::SetHoverSessionHandler(std::function<void(winrt::hstring, bool)> handler)
    {
        _hoverSessionHandler = std::move(handler);
    }
    // Agentmaster (tab-strip reveal): store the page's "scroll this clicked session's tab into view"
    // callback. handler: (sessionId); replaces any previous one (the page wires it once). No return, no throw.
    void AgentManagerContent::SetRevealSessionTabHandler(std::function<void(winrt::hstring)> handler)
    {
        _revealSessionTabHandler = std::move(handler);
    }
    void AgentManagerContent::SetArchiveHandler(std::function<void(winrt::hstring)> handler)
    {
        _archiveHandler = std::move(handler);
    }
    void AgentManagerContent::SetCloseFolderHandler(std::function<void(winrt::hstring, winrt::hstring)> handler)
    {
        _closeFolderHandler = std::move(handler);
    }
    // Agentmaster (session menu "Deactivate ▸" / "Close ▸"): store the page's action for the two submenus' items (see
    // the header). A session menu reads it when an item is CLICKED, so a handler installed after a menu opened still
    // serves that menu. handler: (sessionId, verb, scope); replaces any previous one. Returns nothing; throws nothing.
    void AgentManagerContent::SetSessionMenuScopeHandler(std::function<void(winrt::hstring, SessionMenuVerb, SessionMenuScope)> handler)
    {
        _sessionMenuScopeHandler = std::move(handler);
    }
    // Agentmaster (session menu "Deactivate ▸" / "Close ▸"): store the page's "where is this session's tab in THIS
    // window's strip" answer (see the header). Read only while a session menu OPENS, so installing it repaints nothing.
    // provider: (sessionId) -> the spot, nullopt when another window hosts the tab; replaces any previous one.
    // Returns nothing; throws nothing.
    void AgentManagerContent::SetSessionTabSpotProvider(std::function<std::optional<SessionTabSpot>(const std::wstring&)> provider)
    {
        _sessionTabSpotProvider = std::move(provider);
    }
    // Agentmaster (session menu "Deactivate All Idle Tabs" / "Deactivate All Waiting-for-you"): store the page's "would that
    // item park anything?" answer (see the header). Read only while a session menu builds its Deactivate ▸, so installing it
    // repaints nothing.
    // provider: (scope) -> true when a tab of this window or another one would park for that state item; replaces any
    // previous one. Returns nothing; throws nothing.
    void AgentManagerContent::SetStateTabsProvider(std::function<bool(SessionMenuScope)> provider)
    {
        _stateTabsProvider = std::move(provider);
    }
    void AgentManagerContent::SetRestoreHandler(std::function<void(winrt::hstring)> handler)
    {
        _restoreHandler = std::move(handler);
    }
    void AgentManagerContent::SetResumeSessionHandler(std::function<void(winrt::hstring, winrt::hstring, winrt::hstring)> handler)
    {
        _resumeSessionHandler = std::move(handler);
    }
    void AgentManagerContent::SetForkSessionHandler(std::function<void(winrt::hstring, winrt::hstring, winrt::hstring)> handler)
    {
        _forkSessionHandler = std::move(handler);
    }
    void AgentManagerContent::SetRestartSessionHandler(std::function<void(winrt::hstring)> handler)
    {
        _restartSessionHandler = std::move(handler);
    }
    void AgentManagerContent::SetForkManagedSessionHandler(std::function<void(winrt::hstring)> handler)
    {
        _forkManagedSessionHandler = std::move(handler);
    }
    void AgentManagerContent::SetRenameHandler(std::function<void(winrt::hstring, winrt::hstring)> handler)
    {
        _renameHandler = std::move(handler);
    }
    void AgentManagerContent::SetTagsHandler(std::function<void(winrt::hstring, winrt::Windows::UI::Xaml::FrameworkElement)> handler)
    {
        _tagsHandler = std::move(handler);
    }
    // Agentmaster (AI_TITLES.md §13): the session menu's "Rename Automatically" — see the header.
    void AgentManagerContent::SetAutoRenameHandler(std::function<void(winrt::hstring)> handler)
    {
        _autoRenameHandler = std::move(handler);
    }
    // Agentmaster (SESSION_NOTES.md §3a): the session menu's "Set Note… (F3)" and the tree row's F3 — see the header.
    void AgentManagerContent::SetNoteHandler(std::function<void(winrt::hstring, winrt::Windows::UI::Xaml::FrameworkElement)> handler)
    {
        _noteHandler = std::move(handler);
    }
    // Agentmaster (2026-11-14): the session menu's "Mark Unread" and "Favorite" / "Unfavorite" — see the header.
    void AgentManagerContent::SetMarkUnreadHandler(std::function<void(winrt::hstring)> handler)
    {
        _markUnreadHandler = std::move(handler);
    }
    void AgentManagerContent::SetToggleFavoriteHandler(std::function<void(winrt::hstring)> handler)
    {
        _toggleFavoriteHandler = std::move(handler);
    }
    void AgentManagerContent::SetShowTranscriptHandler(std::function<void(winrt::hstring, bool, winrt::hstring, winrt::hstring)> handler)
    {
        _showTranscriptHandler = std::move(handler);
    }
    void AgentManagerContent::SetTagHoverHandlers(std::function<void(winrt::hstring, winrt::Windows::UI::Xaml::UIElement)> begin, std::function<void()> end)
    {
        _tagHoverBeginHandler = std::move(begin);
        _tagHoverEndHandler = std::move(end);
    }
    void AgentManagerContent::SetAdoptExternalHandler(std::function<void(uint32_t, winrt::hstring, bool)> handler)
    {
        _adoptExternalHandler = std::move(handler);
    }
    void AgentManagerContent::SetCodexLaunchHandler(std::function<void(uint32_t, winrt::hstring, bool, bool)> handler)
    {
        _codexLaunchHandler = std::move(handler);
    }
    // Agentmaster (the launch row's kind chip): the three shell hooks. Stored only — the bar's host reads each one when it
    // runs (AgentManagerContent.Launch.cpp), so wiring them after the bar was built (the page wires after construction) is
    // what they are for.
    void AgentManagerContent::SetShellLaunchHandler(std::function<void(winrt::hstring, winrt::hstring, winrt::hstring)> handler)
    {
        _shellLaunchHandler = std::move(handler);
    }
    void AgentManagerContent::SetShellChoicesProvider(std::function<std::vector<::Agentmaster::LaunchShellChoice>()> provider)
    {
        _shellChoicesProvider = std::move(provider);
    }
    void AgentManagerContent::SetLaunchIconFactory(std::function<winrt::Windows::UI::Xaml::Controls::IconElement(const std::wstring&)> factory)
    {
        _launchIconFactory = std::move(factory);
    }
    void AgentManagerContent::SetLocalScopeProvider(std::function<std::unordered_set<std::wstring>()> provider)
    {
        _localScopeProvider = std::move(provider);
        // Agentmaster: the provider DEFINES the Explorer Tree's LOCAL scope (the set of sessions THIS
        // window hosts) — installing it changes what the tree should show, so re-render now. Wiring
        // installs the provider AFTER SetRegistry's initial _Refresh() (TerminalPage::_WireAgentManagerContent),
        // so without this the first paint — and every paint until the next registry event — runs with
        // haveLocal==false and skips the filter: a freshly opened window lists EVERY window's sessions
        // under the "LOCAL" label until unrelated hook activity happens to trigger a rebuild. Re-render
        // here so the scope takes effect immediately, independent of wiring order. _Refresh() no-ops
        // until the layout exists (it always does — the ctor runs _BuildLayout before any Set*), and is
        // cheap + idempotent.
        _Refresh();
    }
    void AgentManagerContent::SetWindowForegroundProvider(std::function<bool()> provider)
    {
        _windowForegroundProvider = std::move(provider);
    }
    void AgentManagerContent::SetPauseHandler(std::function<void(bool)> handler)
    {
        _pauseHandler = std::move(handler);
    }
    void AgentManagerContent::SetGlobalPauseShown(bool paused)
    {
        // The mirror first, so a click that lands before the button exists still asks for the right state.
        _globalPaused = paused;
        if (_pauseBtn)
        {
            // The label names the ACTION the next click performs, so it is the opposite of the state.
            _pauseBtn.Content(winrt::box_value(paused ? L"Resume Prompt Queue Runner" : L"Pause Prompt Queue Runner"));
        }
    }
    void AgentManagerContent::SetKeepAwakeShown(::Agentmaster::KeepAwakeMode mode, bool held)
    {
        // The mirrors first, so a click that lands before the button exists still steps from the app's mode.
        _keepAwakeMode = mode;
        _keepAwakeHeld = held;
        _UpdateKeepAwakeButton(); // change-gated, and a no-op until the button is built
    }
    void AgentManagerContent::SetReopenWindowsHandler(std::function<void()> handler)
    {
        _reopenWindowsHandler = std::move(handler);
    }

    // ---- THE WINDOW NAME (AGENT_MANAGER.md "The window name"; the contracts are in the header) ----

    void AgentManagerContent::SetWindowName(std::wstring_view name)
    {
        _windowName = std::wstring{ name };
        if (_windowNameEditing)
        {
            return; // the user's typing wins; _EndWindowNameEdit re-shows the name from _windowName when the editor closes
        }
        _ShowWindowName();
    }

    void AgentManagerContent::SetRenameWindowHandler(std::function<void(const std::wstring&)> handler)
    {
        _renameWindowHandler = std::move(handler);
    }

    FrameworkElement AgentManagerContent::_BuildWindowNameControl()
    {
        // One grid cell for both faces, so swapping them never moves the rest of the actions row by more than the width
        // difference — and never re-parents an element (a re-parented focused box loses its focus and its text state).
        _windowNameHost = Grid{};
        _windowNameHost.VerticalAlignment(VerticalAlignment::Center);

        // The name button: [name][rename glyph] in the actions row's slim style (FontSize 11, 8/1 padding, as the cog).
        _windowNameBtn = Button{};
        _windowNameBtn.FontSize(11);
        _windowNameBtn.Padding(Thickness{ 8, 1, 8, 1 });
        {
            StackPanel face;
            face.Orientation(Orientation::Horizontal);
            face.Spacing(6);
            _windowNameText = TextBlock{};
            _windowNameText.FontSize(11);
            _windowNameText.MaxWidth(260); // a long name ends in "…" HERE only; the caption and the record keep it whole
            _windowNameText.TextWrapping(TextWrapping::NoWrap);
            _windowNameText.TextTrimming(TextTrimming::CharacterEllipsis);
            _windowNameText.VerticalAlignment(VerticalAlignment::Center);
            face.Children().Append(_windowNameText);
            FontIcon glyph;
            glyph.FontFamily(FontFamily{ L"Segoe Fluent Icons" });
            glyph.Glyph(L"\xE8AC"); // Rename — the glyph of the WT tab menu's "Rename Tab", so it reads as the same verb
            glyph.FontSize(11);
            glyph.Opacity(0.75);
            glyph.VerticalAlignment(VerticalAlignment::Center);
            face.Children().Append(glyph);
            _windowNameBtn.Content(face);
        }
        AgentSetTitledTip(_windowNameBtn, L"Window name", L"This window's title in its taskbar preview, in Alt+Tab and on its taskbar button \x2014 so you can tell your windows apart there. Click to rename it; empty it to show the focused tab's title again. Saved with the window, so it comes back when the window reopens. Also in the window menu: right-click the title bar or this window's taskbar preview \x2192 Rename window\x2026");
        _windowNameBtn.Click([this](const IInspectable&, const RoutedEventArgs&) { _BeginWindowNameEdit(); });
        _windowNameHost.Children().Append(_windowNameBtn);

        // The inline editor: collapsed until a click swaps it in. Sized to the button's scale (FontSize 11, no TextBox
        // MinHeight) so the row does not jump taller while it is open; capped at the name's maximum so typing stops
        // where the normalization would cut anyway. No spell check or prediction: a name is not prose.
        _windowNameBox = TextBox{};
        _windowNameBox.FontSize(11);
        _windowNameBox.MinHeight(0);
        _windowNameBox.Padding(Thickness{ 6, 1, 6, 1 });
        _windowNameBox.Width(260);
        _windowNameBox.MaxLength(static_cast<int32_t>(::Agentmaster::kMaxWindowNameLength));
        _windowNameBox.AcceptsReturn(false);
        _windowNameBox.IsSpellCheckEnabled(false);
        _windowNameBox.IsTextPredictionEnabled(false);
        _windowNameBox.PlaceholderText(L"Window name (empty = the focused tab's title)");
        _windowNameBox.VerticalAlignment(VerticalAlignment::Center);
        _windowNameBox.Visibility(Visibility::Collapsed);
        // Enter commits and Esc cancels, each on its KEY-UP: the down is only ARMED here (and marked handled, so nothing
        // above the box acts on it), and the release closes the editor — so the key's release never lands on whatever
        // takes the focus next. PreviewKeyDown (tunneling) sees the key before the box's own handling.
        _windowNameBox.PreviewKeyDown([this](const IInspectable&, const KeyRoutedEventArgs& e) {
            const auto key = e.Key();
            if (key == VirtualKey::Enter)
            {
                _windowNameKeyArmed = WindowNameKey::Commit;
                e.Handled(true);
            }
            else if (key == VirtualKey::Escape)
            {
                _windowNameKeyArmed = WindowNameKey::Cancel;
                e.Handled(true);
            }
        });
        _windowNameBox.KeyUp([this](const IInspectable&, const KeyRoutedEventArgs& e) {
            const auto key = e.Key();
            if (key == VirtualKey::Enter && _windowNameKeyArmed == WindowNameKey::Commit)
            {
                e.Handled(true);
                _EndWindowNameEdit(true, true);
            }
            else if (key == VirtualKey::Escape && _windowNameKeyArmed == WindowNameKey::Cancel)
            {
                e.Handled(true);
                _EndWindowNameEdit(false, true);
            }
        });
        // A click anywhere else commits, like the Explorer Tree's in-place rename. After an Enter or an Esc the editor is
        // already closed, and this call is the latch's no-op.
        _windowNameBox.LostFocus([this](const IInspectable&, const RoutedEventArgs&) { _EndWindowNameEdit(true, false); });
        _windowNameHost.Children().Append(_windowNameBox);

        _ShowWindowName();
        return _windowNameHost;
    }

    void AgentManagerContent::_ShowWindowName()
    {
        if (!_windowNameText || !_windowNameBtn)
        {
            return;
        }
        const bool named = !_windowName.empty();
        _windowNameText.Text(named ? winrt::hstring{ _windowName } : winrt::hstring{ L"Name this window" });
        // Unnamed reads as an invitation, not a value: dimmed and italic, never mistaken for a window called that.
        _windowNameText.Opacity(named ? 1.0 : 0.6);
        _windowNameText.FontStyle(named ? winrt::Windows::UI::Text::FontStyle::Normal : winrt::Windows::UI::Text::FontStyle::Italic);
        // The button's content is a panel, so it has no accessible name of its own (AgentAutomation.h): give it one that
        // carries the VALUE, which is what a screen reader must announce.
        AgentSetAccessibleName(_windowNameBtn, named ? L"Window name: " + _windowName : std::wstring{ L"Name this window" });
    }

    void AgentManagerContent::_BeginWindowNameEdit()
    {
        if (!_windowNameBox || !_windowNameBtn || _windowNameEditing)
        {
            return;
        }
        _windowNameEditing = true;
        _windowNameKeyArmed = WindowNameKey::None; // a key armed in an earlier edit whose release never came must not act now
        _windowNameBox.Text(winrt::hstring{ _windowName });
        _windowNameBtn.Visibility(Visibility::Collapsed);
        _windowNameBox.Visibility(Visibility::Visible);
        // Focus + select-all one dispatcher turn later: the box was collapsed a moment ago and takes no focus before its
        // layout pass. A box that still cannot take it stays open; a click into it, then Enter or a click away, closes it.
        if (_dispatcher)
        {
            _dispatcher.TryEnqueue([weak = get_weak()]() {
                const auto self = weak.get();
                if (!self || !self->_windowNameEditing || !self->_windowNameBox)
                {
                    return; // the page is gone, or the editor closed before this turn came
                }
                try
                {
                    self->_windowNameBox.Focus(FocusState::Programmatic);
                    self->_windowNameBox.SelectAll(); // the first keystroke replaces the old name
                }
                catch (...)
                {
                    ::Agentmaster::AgentLogCaughtException(L"window name editor focus");
                }
            });
        }
    }

    void AgentManagerContent::_EndWindowNameEdit(bool commit, bool returnFocus)
    {
        if (!_windowNameEditing)
        {
            return;
        }
        // The latch FIRST: hiding the focused box below raises LostFocus, which calls back in here — and must be a no-op,
        // or an Esc would commit after all.
        _windowNameEditing = false;
        _windowNameKeyArmed = WindowNameKey::None;
        const std::wstring typed = _windowNameBox ? std::wstring{ _windowNameBox.Text() } : std::wstring{};
        if (_windowNameBtn)
        {
            _windowNameBtn.Visibility(Visibility::Visible);
            if (returnFocus)
            {
                // Onto the button BEFORE the box goes away: collapsing a focused box first would let the focus manager drop
                // the keyboard on whatever element it picks next.
                _windowNameBtn.Focus(FocusState::Programmatic);
            }
        }
        if (_windowNameBox)
        {
            _windowNameBox.Visibility(Visibility::Collapsed);
        }
        if (commit)
        {
            if (_renameWindowHandler)
            {
                try
                {
                    // The page normalizes and renames; the new name comes straight back through SetWindowName (the rename is
                    // synchronous), so the header shows what the window really got, not what was typed.
                    _renameWindowHandler(typed);
                }
                catch (...)
                {
                    ::Agentmaster::AgentLogCaughtException(L"window name commit (rename the window)");
                }
            }
            else
            {
                _windowName = typed; // unwired (the standalone harness): show the text; nothing is renamed
            }
        }
        _ShowWindowName();
    }
    void AgentManagerContent::SetOpenSessionsHandler(std::function<void()> handler)
    {
        _openSessionsHandler = std::move(handler);
    }
    void AgentManagerContent::SetResetHiddenSessionsHandler(std::function<void()> handler)
    {
        _resetHiddenSessionsHandler = std::move(handler);
    }
    void AgentManagerContent::SetRefreshHandler(std::function<void()> handler)
    {
        _refreshHandler = std::move(handler);
    }
    void AgentManagerContent::SetLiveDraftProvider(std::function<std::wstring(const std::wstring&)> provider)
    {
        // Read-only + on-demand (only a "Copy Current Prompt" click calls it), so — unlike
        // SetLocalScopeProvider — installing it changes nothing on screen and needs no re-render.
        _liveDraftProvider = std::move(provider);
    }
    // Agentmaster: force a UI redraw from the current data sources (registry snapshot + the last
    // pushed external census). Called by the page after an out-of-band reload (the observer survey
    // lands asynchronously) so the freshly enriched / re-surveyed data shows. Marshal to the UI
    // thread is the caller's responsibility (the page resumes on the dispatcher before calling).
    void AgentManagerContent::RefreshNow()
    {
        _Refresh();
    }

    // Agentmaster (tags perf, 2026-10-10): see the header. A tag edit reaches this lens through here
    // instead of RefreshNow, because a tag changes only what the BOARD shows.
    void AgentManagerContent::NoteTagsChanged()
    {
        if (!_lensVisible)
        {
            // Nothing on screen to repaint: owe the one catch-up rebuild SetLensVisible(true) runs. This is
            // the whole hidden branch on purpose — _Refresh's own also re-evaluates the keep-awake hold
            // (a SnapshotLive deep copy in the While-running mode), and no tag can change that hold. The
            // Tags panel is used mostly from a terminal tab, so this is the path nearly every toggle takes.
            _refreshDirty = true;
            return;
        }
        _Refresh(true /* boardOnly: the tree and the Prompt Queue show no tag */);
    }

    // Agentmaster (perf — the hidden-lens rebuild tax): see the header. The catch-up rebuild runs
    // synchronously here so the page's follow-on steps in the tab-switch funnel (BringSelectedIntoView,
    // the selection highlight) see the rebuilt cards/rows.
    void AgentManagerContent::SetLensVisible(bool visible)
    {
        if (_lensVisible == visible)
        {
            return;
        }
        _lensVisible = visible;
        if (!visible)
        {
            // Leaving the page takes its description panel down with it, and ends any rest wait still
            // running (a keyboard switch away — Ctrl+Tab — leaves the pointer resting on a control and
            // raises no exit): coming back must show the board's corner clear, not the description of
            // whatever was hovered last. A no-op before the layout built the panel (the page host
            // hides the lens right at creation).
            _managerLocalTip.Hide();
        }
        if (visible && _refreshDirty)
        {
            _Refresh();
        }
        // Agentmaster (UI_THREAD.md §20g, item 7): the Waiting-for-you countdown follows the page — stopped while it is
        // hidden, started again (its bars painted for now) when it shows. Contained: this runs inside the tab-switch funnel,
        // and a refused timer must not cut the switch short; the bars then simply hold still until the next rebuild syncs
        // the drainer again (Rule #18).
        try
        {
            _SyncProgressTimer();
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"AgentManagerContent::SetLensVisible: the countdown's drainer");
        }
    }

    // Agentmaster (UI_THREAD.md §18): see the header. Queued, not run inline: WindowActivated runs inside the
    // window's activation, and a catch-up of 1-2 s there would hold the very first paint of the window the
    // user just brought forward. The item re-checks "still owed and still on screen" when it runs, because a
    // click on the page (its own _Refresh) or a switch to a tab (SetLensVisible(false)) can land first.
    void AgentManagerContent::NoteWindowActivated(bool activated)
    {
        if (!activated || !_lensVisible || !_refreshDirty)
        {
            return; // nothing owed, or the page is not on screen (SetLensVisible(true) catches up then)
        }
        const auto queue = winrt::Windows::System::DispatcherQueue::GetForCurrentThread();
        if (!queue)
        {
            return; // not on a UI thread: nothing to catch up from here; the next show or activation does
        }
        const bool queued = queue.TryEnqueue(winrt::Windows::System::DispatcherQueuePriority::Low, [weak = get_weak()]() {
            try
            {
                if (auto self = weak.get(); self && self->_lensVisible && self->_refreshDirty)
                {
                    self->_Refresh();
                    // From the END of the rebuild, like the registry path: the next registry-driven rebuild
                    // keeps its paced gap after this catch-up (_RefreshFromRegistryEvent).
                    self->_lastRegistryRefreshMs = static_cast<int64_t>(::GetTickCount64());
                }
            }
            catch (...)
            {
                // A dispatcher item must not let an exception escape (it would fail the whole process); the
                // lens stays as it was and the next refresh request rebuilds it.
                ::Agentmaster::AgentLogCaughtException(L"AgentManagerContent window catch-up");
            }
        });
        if (!queued)
        {
            // The queue is shutting down (the window is closing): the lens stays dirty, nothing else to do.
            return;
        }
    }

    // Agentmaster (perf — the 30s timing tick): rewrite the "created …, active … ago" timing text of every live card and
    // row IN PLACE from a fresh live snapshot (the observer refreshes convLastActivityUnixMs SILENTLY —
    // no notify — so the tick is what keeps "ago" honest), and detect whether any card's ⚡ "still
    // server-cached" glyph must appear or vanish since it was rendered; only THAT (rare — a few-minute
    // window lapsing) falls back to the full rebuild the tick used to run unconditionally. Hidden ⇒
    // nothing to do: SetLensVisible(true) rebuilds everything from scratch anyway.
    void AgentManagerContent::_RefreshTimingTexts()
    {
        if (!_lensVisible || !_registry)
        {
            return;
        }
        if (_cardTimingBinds.empty() && _rowTimingBinds.empty() && _cardWarmShown.empty())
        {
            return;
        }
        // The card list's lean snapshot (UI_THREAD.md §19): this tick reads the id, the activity and creation stamps
        // and ServerCacheStillWarm's fields (live, kind, state, the turn stamps), never a queue or a transcript text.
        // SnapshotLive copied every live session's whole queue history and texts here — all of this tick's cost on the
        // 2026-11-15 profile (~40–50 ms every 30 s at 969 live sessions, on the UI thread every window shares, in each
        // window whose page is up). Same live set, same order.
        const auto live = _registry->SnapshotLiveForCards();
        std::unordered_map<std::wstring, const SessionInfo*> byId;
        byId.reserve(live.size());
        for (const auto& s : live)
        {
            byId.emplace(s.id, &s);
        }
        bool needFull = false;
        const auto rewrite = [&](std::vector<TimingBind>& binds) {
            for (auto& b : binds)
            {
                const auto it = byId.find(b.id);
                if (it == byId.end())
                {
                    needFull = true; // the session left the live set — its card/row must go
                    continue;
                }
                const auto& s = *it->second;
                const int64_t last = s.convLastActivityUnixMs ? s.convLastActivityUnixMs : s.lastActivityUnixMs;
                const std::wstring txt = FormatSessionTiming(s.convCreatedUnixMs, last);
                if (b.text && !txt.empty())
                {
                    const winrt::hstring h{ txt };
                    if (b.text.Text() != h)
                    {
                        b.text.Text(h);
                    }
                }
            }
        };
        rewrite(_cardTimingBinds);
        rewrite(_rowTimingBinds);
        const uint32_t cacheMin = _appSettings.serverCacheMinutes ? _appSettings.serverCacheMinutes : 5;
        const int64_t now = NowMs();
        for (const auto& [id, shown] : _cardWarmShown)
        {
            const auto it = byId.find(id);
            if (it == byId.end())
            {
                needFull = true;
                break;
            }
            if (::Agentmaster::ServerCacheStillWarm(*it->second, cacheMin, now) != shown)
            {
                needFull = true; // a ⚡ has to appear or vanish — that IS a layout change, rebuild
                break;
            }
        }
        if (needFull)
        {
            _Refresh();
        }
    }

    // Agentmaster (perf): the parsed model-family list for the card's short model name, re-parsed only
    // when the settings string actually changes (it was parsed once per card per rebuild).
    const std::vector<std::wstring>& AgentManagerContent::_ModelFamilies()
    {
        if (_modelFamiliesSrc != _appSettings.modelFamilies)
        {
            _modelFamiliesSrc = _appSettings.modelFamilies;
            _modelFamiliesCache = ::Agentmaster::ParseModelFamilies(_appSettings.modelFamilies);
        }
        return _modelFamiliesCache;
    }
    // Agentmaster (Linked Lenses — per-tab -> Manager sync): drive the lens selection from the page when
    // the user switches to a managed session's terminal tab. Routes through _SelectSession (the same path
    // a board-card single-click takes), so the board card + tree row highlight and the Auto Testing show
    // that session. _SelectSession early-outs when the id is already selected, so a re-select is cheap.
    void AgentManagerContent::SelectSession(winrt::hstring id)
    {
        const std::wstring sid{ id };
        if (sid.empty())
        {
            return; // not a managed session (e.g. a pwsh/cmd/external tab) -> leave the current selection
        }
        _SelectSession(sid);
    }
    // Agentmaster (Linked Lenses — selection VISIBILITY sync): scroll the currently-selected board card
    // (and its Explorer-tree row) into view within their scrolling regions. The page calls this when the
    // Agent Manager page comes on screen: while the page was hidden the selection followed the user's
    // tab switches (SelectSession from _SyncManagerSelectionToTab), or a state change moved the card into
    // a column where it sits below the fold — so on return the HIGHLIGHTED card can be scrolled
    // off-screen. Revealing it ON tab-entry — deliberately NOT on every _Refresh, which would fight the
    // user's own scrolling while they sit on the Manager page and undo _RebuildBoard's offset
    // preservation — synchronizes the selection's visibility with its highlight. A no-op when nothing
    // managed is selected (an external selection has no tracked card) or the selected session has no
    // visible card/row (archived / out of the current scope / its directory group collapsed).
    void AgentManagerContent::BringSelectedIntoView()
    {
        if (_selectedId.empty())
        {
            return;
        }
        auto weak = get_weak();
        auto disp = _dispatcher;
        if (!disp)
        {
            return;
        }
        // Defer to a clean tick: the Manager content was just made the visible tab, so its board may not
        // have completed a layout pass yet (MUX TabView hosts only the selected tab's content). Realize
        // it (UpdateLayout) so each card has a real extent, then StartBringIntoView walks up to the
        // card's column ScrollViewer and scrolls it into view (a no-op if already fully visible) — the
        // same UpdateLayout-then-scroll recipe the Auto-Testing auto-scroll-to-bottom uses. Run at LOW
        // priority so this lands AFTER the framework's own layout work this attach triggers — our reveal
        // must be the last word on the selected card's column. (Until 2026-10-14 each rebuild made fresh
        // column ScrollViewers that re-applied a saved offset on Loaded, which would have re-hidden the
        // card; the columns are kept now and keep their offset — UI_THREAD.md §12 — but the ordering
        // still costs nothing.) _selectedId is re-read inside (it may change before this runs).
        disp.TryEnqueue(winrt::Windows::System::DispatcherQueuePriority::Low, [weak]() {
            auto self = weak.get();
            if (!self || self->_selectedId.empty())
            {
                return;
            }
            // Agentmaster (UI_THREAD.md §20j item 4): a virtualized column has cards only near its viewport, so the
            // selected session's card may not exist: realize its column around its row first (RowsAroundRow), then the
            // layout below gives the card its place and StartBringIntoView scrolls to it. Noexcept.
            for (auto& [key, column] : self->_boardColumns)
            {
                if (!column.virtualized)
                {
                    continue;
                }
                const auto pos = std::find(column.rowIds.begin(), column.rowIds.end(), self->_selectedId);
                if (pos != column.rowIds.end())
                {
                    const auto row = static_cast<size_t>(pos - column.rowIds.begin());
                    if (row < column.realizedFirst || row >= column.realizedLast)
                    {
                        self->_RunBoardColumnRealize(column, L"reveal", row);
                    }
                    break; // a session has one card on the board
                }
            }
            // The tree's twin: its row may not exist either (UI_THREAD.md §20j item 4).
            if (self->_treeVirtualMode)
            {
                const std::wstring rowId = L"t:" + self->_selectedId;
                for (size_t row = 0; row < self->_treeRows.size(); ++row)
                {
                    if (self->_treeRows[row].id == rowId)
                    {
                        if (row < self->_treeRealizedFirst || row >= self->_treeRealizedLast)
                        {
                            self->_RunTreeRealize(L"reveal", row); // noexcept
                        }
                        break;
                    }
                }
            }
            if (self->_boardHost)
            {
                self->_boardHost.UpdateLayout();
            }
            if (const auto it = self->_boardCardsById.find(self->_selectedId); it != self->_boardCardsById.end() && it->second)
            {
                it->second.StartBringIntoView();
            }
            if (const auto it = self->_treeRowsById.find(self->_selectedId); it != self->_treeRowsById.end() && it->second)
            {
                it->second.StartBringIntoView();
            }
        });
    }
    void AgentManagerContent::SetSettings(const ::Agentmaster::AppSettings& settings)
    {
        _appSettings = settings;
        // The bottom-right pane shows the tab that settings.json carries (autoTestingShowsSummary), in
        // EVERY build since 2026-10-09. Until then an ordinary release forced the Summary tab here, in
        // memory, because the Prompt Queue (then "Auto Testing") was a dev-or-debug feature and its
        // [Summary | Auto Testing] toggle was not shown.
        // Seed the Launch cwd box with the configured default (wiring runs after _BuildLayout,
        // which had defaulted the box to %USERPROFILE%). Only override when a default is set.
        if (_cwdBox && !settings.defaultLaunchDir.empty())
        {
            _cwdBox.Text(winrt::hstring{ settings.defaultLaunchDir });
            _ValidateLaunchBox(); // re-validate explicitly: don't lean on TextChanged for this programmatic
                                  // set. The content is usually DETACHED here — the Agent Manager page is built
                                  // and wired off screen, and a cross-window settings push lands while it is
                                  // hidden — where TextChanged can't be relied on to re-validate (see _SelectSession).
        }
        // Reflect the (global, persisted) Explorer Tree + Triage Board sorts on their toggles. Safe
        // before the UI is built (each updater no-ops while its button is null); the views adopt the
        // order on the next data-driven rebuild. Lets a window pick up the loaded/changed sorts, not
        // just the ctor defaults — including a board sort changed in another window (adopted on launch).
        _UpdateTreeSortButton();
        _UpdateBoardSortButton();
        _UpdatePlanPaneTab(); // reflect the (global, persisted) Auto-Testing pane tab; no-op while its controls are null
    }
    void AgentManagerContent::SetSettingsHandler(std::function<void(::Agentmaster::AppSettings)> handler)
    {
        _settingsSink = std::move(handler);
    }

    // Agentmaster (TAB_STRIP.md "Auto-hiding the tab row"): see AgentManagerContent.h.
    //   handler - called with the switch's new value on every USER flip (never for a seed or a sync).
    void AgentManagerContent::SetTabRowAutoHideHandler(std::function<void(bool)> handler)
    {
        _tabRowAutoHideHandler = std::move(handler);
    }

    // Agentmaster (TAB_STRIP.md "Auto-hiding the tab row"): see AgentManagerContent.h. The latch keeps the programmatic IsOn
    // from re-firing the instant-apply handler, and it is cleared on EVERY path: a latch stuck true would silently ignore
    // every later flip (the switch would look alive and change nothing — the allowUpdatePrerelease switch's lesson).
    //   on - the value to show.
    void AgentManagerContent::SyncTabRowAutoHideSwitch(const bool on) noexcept
    {
        _appSettings.autoHideTabRow = on;
        if (!_setAutoHideTabRow)
        {
            return; // the cog was never built: its first open seeds from disk
        }
        try
        {
            if (_setAutoHideTabRow.IsOn() != on)
            {
                _seedingAutoHideTabRow = true;
                _setAutoHideTabRow.IsOn(on);
            }
        }
        catch (...)
        {
            // The switch shows a stale state until the cog's next open re-seeds it from disk (Rule #18: logged).
            ::Agentmaster::AgentLogCaughtException(L"SyncTabRowAutoHideSwitch");
        }
        _seedingAutoHideTabRow = false;
    }

    // Agentmaster (TAB_TRAIL.md "What a click on ‹ › does"): see AgentManagerContent.h.
    //   handler - called with every USER pick of the cog's box (never for a seed or a sync): true = the tab on the left / right.
    void AgentManagerContent::SetTabArrowsHandler(std::function<void(bool)> handler)
    {
        _tabArrowsHandler = std::move(handler);
    }

    // Agentmaster (TAB_TRAIL.md "What a click on ‹ › does"): see AgentManagerContent.h. The copy in _appSettings is written
    // FIRST: the box's SelectionChanged acts only on a pick that differs from it, so the write below — whenever its event
    // arrives — reads as what it is, a sync. (With two choices a user's pick always differs from the one shown.)
    //   neighbor - the choice to show.
    void AgentManagerContent::SyncTabArrowsChoice(const bool neighbor) noexcept
    {
        _appSettings.tabArrowsNeighbor = neighbor;
        if (!_setTabArrows)
        {
            return; // the cog was never built: its first open seeds from disk
        }
        try
        {
            const int32_t index = neighbor ? 1 : 0;
            if (_setTabArrows.SelectedIndex() != index)
            {
                _setTabArrows.SelectedIndex(index);
            }
        }
        catch (...)
        {
            // The box shows a stale choice until the cog's next open re-seeds it from disk (Rule #18: logged).
            ::Agentmaster::AgentLogCaughtException(L"SyncTabArrowsChoice");
        }
    }

    // Agentmaster (cross-window settings broadcast): a GLOBAL setting changed in ANOTHER window — adopt
    // the merged settings and re-apply what this window renders live. Runs on THIS window's UI thread
    // (the engine sink marshals here). We do NOT push these back through _settingsSink (that would loop
    // / re-persist what the source already saved) and we deliberately skip SetSettings's cwd-box reseed
    // (it would stomp in-progress typing). Adopt _appSettings wholesale (the broadcast value is the
    // freshest-disk-merged truth, so future spawns + the cog's next open use it), repaint both sort
    // toggles, then _Refresh so the board + tree re-sort with the new (global) order immediately.
    void AgentManagerContent::ApplyExternalSettings(const ::Agentmaster::AppSettings& settings)
    {
        _appSettings = settings; // incl. autoTestingShowsSummary as stored: no build forces the Summary tab any more (2026-10-09)
        _UpdateTreeSortButton();
        _UpdateBoardSortButton();
        _UpdatePlanPaneTab(); // adopt another window's Prompt Queue pane tab choice (GLOBAL setting)
        // The auto-hiding tab row (TAB_STRIP.md "Auto-hiding the tab row") flipped in another window: an open cog here shows it
        // at once (its switch is instant-apply, so a stale switch would read as the setting's state).
        SyncTabRowAutoHideSwitch(settings.autoHideTabRow);
        // ...and so does the choice of where a click on ‹ › goes (TAB_TRAIL.md "What a click on ‹ › does"), for the same reason.
        SyncTabArrowsChoice(settings.tabArrowsNeighbor);
        _Refresh();
    }

    // ---- Per-window Manager lens (M10; PERSISTENCE.md §13) ------------------

    ::Agentmaster::ManagerState AgentManagerContent::GetManagerState() const
    {
        ::Agentmaster::ManagerState st;
        st.selectedId = _selectedId;
        st.scopeDir = _scopeDir;
        st.selectedPromptId = _selectedPromptId;
        st.collapsedDirs.assign(_collapsedDirs.begin(), _collapsedDirs.end());
        st.layout = _layout;
        st.treeScope = static_cast<int>(_treeScope); // the shared tree/board scope (persisted)
        st.boardTagFilter = _boardTagFilter; // the board's picked bookmark-tag chips (OR filter)
        st.boardShowUntagged = _boardShowUntagged; // ...and its leading "Untagged" chip
        return st;
    }

    void AgentManagerContent::SetManagerState(const ::Agentmaster::ManagerState& state)
    {
        _ResetPromptHistory(); // a lens (re)seed changes the selected session — start history fresh
        _selectedId = state.selectedId;
        _scopeDir = state.scopeDir;
        _selectedPromptId = state.selectedPromptId;
        _collapsedDirs.clear();
        _collapsedDirs.insert(state.collapsedDirs.begin(), state.collapsedDirs.end());
        // The shared tree/board scope. Direct assignment, NOT _SetTreeScope: this is a seed, not a
        // user transition — no enter/leave-External selection cleanup (the persisted lens is already
        // self-consistent: entering External cleared the managed selection before it was saved), and
        // no lens push (we are APPLYING the lens). EXTERNAL (2) is a transient observe-only view, never
        // a window's OPENING scope: a window left in EXTERNAL at close reopens in LOCAL (the default
        // working lens) rather than staring at other hosts' claudes. So only LOCAL (0) / GLOBAL (1)
        // restore as saved; EXTERNAL — and any out-of-range value — fall back to LOCAL.
        _treeScope = (state.treeScope == 1) ? TreeScope::Global : TreeScope::Local;
        _UpdateTreeScopeButton();
        _UpdateBoardScopeButton();
        // The board's bookmark-tag filter (OR). Restored verbatim — deliberately WITHOUT validating it
        // against the tags any session currently carries: at this point the fleet may not be loaded yet
        // (a reopened window seeds its lens at engine init, before _RestoreClaudeSessions lands), so a
        // "prune what nothing carries" pass here would quietly erase the very filter we are restoring.
        // _RebuildBoardTagChips always renders a picked tag's chip, carrier or not, so it stays clickable.
        _boardTagFilter = state.boardTagFilter;
        _boardShowUntagged = state.boardShowUntagged; // absent in an older record => true (untagged cards shown)
        // A restored per-window layout overrides the global default loaded in the ctor; push the
        // fractions into the live tracks so the splitters land where the window left them.
        _layout = state.layout;
        _ApplyLayoutToTracks();
        _Refresh();
    }

    void AgentManagerContent::SetLensChangedHandler(std::function<void(::Agentmaster::ManagerState)> handler)
    {
        _lensChangedHandler = std::move(handler);
    }

    void AgentManagerContent::_NotifyLensChanged()
    {
        if (_lensChangedHandler)
        {
            _lensChangedHandler(GetManagerState());
        }
    }

    void AgentManagerContent::_ApplyLayoutToTracks()
    {
        if (_boardRow)
        {
            _boardRow.Height(GridLengthHelper::FromValueAndType(_layout.boardFraction, GridUnitType::Star));
        }
        if (_bottomRow)
        {
            _bottomRow.Height(GridLengthHelper::FromValueAndType(1.0 - _layout.boardFraction, GridUnitType::Star));
        }
        if (_treeCol)
        {
            _treeCol.Width(GridLengthHelper::FromValueAndType(_layout.treeFraction, GridUnitType::Star));
        }
        if (_planCol)
        {
            _planCol.Width(GridLengthHelper::FromValueAndType(1.0 - _layout.treeFraction, GridUnitType::Star));
        }
    }

    // ---- IPaneContent -------------------------------------------------------

    FrameworkElement AgentManagerContent::GetRoot()
    {
        return _root;
    }
    void AgentManagerContent::UpdateSettings(const CascadiaSettings& /*settings*/)
    {
    }
    Size AgentManagerContent::MinimumSize()
    {
        return { 1, 1 };
    }
    void AgentManagerContent::Focus(FocusState /*reason*/)
    {
        // Agentmaster: park keyboard focus on the INVISIBLE, caret-less sink (built in the ctor) — NOT the
        // cwd box. The host calls IPaneContent::Focus whenever the Manager is shown (the Agent Manager page
        // coming on screen via Home, a dismissed palette/flyout handing focus back). We must put focus
        // SOMEWHERE inside the page subtree, or the page-root routed key handlers (_KeyDownHandler /
        // _ManagerPaneNavPreviewKeyDown — ctrl+tab, ctrl+alt+<n>) never fire (focus stays on the Home
        // button or a tab header), the bug where those chords did nothing
        // until you clicked an element. Focusing the cwd box was the ORIGINAL behavior but it put a blinking
        // caret in it on every open (and popped the path-picker) — which the user disliked — so we focus a
        // 1x1, opacity-0, no-focus-visual Button instead: keyboard works immediately, NOTHING looks focused,
        // and the path-picker (which keys off the cwd box's own focus) stays shut. Programmatic focus shows
        // no focus visual; if the sink isn't focusable yet (pre-layout on first realize) retry once next tick.
        if (!_focusSink)
        {
            return;
        }
        if (!_focusSink.Focus(winrt::Windows::UI::Xaml::FocusState::Programmatic) && _dispatcher)
        {
            auto sink = _focusSink;
            _dispatcher.TryEnqueue([sink]() {
                if (sink)
                {
                    sink.Focus(winrt::Windows::UI::Xaml::FocusState::Programmatic);
                }
            });
        }
    }
    void AgentManagerContent::Close()
    {
    }
    INewContentArgs AgentManagerContent::GetNewTerminalArgs(const BuildStartupKind /*kind*/) const
    {
        return BaseContentArgs(L"agentManager");
    }
    winrt::hstring AgentManagerContent::Title()
    {
        // The Agent Manager page's title (the window title while the page is on screen — the Manager
        // is no longer a tab) doubles as the at-a-glance which-install-am-I marker: the
        // DEV package (AgentmasterDev — the loose-layout deploy) reads "Agent Manager Dev",
        // the release install plain "Agent Manager". Runtime identity, not a build flag, so
        // one binary serves both installs; cached — the package family never changes mid-run.
        static const winrt::hstring title = ::Agentmaster::Profiles::IsDevPackage() ?
                                                winrt::hstring{ L"Agent Manager Dev" } :
                                                winrt::hstring{ L"Agent Manager" };
        return title;
    }
    winrt::hstring AgentManagerContent::Icon() const
    {
        static constexpr std::wstring_view glyph{ L"\xE71D" }; // AllApps
        return winrt::hstring{ glyph };
    }
    Brush AgentManagerContent::BackgroundBrush()
    {
        return _root.Background();
    }

    // ---- Layout (built once) ------------------------------------------------

    void AgentManagerContent::_BuildLayout()
    {
        auto starRow = [](double v) {
            RowDefinition rd;
            rd.Height(GridLengthHelper::FromValueAndType(v, GridUnitType::Star));
            return rd;
        };
        auto autoRow = []() {
            RowDefinition rd;
            rd.Height(GridLengthHelper::FromValueAndType(0, GridUnitType::Auto));
            return rd;
        };
        auto starCol = [](double v) {
            ColumnDefinition cd;
            cd.Width(GridLengthHelper::FromValueAndType(v, GridUnitType::Star));
            return cd;
        };
        auto autoCol = []() {
            ColumnDefinition cd;
            cd.Width(GridLengthHelper::FromValueAndType(0, GridUnitType::Auto));
            return cd;
        };

        const auto panelBorder = Fill(0x40, 0x80, 0x80, 0x80);

        auto section = [&](const FrameworkElement& child) {
            Border b;
            b.BorderBrush(SolidColorBrush{ panelBorder });
            b.BorderThickness(Thickness{ 1, 1, 1, 1 });
            b.CornerRadius(CornerRadius{ 6, 6, 6, 6 });
            b.Margin(Thickness{ 6, 6, 6, 6 });
            b.Padding(Thickness{ 8, 6, 8, 8 });
            b.Child(child);
            return b;
        };

        // Rows: toolbar (auto) · board (★) · splitter (auto) · bottom (★). The two ★ rows are
        // seeded from the persisted fraction and are what the horizontal splitter resizes.
        _boardRow = starRow(_layout.boardFraction);
        _bottomRow = starRow(1.0 - _layout.boardFraction);
        _root.RowDefinitions().Append(autoRow()); // 0: toolbar
        _root.RowDefinitions().Append(_boardRow); // 1: board
        _root.RowDefinitions().Append(autoRow()); // 2: splitter
        _root.RowDefinitions().Append(_bottomRow); // 3: bottom

        // ---- Toolbar ----
        {
            // Agentmaster: the toolbar is a VERTICAL stack — a TOP row (the "Agentmaster" title +
            // the launch controls) over a compact ACTIONS row (Settings, Pause Autorunner, Sessions,
            // Keep Awake) tucked just below the title in the top-left. The actions buttons are
            // deliberately thinner (smaller font + slim padding), matching the header-toggle idiom.
            _toolbarCol = StackPanel{};
            _toolbarCol.Orientation(Orientation::Vertical);
            _toolbarCol.Spacing(6);
            _toolbarCol.Margin(Thickness{ 12, 8, 12, 0 });
            auto& toolbarCol = _toolbarCol;

            _launchBar = StackPanel{}; // top row: the title + launch controls
            _launchBar.Orientation(Orientation::Horizontal);
            _launchBar.Spacing(8);
            _launchBar.VerticalAlignment(VerticalAlignment::Center);
            auto& bar = _launchBar;

            // The compact actions row, left-aligned directly under the title. Its buttons are
            // appended below as each is built; the row itself is added to toolbarCol at the end.
            auto actionsRow = StackPanel{};
            actionsRow.Orientation(Orientation::Horizontal);
            actionsRow.Spacing(6);
            actionsRow.HorizontalAlignment(HorizontalAlignment::Left);
            actionsRow.VerticalAlignment(VerticalAlignment::Center);

            // Agentmaster (responsive launch bar): the brand + "\x2014" stay; "launch a" / "session in"
            // (below) collapse first when the pane narrows (_ReflowLaunchBar), leaving "<brand> \x2014
            // [\x25CF Claude] [box]". Built as members so reflow can toggle their Visibility.
            // The brand doubles as the at-a-glance which-install-am-I marker (like Title()): the DEV
            // package (AgentmasterDev — the loose-layout deploy) reads "Agentmaster Dev", the release
            // install plain "Agentmaster". Runtime identity, not a build flag, so one binary serves both;
            // cached — the package family never changes mid-run.
            static const winrt::hstring brandName = ::Agentmaster::Profiles::IsDevPackage() ?
                                                        winrt::hstring{ L"Agentmaster Dev" } :
                                                        winrt::hstring{ L"Agentmaster" };
            _agentmasterText = Text(brandName, 18, true, 1.0);
            bar.Children().Append(_agentmasterText);
            _dashText = Text(L"\x2014", 13, false, 0.6); // em-dash, always shown
            bar.Children().Append(_dashText);
            _launchAText = Text(L"launch a", 13, false, 0.6); // collapsible
            bar.Children().Append(_launchAText);

            // Agentmaster (the shared LAUNCH BAR — AgentLaunchBar.h): the Claude <-> Codex agent toggle, the cwd box
            // with its validation underline and its path-picker drop-down, Launch (with its PRESETS hover menu) and Fork
            // are ONE AgentLaunchBar — the same code the side panel's "+" launcher card runs (SIDE_PANEL.md §2e). Their
            // build and every handler moved there verbatim; this block keeps only the toolbar layout around the bar's
            // parts (the brand, "launch a" / "session in", the wrappable _launchBtns group) and the host callbacks
            // (_MakeLaunchBarHost). The bar appends its drop-down Popup to _root itself (top-left aligned in row 0, as
            // the drop-down block further down used to): a Popup renders in the popup layer whatever its place among
            // _root's children, and its offsets are measured from _root's top-left either way.
            // Built here, between "launch a" and "session in", so the toggle lands where it always stood. While the
            // bar builds, its layout callback reaches _ReflowLaunchBar with _cwdBox / _launchBtns still null — the
            // reflow's early-out, exactly the old build order's (the toggle used to be built before the box).
            _launch = AgentLaunchBar::Create(_MakeLaunchBarHost());
            _launchAgentBtn = _launch->AgentToggleButton(); // kept: _ReflowLaunchBar measures the toggle as part of the row
            bar.Children().Append(_launch->AgentElement());

            _sessionInText = Text(L"session in", 13, false, 0.6); // collapsible (with "launch a")
            bar.Children().Append(_sessionInText);

            // The bar's working-dir box, under its historical member name (_ReflowLaunchBar sizes it, the selection
            // pre-aims it, SetSettings seeds it, SetActivateAllBusy greys it out), placed with its underline column
            // (the [box / 2-px underline] stack the drop-down anchors under).
            _cwdBox = _launch->CwdBox();
            bar.Children().Append(_launch->CwdColumn());

            // Agentmaster (responsive launch bar): the cwd box's width + the whole top row reflow as the
            // pane narrows — _ReflowLaunchBar stages it (full label -> collapse "launch a"/"session in" ->
            // shrink the box to its floor -> wrap the launch buttons to their own line). Driven off _root's
            // SizeChanged; the box grows with its content between the live Min/Max the reflow sets. Setting
            // a child's width / visibility / parent never resizes _root (the pane owns _root's size), so
            // there's no layout loop.
            if (_root)
            {
                _root.SizeChanged([this](const IInspectable&, const SizeChangedEventArgs& e) {
                    _lastRootWidth = e.NewSize().Width;
                    _ReflowLaunchBar();
                    // An OPEN path-picker re-fits to the new window size (its width rule + the 90%-of-height
                    // cap) — queued to the next tick, never done synchronously here: this is a layout pass
                    // (see AgentLaunchBar::_LayoutPathPicker's ⚠). A closed picker costs nothing (every open re-fits anyway).
                    _QueuePathPickerRelayout();
                });
            }

            // Agentmaster (responsive launch bar): the launch buttons (Launch / Fork / Reopen / Activate)
            // live in their OWN panel so _ReflowLaunchBar can move the whole group to a 2nd line (below the
            // title row) when the bar can no longer fit them inline beside a floored cwd box.
            _launchBtns = StackPanel{};
            _launchBtns.Orientation(Orientation::Horizontal);
            _launchBtns.Spacing(8);
            _launchBtns.VerticalAlignment(VerticalAlignment::Center);

            // The bar's Launch button (its PRESETS hover menu rides it: a hover opens the launch-model picker
            // at once, a touch after a 450 ms hold) and its Fork twin (shown only while the box holds a FOUND session id),
            // first in the wrappable group, as before.
            _launchBtns.Children().Append(_launch->LaunchButton());
            _launchBtns.Children().Append(_launch->ForkButton());

            _ValidateLaunchBox(); // initial state for the seeded cwd (USERPROFILE -> neutral, enabled); now with _launchBtns + _cwdBox set, so the reflow runs too

            // Agentmaster (M10 Increment 3; PERSISTENCE.md §13.5): the "Reopen Windows (N)" recover
            // button — the "if I answered No" path. It reopens saved windows that are NOT currently
            // open (the runtime analog of the WindowEmperor's startup reopen loop). Hidden when there
            // is nothing to recover (N==0); _UpdateReopenButton (driven from _Refresh) maintains both.
            _reopenBtn = Button{};
            _reopenBtn.Content(winrt::box_value(L"Reopen Windows"));
            _reopenBtn.Visibility(Visibility::Collapsed);
            AgentSetTip(_reopenBtn, L"Reopen saved windows that aren't currently open \x2014 restores each window's tabs, layout, and sessions.");
            _reopenBtn.Click([this](const IInspectable&, const RoutedEventArgs&) { _OnReopenWindows(); });
            _launchBtns.Children().Append(_reopenBtn);

            // Agentmaster (eager-init): "Activate All Tabs (N)" — wake every DORMANT managed tab in this
            // window (a window-restored / re-homed tab spawns its claude lazily, only when first shown; this
            // starts them all IN PLACE without switching tabs). Hidden when N==0 (the hide-when-idle idiom,
            // like Reopen Windows); _UpdateActivateAllButton (driven from _Refresh) maintains label + show.
            // If OTHER windows also have dormant tabs, the click prompts to choose the scope (_OnActivateAllTabs).
            _activateAllBtn = Button{};
            _activateAllBtn.Content(winrt::box_value(L"Activate All Tabs"));
            _activateAllBtn.Visibility(Visibility::Collapsed);
            AgentSetTip(_activateAllBtn, L"Start every Claude session in this window that hasn't initialized yet (restored tabs you haven't opened) \x2014 in place, without switching tabs. Their half-hollow dots fill as they start.");
            _activateAllBtn.Click([this](const IInspectable&, const RoutedEventArgs&) { _OnActivateAllTabs(); });
            _launchBtns.Children().Append(_activateAllBtn);

            // The launch-buttons group sits inline at the end of the title row by default; _ReflowLaunchBar
            // moves it to its own line (between the title row and the actions row) when the bar is too narrow.
            bar.Children().Append(_launchBtns);

            // Agentmaster (THE WINDOW NAME; AGENT_MANAGER.md "The window name"): the window's name, FIRST in the actions row —
            // directly under the brand, where a page's title belongs — with its rename glyph and inline editor. Here and
            // not in the title row above: that row is measured and stage-collapsed by _ReflowLaunchBar, this one is a
            // plain left-aligned stack, so the name can grow and shrink without changing the launch bar's reflow math.
            actionsRow.Children().Append(_BuildWindowNameControl());

            // Settings cog (opens the in-content settings overlay; built at the end of layout).
            // Lives in the compact actions row below the title — thinner, smaller font.
            _settingsBtn = Button{};
            _settingsBtn.FontSize(11);
            _settingsBtn.Padding(Thickness{ 8, 1, 8, 1 });
            {
                FontIcon cog;
                cog.FontFamily(FontFamily{ L"Segoe Fluent Icons" });
                cog.Glyph(L"\xE713"); // Settings (cog)
                cog.FontSize(13);
                _settingsBtn.Content(cog);
            }
            AgentSetTitledTip(_settingsBtn, L"Settings", L"Model and launch options, tab titles and colors, notifications, Prompt Queue Runner defaults, the Claude binary, the active profile, and app behavior.");
            _settingsBtn.Click([this](const IInspectable&, const RoutedEventArgs&) { _ShowSettings(); });
            actionsRow.Children().Append(_settingsBtn);

            // Global Autorunner backstop: Pause-all / Resume-all. Built here but appended LAST, so it
            // sits at the RIGHT end of the actions row (after cog, Sessions, Keep Awake).
            _pauseBtn = Button{};
            _pauseBtn.FontSize(11);
            _pauseBtn.Padding(Thickness{ 8, 1, 8, 1 });
            _pauseBtn.Content(winrt::box_value(L"Pause Prompt Queue Runner")); // SetGlobalPauseShown owns this label from then on (the same two texts)
            // (Content is the label, so the tip panel derives its heading from the button itself —
            // which is what you want here: it tracks the Pause/Resume state.)
            AgentSetTip(_pauseBtn, L"The global backstop: stop auto-sending across ALL sessions at once, whatever each one's Prompt Queue Runner is set to. It is one switch for the whole app, so every window shows the same state. Click again to resume \x2014 sessions that were held with queued prompts then continue on their own; per-session modes are untouched either way.");
            _pauseBtn.Click([this](const IInspectable&, const RoutedEventArgs&) {
                // DELIVERY.md §17: the pause is ONE process-wide fact owned by the scheduler. This window
                // only ASKS for the opposite of the state it last heard (_globalPaused); the page sets it
                // on the scheduler, which tells every window — this one included — through
                // SetGlobalPauseShown. Flipping a per-window bool here (the old code) let a second window
                // show "Pause" while the scheduler WAS paused, and its first click then did nothing.
                const bool target = !_globalPaused;
                ::Agentmaster::LogNav(target ? L"pause-all on (global Autorunner backstop)" : L"pause-all off (global Autorunner resumed)");
                if (_pauseHandler)
                {
                    _pauseHandler(target);
                }
            });
            // (appended LAST — see below, after Keep Awake)

            // Agentmaster (Sessions page; SESSIONS.md / FAVORITES.md): the global on-disk Claude-sessions
            // browser — EVERY session on the machine in a selectable window, searchable, with the ★
            // Favorite column + filter. This is the SOLE history view (the separate "Archived" button +
            // page were removed: closing a session keeps it here, resumable, marked by Favorite).
            _sessionsBtn = Button{};
            _sessionsBtn.FontSize(11);
            _sessionsBtn.Padding(Thickness{ 8, 1, 8, 1 });
            _sessionsBtn.Content(winrt::box_value(L"Sessions"));
            AgentSetTip(_sessionsBtn, L"Browse and search every Claude Code session on this machine \x2014 not just managed ones (last month by default). Star the ones you want to keep.");
            _sessionsBtn.Click([this](const IInspectable&, const RoutedEventArgs&) { if (_openSessionsHandler) { _openSessionsHandler(); } });
            actionsRow.Children().Append(_sessionsBtn);

            // Agentmaster (AGENT_MANAGER.md "Keep Awake"): the tri-mode "Keep Awake" button — keeps the PC (and its
            // display) from sleeping through a long unattended run, mirroring the user's stay-awake.ps1. A VIEW of the
            // app-wide hub (::Agentmaster::SharedKeepAwake), which alone holds the PC awake (a Windows power request) and
            // judges While running from the fleet: a click steps Off -> Always -> While running -> Off and asks the hub,
            // and every window's button and its ⋯ and ▾ menu rows follow (SetKeepAwakeShown).
            _keepAwakeBtn = Button{};
            _keepAwakeBtn.FontSize(11);
            _keepAwakeBtn.Padding(Thickness{ 8, 1, 8, 1 });
            AgentSetTitledTip(_keepAwakeBtn, L"Keep awake", L"Stop this PC (and its display) from sleeping through a long unattended run. Click to cycle: Off \x2192 Always \x2192 While Running \x2014 While Running holds only while a session is actively working, so the machine can still sleep once every agent goes idle.\nGreen: holding the PC awake now. Amber: While Running, waiting for a session to run.\nOne switch for the whole app: every window's button, and the Keep awake row of its side panel's \x22EF menu and its tab row's \x25BE menu, show and change the same mode. Agentmaster starts with it Off.");
            _keepAwakeBtn.Click([this](const IInspectable&, const RoutedEventArgs&) { _CycleKeepAwake(); });
            actionsRow.Children().Append(_keepAwakeBtn);
            _UpdateKeepAwakeButton();

            // Pause / Resume Prompt Queue Runner — the rightmost button in the actions row (built far
            // above). Attached in EVERY build since 2026-10-09: the runner now runs everywhere
            // (Engine.cpp), so its global pause/resume backstop must be reachable everywhere too. (It
            // was attached only under the AgentmasterDev package or Debug Mode while the runner was a
            // dev-or-debug feature — an ordinary release's row would have carried a no-op control.)
            actionsRow.Children().Append(_pauseBtn);

            // Stack the compact actions row directly below the top (title + launch) row.
            toolbarCol.Children().Append(bar);
            toolbarCol.Children().Append(actionsRow);
            Grid::SetRow(toolbarCol, 0);
            _root.Children().Append(toolbarCol);
            _ReflowLaunchBar(); // initial pass (no-op until laid out — SizeChanged drives the first real reflow)
        }

        // Agentmaster (LocalTooltip): the board + bottom section handles, hoisted out of their
        // build blocks — the LocalTooltip wiring at the end of this method scopes + anchors on them.
        Border boardSection{ nullptr };
        Grid bottomGrid{ nullptr };

        // ---- Triage Board (row 1) ----
        {
            auto outer = Grid{};
            outer.RowDefinitions().Append(autoRow());
            outer.RowDefinitions().Append(starRow(1));

            auto header = StackPanel{};
            header.Orientation(Orientation::Horizontal);
            header.Spacing(8);
            // Center, not the default stretch: this group now shares a Grid row with the tag-filter
            // chips (below), which are a few px taller — stretched, the buttons would grow to match
            // and the header would visibly change height the moment a session gets tagged.
            header.VerticalAlignment(VerticalAlignment::Center);
            header.Children().Append(Text(L"TRIAGE BOARD", 12, true, 0.8));
            // Agentmaster: the board's LOCAL/GLOBAL scope toggle — ONE state with the Explorer
            // Tree's 3-way toggle (same style, same per-window lens persistence): LOCAL shows only
            // this window's sessions, GLOBAL every window's. While the tree sits in EXTERNAL the
            // board reads GLOBAL (it has no External mode); a click then flips the shared scope to
            // LOCAL. _SetTreeScope is the one mutator behind both buttons.
            _boardScopeBtn = Button{};
            _boardScopeBtn.FontSize(11);
            _boardScopeBtn.Padding(Thickness{ 8, 1, 8, 1 });
            EmphasizeScopeButton(_boardScopeBtn); // Agentmaster: the primary header toggle — louder than sort/refresh/Clear
            AgentSetTitledTip(_boardScopeBtn, L"Board scope", L"Which sessions the board shows: LOCAL (this window's) or GLOBAL (every window's). One setting shared with the Explorer Tree's scope, remembered per window. The External column ignores it \x2014 an external session belongs to no window.");
            _boardScopeBtn.Click([this](const IInspectable&, const RoutedEventArgs&) {
                _SetTreeScope(_treeScope == TreeScope::Local ? TreeScope::Global : TreeScope::Local);
            });
            header.Children().Append(_boardScopeBtn);
            _UpdateBoardScopeButton();
            // Agentmaster: the board's SORT toggle, right after the scope toggle (mirroring the Explorer
            // Tree's scope-then-sort layout). Cycles MOST ACTIVE -> MOST RECENT -> NEWEST -> OLDEST -> A-Z
            // (the tree's set minus BY PID — host/shell grouping is meaningless once cards split across
            // state columns; MOST RECENT = the newest turn boundary or needs-approval edge only, see ExplorerSort::MostRecent).
            // Default MOST RECENT (a saved profile keeps the order it stored). A SEPARATE global setting from the tree's sort (AppSettings::boardSort),
            // so each remembers its own; persisted + shared by every window (the changing window re-sorts
            // live; others adopt on next launch — the treeSort idiom). _CycleBoardSort advances + persists
            // through the settings sink; _UpdateBoardSortButton paints the label.
            _boardSortBtn = Button{};
            _boardSortBtn.FontSize(11);
            _boardSortBtn.Padding(Thickness{ 8, 1, 8, 1 });
            AgentSetTitledTip(_boardSortBtn, L"Card sort", L"Order the cards within each column. Click to cycle: MOST ACTIVE (most recent activity first, running sessions on top) \xB7 MOST RECENT (by the last turn boundary or approval only: when you last sent a turn, the assistant last finished one, or the session last asked for a permission or an answer or got yours \x2014 tool calls and subagent work never move it; the default) \xB7 NEWEST \xB7 OLDEST \xB7 A\x2013Z. Saved, and shared by every window and the side panel; separate from the Explorer Tree's own sort.");
            _boardSortBtn.Click([this](const IInspectable&, const RoutedEventArgs&) { _CycleBoardSort(); });
            header.Children().Append(_boardSortBtn);
            _UpdateBoardSortButton();
            // Agentmaster: a refresh button AFTER the sort toggle — the twin of the Explorer Tree's
            // _treeRefreshBtn. Re-scans + redraws the ENTIRE tab: _Refresh() rebuilds the board, tree
            // AND auto testing (recomputing the live "ago" timing), and _refreshHandler forces the
            // Fleet Observer to re-survey NOW (re-enrich the registry + recompute the external census)
            // instead of waiting for the next tick. Same handler as the tree button by design.
            _boardRefreshBtn = Button{};
            _boardRefreshBtn.FontSize(11);
            _boardRefreshBtn.Padding(Thickness{ 8, 1, 8, 1 });
            _boardRefreshBtn.Content(winrt::box_value(L"\x21BB")); // ↻ refresh glyph
            AgentSetTitledTip(_boardRefreshBtn, L"Refresh now", L"Redraw the board, the tree and the Prompt Queue pane from current data, and make the observer re-survey right away instead of waiting for its next tick \x2014 so new and external sessions show up now.");
            _boardRefreshBtn.Click([this](const IInspectable&, const RoutedEventArgs&) {
                _Refresh(); // immediate redraw from current data (board + tree + auto testing; recomputes the "ago" timing)
                if (_refreshHandler)
                {
                    _refreshHandler(); // page: wake the observer + re-probe -> fresh data lands shortly
                }
            });
            header.Children().Append(_boardRefreshBtn);
            // Agentmaster: a "Clear" button right next to LOCAL/GLOBAL — deselect the current card/row
            // (the Auto Testing then shows nothing-selected). Hidden while nothing is selected (kept in
            // sync by _RebuildBoard, like "Show all"); shown once a session/external is selected.
            _clearSelBtn = Button{};
            _clearSelBtn.Content(winrt::box_value(L"Clear"));
            _clearSelBtn.FontSize(11);
            _clearSelBtn.Padding(Thickness{ 8, 1, 8, 1 });
            _clearSelBtn.Visibility(Visibility::Collapsed); // nothing selected at build; _RebuildBoard syncs
            AgentSetTitledTip(_clearSelBtn, L"Clear selection", L"Deselect the current card or row \x2014 nothing stays selected and the pane on the right goes back to reading nothing-selected. Shown only while something is selected.");
            _clearSelBtn.Click([this](const IInspectable&, const RoutedEventArgs&) { _ClearSelection(); });
            header.Children().Append(_clearSelBtn);

            // Agentmaster (bookmark tags): the board's TAG FILTER chips row — one bookmark-ribbon chip
            // per tag the visible sessions carry, clicking one narrows the board to the cards carrying
            // it (OR across several picks). Same chip look as the Sessions browser's filter chips.
            //
            // The header is laid out as a GRID rather than one horizontal StackPanel precisely because
            // of this row: a StackPanel gives every child infinite width along its stacking axis, so a
            // fleet with many tags would size the chips to their content and push everything after them
            // straight off the board's right edge (the header can't wrap, and the board's ScrollViewer
            // scrolls the COLUMNS, not this row). Two tracks: 0 (Auto) every fixed control, in exactly
            // the order it had before · 1 (Star) the chips, taking whatever width is left and scrolling
            // horizontally past it.
            //
            // ⚠ The fixed controls deliberately ALL stay in track 0, including the trailing
            // "[scope: <dir>]" + "Show all". An earlier cut pinned that pair right in a third Auto
            // track, which put it permanently under the Manager's LocalTooltip panel — that panel is
            // AnchorTopRightInside(_root, boardSection), i.e. nested in this very section's top-right
            // corner, so it would have covered "Show all" every time any tip showed. (It is
            // SetClickThrough(true) => IsHitTestVisible(false), so it never STEALS the click — the
            // control would just have been invisible while you aimed at it.) Only the chips' right
            // TAIL can now fall under that corner, and only on a heavily-tagged fleet: the chips are
            // still clickable through the panel, and moving the pointer away reveals them.
            auto headerRow = Grid{};
            headerRow.ColumnDefinitions().Append(autoCol()); // 0: title + scope/sort/refresh/Clear + [scope]/Show all
            headerRow.ColumnDefinitions().Append(starCol(1)); // 1: the tag chips (all remaining width)
            Grid::SetColumn(header, 0);
            headerRow.Children().Append(header);

            _boardTagChipsScroll = ScrollViewer{};
            _boardTagChipsScroll.HorizontalScrollBarVisibility(ScrollBarVisibility::Auto);
            _boardTagChipsScroll.VerticalScrollBarVisibility(ScrollBarVisibility::Disabled);
            _boardTagChipsScroll.HorizontalScrollMode(ScrollMode::Enabled);
            _boardTagChipsScroll.VerticalScrollMode(ScrollMode::Disabled);
            _boardTagChipsScroll.VerticalAlignment(VerticalAlignment::Center);
            _boardTagChipsScroll.Margin(Thickness{ 8, 0, 8, 0 }); // the header StackPanel's own 8px rhythm (a Grid track has no Spacing)
            _boardTagChipsScroll.Visibility(Visibility::Collapsed); // shown by _RebuildBoardTagChips once there is something to show
            _boardTagChipsPanel = StackPanel{};
            _boardTagChipsPanel.Orientation(Orientation::Horizontal);
            _boardTagChipsPanel.Spacing(6);
            _boardTagChipsScroll.Content(_boardTagChipsPanel);
            Grid::SetColumn(_boardTagChipsScroll, 1);
            headerRow.Children().Append(_boardTagChipsScroll);

            // The directory-scope label appears ONLY while a directory is scoped ("[scope: <dir>]"
            // next to the "Show all" clear button). The old unscoped "[all directories]"
            // placeholder is gone — it was display-only, restating the default.
            _boardScope = Text(L"", 12, false, 0.6);
            _boardScope.Visibility(Visibility::Collapsed);
            header.Children().Append(_boardScope);
            _showAllBtn = Button{};
            _showAllBtn.Content(winrt::box_value(L"Show all"));
            _showAllBtn.Padding(Thickness{ 6, 0, 6, 0 });
            AgentSetTitledTip(_showAllBtn, L"Show all directories", L"Clear the directory filter \x2014 show sessions from every directory again. Shown only while one directory is scoped (click a folder in the Explorer Tree to scope it).");
            // Hidden while we ARE showing all (the default scope is "" == all directories); it
            // reappears once a directory is scoped. _RebuildBoard keeps this in sync on every refresh.
            _showAllBtn.Visibility(_scopeDir.empty() ? Visibility::Collapsed : Visibility::Visible);
            _showAllBtn.Click([this](const IInspectable&, const RoutedEventArgs&) { _SetScope(L""); });
            header.Children().Append(_showAllBtn);

            Grid::SetRow(headerRow, 0);
            outer.Children().Append(headerRow);

            _boardHost = StackPanel{};
            _boardHost.Orientation(Orientation::Horizontal);
            _boardHost.Spacing(8);
            _boardHost.Margin(Thickness{ 0, 8, 0, 0 });

            auto sv = ScrollViewer{};
            sv.HorizontalScrollMode(ScrollMode::Enabled);
            sv.HorizontalScrollBarVisibility(ScrollBarVisibility::Auto);
            sv.VerticalScrollBarVisibility(ScrollBarVisibility::Disabled);
            sv.Content(_boardHost);
            Grid::SetRow(sv, 1);
            outer.Children().Append(sv);

            auto b = section(outer);
            Grid::SetRow(b, 1);
            _root.Children().Append(b);
            boardSection = b; // LocalTooltip: scope root + the panel's top-right anchor
        }

        // ---- Bottom: Explorer Tree | Auto Testing (row 3) ----
        {
            auto bottom = Grid{};
            // Columns: tree (★) · splitter (auto) · plan (★). The two ★ cols are seeded from
            // the persisted fraction and are what the vertical splitter resizes.
            _treeCol = starCol(_layout.treeFraction);
            _planCol = starCol(1.0 - _layout.treeFraction);
            bottom.ColumnDefinitions().Append(_treeCol); // 0: tree
            bottom.ColumnDefinitions().Append(autoCol()); // 1: splitter
            bottom.ColumnDefinitions().Append(_planCol); // 2: plan

            // Explorer Tree
            {
                auto outer = Grid{};
                outer.RowDefinitions().Append(autoRow());
                outer.RowDefinitions().Append(starRow(1));
                // Header row: the title + a LOCAL/GLOBAL scope toggle (Agentmaster). LOCAL shows
                // only this window's sessions (the page's _claudeTabs, via _localScopeProvider);
                // GLOBAL shows every window's sessions (the whole process-wide registry). The
                // button's label is the current mode; clicking flips it and rebuilds the tree.
                auto hdrow = StackPanel{};
                hdrow.Orientation(Orientation::Horizontal);
                hdrow.Spacing(8);
                hdrow.VerticalAlignment(VerticalAlignment::Center);
                hdrow.Children().Append(Text(L"EXPLORER TREE", 12, true, 0.8));
                _treeScopeBtn = Button{};
                _treeScopeBtn.FontSize(11);
                _treeScopeBtn.Padding(Thickness{ 8, 1, 8, 1 });
                EmphasizeScopeButton(_treeScopeBtn); // Agentmaster: the primary header toggle — louder than sort/refresh
                AgentSetTitledTip(_treeScopeBtn, L"Tree scope", L"Which sessions the tree shows: LOCAL (this window's) \xB7 GLOBAL (every window's) \xB7 EXTERNAL (agents running outside Agentmaster \x2014 observed, never driven). Click an EXTERNAL row to read its conversation; right-click to Adopt it, start a session in its folder, or bring its window forward. LOCAL and GLOBAL are shared with the board's scope and remembered per window.");
                _treeScopeBtn.Click([this](const IInspectable&, const RoutedEventArgs&) { _ToggleTreeScope(); });
                hdrow.Children().Append(_treeScopeBtn);
                _UpdateTreeScopeButton();

                // Agentmaster: a sort toggle AFTER the scope toggle — NEWEST / OLDEST / MOST ACTIVE
                // (currently-running first) / MOST RECENT (the newest turn boundary or needs-approval edge only) / A-Z / BY PID.
                // Orders the directory groups AND the rows within
                // each, in every scope (LOCAL/GLOBAL/EXTERNAL). GLOBAL setting: a click persists it
                // (AppSettings::treeSort) so the choice survives restart and applies to new windows.
                // Default MOST RECENT (a saved profile keeps the order it stored).
                _treeSortBtn = Button{};
                _treeSortBtn.FontSize(11);
                _treeSortBtn.Padding(Thickness{ 8, 1, 8, 1 });
                AgentSetTitledTip(_treeSortBtn, L"Sort order", L"Order both the directory groups and the sessions inside them. Click to cycle: NEWEST \xB7 OLDEST \xB7 MOST ACTIVE (running sessions first) \xB7 MOST RECENT (by the last turn boundary or approval only: when you last sent a turn, the assistant last finished one, or the session last asked for a permission or an answer or got yours \x2014 tool calls and subagent work never move it; the default) \xB7 A\x2013Z \xB7 BY PID (group rows by the terminal window hosting them). Applies to every scope; saved, and shared by every window.");
                _treeSortBtn.Click([this](const IInspectable&, const RoutedEventArgs&) { _CycleTreeSort(); });
                hdrow.Children().Append(_treeSortBtn);
                _UpdateTreeSortButton();

                // Agentmaster: a refresh button AFTER the sort toggle — reload the tree's data for the
                // CURRENTLY DISPLAYED scope (LOCAL/GLOBAL: re-pull the registry; EXTERNAL: re-pull the
                // observer's external census). Redraws immediately (recomputes the live "ago" timing)
                // and fires _refreshHandler so the page forces the Fleet Observer to re-survey NOW
                // (re-enrich + recompute the external census) instead of waiting for the next tick.
                _treeRefreshBtn = Button{};
                _treeRefreshBtn.FontSize(11);
                _treeRefreshBtn.Padding(Thickness{ 8, 1, 8, 1 });
                _treeRefreshBtn.Content(winrt::box_value(L"\x21BB")); // ↻ refresh glyph
                AgentSetTitledTip(_treeRefreshBtn, L"Refresh now", L"Reload the data behind the current scope and redraw \x2014 and make the observer re-survey right away instead of waiting for its next tick, so a session started elsewhere (or an EXTERNAL one) shows up now.");
                _treeRefreshBtn.Click([this](const IInspectable&, const RoutedEventArgs&) {
                    _Refresh(); // immediate redraw from current data (recomputes the "ago" timing)
                    if (_refreshHandler)
                    {
                        _refreshHandler(); // page: wake the observer + re-probe -> fresh data lands shortly
                    }
                });
                hdrow.Children().Append(_treeRefreshBtn);
                Grid::SetRow(hdrow, 0);
                outer.Children().Append(hdrow);

                _treeHost = StackPanel{};
                _treeHost.Margin(Thickness{ 0, 8, 0, 0 });
                auto sv = ScrollViewer{};
                sv.VerticalScrollBarVisibility(ScrollBarVisibility::Auto);
                sv.Content(_treeHost);
                // Agentmaster (UI_THREAD.md §20j item 4; the owner's pick "The side panel's full recipe"): the tree is
                // VIRTUALIZED — its viewport and its two spacers are kept for the page's life (_SyncTreeRealized; the
                // spacers take no input). A scroll re-plans and passes only when the realized rows no longer cover the
                // viewport; a resize queues one pass after the layout that sized it (SizeChanged is layout-driven). WEAK:
                // the ScrollViewer lives as long as the page.
                _treeScroll = sv;
                _treeTopSpacer = Border{};
                _treeBottomSpacer = Border{};
                _treeTopSpacer.Height(0.0);
                _treeBottomSpacer.Height(0.0);
                _treeTopSpacer.IsHitTestVisible(false);
                _treeBottomSpacer.IsHitTestVisible(false);
                sv.ViewChanged([weak = get_weak()](const IInspectable&, const ScrollViewerViewChangedEventArgs&) {
                    if (const auto self = weak.get())
                    {
                        self->_OnTreeViewChanged(); // noexcept
                    }
                });
                sv.SizeChanged([weak = get_weak()](const IInspectable&, const SizeChangedEventArgs&) {
                    if (const auto self = weak.get())
                    {
                        self->_QueueTreeRealize(); // noexcept
                    }
                });
                Grid::SetRow(sv, 1);
                outer.Children().Append(sv);

                auto b = section(outer);
                Grid::SetColumn(b, 0);
                bottom.Children().Append(b);
            }

            // Auto Testing
            {
                auto outer = Grid{};
                outer.RowDefinitions().Append(autoRow()); // header
                outer.RowDefinitions().Append(starRow(1)); // prompt list
                outer.RowDefinitions().Append(autoRow()); // action bar

                _planHeaderHost = StackPanel{};
                _planHeaderHost.Spacing(2);
                Grid::SetRow(_planHeaderHost, 0);
                outer.Children().Append(_planHeaderHost);

                _planListHost = StackPanel{};
                _planListHost.Margin(Thickness{ 0, 8, 0, 8 });
                auto sv = ScrollViewer{};
                sv.VerticalScrollBarVisibility(ScrollBarVisibility::Auto);
                sv.Content(_planListHost);
                Grid::SetRow(sv, 1);
                outer.Children().Append(sv);
                _planScroll = sv; // Agentmaster: kept so the plan can default-scroll to the bottom (see _PinPlanToBottomOnSubjectChange)

                // Action bar (persistent).
                auto actions = StackPanel{};
                actions.Spacing(6);

                // Autorunner mode now lives as a toggle in the FLIGHT PLAN header (Agentmaster) —
                // _autorunnerBtn / _CycleAutorunner / _UpdateAutorunnerButton, mirroring the EXPLORER
                // TREE LOCAL/GLOBAL toggle but acting on the selected session. (No combo here.)

                // Compose row (Agentmaster): the action icons stick to the TOP-LEFT and the prompt
                // textarea fills the rest, growing downward as it becomes multiline —
                //   [eye = Focus]  [! = Send now (asks first)]  [envelope = Add to queue]  |  [textarea]
                // Per-message actions (Move up / Move down / Delete / Archive) live on the message
                // right-click menu now (see _MakePromptMenu, attached in _RebuildPlan), not a button row.
                auto fluentGlyph = [](const winrt::hstring& g) {
                    FontIcon fi;
                    fi.FontFamily(FontFamily{ L"Segoe Fluent Icons" });
                    fi.Glyph(g);
                    fi.FontSize(16);
                    return fi;
                };
                // The "!" isn't an icon-font glyph, so render it as a FontIcon in the UI text font
                // (bold). A FontIcon centers its glyph the same way the Segoe Fluent ones above do,
                // so the exclamation lines up with the eye/envelope — a plain TextBlock rode high
                // because its line box reserves descent space below the glyph.
                auto textIconGlyph = [](const winrt::hstring& g) {
                    FontIcon fi;
                    fi.FontFamily(FontFamily{ L"Segoe UI" });
                    fi.Glyph(g);
                    fi.FontSize(16);
                    fi.FontWeight(FontWeights::Bold());
                    return fi;
                };
                // The title is explicit: the button's content is a FontIcon, so there is no label for the
                // tip panel to derive a heading from (an eye / "!" / envelope has to say its own name).
                // Agentmaster (accessibility, E2E_TESTING.md §6.3): for the same reason the title is also the button's
                // accessible NAME (a FontIcon gives UI Automation none — on 0.8.0 the e2e suite told the three compose
                // icons apart by their position), and `automationId` is its stable id.
                //   title / tip  - the tip's heading and text (the heading doubles as the name).
                //   glyph        - the FontIcon content.
                //   automationId - am.mgr.queue.<element>.
                //   fn           - the click action.
                // Returns the button. Throws what building a XAML element throws.
                auto mkIconBtn = [&](const winrt::hstring& title, const winrt::hstring& tip, const IInspectable& glyph, std::wstring_view automationId, std::function<void()> fn) {
                    auto btn = Button{};
                    btn.Content(glyph);
                    btn.Padding(Thickness{ 9, 6, 9, 6 });
                    btn.VerticalAlignment(VerticalAlignment::Top);
                    AgentSetTitledTip(btn, title, tip);
                    AgentSetAccessibleName(btn, title);
                    AgentSetAutomationId(btn, automationId);
                    btn.Click([fn](const IInspectable&, const RoutedEventArgs&) { fn(); });
                    return btn;
                };

                auto composeRow = Grid{};
                composeRow.ColumnDefinitions().Append(autoCol()); // icon column (sticks top-left)
                composeRow.ColumnDefinitions().Append(starCol(1)); // textarea fills the rest
                composeRow.ColumnDefinitions().Append(autoCol()); // templates (paper) icon, top-right

                auto iconCol = StackPanel{};
                iconCol.Orientation(Orientation::Horizontal);
                iconCol.Spacing(4);
                iconCol.VerticalAlignment(VerticalAlignment::Top); // stay at the top as the box grows
                iconCol.Margin(Thickness{ 0, 0, 6, 0 });
                // Eye = Focus the session (jump to its live tab).
                iconCol.Children().Append(mkIconBtn(L"Jump to tab", L"Switch to the selected session's live terminal tab \x2014 hopping to its window first if it lives in another one.", fluentGlyph(L"\xE7B3"), L"am.mgr.queue.jump", [this]() {
                    if (_activateHandler && !_selectedId.empty())
                    {
                        _activateHandler(winrt::hstring{ _selectedId });
                    }
                }));
                // Exclamation point = Send now (a literal bold "!"; confirmed before it fires).
                iconCol.Children().Append(mkIconBtn(L"Send now", L"Type the composed prompt straight into the session, ahead of anything queued, whatever its Prompt Queue Runner mode is. Asks you to confirm first.", textIconGlyph(L"!"), L"am.mgr.queue.sendNow", [this]() { _OnSendNow(); }));
                // Envelope = Add the composed prompt to the queue.
                iconCol.Children().Append(mkIconBtn(L"Add to queue", L"Append the composed prompt to the end of the selected session's queue. It is sent when the Prompt Queue Runner reaches it \x2014 or by Send now.", fluentGlyph(L"\xE715"), L"am.mgr.queue.add", [this]() { _OnAddPrompt(); }));
                Grid::SetColumn(iconCol, 0);
                composeRow.Children().Append(iconCol);

                _addPromptBox = TextBox{};
                _addPromptBox.PlaceholderText(L"queue a prompt for the selected session\x2026");
                _addPromptBox.AcceptsReturn(true);
                _addPromptBox.TextWrapping(TextWrapping::Wrap);
                _addPromptBox.MinHeight(34);
                _addPromptBox.MaxHeight(160);
                _addPromptBox.VerticalAlignment(VerticalAlignment::Top);
                _addPromptBox.VerticalContentAlignment(VerticalAlignment::Top);
                // TextBox has no direct VerticalScrollBarVisibility in this projection — it's the
                // attached ScrollViewer property (see Gotchas: this XAML projection differs from WPF).
                ScrollViewer::SetVerticalScrollBarVisibility(_addPromptBox, ScrollBarVisibility::Auto);
                // Agentmaster (prompt history): recall the selected session's previously SENT prompts
                // (the shell/REPL idiom) — see _BuildPromptHistory / _ApplyPromptHistoryText. On the live
                // DRAFT (the "bottom prompt") Up enters history once the caret reaches the FIRST VISUAL ROW
                // (so it walks within a wrapped/multi-line draft and only recalls at the very top), while
                // Down is plain caret motion — nothing is newer than the draft, so only it is "moved by
                // Down". Once BROWSING history Up/Down walk older/newer FREELY (no caret gate — a recalled
                // prompt is navigated, not caret-edited; Esc cancels back to the draft), and Down off the
                // newest entry restores the draft. PreviewKeyDown (tunneling) runs BEFORE the TextBox's own
                // arrow handling — the only place we can read the caret's pre-move position AND suppress the
                // default caret motion via Handled (the rename box uses PreviewKeyDown for Enter likewise).
                _addPromptBox.PreviewKeyDown([this](const IInspectable&, const KeyRoutedEventArgs& e) {
                    const auto key = e.Key();
                    // Modifier snapshot (mirrors the rename box's CoreWindow::GetKeyState check).
                    bool shift = false, ctrl = false, alt = false;
                    if (const auto w = CoreWindow::GetForCurrentThread())
                    {
                        const auto down = winrt::Windows::UI::Core::CoreVirtualKeyStates::Down;
                        shift = WI_IsFlagSet(w.GetKeyState(VirtualKey::Shift), down);
                        ctrl = WI_IsFlagSet(w.GetKeyState(VirtualKey::Control), down);
                        alt = WI_IsFlagSet(w.GetKeyState(VirtualKey::Menu), down);
                    }
                    // Esc while browsing history cancels back to the draft you started from.
                    if (key == VirtualKey::Escape)
                    {
                        if (_promptHistoryIndex >= 0)
                        {
                            _promptHistoryIndex = -1;
                            _ApplyPromptHistoryText(_promptHistoryDraft);
                            e.Handled(true);
                        }
                        return;
                    }
                    // Agentmaster (queue pop): Ctrl+Shift+Up on an EMPTY box pops the selected
                    // session's LAST queued (still-Pending) prompt back into the editor — the
                    // envelope's inverse ("take back / edit what I just queued"). ONLY an empty box
                    // takes it — never clobber composed text (the §8b rule) — so with text in the box
                    // the chord stays the TextBox's native selection-extend, like every other
                    // modified arrow below (and on an empty box that native behavior is a no-op, so
                    // nothing is stolen when there is nothing to pop either).
                    if (key == VirtualKey::Up && ctrl && shift && !alt)
                    {
                        if (_PopLastQueuedPromptIntoBox())
                        {
                            e.Handled(true);
                        }
                        return;
                    }
                    if (key != VirtualKey::Up && key != VirtualKey::Down)
                    {
                        return; // only the bare Up/Down arrows drive history
                    }
                    if (shift || ctrl || alt)
                    {
                        return; // a MODIFIED arrow belongs to the TextBox (Shift selects, Ctrl/Alt move)
                    }
                    if (key == VirtualKey::Up)
                    {
                        if (_promptHistoryIndex < 0)
                        {
                            // On the draft: move the caret up within a wrapped/multi-line draft until the
                            // first VISUAL ROW; only THERE enter history (the "cursor at the top" trigger).
                            if (!_PromptCaretOnFirstRow())
                            {
                                return;
                            }
                            _promptHistory = _BuildPromptHistory();
                            if (_promptHistory.empty())
                            {
                                return; // nothing to recall — leave Up alone
                            }
                            _promptHistoryDraft = _addPromptBox ? std::wstring{ _addPromptBox.Text() } : std::wstring{};
                            _promptHistoryIndex = 0;
                            _ApplyPromptHistoryText(_promptHistory[_promptHistoryIndex]);
                        }
                        else if (_promptHistoryIndex + 1 < static_cast<int>(_promptHistory.size()))
                        {
                            // Browsing history: Up walks OLDER freely (no caret gate).
                            ++_promptHistoryIndex;
                            _ApplyPromptHistoryText(_promptHistory[_promptHistoryIndex]);
                        }
                        // else: already at the oldest — fall through to swallow so the caret doesn't jump.
                        e.Handled(true);
                    }
                    else // VirtualKey::Down (others returned above)
                    {
                        if (_promptHistoryIndex < 0)
                        {
                            return; // the bottom prompt (draft) — nothing newer; let Down move the caret
                        }
                        // Browsing history: Down walks NEWER freely (no caret gate). Off the newest entry
                        // it restores the draft you had before entering history (back to the bottom prompt).
                        if (_promptHistoryIndex == 0)
                        {
                            _promptHistoryIndex = -1;
                            _ApplyPromptHistoryText(_promptHistoryDraft);
                        }
                        else
                        {
                            --_promptHistoryIndex; // newer
                            _ApplyPromptHistoryText(_promptHistory[_promptHistoryIndex]);
                        }
                        e.Handled(true);
                    }
                });
                // Agentmaster (prompt history): a real user edit leaves history navigation — the recalled
                // text becomes the new draft, so the next Up at the top line walks history fresh. Our own
                // recall writes set _promptHistoryNavigating, which suppresses this reset.
                _addPromptBox.TextChanged([this](const IInspectable&, const TextChangedEventArgs&) {
                    if (!_promptHistoryNavigating)
                    {
                        _ResetPromptHistory();
                    }
                    // Agentmaster (PENDING_INPUT.md §8b): the box just changed, so the box-vs-draft
                    // relation did too — re-evaluate whether the "pull it in" button still applies
                    // (typing the draft out by hand makes it Same and hides the button; deleting back to
                    // a prefix makes it a Continuation again). VISIBILITY ONLY, and deliberately without
                    // a live buffer read: this runs once per keystroke, where the remembered draft (at
                    // most one scan tick old) is the affordable source.
                    _UpdateDraftPullButton();
                });
                // Agentmaster (PENDING_INPUT.md §8a): clicking / tabbing into the EMPTY compose box PULLS
                // IN the selected session's UNSENT input-box draft (the "3 dots" text), so a prompt typed
                // into the terminal but never sent can be queued here without retyping it. Gated on USER
                // focus (Pointer/Keyboard) exactly like the path picker: the box is also focused
                // PROGRAMMATICALLY after every queue/send (_FocusPromptBox), and pulling a draft in there
                // would fight the user instead of helping. _MaybePrefillPromptFromDraft owns the rest of
                // the guards (empty box, Claude only, the one-shot latch).
                //
                // DEFERRED to a clean dispatcher tick: the insert happens mid-click otherwise, and the
                // pointer's release would then re-place the caret inside the text we just wrote (the box
                // was empty when the press landed). One tick later the click is over, so the caret parks
                // at the end where the handler puts it. Every guard is re-checked in the deferred body.
                _addPromptBox.GotFocus([this](const IInspectable&, const RoutedEventArgs&) {
                    if (!_addPromptBox)
                    {
                        return;
                    }
                    const auto fs = _addPromptBox.FocusState();
                    if (fs != FocusState::Pointer && fs != FocusState::Keyboard)
                    {
                        return; // programmatic focus (the post-queue/send snap-back) is not edit intent
                    }
                    if (_dispatcher)
                    {
                        auto weak = get_weak();
                        _dispatcher.TryEnqueue([weak]() {
                            if (auto self = weak.get())
                            {
                                self->_MaybePrefillPromptFromDraft();
                            }
                        });
                    }
                    else
                    {
                        _MaybePrefillPromptFromDraft();
                    }
                });
                // Clicking into an ALREADY-focused box raises no GotFocus (the path picker's lesson), so a
                // tap covers "I clicked the empty box" when focus never moved. Harmless to repeat: the
                // one-shot latch means a draft already offered is not re-inserted.
                _addPromptBox.Tapped([this](const IInspectable&, const winrt::Windows::UI::Xaml::Input::TappedRoutedEventArgs&) {
                    if (_dispatcher)
                    {
                        auto weak = get_weak();
                        _dispatcher.TryEnqueue([weak]() {
                            if (auto self = weak.get())
                            {
                                self->_MaybePrefillPromptFromDraft();
                            }
                        });
                    }
                    else
                    {
                        _MaybePrefillPromptFromDraft();
                    }
                });
                // Discoverability: surface the keyboard affordances (they have no on-screen control).
                AgentSetTitledTip(_addPromptBox, L"Compose a prompt", L"Write a prompt for the selected session, then queue it (envelope) or send it straight away (!).\n\nEnter inserts a line break \x2014 prompts can be multi-line.\n\x2191 / \x2193 recall prompts this session already got, once the caret is on the first line; Esc goes back to what you were typing.\n\nIf the session is holding an UNSENT prompt in its own input box (the pulsing 3 dots), clicking this box while it is empty pulls that text in here, ready to queue \x2014 it is a copy, so the prompt stays in the terminal too.");
                Grid::SetColumn(_addPromptBox, 1);
                composeRow.Children().Append(_addPromptBox);

                // Paper icon at the textarea's TOP-RIGHT: toggles the (collapsed-by-default)
                // Templates row open/closed (Agentmaster). Kept inline (not a Flyout) so its
                // TextBox keeps receiving keypresses — a text box in a popup/ContentDialog gets
                // none in XAML Islands (see Gotchas).
                auto paperBtn = mkIconBtn(L"Queue templates", L"Show or hide the templates row: save this session's queue as a reusable plan, or apply a saved one to this session (or to every session in its directory).", fluentGlyph(L"\xE8A5"), L"am.mgr.queue.templates", [this]() {
                    if (_templatesRow)
                    {
                        _templatesRow.Visibility(_templatesRow.Visibility() == Visibility::Visible ? Visibility::Collapsed : Visibility::Visible);
                    }
                });

                // Agentmaster (PENDING_INPUT.md §8b): the CONDITIONAL "pull in the unsent prompt"
                // button. Hidden almost always; it appears only while the selected session's input box
                // holds a draft that DIFFERS from what is composed here and taking it wouldn't destroy
                // composed text (_UpdateDraftPullButton -> the pure EvaluateDraftPull). The download
                // glyph reads as "bring it down here"; the tip is explicit that it REPLACES the box,
                // because the Divergent case does.
                //
                // WHY IT SHARES COLUMN 2 WITH THE PAPER ICON, side by side: a control that appears and
                // disappears must not resize the compose row, and the row's height is set by its
                // TALLEST child — the icon strip in column 0 is HORIZONTAL (~one button tall),
                // so stacking a second button UNDER the paper icon would grow the whole row by a button
                // every time this one showed up. Beside it, column 2 stays one button tall and only its
                // WIDTH changes: the textarea's right edge moves, its left edge (where the caret and the
                // text live) never does, and the paper icon keeps its place at the far right.
                _pullDraftBtn = mkIconBtn(L"Pull in the unsent prompt", L"The selected session's input box is holding an unsent prompt that differs from what is in this box \x2014 click to bring it in here (it REPLACES what you have composed; the prompt also stays in the terminal).", fluentGlyph(L"\xE896"), L"am.mgr.queue.pullDraft", [this]() { _OnPullDraftClicked(); });
                _pullDraftBtn.Visibility(Visibility::Collapsed); // shown only when there is something worth offering

                auto rightIcons = StackPanel{};
                rightIcons.Orientation(Orientation::Horizontal);
                rightIcons.Spacing(4);
                rightIcons.VerticalAlignment(VerticalAlignment::Top); // stay at the top as the box grows
                rightIcons.Margin(Thickness{ 6, 0, 0, 0 });
                rightIcons.Children().Append(_pullDraftBtn);
                rightIcons.Children().Append(paperBtn);
                Grid::SetColumn(rightIcons, 2);
                composeRow.Children().Append(rightIcons);

                actions.Children().Append(composeRow);

                // mkBtn — the plain text buttons used by the Templates row below.
                auto mkBtn = [&](const winrt::hstring& label, const winrt::hstring& tip, std::function<void()> fn) {
                    auto btn = Button{};
                    btn.Content(winrt::box_value(label));
                    AgentSetTip(btn, tip);
                    btn.Click([fn](const IInspectable&, const RoutedEventArgs&) { fn(); });
                    return btn;
                };

                // Templates row (M8): save the current plan, apply a saved plan to this session or
                // broadcast it to every session in the directory. Collapsed by default — the paper
                // icon at the textarea's top-right toggles it open (Agentmaster).
                _templatesRow = StackPanel{};
                _templatesRow.Orientation(Orientation::Horizontal);
                _templatesRow.Spacing(6);
                _templatesRow.Visibility(Visibility::Collapsed);
                _templateNameBox = TextBox{};
                _templateNameBox.Width(150);
                _templateNameBox.PlaceholderText(L"queue template name");
                AgentSetTitledTip(_templateNameBox, L"Template name", L"The name to save the current queue under. Leave it empty to name the template after the session (\x201C<session>-plan\x201D). Saving always adds a new template \x2014 reusing a name gives you two with that name, it does not replace the old one.");
                _templatesRow.Children().Append(_templateNameBox);
                // (mkBtn's content IS the label, so the tip panel derives these headings from the buttons.)
                _templatesRow.Children().Append(mkBtn(L"Save as queue template", L"Save the selected session's current queue as a reusable plan, under the name on the left.", [this]() { _OnSaveTemplate(); }));
                _templateCombo = ComboBox{};
                _templateCombo.MinWidth(140);
                AgentSetTitledTip(_templateCombo, L"Saved templates", L"The template that Apply / Apply to dir will use.");
                _templatesRow.Children().Append(_templateCombo);
                _templatesRow.Children().Append(mkBtn(L"Apply", L"Append the selected template's prompts to this session's queue.", [this]() { _OnApplyTemplate(false); }));
                _templatesRow.Children().Append(mkBtn(L"Apply to dir", L"Append the selected template's prompts to the queue of EVERY session in this directory \x2014 not just the selected one.", [this]() { _OnApplyTemplate(true); }));
                actions.Children().Append(_templatesRow);
                _RefreshTemplateCombo();

                Grid::SetRow(actions, 2);
                outer.Children().Append(actions);

                // Top line (Agentmaster): a two-state [Summary | Prompt Queue] segmented toggle that
                // REPLACES the old "FLIGHT PLAN" label — a COMPACT pill split in two, only one half
                // "checked" at a time. (The second half read "Auto Testing" until 2026-10-09; the code
                // still names it so — _autoTestTabBtn, _autoTestBody, autoTestingShowsSummary.) Both
                // halves share ONE width (symmetric), sized to fit the LONGER
                // label ("Prompt Queue", measured in its bold/selected form so it never clips), and the
                // pill is LEFT-aligned rather than stretched across the pane. The selected half is accent-
                // filled (holds through hover/press via PaintHoldButton — the scope-toggle accent) + bold;
                // the other reads as the inactive segment. Summary is the default and the choice is GLOBAL
                // (AppSettings::autoTestingShowsSummary), so it persists + syncs across every window (see
                // _SelectPlanPaneTab / _UpdatePlanPaneTab). Summary renders the session-summary box off the
                // transcript (_RefreshSummaryTab, Claude-only); Prompt Queue holds the runner toggle + queue +
                // compose box.
                auto tabBar = Grid{};
                tabBar.HorizontalAlignment(HorizontalAlignment::Left); // compact — size to the two segments, don't stretch the pane width
                tabBar.ColumnDefinitions().Append(autoCol()); // Summary segment (fixed symmetric width)
                tabBar.ColumnDefinitions().Append(autoCol()); // Prompt Queue segment
                // Symmetric segment width = the wider label's measured width (measure the SemiBold form —
                // the selected state — so a bold label never clips) + horizontal padding + a little slack.
                // Both segments take this one width, so "Summary" is simply padded out to match "Prompt Queue".
                const double tabFont = 11.0;
                const double tabHPad = 10.0;
                const auto measureLabel = [tabFont](const winrt::hstring& s) -> double {
                    TextBlock t;
                    t.Text(s);
                    t.FontSize(tabFont);
                    t.FontWeight(FontWeights::SemiBold());
                    t.Measure(winrt::Windows::Foundation::Size{ 10000.0f, 10000.0f });
                    return static_cast<double>(t.DesiredSize().Width);
                };
                const double wSummary = measureLabel(L"Summary");
                const double wFlight = measureLabel(L"Prompt Queue"); // must be the SAME text as _autoTestTabBtn's label below
                const double tabLabelW = wFlight > wSummary ? wFlight : wSummary;
                const double tabSegW = (tabLabelW > 1.0 ? tabLabelW : 80.0) + tabHPad * 2 + 8.0; // + padding + slack (fallback if Measure runs pre-tree)
                auto mkTabBtn = [&](const winrt::hstring& label, const winrt::hstring& tip, const CornerRadius& cr, bool summary) {
                    auto btn = Button{};
                    btn.Content(winrt::box_value(label));
                    btn.FontSize(tabFont);
                    btn.Padding(Thickness{ tabHPad, 2, tabHPad, 2 });
                    btn.Width(tabSegW); // both segments equal -> symmetric, sized to fit the longer label
                    btn.HorizontalContentAlignment(HorizontalAlignment::Center);
                    btn.CornerRadius(cr); // outer edges rounded, the middle seam square -> reads as one segmented pill
                    AgentSetTip(btn, tip);
                    btn.Click([this, summary](const IInspectable&, const RoutedEventArgs&) { _SelectPlanPaneTab(summary); });
                    return btn;
                };
                // (mkTabBtn's content IS the label, so the tip panel derives these headings from the buttons.)
                _summaryTabBtn = mkTabBtn(L"Summary", L"A read-only overview of the selected session, read from its transcript: its messages, the files it read and edited, its tasks and plan. Claude sessions only.", CornerRadius{ 6, 0, 0, 6 }, true);
                _autoTestTabBtn = mkTabBtn(L"Prompt Queue", L"The selected session's prompt queue, its Prompt Queue Runner mode, and the box to compose the next prompt.", CornerRadius{ 0, 6, 6, 0 }, false);
                Grid::SetColumn(_summaryTabBtn, 0);
                tabBar.Children().Append(_summaryTabBtn);
                Grid::SetColumn(_autoTestTabBtn, 1);
                tabBar.Children().Append(_autoTestTabBtn);

                // Prompt Queue TAB body: a thin strip carrying the runner toggle (relocated from the
                // old header — mirrors the EXPLORER TREE toggle but acts on the SELECTED session; a colored
                // state dot flips Paused <-> Auto, dim/disabled with no live session) over the
                // existing prompt list / compose box (`outer`).
                _autorunnerBtn = Button{};
                _autorunnerBtn.FontSize(11);
                _autorunnerBtn.Padding(Thickness{ 8, 1, 8, 1 });
                AgentSetTitledTip(_autorunnerBtn, L"Prompt Queue Runner", L"How the selected session's queue is sent. Click to switch: Paused (nothing is sent on its own \x2014 queue prompts and use Send now) \xB7 Auto (the next prompt goes out by itself once the session has been ready for a short while). One prompt per turn, and a turn ending in a question holds the queue. Interrupting a turn (Esc) pauses it until your next message, an error in the session until the session works again; then it returns to Auto by itself \x2014 setting the mode yourself cancels that. When a queued prompt did not reach Claude, it stays Paused until you switch it back.");
                _autorunnerBtn.Click([this](const IInspectable&, const RoutedEventArgs&) { _CycleAutorunner(); });
                _UpdateAutorunnerButton(::Agentmaster::AutorunnerState{}, false); // a default state: Off, no interrupt hold
                auto apStrip = StackPanel{};
                apStrip.Orientation(Orientation::Horizontal);
                apStrip.HorizontalAlignment(HorizontalAlignment::Right);
                apStrip.Margin(Thickness{ 0, 0, 0, 6 });
                apStrip.Children().Append(_autorunnerBtn);

                _autoTestBody = Grid{};
                _autoTestBody.RowDefinitions().Append(autoRow()); // 0: Autorunner strip
                _autoTestBody.RowDefinitions().Append(starRow(1)); // 1: the existing body (`outer`)
                Grid::SetRow(apStrip, 0);
                _autoTestBody.Children().Append(apStrip);
                Grid::SetRow(outer, 1);
                _autoTestBody.Children().Append(outer);

                // Summary TAB body (Agentmaster): the SAME session-summary box the Sessions page + the
                // per-tab overlay render (RenderSessionSummaryBox), shown for the selected managed Claude
                // session — analyzed off-thread + cached (see _RefreshSummaryTab / _LoadSummaryForSession),
                // user MESSAGES reversed to newest-first, and the WHOLE box inside ONE inner ScrollViewer
                // so the narrow Auto-Testing pane scrolls a long summary instead of clipping it.
                _summaryHost = Grid{};
                _summaryBoxHost = StackPanel{};
                _summaryBoxHost.Spacing(0); // the rendered box manages its own spacing (mono TextBlocks + rules)
                _summaryBoxHost.Margin(Thickness{ 0, 6, 6, 0 }); // a little top gap below the toggle + right gap clear of the scrollbar
                {
                    auto ssv = ScrollViewer{};
                    ssv.VerticalScrollBarVisibility(ScrollBarVisibility::Auto); // the inner scrollbar
                    ssv.HorizontalScrollBarVisibility(ScrollBarVisibility::Disabled);
                    ssv.Content(_summaryBoxHost);
                    _summaryScroll = ssv;
                    _summaryHost.Children().Append(ssv);
                }

                // Both tab bodies share one grid cell; _UpdatePlanPaneTab toggles which is Visible.
                auto contentArea = Grid{};
                contentArea.Children().Append(_summaryHost);
                contentArea.Children().Append(_autoTestBody);

                auto wrap = Grid{};
                wrap.RowDefinitions().Append(autoRow()); // 0: the [Summary | Prompt Queue] toggle
                wrap.RowDefinitions().Append(starRow(1)); // 1: the selected tab's body
                // The [Summary | Prompt Queue] toggle is shown in EVERY build since 2026-10-09. (While the
                // Prompt Queue was a dev-or-debug feature, an ordinary release did not get the toggle and
                // SetSettings / ApplyExternalSettings forced autoTestingShowsSummary=true, which left this
                // pane on the read-only Summary view.) The Summary tab stays the default for an install
                // that never chose (AppSettings::autoTestingShowsSummary defaults to true).
                Grid::SetRow(tabBar, 0);
                wrap.Children().Append(tabBar);
                Grid::SetRow(contentArea, 1);
                wrap.Children().Append(contentArea);

                _UpdatePlanPaneTab(); // initial paint + visibility from _appSettings (default: Summary)

                auto b = section(wrap);
                Grid::SetColumn(b, 2);
                bottom.Children().Append(b);
            }

            // Vertical splitter between Tree and Auto Testing (drag = resize ↔).
            {
                auto vbar = _MakeSplitter(true);
                Grid::SetColumn(vbar, 1);
                bottom.Children().Append(vbar);
            }

            Grid::SetRow(bottom, 3);
            _root.Children().Append(bottom);
            bottomGrid = bottom; // LocalTooltip: the tree | auto-testing region's scope root
        }

        // ---- Horizontal splitter between Triage Board and the bottom (drag = resize ↕) ----
        {
            auto hbar = _MakeSplitter(false);
            Grid::SetRow(hbar, 2);
            _root.Children().Append(hbar);
        }

        // ---- LocalTooltip (AgentLocalTooltip.h): the Manager page's designated-area tooltips ----
        // Hovering any tipped control in the toolbar / Triage Board / Explorer Tree / Auto Testing
        // renders its description (title + text) in ONE fixed panel nested in the BOARD's top-right
        // corner, instead of a floating ToolTip popping over the very card/row being aimed at (and
        // instead of the board cards' 4s hold-back workaround for exactly that intrusiveness).
        // Scoped to the three CONTENT regions — deliberately
        // NOT _root: the settings / claude-missing overlay cards are _root children too, and
        // scoping the regions keeps them outside (settings has its OWN panel; claude-missing keeps
        // floating tips over its modal dim). Click-through: the panel floats over board cards, so
        // it must never eat a click (the modal panels swallow instead — they sit over a dim whose
        // tap means dismiss). Appended after the content children (floats above them) and before
        // the overlay builders below (a modal's dim covers it).
        // TOOLTIP TIMING (the owner's choice, 2026-11-13: "Like a tooltip", up for 10 s): unlike the
        // cog's and the Sessions page's sticky panels, this one covers the board's corner, and a
        // sticky description stayed there for good — moving on kept the last one up, and nothing hid
        // it. Timed, a description shows once the pointer rests on its control for Windows' hover
        // time, and goes when the pointer leaves that control, on a press, or after kManagerTipShowFor.
        constexpr auto kManagerTipShowFor = std::chrono::seconds{ 10 }; // the owner's pick among 5 s / 10 s / by length (5-15 s)
        _managerLocalTip.Initialize();
        _managerLocalTip.SetClickThrough(true);
        _managerLocalTip.SetTooltipTiming(kManagerTipShowFor);
        _managerLocalTip.AttachScope(_toolbarCol);
        _managerLocalTip.AttachScope(boardSection);
        _managerLocalTip.AttachScope(bottomGrid);
        _managerLocalTip.AnchorTopRightInside(_root, boardSection, 8.0);

        // ---- Launch path-picker drop-down (a Popup anchored under the cwd box) ----
        // Built by the shared launch bar (AgentLaunchBar::_Build — the same build that stood here, moved verbatim)
        // when the toolbar block above created it: parented into _root (top-left aligned, row 0) so its offset is
        // _root-relative, rendered in the overlay above the board, fixed dark.

        // Agentmaster (FAVORITES.md): both the in-content archive overlay AND the full-window Archive
        // page are GONE — the Sessions browser is the sole history view (closed sessions stay there,
        // resumable, marked by Favorite). Nothing archive-related is built here anymore.
        _BuildSettingsOverlay(); // modal settings layer, appended last so it renders on top
        _BuildClaudeMissingOverlay(); // native-exe-only gate modal (shown when no claude.exe is detected)

        // Agentmaster (accessibility, E2E_TESTING.md §6.3, 2026-10-23): the page's stable AutomationIds, in ONE place
        // so this list and the doc's list can be compared at a glance. Every control here is built above and lives as
        // long as the page; a null one (a part some build leaves out) is skipped by the setters. NAMES only where the
        // control has none of its own (AgentAutomation.h's rule): the cog is a FontIcon, and the two ↻ buttons read
        // as a glyph — every other control keeps the name its content gives it (LOCAL, MOST ACTIVE, Sessions, …),
        // which is often the VALUE a screen reader must announce and the e2e suite reads.
        AgentSetAutomationId(_settingsBtn, L"am.mgr.toolbar.settings");
        AgentSetAccessibleName(_settingsBtn, L"Settings");
        // THE WINDOW NAME: the button's accessible NAME is set by _ShowWindowName (its content is a panel, so it has none of
        // its own, and the name it carries is the value a screen reader must announce); the box keeps its placeholder.
        AgentSetAutomationId(_windowNameBtn, L"am.mgr.toolbar.windowName");
        AgentSetAutomationId(_windowNameBox, L"am.mgr.toolbar.windowNameBox");
        AgentSetAutomationId(_sessionsBtn, L"am.mgr.toolbar.sessions");
        AgentSetAutomationId(_keepAwakeBtn, L"am.mgr.toolbar.keepAwake");
        AgentSetAutomationId(_pauseBtn, L"am.mgr.toolbar.pause");
        AgentSetAutomationId(_reopenBtn, L"am.mgr.toolbar.reopen");
        AgentSetAutomationId(_activateAllBtn, L"am.mgr.toolbar.activateAll");
        AgentSetAutomationId(_boardScopeBtn, L"am.mgr.board.scope");
        AgentSetAutomationId(_boardSortBtn, L"am.mgr.board.sort");
        AgentSetAutomationId(_boardRefreshBtn, L"am.mgr.board.refresh");
        AgentSetAccessibleName(_boardRefreshBtn, L"Refresh now");
        AgentSetAutomationId(_clearSelBtn, L"am.mgr.board.clear");
        AgentSetAutomationId(_showAllBtn, L"am.mgr.board.showAll");
        AgentSetAutomationId(_treeScopeBtn, L"am.mgr.tree.scope");
        AgentSetAutomationId(_treeSortBtn, L"am.mgr.tree.sort");
        AgentSetAutomationId(_treeRefreshBtn, L"am.mgr.tree.refresh");
        AgentSetAccessibleName(_treeRefreshBtn, L"Refresh now");
        AgentSetAutomationId(_summaryTabBtn, L"am.mgr.pane.summary");
        AgentSetAutomationId(_autoTestTabBtn, L"am.mgr.pane.queue");
        AgentSetAutomationId(_addPromptBox, L"am.mgr.queue.compose"); // a TextBox: its NAME stays its placeholder (the suite reads it)
        AgentSetAutomationId(_autorunnerBtn, L"am.mgr.queue.runner");
        AgentSetAutomationId(_templateNameBox, L"am.mgr.queue.templateName");
        AgentSetAutomationId(_templateCombo, L"am.mgr.queue.templateList");
    }

    // ---- Refresh / rebuild --------------------------------------------------

    // Agentmaster (perf — the CPU-hotspot fix): the registry-notify path into _Refresh. The coalesced
    // observer hop (SetRegistry) lands here on the UI thread; this enforces a MINIMUM GAP between
    // event-driven full rebuilds — a burst runs one rebuild now and ONE trailing rebuild at the gap
    // boundary (the one-shot _refreshDelayTimer), so the final state always renders and the rebuild
    // rate is bounded no matter how hot the notify stream gets. Every USER-action refresh
    // (RefreshNow, scope/sort toggles, selection, the 30s idle timer) still calls _Refresh() directly —
    // interactive latency is untouched.
    //
    // Agentmaster (UI_THREAD.md §12 — the adaptive gap, 2026-10-14): the gap is twice the cost of the last
    // rebuild, between 250 ms and 5 s (ManagerRefreshGapMs, RefreshPacing.h). It was a fixed 250 ms: on the
    // frozen release of 2026-10-14 a rebuild took ~4 s and the registry changed every second, so rebuilds
    // ran back to back and the UI thread was ~94% busy with them — clicks waited for minutes. A cheap
    // rebuild keeps the 250 ms gap; a slow one now leaves the thread at least two thirds free.
    void AgentManagerContent::_RefreshFromRegistryEvent()
    {
        const int64_t gapMs = ::Agentmaster::ManagerRefreshGapMs(_lastRefreshCostMs);
        const int64_t now = static_cast<int64_t>(::GetTickCount64());
        const int64_t since = now - _lastRegistryRefreshMs;
        if (since >= gapMs)
        {
            _Refresh();
            // Agentmaster (perf): stamp AFTER the rebuild returns, not before it starts — the gap is
            // measured from the END of the previous rebuild. Stamped at the start, a rebuild that
            // itself outlived the gap (seconds, at fleet scale) let the very next notify run another
            // one immediately: back-to-back rebuilds with no breathing room for input/render.
            _lastRegistryRefreshMs = static_cast<int64_t>(::GetTickCount64());
            return;
        }
        if (_refreshDelayTimer && _refreshDelayTimer.IsEnabled())
        {
            return; // a trailing refresh is already scheduled — this event folds into it
        }
        if (!_refreshDelayTimer)
        {
            _refreshDelayTimer = winrt::Windows::UI::Xaml::DispatcherTimer{};
            _refreshDelayTimer.Tick([weak = get_weak()](const IInspectable& sender, const IInspectable&) {
                if (auto self = weak.get())
                {
                    self->_refreshDelayTimer.Stop();
                    self->_Refresh();
                    self->_lastRegistryRefreshMs = static_cast<int64_t>(::GetTickCount64()); // from the END of the rebuild (see above)
                }
                else if (const auto t = sender.try_as<winrt::Windows::UI::Xaml::DispatcherTimer>())
                {
                    t.Stop(); // dead lens — stop the orphaned timer (the _cardRefreshTimer idiom)
                }
            });
        }
        _refreshDelayTimer.Interval(std::chrono::milliseconds(gapMs - since));
        _refreshDelayTimer.Start();
    }

    void AgentManagerContent::_Refresh(const bool boardOnly)
    {
        if (!_root || !_boardHost || !_treeHost || !_planListHost)
        {
            return;
        }

        // Agentmaster (perf — the hidden-lens rebuild tax): while this Manager's page is NOT on screen
        // (a tab is shown instead), nothing below is visible, so the whole board+tree+plan teardown +
        // recreate would be spent on pixels nobody sees — and it IS spent on the ONE UI thread every window
        // shares, right in the path of the terminal tab the user is actually typing in. Record the request
        // and return; the page's SetLensVisible(true) runs the single catch-up rebuild when the Manager page
        // comes back. Nothing off-screen is owed any more: the keep-awake hold, the one system state this
        // used to re-judge here (a deep copy of every live session per refresh, in every window), is the
        // app-wide hub's now (AGENT_MANAGER.md "Keep Awake"), which watches the registry itself.
        if (!_lensVisible)
        {
            _refreshDirty = true;
            return;
        }
        // Agentmaster (UI_THREAD.md §18 — the background-window rebuild tax, 2026-11-13): the page is "on
        // screen" in its window, but that window is not the one the user is in — minimized, or behind it.
        // Production then had three windows on their Agent Manager page (two minimized, one under the
        // working window), each rebuilding its board for 1.1-2.5 s at every registry change (928 live
        // sessions: changes never stop), and the ONE UI thread every window shares froze each time: the
        // reported "interacting with tabs or creating a tab freezes the UI". Nobody can see such a page, so
        // it is treated like a hidden one: marked dirty, and NoteWindowActivated(true) runs the one catch-up
        // when the window comes forward. A refresh the user's own click on this page asks for always passes:
        // the click made the window the foreground window first.
        if (_windowForegroundProvider && !_windowForegroundProvider())
        {
            _refreshDirty = true;
            return;
        }
        _refreshDirty = false;
        // Agentmaster (UI_THREAD.md §12): time this rebuild — the registry path paces itself by it, and a
        // slow one is logged (see the end of this function).
        const auto rebuildStart = std::chrono::steady_clock::now();

        // Agentmaster: preserve keyboard focus across the rebuild below. _Refresh fires on ANY
        // registry notification — including a mere title change (a rename, or claude floating its
        // OSC title) — and _RebuildBoard/_RebuildTree CLEAR + recreate every card/row Button, which
        // would otherwise drop keyboard focus off the card the user just clicked (the selection
        // highlight survives via _selectedId; the focused ELEMENT does not). Capture the focused
        // card/row's lens+id from its "b:<id>"/"t:<id>" Tag, then re-focus the rebuilt element after.
        //
        // Agentmaster (focus-steal fix): do this ONLY when this Manager's window is the OS FOREGROUND
        // window. In XAML Islands, Control.Focus() escalates to Win32 activation of the island's host
        // window — so re-focusing a card here while this window is in the BACKGROUND (the Triage Board
        // window B sitting behind a Claude tab you're working in, in window A) would yank the OS
        // foreground to B on every ~2s observer/registry tick (the reported "an interval steals focus
        // to the triage board window"). When backgrounded the user isn't keyboard-navigating this
        // board, so there is nothing to preserve — leave refocusTag empty and the restore block below
        // no-ops. No provider (standalone/tests) ⇒ keep the original always-restore behavior.
        const bool windowIsForeground = !_windowForegroundProvider || _windowForegroundProvider();
        std::wstring refocusTag;
        auto refocusState = FocusState::Unfocused;
        if (const auto xr = windowIsForeground ? _root.XamlRoot() : nullptr)
        {
            if (const auto fe = winrt::Windows::UI::Xaml::Input::FocusManager::GetFocusedElement(xr).try_as<FrameworkElement>())
            {
                const std::wstring tag{ winrt::unbox_value_or<winrt::hstring>(fe.Tag(), winrt::hstring{}) };
                if (tag.rfind(L"b:", 0) == 0 || tag.rfind(L"t:", 0) == 0)
                {
                    refocusTag = tag;
                    if (const auto ctrl = fe.try_as<Control>())
                    {
                        refocusState = ctrl.FocusState();
                    }
                }
            }
        }

        // Agentmaster (perf): the LIVE subset only. Every consumer below shows / counts live sessions
        // exclusively (the board + tree filter on s.live, the plan shows "select a session" for a closed
        // one, dormant == live && !started, keep-awake looks at live Running) — the full Snapshot deep-
        // copied the 800+ archived records (every string + every queued prompt) per refresh for nothing.
        // Agentmaster (UI_THREAD.md §20j item 4): never inside a realize pass — it reads _boardSnapshot and its rows, which
        // this refresh replaces. Such a refresh (an element a pass removed handing focus on synchronously) runs on the next
        // tick instead, after the pass; the page stays marked dirty meanwhile.
        if (_AnyRealizePassRunning())
        {
            _refreshDirty = true;
            if (_dispatcher)
            {
                _dispatcher.TryEnqueue(winrt::Windows::System::DispatcherQueuePriority::Low, [weak = get_weak()]() {
                    if (const auto self = weak.get())
                    {
                        self->_Refresh();
                    }
                });
            }
            return;
        }
        // Agentmaster (UI_THREAD.md §20j item 4): KEPT in _boardSnapshot until the next refresh — the virtualized board
        // columns build a card a scroll brings near the viewport later from the same data its row was keyed on
        // (BoardColumnView::rowSnapshot indexes this vector), so `sessions` below IS the member.
        if (_registry)
        {
            _boardSnapshot = _registry->SnapshotLive();
        }
        else
        {
            _boardSnapshot.clear();
        }
        const std::vector<SessionInfo>& sessions = _boardSnapshot;
        _cardTimingBinds.clear(); // re-seeded by _MakeCard (the 30s tick rewrites these in place)
        _cardWarmShown.clear();
        _RebuildBoard(sessions);
        _SyncProgressTimer(); // Agentmaster: run the 1s countdown-bar drainer iff any Waiting-for-you bar is now tracked
        // Agentmaster (tags perf, 2026-10-10): a BOARD-ONLY refresh stops here. Its one caller is
        // NoteTagsChanged — a bookmark tag shows on the board's cards and header chips and nowhere below,
        // so the tree, the plan, the Summary tab and the two toolbar counts are left exactly as the last
        // full rebuild made them (their elements, scroll offsets and focus included).
        // The focus-restore step after this block still runs: it puts focus back on a rebuilt CARD, and
        // a tree row that held it was never torn down.
        if (!boardOnly)
        {
            _RebuildTree(sessions);
            _RebuildPlan(sessions);
            _RefreshSummaryTab(); // Agentmaster: refresh the Summary tab (cheap; no-op unless that tab is active)
            _UpdateReopenButton();
            _UpdateActivateAllButton(); // Agentmaster (eager-init): recount this window's dormant tabs -> label + show/hide
            // (The Keep Awake button needs nothing here: the app-wide hub repaints it through SetKeepAwakeShown.)
        }

        // Re-focus the same card/row if a tagged one held focus and still exists post-rebuild (it may
        // have moved columns on a state change, or be gone if archived — then we leave focus be). The
        // maps are layout-independent (filled during the rebuild), so this is reliable pre-layout.
        if (!refocusTag.empty() && refocusState != FocusState::Unfocused)
        {
            const auto& map = (refocusTag.front() == L'b') ? _boardCardsById : _treeRowsById;
            const auto it = map.find(refocusTag.substr(2));
            if (it != map.end() && it->second)
            {
                // A freshly-rebuilt card/row isn't focusable until it Loads (the same reason the
                // in-place rename box focuses in its Loaded). Try now; if it isn't ready yet, re-try
                // on Loaded. The handler captures only the state (the sender IS the element), so there
                // is no element<->handler cycle to leak the card.
                if (!it->second.Focus(refocusState))
                {
                    it->second.Loaded([refocusState](const IInspectable& s, const RoutedEventArgs&) {
                        if (const auto c = s.try_as<Control>())
                        {
                            c.Focus(refocusState);
                        }
                    });
                }
            }
        }

        // Agentmaster (UI_THREAD.md §12): the cost of this rebuild. _RefreshFromRegistryEvent makes the gap
        // before the next registry-driven rebuild twice this (RefreshPacing.h), and a rebuild of a second or
        // more is logged at most once a minute — a page that slows down as the fleet grows (or as something
        // leaks again) shows up in hooks.log with its size, instead of only as a window that stops answering.
        const auto costMs = static_cast<int64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - rebuildStart).count());
        _lastRefreshCostMs = costMs;
        const int64_t nowMs = static_cast<int64_t>(::GetTickCount64());
        if (::Agentmaster::ShouldLogSlowManagerRebuild(costMs, nowMs, _lastSlowRebuildLoggedMs))
        {
            _lastSlowRebuildLoggedMs = nowMs;
            ::Agentmaster::AppendStateLog(L"hooks.log",
                                          L"[manager] slow rebuild: " + std::to_wstring(costMs) + L" ms (live sessions=" + std::to_wstring(sessions.size()) +
                                              L", board cards=" + std::to_wstring(_boardCardsById.size()) +
                                              L", tree rows=" + std::to_wstring(_treeRowsById.size()) +
                                              L", external=" + std::to_wstring(_externalClaudes.size()) +
                                              L", board only=" + (boardOnly ? std::wstring{ L"yes" } : std::wstring{ L"no" }) +
                                              L"); registry-driven rebuilds now wait " + std::to_wstring(::Agentmaster::ManagerRefreshGapMs(costMs)) +
                                              L" ms between them (later slow rebuilds within a minute are not logged)\n");
        }
    }

    // Agentmaster (Waiting-for-you countdown bar): drain every tracked bar to its current fraction.
    // Cheap — sets ScaleX on a handful of ScaleTransforms (a render-transform write, no layout/rebuild).
    // Ticked ~1s by _progressTimer. A bar at 0 has expired (a read card decays to Idle on the scanner's
    // next tick, which rebuilds the board and drops the track); an unread one sits empty until read.
}
