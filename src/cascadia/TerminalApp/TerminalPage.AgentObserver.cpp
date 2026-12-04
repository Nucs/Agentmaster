// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// ======================================================================================
// Agentmaster TerminalPage implementation (7 partial files)
// The TerminalPage-side Agentmaster glue -- engine wiring + session lifecycle + observer +
// window-record + the Sessions browser -- connecting the Manager engine to WT's TerminalPage.
// Same class (TerminalPage, declared in TerminalPage.h), split across same-class partial TUs (the
// upstream TabManagement.cpp pattern) so TerminalPage.cpp stays close to upstream.
//
// Partial files in this group (★ marks THIS file):
//   TerminalPage.AgentEngine.cpp               - ~TerminalPage, _InitAgentmasterEngine (consume the process-wide SharedEngine), the Agent Manager page (+ its Home button), _WireAgentManagerContent
//   TerminalPage.AgentSessions.cpp             - spawn/launch/restore/close/adopt for Claude + Codex; tab-title sync; smart naming + per-dir tab color
// ★ TerminalPage.AgentObserver.cpp             - the per-tab overlay/badge bind/reconcile/liveness (incl. managed-Codex) + the Fleet Observer UI lane (_ObserverProbe)
//   TerminalPage.AgentWindowRecord.cpp         - M10 per-window record capture/flush/restore + reopen saved windows (Claude + Codex tab refs)
//   TerminalPage.AgentSessionsPage.cpp         - the Sessions browser (SESSIONS.md): shell + list (search / _RenderSessionsTable / detail + off-thread summary)
//   TerminalPage.AgentSessionsPageActions.cpp  - the Sessions browser row actions: resume/fork, selection nav, hide/unhide/reset, favorite, rename, row filter, overlay registry
//   TerminalPage.AgentSessionsPage.Internal.h  - the Sessions-browser Sess* file-local helpers shared by the two SessionsPage TUs above (anonymous namespace)
// ======================================================================================
//
// Agentmaster — the Fleet Observer's UI lane + bind machinery on this window
// (OBSERVER.md §10/§11d; TAB_OVERLAY.md): publish this window's tab roster, bind
// unbound tabs via the correlation table (_BindClaudeSessionToTab — the shared tail
// of hook adoption AND observer discovery), the per-tab link-badge / observe-badge
// overlays, the scanner-ticked liveness sweep + bind reconcile, and the Explorer
// Tree's force-refresh.
//
// This file implements TerminalPage methods (same class, separate TU — the
// TabManagement.cpp pattern) so the Agentmaster additions live in responsibility-
// grouped files and TerminalPage.cpp stays close to upstream (cheap rebases).

#include "pch.h"
#include "TerminalPage.h"

#include "../../types/inc/utils.hpp" // GuidToPlainString (WT_SESSION keys)

#include "AgentAutomation.h" // AgentStateWord — the tab item's accessible state word (_SetTabAgentDot, E2E_TESTING.md §6.3)
#include "AgentCatchLog.h" // AgentLogCaughtException — full-detail swallowed-exception forensics (type/hr/msg + throw stacks)
#include "AgentClaudeTabIndex.h" // AgentClaudeTabIndex — tab -> bound session from ONE pass over _claudeTabs (the observer lane's two passes, UI_THREAD.md §19)
#include "AgentManagerContent.h" // push the External census / RefreshNow
#include "AgentMenuMirror.h" // AgentMirrorMenu / AgentInvokeMenuItem — the notification card's copy of the tab menu, its picks run through the tab's own lines (NOTIFICATIONS.md §11.5)
#include "AgentPanelFocus.h" // Agentmaster (TCM-K2): who holds the keyboard while the Tags panel is up, and where it goes when the panel closes
#include "AgentStatusColors.h" // AgentStatusColorFor — the shared state->color palette (tab dot); TagColorFor (bookmark tags)
#include "AgentTipHelpers.h" // AgentSetTip — the islands-safe hover tooltips on the Tags panel's controls (AgentSetTip with kTagPanelTipDelay; AgentCloseTipsIn ends them when the panel closes)
#include "AgentTabOverlay.h" // build + own the per-tab overlays (complete com_ptr type)
#include "Tab.h" // get_self<Tab> -> CurrentEffectiveTabBackground (pending-dots contrast)
#include "TabHeaderControl.h" // get_self<TabHeaderControl> -> ReserveTitleLines (consistent multi-line tab-row height)
#include "AgentMaster/ClaudeSpawn.h" // AppendStateLog; ResolvePendingPasteRefs (the paste-cache adapter)
#include "AgentMaster/Engine.h" // ActivateSessionInOtherWindows — a toast click's cross-window jump (System notifications)
#include "AgentMaster/PendingInput.h" // PickCurrentPromptText + the DRAFT SWAP ladder (DecideDraftClear / BuildInputKill / BuildInputYank / BuildBackspaces) — PENDING_INPUT.md §9
#include "AgentMaster/PendingPaste.h" // FindPasteMarkers — the cheap pure pre-check before the off-thread resolve (PENDING_INPUT.md §2b)
#include "AgentToastActivator.h" // ToastActivator::IsRegistered — is the COM activator live (wire the in-process click fallback only if not)?
#include "AgentMaster/FleetDb.h" // PersistFleetNow — the bind tail's, the liveness archive's and the draft belt's critical commits (SESSIONS_STORE.md §4.4)
#include "AgentMaster/Persistence.h" // DeriveSessionTitle
#include "AgentMaster/ProcessInspect.h" // ResolveClaudeTranscriptPath + AnalyzeSessionTranscript (prompt-nav)
#include "AgentMaster/ProcessObserver.h" // roster publish + Correlation/Activity/External tables
#include "AgentMaster/ProfileBootstrap.h" // Profiles:: profile-aware state paths (engine)
#include "AgentMaster/Scheduler.h" // GlobalPaused — seed a new tab badge with the process-wide pause state (_AttachClaudeOverlay, DELIVERY.md §17.3)
#include "AgentMaster/SessionRegistry.h"
#include "AgentMaster/ConnectionLostRestart.h" // ErrorToastTypeKey, SharedErrorToastThrottle — one Error toast per error type per 5 minutes (2026-11-25)
#include "AgentMaster/SessionScanner.h" // PresenceIsWorking + the toast HOLD gates (ShouldHoldCompletionToast / DecideHeldToast / ShouldSuppressDuplicateToast) — System notifications
#include "AgentMaster/SessionStore.h" // IsSessionFavorite (the FAVORITE crown on a managed tab's status dot)
#include "AgentMaster/SidePanelPins.h" // SidePanelPinAfterRehome / IsSidePanelPinStamp — a pinned side panel card stays pinned when its tab switches conversation (SIDE_PANEL.md §2j)
#include "AgentMaster/SummaryConversation.h" // BuildSummaryConversation / SummarySeparatorLabel — the rich card's Messages = the whole conversation, numbered like the summary panel's
#include "AgentMaster/TranscriptTurns.h" // CollectConversationUpstream / RecordedPredecessorFn — the earlier sessions of that conversation
#include "AgentMaster/TabDragMath.h" // DecideTabStripRevealOffset — the tab-strip reveal decision (_AdjustStripToRevealItem)
#include "AgentMaster/TaskbarThumbnail.h" // FrameColor — the taskbar preview frame's alpha floor (NOTIFICATIONS.md section 9)
#include "AgentMaster/TranscriptStore.h" // Agentmaster (tab color modes): LoadOrRefreshSessionIndex + InferWorkingDirectory (the inferred-workdir scan)
#include <winrt/Windows.UI.Xaml.Shapes.h> // Agentmaster (tab tooltip): the header state-dot Ellipse in the summary card

#include <mmsystem.h> // PlaySoundW — the prompt-nav boundary sound (alt+up/down at the ends); the card notification's sound (NOTIFICATIONS.md §11)
#pragma comment(lib, "winmm.lib")
#include <condition_variable> // Agentmaster (NOTIFICATIONS.md §11): the composed notification's wait for its AI summary
#include <mutex>
#include <shellapi.h> // SHQueryUserNotificationState — a full-screen app or a presentation keeps the card away (NOTIFICATIONS.md §11)
#include <ShellScalingApi.h> // GetDpiForMonitor — the notification picture is drawn for the main screen's scale
#pragma comment(lib, "Shcore.lib")
#pragma comment(lib, "shell32.lib")
#include "AgentMaster/NotificationCard.h" // ParseNotificationStyle / DecideNotificationRoute / ToastLaunchToShowCard / the card's words (NOTIFICATIONS.md §11)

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

namespace winrt
{
    namespace MUX = Microsoft::UI::Xaml;
    namespace WUX = Windows::UI::Xaml;
    using IInspectable = Windows::Foundation::IInspectable;
    using VirtualKeyModifiers = Windows::System::VirtualKeyModifiers;
}

// Agentmaster (tab tooltip): file-local string formatting for _UpdateTabAgentToolTip. The page builds
// the tooltip STRINGS (it owns the SessionInfo + the registry); the Tab renders them (Tab::SetAgentToolTip).
// These mirror the equivalents in AgentManagerContent / AgentTabOverlay (FormatSpan / StateLabel /
// ModeLabel), kept TU-local rather than shared — those are file-statics there too.
namespace
{
    // unix-ms "now" (the registry's clock).
    int64_t TtNowMs()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }

    // A compact span like AgentManagerContent::FormatSpan — months/days/hours/mins, seconds only when
    // under an hour. Always emits at least the floor unit ("0m" / "0s"). Uses "mo" for month (not the
    // adornment's position-dependent "m") so a tooltip is self-explanatory.
    std::wstring TtSpan(int64_t ms, bool allowSeconds)
    {
        if (ms < 0)
        {
            ms = 0;
        }
        int64_t t = ms / 1000;
        const int64_t months = t / (30LL * 24 * 3600);
        t %= (30LL * 24 * 3600);
        const int64_t days = t / (24 * 3600);
        t %= (24 * 3600);
        const int64_t hours = t / 3600;
        t %= 3600;
        const int64_t mins = t / 60;
        const int64_t secs = t % 60;
        const bool showSeconds = allowSeconds && months == 0 && days == 0 && hours == 0;
        std::wstring out;
        const auto add = [&out](int64_t v, const wchar_t* unit) {
            if (v != 0)
            {
                out += std::to_wstring(v);
                out += unit;
            }
        };
        add(months, L"mo");
        add(days, L"d");
        add(hours, L"h");
        add(mins, L"m");
        if (showSeconds)
        {
            add(secs, L"s");
        }
        if (out.empty())
        {
            out = showSeconds ? L"0s" : L"0m";
        }
        return out;
    }

    const wchar_t* TtStateLabel(::Agentmaster::SessionState s)
    {
        using ::Agentmaster::SessionState;
        switch (s)
        {
        case SessionState::Running:
            return L"running";
        case SessionState::WaitingForInput:
            return L"waiting for you";
        case SessionState::NeedsApproval:
            return L"needs approval";
        case SessionState::Error:
            return L"error";
        case SessionState::Done:
            return L"done";
        case SessionState::Idle:
        default:
            return L"idle";
        }
    }

    // Join non-empty parts with sep.
    std::wstring TtJoin(const std::vector<std::wstring>& parts, const wchar_t* sep)
    {
        std::wstring out;
        for (const auto& p : parts)
        {
            if (p.empty())
            {
                continue;
            }
            if (!out.empty())
            {
                out += sep;
            }
            out += p;
        }
        return out;
    }

    // True when the live --permission-mode is the auto-approving bypass mode (worth flagging: this tab
    // is running unsupervised). Case-insensitive contains "bypass".
    bool TtPermIsBypass(const std::wstring& mode)
    {
        std::wstring m = mode;
        for (auto& c : m)
        {
            if (c >= L'A' && c <= L'Z')
            {
                c = static_cast<wchar_t>(c - L'A' + L'a');
            }
        }
        return m.find(L"bypass") != std::wstring::npos;
    }

    // ---- Agentmaster (tab tooltip): the rich, summary-style hover card -------------------------------
    // The tab tooltip is no longer a flat run of text: it is a dark, rounded card (the AgentTabOverlay
    // summary-panel chrome) hosting a header (state dot + title on the left, folder/branch on the right),
    // a state line, a dim kind/model/effort/perm line, then the session-end.js Summary box (NUMBERED
    // messages + files), all in Cascadia Mono. These free helpers build the XAML; the page
    // (_UpdateTabAgentToolTip) feeds them SessionInfo + the cached Summary text and hands the result to
    // Tab::SetAgentToolTip. (No jump buttons / autorunner / queue: a tooltip is read-only.)
    SolidColorBrush TtFill(uint8_t a, uint8_t r, uint8_t g, uint8_t b)
    {
        return SolidColorBrush{ winrt::Windows::UI::ColorHelper::FromArgb(a, r, g, b) };
    }

    // Agentmaster (the rich card's whole conversation): the recorded-predecessor lookup the conversation chain
    // follows (TranscriptTurns.h RecordedPredecessorFn) — the /clear predecessor or /handover origin Agentmaster
    // stored on a session's record (SessionInfo::continuedFromId / continuedVia). The twin of the summary panel's
    // MakeRecordedPredecessorLookup (AgentTabOverlay.Internal.h, an anonymous namespace of the overlay's own TUs):
    // the card must walk exactly the chain the panel walks, or the two would number one conversation differently —
    // keep the two in step. Holds the registry BY shared_ptr, so the lookup stays valid on the background thread
    // the walk runs on (SessionRegistry::Get is thread-safe).
    //   registry — the process-wide session registry; null reads as "nothing recorded" for every session.
    // Returns the lookup: nullopt for an unknown session or one with no recorded link. The lookup never throws
    // beyond std::bad_alloc (Get copies one record under its lock); the walk contains and logs even that.
    ::Agentmaster::RecordedPredecessorFn TtRecordedPredecessorLookup(std::shared_ptr<::Agentmaster::SessionRegistry> registry)
    {
        return [registry = std::move(registry)](const std::wstring& sessionId) -> std::optional<::Agentmaster::RecordedPredecessor> {
            if (!registry)
            {
                return std::nullopt;
            }
            const auto s = registry->Get(sessionId);
            if (!s || s->continuedFromId.empty())
            {
                return std::nullopt;
            }
            return ::Agentmaster::RecordedPredecessor{ s->continuedFromId, s->continuedVia };
        };
    }

    // Agentmaster (the rich card's whole conversation): the title an EARLIER session of the chain is named by —
    // Agentmaster's own title when the registry knows the session (Rule #11's ONE title), else the durable
    // per-session title store, else "" (BuildSummaryConversation then uses the transcript's own title). The
    // twin of the summary panel's SummarySessionTitleOf (AgentTabOverlay.Internal.h) — keep the two in step.
    // The card shows no title on its separators (it has no hover text); the rows carry it for parity with the
    // panel's. Safe off the UI thread (thread-safe registry; a file read).
    //   registry  — the session registry (may be null).
    //   sessionId — the earlier session.
    // Returns the title, or "". Never throws beyond std::bad_alloc.
    std::wstring TtSessionTitleOf(const std::shared_ptr<::Agentmaster::SessionRegistry>& registry, const std::wstring& sessionId)
    {
        if (registry)
        {
            if (const auto s = registry->Get(sessionId); s && !s->title.empty())
            {
                return s->title;
            }
        }
        return ::Agentmaster::GetStoredSessionTitle(sessionId);
    }

    // Agentmaster (the rich card's whole conversation): one LABELED RULE of the card's body — drawn the way the
    // summary panel draws its marks inside the Messages list: [a 10-px dash][the label][a dash to the edge], 1-px
    // rules in the section rules' color, the label dim (a marker, not content). Two lines of the body take it:
    //   * a SESSION SEPARATOR, `kSummarySessionSepMark + <label>` — where an earlier session of the conversation
    //     ends (the label already formatted: "358db618", or "fork 358db618" above a fork — SummarySeparatorLabel;
    //     the panel's twin is AgentTabOverlay::_MakeSessionSeparator);
    //   * a COMPACTION LINE, `kSummaryCompactionMark + <label>` — where a /compact cut the conversation
    //     ("compacted · auto · 923k→27k": SummaryCompactionLabel; the panel's twin is MakeSummaryCompactionLine).
    // Inert, unlike the panel's: no button, no hover text — the card holds nothing that takes a click (the ToolTip
    // only reads the wheel). Both labels are short by construction (an id's 8 characters; a merged compaction line
    // spells out at most kSummaryCompactionsListed compactions' numbers) — the label sits in an Auto column, which
    // measures it whole, so a label wider than the card would be clipped at its edge, never wrapped or trimmed.
    //   label — the text after the line's mark.
    // Returns the element. Throws what a XAML constructor throws (the card build's callers contain it).
    winrt::Windows::UI::Xaml::UIElement TtBuildLabeledRule(const std::wstring& label)
    {
        using namespace winrt::Windows::UI::Xaml;
        using namespace winrt::Windows::UI::Xaml::Controls;
        Grid g;
        g.Margin(ThicknessHelper::FromLengths(0, 4, 0, 4)); // the section rules' breathing room
        ColumnDefinition lead;
        lead.Width(GridLengthHelper::FromPixels(10));
        ColumnDefinition labelColumn;
        labelColumn.Width(GridLengthHelper::FromValueAndType(0, GridUnitType::Auto));
        ColumnDefinition rest;
        rest.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
        g.ColumnDefinitions().Append(lead);
        g.ColumnDefinitions().Append(labelColumn);
        g.ColumnDefinitions().Append(rest);
        for (const int column : { 0, 2 })
        {
            Border dash;
            dash.Height(1);
            dash.VerticalAlignment(VerticalAlignment::Center);
            dash.Background(TtFill(0x40, 0xFF, 0xFF, 0xFF)); // the section rules' color
            Grid::SetColumn(dash, column);
            g.Children().Append(dash);
        }
        TextBlock text;
        text.FontFamily(Media::FontFamily{ L"Cascadia Mono" });
        text.FontSize(10);
        text.Foreground(TtFill(0xFF, 0x9E, 0x9E, 0x9E)); // dim: a marker, not content
        text.Margin(ThicknessHelper::FromLengths(4, 0, 4, 0));
        text.VerticalAlignment(VerticalAlignment::Center);
        text.Text(winrt::hstring{ label });
        Grid::SetColumn(text, 1);
        g.Children().Append(text);
        return g;
    }

    // Render a Summary-box TEXT (RenderSessionSummaryBox output: a lone kSummarySepMark line = a section
    // divider, " N. " = a numbered user message, "* " = a file row, a `kSummarySessionSepMark + <label>` line =
    // where an earlier session of the conversation ends, a `kSummaryCompactionMark + <label>` line = where a
    // /compact cut it) into the tooltip BODY: a vertical StackPanel of monospace (Cascadia Mono) TextBlocks, each
    // section sentinel a full-width hairline rule and each session separator or compaction line a labeled rule (the
    // AgentTabOverlay::_SetSummaryContent display look, minus the jump buttons and the separators' click).
    // Contiguous plain lines coalesce into one wrapping TextBlock — except the "* " items of a LIST section (Skills
    // Loaded, Files Created / Edited / Read: SummaryLineIsListHeader, the panel's own rule), which coalesce into a
    // NoWrap TextBlock whose every line is cut with "…" at the card's edge: ONE LINE PER ITEM (the owner's pick of
    // 2026-11-20 — a long path wrapped over two or three lines and the lists ate the card's height). The whole path
    // stays in the summary panel and in Copy ▸ Summary.
    //   text — the box text (the cached Summary body, line-truncated by TtBuildTooltipCard).
    // Returns the body panel. Throws what a XAML constructor throws (the card build's callers contain it).
    winrt::Windows::UI::Xaml::Controls::StackPanel TtBuildSummaryBody(const std::wstring& text)
    {
        using namespace winrt::Windows::UI::Xaml;
        using namespace winrt::Windows::UI::Xaml::Controls;
        StackPanel stack;
        stack.Orientation(Orientation::Vertical);
        std::wstring seg;
        // A run has ONE line mode (the summary panel's recipe): false = the classic WRAPPING run (headers, Tasks,
        // Recap, prompts); true = a LIST run, the "* " items of a list section, drawn NoWrap with each line trimmed.
        // The measure keeps that safe: the body's StackPanels pass their finite width down (the card's MaxWidth
        // bounds it), so a NoWrap line's desired width is capped there and arrange trims it with the ellipsis —
        // it never widens the card past what a wrapping line already reaches.
        bool segNoWrap = false;
        const auto flush = [&]() {
            if (seg.empty())
            {
                return;
            }
            TextBlock tb;
            tb.FontFamily(Media::FontFamily{ L"Cascadia Mono" });
            tb.FontSize(11);
            if (segNoWrap)
            {
                tb.TextWrapping(TextWrapping::NoWrap);
                tb.TextTrimming(TextTrimming::CharacterEllipsis); // per line: each item ends in "…" where the card ends
            }
            else
            {
                tb.TextWrapping(TextWrapping::Wrap);
            }
            tb.Foreground(TtFill(0xFF, 0xDC, 0xDC, 0xDC));
            tb.Text(winrt::hstring{ seg });
            stack.Children().Append(tb);
            seg.clear();
            segNoWrap = false;
        };
        // Append a line to the run being accumulated, closing the run first when the line's mode differs from the
        // run's (a list header — wrapping — is followed by its "* " items — NoWrap — so the two never share a block).
        const auto appendLine = [&](const std::wstring& lineStr, bool noWrap) {
            if (!seg.empty() && segNoWrap != noWrap)
            {
                flush();
            }
            if (!seg.empty())
            {
                seg += L'\n';
            }
            seg += lineStr;
            segNoWrap = noWrap;
        };
        // The section's FIRST line after each rule names its kind (the panel's rule): a bare "<Label>:" header
        // opens a list section, anything else a normal one — so a "* " bullet inside a wrapped prompt or the Recap
        // is never mistaken for a list item.
        bool sectionIsList = false;
        bool sectionKindPending = true; // the box's first section starts at the top, with no rule above it
        size_t i = 0;
        while (i <= text.size())
        {
            const size_t nl = text.find(L'\n', i);
            const size_t end = (nl == std::wstring::npos) ? text.size() : nl;
            const std::wstring lineStr = text.substr(i, end - i);
            const bool isRule = (lineStr.size() == 1 && lineStr[0] == ::Agentmaster::kSummarySepMark);
            if (!isRule && sectionKindPending)
            {
                sectionIsList = ::Agentmaster::SummaryLineIsListHeader(lineStr);
                sectionKindPending = false;
            }
            if (isRule)
            {
                flush();
                Border rule;
                rule.Height(1);
                rule.HorizontalAlignment(HorizontalAlignment::Stretch);
                rule.Background(TtFill(0x40, 0xFF, 0xFF, 0xFF));
                rule.Margin(ThicknessHelper::FromLengths(0, 4, 0, 4));
                stack.Children().Append(rule);
                sectionIsList = false; // a new section opens below this rule; its first line names its kind
                sectionKindPending = true;
            }
            else if (!lineStr.empty() && (lineStr[0] == ::Agentmaster::kSummarySessionSepMark || lineStr[0] == ::Agentmaster::kSummaryCompactionMark))
            {
                // Where an earlier session of the conversation ends, or where a /compact cut it: a labeled rule of
                // its own, never part of a text run (the mark would otherwise render as a box glyph inside the
                // message list).
                flush();
                stack.Children().Append(TtBuildLabeledRule(lineStr.substr(1)));
            }
            else
            {
                // A "* " item of a list section joins (or opens) a NoWrap run; every other line — the list header
                // itself included — joins the classic wrapping run.
                appendLine(lineStr, sectionIsList && lineStr.rfind(L"* ", 0) == 0);
            }
            if (nl == std::wstring::npos)
            {
                break;
            }
            i = nl + 1;
        }
        flush();
        return stack;
    }

    // The tab-tooltip card's SIZE budget.
    //
    // Width is a flat cap: the card is anchored under a tab and centered on it, so every extra pixel of
    // width spends half to each side. 660 = the historical 460 + 200 (100 per side) -- enough that a
    // real session title and a numbered prompt line stop wrapping so hard, without the card sprawling
    // across the strip.
    //
    // Height is a WINDOW FRACTION, because height is the dimension that actually stretches: the card
    // grows downward with the Summary body (a chatty session has dozens of numbered prompts + files),
    // and the old flat 360px body clip topped the whole card out near half the screen. The caller
    // measures the XAML island root -- the window client area, which IS the screen when maximized, the
    // normal case -- and passes kTtCardHeightFraction of it; the tooltip renders in the island's popup
    // root, so the window is the true bound regardless. A non-positive budget (root not laid out yet)
    // falls back to the historical fixed size, so an unmeasured build is never worse than before.
    constexpr double kTtCardMaxWidth = 660.0; // 460 + 200 (100 per side)
    // ⚠ The ToolTip that HOSTS the card is capped narrower than this budget. WinUI 2.8's ToolTip style
    // (microsoft-ui-xaml release/2.8, dev/CommonStyles/ToolTip_rs5_themeresources.xaml — the one the app's
    // XamlControlsResources Version2 loads on RS5+) sets MaxWidth = ToolTipMaxWidth = 320 and Padding 9,6,9,8 on
    // EVERY ToolTip (an implicit style), so until 2026-11-19 the card rendered ~300 px wide inside a 320 px ToolTip —
    // on a tab and on a side-panel card alike — whatever this budget said. Since then AgentSessionToolTipHost sets
    // its ToolTip's MaxWidth locally (a local value outranks the style setter) to kToolTipMaxWidth = 384, 20% over
    // the 320 (the owner's "make the tooltip width 20% wider"), and _PushSessionToolTipCard budgets a ToolTip card for
    // the 364 px that leaves inside its chrome. So this 660 is the width of the note glyph's card (a Popup — no ToolTip
    // cap) and the clamp's upper bound; a ToolTip card never reaches it.
    // The narrowest card a ROOM-budgeted surface gets (the side-panel card and the note glyph's card, which open
    // beside the panel over the terminal: TerminalPage::_PushSessionCard clamps the room to [kTtCardMinWidth,
    // kTtCardMaxWidth], after _PushSessionToolTipCard took the ToolTip's chrome off a ToolTip card's room).
    // Below this a numbered prompt line would wrap every few words; a window too narrow even for this lets the
    // framework slide / clip the popup rather than squeezing the card unreadable. The tab has no room limit: its
    // card gets the ToolTip's whole content width (364).
    constexpr double kTtCardMinWidth = 320.0;
    constexpr double kTtCardHeightFraction = 0.80; // "up to 80% of the screen"
    constexpr double kTtCardFallbackHeight = 460.0; // ~= the pre-budget card: the 360px body clip + its chrome
    // Chrome the body does NOT get: header (a title wraps to <=3 lines) + folder/branch + state + meta +
    // dir-detail + up to a couple of tag rows + the divider + the card padding + the "+N more" line.
    // An estimate -- nothing is laid out at build time -- so it is deliberately generous; overshooting
    // only costs the body a line or two, undershooting would let the card exceed the fraction.
    constexpr double kTtChromeReserve = 170.0;
    constexpr double kTtMinBodyHeight = 120.0; // a tiny window still shows a few body lines

    // ---- WHEEL SCROLL: the body is one screenful of a much taller document (Agentmaster) ----------
    // A long conversation's Summary body is taller than the card's height budget, and everything past
    // the cap used to be simply unreachable (the "+K more" marker was the whole story). The body is now
    // a scrollable VIEWPORT driven by the mouse wheel alone -- no ScrollViewer, no drag, no keyboard:
    // see TtBuildTooltipCard's viewport block for how (and HANDOVER_tab-tooltip.md invariant 6a for
    // why a ScrollViewer is permanently off the table here).
    constexpr double kTtScrollStepPx = 48.0; // per wheel notch (120 units) ~= the platform's 3 lines
    constexpr double kTtScrollBarWidth = 3.0; // the slim, collapsed-ScrollBar look
    constexpr double kTtScrollBarGutterPx = 5.0; // parked THIS far into the card's right padding, so it never covers text
    constexpr double kTtScrollThumbMinPx = 24.0; // a very deep body still leaves a visible thumb
    // The bar is SHOWN WHENEVER THE BODY CAN SCROLL (the owner's call, 2026-11-19: "if tooltip has a
    // scrollbar, have it shown always and not only after scrolling"): at rest it sits at the rest
    // opacity, so a reader sees at once that the summary goes on below; the wheel lights it fully, and a
    // moment after the last notch it settles back to the rest look — never to nothing. A body that fits
    // shows no bar at all (_SyncTabTooltipScrollBar paints 0 whatever it is asked). (2026-07-27 to
    // 2026-11-19 the rest opacity was 0 — the bar existed only while the wheel turned, db637f992.)
    constexpr double kTtScrollBarRestOpacity = 0.6; // a scrollable body at rest: plainly there, quieter than the lit bar (#C8C8C8 over the #202020 card reads ~#858585)
    constexpr double kTtScrollBarActiveOpacity = 1.0; // while the wheel turns, and for kTtScrollBarHoldMs after the last notch
    constexpr int kTtScrollBarHoldMs = 1800; // ... then, after the last notch, it steps back down to the rest opacity
    constexpr int kTtScrollBarFadeStepMs = 40;
    constexpr double kTtScrollBarFadeStep = 0.15;
    static_assert(kTtScrollBarRestOpacity > 0.0 && kTtScrollBarRestOpacity < kTtScrollBarActiveOpacity,
                  "a scrollable card's bar must stay visible at rest and still brighten under the wheel");
    // With the body SCROLLABLE the line cap changes meaning: it is no longer "one screenful" (the clip
    // is that) but how much of the summary we are willing to host in the card AT ALL -- the element /
    // text-measure backstop. TtBuildSummaryBody coalesces each contiguous run into ONE wrapping
    // TextBlock, so depth costs measure, not element count; this many screenfuls is the reach, and
    // anything past it still reports itself in the "+K more" marker (the summary panel has the rest).
    constexpr size_t kTtScrollBodyScreenfuls = 8;
    constexpr size_t kTtBodyMaxLinesFloor = 192;
    constexpr size_t kTtBodyMaxLinesCeil = 1000;

    // The scrollable pieces of a freshly built card, handed back to the page (which keeps WEAK refs to
    // them, so a wheel notch over the tab header -- or over the open card itself -- can shift the body:
    // TerminalPage::_ScrollTabAgentToolTip, _ScrollSidePanelCardToolTip).
    struct TtCardScrollParts
    {
        winrt::Windows::UI::Xaml::FrameworkElement viewport{ nullptr }; // the clipping host (one screenful)
        winrt::Windows::UI::Xaml::FrameworkElement content{ nullptr }; // the FULL body (render-shifted by contentShift)
        winrt::Windows::UI::Xaml::FrameworkElement thumb{ nullptr }; // the slim scrollbar (shown at rest while the body overflows, lit while the wheel turns)
        winrt::Windows::UI::Xaml::Media::TranslateTransform contentShift{ nullptr };
        winrt::Windows::UI::Xaml::Media::ScaleTransform thumbScale{ nullptr }; // thumb LENGTH (viewport/content share)
        winrt::Windows::UI::Xaml::Media::TranslateTransform thumbShift{ nullptr }; // thumb POSITION (scrolled fraction)
    };

    // ---- THE NOTE BLOCK (SESSION_NOTES.md §4a — the user's pick of 2026-11-16: "Under the title") --------------------------
    // A session's note is the second thing its rich card shows, right under the title, before the folder, state, model, tags
    // and the summary — so it is always read, however long the summary below it is. The look is the mockup the user picked:
    // a dark amber block with an amber left edge, a dim "NOTE · edited … ago" caption, then the text. One look on every
    // surface of the shared card (the tab's, the side panel note glyph's, the "Sum" off card's).
    constexpr uint8_t kTtNoteFill[3]{ 0x3A, 0x32, 0x20 }; // the block's dark amber background
    constexpr uint8_t kTtNoteEdge[3]{ 0xE0, 0xB0, 0x4C }; // its amber left edge
    constexpr uint8_t kTtNoteInk[3]{ 0xF3, 0xE6, 0xC4 }; // the note's text
    constexpr uint8_t kTtNoteCaptionInk[3]{ 0xC9, 0xA8, 0x5F }; // the dim caption and the "shows the rest" hint
    constexpr double kTtNoteEdgePx = 3.0; // the left edge's width
    // A note longer than this many lines (after wrapping) ends in "…" on its last line, with a hint that the editor shows the
    // rest: a card is a glance, and a paragraph-long note would push the summary off the card.
    constexpr int kTtNoteMaxLines = 12;
    // Height ESTIMATES for the body's budget (nothing is laid out at build time, the kTtChromeReserve rule): one line of the
    // note text, and the block's own chrome (the caption line, its padding and margins). Generous on purpose — overshooting
    // costs the summary a line, undershooting would let a long note push the card past its height budget.
    constexpr double kTtNoteLinePx = 16.0;
    constexpr double kTtNoteChromePx = 34.0;
    // The estimated width of one Cascadia Mono character at the note's 11.5 px size, for the wrap estimate below.
    constexpr double kTtNoteCharPx = 7.0;

    // How many lines the note will take on a card `cardWidth` wide, wrapping included — an ESTIMATE from the character count
    // (no layout exists at build time) that sizes the body's budget and decides the "shows the rest" hint.
    //   text      - the note (LF line breaks).
    //   cardWidth - the card's width budget (px).
    //   returns   - the estimated line count, at least 1.
    //   throws    - nothing.
    int TtEstimateNoteLines(const std::wstring& text, double cardWidth) noexcept
    {
        // The text runs inside the card's padding (10 a side), the block's padding (8 a side) and its edge.
        const double usable = std::max(80.0, cardWidth - 20.0 - 16.0 - kTtNoteEdgePx);
        const size_t perLine = std::max<size_t>(8, static_cast<size_t>(usable / kTtNoteCharPx));
        int lines = 0;
        size_t run = 0; // characters on the current source line
        const auto close = [&]() {
            lines += 1 + static_cast<int>(run == 0 ? 0 : (run - 1) / perLine);
            run = 0;
        };
        for (const wchar_t c : text)
        {
            if (c == L'\n')
            {
                close();
            }
            else
            {
                ++run;
            }
        }
        close();
        return lines;
    }

    // Build the note block (see the constants above): the caption over the wrapped text, and — when the estimate says the
    // text runs past kTtNoteMaxLines — a dim hint that the editor holds the rest. Inert content only (TextBlocks, a Border,
    // a StackPanel): HANDOVER_tab-tooltip.md invariant 6a.
    //   noteText       - the note (non-empty).
    //   noteCaption    - the caption ("NOTE  ·  edited 2h5m ago").
    //   estimatedLines - TtEstimateNoteLines' answer for this card.
    //   returns        - the unparented block.
    //   throws         - winrt::hresult_error if XAML object creation fails (the card build's callers contain it).
    winrt::Windows::UI::Xaml::Controls::Border TtBuildNoteBlock(const std::wstring& noteText, const std::wstring& noteCaption, int estimatedLines)
    {
        using namespace winrt::Windows::UI::Xaml;
        using namespace winrt::Windows::UI::Xaml::Controls;

        StackPanel inner;
        inner.Orientation(Orientation::Vertical);
        inner.Spacing(2);

        TextBlock caption;
        caption.FontFamily(Media::FontFamily{ L"Cascadia Mono" });
        caption.FontSize(9.5);
        caption.CharacterSpacing(40); // the caption is a label, not prose: a little air between its capitals
        caption.Foreground(TtFill(0xFF, kTtNoteCaptionInk[0], kTtNoteCaptionInk[1], kTtNoteCaptionInk[2]));
        caption.Text(winrt::hstring{ noteCaption });
        inner.Children().Append(caption);

        TextBlock body;
        body.FontFamily(Media::FontFamily{ L"Cascadia Mono" });
        body.FontSize(11.5);
        body.Foreground(TtFill(0xFF, kTtNoteInk[0], kTtNoteInk[1], kTtNoteInk[2]));
        body.TextWrapping(TextWrapping::Wrap);
        body.MaxLines(kTtNoteMaxLines); // the last shown line ends in "…" when the note runs longer
        body.TextTrimming(TextTrimming::CharacterEllipsis);
        body.Text(winrt::hstring{ noteText });
        inner.Children().Append(body);

        if (estimatedLines > kTtNoteMaxLines)
        {
            TextBlock more;
            more.FontFamily(Media::FontFamily{ L"Cascadia Mono" });
            more.FontSize(10);
            more.Foreground(TtFill(0xFF, kTtNoteCaptionInk[0], kTtNoteCaptionInk[1], kTtNoteCaptionInk[2]));
            more.Text(L"\x2026 Edit Note\x2026 (F3) shows the rest");
            inner.Children().Append(more);
        }

        Border block;
        block.Background(TtFill(0xFF, kTtNoteFill[0], kTtNoteFill[1], kTtNoteFill[2]));
        block.BorderBrush(TtFill(0xFF, kTtNoteEdge[0], kTtNoteEdge[1], kTtNoteEdge[2]));
        block.BorderThickness(ThicknessHelper::FromLengths(kTtNoteEdgePx, 0, 0, 0));
        block.CornerRadius(CornerRadiusHelper::FromUniformRadius(3));
        block.Padding(ThicknessHelper::FromLengths(8, 4, 8, 5));
        block.Margin(ThicknessHelper::FromLengths(0, 5, 0, 4));
        block.Child(inner);
        return block;
    }

    // Build the whole tab-tooltip card: a dark, rounded Border (summary-panel chrome) holding the header
    // (state dot + a wrapping title, which owns the full card width), then one dim line each for the
    // folder/branch and the state (colored to match the tab dot) and the kind/model/effort/perm, and --
    // once the Summary body has loaded -- a divider + the numbered Summary box inside a WHEEL-SCROLLABLE
    // viewport (a clipping Grid + a render-transformed body + a slim bar, shown while the body overflows; `scrollOut` hands
    // the page the pieces it drives). maxCardHeight is the caller's window-derived budget for the WHOLE
    // card (see the constants above); <= 0 means "not measured" -> the historical fixed size. maxCardWidth
    // is the card's MaxWidth (a ToolTip card gets at most the ToolTip's 364 px content width — the tab exactly
    // that, a side-panel card the room beside the panel past the ToolTip's chrome; the note glyph's Popup card
    // the room beside the panel; all already clamped); <= 0 falls back to kTtCardMaxWidth. The tag-row packer's
    // character budget follows it, so a narrower card wraps its tag chips instead of overflowing.
    //
    // NO ScrollViewer -- this is a hard rule, learned from a proven fail-fast (2026-07-02, full-dump stowed
    // backtrace): when the ToolTip popup opens, its content tree ENTERs the live tree, and a ScrollViewer's
    // enter walk activates DirectManipulation (ScrollViewer::OnManipulatabilityAffectingPropertyChanged ->
    // CInputServices::UpdateDirectManipulationManagerActivation -> CDirectManipulationService::
    // ActivateDirectManipulationManager), which under XAML Islands can fail E_INVALIDARG -> a stowed
    // exception -> the 0xC000027B fail-fast that repeatedly crashed the app (see
    // doc/agentmaster/HANDOVER_tab-tooltip.md crash #7 + invariant 6a). That rule STILL STANDS, and the
    // scrolling below deliberately does not bend it: the card stays inert (panels, TextBlocks, Borders,
    // transforms -- nothing manipulation-capable). The wheel is read on the OWNER (the tab header, the
    // side-panel card) and on the open card's ToolTip, which the host makes hit-testable because Windows keeps
    // the card open while the pointer rests on it (AgentSessionToolTipHost::_WireCardInput); either way the
    // page merely shifts a RenderTransform (TerminalPage::_ScrollTabAgentToolTip / _ScrollSidePanelCardToolTip
    // -> _ScrollSessionToolTipBody). Wheel-only is also the whole interaction budget: no drag, no keyboard,
    // no manipulation -- nothing in the card itself handles a pointer event.
    // SESSION_NOTES.md §4a: `noteText` (the session's note, "" = none) and `noteCaption` (its "NOTE · edited … ago" line) put
    // the note block right under the title; a note also takes its estimated height out of the summary body's budget, so a
    // long note shortens the summary's viewport instead of pushing the card past its height budget.
    winrt::Windows::UI::Xaml::Controls::Border TtBuildTooltipCard(winrt::Windows::UI::Color accent,
                                                                  const std::wstring& title,
                                                                  const std::wstring& noteText,
                                                                  const std::wstring& noteCaption,
                                                                  const std::wstring& folderBranch,
                                                                  const std::wstring& stateText,
                                                                  const std::wstring& metaText,
                                                                  const std::wstring& dirDetailLine,
                                                                  const std::vector<std::pair<std::wstring, winrt::Windows::UI::Color>>& tagChips,
                                                                  double tagsOpacity,
                                                                  const winrt::hstring& bodyText,
                                                                  double maxCardHeight,
                                                                  double maxCardWidth,
                                                                  TtCardScrollParts& scrollOut)
    {
        using namespace winrt::Windows::UI::Xaml;
        using namespace winrt::Windows::UI::Xaml::Controls;

        const double cardHeight = maxCardHeight > 0.0 ? maxCardHeight : kTtCardFallbackHeight;
        const double cardWidth = maxCardWidth > 0.0 ? maxCardWidth : kTtCardMaxWidth;
        // The note's lines (wrapping estimated) and the block's chrome come out of the body's budget — capped at the lines the
        // block can show — so the whole card keeps to its window-fraction height with a note on top.
        const int noteLines = noteText.empty() ? 0 : TtEstimateNoteLines(noteText, cardWidth);
        const double noteReserve = noteText.empty() ? 0.0 : kTtNoteChromePx + kTtNoteLinePx * static_cast<double>(std::min(noteLines, kTtNoteMaxLines + 1));
        const double bodyMaxHeight = std::max(kTtMinBodyHeight, cardHeight - kTtChromeReserve - noteReserve);

        StackPanel col;
        col.Orientation(Orientation::Vertical);
        col.Spacing(1);

        // Header: the state dot + the title, which WRAPS -- a title is a few words, sometimes a few
        // lines, so it gets the card's whole width and the folder/branch sits on its own line below.
        //
        // A Grid, NOT a horizontal StackPanel: a StackPanel measures its children with INFINITE width in
        // the stacking direction and arranges them at their DESIRED size, so a TextBlock inside one can
        // never wrap NOR ellipsize -- it just overruns its slot and renders straight THROUGH whatever
        // sits beside it (that, plus an Auto folder/branch column outbidding a 1* title column, is how
        // the title used to collide with the folder/branch). A star column hands the title a finite
        // width, so Wrap + MaxLines + CharacterEllipsis all behave.
        {
            Grid header;
            ColumnDefinition cDot;
            cDot.Width(GridLengthHelper::FromValueAndType(0, GridUnitType::Auto));
            ColumnDefinition cTitle;
            cTitle.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
            header.ColumnDefinitions().Append(cDot);
            header.ColumnDefinitions().Append(cTitle);

            winrt::Windows::UI::Xaml::Shapes::Ellipse dot;
            dot.Width(9);
            dot.Height(9);
            dot.Fill(SolidColorBrush{ accent });
            dot.Stroke(TtFill(0xFF, 0x00, 0x00, 0x00));
            dot.StrokeThickness(1);
            // Pinned to the FIRST line's optical center -- centering it against the whole block would
            // drift the dot down the side of a multi-line title.
            dot.VerticalAlignment(VerticalAlignment::Top);
            dot.Margin(ThicknessHelper::FromLengths(0, 4, 0, 0));
            Grid::SetColumn(dot, 0);
            header.Children().Append(dot);

            TextBlock titleTb;
            titleTb.FontFamily(Media::FontFamily{ L"Cascadia Mono" });
            titleTb.FontSize(13);
            titleTb.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
            titleTb.Foreground(TtFill(0xFF, 0xF2, 0xF2, 0xF2));
            titleTb.TextWrapping(TextWrapping::Wrap);
            titleTb.MaxLines(3); // a pathological title can't grow a tall header; line 3 ellipsizes
            titleTb.TextTrimming(TextTrimming::CharacterEllipsis);
            titleTb.Margin(ThicknessHelper::FromLengths(6, 0, 0, 0));
            titleTb.Text(winrt::hstring{ title });
            Grid::SetColumn(titleTb, 1);
            header.Children().Append(titleTb);
            col.Children().Append(header);
        }

        // SESSION_NOTES.md §4a: the session's NOTE, right under the title — the second thing the card says.
        if (!noteText.empty())
        {
            col.Children().Append(TtBuildNoteBlock(noteText, noteCaption, noteLines));
        }

        // The leaf working-dir folder + "/" + git branch, on its OWN dim line UNDER the title (it used to
        // share the header row, where it starved a multi-word title of room and got overrun by it). It
        // wraps rather than ellipsizing: it is short, and a line break costs less than hiding the branch.
        if (!folderBranch.empty())
        {
            TextBlock fb;
            fb.FontFamily(Media::FontFamily{ L"Cascadia Mono" });
            fb.FontSize(11);
            fb.Foreground(TtFill(0xFF, 0xB0, 0xB0, 0xB0));
            fb.TextWrapping(TextWrapping::Wrap);
            fb.Text(winrt::hstring{ folderBranch });
            col.Children().Append(fb);
        }

        if (!stateText.empty())
        {
            TextBlock st;
            st.FontFamily(Media::FontFamily{ L"Cascadia Mono" });
            st.FontSize(11);
            st.TextWrapping(TextWrapping::Wrap);
            st.Foreground(SolidColorBrush{ accent });
            st.Text(winrt::hstring{ stateText });
            col.Children().Append(st);
        }
        if (!metaText.empty())
        {
            TextBlock mt;
            mt.FontFamily(Media::FontFamily{ L"Cascadia Mono" });
            mt.FontSize(11);
            mt.TextWrapping(TextWrapping::Wrap);
            mt.Foreground(TtFill(0xFF, 0xB0, 0xB0, 0xB0));
            mt.Text(winrt::hstring{ metaText });
            col.Children().Append(mt);
        }
        // Directory detail (tab color modes / inferred working dir): the SECOND directory the header
        // leaf can't carry, pre-composed by the caller as a full line — under the Inferred mode the
        // header shows the INFERRED dir's leaf, so this reads "launched in → <cwd>" (the full path);
        // in the other modes an existing (dormant) inference still reads "inferred → <inferred dir>".
        // Shown only when the two dirs actually differ (SessionInfo::inferredWorkingDir is stored
        // empty when the inference lands on the cwd).
        if (!dirDetailLine.empty())
        {
            TextBlock inf;
            inf.FontFamily(Media::FontFamily{ L"Cascadia Mono" });
            inf.FontSize(11);
            inf.TextWrapping(TextWrapping::Wrap);
            inf.Foreground(TtFill(0xFF, 0xB0, 0xB0, 0xB0));
            inf.Text(winrt::hstring{ dirDetailLine });
            col.Children().Append(inf);
        }
        // Bookmark TAGS — each tag's name over a 2px UNDERSCORE in its picked color (the badge
        // ribbon's color; user-picked > name-hash, resolved by the spec producer). An underline
        // rather than inked text because XAML can't color a TextDecorations underline separately
        // from its text — a thin Border under the name is the practical colored underscore, and it
        // keeps the names readable in the card's normal foreground. Greedy line-packing by an
        // estimated character budget (no platform WrapPanel; tags are few and short, so the
        // estimate only needs to keep a long tag set from overflowing the card's MaxWidth).
        if (!tagChips.empty())
        {
            StackPanel tagRows;
            tagRows.Orientation(Orientation::Vertical);
            tagRows.Spacing(3);
            tagRows.Margin(ThicknessHelper::FromLengths(0, 3, 0, 0));
            // The user-configurable tag-row opacity (cog TABS slider; default 0.9 = 90% solid). One
            // Opacity on the whole tag-rows panel fades name + colored underscore together.
            tagRows.Opacity(tagsOpacity);
            StackPanel line{ nullptr };
            size_t lineChars = 0;
            // ~mono-11 chars that fit the card minus its padding. Derived from the card's actual width (the
            // ToolTip's 364 px content width on a tab, the room-clamped width on a side-panel card, up to
            // kTtCardMaxWidth on the note glyph's card) so it can't drift stale beside it (it was a hand-tuned
            // 52 back when the card was a hardcoded 460 wide -- the ratio, kept here, already allows for the
            // 10px inter-chip gaps).
            const size_t kTagLineBudget = static_cast<size_t>(52.0 * cardWidth / 460.0);
            for (const auto& [tagName, tagColor] : tagChips)
            {
                if (!line || (lineChars > 0 && lineChars + tagName.size() > kTagLineBudget))
                {
                    if (line)
                    {
                        tagRows.Children().Append(line);
                    }
                    line = StackPanel{};
                    line.Orientation(Orientation::Horizontal);
                    line.Spacing(10);
                    lineChars = 0;
                }
                StackPanel chip;
                chip.Orientation(Orientation::Vertical);
                TextBlock nameTb;
                nameTb.FontFamily(Media::FontFamily{ L"Cascadia Mono" });
                nameTb.FontSize(11);
                nameTb.Foreground(TtFill(0xFF, 0xDC, 0xDC, 0xDC));
                nameTb.Text(winrt::hstring{ tagName });
                chip.Children().Append(nameTb);
                Border underscore;
                underscore.Height(2);
                underscore.CornerRadius(CornerRadiusHelper::FromUniformRadius(1));
                underscore.HorizontalAlignment(HorizontalAlignment::Stretch);
                underscore.Margin(ThicknessHelper::FromLengths(0, 1, 0, 0));
                underscore.Background(SolidColorBrush{ tagColor });
                chip.Children().Append(underscore);
                line.Children().Append(chip);
                lineChars += tagName.size() + 2;
            }
            if (line && line.Children().Size() > 0)
            {
                tagRows.Children().Append(line);
            }
            col.Children().Append(tagRows);
        }
        if (!bodyText.empty())
        {
            Border rule;
            rule.Height(1);
            rule.HorizontalAlignment(HorizontalAlignment::Stretch);
            rule.Background(TtFill(0x40, 0xFF, 0xFF, 0xFF));
            rule.Margin(ThicknessHelper::FromLengths(0, 4, 0, 4));
            col.Children().Append(rule);

            // Truncate the body to a sane line count: a BACKSTOP that bounds the XAML element count, not
            // the visual cut (the clipping Grid below is that). Derived from the height budget with a
            // deliberately UNDER-estimated per-line height -- but now times kTtScrollBodyScreenfuls,
            // because the viewport SCROLLS: the cap has to reach well past one screenful or the wheel
            // would run out of document immediately (the whole point is getting to the bottom).
            const size_t kTtBodyMaxLines = std::clamp<size_t>(static_cast<size_t>(bodyMaxHeight / 11.0) * kTtScrollBodyScreenfuls, kTtBodyMaxLinesFloor, kTtBodyMaxLinesCeil);
            std::wstring bodyStr{ bodyText };
            size_t hiddenLines = 0;
            {
                size_t lines = 0, cutAt = std::wstring::npos;
                for (size_t p = 0; p < bodyStr.size(); ++p)
                {
                    if (bodyStr[p] == L'\n' && ++lines == kTtBodyMaxLines)
                    {
                        cutAt = p;
                        break;
                    }
                }
                if (cutAt != std::wstring::npos)
                {
                    for (size_t p = cutAt + 1; p < bodyStr.size(); ++p)
                    {
                        hiddenLines += (bodyStr[p] == L'\n');
                    }
                    ++hiddenLines; // the partial last segment counts too
                    bodyStr.resize(cutAt);
                }
            }

            // The body VIEWPORT -- one screenful of a taller document, scrolled by the wheel. Three
            // nested elements, each load-bearing (and all of them inert: Grids, a StackPanel, a Border
            // and transforms -- no manipulation machinery, see the function comment):
            //
            //   bodyArea (Grid)          hosts the viewport AND the overlay scrollbar. The bar is a
            //                            SIBLING of the clip, so its negative right margin can park it in
            //                            the card's padding gutter instead of being cut by the clip.
            //   bodyClip (Grid)          the height cap and the visual cut. MaxHeight bounds it; the page
            //                            wires its SizeChanged to set an explicit Clip rect once the popup
            //                            actually lays it out (nothing is measured at build time).
            //   measureHost (StackPanel) measures its child with INFINITE height. That is what makes the
            //                            body's ActualHeight the true scroll extent, and -- more subtly --
            //                            what keeps the body free of a LAYOUT clip of its own: a layout
            //                            clip lives in the element's own coordinate space, so it would
            //                            travel WITH the render transform below and reveal nothing. The
            //                            clips that matter therefore sit on elements we never transform.
            //
            // Scrolling is a RenderTransform on the body, so a wheel notch costs no layout pass and can
            // never resize or move the popup the user is reading.
            Grid bodyArea;
            Grid bodyClip;
            bodyClip.MaxHeight(bodyMaxHeight);
            StackPanel measureHost;
            measureHost.Orientation(Orientation::Vertical);
            measureHost.VerticalAlignment(VerticalAlignment::Top);
            auto bodyStack = TtBuildSummaryBody(bodyStr);
            Media::TranslateTransform bodyShift;
            bodyStack.RenderTransform(bodyShift);
            measureHost.Children().Append(bodyStack);
            bodyClip.Children().Append(measureHost);
            bodyArea.Children().Append(bodyClip);

            // The slim overlay scrollbar (the collapsed-ScrollBar look): a 3px rounded bar in the card's
            // right padding gutter. Hidden until there is something to scroll, then SHOWN for as long as
            // the card is up -- at the rest opacity, fully lit while you scroll -- the page owns that (see
            // _SyncTabTooltipScrollBar / the settle timer, kTtScrollBarRestOpacity).
            // Its LENGTH and POSITION are a ScaleTransform + a TranslateTransform rather than Height and
            // Margin, so every update stays render-only (a layout write from the SizeChanged path would
            // be the popup layout-cycle hazard the tag badges hit).
            Border thumb;
            thumb.Width(kTtScrollBarWidth);
            thumb.HorizontalAlignment(HorizontalAlignment::Right);
            thumb.VerticalAlignment(VerticalAlignment::Stretch);
            thumb.Margin(ThicknessHelper::FromLengths(0, 1, -kTtScrollBarGutterPx, 1));
            thumb.CornerRadius(CornerRadiusHelper::FromUniformRadius(kTtScrollBarWidth / 2.0));
            thumb.Background(TtFill(0xFF, 0xC8, 0xC8, 0xC8));
            thumb.Opacity(0.0); // the first layout decides (the viewport's SizeChanged): the rest look if the body overflows, hidden if not
            Media::ScaleTransform thumbScale;
            thumbScale.ScaleY(1.0);
            Media::TranslateTransform thumbShift;
            Media::TransformGroup thumbXform;
            thumbXform.Children().Append(thumbScale); // scale from the top (CenterY 0) ...
            thumbXform.Children().Append(thumbShift); // ... then slide, in unscaled pixels
            thumb.RenderTransform(thumbXform);
            bodyArea.Children().Append(thumb);

            col.Children().Append(bodyArea);

            scrollOut.viewport = bodyClip;
            scrollOut.content = bodyStack;
            scrollOut.thumb = thumb;
            scrollOut.contentShift = bodyShift;
            scrollOut.thumbScale = thumbScale;
            scrollOut.thumbShift = thumbShift;

            if (hiddenLines > 0)
            {
                TextBlock more;
                more.FontFamily(Media::FontFamily{ L"Cascadia Mono" });
                more.FontSize(10);
                more.Foreground(TtFill(0xFF, 0x8A, 0x8A, 0x8A));
                more.Margin(ThicknessHelper::FromLengths(0, 2, 0, 0));
                more.Text(winrt::hstring{ L"\x2026 +" + std::to_wstring(hiddenLines) + L" more (see the summary panel)" });
                col.Children().Append(more);
            }
        }

        Border root;
        root.Background(TtFill(0xFF, 0x20, 0x20, 0x20));
        root.BorderBrush(TtFill(0x40, 0xFF, 0xFF, 0xFF));
        root.BorderThickness(ThicknessHelper::FromUniformLength(1));
        root.CornerRadius(CornerRadiusHelper::FromUniformRadius(4));
        root.Padding(ThicknessHelper::FromLengths(10, 8, 10, 8));
        root.MaxWidth(cardWidth);
        root.Child(col);
        return root;
    }

    // The unmanaged/observe twin: a small dark card -- a "(o) <kind> . unlinked" line over the tab title.
    winrt::Windows::UI::Xaml::Controls::Border TtBuildObserveCard(const std::wstring& kind, const std::wstring& title)
    {
        using namespace winrt::Windows::UI::Xaml;
        using namespace winrt::Windows::UI::Xaml::Controls;
        StackPanel col;
        col.Orientation(Orientation::Vertical);
        col.Spacing(1);
        {
            TextBlock l1;
            l1.FontFamily(Media::FontFamily{ L"Cascadia Mono" });
            l1.FontSize(12);
            l1.Foreground(TtFill(0xFF, 0xB0, 0xB0, 0xB0));
            l1.Text(winrt::hstring{ std::wstring{ L"\x25CB " } + kind + L"  \x00B7  unlinked" });
            col.Children().Append(l1);
        }
        if (!title.empty())
        {
            TextBlock l2;
            l2.FontFamily(Media::FontFamily{ L"Cascadia Mono" });
            l2.FontSize(12);
            l2.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
            l2.Foreground(TtFill(0xFF, 0xE6, 0xE6, 0xE6));
            l2.TextWrapping(TextWrapping::Wrap);
            l2.Text(winrt::hstring{ title });
            col.Children().Append(l2);
        }
        Border root;
        root.Background(TtFill(0xFF, 0x20, 0x20, 0x20));
        root.BorderBrush(TtFill(0x40, 0xFF, 0xFF, 0xFF));
        root.BorderThickness(ThicknessHelper::FromUniformLength(1));
        root.CornerRadius(CornerRadiusHelper::FromUniformRadius(4));
        root.Padding(ThicknessHelper::FromLengths(10, 6, 10, 6));
        root.MaxWidth(420);
        root.Child(col);
        return root;
    }
}

namespace winrt::TerminalApp::implementation
{
    // Agentmaster (tab status dot): show/recolor (or hide, nullopt) the tab-strip status dot —
    // the "[icon] ● <title>" element TabHeaderControl.xaml binds to TerminalTabStatus. The dot is
    // the Explorer Tree's state dot brought onto the tab strip itself: state-colored for a managed
    // session, dim gray for an observed-only tab. It is a SEPARATE visual element, deliberately NOT
    // part of the title string — the one-title invariant (Rule #11: Explorer name == tab title ==
    // persisted SessionInfo.title) must never carry presentation glyphs through renames/persistence.
    // Independent of AppSettings.showTabOverlay (that toggle is the in-terminal HUD). Idempotent on
    // an unchanged color (a new SolidColorBrush per call would re-raise the INPC binding every
    // observer tick), so the per-tick badge path can re-assert it for free. UI thread only.
    // Agentmaster (accessibility, E2E_TESTING.md §6.3): the accessible facts go FIRST, before the dot's own
    // short-circuit below — a re-asserted unchanged dot must still carry a changed state word (two states can share
    // a color: an observed tab's gray and Idle's). Change-gated inside, so the per-tick re-assert stays free.
    void TerminalPage::_SetTabAgentDot(const TerminalApp::Tab& tab, const std::optional<winrt::Windows::UI::Color>& color, bool dormant, std::wstring_view sessionId, std::wstring_view stateWord)
    {
        if (!tab)
        {
            return;
        }
        try
        {
            if (const auto impl = winrt::get_self<Tab>(tab))
            {
                impl->SetAgentAutomationSession(color ? sessionId : std::wstring_view{}, color ? stateWord : std::wstring_view{});
            }
            const auto status = tab.TabStatus();
            if (!status)
            {
                return;
            }
            if (!color)
            {
                status.AgentStatusVisible(false); // WINRT_OBSERVABLE_PROPERTY no-ops when already false
                status.AgentStatusHalfVisible(false);
                return;
            }
            // The full dot (started) and the half-hollow dot (dormant) are MUTUALLY EXCLUSIVE — exactly
            // one is visible. Short-circuit only when the color AND the presentation both already match.
            const bool wantFull = !dormant;
            const bool wantHalf = dormant;
            if (status.AgentStatusVisible() == wantFull && status.AgentStatusHalfVisible() == wantHalf)
            {
                if (const auto cur = status.AgentStatusBrush().try_as<Media::SolidColorBrush>();
                    cur && cur.Color() == *color)
                {
                    return; // already showing exactly this color + presentation — don't churn the binding
                }
            }
            status.AgentStatusBrush(Media::SolidColorBrush{ *color });
            // Clear the off variant FIRST so a started<->dormant swap never momentarily shows both.
            if (dormant)
            {
                status.AgentStatusVisible(false);
                status.AgentStatusHalfVisible(true);
            }
            else
            {
                status.AgentStatusHalfVisible(false);
                status.AgentStatusVisible(true);
            }
        }
        CATCH_LOG();
    }

    // Agentmaster (PENDING_INPUT.md): show/hide the unsent-draft "3 dots" pulse below a tab's status dot
    // (TabStatus.AgentPendingVisible; TabHeaderControl starts/stops the pulse storyboard from it), painting
    // them dotsColor — the contrast-picked pending color (LIGHT on a dark tab / DARK on a light one, from
    // the session's per-dir color so they're never invisible). The brush is set BEFORE the visibility flips
    // true (so the dots never show with a null/stale brush) and only when the color actually changed; the
    // WINRT_OBSERVABLE_PROPERTY no-ops when unchanged, so re-asserting the same state every scan tick is
    // free. _ScanPendingInput passes the computed color when on; off leaves the (hidden) brush as-is. UI thread.
    void TerminalPage::_SetTabPending(const TerminalApp::Tab& tab, bool on, const std::optional<winrt::Windows::UI::Color>& dotsColor)
    {
        if (!tab)
        {
            return;
        }
        try
        {
            const auto status = tab.TabStatus();
            if (!status)
            {
                return;
            }
            if (on && dotsColor)
            {
                // Re-point the dots' brush only on a genuine color change (don't churn the binding every tick).
                const auto cur = status.AgentPendingBrush().try_as<Media::SolidColorBrush>();
                if (!(cur && cur.Color() == *dotsColor))
                {
                    status.AgentPendingBrush(Media::SolidColorBrush{ *dotsColor });
                }
            }
            status.AgentPendingVisible(on);
        }
        CATCH_LOG();
    }

    // Agentmaster (PENDING_INPUT.md): the contrast-picked "3 dots" color for a tab — the LIGHT pending
    // color on a dark effective background, the DARK one on a light one, so the dots are never invisible.
    // The background is the tab's CURRENT effective header background (Tab::CurrentEffectiveTabBackground),
    // which accounts for the selected/unselected light/dark shift (a deselected colored tab renders at 30%
    // over the dark tab row); the session's MODE-AWARE tab color (ResolveSessionColorHex — the per-dir
    // color in the default mode, the session's own color under Individual, the inferred dir's under
    // InferredWorkingDirectory; the same precedence the board card uses) is the source/fallback. Shared
    // by the per-tick scan and the focus-change refresh so both pick the same way. UI thread.
    //
    // Parameters:
    //   tab       - the session's tab in this window (its header background is read).
    //   info      - the session; only its color fields are read (any lean registry copy that keeps them will do).
    //   dirColors - the calling pass's folder-color snapshot (LoadDirColorIndex), or null for a one-off pick. A pass over
    //               many tabs must pass one: without it every call stats dir-colors.json and copies its whole color list
    //               (GetDirColor), which the ~2.5 s pending-input scan paid for every tab showing dots (UI_THREAD.md §19).
    // Returns: the dots' color. Exceptions: what the color resolve and the tab read throw (std::bad_alloc,
    //   winrt::hresult_error); the per-tick callers contain them.
    winrt::Windows::UI::Color TerminalPage::_PendingDotsColorForTab(const TerminalApp::Tab& tab, const ::Agentmaster::SessionInfo& info, const ::Agentmaster::DirColorIndex* dirColors)
    {
        const std::wstring hex = dirColors ? ::Agentmaster::ResolveSessionColorHex(_appSettings.tabColorMode, info, *dirColors) :
                                             ::Agentmaster::ResolveSessionColorHex(_appSettings.tabColorMode, info);
        const auto dirColor = ParseArgbHexColor(hex, winrt::Windows::UI::ColorHelper::FromArgb(0xFF, 0x2E, 0x2E, 0x2E));
        const auto bg = winrt::get_self<Tab>(tab)->CurrentEffectiveTabBackground(dirColor);
        return PendingDotsColorFor(bg, _appSettings.pendingDotsLightColor, _appSettings.pendingDotsDarkColor);
    }

    // Agentmaster (SPARK CROWN — the cache-warm hint): show/hide a tab's amber glow + rising embers. The
    // status dot is never touched, so the Triage state color reads exactly as before. Idempotent: the
    // observable no-ops on an unchanged bool, and the brush is re-pointed only on a genuine color change,
    // so re-asserting the same warmth every 2.5s costs nothing. UI thread.
    void TerminalPage::_SetTabCacheWarm(const TerminalApp::Tab& tab, bool on, const std::optional<winrt::Windows::UI::Color>& sparkColor)
    {
        if (!tab)
        {
            return;
        }
        try
        {
            const auto status = tab.TabStatus();
            if (!status)
            {
                return;
            }
            if (on && sparkColor)
            {
                const auto cur = status.AgentCacheWarmBrush().try_as<Media::SolidColorBrush>();
                if (!(cur && cur.Color() == *sparkColor))
                {
                    status.AgentCacheWarmBrush(Media::SolidColorBrush{ *sparkColor });
                }
            }
            status.AgentCacheWarmVisible(on);
        }
        CATCH_LOG();
    }

    // Agentmaster (SPARK CROWN): the ember/glow color for a tab — the SAME recipe the pending "3 dots"
    // use (the session's mode-aware tab color, resolved to how the header is CURRENTLY rendered, since an
    // unfocused colored tab draws much darker than its full color), fed through the fire palette instead
    // of the pending pair. UI thread.
    //
    // Parameters:
    //   tab       - the session's tab in this window (its header background is read).
    //   info      - the session; only its color fields are read (any lean registry copy that keeps them will do).
    //   dirColors - the calling pass's folder-color snapshot (LoadDirColorIndex), or null for a one-off pick: the
    //               _PendingDotsColorForTab rule (a pass over many tabs passes one; UI_THREAD.md §19).
    // Returns: the ember/glow color. Exceptions: what the color resolve and the tab read throw (std::bad_alloc,
    //   winrt::hresult_error); the per-tick caller contains them.
    winrt::Windows::UI::Color TerminalPage::_CacheWarmSparkColorForTab(const TerminalApp::Tab& tab, const ::Agentmaster::SessionInfo& info, const ::Agentmaster::DirColorIndex* dirColors)
    {
        const std::wstring hex = dirColors ? ::Agentmaster::ResolveSessionColorHex(_appSettings.tabColorMode, info, *dirColors) :
                                             ::Agentmaster::ResolveSessionColorHex(_appSettings.tabColorMode, info);
        const auto dirColor = ParseArgbHexColor(hex, winrt::Windows::UI::ColorHelper::FromArgb(0xFF, 0x2E, 0x2E, 0x2E));
        const auto bg = winrt::get_self<Tab>(tab)->CurrentEffectiveTabBackground(dirColor);
        return CacheWarmSparkColorFor(bg);
    }

    // Agentmaster (PENDING_INPUT.md): re-pick the "3 dots" color for every tab currently showing a draft,
    // WITHOUT a buffer re-read. A tab's effective background — and so the dots' best-contrast color — SHIFTS
    // when it goes selected<->unselected (WT renders a deselected colored tab at 30% over the dark tab row),
    // so on a tab switch the now-deselected and now-selected pending tabs must re-contrast immediately
    // instead of waiting for the next ~2s scan tick. Called from _OnTabSelectionChanged. Light: only
    // iterates tabs whose session already holds a non-empty pendingInput (those actually showing the dots).
    void TerminalPage::_RefreshPendingDotsContrast()
    {
        if (!_sessionRegistry || _claudeTabs.empty())
        {
            return;
        }
        std::vector<std::wstring> ids;
        ids.reserve(_claudeTabs.size());
        for (const auto& [id, weakTab] : _claudeTabs)
        {
            ids.push_back(id);
        }
        // UI_THREAD.md §19: this runs on every tab switch, over every bound tab. One folder-color snapshot for the pass,
        // read only once a tab actually shows the dots (most switches recolor none, and the snapshot costs a stat).
        std::optional<::Agentmaster::DirColorIndex> dirColors;
        for (const auto& id : ids)
        {
            // The card list's lean copy (UI_THREAD.md §19): kind, the draft and the color fields are all this reads; the
            // queue history and the transcript texts a full Get copied for every tab are not.
            const auto info = _sessionRegistry->GetForCards(id);
            if (!info || info->kind != ::Agentmaster::AgentKind::Claude || info->pendingInput.empty())
            {
                continue; // only tabs actually showing the dots need re-contrast
            }
            TerminalApp::Tab hostTab{ nullptr };
            if (const auto it = _claudeTabs.find(id); it != _claudeTabs.end())
            {
                hostTab = it->second.get();
            }
            if (hostTab)
            {
                if (!dirColors)
                {
                    dirColors = ::Agentmaster::LoadDirColorIndex();
                }
                _SetTabPending(hostTab, true, _PendingDotsColorForTab(hostTab, *info, &*dirColors));
            }
        }
    }

    // Agentmaster (FAVORITES.md §5a): show/hide the FAVORITE marker over a tab's status dot — the CROWN
    // or the STAR, per the GLOBAL AppSettings::favoriteIcon. Low-level setter (mirrors _SetTabAgentDot):
    // the WINRT_OBSERVABLE_PROPERTY no-ops when the value is unchanged, so re-asserting the same state is
    // free. The two markers are MUTUALLY EXCLUSIVE — at most one is ever visible — so a switch between
    // them (or to unfavorited) always drives both observables. UI thread only.
    void TerminalPage::_SetTabAgentFavorite(const TerminalApp::Tab& tab, bool on)
    {
        if (!tab)
        {
            return;
        }
        try
        {
            if (const auto status = tab.TabStatus())
            {
                const bool star = on && (_appSettings.favoriteIcon == ::Agentmaster::FavoriteIcon::Star);
                status.AgentFavoriteVisible(on && !star); // Crown is the default/else marker
                status.AgentFavoriteStarVisible(star);
            }
        }
        CATCH_LOG();
    }

    // Agentmaster (FAVORITES.md): (re)assert the crown on the tab THIS window hosts for sessionId from
    // the durable on-disk truth (IsSessionFavorite). A map-miss is a cheap no-op (the session is hosted
    // by another window, or not open). Called where a managed tab is set up (launch + adopt/bind) so a
    // favorited session shows its crown the instant its tab appears, and from _ToggleSessionFavorite so a
    // same-window toggle updates instantly. (Cross-window LIVE toggles aren't pushed — favorite lives in
    // SessionStore, not the registry, so there's no observer fan-out; the hosting window picks it up on
    // the tab's next bind. A small, documented gap; see FAVORITES.md.)
    void TerminalPage::_RefreshTabFavoriteCrown(const std::wstring& sessionId)
    {
        if (sessionId.empty())
        {
            return;
        }
        const auto it = _claudeTabs.find(sessionId);
        if (it == _claudeTabs.end())
        {
            return;
        }
        if (const auto tab = it->second.get())
        {
            _SetTabAgentFavorite(tab, ::Agentmaster::IsSessionFavorite(sessionId));
        }
    }

    // Agentmaster (FAVORITES.md §5a): re-assert the favorite marker on EVERY tab this window hosts —
    // used when the GLOBAL AppSettings::favoriteIcon flips (Crown <-> Star) via the cog Save or a
    // cross-window broadcast, since IsSessionFavorite is unchanged but the GLYPH must switch live.
    // _SetTabAgentFavorite re-reads _appSettings.favoriteIcon and drives both observables, so this just
    // re-derives the on/off from the durable store for each hosted session. Cheap + idempotent (the
    // observable no-ops when unchanged); a non-favorite tab is re-cleared harmlessly.
    void TerminalPage::_RefreshAllFavoriteIcons()
    {
        for (const auto& [sessionId, weakTab] : _claudeTabs)
        {
            if (const auto tab = weakTab.get())
            {
                _SetTabAgentFavorite(tab, ::Agentmaster::IsSessionFavorite(sessionId));
            }
        }
    }

    // ==================================================================================
    // Agentmaster (bookmark tags): the tab-header BOOKMARK badges + the tab context
    // menu's "Tag" panel. A tag is a durable SessionStore "tags" entry (like the favorite
    // star: same-window instant, cross-window catches up on the tab's next bind); the tab
    // strip renders one small bookmark ribbon per tag at the bottom of the header
    // (TabHeaderControl::_UpdateTagBadges, fed through TabStatus.AgentTagsSpec), and the
    // panel — first row a focusable name box with a "+" that appears once you type, below
    // it EVERY global tag sorted by max(session activity) desc, click-toggled on this
    // session — is an islands-safe raw Popup parented into Root() (a Flyout-hosted
    // TextBox gets no keypresses under XAML Islands — the documented text-input trap the
    // Templates row + the Sessions range popup both dodged the same way). The GLOBAL cap
    // (AppSettings::maxTags, default 20, ceiling 40) gates only the creation of a NEW
    // name; applying an existing tag is always allowed.
    // ==================================================================================

    // Low-level: write the session's tag list onto a tab's TabStatus as the '\n'-joined
    // "name\t#AARRGGBB" spec the header control renders from — the COLOR is resolved HERE, once
    // (user-picked > name-hash), so every spec consumer (badges, the rich tab tooltip) reads the
    // same resolution with no store I/O of its own. The observable no-ops when unchanged, so the
    // frequent re-asserts (launch/bind/refresh) are free. UI thread.
    void TerminalPage::_SetTabAgentTags(const TerminalApp::Tab& tab, const std::vector<std::wstring>& tags)
    {
        if (!tab)
        {
            return;
        }
        try
        {
            if (const auto status = tab.TabStatus())
            {
                std::map<std::wstring, std::wstring> stored;
                if (!tags.empty())
                {
                    stored = ::Agentmaster::LoadAllTagColors(); // one small read per (rare) re-assert
                }
                std::wstring spec;
                for (const auto& t : tags)
                {
                    if (t.empty())
                    {
                        continue;
                    }
                    if (!spec.empty())
                    {
                        spec.push_back(L'\n');
                    }
                    spec += t;
                    spec.push_back(L'\t');
                    spec += FormatArgbHexColor(ResolveTagDisplayColor(t, stored));
                }
                status.AgentTagsSpec(winrt::hstring{ spec });
            }
        }
        CATCH_LOG();
    }

    // Re-read the durable store and (re)assert the badges on the tab THIS window hosts for
    // sessionId. A map-miss is a cheap no-op (hosted elsewhere / not open). Called where a
    // managed tab is set up (launch + bind/adopt/re-home) and after every panel toggle.
    void TerminalPage::_RefreshTabTags(const std::wstring& sessionId)
    {
        if (sessionId.empty())
        {
            return;
        }
        const auto it = _claudeTabs.find(sessionId);
        if (it == _claudeTabs.end())
        {
            return;
        }
        if (const auto tab = it->second.get())
        {
            _SetTabAgentTags(tab, ::Agentmaster::GetSessionTags(sessionId));
            // kickSummary=false: this ALSO runs at launch/bind/adopt/re-home (see the function comment),
            // not just a tag toggle — a default kick here burst one whole-transcript parse per restored
            // tab AND seeded the summary-completion loop for every tab with no hover ever (half of the
            // 2026-08-29 release grind — see _EnsureTabTooltipSummary's re-host). The chip row needs only
            // the sig-gated re-host; the analyze belongs to a real hover (_ArmTabAgentToolTipHover).
            _UpdateTabAgentToolTip(tab, sessionId, /* swapWhileOpen */ false, /* kickSummary */ false); // the tooltip's tag-chip row rides the spec — reflect a toggle instantly (sig-gated)
        }
    }

    // Re-assert the badges on EVERY tab this window hosts — the recolor fan-out: an explicit
    // swatch pick that recolors an existing tag must repaint each hosted session carrying it
    // (which sessions those are isn't tracked; N small reads over the hosted set is cheap).
    void TerminalPage::_RefreshAllTabTags()
    {
        for (const auto& [sid, weakTab] : _claudeTabs)
        {
            _RefreshTabTags(sid);
        }
    }

    // Agentmaster (bookmark tags): repaint THIS window's Manager content now. A tag add/remove/
    // recolor lives in the SessionStore, never the SessionRegistry — no registry notify fires —
    // so the Triage-Board cards' bookmark ribbons (fed by _RebuildBoard's per-rebuild tag read)
    // would otherwise show stale tags until the next unrelated registry event. Same-window
    // instant, like the tab badges; another window's board catches up on its own next rebuild
    // (the accepted cross-window staleness). Safe when the Manager was never built (null get()).
    // Agentmaster (tags perf, 2026-10-10): through NoteTagsChanged, not RefreshNow. While the Manager
    // page is hidden — a tab is on screen, where the Tags panel is used most — that only marks the lens
    // dirty; while it is shown, it rebuilds the board alone and leaves the tree and the Prompt Queue as
    // they are (AgentManagerContent.h).
    void TerminalPage::_RefreshManagerBoardTags()
    {
        if (const auto ipc = _agentManagerContent.get())
        {
            if (auto* const mgr = winrt::get_self<implementation::AgentManagerContent>(ipc))
            {
                mgr->NoteTagsChanged();
            }
        }
    }

    // Context-menu "Tags" (WT tab menu): open the panel for this tab's managed session, anchored
    // under its TabViewItem.
    void TerminalPage::_OpenTagEditorForTab(const TerminalApp::Tab& tab)
    {
        const auto sid = _ClaudeSessionForTab(tab);
        if (sid.empty())
        {
            return;
        }
        // Anchor: the tab item's bottom-left, root-relative (the Sessions range-popup recipe —
        // a top/left-aligned parented Popup's offsets are root-relative).
        double x = 8;
        double y = 40;
        try
        {
            if (const auto tvi = tab.TabViewItem())
            {
                const auto pt = tvi.TransformToVisual(Root()).TransformPoint(winrt::Windows::Foundation::Point{ 0, 0 });
                x = pt.X;
                y = pt.Y + tvi.ActualHeight() + 2;
            }
        }
        CATCH_LOG();
        _OpenTagEditorAt(sid, x, y);
    }

    // The Sessions-page row / Triage-Board card / Explorer-tree row "Tags" items: open the panel
    // for ANY session id (SessionStore is id-keyed — an on-disk, never-hosted session tags fine;
    // its badges apply wherever/whenever a tab hosts it), anchored just under the clicked element.
    // The element may be recycled by a re-render between menu open and click — the transform is
    // guarded and the default anchor holds.
    void TerminalPage::_OpenTagEditorForElement(const std::wstring& sessionId, const WUX::FrameworkElement& anchor)
    {
        double x = 8;
        double y = 40;
        try
        {
            if (anchor)
            {
                const auto pt = anchor.TransformToVisual(Root()).TransformPoint(winrt::Windows::Foundation::Point{ 0, 0 });
                x = pt.X;
                y = pt.Y + anchor.ActualHeight() + 2;
            }
        }
        CATCH_LOG();
        _OpenTagEditorAt(sessionId, x, y);
    }

    // The shared open: place + show the panel for `sid` at root-relative (x, y). DEFERRED one
    // dispatcher tick: every caller sits inside a closing context flyout's click, and the menu's
    // popup closes right after that click and returns the focus to where it was before the menu —
    // that refocus must land BEFORE the panel opens + focuses its name box, or it would steal the
    // box's focus. The color picker is re-randomized on every open (the "prepicked random" pre-pick).
    // Agentmaster (TCM-K2): the deferral alone never covered the TAB's menu. Its Closed EVENT (upstream's
    // GH#5750 hand-back to the terminal) comes after the menu's close animation, well after both ticks
    // here, and it took the keyboard back out of the name box; Tab.cpp's handler now stands aside while
    // the keyboard is in an open popup (AgentPanelFocus.h). The second tick also records where the
    // keyboard was (_tagEditorReturnFocus), so the panel can give it back when it closes.
    // Parameters: sid - the session the panel edits ("" does nothing); x, y - the root-relative anchor
    //   (the card is clamped so it never hangs past the window's right edge).
    // Returns at once; the panel opens on a later dispatcher tick. UI thread only.
    // Exceptions: throws what Dispatcher().RunAsync throws (winrt::hresult_error for a closing window);
    //   the ticks' own work is the panel build's (_EnsureTagEditorPopup) and contained where noted.
    void TerminalPage::_OpenTagEditorAt(const std::wstring& sid, double x, double y)
    {
        if (sid.empty())
        {
            return;
        }
        const winrt::hstring sidH{ sid };
        Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak(), sidH, x, y]() {
            const auto page = weak.get();
            if (!page)
            {
                return;
            }
            page->_tagEditorSessionId = std::wstring{ sidH };
            page->_EnsureTagEditorPopup();
            if (!page->_tagEditorPopup)
            {
                return;
            }
            // Clamp the anchor so the ~280px card never hangs past the window's right edge.
            double cx = x;
            try
            {
                const double rootW = page->Root().ActualWidth();
                if (rootW > 300 && cx > rootW - 300)
                {
                    cx = rootW - 300;
                }
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"tag-editor popup position");
            }
            page->_tagEditorPopup.HorizontalOffset(std::max(0.0, cx));
            page->_tagEditorPopup.VerticalOffset(std::max(0.0, y));
            page->_tagEditorBox.Text(L"");
            page->_RandomizeTagEditorColor(); // fresh random pre-pick each open
            page->_RebuildTagEditorList();
            page->_UpdateTagEditorAddState();
            // Agentmaster (TCM-K2): an open while the panel is already up keeps the keyboard's return target
            // of the FIRST open (the panel itself is no place to go back to); a fresh open captures a new one
            // in the next tick. An Escape that went down before this open must not close the new panel.
            const bool wasOpen = page->_tagEditorPopup.IsOpen();
            page->_tagEditorEscArmed = false;
            page->_tagEditorPopup.IsOpen(true);
            // Focus the name box one tick AFTER the open — on the FIRST open the popup's child has
            // only just been realized, and a same-tick Focus on a not-yet-laid-out TextBox can no-op.
            page->Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak, wasOpen]() {
                if (const auto p = weak.get())
                {
                    if (p->_tagEditorPopup && p->_tagEditorPopup.IsOpen() && p->_tagEditorBox)
                    {
                        // Agentmaster (TCM-K2): where the keyboard is right before the box takes it — the
                        // terminal, a board card, a Sessions row; a tab header answers "the current tab"
                        // (AgentCaptureFocusReturn's rule). Read now, not at the click: the menu's popup has
                        // closed since then and returned the focus to where it was before the menu.
                        if (!wasOpen)
                        {
                            p->_tagEditorReturnFocus = AgentCaptureFocusReturn(p->Root().XamlRoot(), p->_tagEditorCard, p->_tabView);
                        }
                        p->_tagEditorBox.Focus(FocusState::Programmatic);
                    }
                }
            });
        });
    }

    // Agentmaster (bookmark tags): how long the pointer must REST on a control of the Tags panel before
    // that control's tooltip opens: 3 s (the user's request, 2026-10-10). Every other AgentSetTip tooltip
    // opens after ~133 ms, except the Triage-Board and side-panel cards (kCardTipDelay, 4 s) and the side
    // panel's two drag separators (kSidePanelSplitterTipDelay, 7 s).
    // Why: the panel is a small card of controls that the user clicks one after the other (the name box,
    // the "+", the color swatches, the tag rows and a row's delete button). With the ~133 ms default a
    // tooltip opened at nearly every pause of the pointer, over the controls around the hovered one.
    // After 3 s a tooltip shows only for a user who stops on a control on purpose. Any pointer move
    // restarts the wait (AgentTipHelpers' rest rule).
    // EVERY tooltip inside the panel passes this value as AgentSetTip's open-delay override: the three
    // call sites in _EnsureTagEditorPopup (the name box, the "+", each swatch) and the two in
    // _RebuildTagEditorList (each tag row, each delete button). A tooltip that is added to the panel
    // later must pass it too. Without it that one control opens its tooltip after ~133 ms again.
    // Tradeoff: a user who wants the explanation waits 3 s for it.
    // Lifetime: a wait can still be pending when the panel closes. _CloseTagEditorPopup cancels it.
    // Not used by the tag HOVER panel (_ShowTagHoverPanelNow). That panel holds no tooltip, and its own
    // 160 ms open delay belongs to the panel itself.
    static constexpr std::chrono::milliseconds kTagPanelTipDelay{ 3000 };

    // Build the panel ONCE and parent it into Root() (row-span across the whole page so the
    // root-relative offsets can place it anywhere). Dismissal is deliberately POINTER-based —
    // Esc, tab switch, or any press OUTSIDE the card (a Root() handledEventsToo hook) — never
    // focus-based: the context flyout's close refocuses the terminal asynchronously, and a
    // focus-loss dismissal would race it and close the panel the instant it opened.
    void TerminalPage::_EnsureTagEditorPopup()
    {
        if (_tagEditorPopup)
        {
            return;
        }

        StackPanel body;
        body.Spacing(6);
        body.Width(260);

        // Row 1 — [ tag name box | + ]: the "+" appears only once the box holds a usable name
        // (_UpdateTagEditorAddState), and Enter commits like clicking it.
        Grid nameRow;
        {
            ColumnDefinition c0;
            c0.Width(GridLength{ 1, GridUnitType::Star });
            ColumnDefinition c1;
            c1.Width(GridLength{ 0, GridUnitType::Auto });
            nameRow.ColumnDefinitions().Append(c0);
            nameRow.ColumnDefinitions().Append(c1);
        }
        _tagEditorBox = TextBox{};
        _tagEditorBox.PlaceholderText(L"tag name");
        _tagEditorBox.VerticalAlignment(VerticalAlignment::Center);
        AgentSetTip(_tagEditorBox, L"Name a new bookmark tag for this session \x2014 press + (or Enter) to add it. Existing tags are toggled from the list below.", kTagPanelTipDelay);
        _tagEditorBox.TextChanged([weak = get_weak()](auto&&, auto&&) {
            if (const auto page = weak.get())
            {
                page->_UpdateTagEditorAddState();
            }
        });
        _tagEditorBox.KeyDown([weak = get_weak()](auto&&, const WUX::Input::KeyRoutedEventArgs& e) {
            const auto page = weak.get();
            if (!page)
            {
                return;
            }
            if (e.Key() == VirtualKey::Enter)
            {
                e.Handled(true);
                // Defer — the commit rebuilds the tag list (a tree mutation under an input event).
                page->Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak]() {
                    if (const auto p = weak.get())
                    {
                        p->_CommitTagEditorAdd();
                    }
                });
            }
            else if (e.Key() == VirtualKey::Escape)
            {
                // Agentmaster (TCM-K2): swallow the key-down only. The card's key-down hook (handledEventsToo,
                // below) arms the close and its key-up hook closes the panel: closing here, on the key-down,
                // would hand the rest of the keystroke to the element that gets the keyboard next, and the close
                // gives the keyboard back to the terminal.
                e.Handled(true);
            }
        });
        Grid::SetColumn(_tagEditorBox, 0);
        nameRow.Children().Append(_tagEditorBox);

        _tagEditorAddBtn = Button{};
        _tagEditorAddBtn.Content(winrt::box_value(winrt::hstring{ L"+" }));
        _tagEditorAddBtn.Margin(Thickness{ 6, 0, 0, 0 });
        _tagEditorAddBtn.VerticalAlignment(VerticalAlignment::Center);
        _tagEditorAddBtn.Visibility(Visibility::Collapsed); // appears once the box holds a usable name
        AgentSetTip(_tagEditorAddBtn, L"Add this tag to the session (a new tag counts toward the global tag limit \x2014 Settings cog \x2192 Max bookmark tags)", kTagPanelTipDelay);
        _tagEditorAddBtn.Click([weak = get_weak()](auto&&, auto&&) {
            if (const auto page = weak.get())
            {
                // Defer — the commit rebuilds the tag list (the pointer-handler tree-mutation rule).
                page->Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak]() {
                    if (const auto p = weak.get())
                    {
                        p->_CommitTagEditorAdd();
                    }
                });
            }
        });
        Grid::SetColumn(_tagEditorAddBtn, 1);
        nameRow.Children().Append(_tagEditorAddBtn);
        body.Children().Append(nameRow);

        // Row 2 — the COLOR PICKER: one swatch per palette color (the same mini-palette the
        // name-hash fallback draws from), the picked one ringed white. Pre-picked RANDOM on every
        // open and re-randomized after every added tag (_RandomizeTagEditorColor); clicking a
        // swatch makes the pick EXPLICIT (_tagEditorUserPicked) — a NEW tag always takes the
        // current pick, an EXISTING tag is recolored only by an explicit pick (the one recolor
        // path; the roulette must never silently repaint established tags). The "+" button wears
        // the pick as its background, so what the add will produce is visible at the commit point.
        // Swatch taps only flip brushes (no tree mutation), so the handler is islands-safe inline.
        _tagEditorSwatchRow = StackPanel{};
        _tagEditorSwatchRow.Orientation(Orientation::Horizontal);
        _tagEditorSwatchRow.Spacing(3);
        for (size_t i = 0; i < kTagPaletteSize; ++i)
        {
            Border sw;
            sw.Width(15);
            sw.Height(15);
            sw.CornerRadius(winrt::Windows::UI::Xaml::CornerRadius{ 3, 3, 3, 3 });
            sw.Background(SolidColorBrush{ TagPaletteColor(i) });
            sw.BorderBrush(SolidColorBrush{ winrt::Windows::UI::Colors::Transparent() });
            sw.BorderThickness(Thickness{ 2, 2, 2, 2 });
            const winrt::hstring hexH{ FormatArgbHexColor(TagPaletteColor(i)) };
            sw.Tag(winrt::box_value(hexH)); // the ring update matches swatches by this hex
            AgentSetTip(sw, L"Use this color for the next tag you add (picking one explicitly also recolors an existing tag when you re-add its name)", kTagPanelTipDelay);
            sw.Tapped([weak = get_weak(), hexH](auto&&, const WUX::Input::TappedRoutedEventArgs& e) {
                e.Handled(true); // don't let the press double as an outside/inside-card gesture
                if (const auto page = weak.get())
                {
                    page->_SelectTagEditorColor(std::wstring{ hexH }, true /* explicit user pick */);
                }
            });
            _tagEditorSwatchRow.Children().Append(sw);
        }
        body.Children().Append(_tagEditorSwatchRow);

        // The cap message — shown by _UpdateTagEditorAddState when the typed name is NEW and the
        // universe is already at AppSettings::maxTags.
        _tagEditorHint = TextBlock{};
        _tagEditorHint.FontSize(11);
        _tagEditorHint.Opacity(0.7);
        _tagEditorHint.TextWrapping(TextWrapping::Wrap);
        _tagEditorHint.Visibility(Visibility::Collapsed);
        body.Children().Append(_tagEditorHint);

        // The global tag list (every tag on any session, max-activity-desc), scrollable past ~7 rows.
        ScrollViewer listScroll;
        listScroll.MaxHeight(240);
        listScroll.VerticalScrollBarVisibility(ScrollBarVisibility::Auto);
        _tagEditorList = StackPanel{};
        _tagEditorList.Spacing(2);
        listScroll.Content(_tagEditorList);
        body.Children().Append(listScroll);

        // The dim "K of N tags" footer (the cap made visible without hunting the cog).
        _tagEditorCount = TextBlock{};
        _tagEditorCount.FontSize(11);
        _tagEditorCount.Opacity(0.55);
        body.Children().Append(_tagEditorCount);

        _tagEditorCard = Border{};
        _tagEditorCard.RequestedTheme(ElementTheme::Dark); // Agentmaster surfaces are always dark
        _tagEditorCard.Background(SolidColorBrush{ winrt::Windows::UI::ColorHelper::FromArgb(0xFF, 0x26, 0x26, 0x26) });
        _tagEditorCard.BorderBrush(SolidColorBrush{ winrt::Windows::UI::ColorHelper::FromArgb(0xFF, 0x3A, 0x3A, 0x3A) });
        _tagEditorCard.BorderThickness(Thickness{ 1, 1, 1, 1 });
        _tagEditorCard.CornerRadius(winrt::Windows::UI::Xaml::CornerRadius{ 6, 6, 6, 6 });
        _tagEditorCard.Padding(Thickness{ 10, 8, 10, 8 });
        _tagEditorCard.Child(body);
        // Esc anywhere in the card (the name box, a focused row button, the list, ...) closes the panel, on the
        // KEY-UP. Agentmaster (TCM-K2): it closed on the key-down before. The close now gives the keyboard back
        // (to the terminal, after a tab's menu), and Windows delivers the rest of an Escape keystroke — its ESC
        // character — after the key-down: closing on the key-down handed that ESC to claude, which reads it as
        // an interrupt of a running turn. By the key-up the character has gone to the panel's own box, which
        // ignores it (the Specify prompt's rule, AgentModelPrompt.h; upstream's tab renamer closes on key-up
        // for the same reason).
        // Both hooks are handledEventsToo: the name box marks its Escape (and Enter) key-down Handled, and a key
        // the box or a row button handles must still disarm. The pair acts only on an Escape whose key-DOWN it
        // saw itself, so a key-up whose key-down happened before the panel opened never closes it.
        _tagEditorCard.AddHandler(
            UIElement::KeyDownEvent(),
            winrt::box_value(WUX::Input::KeyEventHandler{ [weak = get_weak()](const IInspectable&, const WUX::Input::KeyRoutedEventArgs& e) {
                const auto page = weak.get();
                if (!page)
                {
                    return;
                }
                // Any other key-down disarms: the next key-up must belong to the key that went down last.
                page->_tagEditorEscArmed = e.Key() == VirtualKey::Escape;
                if (page->_tagEditorEscArmed)
                {
                    e.Handled(true);
                }
            } }),
            true /* handledEventsToo */);
        _tagEditorCard.AddHandler(
            UIElement::KeyUpEvent(),
            winrt::box_value(WUX::Input::KeyEventHandler{ [weak = get_weak()](const IInspectable&, const WUX::Input::KeyRoutedEventArgs& e) {
                const auto page = weak.get();
                if (!page || e.Key() != VirtualKey::Escape || !page->_tagEditorEscArmed)
                {
                    return; // not an Escape, or its key-down was not seen inside the open panel
                }
                page->_tagEditorEscArmed = false;
                // Set before acting: the close removes the focused element synchronously.
                e.Handled(true);
                try
                {
                    page->_CloseTagEditorPopup();
                }
                catch (...)
                {
                    // An exception escaping a XAML event handler can fail the whole app. Nothing to recover:
                    // the panel stays open, and a press outside it (or a tab switch) still closes it.
                    ::Agentmaster::AgentLogCaughtException(L"Tags panel: close on the Escape key-up");
                }
            } }),
            true /* handledEventsToo */);

        _tagEditorPopup = Windows::UI::Xaml::Controls::Primitives::Popup{};
        _tagEditorPopup.Child(_tagEditorCard);
        // Top/left aligned so HorizontalOffset/VerticalOffset are root-relative (the path-picker /
        // Sessions range-popup recipe).
        _tagEditorPopup.HorizontalAlignment(HorizontalAlignment::Left);
        _tagEditorPopup.VerticalAlignment(VerticalAlignment::Top);
        Grid::SetRow(_tagEditorPopup, 0);
        Grid::SetRowSpan(_tagEditorPopup, 3); // span the whole Root grid (tab row + infobars + content)
        Root().Children().Append(_tagEditorPopup);

        // Outside-press dismissal: ONE handledEventsToo hook on Root() (registered once, inert while
        // the panel is closed). A press whose source chain reaches the card is INSIDE (keep open);
        // anything else — terminal, tab strip, toolbar — closes it. Popup open/close is not a tree
        // mutation, so the synchronous close inside a pointer handler is safe (AgentTipHelpers doc).
        if (!_tagEditorOutsideHooked)
        {
            _tagEditorOutsideHooked = true;
            Root().AddHandler(
                UIElement::PointerPressedEvent(),
                winrt::box_value(WUX::Input::PointerEventHandler{ [weak = get_weak()](const IInspectable&, const WUX::Input::PointerRoutedEventArgs& e) {
                    const auto page = weak.get();
                    if (!page || !page->_tagEditorPopup || !page->_tagEditorPopup.IsOpen())
                    {
                        return;
                    }
                    auto d = e.OriginalSource().try_as<DependencyObject>();
                    while (d)
                    {
                        if (const auto b = d.try_as<Border>(); b && b == page->_tagEditorCard)
                        {
                            return; // pressed inside the card — keep it open
                        }
                        d = VisualTreeHelper::GetParent(d);
                    }
                    page->_CloseTagEditorPopup();
                } }),
                true /* handledEventsToo — tab items / the terminal handle their presses */);
        }
    }

    // Re-list the GLOBAL tag universe with this session's on/off state per row. Each row =
    // [✓?][bookmark ribbon][name][· sessionCount], sorted by max(session activity) desc
    // (CollectGlobalTags — activity from the shared registry: the max of the hook-driven
    // lastActivityUnixMs and the transcript-derived convLastActivityUnixMs). Click toggles the
    // tag on the session being edited. Also refreshes the cached universe the per-keystroke
    // cap check reads (_tagEditorUniverse — never re-scan the store dir on TextChanged).
    //
    // Agentmaster (tags perf, 2026-10-10) — what this costs now, and why it has two outcomes.
    // It runs on the UI thread at every open of the panel and after every toggle, add and delete. It
    // used to (1) deep-copy the WHOLE registry for one number per session (Snapshot: 1,614 records and
    // 7.1 million characters of queued-prompt text on the release profile) and (2) open and parse EVERY
    // session-store file to find the tagged ones (2,181 files: ~85 ms each time, measured with a warm
    // disk cache; the user reported more than 5 s for the first open — not measured, a cold disk cache
    // is the likely reason). Now:
    //   - the store is WARM (this process has read the whole directory once — normally the engine's
    //     start-up warm-up): one directory listing (LoadAllSessionTags through the store's scan cache,
    //     ~5 ms for those 2,181 records) and one lean registry read for the tagged sessions only
    //     (HeadlinesOf). The list is built and _tagEditorUniverseReady is true.
    //   - the store is COLD (the panel opened before that first read finished): the UI thread does NOT
    //     read it. The list shows one "Loading tags…" line, _tagEditorUniverseReady is false — which
    //     keeps the "+" and Enter from adding anything (see _UpdateTagEditorAddState) — and
    //     _WarmTagStoreThenRefresh reads the store on a pool thread and calls this function again.
    // Returns nothing. UI thread only.
    // Throws: what the XAML row build throws, and std::bad_alloc; every caller runs it from a dispatcher
    // callback, where the framework reports it.
    void TerminalPage::_RebuildTagEditorList()
    {
        if (!_tagEditorList)
        {
            return;
        }
        _tagEditorList.Children().Clear();

        if (!::Agentmaster::SessionStoreScanIsWarm())
        {
            // COLD: every record file would be opened here, on the UI thread. Show a placeholder and let a
            // pool thread do it. The universe is unknown until then, so nothing may be added: an add that
            // took a name for NEW when it already exists would recolor that tag with the random pre-pick
            // and could pass the tag limit.
            _tagEditorUniverse.clear();
            _tagEditorUniverseReady = false;
            TextBlock loading;
            loading.Text(L"Loading tags\x2026");
            loading.FontSize(11);
            loading.Opacity(0.6);
            _tagEditorList.Children().Append(loading);
            if (_tagEditorCount)
            {
                _tagEditorCount.Text(L""); // the "K of N tags" count is unknown until the store is read
            }
            _WarmTagStoreThenRefresh();
            return;
        }

        // Every tagged session, through the scan cache: a directory listing, and only a record that
        // changed since the last read is opened.
        const auto tagsBySession = ::Agentmaster::LoadAllSessionTags();
        // Activity ranks the tags (most recently active first) and picks each tag's display casing. Only
        // the sessions that CARRY a tag can contribute, so only they are asked for — a handful of
        // headlines, where Snapshot() copied every record of the registry with its whole prompt queue.
        std::unordered_map<std::wstring, int64_t> activity;
        if (_sessionRegistry && !tagsBySession.empty())
        {
            std::vector<std::wstring> carriers;
            carriers.reserve(tagsBySession.size());
            for (const auto& entry : tagsBySession)
            {
                carriers.push_back(entry.first);
            }
            for (const auto& headline : _sessionRegistry->HeadlinesOf(carriers))
            {
                activity[headline.id] = headline.lastActivityUnixMs;
            }
        }
        // The universe = every session's tags ∪ the durable KNOWN-TAG registry (tags.json), so a tag
        // whose last carrier was untagged stays listed at ·0 — re-appliable — until its row's ✕
        // explicitly deletes it (tag removal is deliberate, never a side effect of an untag).
        _tagEditorUniverse = ::Agentmaster::CollectGlobalTags(tagsBySession, activity, ::Agentmaster::LoadKnownTags());
        _tagEditorUniverseReady = true;
        const auto storedColors = ::Agentmaster::LoadAllTagColors(); // picker-chosen colors (hash fallback per row)

        std::unordered_set<std::wstring> mine; // folded — this session's tags
        for (const auto& t : ::Agentmaster::GetSessionTags(_tagEditorSessionId))
        {
            mine.insert(::Agentmaster::FoldTagName(t));
        }

        if (_tagEditorUniverse.empty())
        {
            TextBlock none;
            none.Text(L"No tags yet \x2014 type a name above and press +.");
            none.FontSize(11);
            none.Opacity(0.6);
            none.TextWrapping(TextWrapping::Wrap);
            _tagEditorList.Children().Append(none);
        }
        for (const auto& info : _tagEditorUniverse)
        {
            const bool on = mine.count(::Agentmaster::FoldTagName(info.name)) > 0;

            Button row;
            row.HorizontalAlignment(HorizontalAlignment::Stretch);
            // Stretch (not Left): the content is a Grid whose star column pins the ✕ delete button
            // to the row's RIGHT edge on a 0-carrier tag; the name stack left-aligns inside col 0.
            row.HorizontalContentAlignment(HorizontalAlignment::Stretch);
            row.Background(SolidColorBrush{ winrt::Windows::UI::Colors::Transparent() });
            row.BorderThickness(Thickness{ 0, 0, 0, 0 });
            row.Padding(Thickness{ 6, 3, 6, 3 });

            StackPanel h;
            h.Orientation(Orientation::Horizontal);
            h.Spacing(6);
            h.HorizontalAlignment(HorizontalAlignment::Left);

            TextBlock check; // reserves its slot either way, so names align on/off
            check.Text(on ? winrt::hstring{ L"\x2713" } : winrt::hstring{ L" " });
            check.Width(14);
            h.Children().Append(check);

            Windows::UI::Xaml::Shapes::Polygon ribbon; // the same 6x9 bookmark the tab header wears
            ribbon.Points().Append(winrt::Windows::Foundation::Point{ 0.0f, 0.0f });
            ribbon.Points().Append(winrt::Windows::Foundation::Point{ 6.0f, 0.0f });
            ribbon.Points().Append(winrt::Windows::Foundation::Point{ 6.0f, 9.0f });
            ribbon.Points().Append(winrt::Windows::Foundation::Point{ 3.0f, 6.3f });
            ribbon.Points().Append(winrt::Windows::Foundation::Point{ 0.0f, 9.0f });
            ribbon.Fill(SolidColorBrush{ ResolveTagDisplayColor(info.name, storedColors) });
            ribbon.Stroke(SolidColorBrush{ winrt::Windows::UI::Colors::Black() });
            ribbon.StrokeThickness(0.75);
            ribbon.VerticalAlignment(VerticalAlignment::Center);
            h.Children().Append(ribbon);

            TextBlock name;
            name.Text(winrt::hstring{ info.name });
            name.VerticalAlignment(VerticalAlignment::Center);
            name.Opacity(on ? 1.0 : 0.85);
            h.Children().Append(name);

            TextBlock count; // how many sessions carry it — the tag's "weight"
            count.Text(winrt::hstring{ L"\x00B7 " + std::to_wstring(info.sessionCount) });
            count.FontSize(11);
            count.Opacity(0.5);
            count.VerticalAlignment(VerticalAlignment::Center);
            h.Children().Append(count);

            const winrt::hstring tagName{ info.name };

            // Row content: [ check·ribbon·name·count ......... (✕) ] — the ✕ DELETE button appears
            // ONLY on a 0-carrier tag (removal is a big deal: while any session carries the tag it
            // cannot be deleted, only untagged; once nothing carries it, this ✕ is the ONE removal
            // path — an untag alone no longer vanishes it from the list).
            Grid rowGrid;
            {
                ColumnDefinition c0;
                c0.Width(GridLength{ 1, GridUnitType::Star });
                ColumnDefinition c1;
                c1.Width(GridLength{ 0, GridUnitType::Auto });
                rowGrid.ColumnDefinitions().Append(c0);
                rowGrid.ColumnDefinitions().Append(c1);
            }
            Grid::SetColumn(h, 0);
            rowGrid.Children().Append(h);
            if (info.sessionCount == 0)
            {
                Button del; // a Button INSIDE the row Button: the inner click never fires the row toggle
                del.Content(winrt::box_value(winrt::hstring{ L"\x2715" }));
                del.FontSize(10);
                del.Padding(Thickness{ 4, 0, 4, 1 });
                del.Margin(Thickness{ 8, 0, 0, 0 });
                del.Background(SolidColorBrush{ winrt::Windows::UI::Colors::Transparent() });
                del.BorderThickness(Thickness{ 0, 0, 0, 0 });
                del.Opacity(0.55);
                del.VerticalAlignment(VerticalAlignment::Center);
                AgentSetTip(del, winrt::hstring{ L"Delete tag \x201C" + info.name + L"\x201D \x2014 no session carries it anymore. This removes the name from the tag list (its color is remembered if you ever re-create it)." }, kTagPanelTipDelay);
                del.Click([weak = get_weak(), tagName](auto&&, auto&&) {
                    if (const auto page = weak.get())
                    {
                        // Defer — the delete rebuilds this very list (a tree mutation under the click).
                        page->Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak, tagName]() {
                            if (const auto p = weak.get())
                            {
                                p->_RemoveGlobalTag(std::wstring{ tagName });
                            }
                        });
                    }
                });
                Grid::SetColumn(del, 1);
                rowGrid.Children().Append(del);
            }

            row.Content(rowGrid);
            AgentSetTip(row, winrt::hstring{ (on ? L"Remove tag \x201C" + info.name + L"\x201D from this session" : L"Tag this session \x201C" + info.name + L"\x201D") }, kTagPanelTipDelay);
            row.Click([weak = get_weak(), tagName](auto&&, auto&&) {
                if (const auto page = weak.get())
                {
                    // Defer — the toggle rebuilds this very list (a tree mutation under the click).
                    page->Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak, tagName]() {
                        if (const auto p = weak.get())
                        {
                            p->_ToggleSessionTag(p->_tagEditorSessionId, std::wstring{ tagName });
                        }
                    });
                }
            });
            _tagEditorList.Children().Append(row);
        }

        if (_tagEditorCount)
        {
            const uint32_t cap = ::Agentmaster::ClampMaxTags(_appSettings.maxTags);
            _tagEditorCount.Text(winrt::hstring{ std::to_wstring(_tagEditorUniverse.size()) + L" of " + std::to_wstring(cap) + L" tags" });
        }
    }

    // TextChanged: show the "+" only when the box holds a usable (normalized non-empty) name, and
    // gate it — disabled + a hint — when that name is NEW while the universe already sits at the
    // cap. Reads the CACHED universe (no store-dir scan per keystroke).
    // While the universe is still LOADING (_tagEditorUniverseReady false — the store was cold when the
    // panel opened, _RebuildTagEditorList), the "+" stays hidden and the hint says so: whether the typed
    // name is new or existing, and whether the limit is reached, cannot be known yet. The load's
    // completion calls this again (_OnTagStoreWarm), so the "+" appears by itself for a name typed
    // meanwhile.
    void TerminalPage::_UpdateTagEditorAddState()
    {
        if (!_tagEditorBox || !_tagEditorAddBtn)
        {
            return;
        }
        const std::wstring name = ::Agentmaster::NormalizeTagName(std::wstring{ _tagEditorBox.Text() });
        if (name.empty())
        {
            _tagEditorAddBtn.Visibility(Visibility::Collapsed);
            if (_tagEditorHint)
            {
                _tagEditorHint.Visibility(Visibility::Collapsed);
            }
            return;
        }
        if (!_tagEditorUniverseReady)
        {
            _tagEditorAddBtn.Visibility(Visibility::Collapsed);
            if (_tagEditorHint)
            {
                _tagEditorHint.Text(L"Loading the tag list\x2026 you can add this tag in a moment.");
                _tagEditorHint.Visibility(Visibility::Visible);
            }
            return;
        }
        const std::wstring folded = ::Agentmaster::FoldTagName(name);
        bool exists = false;
        for (const auto& info : _tagEditorUniverse)
        {
            if (::Agentmaster::FoldTagName(info.name) == folded)
            {
                exists = true;
                break;
            }
        }
        const uint32_t cap = ::Agentmaster::ClampMaxTags(_appSettings.maxTags);
        const bool blocked = !exists && _tagEditorUniverse.size() >= cap;
        _tagEditorAddBtn.Visibility(Visibility::Visible);
        _tagEditorAddBtn.IsEnabled(!blocked);
        if (_tagEditorHint)
        {
            if (blocked)
            {
                _tagEditorHint.Text(winrt::hstring{ L"Tag limit reached (" + std::to_wstring(cap) + L"). Untag it everywhere to retire a tag, or raise the limit in Settings \x2192 Max bookmark tags." });
            }
            _tagEditorHint.Visibility(blocked ? Visibility::Visible : Visibility::Collapsed);
        }
    }

    // Select a picker color (an explicit swatch tap, or the random pre-pick): remember the hex +
    // whether the USER chose it, ring the matching swatch white, and paint the "+" button with the
    // pick (contrast-inked) so the upcoming add's color is visible right where it commits. Brush
    // flips only — no tree mutation, safe inside pointer dispatch.
    void TerminalPage::_SelectTagEditorColor(const std::wstring& hex, bool userPicked)
    {
        _tagEditorPickedHex = hex;
        _tagEditorUserPicked = userPicked;
        if (_tagEditorSwatchRow)
        {
            for (const auto& child : _tagEditorSwatchRow.Children())
            {
                if (const auto sw = child.try_as<Border>())
                {
                    bool isPicked = false;
                    if (const auto tagged = sw.Tag().try_as<winrt::hstring>())
                    {
                        isPicked = std::wstring{ *tagged } == hex;
                    }
                    sw.BorderBrush(SolidColorBrush{ isPicked ? winrt::Windows::UI::Colors::White() : winrt::Windows::UI::Colors::Transparent() });
                }
            }
        }
        if (_tagEditorAddBtn)
        {
            const auto c = ParseArgbHexColor(hex, TagPaletteColor(0));
            _tagEditorAddBtn.Background(SolidColorBrush{ c });
            _tagEditorAddBtn.Foreground(SolidColorBrush{ BackgroundIsLight(c) ? winrt::Windows::UI::Colors::Black() : winrt::Windows::UI::Colors::White() });
        }
    }

    // Roll a fresh RANDOM pre-pick (panel open + after every added tag — the request's "prepicked
    // random on open and after every new tag added"). Always moves OFF the current pick so a
    // just-consumed color visibly hands over to the next one; the pick is non-explicit
    // (_tagEditorUserPicked=false), so the roulette can never recolor an existing tag.
    void TerminalPage::_RandomizeTagEditorColor()
    {
        static uint64_t rngState = ::GetTickCount64() | 1; // process-wide; quality is irrelevant here
        rngState = rngState * 6364136223846793005ULL + 1442695040888963407ULL;
        size_t idx = static_cast<size_t>((rngState >> 33) % kTagPaletteSize);
        if (!_tagEditorPickedHex.empty() && FormatArgbHexColor(TagPaletteColor(idx)) == _tagEditorPickedHex)
        {
            idx = (idx + 1) % kTagPaletteSize;
        }
        _SelectTagEditorColor(FormatArgbHexColor(TagPaletteColor(idx)), false);
    }

    // The "+" / Enter: add the typed tag to the session being edited. An existing name (case-
    // insensitive) just APPLIES it — reusing the canonical stored casing — while a NEW name is
    // cap-gated (the "+" is already disabled then; this re-check is the belt for a stale cache).
    // Refused while the tag universe is still loading (_tagEditorUniverseReady false): Enter can reach
    // this while the "+" is hidden, and with an empty universe every name would read as NEW — an
    // existing tag would then be recolored with the random pre-pick and re-registered under the typed
    // casing, and the limit could be passed. The typed text is kept, so Enter works once the list is in.
    void TerminalPage::_CommitTagEditorAdd()
    {
        if (_tagEditorSessionId.empty() || !_tagEditorBox)
        {
            return;
        }
        if (!_tagEditorUniverseReady)
        {
            _UpdateTagEditorAddState(); // shows "Loading the tag list…" for the typed name
            return;
        }
        const std::wstring name = ::Agentmaster::NormalizeTagName(std::wstring{ _tagEditorBox.Text() });
        if (name.empty())
        {
            return;
        }
        const std::wstring folded = ::Agentmaster::FoldTagName(name);
        bool exists = false;
        std::wstring canonical = name;
        for (const auto& info : _tagEditorUniverse)
        {
            if (::Agentmaster::FoldTagName(info.name) == folded)
            {
                exists = true;
                canonical = info.name; // reuse the established casing — one tag, one spelling
                break;
            }
        }
        const uint32_t cap = ::Agentmaster::ClampMaxTags(_appSettings.maxTags);
        if (!exists && _tagEditorUniverse.size() >= cap)
        {
            _UpdateTagEditorAddState(); // re-assert the hint; never create past the cap
            return;
        }
        if (::Agentmaster::AddSessionTag(_tagEditorSessionId, canonical))
        {
            // A created tag enters the durable KNOWN-TAG registry (tags.json), so later untagging
            // its last carrier leaves it listed at ·0 (re-appliable) instead of vanishing — only
            // the tag row's ✕ deletes it (removal is deliberate).
            if (!exists)
            {
                ::Agentmaster::RegisterKnownTag(canonical);
            }
            // The picker's color: a NEW tag always takes the current pick (the random pre-pick IS
            // the color shown on the "+" the user just pressed); an EXISTING tag is recolored only
            // by an EXPLICIT swatch pick this open — the deliberate recolor path — never by the
            // roulette. Stored BEFORE the badge refresh so the new spec resolves it.
            const bool recolorExisting = exists && _tagEditorUserPicked;
            if (!_tagEditorPickedHex.empty() && (!exists || recolorExisting))
            {
                ::Agentmaster::SetTagColor(canonical, _tagEditorPickedHex);
                if (recolorExisting)
                {
                    // Nav audit: the deliberate recolor of an EXISTING tag (an explicit swatch pick;
                    // a NEW tag's color is part of its `tag add` creation line).
                    ::Agentmaster::LogNav(L"tag recolor \"" + canonical + L"\" " + _tagEditorPickedHex);
                }
            }
            // Nav audit: the user tagged a session from the Tags panel ((new) == this name just
            // entered the global universe).
            ::Agentmaster::LogNav(L"tag add \"" + canonical + L"\" sid=" + ::Agentmaster::ShortId(_tagEditorSessionId) + (exists ? L"" : L" (new)"));
            if (recolorExisting)
            {
                _RefreshAllTabTags(); // other hosted sessions may carry the recolored tag
            }
            else
            {
                _RefreshTabTags(_tagEditorSessionId);
            }
            // Sessions page live-sync (the _ToggleSessionTag idiom): reflect the new tag into an
            // open page's cache now (a map write); its chips + table, the Triage-Board cards' ribbons
            // (tags never notify the registry) and the side panel's cards (whose ribbons ride the title
            // band's top-right corner — a recolor too) are repainted a moment later, after this panel's
            // own list — see _QueueTagSurfacesRefresh.
            _sessionsTags[_tagEditorSessionId] = ::Agentmaster::GetSessionTags(_tagEditorSessionId);
            _QueueTagSurfacesRefresh(_tagEditorSessionId, recolorExisting);
            _RandomizeTagEditorColor(); // hand the picker a fresh random color for the NEXT add
        }
        _tagEditorBox.Text(L"");
        _RebuildTagEditorList();
        _UpdateTagEditorAddState();
    }

    // Toggle one tag on a session (the panel's row click): remove when it carries it, else add.
    // Durable (SessionStore) + instant on this window's tab badges + the open panel.
    void TerminalPage::_ToggleSessionTag(const std::wstring& sessionId, const std::wstring& tag)
    {
        if (sessionId.empty() || tag.empty())
        {
            return;
        }
        const std::wstring folded = ::Agentmaster::FoldTagName(::Agentmaster::NormalizeTagName(tag));
        bool has = false;
        for (const auto& t : ::Agentmaster::GetSessionTags(sessionId))
        {
            if (::Agentmaster::FoldTagName(t) == folded)
            {
                has = true;
                break;
            }
        }
        if (has)
        {
            // Untagging must never vanish the tag from the universe (removal is a big deal — only
            // the tag row's ✕ deletes): make sure it's in the durable registry BEFORE the remove,
            // which also self-heals pre-registry tags at the one moment the derived union could
            // lose them (this session might be the last carrier).
            ::Agentmaster::RegisterKnownTag(tag);
        }
        const bool changed = has ? ::Agentmaster::RemoveSessionTag(sessionId, tag) : ::Agentmaster::AddSessionTag(sessionId, tag);
        if (changed)
        {
            // Nav audit: the panel's row toggle (add == applying an existing global tag here).
            ::Agentmaster::LogNav((has ? L"tag remove \"" : L"tag add \"") + tag + L"\" sid=" + ::Agentmaster::ShortId(sessionId));
            _RefreshTabTags(sessionId);
            // Sessions page live-sync (the _ToggleSessionFavorite idiom): keep an open page's tag
            // cache in step without a re-gather (a map write, done now). Its header chips + table, the
            // Triage-Board cards' ribbons (tags never notify the registry) and the side panel's cards
            // (whose ribbons ride the title band's top-right corner) are repainted a moment later, after
            // this panel's own list — see _QueueTagSurfacesRefresh.
            auto tags = ::Agentmaster::GetSessionTags(sessionId);
            if (tags.empty())
            {
                _sessionsTags.erase(sessionId);
            }
            else
            {
                _sessionsTags[sessionId] = std::move(tags);
            }
            _QueueTagSurfacesRefresh(sessionId, false /* a toggle never changes a color */);
        }
        if (_tagEditorPopup && _tagEditorPopup.IsOpen())
        {
            _RebuildTagEditorList();
            _UpdateTagEditorAddState();
        }
    }

    // The tag-list row's ✕ (rendered only on a 0-carrier tag): EXPLICITLY delete the tag. This is
    // the ONE removal path — untagging a tag's last session keeps it listed (·0) on purpose. Only
    // the registry entry is dropped: if a session gained the tag meanwhile (another window), the
    // derived union keeps it alive — a carried tag can never be deleted. Its tag-colors.json entry
    // is kept (a re-created tag REGAINS its color — the documented feature); the freed name also
    // frees a slot under the AppSettings::maxTags cap.
    void TerminalPage::_RemoveGlobalTag(const std::wstring& tag)
    {
        if (tag.empty())
        {
            return;
        }
        ::Agentmaster::UnregisterKnownTag(tag);
        // Nav audit: the deliberate tag deletion (distinct from a per-session "tag remove").
        ::Agentmaster::LogNav(L"tag delete \"" + tag + L"\"");
        if (_tagEditorPopup && _tagEditorPopup.IsOpen())
        {
            _RebuildTagEditorList();
            _UpdateTagEditorAddState();
        }
    }

    // Agentmaster (tags perf, 2026-10-10): how long after the LAST tag edit the OTHER tag surfaces of
    // this window are repainted (_QueueTagSurfacesRefresh). Long enough for the Tags panel's own list to
    // be laid out and drawn first — two to three frames — and short enough to read as "at once".
    static constexpr std::chrono::milliseconds kTagSurfacesRefreshDelay{ 40 };

    // Agentmaster (tags perf, 2026-10-10): a tag was added to, removed from or recolored on a session
    // from this window's Tags panel — repaint the OTHER surfaces of this window that show tags: the
    // Sessions page (chips + the row), the Triage Board (card ribbons + chips) and the side panel's
    // cards. NOT the session's tab badges (the caller repaints those at once — one cheap write) and not
    // the panel's own list (the caller rebuilds it right after this call).
    // Why later, and not inline as before: these repaints ran BEFORE the panel's own list was rebuilt,
    // so a click on a tag row showed its check mark only after the board (rebuilt whole while the
    // Manager is on screen) and the Sessions table (re-rendered whole) were done. Now the panel answers
    // the click first, and the rest follows ~40 ms after the last edit (kTagSurfacesRefreshDelay).
    // A burst of edits is repainted ONCE: each call restarts the timer and adds to the pending set.
    //   sessionId - the session whose tags changed (remembered for the Sessions page's one-row update).
    //   recolored - true when an existing tag's COLOR changed: every surface must then repaint every
    //               carrier of that tag, not only this session.
    // UI thread only. Never throws: if the timer cannot be armed, the repaint runs at once instead (the
    // surfaces must not stay stale), and that failure is logged (Rule #18).
    void TerminalPage::_QueueTagSurfacesRefresh(const std::wstring& sessionId, const bool recolored)
    {
        try
        {
            if (!sessionId.empty())
            {
                _tagSurfacesPendingIds.insert(sessionId);
            }
            _tagSurfacesPendingRecolor = _tagSurfacesPendingRecolor || recolored;
            if (!_tagSurfacesTimer)
            {
                _tagSurfacesTimer = WUX::DispatcherTimer{};
                _tagSurfacesTimer.Interval(kTagSurfacesRefreshDelay);
                _tagSurfacesTimer.Tick([weak = get_weak()](const winrt::Windows::Foundation::IInspectable& sender, auto&&) {
                    // One-shot. Stopped through the SENDER, so a timer that outlived its page (the page
                    // died between the arm and this tick) still stops instead of ticking forever.
                    if (const auto timer = sender.try_as<WUX::DispatcherTimer>())
                    {
                        timer.Stop();
                    }
                    if (const auto page = weak.get())
                    {
                        page->_RunTagSurfacesRefresh();
                    }
                });
            }
            _tagSurfacesTimer.Stop();
            _tagSurfacesTimer.Start(); // restart: a burst of edits is repainted once, after the last one
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_QueueTagSurfacesRefresh: arm the repaint timer (repainting now instead)");
            _RunTagSurfacesRefresh();
        }
    }

    // The deferred repaint itself (the timer's tick, or _QueueTagSurfacesRefresh's fallback): take the
    // pending edits and repaint each surface. Each surface on its own — one that fails must not cost the
    // others their repaint — and none may throw out of a dispatcher callback.
    // UI thread only. Never throws (each step is contained and logged, Rule #18).
    void TerminalPage::_RunTagSurfacesRefresh()
    {
        std::unordered_set<std::wstring> sessionIds;
        bool recolored = false;
        try
        {
            sessionIds.swap(_tagSurfacesPendingIds);
            recolored = std::exchange(_tagSurfacesPendingRecolor, false);
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_RunTagSurfacesRefresh: take the pending edits");
        }
        try
        {
            _SessionsNoteTagsChanged(sessionIds, recolored); // chips + the changed rows (or one dirty flag while hidden)
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_RunTagSurfacesRefresh: the Sessions page");
        }
        try
        {
            _RefreshManagerBoardTags(); // Triage-Board card ribbons + chips (tags never notify the registry)
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_RunTagSurfacesRefresh: the Manager board");
        }
        _SidePanelNoteTagsChanged(); // the side panel's cards; contained in itself (it never throws)
    }

    // Agentmaster (tags perf, 2026-10-10): read the whole session store on a POOL thread, then refresh
    // the tag surface that waits for it. Called by the two UI-thread readers of "every tagged session" —
    // the Tags panel's list (_RebuildTagEditorList) and the tag hover panel (_FillTagHoverPanel) — when
    // the store is COLD: this process has not yet read the whole directory, so the read would open every
    // record file (2,181 on the release profile) on the UI thread. That read was the freeze the user
    // reported at the first open of the Tags panel (more than 5 s).
    // Normally the engine's start-up warm-up (Engine.cpp) has finished long before a panel opens and
    // this never runs. It covers a panel opened in the first seconds of a run, and a warm-up that failed.
    // One pass at a time per window: a second call while one is in flight returns at once (the pass in
    // flight refreshes both surfaces when it lands).
    // Holds NO strong page reference across the pool hop: if the window closes meanwhile, its last
    // reference must never be released on a pool thread (the fire_and_forget teardown Gotcha). The
    // in-flight flag is a shared atomic for the same reason — re-armed on every exit without touching
    // the page.
    // Never throws (a fire_and_forget must not: an escape is std::terminate): the pass and the hop back
    // are contained and logged (Rule #18). After a FAILED pass nothing is refreshed — the surface keeps
    // its "Loading" line rather than retrying in a loop; the next open of the panel tries again.
    winrt::fire_and_forget TerminalPage::_WarmTagStoreThenRefresh()
    {
        const auto inFlight = _tagStoreWarmInFlight;
        if (inFlight->exchange(true))
        {
            co_return; // a pass is already running for this window
        }
        // Re-arm on EVERY exit, from whichever thread the coroutine ends on. Captures the shared flag only.
        auto rearm = wil::scope_exit([inFlight]() noexcept { inFlight->store(false); });
        const auto weakThis{ get_weak() };
        const auto dispatcher{ Dispatcher() };
        try
        {
            co_await winrt::resume_background();

            bool warmed = false;
            try
            {
                const uint64_t startedAt = ::GetTickCount64();
                const uint64_t readsBefore = ::Agentmaster::SessionStoreRecordFileReads();
                const size_t records = ::Agentmaster::WarmSessionStore();
                warmed = true;
                // One line per cold load: it is the evidence that a panel had to wait, and for how long.
                ::Agentmaster::AppendStateLog(L"hooks.log",
                                              L"[tags] the session store was not read yet when a tag panel opened: read off the UI thread, " +
                                                  std::to_wstring(records) + L" record(s), " +
                                                  std::to_wstring(::Agentmaster::SessionStoreRecordFileReads() - readsBefore) + L" file read(s), " +
                                                  std::to_wstring(::GetTickCount64() - startedAt) + L" ms\n");
            }
            catch (...)
            {
                // Contained on the pool thread, so the hop below still runs and the flag is re-armed.
                ::Agentmaster::AgentLogCaughtException(L"_WarmTagStoreThenRefresh: the store pass");
            }

            co_await wil::resume_foreground(dispatcher);
            const auto self{ weakThis.get() };
            if (!self)
            {
                co_return; // the window is gone
            }
            rearm.reset(); // BEFORE the refresh: a surface that is still cold must be able to ask again
            if (warmed)
            {
                self->_OnTagStoreWarm();
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_WarmTagStoreThenRefresh");
        }
    }

    // The store has just been read (_WarmTagStoreThenRefresh, back on the UI thread): fill whichever tag
    // surface was showing a "Loading" line. A surface that closed meanwhile is simply skipped — its next
    // open finds the store warm.
    // UI thread only. Never throws: it runs inside a fire_and_forget; each surface is contained (Rule #18).
    void TerminalPage::_OnTagStoreWarm()
    {
        try
        {
            if (_tagEditorPopup && _tagEditorPopup.IsOpen())
            {
                _RebuildTagEditorList(); // now the warm path: the real list, and the universe is ready
                _UpdateTagEditorAddState(); // a name typed while loading gets its "+" now
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_OnTagStoreWarm: the Tags panel");
        }
        try
        {
            if (_tagHoverLoading && _tagHoverPopup && _tagHoverPopup.IsOpen() && _tagHoverBody && !_tagHoverPendingTag.empty())
            {
                // Refill only — the panel stays where it is. Its anchor (a ribbon) may have left the tree
                // while the store loaded, and placing against a dead anchor would throw the panel into
                // the window's corner.
                _FillTagHoverPanel();
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_OnTagStoreWarm: the tag hover panel");
        }
    }

    // Dismiss the panel (the Escape key-up / a press outside the card / a tab switch). Idempotent: on a
    // panel that is closed, or was never built, it only clears the session id and the Escape arm. So the
    // call that every tab selection makes (_ApplyAgentTabSelection) costs a few checks.
    // The panel's tooltips end with the panel: an open tooltip closes now, and a tooltip that still
    // waits out its rest (kTagPanelTipDelay, 3 s) is cancelled. The comment in the body says why.
    // Agentmaster (TCM-K2): the keyboard goes back when the panel held it. The panel is a plain Popup:
    // closing it with the focus inside only removes the focused box, and the focus manager then moves the
    // focus to whatever it finds next in the window (AgentPanelFocus.h, fact 3), so Escape left the
    // keyboard somewhere arbitrary. It now goes to where it was before the panel opened
    // (_tagEditorReturnFocus), or to the current tab. A close the panel did NOT hold the keyboard for
    // moves no focus: an outside press already focused what it hit (the terminal, a button), and a tab
    // switch already focused the new tab.
    // Parameters: none. Returns: nothing. UI thread only.
    // Exceptions: the tooltip and keyboard steps never throw (a failure is logged, and the panel closes
    // all the same). Popup::IsOpen is not guarded here, as before: what it throws goes to the caller.
    void TerminalPage::_CloseTagEditorPopup()
    {
        // An Escape held across the close must not act on its release in a later panel.
        _tagEditorEscArmed = false;
        if (_tagEditorPopup && _tagEditorPopup.IsOpen())
        {
            // End the panel's tooltips BEFORE the panel leaves the tree. A tooltip here opens only after
            // kTagPanelTipDelay (3 s) of rest, so a wait is often still pending when the panel closes
            // while the pointer rests on a control (Esc, or a tab switch from the keyboard). The close
            // may deliver no PointerExited to that control, and that event is what cancels a wait.
            //  - While the panel STAYS closed, the pending wait does no harm: the tip host opens a tooltip
            //    only on a control that is in the live tree, and the content of a closed popup is not.
            //  - But the name box, the "+" and the color swatches are built ONCE, and the next open shows
            //    them again. A wait that is armed on one of them would then end on the REOPENED panel
            //    and open its tooltip there, with the pointer somewhere else. That tooltip would stay
            //    until the pointer entered and left the control, another tooltip opened, or the panel
            //    closed.
            // An OPEN tooltip closes here too. Without this step it stays on screen until the host's 1 s
            // watchdog sees that its owner left the tree.
            // AgentCloseTipsIn is the tip helpers' call for a host that is about to be hidden. It cancels
            // the UI thread's pending open (wherever that open is armed; the next pointer move over a
            // control with a tooltip arms it again) and closes an open tooltip that belongs to a control
            // below the card. It stops a timer and closes a ToolTip. Neither is a tree mutation, so the
            // step is safe inside the outside-press pointer handler and the Esc key handlers.
            // Contained (Rule #18): a tooltip must never keep the panel open or break a tab switch.
            try
            {
                if (_tagEditorCard)
                {
                    AgentCloseTipsIn(_tagEditorCard);
                }
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"_CloseTagEditorPopup: end the panel's tooltips");
            }
            // Agentmaster (TCM-K2): asked BEFORE the close — the close moves the focus at once, and the answer
            // is lost after it. noexcept: a failure answers "no" (logged), and the close moves no focus.
            const bool heldKeyboard = AgentPanelHoldsKeyboard(Root().XamlRoot(), _tagEditorCard);
            _tagEditorPopup.IsOpen(false);
            if (heldKeyboard)
            {
                _ReturnKeyboardAfterPanel(_tagEditorReturnFocus, L"the Tags panel"); // noexcept
            }
        }
        _tagEditorReturnFocus = nullptr; // the next open captures its own target
        _tagEditorSessionId.clear();
    }

    // Agentmaster (TCM-K2): give the keyboard back after a Root()-parented panel that held it closed. The
    // declaration (TerminalPage.h) has the contract; this is the body.
    // The target is used only when it can take the focus NOW (Control::Focus answers false for an element
    // that left the live tree — a recycled board card, the content of a tab that is no longer on screen);
    // else the current tab gets the keyboard, the place GH#5750 sends it after a tab menu too. One [focus]
    // line in hooks.log names where it went, so a "my keys went somewhere else" report can be read back.
    void TerminalPage::_ReturnKeyboardAfterPanel(const winrt::weak_ref<winrt::Windows::UI::Xaml::Controls::Control>& target, std::wstring_view panelName) noexcept
    {
        try
        {
            if (const auto control = target.get())
            {
                if (control.Focus(FocusState::Programmatic))
                {
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[focus] " + std::wstring{ panelName } + L" closed: the keyboard went back to the element it came from (" + std::wstring{ winrt::get_class_name(control) } + L")\n");
                    return;
                }
            }
            // No usable target: the current tab (its terminal), or the Agent Manager page while it is on screen.
            _FocusCurrentTab(true);
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[focus] " + std::wstring{ panelName } + (_managerPageVisible ? L" closed: the keyboard went back to the Agent Manager page\n" : L" closed: the keyboard went back to the current tab\n"));
        }
        catch (...)
        {
            // The keyboard stays where the focus manager put it at the close; a click puts it anywhere.
            ::Agentmaster::AgentLogCaughtException(L"_ReturnKeyboardAfterPanel");
        }
    }

    // ==================================================================================
    // Agentmaster (bookmark tags): the rich TAG HOVER PANEL. Hovering a tab-header
    // bookmark badge opens a popup listing EVERY session carrying that tag — each row a
    // status dot (the Triage palette for a LIVE session; a hollow gray ring for a closed
    // one) + the session's title — and clicking a LIVE row JUMPS to its tab
    // (_ActivateClaudeSession — the cross-window activate). A popup rather than a ToolTip
    // because a tooltip can never take clicks (AgentSetTip's are hit-test-invisible by
    // design). Hover-intent timers give it tooltip ergonomics without the flash: a ~160ms
    // open delay (panning the strip opens nothing) and a ~300ms grace close that
    // panel-enter cancels (the pointer can cross the badge->panel gap) — the Sessions
    // range-popup recipe.
    // ==================================================================================

    // Badge enter (via Tab <- TabHeaderControl): remember what to show, cancel any pending
    // grace close, and (re)arm the open delay. Re-entering another badge mid-delay simply
    // re-targets the pending tag. Runs INSIDE pointer-event dispatch, so it must not touch
    // the visual tree — it only creates the two timers (lazily; not tree work) and arms the
    // open delay; the popup's Root() append happens on the timer's clean dispatcher tick
    // (_ShowTagHoverPanelNow -> _EnsureTagHoverPopup), per the islands defer discipline.
    void TerminalPage::_OnTagBadgeHoverBegin(const winrt::hstring& tag, const WUX::UIElement& anchor)
    {
        if (tag.empty() || !anchor)
        {
            return;
        }
        if (!_tagHoverOpenTimer)
        {
            _tagHoverOpenTimer = WUX::DispatcherTimer{};
            _tagHoverOpenTimer.Interval(std::chrono::milliseconds{ 160 });
            _tagHoverOpenTimer.Tick([weak = get_weak()](auto&&, auto&&) {
                if (const auto page = weak.get())
                {
                    if (page->_tagHoverOpenTimer)
                    {
                        page->_tagHoverOpenTimer.Stop(); // one-shot
                    }
                    page->_ShowTagHoverPanelNow();
                }
            });
        }
        if (!_tagHoverCloseTimer)
        {
            _tagHoverCloseTimer = WUX::DispatcherTimer{};
            _tagHoverCloseTimer.Interval(std::chrono::milliseconds{ 300 });
            _tagHoverCloseTimer.Tick([weak = get_weak()](auto&&, auto&&) {
                if (const auto page = weak.get())
                {
                    if (page->_tagHoverCloseTimer)
                    {
                        page->_tagHoverCloseTimer.Stop(); // one-shot
                    }
                    page->_CloseTagHoverPopup();
                }
            });
        }
        _tagHoverPendingTag = tag;
        _tagHoverPendingAnchor = anchor;
        _tagHoverCloseTimer.Stop();
        _tagHoverOpenTimer.Stop();
        _tagHoverOpenTimer.Start(); // one-shot; restarts the delay on each badge enter
    }

    // Badge exit: a pending (not yet shown) panel is simply cancelled; an OPEN panel gets the
    // grace close — cancelled again if the pointer arrives on the panel itself.
    void TerminalPage::_OnTagBadgeHoverEnd()
    {
        if (_tagHoverOpenTimer)
        {
            _tagHoverOpenTimer.Stop();
        }
        if (_tagHoverPopup && _tagHoverPopup.IsOpen() && _tagHoverCloseTimer)
        {
            _tagHoverCloseTimer.Start();
        }
    }

    // Build the popup + card ONCE and parent it into Root() (the tag editor's recipe;
    // root-relative offsets). The card is the hover-keepalive boundary. Called only from the
    // open timer's tick (a clean dispatcher pass), never from inside pointer dispatch — the
    // Root() append is a tree mutation.
    void TerminalPage::_EnsureTagHoverPopup()
    {
        if (_tagHoverPopup)
        {
            return;
        }

        _tagHoverBody = StackPanel{};
        _tagHoverBody.Spacing(2);
        _tagHoverBody.MinWidth(220);
        _tagHoverBody.MaxWidth(360);

        ScrollViewer scroll; // a heavily-used tag can carry many sessions — bound the height
        scroll.MaxHeight(320);
        scroll.VerticalScrollBarVisibility(ScrollBarVisibility::Auto);
        scroll.Content(_tagHoverBody);

        _tagHoverCard = Border{};
        _tagHoverCard.RequestedTheme(ElementTheme::Dark); // Agentmaster surfaces are always dark
        _tagHoverCard.Background(SolidColorBrush{ winrt::Windows::UI::ColorHelper::FromArgb(0xFF, 0x26, 0x26, 0x26) });
        _tagHoverCard.BorderBrush(SolidColorBrush{ winrt::Windows::UI::ColorHelper::FromArgb(0xFF, 0x3A, 0x3A, 0x3A) });
        _tagHoverCard.BorderThickness(Thickness{ 1, 1, 1, 1 });
        _tagHoverCard.CornerRadius(winrt::Windows::UI::Xaml::CornerRadius{ 6, 6, 6, 6 });
        _tagHoverCard.Padding(Thickness{ 8, 6, 8, 6 });
        _tagHoverCard.Child(scroll);
        // The keepalive: entering the card cancels the grace close; leaving it re-arms it.
        _tagHoverCard.PointerEntered([weak = get_weak()](auto&&, auto&&) {
            if (const auto page = weak.get())
            {
                if (page->_tagHoverCloseTimer)
                {
                    page->_tagHoverCloseTimer.Stop();
                }
            }
        });
        _tagHoverCard.PointerExited([weak = get_weak()](auto&&, auto&&) {
            if (const auto page = weak.get())
            {
                if (page->_tagHoverCloseTimer)
                {
                    page->_tagHoverCloseTimer.Start();
                }
            }
        });

        _tagHoverPopup = Windows::UI::Xaml::Controls::Primitives::Popup{};
        _tagHoverPopup.Child(_tagHoverCard);
        _tagHoverPopup.HorizontalAlignment(HorizontalAlignment::Left);
        _tagHoverPopup.VerticalAlignment(VerticalAlignment::Top);
        Grid::SetRow(_tagHoverPopup, 0);
        Grid::SetRowSpan(_tagHoverPopup, 3); // span the whole Root grid
        Root().Children().Append(_tagHoverPopup);
    }

    // The hover panel's CONTENT: gather every session carrying the pending tag (the durable store —
    // one scan on hover, not per tick) and render the header + the rows into _tagHoverBody. LIVE
    // sessions first (activity desc), then closed ones. Placement is the caller's business
    // (_ShowTagHoverPanelNow places the panel; _OnTagStoreWarm refills it where it stands).
    //
    // Agentmaster (tags perf, 2026-10-10): the gather read every session-store file on the UI thread on
    // EVERY hover (~85 ms on the release profile with a warm disk cache), and took a full Get —
    // a deep copy of the record with its whole prompt queue — for each carrier. Now:
    //   - the store is WARM: one directory listing (LoadAllSessionTags through the scan cache) and ONE
    //     lean registry read for all carriers (HeadlinesOf);
    //   - the store is COLD (a ribbon hovered in the first seconds of a run): the header shows
    //     "loading…" with no rows, _tagHoverLoading is set, and _WarmTagStoreThenRefresh reads the store
    //     on a pool thread and refills the panel (_OnTagStoreWarm).
    // No-op without a pending tag or before the popup is built. UI thread only.
    // Throws: what the XAML row build throws, and std::bad_alloc (the open timer's tick runs it; the
    // refill after a cold load is contained by _OnTagStoreWarm).
    void TerminalPage::_FillTagHoverPanel()
    {
        if (_tagHoverPendingTag.empty() || !_tagHoverBody)
        {
            return;
        }
        const std::wstring tag{ _tagHoverPendingTag };
        const std::wstring folded = ::Agentmaster::FoldTagName(tag);

        struct HoverRow
        {
            std::wstring sid;
            std::wstring title;
            ::Agentmaster::SessionState state{ ::Agentmaster::SessionState::Idle };
            bool live{ false };
            int64_t activity{ 0 };
        };
        std::vector<HoverRow> rows;
        // COLD store: the scan would open every record file here, on the UI thread. Show the header
        // alone and let a pool thread read the store; _OnTagStoreWarm then calls this again.
        const bool storeWarm = ::Agentmaster::SessionStoreScanIsWarm();
        _tagHoverLoading = !storeWarm;
        if (!storeWarm)
        {
            _WarmTagStoreThenRefresh();
        }
        // The carriers first, then ONE registry read for all of them.
        std::vector<std::wstring> carriers;
        if (storeWarm)
        {
            for (const auto& [sid, tags] : ::Agentmaster::LoadAllSessionTags())
            {
                bool has = false;
                for (const auto& t : tags)
                {
                    if (::Agentmaster::FoldTagName(t) == folded)
                    {
                        has = true;
                        break;
                    }
                }
                if (has)
                {
                    carriers.push_back(sid);
                }
            }
        }
        // id -> headline (title, state, live, newest activity). A carrier the registry does not know (a
        // session never loaded this run) is simply absent and takes its stored title below.
        std::unordered_map<std::wstring, ::Agentmaster::SessionHeadline> headlines;
        if (_sessionRegistry && !carriers.empty())
        {
            for (auto& headline : _sessionRegistry->HeadlinesOf(carriers))
            {
                std::wstring id = headline.id; // copied first: the next line moves the headline, id included
                headlines.emplace(std::move(id), std::move(headline));
            }
        }
        for (const auto& sid : carriers)
        {
            HoverRow r;
            r.sid = sid;
            if (const auto known = headlines.find(sid); known != headlines.end())
            {
                r.title = known->second.title;
                r.state = known->second.state;
                r.live = known->second.live;
                r.activity = known->second.lastActivityUnixMs; // max(hook-side, transcript-derived), as before
            }
            if (r.title.empty())
            {
                r.title = ::Agentmaster::GetStoredSessionTitle(sid); // a closed / never-loaded session's durable title
            }
            if (r.title.empty())
            {
                r.title = ::Agentmaster::ShortId(sid); // last resort: the first-8 id convention
            }
            rows.push_back(std::move(r));
        }
        std::sort(rows.begin(), rows.end(), [](const HoverRow& a, const HoverRow& b) {
            if (a.live != b.live)
            {
                return a.live; // live (jumpable) sessions first
            }
            if (a.activity != b.activity)
            {
                return a.activity > b.activity;
            }
            return a.title < b.title;
        });

        _tagHoverBody.Children().Clear();
        {
            // Header: the tag's bookmark ribbon + its name + the carrier count.
            StackPanel h;
            h.Orientation(Orientation::Horizontal);
            h.Spacing(6);
            Windows::UI::Xaml::Shapes::Polygon ribbon;
            ribbon.Points().Append(winrt::Windows::Foundation::Point{ 0.0f, 0.0f });
            ribbon.Points().Append(winrt::Windows::Foundation::Point{ 6.0f, 0.0f });
            ribbon.Points().Append(winrt::Windows::Foundation::Point{ 6.0f, 9.0f });
            ribbon.Points().Append(winrt::Windows::Foundation::Point{ 3.0f, 6.3f });
            ribbon.Points().Append(winrt::Windows::Foundation::Point{ 0.0f, 9.0f });
            ribbon.Fill(SolidColorBrush{ ResolveTagDisplayColor(tag, ::Agentmaster::LoadAllTagColors()) });
            ribbon.Stroke(SolidColorBrush{ winrt::Windows::UI::Colors::Black() });
            ribbon.StrokeThickness(0.75);
            ribbon.VerticalAlignment(VerticalAlignment::Center);
            h.Children().Append(ribbon);
            TextBlock name;
            name.Text(winrt::hstring{ tag });
            name.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
            name.VerticalAlignment(VerticalAlignment::Center);
            h.Children().Append(name);
            TextBlock count;
            // While the store is still being read there is no count to show yet — say so, rather than "0 sessions".
            count.Text(storeWarm ? winrt::hstring{ L"\x00B7 " + std::to_wstring(rows.size()) + L" session" + (rows.size() == 1 ? L"" : L"s") } :
                                   winrt::hstring{ L"\x00B7 loading\x2026" });
            count.FontSize(11);
            count.Opacity(0.55);
            count.VerticalAlignment(VerticalAlignment::Center);
            h.Children().Append(count);
            _tagHoverBody.Children().Append(h);
        }
        for (const auto& r : rows)
        {
            Button row;
            row.HorizontalAlignment(HorizontalAlignment::Stretch);
            row.HorizontalContentAlignment(HorizontalAlignment::Left);
            row.Background(SolidColorBrush{ winrt::Windows::UI::Colors::Transparent() });
            row.BorderThickness(Thickness{ 0, 0, 0, 0 });
            row.Padding(Thickness{ 6, 3, 6, 3 });

            StackPanel h;
            h.Orientation(Orientation::Horizontal);
            h.Spacing(6);
            // The status indicator: the session's Triage state color when LIVE (the same
            // AgentStatusColorFor palette as its tab dot), a hollow gray ring when closed.
            winrt::Windows::UI::Xaml::Shapes::Ellipse dot;
            dot.Width(9);
            dot.Height(9);
            dot.VerticalAlignment(VerticalAlignment::Center);
            if (r.live)
            {
                dot.Fill(SolidColorBrush{ AgentStatusColorFor(r.state) });
                dot.Stroke(SolidColorBrush{ winrt::Windows::UI::Colors::Black() });
            }
            else
            {
                dot.Fill(SolidColorBrush{ winrt::Windows::UI::Colors::Transparent() });
                dot.Stroke(SolidColorBrush{ winrt::Windows::UI::ColorHelper::FromArgb(0xFF, 0x80, 0x80, 0x80) });
            }
            dot.StrokeThickness(1);
            h.Children().Append(dot);
            // The title — first line only (titles can be multi-line), display-capped.
            std::wstring title = r.title;
            if (const size_t nl = title.find_first_of(L"\r\n"); nl != std::wstring::npos)
            {
                title.resize(nl);
            }
            if (title.size() > 56)
            {
                title.resize(56);
                title += L"\x2026";
            }
            TextBlock name;
            name.Text(winrt::hstring{ title });
            name.VerticalAlignment(VerticalAlignment::Center);
            name.Opacity(r.live ? 1.0 : 0.6);
            h.Children().Append(name);
            if (!r.live)
            {
                TextBlock closed;
                closed.Text(L"\x00B7 closed");
                closed.FontSize(11);
                closed.Opacity(0.45);
                closed.VerticalAlignment(VerticalAlignment::Center);
                h.Children().Append(closed);
            }
            row.Content(h);
            if (r.live)
            {
                const winrt::hstring sidH{ r.sid };
                row.Click([weak = get_weak(), sidH](auto&&, auto&&) {
                    if (const auto page = weak.get())
                    {
                        // Defer — the jump switches tabs (which also dismisses this panel).
                        page->Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak, sidH]() {
                            if (const auto p = weak.get())
                            {
                                p->_CloseTagHoverPopup();
                                p->_ActivateClaudeSession(sidH); // logs [nav] activate; cross-window
                            }
                        });
                    }
                });
            }
            else
            {
                row.IsEnabled(false); // closed sessions have no tab to jump to (resume from Sessions)
            }
            _tagHoverBody.Children().Append(row);
        }
    }

    // The open delay elapsed on a badge: gather every session carrying the pending tag and render
    // the rows (_FillTagHoverPanel), then place the panel just under the badge and open it.
    void TerminalPage::_ShowTagHoverPanelNow()
    {
        if (_tagHoverPendingTag.empty() || !_tagHoverPendingAnchor)
        {
            return;
        }
        _EnsureTagHoverPopup(); // safe here: the open timer's tick is a clean dispatcher pass
        if (!_tagHoverPopup || !_tagHoverBody)
        {
            return;
        }
        _FillTagHoverPanel();

        // Place just under the badge (root-relative — the tag editor's anchor recipe), clamped
        // so the card can't hang past the window's right edge.
        double x = 8;
        double y = 40;
        try
        {
            const auto pt = _tagHoverPendingAnchor.TransformToVisual(Root()).TransformPoint(winrt::Windows::Foundation::Point{ 0, 0 });
            x = pt.X - 8;
            y = pt.Y + 12;
        }
        CATCH_LOG();
        try
        {
            const double rootW = Root().ActualWidth();
            if (rootW > 380 && x > rootW - 380)
            {
                x = rootW - 380;
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"tag-hover popup position");
        }
        _tagHoverPopup.HorizontalOffset(std::max(0.0, x));
        _tagHoverPopup.VerticalOffset(std::max(0.0, y));
        _tagHoverPopup.IsOpen(true);
    }

    // Dismiss the hover panel (grace timer / a row jump / tab switch). Idempotent.
    void TerminalPage::_CloseTagHoverPopup()
    {
        if (_tagHoverOpenTimer)
        {
            _tagHoverOpenTimer.Stop();
        }
        if (_tagHoverCloseTimer)
        {
            _tagHoverCloseTimer.Stop();
        }
        if (_tagHoverPopup && _tagHoverPopup.IsOpen())
        {
            _tagHoverPopup.IsOpen(false);
        }
        _tagHoverPendingTag = {};
        _tagHoverPendingAnchor = nullptr;
        _tagHoverLoading = false; // a store load that lands after the close must not refill a closed panel
    }

    // Agentmaster (tab status dot): the registry-observer reaction (bounced to this window's UI
    // thread by the engine-init observer). A session state change recolors its hosting tab's dot in
    // place; live=false hides it (the liveness sweep also hides explicitly before it drops the
    // _claudeTabs entry — whichever lands first wins, both are idempotent). A session this window
    // doesn't host is a cheap map-miss no-op (every window's observer sees every fleet event).
    void TerminalPage::_UpdateTabAgentDot(const std::wstring& sessionId, ::Agentmaster::SessionState state, bool live, bool dormant)
    {
        // Agentmaster (System notifications): drop the toast tracker's per-session state on a live=false
        // update BEFORE the host gate below — the archive seams write live=false and then erase
        // _claudeTabs synchronously, so by the time this queued observer hop lands the map lookup
        // misses and the host-gated _EvaluateAgentNotification would never see the drop; a leaked
        // prev==Running would then phantom-fire a "completed" toast on a later restore of the same id.
        if (!live)
        {
            _agentNotifyLastState.erase(sessionId);
            _agentNotifyRunningSinceMs.erase(sessionId);
            _agentToastHeld.erase(sessionId); // an archived session's held toast dies with it (no deferred "completed" off a previous life)
            _agentToastLastShownMs.erase(sessionId);
            // NOTIFICATIONS.md §11: a closed session's notification has nothing left to open — its card closes, a waiting one is
            // dropped, and its entry leaves the notification center. Cheap when it has none.
            _ForgetAgentNotification(sessionId, /*removeFromCenter*/ true);
        }
        const auto it = _claudeTabs.find(sessionId);
        if (it == _claudeTabs.end())
        {
            return;
        }
        if (const auto tab = it->second.get())
        {
            _SetTabAgentDot(tab, live ? std::optional{ AgentStatusColorFor(state) } : std::nullopt, dormant, sessionId, AgentStateWord(state));
            _EvaluateAgentFlash(sessionId, tab, state, live); // start/stop the unvisited "left Running" red flash
            _EvaluateAgentNotification(sessionId, tab, state, live); // Windows toast on the Running -> X edge (the cog's Notifications tab)
            // LAZY tab tooltip (the CPU fix): a LIVE session's card is built on hover, not per notify —
            // with 19+ active sessions the per-notify rebuild here was a steady UI-thread burn (each one
            // a registry deep-copy + string builds + a XAML card). Only the !live edge still routes
            // through: _UpdateTabAgentToolTip's gone/archived branch CLEARS to the default tooltip +
            // drops the summary cache (event-driven — exactly when it changes).
            if (!live)
            {
                _UpdateTabAgentToolTip(tab, sessionId);
            }
        }
    }

    void TerminalPage::_UpdateTabAgentToolTip(const TerminalApp::Tab& tab, const std::wstring& sessionId, bool swapWhileOpen, bool kickSummary)
    {
        if (!tab || !_sessionRegistry)
        {
            return;
        }
        const auto impl = _GetTabImpl(tab);
        if (!impl)
        {
            return;
        }
        const auto info = _sessionRegistry->Get(sessionId);
        if (!info || !info->live)
        {
            impl->ClearAgentToolTip(); // archived / gone -> the default title+keychord tooltip
            _tabTooltipSummary.erase(sessionId); // drop the cached summary + sig so a later relaunch reloads fresh
            _tabTooltipSig.erase(sessionId);
            _tabTooltipScroll.erase(sessionId); // and the (now dangling) scroll pieces of the card we just dropped
            return;
        }

        // Bookmark TAGS — parsed off the tab's own AgentTagsSpec ("name\t#AARRGGBB" lines; the
        // colors were already resolved by _SetTabAgentTags), so this per-sweep refresh does no
        // store I/O. Rendered as name-over-colored-underscore chips in the card.
        std::wstring tagsSpec;
        std::vector<std::pair<std::wstring, winrt::Windows::UI::Color>> tagChips;
        try
        {
            if (const auto status = tab.TabStatus())
            {
                tagsSpec = std::wstring{ status.AgentTagsSpec() };
            }
        }
        CATCH_LOG();
        {
            std::wstring_view rest{ tagsSpec };
            while (!rest.empty())
            {
                const size_t nl = rest.find(L'\n');
                const std::wstring_view specLine = rest.substr(0, nl);
                rest = (nl == std::wstring_view::npos) ? std::wstring_view{} : rest.substr(nl + 1);
                std::wstring_view tagName = specLine;
                std::wstring_view tagHex{};
                if (const size_t sep = specLine.find(L'\t'); sep != std::wstring_view::npos)
                {
                    tagName = specLine.substr(0, sep);
                    tagHex = specLine.substr(sep + 1);
                }
                if (!tagName.empty())
                {
                    tagChips.emplace_back(std::wstring{ tagName }, ParseArgbHexColor(tagHex, TagColorFor(tagName)));
                }
            }
        }

        // Everything else is the SHARED card push (_PushSessionToolTipCard): the side panel's session cards run
        // the very same strings, signature, budget, host push, scroll adoption and summary kick. The tab surface's
        // key is the session id itself (the historical _tabTooltipSig / _tabTooltipScroll key, unchanged), its
        // width is the flat kTtCardMaxWidth (nullopt), and the off-thread summary's arrival re-hosts THIS tab —
        // weakly held, so a pending load never keeps a closed tab alive (the coroutine used to hold it strongly).
        auto rehost = [weakThis = get_weak(), weakTab = winrt::make_weak(tab), id = sessionId]() {
            const auto self = weakThis.get();
            const auto t = weakTab.get();
            if (self && t)
            {
                // ⚠ kickSummary=false — the arrival's re-host must NEVER schedule another analyze (the 2026-08-29
                // perpetual-loop rule; see _EnsureTabTooltipSummary). swapWhileOpen: the body lands IN the open tip.
                self->_UpdateTabAgentToolTip(t, id, /* swapWhileOpen */ true, /* kickSummary */ false);
            }
        };
        _PushSessionToolTipCard(*impl->AgentToolTipHost(), sessionId, *info, tagsSpec, tagChips, std::nullopt, swapWhileOpen, kickSummary, std::move(rehost));
    }

    // Agentmaster (rich session tooltip): build + host one surface's rich session card — the body of the old
    // _UpdateTabAgentToolTip from the header strings on, shared by the TAB surface (_UpdateTabAgentToolTip) and the
    // SIDE-PANEL CARD surface (_UpdateSidePanelCardToolTip, the "Sum" off mode). Everything that decides WHAT the
    // card says is here, once: the state / why / unread line, the kind·model·effort·permission line, the
    // folder/branch + dir-detail lines, the cached Summary body, the content signature, the height budget, the
    // closed-only host push, the wheel-scroll piece adoption and the throttled off-thread summary kick. Each
    // surface supplies only what differs: its host, its key, its tags (already color-resolved) and its width.
    //   host          — the surface's AgentSessionToolTipHost (a tab's, a card's).
    //   surfaceKey    — the key of this surface's signature + scroll state (_tabTooltipSig / _tabTooltipScroll):
    //                   the session id for a tab (historical), a prefixed key for a side-panel card — two surfaces
    //                   of ONE session must never share these (each hosts its own card element).
    //   s             — the LIVE session (the caller already handled gone / archived). Only header fields are read
    //                   (never the queue or the transcript texts), so a lean copy (GetWithoutQueue, a
    //                   SnapshotLiveForCards row) is enough.
    //   tagsSpec      — the tags as a fingerprint string (rides the signature: a tag edit re-hosts the card).
    //   tagChips      — the tags as (name, resolved color) pairs, in display order.
    //   roomWidth     — the width available beside the owner for the WHOLE ToolTip (px); nullopt (or <= 0) = no
    //                   room limit (the tab). Either way the card is budgeted for what the ToolTip really gives it:
    //                   at most AgentSessionToolTipHost::kToolTipMaxWidth minus its chrome (364), and a room minus that
    //                   chrome, never under kTtCardMinWidth (_PushSessionCard then clamps to [kTtCardMinWidth,
    //                   kTtCardMaxWidth] as for every surface).
    //   swapWhileOpen — the one-shot open-swap grant (the async summary body landing in the open tip).
    //   kickSummary   — false = host the header WITHOUT kicking the transcript analyze (the arm/bind pre-hosts — the
    //                   analyze belongs to a real hover, else arming a restored 60-tab strip or a 400-card list would
    //                   burst whole-transcript parses onto the pool at the most fragile moment).
    //   rehost        — re-runs THIS surface's update when the summary arrives (registered as a waiter of the
    //                   session's load; it must pass kickSummary=false). May be empty (no re-host wanted).
    //   throws        — whatever the XAML card build / host push throws (UI thread); every caller is contained
    //                   (the hover hook's catch, the arm paths' own try, the summary arrival's per-waiter catch).
    // Agentmaster (SESSION_NOTES.md §4c): a thin forwarder since the note glyph's hover POPUP became a third surface — the
    // body is _PushSessionCard, and a ToolTip host answers its three surface questions here, exactly as the body asked
    // them of `host` before (Attached / Open / SetContent), so the tab's and the "Sum" off card's behavior is unchanged.
    void TerminalPage::_PushSessionToolTipCard(AgentSessionToolTipHost& host,
                                               const std::wstring& surfaceKey,
                                               const ::Agentmaster::SessionInfo& s,
                                               const std::wstring& tagsSpec,
                                               const std::vector<std::pair<std::wstring, winrt::Windows::UI::Color>>& tagChips,
                                               std::optional<double> roomWidth,
                                               bool swapWhileOpen,
                                               bool kickSummary,
                                               std::function<void()> rehost)
    {
        // The sink holds the host by reference: it lives only for this call, inside which every caller keeps the host alive
        // (the tab's own member; the side-panel card's local strong ref).
        _SessionCardSink sink;
        sink.attached = [&host]() { return host.Attached(); };
        sink.open = [&host]() { return host.Open(); };
        sink.setContent = [&host](const winrt::Windows::UI::Xaml::UIElement& card, const winrt::hstring& sig, bool grant) {
            host.SetContent(card, sig, grant);
        };
        // The card's width budget = what the ToolTip really gives it. The host caps its ToolTip at kToolTipMaxWidth
        // (20% over WinUI's 320) with the style's padding + border inside that, so a card budgeted wider than the
        // remaining 364 would be cut by the ToolTip anyway — and its tag rows, packed for the budget (kTagLineBudget),
        // would run past the visible edge. A measured room (the side-panel card: the terminal's width beside the
        // panel) pays the ToolTip's chrome first, so the WHOLE ToolTip fits the room; a room too narrow even for the
        // minimum keeps kTtCardMinWidth (a positive value: <= 0 would read as "unmeasured" to _PushSessionCard) and
        // lets the framework slide the popup. A ToolTip surface only: the note glyph's Popup has no such cap and
        // keeps its own budget (_UpdateNoteHoverCard -> _PushSessionCard).
        const double tipContentWidth = AgentSessionToolTipHost::kToolTipMaxWidth - AgentSessionToolTipHost::kToolTipChromeWidth;
        double cardRoom = tipContentWidth;
        if (roomWidth && *roomWidth > 0.0)
        {
            cardRoom = std::min(tipContentWidth, std::max(*roomWidth - AgentSessionToolTipHost::kToolTipChromeWidth, ::kTtCardMinWidth));
        }
        _PushSessionCard(sink, surfaceKey, s, tagsSpec, tagChips, cardRoom, swapWhileOpen, kickSummary, std::move(rehost));
    }

    // Agentmaster (SESSION_NOTES.md §4c): the SHARED card push — everything _PushSessionToolTipCard's doc above describes, with
    // the surface answered by `sink` (TerminalPage.h, _SessionCardSink). The note (SESSION_NOTES.md §4a) is read HERE, once
    // per push (one record-cache read: a stat), so every surface shows it the same way and its text and stamp ride the
    // signature — an edit re-hosts the card at its next hover.
    void TerminalPage::_PushSessionCard(const _SessionCardSink& sink,
                                        const std::wstring& surfaceKey,
                                        const ::Agentmaster::SessionInfo& s,
                                        const std::wstring& tagsSpec,
                                        const std::vector<std::pair<std::wstring, winrt::Windows::UI::Color>>& tagChips,
                                        std::optional<double> roomWidth,
                                        bool swapWhileOpen,
                                        bool kickSummary,
                                        std::function<void()> rehost)
    {
        const std::wstring& sessionId = s.id;
        using ::Agentmaster::SessionState;
        const int64_t now = TtNowMs();
        const auto accent = AgentStatusColorFor(s.state);

        // Header line 2: the state, its last-activity age, and WHY it needs you (colored to match the dot).
        std::wstring stateText = TtStateLabel(s.state);
        const int64_t lastAct = s.convLastActivityUnixMs ? s.convLastActivityUnixMs : s.lastActivityUnixMs;
        if (lastAct > 0)
        {
            stateText += L"  \x00B7  " + TtSpan(now - lastAct, true);
        }
        std::wstring why;
        if (s.state == SessionState::NeedsApproval)
        {
            why = L"approval required";
        }
        else if (s.state == SessionState::WaitingForInput && s.lastMessageWasQuestion)
        {
            why = L"answer needed";
        }
        // (A third reason, "awaiting your confirm", described a SemiAuto session whose next prompt was
        // armed. It went away with that mode on 2026-10-09.)
        if (!why.empty())
        {
            stateText += L"  \x00B7  " + why;
        }
        if (_flashingSessions.count(sessionId) || _manualUnreadSessions.count(sessionId))
        {
            stateText += L"  \x00B7  \x26A0 unread"; // changed since you were last here
        }

        // Header line 3: agent kind, model, effort, and the permission mode (a bypass tab is unsupervised).
        // The model is the CURRENT one — the transcript truth (SessionDisplayModel: what the last
        // reply actually ran on, so a /model switch shows on its next reply; falls back to the launch
        // `--model`, also where a managed Codex's rollout model lives) — shortened (ShortModelName:
        // "fable-5", not "claude-fable-5"; a Codex id passes through verbatim).
        std::vector<std::wstring> metaParts;
        metaParts.push_back(s.kind == ::Agentmaster::AgentKind::Codex ? std::wstring{ L"codex" } : std::wstring{ L"claude" });
        if (const std::wstring shortModel = ::Agentmaster::ShortModelName(::Agentmaster::SessionDisplayModel(s), ::Agentmaster::ParseModelFamilies(_appSettings.modelFamilies)); !shortModel.empty())
        {
            metaParts.push_back(shortModel);
        }
        if (!s.effort.empty())
        {
            metaParts.push_back(s.effort);
        }
        if (TtPermIsBypass(s.permissionMode))
        {
            metaParts.push_back(L"\x26A1 bypass"); // auto-approving everything
        }
        else if (!s.permissionMode.empty() && s.permissionMode != L"default")
        {
            metaParts.push_back(s.permissionMode);
        }
        const std::wstring metaText = TtJoin(metaParts, L"  \x00B7  ");

        // The folder/branch line (its own dim line under the title): the leaf working-dir folder + "/" +
        // git branch (the overlay subline) -- the full path is too long to read at a glance, so show only
        // the folder name and the branch. The dir is the session's EFFECTIVE work dir
        // (EffectiveWorkingDir — the INFERRED dir while the session infers: the Inferred tab-color mode,
        // or a home-dir launch in ANY mode; else the launch cwd), matching the overlay subline / board
        // card / tree group; the dim detail line below carries whichever dir this leaf can't.
        const bool inferredActive = !s.inferredWorkingDir.empty() && ::Agentmaster::SessionInfersWorkingDir(_appSettings.tabColorMode, s);
        const std::wstring effDir = ::Agentmaster::EffectiveWorkingDir(_appSettings.tabColorMode, s);
        std::wstring dir = !effDir.empty() ? effDir : s.liveCwd;
        while (!dir.empty() && (dir.back() == L'/' || dir.back() == L'\\'))
        {
            dir.pop_back();
        }
        std::wstring leaf = dir;
        if (const auto pos = dir.find_last_of(L"/\\"); pos != std::wstring::npos)
        {
            leaf = dir.substr(pos + 1);
        }
        std::wstring folderBranch = leaf;
        if (!s.branch.empty())
        {
            folderBranch = folderBranch.empty() ? s.branch : (folderBranch + L"/" + s.branch);
        }

        // The directory DETAIL line — non-empty only when the scan detected the session working
        // somewhere OTHER than its launch cwd (SessionInfo::inferredWorkingDir is stored empty when
        // they agree), so "present" already means "worth showing". While the inference is SHOWN as
        // the header dir (inferredActive — the Inferred mode, or a home-dir launch in any mode) the
        // detail carries the LAUNCH cwd ("launched in → …");
        // otherwise (a dormant inference) it keeps the classic "inferred → …" full inferred path.
        std::wstring dirDetailLine;
        if (inferredActive && !s.workingDir.empty())
        {
            dirDetailLine = L"launched in \x2192 " + s.workingDir;
        }
        else if (!s.inferredWorkingDir.empty())
        {
            dirDetailLine = L"inferred \x2192 " + s.inferredWorkingDir;
        }

        const std::wstring title = s.title.empty() ? std::wstring{ L"(untitled)" } : s.title;

        // SESSION_NOTES.md §4a: the session's NOTE, under the title. One record-cache read per push (a stat once the record
        // was read; a hover, never a tick). Contained (Rule #18): a failed read shows the card without its note, never no
        // card. The caption names how old the note is — "just now" under a minute, so a fresh save never reads "0m ago".
        ::Agentmaster::StoredSessionNote note;
        try
        {
            note = ::Agentmaster::GetSessionNote(sessionId);
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_PushSessionCard: read the session note");
        }
        std::wstring noteCaption;
        if (!note.text.empty())
        {
            noteCaption = L"NOTE";
            if (note.atUnixMs > 0)
            {
                const int64_t age = now - note.atUnixMs;
                noteCaption += age < 60000 ? std::wstring{ L"  \x00B7  edited just now" } : (L"  \x00B7  edited " + TtSpan(age, false) + L" ago");
            }
        }

        // The Summary-box body (numbered messages + files), cached + loaded off-thread (see below). Keyed by
        // the SESSION, not the surface: a tab and a side-panel card of one session show the same transcript,
        // so they share one cache and one in-flight load.
        winrt::hstring bodyText;
        int64_t bodyMtime = 0;
        if (const auto it = _tabTooltipSummary.find(sessionId); it != _tabTooltipSummary.end())
        {
            bodyText = it->second.body;
            bodyMtime = it->second.mtime;
        }

        // Re-host only on a real content change. The signature folds the header strings + the tags spec +
        // the body's mtime (the body itself changes only when the transcript grows, which bumps the
        // mtime), so an unchanged idle card is skipped; the "ago" ticking is what re-hosts an
        // otherwise-quiet card on the next hover.
        std::wstring sig = stateText;
        sig += L'\x1f';
        sig += title;
        sig += L'\x1f';
        sig += folderBranch;
        sig += L'\x1f';
        sig += metaText;
        sig += L'\x1f';
        sig += dirDetailLine;
        sig += L'\x1f';
        sig += tagsSpec;
        sig += L'\x1f';
        // The tooltip tag-row opacity rides the sig (rounded to the slider's 1% grain) so a cog
        // change re-hosts an already-built tooltip on the next tick, not only on a content change.
        const double tagsOpacity = ::Agentmaster::ClampTooltipTagsOpacity(_appSettings.tooltipTagsOpacity);
        if (!tagChips.empty())
        {
            sig += std::to_wstring(static_cast<int>(tagsOpacity * 100.0 + 0.5));
            sig += L'\x1f';
        }
        sig += std::to_wstring(bodyMtime);
        // SESSION_NOTES.md §4a: the note and its caption ride the signature (invariant 9: everything the card renders) — an
        // edit, a removal or the caption's age moving re-hosts the card at the next hover.
        sig += L'\x1f';
        sig += note.text;
        sig += L'\x1f';
        sig += noteCaption;
        // The card's height budget: 80% of the window (== the screen when maximized, the normal case;
        // the tooltip renders in the island's popup root, so the window bounds it regardless). Measured
        // here because the builder is a free helper with no page. An unmeasured root (0) tells it to use
        // its fixed fallback. Like tagsOpacity above it rides the sig -- coarsened to a 50px grain so a
        // resize re-hosts an already-built card, without a drag re-hosting on every pixel.
        double cardMaxHeight = 0.0;
        try
        {
            if (const auto root = Root())
            {
                cardMaxHeight = root.ActualHeight() * ::kTtCardHeightFraction;
            }
        }
        CATCH_LOG();
        sig += L'\x1f';
        sig += std::to_wstring(static_cast<int>(cardMaxHeight / 50.0));
        // The card's width budget: the room the surface passes — a ToolTip card's is already capped at the ToolTip's
        // 364 px content width (_PushSessionToolTipCard: the tab's card is centered under it, so width spends half to
        // each side; the side-panel card's room beside the panel, its chrome paid), the note glyph's Popup card the room
        // beside the panel — else (unmeasured) the flat kTtCardMaxWidth; clamped to a readable minimum either way.
        // Rides the sig on the same 50px grain, so a panel drag or a window resize re-hosts on the next hover.
        const double cardMaxWidth = (roomWidth && *roomWidth > 0.0) ? std::clamp(*roomWidth, ::kTtCardMinWidth, ::kTtCardMaxWidth) : ::kTtCardMaxWidth;
        sig += L'\x1f';
        sig += std::to_wstring(static_cast<int>(cardMaxWidth / 50.0));
        // WHEEL SCROLL: a card built while the tip is OPEN cannot be hosted (the host's Update swaps Content
        // only while closed — invariant 3), and adopting its scroll pieces would leave the wheel driving an
        // off-screen tree while the reader stares at the hosted one. So skip the whole rebuild in that window;
        // nothing is lost, because the next PointerEntered rebuilds it fresh anyway (the card is hover-built,
        // and its "ago" line would have gone stale by then regardless). The one exception is the push that IS
        // allowed to swap while open: the async summary arrival.
        const auto sit = _tabTooltipSig.find(surfaceKey);
        const bool sigChanged = (sit == _tabTooltipSig.end() || sit->second != sig);
        // ...or the surface has NO tooltip attached right now (an owner recycle — or the side panel's tag-ribbon
        // suspend — detached it). Attachment is what lets the framework open the card at all — ToolTipService
        // only starts watching the owner's hover when the tooltip is attached — so a same-signature surface with
        // nothing attached must still push, or it stays permanently tooltip-less until some unrelated field changes.
        if ((sigChanged || !sink.attached()) && (!sink.open() || swapWhileOpen))
        {
            TtCardScrollParts scrollParts{};
            sink.setContent(TtBuildTooltipCard(accent, title, note.text, noteCaption, folderBranch, stateText, metaText, dirDetailLine, tagChips, tagsOpacity, bodyText, cardMaxHeight, cardMaxWidth, scrollParts), winrt::hstring{ sig }, swapWhileOpen);
            _tabTooltipSig[surfaceKey] = sig;

            // Agentmaster (tab tooltip -- WHEEL SCROLL): adopt the fresh card's scroll pieces, replacing
            // the previous card's (a rebuild is a whole new tree, so the old refs are dead). WEAK refs to
            // the elements + strong refs to the three transforms: a transform is a leaf DependencyObject
            // that holds nothing back, while a strong element ref here would pin every superseded card
            // for as long as the session lives (the per-element-handler leak class AgentTipHelpers
            // exists to avoid). A card with no body has no viewport -- the entry then simply reports
            // "nothing to scroll".
            auto& st = _tabTooltipScroll[surfaceKey];
            st = {};
            if (scrollParts.viewport && scrollParts.content)
            {
                st.viewport = winrt::make_weak(scrollParts.viewport);
                st.content = winrt::make_weak(scrollParts.content);
                if (scrollParts.thumb)
                {
                    st.thumb = winrt::make_weak(scrollParts.thumb);
                }
                st.contentShift = scrollParts.contentShift;
                st.thumbScale = scrollParts.thumbScale;
                st.thumbShift = scrollParts.thumbShift;

                // The card is built BEFORE it is ever shown (ToolTipService needs it hosted before the
                // first hover), so nothing is measured yet. Its own first layout INSIDE the popup is
                // therefore where the viewport clips itself and the bar decides whether to show the dim
                // "there is more" hint. Both writes are render-only (Clip / transforms / Opacity) -- a
                // layout write from inside a layout pass is the popup layout-cycle fail-fast the tag
                // badges hit. The handler captures only a WEAK page + the surface key, never an element,
                // so this per-change-rebuilt tree can't leak through its own handler.
                scrollParts.viewport.SizeChanged([weak = get_weak(), key = surfaceKey](const IInspectable& sender, const auto&) {
                    const auto self = weak.get();
                    if (!self)
                    {
                        return;
                    }
                    try
                    {
                        if (const auto fe = sender.try_as<FrameworkElement>())
                        {
                            // An explicit Clip on the (never-transformed) viewport is what cuts the
                            // shifted body at the viewport edge — belt to the layout clip that already
                            // bounds the unscrolled case.
                            RectangleGeometry clip;
                            clip.Rect(winrt::Windows::Foundation::Rect{ 0, 0, static_cast<float>(fe.ActualWidth()), static_cast<float>(fe.ActualHeight()) });
                            fe.Clip(clip);
                        }
                    }
                    catch (...)
                    {
                        ::Agentmaster::AgentLogCaughtException(L"tab tooltip scroll viewport clip");
                    }
                    // Keep whatever offset the reader is at (a resize mid-read must not yank them back
                    // to the top); a fresh card is at 0 anyway. The bar is sized here and SHOWN at its rest
                    // opacity when the body overflows (hidden when it fits) — this first layout is where a
                    // card learns whether it can scroll, so this is where the reader is told. (A bar lit by
                    // the wheel just then drops to the rest look a little early; the settle timer finds it
                    // there and stops.)
                    self->_SyncTabTooltipScrollBar(key, std::nullopt, ::kTtScrollBarRestOpacity);
                });
            }
        }

        // Keep the Summary body fresh off-thread (throttled + mtime-gated). First sight has no body yet, so
        // this fills it in, then re-hosts the card through `rehost` (whose own push passes kickSummary=false, so
        // the recursion is exactly ONE level deep: an arrival never schedules the next analyze; only a real hover
        // does. See _EnsureTabTooltipSummary for the incident that rule fixed). kickSummary=false (the arm/bind
        // pre-host) skips the kick entirely: those builds exist only so ToolTipService has a hosted card before
        // the first hover — the analyze belongs to a REAL hover (else the first sweep after a 60-tab window
        // restore would burst 60 whole-transcript parses onto the pool at the most fragile startup moment). The
        // first hover's build kicks it, and the body lands into the open tip via the arrival's swapWhileOpen grant.
        // WAITERS: the load is per SESSION, but a session can have two surfaces (its tab + its side-panel card).
        // Every surface that asks while a check is due registers its re-host under its own key (a repeat ask of
        // the same surface replaces its entry), and the arrival re-hosts each one — so hovering the card while the
        // tab's load is still running (or the reverse) still gets the body, instead of the in-flight guard
        // silently dropping the second ask.
        auto& slot = _tabTooltipSummary[sessionId]; // default-creates an empty slot on first sight
        const bool needCheck = kickSummary && (slot.body.empty() || slot.mtime == 0 || (now - slot.lastCheckMs) > 4000);
        if (needCheck)
        {
            if (rehost)
            {
                _tabTooltipSummaryWaiters[sessionId][surfaceKey] = std::move(rehost);
            }
            if (!_tabTooltipSummaryInFlight.count(sessionId))
            {
                slot.lastCheckMs = now;
                const bool codex = (s.kind == ::Agentmaster::AgentKind::Codex);
                // The fork link (Claude only): a fork with no messages yet summarizes the conversation it was forked from.
                _EnsureTabTooltipSummary(winrt::hstring{ sessionId }, codex, winrt::hstring{ s.codexSessionId },
                                         winrt::hstring{ codex ? std::wstring{} : s.forkParentId }, winrt::hstring{ dir });
            }
        }
    }

    // Agentmaster (tab tooltip — WHEEL SCROLL): push `offset` (nullopt = keep the current one) onto the
    // hovered card's body and re-fit the slim scrollbar to it, painting the bar at `opacity`. Returns the
    // MAXIMUM scrollable offset — 0 means the body fits, so there is nothing to scroll and the bar stays
    // hidden (which is also how the wheel handler decides whether it consumed the notch).
    //
    // Every write here is RENDER-only — a transform value or Opacity — never a layout property. That is
    // deliberate and load-bearing: this also runs from the viewport's own SizeChanged, i.e. from inside a
    // layout pass, and mutating layout from a layout-driven handler inside a popup is exactly the
    // E_LAYOUTCYCLE fail-fast the tag badges had to be rewritten around (TabHeaderControl's
    // _PositionTagBadges coalescing scheduler). Sizing the thumb by ScaleY instead of Height, and moving
    // it by a TranslateTransform instead of Margin, keeps this path structurally incapable of it.
    //   surfaceKey — whose card: the session id for a tab's card, SidePanelToolTipKey(id) for a side-panel
    //                card (_PushSessionToolTipCard adopts each surface's pieces under its own key).
    //   offset     — the new scroll offset (px from the top of the body); nullopt keeps the current one.
    //   opacity    — the bar's opacity to paint when the body overflows (kTtScrollBarRestOpacity at rest,
    //                kTtScrollBarActiveOpacity while the wheel is turning); a body that fits is always painted 0.
    //   returns    — the maximum scrollable offset (0 = the body fits, or the surface has no card / body).
    //   throws     — nothing: a XAML failure is logged (Rule #18) and reads as "nothing to scroll".
    double TerminalPage::_SyncTabTooltipScrollBar(const std::wstring& surfaceKey, std::optional<double> offset, double opacity)
    {
        const auto it = _tabTooltipScroll.find(surfaceKey);
        if (it == _tabTooltipScroll.end())
        {
            return 0.0;
        }
        auto& st = it->second;
        try
        {
            const auto viewport = st.viewport.get();
            const auto content = st.content.get();
            if (!viewport || !content)
            {
                return 0.0; // no body on this card (or the card is gone) — nothing to scroll
            }
            const double viewH = viewport.ActualHeight();
            const double contentH = content.ActualHeight();
            // +1px of slack: a sub-pixel overshoot is not "scrollable", it is rounding.
            const double maxOff = (viewH > 0.0 && contentH > viewH + 1.0) ? (contentH - viewH) : 0.0;
            st.offset = std::clamp(offset.value_or(st.offset), 0.0, maxOff);
            if (st.contentShift)
            {
                st.contentShift.Y(-st.offset); // scroll DOWN = shift the body UP
            }
            if (const auto thumb = st.thumb.get())
            {
                const double barH = thumb.ActualHeight();
                if (maxOff > 0.0 && barH > 0.0 && st.thumbScale && st.thumbShift)
                {
                    // Thumb length = the visible share of the document (floored, so a very deep body
                    // still leaves a readable thumb); position = the scrolled fraction of the travel.
                    const double scale = std::clamp(std::max(viewH / contentH, ::kTtScrollThumbMinPx / barH), 0.05, 1.0);
                    st.thumbScale.ScaleY(scale);
                    st.thumbShift.Y((barH - barH * scale) * (st.offset / maxOff));
                }
                thumb.Opacity(maxOff > 0.0 ? std::clamp(opacity, 0.0, 1.0) : 0.0);
            }
            return maxOff;
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_SyncTabTooltipScrollBar");
            return 0.0;
        }
    }

    // Agentmaster (tab tooltip — WHEEL SCROLL): a wheel notch arrived for a tab whose rich card is OPEN — on the
    // tab header, on the tab row (the belt) or on the open card itself (the host's handlers already checked that,
    // and only ever READ IsOpen). Move the body and report whether we consumed the notch — false leaves an
    // over-the-strip notch to the tab strip's own horizontal scroll, which is the right answer whenever this card
    // has nothing to scroll.
    //
    // The tab's CURRENT session is resolved here rather than captured at wiring time, exactly like the
    // hover-build hook: a /resume re-home or a fork re-bind swaps the tab's session underneath us.
    //   tab        — the tab whose card the notch is for (null = nothing to scroll).
    //   wheelDelta — the notch's wheel units (120 per detent; DOWN is negative); 0 does nothing.
    //   from       — where the notch arrived: the log word (item / row / item-tip) and the belt's claim (Item only).
    //   returns    — true when the card took the notch (its body has something to scroll), false otherwise.
    //   throws     — std::bad_alloc while formatting the log line only (every caller runs inside a catch).
    bool TerminalPage::_ScrollTabAgentToolTip(const TerminalApp::Tab& tab, int wheelDelta, TabTooltipWheelFrom from)
    {
        // Claim the notch for the tab-row belt ONLY from the tab header's own handler: that handler runs right
        // before the belt in the same bubble, and the belt consumes the claim at once. A notch on the CARD never
        // reaches the tab row, and the belt's own call comes after its consume — a claim from either would stay
        // set, and the belt would skip the next notch over the strip (an empty part of the row, the + button).
        if (from == TabTooltipWheelFrom::Item)
        {
            _tooltipWheelClaimed = true; // tell the tab-row belt below that this notch is already spoken for
        }
        if (!tab || wheelDelta == 0)
        {
            return false;
        }
        const auto sessionId = _ClaudeSessionForTab(tab);
        if (sessionId.empty())
        {
            return false;
        }
        // The log word says where the notch arrived; "item-tip" = on the open card (the pointer moved onto it).
        const wchar_t* const src = from == TabTooltipWheelFrom::Item ? L"item" : (from == TabTooltipWheelFrom::Row ? L"row" : L"item-tip");
        // A tab's card is keyed by the session id itself (the historical _tabTooltipScroll key).
        return _ScrollSessionToolTipBody(sessionId, sessionId, wheelDelta, src);
    }

    // Agentmaster (rich session tooltip — WHEEL SCROLL): the shared body of every surface's wheel scroll — the
    // tab's (_ScrollTabAgentToolTip) and the side-panel card's (_ScrollSidePanelCardToolTip). Moves the OPEN
    // card's body by one notch's worth, logs the one [tooltip-wheel] line per notch, lights the bar fully and
    // (re)arms its settle back to the rest look when something scrolled.
    //   surfaceKey — the card's scroll-state key (session id for a tab, SidePanelToolTipKey(id) for a card).
    //   sessionId  — the session (only for the log line: the key of a card is not a readable id).
    //   wheelDelta — the notch's wheel units (120 per notch; DOWN is negative); 0 does nothing.
    //   src        — the log's source word ("item" / "row" for a tab, "card" for a side-panel card).
    //   returns    — true when the notch belongs to this card (it has something to scroll — even at an end
    //                stop), false when the body fits or the surface has no card, so the owner's own scroller
    //                keeps the wheel.
    //   throws     — std::bad_alloc while formatting the log line only (callers run inside the host's catch).
    bool TerminalPage::_ScrollSessionToolTipBody(const std::wstring& surfaceKey, const std::wstring& sessionId, int wheelDelta, const wchar_t* src)
    {
        if (wheelDelta == 0)
        {
            return false;
        }
        const auto it = _tabTooltipScroll.find(surfaceKey);
        if (it == _tabTooltipScroll.end())
        {
            return false;
        }
        // A notch is 120 units; wheel DOWN is negative and moves us further down the document.
        const double before = it->second.offset;
        const double next = before - (static_cast<double>(wheelDelta) / 120.0) * ::kTtScrollStepPx;
        const double maxOff = _SyncTabTooltipScrollBar(surfaceKey, next, ::kTtScrollBarActiveOpacity);
        // One log line per notch, only for a session whose card is actually up: this is the ONE step of
        // the chain that cannot be seen from the outside (the bar's own behavior proves the geometry).
        // A hover+scroll that produces NO line here means the wheel never reached us at all.
        ::Agentmaster::AppendStateLog(L"hooks.log",
                                      L"[tooltip-wheel] " + ::Agentmaster::ShortId(sessionId) + L" src=" + src +
                                          L" delta=" + std::to_wstring(wheelDelta) +
                                          L" off=" + std::to_wstring(static_cast<int>(before)) + L"->" + std::to_wstring(static_cast<int>(it->second.offset)) +
                                          L" max=" + std::to_wstring(static_cast<int>(maxOff)) + L"\n"); // newline-terminated (see the item/row traces)
        if (maxOff <= 0.0)
        {
            return false; // the whole body already fits — don't steal the wheel from the strip / card list
        }
        _ArmTabTooltipScrollBarFade(surfaceKey);
        return true; // consumed even at an end stop: this card IS the scroller under the pointer
    }

    // Agentmaster (tab tooltip — WHEEL SCROLL): the BELT under the per-tab handler. The notch is supposed
    // to arrive on the TabViewItem (the element the pointer is actually over), but that path depends on
    // MUX's tab-strip internals not swallowing it first; this one sits on the whole tab ROW with
    // handledEventsToo, so it sees the event no matter who handled it on the way up. It scrolls whichever
    // tab currently has its card open — the tab you hover, or the one whose card is still up while the
    // pointer crosses a part of the row inside the card's safe zone (the framework keeps a card open
    // between its tab and itself, and entering another tab closes it).
    //
    // `_tooltipWheelClaimed` is the de-dupe: the per-tab handler runs FIRST (it is deeper in the bubble)
    // and every attempt it makes sets the flag, so this one consumes-and-skips. Both handlers being ours
    // makes that ordering guaranteed rather than hopeful. The belt's own scroll does NOT claim
    // (TabTooltipWheelFrom::Row): nothing after it would consume the flag, so it would eat the next notch.
    // A notch on the open card never reaches this row at all (the card's own handler takes it).
    void TerminalPage::_WireTabStripTooltipWheel()
    {
        if (_tabStripWheelWired)
        {
            return;
        }
        const auto row = TabRow();
        if (!row)
        {
            return; // not laid out yet — the next arm tries again
        }
        _tabStripWheelWired = true;
        row.AddHandler(
            UIElement::PointerWheelChangedEvent(),
            winrt::box_value(WUX::Input::PointerEventHandler{ [weak = get_weak()](const IInspectable&, const WUX::Input::PointerRoutedEventArgs& e) {
                const auto page = weak.get();
                if (!page)
                {
                    return;
                }
                if (std::exchange(page->_tooltipWheelClaimed, false))
                {
                    return; // the tab's own handler already had this notch
                }
                try
                {
                    // Whose card is up? Exactly one can be (the tip dies on pointer-exit).
                    bool found = false;
                    for (const auto& [sid, weakTab] : page->_claudeTabs)
                    {
                        const auto tab = weakTab.get();
                        if (!tab)
                        {
                            continue;
                        }
                        const auto impl = page->_GetTabImpl(tab);
                        if (!impl || !impl->AgentToolTipOpen())
                        {
                            continue;
                        }
                        found = true;
                        const auto pt = e.GetCurrentPoint(nullptr);
                        if (const auto delta = pt ? pt.Properties().MouseWheelDelta() : 0; delta != 0 && page->_ScrollTabAgentToolTip(tab, delta, TabTooltipWheelFrom::Row))
                        {
                            e.Handled(true);
                        }
                        break;
                    }
                    // The belt's own throttled trace: a notch that reached the ROW but found no open card
                    // is a DIFFERENT failure from one that never arrived at all (see the item handler).
                    if (const auto nowTick = ::GetTickCount64(); !found && nowTick - page->_tooltipWheelLogTick > 400)
                    {
                        page->_tooltipWheelLogTick = nowTick;
                        ::Agentmaster::AppendStateLog(L"hooks.log", L"[tooltip-wheel] row: no open card\n"); // newline-terminated: keeps the next record on its own stamped line
                    }
                }
                catch (...)
                {
                    ::Agentmaster::AgentLogCaughtException(L"tab-strip tooltip wheel belt");
                }
            } }),
            true /* handledEventsToo — the strip's own scroller may have taken it first */);
    }

    // Agentmaster (tab tooltip — WHEEL SCROLL): a fresh hover starts at the top of the body. Called from
    // the PointerEntered build hook, so it covers the case the rebuild does not: an UNCHANGED signature
    // re-hosts nothing, so the very same card element (still shifted where you left it last time) is what
    // the next hover would show. Shared by every surface: `surfaceKey` is the card's scroll-state key (the
    // session id for a tab's card, SidePanelToolTipKey(id) for a side-panel card). It also puts the bar in its
    // REST look (kTtScrollBarRestOpacity: shown when that card's body overflows, hidden when it fits), so a card
    // re-shown unchanged opens with its bar already showing — such a card gets no SizeChanged to do it. A card
    // that was never laid out reads "fits" here and is painted by its first layout instead. Never throws beyond
    // the logged-and-contained _SyncTabTooltipScrollBar.
    //   surfaceKey — the card whose scroll state to reset; a key with no adopted card does nothing.
    void TerminalPage::_ResetTabAgentToolTipScroll(const std::wstring& surfaceKey)
    {
        if (_tabTooltipScroll.find(surfaceKey) == _tabTooltipScroll.end())
        {
            return;
        }
        if (_tabTooltipScrollFadeTimer)
        {
            _tabTooltipScrollFadeTimer.Stop(); // a pending settle would step the rest look we are about to paint
        }
        _tabTooltipScrollFadeSession.clear();
        _SyncTabTooltipScrollBar(surfaceKey, 0.0, ::kTtScrollBarRestOpacity);
    }

    // Agentmaster (tab tooltip — WHEEL SCROLL): (re)start the scrollbar's settle. Every notch restarts the
    // hold, so the bar stays fully lit while you are scrolling and only steps back down to its REST look
    // (kTtScrollBarRestOpacity — still shown: the bar of a scrollable card never disappears while the card
    // is up) once you stop — the overlay-scrollbar behavior, hand-rolled because the card can host no
    // ScrollViewer to get it for free. ONE timer per window is enough: exactly one tooltip is ever on screen
    // (a tab's OR a side-panel card's — `surfaceKey` names whose bar the timer holds, the same key
    // _SyncTabTooltipScrollBar takes).
    //   surfaceKey — the card whose bar was just lit by the wheel.
    //   throws     — whatever creating the DispatcherTimer throws (the wheel paths' catches contain it).
    void TerminalPage::_ArmTabTooltipScrollBarFade(const std::wstring& surfaceKey)
    {
        _tabTooltipScrollFadeSession = surfaceKey;
        _tabTooltipScrollFadeHolding = true;
        if (!_tabTooltipScrollFadeTimer)
        {
            _tabTooltipScrollFadeTimer = WUX::DispatcherTimer{};
            _tabTooltipScrollFadeTimer.Tick([weak = get_weak()](const IInspectable& sender, const IInspectable&) {
                if (auto self = weak.get())
                {
                    self->_OnTabTooltipScrollBarFadeTick();
                }
                else if (const auto t = sender.try_as<WUX::DispatcherTimer>())
                {
                    t.Stop(); // page destroyed — stop ticking (UI thread, safe)
                }
            });
        }
        _tabTooltipScrollFadeTimer.Stop();
        _tabTooltipScrollFadeTimer.Interval(std::chrono::milliseconds(::kTtScrollBarHoldMs));
        _tabTooltipScrollFadeTimer.Start();
    }

    // Agentmaster (tab tooltip — WHEEL SCROLL): the settle tick, in two phases on one timer — first the long
    // hold after the last notch, then a short step-down from the lit bar to its REST opacity, where it stays
    // for as long as the card is up (a hand-rolled fade: an animation inside ToolTip content is more moving
    // parts than this surface has earned). It only ever LOWERS the bar: one already at or below the rest look
    // — a body that stopped overflowing, painted 0 by a resync, or a bar the viewport's SizeChanged already
    // put back to rest — is left as it is, so a card that cannot scroll never gets a bar from here.
    // Throws nothing: a XAML failure is logged (Rule #18) and ends this bar's settle.
    void TerminalPage::_OnTabTooltipScrollBarFadeTick()
    {
        if (!_tabTooltipScrollFadeTimer)
        {
            return;
        }
        if (_tabTooltipScrollFadeHolding)
        {
            _tabTooltipScrollFadeHolding = false; // the hold elapsed — switch to the fade cadence
            _tabTooltipScrollFadeTimer.Stop();
            _tabTooltipScrollFadeTimer.Interval(std::chrono::milliseconds(::kTtScrollBarFadeStepMs));
            _tabTooltipScrollFadeTimer.Start();
            return;
        }
        bool settled = true; // no card / no bar any more counts as settled: nothing left to step
        try
        {
            if (const auto it = _tabTooltipScroll.find(_tabTooltipScrollFadeSession); it != _tabTooltipScroll.end())
            {
                if (const auto thumb = it->second.thumb.get())
                {
                    if (const double now = thumb.Opacity(); now > ::kTtScrollBarRestOpacity)
                    {
                        // One step down, floored at the rest look — never below it: the bar stays shown.
                        const double left = std::max(::kTtScrollBarRestOpacity, now - ::kTtScrollBarFadeStep);
                        thumb.Opacity(left);
                        settled = left <= ::kTtScrollBarRestOpacity;
                    }
                }
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_OnTabTooltipScrollBarFadeTick");
            settled = true; // give up on this bar rather than tick forever
        }
        if (settled)
        {
            _tabTooltipScrollFadeTimer.Stop();
            _tabTooltipScrollFadeSession.clear();
        }
    }

    // Agentmaster (LAZY tab tooltip — the CPU fix): arm the EVENT-DRIVEN rebuild for a managed tab. The
    // rich card used to be rebuilt for EVERY managed tab on EVERY ~2.5s liveness sweep AND on every
    // registry notify — on a 70-tab strip with active sessions that was a constant stream of registry
    // deep-copies + string builds + XAML card constructions on the UI thread for tooltips nobody was
    // hovering (the measured 65%-of-a-core burn; the seconds-granularity "ago" line busted the content
    // signature every sweep). Now the card is built ONLY when the pointer actually enters the tab:
    // Tab::EnsureAgentToolTipHoverHook wires PointerEntered (fires well before ToolTipService's open
    // delay, so the swap happens while the tip is closed — the safe window), and the callback resolves
    // the tab's CURRENT session at hover time (_ClaudeSessionForTab), so a /resume re-home or fork
    // re-bind never leaves it stale. Idempotent and CHEAP when already armed (one bool probe — safe to
    // call per sweep tick as the self-healing arm for tabs that entered _claudeTabs by any path, incl.
    // window-restored dormant tabs that never pass the bind funnel). The FIRST arm also builds once, so
    // the tooltip is hosted with ToolTipService before the first hover (a tooltip set mid-dwell may not
    // open until the next hover otherwise).
    void TerminalPage::_ArmTabAgentToolTipHover(const TerminalApp::Tab& tab)
    {
        if (!tab)
        {
            return;
        }
        _WireTabStripTooltipWheel(); // WHEEL SCROLL: the once-per-window belt (a bool probe once wired; retries while TabRow isn't up)
        const auto impl = _GetTabImpl(tab);
        if (!impl || impl->AgentToolTipHoverWired())
        {
            return; // steady-state per-tick cost: this bool probe, nothing else
        }
        const bool justWired = impl->EnsureAgentToolTipHoverHook(
            [weakThis = get_weak(), weakTab = winrt::make_weak(tab)]() {
                const auto self = weakThis.get();
                const auto t = weakTab.get();
                if (self && t)
                {
                    if (const auto sid = self->_ClaudeSessionForTab(t); !sid.empty())
                    {
                        // PointerEntered BUBBLES, so it re-fires as the pointer crosses the header's own
                        // inner elements (icon -> title -> close button) — i.e. repeatedly, mid-hover,
                        // while the tip is already up. The build is sig-gated and harmless there, but the
                        // scroll reset is NOT: it would snap a reader back to the top of the body every
                        // time they nudged the mouse. So reset only on a hover that starts CLOSED.
                        const auto impl = self->_GetTabImpl(t);
                        const bool tipOpen = impl && impl->AgentToolTipOpen();
                        self->_UpdateTabAgentToolTip(t, sid); // hover-time build: fresh state + fresh "ago", kicks the mtime-gated summary load
                        if (!tipOpen)
                        {
                            self->_ResetTabAgentToolTipScroll(sid); // WHEEL SCROLL: a fresh hover starts at the top of the body
                        }
                    }
                }
            },
            // WHEEL SCROLL: the same hook wires the tab header's PointerWheelChanged (source Owner), and every
            // ToolTip the host creates feeds this callback too (source Card): the card is hit-testable, and
            // the framework keeps it open while the pointer rests on it, so a reader scrolls it from the tab
            // OR from the card itself. Only the header's notch claims the row belt (TabTooltipWheelFrom::Item).
            [weakThis = get_weak(), weakTab = winrt::make_weak(tab)](int delta, AgentToolTipWheelSource source) -> bool {
                const auto self = weakThis.get();
                const auto t = weakTab.get();
                const auto from = source == AgentToolTipWheelSource::Card ? TabTooltipWheelFrom::Card : TabTooltipWheelFrom::Item;
                return (self && t) ? self->_ScrollTabAgentToolTip(t, delta, from) : false;
            });
        if (justWired)
        {
            if (const auto sid = _ClaudeSessionForTab(tab); !sid.empty())
            {
                // Arm-build once so the FIRST hover opens a hosted card — header only (kickSummary=false):
                // the transcript analyze waits for a real hover, so arming a restored 60-tab strip costs
                // 60 small card builds, not 60 whole-transcript parses.
                _UpdateTabAgentToolTip(tab, sid, /* swapWhileOpen */ false, /* kickSummary */ false);
            }
        }
    }

    // Agentmaster (tab tooltip): resolve + stat + analyze the session's transcript OFF the UI thread, and
    // on a transcript growth render the session-end.js Summary box (full=false: numbered messages + files,
    // NO header -- the card already shows state/title/dir) into the per-session cache, then re-host every
    // surface waiting for it (its tab card, its side-panel card — _tabTooltipSummaryWaiters). mtime-gated (a
    // quiet session is one stat) + in-flight-guarded (one load per session at a time); mirrors the
    // AgentTabOverlay summary panel's off-thread caching. Codex uses its rollout analog. LAZY: reached only
    // from a hover build (_PushSessionToolTipCard with kickSummary), never per tick — so the whole-transcript
    // re-analyze runs at human-hover cadence, not 4s x N tabs (the pool burn).
    //   sessionId — the session to load (the cache + in-flight + waiter key).
    //   codex     — true for a managed Codex session (its rollout is read instead of a Claude transcript).
    //   codexId   — the Codex rollout uuid (SessionInfo::codexSessionId); ignored for Claude.
    //   forkParentId — Claude only (empty otherwise): the session's fork source. A fork with no messages of
    //               its own yet has no transcript, so the card summarizes its source's — what the summary
    //               panel shows for it (ResolveClaudeDisplayTranscript). That path is never cached, so the
    //               card switches to the fork's own transcript on the first hover after it appears.
    //   cwd       — the session's effective working dir (shown in the box's Dir line on a full render).
    // Never throws (a fire_and_forget must not: an escape is std::terminate) — the inner try contains the
    // background analyze, the outer one the UI-thread hop, and each waiter's re-host has its own catch.
    winrt::fire_and_forget TerminalPage::_EnsureTabTooltipSummary(winrt::hstring sessionId, bool codex, winrt::hstring codexId, winrt::hstring forkParentId, winrt::hstring cwd)
    {
        const std::wstring id{ sessionId };
        if (id.empty() || _tabTooltipSummaryInFlight.count(id))
        {
            co_return; // already loading this session's summary
        }
        auto strongThis{ get_strong() };
        _tabTooltipSummaryInFlight.insert(id);

        // Agentmaster (extra-safe): this is a fire_and_forget — ANY exception that escapes it
        // std::terminates the app (the _RefreshPromptNavCache / _ScrollAdjacentPrompt idiom). Two throw
        // classes lurk here: (1) the OFF-THREAD transcript resolve/stat/analyze/render — a corrupt or huge
        // .jsonl / rollout, a std::bad_alloc, an out_of_range (AnalyzeSessionTranscript self-contains, but
        // RenderSessionSummaryBox / RenderCodexSummaryBox / ReadCodexRolloutInfo do NOT); and (2) the
        // UI-thread re-host / resume_foreground — a teardown-race resume throw, or _UpdateTabAgentToolTip
        // building XAML. The INNER try contains (1) on the background thread (so it never touches the
        // UI-thread maps and we still reach the resume_foreground cleanup); the OUTER try is the
        // terminate-net for (2). On any failure we simply leave the header-only card — never crash over a
        // tooltip.
        try
        {
            // Snapshot the cached path/mtime + the display toggles on the UI thread, before going background.
            std::wstring cachedPath;
            int64_t cachedMtime = 0;
            if (const auto it = _tabTooltipSummary.find(id); it != _tabTooltipSummary.end())
            {
                cachedPath = it->second.path;
                cachedMtime = it->second.mtime;
            }
            const bool wrapNewlines = _appSettings.summaryPanelWrapNewlines;
            // Agentmaster (tab tooltip): the hover card ALWAYS trims its messages, independent of the
            // summary PANEL's global "Truncate long messages" toggle (AppSettings::summaryPanelTruncate).
            // The tooltip is a compact, read-only card with NO button to control trimming — so turning
            // truncation OFF in the panel (which owns the toggle) must not bloat the tooltip into a
            // screen-tall wall of full messages. This also aligns the Claude branch with the Codex branch
            // below, which already renders via SummaryEscapeMsg's truncate=true default. (Wrap still
            // follows the global toggle; only trimming is pinned ON here.)
            const bool truncate = true;
            // Agentmaster (the rich card's whole conversation): the card lists the conversation exactly as the summary
            // panel does, so it follows the panel's ⏮ toggle (AppSettings::summaryPanelShowHistory, default ON): ON =
            // every prompt of the whole conversation, OFF = the part after the last /compact alone (the classic view).
            // The registry answers the chain's recorded links and the earlier sessions' titles off the UI thread.
            const bool showHistory = _appSettings.summaryPanelShowHistory;
            const auto registry = _sessionRegistry;
            const std::wstring codexUuid{ codexId };
            const std::wstring forkParent{ forkParentId };
            const std::wstring dir{ cwd };

            co_await winrt::resume_background();

            std::wstring path = cachedPath;
            int64_t mtime = 0;
            std::wstring body;
            bool rendered = false;
            bool viaForkSource = false; // `path` is the fork SOURCE's transcript (this fork has none of its own yet)
            try
            {
                if (path.empty())
                {
                    if (codex)
                    {
                        path = ::Agentmaster::ResolveCodexRolloutPathIn(::Agentmaster::CodexDefaultHome(), codexUuid);
                    }
                    else
                    {
                        // The session's own transcript, else (a fork with no messages yet) its fork source's.
                        auto display = ::Agentmaster::ResolveClaudeDisplayTranscript(id, forkParent);
                        path = std::move(display.path);
                        viaForkSource = !display.forkSourceId.empty();
                    }
                }
                if (!path.empty())
                {
                    WIN32_FILE_ATTRIBUTE_DATA fad{};
                    if (::GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad))
                    {
                        ULARGE_INTEGER li{};
                        li.LowPart = fad.ftLastWriteTime.dwLowDateTime;
                        li.HighPart = fad.ftLastWriteTime.dwHighDateTime;
                        mtime = static_cast<int64_t>(li.QuadPart);
                    }
                }
                if (!path.empty() && (mtime != cachedMtime || cachedMtime == 0))
                {
                    if (codex)
                    {
                        const auto cinfo = ::Agentmaster::ReadCodexRolloutInfo(path, 0 /* whole file */, 200 /* prompts */);
                        // Newest first like every summary list (kSummaryListOrder, the owner's pick of 2026-11-28): the
                        // latest prompt is the card's first body line, the numbers counting down to 1.
                        body = ::Agentmaster::RenderCodexSummaryBox(cinfo, std::wstring{}, dir, path, std::wstring{}, std::wstring{}, std::wstring{}, /*full*/ false, ::Agentmaster::kSummaryListOrder);
                    }
                    else
                    {
                        auto a = ::Agentmaster::AnalyzeSessionTranscript(path, 0 /* whole file */);
                        // The Messages are the WHOLE conversation, numbered 1..N like the summary panel's
                        // (BuildSummaryConversation over CollectConversationUpstream: the earlier sessions this one
                        // continues, its own parts before each /compact, then its current part). `a.userMsgs` alone is
                        // only the part after the LAST /compact — AnalyzeSessionTranscript restarts it at each boundary
                        // — so a session auto-compacted since its last prompt listed no message at all (the owner's
                        // report of 2026-11-20: session 8da2a63d, 11 prompts, its 8th auto-compaction after the last).
                        // The walk never throws (an unreadable chain reads as none) and is cached per transcript, so a
                        // reload pays a stat and a lookup.
                        const auto upstream = ::Agentmaster::CollectConversationUpstream(std::filesystem::path{ path }, TtRecordedPredecessorLookup(registry));
                        auto rows = ::Agentmaster::BuildSummaryConversation(a, upstream, showHistory, [&registry](const std::wstring& sid) {
                            return TtSessionTitleOf(registry, sid);
                        });
                        // The card's separators show their LABEL ("358db618", "fork 358db618": SummarySeparatorLabel,
                        // the panel's own rule text) on an inert rule — the panel's clickable rule copies the id, the
                        // card has no click. The renderer writes a separator row's sessionId after the mark, so this
                        // local copy of the rows carries the label there.
                        for (auto& row : rows)
                        {
                            if (!row.sessionId.empty())
                            {
                                row.sessionId = ::Agentmaster::SummarySeparatorLabel(row, 8);
                            }
                        }
                        // Newest first (kSummaryListOrder — the owner's request of 2026-11-28: "In the tooltip of a session
                        // we have 1. 2. 3. ... messages. this order should be reversed"): the latest prompt is the card's
                        // first body line and the older ones are below it, reached with the wheel; every prompt keeps the
                        // summary panel's number for it (the list reads N … 1). The labeled rules land mirrored, still
                        // between the same two prompts. The body's line cap (TtBuildTooltipCard's kTtBodyMaxLines) now
                        // cuts the OLDEST prompts of a very long conversation, never the latest.
                        body = ::Agentmaster::RenderSessionSummaryBox(a, std::wstring{}, dir, path, std::wstring{}, std::wstring{}, std::wstring{}, a.planFilePath, /*full*/ false, wrapNewlines, truncate, &rows, ::Agentmaster::kSummaryListOrder);
                    }
                    rendered = true;
                }
            }
            catch (...)
            {
                // Contained on the BACKGROUND thread (no UI-map access here) — fall through to the
                // resume_foreground cleanup so the in-flight guard is always cleared. Leave the
                // header-only card (body stays empty).
                ::Agentmaster::AgentLogCaughtException(L"_EnsureTabTooltipSummary analyze (contained)");
            }

            co_await wil::resume_foreground(Dispatcher());
            _tabTooltipSummaryInFlight.erase(id);
            // Take every surface that asked for THIS load (registered by _PushSessionToolTipCard while the
            // check was due) — taken whether or not a transcript exists yet, so a never-prompted session's
            // waiters don't linger; the next hover re-registers.
            std::unordered_map<std::wstring, std::function<void()>> waiters;
            if (const auto w = _tabTooltipSummaryWaiters.find(id); w != _tabTooltipSummaryWaiters.end())
            {
                waiters = std::move(w->second);
                _tabTooltipSummaryWaiters.erase(w);
            }
            if (!path.empty())
            {
                auto& slot = _tabTooltipSummary[id];
                // A fork SOURCE's path is not cached: the next load re-resolves, so the card moves to the
                // fork's own transcript as soon as its first message creates it. The mtime is still kept, so
                // a re-resolve that finds the same unchanged source transcript skips the re-render.
                slot.path = viaForkSource ? std::wstring{} : path;
                slot.mtime = mtime;
                if (rendered)
                {
                    slot.body = winrt::hstring{ body };
                }
                // Re-host each waiting card with the now-loaded / refreshed body. The push recomputes the
                // signature (new mtime) so it re-hosts. swapWhileOpen: the hover that kicked this load is likely
                // still showing the header-only card — the one-shot open-swap grant lets the body land IN the
                // open tip (the single moment the "no Content swap while open" rule is wrong — the user is
                // waiting for it). ⚠ kickSummary=false — every re-host (each waiter's lambda passes it) must
                // NEVER schedule another analyze. The 4s lastCheckMs throttle canNOT contain it here, because at
                // fleet scale the analyze routinely OUTLIVES 4s (a multi-MB transcript + N in-flight parses
                // contending on the pool), so a default kick re-armed the next analyze on every completion — a
                // PERPETUAL per-tab [stat → whole-file parse → card rebuild] loop, contention-locked (more loops ⇒
                // slower analyzes ⇒ every loop certainly past the throttle). Live-diagnosed 2026-08-29 on the
                // release instance: 38 active sessions, the ONE Emperor UI thread at ~80% of a core for 2 days
                // grinding TtBuildTooltipCard re-measures (sampled stacks all in this completion path), with
                // 22–39s [ui-stall] episodes when builds stacked. Freshness rides real hovers instead: each
                // PointerEntered re-checks (>4s apart), so an open tip gets its body landed ONCE and a new hover
                // re-analyzes — human cadence, never loop cadence.
                for (auto& [surfaceKey, rehost] : waiters)
                {
                    if (!rehost)
                    {
                        continue;
                    }
                    // Each surface on its own: one card whose XAML build throws must not cost the other its body.
                    try
                    {
                        rehost();
                    }
                    catch (...)
                    {
                        ::Agentmaster::AgentLogCaughtException(L"_EnsureTabTooltipSummary re-host");
                    }
                }
            }
            // path empty => no transcript yet (never prompted): leave the header-only card. The in-flight
            // flag was already cleared above, so a later hover retries.
        }
        catch (...)
        {
            // Terminate-net for a resume_foreground teardown-race throw. Deliberately does NOT touch the
            // UI-thread maps (we may be off-thread on a resume failure; on a UI-thread throw the in-flight flag
            // was already erased above). A leaked flag can only happen on teardown, where the map dies with the
            // page — moot. Never rethrow.
            ::Agentmaster::AgentLogCaughtException(L"_EnsureTabTooltipSummary");
        }
    }

    // Agentmaster (tab status-dot RED FLASH): the attention cue. When a hosted session goes from
    // Running to one of the "it's on you / at rest" states — Idle, WaitingForInput (waiting-for-you),
    // or NeedsApproval (approval-required) — while its tab is NOT the one you're looking at, that tab's
    // status-dot OUTLINE flashes red until you switch to the tab. "The current tab of the ACTIVE window
    // is always considered visited", so the tab you are looking at never flashes — but the selected tab
    // of a BACKGROUND window does (you were in another app when it finished), until the window is
    // activated again (_OnAgentWindowActivated) — the same `_activated && focused` rule the toasts'
    // "Skip when the tab is focused" uses, and what makes the taskbar unread count (NOTIFICATIONS.md
    // section 8) count the session you were watching before you switched away. The trigger is precisely
    // the Running -> {Idle / WaitingForInput / NeedsApproval} edge (NOT -> Done or -> Error), so we
    // remember each hosted session's last state. Any move OUT of a target state — back to Running
    // (working again), or to Done / Error — clears the flash; a target -> target move (e.g. the
    // WaitingForInput -> Idle cache decay) keeps it flashing until you visit. UI thread (the observer hop).
    void TerminalPage::_EvaluateAgentFlash(const std::wstring& sessionId, const TerminalApp::Tab& tab, ::Agentmaster::SessionState newState, bool live)
    {
        using ::Agentmaster::SessionState;
        if (!live)
        {
            // Archived/closed: stop any flash AND forget the last state, so if this session is later
            // RESTORED its first update starts a fresh track (no phantom Running -> other edge that
            // would spuriously flash a freshly resumed tab opened in the background). A manual Mark
            // Unread also does not survive archive/close.
            _StopAgentFlash(sessionId);
            _ClearSessionUnread(sessionId);
            _agentFlashLastState.erase(sessionId);
            _agentFlashRunSpan.erase(sessionId); // forget the Running span with the state (same rule)
            return;
        }

        // Agentmaster (Waiting-for-you "unread" model): if this hosted session's tab is the one you're
        // looking at (the focused tab of the ACTIVE window), it counts as READ — so a turn that completes
        // while you sit in the tab is read immediately (and may decay after the timeout, rather than waiting
        // for a switch-away-and-back). The `_activated` half keeps a BACKGROUND window's selected tab unread
        // until you come back to it (_OnAgentWindowActivated stamps it then), consistent with the flash
        // below. Stamped on every update for the watched tab; cheap + quiet + monotonic.
        if (_activated && tab == _GetFocusedTab())
        {
            _MarkSessionRead(sessionId);
        }

        const auto prevIt = _agentFlashLastState.find(sessionId);
        const bool hadPrev = (prevIt != _agentFlashLastState.end());
        const auto prev = hadPrev ? prevIt->second : SessionState::Idle;
        _agentFlashLastState[sessionId] = newState;

        // Agentmaster: track the CURRENT Running span for the answer-blip flash floor below. Stamped on
        // the ENTRY edge only (X -> Running), so the span measures this run, and remembering whether it
        // came from NeedsApproval (the answer release) is what keeps the floor off every other edge.
        if (newState == SessionState::Running)
        {
            if (prev != SessionState::Running)
            {
                _agentFlashRunSpan[sessionId] = AgentRunSpan{ TtNowMs(), hadPrev && prev == SessionState::NeedsApproval };
            }
        }

        // We flash ONLY for the "now it's on you / at rest" states: Idle, WaitingForInput
        // (waiting-for-you), NeedsApproval (approval-required). Any other state — Running (working
        // again), Done (finished clean), or Error — is NOT one we flash for, so a move there stops any
        // existing flash. (This is also how "back to Running" clears it.)
        const bool isTarget = (newState == SessionState::Idle ||
                               newState == SessionState::WaitingForInput ||
                               newState == SessionState::NeedsApproval);
        if (!isTarget)
        {
            _StopAgentFlash(sessionId);
            return;
        }

        // newState is a target state. START the flash only on the Running -> target EDGE, and only on
        // an UNVISITED tab. A target -> target move (e.g. the WaitingForInput -> Idle cache decay)
        // leaves an existing flash alone — still on you until you visit the tab.
        if (hadPrev && prev == SessionState::Running)
        {
            // Agentmaster: suppress ONLY the post-answer blip — a Running that was entered from
            // NeedsApproval (the user answered) and ended within kFlashMinRunSpanAfterAnswerMs. Before
            // the answer-release synths this shape was NeedsApproval -> WaitingForInput, a target ->
            // target move that never flashed; without this floor every answered question would newly
            // flash its tab. A longer post-answer run still flashes (it genuinely needs you again), and
            // no other edge is touched. See ShouldSuppressAnswerBlipFlash.
            int64_t runSpanMs = 0;
            bool fromNeedsApproval = false;
            if (const auto rit = _agentFlashRunSpan.find(sessionId); rit != _agentFlashRunSpan.end())
            {
                runSpanMs = TtNowMs() - rit->second.sinceMs;
                fromNeedsApproval = rit->second.fromNeedsApproval;
            }
            _agentFlashRunSpan.erase(sessionId); // the run ended; the next entry edge re-stamps it
            if (::Agentmaster::ShouldSuppressAnswerBlipFlash(newState, fromNeedsApproval, runSpanMs))
            {
                return; // leave any existing flash as-is, exactly like the old target -> target path
            }
            if (_activated && tab == _GetFocusedTab())
            {
                _StopAgentFlash(sessionId); // the current tab of the ACTIVE window is always considered visited
            }
            else
            {
                // An unvisited tab — or the selected tab of a window you are NOT looking at (another app is in
                // front): flash, and count it on the taskbar, until a visit or the window's reactivation clears it.
                _StartAgentFlash(sessionId);
            }
        }
        // else: target -> target (or first sight) — leave any existing flash as-is.
    }

    // Agentmaster (System notifications — the Settings cog's "Notifications" tab): the Windows-toast
    // twin of _EvaluateAgentFlash, on the SAME registry-observer push but with its OWN edge tracker
    // (deliberately not sharing _agentFlashLastState — the flash holds/erases its map on its own rules,
    // and coupling them would let a change in one silently break the other). The rule: when a hosted
    // session's state leaves RUNNING for anything else, raise a toast
    //     <session title>
    //     Has completed after <2h30m> and is <status>
    // gated by the per-target-state switches (default all ON == "Running to anything else") and the
    // "skip when focused" rule. Because _UpdateTabAgentDot only reaches this for a session hosted in
    // THIS window's _claudeTabs, exactly one window fires per transition. UI thread (the observer hop).
    // Agentmaster (System notifications — spurious-completion hold): the external-work signal at
    // TOAST time, for ONE session — the same two raw inputs the scanner's outlived-turn expression
    // reads (claude's own busy/shell heartbeat; fresh subagent/tool-result side files), evaluated on
    // demand. presenceStatus is the registry's S-lane copy (<= ~2s stale — a real Stop leaves "busy"
    // lingering one survey tick, which is exactly why a held toast costs ~one sweep tick before it
    // fires); the side-file probe (two FindFirstFile enumerations) is paid only when presence alone
    // doesn't decide. `what` receives the human-readable reason for the [notify-hold] log.
    static bool AgentExternalWorkSignal(const ::Agentmaster::SessionInfo& s, bool& presenceWorking, bool& subagentFresh, std::wstring& what)
    {
        presenceWorking = ::Agentmaster::PresenceIsWorking(s.presenceStatus);
        subagentFresh = false;
        if (presenceWorking)
        {
            what = L"presence=" + s.presenceStatus;
            return true;
        }
        if (!s.workingDir.empty() && !s.id.empty())
        {
            const std::wstring path = ::Agentmaster::ClaudeProjectsDir() + L"\\" + ::Agentmaster::EncodeCwdToProjectDir(s.workingDir) + L"\\" + s.id + L".jsonl";
            const int64_t subMs = ::Agentmaster::SubagentActivityUnixMs(path);
            if (subMs > 0 && TtNowMs() - subMs <= ::Agentmaster::kScanSubagentFreshMs)
            {
                subagentFresh = true;
                what = L"side-files";
                return true;
            }
        }
        return false;
    }

    void TerminalPage::_EvaluateAgentNotification(const std::wstring& sessionId, const TerminalApp::Tab& tab, ::Agentmaster::SessionState newState, bool live)
    {
        using ::Agentmaster::SessionState;
        if (!live)
        {
            // Archived/closed: forget the track so a later restore starts fresh — no phantom
            // Running -> X toast off a state recorded in a previous life (the _EvaluateAgentFlash
            // !live rule; also run host-gate-free at the top of _UpdateTabAgentDot, since the archive
            // seams drop _claudeTabs before this queued hop lands).
            _agentNotifyLastState.erase(sessionId);
            _agentNotifyRunningSinceMs.erase(sessionId);
            _agentToastHeld.erase(sessionId);
            _agentToastLastShownMs.erase(sessionId);
            return;
        }

        const auto prevIt = _agentNotifyLastState.find(sessionId);
        const bool hadPrev = (prevIt != _agentNotifyLastState.end());
        const auto prev = hadPrev ? prevIt->second : newState;
        _agentNotifyLastState[sessionId] = newState;

        if (newState == SessionState::Running)
        {
            // Re-entering Running CONFIRMS a held toast as spurious — the outlived-turn promotion
            // (or a genuine new turn) re-lit the session while its completion toast was on hold.
            // This push edge is the PRIMARY drop path (it lands ms after the promotion); the sweep's
            // Drop verdict is the belt.
            if (const auto heldIt = _agentToastHeld.find(sessionId); heldIt != _agentToastHeld.end())
            {
                ::Agentmaster::AppendStateLog(L"hooks.log",
                                              L"[notify-drop] " + ::Agentmaster::ShortId(sessionId) + L" re-lit running (held " +
                                                  std::to_wstring((TtNowMs() - heldIt->second.heldAtMs) / 1000) + L"s), spurious completion suppressed\n");
                _agentToastHeld.erase(heldIt);
            }
            // NOTIFICATIONS.md §11: running again, a notification still waiting for its summary is stale (dropped) and a card on
            // screen would show a finished turn that is not finished any more (closed). Its entry in the notification center stays
            // until the session is read (the ring's stop does that).
            if (_agentNotifyPending.count(sessionId) != 0 || _agentNotifyLastCard.count(sessionId) != 0)
            {
                _ForgetAgentNotification(sessionId, /*removeFromCenter*/ false);
            }
            // Entering Running: stamp the entry time — but only on a SEEN edge. A session first
            // observed already-Running (adopted / moved in mid-turn) gets no stamp; its completion
            // toast then omits the "after <duration>" clause instead of under-reporting a span
            // measured from first sight.
            if (hadPrev && prev != SessionState::Running)
            {
                _agentNotifyRunningSinceMs[sessionId] = TtNowMs();
            }
            return;
        }

        if (!hadPrev || prev != SessionState::Running)
        {
            return; // at-rest -> at-rest noise (e.g. the Waiting -> Idle decay), or first sight at rest — only the Running -> X edge notifies
        }

        // Left Running. Consume the entry stamp regardless of whether a toast ends up shown — the
        // span belongs to the turn that just ended either way (a re-entry restamps).
        int64_t runningSince = 0;
        if (const auto sinceIt = _agentNotifyRunningSinceMs.find(sessionId); sinceIt != _agentNotifyRunningSinceMs.end())
        {
            runningSince = sinceIt->second;
            _agentNotifyRunningSinceMs.erase(sinceIt);
        }

        if (!_appSettings.notificationsEnabled)
        {
            return;
        }

        // MINIMUM COMPLETION SPAN (SessionScanner's ShouldSuppressShortCompletionToast): a Running span
        // under kNotifyMinCompletionSpanMs yields NO toast at all — it is either the "0 seconds complete
        // but still running" flicker (a slow-path Stop landing ~20ms after the NEXT turn's prompt, then
        // an immediate re-light: 6e2d0b48 / 532dc9ac / e7fa7fcc / 09e226cb) or a turn too brief to be
        // worth interrupting for. Deliberately checked BEFORE the hold below, for two reasons: a doomed
        // toast is never parked, and — decisively — a HELD toast's span keeps growing, so parking a
        // short one would let it cross the floor and fire late, turning "no notification" into "a
        // delayed notification". Idle/Waiting only: NeedsApproval / Error / Done need you regardless of
        // how briefly the turn ran (an approval request routinely blocks seconds in). A span of 0 is an
        // UNOBSERVED entry (adopted mid-turn), not a short one — it is never floored.
        const int64_t runningSpan = (runningSince > 0) ? (TtNowMs() - runningSince) : 0;
        if (::Agentmaster::ShouldSuppressShortCompletionToast(newState, runningSpan))
        {
            ::Agentmaster::AppendStateLog(L"hooks.log",
                                          L"[notify-skip] " + ::Agentmaster::ShortId(sessionId) + L" running -> " + TtStateLabel(newState) +
                                              L" after " + TtSpan(runningSpan, true) + L" (under the " +
                                              std::to_wstring(::Agentmaster::kNotifyMinCompletionSpanMs / 1000) + L"s minimum)\n");
            return;
        }

        // HOLD instead of fire while external work is live (SessionScanner's ShouldHoldCompletionToast):
        // only Idle/WaitingForInput ever hold — exactly the two states the outlived-turn promotion can
        // veto (a NeedsApproval question / an Error / an exit needs you regardless of background work).
        // The liveness-ticked sweep (_SweepAgentPendingToasts) later DROPS the hold (session re-lit
        // Running — the 513d1366 spurious "waiting for you" toast) or FIRES it with the CURRENT state
        // (signal cleared / moved to a hard needs-you state / the kNotifyExternalHoldCapMs backstop).
        // Every held toast is already past the minimum-span floor above and a hold only GROWS the span,
        // so the sweep's deferred fire can never dip back under the floor.
        if (_sessionRegistry)
        {
            if (const auto info = _sessionRegistry->Get(sessionId); info && info->live)
            {
                bool presenceWorking = false;
                bool subagentFresh = false;
                std::wstring what;
                AgentExternalWorkSignal(*info, presenceWorking, subagentFresh, what);
                if (::Agentmaster::ShouldHoldCompletionToast(newState, presenceWorking, subagentFresh))
                {
                    _agentToastHeld[sessionId] = AgentHeldToast{ newState, runningSince, TtNowMs() };
                    ::Agentmaster::AppendStateLog(L"hooks.log",
                                                  L"[notify-hold] " + ::Agentmaster::ShortId(sessionId) + L" running -> " + TtStateLabel(newState) +
                                                      L" (external work live: " + what + L")\n");
                    return;
                }
            }
        }

        // Agentmaster (HOOKS.md "Connection lost mid-response — the automatic restart"): a cut-off response this window is
        // restarting by itself is not the user's to fix — the toast waits on the restart's track and shows only if the restart
        // does not heal the session (_ReleaseConnectionLostRestartToast); a healed session drops it. The edge bookkeeping above
        // (the last state, the consumed Running stamp) stands either way.
        if (newState == SessionState::Error && _HoldToastForConnectionLostRestart(sessionId, runningSince))
        {
            return;
        }

        _FireAgentCompletionToast(sessionId, tab, newState, runningSince, 0);
    }

    // Agentmaster (System notifications): the FIRE half of _EvaluateAgentNotification — everything
    // downstream of the edge/hold decision, shared by the immediate path and the sweep's deferred
    // fire so the two can never drift: the per-state cog switch, the focused-tab skip, the
    // per-session double-toast guard, title/body build, the [notify] log (+ "held Ns" when
    // deferred), and the toast itself. `state` is the state at FIRE time (a held toast passes the
    // re-read CURRENT state — the body says what the session is NOW); runningSinceMs is the
    // Running-entry stamp consumed at the edge (0 == entry unseen -> no "after <span>" clause).
    void TerminalPage::_FireAgentCompletionToast(const std::wstring& sessionId, const TerminalApp::Tab& tab, ::Agentmaster::SessionState state, int64_t runningSinceMs, int64_t heldForMs)
    {
        using ::Agentmaster::SessionState;
        if (!_appSettings.notificationsEnabled)
        {
            return; // master toggled off (possibly mid-hold)
        }
        bool wanted = false;
        switch (state)
        {
        case SessionState::WaitingForInput:
            wanted = _appSettings.notifyOnWaiting;
            break;
        case SessionState::NeedsApproval:
            wanted = _appSettings.notifyOnNeedsApproval;
            break;
        case SessionState::Idle:
            wanted = _appSettings.notifyOnIdle;
            break;
        case SessionState::Done:
            wanted = _appSettings.notifyOnDone;
            break;
        case SessionState::Error:
            wanted = _appSettings.notifyOnError;
            break;
        default:
            break; // Running never fires (the edge returns on it; DecideHeldToast Drops on it)
        }
        if (!wanted)
        {
            return; // this target state is muted in the cog (re-checked at fire time — a hold can outlive a cog Save)
        }
        // "Skip when the tab is focused": this window is the ACTIVE one AND the session's tab is its
        // focused tab — you watched it finish (the flash ring's "the current tab is always considered
        // visited" rule, applied to toasts). A focused tab in a BACKGROUND window still notifies.
        // Re-checked at fire time for a held toast: the user may have visited the tab during the hold.
        if (_appSettings.notifySuppressFocused && _activated && tab == _GetFocusedTab())
        {
            return;
        }
        // Double-toast guard: at most one SHOWN toast per session per kNotifyDuplicateToastMs window —
        // a Waiting -> Running -> Waiting flap otherwise toasts on every Waiting entry (the Action
        // Center's Tag+Group replace dedupes the pile, not the interruptions).
        const int64_t now = TtNowMs();
        if (const auto lastIt = _agentToastLastShownMs.find(sessionId);
            lastIt != _agentToastLastShownMs.end() && ::Agentmaster::ShouldSuppressDuplicateToast(now, lastIt->second))
        {
            ::Agentmaster::AppendStateLog(L"hooks.log",
                                          L"[notify-dedupe] " + ::Agentmaster::ShortId(sessionId) + L" running -> " + TtStateLabel(state) +
                                              L" suppressed (last toast " + std::to_wstring((now - lastIt->second) / 1000) + L"s ago)\n");
            return;
        }
        // 2026-11-25 (the user's "only one toast of the same error type can be created in 5m (others are no-op if was within recent
        // 5m)"; ConnectionLostRestart.h ErrorToastThrottle): an Error toast passes the APP-WIDE throttle by error type — the row's
        // HTTP status, else its first line with the digits folded — so an outage that stops a whole fleet on "API Error:
        // Overloaded" toasts once, not once per session. Checked last, right before the toast shows: a toast the switches above
        // would not show must not spend the type's five minutes. The automatic restart's give-up toast passes the same throttle.
        if (state == SessionState::Error && _sessionRegistry)
        {
            std::wstring errorText;
            int errorStatus = 0;
            if (const auto errInfo = _sessionRegistry->GetWithoutQueue(sessionId))
            {
                errorText = errInfo->errorMessage;
                errorStatus = errInfo->errorStatus;
            }
            const std::wstring typeKey = ::Agentmaster::ErrorToastTypeKey(errorText, errorStatus);
            if (!::Agentmaster::SharedErrorToastThrottle().Allow(typeKey, now))
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[notify-throttle] " + ::Agentmaster::ShortId(sessionId) + L" running -> " + TtStateLabel(state) +
                                                                L" not shown: a toast of the same error type (" + typeKey + L") showed within the last 5 min\n");
                return;
            }
        }

        // Line 1: the session title (ONE value, Rule #11) — read fresh from the registry, falling back
        // to the tab's text (an unbound rename edge), then a generic label (a title is never empty in
        // practice — DeriveSessionTitle).
        std::wstring title;
        if (_sessionRegistry)
        {
            if (const auto info = _sessionRegistry->Get(sessionId))
            {
                title = info->title;
            }
        }
        if (title.empty() && tab)
        {
            title = std::wstring{ tab.Title() };
        }
        if (title.empty())
        {
            title = L"Agent session";
        }

        // Line 2: "Has completed after 2h30m and is waiting for you" — the Running span via TtSpan
        // (the tooltip's compact form), omitted when the entry wasn't observed.
        std::wstring body = L"Has completed";
        std::wstring span;
        if (runningSinceMs > 0)
        {
            span = TtSpan(now - runningSinceMs, true);
            body += L" after " + span;
        }
        body += L" and is ";
        body += TtStateLabel(state);

        // Line 3: WHICH request just came back — a one-line truncation of the prompt whose turn just
        // finished, quoted. Lines 1+2 identify the session and its outcome but never what it was
        // DOING, which is the missing half when several sessions finish while you are elsewhere: a
        // title tells you the folder, not the task. Sourced from the registry queue's newest Sent
        // entry (::Agentmaster::LastDeliveredPrompt — the same record the Auto Testing's SENT summary
        // renders, so it covers a prompt typed straight into the ConPTY as well as one we injected).
        // OMITTED ENTIRELY when there is no delivered prompt (a never-prompted launch, a managed
        // Codex — no prompt records — or a session adopted after its last turn): the toast then reads
        // exactly as it did before, two lines. Prefer the prompt BODY, falling back to its short
        // label, mirroring the overlay's row-3 choice.
        std::wstring prompt;
        if (_sessionRegistry)
        {
            if (const auto info = _sessionRegistry->Get(sessionId))
            {
                if (const auto* p = ::Agentmaster::LastDeliveredPrompt(info->queue))
                {
                    prompt = ::Agentmaster::PromptPreviewLine(!p->text.empty() ? p->text : p->label,
                                                              ::Agentmaster::kNotifyPromptPreviewChars);
                }
            }
        }
        ::Agentmaster::AppendStateLog(L"hooks.log",
                                      L"[notify] " + ::Agentmaster::ShortId(sessionId) + L" running -> " + TtStateLabel(state) +
                                          (span.empty() ? std::wstring{} : (L" (after " + span + L")")) +
                                          (heldForMs > 0 ? (L" (held " + std::to_wstring(heldForMs / 1000) + L"s)") : std::wstring{}) +
                                          (prompt.empty() ? L" (no prompt line)" : L"") + L"\n");
        _agentToastLastShownMs[sessionId] = now;
        // NOTIFICATIONS.md §11 (2026-11-27): the notification is COMPOSED, not shown at once — it waits for its AI summary (at
        // most kNotifySummaryWaitMs, the user's "wait for the summary") and its status icon picture, then goes out as
        // Agentmaster's card or as Windows' own notification (_DeliverAgentNotification). The double-toast stamp above is taken
        // NOW, at the decision, so a flap during the wait cannot compose a second one.
        _ComposeAgentNotification(sessionId, state, std::move(title), std::move(body), std::move(span), std::move(prompt));
    }

    // Agentmaster (System notifications): sweep the HELD completion toasts on the liveness tick
    // (~2.5s cadence). Per held session, re-read the registry + the external-work signal and let the
    // pure DecideHeldToast rule: DROP when the session re-lit Running (the outlived-turn promotion
    // confirmed the completion spurious — the belt behind the push edge's primary drop) or left the
    // fleet; FIRE when the signal cleared (the common one-tick "busy" linger), the session moved to a
    // hard needs-you state, or the kNotifyExternalHoldCapMs backstop elapsed; KEEP otherwise. A
    // deferred fire passes the CURRENT state, and _FireAgentCompletionToast re-applies the cog
    // switches / focused-skip / double-toast guard at fire time. Mirrors _ScanPendingInput's
    // marshal + terminate-net shape (the probe ticks on the scanner thread; the Impl resumes onto
    // the UI thread where the maps live).
    winrt::fire_and_forget TerminalPage::_SweepAgentPendingToasts()
    {
        auto strongThis{ get_strong() };
        try
        {
            co_await _SweepAgentPendingToastsImpl();
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_SweepAgentPendingToasts");
        }
    }

    winrt::Windows::Foundation::IAsyncAction TerminalPage::_SweepAgentPendingToastsImpl()
    {
        auto strongThis{ get_strong() };
        co_await wil::resume_foreground(Dispatcher());
        if (_agentToastHeld.empty() || !_sessionRegistry)
        {
            co_return;
        }
        const int64_t now = TtNowMs();
        for (auto it = _agentToastHeld.begin(); it != _agentToastHeld.end();)
        {
            const std::wstring sessionId = it->first; // copy BEFORE any erase (never use a key ref past its node — the re-home UAF lesson)
            const auto info = _sessionRegistry->Get(sessionId);
            TerminalApp::Tab tab{ nullptr };
            if (const auto tabIt = _claudeTabs.find(sessionId); tabIt != _claudeTabs.end())
            {
                tab = tabIt->second.get();
            }
            if (!info || !tab)
            {
                it = _agentToastHeld.erase(it); // archived / moved out / tab torn down — the erase seams usually beat us here
                continue;
            }
            bool presenceWorking = false;
            bool subagentFresh = false;
            std::wstring what;
            AgentExternalWorkSignal(*info, presenceWorking, subagentFresh, what);
            const auto verdict = ::Agentmaster::DecideHeldToast(info->state, info->live, presenceWorking || subagentFresh, now - it->second.heldAtMs);
            if (verdict == ::Agentmaster::HeldToastVerdict::Keep)
            {
                ++it;
                continue;
            }
            const auto held = it->second;
            it = _agentToastHeld.erase(it);
            if (verdict == ::Agentmaster::HeldToastVerdict::Fire)
            {
                _FireAgentCompletionToast(sessionId, tab, info->state, held.runningSinceMs, now - held.heldAtMs);
            }
            else if (info->state == ::Agentmaster::SessionState::Running)
            {
                ::Agentmaster::AppendStateLog(L"hooks.log",
                                              L"[notify-drop] " + ::Agentmaster::ShortId(sessionId) + L" re-lit running (held " +
                                                  std::to_wstring((now - held.heldAtMs) / 1000) + L"s), spurious completion suppressed\n");
            }
        }
        co_return;
    }

    // Agentmaster (System notifications): raise ONE Windows toast for a session — line 1 the title,
    // line 2 the completion body, and OPTIONAL line 3 the just-finished prompt (`detail`, omitted when
    // empty). The strings go in as DOM TEXT NODES (CreateTextNode), so XML-special characters in a
    // session title — or in a PROMPT, which is arbitrary user text and the likeliest source of them —
    // are escaped by the DOM, never hand-built markup. Tag+Group make a session's newer toast REPLACE
    // its older one in the Action Center instead of piling up (ShortId fits the legacy 16-char Tag cap).
    //
    // ON-SCREEN TIME: `duration="long"` (~25s) rather than the default short (~5-7s, whatever the user's
    // "Show notifications for" ease-of-access setting says). The Windows toast schema has NO arbitrary
    // duration -- short and long are the only two values -- so "keep it up longer" has exactly one lever.
    // Long is the right one here: a completion toast exists to be caught while you are looking at ANOTHER
    // window, and the short default routinely expires before you glance over. It also only affects the
    // BANNER; the toast persists in the Action Center either way (and Tag+Group still de-dupes it there).
    //
    // CLICKING IT (NOTIFICATIONS.md §4a) surfaces the session — foreground the hosting window + select
    // its tab — over ONE of two mutually exclusive paths:
    //   * the TOAST COM ACTIVATOR (AgentToastActivator.h), when its class object registered at engine
    //     init. The `launch` attribute below carries the session id, which the shell hands back as
    //     INotificationActivationCallback::Activate's invokedArgs. This is the path that FIXES the
    //     stray window: the shell CoCreateInstances our CLSID and reaches THIS process, instead of
    //     falling back to an AUMID activation that launches a second process (which the running
    //     Emperor turns into a brand-new window with a default tab).
    //   * the legacy in-process ToastNotification.Activated handler, ONLY when the activator did NOT
    //     register (unpackaged, or a package registered before the manifests carried the CLSID — i.e.
    //     the loose layout hasn't been re-registered since). The jump then works exactly as it did —
    //     stray window and all — so a stale registration is never a regression, just un-fixed.
    //     Agentmaster (2026-11-23, PROFILES.md §2e): ALSO when this instance runs WITH ADMINISTRATOR
    //     RIGHTS. The shell clicks with normal rights, and COM never hands a normal client's activation to
    //     a class object an elevated process registered: it starts the ExeServer instead — a normal-rights
    //     copy, which now exits at the profile's guard (InstanceGuard.h) after raising this instance's
    //     front window. The jump to the clicked session can then only come from this in-process handler.
    // Wiring BOTH would double-jump (harmless — same tab, idempotent) and log two [nav] lines, so the
    // handler is wired only as the fallback. With the process gone the OS launches the ExeServer the
    // manifest names (`-ToastActivated`), which starts Agentmaster normally — a fresh window IS right
    // when nothing was open — and the pending activation then jumps if it beats the SCM's timeout.
    //
    // Best-effort by design: CreateToastNotifier throws on a build with no package identity (no AUMID,
    // e.g. unpackaged test hosts) and Show can fail when notifications are disabled system-wide —
    // swallowed, logged once.
    void TerminalPage::_ShowAgentSessionToast(const std::wstring& sessionId, const std::wstring& title, const std::wstring& body, const std::wstring& detail, bool silent, const AgentToastExtras& extras)
    {
        try
        {
            // The template is COMPOSED rather than picked from literals: two independent options (the
            // silent audio element, and whether there is a 3rd line at all) would otherwise need four
            // hand-maintained strings. `detail` empty => only two <text> elements are emitted, so a
            // session with no delivered prompt produces byte-for-byte the toast it always did. Note
            // ToastGeneric caps at 4 text elements and a BANNER renders title + ~2 body lines, so
            // three is the most that shows without the user expanding it.
            std::wstring xml = LR"(<toast duration="long"><visual><binding template="ToastGeneric"><text></text><text></text>)";
            if (!detail.empty())
            {
                xml += L"<text></text>";
            }
            // NOTIFICATIONS.md §11.3: the side panel card's animated status icon, in the square Windows keeps for a picture on the
            // left of the text (placement "appLogoOverride"); its src is set through the DOM below, like every other value.
            if (!extras.logoUri.empty())
            {
                xml += LR"(<image placement="appLogoOverride"/>)";
            }
            xml += L"</binding></visual>";
            if (silent)
            {
                xml += LR"(<audio silent="true"/>)";
            }
            xml += L"</toast>";

            winrt::Windows::Data::Xml::Dom::XmlDocument doc;
            doc.LoadXml(winrt::hstring{ xml });
            const auto texts = doc.GetElementsByTagName(L"text");
            texts.Item(0).AppendChild(doc.CreateTextNode(winrt::hstring{ title }));
            texts.Item(1).AppendChild(doc.CreateTextNode(winrt::hstring{ body }));
            if (!detail.empty())
            {
                texts.Item(2).AppendChild(doc.CreateTextNode(winrt::hstring{ detail }));
            }
            if (!extras.logoUri.empty())
            {
                const auto images = doc.GetElementsByTagName(L"image");
                if (images.Size() > 0)
                {
                    images.Item(0).as<winrt::Windows::Data::Xml::Dom::XmlElement>().SetAttribute(L"src", winrt::hstring{ extras.logoUri });
                }
            }
            // The activation payload: which session to surface. Set as an ATTRIBUTE VALUE via the DOM
            // (like the text nodes) so a session id can never break the markup. It comes back verbatim
            // as Activate()'s invokedArgs — a session id is a plain GUID, so no encoding is needed.
            // NOTIFICATIONS.md §11: a card-style notification's silent post carries "card:<id>" instead (ParseToastLaunch), so a
            // click on it in the notification center brings the card back on screen rather than jumping.
            const std::wstring launch = extras.launch.empty() ? sessionId : extras.launch;
            const bool showsCard = ::Agentmaster::ParseToastLaunch(launch).showCard;
            doc.DocumentElement().SetAttribute(L"launch", winrt::hstring{ launch });

            winrt::Windows::UI::Notifications::ToastNotification toast{ doc };
            toast.Tag(winrt::hstring{ ::Agentmaster::ShortId(sessionId) });
            toast.Group(L"agentmaster");
            // NOTIFICATIONS.md §11: the card style's Windows notification goes straight into the notification center — the card is
            // the pop-up, and two pop-ups for one turn would be one too many.
            toast.SuppressPopup(extras.suppressPopup);
            // Elevated (see above): the COM activator registered, but no click can reach it from the shell's normal rights, so the
            // in-process handler is the click's only way to this window. Never both for a normal instance: they would double-jump.
            if (!::Agentmaster::ToastActivator::IsRegistered() || IsRunningElevated())
            {
                // FALLBACK ONLY (see above): no COM activator, so the shell will activate the AUMID
                // (launching a second process -> the stray window we can't stop from here). At least
                // make the click do its job: the platform raises Activated on a non-UI thread ->
                // marshal to this window's dispatcher, then surface the session. Deliberately NOT
                // _ActivateClaudeSession — its local path skips the foreground (bringWindowToFront=false
                // is right for an in-window click, which is already foreground), but a toast click
                // arrives from the SHELL with this window possibly minimized / behind other apps, so the
                // local path must run the same restore-if-minimized + SetForegroundWindow +
                // SwitchToThisWindow recipe the cross-window receiver uses. If the tab MOVED to another
                // window since the toast was shown, the fan-out's receiving window foregrounds itself
                // the same way (_FocusClaudeSessionTab(id, /*bringWindowToFront*/ true) on both ends).
                const auto dispatcher = Dispatcher(); // agile — safe to call into from the callback thread
                const auto weakThis = get_weak();
                toast.Activated([weakThis, dispatcher, sessionId, showsCard](const winrt::Windows::UI::Notifications::ToastNotification&, const winrt::Windows::Foundation::IInspectable&) {
                    dispatcher.RunAsync(CoreDispatcherPriority::Normal, [weakThis, sessionId, showsCard]() {
                        if (auto self = weakThis.get())
                        {
                            if (showsCard)
                            {
                                // NOTIFICATIONS.md §11: the card style's silent notification, clicked in the notification center —
                                // the card comes back on screen like a new notification (the window hosting the tab shows it).
                                ::Agentmaster::LogNav(L"notify-click " + ::Agentmaster::ShortId(sessionId) + L" (silent notification -> the card again)");
                                if (self->_claudeTabs.count(sessionId))
                                {
                                    self->_ShowAgentNotificationCardAgain(sessionId);
                                }
                                else
                                {
                                    ::Agentmaster::RequestSessionActionInWindows(sessionId, L"notify-card", L"", {});
                                }
                                return;
                            }
                            // Nav audit: the user clicked a session's completion toast — the shell-side
                            // jump into the fleet (the toast twin of the board/tree "activate" lines).
                            ::Agentmaster::LogNav(L"notify-click " + ::Agentmaster::ShortId(sessionId) + L" (toast -> foreground window + jump to tab)");
                            if (!self->_FocusClaudeSessionTab(sessionId, /*bringWindowToFront*/ true))
                            {
                                ::Agentmaster::ActivateSessionInOtherWindows(sessionId, self->_windowId);
                            }
                        }
                    });
                });
            }
            winrt::Windows::UI::Notifications::ToastNotificationManager::CreateToastNotifier().Show(toast);
        }
        catch (...)
        {
            if (!_agentToastFailLogged)
            {
                _agentToastFailLogged = true; // once is signal, per-fire is noise (an unpackaged build throws on every Show)
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[notify] toast failed (no package identity / notifications unavailable) - further failures muted\n");
                ::Agentmaster::AgentLogCaughtException(L"notify toast Show"); // full detail (hr/msg/stack) for the ONE logged failure
            }
        }
    }

    // ===== NOTIFICATIONS.md §11 — the CARD notification: compose, wait, deliver, forget (the user's picks of 2026-11-27) =====

    namespace
    {
        /// <summary>
        /// Windows' notification mode right now (Do not disturb and Focus restrict it): ToastNotificationManager::GetDefault()
        /// .NotificationMode() — Windows 11 only; Windows 10 answers E_NOINTERFACE, which reads Unknown (logged once: it is the
        /// expected answer there, not an error).
        /// </summary>
        /// <returns>The mode.</returns>
        ::Agentmaster::SystemNotifyMode AgentSystemNotifyMode() noexcept
        {
            static bool logged = false; // UI thread only
            try
            {
                const auto mode = winrt::Windows::UI::Notifications::ToastNotificationManager::GetDefault().NotificationMode();
                return ::Agentmaster::SystemNotifyModeFromValue(static_cast<int>(mode));
            }
            catch (...)
            {
                if (!logged)
                {
                    logged = true;
                    // Rule #18 (once): Windows 10 has no notification mode; the route then treats it as unrestricted.
                    ::Agentmaster::AgentLogCaughtException(L"notify: ToastNotificationManager.NotificationMode (Windows 10 has none)");
                }
                return ::Agentmaster::SystemNotifyMode::Unknown;
            }
        }

        /// <summary>What the shell says about notifying now: a full-screen app, a presentation, quiet time (SHQueryUserNotificationState).</summary>
        /// <returns>The folded state.</returns>
        ::Agentmaster::ShellNotifyState AgentShellNotifyState() noexcept
        {
            QUERY_USER_NOTIFICATION_STATE state{};
            if (FAILED(::SHQueryUserNotificationState(&state)))
            {
                return ::Agentmaster::ShellNotifyState::Unknown;
            }
            return ::Agentmaster::ShellNotifyStateFromQuns(static_cast<int>(state));
        }

        /// <summary>
        /// The folder the notification pictures are kept in, and the URI prefix a notification names them by. Packaged (every
        /// install that can post a notification at all): the package's own LocalState\notify-icons, named
        /// "ms-appdata:///local/notify-icons/…" — Windows' documented way for a packaged app's runtime picture (the docs limit
        /// file:/// to unpackaged apps). Unpackaged: the profile's notify-icons and a file:/// URI. Read once per process.
        /// </summary>
        /// <param name="folder">Receives the folder.</param>
        /// <param name="uriPrefix">Receives the URI prefix ("ms-appdata:///local/notify-icons/" or "" = a file:/// path).</param>
        void AgentNotifyIconFolder(std::wstring& folder, std::wstring& uriPrefix)
        {
            static std::wstring cachedFolder;
            static std::wstring cachedPrefix;
            static bool resolved = false; // UI thread only
            if (!resolved)
            {
                if (!::Agentmaster::Profiles::PackageFamilyName().empty())
                {
                    try
                    {
                        cachedFolder = std::wstring{ winrt::Windows::Storage::ApplicationData::Current().LocalFolder().Path() } + L"\\notify-icons";
                        cachedPrefix = L"ms-appdata:///local/notify-icons/";
                    }
                    catch (...)
                    {
                        ::Agentmaster::AgentLogCaughtException(L"notify: the package's LocalState"); // Rule #18. Recovery: the profile's folder below
                    }
                }
                if (cachedFolder.empty())
                {
                    cachedFolder = ::Agentmaster::AgentmasterStateDir() + L"\\notify-icons";
                    cachedPrefix.clear();
                }
                resolved = true;
            }
            folder = cachedFolder;
            uriPrefix = cachedPrefix;
        }

        /// <summary>The URI a notification names a picture by (AgentNotifyIconFolder's scheme).</summary>
        /// <param name="path">The picture's full path ("" = none).</param>
        /// <param name="uriPrefix">AgentNotifyIconFolder's prefix ("" = file:///).</param>
        /// <returns>The URI, or "".</returns>
        std::wstring AgentNotifyIconUri(const std::wstring& path, const std::wstring& uriPrefix)
        {
            if (path.empty())
            {
                return {};
            }
            if (!uriPrefix.empty())
            {
                return uriPrefix + std::filesystem::path{ path }.filename().wstring();
            }
            std::wstring uri = L"file:///" + path;
            std::replace(uri.begin() + 8, uri.end(), L'\\', L'/');
            return uri;
        }

        /// <summary>The main screen's scale (1.0 at 96 DPI): Windows draws a notification there, and its picture is drawn for it.</summary>
        /// <returns>The scale.</returns>
        double AgentMainScreenScale() noexcept
        {
            UINT dpiX = 96;
            UINT dpiY = 96;
            const HMONITOR primary = ::MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
            if (FAILED(::GetDpiForMonitor(primary, MDT_EFFECTIVE_DPI, &dpiX, &dpiY)) || dpiX == 0)
            {
                return 1.0;
            }
            return dpiX / 96.0;
        }

        /// <summary>A folder's last name ("K:\\source\\Agentmaster\\" -> "Agentmaster"); "" for "".</summary>
        /// <param name="dir">The folder.</param>
        /// <returns>Its leaf.</returns>
        std::wstring AgentNotifyLeaf(const std::wstring& dir)
        {
            std::wstring d = dir;
            while (!d.empty() && (d.back() == L'\\' || d.back() == L'/'))
            {
                d.pop_back();
            }
            const size_t cut = d.find_last_of(L"\\/");
            return cut == std::wstring::npos ? d : d.substr(cut + 1);
        }

        /// <summary>The picture square's side in pixels: Windows' banner draws it at 60 DIP, so it is drawn for the main screen's scale.</summary>
        constexpr double kNotifyIconSideDip = 60.0;
        /// <summary>The age past which a cached notification picture is deleted (a week of looks is plenty).</summary>
        constexpr int64_t kNotifyIconMaxAgeMs = 7ll * 24 * 3600 * 1000;
    }

    void TerminalPage::_ComposeAgentNotification(const std::wstring& sessionId, ::Agentmaster::SessionState state, std::wstring title, std::wstring body, std::wstring span, std::wstring prompt) noexcept
    {
        try
        {
            AgentPendingNotify pending;
            pending.token = ++_agentNotifyTokenSeq;
            pending.state = state;
            pending.title = std::move(title);
            pending.body = std::move(body);
            pending.span = std::move(span);
            pending.prompt = std::move(prompt);
            const uint64_t token = pending.token;

            std::optional<::Agentmaster::SessionInfo> info;
            if (_sessionRegistry)
            {
                info = _sessionRegistry->Get(sessionId);
            }
            // The AI summary: asked for when the cog's switch is on and the session is Claude (a Codex rollout is not a transcript
            // the summary reads). What it is told besides the turn: the facts a glance needs.
            std::optional<::Agentmaster::NotifySummaryRequest> request;
            if (_appSettings.notifySummary && info && info->kind == ::Agentmaster::AgentKind::Claude)
            {
                ::Agentmaster::NotifySummaryRequest r;
                r.sessionId = sessionId;
                r.forkParentId = info->forkParentId;
                r.model = _appSettings.notifySummaryModel;
                r.facts.title = pending.title;
                r.facts.folder = ::Agentmaster::EffectiveWorkingDir(_appSettings.tabColorMode, *info);
                r.facts.stateLabel = TtStateLabel(state);
                r.facts.span = pending.span;
                if (state == ::Agentmaster::SessionState::Error)
                {
                    r.facts.needs = info->errorMessage;
                }
                else if (state == ::Agentmaster::SessionState::NeedsApproval)
                {
                    r.facts.needs = L"the user's approval of a tool call";
                }
                request = std::move(r);
            }
            // The picture's look: what the session's side panel card shows now (its ring, its crown, its draft dots), matted on
            // the dark notification Windows draws (the user's PC runs Windows in dark mode; a light one reads it too: only the
            // anti-aliased edges are blended, the rest is transparent).
            ::Agentmaster::StatusIconLook look;
            const auto stateColor = AgentStatusColorFor(state);
            look.stateArgb = (uint32_t{ stateColor.A } << 24) | (uint32_t{ stateColor.R } << 16) | (uint32_t{ stateColor.G } << 8) | stateColor.B;
            look.ring = _flashingSessions.count(sessionId) != 0 || _manualUnreadSessions.count(sessionId) != 0;
            const auto ringColor = ParseArgbHexColor(_appSettings.flashRingColor, winrt::Windows::UI::ColorHelper::FromArgb(0xCC, 0xFF, 0x00, 0x00));
            look.ringArgb = (uint32_t{ ringColor.A } << 24) | (uint32_t{ ringColor.R } << 16) | (uint32_t{ ringColor.G } << 8) | ringColor.B;
            const winrt::Windows::UI::Color toastBg{ 0xFF, 0x1C, 0x1C, 0x1C };
            if (info)
            {
                look.warm = ::Agentmaster::ServerCacheStillWarm(*info, _appSettings.serverCacheMinutes ? _appSettings.serverCacheMinutes : 5, TtNowMs());
                look.draft = !info->pendingInput.empty();
                look.draftPulses = info->started || info->external;
            }
            const auto warm = CacheWarmSparkColorFor(toastBg);
            look.warmArgb = (uint32_t{ warm.A } << 24) | (uint32_t{ warm.R } << 16) | (uint32_t{ warm.G } << 8) | warm.B;
            const auto dots = PendingDotsColorFor(toastBg, _appSettings.pendingDotsLightColor, _appSettings.pendingDotsDarkColor);
            look.draftArgb = (uint32_t{ dots.A } << 24) | (uint32_t{ dots.R } << 16) | (uint32_t{ dots.G } << 8) | dots.B;
            look.matteArgb = 0xFF1C1C1C;
            look.animate = AgentAnimationsEnabled(); // Windows' "Animation effects" off: one still frame
            std::wstring folder;
            std::wstring uriPrefix;
            AgentNotifyIconFolder(folder, uriPrefix);
            // The original Windows notification (NOTIFICATIONS.md §11.3, the user's pick of 2026-11-28) carries no picture: a
            // side of 0 tells the wait to draw none. Every other style draws it at the main screen's scale.
            const bool wantsPicture = ::Agentmaster::NotificationStyleShowsPicture(::Agentmaster::ParseNotificationStyle(_appSettings.notificationStyle));
            const int sidePx = wantsPicture ? static_cast<int>(std::lround(kNotifyIconSideDip * AgentMainScreenScale())) : 0;
            _agentNotifyPending[sessionId] = std::move(pending);
            _AwaitAgentNotificationAsync(sessionId, token, std::move(request), look, sidePx, folder);
        }
        catch (...)
        {
            // Rule #18. Recovery: this notification is lost (the tab's ring, the taskbar count and the side panel still say it).
            ::Agentmaster::AgentLogCaughtException(L"_ComposeAgentNotification");
        }
    }

    winrt::fire_and_forget TerminalPage::_AwaitAgentNotificationAsync(std::wstring sessionId, uint64_t token, std::optional<::Agentmaster::NotifySummaryRequest> summaryRequest, ::Agentmaster::StatusIconLook look, int iconSidePx, std::wstring iconFolder)
    {
        // WEAK across the wait (up to kNotifySummaryWaitMs): a strong reference released on a pool thread could tear the
        // whole page down there (the CLAUDE.md fire_and_forget gotcha), and a window closed meanwhile should deliver nothing.
        const auto weakThis = get_weak();
        const auto dispatcher = Dispatcher(); // agile: resumed onto from the pool thread below
        try
        {
            // The summary's hand-off: the summarizer's thread fills it, this coroutine waits for it until the deadline. Shared, so a
            // summary that lands after the deadline writes into an object that is still alive (and read by nobody).
            struct SummaryWait
            {
                std::mutex m;
                std::condition_variable cv;
                bool done{ false };
                std::wstring summary;
            };
            const auto wait = std::make_shared<SummaryWait>();
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds{ ::Agentmaster::kNotifySummaryWaitMs };
            bool asked = false;
            if (summaryRequest)
            {
                asked = ::Agentmaster::RequestNotificationSummary(*summaryRequest, [wait](const ::Agentmaster::NotifySummaryOutcome& o) {
                    {
                        std::lock_guard lk{ wait->m };
                        wait->done = true;
                        if (o.ok)
                        {
                            wait->summary = o.summary;
                        }
                    }
                    wait->cv.notify_all();
                });
            }
            if (!asked)
            {
                wait->done = true; // nothing to wait for: the switch is off, a Codex session, or the request was refused
            }

            co_await winrt::resume_background();
            // The picture, drawn on this pool thread while the summary is written (reused when the same look was drawn before).
            // A side of 0 (the original Windows notification) draws none: nothing would show it.
            std::wstring iconPath;
            if (iconSidePx > 0)
            {
                static std::atomic<bool> pruned{ false };
                if (!pruned.exchange(true))
                {
                    ::Agentmaster::PruneStatusIconPictures(iconFolder, kNotifyIconMaxAgeMs); // once per process: the cache holds a week of looks
                }
                const auto picture = ::Agentmaster::EnsureStatusIconPicture(look, iconSidePx, iconFolder);
                if (picture.ok)
                {
                    iconPath = picture.path;
                }
                else
                {
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[notify] " + ::Agentmaster::ShortId(sessionId) + L" no status icon picture: " + picture.error + L"\n");
                }
            }
            std::wstring summary;
            {
                std::unique_lock lk{ wait->m };
                wait->cv.wait_until(lk, deadline, [&wait] { return wait->done; }); // a pool thread blocked ≤ kNotifySummaryWaitMs
                summary = wait->summary;
            }

            co_await wil::resume_foreground(dispatcher);
            if (const auto self = weakThis.get())
            {
                self->_DeliverAgentNotification(sessionId, token, summary, iconPath);
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: this notification is lost (the ring, the taskbar count and the side panel still say it).
            ::Agentmaster::AgentLogCaughtException(L"_AwaitAgentNotificationAsync");
        }
    }

    void TerminalPage::_DeliverAgentNotification(const std::wstring& sessionId, uint64_t token, const std::wstring& summary, const std::wstring& iconPath) noexcept
    {
        try
        {
            const auto it = _agentNotifyPending.find(sessionId);
            if (it == _agentNotifyPending.end() || it->second.token != token)
            {
                // Read meanwhile (forgotten), or a newer notification of the session replaced this one: nothing to deliver.
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[notify-drop] " + ::Agentmaster::ShortId(sessionId) + L" its notification was read or replaced while it waited\n");
                return;
            }
            const AgentPendingNotify pending = std::move(it->second);
            _agentNotifyPending.erase(it);
            const auto info = _sessionRegistry ? _sessionRegistry->Get(sessionId) : std::nullopt;
            if (!info || !info->live || !_claudeTabs.count(sessionId) || info->state == ::Agentmaster::SessionState::Running)
            {
                // Closed, moved to another window, or running again while the summary was written: the notification is stale.
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[notify-drop] " + ::Agentmaster::ShortId(sessionId) + L" no longer due when its summary was ready (" +
                                                                (!info || !info->live ? L"closed" : (!_claudeTabs.count(sessionId) ? L"not hosted here" : L"running again")) + L")\n");
                return;
            }
            const auto style = ::Agentmaster::ParseNotificationStyle(_appSettings.notificationStyle);
            const auto mode = AgentSystemNotifyMode();
            const auto shell = AgentShellNotifyState();
            const auto route = ::Agentmaster::DecideNotificationRoute(style, mode, shell);
            std::wstring folder;
            std::wstring uriPrefix;
            AgentNotifyIconFolder(folder, uriPrefix);
            // The style read NOW decides the picture too: a switch to the original Windows notification during the summary's
            // wait leaves a picture drawn for the old style unattached.
            const std::wstring logoUri = ::Agentmaster::NotificationStyleShowsPicture(style) ? AgentNotifyIconUri(iconPath, uriPrefix) : std::wstring{};
            // Line 3: the summary when there is one (the fast context), else the quoted prompt — as before this feature.
            const std::wstring detail = !summary.empty() ? summary : (pending.prompt.empty() ? std::wstring{} : (L"\x201C" + pending.prompt + L"\x201D"));
            if (route == ::Agentmaster::NotificationRoute::CardAndSilentToast)
            {
                auto card = _BuildAgentNotificationCard(*info, pending.state, pending.span, pending.prompt, summary);
                _agentNotifyLastCard[sessionId] = card;
                AgentNotificationCards::ForThisThread().Show(std::move(card), _AgentNotificationCardHandlers());
                if (_appSettings.notifySound)
                {
                    // Windows' own notification sound (the user's sound scheme): the silent post below plays none.
                    ::PlaySoundW(L"Notification.Default", nullptr, SND_ALIAS | SND_ASYNC | SND_NODEFAULT);
                }
                _ShowAgentSessionToast(sessionId, pending.title, pending.body, detail, /*silent*/ true, AgentToastExtras{ logoUri, /*suppressPopup*/ true, ::Agentmaster::ToastLaunchToShowCard(sessionId) });
            }
            else
            {
                _ShowAgentSessionToast(sessionId, pending.title, pending.body, detail, !_appSettings.notifySound, AgentToastExtras{ logoUri, false, std::wstring{} });
            }
            _agentNotifyPosted.insert(sessionId);
            const auto modeWord = mode == ::Agentmaster::SystemNotifyMode::Unrestricted ? L"unrestricted" :
                                  mode == ::Agentmaster::SystemNotifyMode::PriorityOnly ? L"priority only" :
                                  mode == ::Agentmaster::SystemNotifyMode::AlarmsOnly   ? L"alarms only" :
                                                                                          L"unknown";
            ::Agentmaster::AppendStateLog(L"hooks.log",
                                          L"[notify-route] " + ::Agentmaster::ShortId(sessionId) +
                                              (route == ::Agentmaster::NotificationRoute::CardAndSilentToast ? L" card + a silent Windows notification" : L" Windows' own notification") +
                                              L" (style " + std::wstring{ ::Agentmaster::NotificationStyleToken(style) } + L", Windows " + modeWord +
                                              (shell == ::Agentmaster::ShellNotifyState::Busy ? L", the shell is busy (full screen / presentation)" : L"") + L"; " +
                                              (summary.empty() ? L"no summary" : L"a summary") + L", " + (logoUri.empty() ? L"no picture" : L"the animated icon") + L")\n");
        }
        catch (...)
        {
            // Rule #18. Recovery: this notification is lost (the ring, the taskbar count and the side panel still say it).
            ::Agentmaster::AgentLogCaughtException(L"_DeliverAgentNotification");
        }
    }

    AgentNotificationCardData TerminalPage::_BuildAgentNotificationCard(const ::Agentmaster::SessionInfo& info, ::Agentmaster::SessionState state, const std::wstring& span, const std::wstring& prompt, const std::wstring& summary)
    {
        using ::Agentmaster::SessionState;
        AgentNotificationCardData d;
        d.sessionId = info.id;
        d.title = info.title.empty() ? info.id : info.title;
        // The band: the session's resolved color (the GLOBAL tab-color mode, Rule #12) with the side panel's ink rule.
        if (const std::wstring bandHex = ::Agentmaster::ResolveSessionColorHex(_appSettings.tabColorMode, info); !bandHex.empty())
        {
            d.hasBand = true;
            d.bandColor = ParseArgbHexColor(bandHex, winrt::Windows::UI::ColorHelper::FromArgb(0xFF, 0x3A, 0x3A, 0x3A));
            d.darkInk = BackgroundIsLight(d.bandColor);
        }
        if (const auto tags = ::Agentmaster::GetSessionTags(info.id); !tags.empty())
        {
            const auto colors = ::Agentmaster::LoadAllTagColors(); // one read for every tag of the card (Rule #17's one resolver below)
            for (const auto& tag : tags)
            {
                d.tags.push_back(AgentNotificationCardTag{ tag, ResolveTagDisplayColor(tag, colors) });
            }
        }
        d.hasNote = !::Agentmaster::GetSessionNote(info.id).text.empty();
        d.pinned = ::Agentmaster::IsSidePanelPinStamp(info.sidePanelPinnedAtUnixMs);
        d.stateLabel = TtStateLabel(state);
        d.stateColor = AgentStatusColorFor(state);
        // The icon shows what the session's side panel card shows: the ring while it is unread, the crown while the cache is
        // warm, the dots while a draft waits — read NOW, at delivery (the session may have been read during the wait).
        d.ring = _flashingSessions.count(info.id) != 0 || _manualUnreadSessions.count(info.id) != 0;
        if (d.ring)
        {
            _EnsureFlashRingBrush();
            d.ringBrush = _flashRingBrush; // the window's ONE ring brush: a color change in the cog recolors the card's ring too
        }
        const winrt::Windows::UI::Color cardBody{ 0xFF, 0x33, 0x33, 0x33 }; // the card's body (the side panel card's), what the picks judge
        d.warm = ::Agentmaster::ServerCacheStillWarm(info, _appSettings.serverCacheMinutes ? _appSettings.serverCacheMinutes : 5, TtNowMs());
        d.warmColor = CacheWarmSparkColorFor(cardBody);
        d.draft = !info.pendingInput.empty();
        d.draftColor = PendingDotsColorFor(cardBody, _appSettings.pendingDotsLightColor, _appSettings.pendingDotsDarkColor);
        d.draftPulses = (info.started || info.external) && AgentAnimationsEnabled();
        d.codex = info.kind == ::Agentmaster::AgentKind::Codex;
        d.span = span.empty() ? std::wstring{} : (L"after " + span);
        d.modelEffort = ::Agentmaster::JoinNotificationParts({ info.model.empty() ? std::wstring{} : ::Agentmaster::ShortModelName(info.model), info.effort });
        d.folderLine = ::Agentmaster::JoinNotificationParts({ AgentNotifyLeaf(::Agentmaster::EffectiveWorkingDir(_appSettings.tabColorMode, info)) });
        if (!info.branch.empty())
        {
            d.folderLine += (d.folderLine.empty() ? L"" : L" / ") + info.branch;
        }
        d.summary = summary;
        d.prompt = ::Agentmaster::NotificationOneLine(prompt, 240);
        // What came back: the error for an Error, Claude's last words otherwise ("WAITS ON" while it needs an approval).
        if (state == SessionState::Error && !info.errorMessage.empty())
        {
            d.replyLabel = L"FAILED";
            d.reply = ::Agentmaster::NotificationOneLine(info.errorMessage, 240);
        }
        else if (state == SessionState::NeedsApproval)
        {
            d.replyLabel = L"WAITS ON";
            d.reply = info.lastAssistantText.empty() ? std::wstring{ L"your approval of a tool call" } : ::Agentmaster::NotificationOneLine(info.lastAssistantText, 240);
        }
        else if (!info.lastAssistantText.empty())
        {
            d.replyLabel = L"CLAUDE";
            d.reply = ::Agentmaster::NotificationOneLine(info.lastAssistantText, 240);
        }
        size_t pendingCount = 0;
        std::wstring next;
        for (const auto& q : info.queue)
        {
            if (q.status == ::Agentmaster::PromptStatus::Pending)
            {
                if (pendingCount++ == 0)
                {
                    next = !q.text.empty() ? q.text : q.label;
                }
            }
        }
        d.queueLine = ::Agentmaster::NotificationQueueLine(pendingCount, next, 80);
        d.accessibleText = L"Agentmaster: " + d.title + L", " + d.stateLabel + (d.span.empty() ? std::wstring{} : (L", " + d.span)) + L". " +
                           (summary.empty() ? d.prompt : summary);
        return d;
    }

    AgentNotificationCardHandlers TerminalPage::_AgentNotificationCardHandlers()
    {
        AgentNotificationCardHandlers h;
        const auto weakThis = get_weak();
        h.activate = [weakThis](const std::wstring& sessionId) {
            if (const auto self = weakThis.get())
            {
                // This window when it hosts the tab, else whichever window does (a tab dragged away since the card showed).
                if (!self->_FocusClaudeSessionTab(sessionId, /*bringWindowToFront*/ true))
                {
                    ::Agentmaster::ActivateSessionInOtherWindows(sessionId, self->_windowId);
                }
            }
        };
        h.contextMenu = [weakThis](const std::wstring& sessionId, const winrt::Windows::UI::Xaml::UIElement& anchor, const winrt::Windows::Foundation::Point& at) {
            const auto self = weakThis.get();
            return self ? self->_ShowTabMenuOnNotificationCard(sessionId, anchor, at) : winrt::Windows::UI::Xaml::Controls::Primitives::FlyoutBase{ nullptr };
        };
        return h;
    }

    winrt::Windows::UI::Xaml::Controls::Primitives::FlyoutBase TerminalPage::_ShowTabMenuOnNotificationCard(const std::wstring& sessionId, const winrt::Windows::UI::Xaml::UIElement& anchor, const winrt::Windows::Foundation::Point& at) noexcept
    {
        using winrt::Windows::UI::Xaml::Controls::MenuFlyout;
        using winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem;
        try
        {
            const auto it = _claudeTabs.find(sessionId);
            const auto tab = (it != _claudeTabs.end()) ? it->second.get() : nullptr;
            const auto tabImpl = tab ? _GetTabImpl(tab) : nullptr;
            const auto source = tab ? tab.TabViewItem().ContextFlyout().try_as<MenuFlyout>() : nullptr;
            if (!tabImpl || !source)
            {
                // A card outlives a tab dragged to another window or closed: this window has no menu to show for it.
                ::Agentmaster::LogNav(L"notify-card menu " + ::Agentmaster::ShortId(sessionId) + L": no tab of it in this window (no menu)");
                return nullptr;
            }
            // 1. The tab's own menu made ready exactly as a right click on the tab makes it: its Opening runs this same function
            //    (which session lines show, the labels, the model submenus, the Filter lines, the grays).
            _PrepareTabContextMenu(*tabImpl);
            // 2. A COPY of it for the card's window (AgentMenuMirror.h: the tab's own menu cannot leave the tab's window). A
            //    pick only RECORDS the tab's line it stands for; it runs after the copy has closed.
            const auto picked = std::make_shared<winrt::weak_ref<MenuFlyoutItem>>();
            const auto copy = AgentMirrorMenu(source, [picked](const MenuFlyoutItem& line) { *picked = winrt::make_weak(line); });
            copy.XamlRoot(anchor.XamlRoot()); // never shown, so it can still take a root: once, the card's
            copy.ShouldConstrainToRootBounds(false); // a windowed popup: the menu is far taller than the card
            // 3. Its close: a recorded pick runs one dispatcher tick later. The presenter's Unloaded raises Closed, and the pick
            //    closes the card and brings another window forward, which must not happen inside that event.
            auto token = std::make_shared<winrt::event_token>();
            *token = copy.Closed([weakThis = get_weak(), sessionId, picked, token, weakCopy = winrt::make_weak(copy)](const winrt::Windows::Foundation::IInspectable&, const winrt::Windows::Foundation::IInspectable&) {
                try
                {
                    if (const auto c = weakCopy.get())
                    {
                        c.Closed(*token); // one-shot: the copy is never shown again
                    }
                    const auto line = picked->get();
                    const auto self = weakThis.get();
                    if (!line || !self)
                    {
                        return; // dismissed without a pick (or the window is gone): nothing runs
                    }
                    self->Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weakThis, sessionId, weakLine = winrt::make_weak(line)]() {
                        if (const auto s = weakThis.get())
                        {
                            s->_RunNotificationCardMenuPick(sessionId, weakLine.get());
                        }
                    });
                }
                catch (...)
                {
                    // Rule #18. Recovery: the pick does not run (the card stays; a click on it still jumps).
                    ::Agentmaster::AgentLogCaughtException(L"notification card menu: the copy closed");
                }
            });
            winrt::Windows::UI::Xaml::Controls::Primitives::FlyoutShowOptions options;
            options.Position(at);
            options.ShowMode(winrt::Windows::UI::Xaml::Controls::Primitives::FlyoutShowMode::Standard);
            copy.ShowAt(anchor, options);
            ::Agentmaster::LogNav(L"notify-card menu " + ::Agentmaster::ShortId(sessionId) + L" (a copy of the tab's menu on the card, " + std::to_wstring(copy.Items().Size()) + L" lines)");
            return copy;
        }
        catch (...)
        {
            // Rule #18. Recovery: no menu on the card (the tab's own right click still has it).
            ::Agentmaster::AgentLogCaughtException(L"_ShowTabMenuOnNotificationCard");
            return nullptr;
        }
    }

    void TerminalPage::_RunNotificationCardMenuPick(const std::wstring& sessionId, const winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem& line) noexcept
    {
        try
        {
            if (!line)
            {
                return; // the tab (and its menu) went away between the pick and this tick
            }
            const std::wstring words{ line.Text() };
            ::Agentmaster::LogNav(L"notify-card menu " + ::Agentmaster::ShortId(sessionId) + L": \"" + words + L"\" picked (the window to the front, the tab revealed)");
            // The user acted on the notification: its card goes, as after a click. Its Windows notification stays in the
            // notification center until the session is read, as after the card's X.
            AgentNotificationCards::ForThisThread().Close(sessionId);
            // Where a right click on the tab happens: the tab in view in the strip (never SELECTED, since a right click on a
            // tab does not select it), its window in front, restored if minimized. The front step is _FocusClaudeSessionTab's
            // own; SwitchToThisWindow covers a shell that refuses the hand-off.
            const auto it = _claudeTabs.find(sessionId);
            if (const auto tab = (it != _claudeTabs.end()) ? it->second.get() : nullptr)
            {
                _RevealTabInStrip(tab, /*leaveFullyVisibleInPlace*/ true);
            }
            if (_hostingHwnd)
            {
                const HWND hwnd = *_hostingHwnd;
                if (::IsIconic(hwnd))
                {
                    ::ShowWindow(hwnd, SW_RESTORE);
                }
                ::SetForegroundWindow(hwnd);
                if (::GetForegroundWindow() != hwnd)
                {
                    ::SwitchToThisWindow(hwnd, TRUE);
                }
            }
            // The tab's own line, one tick later at Low: the strip has laid the revealed tab out by then, so a renamer or a
            // panel anchored at the tab finds it on screen. Its own Click handlers do the work, as from the tab's menu.
            Dispatcher().RunAsync(CoreDispatcherPriority::Low, [weakThis = get_weak(), sessionId, weakLine = winrt::make_weak(line), words]() {
                const auto self = weakThis.get();
                const auto l = weakLine.get();
                if (!self || !l)
                {
                    return;
                }
                const bool ran = AgentInvokeMenuItem(l);
                ::Agentmaster::LogNav(L"notify-card menu " + ::Agentmaster::ShortId(sessionId) + L": \"" + words + L"\" " +
                                      (ran ? L"ran through the tab's own line" : L"did not run (the line is grayed now, or could not be invoked)"));
            });
        }
        catch (...)
        {
            // Rule #18. Recovery: the pick does not run; the tab's own right click still offers it.
            ::Agentmaster::AgentLogCaughtException(L"_RunNotificationCardMenuPick");
        }
    }

    void TerminalPage::_ForgetAgentNotification(const std::wstring& sessionId, bool removeFromCenter) noexcept
    {
        try
        {
            _agentNotifyPending.erase(sessionId); // a notification still waiting for its summary never goes out now
            if (_agentNotifyLastCard.erase(sessionId) != 0 || removeFromCenter)
            {
                AgentNotificationCards::ForThisThread().Close(sessionId); // cheap: at most three cards and their line
            }
            if (removeFromCenter && _agentNotifyPosted.erase(sessionId) != 0)
            {
                // The user's "Remove it": the session was read, so its notification leaves Windows' notification center.
                winrt::Windows::UI::Notifications::ToastNotificationManager::History().Remove(winrt::hstring{ ::Agentmaster::ShortId(sessionId) }, L"agentmaster");
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the notification stays in the center until the user dismisses it.
            ::Agentmaster::AgentLogCaughtException(L"_ForgetAgentNotification");
        }
    }

    void TerminalPage::_ShowAgentNotificationCardAgain(const std::wstring& sessionId) noexcept
    {
        try
        {
            if (const auto it = _agentNotifyLastCard.find(sessionId); it != _agentNotifyLastCard.end())
            {
                AgentNotificationCards::ForThisThread().Show(it->second, _AgentNotificationCardHandlers());
                return;
            }
            // No card kept (Agentmaster restarted since, or a card from before this window hosted the tab): one built now from
            // the registry — the session as it is, no summary, no span.
            if (!_sessionRegistry)
            {
                return;
            }
            const auto info = _sessionRegistry->Get(sessionId);
            if (!info || !info->live)
            {
                return;
            }
            std::wstring prompt;
            if (const auto* p = ::Agentmaster::LastDeliveredPrompt(info->queue))
            {
                prompt = ::Agentmaster::PromptPreviewLine(!p->text.empty() ? p->text : p->label, ::Agentmaster::kNotifyPromptPreviewChars);
            }
            auto card = _BuildAgentNotificationCard(*info, info->state, std::wstring{}, prompt, std::wstring{});
            _agentNotifyLastCard[sessionId] = card;
            AgentNotificationCards::ForThisThread().Show(std::move(card), _AgentNotificationCardHandlers());
        }
        catch (...)
        {
            // Rule #18. Recovery: no card; the click did nothing.
            ::Agentmaster::AgentLogCaughtException(L"_ShowAgentNotificationCardAgain");
        }
    }

    // Agentmaster (tab status-dot red flash): add this session to the flashing set + ensure the shared
    // timer runs (it prunes + re-publishes; UI_THREAD.md §10i), then show its ring: the tab header blinks it
    // on the UI thread's one shared composition clock, so it blinks in lockstep with any ring already
    // flashing, in any window (no per-tab phase drift). No-op if already flashing.
    void TerminalPage::_StartAgentFlash(const std::wstring& sessionId)
    {
        if (!_flashingSessions.insert(sessionId).second)
        {
            return; // already flashing
        }
        _EnsureAgentFlashTimer();
        _ApplyAgentFlashRingForSession(sessionId);
        _PublishAgentUnreadSessions(); // one more unread session: the taskbar count goes up (unless a manual mark already counted it)
    }

    // Agentmaster (tab status-dot red flash): stop this session's AUTOMATIC flash + hide its red ring;
    // when no flashing tabs remain (auto OR manual), stop the shared timer. No-op if it wasn't auto-
    // flashing. Does NOT hide the ring if the session is ALSO manually marked unread — a Mark Unread is
    // sticky (only a visit/archive clears it, via _ClearSessionUnread).
    void TerminalPage::_StopAgentFlash(const std::wstring& sessionId)
    {
        if (_flashingSessions.erase(sessionId) == 0)
        {
            return; // wasn't auto-flashing
        }
        if (!_manualUnreadSessions.count(sessionId))
        {
            if (const auto it = _claudeTabs.find(sessionId); it != _claudeTabs.end())
            {
                if (const auto tab = it->second.get())
                {
                    _SetTabFlashRing(tab, false); // hide the red ring (the dot's own black stroke + fill stay)
                }
            }
            // NOTIFICATIONS.md §11 (the user's "Remove it"): the ring stopped — the session was read (or runs again) — so its card
            // closes and its notification leaves Windows' notification center.
            _ForgetAgentNotification(sessionId, /*removeFromCenter*/ true);
        }
        if (_flashingSessions.empty() && _manualUnreadSessions.empty())
        {
            _StopAgentFlashTimer();
        }
        _PublishAgentUnreadSessions(); // read (or back to work): off the taskbar count, unless a manual mark keeps it
    }

    // Agentmaster (Mark Unread): the tab context-menu action. Force the red ring to flash on this
    // session's tab until the user VISITS it (switches to it). Unlike the automatic flash, it fires even
    // when this session's tab is the CURRENTLY-FOCUSED one (no active-tab skip) — marking the tab you're
    // on flashes it, and only a leave-then-return (a switch back, via _VisitTabClearFlash) clears it.
    // Sticky: the automatic state logic (_EvaluateAgentFlash / _StopAgentFlash) never clears a manual mark.
    void TerminalPage::_MarkSessionUnread(const std::wstring& sessionId)
    {
        if (sessionId.empty())
        {
            return;
        }
        _manualUnreadSessions.insert(sessionId); // idempotent
        // Nav audit: the user manually marked this session UNREAD (the tab right-click "Mark Unread") — a
        // deliberate "remind me" that flashes the ring until visited + promotes an at-rest card to Waiting.
        // (Its clear twin is automatic — a tab VISIT, already covered by tab-focus — so it stays unlogged.)
        ::Agentmaster::LogNav(L"mark-unread " + ::Agentmaster::ShortId(sessionId));
        _EnsureAgentFlashTimer();
        _ApplyAgentFlashRingForSession(sessionId); // flash at the current shared phase NOW, even if focused
        _PublishAgentUnreadSessions(); // a Mark Unread counts on the taskbar like any unread session (a re-mark is a no-op there)
        // Agentmaster (Waiting-for-you "unread" model): the manual mark is also an ENGINE fact, so the
        // Triage Board (in EVERY window) reads it — set the sticky manualUnread flag (the time-decay
        // never demotes it) and PROMOTE an at-rest session into Waiting-for-you (the user asked to be
        // reminded). Notifying Update so the card moves columns immediately.
        if (_sessionRegistry)
        {
            _sessionRegistry->Update(sessionId, [](::Agentmaster::SessionInfo& s) {
                s.manualUnread = true;
                if (s.state == ::Agentmaster::SessionState::Idle || s.state == ::Agentmaster::SessionState::Done)
                {
                    s.state = ::Agentmaster::SessionState::WaitingForInput;
                }
            });
        }
    }

    void TerminalPage::_MarkSessionUnreadFromMenu(const std::wstring& sessionId) noexcept
    {
        try
        {
            if (sessionId.empty())
            {
                return;
            }
            if (_claudeTabs.find(sessionId) != _claudeTabs.end())
            {
                _MarkSessionUnread(sessionId); // this window hosts the tab: its ring, its visit, its taskbar count
                return;
            }
            // Another window hosts the tab (a GLOBAL-scope card, the board or the tree listing the whole fleet): hand the mark
            // to it. Only a live session has a tab to ring; the host's _RemoteSessionAction runs _MarkSessionUnread there, on
            // its own UI thread. Fire-and-forget: a tab that left every window meanwhile is marked nowhere.
            const auto info = _sessionRegistry ? _sessionRegistry->GetWithoutQueue(sessionId) : std::nullopt;
            if (!info || !info->live)
            {
                ::Agentmaster::LogNav(L"mark-unread " + ::Agentmaster::ShortId(sessionId) + L" skipped: the session has no open tab");
                return;
            }
            ::Agentmaster::LogNav(L"mark-unread " + ::Agentmaster::ShortId(sessionId) + L" -> handed to the window that hosts its tab");
            ::Agentmaster::RequestSessionActionInWindows(sessionId, L"markunread", L"", {});
        }
        catch (...)
        {
            // The mark is lost (or only partly made: the registry flag without the ring); the item can be picked again.
            // Recorded (Rule #18).
            ::Agentmaster::AgentLogCaughtException(L"_MarkSessionUnreadFromMenu");
        }
    }

    // Agentmaster (Waiting-for-you + Error triage): the tab context-menu's status-adaptive triage move —
    // the tab-menu twin of the Manager board card's "Move to Idle/Done", plus its reverse. EXPLICITLY
    // separate from "Mark Unread": neither direction sets the sticky manualUnread flag or flashes the red
    // ring. The direction is re-derived HERE from the session's LIVE state (the menu label was fixed at
    // flyout-open), and each registry mutation re-checks the state under the lock, so a turn that advanced
    // since the menu opened simply no-ops rather than mis-moving.
    void TerminalPage::_MoveSessionTriageState(const std::wstring& sessionId)
    {
        if (sessionId.empty() || !_sessionRegistry)
        {
            return;
        }
        const auto info = _sessionRegistry->Get(sessionId);
        if (!info)
        {
            return;
        }
        using ::Agentmaster::SessionState;
        if (info->state == SessionState::WaitingForInput)
        {
            // Demote Waiting-for-you -> Idle/Done. Mirror the board card's mutator (stamp read + clear the
            // sticky manualUnread) and ALSO drop this tab's flash ring (manual + automatic) — "Move to
            // Idle/Done" is an explicit "I've handled this", so it acknowledges the attention without a tab
            // visit. The Update guard re-checks the live state, so a race to Running never demotes.
            _ClearSessionUnread(sessionId); // drop the manual mark (+ ring if not auto-flashing)
            _StopAgentFlash(sessionId); // drop the automatic "left Running" flash too
            _sessionRegistry->Update(sessionId, [](::Agentmaster::SessionInfo& s) {
                if (s.state == SessionState::WaitingForInput)
                {
                    s.state = SessionState::Idle;
                    s.manualUnread = false;
                    s.readUnixMs = TtNowMs();
                }
            });
            ::Agentmaster::LogNav(L"triage-move " + ::Agentmaster::ShortId(sessionId) + L" -> idle/done");
        }
        else if (info->state == SessionState::Idle || info->state == SessionState::Done)
        {
            // Promote Idle/Done -> Waiting-for-you. A PLAIN move (the whole point of keeping it separate
            // from Mark Unread): manualUnread stays false (so the normal time-decay still applies) and no
            // ring flashes (Idle->Waiting is a target->target edge, which _EvaluateAgentFlash never flashes).
            // Refresh the decay anchor + leave it unread so it behaves like a fresh turn-complete (waits the
            // FULL Waiting-for-you timeout, then decays once read) instead of instantly decaying off an
            // ancient lastActivity.
            _sessionRegistry->Update(sessionId, [](::Agentmaster::SessionInfo& s) {
                if (s.state == SessionState::Idle || s.state == SessionState::Done)
                {
                    s.state = SessionState::WaitingForInput;
                    s.manualUnread = false;
                    s.lastActivityUnixMs = TtNowMs(); // restart the Waiting-for-you window (don't instant-decay)
                    s.readUnixMs = 0; // unread for this "turn", like a real turn-complete
                }
            });
            ::Agentmaster::LogNav(L"triage-move " + ::Agentmaster::ShortId(sessionId) + L" -> waiting");
        }
        else if (info->state == SessionState::Error)
        {
            // Dismiss Error -> Idle/Done. Mirror the board card's mutator: Error is LEVEL-derived (the
            // scanner's recon-error re-asserts it off the unchanged error tail every pass), so besides
            // the state flip this records the errorDismissed ack — the recon-error gate then suppresses
            // the re-derivation until the conversation actually moves (a retry / a NEW error re-fires
            // normally) — and drops the preserved failure reason (the "Empty/0 outside Error"
            // invariant). Also stamp read + clear the unread mark/ring like the Waiting demote: "Move
            // to Idle/Done" is an explicit "I've handled this", acknowledging the attention without a
            // tab visit. The Update guard re-checks the live state, so a race to Running never demotes.
            _ClearSessionUnread(sessionId); // drop the manual mark (+ ring if not auto-flashing)
            _StopAgentFlash(sessionId); // drop any lingering automatic flash too
            _sessionRegistry->Update(sessionId, [](::Agentmaster::SessionInfo& s) {
                if (s.state == SessionState::Error)
                {
                    s.state = SessionState::Idle;
                    s.manualUnread = false;
                    s.readUnixMs = TtNowMs();
                    s.errorDismissed = true;
                    s.errorMessage.clear();
                    s.errorStatus = 0;
                }
            });
            ::Agentmaster::LogNav(L"triage-move " + ::Agentmaster::ShortId(sessionId) + L" -> idle/done (error dismissed)");
        }
        // else: not a triage state (Running / NeedsApproval) — nothing to move (the item is hidden).
    }

    // Agentmaster (Mark Unread): drop a session's manual unread mark + hide its ring UNLESS the automatic
    // flash is also active for it. Called from _VisitTabClearFlash (a visit) and the archive path.
    void TerminalPage::_ClearSessionUnread(const std::wstring& sessionId)
    {
        if (_manualUnreadSessions.erase(sessionId) == 0)
        {
            return; // wasn't marked
        }
        // Agentmaster (Waiting-for-you "unread" model): drop the engine's sticky manualUnread too, so a
        // promoted/held WaitingForInput card is free to time-decay again (the SessionScanner does the
        // visible demote on its next tick, gated on read-state). Quiet: clearing the flag alone changes
        // nothing the board shows until the decay actually fires.
        if (_sessionRegistry)
        {
            _sessionRegistry->UpdateQuiet(sessionId, [](::Agentmaster::SessionInfo& s) { s.manualUnread = false; });
        }
        if (!_flashingSessions.count(sessionId))
        {
            if (const auto it = _claudeTabs.find(sessionId); it != _claudeTabs.end())
            {
                if (const auto tab = it->second.get())
                {
                    _SetTabFlashRing(tab, false);
                }
            }
            _ForgetAgentNotification(sessionId, /*removeFromCenter*/ true); // NOTIFICATIONS.md §11: the ring stopped = read
        }
        if (_flashingSessions.empty() && _manualUnreadSessions.empty())
        {
            _StopAgentFlashTimer();
        }
        _PublishAgentUnreadSessions(); // the manual mark is gone: off the taskbar count, unless the automatic flash keeps it
    }

    // Agentmaster (tab status-dot red flash): visiting a tab marks it seen — switching to a flashing
    // session's tab stops its flash. Called from the one tab-switch funnel (_OnTabSelectionChanged), so
    // a user click, Ctrl+Tab, a switchToTab action, or a cross-window Activate all clear it. Cheap
    // no-op for a non-session tab or a tab that isn't flashing.
    void TerminalPage::_VisitTabClearFlash(const TerminalApp::Tab& tab)
    {
        if (!tab)
        {
            return;
        }
        const auto id = _ClaudeSessionForTab(tab);
        if (!id.empty())
        {
            _MarkSessionRead(id); // Agentmaster (unread model): visiting the tab = reading it (stamp readUnixMs, so a past-timeout Waiting-for-you card may now decay)
            _StopAgentFlash(id); // clear the automatic flash...
            _ClearSessionUnread(id); // ...AND any manual Mark Unread — a visit clears both (the leave-then-return that ends a marked tab)
            // NOTIFICATIONS.md §11: a visit reads the session even when nothing rang (a Done or an Error never rings): its card
            // closes and its notification leaves the notification center. Cheap when it has none.
            _ForgetAgentNotification(id, /*removeFromCenter*/ true);
        }
    }

    // Agentmaster (TAB_OVERLAY.md summary panel): switching TO a managed tab kicks a cheap, mtime-gated
    // content re-read of its summary panel, so the "here-and-now lens" is current the instant you look at
    // it instead of up to ~5 s stale (the panel's own DispatcherTimer backstop cadence). Called from the
    // one tab-switch funnel (_OnTabSelectionChanged), so a user click, Ctrl+Tab, a switchToTab action, or a
    // cross-window Activate all reach it. No-op for a non-session tab (no overlay), when the panel is off,
    // or when the transcript is unchanged (the mtime gate makes it a cheap stat — no re-render / scroll
    // reset). The overlay may not be attached yet during restore (bind attaches it), so the find can miss.
    void TerminalPage::_RefreshFocusedTabSummary(const TerminalApp::Tab& tab)
    {
        if (!tab)
        {
            return;
        }
        const auto id = _ClaudeSessionForTab(tab);
        if (id.empty())
        {
            return; // not a managed Claude/Codex tab
        }
        if (const auto it = _claudeOverlays.find(id); it != _claudeOverlays.end() && it->second)
        {
            it->second->RefreshSummaryContent();
        }
    }

    // Agentmaster (SUMMARY_JUMP.md §4, perf): mirror "which tab is selected" onto every linked overlay.
    // The summary panel's jump-eligibility resolve is O(prompts x the 1.2M-char buffer window) and its only
    // effect is the icon opacities of a panel you can see, but it used to run on a 5 s timer for EVERY
    // linked overlay in the window — with ~19 live Claude tabs and 200+-prompt conversations that
    // saturated the UI thread outright (the 2026-07-19 release freeze). AgentTabOverlay::SetTabFocused
    // is the gate: the focused overlay resolves (once, on the transition, then on its interval floor) and
    // the rest go quiet. `tab` may be a shell tab / null (the Agent Manager page is up) — then NOTHING is focused,
    // which is exactly right. Cheap: one map walk over the window's overlays per tab switch.
    void TerminalPage::_SyncOverlayFocusToTab(const TerminalApp::Tab& tab)
    {
        const auto focusedId = tab ? _ClaudeSessionForTab(tab) : std::wstring{};
        for (auto& [id, overlay] : _claudeOverlays)
        {
            if (overlay)
            {
                overlay->SetTabFocused(!focusedId.empty() && id == focusedId);
            }
        }
    }

    // Agentmaster (Waiting-for-you "unread" model): stamp this session READ now. The engine gate
    // (ShouldDecayWaitingToIdle) then permits a past-timeout WaitingForInput card to demote to Idle —
    // an unread session keeps waiting until this lands. Quiet (no observer churn): the visible demote
    // is the SessionScanner's own notifying state change. Monotonic (never moves readUnixMs backward).
    void TerminalPage::_MarkSessionRead(const std::wstring& sessionId)
    {
        if (sessionId.empty() || !_sessionRegistry)
        {
            return;
        }
        const int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::system_clock::now().time_since_epoch())
                                .count();
        _sessionRegistry->UpdateQuiet(sessionId, [now](::Agentmaster::SessionInfo& s) {
            if (s.readUnixMs < now)
            {
                s.readUnixMs = now;
            }
        });
    }

    // Agentmaster (taskbar unread badge; NOTIFICATIONS.md section 8): the number this window's taskbar button shows —
    // the PROCESS-WIDE unread count (every window paints the same one, because the taskbar combines our windows into
    // one button whose overlay is "the last one received"), or 0 while the cog's switch is off. Cached by
    // _ApplyTaskbarUnreadCount, so the AppHost's re-read on every TaskbarUnreadCountChanged is a member load, never
    // an engine lock. Returns the count to paint (0 = no badge).
    uint32_t TerminalPage::TaskbarUnreadCount() const noexcept
    {
        return _taskbarUnreadCount;
    }

    // Agentmaster (taskbar preview frame; NOTIFICATIONS.md section 9): the frame color for THIS window's taskbar /
    // Alt+Tab preview, cached by _ApplyTaskbarUnreadFrame so the AppHost's re-read on every TaskbarUnreadFrameChanged is
    // a member load. Returns 0xAARRGGBB, never 0 while the frame is on (the alpha floor), or 0 for "no frame".
    uint32_t TerminalPage::TaskbarUnreadFrameArgb() const noexcept
    {
        return _taskbarUnreadFrameArgb;
    }

    // Agentmaster (taskbar preview frame; NOTIFICATIONS.md section 9): decide whether THIS window's preview is framed,
    // and in which color, and tell the AppHost when that changed. Framed = the cog switch
    // (AppSettings::taskbarUnreadThumbnailFrame) is on AND this window's own published unread set is non-empty -- the
    // tabs whose status dot flashes, plus Mark Unread: exactly the set the taskbar count sums, so the frame and the
    // count can never disagree about a window. The color is the flash ring's (the user's "unread" color) with its
    // alpha raised to at least 50% (TaskbarThumbnail::FrameColor), which also keeps an "on" value non-zero. Called after
    // every change of the published set (_PublishAgentUnreadSessions) and after a settings change (the cog Save + the
    // cross-window broadcast carry the switch and the color). The raise reaches the AppHost synchronously, which reads
    // the color back (TaskbarUnreadFrameArgb, a member load), makes Win32 / DWM calls and queues a thread-pool capture
    // -- it never re-enters XAML. UI thread.
    void TerminalPage::_ApplyTaskbarUnreadFrame()
    {
        uint32_t argb = 0;
        if (_appSettings.taskbarUnreadThumbnailFrame && !_publishedUnreadSessions.empty())
        {
            const auto color = _FlashRingColorFromSettings();
            argb = ::Agentmaster::TaskbarThumbnail::FrameColor((static_cast<uint32_t>(color.A) << 24) |
                                                               (static_cast<uint32_t>(color.R) << 16) |
                                                               (static_cast<uint32_t>(color.G) << 8) |
                                                               static_cast<uint32_t>(color.B));
        }
        if (argb == _taskbarUnreadFrameArgb)
        {
            return;
        }
        _taskbarUnreadFrameArgb = argb;
        TaskbarUnreadFrameChanged.raise(*this, nullptr);
    }

    // Agentmaster (taskbar unread badge): hand this window's unread set to the engine's census. The set is the union
    // of _flashingSessions (the automatic "left Running while you weren't looking" ring) and _manualUnreadSessions
    // (the sticky Mark Unread) — exactly the tabs whose status dot flashes, so the taskbar number and the rings on
    // screen can never disagree. Sorted + deduped and compared with what was last published, so the 600 ms flash
    // tick and every idempotent flash call cost one small sort and nothing more. UI thread only (both sets are
    // UI-thread state). Throws std::bad_alloc only if the id list can't be allocated, like the set inserts that
    // precede every call.
    void TerminalPage::_PublishAgentUnreadSessions()
    {
        std::vector<std::wstring> ids;
        ids.reserve(_flashingSessions.size() + _manualUnreadSessions.size());
        ids.insert(ids.end(), _flashingSessions.begin(), _flashingSessions.end());
        ids.insert(ids.end(), _manualUnreadSessions.begin(), _manualUnreadSessions.end());
        std::sort(ids.begin(), ids.end());
        ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
        if (ids == _publishedUnreadSessions)
        {
            return;
        }
        _publishedUnreadSessions = ids;
        // The census fans the new count out to EVERY window's sink, this one included, so this window's repaint
        // arrives through the same dispatcher hop as everyone else's (_ApplyTaskbarUnreadCount) — never inline here,
        // where it would re-enter the AppHost from the middle of the flash bookkeeping. Never throws (noexcept).
        ::Agentmaster::PublishWindowUnreadSessions(_windowId, std::move(ids));
        // The taskbar preview FRAME (NOTIFICATIONS.md section 9) is THIS window's own fact, so it needs no census and
        // no hop: an empty <-> non-empty flip of the set just published frames or unframes this window's preview. Safe
        // inline, unlike the count above: the AppHost's handler reads the color back through TaskbarUnreadFrameArgb()
        // (a member load, already updated before the raise) and then makes only Win32 / DWM calls -- no XAML, nothing
        // that reaches the flash bookkeeping this call is in the middle of.
        _ApplyTaskbarUnreadFrame();
    }

    // Agentmaster (taskbar unread badge): re-read the census's count, gate it by the cog's switch, and tell the AppHost
    // when THIS window's number changed. The count is read FRESH here rather than taken from the sink's argument, so
    // two dispatcher hops landing out of order can never leave an older number painted. Called from the engine sink's
    // hop, at engine init (a window opened while others already hold unread sessions starts with their count), and
    // after a settings change (the cog Save + the cross-window broadcast carry the switch). UI thread.
    void TerminalPage::_ApplyTaskbarUnreadCount()
    {
        const uint32_t count = _appSettings.taskbarUnreadBadge ? ::Agentmaster::CurrentUnreadCount() : 0u;
        if (count == _taskbarUnreadCount)
        {
            return;
        }
        _taskbarUnreadCount = count;
        TaskbarUnreadCountChanged.raise(*this, nullptr);
    }

    // Agentmaster (taskbar unread badge): the window was activated or deactivated (WM_ACTIVATE via the AppHost, from
    // TerminalPage::WindowActivated). Activation means the user is now LOOKING at the focused tab, so it is read:
    // stamp it (the Waiting-for-you decay gate) and drop its AUTOMATIC flash, which also takes it off the taskbar
    // count. A manual Mark Unread stays — it is sticky by design and clears only on a real visit (a switch TO the
    // tab). Deactivation needs nothing here: _EvaluateAgentFlash simply stops treating the focused tab as visited
    // from then on. The Agent Manager page (no focused tab) and a shell tab (no session) have nothing to clear, and
    // a page whose engine never initialized no-ops through the empty maps + the null-registry guard. UI thread.
    void TerminalPage::_OnAgentWindowActivated(bool activated)
    {
        if (!activated)
        {
            return;
        }
        // MESSAGING.md D27: the window the user activated last is the one a remote launch (the Telegram bot's
        // Resume / Fork / New session) opens into.
        ::Agentmaster::NoteWindowActivated(std::wstring{ _windowId });
        if (const auto tab = _GetFocusedTab())
        {
            if (const auto id = _ClaudeSessionForTab(tab); !id.empty())
            {
                _MarkSessionRead(id);
                _StopAgentFlash(id);
                _ForgetAgentNotification(id, /*removeFromCenter*/ true); // NOTIFICATIONS.md §11: back in the window = the shown tab is read
            }
        }
        // Agentmaster (TAB_TRAIL.md): one tab trail across windows — coming to this window is arriving at the tab it shows (a
        // quick Alt+Tab through windows only passes through). Never throws.
        _TabTrailNoteWindowActivated();
    }

    // Agentmaster (tab status-dot red flash): lazily build the ONE shared per-window flash timer and
    // (re)start it. UI_THREAD.md §10i: the timer no longer BLINKS anything — it flipped every flashing ring's
    // Visibility every 600 ms, a layout pass and a XAML frame per flip. The blink now runs in the compositor:
    // each tab header blinks its own ring on the UI thread's ONE shared clock (AgentLockstepBlink), which keeps
    // every ring of every window in lockstep and starts a fresh burst on the "on" half. What the timer still
    // does is the bookkeeping in _OnAgentFlashTick: re-assert each flashing tab's ring, prune sessions whose tab
    // went away, re-publish the taskbar unread census. The Tick self-stops if the page is gone (weak), so a
    // closed window never leaks a ticking timer.
    void TerminalPage::_EnsureAgentFlashTimer()
    {
        if (!_agentFlashTimer)
        {
            _agentFlashTimer = WUX::DispatcherTimer{};
            _agentFlashTimer.Interval(std::chrono::milliseconds(600));
            _agentFlashTimer.Tick([weak = get_weak()](const IInspectable& sender, const IInspectable&) {
                if (auto self = weak.get())
                {
                    self->_OnAgentFlashTick();
                }
                else if (const auto t = sender.try_as<WUX::DispatcherTimer>())
                {
                    t.Stop(); // page destroyed — stop ticking (UI thread, safe)
                }
            });
        }
        if (!_agentFlashTimer.IsEnabled())
        {
            // No phase to reset any more (UI_THREAD.md §10i): a fresh burst begins on the "on" half because the
            // FIRST ring to follow the shared composition clock restarts it at the start of its cycle.
            _agentFlashTimer.Start();
        }
    }

    // Agentmaster (tab status-dot red flash): stop the shared timer (called when the flashing set empties).
    // The rings' blink needs nothing here: each header stops its own as its ring hides, and the last one to
    // stop stops the shared clock (UI_THREAD.md §10i).
    void TerminalPage::_StopAgentFlashTimer()
    {
        if (_agentFlashTimer)
        {
            _agentFlashTimer.Stop();
        }
    }

    // Agentmaster (tab status-dot red flash): the shared-timer tick — BOOKKEEPING ONLY since UI_THREAD.md
    // §10i. It used to toggle a phase and show/hide every flashing tab's ring (a Visibility flip: a layout
    // pass and a XAML frame every 600 ms); the blink is now each header's composition animation on one shared
    // clock. Each tick re-asserts every flashing tab's ring as SHOWN — idempotent: an unchanged TabStatus
    // property raises nothing, so the steady state changes no XAML property at all — prunes any session whose
    // tab has gone away, and stops the timer once none remain.
    void TerminalPage::_OnAgentFlashTick()
    {
        // Re-assert the ring of EVERY flashing tab — the automatic set AND the manual Mark-Unread set (a
        // session in both is set twice, idempotently). Prune any whose tab has gone away.
        const auto applyAndPrune = [this](std::unordered_set<std::wstring>& set) {
            for (auto it = set.begin(); it != set.end();)
            {
                TerminalApp::Tab tab{ nullptr };
                if (const auto tabIt = _claudeTabs.find(*it); tabIt != _claudeTabs.end())
                {
                    tab = tabIt->second.get();
                }
                if (!tab)
                {
                    it = set.erase(it); // tab closed / re-homed — drop it
                    continue;
                }
                // A member of either set must show its ring: re-asserting it heals a ring something hid while
                // the session still flashes, and costs nothing when it is already shown (no change, no event).
                _SetTabFlashRing(tab, true);
                ++it;
            }
        };
        applyAndPrune(_flashingSessions);
        applyAndPrune(_manualUnreadSessions);
        if (_flashingSessions.empty() && _manualUnreadSessions.empty())
        {
            _StopAgentFlashTimer();
        }
        // A pruned session (its tab closed, or dragged to another window) leaves the taskbar count here — the
        // tick is where a close that raced ahead of the observer hop is finally noticed. The publish compares
        // against the last published set, so an unpruned tick (the 600 ms steady state) costs one small sort.
        _PublishAgentUnreadSessions();
    }

    // Agentmaster (tab status-dot red flash): show one flashing session's red ring — called when a session starts
    // flashing (automatically or by Mark Unread). It lands on the same on/off beat as every ring already
    // flashing because the beat is not kept here any more (UI_THREAD.md §10i): the tab header blinks the ring on
    // the UI thread's ONE shared composition clock, so a ring that starts mid-cycle shows the current phase at
    // once (it may start in the "off" half, as a ring joining the old timer's phase did).
    void TerminalPage::_ApplyAgentFlashRingForSession(const std::wstring& sessionId)
    {
        if (const auto it = _claudeTabs.find(sessionId); it != _claudeTabs.end())
        {
            if (const auto tab = it->second.get())
            {
                _SetTabFlashRing(tab, true);
            }
        }
    }

    // Agentmaster (tab status-dot flash): show/hide a tab's FLASH RING — the ellipse behind the dot
    // (TabHeaderControl.xaml, bound to AgentFlashRingVisible) whose edge peeks out as a colored ring
    // around the dot's black stroke. The dot's own stroke + fill are untouched. `on` means "this tab's ring
    // FLASHES": shown, and blinking — the blink is the header's own composition animation (UI_THREAD.md §10i:
    // TabHeaderControl::_UpdateFlashRingAnimation starts it when this flag turns on and ends it when it turns
    // off), so the flag changes only when a flash starts or ends, never per blink. When SHOWING it, the
    // ring is painted with this window's shared flash-ring brush — the user-configurable "status
    // flashing color" (Settings cog -> AppSettings::flashRingColor; its alpha = opacity) — BEFORE the
    // ring becomes visible, so it is never shown with a null Fill; the same brush instance is reused
    // across tabs + the tick's re-asserts, so the observable no-ops after the first set (no binding churn).
    // Idempotent (the WINRT_OBSERVABLE_PROPERTY no-ops on an unchanged value). UI thread only.
    // Parameters:
    //   tab - the tab whose ring changes; a null tab is a no-op.
    //   on  - true to show the ring (and so start its blink), false to hide it.
    // Never throws: a TabStatus failure is logged (CATCH_LOG) and leaves the ring as it was.
    void TerminalPage::_SetTabFlashRing(const TerminalApp::Tab& tab, bool on)
    {
        if (!tab)
        {
            return;
        }
        try
        {
            const auto status = tab.TabStatus();
            if (!status)
            {
                return;
            }
            if (on)
            {
                _EnsureFlashRingBrush();
                status.AgentFlashRingBrush(_flashRingBrush);
            }
            status.AgentFlashRingVisible(on);
        }
        CATCH_LOG();
    }

    // Agentmaster (status-dot flash-ring color): parse the GLOBAL AppSettings::flashRingColor
    // ("#AARRGGBB"; the leading alpha byte is the ring opacity) into a Color, falling back to the
    // default red at 80% opacity (alpha 0xCC) on a malformed / empty value. ParseArgbHexColor
    // (AgentStatusColors.h) is the ONE parser shared with the Settings cog's color picker, so the
    // on-disk string and the rendered ring can never drift.
    winrt::Windows::UI::Color TerminalPage::_FlashRingColorFromSettings() const
    {
        return ParseArgbHexColor(_appSettings.flashRingColor,
                                 winrt::Windows::UI::ColorHelper::FromArgb(0xCC, 0xFF, 0x00, 0x00));
    }

    // Agentmaster (status-dot flash-ring color): lazily build this window's ONE shared flash-ring brush
    // from the current setting, on the first flash. Every flashing tab in the window is then pointed at
    // this instance (see _SetTabFlashRing), so a later color change updates them all at once.
    void TerminalPage::_EnsureFlashRingBrush()
    {
        if (!_flashRingBrush)
        {
            _flashRingBrush = Media::SolidColorBrush{ _FlashRingColorFromSettings() };
        }
    }

    // Agentmaster (status-dot flash-ring color): re-point the shared brush at the (possibly changed)
    // AppSettings::flashRingColor. Mutating the existing instance's Color live-updates EVERY tab whose
    // ring Fill is bound to it — no per-tab re-assert needed — so a settings change recolors the live
    // flash instantly; builds the brush if no tab has flashed yet. Called from the Settings cog Save
    // handler and the cross-window settings broadcast (each window owns its own brush).
    void TerminalPage::_RefreshFlashRingBrush()
    {
        const auto color = _FlashRingColorFromSettings();
        if (!_flashRingBrush)
        {
            _flashRingBrush = Media::SolidColorBrush{ color };
        }
        else
        {
            _flashRingBrush.Color(color);
        }
    }

    // Agentmaster (TAB_OVERLAY.md): apply the GLOBAL per-tab overlay rest/hover opacities
    // (AppSettings::tabOverlayRestOpacity / tabOverlayHoverOpacity) to every overlay this window hosts —
    // the LINKED badges (_claudeOverlays) AND the registry-less observe badges (_pendingOverlays), so a
    // pwsh/cmd/unprompted-claude badge dims/brightens the same as a managed one. Called on a cog Save +
    // the cross-window broadcast (the _RefreshFlashRingBrush idiom). UI thread only.
    void TerminalPage::_RefreshOverlayOpacities()
    {
        const double rest = _appSettings.tabOverlayRestOpacity;
        const double hover = _appSettings.tabOverlayHoverOpacity;
        for (const auto& [id, ov] : _claudeOverlays)
        {
            if (ov)
            {
                ov->SetOverlayOpacities(rest, hover);
            }
        }
        for (const auto& [wt, ov] : _pendingOverlays)
        {
            if (ov)
            {
                ov->SetOverlayOpacities(rest, hover);
            }
        }
    }

    // Agentmaster (Linked Lenses): show/hide the "selected/active" pill behind a tab's header — the
    // filled accent background TabHeaderControl.xaml binds to TerminalTabStatus.AgentSelectionVisible
    // / AgentSelectionBrush. It makes a session's tab read as the active tab while you stay on the
    // Agent Manager page, WITHOUT changing the real TabView selection or the per-dir tab color (Rule #12) —
    // a separate presentation layer, exactly like the status dot. UI thread only.
    void TerminalPage::_SetTabSelectionPill(const TerminalApp::Tab& tab, bool on)
    {
        if (!tab)
        {
            return;
        }
        try
        {
            const auto status = tab.TabStatus();
            if (!status)
            {
                return;
            }
            if (!on)
            {
                status.AgentSelectionVisible(false); // WINRT_OBSERVABLE_PROPERTY no-ops when already false
                return;
            }
            // The "selected" fill: the system accent at partial alpha, so the title + dot stay legible
            // on top (and it reads as one consistent "this is the picked tab" tint regardless of the
            // tab's own dir color). Resolved the same way WT picks the active-pane border accent
            // (_updatePaneResources) — guard with HasKey, with a sane WT-blue fallback.
            auto accent = winrt::Windows::UI::ColorHelper::FromArgb(0xFF, 0x00, 0x78, 0xD4);
            const auto res = Application::Current().Resources();
            if (const auto accentKey = winrt::box_value(L"SystemAccentColor"); res.HasKey(accentKey))
            {
                accent = winrt::unbox_value_or<winrt::Windows::UI::Color>(res.Lookup(accentKey), accent);
            }
            accent.A = 0x66; // ~40% — present enough to read "selected" without washing out the title
            status.AgentSelectionBrush(SolidColorBrush{ accent });
            status.AgentSelectionVisible(true);
        }
        CATCH_LOG();
    }

    // Agentmaster (Linked Lenses): re-evaluate which tab (if any) wears the "selected/active" pill.
    // The target is the managed session HOVERED in the Manager (a live preview that follows the
    // mouse), else the SELECTED session — but ONLY while the Agent Manager page is on screen and
    // that session actually has a tab in THIS window. Otherwise nothing is pilled. Idempotent: a
    // no-op when the target is unchanged; on a change it clears the old tab's pill and sets the new.
    // Called on a Manager lens change, a hover push, a tab switch and the page show (so it clears when
    // you leave the page and re-applies when you return). UI thread only.
    void TerminalPage::_UpdateManagerSelectionHighlight()
    {
        // Gate: the Agent Manager page must be on screen (_managerPageVisible — the page's one authority;
        // with the strip deselected under it, no tab index could answer this).
        const bool onManager = _managerPageVisible;
        if (!onManager)
        {
            // Off the Manager page, hover is meaningless. Clear it so returning to the page falls back
            // to the SELECTION until a genuine PointerEntered re-arms hover — otherwise a hover left
            // dangling by a keyboard tab-switch (no PointerExited) would wrongly pill on return.
            _managerHoverSessionId.clear();
        }

        // The pinned lens selection (independent of hover), read live so a restored/seeded selection is
        // honored without caching. Read UNCONDITIONALLY — not just on the Manager page: the reveal
        // tracking below must follow selection changes that happen while the page is HIDDEN (the
        // tab-switch funnel reselects the session you switch to), or merely RETURNING to the page
        // would read "selection changed" and surprise-scroll the strip.
        const std::wstring selection = _ManagerSelectedSessionId();

        std::wstring desired;
        if (onManager)
        {
            // Hover wins over the pinned lens selection (a live preview that follows the mouse).
            const std::wstring target = _managerHoverSessionId.empty() ? selection : _managerHoverSessionId;
            // Only pill a session whose tab lives in THIS window (a GLOBAL-scope card can name a
            // session hosted elsewhere — that window pills it, not this one).
            if (!target.empty() && _claudeTabs.find(target) != _claudeTabs.end())
            {
                desired = target;
            }
        }

        // Agentmaster (Linked Lenses — selection follows into view): when the SELECTED session changes
        // WHILE the Manager page is up (a board card / tree row click), scroll the tab strip so its tab
        // is visible — otherwise the selection pill can sit scrolled off-screen. (A RE-click of the
        // already-selected card is not a change; the click itself asks for that reveal —
        // _RevealClickedSessionTab.) Selection only — a hover preview must NOT scroll (it would jump the
        // strip as the pointer slides across cards) — and only a tab hosted in THIS window. Runs BEFORE
        // the pill's no-change early-return so clicking a card you were already hovering (pill
        // unchanged, selection changed) still scrolls. The tracking updates on EVERY pass (see the
        // selection read above), so only an on-Manager selection CHANGE reveals.
        const bool selectionChanged = selection != _selectionBroughtIntoView;
        _selectionBroughtIntoView = selection;
        if (onManager && selectionChanged && !selection.empty())
        {
            if (const auto it = _claudeTabs.find(selection); it != _claudeTabs.end())
            {
                if (const auto t = it->second.get())
                {
                    _RevealTabInStrip(t);
                }
            }
        }

        if (desired == _pilledSessionId)
        {
            return; // no change
        }
        // Clear the previously-pilled tab.
        if (!_pilledSessionId.empty())
        {
            if (const auto it = _claudeTabs.find(_pilledSessionId); it != _claudeTabs.end())
            {
                if (const auto t = it->second.get())
                {
                    _SetTabSelectionPill(t, false);
                }
            }
        }
        _pilledSessionId = desired;
        if (!desired.empty())
        {
            if (const auto it = _claudeTabs.find(desired); it != _claudeTabs.end())
            {
                if (const auto t = it->second.get())
                {
                    _SetTabSelectionPill(t, true);
                }
            }
        }
    }

    // Agentmaster (tab-strip reveal): scroll the tab strip so this tab's header is on screen. THE way
    // to reveal a tab: the selection funnel (_UpdatedSelectedTab) calls it for EVERY tab selection, the
    // Activate funnel (_FocusClaudeSessionTab) for a tab that was already selected, and the Manager for
    // its lens-selection changes and card clicks. Two phases, because the strip VIRTUALIZES: its
    // ItemsStackPanel derealizes a scrolled-off tab's container (ActualWidth reads 0, it isn't in the
    // visual tree), and StartBringIntoView silently NO-OPS on it — which is why selecting a far tab used
    // to switch the content without scrolling the strip (windows here hold hundreds of tabs, so "far" is
    // the common case). Phase 1: a realized header gets one precise, instant ChangeView on the strip's
    // own ScrollViewer (_tabStripScrollViewer — the Home button's instrument). Phase 2: a derealized
    // header is realized through the virtualization-aware ListViewBase::ScrollIntoView (the TabListView
    // is the scroller's nearest ListView ancestor), then the precise pass reruns on bounded Low-priority
    // ticks once the container has laid out. Instant scroll (no animation), the Home button idiom —
    // deterministic under the same-tick board rebuild a card click also triggers.
    //
    // Parameters:
    //   tab                      - the tab to reveal; null is a no-op.
    //   leaveFullyVisibleInPlace - true (the selection funnel, the already-selected Activate): a header
    //                              already wholly on screen is left exactly where it is — the one thing
    //                              StartBringIntoView got right; the tab you just clicked must not slide
    //                              out from under the pointer. false (the Manager's reveals): the header is
    //                              always placed inside the pads. The phase-2 retries always use the pads:
    //                              the strip is moving by then anyway.
    // Never throws: a failure is logged (CATCH_LOG) and the strip is simply left where it was.
    void TerminalPage::_RevealTabInStrip(const TerminalApp::Tab& tab, const bool leaveFullyVisibleInPlace)
    {
        if (!tab)
        {
            return;
        }
        try
        {
            const auto tvi = tab.TabViewItem();
            if (!tvi)
            {
                return;
            }
            // Claim the strip FIRST, so any older retry chain still waiting for its tab to realize stands
            // down — even when this reveal finishes in phase 1, an older chain must not scroll back after it.
            const auto generation = ++_revealTabStripGeneration;
            _EnsureTabStripScrollViewer();
            if (_AdjustStripToRevealItem(tvi, leaveFullyVisibleInPlace))
            {
                return; // realized — placed (or already where it belongs) in one precise pass
            }
            // Derealized (virtualized out). ListViewBase::ScrollIntoView realizes the container and
            // rough-scrolls it into the viewport (WT inserts the TabViewItems directly into TabItems,
            // so the item IS the TabViewItem). Fall back to StartBringIntoView when the template
            // isn't resolvable (it can still help a realized-but-unarranged item). The fallback acts only
            // while the strip's ScrollViewer is NOT bound: binding it turns the strip's bring-into-view off
            // (_EnsureTabStripScrollViewer), and the strip then ignores this request like MUX's own.
            ListView tabListView{ nullptr };
            auto node = _tabStripScrollViewer ? VisualTreeHelper::GetParent(_tabStripScrollViewer) : DependencyObject{ nullptr };
            while (node && !tabListView)
            {
                tabListView = node.try_as<ListView>();
                node = VisualTreeHelper::GetParent(node);
            }
            if (tabListView)
            {
                tabListView.ScrollIntoView(tvi);
            }
            else
            {
                tvi.StartBringIntoView();
            }
            _RevealTabRetryAdjust(tvi, 8, generation); // place it with the pads once it has realized
        }
        CATCH_LOG();
    }

    // Agentmaster: the precise reveal pass — measure the header against the strip's scroll VIEWPORT and
    // apply the pure DecideTabStripRevealOffset (TabDragMath.h: stay put under leave-in-place when it is
    // wholly on screen, otherwise land it inside [pad, viewport - pad]) with ONE instant ChangeView.
    //
    // The measurement is viewport-relative on purpose. MUX 2.8.4's TabScrollViewerStyle (Generic.xaml)
    // lays the `<` / `>` RepeatButtons out in their OWN grid columns beside the ScrollContentPresenter —
    // they do not overlay the viewport, as this function's first version assumed — so a position taken
    // relative to the ScrollViewer is shifted right by the `<` column while ViewportWidth counts only
    // the viewport: the old math kept ~0 DIP of clearance on the left and about two pads on the right,
    // and a "wholly on screen?" test built on it would misjudge every tab near the right edge. Measuring
    // against the scrolled content (the ScrollViewer's Content, its ItemsPresenter) minus HorizontalOffset
    // puts x == 0 exactly at the viewport's left edge.
    //
    // Parameters:
    //   tvi                      - the header to place.
    //   leaveFullyVisibleInPlace - see _RevealTabInStrip: true leaves a wholly visible header untouched.
    // Returns: false while the header has no usable layout (not loaded / virtualized out / the strip not
    //   laid out or its ScrollViewer not bound yet), so the caller realizes it and retries; true once it
    //   was measured — whether the strip moved or was already right.
    // Throws: whatever a XAML read throws on a torn-down element; both callers wrap it in CATCH_LOG.
    bool TerminalPage::_AdjustStripToRevealItem(const winrt::Microsoft::UI::Xaml::Controls::TabViewItem& tvi, const bool leaveFullyVisibleInPlace)
    {
        const auto& sv = _tabStripScrollViewer;
        if (!sv || !tvi || !tvi.IsLoaded())
        {
            return false;
        }
        const double w = tvi.ActualWidth();
        const double viewport = sv.ViewportWidth();
        if (w <= 0.0 || viewport <= 0.0)
        {
            return false; // derealized container (virtualization) or the strip hasn't laid out yet
        }
        const double cur = sv.HorizontalOffset();
        double x = 0.0; // the header's left edge, measured from the viewport's left edge
        if (const auto content = sv.Content().try_as<UIElement>())
        {
            // The viewport arranges its content at -HorizontalOffset, so a content-relative x minus the
            // offset is the viewport-relative x (give or take the presenter's 1-DIP left padding).
            x = static_cast<double>(tvi.TransformToVisual(content).TransformPoint({ 0.0f, 0.0f }).X) - cur;
        }
        else
        {
            // Not the stock template (no element content to measure against): fall back to the
            // ScrollViewer-relative position. At worst the pads come out uneven; the header still lands
            // on screen.
            x = static_cast<double>(tvi.TransformToVisual(sv).TransformPoint({ 0.0f, 0.0f }).X);
        }
        // The clearance kept between a header that HAD to be revealed and each viewport edge. It is
        // breathing room — the neighbor's edge stays visible, so there is visibly more strip beyond —
        // not a keep-out zone for the scroll arrows, which sit outside the viewport.
        constexpr double kRevealPadDips = 40.0;
        if (const auto target = ::Agentmaster::DecideTabStripRevealOffset(x, w, viewport, cur, sv.ScrollableWidth(), kRevealPadDips, leaveFullyVisibleInPlace))
        {
            sv.ChangeView(*target, nullptr, nullptr, true); // instant — the Home button's ChangeView idiom
        }
        return true;
    }

    // Agentmaster: the deferred fine-adjust behind _RevealTabInStrip's phase 2. ScrollIntoView
    // realizes a virtualized container on a LATER layout pass, never this tick — so retry the precise
    // pass on Low priority (runs post-layout) a bounded number of times, always placing with the pads
    // (the strip is already moving). If it never realizes (e.g. the tab closed mid-flight),
    // ScrollIntoView already landed it roughly in view; stop silently.
    //
    // Parameters:
    //   tvi        - the header being revealed.
    //   attempts   - retries left; <= 0 ends the chain.
    //   generation - the _revealTabStripGeneration this chain was started under. Any newer reveal
    //                (another tab selected meanwhile) bumps it, and this chain then stops instead of
    //                scrolling the strip back to a tab the user already moved past.
    // Never throws: each attempt is CATCH_LOG-wrapped, and a failure simply ends the chain.
    void TerminalPage::_RevealTabRetryAdjust(winrt::Microsoft::UI::Xaml::Controls::TabViewItem tvi, int attempts, const uint64_t generation)
    {
        if (!tvi || attempts <= 0)
        {
            return;
        }
        Dispatcher().RunAsync(CoreDispatcherPriority::Low, [weakThis = get_weak(), tvi, attempts, generation]() {
            if (auto page = weakThis.get())
            {
                try
                {
                    if (page->_revealTabStripGeneration != generation)
                    {
                        return; // superseded: a newer reveal owns the strip now
                    }
                    // A reveal issued before the strip was templated (early startup) can still land
                    // once the ScrollViewer exists — bind it here too (a no-op once bound).
                    page->_EnsureTabStripScrollViewer();
                    if (!page->_AdjustStripToRevealItem(tvi, /*leaveFullyVisibleInPlace*/ false))
                    {
                        page->_RevealTabRetryAdjust(tvi, attempts - 1, generation);
                    }
                }
                CATCH_LOG();
            }
        });
    }

    // Agentmaster (tab-strip reveal — the rename box): see TerminalPage.h. Runs on every
    // Tab::RenamerOpenChanged, which the tab raises AFTER the box's visibility flipped, so the header's
    // InRename() already reads the new state. Until the strip stopped honoring bring-into-view requests
    // (_EnsureTabStripScrollViewer), two side effects kept the box on screen: the box taking focus scrolled
    // it into view (BringIntoViewOnFocusChange), and MUX scrolled its SELECTED tab into view whenever the
    // strip's content changed size — the Equal-width rename hold widening the selected tab, a Fit-to-title
    // tab growing with the typed text. This replaces both, for the renamed tab only. (The second one also
    // scrolled the strip AWAY when the tab being renamed was not the selected one; that is gone too.)
    //   tab - the tab whose rename box just opened or closed; null does nothing.
    // Never throws: a failure is logged (CATCH_LOG -> [wil] in hooks.log), and the box may then sit partly
    // outside the strip's viewport until the next reveal.
    void TerminalPage::_TrackRenamingTabInStrip(const winrt::TerminalApp::Tab& tab)
    {
        if (!tab)
        {
            return;
        }
        try
        {
            const auto tvi = tab.TabViewItem();
            if (!tvi)
            {
                return;
            }
            const auto header = tvi.Header().try_as<winrt::TerminalApp::TabHeaderControl>();
            if (!header || !header.InRename())
            {
                // CLOSED: stop following this tab's size, but only when it is the tab being followed. Opening a
                // rename on another tab moves the focus there first, and XAML raises the previous box's
                // LostFocus (which commits and closes it) after that, so this close can arrive AFTER the next
                // rename's open: revoking blindly would drop the new rename's subscription.
                if (_renamingTabViewItem.get() == tvi)
                {
                    _renamingTabSizeChangedRevoker.revoke();
                    _renamingTabViewItem = nullptr;
                }
                return;
            }
            // OPENED: follow this tab's size until its box closes. Its SizeChanged reports every width change
            // while the box is open — the rename hold's MinWidth (_ApplyTabSizingToTab ran just before this)
            // landing on the next layout pass, a Fit-to-title or Compact tab growing with the text. Assigning the
            // revoker drops the previous rename's subscription, if one was still held.
            _renamingTabViewItem = winrt::make_weak(tvi);
            _renamingTabSizeChangedRevoker = tvi.SizeChanged(winrt::auto_revoke, [weakThis = get_weak(), weakTab = winrt::make_weak(tab)](auto&&, auto&&) {
                // Raised inside a layout pass: only QUEUE the reveal here. A ChangeView from inside the pass
                // would scroll the strip mid-layout (the layout-cycle class this codebase has hit before).
                if (const auto page = weakThis.get())
                {
                    if (const auto t = weakTab.get())
                    {
                        page->_QueueRevealRenamingTab(t);
                    }
                }
            });
            // The box itself: it just became visible, so a tab the user scrolled away from (the renameTab
            // action) or one cut off at the strip's edge is brought fully into view once it has laid out.
            _QueueRevealRenamingTab(tab);
        }
        CATCH_LOG();
    }

    // Agentmaster (tab-strip reveal — the rename box): see TerminalPage.h.
    //   tab - the renaming tab to reveal; null does nothing.
    // Never throws: a failure is logged ([exc] in hooks.log) and clears _renameRevealQueued, because a flag
    // left set would make every later call return early and no rename would ever be revealed again.
    void TerminalPage::_QueueRevealRenamingTab(const winrt::TerminalApp::Tab& tab)
    {
        if (!tab)
        {
            return;
        }
        try
        {
            // The newest request names the tab: if a rename opens on another tab while an older reveal is still
            // queued, the box the user is now typing in is the one to show.
            _renameRevealTarget = winrt::make_weak(tab);
            if (_renameRevealQueued)
            {
                return; // one reveal per burst — a tab that grows on every keystroke queues one, not one per key
            }
            _renameRevealQueued = true;
            // Low priority runs after the pending layout pass, so the reveal measures the tab at its NEW width.
            Dispatcher().RunAsync(CoreDispatcherPriority::Low, [weakThis = get_weak()]() {
                if (const auto page = weakThis.get())
                {
                    try
                    {
                        // Cleared FIRST: a size change during the reveal's own ChangeView queues the next one.
                        page->_renameRevealQueued = false;
                        if (const auto t = page->_renameRevealTarget.get())
                        {
                            // Leave-in-place: a renaming tab already wholly on screen never moves, so the box stays
                            // under the pointer that opened it; a tab cut off at an edge lands inside the pads.
                            page->_RevealTabInStrip(t, /*leaveFullyVisibleInPlace*/ true);
                        }
                    }
                    CATCH_LOG();
                }
            });
        }
        catch (...)
        {
            _renameRevealQueued = false;
            ::Agentmaster::AgentLogCaughtException(L"_QueueRevealRenamingTab");
        }
    }

    // Agentmaster (tab-strip reveal): how long _KeepTabHeaderInView waits before its SECOND check. The
    // first check runs on the next low-priority tick, right after the layout pass the action triggered; the
    // second covers what lands later — the tab context menu's close and its focus hand-back to the page
    // (Tab's contextMenuFlyout.Closed -> RequestFocusActiveControl), a deferred board bring-into-view.
    // Short enough that the user has not started scrolling the strip themselves yet.
    static constexpr int kStripKeepLateCheckMs = 400;

    // Agentmaster (tab-strip reveal): see TerminalPage.h. The measurement is _AdjustStripToRevealItem's —
    // the header's left edge relative to the viewport (measured against the scrolled content minus the
    // offset, because MUX puts the `<` / `>` scroll buttons in their own columns BESIDE the viewport) — and
    // it never moves the strip. Used to remember what the user could see before an action and to check it
    // afterwards.
    //   tab     - the tab whose header to measure; null reads 0.
    // Returns 0 when no part of the header is in the viewport OR it cannot be measured (its container is
    //   virtualized out — the strip only realizes headers near the view — not loaded yet, or the strip
    //   has no layout / no bound ScrollViewer); 1 when part of it is; 2 when all of it is.
    // Throws: whatever a XAML read throws on a torn-down element (the caller contains it).
    int TerminalPage::_TabHeaderStripVisibility(const winrt::TerminalApp::Tab& tab)
    {
        if (!tab)
        {
            return 0;
        }
        _EnsureTabStripScrollViewer();
        const auto& sv = _tabStripScrollViewer;
        const auto tvi = tab.TabViewItem();
        if (!sv || !tvi || !tvi.IsLoaded())
        {
            return 0;
        }
        const double w = tvi.ActualWidth();
        const double viewport = sv.ViewportWidth();
        if (w <= 0.0 || viewport <= 0.0)
        {
            return 0; // derealized container or a strip that hasn't laid out — nothing on screen to speak of
        }
        double x = 0.0;
        if (const auto content = sv.Content().try_as<UIElement>())
        {
            x = static_cast<double>(tvi.TransformToVisual(content).TransformPoint({ 0.0f, 0.0f }).X) - sv.HorizontalOffset();
        }
        else
        {
            x = static_cast<double>(tvi.TransformToVisual(sv).TransformPoint({ 0.0f, 0.0f }).X);
        }
        // Half a DIP of slack on each edge: layout rounding must not turn a header flush with an edge into
        // "partly hidden".
        if (x >= -0.5 && x + w <= viewport + 0.5)
        {
            return 2;
        }
        return (x + w > 0.0 && x < viewport) ? 1 : 0;
    }

    // Agentmaster (tab-strip reveal): see TerminalPage.h. Why the strip can move under an action that never
    // scrolls it: a window with hundreds of tabs only LAYS OUT the headers near the view and ESTIMATES the
    // width of the rest — measured 2026-10-01 on the release (416 tabs): ~175 DIP per header it had not
    // laid out, against a real 130 — so a re-layout of the strip while the action runs can leave the same
    // scroll offset showing a different stretch of tabs. That is the "tabs row jumped away to an
    // ununderstandable index" a Deactivate produced that day (the strip offset log here is what will name
    // the step that moves it). Each check: the tab is still WHOLLY on screen → nothing (logged only if the
    // offset changed anyway); otherwise → [strip] line + _RevealTabInStrip(tab, true), the virtualization-
    // aware reveal (a derealized header is realized first, then placed).
    //   weakTab               - the tab to keep in view; weak, so a tab closed meanwhile simply ends this.
    //   stripOffsetBefore     - the strip's HorizontalOffset before the action (-1 == unknown), for the log.
    //   stripScrollableBefore - its ScrollableWidth before the action (-1 == unknown), for the log: a change
    //                           there is the signature of the width estimate shifting.
    //   why                   - the action, named in the log line (e.g. L"deactivate").
    // Holds NO strong page/tab reference across the delay: if the window closes meanwhile, its last
    // reference must not be released on the threadpool (the fire_and_forget teardown gotcha). Never throws:
    // the body is caught and logged (Rule #18), and a failed check just leaves the strip where it is.
    winrt::fire_and_forget TerminalPage::_KeepTabHeaderInView(winrt::weak_ref<winrt::TerminalApp::Tab> weakTab, const double stripOffsetBefore, const double stripScrollableBefore, std::wstring why)
    {
        const auto weakThis{ get_weak() };
        const auto dispatcher{ Dispatcher() };
        // Whole DIPs, "?" for unknown — a log value, nothing more.
        const auto fmt = [](const double v) -> std::wstring {
            return v < 0.0 ? std::wstring{ L"?" } : std::to_wstring(static_cast<long long>(v + 0.5)); // v >= 0 here, so +0.5 rounds to nearest
        };
        try
        {
            for (int check = 1; check <= 2; ++check)
            {
                if (check == 2)
                {
                    co_await winrt::resume_after(std::chrono::milliseconds(kStripKeepLateCheckMs));
                }
                // Low priority: runs after the layout pass the action queued, so the strip has settled.
                co_await wil::resume_foreground(dispatcher, CoreDispatcherPriority::Low);
                const auto self{ weakThis.get() };
                const auto tab{ weakTab.get() };
                if (!self || !tab)
                {
                    co_return; // the window or the tab is gone — nothing left to keep in view
                }
                uint32_t idx = 0;
                if (!self->_tabs.IndexOf(tab, idx))
                {
                    co_return; // the tab left this window (closed / torn out) meanwhile
                }
                const auto& sv = self->_tabStripScrollViewer;
                const double offsetNow = sv ? sv.HorizontalOffset() : -1.0;
                const double scrollableNow = sv ? sv.ScrollableWidth() : -1.0;
                const std::wstring numbers = L"strip offset " + fmt(stripOffsetBefore) + L" -> " + fmt(offsetNow) +
                                             L", scrollable width " + fmt(stripScrollableBefore) + L" -> " + fmt(scrollableNow) +
                                             L" (check " + std::to_wstring(check) + L")";
                if (self->_TabHeaderStripVisibility(tab) == 2)
                {
                    // Still in view. A strip that moved anyway is logged once (check 1) as evidence; quiet otherwise.
                    const double moved = offsetNow - stripOffsetBefore;
                    if (check == 1 && stripOffsetBefore >= 0.0 && (moved > 1.0 || moved < -1.0))
                    {
                        ::Agentmaster::AppendStateLog(L"hooks.log", L"[strip] " + why + L": " + self->_DescribeTabForLog(tab) + L" still on screen; " + numbers + L"\n");
                    }
                    continue;
                }
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[strip] " + why + L": " + self->_DescribeTabForLog(tab) + L" (strip index " + std::to_wstring(idx) + L") was moved out of view; " + numbers + L" - revealing it again\n");
                self->_RevealTabInStrip(tab, /*leaveFullyVisibleInPlace*/ true);
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_KeepTabHeaderInView");
        }
    }

    // Agentmaster (tab-strip reveal — the explicit click half): a board card / tree row / side-panel card
    // click asks for its session's tab to be scrolled into view, whether or not the click CHANGED the
    // selection. The implicit reveal in _UpdateManagerSelectionHighlight fires only on a selection change,
    // and re-clicking the already-selected card changes nothing (_SelectSession early-outs, no lens push).
    // So after returning to the Manager from tab X — the lens auto-selects X, deliberately without
    // scrolling the strip — clicking X's card used to leave X's tab wherever the strip happened to be.
    // This bypasses both of those gates, and keeps the implicit reveal's other two conditions: the Agent
    // Manager page must be on screen (the selection pill only shows there, and off the page a side-panel
    // click is a PEEK that must not move the strip — SIDE_PANEL.md §3), and the session's tab must live in
    // THIS window (a GLOBAL card can name a session hosted in another window, which isn't the one being
    // looked at). A reveal that was already right is free: the precise pass finds nothing to move.
    //
    // Parameters:
    //   sessionId - the managed session whose card/row was clicked; empty is a no-op.
    // Never throws: the body is CATCH_LOG-wrapped (it runs straight from XAML click handlers).
    void TerminalPage::_RevealClickedSessionTab(const std::wstring& sessionId)
    {
        if (sessionId.empty() || !_tabView)
        {
            return;
        }
        try
        {
            if (!_managerPageVisible)
            {
                return; // off the Manager page: a side-panel click is a peek, and no pill marks the tab
            }
            if (const auto it = _claudeTabs.find(sessionId); it != _claudeTabs.end())
            {
                if (const auto t = it->second.get())
                {
                    _RevealTabInStrip(t);
                }
            }
        }
        CATCH_LOG();
    }

    // Agentmaster (consistent multi-line tab-row height): the tab strip's ListView stretches every tab
    // to the tallest REALIZED tab, so a tab whose title carries embedded newlines (a multi-line rename)
    // grew the WHOLE row only WHILE it was on-screen — scrolling it out (the ListView virtualizes it
    // away) snapped the row shorter, and scrolling back grew it again. Fix: compute the MAX title
    // line-count across ALL tabs (visible OR scrolled-off) and reserve that height on EVERY header's
    // invisible line-shim (TabHeaderControl::ReserveTitleLines), so the row measures that tall no matter
    // which tabs are realized. With no multi-line title the max is 1 and every shim collapses -> the slim
    // single-line strip, exactly as before. Cheap + idempotent (each header no-ops on an unchanged count);
    // called on any tab title change (_UpdateTitle) and on tab add/remove (_OnTabItemsChanged). UI thread.
    void TerminalPage::_UpdateReservedTabTitleLines()
    {
        int32_t maxLines = 1;
        for (const auto& tab : _tabs)
        {
            if (!tab)
            {
                continue;
            }
            // Count RENDERED line breaks. A WinUI TextBox — the rename box, where multi-line titles
            // are born — separates lines with a bare CR ('\r'), NOT LF: counting only '\n' saw every
            // renamed multi-line title as ONE line, so the reserve never engaged and the row still
            // snapped with virtualization (the reported bug). TextBlock breaks on CR, LF, and CRLF
            // alike, so count all three (CRLF as one break).
            int32_t lines = 1;
            const auto title = tab.Title();
            const wchar_t* s = title.c_str();
            for (size_t i = 0; s[i] != L'\0'; ++i)
            {
                if (s[i] == L'\r')
                {
                    ++lines;
                    if (s[i + 1] == L'\n')
                    {
                        ++i; // CRLF is one break
                    }
                }
                else if (s[i] == L'\n')
                {
                    ++lines;
                }
            }
            if (lines > maxLines)
            {
                maxLines = lines;
            }
        }
        for (const auto& tab : _tabs)
        {
            if (!tab)
            {
                continue;
            }
            const auto tvi = tab.TabViewItem();
            if (!tvi)
            {
                continue;
            }
            if (const auto header = tvi.Header().try_as<winrt::TerminalApp::TabHeaderControl>())
            {
                if (const auto impl = winrt::get_self<implementation::TabHeaderControl>(header))
                {
                    impl->ReserveTitleLines(maxLines); // self-guarded: only a real change touches the tree
                }
            }
        }
    }

    // Agentmaster (TAB_OVERLAY.md): build the per-tab "link badge" overlay for a Claude session and
    // install it into its terminal pane's top-right slot. Gated on AppSettings.showTabOverlay. A
    // re-attach replaces the prior overlay for that id (the old com_ptr's release detaches its
    // observer). Best-effort — a tab with no TerminalPaneContent is left alone.
    void TerminalPage::_AttachClaudeOverlay(const TerminalApp::Tab& tab, const std::wstring& sessionId)
    {
        if (!_appSettings.showTabOverlay || !_sessionRegistry || !tab || sessionId.empty())
        {
            return;
        }
        const auto tabImpl = _GetTabImpl(tab);
        if (!tabImpl)
        {
            return;
        }
        // Agentmaster (PRESSURE_POINTS.md item 4, stage 2): a badge is only ever seen on the tab on screen, so a tab that is not
        // shown (another tab is selected, or the Agent Manager page covers the window) and has no badge yet gets none now: it
        // waits in _deferredOverlays until _ApplyAgentTabSelection shows it (_AttachDeferredOverlay). A tab that already has
        // its badge - it was shown before - gets the replacement at once, as always.
        if (!_claudeOverlays.contains(sessionId) && (_managerPageVisible || _GetFocusedTab() != tab))
        {
            _deferredOverlays.insert_or_assign(sessionId, winrt::make_weak(tab));
            return;
        }
        _deferredOverlays.erase(sessionId);
        TerminalApp::TerminalPaneContent termContent{ nullptr };
        if (const auto rootPane = tabImpl->GetRootPane())
        {
            rootPane->WalkTree([&](auto&& pane) {
                if (termContent)
                {
                    return;
                }
                if (const auto content = pane->GetContent())
                {
                    if (const auto term = content.try_as<TerminalApp::TerminalPaneContent>())
                    {
                        termContent = term;
                    }
                }
            });
        }
        if (!termContent)
        {
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[overlay] " + sessionId + L" NOT attached (no TerminalPaneContent in tab)\n");
            return;
        }
        auto overlay = winrt::make_self<implementation::AgentTabOverlay>();
        overlay->Initialize(sessionId, _sessionRegistry);
        // Summary panel (TAB_OVERLAY.md): its show/hide is the GLOBAL AppSettings::showSummaryPanel, not
        // per-session — seed this overlay with the current value, and wire the pencil to flip the global
        // setting (freshest-disk RMW) + broadcast live to every linked overlay in this window.
        overlay->SetSummaryEnabled(_appSettings.showSummaryPanel);
        // Summary panel SIZE (TAB_OVERLAY.md resize): a GLOBAL setting
        // (AppSettings::summaryPanelWidthFraction/HeightFraction) stored as fractions of the pane so it
        // scales with the window. Seed this overlay with the current fractions; the grips persist a new
        // size on drag release via the resize handler below.
        overlay->SetSummarySize(_appSettings.summaryPanelWidthFraction, _appSettings.summaryPanelHeightFraction);
        // Summary panel newline-wrap mode (TAB_OVERLAY.md): a GLOBAL setting
        // (AppSettings::summaryPanelWrapNewlines) — seed this overlay with the current value; the wrap-line
        // toggle at the right of the panel's times bar flips it via the handler below.
        overlay->SetSummaryWrapNewlines(_appSettings.summaryPanelWrapNewlines);
        // Summary panel truncate mode (TAB_OVERLAY.md): also a GLOBAL setting
        // (AppSettings::summaryPanelTruncate) — seed this overlay; the truncate toggle (left of the wrap
        // toggle) flips it via the handler below.
        overlay->SetSummaryTruncate(_appSettings.summaryPanelTruncate);
        // Summary panel whole-conversation mode (the summary's conversation chain): a GLOBAL setting
        // (AppSettings::summaryPanelShowHistory, default ON) — seed this overlay; the ⏮ toggle (leftmost
        // in the times bar, shown only when there IS earlier history: an earlier session of the chain or
        // a part before a /compact) flips it via the handler below.
        overlay->SetSummaryShowHistory(_appSettings.summaryPanelShowHistory);
        // Per-tab overlay REST/HOVER opacities (TAB_OVERLAY.md): GLOBAL settings
        // (AppSettings::tabOverlayRestOpacity / tabOverlayHoverOpacity) — seed this overlay; the cog's
        // "Overlay opacity" slider re-applies them live via _RefreshOverlayOpacities (Save + broadcast).
        overlay->SetOverlayOpacities(_appSettings.tabOverlayRestOpacity, _appSettings.tabOverlayHoverOpacity);
        // Tab-color MODE (inferred working dir): a GLOBAL setting (AppSettings::tabColorMode) — seed
        // this overlay so its subline / Open Path / Copy Path resolve the session's EFFECTIVE work dir
        // (the inferred dir under the Inferred mode); a cog Save re-applies it live via
        // _ReapplyManagedTabColors (the same broadcast that repaints the tabs).
        overlay->SetTabColorMode(static_cast<int>(_appSettings.tabColorMode));
        // Model families (current-model adornment): a GLOBAL setting (AppSettings::modelFamilies) —
        // seed this overlay's row-1 model shortener; a cog Save re-applies it live via the same
        // _ReapplyManagedTabColors broadcast that pushes the tab-color mode.
        overlay->SetModelFamilies(_appSettings.modelFamilies);
        // The GLOBAL PAUSE (DELIVERY.md §17.3): process-wide SCHEDULER state, not a setting and not a
        // fact of the session — seed this badge, so a tab that is opened, bound or re-attached while the
        // Prompt Queue Runner is paused reads "<current> (Off globally)" from its first frame. Every later
        // change reaches it through this window's global-pause listener (_ApplyGlobalPauseShown), which
        // walks _claudeOverlays. A change that lands between this read and the map insert below cannot be
        // lost: its hop is queued on THIS thread and runs after this function, when the badge is in the map.
        // No scheduler (engine init did not run) reads as "not paused" — the plain badge.
        overlay->SetGlobalPauseShown(_scheduler && _scheduler->GlobalPaused());
        {
            auto weakThis = get_weak();
            overlay->SetSummaryToggleHandler([weakThis]() {
                if (auto self = weakThis.get())
                {
                    self->_ToggleSummaryPanel();
                }
            });
            overlay->SetSummaryWrapToggleHandler([weakThis]() {
                if (auto self = weakThis.get())
                {
                    self->_ToggleSummaryWrap();
                }
            });
            overlay->SetSummaryTruncateToggleHandler([weakThis]() {
                if (auto self = weakThis.get())
                {
                    self->_ToggleSummaryTruncate();
                }
            });
            overlay->SetSummaryHistoryToggleHandler([weakThis]() {
                if (auto self = weakThis.get())
                {
                    self->_ToggleSummaryHistory();
                }
            });
            // A grip drag persists the new size GLOBALLY (the treeSort / archiveSplitFraction idiom): a
            // freshest-disk read-modify-write of just these two fields, keep this window's in-memory copy
            // in step (so a later cog Save can't regress it), then apply it LIVE to every linked overlay
            // in this window. Other already-open windows adopt it on their next launch.
            overlay->SetSummaryResizeHandler([weakThis](double wf, double hf) {
                auto self = weakThis.get();
                if (!self)
                {
                    return;
                }
                auto s = ::Agentmaster::LoadAppSettings();
                s.summaryPanelWidthFraction = wf;
                s.summaryPanelHeightFraction = hf;
                ::Agentmaster::SaveAppSettings(s);
                self->_appSettings.summaryPanelWidthFraction = wf;
                self->_appSettings.summaryPanelHeightFraction = hf;
                for (const auto& [id, ov] : self->_claudeOverlays)
                {
                    if (ov)
                    {
                        ov->SetSummarySize(wf, hf);
                    }
                }
            });
            // Agentmaster (SUMMARY_JUMP.md): a numbered prompt's jump button -> center this session's
            // terminal view on where the prompt is rendered. The overlay has no control reference, so it
            // hands us the session's prompt list + the clicked index; we resolve the tab's TermControl by
            // sessionId at click time (robust to a pane restart) and call JumpToConversationPrompt.
            overlay->SetJumpHandler([weakThis, sessionId](const std::vector<std::wstring>& msgs, int index) -> int {
                auto self = weakThis.get();
                return self ? self->_JumpToPromptInSession(sessionId, msgs, index) : -1;
            });
            // Agentmaster (SUMMARY_JUMP.md): per-icon eligibility — resolve every prompt to a row (-1 ==
            // not on screen) so the overlay can dim the jump buttons that currently won't work. One
            // linearize+resolve; the overlay calls it on (re)build, on a 5 s tick, and after a click.
            overlay->SetEligibilityHandler([weakThis, sessionId](const std::vector<std::wstring>& msgs) -> std::vector<int> {
                auto self = weakThis.get();
                return self ? self->_JumpEligibilityInSession(sessionId, msgs) : std::vector<int>{};
            });
            // Agentmaster (SUMMARY_JUMP.md §7): the overlay's row-2 ↑/↓ buttons run the SAME nav as
            // alt+up/down for THIS session — scroll to the prev/next off-screen sent prompt, highlight it,
            // and play the boundary sound at the ends (_ScrollAdjacentPrompt does all three).
            overlay->SetAdjacentPromptHandler([weakThis, sessionId](bool up) {
                if (auto self = weakThis.get())
                {
                    self->_ScrollAdjacentPrompt(sessionId, up);
                }
            });
            // Agentmaster (PENDING_INPUT.md §8): the copy menu's "Copy Current Prompt" reads the UNSENT
            // draft LIVE out of this session's buffer. The overlay has no control reference (same reason
            // as the jump handler), so the page does the read — resolved by sessionId at click time, so a
            // pane restart can't strand a captured stale control — and hands back "" if it isn't
            // readable, which makes the copy fall back to the observer's recorded draft.
            overlay->SetLiveDraftHandler([weakThis, sessionId]() -> std::wstring {
                auto self = weakThis.get();
                return self ? self->_ReadLiveDraftForSession(sessionId) : std::wstring{};
            });
            // Agentmaster (PENDING_INPUT.md §8d): the MAIL button's default click REMOVES the draft from
            // the input box after queueing it (a move); Shift+Click keeps it. The overlay can't inject, so
            // the page runs the verified clear (self-marshaling; a no-op if the box isn't ours / is empty).
            overlay->SetClearDraftHandler([weakThis, sessionId]() {
                if (auto self = weakThis.get())
                {
                    self->_ClearLiveDraftForSession(sessionId);
                }
            });
            // Agentmaster (transcript overlay): the badge copy menu's "Transcript ▸ Show" and the summary
            // panel's "Show Transcript" open THIS session's transcript in the window-level reading view —
            // a page-owned layer, so the overlay only fires this opener.
            overlay->SetShowTranscriptHandler([weakThis, sessionId]() {
                if (auto self = weakThis.get())
                {
                    self->_ShowTranscriptOverlayForSession(sessionId, L"tab badge");
                }
            });
            // Agentmaster (HOOKS.md "Connection lost mid-response — the automatic restart"; the user's pick of 2026-11-25, "Tab badge
            // countdown"): the restart row's ⟳ Restart now / ✕ Stop act on THIS window's track for the session (the window hosting
            // the tab plans its restart), the same entry points Telegram's 🔁 / ✋ reach through the session-action fan-out.
            overlay->SetAutoRestartHandlers(
                [weakThis, sessionId]() {
                    if (auto self = weakThis.get())
                    {
                        ::Agentmaster::LogNav(L"auto-restart-now (tab badge) " + ::Agentmaster::ShortId(sessionId) + L" -> " + self->_AutoRestartNow(sessionId));
                    }
                },
                [weakThis, sessionId]() {
                    if (auto self = weakThis.get())
                    {
                        ::Agentmaster::LogNav(L"auto-restart-stop (tab badge) " + ::Agentmaster::ShortId(sessionId) + L" -> " + self->_AutoRestartStop(sessionId));
                    }
                });
        }
        if (const auto impl = winrt::get_self<implementation::TerminalPaneContent>(termContent))
        {
            impl->SetAgentOverlay(overlay->Root());
            impl->SetAgentSummaryOverlay(overlay->SummaryRoot()); // 2nd slot: the pencil-toggled summary panel (TAB_OVERLAY.md)
            {
                // Push the live pane size into the overlay (on the wrapper's SizeChanged + once now) so it
                // can size the summary panel as a fraction of the pane (TAB_OVERLAY.md resize). Weak so the
                // pane handler can't keep the overlay alive past tab teardown.
                auto weakOverlay = overlay->get_weak();
                impl->SetSummaryPaneSizeHandler([weakOverlay](double w, double h) {
                    if (const auto ov = weakOverlay.get())
                    {
                        ov->OnSummaryPaneSize(w, h);
                    }
                });
            }
            impl->SetAgentManaged(true); // exclude this managed-session pane from broadcast input (item 2)
            _claudeOverlays[sessionId] = overlay; // replaces any prior overlay for this id
            // Agentmaster (SUMMARY_JUMP.md §4, perf): seed the focus flag — a fresh overlay defaults to
            // NOT focused, so a session bound while its own tab is already selected (a launch focuses the
            // new tab, then the observer binds it a tick later — no further tab switch follows) would
            // otherwise never run its jump-eligibility resolve. The tab-switch funnel maintains it after.
            if (const auto focused = _GetFocusedTab())
            {
                overlay->SetTabFocused(_ClaudeSessionForTab(focused) == sessionId);
            }
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[overlay] " + sessionId + L" attached\n");
        }
    }

    // Agentmaster (PRESSURE_POINTS.md item 4, stage 2): see TerminalPage.h. The session that decides is the one the shown tab
    // hosts NOW (a /clear or /resume re-home may have moved the session since its attach was parked), so the parked tab is
    // never trusted; its entry is only the "no badge made yet" record. _AttachClaudeOverlay re-checks the settings and that
    // the tab is on screen, and makes the badge exactly as an immediate attach would (seeded from the current settings).
    void TerminalPage::_AttachDeferredOverlay(const TerminalApp::Tab& tab) noexcept
    {
        if (!tab || _deferredOverlays.empty())
        {
            return;
        }
        try
        {
            const auto sid = _ClaudeSessionForTab(tab);
            if (sid.empty() || !_deferredOverlays.contains(sid))
            {
                return;
            }
            _deferredOverlays.erase(sid);
            _AttachClaudeOverlay(tab, sid);
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"TerminalPage::_AttachDeferredOverlay");
        }
    }

    // Agentmaster (SUMMARY_JUMP.md): center the terminal view of `sessionId`'s tab on where the i-th
    // conversation prompt is rendered. Resolves the tab's TermControl by sessionId (live, so a pane
    // restart can't strand a captured stale control), hands it the prompt list, and lets
    // TermControl::JumpToConversationPrompt do the resolve + center. Returns the buffer row, or -1 (no
    // tab / no control / prompt not on screen). UI thread.
    // Agentmaster (SUMMARY_JUMP.md): the live TermControl hosting a managed session's tab (or null). Walks
    // the tab's pane tree at call time, so a pane restart can't strand a captured stale control.
    Microsoft::Terminal::Control::TermControl TerminalPage::_ControlForSession(const std::wstring& sessionId)
    {
        const auto it = _claudeTabs.find(sessionId);
        if (it == _claudeTabs.end())
        {
            return nullptr;
        }
        const auto tab = it->second.get();
        if (!tab)
        {
            return nullptr;
        }
        const auto tabImpl = _GetTabImpl(tab);
        if (!tabImpl)
        {
            return nullptr;
        }
        Microsoft::Terminal::Control::TermControl control{ nullptr };
        if (const auto rootPane = tabImpl->GetRootPane())
        {
            rootPane->WalkTree([&](auto&& pane) {
                if (control)
                {
                    return;
                }
                if (const auto content = pane->GetContent())
                {
                    if (const auto term = content.try_as<TerminalApp::TerminalPaneContent>())
                    {
                        if (const auto impl = winrt::get_self<implementation::TerminalPaneContent>(term))
                        {
                            control = impl->GetTermControl();
                        }
                    }
                }
            });
        }
        return control;
    }

    // Agentmaster (PENDING_INPUT.md §8): read a session's UNSENT input-box draft out of its LIVE
    // terminal buffer, right now — the primary source behind every copy menu's "Copy Current Prompt".
    // This is the same read the scan lane performs each liveness tick (ControlCore::ReadPendingInputDraft
    // → the pure DetectPendingInput), just on demand, so the copy is the box as rendered at click time
    // rather than up to one tick stale.
    //
    // WRAPPED, because every one of its failure modes is ORDINARY and none may cost the user a copy:
    // the session's tab may live in ANOTHER window (a different UI thread — _ControlForSession answers
    // null, which is exactly why the caller has a fallback), the tab may be dormant (window-restored,
    // its claude never started — no buffer to read), the control may be torn down mid-click, or the
    // buffer may not be initialized yet. All of those return "" here, and CopySessionField then falls
    // back to the observer's recorded SessionInfo::pendingInput. UI thread only.
    std::wstring TerminalPage::_ReadLiveDraftForSession(const std::wstring& sessionId)
    {
        try
        {
            const auto control = _ControlForSession(sessionId);
            if (!control || control.ConnectionState() == TerminalConnection::ConnectionState::NotConnected)
            {
                return {}; // not hosted here, or dormant (no started buffer) — the remembered draft answers
            }
            const auto h = control.ReadPendingInputDraft();
            return std::wstring{ h.c_str(), h.size() };
        }
        catch (...)
        {
            // Rule #18: log what threw + where; the recovery (an empty read → the remembered draft)
            // is unchanged. Same shape as the scan lane's per-control guard.
            ::Agentmaster::AgentLogCaughtException(L"_ReadLiveDraftForSession");
            return {};
        }
    }

    // Agentmaster (DELIVERY.md §11 / DELIVERY_PLAN.md R4+R5): ONE fresh tri-state read of a session's
    // input box — {InputBoxState as int32, draft text}, decoded from TermControl::ReadInputBoxProbe's
    // "<state digit><text>" encoding (one call, so a buffer mutation can never split verdict from
    // text). `maxRows` raises the read window past the scan's 120 rows for verification reads (a
    // filled prompt can render taller). Every ordinary failure — unhosted, dormant, torn down,
    // pre-initialized — answers {Unknown, ""}: "no information", which no consumer treats as safe.
    std::pair<int32_t, std::wstring> TerminalPage::_ReadInputBoxProbeForSession(const std::wstring& sessionId, int32_t maxRows)
    {
        constexpr auto unknown = static_cast<int32_t>(::Agentmaster::InputBoxState::Unknown);
        try
        {
            const auto control = _ControlForSession(sessionId);
            if (!control || control.ConnectionState() == TerminalConnection::ConnectionState::NotConnected)
            {
                return { unknown, std::wstring{} };
            }
            const auto h = control.ReadInputBoxProbe(maxRows);
            if (h.empty())
            {
                return { unknown, std::wstring{} }; // terminal not initialized yet
            }
            const std::wstring encoded{ h.c_str(), h.size() };
            const int32_t state = static_cast<int32_t>(encoded[0] - L'0');
            if (state < static_cast<int32_t>(::Agentmaster::InputBoxState::Unknown) ||
                state > static_cast<int32_t>(::Agentmaster::InputBoxState::MenuOpen))
            {
                return { unknown, std::wstring{} }; // malformed encoding — treat as no information
            }
            return { state, encoded.substr(1) };
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_ReadInputBoxProbeForSession");
            return { unknown, std::wstring{} };
        }
    }

    // Agentmaster (PENDING_INPUT.md §9): how many VISUAL rows the session's input box spans right now
    // (newlines + 1), off the SAME cached shallow scan as _ReadLiveDraftForSession. The draft-clear
    // ladders read this beside the draft TEXT: the text drops trailing blank rows, so a box that reads
    // empty can still span several rows — leftover "" rows (newlines) that Ctrl+U collapses one per
    // press. > 1 tells the ladder to keep pressing until the box is a single row ("clean up empty lines
    // ... until no newlines appear"), and a drop between two reads is the PROGRESS signal that a cleaned
    // "" row (invisible to the trimmed text read) is not a stall. Every ordinary failure — not hosted
    // here, dormant, torn down — reads 0 (no box), which the ladder treats as single-row. UI thread.
    int32_t TerminalPage::_ReadInputBoxBodyRowsForSession(const std::wstring& sessionId)
    {
        try
        {
            const auto control = _ControlForSession(sessionId);
            if (!control || control.ConnectionState() == TerminalConnection::ConnectionState::NotConnected)
            {
                return 0; // not hosted here, or dormant (no started buffer)
            }
            return control.ReadInputBoxBodyRows();
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_ReadInputBoxBodyRowsForSession");
            return 0;
        }
    }

    // ---- The DRAFT SWAP (PENDING_INPUT.md §9) ------------------------------------------------
    //
    // THE PROBLEM. A prompt is delivered as a bracketed paste plus a submit CR. A paste lands AT THE
    // CURSOR, so if the box already holds the user's UNSENT draft, the CR submits draft + prompt as
    // ONE message the user never wrote and never pressed Enter on — and the draft is gone. The state
    // machine cannot prevent this on its own: a draft is deliberately a transient FACT, never
    // SessionState (Rule #7/#13), so a session holding one still reads Idle / WaitingForInput, which
    // is exactly the "ready to send" set.
    //
    // THE SWAP. Take the draft out of the way, send, put it back — every step VERIFIED by re-reading
    // the box, never assumed:
    //
    //   1. READ    the box (live buffer; the observer's remembered draft is the payload fallback —
    //              PickCurrentPromptText, the same rule "Copy Current Prompt" uses, §8).
    //   2. LOCK    the control read-only, so the user's own keystrokes cannot interleave with the
    //              swap. They still SEE everything happening in the tab; they just cannot type into
    //              it for the ~1s it takes. WT short-circuits the read-only check for key events, so
    //              this is silent (no warning dialog per keystroke).
    //   3. CLEAR   with Ctrl+U (into the TUI's kill-ring), re-reading until the box is CONFIRMED
    //              empty; DecideDraftClear escalates to backspaces and finally gives up.
    //   4. ABORT   if it never confirms empty: send NOTHING, roll the prompt back to Pending, restore
    //              whatever is in the box, unlock. A prompt sent late is recoverable; a mangled
    //              message is not (Rule #16's spirit — never lose what the user wrote).
    //   5. SEND    the prompt through the unchanged recipe, so the echo dedup, the pickup guard and
    //              the Enter-retry watchdog all still apply to it.
    //   6. AWAIT   the prompt actually LEAVING the box (a turn-started signal + an empty box). If it
    //              is still sitting there un-submitted we do NOT restore — yanking then would merge
    //              into it, the very bug this exists to prevent — and the draft stays in the kill-ring
    //              (a manual Ctrl+Y recovers it) and in the registry's memory, both logged.
    //   7. RESTORE with Ctrl+Y — the kill-ring hands back the user's EXACT bytes, round-tripped by the
    //              TUI rather than re-typed by us — verified; if the yank puts nothing back, the draft
    //              we READ is re-pasted with BuildPromptFill (no submit CR). Never both: the paste
    //              runs only on a box VERIFIED still empty after the yank.
    //   8. UNLOCK  (only the read-only WE took) and re-record the draft so the "3 dots" stay honest.
    //
    // Off => step 2 onward is skipped and the injection is byte-identical to the historical behavior
    // (AppSettings::preserveDraftOnSend). A session with an EMPTY box takes the same fast path: there
    // is nothing a paste could merge into.

    // Pacing. The poll is what makes every step VERIFIED rather than assumed: inject, wait one beat
    // for Claude's TUI to repaint, re-read the box. 60ms is well under a frame budget yet far above
    // the ConPTY round-trip, so a normal swap costs ~2-4 polls end to end. The budgets bound each
    // phase independently: clearing is quick or it is broken; the SUBMIT wait is long because it must
    // outlast the Enter-retry watchdog's presses (3s + 6s + 6s) before we conclude the prompt is
    // stuck in the box; restoring is quick again.
    static constexpr int64_t kDraftSwapPollMs = 60;
    static constexpr int64_t kDraftSwapActionSettleMs = 300; // how long one keystroke gets to land + repaint before we judge it
    static constexpr int64_t kDraftSwapClearBudgetMs = 2400;
    static constexpr int64_t kDraftDiscardBudgetMs = 4000; // the mail-move DISCARD ladder walks ~a line per round (the swap's stash clears whole-box in one press), so it gets a larger wall-clock; a single-line clear still finishes in ~150ms
    static constexpr int64_t kDraftSwapSubmitBudgetMs = 18000;
    static constexpr int64_t kDraftSwapRestoreBudgetMs = 1200;
    // Agentmaster (DELIVERY.md §11 / DELIVERY_PLAN.md R4 — VERIFIED PLACEMENT):
    static constexpr int32_t kSendVerifyProbeRows = 1000; // the raised read window for verification reads — a filled prompt can render taller than the scan's fixed 120 rows
    static constexpr int64_t kSendVerifySettleMs = 1500; // per fill: how long the read-back may keep settling while the box is still CHANGING (progress-extended)
    static constexpr int64_t kSendVerifySettleHardCapMs = 4000; // absolute cap on one fill's settle, however long the box keeps growing
    // DELIVERY.md §20 — the LATE-DRAW GRACE: a fill whose box still reads EMPTY when its settle ends gets this much more
    // watching before it is judged eaten and typed again. A busy claude can draw a paste well past the 1.5 s settle (the
    // 2026-11-03 e2e gate, build b20261103-1: under load "eaten" verdicts re-filled prompts claude then drew TWICE or
    // three times, and the merge that followed failed them); a paste claude really ate never shows, so waiting costs
    // that rare case 3 s per fill and nothing else. The grace re-anchors the settle, so a fill that shows late still
    // gets the whole progress-extended settle (up to kSendVerifySettleHardCapMs) to finish drawing.
    static constexpr int64_t kSendVerifyLateDrawGraceMs = 3000;
    static constexpr int32_t kSendVerifyMaxFills = 3; // fill attempts per delivery before giving up (was 2; raised per the confirm-and-retry directive, DELIVERY.md §12 — inner re-fills are livelock-free: they never touch the advance trigger)
    static constexpr int64_t kSendUndoBudgetMs = 5000; // wall-clock cap on the Foreign undo ladder
    static constexpr int64_t kDraftSwapRestoreHardCapMs = 4000; // R6a: the restore settle extends while the box is still CHANGING (a large stash pop's repaint outruns the fixed 1.2s), up to this
    // Agentmaster (PENDING_INPUT.md §11 — the FORK CARRY's piecewise fill pacing). Each piece is a bracketed
    // paste that must VISIBLY land before the next is sent (claude's classic paste handler reads React
    // props, so two pastes arriving in one input chunk could both mint the same paste id — the second
    // placeholder would then silently point at the wrong content). The waits bound a delivery that holds
    // the tab read-only, so they are generous only where silence has a benign explanation:
    static constexpr int64_t kDraftFillFirstPieceMs = 6000; // the FIRST piece doubles as the TUI-readiness probe: a box still empty after this == claude ate the paste pre-raw-mode (the pump retries from piece 1). Generous on purpose — the pump only starts once the box RENDERED empty, so silence here is far likelier a slow render (a big fork still loading) than a lost paste, and giving up early would strand a partial copy
    static constexpr int64_t kDraftFillPieceMs = 8000; // a LATER piece: the TUI is proven ready, so a silence this long means it is wedged, not busy — stop typing (never guess past it)
    static constexpr int64_t kDraftFillPieceGapMs = 90; // one render beat after a piece shows, before the next — the new props (and paste-id counter) are installed
    static constexpr int32_t kSendVerifyStrikeLimit = 2; // unverifiable deliveries per prompt before it FAILS terminally (a plain rollback would re-fire the same doomed verify forever — the RC2 livelock shape). §12: the terminal strike no longer pauses the autorunner — the prompt Fails (bounded forward progress, never the same doomed verify twice more) but the MODE stays the user's; a persistent wall is held upstream by the pre-flight decline + the recorded box state, which never strike.

    // Do two box reads describe the same draft? Both sides come out of the SAME detector on the same
    // box, so a plain comparison is fair; only trailing whitespace is normalized away (the box
    // reserves vertical slack, and a focused empty line can render as padding).
    static std::wstring DraftSwapNormalize(std::wstring_view s)
    {
        size_t end = s.size();
        while (end > 0 && (s[end - 1] == L' ' || s[end - 1] == L'\t' || s[end - 1] == L'\n' || s[end - 1] == L'\r'))
        {
            --end;
        }
        return std::wstring{ s.substr(0, end) };
    }

    // Agentmaster (DELIVERY.md §15): the key every swap-side EQUALITY compare goes through —
    // DraftSwapNormalize's trailing trim on top of the full prompt compare key
    // (::Agentmaster::NormalizePromptTextForCompare: line breaks folded, invisible characters dropped,
    // NFC). "Both sides come out of the same detector" stopped being the whole story once the paste
    // channel SANITIZES (PromptFillBody): a draft re-pasted by the fallback, or a prompt sitting in the
    // box after claude's own cleanup, reads back without the invisible characters the text we hold
    // still carries — and an exact compare would then (a) never see a restore land, and worse (b) read
    // a prompt still stuck in the box as "gone" in the submit-await, which with any turn signal lit
    // would restore the draft INTO that un-submitted prompt: the very merge the swap exists to prevent.
    // Emptiness checks deliberately keep plain DraftSwapNormalize (an invisible-only box is not empty
    // to claude, so it must not be to the clear ladder either).
    //   s       — a box read or a draft/prompt text.
    //   returns — the compare key, trailing whitespace trimmed.
    //   throws  — std::bad_alloc on allocation failure only.
    static std::wstring DraftSwapCompareKey(std::wstring_view s)
    {
        return DraftSwapNormalize(::Agentmaster::NormalizePromptTextForCompare(s));
    }

    // Agentmaster (DELIVERY.md §15): the [delivered] line's forensic note for a prompt the paste channel
    // had to SANITIZE (claude's invisible-character rule + NFC, PromptFillBody) — so a delivery whose
    // pasted text differs from the queued text is visible in hooks.log instead of silently different.
    //   text    — the prompt as queued.
    //   returns — "" when the pasted body is the queued text (modulo the CR fold), else
    //             ", sanitized=<queued chars>-><pasted chars>".
    //   throws  — std::bad_alloc on allocation failure only.
    static std::wstring DeliverySanitizeNote(const std::wstring& text)
    {
        const std::wstring folded = ::Agentmaster::FoldCrToLf(text);
        const std::wstring body = ::Agentmaster::PromptFillBody(text);
        if (body == folded)
        {
            return {};
        }
        return L", sanitized=" + std::to_wstring(folded.size()) + L"->" + std::to_wstring(body.size());
    }

    // Agentmaster (DELIVERY.md RC4): newline-fold for the submit-await's box-vs-sent-text compare —
    // CRLF and a lone CR both read as LF, the same fold BuildPromptFill applies at inject (a
    // compose-sourced submission carries \r; the box detector emits \n — without the fold the two
    // could never compare equal).
    static std::wstring DraftSwapFoldCr(std::wstring_view s)
    {
        std::wstring out;
        out.reserve(s.size());
        for (size_t i = 0; i < s.size(); ++i)
        {
            if (s[i] == L'\r')
            {
                out.push_back(L'\n');
                if (i + 1 < s.size() && s[i + 1] == L'\n')
                {
                    ++i; // collapse CRLF -> one LF
                }
            }
            else
            {
                out.push_back(s[i]);
            }
        }
        return out;
    }

    // Agentmaster (DELIVERY.md §20): the placeholder render a prompt's verified fill committed as, read out of a
    // registry snapshot — TrustedCommittedRender over the matching queue entry, COPIED so it outlives the snapshot.
    // The window's two "is our prompt still in the box?" readers (the draft swap's submit wait, the Enter rescue's
    // verified presser) go through it, so both apply the same trust window as the scheduler's draft guard.
    //   info      — a registry snapshot (SessionRegistry::Get), or nullopt for a session that is gone.
    //   promptId  — the watched prompt's id.
    //   nowUnixMs — the wall clock (TtNowMs: the system clock QueuedPrompt::injectedAtUnixMs is stamped with).
    //   returns   — the render, or "" when the session or the prompt is gone, nothing was recorded, or the render is
    //               past its trust window.
    //   throws    — std::bad_alloc on allocation failure only (the copy).
    static std::wstring CommittedRenderIn(const std::optional<::Agentmaster::SessionInfo>& info, const std::wstring& promptId, int64_t nowUnixMs)
    {
        if (!info)
        {
            return {};
        }
        for (const auto& p : info->queue)
        {
            if (p.id == promptId)
            {
                return std::wstring{ ::Agentmaster::TrustedCommittedRender(p, nowUnixMs) };
            }
        }
        return {};
    }

    // The submitter this window registers next to its injector. Called on the SENDING thread — the
    // scheduler worker, or another window's Manager UI thread for a Send-now — so it must stay cheap
    // and thread-safe: nothing here touches _appSettings, the controls, or the in-flight map (all
    // UI-thread state). HasInjector is the honest accept test; false reproduces exactly the old
    // "no injector bound yet" contract, and the caller performs its usual Rule-#4 rollback.
    bool TerminalPage::_AcceptPromptSubmission(const ::Agentmaster::PromptSubmission& submission)
    {
        if (!_sessionRegistry || !_sessionRegistry->HasInjector(submission.sessionId))
        {
            return false;
        }
        _SubmitPromptWithDraftSwap(submission); // self-marshals; owns the outcome (incl. any rollback)
        return true;
    }

    winrt::fire_and_forget TerminalPage::_SubmitPromptWithDraftSwap(::Agentmaster::PromptSubmission submission)
    {
        // Terminate-net (the _SweepClaudeLiveness idiom): an exception escaping a fire_and_forget is
        // std::terminate, so the body is an awaitable IAsyncAction whose exceptions land on this
        // co_await. The Impl additionally unlocks the control on its own failure paths — releasing
        // read-only is UI-thread-affine, so it can never ride a scope_exit that a pool-thread frame
        // teardown could run (the documented ~TerminalPage destructor-cascade crash class).
        auto strongThis{ get_strong() };
        try
        {
            co_await _SubmitPromptWithDraftSwapImpl(submission);
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_SubmitPromptWithDraftSwap");
        }
    }

    // One VERIFIED read of a session's input box. The live buffer read is authoritative, but the
    // detector can miss a single mid-repaint frame (Claude's Ink TUI redraws constantly — the same
    // reason _ScanPendingInput debounces its CLEAR over two ticks), so an empty result is re-read
    // once before it is believed. `remembered` (the observer's SessionInfo::pendingInput) is the
    // payload FALLBACK for a read that cannot see the box at all, per PickCurrentPromptText (§8).
    // NOT a coroutine on purpose: the caller controls the pacing between reads.
    std::wstring TerminalPage::_ReadDraftForSwap(const std::wstring& sessionId, const std::wstring& remembered)
    {
        const auto live = _ReadLiveDraftForSession(sessionId);
        return ::Agentmaster::PickCurrentPromptText(live, remembered).text;
    }

    // Release the read-only window (ONLY when we were the ones who took it — a user who had toggled
    // read-only themselves keeps it) and drop the in-flight latch. Called on EVERY exit path, never
    // from a destructor or a scope_exit, so it always runs on the UI thread. Idempotent.
    void TerminalPage::_EndDraftSwap(const std::wstring& sessionId, bool restoreInteractive)
    {
        const auto it = _draftSwapsInFlight.find(sessionId);
        const bool wasAlreadyReadOnly = it != _draftSwapsInFlight.end() ? it->second : true;
        _draftSwapsInFlight.erase(sessionId);
        if (!restoreInteractive || wasAlreadyReadOnly)
        {
            return;
        }
        try
        {
            if (const auto control = _ControlForSession(sessionId))
            {
                control.SetReadOnly(false);
            }
        }
        catch (...)
        {
            // Rule #18: the recovery (leave it as-is) is unchanged, but a control that throws while
            // being handed back to the user is exactly the kind of thing that must not vanish — the
            // symptom would be a permanently un-typeable tab with no explanation anywhere.
            ::Agentmaster::AgentLogCaughtException(L"_EndDraftSwap unlock");
        }
    }

    // Put `draft` back in the box and VERIFY it against that ground truth, returning what the box
    // finally reads. This is the one place the restore is decided, so the abort path and the normal
    // path cannot drift.
    //
    // The TUI's OWN channel is tried first, because it is the only one that returns Claude's internal
    // state rather than re-typed characters — crucially, a draft holding a "[Pasted text #N +M lines]"
    // placeholder still refers to the real paste-cache content afterwards. Which channel that is
    // depends on how the box was emptied, which is what `viaStash` carries:
    //
    //   viaStash == true   -> Ctrl+S again. The stash is a TOGGLE over one slot: pressed on an EMPTY
    //                         box it restores. That empty-box precondition is not an optimization but
    //                         a correctness gate — pressing it on a box with text would STASH that
    //                         text instead, so the box is re-read and the press is skipped unless it
    //                         is verified empty.
    //   viaStash == false  -> Ctrl+Y, yanking the kill-ring back.
    //
    // Either way the result is COMPARED against what we read before clearing, because neither channel
    // is guaranteed: a multi-press or mixed clear, or a submit that flushed the ring, can hand back
    // the wrong text. On a mismatch the box is emptied again and the draft is re-pasted verbatim
    // (BuildPromptFill — the /handover-standby channel: a bracketed paste with NO submit CR, so a
    // multi-line draft lands as one multi-line draft and nothing runs).
    //
    // `allowPaste` is false when the draft contains a paste PLACEHOLDER: re-typing
    // "[Pasted text #1 +50 lines]" would put that label in the box as literal text and silently lose
    // the content behind it — worse than leaving the box empty with the draft preserved in memory
    // (and logged).
    winrt::Windows::Foundation::IAsyncOperation<winrt::hstring> TerminalPage::_RestoreDraftAfterSwap(std::wstring sessionId, std::wstring draft, bool allowPaste, bool viaStash)
    {
        auto strongThis{ get_strong() };
        co_await wil::resume_foreground(Dispatcher());
        if (!_sessionRegistry)
        {
            co_return winrt::hstring{};
        }
        const auto wanted = DraftSwapCompareKey(draft); // §15: invisible-insensitive — the paste fallback below lands SANITIZED
        const auto sid8 = ::Agentmaster::ShortId(sessionId);
        bool stashPressedHere = false; // R6d: the disposition ledger — was the slot consumed by THIS restore?

        // A small verified read loop: poll until the box settles or the budget runs out.
        // Agentmaster (DELIVERY.md §11 / R6a — PROGRESS EXTENDS): the fixed 1.2s budget was measured
        // too short for a large stash pop's repaint (~2.4K drafts), which turned three SLOW SUCCESSES
        // into recorded failures — and every "failed" restore left the slot state unknowable, the
        // fuel of the §11 delayed detonation. While the box is still CHANGING between polls the
        // deadline extends (the clear ladder's change-detection idiom), hard-capped.
        const auto settle = [&](auto&& predicate) -> winrt::Windows::Foundation::IAsyncOperation<winrt::hstring> {
            std::wstring seen;
            std::wstring lastSeen;
            const int64_t start = TtNowMs();
            int64_t deadline = start + kDraftSwapRestoreBudgetMs;
            while (TtNowMs() < deadline)
            {
                co_await winrt::resume_after(std::chrono::milliseconds(kDraftSwapPollMs));
                co_await wil::resume_foreground(Dispatcher());
                if (!_sessionRegistry)
                {
                    co_return winrt::hstring{};
                }
                seen = _ReadLiveDraftForSession(sessionId);
                if (predicate(seen))
                {
                    break;
                }
                if (seen != lastSeen)
                {
                    lastSeen = seen; // the box is still repainting toward something — extend, capped
                    const int64_t extended = TtNowMs() + kDraftSwapRestoreBudgetMs;
                    const int64_t hardCap = start + kDraftSwapRestoreHardCapMs;
                    deadline = extended < hardCap ? extended : hardCap;
                }
            }
            co_return winrt::hstring{ seen };
        };

        // 1. ask the TUI for it back. The stash press is GATED on the box being verified empty (see
        //    the header comment: on a non-empty box that same key stashes instead of restoring, which
        //    would hide the text rather than return it).
        std::wstring box = _ReadLiveDraftForSession(sessionId);
        // Agentmaster (DELIVERY.md RC4): VERIFY-FIRST — the TUI may have restored the draft ITSELF
        // (a stash pops back at turn end on some builds; the 07:26:59 incident's box re-population).
        // If the box already reads the draft, any press could only disturb it — a stash press on a
        // non-empty box STASHES it away again, a yank would append — so: already there ⇒ done.
        if (DraftSwapCompareKey(box) == wanted)
        {
            co_return winrt::hstring{ box };
        }
        if (viaStash)
        {
            if (box.empty())
            {
                _sessionRegistry->Inject(sessionId, ::Agentmaster::BuildInputStash());
                stashPressedHere = true;
            }
        }
        else
        {
            _sessionRegistry->Inject(sessionId, ::Agentmaster::BuildInputYank());
        }
        const auto afterUndo = co_await settle([&](const std::wstring& s) { return DraftSwapCompareKey(s) == wanted; });
        box.assign(afterUndo.c_str(), afterUndo.size());
        if (DraftSwapCompareKey(box) == wanted)
        {
            co_return winrt::hstring{ box }; // exact — the user's own bytes, TUI-round-tripped
        }

        // 2. it came back empty, partial, or wrong. Clear whatever it left before re-pasting, so the
        //    fallback can never CONCATENATE onto a bad restore. Ctrl+U (not Ctrl+S) even in the stash
        //    case: a stash press here would put this leftover into the slot, and the slot is the one
        //    place the user's original may still be sitting.
        if (!box.empty())
        {
            _sessionRegistry->Inject(sessionId, ::Agentmaster::BuildInputKill());
            const auto afterKill = co_await settle([](const std::wstring& s) { return s.empty(); });
            box.assign(afterKill.c_str(), afterKill.size());
        }
        // Agentmaster (DELIVERY.md §11 / R6b — never end a swap with the slot believed-LOADED): a
        // stash-cleared draft whose restore reached here WITHOUT ever pressing the stash (the box
        // held junk at entry, killed above) still has the user's draft sitting in the slot — and a
        // loaded slot is a delayed detonation: claude AUTO-POPS it at a later submit, straight into
        // a future delivery's read→write window (the §11 mechanism). One un-stash press on the
        // now-VERIFIED-EMPTY box converts the landmine into a visible draft: whatever pops stays in
        // the box, is recorded by the caller, and the next swap handles it in the open. A no-op when
        // the slot was empty.
        if (viaStash && !stashPressedHere && box.empty())
        {
            _sessionRegistry->Inject(sessionId, ::Agentmaster::BuildInputStash());
            stashPressedHere = true;
            const auto popped = co_await settle([&](const std::wstring& s) { return !s.empty(); });
            box.assign(popped.c_str(), popped.size());
            if (DraftSwapCompareKey(box) == wanted)
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[draft-swap] " + sid8 + L" restore: the un-stash rung recovered the draft (slot=consumed)\n");
                co_return winrt::hstring{ box }; // the slot held the draft after all — recovered late
            }
            if (!box.empty())
            {
                // Something ELSE popped (an older stash). Leave it VISIBLE — the caller records it,
                // the pending scan tracks it, and no future submit can detonate it invisibly.
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[draft-swap] " + sid8 + L" restore: the un-stash rung popped DIFFERENT content (chars=" + std::to_wstring(box.size()) + L") - left visible in the box (slot=consumed), the draft stays in memory\n");
                co_return winrt::hstring{ box };
            }
        }
        if (!allowPaste || !box.empty())
        {
            // Either re-typing would corrupt a paste placeholder, or we could not get the box back to
            // a known state. Stop touching it and report what is actually there; the caller keeps the
            // draft in memory (and the kill-ring still holds it for a manual Ctrl+Y).
            ::Agentmaster::AppendStateLog(L"hooks.log",
                                          L"[draft-swap] " + sid8 + L" restore gave up (box chars=" + std::to_wstring(box.size()) +
                                              L", slot=" + (viaStash ? (stashPressedHere ? L"consumed" : L"maybe-loaded") : L"n/a") + L")\n");
            co_return winrt::hstring{ box };
        }
        _sessionRegistry->Inject(sessionId, ::Agentmaster::BuildPromptFill(draft)); // §15: lands sanitized — `wanted` is the invisible-insensitive key, so it still verifies
        // PENDING_INPUT.md §2c: this re-paste of the user's (placeholder-free) draft is itself a paste — a
        // long one comes back COLLAPSED into "[Pasted text #1 +M lines]", so journal it to keep it resolvable.
        _sessionRegistry->NotePastedText(sessionId, draft);
        const auto afterPaste = co_await settle([&](const std::wstring& s) { return DraftSwapCompareKey(s) == wanted; });
        co_return afterPaste;
    }

    // Agentmaster (DELIVERY.md §11 / DELIVERY_PLAN.md R4 — the VERIFIED SEND core): the closed-loop
    // replacement for the blind paste+CR. FILL (bracketed paste, NO CR) → settle → READ THE BOX BACK
    // (the deep probe — a filled prompt can render taller than the scan window) → commit the lone CR
    // only on a read that verifies as exactly-the-prompt (whitespace-tolerant) or its collapsed
    // placeholder render (claude re-collapses a big pasted fill — the handover paste tier). DELIVERY.md
    // §20 adds three things around that loop: each fill is journaled first (NotePastedText, so a
    // placeholder of it left in the box still expands to the real text), a box still EMPTY when a
    // settle ends gets the late-draw grace before it counts as eaten, and a collapsed commit records the
    // placeholder it verified (MarkPromptInjected's committedRender) — the form in which the Enter
    // rescue and the swap's submit wait recognize the prompt in the box afterwards. Recovery
    // per verdict:
    //   Eaten    → (after the late-draw grace) re-fill (≤ kSendVerifyMaxFills), then give up (strike).
    //   Partial  → OUR text, incomplete: discard it (the mail-clear's End+Ctrl+U ladder — a true,
    //              mid-turn-safe discard; nothing foreign is at risk) and re-fill (counts as a fill).
    //   Foreign  → the merge, caught BEFORE the commit: undo our insertion in verified backspace
    //              batches (budget == the grapheme-cluster count of the body we actually pasted
    //              EXACTLY — backspaces delete editor characters, which claude segments by grapheme,
    //              soft wrap is render-only, and over-deletion would eat the foreign text, which is
    //              the user's until proven otherwise; DELIVERY.md §15), record what remains as
    //              pendingInput (the dots + memory now show what the reads had missed), strike.
    //   NoBox/MenuOpen/Unknown post-fill → cannot verify: no CR, no blind undo (an unreadable box
    //              must not be blind-backspaced), record the box state, strike.
    // A STRIKE rolls the prompt back (caller-side) — but the SECOND strike for one prompt marks it
    // Failed instead (return 2): a rollback would re-fire the same doomed verify at advance cadence
    // forever, the RC2 mark/decline/rollback livelock in a new coat. §12: the terminal strike no
    // longer flips the autorunner mode to Off — the Failed prompt is the bounded resolution and the
    // MODE stays the user's (the walls that could burn a whole queue are held upstream by the
    // strike-free pre-flight decline + the recorded box state).
    // `gateTag` is THIS delivery attempt's gate claim (DeliveryGateTagFor over the nonce-stamped
    // submission): it is REVALIDATED at each fill and immediately before the irreversible CR, so a
    // delivery that lost its claim (expired + reclaimed by a newer attempt while this one starved
    // in a backlogged dispatcher) ABORTS instead of typing into a box another carrier now owns.
    // Returns 1 == delivered (CR fired), 0 == not delivered (caller rolls back), 2 == not delivered
    // AND terminally Failed here (caller must NOT roll back), 3 == aborted stale — the gate claim
    // was lost mid-flight (caller must NOT roll back either: the prompt now belongs to whichever
    // newer attempt took the claim, or to the reclaim verdict that lapsed it). Caller holds the box
    // (read-only lock + _draftSwapsInFlight) and has cleared/verified it empty-ish; UI thread.
    winrt::Windows::Foundation::IAsyncOperation<int32_t> TerminalPage::_InjectPromptVerified(std::wstring sessionId, std::wstring sid8, std::wstring promptId, std::wstring text, std::wstring gateTag)
    {
        auto strongThis{ get_strong() };
        co_await wil::resume_foreground(Dispatcher());
        if (!_sessionRegistry)
        {
            co_return 0;
        }
        constexpr auto stNoBox = static_cast<int32_t>(::Agentmaster::InputBoxState::NoBox);
        constexpr auto stEmpty = static_cast<int32_t>(::Agentmaster::InputBoxState::Empty);
        constexpr auto stMenu = static_cast<int32_t>(::Agentmaster::InputBoxState::MenuOpen);
        constexpr auto stUnknown = static_cast<int32_t>(::Agentmaster::InputBoxState::Unknown);

        // The strike ledger: an unverifiable delivery rolls back ONCE; the second one for the same
        // prompt resolves terminally (Failed, the lost-send idiom) so the advance can never livelock
        // re-trying a delivery that provably cannot verify. §12: the terminal strike keeps the
        // autorunner MODE — Failed already stops THIS prompt from re-firing, the queue proceeds
        // (bounded: ≤ kSendVerifyStrikeLimit deliveries per prompt), and a persistent wall is held
        // upstream by the strike-free pre-flight decline + recorded box state. Only a detected
        // POST-COMMIT merge (an actually-mangled message on the transcript — the R7 classifier) and
        // the give-up ladder still pause; a REFUSED merge is the protection working, not a fault to
        // punish the user's mode for.
        const auto strike = [&](const std::wstring& why) -> int32_t {
            const int32_t strikes = ++_sendVerifyStrikes[promptId];
            if (strikes < kSendVerifyStrikeLimit)
            {
                ::Agentmaster::AppendStateLog(L"hooks.log",
                                              L"[send-verify] " + sid8 + L" prompt " + ::Agentmaster::ShortId(promptId) + L" NOT delivered: " + why +
                                                  L" (strike " + std::to_wstring(strikes) + L"/" + std::to_wstring(kSendVerifyStrikeLimit) + L" - prompt rolls back to Pending)\n");
                return 0;
            }
            _sendVerifyStrikes.erase(promptId);
            _sessionRegistry->Update(sessionId, [&](::Agentmaster::SessionInfo& ss) {
                for (auto& p : ss.queue)
                {
                    if (p.id == promptId && p.status == ::Agentmaster::PromptStatus::Sent && !p.echoed)
                    {
                        p.status = ::Agentmaster::PromptStatus::Failed;
                        break;
                    }
                }
            });
            const std::wstring line = L"[send-verify] " + sid8 + L" prompt " + ::Agentmaster::ShortId(promptId) +
                                      L" FAILED after " + std::to_wstring(kSendVerifyStrikeLimit) + L" unverifiable deliveries (" + why +
                                      L") - not resent; the autorunner keeps its mode and continues with the next prompt\n";
            ::Agentmaster::AppendStateLog(L"hooks.log", line);
            ::Agentmaster::AppendStateLog(L"autorunner.log", line);
            return 2;
        };

        int32_t fills = 0;
        while (fills < kSendVerifyMaxFills)
        {
            // §12: re-assert THIS attempt's gate claim before typing anything (and refresh its
            // expiry anchor — a slow verify must never expire out from under itself). A lost claim
            // means a newer attempt (or the reclaim verdict) owns this prompt now: abort, type
            // nothing, and do not touch the queue.
            if (!_sessionRegistry->RevalidateDeliveryGate(sessionId, gateTag))
            {
                ::Agentmaster::AppendStateLog(L"hooks.log",
                                              L"[send-verify] " + sid8 + L" prompt " + ::Agentmaster::ShortId(promptId) +
                                                  L" stale delivery aborted before fill " + std::to_wstring(fills + 1) +
                                                  L" (the gate claim was lost - a newer attempt owns this prompt)\n");
                co_return 3;
            }
            // DELIVERY.md §20 (the paste journal, PENDING_INPUT.md §2c): this fill is a paste like any other, and a long
            // one shows in the box only as claude's "[Pasted text #N ...]". Journaled BEFORE the write — while its
            // content still exists outside claude — so a placeholder of it that stays in the box (an Enter claude ate, a
            // refused or aborted delivery) expands to the real text in Copy Current Prompt, the stored draft and a
            // fork's carry. A re-fill of the same text only refreshes the entry; the echo consume forgets it once the
            // prompt became a message (SessionRegistry::ForgetPastedText); a text claude shows inline is never recorded.
            try
            {
                _sessionRegistry->NotePastedText(sessionId, ::Agentmaster::PromptFillBody(text));
            }
            catch (...)
            {
                // Rule #18. Recovery: the fill goes un-journaled (a placeholder of it that stays in the box then reads
                // "unresolved", as before §20) — never let the journal cost the delivery, which must still reach the
                // box and, on every exit, hand it back unlocked.
                ::Agentmaster::AgentLogCaughtException(L"_InjectPromptVerified journal");
            }
            if (!_sessionRegistry->Inject(sessionId, ::Agentmaster::BuildPromptFill(text)))
            {
                co_return 0; // injector vanished — nothing typed; the caller rolls back
            }
            ++fills;

            // Settle: poll the deep probe until the box verifies, progress-extending while it is
            // still changing (a large paste renders over several frames), hard-capped.
            int64_t settleStart = TtNowMs(); // §20: re-anchored once, by the late-draw grace below
            int64_t deadline = settleStart + kSendVerifySettleMs;
            int32_t boxState = stUnknown;
            std::wstring box;
            std::wstring lastSeen;
            auto verdict = ::Agentmaster::FillVerify::Eaten;
            bool lateDrawGraceUsed = false; // §20: at most one grace per fill
            for (;;)
            {
                while (TtNowMs() < deadline)
                {
                    co_await winrt::resume_after(std::chrono::milliseconds(kDraftSwapPollMs));
                    co_await wil::resume_foreground(Dispatcher());
                    if (!_sessionRegistry)
                    {
                        co_return 0;
                    }
                    std::tie(boxState, box) = _ReadInputBoxProbeForSession(sessionId, kSendVerifyProbeRows);
                    if (boxState == stEmpty || boxState == static_cast<int32_t>(::Agentmaster::InputBoxState::Draft))
                    {
                        verdict = ::Agentmaster::VerifyFillAgainstPrompt(box, text);
                        if (verdict == ::Agentmaster::FillVerify::Verified || verdict == ::Agentmaster::FillVerify::VerifiedCollapsed)
                        {
                            break;
                        }
                    }
                    if (box != lastSeen)
                    {
                        lastSeen = box; // progress — extend, capped
                        const int64_t extended = TtNowMs() + kSendVerifySettleMs;
                        const int64_t hardCap = settleStart + kSendVerifySettleHardCapMs;
                        deadline = extended < hardCap ? extended : hardCap;
                    }
                }
                // DELIVERY.md §20 — the LATE-DRAW GRACE (kSendVerifyLateDrawGraceMs): a box still EMPTY when the settle
                // ends is not yet proof that claude ate the paste — a busy claude draws it later, and typing it again
                // then puts it in the box twice. So the settle runs once more from a fresh anchor before the fill is
                // judged eaten. Only an EMPTY readable box earns it: a partial or foreign read is already evidence, and
                // an unreadable box (NoBox / a menu / gone) is a strike below either way.
                if (!lateDrawGraceUsed &&
                    (boxState == stEmpty || boxState == static_cast<int32_t>(::Agentmaster::InputBoxState::Draft)) &&
                    ::Agentmaster::VerifyFillAgainstPrompt(box, text) == ::Agentmaster::FillVerify::Eaten)
                {
                    lateDrawGraceUsed = true;
                    settleStart = TtNowMs();
                    deadline = settleStart + kSendVerifyLateDrawGraceMs;
                    continue;
                }
                break;
            }

            // ---- the COMMIT, or the recovery ----
            if (boxState == stEmpty || boxState == static_cast<int32_t>(::Agentmaster::InputBoxState::Draft))
            {
                verdict = ::Agentmaster::VerifyFillAgainstPrompt(box, text);
            }
            else
            {
                // Unreadable after our own fill (NoBox: the render outgrew even the deep window, or
                // drifted; MenuOpen: a menu popped mid-fill; Unknown: the control tore down). No CR
                // — a blind commit is the §11 bug — and no blind undo either (backspacing a box we
                // cannot read could eat anything). Record the state so the advance holds.
                if (boxState == stNoBox || boxState == stMenu)
                {
                    _sessionRegistry->SetPendingBoxState(sessionId, static_cast<::Agentmaster::InputBoxState>(boxState));
                }
                co_return strike(boxState == stMenu ? L"a menu opened over the input box after the fill" :
                                                      L"the input box was unreadable after the fill");
            }
            if (lateDrawGraceUsed && verdict != ::Agentmaster::FillVerify::Eaten)
            {
                // §20: the forensic line for the case the grace exists for — without it a slow draw that the grace
                // saved would be indistinguishable in hooks.log from an ordinary first-read verify. (Here the box was
                // readable: the unreadable case left above as a strike.)
                ::Agentmaster::AppendStateLog(L"hooks.log",
                                              L"[send-verify] " + sid8 + L" fill " + std::to_wstring(fills) + L"/" + std::to_wstring(kSendVerifyMaxFills) +
                                                  L" drew late (the box was still empty when the settle ended; it showed during the " +
                                                  std::to_wstring(kSendVerifyLateDrawGraceMs / 1000) + L" s late-draw grace) - judged as drawn, not typed again\n");
            }

            if (verdict == ::Agentmaster::FillVerify::Verified || verdict == ::Agentmaster::FillVerify::VerifiedCollapsed)
            {
                // §12: the LAST check before the one irreversible step — the CR commits whatever the
                // box holds, so it must only ever fire while this attempt still owns the box. The
                // settle above co_awaited (a starved dispatcher can stall there arbitrarily long), so
                // the claim is re-asserted at the commit itself, not just at the fill.
                if (!_sessionRegistry->RevalidateDeliveryGate(sessionId, gateTag))
                {
                    ::Agentmaster::AppendStateLog(L"hooks.log",
                                                  L"[send-verify] " + sid8 + L" prompt " + ::Agentmaster::ShortId(promptId) +
                                                      L" stale delivery aborted at the CR commit (the gate claim was lost; the verified fill stays visible as a draft)\n");
                    co_return 3;
                }
                if (!_sessionRegistry->Inject(sessionId, std::wstring(1, L'\r')))
                {
                    co_return 0; // injector vanished between fill and CR — the fill stays visible as a draft; caller rolls back
                }
                _sendVerifyStrikes.erase(promptId);
                // §12: injection evidence for the lost-send verdict. §20: plus, for a collapsed fill, the placeholder
                // the read-back verified — the one form in which this prompt can be recognized in the box from now on
                // (the Enter rescue, the draft swap's submit wait). An exact commit records "" (its text identifies it).
                const bool collapsed = verdict == ::Agentmaster::FillVerify::VerifiedCollapsed;
                _sessionRegistry->MarkPromptInjected(sessionId, promptId, collapsed ? box : std::wstring{});
                std::wstring renderNote; // §20: which placeholder it committed as — the forensic link to later [enter-retry] lines
                if (collapsed)
                {
                    renderNote = box.substr(0, 64);
                    for (auto& ch : renderNote)
                    {
                        if (ch == L'\n' || ch == L'\r' || ch == L'\t')
                        {
                            ch = L' '; // one log line, whatever a soft wrap put into the read
                        }
                    }
                    renderNote = L", as=\"" + renderNote + L"\"";
                }
                ::Agentmaster::AppendStateLog(L"hooks.log",
                                              L"[delivered] " + sid8 + L" prompt " + ::Agentmaster::ShortId(promptId) +
                                                  L" (chars=" + std::to_wstring(text.size()) +
                                                  L", verified=" + (verdict == ::Agentmaster::FillVerify::Verified ? L"exact" : L"collapsed") + renderNote +
                                                  (fills > 1 ? L", fills=" + std::to_wstring(fills) : L"") + DeliverySanitizeNote(text) + L")\n");
                co_return 1;
            }

            if (verdict == ::Agentmaster::FillVerify::Eaten)
            {
                // Verified-empty past the settle AND the late-draw grace (§20): the TUI ate the paste
                // pre-raw-mode (the standby lane's measured race). Nothing of ours is in the box — safe
                // to re-fill.
                ::Agentmaster::AppendStateLog(L"hooks.log",
                                              L"[send-verify] " + sid8 + L" fill " + std::to_wstring(fills) + L"/" + std::to_wstring(kSendVerifyMaxFills) +
                                                  L" was eaten (box verified empty, through the " + std::to_wstring(kSendVerifyLateDrawGraceMs / 1000) +
                                                  L" s late-draw grace too) - " + (fills < kSendVerifyMaxFills ? L"re-filling" : L"giving up") + L"\n");
                continue;
            }

            if (verdict == ::Agentmaster::FillVerify::Partial)
            {
                // OUR text, incomplete (the paste's tail was eaten / never finished rendering).
                // Discard it with the true-discard ladder (End+Ctrl+U — never the stash: this text
                // must NOT come back) and re-fill; the attempt is spent either way.
                ::Agentmaster::DraftDiscardProgress spent;
                std::wstring cur = box;
                // §9: track the box's visual row span so End+Ctrl+U collapses any leftover blank "" rows
                // (newlines) before the re-fill — a partial paste's tail can leave empty rows the trimmed
                // text read hides, and re-filling into them would re-introduce leading blank lines.
                int32_t rows = _ReadInputBoxBodyRowsForSession(sessionId);
                const int64_t discardDeadline = TtNowMs() + kDraftDiscardBudgetMs;
                while (TtNowMs() < discardDeadline)
                {
                    const auto plan = ::Agentmaster::DecideDraftDiscard(cur, spent, rows > 1);
                    if (plan.action == ::Agentmaster::DraftDiscardAction::Done || plan.action == ::Agentmaster::DraftDiscardAction::GiveUp)
                    {
                        break;
                    }
                    if (plan.action == ::Agentmaster::DraftDiscardAction::EndKill)
                    {
                        _sessionRegistry->Inject(sessionId, ::Agentmaster::BuildInputEnd() + ::Agentmaster::BuildInputKill());
                        ++spent.killRounds;
                    }
                    else
                    {
                        _sessionRegistry->Inject(sessionId, ::Agentmaster::BuildInputEnd() + ::Agentmaster::BuildBackspaces(plan.backspaces));
                        ++spent.backspaceRounds;
                    }
                    const std::wstring before = cur;
                    const int32_t rowsBefore = rows;
                    for (int64_t settled = 0; settled <= kDraftSwapActionSettleMs; settled += kDraftSwapPollMs)
                    {
                        co_await winrt::resume_after(std::chrono::milliseconds(kDraftSwapPollMs));
                        co_await wil::resume_foreground(Dispatcher());
                        if (!_sessionRegistry)
                        {
                            co_return 0;
                        }
                        cur = _ReadInputBoxProbeForSession(sessionId, kSendVerifyProbeRows).second;
                        rows = _ReadInputBoxBodyRowsForSession(sessionId);
                        if (cur != before || rows != rowsBefore)
                        {
                            break;
                        }
                    }
                    // §9: a collapsed blank "" row leaves the probe TEXT unchanged, so a row-span drop is
                    // progress too — else the round reads as a stall and hands over to backspaces early.
                    if (cur == before && rows == rowsBefore)
                    {
                        (plan.action == ::Agentmaster::DraftDiscardAction::EndKill ? spent.killStalls : spent.backspaceStalls) += 1;
                    }
                    else
                    {
                        (plan.action == ::Agentmaster::DraftDiscardAction::EndKill ? spent.killStalls : spent.backspaceStalls) = 0;
                    }
                }
                if (!cur.empty())
                {
                    co_return strike(L"a partial fill would not clear for the re-fill");
                }
                ::Agentmaster::AppendStateLog(L"hooks.log",
                                              L"[send-verify] " + sid8 + L" fill " + std::to_wstring(fills) + L"/" + std::to_wstring(kSendVerifyMaxFills) +
                                                  L" landed PARTIAL - discarded, " + (fills < kSendVerifyMaxFills ? L"re-filling" : L"giving up") + L"\n");
                continue;
            }

            // ---- Foreign: the merge, caught pre-commit ----
            {
                std::wstring head = box.substr(0, 48);
                for (auto& ch : head)
                {
                    if (ch == L'\n' || ch == L'\r' || ch == L'\t')
                    {
                        ch = L' ';
                    }
                }
                ::Agentmaster::AppendStateLog(L"hooks.log",
                                              L"[send-verify] " + sid8 + L" FOREIGN read-back after the fill (box chars=" + std::to_wstring(box.size()) +
                                                  L" head=\"" + head + L"\") - the merge this would have submitted is refused; undoing our insertion\n");
                // Undo our insertion in verified batches. Budget == the number of editor characters we
                // TYPED, exactly: a backspace deletes one editor character (soft wrap is render-only),
                // so pressing more could only eat the foreign text. DELIVERY.md §15 made "what we typed"
                // precise twice over: it is PromptFillBody(text) — the SANITIZED body BuildPromptFill
                // actually pasted, never longer than the queued text — and claude's editor steps and
                // deletes by GRAPHEME CLUSTER over its NFC text (Intl.Segmenter in its MeasuredText), so
                // one Backspace removes a whole Hebrew letter with its niqqud, an emoji ZWJ family, a
                // surrogate pair. The historical UTF-16-unit count over-budgeted every such cluster —
                // the over-deletion this budget exists to prevent. (PromptFillBody is already NFC — the
                // sanitize normalizes first — and a cluster count is invariant under the editor's own
                // re-normalization, so the two agree on what "one character" is.)
                size_t budget = ::Agentmaster::CountGraphemeClusters(::Agentmaster::PromptFillBody(text));
                int32_t stalls = 0;
                std::wstring cur = box;
                const int64_t undoDeadline = TtNowMs() + kSendUndoBudgetMs;
                while (budget > 0 && stalls < 2 && TtNowMs() < undoDeadline)
                {
                    const auto plan = ::Agentmaster::DecideSendUndo(cur, text);
                    if (plan.action != ::Agentmaster::SendUndoAction::Press || plan.presses == 0)
                    {
                        break; // Done (our tail is gone) or Stop (ambiguous — never press further)
                    }
                    size_t press = plan.presses < budget ? plan.presses : budget;
                    if (press > 512)
                    {
                        press = 512; // batch: re-verify between chunks
                    }
                    _sessionRegistry->Inject(sessionId, ::Agentmaster::BuildBackspaces(press));
                    budget -= press;
                    const std::wstring before = cur;
                    for (int64_t settled = 0; settled <= kDraftSwapActionSettleMs; settled += kDraftSwapPollMs)
                    {
                        co_await winrt::resume_after(std::chrono::milliseconds(kDraftSwapPollMs));
                        co_await wil::resume_foreground(Dispatcher());
                        if (!_sessionRegistry)
                        {
                            co_return 0;
                        }
                        cur = _ReadInputBoxProbeForSession(sessionId, kSendVerifyProbeRows).second;
                        if (cur != before)
                        {
                            break;
                        }
                    }
                    stalls = (cur == before) ? stalls + 1 : 0;
                }
                // Record what the box actually holds now — the content every read had missed. The
                // dots/memory go honest, the next swap's clear handles it, and the pending scan
                // keeps it fresh from here.
                if (!cur.empty())
                {
                    _sessionRegistry->SetPendingInput(sessionId, cur);
                }
                // §20: with our insertion undone, the journal entry this fill wrote backs nothing in the box any more —
                // unless the undo stopped with our text or placeholder still at the box's end (DecideSendUndo would
                // press again: the budget, a stall or the deadline ended it), where the entry stays to back exactly
                // that leftover. A retry of the prompt journals its own fill again.
                if (::Agentmaster::DecideSendUndo(cur, text).action != ::Agentmaster::SendUndoAction::Press)
                {
                    try
                    {
                        _sessionRegistry->ForgetPastedText(sessionId, ::Agentmaster::PromptFillBody(text));
                    }
                    catch (...)
                    {
                        // Rule #18. Recovery: the entry stays until the box's next confirmed clear prunes the
                        // journal (the pre-§20 lifetime); the strike below must still resolve the delivery.
                        ::Agentmaster::AgentLogCaughtException(L"_InjectPromptVerified journal forget");
                    }
                }
                co_return strike(L"foreign content in the box (merge refused, our insertion undone)");
            }
        }
        co_return strike(L"the fill never appeared in the box (eaten x" + std::to_wstring(kSendVerifyMaxFills) + L")");
    }

    winrt::Windows::Foundation::IAsyncAction TerminalPage::_SubmitPromptWithDraftSwapImpl(::Agentmaster::PromptSubmission submission)
    {
        auto strongThis{ get_strong() };
        co_await wil::resume_foreground(Dispatcher());

        const auto& id = submission.sessionId;
        const auto sid8 = ::Agentmaster::ShortId(id);
        if (!_sessionRegistry)
        {
            co_return; // registry gone == process teardown; the gate it owned is gone with it
        }
        // Agentmaster (DELIVERY.md): the registry opened this session's delivery gate when it
        // ACCEPTED this submission; WE own closing it — on EVERY exit, which is what un-holds the
        // scheduler's advance (the close notifies) and re-admits the Enter-retry watch. A scope
        // guard is legal here, unlike the read-only release: CloseDeliveryGate is registry-only
        // work (thread-safe, no UI affinity), so running it on whatever thread unwinds this frame
        // is safe — the UI-affine unlock stays an explicit call on every path (_EndDraftSwap). A
        // close after an expiry-reclaim / an Upsert re-key is an owner-mismatch no-op in the
        // registry, so this guard can never clear a younger delivery's claim.
        auto gateCloser = wil::scope_exit([gateRegistry = _sessionRegistry, gateId = submission.sessionId, gateTag = ::Agentmaster::DeliveryGateTagFor(submission)]() noexcept {
            try
            {
                gateRegistry->CloseDeliveryGate(gateId, gateTag);
            }
            catch (...)
            {
                // Rule #18 — and a noexcept-destructor context: a throw escaping here would be
                // std::terminate, so the containment is load-bearing, not just forensics.
                ::Agentmaster::AgentLogCaughtException(L"_SubmitPromptWithDraftSwap gate close");
            }
        });

        // ---- the fast paths: no swap needed, inject exactly as before ----
        const auto plainSend = [&]() -> bool {
            const bool ok = _sessionRegistry->Inject(id, ::Agentmaster::BuildPromptSubmission(submission.text));
            if (ok)
            {
                // DELIVERY.md RC5: [send] in autorunner.log is "accepted for delivery"; THIS is the
                // injection actually reaching the ConPTY — the line that separates "8 sends logged,
                // 0 delivered" from reality.
                _sessionRegistry->MarkPromptInjected(id, submission.promptId); // §12: injection evidence
                ::Agentmaster::AppendStateLog(L"hooks.log",
                                              L"[delivered] " + sid8 + L" prompt " + ::Agentmaster::ShortId(submission.promptId) +
                                                  L" (chars=" + std::to_wstring(submission.text.size()) + DeliverySanitizeNote(submission.text) + L")\n");
            }
            return ok;
        };

        // ---- STALE-DELIVERY GUARD (DELIVERY.md §12) ----
        // The resume_foreground above is the delivery's FIRST dispatcher hop, and it can starve for
        // MINUTES on a backlogged UI thread (measured 83s during a 51-tab window restore). By the
        // time this body runs, the world may have moved on: the gate expired and the reclaim verdict
        // rolled the prompt back to Pending (a fresh attempt may already carry it — with its OWN
        // nonce tag), or a verdict resolved it otherwise. Typing now would deliver a prompt the
        // system no longer accounts as in-flight — the recorded incident's duplicate "Typed" row.
        // So: the prompt must still be Sent, and THIS attempt's gate claim must still stand
        // (RevalidateDeliveryGate re-stamps an expired-but-unreclaimed claim — the holder was alive
        // all along, merely starved). Either failing aborts WITHOUT a rollback: a no-longer-Sent
        // prompt was resolved by someone with fresher evidence, and a lost claim means a newer
        // attempt owns it.
        const auto gateTag = ::Agentmaster::DeliveryGateTagFor(submission);
        {
            bool stillSent = false;
            if (const auto pre = _sessionRegistry->Get(id))
            {
                for (const auto& p : pre->queue)
                {
                    if (p.id == submission.promptId && p.status == ::Agentmaster::PromptStatus::Sent)
                    {
                        stillSent = true;
                        break;
                    }
                }
            }
            if (!stillSent || !_sessionRegistry->RevalidateDeliveryGate(id, gateTag))
            {
                ::Agentmaster::AppendStateLog(L"hooks.log",
                                              L"[send-verify] " + sid8 + L" prompt " + ::Agentmaster::ShortId(submission.promptId) +
                                                  L" stale delivery aborted at the top guard (" +
                                                  (stillSent ? L"the gate claim was lost to a newer attempt" : L"the prompt is no longer Sent") +
                                                  L") - nothing typed\n");
                co_return; // the gateCloser releases our claim iff we still hold it (owner-matched)
            }
        }
        const auto info = _sessionRegistry->Get(id);
        const auto control = _ControlForSession(id);
        const bool verifyOn = _appSettings.verifySendBeforeSubmit;
        // Agentmaster (the DORMANT-TAB gate, the manual half — DELIVERY.md §17.2): this window hosts the
        // tab, but its connection is NOT STARTED — a window-restored background tab that nobody entered,
        // or a Deactivated ("parked") tab. Its claude does not run, and a write into that connection is
        // dropped without an error. The plain send below would therefore log [delivered] for bytes that
        // went nowhere, leave the prompt Sent, and let the lost-send verdict mark it Failed 15 s later
        // and pause the session's runner. DecideAdvance keeps every AUTOMATIC send away from such a tab;
        // this is the send that does not pass through it: the Manager's Send now.
        // So type nothing and put the prompt back to Pending. It is not lost: in the Auto mode the
        // runner sends it by itself after the tab is entered or activated (and has settled); in the
        // Paused mode it waits in the queue. NotConnected says exactly "the ConPTY child is not
        // launched", whoever owns the tab: an adopted session's control is the user's own running
        // shell, never NotConnected, so no `external` carve-out is needed here.
        // (A control that is GONE — `!control` — keeps the historical injection below: there the
        // injector may still reach a live connection.)
        if (info && control &&
            control.ConnectionState() == TerminalConnection::ConnectionState::NotConnected)
        {
            _sessionRegistry->RollbackPromptToPending(id, submission.promptId, submission.refundAutoSend);
            ::Agentmaster::AppendStateLog(L"hooks.log",
                                          L"[send-verify] " + sid8 + L" prompt " + ::Agentmaster::ShortId(submission.promptId) +
                                              L" NOT sent: the tab is dormant (its claude is not started) - back to Pending; it goes out after the tab is entered or activated\n");
            co_return; // the gateCloser releases the delivery gate; nothing was typed
        }
        if (!info || !control)
        {
            // Session gone, or its control is gone (not hosted here any more) — there is no box to
            // protect OR to verify against, so this is the historical injection verbatim.
            if (!plainSend())
            {
                _sessionRegistry->RollbackPromptToPending(id, submission.promptId, submission.refundAutoSend);
            }
            co_return;
        }
        if (!_appSettings.preserveDraftOnSend && !verifyOn)
        {
            // Both protections off — the historical one-write paste+CR, byte-identical.
            if (!plainSend())
            {
                _sessionRegistry->RollbackPromptToPending(id, submission.promptId, submission.refundAutoSend);
            }
            co_return;
        }
        if (_draftSwapsInFlight.count(id) != 0)
        {
            // A swap is already holding this session's box. Two concurrent sends into one session
            // should not happen (the pickup guard keeps the queue to one prompt per turn), and
            // injecting alongside a swap is precisely the merge we are preventing — so decline and
            // let the prompt re-fire on the next advance.
            _sessionRegistry->RollbackPromptToPending(id, submission.promptId, submission.refundAutoSend);
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[draft-swap] " + sid8 + L" declined: a swap is already in flight (prompt stays Pending)\n");
            co_return;
        }

        // ---- 0. PRE-FLIGHT (DELIVERY_PLAN.md R5) ----
        // One fresh tri-state probe BEFORE anything is typed: a MENU on screen would EAT the paste
        // (the §9 dialog that silently consumed a delivered prompt), and a bare NoBox is exactly
        // where the §11 invisible-content merge lived. A single settle re-read absorbs a mid-repaint
        // frame; a persisting NoBox/MenuOpen DECLINES the delivery — the recorded state makes
        // DecideAdvance hold (no mark/decline livelock), the scan releases the hold the moment a box
        // renders again, and a NoBox that persists with queued work escalates via the scanner
        // (ShouldWarnOnBoxNotVisible - a once-per-episode warning since §12, never a mode change).
        constexpr auto stNoBox = static_cast<int32_t>(::Agentmaster::InputBoxState::NoBox);
        constexpr auto stMenu = static_cast<int32_t>(::Agentmaster::InputBoxState::MenuOpen);
        std::wstring probeText;
        if (verifyOn)
        {
            auto [probeState, probeRead] = _ReadInputBoxProbeForSession(id, kSendVerifyProbeRows);
            if (probeState == stNoBox || probeState == stMenu)
            {
                co_await winrt::resume_after(std::chrono::milliseconds(kDraftSwapActionSettleMs));
                co_await wil::resume_foreground(Dispatcher());
                if (!_sessionRegistry)
                {
                    co_return;
                }
                std::tie(probeState, probeRead) = _ReadInputBoxProbeForSession(id, kSendVerifyProbeRows);
            }
            if (probeState == stNoBox || probeState == stMenu)
            {
                _sessionRegistry->SetPendingBoxState(id, static_cast<::Agentmaster::InputBoxState>(probeState));
                _sessionRegistry->RollbackPromptToPending(id, submission.promptId, submission.refundAutoSend);
                ::Agentmaster::AppendStateLog(L"hooks.log",
                                              L"[send-verify] " + sid8 + L" declined: no parseable input box (" +
                                                  (probeState == stMenu ? L"a menu/dialog is open - a paste would feed the MENU" : L"box not visible") +
                                                  L") - prompt stays Pending, the advance holds until a box renders\n");
                co_return;
            }
            probeText = std::move(probeRead);
        }

        // ---- 1. READ ----
        // With the probe in hand its text IS the live read (fresh + deep); otherwise the classic
        // shallow read. Either way the observer's remembered draft is the payload fallback.
        std::wstring draft = verifyOn ? ::Agentmaster::PickCurrentPromptText(probeText, info->pendingInput).text :
                                        _ReadDraftForSwap(id, info->pendingInput);
        if (draft.empty())
        {
            // The box may simply be repainting. One short re-read before we believe "nothing to
            // protect" — cheap, and the alternative (a missed draft) is the whole bug.
            co_await winrt::resume_after(std::chrono::milliseconds(kDraftSwapPollMs));
            co_await wil::resume_foreground(Dispatcher());
            if (!_sessionRegistry)
            {
                co_return;
            }
            draft = _ReadDraftForSwap(id, info->pendingInput);
        }
        if (draft.empty())
        {
            if (!verifyOn)
            {
                if (!plainSend()) // empty box — a paste cannot merge into anything
                {
                    _sessionRegistry->RollbackPromptToPending(id, submission.promptId, submission.refundAutoSend);
                }
                co_return;
            }
            // VERIFIED fast path (R4): even an empty-box send is closed-loop now — Incident 3's
            // merge went through exactly this branch ("nothing to protect" ⇒ blind paste+CR, while
            // TUI-internal content materialized into the ≤60ms read→write window). LOCK the control
            // so the user's keystrokes can't interleave either (the TUI's own inserts are what the
            // read-back catches), fill → verify → CR, hand the tab back.
            bool fastWasReadOnly = true;
            try
            {
                fastWasReadOnly = control.ReadOnly();
                if (!fastWasReadOnly)
                {
                    control.SetReadOnly(true);
                }
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"_SubmitPromptWithDraftSwap fast-path lock");
                fastWasReadOnly = true; // never hand back a read-only we did not take
            }
            _draftSwapsInFlight[id] = fastWasReadOnly;
            const int32_t delivered = co_await _InjectPromptVerified(id, sid8, submission.promptId, submission.text, gateTag);
            if (!_sessionRegistry)
            {
                _EndDraftSwap(id, true);
                co_return;
            }
            if (delivered == 0)
            {
                _sessionRegistry->RollbackPromptToPending(id, submission.promptId, submission.refundAutoSend);
            }
            _EndDraftSwap(id, true);
            co_return;
        }
        if (!_appSettings.preserveDraftOnSend)
        {
            // Preservation OFF but verify ON, and the box HOLDS a draft: the historical behavior
            // merged here. The verified send refuses the merge instead — the fill reads back
            // Foreign, our insertion is undone, and the prompt rolls back (twice ⇒ Failed + paused,
            // loudly). The user chose not to have drafts rescued; they did not choose mangled
            // messages.
            bool offWasReadOnly = true;
            try
            {
                offWasReadOnly = control.ReadOnly();
                if (!offWasReadOnly)
                {
                    control.SetReadOnly(true);
                }
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"_SubmitPromptWithDraftSwap preserve-off lock");
                offWasReadOnly = true;
            }
            _draftSwapsInFlight[id] = offWasReadOnly;
            const int32_t delivered = co_await _InjectPromptVerified(id, sid8, submission.promptId, submission.text, gateTag);
            if (!_sessionRegistry)
            {
                _EndDraftSwap(id, true);
                co_return;
            }
            if (delivered == 0)
            {
                _sessionRegistry->RollbackPromptToPending(id, submission.promptId, submission.refundAutoSend);
            }
            _EndDraftSwap(id, true);
            co_return;
        }

        // A draft holding a "[Pasted text #N +M lines]" placeholder can only be restored by the TUI's
        // own kill-ring: the placeholder is a LABEL for content living in Claude's paste-cache, so
        // re-typing those characters would put the label in the box as literal text and silently drop
        // the content behind it. When one is present the paste fallback is therefore refused, and a
        // failed yank leaves the box empty with the draft preserved in memory + the ring (both logged)
        // rather than corrupted in place. (PENDING_INPUT.md §2b owns the placeholder format.)
        const bool allowPasteRestore = ::Agentmaster::FindPasteMarkers(draft).empty();

        // ---- 2. LOCK ----
        bool wasAlreadyReadOnly = true;
        try
        {
            wasAlreadyReadOnly = control.ReadOnly();
            if (!wasAlreadyReadOnly)
            {
                control.SetReadOnly(true);
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_SubmitPromptWithDraftSwap lock");
            wasAlreadyReadOnly = true; // never try to hand back a read-only we did not take
        }
        _draftSwapsInFlight[id] = wasAlreadyReadOnly;
        ::Agentmaster::AppendStateLog(L"hooks.log", L"[draft-swap] " + sid8 + L" holding an unsent draft (chars=" + std::to_wstring(draft.size()) + L") - input locked, clearing the box via " + std::wstring(_appSettings.draftSwapUseCtrlS ? L"Ctrl+S stash" : L"the kill-ring") + L"\n");

        // ---- 3. CLEAR (verified) ----
        // Each rung is followed by a SETTLE, not a single poll: one 60ms read can easily outrun the
        // TUI's repaint, and reading the pre-repaint box would look like "the keystroke changed
        // nothing" — which DecideDraftClear rightly treats as "this binding is not ours" and would
        // abandon a Ctrl+U that was in fact about to work. So after every injection we wait for the
        // box to actually CHANGE (bounded by kDraftSwapActionSettleMs) before judging the rung.
        ::Agentmaster::DraftClearProgress spent;
        spent.useStash = _appSettings.draftSwapUseCtrlS;
        std::wstring box = draft;
        // §9: the box's VISUAL row span, tracked beside the (trailing-trimmed) draft text so the kill-ring
        // rung keeps collapsing leftover blank "" rows (newlines) even once the text reads empty — "clean
        // up empty lines ... until no newlines appear". > 1 => still multi-row (blank rows remain). In the
        // Ctrl+S stash mode this is inert (DecideDraftClear treats an empty box as done there).
        int32_t rows = _ReadInputBoxBodyRowsForSession(id);
        bool cleared = false;
        const int64_t clearDeadline = TtNowMs() + kDraftSwapClearBudgetMs;
        while (TtNowMs() < clearDeadline)
        {
            const auto plan = ::Agentmaster::DecideDraftClear(box, spent, rows > 1);
            if (plan.action == ::Agentmaster::DraftClearAction::Done)
            {
                cleared = true;
                break;
            }
            if (plan.action == ::Agentmaster::DraftClearAction::GiveUp)
            {
                break;
            }
            if (plan.action == ::Agentmaster::DraftClearAction::Stash)
            {
                _sessionRegistry->Inject(id, ::Agentmaster::BuildInputStash());
                ++spent.stashPresses;
            }
            else if (plan.action == ::Agentmaster::DraftClearAction::Kill)
            {
                _sessionRegistry->Inject(id, ::Agentmaster::BuildInputKill());
                ++spent.killPresses;
            }
            else
            {
                _sessionRegistry->Inject(id, ::Agentmaster::BuildBackspaces(plan.backspaces));
                ++spent.backspaceRounds;
            }
            const std::wstring before = box;
            const int32_t rowsBefore = rows;
            for (int64_t settled = 0; settled <= kDraftSwapActionSettleMs; settled += kDraftSwapPollMs)
            {
                co_await winrt::resume_after(std::chrono::milliseconds(kDraftSwapPollMs));
                co_await wil::resume_foreground(Dispatcher());
                if (!_sessionRegistry)
                {
                    // Defensive only (_sessionRegistry is assigned once at engine init and never cleared), but a
                    // bail after the latch MUST still hand the tab back — a stranded read-only control is an
                    // un-typeable terminal with nothing on screen to explain it.
                    _EndDraftSwap(id, true);
                    co_return;
                }
                // Deliberately NOT PickCurrentPromptText here: mid-swap the remembered value is the draft
                // we are trying to erase, so falling back to it would report the box as never-empty.
                box = _ReadLiveDraftForSession(id);
                rows = _ReadInputBoxBodyRowsForSession(id);
                if (box != before || rows != rowsBefore)
                {
                    break; // the keystroke landed and repainted — judge the rung on this
                }
            }
            // §9: a collapsed blank "" row leaves the trimmed TEXT unchanged, so count the row-span drop
            // as SHRANK too — else the Ctrl+U rung would read a real clean as a no-op and hand off early.
            spent.shrank = box.size() < before.size() || rows < rowsBefore;
        }
        // Which rung actually emptied the box decides how it is put back: a stash is restored by the
        // SAME Ctrl+S toggle, a kill by Ctrl+Y. Getting this wrong is not a cosmetic mistake — pressing
        // Ctrl+S on a box that was never stashed would STASH whatever is in it.
        const bool clearedByStash = cleared && spent.stashPresses > 0 && spent.killPresses == 0 && spent.backspaceRounds == 0;

        // ---- 4. ABORT ----
        if (!cleared)
        {
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[draft-swap] " + sid8 + L" ABORTED: the input box would not clear after " + std::to_wstring(spent.stashPresses) + L" stash + " + std::to_wstring(spent.killPresses) + L" kill press(es) + " + std::to_wstring(spent.backspaceRounds) + L" backspace round(s) - nothing sent, prompt stays Pending\n");
            _sessionRegistry->RollbackPromptToPending(id, submission.promptId, submission.refundAutoSend);
            // An abort must be a no-op for the USER too. The ladder may have erased PART of the draft
            // (a backspace round that ran out of budget), so put it back through the same verified
            // restore the success path uses rather than assuming the box was left untouched.
            if (DraftSwapCompareKey(box) != DraftSwapCompareKey(draft))
            {
                const auto recovered = co_await _RestoreDraftAfterSwap(id, draft, allowPasteRestore, clearedByStash);
                if (!_sessionRegistry)
                {
                    _EndDraftSwap(id, true);
                    co_return;
                }
                box.assign(recovered.c_str(), recovered.size());
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[draft-swap] " + sid8 + (DraftSwapCompareKey(box) == DraftSwapCompareKey(draft) ? L" draft recovered after the aborted clear\n" : L" draft only PARTLY recovered after the aborted clear - the full text is kept in memory (Copy Current Prompt)\n"));
            }
            _sessionRegistry->SetPendingInput(id, box.empty() ? draft : box);
            _EndDraftSwap(id, true);
            co_return;
        }

        // ---- 5. SEND (VERIFIED when the R4 switch is on: fill → read-back → CR) ----
        const int64_t sentAtMs = TtNowMs();
        bool sendOk = false;
        int32_t verifiedResult = -1; // -1 == the legacy path ran; 0/1/2 == _InjectPromptVerified's verdict
        if (verifyOn)
        {
            verifiedResult = co_await _InjectPromptVerified(id, sid8, submission.promptId, submission.text, gateTag);
            if (!_sessionRegistry)
            {
                _EndDraftSwap(id, true);
                co_return;
            }
            sendOk = (verifiedResult == 1);
        }
        else
        {
            sendOk = plainSend();
        }
        if (!sendOk)
        {
            // _InjectPromptVerified already logged its own reason (and on its terminal verdict, 2,
            // already marked the prompt Failed — never roll THAT back to Pending, it would resurrect
            // a resolved prompt; a stale abort, 3, means a NEWER attempt owns the prompt — never
            // touch it from this superseded carrier either); the legacy path logs here as before.
            if (verifiedResult == -1)
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[draft-swap] " + sid8 + L" send failed after clearing - restoring the draft, prompt stays Pending\n");
            }
            if (verifiedResult != 2 && verifiedResult != 3)
            {
                _sessionRegistry->RollbackPromptToPending(id, submission.promptId, submission.refundAutoSend);
            }
            const auto recovered = co_await _RestoreDraftAfterSwap(id, draft, allowPasteRestore, clearedByStash);
            if (!_sessionRegistry)
            {
                _EndDraftSwap(id, true);
                co_return;
            }
            _sessionRegistry->SetPendingInput(id, recovered.empty() ? draft : std::wstring{ recovered.c_str(), recovered.size() });
            _EndDraftSwap(id, true);
            co_return;
        }

        // ---- 6. AWAIT the prompt leaving the box ----
        // "Submitted" is a turn-started signal (the same three DecideEnterRetry trusts: the state left
        // the ready set, a UserPromptSubmit stamped turns.lastPromptUnixMs, or the transcript advanced)
        // AND a box that no longer holds THE PROMPT. The box gate exists to prevent restoring into a
        // box that still holds the un-submitted prompt — the merge this feature exists to prevent —
        // so the test is "the box does not read the sent text": empty, OR reading something else.
        //
        // ⚠ Deliberately NOT "box empty" (DELIVERY.md RC4 — the recorded 07:26:59 incident): claude
        // can repopulate the box right after a successful submit (a Ctrl+S stash popping back at turn
        // end, a repaint the detector half-reads), and the empty-box demand held this await for its
        // FULL 18s budget on a send that had demonstrably submitted (echo at +2s, clean Stop at +8s)
        // — keeping the gate + latch held, deferring the restore, and feeding the advance livelock.
        // §15: the sent text went in SANITIZED (PromptFillBody), and claude's own cleanup can reshape it
        // further, so "does the box still read the prompt" must be invisible-insensitive — an exact
        // compare reads a still-stuck prompt as GONE and would restore the draft straight into it.
        // §20: a COLLAPSED fill sits in the box as claude's placeholder, never as the sent text, so "the box does
        // not read the sent text" alone read a stuck placeholder as gone — and a turn already running (a /steer into
        // a working session) satisfies turnStarted at once, so the swap went on to restore the user's draft on top
        // of the un-submitted placeholder (the restore's Ctrl+U would then kill OUR prompt). The prompt therefore
        // counts as gone only when the box holds neither its text nor the placeholder its verified fill committed
        // as (QueuedPrompt::committedRender, re-read with each snapshot below; "" for an exact commit).
        const auto sentNorm = DraftSwapCompareKey(DraftSwapFoldCr(submission.text));
        bool submitted = false;
        std::wstring committedRender;
        for (int64_t waited = 0; waited <= kDraftSwapSubmitBudgetMs; waited += kDraftSwapPollMs)
        {
            co_await winrt::resume_after(std::chrono::milliseconds(kDraftSwapPollMs));
            co_await wil::resume_foreground(Dispatcher());
            if (!_sessionRegistry)
            {
                _EndDraftSwap(id, true);
                co_return;
            }
            box = _ReadLiveDraftForSession(id);
            const auto now = _sessionRegistry->Get(id);
            committedRender = CommittedRenderIn(now, submission.promptId, TtNowMs());
            const bool turnStarted = now &&
                                     ((now->state != ::Agentmaster::SessionState::Idle && now->state != ::Agentmaster::SessionState::WaitingForInput) ||
                                      now->turns.lastPromptUnixMs > sentAtMs ||
                                      now->convLastActivityUnixMs > sentAtMs);
            const bool promptGone = box.empty() ||
                                    (DraftSwapCompareKey(DraftSwapFoldCr(box)) != sentNorm && !::Agentmaster::BoxShowsCommittedRender(box, committedRender));
            if (promptGone && turnStarted)
            {
                submitted = true;
                break;
            }
        }
        if (!submitted && !box.empty())
        {
            // The box still holds the PROMPT (the classic eaten submit CR — with the promptGone
            // test above, a non-empty box can only strand us here by reading the sent text or the
            // placeholder it committed as (§20), or by the turn never signaling at all). The
            // Enter-retry watchdog — which knows that placeholder too (§20) — owns the rescue once the
            // gate closes; we must not add to the box. The draft is NOT lost: it is in the TUI's
            // kill-ring (one Ctrl+Y away) and stays in the registry's memory below. Log WHAT the
            // box reads (DELIVERY.md observability — the 07:26:59 forensics could not tell).
            std::wstring head = box.substr(0, 48);
            for (auto& ch : head)
            {
                if (ch == L'\n' || ch == L'\r' || ch == L'\t')
                {
                    ch = L' ';
                }
            }
            const bool boxIsPrompt = DraftSwapCompareKey(DraftSwapFoldCr(box)) == sentNorm || ::Agentmaster::BoxShowsCommittedRender(box, committedRender);
            ::Agentmaster::AppendStateLog(L"hooks.log",
                                          L"[draft-swap] " + sid8 + L" restore DEFERRED: the prompt has not left the input box (box chars=" +
                                              std::to_wstring(box.size()) + L" matchesPrompt=" + (boxIsPrompt ? L"yes" : L"no") +
                                              L" head=\"" + head + L"\") - draft kept in the kill-ring (Ctrl+Y) and in memory, not re-typed\n");
            _sessionRegistry->SetPendingInput(id, draft);
            _EndDraftSwap(id, true);
            co_return;
        }

        // ---- 7. RESTORE (yank, verified against the draft we read; paste fallback) ----
        const auto restoredH = co_await _RestoreDraftAfterSwap(id, draft, allowPasteRestore, clearedByStash);
        if (!_sessionRegistry)
        {
            _EndDraftSwap(id, true);
            co_return;
        }
        const std::wstring restored{ restoredH.c_str(), restoredH.size() };
        const bool exact = DraftSwapCompareKey(restored) == DraftSwapCompareKey(draft);
        ::Agentmaster::AppendStateLog(L"hooks.log",
                                      L"[draft-swap] " + sid8 +
                                          (exact ? L" prompt sent and the draft is back in the box, unsent (via " + std::wstring(clearedByStash ? L"Ctrl+S stash" : L"the kill-ring") + L", chars=" + std::to_wstring(restored.size()) + L")\n" :
                                                   L" prompt sent but the draft could NOT be put back verbatim" + std::wstring(allowPasteRestore ? L"" : L" (it holds a paste placeholder, which must never be re-typed as literal text)") + L" - kept in memory (Copy Current Prompt) and in the kill-ring (Ctrl+Y)\n"));

        // ---- 8. UNLOCK + keep the "3 dots" honest ----
        // Record what the box ACTUALLY reads now, falling back to what we took — so even a failed
        // restore leaves the draft remembered, shown by the pending indicator, and copyable.
        _sessionRegistry->SetPendingInput(id, restored.empty() ? draft : restored);
        _EndDraftSwap(id, true);
    }

    // Agentmaster (DELIVERY_PLAN.md R8 — the VERIFIED PRESSER): the Enter-retry watchdog's lone
    // Enter, routed through a LIVE box read at press time. The scheduler's pure draft guard reads
    // the scan-stale SessionInfo::pendingInput (≤ ~one liveness tick old — the acknowledged R2
    // residual), and worse, an AskUserQuestion MENU with the state still Waiting/Idle (recon-block
    // can lag the unwritten tool_use line by minutes) passes every scan-side guard while a lone
    // Enter into it SELECTS the highlighted option — an answer fabricated by the rescue mechanism.
    // So the press reads the box RIGHT NOW:
    //   Draft == the watched prompt (fold-matched)  → press: the eaten-CR rescue, unchanged.
    //   Draft == the placeholder the prompt's       → press: the same rescue for a COLLAPSED fill
    //            verified fill committed as (§20)     ("[Pasted text #N ...]", trusted for a minute).
    //   Empty (verified)                            → press: a lone Enter into an empty box is a
    //                                                 no-op for claude.
    //   Draft ≠ the prompt (foreign)                → REFUSE + refresh pendingInput with the live
    //                                                 text (the next DecideEnterRetry's guard then
    //                                                 sees truth, not a tick-old echo).
    //   NoBox / MenuOpen                            → REFUSE + refresh pendingBoxState (the advance
    //                                                 holds too). Never press into a menu.
    //   Unknown (dormant / torn down)               → REFUSE (nothing to press into).
    // Invoked by SessionRegistry::PressEnterVerified on the scheduler worker; self-marshals. The
    // attempt was already spent by the scheduler — a refusal surfaces through the give-up ladder
    // (Failed + autorunner paused), never a silent forever-retry.
    winrt::fire_and_forget TerminalPage::_PressEnterForWatchedPrompt(std::wstring sessionId, std::wstring promptId, std::wstring promptText)
    {
        auto strongThis{ get_strong() };
        try
        {
            co_await wil::resume_foreground(Dispatcher());
            if (!_sessionRegistry)
            {
                co_return;
            }
            const auto sid8 = ::Agentmaster::ShortId(sessionId);
            if (_draftSwapsInFlight.count(sessionId) != 0)
            {
                // A swap/clear owns the box — the delivery gate should have held the watchdog off,
                // but the box mutex is the belt (a lone Enter mid-swap is the RC3 merge).
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[enter-retry] " + sid8 + L" press refused: a swap/clear holds the box\n");
                co_return;
            }
            const auto [state, live] = _ReadInputBoxProbeForSession(sessionId, kSendVerifyProbeRows);
            const auto st = static_cast<::Agentmaster::InputBoxState>(state);
            // DELIVERY.md §20: a COLLAPSED fill sits in the box as claude's placeholder, which never reads as the
            // prompt's text — so the placeholder its verified fill committed as (the registry's trusted
            // committedRender: this injection's, at most a minute old) counts as the watched prompt too, and an Enter
            // claude ate after a long or many-line fill is pressed again instead of failing as a lost send. Looked up
            // only for a Draft (the one state the render can decide), on this UI thread from a fresh snapshot.
            const std::wstring committedRender = st == ::Agentmaster::InputBoxState::Draft ?
                                                     CommittedRenderIn(_sessionRegistry->Get(sessionId), promptId, TtNowMs()) :
                                                     std::wstring{};
            const bool holdsText = st == ::Agentmaster::InputBoxState::Draft && ::Agentmaster::DraftMatchesPromptText(live, promptText);
            const bool holdsPlaceholder = st == ::Agentmaster::InputBoxState::Draft && !holdsText &&
                                          ::Agentmaster::BoxShowsCommittedRender(live, committedRender);
            if (st == ::Agentmaster::InputBoxState::Empty || holdsText || holdsPlaceholder)
            {
                _sessionRegistry->Inject(sessionId, std::wstring(1, L'\r'));
                ::Agentmaster::AppendStateLog(L"hooks.log",
                                              L"[enter-retry] " + sid8 + L" prompt " + ::Agentmaster::ShortId(promptId) +
                                                  (st == ::Agentmaster::InputBoxState::Empty ? L" verified press (box empty)\n" :
                                                   holdsText                                 ? L" verified press (box holds the watched prompt)\n" :
                                                                                               L" verified press (box holds the placeholder the watched prompt committed as)\n"));
                co_return;
            }
            if (st == ::Agentmaster::InputBoxState::Draft)
            {
                _sessionRegistry->SetPendingInput(sessionId, live); // the guard now sees the live truth
                ::Agentmaster::AppendStateLog(L"hooks.log",
                                              L"[enter-retry] " + sid8 + L" press refused: the box holds a FOREIGN draft (chars=" +
                                                  std::to_wstring(live.size()) + L") - a lone Enter would submit it\n");
                co_return;
            }
            if (st == ::Agentmaster::InputBoxState::NoBox || st == ::Agentmaster::InputBoxState::MenuOpen)
            {
                _sessionRegistry->SetPendingBoxState(sessionId, st);
                ::Agentmaster::AppendStateLog(L"hooks.log",
                                              L"[enter-retry] " + sid8 + L" press refused: " +
                                                  (st == ::Agentmaster::InputBoxState::MenuOpen ? L"a menu/dialog is open (Enter would SELECT an option)\n" : L"no parseable input box\n"));
                co_return;
            }
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[enter-retry] " + sid8 + L" press refused: box unreadable (dormant / torn down)\n");
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_PressEnterForWatchedPrompt");
        }
    }

    // ---- CLEAR the box after a MAIL-button queue (PENDING_INPUT.md §8d, the "move" mode) ------------
    //
    // The per-tab overlay's MAIL button queues the session's unsent draft into its Auto-Testing queue.
    // A PLAIN click now also REMOVES it from Claude's input box (the draft is MOVED, not copied); a
    // Shift+Click keeps it (the historical copy). This is the removal half — invoked from the overlay's
    // page-wired clear handler AFTER the queue append succeeded.
    //
    // ⚠ It deliberately does NOT reuse the swap's clear ladder: that ladder's first rung is Ctrl+S,
    // and Claude's stash is not a discard — a stashed draft is AUTO-RESTORED into the input box ~0.4s
    // after the NEXT message submission (measured live, PendingInput.h). The swap is safe because its
    // restore always CONSUMES the slot; this clear has NO restore by design, so a stash here planted a
    // scheduled re-paste — the moved draft reappeared in the box right after its own queued copy was
    // delivered (the "Second pass please" incident, session d373b992). It runs the DISCARD ladder
    // instead (DecideDraftDiscard: per-round End+Ctrl+U, then End+Backspaces — true discards, measured
    // mid-turn-safe), each round judged by re-reading the LIVE box (ControlCore::ReadPendingInputDraft
    // via _ReadLiveDraftForSession — the direct buffer read on a 60ms poll, never the scanner's cached
    // copy) so the loop exits within one poll tick of the box actually emptying. NO send and NO restore
    // — the draft is being deliberately removed (it is already safe in the queue; the kill-ring keeps a
    // manually recoverable copy, Ctrl+Y). It shares the swap's box-mutex (_draftSwapsInFlight) so a
    // concurrent send declines rather than injecting alongside it, and it LOCKS the control read-only
    // for the clear so the user's own keystrokes can't interleave — the lock is handed back the INSTANT
    // the outcome is known (unlock precedes every piece of bookkeeping; unlocked on EVERY path via
    // _EndDraftSwap — a stranded read-only is an un-typeable tab). fire_and_forget => a terminate-net
    // wrapper (an escaped exception there is std::terminate), the body an awaitable Impl.
    winrt::fire_and_forget TerminalPage::_ClearLiveDraftForSession(std::wstring sessionId)
    {
        auto strongThis{ get_strong() };
        try
        {
            co_await _ClearLiveDraftForSessionImpl(sessionId);
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_ClearLiveDraftForSession");
        }
    }

    winrt::Windows::Foundation::IAsyncAction TerminalPage::_ClearLiveDraftForSessionImpl(std::wstring sessionId)
    {
        auto strongThis{ get_strong() };
        co_await wil::resume_foreground(Dispatcher());
        if (!_sessionRegistry)
        {
            co_return;
        }
        const auto sid8 = ::Agentmaster::ShortId(sessionId);

        const auto control = _ControlForSession(sessionId);
        if (!control || control.ConnectionState() == TerminalConnection::ConnectionState::NotConnected)
        {
            // Not hosted here / dormant — there is no live box to clear. The draft is already queued;
            // a box we cannot see is left untouched (nothing to move out).
            co_return;
        }
        if (_draftSwapsInFlight.count(sessionId) != 0)
        {
            // A send-swap (or another clear) already holds this session's box — do not inject alongside
            // it (the very merge the swap exists to prevent). Leave the draft; the box is being managed.
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[draft-clear] " + sid8 + L" declined: the box is already held (a swap/clear is in flight)\n");
            co_return;
        }

        // READ — confirm there is actually something to clear (the box may have emptied since the click).
        // §9: the box's VISUAL row span rides alongside the text — the text drops trailing blank rows, so
        // a box that reads empty can still span leftover "" rows (newlines) worth collapsing.
        std::wstring box = _ReadLiveDraftForSession(sessionId);
        int32_t rows = _ReadInputBoxBodyRowsForSession(sessionId);
        if (DraftSwapNormalize(box).empty() && rows <= 1)
        {
            // Already a single empty row: nothing to move and no blank rows to collapse, so make the
            // registry agree (drops the "3 dots" + disables the MAIL button now) and stop.
            _sessionRegistry->SetPendingInput(sessionId, L"");
            co_return;
        }

        // Agentmaster (DELIVERY.md): own the box through the ENGINE gate too — a concurrent
        // SubmitPrompt is then declined SYNCHRONOUSLY (before marking anything Sent) and the
        // scheduler's DecideAdvance HOLDS instead of mark/decline/rollback-flapping against this
        // clear (the queue-append that precedes a mail-move is exactly what wakes the autorunner).
        // The gate's close (the scope guard below) notifies, which re-fires the held advance the
        // moment the box is free.
        if (!_sessionRegistry->TryOpenDeliveryGate(sessionId, std::wstring{ ::Agentmaster::kDeliveryGateClearTag }))
        {
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[draft-clear] " + sid8 + L" declined: a delivery owns the box (gate held) - draft left in place (it is already queued)\n");
            co_return;
        }
        auto clearGateCloser = wil::scope_exit([gateRegistry = _sessionRegistry, sessionId]() noexcept {
            try
            {
                gateRegistry->CloseDeliveryGate(sessionId, std::wstring{ ::Agentmaster::kDeliveryGateClearTag });
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"_ClearLiveDraftForSession gate close");
            }
        });

        // LOCK — like the swap: keep the user's keystrokes from interleaving during the clear.
        bool wasAlreadyReadOnly = true;
        try
        {
            wasAlreadyReadOnly = control.ReadOnly();
            if (!wasAlreadyReadOnly)
            {
                control.SetReadOnly(true);
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_ClearLiveDraftForSession lock");
            wasAlreadyReadOnly = true; // never hand back a read-only we did not take
        }
        _draftSwapsInFlight[sessionId] = wasAlreadyReadOnly;
        ::Agentmaster::AppendStateLog(L"hooks.log", L"[draft-clear] " + sid8 + L" clearing the box after queueing (chars=" + std::to_wstring(box.size()) + L") via End+Ctrl+U discard\n");

        // CLEAR (verified) — the DISCARD ladder (PendingInput.h), NOT the swap's: a MOVE must
        // destroy the box copy, and the swap's Ctrl+S rung only relocates it into the stash slot,
        // which claude auto-restores at the next submit (the header-comment caution). Each round
        // is ONE inject — End + the eat, processed in order by the TUI — then the settle re-read
        // against the LIVE box; the per-rung stall counters implement the measured tolerance for
        // a no-op kill round between lines.
        ::Agentmaster::DraftDiscardProgress spent;
        bool cleared = false;
        const int64_t clearDeadline = TtNowMs() + kDraftDiscardBudgetMs;
        while (TtNowMs() < clearDeadline)
        {
            const auto plan = ::Agentmaster::DecideDraftDiscard(box, spent, rows > 1);
            if (plan.action == ::Agentmaster::DraftDiscardAction::Done)
            {
                cleared = true;
                break;
            }
            if (plan.action == ::Agentmaster::DraftDiscardAction::GiveUp)
            {
                break;
            }
            const bool killRung = plan.action == ::Agentmaster::DraftDiscardAction::EndKill;
            _sessionRegistry->Inject(sessionId,
                                     killRung ? ::Agentmaster::BuildInputEnd() + ::Agentmaster::BuildInputKill() :
                                                ::Agentmaster::BuildInputEnd() + ::Agentmaster::BuildBackspaces(plan.backspaces));
            const std::wstring before = box;
            const int32_t rowsBefore = rows;
            for (int64_t settled = 0; settled <= kDraftSwapActionSettleMs; settled += kDraftSwapPollMs)
            {
                co_await winrt::resume_after(std::chrono::milliseconds(kDraftSwapPollMs));
                co_await wil::resume_foreground(Dispatcher());
                if (!_sessionRegistry)
                {
                    _EndDraftSwap(sessionId, true); // hand the tab back even on a defensive bail
                    co_return;
                }
                box = _ReadLiveDraftForSession(sessionId);
                rows = _ReadInputBoxBodyRowsForSession(sessionId);
                if (box != before || rows != rowsBefore)
                {
                    break; // the keystrokes landed + repainted — judge the round on this
                }
            }
            // §9: collapsing a blank "" row (End+Ctrl+U) leaves the trimmed TEXT unchanged but drops the
            // row span, so count a row-span change as PROGRESS too — else that round reads as a stall and
            // the ladder hands over to backspaces before the newlines are gone ("until no newlines appear").
            const bool changed = box != before || rows != rowsBefore;
            if (killRung)
            {
                ++spent.killRounds;
                spent.killStalls = changed ? 0 : spent.killStalls + 1;
            }
            else
            {
                ++spent.backspaceRounds;
                spent.backspaceStalls = changed ? 0 : spent.backspaceStalls + 1;
            }
        }

        // UNLOCK FIRST — the instant the outcome is known the keyboard is the user's again;
        // nothing below (registry writes, log appends) may sit between the verdict and the
        // hand-back. Then the delivery gate, whose close-notify re-fires a held advance — the
        // box-mutex is already down, so that delivery is not declined by our own leftovers.
        _EndDraftSwap(sessionId, true); // UNLOCK (only the read-only WE took)
        clearGateCloser.reset(); // close the gate NOW (guarded lambda), not at co_return after the bookkeeping

        if (cleared)
        {
            // The draft is out of the box and already in the queue, so it is no longer an unsent draft:
            // tell the registry NOW (drops the "3 dots" + disables the MAIL button immediately, instead of
            // waiting out the scanner's ~2-tick clear debounce — which also closes the window where a fast
            // re-click would re-queue the still-remembered draft). Honest: the box is VERIFIED empty.
            _sessionRegistry->SetPendingInput(sessionId, L"");
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[draft-clear] " + sid8 + L" cleared (moved to the queue)\n");
        }
        else
        {
            // Best-effort: the box would not empty. The prompt is already queued, so the only cost is that
            // the draft is ALSO still in the box (== a Shift+Click). Leave pendingInput alone (the draft is
            // genuinely still there) and let the user clear it by hand.
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[draft-clear] " + sid8 + L" NOT cleared (the box would not empty after " + std::to_wstring(spent.killRounds) + L" End+kill + " + std::to_wstring(spent.backspaceRounds) + L" End+backspace round(s)) - draft left in place (it is still queued)\n");
        }
    }

    // Agentmaster (eager-init / "Activate Tab"): start a DORMANT session's claude IN PLACE — without
    // switching to its tab. A WT background/restored tab spawns its child lazily, only on the
    // SwapChainPanel's first non-zero layout (when first SHOWN), so a window-restored / re-homed managed
    // tab the user never clicked never resumes (no claude, no hooks, no autorunner). TermControl::
    // InitializeWithSize forces the AV-safe Initialize()->Start() with a placeholder size (the laid-out
    // tab-content area; it self-corrects when the tab is later shown). Returns true if it woke one (false:
    // not hosted here / no terminal / already started). UI thread only.
    bool TerminalPage::_ActivateDormantSession(const std::wstring& sessionId)
    {
        const auto control = _ControlForSession(sessionId);
        if (!control)
        {
            return false; // not hosted in this window (or no terminal pane) — nothing to wake here
        }
        if (control.ConnectionState() != TerminalConnection::ConnectionState::NotConnected)
        {
            return false; // already started (Connecting/Connected) or ended (Closed) — not dormant
        }
        // Placeholder size = the laid-out shared tab-content area (the Manager page is showing, so this is
        // the size a terminal tab gets). A non-positive size would make InitializeWithSize no-op, so fall
        // back to a sane default; the control resizes to its true size via _SwapChainSizeChanged when shown.
        double w = _tabContent ? _tabContent.ActualWidth() : 0.0;
        double h = _tabContent ? _tabContent.ActualHeight() : 0.0;
        if (w <= 0.0 || h <= 0.0)
        {
            w = 1200.0;
            h = 800.0;
        }
        float scale = 1.0f;
        try
        {
            if (const auto xr = _tabContent ? _tabContent.XamlRoot() : nullptr)
            {
                if (const auto rs = xr.RasterizationScale(); rs > 0)
                {
                    scale = static_cast<float>(rs);
                }
            }
        }
        CATCH_LOG();
        bool ok = false;
        try
        {
            ok = control.InitializeWithSize(w, h, scale);
        }
        CATCH_LOG();
        // Agentmaster (deactivate): a DEACTIVATED tab now holds a never-initialized control exactly like a
        // window-restored one, so InitializeWithSize above wakes it. This fallback stays as the belt for
        // the other shape — an ALREADY-INITIALIZED control parked on a never-started connection, which
        // InitializeWithSize refuses (the core is built) and no layout init will re-run — by Starting that
        // connection directly (TermControl::StartDormantConnection, the restart-path order: connection
        // attached, buffer live). An uninitialized core that failed init reads false from both and stays
        // untouched.
        if (!ok)
        {
            try
            {
                ok = control.StartDormantConnection();
            }
            CATCH_LOG();
        }
        if (ok && _sessionRegistry)
        {
            _sessionRegistry->SetStarted(sessionId, true); // instant: the half-hollow dot fills + the "Activate" count drops (the liveness tick would also reconcile)
            ::Agentmaster::LogNav(L"activate-dormant " + ::Agentmaster::ShortId(sessionId));
        }
        return ok;
    }

    // Agentmaster (deactivate — the wake BELT): start the parked connection of an ALREADY-INITIALIZED
    // control that sits on a never-started connection — the one shape whose lazy layout-init (one-shot,
    // already spent on that control) will never start it. Deactivate used to produce exactly that shape
    // (it swapped a not-started connection into the running control); it now puts a NEVER-INITIALIZED
    // control in the pane instead — a window-restored tab's state — whose first layout starts it when the
    // tab is entered, so a deactivated tab no longer needs this. Kept in the tab-selection funnel
    // (_OnTabSelectionChanged -> _ApplyAgentTabSelection) as a belt for any path that leaves an initialized
    // control parked. TermControl::StartDormantConnection is the discriminating no-op for every other
    // shape — false for an uninitialized core (restored AND deactivated tabs: their own lazy init owns the
    // start the moment layout runs) and for any connection not sitting NotConnected (running / closed /
    // shells). UI thread only.
    void TerminalPage::_WakeDeactivatedTab(const winrt::TerminalApp::Tab& tab)
    {
        if (!tab || !_sessionRegistry)
        {
            return;
        }
        const auto sid = _ClaudeSessionForTab(tab);
        if (sid.empty())
        {
            return; // not a managed session tab — nothing parked here
        }
        try
        {
            const auto control = _ControlForSession(sid);
            if (!control || control.ConnectionState() != TerminalConnection::ConnectionState::NotConnected)
            {
                return; // running / closed / no control — nothing dormant to wake
            }
            if (control.StartDormantConnection())
            {
                // Instant started flip (the liveness tick would also reconcile): resumes the deferred
                // autorunner via the registry notify, fills the half-hollow dot, and lets the §10
                // draft-restore pump deliver a kept unsent draft back into the fresh box.
                _sessionRegistry->SetStarted(sid, true);
                ::Agentmaster::LogNav(L"reactivate " + ::Agentmaster::ShortId(sid) + L" (focus)");
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_WakeDeactivatedTab");
        }
    }

    // Agentmaster (eager-init / "Activate All Tabs" pacing): the drip cadence. Waking a dormant tab
    // spawns a claude.exe + a swapchain on the UI thread — a burst of N at once freezes the app (and
    // enough of them, the PC) — so wakes are spaced kActivateAllSpacingMs apart, at most
    // kActivateAllBatchSize per kActivateAllBatchPeriodMs window: t=0/0.5/1.0/1.5s, then the next four
    // at t=10/10.5/11/11.5s, ... (the post-batch gap = period − (size−1)·spacing = 8.5s).
    static constexpr int kActivateAllSpacingMs = 500;
    static constexpr int kActivateAllBatchSize = 4;
    static constexpr int kActivateAllBatchPeriodMs = 10000;

    // Agentmaster (eager-init / "Activate All Tabs"): DRIP-FEED-wake every dormant managed tab hosted in
    // THIS window. The local actuator behind the Manager's "Activate All Tabs (N)" button AND the
    // receiving half of the cross-window fan-out (ActivateAllDormantInOtherWindows). NOT a burst: the
    // hosted ids are queued and _ActivateAllDripStep wakes them one at a time on _activateAllTimer's
    // cadence (the k-constants above). Invoked while a drip is already pacing it just MERGES (dedupes)
    // the current ids into the queue — the tail rides the same paced stream, so a re-click / a
    // cross-window echo can never burst. Dormancy is (re)checked at WAKE time, not enqueue time: an id
    // that started/closed meanwhile is skipped for free (never consumes a pacing slot).
    void TerminalPage::_ActivateAllDormantTabsLocal()
    {
        // Merge this window's hosted ids into the drip queue (dedupe against what's still queued).
        for (const auto& [id, weak] : _claudeTabs)
        {
            if (std::find(_activateAllQueue.begin(), _activateAllQueue.end(), id) == _activateAllQueue.end())
            {
                _activateAllQueue.push_back(id);
            }
        }
        if (_activateAllQueue.empty())
        {
            return;
        }
        if (_activateAllTimer && _activateAllTimer.IsEnabled())
        {
            return; // a drip is already pacing — the merged ids extended it, nothing to start
        }
        _activateAllBatchWoken = 0;
        _activateAllWokenTotal = 0;
        ::Agentmaster::AppendStateLog(L"hooks.log", L"[activate-all] window " + _windowId + L" drip-start candidates=" + std::to_wstring(_activateAllQueue.size()) + L" (" + std::to_wstring(kActivateAllSpacingMs) + L"ms apart, " + std::to_wstring(kActivateAllBatchSize) + L" per " + std::to_wstring(kActivateAllBatchPeriodMs / 1000) + L"s)\n");
        _SetActivateAllBusy(true); // the Manager shows "Activating N tabs…" (disabled button + disabled cwd box) until the queue drains
        _ActivateAllDripStep(); // wake the first immediately (the click should feel responsive); the timer paces the rest
    }

    // Agentmaster (eager-init / "Activate All Tabs" pacing): flip THIS window's Manager content into / out
    // of its "busy" state (disabled "Activating N tabs…" button + disabled launch/cwd box) so a paced
    // wake that runs for many seconds is visibly in progress. The window owns its Manager page for its
    // whole life, so the content outlives the drip; a null get() (mid-teardown) simply no-ops. UI thread only.
    void TerminalPage::_SetActivateAllBusy(bool busy)
    {
        if (const auto ipc = _agentManagerContent.get())
        {
            if (auto* const mgr = winrt::get_self<implementation::AgentManagerContent>(ipc))
            {
                mgr->SetActivateAllBusy(busy);
            }
        }
    }

    // Agentmaster (eager-init / "Activate All Tabs" pacing): one drip step — pop queued ids until one
    // actually WAKES (only a real wake, i.e. a claude.exe spawn, consumes a pacing slot), then re-arm
    // the timer for the next step: 500ms within a batch, or the long post-batch gap after the 4th wake
    // so consecutive batches start a full 10s apart. Self-stops when the queue drains (and logs the
    // run's total, matching the old burst log). UI thread only.
    void TerminalPage::_ActivateAllDripStep()
    {
        while (!_activateAllQueue.empty())
        {
            const std::wstring id = std::move(_activateAllQueue.front());
            _activateAllQueue.erase(_activateAllQueue.begin());
            // Agentmaster (the CONVERSATION HOLD, OBSERVER.md §22): a bulk wake never starts a second claude on a conversation a
            // live claude already runs (another window, another Agentmaster, a plain terminal) — it skips that tab, like one that
            // started meanwhile, without spending a pacing slot. Asked only of a DORMANT tab: a running tab's own claude would read
            // as its holder. Opened by hand, the skipped tab's gate still waits in the tab.
            if (const auto control = _ControlForSession(id); control && control.ConnectionState() == TerminalConnection::ConnectionState::NotConnected)
            {
                if (const auto holder = ::Agentmaster::FindLiveClaudeOnConversation(id))
                {
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[conv-hold] " + ::Agentmaster::ShortId(id) + L" not woken by Activate All: " + ::Agentmaster::ConversationHolderText(*holder, ::Agentmaster::LocalClockText(holder->startUnixMs)) + L" already runs this conversation (its tab stays dormant)\n");
                    continue;
                }
            }
            if (_ActivateDormantSession(id))
            {
                ++_activateAllWokenTotal;
                ++_activateAllBatchWoken;
                break;
            }
        }
        if (_activateAllQueue.empty())
        {
            if (_activateAllTimer)
            {
                _activateAllTimer.Stop();
            }
            if (_activateAllWokenTotal > 0)
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[activate-all] window " + _windowId + L" woke " + std::to_wstring(_activateAllWokenTotal) + L" dormant tab(s) (paced)\n");
                _activateAllWokenTotal = 0;
            }
            _SetActivateAllBusy(false); // drip done — restore the button's normal label + re-enable the cwd box
            return;
        }
        int delayMs = kActivateAllSpacingMs;
        if (_activateAllBatchWoken >= kActivateAllBatchSize)
        {
            delayMs = kActivateAllBatchPeriodMs - (kActivateAllBatchSize - 1) * kActivateAllSpacingMs; // the next batch starts one full period after this one began
            _activateAllBatchWoken = 0;
        }
        if (!_activateAllTimer)
        {
            _activateAllTimer = WUX::DispatcherTimer{};
            _activateAllTimer.Tick([weak = get_weak()](const IInspectable& sender, const IInspectable&) {
                if (auto self = weak.get())
                {
                    self->_ActivateAllDripStep();
                }
                else if (const auto t = sender.try_as<WUX::DispatcherTimer>())
                {
                    t.Stop(); // page destroyed — stop ticking (UI thread, safe)
                }
            });
        }
        _activateAllTimer.Stop(); // a DispatcherTimer is periodic — Stop→Interval→Start makes each gap exact and one-shot-like
        _activateAllTimer.Interval(std::chrono::milliseconds(delayMs));
        _activateAllTimer.Start();
    }

    // Agentmaster (eager-init): flip SessionInfo::started true the moment this session's control STARTS its
    // connection (leaves NotConnected). A just-created tab's control is NotConnected, so the dot/board seed
    // it DORMANT (half-hollow); a FOCUSED tab initializes within a frame, and the ~2s liveness sweep is too
    // slow to clear the half-hollow before the user notices. TermControl.Initialized fires once, exactly
    // when _InitializeTerminal completes (right after conn.Start()), so a one-shot handler clears it
    // promptly. A background (never-shown) tab never initializes, so it correctly STAYS dormant until
    // activated. The handler holds a WEAK page ref (leak-free; the control owns the subscription for its
    // lifetime). The liveness sweep remains the backstop if the event is somehow missed.
    void TerminalPage::_TrackSessionStarted(const std::wstring& sessionId)
    {
        if (sessionId.empty() || !_sessionRegistry)
        {
            return;
        }
        _TrackSessionStartedOn(sessionId, _ControlForSession(sessionId));
    }

    // Agentmaster: _TrackSessionStarted for a NAMED control (see TerminalPage.h). Deactivate passes the
    // fresh, never-initialized control it just put into the session's own pane: in a split, the tab's
    // first control (what _ControlForSession answers) can be a RUNNING sibling shell, and tracking that
    // would mark the parked session started on the spot. Behavior is otherwise exactly
    // _TrackSessionStarted's: an already-started control flips started now; a not-yet-started one flips it
    // from its one-shot Initialized event (the first layout, or InitializeWithSize). UI thread only.
    //   sessionId — the session whose SessionInfo::started this control drives.
    //   control   — the session's control (null is a no-op).
    // Never throws past the WinRT calls' own errors (ConnectionState / the event registration).
    void TerminalPage::_TrackSessionStartedOn(const std::wstring& sessionId, const TermControl& control)
    {
        if (sessionId.empty() || !_sessionRegistry || !control)
        {
            return;
        }
        if (control.ConnectionState() != TerminalConnection::ConnectionState::NotConnected)
        {
            _sessionRegistry->SetStarted(sessionId, true); // already started (e.g. a focused tab that laid out before we got here)
            return;
        }
        auto weakThis = get_weak();
        const std::wstring id = sessionId;
        control.Initialized([weakThis, id](const auto& /*sender*/, const auto& /*args*/) {
            if (auto self = weakThis.get())
            {
                if (self->_sessionRegistry)
                {
                    self->_sessionRegistry->SetStarted(id, true);
                }
            }
        });
    }

    static winrt::Windows::Foundation::Collections::IVector<winrt::hstring> _PromptsToVector(const std::vector<std::wstring>& msgs)
    {
        std::vector<winrt::hstring> hv;
        hv.reserve(msgs.size());
        for (const auto& m : msgs)
        {
            hv.emplace_back(m);
        }
        return winrt::single_threaded_vector<winrt::hstring>(std::move(hv));
    }

    int TerminalPage::_JumpToPromptInSession(const std::wstring& sessionId, const std::vector<std::wstring>& msgs, int index)
    {
        if (index < 0 || msgs.empty())
        {
            return -1;
        }
        const auto control = _ControlForSession(sessionId);
        if (!control)
        {
            return -1;
        }
        // Nav audit: the user clicked a summary-panel ▸ to scroll the session's terminal to where that
        // prompt is rendered (SUMMARY_JUMP.md). row >= 0 == centered on that buffer row; -1 == the
        // prompt couldn't be located in the live scrollback. (The per-render eligibility probe
        // _JumpEligibilityInSession is deliberately NOT logged — it isn't a user action.)
        const int row = control.JumpToConversationPrompt(_PromptsToVector(msgs), static_cast<uint32_t>(index));
        ::Agentmaster::LogNav(L"jump-to-prompt " + ::Agentmaster::ShortId(sessionId) + L" prompt#" + std::to_wstring(index) + (row >= 0 ? (L" -> buffer row " + std::to_wstring(row)) : std::wstring{ L" (not found in scrollback)" }));
        return row;
    }

    // Agentmaster (SUMMARY_JUMP.md): a row per prompt (>=0 == resolvable/on-screen, -1 == not) for the
    // summary panel's per-icon eligibility dimming. ONE linearize+resolve in ControlCore. Empty on no control.
    std::vector<int> TerminalPage::_JumpEligibilityInSession(const std::wstring& sessionId, const std::vector<std::wstring>& msgs)
    {
        std::vector<int> rows;
        if (msgs.empty())
        {
            return rows;
        }
        const auto control = _ControlForSession(sessionId);
        if (!control)
        {
            return rows;
        }
        // Defense-in-depth + efficiency (SUMMARY_JUMP.md §4a): a tab restored on relaunch but never
        // activated has a live control whose ControlCore has not Initialize()d yet (its TextBuffer is
        // null) — reading it AVs. ControlCore::ResolveConversationPromptRows guards this internally, but
        // skip the cross-ABI no-op entirely for a NotConnected control (the connection starts on the same
        // first-layout gate as Initialize, so NotConnected == not-yet-initialized). Empty => all icons dim.
        // Only NotConnected is skipped: a Closed (ended) session keeps its scrollback, so jumping still works.
        if (control.ConnectionState() == winrt::Microsoft::Terminal::TerminalConnection::ConnectionState::NotConnected)
        {
            return rows;
        }
        const auto resolved = control.ResolveConversationPromptRows(_PromptsToVector(msgs));
        rows.reserve(resolved.Size());
        for (const auto r : resolved)
        {
            rows.push_back(r);
        }
        return rows;
    }

    // Agentmaster (alt+up / alt+down prompt nav): the focused tab's managed CLAUDE sessionId, or empty.
    // Prompt nav resolves the conversation's SENT prompts from the transcript and finds them in the live
    // buffer (SUMMARY_JUMP.md), so it applies only to a managed Claude session; a Codex tab (no in-buffer
    // prompt resolve in v1), a shell, the Agent Manager page (no focused tab), or an external all return empty, so the action falls
    // back to WT's default MoveFocus. UI thread.
    std::wstring TerminalPage::_FocusedPromptNavSession()
    {
        const auto focused = _GetFocusedTab();
        if (!focused)
        {
            return {};
        }
        const auto sid = _ClaudeSessionForTab(focused);
        if (sid.empty() || !_sessionRegistry)
        {
            return {};
        }
        const auto info = _sessionRegistry->Get(sid);
        if (!info || info->kind != ::Agentmaster::AgentKind::Claude)
        {
            return {};
        }
        return sid;
    }

    // Agentmaster (alt+up / alt+down prompt nav): WORKER-thread helper — (re)read a session's sent prompts
    // when its transcript GREW. `path` / `mtime` are in/out: `path` is resolved when empty, `mtime` is
    // advanced to the file's current write time. Returns true (and fills `outFresh`) when it re-read, false
    // when the cached list is still current. Shared by _ScrollAdjacentPrompt (a jump) and
    // _RefreshPromptNavCache (the 30 s focused refresh) so the two stay byte-for-byte consistent.
    static bool ReadPromptNavIfGrown(const std::wstring& sessionId, std::wstring& path, int64_t& mtime, bool hadPrompts, std::vector<std::wstring>& outFresh)
    {
        // Agentmaster (extra-safe): this runs on a BACKGROUND thread inside a fire_and_forget coroutine,
        // so ANY exception escaping here (a transcript-parse throw from AnalyzeSessionTranscript, a
        // std::bad_alloc on a huge transcript, etc.) would unwind out of the coroutine with no caller to
        // catch it and std::terminate the whole app -- killing EVERY session at once. Contain it: degrade
        // to "no refresh" (the caller then navigates with the cached/empty prompt list, which is always
        // safe). Logged, never silently hidden, so a genuine parse bug stays discoverable.
        try
        {
            if (path.empty())
            {
                path = ::Agentmaster::ResolveClaudeTranscriptPath(sessionId);
            }
            if (path.empty())
            {
                return false;
            }
            const int64_t prevMtime = mtime;
            WIN32_FILE_ATTRIBUTE_DATA fad{};
            if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad))
            {
                ULARGE_INTEGER li{};
                li.LowPart = fad.ftLastWriteTime.dwLowDateTime;
                li.HighPart = fad.ftLastWriteTime.dwHighDateTime;
                mtime = static_cast<int64_t>(li.QuadPart);
            }
            if (!hadPrompts || mtime != prevMtime)
            {
                outFresh = ::Agentmaster::AnalyzeSessionTranscript(path, 0 /* whole file */).userMsgs;
                return true;
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"ReadPromptNavIfGrown");
        }
        return false;
    }

    // Agentmaster (alt+up / alt+down prompt nav): center the view on the nearest SENT prompt that is
    // currently OFF-SCREEN in the given direction. To NEVER lose sync with the live buffer, EACH press
    // re-reads the transcript's sent prompts (mtime-gated — a stat every press, a full re-read only when it
    // GREW) BEFORE navigating, so the needle list is current; the buffer-position resolve in
    // TermControl::ScrollToAdjacentConversationPrompt is already from-scratch on every call. (Previously a
    // warm cache navigated FIRST and refreshed AFTER, so a just-sent prompt wasn't catchable until the next
    // press — the "captures not caught / not refreshed" report.) fire_and_forget: UI -> worker -> UI.
    winrt::fire_and_forget TerminalPage::_ScrollAdjacentPrompt(std::wstring sessionId, bool up)
    {
        auto strongThis{ get_strong() }; // keep the page alive across the co_awaits

        // Agentmaster (extra-safe): this is a fire_and_forget — ANY exception that escapes it (a std::bad_alloc
        // from the cache map/vector ops, or a teardown-race throw from a co_await resume when the dispatcher is
        // shutting down) calls std::terminate and kills the whole app. The heavy steps already self-contain
        // (ReadPromptNavIfGrown + _NavigateAdjacentPrompt each catch internally); this wraps the remaining
        // synchronous map writes AND the suspension points so nothing on this path can ever crash the process.
        try
        {
            // (UI thread) snapshot the cache KEY (path, mtime, whether we have prompts yet) — not the list,
            // since we always navigate AFTER the refresh below.
            std::wstring path;
            int64_t mtime = 0;
            bool hadPrompts = false;
            if (const auto it = _promptNavCache.find(sessionId); it != _promptNavCache.end())
            {
                path = it->second.path;
                mtime = it->second.mtime;
                hadPrompts = !it->second.prompts.empty();
            }

            // (worker) re-read the prompt list when the transcript grew — BEFORE we navigate.
            co_await winrt::resume_background();
            std::vector<std::wstring> fresh;
            const bool refreshed = ReadPromptNavIfGrown(sessionId, path, mtime, hadPrompts, fresh);

            // (UI thread) store any refresh, then navigate with the FRESHEST prompt list (a fresh
            // position resolve happens inside _NavigateAdjacentPrompt regardless).
            co_await wil::resume_foreground(Dispatcher());
            std::vector<std::wstring> prompts;
            if (refreshed)
            {
                auto& e = _promptNavCache[sessionId];
                e.path = path;
                e.mtime = mtime;
                e.prompts = fresh;
                prompts = std::move(fresh);
            }
            else if (const auto it = _promptNavCache.find(sessionId); it != _promptNavCache.end())
            {
                prompts = it->second.prompts; // transcript unchanged -> the cached list is already current
            }
            _NavigateAdjacentPrompt(sessionId, prompts, up);
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_ScrollAdjacentPrompt");
        }
    }

    // Agentmaster (alt+up / alt+down prompt nav, SUMMARY_JUMP.md §7): the 30 s focused refresh — re-read the
    // session's sent prompts (mtime-gated) into _promptNavCache and re-resolve the summary panel's jump-icon
    // eligibility, WITHOUT navigating. Keeps the jump data in sync with a buffer that scrolls under an
    // idle-but-focused session, so the next jump (and the panel's icon dimming) is already current.
    winrt::fire_and_forget TerminalPage::_RefreshPromptNavCache(std::wstring sessionId)
    {
        auto strongThis{ get_strong() };

        // Agentmaster (extra-safe): fire_and_forget — contain any escaping exception (a cache-map bad_alloc, a
        // teardown-race resume throw; see _ScrollAdjacentPrompt) so a background refresh can never
        // std::terminate the app. RefreshJumpData re-resolves the buffer, which is already init-guarded.
        try
        {
            std::wstring path;
            int64_t mtime = 0;
            bool hadPrompts = false;
            if (const auto it = _promptNavCache.find(sessionId); it != _promptNavCache.end())
            {
                path = it->second.path;
                mtime = it->second.mtime;
                hadPrompts = !it->second.prompts.empty();
            }

            co_await winrt::resume_background();
            std::vector<std::wstring> fresh;
            const bool refreshed = ReadPromptNavIfGrown(sessionId, path, mtime, hadPrompts, fresh);

            co_await wil::resume_foreground(Dispatcher());
            if (refreshed)
            {
                auto& e = _promptNavCache[sessionId];
                e.path = path;
                e.mtime = mtime;
                e.prompts = std::move(fresh);
            }
            // Re-resolve the summary panel's jump-icon eligibility against the live buffer (a no-op if the panel
            // is closed / has no jump buttons). The position resolve is fresh; this only re-dims stale icons.
            if (const auto it = _claudeOverlays.find(sessionId); it != _claudeOverlays.end() && it->second)
            {
                it->second->RefreshJumpData();
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_RefreshPromptNavCache");
        }
    }

    // Agentmaster (alt+up / alt+down prompt nav): the UI-thread half — resolve the session's live control
    // and scroll it to the nearest off-screen prompt up/down, else play the boundary sound (no prompts /
    // no control / nothing off-screen that way).
    void TerminalPage::_NavigateAdjacentPrompt(const std::wstring& sessionId, const std::vector<std::wstring>& prompts, bool up)
    {
        if (prompts.empty())
        {
            _PlayPromptNavLimitSound();
            return;
        }
        const auto control = _ControlForSession(sessionId);
        if (!control || control.ConnectionState() == winrt::Microsoft::Terminal::TerminalConnection::ConnectionState::NotConnected)
        {
            _PlayPromptNavLimitSound();
            return;
        }
        // Agentmaster (extra-safe): the cross-ABI scroll call reads the live viewport and touches the
        // ScrollBar XAML part; an unexpected winrt::hresult_error (e.g. a not-yet-applied template's null
        // ScrollBar, or a teardown race) would otherwise unwind into the fire_and_forget caller and
        // std::terminate the app. Contain it here -- a failed navigation just plays the boundary sound.
        // (The AV path itself is already guarded inside ScrollToAdjacentConversationPrompt; this catches
        // the THROWN-exception cousins.) Logged, never silently hidden.
        try
        {
            const int idx = control.ScrollToAdjacentConversationPrompt(_PromptsToVector(prompts), up);
            // -2: stepping DOWN past the last prompt scrolled to the BOTTOM (live tail). We DID move, so no
            // boundary sound; clear any stale summary highlight (we're past the numbered prompts now).
            if (idx == -2)
            {
                if (const auto it = _claudeOverlays.find(sessionId); it != _claudeOverlays.end() && it->second)
                {
                    it->second->HighlightSummaryMessage(-1);
                }
                return;
            }
            if (idx < 0)
            {
                _PlayPromptNavLimitSound(); // no further sent prompt off-screen in that direction
                return;
            }
            // Highlight the message we landed on in this session's summary panel (if the panel is open).
            if (const auto it = _claudeOverlays.find(sessionId); it != _claudeOverlays.end() && it->second)
            {
                it->second->HighlightSummaryMessage(idx);
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_NavigateAdjacentPrompt scroll/highlight");
            _PlayPromptNavLimitSound();
        }
    }

    // Agentmaster (alt+up / alt+down prompt nav): boundary feedback — distinct from the jump chime
    // (SystemAsterisk) so "you've hit the end" reads differently. Async; winmm is already in the link.
    void TerminalPage::_PlayPromptNavLimitSound()
    {
        ::PlaySoundW(L"SystemExclamation", nullptr, SND_ALIAS | SND_ASYNC);
    }

    // Agentmaster (alt+up / alt+down prompt nav): step the focused session's view to the previous / next
    // SENT prompt that is currently off-screen. On a managed Claude session this overrides WT's default
    // alt+up/down pane-focus move; on any other tab it falls back to MoveFocus (preserving upstream
    // behavior + the GH#6129 keychord propagation when no pane is there to move to).
    void TerminalPage::_HandleAgentScrollToPrevPrompt(const winrt::Windows::Foundation::IInspectable& /*sender*/, const ActionEventArgs& args)
    {
        if (const auto sid = _FocusedPromptNavSession(); !sid.empty())
        {
            _ScrollAdjacentPrompt(sid, /*up*/ true);
            args.Handled(true);
        }
        else
        {
            args.Handled(_MoveFocus(FocusDirection::Up));
        }
    }

    void TerminalPage::_HandleAgentScrollToNextPrompt(const winrt::Windows::Foundation::IInspectable& /*sender*/, const ActionEventArgs& args)
    {
        if (const auto sid = _FocusedPromptNavSession(); !sid.empty())
        {
            _ScrollAdjacentPrompt(sid, /*up*/ false);
            args.Handled(true);
        }
        else
        {
            args.Handled(_MoveFocus(FocusDirection::Down));
        }
    }

    // Agentmaster (TAB_OVERLAY.md summary panel): the per-tab pencil button toggles the summary panel's
    // visibility, which is a GLOBAL setting (AppSettings::showSummaryPanel) so the choice is shared across
    // windows and survives restart. Mirror the treeSort / archiveSplitFraction pattern: a freshest-disk
    // read-modify-write of just this field (so a concurrent cog Save / another window can't be clobbered),
    // keep this window's in-memory copy in step, then apply it LIVE to every linked overlay in this window
    // (other already-open windows adopt it on their next launch, like treeSort).
    void TerminalPage::_ToggleSummaryPanel()
    {
        auto s = ::Agentmaster::LoadAppSettings();
        const bool next = !s.showSummaryPanel;
        s.showSummaryPanel = next;
        ::Agentmaster::SaveAppSettings(s);
        _appSettings.showSummaryPanel = next;
        for (const auto& [id, ov] : _claudeOverlays)
        {
            if (ov)
            {
                ov->SetSummaryEnabled(next);
            }
        }
    }

    // Agentmaster (TAB_OVERLAY.md summary panel): the wrap-line toggle in the panel's times bar flips
    // whether messages keep their real newlines (multi-line) or collapse to a literal "\n". Like the
    // pencil/showSummaryPanel, it is a GLOBAL setting (AppSettings::summaryPanelWrapNewlines) shared
    // across windows and persisted: a freshest-disk read-modify-write of just this field (so a concurrent
    // cog Save / another window can't be clobbered), keep this window's in-memory copy in step, then apply
    // it LIVE to every linked overlay in this window (other already-open windows adopt it on next launch).
    void TerminalPage::_ToggleSummaryWrap()
    {
        auto s = ::Agentmaster::LoadAppSettings();
        const bool next = !s.summaryPanelWrapNewlines;
        s.summaryPanelWrapNewlines = next;
        ::Agentmaster::SaveAppSettings(s);
        _appSettings.summaryPanelWrapNewlines = next;
        for (const auto& [id, ov] : _claudeOverlays)
        {
            if (ov)
            {
                ov->SetSummaryWrapNewlines(next);
            }
        }
        if (_sidePanelSummaryOverlay)
        {
            _sidePanelSummaryOverlay->SetSummaryWrapNewlines(next); // the side panel's fill-hosted overlay sits outside _claudeOverlays
        }
        _InvalidateSessionsSummaryForToggle(); // the Sessions detail renders the same box, honoring this flag
    }

    // Agentmaster (TAB_OVERLAY.md summary panel): the truncate toggle (left of the wrap toggle in the
    // panel's times bar) flips whether each message is capped — 6 lines when wrapped (7th+ -> "..."),
    // else 500 chars — or shown in full (the default). Same GLOBAL setting + freshest-disk RMW + live
    // broadcast idiom as _ToggleSummaryWrap (AppSettings::summaryPanelTruncate).
    void TerminalPage::_ToggleSummaryTruncate()
    {
        auto s = ::Agentmaster::LoadAppSettings();
        const bool next = !s.summaryPanelTruncate;
        s.summaryPanelTruncate = next;
        ::Agentmaster::SaveAppSettings(s);
        _appSettings.summaryPanelTruncate = next;
        for (const auto& [id, ov] : _claudeOverlays)
        {
            if (ov)
            {
                ov->SetSummaryTruncate(next);
            }
        }
        if (_sidePanelSummaryOverlay)
        {
            _sidePanelSummaryOverlay->SetSummaryTruncate(next); // the side panel's fill-hosted overlay sits outside _claudeOverlays
        }
        _InvalidateSessionsSummaryForToggle(); // the Sessions detail renders the same box, honoring this flag
    }

    // Agentmaster: a wrap/truncate toggle changed how the summary box renders, but the Sessions page caches
    // the RENDERED text per (id, mtime) — which now bakes the wrap/truncate flags. Drop the cache so the
    // next view re-renders with the new flags, and re-render the open detail in place if the page is up.
    // (Cheap: the cache is per-session rendered text; the re-analyze is off-thread + only for the viewed row.)
    void TerminalPage::_InvalidateSessionsSummaryForToggle()
    {
        _sessionsSummaryCache.clear();
        if (_sessionsPageVisible.load(std::memory_order_relaxed) && !_sessionsSelectedId.empty())
        {
            _ShowSessionsDetail(_sessionsSelectedId);
        }
    }

    // Agentmaster (the summary's conversation chain): the ⏮ toggle (leftmost in the panel's times bar,
    // shown only when there IS earlier history) flips whether the summary lists the WHOLE conversation —
    // the earlier sessions this one continues (a fork's parent, a plan-restart parent, a /clear
    // predecessor, a /handover origin) and the parts a /compact summarized, numbered as one with a
    // session-id separator between sessions — or only the part after the last compaction. Same GLOBAL
    // setting + freshest-disk RMW + live broadcast idiom as _ToggleSummaryWrap / _ToggleSummaryTruncate
    // (AppSettings::summaryPanelShowHistory). The Sessions page's detail box is not touched: it renders no
    // conversation chain, so this flag changes nothing there.
    void TerminalPage::_ToggleSummaryHistory()
    {
        auto s = ::Agentmaster::LoadAppSettings();
        const bool next = !s.summaryPanelShowHistory;
        s.summaryPanelShowHistory = next;
        ::Agentmaster::SaveAppSettings(s);
        _appSettings.summaryPanelShowHistory = next;
        for (const auto& [id, ov] : _claudeOverlays)
        {
            if (ov)
            {
                ov->SetSummaryShowHistory(next);
            }
        }
        if (_sidePanelSummaryOverlay)
        {
            _sidePanelSummaryOverlay->SetSummaryShowHistory(next); // the side panel's fill-hosted overlay sits outside _claudeOverlays
        }
    }

    // Agentmaster (OBSERVER.md §4/§11d): attach-or-update a registry-LESS "○ <kind> · unlinked" badge
    // on a NON-bound tab the observer classified — a shell ("pwsh" / "cmd"), a never-prompted claude
    // ("claude": correlated but no transcript id yet, §11d), or codex. Keyed by WT_SESSION (there is no
    // sessionId). If a badge already exists for the tab its kind is updated in place (so a pwsh tab
    // that becomes a claude flips pwsh -> claude); the real _AttachClaudeOverlay replaces it once a
    // claude resolves an id. Idempotent — ShowActivity skips a re-render when the kind is unchanged.
    void TerminalPage::_SetTabActivityBadge(const TerminalApp::Tab& tab, const std::wstring& wtSession, const std::wstring& kind)
    {
        if (!tab || wtSession.empty())
        {
            return;
        }
        // Tab status dot: an OBSERVED-but-unmanaged tab (pwsh / cmd / unprompted claude / codex)
        // carries a dim gray dot — same visual language as the tree/board (state color = managed,
        // dim = merely observed). Set BEFORE the overlay gate below: the dot is tab-strip chrome,
        // independent of the in-terminal HUD toggle. Re-asserted every probe tick; _SetTabAgentDot
        // is idempotent on the unchanged color. (A tab that becomes managed gets its state-colored
        // dot from the bind tail, which runs after this badge is dropped.)
        _SetTabAgentDot(tab, winrt::Windows::UI::ColorHelper::FromArgb(0x70, 0x80, 0x80, 0x80), /*dormant*/ false, /*sessionId*/ {}, L"observed"); // UI Automation reads "observed" (no session yet)
        // Tab tooltip: the unmanaged/observe twin of the managed session tooltip — "○ <kind> · unlinked"
        // over the tab's OWN title (kept, so we never regress the default tooltip's title for shell tabs).
        // Tab-strip chrome like the dot, so set BEFORE the in-terminal HUD gate below. Idempotent on the
        // Tab side (signature guard), so the per-tick probe re-assert is free.
        if (const auto impl = _GetTabImpl(tab))
        {
            const std::wstring sig = std::wstring{ L"observe\x1f" } + kind + L"\x1f" + std::wstring{ impl->Title() };
            // Sig PRE-check (the CPU fix): SetAgentToolTip's own guard discards an identical push, but the
            // card argument was still BUILT first — a per-probe-tick XAML construction per observed tab,
            // thrown away every time. Compare the hosted fingerprint before building anything.
            if (std::wstring_view{ impl->AgentToolTipSig() } != sig)
            {
                impl->SetAgentToolTip(TtBuildObserveCard(kind, std::wstring{ impl->Title() }), winrt::hstring{ sig });
            }
        }
        if (!_appSettings.showTabOverlay)
        {
            return;
        }
        if (const auto existing = _pendingOverlays.find(wtSession); existing != _pendingOverlays.end())
        {
            if (existing->second)
            {
                existing->second->ShowActivity(kind); // update the kind in place (no-op if unchanged)
            }
            return;
        }
        const auto tabImpl = _GetTabImpl(tab);
        if (!tabImpl)
        {
            return;
        }
        TerminalApp::TerminalPaneContent termContent{ nullptr };
        if (const auto rootPane = tabImpl->GetRootPane())
        {
            rootPane->WalkTree([&](auto&& pane) {
                if (termContent)
                {
                    return;
                }
                if (const auto content = pane->GetContent())
                {
                    if (const auto term = content.try_as<TerminalApp::TerminalPaneContent>())
                    {
                        termContent = term;
                    }
                }
            });
        }
        if (!termContent)
        {
            return;
        }
        auto overlay = winrt::make_self<implementation::AgentTabOverlay>();
        overlay->ShowActivity(kind);
        overlay->SetOverlayOpacities(_appSettings.tabOverlayRestOpacity, _appSettings.tabOverlayHoverOpacity); // honor the GLOBAL overlay opacities (TAB_OVERLAY.md) like a linked badge
        if (const auto impl = winrt::get_self<implementation::TerminalPaneContent>(termContent))
        {
            impl->SetAgentOverlay(overlay->Root());
            _pendingOverlays[wtSession] = overlay;
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[overlay] observe badge kind=" + kind + L" wt=" + wtSession + L"\n");
        }
    }

    // Agentmaster: reconcile a session's tab binding on a SessionStart, keyed by the STABLE
    // WT_SESSION `tabToken` (the ConPTY identity, which — unlike the Claude session id — never
    // changes for the life of a tab). Now fired for EVERY SessionStart, this one path handles:
    //   * ADOPT  — a `claude` the user typed into a `+` tab (a new, unknown id wired by the PATH
    //              shim): find the live ConPTY whose WT_SESSION == tabToken and bind a stdin
    //              injector to it, promoting it to full observe+control (Rule #3).
    //   * RE-HOME — a tab whose claude changed conversation id via the in-session `/resume` (the id
    //              changes, the tabToken does not). The same tab is found bound to an OLD id; that
    //              old id is archived (queue kept restorable) and the tab is re-pointed to the new
    //              id — even if the new id is a previously-known/archived one (which never creates a
    //              record here, so the old new-record-only adoption gate missed it).
    // Idempotent: a SessionStart for an already-bound session (every Manager-launched one) fast-
    // returns. Best-effort: a claude with no matching connection in this window stays observe-only
    // and the registry is left untouched. Runs on the UI thread (XAML walk).
    winrt::fire_and_forget TerminalPage::_AdoptExternalSession(winrt::hstring sessionId, winrt::hstring cwd, winrt::hstring tabToken)
    {
        // Agentmaster (terminate-net): the adoption lane — fired from the engine's adoption fan-out
        // (bridge/registry threads) on every SessionStart, it hops to the UI thread and does XAML bind
        // work (_BindClaudeSessionToTab: injector + overlay + title + color). An exception escaping this
        // fire_and_forget (incl. resume_foreground on a dying dispatcher at window close) would
        // std::terminate the app. The body is an awaitable IAsyncAction (_AdoptExternalSessionImpl)
        // whose exceptions propagate to this co_await (see _SweepClaudeLiveness).
        auto strongThis{ get_strong() };
        try
        {
            co_await _AdoptExternalSessionImpl(sessionId, cwd, tabToken);
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_AdoptExternalSession");
        }
    }

    winrt::Windows::Foundation::IAsyncAction TerminalPage::_AdoptExternalSessionImpl(winrt::hstring sessionId, winrt::hstring cwd, winrt::hstring tabToken)
    {
        auto strongThis{ get_strong() };
        co_await wil::resume_foreground(Dispatcher());

        if (!_sessionRegistry)
        {
            co_return;
        }

        const std::wstring id{ sessionId };

        const auto lower = [](std::wstring s) {
            for (auto& c : s)
            {
                if (c >= L'A' && c <= L'Z')
                {
                    c = static_cast<wchar_t>(c - L'A' + L'a');
                }
            }
            return s;
        };
        const std::wstring token = lower(std::wstring{ tabToken });

        // Idempotent fast path: a SessionStart for a session already bound to a live tab (and
        // carrying its overlay, when overlays are enabled) needs nothing. This is the common case —
        // every Manager-launched session re-emits SessionStart and lands here, so the reconcile is
        // a cheap no-op for them (no walk, no registry writes, no cross-window notify spam).
        if (const auto it = _claudeTabs.find(id); it != _claudeTabs.end())
        {
            if (const auto t = it->second.get())
            {
                // A badge DEFERRED for this very tab (TAB_OVERLAY.md: made at the tab's first showing, _deferredOverlays) is in
                // place too. ⚠ Counting only built badges here re-bound every never-shown tab's session on every reconcile tick
                // (0.8.0.20, 2026-12-04: ~9,800 binds a minute, the UI thread pegged after a restart): the bind defers the badge
                // again, so the session never leaves this path.
                const auto deferred = _deferredOverlays.find(id);
                const bool overlayOk = (_claudeOverlays.find(id) != _claudeOverlays.end()) ||
                                       (deferred != _deferredOverlays.end() && deferred->second.get() == t) || !_appSettings.showTabOverlay;
                if (overlayOk)
                {
                    co_return;
                }
            }
        }

        // Diagnostic: we are actually going to try to (re)bind this session to a tab (not a fast
        // no-op). Shows how many terminal tabs this window has, so a mismatch is visible in the log.
        ::Agentmaster::AppendStateLog(L"hooks.log", L"[bind-try] " + id + L" token=" + token + L" tabs=" + std::to_wstring(_tabs.Size()) + L"\n");

        if (token.empty())
        {
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[adopt] " + id + L" observe-only (no tabToken)\n");
            co_return;
        }

        // Find the live ConPTY in THIS window whose WT_SESSION == token (the STABLE tab identity).
        TerminalApp::Tab hostTab{ nullptr };
        TerminalConnection::ITerminalConnection match{ nullptr };
        for (const auto& projectedTab : _tabs)
        {
            const auto tabImpl = _GetTabImpl(projectedTab);
            if (!tabImpl)
            {
                continue;
            }
            TerminalConnection::ITerminalConnection found{ nullptr };
            tabImpl->GetRootPane()->WalkTree([&](auto&& pane) {
                if (found)
                {
                    return;
                }
                const auto content = pane->GetContent();
                if (!content)
                {
                    return;
                }
                const auto term = content.try_as<TerminalApp::TerminalPaneContent>();
                if (!term)
                {
                    return;
                }
                const auto ctrl = term.GetTermControl();
                if (!ctrl)
                {
                    return;
                }
                const auto conn = ctrl.Connection();
                if (!conn)
                {
                    return;
                }
                if (lower(::Microsoft::Console::Utils::GuidToPlainString(conn.SessionId())) == token)
                {
                    found = conn;
                }
            });
            if (found)
            {
                hostTab = projectedTab;
                match = found;
                break;
            }
        }

        // No connection in this window hosts that WT_SESSION — a claude hosted outside this app (or
        // in another window). Stay observe-only; do NOT touch the registry (avoids notify spam on
        // every other window for a session it doesn't host).
        if (!match || !hostTab)
        {
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[adopt] " + id + L" observe-only (no connection for " + token + L")\n");
            co_return;
        }

        _BindClaudeSessionToTab(hostTab, match, id, std::wstring{ cwd }, L"WT_SESSION " + token);
        co_return;
    }

    // Agentmaster: bind a Claude session id to a specific live tab + ConPTY connection — the shared
    // tail of BOTH correlation paths: WT_SESSION-tabToken hook adoption (_AdoptExternalSession) and
    // the Fleet Observer's PEB correlation table (_ObserverProbe). Runs on the UI thread. Handles the in-
    // session /resume RE-HOME (a different id already bound to this tab is archived, its Auto Testing
    // kept restorable), derives/pins the title (one-title rule, Rule #11), binds the stdin injector
    // (Rule #3: inject by sessionId), marks the session live, colors the tab per working dir (Rule
    // #12), attaches the per-tab overlay, and persists. `origin` is a human tag for the log only.
    void TerminalPage::_BindClaudeSessionToTab(const TerminalApp::Tab& hostTab,
                                               const TerminalConnection::ITerminalConnection& conn,
                                               const std::wstring& id,
                                               const std::wstring& cwd,
                                               const std::wstring& origin)
    {
        if (!_sessionRegistry || !hostTab || !conn || id.empty())
        {
            return;
        }

        // Agentmaster (duplicate conversations, OBSERVER.md §20): the belt at the chokepoint every bind path
        // passes (the observer probe, the reconcile tick's _AdoptExternalSession, hook adoption). When the last
        // survey found this tab running a conversation that ANOTHER tab hosts, binding it here would move the
        // session off the tab whose claude still runs it — the re-bind loop of 2026-10-11..14 (UI_THREAD.md
        // §12). Refuse, and log the first refusal per (session, tab); _ObserverProbeImpl forgets the pair once
        // the registry stops listing it, so a later duplicate of the same pair logs again. A tab stops being a
        // duplicate on the first survey after the host's claude exits or switches conversation, and then
        // binds normally.
        {
            std::wstring token{ ::Microsoft::Console::Utils::GuidToPlainString(conn.SessionId()) };
            for (auto& c : token)
            {
                if (c >= L'A' && c <= L'Z')
                {
                    c = static_cast<wchar_t>(c - L'A' + L'a'); // the roster / pair-key form (lowercase)
                }
            }
            if (_sessionRegistry->IsDuplicateConversationHost(id, token))
            {
                if (_duplicateConversationLogged.insert(id + L"|" + token).second)
                {
                    ::Agentmaster::AppendStateLog(L"hooks.log",
                                                  L"[adopt] " + id + L" not bound via " + origin + L": tab wt=" + token +
                                                      L" runs the same conversation as the tab that hosts it\n");
                }
                return;
            }
        }

        // RE-HOME (in-session `/resume`): if this SAME tab is currently bound to a DIFFERENT session
        // id, the conversation switched ids on a stable ConPTY. Supersede the old id — archive it
        // (its Auto Testing stays restorable) and drop its tab/overlay binding — then re-point below.
        // reHomedFromOtherId records that we did so, so the title block below does NOT let the old
        // (now-archived) conversation's still-pinned tab title bleed onto the new conversation
        // (Rule #11: each session owns its title; the new id must show ITS name, not the archived one's).
        bool reHomedFromOtherId = false;
        // Agentmaster (/clear provenance): the superseded conversation's provenance, captured for the
        // carry below. A /clear or /resume in a MANAGED tab mints the new id through the registry's
        // adoption path (an unknown SessionStart => a minimal record flagged `external`), but the
        // ConPTY did not change owner — it is still OUR launch, not a shell the user typed `claude`
        // into. Left `external`, the successor was refused by Deactivate ("adopted/external — its
        // ConPTY is the user's shell"), and the dead-tab Restart fallback (which skips external
        // records) resurrected the SUPERSEDED conversation from before the /clear instead of the one
        // the tab was actually on.
        bool supersededWasManaged = false;
        bool supersededStarted = false;
        // Agentmaster (SIDE_PANEL.md §2j): the superseded conversation's side panel PIN TO TOP stamp (0 = not pinned), read before
        // its archive below takes it away — the pin belongs to the TAB's card, so the successor carries it (the carry block).
        int64_t supersededSidePanelPin = 0;
        std::wstring supersededForLog;
        for (const auto& [oldId, weakOld] : _claudeTabs)
        {
            if (const auto t = weakOld.get(); t && t == hostTab && oldId != id)
            {
                // Agentmaster (--fork-session source-id echo BACKSTOP): if the session already bound to
                // this tab was FORKED FROM the incoming id, this "new conversation id" is actually the
                // fork's SOURCE — a `--fork-session` claude fires its first SessionStart under the source
                // id (see SessionInfo::forkParentId). It is NOT an in-session /resume; the fork keeps
                // writing its own id and every later hook lands there. Do NOT re-home (that would track
                // the inactive source and orphan the fork); keep the fork bound and retire the transient
                // source-id record. The registry guard (SessionRegistry::OnHookEvent) normally absorbs
                // this echo earlier via the eagerly-stamped tabToken; this is the defense-in-depth catch
                // for any echo that reaches the bind path anyway. (ids are canonical lowercase GUIDs.)
                if (const auto oldInfo = _sessionRegistry->Get(oldId); oldInfo && !oldInfo->forkParentId.empty() && oldInfo->forkParentId == id)
                {
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[fork-echo] kept " + oldId + L" bound; ignored source-id " + id + L" on its tab\n");
                    _sessionRegistry->Update(id, [](::Agentmaster::SessionInfo& s) { s.live = false; }); // retire the transient source-id record
                    return; // leave the fork (oldId) as the sole binding for this tab
                }
                // COPY the key first: `oldId` is a reference INTO the _claudeTabs node, and the
                // erase below frees that node — using `oldId` afterwards (the _claudeOverlays erase)
                // would hash freed memory -> AV. (Latent use-after-free; the observer's more frequent
                // re-homes exposed it.)
                const std::wstring superseded = oldId;
                if (const auto oldRec = _sessionRegistry->Get(superseded))
                {
                    supersededWasManaged = !oldRec->external; // read BEFORE the archive below (which leaves the flag untouched anyway)
                    supersededStarted = oldRec->started;
                    supersededSidePanelPin = oldRec->sidePanelPinnedAtUnixMs; // BEFORE the archive below clears it
                }
                supersededForLog = superseded;
                _sessionRegistry->SetInjector(superseded, nullptr);
                _sessionRegistry->SetPromptSubmitter(superseded, nullptr); // same lifetime as the injector (the new id re-registers below)
                _sessionRegistry->SetEnterPresser(superseded, nullptr); // DELIVERY_PLAN.md R8
                _sessionRegistry->Update(superseded, [](::Agentmaster::SessionInfo& s) {
                    s.live = false;
                    // SIDE_PANEL.md §2j: its side panel pin moves to the successor (the carry below) — the archived conversation
                    // gives it up, so resuming it later from the Sessions page brings back no second pinned card.
                    s.sidePanelPinnedAtUnixMs = 0;
                    // MESSAGING.md §21.57.8: the user's /clear or /resume left this conversation; the phone's messages that still
                    // wait in ITS queue stay with it (they are never sent into the new one) and become LEFT OVER: runner prompts
                    // that go only if this conversation is resumed with its runner on.
                    ::Agentmaster::MarkRemotePromptsLeftOver(s.queue);
                });
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[rehome] " + superseded + L" -> " + id + L" (same tab, new conversation id)\n");
                // Nav audit: a TAB SWAPPED its bound session id (claude switched conversation in place
                // — /clear, or /resume into another conversation; a /compact never lands here, it keeps
                // the id). Surface it in the [nav] trail so "my tab is suddenly a different session" is
                // followable, not just inferable from the deeper [rehome] line. The old id is archived
                // (its Auto Testing stays restorable).
                ::Agentmaster::LogNav(L"tab-swap " + ::Agentmaster::ShortId(superseded) + L" -> " + ::Agentmaster::ShortId(id) + L" (same tab; claude switched conversation \x2014 /clear or /resume)");
                _claudeTabs.erase(superseded);
                _claudeOverlays.erase(superseded);
                _deferredOverlays.erase(superseded); // Agentmaster (PRESSURE_POINTS.md item 4, stage 2): a badge not made yet goes too
                reHomedFromOtherId = true; // the tab's pinned text is `superseded`'s title — don't bleed it onto `id`
                break; // one tab hosts one session
            }
        }

        // Agentmaster (/clear provenance carry): the successor of a MANAGED conversation on this same
        // ConPTY is managed too — provenance belongs to the ConPTY (whose launch we own), not to the
        // conversation id. Clear `external` so Restart / Deactivate / the dormant-dot rules treat it
        // like the conversation it replaced, and carry `started` (same live connection) so the status
        // dot seeded below never flashes the half-hollow "dormant" ring for a running claude. Only
        // this direction: a successor of an EXTERNAL predecessor stays external (that ConPTY is the
        // user's own shell), and a first bind with nothing superseded changes nothing.
        if (reHomedFromOtherId && supersededWasManaged)
        {
            bool flipped = false;
            _sessionRegistry->Update(id, [supersededStarted, &flipped](::Agentmaster::SessionInfo& s) {
                if (s.external)
                {
                    s.external = false;
                    flipped = true;
                }
                if (supersededStarted)
                {
                    s.started = true;
                }
            });
            if (flipped)
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[rehome] " + id + L" inherits MANAGED provenance from " + supersededForLog + L" (same ConPTY \x2014 not an adopted shell)\n");
            }
        }

        // Agentmaster (SIDE_PANEL.md §2j — the side panel's PIN TO TOP carry): the user pinned the TAB's card, so when the tab
        // switches conversation (a /clear, a /resume, a /handover-here's in-place successor — all land here) the successor keeps
        // the card's pin, at the same place among the pins: the newer of its own stamp (a /resume back to a conversation that
        // was pinned when it closed) and the superseded one's (SidePanelPinAfterRehome). Managed or adopted alike — the card is
        // the same either way. Without it a pinned tab's card fell out of the pinned group at every /clear.
        if (reHomedFromOtherId && ::Agentmaster::IsSidePanelPinStamp(supersededSidePanelPin))
        {
            _sessionRegistry->Update(id, [supersededSidePanelPin](::Agentmaster::SessionInfo& s) {
                s.sidePanelPinnedAtUnixMs = ::Agentmaster::SidePanelPinAfterRehome(s.sidePanelPinnedAtUnixMs, supersededSidePanelPin);
            });
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[rehome] " + id + L" keeps the side panel pin of " + supersededForLog + L" (same tab)\n");
        }

        // Agentmaster (SESSION_NOTES.md §5 — the NOTE carry): the user wrote the note about the work in THIS TAB, so when the tab
        // switches conversation (a /clear, an in-session /resume, /handover-here's in-place successor — all land here) the
        // successor keeps it: COPIED, text and stamp, when the successor has no note of its own (a /resume back to a
        // conversation that has one keeps that one). The predecessor keeps its copy, so resuming it later from the Sessions
        // page still shows its note. A new TAB (a fork, a /handover successor) starts without one — that is not this path.
        // Contained (Rule #18): a failed copy costs the successor its note, never the bind.
        if (reHomedFromOtherId && !supersededForLog.empty())
        {
            try
            {
                const auto previous = ::Agentmaster::GetSessionNote(supersededForLog);
                if (!previous.text.empty() && ::Agentmaster::GetSessionNote(id).text.empty())
                {
                    if (::Agentmaster::SetSessionNote(id, previous.text, previous.atUnixMs))
                    {
                        ::Agentmaster::AppendStateLog(L"hooks.log", L"[rehome] " + id + L" keeps the note of " + supersededForLog + L" (same tab)\n");
                    }
                    else
                    {
                        ::Agentmaster::AppendStateLog(L"hooks.log", L"[rehome] " + id + L" could not take the note of " + supersededForLog + L" (the session store refused the write)\n");
                    }
                }
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"_BindClaudeSessionToTab: the note carry");
            }
        }

        // Agentmaster (TAB_TRAIL.md — the tab trail): a stop is a TAB the user looked at, so when the tab switches conversation
        // its stops follow it to the new id; and a shell tab whose claude is bound for the first time (an adopted `claude`)
        // turns its shell stops into this session's. Both noexcept.
        if (reHomedFromOtherId && !supersededForLog.empty())
        {
            _TabTrailNoteSessionRekey(supersededForLog, id);
        }
        else if (!reHomedFromOtherId)
        {
            _TabTrailNoteShellAdopted(hostTab, id);
        }

        // Give the card a readable title from its working dir if it has none.
        const std::wstring ttl = ::Agentmaster::DeriveSessionTitle(cwd);
        _sessionRegistry->Update(id, [&ttl](::Agentmaster::SessionInfo& s) {
            if (s.title.empty())
            {
                s.title = ttl;
                // OBSERVER.md §21: remember that nobody CHOSE this title — a `/branch`'s SessionStart(source "fork") arriving
                // after this bind may still replace it with the fork title (SessionRegistry::OnHookEvent), never a rename.
                s.titleDerivedAtBind = ttl;
            }
        });

        // Bind the id to this tab — full observe+control (Rule #3: inject by sessionId).
        const auto connection = conn;
        _sessionRegistry->SetInjector(id, [connection](const std::wstring& text) {
            const auto* begin = reinterpret_cast<const char16_t*>(text.data());
            connection.WriteInput(winrt::array_view<const char16_t>{ begin, begin + text.size() });
        });
        // Agentmaster (DELIVERY.md §11 / PENDING_INPUT.md §9): the SUBMITTER + the VERIFIED PRESSER,
        // in lockstep with the injector — this window owns the control, so only it can read the box
        // or block the keyboard. The bind path used to register the injector ALONE, which silently
        // routed every adopted/re-homed session's sends through the registry's raw no-submitter
        // fallback: no draft swap AND (post-R4) no fill→verify→CR — exactly the unprotected shape
        // Incident 3 proved fatal. One protection contract for launched and adopted sessions alike.
        _sessionRegistry->SetPromptSubmitter(id, [weakThis{ get_weak() }](const ::Agentmaster::PromptSubmission& submission) -> bool {
            const auto self = weakThis.get();
            return self ? self->_AcceptPromptSubmission(submission) : false; // gone => not accepted; the caller rolls back (Rule #4)
        });
        _sessionRegistry->SetEnterPresser(id, [weakThis{ get_weak() }](const std::wstring& pressId, const std::wstring& promptId, const std::wstring& promptText) {
            if (const auto self = weakThis.get())
            {
                self->_PressEnterForWatchedPrompt(pressId, promptId, promptText);
            }
        });
        _claudeTabs[id] = winrt::make_weak(hostTab);
        _sessionRegistry->Update(id, [](::Agentmaster::SessionInfo& s) {
            s.live = true; // running in a tab we control now (covers /resume to a previously-archived id)
        });

        // One-title rule (Rule #11) — give the tab THIS session's own title:
        //   * Normal adopt/move bind: a name the user already gave the tab wins — mirror the tab's
        //     runtime text into the registry; otherwise pin the tab to the managed/derived name.
        //   * In-session `/resume` re-home (reHomedFromOtherId): the tab's runtime text is still the
        //     SUPERSEDED (now-archived) conversation's pinned title. It must NOT bleed onto the new
        //     conversation — that one owns its identity: its prior managed title if it had one, else
        //     the cwd-derived ttl set above (DeriveSessionTitle is never empty, so the else-branch pin
        //     always fires). Skip the tab-text-wins mirror and pin the tab to the new id's title,
        //     flipping the strip from the archived name to the new one.
        // Either way `id` is now in _claudeTabs, so later renames sync via _SyncClaudeTitleFromTab.
        if (const auto impl = _GetTabImpl(hostTab))
        {
            const std::wstring tabText{ impl->GetTabText() };
            if (!tabText.empty() && !reHomedFromOtherId)
            {
                _sessionRegistry->Update(id, [&tabText](::Agentmaster::SessionInfo& s) { s.title = tabText; });
            }
            else if (const auto s = _sessionRegistry->Get(id); s && !s->title.empty())
            {
                _SetClaudeTabTextPinned(impl, winrt::hstring{ s->title }); // pinned: registry->tab, no write-back
            }
        }
        _ApplySessionTabColor(hostTab, id, cwd); // mode-aware tab color (per-dir / individual / inferred)
        _AttachClaudeOverlay(hostTab, id); // per-tab "link badge" overlay (TAB_OVERLAY.md)
        // Tab status dot: managed now — seed the strip dot from the session's current state (the
        // engine-init registry observer keeps it live from here on). A re-homed restored tab whose
        // claude hasn't started yet (started=false, not external) seeds the half-hollow dormant dot;
        // the liveness tick reconciles started from ConnectionState() within one cadence.
        if (const auto s = _sessionRegistry->Get(id))
        {
            _SetTabAgentDot(hostTab, AgentStatusColorFor(s->state), !s->started && !s->external, id, AgentStateWord(s->state));
        }
        _TrackSessionStarted(id); // Agentmaster (eager-init): clear the dormant flag once this control's connection starts
        _RefreshTabFavoriteCrown(id); // FAVORITES.md: show the gold crown if this session is starred
        _RefreshTabTags(id); // bookmark tags: show the session's bookmark badges on bind/adopt/re-home
        _RefreshTabNote(id); // SESSION_NOTES.md §4b: the note glyph after the title (a re-home's carried note included)
        _UpdateTabAgentToolTip(hostTab, id, /* swapWhileOpen */ false, /* kickSummary */ false); // tab tooltip: replace any "○ … unlinked" observe tooltip with the rich managed HEADER card (the transcript analyze waits for a real hover — a restore binding many tabs must not burst parses)
        _ArmTabAgentToolTipHover(hostTab); // LAZY tooltip: from here on the card rebuilds on hover, not per tick/notify
        ::Agentmaster::PersistFleetNow(); // SESSIONS_STORE.md §4.4: a bind / re-key is critical (both ids, one commit)
        ::Agentmaster::AppendStateLog(L"hooks.log", L"[adopt] " + id + L" bound via " + origin + L"\n");
    }

    // Agentmaster: the scanner's interval liveness sweep, marshaled onto THIS window's UI thread
    // (the ConnectionState read + XAML tab walk are UI-thread-only, so the plain-C++ scanner can't
    // do it itself — it just TICKS this probe on its slow cadence). Walk this window's claude tabs;
    // any whose hosting ConPTY connection has reached Closed — the claude.exe exited (crashed with
    // no SessionEnd, ran `/exit`, or a clean SessionEnd that only set state=Done) — is archived in
    // place: flip the record to Archived (live=false), unbind its stdin injector, drop the
    // sessionId->tab mapping, and persist. The (now-dead) tab is LEFT for the user to read/close;
    // the session leaves the Triage Board and lists under "Archived", restorable via `claude
    // --resume`. No confirm dialog — the process is already gone (unlike the user-initiated archive
    // seam). Best-effort + idempotent: a tab with no terminal, or any live terminal, is left alone.
    winrt::fire_and_forget TerminalPage::_SweepClaudeLiveness()
    {
        // Agentmaster (terminate-net): a fire_and_forget must never let an exception escape — that
        // std::terminates the app (the _RefreshPromptNavCache / _ScrollAdjacentPrompt idiom). This UI-lane
        // sweep touches cross-ABI control state (ConnectionState()) + the registry; the body runs as an
        // awaitable IAsyncAction (_SweepClaudeLivenessImpl) whose exceptions PROPAGATE to this co_await
        // (unlike a fire_and_forget's, which terminate), so the catch contains them.
        auto strongThis{ get_strong() };
        try
        {
            co_await _SweepClaudeLivenessImpl();
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_SweepClaudeLiveness");
        }
    }

    winrt::Windows::Foundation::IAsyncAction TerminalPage::_SweepClaudeLivenessImpl()
    {
        auto strongThis{ get_strong() };
        co_await wil::resume_foreground(Dispatcher());

        if (!_sessionRegistry || _claudeTabs.empty())
        {
            co_return;
        }

        // Agentmaster (SESSION_NOTES.md §4b): the cross-window belt of the tab NOTE markers — a note edited in another window
        // (or on a surface that does not repaint this window's tabs) moved the process-wide notes epoch; one atomic load per
        // tick while nothing changed. noexcept (contained and logged inside).
        _RefreshAllTabNotesIfChanged();

        // Collect first, mutate after — never erase from _claudeTabs while iterating it.
        std::vector<std::wstring> dead;
        for (const auto& [id, weakTab] : _claudeTabs)
        {
            const auto tab = weakTab.get();
            if (!tab)
            {
                continue; // weak_ref already lapsed (tab fully torn down) — the close path owns it
            }
            const auto tabImpl = _GetTabImpl(tab);
            if (!tabImpl)
            {
                continue;
            }
            // LAZY tab tooltip (the CPU fix): the sweep no longer BUILDS anything — it only self-heals the
            // hover ARM for any tab that entered _claudeTabs without passing the bind funnel (a
            // window-restored dormant tab, a re-home). Already-armed = one bool probe per tab per tick.
            // The card itself (and its "ago" line) is built fresh at hover time, which is strictly more
            // current than the old per-sweep rebuild ever was — and costs zero while nobody hovers.
            _ArmTabAgentToolTipHover(tab);
            // The session's OWN connection WT_SESSION (== its tabToken, kept current by hooks + the
            // observer). When known, judge liveness by THIS session's connection specifically — NOT "any
            // terminal in the tab" — so a Claude pane closed/dead beside a still-live shell sibling (a
            // user split) is archived instead of lingering live=true (the sibling kept anyAlive true,
            // so the old rule never fired -> the card lingered until the WHOLE tab died).
            // The token alone (UI_THREAD.md §10a #4): this sweep reads no other field, and a full Get per tab per
            // tick copied each record's prompt-queue history (~2 ms/s of the release UI thread at 555 tabs).
            // An unknown id reads empty, exactly like the null Get it replaces.
            std::wstring sessionWt = _sessionRegistry->GetTabToken(id);
            for (auto& c : sessionWt)
            {
                if (c >= L'A' && c <= L'Z')
                {
                    c = static_cast<wchar_t>(c - L'A' + L'a');
                }
            }
            bool sawTerminal = false;
            bool anyAlive = false;
            bool foundSessionConn = false;
            bool sessionConnAlive = false;
            // Agentmaster (eager-init / "started" reconcile): has this session's control left
            // ConnectionState::NotConnected (claude actually running) vs. live-but-dormant? Prefer the
            // session's OWN connection (tabToken match); fall back to "any control started" when we
            // can't pinpoint it. Reconciled into SessionInfo::started below (change-gated, so a steady
            // re-assert is free) — the half-hollow dot + "Activate" gates read it.
            bool anyStarted = false;
            bool sessionStarted = false;
            tabImpl->GetRootPane()->WalkTree([&](auto&& pane) {
                const auto content = pane->GetContent();
                if (!content)
                {
                    return;
                }
                const auto term = content.try_as<TerminalApp::TerminalPaneContent>();
                if (!term)
                {
                    return;
                }
                const auto ctrl = term.GetTermControl();
                if (!ctrl)
                {
                    return;
                }
                sawTerminal = true;
                // < Closed == NotConnected / Connecting / Connected / Closing -> still alive.
                const auto connState = ctrl.ConnectionState();
                const bool alive = connState < TerminalConnection::ConnectionState::Closed;
                const bool startedThis = connState != TerminalConnection::ConnectionState::NotConnected;
                anyAlive = anyAlive || alive;
                anyStarted = anyStarted || startedThis;
                if (!sessionWt.empty())
                {
                    if (const auto cc = ctrl.Connection())
                    {
                        std::wstring wt = ::Microsoft::Console::Utils::GuidToPlainString(cc.SessionId());
                        for (auto& c : wt)
                        {
                            if (c >= L'A' && c <= L'Z')
                            {
                                c = static_cast<wchar_t>(c - L'A' + L'a');
                            }
                        }
                        if (wt == sessionWt)
                        {
                            foundSessionConn = true;
                            sessionConnAlive = alive;
                            sessionStarted = startedThis;
                        }
                    }
                }
            });
            // Reconcile the dormant/started flag. Prefer the pinpointed session connection; else use
            // "any control started". Skip (leave the flag as-is) when we couldn't read any terminal, so
            // an unreadable tab never spuriously flips a started session back to dormant.
            if (foundSessionConn)
            {
                _sessionRegistry->SetStarted(id, sessionStarted);
            }
            else if (sawTerminal)
            {
                _sessionRegistry->SetStarted(id, anyStarted);
            }
            bool isDead;
            if (!sessionWt.empty() && sawTerminal)
            {
                // We can pinpoint THIS session's connection: dead iff its pane is GONE from the tab
                // (closed — e.g. a closePane on one pane of a split) or its connection reached Closed
                // (claude exited). A live sibling pane no longer protects it.
                isDead = !foundSessionConn || !sessionConnAlive;
            }
            else
            {
                // No tabToken yet (a just-launched session before its first hook/observe) -> fall back to
                // the original rule: archive only a tab we positively saw a dead terminal in, with no
                // still-live terminal. (Never archive a tab whose content we couldn't read.)
                isDead = sawTerminal && !anyAlive;
            }
            // Agentmaster (deactivate unbind fix — now the BELT): NEVER archive a fully-DORMANT tab — one
            // where every control sits on a NotConnected connection (anyStarted == false, so nothing is
            // running). A DEACTIVATED session is parked exactly this way (a never-initialized control on a
            // never-started resume connection, pid=0), as is a window-restored tab not yet entered. There
            // is no live claude to have DIED, so the strict "pane gone -> dead" arm above
            // (foundSessionConn==false) must not fire here. The ROOT cause of that arm firing — the Fleet
            // Observer re-stamping tabToken off the dying OLD connection through the not-yet-republished
            // roster — is closed at the source now (SessionRegistry::RetireHostToken drops the closing
            // claude's observations and hooks); this guard stays for any other way a dormant record's token
            // can go stale. Archiving a parked tab sets live=false, clears the injector, and ERASES it from
            // _claudeTabs (below) -> the tab UNBINDS: _ClaudeSessionForTab / _DuplicateTab stop recognizing
            // it, so a fork lands in %USERPROFILE% as a default-profile PowerShell and focusing it shows the
            // pwsh host, not the session (the 2026-08-26 deactivate -> "all tabs became a powershell
            // terminal" bug). A GENUINE crash leaves the connection Closed (startedThis==true -> anyStarted
            // true), so this never shields a real death; and restored-dormant tabs (empty tabToken) already
            // took the safe else-branch.
            if (isDead && !anyStarted)
            {
                isDead = false;
            }
            if (isDead)
            {
                dead.push_back(id);
            }
        }

        if (dead.empty())
        {
            _MaybeParkIdleTabForLowRam(); // AGENT_MANAGER.md "The low-RAM park": the usual path (no dead tab) - see the sweep's end
            co_return;
        }
        for (const auto& id : dead)
        {
            // Tab status dot: clear it BEFORE dropping the _claudeTabs entry — the sweep leaves the
            // dead tab open for the user to read, and the registry-observer path can't reach it
            // after the map erase (its Update bounce would land on a map miss).
            if (const auto deadIt = _claudeTabs.find(id); deadIt != _claudeTabs.end())
            {
                if (const auto t = deadIt->second.get())
                {
                    _SetTabAgentDot(t, std::nullopt, /*dormant*/ false, /*sessionId*/ {}, /*stateWord*/ {}); // the dot AND its accessible facts go
                    if (const auto ti = _GetTabImpl(t))
                    {
                        ti->ClearAgentToolTip(); // revert the dead tab to the default tooltip
                    }
                }
            }
            _sessionRegistry->Update(id, [](::Agentmaster::SessionInfo& s) {
                s.live = false;
                // PENDING_INPUT.md §5: the draft is deliberately KEPT. The dead claude's input box is
                // gone, so this record is the ONLY copy of an unsent message — archiving must not be
                // the erasure ("persist and load on startup the message"; Rule #16's never-lose
                // spirit). The frozen pendingInputUnixMs marks it a stale MEMORY for display, and a
                // later resume revalidates: the new claude's empty box debounce-clears it honestly.
            });
            _sessionRegistry->SetInjector(id, nullptr);
            _sessionRegistry->SetPromptSubmitter(id, nullptr); // PENDING_INPUT.md §9 — same lifetime as the injector
            _sessionRegistry->SetEnterPresser(id, nullptr); // DELIVERY_PLAN.md R8 — same lifetime as the submitter
            _claudeTabs.erase(id);
            _claudeOverlays.erase(id); // drop the per-tab overlay (detaches its registry observer)
            _deferredOverlays.erase(id); // Agentmaster (PRESSURE_POINTS.md item 4, stage 2): a badge not made yet goes too
            _pendingClearStreak.erase(id); // PENDING_INPUT.md: drop the debounce counter with the tab
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[liveness] dead -> archived " + id + L"\n");
        }
        // SESSIONS_STORE.md §4.4: the archives above are critical — committed now (the changed records only).
        ::Agentmaster::PersistFleetNow();
        // AGENT_MANAGER.md "The low-RAM park": LAST, after every erase above, because a park swaps a tab's pane and
        // re-stamps its record - never while this sweep walks _claudeTabs. Throttled inside (one RAM read per 30 s per
        // window, nothing at all while the setting is off). noexcept.
        _MaybeParkIdleTabForLowRam();
        co_return;
    }

    // Agentmaster (PENDING_INPUT.md): once per scanner tick, read the BOTTOM of each bound, started
    // CLAUDE session's terminal buffer and detect an UNSENT draft in Claude's input box — the
    // bottom-most ❯ line wrapped by ── rules (PendingInput.h). This is the ONE session fact hooks can
    // never carry: they fire on SUBMIT, but a draft is by definition not yet submitted, so the only
    // way to know a tab holds an unsent message is to read the rendered buffer. Strictly READ-ONLY —
    // a transient draft FACT, never SessionState (Rule #7/#13). BACKGROUND (unfocused) tabs are scanned
    // too — the whole point is to notice a draft left in a tab the user switched away from.
    //
    // The (debounced) draft is committed via SetPendingInput, which NOTIFIES on the empty<->non-empty
    // FLIP — that drives the Triage-Board card's "3 dots" pulse (it rebuilds on the notify) and, cross-
    // window, every other window's board. THIS window's tab-strip pulse is driven directly here
    // (_SetTabPending — we hold the tab), every tick + idempotently, so a re-homed tab re-asserts. The
    // flip is logged ([pending]). CLEAR DEBOUNCE (eager show / lazy hide): a non-empty read shows the
    // dots immediately; an empty read only CLEARS after kPendingClearConfirmTicks consecutive empty
    // scans, so a single mid-repaint frame (Claude's Ink TUI redraws the box constantly) can't flicker
    // the indicator off. UI thread (the only place a control's buffer is readable).
    // Agentmaster (SPARK CROWN — the cache-warm hint): re-evaluate ServerCacheStillWarm for every session
    // this window hosts and drive its tab-strip glow + embers. This has to be POLLED rather than pushed:
    // warmth BEGINS on an event (a turn's hook / the observer's transcript enrichment) but ENDS on a
    // CLOCK — nothing fires when the ~5-minute window lapses — so a push-only indicator would stay lit
    // forever on an abandoned tab. The scanner's ~2.5s tick is far finer than a minutes-long window, so
    // the hint appears within one tick of a prompt and clears within one tick of going cold.
    // Deliberately its own sweep rather than a rider on _ScanPendingInput: that scan's early-outs are
    // draft-specific (it skips a Codex session and any tab whose control hasn't STARTED), whereas warmth
    // is pure registry + clock and is meaningful for a dormant window-restored tab too — resuming such a
    // conversation inside the window genuinely does reuse the cached prefix.
    winrt::fire_and_forget TerminalPage::_ScanCacheWarmTabs()
    {
        // Agentmaster (terminate-net): an exception escaping a fire_and_forget is std::terminate, so the
        // body is an awaitable IAsyncAction whose exceptions propagate to this co_await (see
        // _SweepClaudeLiveness).
        auto strongThis{ get_strong() };
        try
        {
            co_await _ScanCacheWarmTabsImpl();
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_ScanCacheWarmTabs");
        }
    }

    winrt::Windows::Foundation::IAsyncAction TerminalPage::_ScanCacheWarmTabsImpl()
    {
        auto strongThis{ get_strong() };
        co_await wil::resume_foreground(Dispatcher());
        if (!_sessionRegistry || _claudeTabs.empty())
        {
            co_return;
        }
        // The SAME normalization the Triage-Board card applies (0 -> 5), so the tab strip and the card can
        // never disagree about how long a cache stays warm.
        const uint32_t cacheMin = _appSettings.serverCacheMinutes ? _appSettings.serverCacheMinutes : 5;
        const int64_t now = TtNowMs();
        // Snapshot the ids first — never resolve tabs/controls while iterating _claudeTabs.
        std::vector<std::wstring> ids;
        ids.reserve(_claudeTabs.size());
        for (const auto& [id, weakTab] : _claudeTabs)
        {
            ids.push_back(id);
        }
        // UI_THREAD.md §19: one folder-color snapshot for the whole pass, read at the first warm tab (most passes have
        // few or none), instead of a dir-colors.json stat and a copy of its whole color list per warm tab.
        std::optional<::Agentmaster::DirColorIndex> dirColors;
        for (const auto& id : ids)
        {
            // The card list's lean copy (UI_THREAD.md §10a #4, §19): ServerCacheStillWarm reads live, kind, state and the
            // turn stamps, the spark color the color fields — never the queue or the transcript texts, the costliest
            // parts of a copy (GetWithoutQueue still copied the texts for every tab, every ~2.5 s).
            const auto info = _sessionRegistry->GetForCards(id);
            if (!info)
            {
                continue;
            }
            TerminalApp::Tab hostTab{ nullptr };
            if (const auto it = _claudeTabs.find(id); it != _claudeTabs.end())
            {
                hostTab = it->second.get();
            }
            if (!hostTab)
            {
                continue;
            }
            // ServerCacheStillWarm itself gates on live + Claude + a real API-turn signal, so a Codex tab,
            // an archived session and a never-prompted launch all fall out here as "cold" with no extra
            // check — the one predicate owns the whole decision (SessionModels.h).
            const bool warm = ::Agentmaster::ServerCacheStillWarm(*info, cacheMin, now);
            std::optional<winrt::Windows::UI::Color> sparkColor;
            if (warm)
            {
                if (!dirColors)
                {
                    dirColors = ::Agentmaster::LoadDirColorIndex();
                }
                sparkColor = _CacheWarmSparkColorForTab(hostTab, *info, &*dirColors);
            }
            _SetTabCacheWarm(hostTab, warm, sparkColor);
        }
        co_return;
    }

    winrt::fire_and_forget TerminalPage::_ScanPendingInput()
    {
        // Agentmaster (terminate-net): the inner per-control ReadPendingInputDraft is already try/caught,
        // but the surrounding UI-thread work (_SetTabPending / _PendingDotsColorForTab / registry) is not —
        // an exception escaping this fire_and_forget would std::terminate. The body is an awaitable
        // IAsyncAction (_ScanPendingInputImpl) whose exceptions propagate to this co_await (see
        // _SweepClaudeLiveness).
        auto strongThis{ get_strong() };
        try
        {
            co_await _ScanPendingInputImpl();
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_ScanPendingInput");
        }
    }

    winrt::Windows::Foundation::IAsyncAction TerminalPage::_ScanPendingInputImpl()
    {
        auto strongThis{ get_strong() };
        co_await wil::resume_foreground(Dispatcher());
        if (!_sessionRegistry || _claudeTabs.empty())
        {
            co_return;
        }
        // Snapshot the ids first — never read controls while iterating _claudeTabs.
        std::vector<std::wstring> ids;
        ids.reserve(_claudeTabs.size());
        for (const auto& [id, weakTab] : _claudeTabs)
        {
            ids.push_back(id);
        }
        constexpr int kPendingClearConfirmTicks = 2; // consecutive empty reads required to CLEAR (anti-flicker)
        // UI_THREAD.md §19: one folder-color snapshot for the whole pass, read at the first tab that shows the dots,
        // instead of a dir-colors.json stat and a copy of its whole color list for every such tab (GetDirColor).
        std::optional<::Agentmaster::DirColorIndex> dirColors;
        const auto passDirColors = [&dirColors]() -> const ::Agentmaster::DirColorIndex* {
            if (!dirColors)
            {
                dirColors = ::Agentmaster::LoadDirColorIndex();
            }
            return &*dirColors;
        };
        for (const auto& id : ids)
        {
            // The card list's lean copy (UI_THREAD.md §19): this pass reads kind, the draft (pendingInput, kept) and the
            // color fields, never the queue or the transcript texts. The full Get it made for every tab of every window,
            // every ~2.5 s, copied each session's whole queue history.
            const auto info = _sessionRegistry->GetForCards(id);
            if (!info || info->kind != ::Agentmaster::AgentKind::Claude)
            {
                _pendingClearStreak.erase(id);
                continue; // Codex's TUI has no ❯ input box — only Claude is monitored in v1
            }
            // Agentmaster (PENDING_INPUT.md §9): a DRAFT SWAP is holding this session's box right now.
            // Mid-swap the box is deliberately empty — that is the whole point — so letting this scan
            // observe it would run the clear debounce down and ERASE the very draft the swap is
            // carrying for the user (and drop the "3 dots" for a second). The swap re-records the
            // draft itself when it finishes; until then, leave every pending-input fact alone.
            if (_draftSwapsInFlight.count(id) != 0)
            {
                continue;
            }
            // This session's tab (for the local tab-strip pulse) — a weak_ref in _claudeTabs.
            TerminalApp::Tab hostTab{ nullptr };
            if (const auto it = _claudeTabs.find(id); it != _claudeTabs.end())
            {
                hostTab = it->second.get();
            }
            // Agentmaster (PENDING_INPUT.md §10): a restore RE-FILL is armed/in flight for this
            // session. The freshly resumed box is EMPTY until the pump types the remembered draft
            // back in — letting the clear debounce observe those first empty reads would erase the
            // very memory the re-fill is about to deliver (and a read landing mid-paste could commit
            // a half-filled body as the draft). Drive the dots from the memory (the NotConnected
            // branch's rule below) and leave every stored fact + the streak alone until the pump
            // resolves the entry (verified / refused / abandoned); the next tick then revalidates
            // against the live box as usual. The §11 FORK CARRY rides the same entry map, so a fork
            // whose copied prompt is still being typed (piece by piece) is held exactly the same way —
            // its SEEDED memory drives the dots, and no half-typed box is ever recorded as its draft.
            if (_pendingDraftRestores.count(id) != 0)
            {
                if (hostTab)
                {
                    const bool restoredPending = !info->pendingInput.empty();
                    std::optional<winrt::Windows::UI::Color> dotsColor;
                    if (restoredPending)
                    {
                        dotsColor = _PendingDotsColorForTab(hostTab, *info, passDirColors());
                    }
                    _SetTabPending(hostTab, restoredPending, dotsColor);
                }
                continue;
            }
            const auto control = _ControlForSession(id);
            // The buffer exists only once the control has STARTED (left NotConnected). A dormant
            // window-restored tab has no claude running -> no LIVE draft readable. Leave the stored
            // draft + streak untouched so a momentarily-unreadable tab doesn't drop a real pending
            // state — but DO drive the tab-strip dots from the stored value: a RESTORED record may
            // carry a persisted draft MEMORY (PENDING_INPUT.md §5), and this branch is the only one
            // that runs before the tab first starts. Once the tab starts, the live read below either
            // confirms it or the clear debounce honestly erases it (claude never restores its own
            // input box across a restart).
            if (!control || control.ConnectionState() == TerminalConnection::ConnectionState::NotConnected)
            {
                // R5: a dormant tab has no box to have a state — record Unknown so a stale
                // NoBox/MenuOpen from before the restart-swap/teardown can't keep holding advances.
                _sessionRegistry->SetPendingBoxState(id, ::Agentmaster::InputBoxState::Unknown);
                if (hostTab)
                {
                    const bool restoredPending = !info->pendingInput.empty();
                    std::optional<winrt::Windows::UI::Color> dotsColor;
                    if (restoredPending)
                    {
                        dotsColor = _PendingDotsColorForTab(hostTab, *info, passDirColors());
                    }
                    _SetTabPending(hostTab, restoredPending, dotsColor);
                }
                continue;
            }
            std::wstring draft;
            auto boxState = ::Agentmaster::InputBoxState::Unknown;
            try
            {
                const auto h = control.ReadPendingInputDraft();
                draft.assign(h.c_str(), h.size());
                // R5: the verdict of the SAME cached scan (a second view over one mutation-gated
                // read — ~free in steady state). Recorded beside the draft so the pure deciders
                // (DecideAdvance's hold, DecideEnterRetry's refusal) see what the screen shows.
                boxState = static_cast<::Agentmaster::InputBoxState>(control.ReadPendingInputBoxState());
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"_ScanPendingInput read (skip tab)");
                continue; // a control torn down mid-tick — skip it
            }
            _sessionRegistry->SetPendingBoxState(id, boxState);

            // Clear debounce: decide what the registry should hold THIS tick.
            std::wstring effectiveDraft;
            if (!draft.empty())
            {
                _pendingClearStreak.erase(id);
                effectiveDraft = draft; // a real draft takes effect immediately
            }
            else if (info->pendingInput.empty())
            {
                effectiveDraft.clear(); // already clear; nothing to do
            }
            else if (++_pendingClearStreak[id] >= kPendingClearConfirmTicks)
            {
                _pendingClearStreak.erase(id);
                effectiveDraft.clear(); // empty confirmed over consecutive scans -> CLEAR
            }
            else
            {
                effectiveDraft = info->pendingInput; // keep showing during the confirm window
            }

            // Commit (SetPendingInput notifies only on the boolean flip — appear/clear) + drive the
            // local tab-strip pulse every tick (idempotent).
            const bool textChanged = info->pendingInput != effectiveDraft; // pre-set snapshot vs committed
            const bool flipped = _sessionRegistry->SetPendingInput(id, effectiveDraft);
            const bool hasPending = !effectiveDraft.empty();
            if (textChanged && hasPending)
            {
                // Paste placeholders ("[Pasted text #N +M lines]" / "[...Truncated ...]") resolve to
                // their real paste-cache file OFF-THREAD (content-anchored + arithmetic-verified,
                // PendingPaste.h) and land quietly on the record; no markers clears a stale annotation
                // synchronously (cheap pure scan).
                if (::Agentmaster::FindPasteMarkers(effectiveDraft).empty())
                {
                    _sessionRegistry->SetPendingPasteRefs(id, L"");
                }
                else
                {
                    _ResolvePendingPasteRefsFor(id, effectiveDraft);
                }
            }
            // Agentmaster (PENDING_INPUT.md §8c): mirror the draft into the DURABLE PER-SESSION store
            // — "if the observer finds out there was a change then empty the cache or upsert the cache
            // in the per session persistence". This is the ONE seam that writes it (the same seam that
            // already knows a change happened), so the fleet record and the per-session file can never
            // disagree about what a session's unsent message is. The registry stays AUTHORITATIVE; the
            // store is the copy that survives the fleet record being dropped and is readable by id
            // alone. The write (and the paste EXPANSION it does first) happens off-thread.
            if (textChanged)
            {
                if (!hasPending)
                {
                    // "Empty the cache." Deliberately NOT throttled: a clear is rare (turn cadence) and
                    // it is the correctness-relevant half — a stale stored draft would keep being
                    // offered for a message the user already sent.
                    _pendingDraftStoreMs.erase(id);
                    _PersistSessionDraft(id, std::wstring{});
                }
                else
                {
                    // "Upsert the cache." Throttled PER SESSION at the same ~10s as the sessions.json
                    // drift save above (the draft moves per keystroke; the durable copy only has to stay
                    // within a throttle window of the live box), so one busy session cannot starve
                    // another's.
                    const int64_t nowMs = TtNowMs();
                    auto& lastStoreMs = _pendingDraftStoreMs[id];
                    if (nowMs - lastStoreMs >= 10000)
                    {
                        lastStoreMs = nowMs;
                        _PersistSessionDraft(id, effectiveDraft);
                    }
                }
            }
            if (textChanged && hasPending && !flipped)
            {
                // A text-only edit is QUIET (no notify), so the PERSISTED draft would otherwise freeze
                // at its appear-flip snapshot — the staleness the [pending] log already exhibits must
                // not leak into the on-disk memory (PENDING_INPUT.md §5). The registry marks such an
                // edit for the fleet store anyway (SetPendingInput → the writer's 250-ms commit,
                // SESSIONS_STORE.md §4.3); this throttled critical commit is the belt that keeps the
                // durable copy within ~10s of the live box even when the writer thread is behind, and
                // the teardown/close archive persists once more, so a graceful exit always lands the
                // final text. It commits only the records marked dirty (never the whole fleet).
                const int64_t nowMs = TtNowMs();
                if (nowMs - _pendingDraftSaveMs >= 10000)
                {
                    _pendingDraftSaveMs = nowMs;
                    ::Agentmaster::PersistFleetNow();
                }
            }
            else if (flipped)
            {
                _pendingDraftSaveMs = TtNowMs(); // the flip notify just autosaved — restart the window
            }
            if (hostTab)
            {
                // Contrast-pick the "3 dots" color from the tab's CURRENT effective header background
                // (_PendingDotsColorForTab), so the dots are never invisible: the LIGHT pending color on a
                // dark background, the DARK one on a light one. The background is the per-dir tab color
                // (Rule #12) AS RENDERED — which SHIFTS with the selected/unselected state (an unfocused
                // colored tab draws at 30% over the dark tab row, much darker than its full color), so the
                // dots re-pick on a focus change too (also refreshed eagerly from _OnTabSelectionChanged).
                // Only computed when actually showing (cleared tabs don't need it).
                std::optional<winrt::Windows::UI::Color> dotsColor;
                if (hasPending)
                {
                    dotsColor = _PendingDotsColorForTab(hostTab, *info, passDirColors());
                }
                _SetTabPending(hostTab, hasPending, dotsColor);
            }
            if (flipped)
            {
                if (!hasPending)
                {
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[pending] " + ::Agentmaster::ShortId(id) + L" cleared\n");
                    // PENDING_INPUT.md §2c: the box emptied (the prompt was sent or discarded), so no paste in
                    // the journal can back a placeholder any more — prune it, or an OLD same-length paste could
                    // later be assigned to a NEW placeholder whose own paste went unrecorded (a drag-dropped
                    // text). Only a CONFIRMED clear lands here (the 2-tick debounce), and a §9 swap's deliberate
                    // mid-send empty box never does (this scan skips a session while its swap is in flight).
                    _sessionRegistry->ClearPasteJournal(id);
                }
                else
                {
                    auto firstLine = effectiveDraft.substr(0, effectiveDraft.find(L'\n'));
                    if (firstLine.size() > 80)
                    {
                        firstLine = firstLine.substr(0, 80) + L"...";
                    }
                    // Diagnostic: the leading code points (hex) of the draft. If an EMPTY box ever still
                    // appears as "pending" (a cursor/placeholder glyph the detector didn't strip), this
                    // names the exact culprit char from the log — no extra deploy needed to diagnose.
                    std::wstring cp;
                    for (size_t i = 0; i < firstLine.size() && i < 6; ++i)
                    {
                        wchar_t b[8];
                        ::swprintf(b, 8, L"%04X ", static_cast<unsigned>(firstLine[i]));
                        cp += b;
                    }
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[pending] " + ::Agentmaster::ShortId(id) + L" draft (chars=" + std::to_wstring(effectiveDraft.size()) + L" cp: " + cp + L"): " + firstLine + L"\n");
                }
            }
        }
        co_return;
    }

    // Agentmaster (PENDING_INPUT.md §2b): resolve a draft's paste placeholders to their real
    // paste-cache file. DETACHED background work — the whole cache read (~hundreds of small files)
    // must never ride the UI thread, and nothing after the hop touches UI state: the registry
    // (thread-safe, captured by value) takes the annotation QUIETLY (SetPendingPasteRefs drops it if
    // the draft meanwhile cleared, so a late resolve can't resurrect a sent message's annotation),
    // and the log line is the observability. Terminate-net: the whole body is inside the try.
    winrt::fire_and_forget TerminalPage::_ResolvePendingPasteRefsFor(std::wstring sessionId, std::wstring draft)
    {
        const auto registry = _sessionRegistry; // by-value shared_ptr — safe past page teardown
        try
        {
            co_await winrt::resume_background();
            if (!registry)
            {
                co_return;
            }
            auto refs = ::Agentmaster::ResolvePendingPasteRefs(draft);
            if (refs.empty())
            {
                co_return; // no markers (raced an edit) — nothing to record
            }
            registry->SetPendingPasteRefs(sessionId, refs);
            std::wstring oneLine = refs;
            for (auto& c : oneLine)
            {
                if (c == L'\n')
                {
                    c = L';';
                }
            }
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[pending] " + ::Agentmaster::ShortId(sessionId) + L" paste-refs: " + oneLine + L"\n");
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_ResolvePendingPasteRefsFor");
        }
    }

    // Agentmaster (PENDING_INPUT.md §8c): write a session's unsent draft into the DURABLE PER-SESSION
    // store (session-store/<sid>.json), or CLEAR it when `draft` is empty. DETACHED background work
    // for two reasons: the paste expansion below reads the whole paste-cache directory, and no state
    // write belongs on the UI thread. Nothing after the hop touches UI state — the registry is
    // thread-safe (captured by value, so this is safe past page teardown) and the store is an atomic
    // per-file write.
    //
    // ORDERING GUARD (the SetPendingPasteRefs idiom): the registry — not this coroutine's argument —
    // is the authority on what the session's draft IS. Two writes for one session can be in flight
    // (a drift, then a clear a tick later), and the background hops give no ordering, so a late upsert
    // could otherwise resurrect a draft the user already sent. Each write therefore re-reads the
    // registry and proceeds ONLY while it still agrees with what we were asked to persist; the loser
    // drops, and the winner's own write is already queued.
    //
    // PASTE EXPANSION (the user's choice: store the FULL content): a draft that reads
    // "[Pasted text #3 +258 lines]" on screen is not the whole prompt, so before storing, the markers
    // are resolved against the paste-cache (ExpandPendingDraftPastes — content-anchored,
    // all-or-refuse). A REFUSED expansion stores the rendered text instead: the store's job is to not
    // lose the memory, and a placeholder-bearing draft is still the honest record of what was typed
    // (§9's "never re-type a placeholder" rule governs FILLING a box, not remembering a draft). A
    // marker-free draft costs one scan and no cache IO.
    winrt::fire_and_forget TerminalPage::_PersistSessionDraft(std::wstring sessionId, std::wstring draft)
    {
        const auto registry = _sessionRegistry; // by-value shared_ptr — safe past page teardown
        try
        {
            co_await winrt::resume_background();
            if (!registry || sessionId.empty())
            {
                co_return;
            }
            const auto current = registry->Get(sessionId);
            if (!current || current->pendingInput != draft)
            {
                co_return; // superseded (or the record is gone) — the newer write owns the store
            }
            if (draft.empty())
            {
                if (!::Agentmaster::SetStoredSessionDraft(sessionId, L"", 0))
                {
                    // A failed CLEAR is the one that matters: a stale draft would keep being offered.
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[persist-fail] " + ::Agentmaster::ShortId(sessionId) + L" stored draft clear failed\n");
                }
                co_return;
            }
            std::wstring text = draft;
            int expanded = 0;
            // PENDING_INPUT.md §2c: resolve against this session's PASTE JOURNAL first — current Claude Code
            // writes its paste-cache only at SUBMIT time, so for an unsent draft the journal is the only place
            // a fresh paste's content exists. LIVE policy (this is the live box being mirrored): a mid-line
            // placeholder nothing backs is a typed quote and stays as written; the cache is read only when the
            // journal can't answer. A refusal keeps the rendered text (the store never loses the memory).
            if (!::Agentmaster::FindDraftPlaceholders(draft).empty())
            {
                const auto plan = ::Agentmaster::ResolvePendingDraftCarry(draft, registry->PasteJournal(sessionId), /*unresolvedMidLineIsLiteral*/ true);
                const int blocks = plan.fromJournal + plan.fromCache;
                if (plan.complete && blocks > 0)
                {
                    if (auto full = ::Agentmaster::DraftCarryExpandedText(plan); !full.empty())
                    {
                        text = std::move(full);
                        expanded = blocks;
                    }
                }
            }
            if (!::Agentmaster::SetStoredSessionDraft(sessionId, text, TtNowMs()))
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[persist-fail] " + ::Agentmaster::ShortId(sessionId) + L" stored draft write failed\n");
                co_return;
            }
            if (expanded > 0)
            {
                // Only the INTERESTING write is logged (a routine upsert rides the scan cadence and
                // would be noise): the stored value materially differs from what is on screen, so say
                // so — this is why the persisted draft is longer than the box's.
                ::Agentmaster::AppendStateLog(L"hooks.log",
                                              L"[pending] " + ::Agentmaster::ShortId(sessionId) + L" stored draft: expanded " +
                                                  std::to_wstring(expanded) + L" paste(s), chars=" + std::to_wstring(text.size()) +
                                                  L" (rendered " + std::to_wstring(draft.size()) + L")\n");
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_PersistSessionDraft");
        }
    }

    // Agentmaster (COMMANDS.md §5 — the over-budget /handover delivery): inject a spawned
    // successor's FULL handover document through the ConPTY stdin as ONE bracketed paste, once
    // its claude has actually STARTED. The commandline tier caps at the CreateProcessW ceiling;
    // the stdin pipe has none — this pump is what makes "never truncate the message" hold for
    // arbitrarily large documents. Ticked by the scanner's liveness probe (~2.5s) alongside
    // _ScanPendingInput; steady state with no pending injections is one empty-map check.
    // SELF-MARSHALS to the UI thread (the _ScanPendingInput fire_and_forget + Impl idiom): the
    // probe fires on the SCANNER thread while _HandleCommandHandover writes the map on the UI
    // thread — the map is UI-thread-only state (and the standby lane below reads the tab's
    // TermControl, which is UI-affine).
    //
    // Per pending entry (successor sessionId -> the queued prompt carrying the document):
    //   * session gone/archived, or the prompt no longer Pending (delivered by the scheduler's
    //     deferred-send under a non-Off autorunner, or the user's manual Send-now) -> drop the
    //     entry (the queue is the single source of truth; this map is only the auto-trigger);
    //   * not yet started (SessionInfo.started — the control initialized and Start() ran; a
    //     pre-Connected WriteInput is SILENTLY dropped by ConPTY, so injecting earlier would
    //     lose the text and strand a phantom Sent) -> wait;
    //   * started -> after a short settle (kHandoverInjectSettleMs — lands the paste closer to
    //     the TUI's raw-mode init, fewer Enter-retries; the submit CR is backed by the
    //     scheduler's Enter-retry watchdog regardless), deliver via the Send-now recipe: mark
    //     Sent -> Inject(BuildPromptSubmission(text)) -> roll back to Pending on failure (Rule
    //     #4 — never a phantom Sent). Echo dedup marks it consumed when the UserPromptSubmit
    //     lands, exactly like any other flight prompt.
    //   * give-up deadline (kHandoverInjectDeadlineMs): stop auto-trying — the prompt stays
    //     Pending in the queue (visible in Auto Testing, Send-now-able), logged. Never lost.
    //
    // The STANDBY lane (COMMANDS.md §5b — /handover-standby; an entry whose standbyText is
    // non-empty): FILL, don't send — Inject(BuildPromptFill(text)), the bracketed paste with NO
    // submit CR, so the briefing sits in the successor's input box one Enter away. No echo ever
    // confirms a fill (nothing is submitted), so delivery is VERIFIED by reading the input box
    // itself (ControlCore::ReadPendingInputDraft — the PENDING_INPUT.md primitive, legal here
    // because the pump marshals to the UI thread):
    //   * before the first fill, a box already holding ANY text means the user is typing — hold
    //     off entirely (never append to a human draft; the deadline caps the wait);
    //   * after a fill, a NON-EMPTY box == verified (logged; the §6b delete-after arms HERE, and
    //     only here — an unverified draft always leaves its briefing file on disk);
    //   * a box still EMPTY after kStandbyVerifyMs means the TUI ate the paste pre-raw-mode (the
    //     Enter-retry gotcha's text-eaten sibling) — re-fill, at most kStandbyMaxAttempts times,
    //     then give up (file kept, logged);
    //   * the user DRIVING the session means hands off immediately, file kept (we cannot tell
    //     "sent our draft" from "our fill was eaten and they typed their own", so never delete).
    //     The gate is the pure StandbySessionTakenOver latch, checked in BOTH phases: a turn in
    //     flight NOW (state off Idle/WaitingForInput), or proof one EVER ran
    //     (turns.lastPromptUnixMs / convLastActivityUnixMs — a fast turn submitted and COMPLETED
    //     between ticks lands the state back at rest, where the emptied box would otherwise read
    //     as an eaten paste and the pump would RE-FILL an already-delivered briefing; both
    //     signals are 0 on a fresh standby successor until a real submit).
    winrt::fire_and_forget TerminalPage::_PumpHandoverInjections()
    {
        // Terminate-net (the _SweepClaudeLiveness idiom): an exception escaping a fire_and_forget
        // IS winrt::terminate, so the body lives in an awaitable IAsyncAction whose exceptions
        // propagate to this co_await.
        auto strongThis{ get_strong() };
        try
        {
            co_await _PumpHandoverInjectionsImpl();
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_PumpHandoverInjections");
        }
    }

    winrt::Windows::Foundation::IAsyncAction TerminalPage::_PumpHandoverInjectionsImpl()
    {
        auto strongThis{ get_strong() };
        co_await wil::resume_foreground(Dispatcher());
        if (_pendingHandoverInjections.empty() || !_sessionRegistry)
        {
            co_return;
        }
        constexpr int64_t kHandoverInjectSettleMs = 1500; // post-started settle before the paste
        constexpr int64_t kHandoverInjectDeadlineMs = 10 * 60 * 1000; // stop auto-trying after 10 min (dormant tab never focused)
        constexpr int64_t kStandbyVerifyMs = 12 * 1000; // a filled draft must show in the input box within this, else re-fill
        constexpr int32_t kStandbyMaxAttempts = 2; // fills injected before giving up (file kept)
        const int64_t now = static_cast<int64_t>(::GetTickCount64());
        for (auto it = _pendingHandoverInjections.begin(); it != _pendingHandoverInjections.end();)
        {
            const std::wstring& id = it->first;
            auto& entry = it->second;
            const auto s = _sessionRegistry->Get(id);

            // ---- the STANDBY lane (fill, don't send) ----
            if (!entry.standbyText.empty())
            {
                if (!s || !s->live)
                {
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[handover-standby] " + ::Agentmaster::ShortId(id) + L" successor gone before the fill - briefing NOT typed (md kept on disk)\n");
                    it = _pendingHandoverInjections.erase(it);
                    continue;
                }
                if (now - entry.armedMs >= kHandoverInjectDeadlineMs)
                {
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[handover-standby] " + ::Agentmaster::ShortId(id) + L" gave up after 10 min " + (entry.injectedAtMs == 0 ? L"(session never started / box never free)" : L"(fill never verified)") + L" - md kept on disk\n");
                    it = _pendingHandoverInjections.erase(it);
                    continue;
                }
                if (!s->started || !_sessionRegistry->HasInjector(id))
                {
                    ++it; // claude not launched yet (a pre-Connected WriteInput silently drops) — wait
                    continue;
                }
                if (entry.startedSeenMs == 0)
                {
                    entry.startedSeenMs = now; // first tick with the session started — begin the settle
                    ++it;
                    continue;
                }
                if (now - entry.startedSeenMs < kHandoverInjectSettleMs)
                {
                    ++it;
                    continue;
                }
                // HANDS-OFF latch, BOTH phases (StandbySessionTakenOver — pure, unit-tested): the
                // user drove this session — a turn in flight NOW, or proof one EVER ran
                // (turns.lastPromptUnixMs / convLastActivityUnixMs; a fast turn submitted AND
                // completed between pump ticks lands the state back at rest, where the state
                // check alone would mistake the emptied box for an eaten paste and RE-FILL the
                // already-delivered briefing). Pre-fill it also covers a user who claimed the
                // fresh successor with their own prompt during the settle (the state-only gap:
                // the box reads empty mid-turn, and filling into a RUNNING session is exactly
                // the intrusion standby exists to avoid). Either way the session is theirs:
                // hands off permanently, and NEVER delete the file (we cannot tell "sent our
                // draft" from "fill eaten + typed their own" — the briefing stays their copy).
                if (::Agentmaster::StandbySessionTakenOver(s->state, s->turns.lastPromptUnixMs, s->convLastActivityUnixMs))
                {
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[handover-standby] " + ::Agentmaster::ShortId(id) + (entry.injectedAtMs == 0 ? L" session in use before the fill" : L" session took over before verification") + L" (a prompt ran) - hands off, md kept\n");
                    it = _pendingHandoverInjections.erase(it);
                    continue;
                }
                // Read the successor's live input box (the verification channel — UI thread).
                // R5: verdict-aware — "known" now means a PARSEABLE box was seen (Empty or Draft).
                // A NoBox/MenuOpen read (a startup modal, a menu, a mid-repaint frame) is NOT
                // "verified empty": filling into it would feed the modal/menu, and treating it as
                // empty past the verify window would re-fill blind. Wait instead (deadline-capped).
                std::wstring draft;
                bool draftKnown = false;
                if (const auto control = _ControlForSession(id))
                {
                    if (control.ConnectionState() != TerminalConnection::ConnectionState::NotConnected)
                    {
                        try
                        {
                            const auto h = control.ReadPendingInputDraft();
                            draft.assign(h.c_str(), h.size());
                            const auto st = static_cast<::Agentmaster::InputBoxState>(control.ReadPendingInputBoxState());
                            draftKnown = (st == ::Agentmaster::InputBoxState::Empty || st == ::Agentmaster::InputBoxState::Draft);
                        }
                        catch (...)
                        {
                            ::Agentmaster::AgentLogCaughtException(L"_PumpHandoverInjections standby draft read"); // torn down mid-tick — treat as unknown, wait
                        }
                    }
                }
                if (entry.injectedAtMs != 0)
                {
                    // Verify phase — a fill was injected; is it visible in the box? (The latch
                    // above already excluded every "the user drove it" case, so a non-empty box
                    // here is OUR fill.) R4 upgrade: the verify is now a CONTENT compare
                    // (VerifyFillAgainstPrompt — whitespace-tolerant, collapse-aware), not a bare
                    // "non-empty": a PARTIAL paste no longer "verifies" (it waits out the window
                    // and gives up honestly, file kept — never a blind re-fill onto partial text).
                    const auto standbyVerdict = (draftKnown && !draft.empty()) ? ::Agentmaster::VerifyFillAgainstPrompt(draft, entry.standbyText) : ::Agentmaster::FillVerify::Eaten;
                    if (standbyVerdict == ::Agentmaster::FillVerify::Verified || standbyVerdict == ::Agentmaster::FillVerify::VerifiedCollapsed)
                    {
                        ::Agentmaster::AppendStateLog(L"hooks.log", L"[handover-standby] " + ::Agentmaster::ShortId(id) + L" draft VERIFIED in the input box (chars=" + std::to_wstring(draft.size()) + L", " + (standbyVerdict == ::Agentmaster::FillVerify::Verified ? L"exact" : L"collapsed") + L") - one Enter away\n");
                        // The delivery is now secured, so the §6b delete may arm (content tier
                        // only — a pointer fill NAMES the file; setting read LIVE at verify time).
                        // CommandHandoverDeleteEffective: the scratchpad (the default) forces it off
                        // — a standby briefing written there is already outside the repo (§6c).
                        if (!entry.standbyMdPath.empty() && ::Agentmaster::CommandHandoverDeleteEffective(_appSettings))
                        {
                            _pendingHandoverDeletes[id] = PendingHandoverDelete{ entry.standbyMdPath, now };
                        }
                        it = _pendingHandoverInjections.erase(it);
                        continue;
                    }
                    if (now - entry.injectedAtMs < kStandbyVerifyMs)
                    {
                        ++it; // inside the verify window — the pending-input read lags a fill by design
                        continue;
                    }
                    if (entry.fillAttempts >= kStandbyMaxAttempts)
                    {
                        ::Agentmaster::AppendStateLog(L"hooks.log", L"[handover-standby] " + ::Agentmaster::ShortId(id) + L" draft never appeared after " + std::to_wstring(entry.fillAttempts) + L" fill(s) - giving up, md kept on disk\n");
                        it = _pendingHandoverInjections.erase(it);
                        continue;
                    }
                    if (!draftKnown)
                    {
                        ++it; // box unreadable — never re-fill blind (a duplicate paste is worse than a late one)
                        continue;
                    }
                    if (!draft.empty())
                    {
                        // R4: NON-EMPTY but UNVERIFIED past the window (a partial paste, or content
                        // the compare can't claim). Before the content-compare this "verified"; now
                        // it must neither verify NOR fall through to the re-fill (a paste onto a
                        // partial body doubles text). Give up honestly — the briefing file is kept.
                        ::Agentmaster::AppendStateLog(L"hooks.log", L"[handover-standby] " + ::Agentmaster::ShortId(id) + L" box holds text that does not verify as the briefing (chars=" + std::to_wstring(draft.size()) + L") - giving up, md kept on disk\n");
                        it = _pendingHandoverInjections.erase(it);
                        continue;
                    }
                    // Box VERIFIED empty past the window: the paste was eaten (TUI raw-mode race).
                    // Safe to re-fill — nothing of ours is in the box to duplicate.
                }
                else
                {
                    // Pre-fill phase: never type over/append to a box that already holds text —
                    // an early user draft wins, we wait for the box to clear (the deadline caps).
                    if (!draftKnown || !draft.empty())
                    {
                        ++it;
                        continue;
                    }
                }
                // Agentmaster (DELIVERY.md): a delivery/clear owns the box this tick — a fill now
                // would land inside the swap's clear/restore window. Wait a tick; the gate is
                // short-lived and expiry-bounded, and the deadline above still caps everything.
                if (_sessionRegistry->DeliveryGateHeld(id))
                {
                    ++it;
                    continue;
                }
                const bool delivered = _sessionRegistry->Inject(id, ::Agentmaster::BuildPromptFill(entry.standbyText));
                if (delivered)
                {
                    // PENDING_INPUT.md §2c: a briefing is usually big enough for claude to COLLAPSE into a
                    // "[Pasted text #1 +M lines]" — journal it so a fork (or copy) of this standby draft
                    // carries the briefing itself, not a label that would submit as junk.
                    _sessionRegistry->NotePastedText(id, entry.standbyText);
                    entry.injectedAtMs = now;
                    entry.fillAttempts += 1;
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[handover-standby] " + ::Agentmaster::ShortId(id) + L" briefing FILLED into the input box (chars=" + std::to_wstring(entry.standbyText.size()) + L", attempt " + std::to_wstring(entry.fillAttempts) + L"/" + std::to_wstring(kStandbyMaxAttempts) + L") - NOT submitted, verifying\n");
                }
                // Injector vanished mid-flight: nothing was typed — retry next tick (deadline caps).
                ++it;
                continue;
            }

            // ---- the classic paste lane (deliver + submit via the Send-now recipe) ----
            const ::Agentmaster::QueuedPrompt* prompt = nullptr;
            if (s)
            {
                for (const auto& p : s->queue)
                {
                    if (p.id == entry.promptId)
                    {
                        prompt = &p;
                        break;
                    }
                }
            }
            if (!s || !s->live || !prompt || prompt->status != ::Agentmaster::PromptStatus::Pending)
            {
                // Gone, archived, or already delivered/handled elsewhere — the map is only the
                // auto-trigger; the queue record (if any) remains the truth.
                it = _pendingHandoverInjections.erase(it);
                continue;
            }
            if (now - entry.armedMs >= kHandoverInjectDeadlineMs)
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[handover] " + ::Agentmaster::ShortId(id) + L" paste-injection gave up after 10 min (session never started) - document stays Pending in the queue (Send-now delivers it)\n");
                it = _pendingHandoverInjections.erase(it);
                continue;
            }
            if (!s->started || !_sessionRegistry->HasInjector(id))
            {
                ++it; // claude not launched yet (a pre-Connected WriteInput silently drops) — wait
                continue;
            }
            if (entry.startedSeenMs == 0)
            {
                entry.startedSeenMs = now; // first tick with the session started — begin the settle
                ++it;
                continue;
            }
            if (now - entry.startedSeenMs < kHandoverInjectSettleMs)
            {
                ++it;
                continue;
            }
            // Deliver via the Send-now recipe (mark Sent -> inject -> roll back on failure).
            std::wstring text;
            _sessionRegistry->Update(id, [&](::Agentmaster::SessionInfo& ss) {
                for (auto& p : ss.queue)
                {
                    if (p.id == entry.promptId && p.status == ::Agentmaster::PromptStatus::Pending)
                    {
                        text = p.text;
                        p.status = ::Agentmaster::PromptStatus::Sent;
                        p.sentAtUnixMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
                        p.attempts += 1;
                        p.echoed = false; // await this injection's UserPromptSubmit echo
                        p.enterRetries = 0; // fresh send -> arm the Enter-retry watch
                        p.injectedAtUnixMs = 0; // fresh send -> injection evidence pending (DELIVERY.md §12)
                        break;
                    }
                }
            });
            if (text.empty())
            {
                ++it; // raced a concurrent deliverer — re-evaluated (and likely dropped) next tick
                continue;
            }
            // Agentmaster (PENDING_INPUT.md §9): the shared send seam. A successor is normally a fresh
            // tab with an empty box, so the swap is a no-op here — but a user who started typing into
            // the new tab during the pump's settle must not have their words folded into the briefing.
            // Agentmaster (Rule #4 — SESSIONS_STORE.md §4.4): the Sent mark is committed BEFORE the paste
            // (this UI thread's NORMAL commit: a kill loses nothing; the store's writer fsyncs it at once).
            ::Agentmaster::PersistFleetNow();
            const bool delivered = _sessionRegistry->SubmitPrompt({ id, entry.promptId, text, false });
            if (delivered)
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[handover-inject] " + ::Agentmaster::ShortId(id) + L" FULL document pasted (" + std::to_wstring(text.size()) + L" chars) + submit\n");
                it = _pendingHandoverInjections.erase(it);
                continue;
            }
            // Injector vanished mid-flight (tab closing): roll back to Pending (Rule #4) and retry
            // next tick until the deadline; the entry-liveness check above drops a dead session.
            _sessionRegistry->RollbackPromptToPending(id, entry.promptId, false);
            ++it;
        }
    }

    // Agentmaster (COMMANDS.md §6b — "delete the handover file after a successful hand-off"): the
    // DEFERRED half of the opt-in delete. _HandleCommandHandover only ARMS an entry (successor id
    // -> md path); the file is removed here, on the same liveness tick as the paste pump, once the
    // successor has actually STARTED — SessionInfo.started, i.e. its ConPTY/claude really launched.
    //
    // Why deferred rather than deleted at spawn: a successor opened in a BACKGROUND tab starts
    // LAZILY (WT only builds the control on first layout, so claude.exe may not run for minutes),
    // and a launch that never comes up must leave the briefing ON DISK for the user to re-run. So:
    //   * started            -> delete (the delivery is secured: the content tier put the whole
    //                          document on the launch commandline, the paste tier parked it durably
    //                          at the front of the successor's queue);
    //   * gone / archived    -> DROP the entry WITHOUT deleting (the successor died before running
    //                          — the file is the only copy the user can act on);
    //   * past the deadline  -> give up, leave the file (logged). The deadline is the user-set
    //                          commandHandoverDeleteDeadlineMinutes (default 1440 == 24 h), NOT the
    //                          pump's fixed 10 min: the pump is racing a TUI that is either up or
    //                          not, while this waits on a HUMAN visiting a lazily-started background
    //                          tab. 0 == don't wait at all;
    //   * delete failed      -> logged, file left in place (best-effort; never blocks anything).
    // The POINTER tier never arms an entry at all (its successor's first message NAMES the file),
    // and the STANDBY lane arms only after a VERIFIED fill (the pump above). SELF-MARSHALS to the
    // UI thread like the pump — the map is UI-thread-only state written by _HandleCommandHandover.
    winrt::fire_and_forget TerminalPage::_SweepHandoverDeletes()
    {
        // Terminate-net (the _SweepClaudeLiveness idiom).
        auto strongThis{ get_strong() };
        try
        {
            co_await _SweepHandoverDeletesImpl();
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_SweepHandoverDeletes");
        }
    }

    winrt::Windows::Foundation::IAsyncAction TerminalPage::_SweepHandoverDeletesImpl()
    {
        auto strongThis{ get_strong() };
        co_await wil::resume_foreground(Dispatcher());
        if (_pendingHandoverDeletes.empty() || !_sessionRegistry)
        {
            co_return;
        }
        // Mid-flight OFF is AUTHORITATIVE: if delete-after was on when these entries armed but the
        // user has since turned it off (e.g. changed their mind while a background successor sat
        // un-started — a 24 h window gives plenty of time to), honor the CURRENT intent and drop
        // every armed delete, KEEPING the files. Only the SAFE direction is applied retroactively:
        // the reverse (turning it back ON) deliberately does NOT retro-arm already-spawned
        // successors — that stays "applies to the next handover", the arm-time gate in
        // _HandleCommandHandover / the standby pump. Read per sweep like the deadline below.
        if (!_appSettings.commandHandoverDeleteFileAfterLaunch)
        {
            for (const auto& [id, entry] : _pendingHandoverDeletes)
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[handover] " + ::Agentmaster::ShortId(id) + L" delete-after turned OFF before the successor started - md KEPT: " + entry.mdPath + L"\n");
            }
            _pendingHandoverDeletes.clear();
            co_return;
        }
        // The wait-for-the-successor budget, in the user's minutes (cog -> Commands; default 24 h).
        // Read per sweep so a Save applies to entries already armed — no restart, no re-arm. NB the
        // arm is IN-MEMORY only (this map), so the wait spans a single app RUN: a successor still
        // un-started when Agentmaster exits is NOT re-armed on the next launch, and its briefing is
        // simply KEPT (the safe direction). Durable arming would be needed to sweep across a restart.
        const uint32_t deadlineMinutes = ::Agentmaster::ClampCommandHandoverDeleteDeadlineMinutes(_appSettings.commandHandoverDeleteDeadlineMinutes);
        const int64_t kHandoverDeleteDeadlineMs = static_cast<int64_t>(deadlineMinutes) * 60 * 1000;
        const int64_t now = static_cast<int64_t>(::GetTickCount64());
        for (auto it = _pendingHandoverDeletes.begin(); it != _pendingHandoverDeletes.end();)
        {
            const std::wstring& id = it->first;
            const auto& entry = it->second;
            const auto s = _sessionRegistry->Get(id);
            if (!s || !s->live)
            {
                // The successor vanished/archived before it ever started — KEEP the briefing.
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[handover] " + ::Agentmaster::ShortId(id) + L" successor gone before start - md KEPT: " + entry.mdPath + L"\n");
                it = _pendingHandoverDeletes.erase(it);
                continue;
            }
            if (!s->started)
            {
                if (now - entry.armedMs >= kHandoverDeleteDeadlineMs)
                {
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[handover] " + ::Agentmaster::ShortId(id) + L" successor never started within " + std::to_wstring(deadlineMinutes) + L" min - md KEPT: " + entry.mdPath + L"\n");
                    it = _pendingHandoverDeletes.erase(it);
                    continue;
                }
                ++it; // still lazily-dormant (a background tab) — wait for its claude to launch
                continue;
            }
            if (::DeleteFileW(entry.mdPath.c_str()))
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[handover] deleted md after successful hand-off (successor=" + ::Agentmaster::ShortId(id) + L" started): " + entry.mdPath + L"\n");
            }
            else
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[handover] delete-after-hand-off FAILED (le=" + std::to_wstring(::GetLastError()) + L"), file left in place: " + entry.mdPath + L"\n");
            }
            it = _pendingHandoverDeletes.erase(it);
        }
    }

    // Agentmaster (PENDING_INPUT.md §10 + §11 — the ARM half of both lanes): prepare a draft for the
    // pump. The input is always the RENDERED form (paste placeholders as Claude showed them); the FILL
    // must never re-type a placeholder literally (a "[Pasted text #N +M lines]" label pasted back is
    // indistinguishable on screen from a real placeholder but submits as junk, silently dropping the
    // content behind it — the §9 draft-swap rule), so a placeholder-carrying draft is RESOLVED first
    // (ResolvePendingDraftCarry — the session's PASTE JOURNAL first, since current Claude Code writes
    // its paste-cache only at SUBMIT time; the cache as the fallback) and a refusal never arms. The
    // resolve can read the cache (real IO), so it runs OFF-THREAD; the map + registry writes land back
    // on the dispatcher (UI-thread-only state). The takeover baseline (armedUnixMs) is captured BEFORE
    // any await — it must be the launch instant, not the post-resolve one, so a prompt racing the
    // resolve still reads as "after arming" and hands the session off. Placeholder-free drafts (the
    // common case) never leave the UI thread: the arm completes synchronously inside the launch.
    //
    // The three lanes (DraftFillOrigin):
    //   * Resume (§10) — STRICT resolve (an unresolved placeholder refuses: after a restart the journal
    //     is gone, so it is most likely a real paste whose content the fill would lose), ONE fill of
    //     the expanded text (the historical, proven recipe). The memory is already on the record.
    //   * Fork (§11) — LIVE resolve (an unresolved MID-LINE placeholder is kept as literal text: the
    //     source's journal covers every real clipboard paste, so it is a typed quote), then SEED the
    //     fork's memory with the source's rendered draft (the "3 dots" show on the fork tab at once and
    //     the memory persists — a fork never visited before an app restart re-arms through §10 on
    //     reopen), JOURNAL each block under the fork (its box will show claude's own placeholders for
    //     them, which a later copy / fork-of-the-fork must resolve), and arm the PIECEWISE plan.
    //   * AutoRestart (HOOKS.md "Keep healing until it works") — the automatic restart's carry: LIVE
    //     resolve (a capture of this run's box against this run's journal, as a fork's), ONE fill of the
    //     expanded text (Resume's recipe). The restart already put the memory back on the record and in
    //     the store; the pump types it once the continued turn came to rest (TerminalPage.h, the enum).
    winrt::fire_and_forget TerminalPage::_ArmDraftRestore(std::wstring sessionId, std::wstring draft, std::vector<::Agentmaster::PasteJournalEntry> journal, DraftFillOrigin origin, std::wstring sourceId)
    {
        // Terminate-net (the _ResolvePendingPasteRefsFor idiom): the whole body is inside the try.
        auto strongThis{ get_strong() };
        try
        {
            const int64_t armedUnixMs = TtNowMs();
            const bool isFork = origin == DraftFillOrigin::Fork;
            const bool isAutoRestart = origin == DraftFillOrigin::AutoRestart;
            const auto sid8 = ::Agentmaster::ShortId(sessionId);
            ::Agentmaster::DraftCarryPlan plan;
            if (::Agentmaster::FindDraftPlaceholders(draft).empty())
            {
                // No placeholder: the draft IS its own plan — no resolve, no cache IO, no thread hop.
                plan.complete = true;
                plan.segments.push_back(::Agentmaster::DraftSegment{ ::Agentmaster::DraftSegmentKind::Typed, draft, ::Agentmaster::DraftBlockSource::None });
            }
            else
            {
                co_await winrt::resume_background();
                // The automatic restart's carry is a LIVE capture like a fork's (this run's box, this run's paste journal, which
                // holds every paste the session was given): an unresolved MID-LINE placeholder there is a typed quote, kept as
                // text. Only a restore across an app restart is strict (its journal is gone).
                plan = ::Agentmaster::ResolvePendingDraftCarry(draft, journal, /*unresolvedMidLineIsLiteral*/ isFork || isAutoRestart);
                co_await wil::resume_foreground(Dispatcher());
                if (!plan.complete)
                {
                    ::Agentmaster::AppendStateLog(L"hooks.log",
                                                  isFork ? (L"[draft-fork] " + sid8 + L" copy from " + ::Agentmaster::ShortId(sourceId) + L" REFUSED: " + plan.refusal + L" (chars=" + std::to_wstring(draft.size()) + L") - never a lossy literal re-type; the fork starts with an empty box, the source keeps its draft\n") :
                                                           (L"[draft-restore] " + sid8 + L" re-fill REFUSED: " + plan.refusal + L" (chars=" + std::to_wstring(draft.size()) + L") - never a lossy literal re-type; the memory stays display-only\n"));
                    co_return;
                }
            }
            const int expandedCount = plan.fromJournal + plan.fromCache;
            std::wstring expanded = ::Agentmaster::DraftCarryExpandedText(plan);
            if (expandedCount > 0)
            {
                // Block content came from the journal / the paste-cache, not the rendered buffer — unlike a
                // buffer-read draft it could in principle carry C0 controls (both sources are normalized, so
                // this is the belt), and an embedded ESC would terminate BuildPromptFill's bracketed paste
                // early with the remainder interpreted as keystrokes. Strip C0 except \n and \t (CR dropped ⇒
                // CRLF→LF), the same normalization ReadHandoverDocumentPrompt applies for exactly this reason.
                std::wstring clean;
                clean.reserve(expanded.size());
                for (const wchar_t c : expanded)
                {
                    if (c >= 0x20 || c == L'\n' || c == L'\t')
                    {
                        clean.push_back(c);
                    }
                }
                expanded = std::move(clean);
            }
            if (expanded.find_first_not_of(L" \t\n") == std::wstring::npos)
            {
                ::Agentmaster::AppendStateLog(L"hooks.log",
                                              isFork ? (L"[draft-fork] " + sid8 + L" copy from " + ::Agentmaster::ShortId(sourceId) + L" skipped: the draft resolved to no printable content\n") :
                                                       (L"[draft-restore] " + sid8 + L" re-fill REFUSED: expansion yielded no printable content - memory stays display-only\n"));
                co_return;
            }

            if (!isFork)
            {
                PendingDraftRestore entry{ std::move(expanded), armedUnixMs, 0, 0, 0 };
                // Resume or AutoRestart: the same single strict fill of the expanded text; the pump's wait differs (the
                // DraftFillOrigin comment in TerminalPage.h). Assigning replaces an older entry of the session — a second
                // automatic restart re-arms with what its capture read.
                entry.origin = origin;
                _pendingDraftRestores[sessionId] = std::move(entry);
                const auto& armed = _pendingDraftRestores[sessionId];
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[draft-restore] " + sid8 +
                                                                (isAutoRestart ? L" armed: the unsent draft the automatic restart carried will be typed back once the continued turn comes to rest (chars=" :
                                                                                 L" armed: remembered unsent draft will be typed back once the tab starts (chars=") +
                                                                std::to_wstring(armed.draftText.size()) + (expandedCount ? (L", " + std::to_wstring(expandedCount) + L" paste placeholder(s) expanded") : std::wstring{}) + L")\n");
                co_return;
            }

            // ---- the Fork lane (§11) ----
            std::optional<::Agentmaster::SessionInfo> fork;
            if (_sessionRegistry)
            {
                fork = _sessionRegistry->Get(sessionId);
            }
            if (!fork || !fork->live || fork->kind != ::Agentmaster::AgentKind::Claude)
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[draft-fork] " + sid8 + L" fork gone before the copy could arm - dropped (the source keeps its draft)\n");
                co_return;
            }
            if (!fork->pendingInput.empty())
            {
                // The user typed into the fork while the resolve ran — their own draft wins, never overwrite it.
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[draft-fork] " + sid8 + L" the fork's box already holds a draft of its own - the live draft wins, copy dropped\n");
                co_return;
            }
            auto pastes = ::Agentmaster::BuildDraftFillPastes(plan);
            if (pastes.empty())
            {
                co_return; // unreachable after the printable check — defensive
            }
            // SEED (see the function comment): the fork's box doesn't hold this yet, but it is exactly what
            // the pump is about to type — the scan's hold branch drives the dots from it while armed, and the
            // flip notify persists it (restart-safe through the §10 lane).
            _sessionRegistry->SetPendingInput(sessionId, draft);
            // JOURNAL the blocks under the FORK — after the fill its box shows claude's own placeholders for
            // them, and those must resolve for a later copy / fork-of-the-fork / same-run restore.
            for (const auto& seg : plan.segments)
            {
                if (seg.kind == ::Agentmaster::DraftSegmentKind::Block)
                {
                    _sessionRegistry->NotePastedText(sessionId, seg.text);
                }
            }
            PendingDraftRestore entry;
            entry.draftText = std::move(expanded);
            entry.armedUnixMs = armedUnixMs;
            entry.origin = DraftFillOrigin::Fork;
            entry.sourceId = sourceId;
            entry.fillPastes = std::move(pastes);
            const size_t pieces = entry.fillPastes.size();
            const size_t chars = entry.draftText.size();
            _pendingDraftRestores[sessionId] = std::move(entry);
            ::Agentmaster::AppendStateLog(L"hooks.log",
                                          L"[draft-fork] " + sid8 + L" armed: the unsent prompt from " + ::Agentmaster::ShortId(sourceId) +
                                              L" will be typed into the fork's box once it starts (chars=" + std::to_wstring(chars) + L", pieces=" + std::to_wstring(pieces) +
                                              (plan.placeholders > 0 ? (L", placeholders=" + std::to_wstring(plan.placeholders) + L": " + std::to_wstring(plan.fromJournal) + L" from the paste journal, " +
                                                                        std::to_wstring(plan.fromCache) + L" from the paste-cache, " + std::to_wstring(plan.keptLiteral) + L" kept as typed text") :
                                                                       std::wstring{}) +
                                              L") - never submitted\n");
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_ArmDraftRestore");
        }
    }

    // Agentmaster (PENDING_INPUT.md §11): see the header. The live read is the box AS OF THE CLICK (this
    // window hosts the source's tab); the remembered value answers for everything else — a source hosted in
    // another window (the board/tree span the fleet; ≤ one scan tick stale), a dormant tab, a closed session's
    // persisted memory. The journal copy travels with the draft so the resolve can run off-thread later.
    TerminalPage::ForkDraftCapture TerminalPage::_CaptureDraftForFork(const std::wstring& sourceId)
    {
        ForkDraftCapture capture;
        try
        {
            if (!_sessionRegistry || sourceId.empty() || !_appSettings.carryDraftOnFork)
            {
                return capture;
            }
            const auto src = _sessionRegistry->Get(sourceId);
            if (!src || src->kind != ::Agentmaster::AgentKind::Claude)
            {
                return capture; // unknown / Codex (no ❯ input box) — nothing to carry
            }
            auto pick = ::Agentmaster::PickCurrentPromptText(_ReadLiveDraftForSession(sourceId), src->pendingInput);
            if (pick.text.empty())
            {
                return capture;
            }
            capture.rendered = std::move(pick.text);
            capture.fromLive = pick.fromLive;
            capture.journal = _sessionRegistry->PasteJournal(sourceId);
        }
        catch (...)
        {
            // Rule #18. Recovery: carry nothing — the fork itself proceeds untouched.
            ::Agentmaster::AgentLogCaughtException(L"_CaptureDraftForFork");
            capture = ForkDraftCapture{};
        }
        return capture;
    }

    // Agentmaster (PENDING_INPUT.md §11): see the header.
    void TerminalPage::_CarryDraftIntoFork(const std::wstring& sourceId, const std::wstring& forkId, ForkDraftCapture capture)
    {
        if (capture.rendered.empty() || forkId.empty() || forkId == sourceId)
        {
            return; // nothing to carry, or the launch produced no fork to carry it into
        }
        ::Agentmaster::AppendStateLog(L"hooks.log",
                                      L"[draft-fork] " + ::Agentmaster::ShortId(forkId) + L" copying the unsent prompt from " + ::Agentmaster::ShortId(sourceId) +
                                          L" (" + (capture.fromLive ? L"live box" : L"remembered draft") + L", chars=" + std::to_wstring(capture.rendered.size()) +
                                          L", journal=" + std::to_wstring(capture.journal.size()) + L" paste(s))\n");
        _ArmDraftRestore(forkId, std::move(capture.rendered), std::move(capture.journal), DraftFillOrigin::Fork, sourceId);
    }

    // Agentmaster (PENDING_INPUT.md §2c): see the header. Ids are snapshotted first — never read controls
    // while iterating _claudeTabs (the _ScanPendingInput rule).
    std::wstring TerminalPage::_ClaudeSessionForContentId(uint64_t contentId)
    {
        try
        {
            std::vector<std::wstring> ids;
            ids.reserve(_claudeTabs.size());
            for (const auto& [id, weakTab] : _claudeTabs)
            {
                ids.push_back(id);
            }
            for (const auto& id : ids)
            {
                if (const auto control = _ControlForSession(id); control && control.ContentId() == contentId)
                {
                    return id;
                }
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: "no session" — the paste itself proceeds; only its journal entry is lost.
            ::Agentmaster::AgentLogCaughtException(L"_ClaudeSessionForContentId");
        }
        return {};
    }

    // Agentmaster (PENDING_INPUT.md §10 — the restore RE-FILL, pump half): TYPE a reopened
    // session's remembered unsent draft back into its fresh claude's input box once the tab
    // actually starts — the /handover-standby lane's recipe verbatim (fill, never send):
    //   * session gone/archived/not-Claude, or the setting turned off, or the memory itself was
    //     cleared elsewhere (the restart-swap's deliberate eager clear) -> drop the entry (an
    //     archived record KEEPS its memory, so a later resume re-arms from it);
    //   * not yet started (a background-restored tab starts lazily — possibly hours later; the
    //     entry is a few bytes, so unlike the standby lane there is NO pre-start deadline: the
    //     wait is on a HUMAN visiting the tab, the _SweepHandoverDeletes lesson) -> wait;
    //   * started -> a short settle (the TUI's raw-mode init), then the HANDS-OFF latch
    //     (RestoredDraftSessionTakenOver — a turn in flight now, or any prompt submitted at/after
    //     the arm instant: user, autorunner, /handover; a resumed session's HISTORY never trips
    //     it) -> hands off permanently, the memory left to honest revalidation;
    //   * pre-fill, box already holding ANY text -> the user typed their own draft into the
    //     resumed session — theirs wins, drop (the scan records the live text as the new memory);
    //   * fill = Inject(BuildPromptFill(text)) — the bracketed paste with NO submit CR — then
    //     VERIFY by reading the box back (no echo ever confirms a fill): non-empty == verified
    //     (the scan's next tick re-reads the live box and re-stamps the memory); still empty past
    //     the verify window == the TUI ate the paste pre-raw-mode -> re-fill, at most
    //     kRestoreFillMaxAttempts, then give up (memory left to revalidation, logged);
    //   * a STARTED session that never resolves (box unreadable forever) is capped by a deadline
    //     anchored at startedSeenMs, so a wedged entry can't hold the scan's revalidation off
    //     forever.
    // While an entry exists, _ScanPendingInput HOLDS the session's clear debounce (the freshly
    // resumed box is empty until this pump fills it) and drives the dots from the memory — so the
    // indicator never flickers across the restart→fill hand-off. SELF-MARSHALS to the UI thread
    // (the map is UI-thread-only state; the verify reads the tab's TermControl, which is UI-affine).
    //
    // Agentmaster (PENDING_INPUT.md §11 — the FORK CARRY rides the same pump): a Fork entry shares every
    // gate above (gone / setting — carryDraftOnFork / memory cleared / not started / settle / 10-min cap /
    // hands-off — "a prompt ran since the FORK"), then takes its own PIECEWISE branch: pre-fill, an EMPTY
    // box (deep-probe read, R5 verdict-aware) launches _DeliverDraftFillPastes, which owns the entry
    // (deliveryInFlight — the pump skips it entirely) until it hands back with the pieces it SAW land;
    // post-fill, VerifyDraftFillPastes judges the box — Verified: done; inside the verify window: wait;
    // EMPTY with nothing ever seen: claude ate the first paste, re-type from piece 1 (≤ kForkFillMaxDeliveries);
    // anything else (a box the user cleared/edited after the copy landed, foreign text, a partial copy):
    // give up and leave the box EXACTLY as it is — never type onto text we can't account for.
    winrt::fire_and_forget TerminalPage::_PumpDraftRestores()
    {
        // Terminate-net (the _SweepClaudeLiveness idiom).
        auto strongThis{ get_strong() };
        try
        {
            co_await _PumpDraftRestoresImpl();
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_PumpDraftRestores");
        }
    }

    winrt::Windows::Foundation::IAsyncAction TerminalPage::_PumpDraftRestoresImpl()
    {
        auto strongThis{ get_strong() };
        co_await wil::resume_foreground(Dispatcher());
        if (_pendingDraftRestores.empty() || !_sessionRegistry)
        {
            co_return;
        }
        constexpr int64_t kRestoreFillSettleMs = 1500; // post-started settle before the paste (the standby lane's value)
        constexpr int64_t kRestoreFillVerifyMs = 12 * 1000; // a filled draft must show in the input box within this, else re-fill
        constexpr int32_t kRestoreFillMaxAttempts = 2; // fills injected before giving up (memory left to revalidation)
        constexpr int32_t kForkFillMaxDeliveries = 2; // §11: piecewise deliveries before giving up — the one safe retry is "claude ate the first paste" (an empty box, nothing ever seen)
        constexpr int64_t kRestoreFillStartedDeadlineMs = 10 * 60 * 1000; // post-STARTED wedge cap (box unreadable forever); pre-start waits unbounded
        const int64_t now = static_cast<int64_t>(::GetTickCount64());
        for (auto it = _pendingDraftRestores.begin(); it != _pendingDraftRestores.end();)
        {
            const std::wstring& id = it->first;
            auto& entry = it->second;
            if (entry.deliveryInFlight)
            {
                ++it; // §11: a piecewise delivery owns this entry AND the box right now — touch nothing until it hands back
                continue;
            }
            const bool isFork = entry.origin == DraftFillOrigin::Fork;
            const bool isAutoRestart = entry.origin == DraftFillOrigin::AutoRestart;
            const auto s = _sessionRegistry->Get(id);
            if (!s || !s->live || s->kind != ::Agentmaster::AgentKind::Claude)
            {
                // Closed/archived before its claude ever came up (or re-keyed away). The archived
                // record KEEPS its pendingInput, so a later resume simply re-arms — nothing lost.
                // (A fork's record keeps the SEEDED memory the same way; its source never lost its own.)
                ::Agentmaster::AppendStateLog(L"hooks.log", isFork ? (L"[draft-fork] " + ::Agentmaster::ShortId(id) + L" fork gone before the copy landed - the seeded memory stays on its record (the source keeps its own draft)\n") :
                                                                     (L"[draft-restore] " + ::Agentmaster::ShortId(id) + L" session gone before the re-fill - memory kept on the record\n"));
                it = _pendingDraftRestores.erase(it);
                continue;
            }
            // The automatic restart's carry answers to no switch (the user's "Always, safely", 2026-11-25): the restart was not
            // the user's doing, and the draft it took out of the box must come back whatever the reopen setting says.
            if (!isAutoRestart && !(isFork ? _appSettings.carryDraftOnFork : _appSettings.restoreDraftOnResume))
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", isFork ? (L"[draft-fork] " + ::Agentmaster::ShortId(id) + L" copy disabled in settings while waiting - dropped (the seeded memory stays display-only)\n") :
                                                                     (L"[draft-restore] " + ::Agentmaster::ShortId(id) + L" re-fill disabled in settings while waiting - dropped (memory stays display-only)\n"));
                it = _pendingDraftRestores.erase(it);
                continue;
            }
            if (s->pendingInput.empty())
            {
                // The memory was cleared OUTSIDE this pump while armed — the restart-tab swap's
                // deliberate eager clear is the one path (the scan holds while armed). Honor it.
                ::Agentmaster::AppendStateLog(L"hooks.log", isFork ? (L"[draft-fork] " + ::Agentmaster::ShortId(id) + L" memory cleared while waiting - copy dropped\n") :
                                                                     (L"[draft-restore] " + ::Agentmaster::ShortId(id) + L" memory cleared while waiting - re-fill dropped\n"));
                it = _pendingDraftRestores.erase(it);
                continue;
            }
            if (!s->started || !_sessionRegistry->HasInjector(id))
            {
                ++it; // claude not launched yet (a pre-Connected WriteInput silently drops) — wait, unbounded (a background tab starts on a HUMAN's first visit)
                continue;
            }
            if (_forkTurnStopWatches.count(id) != 0)
            {
                // HOOKS.md "Interrupted turns": the FORK STOP WATCH owns this fork's input until the turn the fork continues
                // by itself is stopped (an Esc into a box we just filled could clear our copy, and a fill typed into a running
                // turn queues it as a message). The watch re-anchors this entry when it ends (_EndForkTurnStop), so the
                // continued turn it stopped is not read as "the user drove the fork".
                ++it;
                continue;
            }
            if (isAutoRestart)
            {
                // THE AUTOMATIC RESTART'S WAIT (HOOKS.md "Keep healing until it works"; the DraftFillOrigin comment in
                // TerminalPage.h), in place of the hands-off latch below, which would read the continuation the restart itself
                // started as "someone drives the session" and drop the draft for good:
                //  * while the restart's outcome is watched (Restarted) or its transcript read runs (Judging) — until the new
                //    claude has drawn, the pane still shows the OLD screen, whose box holds the very draft being carried, and a
                //    read then would take it for the user's own text ("the live draft wins") and drop the carry;
                //  * while the session works — the continued turn (Running) or an approval dialog: a fill typed into a running
                //    turn sits under claude's work, and an Enter there would queue it as a message;
                //  * while a delivery or a draft swap owns the box (a prompt the runner sends after the heal swaps around it).
                // The settle and the 10-minute cap restart at every such tick, so they count only the time at rest: a long
                // continuation never reads as a wedged box. A tick that finds the session working after the fill went in marks
                // the entry, so an empty box at rest is never typed into a second time (ranAfterInject).
                const auto track = _connectionLostRestarts.find(id);
                const bool watched = track != _connectionLostRestarts.end() &&
                                     (track->second.phase == ConnectionLostRestartPhase::Restarted || track->second.phase == ConnectionLostRestartPhase::Judging);
                const bool working = s->state == ::Agentmaster::SessionState::Running || s->state == ::Agentmaster::SessionState::NeedsApproval;
                const bool boxOwned = _sessionRegistry->DeliveryGateHeld(id) || _draftSwapsInFlight.count(id) != 0;
                if (watched || working || boxOwned)
                {
                    if (entry.injectedAtMs != 0 && (working || boxOwned))
                    {
                        entry.ranAfterInject = true;
                    }
                    entry.startedSeenMs = now;
                    ++it;
                    continue;
                }
            }
            if (entry.startedSeenMs == 0)
            {
                entry.startedSeenMs = now; // first tick with the session started — begin the settle
                ++it;
                continue;
            }
            if (now - entry.startedSeenMs >= kRestoreFillStartedDeadlineMs)
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", std::wstring{ isFork ? L"[draft-fork] " : L"[draft-restore] " } + ::Agentmaster::ShortId(id) + L" gave up 10 min after start " + (entry.injectedAtMs == 0 ? L"(box never readable)" : L"(fill never verified)") + L" - memory left to revalidation\n");
                it = _pendingDraftRestores.erase(it);
                continue;
            }
            if (now - entry.startedSeenMs < kRestoreFillSettleMs)
            {
                ++it;
                continue;
            }
            // HANDS-OFF latch (RestoredDraftSessionTakenOver — pure, unit-tested): a turn in flight
            // NOW, or any prompt submitted at/after the ARM instant (the user typed+sent their own,
            // the autorunner consumed a queued plan on the reopened session, a /handover fired).
            // Either way the session is owned: hands off permanently — re-typing an old draft into
            // a session someone is driving is exactly the intrusion the standby contract forbids.
            // The memory is left to the scan's honest revalidation (it clears within ~5s unless the
            // live box actually holds text).
            // (A FORK is the latch's easy case: a fresh record — no prompt stamp — whose own transcript
            // does not exist until its first turn, so nothing but a real submit after the fork trips it.)
            // (The AUTOMATIC RESTART's carry never takes this latch: its restart always starts a turn, so the
            // latch would always trip. Its own wait above stands in for it, and "the live draft wins" below
            // still gives the user's own text the box.)
            if (!isAutoRestart && ::Agentmaster::RestoredDraftSessionTakenOver(s->state, s->turns.lastPromptUnixMs, s->convLastActivityUnixMs, entry.armedUnixMs))
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", isFork ? (L"[draft-fork] " + ::Agentmaster::ShortId(id) + (entry.injectedAtMs == 0 ? L" fork in use before the copy" : L" fork took over before verification") + L" (a prompt ran since the fork) - hands off, memory left to revalidation\n") :
                                                                     (L"[draft-restore] " + ::Agentmaster::ShortId(id) + (entry.injectedAtMs == 0 ? L" session in use before the re-fill" : L" session took over before verification") + L" (a prompt ran since the resume) - hands off, memory left to revalidation\n"));
                it = _pendingDraftRestores.erase(it);
                continue;
            }
            if (isFork)
            {
                // ---- §11: the PIECEWISE lane. The box is read FRESH through the deep probe (a fill can render
                // taller than the scan's 120-row window) and verdict-aware (R5): only a PARSEABLE box
                // (Empty/Draft) is known — a startup modal / an open menu / an unreadable control waits.
                const auto [probeState, box] = _ReadInputBoxProbeForSession(id, kSendVerifyProbeRows);
                const bool boxKnown = probeState == static_cast<int32_t>(::Agentmaster::InputBoxState::Empty) ||
                                      probeState == static_cast<int32_t>(::Agentmaster::InputBoxState::Draft);
                const auto fid8 = ::Agentmaster::ShortId(id);
                if (entry.injectedAtMs == 0)
                {
                    if (!boxKnown)
                    {
                        ++it; // still settling / a modal is up — wait (the started-deadline caps)
                        continue;
                    }
                    if (!box.empty())
                    {
                        // The user typed into the fork before the copy landed — theirs wins, permanently
                        // (the scan records it as the fork's memory on its next tick).
                        ::Agentmaster::AppendStateLog(L"hooks.log", L"[draft-fork] " + fid8 + L" the fork's box already holds text - the live draft wins, copy dropped\n");
                        it = _pendingDraftRestores.erase(it);
                        continue;
                    }
                    if (_sessionRegistry->DeliveryGateHeld(id) || _draftSwapsInFlight.count(id) != 0)
                    {
                        ++it; // a delivery / swap / clear owns the box this tick — the gate is short-lived + expiry-bounded
                        continue;
                    }
                    entry.deliveryInFlight = true; // claimed NOW (synchronously) — the next tick can never launch a second delivery
                    _DeliverDraftFillPastes(id, 0);
                    ++it;
                    continue;
                }
                // Verify phase — a delivery ran; judge what the box shows now.
                const auto check = boxKnown ? ::Agentmaster::VerifyDraftFillPastes(box, entry.fillPastes) : ::Agentmaster::DraftFillCheck{};
                if (boxKnown && check.verdict == ::Agentmaster::DraftFillVerdict::Verified)
                {
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[draft-fork] " + fid8 + L" draft COPIED + VERIFIED in the fork's input box (chars=" + std::to_wstring(box.size()) + L", pieces=" + std::to_wstring(entry.fillPastes.size()) + L", from " + ::Agentmaster::ShortId(entry.sourceId) + L") - one Enter away, the same prompt as the source\n");
                    it = _pendingDraftRestores.erase(it);
                    continue; // the scan re-reads the live box next tick and records it as the fork's memory
                }
                if (now - entry.injectedAtMs < kRestoreFillVerifyMs || !boxKnown)
                {
                    ++it; // a slow render is never mistaken for a lost paste; an unreadable box is never acted on
                    continue;
                }
                if (check.verdict == ::Agentmaster::DraftFillVerdict::Eaten && entry.observedPieces == 0 && entry.fillAttempts < kForkFillMaxDeliveries)
                {
                    // The one safe retry: the box is EMPTY and no piece was ever seen in it — claude ate the
                    // first paste before its input was ready. Empty box ⇒ cursor at its start ⇒ re-typing
                    // from piece 1 can neither duplicate nor misplace anything.
                    if (_sessionRegistry->DeliveryGateHeld(id) || _draftSwapsInFlight.count(id) != 0)
                    {
                        ++it;
                        continue;
                    }
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[draft-fork] " + fid8 + L" the copy never appeared (claude ate the first paste) - re-typing from piece 1 (delivery " + std::to_wstring(entry.fillAttempts + 1) + L"/" + std::to_wstring(kForkFillMaxDeliveries) + L")\n");
                    entry.deliveryInFlight = true;
                    _DeliverDraftFillPastes(id, 0);
                    ++it;
                    continue;
                }
                // Anything else is NOT ours to fix: a box the user emptied or edited after the copy landed
                // (observedPieces > 0), foreign text, a copy that stopped part-way, or the retry budget spent.
                // Leave the box EXACTLY as it is — never type onto text we can't account for.
                const wchar_t* why = check.verdict == ::Agentmaster::DraftFillVerdict::Eaten ?
                                         (entry.observedPieces > 0 ? L"the box was emptied after the copy landed" : L"the copy never appeared") :
                                         (check.verdict == ::Agentmaster::DraftFillVerdict::Partial ? L"the box holds only part of the copy" : L"the box holds text that does not match the copy");
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[draft-fork] " + fid8 + L" " + why + L" (chars=" + std::to_wstring(box.size()) + L", seen=" + std::to_wstring(entry.observedPieces) + L"/" + std::to_wstring(entry.fillPastes.size()) + L" pieces, deliveries=" + std::to_wstring(entry.fillAttempts) + L") - giving up, the box is left as it is\n");
                it = _pendingDraftRestores.erase(it);
                continue;
            }
            // Read the session's live input box (the verification channel — UI thread).
            // R5: verdict-aware, like the standby lane — only a PARSEABLE box (Empty/Draft) counts
            // as known; a NoBox/MenuOpen (a startup modal, a menu) waits rather than reading as
            // "verified empty" (a re-fill into a modal would feed IT, not the box).
            std::wstring draft;
            bool draftKnown = false;
            if (const auto control = _ControlForSession(id))
            {
                if (control.ConnectionState() != TerminalConnection::ConnectionState::NotConnected)
                {
                    try
                    {
                        const auto h = control.ReadPendingInputDraft();
                        draft.assign(h.c_str(), h.size());
                        const auto st = static_cast<::Agentmaster::InputBoxState>(control.ReadPendingInputBoxState());
                        draftKnown = (st == ::Agentmaster::InputBoxState::Empty || st == ::Agentmaster::InputBoxState::Draft);
                    }
                    catch (...)
                    {
                        ::Agentmaster::AgentLogCaughtException(L"_PumpDraftRestores draft read"); // torn down mid-tick — treat as unknown, wait
                    }
                }
            }
            if (entry.injectedAtMs != 0)
            {
                // Verify phase — a fill was injected; is it visible in the box? (The latch above
                // already excluded every "the user drove it" case, so a non-empty box is OUR fill.)
                // R4 upgrade: content-compare (whitespace-tolerant, collapse-aware), not bare
                // non-empty — a partial paste must neither "verify" nor be re-filled onto.
                const auto restoreVerdict = (draftKnown && !draft.empty()) ? ::Agentmaster::VerifyFillAgainstPrompt(draft, entry.draftText) : ::Agentmaster::FillVerify::Eaten;
                if (restoreVerdict == ::Agentmaster::FillVerify::Verified || restoreVerdict == ::Agentmaster::FillVerify::VerifiedCollapsed)
                {
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[draft-restore] " + ::Agentmaster::ShortId(id) + L" draft RESTORED + VERIFIED in the input box (chars=" + std::to_wstring(draft.size()) + L", " + (restoreVerdict == ::Agentmaster::FillVerify::Verified ? L"exact" : L"collapsed") + L") - one Enter away, exactly as before the restart\n");
                    it = _pendingDraftRestores.erase(it);
                    continue; // the scan re-reads the live box next tick and re-stamps the memory
                }
                if (now - entry.injectedAtMs < kRestoreFillVerifyMs)
                {
                    ++it; // inside the verify window — the pending-input read lags a fill by design
                    continue;
                }
                if (entry.fillAttempts >= kRestoreFillMaxAttempts)
                {
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[draft-restore] " + ::Agentmaster::ShortId(id) + L" draft never appeared after " + std::to_wstring(entry.fillAttempts) + L" fill(s) - giving up, memory left to revalidation\n");
                    it = _pendingDraftRestores.erase(it);
                    continue;
                }
                if (!draftKnown)
                {
                    ++it; // box unreadable — never re-fill blind (a duplicate paste is worse than a late one)
                    continue;
                }
                if (!draft.empty())
                {
                    // R4: non-empty but UNVERIFIED past the window — a partial fill or unexplained
                    // content. Never re-fill onto it; leave the memory to the scan's honest
                    // revalidation (which will record whatever the box actually holds).
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[draft-restore] " + ::Agentmaster::ShortId(id) + L" box holds text that does not verify as the remembered draft (chars=" + std::to_wstring(draft.size()) + L") - giving up, memory left to revalidation\n");
                    it = _pendingDraftRestores.erase(it);
                    continue;
                }
                if (isAutoRestart && entry.ranAfterInject)
                {
                    // The automatic restart's carry: a turn ran (or a delivery / draft swap owned the box) after the fill went
                    // in, so an empty box now means the text was taken — sent, or cleared by the user — not eaten by a
                    // starting TUI. Typing it again could put a message the session already received back in its box.
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[draft-restore] " + ::Agentmaster::ShortId(id) + L" the box is empty after a turn ran over the carried draft (it was sent, or cleared) - not typed again\n");
                    it = _pendingDraftRestores.erase(it);
                    continue;
                }
                // Box VERIFIED empty past the window: the paste was eaten (TUI raw-mode race).
                // Safe to re-fill — nothing of ours is in the box to duplicate.
            }
            else
            {
                if (!draftKnown)
                {
                    ++it; // just-started control still settling — wait (the started-deadline caps)
                    continue;
                }
                if (!draft.empty())
                {
                    // The user already typed their OWN draft into the resumed session — theirs
                    // wins, permanently (unlike the standby lane we don't wait for the box to
                    // clear: the live text supersedes the memory, and the scan records it as the
                    // new memory on its next tick).
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[draft-restore] " + ::Agentmaster::ShortId(id) + L" box already holds text - the live draft wins, re-fill dropped\n");
                    it = _pendingDraftRestores.erase(it);
                    continue;
                }
            }
            // Agentmaster (DELIVERY.md): a delivery/clear owns the box this tick — a fill now would
            // land inside the swap's clear/restore window (an autorunner consuming the reopened
            // session's queue races this pump by design; the taken-over latch above then retires
            // the entry on ITS next pass). Wait a tick; the gate is short-lived + expiry-bounded.
            if (_sessionRegistry->DeliveryGateHeld(id))
            {
                ++it;
                continue;
            }
            const bool delivered = _sessionRegistry->Inject(id, ::Agentmaster::BuildPromptFill(entry.draftText));
            if (delivered)
            {
                // PENDING_INPUT.md §2c: a big restored draft is COLLAPSED by claude into its own "[Pasted text
                // #K +M lines]" — journal what we typed so that placeholder resolves (a later copy / fork).
                _sessionRegistry->NotePastedText(id, entry.draftText);
                entry.injectedAtMs = now;
                entry.fillAttempts += 1;
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[draft-restore] " + ::Agentmaster::ShortId(id) + L" remembered draft typed back into the input box (chars=" + std::to_wstring(entry.draftText.size()) + L", attempt " + std::to_wstring(entry.fillAttempts) + L"/" + std::to_wstring(kRestoreFillMaxAttempts) + L") - NOT submitted, verifying\n");
            }
            // Injector vanished mid-flight: nothing was typed — retry next tick (the deadline caps).
            ++it;
        }
    }

    // Agentmaster (PENDING_INPUT.md §11): the terminate-net for the piecewise delivery (see the header). An
    // exception escaping a fire_and_forget is std::terminate — the whole process. The Impl hands the box +
    // the entry back on every path it controls; this net covers a throw it could not (e.g. a dead
    // dispatcher mid-await): it un-flags the entry on the UI thread so the pump is never wedged on a
    // delivery that no longer exists. It deliberately does NOT touch the read-only lock or the box-mutex —
    // by then another swap may own them, and releasing someone else's lock is worse than a logged failure.
    // (A co_await is illegal inside a handler, hence the flag + the recovery after the try.)
    winrt::fire_and_forget TerminalPage::_DeliverDraftFillPastes(std::wstring sessionId, size_t fromIndex)
    {
        auto strongThis{ get_strong() };
        bool failed = false;
        try
        {
            co_await _DeliverDraftFillPastesImpl(sessionId, fromIndex);
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_DeliverDraftFillPastes");
            failed = true;
        }
        if (!failed)
        {
            co_return;
        }
        try
        {
            co_await wil::resume_foreground(Dispatcher());
            if (const auto e = _pendingDraftRestores.find(sessionId); e != _pendingDraftRestores.end() && e->second.deliveryInFlight)
            {
                e->second.deliveryInFlight = false;
                e->second.injectedAtMs = static_cast<int64_t>(::GetTickCount64()); // judge whatever landed after the verify window
                e->second.fillAttempts += 1;
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_DeliverDraftFillPastes recovery");
        }
    }

    // Agentmaster (PENDING_INPUT.md §11): the piecewise delivery itself — see the header for the contract.
    // Order of operations (the mail-clear's, verbatim where it applies):
    //   1. find the entry + COPY its plan (the map may rehash across the awaits below, so no reference into
    //      it survives one);
    //   2. CLAIM the box: the §9 box-mutex must be free, the engine delivery gate opens under the reserved
    //      kDeliveryGateFillTag (a concurrent SubmitPrompt then declines synchronously, and DecideAdvance
    //      holds), and the control is locked read-only (only if WE flip it — a user's own read-only stays);
    //   3. RE-CHECK the box now that it is ours: a first delivery needs it EMPTY (the user may have typed in
    //      the dispatcher hop since the pump looked — their text wins);
    //   4. per piece: revalidate the gate claim, Inject(BuildPromptFill(piece)) — NO submit CR — then poll the
    //      deep probe until the box VISIBLY changes (kDraftFillFirstPieceMs for the first piece — the
    //      readiness probe — kDraftFillPieceMs after), then one render beat; a whitespace-only piece has
    //      nothing visible to wait for and only gets the beat. A piece that never shows STOPS the delivery:
    //      nothing is ever typed past a piece we can't see (so nothing can land out of order);
    //   5. UNLOCK FIRST (the keyboard is the user's again the instant the typing is over), then close the gate
    //      (its notify re-fires any advance it held), then hand the entry back to the pump with what was typed
    //      and seen. The pump's verify phase judges the result.
    winrt::Windows::Foundation::IAsyncAction TerminalPage::_DeliverDraftFillPastesImpl(std::wstring sessionId, size_t fromIndex)
    {
        auto strongThis{ get_strong() };
        co_await wil::resume_foreground(Dispatcher());
        const auto sid8 = ::Agentmaster::ShortId(sessionId);
        // Hand the entry back to the pump: un-flag it, and when anything was typed, stamp the delivery so the
        // verify window + the retry budget apply. UI thread (the map is UI-thread-only state).
        const auto handBack = [this, &sessionId](bool typedAny, size_t seen) {
            if (const auto e = _pendingDraftRestores.find(sessionId); e != _pendingDraftRestores.end())
            {
                e->second.deliveryInFlight = false;
                if (typedAny)
                {
                    e->second.injectedAtMs = static_cast<int64_t>(::GetTickCount64());
                    e->second.fillAttempts += 1;
                    e->second.observedPieces = seen;
                }
            }
        };

        const auto found = _pendingDraftRestores.find(sessionId);
        if (!_sessionRegistry || found == _pendingDraftRestores.end())
        {
            co_return; // the entry is gone — there is nothing to hand back
        }
        const std::vector<::Agentmaster::DraftFillPaste> pastes = found->second.fillPastes;
        const std::wstring sourceId = found->second.sourceId;
        if (fromIndex >= pastes.size())
        {
            handBack(false, 0);
            co_return;
        }

        // 2. CLAIM THE BOX.
        if (_draftSwapsInFlight.count(sessionId) != 0)
        {
            handBack(false, 0); // a swap/clear holds the box this instant — the pump retries next tick
            co_return;
        }
        const std::wstring gateTag{ ::Agentmaster::kDeliveryGateFillTag };
        if (!_sessionRegistry->TryOpenDeliveryGate(sessionId, gateTag))
        {
            handBack(false, 0); // a delivery owns the box — the pump retries next tick
            co_return;
        }
        auto gateCloser = wil::scope_exit([gateRegistry = _sessionRegistry, sessionId, gateTag]() noexcept {
            try
            {
                gateRegistry->CloseDeliveryGate(sessionId, gateTag);
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"_DeliverDraftFillPastes gate close");
            }
        });
        const auto control = _ControlForSession(sessionId);
        if (!control || control.ConnectionState() == TerminalConnection::ConnectionState::NotConnected)
        {
            gateCloser.reset();
            handBack(false, 0);
            co_return;
        }
        bool wasAlreadyReadOnly = true;
        try
        {
            wasAlreadyReadOnly = control.ReadOnly();
            if (!wasAlreadyReadOnly)
            {
                control.SetReadOnly(true);
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_DeliverDraftFillPastes lock");
            wasAlreadyReadOnly = true; // never hand back a read-only we did not take
        }
        _draftSwapsInFlight[sessionId] = wasAlreadyReadOnly;

        size_t typed = fromIndex; // pieces injected so far
        size_t seen = fromIndex; // leading pieces SEEN in the box
        std::wstring stop; // why the delivery stopped early ("" == every piece typed + seen)
        try
        {
            // 3. RE-CHECK now that the box is ours. A first delivery needs a verified-EMPTY input box (R5):
            //    text means the user typed meanwhile (theirs wins); any non-box verdict means a modal or a
            //    menu surfaced in the hop — a paste there would feed IT, not the box.
            auto probe = _ReadInputBoxProbeForSession(sessionId, kSendVerifyProbeRows);
            std::wstring box = std::move(probe.second);
            if (fromIndex == 0 && !box.empty())
            {
                stop = L"the box is no longer empty (the user's own text wins)";
            }
            else if (fromIndex == 0 && probe.first != static_cast<int32_t>(::Agentmaster::InputBoxState::Empty))
            {
                stop = L"the input box is not readable as empty right now (a modal/menu?) - retried next tick";
            }
            else if (fromIndex > 0 &&
                     (probe.first != static_cast<int32_t>(::Agentmaster::InputBoxState::Draft) ||
                      ::Agentmaster::VerifyDraftFillPastes(box, pastes, fromIndex).verdict != ::Agentmaster::DraftFillVerdict::Verified))
            {
                // A resumption appends at the cursor, so it is only safe onto EXACTLY the pieces already typed.
                stop = L"the box no longer holds exactly the pieces already typed - not resuming onto it";
            }
            // 4. PER PIECE.
            for (size_t i = fromIndex; stop.empty() && i < pastes.size(); ++i)
            {
                if (!_sessionRegistry->RevalidateDeliveryGate(sessionId, gateTag))
                {
                    stop = L"lost the delivery gate";
                    break;
                }
                if (!_sessionRegistry->Inject(sessionId, ::Agentmaster::BuildPromptFill(pastes[i].text)))
                {
                    stop = L"no injector bound";
                    break;
                }
                typed = i + 1;
                const bool visible = pastes[i].block || !::Agentmaster::pending_detail::AllWhitespace(pastes[i].text);
                if (!visible)
                {
                    co_await winrt::resume_after(std::chrono::milliseconds(kDraftFillPieceGapMs));
                    co_await wil::resume_foreground(Dispatcher());
                    seen = i + 1; // nothing visible to wait for — counted once reached
                    continue;
                }
                // LANDED == the box now reads as EXACTLY pieces 1..i+1 (VerifyDraftFillPastes over that prefix) in
                // a parseable Draft box — never merely "the text changed": a mid-repaint frame reads empty or
                // box-less, and treating that as a landing would send the next paste before claude processed
                // this one (the very paste-id collision the pacing exists to prevent).
                const int64_t deadline = TtNowMs() + (i == fromIndex ? kDraftFillFirstPieceMs : kDraftFillPieceMs);
                bool landed = false;
                while (TtNowMs() < deadline)
                {
                    co_await winrt::resume_after(std::chrono::milliseconds(kDraftSwapPollMs));
                    co_await wil::resume_foreground(Dispatcher());
                    auto now = _ReadInputBoxProbeForSession(sessionId, kSendVerifyProbeRows);
                    if (now.first == static_cast<int32_t>(::Agentmaster::InputBoxState::Draft) &&
                        ::Agentmaster::VerifyDraftFillPastes(now.second, pastes, i + 1).verdict == ::Agentmaster::DraftFillVerdict::Verified)
                    {
                        box = std::move(now.second);
                        landed = true;
                        break;
                    }
                }
                if (!landed)
                {
                    stop = L"piece " + std::to_wstring(i + 1) + L"/" + std::to_wstring(pastes.size()) + L" never appeared in the box";
                    break;
                }
                seen = i + 1;
                co_await winrt::resume_after(std::chrono::milliseconds(kDraftFillPieceGapMs));
                co_await wil::resume_foreground(Dispatcher());
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: stop typing and fall through to the hand-back below — the lock and the gate
            // are released on THIS (UI) thread, which is the whole point of catching here.
            ::Agentmaster::AgentLogCaughtException(L"_DeliverDraftFillPastes inject loop");
            stop = L"threw (see the [exc] line)";
        }

        // 5. UNLOCK FIRST, then the gate, then the bookkeeping.
        _EndDraftSwap(sessionId, true);
        gateCloser.reset();
        handBack(typed > fromIndex, seen);
        if (stop.empty())
        {
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[draft-fork] " + sid8 + L" typed " + std::to_wstring(pastes.size() - fromIndex) + L" piece(s) into the fork's input box (from " + ::Agentmaster::ShortId(sourceId) + L") - NOT submitted, verifying\n");
        }
        else
        {
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[draft-fork] " + sid8 + L" delivery stopped: " + stop + L" (typed=" + std::to_wstring(typed) + L", seen=" + std::to_wstring(seen) + L"/" + std::to_wstring(pastes.size()) + L") - the pump judges the box next\n");
        }
    }

    // Agentmaster (tab color modes — InferredWorkingDirectory): the inferred-workdir scan.
    // Periodically re-infer each ADMITTED hosted Claude session's ACTUAL working directory from the
    // paths its tool calls touch (files read / edited / created + searched dirs) and re-key its tab
    // color when the inference changes — so a session launched at a repo root that settles into one
    // subtree wears THAT subtree's color, and two sessions sharing a cwd but working in different
    // areas become tellable apart. ADMISSION is the shared SessionInfersWorkingDir predicate: while
    // the GLOBAL tabColorMode is InferredWorkingDirectory every session infers; in EVERY OTHER mode
    // only the sessions LAUNCHED in the user's home dir do (%USERPROFILE% — the default launch dir,
    // a meaningless cwd, so their inference is FORCED on; the rest of the fleet idles exactly as
    // before). The producer and the consumers (EffectiveWorkingDir) gate on the SAME predicate, so
    // an admitted session's inference is always fresh and a non-admitted one's stays dormant.
    //
    // Cost discipline: scanner-ticked (~2s) but each session is throttled to one inference per
    // kInferredScanThrottleMs AND gated on the transcript mtime actually GROWING; the paths come
    // from the Sessions page's per-session SIDECAR index (LoadOrRefreshSessionIndex — (size,mtime)-
    // keyed, resumed incrementally from the stored byte offset, so a steady tick reads only the
    // appended suffix; keeping the sidecar warm also benefits the Sessions browser). File IO runs
    // off-thread; registry/tab work returns to the UI thread. Codex is skipped (its rollout isn't
    // path-parsed — the cwd keys its color, SessionColorKeyDir's fallback). The inference persists
    // on the record (SessionInfo::inferredWorkingDir, sessions.json) so a reopened session wears
    // its inferred color immediately; an inference that lands ON the cwd is stored EMPTY (pure
    // fallback — the common just-launched case stays byte-unchanged on disk).
    winrt::fire_and_forget TerminalPage::_ScanInferredTabColors()
    {
        // Agentmaster (terminate-net): contain any exception so this scanner-ticked lane can never
        // std::terminate the app (the _SweepClaudeLiveness idiom).
        auto strongThis{ get_strong() };
        try
        {
            co_await _ScanInferredTabColorsImpl();
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_ScanInferredTabColors");
        }
    }

    winrt::Windows::Foundation::IAsyncAction TerminalPage::_ScanInferredTabColorsImpl()
    {
        auto strongThis{ get_strong() };
        co_await wil::resume_foreground(Dispatcher());
        if (!_sessionRegistry || _claudeTabs.empty())
        {
            co_return;
        }
        // The mode no longer gates the WHOLE scan (home-dir launches infer in every mode — the
        // SessionInfersWorkingDir forcing); each session is admitted per-candidate below, so in a
        // non-Inferred mode with no home-dir session the pass costs a µs map walk and the state
        // map idles empty exactly as before.
        const auto colorMode = _appSettings.tabColorMode;
        constexpr int64_t kInferredScanThrottleMs = 15000; // per-session floor between inferences (~15s latency is plenty for a color)
        const int64_t now = static_cast<int64_t>(::GetTickCount64());

        // Prune scan state whose session left this window (closed / re-homed / moved out).
        for (auto it = _inferredColorScan.begin(); it != _inferredColorScan.end();)
        {
            it = (_claudeTabs.find(it->first) == _claudeTabs.end()) ? _inferredColorScan.erase(it) : std::next(it);
        }

        // Collect the DUE candidates on the UI thread (registry + maps), then hop off for the IO.
        struct InferCand
        {
            std::wstring id;
            std::wstring scanSid; // whose transcript/SIDECAR backs the accumulate: the session's own id, or its fork SOURCE (below)
            std::wstring workingDir;
            std::wstring path;
            int64_t lastMtimeMs{};
        };
        std::vector<InferCand> due;
        for (const auto& [id, weakTab] : _claudeTabs)
        {
            if (!weakTab.get())
            {
                continue;
            }
            // The card list's lean copy (UI_THREAD.md §10a #4, §19): this candidate pass reads live, kind, the
            // working-dir fields and forkParentId, never the queue or the transcript texts — the costliest parts of a
            // copy, which GetWithoutQueue still made of the texts for every tab, every ~2.5 s, mostly to skip the tab.
            const auto info = _sessionRegistry->GetForCards(id);
            if (!info || !info->live || info->kind != ::Agentmaster::AgentKind::Claude)
            {
                continue; // Codex rollouts aren't path-parsed — its color keys on the cwd
            }
            if (!::Agentmaster::SessionInfersWorkingDir(colorMode, *info))
            {
                continue; // not admitted under this mode (only home-dir launches infer outside the Inferred mode) — BEFORE the state map, so non-inferring sessions never accrete entries
            }
            auto& st = _inferredColorScan[id];
            if (st.nextRunMs > now)
            {
                continue; // throttled
            }
            std::wstring scanPath = st.transcriptPath;
            std::wstring scanSid = id;
            if (scanPath.empty())
            {
                // PRESSURE_POINTS.md §6: the FAST lookup — the transcript watch's index answers both ways, so a session with no
                // transcript yet costs no folder walk on each throttled retry; cached once found, as before.
                scanPath = ::Agentmaster::LookupClaudeTranscriptPath(id);
                if (!scanPath.empty())
                {
                    st.transcriptPath = scanPath; // the session's own transcript exists now (its first turn happened)
                }
                else if (!info->forkParentId.empty())
                {
                    // Never-messaged FORK: its own transcript doesn't exist until its first turn, but
                    // its content-to-be IS the source's (a fork copies the parent verbatim at fork
                    // point) — so infer from the SOURCE's transcript, against the SOURCE's sidecar
                    // (scanSid: parent stats must never land under the fork's sid — a byte cursor
                    // carried over from the parent's file could silently corrupt the fork's own index
                    // later). Deliberately NOT cached in st.transcriptPath: every pass re-checks for
                    // the fork's OWN transcript first and switches over the moment it exists (the
                    // registry clears forkParentId on the fork's first own-id hook at ~the same time).
                    // This covers the fork whose SOURCE the registry doesn't know — the
                    // adopt-external fork — where the launch-time inheritance can't help but the
                    // transcript glob can; it also backstops a managed fork created before its source
                    // ever had an inference to inherit.
                    scanPath = ::Agentmaster::LookupClaudeTranscriptPath(info->forkParentId); // the fast lookup too (re-asked every pass)
                    scanSid = info->forkParentId;
                }
                if (scanPath.empty())
                {
                    st.nextRunMs = now + kInferredScanThrottleMs; // nothing to infer from yet — retry later
                    continue;
                }
            }
            due.push_back({ id, scanSid, info->workingDir, scanPath, st.lastMtimeMs });
        }
        if (due.empty())
        {
            co_return;
        }
        const bool useGit = _appSettings.inferGitRoot; // "Use .git folder to infer" — snapshot on the UI thread

        co_await winrt::resume_background();
        // The machine's temp roots — paths under them NEVER vote (ExcludePathsUnderRoots below): a
        // Claude session scratches under %TEMP% constantly (heredoc scripts, outputs, its per-session
        // scratchpad dir), and a proven live case had a session whose ONLY captured path was one
        // scratchpad pr-body.md — a 1/1 "majority" that inferred the SCRATCHPAD dir and recolored the
        // tab off its repo (no git root above temp, so the git snap couldn't catch it). Collected once
        // per pass; the sidecar keeps the full set (the Sessions 📁/📄 scopes still match temp paths).
        const std::vector<std::wstring> tempRoots = ::Agentmaster::CollectMachineTempRoots();
        // The git-root resolver for the inference's git arm ("Use .git folder to infer"): the real
        // FindGitRootForDir walk, memoized per NormDirKey ACROSS this whole batch — sessions in one
        // pass overwhelmingly share ancestor chains, so the per-pass filesystem cost collapses to a
        // handful of GetFileAttributesW probes (and the pass itself is mtime-gated + ~15s-throttled).
        std::unordered_map<std::wstring, std::wstring> gitMemo; // NormDirKey(dir) -> git root ("" == not in a repo)
        std::function<std::wstring(const std::wstring&)> gitRootOf;
        if (useGit)
        {
            gitRootOf = [&gitMemo](const std::wstring& d) -> std::wstring {
                const std::wstring key = ::Agentmaster::NormDirKey(d);
                if (const auto it = gitMemo.find(key); it != gitMemo.end())
                {
                    return it->second;
                }
                std::wstring root = ::Agentmaster::FindGitRootForDir(d);
                gitMemo.emplace(key, root);
                return root;
            };
        }
        struct InferResult
        {
            std::wstring id;
            std::wstring inferred; // the raw inference (== workingDir for the fallback case)
            std::wstring workingDir;
            int64_t mtimeMs{};
            bool ran{}; // false == the transcript was quiet (mtime unchanged) — just refresh the throttle
        };
        std::vector<InferResult> results;
        results.reserve(due.size());
        for (const auto& c : due)
        {
            WIN32_FILE_ATTRIBUTE_DATA fad{};
            if (!::GetFileAttributesExW(c.path.c_str(), GetFileExInfoStandard, &fad) || (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            {
                continue; // vanished mid-scan — the liveness/re-home lanes own that story
            }
            // FILETIME -> Unix ms, matching TranscriptStore's own conversion so the TranscriptRef's
            // (size, mtime) key agrees byte-for-byte with the sidecar the Sessions page writes.
            const auto toUnixMs = [](const FILETIME& ft) -> int64_t {
                ULARGE_INTEGER u{};
                u.HighPart = ft.dwHighDateTime;
                u.LowPart = ft.dwLowDateTime;
                if (u.QuadPart < 116444736000000000ULL)
                {
                    return 0;
                }
                return static_cast<int64_t>((u.QuadPart - 116444736000000000ULL) / 10000ULL);
            };
            const int64_t mtimeMs = toUnixMs(fad.ftLastWriteTime);
            if (mtimeMs == c.lastMtimeMs)
            {
                results.push_back({ c.id, std::wstring{}, c.workingDir, mtimeMs, false });
                continue; // quiet transcript — nothing new to infer from
            }
            ::Agentmaster::TranscriptRef ref;
            ref.sessionId = c.scanSid; // the OWNER of the scanned transcript — a fork borrowing its source's file refreshes the SOURCE's sidecar, never its own
            ref.path = c.path;
            ref.sizeBytes = (static_cast<int64_t>(fad.nFileSizeHigh) << 32) | static_cast<int64_t>(fad.nFileSizeLow);
            ref.mtimeMs = mtimeMs;
            ref.birthMs = toUnixMs(fad.ftCreationTime);
            const auto entry = ::Agentmaster::LoadOrRefreshSessionIndex(ref); // sidecar-cached; reads only the appended suffix
            std::wstring inferred = c.workingDir;
            if (entry.valid)
            {
                auto votePaths = entry.stats.pathsAccessed; // copy — the sidecar keeps the FULL set for the search scopes
                ::Agentmaster::ExcludePathsUnderRoots(votePaths, tempRoots); // temp scratch never votes (may empty the corpus -> honest cwd fallback)
                inferred = ::Agentmaster::InferWorkingDirectory(votePaths, c.workingDir, gitRootOf);
            }
            results.push_back({ c.id, inferred, c.workingDir, mtimeMs, true });
        }

        co_await wil::resume_foreground(Dispatcher());
        const int64_t after = static_cast<int64_t>(::GetTickCount64());
        for (const auto& r : results)
        {
            auto& st = _inferredColorScan[r.id];
            st.lastMtimeMs = r.mtimeMs;
            st.nextRunMs = after + kInferredScanThrottleMs;
            if (!r.ran)
            {
                continue;
            }
            const auto info = _sessionRegistry->Get(r.id);
            if (!info || !info->live)
            {
                continue; // archived/re-homed while we were off-thread
            }
            // An inference that lands ON the cwd is stored EMPTY: SessionColorKeyDir then falls back
            // to workingDir naturally, and the common case never dirties sessions.json.
            const std::wstring store = (::Agentmaster::NormDirKey(r.inferred) == ::Agentmaster::NormDirKey(r.workingDir)) ? std::wstring{} : r.inferred;
            if (info->inferredWorkingDir == store)
            {
                continue; // settled — no churn (the usual steady-state outcome)
            }
            _sessionRegistry->Update(r.id, [&store](::Agentmaster::SessionInfo& s) { s.inferredWorkingDir = store; });
            ::Agentmaster::AppendStateLog(L"hooks.log",
                                          L"[infer-dir] " + ::Agentmaster::ShortId(r.id) + L" -> " + (store.empty() ? (L"(cwd) " + r.workingDir) : store) + L"\n");
            TerminalApp::Tab tab{ nullptr };
            if (const auto it = _claudeTabs.find(r.id); it != _claudeTabs.end())
            {
                tab = it->second.get();
            }
            if (tab)
            {
                _ApplySessionTabColor(tab, r.id, r.workingDir); // re-key the paint onto the new inferred dir
            }
        }
        co_return;
    }

    // Agentmaster (TAB_OVERLAY.md): the periodic tab<->session BIND reconcile — the POLL backstop to
    // event-driven adoption. Ticked by the shared SessionScanner alongside the liveness sweep. For
    // every LIVE session that has reported a hosting WT_SESSION (tabToken), re-run the idempotent
    // bind (_AdoptExternalSession), UNLESS it is already fully set up in THIS window (bound tab +
    // overlay) — that skip keeps the common case free of work and log noise. This catches: a session
    // whose SessionStart adoption was missed; a missed overlay attach; and a tab whose claude changed
    // its session id via an in-session /resume (the id changed; the tabToken — the ConPTY — did not,
    // and ANY later hook refreshes s.tabToken, so the poll re-homes even with no fresh SessionStart).
    // Only LIVE sessions are reconciled: a re-home archives the superseded id (live=false), so two
    // ids sharing one ConPTY can't ping-pong over the tab.
    winrt::fire_and_forget TerminalPage::_ReconcileClaudeTabs()
    {
        // Agentmaster (terminate-net): contain any exception so this scanner-ticked bind/re-home lane can
        // never std::terminate the app. The body is an awaitable IAsyncAction (_ReconcileClaudeTabsImpl)
        // whose exceptions propagate to this co_await (see _SweepClaudeLiveness).
        auto strongThis{ get_strong() };
        try
        {
            co_await _ReconcileClaudeTabsImpl();
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_ReconcileClaudeTabs");
        }
    }

    winrt::Windows::Foundation::IAsyncAction TerminalPage::_ReconcileClaudeTabsImpl()
    {
        auto strongThis{ get_strong() };
        co_await wil::resume_foreground(Dispatcher());
        if (!_sessionRegistry)
        {
            co_return;
        }
        // Storm guard (multi-window): the registry is a process-wide singleton (M9), so Snapshot()
        // returns the ENTIRE fleet — sessions hosted in OTHER windows included. A session can only be
        // bound where its ConPTY physically lives, so collect THIS window's live WT_SESSION tokens
        // (== ITerminalConnection::SessionId(), the tabToken) up front and reconcile ONLY sessions whose
        // tabToken is in that set. Without this, every window re-ran _AdoptExternalSession for every
        // OTHER window's sessions on EVERY scanner tick, and each call queues a fire_and_forget UI-thread
        // coroutine — so the dispatcher floods faster than the UI thread can drain it. Observed live: 2-3
        // windows over a 44-session fleet drove a ~100 line/s [bind-try]/[adopt] storm, a 7.4 GB working
        // set, and a Responding=False window that still processed input but NEVER rendered (transparent/
        // black). Each window now reconciles only its own tabs (a Manager-only window does zero attempts).
        const auto lower = [](std::wstring s) {
            for (auto& c : s)
            {
                if (c >= L'A' && c <= L'Z')
                {
                    c = static_cast<wchar_t>(c - L'A' + L'a');
                }
            }
            return s;
        };
        std::unordered_set<std::wstring> windowTokens;
        for (const auto& projectedTab : _tabs)
        {
            // (Every tab can host a ConPTY now — the Agent Manager is a page, not a tab in _tabs; a
            // non-terminal tab such as Settings simply yields no connection from the walk below.)
            const auto tabImpl = _GetTabImpl(projectedTab);
            if (!tabImpl)
            {
                continue;
            }
            TerminalConnection::ITerminalConnection conn{ nullptr };
            tabImpl->GetRootPane()->WalkTree([&](auto&& pane) {
                if (conn)
                {
                    return;
                }
                const auto content = pane->GetContent();
                if (!content)
                {
                    return;
                }
                const auto term = content.try_as<TerminalApp::TerminalPaneContent>();
                if (!term)
                {
                    return;
                }
                const auto ctrl = term.GetTermControl();
                if (!ctrl)
                {
                    return;
                }
                conn = ctrl.Connection();
            });
            if (conn)
            {
                // The exact tab id: WT_SESSION == ITerminalConnection::SessionId() (the correlation key).
                windowTokens.insert(lower(::Microsoft::Console::Utils::GuidToPlainString(conn.SessionId())));
            }
        }

        // perf: this ~2.5 s tick, run in every window, reads three fields of each LIVE session — id, tabToken,
        // workingDir — so it takes exactly those (UI_THREAD.md §10a #4). The SnapshotLive it used to take deep-
        // copied every live record with its prompt-queue history: ~9 ms/s of the release UI thread at 555 tabs
        // (UI_THREAD.md §10e). LiveTabBindings returns live sessions only, in the same order.
        const auto sessions = _sessionRegistry->LiveTabBindings();
        size_t attempts = 0;
        for (const auto& s : sessions)
        {
            if (s.tabToken.empty())
            {
                continue; // no hook has revealed a hosting ConPTY yet
            }
            // Only a session whose hosting ConPTY lives in THIS window is bindable here — skip the rest
            // of the (process-wide) fleet so a window never re-attempts another window's sessions (the
            // dispatcher-flood fix above). A window that doesn't host this tabToken isn't its reconciler.
            if (windowTokens.find(lower(s.tabToken)) == windowTokens.end())
            {
                continue;
            }
            // Skip sessions already fully set up in THIS window (bound tab + overlay) — no work, no log.
            const auto it = _claudeTabs.find(s.id);
            const auto boundTab = (it != _claudeTabs.end()) ? it->second.get() : TerminalApp::Tab{ nullptr };
            const bool boundHere = boundTab != nullptr;
            // A badge deferred for the bound tab (made at its first showing, _deferredOverlays) counts as in place: counting
            // only built badges sent every never-shown tab's session back through the bind on every tick (the 2026-12-04
            // 0.8.0.20 loop, ~9,800 binds a minute; see _AdoptExternalSessionImpl's fast path).
            const auto deferred = _deferredOverlays.find(s.id);
            const bool overlayOk = (_claudeOverlays.find(s.id) != _claudeOverlays.end()) ||
                                   (boundHere && deferred != _deferredOverlays.end() && deferred->second.get() == boundTab) ||
                                   !_appSettings.showTabOverlay;
            if (boundHere && overlayOk)
            {
                continue;
            }
            ++attempts;
            _AdoptExternalSession(winrt::hstring{ s.id }, winrt::hstring{ s.workingDir }, winrt::hstring{ s.tabToken });
        }
        if (attempts > 0)
        {
            ::Agentmaster::AppendStateLog(L"hooks.log",
                                          L"[reconcile] sessions=" + std::to_wstring(sessions.size()) +
                                              L" windowTabs=" + std::to_wstring(windowTokens.size()) +
                                              L" attempts=" + std::to_wstring(attempts) +
                                              L" boundTabs=" + std::to_wstring(_claudeTabs.size()) + L"\n");
        }
        co_return;
    }

    // Agentmaster (Fleet Observer, OBSERVER.md §10): the UI lane of the PULL observer — the one
    // WinRT thread that touches XAML. Replaces _DiscoverClaudeTabsByCwd (the per-tab Toolhelp walk).
    // Two halves, each scanner tick (alongside the reconcile + liveness sweep):
    //   PUBLISH — build THIS window's tab roster {WT_SESSION, shell PID, already-bound} (both reads
    //     are µs: ITerminalConnection::SessionId() + RootProcessHandle()->GetProcessId) and hand it
    //     to the process-wide ProcessObserver, which surveys ALL claude PEBs off-thread in ONE
    //     snapshot and keys correlation on the exact WT_SESSION.
    //   READ + BIND — read the observer's correlation table and, for each of our UNBOUND tabs whose
    //     claude the observer resolved to an OURS conversation id, run the shared
    //     _BindClaudeSessionToTab (injector + overlay + title + color) — full observe+control with
    //     NO hooks / shim / settings, so a hand-typed `claude` after a `cd` still binds to the right
    //     tab + id. A short settle between publish and read lets the publish-triggered survey land,
    //     so a freshly-typed claude binds this tick (≤ ~one cadence) rather than next.
    // External (WindowsTerminal) claudes are observe-only (runningApp != Agentmaster) and never bind.
    winrt::fire_and_forget TerminalPage::_ObserverProbe()
    {
        // Agentmaster (terminate-net): the Fleet Observer UI lane touches many cross-ABI control reads
        // (SessionId() / RootProcessHandle()) + XAML bind work every ~2s tick; an exception escaping this
        // fire_and_forget would std::terminate the app. The body is an awaitable IAsyncAction
        // (_ObserverProbeImpl) whose exceptions propagate to this co_await (see _SweepClaudeLiveness).
        auto strongThis{ get_strong() };
        try
        {
            co_await _ObserverProbeImpl();
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_ObserverProbe");
        }
    }

    winrt::Windows::Foundation::IAsyncAction TerminalPage::_ObserverProbeImpl()
    {
        auto strongThis{ get_strong() };
        co_await wil::resume_foreground(Dispatcher());
        if (!_sessionRegistry || !_observer)
        {
            co_return;
        }

        // Agentmaster: UI-thread heartbeat for the engine's [ui-stall] watchdog. This coroutine is
        // ON the UI thread here (the resume_foreground above), dispatched as a dispatcher item off
        // the scanner's ~2s tick — so a beat PROVES the window's dispatcher is draining. When the
        // UI thread wedges (the 2026-08-14 RDP theme-storm class), the beats stop while the engine
        // lanes keep running, and the watchdog names the dead window in hooks.log instead of the
        // freeze being invisible in our own logs.
        ::Agentmaster::NoteUiHeartbeat(_windowId);

        // Lowercase a GUID-plain string to match the observer's roster key form (it lowercases too).
        const auto lower = [](std::wstring s) {
            for (auto& c : s)
            {
                if (c >= L'A' && c <= L'Z')
                {
                    c = static_cast<wchar_t>(c - L'A' + L'a');
                }
            }
            return s;
        };

        // --- PASS 1 (UI thread): build this window's roster + remember each tab's conn for the bind. ---
        struct ProbeTab
        {
            winrt::weak_ref<TerminalApp::Tab> tab; // weak so the 300ms settle below never delays a tab teardown
            TerminalConnection::ITerminalConnection conn{ nullptr };
            std::wstring wt;
        };
        std::vector<ProbeTab> probeTabs;
        std::vector<::Agentmaster::TabRosterEntry> roster;
        // Which session each tab is bound to, from ONE pass over _claudeTabs (UI_THREAD.md §19). A scan of the whole map
        // for every tab was quadratic: 18 % of the shared UI thread's busy time at 980 tabs on 2026-11-15, the main part
        // of the stalls that delayed typing in every window. Nothing in this pass changes _claudeTabs, so one snapshot
        // answers every tab. It is reset right after the loop: it holds a reference to every bound tab, and this
        // coroutine frame lives through the 300 ms settle below, which must never delay a tab's teardown. PASS 2 builds
        // its own in the same slot after the settle.
        std::optional<AgentClaudeTabIndex> boundSessions;
        boundSessions.emplace(_claudeTabs);
        for (const auto& projectedTab : _tabs)
        {
            // (No Manager tab to skip any more — a non-terminal tab just yields no connection below.)
            const auto tabImpl = _GetTabImpl(projectedTab);
            if (!tabImpl)
            {
                continue;
            }
            TerminalConnection::ITerminalConnection conn{ nullptr };
            tabImpl->GetRootPane()->WalkTree([&](auto&& pane) {
                if (conn)
                {
                    return;
                }
                const auto content = pane->GetContent();
                if (!content)
                {
                    return;
                }
                const auto term = content.try_as<TerminalApp::TerminalPaneContent>();
                if (!term)
                {
                    return;
                }
                const auto ctrl = term.GetTermControl();
                if (!ctrl)
                {
                    return;
                }
                conn = ctrl.Connection();
            });
            if (!conn)
            {
                continue; // not a terminal tab
            }
            // The exact tab id: WT_SESSION == ITerminalConnection::SessionId() (the correlation key).
            const std::wstring wt = lower(::Microsoft::Console::Utils::GuidToPlainString(conn.SessionId()));
            // The tab's shell PID, from the ConPTY root process HANDLE (the observer reads the claude
            // DESCENDANT's PEB; we hand it the shell so its tree walk is anchored to this exact tab).
            uint32_t shellPid = 0;
            if (const auto cpc = conn.try_as<TerminalConnection::ConptyConnection>())
            {
                if (const auto h = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(cpc.RootProcessHandle())))
                {
                    shellPid = ::GetProcessId(h);
                }
            }
            // Which session this window binds to the tab (OBSERVER.md §20), if any: the index's answer is the one the old
            // per-tab scan of _claudeTabs gave (the first match in the map's order).
            const std::wstring* const boundSession = boundSessions->Find(projectedTab);
            const bool bound = boundSession != nullptr;
            std::wstring boundSessionId = bound ? *boundSession : std::wstring{};
            ::Agentmaster::TabRosterEntry e;
            e.wtSession = wt;
            e.shellPid = shellPid;
            e.bound = bound;
            // The survey keeps a conversation that runs in two or more tabs on the tab that is bound to it
            // (ConversationHosts.h, rule 1), so it must know WHICH session the tab is bound to, not only
            // that it is bound to one.
            e.boundSessionId = std::move(boundSessionId);
            roster.push_back(std::move(e));
            probeTabs.push_back({ winrt::make_weak(projectedTab), conn, wt });
        }
        boundSessions.reset(); // drop its tab references BEFORE the settle (see where it is built)

        // PUBLISH (the observer diffs + Wake()s its survey when this roster changed).
        _observer->PublishRoster(_windowId, std::move(roster));

        // Let a publish-triggered survey land before we read, so a just-appeared claude binds THIS
        // tick rather than next. resume_after resumes on the threadpool — hop back to the UI thread.
        co_await winrt::resume_after(std::chrono::milliseconds(300));
        co_await wil::resume_foreground(Dispatcher());
        if (!_sessionRegistry || !_observer)
        {
            co_return;
        }

        // --- PASS 2 (UI thread): push the External census to the Manager, then bind our tabs. ---
        // External (WindowsTerminal) claudes aren't in any roster, so push them regardless of corr
        // (a window with zero OUR tabs can still surface the external group). The setter diffs.
        if (const auto ipc = _agentManagerContent.get())
        {
            if (auto* const mgr = winrt::get_self<implementation::AgentManagerContent>(ipc))
            {
                mgr->SetExternalClaudes(_observer->External());
            }
        }

        const auto corr = _observer->Correlation();
        const auto act = _observer->Activity(); // every tab's foreground activity (pwsh / cmd / claude / codex)
        std::unordered_map<std::wstring, ::Agentmaster::CorrelationRow> byWt;
        for (const auto& c : corr)
        {
            byWt[c.wtSession] = c;
        }
        std::unordered_map<std::wstring, ::Agentmaster::TabActivityRow> actByWt;
        for (const auto& a : act)
        {
            actByWt[a.wtSession] = a; // the whole row (Codex carries its model, to enrich the badge)
        }
        std::unordered_set<std::wstring> rosterWts; // this window's tabs this tick (for observe-badge pruning)
        // "<session id>|<WT_SESSION>" of every tab this tick left unbound because another tab hosts its
        // conversation (OBSERVER.md §20) — keeps their _duplicateConversationLogged entries alive below.
        std::unordered_set<std::wstring> duplicateSkipsNow;
        // Which session each tab is bound to (UI_THREAD.md §19): PASS 1's index slot again, empty since the settle. Unlike
        // PASS 1, this pass CHANGES _claudeTabs while it walks the tabs: a bind gives a session a tab (and can take it from
        // another), and a Codex reconcile updates a record whose observers run now. The old per-tab scan saw each change
        // at the next tab, so the index is dropped after either call and built again before the next question: binds are
        // rare and Codex tabs few, so the pass stays linear. Nothing below awaits, so the tab references it holds last
        // only as long as this synchronous loop and delay no teardown.
        for (const auto& pt : probeTabs)
        {
            rosterWts.insert(pt.wt);
            const auto hostTab = pt.tab.get();
            if (!hostTab)
            {
                continue; // tab torn down during the settle
            }
            // One session per tab; is this tab already bound (has a real overlay)?
            if (!boundSessions)
            {
                boundSessions.emplace(_claudeTabs);
            }
            const std::wstring boundId = boundSessions->SessionFor(hostTab);
            if (!boundId.empty())
            {
                _DropPendingOverlay(pt.wt); // bound -> the real overlay owns the slot now
                // Managed Codex (Codex-launch, lifecycle + state): a Codex record has NO hook/scanner
                // feed, so the C2 rollout-tail is its state authority. Pull the resolved rollout uuid +
                // the turn-state from the observer's activity row onto the record (cheap no-op when
                // unchanged); also stamps tabToken so the census dedups it out of the External group.
                if (const auto ait = actByWt.find(pt.wt); ait != actByWt.end() && ait->second.activity == ::Agentmaster::TabActivity::Codex)
                {
                    _ReconcileManagedCodex(boundId, ait->second);
                    boundSessions.reset(); // the registry update's observers ran just now: ask _claudeTabs afresh
                }
                continue;
            }

            const auto it = byWt.find(pt.wt);
            const bool oursClaude = (it != byWt.end()) && it->second.runningApp == ::Agentmaster::RunningApp::Agentmaster;

            if (oursClaude && !it->second.sessionId.empty())
            {
                // Agentmaster (duplicate conversations, OBSERVER.md §20): never bind a tab whose claude runs a
                // conversation that ANOTHER tab hosts. Claude Code lets one conversation run in several
                // processes (a `/resume` of a conversation that is already open, a second `claude -c`, a
                // Restart beside a copy that keeps running); a session binds to ONE tab, so binding this tab
                // would MOVE the session off a tab whose claude still runs it, and the next tick would move it
                // back. On the release of 2026-10-11..14 that loop bound one session ~175,000 times in 2.8
                // days; every bind built a new overlay and saved sessions.json, and the registry change
                // rebuilt the Agent Manager page each time (UI_THREAD.md §12).
                //   * The observer marks such a row (duplicateOfWt = the host tab), from the facts of every
                //     window: the tab already bound to the conversation keeps it.
                //   * The belt: the conversation is bound to ANOTHER tab of this window whose claude still
                //     runs it (the observer did not group the two rows — a survey that predates the roster
                //     publish, an id spelled differently). Moving it is the same loop.
                // A row whose host stopped running the conversation is no duplicate any more, so the session
                // then follows the remaining tab through the ordinary bind below.
                std::wstring hostOfConversation = it->second.duplicateOfWt;
                if (hostOfConversation.empty())
                {
                    if (const auto bit = _claudeTabs.find(it->second.sessionId); bit != _claudeTabs.end())
                    {
                        if (const auto boundTab = bit->second.get(); boundTab && boundTab != hostTab)
                        {
                            for (const auto& other : probeTabs)
                            {
                                if (other.wt == pt.wt || other.tab.get() != boundTab)
                                {
                                    continue;
                                }
                                if (const auto oit = byWt.find(other.wt); oit != byWt.end() && oit->second.sessionId == it->second.sessionId)
                                {
                                    hostOfConversation = other.wt; // its claude still runs the conversation
                                }
                                break; // found the bound tab's row (or learned that its claude moved on)
                            }
                        }
                    }
                }
                if (!hostOfConversation.empty())
                {
                    const std::wstring pairKey = it->second.sessionId + L"|" + pt.wt;
                    duplicateSkipsNow.insert(pairKey);
                    if (_duplicateConversationLogged.insert(pairKey).second)
                    {
                        ::Agentmaster::AppendStateLog(L"hooks.log",
                                                      L"[discover] " + it->second.sessionId + L" wt=" + pt.wt + L" (pid " + std::to_wstring(it->second.claudePid) +
                                                          L") not bound: tab wt=" + hostOfConversation +
                                                          L" hosts the same conversation; this tab shows an observe badge until it runs a conversation of its own\n");
                    }
                    _SetTabActivityBadge(hostTab, pt.wt, L"claude  \x00B7  same conversation as another tab");
                    continue;
                }

                // This window hosts the connection NOW (it's in OUR roster, walked from _tabs), so we are
                // its rightful local owner. Bind via the shared tail — keyed on the exact WT_SESSION, so a
                // hand-typed claude after a `cd` binds to the right id even with no hook; the bound overlay
                // replaces any pending badge in the slot.
                //
                // HasInjector here does NOT mean "skip". Reaching this point means the tab is NOT in our
                // _claudeTabs (the alreadyBound check above already `continue`d if it were). If the session
                // ALSO already has an injector, it was bound by ANOTHER window and the tab just arrived
                // here via a cross-window tear-out / move-to-window: WT moves the live ConPTY between
                // TerminalPages, the origin evicted its stale entry in _DetachClaudeTabForMove, and
                // WT_SESSION is stable across the move. RE-HOME it — a connection lives in exactly one
                // window at a time, so this window provably owns it now and binding can't double-bind.
                // _BindClaudeSessionToTab re-points the injector to THIS tab's surviving connection and
                // recreates the local _claudeTabs entry + overlay, giving Activate / Archive / Rename a
                // handle. (The old behavior — skipping on HasInjector — left a moved session headless in
                // the destination: a visible card with no local control.)
                const bool moved = _sessionRegistry->HasInjector(it->second.sessionId);
                _DropPendingOverlay(pt.wt);
                const std::wstring why = (moved ? L"observer re-home (moved) wt=" : L"observer wt=") + pt.wt;
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[discover] " + it->second.sessionId + L" cwd=" + it->second.cwd + L" (" + why + L")\n");
                _BindClaudeSessionToTab(hostTab, pt.conn, it->second.sessionId, it->second.cwd, why);
                boundSessions.reset(); // the bind changed _claudeTabs: the next tab asks a fresh index
                continue;
            }

            // Non-bound and not a resolved claude -> show an "observe" badge for whatever the observer
            // classified this tab as: an unresolved claude (no transcript id yet, §11d), or a shell /
            // codex from the activity table. So a pwsh / cmd tab carries "○ pwsh · unlinked" too, and
            // it flips to "claude" the instant the user runs claude (then to the linked overlay on the
            // first prompt).
            std::wstring kind;
            if (oursClaude)
            {
                kind = L"claude"; // correlated to a claude, but no conversation id yet
            }
            else if (const auto ait = actByWt.find(pt.wt); ait != actByWt.end())
            {
                const auto& arow = ait->second;
                switch (arow.activity)
                {
                case ::Agentmaster::TabActivity::Powershell:
                    kind = L"pwsh";
                    break;
                case ::Agentmaster::TabActivity::Cmd:
                    kind = L"cmd";
                    break;
                case ::Agentmaster::TabActivity::Codex:
                {
                    // Codex is observe-only — enrich the badge with the model + turn state (Phase C2):
                    // "○ codex · gpt-5.5 · running · unlinked" (the kind string is the badge's
                    // idempotency key, so it re-renders as the model lands / the turn flips).
                    std::wstring k = arow.model.empty() ? std::wstring{ L"codex" } : (std::wstring{ L"codex  \x00B7  " } + arow.model);
                    if (arow.codexState == ::Agentmaster::CodexState::Running)
                    {
                        k += L"  \x00B7  running";
                    }
                    else if (arow.codexState == ::Agentmaster::CodexState::Waiting)
                    {
                        k += L"  \x00B7  waiting";
                    }
                    kind = std::move(k);
                    break;
                }
                case ::Agentmaster::TabActivity::ClaudeCode:
                    kind = L"claude"; // activity caught the claude before correlation did
                    break;
                default:
                    break; // Other / Unknown -> no badge
                }
            }
            if (!kind.empty())
            {
                _SetTabActivityBadge(hostTab, pt.wt, kind);
            }
            else if (!corr.empty() || !act.empty())
            {
                // A fresh survey says this tab is nothing we badge (or its claude exited) -> drop the badge.
                _DropPendingOverlay(pt.wt);
            }
        }
        // Tabs that left THIS window's roster (closed / moved) -> drop their pending badge.
        for (auto pit = _pendingOverlays.begin(); pit != _pendingOverlays.end();)
        {
            if (rosterWts.count(pit->first))
            {
                ++pit;
            }
            else
            {
                if (pit->second)
                {
                    pit->second->Root().Visibility(winrt::Windows::UI::Xaml::Visibility::Collapsed);
                }
                pit = _pendingOverlays.erase(pit);
            }
        }
        // Agentmaster (duplicate conversations, OBSERVER.md §20): forget a logged pair when nothing reports it
        // as a duplicate any more — neither this tick's skips above nor the registry's duplicate set, which
        // the bind chokepoint (_BindClaudeSessionToTab) logs against. A pair that returns later logs again.
        // Empty in the normal case, so this costs nothing then.
        for (auto lit = _duplicateConversationLogged.begin(); lit != _duplicateConversationLogged.end();)
        {
            const auto bar = lit->find(L'|');
            const bool stillDuplicate =
                duplicateSkipsNow.count(*lit) != 0 ||
                (bar != std::wstring::npos && _sessionRegistry->IsDuplicateConversationHost(lit->substr(0, bar), lit->substr(bar + 1)));
            lit = stillDuplicate ? std::next(lit) : _duplicateConversationLogged.erase(lit);
        }
        co_return;
    }

    // Agentmaster (Codex-launch): reconcile a MANAGED Codex record from the Fleet Observer's per-tab
    // activity row — the Codex analog of the hook/scanner state feed (Codex has neither). Fills the
    // resolved rollout uuid (the `codex resume` target, needed for archive/restore), stamps tabToken
    // (the census-dedup key so a managed codex never ALSO shows as an External row), and maps the C2
    // rollout-tail turn-state onto SessionState. A cheap no-op when nothing changed (no registry/UI
    // churn each probe). Codex exposes no NeedsApproval/Error via PULL, so an Unknown turn-state leaves
    // the current state untouched.
    void TerminalPage::_ReconcileManagedCodex(const std::wstring& sessionId, const ::Agentmaster::TabActivityRow& act)
    {
        if (!_sessionRegistry)
        {
            return;
        }
        const auto s = _sessionRegistry->Get(sessionId);
        if (!s || s->kind != ::Agentmaster::AgentKind::Codex)
        {
            return; // only managed Codex records
        }
        std::optional<::Agentmaster::SessionState> mapped;
        switch (act.codexState)
        {
        case ::Agentmaster::CodexState::Running:
            mapped = ::Agentmaster::SessionState::Running;
            break;
        case ::Agentmaster::CodexState::Waiting:
            mapped = ::Agentmaster::SessionState::WaitingForInput;
            break;
        case ::Agentmaster::CodexState::Idle:
            mapped = ::Agentmaster::SessionState::Idle;
            break;
        default:
            break; // Unknown -> leave the current state
        }
        const bool uuidChanged = !act.sessionId.empty() && s->codexSessionId != act.sessionId;
        const bool tokenChanged = !act.wtSession.empty() && s->tabToken != act.wtSession;
        const bool stateChanged = mapped.has_value() && s->state != *mapped;
        if (!uuidChanged && !tokenChanged && !stateChanged)
        {
            return; // steady state -> no churn
        }
        _sessionRegistry->Update(sessionId, [&](::Agentmaster::SessionInfo& si) {
            if (uuidChanged)
            {
                si.codexSessionId = act.sessionId; // the `codex resume` target (persisted for archive/restore)
            }
            if (tokenChanged)
            {
                si.tabToken = act.wtSession; // census-dedup key (managed codex excluded from External)
            }
            if (stateChanged)
            {
                si.state = *mapped;
            }
        });
    }

    // Agentmaster: the Explorer Tree "refresh" button's action — force a fresh reload NOW instead of
    // waiting for the next observer/scanner tick. Wake() kicks an immediate FULL survey (re-reads each
    // claude's PEB + transcript -> re-enriches the registry and recomputes the External / Correlation /
    // Activity tables, bypassing the O7 steady-state debounce); _ObserverProbe() re-publishes this
    // window's roster, lets the survey settle, then re-pushes the External census + binds. The survey
    // enriches the registry SILENTLY (no change event, so it never drives churn — Rule #13), so once it
    // lands we force ONE Manager redraw so the refreshed LOCAL/GLOBAL timing + the EXTERNAL census both
    // show even when nothing structurally "changed". Covers every displayed scope.
    winrt::fire_and_forget TerminalPage::_RefreshObserverData()
    {
        // Agentmaster (terminate-net): the Explorer-tree refresh button's lane — contain any exception so
        // it can never std::terminate the app. The body is an awaitable IAsyncAction
        // (_RefreshObserverDataImpl) whose exceptions propagate to this co_await (see _SweepClaudeLiveness).
        auto strongThis{ get_strong() };
        try
        {
            co_await _RefreshObserverDataImpl();
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_RefreshObserverData");
        }
    }

    winrt::Windows::Foundation::IAsyncAction TerminalPage::_RefreshObserverDataImpl()
    {
        auto weakThis = get_weak();
        if (_observer)
        {
            _observer->Wake(); // force an immediate full survey
        }
        _ObserverProbe(); // re-publish roster -> (settle) -> re-push External census + bind

        // Let the survey + probe land (the probe itself settles ~300 ms), then force a redraw so the
        // freshly enriched registry + recomputed census are reflected even when nothing "changed".
        co_await winrt::resume_after(std::chrono::milliseconds(450));
        co_await wil::resume_foreground(Dispatcher());
        if (auto self = weakThis.get())
        {
            if (const auto ipc = self->_agentManagerContent.get())
            {
                if (auto* const mgr = winrt::get_self<implementation::AgentManagerContent>(ipc))
                {
                    mgr->RefreshNow();
                }
            }
        }
        co_return;
    }

    // Agentmaster (OBSERVER.md §11d): drop this window's pending "claude · unlinked" badge for a tab
    // (by WT_SESSION) — collapse its element (we hold the overlay, not the pane) and release it. Used
    // when the tab binds a real session, the claude exits, or the tab leaves the roster.
    void TerminalPage::_DropPendingOverlay(const std::wstring& wtSession)
    {
        const auto it = _pendingOverlays.find(wtSession);
        if (it == _pendingOverlays.end())
        {
            return;
        }
        if (it->second)
        {
            it->second->Root().Visibility(winrt::Windows::UI::Xaml::Visibility::Collapsed);
        }
        _pendingOverlays.erase(it);
    }
}
