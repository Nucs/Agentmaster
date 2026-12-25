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
//   AgentManagerContent.Settings.cpp    - keep-awake/reopen/activate buttons + the Settings cog overlay (tabs, save, env editor, UPDATES, claude-missing)
// ★ AgentManagerContent.AutoTesting.cpp  - the Auto Testing: plan + selection sync, prompt compose/history, Autorunner, the Summary tab, templates
//   AgentManagerContent.Launch.cpp      - the Launch bar's HOST half: _MakeLaunchBarHost, the forwarders, LaunchBoxText / SetLaunchBoxText (the bar itself: AgentLaunchBar.{h,cpp})
// ======================================================================================
//
// Agentmaster Manager tab: the FLIGHT PLAN -- plan rebuild + selection sync (managed + external read-only), prompt compose/history, the Autorunner toggle, the Summary tab, and plan templates. Partial TU of AgentManagerContent.cpp.
#include "pch.h"
#include "AgentManagerContent.h"

#include "AgentTipHelpers.h" // AgentSetTip — hover tooltips with working dismissal (XAML Islands)
#include "AgentAutomation.h" // the queue rows' and the runner toggle's accessible name, AutomationId and ItemStatus (E2E_TESTING.md §6.3)
#include "AgentCatchLog.h" // AgentLogCaughtException — swallowed-exception forensics (the wrapped live-draft read)
#include "AgentCopyActions.h" // CopySessionField — the shared copy-menu action (same path as the per-tab overlay's copy button)
#include "AgentMaster/PendingInput.h" // PickCurrentPromptText — the live-vs-remembered draft rule ("pull in the unsent prompt")
#include "AgentStatusColors.h" // ParseArgbHexColor / FormatArgbHexColor — the cog's "status flashing color" picker <-> AppSettings::flashRingColor
#include "AgentMaster/ClaudeSpawn.h" // NewSessionId (prompt ids)
#include "AgentMaster/FleetDb.h" // PersistFleetNow — Send now's Sent mark is committed before the prompt is typed (Rule #4)
#include "AgentMaster/Persistence.h" // templates: load/save/apply
#include "AgentMaster/ProfileBootstrap.h" // the cog's Profile row (active dir + Change… picker)
#include "AgentMaster/SessionRegistry.h"
#include "AgentMaster/Engine.h" // RecoverableWindows (the "Reopen Windows (N)" recover button)
#include "AgentMaster/ProcessInspect.h" // ReadTranscriptInfo (read-only Auto Testing of an external) + BringClaudeWindowToFront (EXTERNAL menu)
#include "AgentMaster/TranscriptStore.h" // ReadTranscriptQuickFacts — resolve a launch-box session id's cwd
#include "AgentMaster/Updater.h" // the in-app updater: the cog's "Check for updates" + the "vX available!" label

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
    void AgentManagerContent::_RebuildPlan(const std::vector<SessionInfo>& sessions)
    {
        _planHeaderHost.Children().Clear();
        _planListHost.Children().Clear();

        // EXTERNAL scope: the Auto Testing is READ-ONLY (externals are observe-only — we host no
        // ConPTY, so nothing to drive). With an external selected, show its conversation's prompts;
        // with none selected, the nothing-selected hint.
        // The compose box's placeholder advertises the "pull in the unsent prompt" click (§8a) only
        // while the SELECTED session actually holds one; every path that isn't a managed Claude session
        // with a draft falls back to the plain wording. Set from the remembered draft (the same value
        // the "3 dots" show) — a rebuild must never do a live buffer read.
        if (_treeScope == TreeScope::External)
        {
            _UpdateComposePlaceholder(false); // externals are observe-only — nothing to pull in
            _UpdateDraftPullButton(); // (§8b) same reason: hide the pull button in the EXTERNAL scope
            _UpdateAutorunnerButton(::Agentmaster::AutorunnerState{}, false); // not drivable (a default state: Off, no hold)
            if (!_selectedExternalTitle.empty())
            {
                _RebuildExternalPlan();
            }
            else
            {
                _planHeaderHost.Children().Append(Text(L"External claudes are observe-only \x2014 click one in the tree to see its conversation (read-only), or right-click to Adopt / Open New Session Here / Bring Window To Front.", 13, false, 0.6));
                _PinPlanToBottomOnSubjectChange(L""); // nothing scrollable shown — re-arm for the next real selection
            }
            return;
        }

        const auto sel = _Selected(sessions);
        if (!sel || !sel->live) // an archived (closed) session isn't planned here — restore it first
        {
            _planHeaderHost.Children().Append(Text(L"Select a session to plan its prompts.", 13, false, 0.6));
            _UpdateComposePlaceholder(false); // nothing selected -> nothing to pull in
            _UpdateDraftPullButton(); // (§8b) ...and nothing to offer either
            _UpdateAutorunnerButton(::Agentmaster::AutorunnerState{}, false); // no live session: dim the header toggle (a default state: Off, no hold)
            _PinPlanToBottomOnSubjectChange(L""); // re-arm so re-selecting a session pins to bottom again
            return;
        }

        // header
        auto titleRow = StackPanel{};
        titleRow.Orientation(Orientation::Horizontal);
        titleRow.Spacing(8);
        titleRow.Children().Append(Text(OneLine(sel->title.empty() ? std::wstring_view{ L"(untitled)" } : std::wstring_view{ sel->title }), 16, true, 1.0));
        {
            auto statePill = Pill(StateLabel(sel->state), StateColor(sel->state));
            AgentSetTitledTip(statePill, L"Current state", L"Which Triage Board column this session is sitting in right now. Hover that column's header for what the state means and what moves it out of there.");
            titleRow.Children().Append(statePill);
        }
        _planHeaderHost.Children().Append(titleRow);
        _planHeaderHost.Children().Append(Text(winrt::hstring{ _WorkDirOf(*sel) }, 12, false, 0.6)); // the EFFECTIVE work dir — matches the tree group / board card / tab color

        // The pull-in hint: this session is holding an UNSENT prompt (the same `pendingInput` its "3
        // dots" are pulsing for), so the empty compose box says clicking it brings that text here.
        // Suppressed once that exact draft has ALREADY been pulled in for this session (the one-shot
        // latch would silently refuse the click), so the placeholder never promises something the
        // click won't do — a NEW draft in the session clears the match and the hint returns.
        _UpdateComposePlaceholder(sel->kind == ::Agentmaster::AgentKind::Claude && !sel->pendingInput.empty() &&
                                  !(_promptPrefillSessionId == sel->id && _promptPrefillText == sel->pendingInput));
        // (§8b) ...and the conditional pull button, for the case the placeholder can't cover: the box is
        // NOT empty, so there is no placeholder to read — the draft and the composed text differ and the
        // button is what offers the swap. Re-evaluated here because a rebuild is also how a NEW draft
        // (the appear/clear flip notify) reaches this pane.
        _UpdateDraftPullButton();

        // reflect autorunner mode on the header toggle. A managed CODEX session is lifecycle+state
        // only — no stdin injector, no hooks, so the Tests Autorunner can never drive it (C4 is the
        // deferred injector work): show its (Off) mode DISABLED instead of an armable placebo that
        // would leave queued prompts silently Pending forever.
        _UpdateAutorunnerButton(sel->autorunner, sel->kind == ::Agentmaster::AgentKind::Claude);

        // (The SemiAuto one-click confirm banner — "Tests Autorunner ready: … [Send] [Skip]" — was built
        // here. It went away with the SemiAuto mode on 2026-10-09: a session is Paused or Auto, and a
        // paused session's next prompt goes out through Send now.)

        // The Auto Testing reflects EVERY message this session received — not only ones queued
        // here. Split the queue into a chronological "sent" summary (each tagged by origin:
        // queued-by-flight vs typed-straight-into-the-terminal) followed by the upcoming queue.
        std::vector<const QueuedPrompt*> sent;
        std::vector<const QueuedPrompt*> upcoming;
        for (const auto& p : sel->queue)
        {
            if (p.status == PromptStatus::Pending || p.status == PromptStatus::Held)
            {
                upcoming.push_back(&p);
            }
            else
            {
                sent.push_back(&p);
            }
        }
        // Order the summary by send time; an un-timestamped item (e.g. Skipped) sinks to the
        // bottom of the summary, just above the upcoming queue.
        std::stable_sort(sent.begin(), sent.end(), [](const QueuedPrompt* a, const QueuedPrompt* b) {
            const int64_t ka = a->sentAtUnixMs > 0 ? a->sentAtUnixMs : INT64_MAX;
            const int64_t kb = b->sentAtUnixMs > 0 ? b->sentAtUnixMs : INT64_MAX;
            return ka < kb;
        });

        if (sent.empty() && upcoming.empty())
        {
            _planListHost.Children().Append(Text(L"No messages yet. Type into the session, or queue one below.", 12, false, 0.6));
            _PinPlanToBottomOnSubjectChange(L""); // re-arm: the first message that arrives will pin to bottom
            return;
        }

        // One clickable prompt row. `showOrigin` (the sent summary) swaps the gate badge for a
        // flight/typed chip so you can see which messages the Manager sent vs. you typed.
        auto appendRow = [&](const QueuedPrompt& p, bool showOrigin) {
            const bool selected = (p.id == _selectedPromptId);

            auto row = StackPanel{};
            row.Orientation(Orientation::Horizontal);
            row.Spacing(8);
            row.Children().Append(Text(PromptGlyph(p.status), 13, false, 0.9));
            auto lbl = Text(p.label.empty() ? winrt::hstring{ p.text } : winrt::hstring{ p.label }, 13, false, 1.0);
            lbl.MaxWidth(320);
            row.Children().Append(lbl);
            if (showOrigin)
            {
                const bool typed = (p.origin == PromptOrigin::Typed);
                // Amber "typed" (a human keystroke) vs. blue "flight" (queued + injected by us).
                auto originPill = Pill(typed ? winrt::hstring{ L"typed" } : winrt::hstring{ L"auto" },
                                       typed ? ColorHelper::FromArgb(0xFF, 0xD9, 0xA6, 0x2E) : ColorHelper::FromArgb(0xFF, 0x4F, 0x8B, 0xD0));
                AgentSetTitledTip(originPill,
                                  typed ? L"Typed" : L"Auto",
                                  typed ?
                                      winrt::hstring{ L"You typed this prompt straight into the terminal. It is listed because Agentmaster records every message a session gets, not only the ones it sent itself." } :
                                      winrt::hstring{ L"Agentmaster queued this prompt and sent it for you \x2014 either the Prompt Queue Runner reached it, or you used Send now." });
                row.Children().Append(originPill);
            }
            else
            {
                row.Children().Append(Text(GateBadge(p.gate), 11, false, 0.5));
            }
            if (p.status == PromptStatus::Held)
            {
                row.Children().Append(Text(L"(held: agent asked a question)", 11, false, 0.6));
            }

            auto rowBtn = Button{};
            rowBtn.Content(row);
            rowBtn.HorizontalAlignment(HorizontalAlignment::Stretch);
            rowBtn.HorizontalContentAlignment(HorizontalAlignment::Left);
            rowBtn.Padding(Thickness{ 6, 3, 6, 3 });
            rowBtn.Margin(Thickness{ 0, 0, 0, 4 });
            rowBtn.Background(Fill(selected ? 0x40 : 0x14, 0x80, 0x80, 0x80));
            rowBtn.BorderThickness(Thickness{ 0, 0, 0, 0 });
            const auto pid = p.id;
            rowBtn.Click([this, pid](const IInspectable&, const RoutedEventArgs&) {
                _selectedPromptId = pid;
                _NotifyLensChanged(); // M10
                _Refresh();
            });
            // Right-click menu: Copy (this prompt's text) on every row, plus queue ops (Move up /
            // Move down / Delete) on UPCOMING rows only (a sent/historical row can't be reordered).
            // showOrigin is true for the SENT summary, false for the UPCOMING queue.
            rowBtn.ContextFlyout(_MakePromptMenu(pid, !showOrigin));
            AgentSetTitledTip(rowBtn,
                              showOrigin ? L"Sent message" : L"Queued prompt",
                              showOrigin ?
                                  winrt::hstring{ L"A message this session has already received, oldest first \x2014 whether Agentmaster sent it or you typed it. The row trims long text; right-click to copy the whole prompt." } :
                                  winrt::hstring{ L"A prompt waiting its turn. Click to select it; right-click to copy it, move it up or down the order, or drop it from the queue. The next one still pending is what the Prompt Queue Runner sends." });
            // Agentmaster (accessibility, E2E_TESTING.md §6.3): the row's content is a panel (glyph, text, chip), so its
            // name is the prompt's text as the row shows it; its id carries the prompt's key; its item status says what
            // the glyph and the chip say — the status word ("pending", "sent", "failed", …), who sent it (auto / typed,
            // for a sent row), and whether it is the selected row. The pane rebuilds on every change, so this is current.
            AgentSetAccessibleName(rowBtn, p.label.empty() ? std::wstring_view{ p.text } : std::wstring_view{ p.label });
            AgentSetAutomationId(rowBtn, AgentAutomationIdFor(L"am.mgr.queue.row.", p.id));
            {
                std::wstring_view statusWord = L"pending";
                switch (p.status)
                {
                case PromptStatus::Sent:
                    statusWord = L"sent";
                    break;
                case PromptStatus::Held:
                    statusWord = L"held";
                    break;
                case PromptStatus::Skipped:
                    statusWord = L"skipped";
                    break;
                case PromptStatus::Failed:
                    statusWord = L"failed";
                    break;
                case PromptStatus::Pending:
                default:
                    break;
                }
                AgentItemStatus status;
                status.Add(statusWord)
                    .Add(p.origin == PromptOrigin::Typed ? std::wstring_view{ L"typed" } : std::wstring_view{ L"auto" }, showOrigin)
                    .Add(kAgentStatusSelected, selected);
                AgentSetItemStatus(rowBtn, status.Text());
            }
            _planListHost.Children().Append(rowBtn);
        };

        // A small dim section caption (e.g. "SENT — 4  (1 typed)").
        auto caption = [&](const winrt::hstring& s, double topMargin) {
            auto c = Text(s, 11, true, 0.5);
            c.Margin(Thickness{ 0, topMargin, 0, 4 });
            _planListHost.Children().Append(c);
        };

        if (!sent.empty())
        {
            int typedCount = 0;
            for (const auto* p : sent)
            {
                if (p->origin == PromptOrigin::Typed)
                {
                    ++typedCount;
                }
            }
            caption(winrt::hstring{ L"SENT \x2014 " } + winrt::to_hstring(static_cast<int>(sent.size())) + L"  (" + winrt::to_hstring(typedCount) + L" typed)", 0.0);
            for (const auto* p : sent)
            {
                appendRow(*p, true);
            }
        }
        if (!upcoming.empty())
        {
            caption(winrt::hstring{ L"UPCOMING \x2014 " } + winrt::to_hstring(static_cast<int>(upcoming.size())), sent.empty() ? 0.0 : 8.0);
            for (const auto* p : upcoming)
            {
                appendRow(*p, false);
            }
        }
        // Default the view to the bottom (latest sent + the upcoming queue) the first time this
        // session's plan is shown — but not on a same-session _Refresh (keep the user's scroll).
        _PinPlanToBottomOnSubjectChange(sel->id);
    }

    // Agentmaster: the READ-ONLY Auto Testing for a selected EXTERNAL session — its conversation's
    // human prompts (read from the transcript on a background thread by _LoadExternalPlan). No
    // queue, no actions, no Autorunner: an external runs outside Agentmaster and we never drive it
    // (Rule #9/#13). The header offers Adopt as the path to make it controllable.
    void AgentManagerContent::_RebuildExternalPlan()
    {
        const bool isCodex = (_selectedExternalKind == ::Agentmaster::AgentKind::Codex);
        auto titleRow = StackPanel{};
        titleRow.Orientation(Orientation::Horizontal);
        titleRow.Spacing(8);
        titleRow.Children().Append(Text(_selectedExternalTitle.empty() ? winrt::hstring{ isCodex ? L"codex" : L"claude" } : winrt::hstring{ _selectedExternalTitle }, 16, true, 1.0));
        if (isCodex)
        {
            auto op = Pill(L"codex \x00B7 observe-only", Color{ 0xFF, 0x4E, 0xC9, 0xB0 });
            AgentSetTitledTip(op, L"Observe-only", L"A Codex session running outside Agentmaster. Its conversation is readable here, but it can't be driven \x2014 there is no queue or Send now for a session we don't host. Right-click it in the tree or on the board to adopt it.");
            titleRow.Children().Append(op);
        }
        else
        {
            auto op = Pill(L"external \x00B7 observe-only", Colors::Gray());
            AgentSetTitledTip(op, L"Observe-only", L"A Claude session running outside Agentmaster. Its conversation is readable here, but it can't be driven \x2014 there is no queue or Send now for a session we don't host. Right-click it in the tree or on the board to adopt it.");
            titleRow.Children().Append(op);
        }
        _planHeaderHost.Children().Append(titleRow);
        if (!_selectedExternalCwd.empty())
        {
            _planHeaderHost.Children().Append(Text(winrt::hstring{ _selectedExternalCwd }, 12, false, 0.6));
        }
        // Observe-only here (we host no ConPTY). Both agents can be adopted from the tree's right-click
        // menu — Adopt offers Fork a copy (safe while the original runs) or Resume the same conversation.
        _planHeaderHost.Children().Append(Text(isCodex ? winrt::hstring{ L"Read-only \x2014 an OpenAI Codex session running outside Agentmaster. Right-click it in the tree and \x201C" L"Adopt\x201D to bring its conversation under management (Fork a copy, or Resume)." } : winrt::hstring{ L"Read-only \x2014 runs outside Agentmaster. Right-click it in the tree and \x201C" L"Adopt\x201D to bring its conversation under management (Fork a copy, or Resume)." }, 11, false, 0.5));

        // Agentmaster: the idle RECAP (away_summary) above the prompts — the same ">5-min what we did /
        // what's next" synthesis the MANAGED summary box shows, here for an OBSERVE-ONLY external. The
        // recap rides ExternalClaudeRow.recap, filled by the Fleet Observer from the transcript TAIL —
        // the SAME region the SessionScanner pulls a managed session's recap from (an external has no
        // scanner cursor, so the observer is its provider; see ProcessObserver). Looked up live by the
        // selected id from the cached rows, so it refreshes as the observer re-tails it. Shown in FULL
        // (wrapping), never length-capped, matching the managed summary box's "Recap:" section.
        for (const auto& exr : _externalClaudes)
        {
            if (exr.sessionId == _selectedExternalSessionId && !exr.recap.empty())
            {
                auto recapText = Text(winrt::hstring{ L"Recap: " + exr.recap }, 12, false, 0.85);
                recapText.TextWrapping(TextWrapping::Wrap);
                recapText.TextTrimming(TextTrimming::None);
                recapText.Margin(Thickness{ 0, 6, 0, 0 });
                AgentSetTitledTip(recapText, L"Idle recap", L"Claude Code's own \x201C" L"what we did / what's next\x201D note. It writes one after a session has sat idle for more than about five minutes; this is read straight from the tail of its transcript, so it says where the session actually got to.");
                _planHeaderHost.Children().Append(recapText);
                break;
            }
        }

        if (_selectedExternalSessionId.empty())
        {
            _planListHost.Children().Append(Text(L"This external session hasn't been prompted yet \x2014 no conversation to show.", 12, false, 0.6));
            _PinPlanToBottomOnSubjectChange(L""); // nothing scrollable
            return;
        }
        if (_externalPlanLoadedFor != _selectedExternalSessionId)
        {
            _planListHost.Children().Append(Text(L"Loading conversation\x2026", 12, false, 0.6));
            _PinPlanToBottomOnSubjectChange(L""); // re-arm: pin once the prompts finish loading (the deferred render reaches the bottom call below)
            return;
        }
        if (_externalPlanPrompts.empty())
        {
            _planListHost.Children().Append(Text(L"No human prompts found in this conversation.", 12, false, 0.6));
            _PinPlanToBottomOnSubjectChange(L""); // nothing scrollable
            return;
        }

        const size_t total = _externalPlanPrompts.size();
        const size_t cap = 300; // bound the XAML we build for a very long conversation
        const size_t startIdx = (total > cap) ? (total - cap) : 0;
        {
            std::wstring capn = L"PROMPTS \x2014 " + std::to_wstring(total);
            if (startIdx > 0)
            {
                capn += L"  (showing last " + std::to_wstring(cap) + L")";
            }
            auto c = Text(winrt::hstring{ capn }, 11, true, 0.5);
            c.Margin(Thickness{ 0, 0, 0, 4 });
            _planListHost.Children().Append(c);
        }
        for (size_t i = startIdx; i < total; ++i)
        {
            const std::wstring& p = _externalPlanPrompts[i];
            std::wstring oneLine = p;
            const auto nl = oneLine.find_first_of(L"\r\n");
            if (nl != std::wstring::npos)
            {
                oneLine = oneLine.substr(0, nl);
            }
            if (oneLine.size() > 200)
            {
                oneLine = oneLine.substr(0, 197) + L"\x2026";
            }

            auto rowSp = StackPanel{};
            rowSp.Orientation(Orientation::Horizontal);
            rowSp.Spacing(8);
            rowSp.Children().Append(Text(winrt::to_hstring(static_cast<int>(i + 1)), 11, false, 0.4));
            auto lbl = Text(winrt::hstring{ oneLine }, 13, false, 0.95);
            lbl.MaxWidth(360);
            rowSp.Children().Append(lbl);

            auto rowBorder = Border{};
            rowBorder.Padding(Thickness{ 6, 3, 6, 3 });
            rowBorder.Margin(Thickness{ 0, 0, 0, 4 });
            rowBorder.Background(Fill(0x14, 0x80, 0x80, 0x80));
            rowBorder.CornerRadius(CornerRadius{ 4, 4, 4, 4 });
            rowBorder.Child(rowSp);
            _planListHost.Children().Append(rowBorder);
        }
        _PinPlanToBottomOnSubjectChange(L"x:" + _selectedExternalSessionId);
    }

    // Agentmaster: scroll the Auto Testing to the bottom the FIRST time a subject is shown (a managed
    // session's plan, or an external's read-only conversation). The newest SENT message + the UPCOMING
    // queue live at the bottom, so a freshly-opened plan defaults to "where things stand" rather than
    // the oldest message. Gated on the subject CHANGING — a same-subject _Refresh (a background state
    // change, claude floating its OSC title, a queue edit) must keep the user's current scroll, so we
    // never re-pin while you're reading history. The scroll is deferred to a clean tick and forces a
    // layout pass first, because _planListHost was just (re)populated this frame and the ScrollViewer's
    // ScrollableHeight isn't valid until it re-measures.
    void AgentManagerContent::_PinPlanToBottomOnSubjectChange(const std::wstring& subjectKey)
    {
        if (subjectKey == _planAutoScrolledFor)
        {
            return; // same subject as last pin (or both empty) — leave the user's scroll alone
        }
        _planAutoScrolledFor = subjectKey;
        if (subjectKey.empty() || !_planScroll)
        {
            return; // nothing scrollable shown (a hint / loading / empty state)
        }
        auto weak = get_weak();
        auto disp = _dispatcher;
        if (!disp)
        {
            return;
        }
        disp.TryEnqueue([weak]() {
            auto self = weak.get();
            if (!self || !self->_planScroll)
            {
                return;
            }
            self->_planScroll.UpdateLayout(); // realize the rows appended this frame so ScrollableHeight is real
            self->_planScroll.ChangeView(nullptr, self->_planScroll.ScrollableHeight(), nullptr, true); // jump (no animation) to the bottom
        });
    }

    // ---- selection / scope --------------------------------------------------

    std::optional<SessionInfo> AgentManagerContent::_Selected(const std::vector<SessionInfo>& sessions) const
    {
        for (const auto& s : sessions)
        {
            if (s.id == _selectedId)
            {
                return s;
            }
        }
        return std::nullopt;
    }

    void AgentManagerContent::_SelectSession(const std::wstring& id)
    {
        // Agentmaster: selecting a managed session — by a card/row click OR a tab switch (the page's
        // SelectSession() routes here) — drops that session's working directory into the Launch box, so
        // "Launch Claude" / Open-New-Session is pre-aimed where you're working. Done BEFORE the
        // already-selected early-out so a re-select re-aims it. The box is not focused during a card
        // click / tab switch, so its TextChanged path-picker logic early-outs (it never pops the
        // dropdown). We must re-validate EXPLICITLY here, not lean on TextChanged: a programmatic
        // _cwdBox.Text() set lands while the Manager content is OFF the live visual tree (a tab switch
        // makes another tab active, and MUX TabView hosts only the selected tab's content). The Text DP
        // value persists (you see the right path on return), but TextChanged does NOT reliably fire while
        // detached — so without this call the underline/button stay frozen on the previously-typed
        // value's RED/disabled state even though a valid working dir now shows (the reported bug).
        if (_cwdBox && _registry && !id.empty())
        {
            // Pre-aim Launch / Open-New-Session with the session's EFFECTIVE work dir (_WorkDirOf):
            // under the Inferred mode a new session opens where the selected one actually WORKS,
            // matching the dir its card/row/tab color show — else the launch cwd, as before.
            if (const auto s = _registry->Get(id); s && !_WorkDirOf(*s).empty())
            {
                _cwdBox.Text(winrt::hstring{ _WorkDirOf(*s) });
                _ValidateLaunchBox();
            }
        }

        // Selecting a managed session clears any external (read-only) selection — the Auto Testing is
        // one surface; a managed selection wins (it is drivable).
        const bool hadExternal = !_selectedExternalSessionId.empty();
        if (_selectedId == id && !hadExternal)
        {
            return;
        }
        if (_selectedId != id)
        {
            _ResetPromptHistory(); // prompt history is per-session — a new session starts fresh
        }
        _selectedExternalSessionId.clear();
        _selectedExternalCwd.clear();
        _selectedExternalTitle.clear();
        _selectedId = id;
        _selectedPromptId.clear();
        _NotifyLensChanged(); // M10: selection is part of the per-window lens
        _Refresh();
    }

    // Agentmaster: the board header's "Clear" button — deselect whatever managed session OR external is
    // selected (the Auto Testing then shows nothing-selected). A no-op when nothing is selected. Clears
    // BOTH selection kinds at once (the Launch box is left as-is — it is an independent launch target).
    void AgentManagerContent::_ClearSelection()
    {
        if (_selectedId.empty() && _selectedExternalSessionId.empty())
        {
            return; // nothing selected
        }
        _ResetPromptHistory(); // no session selected -> no history to recall
        _selectedId.clear();
        _selectedPromptId.clear();
        _selectedExternalSessionId.clear();
        _selectedExternalCwd.clear();
        _selectedExternalTitle.clear();
        _NotifyLensChanged(); // selection is part of the per-window lens
        _Refresh();
    }

    // Agentmaster (Linked Lenses): a managed board card / tree row was entered or left by the
    // pointer. Forward the raw event (id, entering) to the page, which owns the effective-hover
    // bookkeeping (the enter-B-before-leave-A matching + the "clear on leaving the Manager tab"
    // reset) — so this control holds no hover state to desync from the page. The page pills that
    // session's terminal tab while the Manager tab is active. NOT part of the lens — hover is
    // transient and per-pointer, never persisted.
    void AgentManagerContent::_ReportHover(const std::wstring& id, bool entering)
    {
        if (_hoverSessionHandler)
        {
            _hoverSessionHandler(winrt::hstring{ id }, entering);
        }
    }

    // Agentmaster (tab-strip reveal): a board card / tree row single-click asks the page to scroll that
    // session's tab into view. The selection path alone can't carry the request: a re-click of the
    // already-selected card early-outs in _SelectSession (no lens push), and the page only reveals on a
    // selection CHANGE — so returning to the Manager from tab X and clicking X's highlighted card used to
    // leave X's tab scrolled off the strip. The page applies its own conditions (Manager tab active, tab
    // hosted in that window). id: the clicked managed session (empty is a no-op). No return. Throws only
    // what the page's handler throws, and that handler catches + logs everything.
    void AgentManagerContent::_RequestSessionTabReveal(const std::wstring& id)
    {
        if (!id.empty() && _revealSessionTabHandler)
        {
            _revealSessionTabHandler(winrt::hstring{ id });
        }
    }

    // Agentmaster: select an EXTERNAL (observe-only) row -> the Auto Testing shows its conversation
    // READ-ONLY. We host no ConPTY for it (Rule #9/#13), so this never binds an injector; it only
    // surfaces what was prompted. Clears the managed selection (one Auto-Testing surface).
    void AgentManagerContent::_SelectExternal(const std::wstring& sessionId, const std::wstring& cwd, const std::wstring& title, ::Agentmaster::AgentKind kind, const std::wstring& rolloutPath)
    {
        _ResetPromptHistory(); // an external's Auto Testing is read-only — no managed history to recall
        // Nav audit: the user selected an EXTERNAL (unmanaged) session to inspect — board External
        // card or Explorer-Tree EXTERNAL row — surfacing its read-only conversation. Distinct from a
        // managed select (no tab-focus equivalent — we host no tab for it).
        ::Agentmaster::LogNav(L"manager select-external " + ::Agentmaster::ShortId(sessionId) + L" cwd=" + cwd);
        _selectedId.clear();
        _selectedPromptId.clear();
        _selectedExternalSessionId = sessionId;
        _selectedExternalCwd = cwd;
        _selectedExternalTitle = title;
        // Agentmaster: like a managed select, aim the Launch box at this external's cwd (so Launch /
        // Open-New-Session here is one keystroke). Unfocused box => no path-picker pop, and re-validate
        // EXPLICITLY — a programmatic Text set on the (detached, non-active-tab) Manager content does not
        // reliably raise TextChanged, so the launch underline/button would otherwise stay stuck on a
        // previously-typed invalid value's RED/disabled state (see _SelectSession).
        if (_cwdBox && !cwd.empty())
        {
            _cwdBox.Text(winrt::hstring{ cwd });
            _ValidateLaunchBox();
        }
        _selectedExternalKind = kind; // Phase C1: the read-only plan reader (Claude transcript vs Codex rollout)
        _selectedExternalRolloutPath = rolloutPath;
        // Linked Lenses: selecting an external — from the Explorer Tree OR a Triage-Board External
        // card — puts all three regions in agreement. Switch the tree to EXTERNAL so it lists the
        // externals with this one highlighted, and the Auto Testing renders its read-only conversation
        // (its render is gated on EXTERNAL scope, see _RebuildPlan). A no-op when invoked from the
        // tree (already EXTERNAL); the meaningful case is a board card click from LOCAL/GLOBAL.
        if (_treeScope != TreeScope::External)
        {
            _treeScope = TreeScope::External;
            _UpdateTreeScopeButton();
            _UpdateBoardScopeButton(); // keep the board's 2-way toggle in step (External reads GLOBAL there) — it shares the one scope state
        }
        _LoadExternalPlan(sessionId, cwd, kind, rolloutPath); // kicks off the (cached) background transcript/rollout read
        _NotifyLensChanged();
        _Refresh();
    }

    // Read the external conversation's human prompts on a BACKGROUND thread (a transcript can be
    // multi-MB; never parse it on the UI thread), then post the result back via the dispatcher. Cached
    // per id (_externalPlanLoadedFor) so re-selecting the same external doesn't re-read. A session
    // with no transcript yet (empty id) loads nothing (the plan shows "not prompted yet").
    void AgentManagerContent::_LoadExternalPlan(const std::wstring& sessionId, const std::wstring& cwd, ::Agentmaster::AgentKind kind, const std::wstring& rolloutPath)
    {
        if (_externalPlanLoadedFor == sessionId && !sessionId.empty())
        {
            return; // already loaded for this id
        }
        _externalPlanPrompts.clear();
        _externalPlanLoadedFor.clear(); // empty => loading / none
        if (sessionId.empty())
        {
            return; // never-prompted external: nothing to read
        }
        auto weak = get_weak();
        auto disp = _dispatcher;
        std::thread([weak, disp, sessionId, cwd, kind, rolloutPath]() {
            // Agentmaster (contained): a throw on this DETACHED thread == std::terminate == the whole
            // app dies (the v0.6.x resume crash-loop class) — contain and degrade to an empty prompt
            // list. The readers self-contain now; this nets the remaining glue (captures, vector copy).
            std::vector<std::wstring> prompts;
            try
            {
                // Whole transcript (maxBytes 0), cap the prompt count so a giant conversation stays
                // bounded. Codex (Phase C1) reads its date-sharded rollout (the path carried on the row);
                // Claude reads <projects>/<encode(cwd)>/<id>.jsonl. Both yield the human prompts in order.
                prompts = (kind == ::Agentmaster::AgentKind::Codex)
                              ? ::Agentmaster::ReadCodexRolloutInfo(rolloutPath, 0, 1000).userPrompts
                              : ::Agentmaster::ReadTranscriptInfo(cwd, sessionId, 0, 1000).userPrompts;
            }
            catch (...)
            {
                prompts.clear();
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[summary] contained _LoadExternalPlan read throw (no crash)\n");
            }
            if (!disp)
            {
                return;
            }
            disp.TryEnqueue([weak, sessionId, prompts = std::move(prompts)]() mutable {
                auto self = weak.get();
                if (!self)
                {
                    return;
                }
                // Stale guard: the user may have selected a different external while we were reading.
                if (self->_selectedExternalSessionId != sessionId)
                {
                    return;
                }
                try
                {
                    self->_externalPlanLoadedFor = sessionId;
                    self->_externalPlanPrompts = std::move(prompts);
                    self->_Refresh();
                }
                catch (...)
                {
                    // A XAML throw here would fail-fast the app (0xC000027B) — contain it.
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[summary] contained _LoadExternalPlan render throw (no crash)\n");
                }
            });
        }).detach();
    }

    void AgentManagerContent::_SetScope(const std::wstring& dir)
    {
        _scopeDir = dir;
        _NotifyLensChanged(); // M10: scope + collapsed-dir toggles funnel through here
        _Refresh();
    }

    // ---- action handlers ----------------------------------------------------

    // Agentmaster: the compose row's envelope ("Add to the queue") — append the compose box's text, verbatim, as a
    // new Pending prompt at the END of the selected session's Auto-Testing queue (a 56-char single-line label for the
    // list), then clear the box and keep focus in it so the next prompt can be typed at once. A no-op with no managed
    // selection (an EXTERNAL's read-only plan has no queue) or an empty box. Nothing is sent here: the Tests
    // Autorunner (or Send now) delivers the row later, so the queue's order is the delivery order.
    // (The comment that stood above this function belonged to the launch bar's agent-toggle repaint, which moved
    // with it into AgentLaunchBar::_UpdateLaunchAgentButton.)
    // PENDING_INPUT.md §8f: a text pulled in from a tab can hold a paste label ("[Pasted text #4 +8 lines]"). It is
    // queued with the pasted text in the label's place; when nobody has that text any more, the user is asked first and
    // the box keeps the text until they answer.
    void AgentManagerContent::_OnAddPrompt()
    {
        if (_selectedId.empty() || !_registry || !_addPromptBox)
        {
            return;
        }
        const auto queued = _ComposedPrompt();
        if (queued.text.empty())
        {
            return;
        }
        const auto id = _selectedId;
        if (!queued.missing.empty())
        {
            ::Agentmaster::LogNav(L"queue-without-paste " + ::Agentmaster::ShortId(id) + L" " + queued.missing + L" -> asking (compose box)");
            auto weak = get_weak();
            _Confirm(winrt::hstring{ ::Agentmaster::kQueueWithoutPasteTitle },
                     winrt::hstring{ ::Agentmaster::QueueWithoutPasteText(queued.missing) },
                     winrt::hstring{ ::Agentmaster::kQueueWithoutPasteButton },
                     [weak, id, text = queued.text]() { if (auto self = weak.get()) { self->_QueueComposedPrompt(id, text); } });
            return;
        }
        _QueueComposedPrompt(id, queued.text);
    }

    // Agentmaster (PENDING_INPUT.md §8f): what the compose box holds, as it must be queued or sent: a paste label that came
    // with the draft pulled out of a tab is replaced by the text behind it (_promptPrefillPastes). The one reader of the box
    // for Add to queue, the Send-now question and the send itself, so that what the user confirms is what goes out.
    //   returns — the text ("" for an empty or missing box) and the first label nobody can resolve, if any.
    //   throws  — std::bad_alloc on allocation failure; winrt::hresult_error from the box's Text().
    ::Agentmaster::QueuedDraftText AgentManagerContent::_ComposedPrompt() const
    {
        const std::wstring composed = _addPromptBox ? std::wstring{ _addPromptBox.Text() } : std::wstring{};
        // Another text in the box (a recalled or popped prompt) with labels of its own: the pulled draft's pastes are not its.
        const bool pulled = ::Agentmaster::PlaceholdersComeFrom(composed, _promptPrefillText);
        return ::Agentmaster::DraftTextForQueue(composed, pulled ? _promptPrefillPastes : std::vector<::Agentmaster::PasteJournalEntry>{});
    }

    // Agentmaster (PENDING_INPUT.md §8f): the half of _OnAddPrompt that queues — the prompt appended to the session's queue, the
    // compose box emptied and focused for the next one. Runs at once for a text that is whole, and after the user's
    // "Queue it anyway" for one that still holds a paste label.
    //   id   — the session it was composed for: the one selected at the click, whatever is selected by now.
    //   text — what the queue gets, whole (never empty).
    void AgentManagerContent::_QueueComposedPrompt(const std::wstring& id, const std::wstring& text)
    {
        if (!_registry || !_addPromptBox)
        {
            return;
        }
        std::wstring label = text.substr(0, 56);
        std::replace(label.begin(), label.end(), L'\n', L' ');
        std::replace(label.begin(), label.end(), L'\r', L' ');

        _registry->Update(id, [&](SessionInfo& s) {
            QueuedPrompt p;
            p.id = NewSessionId();
            p.label = label;
            p.text = text;
            s.queue.push_back(std::move(p));
        });
        // Nav audit: the user QUEUED a prompt to this session (the envelope). The first line is the
        // identifying context; Autorunner/Send-now later consumes it (the scheduler's [send] line).
        ::Agentmaster::LogNav(L"queue " + ::Agentmaster::ShortId(id) + L" \"" + label + L"\"");
        _addPromptBox.Text(L"");
        _promptPrefillPastes.clear(); // the box is empty: no label is left for these to answer (they can be megabytes)
        _Refresh();
        _FocusPromptBox(); // Agentmaster: keep focus in the editor so the user can queue the next prompt
    }

    // Agentmaster (queue pop): Ctrl+Shift+Up on an EMPTY compose box — pop the selected session's
    // LAST still-Pending queued prompt back into the editor, _OnAddPrompt's exact inverse ("take
    // back / edit what I just queued before the Autorunner fires it"). Empty-box-gated so composed
    // text can never be clobbered, and the find + capture + erase run in ONE registry Update
    // (TakeLastPendingPrompt) so a racing scheduler advance can't be un-recorded: a row that went
    // Sent between the keystroke and the lock simply isn't there to pop (completed history is never
    // taken), and the pop either moves the text whole or does nothing.
    bool AgentManagerContent::_PopLastQueuedPromptIntoBox()
    {
        if (_selectedId.empty() || !_registry || !_addPromptBox)
        {
            return false; // no drivable selection (an EXTERNAL's read-only plan has no queue)
        }
        if (!std::wstring{ _addPromptBox.Text() }.empty())
        {
            return false; // only an EMPTY box takes the pop — never overwrite what's being composed
        }
        const auto id = _selectedId;
        std::optional<QueuedPrompt> taken;
        _registry->Update(id, [&](SessionInfo& s) {
            taken = TakeLastPendingPrompt(s.queue);
        });
        if (!taken)
        {
            return false; // nothing Pending (or a race just sent it) — leave the chord to the TextBox
        }
        // Nav audit: the inverse of the envelope's `queue` line (same identifying label).
        ::Agentmaster::LogNav(L"queue-pop " + ::Agentmaster::ShortId(id) + L" \"" + taken->label + L"\"");
        if (taken->id == _selectedPromptId)
        {
            _selectedPromptId.clear(); // the row is gone — don't leave a dangling menu/Send-now target
        }
        _ApplyPromptHistoryText(taken->text); // the history recall's guarded setter: text + caret at end
        _ResetPromptHistory(); // the popped text is a fresh DRAFT — any stale history walk is over
        _Refresh(); // the upcoming list lost its last row
        return true;
    }

    void AgentManagerContent::_OnSendNow()
    {
        if (_selectedId.empty() || !_registry)
        {
            return;
        }
        // The "!" button ASKS before it fires — "Send now" injects into a live claude immediately.
        // Build a short preview of what WILL be sent (the compose box if non-empty, else the
        // selected / first-Pending queued prompt — the same target _DoSendNow picks), then confirm.
        // PENDING_INPUT.md §8f: the composed text with its pastes in place, exactly as _DoSendNow sends it — and a
        // label with no text behind it is said in this question, so it needs no second one.
        const auto composed = _ComposedPrompt();
        std::wstring preview = composed.text;
        if (preview.empty())
        {
            if (auto s = _registry->Get(_selectedId))
            {
                const QueuedPrompt* target = nullptr;
                if (!_selectedPromptId.empty())
                {
                    for (const auto& p : s->queue)
                    {
                        if (p.id == _selectedPromptId)
                        {
                            target = &p;
                            break;
                        }
                    }
                }
                if (!target)
                {
                    for (const auto& p : s->queue)
                    {
                        if (p.status == PromptStatus::Pending)
                        {
                            target = &p;
                            break;
                        }
                    }
                }
                if (target && target->remoteTranscribing)
                {
                    // MESSAGING.md §21.65: the target is a Telegram voice note whose words are still being transcribed — there is
                    // nothing to type yet, and it goes by itself the moment they are in (the scheduler holds everything behind it
                    // until then). Said in a one-button notice instead of the confirm: a Send would have nothing to send.
                    ::Agentmaster::LogNav(L"send-now " + ::Agentmaster::ShortId(_selectedId) + L" refused: a voice note still being transcribed");
                    _ShowVoiceNoteNotYetNotice();
                    return;
                }
                if (target)
                {
                    preview = target->label.empty() ? target->text : target->label;
                }
            }
        }
        if (preview.empty())
        {
            return; // nothing composed and nothing pending to send
        }
        std::wstring shown = preview.substr(0, 200);
        std::replace(shown.begin(), shown.end(), L'\n', L' ');
        std::replace(shown.begin(), shown.end(), L'\r', L' ');
        const std::wstring withoutPaste = composed.missing.empty() ?
                                              std::wstring{} :
                                              L"\n\nIt holds " + composed.missing + L", and Agentmaster has no copy of what was pasted there: Claude will see only that label.";
        auto weak = get_weak();
        _Confirm(L"Send now?",
                 winrt::hstring{ L"Send this prompt to the session right now?\n\n\x201C" } + winrt::hstring{ shown } + winrt::hstring{ L"\x201D" + withoutPaste },
                 L"Send",
                 [weak]() { if (auto self = weak.get()) { self->_DoSendNow(); } });
    }

    // The actual inject for "Send now" (runs after the confirm).
    void AgentManagerContent::_DoSendNow()
    {
        if (_selectedId.empty() || !_registry)
        {
            return;
        }

        // "Send now" sends what's in the compose box (and records it in the Auto Testing as a
        // Sent item) so typing + Send is one intuitive action. With an empty box it instead
        // sends the selected (or first Pending) already-queued prompt.
        // PENDING_INPUT.md §8f: with the text of its pastes in their labels' places. A label nobody can resolve goes as it
        // is: the confirm said so and the user pressed Send.
        const std::wstring composed = _ComposedPrompt().text;

        std::wstring textToSend;
        std::wstring sentPromptId; // Agentmaster: the prompt just marked Sent, for rollback on a failed inject
        if (!composed.empty())
        {
            std::wstring label = composed.substr(0, 56);
            std::replace(label.begin(), label.end(), L'\n', L' ');
            std::replace(label.begin(), label.end(), L'\r', L' ');
            _registry->Update(_selectedId, [&](SessionInfo& s) {
                QueuedPrompt p;
                p.id = ::Agentmaster::NewSessionId();
                p.label = label;
                p.text = composed;
                p.status = PromptStatus::Sent; // it's being sent right now
                p.attempts = 1;
                p.sentAtUnixMs = NowMs(); // timestamp so it sorts into the "sent" summary
                p.echoed = false; // await this injection's UserPromptSubmit echo (don't double-record)
                sentPromptId = p.id; // remember it so a failed inject can roll it back (Rule #4)
                s.queue.push_back(std::move(p));
            });
            textToSend = composed;
            if (_addPromptBox)
            {
                _addPromptBox.Text(L"");
            }
            _promptPrefillPastes.clear(); // as in _QueueComposedPrompt: the box is empty, so they answer no label any more
        }
        else
        {
            const auto promptId = _selectedPromptId;
            bool voiceNoteNotYet = false; // MESSAGING.md §21.65: the target became a voice note still being transcribed
            _registry->Update(_selectedId, [&](SessionInfo& s) {
                QueuedPrompt* target = nullptr;
                if (!promptId.empty())
                {
                    for (auto& p : s.queue)
                    {
                        if (p.id == promptId)
                        {
                            target = &p;
                            break;
                        }
                    }
                }
                if (!target)
                {
                    for (auto& p : s.queue)
                    {
                        if (p.status == PromptStatus::Pending)
                        {
                            target = &p;
                            break;
                        }
                    }
                }
                if (target && target->remoteTranscribing)
                {
                    // MESSAGING.md §21.65: never marked Sent — it has no words yet (the confirm above checked the queue as it was;
                    // a voice note may have taken the first place since). It goes by itself once its transcript fills it.
                    voiceNoteNotYet = true;
                    return;
                }
                if (target)
                {
                    textToSend = target->text;
                    sentPromptId = target->id; // remember it so a failed inject can roll it back (Rule #4)
                    target->status = PromptStatus::Sent;
                    target->attempts += 1;
                    target->sentAtUnixMs = NowMs();
                    target->echoed = false; // await this injection's UserPromptSubmit echo
                    target->enterRetries = 0; // fresh send -> reset the scheduler's Enter-retry watch
                    target->injectedAtUnixMs = 0; // fresh send -> injection evidence pending (DELIVERY.md §12)
                }
            });
            if (voiceNoteNotYet)
            {
                ::Agentmaster::LogNav(L"send-now " + ::Agentmaster::ShortId(_selectedId) + L" refused: a voice note still being transcribed");
                _ShowVoiceNoteNotYetNotice();
                _Refresh();
                return;
            }
        }

        if (!textToSend.empty())
        {
            // Inject + submit via a bracketed paste so a multi-line body lands as ONE message
            // (BuildPromptSubmission, #6) instead of submitting on the first embedded line break.
            // Agentmaster: check the result and roll the prompt back to Pending on a
            // failed inject. "Send now" marked it Sent above; if the selected session has no stdin
            // injector bound (not a live/bound tab yet, or an observe-only external), injecting fails
            // and the prompt would otherwise be a stranded phantom Sent that was never delivered
            // (Correctness Rule #4). Reverting to Pending keeps it in the queue to retry.
            // Agentmaster (PENDING_INPUT.md §9): through SubmitPrompt, the ONE send seam shared with the
            // autorunner — so a Send-now into a session that is holding an UNSENT draft swaps the draft
            // out and back instead of pasting this prompt on top of it. refundAutoSend is FALSE: a
            // Send-now never spent an autoSendsThisRun slot, so an aborted swap must not hand one back.
            // Agentmaster (Rule #4 — SESSIONS_STORE.md §4.4): the Sent mark is committed BEFORE the prompt is typed, so a crash
            // in between can never restore it as Pending and send it twice. This is the UI thread: the critical commit here is
            // NORMAL (in the OS cache at return — a kill loses nothing — and the store's writer fsyncs it within milliseconds).
            ::Agentmaster::PersistFleetNow();
            const bool delivered = _registry->SubmitPrompt({ _selectedId, sentPromptId, textToSend, false });
            // Nav audit: the user hit Send-now (the !) for this session — the prompt's first line +
            // whether it actually reached a bound injector (an unbound/observe-only target rolls back).
            std::wstring snLabel = textToSend.substr(0, 56);
            std::replace(snLabel.begin(), snLabel.end(), L'\n', L' ');
            std::replace(snLabel.begin(), snLabel.end(), L'\r', L' ');
            ::Agentmaster::LogNav(L"send-now " + ::Agentmaster::ShortId(_selectedId) + L" \"" + snLabel + L"\"" + (delivered ? L"" : L" (no injector \x2014 rolled back to Pending)"));
            if (!delivered && !sentPromptId.empty())
            {
                _registry->Update(_selectedId, [&](SessionInfo& s) {
                    for (auto& p : s.queue)
                    {
                        if (p.id == sentPromptId && p.status == PromptStatus::Sent)
                        {
                            p.status = PromptStatus::Pending;
                            p.echoed = false;
                            p.injectedAtUnixMs = 0; // DELIVERY.md §12
                            if (p.attempts > 0)
                            {
                                p.attempts -= 1;
                            }
                            break;
                        }
                    }
                });
            }
        }
        _Refresh();
        _FocusPromptBox(); // Agentmaster: return focus to the editor so the user can keep composing
    }

    // Agentmaster (MESSAGING.md §21.65): the one-button notice Send now shows instead of sending when its target is a Telegram
    // voice note whose words are still being transcribed. Such a prompt has an EMPTY text (its label says "transcribing"), so a
    // Send would type nothing; it goes by itself the moment its transcript is in, and the scheduler holds everything queued
    // behind it until then — the notice says exactly that, so the user knows the press was not lost. Buttons-only (a text box in
    // a ContentDialog gets no keys under XAML Islands), built in code like every Agentmaster dialog, and NOT awaited: there is
    // nothing to do after OK. A refusal to show (another ContentDialog is open) is logged and changes nothing else.
    void AgentManagerContent::_ShowVoiceNoteNotYetNotice()
    {
        if (!_root)
        {
            return;
        }
        try
        {
            ContentDialog dialog;
            dialog.Title(winrt::box_value(winrt::hstring{ L"Not yet: a voice note is being transcribed" }));
            dialog.Content(winrt::box_value(winrt::hstring{
                L"This prompt is a voice note sent from Telegram, and its words are still being transcribed, so there is nothing to type yet.\n\n"
                L"It goes by itself the moment its words are in; nothing queued behind it goes first. Its ticket in the session's topic offers \x26A1 Steer, which sends it as soon as it can." }));
            dialog.CloseButtonText(L"OK");
            dialog.DefaultButton(ContentDialogButton::Close);
            // The cog's XamlRoot while it is shown over a tab (SIDE_PANEL.md §2i), the page's otherwise — the _Confirm recipe.
            dialog.XamlRoot(_DialogXamlRoot());
            dialog.RequestedTheme(ElementTheme::Dark); // the Agent Manager UI is always dark (Conventions)
            dialog.ShowAsync();
        }
        catch (...)
        {
            // Rule #18. Recovery: no notice — the send was refused all the same, and the [nav] line above says why.
            ::Agentmaster::AgentLogCaughtException(L"AgentManagerContent::_ShowVoiceNoteNotYetNotice");
        }
    }

    // Agentmaster: return keyboard focus to the compose box after a queue/send — clicking the icon
    // button moved focus to it, so this lets the user immediately type the next prompt. Programmatic
    // focus places the caret in the box. A no-op if the box isn't present.
    void AgentManagerContent::_FocusPromptBox()
    {
        if (!_addPromptBox)
        {
            return;
        }
        // Defer the focus to the dispatcher. When this follows the Send-now ContentDialog confirm, the
        // dialog restores focus to its pre-open element (the "!" button) AS it closes — which happens
        // AFTER _DoSendNow (the PrimaryButtonClick callback) returns — so a synchronous Focus() here
        // would be clobbered. A queued focus runs after the click handler unwinds, so the compose box
        // keeps it. (The queue path has no dialog, so this is just a harmless one-tick delay there.)
        if (_dispatcher)
        {
            auto weak = get_weak();
            _dispatcher.TryEnqueue([weak]() {
                auto self = weak.get();
                if (self && self->_addPromptBox)
                {
                    self->_addPromptBox.Focus(FocusState::Programmatic);
                }
            });
        }
        else
        {
            _addPromptBox.Focus(FocusState::Programmatic);
        }
    }

    // Agentmaster (prompt history): the selected session's previously SENT prompts (Flight + Typed),
    // newest first, with consecutive duplicates collapsed (the shell HISTCONTROL=ignoredups idiom).
    // Pending/Held queue items are the FUTURE, not history, so they're excluded; only status==Sent
    // (which both an injected Flight prompt and a Typed-into-the-terminal capture carry) is history.
    std::vector<std::wstring> AgentManagerContent::_BuildPromptHistory() const
    {
        std::vector<std::wstring> out;
        if (_selectedId.empty() || !_registry)
        {
            return out;
        }
        const auto sel = _registry->Get(_selectedId);
        if (!sel)
        {
            return out;
        }
        std::vector<const QueuedPrompt*> sent;
        for (const auto& p : sel->queue)
        {
            if (p.status == PromptStatus::Sent && !p.text.empty())
            {
                sent.push_back(&p);
            }
        }
        // Newest first (descending send time); stable so equal-stamp items keep their queue order.
        std::stable_sort(sent.begin(), sent.end(), [](const QueuedPrompt* a, const QueuedPrompt* b) {
            return a->sentAtUnixMs > b->sentAtUnixMs;
        });
        for (const auto* p : sent)
        {
            if (out.empty() || out.back() != p->text)
            {
                out.push_back(p->text);
            }
        }
        return out;
    }

    // Agentmaster (prompt history): write a recalled body into the compose box and park the caret at
    // the end (ready to edit / Enter). The _promptHistoryNavigating latch suppresses the box's
    // TextChanged -> _ResetPromptHistory so this recall isn't mistaken for a user edit. The UWP
    // TextBox raises TextChanged SYNCHRONOUSLY from the Text setter, so a plain bool around the set
    // is enough (set -> Text() -> any re-entrant TextChanged no-ops -> cleared, one stack frame).
    void AgentManagerContent::_ApplyPromptHistoryText(const std::wstring& text)
    {
        if (!_addPromptBox)
        {
            return;
        }
        _promptHistoryNavigating = true;
        // Always clear the latch, even if a setter throws — otherwise the TextChanged reset would stay
        // disabled and a subsequent real edit wouldn't leave history navigation.
        try
        {
            _addPromptBox.Text(winrt::hstring{ text });
            const int32_t len = static_cast<int32_t>(text.size());
            _addPromptBox.SelectionStart(len); // caret to the end (collapsed selection)
            _addPromptBox.SelectionLength(0);
        }
        catch (...)
        {
        }
        _promptHistoryNavigating = false;
    }

    // Agentmaster (PENDING_INPUT.md §8a): PULL IN THE UNSENT PROMPT. The user typed a prompt into a
    // Claude tab's input box but never sent it (the "3 dots" are pulsing on its tab + board card), then
    // came to the Manager to QUEUE it here instead. Retyping it would be absurd, so clicking (or
    // tabbing) into the EMPTY compose box with edit intent drops that exact draft in, ready to queue /
    // Send now / edit.
    //
    // Same two sources — and the same pure rule — as the copy menus' "Copy Current Prompt" (§8):
    //   1. LIVE  — _liveDraftProvider (the page's wrapped _ReadLiveDraftForSession -> the tab's buffer),
    //              which answers "" whenever the tab isn't readable from THIS window (hosted in another
    //              window, dormant, torn down) — the ordinary cases, not errors;
    //   2. REMEMBERED — the observer's SessionInfo::pendingInput (≤ one scan tick old, or the persisted
    //              memory), which is also exactly what the "3 dots" the user is looking at are showing.
    // PickCurrentPromptText picks between them, so the compose box and the copy menus can never
    // disagree about what "the current prompt" is.
    //
    // §8b — THE BOX IS NOT ALWAYS EMPTY ANY MORE. The follow-on case: the user pulls a prompt in here,
    // goes BACK to the tab, keeps editing it THERE, then refocuses this box. Two texts now exist, so the
    // decision is delegated to the pure EvaluateDraftPull and only the two relations that CANNOT lose
    // composed text are applied on a focus:
    //   * BoxEmpty     — the original §8a pull (fill);
    //   * Continuation — the box is a strict PREFIX of the draft, i.e. the user kept typing in the
    //                    terminal: extend the box to the full draft (nothing in it is lost).
    // Everything else (Same / BoxAhead / a Divergent draft) is left ALONE here: overwriting composed text
    // must be an explicit act, which is what the conditional pull button next to the box is for
    // (_UpdateDraftPullButton / _OnPullDraftClicked).
    //
    // Guards, in order — every one of them is "never fight the user":
    //   * only a MANAGED CLAUDE session (Codex renders no input box, so it never has a draft);
    //   * only a relation that cannot destroy composed text (above) — a Divergent draft never
    //     auto-writes, and a box that is AHEAD of the draft is never touched at all;
    //   * only ONCE per (session, draft text): after the user queues the pulled-in prompt (which clears
    //     the box), deletes it, or deliberately shortens it back to a prefix, refocusing must NOT
    //     silently re-insert it — that would double-queue the same prompt. A CHANGED draft, or another
    //     session, offers itself normally; and the button offers it explicitly whenever the latch holds.
    // Reading the session's terminal buffer never writes to it (Rule #13): the draft stays in the tab's
    // input box too — this is a COPY, so nothing is lost if the user decides to send it there after all.
    void AgentManagerContent::_MaybePrefillPromptFromDraft()
    {
        if (!_addPromptBox || !_registry || _selectedId.empty())
        {
            return;
        }
        bool fromLive = false;
        // (The Claude-only / unknown-session guards live in the resolver, which answers "" for both —
        // so this one lookup covers what a separate kind check would have, at one less registry copy
        // per tap.)
        const auto draft = _ResolveSelectedSessionDraft(/*allowLive*/ true, &fromLive);
        if (draft.empty())
        {
            _UpdateDraftPullButton(); // nothing pending anywhere — the box stays as it is, exactly as before
            return;
        }
        // §8b: how does that draft relate to what is composed here? The pure rule decides both halves —
        // whether the draft may be taken AUTOMATICALLY (only an empty box or a strict PREFIX, where
        // nothing composed can be lost) and whether the button should offer it instead.
        const std::wstring boxText{ _addPromptBox.Text() };
        const auto verdict = ::Agentmaster::EvaluateDraftPull(boxText, draft);
        // PROVENANCE GUARD on the automatic extend: a strict prefix loses no CHARACTERS, but rewriting
        // a box the user typed THEMSELVES is still a mutation they did not ask for — you type "fix the"
        // by hand while the session's draft happens to read "fix the tests", click to place your caret,
        // and the box grows under you. So an extend only ever CONTINUES text we ourselves put here (a
        // previous pull for this same session, possibly with more typed onto it). Everything else is
        // offered by the button instead — one explicit click, nothing lost.
        const bool boxIsOurs = _promptPrefillSessionId == _selectedId &&
                               ::Agentmaster::TextContinuesSeed(boxText, _promptPrefillText);
        const bool autoTake = verdict.relation == ::Agentmaster::DraftVsBox::BoxEmpty ||
                              (verdict.autoExtend && boxIsOurs);
        if (!autoTake)
        {
            // Same / BoxAhead / a Divergent draft / a continuation of the user's OWN text: never write
            // over composed text on a mere focus — that is exactly what the (explicit, clickable)
            // button is for.
            _UpdateDraftPullButton();
            return;
        }
        if (_promptPrefillSessionId == _selectedId && _promptPrefillText == draft)
        {
            // Already offered this very draft for this session (queued, dismissed, or deliberately
            // shortened back to a prefix of it) — don't nag. The button still offers it explicitly.
            _UpdateDraftPullButton();
            return;
        }
        const wchar_t* const how = verdict.autoExtend ? L"extend" : L"fill";
        if (!_TakeDraftIntoPromptBox(draft, fromLive, how))
        {
            return;
        }
        _UpdateDraftPullButton(); // now in sync -> the button hides
    }

    // Agentmaster (PENDING_INPUT.md §8b): resolve "the current prompt" for the SELECTED session the
    // same way every copy menu does, so the compose box and the menus can never disagree about what
    // that phrase means. TWO tiers, chosen by the pure PickCurrentPromptText:
    //   1. LIVE       — the tab's terminal buffer read this instant (_liveDraftProvider -> the page's
    //                   wrapped _ReadLiveDraftForSession). Only possible when THIS window hosts the
    //                   tab and its claude has started; "" in every other ordinary case.
    //   2. REMEMBERED — the observer's SessionInfo::pendingInput (at most one scan tick old, or the
    //                   persisted memory across a restart) — the value the "3 dots" are showing.
    // Deliberately NOT a third tier on the durable per-session store (§8c): the compose box only ever
    // acts on a LIVE, registry-known session, so an empty `pendingInput` here means "there is no
    // draft" — authoritatively — and never "we don't know". Reading the store then could only
    // resurrect a STALE draft (the one just sent, in the window before the async store clear lands).
    //
    // `allowLive` is what the per-keystroke caller clears: a buffer read per keystroke is not
    // affordable, and the remembered value is fresh enough to decide a button's visibility.
    std::wstring AgentManagerContent::_ResolveSelectedSessionDraft(bool allowLive, bool* fromLive)
    {
        if (fromLive)
        {
            *fromLive = false;
        }
        if (!_registry || _selectedId.empty())
        {
            return {};
        }
        const auto info = _registry->Get(_selectedId);
        if (!info || info->kind != ::Agentmaster::AgentKind::Claude)
        {
            return {}; // Codex renders no input box, so it never has a draft
        }
        std::wstring live;
        if (allowLive && _liveDraftProvider)
        {
            try
            {
                live = _liveDraftProvider(_selectedId);
            }
            catch (...)
            {
                // Rule #18: record what threw; the recovery (fall back to the remembered draft) stands.
                ::Agentmaster::AgentLogCaughtException(L"_ResolveSelectedSessionDraft live read");
            }
        }
        const auto pick = ::Agentmaster::PickCurrentPromptText(live, info->pendingInput);
        if (fromLive)
        {
            *fromLive = pick.fromLive;
        }
        return pick.text;
    }

    // Agentmaster (PENDING_INPUT.md §8b): write `draft` into the compose box as if the user had typed
    // it, and arm the one-shot latch on it. `how` is the nav-log verb (fill / extend / button).
    // Returns false when the write itself threw (the caller then leaves everything alone).
    bool AgentManagerContent::_TakeDraftIntoPromptBox(const std::wstring& draft, bool fromLive, const wchar_t* how)
    {
        if (!_addPromptBox)
        {
            return false;
        }
        _promptPrefillSessionId = _selectedId;
        _promptPrefillText = draft;
        // PENDING_INPUT.md §8f: the text behind the draft's paste labels is taken along NOW. The box shows the labels, as the
        // tab does, so that a later pull can still be compared with it; the pastes answer them when the prompt is queued
        // or sent. By then the session's journal may have forgotten them: it is pruned as soon as the tab's box is empty.
        _promptPrefillPastes = _registry ? _registry->PasteJournal(_selectedId) : std::vector<::Agentmaster::PasteJournalEntry>{};
        // Write it as a normal user draft: the TextChanged this raises resets prompt-history navigation
        // (it IS a new draft), and the caret parks at the end so typing continues the prompt.
        try
        {
            _addPromptBox.Text(winrt::hstring{ draft });
            const int32_t len = static_cast<int32_t>(draft.size());
            _addPromptBox.SelectionStart(len);
            _addPromptBox.SelectionLength(0);
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_TakeDraftIntoPromptBox write");
            return false;
        }
        ::Agentmaster::LogNav(L"compose pull-draft " + ::Agentmaster::ShortId(_selectedId) + L" src=" +
                              (fromLive ? L"live" : L"remembered") + L" how=" + how +
                              L" chars=" + std::to_wstring(draft.size()));
        return true;
    }

    // Agentmaster (PENDING_INPUT.md §8b): the conditional pull button's visibility. The button is the
    // answer to "the draft and the box differ — which one do you want?", so it is shown ONLY when the
    // pure policy says there is something worth offering that taking would not destroy (an empty box, a
    // draft that CONTAINS the box, or one at least kDraftSimilarityPercent similar over the length
    // floor). No live buffer read and no disk read: this runs per keystroke and on every registry
    // notify, so it decides off the REMEMBERED draft (which is also exactly what the "3 dots" show).
    void AgentManagerContent::_UpdateDraftPullButton()
    {
        if (!_pullDraftBtn)
        {
            return;
        }
        bool offer = false;
        // An EXTERNAL selection is observe-only (no queue, no compose), so nothing is ever offered there.
        if (_addPromptBox && _treeScope != TreeScope::External)
        {
            const auto draft = _ResolveSelectedSessionDraft(/*allowLive*/ false);
            if (!draft.empty())
            {
                offer = ::Agentmaster::EvaluateDraftPull(std::wstring_view{ _addPromptBox.Text() }, draft).offer;
            }
        }
        const auto want = offer ? Visibility::Visible : Visibility::Collapsed;
        if (_pullDraftBtn.Visibility() != want)
        {
            _pullDraftBtn.Visibility(want); // change-gated: this runs on a hot path
        }
    }

    // Agentmaster (PENDING_INPUT.md §8b): the pull button was clicked. Unlike the focus path this is an
    // EXPLICIT, user-initiated request, so it (a) does a fresh LIVE read (the box may have moved on
    // since the button appeared), (b) takes the draft even when doing so REPLACES composed text — that
    // is what the button says it does — and (c) bypasses the one-shot latch (which exists only to stop
    // SILENT re-insertion) while re-arming it.
    void AgentManagerContent::_OnPullDraftClicked()
    {
        bool fromLive = false;
        const auto draft = _ResolveSelectedSessionDraft(/*allowLive*/ true, &fromLive);
        if (draft.empty())
        {
            _UpdateDraftPullButton(); // the draft went away between the paint and the click — just hide it
            return;
        }
        if (!_TakeDraftIntoPromptBox(draft, fromLive, L"button"))
        {
            return;
        }
        _FocusPromptBox(); // the caret belongs in the box the user is now editing, not on the button
        _UpdateDraftPullButton(); // now in sync -> hide
    }

    // Agentmaster (PENDING_INPUT.md §8a): the compose box's placeholder doubles as the ONLY hint that
    // clicking an empty box will pull in the session's unsent prompt — so it says so exactly when that
    // is true (the placeholder is visible precisely when the box is empty, i.e. when the pull applies).
    // Change-gated: _RebuildPlan runs on every registry notify, and rewriting an unchanged string would
    // be pointless churn on a hot path.
    void AgentManagerContent::_UpdateComposePlaceholder(bool sessionHasDraft)
    {
        if (!_addPromptBox)
        {
            return;
        }
        const wchar_t* const want = sessionHasDraft ?
                                        L"click to pull in this session's unsent prompt\x2026" :
                                        L"queue a prompt for the selected session\x2026";
        if (std::wstring{ _addPromptBox.PlaceholderText() } != want)
        {
            _addPromptBox.PlaceholderText(want);
        }
    }

    // Agentmaster (prompt history): leave navigation — drop the snapshot/draft and return to the
    // "live draft" state (index -1). Called when the user edits the box (TextChanged), it's cleared
    // after a send, or the selected session changes (history is per-session).
    void AgentManagerContent::_ResetPromptHistory()
    {
        _promptHistoryIndex = -1;
        _promptHistory.clear();
        _promptHistoryDraft.clear();
    }

    // Agentmaster (prompt history): is the caret on the FIRST VISUAL ROW of the compose box? This is
    // the enter-history gate on the draft. "Visual row" (not logical line) so that with word-wrap on, a
    // long first logical line that wraps to several rows still lets Up move the caret up a row before
    // recalling — Up only enters history at the very top row. GetRectFromCharacterIndex respects wrap;
    // we compare the caret's Y to the first character's Y (same top => first row). Falls back to the
    // logical-line scan (no \n/\r before the caret — a UWP TextBox uses \r, a programmatic set may leave
    // \n) if the rect API is unavailable. An empty box / caret at 0 counts as the first row.
    bool AgentManagerContent::_PromptCaretOnFirstRow() const
    {
        if (!_addPromptBox)
        {
            return false;
        }
        const std::wstring text{ _addPromptBox.Text() };
        const int32_t caret = _addPromptBox.SelectionStart();
        if (caret <= 0 || text.empty())
        {
            return true; // start of the box (or empty) is always the first row
        }
        try
        {
            const auto firstR = _addPromptBox.GetRectFromCharacterIndex(0, false);
            // For the caret use the leading edge of the char at it; at end-of-text use the trailing
            // edge of the last char (index == length is out of range for the leading-edge form).
            const auto caretR = (caret >= static_cast<int32_t>(text.size())) ?
                                    _addPromptBox.GetRectFromCharacterIndex(static_cast<int32_t>(text.size()) - 1, true) :
                                    _addPromptBox.GetRectFromCharacterIndex(caret, false);
            // The caret is at/below the first row, so its top is >= the first row's top; "same row" if
            // within ~half a line height (tolerant of sub-pixel/baseline differences).
            const double tol = firstR.Height > 0 ? firstR.Height * 0.5 : 2.0;
            return caretR.Y <= firstR.Y + tol;
        }
        catch (...)
        {
            const int32_t limit = std::min<int32_t>(caret, static_cast<int32_t>(text.size()));
            for (int32_t i = 0; i < limit; ++i)
            {
                if (text[i] == L'\n' || text[i] == L'\r')
                {
                    return false;
                }
            }
            return true;
        }
    }

    void AgentManagerContent::_OnMovePrompt(int delta)
    {
        if (_selectedId.empty() || _selectedPromptId.empty() || !_registry)
        {
            return;
        }
        const auto pid = _selectedPromptId;
        _registry->Update(_selectedId, [&](SessionInfo& s) {
            auto& q = s.queue;
            for (size_t i = 0; i < q.size(); ++i)
            {
                if (q[i].id == pid)
                {
                    const long j = static_cast<long>(i) + delta;
                    if (j >= 0 && j < static_cast<long>(q.size()))
                    {
                        std::swap(q[i], q[static_cast<size_t>(j)]);
                    }
                    break;
                }
            }
        });
        _Refresh();
    }

    void AgentManagerContent::_OnDeletePrompt()
    {
        if (_selectedId.empty() || _selectedPromptId.empty() || !_registry)
        {
            return;
        }
        const auto pid = _selectedPromptId;
        _registry->Update(_selectedId, [&](SessionInfo& s) {
            auto& q = s.queue;
            q.erase(std::remove_if(q.begin(), q.end(), [&](const QueuedPrompt& p) { return p.id == pid; }), q.end());
        });
        _selectedPromptId.clear();
        _Refresh();
    }

    void AgentManagerContent::_OnAutorunnerChanged(::Agentmaster::AutorunnerMode mode)
    {
        if (_suppressAutorunnerEvent || _selectedId.empty() || !_registry)
        {
            return;
        }
        // A managed CODEX session can never be driven (no stdin injector, no hooks — C4 deferred):
        // refuse to arm a mode that would only strand queued prompts as silently-Pending. The header
        // toggle is disabled for Codex (_RebuildPlan), so this is the belt for any other caller.
        const auto cur = _registry->Get(_selectedId);
        if (cur && cur->kind != ::Agentmaster::AgentKind::Claude)
        {
            return;
        }
        // Agentmaster (the INTERRUPT HOLD — DELIVERY.md §14): a mode the USER sets cancels a pending
        // interrupt resume — whatever they pick, Off included: the human's explicit choice wins over the
        // "resume on your next message" automation, until the next interrupt arms it again.
        const bool cancelsInterruptHold = cur && ::Agentmaster::InterruptHoldActive(cur->autorunner);
        // Nav audit: the user changed this session's Autorunner mode (the Auto-Testing header toggle).
        // The log keeps the machine words (Off / Full — AutorunnerModeLabel), the ones sessions.json
        // and the CLI use; only the UI says Paused / Auto.
        ::Agentmaster::LogNav(L"autorunner " + ::Agentmaster::ShortId(_selectedId) + L" -> " + ::Agentmaster::AutorunnerModeLabel(mode) +
                              (cancelsInterruptHold ? L" (cancels the interrupt hold)" : L""));
        _registry->Update(_selectedId, [&](SessionInfo& s) {
            s.autorunner.mode = mode;
            ::Agentmaster::ClearInterruptHold(s.autorunner); // §14: the user's pick outranks the pending resume
            if (mode != AutorunnerMode::Off)
            {
                // Arming resets the per-run backstop counter.
                s.autorunner.autoSendsThisRun = 0;
                // Agentmaster (DELIVERY.md §8): an EXPLICIT re-arm also releases the question-guard
                // latch. The guard exists so an UNATTENDED plan can't blindly answer a clarifying
                // question — but a human clicking the toggle to Auto IS attending, and this
                // gesture is exactly what a user stuck on the guard tries ("switching from Off,
                // Semi and back to Full didn't help" — the live report, from when a Semi mode still
                // existed: 3 Pending prompts parked by lastMessageWasQuestion with nothing on screen
                // saying why). The next Stop that ends
                // on a question re-latches it, so the protection is undiminished for later turns.
                s.lastMessageWasQuestion = false;
                // Agentmaster (DELIVERY.md §12): the re-arm also RE-STAMPS a blocked box-state clock
                // (the question-latch precedent applied to the R5 escalation's anchor). The live
                // incident: the NoBox clock had run from BEFORE the user's explicit Off→Full, so an
                // automatic path measured 60s "ignored" from a stamp predating the human's GO and
                // overrode it 48s later. Never CLEAR the state itself — if the box is genuinely
                // unreadable the advance must keep holding (the scan re-reads within a tick and
                // releases the hold the moment a box renders); only the clock defers to the human.
                if (s.pendingBoxState == ::Agentmaster::InputBoxState::NoBox ||
                    s.pendingBoxState == ::Agentmaster::InputBoxState::MenuOpen)
                {
                    s.pendingBoxStateUnixMs = NowMs();
                }
            }
        });
    }

    // Agentmaster: the Prompt Queue pane's runner toggle (UI name "Prompt Queue Runner"; "Tests
    // Autorunner" until 2026-10-09) — flip the selected session between its two modes
    // (Paused <-> Auto), reusing _OnAutorunnerChanged's apply logic. (It cycled
    // Off -> Semi-auto -> Full until the SemiAuto mode was removed on 2026-10-09.)
    void AgentManagerContent::_CycleAutorunner()
    {
        if (_selectedId.empty() || !_registry)
        {
            return;
        }
        const auto s = _registry->Get(_selectedId);
        if (!s || !s->live)
        {
            return; // nothing live to drive (the button is disabled in this state anyway)
        }
        if (s->kind != ::Agentmaster::AgentKind::Claude)
        {
            return; // a managed Codex has no injector/hooks — never armable (the button is disabled too)
        }
        // Paused -> Auto, Auto -> Paused. An Off that would end by itself counts as Paused here: a click on
        // "Paused -> Auto on your next message" switches to Auto at once (and cancels the hold).
        const AutorunnerMode next = s->autorunner.mode == AutorunnerMode::Off ? AutorunnerMode::Full : AutorunnerMode::Off;
        _OnAutorunnerChanged(next); // writes the registry + clears the per-run backstops
        _Refresh(); // repaint the header toggle now (the registry observer also refreshes)
    }

    // Paint the Autorunner toggle: a colored state dot (gray circle = Paused, green disc = Auto) + a
    // label. Dim + disabled when no live session is selected. A pause the user did not choose never reads
    // as "someone paused my autorunner" (DELIVERY.md §14, §22): one that ends by itself — the user pressed Esc, or
    // the session stopped on an error — keeps the hollow circle but paints it in the color of the mode that comes back,
    // and the label says when; the one that waits for the user (a queued prompt did not arrive) is goldenrod and says why.
    // The words after "Prompt Queue Runner: " are the button's item status, which the e2e driver reads (e2e
    // amdriver/ui/queue.py RUNNER_MODES): change both together.
    void AgentManagerContent::_UpdateAutorunnerButton(const ::Agentmaster::AutorunnerState& autorunner, bool enabled)
    {
        if (!_autorunnerBtn)
        {
            return;
        }
        const AutorunnerMode mode = autorunner.mode;
        winrt::hstring glyph;
        winrt::hstring label;
        Color dot{};
        switch (mode)
        {
        case AutorunnerMode::Full:
            glyph = L"\x25CF"; // ●
            label = L"Prompt Queue Runner: Auto";
            dot = Colors::MediumSeaGreen();
            break;
        case AutorunnerMode::Off:
        default:
            glyph = L"\x25CB"; // ○
            label = L"Prompt Queue Runner: Paused";
            dot = Colors::Gray();
            switch (::Agentmaster::WhyRunnerPaused(autorunner))
            {
            case ::Agentmaster::RunnerPauseCause::Interrupted:
                // The held mode is always Auto (the only mode a pause can take), so the circle
                // takes Auto's green: hollow = "not sending now", green = "it comes back by itself".
                label = L"Prompt Queue Runner: Paused \x2192 Auto on your next message";
                dot = Colors::MediumSeaGreen();
                break;
            case ::Agentmaster::RunnerPauseCause::Error:
                label = L"Prompt Queue Runner: Paused \x2192 Auto once the session works again";
                dot = Colors::MediumSeaGreen();
                break;
            case ::Agentmaster::RunnerPauseCause::Undelivered:
                label = L"Prompt Queue Runner: Paused, a prompt did not reach Claude";
                dot = Colors::Goldenrod(); // the color every surface uses for "waits for you"
                break;
            case ::Agentmaster::RunnerPauseCause::None:
            default:
                break;
            }
            break;
        }
        auto row = StackPanel{};
        row.Orientation(Orientation::Horizontal);
        row.Spacing(6);
        auto g = Text(glyph, 12, true, enabled ? 1.0 : 0.4);
        g.Foreground(SolidColorBrush{ dot });
        row.Children().Append(g);
        row.Children().Append(Text(label, 11, false, enabled ? 0.95 : 0.5));
        _autorunnerBtn.Content(row);
        _autorunnerBtn.IsEnabled(enabled);
        // Agentmaster (accessibility, E2E_TESTING.md §6.3): the content is a panel (the dot + the label), which gives
        // UI Automation no name: the label IS the name, and the item status is the mode alone — "Auto", "Paused", or
        // "Paused" with its reason ("Paused → Auto on your next message") — so a reader need not parse the label.
        AgentSetAccessibleName(_autorunnerBtn, label);
        const std::wstring_view labelView{ label };
        constexpr std::wstring_view kRunnerLabelPrefix{ L"Prompt Queue Runner: " };
        AgentSetItemStatus(_autorunnerBtn, labelView.substr(0, kRunnerLabelPrefix.size()) == kRunnerLabelPrefix ? labelView.substr(kRunnerLabelPrefix.size()) : labelView);
    }

    // Agentmaster: select the bottom-right pane's [Summary | Prompt Queue] tab. The choice is a GLOBAL app
    // setting (AppSettings::autoTestingShowsSummary), so — exactly like the Explorer-Tree / Triage-Board
    // sort toggles — mutate _appSettings, re-paint, then push it through the settings sink (the page
    // persists settings.json + broadcasts it to every OTHER window, which adopt it in ApplyExternalSettings).
    // A no-op when unchanged, so re-clicking the active tab doesn't churn persistence/broadcast.
    // Works in EVERY build since 2026-10-09 (it refused outside the dev package / Debug Mode while the
    // Prompt Queue was a dev-or-debug feature and an ordinary release's pane was Summary-only).
    //   summary — true == show the Summary tab; false == show the Prompt Queue tab.
    //   throws  — whatever the settings sink throws (it persists settings.json and broadcasts); the
    //             in-memory choice and the repaint are already done by then.
    void AgentManagerContent::_SelectPlanPaneTab(bool summary)
    {
        if (_appSettings.autoTestingShowsSummary == summary)
        {
            return; // already on this tab
        }
        _appSettings.autoTestingShowsSummary = summary;
        _UpdatePlanPaneTab();
        if (_settingsSink)
        {
            _settingsSink(_appSettings); // persist globally (settings.json) + broadcast to other windows
        }
    }

    // Agentmaster: reflect the current Auto-Testing pane tab — accent the selected segment (held through
    // hover via PaintHoldButton, the scope-toggle accent) + bold it, leave the other on default chrome,
    // and show ONLY that tab's body (the empty Summary host vs the Auto Testing body). No-op until the
    // controls exist, so it's safe to call from SetSettings before _BuildLayout has run.
    void AgentManagerContent::_UpdatePlanPaneTab()
    {
        if (!_summaryTabBtn || !_autoTestTabBtn)
        {
            return;
        }
        const bool summary = _appSettings.autoTestingShowsSummary;
        const auto paintSegment = [](const Button& b, bool selected) {
            if (selected)
            {
                PaintHoldButton(b, 0xFF356AB8, 0xFF3E7DCE, 0xFF2B5391); // accent blue, holds through hover/press
                b.FontWeight(FontWeights::SemiBold());
            }
            else
            {
                ClearHoldButton(b); // default subtle chrome = the inactive segment
                b.FontWeight(FontWeights::Normal());
            }
        };
        paintSegment(_summaryTabBtn, summary);
        paintSegment(_autoTestTabBtn, !summary);
        if (_summaryHost)
        {
            _summaryHost.Visibility(summary ? Visibility::Visible : Visibility::Collapsed);
        }
        if (_autoTestBody)
        {
            _autoTestBody.Visibility(summary ? Visibility::Collapsed : Visibility::Visible);
        }
        _RefreshSummaryTab(); // populate/refresh the Summary tab when it becomes active (self-guards otherwise)
    }

    // Agentmaster (Summary tab): show the selected managed Claude session's summary box (the SAME
    // RenderSessionSummaryBox the Sessions page + per-tab overlay render) in the Auto-Testing Summary
    // tab. Cheap + idempotent: early-returns unless the Summary tab is active; renders from the
    // single-entry cache when (id, mtime) is unchanged; otherwise kicks the off-thread analyze. The
    // user messages are reversed to newest-first; the whole box rides one inner scrollbar.
    void AgentManagerContent::_RefreshSummaryTab()
    {
        if (!_summaryBoxHost || !_appSettings.autoTestingShowsSummary)
        {
            return; // Summary tab not built, or not the active tab — nothing to do
        }
        // Subject = the selected MANAGED CLAUDE session. Codex / external / nothing-selected get a
        // placeholder (the Auto Testing tab still serves those). The analyze cache key is the registry's
        // convLastActivityUnixMs — the same "last activity" signal the timing adornment uses.
        std::wstring id, dir, forkParent;
        int64_t mtime = 0;
        if (!_selectedId.empty() && _registry)
        {
            if (const auto s = _registry->Get(_selectedId); s && s->kind == ::Agentmaster::AgentKind::Claude)
            {
                id = _selectedId;
                dir = s->workingDir;
                mtime = s->convLastActivityUnixMs;
                forkParent = s->forkParentId; // a fork with no messages yet is summarized from its source's transcript
            }
        }
        if (id.empty())
        {
            // Nothing summarizable selected — render the placeholder ONCE (sentinel), not every refresh.
            if (_summaryShownId != L"\x01none")
            {
                _summaryBoxHost.Children().Clear();
                auto hint = Text(_selectedId.empty() ? L"Select a Claude session to see its summary." : L"Summary is shown for Claude sessions.", 12, false, 0.5);
                hint.TextWrapping(TextWrapping::Wrap);
                hint.Margin(Thickness{ 2, 10, 2, 0 });
                _summaryBoxHost.Children().Append(hint);
                _summaryShownId = L"\x01none";
                _summaryShownMtime = -1;
            }
            return;
        }
        // Warm cache for this exact (id, mtime): render it (unless it's already on screen).
        if (_summaryCacheId == id && _summaryCacheMtime == mtime)
        {
            if (_summaryShownId != id || _summaryShownMtime != mtime)
            {
                _RenderSummaryBox(_summaryCacheText);
                _summaryShownId = id;
                _summaryShownMtime = mtime;
            }
            return;
        }
        // Need a (re)analyze. Show a loading line ONLY when switching to a different subject — if THIS
        // id's box (an older mtime) is already on screen, keep showing it (no flash) until the new one
        // lands. A busy session's mtime keeps changing, so flashing a spinner each tick would churn.
        if (_summaryShownId != id && _summaryShownId != L"\x01loading")
        {
            _summaryBoxHost.Children().Clear();
            auto hint = Text(L"Loading summary\x2026", 12, false, 0.5);
            hint.Margin(Thickness{ 2, 10, 2, 0 });
            _summaryBoxHost.Children().Append(hint);
            _summaryShownId = L"\x01loading";
            _summaryShownMtime = -1;
        }
        if (_summaryLoadingId != id) // one in-flight analyze per id — a busy session can't stack loads
        {
            _LoadSummaryForSession(id, dir, forkParent, mtime);
        }
    }

    // Off-thread analyze + render of a Claude session's summary box (the Sessions-page recipe), posted
    // back via the dispatcher. Messages are reversed to newest-first before rendering. Cached single-
    // entry by (id, mtime); a stale result (selection moved on, or the Summary tab was left) is dropped.
    void AgentManagerContent::_LoadSummaryForSession(const std::wstring& id, const std::wstring& dir, const std::wstring& forkParentId, int64_t mtime)
    {
        _summaryLoadingId = id;
        auto weak = get_weak();
        auto disp = _dispatcher;
        std::thread([weak, disp, id, dir, forkParentId, mtime]() {
            // Agentmaster (contained): a throw on this DETACHED thread has no handler => std::terminate
            // kills the whole app silently (the v0.6.x resume crash-loop). The engine helpers self-
            // contain now, but the glue here (string builds, vector reverse, lambda captures) can still
            // throw (std::bad_alloc) — contain it, degrade to an empty box, and ALWAYS post the
            // completion so _summaryLoadingId can't wedge this id's future loads.
            std::wstring text;
            try
            {
                // The session's own transcript, else (a fork with no messages yet) its fork source's — the
                // conversation the fork holds until its first message writes its own transcript.
                const std::wstring path = ::Agentmaster::ResolveClaudeDisplayTranscript(id, forkParentId).path;
                if (!path.empty())
                {
                    auto a = ::Agentmaster::AnalyzeSessionTranscript(path, 0 /* whole file */);
                    // Newest-first: reverse the chronological user messages so RenderSessionSummaryBox (which
                    // numbers in vector order) lists 1 = the most recent. Only MESSAGES are reordered.
                    std::reverse(a.userMsgs.begin(), a.userMsgs.end());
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
                    // full=false: the trimmed, space-saving variant (the per-tab overlay's view) — omits the
                    // id / Dir / Folder / Resume / Branch header (redundant for an already-selected session),
                    // leaving the value-add (Recap, Tasks, Messages, Files). Fits the narrow pane.
                    text = ::Agentmaster::RenderSessionSummaryBox(a, id, dir, path, L"claude --resume " + id, L"", L"", planFile, /*full*/ false);
                }
            }
            catch (...)
            {
                text.clear();
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[summary] contained _LoadSummaryForSession analyze throw (no crash)\n");
            }
            if (!disp)
            {
                return;
            }
            disp.TryEnqueue([weak, id, mtime, text = std::move(text)]() {
                auto self = weak.get();
                if (!self)
                {
                    return;
                }
                try
                {
                    // Cache the analyze regardless of current selection (a quick re-select stays warm).
                    self->_summaryCacheId = id;
                    self->_summaryCacheMtime = mtime;
                    self->_summaryCacheText = text;
                    if (self->_summaryLoadingId == id)
                    {
                        self->_summaryLoadingId.clear();
                    }
                    // Render only if the Summary tab is still active AND this id is still the selected subject.
                    if (!self->_appSettings.autoTestingShowsSummary || self->_selectedId != id)
                    {
                        return;
                    }
                    self->_RenderSummaryBox(text);
                    self->_summaryShownId = id;
                    self->_summaryShownMtime = mtime;
                }
                catch (...)
                {
                    // A XAML throw in this dispatcher callback would otherwise fail-fast (0xC000027B) —
                    // contain it; the loading marker is already cleared above so the pane can retry.
                    if (self->_summaryLoadingId == id)
                    {
                        self->_summaryLoadingId.clear();
                    }
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[summary] contained _LoadSummaryForSession render throw (no crash)\n");
                }
            });
        }).detach();
    }

    // Render a RenderSessionSummaryBox result into _summaryBoxHost — mirrors the Sessions page's
    // SessAppendSummaryBox: split on '\n'; a lone kSummarySepMark line becomes a full-width rule; every
    // other run becomes a monospace, wrapped, selectable TextBlock. Replaces the panel's content.
    void AgentManagerContent::_RenderSummaryBox(const std::wstring& text)
    {
        if (!_summaryBoxHost)
        {
            return;
        }
        _summaryBoxHost.Children().Clear();
        if (text.empty())
        {
            auto hint = Text(L"No messages recorded for this session yet.", 12, false, 0.5);
            hint.TextWrapping(TextWrapping::Wrap);
            hint.Margin(Thickness{ 2, 10, 2, 0 });
            _summaryBoxHost.Children().Append(hint);
            return;
        }
        std::wstring seg;
        const auto flush = [&]() {
            if (seg.empty())
            {
                return;
            }
            TextBlock tb{};
            tb.FontFamily(FontFamily{ L"Cascadia Mono" });
            tb.FontSize(11);
            tb.TextWrapping(TextWrapping::Wrap);
            tb.IsTextSelectionEnabled(true);
            tb.Opacity(0.85);
            tb.Text(winrt::hstring{ seg });
            _summaryBoxHost.Children().Append(tb);
            seg.clear();
        };
        size_t i = 0;
        while (i <= text.size())
        {
            const size_t nl = text.find(L'\n', i);
            const size_t end = (nl == std::wstring::npos) ? text.size() : nl;
            const std::wstring lineStr = text.substr(i, end - i);
            if (lineStr.size() == 1 && lineStr[0] == ::Agentmaster::kSummarySepMark)
            {
                flush(); // close the run above the rule
                Border rule{};
                rule.Height(1);
                rule.HorizontalAlignment(HorizontalAlignment::Stretch); // border to border
                rule.Background(Fill(0x40, 0xFF, 0xFF, 0xFF));
                rule.Margin(Thickness{ 0, 4, 0, 4 });
                _summaryBoxHost.Children().Append(rule);
            }
            else
            {
                if (!seg.empty())
                {
                    seg += L"\n";
                }
                seg += lineStr;
            }
            if (nl == std::wstring::npos)
            {
                break;
            }
            i = nl + 1;
        }
        flush();
    }

    void AgentManagerContent::_RefreshTemplateCombo()
    {
        if (!_templateCombo)
        {
            return;
        }
        _templateCombo.Items().Clear();
        for (const auto& t : _templates)
        {
            _templateCombo.Items().Append(winrt::box_value(winrt::hstring{ t.name }));
        }
        if (!_templates.empty())
        {
            _templateCombo.SelectedIndex(0);
        }
    }

    void AgentManagerContent::_OnSaveTemplate()
    {
        if (_selectedId.empty() || !_registry)
        {
            return;
        }
        const auto sel = _registry->Get(_selectedId);
        if (!sel || sel->queue.empty())
        {
            return;
        }
        std::wstring name = _templateNameBox ? std::wstring{ _templateNameBox.Text() } : std::wstring{};
        if (name.empty())
        {
            name = (sel->title.empty() ? std::wstring{ L"plan" } : sel->title) + L"-plan";
        }
        _templates.push_back(::Agentmaster::MakeTemplateFromQueue(name, sel->queue));
        ::Agentmaster::SaveTemplates(_templates);
        // Nav audit: the user saved the selected session's queue as a reusable plan template.
        ::Agentmaster::LogNav(L"template-save \"" + name + L"\" prompts=" + std::to_wstring(sel->queue.size()) + L" from=" + ::Agentmaster::ShortId(_selectedId));
        if (_templateNameBox)
        {
            _templateNameBox.Text(L"");
        }
        _RefreshTemplateCombo();
        if (_templateCombo && !_templates.empty())
        {
            _templateCombo.SelectedIndex(static_cast<int32_t>(_templates.size()) - 1);
        }
    }

    void AgentManagerContent::_OnApplyTemplate(bool toWholeDirectory)
    {
        if (!_registry || !_templateCombo)
        {
            return;
        }
        const auto idx = _templateCombo.SelectedIndex();
        if (idx < 0 || static_cast<size_t>(idx) >= _templates.size())
        {
            return;
        }
        const auto tmpl = _templates[static_cast<size_t>(idx)];

        if (!toWholeDirectory)
        {
            if (_selectedId.empty())
            {
                return;
            }
            _registry->Update(_selectedId, [&](SessionInfo& s) { ::Agentmaster::AppendTemplateToQueue(s.queue, tmpl); });
            // Nav audit: the user applied a template's prompts to THIS session's queue (consequential — it
            // adds what Autorunner will send; more than a single `queue`, so logged even though the per-prompt
            // queue micro-edits aren't).
            ::Agentmaster::LogNav(L"template-apply \"" + tmpl.name + L"\" prompts=" + std::to_wstring(tmpl.prompts.size()) + L" -> " + ::Agentmaster::ShortId(_selectedId));
            _FocusPromptBox(); // Agentmaster: return focus to the compose box after applying a template
            return;
        }

        // Apply-to-many: every session in the scoped (or selected) working directory.
        std::wstring dir = _scopeDir;
        if (dir.empty())
        {
            if (const auto sel = _Selected(_registry->Snapshot()))
            {
                dir = _WorkDirOf(*sel);
            }
        }
        if (dir.empty())
        {
            return;
        }
        int applied = 0;
        for (const auto& s : _registry->Snapshot())
        {
            // Match by the EFFECTIVE work dir (_WorkDirOf) — the same key the tree groups and the
            // scope filters by, so a broadcast hits exactly the sessions shown under that group.
            if (PathEq(_WorkDirOf(s), dir))
            {
                _registry->Update(s.id, [&](SessionInfo& ss) { ::Agentmaster::AppendTemplateToQueue(ss.queue, tmpl); });
                ++applied;
            }
        }
        // Nav audit: the user broadcast a template to EVERY session in a directory — the most consequential
        // template action (queues prompts across many sessions at once).
        ::Agentmaster::LogNav(L"template-apply \"" + tmpl.name + L"\" prompts=" + std::to_wstring(tmpl.prompts.size()) + L" -> dir=" + dir + L" sessions=" + std::to_wstring(applied));
        _FocusPromptBox(); // Agentmaster: return focus to the compose box after applying a template
    }

    // ---- Launch path-picker drop-down ---------------------------------------

}
