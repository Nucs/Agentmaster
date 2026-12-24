// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// ======================================================================================
// Agentmaster TerminalPage implementation (8 partial files)
// The TerminalPage-side Agentmaster glue -- engine wiring + session lifecycle + observer +
// window-record + the Sessions browser -- connecting the Manager engine to WT's TerminalPage.
// Same class (TerminalPage, declared in TerminalPage.h), split across same-class partial TUs (the
// upstream TabManagement.cpp pattern) so TerminalPage.cpp stays close to upstream.
//
// Partial files in this group (★ marks THIS file):
//   TerminalPage.AgentEngine.cpp               - ~TerminalPage, _InitAgentmasterEngine (consume the process-wide SharedEngine), the Agent Manager page (+ its Home button), _WireAgentManagerContent
//   TerminalPage.AgentSessions.cpp             - spawn/launch/restore/close/adopt for Claude + Codex; tab-title sync; smart naming + per-dir tab color
//   TerminalPage.AgentObserver.cpp             - the per-tab overlay/badge bind/reconcile/liveness (incl. managed-Codex) + the Fleet Observer UI lane (_ObserverProbe)
//   TerminalPage.AgentWindowRecord.cpp         - M10 per-window record capture/flush/restore + reopen saved windows (Claude + Codex tab refs)
// ★ TerminalPage.AgentSessionsPage.cpp         - the Sessions browser (SESSIONS.md): shell + list (search / _RenderSessionsTable / detail + off-thread summary)
//   TerminalPage.AgentSessionsPageActions.cpp  - the Sessions browser row actions: resume/fork, selection nav, hide/unhide/reset, favorite, rename, row filter, overlay registry
//   TerminalPage.AgentSessionsAi.cpp           - the Sessions browser's AI SEARCH: the "AI" toggle, Enter-to-ask, the reset button, the strip, and the model's list in the table
//   TerminalPage.AgentSessionsPage.Internal.h  - the Sessions-browser Sess* file-local helpers shared by the SessionsPage TUs above (anonymous namespace)
// ======================================================================================
//
// Agentmaster Sessions browser (SESSIONS.md) -- the SOLE on-disk history view. SHELL + LIST: the page shell, the time-window/range, the two-phase search + row gather, _RenderSessionsTable, and the detail panel + off-thread summary. The row ACTIONS (resume/fork/rename/hide/favorite/filter) live in TerminalPage.AgentSessionsPageActions.cpp.
// Agentmaster — the full-window Sessions page (SESSIONS.md): a browser over EVERY on-disk
// Claude Code session in a selectable time window (default 1 month), opened by the Manager's
// "Sessions" button (right after Archived). Duplicates the Archive page's structure with a
// SEARCH BAR at the top: [ search for sessions ] (👤)(🤖)(📁)(📄)(🏷)(F) [☐ Open] [1 month] —
//   👤 = also search user (typed) messages      🤖 = also search agent + tools text
//   📁 = match directories accessed             📄 = match files accessed
//   🏷 = match the session title (incl. an open session's live tab title)
//   (F) = fuzzy   ·   ☐ Open = show only sessions open in a window right now (a ROW filter)
//   With 🏷 off and both message scopes off, terms match the working directory (+ 📁/📄) only (§1a).
//   Defaults: 📁+📄+🏷 ON (fast-phase-only — in-memory, no IO); 👤/🤖/(F)/Open OFF (either message
//   scope flips on the SLOW rg+transcript content scan; fuzzy is a noisy default).
//   [1 month] cycles 1d/3d/7d/14d/1mo/3mo on click; HOVER opens a From/To range popup (Q4).
// Query grammar (ParseSessionQuery, SessionSearch.h): whitespace-split terms AND-match;
// "quoted phrase" = exact contiguous match ((F) never applies inside quotes); a bare whole
// session-id GUID matches that session + its forks by IDENTITY (paste from hooks.log works).
// Backed by the TranscriptStore sidecar index (~/.agentmaster/sessions-index/<sid>.json,
// (size,mtime)-invalidated, incrementally accumulated) and the two-phase SessionSearch:
// FAST = in-memory over the index + the history.jsonl accelerator; SLOW = rg-prefiltered
// transcript content, scope-attributed in-process, generation-cancelled on re-type.
// Rows are enriched from the registry (an OPEN session gets its per-dir color chip + Jump)
// and the observer's presence table (claude's own busy/idle/waiting heartbeat).
// XAML-Islands hard rule throughout (the Archive page's discipline): every pointer handler
// DEFERS its visual-tree mutation to a clean dispatcher tick.
//
// This file implements TerminalPage methods (same class, separate TU — the TabManagement.cpp
// pattern).

#include "pch.h"
#include "TerminalPage.h"

#include "AgentCatchLog.h" // AgentLogCaughtException — full-detail swallowed-exception forensics (type/hr/msg + throw stacks)
#include "AgentCopyActions.h" // kAutoRenameMenuLabel / kAutoRenameMenuTip — the row menu's Rename Automatically, worded once for every menu (AI_TITLES.md §13)
#include "AgentTipHelpers.h" // AgentSetTip / AgentCloseTipsIn — the shared tooltip-dismissal recipe
#include "AgentModelMenu.h" // AgentFillModelPickItems / AgentModelEditHint — the shared "Open New Session Here ▸ <model>" picker (launch-model picker)
#include "AgentMaster/LaunchPresetsOs.h" // PRESETS (HARNESSES.md): LaunchMenuEntries — the model menus list the visible presets after the models
#include "AgentStatusColors.h" // ResolveTagDisplayColor / TagColorFor — the Tags column's bookmark ribbons
#include "AgentMaster/ClaudeSpawn.h" // ClaudeProjectsDir / AppendStateLog
#include "AgentMaster/Engine.h" // EnsureClaudeAvailable (native-exe-only launch gate)
#include "AgentMaster/Persistence.h" // GetDirColor / AutoDirColorHex (the per-dir color chip)
#include "AgentMaster/ProcessInspect.h" // AnalyzeSessionTranscript / RenderSessionSummaryBox / FindPlanFileInTranscript / kSummarySepMark (detail summary box)
#include "AgentMaster/ProcessObserver.h" // Presence()
#include "AgentMaster/SessionRegistry.h"
#include "AgentMaster/SessionSearch.h" // the two-phase search
#include "AgentMaster/SessionStore.h" // durable per-session store (LoadAllStoredSessionTitles — the title overlay)
#include "AgentMaster/SessionTitler.h" // AiRetitlesInProgress / AiRetitleOnDisk — the row menu's Rename Automatically and its row's pulse (AI_TITLES.md §13)
#include "AgentMaster/TranscriptStore.h" // EnumerateTranscripts / LoadOrRefreshSessionIndex / PickDisplayTitle
#include "AgentMaster/Json.h" // SESSIONS_DB.md §8.1 — the pageSearch request / answer
#include "AgentMaster/ProfileBootstrap.h" // Profiles::detail::WideToUtf8 / Utf8ToWide (the pipe speaks UTF-8)
#include "AgentMaster/SessionDbClient.h" // SESSIONS_DB.md §8.1 — the content phase through the session database
#include "AgentMaster/SessionDbProtocol.h"
#include "AgentMaster/SessionDbRefresher.h" // the mode (Off / Shadow / On) and whether the first sweep is done

using namespace winrt;
using namespace winrt::Windows::Foundation::Collections;
using namespace winrt::Windows::System;
using namespace winrt::Windows::UI;
using namespace winrt::Windows::UI::Core;
using namespace winrt::Windows::UI::Text;
using namespace winrt::Windows::UI::Xaml::Controls;
using namespace winrt::Windows::UI::Xaml;
using namespace winrt::Windows::UI::Xaml::Media;
using namespace std::chrono_literals;
#include "TerminalPage.AgentSessionsPage.Internal.h" // the shared Sess* file-local helpers

namespace winrt::TerminalApp::implementation
{
    namespace
    {
        // Agentmaster (SESSIONS.md §9.12): the AI search's evidence for a session — the model's `why`, the one line it
        // saw when it read the session — drawn like the Telegram card's quote: a thin bar on the left, the text beside
        // it. One trimmed line under a table row's title; the whole text, wrapped, in the detail pane.
        //   why    — the model's line.
        //   wrap   — true: the whole text, wrapped (the detail pane); false: one line ending in "…" (a table row).
        //   throws — what XAML throws (hresult_error).
        Border SessAiReasonQuote(const std::wstring& why, bool wrap)
        {
            auto text = SessText(winrt::hstring{ why }, wrap ? 12 : 11, false, wrap ? 0.9 : 0.72);
            if (wrap)
            {
                text.TextWrapping(TextWrapping::Wrap);
            }
            Border quote;
            quote.Child(text);
            quote.BorderBrush(SessBrush(0xFF, 0x8A, 0x8A, 0x8A));
            quote.BorderThickness(Thickness{ 2, 0, 0, 0 });
            quote.Padding(Thickness{ 6, 0, 0, 0 });
            quote.Margin(Thickness{ 0, wrap ? 4.0 : 2.0, 0, wrap ? 4.0 : 0.0 });
            quote.HorizontalAlignment(HorizontalAlignment::Left);
            return quote;
        }
    }

    void TerminalPage::_BuildSessionsPageShell()
    {
        if (_sessionsPageHost)
        {
            return;
        }

        Grid host;
        host.Background(SessBrush(0xFF, 0x1B, 0x1B, 0x1B));
        host.RequestedTheme(ElementTheme::Dark);
        host.Visibility(Visibility::Collapsed);
        {
            const auto row = [&](double v, GridUnitType t) {
                RowDefinition r;
                r.Height(GridLengthHelper::FromValueAndType(v, t));
                host.RowDefinitions().Append(r);
            };
            row(0, GridUnitType::Auto); // 0 header (Back · title · search bar)
            row(1, GridUnitType::Star); // 1 body (table | detail)
        }

        // --- header: a TOP row (Back · title/count · the search box, stretched to the table's right
        // edge) over a FILTERS row (the scope toggles, Open/Hidden/Favorite, time window, refresh) —
        // the same title-over-actions split the Manager toolbar uses. ---
        Grid header;
        header.Margin(Thickness{ 16, 10, 16, 8 });
        {
            const auto hrow = [&](double v, GridUnitType t) {
                RowDefinition r;
                r.Height(GridLengthHelper::FromValueAndType(v, t));
                header.RowDefinitions().Append(r);
            };
            hrow(0, GridUnitType::Auto); // 0: Back · title · search
            hrow(0, GridUnitType::Auto); // 1: the filters
            hrow(0, GridUnitType::Auto); // 2: the bookmark-tag chips (collapsed while no tags exist)
        }

        // TOP row — its columns MIRROR the body below (table 0.6* · divider · detail 0.4*) so the
        // search box, stretched to fill the left column after Back + the title, ends exactly at the
        // table's right edge. Only the left column is populated; the rest is alignment space.
        Grid topRow;
        {
            const auto tcol = [&](double v, GridUnitType t) {
                ColumnDefinition c;
                c.Width(GridLengthHelper::FromValueAndType(v, t));
                topRow.ColumnDefinitions().Append(c);
            };
            tcol(0.6, GridUnitType::Star); // == body table column
            tcol(0, GridUnitType::Auto); // == body divider footprint (the spacer below)
            tcol(0.4, GridUnitType::Star); // == body detail column
        }
        Grid::SetRow(topRow, 0);
        header.Children().Append(topRow);

        // Left-column content: Back · title/count · search (the box fills the column's remainder).
        Grid topLeft;
        {
            const auto lcol = [&](double v, GridUnitType t) {
                ColumnDefinition c;
                c.Width(GridLengthHelper::FromValueAndType(v, t));
                topLeft.ColumnDefinitions().Append(c);
            };
            lcol(0, GridUnitType::Auto); // back
            lcol(0, GridUnitType::Auto); // title/count
            lcol(1, GridUnitType::Star); // search box — fills the rest of the table-width column
        }
        Grid::SetColumn(topLeft, 0);
        topRow.Children().Append(topLeft);

        Button back;
        back.Content(winrt::box_value(winrt::hstring{ L"\x2190  Back" }));
        back.VerticalAlignment(VerticalAlignment::Center);
        SessSetTip(back, L"Back", L"Close the Sessions browser and return to the tab you came from. Nothing here is changed by browsing \x2014 sessions are only ever read from disk.");
        back.Click([this](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) { ::Agentmaster::LogNav(L"sessions-page close (back)"); _HideSessionsPage(); }); // Nav audit: the EXPLICIT close (the programmatic _HideSessionsPage after a resume/fork is part of THAT action, so it isn't logged here)
        Grid::SetColumn(back, 0);
        topLeft.Children().Append(back);

        StackPanel titleStack;
        titleStack.Margin(Thickness{ 14, 0, 14, 0 });
        titleStack.VerticalAlignment(VerticalAlignment::Center);
        titleStack.Children().Append(SessText(L"Claude Code Sessions", 18, true, 1.0));
        _sessionsCountText = SessText(L"", 12, false, 0.6);
        // The count line is the page's only running commentary on WHY you are seeing this set, but it
        // says it in shorthand ("12 of 340 sessions \xB7 1 month \xB7 filtered \xB7 3 hidden") — so spell it out.
        SessSetTip(_sessionsCountText, L"Sessions listed", L"How many sessions are showing and, when something is narrowing them, how many were found in the time window before the filters ran. The notes after it name what is narrowing: the window itself, the Open / Favorite / tag / row filters, and how many you have hidden. \x201Cindexing\x201D means new content is still being folded into the search \x2014 results keep arriving while it does.");
        titleStack.Children().Append(_sessionsCountText);
        Grid::SetColumn(titleStack, 1);
        topLeft.Children().Append(titleStack);

        TextBox search;
        search.PlaceholderText(L"search for sessions");
        search.HorizontalAlignment(HorizontalAlignment::Stretch); // stretch to the table's right edge
        search.VerticalAlignment(VerticalAlignment::Center);
        SessSetTip(search, L"Search", L"Narrow the list. Every word has to match, though each may match a different field \x2014 a title, a folder, a branch, a file the session touched. Put \"quotes\" around words to match that exact phrase, and paste a session id to find that session and everything forked from it.\n\nWhat gets searched is up to the toggles below; a name match always ranks above an incidental mention deeper in a conversation.");
        _sessionsSearchBox = search;
        search.TextChanged([this](const winrt::Windows::Foundation::IInspectable& s, const TextChangedEventArgs&) {
            if (const auto tb = s.try_as<TextBox>())
            {
                if (_sessionsAiMode)
                {
                    return; // Agentmaster (SESSIONS.md §9, the AI search): the text is a REQUEST, sent with Enter — typing it filters nothing
                }
                _sessionsQueryText = std::wstring{ tb.Text() };
                if (_sessionsSearchThrottled)
                {
                    _sessionsSearchThrottled->Run(); // debounce a typing burst into one search
                }
            }
        });
        Grid::SetColumn(search, 2);
        topLeft.Children().Append(search);

        // Agentmaster (SESSIONS.md §9): the AI search — the "AI" toggle INSIDE the box (at its right
        // end, like an editor's regex toggle), the reset button right of the box, the strip in a
        // header row of its own, and the box's Enter / Escape keys (TerminalPage.AgentSessionsAi.cpp).
        // After the box is mounted: the toggle goes into the box's own grid cell, over the box.
        _BuildSessionsAiHeader(topLeft, header);

        // The divider-matching spacer (the body divider is Width 1 + 8px margins = a 17px footprint),
        // so topLeft's right edge lines up exactly with the table's right edge.
        Border topDividerSpacer;
        topDividerSpacer.Width(1);
        topDividerSpacer.Margin(Thickness{ 8, 0, 8, 0 });
        Grid::SetColumn(topDividerSpacer, 1);
        topRow.Children().Append(topDividerSpacer);

        // FILTERS row — its own line under the search box, spanning the table width via the SAME body
        // column mirror as the top row. The scope / Open / Hidden / Favorite / window / refresh controls
        // pack at the LEFT; the "✕ filter" chip is pinned to the RIGHT (the table's right edge, directly
        // under the search box's right end).
        Grid filtersRow;
        filtersRow.Margin(Thickness{ 0, 8, 0, 0 }); // gap below the search row
        {
            const auto fcol = [&](double v, GridUnitType t) {
                ColumnDefinition c;
                c.Width(GridLengthHelper::FromValueAndType(v, t));
                filtersRow.ColumnDefinitions().Append(c);
            };
            fcol(0.6, GridUnitType::Star); // == body table column
            fcol(0, GridUnitType::Auto); // == body divider footprint (the spacer below)
            fcol(0.4, GridUnitType::Star); // == body detail column
        }
        Grid::SetRow(filtersRow, 1);
        header.Children().Append(filtersRow);

        // The table-width left cell: controls (Star, left) + the filter chip (Auto, right) — separate
        // columns so they never overlap; the controls column shrinks before the chip does.
        Grid filtersLeft;
        {
            const auto flcol = [&](double v, GridUnitType t) {
                ColumnDefinition c;
                c.Width(GridLengthHelper::FromValueAndType(v, t));
                filtersLeft.ColumnDefinitions().Append(c);
            };
            flcol(1, GridUnitType::Star); // the controls
            flcol(0, GridUnitType::Auto); // the chip, right-aligned
        }
        Grid::SetColumn(filtersLeft, 0);
        filtersRow.Children().Append(filtersLeft);

        // The divider-matching spacer (Width 1 + 8px margins = 17px) so the left cell's right edge
        // lines up with the table's right edge, like the top row.
        Border filtersDividerSpacer;
        filtersDividerSpacer.Width(1);
        filtersDividerSpacer.Margin(Thickness{ 8, 0, 8, 0 });
        Grid::SetColumn(filtersDividerSpacer, 1);
        filtersRow.Children().Append(filtersDividerSpacer);

        StackPanel bar; // the left-packed controls
        bar.Orientation(Orientation::Horizontal);
        bar.Spacing(6);
        bar.VerticalAlignment(VerticalAlignment::Center);
        bar.HorizontalAlignment(HorizontalAlignment::Left);
        Grid::SetColumn(bar, 0);
        filtersLeft.Children().Append(bar);

        // "✕ filter: …" — the active row right-click "Filter" facet(s), shown only while one is set
        // (collapsed otherwise, so it takes no layout space). It reads as "search AND this filter";
        // clicking it clears ALL facets. Pinned to the RIGHT of the filters row (the table's right
        // edge). The label is rebuilt by _UpdateSessionsFilterChip; the render path keeps it in sync.
        _sessFilterChip = Button{};
        _sessFilterChip.Visibility(Visibility::Collapsed);
        _sessFilterChip.MinWidth(0);
        _sessFilterChip.HorizontalAlignment(HorizontalAlignment::Right);
        _sessFilterChip.VerticalAlignment(VerticalAlignment::Center);
        _sessFilterChip.Padding(Thickness{ 8, 2, 8, 2 });
        SessSetTip(_sessFilterChip, L"Active filter", L"The filters you picked from a row's right-click \x2192 Filter menu (same folder, same branch, same day, same fork family). They narrow the list on top of whatever the search box and the toggles already do. Click to clear all of them.");
        _sessFilterChip.Click([this](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
            Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak()]() {
                if (auto self = weak.get())
                {
                    // Move focus OFF the chip before _ClearSessionsRowFilter collapses it — collapsing
                    // the focused element forces XAML to re-home focus, which is fragile under XAML
                    // Islands. The search box is the natural landing spot (and re-arms typing).
                    if (self->_sessionsSearchBox)
                    {
                        self->_sessionsSearchBox.Focus(FocusState::Programmatic);
                    }
                    self->_ClearSessionsRowFilter();
                }
            });
        });
        Grid::SetColumn(_sessFilterChip, 1);
        filtersLeft.Children().Append(_sessFilterChip); // right column of the table-width filters cell

        // The scope toggles. A toggle flip re-runs the search (deferred through the same throttle).
        const auto onToggle = [this](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
            if (_sessionsSearchThrottled)
            {
                _sessionsSearchThrottled->Run();
            }
        };
        // Defaults: 📁/📄 ON — they ride the FAST phase only (in-memory match over the sidecar
        // index's pathsAccessed: no rg, no transcript IO — effectively free at the debounce),
        // so path queries "just work". 👤 ON too (requested default) — it flips on the SLOW phase
        // (rg across every transcript in the window + in-process rescans per search), so a search
        // now looks inside your own prompts by default; results still arrive as they are found.
        // 🤖 OFF — the heaviest scope: tool dumps raw-match almost any query, so the prefilter
        // passes most files. (F) OFF —
        // a semantics toggle (subsequence matching is noisy as a default, and its `.*?`-joined
        // rg patterns inflate the slow phase's candidate set). IsChecked is set BEFORE Click is
        // wired — and programmatic IsChecked never raises Click anyway (no spurious search).
        _sessScopeUserBtn = SessToggle(L"\U0001F464", L"Search your messages", L"Also look inside the prompts you typed. This reads the conversations themselves, so it is slower than the path scopes \x2014 on by default; results arrive as they are found.");
        _sessScopeUserBtn.IsChecked(true);
        _sessScopeUserBtn.Click(onToggle);
        bar.Children().Append(_sessScopeUserBtn);
        _sessScopeAgentBtn = SessToggle(L"\U0001F916", L"Search the agent's output", L"Also look inside the agent's replies, its thinking, and everything its tools sent or got back \x2014 that is, the conversation minus your own messages. The heaviest scope by far: tool output matches almost any word, so expect broad results.");
        _sessScopeAgentBtn.Click(onToggle);
        bar.Children().Append(_sessScopeAgentBtn);
        _sessScopeDirsBtn = SessToggle(L"\U0001F4C1", L"Search directories", L"Match the folders a session worked in \x2014 where it was launched, plus every directory its tools reached into. On by default, and instant: it reads a small index rather than the conversation.");
        _sessScopeDirsBtn.IsChecked(true);
        _sessScopeDirsBtn.Click(onToggle);
        bar.Children().Append(_sessScopeDirsBtn);
        _sessScopeFilesBtn = SessToggle(L"\U0001F4C4", L"Search files", L"Match the files a session read or edited, by their path. On by default, and instant: it reads a small index rather than the conversation.");
        _sessScopeFilesBtn.IsChecked(true);
        _sessScopeFilesBtn.Click(onToggle);
        bar.Children().Append(_sessScopeFilesBtn);
        // 🏷 — match the session TITLE: its conversation title (custom / AI / first prompt) AND the
        // live tab title of an OPEN session (the liveTitle overlay), so a renamed session is found
        // by the name shown. Fast-phase-only (in-memory, no transcript IO). DEFAULT ON — titles were
        // always matched before, so this keeps current results; uncheck to leave titles out.
        _sessScopeTitleBtn = SessToggle(L"\U0001F3F7", L"Search titles", L"Match a session's name \x2014 the title shown in the list, and the live tab name if it is open \x2014 so a session you renamed is found by the name you gave it. On by default; uncheck to search everything but the names.");
        _sessScopeTitleBtn.IsChecked(true);
        _sessScopeTitleBtn.Click(onToggle);
        bar.Children().Append(_sessScopeTitleBtn);
        _sessFuzzyBtn = SessToggle(L"F", L"Fuzzy matching", L"Loosen every scope: the letters you type only have to appear in order, with anything in between \x2014 \"agmst\" then finds \"agentmaster\". Words in \"quotes\" stay exact either way.");
        _sessFuzzyBtn.Click(onToggle);
        bar.Children().Append(_sessFuzzyBtn);

        // "Open" — a row FILTER (distinct from the content-scope glyphs above, which only widen what
        // a query matches): show ONLY sessions currently live in any Agentmaster window (registry
        // live == the solid chip), hiding archived / on-disk ones. In-memory, default OFF; flips
        // through the same throttle so it composes (AND) with the search text + the scope toggles.
        _sessOpenOnlyBtn = CheckBox{};
        _sessOpenOnlyBtn.Content(winrt::box_value(winrt::hstring{ L"Open" }));
        _sessOpenOnlyBtn.MinWidth(0);
        _sessOpenOnlyBtn.VerticalAlignment(VerticalAlignment::Center);
        SessSetTip(_sessOpenOnlyBtn, L"Open only", L"Show only the sessions that have a tab open in an Agentmaster window right now \x2014 the ones with a solid color chip. Everything closed or never opened here is hidden.");
        _sessOpenOnlyBtn.Click(onToggle);
        bar.Children().Append(_sessOpenOnlyBtn);

        // "Hidden" — a row REVEAL filter for the hidden set (AppSettings.hiddenSessionIds): the
        // sessions you right-clicked "Hide from list" AND the ones auto-hidden when their tab was
        // deleted. Default OFF: hidden sessions are filtered out of the list (the chokepoint at the
        // render below). Checked: they are shown again — dimmed, and their right-click menu offers
        // "Unhide" — so you can find and resume/unhide a deleted-or-hidden session without clearing
        // the whole set from the Settings cog. In-memory, flips through the same throttle as "Open".
        _sessHiddenBtn = CheckBox{};
        _sessHiddenBtn.Content(winrt::box_value(winrt::hstring{ L"Hidden" }));
        _sessHiddenBtn.MinWidth(0);
        _sessHiddenBtn.VerticalAlignment(VerticalAlignment::Center);
        SessSetTip(_sessHiddenBtn, L"Show hidden", L"Bring back the sessions you hid from this list. They return dimmed, with Unhide on their right-click menu \x2014 so a hidden session is still findable and resumable without clearing the whole hidden set from Settings. Hiding never touches anything on disk.");
        _sessHiddenBtn.Click(onToggle);
        bar.Children().Append(_sessHiddenBtn);

        // "Favorite" (FAVORITES.md) — a row filter: show ONLY favorited sessions (the ★ column /
        // SessionStore "favorite" key, loaded into _sessionsFavorites). Default OFF; flips through the
        // same throttle so it composes (AND) with the search text + the Open/Hidden toggles + facets.
        _sessFavOnlyBtn = CheckBox{};
        _sessFavOnlyBtn.Content(winrt::box_value(winrt::hstring{ L"Favorite" }));
        _sessFavOnlyBtn.MinWidth(0);
        _sessFavOnlyBtn.VerticalAlignment(VerticalAlignment::Center);
        SessSetTip(_sessFavOnlyBtn, L"Favorites only", L"Show only the sessions you starred. Click the star at the left of any row to favorite it \x2014 that is the mark that survives closing a session, so it's how you keep the ones worth finding again. Favorites still obey the time window.");
        _sessFavOnlyBtn.Click(onToggle);
        bar.Children().Append(_sessFavOnlyBtn);

        // Agentmaster (SESSIONS.md §10): the FOLDER FILTER — "📂 Folders ▾" opens a dropdown of the folders the
        // listed sessions worked in (their launch folders and their inferred folders), split 50/50 into RECENT
        // over MOST USED. The picked folders combine with OR, and AND with everything above
        // (TerminalPage.AgentSessionsPageActions.cpp). Before the window button: it narrows WHAT is listed,
        // like the Open / Hidden / Favorite filters beside it.
        _BuildSessionsFolderFilter(bar, host);

        // [1 month] — click cycles the presets; hover opens the From/To range popup (Q4).
        _sessWindowBtn = Button{};
        _sessWindowBtn.Content(winrt::box_value(winrt::hstring{ kSessPresets[_sessionsWindowPreset].label }));
        SessSetTip(_sessWindowBtn, L"Time window", L"List only the sessions active within this span \x2014 the bound on how far back the browser looks. Click to cycle 1d \x2192 3d \x2192 7d \x2192 14d \x2192 1mo \x2192 3mo, or just hover to set an exact From/To range instead.");
        _sessWindowBtn.Click([this](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
            // Defer — the cycle re-gathers + re-renders the table (tree mutation).
            Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak()]() {
                if (auto self = weak.get())
                {
                    self->_CycleSessionsWindow();
                }
            });
        });
        _sessWindowBtn.PointerEntered([this](const winrt::Windows::Foundation::IInspectable&, const winrt::Windows::UI::Xaml::Input::PointerRoutedEventArgs&) {
            if (!_sessRangePopup || !_sessWindowBtn || !_sessionsPageHost)
            {
                return;
            }
            // Cancel any pending hover-intent close (re-entered the button, or arrived from the popup).
            if (_sessRangeCloseTimer)
            {
                _sessRangeCloseTimer.Stop();
            }
            // Anchor the popup under the window button's CURRENT position (root-relative). The header
            // cluster moved from the right edge to just after the title, so a fixed offset no longer
            // points at the button — read its live top-left within the host instead.
            const auto pt = _sessWindowBtn.TransformToVisual(_sessionsPageHost).TransformPoint(winrt::Windows::Foundation::Point{ 0, 0 });
            _sessRangePopup.HorizontalOffset(pt.X);
            _sessRangePopup.VerticalOffset(pt.Y + _sessWindowBtn.ActualHeight() + 4);
            _sessRangePopup.IsOpen(true);
        });
        // Leaving the button schedules a close (it doesn't close immediately): there's a 4px gap
        // between the button and the popup, so an immediate close would dismiss it before the pointer
        // could cross into the card. The popup's PointerEntered cancels this; if the pointer never
        // arrives (the user just moved away from the button), the timer fires and dismisses it — the
        // fix for "the panel stays open after leaving the button without entering it".
        _sessWindowBtn.PointerExited([this](const winrt::Windows::Foundation::IInspectable&, const winrt::Windows::UI::Xaml::Input::PointerRoutedEventArgs&) {
            if (_sessRangeCloseTimer)
            {
                _sessRangeCloseTimer.Start(); // a DispatcherTimer restarts its interval on Start()
            }
        });
        bar.Children().Append(_sessWindowBtn);

        // ↻ Refresh — re-run the same gather pass that opening the page does: re-enumerate the
        // window's transcripts and load-or-refresh every sidecar index, so a session created (or
        // grown) since the page opened shows up and its new content folds into the search index.
        // The _sessionsIndexing flag dedupes against an in-flight pass, so a double-click is safe.
        // SESSIONS_DB.md §7.6: with the session database running (Shadow / On) it also asks for a sweep (a
        // `resync` on the refresher's next tick), the belt for a change the transcript watcher missed.
        _sessRefreshBtn = Button{};
        _sessRefreshBtn.Content(winrt::box_value(winrt::hstring{ L"\x21BB" }));
        SessSetTip(_sessRefreshBtn, L"Refresh", L"Look again for sessions that are new, or that have grown, since this page opened, and fold their latest content into the search index (and, with the session database on, into the database too). Safe to click twice \x2014 a scan already running isn't restarted.");
        _sessRefreshBtn.Click([this](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
            // The database's sweep: a flag the refresher's thread reads on its next tick (cheap, any thread;
            // a no-op while the database is Off — the refresher's thread is not running then).
            if (const auto& db = ::Agentmaster::SharedEngine().sessionDb; db && db->Mode() != ::Agentmaster::SessionDbMode::Off)
            {
                db->RequestResync();
                ::Agentmaster::LogNav(L"sessions refresh: the session database sweeps on its next tick");
            }
            // Defer off the click tick (the page's pointer-handler discipline); the gather itself
            // runs on a background pass and re-renders when it lands.
            Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak()]() {
                if (auto self = weak.get())
                {
                    self->_RefreshSessionsRows();
                }
            });
        });
        bar.Children().Append(_sessRefreshBtn);

        // (filtersRow — holding the left-packed controls bar + the right-pinned chip — was appended to
        // the header above; bar/chip live inside it, so nothing more to mount here.)

        // TAG CHIPS row (bookmark tags) — a third header line under the filter toggles: every GLOBAL
        // tag (the union of all sessions' SessionStore "tags" lists) as a blue, partially-transparent
        // toggle chip, sorted by max(session activity) desc like the tab menu's Tag panel. Clicking a
        // chip toggles that tag as a row-filter FACET (a row must carry ALL selected tags — facets
        // AND); an active tag also reads in the right-pinned "✕ filter: …" chip beside the toggles,
        // exactly like the dir/branch facets. The whole row collapses while no tags exist (the Auto
        // header row then takes no height), and horizontal-scrolls past a screenful of chips (the
        // global cap is 20–40, so wrap machinery isn't warranted). Columns mirror the filters row so
        // the chips span exactly the table width. Content is rebuilt by _RebuildSessionsTagChips —
        // at gather (tags load off-thread beside the favorites), on a chip toggle, on clear, and on
        // a tab-menu Tag-panel change (_ToggleSessionTag live-syncs an open page).
        Grid tagsRow;
        tagsRow.Margin(Thickness{ 0, 6, 0, 0 });
        {
            const auto gcol = [&](double v, GridUnitType t) {
                ColumnDefinition c;
                c.Width(GridLengthHelper::FromValueAndType(v, t));
                tagsRow.ColumnDefinitions().Append(c);
            };
            gcol(0.6, GridUnitType::Star); // == body table column (the chips live here)
            gcol(0, GridUnitType::Auto); // == body divider footprint
            gcol(0.4, GridUnitType::Star); // == body detail column (alignment space)
        }
        Grid::SetRow(tagsRow, 2);
        header.Children().Append(tagsRow);
        _sessTagChipsScroll = ScrollViewer{};
        _sessTagChipsScroll.HorizontalScrollBarVisibility(ScrollBarVisibility::Auto);
        _sessTagChipsScroll.VerticalScrollBarVisibility(ScrollBarVisibility::Disabled);
        _sessTagChipsScroll.HorizontalScrollMode(ScrollMode::Enabled);
        _sessTagChipsScroll.VerticalScrollMode(ScrollMode::Disabled);
        _sessTagChipsScroll.Visibility(Visibility::Collapsed); // shown by _RebuildSessionsTagChips once tags exist
        _sessTagChipsPanel = StackPanel{};
        _sessTagChipsPanel.Orientation(Orientation::Horizontal);
        _sessTagChipsPanel.Spacing(6);
        _sessTagChipsScroll.Content(_sessTagChipsPanel);
        Grid::SetColumn(_sessTagChipsScroll, 0);
        tagsRow.Children().Append(_sessTagChipsScroll);

        Grid::SetRow(header, 0);
        host.Children().Append(header);

        // --- the hover range popup: From/To date boxes + Apply (answer Q4: text boxes). Parented
        // into the page host (top-right aligned under the header) — main-tree, so typing works
        // (the XAML-Islands ContentDialog keyboard trap). ---
        {
            StackPanel card;
            card.Background(SessBrush(0xFF, 0x26, 0x26, 0x26));
            card.BorderBrush(SessBrush(0xFF, 0x3A, 0x3A, 0x3A));
            card.BorderThickness(Thickness{ 1, 1, 1, 1 });
            card.CornerRadius(winrt::Windows::UI::Xaml::CornerRadius{ 6, 6, 6, 6 });
            card.Padding(Thickness{ 10, 8, 10, 8 });
            card.Spacing(6);
            card.Children().Append(SessText(L"Range (overrides the preset)", 11, true, 0.7));
            _sessFromBox = TextBox{};
            _sessFromBox.PlaceholderText(L"from: 2026-05-10");
            _sessFromBox.Width(180);
            SessSetTip(_sessFromBox, L"Range start", L"List sessions last active on or after this date, written YYYY-MM-DD. Setting a range takes over from the time-window preset until you clear it.");
            card.Children().Append(_sessFromBox);
            _sessToBox = TextBox{};
            _sessToBox.PlaceholderText(L"to: 2026-06-10 (empty = now)");
            _sessToBox.Width(180);
            SessSetTip(_sessToBox, L"Range end", L"List sessions last active on or before this date, written YYYY-MM-DD. Leave it empty to run the range up to now.");
            card.Children().Append(_sessToBox);
            StackPanel actions;
            actions.Orientation(Orientation::Horizontal);
            actions.Spacing(6);
            Button apply;
            apply.Content(winrt::box_value(winrt::hstring{ L"Apply" }));
            SessSetTip(apply, L"Apply", L"Re-list the sessions active within the From/To dates above, in place of the time-window preset.");
            apply.Click([this](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
                Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak()]() {
                    if (auto self = weak.get())
                    {
                        self->_ApplySessionsRange();
                    }
                });
            });
            actions.Children().Append(apply);
            Button clear;
            clear.Content(winrt::box_value(winrt::hstring{ L"Preset" }));
            SessSetTip(clear, L"Preset", L"Drop the custom From/To range and go back to the time-window preset the button shows.");
            clear.Click([this](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
                Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak()]() {
                    if (auto self = weak.get())
                    {
                        self->_sessionsFromMs = 0;
                        self->_sessionsToMs = 0;
                        if (self->_sessWindowBtn)
                        {
                            self->_sessWindowBtn.Content(winrt::box_value(winrt::hstring{ kSessPresets[self->_sessionsWindowPreset].label }));
                        }
                        if (self->_sessRangePopup)
                        {
                            self->_sessRangePopup.IsOpen(false);
                        }
                        self->_RefreshSessionsRows();
                    }
                });
            });
            actions.Children().Append(clear);
            card.Children().Append(actions);
            // Entering the popup cancels the pending close that leaving the button scheduled — the
            // pointer made it across the gap, so keep the card open.
            card.PointerEntered([this](const winrt::Windows::Foundation::IInspectable&, const winrt::Windows::UI::Xaml::Input::PointerRoutedEventArgs&) {
                if (_sessRangeCloseTimer)
                {
                    _sessRangeCloseTimer.Stop();
                }
            });
            card.PointerExited([this](const winrt::Windows::Foundation::IInspectable&, const winrt::Windows::UI::Xaml::Input::PointerRoutedEventArgs&) {
                // Leave the card -> schedule a close (Apply/Preset close it outright). Deferred (not an
                // immediate IsOpen(false)) so sliding back up onto the button re-cancels it via the
                // button's PointerEntered, the symmetric twin of the button-exit path above.
                if (_sessRangeCloseTimer)
                {
                    _sessRangeCloseTimer.Start();
                }
            });

            // The shared hover-intent close timer: a short grace period that bridges the button<->popup
            // gap. Started by either PointerExited, cancelled by either PointerEntered; one tick closes.
            _sessRangeCloseTimer = winrt::Windows::UI::Xaml::DispatcherTimer{};
            _sessRangeCloseTimer.Interval(std::chrono::milliseconds{ 250 });
            _sessRangeCloseTimer.Tick([weak = get_weak()](const winrt::Windows::Foundation::IInspectable&, const winrt::Windows::Foundation::IInspectable&) {
                if (auto self = weak.get())
                {
                    if (self->_sessRangeCloseTimer)
                    {
                        self->_sessRangeCloseTimer.Stop();
                    }
                    if (self->_sessRangePopup)
                    {
                        self->_sessRangePopup.IsOpen(false);
                    }
                }
            });

            _sessRangePopup = Primitives::Popup{};
            _sessRangePopup.Child(card);
            // Top/left aligned so HorizontalOffset/VerticalOffset are root-relative (the path-picker
            // Popup recipe). The hover handler positions it under the window button's CURRENT spot via
            // TransformToVisual — the header cluster is left-aligned now, not pinned to the right edge.
            _sessRangePopup.HorizontalAlignment(HorizontalAlignment::Left);
            _sessRangePopup.HorizontalOffset(0);
            _sessRangePopup.VerticalOffset(52);
            Grid::SetRow(_sessRangePopup, 0);
            Grid::SetRowSpan(_sessRangePopup, 2);
            host.Children().Append(_sessRangePopup);
        }

        // --- body: table | detail (fixed 60/40 split — the draggable splitter is the Archive
        // page's polish; this page reuses the simpler static divider for v1). ---
        Grid body;
        body.Margin(Thickness{ 16, 0, 16, 12 });
        {
            const auto bcol = [&](double v, GridUnitType t) {
                ColumnDefinition c;
                c.Width(GridLengthHelper::FromValueAndType(v, t));
                body.ColumnDefinitions().Append(c);
            };
            bcol(0.6, GridUnitType::Star);
            bcol(0, GridUnitType::Auto);
            bcol(0.4, GridUnitType::Star);
        }

        Grid left;
        {
            const auto lrow = [&](double v, GridUnitType t) {
                RowDefinition r;
                r.Height(GridLengthHelper::FromValueAndType(v, t));
                left.RowDefinitions().Append(r);
            };
            lrow(0, GridUnitType::Auto);
            lrow(1, GridUnitType::Star);
        }
        _sessionsHeaderRow = Grid{};
        Grid::SetRow(_sessionsHeaderRow, 0);
        left.Children().Append(_sessionsHeaderRow);
        _sessionsRowsHost = StackPanel{};
        _sessionsRowsHost.Spacing(2);
        ScrollViewer leftScroll;
        leftScroll.VerticalScrollBarVisibility(ScrollBarVisibility::Auto);
        leftScroll.HorizontalScrollBarVisibility(ScrollBarVisibility::Disabled);
        leftScroll.Padding(Thickness{ 0, 0, 8, 0 });
        leftScroll.Content(_sessionsRowsHost);
        Grid::SetRow(leftScroll, 1);
        left.Children().Append(leftScroll);
        _sessionsRowsScroll = leftScroll; // keep a handle so a tab-switch away can snapshot/restore the scroll offset
        Grid::SetColumn(left, 0);
        body.Children().Append(left);

        Border divider;
        divider.Width(1);
        divider.Margin(Thickness{ 8, 10, 8, 10 });
        divider.Background(SessBrush(0x40, 0x80, 0x80, 0x80));
        Grid::SetColumn(divider, 1);
        body.Children().Append(divider);

        _sessionsDetailHost = StackPanel{};
        _sessionsDetailHost.Spacing(6);
        ScrollViewer rightScroll;
        rightScroll.VerticalScrollBarVisibility(ScrollBarVisibility::Auto);
        rightScroll.HorizontalScrollBarVisibility(ScrollBarVisibility::Disabled);
        rightScroll.Padding(Thickness{ 4, 0, 4, 0 });
        rightScroll.Content(_sessionsDetailHost);
        Grid::SetColumn(rightScroll, 2);
        body.Children().Append(rightScroll);

        Grid::SetRow(body, 1);
        host.Children().Append(body);

        // ---- LocalTooltip (AgentLocalTooltip.h): the page's designated-area tooltips ----
        // Hovering any tipped control (search box, scope toggles, rows, detail buttons, …) renders
        // its description (title + text) in ONE fixed panel at the page's TOP-RIGHT — the header's
        // right column is deliberately empty "alignment space" above the detail pane, so the panel
        // lives exactly there (right edge aligned with the detail pane's, growing only leftward; a
        // long text may extend down over the pane's top). Scoped to the whole page host; the
        // floating tips inside are suppressed (a too-narrow window falls back to them).
        // Click-through: it floats over content, so it must never eat a click.
        _sessionsLocalTip.Initialize();
        _sessionsLocalTip.SetClickThrough(true);
        _sessionsLocalTip.AttachScope(host);
        // Agentmaster (SESSIONS.md §10): the folder dropdown's card is a scope of the SAME panel. Its content
        // lives in the popup layer, so the card is marked on its own: its rows' tips render in the panel
        // instead of floating over the list (whether or not its pointer events also reach the host).
        // Attached here, not where the card is built, because a scope needs the panel initialized first.
        if (_sessFolders.card)
        {
            _sessionsLocalTip.AttachScope(_sessFolders.card);
        }
        _sessionsLocalTip.AnchorTopRightAbove(host, rightScroll, 10.0);

        this->Root().Children().Append(host);
        Grid::SetRow(host, 1);
        Grid::SetRowSpan(host, 2);
        _sessionsPageHost = host;

        // Generic overlay registration: the tab-switch seam dismisses every registered page
        // (TabManagement.cpp) — the extra hook closes the range Popup, which a collapsed host
        // would NOT hide (popups render in the popup root, not under the parent).
        _RegisterAgentPageOverlay(
            host,
            &_sessionsPageVisible,
            [weak = get_weak()]() {
                // onDismiss (a tab replaced the Manager page): close the owned popup + tooltips (a
                // collapsed host does NOT hide those), and SNAPSHOT the table's scroll offset while the
                // page is still laid out, so _RestoreAgentPageOverlays can bring it back "as I left it".
                if (const auto self = weak.get())
                {
                    if (self->_sessRangePopup)
                    {
                        self->_sessRangePopup.IsOpen(false);
                    }
                    // Agentmaster (SESSIONS.md §10): the folder dropdown is a popup as well — the collapsed
                    // host would leave it floating over the tab that replaced the page.
                    self->_CloseSessionsFoldersPopup(false);
                    if (self->_sessionsPageHost)
                    {
                        SessCloseTipsIn(self->_sessionsPageHost); // tooltips don't collapse with the host either
                    }
                    if (self->_sessionsRowsScroll)
                    {
                        self->_sessionsSavedScrollOffset = self->_sessionsRowsScroll.VerticalOffset();
                    }
                    // Agentmaster (the AI search): a page behind a tab does not show it. When no
                    // window's page does, the agent frees its index and parks its process (delayed).
                    self->_SessionsAiNotePageShown(false);
                }
            },
            [weak = get_weak()]() {
                // onRestore (the Manager page came back, this page was on-screen when left): the host was just
                // re-shown, but a Collapse drops transient view state — re-apply it. DEFER to a clean
                // tick: the re-shown ScrollViewer's content extent isn't realized yet in this pass
                // (ScrollableHeight reads 0, which would CLAMP the restore to the top — the board-column
                // recipe), and the page show re-focuses the Manager page AFTER us. On the tick:
                // force one layout so the extent is real, restore the saved scroll, then focus the search
                // box so Up/Down + typing route through the page again (matching _ShowSessionsPage).
                if (const auto self = weak.get())
                {
                    self->Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak]() {
                        const auto self = weak.get();
                        if (!self)
                        {
                            return;
                        }
                        // Agentmaster (tags perf, 2026-10-10): a tag was edited while this page was hidden
                        // (the Tags panel of a tab), so its chips and table were NOT rebuilt then
                        // (_SessionsNoteTagsChanged). Repaint them now, from _sessionsTags, which was kept
                        // in step. BEFORE the scroll restore below: a re-render resets the table's extent,
                        // and the restore then puts the offset back. Contained (Rule #18): a failed
                        // repaint must not cost the page its scroll restore and its focus.
                        if (self->_sessionsTagsDirty)
                        {
                            self->_sessionsTagsDirty = false;
                            try
                            {
                                self->_RebuildSessionsTagChips();
                                self->_RenderSessionsTable();
                            }
                            catch (...)
                            {
                                ::Agentmaster::AgentLogCaughtException(L"Sessions page restore: repaint after a tag edit made while hidden");
                            }
                        }
                        // Agentmaster (SESSIONS.md §10): inferred folders landed while the page was hidden
                        // (_InferSessionsRowDirs), so the table's folder-filter matches and its row tips are
                        // stale. Repainted here for the tag block's reasons: before the scroll restore below,
                        // and contained (Rule #18) so a failed repaint cannot cost the restore and the focus.
                        if (self->_sessFolders.renderOwed)
                        {
                            self->_sessFolders.renderOwed = false;
                            try
                            {
                                self->_RenderSessionsTable();
                            }
                            catch (...)
                            {
                                ::Agentmaster::AgentLogCaughtException(L"Sessions page restore: repaint after inferred folders landed while hidden");
                            }
                        }
                        // Agentmaster (AI_TITLES.md §13): a session got its new title while the page was hidden
                        // (_SessionsNoteRetitle): its row and, when it is the selected one, the detail's heading show the old
                        // one. Before the scroll restore below, and contained, for the tag block's reasons.
                        if (self->_sessionsTitlesDirty)
                        {
                            self->_sessionsTitlesDirty = false;
                            try
                            {
                                self->_RenderSessionsTable();
                                self->_ShowSessionsDetail(self->_sessionsSelectedId);
                            }
                            catch (...)
                            {
                                ::Agentmaster::AgentLogCaughtException(L"Sessions page restore: repaint after a new title landed while hidden");
                            }
                        }
                        if (self->_sessionsRowsScroll && self->_sessionsSavedScrollOffset > 0.0)
                        {
                            self->_sessionsRowsScroll.UpdateLayout(); // realize the extent first so ChangeView doesn't clamp to 0
                            self->_sessionsRowsScroll.ChangeView(nullptr, self->_sessionsSavedScrollOffset, nullptr, true);
                        }
                        if (self->_sessionsSearchBox)
                        {
                            self->_sessionsSearchBox.Focus(FocusState::Programmatic);
                        }
                        // Agentmaster (the AI search): the page is back on screen — its agent is in
                        // use again (the process is started again when it was parked meanwhile).
                        self->_SessionsAiNotePageShown(true);
                    });
                }
            });

        // Up/Down = move the selection through the visible rows (wraps; none selected => Down
        // picks the first, Up the last). PREVIEW (tunneling) so it wins over the focused search
        // box; the move itself is deferred to a clean tick (the page's mutation discipline —
        // _ShowSessionsDetail rebuilds the detail pane).
        host.PreviewKeyDown([this](const winrt::Windows::Foundation::IInspectable&, const winrt::Windows::UI::Xaml::Input::KeyRoutedEventArgs& e) {
            const auto k = e.Key();
            if (k != winrt::Windows::System::VirtualKey::Up && k != winrt::Windows::System::VirtualKey::Down)
            {
                return;
            }
            if (!_sessRenamingId.empty())
            {
                return; // an in-place title editor owns the keyboard — don't hijack Up/Down for row nav
            }
            if (_sessFolders.popup && _sessFolders.popup.IsOpen())
            {
                // Agentmaster (SESSIONS.md §10): the folder dropdown is open and its find box / rows have the
                // focus — the keys reach this host through the popup's parent, but the table behind the
                // dropdown must not move under it.
                return;
            }
            e.Handled(true);
            const int delta = (k == winrt::Windows::System::VirtualKey::Down) ? 1 : -1;
            Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak(), delta]() {
                if (auto self = weak.get())
                {
                    self->_MoveSessionsSelection(delta);
                }
            });
        });

        // Keystroke/toggle debounce -> one search per burst (the Archive page's throttle shape).
        _sessionsSearchThrottled = std::make_shared<ThrottledFunc<>>(
            winrt::Windows::System::DispatcherQueue::GetForCurrentThread(),
            til::throttled_func_options{
                .delay = std::chrono::milliseconds{ 250 },
                .debounce = true,
                .trailing = true,
            },
            [weak = get_weak()]() {
                if (auto self = weak.get())
                {
                    self->_RunSessionsSearch();
                }
            });

        // Slow-double-click TITLE EDIT (the Windows-Explorer rename gesture): re-clicking an
        // already-selected row arms this timer; if no fast double-tap (= resume) intervenes within
        // the system double-click time, it begins the in-place editor. The interval matches the OS so
        // the gesture feels native; a row DoubleTapped disarms it (a double-click resumes, never
        // renames). One-shot — the Tick stops it.
        _sessRenameArmTimer = winrt::Windows::UI::Xaml::DispatcherTimer{};
        _sessRenameArmTimer.Interval(std::chrono::milliseconds{ static_cast<int64_t>(::GetDoubleClickTime()) });
        _sessRenameArmTimer.Tick([weak = get_weak()](const winrt::Windows::Foundation::IInspectable&, const winrt::Windows::Foundation::IInspectable&) {
            auto self = weak.get();
            if (!self)
            {
                return;
            }
            if (self->_sessRenameArmTimer)
            {
                self->_sessRenameArmTimer.Stop(); // one-shot
            }
            const std::wstring id = self->_sessRenamePendingId;
            self->_sessRenamePendingId.clear();
            // Begin only if the armed row is still the selection and nothing else is mid-edit (a
            // double-tap would have disarmed us; a moved selection means the user went elsewhere).
            if (!id.empty() && self->_sessionsSelectedId == id && self->_sessRenamingId.empty())
            {
                self->_BeginSessionsRename(id);
            }
        });
    }

    void TerminalPage::_ShowSessionsPage()
    {
        // Nav audit BEGIN: the user opened the Sessions browser (the toolbar "Sessions" button). The build
        // is DEFERRED (the page-open crash class below), so log BEFORE it — an open-begin with no matching
        // "shown" pinpoints a crash building/showing the page.
        ::Agentmaster::LogNav(L"sessions-page open-begin");
        // DEFER the build/show off the opening click (the Archive page's pinned crash class:
        // restructuring the tree while the pointer event is still routing AVs the hit-test).
        Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak()]() {
            auto self = weak.get();
            if (!self)
            {
                return;
            }
            self->_BuildSessionsPageShell();
            if (!self->_sessionsPageHost)
            {
                return;
            }
            self->_sessionsPageHost.Visibility(Visibility::Visible);
            self->_sessionsLocalTip.Hide(); // fresh open: the description panel stays hidden until the first hover
            self->_sessionsPageVisible.store(true, std::memory_order_relaxed);
            // Mark the page logically OPEN so leaving + returning to the Manager page restores it as left
            // (the tab-switch seam only collapses; this intent is what tells it to re-open on return).
            self->_SetAgentPageOverlayOpenIntent(&self->_sessionsPageVisible, true);
            // Agentmaster (TAB_STRIP.md "Never from above the open side panel"): the page now covers the side panel, so the
            // auto-hiding tab row may come out from the whole top edge again (_TabRowNoRevealEnds answers none while it
            // shows). Change-gated, noexcept.
            self->_ApplyTabRowAutoHide();
            // Agentmaster (UI_THREAD.md §20i item 6): the side panel's summary is covered too — it sleeps until the page closes.
            // Change-gated, noexcept.
            self->_SidePanelSyncSummaryView();
            ::Agentmaster::LogNav(L"sessions-page shown"); // END (pairs with open-begin): the page is up; rows render async next
            if (self->_sessionsSearchBox)
            {
                // Focus INTO the page so keyboard events route through its host (a covered
                // element behind the page would otherwise keep them on a sibling branch) —
                // typing searches immediately, Up/Down navigate the rows.
                self->_sessionsSearchBox.Focus(FocusState::Programmatic);
            }
            self->_RefreshSessionsRows(); // gather + index on a background pass, then render
            self->_SessionsAiNotePageShown(true); // Agentmaster (the AI search): a page that opens with it on starts the agent's process now; its index follows the gather above
        });
    }

    void TerminalPage::_HideSessionsPage()
    {
        if (!_sessionsPageHost)
        {
            return;
        }
        // Clear the restore-on-return intent SYNCHRONOUSLY (before the deferred collapse). An explicit
        // hide must win over a concurrent tab-switch dismiss — e.g. a Resume/Fork selects the new tab
        // (firing _DismissAgentPageOverlays synchronously) BEFORE this Hide runs; keying restore on this
        // intent, not that transient collapse, keeps a "closed" page from re-opening on return to Manager.
        _SetAgentPageOverlayOpenIntent(&_sessionsPageVisible, false);
        Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak()]() {
            auto self = weak.get();
            if (self && self->_sessionsPageHost)
            {
                // Tooltips are popups too — collapsing the host does NOT hide an open one
                // (the same popup-root reason the range popup is closed explicitly here).
                SessCloseTipsIn(self->_sessionsPageHost);
                // The LocalTooltip panel is in-tree (it collapses with the host), but an explicit
                // close also drops its sticky content + hover throttle, so a RE-open starts
                // hidden-until-hover. (A tab-switch away deliberately does NOT hide it — the page
                // restores "as I left it", panel included, like the scroll offset.)
                self->_sessionsLocalTip.Hide();
                self->_sessionsPageHost.Visibility(Visibility::Collapsed);
                self->_sessionsPageVisible.store(false, std::memory_order_relaxed);
                // Agentmaster (TAB_STRIP.md "Never from above the open side panel"): the side panel is on screen again, so
                // the top edge above it stops revealing the auto-hidden tab row. Change-gated, noexcept.
                self->_ApplyTabRowAutoHide();
                // Agentmaster (UI_THREAD.md §20i item 6): the side panel's summary is on screen again — it wakes and catches up.
                // Change-gated, noexcept.
                self->_SidePanelSyncSummaryView();
                // Agentmaster (the AI search): this page does not show it any more. When no window's
                // page does, the agent frees its session index and parks its process.
                self->_SessionsAiNotePageShown(false);
                if (self->_sessRangePopup)
                {
                    self->_sessRangePopup.IsOpen(false);
                }
                self->_CloseSessionsFoldersPopup(false); // Agentmaster (SESSIONS.md §10): the folder dropdown is a popup too — a collapsed host does not hide it
                // Drop any in-flight title editing so a re-open starts clean (no stray pending arm,
                // no half-built editor surviving the collapse).
                self->_DisarmSessionsRenameTimer();
                self->_sessRenamingId.clear();
                self->_sessRenameBox = nullptr;
            }
        });
    }

    int64_t TerminalPage::_SessionsCutoffFromMs() const
    {
        if (_sessionsFromMs > 0)
        {
            return _sessionsFromMs; // custom range wins
        }
        const int days = kSessPresets[std::clamp(_sessionsWindowPreset, 0, kSessPresetCount - 1)].days;
        return SessNowMs() - static_cast<int64_t>(days) * 86400000LL;
    }

    void TerminalPage::_CycleSessionsWindow()
    {
        _sessionsFromMs = 0; // a preset click drops any custom range
        _sessionsToMs = 0;
        _sessionsWindowPreset = (_sessionsWindowPreset + 1) % kSessPresetCount;
        if (_sessWindowBtn)
        {
            _sessWindowBtn.Content(winrt::box_value(winrt::hstring{ kSessPresets[_sessionsWindowPreset].label }));
        }
        if (_sessRangePopup)
        {
            _sessRangePopup.IsOpen(false);
        }
        _RefreshSessionsRows();
    }

    void TerminalPage::_ApplySessionsRange()
    {
        if (!_sessFromBox || !_sessToBox)
        {
            return;
        }
        const int64_t from = SessParseDateBox(_sessFromBox.Text());
        int64_t to = SessParseDateBox(_sessToBox.Text());
        if (to > 0)
        {
            to += 86400000LL - 1; // inclusive end-of-day
        }
        if (from <= 0 && to <= 0)
        {
            return; // nothing parseable — keep the current window
        }
        _sessionsFromMs = from > 0 ? from : 1; // 1 = "explicit range, open start"
        _sessionsToMs = to;
        if (_sessWindowBtn)
        {
            _sessWindowBtn.Content(winrt::box_value(winrt::hstring{ L"custom" }));
        }
        if (_sessRangePopup)
        {
            _sessRangePopup.IsOpen(false);
        }
        _RefreshSessionsRows();
    }

    // Gather + index the window's sessions OFF-THREAD, then render. The first-ever pass over a
    // large window builds every sidecar (a full transcript parse — tens of seconds on a cold
    // multi-GB corpus); every later pass is (size,mtime) sidecar hits + incremental suffixes (ms).
    winrt::fire_and_forget TerminalPage::_RefreshSessionsRows()
    {
        if (_sessionsIndexing.exchange(true))
        {
            co_return; // one pass at a time; the runner re-renders when it lands
        }
        auto weakThis{ get_weak() };
        // Agentmaster (terminate-net): the OFF-THREAD gather parses transcripts (a corrupt/huge .jsonl,
        // filesystem errors, bad_alloc) and the foreground resume can throw at window teardown — any of
        // it escaping this fire_and_forget would std::terminate the app. Worse, a throw would strand
        // _sessionsIndexing TRUE forever (the exchange gate above), so the Sessions page could never
        // refresh again — the catch RE-ARMS it (atomic — safe from whichever thread threw) + logs.
        try
        {
        const int64_t fromMs = _SessionsCutoffFromMs();
        const int64_t toMs = _sessionsToMs;
        if (_sessionsCountText)
        {
            _sessionsCountText.Text(L"indexing\x2026");
        }
        // Agentmaster (SESSIONS.md §10, the folder filter): a COPY of the inferred-folder cache and of the git
        // arm's setting, for the background loop below (the cache is a UI-thread member). A session whose
        // transcript and git setting are unchanged takes its inferred folder from the copy; every other one
        // becomes a job of the follow-up pass (_InferSessionsRowDirs) — never work done here, because .git
        // probes on a cold disk cache measured 6.6 s for one month of sessions, and the table must not wait.
        const bool inferGit = _appSettings.inferGitRoot;
        const auto inferCache = _sessionsInferredDirCache;
        std::vector<_SessionsInferJob> inferJobs;

        co_await winrt::resume_background();

        const auto refs = ::Agentmaster::EnumerateTranscripts(fromMs);
        std::vector<::Agentmaster::SessionIndexEntry> entries;
        entries.reserve(refs.size());
        std::vector<_SessionsRow> rows;
        rows.reserve(refs.size());
        const int64_t now = SessNowMs();
        for (const auto& ref : refs)
        {
            auto e = ::Agentmaster::LoadOrRefreshSessionIndex(ref);
            if (!e.valid)
            {
                continue; // swept mid-listing
            }
            _SessionsRow r;
            r.id = ref.sessionId;
            r.path = ref.path;
            r.title = ::Agentmaster::PickDisplayTitle(e.stats.customTitle, e.stats.aiTitle, e.stats.summary, e.stats.firstUserPrompt);
            if (r.title.empty())
            {
                r.title = L"(no prompt yet)";
            }
            r.dir = !e.stats.cwd.empty() ? e.stats.cwd : ref.projectDirLeaf;
            r.branch = e.stats.gitBranch;
            r.fork = !e.stats.forkedFromId.empty();
            r.forkedFromId = e.stats.forkedFromId;
            // Fork-aware created; line-derived last activity with mtime as the fallback (§5/§6).
            r.createdMs = r.fork ? ref.birthMs : (e.stats.firstTimestampMs != 0 ? e.stats.firstTimestampMs : ref.birthMs);
            r.lastActivityMs = e.stats.lastTimestampMs != 0 ? e.stats.lastTimestampMs : ref.mtimeMs;
            r.sizeBytes = ref.sizeBytes;
            r.msgs = e.stats.userPrompts;
            r.tools = e.stats.toolUses;
            r.contextTokens = e.stats.contextTokens; // the compact "Ctx" column (the sidecar index carries it for EVERY on-disk session)
            // The custom To bound filters on last activity (the From bound rode the enumeration).
            if (toMs > 0 && r.lastActivityMs > toMs)
            {
                continue;
            }
            // Agentmaster (SESSIONS.md §10): the session's inferred folder. A cache entry counts only for the
            // SAME transcript (size, mtime — a grown transcript can move the answer) and the same git arm;
            // a session that touched no path has nothing to infer (its folder is its launch folder), so it
            // never becomes a job.
            if (const auto ic = inferCache.find(r.id); ic != inferCache.end() && ic->second.sizeBytes == e.sizeBytes && ic->second.mtimeMs == e.mtimeMs && ic->second.git == inferGit)
            {
                r.inferredDir = ic->second.inferred;
            }
            else if (!e.stats.pathsAccessed.empty())
            {
                inferJobs.push_back(_SessionsInferJob{ r.id, r.dir, e.sizeBytes, e.mtimeMs, e.stats.pathsAccessed });
            }
            rows.push_back(std::move(r));
            entries.push_back(std::move(e));
        }

        // Durable-title overlay (SessionStore): a session we have a STORED title for — set in any
        // window when we launched / renamed / restored it (Rule #11), and kept across windows + runs
        // even after it closed — shows that title instead of the transcript-derived one, and folds it
        // into the search haystack (liveTitle) so a historical session is findable by the name we gave
        // it. ONE sparse dir scan (only titled sessions have a file); fine off-thread. The registry-
        // LIVE override below (UI thread) still wins for sessions open right now (the freshest tab
        // title). rows[i] <-> entries[i] are built 1:1 above.
        const auto storedTitles = ::Agentmaster::LoadAllStoredSessionTitles();
        if (!storedTitles.empty())
        {
            for (size_t i = 0; i < rows.size(); ++i)
            {
                const auto it = storedTitles.find(rows[i].id);
                if (it != storedTitles.end() && !it->second.empty())
                {
                    rows[i].title = it->second;
                    if (i < entries.size())
                    {
                        entries[i].liveTitle = it->second;
                    }
                }
            }
        }
        // Favorites (FAVORITES.md): the durable star set, the same SessionStore — ONE sparse dir scan
        // (only favorited/titled sessions have a file). Drives the ★ column + the "Favorite" filter.
        // Assigned to the member on the foreground resume below (this is the background pass).
        auto favorites = ::Agentmaster::LoadAllFavoriteSessions();
        // Bookmark tags: the durable per-session tag lists, the same store + the same one sparse
        // scan idiom. Drives the header TAG CHIPS row + the tag facet of the row filter.
        auto sessionTags = ::Agentmaster::LoadAllSessionTags();
        (void)now;

        co_await winrt::resume_foreground(Dispatcher());
        auto self = weakThis.get();
        if (!self)
        {
            co_return;
        }
        self->_sessionsIndexing.store(false);
        self->_sessionsRows = std::move(rows);
        self->_sessionsEntries = std::move(entries);
        self->_sessionsFavorites = std::move(favorites); // FAVORITES.md: the ★ set drives the star column + the Favorite filter
        self->_sessionsTags = std::move(sessionTags); // bookmark tags: sid -> tags, behind the TAG CHIPS row + the tag facet
        self->_sessionsTitlesDirty = false; // AI_TITLES.md §13: the fresh load reads every title as it is now
        self->_sessionsTagsDirty = false; // this pass re-lists the chips and re-renders the table below, from the fresh load — nothing is owed any more (tags perf, 2026-10-10)
        // A session OPEN in any Agentmaster window (live in the process-wide registry) shows its
        // REAL tab title — SessionInfo.title, the ONE value Explorer name / tab / persistence all
        // share (Rule #11) — instead of the transcript-derived PickDisplayTitle: an in-app rename
        // is reflected here, and a same-dir clash reads its tab name. Baked into the stored rows
        // (here, on the UI thread — the registry is a `this` member, off-limits to the background
        // gather) so display, sort, the detail pane, AND fork-naming all agree on it. The SAME real
        // title is mirrored onto the matching index entry's liveTitle overlay so the 🏷 title search
        // finds an open session by the name shown (rows ↔ entries are built 1:1; the id guard keeps
        // it safe either way). An on-disk (archived / never-opened) session keeps its derived title.
        // Registry Get is mutex-guarded.
        if (self->_sessionRegistry)
        {
            for (size_t i = 0; i < self->_sessionsRows.size(); ++i)
            {
                auto& r = self->_sessionsRows[i];
                const auto reg = self->_sessionRegistry->Get(r.id);
                if (!(reg && reg->live && !reg->title.empty()))
                {
                    continue;
                }
                r.title = reg->title;
                if (i < self->_sessionsEntries.size() && self->_sessionsEntries[i].sessionId == r.id)
                {
                    self->_sessionsEntries[i].liveTitle = reg->title; // make the live tab title searchable (🏷)
                }
            }
        }
        // Agentmaster (the AI search, SESSIONS.md §9): this pass replaced the rows, so the AI list's
        // rows OUTSIDE the page's window are gone — put them back before the render below; and the
        // agent may read its index now (the sidecar files of the window are current).
        self->_SessionsAiAfterGather();
        self->_RebuildSessionsTagChips(); // bookmark tags: (re)list the header chips from the fresh tag load (also prunes a facet whose tag vanished)
        self->_RunSessionsSearch(); // re-applies the current query (incl. the empty one) + renders
        // Agentmaster (SESSIONS.md §10, the folder filter): these rows are the folder dropdown's new universe.
        // The generation bumps on EVERY landed gather, so an inference pass of an older gather still feeds the
        // cache but never writes into these rows; this gather's cache misses go to a pass of their own, which
        // fills their inferred folders and repaints when it lands.
        const uint64_t gatherGen = ++self->_sessionsGatherGen;
        if (!inferJobs.empty())
        {
            self->_InferSessionsRowDirs(std::move(inferJobs), inferGit, gatherGen);
        }
        if (self->_sessFolders.popup && self->_sessFolders.popup.IsOpen())
        {
            self->_RebuildSessionsFolderLists(); // an open dropdown re-lists from the new rows
        }
        }
        catch (...)
        {
            if (const auto self = weakThis.get())
            {
                self->_sessionsIndexing.store(false); // re-arm the one-pass gate (see the note above)
            }
            ::Agentmaster::AgentLogCaughtException(L"_RefreshSessionsRows");
        }
    }

    namespace
    {
        // The content phase through the session database (SESSIONS_DB.md §8.1), in the slow phase's shapes.
        struct SessDbContentHits
        {
            bool ok{ false }; // the service answered
            std::wstring error; // why not, when !ok
            int64_t ms{ 0 }; // the round trip
            std::wstring timings; // the service's own step times (Shadow logs them)
            std::unordered_map<std::wstring, int> counts; // session id -> matched blocks
            std::unordered_map<std::wstring, std::vector<std::wstring>> snippets; // session id -> "👤 …" / "🤖 …"
        };

        // Ask the profile's service for the page's CONTENT matches: its 👤 / 🤖 scopes (names and paths stay in the
        // page's fast phase), its window, its fuzzy switch. Only rows with content hits count, like the slow phase.
        // Runs on a background thread. Never throws (an exception is logged and reads as !ok).
        //   profile  — the active profile (the service's pipe derives from it).
        //   q        — the page's parsed query and scope switches.
        //   afterMs / beforeMs — the page's window in Unix ms (0 = open).
        SessDbContentHits SessSearchContentOnService(const std::wstring& profile, const ::Agentmaster::SessionQuery& q, int64_t afterMs, int64_t beforeMs)
        {
            SessDbContentHits out;
            try
            {
                namespace json = ::Agentmaster::json;
                const ULONGLONG t0 = ::GetTickCount64();
                json::Value scopes = json::Value::MkObj();
                scopes.Set(L"title", json::Value::MkBool(false));
                scopes.Set(L"dirs", json::Value::MkBool(false));
                scopes.Set(L"files", json::Value::MkBool(false));
                scopes.Set(L"prompt", json::Value::MkBool(q.scopeUser));
                scopes.Set(L"reply", json::Value::MkBool(q.scopeAgent));
                scopes.Set(L"tool", json::Value::MkBool(q.scopeAgent)); // today's 🤖 reads tool inputs and results too
                scopes.Set(L"subagent", json::Value::MkBool(false)); // today's search never reads subagents (parity in Shadow)
                json::Value params = json::Value::MkObj();
                params.Set(L"query", json::Value::MkStr(q.text));
                params.Set(L"scopes", std::move(scopes));
                params.Set(L"fuzzy", json::Value::MkBool(q.fuzzy));
                params.Set(L"afterMs", json::Value::MkNum(static_cast<double>(afterMs)));
                params.Set(L"beforeMs", json::Value::MkNum(static_cast<double>(beforeMs)));
                params.Set(L"limit", json::Value::MkNum(5000));
                params.Set(L"snippets", json::Value::MkNum(3));
                ::Agentmaster::SessionDb::ServiceClient client{ profile };
                std::string answer;
                if (!client.Connect(false, 2000, out.error) ||
                    !client.Call(::Agentmaster::SessionDbProtocol::kPageSearch, ::Agentmaster::Profiles::detail::WideToUtf8(json::Dump(params)), answer, 15000, out.error))
                {
                    return out;
                }
                out.ms = static_cast<int64_t>(::GetTickCount64() - t0);
                const auto env = json::Parse(::Agentmaster::Profiles::detail::Utf8ToWide(answer));
                const json::Value* result = env ? env->Find(L"result") : nullptr;
                if (!result)
                {
                    out.error = env && env->Find(L"error") ? env->Find(L"error")->StrAt(L"message", L"failed") : std::wstring{ L"an unreadable answer" };
                    return out;
                }
                out.timings = result->StrAt(L"timings");
                if (const json::Value* rows = result->Find(L"rows"); rows && rows->type == json::Value::Type::Arr)
                {
                    for (const auto& row : rows->arr)
                    {
                        const int64_t hits = row.I64At(L"hits");
                        if (hits <= 0)
                        {
                            continue; // a name / folder match: the fast phase owns those
                        }
                        const std::wstring id = row.StrAt(L"id");
                        out.counts[id] = static_cast<int>(hits);
                        auto& sn = out.snippets[id];
                        if (const json::Value* snips = row.Find(L"snippets"); snips && snips->type == json::Value::Type::Arr)
                        {
                            for (const auto& sv : snips->arr)
                            {
                                const int64_t role = sv.I64At(L"role");
                                // The slow phase's two prefixes: typed prompts (and history.jsonl) 👤, everything else 🤖.
                                const bool user = role == 1 || role == 7 || sv.BoolAt(L"history");
                                sn.push_back(std::wstring{ user ? L"👤 " : L"🤖 " } + sv.StrAt(L"text"));
                            }
                        }
                    }
                }
                out.ok = true;
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"SessSearchContentOnService");
                out.ok = false;
                out.error = L"the request failed";
            }
            return out;
        }

        // The first few ids of a set, short, for a log line.
        std::wstring SessFewIds(const std::vector<std::wstring>& ids)
        {
            std::wstring out;
            for (size_t i = 0; i < ids.size() && i < 8; ++i)
            {
                out += (i ? L", " : L"") + ids[i].substr(0, 8);
            }
            if (ids.size() > 8)
            {
                out += L", +" + std::to_wstring(ids.size() - 8);
            }
            return out.empty() ? std::wstring{ L"none" } : out;
        }
    }

    // The two-phase search. FAST runs inline (in-memory over the index entries); the history
    // accelerator + the SLOW content phase run on a background pass, generation-cancelled.
    // SESSIONS_DB.md §8.1: with the session database On (and its first sweep done) the content phase asks the
    // service instead of scanning the transcripts; in Shadow both run and [sessdb-diff] logs where they differ.
    winrt::fire_and_forget TerminalPage::_RunSessionsSearch()
    {
        const uint64_t gen = ++_sessionsSearchGen;

        // Agentmaster (terminate-net): the fast phase builds regexes from the raw query, the slow phase
        // spawns rg + reads transcripts off-thread, and the foreground re-render can throw at window
        // teardown — any of it escaping this fire_and_forget would std::terminate the app over a search.
        // Contain + log; no state to re-arm (the generation counter supersedes naturally on re-type).
        try
        {
        ::Agentmaster::SessionQuery q;
        q.text = _sessionsQueryText;
        // scopeTitle defaults ON (SessionQuery default true): a null button can't silently drop it.
        q.scopeTitle = !_sessScopeTitleBtn || (_sessScopeTitleBtn.IsChecked() && _sessScopeTitleBtn.IsChecked().Value());
        q.scopeUser = _sessScopeUserBtn && _sessScopeUserBtn.IsChecked() && _sessScopeUserBtn.IsChecked().Value();
        q.scopeAgent = _sessScopeAgentBtn && _sessScopeAgentBtn.IsChecked() && _sessScopeAgentBtn.IsChecked().Value();
        q.scopeDirs = _sessScopeDirsBtn && _sessScopeDirsBtn.IsChecked() && _sessScopeDirsBtn.IsChecked().Value();
        q.scopeFiles = _sessScopeFilesBtn && _sessScopeFilesBtn.IsChecked() && _sessScopeFilesBtn.IsChecked().Value();
        q.fuzzy = _sessFuzzyBtn && _sessFuzzyBtn.IsChecked() && _sessFuzzyBtn.IsChecked().Value();

        // Phase 1 — fast, inline.
        const auto fastIds = ::Agentmaster::SearchIndexFast(_sessionsEntries, q);
        _sessionsFastIds.clear();
        _sessionsFastIds.insert(fastIds.begin(), fastIds.end());
        _sessionsHitCounts.clear();
        _sessionsHitSnippets.clear();
        _RenderSessionsTable();

        // Nav audit (debounced — one per settled query, not per keystroke): the query, the active
        // scopes, and the fast-phase hit count. The companion "search-done … content=N" below lands
        // when the background content scan finishes. Together they show exactly what a search
        // surfaced — the context that was missing when "browse" turned up an unexpected session.
        if (!q.text.empty())
        {
            std::wstring scopes;
            if (q.scopeTitle) scopes += L"title,";
            if (q.scopeUser) scopes += L"user,";
            if (q.scopeAgent) scopes += L"agent,";
            if (q.scopeDirs) scopes += L"dirs,";
            if (q.scopeFiles) scopes += L"files,";
            if (q.fuzzy) scopes += L"fuzzy,";
            if (!scopes.empty()) scopes.pop_back();
            ::Agentmaster::LogNav(L"sessions search q=\"" + q.text + L"\" scopes=[" + scopes + L"] fast=" + std::to_wstring(_sessionsFastIds.size()));
        }

        if (q.text.empty() || (!q.scopeUser && !q.scopeAgent))
        {
            co_return; // title/dir/path matching is fully covered by the fast phase (§1a)
        }

        // Phase 2 — background: the history accelerator (👤) + the rg-prefiltered content scan.
        std::vector<::Agentmaster::TranscriptRef> refs;
        refs.reserve(_sessionsEntries.size());
        for (const auto& e : _sessionsEntries)
        {
            ::Agentmaster::TranscriptRef r;
            r.sessionId = e.sessionId;
            r.path = e.path;
            r.sizeBytes = e.sizeBytes;
            r.mtimeMs = e.mtimeMs;
            r.birthMs = e.birthMs;
            refs.push_back(std::move(r));
        }
        auto weakThis{ get_weak() };
        // SESSIONS_DB.md §8.1: the mode and the page's window, read on the UI thread before the background hop.
        const auto& sessionDb = ::Agentmaster::SharedEngine().sessionDb;
        const auto dbMode = sessionDb ? sessionDb->Mode() : ::Agentmaster::SessionDbMode::Off;
        const bool dbReady = sessionDb && sessionDb->Ready();
        const int64_t dbAfterMs = _SessionsCutoffFromMs();
        const int64_t dbBeforeMs = _sessionsToMs;
        const std::wstring dbProfile = ::Agentmaster::AgentmasterStateDir();

        co_await winrt::resume_background();

        const auto cancelled = [weakThis, gen]() {
            const auto s = weakThis.get();
            return !s || s->_sessionsSearchGen.load() != gen;
        };
        std::unordered_map<std::wstring, int> counts;
        std::unordered_map<std::wstring, std::vector<std::wstring>> snippets;
        bool servedByDb = false;
        if (dbMode == ::Agentmaster::SessionDbMode::On && dbReady)
        {
            auto db = SessSearchContentOnService(dbProfile, q, dbAfterMs, dbBeforeMs);
            if (db.ok)
            {
                counts = std::move(db.counts);
                snippets = std::move(db.snippets);
                servedByDb = true;
            }
            else
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[sessdb] the Sessions page searched the transcripts instead: " + db.error + L"\n");
            }
        }
        const ULONGLONG transcriptsStart = ::GetTickCount64();
        if (!servedByDb && q.scopeUser)
        {
            for (auto& [sid, hit] : ::Agentmaster::SearchHistoryPrompts(SessHistoryPath(), q, 3))
            {
                counts[sid] += hit.hitCount;
                auto& sn = snippets[sid];
                for (auto& s : hit.snippets)
                {
                    if (sn.size() < 3)
                    {
                        sn.push_back(L"\U0001F464 " + s);
                    }
                }
            }
        }
        if (!servedByDb && !cancelled())
        {
            for (auto& hit : ::Agentmaster::SearchTranscriptsSlow(refs, q, 3, cancelled))
            {
                counts[hit.sessionId] += hit.hitCount;
                auto& sn = snippets[hit.sessionId];
                for (auto& s : hit.snippets)
                {
                    if (sn.size() < 6)
                    {
                        sn.push_back(std::move(s));
                    }
                }
            }
        }
        // Shadow: the same content search through the database, compared on the page's own sessions (the
        // database also keeps sessions whose transcript Claude deleted, D7, which the page does not list).
        if (!servedByDb && dbMode == ::Agentmaster::SessionDbMode::Shadow && !cancelled())
        {
            const int64_t transcriptsMs = static_cast<int64_t>(::GetTickCount64() - transcriptsStart);
            const auto db = SessSearchContentOnService(dbProfile, q, dbAfterMs, dbBeforeMs);
            if (db.ok)
            {
                std::unordered_set<std::wstring> listed;
                for (const auto& r : refs)
                {
                    listed.insert(r.sessionId);
                }
                std::vector<std::wstring> onlyOld, onlyDb;
                size_t dbListed = 0;
                for (const auto& [id, n] : counts)
                {
                    if (!db.counts.count(id))
                    {
                        onlyOld.push_back(id);
                    }
                }
                for (const auto& [id, n] : db.counts)
                {
                    if (!listed.count(id))
                    {
                        continue;
                    }
                    ++dbListed;
                    if (!counts.count(id))
                    {
                        onlyDb.push_back(id);
                    }
                }
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[sessdb-diff] search \"" + q.text + L"\": transcripts " + std::to_wstring(counts.size()) +
                                                                L" session(s) in " + std::to_wstring(transcriptsMs) + L" ms, database " +
                                                                std::to_wstring(dbListed) + L" in " + std::to_wstring(db.ms) + L" ms" +
                                                                (onlyOld.empty() && onlyDb.empty() ? std::wstring{ L"; the same sessions" }
                                                                                                   : L"; only in the transcripts: " + SessFewIds(onlyOld) +
                                                                                                         L"; only in the database: " + SessFewIds(onlyDb)) +
                                                                L" (" + db.timings + L")\n");
            }
            else
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[sessdb-diff] search \"" + q.text + L"\": the database did not answer: " + db.error + L"\n");
            }
        }

        co_await winrt::resume_foreground(Dispatcher());
        auto self = weakThis.get();
        if (!self || self->_sessionsSearchGen.load() != gen)
        {
            co_return; // a newer query superseded this pass
        }
        self->_sessionsHitCounts = std::move(counts);
        self->_sessionsHitSnippets = std::move(snippets);
        self->_RenderSessionsTable();
        ::Agentmaster::LogNav(L"sessions search-done q=\"" + q.text + L"\" content=" + std::to_wstring(self->_sessionsHitCounts.size()) + L" (slow phase)"); // the content-scan matches just landed + re-sorted the table
        if (!self->_sessionsSelectedId.empty())
        {
            self->_ShowSessionsDetail(self->_sessionsSelectedId); // refresh the snippets pane
        }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_RunSessionsSearch");
        }
    }

    // Agentmaster (tags perf, 2026-10-10): the mark on a row's Tags cell (its FrameworkElement.Tag) —
    // how _UpdateSessionsRowTags finds that cell again among the row grid's children. Besides it only the
    // title (the mark below) sets a Tag.
    static constexpr std::wstring_view kSessTagsCellMark{ L"am-tags-cell" };
    // Agentmaster (AI_TITLES.md §13): the mark on a row's TITLE (the Border around its text) — how _SessionsRowTitleElement
    // finds it again to pulse it, whether it is the title cell itself or stands over an AI list row's evidence line.
    static constexpr std::wstring_view kSessTitleMark{ L"am-title" };

    // Agentmaster (tags perf, 2026-10-10): see TerminalPage.h. The body is the Tags-cell block that
    // _RenderSessionsTable held inline, moved here unchanged so the one-row update draws the very same cell.
    StackPanel TerminalPage::_MakeSessionsTagsCell(const std::vector<std::wstring>& tglist, const std::map<std::wstring, std::wstring>& sessTagColors)
    {
        StackPanel tagsCell;
        tagsCell.Orientation(Orientation::Horizontal);
        tagsCell.Spacing(2);
        tagsCell.VerticalAlignment(VerticalAlignment::Center);
        tagsCell.HorizontalAlignment(HorizontalAlignment::Center); // centered in the fixed 4-ribbon cell
        constexpr size_t kSessMaxTagRibbons = 4; // the fixed cell holds exactly 4 ribbons
        const bool overflow = tglist.size() > kSessMaxTagRibbons;
        const size_t ribbonsToShow = overflow ? (kSessMaxTagRibbons - 1) : tglist.size(); // >4 => 3 ribbons + "+N"
        for (size_t i = 0; i < ribbonsToShow; ++i)
        {
            winrt::Windows::UI::Xaml::Shapes::Polygon ribbon; // the tab badges' 6.5x9.3 bookmark shape
            ribbon.Points().Append(winrt::Windows::Foundation::Point{ 0.0f, 0.0f });
            ribbon.Points().Append(winrt::Windows::Foundation::Point{ 6.5f, 0.0f });
            ribbon.Points().Append(winrt::Windows::Foundation::Point{ 6.5f, 9.3f });
            ribbon.Points().Append(winrt::Windows::Foundation::Point{ 3.25f, 6.5f });
            ribbon.Points().Append(winrt::Windows::Foundation::Point{ 0.0f, 9.3f });
            ribbon.Fill(SolidColorBrush{ ResolveTagDisplayColor(tglist[i], sessTagColors) });
            ribbon.Stroke(SolidColorBrush{ winrt::Windows::UI::Colors::Black() });
            ribbon.StrokeThickness(0.75);
            ribbon.VerticalAlignment(VerticalAlignment::Center);
            const winrt::hstring tagName{ tglist[i] };
            ribbon.PointerEntered([this, tagName](const winrt::Windows::Foundation::IInspectable& s, auto&&) {
                if (const auto el = s.try_as<winrt::Windows::UI::Xaml::UIElement>())
                {
                    _OnTagBadgeHoverBegin(tagName, el);
                }
            });
            ribbon.PointerExited([this](auto&&, auto&&) {
                _OnTagBadgeHoverEnd();
            });
            tagsCell.Children().Append(ribbon);
        }
        if (overflow)
        {
            auto more = SessText(winrt::hstring{ L"+" + std::to_wstring(tglist.size() - ribbonsToShow) }, 9, false, 0.6);
            more.VerticalAlignment(VerticalAlignment::Center);
            more.IsHitTestVisible(false);
            tagsCell.Children().Append(more);
        }
        Grid::SetColumn(tagsCell, 0);
        tagsCell.Tag(winrt::box_value(winrt::hstring{ kSessTagsCellMark })); // found again by _UpdateSessionsRowTags
        return tagsCell;
    }

    // Agentmaster (tags perf, 2026-10-10): see TerminalPage.h. The row is found by the session id its
    // Border carries as its Tag (the selection highlight's lookup, _UpdateSessionsSelectionHighlight).
    bool TerminalPage::_UpdateSessionsRowTags(const std::wstring& sessionId)
    {
        if (!_sessionsRowsHost || sessionId.empty())
        {
            return false;
        }
        for (const auto& child : _sessionsRowsHost.Children())
        {
            const auto rowBorder = child.try_as<Border>();
            if (!rowBorder)
            {
                continue;
            }
            const winrt::hstring rowId = winrt::unbox_value_or<winrt::hstring>(rowBorder.Tag(), L"");
            if (std::wstring_view{ rowId } != sessionId)
            {
                continue;
            }
            const auto rowGrid = rowBorder.Child().try_as<Grid>();
            if (!rowGrid)
            {
                return false; // not the row shape _RenderSessionsTable builds — leave it alone
            }
            const auto cells = rowGrid.Children();
            // Drop the old Tags cell, if the row has one (an untagged row was built without it).
            for (uint32_t i = 0; i < cells.Size(); ++i)
            {
                const auto cell = cells.GetAt(i).try_as<FrameworkElement>();
                if (cell && std::wstring_view{ winrt::unbox_value_or<winrt::hstring>(cell.Tag(), L"") } == kSessTagsCellMark)
                {
                    cells.RemoveAt(i);
                    break;
                }
            }
            // ...and add the current one. Order among the grid's children does not matter: each cell
            // sits in its own column.
            if (const auto tit = _sessionsTags.find(sessionId); tit != _sessionsTags.end() && !tit->second.empty())
            {
                cells.Append(_MakeSessionsTagsCell(tit->second, ::Agentmaster::LoadAllTagColors()));
            }
            return true;
        }
        return false;
    }

    // Agentmaster (AI_TITLES.md §13): see TerminalPage.h. The row is found as _UpdateSessionsRowTags finds it, by the session id
    // its Border carries.
    FrameworkElement TerminalPage::_SessionsRowTitleElement(const std::wstring& sessionId) const
    {
        if (!_sessionsRowsHost || sessionId.empty())
        {
            return nullptr;
        }
        const auto isTitle = [](const FrameworkElement& element) {
            return element && std::wstring_view{ winrt::unbox_value_or<winrt::hstring>(element.Tag(), L"") } == kSessTitleMark;
        };
        for (const auto& child : _sessionsRowsHost.Children())
        {
            const auto rowBorder = child.try_as<Border>();
            if (!rowBorder || std::wstring_view{ winrt::unbox_value_or<winrt::hstring>(rowBorder.Tag(), L"") } != sessionId)
            {
                continue;
            }
            const auto rowGrid = rowBorder.Child().try_as<Grid>();
            if (!rowGrid)
            {
                return nullptr; // not the row shape _RenderSessionsTable builds
            }
            for (const auto& cell : rowGrid.Children())
            {
                if (const auto element = cell.try_as<FrameworkElement>(); isTitle(element))
                {
                    return element;
                }
                // A row of the AI list stacks the title over the model's evidence: only the title pulses.
                if (const auto stack = cell.try_as<StackPanel>(); stack && stack.Children().Size() != 0)
                {
                    if (const auto first = stack.Children().GetAt(0).try_as<FrameworkElement>(); isTitle(first))
                    {
                        return first;
                    }
                }
            }
            return nullptr; // its title is an editor right now
        }
        return nullptr;
    }

    // Agentmaster (AI_TITLES.md §13): see TerminalPage.h.
    void TerminalPage::_SessionsNoteRetitle(const std::wstring& sessionId, const bool writing)
    {
        if (!_sessionsRowsHost)
        {
            return; // the page was never built
        }
        if (writing)
        {
            if (const auto title = _SessionsRowTitleElement(sessionId))
            {
                AgentSetTitlePulse(_sessionsTitlePulses[sessionId], _sessionsRowsHost, title, /*writing*/ true); // noexcept
            }
            return; // not listed now: the render that lists it starts its pulse
        }
        if (const auto pulse = _sessionsTitlePulses.find(sessionId); pulse != _sessionsTitlePulses.end())
        {
            AgentSetTitlePulse(pulse->second, _sessionsRowsHost, nullptr, /*writing*/ false); // noexcept
            _sessionsTitlePulses.erase(pulse);
        }
        // The title as it is now — the registry's (Rule #11), else the stored one of a session Agentmaster never opened. Empty =
        // none was written: the row keeps the title its transcript gives it.
        const auto info = _sessionRegistry ? _sessionRegistry->GetWithoutQueue(sessionId) : std::nullopt;
        const std::wstring title = info ? info->title : ::Agentmaster::GetStoredSessionTitle(sessionId);
        if (title.empty())
        {
            return;
        }
        bool moved = false;
        for (size_t i = 0; i < _sessionsRows.size(); ++i)
        {
            if (_sessionsRows[i].id != sessionId)
            {
                continue;
            }
            if (_sessionsRows[i].title != title)
            {
                moved = true;
                _sessionsRows[i].title = title;
                if (i < _sessionsEntries.size() && _sessionsEntries[i].sessionId == sessionId)
                {
                    _sessionsEntries[i].liveTitle = title; // the title search reads this one
                }
            }
            break;
        }
        if (!moved)
        {
            return; // the title was kept, or the page does not list the session
        }
        if (!_sessionsPageVisible.load(std::memory_order_relaxed))
        {
            _sessionsTitlesDirty = true; // nobody sees the table: it is redrawn when the page returns
            return;
        }
        // The whole table, as after a hand-made rename: a search may now list the row or drop it, a sort by title may move it,
        // and its menu's Resume and Fork carry the title they pin.
        if (!_sessionsQueryText.empty())
        {
            _RunSessionsSearch();
        }
        else
        {
            _RenderSessionsTable();
        }
        if (_sessionsSelectedId == sessionId)
        {
            _ShowSessionsDetail(sessionId); // its heading is the title
        }
    }

    // Agentmaster (tags perf, 2026-10-10): see TerminalPage.h.
    void TerminalPage::_SessionsNoteTagsChanged(const std::unordered_set<std::wstring>& sessionIds, const bool recolored)
    {
        if (!_sessionsRowsHost || !_sessTagChipsPanel)
        {
            return; // the page was never built: nothing shows a tag here
        }
        if (!_sessionsPageVisible.load(std::memory_order_relaxed))
        {
            // Hidden (a tab is on screen, or the page was closed): do not rebuild rows nobody sees. The
            // page repaints from _sessionsTags when it returns (the overlay's onRestore), and a fresh
            // open re-gathers everything anyway.
            _sessionsTagsDirty = true;
            return;
        }
        if (recolored || !_sessionsRowFilter.tags.empty())
        {
            // A recolor changes the ribbons of EVERY carrier; a picked tag facet means this edit can add
            // or remove the row itself (and the chips rebuild may prune the facet). Both need the
            // whole table.
            _RebuildSessionsTagChips();
            _RenderSessionsTable();
            return;
        }
        _RebuildSessionsTagChips(); // the tag universe and its counts
        for (const auto& id : sessionIds)
        {
            _UpdateSessionsRowTags(id); // false = the session is not listed right now: nothing to repaint
        }
    }

    void TerminalPage::_RenderSessionsTable()
    {
        if (!_sessionsRowsHost || !_sessionsHeaderRow)
        {
            return;
        }
        // An in-place title editor is live (the box exists) — suppress the re-render so a background
        // search/refresh tick can't tear the editor out mid-edit (the Manager's _RebuildTree guard).
        // _BeginSessionsRename nulls _sessRenameBox first, so the render that BUILDS the editor passes;
        // _Commit/_CancelSessionsRename clear _sessRenamingId, so the exit render passes too.
        if (!_sessRenamingId.empty() && _sessRenameBox)
        {
            return;
        }
        const int64_t now = SessNowMs();
        const bool searching = !_sessionsQueryText.empty();
        // The Hits column counts CONTENT matches (the slow 👤/🤖 phase). With both content scopes OFF
        // (👤 defaults ON, 🤖 OFF — so unchecking 👤 turns them both off), a plain title/dir/path search
        // runs the fast phase only and produces NO hit counts — which would leave the column header with
        // empty cells under it ("Hits appears not working"). So show the Hits column ONLY when a content
        // scope is active (== the only time it has data); otherwise it's hidden and Ctx is the rightmost
        // column.
        const bool contentScope =
            (_sessScopeUserBtn && _sessScopeUserBtn.IsChecked() && _sessScopeUserBtn.IsChecked().Value()) ||
            (_sessScopeAgentBtn && _sessScopeAgentBtn.IsChecked() && _sessScopeAgentBtn.IsChecked().Value());
        const bool showHits = searching && contentScope;
        // Relevance-tier ranking (name match on top) is the DEFAULT-VIEW behavior — it must NOT override
        // an EXPLICIT column sort, or clicking a header while searching appears to do nothing ("sorting
        // stopped working"). So apply tiers only while the sort is on the DEFAULT column (Active, col 7
        // after the Tags column shifted the time/count columns +1 — either direction); the moment the
        // user picks ANY other column (Created/Msgs/Ctx/Title/…), the pure column sort governs. Active is
        // the default sort, so a fresh search still ranks the best match first (the case the tiers were
        // added for) while every other column sorts as asked. Tying it to the column (not its asc/desc)
        // avoids a flip-flop where toggling Active's arrow also toggled the tiers.
        const bool rankByRelevance = searching && _sessionsSortColumn == 7;

        // --- sortable header ---
        _sessionsHeaderRow.Children().Clear();
        _sessionsHeaderRow.ColumnDefinitions().Clear();
        SessAddColumns(_sessionsHeaderRow, showHits);
        _sessionsHeaderRow.Margin(Thickness{ 8, 0, 8, 4 });
        // `title` names the column for the tip panel: a header's content is a TextBlock (not a plain
        // string), and the sortable ones carry a ▲/▼ arrow, so neither derives a usable heading.
        const auto addHeader = [this](int col, winrt::hstring label, bool sortable, winrt::hstring title = L"", winrt::hstring tip = L"") {
            if (!sortable)
            {
                auto t = SessText(label, 11, true, 0.5);
                SessSetTip(t, title, tip);
                Grid::SetColumn(t, col);
                _sessionsHeaderRow.Children().Append(t);
                return;
            }
            winrt::hstring arrow{};
            if (_sessionsSortColumn == col)
            {
                arrow = _sessionsSortAscending ? winrt::hstring{ L" \x25B2" } : winrt::hstring{ L" \x25BC" };
            }
            Button b;
            b.Background(SessBrush(0, 0, 0, 0));
            b.BorderThickness(Thickness{ 0, 0, 0, 0 });
            b.Padding(Thickness{ 0, 0, 0, 0 });
            b.MinWidth(0);
            b.MinHeight(0);
            const bool leftAlign = (col == 3 || col == 4 || col == 5); // Title, Directory, Branch (left, matching their left-rendered data cells; after the ★ + Tags columns, they sit at 3/4/5)
            b.HorizontalAlignment(HorizontalAlignment::Stretch);
            b.HorizontalContentAlignment(leftAlign ? HorizontalAlignment::Left : HorizontalAlignment::Center);
            b.Content(SessText(label + arrow, 11, true, 0.7));
            SessSetTip(b, title, tip);
            b.Click([this, col](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
                Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak(), col]() {
                    auto self = weak.get();
                    if (!self)
                    {
                        return;
                    }
                    if (self->_sessionsSortColumn == col)
                    {
                        self->_sessionsSortAscending = !self->_sessionsSortAscending;
                    }
                    else
                    {
                        self->_sessionsSortColumn = col;
                        self->_sessionsSortAscending = (col == 3 || col == 4 || col == 5); // Title/Dir/Branch asc; time/counts desc (Title/Dir/Branch at 3/4/5 after the ★ + Tags columns)
                    }
                    self->_RenderSessionsTable();
                });
            });
            Grid::SetColumn(b, col);
            _sessionsHeaderRow.Children().Append(b);
        };
        // Tags (col 0, leftmost): NO header text (like the star + chip columns) — a headerless, fixed
        // 4-ribbon adornment. The tip is inert (an empty header cell has no hit area); the ribbons carry the hover.
        // Cols 0-2 are headerless by design (tags / star / color chip). Their tips never open — an empty
        // TextBlock has no hit area — so the cells below carry the hover instead; they are kept only so
        // the columns read consistently here.
        addHeader(0, L"", false, L"", L"");
        addHeader(1, L"", false, L"Favorite", L"Click the star to keep / find a session (the star column).");
        addHeader(2, L"", false, L"Directory color", L"Working-directory color \x00B7 solid = open now, dim = on disk");
        addHeader(3, L"Title", true, L"Title", L"What the session is called: the name you gave it, else one Claude titled it, else its first prompt. Click to sort by it.");
        addHeader(4, L"Directory", true, L"Directory", L"The folder the session was launched in. Click to sort by it.");
        addHeader(5, L"Branch", true, L"Branch", L"The git branch the session's folder was on when it started \x2014 a snapshot, not the branch checked out there now. Click to sort by it.");
        addHeader(6, L"Created", true, L"Created", L"When the conversation was first written. A fork counts from when the fork itself was made, not from its parent. Click to sort by it.");
        addHeader(7, L"Active", true, L"Last active", L"When the session last actually said something \x2014 read from the conversation itself rather than the file's timestamp, which drifts (a resume or a /model switch touches the file without being activity). The default sort.");
        addHeader(8, L"Msgs\x00B7Tools", true, L"Messages \x00B7 tools", L"How many messages you sent, and how many tool calls the agent made \x2014 a rough sense of how much work a session holds. Click to sort by it.");
        addHeader(9, L"Ctx", true, L"Context", L"Tokens carried by the session's newest turn (input + cache + output) \x2014 the same figure the Triage Board shows as \x201C" L"ctx N\x201D. Blank until something has replied. Click to sort by it.");
        addHeader(10, showHits ? winrt::hstring{ L"Hits" } : winrt::hstring{ L"" }, false, L"Hits", showHits ? winrt::hstring{ L"How many matches this session's conversation holds. Only counted while a \U0001F464 or \U0001F916 scope is on \x2014 those are the scopes that read conversations, so the column is hidden otherwise." } : winrt::hstring{ L"" });

        // --- the visible set: window rows ∩ the current search result (fast ∪ content hits),
        // minus the user's "Hide from list" set. This render is the single chokepoint both the
        // empty-query and search paths flow through, so filtering hidden ids here covers both;
        // resetting from the Settings cog just re-renders (the rows stay in _sessionsRows). A
        // hidden session is untouched on disk — purely a browse-list preference. ---
        const std::unordered_set<std::wstring> hidden(_appSettings.hiddenSessionIds.begin(), _appSettings.hiddenSessionIds.end());
        // "Hidden" reveal filter: OFF (default) drops hidden ids from the view; ON keeps them (shown
        // dimmed, with an "Unhide" menu). Either way they're tallied for the "N hidden" note.
        const bool showHidden = _sessHiddenBtn && _sessHiddenBtn.IsChecked() && _sessHiddenBtn.IsChecked().Value();
        // "Open" filter: when checked, keep only sessions live in the process-wide registry (open in
        // any Agentmaster window — the same `reg->live` the solid chip reflects). Registry Get is
        // mutex-guarded; queried per row only while the filter is on.
        const bool openOnly = _sessOpenOnlyBtn && _sessOpenOnlyBtn.IsChecked() && _sessOpenOnlyBtn.IsChecked().Value();
        // "Favorite" filter (FAVORITES.md): when checked, keep only favorited sessions (the ★ column /
        // SessionStore "favorite" key, loaded into _sessionsFavorites off-thread). In-memory; composes
        // AND with the search text + the Open/Hidden toggles + the row-filter facets (this chokepoint).
        // Favorites obey the time window like any row — there is NO all-time bypass (FAVORITES.md §3).
        const bool favOnly = _sessFavOnlyBtn && _sessFavOnlyBtn.IsChecked() && _sessFavOnlyBtn.IsChecked().Value();
        // The row right-click "Filter" facets (dir / branch / created-time bucket / fork family) AND
        // with everything above. Computed once; an inactive filter is a no-op (Any() == false).
        const bool rowFilterActive = _sessionsRowFilter.Any();
        // Ids referenced as a fork parent by a gathered row — used per row to decide whether to offer
        // "Filter \xBB By Fork Family" (a row has lineage when it is a fork, or something forked from it).
        std::unordered_set<std::wstring> forkParents;
        for (const auto& r : _sessionsRows)
        {
            if (!r.forkedFromId.empty())
            {
                forkParents.insert(r.forkedFromId);
            }
        }
        int hiddenInWindow = 0;
        std::vector<const _SessionsRow*> view;
        for (const auto& r : _sessionsRows)
        {
            if (r.aiExtra)
            {
                continue; // Agentmaster (the AI search): a row outside the page's window — it belongs to the AI list only (applied below)
            }
            if (!hidden.empty() && hidden.count(r.id))
            {
                ++hiddenInWindow;
                if (!showHidden)
                {
                    continue; // hidden by the "Hide from list" set — reveal with the "Hidden" filter
                }
            }
            if (rowFilterActive && !_SessionsRowPassesRowFilter(r))
            {
                continue; // dropped by an active right-click "Filter" facet (AND with search + toggles)
            }
            if (openOnly)
            {
                const auto reg = _sessionRegistry ? _sessionRegistry->Get(r.id) : std::nullopt;
                if (!(reg && reg->live))
                {
                    continue; // not open in any window — hidden by the "Open" filter
                }
            }
            if (favOnly && _sessionsFavorites.count(r.id) == 0)
            {
                continue; // not favorited — hidden by the "Favorite" filter (FAVORITES.md)
            }
            if (!searching || _sessionsFastIds.count(r.id) || _sessionsHitCounts.count(r.id))
            {
                view.push_back(&r);
            }
        }
        // Agentmaster (SESSIONS.md §9, the AI search): while the AI search shows a list, the table
        // shows EXACTLY that list, in the model's order — the rows above are replaced, and the sort
        // below is skipped unless the user picked a column since the list arrived
        // (_SessionsAiApplyView, TerminalPage.AgentSessionsAi.cpp). No AI list: both are untouched.
        bool aiKeepsModelOrder = false;
        const bool aiList = _SessionsAiApplyView(view, aiKeepsModelOrder);
        _sessionsVisibleOrder.clear(); // rebuilt below in final (sorted) order — the Up/Down nav list

        // Agentmaster (relevance ranking): when a search is active, order the results in TIERS —
        // a match in the session's NAME/identity (its displayed title, branch, or a pasted id)
        // ranks ABOVE a match only in its working dir / touched paths (tier 1), which ranks above a
        // match found ONLY in the conversation content (tier 2, the slow phase). The user's chosen
        // column sort applies WITHIN each tier. Without this, the column sort alone (default:
        // last-activity desc) floats a recently-active INCIDENTAL content match above the exact name
        // match the user searched for: searching "browse" surfaced an unrelated, just-active session
        // that merely mentions "browse" once in its transcript ABOVE the session actually titled
        // "Browse …" — and a click/resume/fork then acted on the wrong (top) row. Tier 0 reuses the
        // SAME match primitives the fast phase uses (ParseSessionQuery / MatchesQueryText / the guid
        // identity rule), restricted to the name fields, so "found it by name" lands on top.
        std::unordered_map<std::wstring, int> relevance;
        if (rankByRelevance)
        {
            const auto terms = ::Agentmaster::ParseSessionQuery(_sessionsQueryText);
            const bool qFuzzy = _sessFuzzyBtn && _sessFuzzyBtn.IsChecked() && _sessFuzzyBtn.IsChecked().Value();
            relevance.reserve(view.size());
            for (const auto* rp : view)
            {
                const auto& r = *rp;
                // Tier 0 — the NAME: EVERY term matches the displayed title, the branch, or (a guid
                // term) the session's own / fork-parent id (the "found it by name" tier). Empty terms
                // (a whitespace-only query) can't be a name match — every row then falls to tier 1
                // (the fast phase returns the whole window), so ordering is unchanged.
                bool nameMatch = !terms.empty();
                if (nameMatch)
                {
                    const std::wstring titleLower = ::Agentmaster::FoldLower(r.title);
                    const std::wstring branchLower = ::Agentmaster::FoldLower(r.branch);
                    const std::wstring idLower = ::Agentmaster::FoldLower(r.id);
                    const std::wstring forkLower = ::Agentmaster::FoldLower(r.forkedFromId);
                    for (const auto& t : terms)
                    {
                        const bool fz = ::Agentmaster::TermIsFuzzy(t, qFuzzy);
                        const bool hit =
                            (t.isGuid && (t.textLower == idLower || (!forkLower.empty() && t.textLower == forkLower))) ||
                            ::Agentmaster::MatchesQueryText(titleLower, t.textLower, fz) ||
                            ::Agentmaster::MatchesQueryText(branchLower, t.textLower, fz);
                        if (!hit)
                        {
                            nameMatch = false;
                            break;
                        }
                    }
                }
                // Tier 1 — a fast (structured) match that ISN'T the name: cwd or a tool-touched path.
                // Tier 2 — content-only: present in the slow-phase hit counts but not the fast set.
                const int tier = nameMatch ? 0 : (_sessionsFastIds.count(r.id) ? 1 : 2);
                relevance.emplace(r.id, tier);
            }
        }

        const int sortCol = _sessionsSortColumn;
        const bool asc = _sessionsSortAscending;
        // Agentmaster (the AI search): an empty range when the model's order is to be kept — the one
        // change that leaves the comparator below untouched.
        const auto sortEnd = aiKeepsModelOrder ? view.begin() : view.end();
        std::sort(view.begin(), sortEnd, [sortCol, asc, rankByRelevance, &relevance](const _SessionsRow* a, const _SessionsRow* b) {
            if (rankByRelevance)
            {
                // Relevance tier dominates the column sort (more-relevant tier first, independent of
                // the column's asc/desc) so the name match the user searched for can't be buried
                // under a recently-active incidental content match. Within a tier, the column sort
                // below decides order. A row missing from the map (shouldn't happen) sorts last.
                // Only while the sort is the pristine default (rankByRelevance) — an explicit column
                // click drops the tiers so the chosen sort governs purely (the "sorting stopped" fix).
                const auto ra = relevance.find(a->id);
                const auto rb = relevance.find(b->id);
                const int ta = ra != relevance.end() ? ra->second : 3;
                const int tb = rb != relevance.end() ? rb->second : 3;
                if (ta != tb)
                {
                    return ta < tb;
                }
            }
            const auto cmpS = [](const std::wstring& x, const std::wstring& y) {
                const auto lx = ::Agentmaster::FoldLower(x), ly = ::Agentmaster::FoldLower(y);
                return lx < ly ? -1 : (lx > ly ? 1 : 0);
            };
            const auto cmpI = [](int64_t x, int64_t y) { return x < y ? -1 : (x > y ? 1 : 0); };
            int c = 0;
            switch (sortCol) // col indices: ★=0, Tags=1, chip=2, Title=3, Dir=4, Branch=5, Created=6, Active=7, Msgs=8, Ctx=9, Hits=10
            {
            case 3:
                c = cmpS(a->title, b->title);
                break;
            case 4:
                c = cmpS(a->dir, b->dir);
                break;
            case 5:
                c = cmpS(a->branch, b->branch);
                break;
            case 6:
                c = cmpI(a->createdMs, b->createdMs);
                break;
            case 7:
                c = cmpI(a->lastActivityMs, b->lastActivityMs);
                break;
            case 8:
                c = cmpI(a->msgs, b->msgs);
                break;
            case 9:
                c = cmpI(a->contextTokens, b->contextTokens);
                break;
            default:
                break;
            }
            if (c == 0)
            {
                return a->lastActivityMs > b->lastActivityMs;
            }
            return asc ? (c < 0) : (c > 0);
        });

        // --- live enrichment lookups (UI thread; cheap) ---
        const auto presence = _observer ? _observer->Presence() : std::vector<::Agentmaster::SessionPresenceRow>{};
        // The Tags column's picker-chosen colors — ONE small read per render (hash fallback per tag).
        const auto sessTagColors = _sessionsTags.empty() ? std::map<std::wstring, std::wstring>{} : ::Agentmaster::LoadAllTagColors();
        const auto presenceFor = [&presence](const std::wstring& sid) -> const ::Agentmaster::SessionPresenceRow* {
            for (const auto& p : presence)
            {
                if (p.sessionId == sid)
                {
                    return &p;
                }
            }
            return nullptr;
        };

        SessCloseTipsIn(_sessionsRowsHost); // a re-render under the pointer must not orphan an open tip
        // Agentmaster (AI_TITLES.md §13): the old rows' title pulses go with the rows; the new rows start the ones that still hold.
        for (const auto& [sid, pulse] : _sessionsTitlePulses)
        {
            if (pulse)
            {
                pulse->Stop(); // noexcept
            }
        }
        _sessionsTitlePulses.clear();
        const auto retitling = ::Agentmaster::AiRetitlesInProgress(); // sorted; empty nearly always
        _sessionsRowsHost.Children().Clear();
        for (const auto* rp : view)
        {
            const auto& r = *rp;
            _sessionsVisibleOrder.push_back(r.id);
            Grid g;
            SessAddColumns(g, showHits);
            g.Padding(Thickness{ 6, 4, 6, 4 });

            // chip: the per-dir color (the SAME color the session's tab wears — answer "color
            // coding of the tab"), solid for an OPEN session, dim for an on-disk one; presence
            // (busy/waiting) rendered as the tooltip + a brighter ring.
            const auto reg = _sessionRegistry ? _sessionRegistry->Get(r.id) : std::nullopt;
            const bool live = reg && reg->live;
            const auto* pres = presenceFor(r.id);
            // The session's TAB color (the same color its tab + the chip wear): mode-aware for a
            // session the registry knows (ResolveSessionColorHex — individual / inferred), else the
            // row dir's persisted dir-colors.json entry / deterministic auto color (the classic
            // per-dir precedence, and the only thing an unknown on-disk session can key on). Drives
            // BOTH the live chip below AND the colored underline under the title, so a row reads
            // its group identity the way its terminal tab does.
            std::wstring chipHex;
            if (_appSettings.tabColorMode == ::Agentmaster::TabColorMode::NoColor)
            {
                // "Remove colors": tabs wear no color, so the chip + title underline mirror that for
                // EVERY row (registry-known AND pure on-disk) — chipHex stays empty and the neutral
                // gray fallbacks below render. The persisted colors are neither read nor touched.
            }
            else if (reg && _appSettings.tabColorMode != ::Agentmaster::TabColorMode::WorkingDirectory)
            {
                chipHex = ::Agentmaster::ResolveSessionColorHex(_appSettings.tabColorMode, *reg);
            }
            else
            {
                const auto dirHex = ::Agentmaster::GetDirColor(r.dir);
                chipHex = dirHex ? *dirHex : ::Agentmaster::AutoDirColorHex(r.dir);
            }
            const auto dirColor = SessHexToColor(chipHex);

            // ★ favorite (col 0, FAVORITES.md): hollow ☆ normally, filled yellow ★ when favorited.
            // This cell stays HIT-TESTABLE (the other cells are made clickthrough below) so a click
            // toggles the durable star (SessionStore) without selecting the row. A near-invisible
            // Background makes the whole 22px cell a click target (the splitter-bar trick).
            {
                const bool fav = _sessionsFavorites.count(r.id) != 0;
                auto starGlyph = SessText(winrt::hstring{ fav ? L"\x2605" : L"\x2606" }, 14, false, fav ? 1.0 : 0.45);
                starGlyph.HorizontalAlignment(HorizontalAlignment::Center);
                if (fav)
                {
                    starGlyph.Foreground(SessBrush(0xFF, 0xF5, 0xC2, 0x42)); // filled yellow
                }
                Border starCell;
                starCell.Background(SessBrush(0x01, 0x80, 0x80, 0x80)); // ~invisible yet hit-testable (full-cell target)
                starCell.Child(starGlyph);
                starCell.HorizontalAlignment(HorizontalAlignment::Stretch);
                starCell.VerticalAlignment(VerticalAlignment::Stretch);
                SessSetTip(starCell,
                           fav ? L"Favorited" : L"Favorite",
                           fav ? L"Starred. Click to unstar it." : L"Click to star this session. The star sticks to it \x2014 through closing, across restarts \x2014 so it is how you keep the ones worth finding again; filter down to them with the Favorite checkbox above.");
                const std::wstring sid = r.id;
                starCell.PointerPressed([this, sid](const winrt::Windows::Foundation::IInspectable& s, const winrt::Windows::UI::Xaml::Input::PointerRoutedEventArgs& e) {
                    e.Handled(true); // toggle only — don't fall through to the row's select handler
                    if (const auto b = s.try_as<Border>())
                    {
                        SessCloseTipsIn(b);
                    }
                    Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak(), sid]() {
                        if (auto self = weak.get())
                        {
                            self->_ToggleSessionFavorite(sid);
                        }
                    });
                });
                Grid::SetColumn(starCell, 1);
                g.Children().Append(starCell);
            }
            // Tags (col 0, leftmost): the session's BOOKMARK ribbons — the same hoverable badges its tab
            // wears, colors resolved the same way (user-picked > name-hash). The LEFTMOST column (before
            // the ★ star + the status chip + title), HEADER-LESS, in a FIXED 4-ribbon-wide cell: up to 4
            // ribbons render CENTERED; a 5th-or-more collapses the 4th slot into a dim "+N" so the cell
            // never grows. Hovering a ribbon opens the rich per-tag panel (every carrier + status dot;
            // click a live row to jump) — the tab badges' exact behavior, wired straight to the page's
            // _OnTagBadgeHoverBegin/End (this TU IS TerminalPage). The cell stays HIT-TESTABLE (like the
            // ★ cell — the row's other cells are clickthrough): the ribbons need pointer enter/leave;
            // the gaps between ribbons have no background, so clicks there still pass to the row.
            // (Agentmaster, tags perf 2026-10-10: the cell itself is built by _MakeSessionsTagsCell, which
            // the one-row update _UpdateSessionsRowTags shares — a tag edit no longer re-renders the table.)
            if (const auto tit = _sessionsTags.find(r.id); tit != _sessionsTags.end() && !tit->second.empty())
            {
                g.Children().Append(_MakeSessionsTagsCell(tit->second, sessTagColors));
            }
            {
                Border chip;
                chip.Width(10);
                chip.Height(10);
                chip.CornerRadius(winrt::Windows::UI::Xaml::CornerRadius{ 5, 5, 5, 5 });
                chip.VerticalAlignment(VerticalAlignment::Center);
                chip.HorizontalAlignment(HorizontalAlignment::Center);
                chip.Background(dirColor ? SolidColorBrush{ *dirColor } : SessBrush(0xFF, 0x60, 0x60, 0x60));
                chip.Opacity(live ? 1.0 : 0.35);
                // The chip's status / presence / fork text rides the ONE consolidated row tooltip
                // (built below) instead of a per-cell tip — the chip is decorative and made
                // clickthrough (IsHitTestVisible below). Keep ONLY the visual presence ring here.
                chip.IsHitTestVisible(false);
                if (pres)
                {
                    chip.BorderBrush(SessBrush(0xFF, 0xE8, 0xC0, 0x60)); // claude's busy/idle/waiting heartbeat ring
                    chip.BorderThickness(Thickness{ 1.5, 1.5, 1.5, 1.5 });
                }
                Grid::SetColumn(chip, 2);
                g.Children().Append(chip);
            }

            // title — UNDERLINED with the working-directory color (the same persisted dir-colors.json
            // color the chip + the session's terminal tab wear), so the name carries its folder identity
            // at a glance. The rule rides a Left-aligned Border that hugs the text — a short title gets a
            // short underline, a long ellipsized one fills the column — with VerticalAlignment::Center so
            // it sits under the glyphs, not at the row's bottom edge. The dim for an on-disk row is on the
            // BRUSH (not the Border) so the title text keeps its own live/archived opacity.
            // Full-strength rule for a live row; a translucent one (alpha ~0.6) for an on-disk row,
            // baked into the brush's alpha — NOT the Border's Opacity, which would also fade the text.
            // (Computed before the title/editor branch — the Directory cell below reuses this brush.)
            const uint8_t ulAlpha = live ? 0xFF : 0x99;
            auto underline = dirColor ? SessBrush(ulAlpha, dirColor->R, dirColor->G, dirColor->B) : SessBrush(ulAlpha, 0x60, 0x60, 0x60);
            // The title cell, hoisted so the row's PointerPressed can tell whether a click landed over
            // the TITLE column — the ONLY place the slow-double-click rename may start. Stays null on the
            // row currently being renamed (its title slot is the editor box), but that row's handler
            // returns early before this is used.
            FrameworkElement titleCellEl{ nullptr };
            if (!_sessRenamingId.empty() && _sessRenamingId == r.id)
            {
                // In-place TITLE editor (the Manager's Explorer-tree rename idiom; a ContentDialog is
                // ruled out — a TextBox inside one gets no keypresses under XAML Islands). Commit on
                // Enter / focus-loss, cancel on Escape; both DEFERRED so the re-render the commit
                // triggers doesn't tear this box out mid-keystroke. Focus + select-all on Loaded so
                // the first keystroke replaces the old name.
                auto box = TextBox{};
                box.Text(winrt::hstring{ r.title });
                box.FontSize(12);
                box.Padding(Thickness{ 4, 1, 4, 1 });
                box.VerticalAlignment(VerticalAlignment::Center);
                box.HorizontalAlignment(HorizontalAlignment::Stretch);
                box.KeyDown([this](const winrt::Windows::Foundation::IInspectable&, const winrt::Windows::UI::Xaml::Input::KeyRoutedEventArgs& e) {
                    if (e.Key() == winrt::Windows::System::VirtualKey::Enter)
                    {
                        e.Handled(true);
                        Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak()]() { if (auto self = weak.get()) { self->_CommitSessionsRename(); } });
                    }
                    else if (e.Key() == winrt::Windows::System::VirtualKey::Escape)
                    {
                        e.Handled(true);
                        Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak()]() { if (auto self = weak.get()) { self->_CancelSessionsRename(); } });
                    }
                });
                box.LostFocus([this](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
                    Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak()]() { if (auto self = weak.get()) { self->_CommitSessionsRename(); } });
                });
                box.Loaded([](const winrt::Windows::Foundation::IInspectable& s, const RoutedEventArgs&) {
                    if (const auto tb = s.try_as<TextBox>())
                    {
                        tb.Focus(FocusState::Programmatic);
                        tb.SelectAll();
                    }
                });
                _sessRenameBox = box;
                Grid::SetColumn(box, 3); // the Title column (now 3, after ★ + Tags + chip)
                g.Children().Append(box);
            }
            else
            {
                auto title = SessText(winrt::hstring{ (r.fork ? L"\x2442 " : L"") + r.title }, 12, false, live ? 1.0 : 0.85);
                Border titleWrap;
                titleWrap.Child(title);
                titleWrap.HorizontalAlignment(HorizontalAlignment::Left);
                titleWrap.VerticalAlignment(VerticalAlignment::Center);
                titleWrap.BorderBrush(underline);
                titleWrap.BorderThickness(Thickness{ 0, 0, 0, 2 });
                titleWrap.Padding(Thickness{ 0, 0, 0, 1 }); // a hair of gap between the descenders and the rule
                titleWrap.IsHitTestVisible(false); // clickthrough -> the row Border is the one click target + tooltip
                titleWrap.Tag(winrt::box_value(winrt::hstring{ kSessTitleMark })); // found again by _SessionsRowTitleElement
                if (std::binary_search(retitling.begin(), retitling.end(), r.id))
                {
                    // The AI is writing this session a new title (AI_TITLES.md §13): it pulses from the moment the row is on screen.
                    // The text's own dimming for a closed session stays: the pulse moves the Border around it.
                    AgentSetTitlePulse(_sessionsTitlePulses[r.id], _sessionsRowsHost, titleWrap, /*writing*/ true); // noexcept
                }
                // Agentmaster (SESSIONS.md §9.12): a row of the AI list carries the model's evidence as one quote line
                // under its title (the Telegram card's quote, on the page). The cell is then a stack of the two, and
                // that stack is the title cell the rename gate measures (same left edge).
                if (const std::wstring why = _SessionsAiReasonFor(r.id); !why.empty())
                {
                    StackPanel titleStack;
                    titleStack.Orientation(Orientation::Vertical);
                    titleStack.VerticalAlignment(VerticalAlignment::Center);
                    titleStack.IsHitTestVisible(false); // clickthrough, like the title itself
                    titleStack.Children().Append(titleWrap);
                    titleStack.Children().Append(SessAiReasonQuote(why, /*wrap*/ false));
                    Grid::SetColumn(titleStack, 3);
                    g.Children().Append(titleStack);
                    titleCellEl = titleStack;
                }
                else
                {
                    Grid::SetColumn(titleWrap, 3); // Title column (now 3, after ★ + Tags + chip)
                    g.Children().Append(titleWrap);
                    titleCellEl = titleWrap; // the title column's bounds drive the rename gate (left edge..dir cell's left edge)
                }
            }

            auto dir = SessText(winrt::hstring{ r.dir }, 11, false, 0.6);
            // Same working-directory-color underline as the title (reusing the row's `underline`
            // brush) — the Directory cell is literally the folder, so it wears the folder's color too.
            Border dirWrap;
            dirWrap.Child(dir);
            dirWrap.HorizontalAlignment(HorizontalAlignment::Left);
            dirWrap.VerticalAlignment(VerticalAlignment::Center);
            dirWrap.BorderBrush(underline);
            dirWrap.BorderThickness(Thickness{ 0, 0, 0, 2 });
            dirWrap.Padding(Thickness{ 0, 0, 0, 1 });
            dirWrap.IsHitTestVisible(false);
            Grid::SetColumn(dirWrap, 4); // Directory column (now 4)
            g.Children().Append(dirWrap);

            auto branch = SessText(winrt::hstring{ r.branch }, 11, false, 0.6);
            branch.IsHitTestVisible(false);
            Grid::SetColumn(branch, 5);
            g.Children().Append(branch);

            auto created = SessText(winrt::hstring{ SessAgo(r.createdMs, now) }, 11, false, 0.6);
            created.HorizontalAlignment(HorizontalAlignment::Center);
            created.IsHitTestVisible(false);
            Grid::SetColumn(created, 6);
            g.Children().Append(created);

            auto active = SessText(winrt::hstring{ SessAgo(r.lastActivityMs, now) }, 11, false, 0.75);
            active.HorizontalAlignment(HorizontalAlignment::Center);
            active.IsHitTestVisible(false);
            Grid::SetColumn(active, 7);
            g.Children().Append(active);

            const std::wstring weight = std::to_wstring(r.msgs) + L"\x00B7" + std::to_wstring(r.tools);
            auto w = SessText(winrt::hstring{ weight }, 11, false, 0.6);
            w.HorizontalAlignment(HorizontalAlignment::Center);
            w.IsHitTestVisible(false);
            Grid::SetColumn(w, 8);
            g.Children().Append(w);

            // Ctx (col 9): the compact context-token count (the board's "ctx N" value, without the
            // prefix). Blank until an assistant turn carries usage (0), matching the board card. The
            // cell is clickthrough — the whole-row Border owns the one tooltip + click target.
            auto ctx = SessText(winrt::hstring{ r.contextTokens > 0 ? SessFormatTokens(r.contextTokens) : L"" }, 11, false, 0.6);
            ctx.HorizontalAlignment(HorizontalAlignment::Center);
            ctx.IsHitTestVisible(false);
            Grid::SetColumn(ctx, 9);
            g.Children().Append(ctx);

            // Hits (col 10): the content-match count — shown only when a content scope (👤/🤖) is active
            // (showHits), the only time the column is reserved + populated.
            if (showHits)
            {
                const auto hit = _sessionsHitCounts.find(r.id);
                if (hit != _sessionsHitCounts.end())
                {
                    auto h = SessText(winrt::hstring{ std::to_wstring(hit->second) }, 11, true, 0.9);
                    h.HorizontalAlignment(HorizontalAlignment::Center);
                    h.IsHitTestVisible(false);
                    Grid::SetColumn(h, 10);
                    g.Children().Append(h);
                }
            }

            // A row is in the hidden set only when the "Hidden" reveal filter is on (else it was
            // dropped from `view` above). Dim it as a visual cue that it's normally hidden.
            const bool rHidden = !hidden.empty() && hidden.count(r.id) != 0;

            // Agentmaster: every cell EXCEPT the ★ star is made CLICKTHROUGH (IsHitTestVisible(false)
            // above), and the content grid `g` itself has no Background (so its gaps pass through), so
            // the row Border below is the ONE click target + ONE tooltip surface for the whole row —
            // killing both the per-cell tooltip flicker and fragmented row selection. The ★ cell is the
            // one interactive child (FAVORITES.md): it keeps its own hit-testing + tip so a click there
            // toggles the favorite. (Previously the whole grid went clickthrough in one shot, before the
            // star column added an interactive child.)

            Border rowB;
            rowB.Child(g);
            rowB.CornerRadius(winrt::Windows::UI::Xaml::CornerRadius{ 4, 4, 4, 4 });
            rowB.Background(r.id == _sessionsSelectedId ? SessBrush(0x30, 0x60, 0xA0, 0xE0) : SessBrush(0x14, 0xFF, 0xFF, 0xFF));
            if (rHidden)
            {
                rowB.Opacity(0.55); // revealed-but-hidden cue (the "Hidden" filter is on)
            }
            rowB.Tag(winrt::box_value(winrt::hstring{ r.id }));
            // ONE consolidated row tooltip — folds in every field the per-cell tips used to show (identity,
            // full path, branch, exact created / last-active moments, the msgs/tools/size weight, and the
            // live/archived/on-disk + presence status), so no information is lost. Because it lives on the
            // single (child-free, clickthrough-content) row Border, hovering anywhere on the row shows the
            // full picture at once and never flickers.
            {
                // The session's name is the tip's TITLE (the row trims it; the panel wraps it in full),
                // leaving the body to be the record — every field the per-cell tips used to carry.
                std::wstring rowTip;
                if (r.fork)
                {
                    rowTip += L"\x2442 fork of " + r.forkedFromId.substr(0, 8) + L"\n";
                }
                rowTip += L"Session id: " + r.id;
                rowTip += L"\n" + r.dir;
                if (!r.inferredDir.empty())
                {
                    // Agentmaster (SESSIONS.md §10): where it actually worked, when that is not where it was
                    // launched — the folder filter matches either folder, so the tip says why a row is listed.
                    rowTip += L"\nWorks in \x2192 " + r.inferredDir + L" (inferred from its tool calls)";
                }
                if (!r.branch.empty())
                {
                    rowTip += L"\nBranch: " + r.branch;
                }
                if (const auto cabs = SessLocalDateTime(r.createdMs); !cabs.empty())
                {
                    rowTip += L"\nCreated " + cabs;
                }
                if (const auto aabs = SessLocalDateTime(r.lastActivityMs); !aabs.empty())
                {
                    rowTip += L"\nLast active " + aabs;
                }
                rowTip += L"\n" + std::to_wstring(r.msgs) + L" messages \x00B7 " + std::to_wstring(r.tools) + L" tool calls \x00B7 " + std::to_wstring(r.sizeBytes / 1024) + L" KB";
                if (r.contextTokens > 0)
                {
                    rowTip += L"\nContext: " + SessFormatTokens(r.contextTokens) + L" (" + std::to_wstring(r.contextTokens) + L" tokens, newest turn)";
                }
                rowTip += L"\n";
                rowTip += live ? L"Open in this app now" : (reg ? L"Closed \x2014 resume from here" : L"On disk \x2014 not opened in this app");
                rowTip += L"\nDot color = working-directory color (matches its tab)";
                if (pres)
                {
                    rowTip += L"\nClaude is " + pres->status;
                }
                rowTip += L"\n\nDouble-click to open it: one already running jumps to its tab, otherwise you are asked whether to resume or fork it. Right-click for the rest; click the name again to rename it.";
                SessSetTip(rowB, winrt::hstring{ r.title }, winrt::hstring{ rowTip });
            }
            rowB.PointerPressed([this, titleCellEl, dirWrap](const winrt::Windows::Foundation::IInspectable& s, const winrt::Windows::UI::Xaml::Input::PointerRoutedEventArgs& e) {
                const auto b = s.try_as<Border>();
                if (!b)
                {
                    return;
                }
                const std::wstring id{ winrt::unbox_value_or<winrt::hstring>(b.Tag(), L"") };
                if (!_sessRenamingId.empty() && _sessRenamingId == id)
                {
                    return; // this row is being edited — let the in-place box own the click (don't re-select)
                }
                SessCloseTipsIn(b); // a click dismisses the row's tip (the standard behavior the islands stack drops)
                e.Handled(true);
                // Slow-double-click TITLE EDIT (the Windows-Explorer rename gesture): a click that
                // RE-clicks the already-selected row arms a short timer; if no fast double-tap (=
                // resume) lands within the OS double-click time, _BeginSessionsRename fires. Reading
                // _sessionsSelectedId synchronously here is correct for the slow case (the prior
                // click's deferred select has long since run); a fast double-click disarms via
                // DoubleTapped below regardless. Any other click disarms a stale pending arm first.
                //
                // Gate the arm tightly so an edit can ONLY begin from a LEFT click ON THE TITLE COLUMN:
                //  - leftPress: never a right-click (that opens the context menu — the reported bug where
                //    right-clicking the Directory column started a title edit) nor a middle-click.
                //  - inTitleColumn: the press X is within the title cell's column span (its own left edge
                //    .. the Directory cell's left edge), so clicking any OTHER column never starts an edit.
                // Selection (the deferred block below) still runs for every click + button; only the arm
                // is restricted. The right-click context-menu's "Edit Title" remains the keyboard-free path.
                const auto pp = e.GetCurrentPoint(b);
                const bool leftPress = pp.Properties().IsLeftButtonPressed();
                bool inTitleColumn = false;
                if (leftPress && titleCellEl && dirWrap)
                {
                    const double px = pp.Position().X;
                    const double titleLeft = titleCellEl.TransformToVisual(b).TransformPoint(winrt::Windows::Foundation::Point{ 0, 0 }).X;
                    const double dirLeft = dirWrap.TransformToVisual(b).TransformPoint(winrt::Windows::Foundation::Point{ 0, 0 }).X;
                    inTitleColumn = (px >= titleLeft && px < dirLeft);
                }
                const bool wasSelected = (_sessionsSelectedId == id);
                _DisarmSessionsRenameTimer();
                if (leftPress && inTitleColumn && wasSelected && _sessRenamingId.empty())
                {
                    _ArmSessionsRenameTimer(id);
                }
                // Defer: selection re-renders the detail pane (tree mutation) — the page's crash class.
                Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak(), id]() {
                    if (auto self = weak.get())
                    {
                        if (!self->_sessRenamingId.empty() && self->_sessRenamingId != id)
                        {
                            self->_CommitSessionsRename(); // an edit on another row is in flight — commit it before switching (a Border click didn't steal the editor's focus)
                        }
                        self->_sessionsSelectedId = id;
                        // Nav audit: which session the user looked at + WHY it's in the result set
                        // (name/dir = fast match, content = slow phase). This is the line that would
                        // have made the "browse surfaced the wrong session" report self-evident.
                        const std::wstring via = self->_sessionsQueryText.empty() ? std::wstring{ L"browse" } : (self->_sessionsFastIds.count(id) ? std::wstring{ L"name/dir" } : (self->_sessionsHitCounts.count(id) ? std::wstring{ L"content" } : std::wstring{ L"?" }));
                        ::Agentmaster::LogNav(L"sessions select " + ::Agentmaster::ShortId(id) + L" via=" + via + (self->_sessionsQueryText.empty() ? std::wstring{} : (L" q=\"" + self->_sessionsQueryText + L"\"")));
                        self->_UpdateSessionsSelectionHighlight(); // recolor only — no table rebuild per click
                        self->_ShowSessionsDetail(id);
                        self->_PrefetchSessionsSummaries(id, 0); // warm the upper + lower neighbor in the background
                    }
                });
            });
            rowB.DoubleTapped([this](const winrt::Windows::Foundation::IInspectable& s, const winrt::Windows::UI::Xaml::Input::DoubleTappedRoutedEventArgs& e) {
                _DisarmSessionsRenameTimer(); // a fast double-click is a RESUME, never a rename — cancel the pending slow-double-click arm
                const auto b = s.try_as<Border>();
                if (!b)
                {
                    return;
                }
                const std::wstring id{ winrt::unbox_value_or<winrt::hstring>(b.Tag(), L"") };
                if (!_sessRenamingId.empty() && _sessRenamingId == id)
                {
                    return; // this row is being edited — the box owns double-clicks (word select), not resume
                }
                e.Handled(true);
                Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak(), id]() {
                    auto self = weak.get();
                    if (!self)
                    {
                        return;
                    }
                    // If the session is already open in a tab (any window), jump straight to it —
                    // the same as the right-click "Jump to tab". Only resume from disk when it is NOT
                    // open: the resume seam jumps a live session too, but going direct here skips its
                    // /clear-chain tail resolution and lands on the clicked session's own tab.
                    if (self->_sessionRegistry)
                    {
                        if (const auto reg = self->_sessionRegistry->Get(id); reg && reg->live)
                        {
                            self->_ActivateClaudeSession(winrt::hstring{ id });
                            return;
                        }
                    }
                    // Not open: don't resume silently — prompt Resume / Fork / Cancel (the adopt
                    // dialog's idiom), since forking a recognized conversation is just as common as
                    // continuing it. (The detail pane + right-click menu offer both as buttons; the
                    // double-click used to pick Resume for you.)
                    for (const auto& row : self->_sessionsRows)
                    {
                        if (row.id == id)
                        {
                            // never-prompted -> empty fork title so the fork seam derives a smart name
                            // (matches the detail-pane Fork button + the right-click "Fork here").
                            const std::wstring forkTitle = row.msgs > 0 ? row.title : std::wstring{};
                            self->_PromptResumeOrForkSession(row.id, row.dir, row.title, forkTitle);
                            break;
                        }
                    }
                });
            });
            // Right-click: "Hide from list" — drop this session from the browser (persisted in
            // AppSettings.hiddenSessionIds; resettable from the Settings cog). Deferred one tick (the
            // MenuFlyout restores focus to its target as it closes, and the action mutates the tree —
            // the page's pointer-handler discipline). The transcript on disk is never touched.
            // Right-click menu: the SAME actions as the detail pane's right-side buttons, but the
            // OPEN actions create their tab in the BACKGROUND and keep the Sessions list open (the
            // _openClaudeTabInBackground flag), so you can BULK-open several rows without focus jumping
            // to each new tab. (The detail-pane buttons stay foreground — a single open that lands on
            // the tab.) Each item defers one tick (the MenuFlyout restores focus to its target as it
            // closes + the action mutates the tree — the page's pointer-handler discipline). The flag
            // is set around ONE open and reset via wil::scope_exit so a throw can't strand it.
            {
                MenuFlyout rowMenu;
                const std::wstring rid = r.id, rdir = r.dir, rtitle = r.title;
                const std::wstring forkTitle = r.msgs > 0 ? r.title : std::wstring{}; // never-prompted -> let the fork seam derive a smart name
                const bool rIsOpen = _claudeTabs.find(rid) != _claudeTabs.end();

                if (rIsOpen)
                {
                    MenuFlyoutItem jump;
                    jump.Text(L"Jump to tab");
                    SessSetTip(jump, L"Switch to this session's already-open tab");
                    jump.Click([this, rid](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
                        Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak(), rid]() {
                            if (auto self = weak.get())
                            {
                                self->_ActivateClaudeSession(winrt::hstring{ rid });
                            }
                        });
                    });
                    rowMenu.Items().Append(jump);
                }
                else
                {
                    MenuFlyoutItem resume;
                    resume.Text(L"Resume here");
                    SessSetTip(resume, L"claude --resume into a NEW BACKGROUND tab \x2014 the list stays open, so you can bulk-open more");
                    resume.Click([this, rid, rdir, rtitle](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
                        Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak(), rid, rdir, rtitle]() {
                            if (auto self = weak.get())
                            {
                                self->_openClaudeTabInBackground = true;
                                auto reset = wil::scope_exit([self]() { self->_openClaudeTabInBackground = false; });
                                self->_ResumeSessionFromDisk(rid, rdir, rtitle);
                            }
                        });
                    });
                    rowMenu.Items().Append(resume);
                }

                // Launch-model picker: a SUBMENU — Default (the plain behavior) + one item per
                // configured model (the shared AgentModelMenu.h recipe), each forking into a NEW
                // BACKGROUND tab whose forked session starts on `--model <id>`.
                MenuFlyoutSubItem forkBtn;
                forkBtn.Text(L"Fork here");
                SessSetTip(forkBtn, winrt::hstring{ L"Fork into a NEW BACKGROUND tab (claude --resume --fork-session) \x2014 the original is untouched; the list stays open. Pick the model the fork starts on, or Default. " } + AgentModelEditHint());
                AgentFillModelPickItems(forkBtn.Items(), ::Agentmaster::LaunchMenuEntries(_appSettings.launchModels), [this, rid, rdir, forkTitle](winrt::hstring model) {
                    Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak(), rid, rdir, forkTitle, model]() {
                        if (auto self = weak.get())
                        {
                            // HOOKS.md "Interrupted turns": asked first when the session is in the middle of a turn; the
                            // background open rides the request (the question is async, so the flag is set around the fork
                            // itself, by _LaunchForkRequest).
                            ForkLaunchRequest request;
                            request.sourceId = rid;
                            request.dir = rdir;
                            request.title = forkTitle;
                            request.model = std::wstring{ model };
                            request.background = true;
                            request.origin = L"sessions-row";
                            self->_ForkAskingAboutRunningTurn(std::move(request));
                        }
                    });
                },
                                        _ModelSpecifyOpener(), _AddPresetsOpener());
                rowMenu.Items().Append(forkBtn);

                // Launch-model picker: a SUBMENU — "Default" (the plain behavior) + one item per
                // configured model (the shared AgentModelMenu.h recipe), each spawning the fresh
                // BACKGROUND session with `--model <id>`.
                MenuFlyoutSubItem fresh;
                fresh.Text(L"Open New Session Here");
                SessSetTip(fresh, winrt::hstring{ L"Start a FRESH BACKGROUND session in this directory \x2014 the list stays open. Pick the model it starts on, or Default. " } + AgentModelEditHint());
                AgentFillModelPickItems(fresh.Items(), ::Agentmaster::LaunchMenuEntries(_appSettings.launchModels), [this, rdir](winrt::hstring model) {
                    Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak(), rdir, model]() {
                        if (auto self = weak.get())
                        {
                            self->_openClaudeTabInBackground = true;
                            auto reset = wil::scope_exit([self]() { self->_openClaudeTabInBackground = false; });
                            self->_SpawnClaudeSession(winrt::hstring{ rdir }, winrt::hstring{ L"" }, static_cast<uint32_t>(-1), model);
                        }
                    });
                },
                                        _ModelSpecifyOpener(), _AddPresetsOpener());
                rowMenu.Items().Append(fresh);

                // --- Filter \xBB : narrow the list to sessions LIKE this one. Each facet ANDs with the
                // search box + the scope/Open/Hidden toggles (all applied together at this render's
                // chokepoint), and facets STACK across dimensions. A facet the anchor row already
                // matches is shown \x2713 and clicking it clears that facet (so each item is a clean
                // toggle). Picking a different time granularity replaces the time facet. Every item
                // defers one tick (the MenuFlyout restores focus + the action re-renders — the page's
                // pointer-handler discipline). The facets are pure browse-state; nothing is persisted. ---
                {
                    rowMenu.Items().Append(MenuFlyoutSeparator{});
                    MenuFlyoutSubItem filterSub;
                    filterSub.Text(L"Filter");
                    SessSetTip(filterSub, L"Narrow the list to sessions like this one \x2014 combines (AND) with the search box and the other filters.");
                    const auto addFacet = [&](_SessionsRowFilterKind kind, const std::wstring& label, const std::wstring& tip) {
                        MenuFlyoutItem it;
                        const bool active = _SessionsRowFilterMatchesAnchor(static_cast<int>(kind), r);
                        it.Text(winrt::hstring{ (active ? L"\x2713 " : L"") + label });
                        SessSetTip(it, winrt::hstring{ tip });
                        const int kindInt = static_cast<int>(kind);
                        // Defer the apply+render one tick off the menu click (the page's pointer-handler
                        // discipline — a synchronous tree rebuild mid-click is unsafe under XAML Islands).
                        // The crash that dogged this feature was NOT here — it was the chip's repeated
                        // tooltip wiring (fixed in AgentSetTip); the render path is the same proven one
                        // Hide/Resume use.
                        it.Click([this, kindInt, rid](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
                            Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak(), kindInt, rid]() {
                                if (auto self = weak.get())
                                {
                                    self->_ApplySessionsRowFilter(kindInt, rid);
                                }
                            });
                        });
                        filterSub.Items().Append(it);
                    };
                    addFacet(_SessionsRowFilterKind::SameDirectory, L"By Same Directory", L"Show only sessions whose working directory is this one (matched filesystem-aware). Click again on a matching row to clear.");
                    if (!r.branch.empty())
                    {
                        addFacet(_SessionsRowFilterKind::SameBranch, L"By Same Branch", L"Show only sessions on this git branch (\x201C" + r.branch + L"\x201D).");
                    }
                    filterSub.Items().Append(MenuFlyoutSeparator{});
                    addFacet(_SessionsRowFilterKind::SameDay, L"By Same Day", L"Show only sessions CREATED on the same calendar day as this one.");
                    addFacet(_SessionsRowFilterKind::SameWeek, L"By Same Week", L"Show only sessions CREATED in the same week (Monday\x2013Sunday) as this one.");
                    addFacet(_SessionsRowFilterKind::SameMonth, L"By Same Month", L"Show only sessions CREATED in the same calendar month as this one.");
                    if (r.fork || forkParents.count(r.id) != 0)
                    {
                        filterSub.Items().Append(MenuFlyoutSeparator{});
                        addFacet(_SessionsRowFilterKind::ForkFamily, L"By Fork Family", L"Show only this conversation together with its forks and fork-parent (the whole fork family within the listed window).");
                    }
                    if (_sessionsRowFilter.Any())
                    {
                        filterSub.Items().Append(MenuFlyoutSeparator{});
                        MenuFlyoutItem clearItem;
                        clearItem.Text(L"Clear filters");
                        SessSetTip(clearItem, L"Remove every active row filter.");
                        clearItem.Click([this](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
                            Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak()]() {
                                if (auto self = weak.get())
                                {
                                    self->_ClearSessionsRowFilter();
                                }
                            });
                        });
                        filterSub.Items().Append(clearItem);
                    }
                    rowMenu.Items().Append(filterSub);
                }

                rowMenu.Items().Append(MenuFlyoutSeparator{});

                // Favorite / Unfavorite (FAVORITES.md) — toggles the durable star (SessionStore), the
                // SAME toggle as clicking the ★ column or the session tab's right-click menu.
                {
                    const bool fav = _sessionsFavorites.count(rid) != 0;
                    MenuFlyoutItem favItem;
                    favItem.Text(fav ? L"Unfavorite" : L"Favorite");
                    SessSetTip(favItem, winrt::hstring{ fav ? L"Remove the star \x2014 stop keeping this session in your favorites." : L"Star this session \x2014 keep it in your favorites (filter with the \x2605 Favorite checkbox)." });
                    favItem.Click([this, rid](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
                        Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak(), rid]() {
                            if (auto self = weak.get())
                            {
                                self->_ToggleSessionFavorite(rid);
                            }
                        });
                    });
                    rowMenu.Items().Append(favItem);
                }

                // Edit Title — the durable per-session title (persisted in the SessionStore; for an
                // OPEN session it routes through the live rename so the tab + Explorer/board lens track
                // it, Rule #11). Opens the SAME in-place editor the slow-double-click gesture does — a
                // ContentDialog text box gets no keypresses under XAML Islands, so editing is inline.
                // Placed directly below Favorite (grouped with it, above the Hide separator).
                {
                    MenuFlyoutItem editTitle;
                    editTitle.Text(L"Edit Title");
                    SessSetTip(editTitle, L"Rename this session \x2014 edits the title in place and remembers it (persisted per session).");
                    editTitle.Click([this, rid](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
                        Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak(), rid]() {
                            if (auto self = weak.get())
                            {
                                self->_BeginSessionsRename(rid);
                            }
                        });
                    });
                    rowMenu.Items().Append(editTitle);
                }

                // Rename Automatically — directly below Edit Title, this menu's rename (AI_TITLES.md §13; the user's request of
                // 2026-12-24: "In all places that allow Rename (via menu context), I want below a Rename Automatically"). It works
                // for every row: a session the registry has no record of is named from what the row shows (AiRetitleOnDisk), read
                // at the click — a new title redraws the table, but the folder pass fills a row's inferred folder in silently.
                {
                    MenuFlyoutItem autoTitle;
                    autoTitle.Text(kAutoRenameMenuLabel);
                    SessSetTip(autoTitle, kAutoRenameMenuTip);
                    autoTitle.Click([this, rid](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
                        Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak(), rid]() {
                            const auto self = weak.get();
                            if (!self)
                            {
                                return;
                            }
                            for (const auto& row : self->_sessionsRows)
                            {
                                if (row.id == rid)
                                {
                                    const ::Agentmaster::AiRetitleOnDisk onDisk{ row.title, row.dir, row.inferredDir };
                                    self->_RenameSessionAutomatically(rid, L"sessions page", &onDisk); // noexcept
                                    return;
                                }
                            }
                            self->_RenameSessionAutomatically(rid, L"sessions page"); // the row left the list meanwhile: the registry's record, if any
                        });
                    });
                    rowMenu.Items().Append(autoTitle);
                    // Grayed while a new title for this session is on its way, by the state at each OPEN: the menu was built with its
                    // row, maybe long before. The item weakly: the menu owns this handler.
                    rowMenu.Opening([weakItem = winrt::make_weak(autoTitle), rid](const winrt::Windows::Foundation::IInspectable&, const winrt::Windows::Foundation::IInspectable&) {
                        if (const auto item = weakItem.get())
                        {
                            item.IsEnabled(!::Agentmaster::AiRetitleInProgress(rid));
                        }
                    });
                }

                // Tags — the bookmark-tags panel (the WT tab menu's "Tags" twin) for this row's
                // session. Works for CLOSED / never-managed on-disk sessions too (the SessionStore
                // is id-keyed): the tag filters this page's tag chips immediately, and the bookmark
                // badges appear whenever a tab hosts the session. Anchored under the clicked row
                // (the row element may be recycled by a re-render before the deferred open — the
                // page guards the transform and falls back). Grouped with Favorite / Edit Title
                // (session metadata), above the Hide separator.
                {
                    MenuFlyoutItem tagsItem;
                    tagsItem.Text(L"Tags");
                    SessSetTip(tagsItem, L"Bookmark tags for this session \x2014 add a tag (pick its color) or toggle existing ones; tags show as small bookmarks on the session's tab and filter this list via the tag chips above.");
                    const auto rowAnchor = rowB; // captured for the deferred open's placement
                    tagsItem.Click([this, rid, rowAnchor](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
                        Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak(), rid, rowAnchor]() {
                            if (auto self = weak.get())
                            {
                                self->_OpenTagEditorForElement(rid, rowAnchor);
                            }
                        });
                    });
                    rowMenu.Items().Append(tagsItem);
                }

                rowMenu.Items().Append(MenuFlyoutSeparator{});

                // Hide / Unhide — toggles AppSettings.hiddenSessionIds. A revealed hidden row (only
                // visible while the "Hidden" filter is on) offers Unhide; every other row offers Hide.
                MenuFlyoutItem hideItem;
                if (rHidden)
                {
                    hideItem.Text(L"Unhide");
                    SessSetTip(hideItem, L"Bring this session back into the list (it was hidden, or auto-hidden when its tab was deleted).");
                    hideItem.Click([this, rid](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
                        Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak(), rid]() {
                            if (auto self = weak.get())
                            {
                                self->_UnhideSessionFromList(rid);
                            }
                        });
                    });
                }
                else
                {
                    hideItem.Text(L"Hide from list");
                    SessSetTip(hideItem, L"Hide this session from the list \x2014 it stays on disk and can be brought back from Settings, or shown again with the \x201CHidden\x201D filter.");
                    hideItem.Click([this, rid](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
                        Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak(), rid]() {
                            if (auto self = weak.get())
                            {
                                self->_HideSessionFromList(rid);
                            }
                        });
                    });
                }
                rowMenu.Items().Append(hideItem);
                rowB.ContextFlyout(rowMenu);
            }
            _sessionsRowsHost.Children().Append(rowB);
        }

        if (_sessionsCountText)
        {
            std::wstring counts = std::to_wstring(view.size());
            if (view.size() != _sessionsRows.size())
            {
                counts += L" of " + std::to_wstring(_sessionsRows.size());
            }
            counts += L" sessions \x00B7 ";
            counts += (_sessionsFromMs > 0) ? L"custom range" : kSessPresets[std::clamp(_sessionsWindowPreset, 0, kSessPresetCount - 1)].label;
            if (openOnly)
            {
                counts += L" \x00B7 open only"; // the "Open" filter is active (mirrors the "N hidden" note)
            }
            if (favOnly)
            {
                counts += L" \x00B7 favorites"; // FAVORITES.md: the "Favorite" filter is active
            }
            if (rowFilterActive)
            {
                counts += L" \x00B7 filtered"; // a row right-click "Filter" facet is narrowing the set (the chip shows which)
            }
            if (hiddenInWindow > 0)
            {
                // "N hidden" normally; "N hidden (shown)" while the reveal filter includes them.
                counts += L" \x00B7 " + std::to_wstring(hiddenInWindow) + (showHidden ? L" hidden (shown)" : L" hidden"); // resettable in Settings
            }
            if (_sessionsIndexing.load())
            {
                counts += L" \x00B7 indexing\x2026";
            }
            if (aiList)
            {
                // Agentmaster (the AI search): the rows are the model's list — the window, the
                // filters and the hidden set did not choose them, so the notes above would lie.
                counts = std::to_wstring(view.size()) + (view.size() == 1 ? L" session" : L" sessions") + L" \x00B7 AI search";
                if (_sessionsAiPreview)
                {
                    counts += L" \x00B7 choosing\x2026"; // a search's rows; the model's pick replaces them
                }
                if (_sessionsAiShownIds.size() > view.size())
                {
                    // Listed, but this page has no row for it (its index entry was not available).
                    counts += L" \x00B7 " + std::to_wstring(_sessionsAiShownIds.size() - view.size()) + L" not listed";
                }
            }
            _sessionsCountText.Text(winrt::hstring{ counts });
        }
    }

    void TerminalPage::_ShowSessionsDetail(const std::wstring& sessionId)
    {
        if (!_sessionsDetailHost)
        {
            return;
        }
        SessCloseTipsIn(_sessionsDetailHost); // a detail re-render under the pointer must not orphan an open tip
        _sessionsDetailHost.Children().Clear();
        const _SessionsRow* row = nullptr;
        for (const auto& r : _sessionsRows)
        {
            if (r.id == sessionId)
            {
                row = &r;
                break;
            }
        }
        if (!row)
        {
            _sessionsDetailHost.Children().Append(SessText(L"Select a session", 12, false, 0.5));
            return;
        }
        const int64_t now = SessNowMs();

        _sessionsDetailHost.Children().Append(SessText(winrt::hstring{ row->title }, 15, true, 1.0));
        // Agentmaster (SESSIONS.md §9.12): the AI search's evidence for this session, in full, right under its title —
        // the line the table row trims. Only for a row of the AI list the model showed (not a preview, not a normal row).
        if (const std::wstring why = _SessionsAiReasonFor(row->id); !why.empty())
        {
            auto quote = SessAiReasonQuote(why, /*wrap*/ true);
            SessSetTip(quote, L"Why the AI search shows it", L"The evidence the AI search saw when it read this session: the user's own words in it, or Claude's, or what the session shows.");
            _sessionsDetailHost.Children().Append(quote);
        }
        const auto meta = [&](const std::wstring& k, const std::wstring& v) {
            if (v.empty())
            {
                return;
            }
            auto t = SessText(winrt::hstring{ k + L"  " + v }, 11, false, 0.65);
            t.TextWrapping(TextWrapping::Wrap);
            _sessionsDetailHost.Children().Append(t);
        };
        // id / dir / branch are shown by the full summary box below (full=true), so don't repeat
        // them here — keep only what the box LACKS: the timing, the weight (msgs · tools · KB), the
        // fork lineage, and (below) the live presence line.
        meta(L"created", SessAgo(row->createdMs, now) + L" ago \x00B7 active " + SessAgo(row->lastActivityMs, now) + L" ago");
        {
            std::wstring weight = std::to_wstring(row->msgs) + L" messages \x00B7 " + std::to_wstring(row->tools) + L" tool calls \x00B7 " + std::to_wstring(row->sizeBytes / 1024) + L" KB";
            if (row->fork)
            {
                weight += L" \x00B7 fork of " + row->forkedFromId.substr(0, 8) + L"\x2026";
            }
            meta(L"weight", weight);
        }
        // Agentmaster (SESSIONS.md §10): where the session actually worked, when that is not its launch folder
        // (the summary box below names the launch folder) — the folder filter matches both folders.
        if (!row->inferredDir.empty())
        {
            meta(L"works in", row->inferredDir + L"  (inferred from its tool calls)");
        }
        const auto reg = _sessionRegistry ? _sessionRegistry->Get(row->id) : std::nullopt;
        if (reg && reg->live)
        {
            meta(L"state", reg->presenceStatus.empty() ? L"OPEN in this app" : (L"OPEN \x00B7 claude: " + reg->presenceStatus));
        }

        // Actions: Jump (live here) / Resume here (transcript-gated seam) / Open New Session Here.
        StackPanel actions;
        actions.Orientation(Orientation::Horizontal);
        actions.Spacing(6);
        actions.Margin(Thickness{ 0, 4, 0, 6 });
        const std::wstring id = row->id, dir = row->dir, title = row->title;
        if (_claudeTabs.find(id) != _claudeTabs.end())
        {
            Button jump;
            jump.Content(winrt::box_value(winrt::hstring{ L"Jump to tab" }));
            SessSetTip(jump, L"Jump to tab", L"This session is already open \x2014 switch to its tab, hopping to its window first if it lives in another one.");
            jump.Click([this, id](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
                Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak(), id]() {
                    if (auto self = weak.get())
                    {
                        self->_ActivateClaudeSession(winrt::hstring{ id });
                    }
                });
            });
            actions.Children().Append(jump);
        }
        else
        {
            Button resume;
            resume.Content(winrt::box_value(winrt::hstring{ L"Resume here" }));
            SessSetTip(resume, L"Resume here", L"Continue this conversation in a tab of its own, picking up where it left off with its full history. It comes back fully managed \x2014 tracked on the Triage Board, with its queue restored.");
            resume.Click([this, id, dir, title](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
                Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak(), id, dir, title]() {
                    if (auto self = weak.get())
                    {
                        self->_ResumeSessionFromDisk(id, dir, title);
                    }
                });
            });
            actions.Children().Append(resume);
        }
        // Fork here — ALWAYS offered (unlike Resume it is safe on a LIVE session too: the fork
        // writes its OWN new transcript, the parent's is untouched — no two-writers hazard).
        // A SPLIT button (launch-model picker): the primary face keeps the one-click default fork;
        // the chevron opens the shared "Default + models" picker (AgentModelMenu.h), the fork
        // starting on the picked `--model <id>` — same shape as the Open-New split button below.
        {
            winrt::Microsoft::UI::Xaml::Controls::SplitButton forkBtn;
            forkBtn.Content(winrt::box_value(winrt::hstring{ L"Fork here" }));
            SessSetTip(forkBtn, L"Fork here", winrt::hstring{ L"Branch a new conversation off this one \x2014 it starts with the same history but writes its own from there, so the original is left exactly as it is. Safe even while the session is running. The \x25BE picks which model the fork starts on. " } + AgentModelEditHint());
            // A never-prompted row's display title is the page's placeholder — pass empty so the
            // fork seam derives a smart name instead of "(no prompt yet) (fork)".
            const std::wstring forkTitle = row->msgs > 0 ? title : std::wstring{};
            const auto forkHere = [this, id, dir, forkTitle](winrt::hstring model) {
                Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak(), id, dir, forkTitle, model]() {
                    if (auto self = weak.get())
                    {
                        // HOOKS.md "Interrupted turns": asked first when the session is in the middle of a turn.
                        ForkLaunchRequest request;
                        request.sourceId = id;
                        request.dir = dir;
                        request.title = forkTitle;
                        request.model = std::wstring{ model };
                        request.origin = L"sessions-detail";
                        self->_ForkAskingAboutRunningTurn(std::move(request));
                    }
                });
            };
            forkBtn.Click([forkHere](const winrt::Microsoft::UI::Xaml::Controls::SplitButton&, const winrt::Microsoft::UI::Xaml::Controls::SplitButtonClickEventArgs&) {
                forkHere(winrt::hstring{}); // the primary face = Default (exactly the old button)
            });
            {
                MenuFlyout modelMenu;
                AgentFillModelPickItems(modelMenu.Items(), ::Agentmaster::LaunchMenuEntries(_appSettings.launchModels), forkHere, _ModelSpecifyOpener(), _AddPresetsOpener());
                forkBtn.Flyout(modelMenu);
            }
            actions.Children().Append(forkBtn);
        }
        // Open New Session Here — a SPLIT button (launch-model picker): the primary face keeps the
        // one-click default spawn this always was; the chevron opens the SAME "Default + models"
        // picker every "Open New Session Here" menu grew (the shared AgentModelMenu.h recipe), so
        // the detail pane and the row menu can never drift.
        winrt::Microsoft::UI::Xaml::Controls::SplitButton fresh;
        fresh.Content(winrt::box_value(winrt::hstring{ L"Open New Session Here" }));
        SessSetTip(fresh, L"Open New Session Here", winrt::hstring{ L"Start a brand-new Claude session in this session's working directory \x2014 same folder, no shared history. The \x25BE picks which model it starts on. " } + AgentModelEditHint());
        const auto spawnFreshHere = [this, dir](winrt::hstring model) {
            Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak(), dir, model]() {
                if (auto self = weak.get())
                {
                    self->_SpawnClaudeSession(winrt::hstring{ dir }, winrt::hstring{ L"" }, static_cast<uint32_t>(-1), model);
                }
            });
        };
        fresh.Click([spawnFreshHere](const winrt::Microsoft::UI::Xaml::Controls::SplitButton&, const winrt::Microsoft::UI::Xaml::Controls::SplitButtonClickEventArgs&) {
            spawnFreshHere(winrt::hstring{}); // the primary face = Default (exactly the old button)
        });
        {
            MenuFlyout modelMenu;
            AgentFillModelPickItems(modelMenu.Items(), ::Agentmaster::LaunchMenuEntries(_appSettings.launchModels), spawnFreshHere, _ModelSpecifyOpener(), _AddPresetsOpener());
            fresh.Flyout(modelMenu);
        }
        actions.Children().Append(fresh);
        _sessionsDetailHost.Children().Append(actions);

        // Hit snippets (when a content search produced them) — the matched messages in scope tags.
        if (const auto sn = _sessionsHitSnippets.find(row->id); sn != _sessionsHitSnippets.end() && !sn->second.empty())
        {
            _sessionsDetailHost.Children().Append(SessText(L"MATCHES", 11, true, 0.5));
            for (const auto& s : sn->second)
            {
                auto t = SessText(winrt::hstring{ s }, 11, false, 0.8);
                t.TextWrapping(TextWrapping::Wrap);
                _sessionsDetailHost.Children().Append(t);
            }
        }

        // SUMMARY header + the view toggles (truncate / wrap) -- positioned like the per-tab summary
        // panel's times-bar toggles (a 2-column row: heading on the left, glyph buttons hugging the right).
        // Truncate caps long messages; Wrap keeps real newlines. Both flip the GLOBAL summary settings
        // (AppSettings) AND re-render this detail (the toggle handlers call _InvalidateSessionsSummaryForToggle),
        // so the box below updates in place; the glyph is bright when the toggle is ON, dim when OFF.
        // (Selecting + copying summary text uses the built-in selection flyout -- no menu override here,
        // unlike the per-tab panel.)
        {
            Grid sumHdr;
            ColumnDefinition c0;
            c0.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
            ColumnDefinition c1;
            c1.Width(GridLengthHelper::FromValueAndType(0, GridUnitType::Auto));
            sumHdr.ColumnDefinitions().Append(c0);
            sumHdr.ColumnDefinitions().Append(c1);
            sumHdr.Margin(Thickness{ 0, 4, 0, 0 });

            auto lbl = SessText(L"SUMMARY", 11, true, 0.5);
            lbl.VerticalAlignment(VerticalAlignment::Center);
            Grid::SetColumn(lbl, 0);
            sumHdr.Children().Append(lbl);

            StackPanel toggleStrip;
            toggleStrip.Orientation(Orientation::Horizontal);
            toggleStrip.HorizontalAlignment(HorizontalAlignment::Right);
            toggleStrip.Spacing(2);
            // The title is explicit: the button's content is a bare "…" / "↵" glyph — no label to derive
            // a heading from (and the glyph itself would make a nonsense one).
            const auto makeToggle = [this](const wchar_t* glyph, bool on, const std::wstring& title, const std::wstring& tip, bool isWrap) -> Button {
                auto g = SessText(winrt::hstring{ glyph }, 13, false, on ? 0.95 : 0.4); // bright when ON, dim when OFF
                // NB: fully-qualify the type — TerminalPage is a XAML Page, so unqualified `FontFamily` in a
                // member (or a [this] lambda) binds to the inherited Control.FontFamily PROPERTY, not the type.
                g.FontFamily(winrt::Windows::UI::Xaml::Media::FontFamily{ L"Segoe UI Symbol" }); // carries the ellipsis / return-arrow glyphs
                Button b;
                b.Background(SessBrush(0, 0, 0, 0));
                b.BorderThickness(Thickness{ 0, 0, 0, 0 });
                b.Padding(Thickness{ 4, 0, 4, 0 });
                b.MinWidth(0);
                b.MinHeight(0);
                b.Content(g);
                SessSetTip(b, winrt::hstring{ title }, winrt::hstring{ tip });
                b.Click([this, isWrap](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
                    Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak(), isWrap]() {
                        if (auto self = weak.get())
                        {
                            if (isWrap)
                            {
                                self->_ToggleSummaryWrap();
                            }
                            else
                            {
                                self->_ToggleSummaryTruncate();
                            }
                        }
                    });
                });
                return b;
            };
            toggleStrip.Children().Append(makeToggle(L"\x2026", _appSettings.summaryPanelTruncate, L"Truncate long messages", L"On: cap each message to a short preview, so a long conversation stays skimmable. Off: show every message in full. Bright means on. This applies everywhere the summary is drawn, not just here.", /*isWrap*/ false));
            toggleStrip.Children().Append(makeToggle(L"\x21B5", _appSettings.summaryPanelWrapNewlines, L"Keep line breaks", L"On: show each message's real line breaks, over several lines. Off: fold it onto one line, with the breaks written out as \\n. Bright means on. This applies everywhere the summary is drawn, not just here.", /*isWrap*/ true));
            // Agentmaster: a REFRESH button (rightmost) -- drop this session's cached summary + re-render so
            // the box re-reads the transcript NOW (the cache is keyed by mtime, which can lag a change, or you
            // just want a fresh pull). Steady-colored (not a toggle); same transparent-button styling.
            {
                const std::wstring rid = row->id;
                auto rg = SessText(L"\x21BB", 13, false, 0.7); // ↻ refresh / reload
                rg.FontFamily(winrt::Windows::UI::Xaml::Media::FontFamily{ L"Segoe UI Symbol" });
                Button rb;
                rb.Background(SessBrush(0, 0, 0, 0));
                rb.BorderThickness(Thickness{ 0, 0, 0, 0 });
                rb.Padding(Thickness{ 4, 0, 4, 0 });
                rb.MinWidth(0);
                rb.MinHeight(0);
                rb.Content(rg);
                SessSetTip(rb, L"Refresh the summary", L"Throw away this session's cached summary and build it again from the conversation as it stands now. The cache normally follows the file's timestamp, which can lag a change by a moment.");
                rb.Click([this, rid](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
                    Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak(), rid]() {
                        if (auto self = weak.get())
                        {
                            self->_sessionsSummaryCache.erase(rid); // drop the cached render so _ShowSessionsDetail re-analyzes the transcript
                            if (self->_sessionsSelectedId == rid)
                            {
                                self->_ShowSessionsDetail(rid);
                            }
                        }
                    });
                });
                toggleStrip.Children().Append(rb);
            }
            Grid::SetColumn(toggleStrip, 1);
            sumHdr.Children().Append(toggleStrip);
            _sessionsDetailHost.Children().Append(sumHdr);
        }

        // The full session-summary box — the SAME session-end.js analyzer the per-tab overlay's
        // summary panel renders (RenderSessionSummaryBox), here full=true so it carries id / Dir /
        // Folder / Resume / Branch / Tasks + the numbered Messages (deduped, whole-file, noise-
        // filtered) + Files Read/Created/Edited + any plan-start/plan-end lineage. Off-thread whole-
        // file analyze, cached by (id, transcript mtime). It SUPERSEDES the old flat PROMPTS list —
        // the box's Messages section is the same prompts, deduped over the WHOLE transcript.
        if (const auto it = _sessionsSummaryCache.find(row->id); it != _sessionsSummaryCache.end() && it->second.mtime == row->lastActivityMs)
        {
            // Warm cache — a prior view OR a background prefetch already analyzed this transcript;
            // render instantly, no spinner. (An empty analyze is cached as empty => nothing shown.)
            if (!it->second.text.empty())
            {
                SessAppendSummaryBox(_sessionsDetailHost, it->second.text);
            }
        }
        else
        {
            // Cold: show a loading icon in the summary area and analyze off-thread. The load's
            // completion re-renders this pane (cache hit => the box replaces the spinner). The call
            // dedupes against an in-flight prefetch of the same id.
            _sessionsDetailHost.Children().Append(SessSummaryLoading());
            _LoadSessionsSummary(row->id, row->dir, row->lastActivityMs);
        }
    }

    // Off-thread: resolve the transcript, run the WHOLE-FILE session-end.js analyzer, and render the
    // FULL summary box (full=true) — the SAME RenderSessionSummaryBox the per-tab overlay's summary
    // panel uses, so the two renderings can never drift. An EMPTY live glyph/label means the box's
    // header line appears ONLY for a plan-start/plan-end session (auto-detected) — the live state is
    // shown by the detail's own rows, not duplicated. resumeCmd is the descriptive `claude --resume
    // <id>` (the page's Resume/Fork buttons do the real, hook-wired launch). Cached by (id, mtime).
    winrt::fire_and_forget TerminalPage::_LoadSessionsSummary(std::wstring sessionId, std::wstring dir, int64_t mtime)
    {
        // Dedupe: one analyze per id at a time — a foreground select and a background prefetch can
        // both target the same row; collapse them so the transcript is read once. The completion
        // below re-renders the detail IFF this id is the one currently selected, regardless of which
        // call started the load, so a prefetch finishing after the user lands on it clears its spinner.
        if (_sessionsSummaryLoading.count(sessionId))
        {
            co_return;
        }
        if (const auto it = _sessionsSummaryCache.find(sessionId); it != _sessionsSummaryCache.end() && it->second.mtime == mtime)
        {
            co_return; // already warm (a prior view or a completed prefetch)
        }
        _sessionsSummaryLoading.insert(sessionId);
        // Capture the GLOBAL summary toggles on the UI thread (the detail honors them like the per-tab
        // overlay's summary panel): wrap = real newlines vs literal "\n"; truncate = cap long messages.
        // A change to either clears _sessionsSummaryCache (the toggle handlers), so the next load re-renders.
        const bool wrapNewlines = _appSettings.summaryPanelWrapNewlines;
        const bool truncate = _appSettings.summaryPanelTruncate;
        auto weakThis{ get_weak() };
        // Agentmaster (contained): an exception escaping this fire_and_forget == winrt::terminate() ==
        // the whole app dies silently (the v0.6.x resume crash-loop class). The INNER try degrades an
        // analyze/render throw to an empty box while the normal completion still runs (it erases the
        // loading marker, so the row can retry on the next growth); the OUTER catch covers the rare
        // rest (a capture bad_alloc, resume_foreground at shutdown) — log, never crash.
        try
        {
        co_await winrt::resume_background();

        std::wstring text;
        try
        {
            const std::wstring path = ::Agentmaster::ResolveClaudeTranscriptPath(sessionId);
            if (!path.empty())
            {
                const auto a = ::Agentmaster::AnalyzeSessionTranscript(path, 0 /* whole file */);
                std::wstring planFile = a.planFilePath;
                if (planFile.empty() && a.hasPlanContent && !a.parentSessionId.empty())
                {
                    // A plan-start session's plan file lives in its PARENT transcript (session-end.js).
                    const std::wstring parentPath = ::Agentmaster::ResolveClaudeTranscriptPath(a.parentSessionId);
                    if (!parentPath.empty())
                    {
                        planFile = ::Agentmaster::FindPlanFileInTranscript(parentPath);
                    }
                }
                // Newest first, like every summary list (kSummaryListOrder — the owner's pick of 2026-11-28,
                // "Everywhere"): the detail box's latest message is its first numbered line and the numbers count
                // down to 1, each message keeping the number it has in time order. No conversation rows here (null):
                // the box lists the part after the last /compact, as it always has.
                text = ::Agentmaster::RenderSessionSummaryBox(a, sessionId, dir, path, L"claude --resume " + sessionId, L"" /* no live glyph */, L"" /* empty label => header only for plan */, planFile, /*full*/ true, wrapNewlines, truncate, nullptr /* the classic list */, ::Agentmaster::kSummaryListOrder);
            }
        }
        catch (...)
        {
            text.clear();
            ::Agentmaster::AgentLogCaughtException(L"_LoadSessionsSummary analyze (contained)");
        }

        co_await winrt::resume_foreground(Dispatcher());
        auto self = weakThis.get();
        if (!self)
        {
            co_return;
        }
        self->_sessionsSummaryLoading.erase(sessionId);
        self->_sessionsSummaryCache[sessionId] = _SessionsSummaryEntry{ mtime, std::move(text) };
        // Bound the cache over a long browse (each entry is a rendered box — up to tens of KB): past
        // a cap, keep only the current selection; neighbors re-prefetch on the next navigation.
        if (self->_sessionsSummaryCache.size() > 128)
        {
            std::optional<_SessionsSummaryEntry> keep;
            if (const auto sel = self->_sessionsSummaryCache.find(self->_sessionsSelectedId); sel != self->_sessionsSummaryCache.end())
            {
                keep = sel->second;
            }
            self->_sessionsSummaryCache.clear();
            if (keep)
            {
                self->_sessionsSummaryCache[self->_sessionsSelectedId] = std::move(*keep);
            }
        }
        // Re-render IFF this id is the row the user is looking at — replaces its spinner with the box.
        // A prefetch that completes for a non-selected row just warms the cache (no UI churn).
        if (self->_sessionsSelectedId == sessionId && self->_sessionsPageVisible.load(std::memory_order_relaxed))
        {
            self->_ShowSessionsDetail(sessionId);
        }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_LoadSessionsSummary");
        }
    }

    // PREFETCH adjacent rows' summaries into the background cache so navigation lands on a warm cache
    // (instant render, no spinner) — the "smooth experience" ask. direction +1 = the next two rows (a
    // Down look-ahead), -1 = the previous two (Up), 0 = the immediate upper + lower neighbor (a click).
    // No wrap at the ends (a wrapped row isn't "adjacent"); each not-yet-warm target kicks a background
    // _LoadSessionsSummary, which itself dedupes against an in-flight/cached load. UI thread only.
    void TerminalPage::_PrefetchSessionsSummaries(const std::wstring& anchorId, int direction)
    {
        if (anchorId.empty() || _sessionsVisibleOrder.empty())
        {
            return;
        }
        const int n = static_cast<int>(_sessionsVisibleOrder.size());
        int idx = -1;
        for (int i = 0; i < n; ++i)
        {
            if (_sessionsVisibleOrder[i] == anchorId)
            {
                idx = i;
                break;
            }
        }
        if (idx < 0)
        {
            return;
        }
        // Two rows in the travel direction, or the two neighbors for a click (direction 0).
        int targets[2];
        if (direction > 0)
        {
            targets[0] = idx + 1;
            targets[1] = idx + 2;
        }
        else if (direction < 0)
        {
            targets[0] = idx - 1;
            targets[1] = idx - 2;
        }
        else
        {
            targets[0] = idx - 1;
            targets[1] = idx + 1;
        }
        for (const int t : targets)
        {
            if (t < 0 || t >= n)
            {
                continue; // off the ends
            }
            const std::wstring& tid = _sessionsVisibleOrder[t];
            // Already warm? (cache key = id, validated by lastActivityMs.) Else find the row's dir +
            // mtime and kick the background analyze (deduped inside _LoadSessionsSummary).
            for (const auto& r : _sessionsRows)
            {
                if (r.id != tid)
                {
                    continue;
                }
                const auto cit = _sessionsSummaryCache.find(tid);
                if (cit == _sessionsSummaryCache.end() || cit->second.mtime != r.lastActivityMs)
                {
                    _LoadSessionsSummary(r.id, r.dir, r.lastActivityMs);
                }
                break;
            }
        }
    }

}
