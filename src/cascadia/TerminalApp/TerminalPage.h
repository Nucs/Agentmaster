// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.
// Modifications (c) 2026 Eli Belash (Agentmaster), licensed under AGPL-3.0-or-later. See LICENSE.

#pragma once

#include <ThrottledFunc.h>
#include <atomic>
#include <map> // Agentmaster: the side panel's cached tag-color map (_sidePanelTagColors)
#include <unordered_set>

#include "TerminalPage.g.h"
#include "Tab.h"
#include "AppKeyBindings.h"
#include "AppCommandlineArgs.h"
#include "RenameWindowRequestedArgs.g.h"
#include "RequestMoveContentArgs.g.h"
#include "LaunchPositionRequest.g.h"
#include "Toast.h"

#include "WindowsPackageManagerFactory.h"

#define DECLARE_ACTION_HANDLER(action) void _Handle##action(const IInspectable& sender, const Microsoft::Terminal::Settings::Model::ActionEventArgs& args);

namespace TerminalAppLocalTests
{
    class TabTests;
    class SettingsTests;
}

namespace Microsoft::Terminal::Core
{
    class ControlKeyStates;
}

namespace winrt::Microsoft::Terminal::Settings
{
    struct TerminalSettingsCreateResult;
}

// Agentmaster: the native session-management engine (plain C++; see
// src/cascadia/TerminalApp/AgentMaster/). The engine classes are forward-declared so
// TerminalPage can hold them by shared_ptr; SessionModels.h (value types) is included
// because restore passes a SessionInfo by value.
#include "AgentMaster/BackgroundWorkTypes.h" // Agentmaster (HOOKS.md "Background work at the error — continue in place", 2026-12-21): BackgroundWorkVerdict / LiveBackgroundTask — the automatic restart's track keeps the judge's verdict and the live work by value
#include "AgentMaster/BackgroundWorkWake.h" // Agentmaster (HOOKS.md "Background work a restart stopped — the wake"): StoppedBackgroundTask / BackgroundWakePlan — the wake's watch keeps the stopped work by value
#include "AgentMaster/DraftCarry.h" // Agentmaster (PENDING_INPUT.md §11): PasteJournalEntry / DraftFillPaste — the fork carry's by-value pump state
#include "AgentMaster/HeldTabRefs.h" // Agentmaster (PERSISTENCE.md §16): HeldTabRef — the saved tabs a restore could not bring back (by-value member)
#include "AgentMaster/InterruptedTurns.h" // Agentmaster (HOOKS.md "Interrupted turns"): RestartTurnChoice / ForkTurnChoice / the fork stop watch's pure decision (by-value members + parameters)
#include "AgentMaster/KeepAwake.h" // Agentmaster (AGENT_MANAGER.md "Keep Awake"): KeepAwakeMode — the menus' Keep awake rows' pick (a by-value parameter)
#include "AgentMaster/LaunchPresets.h" // Agentmaster (PRESETS, HARNESSES.md): LaunchArgs / CompiledClaudeLaunch — the launch seams' by-value snapshot + compile
#include "AgentMaster/LauncherRules.h" // Agentmaster (TAB_STRIP.md "The + button: the launcher"): LaunchShellChoice — the kind chip's shells (pure, std-only)
#include "AgentMaster/RemoteLaunch.h" // Agentmaster (MESSAGING.md §8.2): RemoteLaunchRequest — what the Telegram bot's launch sink asks this window to open
#include "AgentMaster/RestoreWake.h" // Agentmaster (PERSISTENCE.md §14): RestoreWakeWindowJob — the restore wake's per-window job (by-value member)
#include "AgentMaster/SessionModels.h"
#include "AgentMaster/SessionOpening.h" // Agentmaster (AI_TITLES.md §14): SessionOpening — the title and the first message a launch dialog gave, by value in the launch seams and the fork request
#include "AgentMaster/SessionStore.h" // Agentmaster (bookmark tags): GlobalTagInfo (by-value member — the Tag panel's cached universe)
#include "AgentMaster/SummaryPacing.h" // Agentmaster (UI_THREAD.md §20i item 6): SummaryView — the summary panels' view, in the page's summary-view members' signatures (pure, std-only)
#include "AgentMaster/TabTrail.h" // Agentmaster (TAB_TRAIL.md): TabTrailStop / TabTrailStopFacts — the tab trail's stops, in the page's trail members' signatures
#include "AgentMaster/TranscriptStore.h" // Agentmaster (Sessions page): SessionIndexEntry (by-value member)
#include "AgentMaster/WindowTabTools.h" // Agentmaster (SESSIONS.md §9.14): WindowToolRequest / WindowToolOutcome — the AI search's window and tab tools
#include "AgentLocalTooltip.h" // Agentmaster (LocalTooltip): the Sessions page's designated-area tooltip panel (by-value member)
#include "AgentAmbientAnimation.h" // Agentmaster (SESSIONS.md §9.1, SIDE_PANEL.md §2h): AgentWorkingIndicator — the AI strips' "the agent is running" motion (by-value members)
#include "AgentNotificationCards.h" // Agentmaster (NOTIFICATIONS.md §11): AgentNotificationCardData — the last card per session (by-value member)
#include "AgentMaster/NotificationSummarizer.h" // Agentmaster (NOTIFICATIONS.md §11.4): NotifySummaryRequest — the composed notification's summary request (by-value parameter)
#include "AgentMaster/StatusIconPicture.h" // Agentmaster (NOTIFICATIONS.md §11.3): StatusIconLook — the notification picture's look (by-value parameter)
#include <optional>
namespace Agentmaster
{
    class SessionRegistry;
    class HooksBridge;
    class Scheduler;
    class SessionScanner;
    class ProcessObserver;
    struct SessionSearchEvent; // Agentmaster: SessionSearchAgent.h — one event of the Sessions page's AI search (complete type included by TerminalPage.AgentSessionsAi.cpp)
    struct SessionSearchSnapshot; // Agentmaster: SessionSearchAgent.h — the AI search's conversation as a page shows it (same TU)
    struct TabDragBand; // Agentmaster: TabDragMath.h — the pointer-owned tab reorder gesture's band record (complete type included by the .cpp)
    enum class DockProbeMode : int; // Agentmaster: Engine.h — cross-window tab docking, what a drag asks a dock target (complete type included by the .cpp)
    struct DockProbeResult; // Agentmaster: Engine.h — cross-window tab docking, a dock target's answer (slot + numeric window id)
    class ProcessExitWait; // Agentmaster: ApiErrorRewind.h — handles on the claude.exe processes a resume must outlive (HOOKS.md "API-error turns"; complete type included by TerminalPage.AgentSessions.cpp)
    struct ApiErrorRewindPlan; // Agentmaster: ApiErrorRewind.h — the take-back plan the automatic restart after a lost connection judges (complete type included by TerminalPage.AgentTurns.cpp)
    struct ConnectionLostRestartFacts; // Agentmaster: ConnectionLostRestart.h — the registry facts of the automatic restart's gate (complete type included by TerminalPage.AgentTurns.cpp)
    struct BackgroundWorkJudgeOutcome; // Agentmaster: BackgroundWorkJudge.h — what the background-work judge found (2026-12-21; complete type included by TerminalPage.AgentTurns.cpp)
    struct DirColorIndex; // Agentmaster: Persistence.h — one snapshot of the folder colors; a parameter of the side panel's AI result model (complete type included by TerminalPage.AgentSidePanel.cpp)
    struct AiRetitleOnDisk; // Agentmaster (AI_TITLES.md §13): SessionTitler.h — what the Sessions page knows of a session the registry may not (a parameter of _RenameSessionAutomatically; complete in the TUs that build one)
    struct CorrelationRow; // Agentmaster: Activity.h — one row of the Fleet Observer's correlation table (a parameter of _ObserverProbeBindPass; complete in TerminalPage.AgentObserver.cpp)
    struct TabActivityRow; // Agentmaster: Activity.h — one tab's foreground activity (a parameter of _ObserverProbeBindPass and _ReconcileManagedCodex)
    namespace TabLanes
    {
        struct TabFacts; // Agentmaster (UI_THREAD.md §20e): TabLanes.h — a tab's terminal panes as the lanes judge them (the return type of _LaneLiveFacts; complete in TerminalPage.AgentLanes.cpp)
    }
    // Agentmaster (SIDE_PANEL.md §2l): SidePanelFilters.h — the kind of filter a row of the funnel's panel belongs to. An OPAQUE
    // declaration (its underlying type fixed, so the type is complete): the panel's row views store one, and only
    // TerminalPage.AgentSidePanel.cpp, which includes the header, names its values. Keeps the header's Persistence.h /
    // SessionFolderFilter.h chain out of every TU that includes TerminalPage.h.
    enum class SidePanelFacet : uint8_t;
    struct SidePanelFilterFacts; // Agentmaster (SIDE_PANEL.md §2l): SidePanelFilters.h — what the filters read of one session (the return type of _SidePanelFilterFactsOf; complete in TerminalPage.AgentSidePanel.cpp)
    struct SidePanelHistoryRow; // Agentmaster (SIDE_PANEL.md §2r): SidePanelHistory.h — one closed session of the "Closed" list (a parameter of _SidePanelClosedFilterFactsOf; complete in TerminalPage.AgentSidePanel.cpp)
    struct SidePanelFilterChip; // Agentmaster (SIDE_PANEL.md §2l): SidePanelFilters.h — one chip of the chips row (the parameter of _SidePanelToggleFilterChip; complete in TerminalPage.AgentSidePanel.cpp)
    struct SidePanelCardPick; // Agentmaster (SIDE_PANEL.md §2l "The card's Filter menu"): SidePanelFilters.h — one line of a card's Filter menu (the parameter of _SidePanelApplyCardFilterPick; complete in TerminalPage.AgentSidePanel.cpp)
    struct SidePanelStatsCounts; // Agentmaster (SIDE_PANEL.md §2s): SidePanelStats.h — what one card list update counts per state for the stats row (the parameter of _SidePanelUpdateFilterRow / _SidePanelUpdateStatsLine; complete in TerminalPage.AgentSidePanel.cpp)
    // Agentmaster (SIDE_PANEL.md §2l "The tab menu's Filter"): SidePanelFilters.h — which menu a Filter line sits in, a side
    // panel card's or a tab's (a by-value parameter of the Filter menu's members). OPAQUE like SidePanelFacet above: its
    // underlying type is fixed, so the type is complete; only TerminalPage.AgentSidePanel.cpp, which includes the header,
    // names its values. ⚠ The underlying type must stay the header's (uint8_t), or the two declarations disagree (C3433).
    enum class SidePanelFilterMenu : uint8_t;
    // Agentmaster (SIDE_PANEL.md §2w): SidePanelHistory.h — which sessions the card list holds, as the header's Closed button
    // steps through them (open · open and closed · only closed); and SidePanelHeader.h — one header button the ⋯ menu's strip
    // shows or hides. Both OPAQUE, for the same reason and with the same warning as the two above.
    enum class SidePanelClosedView : uint8_t;
    enum class SidePanelHeaderItem : uint8_t;
    // Agentmaster (SIDE_PANEL.md §2x): SidePanelTabCard.h — where the stand-in for the card of the tab on screen is drawn.
    // Opaque as well, with the same warning.
    enum class SidePanelTabCardPlace : uint8_t;
}

namespace winrt::TerminalApp::implementation
{
    struct TerminalSettingsCache;
    class AgentManagerContent; // Agentmaster: the Agent Manager PAGE's content (an IPaneContent, hosted directly in _tabContent — never in a tab); complete only in the TUs that include AgentManagerContent.h, which are the only ones that dereference _managerPage
    class AgentTabOverlay; // Agentmaster: the per-tab "link badge" overlay (TAB_OVERLAY.md)
    class AgentTranscriptOverlay; // Agentmaster: the window-level transcript reading view ("Show Transcript"); complete in the TUs that include AgentTranscriptOverlay.h (the ctor / dtor TUs + TerminalPage.AgentTranscript.cpp)
    class AgentOpeningFields; // Agentmaster (AI_TITLES.md §14): the MESSAGE and TITLE rows of the new-session card and the fork dialog; complete in the TUs that include AgentLaunchRows.h (the side panel's, the launch dialogs' and the engine's, whose destructor shuts them down)
    class AgentLaunchBar; // Agentmaster: the shared LAUNCH BAR (the Agent Manager's launch row) the side panel's "+" launcher card hosts; complete in the TUs that include AgentLaunchBar.h (TerminalPage.AgentSidePanel.cpp builds it, TerminalPage.AgentEngine.cpp's destructor shuts it down)
    struct AgentLaunchFolderChoice; // Agentmaster (SIDE_PANEL.md §2l): AgentLaunchBar.h — one row of the folder card's "folders of the sessions" section (the return type of _SidePanelFolderChoices; complete in TerminalPage.AgentSidePanel.cpp)
    class AgentStatusGlyph; // Agentmaster (SIDE_PANEL.md §2g): the tab strip's status icon built in code — every side-panel card's dot with the tab's 3 dots, flash ring and spark crown; complete only in TerminalPage.AgentSidePanel.cpp (the one TU that builds and drives it), held by AgentSidePanelCardView through a shared_ptr, which a TU may destroy without the complete type

    inline constexpr uint32_t DefaultRowsToScroll{ 3 };
    inline constexpr std::wstring_view TabletInputServiceKey{ L"TabletInputService" };

    enum StartupState : int
    {
        NotInitialized = 0,
        InStartup = 1,
        Initialized = 2
    };

    // Agentmaster (PRESSURE_POINTS.md item 5): what a window's SLICED restore still has to make - defined in
    // TerminalPage.AgentWindowRecord.cpp, shared by _RestoreWindowTabs, the startup batch's latch and the slices.
    struct RestoreSlices;

    enum ScrollDirection : int
    {
        ScrollUp = 0,
        ScrollDown = 1
    };

    enum class ConfirmCloseDialogKind
    {
        Pane,
        Tab,
        MultiplePanes,
        MultipleTabs,
        Window,
        CloseAll
    };

    struct RenameWindowRequestedArgs : RenameWindowRequestedArgsT<RenameWindowRequestedArgs>
    {
        WINRT_PROPERTY(winrt::hstring, ProposedName);

    public:
        RenameWindowRequestedArgs(const winrt::hstring& name) :
            _ProposedName{ name } {};
    };

    struct RequestMoveContentArgs : RequestMoveContentArgsT<RequestMoveContentArgs>
    {
        WINRT_PROPERTY(winrt::hstring, Window);
        WINRT_PROPERTY(winrt::hstring, Content);
        WINRT_PROPERTY(uint32_t, TabIndex);
        WINRT_PROPERTY(Windows::Foundation::IReference<Windows::Foundation::Point>, WindowPosition);

    public:
        RequestMoveContentArgs(const winrt::hstring window, const winrt::hstring content, uint32_t tabIndex) :
            _Window{ window },
            _Content{ content },
            _TabIndex{ tabIndex } {};
    };

    struct LaunchPositionRequest : LaunchPositionRequestT<LaunchPositionRequest>
    {
        LaunchPositionRequest() = default;

        til::property<winrt::Microsoft::Terminal::Settings::Model::LaunchPosition> Position;
        // Agentmaster (PERSISTENCE.md §21): the window's normal rectangle in screen pixels — empty (Width 0) until the window host
        // fills it, which the record's capture reads as "unknown" — and the DPI of its monitor (96 until filled).
        til::property<winrt::Windows::Foundation::Rect> NormalRect;
        til::property<uint32_t> NormalDpi{ 96u };
    };

    struct WinGetSearchParams
    {
        winrt::Microsoft::Management::Deployment::PackageMatchField Field;
        winrt::Microsoft::Management::Deployment::PackageFieldMatchOption MatchOption;
    };

    // Agentmaster (SIDE_PANEL.md §2c — the card list, updated IN PLACE): every value ONE side-panel card
    // shows, computed from its live session on each list update (SidePanelCardModelFor in
    // TerminalPage.AgentSidePanel.cpp). TerminalPage::_SidePanelApplyCardModel compares a new model with
    // the one the card shows now and writes only the elements whose value changed — so a registry change
    // that moved one session's state costs that card's dot, label and border, not a rebuild of the list.
    // Plain values only (strings, flags, packed 0xAARRGGBB colors): comparable with ==, no XAML.
    struct AgentSidePanelCardModel
    {
        std::wstring title; // the band's text: the session title, else its id
        std::wstring bandHex; // the band color (ResolveSessionColorHex; "" = the neutral #3A3A3A band — Remove colors)
        bool darkInk{ false }; // the band is light enough for dark title ink (also the "+N" tag count's ink)
        ::Agentmaster::SessionState state{ ::Agentmaster::SessionState::Idle }; // the dot, the label, the border color
        bool codex{ false }; // the teal `codex` pill (a managed Codex session)
        // The STATUS ICON's three indicators — the tab header's, on the card's dot (SIDE_PANEL.md §2g, AgentStatusGlyph):
        bool pending{ false }; // an unsent draft: the 3 dots in the band under the dot
        bool pendingAnimated{ false }; // the dots pulse (a started/external session, Windows animations on) rather than stand still
        uint32_t pendingArgb{ 0 }; // the dots' color, 0xAARRGGBB (PendingDotsColorFor over the card body: the light half of the configured pair; 0 without a draft)
        bool flashRing{ false }; // the session is UNREAD — its tab's red ring flashes (the process-wide unread census, CurrentUnreadSessionIds): the same ring blinks around the card's dot
        bool cacheWarm{ false }; // the spark crown: ServerCacheStillWarm holds (at rest, last real API turn younger than the cache's lifetime)
        uint32_t cacheWarmArgb{ 0 }; // the crown's fire color, 0xAARRGGBB (CacheWarmSparkColorFor over the card body; 0 when cold)
        bool animationsEnabled{ true }; // Windows' "Animation effects" at this update: a change re-decides the icon's motions (the crown's has no other model field that would move)
        std::wstring timing; // the "created 4d1h, active 2m4s ago" line (FormatSessionTiming; "" = no timing text yet)
        std::wstring dirLine; // "<leaf>[ / <branch>]"
        // SIDE_PANEL.md §2l "By Queue" (the user's pick of 2026-12-25, "A mark and a number"): the QUEUE MARK at the right end of the
        // folder line — "✕ failed" when the last prompt did not arrive, then the sign and the number of what waits. Never the
        // prompts' words: resting on the mark reads them fresh (_SidePanelRefreshQueueTip). Plain values, the twin of
        // AgentMaster/SidePanelQueue.h's SidePanelQueueMark (that header stays out of this one: every TerminalApp unit includes it).
        bool queueFailed{ false }; // "✕ failed", in red
        uint32_t queueWaiting{ 0 }; // how many prompts wait; 0 = no number (and with !queueFailed, no mark at all)
        bool queueOnHold{ false }; // the number's sign: ⏸ in amber (nothing sends it), else ⏳ (it goes by itself)
        std::vector<std::wstring> tags; // the bookmark tags, in the order they were added
        std::vector<uint32_t> tagArgb; // each tag's resolved display color (ResolveTagDisplayColor), 0xAARRGGBB, parallel to `tags`
        bool pinned{ false }; // SIDE_PANEL.md §2j: the card is pinned to the top (SessionInfo::sidePanelPinnedAtUnixMs > 0) — the band's pushpin, in the title's ink, right of the tag strip. The ORDER of the pins is the row order's business (_SidePanelRebuildCards), not the card's
        bool titleWriting{ false }; // AI_TITLES.md §13: the AI is writing the session a new title now (Rename Automatically, Telegram's /retitle — ::Agentmaster::AiRetitlesInProgress): the card's title pulses until it is in
        bool hasNote{ false }; // SESSION_NOTES.md §4c: the session has a note — the band's NOTE GLYPH, left of the tag ribbons; resting on it opens the session's full rich card beside the panel. The note's text is never in the model (the card shows only the mark; the hover card reads the note fresh)
        std::wstring tipTitle; // the card tooltip's title (the raw session title)
        std::wstring tipText; // the card tooltip's text (full dir, branch, every tag, the gestures)
        // SIDE_PANEL.md §2r — the header's "Sess" toggle lists the CLOSED sessions below the open cards. A closed row's card is the
        // session card with this set: its label reads "closed" (gray, the AI view's closed color), its dot and ring are that gray,
        // the whole card is DIMMED (the user's pick), and its gestures are a closed session's (click = summary peek or the
        // transcript, double-click = resume here, right-click = the closed-session menu) — the card's handlers read this flag
        // at event time, so a card whose session opened or closed since acts on what it SHOWS.
        bool closed{ false };
        // SIDE_PANEL.md §2r: the DIVIDER band's words over this card ("CLOSED · 1,284") — set on the first closed row only, ""
        // on every other card. A card wearing it is the band's height taller than the stride; the virtual list's geometry
        // counts the band once (SidePanelHistory.h: SidePanelUniformOffset / SidePanelSpacersWithHeader).
        std::wstring header;
    };

    // Agentmaster (SIDE_PANEL.md §2r): what a closed session's gestures need, read at the gesture from the "Sess" history's
    // result (TerminalPage::_SidePanelHistoryFactsOf) or the AI view's result card: where a resume or a fork launches, the
    // title it pins, whether a fork may derive its name from that title, and whether the registry has a record (a click can
    // then peek the summary; a session never opened in Agentmaster opens its transcript instead). Plain values only.
    struct AgentSidePanelClosedFacts
    {
        std::wstring dir; // the launch folder ("" = not known yet: a resume has nowhere to launch, so the transcript shows instead)
        std::wstring title; // the title a resume pins ("" = the seam derives one)
        bool hasMessages{ false }; // prompted at least once (a fork derives " (fork)" from the title; else the fork seam names it)
        bool known{ false }; // the registry has a record of it
    };

    // Agentmaster (SIDE_PANEL.md §2r): the "Sess" history's state — the query generations, the latest result, how many of its
    // rows the list holds, the content search's hits, the hover panel's elements and timers. Defined (and only ever completed)
    // in TerminalPage.AgentSidePanel.cpp, so its SidePanelHistory.h / SessionSearch.h types stay out of every unit that
    // includes this header; TerminalPage holds it through a shared_ptr, which any unit may destroy without the complete type.
    struct AgentSidePanelHistoryState;
    // Agentmaster (SIDE_PANEL.md §2r): one history query's inputs, captured on the UI thread and handed to the worker (complete
    // in TerminalPage.AgentSidePanel.cpp).
    struct AgentSidePanelHistoryQueryInputs;
    // Agentmaster (SIDE_PANEL.md §2r): one history query's result — the closed sessions the text passes, the listed ones in
    // the list's order with their card models, the open sessions the extra scopes matched (complete in
    // TerminalPage.AgentSidePanel.cpp; shared immutably between the worker that built it and the UI thread).
    struct AgentSidePanelHistoryResult;
    // Agentmaster (SIDE_PANEL.md §2x): the card of the TAB ON SCREEN — whose it is, the stand-in drawn for it while its own card
    // is out of view or hidden by a filter, and the one scroll and the one light a tab change brings. Completed in
    // TerminalPage.AgentSidePanel.cpp and held through a shared_ptr, like the history's state above.
    struct AgentSidePanelTabCard;

    // Agentmaster (SIDE_PANEL.md §2c): ONE side-panel card — the elements an in-place update writes to, and
    // the model they show right now. Created by TerminalPage::_SidePanelCreateCardView when its row is
    // REALIZED (SIDE_PANEL.md §2f: only the rows near the viewport have cards) and kept until the row leaves
    // the realized range or the list; an update never rebuilds a card, it adds or drops only the optional
    // parts (the codex pill, the timing text, the tag strip) whose presence changed. The status icon's
    // indicators (the 3 dots, the flash ring, the spark crown — SIDE_PANEL.md §2g) are never added or
    // dropped: the glyph holds them all and an update only shows or hides them.
    // ⚠ The ROUNDED shapes are CHILDLESS (UI_THREAD.md §10h / §14): XAML gives an element with a non-zero
    // CornerRadius AND children its own composition node, and every frame of the window walks every node.
    // So the card's rounded background + border (`cardBack`) and the band's rounded color (`band`) are
    // childless Borders drawn BEHIND the content, which sits beside them in a plain Grid cell. Never give
    // either of them a child, and never put a CornerRadius on `card` or `bandArea`.
    struct AgentSidePanelCardView
    {
        winrt::Windows::UI::Xaml::Controls::Grid card{ nullptr }; // the card's root (the list's child; every handler + both tooltips live on it): [cardBack][body] in one cell, no corner radius
        winrt::Windows::UI::Xaml::Controls::Border cardBack{ nullptr }; // CHILDLESS: the card's rounded #333 background + its constant 1px border (selection / hover recolor it)
        winrt::Windows::UI::Xaml::Controls::Grid bandArea{ nullptr }; // the title row: [band][title | bandGrid] in one cell, no corner radius
        winrt::Windows::UI::Xaml::Controls::Border band{ nullptr }; // CHILDLESS: the colored title band (rounded top corners), drawn behind the title
        winrt::Windows::UI::Xaml::Controls::TextBlock title{ nullptr }; // the title (bandArea's second child while untagged — the band padding as its margin — or bandGrid's column 0 while tagged)
        // AI_TITLES.md §13: the title's pulse while model.titleWriting holds (AgentSetTitlePulse); null at rest, so a card whose
        // title stands still — nearly every one — holds nothing for it. Stopped BEFORE the card leaves its list, like the glyph.
        std::shared_ptr<AgentTitlePulse> titlePulse;
        winrt::Windows::UI::Xaml::Controls::Grid bandGrid{ nullptr }; // [ title * ][ tag strip Auto ][ pushpin Auto ] while the session is tagged OR pinned (bandArea's second child, the band padding as its margin); null while neither — the band is then the title alone
        winrt::Windows::UI::Xaml::Controls::StackPanel tagStrip{ nullptr }; // the ribbons in the band's top-right corner (bandGrid's column 1); null untagged
        winrt::Windows::UI::Xaml::Controls::FontIcon pinIcon{ nullptr }; // SIDE_PANEL.md §2j: the PIN TO TOP pushpin at the band's right end (bandGrid's column 3, right of the ribbons), in the title's ink; not hit-testable (a press selects the card, the card's tip covers it); null unpinned
        // SESSION_NOTES.md §4c: the NOTE GLYPH in the band (bandGrid's column 1, left of the tag ribbons): a transparent,
        // hit-testable Border (so the whole glyph box takes the hover, not only its ink) holding the QuickNote FontIcon in the
        // title's ink. Its hover opens the session's full rich card beside the panel (_OnSidePanelNoteGlyphHoverBegin), and it
        // keeps the card's own tip quiet while hovered (the ribbons' recipe). Childful but with NO corner radius, so it adds no
        // composition node (SIDE_PANEL.md §2f). null while the session has no note.
        winrt::Windows::UI::Xaml::Controls::Border noteGlyph{ nullptr };
        // SIDE_PANEL.md §2r: the DIVIDER band over the first closed card ("CLOSED · 1,284" and a rule) — a not-hit-testable Grid
        // in the card's row 0 while model.header is set (the card's root Grid then has two rows: [band][background + body]);
        // null on every other card. Plain, NO corner radius (no composition node). Added and dropped by
        // _SidePanelApplyCardModel as the first closed row moves.
        winrt::Windows::UI::Xaml::Controls::Grid headerBand{ nullptr };
        winrt::Windows::UI::Xaml::Controls::TextBlock headerText{ nullptr }; // the band's words (headerBand's first child)
        // The state line: a 2-column Grid, [ stateRow Auto ][ timing * ]. The timing sits in the STAR column, not in the
        // row's StackPanel, because a horizontal StackPanel offers its children unlimited width: there the "created 4d1h,
        // active 2m4s ago" line (twice the length of the old "-7h5m/7h6m/2m4s") was cut off mid-letter at the card's edge on
        // a narrow panel. In the star column it gets the width that is left and ends in "…" instead.
        winrt::Windows::UI::Xaml::Controls::Grid stateLine{ nullptr };
        winrt::Windows::UI::Xaml::Controls::StackPanel stateRow{ nullptr }; // [status icon][label][codex pill?] — the state line's Auto column
        // The STATUS ICON (SIDE_PANEL.md §2g): the tab header's 18 x 22 icon — the 10 DIP dot with its black stroke, the
        // unsent-draft 3 dots in the band under it, the unread flash ring behind it, the cache-warm glow + embers around
        // it — with the tab's composition motions. Its root is the state row's first child. Created with the card,
        // shut down (Shutdown) BEFORE the card leaves the list (an update's Remove, a reset), so its motions stop and
        // the flash ring gives back its hold on the UI thread's shared blink clock. Never null on a built card.
        std::shared_ptr<AgentStatusGlyph> glyph;
        winrt::Windows::UI::Xaml::Controls::TextBlock stateText{ nullptr };
        winrt::Windows::UI::Xaml::Controls::TextBlock codexPill{ nullptr }; // null unless a Codex session
        winrt::Windows::UI::Xaml::Controls::TextBlock timing{ nullptr }; // the state line's star column; null until the session has a creation time
        // The folder line's row: [ dirLine * ][ queueMark Auto ]. Every card has the Grid (one element on the few dozen realized
        // cards), so a mark that comes or goes moves nothing: the folder's words give it room and end in "…".
        winrt::Windows::UI::Xaml::Controls::Grid dirRow{ nullptr };
        winrt::Windows::UI::Xaml::Controls::TextBlock dirLine{ nullptr };
        // The QUEUE MARK (dirRow's column 1; SIDE_PANEL.md §2l "By Queue"): one TextBlock whose runs are the signs, the word and the
        // number, each in its own font and color. Hit-testable: its tooltip lists the prompts, and it keeps the card's own tip
        // quiet meanwhile (the tag strip's "+N" recipe); a press on it still selects the card. Null while the session has nothing
        // queued and no failed prompt — nearly every card.
        winrt::Windows::UI::Xaml::Controls::TextBlock queueMark{ nullptr };
        AgentSidePanelCardModel model; // what the elements show now — the left side of every comparison
        bool hovered{ false }; // the pointer is over the card: kept so a state change repaints the hover ring in the new color
        // The card's RICH SESSION TOOLTIP host (SIDE_PANEL.md §2d) — the SAME lifecycle a tab header runs
        // (AgentSessionToolTipHost: one framework-managed ToolTip on `card`, closed-only Content swaps, the
        // Loaded re-attach, the lazy hover build, the wheel scroll), placed beside the side panel. Created the
        // first time the panel's summary area is hidden ("Sum" off) while this card exists; null before that.
        // Cleared (detached) when the summary comes back, and shut down before the card leaves the list — a
        // ToolTip still attached to a dropped element is the islands leak class AgentTipHelpers.h describes.
        std::shared_ptr<AgentSessionToolTipHost> tipHost;
        // SIDE_PANEL.md §2x: this card is the STAND-IN for the card of the tab on screen, not a card of the list. A session can
        // have both at once, so everything kept under a card's session id asks which of the two is meant: the lookups
        // (_SidePanelCardViewOf), the rich tooltip's surface key, the automation ids. Set once, before the handlers are wired.
        bool tabCard{ false };
        // The room its arrow takes at the right end of the title band, DIPs: part of the margin of whatever the band shows
        // (SidePanelBandMargin), so a long title, the tags and the pushpin end before the arrow. 0 on every list card.
        double bandEndInset{ 0.0 };
    };

    // Agentmaster (SIDE_PANEL.md §2h — the side panel's AI SEARCH): ONE card of the model's list — the side panel's own card
    // (the skeleton _SidePanelBuildCardSkeleton builds for the session cards: the folder-color band with the title and the tag
    // ribbons, the status icon and its label, the timing line, the folder line) with the model's WHY under it, and what the
    // card's click, double-click and right-click need to act on a session that may have no tab and no registry record.
    // Rebuilt whenever the model shows a new list (a handful of cards, never the fleet), and patched in place by the periodic
    // tick and the registry drain (a listed session that opens, closes or changes state). Before a card leaves the list its
    // status icon is shut down (AgentStatusGlyph::Shutdown — its motions stop and its flash ring gives back the shared blink
    // clock), exactly as a session card's is.
    // ⚠ The skeleton's rounded shapes are CHILDLESS (see AgentSidePanelCardView): never give `base.cardBack` or `base.band` a
    // child; the why line sits in the card's body, beside them.
    struct AgentSidePanelAiResultView
    {
        AgentSidePanelCardView base; // the side panel card skeleton and the model it shows (base.tipHost stays null: a result card's tip is the floating one)
        winrt::Windows::UI::Xaml::Controls::Grid whyRow{ nullptr }; // [ bar ][ why * ] under the folder line; null when the card carries no why (a search's preview, or the model gave none)
        winrt::Windows::UI::Xaml::Controls::TextBlock why{ nullptr }; // the model's evidence for this session, WHOLE: wrapped over as many lines as it needs, never trimmed (the user's rule of 2026-11-05; the tip repeats it)
        std::wstring whyText; // what `why` shows ("" = no why row)
        bool open{ false }; // the session has a live tab somewhere (the registry's live flag): a double-click jumps to it, a right-click is the shared session menu
        bool shownOpen{ false }; // what the card's state line shows now (the live state, or "closed"): an in-place refresh rewrites the line only when this or the state moved
        bool known{ false }; // the registry has a record (live or closed): a click can bind the summary area to it; false = a click opens the transcript reading view
        std::wstring dir; // the session's working directory (the cwd a resume or a fork launches in); "" while its data is still being read from disk
        std::wstring title; // the title a resume pins / a fork derives its name from; "" while unknown
        bool hasMessages{ false }; // the session was prompted at least once (a never-prompted fork source lets the fork seam derive a name)
    };

    // Agentmaster (SIDE_PANEL.md §2l — the side panel's FILTERS): what one row of the funnel button's panel stands for, and the
    // two texts a pick rewrites in place (its check and its count). The panel is rebuilt at every open from the live fleet
    // (_SidePanelFillFilterPanel); a pick inside it changes the record and only REWRITES these texts on every row
    // (_SidePanelRefreshFilterPanel), so the row under the pointer — and the keyboard focus on it — stays where it is.
    struct AgentSidePanelFilterRowView
    {
        // What the row does when it is clicked (one row kind per panel line):
        enum class Kind : uint8_t
        {
            ByFolder, // "By Folder…": close the panel, open the "+" card in folder-pick mode (the user's "the picker of +")
            Section, // a section header ("By State", "By Tag", "Active within"): expand / fold its rows
            State, // one value of By State: a session state, or its last row, Closed tabs (stateBit tells which)
            Queued, // By Queue's how many: Queued itself, or one number under it (stateBit: kSidePanelSomeQueuedBits, or the number's bit)
            QueueState, // By Queue's how it goes: one status (stateBit: its SidePanelQueueStateChoice bit)
            Tag, // one tag of By Tag (tag)
            Untagged, // By Tag's "Untagged"
            Flag, // one of the four flags (facet: Draft / Unread / Pinned / Favorite)
            Active, // one window of Active within (minutes; 0 = any time)
            Clear, // "Clear all filters"
        };
        Kind kind{ Kind::Clear };
        // Section / Flag rows: which facet (State / Queued / Tag / Active for a section; Draft / Unread / Pinned / Favorite for a flag).
        // Value-initialized ({} = the enum's first value): the enum is only declared here, its values live in SidePanelFilters.h.
        ::Agentmaster::SidePanelFacet facet{};
        // State rows: the SidePanelStateChoice bit; kSidePanelClosedStateBit for Closed tabs. Queued / QueueState rows: their own
        // masks' bits (SidePanelQueue.h). ⚠ The three masks share their low bits: read this only together with `kind`.
        uint32_t stateBit{ 0 };
        std::wstring tag; // Tag rows: the tag's display name
        uint32_t minutes{ 0 }; // Active rows: the window (0 = any time)
        winrt::Windows::UI::Xaml::Controls::Button button{ nullptr }; // the row itself (a transparent, full-width Button)
        winrt::Windows::UI::Xaml::Controls::TextBlock check{ nullptr }; // the check column: "✓" / "⊘" / "" (a radio row: "●" / "⊘" / "○"; a section: "›" / "⌄"); null for By Folder… and Clear
        winrt::Windows::UI::Xaml::Controls::TextBlock count{ nullptr }; // the count column ("3"): how many sessions would be listed with this pick added; a section's: what is picked in it; null when the row has none
        // The row's words: drawn in the NOT color while the row's value is left out (⊘), else in the row's own ink. Null for a
        // row whose words never change color (By Folder…, a section, Clear).
        winrt::Windows::UI::Xaml::Controls::TextBlock label{ nullptr };
        // The row's ⊘ (SIDE_PANEL.md §2l "NOT: leave out" — the user's pick "⊘ beside each row", 2026-12-05): leave the row's
        // value out of the list, or bring it back (_SidePanelOnFilterRowNot). A Button inside the row's Button: its click is
        // its own. Dim at rest, bright while the pointer is over the row, lit (the NOT fill) while the value is left out.
        // Null for By Folder…, a section, "Any time" and Clear (none has a value to leave out).
        winrt::Windows::UI::Xaml::Controls::Button notButton{ nullptr };
        bool leftOutShown{ false }; // as painted: the row's NOT look (its ⊘ lit, its words and check in the NOT colors) — the refresh repaints only a change
        bool hot{ false }; // the pointer is over the row: its ⊘ is shown bright (the row's own pointer handlers set it)
    };

    // Agentmaster (SIDE_PANEL.md §2l): the counts the funnel's panel shows, for the sessions of the panel's SCOPE (LOCAL / GLOBAL)
    // that pass the typed text. Each facet's counts apply every OTHER facet as it is set ("how many would be listed if this were
    // picked too"), the classic faceted search, so a count never promises cards another filter already hides.
    struct AgentSidePanelFilterCensus
    {
        size_t inScope{ 0 }; // the sessions of the scope (before any filter, the typed text included)
        size_t listed{ 0 }; // those every facet passes: what the card list shows
        uint32_t states[6]{}; // per kSidePanelStateChoices entry (same order): OPEN sessions alone (a closed one is in Closed, below)
        // By State's Closed tabs row (SIDE_PANEL.md §2l "Closed tabs"): the closed sessions its ✓ would list. 0 while the
        // header's Closed toggle is off — the filter alone never brings one, so the count promises none.
        size_t closed{ 0 };
        // By Queue (SIDE_PANEL.md §2l "By Queue"), open and closed sessions together. The sizes are the two tables' (SidePanelQueue.h;
        // _SidePanelFilterCensus asserts it: that header stays out of this one).
        size_t queued[4]{}; // per kSidePanelQueuedChoices entry; the Queued row's count is the sum of all but the first
        size_t queueStates[5]{}; // per kSidePanelQueueStateChoices entry; a session counts in each status it is in
        std::vector<std::pair<std::wstring, size_t>> tags; // every tag a counted session carries, or one picked: (display name, count), most carried first
        size_t untagged{ 0 }; // sessions carrying no tag
        size_t draft{ 0 }; // the four flags
        size_t unread{ 0 };
        size_t pinned{ 0 };
        size_t favorite{ 0 };
        size_t active[5]{}; // index 0 = any time, then per kSidePanelActiveChoices entry
    };

    // Agentmaster (SIDE_PANEL.md §2s — the user's request of 2026-11-26, "a whole row dedicated to stats … each o is a circle
    // colored like in the card's status, colored by the status and numbered how many"): ONE circle of the STATS ROW under the
    // filter box — a state's, the closed sessions' (the tab's half-filled dot: By State's Closed, SIDE_PANEL.md §2l "Closed
    // tabs"), or the queue's (the app's ⏳: By Queue's Queued, §2l "By Queue"). A click toggles its value in the filter, a
    // right-click leaves it out, on every circle alike. The row holds one cell per place (AgentMaster/SidePanelStats.h: the six
    // states in the board's order, then closed, then the queue), built ONCE with the panel
    // and edited IN PLACE by every list update — shown or collapsed, its number, its ring,
    // its dimming, its texts — never made or dropped per update: the list updates up to twice a second while the fleet
    // changes, and an element with handlers that enters or leaves the tree walks XAML's process-wide event table
    // (UI_THREAD.md §15). The written values below are the left side of every comparison, so an update that changed nothing
    // writes nothing.
    // ⚠ The ROUNDED shape is CHILDLESS (UI_THREAD.md §10h): `back` and the hover tint are Borders with no child drawn BEHIND the
    // dot and the number, which sit beside them in the cell's one Grid cell; never give either a child, and never put a
    // CornerRadius on `cell` or `body`.
    struct AgentSidePanelStatsCellView
    {
        winrt::Windows::UI::Xaml::Controls::Grid cell{ nullptr }; // the stats line's child: [back][hover tint][body] in one cell; Collapsed while the circle is not shown
        winrt::Windows::UI::Xaml::Controls::Border back{ nullptr }; // CHILDLESS, rounded: the pick's ring (bright = applied, faint = paused / chip off) and its fill; transparent while not picked
        winrt::Windows::UI::Xaml::Controls::Button body{ nullptr }; // the circle's flat, square, transparent button: the click toggles its value in the filter; it carries the id, the name, the tooltip and the status
        winrt::Windows::UI::Xaml::Controls::TextBlock number{ nullptr }; // the count beside the dot
        // The ⊘ before the number while the value is LEFT OUT (SIDE_PANEL.md §2l "NOT: leave out": a right-click on the circle),
        // in the NOT color; collapsed otherwise.
        winrt::Windows::UI::Xaml::Controls::TextBlock notMark{ nullptr };
        bool closed{ false }; // the closed sessions' circle (its dot is the half-filled one)
        bool queued{ false }; // the queue's circle (a ⏳ in place of a dot): its clicks toggle By Queue's numbers, never `stateBit`
        uint32_t stateBit{ 0 }; // the circle's By State bit: what its click and its right-click toggle (the queue's circle: By Queue's Queued bits)
        bool shown{ false }; // as written: Visible
        size_t count{ SIZE_MAX }; // as written; SIZE_MAX = never written yet
        uint8_t pick{ 0xFF }; // as written: the SidePanelStatsPick value; 0xFF = never written yet
        bool dimmed{ false }; // as written: the cell at the dimmed opacity
        std::wstring tip; // as written: the tooltip (also the button's help text)
    };

    // Agentmaster (SIDE_PANEL.md §2l "The By Folder submenu" — the user's request of 2026-11-10: "keep By Folder AS IS,
    // clickable, but when hovered have a submenu with / Pick / --- / <each line is an item we picked, repicking moves to
    // top>"): one row of the submenu the panel's "By Folder…" row opens on hover. The rows are built at every open from the
    // pick history (one list for the app, filter-folders.json) and this window's record; a click rewrites the checks and
    // counts IN PLACE (_SidePanelRefreshFolderMenu), so the lines keep their place while the submenu is open — the user's
    // "repicking moves to top" reorders the list at the NEXT open. The folder facts mirror AgentMaster/SidePanelFilters.h's
    // SidePanelFolderMenuLine (that header stays out of this one: TerminalPage.h is included by every TerminalApp unit).
    struct AgentSidePanelFolderMenuRowView
    {
        // What the row does when clicked.
        enum class Kind : uint8_t
        {
            Pick, // "Pick…": what By Folder…'s own click does — the panel gives way to the "+" card in folder-pick mode
            Folder, // a folder line: toggles that folder in this window's record (✓ = it filters now); the submenu stays open
        };
        Kind kind{ Kind::Folder };
        std::wstring path; // Folder rows: the folder (the record's spelling while checked, else the history's)
        std::wstring key; // Folder rows: NormDirKey(path) — what the record, the history and the census match it by
        bool includeSubfolders{ true }; // Folder rows: the choice the line shows and a click adds (the window's own while checked)
        bool checked{ false }; // Folder rows: the window's record filters by this folder now
        // Folder rows: the window's record LEAVES THIS FOLDER OUT now (⊘ By Folder — SIDE_PANEL.md §2l "NOT: leave out"); never
        // together with `checked`. The check column shows ⊘ and the row's ⊘ button is lit.
        bool negated{ false };
        winrt::Windows::UI::Xaml::Controls::Button button{ nullptr }; // the row itself (a transparent, full-width Button)
        winrt::Windows::UI::Xaml::Controls::TextBlock check{ nullptr }; // Folder rows: "✓" / "⊘" / ""; null for Pick…
        winrt::Windows::UI::Xaml::Controls::TextBlock label{ nullptr }; // Folder rows: the leaf ("(exactly)" without subfolders) and the dim path, as two runs — rewritten only when the line's choice or spelling moves
        winrt::Windows::UI::Xaml::Controls::TextBlock count{ nullptr }; // Folder rows: how many sessions this folder alone would list, every other filter as it is; null for Pick…
        // Folder rows: the line's ⊘ — leave this folder out of the list, or bring it back (_SidePanelOnFolderMenuNot); null for
        // Pick…. A Button inside the row's Button: its click is its own (the row's toggle does not fire).
        winrt::Windows::UI::Xaml::Controls::Button notButton{ nullptr };
        bool hot{ false }; // Folder rows: the pointer is over the line (its ⊘ shown bright; the line's own pointer handlers set it)
    };

    struct TerminalPage : TerminalPageT<TerminalPage>
    {
    public:
        TerminalPage(TerminalApp::WindowProperties properties, const TerminalApp::ContentManager& manager);
        ~TerminalPage(); // Agentmaster: detach this window's adoption handler from the shared engine (M9)

        // This implements shobjidl's IInitializeWithWindow, but due to a XAML Compiler bug we cannot
        // put it in our inheritance graph. https://github.com/microsoft/microsoft-ui-xaml/issues/3331
        STDMETHODIMP Initialize(HWND hwnd);

        void SetSettings(Microsoft::Terminal::Settings::Model::CascadiaSettings settings, bool needRefreshUI);
        // Agentmaster: lightweight apply for a keyboard-layout change — re-resolve keybindings
        // only, without the per-pane settings reapply that froze the window on a language switch.
        void RefreshKeybindings(Microsoft::Terminal::Settings::Model::CascadiaSettings settings);

        void Create();
        Windows::UI::Xaml::Automation::Peers::AutomationPeer OnCreateAutomationPeer();

        bool ShouldImmediatelyHandoffToElevated(const Microsoft::Terminal::Settings::Model::CascadiaSettings& settings) const;
        void HandoffToElevated(const Microsoft::Terminal::Settings::Model::CascadiaSettings& settings);

        hstring Title();

        void TitlebarClicked();
        void WindowVisibilityChanged(const bool showOrHide);

        float CalcSnappedDimension(const bool widthOrHeight, const float dimension) const;

        winrt::hstring ApplicationDisplayName();
        winrt::hstring ApplicationVersion();

        CommandPalette LoadCommandPalette();
        SuggestionsControl LoadSuggestionsUI();

        safe_void_coroutine RequestQuit();
        safe_void_coroutine CloseWindow();
        void PersistState();
        std::vector<IPaneContent> Panes() const;

        void ToggleFocusMode();
        void ToggleFullscreen();
        void ToggleAlwaysOnTop();
        bool FocusMode() const;
        bool Fullscreen() const;
        bool AlwaysOnTop() const;
        bool ShowTabsFullscreen() const;
        void SetShowTabsFullscreen(bool newShowTabsFullscreen);
        void SetFullscreen(bool);
        void SetFocusMode(const bool inFocusMode);
        void Maximized(bool newMaximized);
        void RequestSetMaximized(bool newMaximized);

        void SetStartupActions(std::vector<Microsoft::Terminal::Settings::Model::ActionAndArgs> actions);
        void SetStartupConnection(winrt::Microsoft::Terminal::TerminalConnection::ITerminalConnection connection);
        void SetAgentmasterWindowId(winrt::hstring windowId); // Agentmaster (M10): the Emperor-assigned restore-record id (multi-window reopen)
        void SetAgentmasterContentWindow(bool isContentWindow); // Agentmaster: this window hosts MOVED content (tab tear-out / cross-window move) — mint a fresh record, never adopt a leftover one

        static std::vector<Microsoft::Terminal::Settings::Model::ActionAndArgs> ConvertExecuteCommandlineToActions(const Microsoft::Terminal::Settings::Model::ExecuteCommandlineArgs& args);

        winrt::TerminalApp::IDialogPresenter DialogPresenter() const;
        void DialogPresenter(winrt::TerminalApp::IDialogPresenter dialogPresenter);

        winrt::TerminalApp::TaskbarState TaskbarState() const;
        uint32_t TaskbarUnreadCount() const noexcept; // Agentmaster (taskbar unread badge, NOTIFICATIONS.md section 8): the PROCESS-WIDE unread-session count to paint on this window's taskbar button, already gated by AppSettings::taskbarUnreadBadge (0 = no badge); re-read by the AppHost on every TaskbarUnreadCountChanged
        uint32_t TaskbarUnreadFrameArgb() const noexcept; // Agentmaster (taskbar preview frame, NOTIFICATIONS.md section 9): THIS window's preview-frame color (0xAARRGGBB, the flash-ring color with its alpha raised to at least 50%) while any of its tabs is unread and AppSettings::taskbarUnreadThumbnailFrame is on; 0 = no frame. Re-read by the AppHost on every TaskbarUnreadFrameChanged
        bool TabRowAutoHide() const noexcept; // Agentmaster (TAB_STRIP.md "Auto-hiding the tab row"): THIS window auto-hides its title bar — AppSettings::autoHideTabRow, when tabs are in the title bar (showTabsInTitlebar). Cached by _ApplyTabRowAutoHide; re-read by the AppHost on every TabRowAutoHideChanged
        bool TabRowAutoHideHold() const noexcept; // Agentmaster (TAB_STRIP.md "Auto-hiding the tab row"): the auto-hidden row is held out — this window shows its Agent Manager page (the user's pick, "Stay out on the Manager page"). Only with TabRowAutoHide(); re-read on every TabRowAutoHideChanged
        uint32_t TabRowPeekMs() const noexcept; // Agentmaster (TAB_STRIP.md "Auto-hiding the tab row"): the last peek's length, ms (TabRowAutoHide.h kTabRowPeekMs for a keyboard tab switch); re-read on every TabRowPeekRequested
        bool TabRowPeekInstant() const noexcept; // Agentmaster (TAB_STRIP.md "Auto-hiding the tab row"): the last peek places the row at once, no slide (the launcher measures + right after); re-read on every TabRowPeekRequested
        double TabRowNoRevealLeftDip() const noexcept; // Agentmaster (TAB_STRIP.md "Never from above the open side panel"): how many DIPs from the window's LEFT edge the top edge must not bring the auto-hidden row out — the open side panel docked left (its column + splitter); 0 = none. Cached by _ApplyTabRowAutoHide (from _TabRowNoRevealEnds); re-read on every TabRowAutoHideChanged
        double TabRowNoRevealRightDip() const noexcept; // Agentmaster (TAB_STRIP.md "Never from above the open side panel"): the same from the window's RIGHT edge — the open side panel docked right; 0 = none
        void TabRowAwayChanged(bool away) noexcept; // Agentmaster (TAB_STRIP.md "Auto-hiding the tab row"): the window host's auto-hiding row left (true) or is fully back (false), relayed by TerminalWindow — every tab header keeps its tag ribbons closed while away (TabHeaderControl::SetTagRibbonsAway: popups cannot follow the row's slide)
        // Agentmaster (UI_THREAD.md §20f, item 3: the pointer watches fed by the message loop). Whether this window wants its
        // pointer moves: true exactly while its side panel is collapsed (the collapsed card is judged at every move,
        // SIDE_PANEL.md §2m). Kept by _SidePanelUpdatePointerWatch; re-read by the AppHost on every
        // ContentPointerMovesWantedChanged. While it is true, the AppHost hands each move to ContentPointerMoved from the
        // thread's message loop, and no XAML PointerMoved handler of the panel stays on the pointer's path.
        //   returns - the cached answer. Never throws.
        bool ContentPointerMovesWanted() const noexcept;
        // One pointer move over this window, from the thread's message loop BEFORE XAML dispatches it (so a XAML handler
        // removed here never sees this move). Its first call also proves the loop feeds this window: the panel's XAML move
        // handler — attached until then as the fallback — goes for good. A move over the content area is judged by the
        // card's rule like the old handler's (the area's place in the island is a cached offset, _sidePanelAreaOriginX/Y);
        // a move elsewhere (above the area) is ignored, as the old handler never heard it.
        //   x, y      - the pointer in the island's DIPs (the XAML root's coordinates: the host's ScreenToClient on the
        //               island's HWND, divided by its DPI scale — the point XAML gives GetCurrentPoint(nullptr)).
        //   inContact - a mouse button is held, or a pen or a finger is down.
        //   hovers    - the device moves the cursor (a mouse or a pen); false for a finger.
        //   throws    - nothing: a failed read is logged (Rule #18) and the card stays as it was.
        void ContentPointerMoved(float x, float y, bool inContact, bool hovers) noexcept;

        void ShowKeyboardServiceWarning() const;
        winrt::hstring KeyboardServiceDisabledText();

        void IdentifyWindow();
        void ActionSaved(winrt::hstring input, winrt::hstring name, winrt::hstring keyChord);
        void ActionSaveFailed(winrt::hstring message);
        void ShowTerminalWorkingDirectory();

        safe_void_coroutine ProcessStartupActions(std::vector<Microsoft::Terminal::Settings::Model::ActionAndArgs> actions,
                                                  const winrt::hstring cwd = winrt::hstring{},
                                                  const winrt::hstring env = winrt::hstring{});
        safe_void_coroutine CreateTabFromConnection(winrt::Microsoft::Terminal::TerminalConnection::ITerminalConnection connection);

        TerminalApp::WindowProperties WindowProperties() const noexcept { return _WindowProperties; };

        bool CanDragDrop() const noexcept;
        bool IsRunningElevated() const noexcept;

        void OpenSettingsUI();
        // Agentmaster (THE WINDOW NAME; AGENT_MANAGER.md "The window name"): the window menu's "Rename window…" (the
        // system menu of a right-click on the title bar's empty strip, of Alt+Space, and of a right-click on the
        // window's TASKBAR PREVIEW). Brings the window forward when it is minimized or in the background — the renamer
        // is a TeachingTip INSIDE the window, so opening it on a window nobody sees would take no keys — then opens
        // Windows Terminal's own renamer (the command palette's "Rename window…", ShortcutAction::OpenWindowRenamer)
        // one Low-priority dispatcher turn later, after a restore has laid the window out. What the renamer applies
        // lands in _windowPropertyChanged like every other rename. UI thread only (TerminalWindow's WM_SYSCOMMAND).
        // noexcept: it runs inside the window procedure, where an escaping exception would end the process — a
        // failure is logged ([exc]) and the menu item simply does nothing.
        void OpenWindowRenamer() noexcept;
        void WindowActivated(const bool activated);
        bool FocusTab(const winrt::TerminalApp::Tab& tab);

        bool OnDirectKeyEvent(const uint32_t vkey, const uint8_t scanCode, const bool down);

        void AttachContent(Windows::Foundation::Collections::IVector<Microsoft::Terminal::Settings::Model::ActionAndArgs> args, uint32_t tabIndex);
        void SendContentToOther(winrt::TerminalApp::RequestReceiveContentArgs args);

        uint32_t NumberOfTabs() const;

        til::property_changed_event PropertyChanged;

        // -------------------------------- WinRT Events ---------------------------------
        til::typed_event<IInspectable, IInspectable> TitleChanged;
        til::typed_event<IInspectable, IInspectable> CloseWindowRequested;
        til::typed_event<IInspectable, winrt::Windows::UI::Xaml::UIElement> SetTitleBarContent;
        til::typed_event<IInspectable, IInspectable> FocusModeChanged;
        til::typed_event<IInspectable, IInspectable> FullscreenChanged;
        til::typed_event<IInspectable, IInspectable> ChangeMaximizeRequested;
        til::typed_event<IInspectable, IInspectable> AlwaysOnTopChanged;
        til::typed_event<IInspectable, IInspectable> RaiseVisualBell;
        til::typed_event<IInspectable, IInspectable> SetTaskbarProgress;
        til::typed_event<IInspectable, IInspectable> TaskbarUnreadCountChanged; // Agentmaster (taskbar unread badge): raised only when TaskbarUnreadCount() changes
        til::typed_event<IInspectable, IInspectable> TaskbarUnreadFrameChanged; // Agentmaster (taskbar preview frame): raised only when TaskbarUnreadFrameArgb() changes
        til::typed_event<IInspectable, IInspectable> TabRowAutoHideChanged; // Agentmaster (the auto-hiding tab row): raised only when TabRowAutoHide(), TabRowAutoHideHold() or a no-reveal end (TabRowNoRevealLeftDip / TabRowNoRevealRightDip, by half a DIP or more) changes
        til::typed_event<IInspectable, IInspectable> TabRowPeekRequested; // Agentmaster (the auto-hiding tab row): raised for every peek while TabRowAutoHide() is on
        til::typed_event<IInspectable, IInspectable> ContentPointerMovesWantedChanged; // Agentmaster (UI_THREAD.md §20f): raised only when ContentPointerMovesWanted() flips (the side panel collapsed or expanded, built or not)
        til::typed_event<IInspectable, IInspectable> Initialized;
        til::typed_event<IInspectable, IInspectable> IdentifyWindowsRequested;
        til::typed_event<IInspectable, winrt::TerminalApp::RenameWindowRequestedArgs> RenameWindowRequested;
        til::typed_event<IInspectable, IInspectable> SummonWindowRequested;
        til::typed_event<IInspectable, winrt::TerminalApp::Tab> FocusTabRequested;
        til::typed_event<IInspectable, winrt::Microsoft::Terminal::Control::WindowSizeChangedEventArgs> WindowSizeChanged;

        til::typed_event<IInspectable, IInspectable> OpenSystemMenu;
        til::typed_event<IInspectable, IInspectable> QuitRequested;
        til::typed_event<IInspectable, winrt::Microsoft::Terminal::Control::ShowWindowArgs> ShowWindowChanged;
        til::typed_event<Windows::Foundation::IInspectable, Windows::Foundation::Collections::IVectorView<winrt::Microsoft::Terminal::Settings::Model::SettingsLoadWarnings>> ShowLoadWarningsDialog;

        til::typed_event<Windows::Foundation::IInspectable, winrt::TerminalApp::RequestMoveContentArgs> RequestMoveContent;
        til::typed_event<Windows::Foundation::IInspectable, winrt::TerminalApp::RequestReceiveContentArgs> RequestReceiveContent;

        til::typed_event<IInspectable, winrt::TerminalApp::LaunchPositionRequest> RequestLaunchPosition;

        WINRT_OBSERVABLE_PROPERTY(winrt::Windows::UI::Xaml::Media::Brush, TitlebarBrush, PropertyChanged.raise, nullptr);
        WINRT_OBSERVABLE_PROPERTY(winrt::Windows::UI::Xaml::Media::Brush, FrameBrush, PropertyChanged.raise, nullptr);

        WINRT_OBSERVABLE_PROPERTY(winrt::hstring, SavedActionName, PropertyChanged.raise, L"");
        WINRT_OBSERVABLE_PROPERTY(winrt::hstring, SavedActionKeyChord, PropertyChanged.raise, L"");
        WINRT_OBSERVABLE_PROPERTY(winrt::hstring, SavedActionCommandLine, PropertyChanged.raise, L"");

    private:
        friend struct TerminalPageT<TerminalPage>; // for Xaml to bind events
        std::optional<HWND> _hostingHwnd;

        // If you add controls here, but forget to null them either here or in
        // the ctor, you're going to have a bad time. It'll mysteriously fail to
        // activate the app.
        // ALSO: If you add any UIElements as roots here, make sure they're
        // updated in App::_ApplyTheme. The roots currently is _tabRow
        // (which is a root when the tabs are in the titlebar.)
        Microsoft::UI::Xaml::Controls::TabView _tabView{ nullptr };
        TerminalApp::TabRowControl _tabRow{ nullptr };
        Windows::UI::Xaml::Controls::Grid _tabContent{ nullptr };
        Microsoft::UI::Xaml::Controls::SplitButton _newTabButton{ nullptr };
        winrt::TerminalApp::ColorPickupFlyout _tabColorPicker{ nullptr };

        // Agentmaster: the tab-strip nav button in the TabStripHeader (immediately left of the `<` scroll
        // arrow), driven by _UpdateManagerNavButtons. _managerHomeButton IS the Agent Manager's place in
        // the strip now that the Manager is a page, not a tab: always shown (once the page exists), the
        // ONLY way to open the page, and painted as the active tab while the page is on screen. It has two
        // FACES (_ApplyManagerHomeButtonFace): Home off the page, and — on the page, while a session this
        // window hosts is selected in the Manager — the jump-back arrow, whose click returns to that
        // session's tab (until 2026-10-12 that was a separate Jump Back button beside Home).
        // Plus the TabView's internal horizontal ScrollViewer (found lazily once the strip is templated)
        // that the strip reveal and the drag gesture's auto-scroll drive.
        Windows::UI::Xaml::Controls::Button _managerHomeButton{ nullptr };
        // The tooltip text _ApplyManagerHomeButtonFace last applied to the Home button — its change gate.
        // The text encodes the whole face (Home off the page / Home on the page / the jump-back arrow plus
        // the name of the session it returns to), so equal text == nothing to rewrite. Empty == never
        // applied (the first update always writes), and a failed apply leaves it untouched so the next
        // update retries.
        std::wstring _managerHomeButtonTip;
        // GetTickCount64() of the last Home-button click that ACTED (it opened the page, or it jumped back
        // off it); 0 == none yet. _OnManagerHomeButtonClick ignores a click within the system double-click
        // time of it: a double-click on Home would otherwise open the page and jump straight back (the
        // second click lands on the jump-back face), and a double-click on the arrow would jump back and
        // reopen the page.
        uint64_t _managerHomeButtonFlipTick{ 0 };
        // Agentmaster (TAB_STRIP.md "Auto-hiding the tab row"; the user's pick of 2026-11-15, "▾ beside + again"): the strip's
        // ▾ MENU BUTTON right of "+" (TabRowControl.xaml's TabRowMenuButton). A plain menu button, not the SplitButton's old ▾
        // part: its MenuFlyout is filled at every open (_TabRowMenuFill) — Auto-hide the tab row (checked from the live
        // setting), Sessions…, Agentmaster settings (the cog IN PLACE, over the tab on screen or the page's own:
        // _OpenAgentmasterSettingsInPlace), Windows Terminal ▸ (Settings, Command palette, About). Wired once by
        // _TabRowMenuDecorate; null when the XAML has no such button (never in this build).
        Windows::UI::Xaml::Controls::Button _tabRowMenuButton{ nullptr };
        // Agentmaster (TAB_TRAIL.md — THE TAB TRAIL, Back / Forward through the tabs visited, across every window; the user's
        // picks of 2026-11-25): this window's half of the one process-wide trail (TerminalPage.AgentTabTrail.cpp).
        //   ‹ › — the tab row's Back / Forward buttons left of Home (TabRowControl.xaml TabTrailBackButton / TabTrailForwardButton),
        //     wired once by _TabTrailWireButtons; null when the XAML has none (never in this build).
        Windows::UI::Xaml::Controls::Button _tabTrailBackButton{ nullptr };
        Windows::UI::Xaml::Controls::Button _tabTrailForwardButton{ nullptr };
        //   Each button's face as last applied (tooltip + state), the change gates of _TabTrailRefreshButtons, which runs at
        //     every trail change in every window: an unchanged face writes nothing (a tooltip write re-measures nothing, but an
        //     Opacity or IsEnabled write invalidates the strip's layout). Empty == never applied.
        std::wstring _tabTrailBackFace;
        std::wstring _tabTrailForwardFace;
        //   This window's registration with the trail (0 = none): made at engine init (_TabTrailRegisterWindow), released in
        //     ~TerminalPage (_TabTrailUnregisterWindow, thread-safe: the destructor can run on a pool thread).
        uint64_t _tabTrailToken{ 0 };
        //   A tab came on screen while the tab switcher (the command palette's tab-switch mode) previewed it: the visit is
        //     recorded once, when the palette closes (_TabTrailNotePaletteClosed), so stepping through the switcher's list
        //     leaves one stop.
        bool _tabTrailVisitOwedAfterPalette{ false };
        //   The closed-session dialog is up in this window (one at a time: a second click on a closed row while it shows does
        //     nothing).
        bool _tabTrailReopenPromptShowing{ false };
        //   This window's SHELL tabs the trail has met, by their key (the first terminal's WT_SESSION, lowercased) → the tab
        //     (weak). Filled when a shell tab is visited or restored; an entry leaves with its tab (_TabTrailNoteTabRemoved). The
        //     trail's "does this window hold that shell?" is one lookup here, never a scan of the strip.
        std::unordered_map<std::wstring, winrt::weak_ref<winrt::TerminalApp::Tab>> _tabTrailShellTabs;
        //   The restore's shell batch (ProcessStartupActions started by _RestoreWindowTabs) hands this window's restored shells to
        //     the trail's pending shell stops when it ends; consumed in the batch's synchronous prologue, like
        //     _showManagerPageAfterStartupBatch, so no other batch can take it.
        bool _tabTrailShellsAfterStartupBatch{ false };
        // Agentmaster (PRESSURE_POINTS.md item 5): the same kind of latch for the SLICED restore. _RestoreWindowTabs makes the
        // focused tab, then starts the shells' batch with the rest of its managed tabs here; that batch takes it in its
        // synchronous prologue and starts the slices when it ends (normally, early or by an exception), so no slice ever
        // inserts a tab before the batch's SwitchToTab has selected by index. Null when no restore waits on a batch.
        std::shared_ptr<RestoreSlices> _restoreSlicesAfterStartupBatch;
        //   Press-and-hold on ‹ / › (a mouse has no Holding event): armed by the press, it opens that button's list after
        //     kTabTrailHoldMs; _tabTrailHoldDirection says which button (-1 ‹, +1 ›, 0 none), and _tabTrailHoldOpened tells the
        //     release's Click that the hold already acted (no step on top of the list).
        //     _tabTrailHoldButton is the button that was pressed: the tab row and the side panel's header each have a ‹ › pair
        //     (SIDE_PANEL.md §2w), and the list opens under the one the user holds. Weak: a handler must not own its button.
        Windows::UI::Xaml::DispatcherTimer _tabTrailHoldTimer{ nullptr };
        int _tabTrailHoldDirection{ 0 };
        bool _tabTrailHoldOpened{ false };
        winrt::weak_ref<Windows::UI::Xaml::Controls::Button> _tabTrailHoldButton{ nullptr };
        //   ‹ › set to move through the tab row (AppSettings::tabArrowsNeighbor, TAB_TRAIL.md "What a click on ‹ › does"): a tab
        //     opened, closed or moved changes what lies beside the one on screen, with no change of the trail. One coalesced
        //     tick then repaints the arrows (_TabArrowsQueueRefresh); this latch folds a burst of such changes into it.
        bool _tabArrowsRefreshQueued{ false };
        //   The debounced save of tab-trail.json (one-shot, kTabTrailSaveDelayMs after the latest change this window made).
        Windows::UI::Xaml::DispatcherTimer _tabTrailSaveTimer{ nullptr };
        //   The stop this window shows (identity only: kind + key), or nothing while its Agent Manager page shows — set at every
        //     selection (_TabTrailNoteSelection, active or not) and every page show, and followed by a re-key. ‹ › and Back /
        //     Forward read it instead of resolving the focused tab's session at every trail change (_ClaudeSessionForTab scans
        //     _claudeTabs: UI_THREAD.md §19).
        std::optional<::Agentmaster::TabTrailStop> _tabTrailOnScreen;
        // Agentmaster (TAB_STRIP.md "Auto-hiding the tab row"): what this window last told the AppHost through
        // TabRowAutoHideChanged — auto-hide on (AppSettings::autoHideTabRow with tabs in the title bar) and the hold (the Agent
        // Manager page on screen) — so _ApplyTabRowAutoHide raises only on a real change. And the last peek's length / placement,
        // read back by the AppHost on TabRowPeekRequested.
        bool _tabRowAutoHideApplied{ false };
        bool _tabRowAutoHideHoldApplied{ false };
        uint32_t _tabRowPeekMs{ 0 };
        bool _tabRowPeekInstant{ false };
        // Agentmaster (TAB_STRIP.md "A tab dragged in from another window"): when another window's tab drag last asked for this
        // window's auto-hidden row (GetTickCount64 ms; 0 = never), so the drag, which asks at every pointer move, peeks only when
        // the last ask runs out (TabRowTabDragPeekDue). Never reset at a drag's end: a stale time only means "due". UI thread only.
        uint64_t _tabRowTabDragAskedMs{ 0 };
        // Agentmaster (TAB_STRIP.md "Never from above the open side panel"; the user's request of 2026-11-28): the top edge's
        // NO-REVEAL ENDS this window last told the AppHost — DIPs from its left / right edge where resting at the top must not
        // bring the auto-hidden row out (the open side panel's column + splitter, _TabRowNoRevealEnds). 0 = none; both 0
        // while auto-hide is off. Written only by _ApplyTabRowAutoHide, which raises when one moved by half a DIP or more.
        double _tabRowNoRevealLeftApplied{ 0.0 };
        double _tabRowNoRevealRightApplied{ 0.0 };
        // Agentmaster (TAB_STRIP.md "Auto-hiding the tab row"): the window host's row is away (TabRowAwayChanged) — pushed to
        // every tab header, and to each new one (_ApplyTabRowAwayToHeader from _InitializeTab), so the tag ribbons stay closed.
        bool _tabRowAway{ false };
        Windows::UI::Xaml::Controls::ScrollViewer _tabStripScrollViewer{ nullptr };
        // Agentmaster: the POINTER-OWNED tab reorder/tear-out gesture's state (native MUX drag is
        // permanently OFF — the drag-AV resolution; TerminalPage.AgentEngine.cpp). One gesture at a
        // time: armed on a header press, active once the threshold is crossed (pointer captured on
        // the TabView), reset on release/cancel/capture-loss.
        struct TabReorderGestureState
        {
            bool armed{ false }; // pressed on a draggable tab header; below the drag threshold
            bool active{ false }; // threshold crossed — the gesture owns the pointer
            uint32_t pointerId{ 0 }; // the one pointer this gesture tracks
            winrt::Windows::Foundation::Point pressPoint{}; // TabView coords at press
            winrt::Windows::Foundation::Point lastPoint{}; // TabView coords, refreshed each move (the auto-scroll tick reuses it)
            winrt::Windows::Foundation::Point dragOffset{}; // the native tear-out recipe's client-cursor offset, captured at activation
            winrt::TerminalApp::Tab tab{ nullptr }; // the dragged tab (identity — indexes re-resolve each event)
            winrt::Microsoft::UI::Xaml::Controls::TabViewItem tvi{ nullptr }; // its header (the opacity "lifted" cue)
            int originalIndex{ -1 }; // where it sat at activation (forensics)
            int lastSlot{ -1 }; // the last decided insertion slot; -1 = none (tear-out zone / undecided)
        };
        TabReorderGestureState _tabReorder;
        winrt::Windows::UI::Xaml::Controls::Border _tabDragIndicator{ nullptr }; // the insertion caret
        winrt::Windows::UI::Xaml::Controls::Panel _tabDragIndicatorHost{ nullptr }; // the caret's parent panel — the TabView's template root grid (same tree as the strip in BOTH hosting modes: in Root() or re-homed into the titlebar), Root() as the fallback
        SafeDispatcherTimer _tabDragAutoScrollTimer; // hold-still edge auto-scroll while active (guarded Destroy — teardown-safe)
        winrt::Windows::UI::Xaml::UIElement::PreviewKeyDown_revoker _tabReorderKeyRevoker; // Esc-cancel, armed only while active
        void* _dockHoverHwnd{ nullptr }; // Agentmaster (cross-window docking): the dock TARGET window whose insertion caret this window's in-flight drag is currently lighting (Preview) — cleared (HideCaret) on leave/commit/reset. UI thread only

        Microsoft::Terminal::Settings::Model::CascadiaSettings _settings{ nullptr };

        Windows::Foundation::Collections::IObservableVector<TerminalApp::Tab> _tabs;
        Windows::Foundation::Collections::IObservableVector<TerminalApp::Tab> _mruTabs;
        static winrt::com_ptr<Tab> _GetTabImpl(const TerminalApp::Tab& tab);

        void _UpdateTabIndices();

        TerminalApp::Tab _settingsTab{ nullptr };
        // Agentmaster (the Agent Manager PAGE — it used to be the pinned, leftmost, non-closable Manager
        // TAB): this window's one AgentManagerContent, OWNED here for the window's whole life (the tab's
        // pane owned it before) and never a member of _tabs, so no tab loop, drag, move, close, split or
        // rename can ever reach it. Created (hidden) at first layout by _CreateAgentManagerPage and shown
        // by _ShowManagerPage: its root is swapped into the SAME host the tab's content used (_tabContent,
        // so the display and the side panel are exactly as before) and the tab strip is DESELECTED, so no
        // tab reads as focused (tab actions no-op) and the Home button paints as the active tab. Entry
        // points: the Home button (the ONLY one a user drives) plus the three cases where the strip has
        // nothing else to show — the last tab closed, a close whose every remaining tab is dormant, and a
        // reopened window that was on the Manager at exit.
        winrt::com_ptr<implementation::AgentManagerContent> _managerPage{ nullptr };
        // Agentmaster: THE authority for "the Agent Manager page is on screen". _GetFocusedTabIndex answers
        // nullopt while it is set — even if MUX quietly re-selected a tab under the page (it auto-selects a
        // neighbor when an item is removed from a selection-less strip) — so tab-targeting actions can never
        // hit a tab the user can't see. Set by _ShowManagerPage, cleared by _HideManagerPage. UI thread only.
        bool _managerPageVisible{ false };
        // Agentmaster: true only while _DeselectTabStripForManagerPage clears the strip's selection — the
        // SelectionChanged that raises (re-entrantly) is our own bookkeeping, not a user switch, so
        // _OnTabSelectionChanged ignores it. UI thread only.
        bool _managerPageDeselecting{ false };
        // Agentmaster: one-shot latch for a reopened window that was on the Manager page at exit AND has
        // shell tabs to replay. The replay (ProcessStartupActions) creates those tabs ASYNC and each one
        // selects itself, so showing the page up front would be undone by the next shell. _RestoreWindowTabs
        // sets this right before starting the batch; the batch consumes it in its synchronous prologue (so
        // no other batch can steal it) and shows the page after its LAST tab exists. UI thread only.
        bool _showManagerPageAfterStartupBatch{ false };
        // Agentmaster (Fleet Observer O6): a WEAK handle to the Manager page's content (held as its
        // projected IPaneContent — recovered to the impl via winrt::get_self), so _ObserverProbe can
        // push the observer's External (WindowsTerminal) census to it each tick. Weak because every
        // reader is tolerant of "not built"; the content itself is owned by _managerPage above.
        winrt::weak_ref<winrt::TerminalApp::IPaneContent> _agentManagerContent;
        // Agentmaster (Linked Lenses): per-tab "selected/active" pill state. _managerHoverSessionId is
        // the managed session the pointer is over in the Manager (a board card / tree row), pushed by
        // the content's hover handler; _pilledSessionId is the session whose tab currently wears the
        // pill (so the next update can clear the old one). The pill shows ONLY while the Manager tab is
        // the active tab; hover takes precedence over the lens selection (a live preview that follows
        // the mouse). Driven by _UpdateManagerSelectionHighlight / _SetTabSelectionPill.
        std::wstring _managerHoverSessionId;
        std::wstring _pilledSessionId;
        // Agentmaster (Linked Lenses — selection follows into view): the last Manager SELECTION the
        // reveal pass saw. When the selection changes WHILE the Manager tab is active (a board card /
        // tree row click), the selected session's tab is revealed in the strip (_RevealTabInStrip) so
        // the selection pill isn't left scrolled off-screen. Tracked on EVERY highlight pass — also
        // off-Manager, where the selection follows tab switches via the funnel — so only an on-Manager
        // selection CHANGE scrolls here: hover previews and merely RETURNING to the Manager tab (after the
        // selection moved underneath it) never yank the strip. A deliberate RE-click of the already-
        // selected card/row is the one exception, and it bypasses this tracking on purpose: the click
        // itself asks for the reveal (_RevealClickedSessionTab).
        std::wstring _selectionBroughtIntoView;
        // Agentmaster (tab-strip reveal): bumped by every _RevealTabInStrip call. A virtualized-out tab is
        // revealed in two steps — ScrollIntoView now, then a precise pass on later Low-priority ticks
        // (_RevealTabRetryAdjust) — and that retry chain carries the value it started with and stops the
        // moment a newer reveal has run. Every tab selection reveals, so without it a quick run of
        // selections (Ctrl+Tab held down, the tab switcher, a batch close) could have an older chain
        // finish late and scroll the strip back to a tab you already moved past. UI thread only.
        uint64_t _revealTabStripGeneration{ 0 };
        // Agentmaster (tab-strip reveal — the rename box): the strip ignores bring-into-view requests
        // (_EnsureTabStripScrollViewer), so a tab's rename box taking focus no longer scrolls it into view, and
        // neither does MUX when the Equal-width rename hold widens the tab. _TrackRenamingTabInStrip follows the
        // ONE tab whose box is open — _renamingTabViewItem, with _renamingTabSizeChangedRevoker on its
        // SizeChanged — and reveals it through _QueueRevealRenamingTab. _renameRevealTarget is the tab the next
        // queued reveal scrolls to (the newest request wins), and _renameRevealQueued coalesces a burst — a tab
        // that grows on every keystroke (Fit to title) queues one reveal, not one per key. UI thread only.
        winrt::weak_ref<winrt::Microsoft::UI::Xaml::Controls::TabViewItem> _renamingTabViewItem;
        winrt::Windows::UI::Xaml::FrameworkElement::SizeChanged_revoker _renamingTabSizeChangedRevoker;
        winrt::weak_ref<winrt::TerminalApp::Tab> _renameRevealTarget;
        bool _renameRevealQueued{ false };

        // Agentmaster: the session-management engine (see AgentMaster/). SessionRegistry is
        // the single source of truth; HooksBridge feeds it authoritative state from Claude
        // Code hooks over a local named pipe. M9: these are the ONE process-wide engine
        // (::Agentmaster::SharedEngine()), shared by every window; this page just holds copies
        // of the shared_ptrs. Forward-declared here (HooksBridge's dtor joins its threads).
        std::shared_ptr<::Agentmaster::SessionRegistry> _sessionRegistry{ nullptr };
        std::shared_ptr<::Agentmaster::HooksBridge> _hooksBridge{ nullptr };
        std::shared_ptr<::Agentmaster::Scheduler> _scheduler{ nullptr }; // Agentmaster: Autorunner
        std::shared_ptr<::Agentmaster::SessionScanner> _scanner{ nullptr }; // Agentmaster: the interval reconciler (PULL)
        std::shared_ptr<::Agentmaster::ProcessObserver> _observer{ nullptr }; // Agentmaster: the Fleet Observer S-lane (PULL census/correlation; OBSERVER.md §10)
        // Agentmaster (M9): this window's adoption handler on the shared registry — fans out a
        // hand-typed `+`-tab `claude` to whichever window hosts it. Detached in ~TerminalPage.
        // (An ::Agentmaster::AdoptionToken; uint64_t to avoid pulling SessionRegistry.h here.)
        uint64_t _adoptionToken{ 0 };
        // Agentmaster: this window's liveness probe on the shared scanner — the scanner ticks it
        // on the slow cadence and it archives any of THIS window's claude tabs whose ConPTY has
        // Closed. Detached in ~TerminalPage. (An ::Agentmaster::LivenessToken; uint64_t to avoid
        // pulling SessionScanner.h into this header.)
        uint64_t _livenessToken{ 0 };
        // Agentmaster (cross-window activate): this window's activate sink on the shared engine —
        // another window's Activate (board/tree double-click, tree Enter, the Auto Testing's eye) on
        // a session hosted HERE hops to this window's UI thread, selects the session's tab, and
        // brings this window to the foreground. Detached in ~TerminalPage (Rule #10).
        uint64_t _windowActivateToken{ 0 };
        // Agentmaster (ui-stall escalation): this window's message-only RESCUE window — the engine
        // watchdog SENDS into it when the UI lane stops beating (a sent message executes on the UI
        // thread even while posted/dispatcher work is jammed — the 2026-08-22 CoreMessaging wedge),
        // proving the pump alive + draining the dispatcher queue. Created on the UI thread at engine
        // init; destroyed via a sent message in ~TerminalPage (Engine.h's escalation block).
        HWND _uiRescueWnd{ nullptr };
        // Agentmaster (cross-window restart): this window's restart sink on the shared engine — another
        // window's "Restart session" (Triage Board card / Explorer-tree row) on a session hosted HERE
        // hops to this window's UI thread and rebuilds its ConPTY connection in place. Detached in
        // ~TerminalPage (Rule #10).
        uint64_t _windowRestartToken{ 0 };
        // Agentmaster (cross-window "Close ▸ Of Same Folder"): this window's close-session sink on the
        // shared engine — a folder-close initiated in ANOTHER window fans a session hosted HERE out to
        // this sink, which hops to this window's UI thread and closes its tab (skip-confirm — the
        // initiating window's one dialog already covered the batch). Detached in ~TerminalPage (Rule #10).
        uint64_t _windowCloseSessionToken{ 0 };
        // Agentmaster (cross-window "Deactivate ▸ Of Same Folder"): this window's park-session sink on the
        // shared engine — a folder-scoped Deactivate started in ANOTHER window fans a session hosted HERE
        // out to this sink, which hops to this window's UI thread and parks its tab (_DeactivateSessionLocal).
        // 0 until engine init registered it. Detached in ~TerminalPage (Rule #10): without that the engine
        // would keep calling a sink whose window is gone (harmless — it holds a weak page reference — but
        // the sink list would grow with every closed window).
        uint64_t _windowDeactivateSessionToken{ 0 };
        // Agentmaster (MESSAGING.md §8.2): this window's two sinks for a REMOTE surface (the Telegram bot): the
        // session-action sink (start a dormant tab, read its screen, mark it unread, rename it, repaint its tag
        // badges / favorite marker — acted on only when THIS window hosts the session) and the launch sink (open a
        // resumed / forked / new session as a background tab here; the engine sends a launch to the most recently
        // activated window). 0 until engine init registered them; detached in ~TerminalPage (Rule #10).
        uint64_t _windowSessionActionToken{ 0 };
        uint64_t _windowLaunchToken{ 0 };
        // Agentmaster (SESSIONS.md §9.14): this window's agent-tool sink on the shared engine — the AI search's window and
        // tab tools (a census of this window's strip, a resume / fork placed at a chosen position here, a park of a tab
        // this window hosts), each ANSWERED from this window's UI thread (_RunAgentWindowTool). 0 until engine init
        // registered it; detached in ~TerminalPage (Rule #10).
        uint64_t _windowAgentToolsToken{ 0 };
        // Agentmaster (eager-init / "Activate All Tabs"): this window's "wake all dormant tabs" sink on
        // the shared engine — the Manager's fleet-wide "Activate All" in ANOTHER window fans out here, and
        // this window eager-inits its own dormant controls. Detached in ~TerminalPage (Rule #10).
        uint64_t _windowActivateAllToken{ 0 };
        // Agentmaster (cross-window tab DOCKING): this window's dock-target sink on the shared engine —
        // another window's in-flight tab drag probes here ("is this screen point over MY strip row, and
        // at which insertion slot?") for the drag-time caret preview and the release-time dock. Detached
        // in ~TerminalPage (Rule #10).
        uint64_t _windowDockTargetToken{ 0 };
        // Agentmaster (COMMANDS.md — command actions): this window's command-action sink on the shared
        // engine — a CommandWatch binding's await resolved (v1: /handover's markdown is on disk); the
        // sink hops to this window's UI thread and acts only when this window HOSTS the origin
        // session's tab (spawn the "<title> (handover)" successor beside it). Detached in
        // ~TerminalPage (Rule #10).
        uint64_t _commandActionToken{ 0 };
        // Agentmaster (eager-init / "Activate All Tabs" PACING): waking N dormant tabs in one burst spawns
        // N claude.exe + N swapchains on one UI-thread pass and freezes the app (enough of them, the PC),
        // so the wake is DRIP-FED: _activateAllQueue holds the session ids still to wake and
        // _activateAllTimer paces them — kActivateAllSpacingMs (500ms) between wakes, at most
        // kActivateAllBatchSize (4) wakes per kActivateAllBatchPeriodMs (10s) batch (constants in
        // TerminalPage.AgentObserver.cpp). Only a REAL wake consumes a pacing slot (an id that started/
        // closed meanwhile skips free at pop time); a second "Activate All" while dripping MERGES
        // (dedupes) into the running queue instead of bursting. The timer self-stops when the queue
        // drains, in ~TerminalPage, and on a dead page (weak Tick). UI thread only.
        std::vector<std::wstring> _activateAllQueue;
        winrt::Windows::UI::Xaml::DispatcherTimer _activateAllTimer{ nullptr };
        int _activateAllBatchWoken{ 0 }; // wakes in the current 4-per-10s batch
        int _activateAllWokenTotal{ 0 }; // total woken by the running drip (the drained-log count)
        // Agentmaster (the RESTORE WAKE — PERSISTENCE.md §14, the user's request of 2026-10-19): after a window restore,
        // the tabs whose session was in the middle of something when Agentmaster went down (persisted Running /
        // NeedsApproval / Error) are woken by themselves — once the tab EVERY reopened window opens to has finished
        // launching (the process-wide RestoreWakeBarrier) and this window's UI thread is idle — one tab per slot of the
        // process-wide RestoreWakePacer (the drip's 500 ms / 4 per 10 s, but across every window), never through the
        // per-window drip above, so the windows released together cannot burst.
        // _restoreWake is the job: its barrier key (set by SetAgentmasterWindowId's announce, or at the join), the
        // candidates _RestoreWindowTabs picked, the session the restore focused, the gate's memory, and the wake queue of
        // the WAKING phase (RestoreWake.h). _restoreWakeTimer ticks _TickRestoreWake every kRestoreWakeTickMs from the end
        // of the re-home until the queue is drained (or the job fails); it is stopped by _EndRestoreWake and in
        // ~TerminalPage, and a dead page's weak Tick stops it. UI thread only, except the key, which ~TerminalPage reads
        // (any thread) to leave the barrier.
        ::Agentmaster::RestoreWakeWindowJob _restoreWake{};
        winrt::Windows::UI::Xaml::DispatcherTimer _restoreWakeTimer{ nullptr };
        // Agentmaster (cross-window settings broadcast): this window's settings sink on the shared
        // engine — a GLOBAL settings change in ANOTHER window (the cog Save, or the Explorer-Tree /
        // Triage-Board sort toggle) hops to this window's UI thread and re-applies it live (the sort
        // toggles + a board/tree re-sort). Detached in ~TerminalPage (Rule #10).
        uint64_t _settingsChangedToken{ 0 };
        // Agentmaster (taskbar unread badge; NOTIFICATIONS.md section 8): this window's count sink on the shared engine's
        // unread census — ANY window's flash / Mark-Unread change that moves the process-wide count hops here, and this
        // window repaints its own taskbar button with the same number (the taskbar combines our windows into one
        // button whose overlay is "the last one received", so they must all agree). Detached in ~TerminalPage (Rule #10).
        uint64_t _unreadCountToken{ 0 };
        // Agentmaster (the GLOBAL PAUSE — DELIVERY.md §17): this window's listener on the shared scheduler's
        // process-wide "pause every automatic send" state (Scheduler::AddGlobalPauseObserver). ANY window's
        // Pause / Resume click reaches it; it hops to this window's UI thread and repaints this window's
        // button and its per-tab badges (_ApplyGlobalPauseShown), so every window shows the ONE state
        // that the scheduler owns — a per-window flag is what once let two windows disagree. Detached
        // in ~TerminalPage (Rule #10): a listener that outlived its page would be called with a dead
        // dispatcher. 0 == not registered (engine init has not run, or the engine has no scheduler).
        uint64_t _globalPauseObserverToken{ 0 };
        // Agentmaster (AGENT_MANAGER.md "Keep Awake"): this window's listener on the ONE app-wide Keep Awake hub
        // (::Agentmaster::SharedKeepAwake().AddListener). Any surface's pick in any window, and every hold the hub starts or
        // ends on its own (While running), reaches it; it hops to this window's UI thread and repaints this window's
        // Agent Manager button and its open Keep awake menu rows (_ApplyKeepAwakeShown). Detached in ~TerminalPage (Rule #10):
        // a listener that outlived its page would hop through a dead dispatcher. 0 == not registered (engine init has not run).
        uint64_t _keepAwakeListenerToken{ 0 };
        // Agentmaster (AI_TITLES.md §13): this window's listener on "a new title was asked for, or that ended" (::Agentmaster::
        // AddAiRetitleListener). A request from any window's menu, or Telegram's /retitle, reaches it; it hops to this window's UI
        // thread and pulses the title wherever this window shows it (_OnAiRetitleChanged). Detached in ~TerminalPage (Rule #10):
        // a listener that outlived its page would hop through a dead dispatcher. 0 == not registered (engine init has not run).
        uint64_t _aiRetitleListenerToken{ 0 };
        // Agentmaster (AI_TITLES.md §13): the tabs of this window whose title pulses now, by the session being renamed: what
        // _ApplyAiRetitlePulses stops when that session's new title is in. The TAB is kept, not looked up again by its session: a
        // tab whose conversation changed meanwhile (a /clear) is no longer under that id in _claudeTabs, and its title would pulse
        // for good. Weak, so a closed tab is not kept alive. Empty nearly always.
        std::unordered_map<std::wstring, winrt::weak_ref<TerminalApp::Tab>> _aiRetitlePulsingTabs;
        // Agentmaster (AGENT_MANAGER.md "Keep Awake"): the Keep awake rows this window's ⋯ and ▾ menus made (_MakeKeepAwakeMenuItem),
        // held WEAKLY: a menu empties itself at its next open, so a row dies with its menu, and _ApplyKeepAwakeShown drops the
        // dead references as it repaints the live ones (a row stays on screen while its menu is open — a pick keeps it open — and
        // must follow a change made elsewhere meanwhile). At most a couple of entries: one per menu built since the last prune.
        std::vector<winrt::weak_ref<winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem>> _keepAwakeMenuRows;
        ::Agentmaster::AppSettings _appSettings{}; // Agentmaster: global settings (the cog); loaded at engine init
        // Agentmaster (tab sizing): the Equal-mode width bounds THIS window's strip was last sized with (0 ==
        // not yet applied). The bounds themselves live in process-wide app resources, so only this per-window
        // record can tell a second window — reached by the broadcast after the saving window already wrote
        // them — that its own tabs still need MUX's width pass (_ApplyTabSizingSettings).
        uint32_t _tabSizingAppliedMinWidth{ 0 };
        uint32_t _tabSizingAppliedMaxWidth{ 0 };
        // Agentmaster: sessionId -> its terminal tab, so the Manager can Activate (jump) or
        // Kill a session. Weak so closing a tab the normal way doesn't keep it alive.
        std::unordered_map<std::wstring, winrt::weak_ref<TerminalApp::Tab>> _claudeTabs;
        // Agentmaster (TAB_OVERLAY.md): sessionId -> its per-tab "link badge" overlay. STRONG ref
        // (the page builds + owns it); erased alongside _claudeTabs on archive/close/liveness so the
        // overlay's registry observer detaches. Type completed in AgentTabOverlay.h (TerminalPage.cpp).
        std::unordered_map<std::wstring, winrt::com_ptr<implementation::AgentTabOverlay>> _claudeOverlays;
        // Agentmaster (PRESSURE_POINTS.md item 4, stage 2): the badges NOT made yet - session id -> the tab that gets it at its
        // first showing. A badge is only ever seen on the tab on screen, yet every linked tab used to build one at its bind
        // (1,195 on the 1,193-tab window, ~77 tipped elements each with its rows and summary panel). _AttachClaudeOverlay now
        // parks a tab that is not shown and has no badge yet here; _ApplyAgentTabSelection makes the badge when the tab is
        // shown (_AttachDeferredOverlay). Every _claudeOverlays erase / clear drops the entry too. The tab is held weakly, and
        // only as a record: the showing tab's own session decides what is attached.
        std::unordered_map<std::wstring, winrt::weak_ref<winrt::TerminalApp::Tab>> _deferredOverlays;
        // --- Agentmaster SIDE PANEL state (TerminalPage.AgentSidePanel.cpp; built by _InitAgentSidePanel) ---
        // UI elements. All UI-thread-only; null until _InitAgentSidePanel builds them (every method
        // early-outs on !_sidePanelBuilt so a pre-init call is a safe no-op).
        winrt::Windows::UI::Xaml::Controls::Grid _sidePanelHost{ nullptr }; // the panel column's root (dark, RequestedTheme Dark): header row + body. Its column is 0 wide while the panel is collapsed (the collapsed leather card floats on its own: _sidePanelStripHost)
        winrt::Windows::UI::Xaml::Controls::Border _sidePanelSplitter{ nullptr }; // the draggable VERTICAL separator between the terminal content and the panel (its own grid column)
        winrt::Windows::UI::Xaml::Controls::Grid _sidePanelBody{ nullptr }; // rows: cards area (star*split) / horizontal splitter / summary area (star*(1-split)); hidden while collapsed
        winrt::Windows::UI::Xaml::Controls::Border _sidePanelHSplitter{ nullptr }; // the draggable HORIZONTAL separator between the cards list and the summary area
        winrt::Windows::UI::Xaml::Controls::TextBox _sidePanelSearchBox{ nullptr }; // the header's SECOND line: the full-width filter box (ParseSessionQuery grammar over title/dir/branch/id) — slim (FontSize 11, a ~22px floor via a per-box TextControlThemeMinHeight override) so it sits cleanly under the buttons
        // THE HEADER'S BUTTONS (SIDE_PANEL.md §2w): ⋯ · Sum · Closed · Search · Filter · New and, by the terminal, ‹ › — where
        // each stands, which the user hid and how wide the line is are AgentMaster/SidePanelHeader.h's; every one wears a
        // picture (AgentSidePanelIcons.h).
        // top-row "Sum" toggle, the curled page (beside the ⋯ menu button in either dock): checked == the
        // selected session's summary area is SHOWN below the cards (the default); unchecked == hidden, the cards
        // fill the panel and each card shows the rich session tooltip beside the panel on hover (SIDE_PANEL.md
        // §2d). A REAL ToggleButton (the Sessions page's scope-toggle idiom) so the accent fill IS the state — kept pinned to
        // !_sidePanelSummaryHidden by _SidePanelUpdateSumButton (a click flips IsChecked itself before Click fires).
        winrt::Windows::UI::Xaml::Controls::Primitives::ToggleButton _sidePanelSumBtn{ nullptr };
        // Agentmaster (SIDE_PANEL.md §2r, §2w): the header's CLOSED button, the pile of cards beside Sum (id am.side.sess, its
        // first name). A TRISTATE: each click steps the list on — open sessions, open and closed, only closed — and the pile's
        // ✕ fills up with red to say which (_SidePanelUpdateSessButton). A real ToggleButton whose IsChecked the members pin
        // (lit while closed sessions are listed; a click flips IsChecked itself before Click fires); resting on it opens its
        // hover panel (the history's count and the text's extra scopes).
        winrt::Windows::UI::Xaml::Controls::Primitives::ToggleButton _sidePanelSessBtn{ nullptr };
        // The pile's ✕, as two brushes: its left arms and its right arms (AgentPaintClosedPile). The picture is never rebuilt.
        winrt::Windows::UI::Xaml::Media::SolidColorBrush _sidePanelSessLeftArms{ nullptr };
        winrt::Windows::UI::Xaml::Media::SolidColorBrush _sidePanelSessRightArms{ nullptr };
        // Agentmaster (SIDE_PANEL.md §2w; the user's request of 2026-12-25, "make the search bar on the sidemenu can be hidden via
        // a search icon. it also hides the filters and only cards remain"): the SEARCH button, the magnifier beside the funnel.
        // Lit == the filter box, the stats line and the chips are shown; a click hides or shows them, and what they filter keeps
        // filtering (_SidePanelToggleSearchBar). IsChecked is pinned to !_sidePanelSearchHidden like Sum's.
        winrt::Windows::UI::Xaml::Controls::Primitives::ToggleButton _sidePanelSearchBtn{ nullptr };
        // Its blue DOT: something in the hidden box still narrows the list (SidePanelSearchDotShown). A shape of its own over
        // the button's top corner, in the button's grid cell and moved with it (_SidePanelApplyHeaderOrder) — never inside the
        // button, whose rounded template would clip it.
        winrt::Windows::UI::Xaml::FrameworkElement _sidePanelSearchDot{ nullptr };
        // The white strokes of the magnifier and of the funnel: black while their button is lit (AgentSetHeaderInk), because a
        // drawn picture does not take its button's foreground as text does.
        winrt::Windows::UI::Xaml::Media::SolidColorBrush _sidePanelSearchInk{ nullptr };
        winrt::Windows::UI::Xaml::Media::SolidColorBrush _sidePanelFilterInk{ nullptr };
        std::wstring _sidePanelSearchTip; // the Search button's tooltip as last written (written again only when it changes: a list update runs often)
        // Agentmaster (SIDE_PANEL.md §2w): ‹ › in the header, at its far end by the terminal — the tab row's own pair again
        // (TAB_TRAIL.md): the same clicks, lists, holds and dimming, wired by the same _TabTrailWireButton and repainted by the
        // same _TabTrailRefreshButtons. Each has a face gate of its own (its tooltip + state as last applied; empty == never).
        winrt::Windows::UI::Xaml::Controls::Button _sidePanelBackBtn{ nullptr };
        winrt::Windows::UI::Xaml::Controls::Button _sidePanelForwardBtn{ nullptr };
        std::wstring _sidePanelBackFace;
        std::wstring _sidePanelForwardFace;
        // The strip of header buttons in the ⋯ menu (SIDE_PANEL.md §2w "The buttons you see"), while a menu holds one: weak, as
        // the menu empties itself at its next open. A click in it — or another window's, through the settings broadcast —
        // repaints it in place, because the menu stays open while the user picks.
        winrt::weak_ref<winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem> _sidePanelButtonsStrip{ nullptr };
        size_t _sidePanelButtonsStripCell{ SIZE_MAX }; // the strip's cell the keyboard is on (← →), SIZE_MAX == none: drawn with a brighter edge
        // Agentmaster (SIDE_PANEL.md §2r): the list's last line while history is on its way ("Loading 40 more… (120 of 1,284)"), or
        // while the filter asks for closed tabs the header's Closed toggle keeps out of the list (§2l "Closed tabs") — the
        // bottom spacer's child, bottom-aligned; the realize pass adds its height to the spacer while it shows, so it sits
        // under the last loaded card and never moves the content above it. Collapsed while there is nothing to say.
        winrt::Windows::UI::Xaml::Controls::TextBlock _sidePanelCardsFooter{ nullptr };
        // top-row ⋯ button, the OUTERMOST of the line — at the window's edge, where the collapse chevron was (SIDE_PANEL.md
        // §2i): the rightmost docked right, the leftmost docked left (the line mirrors with the dock,
        // _SidePanelApplyHeaderOrder). Its MenuFlyout (held by the button's Flyout property) carries what the header's other
        // buttons did: Scroll to the selected tab (⌖, a check) · Card scope ▸ (LOCAL / GLOBAL) · Card order ▸ (the five
        // board orders) · a separator · the strip that shows and hides the header's buttons, and what ‹ › go to (§2w) · a
        // separator · Dock on the left / right (⇄) · Collapse the side panel (« / ») — then, after another
        // separator, Sessions… (the Sessions browser, a copy of the tab row ▾ menu's item, 2026-11-24: _ShowSessionsPage) and
        // Settings (the Agent Manager's cog over the tab on screen, 2026-11-20: _OpenAgentmasterSettingsInPlace). The menu
        // keeps no state: _SidePanelFillMoreMenu rebuilds its items from the live settings at every open; only its placement
        // (aligned on ⋯'s outer edge) is set ahead, by the dock apply. A member (not a local, like ⇄ was) so the one
        // AutomationId block names it with the panel's other controls.
        winrt::Windows::UI::Xaml::Controls::Button _sidePanelMoreBtn{ nullptr };
        // The header grid (SIDE_PANEL.md §1, §2w): line 1 = the eight buttons and a star spacer in nine columns, line 2 = the
        // filter box (with the AI toggle over its right end) spanning all nine. Kept so every dock apply can mirror line 1
        // (_SidePanelApplyHeaderOrder: the spacer's column, each button's column and whether it shows, the menu's placement)
        // and so the Search button can take line 2 away (_SidePanelApplySearchBar); nothing else re-lays the header after the
        // build.
        winrt::Windows::UI::Xaml::Controls::Grid _sidePanelHeader{ nullptr };
        winrt::Windows::UI::Xaml::Controls::Button _sidePanelStripBtn{ nullptr }; // the collapsed panel's LEATHER CARD (SIDE_PANEL.md §2q): the whole 12 x 40 DIP card is this button — its background the leather's body, its content the face (_sidePanelStripFace); am.side.expand
        // The vertical card list (inside its own ScrollViewer). VIRTUALIZED (SIDE_PANEL.md §2f): its children are
        // ALWAYS [top spacer][the cards of the realized rows, in row order][bottom spacer] — the spacers stand in
        // for every row without a card, so the list's height is the same whichever rows are realized.
        winrt::Windows::UI::Xaml::Controls::StackPanel _sidePanelCards{ nullptr };
        winrt::Windows::UI::Xaml::Controls::ScrollViewer _sidePanelCardsScroll{ nullptr }; // the card list's ScrollViewer: its offset + viewport decide which rows are realized (ViewChanged / SizeChanged re-check)
        winrt::Windows::UI::Xaml::Controls::Border _sidePanelCardsTopSpacer{ nullptr }; // _sidePanelCards' FIRST child: the height of the rows above the realized range (first * stride); transparent, so a wheel over it still reaches the ScrollViewer
        winrt::Windows::UI::Xaml::Controls::Border _sidePanelCardsBottomSpacer{ nullptr }; // _sidePanelCards' LAST child: the height of the rows below the realized range ((count - last) * stride)
        winrt::Windows::UI::Xaml::Controls::TextBlock _sidePanelCountText{ nullptr }; // dim "N shown / M live" line under the header (reads the filter's effect at a glance)
        winrt::Windows::UI::Xaml::Controls::Grid _sidePanelSummaryHost{ nullptr }; // the bottom area hosting the fill-mode AgentTabOverlay summary panel (or the no-selection hint)
        winrt::Windows::UI::Xaml::Controls::TextBlock _sidePanelSummaryHint{ nullptr }; // "select a session…" placeholder shown while nothing is bound below
        // The leather card's FACE (SIDE_PANEL.md §2q; AgentBuildLeatherCardFace): the gloss, grain, rim, stitches and chevron
        // over the button's body — _sidePanelStripBtn's content, not hit-testable. Rebuilt by _SidePanelStripSkin only when the
        // leather or the display scale changes (the grain is written per device pixel); a dock flip only mirrors it.
        winrt::Windows::UI::Xaml::Controls::Grid _sidePanelStripFace{ nullptr };
        // What the card's skin was last made for (_SidePanelStripSkin's change gate): the leather + 1 (low byte), the dock
        // (bit 8: left), the display scale in hundredths (from bit 16). 0 == never skinned. Written only by
        // _SidePanelStripSkin, and only after a skin that did not throw (so a failed one is tried again).
        uint64_t _sidePanelStripSkinKey{ 0 };
        winrt::Windows::UI::Xaml::Controls::Grid _sidePanelExpandedRoot{ nullptr }; // the EXPANDED state's whole content (header + count + body) — one element to toggle against the collapsed card, so collapse never squeezes live controls into a narrow column
        // --- The collapsed card's AUTO-HIDE (SIDE_PANEL.md §2m, §2q; the rule is AgentMaster/SidePanelStripReveal.h) ---
        // The COLLAPSED state's way back: the LEATHER CARD, 12 x 40 DIPs, 80 DIPs below the content's top on the docked edge
        // (AgentMaster/SidePanelLeatherCard.h), its only child the card's button (_sidePanelStripBtn). It FLOATS: a child of
        // ContentArea spanning all three columns, aligned to the docked edge and above the tab content, so showing and hiding
        // it never changes the terminal's size (a collapsed panel takes no column). Collapsed (Visibility) while the panel is
        // expanded; while the panel is collapsed it stays Visible and is hidden by Opacity 0 + IsHitTestVisible false —
        // ⚠ never by Visibility: the card must stay in the UI Automation tree with its rectangle (the e2e driver clicks it
        // with the real pointer, which brings the card in; a screen reader invokes it). Named "strip" for the full-height
        // strip the card replaced (2026-11-20): the auto-hide's members kept their names.
        winrt::Windows::UI::Xaml::Controls::Grid _sidePanelStripHost{ nullptr };
        // The card's state, the two flags of ::Agentmaster::SidePanelStripReveal (kept as bools so this header needs no
        // include): shown == on screen; dismissed == it stepped aside for a press or a drag at the edge and waits for the
        // pointer to leave. Never both. Written only by _SidePanelStripApply.
        bool _sidePanelStripShown{ false };
        bool _sidePanelStripDismissed{ false };
        // The device of the last pointer event the content area saw while collapsed: true == a mouse or a pen (it moves the
        // cursor the watch reads), false == a finger (the watch then judges nothing: the cursor is not where the finger was).
        bool _sidePanelStripPointerHovers{ true };
        // The after-collapse linger's deadline (GetTickCount64 ms; 0 == none): until then the card stays wherever the pointer
        // is, so the user sees where the panel went. Set by _SidePanelStripShowAfterCollapse, cleared when the card hides.
        uint64_t _sidePanelStripLingerUntilTick{ 0 };
        // The WATCH: a slow timer that runs only while the card shows or waits for the pointer to leave, and only after a
        // device that moves the cursor (_sidePanelStripPointerHovers). It reads the mouse cursor, because a pointer that
        // leaves the window (the card's edge is usually the window's edge) sends the content area no further event.
        // Created at its first start; stopped in ~TerminalPage (UI-affine: guarded).
        winrt::Windows::UI::Xaml::DispatcherTimer _sidePanelStripWatch{ nullptr };
        // --- The card's POINTER WATCH, fed by the message loop (UI_THREAD.md §20f, item 3; the owner's pick "The loop
        // feeds both watches") ---
        // Every XAML handler registered on an ancestor with handledEventsToo costs every pointer move over the terminal a
        // raise (60-90 µs each in a VM, tools/xaml-pointer-watch-probe). The card's two handlers on ContentArea are
        // therefore attached only while the panel is collapsed (_SidePanelUpdatePointerWatch), and the MOVE handler only
        // until the window host's message loop delivers this window's moves (ContentPointerMoved): from then on the loop
        // feeds the card's rule and no move raises a handler of the panel. The PRESS handler stays (a click, not a move: it
        // also needs the event's own source, the card's button). Both are boxed ONCE at the build, so RemoveHandler finds them.
        winrt::Windows::Foundation::IInspectable _sidePanelStripMoveHandler{ nullptr }; // the boxed PointerMoved handler (handledEventsToo)
        winrt::Windows::Foundation::IInspectable _sidePanelStripPressHandler{ nullptr }; // the boxed PointerPressed handler (handledEventsToo)
        bool _sidePanelStripMoveAttached{ false }; // _sidePanelStripMoveHandler is on ContentArea now
        bool _sidePanelStripPressAttached{ false }; // _sidePanelStripPressHandler is on ContentArea now
        // The message loop has delivered a move of this window (ContentPointerMoved ran once): the XAML move handler is never
        // attached again in this window's life. A window whose moves never reach the loop keeps that handler (the fallback).
        bool _sidePanelLoopFeedsMoves{ false };
        // What ContentPointerMovesWanted() answers — the panel is built and collapsed; ContentPointerMovesWantedChanged is
        // raised when it flips (_SidePanelUpdatePointerWatch is its only writer).
        bool _sidePanelLoopMovesWanted{ false };
        // ContentArea's top-left in the island's DIPs, so a loop move (island DIPs) becomes area-local by one subtraction —
        // no transform object per move. Read by _SidePanelRefreshAreaOrigin at every layout apply while collapsed (a size
        // change of the area, which every move of its top comes with: the tab row docking above it or floating over it, full
        // screen, focus mode), and corrected at every press over the area while collapsed (the event's two points). ⚠ A move
        // of the area that changes neither its size nor goes through a press would read a stale origin until the next one.
        float _sidePanelAreaOriginX{ 0.0f };
        float _sidePanelAreaOriginY{ 0.0f };
        // --- The collapsed card's REACH (SIDE_PANEL.md §2t; the rule is AgentMaster/SidePanelCardReach.h) ---
        // This window's count (the user's pick "Each window its own", 2026-11-27): how many distinct local days it was used
        // with its panel collapsed since the last day its panel was open, and the local day the count last moved (days since
        // 1970-01-01; 0 == no day yet). Up to 5 days the card keeps the whole-edge reach; from the 6th, only a pointer within
        // 15 DIPs of the card brings it in. Seeded from the window record when the panel builds, captured into it by
        // _CaptureWindowRecord; moved ONLY by _SidePanelCardNoteDayOfUse (a day of use) and _SidePanelCardNotePanelOpen (an
        // expand or a collapse). Plain integers (::Agentmaster::SidePanelCardDays's two fields), so this header needs no include.
        int32_t _sidePanelCardLastDay{ 0 };
        int32_t _sidePanelCardDaysUnopened{ 0 };
        // When the pointer path next reads the local date (GetTickCount64 ms; 0 == at the next event): the date is read at
        // most once a minute while the pointer moves over a collapsed panel's window, so counting a day of use costs every
        // other pointer event one tick compare. Tradeoff: a day that starts while the pointer moves is counted up to a minute
        // late — harmless, the count only decides the card's reach from the next day on.
        uint64_t _sidePanelCardDayCheckDueTick{ 0 };
        // The bottom area's summary renderer: a real AgentTabOverlay in fill-host mode for the SELECTED
        // session — maximal reuse of the per-tab summary business logic (analyze/render/JUMP/times/
        // wrap-truncate-previous toggles). DELIBERATELY NOT in _claudeOverlays: that map is keyed by
        // session id and already holds the session's own per-tab overlay when its tab lives here —
        // inserting this one would clobber it. Released (observer detached) on rebind + teardown.
        winrt::com_ptr<implementation::AgentTabOverlay> _sidePanelSummaryOverlay{ nullptr };
        std::wstring _sidePanelSummaryId; // which session the bottom overlay is bound to ("" == hint shown)
        std::wstring _sidePanelSelectedId; // the selected card's session id ("" == none) — kept in step with the Manager lens both ways
        std::wstring _sidePanelSearchText; // the filter box's current raw text (parsed per rebuild)
        // --- The card list, updated IN PLACE (SIDE_PANEL.md §2c) and VIRTUALIZED (§2f) ---
        // THE ROWS: every session the list shows (scope + filter + order), as of the last list update
        // (_SidePanelRebuildCards), and the model each row's card shows or would show (parallel vectors). Only the
        // rows of the realized range [_sidePanelRealizedFirst, _sidePanelRealizedLast) have cards; a scroll realizes
        // other rows from these stored models without touching the registry.
        std::vector<std::wstring> _sidePanelRowIds;
        std::vector<AgentSidePanelCardModel> _sidePanelRowModels;
        size_t _sidePanelRealizedFirst{ 0 }; // the first realized row (an index into _sidePanelRowIds)
        size_t _sidePanelRealizedLast{ 0 }; // one past the last realized row (== first: no card exists)
        // The height of one row — a card plus its vertical margins, DIPs — that the spacers and the realized range
        // are computed with: the MEDIAN of the realized cards' measured heights (AgentMaster/VirtualListWindow.h
        // MedianRowHeight), so one taller card cannot move it. 0 until a card was measured (the default estimate
        // kSidePanelCardDefaultStride applies until then).
        double _sidePanelCardStride{ 0.0 };
        bool _sidePanelRealizeQueued{ false }; // a coalesced realized-range re-check is queued (_SidePanelQueueRealize) — the ScrollViewer's SizeChanged burst and the post-layout measure fold into it
        bool _sidePanelRealizing{ false }; // a _SidePanelSyncRealizedCards pass is running — a ViewChanged it causes (a spacer resize can move the offset) never re-enters it
        // id -> its card: the elements + the model they show — the REALIZED rows only. A list update edits the
        // card of every realized session that stays (only the values that changed), creates cards for rows newly
        // realized, and drops the cards of rows that left the realized range or the list; a selection change
        // restyles two borders through it; the ⌖ reveal realizes its row first, then finds its card in it. Never
        // rebuilt wholesale except by _SidePanelResetCards.
        std::unordered_map<std::wstring, AgentSidePanelCardView> _sidePanelCardViews;
        // The card ids in EXACTLY the order of the cards between the two spacers of _sidePanelCards.Children() —
        // the "current" list the planner (AgentMaster/KeyedListDiff.h) turns into the new realized order with the
        // fewest removes / inserts / moves, edited op by op alongside the panel (child index = mirror index + 1, the
        // top spacer being child 0) so the two never differ (a mismatch resets the list).
        std::vector<std::wstring> _sidePanelCardOrder;
        std::wstring _sidePanelCountValue; // the count line's text as last written — written again only when it changes
        // The cards' bookmark tags, cached per session id: a row re-reads its session-store file only when
        // ::Agentmaster::SessionTagsEpoch() moved (a tag or tag color changed anywhere in this process) or the
        // session is new to the list — never one stat per row per update. Pruned to the listed rows (every row's
        // model carries its tags, realized or not).
        std::unordered_map<std::wstring, std::vector<std::wstring>> _sidePanelTagsById;
        std::map<std::wstring, std::wstring> _sidePanelTagColors; // one LoadAllTagColors() per epoch, read only once a rendered card is tagged
        bool _sidePanelTagColorsLoaded{ false }; // _sidePanelTagColors holds this epoch's read
        uint64_t _sidePanelTagsEpoch{ UINT64_MAX }; // the epoch the two caches were read at (UINT64_MAX = never read)
        // SESSION_NOTES.md §4c: the cards' "has a note" flags, cached per session id like the tags above — a row reads its
        // session's note (one record-cache stat) only when it is new to the list or ::Agentmaster::SessionNotesEpoch() moved
        // (a note changed anywhere in this process), never per row per update. Pruned to the listed rows with the tags.
        std::unordered_map<std::wstring, bool> _sidePanelNoteById;
        uint64_t _sidePanelNotesEpoch{ UINT64_MAX }; // the notes epoch _sidePanelNoteById was read at (UINT64_MAX = never read)
        // Live layout state — the per-window truth _CaptureWindowRecord persists. Fractions are of the
        // CONTENT AREA width (vertical) / the panel body height (horizontal split); both stay inside
        // the load-time bands ((0.10,0.50] / (0.15,0.85)) because the drag clamps write them.
        double _sidePanelWidthFraction{ 0.22 };
        double _sidePanelSplitFraction{ 0.5 };
        bool _sidePanelCollapsed{ false };
        // The "Sum" toggle's state: true == the summary area (and its splitter) is HIDDEN, the cards fill the
        // body, and every card shows the RICH session tooltip beside the panel on hover; false (the default) ==
        // the classic layout (cards over the selected session's summary, each card with its small floating tip).
        // Same persistence contract as _sidePanelCollapsed: per window (WindowRecord::sidePanelSummaryHidden) and
        // the last change sets the new-window default (AppSettings::sidePanelSummaryHidden).
        bool _sidePanelSummaryHidden{ false };
        // Agentmaster (SIDE_PANEL.md §2w): the SEARCH button — true == the filter box, the stats line and the chips are hidden and
        // only the cards are left under the header's buttons. What they filter keeps filtering. Per window
        // (WindowRecord::sidePanelSearchHidden) with the last change as the new-window default
        // (AppSettings::sidePanelSearchHidden), the "Sum" contract.
        bool _sidePanelSearchHidden{ false };
        // The AI view was on when the box was hidden (SIDE_PANEL.md §2w): it lives in that box, so it is closed with it and
        // comes back when the box does. True only while _sidePanelSearchHidden. While it is set the box's text is an unsent
        // REQUEST, never a filter (_SidePanelSetAiMode), nothing empties it (_SidePanelClearFilterText), and the window record
        // still says the AI view is on.
        bool _sidePanelAiWaits{ false };
        // Agentmaster (SIDE_PANEL.md §2r): closed sessions are listed. With _sidePanelHistoryOnly (§2w) the pair is what the
        // Closed button steps through: neither == open sessions; this alone == the closed ones below the open cards; both ==
        // ONLY the closed ones. Per window (WindowRecord::sidePanelHistory / sidePanelHistoryOnly) with the last change as the
        // new-window default (AppSettings' two fields), the "Sum" contract. _sidePanelHistoryOnly is never true alone:
        // _SidePanelStepClosedView, their one writer after the build, sets both from one SidePanelClosedView.
        bool _sidePanelHistoryOn{ false };
        bool _sidePanelHistoryOnly{ false };
        // Agentmaster (SIDE_PANEL.md §2r): what the typed text ALSO matches while "Sess" is on — the hover panel's scope rows, a
        // mask of SidePanelHistory.h's kSidePanelHistoryScope* bits (0 = names, folders, branches, ids only). Per window with a
        // last-change default, like the toggle itself.
        uint32_t _sidePanelHistoryScopes{ 0 };
        // Agentmaster (SIDE_PANEL.md §2r): the history's query, result, ranges, content search and hover panel (complete in
        // TerminalPage.AgentSidePanel.cpp); made by _InitAgentSidePanel, null before it.
        std::shared_ptr<AgentSidePanelHistoryState> _sidePanelHistory;
        // Agentmaster (SIDE_PANEL.md §2r): how many of the list's rows (_sidePanelRowIds) are OPEN cards — the closed rows the
        // "Sess" history appends start here. Written by every list update; equal to the row count without history.
        size_t _sidePanelOpenRowCount{ 0 };
        // Agentmaster (SIDE_PANEL.md §2r): the list row whose card wears the DIVIDER band (the first closed row), or SIZE_MAX when
        // no closed row is listed. The realize pass reads it for the band's geometry (SidePanelListGeometry).
        size_t _sidePanelHistoryHeaderRow{ SIZE_MAX };
        // The card list's SCOPE: false == LOCAL — only the sessions whose tab is hosted in THIS window
        // (_HostedSessionIds), the default ALWAYS; true == GLOBAL — every window's live sessions.
        // Persisted PER WINDOW ONLY (WindowRecord::sidePanelGlobal, absent == LOCAL) and deliberately
        // NEVER exported as an AppSettings default (unlike the fractions/collapse above): a new window
        // must start on its own tabs, so one window's fleet-wide view can't leak into another's list.
        bool _sidePanelGlobal{ false };
        // The hosted-session set the LOCAL list was last built from. The periodic tick diffs the live
        // set against it because a tab docked into / torn out of this window changes _claudeTabs with
        // NO registry notify (the moved session stays live + unchanged — _DetachClaudeTabForMove drops
        // only the per-window binding), so the registry-drain trigger alone would leave a LOCAL list
        // stale. Empty while GLOBAL (the drain is complete there; nothing to diff).
        std::unordered_set<std::wstring> _sidePanelRenderedLocalIds;
        bool _sidePanelBuilt{ false }; // _InitAgentSidePanel completed — the master gate for every side panel entry point
        bool _sidePanelDirty{ false }; // a rebuild was deferred (min-gap throttle, or collapsed) — the periodic tick / expand catches up
        bool _sidePanelLayoutQueued{ false }; // a coalesced _SidePanelApplyLayout tick is queued (_SidePanelQueueLayout) — later triggers fold into it
        // The ⌖ scroll-to-tab REVEAL, one-shot per tab selection: the session whose card the list still owes a
        // scroll ("" == none owed). Set by _SidePanelRevealTabCard, consumed by the first reveal tick that finds
        // the session's row, or learns that the typed text or a filter hides its card (the stand-in on top of the
        // list then takes the light: SIDE_PANEL.md §2x). It deliberately survives a session that is not listed yet
        // (a just-launched one, a collapsed panel), so the NEXT rebuild or the expand pays it. Cleared by a card
        // click (the user's own pick outranks it), by selecting a tab with no card, and by turning the toggle off —
        // a stale one would yank the list somewhere you've left.
        std::wstring _sidePanelRevealPendingId;
        bool _sidePanelRevealQueued{ false }; // a coalesced reveal tick is queued (_SidePanelQueueReveal) — rapid Ctrl+Tab cycling folds into ONE scroll, to the LAST tab
        // SIDE_PANEL.md §2j: the owed reveal is a PIN's (_SidePanelSetPinned: the card just moved to the top of the list, and the
        // list scrolls to it so the user sees where it went), not a tab selection's — so it is paid whatever the ⌖ setting says.
        // Set together with _sidePanelRevealPendingId; cleared whenever that debt is consumed or replaced (a tab selection's own
        // reveal, or its drop, replaces a pin's: the user moved on).
        bool _sidePanelRevealForced{ false };
        // Agentmaster (SIDE_PANEL.md §2x): the card of the tab on screen — its session, its stand-in, the glide and the light
        // under way (complete in TerminalPage.AgentSidePanel.cpp); made by _InitAgentSidePanel, null before it.
        std::shared_ptr<AgentSidePanelTabCard> _sidePanelTabCard;
        uint64_t _sidePanelLastRebuildMs{ 0 }; // GetTickCount64 of the last card rebuild (the min-gap throttle anchor)
        uint64_t _sidePanelNextTimingMs{ 0 }; // next GetTickCount64 at/after which the in-place timing-text refresh runs (~30s cadence)
        // --- The header's "+" LAUNCHER (SIDE_PANEL.md §2e) ---
        // A click on "+" opens a CARD at the click point holding the Agent Manager's own launch row — the shared
        // AgentLaunchBar: [kind ⌄] [ box ] [Launch Claude] [Fork] — so a session starts from the side panel without leaving
        // the tab. Since 2026-11-14 it is THE LAUNCHER PANEL (the members below it): the tab strip's "+" opens the same card,
        // the kind chip starts Claude, Codex or any Windows Terminal shell, and the models / presets are pills of the card.
        // The card is built on the FIRST open (_SidePanelEnsureLaunchCard) and kept for the window's life; a window that never
        // opens it pays nothing. Closed by a press outside it, Esc, the "+" that opened it again, a launch, a tab switch, a
        // collapse and a dock flip. UI-thread-only, like every side panel member.
        // The "+" header button (line 1: the innermost of the tools, on the terminal's side of the funnel — the user's swap of
        // 2026-11-10; the line mirrors with the dock, _SidePanelApplyHeaderOrder). Its face is the drawn green +
        // (AgentSidePanelIcons.h, SIDE_PANEL.md §2w), one size with every other tool's; its accessible name is "Launch a
        // session", never a "+".
        winrt::Windows::UI::Xaml::Controls::Button _sidePanelLaunchBtn{ nullptr };
        // Agentmaster (AI_TITLES.md §14, SIDE_PANEL.md §2k): WHERE the session a launch dialog starts opens its tab. Named by the
        // menu line that opened the dialog, and turned into a strip slot only when the user launches (_LaunchSlotFor): the dialog
        // can stand open while tabs move, close, or leave for another window. A default one is the end of this window's strip.
        struct LaunchPlace
        {
            winrt::weak_ref<TerminalApp::Tab> besideTab{ nullptr }; // right after this tab of THIS window (a tab's own menu). Gone by the launch: besideSession decides
            std::wstring besideSession; // right after this session's tab, in the window that hosts it (a card's menu); "" = nowhere in particular
            bool background{ false }; // behind what is on screen (_openClaudeTabInBackground): the Sessions page's row menu, whose list stays open for more
            // Started on the Agent Manager page, or on a surface that can stand over it (the side panel's cards, the "+" card):
            // the launch then runs through _LaunchFromManagerPage, which decides when it RUNS — after a dialog — whether the page is on
            // screen: behind it and selected there, else in front, as from a tab (MGR-K1, 2026-10-23).
            bool fromManagerPage{ false };
            std::wstring origin; // the call site, for the log ("tab-menu", "board", "sessions-row", …)
        };
        // The card's Popup, parented into Root() across its three rows (the tag editor's recipe), so its offsets are
        // Root-relative and it can sit anywhere in the window; null until the first click.
        winrt::Windows::UI::Xaml::Controls::Primitives::Popup _sidePanelLaunchPopup{ nullptr };
        // The card itself (dark, the tag editor's look): the outside-press boundary, the key handlers' owner, the
        // placement's measured size, and the focus-restore test ("was focus inside the card when it closed?").
        winrt::Windows::UI::Xaml::Controls::Border _sidePanelLaunchCard{ nullptr };
        // The card's launch bar: the Agent Manager's launch code verbatim (AgentLaunchBar.h) — a kind-chip host (Claude, Codex,
        // the shells) without Launch's hover menu, whose drop-down lives in Root() under the card. Shut down in ~TerminalPage
        // (its timers and menus are UI-affine).
        std::shared_ptr<AgentLaunchBar> _sidePanelLaunchBar;
        // Where the card's corner sits, in Root() coordinates: the "+" press point (the tooltip-like placement the user
        // asked for), else the "+" button's bottom center. Kept while open, so a re-placement after a size change
        // stays anchored to the same point.
        winrt::Windows::Foundation::Point _sidePanelLaunchAnchor{ 0.0f, 0.0f };
        // _sidePanelLaunchAnchor holds a press on "+" that its Click has not consumed yet. Cleared by the Click and by
        // the button's PointerCaptureLost (a press that ended off the button, without a click), so a Click without a
        // press of its own (UI Automation) never reuses a stale point.
        bool _sidePanelLaunchAnchorFromPress{ false };
        bool _sidePanelLaunchPlaceQueued{ false }; // a coalesced fit + placement tick is queued (_SidePanelQueueLaunchCardPlacement) — the card's / Root's SizeChanged burst folds into it
        bool _sidePanelLaunchHooked{ false }; // the card's two Root() hooks (the outside-press close, the resize re-placement) are registered — once per page, even when a failed build is retried
        bool _sidePanelLaunchCardDockLeft{ true }; // the dock side when the card opened: a settings broadcast that moved the dock closes the card (its "+" moved away)
        double _sidePanelLaunchBoxWidth{ 0.0 }; // the card box's width as last fitted (_SidePanelFitLaunchBox) — written again only when it changes
        // The key the card's PreviewKeyDown armed (Enter / Escape; None = nothing armed) and what its key-up does. The
        // card acts on the KEY-UP (the AgentModelPrompt.h rule): closing on the key-down would hand the rest of the
        // keystroke — the CR / ESC character — to the terminal that takes focus next (a submitted draft, an
        // interrupted turn).
        winrt::Windows::System::VirtualKey _sidePanelLaunchArmedKey{ winrt::Windows::System::VirtualKey::None };
        enum class SidePanelLaunchKeyAction : uint8_t
        {
            None, // nothing armed
            Close, // Escape with the drop-down closed: close the card
            Launch, // Enter on the focused Launch button, or in one of the card's boxes: what Launch's click does
            Fork, // Enter on the focused Fork button: what its click does
        };
        SidePanelLaunchKeyAction _sidePanelLaunchArmedAction{ SidePanelLaunchKeyAction::None };
        // --- THE LAUNCHER PANEL (TAB_STRIP.md "The + button: the launcher", SIDE_PANEL.md §2e) ---
        // The user's picks of 2026-11-14: the tab strip's "+" opens THIS card too (its ▾ is gone), and the card grew from one
        // row into a panel — the row ([kind ⌄] [ box ] [Launch] [Fork]: the kind chip opens Claude / Codex / every Windows
        // Terminal profile), then, for a new Claude session only, a MODEL row and a PRESET row of pills (every choice one click
        // and visible: "One + panel, no ▾"), then a footer (Sessions… · Agentmaster settings — the cog in place,
        // _OpenAgentmasterSettingsInPlace · Windows Terminal ⌄). Built with the card (_SidePanelEnsureLaunchCard), kept for the
        // window's life; UI-thread-only.
        winrt::Windows::UI::Xaml::Controls::Grid _launcherModelRow{ nullptr }; // "MODEL" + its pills; collapsed unless a new Claude session (LauncherShowsModelRows)
        winrt::Windows::UI::Xaml::Controls::Panel _launcherModelPills{ nullptr }; // the MODEL pills' wrap panel (Default · the launch models · Specify… · a Specify… pick)
        winrt::Windows::UI::Xaml::Controls::Grid _launcherPresetRow{ nullptr }; // "PRESET" + its pills; collapsed with the MODEL row, and while there is nothing to show
        winrt::Windows::UI::Xaml::Controls::Panel _launcherPresetPills{ nullptr }; // the PRESET pills' wrap panel (the visible presets, or one "Add presets…")
        winrt::Windows::UI::Xaml::Controls::Border _launcherFooter{ nullptr }; // the footer line: Sessions… · Agentmaster settings · Windows Terminal ⌄
        // A model id typed into "Specify…" while the card is open: shown as its own lit pill (with Default's place unchanged),
        // so what Launch starts is always visible. Cleared at every open (the card opens on Default).
        std::wstring _launcherCustomModel;
        // True while the OPEN card came from the TAB STRIP's "+" (its click, Ctrl+Shift+T / Ctrl+Shift+Space, a folder dropped on
        // it): its press counts as inside the card (a second click closes it), and a side-panel-only close (a dock flip, a
        // collapse) does not apply to it. False for the side panel's "+".
        bool _launcherFromTabStrip{ false };
        // The pill rows' width as last fitted (_SidePanelFitLaunchBox): the row above's width less the label column, so the
        // wrap panels — measured with no width limit inside the card's Popup — wrap where the row ends. Written on a change only.
        double _launcherPillsWidth{ 0.0 };
        // The pills' inputs at their last build (_LauncherRebuildPills): the launch models, the preset entries, the custom pick
        // and the lit target, joined. An open whose inputs are unchanged rebuilds nothing.
        std::wstring _launcherPillsSignature;
        // --- The card's MESSAGE and TITLE rows, and where its launch goes (AI_TITLES.md §14; the user's request of 2026-12-25: "I
        // want the fork session and new session dialogs to have the title user can input + a new automated title suggested in them
        // + refresh title button", and their picks on mockups the same day) ---
        // The two rows between the launch row and the MODEL pills: the optional first message, and the title with its suggestions
        // (AgentLaunchRows.h). Built with the card, kept for the window's life; shut down in ~TerminalPage (its timer and pulses are
        // UI-affine). Shown for a new Claude session only, like the pills (_LauncherUpdateRows).
        std::shared_ptr<AgentOpeningFields> _launcherFields;
        // Where the OPEN card's launch opens its tab: the place the menu line named, or the "+" buttons' (the end of the strip,
        // behind the Agent Manager page while it shows). Set by every open.
        LaunchPlace _launcherPlace;
        // The session the user was on when the card opened (the focused tab's, or the one whose menu it was): a guess at titles
        // may go on its last exchange. "" = none.
        std::wstring _launcherPreviousId;
        // True while the OPEN card came from a menu's "Open New Session Here…": neither "+" owns it, so a press on either closes it
        // and reopens it there, and a dock flip or a collapse leaves it alone.
        bool _launcherFromMenu{ false };
        // The caret waits in the MESSAGE box, not in the folder box: the menu line chose the folder already, or a message typed a
        // moment ago came back and an Enter would send it. Decided at every open.
        bool _launcherCaretInMessage{ false };
        // Agentmaster (HOOKS.md "Interrupted turns"; AI_TITLES.md §14; TerminalPage.AgentLaunchDialogs.cpp): the FORK DIALOG — its
        // elements and the fork it was opened for. Built on the first fork, kept for the window's life; complete in that file.
        struct ForkDialog;
        std::shared_ptr<ForkDialog> _forkDialog;
        // --- The tab strip's scroll arrows (TAB_STRIP.md "The scroll arrows") ---
        // True once the `<` / `>` buttons' containers were found in the strip's ScrollViewer template and centred on the row
        // (_EnsureTabStripScrollArrowsCentered): later calls then cost one bool test.
        bool _tabStripScrollArrowsCentered{ false };
        // --- The side panel's FILTERS (SIDE_PANEL.md §2l) ---
        // The user's request of 2026-11-08: a FILTER button "like the +" whose click opens a menu — By Folder (the "+" card's
        // picker), By State, By Tag, four flags, Active within — that stays open while you pick, and a row under the filter box,
        // shown only while a filter is on, that says what the list is filtered by (the count, a chip per filter, Clear). This
        // window's filters: the one record every surface reads and _SidePanelSetFilters alone writes. Persisted per window
        // only (WindowRecord::sidePanelFilters, seeded at the build, captured by _CaptureWindowRecord); never a global default.
        ::Agentmaster::SidePanelFilters _sidePanelFilters;
        // The FUNNEL (header line 1: between "+", the user's swap of 2026-11-10, and Search, their pick of 2026-12-25: "Beside the
        // funnel"; _SidePanelApplyHeaderOrder). A ToggleButton for its accent look alone: IsChecked is pinned to "a menu filter
        // narrows the list" (_SidePanelUpdateFilterButton) — its own click's self-flip is undone. It works the same while the
        // Search button hides the filter box (§2w): what is picked in its panel applies.
        winrt::Windows::UI::Xaml::Controls::Primitives::ToggleButton _sidePanelFilterBtn{ nullptr };
        // The funnel's PANEL: a Root()-parented Popup holding a dark card (the "+" card's recipe), NOT a light-dismiss flyout
        // or a MenuFlyout — a menu closes at every click, and the user asked for one that stays open while they pick. The
        // outside-press hook and the window-resize hook on Root() (_sidePanelFilterHooked) close and re-place it; Esc closes
        // it on its KEY-UP. Built on the first click (_SidePanelEnsureFilterPanel); its rows are rebuilt at every open.
        winrt::Windows::UI::Xaml::Controls::Primitives::Popup _sidePanelFilterPopup{ nullptr };
        winrt::Windows::UI::Xaml::Controls::Border _sidePanelFilterCard{ nullptr }; // the panel's card: the outside-press boundary, the key handlers' owner, the placement's measured size
        winrt::Windows::UI::Xaml::Controls::StackPanel _sidePanelFilterRowsHost{ nullptr }; // the card's rows (cleared and refilled at every open)
        std::vector<AgentSidePanelFilterRowView> _sidePanelFilterRows; // what each row stands for + its check and count texts (rewritten in place after each pick)
        // Which sections of the panel are expanded (By State / By Tag / Active within) is NOT this window's: it is the ONE app-wide
        // AppSettings::sidePanelFilterSections (SIDE_PANEL.md §2l "The sections remember"; the user's request of 2026-12-04), read
        // from _appSettings at every fill and written only by _SidePanelToggleFilterSection. Active within is open by default.
        // Where the panel's corner sits, in Root() coordinates (the funnel's press point, else under the funnel) — and where the
        // folder card opens after "By Folder…" (the panel closes, the card takes its place).
        winrt::Windows::Foundation::Point _sidePanelFilterAnchor{ 0.0f, 0.0f };
        bool _sidePanelFilterAnchorFromPress{ false }; // _sidePanelFilterAnchor holds a press on the funnel that its Click has not consumed yet (the "+" button's rule)
        bool _sidePanelFilterPlaceQueued{ false }; // a coalesced placement tick of the panel / the folder card is queued (_SidePanelQueueFilterSurfacesPlacement)
        bool _sidePanelFilterHooked{ false }; // the two Root() hooks of the panel and the folder card (outside press, window resize) are registered — once per page
        bool _sidePanelFilterDockLeft{ true }; // the dock side when the panel / the folder card opened: a settings broadcast that moved the dock closes them
        // The key the panel's PreviewKeyDown armed (Escape, or Enter / Space on "By Folder…"; None = nothing armed): acted on at
        // the KEY-UP, because both close the panel and hand focus on — the CR / ESC of the keystroke would reach a terminal.
        winrt::Windows::System::VirtualKey _sidePanelFilterArmedKey{ winrt::Windows::System::VirtualKey::None };
        bool _sidePanelFilterArmedByFolder{ false }; // the armed key opens the folder card (true) or closes the panel (false)
        // The FOLDER CARD ("By Folder…"): the "+" card's own launch row in FOLDER-PICK MODE (AgentLaunchBarHost::pickFolder) —
        // [Folder] [ box ] [☑ Include subfolders] [Filter] and the "+" box's drop-down with one more section, the folders the
        // panel's sessions work in. Built on the first "By Folder…", kept for the window's life.
        winrt::Windows::UI::Xaml::Controls::Primitives::Popup _sidePanelFolderPopup{ nullptr };
        winrt::Windows::UI::Xaml::Controls::Border _sidePanelFolderCard{ nullptr };
        std::shared_ptr<AgentLaunchBar> _sidePanelFolderBar; // shut down in ~TerminalPage, like the "+" card's bar
        // "Include subfolders": checked at every open (the user's pick: a folder and everything under it); unchecked = this
        // pick is exactly that folder (their "some way to get Exactly that folder").
        winrt::Windows::UI::Xaml::Controls::CheckBox _sidePanelFolderSubfolders{ nullptr };
        double _sidePanelFolderBoxWidth{ 0.0 }; // the card box's width as last fitted (_SidePanelFitFolderBox) — written again only when it changes
        // The folder card's armed key (Escape with the drop-down closed, or Enter in the box / on Filter; None = nothing armed)
        // and whether its key-up picks (true) or closes (false) — the KEY-UP rule again.
        winrt::Windows::System::VirtualKey _sidePanelFolderArmedKey{ winrt::Windows::System::VirtualKey::None };
        bool _sidePanelFolderArmedPick{ false };
        // ROW 1 of the expanded root, in the count line's place, in card mode (the AI view's count line has it in AI mode): a
        // Grid of TWO lines (SIDE_PANEL.md §2s, the user's request of 2026-11-26: "a whole row dedicated to stats … the 1119 of
        // 1119 stays, rest moves to newline"):
        //   - the STATS LINE (always shown in card mode, the user's pick): a circle per state in the card's status color with
        //     its count — a click toggles that state in By State —, the closed sessions' half-filled dot while the Closed
        //     toggle lists them, then "N sessions" / "N of M";
        //   - the CHIPS LINE (SIDE_PANEL.md §2l), shown only while a filter is picked or text is typed (a PAUSED row still
        //     shows: its chips are dimmed, and it holds the way back): one chip per filter (a click on it switches that
        //     filter off and on, its ✕ drops it), the "Pause filter" / "Resume filter" link and Clear.
        // The count line itself (_sidePanelCountText) speaks for the AI view alone.
        winrt::Windows::UI::Xaml::Controls::Grid _sidePanelFilterRow{ nullptr };
        winrt::Windows::UI::Xaml::Controls::Panel _sidePanelFilterChips{ nullptr }; // the CHIPS LINE (row 1 of _sidePanelFilterRow; a code-only wrap layout): [chips…][Pause filter | Resume filter][Clear]
        std::wstring _sidePanelFilterRowSig; // the chips line's content as last built (the chips and which are dimmed, the link's words) — rebuilt only when it changes
        winrt::Windows::UI::Xaml::Controls::Panel _sidePanelStatsLine{ nullptr }; // the STATS LINE (row 0 of _sidePanelFilterRow; the same wrap layout, which skips collapsed children): [circle cells…][count]
        winrt::Windows::UI::Xaml::Controls::TextBlock _sidePanelStatsCount{ nullptr }; // the stats line's count, "12 sessions" / "7 of 12" (am.side.filterRow.count: the chips row's old id, kept)
        std::vector<AgentSidePanelStatsCellView> _sidePanelStatsCells; // one per place, in SidePanelStatsCircles' order (the six states, then closed); empty until the panel is built
        std::wstring _sidePanelStatsCountTip; // the count's tooltip as last written (written again only when it changes)
        // --- Pause filter / Resume filter and a chip's click (SIDE_PANEL.md §2l "Pause filter, Resume filter and a chip's click") ---
        // The user's request of 2026-11-12: "Next to the clear button add clickable 'pause filter' and 'resume filter' which
        // disables toggles the filter", and "clicking each filter item with x toggle it". The pause and each menu chip's
        // switch are part of the record (_sidePanelFilters: paused, offFacets, a folder's off), so they are saved with it.
        // The typed text's chip is SWITCHED OFF (a click on the text chip): the box keeps its text, the chip shows dimmed and
        // the list is not narrowed by it. Beside the record, never in it: the typed text is not part of SidePanelFilters and
        // is not saved, so neither is its switch. Cleared whenever the box's text changes or is emptied (a changed text is a
        // new filter, on). Read only while the box holds a query. ⚠ The record's pause covers the text as well: ask
        // SidePanelTextInEffect, never this flag alone.
        bool _sidePanelFilterTextOff{ false };
        // When the last TOGGLE click of the chips row landed (GetTickCount64; 0 = none yet): a chip's body, or Pause filter /
        // Resume filter. A toggle redraws the row under the pointer — the count's digits change, chips may wrap onto another
        // line — so the second click of a double-click can land on ANOTHER control, a ✕ or Clear included. Every click of the
        // row within the system's double-click time of a toggle is therefore ignored (_SidePanelFilterRowClickAllowed), which
        // also makes a double-click on a toggle switch once, not off and on again.
        uint64_t _sidePanelFilterToggleTick{ 0 };
        // When the last REMOVING click of the row landed (a chip's ✕, Clear; GetTickCount64, 0 = none yet): the removed
        // chip's neighbor slides under the pointer, so a TOGGLE click within the double-click time of it is ignored. A second
        // ✕ is not: dropping chip after chip with quick clicks worked before the toggles existed, and still does.
        uint64_t _sidePanelFilterRemoveTick{ 0 };
        // --- The card's Filter menu: the FORK FAMILY (SIDE_PANEL.md §2l "The card's Filter menu") ---
        // The user's pick of 2026-11-12 ("Branch and fork family"). The record names the sessions families are OF
        // (SidePanelFilters::forkFamiliesOf — several since the user's request of 2026-11-28, a pick adds); WHO is in them is
        // worked out here, from the fork links: a session's fork parent is not kept on its registry record once the fork
        // has a transcript of its own (SessionInfo::forkParentId is cleared at its first turn), so the links come from the
        // process's session index (SharedSessionCatalogKeeper: every session on disk, TranscriptStats::forkedFromId) plus
        // the registry's link of a fork with no transcript yet.
        // The members of the families the FILTER names, as last worked out (ids FOLDED, SidePanelFoldId; the union of the
        // families): what a list update and the funnel panel's counts look every session up in while a family is picked.
        // Valid for the anchors and the links named by the stamps below; worked out again when any of them moved
        // (_SidePanelForkFamilyIds).
        // ⚠ The filter's families only: the card menu's "Fork family" line, which may be of another family, works its own
        // set out and never touches this one.
        std::unordered_set<std::wstring> _sidePanelForkFamilyIds;
        // The folded ids the set was worked out for, in the record's order (empty = none yet). The whole list is the key:
        // a family added or taken out by a card's Filter line moves it, so the next update works the union out again.
        std::vector<std::wstring> _sidePanelForkFamilyAnchors;
        // Which session index the set's links came from, by its build time and its size — never by its address: a freed
        // index's address can be given to the next one, and holding the index itself would keep 40-60 MB alive per window.
        int64_t _sidePanelForkFamilyIndexBuiltMs{ 0 };
        size_t _sidePanelForkFamilyIndexSize{ 0 };
        // The session index the card LIST was last judged with (the two stamps above, copied by every list update right
        // after it brought the family up to date; 0 / 0 = none). What the periodic tick compares the newest published
        // index with to re-filter the list. ⚠ Not the cache's own stamps: those also move when the funnel panel's counts
        // bring the family up to date, and a newer index consumed there would otherwise never reach the list.
        int64_t _sidePanelForkFamilyListBuiltMs{ 0 };
        size_t _sidePanelForkFamilyListSize{ 0 };
        // The ⊘ FORK FAMILIES' members (SidePanelFilters::notForkFamiliesOf — SIDE_PANEL.md §2l "NOT: leave out"): the twin of
        // _sidePanelForkFamilyIds, worked out by _SidePanelNotForkFamilyIds from the same index and seen links, with stamps of
        // its own (the ⊘ anchors move independently of the ✓ ones). The list's stamps above serve both: a list update copies
        // the stamps of whichever set it brought up to date (both are of the index published at that moment).
        std::unordered_set<std::wstring> _sidePanelNotForkFamilyIds;
        std::vector<std::wstring> _sidePanelNotForkFamilyAnchors; // the folded ⊘ anchors the set was worked out for
        int64_t _sidePanelNotForkFamilyIndexBuiltMs{ 0 }; // the index the set's links came from: its build time...
        size_t _sidePanelNotForkFamilyIndexSize{ 0 }; // ...and its size
        size_t _sidePanelNotForkFamilyLinksSeenSize{ 0 }; // _sidePanelForkLinksSeen.size() when the set was worked out (SIZE_MAX = the map started over)
        // The fork links SEEN on the registry: child (folded) -> parent (folded), taken from every list update's snapshot
        // while a fork still carries its parent, and KEPT after the registry clears it — the bridge until the session index
        // is read again and holds the fork's own transcript. Bounded (_SidePanelNoteForkLinks). Its size is the links'
        // version while links are added; a start-over at the bound voids the stamp below instead.
        std::unordered_map<std::wstring, std::wstring> _sidePanelForkLinksSeen;
        // _sidePanelForkLinksSeen.size() when the set was worked out; SIZE_MAX = the map started over since (no size it can
        // have equals that, so the next update works the family out again).
        size_t _sidePanelForkFamilyLinksSeenSize{ 0 };
        // When the session index was last asked to refresh for the fork family (GetTickCount64; 0 = never): at a pick, and
        // at most once in five minutes while the facet applies — a fork made in a "+" tab is known to the index alone, and
        // a refresh copies the whole index (kSidePanelForkIndexRefreshMs in TerminalPage.AgentSidePanel.cpp).
        uint64_t _sidePanelForkFamilyEnsureTick{ 0 };
        // The ★ of each session the filters judged, read once per SessionFactsEpoch (a favorite set anywhere in this process
        // moves the epoch): the Favorite flag and the panel's counts need it for every session of the scope, and a read is a
        // session-store stat. UINT64_MAX = never read.
        std::unordered_map<std::wstring, bool> _sidePanelFavoriteById;
        uint64_t _sidePanelFavoritesEpoch{ UINT64_MAX };
        // --- By Folder's hover SUBMENU (SIDE_PANEL.md §2l "The By Folder submenu") ---
        // The user's request of 2026-11-10: "keep By Folder AS IS, clickable, but when hovered have a submenu with / Pick /
        // --- / <each line is an item we picked, repicking moves to top>"; their picks: a line TOGGLES its folder in this
        // window (✓ = filtering now; the submenu stays open) and the history is ONE LIST FOR THE APP (filter-folders.json).
        // A second Root()-parented Popup card beside the panel (the panel's recipe — a MenuFlyout would close at every pick),
        // opened by a hover that rests on By Folder… for the system's menu delay or by Right on it, and closed with the panel,
        // by a hover that rests on another row of the panel, by Left / Escape (on its KEY-UP) inside it. Built at the first
        // open (_SidePanelEnsureFolderMenu); its rows are rebuilt at every open.
        winrt::Windows::UI::Xaml::Controls::Primitives::Popup _sidePanelFolderMenuPopup{ nullptr };
        winrt::Windows::UI::Xaml::Controls::Border _sidePanelFolderMenuCard{ nullptr }; // the submenu's card: the outside-press boundary, the key handlers' owner, the placement's measured size
        winrt::Windows::UI::Xaml::Controls::StackPanel _sidePanelFolderMenuRowsHost{ nullptr }; // the card's rows (cleared and refilled at every open)
        std::vector<AgentSidePanelFolderMenuRowView> _sidePanelFolderMenuRows; // what each row stands for + its texts (rewritten in place after each click)
        // The HOVER INTENT, the desktop menu's rule: a pointer that rests on By Folder… for the delay opens the submenu, one that
        // rests on another row of the panel for the delay closes it, and reaching the submenu meanwhile cancels the close (the
        // pointer may cross a neighbour row on its way). One one-shot timer (_sidePanelFolderMenuTimer, the system's menu show
        // delay, SPI_GETMENUSHOWDELAY) carries the pending intent; its tick stops it through the sender, so a page that died
        // meanwhile leaves no running timer.
        enum class SidePanelFolderMenuIntent : uint8_t
        {
            None, // nothing pending
            Open, // the pointer rests on By Folder… with the submenu closed: open it when the timer fires
            Close, // the pointer rests on another row of the panel with the submenu open: close it when the timer fires
        };
        SidePanelFolderMenuIntent _sidePanelFolderMenuIntent{ SidePanelFolderMenuIntent::None };
        winrt::Windows::UI::Xaml::DispatcherTimer _sidePanelFolderMenuTimer{ nullptr }; // stopped in ~TerminalPage (UI-affine: guarded)
        // What a pointer did that the hover intent reads (_SidePanelFolderMenuHover).
        enum class SidePanelFolderMenuHover : uint8_t
        {
            EnterByFolder, // the pointer entered the panel's By Folder… row
            LeaveByFolder, // the pointer left the panel's By Folder… row
            EnterOtherRow, // the pointer entered another row of the panel
            EnterMenu, // the pointer entered the submenu's card
        };
        // The key the submenu's PreviewKeyDown armed (Escape, or Enter / Space on Pick…; None = nothing armed) and whether its
        // key-up opens the folder card (true) or closes the submenu (false): both move the keyboard, so the KEY-UP rule.
        winrt::Windows::System::VirtualKey _sidePanelFolderMenuArmedKey{ winrt::Windows::System::VirtualKey::None };
        bool _sidePanelFolderMenuArmedPick{ false };
        // --- The side panel's AI SEARCH (SIDE_PANEL.md §2h) ---
        // The filter box's "AI" toggle (an "AI" ToggleButton drawn over the box's right end, like the Sessions page's) turns
        // the box into the AI search's REQUEST line and replaces the card list with the model's answer and its list of
        // sessions. It is a VIEW of the process's one search conversation (SharedSessionSearchAgent — the Sessions page's
        // agent, same conversation, same process), with the side panel's own lifecycle rule: its claude.exe starts only at a
        // click into the box or a request, and parks AppSettings::sessionsAiParkMinutes after the last request ends (unless a
        // Sessions page shows the AI search, whose own rule then holds it). UI-thread-only, like every side panel member;
        // the AI view is built on the first AI-on (_SidePanelAiEnsureView), so a window that never turns it on pays nothing.
        winrt::Windows::UI::Xaml::Controls::Primitives::ToggleButton _sidePanelAiBtn{ nullptr }; // the "AI" toggle inside the filter box (a sibling in the box's grid cell, appended after it, so it draws over the box's right end); IsChecked pinned to _sidePanelAiMode
        // The AI mode: true == the box is the request line and the card area shows the AI view. Per window
        // (WindowRecord::sidePanelAiMode) and the last change sets the new-window default (AppSettings::sidePanelAiMode) —
        // the "Sum" contract.
        bool _sidePanelAiMode{ false };
        // The strip's "the agent is running" motion (the user's pick of 2026-11-05: the state dot breathes and a light sweeps
        // along the strip's bottom edge): built with the AI view (_SidePanelAiEnsureView), switched by every strip repaint and
        // by the AI toggle and the collapse — on only while a request runs AND the view can be seen. Inert until then.
        AgentWorkingIndicator _sidePanelAiWorking;
        // The AI toggle's SIGNALS (SIDE_PANEL.md §2h "The AI toggle's signals"; the user's picks of 2026-11-19): with the AI view
        // OFF, the toggle tells about the shared conversation — a light orbiting it while a request runs, its outline blinking
        // with the unread rings (green answered, red failed) while an answer waits to be read. Its two overlays lie over the
        // toggle in the filter box's cell (AgentMakeAiToggleOverlays: hit-test invisible, appended after the toggle), built with
        // the header; the window's repaint (_AiToggleSignalsRepaint) switches them. Inert until the header is built.
        winrt::Windows::UI::Xaml::Controls::Border _sidePanelAiSignalHost{ nullptr };
        winrt::Windows::UI::Xaml::Controls::Border _sidePanelAiSignalOutline{ nullptr };
        AgentAiToggleSignal _sidePanelAiSignal;
        bool _sidePanelAiBoxPadded{ false }; // the filter box's right padding grew by the toggle's reserve (once: a second Loaded must not add it again)
        bool _sidePanelAiClearButtonMoved{ false }; // the box's own clear button (the template part DeleteButton) is shifted left of the toggle (once)
        winrt::Windows::UI::Xaml::Controls::Grid _sidePanelCardsHost{ nullptr }; // the cards area's one child: holds the card list's ScrollViewer and, once built, the AI view over it (one of the two is visible)
        winrt::Windows::UI::Xaml::Controls::Grid _sidePanelAiRoot{ nullptr }; // the AI view: rows [strip Auto][results *]; null until the first AI-on
        winrt::Windows::UI::Xaml::Controls::Border _sidePanelAiDot{ nullptr }; // the strip's state dot: green answered / ready, red failed, gray idle (blue only while the spinner cannot show: a collapsed panel); the spinner stands in its place while the assistant works
        // The strip's LOADING icon (the user's request of 2026-11-05): a spinning WinUI ProgressRing in the dot's place, shown and
        // active only while a request runs or the process starts AND the view can be seen (_SidePanelAiShowWorking). Its spin is
        // a Composition animation (an AnimatedVisualPlayer), so it keeps no XAML frame loop running (UI_THREAD.md).
        winrt::Microsoft::UI::Xaml::Controls::ProgressRing _sidePanelAiSpinner{ nullptr };
        winrt::Windows::UI::Xaml::Controls::TextBlock _sidePanelAiQuestionText{ nullptr }; // "❯ <the newest request>" (dim); collapsed until there is one
        winrt::Windows::UI::Xaml::Controls::TextBlock _sidePanelAiStatusText{ nullptr }; // the plan + what runs now, or the answer, or the failure, or how to start (selectable, wrapping; its ScrollViewer caps the strip's height)
        winrt::Windows::UI::Xaml::Controls::Button _sidePanelAiThinkingBtn{ nullptr }; // the flat "thinking <level>" toggle: the agent's level, rotated by a click (the Sessions page's _CycleSessionsAiThinking)
        winrt::Windows::UI::Xaml::Controls::TextBlock _sidePanelAiThinkingText{ nullptr }; // the thinking toggle's text
        winrt::Windows::UI::Xaml::Controls::TextBlock _sidePanelAiUsageText{ nullptr }; // "ctx 18k / 200k" (dim), once the model answered
        winrt::Windows::UI::Xaml::Controls::Button _sidePanelAiResetBtn{ nullptr }; // ⊘ — throw the conversation away (every window's view of it clears); an EMPTY request box gets the newest request back (AgentMaster/SidePanelAiCopy.h)
        // The copy icon UNDER ⊘ (the user's request of 2026-11-10, SIDE_PANEL.md §2h "⊘ and the copy button"): the whole
        // conversation — every request with the reply to it — and the sessions listed now, as Markdown, to the clipboard
        // (_SidePanelAiCopyConversation); an EMPTY request box also gets the newest request back. Enabled with ⊘ (nothing to
        // copy before the first request); built with the AI view.
        winrt::Windows::UI::Xaml::Controls::Button _sidePanelAiCopyBtn{ nullptr };
        winrt::Windows::UI::Xaml::Controls::ScrollViewer _sidePanelAiResultsScroll{ nullptr }; // the result cards' own scroll
        winrt::Windows::UI::Xaml::Controls::StackPanel _sidePanelAiResults{ nullptr }; // the result cards, in the model's order
        // THE LIST: the sessions the view shows, in the model's order — the pick of the conversation's last show, as it stood
        // when the last request ENDED (the user's rule of 2026-11-05, AgentMaster/SidePanelAiList.h: a running request's
        // candidates and shows never reach it) — with the model's why per session and the index entries of the listed
        // sessions (title, folder, times for a session the registry does not know).
        std::vector<std::wstring> _sidePanelAiShownIds;
        std::unordered_map<std::wstring, std::wstring> _sidePanelAiReasons; // id -> the model's why ("" never stored)
        std::unordered_map<std::wstring, ::Agentmaster::SessionIndexEntry> _sidePanelAiEntries; // id -> its index entry (from the event, the agent's index, or the disk fetch)
        std::unordered_map<std::wstring, AgentSidePanelAiResultView> _sidePanelAiResultViews; // id -> its result card (the cards on screen)
        bool _sidePanelAiHasShown{ false }; // the model showed a list in this conversation (an EMPTY list then reads "nothing fits", not "no result yet")
        // How many sessions the running request's newest search returned — the strip's "N candidates, choosing…" — counted,
        // never drawn (the list waits for the request's end). 0 at rest, from the request's start, and once the model showed
        // its pick.
        size_t _sidePanelAiCandidateCount{ 0 };
        uint64_t _sidePanelAiEpoch{ 0 }; // the conversation epoch this view follows (an event of an epoch a reset left behind is dropped)
        uint64_t _sidePanelAiListenerToken{ 0 }; // this window's side-panel listener on the shared agent (0 = none); removed in ~TerminalPage (Rule #10)
        uint64_t _sidePanelAiAskedTurn{ 0 }; // the newest request THIS window's side panel sent: its end arms the park (only the asking window arms it)
        uint64_t _sidePanelAiListSeq{ 0 }; // counts the lists the view adopted: a disk fetch that lands for an older list is dropped
        uint64_t _sidePanelAiFetchedSeq{ 0 }; // the list a disk fetch was started for (one fetch per list: a refresh or a rebuild of the same list never queues a second)
        std::wstring _sidePanelAiCountValue; // the count line's text in AI mode as last written (written again only when it changes)
        // The result cards' freshness: a registry drain while the AI view shows only OWES a refresh (the drains of a busy fleet
        // come many times a second), which the periodic tick (~2.5 s) pays; the tick also refreshes every ~30 s on its own, so
        // the "ago" texts age like the session cards'. The tags are re-read only when SessionTagsEpoch moved (the session
        // cards' cache rule), and the colors file once per epoch while a listed session is tagged.
        bool _sidePanelAiRefreshOwed{ false };
        uint64_t _sidePanelAiNextRefreshMs{ 0 }; // GetTickCount64 at/after which the tick refreshes the result cards unprompted
        uint64_t _sidePanelAiTagsEpoch{ UINT64_MAX }; // the tags epoch the result cards' tags and colors were read at (UINT64_MAX = never)
        std::map<std::wstring, std::wstring> _sidePanelAiTagColors; // LoadAllTagColors() of that epoch (read only while a listed session is tagged)
        // Splitter drag state (one drag at a time; pointer captured on the splitter Border).
        bool _sidePanelDragWidth{ false }; // a vertical-separator drag is in flight
        bool _sidePanelDragSplit{ false }; // a horizontal-separator drag is in flight
        double _sidePanelDragStart{ 0.0 }; // pointer X (width drag) / Y (split drag) at press, island-relative — only the delta matters
        double _sidePanelDragStartVal{ 0.0 }; // panel width px (width drag) / cards-area height px (split drag) at press
        // Agentmaster (PENDING_INPUT.md): per-session consecutive-empty-read counter for the unsent-draft
        // scan's CLEAR debounce (eager show / lazy hide). A non-empty read shows the pending dots
        // immediately (and zeroes this); an empty read only CLEARS once it has been empty for
        // kPendingClearConfirmTicks consecutive scans, so a single mid-repaint frame can't flicker the
        // indicator off. Keyed by sessionId; entries are pruned with their tab in the liveness sweep.
        std::unordered_map<std::wstring, int> _pendingClearStreak;
        // Agentmaster (tab color modes — InferredWorkingDirectory + the home-dir forcing): per-session
        // state for the
        // inferred-workdir scan (_ScanInferredTabColors): the resolved transcript path (globbed once,
        // cached), the transcript mtime the last inference ran at (re-infer only when it GREW), and a
        // per-session next-run throttle (a busy transcript grows every tick — the sidecar accumulate is
        // incremental, but there's no need to re-infer more than every ~15s). Touched UI-thread only;
        // entries pruned with their tab; holds ONLY admitted sessions (SessionInfersWorkingDir — the
        // whole fleet under the Inferred mode, just %USERPROFILE%-launched ones in the other modes).
        // Sized like _claudeTabs (a handful).
        struct InferredColorScan
        {
            std::wstring transcriptPath; // resolved once (empty => not on disk yet — retry next pass)
            int64_t lastMtimeMs{ 0 }; // transcript mtime at the last inference
            int64_t nextRunMs{ 0 }; // GetTickCount64 floor for the next inference (throttle)
        };
        std::unordered_map<std::wstring, InferredColorScan> _inferredColorScan;
        // Agentmaster (OBSERVER.md §11d): wtSession -> a registry-LESS "claude · unlinked" pending
        // overlay for a tab whose claude the observer correlated but can't resolve a conversation id
        // for yet (never prompted). Keyed by WT_SESSION (there is no sessionId). Replaced by the real
        // _claudeOverlays entry once the session resolves; pruned when the tab leaves this window's roster.
        std::unordered_map<std::wstring, winrt::com_ptr<implementation::AgentTabOverlay>> _pendingOverlays;
        // Agentmaster (duplicate conversations, OBSERVER.md §20): the "<session id>|<lowercase WT_SESSION>"
        // pairs for which this window has already logged that it did NOT bind the tab, because the tab's
        // claude runs a conversation that another tab hosts (the observer marked the row a duplicate, the
        // registry lists the pair as a duplicate host, or the conversation is still bound to another tab
        // of this window whose claude still runs it). A pair is logged once, not once per ~2.5 s probe tick
        // — a duplicate can last for days. _ObserverProbeBindPass prunes a pair when no source reports it any
        // more, so a later duplicate of the same pair logs again. UI thread only; empty in the normal case.
        std::unordered_set<std::wstring> _duplicateConversationLogged;
        // Agentmaster (alt+up/down prompt nav): per-session cache of the transcript's sent prompts + the
        // (path, mtime) they were read at, so stepping between off-screen prompts re-reads the transcript
        // only when it GREW. Populated off-thread by _ScrollAdjacentPrompt; touched UI-thread only.
        struct PromptNavCache
        {
            std::wstring path;
            int64_t mtime{ 0 };
            std::vector<std::wstring> prompts;
        };
        std::unordered_map<std::wstring, PromptNavCache> _promptNavCache;

        // Agentmaster (tab status-dot RED FLASH): when a hosted session goes from Running to a "now it's
        // on you / at rest" state — Idle / WaitingForInput / NeedsApproval (NOT Done or Error) — while
        // its tab is NOT the active/visited one, a RED RING blinks around that tab's status dot (a
        // separate ellipse behind the dot, peeking out around its constant black stroke) until you
        // switch to it (the current tab is always considered visited, so it never flashes).
        // _agentFlashLastState remembers each hosted session's last state so the registry-observer
        // reaction can detect the Running -> {Idle/WaitingForInput/NeedsApproval} edge; _flashingSessions is the set of
        // sessions whose tab is currently flashing. Multiple flashing tabs blink in LOCKSTEP (the synchronization
        // requirement) and a tab that starts flashing mid-cycle joins at the current phase — since UI_THREAD.md
        // §10i because each tab header blinks its ring on the UI thread's ONE shared composition clock
        // (AgentLockstepBlink); a per-window DispatcherTimer used to toggle a phase and flip every ring's
        // Visibility every 600ms (a layout pass + a XAML frame per flip). UI thread only.
        std::unordered_map<std::wstring, ::Agentmaster::SessionState> _agentFlashLastState;
        // Agentmaster: per-session record of the CURRENT Running span — when it started, and whether it
        // was entered from NeedsApproval (i.e. the user answering a question released it). Feeds the
        // pure ShouldSuppressAnswerBlipFlash floor so the brief "answered -> agent replies -> turn ends"
        // pass-through Running (~1-1.5s, measured) does not newly flash every answered question's tab.
        // Erased with _agentFlashLastState on !live so a restore re-tracks fresh.
        struct AgentRunSpan
        {
            int64_t sinceMs{};
            bool fromNeedsApproval{};
        };
        std::unordered_map<std::wstring, AgentRunSpan> _agentFlashRunSpan;
        std::unordered_set<std::wstring> _flashingSessions;
        // Agentmaster (Mark Unread): sessions MANUALLY marked unread via the tab context menu. Drives the
        // SAME red ring on the SAME shared timer (a session's tab flashes if it is in EITHER set), but is
        // STICKY: the automatic state logic never clears it, and it flashes even the currently-FOCUSED tab
        // — only a VISIT (a switch TO the tab, _VisitTabClearFlash) or archive clears it.
        std::unordered_set<std::wstring> _manualUnreadSessions;
        // Agentmaster (taskbar unread badge; NOTIFICATIONS.md section 8): the sorted, deduped union of _flashingSessions
        // and _manualUnreadSessions as last handed to the engine's unread census — so the 600 ms flash tick and every
        // idempotent flash call re-publish only on a REAL change (no census lock, no fan-out, no log line otherwise).
        std::vector<std::wstring> _publishedUnreadSessions;
        // The count this window last raised TaskbarUnreadCountChanged for (the census count, or 0 while the cog switch
        // is off): the de-dupe that keeps the AppHost from re-rendering an identical overlay.
        uint32_t _taskbarUnreadCount{ 0 };
        // Agentmaster (taskbar preview frame; NOTIFICATIONS.md section 9): the frame color this window last raised
        // TaskbarUnreadFrameChanged for -- non-zero while THIS window holds an unread tab and the switch is on, 0
        // otherwise. Unlike the count, it is PER WINDOW: the frame marks which window's preview to look at.
        uint32_t _taskbarUnreadFrameArgb{ 0 };
        // Agentmaster (tab status-dot RED FLASH): the per-window 600 ms flash timer, running while any session of this
        // window flashes. BOOKKEEPING only since UI_THREAD.md §10i (_OnAgentFlashTick): it re-asserts each flashing
        // tab's ring, prunes sessions whose tab went away and re-publishes the taskbar unread census. The blink
        // itself is the tab headers' composition animation; the phase this timer used to toggle
        // (_agentFlashPhase) is gone with the Visibility flip it drove.
        winrt::Windows::UI::Xaml::DispatcherTimer _agentFlashTimer{ nullptr };
        // Agentmaster (System notifications): the toast tracker's per-session state — DELIBERATELY
        // separate from _agentFlashLastState (the flash erases/holds its map on its own rules; coupling
        // the two would let a flash change silently break the toast edge detection, and vice versa).
        // _agentNotifyLastState remembers each hosted session's last seen state so the registry-observer
        // reaction can detect the Running -> X edge; _agentNotifyRunningSinceMs stamps when a session
        // ENTERED Running (only on a SEEN edge — a session first observed already-Running, e.g. adopted
        // mid-turn, gets no stamp and its toast omits the "after <duration>" clause rather than
        // under-reporting). Both erased on !live (incl. when the archive seams dropped _claudeTabs before
        // the queued observer hop landed — the cleanup runs ahead of the host gate) and at the move-out
        // seams, so a later restore starts a fresh track (no phantom Running -> X toast). UI thread only.
        std::unordered_map<std::wstring, ::Agentmaster::SessionState> _agentNotifyLastState;
        std::unordered_map<std::wstring, int64_t> _agentNotifyRunningSinceMs;
        bool _agentToastFailLogged{ false }; // log the first toast failure only (an unpackaged build throws on every Show — once is signal, per-fire is noise)
        // Agentmaster (System notifications — spurious-completion HOLD + double-toast guard): a
        // Running -> Idle/WaitingForInput toast is HELD (not shown) while the session's external-work
        // signal (PresenceIsWorking / fresh subagent side files) says a shell / background agent /
        // teammate is still live — the scanner's outlived-turn promotion re-lights such a session
        // Running ~20s after the real Stop, and a shown toast can't be recalled (SessionScanner.h's
        // toast gates; proven live on 513d1366). _agentToastHeld carries the deferred payload (the
        // edge's target state + the consumed Running-entry stamp + when the hold began); the liveness
        // tick sweeps it (_SweepAgentPendingToasts -> DecideHeldToast): re-lit Running => DROP, signal
        // cleared / moved to a hard needs-you state / kNotifyExternalHoldCapMs => FIRE with the
        // CURRENT state. _agentToastLastShownMs rate-limits: at most one SHOWN toast per session per
        // kNotifyDuplicateToastMs (a Waiting->Running->Waiting flap otherwise toasts on every Waiting
        // entry). Both erased at the same seams as _agentNotifyLastState (!live, move-out) so a later
        // restore starts fresh. UI thread only.
        struct AgentHeldToast
        {
            ::Agentmaster::SessionState state{}; // the target state at the edge (logging; the fire re-reads the CURRENT state)
            int64_t runningSinceMs{}; // the Running-entry stamp consumed at the edge (0 == entry unseen -> no "after <span>" clause)
            int64_t heldAtMs{}; // when the hold began (the cap clock)
        };
        std::unordered_map<std::wstring, AgentHeldToast> _agentToastHeld;
        std::unordered_map<std::wstring, int64_t> _agentToastLastShownMs;
        // Agentmaster (NOTIFICATIONS.md §11, the user's picks of 2026-11-27 — the CARD notification): a completion notification
        // that passed every gate WAITS here for its AI summary (at most kNotifySummaryWaitMs) and its status icon picture before
        // it goes out (_ComposeAgentNotification -> _AwaitAgentNotificationAsync -> _DeliverAgentNotification). Keyed by session;
        // a newer notification of the same session replaces the waiting one (its token), and reading the session or a new
        // Running edge drops it (_ForgetAgentNotification), so a late summary can never deliver a stale notification.
        struct AgentPendingNotify
        {
            uint64_t token{ 0 }; // which compose this is (a later compose of the same session has a larger one)
            ::Agentmaster::SessionState state{}; // the state the notification reports
            std::wstring title; // line 1 (Rule #11's title, read at the compose)
            std::wstring body; // line 2: "Has completed after <span> and is <state>"
            std::wstring span; // "3m12s" ("" when the Running entry was not seen)
            std::wstring prompt; // the ended prompt, one line, unquoted ("" when none)
        };
        std::unordered_map<std::wstring, AgentPendingNotify> _agentNotifyPending;
        uint64_t _agentNotifyTokenSeq{ 0 }; // the last token handed out
        // The sessions whose notification sits in Windows' notification center now: reading the session removes it there (the
        // user's "Remove it" pick), and only for these sessions does a read pay that cross-process call.
        std::unordered_set<std::wstring> _agentNotifyPosted;
        // The last CARD each session's notification showed (the card style): a click on its silent notification in the
        // notification center shows it again "like a new notification" (the user's pick). Dropped when the session is read.
        std::unordered_map<std::wstring, AgentNotificationCardData> _agentNotifyLastCard;
        // Agentmaster (status-dot flash-ring COLOR): the ONE brush every flashing tab in THIS window
        // shares as its ring Fill — the user-configurable "status flashing color" (Settings cog ->
        // AppSettings::flashRingColor; its alpha channel = the ring opacity). Built lazily on the first
        // flash from the current setting (_EnsureFlashRingBrush); a settings Save / cross-window
        // broadcast mutates its Color in place (_RefreshFlashRingBrush), which live-updates every tab
        // bound to it. Null until the first flash (the ring is collapsed until then). UI thread only.
        winrt::Windows::UI::Xaml::Media::SolidColorBrush _flashRingBrush{ nullptr };
        // Agentmaster (alt+up/down prompt nav, SUMMARY_JUMP.md §7): while a managed Claude tab is focused,
        // re-read its sent prompts (mtime-gated) + re-resolve the summary panel's jump eligibility every
        // 30 s, so the jump data stays in sync with the live buffer without a keypress. Free-running; each
        // tick no-ops unless the focused tab is a Claude session. Started in _InitAgentmasterEngine, stopped
        // in ~TerminalPage.
        winrt::Windows::UI::Xaml::DispatcherTimer _promptNavRefreshTimer{ nullptr };

        // Agentmaster (M10; PERSISTENCE.md §13): per-window workspace persistence. _windowId is
        // this window's stable GUID; _windowRecord is its persisted UI state (geometry + Manager
        // lens + ORDERED tab refs). Claimed at engine init (an existing windows/<id>.json, or a
        // fresh GUID), its lens seeded into the Manager tab on wire, then autosaved on
        // structural/lens change (debounced via _saveWindowRecordThrottled) and flushed on close.
        // The session fleet stays in sessions.json — the record only REFERENCES sessions by id
        // (Option 1; Correctness Rule #10), never copies them.
        std::wstring _windowId;
        ::Agentmaster::WindowRecord _windowRecord{};
        std::shared_ptr<ThrottledFunc<>> _saveWindowRecordThrottled{ nullptr };
        // Agentmaster (discard Manager-only windows): a debounced check that self-closes (or, for the
        // last window, simply un-persists) a window that has ended up holding ONLY the pinned Manager
        // tab. Debounced (not immediate) so a window mid-restore — transiently Manager-only while its
        // shell tabs are still being re-homed async — is evaluated only once the tab set SETTLES, and so
        // a burst of tab churn collapses to one decision. _managerOnlyDiscard latches "this window is
        // Manager-only via settle/user-action, so its record must not persist": set by
        // _CloseWindowIfManagerOnly, honored by _FlushWindowRecord (delete the record instead of saving),
        // cleared the moment a real tab returns. NEVER set during restore (the flag's only writer is the
        // post-startup check), so an only-shells reopen is never mistaken for a discard.
        std::shared_ptr<ThrottledFunc<>> _managerOnlyCheckThrottled{ nullptr };
        bool _managerOnlyDiscard{ false };
        // Agentmaster (PERSISTENCE.md §16 — HELD TAB REFS): the saved tab refs this window's restore could NOT bring back
        // and keeps — a launch that made no tab (Claude Code not found at this start, a preset whose key is missing, a pane
        // that failed to build), a shell tab whose saved actions do not parse, a session unknown because sessions.json did
        // not load (HeldTabRefs.h ShouldHoldRestoreRef). Every capture puts them back into the record (MergeHeldTabRefs), so a
        // failure that may pass never deletes tabs from the workspace; a window holding any is never Manager-only (no
        // self-close, no record delete); the engine tells the Telegram bot to keep their sessions' topics
        // (_PublishHeldTabRefs). A ref leaves when its tab exists again (here or in another window). Sorted by record index.
        // Filled by _RestoreWindowTabs before the first capture can run (capture is gated on Initialized). UI thread only.
        std::vector<::Agentmaster::HeldTabRef> _heldTabRefs;
        // True when _windowRecord was CLAIMED from disk (a real prior layout) vs freshly minted.
        // Only a claimed record seeds the Manager lens on wire — a fresh window keeps the content's
        // ctor-loaded global splitter sizes, so opening a new window never resets them to default.
        bool _windowRecordClaimed{ false };
        // Agentmaster (splash): the deferred launch-splash dismiss watcher (see _ScheduleSplashDismiss).
        // _OnFirstLayout returning is ~20s too early — the restored tabs' TermControls + claude.exe init
        // LAZILY after it — so a DispatcherTimer polls until the window has SETTLED (foreground terminal
        // connected + the UI thread responsive again) and dismisses the process-wide splash then.
        // Transient, launch-only state; the timer self-stops on dismiss.
        winrt::Windows::UI::Xaml::DispatcherTimer _splashDismissTimer{ nullptr };
        uint64_t _splashDismissStart{ 0 }; // GetTickCount64 at watch begin (end of _OnFirstLayout)
        uint64_t _splashLastTick{ 0 }; // last tick time — tick punctuality measures UI-thread idleness
        int _splashSmoothTicks{ 0 }; // consecutive punctual ticks => the UI thread has drained the restore work
        bool _splashFgConnectedLogged{ false }; // one-shot [startup] log latch for "foreground terminal connected"
        // Agentmaster (quit-all window-record loss): set once CloseWindow/RequestQuit has
        // flushed the record at its deterministic close/quit seam, so ~TerminalPage's catch-all flush
        // won't re-capture a post-teardown-archive state (where _claudeTabs is already cleared and every
        // Claude tab would degrade to an anonymous Other ref) over that good record. Stays false on the
        // quit-all path for the NON-initiating windows — they are torn down straight through the
        // destructor with no per-window close, so the destructor is their only flush seam.
        // Agentmaster (flows TAB-K1): once set, NOTHING writes the record again — _FlushWindowRecord refuses (and
        // logs `[window-save] <id> late save refused`) and _ScheduleWindowRecordSave arms no autosave, because an
        // autosave still pending at the close used to fire after the archive and save the Claude tabs as shells.
        // Set only after the user's final decision, so a window that stays open never stops saving.
        bool _windowRecordTeardownFlushed{ false };
        // Agentmaster (M10 Increment 3): the Emperor-assigned record id for a multi-window restore,
        // set by TerminalWindow before _OnFirstLayout. Empty => single-window (claim the front record).
        std::wstring _assignedWindowId;
        // Agentmaster: true when this window was created from MOVED content — a tab torn out into a new
        // window (_onTabDroppedOutside) or moved cross-window (moveTab). Set by TerminalWindow before
        // _OnFirstLayout. Such a window's content comes from the moved-content startup actions, so it must
        // NOT front-pop a leftover on-disk record in _InitAgentmasterEngine: claiming one sets
        // _windowRecordClaimed, which makes _OnFirstLayout skip ProcessStartupActions (the moved content)
        // and makes _RestoreWindowTabs replay the stale record instead — silently dropping the dragged
        // session. Mirrors upstream's "moved content wins over a persisted layout" in TerminalWindow.
        bool _isContentWindow{ false };

        // Agentmaster (FAVORITES.md): the full-window Archive page + all its state were REMOVED — the
        // Sessions browser is the sole history view. (The retired _archive* members/struct lived here.)
        // Agentmaster (tab status dot): this window's registry observer driving the tab-strip
        // "[icon] ● <title>" dot — a state change recolors the hosting tab's dot in place (the same
        // push that redraws the Manager board). Registered at engine init; detached in ~TerminalPage
        // (an ::Agentmaster::ObserverToken; uint64_t to avoid pulling SessionRegistry.h here — the
        // _adoptionToken pattern).
        uint64_t _agentDotObserverToken{ 0 };

        // Agentmaster (Sessions page; SESSIONS.md): the full-window browser over EVERY on-disk
        // Claude Code session (not just managed ones), opened by the Manager's "Sessions" button
        // (right after Archived). Duplicates the Archive page's structure — search bar at the top:
        // [ text ] (👤)(🤖)(📁)(📄)(F) [window] — backed by the TranscriptStore sidecar index +
        // the two-phase SessionSearch (fast in-memory + history.jsonl; slow rg-prefiltered content).
        struct _SessionsRow
        {
            std::wstring id; // the conversation/session uuid (== transcript stem)
            std::wstring path; // transcript path at gather time
            std::wstring title; // PickDisplayTitle(custom > ai > legacy summary > first prompt)
            std::wstring dir; // the REAL cwd from the lines (folder names are lossy)
            // Agentmaster (SESSIONS.md §10, the folder filter): where the session's tool calls concentrate —
            // InferWorkingDirectory over its sidecar's pathsAccessed (machine temp excluded, the git arm per
            // AppSettings::inferGitRoot): the rule the tab colors use. EMPTY while it is not computed yet (the
            // follow-up pass _InferSessionsRowDirs fills it shortly after a gather; a cache hit fills it in the
            // gather itself) and when it is the same folder as `dir`. Read by the folder dropdown's lists, the
            // folder filter, the row tooltip and the detail pane's "works in" line.
            std::wstring inferredDir;
            std::wstring branch;
            int64_t createdMs{ 0 }; // fork-aware (a fork's copied line stamps lie -> file birth)
            int64_t lastActivityMs{ 0 }; // last MESSAGE timestamp (mtime only as fallback)
            int64_t sizeBytes{ 0 };
            int msgs{ 0 }; // REAL user prompts
            int tools{ 0 }; // assistant tool_use blocks
            int64_t contextTokens{ 0 }; // newest assistant turn's usage (≈ context occupancy); the compact "Ctx" column — the same value the Triage Board shows as "ctx N"
            bool fork{ false };
            std::wstring forkedFromId;
            // Agentmaster (SESSIONS.md §9): true for a row that the AI search added — a session it
            // shows that is OUTSIDE the page's time window, so the gather did not list it. Such a row
            // (and its index entry, at the same position in _sessionsEntries) sits at the END of the
            // vectors, is shown only in the AI search's list, and is put back after every gather
            // (_SessionsAiMergeExtraRows). The normal list skips it.
            bool aiExtra{ false };
        };
        winrt::Windows::UI::Xaml::Controls::Grid _sessionsPageHost{ nullptr }; // full-bleed page over Root rows 1-2
        // Agentmaster (LocalTooltip, AgentLocalTooltip.h): the page's hover-description panel — every
        // tip inside the page renders in a click-through panel at the page's TOP-RIGHT (the header's
        // empty right column, above the detail pane) instead of as a floating ToolTip; hidden on the
        // explicit open/close seams (a tab-switch away keeps it, like the saved scroll offset).
        AgentLocalTooltip _sessionsLocalTip;
        winrt::Windows::UI::Xaml::Controls::Grid _sessionsHeaderRow{ nullptr }; // LEFT: sortable column header
        winrt::Windows::UI::Xaml::Controls::StackPanel _sessionsRowsHost{ nullptr }; // LEFT: table data rows
        winrt::Windows::UI::Xaml::Controls::ScrollViewer _sessionsRowsScroll{ nullptr }; // LEFT: the table's ScrollViewer — kept so a tab-switch away can snapshot/restore its scroll offset (keep the page "as I left it")
        double _sessionsSavedScrollOffset{ 0 }; // table scroll offset captured on tab-switch dismiss; re-applied (deferred) when the Manager tab is re-selected
        winrt::Windows::UI::Xaml::Controls::StackPanel _sessionsDetailHost{ nullptr }; // RIGHT: detail/preview
        winrt::Windows::UI::Xaml::Controls::TextBox _sessionsSearchBox{ nullptr };
        winrt::Windows::UI::Xaml::Controls::TextBlock _sessionsCountText{ nullptr };
        winrt::Windows::UI::Xaml::Controls::Primitives::ToggleButton _sessScopeUserBtn{ nullptr }; // 👤 search user messages
        winrt::Windows::UI::Xaml::Controls::Primitives::ToggleButton _sessScopeAgentBtn{ nullptr }; // 🤖 search agent + tools
        winrt::Windows::UI::Xaml::Controls::Primitives::ToggleButton _sessScopeDirsBtn{ nullptr }; // 📁 dirs accessed
        winrt::Windows::UI::Xaml::Controls::Primitives::ToggleButton _sessScopeFilesBtn{ nullptr }; // 📄 files accessed
        winrt::Windows::UI::Xaml::Controls::Primitives::ToggleButton _sessScopeTitleBtn{ nullptr }; // 🏷 match session title (incl. an open session's live tab title); default ON
        winrt::Windows::UI::Xaml::Controls::Primitives::ToggleButton _sessFuzzyBtn{ nullptr }; // (F) fuzzy
        winrt::Windows::UI::Xaml::Controls::CheckBox _sessOpenOnlyBtn{ nullptr }; // "Open" — filter the list to sessions live in any Agentmaster window (registry live)
        winrt::Windows::UI::Xaml::Controls::CheckBox _sessHiddenBtn{ nullptr }; // "Hidden" — REVEAL sessions in AppSettings.hiddenSessionIds (manually-hidden + auto-hidden on delete); default OFF (they are filtered out)
        winrt::Windows::UI::Xaml::Controls::CheckBox _sessFavOnlyBtn{ nullptr }; // "Favorite" (FAVORITES.md) — filter the list to favorited sessions (the star column / SessionStore "favorite" key); default OFF
        winrt::Windows::UI::Xaml::Controls::Button _sessWindowBtn{ nullptr }; // [1 month] — click cycles presets, hover opens the range popup
        winrt::Windows::UI::Xaml::Controls::Button _sessRefreshBtn{ nullptr }; // ↻ — re-enumerate the window + load-or-refresh each sidecar index (pick up new/updated sessions)
        winrt::Windows::UI::Xaml::Controls::Button _sessFilterChip{ nullptr }; // "✕ filter: …" — shown only while a row right-click "Filter" facet is active; click clears ALL facets
        winrt::Windows::UI::Xaml::Controls::Primitives::Popup _sessRangePopup{ nullptr }; // hover: From/To range picker (answer Q4 — text boxes)
        winrt::Windows::UI::Xaml::DispatcherTimer _sessRangeCloseTimer{ nullptr }; // hover-intent: button-exit schedules a close; entering the popup cancels it (bridges the button->popup gap)
        winrt::Windows::UI::Xaml::Controls::TextBox _sessFromBox{ nullptr };
        winrt::Windows::UI::Xaml::Controls::TextBox _sessToBox{ nullptr };
        int _sessionsWindowPreset{ 4 }; // index into {1d,3d,7d,14d,1mo,3mo}; default 1 month
        int64_t _sessionsFromMs{ 0 }; // custom range (popup Apply); 0 = use the preset
        int64_t _sessionsToMs{ 0 }; // 0 = now
        std::vector<_SessionsRow> _sessionsRows; // gathered for the current window (UI thread)
        std::vector<::Agentmaster::SessionIndexEntry> _sessionsEntries; // the sidecar index entries behind the rows (fast-phase haystack)
        std::unordered_map<std::wstring, int> _sessionsHitCounts; // sid -> matched messages (history + slow phase)
        std::unordered_map<std::wstring, std::vector<std::wstring>> _sessionsHitSnippets; // sid -> display snippets
        std::unordered_set<std::wstring> _sessionsFastIds; // fast-phase (title/dir/paths) matches
        std::unordered_set<std::wstring> _sessionsFavorites; // FAVORITES.md: the favorited session ids (SessionStore "favorite" key), loaded off-thread in _RefreshSessionsRows; drives the ★ column + the "Favorite" filter
        // Bookmark tags on the Sessions page: sid -> its tag list (SessionStore "tags" key), loaded
        // off-thread in the gather beside the favorites; drives the header TAG CHIPS row + the tag
        // facet of the row filter. Live-synced by _ToggleSessionTag (the tab-menu Tag panel) so an
        // open page reflects a toggle without a re-gather.
        std::unordered_map<std::wstring, std::vector<std::wstring>> _sessionsTags;
        winrt::Windows::UI::Xaml::Controls::ScrollViewer _sessTagChipsScroll{ nullptr }; // the TAG CHIPS row host (header row 2, table-width) — collapsed while no tags exist; horizontal-scrolls past ~a screenful of chips
        winrt::Windows::UI::Xaml::Controls::StackPanel _sessTagChipsPanel{ nullptr }; // the chips themselves — one blue, partially-transparent toggle chip per GLOBAL tag, rebuilt by _RebuildSessionsTagChips
        std::wstring _sessionsSelectedId;
        int _sessionsSortColumn{ 7 }; // default: Active (last activity), newest first — col 7 after the leftmost ★ column (FAVORITES.md) and the Tags column (after Branch) each shifted the rest +1
        bool _sessionsSortAscending{ false };
        std::wstring _sessionsQueryText; // the raw search text (folding happens in the engine)
        std::atomic<bool> _sessionsPageVisible{ false };
        std::atomic<uint64_t> _sessionsSearchGen{ 0 }; // bumps per query — a stale slow search self-cancels
        std::atomic<bool> _sessionsIndexing{ false }; // a background gather/index pass is running
        std::shared_ptr<ThrottledFunc<>> _sessionsSearchThrottled{ nullptr }; // keystroke debounce
        // Detail SUMMARY cache — keyed by id, validated by transcript mtime. The whole-file analyze
        // + box render happen off-thread once per (id, mtime); re-shows AND background PREFETCHES of
        // adjacent rows hit the cache for an instant, spinner-free render. A MULTI-entry map (was a
        // single entry) so Up/Down/click can warm neighbors ahead of navigation. The text carries
        // kSummarySepMark sentinel lines (rendered as full-width rules). UI-thread access only.
        struct _SessionsSummaryEntry
        {
            int64_t mtime{ 0 };
            std::wstring text;
        };
        std::unordered_map<std::wstring, _SessionsSummaryEntry> _sessionsSummaryCache;
        std::unordered_set<std::wstring> _sessionsSummaryLoading; // ids with an analyze in flight — dedupes a foreground select racing its own prefetch
        // Agentmaster: when set, a launched/restored/forked Claude tab is created WITHOUT focus (a
        // BACKGROUND tab) and the Sessions page is kept open — the Sessions-page right-click "bulk
        // open" path. _InitializeTab skips the SelectedItem switch; _ResumeSessionFromDisk /
        // _ForkSessionFromDisk skip _HideSessionsPage. Set around ONE open, reset right after.
        bool _openClaudeTabInBackground{ false };
        // Agentmaster (PERSISTENCE.md §14 "Claude Code's age bound"): true while _RestoreOneManagedTab runs ONE synchronous
        // _LaunchClaudeSession for a tab a window restore re-homes (a reopened window at the app's start, or Reopen Windows).
        // It is how _LaunchClaudeSession tells that re-home from every resume the user asks for (the Sessions page, the AI
        // search, Telegram's reactivate), which all pass a restored record too: only the re-home of a session busy when
        // Agentmaster went down lifts Claude Code's interrupted-turn age bound (RestoreWakeLiftsResumeAgeBound), so the owner's
        // own bound keeps holding for an old session resumed from history. Saved and restored around the launch by a scope
        // guard (a throwing launch never leaves it set), like _openClaudeTabInBackground. UI thread only.
        bool _relaunchingRestoredWindowTab{ false };
        // Agentmaster (MGR-K1, 2026-10-23): true while _LaunchFromManagerPage runs ONE synchronous launch the user started
        // on the Agent Manager page. While it is set, _NoteLaunchedSessionTab records the id of the tab the launch opened in
        // _managerPageLaunchOpened — the seams behind an Adopt or a Codex launch return no id, and the page must know which
        // session to start and select. Saved and restored around the launch (a scope guard: a throwing launch never leaves
        // it set, so a later launch from a tab is never mistaken for a page launch). UI thread only.
        bool _managerPageLaunchInFlight{ false };
        // The session the page launch above opened; "" until a seam maps a new tab. Only meaningful while
        // _managerPageLaunchInFlight is set (cleared at the start of every page launch).
        std::wstring _managerPageLaunchOpened;
        // Agentmaster (native-exe-only policy): true while the page-level "Claude not found" dialog
        // (_PromptClaudeMissing) is up, so a burst of not-found gates — e.g. a bulk Restore looping over
        // checked Claude sessions — collapses to a SINGLE dialog instead of stacking one per session.
        bool _claudeMissingPromptShowing{ false };
        // Agentmaster (PRESETS): true while the "preset can't launch" notice is up (or queued this tick), so a
        // burst — a window restore of several preset sessions with no key — shows ONE dialog. Re-armed when the
        // dialog closes, and in its catch, or the notice could never show again for the window's life.
        bool _presetLaunchErrorShowing{ false };
        bool _addPresetsHelpShowing{ false }; // Agentmaster (PRESETS): the "Add presets" dialog is up — a second click while it shows opens nothing (_PromptAddPresets)
        bool _queueWithoutPasteAsking{ false }; // Agentmaster (PENDING_INPUT.md §8f): the "Queue it without the paste?" question is up — a second click asks nothing more (_AskQueueWithoutPaste)
        // Agentmaster (MESSAGING.md §21.23): true while _RemoteLaunch runs the launch seams for a request from the phone. A
        // refusal those seams would show as a MODAL on the PC — no native claude.exe (_PromptClaudeMissing), a preset that
        // cannot start (_PromptPresetLaunchError) — and the silent refusals of _LaunchClaudeSession are recorded in
        // _remoteLaunchRefusal instead (_NoteRemoteLaunchRefusal): the user is at the phone, nobody may be at the PC to read a
        // dialog, and the reason goes back to the phone in the launch's answer. Set and cleared on the UI thread around ONE
        // synchronous launch (the _openClaudeTabInBackground idiom), so no other launch ever sees it.
        bool _remoteLaunchInFlight{ false };
        std::optional<::Agentmaster::RemoteLaunchOutcome> _remoteLaunchRefusal; // the FIRST refusal a seam recorded while _remoteLaunchInFlight was set
        // The visible row ids in TABLE (sorted+filtered) order — the Up/Down keyboard
        // navigation list (the archive page's _archiveVisibleOrder pattern). Rebuilt each render.
        std::vector<std::wstring> _sessionsVisibleOrder;

        // ===== Agentmaster (SESSIONS.md §9): the Sessions page's AI SEARCH =======================
        // The "AI" toggle beside the search box turns the box into a request line: Enter sends the
        // text to the process's ONE search conversation (SharedSessionSearchAgent — a hosted Sonnet
        // with two tool servers), which searches with the page's own search and tells the page which
        // sessions to show. The page is a VIEW of that conversation: every window's Sessions page
        // shows the same one. All of this state is UI-thread-only; the agent's events arrive on its
        // threads and are marshalled here (_SessionsAiAttach). Implementation:
        // TerminalPage.AgentSessionsAi.cpp.
        bool _sessionsAiMode{ false }; // the AI toggle is on: the search box sends requests, and the model's list (when there is one) replaces the table's rows
        bool _sessionsAiInUse{ false }; // this page is counted in the process-wide tally of pages that show the AI search (the last one out frees the agent's index and parks its process)
        uint64_t _sessionsAiListenerToken{ 0 }; // the agent listener of this page; 0 = not attached. Removed in ~TerminalPage (Rule #10)
        uint64_t _sessionsAiEpoch{ 0 }; // the conversation epoch the page shows; an event of an older one (before a reset) is dropped
        bool _sessionsAiHasShown{ false }; // _sessionsAiShownIds is a list the model put on the screen (an EMPTY one means "nothing fits": show no row)
        bool _sessionsAiPreview{ false }; // _sessionsAiShownIds is the rows of a search that the model has not picked from yet (shown at once, replaced by its pick)
        uint64_t _sessionsAiListTurn{ 0 }; // the request the list (or preview) belongs to: a preview never replaces the final list of its own request
        std::vector<std::wstring> _sessionsAiShownIds; // the listed sessions, full ids, in the model's order
        std::vector<::Agentmaster::SessionIndexEntry> _sessionsAiEntries; // their index entries as the agent sent them: the source of the rows outside the page's time window
        // The model's evidence per listed session (SESSIONS.md §9.12): full id -> its `why`, the one line it saw when it
        // read the session. Drawn as a quote line under the row's title and in full in the detail pane
        // (_SessionsAiReasonFor). Empty for a search's preview, cleared with the list.
        std::unordered_map<std::wstring, std::wstring> _sessionsAiReasons;
        // The table's sort when the list arrived. While the sort still is this one, the list keeps
        // the MODEL's order; a click on a column header changes the sort, and that column then
        // sorts the list like any other.
        int _sessionsAiSortColumn{ 7 };
        bool _sessionsAiSortAscending{ false };
        winrt::Windows::UI::Xaml::Controls::Primitives::ToggleButton _sessAiBtn{ nullptr }; // "AI": the mode toggle, INSIDE the search box at its right end (like an editor's regex toggle); a sibling of the box in the same grid cell, drawn over it
        bool _sessAiBoxPadded{ false }; // the search box's right padding was grown once, so its text ends before the toggle (_SessionsAiFitToggleIntoBox)
        bool _sessAiClearButtonMoved{ false }; // the search box's own clear (X) button was found in its template and shifted left of the toggle
        winrt::Windows::UI::Xaml::Controls::Button _sessAiResetBtn{ nullptr }; // the crossed circle: throw the conversation away. Shown in AI mode only
        winrt::Windows::UI::Xaml::Controls::Border _sessAiStrip{ nullptr }; // header row 3: the request, what happens now / the model's sentence, the context size. Shown in AI mode only
        winrt::Windows::UI::Xaml::Controls::Border _sessAiDot{ nullptr }; // the strip's state dot (working / ready / stopped / failed): a round Border, so this header needs no Shapes projection
        winrt::Windows::UI::Xaml::Controls::TextBlock _sessAiQuestionText{ nullptr }; // the strip's first line: the newest request
        winrt::Windows::UI::Xaml::Controls::TextBlock _sessAiStatusText{ nullptr }; // the strip's second line: the activity, the answer, or the hint
        winrt::Windows::UI::Xaml::Controls::TextBlock _sessAiUsageText{ nullptr }; // the strip's right end: context tokens of the conversation
        // The strip's "thinking <level>" toggle, left of the context size: a click moves the AI
        // search to the next thinking level (low -> ... -> max -> low; no off, which fails every
        // request on Claude Code 2.1.310), persisted for every window
        // (AppSettings::sessionsAiThinkingLevel). Shown in AI mode only, with the strip.
        winrt::Windows::UI::Xaml::Controls::Button _sessAiThinkingBtn{ nullptr };
        winrt::Windows::UI::Xaml::Controls::TextBlock _sessAiThinkingText{ nullptr }; // the toggle's label, "thinking low" ... "thinking max"
        // The strip's "the agent is running" motion (the user's pick of 2026-11-05: the state dot breathes and a light sweeps
        // along the strip's bottom edge): built with the strip (_BuildSessionsAiHeader), switched by every strip repaint and by
        // the page leaving the screen — on only while a request runs AND this page shows the AI search. Inert until built.
        AgentWorkingIndicator _sessAiWorking;
        // The AI toggle's SIGNALS on this page (SIDE_PANEL.md §2h "The AI toggle's signals", SESSIONS.md §9.1): the side panel's
        // signals on the page's own toggle — its two overlays built with the header (_BuildSessionsAiHeader), switched by
        // _AiToggleSignalsRepaint. Inert until the page's shell is built.
        winrt::Windows::UI::Xaml::Controls::Border _sessAiSignalHost{ nullptr };
        winrt::Windows::UI::Xaml::Controls::Border _sessAiSignalOutline{ nullptr };
        AgentAiToggleSignal _sessAiSignal;
        // THIS WINDOW's listener for both of its toggles' signals, apart from the two views' own listeners (whose tokens stand
        // for "this view shows the conversation", SessionSearchAgent::SetListenerShowing, and whose park rules count a window's
        // USE of the search): attached only once the process's agent exists (SharedSessionSearchAgentIfCreated — by the
        // periodic tick's belt, or at once when this window's own view attaches), so a window where nobody used the AI search
        // creates nothing. Removed in ~TerminalPage (Rule #10). 0 = not attached.
        uint64_t _aiSignalListenerToken{ 0 };
        // The conversation facts the toggles' signals are decided from, kept from the listener's newest event (or the seeding
        // snapshot): its epoch (an event of an older one, before a reset, is dropped), whether a request runs, and the
        // outcome waiting to be read. UI-thread-only.
        uint64_t _aiSignalEpoch{ 0 };
        bool _aiSignalBusy{ false };
        ::Agentmaster::AiSearchUnseen _aiSignalUnseen{ ::Agentmaster::AiSearchUnseen::None };

        // Agentmaster: IN-PLACE TITLE EDITING in the Sessions browser (the Manager's Explorer-tree
        // rename idiom, here over the Title cell). Two entry points — the row right-click "Edit
        // Title" and a "slow double-click" (re-clicking the already-selected row, the Windows-
        // Explorer rename gesture) — both call _BeginSessionsRename, which swaps the Title cell for a
        // focused TextBox (a ContentDialog is ruled out: a text box inside one gets no keypresses
        // under XAML Islands). Commit writes the durable SessionStore title and, for a session known
        // to the registry, routes through _RenameClaudeSession so the live tab + Explorer/board lens
        // track it (Rule #11).
        std::wstring _sessRenamingId; // the row whose Title cell is currently an editable TextBox ("" = none)
        winrt::Windows::UI::Xaml::Controls::TextBox _sessRenameBox{ nullptr }; // the live editor; while it exists a re-render is suppressed so a background tick can't tear it out
        std::wstring _sessRenamePendingId; // the row armed for slow-double-click rename (consumed by the next selected-row click or disarmed by a double-tap)
        winrt::Windows::UI::Xaml::DispatcherTimer _sessRenameArmTimer{ nullptr }; // disambiguates the slow second click from a fast double-click (interval = GetDoubleClickTime); a row double-tap disarms it (a double-click resumes, never renames)

        // Agentmaster: a ROW-LEVEL filter set from a session row's right-click "Filter \xBB" submenu —
        // narrows the visible set to rows matching the clicked ("anchor") row in one or more
        // dimensions. It COMPOSES with the search text + the scope/Open/Hidden toggles as AND (it is
        // applied at the same _RenderSessionsTable chokepoint as those). Multiple facets stack, one
        // per dimension: directory, branch, a created-time bucket (day/week/month — mutually
        // exclusive granularities of the one time axis), and the fork family. Picking a facet a row
        // already matches toggles that facet OFF (so the same menu item is a clean toggle). Purely a
        // transient browse-list view-state — nothing persisted, nothing touched on disk.
        enum class _SessionsRowFilterKind
        {
            SameDirectory,
            SameBranch,
            SameDay, // created within the same local calendar day as the anchor row
            SameWeek, // created within the same local week (Monday-start)
            SameMonth, // created within the same local calendar month
            ForkFamily, // the anchor session, its fork parent, and everything sharing that lineage (within the listed window)
        };
        struct _SessionsRowFilterState
        {
            enum class TimeGran
            {
                None,
                Day,
                Week,
                Month
            };
            bool hasDir{ false };
            std::wstring dir; // matched filesystem-aware (NormDirKey — Rule #8)
            bool hasBranch{ false };
            std::wstring branch; // exact match (git refs are case-sensitive)
            TimeGran timeGran{ TimeGran::None };
            int64_t timeStartMs{ 0 }; // [start, end) created-time window (local bucket), DST-safe
            int64_t timeEndMs{ 0 };
            std::wstring timeLabel; // "day 2026-06-20" / "week of 2026-06-15" / "month 2026-06"
            bool hasFamily{ false };
            std::unordered_set<std::wstring> familyIds; // ForkFamily — the connected fork-graph component
            // Bookmark tags (the header chips row): the SELECTED tag names, in click order. Matched
            // case-insensitively (FoldTagName); multiple selected tags NARROW (a row must carry ALL
            // of them — facets AND, like every other dimension). Rides this struct so the ✕ chip /
            // "Clear filters" / the "· filtered" count line all cover it for free.
            std::vector<std::wstring> tags;
            // Agentmaster (SESSIONS.md §10): the FOLDER FILTER's picked folders (display spellings, in pick
            // order) from the filters row's "Folders" dropdown. Unlike every other facet these combine with
            // OR: a row passes when ANY picked folder covers its launch folder or its inferred folder
            // (SessionInPickedFolders — exact, or with the subfolders per _sessFolders.includeSubfolders).
            // The folder facet as a whole still ANDs with the rest. Rides this struct so the ✕ chip, "Clear
            // filters" and the "· filtered" count line cover it exactly like the tags.
            std::vector<std::wstring> folders;
            bool Any() const { return hasDir || hasBranch || timeGran != TimeGran::None || hasFamily || !tags.empty() || !folders.empty(); }
        };
        _SessionsRowFilterState _sessionsRowFilter;

        // Agentmaster (SESSIONS.md §10): the FOLDER FILTER dropdown's controls and state. The "📂 Folders"
        // toggle sits in the filters row; it opens ONE popup (built once, parented into the page host — a
        // main-tree popup, so its find box takes keypresses under XAML Islands) holding a find box, the
        // folder list split 50% / 50% — RECENT (the folder whose newest session was active last first) over
        // MOST USED (the folder more sessions worked in first), both over the page's gathered sessions —
        // the picked folders as removable chips, "Include subfolders" and Clear. Dismissed by a press
        // outside the card, Escape, the toggle, the page's hide and the tab-switch dismiss. All UI-thread.
        struct _SessionsFolderFilterUi
        {
            winrt::Windows::UI::Xaml::Controls::Primitives::ToggleButton button{ nullptr }; // the filters-row trigger; checked (accent) while any folder is picked
            winrt::Windows::UI::Xaml::Controls::Primitives::Popup popup{ nullptr }; // the dropdown, parented into the page host
            winrt::Windows::UI::Xaml::Controls::Border card{ nullptr }; // the popup's child: the inside/outside test of the outside-press dismissal
            winrt::Windows::UI::Xaml::Controls::TextBox findBox{ nullptr }; // narrows both halves; Enter adds (a typed absolute path, else the top RECENT match)
            winrt::Windows::UI::Xaml::Controls::Button addBtn{ nullptr }; // "+": the find box's Enter, shown only while Enter would add something
            winrt::Windows::UI::Xaml::Controls::Grid lists{ nullptr }; // the two halves (header, list, header, list — the lists in equal Star rows); its Height is set per open
            winrt::Windows::UI::Xaml::Controls::TextBlock recentHeader{ nullptr }; // "RECENT · N folders"
            winrt::Windows::UI::Xaml::Controls::StackPanel recentList{ nullptr }; // the RECENT half's rows
            winrt::Windows::UI::Xaml::Controls::TextBlock usedHeader{ nullptr }; // "MOST USED · N folders"
            winrt::Windows::UI::Xaml::Controls::StackPanel usedList{ nullptr }; // the MOST USED half's rows
            winrt::Windows::UI::Xaml::Controls::TextBlock hint{ nullptr }; // one line under the lists: inference running / nothing matches / what Enter adds
            winrt::Windows::UI::Xaml::Controls::StackPanel pickedPanel{ nullptr }; // the picked folders as "name ✕" chips (or a dim "none picked" line)
            winrt::Windows::UI::Xaml::Controls::CheckBox subfoldersBox{ nullptr }; // "Include subfolders" (mirrors includeSubfolders)
            winrt::Windows::UI::Xaml::Controls::Button clearBtn{ nullptr }; // drops every picked folder (keeps the subfolders preference)
            bool includeSubfolders{ false }; // a picked folder also covers the folders under it; a page preference kept across "Clear filters", not persisted
            bool outsideHooked{ false }; // the page host's handledEventsToo PointerPressed hook is registered (once per page)
            bool listsQueued{ false }; // a find-box rebuild is queued for the next tick (coalesces a typing burst)
            bool renderOwed{ false }; // inferred folders landed while the page was hidden: re-render the table when it comes back
            std::wstring topMatch; // the first RECENT row of the current find text — what Enter adds when the text is not a path
            std::unordered_map<std::wstring, std::wstring> knownSpelling; // NormDirKey -> the lists' spelling, so a typed path adopts the spelling the sessions use
        };
        _SessionsFolderFilterUi _sessFolders;
        // Agentmaster (SESSIONS.md §10): the inferred-folder CACHE — one entry per session, valid while its
        // transcript's (size, mtime) and the git-arm setting are unchanged, so only the first gather of a
        // window pays the inference (git probes on a cold disk cache measured 6.6 s for a month). UI-thread
        // map; the gather reads a COPY off-thread. Never pruned: bounded by the sessions ever listed here.
        struct _SessionsInferredDir
        {
            int64_t sizeBytes{ 0 }; // the transcript size the inference read
            int64_t mtimeMs{ 0 }; // the transcript mtime the inference read
            bool git{ false }; // AppSettings::inferGitRoot at that time (the git arm changes the answer)
            std::wstring inferred; // the inferred folder; EMPTY = the same folder as the launch folder
        };
        std::unordered_map<std::wstring, _SessionsInferredDir> _sessionsInferredDirCache;
        // One session the follow-up inference pass must compute (a cache miss of the gather): its id, launch
        // folder (the inference's fallback), the (size, mtime) key, and a COPY of its tool-touched paths.
        struct _SessionsInferJob
        {
            std::wstring id;
            std::wstring workingDir;
            int64_t sizeBytes{ 0 };
            int64_t mtimeMs{ 0 };
            std::vector<std::wstring> paths;
        };
        uint64_t _sessionsGatherGen{ 0 }; // bumps each time a gather lands; an inference pass applies its results to the rows only for ITS gather (the cache takes them either way)
        std::atomic<int> _sessionsInferPasses{ 0 }; // inference passes running now (a re-gather can start a second one); > 0 = the dropdown's hint says "still finding"

        // Agentmaster: WINDOW-LEVEL page overlays (Archive, Sessions, any future full-window
        // page mounted over Root) — each registers itself ONCE at build (host + its atomic
        // visibility mirror + an optional extra-dismiss hook, e.g. closing an owned Popup,
        // which the collapsed host would NOT hide — popups render in the popup root). Generic
        // dismiss sites (the tab-switch seam in TabManagement.cpp) close ALL of them without
        // knowing any page by name, so a new page binds automatically by registering.
        struct _AgentPageOverlay
        {
            winrt::Windows::UI::Xaml::Controls::Grid host{ nullptr };
            std::atomic<bool>* visibleMirror{ nullptr };
            std::function<void()> onDismiss; // optional (close popups etc.); may be empty
            std::function<void()> onRestore; // optional: re-apply transient view state (scroll/focus) a collapse drops, when the Manager tab is re-selected; may be empty
            bool restoreOnReturn{ false }; // "logically open" intent — set true by the page's Show, false by its Hide (NOT by dismiss/restore); _RestoreAgentPageOverlays re-shows it on return to the Manager tab. Order-independent, so a Resume's synchronous tab-switch dismiss can't out-race the page's own Hide.
        };
        std::vector<_AgentPageOverlay> _agentPageOverlays;

        bool _isInFocusMode{ false };
        bool _isFullscreen{ false };
        bool _isMaximized{ false };
        bool _isAlwaysOnTop{ false };
        bool _showTabsFullscreen{ false };

        std::optional<uint32_t> _loadFromPersistedLayoutIdx{};

        bool _rearranging{ false };
        std::optional<int> _rearrangeFrom{};
        std::optional<int> _rearrangeTo{};
        bool _removing{ false };
        // Agentmaster (tab move): true only while _TryMoveTab has the moved TabViewItem OUT of TabItems.
        // Taking the SELECTED item out makes the TabView select its nearest neighbor for that instant,
        // and _OnTabSelectionChanged would otherwise run the whole selection funnel on a tab the user
        // never visited — marking it read, clearing its red flash and any manual Mark Unread, waking it
        // if it was Deactivated, logging a false [nav] tab-focus, and scrolling the strip to it (the
        // hooks.log shows `tab-move` -> `tab-focus <neighbor>` -> `tab-focus <moved>`). The funnel ignores
        // selection changes while this is set; the one real selection of the moved tab runs right after
        // it clears. UI thread only.
        bool _movingTab{ false };
        // Agentmaster (tab-strip reveal — a NEW tab): true only while _InitializeTab makes a brand-new tab the
        // strip's selection, BEFORE the strip's first layout pass with that tab in it. _OnTabSelectionChanged
        // then HOLDS the switch (it records it in _tabSwitchHeldForNewTab and returns), and _InitializeTab runs
        // the held switch right after that layout pass. Two orderings are forced here:
        //   - the selection must come BEFORE the layout pass: the pass grows MUX's ItemsPresenter, and MUX
        //     answers that by scrolling the SELECTED tab into view (TabView::OnItemsPresenterSizeChanged ->
        //     BringSelectedTabIntoView). When the selection came after the pass, the selected tab during it was
        //     still the tab the user had been on, so a tab opened from ANOTHER tab's context menu ("New Session
        //     Here", "Fork session", "Duplicate tab") scrolled the strip back to the old tab and left the new
        //     one, opened right under the mouse, off screen (2026-10-03, release: 28 tabs away in a 453-tab
        //     window). MUX's request is processed after the switch already found the new tab on screen, so
        //     nothing undid it. Since 2026-10-05 the strip ignores such requests (_EnsureTabStripScrollViewer
        //     turns its bring-into-view off), so this order is a belt for a strip whose ScrollViewer is not bound
        //     yet; the next point still holds on its own.
        //   - the switch must come AFTER the layout pass: the switch reveals the tab in the strip, and a tab the
        //     strip has not laid out yet can only be revealed with ListView::ScrollIntoView, whose panel then
        //     places it at an ESTIMATED position (it recycles every header and anchors the tab index-times-the-
        //     average-width from the first realized one), far off on a strip of hundreds of tabs. The switch
        //     also swaps the tab's content in, which must keep its first layout on the next tick (a terminal
        //     control starts its connection on its first layout, and _LaunchClaudeSession wires the session up
        //     after _InitializeTab returns).
        // UI thread only.
        bool _holdTabSwitchForNewTab{ false };
        // Agentmaster (tab-strip reveal — a NEW tab): set by _OnTabSelectionChanged when it held a switch under
        // _holdTabSwitchForNewTab. _InitializeTab reads and clears it, and runs the held switch only when one was
        // actually raised: a selection that changed nothing raises no SelectionChanged, and running the funnel
        // then would re-run the switch for the tab the user was ALREADY on — scrolling the strip to it, the very
        // jump the hold prevents. UI thread only.
        bool _tabSwitchHeldForNewTab{ false };

        // Agentmaster (Shift+Click background-activate): a Shift+Click on a managed session tab must
        // ACTIVATE the session in place WITHOUT switching to it. A MUX TabViewItem drives its selection
        // on pointer-RELEASE (after our press handler), so the switch can't be cancelled at press time.
        // Since TAB-K4 (2026-10-23) the press keeps that release from selecting the tab at all
        // (_tabShiftActivatePress below); this one-shot veto is the FALLBACK for a press whose release
        // swallow could not be armed: _OnTabPointerPressed ARMS it and _OnTabSelectionChanged snaps the
        // selection back to _tabSelectRevertTo before any content-swap side effects run.
        // _revertingTabSelection guards the revert's own re-entrant SelectionChanged.
        bool _suppressTabSelectForActivate{ false };
        bool _revertingTabSelection{ false };
        winrt::Windows::Foundation::IInspectable _tabSelectRevertTo{ nullptr };
        // Agentmaster (TAB-K4, 2026-10-23): the Shift+Click press in flight on a managed session tab, the press
        // _OnTabPointerPressed turned into "activate in place". While it is engaged, a one-shot PointerReleased handler
        // sits on the pressed tab's template root and marks the press's release handled, so the item skips the selection
        // tap it queued at the press: no selection, no focus moved onto the tab header, no strip scroll
        // (_ArmTabShiftActivateRelease). Engaged by the press; reset, which revokes the handler, by that release and by
        // every later tab press. UI thread only.
        struct TabShiftActivatePress
        {
            uint32_t pointerId{ 0 }; // the pressing pointer; a release of any other pointer passes untouched
            winrt::Windows::UI::Xaml::UIElement::PointerReleased_revoker releaseRevoker; // removes the one-shot handler (on reset, or the page's destruction)
        };
        std::optional<TabShiftActivatePress> _tabShiftActivatePress;

        bool _activated{ false };
        bool _visible{ true };

        // Agentmaster: theme-refresh coalescing (the 2026-08-14 RDP freeze). While
        // _RefreshUIForSettingsReload walks the panes, every TermControl::UpdateControlSettings
        // raises PropertyChanged("BackgroundBrush") whose handler re-enters _updateThemeColors —
        // panes × tabs × the per-tab visual-state flip made one settings reload a multi-minute
        // UI-thread grind at fleet scale. The reload suppresses the re-entry and runs ONE trailing
        // pass; the new-tab-button repaint keys on its input pair so an unchanged repaint skips its
        // resource inserts + two VisualStateManager transitions.
        bool _themeColorUpdatesSuppressed{ false };
        std::optional<std::pair<til::color, til::color>> _lastNewTabButtonColorKey;

        std::vector<std::vector<Microsoft::Terminal::Settings::Model::ActionAndArgs>> _previouslyClosedPanesAndTabs{};

        uint32_t _systemRowsToScroll{ DefaultRowsToScroll };

        // use a weak reference to prevent circular dependency with AppLogic
        winrt::weak_ref<winrt::TerminalApp::IDialogPresenter> _dialogPresenter;
        // Agentmaster (flows TAB-K3): this page's About dialog, BUILT IN CODE on the first "Open about dialog" and kept
        // for the page's life — the lifetime the declared, lazily realized x:Load element had. Kept rather than rebuilt
        // per open because AboutDialog checks for an update in its constructor: one instance = one check, as before.
        // Code-built (never in TerminalPage.xaml) so WinUI shows it as a whole popup that UI Automation and screen
        // readers can read (see _ShowDialogHelper). nullptr until the first open; UI thread only.
        winrt::TerminalApp::AboutDialog _aboutDialog{ nullptr };

        winrt::com_ptr<AppKeyBindings> _bindings{ winrt::make_self<implementation::AppKeyBindings>() };
        winrt::com_ptr<ShortcutActionDispatch> _actionDispatch{ winrt::make_self<implementation::ShortcutActionDispatch>() };

        winrt::Windows::UI::Xaml::Controls::Grid::LayoutUpdated_revoker _layoutUpdatedRevoker;
        StartupState _startupState{ StartupState::NotInitialized };

        std::vector<Microsoft::Terminal::Settings::Model::ActionAndArgs> _startupActions;
        winrt::Microsoft::Terminal::TerminalConnection::ITerminalConnection _startupConnection{ nullptr };

        std::shared_ptr<Toast> _windowIdToast{ nullptr };
        std::shared_ptr<Toast> _actionSavedToast{ nullptr };
        std::shared_ptr<Toast> _actionSaveFailedToast{ nullptr };
        std::shared_ptr<Toast> _windowCwdToast{ nullptr };

        winrt::Windows::UI::Xaml::Controls::TextBox::LayoutUpdated_revoker _renamerLayoutUpdatedRevoker;
        int _renamerLayoutCount{ 0 };
        bool _renamerPressedEnter{ false };

        TerminalApp::WindowProperties _WindowProperties{ nullptr };
        PaneResources _paneResources;

        TerminalApp::ContentManager _manager{ nullptr };

        std::shared_ptr<TerminalSettingsCache> _terminalSettingsCache{};

        struct StashedDragData
        {
            winrt::com_ptr<winrt::TerminalApp::implementation::Tab> draggedTab{ nullptr };
            winrt::Windows::Foundation::Point dragOffset{ 0, 0 };
        } _stashed;

        safe_void_coroutine _NewTerminalByDrop(const Windows::Foundation::IInspectable&, winrt::Windows::UI::Xaml::DragEventArgs e);

        __declspec(noinline) CommandPalette _loadCommandPaletteSlowPath();
        bool _commandPaletteIs(winrt::Windows::UI::Xaml::Visibility visibility);
        __declspec(noinline) SuggestionsControl _loadSuggestionsElementSlowPath();
        bool _suggestionsControlIs(winrt::Windows::UI::Xaml::Visibility visibility);

        // Agentmaster (flows TAB-K3): show a dialog BUILT IN CODE through this window's presenter (it used to take the
        // x:Name of a dialog declared in TerminalPage.xaml; no dialog is declared there any more). A dialog that is in the
        // live tree is shown by WinUI with only its inner layout moved into a popup nested inside the page, which UI
        // Automation does not reach; a code-built one is shown as a whole popup named by its title. The one-dialog-at-a-time
        // rule is the presenter's (TerminalWindow::ShowDialog).
        //   dialog - the dialog to show (by value: the coroutine keeps it alive across its suspension).
        // Returns the button the user chose, or None when the window has no presenter or another dialog won the race.
        // Throws whatever ShowAsync throws (the callers' contract is unchanged).
        winrt::Windows::Foundation::IAsyncOperation<winrt::Windows::UI::Xaml::Controls::ContentDialogResult> _ShowDialogHelper(winrt::Windows::UI::Xaml::Controls::ContentDialog dialog);

        void _ShowAboutDialog();
        winrt::Windows::Foundation::IAsyncOperation<winrt::Windows::UI::Xaml::Controls::ContentDialogResult> _ShowConfirmCloseDialog(ConfirmCloseDialogKind kind);
        winrt::Windows::Foundation::IAsyncOperation<winrt::Windows::UI::Xaml::Controls::ContentDialogResult> _ShowCloseReadOnlyDialog();
        // Agentmaster (flows TAB-K3): the multi-line paste warning, built in code; it now takes the preview it shows (the
        // declared dialog's ClipboardText block was filled by the paste handler before the call).
        //   clipboardPreview - the (already shortened) clipboard text to preview; cleared from the dialog after it closes.
        // Returns the button chosen (Primary = paste anyway). Throws what _ShowDialogHelper throws.
        winrt::Windows::Foundation::IAsyncOperation<winrt::Windows::UI::Xaml::Controls::ContentDialogResult> _ShowMultiLinePasteWarningDialog(winrt::hstring clipboardPreview);
        winrt::Windows::Foundation::IAsyncOperation<winrt::Windows::UI::Xaml::Controls::ContentDialogResult> _ShowLargePasteWarningDialog();

        void _CreateNewTabFlyout();
        std::vector<winrt::Windows::UI::Xaml::Controls::MenuFlyoutItemBase> _CreateNewTabFlyoutItems(winrt::Windows::Foundation::Collections::IVector<Microsoft::Terminal::Settings::Model::NewTabMenuEntry> entries);
        winrt::Windows::UI::Xaml::Controls::IconElement _CreateNewTabFlyoutIcon(const winrt::hstring& icon);
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _CreateNewTabFlyoutProfile(const Microsoft::Terminal::Settings::Model::Profile profile, int profileIndex, const winrt::hstring& iconPathOverride);
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _CreateNewTabFlyoutAction(const winrt::hstring& actionId, const winrt::hstring& iconPathOverride);

        void _OpenNewTabDropdown();
        HRESULT _OpenNewTab(const Microsoft::Terminal::Settings::Model::INewContentArgs& newContentArgs);
        TerminalApp::Tab _CreateNewTabFromPane(std::shared_ptr<Pane> pane, uint32_t insertPosition = -1);
        // Agentmaster (the Agent Manager PAGE — see _managerPage): build this window's one Manager content,
        // wire it to the engine, and keep it OFF screen (lens hidden) until the Home button shows it. Once,
        // from _OnFirstLayout, before the side panel (which delegates sort/menu/selection to it).
        void _CreateAgentManagerPage();
        // Agentmaster: put the Agent Manager page on screen (idempotent — a second call while it is up is a
        // no-op, so a double-clicked Home never flickers). `reason` names the entry point for the [nav] log
        // line ("home", "last tab closed", ...). UI thread only; never throws (failures are logged).
        void _ShowManagerPage(std::wstring_view reason);
        // Agentmaster: take the page off screen because a TAB (`toTab`, named in the [nav] line) is about to
        // be shown in its place. Only flips the page state (flag, lens, Home paint); the caller MUST follow
        // with _UpdatedSelectedTab(toTab), whose content swap replaces the page in _tabContent and collapses
        // the full-window pages over it. No-op when the page is not up. UI thread; never throws.
        void _HideManagerPage(const TerminalApp::Tab& toTab);
        // Agentmaster: clear the tab strip's selection for the page, marking the re-entrant SelectionChanged
        // as ours (_managerPageDeselecting). Called by _ShowManagerPage and after any strip mutation the page
        // survives (MUX re-selects a neighbor when an item leaves a selection-less strip). UI thread only.
        void _DeselectTabStripForManagerPage();
        // Agentmaster: a caller is about to select `tab` while the page is up. When `tab` is ALREADY the
        // strip's selected item (MUX kept or re-acquired it under the page), selecting it again raises no
        // SelectionChanged, so this runs the switch the funnel would have run (hide the page, swap the tab
        // in, the Agentmaster selection effects). Otherwise a no-op: the caller's selection change reaches
        // _OnTabSelectionChanged, which leaves the page itself. Returns true when it switched. UI thread.
        bool _LeaveManagerPageOntoSelectedTab(const TerminalApp::Tab& tab);
        void _InitAgentmasterEngine(); // Agentmaster: start the SessionRegistry + hooks bridge
        // Agentmaster (AI_TITLES.md §14): `opening` = what the new-session card gave: its title wins over `title`, its first
        // message goes with the launch or through the session's queue (_FinishSessionOpening). A default one changes nothing.
        std::wstring _SpawnClaudeSession(winrt::hstring workingDir, winrt::hstring title, uint32_t insertPosition = -1, winrt::hstring model = {}, const std::wstring& presetSessionId = {}, const ::Agentmaster::SessionOpening& opening = {}); // Agentmaster (insertPosition: -1 == end/NewTabPosition default; a tab-context-menu spawn passes clickedIndex+1 so the new tab lands next to the clicked tab. model: the launch-model picker's per-LAUNCH `--model <id>` pick (the new-session card's lit pill, the Launch button's menu); "" = Default, the settings model. presetSessionId: MESSAGING.md §21.17 — the id the new session takes, minted by the caller (the Telegram bot's new-thread picker binds the user's thread to it before the tab exists); "" = mint one. Returns the new session's id, or "" when no tab opened — the claude.exe gate, a refused preset, a failed pane — which _RemoteLaunch turns into its answer, MESSAGING.md §21.23; every other caller ignores it)
        // Agentmaster (AI_TITLES.md §14): `titleMark` = whether the session's first prompt may still name it. ByRule (every caller
        // without a dialog): the rule of AiTitleWantedAtLaunch; Open: yes, a fork too, whatever title it opens with; Settled: no.
        TerminalApp::Tab _LaunchClaudeSession(winrt::hstring workingDir, winrt::hstring title, std::optional<::Agentmaster::SessionInfo> restored, const std::wstring& forkFromId = {}, uint32_t insertPosition = -1, const std::wstring& modelOverride = {}, const std::wstring& initialPrompt = {}, const std::wstring& inheritLaunchFromId = {}, const std::wstring& presetSessionId = {}, const std::vector<std::pair<std::wstring, std::wstring>>& extraEnv = {}, ::Agentmaster::LaunchTitleMark titleMark = ::Agentmaster::LaunchTitleMark::ByRule); // Agentmaster (MESSAGING.md §21.17): presetSessionId = the id a FRESH launch takes (no `restored`, no fork) instead of a minted one — ignored by a resume, a restore and a fork. // Agentmaster (HOOKS.md "Interrupted turns", situation B): extraEnv = variables added to THIS launch's claude environment after the spec's own (the last value of a name wins) — a fork whose source's API error was taken back gets CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1 so it continues by itself; {} for every other launch. // Agentmaster (PRESETS): modelOverride is now a LAUNCH TARGET — "" (inherit / Default), a model id, or "@<presetId>" — resolved by _ResolveLaunchForSpawn; an empty target reuses the snapshot of the resumed session, else the fork source, else inheritLaunchFromId (the /handover origin), and the result is stored under the new session id (launchArgs) so every later relaunch keeps it // Agentmaster (returns the created tab; forkFromId set => fork that conversation into a new id; insertPosition threads tab placement, default -1 == end; modelOverride: launch-model picker — non-empty adds ` --model <id>` to THIS launch's commandline; initialPrompt: COMMANDS.md — non-empty rides the commandline as the positional prompt claude submits as the session's FIRST turn, the /handover successor's kickoff)
        void _HandleCommandHandover(const std::wstring& sessionId, const std::wstring& mdPayload, const std::wstring& commandArgs = {}, bool inPlace = false, bool standby = false); // Agentmaster (COMMANDS.md): a /handover-family await resolved — if THIS window hosts the origin session's tab, FAN OUT one successor PER collected markdown (mdPayload = the '|'-joined path set, SplitWatchPaths): each HANDOVER-*.md starts its OWN "<title> (handover N)" successor whose first user message is THAT file's content, via the per-file delivery tiers (commandline under the escaped budget; full-document bracketed-paste injection above it; NEVER truncated), tabs in write order right of the origin. commandArgs = the typed command's <command-args> verbatim — its LEADING words may name a §6b per-message successor-model hint ("/handover [fable] do x…", PickModelFromArgsHint), overriding the per-command Successor-model combo for THIS handover only. inPlace=false (/handover) spawns every successor as a new tab; inPlace=true (/handover-here) puts the FIRST file's successor INTO the origin tab via _RestartTabIntoFreshSession (additional files beside it), degrading to the new-tab spawn if the in-place swap is unavailable. standby=true (/handover-standby, §5b — mutually exclusive with inPlace) spawns new tabs like /handover but delivers NOTHING at launch: every file (content AND pointer alike) rides the pump's STANDBY lane, which TYPES it into the successor's input box without submitting (BuildPromptFill — one Enter away; the commandline tier is structurally excluded because a positional prompt auto-submits)
        std::wstring _RestartTabIntoFreshSession(const TerminalApp::Tab& originTab, const ::Agentmaster::SessionInfo& origin, const std::wstring& dir, const std::wstring& title, const std::wstring& initialPrompt, const std::wstring& modelOverride = {}); // Agentmaster (COMMANDS.md — /handover-here): REPLACE the origin session's live pane in place with a brand-new FRESH conversation — "Open New Session Here -> Default" spawn semantics (new minted id, the settings model unless the §6b per-command successor modelOverride is set, same dir) delivered through the Restart-session swap (_RestartManagedSession's recipe: HardResetWithoutErase + Connection swap + Start, scrollback kept); _BindClaudeSessionToTab's re-home block then archives the origin (live=false, injector cleared, resumable from Sessions) and re-keys the tab onto the successor. Returns the successor's session id ("" == refused/failed — the caller falls back to the new-tab spawn so the handover is never lost). UI thread only
        // Agentmaster (COMMANDS.md §5 — the over-budget /handover delivery): a successor spawned with a
        // document too large for the commandline carries it as a Pending queue prompt instead; this map
        // tracks {successor sessionId -> the queued prompt id + timing} and the PUMP (ticked by the
        // scanner's liveness probe) injects it as ONE bracketed paste (BuildPromptSubmission — the
        // stdin pipe has no CreateProcessW ceiling) once the session has STARTED (SessionInfo.started:
        // its ConPTY/claude actually launched; injecting earlier is silently dropped by a
        // pre-Connected WriteInput) plus a short settle. Delivered via the Send-now recipe (mark Sent
        // -> Inject -> roll back to Pending on failure), so the echo dedup + the scheduler's
        // Enter-retry watchdog back it exactly like any other sent prompt. Transient (not persisted):
        // after a restart the prompt is still Pending in the session's queue — visible in Auto
        // Testing, deliverable by Send-now — it just no longer auto-injects. UI thread only —
        // BOTH sweeps below marshal (fire_and_forget + resume_foreground, the _RunAgentLanesTick
        // idiom) since the scanner's liveness probe fires on the SCANNER thread while
        // _HandleCommandHandover writes these maps on the UI thread.
        //
        // The STANDBY lane (COMMANDS.md §5b — /handover-standby) rides the SAME map with a
        // different entry shape: promptId EMPTY + standbyText carrying the document. The pump then
        // FILLS instead of sends — Inject(BuildPromptFill(text)), the bracketed paste with NO
        // submit CR — and VERIFIES the draft actually landed by reading the session's input box
        // (ControlCore::ReadPendingInputDraft, the PENDING_INPUT.md primitive): a box still empty
        // after the verify window means the TUI ate the paste pre-raw-mode (the Enter-retry
        // gotcha's text-eaten sibling — there is no echo to watchdog a fill), so it re-fills, at
        // most kStandbyMaxAttempts times, NEVER while the box holds ANY text (a user draft
        // must never be appended to), and NEVER once the user has DRIVEN the session (the pure
        // StandbySessionTakenOver latch, both phases: a turn in flight now, or proof one ever
        // ran — a fast turn completed between ticks would otherwise read as an eaten paste and
        // re-fill the delivered briefing). Deliberately OUTSIDE the queue: a Pending row could be
        // auto-SENT by a Full autorunner and a Sent row would arm the Enter-retry watchdog —
        // either would defeat standby, whose whole contract is "nothing submits without the
        // user's Enter". Not restart-durable — the briefing FILE is the durable copy (standby
        // arms the §6b delete only AFTER a VERIFIED fill, so an undelivered draft always leaves
        // its file on disk).
        struct PendingHandoverInjection
        {
            std::wstring promptId; // the queued prompt carrying the full document ("" == a standby entry)
            int64_t armedMs{ 0 }; // when the successor spawned (drives the give-up deadline)
            int64_t startedSeenMs{ 0 }; // first tick that saw SessionInfo.started (inject after the settle delay)
            std::wstring standbyText; // STANDBY: the document to TYPE (non-empty == the standby lane)
            std::wstring standbyMdPath; // STANDBY: the briefing file — the §6b delete arms on a VERIFIED fill ("" == never, the pointer text names it)
            int64_t injectedAtMs{ 0 }; // STANDBY: when the last fill was injected (0 == not yet; drives the verify window)
            int32_t fillAttempts{ 0 }; // STANDBY: fills injected so far (capped at kStandbyMaxAttempts)
            // AI_TITLES.md §14: a launch dialog's first message (no /handover document: the log says so). `afterTurn` = the fork
            // goes on with its source's turn, so the message waits for that turn (SessionOpening.h OpeningMessageMustWait);
            // `watchSeen` / `turnSeen` = what the pump saw of it: the stop watch at work, a turn running or stopped.
            bool firstMessage{ false };
            bool afterTurn{ false };
            bool watchSeen{ false };
            bool turnSeen{ false };
        };
        std::unordered_map<std::wstring, PendingHandoverInjection> _pendingHandoverInjections;
        winrt::Windows::Foundation::IAsyncAction _PumpHandoverInjectionsImpl(); // Agentmaster (terminate-net): the body, awaited inside its try/catch (see _RunAgentLanesTick)
        winrt::fire_and_forget _PumpHandoverInjections(); // ticked alongside the lanes tick (_RunAgentLanesTick, TerminalPage.AgentLanes.cpp); self-marshals to the UI thread
        // Agentmaster (COMMANDS.md §6b — "delete the handover file after a successful hand-off"):
        // the opt-in delete is deferred until the successor has actually STARTED (its ConPTY/claude
        // launched — SessionInfo.started), not merely been created: a tab spawned in the background
        // starts lazily, and a launch that never comes up must LEAVE the briefing on disk so the
        // user can re-run. {successor sessionId -> the md path + arm time}; swept by
        // _SweepHandoverDeletes on the same liveness tick as the paste pump. Only the content +
        // paste tiers ever enter (the pointer tier's successor must READ the file), and a session
        // that dies/archives before starting drops WITHOUT deleting. IN-MEMORY only (not persisted),
        // so the wait spans a single app RUN — a successor un-started at exit is not re-armed next
        // launch and its briefing is KEPT (the safe direction); durable arming would be needed to
        // sweep across a restart. The sweep also drops every entry (keeping files) if the user turns
        // delete-after OFF mid-flight — the current setting wins, in the never-delete direction.
        struct PendingHandoverDelete
        {
            std::wstring mdPath;
            int64_t armedMs{ 0 };
        };
        std::unordered_map<std::wstring, PendingHandoverDelete> _pendingHandoverDeletes;
        winrt::Windows::Foundation::IAsyncAction _SweepHandoverDeletesImpl(); // Agentmaster (terminate-net): the body, awaited inside its try/catch (see _RunAgentLanesTick)
        winrt::fire_and_forget _SweepHandoverDeletes(); // ticked beside _PumpHandoverInjections (TerminalPage.AgentObserver.cpp); self-marshals to the UI thread
        // Agentmaster (PENDING_INPUT.md §10 — the restore RE-FILL): a REOPENED session whose record
        // carries a persisted unsent-draft MEMORY gets that draft TYPED BACK into its fresh claude's
        // input box once the tab actually starts — the /handover-standby channel verbatim
        // (Inject(BuildPromptFill) — a bracketed paste with NO submit CR — then VERIFY by reading the
        // box back via ReadPendingInputDraft, re-fill on an eaten paste, at most 2 attempts), so an
        // unsent message survives an app restart / close→resume as a REAL box draft instead of a
        // display-only memory that revalidation clears ~5s after the tab starts (claude never
        // restores its own input box). {sessionId -> the fill}. draftText is the FILL text — paste
        // placeholders already EXPANDED by the arm's off-thread cache resolve (claude re-collapses +
        // re-binds them at paste time); an unresolvable placeholder REFUSED the arm entirely (the §9
        // rule: re-typing a literal "[Pasted text #N]" label silently drops the content behind it on
        // submit). armedUnixMs (system clock, the resume-launch instant) is the HANDS-OFF baseline:
        // a prompt submitted at/after it means the user / the autorunner owns the session
        // (RestoredDraftSessionTakenOver — the resume twin of the standby latch, whose bare "!= 0"
        // test a resumed session's history would always trip). While an entry is armed,
        // the pending scan (_PendingScanStarted) HOLDS that session's clear debounce (the freshly resumed box is empty
        // until the pump fills it — those first empty reads must not erase the very memory being
        // delivered) and drives the dots from the memory. UI-thread-only state: the arm
        // (fire_and_forget off _LaunchClaudeSession) and the pump both land on the dispatcher.
        // Gated by AppSettings::restoreDraftOnResume (cog, default ON); OFF = the classic
        // display-only memory. Not restart-durable ITSELF — the registry memory is the durable copy,
        // and the next resume re-arms from it.
        // Agentmaster (PENDING_INPUT.md §11 — the FORK CARRY shares this pump): WHY an entry is armed.
        // The two origins differ in exactly three ways — the setting that gates them
        // (restoreDraftOnResume vs carryDraftOnFork), the unresolved-placeholder policy (a restore across
        // a restart is STRICT: the journal is gone, so an unresolved placeholder is most likely a real
        // paste; a fork is LIVE: an unresolved MID-LINE placeholder is a typed quote, kept as text), and
        // the fill shape (a restore types ONE paste — its historical, proven recipe; a fork types the
        // PIECEWISE plan so the new box reads like the source box). Everything else — the started wait,
        // the settle, the hands-off latch, the scan hold, the deadlines — is shared.
        // Agentmaster (HOOKS.md "Keep healing until it works", 2026-11-25 — the AUTOMATIC RESTART'S CARRY rides it too): a
        // third origin, the Resume lane's single strict fill with its own WAIT instead of the hands-off latch. The latch reads a
        // turn in flight (or any transcript activity after the arm) as "someone drives the session — hands off for good", and
        // the automatic restart ALWAYS starts a turn: the continuation it restarts the session for. So this lane waits while the
        // restart's outcome is watched (the pane shows the OLD screen, the old box with the draft, until the new claude draws —
        // a read then would take the old box for the user's own text and drop the carry) and while the session works
        // (Running, or an approval dialog), and types the draft back once the continued turn came to rest: an Error the series
        // restarts again included, so the next capture reads it from the live box again (the restart gate holds while an entry
        // is armed). It is not gated by restoreDraftOnResume (the user's "Always, safely"), and it never types again over a turn
        // that ran after its fill (PendingDraftRestore::ranAfterInject).
        enum class DraftFillOrigin : uint8_t
        {
            Resume, // §10: a reopened session's own persisted draft memory, typed back
            Fork, // §11: the SOURCE session's live/remembered draft, copied into a brand-new fork
            AutoRestart, // HOOKS.md "Keep healing until it works": the draft the automatic restart carried, typed back at rest
        };
        struct PendingDraftRestore
        {
            std::wstring draftText; // the fill (markers expanded); the registry memory keeps the rendered form. Fork: the whole expanded text (logs only — the fill is fillPastes)
            int64_t armedUnixMs{ 0 }; // system-clock arm instant — RestoredDraftSessionTakenOver's baseline
            int64_t startedSeenMs{ 0 }; // tick clock: first pump tick that saw SessionInfo.started (settle + started-deadline anchor)
            int64_t injectedAtMs{ 0 }; // tick clock: when the last fill was injected (0 == not yet; drives the verify window)
            int32_t fillAttempts{ 0 }; // fills injected so far (capped)
            DraftFillOrigin origin{ DraftFillOrigin::Resume }; // §11: which lane (gate / policy / fill shape — see the enum)
            std::wstring sourceId; // §11 Fork: the session the draft was copied FROM (diagnostic — every [draft-fork] line names it)
            std::vector<::Agentmaster::DraftFillPaste> fillPastes; // §11 Fork: the piecewise plan (BuildDraftFillPastes); empty == the Resume single fill of draftText
            bool deliveryInFlight{ false }; // §11 Fork: a _DeliverDraftFillPastes coroutine owns the box — the pump leaves the entry ENTIRELY alone until it hands it back
            // §11 Fork: how many LEADING pieces the last delivery SAW appear in the box. It separates the one
            // safe retry from the unsafe ones: an EMPTY box with 0 seen means claude ate the first paste
            // pre-raw-mode (re-type from piece 1 — the box is empty and the cursor at its start); an empty or
            // shortened box AFTER pieces were seen means the USER cleared/edited it — never re-type over that.
            size_t observedPieces{ 0 };
            // AutoRestart only: the session worked (Running, an approval dialog, a delivery or a draft swap owned the box) AFTER
            // the fill went in. An empty box at rest then means the turn took the text, or the user cleared it — never a fill
            // claude ate — so the lane gives up instead of typing the draft a second time (a duplicate in the box is the one
            // way a carried draft could be sent twice).
            bool ranAfterInject{ false };
        };
        std::unordered_map<std::wstring, PendingDraftRestore> _pendingDraftRestores;
        // Agentmaster (PENDING_INPUT.md §10 + §11): resolve `draft`'s paste placeholders (journal first, the
        // paste-cache only when needed — OFF-THREAD whenever a placeholder is present), then arm the pump's
        // entry on the dispatcher, or REFUSE (logged) so a literal placeholder label is never re-typed.
        //   sessionId — the session whose box is filled (the reopened session, or the NEW fork).
        //   draft     — the RENDERED draft (the memory, or the fork source's box).
        //   journal   — the paste journal that backs `draft` (the session's own, or the fork SOURCE's).
        //   origin    — Resume (strict, single fill) or Fork (live, piecewise; also SEEDS the fork's memory +
        //               journals its blocks into the fork so the dots show and a later copy/restore resolves), or
        //               AutoRestart (Resume's strict single fill, armed by the automatic restart after it put the
        //               draft back on the record; the pump waits for the continued turn's rest — see the enum).
        //   sourceId  — Fork: the source session id (logs); "" for Resume and AutoRestart.
        // Terminate-net: never throws (fire_and_forget); UI-thread state only touched on the dispatcher.
        winrt::fire_and_forget _ArmDraftRestore(std::wstring sessionId, std::wstring draft, std::vector<::Agentmaster::PasteJournalEntry> journal, DraftFillOrigin origin, std::wstring sourceId);
        // Agentmaster (PENDING_INPUT.md §11 — the FORK CARRY): what a fork copies from its source, captured
        // at FORK TIME (before the launch), so "the prompt in the box when I clicked Fork" is what arrives.
        struct ForkDraftCapture
        {
            std::wstring rendered; // the source's unsent draft AS RENDERED ("" == nothing to carry)
            bool fromLive{ false }; // true: read off the source's live box in THIS window; false: the observer's remembered draft (another window / dormant / closed source)
            std::vector<::Agentmaster::PasteJournalEntry> journal; // the SOURCE's paste journal — what its placeholders resolve against
        };
        // Snapshot a fork SOURCE's draft: the live box read (PickCurrentPromptText — live wins, else the
        // observer's remembered draft, which also covers a source hosted in another window or a closed
        // one's persisted memory) + a copy of its paste journal. Claude sources only (a Codex TUI has no
        // ❯ box); an unknown source / no draft / the setting OFF reads as nothing to carry. UI thread.
        //   sourceId — the session being forked.
        //   returns  — the capture ({} rendered == nothing to carry).
        //   throws   — nothing (the live read is wrapped; a failure reads as "no live draft").
        ForkDraftCapture _CaptureDraftForFork(const std::wstring& sourceId);
        // Hand a captured draft to the new fork: logs the intent and arms the Fork lane (_ArmDraftRestore).
        // A no-op for an empty capture / an empty fork id (the launch failed). UI thread.
        //   sourceId — the forked session (logs).
        //   forkId   — the NEW fork's session id (resolved from its tab).
        //   capture  — _CaptureDraftForFork's snapshot (moved in).
        //   throws   — nothing (arming is a terminate-netted fire_and_forget).
        void _CarryDraftIntoFork(const std::wstring& sourceId, const std::wstring& forkId, ForkDraftCapture capture);
        // Agentmaster (PENDING_INPUT.md §11): type a Fork entry's piecewise plan into its box, starting at
        // paste `fromIndex` — each piece a bracketed paste with NO submit CR, the next one sent only after
        // the box VISIBLY changed (claude's paste handler reads React props, so back-to-back pastes in one
        // input chunk could mint colliding paste ids). Owns the box for the duration exactly like the mail
        // clear: the §9 box-mutex (_draftSwapsInFlight), the delivery gate (kDeliveryGateFillTag — an
        // autorunner send declines instead of merging in), and a read-only lock (the user's keystrokes
        // can't interleave; handed back FIRST on every path). Hands the entry back to the pump with
        // injectedAtMs/fillAttempts stamped; the pump's verify phase judges the result. fire_and_forget
        // => the terminate-net wrapper; the Impl does the work (and unlocks on its own failure paths).
        winrt::fire_and_forget _DeliverDraftFillPastes(std::wstring sessionId, size_t fromIndex);
        winrt::Windows::Foundation::IAsyncAction _DeliverDraftFillPastesImpl(std::wstring sessionId, size_t fromIndex);
        // Agentmaster (PENDING_INPUT.md §2c — the paste journal's clipboard seam): which managed session's
        // control has this content id? The paste handler only knows the pasting ControlInteractivity's Id()
        // (== TermControl::ContentId()). Walks this window's _claudeTabs; "" for a shell tab / unknown id.
        // UI thread (reads controls).
        //   contentId — ControlInteractivity::Id() of the paste's sender.
        //   returns   — the session id, or "".
        //   throws    — nothing (a control torn down mid-walk reads as "no match").
        std::wstring _ClaudeSessionForContentId(uint64_t contentId);
        winrt::Windows::Foundation::IAsyncAction _PumpDraftRestoresImpl(); // Agentmaster (terminate-net): the body, awaited inside its try/catch (see _RunAgentLanesTick)
        winrt::fire_and_forget _PumpDraftRestores(); // ticked beside _PumpHandoverInjections (TerminalPage.AgentObserver.cpp); self-marshals to the UI thread
        winrt::fire_and_forget _RestoreClaudeSessions(); // Agentmaster: load persisted sessions as ARCHIVED (restorable) — does NOT auto-launch (Rule #6)
        void _RestoreWindowTabs(); // Agentmaster (M10 window-grouped restore): re-home THIS window's persisted tabs — resume each Claude session + replay each Other (shell) tab from its WindowRecord, in order. Only a claimed record (a reopened window) restores.
        // Agentmaster (PRESSURE_POINTS.md item 5, the SLICED restore): _RestoreWindowTabs makes only the focused tab (and the
        // shells' batch) at once; these make the window's other managed tabs a slice at a time, handing the one UI thread every
        // window shares back between slices, so input, painting and the other windows run through a restore that used to
        // freeze them all for ~70 s (12-03). The record keeps every tab not made yet (a Pending held ref), so a save, a close
        // or a quit mid-restore loses none of them.
        //   _StartRestoreSlices   - starts the slices (or, with nothing left to make, finishes the restore). noexcept.
        //   _RunRestoreSlices     - the slices: ~40 ms of tab making each, then a low-priority yield; stops when the window
        //                           closes (its final record keeps the rest) or the page is gone. Logs any exception.
        //   _RestoreOneManagedTab - makes one record entry's tab at `insertPosition` (the focused one selected, the others
        //                           in the background), or holds / lets go of its ref exactly as the unsliced restore did.
        //                           Returns the tab, or null when none was made. Throws what the launch throws.
        //   _FinishWindowRestore  - what the restore did at its end: the held refs published, the summary line, the restore
        //                           wake begun, the engine told the window is restored. noexcept.
        void _StartRestoreSlices(std::shared_ptr<RestoreSlices> slices) noexcept;
        safe_void_coroutine _RunRestoreSlices(std::shared_ptr<RestoreSlices> slices);
        TerminalApp::Tab _RestoreOneManagedTab(RestoreSlices& slices, size_t recordIndex, uint32_t insertPosition, bool background);
        void _FinishWindowRestore(RestoreSlices& slices) noexcept;
        // Agentmaster (the RESTORE WAKE — PERSISTENCE.md §14; RestoreWake.h is the pure half, TerminalPage.AgentWindowRecord.cpp
        // the glue): after a restore, start by themselves the restored tabs whose session was in the middle of something when
        // Agentmaster went down — once the tab every reopened window opens to has finished launching and the UI is idle.
        // _AnnounceRestoreWake — SetAgentmasterWindowId (at window creation, before any window lays out) enters this window
        //   in the process-wide barrier, so a window that finishes its restore first cannot wake its tabs while another
        //   window is still restoring. key = the Emperor-assigned record id. Never throws (a failure is logged; the window
        //   then joins at its restore instead).
        // _BeginRestoreWake — the end of _RestoreWindowTabs: join the barrier with the picked candidates (strip order) and
        //   the managed session the restore focused ("" = a shell / the Agent Manager page / none), then start the timer.
        //   Called even with no candidate: this window's focused tab still holds back the OTHER windows' wakes until it
        //   launched. Never throws; a failure leaves the barrier so no window waits on this one.
        // _TickRestoreWake — the timer: punctuality, the foreground gate (tells the barrier once), then the wake decision;
        //   in the WAKING phase it only drains the queue (_StepRestoreWakeQueue). Never throws; a failure ends the job (logged).
        // _ReadRestoreWakeForeground — what the window opens to right now, as the gate's facts: the restore-focused
        //   session's control while this window hosts it, else the current foreground (the Agent Manager page / no tab /
        //   no terminal read as "nothing to wait for"). Never throws: a failed read is logged and answers "nothing to wait
        //   for", so a broken read can delay no window.
        // _WakeRestoredBusyTabs — the barrier released this window: re-check every candidate (RestoreWakeWantsSession on the
        //   fresh record + hosted here), log who wakes and who is skipped and why, leave the barrier (the other windows no
        //   longer need this one), and enter the WAKING phase with the rest queued. Never throws.
        // _StepRestoreWakeQueue — one tick of the WAKING phase: skip the queued sessions that no longer want a wake (no slot
        //   spent), take a slot from the process-wide RestoreWakePacer (500 ms apart, at most 4 per 10 s across EVERY
        //   window) and wake ONE tab in place (_ActivateDormantSession, the "Activate Tab" path); log the total and end the
        //   job when the queue is empty. Never throws.
        // _EndRestoreWake — stop the timer, leave the barrier, drop the candidates and the queue; `why` non-empty is logged.
        //   UI thread (the timer). Never throws.
        // _LeaveRestoreWake — leave the barrier and forget the key (any thread: ~TerminalPage calls it from wherever the
        //   page dies); `why` non-empty is logged. Never throws — and `why` is a VIEW, so even building the argument (a
        //   literal at every call site, the destructor's included) cannot allocate and throw before the call.
        void _AnnounceRestoreWake(const std::wstring& key) noexcept;
        void _BeginRestoreWake(std::vector<std::wstring> candidates, const std::wstring& focusSessionId) noexcept;
        void _TickRestoreWake() noexcept;
        ::Agentmaster::RestoreWakeForeground _ReadRestoreWakeForeground() noexcept;
        void _WakeRestoredBusyTabs(::Agentmaster::RestoreWakeWakeReason reason) noexcept;
        void _StepRestoreWakeQueue(uint64_t nowTickMs) noexcept;
        void _EndRestoreWake(std::wstring_view why) noexcept;
        void _LeaveRestoreWake(std::wstring_view why) noexcept;
        void _AttachClaudeOverlay(const TerminalApp::Tab& tab, const std::wstring& sessionId); // Agentmaster: build + install the per-tab link badge (gated on AppSettings.showTabOverlay)
        // Agentmaster (PRESSURE_POINTS.md item 4, stage 2): makes the badge that the newly shown `tab`'s session was waiting
        // for (_deferredOverlays), now that the tab is on screen. Called by _ApplyAgentTabSelection for every selection; one
        // empty-map check when nothing waits, else one _ClaudeSessionForTab scan. UI thread. Never throws (logged, Rule #18).
        void _AttachDeferredOverlay(const TerminalApp::Tab& tab) noexcept;
        int _JumpToPromptInSession(const std::wstring& sessionId, const std::vector<std::wstring>& msgs, int index); // Agentmaster (SUMMARY_JUMP.md): center the session tab's view on the i-th prompt; returns the row or -1
        std::vector<int> _JumpEligibilityInSession(const std::wstring& sessionId, const std::vector<std::wstring>& msgs); // Agentmaster (SUMMARY_JUMP.md): a row per prompt (-1 == not on screen) for icon dimming
        winrt::Microsoft::Terminal::Control::TermControl _ControlForSession(const std::wstring& sessionId); // Agentmaster (SUMMARY_JUMP.md): the live control hosting a session's tab, or null
        std::wstring _ReadLiveDraftForSession(const std::wstring& sessionId); // Agentmaster (PENDING_INPUT.md §8): the session's UNSENT input-box draft read from its LIVE buffer for "Copy Current Prompt" — fully wrapped: not hosted here / dormant / torn down / threw all read as "" (the caller then falls back to the observer's SessionInfo::pendingInput); UI thread
        // Agentmaster (PENDING_INPUT.md §9 — the DRAFT SWAP). _AcceptPromptSubmission is the
        // SessionRegistry::PromptSubmitter this window registers next to its injector; it is called on
        // whatever thread wants to send (the scheduler worker, or another window's Manager), so it does
        // nothing but the thread-safe HasInjector accept test before handing off to the coroutine below.
        // Everything the swap needs — the live box read, the read-only window, the injections — is UI
        // thread + this window, hence the split.
        bool _AcceptPromptSubmission(const ::Agentmaster::PromptSubmission& submission);
        winrt::fire_and_forget _SubmitPromptWithDraftSwap(::Agentmaster::PromptSubmission submission); // terminate-net wrapper (an escaped exception in a fire_and_forget is std::terminate)
        winrt::Windows::Foundation::IAsyncAction _SubmitPromptWithDraftSwapImpl(::Agentmaster::PromptSubmission submission); // read draft -> lock input -> Ctrl+U until VERIFIED empty (else abort) -> send -> await pickup -> Ctrl+Y (paste fallback) -> unlock
        std::wstring _ReadDraftForSwap(const std::wstring& sessionId, const std::wstring& remembered); // one verified box read: the live buffer, re-read on a thin/empty result, with the observer's remembered draft as the payload fallback
        winrt::Windows::Foundation::IAsyncOperation<winrt::hstring> _RestoreDraftAfterSwap(std::wstring sessionId, std::wstring draft, bool allowPaste, bool viaStash); // put the draft back and VERIFY it against that ground truth: the TUI's own channel first (viaStash ? Ctrl+S un-stash, gated on a verified-EMPTY box since that key stashes otherwise : Ctrl+Y yank — both preserve a paste placeholder's binding), else clear + re-paste verbatim; returns what the box finally reads
        void _EndDraftSwap(const std::wstring& sessionId, bool restoreInteractive); // release the read-only window (only if WE took it) + drop the in-flight latch; UI thread, called on EVERY exit path
        // Agentmaster (DELIVERY.md §11 / DELIVERY_PLAN.md R4+R5 — VERIFIED PLACEMENT): one fresh
        // tri-state read of a session's input box (TermControl::ReadInputBoxProbe decoded —
        // {InputBoxState, draft text}), at a caller-chosen row window so a filled prompt taller than
        // the scan's 120 rows still reads back. Unknown + "" for a dormant/unhosted/throwing control.
        std::pair<int32_t, std::wstring> _ReadInputBoxProbeForSession(const std::wstring& sessionId, int32_t maxRows);
        // Agentmaster (PENDING_INPUT.md §9): the session input box's body height in VISUAL rows
        // (TermControl::ReadInputBoxBodyRows). > 1 means it still holds blank "" rows (leftover
        // newlines) the draft-clear ladders keep collapsing with Ctrl+U even after the draft text
        // reads empty (the detector trims trailing blanks). 0 for a dormant/unhosted/throwing control.
        int32_t _ReadInputBoxBodyRowsForSession(const std::wstring& sessionId);
        // The VERIFIED SEND core (R4): fill (bracketed paste, NO CR) -> settle -> read the box back ->
        // commit the lone CR only on a Verified/VerifiedCollapsed read. Eaten re-fills (<=2), Partial
        // clears-and-refills (it is OUR text), Foreign UNDOES the insertion (verified backspace
        // batches, budget == the folded prompt length so foreign text can never be eaten) + records
        // what remains as pendingInput and returns undelivered. Returns: 1 == delivered (CR fired);
        // 0 == not delivered, nothing irrevocable (caller rolls back); 2 == not delivered AND the
        // prompt was terminally FAILED here (verify strikes — caller must NOT roll back). Assumes the
        // caller holds the box (lock + _draftSwapsInFlight) and verified/knows it empty-ish.
        winrt::Windows::Foundation::IAsyncOperation<int32_t> _InjectPromptVerified(std::wstring sessionId, std::wstring sid8, std::wstring promptId, std::wstring text, std::wstring gateTag); // 0=roll back, 1=delivered, 2=Failed terminally (no rollback), 3=stale/ownership lost (no rollback — DELIVERY.md §12)
        // R4 verify-strike bookkeeping: promptId -> consecutive Foreign/unverifiable verdicts. Two
        // strikes mark the prompt Failed + pause the autorunner (a rollback would re-fire the same
        // doomed verify forever — the RC2 livelock shape, closed terminally + loudly instead).
        std::unordered_map<std::wstring, int32_t> _sendVerifyStrikes;
        // Agentmaster (DELIVERY_PLAN.md R8 — the VERIFIED PRESSER): the Enter-retry watchdog's lone
        // Enter routed through a LIVE box read at press time. Presses only into a verified-Empty box
        // or one holding the watched prompt; Foreign refreshes pendingInput, NoBox/MenuOpen refresh
        // pendingBoxState (an Enter into a menu SELECTS the highlighted option) — both refuse, logged.
        winrt::fire_and_forget _PressEnterForWatchedPrompt(std::wstring sessionId, std::wstring promptId, std::wstring promptText);
        // Sessions whose swap is running right now. Read by the lanes tick's pending scan, which SKIPS them: mid-swap
        // the box is deliberately empty, and letting the scan's clear debounce see that would erase the
        // very draft we are holding for the user. UI-thread-only state.
        std::unordered_map<std::wstring, bool> _draftSwapsInFlight; // sessionId -> "the control was ALREADY read-only before we took it" (so we never clear a read-only the user set)
        // Agentmaster (PENDING_INPUT.md §8d — the MAIL button's "move" mode): remove a session's unsent
        // input-box draft after it has been queued (the default mail click; Shift+Click keeps it). The
        // DRAFT SWAP's verified clear ladder + read-only lock STANDING ALONE — no send, no restore (the
        // draft is being intentionally removed, already safe in the queue). Shares _draftSwapsInFlight for
        // box mutual-exclusion with sends. Page-wired into the overlay (AgentTabOverlay::SetClearDraftHandler).
        winrt::fire_and_forget _ClearLiveDraftForSession(std::wstring sessionId); // terminate-net wrapper
        winrt::Windows::Foundation::IAsyncAction _ClearLiveDraftForSessionImpl(std::wstring sessionId); // resume-foreground -> resolve control -> decline if held -> lock -> DecideDraftClear until VERIFIED empty -> SetPendingInput("") -> unlock
        std::wstring _FocusedPromptNavSession(); // Agentmaster (alt+up/down): the focused tab's managed CLAUDE sessionId, or empty (=> the handler falls back to MoveFocus)
        winrt::fire_and_forget _ScrollAdjacentPrompt(std::wstring sessionId, bool up); // Agentmaster (alt+up/down): re-read the sent prompts (mtime-gated), then center the view on the nearest OFF-SCREEN sent prompt up/down (fresh resolve every press); boundary sound at the ends
        winrt::fire_and_forget _RefreshPromptNavCache(std::wstring sessionId); // Agentmaster (alt+up/down, SUMMARY_JUMP.md §7): the 30s focused refresh — re-read sent prompts (mtime-gated) into _promptNavCache + re-resolve the overlay's jump eligibility, WITHOUT navigating
        void _NavigateAdjacentPrompt(const std::wstring& sessionId, const std::vector<std::wstring>& prompts, bool up); // Agentmaster (alt+up/down): the UI-thread half of _ScrollAdjacentPrompt (resolve control + scroll, else sound)
        void _PlayPromptNavLimitSound(); // Agentmaster (alt+up/down): boundary feedback when there is no further off-screen prompt
        void _ToggleSummaryPanel(); // Agentmaster (TAB_OVERLAY.md): pencil button -> flip the GLOBAL AppSettings.showSummaryPanel (RMW settings.json) + apply live to every linked overlay in this window
        void _ToggleSummaryWrap(); // Agentmaster (TAB_OVERLAY.md): wrap-line toggle (panel times bar) -> flip the GLOBAL AppSettings.summaryPanelWrapNewlines (RMW settings.json) + apply live to every linked overlay in this window
        void _ToggleSummaryTruncate(); // Agentmaster (TAB_OVERLAY.md): truncate toggle (panel times bar) -> flip the GLOBAL AppSettings.summaryPanelTruncate (RMW settings.json) + apply live to every linked overlay in this window
        void _ToggleSummaryHistory(); // Agentmaster (the summary's conversation chain): ⏮ whole-conversation toggle (panel times bar) -> flip the GLOBAL AppSettings.summaryPanelShowHistory (RMW settings.json) + apply live to every linked overlay in this window and the side panel's
        void _SetTabActivityBadge(const TerminalApp::Tab& tab, const std::wstring& wtSession, const std::wstring& kind); // Agentmaster (OBSERVER.md §4/§11d): attach-or-update a registry-less "○ <kind> · unlinked" badge (pwsh / cmd / claude / codex) on a non-bound tab
        void _DropPendingOverlay(const std::wstring& wtSession); // Agentmaster: collapse + release this window's observe badge for a tab (bound / claude exited / tab gone)
        // Agentmaster (tab status dot): show/recolor (nullopt = hide) the tab-strip "[icon] ● <title>" dot via Tab.TabStatus();
        // dormant=true => the half-hollow "not started" variant; idempotent on unchanged color+presentation.
        // Accessibility (E2E_TESTING.md §6.3, 2026-10-23): the SAME call tells the tab who it hosts and in which state
        // (Tab::SetAgentAutomationSession: the TabViewItem's `am.tab.<key>` AutomationId and the first word of its
        // ItemStatus), so what UI Automation reads can never disagree with the dot. Every argument is explicit — no
        // default may silently clear the accessible facts.
        //   tab       - the tab; null is ignored.
        //   color     - the dot's color; nullopt hides the dot.
        //   dormant   - the session is live but its claude has not started (the half-hollow dot).
        //   sessionId - the session the tab hosts; "" for an observed-only tab or when the dot is cleared.
        //   stateWord - AgentStateWord(state) for a managed session, L"observed" for an observed tab, "" with no dot.
        // Never throws (CATCH_LOG — the dot is chrome).
        void _SetTabAgentDot(const TerminalApp::Tab& tab, const std::optional<winrt::Windows::UI::Color>& color, bool dormant, std::wstring_view sessionId, std::wstring_view stateWord);
        void _SetTabPending(const TerminalApp::Tab& tab, bool on, const std::optional<winrt::Windows::UI::Color>& dotsColor = std::nullopt); // Agentmaster (PENDING_INPUT.md): show/hide the unsent-draft "3 dots" pulse below a tab's status dot via Tab.TabStatus().AgentPendingVisible, painting them dotsColor (the contrast-picked pending color) when shown; idempotent (no-ops when visibility + color are unchanged); UI thread
        winrt::Windows::UI::Color _PendingDotsColorForTab(const TerminalApp::Tab& tab, const ::Agentmaster::SessionInfo& info, const ::Agentmaster::DirColorIndex* dirColors = nullptr); // Agentmaster (PENDING_INPUT.md): contrast-pick the "3 dots" color from the tab's CURRENT effective header background (selected/unselected aware) over the session's MODE-AWARE tab color (ResolveSessionColorHex — per-dir / individual / inferred); dirColors = the calling pass's one LoadDirColorIndex snapshot (a pass over many tabs MUST pass one — null re-reads dir-colors.json per call, UI_THREAD.md §19); UI thread
        void _SetTabCacheWarm(const TerminalApp::Tab& tab, bool on, const std::optional<winrt::Windows::UI::Color>& sparkColor = std::nullopt); // Agentmaster (SPARK CROWN): show/hide the cache-warm glow + rising embers around a tab's status dot via Tab.TabStatus().AgentCacheWarmVisible, painting them sparkColor when shown; idempotent; UI thread
        winrt::Windows::UI::Color _CacheWarmSparkColorForTab(const TerminalApp::Tab& tab, const ::Agentmaster::SessionInfo& info, const ::Agentmaster::DirColorIndex* dirColors = nullptr); // Agentmaster (SPARK CROWN): contrast-pick the ember/glow FIRE color from the tab's CURRENT effective header background (the _PendingDotsColorForTab recipe, CacheWarmSparkColorFor palette); dirColors = the calling pass's one LoadDirColorIndex snapshot (null = a per-call read); UI thread
        void _RefreshPendingDotsContrast(); // Agentmaster (PENDING_INPUT.md): re-pick the "3 dots" color for tabs currently showing a draft (no buffer read) so they re-contrast on a selected<->unselected shift; called from _OnTabSelectionChanged; UI thread
        void _UpdateTabAgentDot(const std::wstring& sessionId, ::Agentmaster::SessionState state, bool live, bool dormant); // Agentmaster (tab status dot): the registry-observer reaction — recolor (or hide, !live) the hosting tab's dot; dormant => the half-hollow "not started" variant; UI thread; no-op when this window doesn't host the session
        void _UpdateTabAgentToolTip(const TerminalApp::Tab& tab, const std::wstring& sessionId, bool swapWhileOpen = false, bool kickSummary = true); // Agentmaster (tab tooltip): build + host the rich session hover tooltip — a dark, summary-style card (● title · folder/branch header, state·age·why line, kind·model·perm line, then the session-end.js Summary box with NUMBERED messages + files, Cascadia Mono) — on a managed session's tab; clears it when the session is gone/archived; the card itself is the SHARED push (_PushSessionToolTipCard, key = the session id, the tab's resolved AgentTagsSpec as the tags, no room limit: the card gets the ToolTip's whole 364px content width inside its 384px MaxWidth); swapWhileOpen = the one-shot open-swap grant for the async summary-body arrival (Tab::SetAgentToolTip); kickSummary=false = host the header card WITHOUT kicking the off-thread transcript analyze (the arm/bind pre-hosts — the analyze belongs to a real hover, else a 60-tab restore would burst 60 whole-transcript parses); UI thread. LAZY: called on hover (_ArmTabAgentToolTipHover), bind, tag toggle, and the !live clear — never per tick.
        // Agentmaster (rich session tooltip): the SHARED body of every surface's card — the tab (_UpdateTabAgentToolTip)
        // and the side-panel card (_UpdateSidePanelCardToolTip): header strings, signature, height (80% of the window)
        // and width (flat 660, or the room beside the side panel) budgets, the closed-only push to `host`, the wheel-scroll
        // piece adoption under `surfaceKey`, and the throttled off-thread summary kick (registering `rehost` as a waiter of
        // the session's load). `s` must be LIVE (the caller handles gone/archived) and may be a lean copy (no queue/texts
        // read). Defined in TerminalPage.AgentObserver.cpp (beside the TU-local card builders); UI thread; throws what the
        // XAML build/push throws — every caller contains it.
        void _PushSessionToolTipCard(AgentSessionToolTipHost& host,
                                     const std::wstring& surfaceKey,
                                     const ::Agentmaster::SessionInfo& s,
                                     const std::wstring& tagsSpec,
                                     const std::vector<std::pair<std::wstring, winrt::Windows::UI::Color>>& tagChips,
                                     std::optional<double> roomWidth,
                                     bool swapWhileOpen,
                                     bool kickSummary,
                                     std::function<void()> rehost);
        // Agentmaster (SESSION_NOTES.md §4c): WHERE a rich session card goes — the three questions the shared card push asks
        // of its surface. A ToolTip host answers them for the tab and the "Sum" off side-panel card (_PushSessionToolTipCard
        // builds this from its AgentSessionToolTipHost); the side panel's note glyph answers them for its hover POPUP
        // (_UpdateNoteHoverCard), which is not a ToolTip — the "Sum" off ToolTip on a side-panel card never opened (SP-K2),
        // while the tag hover panel's Popup recipe opens on those very cards. Every function is required.
        struct _SessionCardSink
        {
            // Does the surface hold a card for this session right now? false makes the push rebuild even when the signature is
            // unchanged (a ToolTip detached by a recycle; a popup showing another session's card, or none).
            std::function<bool()> attached;
            // Is the surface showing its card right now? A push that is not the open-swap grant never rebuilds while it is
            // (invariant 3 of HANDOVER_tab-tooltip.md for a ToolTip; for the popup, the card under the reader stays put).
            std::function<bool()> open;
            // Host `card` (a fresh tree the push just built) with its signature; `swapWhileOpen` is the push's grant. Called on
            // the UI thread; may throw what a XAML write throws — the push's callers contain it.
            std::function<void(const winrt::Windows::UI::Xaml::UIElement& card, const winrt::hstring& sig, bool swapWhileOpen)> setContent;
        };
        // Agentmaster (SESSION_NOTES.md §4c): the SHARED card push behind _PushSessionToolTipCard, with the surface answered by
        // `sink` instead of a ToolTip host — the same strings, note block, signature, budgets, scroll-piece adoption and
        // summary kick, so the tab's card and the note glyph's card can never say different things. The parameters after
        // `sink` are _PushSessionToolTipCard's (see there). UI thread; throws what the XAML build or the sink throws — every
        // caller contains it.
        void _PushSessionCard(const _SessionCardSink& sink,
                              const std::wstring& surfaceKey,
                              const ::Agentmaster::SessionInfo& s,
                              const std::wstring& tagsSpec,
                              const std::vector<std::pair<std::wstring, winrt::Windows::UI::Color>>& tagChips,
                              std::optional<double> roomWidth,
                              bool swapWhileOpen,
                              bool kickSummary,
                              std::function<void()> rehost);
        void _ArmTabAgentToolTipHover(const TerminalApp::Tab& tab); // Agentmaster (LAZY tab tooltip — the CPU fix): wire (once, idempotent + cheap when already armed) the tab's PointerEntered -> build-now hook so the rich card is built only when a human is about to see it, replacing the old every-sweep rebuild of EVERY tab's card; the first arm also builds once so ToolTipService has a hosted tip before the first hover; resolves the tab's CURRENT session at hover time (re-home safe); UI thread
        // Agentmaster (tab tooltip): the summary-box BODY (RenderSessionSummaryBox text, \x1F-separated)
        // backing the rich hover tooltip, cached per session + rebuilt off-thread by _EnsureTabTooltipSummary
        // only when the transcript grows (mtime) — the AgentTabOverlay summary-panel caching pattern, so a
        // quiet tab costs one stat. _tabTooltipSig skips re-hosting an unchanged card; the in-flight set
        // collapses overlapping background loads for one session. (transient — never persisted.)
        struct _AgentTooltipSummary
        {
            std::wstring path;        // resolved transcript / Codex rollout path (cached so we don't re-glob)
            int64_t mtime{ 0 };       // transcript mtime when `body` was rendered (0 = not loaded yet)
            int64_t lastCheckMs{ 0 }; // last time we kicked a background freshness check (throttle)
            winrt::hstring body;      // RenderSessionSummaryBox(full=false) text, \x1F section sentinels
        };
        std::unordered_map<std::wstring, _AgentTooltipSummary> _tabTooltipSummary; // keyed by SESSION id — a tab and a side-panel card of one session share it
        std::unordered_set<std::wstring> _tabTooltipSummaryInFlight; // keyed by SESSION id — one background load per session
        std::unordered_map<std::wstring, std::wstring> _tabTooltipSig; // keyed by SURFACE key (the session id for a tab's card; SidePanelToolTipKey(id) for a side-panel card) — each surface hosts its own card
        // Agentmaster (rich session tooltip): the surfaces waiting for a session's in-flight summary load — session id ->
        // surface key -> that surface's re-host (it passes kickSummary=false). Registered by _PushSessionToolTipCard whenever
        // a check is due (a repeat ask of one surface replaces its entry); taken and run by _EnsureTabTooltipSummary's
        // arrival. Without it, hovering a session's side-panel card while its tab's load ran (or the reverse) left the
        // second surface header-only: the in-flight guard dropped its ask. The lambdas hold the page / tab weakly.
        std::unordered_map<std::wstring, std::unordered_map<std::wstring, std::function<void()>>> _tabTooltipSummaryWaiters;
        winrt::fire_and_forget _EnsureTabTooltipSummary(winrt::hstring sessionId, bool codex, winrt::hstring codexId, winrt::hstring forkParentId, winrt::hstring cwd); // Agentmaster (tab tooltip): off-thread resolve+stat+analyze the transcript (a fork with no messages yet: its fork source's, `forkParentId`, never cached as the path); on mtime growth render the Summary box + re-host every waiting surface (_tabTooltipSummaryWaiters); mtime-cached + in-flight-guarded. ⚠ Every re-host passes kickSummary=false — it must NEVER re-kick the analyze (an analyze outliving the 4s throttle would make every completion arm the next: the perpetual per-tab parse+rebuild loop that ground the release UI thread at ~80% of a core, 2026-08-29)
        // Agentmaster (tab tooltip — WHEEL SCROLL): a long conversation's Summary body is taller than the
        // card's height budget, so the body is a VIEWPORT the mouse wheel scrolls, with a slim overlay
        // scrollbar that is SHOWN whenever the body overflows (at a rest opacity) and lit fully while the wheel
        // turns, settling back to the rest look a couple of seconds after the last notch. The card itself stays inert
        // (HANDOVER_tab-tooltip.md invariant 6a: no ScrollViewer, ever — its DirectManipulation activation
        // inside a ToolTip popup is the proven 0xC000027B fail-fast); the wheel is read on the TAB HEADER
        // (Tab::EnsureAgentToolTipHoverHook) and on the open card's hit-testable ToolTip (Windows keeps it open
        // while the pointer rests on it — AgentSessionToolTipHost::_WireCardInput), and scrolling is nothing but
        // a RenderTransform shift. These are WEAK element refs (a strong one would pin every superseded
        // card — the card is rebuilt on every content change) plus the three leaf transforms we drive.
        struct _AgentTooltipScroll
        {
            winrt::weak_ref<winrt::Windows::UI::Xaml::FrameworkElement> viewport; // the clipping host (one screenful)
            winrt::weak_ref<winrt::Windows::UI::Xaml::FrameworkElement> content; // the FULL body (its ActualHeight is the extent)
            winrt::weak_ref<winrt::Windows::UI::Xaml::FrameworkElement> thumb; // the slim bar: shown at rest while the body overflows, lit while the wheel turns
            winrt::Windows::UI::Xaml::Media::TranslateTransform contentShift{ nullptr }; // scroll = shift the body up
            winrt::Windows::UI::Xaml::Media::ScaleTransform thumbScale{ nullptr }; // thumb LENGTH (visible share)
            winrt::Windows::UI::Xaml::Media::TranslateTransform thumbShift{ nullptr }; // thumb POSITION (scrolled fraction)
            double offset{ 0.0 }; // current scroll offset, px from the top of the body
        };
        std::unordered_map<std::wstring, _AgentTooltipScroll> _tabTooltipScroll; // keyed by SURFACE key (see _tabTooltipSig) — each surface's card has its own scroll pieces
        winrt::Windows::UI::Xaml::DispatcherTimer _tabTooltipScrollFadeTimer{ nullptr }; // ONE per window: only one tooltip is ever on screen
        std::wstring _tabTooltipScrollFadeSession; // whose bar the timer is currently holding/settling (a SURFACE key)
        bool _tabTooltipScrollFadeHolding{ false }; // phase 1 (hold after the last notch) vs phase 2 (step-down to the rest opacity)
        double _SyncTabTooltipScrollBar(const std::wstring& surfaceKey, std::optional<double> offset, double opacity); // Agentmaster (tab tooltip WHEEL SCROLL): apply offset (nullopt = keep current) + re-fit/paint the slim bar of the card under `surfaceKey`; returns the max scrollable offset (0 = the body fits); RENDER-only writes (it also runs from the viewport's SizeChanged, where a layout write would be the popup layout-cycle fail-fast); UI thread
        // Agentmaster (tab tooltip WHEEL SCROLL): where a notch for a tab's rich card arrived. It picks the log word
        // (src=item / row / item-tip) and decides the row belt's claim: only Item claims (_tooltipWheelClaimed), because
        // only the tab header's handler runs right BEFORE the belt in the same bubble, which consumes the claim at once.
        // A claim from the belt itself or from the card (whose notch never crosses the tab row) would outlive its notch
        // and make the belt skip the next one over the strip.
        enum class TabTooltipWheelFrom : uint8_t
        {
            Item, // the TabViewItem's own handler (the host's Owner source): the pointer is over the tab header
            Row, // the whole tab row's belt (_WireTabStripTooltipWheel): a notch over the strip that no tab's own handler took
            Card, // the open card itself (the host's Card source): the pointer moved from the tab onto its card
        };
        bool _ScrollTabAgentToolTip(const TerminalApp::Tab& tab, int wheelDelta, TabTooltipWheelFrom from); // Agentmaster (tab tooltip WHEEL SCROLL): a wheel notch for a tab whose rich card is OPEN — over its header, the tab row or the card itself — scrolls the body (_ScrollSessionToolTipBody, key = the tab's CURRENT session — re-home safe); false = nothing to scroll here, leave the notch to the tab strip; claims the notch for the row belt (_tooltipWheelClaimed) for `Item` only; UI thread; throws std::bad_alloc formatting the log line only (the callers' wheel handlers contain it)
        bool _ScrollSessionToolTipBody(const std::wstring& surfaceKey, const std::wstring& sessionId, int wheelDelta, const wchar_t* src); // Agentmaster (rich session tooltip WHEEL SCROLL): the shared scroll body — move the OPEN card under `surfaceKey` one notch, log one "[tooltip-wheel] <sid8> src=<src> …" line, arm the bar's fade; true = this card took the notch (it has something to scroll), false = leave the wheel to the owner's scroller; UI thread
        void _WireTabStripTooltipWheel(); // Agentmaster (tab tooltip WHEEL SCROLL): wire (once per window) the BELT — a handledEventsToo PointerWheelChanged on the whole tab ROW that scrolls whichever tab's card is open, so a notch swallowed inside MUX's tab-strip internals still lands; UI thread
        bool _tabStripWheelWired{ false }; // the belt is wired once (retried while TabRow() isn't up yet)
        bool _tooltipWheelClaimed{ false }; // set by _ScrollTabAgentToolTip for a notch from the tab header (TabTooltipWheelFrom::Item) only, consumed by the belt: the per-tab handler runs FIRST (deeper in the bubble), so this de-dupes one notch across the two handlers
        uint64_t _tooltipWheelLogTick{ 0 }; // throttle for the belt's one-line-per-gesture [tooltip-wheel] trace
        void _ResetTabAgentToolTipScroll(const std::wstring& surfaceKey); // Agentmaster (tab tooltip WHEEL SCROLL): a fresh hover starts at the top of the body of the card under `surfaceKey` (covers the unchanged-signature case, where the very same card element is re-shown) with its bar in the REST look — shown when the body overflows, hidden when it fits; UI thread
        void _ArmTabTooltipScrollBarFade(const std::wstring& surfaceKey); // Agentmaster (tab tooltip WHEEL SCROLL): (re)start the scrollbar's settle for the card under `surfaceKey` — every notch restarts the hold, so the bar stays lit while you scroll and only steps back down to its rest look (still shown) once you stop; UI thread
        void _OnTabTooltipScrollBarFadeTick(); // Agentmaster (tab tooltip WHEEL SCROLL): the two-phase settle tick (hold, then a short step-down from the lit bar to kTtScrollBarRestOpacity — it only ever lowers the bar, never shows one); UI thread; never throws (a XAML failure is logged and ends the settle)
        // Agentmaster (tab status-dot RED FLASH): a hosted session that goes from Running to a resting
        // state (Idle / WaitingForInput / NeedsApproval — NOT Done or Error) on an UNVISITED tab blinks a
        // RED RING around that tab's status dot (a separate ellipse behind the dot, peeking out around
        // its constant black stroke; blinking in lockstep across tabs on one shared composition clock —
        // UI_THREAD.md §10i) until you switch to it. _EvaluateAgentFlash detects the Running ->
        // {Idle/Waiting/NeedsApproval} edge per registry update; _Set/_Stop/_Start/_Ensure show or hide the
        // per-tab ring (the header blinks it) and drive the shared 600ms bookkeeping timer. UI thread only.
        void _EvaluateAgentFlash(const std::wstring& sessionId, const TerminalApp::Tab& tab, ::Agentmaster::SessionState newState, bool live); // detect the Running -> {Idle/WaitingForInput/NeedsApproval} edge + start/stop the flash (never the active/visited tab; not for ->Done/->Error); forgets state on !live so a later restore re-tracks fresh
        void _StartAgentFlash(const std::wstring& sessionId); // begin blinking this session's tab-dot red RING; its header joins the shared composition blink clock in-phase with any others (UI_THREAD.md §10i)
        void _StopAgentFlash(const std::wstring& sessionId); // stop flashing + hide the red ring; stops the shared timer when none remain
        void _VisitTabClearFlash(const TerminalApp::Tab& tab); // visiting (selecting) a tab marks it seen -> stop its red flash (from _OnTabSelectionChanged)
        void _RefreshFocusedTabSummary(const TerminalApp::Tab& tab); // Agentmaster (TAB_OVERLAY.md summary panel): on a tab switch, kick a cheap mtime-gated content re-read of that tab's summary panel so a focused "here-and-now lens" is current instead of up to ~5s stale (from _OnTabSelectionChanged; no-op for a non-session tab / panel off / unchanged transcript)
        void _SyncOverlayFocusToTab(const TerminalApp::Tab& tab); // Agentmaster (SUMMARY_JUMP.md §4, perf): on a tab switch, mirror the selection onto every linked overlay so ONLY the focused panel runs the expensive periodic jump-eligibility resolve (from _OnTabSelectionChanged; a Manager/shell/null tab focuses none). Agentmaster (UI_THREAD.md §20i item 6): it also gives each badge's summary panel its view — the selected tab's the window's (_WindowSummaryView), every other one Unseen (it sleeps)
        // Agentmaster (UI_THREAD.md §20i item 6, the owner's pick "A + incremental analysis"): the view a summary panel SHOWN in
        // this window has right now — Unseen while the window is minimized (or hidden to the notification area:
        // WindowVisibilityChanged(false)), Background while it is not the active window (WindowActivated(false)), else
        // Foreground. A panel's own place (its tab not selected, the side panel collapsed) is the caller's to add.
        // Returns the view. Never throws.
        ::Agentmaster::SummaryView _WindowSummaryView() const noexcept;
        // Agentmaster (UI_THREAD.md §20i item 6): re-tell the summary panels whose view follows the WINDOW — the side panel's
        // summary (_SidePanelSyncSummaryView) and the selected tab's badge (_WindowSummaryView; every other badge stays Unseen
        // through _SyncOverlayFocusToTab) — after the window was (de)activated, minimized or restored (WindowActivated,
        // WindowVisibilityChanged). Cheap: two change-gated calls. UI thread. Never throws (a failure is logged, Rule #18).
        void _SyncSummaryViews() noexcept;
        void _EnsureAgentFlashTimer(); // lazily create + (re)start the shared 600ms flash timer — bookkeeping only since UI_THREAD.md §10i (the blink is the headers' composition clock, which starts a fresh burst on its "on" half)
        void _StopAgentFlashTimer(); // stop the shared flash timer (no flashing tabs remain)
        void _OnAgentFlashTick(); // shared-timer tick: re-assert every flashing tab's ring as SHOWN (idempotent — no XAML change in the steady state), prune sessions whose tab went away, re-publish the unread census; it no longer blinks anything (UI_THREAD.md §10i)
        void _ApplyAgentFlashRingForSession(const std::wstring& sessionId); // show one flashing session's red ring; its header blinks it on the shared composition clock, so it joins the current phase at once
        void _SetTabFlashRing(const TerminalApp::Tab& tab, bool on); // show/hide a tab's flash RING (the ellipse behind the dot) via Tab.TabStatus().AgentFlashRingVisible, painting it with the shared _flashRingBrush when shown; `on` = the ring FLASHES (the header blinks it — UI_THREAD.md §10i), so it changes only when a flash starts or ends; the dot's own black stroke + fill stay constant
        winrt::Windows::UI::Color _FlashRingColorFromSettings() const; // Agentmaster: parse AppSettings::flashRingColor ("#AARRGGBB", alpha = opacity) -> Color, falling back to opaque red on a malformed value
        void _EnsureFlashRingBrush(); // Agentmaster: lazily build the per-window shared flash-ring brush (_flashRingBrush) from the current setting, on the first flash
        void _RefreshFlashRingBrush(); // Agentmaster: re-point the shared flash-ring brush at the (possibly changed) AppSettings::flashRingColor — mutates its Color in place so every tab sharing it updates live (cog Save / cross-window broadcast)
        void _RefreshOverlayOpacities(); // Agentmaster (TAB_OVERLAY.md): push the (possibly changed) AppSettings::tabOverlayRest/HoverOpacity to every per-tab overlay (linked + observe) so the badge/summary dim<->bright opacities update live (cog Save / cross-window broadcast)
        void _MarkSessionUnread(const std::wstring& sessionId); // Agentmaster (Mark Unread): force the red ring on this session's tab until VISITED — even if it is the focused tab (no active-tab skip); sticky vs automatic state changes; ALSO sets the engine manualUnread + promotes Idle/Done -> WaitingForInput (board state, every window)
        // Agentmaster (2026-11-14): the session menu's "Mark Unread" (a side panel card, a board card, a tree row — the user's
        // "Add to sidemenu right click menu context: … Mark Unread", every session menu by their pick). The ring, the visit
        // that clears it and the taskbar count are the HOSTING window's (_MarkSessionUnread keeps a per-window set and paints
        // that window's tab), so: this window's _MarkSessionUnread when it hosts the tab; else the engine's session-action
        // fan-out with "markunread" — the action Telegram's Mark Unread sends —, which only the host acts on
        // (_RemoteSessionAction); with no tab anywhere (a session closed since the menu opened) nothing is marked.
        //   sessionId - the session the menu was opened for; "" does nothing.
        // Never throws (logged; the mark is then lost and the item can be picked again).
        void _MarkSessionUnreadFromMenu(const std::wstring& sessionId) noexcept;
        void _ClearSessionUnread(const std::wstring& sessionId); // Agentmaster (Mark Unread): clear a manual unread mark + hide the ring if the automatic flash isn't also active (from _VisitTabClearFlash / archive); ALSO clears the engine manualUnread
        void _MarkSessionRead(const std::wstring& sessionId); // Agentmaster (Waiting-for-you "unread" model): stamp readUnixMs=now (quiet) so a past-timeout WaitingForInput card may decay to Idle; from _VisitTabClearFlash (a visit) + _EvaluateAgentFlash (the focused tab of the ACTIVE window) + _OnAgentWindowActivated
        void _PublishAgentUnreadSessions(); // Agentmaster (taskbar unread badge): hand this window's unread set (the union of _flashingSessions and _manualUnreadSessions) to the engine's census when it changed; called after every mutation of either set; UI thread
        void _ApplyTaskbarUnreadCount(); // Agentmaster (taskbar unread badge): re-read the census count, gate it by AppSettings::taskbarUnreadBadge, and raise TaskbarUnreadCountChanged if this window's number changed (the sink hop, engine init, the cog Save, the settings broadcast); UI thread
        void _ApplyTaskbarUnreadFrame(); // Agentmaster (taskbar preview frame, NOTIFICATIONS.md section 9): recompute THIS window's frame color from its own published unread set + AppSettings::taskbarUnreadThumbnailFrame + flashRingColor, and raise TaskbarUnreadFrameChanged if it changed (after every unread-set change, the cog Save, the settings broadcast); UI thread
        // Agentmaster (the GLOBAL PAUSE — DELIVERY.md §17): repaint everything THIS window shows of the
        // shared scheduler's CURRENT process-wide pause state — its "Pause / Resume Prompt Queue Runner"
        // toolbar button, and the mode button of every per-tab badge in _claudeOverlays, which reads
        // "<current> (Off globally)" while the pause is on (AgentTabOverlay::SetGlobalPauseShown). The
        // state is read fresh on every call instead of being carried by the caller, so two changes that
        // reach this window's UI thread out of order still end on the true state. Callers: the
        // global-pause observer's hop (engine init registers it) — a click in ANY window, this one
        // included, comes back through it. A no-op while the engine has no scheduler; a window with no
        // Manager page yet skips only the button (the page seeds it when it is wired,
        // _WireAgentManagerContent) and still repaints its badges. A badge attached LATER is not
        // reached by this call: _AttachClaudeOverlay seeds it.
        // Cost: one badge re-render per linked tab of this window, once per real pause change.
        // UI thread only (it touches XAML controls). Never throws: each button / badge is contained on
        // its own, a failure is logged through AgentLogCaughtException, and that one element keeps its
        // previous text.
        void _ApplyGlobalPauseShown() noexcept;
        // Agentmaster (AGENT_MANAGER.md "Keep Awake"): repaint everything THIS window shows of the app-wide Keep Awake hub — its
        // Agent Manager page's button (AgentManagerContent::SetKeepAwakeShown) and every Keep awake row of its ⋯ and ▾ menus
        // still alive (_keepAwakeMenuRows; dead references are dropped here). The hub's pair is RE-READ on every call, never
        // carried by the caller, so hops that reach this UI thread out of order still end on the true state. Callers: the hub
        // listener's hop (engine init), a menu row's own pick (so its row and button change in the same click), and the
        // content wiring's seed (_WireAgentManagerContent). Cost: a change-gated button repaint plus at most a couple of rows,
        // once per hub change — never per frame. UI thread only. Never throws: each target is contained on its own and logged
        // (AgentLogCaughtException); a failed one keeps its previous look until the next change.
        void _ApplyKeepAwakeShown() noexcept;
        // Agentmaster (AGENT_MANAGER.md "Keep Awake"; the user's picks of 2026-12-04: a SEGMENTED row, right above Sessions… in
        // both the side panel's ⋯ menu and the tab row's ▾ menu): build one Keep awake row — "Keep awake" with the mode's icon
        // (tinted green while the PC is held awake, amber while a mode asks but nothing is held), then three segment buttons,
        // Off · Always · While running, the current one filled like the Agent Manager button. A segment's click asks the hub and
        // repaints at once; the menu STAYS OPEN (the buttons mark their pointer events handled, and a click on the label is
        // swallowed too, so the item never invokes). The keyboard reaches the row as one menu item: ← / → step the segments
        // (KeepAwakeStepMode, the menu stays open), Enter closes the menu. The item draws through its own template — a
        // ContentPresenter of its Tag, which holds the row — because a MenuFlyout takes only MenuFlyoutItemBase items; the row
        // is registered in _keepAwakeMenuRows so a change made elsewhere repaints it while it shows.
        // ⚠ A fallback keeps the feature when the template cannot be loaded (XamlReader): a "Keep awake: <mode>" submenu of three
        // check items (the ⋯ menu's Card scope idiom), logged once per build of it.
        //   origin       - where the row is, for the hub's log line ("the side panel menu", "the tab row menu").
        //   automationId - the row's AutomationId (am.side.keepAwake / am.strip.menu.keepAwake); each segment gets
        //                  "<automationId>.<KeepAwakeModeToken>" (E2E_TESTING.md §6.3).
        //   tipDelay     - the row's tooltip delay: the ⋯ menu's 3 s (kSidePanelButtonTipDelay), or nullopt for the default.
        //   returns      - the item to append (the segmented MenuFlyoutItem, or the fallback MenuFlyoutSubItem).
        //   throws       - what creating XAML elements throws (hresult_error, bad_alloc); the menus' Opening handlers contain it.
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItemBase _MakeKeepAwakeMenuItem(std::wstring_view origin,
                                                                                      std::wstring_view automationId,
                                                                                      std::optional<std::chrono::milliseconds> tipDelay);
        // Agentmaster (AGENT_MANAGER.md "Keep Awake"): a pick from a menu row (a segment's click, ← / →, or the fallback submenu's
        // check items): asks the hub to set `mode` (which logs it, re-judges the hold at once and tells every window) and
        // repaints this window's surfaces in the same tick (_ApplyKeepAwakeShown), so the open row shows its pick before the
        // listener's hop arrives. Never throws (the hub contains its failures; the repaint logs its own).
        //   mode   - the picked mode.
        //   origin - the row's place, for the hub's log line.
        void _PickKeepAwakeFromMenu(::Agentmaster::KeepAwakeMode mode, std::wstring_view origin) noexcept;
        void _OnAgentWindowActivated(bool activated); // Agentmaster (taskbar unread badge): the window came to the foreground — its focused tab is now being LOOKED AT, so stamp it read and drop its automatic flash (the flash ring's "current tab of the ACTIVE window is visited" rule; a manual Mark Unread stays sticky); from TerminalPage::WindowActivated; UI thread
        void _MoveSessionTriageState(const std::wstring& sessionId); // Agentmaster (Waiting-for-you + Error triage): the tab context-menu's status-adaptive move — demote a WaitingForInput session to Idle ("Move to Idle/Done"), DISMISS an Error one the same way (records the errorDismissed ack so the scanner's level-derived Error can't bounce it back), or plainly promote an Idle/Done one to WaitingForInput ("Move to Waiting-for-you"); direction re-derived from the live registry state. EXPLICITLY separate from _MarkSessionUnread (no sticky manualUnread, no ring flash)
        void _EvaluateAgentNotification(const std::wstring& sessionId, const TerminalApp::Tab& tab, ::Agentmaster::SessionState newState, bool live); // Agentmaster (System notifications): detect the Running -> X edge per registry update on a HOSTED tab and raise the Windows toast per the Notifications settings (per-state switches, focused-tab skip); tracks the Running-entry time for the "after <duration>" clause; HOLDS an Idle/Waiting toast while the external-work signal is live (spurious-completion suppression — SessionScanner's ShouldHoldCompletionToast) and DROPS the hold on a Running re-entry; forgets state on !live like _EvaluateAgentFlash; UI thread
        void _FireAgentCompletionToast(const std::wstring& sessionId, const TerminalApp::Tab& tab, ::Agentmaster::SessionState state, int64_t runningSinceMs, int64_t heldForMs); // Agentmaster (System notifications): the FIRE half shared by the immediate edge and the sweep's deferred fire — per-state cog switch, focused-tab skip, the kNotifyDuplicateToastMs double-toast guard, title/body build, the [notify] log (+ "held Ns" when deferred), the toast itself; UI thread
        winrt::fire_and_forget _SweepAgentPendingToasts(); // Agentmaster (System notifications): liveness-ticked sweep of _agentToastHeld — DecideHeldToast per held session (DROP re-lit / FIRE with the current state / KEEP); the _RunAgentLanesTick marshal + terminate-net shape
        winrt::Windows::Foundation::IAsyncAction _SweepAgentPendingToastsImpl();
        // Agentmaster (NOTIFICATIONS.md §11, the CARD notification): what a Windows notification carries beyond its three lines.
        struct AgentToastExtras
        {
            std::wstring logoUri; // the animated status icon picture beside the title ("" = none): ms-appdata:///local/… packaged, file:///… otherwise
            bool suppressPopup{ false }; // post it SILENTLY, straight into the notification center (the card style: the card is the pop-up)
            std::wstring launch; // the click payload ("" = the session id: jump to the tab; "card:<id>" = bring the card back)
        };
        // Agentmaster (NOTIFICATIONS.md §11): a notification that passed every gate is COMPOSED here — its facts kept in
        // _agentNotifyPending under a new token, its AI summary asked for (when the cog's switch is on and the session is Claude),
        // its status icon picture drawn — and delivered by _DeliverAgentNotification once both are ready or kNotifySummaryWaitMs
        // passed. UI thread. Never throws (a failure is logged; the notification then goes out without what failed).
        void _ComposeAgentNotification(const std::wstring& sessionId, ::Agentmaster::SessionState state, std::wstring title, std::wstring body, std::wstring span, std::wstring prompt) noexcept;
        // Agentmaster (NOTIFICATIONS.md §11): the wait of one composed notification, OFF the UI thread: the picture is drawn on a
        // pool thread while the summary is written (none when iconSidePx is 0: the original Windows notification shows none),
        // the summary is awaited until the deadline, then _DeliverAgentNotification runs back on this window's UI thread (the
        // page held WEAKLY across the wait: a window closed meanwhile delivers nothing).
        winrt::fire_and_forget _AwaitAgentNotificationAsync(std::wstring sessionId, uint64_t token, std::optional<::Agentmaster::NotifySummaryRequest> summaryRequest, ::Agentmaster::StatusIconLook look, int iconSidePx, std::wstring iconFolder);
        // Agentmaster (NOTIFICATIONS.md §11): deliver a composed notification when it is still the session's newest and still due
        // (live, hosted here, not running again): DecideNotificationRoute picks Agentmaster's card + a silent Windows notification,
        // or Windows' own notification with its banner (the Windows style, Do not disturb, a full-screen app). UI thread; never throws.
        void _DeliverAgentNotification(const std::wstring& sessionId, uint64_t token, const std::wstring& summary, const std::wstring& iconPath) noexcept;
        // Agentmaster (NOTIFICATIONS.md §11): the card a notification shows — the session's side panel card facts plus the turn's
        // span, the model, the summary, the prompt, the reply / what it waits on / the error, and the queue. UI thread; throws only
        // std::bad_alloc / what a brush read throws (the caller contains it).
        AgentNotificationCardData _BuildAgentNotificationCard(const ::Agentmaster::SessionInfo& info, ::Agentmaster::SessionState state, const std::wstring& span, const std::wstring& prompt, const std::wstring& summary);
        // Agentmaster (NOTIFICATIONS.md §11): the card's gestures for this window: a click jumps to the tab (this window, else the
        // activate fan-out), a right click opens the tab's own menu on the card. Held weakly: a closed window's card does nothing.
        AgentNotificationCardHandlers _AgentNotificationCardHandlers();
        // Agentmaster (NOTIFICATIONS.md §11.5 "The card's right click"; the user's "Right click should be exactly like on a tab"
        // and "same menu context"): shows the session's TAB context menu on its notification card at `at`, as a COPY. The tab's
        // own MenuFlyout belongs to the tab's window for good (tools/xaml-menu-mirror-probe: "Cannot change XamlRoot when it is
        // already set"). The tab's menu is made ready first exactly as its right click makes it (_PrepareTabContextMenu), then
        // copied line by line into the card's window (AgentMirrorMenu), unconstrained (the menu is far taller than the card). A
        // pick runs once the copy has closed (_RunNotificationCardMenuPick), through the TAB'S OWN line.
        //   sessionId - the card's session.
        //   anchor    - the card's root (the copy shows in its window).
        //   at        - the right click's point in `anchor`.
        //   returns   - the copy shown, or null when this window hosts no tab of the session or the copy could not open
        //               (logged). UI thread.
        //   throws    - nothing.
        winrt::Windows::UI::Xaml::Controls::Primitives::FlyoutBase _ShowTabMenuOnNotificationCard(const std::wstring& sessionId, const winrt::Windows::UI::Xaml::UIElement& anchor, const winrt::Windows::Foundation::Point& at) noexcept;
        // Agentmaster (NOTIFICATIONS.md §11.5): run a line picked on a card's copy of the tab menu as the right click on the tab
        // would run it. The card closes (the user acted on the notification; its Windows notification stays in the
        // notification center until the session is read). The tab's window comes to the front with the tab revealed in the
        // strip, NOT selected, since a right click on a tab never selects it. So Rename, Set Note, Tags and Change tab color
        // open at the tab, and a dialog shows in its window. One tick later (Low, once the strip laid the tab out), the tab's
        // own line is invoked (AgentInvokeMenuItem), so its own handlers do the work. Logged: [nav] notify-card menu ...
        //   sessionId - the card's session.
        //   line      - the TAB menu's line that the copy's pick stands for; null = nothing runs.
        //   returns   - nothing. UI thread.
        //   throws    - nothing (a failure is logged, Rule #18).
        void _RunNotificationCardMenuPick(const std::wstring& sessionId, const winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem& line) noexcept;
        // Agentmaster (NOTIFICATIONS.md §11, the user's "Remove it" pick): the session was READ (its ring stopped, its tab was
        // visited, its window came back to it) — a waiting notification is dropped, its card closes, and, when `removeFromCenter`,
        // its Windows notification leaves the notification center. Cheap for a session with nothing posted. UI thread; never throws.
        void _ForgetAgentNotification(const std::wstring& sessionId, bool removeFromCenter) noexcept;
        // Agentmaster (NOTIFICATIONS.md §11, "Clicking on a notification brings it back to the screen like new notification"): a
        // click on a session's SILENT notification in the notification center shows its card again with a fresh clock — the last
        // card it showed, else one built now from the registry (no summary). UI thread; never throws.
        void _ShowAgentNotificationCardAgain(const std::wstring& sessionId) noexcept;
        void _ShowAgentSessionToast(const std::wstring& sessionId, const std::wstring& title, const std::wstring& body, const std::wstring& detail, bool silent, const AgentToastExtras& extras = {}); // Agentmaster (System notifications): raise one Windows toast — (NOTIFICATIONS.md §11: `extras` adds the animated status icon picture, a silent post straight into the notification center, and the click payload) — line 1 = the session title, line 2 = the completion body, line 3 = `detail` (the quoted just-finished prompt; EMPTY omits the line entirely, giving the historical two-line toast); tagged per session (a newer toast replaces the older); clicking it while the app is alive brings the hosting window to the FRONT (restore + foreground) and jumps to the session's tab (local or via the activate fan-out). Best-effort: an unpackaged build (no AUMID) logs once and no-ops
        void _SetTabSelectionPill(const TerminalApp::Tab& tab, bool on); // Agentmaster (Linked Lenses): show/hide the "selected/active" accent pill behind a tab's header via Tab.TabStatus(); UI thread
        void _SetTabAgentFavorite(const TerminalApp::Tab& tab, bool on); // Agentmaster (FAVORITES.md §5a): show/hide the FAVORITE marker (CROWN or STAR per AppSettings::favoriteIcon) over a tab's status dot via Tab.TabStatus(); the two markers are mutually exclusive; UI thread, idempotent
        void _RefreshTabFavoriteCrown(const std::wstring& sessionId); // Agentmaster (FAVORITES.md): re-read IsSessionFavorite(sid) and (re)assert the marker on this window's hosting tab; no-op when this window doesn't host the session. Called at bind/launch + on toggle (same-window instant; cross-window catches up on next bind)
        void _RefreshAllFavoriteIcons(); // Agentmaster (FAVORITES.md §5a): re-assert the favorite marker on every hosted tab — used when the GLOBAL favoriteIcon (Crown<->Star) changes (cog Save / cross-window broadcast) so the glyph switches live
        // Agentmaster (bookmark tags): the tab-header BOOKMARK badges + the "Tags" panel (opened from
        // the WT tab context menu, a Sessions-page row menu, or a Triage-Board card / Explorer-tree row
        // menu). Tags are the durable SessionStore "tags" key (like the favorite star — same-window
        // instant, cross-window catches up on next bind); each tag's COLOR is the profile-level
        // tag-colors.json entry the panel's picker writes (name-hash fallback). The panel is an
        // islands-safe raw Popup the page owns (a Flyout-hosted TextBox gets no keypresses — the
        // documented text-input trap), parented into Root() and anchored under the invoking element.
        void _SetTabAgentTags(const TerminalApp::Tab& tab, const std::vector<std::wstring>& tags); // low-level: resolve each tag's color (user-picked tag-colors.json > name-hash) + write TabStatus.AgentTagsSpec as "name\t#AARRGGBB" lines (idempotent); UI thread
        void _RefreshTabTags(const std::wstring& sessionId); // re-read GetSessionTags(sid) and (re)assert the badges + the tooltip's tag row on this window's hosting tab; map-miss no-op. Called at bind/launch + on toggle
        void _RefreshAllTabTags(); // re-assert badges on EVERY hosted tab — the recolor fan-out (an explicit swatch pick recoloring an existing tag repaints each hosted carrier)
        void _RefreshManagerBoardTags(); // tell THIS window's Manager content that a tag changed (AgentManagerContent::NoteTagsChanged) — a tag edit never touches the registry (no notify), so the Triage-Board cards' ribbons would otherwise stale until the next unrelated event. While the Manager page is hidden this only marks its lens dirty; while shown it rebuilds the board alone (since 2026-10-10; it was a full board + tree + plan rebuild)
        void _OpenTagEditorForTab(const TerminalApp::Tab& tab); // context-menu "Tags" (WT tab menu): open the panel for this tab's session, anchored under its TabViewItem
        void _OpenTagEditorForElement(const std::wstring& sessionId, const winrt::Windows::UI::Xaml::FrameworkElement& anchor); // the Sessions-row / Triage-Board-card / Explorer-tree-row "Tags" items: open for ANY session id, anchored under the clicked element
        void _OpenTagEditorAt(const std::wstring& sessionId, double x, double y); // the shared open: place + show at root-relative (x, y), deferred past the invoking flyout's close (its refocus must not fight the name box); re-randomizes the color pre-pick
        void _EnsureTagEditorPopup(); // lazily build the panel ONCE (card + [name box | +] row + color-picker swatches + hint + tag list) and parent it into Root(); wires Esc / Enter / outside-press dismissal

        // ==================================================================================================================
        // Agentmaster (SESSION_NOTES.md): the SESSION NOTE — plain text the user writes about a session (the SessionStore
        // `note` + `noteAtUnixMs` keys). Set from "Set Note… (F3)" (the tab menu, the session menu) or F3; shown under the
        // title of the session's rich hover card (the tab's, and the side panel note glyph's), marked by a glyph after the
        // tab's title and in the side-panel card's band. Defined in TerminalPage.AgentNotes.cpp.
        // ==================================================================================================================

        // Open the note editor for THIS tab's managed session, anchored under its TabViewItem (the tab menu's item; F3).
        //   tab - the tab; a tab hosting no managed session opens nothing.
        // Returns whether an editor was asked to open (false = no managed session here — F3 then passes the key through).
        // UI thread only. Throws what Dispatcher().RunAsync throws (a closing window); the placement read is contained.
        bool _OpenNoteEditorForTab(const TerminalApp::Tab& tab);
        // Open the note editor for ANY session id, anchored just under `anchor` (the session menu of a side-panel card, a board
        // card or a tree row; the tree row's F3). The anchor may have been recycled since the click: a failed transform keeps
        // the default spot. UI thread only. Throws what Dispatcher().RunAsync throws.
        //   sessionId - the session the note belongs to ("" opens nothing).
        //   anchor    - the element to open under; null = the window's top-left default spot.
        void _OpenNoteEditorForElement(const std::wstring& sessionId, const winrt::Windows::UI::Xaml::FrameworkElement& anchor);
        // The shared open: place the card at root-relative (x, y), fill its box with the session's note and show it — one
        // dispatcher tick later (the invoking menu's close returns the focus first), its box focused a tick after that (the
        // Tags panel's recipe). An editor already open for ANOTHER session is saved and replaced. UI thread only.
        //   sessionId - the session ("" does nothing).
        //   x, y      - the anchor, root-relative; the card is kept inside the window.
        // Throws what Dispatcher().RunAsync throws; the ticks' own work is contained and logged (Rule #18).
        void _OpenNoteEditorAt(const std::wstring& sessionId, double x, double y);
        // Build the editor card ONCE and parent its Popup into Root(): the header, the multi-line box (Enter = a line,
        // Ctrl+Enter = save, Esc = cancel, both on the key-UP), the hint + count line, Remove note / Cancel / Save, and the
        // Root() outside-press hook (a press outside SAVES, like a tab rename's click-away). UI thread only.
        // Throws what XAML object creation throws (winrt::hresult_error) — its one caller (the open tick) contains it.
        void _EnsureNoteEditorPopup();
        // Close the editor. `save` = commit the box first when its text differs from what the editor opened with (the
        // click-away, Ctrl+Enter, Save, a tab switch); false = drop the edit (Esc, Cancel). The keyboard goes back when the
        // card held it (TCM-K2: _ReturnKeyboardAfterPanel). Idempotent. UI thread only. Never throws (each step is
        // contained and logged; a failed save is reported in hooks.log and the card still closes).
        //   save   - commit a changed text before closing.
        //   reason - why it closes, for the one [note] line in hooks.log ("esc", "click outside", "tab switch", …).
        void _CloseNoteEditorPopup(bool save, std::wstring_view reason) noexcept;
        // Write a session's note (SetSessionNote, stamped now; a blank text removes it) and bring THIS window's surfaces up
        // to date at once: the hosting tab's marker, the side-panel card's glyph, an open note hover card. Other windows
        // follow through the notes epoch within a tick. UI thread only.
        //   sessionId - the session.
        //   text      - the note as typed (normalized by the store).
        //   returns   - true when the store write succeeded (or changed nothing); false when the record could not be read or
        //               written — nothing then changed, and hooks.log says why.
        // Never throws (the write and the fan-out are contained and logged).
        bool _SaveSessionNote(const std::wstring& sessionId, const std::wstring& text) noexcept;
        // SESSION_NOTES.md §5 (the user's request of 2026-11-19: "When user forks (anywhere) a session, copy the note to the forked
        // session but prepend it with 'a fork of <8 char sessid>'"): give a NEW fork its source's note under "a fork of <source8>"
        // (CarryNoteIntoFork: only when the source has a note and the fork none), then repaint THIS window's surfaces a tick later
        // like a save (the fork's tab marker, the side panel's cards, an open hover card). Called by every Agentmaster fork right
        // after its tab opened: _ForkManagedSessionById (Claude and Codex), _ForkSessionFromDisk (the Sessions page, the launch box,
        // Telegram, the AI search) and _AdoptExternalClaude's fork; Claude Code's /branch is carried by the registry
        // (SessionRegistry::OnHookEvent). UI thread.
        //   sourceId - the session forked from.
        //   forkedId - the new fork's id ("" = no tab opened: nothing to do).
        // Never throws (the store read and write and the repaint are contained and logged).
        void _CarryNoteIntoFork(const std::wstring& sourceId, const std::wstring& forkedId) noexcept;
        // The editor's count line: "n / <kMaxSessionNoteLength>" from the box's current text (and dimmed far from the cap). UI thread; never
        // throws (a failed write is logged).
        void _UpdateNoteEditorCount() noexcept;
        // Low-level: show / hide a tab's NOTE marker (TabStatus.AgentNoteVisible — the header's glyph is x:Load-bound to it).
        // Idempotent (the observable no-ops when unchanged). UI thread; never throws (CATCH_LOG — the marker is chrome).
        void _SetTabAgentNote(const TerminalApp::Tab& tab, bool hasNote) noexcept;
        // Re-read the session's note (one record-cache read) and (re)assert the marker on the tab THIS window hosts for it; a
        // session hosted elsewhere is a map-miss no-op. Called where a managed tab is set up (launch, bind, adopt, re-home)
        // and after an edit in this window. UI thread; never throws (logged).
        void _RefreshTabNote(const std::wstring& sessionId) noexcept;
        // The cross-window belt for the tab markers, run by the liveness sweep (~2.5 s): when the process-wide notes epoch
        // moved since this window last applied it (a note edited in another window or on another surface) and the session
        // store is WARM, ONE whole-store read (a directory listing through the scan cache) re-asserts every hosted tab's
        // marker. One atomic load per tick while nothing changed; a cold store waits for the start-up warm-up (each tab
        // already read its own note at bind). UI thread; never throws (logged).
        void _RefreshAllTabNotesIfChanged() noexcept;
        // The notes epoch this window's tab markers were last applied at (UINT64_MAX = never: the first sweep applies once).
        uint64_t _tabNotesEpoch{ UINT64_MAX };
        // Agentmaster (launch-model picker -> "Specify..."): the type-any-model-id prompt, hosted in a
        // Root()-parented Popup (a ContentDialog text box gets no keypresses under XAML Islands). The
        // CARD comes from the shared AgentBuildSpecifyModelCard, so this and the Manager's prompt are
        // the same control. Serves the "Specify…" button of the MODEL row in the new-session card and in
        // the fork dialog (AI_TITLES.md §14). `onPicked` fires ONLY on commit; cancel picks nothing.
        //   onPicked - receives the committed, trimmed model id (never ""), on the UI thread.
        //   seed     - the id the box opens with; "" (every caller today) = the model last committed in
        //              this prompt in ANY window (model-list.json's "last" key), or an empty box if none.
        // Returns at once; the prompt opens on a later dispatcher tick, where a failure to build or show
        // it is logged ([exc] in hooks.log) and nothing opens.
        // Throws winrt::hresult_error when the window's dispatcher refuses the work (a closing window),
        // and std::bad_alloc.
        void _PromptForModel(std::function<void(winrt::hstring)> onPicked, const std::wstring& seed = {});
        // Close the "Specify a model" prompt (commit, Cancel, Escape, a backdrop press) and release its card. When the
        // prompt held the keyboard, give it back (TCM-K2): to _specifyModelReturnFocus, else to the current tab
        // (_ReturnKeyboardAfterPanel). A commit runs this BEFORE its launch, so a launch that opens its tab in front
        // takes the keyboard after it. Idempotent (a closed prompt moves no focus). UI thread only.
        // Throws what Popup::IsOpen / Child throw (winrt::hresult_error), as before; the focus step never throws.
        void _HideSpecifyModel();
        // Agentmaster (TCM-K2): give the keyboard back after a Root()-parented panel that held it closed (the Tags
        // panel, the "Specify a model" prompt). The panel's own close removed the focused element, and the focus
        // manager has moved the focus to whatever it found next (AgentPanelFocus.h, fact 3), so this puts it where it
        // was before the panel opened. Call it only when AgentPanelHoldsKeyboard said yes BEFORE the close: else a
        // press or a tab switch already gave the focus a new home, and this would take it away.
        //   target    - the Control that held the keyboard when the panel opened (AgentCaptureFocusReturn); when it is
        //               empty, gone, or cannot take the focus (it left the tree), the current tab gets the keyboard
        //               instead (_FocusCurrentTab(true): its terminal, or the Agent Manager page while that is up).
        //   panelName - what closed, for the one [focus] line this writes to hooks.log.
        // Synchronous on purpose: after an Escape key-up the next key must already find the terminal, and inside a
        // press handler the focus must be set before the press's own work (a menu that the press opens takes the
        // keyboard after this, a tab switch moves it to the new tab after this). UI thread only.
        // Exceptions: none (a failure is logged, and the keyboard stays where the focus manager put it).
        void _ReturnKeyboardAfterPanel(const winrt::weak_ref<winrt::Windows::UI::Xaml::Controls::Control>& target, std::wstring_view panelName) noexcept;
        std::function<void(std::function<void(winrt::hstring)>)> _ModelSpecifyOpener(); // ONE opener, shared by the launch dialogs' "Specify…" pills (AgentLaunchRows.h) and the "+" card's Launch hover menu
        // Agentmaster (PRESETS, HARNESSES.md §8.2) — the "Add presets…" pill and menu item, shown only while the user has no
        // preset at all (::Agentmaster::ShouldOfferAddPresets, the one shared question).
        // Show where presets are added: a buttons-only dialog through the window's dialog presenter, tagged
        // agentmaster-dark, with one OK button (the user's request) and the text AddPresetsHelpText(false) — which
        // starts with "open the Agent Manager (Home)", because every surface this page serves is outside it. Deduped by
        // _addPresetsHelpShowing (re-armed when the dialog closes, and in the catch). Never throws: the body is
        // contained, since an escape from a fire_and_forget would terminate the app.
        winrt::fire_and_forget _PromptAddPresets();
        // Agentmaster (PENDING_INPUT.md §8f): the mail button's question before it queues a draft that holds a paste label
        // with no text behind it: "Queue it without the paste?" [Queue it anyway] [Cancel], Cancel the default. ⚠ Without the
        // question such a message went into the queue as its label and out of the input box, and the user's text was gone.
        //   sessionId   — whose draft it is (the [nav] line).
        //   placeholder — the label, as the input box shows it.
        //   queueAnyway — run on the UI thread when the user says so; any other answer runs nothing, and neither does a
        //                 question that another dialog of the app replaced (the presenter then answers None).
        // UI thread. One question at a time per window (_queueWithoutPasteAsking). Never throws: the body is contained.
        winrt::fire_and_forget _AskQueueWithoutPaste(std::wstring sessionId, std::wstring placeholder, std::function<void()> queueAnyway);
        void _RebuildTagEditorList(); // re-list the GLOBAL tag universe (CollectGlobalTags over sessions ∪ the tags.json registry — max session activity desc, 0-carrier known tags last) with this session's on/off state per row, a right-aligned ✕ delete on 0-carrier rows, + the "K of N tags" footer. Since 2026-10-10: one cached store scan + one lean registry read; while the store is COLD it shows "Loading tags…" instead and the read runs on a pool thread (_WarmTagStoreThenRefresh) — it never opens the store's files on the UI thread
        void _CommitTagEditorAdd(); // the "+" button / Enter: normalize the typed name; an existing tag just applies to this session, a NEW name is cap-gated (AppSettings::maxTags) + takes the picker's color (an explicit pick also recolors an existing tag); re-randomizes the pick after a successful add
        void _UpdateTagEditorAddState(); // TextChanged: show the "+" only when the box holds a usable name; disable + hint when a NEW name would exceed the cap
        void _SelectTagEditorColor(const std::wstring& hex, bool userPicked); // ring the matching swatch + paint the "+" with the pick; userPicked marks an EXPLICIT choice (the only kind allowed to recolor an existing tag)
        void _RandomizeTagEditorColor(); // roll a fresh random (non-explicit) pre-pick — on every panel open and after every added tag; always moves off the current pick
        void _ToggleSessionTag(const std::wstring& sessionId, const std::wstring& tag); // add/remove one tag on a session (SessionStore) + refresh its tab badges + re-render the panel list; an untag first registers the tag (tags.json) so losing its last carrier can't vanish it
        void _RemoveGlobalTag(const std::wstring& tag); // the tag-list row's ✕ (0-carrier rows only): explicitly delete the tag from the durable registry — the ONE tag-removal path (a carried tag stays alive via the derived union; the color entry is kept)
        void _CloseTagEditorPopup(); // dismiss the panel (the Escape key-UP / outside press / tab switch). It first ends the panel's tooltips: an open one closes, and one that still waits out its 3 s rest (kTagPanelTipDelay) is cancelled, so it cannot open on the next open of the panel. When the panel held the keyboard it gives it back (TCM-K2: _ReturnKeyboardAfterPanel to _tagEditorReturnFocus, else the current tab). Idempotent; the tooltip and focus steps never throw
        winrt::Windows::UI::Xaml::Controls::Primitives::Popup _specifyModelPopup{ nullptr }; // the "Specify a model..." prompt — built once, parented into Root(); its CHILD is rebuilt per open (fresh MRU + this invocation's callback)
        // Agentmaster (TCM-K2): the Control that held the keyboard when the "Specify a model" prompt opened (captured
        // right before the prompt focuses its box, AgentCaptureFocusReturn), where _HideSpecifyModel gives the keyboard
        // back. Empty = the current tab gets it (the prompt came from a tab's menu, or nothing usable held the focus).
        // Weak: the target may be closed or rebuilt while the prompt is up. Cleared by every close.
        winrt::weak_ref<winrt::Windows::UI::Xaml::Controls::Control> _specifyModelReturnFocus;
        winrt::Windows::UI::Xaml::Controls::Primitives::Popup _tagEditorPopup{ nullptr }; // the Tags panel (bookmark tags) — built once, parented into Root()
        winrt::Windows::UI::Xaml::Controls::Border _tagEditorCard{ nullptr }; // the panel card (the outside-press dismissal's inside/outside boundary, and the root below which _CloseTagEditorPopup ends the panel's tooltips)
        winrt::Windows::UI::Xaml::Controls::TextBox _tagEditorBox{ nullptr }; // row 1: the focusable "name the tag" box
        winrt::Windows::UI::Xaml::Controls::Button _tagEditorAddBtn{ nullptr }; // row 1: the "+" beside the box — appears once text is typed; wears the picked color as its background
        winrt::Windows::UI::Xaml::Controls::StackPanel _tagEditorSwatchRow{ nullptr }; // row 2: the color-picker swatches (one per kTagPalette color; the pick ringed white)
        std::wstring _tagEditorPickedHex; // the picker's current "#AARRGGBB" (random pre-pick or an explicit swatch tap)
        bool _tagEditorUserPicked{ false }; // true only after an explicit swatch tap this open — gates the existing-tag recolor
        winrt::Windows::UI::Xaml::Controls::TextBlock _tagEditorHint{ nullptr }; // the cap message ("Tag limit reached (N)"), collapsed until relevant
        winrt::Windows::UI::Xaml::Controls::StackPanel _tagEditorList{ nullptr }; // the tag rows (sorted by max session activity desc)
        winrt::Windows::UI::Xaml::Controls::TextBlock _tagEditorCount{ nullptr }; // the dim "K of N tags" footer
        std::wstring _tagEditorSessionId; // the session the open panel edits
        bool _tagEditorOutsideHooked{ false }; // the Root() outside-press dismissal handler is registered (once)
        // Agentmaster (TCM-K2): the Control that held the keyboard when the Tags panel opened (captured right before the
        // panel focuses its name box, AgentCaptureFocusReturn), where _CloseTagEditorPopup gives the keyboard back when
        // the panel held it. Empty = the current tab gets it: the panel came from a TAB's menu (GH#5750's rule — after
        // a tab menu the keyboard belongs to the terminal), or nothing usable held the focus. Weak: a board card can be
        // rebuilt, a Sessions row re-rendered, while the panel is up. Kept across an open while open; cleared by every close.
        winrt::weak_ref<winrt::Windows::UI::Xaml::Controls::Control> _tagEditorReturnFocus;
        // Agentmaster (TCM-K2): an Escape key went DOWN inside the open panel, so its key-UP closes the panel. Closing on
        // the key-down handed the rest of the keystroke to whatever got the keyboard next, and once the keyboard goes back
        // to the terminal that is claude (an ESC interrupts a running turn). Set by the card's key-down hook, consumed by
        // its key-up hook, disarmed by any other key-down and by every open and close, so a key-up whose key-down
        // happened elsewhere (before the panel opened) never closes it.
        bool _tagEditorEscArmed{ false };
        std::vector<::Agentmaster::GlobalTagInfo> _tagEditorUniverse; // the global tag universe CACHED at open/toggle — the per-keystroke cap check must not re-scan the session-store dir
        // Agentmaster (tags perf, 2026-10-10): is _tagEditorUniverse the REAL universe? False while the
        // panel shows "Loading tags…" — the session store was cold when the list was last built, so it
        // is being read on a pool thread (_WarmTagStoreThenRefresh) — and the universe above is empty
        // only because it is unknown. While false the "+" stays hidden and Enter adds nothing
        // (_UpdateTagEditorAddState, _CommitTagEditorAdd): an add against an unknown universe would take
        // every name for new, so it would recolor an existing tag with the random pre-pick and could
        // pass the tag limit. Set by _RebuildTagEditorList on every build of the list.
        bool _tagEditorUniverseReady{ false };
        // Agentmaster (tags perf, 2026-10-10): the COLD-STORE load. A whole read of the session store
        // opens every record file the first time a process makes it (2,181 files on the release
        // profile). The Tags panel made that read on the UI thread at its first open — the freeze the
        // user reported, more than 5 s — and the tag hover panel at the first hover of a
        // ribbon. Both now ask ::Agentmaster::SessionStoreScanIsWarm() first; when it says no, they
        // show a "Loading" line and call _WarmTagStoreThenRefresh, which reads the store on a pool
        // thread and then calls _OnTagStoreWarm on the UI thread to fill whichever of them is still
        // open. The engine's start-up warm-up (Engine.cpp) normally makes the read first, so this path
        // is for a panel opened in the first seconds of a run.
        winrt::fire_and_forget _WarmTagStoreThenRefresh(); // read the store off the UI thread, then _OnTagStoreWarm; one pass at a time per window; holds no strong page reference across the hop; never throws
        void _OnTagStoreWarm(); // UI thread: the store was just read — rebuild the open Tags panel's list and refill an open, still-loading hover panel (in place); never throws
        std::shared_ptr<std::atomic<bool>> _tagStoreWarmInFlight{ std::make_shared<std::atomic<bool>>(false) }; // a _WarmTagStoreThenRefresh pass is running for this window. A shared atomic, not a plain member: the coroutine re-arms it on every exit, also from a pool thread after the window died, so it must not live in the page
        // Agentmaster (tags perf, 2026-10-10): the DEFERRED repaint of the other tag surfaces. A tag
        // edit in the Tags panel must also repaint the Sessions page (chips + the row), the Triage Board
        // (card ribbons + chips) and the side panel's cards. Those repaints used to run inline, BEFORE
        // the panel's own list was rebuilt, so a click on a tag row showed its check mark only after
        // the board and the Sessions table were done. Now the panel answers first and the rest follows
        // ~40 ms after the last edit; a burst of edits is repainted once.
        void _QueueTagSurfacesRefresh(const std::wstring& sessionId, bool recolored); // remember the edit (recolored = an existing tag's color changed, so every carrier must repaint) and (re)start the one-shot timer; never throws (falls back to repainting at once)
        void _RunTagSurfacesRefresh(); // the timer's tick: _SessionsNoteTagsChanged + _RefreshManagerBoardTags + _SidePanelNoteTagsChanged, each contained; never throws
        winrt::Windows::UI::Xaml::DispatcherTimer _tagSurfacesTimer{ nullptr }; // one-shot, restarted by every _QueueTagSurfacesRefresh; its tick stops it through the sender, so it stops even after the page died
        std::unordered_set<std::wstring> _tagSurfacesPendingIds; // the sessions whose tags changed since the last repaint (the Sessions page updates just their rows)
        bool _tagSurfacesPendingRecolor{ false }; // an existing tag's color changed since the last repaint (forces the Sessions page's full re-render)
        // Agentmaster (bookmark tags): the rich TAG HOVER PANEL — hovering a tab-header bookmark
        // badge opens a popup listing EVERY session carrying that tag (title + status dot; a LIVE
        // row click jumps to its tab via _ActivateClaudeSession — cross-window). A popup rather
        // than a ToolTip because a tooltip can't take clicks (AgentSetTip's are hit-test-invisible
        // by design). Open/close ride hover-intent timers (the Sessions range-popup recipe): a
        // short open delay so panning the strip doesn't flash panels, a grace close so the pointer
        // can cross the badge->panel gap (panel-enter cancels it).
        void _OnTagBadgeHoverBegin(const winrt::hstring& tag, const winrt::Windows::UI::Xaml::UIElement& anchor); // badge enter: cancel the grace close, arm the open delay
        void _OnTagBadgeHoverEnd(); // badge exit: cancel a pending open; grace-close an open panel
        void _EnsureTagHoverPopup(); // lazily build the popup + card + the two timers, parent into Root()
        void _ShowTagHoverPanelNow(); // the open timer fired: gather the tag's sessions + render rows + place at the pending anchor
        void _FillTagHoverPanel(); // Agentmaster (tags perf, 2026-10-10): the panel's CONTENT alone (header + one row per carrier of the pending tag), without placing it — _ShowTagHoverPanelNow calls it and then places the panel; _OnTagStoreWarm calls it to refill a panel that opened on a cold store, where it stands. Warm store: one cached scan + one lean registry read (HeadlinesOf) for all carriers. Cold store: the header says "loading…", _tagHoverLoading is set and the store is read on a pool thread
        void _CloseTagHoverPopup(); // dismiss (grace timer / a row jump / tab switch)
        winrt::Windows::UI::Xaml::Controls::Primitives::Popup _tagHoverPopup{ nullptr };
        winrt::Windows::UI::Xaml::Controls::Border _tagHoverCard{ nullptr }; // the hover-keepalive boundary (enter cancels the grace close)
        winrt::Windows::UI::Xaml::Controls::StackPanel _tagHoverBody{ nullptr }; // header + session rows, rebuilt per show
        winrt::Windows::UI::Xaml::DispatcherTimer _tagHoverOpenTimer{ nullptr }; // one-shot ~160ms open delay
        winrt::Windows::UI::Xaml::DispatcherTimer _tagHoverCloseTimer{ nullptr }; // one-shot ~300ms grace close
        winrt::hstring _tagHoverPendingTag; // the tag to show when the open timer fires
        winrt::Windows::UI::Xaml::UIElement _tagHoverPendingAnchor{ nullptr }; // the hovered badge (transformed into Root() space for placement)
        bool _tagHoverLoading{ false }; // Agentmaster (tags perf, 2026-10-10): the open hover panel shows "loading…" instead of its rows — the store was cold when it was filled. _OnTagStoreWarm refills it only while this is set; _CloseTagHoverPopup clears it, so a load that lands after the close fills nothing

        // Agentmaster (SESSION_NOTES.md §3c): the NOTE EDITOR card — a Root()-parented Popup built once (a ContentDialog's or a
        // Flyout's text box gets no keypresses under XAML Islands), re-filled for the session at every open.
        winrt::Windows::UI::Xaml::Controls::Primitives::Popup _noteEditorPopup{ nullptr }; // the editor's popup (parented into Root(), top-left aligned so its offsets are root-relative)
        winrt::Windows::UI::Xaml::Controls::Border _noteEditorCard{ nullptr }; // the card: the outside-press boundary, the key hooks' host, and the root _CloseNoteEditorPopup ends the tooltips under
        winrt::Windows::UI::Xaml::Controls::TextBlock _noteEditorHeader{ nullptr }; // "Note · <session title>"
        winrt::Windows::UI::Xaml::Controls::TextBox _noteEditorBox{ nullptr }; // the multi-line note box (MaxLength = kMaxSessionNoteLength)
        winrt::Windows::UI::Xaml::Controls::TextBlock _noteEditorCount{ nullptr }; // the "n / <kMaxSessionNoteLength>" count at the hint line's end
        winrt::Windows::UI::Xaml::Controls::Button _noteEditorRemoveBtn{ nullptr }; // "Remove note" — enabled only while the session has a stored note
        std::wstring _noteEditorSessionId; // the session the open editor edits ("" = closed)
        std::wstring _noteEditorOpenedText; // the stored note the editor opened with — a close that saves writes only when the box differs (an unchanged click-away must not re-stamp the note)
        bool _noteEditorOutsideHooked{ false }; // the Root() outside-press hook is registered (once per page; inert while the editor is closed)
        // TCM-K2: the Control that held the keyboard when the editor opened (AgentCaptureFocusReturn), where the close gives it
        // back when the card held it. Empty = the current tab gets it (the editor came from a tab's menu or F3). Weak: the
        // target may be rebuilt while the editor is up. Cleared by every close.
        winrt::weak_ref<winrt::Windows::UI::Xaml::Controls::Control> _noteEditorReturnFocus;
        // An Escape / a Ctrl+Enter went DOWN inside the open card, so its key-UP closes the editor (Esc cancels, Ctrl+Enter
        // saves): closing on the key-down would hand the rest of the keystroke — its ESC or CR — to what gets the keyboard
        // next, and that is claude after a tab's menu (an interrupt, a submit). Set by the card's key-down hook, consumed by
        // its key-up hook, disarmed by any other key-down and by every open and close.
        bool _noteEditorEscArmed{ false };
        bool _noteEditorSaveArmed{ false };

        // Agentmaster (SESSION_NOTES.md §4c — the user's pick of 2026-11-16, "Full session card"): the side panel's NOTE GLYPH
        // HOVER CARD — resting on a card's note glyph opens the session's FULL rich card (the tab's, the note under its title)
        // beside the panel. The tag hover panel's recipe, not a ToolTip: a Root()-parented Popup, a ~160 ms open delay armed
        // by the glyph's PointerEntered (no tree work inside pointer dispatch), a ~300 ms grace close on PointerExited that an
        // entry into the card cancels. The card itself is built by the shared push (_PushSessionCard) under its own surface
        // key, so its signature and wheel-scroll state never mix with the tab's.
        void _OnSidePanelNoteGlyphHoverBegin(const std::wstring& sessionId, const winrt::Windows::UI::Xaml::FrameworkElement& glyph); // glyph enter: remember the session + the glyph, cancel a grace close, (re)arm the open delay
        void _OnSidePanelNoteGlyphHoverEnd(); // glyph exit: cancel a pending open; an open card gets the grace close
        void _EnsureNoteHoverPopup(); // build the popup, its host and the two timers ONCE (from the open tick — a clean dispatcher pass); throws what XAML creation throws
        void _ShowNoteHoverCardNow(); // the open delay elapsed: build the pending session's card into the popup and place it beside the panel; contained (logged)
        // Build (or re-host) the hover card for `sessionId` through the shared push with the popup's sink. A no-op unless the
        // popup is being opened for this session or already shows it. Throws what the push throws — callers contain it.
        //   sessionId     - the session.
        //   swapWhileOpen - the open-swap grant (the summary body landing in the open card).
        //   kickSummary   - false = no transcript analyze (the summary arrival's re-host).
        void _UpdateNoteHoverCard(const std::wstring& sessionId, bool swapWhileOpen, bool kickSummary);
        void _PlaceNoteHoverCard(); // put the open card beside the panel, centered on the glyph's card and kept inside the window (measures the card; writes only the popup's offsets); never throws (logged)
        void _CloseNoteHoverCard() noexcept; // close the hover card and stop both timers (a grace close, a tab switch, the panel collapsing / its mode switching, its card leaving the list); idempotent
        void _CloseNoteHoverCardFor(const std::wstring& sessionId) noexcept; // close it only when it shows (or is about to show) `sessionId` — a card leaving the side panel list
        bool _ScrollNoteHoverCard(int wheelDelta); // a wheel notch over the glyph or the open card: scroll the card's summary one notch; true = the card took it (it has something to scroll); throws std::bad_alloc formatting the log line only (the handlers contain it)
        winrt::Windows::UI::Xaml::Controls::Primitives::Popup _noteHoverPopup{ nullptr }; // the hover card's popup (parented into Root())
        winrt::Windows::UI::Xaml::Controls::Border _noteHoverHost{ nullptr }; // the popup's child: holds the current card (replaced per build) and carries the keepalive + wheel handlers, wired once
        winrt::Windows::UI::Xaml::DispatcherTimer _noteHoverOpenTimer{ nullptr }; // one-shot ~160 ms open delay
        winrt::Windows::UI::Xaml::DispatcherTimer _noteHoverCloseTimer{ nullptr }; // one-shot ~300 ms grace close
        std::wstring _noteHoverPendingId; // the session to show when the open timer fires
        winrt::weak_ref<winrt::Windows::UI::Xaml::FrameworkElement> _noteHoverPendingGlyph; // the hovered glyph (placement anchor) — weak: its card can leave the list while the card is up
        std::wstring _noteHoverShownId; // the session whose card the popup holds now ("" = none)
        // The glyph the SHOWN card is placed beside — taken from the pending glyph when the card opens, so a summary landing
        // in the open card re-places it beside ITS glyph even while the pointer already rests on another glyph (whose card
        // waits out the open delay). Weak, like the pending one.
        winrt::weak_ref<winrt::Windows::UI::Xaml::FrameworkElement> _noteHoverShownGlyph;
        void _UpdateManagerSelectionHighlight(); // Agentmaster (Linked Lenses): re-evaluate which tab (if any) wears the pill — the hovered-or-selected managed session, only while the Agent Manager page is on screen; called on lens change, hover, tab switch, and page show
        void _RevealTabInStrip(const winrt::TerminalApp::Tab& tab, bool leaveFullyVisibleInPlace = false); // Agentmaster (tab-strip reveal): THE way to scroll a tab into view — every tab selection (_UpdatedSelectedTab), an Activate of the already-selected tab, the Manager's lens + card clicks. Virtualization-aware: a derealized (scrolled-far-off) TabViewItem is realized via the TabListView's ScrollIntoView first, then fine-adjusted — a bare StartBringIntoView silently NO-OPS on it. leaveFullyVisibleInPlace (the selection funnel) leaves a tab that is already wholly on screen exactly where it is; false (the card clicks) always lands it inside the pads
        bool _AdjustStripToRevealItem(const Microsoft::UI::Xaml::Controls::TabViewItem& tvi, bool leaveFullyVisibleInPlace); // Agentmaster: the precise reveal pass — measures the header against the strip's scroll VIEWPORT and applies DecideTabStripRevealOffset (TabDragMath.h) with ONE instant ChangeView; returns false while the item has no realized layout (virtualized out / pre-arrange / strip not laid out) so the caller realizes it and retries, true otherwise (incl. "already placed, nothing to do")
        void _RevealTabRetryAdjust(Microsoft::UI::Xaml::Controls::TabViewItem tvi, int attempts, uint64_t generation); // Agentmaster: bounded Low-priority retries of the precise pass after ScrollIntoView — realization lands on a later layout pass, never this tick. `generation` is the _revealTabStripGeneration the chain belongs to; a newer reveal ends it
        void _TrackRenamingTabInStrip(const winrt::TerminalApp::Tab& tab); // Agentmaster (tab-strip reveal — the rename box): called on every Tab::RenamerOpenChanged. Box OPEN -> reveal the tab after the next layout pass and again after every size change while the box stays open (the Equal-width rename hold, a Fit-to-title tab growing with the text); box CLOSED -> stop following that tab. Needed because the strip ignores bring-into-view requests (_EnsureTabStripScrollViewer), which is what used to scroll a focused rename box into view. Never throws (CATCH_LOG)
        void _QueueRevealRenamingTab(const winrt::TerminalApp::Tab& tab); // Agentmaster (tab-strip reveal — the rename box): reveal `tab` (_RevealTabInStrip, leave-in-place) on the next Low-priority tick, i.e. after the layout pass that applied its new width; coalesced (one queued reveal at a time, aimed at the newest tab). Safe to call from SizeChanged, inside a layout pass. Never throws: a failure is logged and resets the coalescing flag
        int _TabHeaderStripVisibility(const winrt::TerminalApp::Tab& tab); // Agentmaster (tab-strip reveal): READ-ONLY — how much of this tab's header is inside the strip's scroll viewport right now: 0 = none (or not measurable: virtualized out / not loaded / strip not laid out), 1 = part of it, 2 = all of it. The same viewport-relative measurement _AdjustStripToRevealItem makes, without moving anything
        winrt::fire_and_forget _KeepTabHeaderInView(winrt::weak_ref<winrt::TerminalApp::Tab> weakTab, double stripOffsetBefore, double stripScrollableBefore, std::wstring why); // Agentmaster (tab-strip reveal): after an action that must leave the strip where it was (Deactivate), re-check twice (the next low-priority tick, then kStripKeepLateCheckMs later) that the tab is still WHOLLY on screen and reveal it in place if the strip moved it — a strip of hundreds of tabs estimates the width of headers it hasn't laid out, so a re-layout can leave the same offset on a different stretch of tabs. Logs [strip] with the before/after offset + scrollable width (the evidence of what moved). Weak refs only across the delay
        void _RevealClickedSessionTab(const std::wstring& sessionId); // Agentmaster (tab-strip reveal): a board card / tree row / side-panel card CLICK asks for its session's tab to be scrolled into view even when the selection did not change (a re-click of the selected card) — bypassing _SelectSession's same-id early-out and the _selectionBroughtIntoView change gate. Only while the Agent Manager page is on screen (off it a side-panel click is a PEEK) and only for a tab hosted in THIS window
        void _ActivateClaudeSession(winrt::hstring sessionId); // Agentmaster: jump to a session's tab — local first, then fan out to the hosting window (ActivateSessionInOtherWindows)
        /// <summary>
        /// Agentmaster (OBSERVER.md §21): OPEN a Claude Code background session that no tab of ours shows (SessionInfo::bgDetached —
        /// the task a `/fork` spun off, a `/bg` session nobody has open) in a new tab of THIS window: a resume of its record, which
        /// the spawn builder turns into `claude attach &lt;job&gt;` while the job is live. The tab goes right after the tab of the card
        /// it sticks under when that tab is in this window, else at the end; it is selected afterwards. _ActivateClaudeSession calls
        /// it once no local tab answered and before the cross-window fan-out (no window hosts such a session).
        /// </summary>
        /// <param name="sessionId">The session to open.</param>
        /// <returns>True when it was a live detached background session — opened, or refused by the launch (which logged why);
        /// false for any other session, so the caller goes on with the ordinary activation.</returns>
        /// <exception cref="winrt::hresult_error">Only from the tab strip's XAML calls of the launch (the caller's event context
        /// handles it like any other launch).</exception>
        bool _OpenBackgroundSessionTab(const std::wstring& sessionId);
        bool _ActivateDormantSession(const std::wstring& sessionId); // Agentmaster (eager-init): start a DORMANT session's claude IN PLACE (no focus change) via TermControl::InitializeWithSize + SetStarted(true); returns true if it woke one (false: not hosted here / already started). UI thread.

        // ===== Agentmaster (POWERSHELL7.md): THE POWERSHELL 7 GATE — TerminalPage.AgentPowerShell.cpp ========================
        // Sessions run inside PowerShell 7, and none starts without it: a start made by hand asks to install it and goes on by itself
        // afterwards, what starts by itself waits, the phone is refused with the reason. The missing-folder gate below asks this one
        // first, so every start that passes it passes both. State is TU-local. UI thread only, every one of them.

        /// <summary>Whether PowerShell 7 is there, looking again when it was not (EnsurePowerShell7Available). When it has just turned
        /// up, everything that waited for it starts (_PowerShellArrived).</summary>
        /// <returns>True when sessions can start.</returns>
        /// <exception cref="std::bad_alloc">If a path cannot be allocated.</exception>
        bool _PowerShellReady();
        /// <summary>
        /// The gate of a start made by hand. True: go on. False: held — the question opens on the next tick, and
        /// <paramref name="go"/> runs once PowerShell 7 is there. A phone's start and an automatic restart open no dialog: they are
        /// refused with the reason, and <paramref name="go"/> is dropped.
        /// </summary>
        /// <param name="what">What the start is, for the log ("its resume").</param>
        /// <param name="go">Runs the start again.</param>
        /// <param name="key">What the held start replaces. "" = the last session the user tried to start, of which one is kept; a bulk
        /// start names itself and its window, so each window's goes on.</param>
        /// <returns>True when the caller starts now. Never throws: a failure is logged (Rule #18) and answers true.</returns>
        /// <remarks>⚠ A caller that returns early on false must not have changed anything yet.</remarks>
        bool _PowerShellGatePasses(const std::wstring& what, std::function<void()> go, const std::wstring& key = {});
        /// <summary>A reopened window's focused tab: true when it is a session's and PowerShell 7 is missing, so the reopen shows the
        /// Agent Manager page instead of entering (and so starting) it. It is entered once PowerShell 7 is there, unless the user
        /// went elsewhere meanwhile.</summary>
        /// <param name="tab">The tab the record names as focused.</param>
        /// <returns>True when it waits. Never throws (logged, Rule #18).</returns>
        bool _PowerShellRestoreFocusWaits(const winrt::TerminalApp::Tab& tab);
        /// <summary>The first start without PowerShell 7 asks, once per run and until "Not now" (AppSettings::powerShell7AskAtStart).
        /// Every window calls it after its first layout; the one in front asks.</summary>
        /// <returns>Nothing (fire and forget); never throws (logged, Rule #18).</returns>
        winrt::fire_and_forget _PowerShellAskAtStart();
        /// <summary>The question, and the install inside it: what is missing, [Install PowerShell 7], then the progress, then ready or
        /// what went wrong. Opened while an install runs, it shows that one. One in the whole app at a time.</summary>
        /// <param name="atStart">True for the start's own question, whose "Not now" is remembered.</param>
        /// <returns>Nothing (fire and forget); never throws (logged, Rule #18).</returns>
        winrt::fire_and_forget _PowerShellAsk(bool atStart);
        /// <summary>PowerShell 7 has just turned up: starts what waited, and refreshes this window's Settings.</summary>
        void _PowerShellArrived() noexcept;
        /// <summary>The path in Settings was saved: sessions use it from now on, and what waited starts if it is the first one.</summary>
        /// <param name="path">AppSettings::powerShell7Path.</param>
        void _PowerShellPathChanged(const std::wstring& path) noexcept;
        /// <summary>Hears the installer for the rest of the process, whatever window started it. Called again, it does nothing.</summary>
        /// <exception cref="std::bad_alloc">If the listener cannot be stored.</exception>
        void _PowerShellListenToInstaller();
        /// <summary>"Not now" at a start: saved, and told to every window.</summary>
        void _PowerShellRememberNotNow() noexcept;

        // ===== Agentmaster (FOLDER_GATE.md): THE MISSING-FOLDER GATE — TerminalPage.AgentFolderGate.cpp ======================
        // A start in a working folder that was moved, renamed or deleted fails ("Could not access starting directory",
        // 0x8007010B). Every start made by hand asks first ([Choose the folder…] [Start anyway] [Cancel]); the automatic starts
        // skip. The gate's state is TU-local (never a member here: a new data member changes the class layout, which needs a
        // purged build). UI thread only, every one of them.

        /// <summary>
        /// The gate every start made by hand passes first (after the PowerShell 7 gate, which it asks before anything else: that one
        /// may hold the start too). Answers true when the start may go on now: no folder recorded, the
        /// folder is there, or "Start anyway" approved this session (or folder) within the last minute. Otherwise holds it and
        /// answers false: a phone launch records the reason for Telegram (_NoteRemoteLaunchRefusal), an automatic restart
        /// records it (_connectionLostRestartRefusal), and a start made at the PC asks on the next tick (_FolderGateAsk) —
        /// never from inside the caller's event handler.
        /// </summary>
        /// <param name="sessionId">The session that would start ("" for a new session in <paramref name="folder"/>).</param>
        /// <param name="folder">The folder the start runs in (the record's working folder, or the new session's).</param>
        /// <param name="what">What the start is, for the logs ("its resume", "entering its tab").</param>
        /// <param name="proceed">Runs the start again after the dialog: with "" for Start anyway (the approval lets it pass), with
        /// the new folder after Choose the folder (the session's record already names it; a new session opens there).</param>
        /// <returns>True when the caller starts now; false when the start was held (the caller does nothing more).</returns>
        /// <remarks>Never throws: a failure is logged (Rule #18) and answers true — the gate never blocks a start it cannot
        /// judge. ⚠ A seam that returns early on false must not have changed anything yet.</remarks>
        bool _FolderGatePasses(const std::wstring& sessionId, const std::wstring& folder, const std::wstring& what, std::function<void(std::wstring)> proceed);

        /// <summary>
        /// The dialog of a held start: [Choose the folder…] [Start anyway] [Cancel], Cancel the default (the owner's pick).
        /// Choose → _FolderGateChooseFolder; Start anyway → a one-minute approval, then <paramref name="proceed"/>(""); Cancel →
        /// nothing. A folder that came back before the dialog opens just proceeds.
        /// </summary>
        /// <param name="sessionId">The held session ("" for a new session).</param>
        /// <param name="folder">Its missing folder.</param>
        /// <param name="what">What the start was (logs).</param>
        /// <param name="proceed">_FolderGatePasses' continuation.</param>
        /// <returns>Nothing (fire and forget); every exception is caught and logged (Rule #18), and the session's asking mark is
        /// cleared on every way out.</returns>
        winrt::fire_and_forget _FolderGateAsk(std::wstring sessionId, std::wstring folder, std::wstring what, std::function<void(std::wstring)> proceed);

        /// <summary>
        /// "Choose the folder…": the folder picker (opened next to where the folder was), then — for an existing session — the
        /// plan on a worker, a confirmation that says exactly what moves, the move on a worker (SessionFolderMove.cpp: copies
        /// verified by SHA-256, swapped in, the originals into &lt;profile&gt;\backups, a failure rolled back), the record
        /// (_FolderGateApplyMove) and <paramref name="proceed"/>(new folder). Refused (a dialog says why, nothing changes) while a
        /// live claude runs the conversation, or when the plan refuses. A new session only proceeds in the picked folder.
        /// </summary>
        /// <param name="sessionId">The session to move ("" for a new session).</param>
        /// <param name="folder">Its missing folder.</param>
        /// <param name="what">What the start was (logs).</param>
        /// <param name="proceed">_FolderGatePasses' continuation.</param>
        /// <returns>Nothing (fire and forget); every exception is caught and logged, and a session held for its move is always
        /// released.</returns>
        winrt::fire_and_forget _FolderGateChooseFolder(std::wstring sessionId, std::wstring folder, std::wstring what, std::function<void(std::wstring)> proceed);

        /// <summary>An informational dark dialog with one OK button (a refused or failed move, Activate All's notice).</summary>
        /// <param name="title">The dialog's title.</param>
        /// <param name="text">Its text (selectable).</param>
        /// <returns>An action that completes when the dialog closes (at once when this window has no dialog presenter).</returns>
        /// <exception cref="winrt::hresult_error">If the dialog cannot be built or shown (the awaiting caller's try catches it).</exception>
        winrt::Windows::Foundation::IAsyncAction _FolderGateTell(std::wstring title, std::wstring text);

        /// <summary>
        /// After a move that succeeded: the record's working folder (and an inferred folder under the old one) becomes the new
        /// folder and is committed at once (PersistFleetNow); the folder's tab color and per-folder environment are copied to the
        /// new folder when it has none; a dormant tab hosted here is rebuilt for the new folder (_FolderGateRearmDormantTab) and
        /// repainted.
        /// </summary>
        /// <param name="sessionId">The moved session.</param>
        /// <param name="oldFolder">Its folder before the move.</param>
        /// <param name="newFolder">Its folder now.</param>
        /// <remarks>Never throws: a failure is logged (Rule #18); the record then asks again at the next start.</remarks>
        void _FolderGateApplyMove(const std::wstring& sessionId, const std::wstring& oldFolder, const std::wstring& newFolder);

        /// <summary>
        /// Gives a DORMANT tab of this window a new never-started connection built from the record's (new) folder — the park's
        /// connection recipe (resume / re-fork / attach / fresh; Codex's rollout resume), its donor pane and its content swap
        /// (_DeactivateManagedTab), WITHOUT the park's record normalization: only the host token changes, and the injector, the
        /// badge and the started-tracking follow the new control. A started tab, a closed session or an adopted one is left
        /// alone (false).
        /// </summary>
        /// <param name="sessionId">The session whose dormant tab is rebuilt.</param>
        /// <returns>True when the tab now holds the new connection. Never throws (logged, Rule #18).</returns>
        bool _FolderGateRearmDormantTab(const std::wstring& sessionId);

        /// <summary>
        /// The selection funnel's gate (_OnTabSelectionChanged, before the content swap): a tab whose session has not started and
        /// whose folder is missing is not entered — the selection goes back to <paramref name="previousItem"/> (or the Agent
        /// Manager page stays), so the un-started control is never laid out and never starts — and the dialog asks.
        /// </summary>
        /// <param name="tab">The tab being selected.</param>
        /// <param name="previousItem">The tab item selected before (SelectionChanged's removed item; null when none).</param>
        /// <returns>True when the switch was held (the caller returns without switching). Never throws (logged, Rule #18).</returns>
        bool _FolderGateHoldsTabSelection(const winrt::TerminalApp::Tab& tab, const winrt::Windows::Foundation::IInspectable& previousItem);

        /// <summary>
        /// The automatic starts' check (the restore wake, Activate All, a window's reopen): true when the session's folder is
        /// missing, so the caller skips it — one [folder-gate] line in hooks.log, no dialog.
        /// </summary>
        /// <param name="sessionId">The session about to start by itself.</param>
        /// <param name="starter">Who would start it, for the log.</param>
        /// <param name="collectForNotice">True for Activate All: the session is named in its ONE notice
        /// (_FolderGateFinishBulkSkips).</param>
        /// <returns>True to skip. Never throws (logged, Rule #18; a failure answers false: the start goes on as before).</returns>
        bool _FolderGateSkipsAutomaticStart(const std::wstring& sessionId, std::wstring_view starter, bool collectForNotice);

        /// <summary>Activate All's end: one notice naming every tab it skipped for a missing folder (none: nothing shows).</summary>
        /// <remarks>Never throws (logged, Rule #18).</remarks>
        void _FolderGateFinishBulkSkips();

        /// <summary>
        /// A reopened window's focused tab: true when it is a Claude or Codex tab whose folder is missing, so the reopen shows the
        /// Agent Manager page instead of selecting (and so starting) it. Logs its [folder-gate] line.
        /// </summary>
        /// <param name="tab">The tab the record names as focused.</param>
        /// <returns>True when it waits. Never throws (logged, Rule #18).</returns>
        bool _FolderGateRestoreFocusWaits(const winrt::TerminalApp::Tab& tab);
        void _ActivateAllDormantTabsLocal(); // Agentmaster (eager-init): DRIP-FEED-wake every dormant managed tab hosted in THIS window — 500ms between wakes, 4 wakes per 10s batch — so a many-tab activate never bursts N claude.exe spawns onto one UI pass. Merges into a running drip. The receiving half of the activate-all fan-out.
        void _ActivateAllDripStep(); // Agentmaster (eager-init pacing): one drip step — pop queued ids until one actually wakes, then re-arm _activateAllTimer (500ms in-batch; the long post-batch gap after the 4th wake so batches start 10s apart); self-stops + logs the total when the queue drains
        void _SetActivateAllBusy(bool busy); // Agentmaster (eager-init pacing): tell THIS window's Manager content the drip is running (true at drip-start / false at drain) so it shows the "Activating N tabs…" busy state (disabled button + disabled cwd box)
        void _TrackSessionStarted(const std::wstring& sessionId); // Agentmaster (eager-init): mark SessionInfo::started true the moment this session's control initializes (already started => now; else one-shot on TermControl.Initialized) so a focused tab's dot flips full without the ~2s liveness-sweep lag. Tracks the tab's FIRST terminal control (_ControlForSession); use _TrackSessionStartedOn to name the control
        void _TrackSessionStartedOn(const std::wstring& sessionId, const winrt::Microsoft::Terminal::Control::TermControl& control); // Agentmaster: _TrackSessionStarted for an EXPLICIT control — Deactivate tracks the fresh control it just put in the session's own pane, which in a split need not be the tab's first one (tracking a running sibling shell would mark the parked session started at once)
        // Agentmaster (deactivate — the tab context menu's "Deactivate ▸", the inverse of "Activate
        // Tab"): put managed session tabs back in EXACTLY the state a window-restored tab is in before
        // anyone enters it. The session's pane gets a brand-new, NEVER-INITIALIZED terminal control built
        // by the restore path's own recipe (_MakePane(NewTerminalArgs{}, nullptr, <resume connection>))
        // — no buffer, no renderer, no GPU device, a connection that has never started — while the tab,
        // its title, color, tags, Auto-Testing queue and autorunner mode stay as they are. The old
        // control closes, and with it the old claude(/codex) (a graceful ConPTY close); the registry
        // retires the old connection as a host (RetireHostToken), so that dying process can no longer
        // stamp its token, pid or heartbeat back onto the parked record. Entering the tab lays the control
        // out, and its one-shot first-layout init starts the resume — the same wake every restored tab
        // gets; "Activate Tab" / "Activate All Tabs (N)" initialize it in place (InitializeWithSize).
        // All UI thread.
        void _DeactivateTabsFromMenu(const winrt::TerminalApp::Tab& anchorTab, int32_t scope); // scope: one of Tab's kDeactivateScope* codes — this tab · other tabs · all tabs · tabs to the left · tabs to the right (all five: this window) · of same folder · other of same folder (both: EVERY window — the tabs this window hosts are parked here, the rest are fanned out to their hosting window, DeactivateSessionInOtherWindows) · the window's tabs in one session STATE ("Deactivate All Idle Tabs" = Idle, "Deactivate All Waiting-for-you" = WaitingForInput: exactly _StateTabsToDeactivate(<its state>), read at the click; the menus reach both through _DeactivateStateTabsAsking, which asks "This window / All windows" first when other windows hold such tabs too — this dispatcher asks nothing). An unknown code parks nothing and is logged. When the FOCUSED tab is among them, the Agent Manager page is shown FIRST, so the fresh control is never laid out on screen (laying it out would start it at once). The right-clicked tab stays in view (_KeepTabHeaderInView) — the 2026-10-01 strip jump
        bool _DeactivateSessionLocal(const std::wstring& sessionId); // Agentmaster (cross-window folder-deactivate): park the session's tab IN THIS WINDOW, the receiving half of the park-session sink. Runs the whole single-tab path (_DeactivateTabsFromMenu, this-tab scope), so THIS window's focused-tab rule applies: a session on screen here sends this window to its Agent Manager page first. Returns false when this window doesn't host the session's tab (the fan-out simply misses here). No confirmation, and a turn in progress is cut off
        // Agentmaster (deactivate — the STATE scopes: "Deactivate All Idle Tabs", 2026-10-24, and "Deactivate All
        // Waiting-for-you", 2026-11-04, the user's "In menu items with 'Deactivate' ->, I want Deactivate All
        // Waiting-for-you"): what tells apart the Deactivate ▸ items that pick tabs by their session's STATE rather than by
        // their place in the strip. Both items run ONE engine — the list builders, the gate, the "This window / All windows"
        // question and the two halves of an All-windows answer below — so they can never treat a tab differently except by
        // the state they match, and every word one of them shows or logs sits in its row of _DeactivateStateScopeFor's
        // table. ⚠ The Idle row's texts are exactly what that item showed and logged before the Waiting-for-you row existed:
        // the e2e suite and the flows grep them (test_tab_lifecycle.py, flows/07 TAB-02), so change one only together with
        // them. Every pointer is a static string literal, so a row is safe to keep for the life of the process.
        struct DeactivateStateScope
        {
            int32_t scope; // the Tab::kDeactivateScope* code both menus raise for the item (7 Idle, 8 Waiting-for-you)
            ::Agentmaster::SessionState state; // the one state a session must be in to be parked by it
            const wchar_t* word; // the hooks.log word: the done line's scope=<word> and the [nav] deactivate-<word>-ask / -answer lines
            const wchar_t* itemText; // the item's label as both menus show it, quoted by the hosting window's "left running" line
            const wchar_t* stateText; // the state as words, for "… but it is no longer <stateText> (<now>)"
            const wchar_t* oneTabText; // one such tab with its article, for "no other window holds <oneTabText>; nothing asked"
            const wchar_t* tabNounText; // the tab noun, for "no <tabNounText> to park in any window; nothing asked"
            const wchar_t* sessionAdjective; // for "N <sessionAdjective> session(s) handed to the windows that host them"
            const wchar_t* remoteNote; // the hosting window's line: "deactivate-remote <sid8> (<remoteNote> started in another window)"
            const wchar_t* remoteAction; // the session-action word that carries one session of an All-windows answer to its window
            const wchar_t* questionTitle; // the question's title ("Deactivate idle tabs" / "Deactivate Waiting-for-you tabs")
            const wchar_t* questionLead; // the question's first paragraph: what the item parks, what a park keeps, what keeps running
            const wchar_t* noneHereText; // the count line's start when THIS window holds none ("No tab of this window is idle.")
        };
        // Agentmaster (deactivate — the STATE scopes): the row of a state scope, or nullptr for any other code. It is also
        // THE test of "is this a state scope?" that every router asks — the tab menu's DeactivateTabsRequested handler
        // (TerminalPage.cpp), the session menu's _RunSessionMenuScope, _DeactivateTabsFromMenu's target pick, the receiving
        // half (_DeactivateStateSessionLocal) and the session menu's provider — so a third state item needs one new row
        // and its scope code, nothing else in the routing.
        //   scope — any int32_t (a Tab::kDeactivateScope* code, or a value from another window or a malformed request).
        // Returns a pointer into a static table (valid for the life of the process), or nullptr. Never throws.
        static const DeactivateStateScope* _DeactivateStateScopeFor(int32_t scope) noexcept;
        // Agentmaster (deactivate — the STATE scopes, 2026-10-24 for Idle, 2026-11-04 for Waiting-for-you): the tabs of THIS
        // window that a state scope parks right now, in strip order — the ONE list behind its click (_DeactivateTabsFromMenu's
        // state scopes), its question's "This window (N)" (_DeactivateStateTabsAsking) AND both menus' gray-out (the tab
        // menu's flyout-open and the session menu's provider — AgentManagerContent::SetStateTabsProvider —, both through
        // _AnyStateTabToDeactivate), so an enabled item always has something to park when the menu opens. A tab qualifies
        // when its session is live, in exactly `state`, AND _ResolveDeactivateTarget accepts it: ours (not adopted), running
        // (not already dormant), not mid-delivery.
        //   · Idle (the gray dot): every Waiting-for-you, Running, Needs-approval, Error and Done session keeps running, so
        //     no turn is cut off and no unread answer or question is hidden.
        //   · WaitingForInput (the goldenrod dot: the turn is done, the session waits for the user's next message): no turn
        //     is cut off either, and the parked session KEEPS its state (the park normalizes through RestoredSessionState,
        //     which preserves it), so its unread cue survives the park; Running, Needs-approval, Error, Idle and Done keep
        //     running.
        // States come from one lean registry read (HeadlinesOf), which also drops a dormant or adopted session
        // (SessionHeadline::started / external), so only the matching RUNNING tabs pay for the full resolve — a window of
        // restored tabs, Idle or Waiting-for-you and dormant by the hundred, costs no whole-record read per tab, and a tab a
        // state scope already parked (dormant, its Waiting-for-you state kept) is never counted again.
        // ⚠ It reads the states NOW: the menu's gray-out and the click each call it, and a session that changed between
        // the two is judged by its state at the click. A tab whose terminal started in the last ~2.5 s can still read
        // dormant in the registry (SessionInfo::started follows the liveness tick) and is then left running.
        //   state — the state a session must be in (the two items pass Idle / WaitingForInput; any state is well-defined).
        // Returns the tabs (empty when none qualifies). Throws std::bad_alloc, and what the tab-vector calls throw on a
        // torn-down tree (winrt::hresult_error); never throws for a single tab it cannot resolve (that tab is left out).
        // UI thread only.
        std::vector<winrt::TerminalApp::Tab> _StateTabsToDeactivate(::Agentmaster::SessionState state);
        // Agentmaster (deactivate — a STATE scope in ALL windows, 2026-10-24 / 2026-11-04): the sessions that OTHER windows
        // would park for a state scope — the question's "All windows" count beyond this window, the list the All-windows
        // answer hands out, and the menus' gray-out when this window itself holds no such tab. From the registry alone (a
        // park needs the hosting window's own controls, which this window cannot see): a LIVE session in exactly `state`
        // whose terminal STARTED (not dormant), that is not ADOPTED, that has a hosting terminal (a tab token), and whose
        // tab this window does not host. Two lean reads (LiveTabBindings, HeadlinesOf), never a whole record.
        // ⚠ An estimate of what each hosting window will do: that window judges every session again when the request
        // arrives (_DeactivateStateSessionLocal: still in that state? then the park's own checks, which also refuse a tab
        // whose prompt delivery or draft swap is in flight — a fact this window cannot read), so a count can be one or two
        // high, never a reason to park a busy session.
        //   state — the state a session must be in (see _StateTabsToDeactivate).
        // Returns the session ids in registry order (empty when none, or before the engine is up). Throws std::bad_alloc.
        // UI thread only (it reads _claudeTabs).
        std::vector<std::wstring> _StateSessionsElsewhere(::Agentmaster::SessionState state);
        // Agentmaster (deactivate — the STATE scopes): the gate both menus gray a state item by — true when THIS window
        // (_StateTabsToDeactivate) or another one (_StateSessionsElsewhere, read only when this window has none: the cheaper,
        // local answer first) holds a tab the item would park now, i.e. when its click would park something here or offer
        // "All windows". One definition, so the tab menu's flyout-open (Tab::SetAgentDeactivateIdleEnabled /
        // SetAgentDeactivateWaitingEnabled) and the session menu's provider (AgentManagerContent::SetStateTabsProvider) can
        // never disagree about one item.
        //   state — the item's state (Idle / WaitingForInput).
        // Returns the answer. Throws what the two list builders throw (std::bad_alloc; winrt::hresult_error on a torn-down
        // tree); the session menu's caller logs it and leaves the item enabled (the click reads the states again). UI
        // thread only.
        bool _AnyStateTabToDeactivate(::Agentmaster::SessionState state);
        // Agentmaster (deactivate — the STATE scopes; the user's "Add prompt asking if to deactivate This window or All
        // windows", 2026-10-24, the idle item's — the Waiting-for-you item runs it too since 2026-11-04): what BOTH menus'
        // state item runs — the tab menu's (TerminalPage.cpp's DeactivateTabsRequested handler, scopes 7 and 8) and the
        // session menu's (_RunSessionMenuScope, which keeps a state scope in the window the user clicked in instead of handing
        // it to the session's own window: "This window" must be the one the dialog shows in). It counts this window's tabs in
        // the scope's state (_StateTabsToDeactivate) and the other windows' (_StateSessionsElsewhere), then:
        //   · none anywhere — logs and does nothing (the states moved after the menu opened);
        //   · no OTHER window holds one — parks this window's at once, NO prompt: the "Activate All Tabs" rule (ask only
        //     when the answer can differ), so one window, or such tabs here only, works as before the prompt existed;
        //   · otherwise — asks (the row's questionTitle): "This window (N)" (grayed at N == 0) / "All windows (M)" / Cancel,
        //     default "This window" (Cancel when this window holds none: the windows the user is not looking at are reached
        //     only by a deliberate click). This window parks its own (_DeactivateStateTabsHere); All windows also hands every
        //     other window's matching session to its own window (RequestSessionActionInWindows, the row's remoteAction), each
        //     read again at the answer. Cancel, Esc, or a dialog put away by a newer one (the presenter shows one at a time
        //     and answers None for the hidden one) parks nothing.
        //     Without a dialog presenter (a window mid-teardown) it parks this window's, the item's behavior before the
        //     prompt, and logs it.
        // Nothing asks beyond that one question — a park ends no conversation (each tab resumes when focused or
        // activated), the rule of every Deactivate scope.
        //   anchorTab — the right-clicked tab, or the session's tab for the session menu; null or a tab of another window
        //               is fine (the scope only needs a tab of THIS window to anchor its batch and keep in view:
        //               _DeactivateStateTabsHere picks one).
        //   scope     — kDeactivateScopeIdleTabs or kDeactivateScopeWaitingTabs; any other code asks nothing, parks nothing
        //               and is logged (a router that let it through is a bug, never a guess at a scope).
        //   origin    — where it came from, for the log ("tab menu", "session menu").
        // Returns at the first co_await (fire-and-forget). Logs [nav] deactivate-<word>-ask … / -answer … plus the batch's
        // own deactivate-begin / -done pair. A safe_void_coroutine: an exception is logged by its terminate-net, never
        // fatal. UI thread only.
        safe_void_coroutine _DeactivateStateTabsAsking(winrt::TerminalApp::Tab anchorTab, int32_t scope, std::wstring origin);
        // Agentmaster (deactivate — the STATE scopes): park THIS window's tabs in the scope's state now — that scope of
        // _DeactivateTabsFromMenu (its list read at this moment, its focused-tab rule, its begin / done log pair), anchored
        // on `anchorTab` when it is in this window's strip, else on the focused tab, else on the first tab.
        //   anchorTab — the preferred anchor (may be null, or a tab of another window — then it is not used).
        //   scope     — kDeactivateScopeIdleTabs / kDeactivateScopeWaitingTabs; any other code parks nothing and is logged
        //               (handed on, a strip scope would park the ANCHOR's neighbors — tabs the item never named).
        // Returns nothing; a window with no tab at all logs one line and parks nothing. Throws what _DeactivateTabsFromMenu
        // throws (winrt::hresult_error on a torn-down tree, std::bad_alloc). UI thread only.
        void _DeactivateStateTabsHere(const winrt::TerminalApp::Tab& anchorTab, int32_t scope);
        // Agentmaster (deactivate — a STATE scope in ALL windows): the receiving half — another window's "All windows"
        // answer named `sessionId`, and its tab lives HERE (_RemoteSessionAction, the row's remoteAction:
        // kDeactivateIdleSessionAction / kDeactivateWaitingSessionAction). The session is judged again first: still live and
        // in the scope's state (one lean read), or it keeps running and the skip is logged — the answer was given seconds
        // ago, and a session that started a turn since (for Waiting-for-you: that got its next message) must not be cut off
        // by it. Then the single-tab park path (_DeactivateTabsFromMenu, this-tab scope), so this window's own focused-tab
        // rule and the park's own checks apply. Each session arrives as its own dispatcher item.
        //   sessionId — the session to park.
        //   scope     — the state scope the asking window ran (kDeactivateScopeIdleTabs / kDeactivateScopeWaitingTabs); any
        //               other code parks nothing and is logged (true is still returned when the tab is here, so no other
        //               window is asked).
        // Returns false when this window does not host the session's tab (nothing touched); true otherwise, parked or not
        // (the log says which). Throws what _DeactivateTabsFromMenu throws; the session-action sink contains it. UI thread
        // only.
        bool _DeactivateStateSessionLocal(const std::wstring& sessionId, int32_t scope);
        // Agentmaster (deactivate — a STATE scope in ALL windows): the session-action words that carry one session of an
        // "All windows" answer to the window hosting its tab (_RemoteSessionAction -> _DeactivateStateSessionLocal); no
        // argument — the word itself names the scope, so a malformed argument can never turn one item into the other.
        // Distinct from every Telegram action word and from the session menu's two, so nothing else can send one by accident.
        static constexpr const wchar_t* kDeactivateIdleSessionAction{ L"deactivate-idle-session" }; // "Deactivate All Idle Tabs" (2026-10-24)
        static constexpr const wchar_t* kDeactivateWaitingSessionAction{ L"deactivate-waiting-session" }; // "Deactivate All Waiting-for-you" (2026-11-04)
        // Agentmaster (session menu "Deactivate ▸" / "Close ▸" — the board card / tree row / side-panel card twins of the WT
        // tab menu's two submenus, AgentManagerContent::_MakeSessionScopeSubmenu): run ONE item of them for `sessionId`
        // exactly as that session's own tab menu would, in the window that HOSTS its tab — which need not be this one (the
        // board, the tree and the side panel can list every window's sessions). Local first (_RunSessionMenuScopeHere); a
        // tab that another window hosts gets the request through the session-action fan-out (Engine.h
        // RequestSessionActionInWindows, kSessionMenuDeactivateAction / kSessionMenuCloseAction, the scope code in decimal
        // as the argument), and that window runs the same _RunSessionMenuScopeHere. One case keeps the old "This Session"
        // cleanup instead: Close Tab of a session that no window can still host — its claude has exited and it is not a
        // dormant tab — archives the record in place (_ArchiveClaudeSession's dead branch), because no window would answer.
        // And the two STATE scopes are never routed: "Deactivate All Idle Tabs" and "Deactivate All Waiting-for-you" reach
        // every tab in one state, not the session's neighbors, so they run in THIS window — the one the user clicked in —
        // through _DeactivateStateTabsAsking, which asks "This window / All windows" when other windows hold such tabs too
        // (2026-10-24 for the idle item, whose first build, 24639212b, had sent it to the session's window; 2026-11-04 for
        // the Waiting-for-you item).
        //   sessionId — the menu's session; empty is a no-op.
        //   close     — false: "Deactivate ▸" (park; no confirm by design, a turn in flight is cut off); true: "Close ▸".
        //   scope     — Tab::kDeactivateScope* (0..8, the tab menu's own codes; 7 = the Idle tabs and 8 = the
        //               Waiting-for-you tabs, both Deactivate only) or kSessionMenuScopeFavoriteAllTabs (Close only); an
        //               unknown code, FavoriteAllTabs with Deactivate or a state scope with Close does nothing but log.
        // Returns nothing: the outcome is in hooks.log ([nav] session-menu …, then the tab menu's own begin/done lines).
        // Throws what the tab-menu paths it calls throw on a torn-down tree (winrt::hresult_error) and std::bad_alloc — the
        // content's dispatcher callback contains and logs it. UI thread only.
        void _RunSessionMenuScope(const std::wstring& sessionId, bool close, int32_t scope);
        // Agentmaster (session menu): the hosting window's half of _RunSessionMenuScope — run the item on `sessionId`'s tab
        // IN THIS WINDOW through the very calls its tab menu makes: Deactivate -> _DeactivateTabsFromMenu(tab, scope);
        // Close -> _HandleCloseTabRequested (this tab) · _CloseTabsBefore · _RemoveTabs of the tabs right of it / of every
        // other tab · _CloseAllTabs(favoriteFirst) · _ConfirmAndCloseClaudeSessionsInFolder (the two folder scopes). A Close
        // request from ANOTHER window brings this window to the front first: its confirm shows HERE, and this window may
        // sit behind the one the user clicked in. A Deactivate asks nothing, so it leaves the windows' order alone.
        //   sessionId       — the session whose tab is the anchor of every scope.
        //   close           — the verb (see _RunSessionMenuScope).
        //   scope           — the scope code (see _RunSessionMenuScope); an unknown one does nothing but log, and still
        //                     returns true when the tab is here, so the caller asks no other window.
        //   fromOtherWindow — true when the session-action sink delivered it: logged as such, and the foreground rule.
        // Returns false, touching nothing, when this window does not host the session's tab; true otherwise.
        // Throws what the called tab-menu paths throw (see _RunSessionMenuScope). UI thread only.
        bool _RunSessionMenuScopeHere(const std::wstring& sessionId, bool close, int32_t scope, bool fromOtherWindow);
        // Agentmaster (session menu): "Close ▸ ★ Favorite & Close All Tabs" — the one session-menu scope with no Deactivate
        // twin and no Tab::kDeactivateScope* code, so it takes the next free number after them (9 since 2026-11-04, when the
        // Waiting-for-you scope took 8; 8 before that, since the idle scope took 7 on 2026-10-24). The code never leaves the
        // process — the session-action fan-out that carries it between windows runs inside it — so no stored value depends
        // on it. AgentManagerContent's SessionMenuScope::FavoriteAllTabs is static_asserted equal where the page wires the
        // content, and _SessionMenuScopeWord's switch (a duplicate case value does not compile) proves it collides with none
        // of Tab's codes.
        static constexpr int32_t kSessionMenuScopeFavoriteAllTabs{ 9 };
        // Agentmaster (session menu): the session-action words that carry a session-menu item to the window hosting the
        // session's tab (_RemoteSessionAction reads them); the argument is the scope code in decimal. Distinct from every
        // Telegram action word, so the bot can never send one by accident.
        static constexpr const wchar_t* kSessionMenuDeactivateAction{ L"session-menu-deactivate" };
        static constexpr const wchar_t* kSessionMenuCloseAction{ L"session-menu-close" };
        // Agentmaster (session menu): the hooks.log word of a session-menu scope — the tab menu's own words
        // (_DeactivateTabsFromMenu's "this" / "others" / "all" / "left" / "right" / "folder" / "folder-others" / "idle" /
        // "waiting"), so one grep finds both menus' actions, plus "favorite-all" for Close's FavoriteAllTabs. It doubles as the
        // validity check: the two routers refuse a code it does not name rather than guess at a scope.
        //   scope — the code (Tab::kDeactivateScope* or kSessionMenuScopeFavoriteAllTabs).
        //   close — the verb: FavoriteAllTabs exists only under Close and the two state scopes (idle, waiting) only under
        //           Deactivate, so each has no word (nullptr) under the other verb.
        // Returns a static string, or nullptr for a code no session-menu item of that verb raises. Never throws.
        static const wchar_t* _SessionMenuScopeWord(int32_t scope, bool close) noexcept;
        bool _DeactivateManagedTab(const winrt::TerminalApp::Tab& tab); // ONE tab -> dormant; false == skipped (not a managed session / adopted-external / already dormant / mid-delivery / no claude.exe / connection or pane build failed / the swap refused), each meaningful skip logged
        // Agentmaster (AGENT_MANAGER.md "The low-RAM park", PRESSURE_POINTS.md item 2): while the PC's free RAM is under
        // AppSettings::lowRamParkBelowMb, park (_DeactivateManagedTab) THIS window's tab whose session has been idle and
        // untouched the longest - and at least lowRamParkIdleHours - one tab per kLowRamParkGapMs across every window
        // (Engine::lowRamParkLastUnixMs). Called by the liveness sweep; its own throttle reads the RAM once per
        // kLowRamParkCheckMs, so a sweep with plenty of RAM costs one clock read. UI thread. Never throws (contained and logged).
        // With AppSettings::idleParkAlways on (the owner's pick of 2026-12-21) the RAM line is no condition: every check
        // judges the tabs (the same judge, quiet time and pacing) and logs "[idle park]" unless the RAM line was crossed.
        void _MaybeParkIdleTabForLowRam() noexcept;
        int64_t _lowRamParkCheckedUnixMs{ 0 }; // when this window last read the free RAM (unix ms); the throttle above
        // Agentmaster (deactivate): resolve what parking `tab` would act on, WITHOUT acting or logging. On
        // true, `sessionId` / `info` / `pane` / `control` describe the session, its own leaf pane (the
        // connection whose WT_SESSION is the record's tabToken, else the tab's first terminal pane) and that
        // pane's current control. On false, `skipReason` says why (empty == not a managed live session at
        // all — nothing to say; non-empty == a reason worth logging). UI thread only. Never throws.
        bool _ResolveDeactivateTarget(const winrt::TerminalApp::Tab& tab,
                                      std::wstring& sessionId,
                                      std::optional<::Agentmaster::SessionInfo>& info,
                                      std::shared_ptr<Pane>& pane,
                                      winrt::Microsoft::Terminal::Control::TermControl& control,
                                      std::wstring& skipReason);
        void _WakeDeactivatedTab(const winrt::TerminalApp::Tab& tab); // the selection-funnel BELT: Start the parked connection of an INITIALIZED control sitting on a NotConnected connection. Deactivate no longer creates that shape (a parked tab now holds a never-initialized control that its first layout starts, like a restored tab), so this is a structural no-op today — a belt for any future path that leaves an initialized control parked on a never-started connection
        void _ScheduleSplashDismiss(); // Agentmaster (splash): start the deferred-dismiss watcher at the end of _OnFirstLayout — the restored tabs init LAZILY after, so dismissing there uncovers a blank window
        void _TickSplashDismiss(); // Agentmaster (splash): the watcher tick — dismiss the launch splash once the foreground terminal is connected AND the UI thread has been responsive ~1.5s (or a hard timeout)
        std::wstring _wid_NoThrow() const; // Agentmaster (splash/[startup]): the " [win <id>]" tag for log lines (empty until _windowId is set)
        bool _FocusClaudeSessionTab(const std::wstring& sessionId, bool bringWindowToFront); // Agentmaster (cross-window activate): select the session's tab IN THIS WINDOW (no fan-out); optionally foreground this window's HWND (the receiving half of the activate sink). Returns false on a miss.
        void _RestartClaudeSession(winrt::hstring sessionId); // Agentmaster (Triage Board / Explorer-tree "Restart session"): restart a managed session's connection in place — local first, then fan out to the hosting window (RestartSessionInOtherWindows), mirroring _ActivateClaudeSession
        bool _RestartClaudeSessionLocal(const std::wstring& sessionId, ::Agentmaster::RestartTurnChoice turnChoice = ::Agentmaster::RestartTurnChoice::Ask); // Agentmaster (cross-window restart): restart the session's tab IN THIS WINDOW via _restartPaneConnection (the NotConnected guard + _RestartManagedSession); the receiving half of the restart sink. turnChoice (HOOKS.md "Interrupted turns"): Ask = the tab menu's path (a turn the user interrupted is asked about HERE); a decided answer (another window asked, Telegram asked) restarts with it through _RestartPaneWithTurnChoice. Returns false when this window doesn't host the session's tab.
        // Agentmaster (MESSAGING.md §8.2 — TerminalPage.AgentMessaging.cpp): the receiving half of the Telegram bot's
        // window-hosted actions. Runs `action` on the session's tab when THIS window hosts it ("start" = start a
        // dormant tab's claude in place; "screen" = answer the terminal's visible text through `reply`; "markunread";
        // "rename" = `arg` is the new title, through _RenameClaudeSession (Rule #11); "refresh-tags" /
        // "refresh-favorite" = repaint after a remote store edit; MESSAGING.md §21.41's kPressEscAction = write ONE Esc and
        // kDeactivateAction = park the tab, each judged again here - DecideRemoteEsc / DecideRemotePark - and answered with a
        // RemoteEscResultWord / RemoteParkResultWord through `reply`; MESSAGING.md §21.47's kPressEnterAction = ONE Enter, only
        // on a prompt in the input box (DecideRemoteEnter), answered LATER by _AwaitRemoteEnterSubmit's read-back when it
        // pressed, at once otherwise). Also two non-bot words from other windows: the session
        // menu's (kSessionMenuDeactivateAction / kSessionMenuCloseAction, -> _RunSessionMenuScopeHere) and the two state
        // scopes' (kDeactivateIdleSessionAction / kDeactivateWaitingSessionAction: "Deactivate All Idle Tabs" / "Deactivate
        // All Waiting-for-you" answered "All windows", -> _DeactivateStateSessionLocal); and a launch dialog answered in another
        // window whose new tab belongs next to a tab of this one (kSidePanelNewSessionNextAction / kSidePanelForkNextAction, the
        // whole answer as the argument, -> _SidePanelLaunchNextToTabHere; SIDE_PANEL.md §2k).
        // Returns false, calling nothing, when this window does not host the session (the fan-out's other windows). UI
        // thread; never throws (Rule #18 inside).
        bool _RemoteSessionAction(const std::wstring& sessionId, const std::wstring& action, const std::wstring& arg, const std::function<void(std::wstring)>& reply);
        /// <summary>
        /// Agentmaster (MESSAGING.md §21.47, /enter): the READ-BACK after the Enter _RemoteSessionAction pressed on the prompt in a
        /// session's input box. Every kRemoteEnterPollMs it reads the box on this UI thread (RemoteEnterVerify): the prompt gone for
        /// kRemoteEnterGoneReads reads in a row is "submitted", a prompt still there after kRemoteEnterVerifyMs is "kept", an
        /// unreadable screen (the tab closing or parking) or a closed window is "pressed" (unverified). Then it closes the delivery
        /// gate the press took (kDeliveryGateEnterTag) and replies once, in BuildRemoteEnterReply's format.
        /// </summary>
        /// <param name="sessionId">The session whose box is read back.</param>
        /// <param name="pressedPrompt">The box's text at the press (the reference the reads are judged against, quoted by the answer).</param>
        /// <param name="reply">The bot's reply (its own copy: the bot's "no window answered" guard waits until this coroutine let it go);
        /// may be empty.</param>
        /// <remarks>
        /// The caller must have opened the gate with kDeliveryGateEnterTag and written the Enter; this coroutine owns both from then on
        /// - it closes the gate on every path, a throw included, before it replies (so the retry the answer invites finds the box
        /// free). It holds the page only WEAKLY across its waits (a strong reference lives one read, on this UI thread), so a window
        /// closed meanwhile is never destroyed by it on a pool thread. Never lets anything escape (a fire_and_forget escape is
        /// winrt::terminate): every failure is logged (Rule #18) and answered as "pressed".
        /// </remarks>
        winrt::fire_and_forget _AwaitRemoteEnterSubmit(std::wstring sessionId, std::wstring pressedPrompt, std::function<void(std::wstring)> reply);
        /// <summary>
        /// Agentmaster (MESSAGING.md §5.4 / D27 / §21.23): open a session the Telegram bot asked for — resume / fork / a new
        /// one — as a BACKGROUND tab of this window (no focus change: the user is at the phone, and the Sessions page's
        /// bulk-open latch _openClaudeTabInBackground is set around the call), and say what came of it. The seams run with
        /// _remoteLaunchInFlight set, so a refusal they would show as a dialog on the PC (no claude.exe, a refused preset) is
        /// recorded instead and becomes the answer.
        /// </summary>
        /// <param name="request">What the bot asked for (the engine routed it to this window).</param>
        /// <returns>The answer the bot is told (RemoteLaunch.h): Opened / AlreadyOpen with the session the tab hosts (and
        /// `fresh` when a new conversation opened in place of the asked one), else the refusal — NoFolder for a resume or a
        /// fork without its folder, ClaudeMissing, PresetRefused with the preset's words, Failed with what the PC knows.</returns>
        /// <remarks>
        /// UI thread. Never throws: a caught exception becomes a Failed answer (Rule #18 inside), because the sink hands
        /// this value to the bot, which waits for it. Pairs `[nav] remote launch …` with `[nav] remote launch done …`.
        /// </remarks>
        ::Agentmaster::RemoteLaunchOutcome _RemoteLaunch(const ::Agentmaster::RemoteLaunchRequest& request) noexcept;
        /// <summary>
        /// Agentmaster (MESSAGING.md §21.23): record why the remote launch in flight opened nothing, so _RemoteLaunch can
        /// answer with it — called by the launch seams at each refusal (the two prompts, and _LaunchClaudeSession's silent
        /// refusals). Only the FIRST refusal of a launch is kept: it is the cause, and what follows is its consequence.
        /// </summary>
        /// <param name="result">What refused (a RemoteLaunchResult other than Opened / AlreadyOpen).</param>
        /// <param name="detail">The PC's own words for it (plain text; "" when the result says it all).</param>
        /// <returns>True when a remote launch is in flight — the refusal was recorded, and the caller must NOT show its dialog
        /// (nobody may be at the PC); false otherwise (a launch the user started at the PC: the caller shows the dialog as
        /// before).</returns>
        /// <remarks>UI thread (the latch is UI-thread state). Never throws: a failed allocation keeps the dialog suppressed and
        /// the answer generic (Rule #18: logged).</remarks>
        bool _NoteRemoteLaunchRefusal(::Agentmaster::RemoteLaunchResult result, const std::wstring& detail) noexcept;
        /// <summary>
        /// Agentmaster (SESSIONS.md §9.14 — TerminalPage.AgentSessionsAi.cpp): the receiving half of the AI search's window
        /// and tab tools. Census: this window's strip (title, session, selected tab per tab). Resume / Fork: open the
        /// session as a tab HERE through the very seams a click runs (_ResumeSessionFromDisk; _ForkManagedSessionById for
        /// a session the registry knows, else _ForkSessionFromDisk), placed right after the requested tab (default: a
        /// fork after its source when the source is here, else the end of the strip), in the background unless the
        /// request asks for focus. Deactivate: park the session's tab when THIS window hosts it (the tab menu's
        /// Deactivate ▸ Deactivate Tab), answering handled == false otherwise.
        /// </summary>
        /// <param name="request">What the tool asked; the engine routed it here.</param>
        /// <returns>The outcome the model is told: what happened, the opened session and its position, or why not.</returns>
        /// <remarks>UI thread only (it reads and changes the strip). Never throws: every failure becomes an outcome with
        /// ok == false and a message (Rule #18 inside), because the caller waits for this answer.</remarks>
        ::Agentmaster::WindowToolOutcome _RunAgentWindowTool(const ::Agentmaster::WindowToolRequest& request) noexcept;
        // Agentmaster (MESSAGING.md §7.3 — /screen): the last `maxLines` lines of the session's terminal buffer as plain
        // text — what the owner would see on the screen — with trailing blank lines dropped. "" when this window does
        // not host the session, the tab is dormant, or the read threw (logged). UI thread.
        std::wstring _ReadScreenTextForSession(const std::wstring& sessionId, size_t maxLines);
        // Agentmaster (MESSAGING.md §21.24 — the Telegram card's 🖼 Screen Image): the session's live screen as a STYLED snapshot
        // (ScreenSnapshot.h: every cell's glyph, width and resolved colors, from TermControl::ReadScreenSnapshot), for the bot to
        // draw as a picture on a worker thread of its own. "" when this window does not host the session, the tab is dormant, or
        // the read threw (logged, Rule #18). UI thread; one viewport under the terminal's read lock.
        std::wstring _ReadScreenSnapshotForSession(const std::wstring& sessionId);
        void _ArchiveClaudeSession(winrt::hstring sessionId); // Agentmaster: archive (shut down + keep restorable) via the tab-close seam
        safe_void_coroutine _ConfirmAndCloseClaudeSessionsInFolder(winrt::hstring folder, winrt::hstring excludeId); // Agentmaster (the SINGLE folder-close confirm+close entry — Manager board/tree menu AND the WT tab-strip "Close ▸" submenu): show ONE confirm LISTING the tab titles, then _CloseClaudeSessionsInFolder. `excludeId` non-empty == "Other of Same Folder" (keep the clicked one open)
        void _CloseClaudeSessionsInFolder(winrt::hstring folder, winrt::hstring excludeId); // Agentmaster (board/tree "Close ▸ Of Same Folder" / "Other of Same Folder"): close every live managed session whose effective work dir == `folder`, SKIPPING `excludeId` when non-empty ("Other …" keeps the clicked one open) — local tabs directly (skip-confirm; _ConfirmAndClose… already showed the one confirm), remote ones fanned out via CloseSessionInOtherWindows
        bool _CloseClaudeSessionLocal(const std::wstring& sessionId); // Agentmaster (cross-window folder-close): close the session's tab IN THIS WINDOW (skip-confirm), the receiving half of the close-session sink. Returns false when this window doesn't host the session's tab.
        TerminalApp::Tab _RestoreArchivedSession(winrt::hstring sessionId, uint32_t insertPosition = static_cast<uint32_t>(-1)); // Agentmaster: re-launch (claude --resume / codex resume) an archived session — kind-aware; returns the created tab (null on gate/no-op) so the resume nav-END can log the actually-launched id. insertPosition: the 0-based strip slot for the tab (-1 = the end / Terminal's newTabPosition; the AI search's resume places it after a chosen tab, SESSIONS.md §9.14)
        void _AdoptExternalClaude(uint32_t pid, winrt::hstring cwd, bool fork); // Agentmaster (Fleet Observer): bring an EXTERNAL claude's conversation under management (fork==true => --fork-session into a NEW transcript [safe on a live external]; else --resume the same; fresh if none)
        // Agentmaster (PRESETS, HARNESSES.md §6.4): tell the user why a preset session did not start — no key,
        // no Base URL, or the picked preset was deleted. Buttons-only (XAML-Islands-safe), agentmaster-dark,
        // deduped by _presetLaunchErrorShowing so a burst of refusals shows one dialog. Never throws (the
        // body is contained; an escape from a fire_and_forget would terminate the app).
        //   message - the refusal reason (CompiledClaudeLaunch::error or the LaunchArgsForTarget error).
        winrt::fire_and_forget _PromptPresetLaunchError(std::wstring message);
        // Agentmaster (PRESETS): the snapshot a session relaunches with — its own stored launchArgs, else (for a
        // /clear successor, which runs in the SAME claude process as its predecessor) the predecessor's, walking
        // continuedFromId up to 8 hops. A /handover link is NOT followed: a successor launched on Default must
        // resume on Default, not inherit its origin's preset.
        //   sessionId - the session.
        // Returns the snapshot, or nullopt (the session launches on Default). UI thread or not: registry reads only.
        std::optional<::Agentmaster::LaunchArgs> _StoredLaunchArgsFollowingChain(const std::wstring& sessionId);
        // Agentmaster (PRESETS): the ONE launch-target decision every Claude launch seam makes. A non-empty
        // `token` (a menu pick: "@<presetId>" or a model id) takes a NEW snapshot; an empty one reuses the
        // snapshot of `inheritFromId` (the resumed / restarted / forked / handed-over-from session), if any.
        // Then it compiles for THIS launch (the Windows-tier values and the key are read now).
        //   token         - the menu pick ("" = none).
        //   inheritFromId - the session whose snapshot an empty token reuses ("" = none: Default).
        //   dir           - the launch directory (Per-directory env).
        //   settings      - the app settings.
        //   args          - receives the snapshot to store under the new session id (nullopt = Default).
        //   compiled      - receives the compiled launch (nullopt = the plain spawn).
        //   error         - receives the user-facing refusal reason.
        // Returns false when the launch must be REFUSED (the caller logs it, shows the notice, and spawns
        // nothing — a silent fallback would change the model and the account that pays for it).
        bool _ResolveLaunchForSpawn(const std::wstring& token, const std::wstring& inheritFromId, const std::wstring& dir, const ::Agentmaster::AppSettings& settings, std::optional<::Agentmaster::LaunchArgs>& args, std::optional<::Agentmaster::CompiledClaudeLaunch>& compiled, std::wstring& error);
        winrt::fire_and_forget _PromptClaudeMissing(); // Agentmaster (native-exe-only policy): the page-level "Claude Code (native) not found" notice — shown by the launch choke points (Restore/Resume/Fork/Adopt/Spawn) when EnsureClaudeAvailable() is false and the Manager tab's rich modal can't render (full-window page / tab / CLI). Idempotent via _claudeMissingPromptShowing (collapses a bulk loop to one dialog); no Re-check by design — the next attempt re-resolves.
        // Agentmaster (Codex managed-session support): launch / restore a codex.exe on a ConPTY as a
        // MANAGED tab, on the same path as Claude. Codex can't pin a session id (no --session-id), so
        // OUR minted id is the durable handle and the real rollout uuid (SessionInfo.codexSessionId,
        // filled by the Fleet Observer) is the `codex resume` target. Lifecycle + state only — no
        // injector / Autorunner (driving the Codex TUI is a later phase).
        void _SpawnCodexSession(winrt::hstring workingDir, winrt::hstring title, uint32_t insertPosition = -1); // fresh codex in a dir (insertPosition: -1 == end; a tab-context-menu spawn passes clickedIndex+1)
        TerminalApp::Tab _LaunchCodexSession(winrt::hstring workingDir, winrt::hstring title, std::optional<::Agentmaster::SessionInfo> restored, const std::wstring& forkFromCodexUuid = {}, uint32_t insertPosition = -1); // fresh, `codex resume <uuid>`, or `codex fork <uuid>` (all rollout-gated); returns the created tab; insertPosition threads tab placement (default -1 == end)
        void _AdoptExternalCodex(uint32_t pid, winrt::hstring cwd, bool fork); // bring an EXTERNAL codex's rollout under management (fork==true => `codex fork` into a NEW rollout [safe on a live external]; else `codex resume` the same; fresh if none)
        void _ReconcileManagedCodex(const std::wstring& sessionId, const ::Agentmaster::TabActivityRow& act); // fill codexSessionId + map the C2 turn-state onto a managed Codex record (UI-lane, per probe)
        std::wstring _ClaudeSessionForTab(const TerminalApp::Tab& tab); // Agentmaster: reverse-lookup _claudeTabs (which session, if any, hosts this tab)
        void _SyncManagerSelectionToTab(const TerminalApp::Tab& tab); // Agentmaster (Linked Lenses): on a tab switch, select that tab's managed session in the Manager lens, so opening the Manager page shows the session you were just in (no-op pre-startup / null tab / non-session tab)
        // Agentmaster (MGR-K1, 2026-10-23 — the user's "make selected but do not go to the tab as if user clicked it"): run
        // ONE launch the user started on the Agent Manager page. While the page is on screen (and no Sessions page covers it),
        // the new tab opens in the BACKGROUND (_openClaudeTabInBackground for that one launch), so the page stays where the
        // user is looking, and _FinishManagerPageLaunch then starts its claude in place and SELECTS the session on the page:
        // its board card, its tree row and Summary, the side panel's card, the tab's pill, and Home's "Jump back to <title>"
        // — exactly what a click on its card does. Off the page (a tab on screen) the launch runs unchanged: its tab opens in
        // front, as before. Before 2026-10-23 a page launch switched to the new tab and the page never selected it, so Home
        // offered no way back to the tab until the user switched tabs once.
        //   origin - what launched, for the [nav] line ("launch-bar", "board menu", "plus-card", "fork (board)", …).
        //   launch - the launch itself. Returns the id of the session whose tab it opened; "" when it opened none, or when its
        //            seam reports no id (Adopt, Codex) — then the id _NoteLaunchedSessionTab recorded during the launch is used.
        // Returns the opened session's id ("" = no tab opened: a gate, a refused preset, a cancelled question, a failure).
        // Throws what `launch` throws; the background flag and the in-flight latch are restored before the exception leaves.
        std::wstring _LaunchFromManagerPage(const std::wstring& origin, const std::function<std::wstring()>& launch);
        // The page half of a page launch, ONE low-priority dispatcher tick later — after the launch's own layout settle and
        // the launch bar's follow-ups (a resume or fork clears the box), so nothing below races them:
        //   1. start the new tab's claude IN PLACE (_ActivateDormantSession — the "Activate Tab" path: no focus change, the
        //      tab content's size, SetStarted) — a launch must start even though its tab is not shown;
        //   2. while the page is still on screen, select the session there (AgentManagerContent::SelectSession, the card
        //      click's path, whose lens push re-pills the tab, flips Home to the jump-back arrow and moves the side panel's
        //      selection) and scroll its card into view (BringSelectedIntoView). A user who left the page during that tick
        //      keeps the page's earlier selection (the tab-switch funnel already selected what they went to).
        // Logs `[nav] manager-page launch <sid8> (<origin>): started in place | not started here, selected on the page | the
        // page was left` — the e2e suite's oracle for this flow (flows/01 MGR-07).
        //   sessionId - the session the launch opened; origin - as passed to _LaunchFromManagerPage.
        // Never throws: a failure is logged (Rule #18); the tab exists either way and starts when the user enters it.
        void _FinishManagerPageLaunch(const std::wstring& sessionId, const std::wstring& origin);
        // Called by _LaunchClaudeSession and _LaunchCodexSession once the new tab is mapped to its session (_claudeTabs) and
        // wired (title, color, badge, dot): inside a page launch (_managerPageLaunchInFlight) it records the session for
        // _LaunchFromManagerPage; otherwise, when the new tab is this window's SELECTED tab — a launch from a tab's menu, from
        // the "+" card over a tab, a Sessions-page resume, Ctrl+Shift+D — it runs the Linked-Lenses sync
        // (_SyncManagerSelectionToTab) that the tab-switch funnel could not run: _InitializeTab selected the tab BEFORE it was
        // mapped, so the funnel found no session, the Agent Manager kept its previous selection, and Home later offered no
        // way back to the new tab (MGR-K1, measured on 0.8.0). A background open and a window restore change nothing here
        // (the tab is not the selected one; the sync is gated on a finished startup).
        //   tab - the new tab; sessionId - its session (a Claude id or a managed Codex handle).
        // Never throws: a failed sync is logged (Rule #18) and leaves the lens as it was.
        void _NoteLaunchedSessionTab(const TerminalApp::Tab& tab, const std::wstring& sessionId);
        void _BringManagerSelectionIntoView(); // Agentmaster (Linked Lenses): on showing the Agent Manager page, scroll the selected board card / tree row into view — the selection followed tab switches while the page was hidden, so it can be off-screen (no-op pre-startup)
        // Agentmaster (the SLOW TAB SWITCH stopwatch — TabManagement.cpp _OnTabSelectionChanged): the
        // three lap instants _ApplyAgentTabSelection stamps, so the funnel's [tab-switch-slow] breakdown
        // keeps its exact steps now that the steps live in the helper.
        struct AgentTabSelectionLaps
        {
            std::chrono::steady_clock::time_point afterOverlayFocus{}; // lap 2 ends: lens visibility + tag popups + flash + deactivated wake + summary + overlay focus
            std::chrono::steady_clock::time_point afterManagerSync{}; // lap 3 ends: pending-dots contrast + the Manager selection sync (a full lens rebuild when the Manager is on screen)
            std::chrono::steady_clock::time_point afterManagerReveal{}; // lap 4 ends: selection pill + the Manager's bring-into-view
        };
        // Agentmaster: EVERY Agentmaster reaction to what is now on screen — the Manager lens's on-screen
        // flag, the tag popups, the red flash (a visit), the Deactivated-tab wake, the summary refresh, the
        // overlay focus gate, the pending dots, the Linked-Lenses selection sync, the pill, and the Manager's
        // bring-into-view. ONE body shared by the tab-switch funnel (_OnTabSelectionChanged), _RemoveTab's
        // close-successor selection (which the funnel never sees — its _removing guard), and the Agent
        // Manager page's show (_ShowManagerPage). `tab` is the newly selected tab, or NULL when the Agent
        // Manager page is what just came on screen (every tab-keyed step then no-ops and the page-only steps
        // — the pill, the bring-into-view — run); `laps` (nullable) receives the stopwatch lap instants. UI
        // thread only. Exceptions: whatever a step lets escape propagates — exactly the exposure these steps
        // had inline in the funnel (most catch + log their own failures); the _RemoveTab and _ShowManagerPage
        // call sites wrap it so a failure there can never abort their own bookkeeping.
        void _ApplyAgentTabSelection(const winrt::TerminalApp::Tab& tab, AgentTabSelectionLaps* laps);
        void _ApplyBroadcastSettings(const ::Agentmaster::AppSettings& settings); // Agentmaster (cross-window settings broadcast): adopt GLOBAL settings changed in another window (cog Save / sort toggle) — update _appSettings + hand the Manager content the new settings (repaints the sort toggles + re-sorts). Runs on this window's UI thread (the engine sink marshals here)
        // Agentmaster (RENDERING.md — "Software rendering"): switch the whole process to CPU (WARP) or
        // GPU drawing NOW. It sets the process-wide TermControl override, so terminals initialized
        // later pick it up themselves, then re-points every terminal THIS window has already
        // initialized (every pane of every tab). Each window re-points only its own: the cog's Save
        // handler calls this for the saving window, _ApplyBroadcastSettings for every other one.
        // Call it only when the value CHANGED, because the re-point repaints each terminal and, on a
        // real change, rebuilds its device + swap chain.
        //
        // Parameters:
        // - enabled: true = draw on the CPU (WARP); false = the GPU (unless the profile's own
        //   `rendering.software` is on).
        // - reason: a short tag for the hooks.log `[render]` line ("cog" / "broadcast").
        // Never throws: a terminal that fails to re-point is logged (Rule #18) and the loop moves on.
        void _ApplySoftwareRenderingSetting(bool enabled, std::wstring_view reason) noexcept;
        // Agentmaster (RENDERING.md §4c, "Hidden tabs"): publish the GLOBAL off-screen policy from
        // _appSettings (pauseHiddenTerminals + HiddenTerminalReleaseDelayMs) to the Control DLL, then
        // re-apply it to every terminal of THIS window (every pane of every tab), so a terminal that is
        // already hidden adopts a new delay — or resumes drawing when the pause was switched off — at
        // once. The cog's Save handler calls it for the saving window, _ApplyBroadcastSettings for every
        // other one, ONLY when the policy changed (each re-apply takes a terminal lock).
        //
        // Parameters:
        // - reason: a short tag for the hooks.log `[render]` line ("cog" / "broadcast").
        // Never throws: a terminal that fails to re-apply is logged (Rule #18) and the walk moves on.
        void _ApplyHiddenRenderingSetting(std::wstring_view reason) noexcept;
        // Agentmaster (RENDERING.md §4c): the human-readable policy for the `[render]` log lines, from
        // _appSettings ("pause ON, GPU release after 60 s hidden", ...). Returns the text; can throw
        // std::bad_alloc only (callers log inside a try).
        std::wstring _HiddenRenderingPolicyText() const;
        std::wstring _ClaudeSessionForConnection(const winrt::Microsoft::Terminal::TerminalConnection::ITerminalConnection& conn); // Agentmaster: which managed session is BOUND to this connection (by tabToken == WT_SESSION) — archive on pane-close + re-point injector on restartConnection
        winrt::Microsoft::Terminal::TerminalConnection::ConptyConnection _BuildAgentConnection(const std::wstring& commandline, const std::wstring& dir, const std::wstring& title, const std::vector<std::pair<std::wstring, std::wstring>>& env, bool inheritCursor = false); // Agentmaster: the shared managed-agent ConPTY builder (commandline + cwd + child env + this window's AM_SESSION stamp) — behind _LaunchClaudeSession / _LaunchCodexSession (fresh pane => inheritCursor false) AND the in-place restart (reuses the pane buffer => inheritCursor true)
        std::wstring _ManagedSessionForConnection(const winrt::Microsoft::Terminal::TerminalConnection::ITerminalConnection& conn); // Agentmaster: which MANAGED session (Claude OR Codex) owns this connection, matched by connection IDENTITY across _claudeTabs (agent-agnostic; works for a Codex tab with no tabToken yet)
        bool _RestartManagedSession(const TerminalApp::TerminalPaneContent& paneContent, ::Agentmaster::RestartTurnChoice turnChoice = ::Agentmaster::RestartTurnChoice::KeepInterrupted); // Agentmaster: in-place "Restart session" for a managed Claude/Codex pane — rebuild the connection from the CURRENT conversation (resume, transcript/rollout-gated; never replay the launch commandline), swap it in, re-point the injector. turnChoice (HOOKS.md "Interrupted turns"): Uninterrupt takes back a user interrupt before the new claude starts (planned again here, held Start, _StartAfterInterruptRewind, CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1 in its env) and clears a fork's stop intent; StopContinuedTurn ("Restart interrupted") records the stop intent on the session and arms the fork stop watch on its new connection; LetTurnContinue ("Restart uninterrupted") clears a fork's stop intent; anything else restarts as before (and re-arms the fork stop watch for a session whose stop intent is recorded). Returns true if handled; false => not a managed agent (fall through to the upstream restart).
        // Agentmaster (HOOKS.md "API-error turns" — the API-ERROR REWIND, ApiErrorRewind.h). Three seams resume a conversation
        // whose turn may have died on an API error; each appends the one rewind line BEFORE a claude reads the transcript, and
        // never while a claude still runs it (that claude's exit would re-stamp the error as the active leaf).
        //   _StartAfterApiErrorRewind — the RESTART half. _RestartManagedSession planned a due rewind, opened `holders` (the
        //       claude.exe processes running the conversation) BEFORE ending the old claude, and swapped `newConn` in WITHOUT
        //       starting it. Off the UI thread: wait for every holder to exit (at most kApiErrorRewindExitWaitMs), append the
        //       line; then on the UI thread start `newConn` — only while it is still NotConnected: a tab closed or restarted
        //       again meanwhile has CLOSED it (ConptyConnection::Close moves even a never-started connection to Closed), and a
        //       start then would spawn a claude no pane shows; a tab torn out into another window keeps it NotConnected and
        //       still starts there. A holder that never exits or a failed append still starts the connection, un-rewound.
        //       The same wait serves THE BURIED TURN (HOOKS.md "Interrupted turns", situation D: a cut-off turn hidden under rows
        //       a resume waits at): with no API error to take back, its lines are appended when it is there.
        //       `sessionId` the conversation; `newConn` the held connection; `holders` may be null (nothing to wait for);
        //       `apiErrors` false leaves an API error where it is (AppSettings::resumeApiErrorTurns off).
        //       fire_and_forget: every step is guarded, since an escaped exception here is std::terminate (Rule #18).
        winrt::fire_and_forget _StartAfterApiErrorRewind(std::wstring sessionId, winrt::Microsoft::Terminal::TerminalConnection::ConptyConnection newConn, std::shared_ptr<::Agentmaster::ProcessExitWait> holders, bool apiErrors);
        //   _RewindApiErrorAfterExit — the DEACTIVATE half. The parked connection starts only when the tab is entered, so
        //       nothing is held: wait for the parked claude to exit off the UI thread, then append. A claude woken before the
        //       append is a live holder, and RewindApiErrorTail refuses rather than race it (logged; the next resume retries).
        //       `seam` names the caller in the log ("deactivate"); `apiErrors` as above, and the buried turn likewise. Never throws.
        winrt::fire_and_forget _RewindApiErrorAfterExit(std::wstring sessionId, std::shared_ptr<::Agentmaster::ProcessExitWait> holders, std::wstring seam, bool apiErrors);
        //   _RewindApiErrorBeforeRestore — the RESTORE half (_LaunchClaudeSession resuming a restored record: a window
        //       restore, a Sessions-page resume, a reopened closed session). No claude of this window runs the conversation,
        //       so the line is appended synchronously before the connection is built — and only for a record whose last
        //       known state says the turn was in flight or had failed (Error / midTurnAtRestore): a 600-tab window restore
        //       must not read 600 transcripts. Off with AppSettings::resumeApiErrorTurns. Logs every non-trivial outcome.
        //       With no API error there, a cut-off turn hidden under rows a resume waits at (situation D) is taken back, that
        //       setting or not, where CLAUDE_CODE_RESUME_INTERRUPTED_TURN is on: the reopened tab then goes on with it, as it
        //       does with any turn that was cut off.
        void _RewindApiErrorBeforeRestore(const ::Agentmaster::SessionInfo& restored, const ::Agentmaster::AppSettings& settings);
        // Agentmaster (AI_TITLES.md §14): `opening` = what the fork dialog gave (a Claude fork only): the title in place of
        // "<source> (fork)", and the first message. A default one changes nothing.
        bool _ForkManagedSessionById(const std::wstring& sourceId, uint32_t insertPosition = -1, const std::wstring& modelOverride = {}, std::wstring* forkedIdOut = nullptr, ::Agentmaster::ForkTurnChoice forkTurn = ::Agentmaster::ForkTurnChoice::Uninterrupted, const ::Agentmaster::SessionOpening& opening = {}); // Agentmaster (Triage Board / Explorer-tree "Fork session"): fork a managed session by id — the kind-aware fork shared with _DuplicateTab (Claude: `--resume <id> --fork-session`; Codex: `codex fork <rolloutUuid>`; both transcript/rollout-gated -> fresh). Opens the fork in THIS window (window-agnostic: reads the shared registry, no live tab needed). Returns false if the id isn't a known managed session. modelOverride: the launch-model picker's per-LAUNCH `--model <id>` pick (the fork dialog's lit pill) ("" = Default; Claude only — a codex fork takes no --model). forkedIdOut (optional): receives the NEW session's id ("" when no tab opened: the native-exe gate, a failed launch) — the AI search's fork tool reports it to the model (SESSIONS.md §9.14). forkTurn (HOOKS.md "Interrupted turns"): Interrupted arms the fork stop watch on the new session (a Claude fork only); interactive callers go through _ForkAskingAboutRunningTurn, which asks first

        // ===== INTERRUPTED TURNS (HOOKS.md "Interrupted turns"; AgentMaster/InterruptedTurns.h) — TerminalPage.AgentTurns.cpp =====
        // The user's request of 2026-10-22: a Restart of a turn the user interrupted asks whether to continue that turn (the
        // transcript gets one rewind line before the restarted claude starts), and a Fork of a session in the middle of a turn
        // asks whether the fork may continue that turn by itself or must be stopped (the fork's tab locked, ONE Esc pressed the
        // moment it starts running). The user's request of 2026-11-06: a Restart of a session in the middle of a turn asks the
        // fork's question for the restart — "Restart interrupted" (the same stop watch on the restarted claude) or "Restart
        // uninterrupted" (it carries on, as every restart let it).

        // What the restart question shows (built by _UninterruptQuestionFor from PlanInterruptRewind + the session).
        struct UninterruptQuestion
        {
            std::wstring sessionId; // the session the question is about (a restart that finds another one on the pane does not apply the answer)
            std::wstring title; // its title (the dialog quotes it)
            bool duringToolUse{ false }; // the Esc came during a tool call
            bool resendsPrompt{ false }; // the rewind lands on the user's prompt (sent again), else on a finished tool result
            std::wstring promptText; // resendsPrompt: the prompt's first line
            ::Agentmaster::AutoContinueAtRestart autoContinue{ ::Agentmaster::AutoContinueAtRestart::On }; // how CLAUDE_CODE_RESUME_INTERRUPTED_TURN stands where the session runs
            std::wstring autoContinueSource; // where that value came from (the dialog names a settings file that turns it off)
            // What the user ran after the interrupt (2026-12-15, ApiErrorRewind.h's THE ASIDES — 5e141ead's /login), as the dialog
            // lists it (DescribeAsidesForQuestion; "" = nothing): "Restart uninterrupted" moves it onto the dead branch too.
            std::wstring asides;
        };
        // Should a restart of `sessionId` ask? Only for a managed CLAUDE session whose active branch ends in a user interrupt
        // that Claude Code would continue after a rewind (PlanInterruptRewindForSession == Rewind). A non-trivial "no" is
        // logged ([interrupt-rewind] … not offered). Reads the transcript's tail (one small read): an explicit-action path only.
        //   sessionId — the session.
        // Returns the question, or nullopt when there is nothing to ask. Never throws (a failure is logged and means "no").
        std::optional<UninterruptQuestion> _UninterruptQuestionFor(const std::wstring& sessionId);
        // _restartPaneConnection's question (the tab menu's "Restart session", the restartConnection action, a dead pane's
        // Enter): when the pane hosts a managed Claude session with a turn to ask about, start the async question and return
        // true — its answer restarts THIS pane. Two questions, never both: a turn the USER interrupted (_UninterruptQuestionFor
        // → _AskUninterruptThenRestart) is asked first; else a turn the restarted claude would continue by itself
        // (_RestartTurnQuestionFor → _AskRestartTurnThenRestart). false: nothing to ask — restart as before.
        //   paneContent — the pane being restarted.
        // Returns true when a question is up. Never throws.
        bool _AskBeforeRestartIfInterrupted(const TerminalApp::TerminalPaneContent& paneContent);
        // Restart `paneContent` with a DECIDED turn choice: _restartPaneConnection's NotConnected guard, then
        // _RestartManagedSession(paneContent, turnChoice), and for a non-managed pane the upstream path (_restartPaneConnection).
        //   paneContent — the pane.
        //   turnChoice  — KeepInterrupted, Uninterrupt, StopContinuedTurn or LetTurnContinue (Ask behaves like
        //                 _restartPaneConnection: it asks).
        // Never throws past a logged catch.
        void _RestartPaneWithTurnChoice(const TerminalApp::TerminalPaneContent& paneContent, ::Agentmaster::RestartTurnChoice turnChoice);
        // The restart question's dialog (buttons only — the XAML Islands text-box rule does not apply), dark like every
        // Agentmaster dialog. Worded like the other two questions (the user's request of 2026-11-06: one pair of words for
        // every restart and fork): Primary = "Restart interrupted" (KeepInterrupted — the DEFAULT: a stray Enter must never
        // make an agent run again), Secondary = "Restart uninterrupted" (Uninterrupt), Close = Cancel (no restart).
        //   question — what to show.
        // Returns the dialog. Throws what XAML construction throws (callers are inside a try).
        winrt::Windows::UI::Xaml::Controls::ContentDialog _BuildUninterruptDialog(const UninterruptQuestion& question);
        // The answer the restart question's dialog came to: Primary → KeepInterrupted, Secondary → Uninterrupt, anything else
        // (Cancel, Esc, a dialog that could not be shown because another one was up) → nullopt = no restart at all. The ONE
        // mapping of both askers (_AskUninterruptThenRestart, _AskUninterruptThenFanOut), so the buttons can never mean two
        // things.
        //   result — the dialog's result.
        // Returns the choice, or nullopt. Never throws.
        static std::optional<::Agentmaster::RestartTurnChoice> _UninterruptChoiceFromDialog(winrt::Windows::UI::Xaml::Controls::ContentDialogResult result) noexcept;
        // Ask, then restart the pane (the local path). The pane is held weakly: a tab closed while the dialog is up restarts
        // nothing. fire_and_forget with a terminate-net (Rule #18).
        //   weakContent — the pane.
        //   question    — what to ask.
        winrt::fire_and_forget _AskUninterruptThenRestart(winrt::weak_ref<TerminalApp::TerminalPaneContent> weakContent, UninterruptQuestion question);
        // Ask HERE (the window the user clicked in), then hand the restart to the window that hosts the tab with the answer
        // (RestartSessionInOtherWindows). fire_and_forget with a terminate-net.
        //   question — what to ask (its sessionId is the session restarted).
        winrt::fire_and_forget _AskUninterruptThenFanOut(UninterruptQuestion question);
        // The RESTART half of the uninterrupt (the _StartAfterApiErrorRewind recipe): off the UI thread wait for the old
        // claude(s) to exit (at most kApiErrorRewindExitWaitMs — its exit re-stamps its own leaf), append the rewind line
        // (RewindInterruptTailForSession re-plans on the file as it is then), log, and start `newConn` on the UI thread while
        // it is still NotConnected. A failed append still starts the connection, un-rewound. fire_and_forget, guarded.
        //   sessionId — the conversation; newConn — the held connection; holders — may be null (nothing to wait for).
        winrt::fire_and_forget _StartAfterInterruptRewind(std::wstring sessionId, winrt::Microsoft::Terminal::TerminalConnection::ConptyConnection newConn, std::shared_ptr<::Agentmaster::ProcessExitWait> holders);

        // What the third question shows — the restart of a turn the restarted claude would continue by itself (built by
        // _RestartTurnQuestionFor from AssessRestartContinuation + the session).
        struct RestartTurnQuestion
        {
            std::wstring sessionId; // the session the question is about (a pane that hosts another one by the answer is restarted without it)
            std::wstring title; // its title (the dialog quotes it)
            bool resendsPrompt{ false }; // the restarted claude would send the last prompt again
            std::wstring rerunTool; // a tool call in flight the restarted claude runs again ("" = none)
            bool turnRunning{ false }; // the turn runs right now (the restart's shutdown cuts it), vs. a turn left unfinished on disk
            bool reforks{ false }; // the restart re-forks a never-messaged fork from its source (the log)
            std::wstring tailKind; // what the resumed transcript ends in (the log)
            // Situation B (2026-11-06): the turn died on an API error after output began — the restarted claude would wait at
            // it unless Agentmaster takes it back. The dialog quotes the error and says what "uninterrupted" does with the switch.
            bool apiError{ false };
            std::wstring errorText; // B: the error as Claude Code wrote it (its first line)
            std::wstring errorKind; // B: its `error` field ("server_error", "overloaded", … — the log)
            ::Agentmaster::AutoContinueAtRestart autoContinue{ ::Agentmaster::AutoContinueAtRestart::On }; // B: the switch for the restarted claude
            std::wstring autoContinueSource; // B: where that value came from (the dialog names a settings file that turns it off)
            // B: what the user ran after the error (2026-12-15, THE ASIDES — a /login after "Please run /login"), as the dialog
            // lists it (DescribeAsidesForQuestion; "" = nothing): both answers take the error back, so both move it aside. The
            // same for a cut-off turn hidden under it (situation D, asked as a plain unfinished turn).
            std::wstring asides;
        };
        // Should a restart of `sessionId` ask the third question? Only for a managed CLAUDE session whose restart would
        // continue a turn by itself (AssessRestartContinuation: CLAUDE_CODE_RESUME_INTERRUPTED_TURN on where it runs, and the
        // turn runs now — the session's state, or its fork source's for a never-messaged fork the restart re-forks — or the
        // resumed tail continues). A "no" is logged ([restart-question] <sid8> not asked: <why>). Reads the transcript's tail
        // and the settings files (small reads): an explicit-action path only. Callers ask _UninterruptQuestionFor FIRST.
        //   sessionId — the session.
        // Returns the question, or nullopt when there is nothing to ask. Never throws (a failure is logged and means "no").
        std::optional<RestartTurnQuestion> _RestartTurnQuestionFor(const std::wstring& sessionId);
        // The third question's dialog (buttons only, dark): Primary = "Restart interrupted" (StopContinuedTurn — the DEFAULT, as
        // in the other two questions: a stray Enter must never be what makes an agent run a turn), Secondary = "Restart
        // uninterrupted" (LetTurnContinue), Close = Cancel (no restart).
        //   question — what to show.
        // Returns the dialog. Throws what XAML construction throws (callers are inside a try).
        winrt::Windows::UI::Xaml::Controls::ContentDialog _BuildRestartTurnDialog(const RestartTurnQuestion& question);
        // Ask the third question, then restart the pane (the local path, _AskUninterruptThenRestart's recipe). The pane is held
        // weakly: a tab closed while the dialog is up restarts nothing; a pane that hosts another session by the answer (an
        // in-session /resume) restarts without the answer. fire_and_forget with a terminate-net (Rule #18).
        //   weakContent — the pane.
        //   question    — what to ask.
        winrt::fire_and_forget _AskRestartTurnThenRestart(winrt::weak_ref<TerminalApp::TerminalPaneContent> weakContent, RestartTurnQuestion question);
        // Ask the third question HERE (the window the user clicked in), then hand the restart to the window that hosts the tab
        // with the answer (RestartSessionInOtherWindows) — _AskUninterruptThenFanOut's recipe. fire_and_forget with a
        // terminate-net.
        //   question — what to ask (its sessionId is the session restarted).
        winrt::fire_and_forget _AskRestartTurnThenFanOut(RestartTurnQuestion question);
        // The answer the third question's dialog came to: Primary → StopContinuedTurn, Secondary → LetTurnContinue, anything
        // else (Cancel, Esc, a dialog that could not be shown because another one was up) → nullopt = no restart at all.
        //   result — the dialog's result.
        // Returns the choice, or nullopt. Never throws.
        static std::optional<::Agentmaster::RestartTurnChoice> _RestartTurnChoiceFromDialog(winrt::Windows::UI::Xaml::Controls::ContentDialogResult result) noexcept;

        // One interactive fork, captured so the question can be asked before it runs (the fork then runs exactly as the
        // call site would have run it).
        struct ForkLaunchRequest
        {
            std::wstring sourceId; // the session forked
            bool managed{ false }; // true: _ForkManagedSessionById (a session the registry knows); false: _ForkSessionFromDisk
            std::wstring dir; // _ForkSessionFromDisk: the working dir
            std::wstring title; // _ForkSessionFromDisk: the fork's base title ("" = derive one)
            std::wstring model; // the launch-model pick ("" = Default): the dialog's lit pill
            LaunchPlace place; // where the fork's tab opens, and which call site asked (the log)
            ::Agentmaster::SessionOpening opening; // what the fork dialog gave (AI_TITLES.md §14): the title, the first message
        };
        // What the fork question shows (built by _ForkTurnQuestionFor).
        struct ForkTurnQuestion
        {
            std::wstring title; // the source's title
            bool resendsPrompt{ false }; // the fork would send the last prompt again
            std::wstring rerunTool; // a tool call in flight the fork re-runs ("" = none)
            bool sourceRunning{ false }; // the source runs right now (vs. a turn left unfinished on disk)
            std::wstring tailKind; // what the source's transcript ends in (the log)
            // Situation B (2026-11-06): the source's turn died on an API error after output began — a fork would wait at it
            // unless Agentmaster takes it back (into the SOURCE's transcript). The dialog's "Fork uninterrupted" is then
            // ForkTurnChoice::TakeBackAndContinue and its "Fork interrupted" TakeBackAndInterrupt (the same take-back, then the
            // stop watch's Esc: a regular interrupt in place of the error).
            bool apiError{ false };
            std::wstring errorText; // B: the error as Claude Code wrote it (its first line)
            std::wstring errorKind; // B: its `error` field (the log)
            ::Agentmaster::AutoContinueAtRestart autoContinue{ ::Agentmaster::AutoContinueAtRestart::On }; // B / C: the switch where the fork runs
            std::wstring autoContinueSource; // B / C: where that value came from
            // Situation C (2026-11-06): the source's turn ended in the USER's interrupt — "Fork uninterrupted" takes it back
            // (TakeBackAndContinue), "Fork interrupted" is a plain fork (Uninterrupted: the interrupt is a regular one already).
            bool userInterrupt{ false };
            bool duringToolUse{ false }; // C: the Esc came during a tool call
            std::wstring promptText; // C: the prompt sent again (resendsPrompt), its first line
            // Situation D (2026-12-24): the source's cut-off turn is hidden under rows a resume waits at (ApiErrorRewind.h's THE
            // BURIED TURN). The dialog asks as for any unfinished turn, but both answers take back what hides it in the source's
            // file: "Fork uninterrupted" is TakeBackAndContinue, "Fork interrupted" TakeBackAndInterrupt.
            bool buriedTurn{ false };
            // B / C / D: what the user ran after the source's stop (2026-12-15, THE ASIDES), as the dialog lists it
            // (DescribeAsidesForQuestion; "" = nothing): the take-back leaves it out of the fork; the source keeps it.
            std::wstring asides;
        };
        // Should a fork of `sourceId` ask? Only for a Claude source with a transcript when CLAUDE_CODE_RESUME_INTERRUPTED_TURN
        // is on where the fork would run (ResolveClaudeAutoContinue) AND the fork would continue a turn by itself — the source's
        // tail continues (ClassifyResumeContinuationForSession) or the source is Running / NeedsApproval right now.
        //   sourceId — the session forked; dir — where the fork runs; title — its title for the dialog.
        // Returns the question, or nullopt. Never throws (a failure is logged and means "no").
        std::optional<ForkTurnQuestion> _ForkTurnQuestionFor(const std::wstring& sourceId, const std::wstring& dir, const std::wstring& title);
        // EVERY interactive fork goes through here (the tab menu, Ctrl+Shift+D, the board / tree / side-panel menus, the
        // Sessions page, the launch bar). A Claude session: the FORK DIALOG opens (_OpenForkDialog), which holds the question about
        // the source's turn when there is one (_ForkTurnQuestionFor) and forks with its answer. A Codex session forks at once (it
        // has no turn to ask about, no model to pick and no title of ours to suggest). Programmatic forks (the AI search's tool,
        // Telegram — which asks with its own buttons) call the fork seams directly with their answer.
        //   request — the fork as the call site would run it.
        // Never throws past a logged catch.
        void _ForkAskingAboutRunningTurn(ForkLaunchRequest request);
        // Run `request` with `forkTurn` (Uninterrupted / Interrupted / TakeBackAndContinue / TakeBackAndInterrupt): in this window,
        // at the slot its place names now, or handed to the window that hosts the tab it belongs beside
        // (_HandLaunchToHostingWindow). _openClaudeTabInBackground is set around the ONE open the way the place says, then the
        // matching fork seam runs.
        //   request — the fork; forkTurn — the answer.
        // Returns the NEW session's id ("" when no tab opened here). Throws what the fork seams throw (callers are inside a try).
        std::wstring _LaunchForkRequest(const ForkLaunchRequest& request, ::Agentmaster::ForkTurnChoice forkTurn);

        // ===== Agentmaster: the LAUNCH DIALOGS' page half (AI_TITLES.md §14; TerminalPage.AgentLaunchDialogs.cpp) =====
        // The user's request of 2026-12-25 gave "new session" and "fork session" a dialog each, always: the new-session card (the
        // "+" launcher, SIDE_PANEL.md §2e) and the fork dialog, both with a title box, three suggested titles, an optional first
        // message and the model / preset pills. What follows is where such a launch goes, what is left to do once its session
        // exists, and the fork dialog itself.

        // The strip slot a launch from `place` takes in THIS window, read now: right after the named tab, or right after the named
        // session's tab when this window hosts it, else the end.
        //   place   — where the launch goes.
        // Returns the slot (static_cast<uint32_t>(-1) = the end), or nullopt when ANOTHER window hosts the named session's tab: the
        // launch belongs there. Throws what the strip's IndexOf throws on a torn-down tree (callers are inside a try).
        std::optional<uint32_t> _LaunchSlotFor(const LaunchPlace& place);
        // Hand a dialog's launch to the window that hosts the tab it belongs beside (Engine.h RequestSessionActionInWindows; that
        // window runs _SidePanelLaunchNextToTabHere). Fire-and-forget, like the session menu's cross-window Deactivate / Close.
        //   place  — its besideSession names the tab.
        //   fork   — a fork of that session, else a new session.
        //   launch — the dialog's whole answer.
        // Throws std::bad_alloc.
        void _HandLaunchToHostingWindow(const LaunchPlace& place, bool fork, const ::Agentmaster::DialogLaunch& launch);
        // Start what the new-session card was launched with: a Claude session (with its title and first message), a Codex one, or a
        // shell, at `place` — in this window, or handed to the one that hosts the named tab.
        //   place  — where its tab opens.
        //   launch — kind, folder, model and opening.
        // Returns the new Claude session's id ("" for the other kinds, for a hand-over, and when no tab opened). Throws what the
        // launch seams throw.
        std::wstring _LaunchNewSessionAt(const LaunchPlace& place, const ::Agentmaster::DialogLaunch& launch);
        // The part of a dialog's first message that goes with the launch as Claude Code's own prompt: the whole message, or ""
        // when it must go through the session's queue instead — it waits for a turn the fork goes on with, or the command line cannot
        // carry it safely (SessionOpening.h OpeningMessageRidesCommandLine).
        //   opening — what the dialog gave.
        // Returns the prompt. Throws std::bad_alloc.
        static std::wstring _OpeningLaunchPrompt(const ::Agentmaster::SessionOpening& opening);
        // What is left of a dialog's launch once its session exists: the first message, when the command line could not carry it,
        // goes to the front of the session's queue and the paste pump types it in (after the turn a fork goes on with, when it
        // does); titles still being written are pointed at the session; a tab opened behind what is on screen is started when it has
        // a message to answer. No session (the launch was refused) = the titles are dropped and the typed text is put back, so the
        // dialog shows it again at its next open.
        //   sessionId — the new session ("" = no tab opened).
        //   opening   — what the dialog gave; a default one is a no-op.
        //   sent      — the message went on the launch's command line.
        //   forkOf    — a fork's source ("" = a new session): which dialog gets the text back.
        // Never throws (logged, Rule #18).
        void _FinishSessionOpening(const std::wstring& sessionId, const ::Agentmaster::SessionOpening& opening, bool sent, const std::wstring& forkOf) noexcept;
        // A menu's "Open New Session Here…" of a session: the new-session card at the pointer, on the folder the line's "Here" names
        // (the session's effective working folder, read now). A Codex session's line starts a Codex session at once instead, as it
        // always did: there is nothing to ask.
        //   sessionId — the session whose menu it was.
        //   place     — where the new tab opens.
        // Never throws (logged).
        void _OpenNewSessionHere(const std::wstring& sessionId, LaunchPlace place) noexcept;

        // Open the FORK DIALOG for `request` — the user's pick of 2026-12-25, "Today's dialog + title": centered over the dimmed
        // window, the rows (MESSAGE, TITLE, MODEL, PRESET) first, then the question about the source's turn with its explanation
        // (_ForkTurnQuestionFor; without one the short form: Fork and Cancel), then its answers. One dispatcher tick later, so the
        // menu that asked has given the keyboard back. A second open while it is up replaces it.
        //   request — the fork.
        // Throws std::bad_alloc; everything later is contained and logged.
        void _OpenForkDialog(ForkLaunchRequest request);
        // The open's second half, on its own dispatcher tick: build the dialog when needed, judge the source's turn, fill the dialog
        // for `request`, show it, and put the caret into the message box a tick later (a box that was never laid out can refuse it).
        //   request — _OpenForkDialog's.
        // Never throws: a failure is logged and the dialog closed again.
        void _ShowForkDialog(ForkLaunchRequest request) noexcept;
        // Build the dialog's elements once. Throws what XAML element creation throws (the open contains it).
        void _EnsureForkDialog();
        // Show what the dialog asks now: its title, the question's heading and explanation (whose words follow a typed first
        // message), and the answers. Throws what XAML property writes throw.
        void _RenderForkDialog();
        // Fill the MODEL and PRESET rows, the picked one lit. Throws as _RenderForkDialog.
        void _RenderForkDialogPills();
        // Stretch the dialog over the whole window and give its card the width the window leaves. Never throws (logged).
        void _PlaceForkDialog() noexcept;
        // One of the dialog's answers.
        enum class ForkDialogAnswer : uint8_t
        {
            None, // nothing (a key not armed)
            Interrupted, // "Fork interrupted", or the short form's "Fork"
            Uninterrupted, // "Fork uninterrupted"
            Cancel, // no fork
        };
        // Act on an answer: Cancel closes; a fork is judged once more first — the source may have finished its turn, or started one,
        // while the dialog stood open — and then runs (_LaunchForkRequest). A question that came up only now is shown instead of
        // forking. Never throws (logged; the dialog then stays open).
        //   answer — the answer.
        void _AnswerForkDialog(ForkDialogAnswer answer) noexcept;
        // Close the dialog and give the keyboard back. Idempotent.
        //   reason — why, for the [nav] line.
        // Never throws (logged).
        void _CloseForkDialog(std::wstring_view reason) noexcept;
        // Is the dialog up? Never throws (a failed read answers false).
        bool _ForkDialogIsOpen() const noexcept;
        // ~TerminalPage's step: stop everything of the dialog that could still run. Never throws.
        void _ShutdownForkDialog() noexcept;
        // The take-back of a fork (ForkTurnChoice::TakeBackAndContinue / TakeBackAndInterrupt), the half BEFORE the launch: take
        // back what stopped the fork SOURCE's turn — its API error (ApiErrorRewind.h RewindApiErrorTailForForkSource), else the
        // user's interrupt (RewindInterruptTailForForkSource), else the rows that hide its cut-off turn
        // (TakeBackBuriedTurnForForkSource) — in the source's transcript, a live source claude allowed (at rest, for the last), since
        // the fork reads the file once, at its start; logs the outcome.
        //   sourceId — the fork source ("" = a source with no transcript: the fork starts fresh, nothing to take back).
        // Returns the environment the fork's launch adds: CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1 (a settings file that sets the
        // switch still wins), so the fork continues the turn by itself (and the stop watch has a turn to stop, for
        // TakeBackAndInterrupt); empty for "". Never throws (a failure is logged and returns the switch anyway: the fork then
        // waits at the stop, as a fork without the take-back does).
        std::vector<std::pair<std::wstring, std::wstring>> _TakeBackStopForFork(const std::wstring& sourceId);
        // The take-back of a fork, the half AFTER the launch: start the new fork's claude in place one Low-priority tick later when
        // its tab is still dormant (a background fork — the Sessions page's row menu, a phone's fork, the AI search's) — the turn
        // is to go on (or be stopped by the watch) NOW, and the source's file must still carry the take-back when the fork reads
        // it (the source's claude re-stamps its own leaf at its exit). The _FinishManagerPageLaunch recipe; a fork already
        // started is left alone.
        //   forkedId — the new fork ("" = no tab opened: nothing to do).
        // Never throws.
        void _StartForkSoonAfterTakeBack(const std::wstring& forkedId);

        // ---- the FORK STOP WATCH (InterruptedTurns.h DecideForkTurnStop) ----
        // One watched fork — or one session restarted with "Restart interrupted" (the same watch, the same persisted intent:
        // the names say "fork" because forks came first). Per-CONNECTION state resets when the tab's connection changes (a
        // Restart / Deactivate gave it a new one): the watch follows whatever claude the tab runs.
        struct ForkTurnStopWatch
        {
            std::wstring seam; // what armed it: "fork", "restore", "restart", "restart interrupted", "deactivate" (the log)
            winrt::Microsoft::Terminal::TerminalConnection::ITerminalConnection connection{ nullptr }; // the connection the state below belongs to
            winrt::weak_ref<winrt::Microsoft::Terminal::Control::TermControl> lockedControl; // the control this watch made read-only (released on every end)
            bool lockTaken{ false }; // we set the read-only (a read-only the user set is never cleared)
            int64_t armedTickMs{ 0 }; // GetTickCount64 at the arm
            int64_t startedAtMs{ 0 }; // first tick that saw the connection Connected (0 = dormant so far)
            uint32_t claudePid{ 0 }; // the fork's claude.exe under the connection's shell (0 = not found yet)
            int64_t claudeStartUnixMs{ 0 }; // its creation time (the heartbeat's PID-reuse guard)
            int64_t nextPidLookupMs{ 0 }; // the next process-tree lookup (throttled to kForkTurnStopPidLookupMs)
            int64_t idleBoxSinceMs{ 0 }; // DecideForkTurnStop's idle-with-the-box-up stretch
            int64_t lastBoxProbeMs{ 0 }; // the last input-box read (throttled: a buffer scan, not needed every 100 ms)
            bool lastBoxUp{ false }; // what that read found: the input box on screen (Empty / Draft)
            int32_t presses{ 0 }; // Esc presses on this connection
            int64_t lastPressMs{ 0 };
            std::wstring lastStatus; // the heartbeat status last logged (transitions only)
        };
        std::unordered_map<std::wstring, ForkTurnStopWatch> _forkTurnStopWatches; // watched session id (a fork, or a session restarted interrupted) -> its watch (UI thread only)
        winrt::Windows::UI::Xaml::DispatcherTimer _forkTurnStopTimer{ nullptr }; // fast (100 ms) while a watched fork runs, slow (1 s) while all are dormant, stopped with none
        int64_t _forkTurnStopTimerIntervalMs{ 0 }; // the interval _forkTurnStopTimer was last given (avoids re-setting an unchanged one)
        // Arm (or re-arm) the watch for `forkId`: the session must be a live Claude session hosted in THIS window; a watch that
        // already exists keeps its state. Starts the timer.
        //   forkId — the fork's session id; seam — what armed it (the log).
        // Never throws past a logged catch.
        void _ArmForkTurnStop(const std::wstring& forkId, const std::wstring& seam);
        // Re-tune the timer to the watches (fast / slow / stopped).
        void _UpdateForkTurnStopTimer();
        // One tick over every watch: gather the facts (the control, its connection, the fork's claude and its heartbeat, the
        // input box, the registry), DecideForkTurnStop, act (lock at start, press Esc, end). UI thread; never throws.
        void _ForkTurnStopTick();
        // End `forkId`'s watch: release the lock we took, re-anchor a waiting fork-carry fill (its box was ours), and decide
        // whether the persisted stop intent (SessionInfo::stopForkedTurn) stays for the next start (a resume of the fork would
        // still continue a turn) or is cleared. Logs the outcome.
        //   forkId — the watch; outcome — the final action; detail — log text.
        void _EndForkTurnStop(const std::wstring& forkId, ::Agentmaster::ForkTurnStopAction outcome, const std::wstring& detail);

        // ---- the AUTOMATIC RESTART after a lost connection (HOOKS.md "Connection lost mid-response — the automatic restart";
        //      AgentMaster/ConnectionLostRestart.h; TerminalPage.AgentTurns.cpp) ----
        // The user's request of 2026-11-08: a session whose turn dies on "API Error: Connection lost mid-response. The response
        // above may be incomplete." — since 2026-11-10 any response Claude Code cut off ("The response stopped arriving", …:
        // IsCutOffResponseError), and any temporary API failure that outlived Claude Code's own retries ("… This is a server-side
        // issue, usually temporary …", "Repeated 529 Overloaded errors", "Connection error.", …: ClassifyAutoRestartError) after a
        // back-off of 1, 5 and 15 minutes — is restarted by the window that hosts its tab as "Restart uninterrupted"
        // (RestartTurnChoice::LetTurnContinue), with no question and no tab switch, so the turn simply goes on. One TRACK per
        // session this window is dealing with, from the first sight of its Error episode until the episode ends (the session
        // leaves Error) or, after a restart, until the API answers again, the continuation fails again, or the confirm window
        // passes. Since 2026-11-25 (the user's picks; ConnectionLostRestart.h "KEEP HEALING UNTIL IT WORKS"): one SERIES of
        // restarts per stretch of trouble, 30 s, 1, 2, 4, 8, then every 10 minutes (each up to 10 % shorter), for 6 hours; the
        // first heal wakes every other waiting session; an unsent draft is carried across; the plan shows on the tab badge and
        // the Telegram card (SessionInfo::autoRestart*), with Restart now and Stop; one toast, when it gives up. Since 2026-11-26
        // a FAILED SIGN-IN too ("Not logged in · Please run /login" and its family: AutoRestartErrorKind::SignIn), restarted only
        // once the shared Claude login changed (its file's write time: JudgeSignInLoginChange) at the sign-in pace (30 s … 30
        // minutes); until then it holds "for a sign-in", and a change after the error began wakes it at once.

        // Where a track stands. Every phase is re-judged on each registry change of the session and on each liveness tick
        // (_SweepConnectionLostRestarts), except Judging (its tail read is in flight) and Settled (final for the episode).
        enum class ConnectionLostRestartPhase : uint8_t
        {
            Declined, // the registry gate declined this Error episode (logged once): the switch is off, an adopted tab, no take-back, a stop intent the user recorded, the user's own Stop. A change (a setting turned on) re-judges it.
            Held, // the registry gate waits for a hold to pass: the user typing in the box, a delivery / draft fill / stop watch owning it, background work, or (a failed sign-in, 2026-11-26) a Claude login that has not changed since it failed. No toast meanwhile.
            Judging, // the transcript gate's tail read (PlanApiErrorRewindForSession) runs off the UI thread (_JudgeConnectionLostRestart).
            Waiting, // the series' step (or a wake slot) has not come yet (the registry gate's Wait; logged once with its length): the sweep restarts it once it has. The plan is published (the badge's countdown, the card's line).
            Settled, // the transcript gate said no for this episode, the series gave up after its 6 hours, or the session's own pane could not be found: nothing more until the episode ends (the give-up toast was shown).
            Restarted, // the restart ran; DecideConnectionLostRestartOutcome watches for the API to answer the continuation.
        };
        // One session's track.
        struct ConnectionLostRestartTrack
        {
            int64_t errorEpisodeMs{ 0 }; // SessionInfo::stateChangedAtUnixMs of the Error episode this track is about (a new episode starts a new track)
            ConnectionLostRestartPhase phase{ ConnectionLostRestartPhase::Held };
            std::wstring loggedReason; // the hold / decline / back-off reason last written to hooks.log (one line per change, not per notify)
            std::wstring errorUuid; // the transcript's error row the restart was made for (Restarted; the log)
            int64_t judgingSinceTickMs{ 0 }; // GetTickCount64 when the tail read started (Judging) — a read that never comes back is settled by the sweep
            int64_t restartedTickMs{ 0 }; // GetTickCount64 when the restart ran (Restarted) — DecideConnectionLostRestartOutcome's clock
            int64_t restartedUnixMs{ 0 }; // the wall clock at the restart (Restarted) — compared with SessionInfo::turnEndUnixMs and lastRealReplyUnixMs: what the new claude did since
            bool toastOwed{ false }; // the Running -> Error completion toast was HELD for this track: dropped when the restart heals AND when another try follows (the user's "toast only when it gives up"); shown only when the gate declines
            int64_t toastRunningSinceMs{ 0 }; // the Running-entry stamp the held toast carries (its "after <span>" clause; 0 = unseen)
            int64_t toastHeldTickMs{ 0 }; // GetTickCount64 when the toast was held (the "held N s" of the toast's log line)
            // 2026-11-25 (the KEEP HEALING design):
            bool userStopped{ false }; // the user pressed Stop (the badge's ✕, Telegram's ✋): the gate declines this episode, no toast (ConnectionLostRestartFacts::userStopped)
            bool restartNow{ false }; // the user pressed Restart now (the badge's ⟳, Telegram's 🔁): the gate skips the wait once (ConnectionLostRestartFacts::restartNow)
            bool ranSinceRestart{ false }; // Restarted: the watch saw the session Running / Needs approval since the restart (an Error after that is the continuation's own)
            int64_t typingHoldSinceTickMs{ 0 }; // GetTickCount64 when the "you are typing" hold began (0 = none): it holds kAutoRestartTypingHoldMaxMs at most, so a box the scan reads differently from the probe never holds the restart forever
            // 2026-12-21 (HOOKS.md "Background work at the error — continue in place"; the user's "Continue in place" with a judge):
            ::Agentmaster::BackgroundWorkVerdict workVerdict{ ::Agentmaster::BackgroundWorkVerdict::Unknown }; // the judge's verdict on the claude's background work for THIS episode (Unknown until its outcome came back; the gate holds meanwhile)
            bool workJudgeAsked{ false }; // the judge was asked for this episode (_AskBackgroundWorkJudge); its outcome comes back through _FinishBackgroundWorkJudge
            int64_t workJudgeAskedTickMs{ 0 }; // GetTickCount64 at the ask: a judge silent for kBackgroundWorkJudgeWaitMs is settled as MustNotInterrupt by the sweep
            std::vector<::Agentmaster::LiveBackgroundTask> liveWork; // the live background tasks the judge read: the continuation's context names them
            bool planInPlace{ false }; // the latest Wait / Go ruling's method was ContinueInPlace: what the plan, the log, Restart now's answer and the give-up toast say
            bool inPlace{ false }; // Restarted: this try was a continuation IN PLACE ("Continue" through the session link), not a restart (the log's words; the outcome rule is the same)
            bool continueSendInFlight{ false }; // Restarted + inPlace: the link's submit is out (_SendContinueInPlace) — the outcome waits for its answer, so a heal is never judged before the ledger knows the try
            bool linkRefused{ false }; // the session link did not take this episode's continuation (an old mod, a lost link): the gate reads the link as down for the episode and holds for the work instead
        };
        std::unordered_map<std::wstring, ConnectionLostRestartTrack> _connectionLostRestarts; // session id -> its track (UI thread only)
        // True only while _RestartAfterConnectionLost runs _RestartManagedSession (set and restored around that ONE synchronous
        // call, the _remoteLaunchInFlight idiom): a restart nobody asked for must not open a dialog — the user may not be at the
        // PC, and the user's request was "without opening a prompt". _PromptPresetLaunchError reads it and records the refusal
        // in _connectionLostRestartRefusal (logged; the session stays in Error for the user) instead of showing "This preset
        // can't start".
        bool _connectionLostRestartInFlight{ false };
        std::wstring _connectionLostRestartRefusal; // the refusal a seam recorded while _connectionLostRestartInFlight was set ("" = none)
        // The registry-change reaction: run the gate for one session this window may host, and move its track — open it on a
        // new Error episode of an error the restart heals, log a decline, a hold or a temporary failure's back-off once (a
        // decline or a hold also shows a toast a back-off held), start the transcript gate (Go), watch a restarted session
        // (Restarted), drop the track when the episode ends. Called by the tab-dot drain BEFORE _UpdateTabAgentDot, so a track
        // that starts judging or waiting here makes the same pass's Running -> Error toast wait
        // (_HoldToastForConnectionLostRestart), and by the sweep with a fresh read. Cheap for every other session (one map
        // lookup and a state test). UI thread.
        //   info — the session's record as the registry holds it now (a fresh read: the drain and the sweep never pass a snapshot
        //          older than their own hop).
        // Never throws (every failure is logged, Rule #18; the track then stays as it was).
        void _EvaluateConnectionLostRestart(const ::Agentmaster::SessionInfo& info);
        // The registry facts DecideConnectionLostRestart reads, gathered from the record and this window's state (its tabs,
        // its settings copy, the delivery gate, the draft swap / draft type-back / fork stop watch maps, the heartbeat; for a
        // temporary failure also its back-off from the process ledger and the Error episode's age; for a failed sign-in also the
        // Claude login file's write time — one attribute read, never its contents — and a wake slot when it moved after the
        // error began). The side-file probe of background work (two directory enumerations) runs only when `probeSideFiles` is
        // true, so a session whose gate stops earlier never touches the disk.
        //   info           — the session's record; the facts' errorMessage VIEWS info.errorMessage (keep `info` alive while
        //                    the facts are used).
        //   probeSideFiles — also read the session's subagent / tool-result side files (SubagentActivityUnixMs).
        // Returns the facts. Throws what the registry and the side-file read throw (callers are inside a try).
        ::Agentmaster::ConnectionLostRestartFacts _ConnectionLostRestartFactsFor(const ::Agentmaster::SessionInfo& info, bool probeSideFiles);
        // The TRANSCRIPT gate's read: PlanApiErrorRewindForSession off the UI thread (a tail read of up to 1 MiB, more only for
        // a long half-response), then _FinishConnectionLostJudge on the UI thread. The page is held weakly across the read: a
        // window closed meanwhile does nothing. fire_and_forget with a terminate-net (Rule #18).
        //   sessionId      — the session judged.
        //   errorEpisodeMs — the Error episode the read was started for (a finish for an older episode is dropped).
        winrt::fire_and_forget _JudgeConnectionLostRestart(std::wstring sessionId, int64_t errorEpisodeMs);
        // The UI-thread half of the transcript gate: re-run the registry gate on a FRESH read (the user may have typed, the
        // setting may have changed while the file was read; a back-off that is not over sends the track back to Waiting), then
        // DecideConnectionLostRestartFromPlan with this process's ledger and the registry's HTTP status (only for the plan's own
        // row: SameApiErrorText), then restart (_RestartAfterConnectionLost) or settle the episode; a held toast is shown
        // whenever the answer is "no restart". A finish for a track that moved on (another episode, another phase, gone) is
        // dropped.
        //   sessionId      — the session judged.
        //   errorEpisodeMs — the episode the read was made for.
        //   plan           — the take-back plan the read produced.
        // Never throws (every failure is logged and settles the episode, the held toast shown).
        void _FinishConnectionLostJudge(const std::wstring& sessionId, int64_t errorEpisodeMs, const ::Agentmaster::ApiErrorRewindPlan& plan);
        // THE RESTART: find the session's OWN pane — the one whose connection's WT_SESSION is the record's tabToken; a tab with
        // a single terminal pane is that pane — and restart it with RestartTurnChoice::LetTurnContinue through
        // _RestartManagedSession (the take-back held until the old claude exits, CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1, the
        // injector re-pointed). NEVER the tab's active pane and never the upstream restart: in a split tab the focused pane can
        // be the user's shell, which _RestartClaudeSessionLocal's path would restart. Notes the restart in the process ledger
        // BEFORE it runs. Logs the [nav] begin / end pair.
        //   sessionId — the session; info — its fresh record; plan — the plan that allowed the restart (its error row).
        //   why       — receives the refusal when no restart ran.
        // Returns true when the restart ran. Throws what the pane walk and the restart throw (the caller is inside a try).
        bool _RestartAfterConnectionLost(const std::wstring& sessionId, const ::Agentmaster::SessionInfo& info, const ::Agentmaster::ApiErrorRewindPlan& plan, std::wstring& why);
        // AFTER THE RESTART: DecideConnectionLostRestartOutcome on the session's record — healed (the turn runs again, or the
        // new claude already ENDED a turn out of Error — SessionInfo::turnEndUnixMs newer than the restart: drop the held toast,
        // give the Prompt Queue Runner back the mode the stop-on-error pause took, end the track), not healed (the confirm
        // window passed, or the continued turn ended in Error again: show the held toast with the session's current state, end
        // the track — a new error then starts its own track, a temporary failure on the next back-off step), gone (end the
        // track).
        //   sessionId — the session; info — its fresh record.
        // Never throws past a logged catch.
        void _CheckConnectionLostRestartOutcome(const std::wstring& sessionId, const ::Agentmaster::SessionInfo& info);
        // _EvaluateAgentNotification's question at a Running -> Error edge: is this window restarting that session by itself
        // (a track Judging, or Waiting out a temporary failure's back-off)? Then the toast is HELD on the track — the error is
        // not the user's to fix unless the restart fails — and the caller shows nothing.
        //   sessionId      — the session whose toast is due.
        //   runningSinceMs — the Running-entry stamp the toast would carry (kept for the late toast's "after <span>").
        // Returns true when the toast was held. Never throws (a failure is logged and returns false: the toast shows, as it
        // always did).
        bool _HoldToastForConnectionLostRestart(const std::wstring& sessionId, int64_t runningSinceMs);
        // Show the toast a track held, with `state` (what the session is NOW), through _FireAgentCompletionToast (the cog's
        // per-state switches, the focused-tab skip and the duplicate guard all apply), then clear the debt. A track with no
        // held toast does nothing.
        //   sessionId — the session; track — its track; state — the state the toast reports; why — the log's reason.
        // Never throws past a logged catch.
        void _ReleaseConnectionLostRestartToast(const std::wstring& sessionId, ConnectionLostRestartTrack& track, ::Agentmaster::SessionState state, std::wstring_view why);
        // The liveness tick's pass over every track (the scanner's ~2.5 s cadence, the _SweepAgentPendingToasts shape): re-run
        // _EvaluateConnectionLostRestart on a fresh read — a hold whose cause raises no registry change (fresh side files
        // aging out) is re-judged here, a temporary failure's back-off is timed here (nothing in the registry changes while it
        // runs), a restarted session's confirm window is timed here, a track whose session left the registry is dropped, and a
        // Judging track whose read never came back (2 minutes) is settled. A no-op with no tracks.
        // Self-marshals to the UI thread. fire_and_forget with a terminate-net (Rule #18).
        winrt::fire_and_forget _SweepConnectionLostRestarts();
        // ---- 2026-11-25: the KEEP HEALING design's window half (ConnectionLostRestart.h; HOOKS.md) ----
        // PUBLISH the automatic restart's plan on the session's record (SessionInfo::autoRestartDueUnixMs / autoRestartTry /
        // autoRestartSeriesEndUnixMs / autoRestartHold), so the tab badge's restart row and the Telegram card show it. Writes
        // through the NOTIFYING Update only when a field changes (once per step: the badge counts down from the due time itself),
        // so a plan re-judged every tick costs no registry churn. A zeroed plan (all 0 / "") clears it. UI thread.
        //   sessionId      — the session.
        //   dueUnixMs      — when the restart runs (wall clock; 0 = it does not wait for a time).
        //   tryNumber      — its number in the series (0 = no plan).
        //   seriesEndUnixMs — when the series gives up (0 = unknown).
        //   hold           — why it is held ("" = not held).
        //   inPlace        — 2026-12-21: the try continues the session in place (SessionInfo::autoRestartInPlace: "continues by
        //                    itself", "Continue now"); false for a restart or no plan.
        // Never throws past a logged catch (Rule #18; the badge then shows the previous plan until the next change).
        void _PublishAutoRestartPlan(const std::wstring& sessionId, int64_t dueUnixMs, int tryNumber, int64_t seriesEndUnixMs, std::wstring_view hold, bool inPlace = false) noexcept;
        // ---- 2026-12-21: BACKGROUND WORK AT THE ERROR — continue in place, or restart when the judge finds nothing to interrupt
        //      (ConnectionLostRestart.h "BACKGROUND WORK AT THE ERROR", BackgroundWorkJudge.h; HOOKS.md) ----
        // ASK THE JUDGE about the background work the session's claude still runs (RequestBackgroundWorkJudgment: the transcript's
        // live tasks, the pre-judgment, the cache, a hidden Sonnet call for each shell still unjudged), once per Error episode;
        // its outcome comes back on this window's UI thread (_FinishBackgroundWorkJudge). A judge refused (two already run) is asked
        // again at the next tick: the track's ask flag is cleared. UI thread.
        //   sessionId — the session; track — its track (the episode's); info — its fresh record (pid, heartbeat, title, error).
        // Never throws past a logged catch (Rule #18; the track then stays unasked and the next tick asks again).
        void _AskBackgroundWorkJudge(const std::wstring& sessionId, ConnectionLostRestartTrack& track, const ::Agentmaster::SessionInfo& info) noexcept;
        // THE JUDGE'S VERDICT, on the UI thread: stored on the episode's track (its live tasks with it, for the continuation's
        // context), logged once, and the gate re-run on a fresh record — the hold "judging its background work" then becomes a
        // restart (Restartable), a continuation in place (MustNotInterrupt with a live link) or a hold for the work. A verdict for
        // an episode that ended meanwhile is logged and dropped.
        //   sessionId — the session; errorEpisodeMs — the episode the judge was asked for; outcome — the judge's outcome.
        // Never throws past a logged catch.
        void _FinishBackgroundWorkJudge(const std::wstring& sessionId, int64_t errorEpisodeMs, const ::Agentmaster::BackgroundWorkJudgeOutcome& outcome) noexcept;
        // THE CONTINUATION IN PLACE, its UI-thread half (the transcript gate said go, DecideContinueInPlaceFromPlan): the track goes
        // Restarted with inPlace and the send in flight (so nothing judges or tries it again meanwhile), the plan is cleared, the
        // [nav] begin line is written, and the session link's `submit` {"Continue", ContinueInPlaceContext} goes from a worker
        // (_SendContinueInPlace). Nothing is restarted, ended or typed: the claude goes on with the turn while its background work
        // keeps running. UI thread.
        //   sessionId — the session; info — its fresh record; plan — the read that allowed it (its error row); track — its track.
        // Never throws past a logged catch (a failure settles the episode with the give-up toast).
        void _ContinueInPlaceAfterApiError(const std::wstring& sessionId, const ::Agentmaster::SessionInfo& info, const ::Agentmaster::ApiErrorRewindPlan& plan, ConnectionLostRestartTrack& track) noexcept;
        // The continuation's send, off the UI thread: Link::SharedSessionLink().Run(sessionId, command, kContinueInPlaceSubmitTimeoutMs)
        // — it blocks until the mod answers — then _FinishContinueInPlace on the UI thread. The page is held weakly across the send.
        // fire_and_forget with a terminate-net (Rule #18).
        //   sessionId — the session; errorEpisodeMs — its episode; errorUuid — the error row the try is for; command — the link
        //   command (BackgroundWakeLinkCommand of kContinueInPlacePromptText and the context).
        winrt::fire_and_forget _SendContinueInPlace(std::wstring sessionId, int64_t errorEpisodeMs, std::wstring errorUuid, ::Agentmaster::json::Value command);
        // The continuation's answer, on the UI thread. Submitted: the try is noted in the process ledger (its series' step, never
        // twice for one row — at the send's own time, so a reply after it counts as the heal), the [nav] end line is written, and
        // the outcome is judged at once on a fresh record (a fast reply may already be in). Not submitted (an old mod, a dropped
        // prompt, a lost link, a timeout): the track goes back to Held with the link marked refused for the episode — the gate
        // then holds for the work instead (never a restart that would end it) — and is re-judged.
        //   sessionId — the session; errorEpisodeMs — its episode; errorUuid — the error row; submitted — the mod took it;
        //   why — the reason when not ("" otherwise); tookMs — the send's time.
        // Never throws past a logged catch.
        void _FinishContinueInPlace(const std::wstring& sessionId, int64_t errorEpisodeMs, const std::wstring& errorUuid, bool submitted, const std::wstring& why, int64_t tookMs) noexcept;
        // The automatic restart GIVES UP on this episode (the series' 6 hours, a transcript-gate refusal, a refused restart, the
        // judge's read lost): logs why, settles the track, clears the published plan, drops a held completion toast and shows the
        // ONE give-up toast instead ("Stopped restarting by itself after N tries: <error>. It waits for you.") through the cog's
        // Error switch, the focused-tab skip and the Error toast throttle (one per error type per 5 minutes, app-wide). UI thread.
        //   sessionId — the session; track — its track (left Settled); info — its fresh record; why — the log's reason.
        // Never throws past a logged catch.
        void _AutoRestartGiveUp(const std::wstring& sessionId, ConnectionLostRestartTrack& track, const ::Agentmaster::SessionInfo& info, std::wstring_view why) noexcept;
        // The badge's ⟳ Restart now and Telegram's 🔁 Restart now (kAutoRestartNowAction): the planned automatic restart runs now
        // — the track's wait is skipped once (ConnectionLostRestartTrack::restartNow) and the gate re-judged at once; every other
        // check and the transcript gate still apply, a hold still holds. UI thread of the hosting window.
        //   sessionId — the session.
        // Returns the answer's word (MessagingSessionControl.h AutoRestartControlResultWord): "restarting", "held",
        // "nothing-planned" (no track waits in this window), "failed". Never throws (a failure is logged and answers "failed").
        std::wstring _AutoRestartNow(const std::wstring& sessionId) noexcept;
        // The badge's ✕ Stop auto-restart and Telegram's ✋ Stop (kAutoRestartStopAction): this Error episode becomes the user's —
        // the track declines it ("you stopped the automatic restart of this error"), the series is forgotten (the next error after
        // the user's own action starts a new one), the published plan is cleared, and a held toast is dropped (no toast: the
        // user knows). UI thread of the hosting window.
        //   sessionId — the session.
        // Returns "stopped", "nothing-planned" (no track waits in this window) or "failed". Never throws.
        std::wstring _AutoRestartStop(const std::wstring& sessionId) noexcept;
        // The unsent draft an automatic restart carries across (the user's "Always, safely"): the box read LIVE right before the
        // restart (_ReadInputBoxProbeForSession: a box read as empty carries nothing), else — an unreadable box — the draft the
        // last scan recorded, with the session's paste journal so its placeholders resolve. Regardless of carryDraftOnFork and
        // restoreDraftOnResume (the user's "Always"). UI thread.
        //   sessionId — the session.
        // Returns the capture (empty `rendered` = nothing to carry). Never throws (a failure is logged and carries nothing — the
        // draft then stays the remembered one on the record, never lost).
        ForkDraftCapture _CaptureDraftForAutoRestart(const std::wstring& sessionId) noexcept;
        // Is the user TYPING in the session's box right now? A readable box whose text differs from the draft the last scan
        // recorded (both through NormalizePromptTextForCompare). The automatic restart's one draft hold (the draft itself is
        // carried). UI thread; reads the buffer — only for a session the gate would restart now.
        //   info — the session's fresh record.
        // Returns true while the box is changing. Never throws (a failure reads as "not typing": the draft is carried anyway).
        bool _AutoRestartBoxChanging(const ::Agentmaster::SessionInfo& info) noexcept;

        // ===== Agentmaster (HOOKS.md "Background work a restart stopped — the wake"; TerminalPage.AgentBgWake.cpp) =====
        // A turn can end while background work it started still runs; a restart ends that work with its claude, and the resumed
        // claude's notice ("… didn't finish before the previous session ended") wakes nothing. Each window WATCHES every claude
        // it starts again on its session's own conversation, reads Claude Code's verdict from the transcript once that claude
        // runs (BackgroundWorkWake.h), and — when the stopped work is its last turn's and nothing went on by itself — sends the
        // session "Resume" through the agentmaster-link mod, with what stopped as a system-reminder. One watch per session.
        struct BackgroundWakeWatch
        {
            std::wstring seam; // how the claude came back: "resume" (a reopened window's tab or a resume) / "restart" / "deactivate" (the context's words, the log)
            uint64_t generation{ 0 }; // which arm made it (_bgWakeLastGeneration): a read started for an older arm of the same session is dropped
            int64_t armedUnixMs{ 0 }; // wall clock of the arm (the log)
            int64_t startedUnixMs{ 0 }; // wall clock when its connection started (0 = still dormant, waiting in _bgWakeDormant): the notices' lower bound
            int64_t startedTickMs{ 0 }; // GetTickCount64 at that start: the notice wait (kBgWakeNoticeWaitMs)
            int64_t wakeTickMs{ 0 }; // GetTickCount64 when the Wake verdict was read (0 = none yet): the rest wait
            int64_t firstReadSize{ -1 }; // the transcript's size at the watch's FIRST read (-1 = none yet): later reads reach back past what it grew since, so later writes never push the notice out of reach
            int64_t lastReadSize{ -2 }; // the transcript's size at the last read (-2 = never read): a read happens only when it changed
            std::vector<::Agentmaster::StoppedBackgroundTask> tasks; // the Wake verdict's stopped work (empty until it is read)
            bool reading{ false }; // a worker reads its transcript now (one read at a time)
            bool sending{ false }; // the link command is in flight (the watch ends with its answer)
        };
        std::unordered_map<std::wstring, BackgroundWakeWatch> _bgWakeWatches; // session id -> its STARTED watch, the ones the sweep works on (UI thread only)
        // Session id -> a watch ARMED for a tab whose claude has not started yet (a reopened window's dormant tabs: one per Claude
        // tab, ~700 in a big fleet; a parked tab until its next visit). Kept apart so the sweep never walks them and never hops to
        // the UI thread for them: _BgWakeNoteStarted moves one into _bgWakeWatches when its tab starts. One that never starts
        // stays until a later arm of its session replaces it or the window closes (a few hundred bytes each). A session is in at
        // most one of the two maps (every arm erases it from both first). UI thread only.
        std::unordered_map<std::wstring, BackgroundWakeWatch> _bgWakeDormant;
        uint64_t _bgWakeLastGeneration{ 0 }; // the last arm's number (UI thread only): each arm takes the next one, so a re-arm's watch never takes an older read's verdict
        // _bgWakeWatches.size() (the STARTED watches only), readable from the scanner's thread: the liveness tick's sweep hops to
        // the UI thread only while a started watch exists (every window would otherwise pay a dispatcher hop every ~2.5 s for
        // nothing, and a reopened window's dormant arms would make that every tick of the run). Written on the UI thread after
        // every insert into and erase from _bgWakeWatches.
        std::atomic<size_t> _bgWakeWatchCount{ 0 };
        // ARMS the wake's watch for a claude this window starts (or will start, a dormant tab) on the session's OWN conversation —
        // called by the seams that build such a start: _LaunchClaudeSession's resume (a reopened window's tab, a Sessions-page
        // resume, the AI search's and Telegram's), _RestartManagedSession's resume (a Restart, the automatic restart, the banner's
        // Enter) and _DeactivateManagedTab's park. Never for a fork, a re-fork, an attach or a fresh conversation (the callers
        // check: their notices would be the source's, or there is nothing to stop). A second arm replaces the first wherever it
        // waits (the newer start is the one that matters; a read in flight for the old one is dropped by its generation). A no-op
        // while the cog's switch (AppSettings::wakeAfterStoppedBackgroundWork) is off. UI thread.
        //   sessionId — the session.
        //   seam      — "resume" (_LaunchClaudeSession: a reopened window's tab or a resume) / "restart" / "deactivate".
        //   startsNow — true when the connection starts right away (a Restart's in-place swap): the watch goes straight to the
        //               sweep. False for a tab whose control starts later: the watch waits in _bgWakeDormant, costing the
        //               liveness tick nothing, until _BgWakeNoteStarted moves it over with its clocks started.
        // Never throws (a failure is logged; no watch means no wake, as before the feature).
        void _ArmBackgroundWorkWake(const std::wstring& sessionId, std::wstring_view seam, bool startsNow) noexcept;
        // The session's control STARTED its connection (the _TrackSessionStartedOn seam: the first layout of a restored or parked
        // tab, or a control already started): the session's dormant watch, if one waits, starts its clocks now — the new
        // claude's notices are stamped after this — and moves into _bgWakeWatches, where the sweep reads for it. A no-op for a
        // session with no dormant watch (none armed, or a Restart's, which started at its arm). UI thread. Never throws (a
        // failure is logged; the watch is then lost and the session not woken, as before the feature).
        //   sessionId — the session.
        void _BgWakeNoteStarted(const std::wstring& sessionId) noexcept;
        // The liveness tick's pass over the STARTED watches (the scanner's ~2.5 s cadence; the dormant ones are never walked):
        // drops a watch whose session closed, whose switch went off or whose wait ran out; reads a watch's transcript on a worker
        // while it waits for Claude Code's notice (only when the file grew); and sends the wake once the session rests. Returns
        // at once with no started watch (one atomic load, no UI hop).
        // Self-marshals to the UI thread. fire_and_forget with a terminate-net (Rule #18).
        winrt::fire_and_forget _SweepBackgroundWorkWakes();
        // Reads one watch's transcript on a worker (PlanBackgroundWakeForTranscript; the size gate first) and applies the plan on
        // the UI thread (_FinishBackgroundWakeRead). The watch is marked `reading` by the caller. `this` is reached only through
        // the weak reference after the first suspension (the window may close while the file is read).
        //   sessionId       — the session.
        //   generation      — the watch's arm (BackgroundWakeWatch::generation): the finish applies only to that arm's watch.
        //   startedUnixMs   — the watch's start (the notices' lower bound).
        //   firstReadSize   — the size the watch's first read saw (-1 = this is the first): the read reaches back past the growth.
        //   lastReadSize    — the size the last read saw (-2 = never): an unchanged file is not read again.
        //   forSend         — true for the final read right before the send: a Wake plan then sends at once from the worker.
        // fire_and_forget with a terminate-net (Rule #18): a failure hands the watch back as unreadable (its timeouts end it).
        winrt::fire_and_forget _ReadBackgroundWorkWake(std::wstring sessionId, uint64_t generation, int64_t startedUnixMs, int64_t firstReadSize, int64_t lastReadSize, bool forSend);
        // Applies a read's plan to the watch (UI thread): WaitForNotice keeps waiting; Wake stores the stopped work and starts the
        // rest wait (logged once); every other verdict ends the watch with a [bg-wake] line naming why the session was not woken
        // (the notice's ids in it). A read for the send that still says Wake has already sent: the watch ends with the send's line.
        // A result for an older arm of the session (the watch was re-armed while the file was read), or for a watch dropped
        // meanwhile, is not applied: the new arm reads for itself — but a send that went out still gets its line.
        //   sessionId  — the session; generation — the arm the read was started for.
        //   plan       — the plan; size — the file's size at the read (-1 = unreadable).
        //   forSend    — the read was the send's final check.
        //   sendNote   — forSend + Wake: the send's outcome for the log ("" otherwise).
        // Never throws past a logged catch.
        void _FinishBackgroundWakeRead(const std::wstring& sessionId, uint64_t generation, const ::Agentmaster::BackgroundWakePlan& plan, int64_t size, bool forSend, const std::wstring& sendNote) noexcept;
        void _DetachClaudeTabForMove(const winrt::com_ptr<Tab>& tab); // Agentmaster (cross-window move): a Claude tab is moving to ANOTHER window (tear-out / moveTab) — evict this window's per-window binding (NOT the injector/live) so teardown can't archive a session now alive elsewhere; the destination re-homes it
        void _DetachClaudePaneForMove(const winrt::com_ptr<Tab>& tab, const std::shared_ptr<Pane>& movingPane); // Agentmaster (cross-window move, pane-level): the movePane-to-window case — evict only if the LEAVING pane is the session's bound (first-terminal) pane; the tab may survive with its other panes
        void _RenameClaudeSession(winrt::hstring sessionId, winrt::hstring title); // Agentmaster: Explorer-tree rename -> registry title (persist) + retitle the session's tab
        // Agentmaster (AI_TITLES.md §13 — the user's request of 2026-12-24: "In all places that allow Rename (via menu context), I
        // want below a Rename Automatically which will use the title auto-naming we have and set a title for us"): THE action
        // behind every menu's Rename Automatically — ask the AI titles for a new title of this session (RequestAiRetitle, the
        // engine of Telegram's /retitle). Returns at once: the title pulses until the job ends (_OnAiRetitleChanged), and why a
        // title was kept is in hooks.log only (the user's pick, "Only the log"). A session with no conversation yet is named by
        // its first prompt instead. Works for a running, parked or closed session of any window: only its transcript is read.
        //   sessionId - the session; "" does nothing (a tab whose session went away while its menu was open).
        //   where     - the menu it came from, for the [nav] trail ("tab menu", "session menu", "sessions page").
        //   onDisk    - what the Sessions page's row shows of the session, for one the registry has no record of (a transcript
        //               Agentmaster never opened); null everywhere else, where a missing record means the session is gone.
        // Without a claude.exe the app's "not found" notice shows instead: the title is written by Claude Code itself.
        // UI thread only. Never throws: a failure is logged (Rule #18) and the session keeps its title.
        void _RenameSessionAutomatically(const std::wstring& sessionId, std::wstring_view where, const ::Agentmaster::AiRetitleOnDisk* onDisk = nullptr) noexcept;
        // Agentmaster (AI_TITLES.md §13): a retitle of `sessionId` was queued or has ended, somewhere in the process (this
        // window's listener, hopped to its UI thread). Reads which of the two holds NOW and brings every surface of this window in
        // line: the tab, the side panel's cards, the Sessions page's row. At the end the new title goes in first and the pulse
        // stops in the same tick, so nobody sees the old title at rest. The Agent Manager page never pulses (the user's "not on
        // agent manager tab"): its board and tree take the new title from the registry like any rename.
        //   sessionId - the session whose retitle began or ended.
        // Never throws: each surface is contained on its own (Rule #18), so one failing never leaves another pulsing.
        void _OnAiRetitleChanged(const std::wstring& sessionId) noexcept;
        // Agentmaster (AI_TITLES.md §13): make the tabs of this window pulse for exactly the sessions being renamed now: start the
        // tab hosting one, stop every tab whose session's retitle ended (_aiRetitlePulsingTabs). Cheap with nothing going on: one
        // lock and an empty list. UI thread only. Never throws (logged; the next change corrects a tab this one missed).
        void _ApplyAiRetitlePulses() noexcept;
        void _SyncClaudeTitleFromTab(const TerminalApp::Tab& tab); // Agentmaster: a Claude tab rename -> mirror back into the registry title (the one title)
        void _SyncClaudeTabTitleFromRegistry(const std::wstring& sessionId); // Agentmaster (cross-window rename, Rule #11): the registry-observer reaction — re-pin THIS window's hosting tab to the CURRENT registry title (read fresh, never a stale captured value); UI thread; equality- + latch-guarded, map-miss no-op
        void _SetClaudeTabTextPinned(const winrt::com_ptr<Tab>& tabImpl, const winrt::hstring& title); // Agentmaster (Rule #11): pin a tab title from a registry-driven source WITHOUT bouncing back into the tab->registry mirror (the _pinningClaudeTabTitle latch makes the synchronous _UpdateTitle re-entry a no-op)
        bool _pinningClaudeTabTitle{ false }; // Agentmaster: true while WE programmatically pin a Claude tab's title (registry->tab); makes the synchronous _SyncClaudeTitleFromTab re-entry skip the write-back so the two sync directions can't ping-pong (the /clear re-home title-swap + [Unknown] notify flood)
        void _ApplyDirColorToTab(const TerminalApp::Tab& tab, const std::wstring& dir); // Agentmaster: paint a tab from its working dir's persisted/auto color
        void _ApplyDirColorToTabs(const std::wstring& dir, const std::optional<std::wstring>& colorHex); // Agentmaster: recolor every live tab whose session's color-KEY dir matches (mode-aware: the cwd, or the inferred dir under InferredWorkingDirectory)
        void _ApplySessionTabColor(const TerminalApp::Tab& tab, const std::wstring& sessionId, const std::wstring& dir); // Agentmaster (tab color modes): THE mode-aware paint seam every managed-tab launch/restore/bind routes through — per-dir (default), per-session (Individual: deals + persists the session's own color), or per-INFERRED-dir
        void _ReapplyManagedTabColors(); // Agentmaster (tab color modes): repaint every hosted managed tab per the CURRENT AppSettings::tabColorMode (cog Save + cross-window broadcast — the _RefreshFlashRingBrush idiom)
        void _OnClaudeTabColorChanged(const TerminalApp::Tab& tab); // Agentmaster: user changed a tab color -> persist per the ACTIVE color mode (dir map + same-key fan-out; Individual writes the session record alone, no fan-out)
        winrt::Windows::Foundation::IAsyncAction _ArchiveAndCloseClaudeTab(TerminalApp::Tab tab, std::wstring sessionId, bool skipConfirm); // Agentmaster: confirm -> archive bookkeeping -> close
        void _ArchiveWindowSessionsOnTeardown(); // Agentmaster (lifecycle gap #1): on window close/quit, archive this window's live sessions (live=false + unbind injector -> claude.exe exits) so they don't linger as phantom cards / orphaned processes
        // Agentmaster (FAVORITES.md §4a — "closing a tab never wakes a dormant one"): would SELECTING this
        // tab start a process that is not running yet? True when any of its terminal panes still sits on a
        // never-started connection (ConnectionState::NotConnected) — a window-restored tab spawns its
        // claude.exe / shell lazily on its first layout, a Deactivated tab is woken by the selection funnel.
        // False for non-terminal tabs (Settings) and for started/ended panes. UI thread; never throws.
        bool _TabSelectionWouldStartProcess(const TerminalApp::Tab& tab);
        // Agentmaster (FAVORITES.md §4a): the tab _RemoveTab should focus after the FOCUSED tab closed —
        // upstream's pick (`preferred`) when selecting it starts nothing, else the most-recently-used
        // (MRU mode) / nearest (in-order) tab that starts nothing (the pure AgentMaster/TabCloseSuccessor.h
        // rule), so a close can never spawn another session's claude.exe as a side effect. Logs
        // [close-successor] when it overrides upstream. When EVERY remaining tab would start something it
        // returns `preferred`, and _RemoveTab shows the Agent Manager page instead of selecting it (the page
        // took over the no-wake harbor the pinned Manager tab used to be). UI thread; never throws (falls
        // back to `preferred`).
        winrt::TerminalApp::Tab _PickCloseSuccessorTab(const winrt::TerminalApp::Tab& preferred, uint32_t closedSlot, bool mruMode);
        // Agentmaster (permanent remove — record-only, transcript on disk KEPT): the trash-icon seam
        // beside Archive everywhere it appears (close dialog, Manager menus, Archive page). Archive keeps
        // the session restorable; this DROPS the Agentmaster record. _RemoveSessionRecord does the shared
        // bookkeeping (registry Remove + persist + clear this window's maps + strip the id from SAVED
        // (non-live) window records); _DeleteClaudeSession is the UI seam (closes a live tab here; refuses
        // a session still running in ANOTHER window — Rule #7; removes an archived one);
        // _StripSessionFromSavedWindows prunes dangling tab refs so a reopen can't resurrect it.
        void _DeleteClaudeSession(winrt::hstring sessionId);
        void _RemoveSessionRecord(const std::wstring& sessionId);
        void _StripSessionFromSavedWindows(const std::wstring& sessionId);
        void _SettleTabStripLayout(); // Agentmaster: commit the strip's item->container mapping synchronously after a TabItems() mutation (a belt; see TerminalPage.AgentEngine.cpp)
        // Agentmaster: the POINTER-OWNED tab reorder/tear-out gesture (the native-MUX-drag
        // replacement — the drag-AV resolution; implementation + rationale in
        // TerminalPage.AgentEngine.cpp, pure decision math in AgentMaster/TabDragMath.h):
        void _WireTabReorderGesture(); // AddHandler(handledEventsToo) the pointer events on the TabView, once from Create()
        void _TabReorderOnPressed(const winrt::Windows::UI::Xaml::Input::PointerRoutedEventArgs& e); // arm on a left-press over a draggable tab header
        void _TabReorderOnMoved(const winrt::Windows::UI::Xaml::Input::PointerRoutedEventArgs& e); // threshold -> activate; active -> update caret/auto-scroll
        void _TabReorderOnReleased(const winrt::Windows::UI::Xaml::Input::PointerRoutedEventArgs& e); // commit (reorder / tear-out) or disarm a plain click
        void _TabReorderOnCaptureLost(const winrt::Windows::UI::Xaml::Input::PointerRoutedEventArgs& e); // external capture loss cancels (our own release is guarded by the reset-first order)
        void _TabReorderActivate(const winrt::Windows::UI::Xaml::Input::PointerRoutedEventArgs& e); // capture the pointer + lift the tab + arm Esc/auto-scroll
        void _TabReorderUpdate(const winrt::Windows::Foundation::Point& pos); // decide slot + caret + edge auto-scroll (shared by Moved + the timer tick)
        void _TabReorderCommitRelease(const winrt::Windows::Foundation::Point& pos); // classify the release: reorder via _TryMoveTab, or tear out via _sendDraggedTabToWindow
        void _TabReorderCancel(const wchar_t* reason); // end without any mutation (Esc / capture loss / tab vanished)
        void _TabReorderReset(); // common teardown: flags first (re-entrancy), timer/Esc off, opacity+caret restored, captures released
        int _TabReorderIndexOf(const winrt::TerminalApp::Tab& tab) const; // the tab's CURRENT _tabs index, -1 when gone (closed under the gesture)
        std::vector<::Agentmaster::TabDragBand> _TabReorderBands(); // realized, on-strip header bands (TabView coords) — virtualized-out tabs simply have no band
        void _EnsureTabDragIndicator(); // lazily create the insertion caret in Root()
        void _PositionTabDragIndicator(double xInTabView); // place + show the caret at a TabView-x boundary
        void _HideTabDragIndicator();
        ::Agentmaster::DockProbeResult _DockProbeHit(long screenX, long screenY, ::Agentmaster::DockProbeMode mode); // Agentmaster (cross-window docking — the TARGET side): screen point -> strip-row hit + insertion slot over THIS window's realized bands (Preview also lights/hides its own caret and brings an auto-hidden tab row out); measured where the row is when OUT, never where a hidden one is parked; {-1, 0} on a miss
        void _UpdateDockPreview(); // Agentmaster (cross-window docking — the SOURCE side, per move/tick while in the tear-out zone): light the insertion caret on the Agentmaster window under the cursor, tracking target changes
        void _ClearDockPreview(); // Agentmaster (cross-window docking): hide the last previewed target's caret (pointer left it / gesture ended)
        void _ApplyTabDragPolicy(const Microsoft::UI::Xaml::Controls::TabViewItem& tabViewItem); // Agentmaster: settle the strip + pin the tab CanDrag(false) — native MUX drag is permanently OFF (the drag-AV resolution; the pointer-owned gesture replaces it)
        std::wstring _DescribeTabForLog(const TerminalApp::Tab& tab); // Agentmaster: `<sid8> "<title>"` (title-only for a shell tab) — the tab-strip forensic log identity; never throws
        winrt::Windows::Foundation::IAsyncAction _AdoptExternalSessionImpl(winrt::hstring sessionId, winrt::hstring cwd, winrt::hstring tabToken); // Agentmaster (terminate-net): the body of _AdoptExternalSession, awaited inside its try/catch (see _RunAgentLanesTick)
        winrt::fire_and_forget _AdoptExternalSession(winrt::hstring sessionId, winrt::hstring cwd, winrt::hstring tabToken); // Agentmaster: bind a hand-typed `claude` to its ConPTY
        // ---- Agentmaster (UI_THREAD.md §20e, item 2): the FOUR TAB LANES on a worker (TerminalPage.AgentLanes.cpp) ----
        // Every liveness tick (the scanner's, ~2.5 s) used to run the reconcile, the observer probe, the liveness sweep and the
        // pending-input scan on this window's UI thread, each walking every tab's panes, formatting each connection's GUID and
        // copying registry records per tab: ~10 ms/s and ~75 stretches of 40 ms or more per 15 minutes at ~960 tabs (production
        // 0.8.0.21, 2026-12-04). Now ONE tick: the UI thread refreshes the tab table (only tabs an event marked; all of them on a
        // structural change and every 30 s) and takes one pass over _claudeTabs; a worker reads the connections' states and the
        // registry's shared copies and decides (AgentMaster/TabLanes.h, the same rules); the UI thread applies only what changed,
        // and re-checks every binding, archive and started change against the LIVE tab first, so a stale table can delay an
        // action but never cause a wrong one. The probe's 300-ms settle and its copies of the observer's tables run on the worker;
        // the binds they lead to stay on the UI thread (_ObserverProbeBindPass, the old pass unchanged).
        /// <summary>One terminal pane of the tab table.</summary>
        struct AgentLanePane
        {
            /// <summary>The control's connection (agile: State / SessionId / RootProcessHandle are read on the worker); null for a control without one.</summary>
            winrt::Microsoft::Terminal::TerminalConnection::ITerminalConnection connection{ nullptr };
            /// <summary>The connection's WT_SESSION, lowercased — formatted once per connection object (reused while the same object stays).</summary>
            std::wstring tokenLower;
            /// <summary>The ConPTY root process id, learned by the worker once the connection started; 0 until then.</summary>
            uint32_t shellPid{ 0 };
        };
        /// <summary>One tab of the tab table.</summary>
        struct AgentLaneTab
        {
            /// <summary>The tab. UI thread only: the worker never resolves it (a Tab must never be released off its thread).</summary>
            winrt::weak_ref<winrt::TerminalApp::Tab> tab;
            /// <summary>The tab's identity in the worker's facts: its ABI pointer while it lives in _tabs (a reused address comes with a _tabs change, which refreshes the whole table).</summary>
            uint64_t key{ 0 };
            /// <summary>Its terminal panes, Pane::WalkTree order (the order every lane used).</summary>
            std::vector<AgentLanePane> panes;
        };
        /// <summary>One tab as the probe's bind pass needs it (the pass's own record, as before the move).</summary>
        struct AgentProbeTab
        {
            winrt::weak_ref<winrt::TerminalApp::Tab> tab; // weak: the 300-ms settle never delays a tab's teardown
            winrt::Microsoft::Terminal::TerminalConnection::ITerminalConnection conn{ nullptr }; // the tab's first connected pane's connection (the bind's)
            std::wstring wt; // its WT_SESSION, lowercased
        };
        std::vector<AgentLaneTab> _laneTabs; // the tab table, in _tabs order. UI thread only
        std::unordered_set<uint64_t> _laneDirtyTabKeys; // tabs whose panes or connections changed since the last refresh (ActivePaneChanged). UI thread only
        bool _laneAllDirty{ true }; // walk every tab at the next tick: a tab added / removed / moved, a content or connection swapped. UI thread only
        int64_t _laneFullRefreshMs{ 0 }; // when the whole table was last walked (GetTickCount64) — the 30-s belt for an event nobody marked
        bool _laneTickInFlight{ false }; // a tick is between its snapshot and its last apply; a tick asked for meanwhile sets _laneTickAgain
        bool _laneTickAgain{ false }; // run one more tick when the running one ends (a manual refresh, a tick that came early)
        std::unordered_map<std::wstring, bool> _laneDotsApplied; // session id -> the pending dots the pipeline last put on its not-started tab
        int64_t _laneDotsFullMs{ 0 }; // when every not-started tab's dots were last re-applied (the 30-s belt for a recolor that missed them)
        static uint64_t _LaneKey(const winrt::TerminalApp::Tab& tab) noexcept; // the tab table's identity of a tab (0 for null)
        void _LaneMarkAllDirty() noexcept; // the next tick walks every tab (structural changes, content / connection swaps)
        void _LaneMarkTabDirty(const winrt::TerminalApp::Tab& tab) noexcept; // the next tick walks this tab again (its panes changed)
        std::vector<AgentLanePane> _LaneWalkTab(const winrt::TerminalApp::Tab& tab, const std::vector<AgentLanePane>* previous); // a tab's terminal panes, tokens reused from `previous` by connection identity; UI thread
        void _LaneRefreshTable(); // bring _laneTabs up to date with _tabs (dirty tabs only; all of them when due); UI thread
        ::Agentmaster::TabLanes::TabFacts _LaneLiveFacts(const winrt::TerminalApp::Tab& tab); // the LIVE facts of one tab (a fresh walk, the controls' own states) — the re-check before any action; UI thread
        winrt::fire_and_forget _RunAgentLanesTick(); // the liveness tick's four lanes, on a worker (see above); never throws (terminate-net)
        winrt::Windows::Foundation::IAsyncAction _RunAgentLanesTickImpl(); // its body, awaited inside the try/catch
        void _LaneArchiveDead(const std::vector<std::wstring>& dead); // archive sessions whose claude is gone (the sweep's archive block, moved unchanged); UI thread
        void _PendingScanStarted(const std::wstring& id, const std::function<const ::Agentmaster::DirColorIndex*()>& passDirColors); // the pending scan's read of ONE started session's input box (the old per-tab body, moved unchanged; passDirColors = the tick's lazily loaded folder colors); UI thread
        void _ObserverProbeBindPass(const std::vector<AgentProbeTab>& probeTabs,
                                    const std::unordered_map<std::wstring, ::Agentmaster::CorrelationRow>& byWt,
                                    const std::unordered_map<std::wstring, ::Agentmaster::TabActivityRow>& actByWt,
                                    bool anyObserverRows); // the probe's second pass after the settle: the binds and the observe badges (moved; its two maps now built on the worker); UI thread
        winrt::fire_and_forget _ObserverProbe(); // Agentmaster: re-publish this window's roster and bind now (the Manager's refresh) — runs a lanes tick
        winrt::fire_and_forget _ResolvePendingPasteRefsFor(std::wstring sessionId, std::wstring draft); // Agentmaster (PENDING_INPUT.md §2b): resolve the draft's "[Pasted text …]" placeholders to their paste-cache file OFF-THREAD (content-anchored, arithmetic-verified) and record the annotation quietly; detached — captures the shared registry by value, never touches UI state after the hop
        int64_t _pendingDraftSaveMs{ 0 }; // Agentmaster (PENDING_INPUT.md §5): last direct sessions.json save for a QUIET draft text drift (a text-only edit raises no notify → no autosave; a ~10s-throttled direct save keeps the persisted draft memory fresh). UI thread only
        winrt::fire_and_forget _PersistSessionDraft(std::wstring sessionId, std::wstring draft); // Agentmaster (PENDING_INPUT.md §8c): upsert (or CLEAR, when `draft` is empty) the session's unsent draft in the DURABLE per-session store, paste-EXPANDED where the cache resolves it. Detached + off-thread (the expansion reads the paste cache); re-reads the registry as the ordering guard so a late write can't resurrect a sent draft
        std::unordered_map<std::wstring, int64_t> _pendingDraftStoreMs; // Agentmaster (PENDING_INPUT.md §8c): per-session throttle for the store UPSERT (~10s, like the sessions.json drift save) so one busy session can't starve another's; a CLEAR bypasses it. UI thread only
        winrt::Windows::Foundation::IAsyncAction _ScanCacheWarmTabsImpl(); // Agentmaster (terminate-net): the body of _ScanCacheWarmTabs, awaited inside its try/catch (see _RunAgentLanesTick)
        winrt::fire_and_forget _ScanCacheWarmTabs(); // Agentmaster (SPARK CROWN): re-evaluate ServerCacheStillWarm for each hosted session and drive its tab-strip glow + embers (scanner-ticked — warmth lapses on a CLOCK, so no event ever pushes its end)
        winrt::Windows::Foundation::IAsyncAction _ScanInferredTabColorsImpl(); // Agentmaster (terminate-net): the body of _ScanInferredTabColors, awaited inside its try/catch (see _RunAgentLanesTick)
        winrt::fire_and_forget _ScanInferredTabColors(); // Agentmaster (tab color modes — InferredWorkingDirectory + the home-dir forcing): mtime-gated, throttled off-thread re-inference of each ADMITTED (SessionInfersWorkingDir) hosted Claude session's ACTUAL working dir from its tool-touched paths (the sessions-index sidecar), recoloring the tab when the inference changes (scanner-ticked; every session under the Inferred mode, only %USERPROFILE%-launched ones in the other modes)
        winrt::Windows::Foundation::IAsyncAction _RefreshObserverDataImpl(); // Agentmaster (terminate-net): the body of _RefreshObserverData, awaited inside its try/catch (see _RunAgentLanesTick)
        winrt::fire_and_forget _RefreshObserverData(); // Agentmaster: the Explorer Tree "refresh" button's action — Wake the observer (force a survey now) + re-probe + force a Manager redraw once it lands
        void _BindClaudeSessionToTab(const TerminalApp::Tab& hostTab, const winrt::Microsoft::Terminal::TerminalConnection::ITerminalConnection& conn, const std::wstring& id, const std::wstring& cwd, const std::wstring& origin); // Agentmaster: shared bind tail for adoption + discovery
        void _WireAgentManagerContent(const winrt::com_ptr<implementation::AgentManagerContent>& content); // Agentmaster
        // Agentmaster (M10; PERSISTENCE.md §13): capture this window's record (geometry + ordered
        // tab refs + Manager lens) and persist it to windows/<windowId>.json. _CaptureWindowRecord
        // reads live state (mirrors PersistState's geometry recipe); _ScheduleWindowRecordSave is
        // the debounced autosave trigger (structural/lens change); _FlushWindowRecord captures +
        // saves synchronously (close-flush, so the last move/resize isn't lost past the debounce).
        ::Agentmaster::WindowRecord _CaptureWindowRecord();
        void _ScheduleWindowRecordSave();
        void _FlushWindowRecord();
        // Agentmaster (THE WINDOW NAME; AGENT_MANAGER.md "The window name"): a named window's caption is its name
        // (Title), the name is saved in its WindowRecord (`name`, captured live by _CaptureWindowRecord) and shown in the
        // Agent Manager page's header.
        //   _ApplyRecordedWindowName - at engine init, right after the record is claimed (before Initialized, so WT's
        //     "identify window" toast stays quiet): give the window the record's name, through the same
        //     RenameWindowRequested a renamer raises. Only to a window with no name yet — a name it was created with
        //     (`agentmaster -w <name>`) is the user's newer choice and the next save writes it over the record's — and
        //     never "_quake" (a hand-edited record could hold it; it is WT's quake switch, not a title). Never throws:
        //     a failure is logged ([exc]) and the window stays unnamed, which is what it was before the feature.
        //   _OnWindowNameChanged - from _windowPropertyChanged, for EVERY rename whatever made it: re-raises TitleChanged
        //     (AppHost re-reads Title(): the name, or the focused tab's title once unnamed), pushes the name to the page
        //     header, schedules the record save (a no-op until Initialized) and logs `[window-name]`. Never throws: it
        //     runs before WT's own handling of the change (the identify toast), which must not be skipped.
        //   _RenameWindowFromManager - the page header's commit: normalizes the typed text (WindowName.h: one line, no
        //     blank ends, capped; "" unnames the window) and raises RenameWindowRequested unless the name is unchanged.
        //     Throws what raising the event throws (the page header's caller contains it).
        void _ApplyRecordedWindowName() noexcept;
        void _OnWindowNameChanged() noexcept;
        void _RenameWindowFromManager(const std::wstring& typed);
        // Agentmaster (discard Manager-only windows): a window that ends up holding no tab at all — just
        // the Agent Manager page — must not persist as a restorable window, and unless it is the LAST
        // Agentmaster window it self-closes (every window has a Manager page, so an empty one is noise).
        // _IsManagerOnlyWindow is the predicate; _CloseWindowIfManagerOnly is the debounced action
        // (re-validates, then ReserveManagerOnlyClose -> silent close, or keep-but-discard for the last
        // window); _ScheduleManagerOnlyCheck runs the debounced check (fed by _tabs.VectorChanged + the
        // end of startup, so a window settling into Manager-only — by a tab close, a tear-out, or an
        // empty/failed restore — is caught once it settles).
        bool _IsManagerOnlyWindow() const;
        void _CloseWindowIfManagerOnly();
        void _ScheduleManagerOnlyCheck();
        // Agentmaster (PERSISTENCE.md §16): publish the sessions of this window's held tab refs to the engine
        // (Engine::NoteWindowHeldSessions), which the Telegram bot asks before it deletes a topic as "closed".
        void _PublishHeldTabRefs() noexcept;
        // Agentmaster (updater; Updater.h): quit the app for an in-app update — the post-confirm half
        // of RequestQuit (flush this window's record, then raise QuitRequested) WITHOUT RequestQuit's
        // "close all tabs?" confirmation. The user already confirmed in the update dialog, and the
        // embedded installer would force-close the app anyway, so a second generic close-confirm (and
        // its cancel-then-force-kill trap) is wrong here. Fired by the cog's "Update now" after the
        // installer is launched detached.
        void _QuitForUpdate();

        // Agentmaster (FAVORITES.md): the full-window Archive page + its methods were REMOVED — the
        // Sessions browser (below) is the sole history view. _RestoreArchivedSession (the resume seam)
        // stays; it's now reached only from the Sessions page's Resume.

        // Agentmaster (Sessions page; SESSIONS.md): the global Claude-sessions browser — every
        // on-disk session in a selectable window (default 1 month), two-phase searched (fast
        // sidecar-index + history.jsonl; slow rg-prefiltered transcript content), rows enriched by
        // the registry (OPEN sessions get the per-dir color + state) + the observer's presence
        // table. Opened by the Manager's "Sessions" button via SetOpenSessionsHandler.
        void _ShowSessionsPage(); // build-if-needed + gather + render + show (deferred — the page-open crash class)
        void _HideSessionsPage(); // hide (the Back button), deferred
        void _BuildSessionsPageShell(); // one-time: host + search bar (text + scope toggles + window selector) + table/detail split
        winrt::fire_and_forget _RefreshSessionsRows(); // BG: enumerate the window + load-or-refresh each sidecar index -> UI: rows + render
        void _RenderSessionsTable(); // apply the current search result set + sort -> rebuild the table
        void _ShowSessionsDetail(const std::wstring& sessionId); // populate the right pane (metadata + actions + hit snippets + the full session-summary box)
        winrt::fire_and_forget _RunSessionsSearch(); // the two-phase search: fast inline, slow on a background pass (generation-cancelled)
        winrt::fire_and_forget _LoadSessionsSummary(std::wstring sessionId, std::wstring dir, int64_t mtime); // detail: off-thread whole-file analyze + RenderSessionSummaryBox(full) into _sessionsSummaryCache; on completion re-renders the detail IFF its id is the selected row (clears that row's spinner). Deduped via _sessionsSummaryLoading.
        void _PrefetchSessionsSummaries(const std::wstring& anchorId, int direction); // warm neighbors' summaries off-thread so navigation lands on a cache hit: +1 = the next 2 rows (Down look-ahead), -1 = the previous 2 (Up), 0 = the upper + lower neighbor (a click). No wrap at the ends; deduped + cheap when warm.
        void _InvalidateSessionsSummaryForToggle(); // a wrap/truncate toggle changed the rendered summary: drop _sessionsSummaryCache (it bakes the flags) + re-render the open detail
        void _CycleSessionsWindow(); // [1 month] click: 1d -> 3d -> 7d -> 14d -> 1mo -> 3mo -> wrap (clears a custom range)
        void _ApplySessionsRange(); // the hover popup's Apply: parse From/To (YYYY-MM-DD) into a custom range
        int64_t _SessionsCutoffFromMs() const; // the active window's from-cutoff (custom range or preset)
        std::wstring _ResumeSessionFromDisk(const std::wstring& sessionId, const std::wstring& dir, const std::wstring& title, uint32_t insertPosition = static_cast<uint32_t>(-1)); // resume ANY on-disk session into a managed tab: live here -> Jump; archived -> Restore; unknown -> minimal record + the transcript-gated resume seam. insertPosition: the 0-based strip slot (-1 = the end / Terminal's newTabPosition). Returns the session whose tab is open now — the target, or the FRESH id a resume without a transcript degraded to (Rule #6) — or "" when nothing opened (a gate, a failed launch, missing arguments); callers that do not need it ignore it (SESSIONS.md §9.14's resume tool reports it)
        // Agentmaster (AI_TITLES.md §14): `opening` = _ForkManagedSessionById's.
        std::wstring _ForkSessionFromDisk(const std::wstring& parentId, const std::wstring& dir, const std::wstring& title, const std::wstring& modelOverride = {}, uint32_t insertPosition = static_cast<uint32_t>(-1), ::Agentmaster::ForkTurnChoice forkTurn = ::Agentmaster::ForkTurnChoice::Uninterrupted, const ::Agentmaster::SessionOpening& opening = {}); // fork ANY on-disk session into a NEW managed conversation (`--resume <parent> --fork-session --session-id <new>`) — the parent transcript is untouched, so it is safe even while the parent is LIVE; transcript-gated (no transcript -> fresh), the duplicate-tab fork's convention ("<title> (fork)"). modelOverride: the launch-model picker's per-LAUNCH `--model <id>` pick (the fork dialog's lit pill) ("" = Default). insertPosition: the 0-based strip slot (-1 = the end / Terminal's newTabPosition). forkTurn (HOOKS.md "Interrupted turns"): Interrupted arms the fork stop watch on the new session; interactive callers go through _ForkAskingAboutRunningTurn. Returns the NEW session's id, or "" when no tab opened
        winrt::fire_and_forget _PromptResumeOrForkSession(std::wstring sessionId, std::wstring dir, std::wstring title, std::wstring forkTitle); // Sessions-page double-click on a NOT-live row: a Resume / Fork / Cancel ContentDialog (the adopt dialog's idiom) instead of resuming silently. Primary=Resume (claude --resume), Secondary=Fork (--fork-session, parent untouched), Close=Cancel; forkTitle is empty for a never-prompted row so the fork seam derives a smart name
        void _UpdateSessionsSelectionHighlight(); // recolor row highlights for _sessionsSelectedId WITHOUT a rebuild (row-tap + keyboard nav)
        void _MoveSessionsSelection(int delta); // Up/Down keyboard nav over _sessionsVisibleOrder: none selected => Down=first / Up=last; wraps (rotates) at the ends

        // ----- Agentmaster (SESSIONS.md §9): the Sessions page's AI search — TerminalPage.AgentSessionsAi.cpp -----
        // Each is UI-thread-only unless it says otherwise; the full contracts are at the definitions.
        void _BuildSessionsAiHeader(const winrt::Windows::UI::Xaml::Controls::Grid& topLeft, const winrt::Windows::UI::Xaml::Controls::Grid& header); // one-time, from _BuildSessionsPageShell: the AI toggle inside the search box, the reset button right of it, the strip row under the header, and the box's Enter / Escape keys
        void _SessionsAiFitToggleIntoBox(); // make room in the search box for the toggle over its right end: grow the right padding, shift the box's own clear (X) button left of the toggle; each once, never throws
        void _SetSessionsAiMode(bool on); // turn the AI search on / off for this page (refuses "on" without a native claude.exe); re-renders
        void _SessionsAiAsk(); // send the search box's text to the conversation (the newest request wins), then clear the box
        void _SessionsAiAttach(); // register this page's agent listener once (events are marshalled to this window's UI thread)
        void _SessionsAiDetach() noexcept; // ~TerminalPage: remove the listener and leave the in-use tally. Thread-safe, never throws
        void _SessionsAiSetInUse(bool inUse) noexcept; // count this page in / out of the pages that show the AI search; the last one out frees the agent's index and parks its process
        // Agentmaster (SIDE_PANEL.md §2h): how many Sessions pages show the AI search right now, across every window — the
        // process-wide tally _SessionsAiSetInUse keeps. The side panel's AI search reads it before it arms a park: while a page
        // shows the search, the page's own rule holds the process, and a park armed by the side panel would end it under the
        // page. Thread-safe (an atomic load). Returns the count (0 = no page shows it). Never throws.
        static int _SessionsAiPagesShowingCount() noexcept;
        // Agentmaster (SESSIONS.md §9.6): the AI search's park delay in milliseconds — AppSettings::sessionsAiParkMinutes
        // through ClampSessionsAiParkMinutes (1..1440 minutes, 0 -> 120), read from this window's settings copy (a cog Save
        // updates it). Both surfaces that arm the park (the Sessions page's last-page-out, the side panel's request end) use
        // it, so one setting decides how long the idle process lives. Touches no XAML: ~TerminalPage's detach calls it, on
        // whatever thread runs the destructor. Returns the delay (60,000 .. 86,400,000 ms). Never throws.
        int64_t _SessionsAiParkDelayMs() const noexcept;
        void _SessionsAiNotePageShown(bool shown); // the page came on screen or left it (opened / closed, or uncovered / covered by a tab switch): keep the tally right, and warm the agent up when the page comes back in AI mode
        void _SessionsAiAfterGather(); // the page's own gather landed: put the AI list's extra rows back, and let the agent read the index now (the sidecar files are current)
        void _OnSessionsAiEvent(const ::Agentmaster::SessionSearchEvent& e); // one agent event, on the UI thread: update the list, the strip, the table
        void _SessionsAiAdoptSnapshot(const ::Agentmaster::SessionSearchSnapshot& snapshot); // take the conversation's shown list as the page's list (AI mode on, a reset, an answer that ends a preview)
        void _SessionsAiMergeExtraRows(); // make _sessionsRows / _sessionsEntries hold exactly the extra rows the current AI list needs (aiExtra rows, at the end)
        void _SessionsAiTakeReasons(const std::vector<std::wstring>& ids, const std::vector<std::wstring>& reasons); // _sessionsAiReasons := the model's whys of a shown list (index-aligned with ids; empty ones are not stored)
        std::wstring _SessionsAiReasonFor(const std::wstring& sessionId) const; // the why a row of the AI list on screen carries, or "" (AI off, no list, or a preview)
        bool _SessionsAiApplyView(std::vector<const _SessionsRow*>& view, bool& keepOrder) const; // _RenderSessionsTable: replace the view with the AI list when one is active; false = no AI list, the view is untouched
        void _UpdateSessionsAiStrip(const ::Agentmaster::SessionSearchSnapshot& snapshot); // repaint the strip, the reset button and the placeholder from the conversation's state
        void _CycleSessionsAiThinking(); // the strip's thinking toggle was clicked: the next level (skipping levels the model lacks), persisted for every window, applied by the agent from the next request

        // ----- Agentmaster (SIDE_PANEL.md §2h "The AI toggle's signals", SESSIONS.md §9.1): both AI toggles of this window — the
        // side panel's and the Sessions page's — tell about the shared conversation while their own view is off: an orbiting
        // light while a request runs, the outline blinking with the unread rings while an answer waits to be read (the user's
        // picks of 2026-11-19). TerminalPage.AgentSessionsAi.cpp. UI-thread-only unless a line says otherwise.
        // Attach this window's signal listener once the process's agent EXISTS (it never creates it: the first creation reads
        // the conversation's record from disk, and a window where nobody used the search has nothing to follow), seed the
        // facts from the conversation as it is now (a request may already run, asked in another window), and repaint both
        // toggles. A no-op when attached already or before the agent exists. Called by the side panel's periodic tick (the
        // belt that catches another window's first use within one tick) and by both views' own attach. Never throws.
        void _AiToggleSignalsAttach() noexcept;
        // ~TerminalPage: remove the signal listener (Rule #10). Thread-safe (the destructor can run on a pool thread), touches no
        // XAML, never throws; a no-op when it was never attached.
        void _AiToggleSignalsDetach() noexcept;
        // One agent event's facts, on the UI thread (the listener copies only these three, not the whole event): drop an older
        // epoch's, keep the rest, repaint both toggles.
        //   epoch  - the conversation epoch of the event's snapshot.
        //   busy   - a request runs (SessionSearchSnapshot::busy).
        //   unseen - the outcome waiting to be read (SessionSearchSnapshot::unseen).
        // Never throws.
        void _OnAiToggleSignalsEvent(uint64_t epoch, bool busy, ::Agentmaster::AiSearchUnseen unseen) noexcept;
        // Decide each toggle's signal (DecideAiToggleSignal over its own view's mode and visibility and the kept facts) and show it
        // (AgentAiToggleSignal::Show, change-gated), with its ItemStatus (AiToggleSignalStatus). The side panel's toggle counts as
        // seen while the panel is expanded and no Sessions page covers it (that page overlays the whole content area, the panel
        // included); the Sessions page's while the page is on screen.
        //   sessionsPageShown - whether the Sessions page is on screen, for a caller that knows it before _sessionsPageVisible does
        //                       (the tab-switch dismiss runs its hook before it updates the mirror); nullopt = read the mirror.
        // Never throws: a refused write is logged (Rule #18).
        void _AiToggleSignalsRepaint(std::optional<bool> sessionsPageShown = std::nullopt) noexcept;
        static _SessionsRow _SessionsRowFromIndexEntry(const ::Agentmaster::SessionIndexEntry& entry); // a table row from an index entry alone (no directory listing): the rows of sessions outside the page's window
        bool _AddSessionIdToHiddenList(const std::wstring& sessionId); // Agentmaster: append an id to AppSettings.hiddenSessionIds (freshest-disk RMW + in-memory copy); idempotent, returns true if newly added. Shared by the row right-click hide AND the auto-hide-on-delete seam. NO UI side effects — the caller refreshes.
        void _HideSessionFromList(const std::wstring& sessionId); // Sessions-page row right-click "Hide from list": _AddSessionIdToHiddenList + drop it from the table (the transcript on disk is untouched)
        void _UnhideSessionFromList(const std::wstring& sessionId); // Sessions-page row right-click "Unhide" (shown on a revealed hidden row): remove from AppSettings.hiddenSessionIds (freshest-disk RMW) + re-render so it returns to the list normally
        void _ResetHiddenSessions(); // Settings cog "Reset hidden sessions" (via SetResetHiddenSessionsHandler): clear AppSettings.hiddenSessionIds (RMW) + re-render so every hidden session reappears
        void _ToggleSessionFavorite(const std::wstring& sessionId); // FAVORITES.md: flip the durable star (SessionStore "favorite" key), update _sessionsFavorites, re-render. Shared by the ★ column click, the row right-click "Favorite"/"Unfavorite", and the session tab's context menu.
        // Agentmaster (2026-11-14): the session menu's "Favorite" / "Unfavorite" (a side panel card, a board card, a tree row —
        // the user's "Add to sidemenu right click menu context: Favorite, …", every session menu by their pick). Flips the star
        // through _ToggleSessionFavorite (the store, this window's Sessions page and — when this window hosts the tab — its
        // crown), then, when ANOTHER window hosts the tab, asks it to repaint its crown through the engine's session-action
        // fan-out ("refresh-favorite", the action Telegram's star sends), because the star lives in the session store, which
        // no window observes (_RefreshTabFavoriteCrown's documented gap). The side panels' Favorite filter follows by itself
        // (its belt reads the session-facts epoch the store bumps).
        //   sessionId - the session the menu was opened for; "" does nothing.
        // Never throws (logged; the star may then be flipped without the other window's crown repainted until its next bind).
        void _ToggleSessionFavoriteFromMenu(const std::wstring& sessionId) noexcept;
        // Agentmaster: in-place TITLE editing in the Sessions browser (the durable SessionStore title).
        void _BeginSessionsRename(const std::wstring& sessionId); // "Edit Title" / slow-double-click: select the row + swap its Title cell for an in-place editor (the Manager's _OnRenameSession idiom)
        void _CommitSessionsRename(); // commit the editor: persist the trimmed title (durable store + the live rename seam for a known session — Rule #11), update the in-memory rows/index, re-render. Idempotent (a deferred Enter-commit + the LostFocus that follows collapse to one). Blank keeps the old title.
        void _CancelSessionsRename(); // abandon the editor (Escape) — re-render without writing
        // Agentmaster (AI_TITLES.md §13): the Sessions page's half of _OnAiRetitleChanged. A retitle that began pulses the row's
        // title in place; one that ended stops the pulse and, when the title changed, puts the new one into the gathered rows and
        // the search index and redraws the table as a hand-made rename does (_CommitSessionsRename's exit). A page hidden behind
        // a tab only notes that its table is stale (_sessionsTitlesDirty).
        //   sessionId - the session whose retitle began or ended.
        //   writing   - true = a new title is being written now; false = that ended.
        // A session the page does not list costs one lookup. UI thread only. Throws what the XAML edits and the title reads throw
        // (the caller contains it).
        void _SessionsNoteRetitle(const std::wstring& sessionId, bool writing);
        // Agentmaster (AI_TITLES.md §13): the element that shows a listed row's title — its text with the folder-color rule under
        // it, never the AI list's evidence line below. Found by the mark the table render leaves on it.
        //   sessionId - the session.
        //   returns   - the element (its Opacity rests at 1.0), or null when the session is not in the table now, or its row shows
        //               the in-place title editor.
        // UI thread only. Throws winrt::hresult_error when the tree is being torn down.
        winrt::Windows::UI::Xaml::FrameworkElement _SessionsRowTitleElement(const std::wstring& sessionId) const;
        // Agentmaster (AI_TITLES.md §13): the title pulses of the table's rows, by session. Every render drops them with the rows
        // they belonged to and makes the ones its new rows need. Empty nearly always.
        std::unordered_map<std::wstring, std::shared_ptr<AgentTitlePulse>> _sessionsTitlePulses;
        // Agentmaster (AI_TITLES.md §13): a session got a new title while the page was hidden, so its table is stale. Any render
        // pays it; the page's return with the Manager renders for it (the overlay's onRestore).
        bool _sessionsTitlesDirty{ false };
        void _PersistEditedSessionTitle(const std::wstring& sessionId, const std::wstring& title); // the persistence core: SetStoredSessionTitle (pure on-disk row) or _RenameClaudeSession (registry-known: registry + tab + the Engine observer mirrors to the store), then reflect into _sessionsRows/_sessionsEntries
        void _ArmSessionsRenameTimer(const std::wstring& sessionId); // (re)start the slow-double-click timer for this row
        void _DisarmSessionsRenameTimer(); // stop the timer + clear the armed id (a fast double-tap / a different row / a key-nav move / page hide)
        // Agentmaster: the Sessions-page row right-click "Filter \xBB" submenu (composes AND with the
        // search text + the scope/Open/Hidden toggles — applied at the _RenderSessionsTable chokepoint).
        void _ApplySessionsRowFilter(int kind, const std::wstring& anchorId); // toggle the dimension's facet to the anchor row's value (or OFF if the anchor already matches it); re-renders
        void _ClearSessionsRowFilter(); // drop EVERY facet (the chip click / submenu "Clear filters") + re-render
        bool _SessionsRowPassesRowFilter(const _SessionsRow& r) const; // the AND-predicate over all active facets (true == keep) — the render chokepoint calls this
        void _RebuildSessionsTagChips(); // bookmark tags: re-list the header TAG CHIPS row from _sessionsTags (CollectGlobalTags — max row activity desc), selected state from _sessionsRowFilter.tags; prunes selected tags whose last carrier vanished; collapses the row when no tags exist
        // Agentmaster (tags perf, 2026-10-10): the Sessions page's reaction to a tag edit made in the
        // Tags panel. It used to be "_RebuildSessionsTagChips + _RenderSessionsTable" after EVERY edit —
        // a full rebuild of every row of the table (each with its eager context menu), also while the
        // page was hidden behind a tab, where nobody could see it. Now, from the cheapest case up:
        //   - the page was never built: nothing;
        //   - the page is HIDDEN: one flag (_sessionsTagsDirty); the page repaints when it comes back;
        //   - the page is shown and the edit can change neither which rows are listed nor another row's
        //     ribbons (no tag facet is picked, no color changed): the chips, and the changed rows' tag
        //     cells in place (_UpdateSessionsRowTags);
        //   - otherwise (a tag facet is picked — the row may have to appear or go — or a tag was
        //     recolored — every carrier's ribbon changes): the chips and the whole table, as before.
        // _sessionsTags must already hold the new tags (the Tags panel writes it before it queues this).
        //   sessionIds - the sessions whose tag list changed.
        //   recolored  - an existing tag's color changed.
        // UI thread only. Throws what the XAML rebuilds throw; its one caller (_RunTagSurfacesRefresh) contains it.
        void _SessionsNoteTagsChanged(const std::unordered_set<std::wstring>& sessionIds, bool recolored);
        // Replace ONE row's Tags cell with the session's current ribbons (_sessionsTags), leaving the
        // row, its other cells, its menu and its selection as they are.
        //   sessionId - the session whose row to update.
        //   returns   - true when the row is in the table (its cell was replaced or removed); false when
        //               the session is not listed right now (filtered out, outside the window) — nothing to do.
        // UI thread only; never call it from inside a pointer handler of that row (it edits the row's
        // children). Throws what the XAML element build throws.
        bool _UpdateSessionsRowTags(const std::wstring& sessionId);
        // Build a row's Tags cell: up to four bookmark ribbons, centered, each wired to the rich tag hover
        // panel; a fifth-or-more tag turns the fourth slot into a dim "+N". The ONE builder for the table
        // render and the one-row update, so the two can never draw a cell differently. The cell is marked
        // (its Tag) so the one-row update can find it again.
        //   tags      - the session's tags, in the order to draw (non-empty; the callers check).
        //   tagColors - one LoadAllTagColors() of the caller (folded name -> color; name-hash fallback per tag).
        //   returns   - the cell, already assigned to the Tags column (0).
        // UI thread only. Throws what the XAML element build throws.
        winrt::Windows::UI::Xaml::Controls::StackPanel _MakeSessionsTagsCell(const std::vector<std::wstring>& tags, const std::map<std::wstring, std::wstring>& tagColors);
        bool _sessionsTagsDirty{ false }; // a tag edit landed while the page was hidden: its chips and table are stale. Repainted, and cleared, when the page returns with the Manager (the overlay's onRestore) or re-gathers (_RefreshSessionsRows, which every explicit open runs)
        void _ToggleSessionsTagFilter(const std::wstring& tag); // bookmark tags: flip one tag in the facet (case-insensitive), then chip + chips row + table re-render
        bool _SessionsRowFilterMatchesAnchor(int kind, const _SessionsRow& r) const; // does the facet for `kind`'s dimension exist AND equal row r's value? (drives the submenu ✓ + the apply-toggle direction)
        std::unordered_set<std::wstring> _ComputeForkFamily(const std::wstring& anchorId) const; // the connected fork-graph component containing anchorId, over the gathered rows (forkedFromId edges, undirected)
        void _UpdateSessionsFilterChip(); // refresh the "✕ filter: …" chip's label + visibility from _sessionsRowFilter
        // ----- Agentmaster (SESSIONS.md §10): the FOLDER FILTER — TerminalPage.AgentSessionsPageActions.cpp -----
        // UI-thread only; each one's full contract (params, returns, throws) is at its definition.
        void _BuildSessionsFolderFilter(const winrt::Windows::UI::Xaml::Controls::StackPanel& bar, const winrt::Windows::UI::Xaml::Controls::Grid& host); // one-time, from _BuildSessionsPageShell: the "📂 Folders" toggle into the filters bar + the dropdown popup into the page host + the outside-press dismissal
        void _ToggleSessionsFoldersPopup(); // the toggle's click: open the dropdown when closed, close it when open
        void _OpenSessionsFoldersPopup(); // place the dropdown under the toggle, size its halves to the room below, rebuild the lists, focus the find box
        void _CloseSessionsFoldersPopup(bool refocusSearch); // close the dropdown (and its tooltips); optionally hand focus back to the page's search box
        void _RebuildSessionsFolderLists(); // re-list both halves (and the picked chips + hint) from the gathered rows and the find text
        void _RefreshSessionsFolderMarks(); // after a pick change: the rows' check marks in place, the chips, the hint, the toggle — no list rebuild (keeps the focused row)
        void _ToggleSessionsFolderFilter(const std::wstring& folder); // add / remove ONE folder in the OR set; refreshes the chip, the toggle, the dropdown and the table
        void _AddSessionsFolderFromFindBox(); // the find box's Enter / "+": add _SessionsFolderFindPick() (never removes), then clear the box
        std::wstring _SessionsFolderFindPick() const; // what Enter would add: a typed absolute path (in the sessions' spelling when known), else the top RECENT match; "" = nothing
        void _ClearSessionsFolderFilter(); // drop every picked folder (the dropdown's Clear); keeps "Include subfolders"
        void _SetSessionsFoldersIncludeSubfolders(bool on); // the "Include subfolders" box: store the preference, refresh the chip and the table
        void _UpdateSessionsFoldersButton(); // the toggle's label ("Folders" / the one folder / "N folders"), its checked state and its tip
        winrt::fire_and_forget _InferSessionsRowDirs(std::vector<_SessionsInferJob> jobs, bool useGit, uint64_t gatherGen); // the follow-up pass: infer each job's folder off-thread, cache it, fill the rows of the same gather, re-render
        // Agentmaster: the generic window-level page-overlay seam (_agentPageOverlays) — register
        // at page build; dismiss-all from any global site (the tab-switch handler). See the struct.
        void _RegisterAgentPageOverlay(const winrt::Windows::UI::Xaml::Controls::Grid& host, std::atomic<bool>* visibleMirror, std::function<void()> onDismiss, std::function<void()> onRestore = {});
        void _DismissAgentPageOverlays(); // synchronous collapse of EVERY registered page (safe outside in-page pointer handlers)
        void _RestoreAgentPageOverlays(); // re-show pages logically-open when the Manager tab was last left (their collapsed tree kept the search text/rows); called on RETURN to the Manager tab
        void _SetAgentPageOverlayOpenIntent(std::atomic<bool>* visibleMirror, bool open); // a page's Show/Hide flags whether _RestoreAgentPageOverlays should re-open it (found by its visibility mirror)
        void _MoveArchiveSelection(int delta); // Up/Down keyboard nav over _archiveVisibleOrder (same rotate semantics as the Sessions page)

        // --- Agentmaster TRANSCRIPT OVERLAY (TerminalPage.AgentTranscript.cpp; AgentTranscriptOverlay.h) ---
        // A session's conversation, rendered as Markdown at a detail level, in a reading card laid over
        // the WHOLE page (94% x 84% of the window). One per window, built on first use. Opened by every
        // "Show Transcript" / "Copy ▸ Transcript ▸ Show" item and by F4 (the agentShowSessionTranscript
        // action, _HandleAgentShowSessionTranscript — declared by the action X-macro at the end of this
        // class); closed by Esc / a click outside / its ✕ / F4 again, and by the page on any tab switch
        // (_ApplyAgentTabSelection), tab move (_TryMoveTab) or tab drag (_TabReorderActivate /
        // _sendDraggedTabToWindow).
        void _EnsureTranscriptOverlay(); // build the overlay into Root() once and wire its focus hand-back (_FocusCurrentTab); throws winrt::hresult_error when the XAML can't be built (callers contain it)
        void _ShowTranscriptOverlay(const std::wstring& sessionId, bool codex, const std::wstring& codexRolloutId, const std::wstring& title, std::wstring_view origin); // open (or retarget) the overlay on one conversation at the level the user last picked in any window (AgentTranscriptOverlay::kRememberedLevel — Default until a first pick) — DEFERRED one tick past the invoking menu's close (its focus hand-back must land first); `origin` names the menu for the [nav] transcript-show line. Never throws
        void _ShowTranscriptOverlayForSession(const std::wstring& sessionId, std::wstring_view origin); // the managed-session form: kind / Codex rollout id / title resolved from the registry (an id it doesn't know opens as a Claude transcript). Never throws
        void _CloseTranscriptOverlay(std::wstring_view reason) noexcept; // close it if open (no-op otherwise) and hand focus back to the current tab / the Manager page — the overlay's focus guard refused the focus move the closing tab switch itself made
        bool _TranscriptOverlayIsOpen() const noexcept; // is the overlay up? (_ManagerPaneNavPreviewKeyDown routes Esc + the tab-switch chords to it while it is)
        bool _DismissTranscriptLevelGuide() noexcept; // Esc while the overlay is up closes its level guide (the (i) panel) FIRST: true when one was open and is now closing (the key is used up), false when none was (the Esc then closes the overlay). Never throws
        winrt::com_ptr<implementation::AgentTranscriptOverlay> _transcriptOverlay{ nullptr }; // the overlay (null until first use)
        // TRANSCRIPT_OVERLAY.md §3m: the virtual key whose press just CLOSED the overlay through the agentShowSessionTranscript
        // action (F4 by default), 0 when none. While it is set, _ManagerPaneNavPreviewKeyDown swallows that key's AUTO-REPEAT
        // key-downs: the key may still be held, and each repeat would otherwise reach the terminal under the closed view, whose
        // key binding opens it again (the view would come back after the keyboard's repeat delay). Any other key-down — a fresh
        // press of the same key included (its first key-down is no repeat) — clears it, so the latch can never eat a real press.
        // UI thread only (set and read by the window's tunneling key handler).
        uint16_t _transcriptKeyRepeatLatchVk{ 0 };

        // --- the transcript's FULL SCREEN (TRANSCRIPT_OVERLAY.md §3n; the user's picks of 2026-11-26) ---
        // The overlay's ⛶ view covers the whole MONITOR, "like fullscreen does": the overlay fills the page, and the page puts
        // the WINDOW into Windows Terminal's own full screen (SetFullscreen — F11's) for as long as the transcript holds it,
        // then restores it exactly as it was. The overlay reports its view through SetFullScreenHandler; these follow it.
        //
        // The overlay's hook: record what the transcript wants and queue ONE coalesced tick that makes the window follow
        // (_ApplyTranscriptWindowFullscreen). Deferred, never applied in the caller's frame: the hook runs inside input
        // handlers and inside Close — which a tab switch calls from the tab view's SelectionChanged — and SetFullscreen
        // re-lays the tab row out and restyles the window. Rapid flips coalesce: the tick applies only the latest wish.
        // Parameters: want — true while the transcript shows its full-screen view.
        // Never throws (a failed enqueue is logged; the window then keeps its mode until the next flip).
        void _SetTranscriptWindowFullscreen(bool want) noexcept;
        // The tick: bring the window to the transcript's wish. Taking it — remember whether the window was ALREADY full
        // screen (the user's F11: then it is left full screen afterwards) and the window's geometry just before (the record
        // saves that one meanwhile, _CaptureWindowRecord), then SetFullscreen(true). Giving it back — SetFullscreen(false)
        // only when the transcript made the window full screen and it still is. One [nav] line per real change of the window.
        // Never throws (each step is contained and logged, Rule #18).
        void _ApplyTranscriptWindowFullscreen() noexcept;
        // Whether the window is full screen ONLY because the transcript holds it — the window record then saves the
        // geometry from before (mode, size and place), so a quit or crash mid-read never brings the window back full
        // screen or monitor-sized. False when the user had made it full screen first (that full screen is theirs, saved).
        bool _TranscriptHoldsWindowFullscreen() const noexcept;
        // The keys' seams into the overlay for TerminalPage.cpp's tunneling handler (which does not see the overlay's
        // class): F11 (and any key bound to toggleFullscreen) flips the transcript's full screen and remembers it, like the
        // ⛶ button; Esc steps back from full screen to the card (true when it did — the key is then used up).
        // Never throw; no-ops while the overlay is closed (the toggle) / not full screen (the step back answers false).
        void _ToggleTranscriptFullScreen() noexcept;
        bool _LeaveTranscriptFullScreen() noexcept;
        // The state behind them. UI thread only.
        struct _TranscriptWindowFullscreenState
        {
            bool wanted{ false }; // the transcript shows its full-screen view now (the overlay's last report)
            bool held{ false }; // the window follows that wish (applied by the tick)
            bool windowWasFullscreen{ false }; // when the transcript took it, the window was already full screen (the user's F11): giving it back leaves it so
            bool tickQueued{ false }; // one apply tick is queued (coalescing)
            // The window's record geometry captured just before the transcript made it full screen (empty when it did not):
            // what _CaptureWindowRecord saves while the transcript holds the window.
            std::optional<::Agentmaster::WindowGeometry> geometryBefore;
        };
        _TranscriptWindowFullscreenState _transcriptWindowFullscreen;

        // --- Agentmaster SIDE PANEL (TerminalPage.AgentSidePanel.cpp) ---------------------------------
        // A window-chrome (NOT a terminal pane, NOT per-tab) fleet panel docked beside the tab content:
        // a searchable/sortable vertical list of the LIVE session cards (the Triage-Board integration —
        // select / double-click-activate / the full lazy session context menu; LOCAL to this window by
        // default, the header's ⋯ ▸ Card scope widens it to the fleet per window) over the SELECTED session's
        // summary (a fill-hosted AgentTabOverlay summary panel). Layout persists PER WINDOW
        // (WindowRecord::sidePanel*) and every LAYOUT adjustment also RMWs the GLOBAL AppSettings
        // defaults so the last window to adjust seeds new windows — the card scope is the exception
        // (per-window only, no global default: a new window always starts LOCAL). The ⋯ menu's ⌖ item
        // (GLOBAL, default ON) keeps the card of the tab on screen in sight (SIDE_PANEL.md §2x): a tab change glides the list to
        // it, and a stand-in sticks to the list's edge while it is out of view. The header line is six tools
        // from the window's edge in — ⋯, Sum, Closed, Search, the funnel, + — and ‹ › by the terminal, each a picture the
        // user can hide (SIDE_PANEL.md §2w): the ⋯ menu holds ⌖, the card scope, the card order, the strip that shows and
        // hides those buttons, then the dock flip and the collapse (§2i).
        void _InitAgentSidePanel(); // build the panel UI into ContentArea (once, from _OnFirstLayout after the engine + window-record claim); seeds layout from the claimed record, else the AppSettings defaults
        void _SidePanelApplyDock(); // assign TabContent / splitter / panel host to the ContentArea columns per the GLOBAL AppSettings::sidePanelOnLeft, mirror the header's button line to match (_SidePanelApplyHeaderOrder), then re-apply widths (a dock flip rotates which column is the star)
        // Lay the header's button line out for the dock in effect and the buttons the user hid (SIDE_PANEL.md §2i, §2w; the
        // places are AgentMaster/SidePanelHeader.h's): the tools mirror with the dock, so ⋯ is always at the window's edge, and
        // ‹ › stand by the terminal with the line's free room between — docked left [ ⋯ ][ Sum ][ Closed ][ Search ][ funnel ]
        // [ + ][ spacer * ][ ‹ ][ › ], docked right [ ‹ ][ › ][ spacer * ][ + ][ funnel ][ Search ][ Closed ][ Sum ][ ⋯ ]. A hidden
        // button is collapsed and the tools after it move up. The ⋯ menu opens aligned on ⋯'s outer edge
        // (BottomEdgeAlignedRight / BottomEdgeAlignedLeft), spreading over the panel. Moves columns and visibilities only (the
        // star, each button's Grid.Column, the placement), never the Children order (a reader of the line's order goes by
        // screen position, not by the UI Automation tree); every write change-gated.
        // Called by every _SidePanelApplyDock (the build's first apply runs before the panel is drawn) and by a click in the
        // strip that hides a button.
        //   returns - nothing; a no-op before the panel is built or when the header lacks its nine columns.
        //   throws  - nothing: a failed XAML write is logged (Rule #18) and leaves the line as the writes before it left it.
        void _SidePanelApplyHeaderOrder() noexcept;
        // The narrowest the panel may be now (DIPs): what its cards need, or the header's line with the buttons this user keeps
        // on it, whichever is wider (SidePanelHeaderMinWidth) — so no drag and no small window can push a button out of the
        // panel. Read by the layout and by the width drag.
        //   returns - the floor, at least 192. Never throws.
        double _SidePanelMinWidthPx() const noexcept;
        void _SidePanelApplyLayout(); // re-derive the three column widths + the cards/summary row ratios from the live fractions + collapse state; safe pre-layout (a 0-width area defers to the next SizeChanged)
        void _SidePanelQueueLayout(); // coalesced _SidePanelApplyLayout on a clean dispatcher tick — the ONLY legal path from a layout-driven trigger (ContentArea.SizeChanged): a synchronous column-width write inside the layout pass risks XAML's E_LAYOUTCYCLE fail-fast (the tag-badge lesson)
        void _SidePanelRebuildCards(); // bring the card list up to date IN PLACE (SIDE_PANEL.md §2c): SnapshotLiveForCards -> scope -> search filter (ParseSessionQuery/MatchesQueryText) -> boardSort order (MakeSortKey/SortKeyLess) -> one model per ROW (stored in _sidePanelRowIds / _sidePanelRowModels) -> _SidePanelSyncRealizedCards (only the rows near the viewport get cards, §2f: update only the changed values of the realized cards that stay, create only the newly realized ones, the fewest removes/inserts/moves to the new order); also refreshes the count line and pays an owed ⌖ reveal. Never throws: a failure is logged (Rule #18), the list reset, and the next tick rebuilds it
        // Bring the cards between the two spacers in step with the rows (SIDE_PANEL.md §2f): measure the realized cards
        // (the row stride = their median height + margins), plan the realized range (VirtualListWindow.h: kept while it
        // covers the viewport's NEAR rows, else the FAR rows; around `anchorRow` for a reveal), apply the rows' models
        // (to the cards that stay only when `modelsChanged`; a new card always gets its full model), reorder with the
        // fewest removes / inserts / moves (KeyedListDiff.h, child index = mirror index + 1) and size the spacers.
        // `modelsChanged`: true right after _SidePanelRebuildCards recomputed the rows; false for a scroll / size /
        // measure / reveal pass (the cards that stay already show their rows' models). `sessions`: the rebuild's lean
        // session row per row (parallel to _sidePanelRowIds) for a NEW card's rich-tooltip arm-build, or null (the
        // arm-build then reads GetWithoutQueue). `anchorRow`: a row to realize around (SIZE_MAX = plan from the viewport).
        // Returns false when the panel ended out of step with its mirror (the caller resets the list and marks it
        // dirty). Throws winrt::hresult_error when XAML refuses an edit, std::bad_alloc on allocation failure — every
        // caller contains it and resets the list. UI thread only; a no-op before the panel is built.
        bool _SidePanelSyncRealizedCards(bool modelsChanged, const std::vector<const ::Agentmaster::SessionInfo*>* sessions, size_t anchorRow);
        // The card list's ScrollViewer moved (ViewChanged): re-plan the realized range from the new offset and run a
        // realize pass only when the plan differs (VirtualListWindow.h PlanRealizedRows — usually not: the FAR range
        // keeps half a viewport of scrolling in hand). Never throws: a failed pass is logged (Rule #18), the list
        // reset and marked dirty. No parameters; returns nothing.
        void _SidePanelOnCardsViewChanged();
        // Coalesce a realized-range re-check onto ONE Low-priority dispatcher tick: after the ScrollViewer's SizeChanged
        // (a taller viewport needs more rows — a layout-driven trigger, so never handled synchronously), after a pass
        // that built cards (their heights are known only after the next layout pass: the follow-up measures them and
        // corrects the stride and the spacers), and after a list update while a tab's card is kept in view (SIDE_PANEL.md §2x:
        // the tick then judges that card by its new, laid-out place). A no-op while collapsed or already queued. Never throws: a dispatcher
        // that is gone is logged and the latch re-armed. No parameters; returns nothing.
        void _SidePanelQueueRealize();
        // Run ONE realize pass outside a list update — a scroll, a size change, the post-layout measure, a reveal —
        // with every failure contained: a pass that ends out of step, or a throw (a XAML edit refused, an allocation),
        // is logged with `context` (Rule #18), and the list is reset and marked dirty so the next periodic tick
        // rebuilds it. `context`: the trigger, for the log line ("scroll" / "measure" — a size change or the post-layout
        // re-check — / "reveal").
        // `anchorRow`: a row to realize around, or SIZE_MAX to plan from the viewport. Returns true when the pass
        // ended in step. Never throws. UI thread only.
        bool _SidePanelRunRealizePass(std::wstring_view context, size_t anchorRow);
        void _SidePanelResetCards(); // drop every card (Children().Clear() + the two spacers re-added at 0 height + the view map + the order mirror + the realized range + the count text): the recovery when the list and its mirror disagree or an update failed midway; the next update rebuilds the list from empty. Keeps the rows (data, not UI). Never throws (a failing Clear is logged)
        void _SidePanelScheduleRebuild(bool force); // coalesced rebuild: force==true rebuilds now (user action); otherwise a rebuild within the min-gap only marks _sidePanelDirty (the periodic tick catches up) — and a COLLAPSED panel always defers (no pixels to show)
        void _SidePanelNoteRegistryChange(); // the registry batch-drain hook (UI thread): a session changed somewhere -> schedule a non-forced rebuild
        void _SidePanelNoteTagsChanged(); // a bookmark tag changed from THIS window (the Tags panel's _ToggleSessionTag / _CommitTagEditorAdd, through the deferred _RunTagSurfacesRefresh since 2026-10-10): rebuild the cards NOW so their top-right ribbons follow (tags live in the SessionStore — no registry drain will report it); collapsed -> only marks dirty. Never throws (a failed rebuild is logged + left dirty for the periodic retry)
        // Agentmaster (SESSION_NOTES.md §4c): a session NOTE was saved or removed from THIS window (_SaveSessionNote's deferred
        // repaint): rebuild the cards NOW so the band's note glyph follows — notes live in the SessionStore, and no registry
        // drain reports them. The rebuild drops the per-row note cache first (the notes epoch moved). Collapsed or under the AI
        // view, only marks the list dirty (the expand / the view's close pays it). UI thread; never throws (a failed rebuild is
        // logged and left dirty for the periodic tick).
        void _SidePanelNoteSessionNoteChanged() noexcept;
        // Agentmaster (SIDE_PANEL.md §2g): the process-wide unread census changed its count — some window's tab started or
        // stopped flashing (a turn left Running unwatched, a visit, a Mark Unread, a window activation). Called from this
        // window's census-sink hop (TerminalPage.AgentEngine.cpp), so EVERY window's panel hears every window's change —
        // a GLOBAL list shows other windows' sessions, whose flash state lives in their own pages. Re-derives every row's
        // flash ring from the census in place (_SidePanelRefreshIndicators(false)): no snapshot, no re-sort, only the
        // cards whose ring changed are written. No-op before the panel is built. UI thread. Never throws.
        void _SidePanelNoteUnreadChanged();
        // Agentmaster (AI_TITLES.md §13): the side panel's half of _OnAiRetitleChanged — the title of the session's card pulses while
        // the AI writes a new one, on a session card, a closed row and the AI view's result card alike. One that began patches the
        // pulse in place; one that ended updates the list NOW (its new title and the pulse's end in one pass, past the throttle a
        // registry change waits out). A collapsed panel, or a list the AI view covers, only takes the pulse and stays owed the rest.
        //   sessionId - the session whose retitle began or ended.
        //   writing   - true = a new title is being written now; false = that ended.
        // No-op before the panel is built. UI thread only. Throws what the list update throws (the caller contains it).
        void _SidePanelNoteRetitle(const std::wstring& sessionId, bool writing);
        // Agentmaster (SIDE_PANEL.md §2g): re-derive the two status-icon indicators that change WITHOUT a registry notify — and
        // the title's PULSE (AI_TITLES.md §13: the AI is writing the session a new title), which changes without one too —
        // and write only the cards whose value moved — no snapshot of the fleet, no re-sort, no reorder:
        //   - the FLASH RING of every row, from the process-wide unread census (CurrentUnreadSessionIds): a tab visit,
        //     a Mark Unread or another window's flash bookkeeping changes it with no registry change;
        //   - with `rereadCacheWarm`, the SPARK CROWN of the REALIZED rows, from a fresh lean read of each
        //     (GetWithoutQueue -> ServerCacheStillWarm): warmth ENDS on a clock, which nothing pushes — the same poll
        //     the tab strip runs (_ScanCacheWarmTabs) on the same ~2.5 s tick. Rows without a card keep the value of the
        //     last list update (every update recomputes all rows; a row a scroll realizes is re-read on the next tick).
        // Both patch the stored row model AND its realized card, so a row realized later shows the patched value. The stand-in for
        // the card of the tab on screen (SIDE_PANEL.md §2x) is patched last, also when no row is listed at all.
        // `rereadCacheWarm`: true from the periodic tick, false from the unread and the retitle notifications. No-op before the panel is
        // built or while a realize pass runs (it is marked dirty instead). UI thread only. Never throws: a
        // failure is logged (Rule #18) and the list reset + marked dirty, like every other card-list edit.
        void _SidePanelRefreshIndicators(bool rereadCacheWarm);
        winrt::fire_and_forget _SidePanelPeriodicTick(); // liveness-probe rider (SCANNER thread; self-marshals like _ScanCacheWarmTabs — a terminate-netted fire_and_forget over the awaitable Impl): run the deferred dirty rebuild + the ~30s in-place timing-text refresh (no rebuild churn for a clock tick)
        winrt::Windows::Foundation::IAsyncAction _SidePanelPeriodicTickImpl(); // the awaitable body (resume_foreground first) so an exception propagates to _SidePanelPeriodicTick's catch instead of std::terminate
        void _SidePanelSelectSession(const std::wstring& id, bool driveManagerLens); // select a card (highlight + bind the summary below); driveManagerLens==true (a card click) also drives AgentManagerContent::SelectSession so the Manager lens follows — false for calls that ORIGINATE from the lens/tab funnel (re-entrancy guard: an already-selected id is a no-op)
        void _SidePanelFollowFocusedTab(); // the PEEK-vs-FOLLOW rule: snap the side panel (card highlight + bottom summary) back to the FOCUSED terminal tab's session, ENDING any card "peek". Hooked to TabContent's PointerPressed (handledEventsToo — the click-back-to-work gesture) + bubbling GotFocus in _InitAgentSidePanel; gated on StartupState::Initialized (never clobber the restore-time selection) + a managed focused tab (Manager/pwsh/cmd/external resolve empty -> keep the current peek); driveManagerLens=false, so ONLY the side panel's selection moves (the Manager board/tree/Auto-Testing keeps its deliberate selection) — never the card list, which only a tab change scrolls (SIDE_PANEL.md §2x). Cheap at rest — the same-id early-out in _SidePanelSelectSession makes the common "already on the focused tab" case free
        void _SidePanelBindSummary(const std::wstring& id); // point the bottom area's fill-hosted AgentTabOverlay summary at `id` (empty id -> release it + show the hint); same-id rebinds just kick RefreshSummaryContent. Agentmaster (UI_THREAD.md §20i item 6): ONE summary-only overlay per window — made at the first bind, REBOUND (AgentTabOverlay::RebindSummary) at every later one, so a tab switch no longer builds and destroys a whole overlay
        // Agentmaster (UI_THREAD.md §20i item 6): the view of the side panel's summary right now — Unseen while the panel is not
        // built, collapsed, has its summary area off ("Sum") or lies under the Sessions page (the rule _TabRowNoRevealEnds uses
        // for "the panel is on screen"), else the window's view (_WindowSummaryView). Returns the view. Never throws.
        ::Agentmaster::SummaryView _SidePanelSummaryView() const noexcept;
        // Agentmaster (UI_THREAD.md §20i item 6): tell the side panel's summary overlay its view (_SidePanelSummaryView) — after
        // a collapse / expand, the Sessions page shown / hidden / dismissed / restored, the window's state changing
        // (_SyncSummaryViews) and at every bind. Change-gated in the overlay; a no-op without an overlay. UI thread. Never
        // throws (a failure is logged, Rule #18).
        void _SidePanelSyncSummaryView() noexcept;
        // Agentmaster (UI_THREAD.md §20i item 6): wire the side panel's summary overlay's page handlers — the wrap / truncate /
        // whole-conversation toggles, the ▸ jump, the eligibility resolve, the adjacent-prompt step, the live draft read and
        // clear, Show Transcript — for session `sid`. The session-keyed ones capture `sid` BY VALUE, so a rebind to another
        // session must call this again (_SidePanelBindSummary does, before RebindSummary). Every handler holds the page weakly.
        //   overlay — the side panel's overlay.
        //   sid     — the session it summarizes now.
        // Throws std::bad_alloc only (the std::function copies).
        void _SidePanelWireSummaryHandlers(implementation::AgentTabOverlay& overlay, const std::wstring& sid);
        void _SidePanelApplySettings(); // adopt GLOBAL settings changes (cog Save / cross-window broadcast): dock side live, ⌖ (an owed reveal and the stand-in dropped when it turned off: _SidePanelTabCardApplySetting), wrap/truncate/previous + color-mode pushed into the summary overlay, then a forced rebuild (the new order); the ⋯ menu reads every setting at its next open
        void _SidePanelPersistDefaults(bool width, bool split, bool collapsed, bool summaryHidden = false, bool aiMode = false, bool history = false, bool historyScopes = false, bool searchHidden = false); // the "last one to adjust sets the default" half: freshest-disk RMW of ONLY the flagged AppSettings sidePanel* fields (granular, so a width drag never exports this window's collapse or summary state), keeping _appSettings in step; `history` = what the Closed button lists (both its fields), `historyScopes` = its hover panel's scopes (SIDE_PANEL.md §2r), `searchHidden` = the Search button (§2w)
        void _SidePanelToggleSummary(); // the "Sum" header toggle: show / hide the summary area (and its splitter); hidden switches every card to the RICH session tooltip beside the panel, shown back to the classic floating tip + the bound summary. Persists per window (record autosave) AND as the new-window default (RMW). Never throws: a failed card switch is logged per card (Rule #18)
        void _SidePanelUpdateSumButton(); // pin the "Sum" toggle's IsChecked to !_sidePanelSummaryHidden (after a click and at build) — the member is the truth, the ToggleButton's self-flip is not

        // ===== SIDE_PANEL.md §2w — the Search button, and the buttons the user keeps on the line =====
        // The Search button's click: hide the filter box, the stats line and the chips, or bring them back. What they filter
        // keeps filtering either way. Hiding first gives the keyboard back to the terminal when the box (or a chip) holds it, and
        // closes an AI view, which lives in the box — its conversation and the box's unsent request stay (_sidePanelAiWaits) —;
        // showing brings that view back, else puts the caret in the box, ready to type. Persists like "Sum" (this window's
        // record + the new-window default); logs `[nav] sidepanel search box -> shown|hidden`, never the words in it. Run on a
        // clean tick, never inside the click: it takes away the very row the button's layout stands on. No-op before the panel
        // is built. Never throws: a failure is logged (Rule #18) and the list marked dirty.
        void _SidePanelToggleSearchBar() noexcept;
        // Show or take away the header's second line and the row under it, to match _sidePanelSearchHidden: the box, its AI toggle
        // and the toggle's signals, the gap between the two lines, and the stats + chips row (shown again by the list update that
        // follows, never with a stale count). Every write change-gated. Called by the toggle and once by the build.
        // Never throws (logged).
        void _SidePanelApplySearchBar() noexcept;
        // Repaint the Search button from the members: lit while the box shows, its strokes' color, its blue dot (the box is
        // hidden and something still narrows the list), its tooltip and its item status. Called by the toggle, the build and
        // every list update; change-gated. Never throws (logged).
        void _SidePanelUpdateSearchButton() noexcept;
        // A click in the ⋯ menu's strip: take one header button off the line, or put it back — in EVERY window, now and at the next
        // start. A freshest-disk read-modify-write of AppSettings::sidePanelHiddenButtons alone, adopted here, the line re-laid
        // (_SidePanelApplyDock), the strip repainted and the change broadcast; every other window follows through
        // _SidePanelApplySettings. Changes nothing but the line: what a hidden button switched on stays on.
        //   item - the button (‹ and › are one item).
        // Never throws: a failed save or broadcast is logged (Rule #18), and this window's line shows the click either way.
        void _SidePanelToggleHeaderItem(::Agentmaster::SidePanelHeaderItem item) noexcept;
        // The strip itself (SIDE_PANEL.md §2w "The buttons you see"): one wide menu item holding a cell per header button — its
        // picture over its short name —, lit while the button is on the line. A click in a cell acts at once and the menu stays
        // open, like the Keep awake row's; ← and → move between the cells, Space and Enter switch one.
        //   returns - the item, for _SidePanelFillMoreMenu to append (a plain submenu of check lines when XAML refuses the
        //             row's template, so the choice never leaves the menu).
        //   throws  - what building XAML elements throws; the menu's Opening handler contains it.
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItemBase _SidePanelMakeButtonsStrip();
        // Repaint the open strip's cells from the settings and the keyboard's cell; a no-op while no menu holds one. Never
        // throws (logged).
        void _SidePanelPaintButtonsStrip() noexcept;
        // Repaint one of the header's ‹ › (_TabTrailRefreshButtons decides, for both pairs): its tooltip — with the panel's 3 s
        // wait —, enabled or not, dimmed when a click on it has nowhere to go, its item status. Change-gated on `face`.
        //   direction - negative = ‹, positive = ›.
        //   enabled   - a click or the right-click list has something to offer.
        //   dimmed    - enabled for the list alone.
        //   tip       - the tooltip.
        //   status    - the item status ("" = a click goes somewhere).
        //   face      - all of it as one string: equal to the last one = nothing to write.
        // A no-op before the panel is built. Throws what a XAML write throws (the caller contains it).
        void _SidePanelShowTrailButton(int direction, bool enabled, bool dimmed, const std::wstring& tip, const wchar_t* status, const std::wstring& face);

        // ===== SIDE_PANEL.md §2r, §2w — the Closed button: the closed sessions below the open cards, or alone =====
        // Which sessions the card list holds now (_sidePanelHistoryOn and _sidePanelHistoryOnly as one value). Never throws.
        ::Agentmaster::SidePanelClosedView _SidePanelClosedView() const noexcept;
        // The Closed button's click: step the list on — open sessions → open and closed → only closed → open —, re-pin the button
        // and its picture, persist like "Sum" (this window's record + the new-window default), then list the history (a query on
        // a worker; the list shows "Reading the closed sessions…" until it lands), only leave the open cards out (the answer is
        // there already) or drop it. Logs `[nav] sidepanel sess -> off|on|only`. No-op before the panel is built. Never throws: a
        // failure is logged (Rule #18) and the list marked dirty.
        void _SidePanelStepClosedView() noexcept;
        // Pin the Closed button to the members (after a click and at build): IsChecked, the ✕ on its pile, its item status. The
        // members are the truth, the ToggleButton's self-flip is not. A programmatic IsChecked raises no Click. Never throws (a
        // refused write is logged).
        void _SidePanelUpdateSessButton() noexcept;
        // Ask for a new history query: `debounce` (typing) waits ~200 ms for the next keystroke, otherwise one coalesced
        // Low-priority tick runs it. Collapsed, AI mode or Sess off: only marks it owed (the expand, the AI-off and the Sess-on
        // paths run it). Never throws (a refused dispatcher or timer is logged and the query runs at the next periodic tick).
        void _SidePanelHistoryRequery(bool debounce) noexcept;
        // Start one history query NOW: capture its inputs on the UI thread (the filter record without By State, whose verdict on
        // the closed sessions is the list's own — SidePanelHistoryQueryFilters —, the typed terms, the scopes, the
        // card order, the color mode, the hidden sessions, the fork family, the content hits so far, the clock), bump the query
        // generation and hand them to _SidePanelHistoryQueryAsync; asks the session index for a refresh at most once a minute
        // (a refresh copies the whole index). Never throws (a failure is logged and the query stays owed).
        void _SidePanelHistoryStartQuery() noexcept;
        // The history query's worker (a pool thread): the session index's newest catalog + the registry's archived records ->
        // the closed sessions (no open tab anywhere, not hidden from the Sessions page) -> the text rule (names, + touched paths
        // and the content hits per the scopes) -> the funnel's facets but By State (one verdict for every closed session: the
        // list's own, SidePanelStatesKeepClosed) -> the card order behind the tiers -> one card model per row that passed. Back
        // on the UI thread the result is applied unless a newer query started meanwhile or the page is gone.
        // Only a WEAK page reference crosses the hop (the fire_and_forget rule); every exception is caught and logged.
        //   inputs - the captured inputs (never null).
        winrt::fire_and_forget _SidePanelHistoryQueryAsync(std::shared_ptr<AgentSidePanelHistoryQueryInputs> inputs);
        // Adopt a finished query's result (UI thread): keep it, choose how many rows the list holds (the rows already loaded
        // when the query key is the same, else the first range), refresh the hover panel's count, start the content search the
        // scopes ask for, and run the list update that merges the rows. Never throws (logged).
        //   result - the query's result (never null).
        void _SidePanelHistoryApplyResult(std::shared_ptr<const AgentSidePanelHistoryResult> result) noexcept;
        // Start the background CONTENT search when the scopes ask for one (Your prompts / Claude's replies) and the typed text
        // has a term it has not been searched for: history.jsonl first (your prompts), then the transcripts in ranges, newest
        // first; each range's hits are merged and the history re-queried, so the sessions it finds are added below the others
        // (tier 1) as they are found. A newer text cancels it. Never throws.
        void _SidePanelHistoryMaybeStartContentSearch() noexcept;
        // The content search's worker (a pool thread): see _SidePanelHistoryMaybeStartContentSearch. Weak page only; cancelled
        // by the generation counter it shares with the state; every exception caught and logged.
        //   generation - this search's generation (a newer one cancels it).
        //   key        - the query key it searches for (text + scopes): a hit lands only while the key is still current.
        //   text       - the typed text; scopes - the scope mask; refs - the transcripts to read, newest first.
        winrt::fire_and_forget _SidePanelHistoryContentSearchAsync(uint64_t generation, std::wstring key, std::wstring text, uint32_t scopes, std::vector<::Agentmaster::TranscriptRef> refs);
        // One step of the content search landed (UI thread): merge its hits when the search is still the current one (its
        // generation and key), re-query the history when it found new sessions (they join below the others, tier 1), and note
        // the end. Never throws.
        //   generation, key - the search the hits belong to; ids - the sessions this step found; done - the search ended.
        void _SidePanelHistoryContentHits(uint64_t generation, const std::wstring& key, std::vector<std::wstring> ids, bool done) noexcept;
        // "Grows as you scroll": when the realized rows reach within one viewport of the last loaded closed row and the result
        // has more (SidePanelHistoryNextLoaded), queue ONE Low-priority tick that loads the next range and updates the list —
        // asynchronously, ahead of the user reaching the end. Called after every scroll plan and list update. Never throws.
        void _SidePanelHistoryMaybeAppend() noexcept;
        // Write the list's last line (the bottom spacer's footer): "Reading the closed sessions…" while the first query runs,
        // "Loading 40 more… (120 of 1,284)" while a range is due, "No closed tabs: Closed is off in the header" while the filter
        // asks for closed tabs the list does not hold (SidePanelClosedOffHint), nothing otherwise (collapsed). Returns the
        // height the realize pass must add to the bottom spacer for it (0 when hidden). Never throws.
        double _SidePanelHistoryUpdateFooter() noexcept;
        // The query key the history's text-dependent parts are valid for: the typed text (as it applies) and the scope mask.
        // A result or a content hit computed for another key never decides the open cards' text verdict. Throws std::bad_alloc.
        std::wstring _SidePanelHistoryQueryKey() const;
        // Did the history's extra scopes (touched paths, the content hits) match this OPEN session for the current query key?
        // The open cards' text verdict ORs it with their own rule while "Sess" is on. Never throws.
        //   id  - the open session; key - _SidePanelHistoryQueryKey() of this update.
        bool _SidePanelHistoryOpenTextExtra(const std::wstring& id, const std::wstring& key) const noexcept;
        // The periodic tick's history belt (every ~2.5 s while the panel shows and "Sess" is on): a newer session index
        // published, a tag / note / favorite changed anywhere, the ~60 s refresh of the "ago" texts, or a query owed while it could
        // not run -> one re-query. Never throws.
        void _SidePanelHistoryPeriodic() noexcept;
        // Stop the history's timers and cancel its content search (~TerminalPage: UI-affine calls guarded inside). Never throws.
        void _SidePanelHistoryShutdown() noexcept;
        // A CLOSED card's facts at the gesture (the latest result's row): where a resume launches, its title, whether it was
        // prompted, whether the registry knows it. Returns false when the result has no such row (the list moved on): the
        // caller then reads the registry alone. Never throws.
        bool _SidePanelHistoryFactsOf(const std::wstring& id, AgentSidePanelClosedFacts& out) const noexcept;
        // A closed card's click: a session the registry knows is SELECTED (the summary area peeks it; the Manager lens stays,
        // the session has no card there); one it never knew opens its transcript in the reading view (on a clean tick). Never
        // throws.
        void _SidePanelHistoryClick(const std::wstring& id) noexcept;
        // A closed card's double-click, on a clean tick: a session that opened since jumps to its tab (cross-window); a closed
        // one is resumed as a new tab in this window (_ResumeSessionFromDisk: transcript-gated, the "Claude not detected" gate);
        // one whose folder is not known opens its transcript instead. Never throws.
        void _SidePanelHistoryOpen(const std::wstring& id) noexcept;
        // The right-click menu of a CLOSED session — shared by the "Sess" history's cards and the AI view's closed results:
        // Resume here (Jump to Tab once it opened) · Fork here… · Open New Session Here… · Show Transcript · Copy ▸ (Session Id,
        // Folder Path). Lazily filled on Opening from the facts AT OPEN TIME. Throws what XAML throws (callers contain it).
        //   id         - the session.
        //   factsAt    - reads the session's facts when the menu opens (the surface's own record of it); its answer is used
        //                when the registry has no record.
        //   openNow    - what "Resume here" does: the surface's double-click (it re-reads the registry and defers itself).
        //   logWhere   - the surface's words in the log lines ("side panel AI search", "side panel history").
        //   forkOrigin - the fork request's origin tag ("sidepanel-ai", "sidepanel-history").
        winrt::Windows::UI::Xaml::Controls::MenuFlyout _SidePanelMakeClosedSessionMenu(const std::wstring& id,
                                                                                        std::function<AgentSidePanelClosedFacts()> factsAt,
                                                                                        std::function<void()> openNow,
                                                                                        std::wstring logWhere,
                                                                                        std::wstring forkOrigin);
        // The Sess hover panel (the user's "When Sess is hovered, show a modal" — their pick "Count, then scopes"): resting on Sess
        // for Windows' menu delay opens it under the button; it stays while the pointer is over the button or the panel and
        // closes ~0.4 s after it left both, on an outside press, on a click into the terminal, or when the panel collapses.
        //   overButton - the event is the button's (else the panel's); entered - PointerEntered (else PointerExited).
        void _SidePanelSessHover(bool overButton, bool entered) noexcept;
        void _SidePanelOnSessTimer() noexcept; // the hover timer's one-shot tick: open or close as the pending intent says, judged against the state NOW. Never throws
        bool _SidePanelEnsureSessPanel() noexcept; // build the hover panel's popup and card once (Root()-parented, dark, its outside-press hook registered once). Returns false when it cannot be built (logged). Never throws
        void _SidePanelOpenSessPanel() noexcept; // fill the panel (count, scopes) and open it under the Sess button, aligned on the button's outer edge. Never throws
        void _SidePanelCloseSessPanel(std::wstring_view reason) noexcept; // close the panel (a no-op when closed); logs `[nav] sidepanel sess panel close (<reason>)`. Never throws
        bool _SidePanelSessPanelOpen() const noexcept; // is the hover panel on screen? Never throws
        void _SidePanelPlaceSessPanel() noexcept; // put the open panel under the Sess button, aligned on its outer edge, clamped to the window. Never throws
        void _SidePanelRefreshSessPanel() noexcept; // rewrite the open panel's count lines and its rows' checks in place (after a query, a pick, a Sess click). Never throws
        void _SidePanelToggleHistoryScope(uint32_t bit) noexcept; // a scope row's click: flip that scope, persist (this window + the default), refresh the rows, re-query (and start / cancel the content search). Never throws
        void _SidePanelApplyCardTipMode(AgentSidePanelCardView& view, const std::wstring& id, bool rebuildTags, const ::Agentmaster::SessionInfo* lean); // switch ONE card to the tooltip mode the summary state asks for: hidden -> silence its floating tips (card, timing, "+N") and arm its rich tooltip host; shown -> clear the host and give the floating tips back. `rebuildTags` re-makes the tag strip (its "+N" tip follows the mode); `lean` is the card's lean session row for the arm-build (null -> a GetWithoutQueue). Never throws (logged)
        void _SidePanelArmCardToolTip(AgentSidePanelCardView& view, const std::wstring& id, const ::Agentmaster::SessionInfo* lean); // create the card's AgentSessionToolTipHost (placement beside the panel), wire its hover/wheel hooks once, and arm-build the header-only card (no transcript analyze) so ToolTipService has a hosted tooltip before the first hover. Throws what the host/XAML throws (callers contain it)
        void _UpdateSidePanelCardToolTip(const std::wstring& id, bool swapWhileOpen = false, bool kickSummary = true, const ::Agentmaster::SessionInfo* lean = nullptr, bool tabCard = false); // `tabCard`: the stand-in's (SIDE_PANEL.md §2x) instead of the list card's; the side-panel CARD surface of the rich session tooltip: resolve the session (lean row, else GetWithoutQueue), clear on gone/archived, else the SHARED _PushSessionToolTipCard with key SidePanelToolTipKey(id), the card model's resolved tags, and the room beside the panel as the width. A no-op unless the summary is hidden and the card has a host. Throws what the push throws (callers contain it)
        void _OnSidePanelCardToolTipHover(const std::wstring& id, bool tabCard); // `tabCard`: as above; the card host's PointerEntered callback: the hover-time build (fresh state + "ago", kicks the mtime-gated summary load) and, for a hover that starts CLOSED, the scroll reset to the top of the body — the tab's own hover recipe
        bool _ScrollSidePanelCardToolTip(const std::wstring& id, int wheelDelta, AgentToolTipWheelSource source, bool tabCard); // `tabCard`: as above; the card host's wheel callback, for a notch over the side-panel card (source Owner, src=card) or over its open rich card (source Card, src=card-tip): scroll the OPEN card's body (_ScrollSessionToolTipBody); false (body fits / no card / not hidden mode) leaves an Owner notch to the cards list's own ScrollViewer. Never sets _tooltipWheelClaimed (that flag belongs to the tab row's belt). Throws std::bad_alloc formatting the log line only (the host's handlers contain it)
        std::optional<AgentSessionToolTipPlacement> _SidePanelCardToolTipPlacement(const winrt::Windows::UI::Xaml::FrameworkElement& card); // the card host's placement provider: Right of the panel (docked left) / Left of it (docked right) — a PlacementRect spanning the whole panel + its splitter in the card's coordinate space, so the card opens just past the panel's edge, vertically on the hovered card. nullopt while the card / panel has no size. Never throws (a failed transform is logged, nullopt)
        double _SidePanelCardToolTipRoomWidth(); // the px the terminal side has for the card beside the panel (content area - panel - splitter - the framework's 20px gap - a margin); 0 when unmeasured (the push then uses the flat 660). Never throws
        void _SidePanelSuspendCardToolTip(const std::wstring& id); // a tag ribbon / "+N" of this card is hovered: DETACH its rich tooltip (the framework closes it — no IsOpen write) so it never floats beside the panel under the tag hover panel; the next hover over the card's body re-attaches it (the push's !Attached condition). A no-op in the classic mode. Both cards of the session, when the tab on screen's stand-in (SIDE_PANEL.md §2x) has one too
        void _SidePanelDropCardToolTip(AgentSidePanelCardView& view, const std::wstring& id); // before a card leaves the list (remove / reset): shut its tooltip host down (detach + drop callbacks — a ToolTip left attached to a dropped element is the islands leak class) and forget its surface-keyed signature + scroll state. Never throws
        void _SidePanelToggleCollapsed(); // collapse to the floating, self-hiding leather card / expand back; persists per window (record autosave) AND as the global default (RMW)
        // --- The collapsed card's AUTO-HIDE (SIDE_PANEL.md §2m, §2q) ---
        // One pointer event over the content area (a move or a press, handled ones too), judged by the card's rule
        // (::Agentmaster::NextSidePanelStripReveal): the pointer coming near shows it — within 25 DIPs of the card's edge
        // band (any height), or, once this window's panel went unopened for more than 5 days of use, within 15 DIPs of the
        // card itself (SIDE_PANEL.md §2t; it also counts the day of use first: _SidePanelCardNoteDayOfUse) — moving away
        // hides it, a press near it that is not on the card sends it away until the pointer has left. ⚠ Runs for EVERY
        // pointer move over the content while the window lives: its first test (the panel is collapsed) is all an
        // expanded panel pays.
        //   e       - the routed event (its position is read relative to ContentArea).
        //   press   - true for PointerPressed, false for PointerMoved.
        //   returns - nothing; a no-op before the panel is built and while it is expanded.
        //   throws  - nothing: a failed read is logged (Rule #18) and leaves the card as it was.
        // Since UI_THREAD.md §20f its handlers sit on ContentArea only while the panel is collapsed, and the move handler only
        // until the message loop feeds this window (ContentPointerMoved); a press also re-reads the area's origin in the
        // island (_sidePanelAreaOriginX/Y) from the event's two points. The judging itself is _SidePanelStripJudge.
        void _SidePanelStripOnPointer(const winrt::Windows::UI::Xaml::Input::PointerRoutedEventArgs& e, bool press) noexcept;
        // The card's rule for one pointer event, wherever it came from (a XAML handler or the message loop): count the day of
        // use (_SidePanelCardNoteDayOfUse) BEFORE "near" is judged, judge "near" under this window's reach, run
        // ::Agentmaster::NextSidePanelStripReveal and apply its answer (_SidePanelStripApply).
        //   press     - a press (true) or a move (false).
        //   x, y      - the pointer relative to ContentArea's top-left, DIPs.
        //   inContact - a mouse button is held, or a pen or a finger is down.
        //   hovers    - the device moves the cursor (a mouse or a pen); false for a finger.
        //   onButton  - the press landed on the card's own button (only a press asks; false for a move).
        //   returns   - nothing; the callers have checked the panel is built and collapsed.
        //   throws    - nothing: a failed read is logged (Rule #18) and leaves the card as it was.
        void _SidePanelStripJudge(bool press, double x, double y, bool inContact, bool hovers, bool onButton) noexcept;
        // Bring the card's pointer watch in line with the panel's state, from every layout apply (every collapse, expand,
        // dock flip and area size change passes through it): attach the PRESS handler while collapsed, the MOVE handler while
        // collapsed and the loop has not fed this window yet, remove each otherwise; refresh the area's cached origin while
        // collapsed; and raise ContentPointerMovesWantedChanged when "wanted" (built and collapsed) flips, so the AppHost
        // starts or stops handing moves to ContentPointerMoved. Change-gated: an apply that changes nothing touches nothing.
        //   returns - nothing.
        //   throws  - nothing: a failed AddHandler / RemoveHandler is logged and retried at the next apply (the attached
        //             flags change only after a call succeeded).
        void _SidePanelUpdatePointerWatch() noexcept;
        // Re-read ContentArea's top-left in the island's DIPs (TransformToVisual(nullptr)) into _sidePanelAreaOriginX/Y: the
        // offset a loop move subtracts. One transform object per call, from the layout apply only — never per move.
        //   returns - nothing; the cached origin is kept when the area cannot be read (out of the live tree).
        //   throws  - nothing (logged).
        void _SidePanelRefreshAreaOrigin() noexcept;
        // Make the card's state `shown` / `dismissed`: its opacity and hit-testing, its item status ("hidden" while
        // hidden), the linger's end when it hides, and the watch (running exactly while shown or dismissed, after a mouse or
        // pen — never after a finger, whose taps the watch cannot judge). Writes XAML only when `shown` changed; a card about
        // to show is re-skinned first if the display scale moved (_SidePanelStripSkin, change-gated). The ONE writer of
        // _sidePanelStripShown / _sidePanelStripDismissed.
        //   shown     - the card is on screen.
        //   dismissed - it stepped aside and waits for the pointer to leave (never with `shown`).
        //   returns   - nothing.
        //   throws    - nothing: a failed XAML write (a window tearing down) is logged; the flags are set first, so the
        //               rule's next event still judges the right state.
        void _SidePanelStripApply(bool shown, bool dismissed) noexcept;
        // The watch's tick: read the mouse cursor and apply the "away" half of the rule (hide the card, or arm it again,
        // once the cursor is no longer near; never show it). Hides and stops when the panel is no longer collapsed.
        //   returns - nothing.
        //   throws  - nothing (logged).
        void _SidePanelStripWatchTick() noexcept;
        // Is the mouse cursor near the card's place right now? Screen pixels -> this window's client pixels -> island DIPs
        // -> ContentArea-local (_DockProbeHit's recipe), then ::Agentmaster::SidePanelCardPointerInReach under this window's
        // reach (SIDE_PANEL.md §2t) — the same "near" as the pointer events', so the watch never hides a card they keep.
        //   nearStrip - receives the answer when the call returns true.
        //   returns   - false when it cannot tell (no window handle, no XAML root, a failed read): the caller then changes
        //               nothing, because a wrong "away" would hide a card the pointer rests on at every tick.
        //   throws    - nothing (logged).
        bool _SidePanelStripCursorNear(bool& nearStrip) noexcept;
        // The panel was just collapsed by the user: show the card and start its linger (kSidePanelStripCollapseLingerMs),
        // so they see where the panel went before it hides itself. Not called for a window that opens collapsed.
        //   returns - nothing; throws nothing.
        void _SidePanelStripShowAfterCollapse() noexcept;
        // Dress the collapsed card in the cog's leather (SIDE_PANEL.md §2q; AppSettings::sidePanelCardLeather — Cognac &
        // Cream or Charcoal & Silver) for the current dock and display scale: the button's body brushes (rest, and the
        // hover / pressed tones its own visual states paint, retinted IN PLACE after the first call —
        // AgentInstallLeatherBodyBrushes has why), its corners (square on the docked edge), and its face (rebuilt only for a
        // new leather or scale; mirrored for a right dock). CHANGE-GATED on _sidePanelStripSkinKey, so the callers can run it
        // freely: the build (BEFORE the button enters the tree, so its template finds the brushes), every layout apply (a
        // dock flip), a show (a scale change), the cog's Save and the cross-window settings broadcast (a leather switch).
        //   returns - nothing; a no-op before the card is built.
        //   throws  - nothing: a failed skin is logged (Rule #18), keeps the old key and is tried again by the next caller.
        void _SidePanelStripSkin() noexcept;
        // True while the after-collapse linger runs.
        //   returns - whether _sidePanelStripLingerUntilTick lies ahead; throws nothing.
        bool _SidePanelStripLingering() const noexcept;
        // --- The collapsed card's REACH (SIDE_PANEL.md §2t; the rule is AgentMaster/SidePanelCardReach.h) ---
        // A DAY OF USE: the pointer is over this window's content with its panel collapsed (called by
        // _SidePanelStripOnPointer, whose first test already left an expanded panel out). Reads the local date at most once a
        // minute (_sidePanelCardDayCheckDueTick); the first event of a later local day counts that day
        // (::Agentmaster::SidePanelCardDaysAfterUse), schedules the window record's save and logs one [sidepanel] line —
        // so the event that brings the 6th day already judges with the card-only reach.
        //   returns - nothing; between the minute's reads it only compares one tick.
        //   throws  - nothing: the save's or the log's failure is logged (Rule #18); the count stays moved in memory and
        //             the next save writes it.
        void _SidePanelCardNoteDayOfUse() noexcept;
        // The panel was OPEN today: _SidePanelToggleCollapsed calls it after every flip — an expand (the user opened it) and
        // a collapse (a time it was open just ended) both start this window's count over
        // (::Agentmaster::SidePanelCardDaysAfterOpen), so the card has the whole edge again for 5 days of use. Logs one
        // [sidepanel] line when that gives a counted window its edge back; the toggle's own record save writes the count.
        //   collapsed - the panel's state after the flip (only the log line's words).
        //   returns   - nothing.
        //   throws    - nothing: a failed log line is logged (Rule #18).
        void _SidePanelCardNotePanelOpen(bool collapsed) noexcept;
        void _SidePanelFlipDock(); // flip left<->right: RMW the GLOBAL sidePanelOnLeft, re-dock THIS window live (other windows re-dock via the settings broadcast)
        // --- The header's ⋯ MENU (SIDE_PANEL.md §2i) ---
        // Fill the ⋯ button's MenuFlyout from the live state, at every open (the caller emptied it): Scroll to the selected
        // tab (⌖, checked while on) · Card scope ▸ (LOCAL / GLOBAL, the current one checked) · Card order ▸ (MOST ACTIVE ·
        // MOST RECENT · NEWEST · OLDEST · A–Z, the current one checked) · a separator · the strip of the header's buttons
        // (_SidePanelMakeButtonsStrip, am.side.buttons; a pick keeps the menu open) · ‹ › go to ▸ (the tab you were at / the
        // tab on the left or right, the current one checked) · a separator · Dock on the left / right (⇄) ·
        // Collapse the side panel (« / », pointing toward the docked edge) · a separator · Keep awake (the app-wide Keep Awake as a
        // segmented row, Off · Always · While running: _MakeKeepAwakeMenuItem, am.side.keepAwake; a pick keeps the menu open) ·
        // Sessions… (the Sessions browser:
        // _ShowSessionsPage — the tab row ▾ menu's item, copied whole) · Settings (the Agent Manager's cog, over the tab on
        // screen: _OpenAgentmasterSettingsInPlace, the seam the ▾ menu and the launcher share). Each icon is a Segoe UI Symbol
        // glyph left of its text — Sessions…' and Settings' are the icon font's History and cog, the glyphs of the ▾ item and
        // the ⚙ button; each item carries the old button's AutomationId and tooltip, or — for the two that replaced no
        // button — an id of its own (Sessions…: am.side.sessions, Settings: am.side.settings); every tip waits 3 s
        // (kSidePanelButtonTipDelay); every command runs through _SidePanelRunMenuCommand.
        //   menu    - the ⋯ button's MenuFlyout, already emptied.
        //   returns - nothing.
        //   throws  - what building XAML elements throws (hresult_error, bad_alloc); the Opening handler contains and logs it,
        //             leaving an empty menu rather than a dead button (Rule #18).
        void _SidePanelFillMoreMenu(const winrt::Windows::UI::Xaml::Controls::MenuFlyout& menu);
        // Run one ⋯ menu command on the NEXT dispatcher tick, not inside the item's Click: the menu is still closing then and
        // hands focus back as it goes, and a collapse or a dock flip re-lays the very header the menu is anchored to (the
        // board menus' defer-one-tick rule; no tree change inside a pointer handler). Each command re-checks the live state
        // first, so a setting another window changed while the menu was open is never flipped back by a stale menu.
        //   what    - the command's name for the log line a failure writes ("dock", "card scope", ...).
        //   command - the work, given this page; it may call any private member (it is written inside one).
        //   returns - nothing.
        //   throws  - nothing: a refused enqueue (the window tearing down) and a throwing command are both logged
        //             (Rule #18) — the click is lost, nothing else changes.
        void _SidePanelRunMenuCommand(std::wstring_view what, std::function<void(TerminalPage&)> command);
        // Agentmaster's settings IN PLACE (SIDE_PANEL.md §2i "Settings over the tab") — the ONE way to them outside the Agent
        // Manager page's own ⚙, shared by the side panel's ⋯ ▸ Settings (the user's request of 2026-11-20: "put last a
        // Settings with cog icon like in agent manager tab. this will open settings in the tab we are at"), the tab row ▾
        // menu's "Agentmaster settings" (_TabRowMenuFill) and the "+" launcher footer's (the user's request of 2026-11-26:
        // "the V at the top bar (next to +) settings sends user to the agent manager page and it should not. In both cases
        // have settings open in-place page like it does in agent manager page"). It never changes what is on screen:
        //   - a TAB on screen: the Agent Manager's own cog shown over this window's content area
        //     (AgentManagerContent::ShowSettingsOverlayIn) — the tab stays selected under the dim, never the page; the
        //     keyboard goes into the card, and when it closes (Save, Cancel, a click on the dim) back to where it was before
        //     (the terminal: _ReturnKeyboardAfterPanel). A cog left open on the hidden page moves over with its edits;
        //   - the AGENT MANAGER PAGE on screen: the page's cog in place, what its ⚙ does — or nothing when it is open
        //     already, so the user's unsaved edits are never refilled;
        //   - the SESSIONS BROWSER on screen (the ▾ menu and the launcher stay reachable above it): it is closed first, as
        //     its Back closes it (_HideSessionsPage), then the settings open over what it covered — the browser is a Root
        //     child ABOVE the content area, so a cog shown under it would take the keyboard where nobody can see it;
        //   - a window whose side panel was NEVER BUILT: the terminal column's focus guard is registered by
        //     _InitAgentSidePanel, so without it a cog over a tab could lose keystrokes to the claude under the dim; the
        //     page is shown and its cog opened there instead (the ▾ menu's and the launcher's behavior before 2026-11-26).
        // Run one dispatcher tick after the click that asked (the menus' command ticks; the launcher's low-priority tick,
        // queued behind its own focus hand-back), when the asking menu or card has closed and handed the focus back: where
        // the focus is then is what the cog's close gives the keyboard back to.
        //   origin  - who asked, for the [nav] lines ("side panel", "tab row menu", "launcher").
        //   returns - nothing.
        //   throws  - what reading the focus or the content area throws (hresult_error); every caller's tick logs it
        //             (Rule #18). The cog's own open never throws (ShowSettingsOverlayIn contains and logs its failures).
        void _OpenAgentmasterSettingsInPlace(std::wstring_view origin);
        // Part of every change of what is on screen (_ApplyAgentTabSelection: a tab switch, a closed tab's successor, the
        // Agent Manager page shown): a cog shown over the tab (_OpenAgentmasterSettingsInPlace, whichever way asked for it)
        // goes back onto the Agent Manager page, STILL OPEN with its unsaved edits (AgentManagerContent::ParkSettingsOverlay)
        // — the user moved away from the tab it was over, and the page shows it whenever they come back to it (any way to
        // the settings brings it over a tab again). When the cog held the keyboard as it moved, the keyboard goes to what is
        // on screen now (_FocusCurrentTab).
        //   reason  - what changed the screen, for the [nav] line ("tab switch", "agent manager page").
        //   returns - nothing. A cog not over the window: one weak-reference read, nothing else.
        //   throws  - nothing (logged, Rule #18).
        void _ParkAgentmasterSettings(std::wstring_view reason) noexcept;
        // --- The header's "+" LAUNCHER (SIDE_PANEL.md §2e) ---
        // The "+" Click: close the open card, else open it at the press point (or the button, for a Click without a
        // press). Consumes the recorded press. Never throws (the open and the close contain their own failures).
        void _SidePanelToggleLaunchCard();
        // Build the card ONCE (the dark card, its six Button brushes, the Claude-only launch bar with its host, the key
        // handlers, the Root()-parented Popup) and register the two Root() hooks it needs (the outside-press close and
        // the window-resize re-placement). Returns true when the card exists (built now or before), false when the
        // build failed — logged (Rule #18); the next "+" click tries again from scratch.
        bool _SidePanelEnsureLaunchCard();
        // Open the card: build it if needed, anchor it (`fromPress` = at the recorded press point, else under the "+"
        // button), copy the Agent Manager's box text into it, fit the box to the window and place the card toward the
        // window's center (PointerCardPlacement.h), then queue _SidePanelFinishLaunchCardOpen for the next dispatcher
        // tick (the card's layout pass, the caret in its box, its folder list OPEN under the box — the user's rule of
        // 2026-10-19; before, the list stayed closed until a click or a keystroke). Logs [nav] sidepanel launcher open.
        // Never throws (a failure is logged and the card stays closed).
        //   fromPress - true when _sidePanelLaunchAnchor holds the press that led to this open.
        void _SidePanelOpenLaunchCard(bool fromPress);
        // The open's second half, one dispatcher tick after _SidePanelOpenLaunchCard (the card is realized by then):
        //   1. lay the card out at the offsets the open wrote — one synchronous layout pass (UIElement::UpdateLayout),
        //      because a popup's child moves to new offsets only in a layout pass, and a list anchored before it covered
        //      the box and Launch (2026-10-12);
        //   2. focus the box programmatically (the caret in it; a refused focus is logged — keys then still go to the
        //      terminal);
        //   3. open the box's folder list right under it (AgentLaunchBar::OpenPathPicker), so the list shows whenever the
        //      card does (the user's rule, 2026-10-19).
        // A no-op when the card closed before the tick ran. Never throws: each step is guarded and logged on its own
        // (Rule #18), so a failed layout or focus still opens the list (the bar's re-anchor round then corrects a stale
        // anchor one frame later).
        void _SidePanelFinishLaunchCardOpen();
        // Close the open card: drop an armed key, dismiss the bar (its drop-down closed, the box normalized), mirror the
        // box's final text into the Agent Manager's box, close the Popup and log [nav] sidepanel launcher close
        // (<reason>). When the card held keyboard focus, focus goes back to the current tab on a later tick
        // (_FocusCurrentTab) — a press on a focusable element (the terminal, a text box) keeps the focus it took. A
        // no-op when the card is closed. Never throws.
        //   reason - why it closed, for the log ("outside press", "esc", "+ again", "launch", "tab switch", ...).
        void _SidePanelCloseLaunchCard(std::wstring_view reason);
        // Coalesce a fit + placement of the OPEN card onto one later dispatcher tick: the only legal path from a
        // layout-driven trigger (the card's / Root's SizeChanged, the bar's layout callback) — moving a parented
        // Popup inside a layout pass is the E_LAYOUTCYCLE fail-fast. Never throws (a failed enqueue re-arms the latch).
        void _SidePanelQueueLaunchCardPlacement();
        // Place the card at _sidePanelLaunchAnchor with PlacePointerCard (corner at the anchor, extending toward the
        // window's center, clamped 8 DIP inside Root()), reading the card's live size (its DesiredSize before the first
        // arrange). Writes the Popup offsets only when they change. Never throws (logged; the card keeps its offsets).
        void _SidePanelPlaceLaunchCard();
        // Size the card's box for the window: from 160 to 504 DIPs (the Agent Manager's comfortable width), whatever
        // the window leaves beside the agent chip, Launch and Fork. A fixed width (Min = Max), so the card does not
        // change size while you type. Written only when it changes. Never throws (logged).
        void _SidePanelFitLaunchBox();
        // Mirror the card's box text into the Agent Manager's box (AgentManagerContent::SetLaunchBoxText) — the two
        // boxes show the same text (the user's "keep the last, same one we have in agent manager tab"). A no-op without
        // a card or a Manager. Never throws (logged).
        void _SidePanelSyncLaunchTextToManager();
        // True when a press whose source is `source` is INSIDE the launcher: the card, the bar's drop-down, the "+"
        // button (its Click toggles), or the content of another open popup (the "Specify a model" prompt the Launch
        // hover menu opens). Everything else is an outside press. Never throws (a failed walk answers false: close).
        //   source  - the press's OriginalSource.
        //   returns - true = keep the card open.
        bool _SidePanelLaunchPressIsInside(const winrt::Windows::UI::Xaml::DependencyObject& source);
        // True while the card's Popup is open. Never throws (a failed read answers false).
        bool _SidePanelLaunchCardOpen() const noexcept;
        // --- THE LAUNCHER PANEL (TAB_STRIP.md "The + button: the launcher", SIDE_PANEL.md §2e) ---
        // The shared second half of every open of the launcher card, after the caller set the anchor
        // (_sidePanelLaunchAnchor), _launcherFromTabStrip / _launcherFromMenu, _launcherPlace and _launcherPreviousId: drop an armed
        // key; put the folder in the box (`folder`, else the focused tab's — _LauncherFolderForFocusedTab, the user's pick "Focused
        // tab's folder"); apply the remembered kind (AppSettings::launcherKind; Claude for a menu's "Open New Session Here…");
        // light Default and rebuild the pills; open the MESSAGE and TITLE rows (what was typed a moment ago comes back); show or
        // hide the rows; fit the box; open the Popup; place it at its real size now; log `[nav] <navLine>`; and queue
        // _SidePanelFinishLaunchCardOpen (the layout pass, the caret, the folder list open under the card). Never throws: a failure
        // is logged and the card is closed again.
        //   navLine - the [nav] words ("sidepanel launcher open (at the click)", "tab strip launcher open (+ click)", ...).
        //   folder  - the folder the box opens on; "" = the focused tab's.
        void _LauncherShowCard(std::wstring_view navLine, const std::wstring& folder);
        // Open the card for a menu's "Open New Session Here…" (AI_TITLES.md §14): its corner at the pointer, `folder` in the box,
        // the caret in the message (the folder is chosen already), the new tab opening at `place`. One dispatcher tick later, so the
        // menu has closed and given the keyboard back first. A card that is up already is closed and reopened here.
        //   folder     - the folder the menu line's "Here" names.
        //   previousId - the session whose menu it was ("" = none): a guess at titles may go on it.
        //   place      - where the new tab opens.
        // Never throws (logged).
        void _LauncherOpenForMenu(const std::wstring& folder, const std::wstring& previousId, LaunchPlace place) noexcept;
        // An open by one of the two "+" buttons: who owns the card, where its launch goes (the end of the strip; behind the Agent
        // Manager page while it shows), and the session the user is on. Never throws (logged; no previous session then).
        //   fromTabStrip - the tab strip's "+", else the side panel's.
        void _LauncherNotePlusOpen(bool fromTabStrip) noexcept;
        // The name a Claude launch from the card gives by itself: the box's folder under the cog's naming rule, as
        // _LaunchClaudeSession derives it ("claude" for a folder that yields none). Never throws (logged; "" then).
        std::wstring _LauncherAutomaticTitle() const noexcept;
        // Open the launcher card from the TAB STRIP: under the strip's "+" (its bottom center — the window's top center when the
        // strip is hidden, focus mode), toggled closed when it is open from the strip already and `toggle` is set (a second
        // click on "+"), otherwise re-opened here. Called by the "+" click (no Alt / Shift / Ctrl: those keep Windows
        // Terminal's split pane / new window / elevated), by the openNewTabDropdown action (Ctrl+Shift+T and Ctrl+Shift+Space in
        // Agentmaster's defaults) and by a folder dropped on "+". Never throws (logged).
        //   origin - why, for the [nav] line ("+ click", "keys", "folder dropped").
        //   folder - the folder the box opens on ("" = the focused tab's; a drop names the dropped one).
        //   toggle - a second click closes an open strip card instead of reopening it.
        void _LauncherOpenFromTabStrip(std::wstring_view origin, const std::wstring& folder, bool toggle) noexcept;
        // The folder a "+" opens the launcher on — the focused tab's (LauncherRules.h PickLauncherFolder): a managed session's
        // effective working folder, else a shell's OSC 9;9 folder, else the folder the Fleet Observer read for that shell, else
        // the Agent Manager's launch box text (the page is up, or a fresh shell). Only existing folders are taken from the tab.
        // Never throws (a failed read skips that source; logged).
        //   returns - the folder, or "" when nothing names one.
        std::wstring _LauncherFolderForFocusedTab() noexcept;
        // The kind chip's SHELLS: Windows Terminal's new-tab menu (GlobalSettings().NewTabMenu(): remaining profiles, matched
        // profiles, folders, separators) flattened into LaunchShellChoice entries, the way _CreateNewTabFlyoutItems reads it
        // (an empty folder dropped, an auto-inline folder of one entry inlined; actions left out — they start no shell). Read
        // fresh at every call, so a profile added in the settings shows at once. Never throws (logged; an empty list then).
        std::vector<::Agentmaster::LaunchShellChoice> _LauncherShellChoices() noexcept;
        // One level of that walk (recursive for folders). Throws what the settings model's accessors throw (contained by the
        // caller).
        //   out     - where the entries go.
        //   entries - one level of the new-tab menu.
        void _LauncherAppendShellChoices(std::vector<::Agentmaster::LaunchShellChoice>& out,
                                         const winrt::Windows::Foundation::Collections::IVector<Microsoft::Terminal::Settings::Model::NewTabMenuEntry>& entries);
        // Open a Windows Terminal profile as a new tab — the kind chip's shell launch from any launcher: NewTerminalArgs with the
        // profile's GUID and `dir` as the starting directory ("" = the profile's own), through _MakePane + _CreateNewTabFromPane,
        // so the tab is exactly the one Windows Terminal's new-tab menu opened. Over the Agent Manager page the new tab shows
        // (a shell has no card on the page to select). Logs `[nav] launcher shell …`. Never throws (logged).
        //   dir            - the folder ("" = the profile's starting directory).
        //   profileGuid    - the profile's braced GUID.
        //   profileName    - its name (the log only).
        //   origin         - which launcher ("launcher card", "agent manager row").
        //   insertPosition - the strip slot (-1 = the end / Terminal's newTabPosition): a card opened from a tab's menu names one.
        void _LauncherSpawnShell(const std::wstring& dir, const std::wstring& profileGuid, const std::wstring& profileName, std::wstring_view origin, uint32_t insertPosition = static_cast<uint32_t>(-1)) noexcept;
        // Rebuild the MODEL / PRESET pills when their inputs changed (the launch models, the visible presets, the custom pick,
        // the lit target): Default · each launch model · Specify… (· the custom pick) and each visible preset, or one "Add
        // presets…" while there is none. The lit pill is the bar's LaunchTarget. Pills never take focus (the caret stays in the
        // box). Never throws (logged; the previous pills stay).
        void _LauncherRebuildPills() noexcept;
        // A pill's pick: the bar's target becomes `target` ("" = Default, a model id, "@<presetId>") and the pills re-light.
        // Never throws (logged).
        //   target - the pick.
        void _LauncherSelectTarget(const std::wstring& target) noexcept;
        // Show the MESSAGE, TITLE, MODEL and PRESET rows only while Launch starts a NEW Claude session (LauncherShowsModelRows: not
        // for Codex, a shell, or a session id in the box); a PRESET row with no pill stays collapsed. Called at every open and on every
        // change of the bar (its layoutChanged). Writes Visibility only on a change. Never throws (logged).
        void _LauncherUpdateRows() noexcept;
        // Remember the bar's kind as the GLOBAL launcherKind (a freshest-disk read-modify-write of settings.json, the
        // transcript overlay's idiom), so the next open — in any window — starts on it. Called on a USER's pick only. Never
        // throws (logged; the pick still applies to this card).
        void _LauncherRememberKind() noexcept;
        // Dress the tab strip's "+" as Agentmaster's (called once, right after the page takes the button from the tab row): its
        // AutomationId (am.strip.new), a tooltip saying what it opens and what the modifier clicks keep (AgentSetTitledTip — the
        // XAML one was removed: the shared tip would replace and then clear it), and a PreviewKeyDown that turns the split
        // button's own "open the drop-down" keys (Alt+Down, F4 — Windows Terminal's profile flyout, still attached) into the
        // launcher. Never throws (logged).
        void _LauncherDecorateNewTabButton() noexcept;

        // ---- Agentmaster: the AUTO-HIDING TAB ROW and the strip's ▾ menu (TerminalPage.AgentTabRow.cpp; TAB_STRIP.md
        // "Auto-hiding the tab row"). The window host (NonClientIslandWindow) floats and hides the title bar by the pure rule
        // AgentMaster/TabRowAutoHide.h; the page owns the setting, the hold, the peeks and the ▾ menu. UI thread, all.
        // Decide what THIS window tells the AppHost — auto-hide on (AppSettings::autoHideTabRow, when tabs are in the title bar),
        // held out (the Agent Manager page on screen, the user's "Stay out on the Manager page") and the top edge's no-reveal
        // ends (_TabRowNoRevealEnds: the open side panel; only while on) — and raise TabRowAutoHideChanged when any changed (an
        // end by half a DIP or more). Called at engine init, after every flip of the setting (this window's or a broadcast),
        // whenever the Agent Manager page shows or hides, at the end of every side panel layout apply (an expand or a
        // collapse, a dock flip, a width drag, a window resize: _SidePanelApplyLayout), and whenever the Sessions page shows,
        // hides, is dismissed by a tab switch or restored (it covers the panel). Cheap and change-gated, so a caller that
        // changed nothing raises nothing. Never throws (logged).
        void _ApplyTabRowAutoHide() noexcept;
        // The top edge's NO-REVEAL ENDS (TAB_STRIP.md "Never from above the open side panel"; the user's request of
        // 2026-11-28: "When sidemenu is open but top bar is auto-collapsed, dont let top bar open if its above side menu"):
        // the side panel's column plus its splitter, in DIPs from the window edge it is docked to, while the panel is
        // EXPANDED and ON SCREEN — {0, 0} while it is collapsed (its leather card floats over the content and takes no
        // column), not built yet, or covered by the Sessions page (a full-window page over ContentArea, the panel included).
        // Read from ContentArea's column definitions, which _SidePanelApplyLayout writes in pixels before the layout pass
        // that applies them, so it is current from inside that apply (an ActualWidth would still be the old one). Assumes,
        // as the page's XAML has it, that ContentArea spans the island's whole width from its left edge.
        //   returns - {DIPs from the left edge, DIPs from the right edge}; one of them is 0 (the panel has one dock).
        //   throws  - nothing: a failed XAML read is logged (Rule #18) and answers {0, 0} — the row then reveals above the panel
        //             too, the behavior without this rule, until the next apply.
        std::pair<double, double> _TabRowNoRevealEnds() noexcept;
        // THE ONE WRITER of AppSettings::autoHideTabRow (the ▾ menu item, the cog's switch): a freshest-disk read-modify-write
        // of that one field, adopted here, applied to this window, broadcast to every other (each applies it live), and the
        // cog's switch re-synced. `source` names the writer in the [nav] line. No-op when the value is already `on`. Never
        // throws (a failed broadcast is logged; the others then adopt it at their next broadcast or launch).
        void _SetTabRowAutoHide(bool on, std::wstring_view source) noexcept;
        // PEEK: ask the window host to bring the auto-hidden row out for `durationMs` (TabRowAutoHide.h kTabRowPeekMs after a
        // keyboard tab switch; kTabRowLauncherPeekMs, `instant`, before the launcher anchors under +; kTabRowTabDragPeekMs while
        // another window's tab is dragged over this one, _TabRowTabDragOver). A no-op while this window does not auto-hide its
        // row. The window host logs the reveal ("[tabrow] reveal (peek)"). Never throws.
        void _PeekTabRow(uint32_t durationMs, bool instant) noexcept;
        // A tab dragged out of ANOTHER window's strip is over this window (TAB_STRIP.md "A tab dragged in from another window";
        // the user's report of 2026-12-25: "we can't drag from window 2 to window 1 while window 1's tabs bar is hidden. during
        // drag and drop it does not show"): bring this window's auto-hidden tab row out, so the user sees the strip they are
        // dropping on. Called by _DockProbeHit for every Preview probe of the dragging window (each pointer move, each 50 ms),
        // and must be: the row stays only while these calls keep coming, and goes 0.6 s after the last one. A call that finds
        // the last ask still running costs one clock read. A no-op while the row is out anyway (auto-hide off, or held out by
        // the Agent Manager page). One [nav] "tab-drag-over" line per visit of a drag. UI thread. Never throws (logged).
        void _TabRowTabDragOver() noexcept;
        // Hand one tab's header the window's _tabRowAway (TabHeaderControl::SetTagRibbonsAway), so its tag ribbons close
        // while the auto-hidden row is away and come back with it. Called for every tab by TabRowAwayChanged and for each new
        // tab by _InitializeTab. A null item, or a header of another kind, is skipped. Never throws (logged).
        void _ApplyTabRowAwayToHeader(const winrt::Microsoft::UI::Xaml::Controls::TabViewItem& tabViewItem) noexcept;
        // Dress the strip's ▾ menu button (called once, right after the page takes it from the tab row): its AutomationId
        // (am.strip.menu), its tooltip, and its MenuFlyout, emptied and refilled by _TabRowMenuFill at every open. Never throws.
        void _TabRowMenuDecorate() noexcept;
        // Fill the ▾ menu from the live state (every open): ✓ Auto-hide the tab row (checked from AppSettings::autoHideTabRow;
        // disabled with the reason while tabs are not in the title bar), Tab history…, Keep awake (the app-wide Keep Awake as a
        // segmented row: _MakeKeepAwakeMenuItem, am.strip.menu.keepAwake; a pick keeps the menu open), Sessions…, Agentmaster settings (the
        // cog IN PLACE — over the tab on screen, or the page's own on the Agent Manager page; never a switch to the page:
        // _OpenAgentmasterSettingsInPlace), Windows Terminal ▸ (Settings, Command palette, About). Throws what creating the
        // XAML items throws; the Opening handler contains it.
        void _TabRowMenuFill(const winrt::Windows::UI::Xaml::Controls::MenuFlyout& menu);
        // Give the ▾ menu button the colors "+" just got from the tab row's color (_SetNewTabButtonColor, every theme pass
        // with a change): its background, pointer-over and pressed brushes, and its foreground — as the Button's own
        // resource keys, then a visual-state toggle so the template re-reads them. Never throws (logged: the ▾ keeps its
        // previous colors). The brushes may be null (XAML then draws none).
        void _TabRowMenuButtonApplyColors(const winrt::Windows::UI::Xaml::Media::SolidColorBrush& background,
                                          const winrt::Windows::UI::Xaml::Media::SolidColorBrush& hover,
                                          const winrt::Windows::UI::Xaml::Media::SolidColorBrush& pressed,
                                          const winrt::Windows::UI::Xaml::Media::SolidColorBrush& foreground) noexcept;
        // The ▾ menu button back to the theme's colors with "+" (_ClearNewTabButtonColor): the six resource keys removed,
        // `background` / `foreground` set like "+" gets them (either may be null). Never throws (logged).
        void _TabRowMenuButtonClearColors(const winrt::Windows::UI::Xaml::Media::SolidColorBrush& background,
                                          const winrt::Windows::UI::Xaml::Media::SolidColorBrush& foreground) noexcept;
        // Run a ▾ menu command one dispatcher tick after its click — the menu is still closing, and a command that opens a
        // page or moves the keyboard must not run inside the click — on this page if it still exists, its failure logged
        // under `what` (Rule #18). Never throws (a refused hop loses the click, logged).
        void _TabRowRunMenuCommand(std::wstring_view what, std::function<void(TerminalPage&)> command) noexcept;

        // ---- Agentmaster: THE TAB TRAIL (TerminalPage.AgentTabTrail.cpp; TAB_TRAIL.md) — Back / Forward through the tabs
        // visited, across every window. The trail itself is one per process (the file-local hub); these are this window's half:
        // what it records, what it answers about the tabs it holds, and its ‹ › buttons, lists and dialog. UI thread, all
        // (every window runs on the Emperor's one UI thread), except _TabTrailUnregisterWindow.
        // Register this window with the trail (engine init, once): the hub reads tab-trail.json at the first registration and
        // calls this window back — does it hold a stop's tab, that tab's live facts, show it here, the trail changed, its shell
        // tabs' places — through functions that hold the page WEAKLY. Never throws (logged: the window then takes no part).
        void _TabTrailRegisterWindow() noexcept;
        // Leave the trail (~TerminalPage): the window's functions are dropped, so a stop it held reads as gone. Thread-safe —
        // the destructor can run on a pool thread (CLAUDE.md, "A fire_and_forget coroutine can drop the LAST page reference").
        // Never throws.
        void _TabTrailUnregisterWindow() noexcept;
        // Take ‹ › from the tab row (TabRowControl's TabTrailBackButton / TabTrailForwardButton) and wire them
        // (_TabTrailWireButton). Their ids are am.strip.back / am.strip.forward. Never throws (logged).
        void _TabTrailWireButtons() noexcept;
        // Wire ONE ‹ or › — the tab row's, or the side panel header's (SIDE_PANEL.md §2w): Click steps (_TabArrowClicked),
        // ContextRequested (right-click, Shift+F10, the Menu key, a finger's hold) and a mouse press held kTabTrailHoldMs open
        // the list of that direction under it. The page is held weakly, the button never captured.
        //   button       - the button; null does nothing.
        //   direction    - negative = ‹, positive = ›.
        //   automationId - its UI Automation id.
        //   source       - which pair it belongs to, for the [nav] lines ("button", "side panel button"); a literal: the
        //                  handlers keep the view for the button's life.
        // Throws what a XAML registration throws (both callers contain it).
        void _TabTrailWireButton(const Windows::UI::Xaml::Controls::Button& button, int direction, std::wstring_view automationId, std::wstring_view source);
        // A click on ‹ or › (either pair): along the trail (_TabTrailStep), or to the tab right beside this one in the tab row
        // while AppSettings::tabArrowsNeighbor is set (_TabArrowStepNeighbor) — TAB_TRAIL.md "What a click on ‹ › does".
        //   direction - negative = ‹, positive = ›.
        //   source    - the gesture, for the [nav] line.
        // Never throws.
        void _TabArrowClicked(int direction, std::wstring_view source) noexcept;
        // Select the tab on the left (direction < 0) or on the right (> 0) of the one on screen, in this window's strip; from the
        // Agent Manager page › goes to the first tab and ‹ to the last. No tab on that side: the boundary sound. The step is an
        // ordinary tab switch, so the trail records it and Alt+[ comes back from it.
        //   direction, source - as for _TabArrowClicked.
        // Never throws (logged).
        void _TabArrowStepNeighbor(int direction, std::wstring_view source) noexcept;
        // THE ONE WRITER of AppSettings::tabArrowsNeighbor (the cog's choice box, the ⋯ menu's "‹ › go to"): a freshest-disk
        // read-modify-write of that one field, adopted here, the arrows repainted, broadcast to every other window, and the
        // cog's box re-synced. No-op when the value is already that.
        //   neighbor - true = a click goes to the tab on the left / right; false = to the tab you were at.
        //   source   - who asked, for the [nav] line.
        // Never throws (a failed save or broadcast is logged; the others then adopt it at their next broadcast or launch).
        void _SetTabArrowsNeighbor(bool neighbor, std::wstring_view source) noexcept;
        // This window's tab row changed (a tab opened, closed or moved: _UpdateTabIndices), or another tab came on screen
        // (_TabTrailNoteSelection, the ones the trail does not note included): repaint ‹ › on one coalesced low-priority tick,
        // because what lies beside the tab on screen may be another tab now. A no-op unless the arrows are set to the
        // neighbors — the trail's own changes repaint them otherwise —, so a restore of hundreds of tabs costs one flag test
        // per tab. Never throws (logged).
        void _TabArrowsQueueRefresh() noexcept;
        // Record what just came on screen in this window (_ApplyAgentTabSelection, a tab only: the Agent Manager page is no
        // stop). Only in the ACTIVE window — a background window's selection is not where the user looks; the activation
        // records it when the user comes to that window. A selection while the tab switcher previews is recorded at the
        // switcher's close. During a tab's removal (_removing) the successor is a close's successor (TabTrailVisitAfterClose).
        // Never throws (logged).
        void _TabTrailNoteSelection(const winrt::TerminalApp::Tab& tab) noexcept;
        // Record a visit of `tab` (this window is active): a trail jump's own arrival is only absorbed (the trail moved there
        // already); anything else is TabTrailVisit, or TabTrailVisitAfterClose for a close's successor (`afterClose`). Then
        // every window's ‹ › are repainted and the save is armed. `why` names the cause in a failure's log line. Throws what the
        // tab's reads throw (callers contain it).
        void _TabTrailRecordVisit(const winrt::TerminalApp::Tab& tab, bool afterClose, std::wstring_view why);
        // The jump half of Back / Forward / a list pick: the trail's cursor moves to `index` (TabTrailArrive), the arrival is
        // expected for kTabTrailArrivalWindowMs (so the selection it causes is not recorded as a new visit), and the window
        // that holds `stop` shows it (another window comes to the front). Returns whether a window showed it. Throws what a
        // window's show throws (callers contain it).
        bool _TabTrailJump(size_t index, ::Agentmaster::TabTrailStop stop, std::wstring_view source);
        // This window was activated (WindowActivated → _OnAgentWindowActivated): the tab it shows is where the user is now —
        // one trail across windows, so moving to another window is a stop too (a quick Alt+Tab through windows passes through).
        // Never throws.
        void _TabTrailNoteWindowActivated() noexcept;
        // The command palette closed: record the tab a tab-switcher preview left on screen (_tabTrailVisitOwedAfterPalette).
        // Never throws.
        void _TabTrailNotePaletteClosed() noexcept;
        // A tab switched conversation in place (/clear, /resume, /handover-here; _BindClaudeSessionToTab's re-home): the trail's
        // stops of `oldId` follow the tab to `newId`. Never throws.
        void _TabTrailNoteSessionRekey(const std::wstring& oldId, const std::wstring& newId) noexcept;
        // A shell tab's claude was adopted (its first bind): its shell stops become stops of `sessionId`. Never throws.
        void _TabTrailNoteShellAdopted(const winrt::TerminalApp::Tab& tab, const std::wstring& sessionId) noexcept;
        // A tab leaves this window (_RemoveTab: a close, a move to another window): its shell entry goes, and every window's ‹ ›
        // are repainted (a closed session's stop is stepped over from now on; it stays in the lists). Never throws.
        void _TabTrailNoteTabRemoved(const winrt::TerminalApp::Tab& tab) noexcept;
        // The restore re-made this window's shell tabs (the end of _RestoreWindowTabs' batch, or of _RestoreWindowTabs when it
        // had none): hand their keys, in strip order, to the trail's pending shell stops of this window. Never throws.
        void _TabTrailNoteRestoredShells() noexcept;
        // Save tab-trail.json NOW, before this window's teardown archives its sessions and removes its tabs (CloseWindow,
        // RequestQuit, _QuitForUpdate): with `quitting` the trail is frozen after the save, so the other windows' teardown in
        // the same quit (closed sessions, gone shells) cannot rewrite what the next start reads. Never throws (logged).
        void _TabTrailFlushForTeardown(bool quitting) noexcept;
        // Arm the debounced save of tab-trail.json (one-shot, kTabTrailSaveDelayMs). Never throws.
        void _TabTrailScheduleSave() noexcept;
        // BACK (direction < 0) or FORWARD (> 0) from what this window shows: the nearest stop in that direction whose tab exists
        // (TabTrailStepTarget), shown in the window that holds it — brought to the front when it is another one. Nowhere to go:
        // the boundary sound. `source` names the gesture in the [nav] line. Never throws (logged).
        void _TabTrailStep(int direction, std::wstring_view source) noexcept;
        // Go to `stop` — a row of a list (its index in the trail when the list was built, re-found by identity if the trail moved
        // since). A tab that exists is shown wherever it is; a CLOSED session asks first (_TabTrailAskReopenSession). Never
        // throws (logged).
        void _TabTrailGoToStop(::Agentmaster::TabTrailStop stop, size_t indexWhenListed, std::wstring_view source) noexcept;
        // Open a list as a menu: direction < 0 = ‹'s stops behind, > 0 = ›'s stops ahead (at most kTabTrailMenuRows), 0 = the
        // whole trail with "you are here" (Tab history…). Built at the open from the live trail and every window's facts;
        // closed sessions dimmed. `anchor` places it (a button, the ▾ button, or the tab content's corner when null).
        // Never throws (logged).
        void _TabTrailOpenList(int direction, const winrt::Windows::UI::Xaml::FrameworkElement& anchor, std::wstring_view source) noexcept;
        // Repaint ‹ › — the tab row's pair and the side panel's — from the trail and what THIS window shows: enabled when there is
        // somewhere to go or a row to list, dimmed when a click has nowhere to go (only closed stops lie that way, or no tab
        // stands on that side), the tooltip naming where a click goes (with its key). Change-gated per button. Called by the hub
        // for every window at every trail change, when this window's page shows or hides, when the panel is built, and after a
        // change of what a click does. Never throws.
        void _TabTrailRefreshButtons() noexcept;
        // The stop a tab is: a managed session's (its id) or a shell's (its first terminal's WT_SESSION, lowercased — the tab
        // is then remembered in _tabTrailShellTabs), with the title, folder and window it shows now when `withFacts` (false:
        // the identity alone, no registry read). Nothing for a tab with neither (no terminal) or the Settings tab. Costs one
        // _ClaudeSessionForTab (a scan of _claudeTabs). Throws what the tab's reads throw (callers contain it).
        std::optional<::Agentmaster::TabTrailStop> _TabTrailStopForTab(const winrt::TerminalApp::Tab& tab, bool withFacts = true);
        // The tab of `stop` in THIS window, or null: a session through _claudeTabs, a shell through _tabTrailShellTabs. Never
        // throws.
        winrt::TerminalApp::Tab _TabTrailTabHere(const ::Agentmaster::TabTrailStop& stop) noexcept;
        // The live facts of `stop` when THIS window holds its tab (title, folder, window, dot, dormant), else nothing. `full`
        // false reads only the title and the window (a tooltip's needs: no registry read). Never throws (a failed read answers
        // nothing).
        std::optional<::Agentmaster::TabTrailStopFacts> _TabTrailFactsHere(const ::Agentmaster::TabTrailStop& stop, bool full) noexcept;
        // Show `stop`'s tab in THIS window: select it (leaving the Agent Manager page), reveal it in the strip, and bring the
        // window to the front. False when this window does not hold it. Never throws (logged: false).
        bool _TabTrailShowHere(const ::Agentmaster::TabTrailStop& stop) noexcept;
        // This window's shell tabs' places: key → its index among the window's shell tabs, left to right (what tab-trail.json
        // saves a shell stop as). One pass over the strip with one AgentClaudeTabIndex. Never throws (an empty map on failure).
        std::unordered_map<std::wstring, int32_t> _TabTrailShellPlaces() noexcept;
        // A closed session's row was picked: a dialog says what it is — title, folder, branch, state, when it was created and
        // last active, when you left it, its waiting prompts and its note — with Open (resume it as a tab here), Transcript
        // (the reading view) and Cancel; buttons only (CLAUDE.md: a text box in a ContentDialog gets no keys under XAML
        // Islands), agentmaster-dark. One at a time per window. `stop` gives the facts the registry no longer has.
        winrt::fire_and_forget _TabTrailAskReopenSession(std::wstring sessionId, ::Agentmaster::TabTrailStop stop);
        // True while Alt, Shift or Ctrl is held: a "+" click (or a drop) then keeps Windows Terminal's meaning — Alt splits the
        // focused pane, Shift opens a new window, Ctrl an elevated one (_OpenNewTerminalViaDropdown) — instead of opening the
        // launcher. Never throws (a failed read answers false: the launcher opens).
        bool _LauncherNewTabModifiersHeld() noexcept;
        // Centre the tab strip's `<` / `>` scroll buttons on the row, level with "+" (the user's report of 2026-11-14: "The < and
        // > needs to be vertically centered with the + and V down arrow"). MUX 2.8's TabScrollViewerStyle pins both buttons'
        // containers (ScrollDecreaseButtonContainer / ScrollIncreaseButtonContainer) to VerticalAlignment Bottom with a
        // vertical padding of their own, while "+" is centred in the row — so on any row taller than the buttons they sat low.
        // This finds the two Borders in the strip's ScrollViewer (_tabStripScrollViewer) once its template is applied, sets
        // VerticalAlignment Center and drops their top / bottom padding (left / right kept), then latches. A no-op before the
        // template exists (a later call retries) and after the latch. Never throws (logged).
        void _EnsureTabStripScrollArrowsCentered() noexcept;
        // --- The side panel's FILTERS (SIDE_PANEL.md §2l) ---
        // THE ONE WRITER of this window's filters: apply the "a pick resumes" rule to `next` (SidePanelFiltersAfterPick: a
        // change that ADDS a filter switches its chip on and resumes a paused row), normalize it (NormalizeSidePanelFilters),
        // drop a pause with nothing left to cover (SidePanelSettlePause), and when the result differs from the record, take
        // it, persist it (the window-record autosave), re-pin the funnel's accent, rebuild the card list at once (a user's
        // action: past the throttle — the rebuild redraws the chips row) and rewrite an open panel's checks and counts. One
        // [nav] sidepanel filter <what> line (the facet and the action, never a folder path or a tag name).
        // ⚠ Every edit of the record goes through here, the pause and a chip's click included: a second writer would skip
        // the resume rule and the save.
        //   next          - the record wanted.
        //   what          - what the user did, for the [nav] line ("state", "folder+", "chip x", "clear", "pause", ...).
        //   textChipMoved - the TEXT chip was just changed by the caller — its switch (_sidePanelFilterTextOff), or the chip
        //                   itself, dropped with the box's text by a card menu's pick or Clear: the list and the row are
        //                   refreshed (and the line logged) even when the record itself is unchanged — the text is not
        //                   part of the record, so comparing records would miss it. Nothing is saved for it.
        //   returns - nothing; a no-op before the panel is built.
        //   throws  - nothing: a failure is logged (Rule #18) and the record keeps whatever was assigned before it.
        void _SidePanelSetFilters(::Agentmaster::SidePanelFilters next, std::wstring_view what, bool textChipMoved = false) noexcept;
        // Pin the funnel's IsChecked (its accent fill) to "a menu filter narrows the list NOW" (SidePanelFiltersNarrow: unlit
        // while the row is paused or every menu chip is switched off) and write its ItemStatus ("N filters on", "N filters
        // paused", "N filters on, M paused"). The member is the truth: the ToggleButton's own self-flip at a click is undone
        // here. Never throws (logged).
        void _SidePanelUpdateFilterButton() noexcept;
        // The funnel's Click: close the open panel, else open it at the recorded press (or under the funnel). Consumes the
        // recorded press. Never throws.
        void _SidePanelToggleFilterPanel();
        // Build the panel ONCE (the dark card with the Agent Manager's Button brushes, its rows host, its key handlers, the
        // Root()-parented Popup) and register the two Root() hooks the panel and the folder card share. Returns true when the
        // panel exists, false when the build failed (logged; the next click retries). Never throws.
        bool _SidePanelEnsureFilterPanel() noexcept;
        // Open the panel: fill its rows from the live fleet (_SidePanelFillFilterPanel), place it at the anchor toward the
        // window's center (PlacePointerCard), and focus its first row one tick later (keys then reach the panel, not a
        // terminal). Logs [nav] sidepanel filter panel open. Never throws (a failure is logged and the panel stays closed).
        //   fromPress - true when _sidePanelFilterAnchor holds the press on the funnel that led here.
        void _SidePanelOpenFilterPanel(bool fromPress);
        // Close the open panel; when it held the keyboard, focus goes back to the current tab on a later tick (the "+" card's
        // rule). Logs [nav] sidepanel filter panel close (<reason>). A no-op when closed. Never throws.
        //   reason - why it closed ("outside press", "esc", "funnel again", "by folder", "tab switch", ...).
        void _SidePanelCloseFilterPanel(std::wstring_view reason);
        // Fold or expand one SECTION of the panel — a click (or Enter) on its header (SIDE_PANEL.md §2l "The sections remember";
        // the user's request of 2026-12-04: "remember their collapsed/expanded state across all windows so if i open active it
        // stays open for all windows"). The new mask is computed from the one this window's panel SHOWS (the click means "flip
        // what I see"), saved as a freshest-disk read-modify-write of AppSettings::sidePanelFilterSections alone (another
        // window may have saved other settings since this one loaded, and writing this window's whole copy back would regress
        // them), adopted here, and BROADCAST — the struct just read from disk, never this window's copy — so every other window's
        // panel opens the same way at its next open (a panel already open elsewhere keeps its rows until it reopens). Logs
        // [nav] sidepanel filter section <token> -> open|folded. Does NOT refill the panel: the caller does, so it can keep the
        // keyboard on the header.
        //   facet  - the section's facet (State, Tag or Active); any other facet changes nothing (SidePanelToggleFilterSection).
        //   throws - nothing that escapes: the save logs its own failures at the WriteAllUtf8 chokepoint, and the broadcast is
        //            contained and logged (a window mid-teardown can refuse its dispatcher hop), the change applied here either way.
        void _SidePanelToggleFilterSection(::Agentmaster::SidePanelFacet facet) noexcept;
        // True while the panel's Popup is open. Never throws.
        bool _SidePanelFilterPanelOpen() const noexcept;
        // (Re)build the panel's rows from the live fleet and this window's filters: By Folder… · By State ▸ (six states) ·
        // By Queue ▸ (Queued with its four numbers, five statuses) · By Tag ▸ (every tag of the counted sessions, plus Untagged) ·
        // Active within ▸ (Any time and four windows) · the four
        // flags · Clear all filters. Sections show their rows while expanded (the app-wide AppSettings::sidePanelFilterSections,
        // read here at every fill; Active within open by default). Counts come from
        // _SidePanelFilterCensus. Throws what building XAML throws (the open contains it).
        void _SidePanelFillFilterPanel();
        // After a pick: rewrite every row's check and count IN PLACE (the census again), never rebuild the rows — the row
        // under the pointer and the keyboard focus on it stay. A row set that no longer matches the panel (a tag that
        // appeared) triggers a full refill instead. A no-op while the panel is closed. Never throws (logged).
        void _SidePanelRefreshFilterPanel() noexcept;
        // One click on the panel's row `index`: toggle its pick (the panel stays open), expand / fold its section, open the
        // folder card (By Folder…) or clear every filter. Runs on a clean tick (the pointer-handler rule). Never throws.
        //   index - the row's index in _sidePanelFilterRows at the time the row was built (checked again here).
        void _SidePanelOnFilterRowClick(size_t index) noexcept;
        // One click on the ⊘ of the panel's row `index` (SIDE_PANEL.md §2l "NOT: leave out"; the user's pick "⊘ beside each
        // row"), or the − key on that row: leave the row's value out of the list, or bring it back — a state, a number or a status
        // of the queue, a tag, Untagged, a flag, an Active within window (the user's "NOT active") — through the one writer. Its ✓ twin goes (a value is ✓ or
        // ⊘, never both). Runs on a clean tick, like the row's click. Never throws (logged).
        //   index - the row's index in _sidePanelFilterRows at the time the row was built (checked again here).
        void _SidePanelOnFilterRowNot(size_t index) noexcept;
        // The counts the panel shows (AgentSidePanelFilterCensus): every session of the panel's scope that passes the typed
        // text, judged by every facet; the tags and the ★ read through their per-epoch caches. Throws what the reads throw
        // (std::bad_alloc; the callers contain it).
        AgentSidePanelFilterCensus _SidePanelFilterCensus();
        // The facts the filters read for one session (SidePanelFilterFacts): its folder keys, state, queue, draft, the unread census,
        // pin, activity — and its tags / ★ only when `needTags` / `needFavorite` (each a cached session-store read). The tags
        // pointer stays valid until _sidePanelTagsById drops the entry (the end of the update that read it). Throws what the
        // reads throw.
        ::Agentmaster::SidePanelFilterFacts _SidePanelFilterFactsOf(const ::Agentmaster::SessionInfo& s, bool needTags, bool needFavorite, const std::vector<std::wstring>& unreadSorted);
        // Is the Prompt Queue Runner paused for EVERY session (the Agent Manager's "Pause Prompt Queue Runner")? What By Queue, the
        // cards' queue marks and the Filter menus' Queue line judge "on hold" with. One atomic read; false before the engine is
        // there. Never throws.
        bool _SidePanelRunnerPausedForAll() const noexcept;
        // The closed sessions the COUNTS include (SIDE_PANEL.md §2r, §2l "Closed tabs"): the latest result of the closed list's
        // query, while the header's Closed toggle is on and the result was made for the text and scopes as they are now. The
        // one rule of the funnel's counts and of By Folder's two (the folder card's list, the submenu's lines), so no pick's
        // count leaves out closed cards that the pick would list.
        //   returns - the result, kept alive by the caller for its walk over the candidates; null when none counts (the toggle
        //             off, or a query for the new text still running: the counts are the open cards' until it lands).
        //   throws  - std::bad_alloc (the query key).
        std::shared_ptr<const AgentSidePanelHistoryResult> _SidePanelCountedHistory() const;
        // The facts a CLOSED session gives the counts' matcher: SidePanelHistoryFactsOf with this window's verdicts of the fork
        // families, ✓ and ⊘ — which _SidePanelSyncFactCaches must have brought up to date first, as for an open card's facts.
        //   row        - the closed session; the facts point into it (its tags), so they live no longer than it.
        //   folderKeys - fill the two folder keys (By Folder, its ⊘ or the caller reads them; a NormDirKey each).
        //   returns    - the facts.
        //   throws     - std::bad_alloc.
        ::Agentmaster::SidePanelFilterFacts _SidePanelClosedFilterFactsOf(const ::Agentmaster::SidePanelHistoryRow& row, bool folderKeys) const;
        // The session's bookmark tags from the per-card tag cache (read once per SessionTagsEpoch: one session-store stat).
        // Throws what the read throws (std::bad_alloc).
        const std::vector<std::wstring>& _SidePanelTagsOf(const std::wstring& id);
        // Whether the session carries the ★, from _sidePanelFavoriteById (read once per SessionFactsEpoch). Never throws
        // (a failed read answers false and is logged).
        bool _SidePanelFavoriteOf(const std::wstring& id) noexcept;
        // Drop the tag and ★ caches when their epoch moved (a tag or a favorite changed somewhere in this process). Called
        // before any read of an update or a census (the SessionStore.h epoch contract: load the epoch first). Never throws.
        void _SidePanelSyncFactCaches() noexcept;
        // Open the FOLDER CARD at _sidePanelFilterAnchor (By Folder…): build it if needed, empty its box, check Include
        // subfolders, fit and place it, then — one tick later — lay it out, focus its box and open its folder list (the "+"
        // card's three steps, _SidePanelFinishFolderCardOpen). Logs [nav] sidepanel filter folder card open. Never throws.
        void _SidePanelOpenFolderCard();
        // The folder card's build, once: the dark card, the bar in folder-pick mode (its host: pickFolder, the "Filter"
        // words, the folders of the panel's sessions), the Include subfolders box, the key handlers, the Popup. Returns
        // whether the card exists. Never throws (logged; the next By Folder… retries).
        bool _SidePanelEnsureFolderCard() noexcept;
        // The open's second half, one tick later: UpdateLayout on the card, focus its box, open its folder list. A no-op when
        // the card closed meanwhile. Never throws (each step logged on its own).
        void _SidePanelFinishFolderCardOpen() noexcept;
        // Close the folder card (its bar dismissed, the Popup closed; focus back to the current tab when the card held it).
        // Logs [nav] sidepanel filter folder card close (<reason>). A no-op when closed. Never throws.
        //   reason - why ("outside press", "esc", "picked", "tab switch", ...).
        void _SidePanelCloseFolderCard(std::wstring_view reason);
        // True while the folder card's Popup is open. Never throws.
        bool _SidePanelFolderCardOpen() const noexcept;
        // The bar's pickFolder: add `dir` to By Folder with the card's Include subfolders choice (SidePanelAddFolderFilter),
        // through _SidePanelSetFilters, then close the card. Never throws.
        //   dir - the folder the bar picked (absolute, NormPath'd).
        void _SidePanelPickFilterFolder(const std::wstring& dir) noexcept;
        // The bar's folderChoices: the folders the sessions of the panel's scope work in (their working and inferred
        // folders), counted over the sessions that pass every facet but By Folder — the closed ones too while the header's
        // Closed toggle lists them (_SidePanelCountedHistory) —, most used first, each with its tab color.
        // Never throws (a failure is logged and lists nothing).
        std::vector<AgentLaunchFolderChoice> _SidePanelFolderChoices() noexcept;
        // Size the folder card's box for the window (the "+" card's band, 160–504 DIPs, less what the chip, the check box and
        // Filter take). Written only when it changes. Never throws (logged).
        void _SidePanelFitFolderBox() noexcept;
        // Place the open panel and the open folder card at _sidePanelFilterAnchor (PlacePointerCard, toward the window's
        // center), writing offsets only on a real move; a moved folder card re-anchors its open list after the next pass.
        // Never throws (logged).
        void _SidePanelPlaceFilterSurfaces() noexcept;
        // Coalesce _SidePanelFitFolderBox + _SidePanelPlaceFilterSurfaces onto one later tick — the only legal path from a
        // layout-driven trigger (a card's / Root's SizeChanged: moving a parented Popup inside a pass is E_LAYOUTCYCLE).
        // Never throws (a failed enqueue re-arms the latch).
        void _SidePanelQueueFilterSurfacesPlacement() noexcept;
        // Close the panel and the folder card together — a tab switch, a collapse, a dock flip, the dock moved by another
        // window, AI mode turning on. Never throws.
        //   reason - why, for both [nav] lines.
        void _SidePanelCloseFilterSurfaces(std::wstring_view reason);
        // Bring ROW 1 up to date (card mode; SIDE_PANEL.md §2l, §2s): the row shows in card mode always, its STATS LINE
        // always (_SidePanelUpdateStatsLine: the circles and "N sessions" / "N of M"), its CHIPS LINE only while a filter is
        // picked or text is typed — one chip per filter (SidePanelFilterChips; a chip whose filter is off — switched off by a
        // click, or the whole row paused — is dimmed and stays in the line), then "Pause filter" / "Resume filter" and Clear.
        // A chip's body is a button that switches that filter off and on (_SidePanelToggleFilterChip); its ✕ drops it. The
        // chips line is rebuilt only when its content changed (_sidePanelFilterRowSig: never for a count, which lives in the
        // stats line now). The count words of the old count line ("2 sessions in this window", "1 of 3 sessions across all
        // windows") are kept as the filter box's UI Automation ItemStatus in every case, so a screen reader and the e2e driver
        // still read them; they say "N of M" only while something NARROWS the list (a paused row lists every session, so it
        // reads "M sessions").
        //   shown      - the cards listed (open + the closed ones the Closed toggle lists).
        //   total      - the sessions of the scope (open + closed while the Closed toggle is on).
        //   textActive - the filter box holds a query (its chip shows; whether it narrows is SidePanelTextInEffect's).
        //   stats      - what the update counted for the circles, per state and for Closed.
        //   returns    - nothing. Throws what building XAML throws (the list update contains it).
        void _SidePanelUpdateFilterRow(size_t shown, size_t total, bool textActive, const ::Agentmaster::SidePanelStatsCounts& stats);
        // Build the STATS LINE's cells (SIDE_PANEL.md §2s) into _sidePanelStatsLine: one cell per circle place (the six states in
        // the board's order, then the closed sessions' half-filled dot, then the queue's ⏳) and the count, every cell collapsed
        // until the first list update shows the ones with sessions. Called once, from _InitAgentSidePanel's build of row 1. A
        // cell's click queues _SidePanelToggleStatsState (its right-click _SidePanelToggleStatsNotState; the queue's cell
        // _SidePanelToggleStatsQueued for both) on a clean tick, behind the chips row's double-click guard.
        //   returns - nothing. Throws what building XAML throws (the panel's build contains it).
        void _SidePanelBuildStatsLine();
        // Write the stats line (SIDE_PANEL.md §2s) from one list update's counts: each cell shown or collapsed, its number, its
        // ring, its dimming, its tooltip / name / item status — each written only when it changed — and the count's words and
        // tooltip. Cheap by design: it runs at every list update (up to twice a second) and writes nothing when nothing moved.
        //   shown    - the cards listed.
        //   total    - the sessions of the scope.
        //   filtered - a filter is picked or text is typed (the count reads "N of M"; else "N sessions").
        //   where    - the scope's words for the count's tooltip (" in this window" …, ", closed ones included").
        //   stats    - the update's counts.
        //   returns  - nothing. Throws what a XAML write throws (the list update contains it).
        void _SidePanelUpdateStatsLine(size_t shown, size_t total, bool filtered, const std::wstring& where, const ::Agentmaster::SidePanelStatsCounts& stats);
        // A state circle's click (SIDE_PANEL.md §2s, the user's pick "Toggle that state filter"): toggles that state in the
        // record's By State exactly like the funnel's state row (SidePanelToggleState through the one writer,
        // _SidePanelSetFilters — which switches the state chip on and resumes a paused row when the click ADDS a state, and
        // leaves both alone when it drops one). The closed circle's click is its Closed tabs row's (SIDE_PANEL.md §2l "Closed
        // tabs"): it filters, and never moves the header's Closed toggle. Never throws (logged).
        //   stateBit - the circle's SidePanelStateChoice bit, or kSidePanelClosedStateBit.
        void _SidePanelToggleStatsState(uint32_t stateBit) noexcept;
        // A state circle's RIGHT-click (SIDE_PANEL.md §2l "NOT: leave out"; the user's pick "+ menu + stats circles"): leaves that
        // state out of the list — or brings a left-out one back — exactly like the funnel's state row's ⊘ (SidePanelToggleNotState
        // through the one writer, which resumes a paused row when the right-click ADDS a NOT). Never throws (logged).
        //   stateBit - the circle's SidePanelStateChoice bit, or kSidePanelClosedStateBit (leave the closed tabs out).
        void _SidePanelToggleStatsNotState(uint32_t stateBit) noexcept;
        // The queue's circle's click and right-click (SIDE_PANEL.md §2l "By Queue"; the user's pick of 2026-12-25, "Counts line +
        // right-click menus"): the funnel's Queued row's click, or its ⊘, through the one writer — every number but 0 at once, so
        // with one or two of them picked in the funnel the click picks the rest. Never throws (logged).
        //   leaveOut - false: list the queued sessions, or stop; true: leave them out, or bring them back.
        void _SidePanelToggleStatsQueued(bool leaveOut) noexcept;
        // Show the row 1 element of the mode in effect: the AI view's count line in AI mode, else the stats + chips row (whose
        // own update shows it, and decides whether its chips line shows). Never throws (logged).
        void _SidePanelShowRowForMode() noexcept;
        // Empty the filter box (a Text chip's ✕, Clear): the box's own TextChanged then filters the cards again. The text
        // chip's switch (_sidePanelFilterTextOff) is cleared with the text. Never throws.
        void _SidePanelClearFilterText() noexcept;
        // --- Pause filter / Resume filter and a chip's click (SIDE_PANEL.md §2l "Pause filter, Resume filter and a chip's click") ---
        // The link beside Clear. While something in the row applies ("Pause filter"): switch the WHOLE row off — every chip,
        // the typed text too — keeping every pick and every chip's own switch (SidePanelPauseAll). While nothing applies
        // ("Resume filter"): lift the pause, bringing back what applied before it; when that would still apply nothing
        // (every chip was switched off one by one), switch every chip on (SidePanelResumeAll). Through _SidePanelSetFilters,
        // so the record is saved, the cards re-filter and the row, the funnel and an open panel follow. Runs on a clean tick
        // (the row is rebuilt by it, and the clicked button must not leave the tree inside its own Click). Never throws
        // (a failure is logged and nothing changes).
        void _SidePanelToggleFilterPause() noexcept;
        // A click on a chip's body (the user's "clicking each filter item with x toggle it"): switch that one filter off, or
        // on again (SidePanelToggleChip). While the row is paused the click lifts the pause and the clicked chip ALONE comes
        // back. A chip the row no longer holds (the record changed between the draw and the click) changes nothing. Through
        // _SidePanelSetFilters, on a clean tick, like the link. Never throws (logged).
        //   chip - the chip as the row drew it (its kind; a Folder chip's index and words, checked against the record again).
        void _SidePanelToggleFilterChip(const ::Agentmaster::SidePanelFilterChip& chip) noexcept;
        // The chips row's DOUBLE-CLICK GUARD, asked by every click handler of the row before it acts, and stamped by the
        // click it lets through. A toggle (a chip's body, the link) redraws the row under the pointer, so the second click
        // of a double-click may land on another control; a ✕ slides the next chip under the pointer.
        //   - a click within the system's double-click time (GetDoubleClickTime) of the last TOGGLE is refused, whatever it
        //     is — so a double-click on a toggle switches once, and its echo never drops a filter through a ✕ or Clear;
        //   - a TOGGLE within that time of the last ✕ / Clear is refused too; a second ✕ is allowed (as before the toggles).
        // A refused click logs one [nav] line. Tradeoff: two deliberate clicks on the row less than a double-click apart
        // lose the second one.
        //   toggle  - the click is a toggle (a chip's body, Pause filter / Resume filter); false for a ✕ or Clear.
        //   returns - true when the click may act (and it is stamped as the latest of its kind).
        //   throws  - nothing.
        bool _SidePanelFilterRowClickAllowed(bool toggle) noexcept;
        // The filter box's text changed in card mode (after _sidePanelSearchText took it): the text chip is on again (a
        // changed text is a new filter), TYPING RESUMES a paused row (the user's pick: the pause covers the typed text, and
        // typing in the box again resumes the filter), and an emptied box drops a pause that has nothing left to cover
        // (SidePanelFiltersAfterTextChange). Never throws (logged).
        void _SidePanelNoteFilterTextChanged() noexcept;
        // --- The card's Filter menu (SIDE_PANEL.md §2l "The card's Filter menu") ---
        // The user's request of 2026-11-12: "Now add filters to right-click menu on cards"; their picks: this card's folder
        // and each folder above it, its state, its tags, its branch and its fork family, plus Pause filter / Resume filter
        // and Clear; the line sits under Tags. Since their request of 2026-11-28 ("ALL those filters there should not be
        // replacing but appending themselves to existing filter") a pick ADDS to the filter (it no longer starts it over).
        // Append the card menu's "Filter ▸" submenu to `menu` (the session menu's afterTags hook; the menu's last item is
        // Tags): Folder ▸ (the card's folder and each folder above it, then "<folder> (exactly)"), State, one line per tag
        // (or Untagged), Branch, Fork family — each read from the session AS IT IS NOW (the menu is filled at its open) —
        // then, while the row holds a chip, Pause filter / Resume filter and Clear all filters. A line whose pick is in
        // effect is checked. Every click runs one tick later (_SidePanelRunMenuCommand). Appends nothing for a session
        // that is unknown or closed since its card was drawn.
        // The lines themselves are _SidePanelFillFilterLines' (shared with a tab's menu); this builds the Filter line around
        // them and appends it only when they were filled.
        //   menu - the session menu being filled.
        //   id   - the card's session.
        //   throws - what building XAML or the registry read throws (the session menu contains it and builds the rest).
        void _SidePanelAppendFilterItems(winrt::Windows::UI::Xaml::Controls::MenuFlyout& menu, const std::wstring& id);
        // Fill a Filter submenu with its lines for session `id` — the ONE builder of both menus that hold it (SIDE_PANEL.md
        // §2l: a side panel card's, and a tab's since the user's request of 2026-11-14, "works exactly like filter in card
        // sidemenu menu items"): Folder ▸ (the session's effective folder and each folder above it, then "<folder>
        // (exactly)"), State, one line per tag (or Untagged), Branch, Fork family — each read from the session AS IT IS NOW
        // — then, while the filter row holds a chip, Pause filter / Resume filter and Clear all filters. A line whose pick
        // is in effect is checked (SidePanelCardPickApplies) and its click takes that pick out; any other line's click adds
        // its pick to the filter; every click runs one tick later (_SidePanelRunMenuCommand), carrying `from`.
        // The Folder line answers a mouse or pen CLICK on itself (the user's request of 2026-11-14: "If i click Folder ->
        // then i should get the full working dir opened, i dont have to go to -> items"): it closes `rootMenu` and picks the
        // session's own folder with its subfolders (SidePanelFolderLinePick); resting on it, the keyboard and a finger's
        // tap still open its submenu. ⚠ A MenuFlyoutSubItem has no Click: the line watches its own press and release
        // (handledEventsToo; AgentWireSubmenuHeaderClick, shared with both Deactivate ▸ lines), and holds `rootMenu` weakly
        // (the menu owns the line).
        //   lines    - the Filter submenu's Items, empty (the caller's Filter line).
        //   id       - the session the lines describe (a card's, or the right-clicked tab's).
        //   from     - which menu: the nav trail's words, the AutomationId stem (SidePanelFilterMenuAutomationStem), and
        //              whether a pick brings the cards on screen (the tab menu's, _SidePanelShowCardsForTabMenu).
        //   rootMenu - the right-click menu the Filter line sits in: the Folder line's click closes it.
        //   returns  - true when lines were added (a live session: the Fork family line is always there); false when the
        //              panel is not built, there is no registry, or the session is unknown or closed — the caller then
        //              shows no Filter line.
        //   throws   - what building XAML or the registry read throws; `lines` may then hold part of the lines (each caller
        //              drops or hides its Filter line).
        bool _SidePanelFillFilterLines(const winrt::Windows::Foundation::Collections::IVector<winrt::Windows::UI::Xaml::Controls::MenuFlyoutItemBase>& lines,
                                       const std::wstring& id,
                                       ::Agentmaster::SidePanelFilterMenu from,
                                       const winrt::Windows::UI::Xaml::Controls::MenuFlyout& rootMenu);
        // The TAB menu's "Filter ▸" (SIDE_PANEL.md §2l "The tab menu's Filter"; the user's request of 2026-11-14: "The
        // filter, support that for the top tabs bar right click menu context, place below Tags"): refill the tab's Filter
        // line (Tab::AgentFilterSubMenu, right under Tags) with the lines of `sid`, and show it — or hide it for a tab that
        // hosts no managed session (like Tags), for a session the registry no longer holds open, and while the side panel
        // is not built. Called from the tab menu's Opening (TerminalPage::_RegisterTabEvents), so every open reads the
        // session and the filter as they are then. Sets the line's tooltip and AutomationId ("am.tabmenu.filter") at the
        // fill: a tab whose menu never opens carries neither.
        //   tab - the right-clicked tab.
        //   sid - its managed session (_ClaudeSessionForTab); "" = none: the line is hidden.
        // Never throws: a failure is logged and the line hidden (a half-filled Filter would offer only some lines).
        void _SidePanelFillTabFilterMenu(Tab& tab, const std::wstring& sid) noexcept;
        // Bring the session cards on screen after a line of a TAB's Filter menu acted (the user's pick of 2026-11-14, "Show
        // the result"; SidePanelRevealForTabMenuPick): the AI search view goes back to the cards (the AI mode off, as its
        // toggle would: saved for this window and as the default), unless the AI box holds a request the user has not sent
        // — the view then stays, and one [nav] line says why; and a collapsed panel expands (saved the same way). Called
        // AFTER the line's change, so the list update the change owes is paid once, on the list the user then sees.
        // Never throws (logged; the filter is set either way).
        void _SidePanelShowCardsForTabMenu() noexcept;
        // A click on a line of a card's or a tab's Filter menu — the user's "appending themselves to existing filter"
        // (2026-11-28; it was "Start over" before): the line's pick JOINS the filter (every other pick, every other chip's
        // switch and the typed text stay); a pick in effect is taken out instead, and a pick that is in the filter but off
        // is switched on — either way a paused row resumes (SidePanelApplyCardPick). A folder added or switched on this way
        // joins By Folder's pick history, like a folder picked in the folder card; a fork family added or switched on asks
        // the session index to refresh. Through _SidePanelSetFilters. From a TAB's menu, the cards then come on screen
        // (_SidePanelShowCardsForTabMenu). Never throws (a failure is logged and nothing changes).
        //   pick - the line (plain values captured when the menu was filled).
        //   from - the menu the line sat in: named in the [nav] line ("sidepanel filter tab menu: add state ...").
        void _SidePanelApplyCardFilterPick(const ::Agentmaster::SidePanelCardPick& pick, ::Agentmaster::SidePanelFilterMenu from) noexcept;
        // Drop every filter and empty the filter box — what the chips row's Clear does — from a Filter menu's "Clear all
        // filters"; from a TAB's menu, the cards then come on screen (_SidePanelShowCardsForTabMenu). Never throws (logged).
        //   from - the menu the line sat in: named in the [nav] line ("clear (card menu)", "clear (tab menu)").
        void _SidePanelClearAllFilters(::Agentmaster::SidePanelFilterMenu from) noexcept;
        // Remember the fork links a list update's snapshot shows (a fork that still carries its parent on the registry),
        // so they outlive the registry clearing them at the fork's first turn. Bounded: past 4,096 links the map starts
        // over (the session index holds every link by then). Never throws (a failure is logged; a link is missed until the
        // index has it).
        //   snap - the live sessions of this update (SnapshotLiveForCards).
        void _SidePanelNoteForkLinks(const std::vector<::Agentmaster::SessionInfo>& snap) noexcept;
        // The members of the fork families the FILTER names (ids FOLDED; the union of every picked family since several
        // can be picked, 2026-11-28), cached: worked out in one walk from the process's session index as it is published
        // now (never waited for; null = not built yet) and the links seen on the registry, and kept until the anchors,
        // the index or the seen links change. Called once per list update or count walk (_SidePanelSyncFactCaches), never
        // per session. ⚠ For the filter's anchors only: asking for another session's family would replace the cached set
        // under the list (the card menu works its own out instead).
        //   anchorIds - the sessions the families are of (SidePanelFilters::forkFamiliesOf), in the record's order.
        //   returns   - the cached set; the reference stays valid until the next call.
        //   throws    - std::bad_alloc (the caller contains it; the old set and its stamps then stand).
        const std::unordered_set<std::wstring>& _SidePanelForkFamilyIds(const std::vector<std::wstring>& anchorIds);
        // The members of the ⊘ fork families (SidePanelFilters::notForkFamiliesOf — SIDE_PANEL.md §2l "NOT: leave out"), the
        // twin of _SidePanelForkFamilyIds with a cache and stamps of its own: the same walk over the same index and seen
        // links, kept until the ⊘ anchors, the index or the links change. Called by _SidePanelSyncFactCaches alone, once per
        // list update or count walk.
        //   anchorIds - the sessions the ⊘ families are of, in the record's order.
        //   returns   - the cached set; the reference stays valid until the next call.
        //   throws    - std::bad_alloc (the caller contains it; the old set and its stamps then stand).
        const std::unordered_set<std::wstring>& _SidePanelNotForkFamilyIds(const std::vector<std::wstring>& anchorIds);
        // Ask the process's session index to refresh, in the background, for the fork family: at a pick, at once when
        // this window never asked, then at most once in five minutes while the facet applies (a refresh copies the
        // whole index). Returns at once; starts the index's first build when no search ever did. Never throws (logged).
        //   force - true at a pick (whatever the last ask's age).
        void _SidePanelEnsureForkIndex(bool force) noexcept;
        // --- By Folder's hover SUBMENU (SIDE_PANEL.md §2l "The By Folder submenu") ---
        // Build the submenu ONCE (the panel's dark card and Button brushes, its rows host, its key and pointer handlers, the
        // Root()-parented Popup). Returns true when it exists, false when the build failed (logged; the next hover retries).
        // Never throws.
        bool _SidePanelEnsureFolderMenu() noexcept;
        // Open the submenu beside the panel's By Folder… row: seed the history with this window's filtering folders it lacks
        // (RememberFilterFolderPicks, onlyMissing — the only write an open can make), fill the rows, place it, and — for the
        // keyboard — focus its first row one tick later. A no-op while the panel is closed or the submenu is open (then only
        // the focus moves, when asked). Logs [nav] sidepanel filter folder menu open (hover | keyboard). Never throws.
        //   focusFirst - the keyboard opened it (Right on By Folder…): Pick… takes the keyboard; a hover moves no focus.
        void _SidePanelOpenFolderMenu(bool focusFirst) noexcept;
        // Close the submenu: the pending hover intent and the armed key are dropped; when it held the keyboard, the keyboard
        // goes to the panel's By Folder… row FIRST (closing a Popup that holds focus would drop it anywhere — the Gotcha), or
        // nowhere when the panel is closing too (it then hands the keyboard back itself). Logs [nav] sidepanel filter folder
        // menu close (<reason>). A no-op when closed. Never throws.
        //   reason        - why ("hover left", "esc", "left", "panel closed", "pick", ...).
        //   focusByFolder - give the keyboard to By Folder… when the submenu held it (false when the panel closes with it).
        void _SidePanelCloseFolderMenu(std::wstring_view reason, bool focusByFolder) noexcept;
        // True while the submenu's Popup is open. Never throws.
        bool _SidePanelFolderMenuOpen() const noexcept;
        // (Re)build the submenu's rows: Pick… · a separator · one line per folder (SidePanelFolderMenuLines over `history` and
        // this window's record: its unlisted filtering folders first, then the history, most recent pick first), or a dim
        // "No folder picked yet" line; then the checks and counts (_SidePanelRefreshFolderMenu's texts).
        //   history - the pick history as the open read (and seeded) it.
        // Throws what building XAML throws (the open contains it).
        void _SidePanelFillFolderMenu(const std::vector<::Agentmaster::SidePanelFolderFilter>& history);
        // After any change to the record or the counts while the submenu is open: each folder line brought up to date with the
        // record IN PLACE (SidePanelSyncFolderMenuLine: its check, and its words when the record's spelling or choice moved)
        // and its count recomputed (_SidePanelFolderMenuCounts) — never a rebuild, so the line under the pointer and the
        // keyboard on it stay. A no-op while the submenu is closed. Never throws (logged).
        void _SidePanelRefreshFolderMenu() noexcept;
        // One click on the submenu's row `index`: Pick… gives way to the folder card (what By Folder…'s own click does); a
        // folder line toggles its folder in this window's record (SidePanelToggleFolderLine, through _SidePanelSetFilters)
        // and, when it turned on, records the pick in the history (RememberFilterFolderPicks — the user's "repicking moves to
        // top", shown at the next open). Runs on a clean tick (the pointer-handler rule). Never throws.
        //   index - the row's index in _sidePanelFolderMenuRows when the row was built (checked again here).
        void _SidePanelOnFolderMenuClick(size_t index) noexcept;
        // One click on the ⊘ of the submenu's folder line `index` (SIDE_PANEL.md §2l "NOT: leave out"): leave that folder out of
        // the list (its ✓ goes), or bring a left-out one back — judged against the record as it is (SidePanelToggleNotFolderLine),
        // through the one writer; the lines keep their place. Runs on a clean tick. Never throws (logged).
        //   index - the line's index in _sidePanelFolderMenuRows (checked again here).
        void _SidePanelOnFolderMenuNot(size_t index) noexcept;
        // Each folder line's count: the sessions of the panel's scope that pass the typed text and every filter but By Folder,
        // and that the line's folder alone keeps (SidePanelFolderLineCovers — the matcher's own rule), so a count is what
        // turning that line on would list — the closed sessions too while the header's Closed toggle lists them
        // (_SidePanelCountedHistory). Pick… counts 0.
        //   returns - one count per row of _sidePanelFolderMenuRows.
        // Throws what the reads throw (std::bad_alloc; the callers contain it).
        std::vector<size_t> _SidePanelFolderMenuCounts();
        // Place the open submenu beside the panel's By Folder… row (PlaceSubmenuCard: the panel's right edge, else its left;
        // its first row level with By Folder…), writing offsets only on a real move. Called by every placement of the panel.
        // Never throws (logged).
        void _SidePanelPlaceFolderMenu() noexcept;
        // The HOVER INTENT's one input: what the pointer did (SidePanelFolderMenuHover) arms, re-arms or cancels the one-shot
        // timer — rest on By Folder… = open, rest on another row = close, the submenu reached = no close. Never throws.
        //   what - what the pointer did.
        void _SidePanelFolderMenuHover(SidePanelFolderMenuHover what) noexcept;
        // The hover timer's tick (one-shot): carry out the pending intent if it still holds (the panel open; the submenu
        // closed for an Open, open for a Close). Never throws.
        void _SidePanelOnFolderMenuTimer() noexcept;
        // Record one folder PICKED through By Folder (the folder card's Filter, a submenu line turned on) in the pick history,
        // the user's "repicking moves to top" (RememberFilterFolderPicks: a read-modify-write of the profile's freshest
        // filter-folders.json). Never throws (a failure is logged; the history misses this pick).
        //   path              - the folder (any spelling; trimmed and checked there).
        //   includeSubfolders - the pick's choice.
        void _SidePanelRememberFolderPick(const std::wstring& path, bool includeSubfolders) noexcept;
        // The ⋯ ▸ Card order pick: put the SHARED board sort (AppSettings::boardSort) on `order` through the Manager
        // content's own setter (AgentManagerContent::SetBoardSort — persist, broadcast, re-sort the board), then re-sort this
        // list at once. One sort spec for the board and the panel, as when the panel had its own cycling button.
        //   order   - the picked order.
        //   returns - nothing; a no-op before the panel is built. Without a Manager page (none built yet) nothing is set
        //             and a [sidepanel] line says so.
        //   throws  - what the setter and the rebuild throw (the menu command contains it).
        void _SidePanelSetSort(::Agentmaster::ExplorerSort order);
        // The ⋯ ▸ Card scope pick: put the card list on LOCAL (only the sessions hosted in this window) or GLOBAL (every
        // window's) for THIS window: force a rebuild, persist via the window-record autosave ONLY — never
        // _SidePanelPersistDefaults (the scope has no global default by design: every new window starts LOCAL) and never the
        // Manager's own tree/board scope.
        //   global  - true = GLOBAL, false = LOCAL.
        //   returns - nothing; a no-op before the panel is built and when the list is already on that scope.
        //   throws  - bad_alloc from the log line only (the menu command contains it).
        void _SidePanelSetScope(bool global);
        void _SidePanelToggleScrollToTab(); // the ⋯ menu's ⌖ item: flip the GLOBAL AppSettings::sidePanelTabCardInView (freshest-disk RMW of that one field) + BROADCAST it so every open window follows at once; turning it ON takes the list to the card of the tab on screen right away, OFF drops any reveal still owed and puts the stand-in away (SIDE_PANEL.md §2x)
        void _SidePanelRevealTabCard(const std::wstring& id); // the tab on screen CHANGED and now shows session `id` ("" = it has none, or the Agent Manager page shows): remember whose card the list has to keep in view (SIDE_PANEL.md §2x) and, with the ⌖ toggle ON, owe the list a one-shot scroll to it (coalesced + deferred to a clean tick) — unless the change came from a double-click on that very card in the list: it is under the pointer, and the list stays still. With no session or the toggle OFF, any reveal still owed is dropped and the stand-in goes
        void _SidePanelQueueReveal(); // coalesce the owed reveal onto ONE Low-priority dispatcher tick (after the rebuild/layout that may have just created the card); a no-op while collapsed or when nothing is owed — the expand path / next rebuild re-queues
        void _SidePanelRevealPendingNow(); // the reveal tick's body. A tab change's reveal goes to _SidePanelRevealTabCardNow; a PIN's (SIDE_PANEL.md §2j) is paid here: if the pinned session is a LISTED row, realize the rows around it (a row outside the realized range has no card yet — SIDE_PANEL.md §2f), UpdateLayout + StartBringIntoView its card (minimal scroll) and consume the debt; a session not listed yet keeps it owed. Never throws (XAML failures are logged, Rule #18) and never moves keyboard focus
        // --- The card of the tab on screen (SIDE_PANEL.md §2x; the user's request of 2026-12-26: "When user changes the selected
        // tab, the cards in sidemenu needs to scroll to the selected to have it in view") ---
        // A tab change takes the list to the new tab's card: only when it is out of view, to a third of the way down, in a short
        // glide, and the card then lights up. While the tab stays on screen the list never moves by itself; a STAND-IN for the
        // card shows wherever the card itself does not: at the edge of the list it left by, or on top of the list when the typed
        // text or a filter hides it. The rules are AgentMaster/SidePanelTabCard.h's (pure); these members read the list, move it
        // and draw. UI thread only; each noexcept one logs what it catches (Rule #18) and leaves the list as it is.
        //
        // The session of the tab on screen: "" for a tab without one (a shell, a claude not bound yet), while the Agent Manager
        // page shows, and until the startup's restore is done (it selects tabs of its own, as _SyncManagerSelectionToTab knows).
        //   throws - std::bad_alloc only.
        std::wstring _SidePanelSessionOnScreen();
        // Bring the remembered session in step with the tab on screen, for a tab that moved on to another session IN PLACE (a
        // /clear, a /resume, a claude bound to a waiting tab): no tab changed, so the list does not scroll, but a scroll still
        // owed to the old session is owed to the new one. Asked by every list update; not a tab change's path.
        //   returns - the session the list update has to look for; "" with the ⌖ toggle off (nothing is looked for then).
        //   throws  - std::bad_alloc only.
        std::wstring _SidePanelTabCardFollowTab();
        // The live view of one of a session's two cards.
        //   id      - the session.
        //   tabCard - true for the stand-in, false for the card in the list.
        //   returns - the view, or null when that card does not exist now. Valid until the next list pass or stand-in change:
        //             never keep it past the call that asked.
        AgentSidePanelCardView* _SidePanelCardViewOf(const std::wstring& id, bool tabCard) noexcept;
        // The list row of the tab on screen's card; SIZE_MAX when it has none. Cheap enough for every scroll step: the row it
        // was found at last is looked at first.
        size_t _SidePanelTabCardRow() noexcept;
        // Where that row lies in the list's content: its top and its height, DIPs. Read from the card's own layout slot when it
        // has a card that was laid out (a card can be a little taller than its row: an emoji in its title), else worked out from
        // the row's number.
        //   row    - _SidePanelTabCardRow's answer, never SIZE_MAX.
        //   throws - winrt::hresult_error when XAML refuses the read (a torn-down tree).
        std::pair<double, double> _SidePanelTabCardRowSpan(size_t row);
        // Judge where the stand-in belongs now, and put it there, move it or take it away. The ONE place that decides it: called
        // after everything that can move the card's row, the view over the list, or what the card shows.
        //   modelChanged - what the card shows may have changed (a list update, an indicator, a tab change). False for a scroll
        //                  step, which then touches no text and no brush while the stand-in stays where it is.
        // On a failure the stand-in is dropped whole; the next call builds a new one.
        void _SidePanelTabCardUpdate(bool modelChanged) noexcept;
        // Draw the stand-in at `place` (never None) with what `model` shows, building it when there is none for this session.
        //   throws - winrt::hresult_error when XAML refuses an edit, std::bad_alloc (_SidePanelTabCardUpdate contains both).
        void _SidePanelTabCardShow(::Agentmaster::SidePanelTabCardPlace place, const AgentSidePanelCardModel& model, bool modelChanged);
        // Take the stand-in off the screen but keep it: the same tab's card comes and goes as the user scrolls. Its tooltips are
        // closed (an element that vanishes under the pointer need not raise PointerExited) and its status icon holds still.
        //   throws - winrt::hresult_error when XAML refuses an edit.
        void _SidePanelTabCardHide();
        // Drop the stand-in's card for good, with everything a list card lets go of when it leaves the list (its tooltips, its
        // status icon's motions, its title's pulse). For another session (a card is never re-keyed) and after a failure.
        void _SidePanelTabCardDropView() noexcept;
        // Make the stand-in's frame once and see that it hangs in the right parent: INSIDE the ScrollViewer's template, right
        // over the presenter that shows the list. There a wheel over the stand-in bubbles through the ScrollViewer and scrolls
        // the list, and the scroll bar stays on top of it. A template without a presenter of that name (none known) hangs it over
        // the ScrollViewer instead, where the wheel does nothing.
        //   throws - winrt::hresult_error when XAML refuses an element or an edit.
        void _SidePanelTabCardEnsureHost();
        // Write the room on top of the list: one row high while the stand-in stands there (or its room is held), else none. It is
        // the ScrollViewer's top padding, which shortens the view without moving the rows' offsets.
        //   throws - winrt::hresult_error when XAML refuses the write.
        void _SidePanelTabCardApplyRoom();
        // The pointer left the list: a room held only so that a double-clicked card stayed under it is given back.
        void _SidePanelTabCardReleaseRoom() noexcept;
        // The ⌖ toggle was read afresh (flipped here, or adopted from a settings broadcast): off drops the scroll still owed — not a
        // PIN's (SIDE_PANEL.md §2j), which is no tab selection the setting governs —, the light and the stand-in; on shows the
        // stand-in when the card is out of view. The list itself does not move.
        void _SidePanelTabCardApplySetting() noexcept;
        // The end of a list update: the rows may have moved, and what they moved is not laid out yet.
        void _SidePanelTabCardListUpdated() noexcept;
        // The list has been laid out since the last pass that asked for it: judge the stand-in by the real places, and try again a
        // scroll that met a list without a size.
        void _SidePanelTabCardLaidOut() noexcept;
        // The stand-in's half of _SidePanelRefreshIndicators: that patches the listed rows, and the crown only of those that have a
        // card, while the stand-in can show a session that has neither.
        //   rereadCacheWarm - as there.
        void _SidePanelTabCardRefreshIndicators(bool rereadCacheWarm) noexcept;
        // The list scrolled: judge the stand-in again, and light the card up when this was the end of the glide to it.
        //   settled - the ScrollViewer says the scroll has come to rest (not ViewChanged's IsIntermediate).
        void _SidePanelTabCardOnViewChanged(bool settled) noexcept;
        // Pay a tab change's owed scroll (see _SidePanelRevealPendingNow): find the row — asking the list for one update when it
        // has not looked for this session yet —, then leave the list alone, glide, or hop and glide on the next tick, as
        // ::Agentmaster::PlanSidePanelTabCardScroll says. The debt is consumed before the list moves, so a refused scroll is lost,
        // not retried for ever; a session the list does not know yet keeps it.
        void _SidePanelRevealTabCardNow() noexcept;
        // Light up the card of the tab on screen, once: its stand-in while that shows, else the card in the list (without either,
        // nothing). A light still playing is replaced.
        void _SidePanelTabCardGlow() noexcept;
        // Start the light's motion — from the overlay's Loaded: an animation started on an element outside the live tree is lost.
        // With Windows' animations off it stands still for a second instead.
        //   overlay - the element that loaded; ignored unless it is the light on now.
        void _SidePanelTabCardRunGlow(const winrt::Windows::Foundation::IInspectable& overlay) noexcept;
        // Take the light off its card, played out or not. A no-op without one.
        void _SidePanelTabCardEndGlow() noexcept;
        // Run the slow clock that ends a glide nobody reported the end of, and the light. It stops itself when neither is left.
        //   throws - winrt::hresult_error when XAML refuses the timer.
        void _SidePanelTabCardStartClock();
        // The clock's tick.
        void _SidePanelTabCardTick() noexcept;
        // The stand-in was clicked (its session is selected already): the list goes to the card's place, as for a tab change. The
        // stand-in on top of the list has no place to go to: the click only selects.
        //   id - the session of the stand-in that was clicked.
        void _SidePanelTabCardClick(const std::wstring& id) noexcept;
        // A card in the list was double-clicked: if the tab change that follows is to that session, the list stays still.
        //   id       - the card's session.
        //   byFinger - a touch, which leaves no pointer over the card: a room on top of the list is not held for it.
        //   throws   - std::bad_alloc only.
        void _SidePanelTabCardNoteJump(const std::wstring& id, bool byFinger);
        // Was the stand-in clicked within the double-click time? The list has moved since, so the second press of a double click
        // meant for it lands on some other card, which must not act on it.
        bool _SidePanelTabCardJustClicked() const noexcept;
        void _SidePanelTabCardShutdown() noexcept; // stop the clock (from ~TerminalPage; a teardown off the UI thread is caught and logged)
        std::unordered_set<std::wstring> _HostedSessionIds() const; // the ids of the managed sessions whose tab lives in THIS window (the live _claudeTabs entries) — the ONE "is this session here?" predicate the Explorer Tree's LOCAL scope provider (_WireAgentManagerContent) AND the side panel's LOCAL card list share, so the two surfaces can never disagree; defined in TerminalPage.AgentSidePanel.cpp
        AgentSidePanelCardView _SidePanelCreateCardView(const std::wstring& id); // build ONE card's empty skeleton (_SidePanelBuildCardSkeleton) and wire its select / activate / hover / the shared lazy context menu (anchored on the card, so its Tags item opens under it); the caller fills it with _SidePanelApplyCardModel(fresh=true) and inserts it
        // Agentmaster (SIDE_PANEL.md §2c / §2h): the elements every side panel card has, with NO handler wired — the card grid
        // over a CHILDLESS rounded back, the band area over a CHILDLESS rounded band with the title, the state line with the
        // status icon and its label, the folder line. The session cards (_SidePanelCreateCardView) and the AI search's result
        // cards (_SidePanelAiCreateResultView) wire their own handlers on it, because each looks the card up in its own map;
        // the shape stays ONE code path, so the two kinds of cards can never drift apart.
        //   id                 - the card's session (its title's AutomationId key).
        //   automationIdPrefix - the title's AutomationId prefix ("am.side.card." for a session card, "am.side.ai.result." for a
        //                        result card; E2E_TESTING.md §6.3).
        //   returns            - the unparented skeleton; its glyph is created (the caller tells it whether its host shows:
        //                        the session cards hide with the collapse AND the AI view, the result cards with the collapse).
        //   throws             - winrt::hresult_error when XAML refuses an element (off the UI thread / a torn-down core).
        AgentSidePanelCardView _SidePanelBuildCardSkeleton(const std::wstring& id, std::wstring_view automationIdPrefix);
        // Agentmaster (SIDE_PANEL.md §2c): wire a SESSION card's gestures on its skeleton — the hover ring, click = select,
        // double-click = activate, right-click = the shared lazy session menu — each resolving the card through
        // _SidePanelCardViewOf at event time (a dropped or replaced card is ignored), never by capture. The stand-in for the
        // card of the tab on screen (SIDE_PANEL.md §2x) is wired here too; its click also takes the list to the card's place.
        //   v  - the card (its root Grid owns the handlers); v.tabCard is read here, once.
        //   id - the card's session.
        //   throws - winrt::hresult_error when XAML refuses a registration; the list update's catch resets the list.
        void _SidePanelWireCardHandlers(AgentSidePanelCardView& v, const std::wstring& id);
        void _SidePanelApplyCardModel(AgentSidePanelCardView& view, AgentSidePanelCardModel model, const std::wstring& id, bool fresh); // write `model` into the card: with fresh==false only the values that differ from view.model (a text, a brush, a part added or dropped); fresh==true writes everything (a new card). Then view.model = model
        void _SidePanelApplyCardTags(AgentSidePanelCardView& view, const AgentSidePanelCardModel& model, const std::wstring& id); // give the band the layout `model.tags` needs: untagged = no strip (and the band is exactly the title unless the card is pinned, SIDE_PANEL.md §2j); tagged = [ title * ][ a NEW tag strip ][ pin ] (a changed tag list, tag color or ink replaces the strip; the title element is re-parented, never rebuilt); `id` = the card's session (the strip's ribbons suspend its rich tooltip in the "Sum" off mode)
        // Agentmaster (SESSION_NOTES.md §4c): give the band the NOTE GLYPH `model.hasNote` asks for — the band grid's column 1,
        // left of the tag strip — in the title's ink (`model.darkInk`). A noted card's band becomes the grid if it was the title
        // alone; a card whose note was removed loses the glyph — and the glyph's hover card, if it is up or pending for this
        // session, closes with it (the removed glyph may never raise its PointerExited) — and its band goes back to the title
        // alone when nothing else is left in the grid (_SidePanelReleaseBandGridIfBare). The glyph is hit-testable: its hover
        // opens the session's full rich card beside the panel, and it keeps the card's own tip quiet meanwhile (the tag
        // ribbons' recipe, SIDE_PANEL.md §2b).
        //   view   - the card (a session card or an AI result card: both share the skeleton).
        //   model  - the values it must show: hasNote, darkInk.
        //   id     - the card's session (the glyph's hover opens ITS card; captured by value, looked up again at hover time).
        //   throws - winrt::hresult_error when XAML refuses an edit; the list update's catch resets the list.
        void _SidePanelApplyCardNote(AgentSidePanelCardView& view, const AgentSidePanelCardModel& model, const std::wstring& id);
        // Agentmaster (SIDE_PANEL.md §2j — PIN TO TOP): give the band the pushpin `model.pinned` asks for, at its right end (the band
        // grid's column 3, right of the tag strip), in the title's ink (`model.darkInk`). A pinned card's band becomes the grid if it
        // was the title alone; an unpinned card loses the pushpin, and its band goes back to the title alone when no tag strip is
        // left (_SidePanelReleaseBandGridIfBare). The pushpin is never hit-testable, so a press on it selects the card and the
        // card's tooltip (which names the pin) covers it.
        //   view  - the card (a session card or an AI result card: both share the skeleton).
        //   model - the values it must show: pinned, darkInk.
        //   throws - winrt::hresult_error when XAML refuses an edit; the list update's catch resets the list (and the AI view's
        //            catch keeps the cards it had).
        void _SidePanelApplyCardPin(AgentSidePanelCardView& view, const AgentSidePanelCardModel& model);
        // Agentmaster (SIDE_PANEL.md §2l "By Queue"; the user's pick of 2026-12-25, "A mark and a number"): give the folder line the
        // QUEUE MARK the model asks for, at its right end (dirRow's column 1): "✕ failed" in red, then ⏳ or an amber ⏸ with the
        // number of prompts that wait. A session with neither loses the mark's element (and a tooltip that is up on it). The card's
        // height never moves: the mark's line is no taller than the folder's. Resting on the mark lists the prompts.
        //   view   - the card (a session card, open or closed, or an AI result card: they share the skeleton).
        //   model  - the values it must show: queueFailed, queueWaiting, queueOnHold.
        //   id     - the card's session (the hover reads ITS prompts; captured by value, looked up again at hover time).
        //   throws - winrt::hresult_error when XAML refuses an edit; the list update's catch resets the list.
        void _SidePanelApplyCardQueue(AgentSidePanelCardView& view, const AgentSidePanelCardModel& model, const std::wstring& id);
        // Rewrite a queue mark's tooltip from the session as it is NOW: what failed, how many prompts wait and what holds them, and
        // the prompts in their order (SidePanelQueueTip). Called as the pointer enters the mark, because the card's own data holds
        // no prompt's words; one full registry copy per hover. A session gone meanwhile keeps the text it had. Never throws (logged).
        //   id   - the card's session.
        //   mark - the mark's element.
        void _SidePanelRefreshQueueTip(const std::wstring& id, const winrt::Windows::UI::Xaml::UIElement& mark) noexcept;
        // Agentmaster (SIDE_PANEL.md §2j; SESSION_NOTES.md §4c): make the band the [ title * ][ note glyph Auto ][ tag strip Auto ]
        // [ pushpin Auto ] grid if it is still the title alone — the title is re-parented (never rebuilt) and the band padding
        // moves from it to the grid; a no-op when the grid exists. The band itself stays CHILDLESS (the grid sits beside it in the
        // band area): a rounded element with children would get its own composition node (UI_THREAD.md §10h).
        //   view   - the card.
        //   throws - winrt::hresult_error when XAML refuses an edit (the callers' catches handle it).
        void _SidePanelEnsureBandGrid(AgentSidePanelCardView& view);
        // Agentmaster (SIDE_PANEL.md §2j; SESSION_NOTES.md §4c): back to the plain band — the title alone over the band, the
        // padding on it again — once the grid holds no note glyph, no tag strip and no pushpin; a no-op while any remains, or
        // without a grid.
        //   view   - the card.
        //   throws - winrt::hresult_error when XAML refuses an edit (the callers' catches handle it).
        void _SidePanelReleaseBandGridIfBare(AgentSidePanelCardView& view);
        // Agentmaster (SIDE_PANEL.md §2j): the card menu's own items under "Jump to Tab" (AgentManagerContent::SessionMenuHostItems)
        // — "Pin to Top", and "Unpin" when the session is pinned — read from the session as it is when the menu opens. Each item
        // runs _SidePanelSetPinned one tick after its click (the menu is still closing inside the click and hands focus back as it
        // closes). Nothing is added for a session the registry does not know or that has no live tab (a closed session has no
        // card in the list a pin would order).
        //   menu       - the session menu being filled; the items are appended to it.
        //   id         - the menu's session.
        //   fromAiView - the menu belongs to an AI search result card: the cards list is hidden behind the AI view, so the pin
        //                owes no reveal, and the result cards are refreshed at once to show the pushpin.
        //   throws     - winrt::hresult_error / std::bad_alloc while building the items; the menu's filler contains it.
        void _SidePanelAppendPinItems(winrt::Windows::UI::Xaml::Controls::MenuFlyout& menu, const std::wstring& id, bool fromAiView);
        // Agentmaster (SIDE_PANEL.md §2j): pin a session's card to the top of the list, pin it again (back to the top), or unpin it.
        // A pin stamps SessionInfo::sidePanelPinnedAtUnixMs with NextSidePanelPinStamp — the clock, past the newest pin of every
        // live session — through SessionRegistry::Update, so every window's panel re-sorts from its registry drain and
        // sessions.json saves it; an unpin writes 0. This window's list is then brought up to date at once (the drain's 500 ms
        // throttle would make the card wait), and a pin owes the list a FORCED reveal of the card at its new place
        // (_sidePanelRevealForced: paid whatever the ⌖ setting says), unless `revealAfter` is false. Logged as one [nav] line.
        //   id          - the session; unknown or closed => nothing changes.
        //   pin         - true = Pin to Top (also a pin again), false = Unpin.
        //   revealAfter - scroll the cards list to the pinned card once it is listed at the top (false for a pin made from an AI
        //                 search result: the list is behind the AI view, and a scroll owed until the view closes would surprise).
        //   returns     - nothing.
        //   throws      - nothing: a failure is logged (Rule #18) and the list is marked dirty for the periodic tick to catch up.
        void _SidePanelSetPinned(const std::wstring& id, bool pin, bool revealAfter) noexcept;
        // Agentmaster (SIDE_PANEL.md §2k — "next to the card's tab", the user's rule of 2026-11-07: "When user right-click a
        // sidemenu card and fork or open new, then the new tab must be created next to the card's tab we right-clicked (and that
        // tab's window obviously)"): a side panel card menu's "Open New Session Here…" / "Open New Codex Session Here" (fork =
        // false) or "Fork session…" (fork = true). The dialog opens HERE, where the user clicked (since 2026-12-25; a Codex card
        // starts at once), and its launch goes RIGHT AFTER the card's tab — the WT tab menu's own "Here" placement (its index +
        // 1) — in whichever window hosts that tab when the user launches (_LaunchSlotFor; a hand-over through the session-action
        // fan-out, whose window comes to the front). A session NO window hosts a tab for — a live adopted session no window has
        // bound (no injector), or one closed since the menu opened — keeps the menu's old behavior: this window, at the end of the
        // strip. A launch made while the Agent Manager page is on screen stays behind the page.
        //   sessionId - the card's session; empty is a no-op.
        //   fork      - false: a new session in the card's folder; true: a fork of the card's session.
        //   returns   - nothing: the outcome is in hooks.log ([nav] sidepanel …, then the dialogs' and the seams' own lines).
        //   throws    - nothing: a failure is logged (Rule #18) and nothing opens.
        void _SidePanelLaunchNextToTab(const std::wstring& sessionId, bool fork) noexcept;
        // Agentmaster (SIDE_PANEL.md §2k): the hosting window's half of a launch another window's dialog was answered with
        // (_HandLaunchToHostingWindow) — this window comes to the front, since the new tab shows here and it can sit behind the one
        // the user clicked in, and the launch runs right after `sessionId`'s tab.
        //   sessionId - the session whose tab the new one belongs beside; the fork's source.
        //   fork      - a fork of it, else a new session.
        //   answer    - EncodeDialogLaunch's string; one that does not read back opens nothing (logged).
        //   returns   - false, touching nothing, when this window does not host the session's tab; true otherwise.
        //   throws    - what the spawn / fork seams throw on a torn-down tree (winrt::hresult_error) and std::bad_alloc; the caller
        //               contains it. UI thread only.
        bool _SidePanelLaunchNextToTabHere(const std::wstring& sessionId, bool fork, const std::wstring& answer);
        // Agentmaster (SIDE_PANEL.md §2k): the session-action words that carry a launch dialog's answer to the window hosting the
        // tab the new one belongs beside (_RemoteSessionAction reads them); the argument is EncodeDialogLaunch's string. Distinct
        // from every Telegram action word and the session menu's own, so nothing else can send one by accident.
        static constexpr const wchar_t* kSidePanelNewSessionNextAction{ L"sidepanel-new-session-next" };
        static constexpr const wchar_t* kSidePanelForkNextAction{ L"sidepanel-fork-next" };

        // ===== Agentmaster: the side panel card's RENAME CARD (SIDE_PANEL.md §2o; TerminalPage.AgentSidePanel.cpp) =====
        // The user's report of 2026-11-18, "In sidemenu, the rename function doesn't work. please refactor the sidemenu's rename
        // to be at the card and update all (tab, telegram, like a regular rename does)", and their pick on mockups the same day,
        // "Floating rename card". The session menu's "Rename" on a side panel card (and on an AI search result card of an open
        // session) used to open the Explorer tree's in-place editor, which lives on the Agent Manager page — hidden behind the
        // terminal tab the side panel sits beside, so nothing showed. It now opens a small card UNDER the side panel card:
        // "Rename · <title>", the title in a box, a key hint, Cancel / Rename. A Root()-parented Popup built once, the note
        // editor's recipe (a ContentDialog's or a Flyout's text box gets no keypresses under XAML Islands). Enter renames,
        // Shift+Enter starts a new line (a title can have two lines), Esc cancels — both on the key-UP, so neither key's CR / ESC
        // reaches claude once the keyboard goes back to the terminal —, and a press outside the card or a tab switch renames.
        // The rename is the ONE rename seam, _RenameClaudeSession (Rule #11): the registry title, the tab title (re-pinned in
        // whichever window hosts it), every window's cards and the Manager page, and the Telegram topic's name.

        // Open the rename card for `sessionId` just under `anchor` (the shared session menu's SessionMenuHost::rename) — one
        // dispatcher tick later, so the invoking menu's close has handed the focus back first; its box takes the keyboard with
        // the whole title selected a tick after that (a TextBox never laid out yet can refuse a same-tick focus). A card already
        // open for ANOTHER session renames that session first (the click-away rule: what was typed is never dropped); a reopen
        // for the same session keeps what is typed.
        //   sessionId - the session to rename. "" opens nothing; a session the registry no longer knows, or no longer has open,
        //               opens nothing (logged).
        //   anchor    - the side panel card the menu was opened on. Null, or recycled since the click (its transform throws),
        //               keeps the window's top-left default spot.
        //   returns   - nothing.
        //   throws    - nothing: a failure is logged (Rule #18) and no card opens.
        void _SidePanelOpenRenameCard(const std::wstring& sessionId, const winrt::Windows::UI::Xaml::FrameworkElement& anchor) noexcept;
        // Build the rename card ONCE and parent its Popup into Root(): the header, the box, the hint line, Cancel / Rename, the
        // card's key hooks (Esc / Enter act on the key-UP) and the Root() outside-press hook (a press outside renames). A no-op
        // once built. UI thread only.
        //   throws - what XAML object creation throws (winrt::hresult_error) and std::bad_alloc; its one caller (the open tick)
        //            contains it.
        void _SidePanelEnsureRenameCard();
        // Close the rename card. With `commit`, the session is renamed when the box differs from the title the card opened
        // with (::Agentmaster::SessionTitleToCommit: trimmed; a blank or untouched box renames nothing) — the rename itself one
        // dispatcher tick later (_SidePanelRenameSession), since a close can run inside a key or pointer handler. The keyboard
        // goes back where it was when the card opened, when the card held it (TCM-K2: AgentPanelHoldsKeyboard asked before the
        // close, then _ReturnKeyboardAfterPanel). Idempotent: a closed card does nothing. UI thread only.
        //   commit - true: rename first (Enter, Rename, a press outside, a tab switch, another session's card). false: drop the
        //            edit (Esc, Cancel).
        //   reason - why it closes, for the one [nav] line in hooks.log ("enter", "esc", "click outside", "tab switch", …).
        //   throws - nothing: each step is contained and logged, and the card closes whatever failed.
        void _SidePanelCloseRenameCard(bool commit, std::wstring_view reason) noexcept;
        // The rename card's commit, on its own dispatcher tick: _RenameClaudeSession (the registry title, this window's tab,
        // and through the registry every other window's tab, cards and Manager page, and the Telegram topic), then THIS window's
        // side panel list at once (the drain's 500 ms throttle would leave the card on its old title while the user watches —
        // the pin's way, _SidePanelSetPinned): a collapsed panel owes its update, the AI view refreshes its result cards.
        //   sessionId - the session; one closed or gone since the card opened is not renamed (logged).
        //   title     - the new title, already trimmed and different (SessionTitleToCommit's answer).
        //   returns   - nothing.
        //   throws    - nothing: a failure is logged (Rule #18) and the list is marked dirty for the periodic tick.
        void _SidePanelRenameSession(const std::wstring& sessionId, const std::wstring& title) noexcept;
        winrt::Windows::UI::Xaml::Controls::Primitives::Popup _sidePanelRenamePopup{ nullptr }; // the rename card's popup (parented into Root(), top-left aligned so its offsets are root-relative); built once
        winrt::Windows::UI::Xaml::Controls::Border _sidePanelRenameCard{ nullptr }; // the card: the outside-press boundary, the key hooks' host, and the root _SidePanelCloseRenameCard ends the tooltips under
        winrt::Windows::UI::Xaml::Controls::TextBlock _sidePanelRenameHeader{ nullptr }; // "Rename · <the title's first line>"
        winrt::Windows::UI::Xaml::Controls::TextBox _sidePanelRenameBox{ nullptr }; // the title box: AcceptsReturn (a title's second line survives the round trip), Enter claimed for the commit in its PreviewKeyDown
        std::wstring _sidePanelRenameSessionId; // the session the open card renames ("" = closed)
        std::wstring _sidePanelRenameOpenedTitle; // the title the card opened with: a commit that changed nothing renames nothing, so a rename made meanwhile elsewhere stands
        bool _sidePanelRenameOutsideHooked{ false }; // the Root() outside-press hook is registered (once per page; inert while the card is closed)
        // TCM-K2: the Control that held the keyboard when the card opened (AgentCaptureFocusReturn: normally the terminal the side
        // panel sits beside), where the close gives it back when the card held it. Empty = the current tab gets it. Weak: the
        // target may be rebuilt or closed while the card is up. Cleared by every close.
        winrt::weak_ref<winrt::Windows::UI::Xaml::Controls::Control> _sidePanelRenameReturnFocus;
        // An Escape went DOWN inside the open card (anywhere in it), so its key-UP cancels; an Enter without Shift went down IN
        // THE BOX, so its key-UP renames. Closing on the key-down would hand the rest of the keystroke — its ESC or CR — to what
        // gets the keyboard next, which is claude (an interrupt, a submit). An Enter on a focused button is the button's own
        // click, never armed here. Set by the hooks, consumed by the card's key-up hook, disarmed by any other key-down and by
        // every open and close, so a key-up whose key-down happened before the card opened never acts.
        bool _sidePanelRenameEscArmed{ false };
        bool _sidePanelRenameCommitArmed{ false };
        winrt::Windows::UI::Xaml::Controls::StackPanel _SidePanelMakeTagStrip(const std::vector<std::wstring>& tags,
                                                                              const std::vector<winrt::Windows::UI::Color>& colors,
                                                                              bool darkInk,
                                                                              double hangPx,
                                                                              const winrt::Windows::UI::Xaml::UIElement& card,
                                                                              const std::wstring& id); // a card's top-right tag strip: one ribbon per tag in its resolved `colors` entry (capped at kSidePanelCardTagSlots, the last slot a "+N" — with its own floating tip in the classic mode only), each opening the shared tag hover panel; hung from the band's top edge by `hangPx`; a tooltip-FREE zone for `card` (held weakly) so the card's floating tip never stacks on the hover panel — and, with the summary hidden, a ribbon / "+N" entry detaches the card's rich tooltip (_SidePanelSuspendCardToolTip(id))

        // ===== Agentmaster: the side panel's AI SEARCH (SIDE_PANEL.md §2h; TerminalPage.AgentSidePanel.cpp) =====
        // True while the side panel's card list is not on screen: the panel is collapsed, or the AI view covers it. The fleet
        // list then defers its updates (marks itself dirty), keeps a ⌖ reveal owed, and stops its status icons' motions —
        // the collapse rules, for the same reason: nothing would be seen. Never throws.
        bool _SidePanelCardsHidden() const noexcept;
        // Make room in the filter box for the "AI" toggle over its right end: grow the box's right padding by the toggle's
        // reserve, and shift the box's own clear button (the template part DeleteButton) left by the same amount, each ONCE —
        // the Sessions page's _SessionsAiFitToggleIntoBox for the slim box. Called at the box's Loaded, GotFocus and
        // TextChanged until both are done. Never throws (a failure is logged; the next call tries again).
        void _SidePanelAiFitToggleIntoBox();
        // Turn the AI view on or off for THIS window. On: the filter box becomes the request line (emptied, its placeholder
        // and tip changed), the AI view replaces the card list and shows the conversation's current state and list; no
        // process starts (the first click into the box or the first request starts it). Off: the box filters the cards again
        // (emptied), the cards come back and catch up; the conversation is kept.
        //   on         - the mode to enter.
        //   userAction - true for the toggle's click: the change is persisted (this window's record + the new-window default),
        //                logged as [nav], refused with the "Claude not detected" notice when there is no native claude.exe,
        //                and an AI-on puts the caret in the box (which starts the process: the click asked to search). false
        //                for the window's open (the seeded mode is applied silently, nothing persisted, no focus moved).
        // Never throws: a failure is logged and leaves the toggle showing the mode that holds.
        void _SidePanelSetAiMode(bool on, bool userAction);
        void _SidePanelUpdateAiButton(); // pin the "AI" toggle's IsChecked to _sidePanelAiMode (the member is the truth; the ToggleButton flips itself before Click). Never throws past a XAML write on a live control
        // Build the AI view (the strip and the results list) into the cards host on the first AI-on; a no-op once built.
        // Throws what XAML throws (hresult_error); _SidePanelSetAiMode contains it.
        void _SidePanelAiEnsureView();
        // Register THIS window's side-panel listener on the process's search agent, once (events are marshalled to this
        // window's UI thread and handled by _OnSidePanelAiEvent). The first call creates the agent object (no process).
        // Throws what SharedSessionSearchAgent() throws on its first call, std::bad_alloc.
        void _SidePanelAiAttach();
        // ~TerminalPage: remove the side-panel listener (Rule #10). Thread-safe (the destructor can run on a pool thread),
        // touches no XAML, never throws; a no-op for a window that never turned the AI view on.
        void _SidePanelAiDetach() noexcept;
        // Tell the agent whether the side panel's AI view SHOWS the conversation now (SessionSearchAgent::SetListenerShowing on
        // this view's listener): AI mode on, the panel expanded, and no Sessions page covering it. A request that ends while no
        // view shows it leaves its answer waiting for every AI toggle (SIDE_PANEL.md §2h "The AI toggle's signals"); a view that
        // starts showing while one waits reads it, everywhere. Called at every change of the three: the AI toggle, the
        // collapse, the Sessions page coming on / off screen, and this view's listener appearing.
        //   sessionsPageShown - the Sessions page's on-screen state when the caller knows it before the mirror does; nullopt =
        //                       read _sessionsPageVisible.
        // A no-op while this view has no listener (it never showed the conversation). Never throws.
        void _SidePanelAiReportShowing(std::optional<bool> sessionsPageShown = std::nullopt) noexcept;
        // Send the box's text to the conversation (the newest request wins), remember the turn (its end arms the park), clear
        // the box. An empty box does nothing; a missing claude.exe shows the "Claude not detected" notice. Never throws.
        void _SidePanelAiAsk();
        // The request box got keyboard focus in AI mode: start the search's process and read its index in the background
        // (SessionSearchAgent::Prewarm) — the "a click into the box starts it" rule; nothing when claude.exe is missing (the
        // request itself shows the notice). Never throws.
        void _SidePanelAiPrewarm();
        // The copy button under ⊘, on a clean tick (the user's request of 2026-11-10, SIDE_PANEL.md §2h "⊘ and the copy
        // button"): put the WHOLE conversation — every request with the reply to it — and the sessions listed now on the
        // clipboard as Markdown (AgentMaster/SidePanelAiCopy.h: the agent's record folded by SidePanelAiCopyExchanges, the text
        // written by BuildSidePanelAiCopyText), play the chime every Agentmaster copy plays once it landed, and give an EMPTY
        // request box the newest request back (_SidePanelAiWriteRefill; no focus: a click into the box is what starts the
        // search's process, and a copy asks for none). Logs [nav] sidepanel ai-copy with lengths and counts, never the words.
        // Never throws: a failure is logged (Rule #18) and copies nothing.
        void _SidePanelAiCopyConversation();
        // Write `refill` into the request box with the caret after it — ⊘'s and the copy button's "an EMPTY box gets the newest
        // request back" (SidePanelAiRefillText decided it; "" = the box keeps what it holds and nothing is written). AI mode
        // only: in filter mode the words would filter the cards. The box's TextChanged ignores the write (AI mode filters
        // nothing).
        //   refill - the text to write; "" writes nothing.
        // Throws what a XAML write throws (hresult_error); the callers' handlers contain it.
        void _SidePanelAiWriteRefill(const std::wstring& refill);
        // Arm the process's park (SessionSearchAgent::ParkProcessAfter, _SessionsAiParkDelayMs) — unless a Sessions page shows
        // the AI search (its rule holds the process then) or the conversation is answering now (its end arms it again).
        //   why - the cause, for the [ai-search] line ("request ended", "box left").
        // Never throws.
        void _SidePanelAiArmPark(std::wstring_view why) noexcept;
        // One agent event on this window's UI thread: keep the epoch, arm the park when THIS window's request ended, apply the
        // list rule (AgentMaster/SidePanelAiList.h — the user's "update the list only at the end when the result is final": a
        // running request's candidates and shows leave the list alone; its end takes the conversation's list when it differs
        // from the one on screen; a reset clears it at once), count the newest search's candidates for the strip, repaint the
        // strip, the count line and (when the list changed) the result cards.
        //   e - the event, with the conversation's state after it.
        // Throws what the rebuild throws (hresult_error); the dispatched caller logs it.
        void _OnSidePanelAiEvent(const ::Agentmaster::SessionSearchEvent& e);
        // Take the conversation's shown list as the view's list (AI on, a reset, the end of a request that changed it): its ids,
        // its whys, and the index entries the agent's index holds for them (EntriesFor); ids neither the registry nor that index
        // knows are fetched from disk off the UI thread (_SidePanelAiFetchMissingEntries).
        //   snapshot - the conversation's state.
        // Throws std::bad_alloc; what SharedSessionSearchAgent() throws on its first call.
        void _SidePanelAiAdoptSnapshot(const ::Agentmaster::SessionSearchSnapshot& snapshot);
        // Read the index entries of `ids` from disk on a pool thread (LoadSessionIndexEntryById), then — back on the UI thread,
        // when the view still shows the same list (`listSeq`) — keep them and rebuild the cards that lacked them. A
        // terminate-netted fire_and_forget that holds the page only weakly across the pool hop (the page-teardown rule).
        winrt::fire_and_forget _SidePanelAiFetchMissingEntries(std::vector<std::wstring> ids, uint64_t listSeq);
        // Repaint the strip (the dot or the loading icon, request, plan / status / answer, thinking level, context size, the
        // reset's enabled state) from the conversation's state, and dim the result cards while a request runs (they are the
        // LAST answer's list until it ends). A no-op before the view exists. Throws what XAML throws.
        void _SidePanelAiUpdateStrip(const ::Agentmaster::SessionSearchSnapshot& snapshot);
        // Show the strip's loading icon in the dot's place (working: the ring visible and spinning, the dot collapsed), or the
        // dot (the ring collapsed and stopped). The caller decides `working` — a request runs or the process starts, AND the
        // view can be seen (AI mode, the panel expanded) — so a ring nobody can see never keeps the compositor animating.
        // Change-gated writes.
        //   working - true: the ring; false: the dot.
        //   returns - nothing; a no-op before the view exists.
        //   throws  - nothing: a failed write (a window tearing down) is logged (Rule #18); the next strip repaint tries again.
        void _SidePanelAiShowWorking(bool working) noexcept;
        // Write the count line for AI mode ("3 sessions found", "AI search — searching…", the idle hint) — only when its text
        // changed. A no-op outside AI mode (the card list owns the line then). Throws what XAML throws.
        void _SidePanelAiUpdateCountLine(const ::Agentmaster::SessionSearchSnapshot& snapshot);
        // Rebuild the result cards from the list (_sidePanelAiShownIds): shut the old cards' status icons down, then one new
        // card per listed session, in the model's order, its model computed from the registry (an open or a closed record)
        // or its index entry. Never throws: a failure is logged and leaves the list empty until the next event.
        void _SidePanelAiRebuildResults();
        // Re-derive every result card's model from the registry (a listed session opened, closed, renamed or changed state;
        // the "ago" texts aged) and write only the cards whose model moved. Called by the registry drain and the periodic
        // tick while the AI view shows. Never throws (a failure rebuilds the cards on the next list event).
        void _SidePanelAiRefreshResults();
        // Shut down and drop every result card (their status icons first: motions stop, the ring's clock hold is given back).
        // Never throws.
        void _SidePanelAiClearResultCards() noexcept;
        // Compute ONE result card's model and facts: from the registry record when it has one (an open session: its live state;
        // a closed one: "closed"), else from its index entry, else a placeholder ("reading…") whose entry the disk fetch brings.
        //   id          - the session.
        //   lean        - its registry record (GetWithoutQueue), or nullopt.
        //   dirColors   - this pass's one LoadDirColorIndex snapshot (every card's band color resolves against it).
        //   tagColors   - this pass's LoadAllTagColors() (empty when no listed session is tagged).
        //   tags        - the session's bookmark tags (GetSessionTags), in add order.
        //   out         - the facts the card's gestures need (open, known, dir, title, hasMessages, whyText) — written here.
        //   returns     - the card model (the session card's AgentSidePanelCardModel: band, title, state, timing, folder, tags, tip).
        //   throws      - std::bad_alloc.
        AgentSidePanelCardModel _SidePanelAiResultModelFor(const std::wstring& id,
                                                           const std::optional<::Agentmaster::SessionInfo>& lean,
                                                           const ::Agentmaster::DirColorIndex& dirColors,
                                                           const std::map<std::wstring, std::wstring>& tagColors,
                                                           const std::vector<std::wstring>& tags,
                                                           AgentSidePanelAiResultView& out);
        // Build ONE result card: the shared skeleton (_SidePanelBuildCardSkeleton), the why row, and the result gestures —
        // hover ring, click (select + summary peek, or the transcript for a session the registry never knew), double-click
        // (jump to its tab, or resume it as a new tab here), right-click (the shared session menu for an open session, the
        // closed-session menu otherwise). Every handler reaches the card through `sender` and the view through
        // _sidePanelAiResultViews, never by capture (the element -> handler -> element leak rule).
        //   id      - the session.
        //   returns - the view (the caller writes its model with _SidePanelAiApplyResultModel and appends the card).
        //   throws  - winrt::hresult_error when XAML refuses an element.
        AgentSidePanelAiResultView _SidePanelAiCreateResultView(const std::wstring& id);
        // Write a result card's model and why: every value when `fresh`, else only the values that moved (the periodic
        // refresh). The state label reads "closed" for a session with no live tab. Throws winrt::hresult_error when XAML
        // refuses an edit (the callers contain it).
        void _SidePanelAiApplyResultModel(AgentSidePanelAiResultView& view, AgentSidePanelCardModel model, const std::wstring& id, bool fresh);
        // Paint the selection ring of the result cards after the side panel's selection moved from `previous` to `current`
        // (_SidePanelSelectSession calls it), so a result card highlights like the session card of the same session. Never
        // throws (a refused write is logged).
        void _SidePanelAiRestyleSelection(const std::wstring& previous, const std::wstring& current) noexcept;
        // A result card's click: a session the registry knows is SELECTED (the summary area peeks it, the Manager lens follows
        // an open one, and the tab strip reveals it on the Agent Manager page); one it never knew opens its transcript in the
        // reading view instead (no summary record exists). Never throws.
        void _SidePanelAiClickResult(const std::wstring& id);
        // A result card's double-click, on a clean tick: an open session's tab is activated (cross-window); a closed one is
        // resumed as a new tab in this window (_ResumeSessionFromDisk: transcript-gated, the "Claude not detected" gate
        // included). A session whose folder is not known yet opens its transcript instead. Never throws.
        void _SidePanelAiOpenResult(const std::wstring& id);
        // The right-click menu of a CLOSED result: Resume here · Fork here… · Open New Session Here… (each opens its dialog) ·
        // Show Transcript · Copy ▸ (Session Id, Folder Path). Lazily filled on Opening, so it reflects the session at open
        // time (a resume elsewhere since the list was drawn jumps instead). Throws what XAML throws (the caller contains it).
        winrt::Windows::UI::Xaml::Controls::MenuFlyout _SidePanelAiMakeClosedResultMenu(const std::wstring& id);

        std::wstring _evaluatePathForCwd(std::wstring_view path);

        winrt::Microsoft::Terminal::TerminalConnection::ITerminalConnection _CreateConnectionFromSettings(Microsoft::Terminal::Settings::Model::Profile profile, Microsoft::Terminal::Control::IControlSettings settings, const bool inheritCursor);
        winrt::Microsoft::Terminal::TerminalConnection::ITerminalConnection _duplicateConnectionForRestart(const TerminalApp::TerminalPaneContent& paneContent);
        void _restartPaneConnection(const TerminalApp::TerminalPaneContent&, const winrt::Windows::Foundation::IInspectable&);

        safe_void_coroutine _OpenNewWindow(const Microsoft::Terminal::Settings::Model::INewContentArgs newContentArgs);
        // Agentmaster (M10 Increment 3; PERSISTENCE.md §13.5): reopen every saved window NOT currently
        // open, each via `wt -w -1 -s <idx>` (the same new-window-by-persisted-index path the Emperor
        // uses at startup) — the Manager's "Reopen Windows (N)" recover button.
        safe_void_coroutine _ReopenSavedWindows();
        // Agentmaster (M10 window-grouped restore): reopen ONE saved window by its canonical record index
        // (`agentmaster -w -1 -s <idx>`) — the per-window "Reopen window" button in the grouped Archived
        // overlay. Same single-instance handoff as _ReopenSavedWindows, for a single record.
        safe_void_coroutine _ReopenSavedWindow(int index);

        void _OpenNewTerminalViaDropdown(const Microsoft::Terminal::Settings::Model::NewTerminalArgs newTerminalArgs);

        bool _displayingCloseDialog{ false };
        void _SettingsButtonOnClick(const IInspectable& sender, const Windows::UI::Xaml::RoutedEventArgs& eventArgs);
        void _CommandPaletteButtonOnClick(const IInspectable& sender, const Windows::UI::Xaml::RoutedEventArgs& eventArgs);
        void _AboutButtonOnClick(const IInspectable& sender, const Windows::UI::Xaml::RoutedEventArgs& eventArgs);

        void _KeyDownHandler(const Windows::Foundation::IInspectable& sender, const Windows::UI::Xaml::Input::KeyRoutedEventArgs& e);
        void _ManagerPaneNavPreviewKeyDown(const Windows::Foundation::IInspectable& sender, const Windows::UI::Xaml::Input::KeyRoutedEventArgs& e); // Agentmaster: tunneling handler on the page Root + the Manager page root — while the Agent Manager page is on screen, dispatch TAB-SWITCHING chords (NextTab/PrevTab/SwitchToTab) so ctrl+tab / ctrl+alt+<n> reach a tab even when a Manager box is focused (the bubbling _KeyDownHandler is eaten by the box); other keys fall through.
        static ::Microsoft::Terminal::Core::ControlKeyStates _GetPressedModifierKeys() noexcept;
        static void _ClearKeyboardState(const WORD vkey, const WORD scanCode) noexcept;
        void _HookupKeyBindings(const Microsoft::Terminal::Settings::Model::IActionMapView& actionMap) noexcept;
        void _RegisterActionCallbacks();

        void _UpdateTitle(const Tab& tab);
        void _UpdateTabIcon(Tab& tab);
        void _UpdateAllTabIcons(); // Agentmaster: re-apply the GLOBAL "Show icons on tabs" (AppSettings::showTabIcon) to every tab live (cog Save + cross-window broadcast — the _updateAllTabCloseButtons twin)
        void _UpdateReservedTabTitleLines(); // Agentmaster: push the MAX title-line-count across ALL tabs to every header's line-reserver, so the tab strip's height stays consistent regardless of virtualization (a multi-line title tab scrolled out of view no longer snaps the row shorter). Called on any title change + tab add/remove.
        void _UpdateTabView();
        void _UpdateTabWidthMode(); // Agentmaster: applies the EFFECTIVE mode (_EffectiveTabWidthMode — the cog's override, else Terminal's own tabWidthMode); a real change re-applies the mode-dependent per-tab width bounds (_ApplyTabSizingToAllTabs) and, entering Equal, drops the stale cap the other modes leave on the strip's list (_ClearTabStripListMaxWidth)
        // Agentmaster (tab sizing — the cog's Tabs & Overlay "TAB SIZE" section; AppSettings::tabWidthMode /
        // tabMinWidth / tabMaxWidth / tabTitleFontSize / tabTitleFontWeight / tabMinHeight). All UI thread.
        winrt::Microsoft::UI::Xaml::Controls::TabViewWidthMode _EffectiveTabWidthMode() const; // the mode the strip should use: the cog's tabWidthMode, or Terminal's own GlobalSettings().TabWidthMode() while it is left on "Windows Terminal setting" (and before settings load)
        void _ApplyTabSizingSettings(bool relayoutStrip); // THE apply: publish the width-mode override for Tab's rename box + the Equal-mode bounds as MUX's TabViewItemMin/MaxWidth APPLICATION resources (process-wide), apply the mode, then every tab's height / title font / mode-dependent bounds; relayoutStrip (cog Save + broadcast — not engine init, where no tab exists yet) forces MUX to re-run its equal-width pass when only the bounds changed
        void _ApplyTabSizingToAllTabs(); // _ApplyTabSizingToTab for every tab + its rename box's width ceiling (Tab::RefreshHeaderRenamerMaxWidth)
        uint32_t _ApplyTabSizingToTab(const winrt::Microsoft::UI::Xaml::Controls::TabViewItem& tabViewItem); // one tab: MinHeight, the mode-dependent MinWidth/MaxWidth (MUX owns widths in Equal — cleared there), and the header's title font. Defaults CLEAR Agentmaster's local values (the XAML styles govern — byte-identical to before). The RENAME HOLD (tab title fit): while the header's rename box is open on the SELECTED tab of an Equal-width strip, MinWidth = RenamingTabWidth (the maximum tab width, 200 px floor) so the box — bounded by its tab since the title row — has room; only the selected tab, as designed (the original reason, that widening another made MUX scroll the strip to the selected one, is gone since the strip ignores bring-into-view requests; the page reveals the renaming tab itself, _TrackRenamingTabInStrip). Returns the held width in px, or 0 when no hold is in force. Called by _InitializeTab for every new tab, by _ApplyTabSizingToAllTabs, and on Tab::RenamerOpenChanged (rename box opened / closed)
        void _PublishTabWidthBounds(double minWidth, double maxWidth); // write the Equal-mode clamp bounds into Application.Resources (TabViewItemMinWidth / TabViewItemMaxWidth — the keys MUX's TabView::UpdateTabWidths re-reads on every pass); PROCESS-wide, and a no-op when already in force
        void _ForceTabStripWidthPass(); // make MUX re-run its private equal-width pass NOW (a mode flip-and-back within one UI tick — nothing paints in between), so new bounds land without waiting for a resize / tab add
        void _ClearTabStripListMaxWidth(); // drop the MaxWidth MUX's SizeToContent/Compact pass leaves on the inner TabListView (Equal mode never sets one, so a stale cap would keep the strip from growing with the window)
        void _SetBackgroundImage(const winrt::Microsoft::Terminal::Settings::Model::IAppearanceConfig& newAppearance);

        void _DuplicateFocusedTab();
        void _DuplicateTab(const Tab& tab, uint32_t insertPosition = -1); // Agentmaster: insertPosition threads tab placement (default -1 == end/NewTabPosition; a "Fork session" context-menu invoke passes clickedIndex+1 so the fork lands next to the clicked tab)

        safe_void_coroutine _ExportTab(const Tab& tab, winrt::hstring filepath);

        winrt::Windows::Foundation::IAsyncAction _HandleCloseTabRequested(winrt::TerminalApp::Tab tab, bool skipConfirmClose = false);
        void _CloseTabAtIndex(uint32_t index);
        void _CloseTabsBefore(const winrt::TerminalApp::Tab& tab); // Agentmaster: context-menu "Close tabs to the left"
        void _CloseAllTabs(const bool favoriteFirst); // Agentmaster: context-menu "Close > Close all tabs" / "★ Favorite & close all tabs"
        bool _WindowHasManagedSession() const; // Agentmaster (FAVORITES.md): does this window host >=1 managed Claude/Codex session? (gates "★ Favorite & close all tabs" visibility)
        void _RemoveTab(const winrt::TerminalApp::Tab& tab);
        safe_void_coroutine _RemoveTabs(const std::vector<winrt::TerminalApp::Tab> tabs, const bool forceFavorite = false); // Agentmaster: forceFavorite pre-commits the "★ Favorite & Close All" disposition (a 2-button confirm) for the favorite-&-close-all path

        void _InitializeTab(winrt::com_ptr<Tab> newTabImpl, uint32_t insertPosition = -1);
        void _RegisterTerminalEvents(Microsoft::Terminal::Control::TermControl term);
        void _RegisterTabEvents(Tab& hostingTab);
        // Agentmaster: make a tab's context menu ready to show (its session lines, labels, which lines ask first, Filter lines
        // and grays, read as they are now). Run by the menu's own Opening and by the notification card's right click, which shows
        // a copy of it (NOTIFICATIONS.md §11.5), so both show the same lines. UI thread. Throws what its XAML writes throw
        // (winrt::hresult_error) and std::bad_alloc.
        void _PrepareTabContextMenu(Tab& tab);

        void _DismissTabContextMenus();
        void _FocusCurrentTab(const bool focusAlways);
        bool _HasMultipleTabs() const;

        void _SelectNextTab(const bool bMoveRight, const Windows::Foundation::IReference<Microsoft::Terminal::Settings::Model::TabSwitcherMode>& customTabSwitcherMode);
        bool _SelectTab(uint32_t tabIndex);
        bool _MoveFocus(const Microsoft::Terminal::Settings::Model::FocusDirection& direction);
        bool _SwapPane(const Microsoft::Terminal::Settings::Model::FocusDirection& direction);
        bool _MovePane(const Microsoft::Terminal::Settings::Model::MovePaneArgs args);
        bool _MoveTab(winrt::com_ptr<Tab> tab, const Microsoft::Terminal::Settings::Model::MoveTabArgs args);
        void _MoveTabToEdge(winrt::com_ptr<Tab> tab, bool toEnd); // Agentmaster: context-menu "Move to start/end"

        std::shared_ptr<ThrottledFunc<>> _adjustProcessPriorityThrottled;
        void _adjustProcessPriority() const;

        template<typename F>
        bool _ApplyToActiveControls(F f) const
        {
            if (const auto tab{ _GetFocusedTabImpl() })
            {
                if (const auto activePane = tab->GetActivePane())
                {
                    activePane->WalkTree([&](auto p) {
                        if (const auto& control{ p->GetTerminalControl() })
                        {
                            f(control);
                        }
                    });

                    return true;
                }
            }
            return false;
        }

        winrt::Microsoft::Terminal::Control::TermControl _GetActiveControl() const;
        std::optional<uint32_t> _GetFocusedTabIndex() const noexcept;
        std::optional<uint32_t> _GetTabIndex(const TerminalApp::Tab& tab) const noexcept;
        TerminalApp::Tab _GetFocusedTab() const noexcept;
        winrt::com_ptr<Tab> _GetFocusedTabImpl() const noexcept;
        TerminalApp::Tab _GetTabByTabViewItem(const IInspectable& tabViewItem) const noexcept;

        void _HandleClosePaneRequested(std::shared_ptr<Pane> pane);
        bool _ShouldWarnOnClose() const;
        bool _ShouldWarnOnCloseTab(const winrt::com_ptr<Tab>& tab) const;
        safe_void_coroutine _SetFocusedTab(const winrt::TerminalApp::Tab tab);
        safe_void_coroutine _CloseFocusedPane();
        safe_void_coroutine _ClosePanes(weak_ref<Tab> weakTab, std::vector<uint32_t> paneIds);
        void _CloseRemainingPanes(weak_ref<Tab> weakTab, std::vector<uint32_t> paneIds);
        winrt::Windows::Foundation::IAsyncOperation<bool> _PaneConfirmCloseReadOnly(std::shared_ptr<Pane> pane);
        void _AddPreviouslyClosedPaneOrTab(std::vector<Microsoft::Terminal::Settings::Model::ActionAndArgs>&& args);

        void _Scroll(ScrollDirection scrollDirection, const Windows::Foundation::IReference<uint32_t>& rowsToScroll);

        void _SplitPane(const winrt::com_ptr<Tab>& tab,
                        const Microsoft::Terminal::Settings::Model::SplitDirection splitType,
                        const float splitSize,
                        std::shared_ptr<Pane> newPane);
        bool _ResizePane(const Microsoft::Terminal::Settings::Model::ResizeDirection& direction);
        void _ToggleSplitOrientation();

        void _ScrollPage(ScrollDirection scrollDirection);
        void _ScrollToBufferEdge(ScrollDirection scrollDirection);
        void _SetAcceleratorForMenuItem(Windows::UI::Xaml::Controls::MenuFlyoutItem& menuItem, const winrt::Microsoft::Terminal::Control::KeyChord& keyChord);

        safe_void_coroutine _PasteFromClipboardHandler(const IInspectable sender,
                                                       const Microsoft::Terminal::Control::PasteFromClipboardEventArgs eventArgs);

        safe_void_coroutine _OpenHyperlinkHandler(const IInspectable sender, const Microsoft::Terminal::Control::OpenHyperlinkEventArgs eventArgs);
        static bool _IsUriSupported(const winrt::Windows::Foundation::Uri& parsedUri);
        bool _IsUriConsideredSomewhatSafe(const winrt::Windows::Foundation::Uri& parsedUri) const;

        void _ShowCouldNotOpenDialog(winrt::hstring reason, winrt::hstring uri);
        bool _CopyText(bool dismissSelection, bool singleLine, bool withControlSequences, Microsoft::Terminal::Control::CopyFormat formats);

        safe_void_coroutine _SetTaskbarProgressHandler(const IInspectable sender, const IInspectable eventArgs);

        void _copyToClipboard(IInspectable, Microsoft::Terminal::Control::WriteToClipboardEventArgs args) const;
        void _PasteText();

        safe_void_coroutine _ControlNoticeRaisedHandler(const IInspectable sender, const Microsoft::Terminal::Control::NoticeEventArgs eventArgs);
        void _ShowControlNoticeDialog(const winrt::hstring& title, const winrt::hstring& message);

        safe_void_coroutine _LaunchSettings(const Microsoft::Terminal::Settings::Model::SettingsTarget target);

        void _TabDragStarted(const IInspectable& sender, const IInspectable& eventArgs);
        void _TabDragCompleted(const IInspectable& sender, const IInspectable& eventArgs);

        // BODGY: WinUI's TabView has a broken close event handler:
        // If the close button is disabled, middle-clicking the tab raises no close
        // event. Because that's dumb, we implement our own middle-click handling.
        // `_tabItemMiddleClickHookEnabled` is true whenever the close button is hidden,
        // and that enables all of the rest of this machinery (and this workaround).
        // Agentmaster: it is ALSO gated off when AppSettings.closeTabOnMiddleClick is false.
        bool _tabItemMiddleClickHookEnabled = false;
        // Agentmaster: set by _OnTabPointerPressed on a middle-button press over a tab, consumed
        // (one-shot) by _OnTabCloseRequested. WinUI closes a *visible*-X tab natively on middle
        // click and gives us no way there to tell it from an X-button click — so we remember that
        // the in-flight close came from the middle button and can suppress it when the user turned
        // "Close tab with middle-mouse click" off. Cleared on any non-middle press.
        bool _middleClickClosePending = false;
        bool _tabItemMiddleClickExited = false;
        PointerEntered_revoker _tabItemMiddleClickPointerEntered;
        PointerExited_revoker _tabItemMiddleClickPointerExited;
        PointerCaptureLost_revoker _tabItemMiddleClickPointerCaptureLost;
        void _OnTabPointerPressed(const IInspectable& sender, const Windows::UI::Xaml::Input::PointerRoutedEventArgs& eventArgs);
        // Agentmaster (TAB-K4): arm the one-shot handler that keeps a Shift+Click press's release from selecting its tab
        // (see _tabShiftActivatePress). routeChild = the pressed tab's template root; pointerId = the pressing pointer.
        // Returns false (nothing armed — the caller arms the selection veto) for a null routeChild or a failed
        // registration. Never throws (a failure is logged, Rule #18).
        bool _ArmTabShiftActivateRelease(const winrt::Windows::UI::Xaml::UIElement& routeChild, uint32_t pointerId) noexcept;
        safe_void_coroutine _OnTabPointerReleasedCloseTab(IInspectable sender);

        void _OnTabSelectionChanged(const IInspectable& sender, const Windows::UI::Xaml::Controls::SelectionChangedEventArgs& eventArgs);
        void _OnTabItemsChanged(const IInspectable& sender, const Windows::Foundation::Collections::IVectorChangedEventArgs& eventArgs);
        void _OnTabCloseRequested(const IInspectable& sender, const Microsoft::UI::Xaml::Controls::TabViewTabCloseRequestedEventArgs& eventArgs);
        void _OnFirstLayout(const IInspectable& sender, const IInspectable& eventArgs);

        // Agentmaster: the tab-strip Home button. _UpdateManagerNavButtons recomputes it: shown once the page
        // exists, painted as the active tab while the page is up, and its face — Home, or on the page the
        // jump-back arrow to the selected session's tab (_ManagerJumpBackSessionId picks that session,
        // _ApplyManagerHomeButtonFace writes the glyph / tooltip / accessible name). Its click opens the page
        // or jumps back, by the face it shows; hovering it re-runs the update so the tooltip names the
        // session as it is called right now. _EnsureTabStripScrollViewer binds (lazily) to the TabView's
        // internal horizontal scroller that the strip reveal + the drag gesture drive. (All defined in
        // TerminalPage.AgentEngine.cpp.)
        void _OnManagerHomeButtonClick(const IInspectable& sender, const Windows::UI::Xaml::RoutedEventArgs& args);
        void _OnManagerHomeButtonPointerEntered(const IInspectable& sender, const Windows::UI::Xaml::Input::PointerRoutedEventArgs& args);
        void _EnsureTabStripScrollViewer();
        void _UpdateManagerNavButtons();
        std::wstring _ManagerSelectedSessionId() const; // the Manager lens's currently-selected managed session (empty if none / an external is selected)
        std::wstring _ManagerJumpBackSessionId() const; // the session the Home button's jump-back face returns to (empty: no jump back now)
        void _ApplyManagerHomeButtonFace(const std::wstring& backSessionId);

        void _UpdatedSelectedTab(const winrt::TerminalApp::Tab& tab);
        void _UpdateBackground(const winrt::Microsoft::Terminal::Settings::Model::Profile& profile);

        void _OnDispatchCommandRequested(const IInspectable& sender, const Microsoft::Terminal::Settings::Model::Command& command);
        void _OnCommandLineExecutionRequested(const IInspectable& sender, const winrt::hstring& commandLine);
        void _OnSwitchToTabRequested(const IInspectable& sender, const winrt::TerminalApp::Tab& tab);

        void _Find(const Tab& tab);

        winrt::Microsoft::Terminal::Control::TermControl _CreateNewControlAndContent(const winrt::Microsoft::Terminal::Settings::TerminalSettingsCreateResult& settings,
                                                                                     const winrt::Microsoft::Terminal::TerminalConnection::ITerminalConnection& connection);
        winrt::Microsoft::Terminal::Control::TermControl _SetupControl(const winrt::Microsoft::Terminal::Control::TermControl& term);
        winrt::Microsoft::Terminal::Control::TermControl _AttachControlToContent(const uint64_t& contentGuid);

        TerminalApp::IPaneContent _makeSettingsContent();
        std::shared_ptr<Pane> _MakeTerminalPane(const Microsoft::Terminal::Settings::Model::NewTerminalArgs& newTerminalArgs = nullptr,
                                                const winrt::TerminalApp::Tab& sourceTab = nullptr,
                                                winrt::Microsoft::Terminal::TerminalConnection::ITerminalConnection existingConnection = nullptr);
        std::shared_ptr<Pane> _MakePane(const Microsoft::Terminal::Settings::Model::INewContentArgs& newContentArgs = nullptr,
                                        const winrt::TerminalApp::Tab& sourceTab = nullptr,
                                        winrt::Microsoft::Terminal::TerminalConnection::ITerminalConnection existingConnection = nullptr);

        void _RefreshUIForSettingsReload();

        void _SetNewTabButtonColor(til::color color, til::color accentColor);
        void _ClearNewTabButtonColor();

        safe_void_coroutine _CompleteInitialization();

        void _FocusActiveControl(IInspectable sender, IInspectable eventArgs);

        void _UnZoomIfNeeded();

        static int _ComputeScrollDelta(ScrollDirection scrollDirection, const uint32_t rowsToScroll);
        static uint32_t _ReadSystemRowsToScroll();

        void _UpdateMRUTab(const winrt::TerminalApp::Tab& tab);

        void _TryMoveTab(const uint32_t currentTabIndex, const int32_t suggestedNewTabIndex);

        void _PreviewAction(const Microsoft::Terminal::Settings::Model::ActionAndArgs& args);
        void _PreviewActionHandler(const IInspectable& sender, const Microsoft::Terminal::Settings::Model::Command& args);
        void _EndPreview();
        void _RunRestorePreviews();
        void _PreviewColorScheme(const Microsoft::Terminal::Settings::Model::SetColorSchemeArgs& args);
        void _PreviewAdjustOpacity(const Microsoft::Terminal::Settings::Model::AdjustOpacityArgs& args);
        void _PreviewSendInput(const Microsoft::Terminal::Settings::Model::SendInputArgs& args);

        winrt::Microsoft::Terminal::Settings::Model::ActionAndArgs _lastPreviewedAction{ nullptr };
        std::vector<std::function<void()>> _restorePreviewFuncs{};

        HRESULT _OnNewConnection(const winrt::Microsoft::Terminal::TerminalConnection::ConptyConnection& connection);
        void _HandleToggleInboundPty(const IInspectable& sender, const Microsoft::Terminal::Settings::Model::ActionEventArgs& args);

        void _WindowRenamerActionClick(const IInspectable& sender, const IInspectable& eventArgs);
        void _RequestWindowRename(const winrt::hstring& newName);
        void _WindowRenamerKeyDown(const IInspectable& sender, const winrt::Windows::UI::Xaml::Input::KeyRoutedEventArgs& e);
        void _WindowRenamerKeyUp(const IInspectable& sender, const winrt::Windows::UI::Xaml::Input::KeyRoutedEventArgs& e);

        void _UpdateTeachingTipTheme(winrt::Windows::UI::Xaml::FrameworkElement element);

        winrt::Microsoft::Terminal::Settings::Model::Profile GetClosestProfileForDuplicationOfProfile(const winrt::Microsoft::Terminal::Settings::Model::Profile& profile) const noexcept;

        bool _maybeElevate(const winrt::Microsoft::Terminal::Settings::Model::NewTerminalArgs& newTerminalArgs,
                           const winrt::Microsoft::Terminal::Settings::TerminalSettingsCreateResult& controlSettings,
                           const winrt::Microsoft::Terminal::Settings::Model::Profile& profile);
        void _OpenElevatedWT(winrt::Microsoft::Terminal::Settings::Model::NewTerminalArgs newTerminalArgs);

        safe_void_coroutine _ConnectionStateChangedHandler(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::Foundation::IInspectable& args);
        void _CloseOnExitInfoDismissHandler(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::Foundation::IInspectable& args) const;
        void _KeyboardServiceWarningInfoDismissHandler(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::Foundation::IInspectable& args) const;
        static bool _IsMessageDismissed(const winrt::Microsoft::Terminal::Settings::Model::InfoBarMessage& message);
        static void _DismissMessage(const winrt::Microsoft::Terminal::Settings::Model::InfoBarMessage& message);

        void _updateThemeColors();
        void _updateAllTabCloseButtons();
        void _updatePaneResources(const winrt::Windows::UI::Xaml::ElementTheme& requestedTheme);

        // Agentmaster: staggered per-tab theme apply — _updateThemeColors snapshots the per-tab
        // ThemeColor arguments into one batch and _ApplyTabThemeColorsChunk applies it a chunk per
        // Low-priority dispatcher hop (first chunk inline), so a big strip's REAL theme change
        // (~0.5s/tab of dictionary rewrite + visual-state flips at fleet scale) degrades to a brief
        // visual trickle instead of one pump-blocking grind. _themeApplyGeneration supersedes an
        // in-flight trickle when a newer pass starts.
        struct ThemeColorApplyBatch
        {
            std::vector<winrt::TerminalApp::Tab> tabs;
            winrt::Microsoft::Terminal::Settings::Model::ThemeColor tabBackground{ nullptr };
            winrt::Microsoft::Terminal::Settings::Model::ThemeColor tabUnfocusedBackground{ nullptr };
            til::color tabRowColor{};
            size_t next{ 0 };
        };
        uint64_t _themeApplyGeneration{ 0 };
        void _ApplyTabThemeColorsChunk(const std::shared_ptr<ThemeColorApplyBatch>& batch, uint64_t generation);

        safe_void_coroutine _ControlCompletionsChangedHandler(const winrt::Windows::Foundation::IInspectable sender, const winrt::Microsoft::Terminal::Control::CompletionsChangedEventArgs args);

        void _OpenSuggestions(const Microsoft::Terminal::Control::TermControl& sender, Windows::Foundation::Collections::IVector<winrt::Microsoft::Terminal::Settings::Model::Command> commandsCollection, winrt::TerminalApp::SuggestionsMode mode, winrt::hstring filterText);

        void _ShowWindowChangedHandler(const IInspectable sender, const winrt::Microsoft::Terminal::Control::ShowWindowArgs args);
        Windows::Foundation::IAsyncAction _SearchMissingCommandHandler(const IInspectable sender, const winrt::Microsoft::Terminal::Control::SearchMissingCommandEventArgs args);
        static Windows::Foundation::IAsyncOperation<Windows::Foundation::Collections::IVectorView<winrt::Microsoft::Management::Deployment::MatchResult>> _FindPackageAsync(hstring query);

        void _WindowSizeChanged(const IInspectable sender, const winrt::Microsoft::Terminal::Control::WindowSizeChangedEventArgs args);
        void _windowPropertyChanged(const IInspectable& sender, const winrt::Windows::UI::Xaml::Data::PropertyChangedEventArgs& args);

        void _onTabDragStarting(const winrt::Microsoft::UI::Xaml::Controls::TabView& sender, const winrt::Microsoft::UI::Xaml::Controls::TabViewTabDragStartingEventArgs& e);
        void _onTabStripDragOver(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::UI::Xaml::DragEventArgs& e);
        void _onTabStripDrop(winrt::Windows::Foundation::IInspectable sender, winrt::Windows::UI::Xaml::DragEventArgs e);
        void _onTabDroppedOutside(winrt::Windows::Foundation::IInspectable sender, winrt::Microsoft::UI::Xaml::Controls::TabViewTabDroppedOutsideEventArgs e);

        void _DetachPaneFromWindow(std::shared_ptr<Pane> pane);
        void _DetachTabFromWindow(const winrt::com_ptr<Tab>& tabImpl);
        void _MoveContent(std::vector<winrt::Microsoft::Terminal::Settings::Model::ActionAndArgs>&& actions,
                          const winrt::hstring& windowName,
                          const uint32_t tabIndex,
                          const std::optional<winrt::Windows::Foundation::Point>& dragPoint = std::nullopt);
        void _sendDraggedTabToWindow(const winrt::hstring& windowId, const uint32_t tabIndex, std::optional<winrt::Windows::Foundation::Point> dragPoint);

        void _PopulateContextMenu(const Microsoft::Terminal::Control::TermControl& control, const Microsoft::UI::Xaml::Controls::CommandBarFlyout& sender, const bool withSelection);
        void _PopulateQuickFixMenu(const Microsoft::Terminal::Control::TermControl& control, const Windows::UI::Xaml::Controls::MenuFlyout& sender);
        winrt::Windows::UI::Xaml::Controls::MenuFlyout _CreateRunAsAdminFlyout(int profileIndex);

        winrt::Microsoft::Terminal::Control::TermControl _senderOrActiveControl(const winrt::Windows::Foundation::IInspectable& sender);
        winrt::com_ptr<Tab> _senderOrFocusedTab(const IInspectable& sender);

        void _activePaneChanged(winrt::TerminalApp::Tab tab, Windows::Foundation::IInspectable args);
        safe_void_coroutine _doHandleSuggestions(Microsoft::Terminal::Settings::Model::SuggestionsArgs realArgs);

        void _SendDesktopNotification(const winrt::hstring& tabTitle, const winrt::hstring& body, const winrt::com_ptr<Tab>& tab, const winrt::TerminalApp::IPaneContent& content);

#pragma region ActionHandlers
        // These are all defined in AppActionHandlers.cpp
#define ON_ALL_ACTIONS(action) DECLARE_ACTION_HANDLER(action);
        ALL_SHORTCUT_ACTIONS
        INTERNAL_SHORTCUT_ACTIONS
#undef ON_ALL_ACTIONS
#pragma endregion

        friend class TerminalAppLocalTests::TabTests;
        friend class TerminalAppLocalTests::SettingsTests;
    };
}

namespace winrt::TerminalApp::factory_implementation
{
    BASIC_FACTORY(TerminalPage);
}
